#include "foldergridcontroller.h"

#include <QDebug>
#include <QFontMetrics>
#include <QtGlobal>

#include <algorithm>
#include <cmath>

FolderGridController::FolderGridController(ThumbnailListModel &model,
                                           const UiSettingsSnapshot &settings, QObject *parent)
    : QObject(parent),
      mModel(model),
      mFolderView(settings.folderView),
      mPanel(settings.panel),
      mViewer(settings.viewer),
      mMasonry(settings.folderView.masonry),
      mIconSize(boundedFolderIconSize(settings.folderView.iconSize)) {
    mModel.setItemActivation(ThumbnailListModel::ItemActivation::OnDoubleClick);
    mModel.setImageSizesWanted(mMasonry);
    mTiles.setSource(&mModel);
    mLayoutTimer.setSingleShot(true);
    connect(&mLayoutTimer, &QTimer::timeout, this, &FolderGridController::updateLayout);
    mGraceTimer.setSingleShot(true);
    connect(&mGraceTimer, &QTimer::timeout, this, &FolderGridController::onGraceTimeout);
    connect(&mModel, &ThumbnailListModel::sourceSizesChanged, this,
            &FolderGridController::onSourceSizesChanged);
    // The folders form the strip of the masonry layout.
    connect(&mModel, &ThumbnailListModel::dirCountChanged, this,
            &FolderGridController::updateLayout);
    connect(&mModel, &ThumbnailListModel::selectionChanged, this,
            &FolderGridController::updateSelectedImageCount);
    connect(&mModel, &ThumbnailListModel::dirCountChanged, this,
            &FolderGridController::updateSelectedImageCount);
    connect(&mModel, &ThumbnailListModel::videoItemsChanged, this,
            &FolderGridController::updateSelectedImageCount);
    connect(&mModel, &ThumbnailListModel::selectionChanged, this,
            &FolderGridController::updateVideoSelection);
    connect(&mModel, &ThumbnailListModel::dirCountChanged, this,
            &FolderGridController::updateVideoSelection);
    connect(&mModel, &ThumbnailListModel::videoItemsChanged, this,
            &FolderGridController::updateVideoSelection);
    connect(&mModel, &ThumbnailListModel::videoItemsChanged, this,
            &FolderGridController::updateLayout);
    connect(&mModel, &ThumbnailListModel::selectionChanged, this,
            &FolderGridController::singleFolderSelectedChanged);
    connect(&mModel, &ThumbnailListModel::dirCountChanged, this,
            &FolderGridController::singleFolderSelectedChanged);
    // When a directory is populated / reset, determine initial masonry readiness.
    connect(&mModel, &QAbstractItemModel::modelReset, this,
            &FolderGridController::onModelReset);
    // Cancel an open drop menu targeting a grid item if rows shift or disappear.
    const auto cancelIndexedDrop = [this]() {
        if (mPendingDrop && mPendingDrop->index >= 0)
            cancelPendingDrop();
    };
    connect(&mModel, &QAbstractItemModel::rowsInserted, this, cancelIndexedDrop);
    connect(&mModel, &QAbstractItemModel::rowsRemoved, this, cancelIndexedDrop);
    connect(&mModel, &QAbstractItemModel::rowsMoved, this, cancelIndexedDrop);
    connect(&mModel, &QAbstractItemModel::layoutChanged, this, cancelIndexedDrop);
    connect(&mModel, &ThumbnailListModel::dirCountChanged, this, cancelIndexedDrop);
    // Dynamic additions and removals update the layout.
    connect(&mModel, &ThumbnailListModel::countChanged, this,
            &FolderGridController::updateLayout);
    // Any activation ends the column memory of Up / Down.
    connect(&mModel, &ThumbnailListModel::activated, this, [this]() { resetColumnMemory(); });
    updateLayout();
}

ThumbnailListModel *FolderGridController::model() const {
    return &mModel;
}

FolderGridLayout FolderGridController::layout() const {
    return mLayout;
}

int FolderGridController::iconSize() const {
    return mIconSize;
}

int FolderGridController::zoomSliderValue() const {
    return static_cast<int>(std::lround(std::log2(mIconSize) * kSliderScale));
}

int FolderGridController::zoomSliderMinimum() {
    return static_cast<int>(std::lround(std::log2(FolderGridLayout::kMinimumIconSize) * kSliderScale));
}

int FolderGridController::zoomSliderMaximum() {
    return static_cast<int>(std::lround(std::log2(FolderGridLayout::kMaximumIconSize) * kSliderScale));
}

QRectF FolderGridController::rubberBand() const {
    return mRubberBand;
}

int FolderGridController::selectedImageCount() const {
    return mSelectedImageCount;
}

bool FolderGridController::singleFolderSelected() const {
    const QList<int> selection = mModel.selection();
    return selection.size() == 1 && isDirectoryItem(selection.constFirst());
}

bool FolderGridController::singleVideoSelected() const {
    return mSingleVideoSelected;
}

bool FolderGridController::onlyVideosSelected() const {
    return mOnlyVideosSelected;
}

bool FolderGridController::batchListPending() const {
    return mBatchListPending;
}

void FolderGridController::setBatchListPending(bool pending) {
    if (mBatchListPending == pending)
        return;
    mBatchListPending = pending;
    emit batchListPendingChanged();
}

bool FolderGridController::canUndoTrash() const {
    return mCanUndoTrash;
}

int FolderGridController::undoTrashCount() const {
    return mUndoTrashCount;
}

void FolderGridController::setTrashUndoState(bool canUndo, int batchSize) {
    const int normalizedCount = canUndo ? qMax(1, batchSize) : 0;
    if (mCanUndoTrash == canUndo && mUndoTrashCount == normalizedCount)
        return;
    mCanUndoTrash = canUndo;
    mUndoTrashCount = normalizedCount;
    emit trashUndoStateChanged();
}

bool FolderGridController::masonryEnabled() const {
    return mMasonry;
}

qreal FolderGridController::masonryContentHeight() const {
    return mMasonryLayout ? mMasonryLayout->contentExtent() : 0.0;
}

MasonryTilesModel *FolderGridController::tiles() {
    return &mTiles;
}

bool FolderGridController::masonryReady() const {
    return !mMasonry || mMasonryReady;
}

void FolderGridController::setMasonryEnabled(bool enabled) {
    if (enabled == mMasonry)
        return;
    mMasonry = enabled;
    mFolderView.masonry = enabled;
    // Only a view in the masonry layout needs the sizes of the images.
    mModel.setImageSizesWanted(enabled);
    resetColumnMemory();
    resetMasonryReadiness();
    emit masonryEnabledChanged();
    updateLayout();
}

//------------------------------------------------------------------------------
// Configuration

void FolderGridController::applySettings(const UiSettingsSnapshot &settings) {
    mFolderView = settings.folderView;
    mPanel = settings.panel;
    mViewer = settings.viewer;
    setMasonryEnabled(settings.folderView.masonry);
    // FolderView::readSettings() applies the stored icon size.
    const int size = boundedFolderIconSize(settings.folderView.iconSize);
    if (size != mIconSize) {
        mIconSize = size;
        emit iconSizeChanged();
    }
    updateLayout();
}

void FolderGridController::applyGlobalSettings(const UiSettingsSnapshot &settings) {
    mFolderView = settings.folderView;
    mFolderView.masonry = mMasonry;
    mPanel = settings.panel;
    mViewer = settings.viewer;
    updateLayout();
}

void FolderGridController::applyTabViewState(int iconSize, bool masonryEnabled) {
    mPendingScrollRestore.reset();
    const int boundedSize = boundedFolderIconSize(iconSize);
    bool changed = false;
    if (boundedSize != mIconSize) {
        mIconSize = boundedSize;
        emit iconSizeChanged();
        changed = true;
    }
    if (masonryEnabled != mMasonry) {
        mMasonry = masonryEnabled;
        mFolderView.masonry = masonryEnabled;
        mModel.setImageSizesWanted(masonryEnabled);
        resetColumnMemory();
        resetMasonryReadiness();
        emit masonryEnabledChanged();
        changed = true;
    }
    if (changed)
        updateLayout();
}

void FolderGridController::restoreScrollPosition(int anchorIndex, qreal fallbackY) {
    mPendingScrollRestore = PendingScrollRestore{
        .anchorIndex = anchorIndex,
        .fallbackY = std::max<qreal>(0.0, fallbackY),
    };
    tryApplyPendingScrollRestore();
}

void FolderGridController::tryApplyPendingScrollRestore() {
    if (!mPendingScrollRestore.has_value())
        return;
    if (mViewWidth <= 0 || (mMasonry && !masonryReady()))
        return;

    const PendingScrollRestore pending = *mPendingScrollRestore;
    mPendingScrollRestore.reset();
    const qreal target =
        checkRange(pending.anchorIndex) ? mModel.offsetForItem(pending.anchorIndex)
                                        : pending.fallbackY;
    mModel.restoreOffset(target);
}

void FolderGridController::setLabelFont(const QFont &font) {
    mLabelFont = font;
    updateLayout();
}

void FolderGridController::setDevicePixelRatio(qreal ratio) {
    if (ratio <= 0.0) {
        qWarning() << "FolderGridController ignores the device pixel ratio" << ratio;
        return;
    }
    mDevicePixelRatio = ratio;
    configureModel();
}

void FolderGridController::setViewWidth(qreal width) {
    const int viewWidth = qMax(0, static_cast<int>(width));
    if (viewWidth == mViewWidth)
        return;
    mViewWidth = viewWidth;
    updateLayout();
    tryApplyPendingScrollRestore();
}

void FolderGridController::setIconSize(int size) {
    const int bounded = boundedFolderIconSize(size);
    if (bounded == mIconSize)
        return;
    mIconSize = bounded;
    emit iconSizeChanged();
    updateLayout();
    if (!mSliderPressed)
        emit iconSizeCommitted(mIconSize);
}

void FolderGridController::resetIconSize() {
    setIconSize(FolderGridLayout::kDefaultIconSize);
}

// FolderView::onZoomSliderValueChanged().
void FolderGridController::setZoomSliderValue(int value) {
    const int size = static_cast<int>(std::lround(std::pow(2.0, value / static_cast<double>(kSliderScale))));
    setIconSize(size);
}

void FolderGridController::setZoomSliderPressed(bool pressed) {
    if (mSliderPressed == pressed)
        return;
    mSliderPressed = pressed;
    if (!pressed)
        emit iconSizeCommitted(mIconSize);
}

QColor FolderGridController::labelTextColor(const QColor &background) {
    return thumbnailLabelColor(background);
}

void FolderGridController::updateLayout() {
    mLayoutTimer.stop();
    // The folder strip of the masonry layout centres by the folders alone.
    const FolderGridLayout layout = folderGridLayoutFor({
        .viewWidth = mViewWidth,
        .iconSize = mIconSize,
        .itemCount = mMasonry ? mModel.dirCount() : mModel.itemCount(),
        .textHeight = QFontMetrics(mLabelFont).height(),
    });
    if (layout != mLayout) {
        mLayout = layout;
        emit layoutChanged();
    }
    // The row at the top of the view, to put back where it was when the
    // rows before it change in size.
    const std::shared_ptr<const MasonryLayout> previous = mMasonryLayout;
    const qreal offset = mModel.viewOffset();
    const int anchorRow = previous && offset > 0.0 ? previous->rowAt(offset) : -1;
    const int anchorItem = anchorRow >= 0 ? previous->firstItem(anchorRow) : -1;
    const qreal anchorDistance = anchorRow >= 0 ? previous->rowStart(anchorRow) - offset : 0.0;

    rebuildMasonry();
    configureModel();

    if (anchorItem >= 0 && mMasonryLayout) {
        const qreal start = mMasonryLayout->rowStart(mMasonryLayout->rowOf(anchorItem));
        const qreal target = start - anchorDistance;
        if (std::abs(target - mModel.viewOffset()) > kAnchorToleranceDevicePx)
            mModel.restoreOffset(target);
    }
}

void FolderGridController::rebuildMasonry() {
    if (!mMasonry) {
        if (!mMasonryLayout)
            return;
        mMasonryLayout.reset();
        mTiles.setLayout(nullptr, mLayout.cell);
        emit masonryLayoutChanged();
        return;
    }
    mMasonryLayout = MasonryLayout::create({
        .viewWidth = mViewWidth,
        .targetRowHeight = MasonryLayout::targetRowHeightFor(mIconSize),
        .itemCount = mModel.itemCount(),
        .dirCount = mModel.dirCount(),
        .folders = mLayout,
        .sourceSizes = mModel.sourceSizes(),
        .videoItems = mModel.videoFlags(),
    });
    mTiles.setLayout(mMasonryLayout, mLayout.cell);
    emit masonryLayoutChanged();
}

// Sizes arrive in a stream; the layout follows them in steps.
void FolderGridController::scheduleLayout() {
    if (!mMasonry || mLayoutTimer.isActive())
        return;
    mLayoutTimer.start(kLayoutDelayMs);
}

void FolderGridController::scheduleFastLayout() {
    if (!mMasonry)
        return;
    if (mLayoutTimer.isActive() && mLayoutTimer.remainingTime() <= kVisibleLayoutDelayMs)
        return;
    mLayoutTimer.start(kVisibleLayoutDelayMs);
}

int FolderGridController::initialCheckCount() const {
    const qreal extent = mModel.viewExtent();
    if (mViewWidth <= 0 || extent <= 0.0)
        return kMinInitialCheckCount;

    const int targetRowHeight = qMax(1, MasonryLayout::targetRowHeightFor(mIconSize));
    // Wide photos (~16:9 or 21:9) can result in rows shorter than targetRowHeight,
    // so budget for minimum expected row height to ensure all visible rows are covered.
    const qreal minExpectedRowHeight = qMax<qreal>(1.0, targetRowHeight * 0.7);
    const int visibleRows = static_cast<int>(std::ceil(extent / minExpectedRowHeight)) + 1;

    // Average tile width at targetRowHeight is targetRowHeight * 1.33.
    const qreal avgTileWidth = qMax<qreal>(1.0, targetRowHeight * 1.2);
    const int estimatedCols = qMax(1, static_cast<int>(mViewWidth / avgTileWidth));

    const int count = estimatedCols * visibleRows;
    return qBound(kMinInitialCheckCount, count, kMaxInitialCheckCount);
}

bool FolderGridController::initialSizesKnown() const {
    const int count = mModel.itemCount();
    const int dirCount = mModel.dirCount();
    if (count <= dirCount)
        return true;
    const int checkLimit = qMin(count, dirCount + initialCheckCount());
    for (int i = dirCount; i < checkLimit; ++i) {
        if (!mModel.hasSourceSize(i))
            return false;
    }
    return true;
}

void FolderGridController::resetMasonryReadiness() {
    mLayoutTimer.stop();
    if (!mMasonry || initialSizesKnown()) {
        mGraceTimer.stop();
        mInitialBatchPending = false;
        setMasonryReady(true);
    } else {
        mInitialBatchPending = true;
        setMasonryReady(false);
        mGraceTimer.start(kGracePeriodMs);
    }
}

void FolderGridController::onModelReset() {
    mPendingScrollRestore.reset();
    cancelPendingDrop();
    resetMasonryReadiness();
    updateLayout();
}

void FolderGridController::onSourceSizesChanged() {
    if (!mMasonry)
        return;

    if (mInitialBatchPending) {
        if (initialSizesKnown()) {
            mGraceTimer.stop();
            mInitialBatchPending = false;
            mLayoutTimer.stop();
            updateLayout();
            setMasonryReady(true);
            return;
        }
        return;
    }

    if (!initialSizesKnown())
        scheduleFastLayout();
    else
        scheduleLayout();
}

void FolderGridController::onGraceTimeout() {
    mInitialBatchPending = false;
    mLayoutTimer.stop();
    updateLayout();
    setMasonryReady(true);
}

void FolderGridController::setMasonryReady(bool ready) {
    if (ready == mMasonryReady)
        return;
    mMasonryReady = ready;
    emit masonryReadyChanged();
    if (ready)
        tryApplyPendingScrollRestore();
}

// The grid requests thumbnails for the image area times the device pixel
// ratio and never crops; the masonry layout for a box that fits the usual
// proportions of its tiles. Folders keep their cell target box in both layouts
// so their cover previews never change size or reload when masonry is toggled.
// The rows of the masonry layout replace the uniform ones, which are left empty
// so that only the rows differ while the layout follows the sizes of the images.
void FolderGridController::configureModel() {
    const bool masonry = mMasonry && mMasonryLayout;
    const QSize folderTarget = mLayout.cell.imageTargetSize(mDevicePixelRatio);
    const QSize target = masonry ? MasonryLayout::thumbnailBoxFor(
                                       MasonryLayout::targetRowHeightFor(mIconSize),
                                       mDevicePixelRatio)
                                 : folderTarget;
    const QList<QSize> itemTargets =
        (masonry && mPanel.autoThumbnailResolution)
            ? mMasonryLayout->targetSizesFor(mDevicePixelRatio)
            : QList<QSize>();
    std::shared_ptr<const ItemRows> rows;
    if (masonry)
        rows = mMasonryLayout;
    mModel.configure({
        .targetSize = target,
        .folderTargetSize = folderTarget,
        .itemTargetSizes = itemTargets,
        .crop = false,
        .unloadOffscreen = mPanel.unloadThumbnails,
        .cacheResolution = mPanel.thumbnailResolution,
        .autoCacheResolution = mPanel.autoThumbnailResolution,
    });
    mModel.setScrollConfig({
        .horizontal = false,
        .itemExtent = masonry ? 0 : mLayout.cellHeight(),
        .columns = masonry ? 1 : mLayout.columns,
        .leadingSpace = masonry ? 0 : mLayout.top,
        .rows = rows,
        .preloadDistance = kPreloadDistance,
        .focusShowsNeighbours = false,
        .thumbnailSize = mIconSize,
        .centerSelection = false,
        .smoothScroll = mViewer.smoothScroll,
        .wheelSpeed = mViewer.mouseScrollingSpeed,
        .trackpadDetection = mViewer.trackpadDetection,
    });
}

void FolderGridController::updateSelectedImageCount() {
    const int dirCount = mModel.dirCount();
    const QList<int> selection = mModel.selection();
    const int count = static_cast<int>(
        std::ranges::count_if(selection, [this, dirCount](int index) {
            return index >= dirCount && !mModel.isVideo(index);
        }));
    if (count == mSelectedImageCount)
        return;
    mSelectedImageCount = count;
    emit selectedImageCountChanged();
}

void FolderGridController::updateVideoSelection() {
    const int dirCount = mModel.dirCount();
    const QList<int> selection = mModel.selection();
    const bool singleVideo =
        selection.size() == 1 && selection.constFirst() >= dirCount &&
        mModel.isVideo(selection.constFirst());
    const bool onlyVideos =
        !selection.isEmpty() &&
        std::ranges::all_of(selection, [this, dirCount](int index) {
            return index >= dirCount && mModel.isVideo(index);
        });
    if (singleVideo == mSingleVideoSelected && onlyVideos == mOnlyVideosSelected)
        return;
    mSingleVideoSelected = singleVideo;
    mOnlyVideosSelected = onlyVideos;
    emit videoSelectionChanged();
}

//------------------------------------------------------------------------------
// Pointer

void FolderGridController::press(int index, int button, int modifiers, QPointF position) {
    mPendingScrollRestore.reset();
    mNavigationX = -1.0;
    mModel.press(index, button, modifiers, position);
    const auto mouseButton = static_cast<Qt::MouseButton>(button);
    if (mouseButton != Qt::LeftButton || checkRange(index))
        return;
    // The background starts a rubber band from the selection the press left.
    mRubberBandActive = true;
    mRubberBandOrigin = QPointF(position.x(), position.y() + mModel.viewOffset());
    mRubberBandStartSelection = mModel.selection();
}

void FolderGridController::prepareShortcutPress(int index, int button) {
    const auto mouseButton = static_cast<Qt::MouseButton>(button);
    if (mouseButton == Qt::MiddleButton && checkRange(index) &&
        !mModel.selection().contains(index)) {
        mNavigationX = -1.0;
        mModel.select(index);
    }
}

void FolderGridController::move(QPointF position, int buttons, int modifiers) {
    mModel.move(position, buttons);
    if (mRubberBandActive && Qt::MouseButtons::fromInt(buttons) & Qt::LeftButton)
        updateRubberBand(position, Qt::KeyboardModifiers::fromInt(modifiers));
}

void FolderGridController::release(int index, int button, QPointF position) {
    const auto mouseButton = static_cast<Qt::MouseButton>(button);
    const bool gesture = mModel.gestureActive();
    mModel.release(index, button, position);
    if (mouseButton == Qt::LeftButton)
        endRubberBand();
    else if (mouseButton == Qt::RightButton && !gesture)
        emit contextMenuRequested(position);
}

void FolderGridController::doubleClick(int index, int button) {
    mModel.doubleClick(index, button);
}

int FolderGridController::masonryItemAt(qreal x, qreal contentY) const {
    if (!mMasonryLayout)
        return -1;
    const int item = mMasonryLayout->itemAt(QPointF(x, contentY));
    return checkRange(item) ? item : -1;
}

// FolderGridView::wheelEvent().
void FolderGridController::wheel(QPoint angleDelta, QPoint pixelDelta, int modifiers) {
    mPendingScrollRestore.reset();
    if (!(Qt::KeyboardModifiers::fromInt(modifiers) & Qt::ControlModifier)) {
        mModel.wheelScrolled(angleDelta, pixelDelta);
        return;
    }
    if (pixelDelta.y() > 0 || angleDelta.y() > 0)
        setIconSize(mIconSize + FolderGridLayout::kZoomStep);
    else if (pixelDelta.y() < 0 || angleDelta.y() < 0)
        setIconSize(mIconSize - FolderGridLayout::kZoomStep);
}

// ThumbnailView::rubberBandChanged handler: items whose cell the band
// touches are added to the selection held at its start; with Ctrl they
// toggle against it.
void FolderGridController::updateRubberBand(QPointF position, Qt::KeyboardModifiers modifiers) {
    const qreal offset = mModel.viewOffset();
    const QRectF content =
        QRectF(mRubberBandOrigin, QPointF(position.x(), position.y() + offset)).normalized();
    mRubberBand = content.translated(0.0, -offset);
    emit rubberBandChanged();

    QList<int> selection = mRubberBandStartSelection;
    const bool toggle = modifiers & Qt::ControlModifier;
    for (const int index : rubberBandHits(content)) {
        if (toggle && mRubberBandStartSelection.contains(index))
            selection.removeAll(index);
        else if (!selection.contains(index))
            selection.append(index);
    }
    std::ranges::sort(selection);
    if (selection != mModel.selection())
        mModel.select(selection);
}

QList<int> FolderGridController::rubberBandHits(const QRectF &content) const {
    QList<int> hits;
    if (mMasonryLayout) {
        for (const int index : mMasonryLayout->itemsIn(content)) {
            if (checkRange(index))
                hits.append(index);
        }
        return hits;
    }
    const int columns = qMax(1, mLayout.columns);
    const int cellHeight = qMax(1, mLayout.cellHeight());
    const int firstRow =
        qMax(0, static_cast<int>(std::floor((content.top() - mLayout.top) / cellHeight)));
    const int lastRow = static_cast<int>(std::floor((content.bottom() - mLayout.top) / cellHeight));
    for (int row = firstRow; row <= lastRow; ++row) {
        for (int column = 0; column < columns; ++column) {
            const int index = row * columns + column;
            if (!checkRange(index))
                break;
            if (mLayout.itemRect(index).intersects(content))
                hits.append(index);
        }
    }
    return hits;
}

void FolderGridController::endRubberBand() {
    if (!mRubberBandActive)
        return;
    mRubberBandActive = false;
    mRubberBandStartSelection.clear();
    if (mRubberBand.isNull())
        return;
    mRubberBand = {};
    emit rubberBandChanged();
}

//------------------------------------------------------------------------------
// Keyboard (FolderGridView::keyPressEvent())

bool FolderGridController::keyPressed(int key, int modifiers) {
    const auto keyboardModifiers = Qt::KeyboardModifiers::fromInt(modifiers);
    // ThumbnailView::keyPressEvent(): Shift anchors a range.
    if (key == Qt::Key_Shift) {
        mModel.beginRangeSelection();
        return true;
    }
    if ((keyboardModifiers & Qt::ShiftModifier) && !mModel.rangeSelectionActive())
        mModel.beginRangeSelection();
    return false;
}

void FolderGridController::activateCurrent() {
    mModel.activate(current());
}

void FolderGridController::keyReleased(int key) {
    if (key == Qt::Key_Shift)
        mModel.endRangeSelection();
}

void FolderGridController::focusLost() {
    mModel.endRangeSelection();
    endRubberBand();
}

bool FolderGridController::checkRange(int index) const {
    return index >= 0 && index < mModel.itemCount();
}

int FolderGridController::current() const {
    return mModel.currentIndex();
}

int FolderGridController::itemAbove(int index) const {
    const int above = index - qMax(1, mLayout.columns);
    return checkRange(above) ? above : index;
}

int FolderGridController::itemBelow(int index) const {
    return qMin(mModel.itemCount() - 1, index + qMax(1, mLayout.columns));
}

int FolderGridController::columnOf(int index) const {
    return checkRange(index) ? index % qMax(1, mLayout.columns) : -1;
}

bool FolderGridController::sameRow(int one, int two) const {
    if (!checkRange(one) || !checkRange(two))
        return false;
    const int columns = qMax(1, mLayout.columns);
    return one / columns == two / columns;
}

void FolderGridController::resetColumnMemory() {
    mShiftedColumn = -1;
    mNavigationX = -1.0;
}

// The first move of a series remembers the horizontal centre of the tile it
// leaves, and each move lands on the tile of the target row nearest to it, so
// that a column of tiles that happen to line up is followed.
void FolderGridController::moveByRows(int rows) {
    const int from = current();
    if (!mMasonryLayout || !checkRange(from))
        return;
    const int row = mMasonryLayout->rowOf(from);
    const int target = qBound(0, row + rows, mMasonryLayout->rowCount() - 1);
    if (target == row)
        return;
    if (mNavigationX < 0.0)
        mNavigationX = mMasonryLayout->itemRect(from).center().x();
    const int item = mMasonryLayout->itemInRow(target, mNavigationX);
    if (checkRange(item))
        selectOrExtend(item);
}

void FolderGridController::selectOrExtend(int index) {
    mPendingScrollRestore.reset();
    if (mModel.rangeSelectionActive())
        mModel.selectRangeTo(index);
    else
        mModel.select(index);
    mModel.scrollToItem(current());
}

void FolderGridController::selectAll() {
    QList<int> all;
    all.reserve(mModel.itemCount());
    for (int index = 0; index < mModel.itemCount(); ++index)
        all.append(index);
    // The current item goes last, so that it stays current.
    const int currentIndex = current();
    if (currentIndex >= 0)
        all.move(currentIndex, all.size() - 1);
    mModel.select(all);
}

void FolderGridController::selectAbove() {
    if (mMasonryLayout) {
        moveByRows(-1);
        return;
    }
    const int last = current();
    if (mModel.itemCount() == 0 || last < 0 || sameRow(0, last))
        return;
    int target = itemAbove(last);
    if (mShiftedColumn >= 0) {
        target += mShiftedColumn - columnOf(last);
        resetColumnMemory();
    }
    if (!checkRange(target))
        target = 0;
    selectOrExtend(target);
}

void FolderGridController::selectBelow() {
    if (mMasonryLayout) {
        moveByRows(1);
        return;
    }
    const int last = current();
    const int count = mModel.itemCount();
    if (count == 0 || last < 0 || sameRow(last, count - 1))
        return;
    resetColumnMemory();
    int target = itemBelow(last);
    if (!checkRange(target))
        target = count - 1;
    if (columnOf(target) != columnOf(last))
        mShiftedColumn = columnOf(last);
    selectOrExtend(target);
}

void FolderGridController::selectNext() {
    const int count = mModel.itemCount();
    if (count == 0 || current() == count - 1)
        return;
    resetColumnMemory();
    selectOrExtend(qMin(current() + 1, count - 1));
}

void FolderGridController::selectPrevious() {
    if (mModel.itemCount() == 0 || current() == 0)
        return;
    resetColumnMemory();
    selectOrExtend(qMax(current() - 1, 0));
}

void FolderGridController::pageUp() {
    if (mMasonryLayout) {
        moveByRows(-kPageRows);
        return;
    }
    const int last = current();
    if (mModel.itemCount() == 0 || last < 0 || sameRow(0, last))
        return;
    int target = last;
    for (int row = 0; row < kPageRows; ++row)
        target = itemAbove(target);
    if (mShiftedColumn >= 0) {
        target += mShiftedColumn - columnOf(target);
        resetColumnMemory();
    }
    selectOrExtend(target);
}

void FolderGridController::pageDown() {
    if (mMasonryLayout) {
        moveByRows(kPageRows);
        return;
    }
    const int last = current();
    const int count = mModel.itemCount();
    if (count == 0 || last < 0 || sameRow(last, count - 1))
        return;
    resetColumnMemory();
    int target = last;
    for (int row = 0; row < kPageRows; ++row)
        target = itemBelow(target);
    if (columnOf(target) != columnOf(last))
        mShiftedColumn = columnOf(last);
    selectOrExtend(target);
}

void FolderGridController::selectFirst() {
    if (mModel.itemCount() == 0)
        return;
    resetColumnMemory();
    selectOrExtend(0);
}

void FolderGridController::selectLast() {
    if (mModel.itemCount() == 0)
        return;
    resetColumnMemory();
    selectOrExtend(mModel.itemCount() - 1);
}

//------------------------------------------------------------------------------
// Drops and the context menu

bool FolderGridController::acceptsDropAction(int action) {
    const auto dropAction = static_cast<Qt::DropAction>(action);
    return dropAction == Qt::CopyAction || dropAction == Qt::MoveAction;
}

bool FolderGridController::canDropAt(QObject *source, int index) const {
    if (!checkRange(index) || index >= mModel.dirCount())
        return source == nullptr;
    return source == nullptr || !mModel.selection().contains(index);
}

int FolderGridController::effectiveDropTarget(int index) const {
    return checkRange(index) && index < mModel.dirCount() ? index : -1;
}

// FolderGridView::dragMoveEvent(): a new target removes the frame of the
// previous one; the presenter frames the new one if it is a directory.
void FolderGridController::dragMoved(int index) {
    const int target = checkRange(index) ? index : -1;
    if (target != mDragTarget)
        mModel.setDragHover(-1);
    mDragTarget = target;
    emit draggedOver(target);
}

void FolderGridController::dragLeft() {
    mDragTarget = -1;
    mModel.setDragHover(-1);
}

bool FolderGridController::requestDrop(const QList<QUrl> &urls, QObject *source, int index,
                                       QPointF position) {
    dragLeft();
    const bool hasLocalFile = std::ranges::any_of(urls, [](const QUrl &url) {
        return !url.toLocalFile().isEmpty();
    });
    if (!hasLocalFile || !canDropAt(source, index))
        return false;
    const int targetIndex = effectiveDropTarget(index);
    if (mFolderView.dropAction == SettingsEnums::FolderDropAction::Copy) {
        cancelPendingDrop();
        emit urlsDropped(urls, source, targetIndex, Qt::CopyAction);
        return true;
    }
    if (mFolderView.dropAction == SettingsEnums::FolderDropAction::Move) {
        cancelPendingDrop();
        emit urlsDropped(urls, source, targetIndex, Qt::MoveAction);
        return true;
    }
    mPendingDrop = PendingDrop{
        .urls = urls,
        .source = source,
        .hadSource = source != nullptr,
        .index = targetIndex,
    };
    emit dropMenuRequested(position);
    return true;
}

void FolderGridController::completePendingDrop(int action) {
    if (!mPendingDrop)
        return;
    const PendingDrop pending = *mPendingDrop;
    mPendingDrop.reset();
    if (pending.hadSource && !pending.source)
        return;
    if (!acceptsDropAction(action)) {
        qWarning() << "FolderGridController ignores a drop with action" << action;
        return;
    }
    emit urlsDropped(pending.urls, pending.source.data(), pending.index,
                     static_cast<Qt::DropAction>(action));
}

void FolderGridController::cancelPendingDrop() {
    if (!mPendingDrop)
        return;
    mPendingDrop.reset();
    emit dropMenuClosed();
}

void FolderGridController::openSelected() {
    emit openSelectedRequested();
}

void FolderGridController::requestBatchConversion() {
    emit batchConversionRequested();
}

void FolderGridController::requestAddToBatch() {
    emit batchAddRequested();
}

bool FolderGridController::isDirectoryItem(int index) const {
    return checkRange(index) && index < mModel.dirCount();
}

void FolderGridController::openDirectoryInNewTab(int index) {
    if (isDirectoryItem(index))
        emit openDirectoryInNewTabRequested(index);
}

void FolderGridController::openSelectedFolderInNewTab() {
    const QList<int> selection = mModel.selection();
    if (selection.size() == 1 && isDirectoryItem(selection.constFirst()))
        emit openDirectoryInNewTabRequested(selection.constFirst());
}
