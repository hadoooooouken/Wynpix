#include "folderpeekcontroller.h"

#include <QDebug>
#include <QQuickWindow>
#include <QVariant>

#include <cmath>
#include <utility>

#include "gui/quick/render/imagefiltermode.h"
#include "gui/quick/ui/folderview/folderpeekloader.h"
#include "gui/quick/ui/thumbnails/thumbnaillistmodel.h"
#include "settings_types.h"

namespace {
constexpr qreal kMinimumDevicePixelRatio = 1.0;
constexpr qreal kOneToOneScale = 1.0;
constexpr qreal kMinimumExpandLimit = 1.0;
constexpr qreal kHalf = 0.5;

RenderEnums::ToneMapOperator toneMapOperatorFor(int settingsValue) {
    switch (settingsValue) {
    case static_cast<int>(RenderEnums::ToneMapOperator::Bt2408):
    case static_cast<int>(RenderEnums::ToneMapOperator::ReinhardJodie):
    case static_cast<int>(RenderEnums::ToneMapOperator::AcesFilmic):
    case static_cast<int>(RenderEnums::ToneMapOperator::Hable):
        return static_cast<RenderEnums::ToneMapOperator>(settingsValue);
    default:
        qWarning() << "FolderPeekController: unknown tone mapping operator"
                   << settingsValue << "- using BT.2408";
        return RenderEnums::ToneMapOperator::Bt2408;
    }
}
} // namespace

FolderPeekController::FolderPeekController(ThumbnailListModel &model,
                                           FolderPeekLoader &loader,
                                           const UiSettingsSnapshot &settings,
                                           QObject *parent)
    : QObject(parent), mModel(model), mLoader(loader), mSettings(settings) {
    connect(&mLoader, &FolderPeekLoader::loaded, this,
            &FolderPeekController::onImageLoaded);
    connect(&mLoader, &FolderPeekLoader::failed, this,
            &FolderPeekController::onImageFailed);
    connect(&mModel, &QAbstractItemModel::modelAboutToBeReset, this,
            &FolderPeekController::close);
    connect(&mModel, &QAbstractItemModel::rowsRemoved, this,
            &FolderPeekController::close);
}

FolderPeekController::~FolderPeekController() {
    close();
}

bool FolderPeekController::isActive() const {
    return mActive;
}

ThumbnailHandle FolderPeekController::preview() const {
    return mPreview;
}

bool FolderPeekController::hasFullImage() const {
    return mImage != nullptr && !mImage->isNull();
}

QRectF FolderPeekController::imageRect() const {
    return mImageRect;
}

ImageRenderItem *FolderPeekController::view() const {
    return mView.data();
}

void FolderPeekController::setView(ImageRenderItem *view) {
    if (mView == view)
        return;
    if (mView)
        disconnect(mView, nullptr, this, nullptr);
    mView = view;
    if (mView) {
        connect(mView, &QQuickItem::widthChanged, this,
                &FolderPeekController::updatePlacement);
        connect(mView, &QQuickItem::heightChanged, this,
                &FolderPeekController::updatePlacement);
        connect(mView, &QQuickItem::windowChanged, this,
                &FolderPeekController::attachWindow);
        connect(mView, &ImageRenderItem::renderError, this,
                &FolderPeekController::notificationRequested);
        attachWindow(mView->window());
        pushViewState();
    } else {
        attachWindow(nullptr);
        setImageRect({});
    }
    emit viewChanged();
}

void FolderPeekController::applySettings(const UiSettingsSnapshot &settings) {
    mSettings = settings;
    if (mView)
        pushViewState();
}

void FolderPeekController::toggle() {
    if (mActive)
        close();
    else
        open();
}

void FolderPeekController::open() {
    if (mModel.selection().isEmpty())
        return;
    const int index = mModel.currentIndex();
    if (index < mModel.dirCount() || index >= mModel.itemCount() || mModel.isVideo(index))
        return;

    const quint64 previousRequest = mRequestId;
    mLoader.cancel(previousRequest);
    ++mRequestId;

    clearImageState();
    mPendingIndex = index;

    const QModelIndex modelIndex = mModel.index(index, 0);
    const ThumbnailHandle handle =
        mModel.data(modelIndex, ThumbnailListModel::ThumbnailRole)
            .value<ThumbnailHandle>();
    if (mPreview != handle) {
        mPreview = handle;
        emit previewChanged();
    }

    if (!mActive) {
        mActive = true;
        emit activeChanged();
    }

    emit itemPathRequested(index);
}

void FolderPeekController::close() {
    const quint64 activeRequest = mRequestId;
    ++mRequestId;
    mLoader.cancel(activeRequest);
    mPendingIndex = -1;

    const bool hadPreview = mPreview.isValid();
    if (hadPreview) {
        mPreview = ThumbnailHandle{};
        emit previewChanged();
    }

    clearImageState();

    if (mActive) {
        mActive = false;
        emit activeChanged();
    }
}

void FolderPeekController::onItemPathResolved(int index, const QString &filePath) {
    if (!mActive || index != mPendingIndex)
        return;
    if (filePath.isEmpty()) {
        close();
        return;
    }
    mLoader.load(mRequestId, filePath);
}

void FolderPeekController::onImageLoaded(quint64 requestId,
                                         std::shared_ptr<const QImage> image) {
    if (!mActive || requestId != mRequestId)
        return;
    if (!image || image->isNull()) {
        onImageFailed(requestId, tr("Could not display the selected image."));
        return;
    }
    mImage = std::move(image);
    if (mView) {
        mView->setImage(mImage, ImageRenderItem::ImageUpdate::NewImage);
        updatePlacement();
    }
    emit fullImageChanged();
}

void FolderPeekController::onImageFailed(quint64 requestId,
                                         const QString &errorMessage) {
    if (!mActive || requestId != mRequestId)
        return;
    if (!errorMessage.isEmpty())
        emit notificationRequested(errorMessage);
    if (!mPreview.isValid())
        close();
}

void FolderPeekController::attachWindow(QQuickWindow *window) {
    if (mWindow == window)
        return;
    if (mWindow)
        disconnect(mWindow, nullptr, this, nullptr);
    mWindow = window;
    if (mWindow) {
        connect(mWindow, &QWindow::screenChanged, this,
                &FolderPeekController::updatePlacement);
    }
    updatePlacement();
}

void FolderPeekController::pushViewState() {
    if (!mView)
        return;
    mView->setTransparencyGrid(mSettings.viewer.transparencyGrid);
    mView->setSettled(true);

    const ImageFilterMode mode = imageFilterModeFor(
        static_cast<ScalingFilter>(mSettings.viewer.scalingFilter));
    mView->setSampling(mode.sampling);
    mView->setSharpening(mode.sharpening);
    mView->setResampling(mode.resampling);
    mView->setCasSharpening(mSettings.viewer.casSharpening);
    mView->setCasContrast(mSettings.viewer.casContrast);

    const DisplayColorSettings &color = mSettings.displayColor;
    mView->setToneMapping({
        .enabled = color.toneMapping,
        .op = toneMapOperatorFor(color.toneMapOperator),
        .whiteNits = static_cast<float>(color.hdrWhiteLevel),
    });
    mView->setColorManagement({
        .enabled = color.colorManagement,
        .target = color.target,
    });

    mView->setImage(mImage, ImageRenderItem::ImageUpdate::NewImage);
    updatePlacement();
}

void FolderPeekController::updatePlacement() {
    if (!mView || !hasFullImage()) {
        setImageRect({});
        return;
    }
    const QSize imageSize = mImage->size();
    const qreal viewWidth = mView->width();
    const qreal viewHeight = mView->height();
    if (imageSize.isEmpty() || viewWidth <= 0.0 || viewHeight <= 0.0) {
        setImageRect({});
        return;
    }

    const qreal dpr = mWindow
        ? qMax(mWindow->effectiveDevicePixelRatio(), kMinimumDevicePixelRatio)
        : kMinimumDevicePixelRatio;
    const qreal targetWidthPx = viewWidth * dpr;
    const qreal targetHeightPx = viewHeight * dpr;
    qreal scale = qMin(targetWidthPx / imageSize.width(),
                       targetHeightPx / imageSize.height());
    if (!mSettings.viewer.expandImage)
        scale = qMin(scale, kOneToOneScale);
    else if (mSettings.viewer.expandLimit >= kMinimumExpandLimit)
        scale = qMin(scale, static_cast<qreal>(mSettings.viewer.expandLimit));

    const qreal logicalWidth = (imageSize.width() * scale) / dpr;
    const qreal logicalHeight = (imageSize.height() * scale) / dpr;
    const QPointF position(std::floor((viewWidth - logicalWidth) * kHalf),
                           std::floor((viewHeight - logicalHeight) * kHalf));
    mView->setPlacement({.position = position, .scale = scale});
    setImageRect(QRectF(position, QSizeF(logicalWidth, logicalHeight)));
}

void FolderPeekController::setImageRect(const QRectF &rect) {
    if (mImageRect == rect)
        return;
    mImageRect = rect;
    emit imageRectChanged();
}

void FolderPeekController::clearImageState() {
    const bool hadFull = hasFullImage();
    mImage.reset();
    if (mView)
        mView->setImage(nullptr);
    setImageRect({});
    if (hadFull)
        emit fullImageChanged();
}
