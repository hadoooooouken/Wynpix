#include "actionbridge.h"

#include "gui/quick/bridges/actiondispatcher.h"
#include "gui/quick/bridges/qmlinputevents.h"

#include <QDebug>
#include <QMetaObject>

#include <memory>

//------------------------------------------------------------------------------
ActionBridge::ActionBridge(IActionDispatcher &dispatcher, QObject *parent)
    : QObject(parent), mDispatcher(dispatcher) {}

//------------------------------------------------------------------------------
bool ActionBridge::invoke(const QString &name) {
  return mDispatcher.invoke(name);
}

QString ActionBridge::shortcutFor(const QString &name) const {
  return mDispatcher.shortcutFor(name);
}

//------------------------------------------------------------------------------
bool ActionBridge::handleKeyEvent(QObject *event) {
  const std::unique_ptr<QKeyEvent> keyEvent =
      QmlInputEvents::keyPressFrom(event);
  if (!keyEvent) {
    qWarning() << "ActionBridge::handleKeyEvent: not a QML KeyEvent:" << event;
    return false;
  }
  return mDispatcher.processEvent(*keyEvent);
}

QString ActionBridge::shortcutText(QObject *event) const {
  const std::unique_ptr<QKeyEvent> keyEvent =
      QmlInputEvents::keyPressFrom(event);
  if (!keyEvent) {
    qWarning() << "ActionBridge::shortcutText: not a QML KeyEvent:" << event;
    return {};
  }
  return mDispatcher.shortcutText(*keyEvent);
}

bool ActionBridge::matchesShortcut(const QString &name, QObject *event) const {
  const std::unique_ptr<QKeyEvent> keyEvent =
      QmlInputEvents::keyPressFrom(event);
  if (!keyEvent) {
    qWarning() << "ActionBridge::matchesShortcut: not a QML KeyEvent:" << event;
    return false;
  }
  return mDispatcher.matchesShortcut(name, *keyEvent);
}

QString ActionBridge::keyText(QObject *event) const {
  const std::unique_ptr<QKeyEvent> keyEvent =
      QmlInputEvents::keyPressFrom(event);
  if (!keyEvent) {
    qWarning() << "ActionBridge::keyText: not a QML KeyEvent:" << event;
    return {};
  }
  return mDispatcher.keyText(*keyEvent);
}

QString ActionBridge::wheelShortcutText(QObject *event) const {
  const std::unique_ptr<QWheelEvent> wheelEvent =
      QmlInputEvents::wheelFrom(event);
  if (!wheelEvent) {
    qWarning() << "ActionBridge::wheelShortcutText: not a QML WheelEvent:"
               << event;
    return {};
  }
  return mDispatcher.shortcutText(*wheelEvent);
}

QString ActionBridge::mousePressShortcutText(QObject *event) const {
  return mouseShortcutText(event, QEvent::MouseButtonPress);
}

QString ActionBridge::mouseReleaseShortcutText(QObject *event) const {
  return mouseShortcutText(event, QEvent::MouseButtonRelease);
}

QString ActionBridge::mouseDoubleClickShortcutText(QObject *event) const {
  return mouseShortcutText(event, QEvent::MouseButtonDblClick);
}

QString ActionBridge::mouseShortcutText(QObject *event,
                                        QEvent::Type type) const {
  const std::unique_ptr<QMouseEvent> mouseEvent = readMouseEvent(event, type);
  if (!mouseEvent)
    return {};
  return mDispatcher.shortcutText(*mouseEvent);
}

bool ActionBridge::handleWheelEvent(QObject *event) {
  const std::unique_ptr<QWheelEvent> wheelEvent =
      QmlInputEvents::wheelFrom(event);
  if (!wheelEvent) {
    qWarning() << "ActionBridge::handleWheelEvent: not a QML WheelEvent:"
               << event;
    return false;
  }
  return mDispatcher.processEvent(*wheelEvent);
}

bool ActionBridge::handleMousePress(QObject *event) {
  return handleMouseEvent(event, QEvent::MouseButtonPress);
}

void ActionBridge::scheduleMousePress(QObject *event) {
  std::shared_ptr<QMouseEvent> mouseEvent =
      readMouseEvent(event, QEvent::MouseButtonPress);
  if (!mouseEvent)
    return;
  QMetaObject::invokeMethod(
      this,
      [this, mouseEvent = std::move(mouseEvent)]() {
        mDispatcher.processEvent(*mouseEvent);
      },
      Qt::QueuedConnection);
}

bool ActionBridge::handleMouseRelease(QObject *event) {
  return handleMouseEvent(event, QEvent::MouseButtonRelease);
}

bool ActionBridge::handleMouseDoubleClick(QObject *event) {
  return handleMouseEvent(event, QEvent::MouseButtonDblClick);
}

std::unique_ptr<QMouseEvent> ActionBridge::readMouseEvent(QObject *event,
                                                          QEvent::Type type) const {
  std::unique_ptr<QMouseEvent> mouseEvent =
      QmlInputEvents::mouseButtonFrom(event, type);
  if (!mouseEvent)
    qWarning() << "ActionBridge: not a QML MouseEvent:" << event;
  return mouseEvent;
}

bool ActionBridge::handleMouseEvent(QObject *event, QEvent::Type type) {
  const std::unique_ptr<QMouseEvent> mouseEvent = readMouseEvent(event, type);
  if (!mouseEvent)
    return false;
  return mDispatcher.processEvent(*mouseEvent);
}
