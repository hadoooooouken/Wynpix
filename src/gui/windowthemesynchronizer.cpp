#include "gui/windowthemesynchronizer.h"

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

COLORREF captionColorFor(const ColorScheme &scheme) {
  const QColor color =
      QColor::fromRgb(SemanticTokens::surfaceWindowFor(scheme.tid));
  return RGB(color.red(), color.green(), color.blue());
}

HRESULT setDwmAttribute(HWND window, DWORD attribute, const void *value,
                        DWORD size) {
  return DwmSetWindowAttribute(
      window, static_cast<DWMWINDOWATTRIBUTE>(attribute), value, size);
}
#endif
} // namespace

WindowThemeSynchronizer::WindowThemeSynchronizer(Settings &settings,
                                                 QObject *parent)
    : QObject(parent), mSettings(settings) {
  QGuiApplication::instance()->installEventFilter(this);
  connect(&settings, &Settings::settingsChanged, this,
          &WindowThemeSynchronizer::scheduleApply);
  connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
          [this](Qt::ColorScheme) {
            mAppliedThemes.clear();
            scheduleApply();
          });
  scheduleApply();
}

bool WindowThemeSynchronizer::eventFilter(QObject *watched, QEvent *event) {
  if (qobject_cast<QWindow *>(watched) == nullptr)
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
  if ((windowStyle & WS_CAPTION) != WS_CAPTION)
    return;

  const ColorScheme &scheme = mSettings.colorScheme();
  const BOOL darkMode = scheme.tid == COLORS_LIGHT ? FALSE : TRUE;
  const COLORREF captionColor =
      darkMode ? captionColorFor(scheme) : kDwmColorDefault;
  const AppliedWindowTheme desiredTheme{
      .nativeHandle = reinterpret_cast<quintptr>(nativeWindow),
      .darkMode = darkMode == TRUE,
      .captionColor = static_cast<quint32>(captionColor),
  };
  const auto appliedTheme = mAppliedThemes.constFind(&window);
  if (appliedTheme != mAppliedThemes.cend() &&
      appliedTheme->nativeHandle == desiredTheme.nativeHandle &&
      appliedTheme->darkMode == desiredTheme.darkMode &&
      appliedTheme->captionColor == desiredTheme.captionColor) {
    return;
  }

  HRESULT result = setDwmAttribute(nativeWindow, kImmersiveDarkModeAttribute,
                                   &darkMode, sizeof(darkMode));
  if (FAILED(result)) {
    result = setDwmAttribute(nativeWindow,
                             kLegacyImmersiveDarkModeAttribute, &darkMode,
                             sizeof(darkMode));
  }
  if (FAILED(result)) {
    qWarning() << "WindowThemeSynchronizer: DWM could not set the title bar "
                  "theme, HRESULT"
               << Qt::hex << static_cast<quint32>(result);
  }

  const HRESULT captionResult =
      setDwmAttribute(nativeWindow, kCaptionColorAttribute, &captionColor,
                      sizeof(captionColor));
  if (SUCCEEDED(result)) {
    if (IsIconic(nativeWindow)) {
      mAppliedThemes.remove(&window);
    } else {
      if (FAILED(captionResult)) {
        const BOOL active =
            GetForegroundWindow() == nativeWindow ? TRUE : FALSE;
        SendMessageW(nativeWindow, WM_NCACTIVATE, active ? FALSE : TRUE, 0);
        SendMessageW(nativeWindow, WM_NCACTIVATE, active ? TRUE : FALSE, 0);
      }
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
  connect(&window, &QObject::destroyed, this, [this, trackedWindow = &window]() {
    mAppliedThemes.remove(trackedWindow);
    mTrackedWindows.remove(trackedWindow);
  });
}
