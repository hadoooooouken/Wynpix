#pragma once

#include <QString>

#include <functional>

#include "gui/ports/dialogport.h"
#include "utils/fileoperations.h"

struct FileOpTransferCallbacks {
    std::function<FileOpResult(const QString &destFileName, bool force)> transfer;
    std::function<FileReplaceDecision(const FileReplaceRequest &request)> resolveConflict;
    std::function<bool()> isCancelled;
    QString initialTargetFileName;
};

struct DirOverFileResolution {
    bool proceed = false;
    bool replaceExistingFile = false;
    QString targetDirName;
};

// Returns a unique target name in destDirectory when sourcePath is already
// inside destDirectory (same parent folder), or an empty string otherwise.
[[nodiscard]] QString resolveSameDirectoryCopyName(
    const QString &sourcePath,
    const QString &destDirectory,
    TargetEntryKind kind);

// Runs a single-file copy or move with interactive conflict resolution,
// bounded KeepBoth auto-rename retries, and cancellation checks.
[[nodiscard]] FileOpResult transferSingleFileWithConflictResolution(
    const QString &sourcePath,
    const QString &destDirectory,
    FileReplaceDecision &rememberedDecision,
    const FileOpTransferCallbacks &callbacks);

// Resolves a DIR_TO_FILE collision (a folder copied/moved over an existing file)
// using remembered apply-to-all decisions or the interactive prompt.
[[nodiscard]] DirOverFileResolution resolveDirOverFileCollision(
    const QString &srcDirPath,
    const QString &destDirectory,
    FileReplaceDecision &rememberedDecision,
    const std::function<FileReplaceDecision(const FileReplaceRequest &)> &resolveConflict);
