#include "fileopresolution.h"

#include <QDir>
#include <QFileInfo>

#include "utils/filenamevalidation.h"

namespace {
constexpr int kMaxAutoRenameAttempts = 2;
} // namespace

QString resolveSameDirectoryCopyName(const QString &sourcePath,
                                     const QString &destDirectory,
                                     TargetEntryKind kind) {
    const QFileInfo srcFi(sourcePath);
    if (!isSameDirectoryPath(srcFi.absolutePath(), destDirectory))
        return {};
    return FileOperations::uniqueTargetFileName(destDirectory, srcFi.fileName(), kind);
}

FileOpResult transferSingleFileWithConflictResolution(
    const QString &sourcePath,
    const QString &destDirectory,
    FileReplaceDecision &rememberedDecision,
    const FileOpTransferCallbacks &callbacks) {
    if (callbacks.isCancelled && callbacks.isCancelled())
        return FileOpResult::NOTHING_TO_DO;

    const QFileInfo srcFi(sourcePath);
    QString targetFileName = callbacks.initialTargetFileName;
    const bool rememberReplaceAll =
        targetFileName.isEmpty() &&
        rememberedDecision.applyToAll &&
        rememberedDecision.action == FileReplaceAction::Replace;
    FileOpResult result = callbacks.transfer(targetFileName, rememberReplaceAll);
    if (callbacks.isCancelled && callbacks.isCancelled())
        return FileOpResult::NOTHING_TO_DO;

    int autoRenameAttempts = 0;
    while (result == FileOpResult::DESTINATION_FILE_EXISTS) {
        if (callbacks.isCancelled && callbacks.isCancelled())
            return FileOpResult::NOTHING_TO_DO;

        const QString currentName =
            targetFileName.isEmpty() ? srcFi.fileName() : targetFileName;

        if (rememberedDecision.applyToAll) {
            if (rememberedDecision.action == FileReplaceAction::Skip)
                return FileOpResult::DESTINATION_FILE_EXISTS;
            if (rememberedDecision.action == FileReplaceAction::KeepBoth) {
                const QString uniqueName =
                    FileOperations::uniqueTargetFileName(destDirectory, srcFi.fileName());
                if (autoRenameAttempts < kMaxAutoRenameAttempts &&
                    !uniqueName.isEmpty() &&
                    uniqueName != currentName) {
                    ++autoRenameAttempts;
                    targetFileName = uniqueName;
                    result = callbacks.transfer(targetFileName, false);
                    if (callbacks.isCancelled && callbacks.isCancelled())
                        return FileOpResult::NOTHING_TO_DO;
                    continue;
                }
                rememberedDecision = {};
            }
        }

        const QString srcPath = srcFi.absoluteFilePath();
        const QString dstPath = QDir(destDirectory).filePath(currentName);
        const FileReplaceDecision dialogResult =
            callbacks.resolveConflict({.sourcePath = srcPath,
                                       .targetPath = dstPath,
                                       .mode = FILE_TO_FILE,
                                       .multiple = true});
        if (dialogResult.cancels()) {
            rememberedDecision = dialogResult;
            return FileOpResult::DESTINATION_FILE_EXISTS;
        }
        if (dialogResult.applyToAll && dialogResult.action != FileReplaceAction::Rename)
            rememberedDecision = dialogResult;
        else
            rememberedDecision = {};

        if (dialogResult.action == FileReplaceAction::Skip)
            return FileOpResult::DESTINATION_FILE_EXISTS;

        bool force = false;
        if (dialogResult.action == FileReplaceAction::Replace) {
            force = true;
        } else if (dialogResult.action == FileReplaceAction::KeepBoth) {
            targetFileName =
                FileOperations::uniqueTargetFileName(destDirectory, srcFi.fileName());
            autoRenameAttempts = 0;
        } else if (dialogResult.action == FileReplaceAction::Rename) {
            targetFileName = dialogResult.customFileName;
        }
        result = callbacks.transfer(targetFileName, force);
        if (callbacks.isCancelled && callbacks.isCancelled())
            return FileOpResult::NOTHING_TO_DO;
    }
    return result;
}

DirOverFileResolution resolveDirOverFileCollision(
    const QString &srcDirPath,
    const QString &destDirectory,
    FileReplaceDecision &rememberedDecision,
    const std::function<FileReplaceDecision(const FileReplaceRequest &)> &resolveConflict) {
    const QFileInfo srcFi(srcDirPath);
    const QString srcName = srcFi.fileName();
    const QString dstPath = QDir(destDirectory).filePath(srcName);

    if (rememberedDecision.applyToAll) {
        if (rememberedDecision.action == FileReplaceAction::Skip)
            return {.proceed = false};
        if (rememberedDecision.action == FileReplaceAction::Replace)
            return {.proceed = true, .replaceExistingFile = true, .targetDirName = srcName};
        if (rememberedDecision.action == FileReplaceAction::KeepBoth) {
            return {.proceed = true,
                    .replaceExistingFile = false,
                    .targetDirName = FileOperations::uniqueTargetFileName(
                        destDirectory, srcName, TargetEntryKind::Directory)};
        }
    }

    const FileReplaceDecision dialogResult =
        resolveConflict({.sourcePath = srcFi.absoluteFilePath(),
                         .targetPath = dstPath,
                         .mode = DIR_TO_FILE,
                         .multiple = true});
    if (dialogResult.cancels()) {
        rememberedDecision = dialogResult;
        return {.proceed = false};
    }
    if (dialogResult.applyToAll && dialogResult.action != FileReplaceAction::Rename)
        rememberedDecision = dialogResult;
    else
        rememberedDecision = {};

    if (dialogResult.action == FileReplaceAction::Skip)
        return {.proceed = false};
    if (dialogResult.action == FileReplaceAction::KeepBoth) {
        return {.proceed = true,
                .replaceExistingFile = false,
                .targetDirName = FileOperations::uniqueTargetFileName(
                    destDirectory, srcName, TargetEntryKind::Directory)};
    }
    if (dialogResult.action == FileReplaceAction::Rename) {
        return {.proceed = true,
                .replaceExistingFile = false,
                .targetDirName = dialogResult.customFileName};
    }
    return {.proceed = dialogResult.action == FileReplaceAction::Replace,
            .replaceExistingFile = dialogResult.action == FileReplaceAction::Replace,
            .targetDirName = srcName};
}
