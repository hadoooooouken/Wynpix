#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QtGlobal>

class QEvent;
class QWindow;
class Settings;

class WindowThemeSynchronizer final : public QObject {
public:
  explicit WindowThemeSynchronizer(Settings &settings,
                                   QObject *parent = nullptr);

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

  Settings &mSettings;
  QHash<QWindow *, AppliedWindowTheme> mAppliedThemes;
  QSet<QWindow *> mTrackedWindows;
  bool mApplyQueued = false;
};
