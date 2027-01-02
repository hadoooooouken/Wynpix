#include "fullscreenchromecontroller.h"

#include <QLocale>

namespace {
// The controls stay out of the way of a panel at the top or right.
bool controlsAllowedWith(const PanelSettings &panel) {
    return !panel.enabled || panel.position == SettingsEnums::PanelPosition::Bottom ||
           panel.position == SettingsEnums::PanelPosition::Left;
}
} // namespace

FullscreenChromeController::FullscreenChromeController(QObject *parent) : QObject(parent) {
    mInfoBarTimer.setSingleShot(true);
    mInfoBarTimer.setInterval(kHideTimeoutMs);
    mControlsTimer.setSingleShot(true);
    mControlsTimer.setInterval(kHideTimeoutMs);
    connect(&mInfoBarTimer, &QTimer::timeout, this, &FullscreenChromeController::onInfoBarTimeout);
    connect(&mControlsTimer, &QTimer::timeout, this, &FullscreenChromeController::onControlsTimeout);
    updateTexts();
}

bool FullscreenChromeController::isInfoBarActive() const {
    return mInfoBarActive;
}

bool FullscreenChromeController::isInfoBarShown() const {
    return mInfoBarShown;
}

bool FullscreenChromeController::areControlsActive() const {
    return mControlsActive;
}

bool FullscreenChromeController::areControlsShown() const {
    return mControlsShown;
}

QString FullscreenChromeController::positionText() const {
    return mText.position;
}

QString FullscreenChromeController::nameText() const {
    return mText.name;
}

QString FullscreenChromeController::detailsText() const {
    return mText.details;
}

qreal FullscreenChromeController::topEdgeTriggerPx() const {
    return kTopEdgeTriggerPx;
}

void FullscreenChromeController::setFullscreen(bool fullscreen) {
    if (mFullscreen == fullscreen)
        return;
    mFullscreen = fullscreen;
    updateActive();
}

void FullscreenChromeController::applySettings(const UiSettingsSnapshot &settings) {
    const bool infoBarEnabled = settings.overlays.infoBarFullscreen;
    const bool controlsAllowed = controlsAllowedWith(settings.panel);
    if (infoBarEnabled == mInfoBarEnabled && controlsAllowed == mControlsAllowed)
        return;
    mInfoBarEnabled = infoBarEnabled;
    mControlsAllowed = controlsAllowed;
    updateActive();
}

void FullscreenChromeController::setFileInfo(const ShellFileInfo &info) {
    mInfo = info;
    updateTexts();
    if (mInfoBarActive)
        showInfoBar();
    if (mControlsActive)
        showControls();
}

void FullscreenChromeController::setViewMode(ViewMode mode) {
    if (mViewMode == mode)
        return;
    mViewMode = mode;
    updateTexts();
    updateActive();
}

void FullscreenChromeController::setTopPanelShown(bool shown) {
    if (mTopPanelShown == shown)
        return;
    mTopPanelShown = shown;
    if (mTopPanelShown) {
        mInfoBarTimer.stop();
        setInfoBarShown(false);
    }
}

void FullscreenChromeController::toggleInfoBar() {
    if (!mFullscreen)
        return;
    mInfoBarEnabled = !mInfoBarEnabled;
    emit infoBarSettingToggled(mInfoBarEnabled);
    updateActive();
}

void FullscreenChromeController::pointerMoved(QPointF position) {
    if (!mFullscreen || mViewMode == MODE_FOLDERVIEW) {
        mPointerAtTopEdge = false;
        return;
    }
    const bool atTopEdge = position.y() >= 0.0 && position.y() <= kTopEdgeTriggerPx;
    if (!atTopEdge) {
        releaseTopEdge();
        return;
    }
    mPointerAtTopEdge = true;
    if (mInfoBarActive)
        showInfoBar();
    if (mControlsActive)
        showControls();
}

void FullscreenChromeController::pointerLeft() {
    releaseTopEdge();
}

void FullscreenChromeController::setControlsHovered(bool hovered) {
    mControlsHovered = hovered;
    if (!mControlsActive)
        return;
    if (hovered) {
        mControlsTimer.stop();
        setControlsShown(true);
    } else if (!mPointerAtTopEdge) {
        mControlsTimer.start();
    }
}

void FullscreenChromeController::requestMinimize() {
    if (!mFullscreen)
        return;
    releaseTopEdge();
    setControlsHovered(false);
    emit minimizeRequested();
}

void FullscreenChromeController::requestRestoreWindowed() {
    if (!mFullscreen)
        return;
    releaseTopEdge();
    emit restoreWindowedRequested();
}

void FullscreenChromeController::requestWindowClose() {
    if (!mFullscreen)
        return;
    releaseTopEdge();
    setControlsHovered(false);
    emit closeWindowRequested();
}

void FullscreenChromeController::updateActive() {
    const bool inViewer = mFullscreen && mViewMode != MODE_FOLDERVIEW;
    if (!inViewer)
        mPointerAtTopEdge = false;
    const bool infoBarActive = inViewer && mInfoBarEnabled;
    const bool controlsActive = inViewer && mControlsAllowed;
    if (infoBarActive != mInfoBarActive) {
        mInfoBarActive = infoBarActive;
        emit infoBarActiveChanged();
        if (mInfoBarActive) {
            showInfoBar();
        } else {
            mInfoBarTimer.stop();
            setInfoBarShown(false);
        }
    }
    if (controlsActive != mControlsActive) {
        mControlsActive = controlsActive;
        emit controlsActiveChanged();
        if (mControlsActive) {
            showControls();
        } else {
            mControlsTimer.stop();
            mControlsHovered = false;
            setControlsShown(false);
        }
    }
}

void FullscreenChromeController::updateTexts() {
    const FullscreenInfoText text = fullscreenInfoFor(mInfo, mViewMode, QLocale());
    if (text == mText)
        return;
    mText = text;
    emit infoTextChanged();
}

void FullscreenChromeController::showInfoBar() {
    if (mTopPanelShown)
        return;
    setInfoBarShown(true);
    if (mPointerAtTopEdge)
        mInfoBarTimer.stop();
    else
        mInfoBarTimer.start();
}

void FullscreenChromeController::showControls() {
    setControlsShown(true);
    if (mControlsHovered || mPointerAtTopEdge)
        mControlsTimer.stop();
    else
        mControlsTimer.start();
}

void FullscreenChromeController::releaseTopEdge() {
    if (!mPointerAtTopEdge)
        return;
    mPointerAtTopEdge = false;
    if (mInfoBarActive && mInfoBarShown && !mTopPanelShown)
        mInfoBarTimer.start();
    if (mControlsActive && mControlsShown && !mControlsHovered)
        mControlsTimer.start();
}

void FullscreenChromeController::setInfoBarShown(bool shown) {
    if (mInfoBarShown == shown)
        return;
    mInfoBarShown = shown;
    emit infoBarShownChanged();
}

void FullscreenChromeController::setControlsShown(bool shown) {
    if (mControlsShown == shown)
        return;
    mControlsShown = shown;
    emit controlsShownChanged();
}

void FullscreenChromeController::onInfoBarTimeout() {
    if (mPointerAtTopEdge)
        return;
    setInfoBarShown(false);
}

void FullscreenChromeController::onControlsTimeout() {
    if (mControlsHovered || mPointerAtTopEdge)
        return;
    setControlsShown(false);
}
