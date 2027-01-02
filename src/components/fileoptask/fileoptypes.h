#pragma once

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

// A single copy/move request submitted to FileOpController. paths are the
// top-level items the person selected (files and/or directories); directory
// entries are expanded recursively by FileOperationTask::run().
struct FileOpRequest {
    quint64 requestId = 0;
    QList<QString> paths;
    QString destDirectory;
    bool isMove = false;
};

// Emitted after each individual file is copied or moved, so the caller can
// surface lightweight progress feedback. There is intentionally no running
// "total": computing one upfront would require a separate recursive
// pre-walk of the same tree FileOperationTask is about to walk anyway,
// doubling I/O for what is meant to stay a lightweight status line.
struct FileOpProgress {
    QString currentPath;
    int filesDone = 0;
    bool isMove = false;
};

// Emitted once when a submitted FileOpRequest is done, either because every
// path was processed or because the person hit Cancel in FileReplaceDialog
// (there is no separate progress-UI Cancel control yet).
struct FileOpSummary {
    quint64 requestId = 0;
    bool cancelled = false;
    int filesProcessed = 0;
    int dirsProcessed = 0;
    int errorCount = 0;
    bool isMove = false;
    QStringList affectedDirectories;
    QString firstErrorName;
    QString firstErrorReason;

    [[nodiscard]] int itemsProcessed() const noexcept {
        return filesProcessed + dirsProcessed;
    }
};

struct MovedEntriesBatch {
    QStringList filePaths;
    QStringList dirPaths;

    [[nodiscard]] bool isEmpty() const noexcept {
        return filePaths.isEmpty() && dirPaths.isEmpty();
    }

    [[nodiscard]] qsizetype totalCount() const noexcept {
        return filePaths.size() + dirPaths.size();
    }
};

Q_DECLARE_METATYPE(FileOpProgress)
Q_DECLARE_METATYPE(FileOpSummary)
Q_DECLARE_METATYPE(MovedEntriesBatch)
