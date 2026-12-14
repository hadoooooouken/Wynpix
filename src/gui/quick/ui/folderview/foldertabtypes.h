#pragma once

#include <QtQml/qqmlregistration.h>

#include "components/foldertabs/tabmanager.h"
#include "components/foldertabs/tabmodel.h"

// QML registrations of the folder-tab types, which live in the
// UI-independent view components.

struct TabManagerForeign {
    Q_GADGET
    QML_FOREIGN(TabManager)
    QML_NAMED_ELEMENT(TabManager)
    QML_UNCREATABLE("Provided by FolderViewController.tabManager")
};

struct TabModelForeign {
    Q_GADGET
    QML_FOREIGN(TabModel)
    QML_NAMED_ELEMENT(TabModel)
    QML_UNCREATABLE("Provided by TabManager")
};

struct TabFilterModelForeign {
    Q_GADGET
    QML_FOREIGN(TabFilterModel)
    QML_NAMED_ELEMENT(TabFilterModel)
    QML_UNCREATABLE("Provided by TabManager")
};
