#include "windowstatecontroller.h"

#include <QDebug>
#include <QGuiApplication>
#include <QMetaObject>
#include <QScreen>
#include <QWindow>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

namespace {
constexpr qreal kPercent = 100.0;

// A saved geometry that no longer meets any display (a monitor was removed)
// is centred on the primary display instead of opening off-screen.
QRect visibleGeometry(const QRect &saved) {
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (const QScreen *screen : screens) {
        if (screen->availableGeometry().intersects(saved))
            return saved;
    }
    const QScreen *primary = QGuiApplication::primaryScreen();
    if (!primary)
        return saved;
    QRect moved = saved;
    moved.moveCenter(primary->availableGeometry().center());
    return moved;
}
} // namespace

QRect windowGeometryFittingContent(const ContentFitRequest &request) {
    QSize limit = request.availableGeometry.size() * (request.limitPercent / kPercent);
    limit.setHeight(limit.height() - request.frameHeight);
    QSize size = request.contentSize;
    if (size.isEmpty())
        size = limit;
    else if (size.width() > limit.width() || size.height() > limit.height())
        size.scale(limit, Qt::KeepAspectRatio);
    QRect geometry(QPoint(), size);
    geometry.moveCenter(request.availableGeometry.center());
    geometry.translate(0, request.frameHeight / 2);
    return geometry;
}

WindowStateController::WindowStateController(QWindow &window,
                                             const WindowPlacement &saved,
                                             QObject *parent)
    : QObject(parent),
      window(window),
      current(saved) {
    placementSettleTimer.setSingleShot(true);
    placementSettleTimer.setInterval(kPlacementSettleDelayMs);
    connect(&placementSettleTimer, &QTimer::timeout, this,
            &WindowStateController::onPlacementSettled);

    connect(&window, &QWindow::xChanged, this, &WindowStateController::onGeometryChanged);
    connect(&window, &QWindow::yChanged, this, &WindowStateController::onGeometryChanged);
    connect(&window, &QWindow::widthChanged, this, &WindowStateController::onGeometryChanged);
    connect(&window, &QWindow::heightChanged, this, &WindowStateController::onGeometryChanged);
    connect(&window, &QWindow::windowStateChanged, this,
            [this]() { onWindowStateChanged(this->window.windowStates()); });
    connect(&window, &QWindow::screenChanged, this, &WindowStateController::onScreenChanged);

    restorePlacement();
    observeScreen(window.screen() ? window.screen() : targetScreen());
}

bool WindowStateController::isFullscreen() const {
    return fullscreen;
}

bool WindowStateController::isTaskbarShownInFullscreen() const {
    return showTaskbarInFullscreen;
}

WindowPlacement WindowStateController::placement() const {
    return current;
}

void WindowStateController::setShowTaskbarInFullscreen(bool show) {
    if (showTaskbarInFullscreen == show)
        return;
    showTaskbarInFullscreen = show;
    if (fullscreen && !window.windowStates().testFlag(Qt::WindowMinimized))
        applyFullscreenGeometry();
}

void WindowStateController::showFullscreen() {
    QScreen *screen = targetScreen();
    if (!screen) {
        qWarning() << "WindowStateController: no display for fullscreen; showing"
                      " the window windowed";
        showWindowed();
        return;
    }
    // Keep the windowed placement for the way back; not saved on the very
    // first show (the window has no placement of its own yet).
    if (window.isVisible() && !fullscreen)
        savePlacement();

    const bool entering = !fullscreen;
    // Un-maximizing a shown window plays the DWM restore animation towards
    // the saved normal geometry before the window covers the display.
    if (entering && window.isVisible())
        setTransitionsSuppressed(true);
    fullscreen = true;
    minimizedInFullscreen = false;
    placementSettleTimer.stop();
    // A maximized window would keep its maximized geometry.
    window.setWindowStates(Qt::WindowNoState);
    setFrameless(true);
    window.setGeometry(targetFullscreenGeometry(*screen));
    window.setVisible(true);
    ensureFramelessMinimizeStyle();
    observeScreen(window.screen() ? window.screen() : screen);
    if (entering)
        emit fullscreenChanged(true);
}

void WindowStateController::showWindowed() {
    const bool leaving = fullscreen;
    fullscreen = false;
    minimizedInFullscreen = false;
    setFrameless(false);
    if (leaving)
        restorePlacement();
    window.setVisible(true);
    if (leaving) {
        syncWindowIcon();
        // The DWM transitions come back once the restored placement has
        // rested (onPlacementSettled()), so re-maximizing is not animated.
        placementSettleTimer.start();
        emit fullscreenChanged(false);
    } else {
        // The display layout may have changed while the window was hidden
        // (standby); re-applying the placement is not needed for that.
        updateDisplay();
    }
}

void WindowStateController::toggleFullscreen() {
    if (fullscreen)
        showWindowed();
    else
        showFullscreen();
}

void WindowStateController::showMinimized() {
    if (fullscreen)
        ensureFramelessMinimizeStyle();
    window.showMinimized();
}

void WindowStateController::fitToContent(QSize contentSize, int limitPercent) {
    if (fullscreen || window.windowStates() != Qt::WindowNoState)
        return;
    const QScreen *screen = targetScreen();
    if (!screen) {
        qWarning() << "WindowStateController: no display to fit the window to";
        return;
    }
    const QMargins frame = window.frameMargins();
    const QRect geometry = windowGeometryFittingContent({
        .contentSize = contentSize,
        .availableGeometry = screen->availableGeometry(),
        .limitPercent = limitPercent,
        .frameHeight = frame.top() + frame.bottom(),
    });
    window.setGeometry(geometry);
    // A shown window reports the new geometry once it has rested.
    if (!window.isVisible()) {
        current.geometry = geometry;
        emit placementChanged(current);
    }
}

void WindowStateController::savePlacement() {
    placementSettleTimer.stop();
    if (window.isVisible() && !fullscreen && window.windowStates() == Qt::WindowNoState)
        current.geometry = window.geometry();
    updateDisplay();
    emit placementChanged(current);
}

QRect WindowStateController::targetFullscreenGeometry(const QScreen &screen) const {
    return showTaskbarInFullscreen ? screen.availableGeometry() : screen.geometry();
}

void WindowStateController::applyFullscreenGeometry() {
    QScreen *screen = targetScreen();
    if (!screen)
        return;
    const QRect target = targetFullscreenGeometry(*screen);
    if (window.geometry() != target)
        window.setGeometry(target);
}

// Changing the flags of a native window restyles it; only real changes are
// applied.
void WindowStateController::setFrameless(bool frameless) {
    if (window.flags().testFlag(Qt::FramelessWindowHint) == frameless) {
        if (frameless)
            ensureFramelessMinimizeStyle();
        return;
    }
    Qt::WindowFlags flags = window.flags();
    flags.setFlag(Qt::FramelessWindowHint, frameless);
    window.setFlags(flags);
    if (frameless)
        ensureFramelessMinimizeStyle();
}

void WindowStateController::ensureFramelessMinimizeStyle() {
    if (!window.handle())
        return;
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd || !IsWindow(hwnd))
        return;
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style == 0)
        return;
    const LONG_PTR updated = (style | WS_MINIMIZEBOX | WS_SYSMENU) & ~WS_CAPTION;
    if (updated == style)
        return;
    SetWindowLongPtrW(hwnd, GWL_STYLE, updated);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void WindowStateController::syncWindowIcon() {
    if (!window.handle())
        return;
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd || !IsWindow(hwnd))
        return;
    const LRESULT smallIcon = static_cast<LRESULT>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    if (smallIcon != 0)
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, smallIcon);
    const LRESULT bigIcon = static_cast<LRESULT>(GetClassLongPtrW(hwnd, GCLP_HICON));
    if (bigIcon != 0)
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, bigIcon);
}

void WindowStateController::setTransitionsSuppressed(bool suppressed) {
    if (transitionsSuppressed == suppressed)
        return;
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd) {
        qWarning() << "WindowStateController: the window has no native handle; DWM"
                      " transitions stay"
                   << (transitionsSuppressed ? "disabled" : "enabled");
        return;
    }
    const BOOL disabled = suppressed ? TRUE : FALSE;
    const HRESULT result = DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED,
                                                 &disabled, sizeof(disabled));
    if (FAILED(result)) {
        qWarning() << "WindowStateController: DWM could not"
                   << (suppressed ? "disable" : "enable") << "the window transitions, HRESULT"
                   << Qt::hex << static_cast<quint32>(result);
        return;
    }
    transitionsSuppressed = suppressed;
}

void WindowStateController::restorePlacement() {
    window.setGeometry(visibleGeometry(current.geometry));
    window.setWindowStates(current.maximized ? Qt::WindowMaximized : Qt::WindowNoState);
}

void WindowStateController::observeScreen(QScreen *screen) {
    if (observedScreen == screen)
        return;
    disconnect(availableGeometryConnection);
    disconnect(screenGeometryConnection);
    observedScreen = screen;
    if (!observedScreen)
        return;
    availableGeometryConnection =
        connect(observedScreen, &QScreen::availableGeometryChanged, this,
                [this](const QRect &) { onScreenGeometryChanged(); });
    screenGeometryConnection =
        connect(observedScreen, &QScreen::geometryChanged, this,
                [this](const QRect &) { onScreenGeometryChanged(); });
}

void WindowStateController::onScreenChanged() {
    updateDisplay();
    observeScreen(window.screen() ? window.screen() : targetScreen());
    if (fullscreen && !window.windowStates().testFlag(Qt::WindowMinimized))
        applyFullscreenGeometry();
}

void WindowStateController::onScreenGeometryChanged() {
    if (!fullscreen || window.windowStates().testFlag(Qt::WindowMinimized))
        return;
    applyFullscreenGeometry();
}

void WindowStateController::realignFullscreenAfterRestore() {
    if (!fullscreen || !window.isVisible() || window.windowStates().testFlag(Qt::WindowMinimized))
        return;
    applyFullscreenGeometry();
}

void WindowStateController::onGeometryChanged() {
    if (fullscreen || !window.isVisible())
        return;
    placementSettleTimer.start();
}

void WindowStateController::onWindowStateChanged(Qt::WindowStates states) {
    const bool minimized = states.testFlag(Qt::WindowMinimized);
    if (fullscreen) {
        const bool restoredFromMinimized = minimizedInFullscreen && !minimized;
        minimizedInFullscreen = minimized;
        if (restoredFromMinimized && window.isVisible()) {
            if (states.testFlag(Qt::WindowMaximized) || states.testFlag(Qt::WindowFullScreen))
                window.setWindowStates(Qt::WindowNoState);
            ensureFramelessMinimizeStyle();
            applyFullscreenGeometry();
            QMetaObject::invokeMethod(this, &WindowStateController::realignFullscreenAfterRestore,
                                      Qt::QueuedConnection);
        }
        return;
    }
    minimizedInFullscreen = false;
    // Only states the user chose while the window is shown windowed count;
    // minimizing keeps the state the window returns to.
    if (!window.isVisible() || minimized)
        return;
    current.maximized = states.testFlag(Qt::WindowMaximized);
    placementSettleTimer.start();
}

void WindowStateController::onPlacementSettled() {
    if (fullscreen)
        return;
    setTransitionsSuppressed(false);
    if (!window.isVisible())
        return;
    const WindowPlacement previous = current;
    if (window.windowStates() == Qt::WindowNoState)
        current.geometry = window.geometry();
    updateDisplay();
    if (current != previous)
        emit placementChanged(current);
}

void WindowStateController::updateDisplay() {
    const qsizetype index = QGuiApplication::screens().indexOf(window.screen());
    if (index >= 0)
        current.display = static_cast<int>(index);
}

QScreen *WindowStateController::targetScreen() const {
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (current.display >= 0 && current.display < screens.size())
        return screens.at(current.display);
    if (window.screen())
        return window.screen();
    return QGuiApplication::primaryScreen();
}
