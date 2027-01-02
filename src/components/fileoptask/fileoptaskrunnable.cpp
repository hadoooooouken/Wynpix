#include "fileoptaskrunnable.h"

#include <QCoreApplication>
#include <QDebug>
#include <QMetaObject>
#include <QSemaphore>
#include <optional>
#include <type_traits>
#include <utility>

#include "components/fileoptask/fileopresolution.h"

namespace {

// How often a worker waiting on a GUI-thread call re-checks cancellation.
// Bounds how long ~FileOpController() waits for an in-flight task once the
// GUI event loop has ended.
constexpr int kGuiCallCancelPollMs = 50;
// Progress overlay updates are throttled to ~50-100 ms (plus first/last file).
constexpr qint64 kProgressEmitIntervalMs = 75;
// Model removal batches flush less frequently to avoid UI churn during slow
// cross-volume copies, and are also capped in size.
constexpr qint64 kBatchFlushIntervalMs = 250;
constexpr qsizetype kBatchFlushMaxItems = 256;

template <typename Result>
struct GuiCallState {
    QSemaphore done;
    std::optional<Result> result;
};

// Owned by the queued call; wakes the waiting worker when the call is
// destroyed, whether it ran, skipped its work after cancellation, or was
// discarded together with its context object.
template <typename Result>
class GuiCallCompletion {
public:
    explicit GuiCallCompletion(std::shared_ptr<GuiCallState<Result>> state)
        : state(std::move(state)) {}
    ~GuiCallCompletion() { state->done.release(); }
    GuiCallCompletion(const GuiCallCompletion &) = delete;
    GuiCallCompletion &operator=(const GuiCallCompletion &) = delete;

    void setResult(Result result) { state->result = std::move(result); }

private:
    std::shared_ptr<GuiCallState<Result>> state;
};

// Runs fn on context's thread and waits for its result. Replaces
// Qt::BlockingQueuedConnection, which cannot be abandoned: once the GUI event
// loop has ended, ~FileOpController() would wait for the worker while the
// worker waited for a call the GUI thread never runs. Here the worker gives up
// as soon as cancelled is set, and a call still queued at that point skips fn,
// so no file operation or prompt starts after cancellation. The result lives
// in shared state rather than on the worker's stack, so an abandoned call
// never writes into a finished frame. Returns std::nullopt when cancelled or
// when the call was discarded without running.
template <typename Fn>
std::optional<std::invoke_result_t<Fn &>> invokeOnGuiThread(
    bool marshalToGuiThread, QPointer<QObject> context,
    const std::shared_ptr<std::atomic<bool>> &cancelled, Fn fn) {
    using Result = std::invoke_result_t<Fn &>;
    if (!cancelled) {
        qWarning() << "File operation call has no cancellation flag";
        return std::nullopt;
    }
    if (!marshalToGuiThread) {
        if (cancelled->load())
            return std::nullopt;
        return fn();
    }
    if (!context) {
        qWarning() << "File operation GUI context no longer exists";
        return std::nullopt;
    }
    auto state = std::make_shared<GuiCallState<Result>>();
    auto completion = std::make_shared<GuiCallCompletion<Result>>(state);
    const bool queued = QMetaObject::invokeMethod(
        context.data(),
        [completion = std::move(completion), cancelled, fn = std::move(fn)]() mutable {
            if (!cancelled->load())
                completion->setResult(fn());
        },
        Qt::QueuedConnection);
    if (!queued) {
        qWarning() << "File operation GUI call could not be queued";
        return std::nullopt;
    }
    while (!state->done.tryAcquire(1, kGuiCallCancelPollMs)) {
        if (cancelled->load())
            return std::nullopt;
    }
    return std::move(state->result);
}

QString formatItemError(const QString &path, const QString &errorText) {
    const QString name = QFileInfo(path).fileName();
    if (name.isEmpty())
        return errorText;
    return QStringLiteral("%1: %2").arg(name, errorText);
}

QString shortToastReason(FileOpResult result) {
    if (result == FileOpResult::OTHER_ERROR) {
        return QCoreApplication::translate("FileOperationTask",
                                           "Operation failed");
    }
    QString text = FileOperations::decodeResult(result);
    if (text.endsWith(u'.'))
        text.chop(1);
    return text;
}

bool isDestinationInsideSource(const QString &srcPath, const QString &destDirectory) {
    QFileInfo srcFi(srcPath);
    if (!srcFi.isDir()) {
        return false;
    }

    QString cleanSrc = srcFi.canonicalFilePath();
    if (cleanSrc.isEmpty()) {
        cleanSrc = QDir::cleanPath(srcFi.absoluteFilePath());
    }

    QFileInfo dstFi(destDirectory);
    QString cleanDst = dstFi.canonicalFilePath();
    if (cleanDst.isEmpty()) {
        cleanDst = QDir::cleanPath(dstFi.absoluteFilePath());
    }

    cleanSrc = QDir::cleanPath(cleanSrc);
    cleanDst = QDir::cleanPath(cleanDst);

    if (cleanSrc.isEmpty() || cleanDst.isEmpty()) {
        return false;
    }

    if (QString::compare(cleanSrc, cleanDst, Qt::CaseInsensitive) == 0) {
        return true;
    }

    if (!cleanSrc.endsWith(u'/')) {
        cleanSrc.append(u'/');
    }

    return cleanDst.startsWith(cleanSrc, Qt::CaseInsensitive);
}

} // namespace

void FileOpTaskNotifier::reportProgress(FileOpProgress progress) {
    emit progressReported(std::move(progress));
}

void FileOpTaskNotifier::reportMovedBatch(MovedEntriesBatch batch) {
    emit movedBatchReported(std::move(batch));
}

void FileOpTaskNotifier::reportFinished(FileOpSummary summary) {
    emit operationFinished(std::move(summary));
}

void FileOpTaskNotifier::reportError(QString message) {
    emit errorReported(std::move(message));
}

FileOperationTask::FileOperationTask(FileOpRequest request,
                                     FileOperationTaskBackend backend,
                                     FileOpTaskNotifier &notifier,
                                     std::shared_ptr<std::atomic<bool>> cancelled)
    : request(std::move(request)),
      backend(std::move(backend)),
      notifier(notifier),
      cancelled(std::move(cancelled)) {
    setAutoDelete(true);
}

bool FileOperationTask::isCancelled() const {
    return cancelled && cancelled->load();
}

FileReplaceDecision FileOperationTask::requestReplaceDecision(
    const FileReplaceRequest &replaceRequest) {
    // Ensure the UI reflects everything already moved before blocking on a
    // modal conflict prompt.
    flushMovedBatch();
    flushPendingProgress();
    if (!backend.resolveFileReplace) {
        qWarning() << "File operation backend cannot resolve a file conflict:"
                   << replaceRequest.targetPath;
        return {};
    }
    const std::optional<FileReplaceDecision> decision = invokeOnGuiThread(
        backend.marshalToGuiThread, backend.guiContext, cancelled,
        [resolve = backend.resolveFileReplace, replaceRequest]() {
            return resolve(replaceRequest);
        });
    if (!decision && isCancelled())
        return {.action = FileReplaceAction::Cancel};
    return decision.value_or(FileReplaceDecision{});
}

FileOpResult FileOperationTask::moveFile(const QString &path,
                                         const QString &destDirectory,
                                         const QString &destFileName,
                                         bool force) {
    if (!backend.moveFile) {
        qWarning() << "File operation backend cannot move a file:" << path;
        return FileOpResult::OTHER_ERROR;
    }
    const bool marshal = backend.marshalToGuiThread && backend.marshalFileIoToGuiThread;
    return invokeOnGuiThread(marshal, backend.guiContext, cancelled,
                             [moveFile = backend.moveFile, path, destDirectory,
                              destFileName, force]() {
                                 return moveFile(path, destDirectory, destFileName, force);
                             })
        .value_or(FileOpResult::OTHER_ERROR);
}

FileOpResult FileOperationTask::removeDir(const QString &dirPath) {
    if (!backend.removeDir) {
        qWarning() << "File operation backend cannot remove a directory:" << dirPath;
        return FileOpResult::OTHER_ERROR;
    }
    const bool marshal = backend.marshalToGuiThread && backend.marshalFileIoToGuiThread;
    return invokeOnGuiThread(marshal, backend.guiContext, cancelled,
                             [removeDir = backend.removeDir, dirPath]() {
                                 return removeDir(dirPath);
                             })
        .value_or(FileOpResult::OTHER_ERROR);
}

void FileOperationTask::reportProgressThrottled(const QString &currentPath,
                                                int filesDone,
                                                bool isMove) {
    FileOpProgress progress{currentPath, filesDone, isMove};
    if (filesDone == 1 || !progressTimer.isValid() ||
        progressTimer.elapsed() >= kProgressEmitIntervalMs) {
        hasPendingProgress = false;
        progressTimer.restart();
        notifier.reportProgress(std::move(progress));
        return;
    }
    lastProgress = std::move(progress);
    hasPendingProgress = true;
}

void FileOperationTask::flushPendingProgress() {
    if (!hasPendingProgress)
        return;
    hasPendingProgress = false;
    progressTimer.restart();
    notifier.reportProgress(std::move(lastProgress));
    lastProgress = {};
}

void FileOperationTask::queueMovedFile(const QString &path) {
    pendingMovedBatch.filePaths.append(path);
    if (pendingMovedBatch.totalCount() >= kBatchFlushMaxItems ||
        (batchFlushTimer.isValid() && batchFlushTimer.elapsed() >= kBatchFlushIntervalMs)) {
        flushMovedBatch();
    }
}

void FileOperationTask::queueMovedDir(const QString &path) {
    pendingMovedBatch.dirPaths.append(path);
    if (pendingMovedBatch.totalCount() >= kBatchFlushMaxItems ||
        (batchFlushTimer.isValid() && batchFlushTimer.elapsed() >= kBatchFlushIntervalMs)) {
        flushMovedBatch();
    }
}

void FileOperationTask::flushMovedBatch() {
    if (pendingMovedBatch.isEmpty())
        return;
    MovedEntriesBatch batch = std::move(pendingMovedBatch);
    pendingMovedBatch = {};
    batchFlushTimer.restart();
    notifier.reportMovedBatch(std::move(batch));
}

void FileOperationTask::recordError(const QString &path,
                                    const QString &shortReason,
                                    const QString &reportedDetail) {
    ++errorCount;
    if (firstErrorName.isEmpty() && firstErrorReason.isEmpty()) {
        firstErrorName = QFileInfo(path).fileName();
        firstErrorReason = shortReason;
    }
    const QString errorText =
        formatItemError(path, reportedDetail.isEmpty() ? shortReason : reportedDetail);
    notifier.reportError(errorText);
    qDebug() << errorText;
}

void FileOperationTask::run() {
    progressTimer.start();
    batchFlushTimer.start();
    FileReplaceDecision overwriteFiles;
    for (const auto &path : std::as_const(request.paths)) {
        if (isCancelled())
            break;
        if (request.isMove)
            processMove(path, request.destDirectory, overwriteFiles, true);
        else
            processCopy(path, request.destDirectory, overwriteFiles, true);
        if (overwriteFiles.cancels() || isCancelled())
            break;
    }

    flushMovedBatch();
    flushPendingProgress();

    FileOpSummary summary;
    summary.requestId = request.requestId;
    summary.cancelled = overwriteFiles.cancels() || isCancelled();
    summary.filesProcessed = filesProcessed;
    summary.dirsProcessed = dirsProcessed;
    summary.errorCount = errorCount;
    summary.isMove = request.isMove;
    summary.affectedDirectories = std::move(affectedDirectories);
    summary.firstErrorName = std::move(firstErrorName);
    summary.firstErrorReason = std::move(firstErrorReason);
    notifier.reportFinished(std::move(summary));
}

// SINGLE FILE / DIR COPY, recursive.
// Direct port of the former Core::doInteractiveCopy(); the file-replace
// prompt runs on the configured backend context, and errors are
// reported through FileOpTaskNotifier instead of from this worker thread.
void FileOperationTask::processCopy(const QString &path, const QString &destDirectory,
                                    FileReplaceDecision &overwriteFiles,
                                    bool topLevel) {
    if (isCancelled())
        return;

    QFileInfo srcFi(path);
    if (srcFi.isDir() && isDestinationInsideSource(path, destDirectory)) {
        recordError(
            path,
            QCoreApplication::translate(
                "FileOperationTask",
                "Cannot copy a directory into itself or a subdirectory of itself"));
        return;
    }
    const bool sameParentDir = isSameDirectoryPath(srcFi.absolutePath(), destDirectory);
    // SINGLE FILE COPY
    // ===========================================================================
    if (!srcFi.isDir()) {
        QString initialTargetName;
        if (sameParentDir) {
            initialTargetName = resolveSameDirectoryCopyName(
                path, destDirectory, TargetEntryKind::File);
            if (initialTargetName.isEmpty()) {
                recordError(
                    path,
                    QCoreApplication::translate(
                        "FileOperationTask", "Could not generate a unique copy name"));
                return;
            }
        }
        const FileOpResult result = transferSingleFileWithConflictResolution(
            path, destDirectory, overwriteFiles,
            {
                .transfer = [&path, &destDirectory](const QString &destFileName, bool force) {
                    FileOpResult opResult;
                    FileOperations::copyFileTo(path, destDirectory, destFileName, force, opResult);
                    return opResult;
                },
                .resolveConflict = [this](const FileReplaceRequest &req) {
                    return requestReplaceDecision(req);
                },
                .isCancelled = [this]() { return isCancelled(); },
                .initialTargetFileName = initialTargetName,
            });
        if (isCancelled())
            return;
        if (result != FileOpResult::SUCCESS &&
            result != FileOpResult::NOTHING_TO_DO &&
            result != FileOpResult::DESTINATION_FILE_EXISTS) {
            recordError(path, shortToastReason(result),
                        FileOperations::decodeResult(result));
        }
        if (result == FileOpResult::SUCCESS) {
            ++filesProcessed;
            if (topLevel) {
                const QString destinationPath =
                    QDir::cleanPath(QDir(destDirectory).absolutePath());
                if (!affectedDirectories.contains(destinationPath,
                                                   Qt::CaseInsensitive)) {
                    affectedDirectories.append(destinationPath);
                }
            }
            reportProgressThrottled(path, filesProcessed, /*isMove=*/false);
        }
        return;
    }
    // DIR COPY (RECURSIVE)
    // =======================================================================
    QDir srcDir(srcFi.absoluteFilePath());
    QString targetDirName = srcFi.fileName();
    if (sameParentDir) {
        targetDirName = resolveSameDirectoryCopyName(
            path, destDirectory, TargetEntryKind::Directory);
        if (targetDirName.isEmpty()) {
            recordError(
                path,
                QCoreApplication::translate(
                    "FileOperationTask", "Could not generate a unique directory copy name"));
            return;
        }
    }
    QFileInfo dstFi(QDir(destDirectory).filePath(targetDirName));
    QDir dstDir(dstFi.absoluteFilePath());
    if (dstFi.exists() && !dstFi.isDir()) { // overwriting file with a folder
        const DirOverFileResolution resolution = resolveDirOverFileCollision(
            srcFi.absoluteFilePath(), destDirectory, overwriteFiles,
            [this](const FileReplaceRequest &req) { return requestReplaceDecision(req); });
        if (!resolution.proceed)
            return;
        dstFi.setFile(QDir(destDirectory).filePath(resolution.targetDirName));
        dstDir.setPath(dstFi.absoluteFilePath());
        if (resolution.replaceExistingFile) {
            // remove dst file; give up if not writable
            FileOpResult result;
            FileOperations::removeFile(dstFi.absoluteFilePath(), result);
            if (result != FileOpResult::SUCCESS) {
                recordError(dstFi.absoluteFilePath(), shortToastReason(result),
                            FileOperations::decodeResult(result));
                return;
            }
        }
        if (!dstDir.mkpath(".")) {
            recordError(dstDir.absolutePath(),
                        QCoreApplication::translate(
                            "FileOperationTask", "Could not create directory"));
            return;
        }
    } else if (!dstDir.mkpath(".")) {
        recordError(dstDir.absolutePath(),
                    QCoreApplication::translate(
                        "FileOperationTask", "Could not create directory"));
        return;
    }
    ++dirsProcessed;
    if (topLevel) {
        const QString targetPath = QDir::cleanPath(dstDir.absolutePath());
        if (!affectedDirectories.contains(targetPath, Qt::CaseInsensitive))
            affectedDirectories.append(targetPath);
    }
    // copy all contents
    QStringList entryList =
        srcDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                         QDir::Hidden | QDir::System);
    for (const auto &entry : std::as_const(entryList)) {
        if (isCancelled())
            return;
        processCopy(srcDir.absolutePath() + "/" + entry, dstDir.absolutePath(),
                    overwriteFiles, false);
        if (overwriteFiles.cancels())
            return;
    }
}

// SINGLE FILE / DIR MOVE, recursive.
// Direct port of the former Core::doInteractiveMove(). The backend marshals
// model bookkeeping and file-replace prompts to the GUI thread in the app.
void FileOperationTask::processMove(const QString &path, const QString &destDirectory,
                                    FileReplaceDecision &overwriteFiles,
                                    bool topLevel) {
    if (isCancelled())
        return;

    QFileInfo srcFi(path);
    if (isSameDirectoryPath(srcFi.absolutePath(), destDirectory))
        return;
    if (srcFi.isDir() && isDestinationInsideSource(path, destDirectory)) {
        recordError(
            path,
            QCoreApplication::translate(
                "FileOperationTask",
                "Cannot move a directory into itself or a subdirectory of itself"));
        return;
    }
    // SINGLE FILE MOVE
    // ===========================================================================
    if (!srcFi.isDir()) {
        const FileOpResult result = transferSingleFileWithConflictResolution(
            path, destDirectory, overwriteFiles,
            {
                .transfer = [this, &path, &destDirectory](const QString &destFileName, bool force) {
                    return moveFile(path, destDirectory, destFileName, force);
                },
                .resolveConflict = [this](const FileReplaceRequest &req) {
                    return requestReplaceDecision(req);
                },
                .isCancelled = [this]() { return isCancelled(); },
            });
        if (isCancelled())
            return;
        if (result != FileOpResult::SUCCESS &&
            result != FileOpResult::NOTHING_TO_DO &&
            result != FileOpResult::DESTINATION_FILE_EXISTS) {
            recordError(path, shortToastReason(result),
                        FileOperations::decodeResult(result));
        }
        if (result == FileOpResult::SUCCESS) {
            ++filesProcessed;
            if (topLevel) {
                const QString destinationPath =
                    QDir::cleanPath(QDir(destDirectory).absolutePath());
                if (!affectedDirectories.contains(destinationPath,
                                                   Qt::CaseInsensitive)) {
                    affectedDirectories.append(destinationPath);
                }
            }
            queueMovedFile(path);
            reportProgressThrottled(path, filesProcessed, /*isMove=*/true);
        }
        return;
    }
    // DIR MOVE (RECURSIVE)
    // =======================================================================
    QDir srcDir(srcFi.absoluteFilePath());
    QFileInfo dstFi(destDirectory + "/" + srcFi.fileName());
    QDir dstDir(dstFi.absoluteFilePath());
    if (dstFi.exists() && !dstFi.isDir()) { // overwriting file with a folder
        const DirOverFileResolution resolution = resolveDirOverFileCollision(
            srcFi.absoluteFilePath(), destDirectory, overwriteFiles,
            [this](const FileReplaceRequest &req) { return requestReplaceDecision(req); });
        if (!resolution.proceed)
            return;
        dstFi.setFile(QDir(destDirectory).filePath(resolution.targetDirName));
        dstDir.setPath(dstFi.absoluteFilePath());
        if (resolution.replaceExistingFile) {
            // remove dst file; give up if not writable
            FileOpResult result;
            FileOperations::removeFile(dstFi.absoluteFilePath(), result);
            if (result != FileOpResult::SUCCESS) {
                recordError(dstFi.absoluteFilePath(), shortToastReason(result),
                            FileOperations::decodeResult(result));
                return;
            }
        }
        if (!dstDir.mkpath(".")) {
            recordError(dstDir.absolutePath(),
                        QCoreApplication::translate(
                            "FileOperationTask", "Could not create directory"));
            return;
        }
    } else if (!dstDir.mkpath(".")) {
        recordError(dstDir.absolutePath(),
                    QCoreApplication::translate(
                        "FileOperationTask", "Could not create directory"));
        return;
    }
    if (topLevel) {
        const QString targetPath = QDir::cleanPath(dstDir.absolutePath());
        if (!affectedDirectories.contains(targetPath, Qt::CaseInsensitive))
            affectedDirectories.append(targetPath);
    }
    // move all contents
    QStringList entryList =
        srcDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                         QDir::Hidden | QDir::System);
    for (const auto &entry : std::as_const(entryList)) {
        if (isCancelled())
            return;
        processMove(srcDir.absolutePath() + "/" + entry, dstDir.absolutePath(),
                    overwriteFiles, false);
        if (overwriteFiles.cancels())
            return;
    }
    // Clean up the now-empty source directory. FileOperations::removeDir()
    // only ever returns SUCCESS, SOURCE_DOES_NOT_EXIST, DIRECTORY_NOT_EMPTY,
    // or OTHER_ERROR - never a "nothing to do" style soft-success - so any
    // non-SUCCESS result here is a genuine failure worth surfacing, same as
    // every other FileOpResult check in this file. The original
    // Core::doInteractiveMove() discarded this result silently; that was a
    // pre-existing gap, not something Phase 1 needed to preserve.
    const FileOpResult dirRmRes = removeDir(srcDir.absolutePath());
    if (isCancelled())
        return;
    if (dirRmRes != FileOpResult::SUCCESS) {
        recordError(srcDir.absolutePath(), shortToastReason(dirRmRes),
                    FileOperations::decodeResult(dirRmRes));
    } else {
        ++dirsProcessed;
        queueMovedDir(srcDir.absolutePath());
    }
}
