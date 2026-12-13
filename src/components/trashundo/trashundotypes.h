#pragma once

#include <QList>
#include <QMetaType>
#include <QString>

// Single file or folder moved to the Windows Recycle Bin during a soft delete.
struct TrashedEntry {
    QString originalPath;
    QString trashPath;
    bool isDir = false;
};

// Atomic undo unit produced by a single deletion action (one item or a multi-selection).
struct TrashBatch {
    QList<TrashedEntry> entries;
    QString sourceDir;
    bool fromSourceList = false;
};

// Outcome of restoring a TrashBatch from the Windows Recycle Bin.
struct UndoRestoreReport {
    QList<TrashedEntry> restored;
    QList<TrashedEntry> collisions;
    QList<TrashedEntry> missing;
    QList<TrashedEntry> failed;
    QString sourceDir;
    bool fromSourceList = false;
};

Q_DECLARE_METATYPE(TrashedEntry)
Q_DECLARE_METATYPE(TrashBatch)
Q_DECLARE_METATYPE(UndoRestoreReport)
