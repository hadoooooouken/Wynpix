#include "gui/windowthemesynchronizer.h"

#include <QByteArrayView>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPlatformSurfaceEvent>
#include <QStyleHints>
#include <QWindow>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <QDebug>

#include "gui/semantictokens.h"
#endif

#include "settings.h"

namespace {
#ifdef Q_OS_WIN
constexpr DWORD kImmersiveDarkModeAttribute = 20;
constexpr DWORD kLegacyImmersiveDarkModeAttribute = 19;
constexpr DWORD kCaptionColorAttribute = 35;
constexpr COLORREF kDwmColorDefault = 0xFFFFFFFFU;
constexpr QByteArrayView kWindowsGenericMsgEventType = "windows_generic_MSG";

bool hasCaptionStyle(DWORD style) {
  return (style & WS_CAPTION) == WS_CAPTION;
}

QWindow *findTopLevelWindow(HWND nativeWindow) {
  const quintptr targetHandle = reinterpret_cast<quintptr>(nativeWindow);
  for (QWindow *window : QGuiApplication::topLevelWindows()) {
    if (window->handle() &&
        static_cast<quintptr>(window->winId()) == targetHandle) {
      return window;
    }
  }
  return nullptr;
}

COLORREF captionColorFor(const ColorScheme &scheme) {
  const QColor color =
      QColor::fromRgb(SemanticTokens::surfaceWindowFor(scheme.tid));
  return RGB(color.red(), color.green(), color.blue());
}

struct DwmTitleBarTheme {
  BOOL darkMode = FALSE;
  COLORREF captionColor = kDwmColorDefault;
};

struct DwmApplyResult {
  HRESULT darkModeResult = E_FAIL;
  HRESULT captionColorResult = E_FAIL;
};

HRESULT setDwmAttribute(HWND window, DWORD attribute, const void *value,
                        DWORD size) {
  return DwmSetWindowAttribute(
      window, static_cast<DWMWINDOWATTRIBUTE>(attribute), value, size);
}

DwmTitleBarTheme titleBarThemeFor(const ColorScheme &scheme) {
  const BOOL darkMode = scheme.tid == COLORS_LIGHT ? FALSE : TRUE;
  const COLORREF captionColor =
      darkMode ? captionColorFor(scheme) : kDwmColorDefault;
  return {
      .darkMode = darkMode,
      .captionColor = captionColor,
  };
}

DwmApplyResult applyDwmTitleBarTheme(HWND window,
                                     const DwmTitleBarTheme &theme) {
  HRESULT result = setDwmAttribute(window, kImmersiveDarkModeAttribute,
                                   &theme.darkMode, sizeof(theme.darkMode));
  if (FAILED(result)) {
    result = setDwmAttribute(window, kLegacyImmersiveDarkModeAttribute,
                             &theme.darkMode, sizeof(theme.darkMode));
  }
  if (FAILED(result)) {
    qWarning() << "WindowThemeSynchronizer: DWM could not set the title bar "
                  "theme, HRESULT"
               << Qt::hex << static_cast<quint32>(result);
  }

  const HRESULT captionResult =
      setDwmAttribute(window, kCaptionColorAttribute, &theme.captionColor,
                      sizeof(theme.captionColor));
  return {
      .darkModeResult = result,
      .captionColorResult = captionResult,
  };
}
#endif
} // namespace

WindowThemeSynchronizer::WindowThemeSynchronizer(Settings &settings,
                                                 QObject *parent)
    : QObject(parent), mSettings(settings) {
  QGuiApplication::instance()->installEventFilter(this);
  QGuiApplication::instance()->installNativeEventFilter(this);
  connect(&settings, &Settings::settingsChanged, this,
          &WindowThemeSynchronizer::scheduleApply);
  connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
          [this](Qt::ColorScheme) {
            mAppliedThemes.clear();
            scheduleApply();
          });
  scheduleApply();
}

WindowThemeSynchronizer::~WindowThemeSynchronizer() {
  if (QCoreApplication *app = QCoreApplication::instance()) {
    app->removeNativeEventFilter(this);
    app->removeEventFilter(this);
  }
}

bool WindowThemeSynchronizer::nativeEventFilter(const QByteArray &eventType,
                                                void *message,
                                                qintptr *result) {
  Q_UNUSED(result);
#ifdef Q_OS_WIN
  if (eventType != kWindowsGenericMsgEventType || message == nullptr)
    return false;

  const auto *msg = static_cast<const MSG *>(message);
  if (msg->hwnd == nullptr)
    return false;

  const quintptr nativeHandle = reinterpret_cast<quintptr>(msg->hwnd);
  if (msg->message == WM_NCDESTROY) {
    clearStateForHandle(nativeHandle);
    return false;
  }

  if (msg->message != WM_STYLECHANGED || msg->wParam != GWL_STYLE ||
      msg->lParam == 0) {
    return false;
  }

  const auto *styles = reinterpret_cast<const STYLESTRUCT *>(msg->lParam);
  if ((styles->styleOld & WS_CHILD) != 0 ||
      (styles->styleNew & WS_CHILD) != 0) {
    return false;
  }

  QWindow *topLevelWindow = findTopLevelWindow(msg->hwnd);
  if (topLevelWindow == nullptr)
    return false;

  const bool hadCaption = hasCaptionStyle(styles->styleOld);
  const bool hasCaption = hasCaptionStyle(styles->styleNew);
  if (hadCaption && !hasCaption) {
    mAppliedThemes.remove(topLevelWindow);
    mPendingFrameRefresh.remove(nativeHandle);
  } else if (!hadCaption && hasCaption) {
    mAppliedThemes.remove(topLevelWindow);
    mPendingFrameRefresh.insert(nativeHandle);
    applyDwmTitleBarTheme(msg->hwnd, titleBarThemeFor(mSettings.colorScheme()));
    scheduleApply();
  }
#else
  Q_UNUSED(eventType);
  Q_UNUSED(message);
#endif
  return false;
}

bool WindowThemeSynchronizer::eventFilter(QObject *watched, QEvent *event) {
  QWindow *window = qobject_cast<QWindow *>(watched);
  if (window == nullptr)
    return QObject::eventFilter(watched, event);

  if (event->type() == QEvent::Show) {
    scheduleApply();
  } else if (event->type() == QEvent::WindowStateChange) {
    scheduleApply();
  } else if (event->type() == QEvent::PlatformSurface) {
    const auto *surfaceEvent = static_cast<QPlatformSurfaceEvent *>(event);
    if (surfaceEvent->surfaceEventType() ==
        QPlatformSurfaceEvent::SurfaceCreated) {
      scheduleApply();
    } else if (surfaceEvent->surfaceEventType() ==
               QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
      mAppliedThemes.remove(window);
      if (window->handle())
        clearStateForHandle(static_cast<quintptr>(window->winId()));
    }
  }
  return QObject::eventFilter(watched, event);
}

void WindowThemeSynchronizer::scheduleApply() {
  if (mApplyQueued)
    return;

  mApplyQueued = true;
  QMetaObject::invokeMethod(
      this,
      [this]() {
        mApplyQueued = false;
        applyToTopLevelWindows();
      },
      Qt::QueuedConnection);
}

void WindowThemeSynchronizer::applyToTopLevelWindows() {
  for (QWindow *window : QGuiApplication::topLevelWindows()) {
    if (window->isVisible())
      applyToWindow(*window);
  }
}

void WindowThemeSynchronizer::applyToWindow(QWindow &window) {
#ifdef Q_OS_WIN
  const Qt::WindowType type = window.type();
  if (!window.isVisible() || !window.handle() ||
      window.flags().testFlag(Qt::FramelessWindowHint) ||
      type == Qt::Popup || type == Qt::ToolTip ||
      window.windowStates().testFlag(Qt::WindowFullScreen))
    return;

  const HWND nativeWindow = reinterpret_cast<HWND>(window.winId());
  if (nativeWindow == nullptr || !IsWindow(nativeWindow))
    return;
  const LONG_PTR windowStyle = GetWindowLongPtrW(nativeWindow, GWL_STYLE);
  if (!hasCaptionStyle(static_cast<DWORD>(windowStyle)))
    return;

  const quintptr nativeHandle = reinterpret_cast<quintptr>(nativeWindow);
  const bool needsFrameRefresh = mPendingFrameRefresh.contains(nativeHandle);
  const DwmTitleBarTheme theme = titleBarThemeFor(mSettings.colorScheme());
  const AppliedWindowTheme desiredTheme{
      .nativeHandle = nativeHandle,
      .darkMode = theme.darkMode == TRUE,
      .captionColor = static_cast<quint32>(theme.captionColor),
  };
  const auto appliedTheme = mAppliedThemes.constFind(&window);
  if (!needsFrameRefresh && appliedTheme != mAppliedThemes.cend() &&
      appliedTheme->nativeHandle == desiredTheme.nativeHandle &&
      appliedTheme->darkMode == desiredTheme.darkMode &&
      appliedTheme->captionColor == desiredTheme.captionColor) {
    return;
  }

  const DwmApplyResult applyResult = applyDwmTitleBarTheme(nativeWindow, theme);
  if (SUCCEEDED(applyResult.darkModeResult)) {
    if (IsIconic(nativeWindow)) {
      mAppliedThemes.remove(&window);
    } else {
      if (FAILED(applyResult.captionColorResult) || needsFrameRefresh) {
        const BOOL active =
            GetForegroundWindow() == nativeWindow ? TRUE : FALSE;
        SendMessageW(nativeWindow, WM_NCACTIVATE, active ? FALSE : TRUE, 0);
        SendMessageW(nativeWindow, WM_NCACTIVATE, active ? TRUE : FALSE, 0);
      }
      mPendingFrameRefresh.remove(nativeHandle);
      trackWindow(window);
      mAppliedThemes.insert(&window, desiredTheme);
    }
  }
#else
  Q_UNUSED(window);
#endif
}

void WindowThemeSynchronizer::trackWindow(QWindow &window) {
  if (mTrackedWindows.contains(&window))
    return;

  mTrackedWindows.insert(&window);
  connect(&window, &QObject::destroyed, this,
          [this, trackedWindow = &window]() {
            if (const auto applied = mAppliedThemes.constFind(trackedWindow);
                applied != mAppliedThemes.cend()) {
              mPendingFrameRefresh.remove(applied->nativeHandle);
            }
            mAppliedThemes.remove(trackedWindow);
            mTrackedWindows.remove(trackedWindow);
          });
}

void WindowThemeSynchronizer::clearStateForHandle(quintptr nativeHandle) {
  mPendingFrameRefresh.remove(nativeHandle);
  for (auto it = mAppliedThemes.begin(); it != mAppliedThemes.end();) {
    if (it->nativeHandle == nativeHandle)
      it = mAppliedThemes.erase(it);
    else
      ++it;
  }
}
