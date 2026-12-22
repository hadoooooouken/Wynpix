#include "mainwindowshell.h"

#include <QDebug>

#include <algorithm>
#include <cmath>

bool MainWindowShell::folderViewActive() const {
    return mFolderViewActive;
}

void MainWindowShell::setFolderViewActive(bool active) {
    if (mFolderViewActive == active)
        return;
    const qreal previousOpacity = backgroundOpacity();
    mFolderViewActive = active;
    emit folderViewActiveChanged();
    notifyBackgroundOpacity(previousOpacity);
}

bool MainWindowShell::fullscreen() const {
    return mFullscreen;
}

void MainWindowShell::setFullscreen(bool fullscreen) {
    if (mFullscreen == fullscreen)
        return;
    const qreal previousOpacity = backgroundOpacity();
    mFullscreen = fullscreen;
    emit fullscreenChanged();
    notifyBackgroundOpacity(previousOpacity);
}

qreal MainWindowShell::backgroundOpacity() const {
    if (mFolderViewActive || (mFullscreen && mOpaqueFullscreenBackground))
        return opaque;
    return mConfiguredBackgroundOpacity;
}

void MainWindowShell::setConfiguredBackgroundOpacity(qreal opacity) {
    if (!std::isfinite(opacity)) {
        qWarning() << "MainWindowShell: the window opacity" << opacity
                   << "is not finite; the previous value is kept";
        return;
    }
    const qreal bounded = std::clamp(opacity, transparent, opaque);
    if (mConfiguredBackgroundOpacity == bounded)
        return;
    const qreal previousOpacity = backgroundOpacity();
    mConfiguredBackgroundOpacity = bounded;
    notifyBackgroundOpacity(previousOpacity);
}

bool MainWindowShell::opaqueFullscreenBackground() const {
    return mOpaqueFullscreenBackground;
}

void MainWindowShell::setOpaqueFullscreenBackground(bool opaqueFullscreen) {
    if (mOpaqueFullscreenBackground == opaqueFullscreen)
        return;
    const qreal previousOpacity = backgroundOpacity();
    mOpaqueFullscreenBackground = opaqueFullscreen;
    notifyBackgroundOpacity(previousOpacity);
}

bool MainWindowShell::translucentWindow() const {
    return mTranslucentWindow;
}

void MainWindowShell::setTranslucentWindow(bool translucent) {
    if (mTranslucentWindow == translucent)
        return;
    mTranslucentWindow = translucent;
    emit translucentWindowChanged();
}

void MainWindowShell::notifyBackgroundOpacity(qreal previous) {
    if (backgroundOpacity() != previous)
        emit backgroundOpacityChanged();
}

void MainWindowShell::dropUrls(const QList<QUrl> &urls, QObject *source) {
    if (urls.isEmpty()) {
        qWarning() << "MainWindowShell: a drop without URLs was ignored";
        return;
    }
    emit urlsDropped(urls, source);
}

void MainWindowShell::requestFullscreenDragMove(const QPointF &globalPos) {
    if (!mFullscreen)
        return;
    emit fullscreenDragMoveRequested(globalPos);
}
