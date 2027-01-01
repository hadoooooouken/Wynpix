#include <QGuiApplication>
#include <QHash>
#include <QList>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QWindow>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "components/windowstate/windowstatecontroller.h"
#include "testsuites.h"

namespace {
constexpr wchar_t kNonRudeHwndProperty[] = L"NonRudeHWND";
constexpr QRect kSavedGeometry(60, 40, 400, 300);
constexpr QRect kMovedGeometry(80, 70, 420, 310);
// Far outside any display of the offscreen platform.
constexpr QPoint kOffscreenPosition(50'000, 50'000);
// Longer than WindowStateController::kPlacementSettleDelayMs.
constexpr int kQuietPeriodMs = 150;
// Display area and contents of the window fitting tests.
constexpr QRect kFitArea(0, 0, 1000, 800);
constexpr QSize kSmallContent(200, 100);
constexpr int kFullLimitPercent = 100;

WindowPlacement savedPlacement() {
  return {.geometry = kSavedGeometry, .maximized = false, .display = 0};
}

QRect primaryScreenGeometry() {
  return QGuiApplication::primaryScreen()->geometry();
}

QRect primaryScreenAvailableGeometry() {
  return QGuiApplication::primaryScreen()->availableGeometry();
}

struct TaskbarPolicyCall {
  enum class Kind { Apply, Clear };

  Kind kind = Kind::Apply;
  quintptr hwnd = 0;
  FullscreenTaskbarPolicy policy;
};

struct FakeTaskbarPolicyState {
  QHash<quintptr, bool> nonRudeByHwnd;
  QList<TaskbarPolicyCall> calls;

  [[nodiscard]] bool hasNonRude(quintptr hwnd) const {
    return nonRudeByHwnd.value(hwnd, false);
  }

  [[nodiscard]] TaskbarPolicyBackend backend() {
    return {
        .apply = [this](quintptr hwnd, const FullscreenTaskbarPolicy &policy) {
          nonRudeByHwnd.insert(hwnd, policy.nonRudeProperty);
          calls.append({.kind = TaskbarPolicyCall::Kind::Apply,
                        .hwnd = hwnd,
                        .policy = policy});
        },
        .clear = [this](quintptr hwnd) {
          nonRudeByHwnd.remove(hwnd);
          calls.append({.kind = TaskbarPolicyCall::Kind::Clear,
                        .hwnd = hwnd,
                        .policy = {}});
        },
        .isValidWindow = [](quintptr hwnd) { return hwnd != 0; },
        .hasNonRudeProperty = [this](quintptr hwnd) { return hasNonRude(hwnd); },
    };
  }
};
} // namespace

class WindowStateTests : public QObject {
  Q_OBJECT

private slots:
  void init() {
    QVERIFY2(QGuiApplication::primaryScreen(), "the test platform has no display");
  }

  void restoresTheSavedGeometryOnTheHiddenWindow() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    QVERIFY(!window.isVisible());
    QCOMPARE(window.geometry(), kSavedGeometry);
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    QVERIFY(!controller.isFullscreen());
  }

  void restoresTheMaximizedState() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    QVERIFY(window.windowStates().testFlag(Qt::WindowMaximized));
  }

  void movesAGeometryWithoutADisplayOntoThePrimaryDisplay() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.geometry.moveTopLeft(kOffscreenPosition);
    WindowStateController controller(window, placement);
    QCOMPARE(window.geometry().size(), kSavedGeometry.size());
    QCOMPARE(window.geometry().center(),
             QGuiApplication::primaryScreen()->availableGeometry().center());
  }

  void showsWindowedWithTheSavedGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);
    controller.showWindowed();
    QVERIFY(window.isVisible());
    QCOMPARE(window.geometry(), kSavedGeometry);
    QVERIFY(!window.flags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(fullscreenSpy.count(), 0);
  }

  void pseudoFullscreenCoversTheDisplayAndReturns() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);

    controller.showFullscreen();
    QVERIFY(controller.isFullscreen());
    QVERIFY(window.flags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(window.geometry(), primaryScreenGeometry());
    QCOMPARE(fullscreenSpy.count(), 1);
    QCOMPARE(fullscreenSpy.last().first().toBool(), true);

    controller.showWindowed();
    QVERIFY(!controller.isFullscreen());
    QVERIFY(!window.flags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(window.geometry(), kSavedGeometry);
    QCOMPARE(fullscreenSpy.count(), 2);
    QCOMPARE(fullscreenSpy.last().first().toBool(), false);
  }

  void toggleSwitchesBetweenTheStates() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    controller.toggleFullscreen();
    QVERIFY(controller.isFullscreen());
    controller.toggleFullscreen();
    QVERIFY(!controller.isFullscreen());
  }

  void startsInFullscreenAndReturnsToTheSavedGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showFullscreen();
    QVERIFY(window.isVisible());
    QCOMPARE(window.geometry(), primaryScreenGeometry());
    controller.showWindowed();
    QCOMPARE(window.geometry(), kSavedGeometry);
  }

  void leavingFullscreenRestoresAMaximizedWindow() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    controller.showWindowed();
    controller.showFullscreen();
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    controller.showWindowed();
    QVERIFY(window.windowStates().testFlag(Qt::WindowMaximized));
    QVERIFY(controller.placement().maximized);
  }

  void reportsTheGeometryOnceTheWindowRests() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    window.setGeometry(kMovedGeometry);
    QVERIFY(placementSpy.wait());
    QCOMPARE(placementSpy.count(), 1);
    const auto reported = placementSpy.last().first().value<WindowPlacement>();
    QCOMPARE(reported.geometry, kMovedGeometry);
    QCOMPARE(controller.placement().geometry, kMovedGeometry);
  }

  void doesNotReportTheFullscreenGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    controller.showFullscreen();
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    window.setGeometry(kMovedGeometry);
    QTest::qWait(kQuietPeriodMs);
    QCOMPARE(placementSpy.count(), 0);
    QCOMPARE(controller.placement().geometry, kSavedGeometry);
  }

  void remembersAMaximizeWhileShown() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    window.setWindowStates(Qt::WindowMaximized);
    QTRY_VERIFY(controller.placement().maximized);
    // The normal geometry is kept for the way back.
    QCOMPARE(controller.placement().geometry, kSavedGeometry);

    window.setWindowStates(Qt::WindowNoState);
    QTRY_VERIFY(!controller.placement().maximized);
  }

  void savePlacementReportsImmediately() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);
    window.setGeometry(kMovedGeometry);

    controller.savePlacement();
    QCOMPARE(placementSpy.count(), 1);
    QCOMPARE(placementSpy.last().first().value<WindowPlacement>().geometry, kMovedGeometry);
    QCOMPARE(placementSpy.last().first().value<WindowPlacement>().display, 0);
    // The pending debounced report was folded into this one.
    QTest::qWait(kQuietPeriodMs);
    QCOMPARE(placementSpy.count(), 1);
  }

  void contentWithinTheLimitKeepsItsSizeAndIsCentred() {
    const QRect geometry = windowGeometryFittingContent({
        .contentSize = QSize(400, 300),
        .availableGeometry = kFitArea,
        .limitPercent = 90,
        .frameHeight = 30,
    });
    // Centred on (499, 399), then moved down by half the frame.
    QCOMPARE(geometry, QRect(300, 265, 400, 300));
  }

  void largerContentShrinksWithItsAspectRatio() {
    const QRect geometry = windowGeometryFittingContent({
        .contentSize = QSize(2000, 1000),
        .availableGeometry = kFitArea,
        .limitPercent = 50,
        .frameHeight = 0,
    });
    QCOMPARE(geometry.size(), QSize(500, 250));
    QCOMPARE(geometry.center(), kFitArea.center());
  }

  void theFrameReducesTheHeightLimit() {
    const QRect geometry = windowGeometryFittingContent({
        .contentSize = QSize(760, 1520),
        .availableGeometry = kFitArea,
        .limitPercent = 100,
        .frameHeight = 40,
    });
    QCOMPARE(geometry.size(), QSize(380, 760));
  }

  void emptyContentTakesTheWholeLimit() {
    const QRect geometry = windowGeometryFittingContent({
        .contentSize = QSize(),
        .availableGeometry = kFitArea,
        .limitPercent = 50,
        .frameHeight = 20,
    });
    QCOMPARE(geometry.size(), QSize(500, 380));
  }

  void fitsAHiddenWindowAndReportsItAtOnce() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    controller.fitToContent(kSmallContent, kFullLimitPercent);

    const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
    QCOMPARE(window.geometry().size(), kSmallContent);
    QCOMPARE(window.geometry().center(), available.center());
    QCOMPARE(placementSpy.count(), 1);
    QCOMPARE(placementSpy.last().first().value<WindowPlacement>().geometry, window.geometry());
    // Shown with the fitted geometry, not the saved one.
    controller.showWindowed();
    QCOMPARE(window.geometry().size(), kSmallContent);
  }

  void fitsAShownWindow() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    controller.fitToContent(kSmallContent, kFullLimitPercent);

    QCOMPARE(window.geometry().size(), kSmallContent);
    QVERIFY(placementSpy.wait());
    QCOMPARE(controller.placement().geometry.size(), kSmallContent);
  }

  void doesNotFitAMaximizedWindow() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);
    const QRect before = window.geometry();

    controller.fitToContent(kSmallContent, kFullLimitPercent);

    QCOMPARE(window.geometry(), before);
    QCOMPARE(placementSpy.count(), 0);
  }

  void doesNotFitAFullscreenWindow() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showFullscreen();

    controller.fitToContent(kSmallContent, kFullLimitPercent);

    QCOMPARE(window.geometry(), primaryScreenGeometry());
    controller.showWindowed();
    QCOMPARE(window.geometry(), kSavedGeometry);
  }

  void pseudoFullscreenWithTaskbarUsesAvailableGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.setShowTaskbarInFullscreen(true);
    controller.showWindowed();

    controller.showFullscreen();

    QVERIFY(controller.isFullscreen());
    QVERIFY(window.flags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    QCOMPARE(window.geometry(), primaryScreenAvailableGeometry());

    controller.showWindowed();
    QCOMPARE(window.geometry(), kSavedGeometry);
  }

  void togglingTaskbarInFullscreenUpdatesGeometryLive() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    controller.showFullscreen();
    QCOMPARE(window.geometry(), primaryScreenGeometry());

    controller.setShowTaskbarInFullscreen(true);
    QCOMPARE(window.geometry(), primaryScreenAvailableGeometry());

    controller.setShowTaskbarInFullscreen(false);
    QCOMPARE(window.geometry(), primaryScreenGeometry());
  }

  void taskbarFullscreenPreservesWindowPlacementOnSave() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    controller.setShowTaskbarInFullscreen(true);
    controller.showWindowed();
    controller.showFullscreen();
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    window.setGeometry(kMovedGeometry);
    QTest::qWait(kQuietPeriodMs);
    QCOMPARE(placementSpy.count(), 0);

    controller.savePlacement();
    QCOMPARE(placementSpy.count(), 1);
    const auto reported = placementSpy.last().first().value<WindowPlacement>();
    QCOMPARE(reported.geometry, kSavedGeometry);
    QVERIFY(reported.maximized);
  }

  void restoringFromMinimizedRealignsFullscreenGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();

    for (const bool showTaskbar : {false, true}) {
      controller.setShowTaskbarInFullscreen(showTaskbar);
      controller.showFullscreen();
      const QRect expected =
          showTaskbar ? primaryScreenAvailableGeometry() : primaryScreenGeometry();
      QCOMPARE(window.geometry(), expected);

      window.setWindowStates(Qt::WindowMinimized);
      QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMinimized));
      window.setGeometry(kMovedGeometry);
      window.setWindowStates(Qt::WindowNoState);
      QTRY_COMPARE(window.geometry(), expected);
    }
  }

  void tearOffKeepsSavedSizeAndClampsClientTopToFrameHeight() {
    const QRect geometry = windowGeometryForTearOff({
        .cursorGlobalPos = QPointF(960, 0),
        .fullscreenGeometry = QRect(0, 0, 1920, 1080),
        .savedNormalGeometry = QRect(100, 100, 1000, 700),
        .availableGeometry = QRect(0, 0, 1920, 1040),
        .topFrameHeight = 32,
    });

    QCOMPARE(geometry.size(), QSize(1000, 700));
    // Client top is offset by topFrameHeight so the title bar stays on-screen.
    QCOMPARE(geometry.top(), 32);
    // Mid-screen cursor ratio 0.5 maps to half of the normal width.
    QCOMPARE(geometry.left(), 960 - 500);
  }

  void tearOffClampsGrabOffsetInsideTitleBarWithoutClampingWindowEdge() {
    const QRect rightEdge = windowGeometryForTearOff({
        .cursorGlobalPos = QPointF(1915, 4),
        .fullscreenGeometry = QRect(0, 0, 1920, 1080),
        .savedNormalGeometry = QRect(100, 100, 1000, 700),
        .availableGeometry = QRect(0, 0, 1920, 1040),
        .topFrameHeight = 32,
    });
    // Cursor stays inside the title bar (left of caption buttons); the window
    // itself is allowed to extend past the right edge of the display.
    QVERIFY(rightEdge.right() > 1920);
    QVERIFY(1915 - rightEdge.left() < 1000);
    QVERIFY(1915 - rightEdge.left() >= 24);

    const QRect leftEdge = windowGeometryForTearOff({
        .cursorGlobalPos = QPointF(2, 4),
        .fullscreenGeometry = QRect(0, 0, 1920, 1080),
        .savedNormalGeometry = QRect(100, 100, 1000, 700),
        .availableGeometry = QRect(0, 0, 1920, 1040),
        .topFrameHeight = 32,
    });
    QCOMPARE(leftEdge.left(), 2 - 24);
  }

  void tearOffFallsBackWhenSavedGeometryIsEmpty() {
    const QRect geometry = windowGeometryForTearOff({
        .cursorGlobalPos = QPointF(500, 60),
        .fullscreenGeometry = QRect(0, 0, 1920, 1080),
        .savedNormalGeometry = QRect(),
        .availableGeometry = QRect(0, 0, 1920, 1040),
        .topFrameHeight = 32,
    });

    QVERIFY(geometry.isValid());
    QVERIFY(!geometry.isEmpty());
    QVERIFY(geometry.width() <= 1920);
    QVERIFY(geometry.height() <= 1040);
    QCOMPARE(geometry.top(), 60 - 16 + 32);
  }

  void tearOffBoundsHeightToWorkAreaMinusTopFrame() {
    const QRect geometry = windowGeometryForTearOff({
        .cursorGlobalPos = QPointF(960, 0),
        .fullscreenGeometry = QRect(0, 0, 1920, 1080),
        .savedNormalGeometry = QRect(0, 0, 1920, 1040),
        .availableGeometry = QRect(0, 0, 1920, 1040),
        .topFrameHeight = 32,
    });

    QCOMPARE(geometry.top(), 32);
    QCOMPARE(geometry.height(), 1040 - 32);
    QCOMPARE(geometry.top() + geometry.height(), 1040);
  }

  void tearOffExitsMaximizedFullscreenToNormalMode() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    controller.showWindowed();
    controller.showFullscreen();
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);

    controller.tearOffAndStartMove(QPointF(500, 4));

    QVERIFY(!controller.isFullscreen());
    QVERIFY(!controller.placement().maximized);
    QVERIFY(!window.flags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    QTRY_COMPARE(window.geometry().size(), kSavedGeometry.size());
    QCOMPARE(fullscreenSpy.count(), 1);
    QCOMPARE(fullscreenSpy.last().first().toBool(), false);
    QVERIFY(placementSpy.wait());
    QVERIFY(!placementSpy.last().first().value<WindowPlacement>().maximized);
  }

  void tearOffIsNoOpWhenWindowed() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    const QRect before = window.geometry();
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);

    controller.tearOffAndStartMove(QPointF(500, 4));

    QCOMPARE(window.geometry(), before);
    QCOMPARE(fullscreenSpy.count(), 0);
  }

  void startDragMoveUnmaximizesWindowToNormalMode() {
    QWindow window;
    WindowPlacement placement = savedPlacement();
    placement.maximized = true;
    WindowStateController controller(window, placement);
    controller.showWindowed();
    QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMaximized));
    QSignalSpy placementSpy(&controller, &WindowStateController::placementChanged);
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);

    controller.startDragMove(QPointF(500, 40));

    QVERIFY(!controller.isFullscreen());
    QVERIFY(!controller.placement().maximized);
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    QTRY_COMPARE(window.geometry().size(), kSavedGeometry.size());
    QCOMPARE(fullscreenSpy.count(), 0);
    QVERIFY(placementSpy.wait());
    QVERIFY(!placementSpy.last().first().value<WindowPlacement>().maximized);
  }

  void startDragMoveKeepsPlainWindowGeometry() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    const QRect before = window.geometry();
    QSignalSpy fullscreenSpy(&controller, &WindowStateController::fullscreenChanged);

    controller.startDragMove(QPointF(200, 60));

    QCOMPARE(window.geometry(), before);
    QCOMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
    QCOMPARE(fullscreenSpy.count(), 0);
  }

  void fullscreenTaskbarPolicyMapping() {
    const FullscreenTaskbarPolicy windowedHidden = fullscreenTaskbarPolicyFor(false, false);
    QVERIFY(!windowedHidden.nonRudeProperty);
    QVERIFY(!windowedHidden.markFullscreen);

    const FullscreenTaskbarPolicy windowedShown = fullscreenTaskbarPolicyFor(false, true);
    QVERIFY(!windowedShown.nonRudeProperty);
    QVERIFY(!windowedShown.markFullscreen);

    const FullscreenTaskbarPolicy fullscreenHidden = fullscreenTaskbarPolicyFor(true, false);
    QVERIFY(!fullscreenHidden.nonRudeProperty);
    QVERIFY(fullscreenHidden.markFullscreen);

    const FullscreenTaskbarPolicy fullscreenShown = fullscreenTaskbarPolicyFor(true, true);
    QVERIFY(fullscreenShown.nonRudeProperty);
    QVERIFY(!fullscreenShown.markFullscreen);
  }

  void enteringAndExitingFullscreenUpdatesNonRudePolicy() {
    FakeTaskbarPolicyState policyState;
    QWindow window;
    WindowStateController controller(window, savedPlacement(), nullptr, policyState.backend());
    controller.showWindowed();
    const quintptr hwnd = static_cast<quintptr>(window.winId());
    QVERIFY(!policyState.hasNonRude(hwnd));
    QVERIFY(policyState.calls.isEmpty());

    controller.showFullscreen();
    QVERIFY(!policyState.hasNonRude(hwnd));
    QVERIFY(!policyState.calls.isEmpty());
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Apply);
    QCOMPARE(policyState.calls.last().hwnd, hwnd);
    QVERIFY(!policyState.calls.last().policy.nonRudeProperty);
    QVERIFY(policyState.calls.last().policy.markFullscreen);

    controller.showWindowed();
    QVERIFY(!policyState.hasNonRude(hwnd));
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Clear);
    QCOMPARE(policyState.calls.last().hwnd, hwnd);

    controller.setShowTaskbarInFullscreen(true);
    controller.showFullscreen();
    QVERIFY(policyState.hasNonRude(hwnd));
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Apply);
    QCOMPARE(policyState.calls.last().hwnd, hwnd);
    QVERIFY(policyState.calls.last().policy.nonRudeProperty);
    QVERIFY(!policyState.calls.last().policy.markFullscreen);

    controller.showWindowed();
    QVERIFY(!policyState.hasNonRude(hwnd));
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Clear);
    QCOMPARE(policyState.calls.last().hwnd, hwnd);
  }

  void togglingTaskbarInFullscreenUpdatesPolicyLive() {
    FakeTaskbarPolicyState policyState;
    QWindow window;
    WindowStateController controller(window, savedPlacement(), nullptr, policyState.backend());
    controller.showWindowed();
    controller.showFullscreen();
    const quintptr hwnd = static_cast<quintptr>(window.winId());
    QVERIFY(!policyState.hasNonRude(hwnd));

    policyState.calls.clear();
    controller.setShowTaskbarInFullscreen(true);
    QVERIFY(policyState.hasNonRude(hwnd));
    QCOMPARE(policyState.calls.count(), 1);
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Apply);
    QVERIFY(policyState.calls.last().policy.nonRudeProperty);
    QVERIFY(!policyState.calls.last().policy.markFullscreen);

    policyState.calls.clear();
    controller.setShowTaskbarInFullscreen(false);
    QVERIFY(!policyState.hasNonRude(hwnd));
    QCOMPARE(policyState.calls.count(), 1);
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Apply);
    QVERIFY(!policyState.calls.last().policy.nonRudeProperty);
    QVERIFY(policyState.calls.last().policy.markFullscreen);
  }

  void restoringFromMinimizedReappliesTaskbarPolicy() {
    FakeTaskbarPolicyState policyState;
    QWindow window;
    WindowStateController controller(window, savedPlacement(), nullptr, policyState.backend());
    controller.showWindowed();

    for (const bool showTaskbar : {false, true}) {
      controller.setShowTaskbarInFullscreen(showTaskbar);
      controller.showFullscreen();
      const quintptr hwnd = static_cast<quintptr>(window.winId());
      QCOMPARE(policyState.hasNonRude(hwnd), showTaskbar);

      // Simulate the Shell dropping the property while minimized.
      policyState.nonRudeByHwnd.remove(hwnd);
      policyState.calls.clear();

      window.setWindowStates(Qt::WindowMinimized);
      QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMinimized));
      window.setWindowStates(Qt::WindowNoState);
      QTRY_VERIFY(!policyState.calls.isEmpty());
      QCOMPARE(policyState.hasNonRude(hwnd), showTaskbar);
      QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Apply);
      QCOMPARE(policyState.calls.last().policy.nonRudeProperty, showTaskbar);
      QCOMPARE(policyState.calls.last().policy.markFullscreen, !showTaskbar);
    }
  }

  void tearOffClearsNonRudePolicy() {
    FakeTaskbarPolicyState policyState;
    QWindow window;
    WindowStateController controller(window, savedPlacement(), nullptr, policyState.backend());
    controller.setShowTaskbarInFullscreen(true);
    controller.showWindowed();
    controller.showFullscreen();
    const quintptr hwnd = static_cast<quintptr>(window.winId());
    QVERIFY(policyState.hasNonRude(hwnd));

    policyState.calls.clear();
    controller.tearOffAndStartMove(QPointF(500, 4));
    QVERIFY(!controller.isFullscreen());
    QVERIFY(!policyState.hasNonRude(hwnd));
    QVERIFY(!policyState.calls.isEmpty());
    QCOMPARE(policyState.calls.last().kind, TaskbarPolicyCall::Kind::Clear);
    QCOMPARE(policyState.calls.last().hwnd, hwnd);
  }

  void destroyingControllerClearsPolicyWithoutCreatingHandle() {
    FakeTaskbarPolicyState hiddenWindowPolicy;
    {
      QWindow hiddenWindow;
      QVERIFY(!hiddenWindow.handle());
      {
        WindowStateController controller(hiddenWindow, savedPlacement(), nullptr,
                                         hiddenWindowPolicy.backend());
      }
      QVERIFY(!hiddenWindow.handle());
      QVERIFY(hiddenWindowPolicy.calls.isEmpty());
    }

    FakeTaskbarPolicyState fullscreenPolicy;
    QWindow window;
    quintptr hwnd = 0;
    {
      WindowStateController controller(window, savedPlacement(), nullptr,
                                       fullscreenPolicy.backend());
      controller.setShowTaskbarInFullscreen(true);
      controller.showFullscreen();
      hwnd = static_cast<quintptr>(window.winId());
      QVERIFY(fullscreenPolicy.hasNonRude(hwnd));
      fullscreenPolicy.calls.clear();
    }
    QVERIFY(!fullscreenPolicy.hasNonRude(hwnd));
    QCOMPARE(fullscreenPolicy.calls.count(), 1);
    QCOMPARE(fullscreenPolicy.calls.last().kind, TaskbarPolicyCall::Kind::Clear);
    QCOMPARE(fullscreenPolicy.calls.last().hwnd, hwnd);
  }

  void destroyingParentedControllerWithWindowClearsSavedHandle() {
    FakeTaskbarPolicyState hiddenPolicy;
    {
      QWindow hiddenWindow;
      new WindowStateController(hiddenWindow, savedPlacement(), &hiddenWindow,
                                hiddenPolicy.backend());
    }
    QVERIFY(hiddenPolicy.calls.isEmpty());

    FakeTaskbarPolicyState fullscreenPolicy;
    quintptr hwnd = 0;
    {
      QWindow window;
      auto *controller = new WindowStateController(window, savedPlacement(), &window,
                                                   fullscreenPolicy.backend());
      controller->setShowTaskbarInFullscreen(true);
      controller->showFullscreen();
      hwnd = static_cast<quintptr>(window.winId());
      QVERIFY(fullscreenPolicy.hasNonRude(hwnd));
      fullscreenPolicy.calls.clear();
    }
    QVERIFY(!fullscreenPolicy.hasNonRude(hwnd));
    QCOMPARE(fullscreenPolicy.calls.count(), 1);
    QCOMPARE(fullscreenPolicy.calls.last().kind, TaskbarPolicyCall::Kind::Clear);
    QCOMPARE(fullscreenPolicy.calls.last().hwnd, hwnd);
  }

  void reapplyFullscreenTaskbarPolicyTogglesMarkOnlyWhenSuppressed() {
    FakeTaskbarPolicyState policyState;
    QWindow window;
    WindowStateController controller(window, savedPlacement(), nullptr, policyState.backend());
    controller.showWindowed();

    // No-op in windowed mode.
    policyState.calls.clear();
    controller.reapplyFullscreenTaskbarPolicy();
    QVERIFY(policyState.calls.isEmpty());

    // No-op when the taskbar is allowed in fullscreen.
    controller.setShowTaskbarInFullscreen(true);
    controller.showFullscreen();
    const quintptr hwnd = static_cast<quintptr>(window.winId());
    QVERIFY(policyState.hasNonRude(hwnd));
    policyState.calls.clear();
    controller.reapplyFullscreenTaskbarPolicy();
    QVERIFY(policyState.calls.isEmpty());
    QVERIFY(policyState.hasNonRude(hwnd));

    // In fullscreen with taskbar suppressed, toggles MarkFullscreenWindow FALSE -> TRUE.
    controller.setShowTaskbarInFullscreen(false);
    QVERIFY(!policyState.hasNonRude(hwnd));
    policyState.calls.clear();
    controller.reapplyFullscreenTaskbarPolicy();
    QCOMPARE(policyState.calls.count(), 2);
    QCOMPARE(policyState.calls.at(0).kind, TaskbarPolicyCall::Kind::Apply);
    QCOMPARE(policyState.calls.at(0).hwnd, hwnd);
    QVERIFY(!policyState.calls.at(0).policy.nonRudeProperty);
    QVERIFY(!policyState.calls.at(0).policy.markFullscreen);
    QCOMPARE(policyState.calls.at(1).kind, TaskbarPolicyCall::Kind::Apply);
    QCOMPARE(policyState.calls.at(1).hwnd, hwnd);
    QVERIFY(!policyState.calls.at(1).policy.nonRudeProperty);
    QVERIFY(policyState.calls.at(1).policy.markFullscreen);
    QVERIFY(!policyState.hasNonRude(hwnd));

    // No-op while minimized in fullscreen.
    window.setWindowStates(Qt::WindowMinimized);
    QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMinimized));
    policyState.calls.clear();
    controller.reapplyFullscreenTaskbarPolicy();
    QVERIFY(policyState.calls.isEmpty());
  }

  void nativeWin32NonRudePropertyLifecycle() {
    QWindow window;
    WindowStateController controller(window, savedPlacement());
    controller.showWindowed();
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd || !IsWindow(hwnd))
      QSKIP("The active QPA platform does not create native Win32 HWNDs.");

    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) == nullptr);

    controller.showFullscreen();
    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) == nullptr);

    controller.setShowTaskbarInFullscreen(true);
    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) != nullptr);

    controller.setShowTaskbarInFullscreen(false);
    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) == nullptr);

    controller.setShowTaskbarInFullscreen(true);
    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) != nullptr);

    controller.showWindowed();
    QVERIFY(GetPropW(hwnd, kNonRudeHwndProperty) == nullptr);
  }
};

int runWindowStateTests(int argc, char **argv) {
  WindowStateTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_windowstate.moc"
