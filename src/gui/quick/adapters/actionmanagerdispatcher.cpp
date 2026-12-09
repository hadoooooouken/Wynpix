#include "actionmanagerdispatcher.h"

#include <QKeyEvent>

#include "components/actionmanager/actionmanager.h"
#include "components/actionmanager/shortcutmap.h"
#include "shortcutbuilder.h"

//------------------------------------------------------------------------------
ActionManagerDispatcher::ActionManagerDispatcher(ActionManager &actionManager)
    : mActionManager(actionManager) {}

//------------------------------------------------------------------------------
QString ActionManagerDispatcher::shortcutFor(const QString &action) const {
  return mActionManager.shortcutForAction(action);
}

bool ActionManagerDispatcher::invoke(const QString &action) {
  return mActionManager.invokeAction(action);
}

bool ActionManagerDispatcher::processEvent(QInputEvent &event) {
  return mActionManager.processEvent(&event);
}

QString ActionManagerDispatcher::shortcutText(QInputEvent &event) const {
  return ShortcutBuilder::fromEvent(&event);
}

QString ActionManagerDispatcher::keyText(const QKeyEvent &event) const {
  return mActionManager.keyForNativeScancode(event.nativeScanCode());
}

bool ActionManagerDispatcher::matchesShortcut(const QString &action,
                                              QInputEvent &event) const {
  const QString shortcut = ShortcutBuilder::fromEvent(&event);
  if (shortcut.isEmpty())
    return false;
  return mActionManager.shortcutsForAction(action).contains(shortcut) ||
         ShortcutRules::actionFor(mActionManager.allShortcuts(), shortcut,
                                  true) == action;
}
