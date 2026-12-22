#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QTimer>

class QScreen;
class QWindow;

// Persisted placement of the main window: the normal (restored) geometry
// without the frame, whether it was maximized, and the index of the display
// it was on (QGuiApplication::screens()).
struct WindowPlacement {
    QRect geometry;
    bool maximized = false;
    int display = 0;

    bool operator==(const WindowPlacement &) const = default;
};

// Input of windowGeometryFittingContent().
struct ContentFitRequest {
    // Size of the shown document; an empty size takes the whole limit.
    QSize contentSize;
    // Available area of the window's display.
    QRect availableGeometry;
    // Largest window, in percent of availableGeometry.
    int limitPercent = 100;
    // Height of the title bar and the borders around the window's content.
    int frameHeight = 0;
};

// Content geometry of a window that fits the shown document (the
// "autoResizeWindow" setting): the document size, scaled down with its aspect
// ratio kept to limitPercent of the available area less the frame, centred
// on that area together with the frame.
[[nodiscard]] QRect windowGeometryFittingContent(const ContentFitRequest &request);

// Input of windowGeometryForTearOff(). All coordinates are in Qt logical
// pixels; the returned rectangle is the client geometry for
// QWindow::setGeometry().
struct WindowTearOffRequest {
    QPointF cursorGlobalPos;
    QRect fullscreenGeometry;
    QRect savedNormalGeometry;
    QRect availableGeometry;
    int topFrameHeight = 0;
};

// Client geometry of a normal window torn off from fullscreen under the
// cursor: keeps the saved normal size (bounded to availableGeometry when
// valid), maps the horizontal cursor ratio into the title bar with its grab
// offset clamped away from both edges, and clamps the client top to at least
// availableGeometry.top() + topFrameHeight so the title bar stays on-screen.
[[nodiscard]] QRect windowGeometryForTearOff(const WindowTearOffRequest &request);

// Window states of a top-level QWindow, independent of the UI toolkit: it
// restores the saved placement, remembers the maximized state and the
// display, and switches between the windowed state and pseudo-fullscreen (a
// frameless window covering the remembered display, as the widget UI does).
// Placement changes are reported through placementChanged() after the window
// has rested (moves and resizes are coalesced); the owner persists them.
//
// The window must outlive this controller. GUI thread only.
class WindowStateController final : public QObject {
    Q_OBJECT
public:
    // Moves and resizes are reported once the window has rested this long.
    static constexpr int kPlacementSettleDelayMs = 30;

    // Applies saved's geometry and maximized state to the (hidden) window.
    WindowStateController(QWindow &window, const WindowPlacement &saved,
                          QObject *parent = nullptr);

    [[nodiscard]] bool isFullscreen() const;
    [[nodiscard]] bool isTaskbarShownInFullscreen() const;
    [[nodiscard]] WindowPlacement placement() const;

    // Updates whether pseudo-fullscreen leaves the taskbar visible
    // (availableGeometry) or covers the whole display (geometry). Applies
    // immediately if already in fullscreen.
    void setShowTaskbarInFullscreen(bool show);

    // Shows the window in the given state.
    void showFullscreen();
    void showWindowed();
    void toggleFullscreen();
    void showMinimized();

    // Exits fullscreen into normal (non-maximized) windowed mode positioned
    // under cursorGlobalPos and hands the active left-button move to the
    // window system. No-op when not in fullscreen or when the window is hidden.
    void tearOffAndStartMove(const QPointF &cursorGlobalPos);

    // Starts a system move from an in-window drag area (such as empty tab-bar
    // space): tears off fullscreen or un-maximizes a maximized window under
    // cursorGlobalPos, or moves a normal window in place. No-op when hidden
    // or minimized.
    void startDragMove(const QPointF &cursorGlobalPos);

    // Resizes a plain window (neither fullscreen, maximized nor minimized)
    // to fit a document of contentSize on its display, within limitPercent
    // of the display (windowGeometryFittingContent()). A hidden window keeps
    // the geometry for when it is shown, and it is reported at once.
    void fitToContent(QSize contentSize, int limitPercent);

    // Reports the current placement through placementChanged() now (for
    // example before the window is hidden or the application exits).
    void savePlacement();

signals:
    void placementChanged(const WindowPlacement &placement);
    void fullscreenChanged(bool fullscreen);

private:
    [[nodiscard]] QRect targetFullscreenGeometry(const QScreen &screen) const;
    void applyFullscreenGeometry();
    void setFrameless(bool frameless);
    // Keeps WS_MINIMIZEBOX and WS_SYSMENU on a frameless HWND without
    // WS_CAPTION so taskbar clicks minimize and restore the window on Windows.
    void ensureFramelessMinimizeStyle();
    // Re-applies the window class icons via WM_SETICON after leaving frameless
    // mode so Windows 11 DWM refreshes the title bar icon slot.
    void syncWindowIcon();
    // Turns the DWM window transitions (minimize, maximize and restore
    // animations) off while the window switches to or from fullscreen.
    void setTransitionsSuppressed(bool suppressed);
    void restorePlacement();
    void observeScreen(QScreen *screen);
    void onScreenChanged();
    void onScreenGeometryChanged();
    void realignFullscreenAfterRestore();
    void onGeometryChanged();
    void onWindowStateChanged(Qt::WindowStates states);
    void onPlacementSettled();
    void applyTearOffTransition(const QPointF &cursorGlobalPos, bool exitingFullscreen);
    [[nodiscard]] int resolvedTopFrameHeight(const QScreen *screen) const;
    void cacheNormalTopFrameHeight();
    void startWindowSystemMove();
    void updateDisplay();
    [[nodiscard]] QScreen *targetScreen() const;

    QWindow &window;
    WindowPlacement current;
    bool fullscreen = false;
    bool showTaskbarInFullscreen = false;
    bool minimizedInFullscreen = false;
    bool transitionsSuppressed = false;
    bool placementDirty = false;
    int cachedTopFrameHeight = 0;
    QPointer<QScreen> cachedTopFrameScreen;
    QPointer<QScreen> observedScreen;
    QMetaObject::Connection availableGeometryConnection;
    QMetaObject::Connection screenGeometryConnection;
    QTimer placementSettleTimer;
};
