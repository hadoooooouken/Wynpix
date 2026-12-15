#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <Qt>

#include "components/foldertabs/tabstate.h"
#include "settings_types.h"

// Result of validating a file/folder drop onto an existing folder tab.
struct TabDropValidationResult {
    bool valid = false;
    QString destinationDir;
    QStringList transferPaths;
};

// Result of validating a folder drop onto the empty tab strip area or '+' button.
struct StripDropValidationResult {
    bool valid = false;
    QStringList folderPaths;
};

// Effective action resolved from FolderDropAction setting and Ctrl/Shift modifiers.
enum class ResolvedTabDropAction {
    Invalid,
    Copy,
    Move,
    Ask,
};

// Validates whether local URLs can be copied or moved into targetTab.
// Rejects tabs in an error state, missing or non-directory destinations, drops
// whose items all reside in targetTab's directory, and drops containing the
// target folder itself or any of its ancestors.
[[nodiscard]] TabDropValidationResult validateTabDrop(const TabState &targetTab,
                                                      const QList<QUrl> &urls);

// Validates whether local URLs dropped onto the empty tab strip or '+' button
// represent one or more existing directories (rejects regular files or mixed lists).
[[nodiscard]] StripDropValidationResult validateStripFolderDrop(const QList<QUrl> &urls);

// Resolves the drop action from configuredAction and live keyboard modifiers:
// Ctrl forces Copy, Shift forces Move, otherwise configuredAction applies.
[[nodiscard]] ResolvedTabDropAction resolveTabDropAction(FolderDropAction configuredAction,
                                                         Qt::KeyboardModifiers modifiers);
