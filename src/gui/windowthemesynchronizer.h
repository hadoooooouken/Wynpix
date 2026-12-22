#pragma once

#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QtGlobal>

class QEvent;
class QWindow;
class Settings;

class WindowThemeSynchronizer final : public QObject,
                                      public QAbstractNativeEventFilter {
public:
  explicit WindowThemeSynchronizer(Settings &settings,
                                   QObject *parent = nullptr);
  ~WindowThemeSynchronizer() override;

  bool nativeEventFilter(const QByteArray &eventType, void *message,
                         qintptr *result) override;

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  struct AppliedWindowTheme {
    quintptr nativeHandle;
    bool darkMode;
    quint32 captionColor;
  };

  void scheduleApply();
  void applyToTopLevelWindows();
  void applyToWindow(QWindow &window);
  void trackWindow(QWindow &window);
  void clearStateForHandle(quintptr nativeHandle);

  Settings &mSettings;
  QHash<QWindow *, AppliedWindowTheme> mAppliedThemes;
  QSet<quintptr> mPendingFrameRefresh;
  QSet<QWindow *> mTrackedWindows;
  bool mApplyQueued = false;
};
