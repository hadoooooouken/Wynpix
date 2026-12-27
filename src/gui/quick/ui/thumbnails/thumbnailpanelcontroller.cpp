#include "thumbnailpanelcontroller.h"

#include "gui/uimetrics.h"

#include <QFontMetrics>
#include <QtGlobal>

namespace Enums = SettingsEnums;

ThumbnailPanelController::ThumbnailPanelController(ThumbnailListModel &model,
                                                   const UiSettingsSnapshot &settings,
                                                   QObject *parent)
    : QObject(parent), mModel(model), mMasonry(model) {
    mHideTimer.setSingleShot(true);
    connect(&mHideTimer, &QTimer::timeout, this, &ThumbnailPanelController::onHideTimeout);
    connect(&mMasonry, &StripMasonryController::layoutChanged, this,
            &ThumbnailPanelController::onMasonryLayoutChanged);
    applySettings(settings);
}

ThumbnailListModel *ThumbnailPanelController::model() {
    return &mModel;
}

bool ThumbnailPanelController::isEnabled() const {
    return mPanel.enabled;
}

bool ThumbnailPanelController::isCreationAllowed() const {
    return mCreationAllowed;
}

bool ThumbnailPanelController::isShown() const {
    return mShown;
}

bool ThumbnailPanelController::isAnimated() const {
    return mAnimated;
}

bool ThumbnailPanelController::isPinned() const {
    return mPinned;
}

bool ThumbnailPanelController::isDocked() const {
    return mDocked;
}

Enums::PanelPosition ThumbnailPanelController::position() const {
    return mPanel.position;
}

ThumbnailStripLayout ThumbnailPanelController::layout() const {
    return mLayout;
}

StripMasonryController *ThumbnailPanelController::masonry() {
    return &mMasonry;
}

bool ThumbnailPanelController::isExitButtonVisible() const {
    return mExitButtonVisible;
}

bool ThumbnailPanelController::isTopHeaderVisible() const {
    return mTopHeaderVisible;
}

int ThumbnailPanelController::topHeaderHeight() const {
    return mTopHeaderHeight;
}

int ThumbnailPanelController::panelExtent() const {
    return mPanelExtent;
}

int ThumbnailPanelController::previewSize() const {
    return mPanel.previewsSize;
}

bool ThumbnailPanelController::canIncreasePreviewSize() const {
    return mPanel.previewsSize < SettingsScales::kMaxPanelSizePixels;
}

bool ThumbnailPanelController::canDecreasePreviewSize() const {
    return mPanel.previewsSize > SettingsScales::kMinPanelSizePixels;
}

int ThumbnailPanelController::slideDistance() const {
    return kSlideDistancePx;
}

int ThumbnailPanelController::animationInDuration() const {
    return kAnimationInDurationMs;
}

int ThumbnailPanelController::animationOutDuration() const {
    return kAnimationOutDurationMs;
}

QRectF ThumbnailPanelController::panelRect() const {
    const qreal extent = mPanelExtent;
    const qreal width = mWindowSize.width();
    const qreal height = mWindowSize.height();
    switch (mPanel.position) {
    case Enums::PanelPosition::Top:
        return {0.0, 0.0, width, extent};
    case Enums::PanelPosition::Bottom:
        return {0.0, height - extent, width, extent};
    case Enums::PanelPosition::Left:
        return {0.0, 0.0, extent, height};
    case Enums::PanelPosition::Right:
        return {width - extent, 0.0, extent, height};
    }
    return {};
}

//------------------------------------------------------------------------------
// Application state

void ThumbnailPanelController::applySettings(const UiSettingsSnapshot &settings) {
    const bool wasEnabled = mPanel.enabled;
    const Enums::PanelPosition previousPosition = mPanel.position;
    const int previousPreviewSize = mPanel.previewsSize;
    mPanel = settings.panel;
    mViewer = settings.viewer;
    if (wasEnabled != mPanel.enabled) {
        emit enabledChanged();
        if (!mPanel.enabled) {
            cancelHide();
            setShown(false, false);
        }
    }
    updateLayout();
    if (previousPosition != mPanel.position)
        emit positionChanged();
    if (previousPreviewSize != mPanel.previewsSize)
        emit previewSizeChanged();
    configureModel();
    updateExitButton();
    updateTopHeaderAndExtent();
    setPinned(mPanel.pinned);
}

void ThumbnailPanelController::setLabelFont(const QFont &font) {
    if (mLabelFont == font)
        return;
    mLabelFont = font;
    updateLayout();
    updateTopHeaderAndExtent();
    configureModel();
}

void ThumbnailPanelController::setDevicePixelRatio(qreal ratio) {
    if (qFuzzyCompare(mDevicePixelRatio, ratio))
        return;
    mDevicePixelRatio = ratio;
    configureModel();
}

void ThumbnailPanelController::allowCreation() {
    if (mCreationAllowed)
        return;
    mCreationAllowed = true;
    emit creationAllowedChanged();
}

// Switching between window and fullscreen hides a floating panel.
void ThumbnailPanelController::setFullscreen(bool fullscreen) {
    if (mFullscreen == fullscreen)
        return;
    mFullscreen = fullscreen;
    hideNow();
    updateExitButton();
    updateTopHeaderAndExtent();
    updateModelPrefetch();
}

void ThumbnailPanelController::setFolderViewActive(bool active) {
    if (mFolderViewActive == active)
        return;
    mFolderViewActive = active;
    if (active)
        hideNow();
}

void ThumbnailPanelController::setWindowSize(QSizeF size) {
    if (mWindowSize == size)
        return;
    mWindowSize = size;
    updatePinnedVisibility();
    updateModelPrefetch();
}

void ThumbnailPanelController::pointerMoved(QPointF position, Qt::MouseButtons buttons) {
    mPointerPosition = position;
    mPointerInWindow = true;
    if (mPinned || !mPanel.enabled || mFolderViewActive)
        return;
    const QRectF trigger = panelRect();
    // A press there (a drag of the image, a zoom) does not bring the panel.
    if (buttons != Qt::NoButton) {
        if (trigger.contains(position))
            mAvoidShow = true;
        return;
    }
    if (!mInteractionEnabled)
        return;

    const QRectF hoverArea =
        trigger.adjusted(-kHoverMarginPx, -kHoverMarginPx, kHoverMarginPx, kHoverMarginPx);
    if (hoverArea.contains(position))
        cancelHide();
    if (hoverShowAllowed() && trigger.contains(position) && !mAvoidShow)
        setShown(true, true);
    if (mShown && !hoverArea.contains(position))
        scheduleHide(HideSource::PointerExit);
    if (!trigger.contains(position))
        mAvoidShow = false;
}

void ThumbnailPanelController::pointerLeftWindow() {
    mPointerInWindow = false;
    mAvoidShow = false;
    scheduleHide(HideSource::WindowExit);
}

void ThumbnailPanelController::hideNow() {
    if (mPinned)
        return;
    cancelHide();
    setShown(false, false);
}

void ThumbnailPanelController::setInteractionEnabled(bool enabled) {
    mInteractionEnabled = enabled;
    if (!enabled)
        hideNow();
}

//------------------------------------------------------------------------------
// QML

void ThumbnailPanelController::togglePinned() {
    const bool pinned = !mPinned;
    setPinned(pinned);
    emit pinRequested(pinned);
}

void ThumbnailPanelController::toggleMasonry() {
    const bool enabled = !mPanel.masonry;
    mPanel.masonry = enabled;
    // The model follows through onMasonryLayoutChanged().
    updateLayout();
    emit masonryRequested(enabled);
}

void ThumbnailPanelController::increasePreviewSize() {
    stepPreviewSize(kPreviewSizeStepPx);
}

void ThumbnailPanelController::decreasePreviewSize() {
    stepPreviewSize(-kPreviewSizeStepPx);
}

void ThumbnailPanelController::setAnimationRunning(bool running) {
    mModel.setLoadingBlocked(running);
}

void ThumbnailPanelController::requestMinimize() {
    if (!mFullscreen)
        return;
    hideNow();
    emit minimizeRequested();
}

void ThumbnailPanelController::requestRestoreWindowed() {
    if (!mFullscreen)
        return;
    emit restoreWindowedRequested();
}

void ThumbnailPanelController::requestWindowClose() {
    if (!mFullscreen)
        return;
    hideNow();
    emit closeWindowRequested();
}

QColor ThumbnailPanelController::labelTextColor(const QColor &background) const {
    return thumbnailLabelColor(background);
}

//------------------------------------------------------------------------------

bool ThumbnailPanelController::isSizeAllowed() const {
    return mWindowSize.width() >= kMinimumWindowWidth &&
           mWindowSize.height() >= kMinimumWindowHeight;
}

bool ThumbnailPanelController::hoverShowAllowed() const {
    return mPanel.enabled && (mFullscreen || !mPanel.fullscreenOnly) && isSizeAllowed();
}

// A pinned panel shows in any window mode (updatePinnedVisibility()).
bool ThumbnailPanelController::showPossible() const {
    return hoverShowAllowed() || (mPanel.enabled && mPinned && isSizeAllowed());
}

// Thumbnails for a panel that cannot appear would be wasted work.
void ThumbnailPanelController::updateModelPrefetch() {
    mModel.setInactivePrefetch(showPossible());
}

void ThumbnailPanelController::setShown(bool shown, bool animated) {
    if (mShown == shown)
        return;
    mShown = shown;
    mAnimated = animated;
    emit shownChanged();
    updateDocked();
}

void ThumbnailPanelController::setPinned(bool pinned) {
    if (mPinned != pinned) {
        mPinned = pinned;
        if (pinned)
            cancelHide();
        emit pinnedChanged();
    }
    updatePinnedVisibility();
    updateDocked();
    updateModelPrefetch();
}

// DocumentWidget::updatePanelVisibility(): a small window hides the panel, a
// pinned panel shows when the window is large enough again.
void ThumbnailPanelController::updatePinnedVisibility() {
    if (!mPanel.enabled)
        return;
    if (!isSizeAllowed()) {
        cancelHide();
        setShown(false, false);
    } else if (mPinned) {
        setShown(true, false);
    }
}

void ThumbnailPanelController::updateDocked() {
    const bool docked = mPanel.enabled && mPinned && mShown;
    if (mDocked == docked)
        return;
    mDocked = docked;
    emit dockedChanged();
}

void ThumbnailPanelController::updateExitButton() {
    const bool visible = mFullscreen && (mPanel.position == Enums::PanelPosition::Top ||
                                         mPanel.position == Enums::PanelPosition::Right);
    if (mExitButtonVisible == visible)
        return;
    mExitButtonVisible = visible;
    emit exitButtonVisibleChanged();
}

void ThumbnailPanelController::updateTopHeaderAndExtent() {
    const bool topHeaderVisible =
        mPanel.enabled && mFullscreen && mPanel.position == Enums::PanelPosition::Top;
    const int topHeaderHeight =
        topHeaderVisible ? UiMetrics::controlMetricsFor(mLabelFont).topPanelHeight : 0;
    if (topHeaderVisible != mTopHeaderVisible || topHeaderHeight != mTopHeaderHeight) {
        mTopHeaderVisible = topHeaderVisible;
        mTopHeaderHeight = topHeaderHeight;
        emit topHeaderChanged();
    }
    const int extent = mLayout.panelExtent + mTopHeaderHeight;
    if (extent != mPanelExtent) {
        mPanelExtent = extent;
        emit panelExtentChanged();
    }
}

void ThumbnailPanelController::updateLayout() {
    const ThumbnailStripLayout layout = thumbnailStripLayoutFor({
        .previewsSize = mPanel.previewsSize,
        .style = mPanel.style,
        .position = mPanel.position,
        .textHeight = QFontMetrics(mLabelFont).height(),
        // A panel that is off needs no sizes of the images.
        .masonry = mPanel.masonry && mPanel.enabled,
    });
    if (layout == mLayout)
        return;
    mLayout = layout;
    emit layoutChanged();
    updateTopHeaderAndExtent();
    // The masonry strip lays its tiles out for the new geometry; the model
    // follows through onMasonryLayoutChanged().
    mMasonry.setStripLayout(mLayout);
}

// ThumbnailStrip::readSettings() and ThumbnailView: thumbnails are requested
// for the image area times the device pixel ratio. The masonry strip requests
// them in the box of its lane (StripMasonryLayout::thumbnailBoxFor()), in which
// every image is made at the size of its tile, so it is drawn without a resize
// and never enlarged; its folders are made at the size of their tile. The rows
// of the masonry layout replace the uniform ones, which are left empty so that
// only the rows differ while the layout follows the sizes of the images.
void ThumbnailPanelController::configureModel() {
    const std::shared_ptr<const StripMasonryLayout> masonryLayout = mMasonry.layout();
    const bool masonry = mLayout.masonry && masonryLayout;
    QSize target = mLayout.imageTargetSize(mDevicePixelRatio);
    QSize folderTarget;
    QList<QSize> itemTargets;
    std::shared_ptr<const ItemRows> rows;
    if (masonry) {
        target = StripMasonryLayout::thumbnailBoxFor(mLayout.horizontal, mLayout.laneExtent,
                                                      mDevicePixelRatio);
        folderTarget = StripMasonryLayout::folderThumbnailBoxFor(
            mLayout.horizontal, mLayout.laneExtent, mDevicePixelRatio);
        itemTargets = mPanel.autoThumbnailResolution
                          ? masonryLayout->targetSizesFor(mDevicePixelRatio)
                          : QList<QSize>();
        rows = masonryLayout;
    }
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
        .horizontal = mLayout.horizontal,
        .itemExtent = masonry ? 0 : mLayout.itemExtent(),
        .rows = rows,
        .thumbnailSize = mLayout.thumbnailSize,
        .centerSelection = mPanel.centerSelection,
        .smoothScroll = mViewer.smoothScroll,
        .wheelSpeed = mViewer.mouseScrollingSpeed,
        .trackpadDetection = mViewer.trackpadDetection,
    });
}

void ThumbnailPanelController::onMasonryLayoutChanged(const StripScrollAnchor &anchor) {
    configureModel();
    mMasonry.restoreAnchor(anchor);
}

void ThumbnailPanelController::stepPreviewSize(int delta) {
    if ((delta > 0 && !canIncreasePreviewSize()) || (delta < 0 && !canDecreasePreviewSize()))
        return;
    const int snapped =
        SettingsScales::snapped(mPanel.previewsSize + delta, SettingsScales::kPanelSizePixelsPerStep);
    const int target = qBound(SettingsScales::kMinPanelSizePixels, snapped,
                              SettingsScales::kMaxPanelSizePixels);
    mPanel.previewsSize = target;
    updateLayout();
    // Uniform mode does not trigger onMasonryLayoutChanged(); masonry mode skips duplicate configure.
    configureModel();
    emit previewSizeChanged();
    emit previewSizeRequested(target);
}

void ThumbnailPanelController::scheduleHide(HideSource source) {
    if (mPinned || !mShown)
        return;
    // A window exit gets one full delay; the leave and deactivation that
    // follow each other do not extend it again.
    const bool windowExitNeedsFullDelay =
        source == HideSource::WindowExit && mHideSource != HideSource::WindowExit;
    if (mHideTimer.isActive() && !windowExitNeedsFullDelay)
        return;
    mHideSource = source;
    const int delayMs = source == HideSource::WindowExit
                            ? qMax(mPanel.hideDelayMs, kWindowExitMinimumHideDelayMs)
                            : mPanel.hideDelayMs;
    mHideTimer.start(delayMs);
}

void ThumbnailPanelController::cancelHide() {
    mHideTimer.stop();
    mHideSource = HideSource::None;
}

void ThumbnailPanelController::onHideTimeout() {
    mHideSource = HideSource::None;
    if (mPinned)
        return;
    // The pointer rests on the panel.
    if (mPointerInWindow && panelRect().contains(mPointerPosition))
        return;
    setShown(false, true);
}
