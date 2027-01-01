#include "windowstatecontroller.h"

#include <QDebug>
#include <QGuiApplication>
#include <QMetaObject>
#include <QScreen>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace {
constexpr qreal kPercent = 100.0;
constexpr int kMinTitleBarGrabInsetX = 24;
constexpr int kTitleBarControlsReserveX = 160;
constexpr int kDefaultTopFrameHeight = 32;
constexpr double kDefaultTearOffSizeRatio = 0.75;
constexpr UINT kDefaultWindowsDpi = 96;
constexpr SHORT kAsyncKeyDownMask = static_cast<SHORT>(0x8000);
constexpr wchar_t kNonRudeHwndProperty[] = L"NonRudeHWND";

HANDLE nonRudeHwndValue() {
    return reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(TRUE));
}

bool isValidNativeWindow(quintptr handle) {
    const auto hwnd = reinterpret_cast<HWND>(handle);
    return hwnd != nullptr && IsWindow(hwnd) != FALSE;
}

bool hasNativeNonRudeProperty(quintptr handle) {
    const auto hwnd = reinterpret_cast<HWND>(handle);
    return hwnd != nullptr && GetPropW(hwnd, kNonRudeHwndProperty) != nullptr;
}

void markTaskbarFullscreenWindow(HWND hwnd, bool fullscreen) {
    Microsoft::WRL::ComPtr<ITaskbarList2> taskbarList;
    HRESULT result = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&taskbarList));
    if (FAILED(result) || !taskbarList) {
        qWarning() << "WindowStateController: could not create ITaskbarList2, HRESULT"
                   << Qt::hex << static_cast<quint32>(result);
        return;
    }
    result = taskbarList->HrInit();
    if (FAILED(result)) {
        qWarning() << "WindowStateController: ITaskbarList2::HrInit failed, HRESULT"
                   << Qt::hex << static_cast<quint32>(result);
        return;
    }
    result = taskbarList->MarkFullscreenWindow(hwnd, fullscreen ? TRUE : FALSE);
    if (FAILED(result)) {
        qWarning() << "WindowStateController: MarkFullscreenWindow failed, HRESULT"
                   << Qt::hex << static_cast<quint32>(result);
    }
}

void applyWin32FullscreenTaskbarPolicy(quintptr handle, const FullscreenTaskbarPolicy &policy) {
    const auto hwnd = reinterpret_cast<HWND>(handle);
    if (!hwnd || !IsWindow(hwnd))
        return;
    if (policy.nonRudeProperty) {
        if (!SetPropW(hwnd, kNonRudeHwndProperty, nonRudeHwndValue())) {
            qWarning() << "WindowStateController: could not set NonRudeHWND property, error"
                       << GetLastError();
        }
    } else {
        RemovePropW(hwnd, kNonRudeHwndProperty);
    }
    markTaskbarFullscreenWindow(hwnd, policy.markFullscreen);
}

void clearWin32FullscreenTaskbarPolicy(quintptr handle) {
    const auto hwnd = reinterpret_cast<HWND>(handle);
    if (!hwnd || !IsWindow(hwnd))
        return;
    RemovePropW(hwnd, kNonRudeHwndProperty);
    markTaskbarFullscreenWindow(hwnd, false);
}

TaskbarPolicyBackend resolveTaskbarPolicyBackend(TaskbarPolicyBackend backend) {
    if (!backend.apply && !backend.clear && !backend.isValidWindow &&
        !backend.hasNonRudeProperty) {
        return {
            .apply = applyWin32FullscreenTaskbarPolicy,
            .clear = clearWin32FullscreenTaskbarPolicy,
            .isValidWindow = isValidNativeWindow,
            .hasNonRudeProperty = hasNativeNonRudeProperty,
        };
    }
    return backend;
}

bool isPrimaryMouseButtonDown() {
    const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    return (GetAsyncKeyState(button) & kAsyncKeyDownMask) != 0;
}

int queryTopFrameHeightLogical(const QScreen &screen) {
    const qreal dpr = screen.devicePixelRatio() > 0.0 ? screen.devicePixelRatio() : 1.0;
    const UINT dpi = std::max(1U, static_cast<UINT>(qRound(dpr * kDefaultWindowsDpi)));
    RECT frameRect{0, 0, 0, 0};
    if (!AdjustWindowRectExForDpi(&frameRect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi))
        return 0;
    const int physicalTop = -static_cast<int>(frameRect.top);
    return physicalTop > 0 ? qRound(static_cast<qreal>(physicalTop) / dpr) : 0;
}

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

QRect windowGeometryForTearOff(const WindowTearOffRequest &request) {
    const int topFrame = std::max(0, request.topFrameHeight);
    QSize targetSize;
    const bool hasAvailable = request.availableGeometry.isValid() && !request.availableGeometry.isEmpty();
    const QSize availableClientSize = hasAvailable
        ? QSize(request.availableGeometry.width(),
                std::max(1, request.availableGeometry.height() - topFrame))
        : QSize();
    if (request.savedNormalGeometry.isValid() && !request.savedNormalGeometry.isEmpty()) {
        targetSize = request.savedNormalGeometry.size();
        if (hasAvailable)
            targetSize = targetSize.boundedTo(availableClientSize);
    } else if (hasAvailable) {
        targetSize = QSize(qRound(availableClientSize.width() * kDefaultTearOffSizeRatio),
                           qRound(availableClientSize.height() * kDefaultTearOffSizeRatio));
    } else {
        targetSize = request.fullscreenGeometry.size();
    }
    targetSize = targetSize.expandedTo(QSize(1, 1));

    const qreal cursorX = request.cursorGlobalPos.x();
    const qreal cursorY = request.cursorGlobalPos.y();
    qreal ratioX = 0.5;
    if (request.fullscreenGeometry.width() > 0) {
        ratioX = (cursorX - request.fullscreenGeometry.left()) / request.fullscreenGeometry.width();
        ratioX = std::clamp(ratioX, 0.0, 1.0);
    }

    const int minGrabX = std::min(kMinTitleBarGrabInsetX, targetSize.width() / 2);
    const int maxGrabX = std::max(minGrabX, targetSize.width() - kTitleBarControlsReserveX);
    const int grabOffsetX = std::clamp(qRound(ratioX * targetSize.width()), minGrabX, maxGrabX);
    const int targetLeft = qRound(cursorX) - grabOffsetX;

    const int captionGrabOffset = topFrame / 2;
    int targetTop = qRound(cursorY) - captionGrabOffset + topFrame;
    if (hasAvailable)
        targetTop = std::max(targetTop, request.availableGeometry.top() + topFrame);

    return QRect(QPoint(targetLeft, targetTop), targetSize);
}

FullscreenTaskbarPolicy fullscreenTaskbarPolicyFor(bool fullscreen,
                                                   bool showTaskbarInFullscreen) {
    if (!fullscreen)
        return {};
    return {
        .nonRudeProperty = showTaskbarInFullscreen,
        .markFullscreen = !showTaskbarInFullscreen,
    };
}

WindowStateController::WindowStateController(QWindow &window,
                                             const WindowPlacement &saved,
                                             QObject *parent,
                                             TaskbarPolicyBackend taskbarPolicyBackend)
    : QObject(parent),
      window(window),
      current(saved),
      taskbarBackend(resolveTaskbarPolicyBackend(std::move(taskbarPolicyBackend))) {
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

WindowStateController::~WindowStateController() {
    // Do not touch window here: when parented to the QWindow, the QWindow
    // subobject is already destroyed by the time child QObjects run.
    if (taskbarPolicyHwnd != 0 && taskbarBackend.clear && taskbarBackend.isValidWindow &&
        taskbarBackend.isValidWindow(taskbarPolicyHwnd)) {
        taskbarBackend.clear(taskbarPolicyHwnd);
    }
    taskbarPolicyHwnd = 0;
    appliedTaskbarPolicy = {};
    hasAppliedTaskbarPolicy = false;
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
    if (fullscreen && !window.windowStates().testFlag(Qt::WindowMinimized)) {
        applyFullscreenGeometry();
        syncFullscreenTaskbarPolicy();
    }
}

void WindowStateController::reapplyFullscreenTaskbarPolicy() {
    if (!fullscreen || showTaskbarInFullscreen ||
        window.windowStates().testFlag(Qt::WindowMinimized)) {
        return;
    }
    if (!window.handle() || !taskbarBackend.apply || !taskbarBackend.isValidWindow)
        return;
    const quintptr handle = static_cast<quintptr>(window.winId());
    if (handle == 0 || !taskbarBackend.isValidWindow(handle))
        return;

    if (taskbarPolicyHwnd != 0 && taskbarPolicyHwnd != handle &&
        taskbarBackend.clear && taskbarBackend.isValidWindow(taskbarPolicyHwnd)) {
        taskbarBackend.clear(taskbarPolicyHwnd);
    }

    // Explorer caches MarkFullscreenWindow(TRUE) while the window is cloaked
    // and ignores a repeated TRUE after uncloak; FALSE -> TRUE forces a real
    // state transition so the taskbar is demoted immediately.
    const FullscreenTaskbarPolicy clearMark{.nonRudeProperty = false, .markFullscreen = false};
    const FullscreenTaskbarPolicy setMark{.nonRudeProperty = false, .markFullscreen = true};
    taskbarBackend.apply(handle, clearMark);
    taskbarBackend.apply(handle, setMark);
    taskbarPolicyHwnd = handle;
    appliedTaskbarPolicy = setMark;
    hasAppliedTaskbarPolicy = true;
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
    if (window.isVisible() && !fullscreen) {
        cacheNormalTopFrameHeight();
        savePlacement();
    }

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
    syncFullscreenTaskbarPolicy(true);
    observeScreen(window.screen() ? window.screen() : screen);
    if (entering)
        emit fullscreenChanged(true);
}

void WindowStateController::showWindowed() {
    const bool leaving = fullscreen;
    fullscreen = false;
    minimizedInFullscreen = false;
    setFrameless(false);
    if (leaving) {
        clearFullscreenTaskbarPolicy();
        restorePlacement();
    }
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

void WindowStateController::tearOffAndStartMove(const QPointF &cursorGlobalPos) {
    if (!fullscreen || !window.isVisible())
        return;
    applyTearOffTransition(cursorGlobalPos, true);
}

void WindowStateController::startDragMove(const QPointF &cursorGlobalPos) {
    if (!window.isVisible())
        return;
    if (fullscreen) {
        applyTearOffTransition(cursorGlobalPos, true);
        return;
    }
    const Qt::WindowStates states = window.windowStates();
    if (states.testFlag(Qt::WindowMinimized))
        return;
    if (states.testFlag(Qt::WindowMaximized)) {
        applyTearOffTransition(cursorGlobalPos, false);
        return;
    }
    // Defer starting the system move until the current DragHandler call stack
    // has unwound cleanly.
    QMetaObject::invokeMethod(this, &WindowStateController::startWindowSystemMove,
                              Qt::QueuedConnection);
}

void WindowStateController::applyTearOffTransition(const QPointF &cursorGlobalPos,
                                                   bool exitingFullscreen) {
    QScreen *screen = QGuiApplication::screenAt(cursorGlobalPos.toPoint());
    if (!screen)
        screen = window.screen() ? window.screen() : targetScreen();

    const QRect availableGeometry = screen ? screen->availableGeometry() : QRect();
    const QRect target = windowGeometryForTearOff({
        .cursorGlobalPos = cursorGlobalPos,
        .fullscreenGeometry = window.geometry(),
        .savedNormalGeometry = current.geometry,
        .availableGeometry = availableGeometry,
        .topFrameHeight = resolvedTopFrameHeight(screen),
    });

    if (exitingFullscreen) {
        fullscreen = false;
        minimizedInFullscreen = false;
    }
    if (current.maximized) {
        current.maximized = false;
        placementDirty = true;
    }
    placementSettleTimer.stop();
    setTransitionsSuppressed(true);
    if (exitingFullscreen) {
        setFrameless(false);
        clearFullscreenTaskbarPolicy();
    }
    window.setWindowStates(Qt::WindowNoState);
    window.setGeometry(target);
    if (exitingFullscreen) {
        window.setVisible(true);
        syncWindowIcon();
    }
    observeScreen(window.screen() ? window.screen() : screen);
    updateDisplay();
    placementSettleTimer.start();
    if (exitingFullscreen)
        emit fullscreenChanged(false);

    // Defer starting the system move until the current DragHandler call stack
    // has unwound and the window restyle/state change settles.
    QMetaObject::invokeMethod(this, &WindowStateController::startWindowSystemMove,
                              Qt::QueuedConnection);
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
    placementDirty = false;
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

void WindowStateController::syncFullscreenTaskbarPolicy(bool force) {
    if (!window.handle() || !taskbarBackend.apply || !taskbarBackend.isValidWindow)
        return;
    const quintptr handle = static_cast<quintptr>(window.winId());
    if (handle == 0 || !taskbarBackend.isValidWindow(handle))
        return;

    if (taskbarPolicyHwnd != 0 && taskbarPolicyHwnd != handle) {
        if (taskbarBackend.clear && taskbarBackend.isValidWindow(taskbarPolicyHwnd))
            taskbarBackend.clear(taskbarPolicyHwnd);
        taskbarPolicyHwnd = 0;
        appliedTaskbarPolicy = {};
        hasAppliedTaskbarPolicy = false;
    }

    const FullscreenTaskbarPolicy desired =
        fullscreenTaskbarPolicyFor(fullscreen, showTaskbarInFullscreen);
    const bool propMatches = !taskbarBackend.hasNonRudeProperty ||
                             taskbarBackend.hasNonRudeProperty(handle) == desired.nonRudeProperty;
    if (!force && hasAppliedTaskbarPolicy && taskbarPolicyHwnd == handle &&
        appliedTaskbarPolicy == desired && propMatches) {
        return;
    }

    taskbarBackend.apply(handle, desired);
    taskbarPolicyHwnd = handle;
    appliedTaskbarPolicy = desired;
    hasAppliedTaskbarPolicy = true;
}

void WindowStateController::clearFullscreenTaskbarPolicy() {
    const quintptr currentHandle =
        window.handle() ? static_cast<quintptr>(window.winId()) : 0;
    const bool hadPreviousHandle = taskbarPolicyHwnd != 0 && taskbarPolicyHwnd != currentHandle;
    if (hadPreviousHandle && taskbarBackend.clear && taskbarBackend.isValidWindow &&
        taskbarBackend.isValidWindow(taskbarPolicyHwnd)) {
        taskbarBackend.clear(taskbarPolicyHwnd);
    }

    const bool hasValidCurrent =
        currentHandle != 0 && taskbarBackend.isValidWindow &&
        taskbarBackend.isValidWindow(currentHandle);
    if (hasValidCurrent && taskbarBackend.clear)
        taskbarBackend.clear(currentHandle);

    taskbarPolicyHwnd = 0;
    appliedTaskbarPolicy = {};
    hasAppliedTaskbarPolicy = false;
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
    if (fullscreen && !window.windowStates().testFlag(Qt::WindowMinimized)) {
        applyFullscreenGeometry();
        syncFullscreenTaskbarPolicy(true);
    }
}

void WindowStateController::onScreenGeometryChanged() {
    if (!fullscreen || window.windowStates().testFlag(Qt::WindowMinimized))
        return;
    applyFullscreenGeometry();
    syncFullscreenTaskbarPolicy();
}

void WindowStateController::realignFullscreenAfterRestore() {
    if (!fullscreen || !window.isVisible() || window.windowStates().testFlag(Qt::WindowMinimized))
        return;
    applyFullscreenGeometry();
    syncFullscreenTaskbarPolicy(true);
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
            syncFullscreenTaskbarPolicy(true);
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
    if (window.windowStates() == Qt::WindowNoState) {
        current.geometry = window.geometry();
        cacheNormalTopFrameHeight();
    }
    updateDisplay();
    const bool wasDirty = placementDirty;
    placementDirty = false;
    if (wasDirty || current != previous)
        emit placementChanged(current);
}

int WindowStateController::resolvedTopFrameHeight(const QScreen *screen) const {
    if (screen && cachedTopFrameHeight > 0 && cachedTopFrameScreen == screen)
        return cachedTopFrameHeight;
    if (screen) {
        const int queried = queryTopFrameHeightLogical(*screen);
        if (queried > 0)
            return queried;
    }
    return cachedTopFrameHeight > 0 ? cachedTopFrameHeight : kDefaultTopFrameHeight;
}

void WindowStateController::cacheNormalTopFrameHeight() {
    if (fullscreen || !window.isVisible() || window.windowStates() != Qt::WindowNoState)
        return;
    const int topMargin = window.frameMargins().top();
    if (topMargin <= 0)
        return;
    cachedTopFrameHeight = topMargin;
    cachedTopFrameScreen = window.screen();
}

void WindowStateController::startWindowSystemMove() {
    if (fullscreen || !window.isVisible() || window.windowStates() != Qt::WindowNoState)
        return;
    if (!isPrimaryMouseButtonDown())
        return;
    if (window.startSystemMove())
        return;
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd || !IsWindow(hwnd))
        return;
    if (!isPrimaryMouseButtonDown())
        return;
    POINT cursorPt{};
    if (!GetCursorPos(&cursorPt))
        return;
    ReleaseCapture();
    PostMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(cursorPt.x, cursorPt.y));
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
