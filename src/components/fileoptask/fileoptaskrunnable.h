#pragma once

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QRunnable>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

#include "components/fileoptask/fileoptypes.h"
#include "gui/ports/dialogport.h"
#include "utils/fileoperations.h"

struct FileOperationTaskBackend {
    bool marshalToGuiThread = false;
    // Keeps moveFile/removeDir on the worker thread when false, even if
    // marshalToGuiThread is true (so UI conflict prompts still marshal).
    // Defaults to true to preserve existing standalone test contracts.
    bool marshalFileIoToGuiThread = true;
    QPointer<QObject> guiContext;
    std::function<FileReplaceDecision(const FileReplaceRequest &)> resolveFileReplace;
    std::function<FileOpResult(const QString &, const QString &, const QString &, bool)> moveFile;
    std::function<FileOpResult(const QString &)> removeDir;
};

// Lives on the GUI thread; FileOperationTask reports through it from a pool
// thread, so connections made from its signals are auto-queued by Qt based
// on the receiving object's thread affinity. Mirrors LoaderTaskNotifier.
class FileOpTaskNotifier final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // May be called by pool threads; receivers must use queued connections.
    void reportProgress(FileOpProgress progress);
    void reportMovedBatch(MovedEntriesBatch batch);
    void reportFinished(FileOpSummary summary);
    void reportError(QString message);

signals:
    void progressReported(FileOpProgress progress);
    void movedBatchReported(MovedEntriesBatch batch);
    void operationFinished(FileOpSummary summary);
    void errorReported(QString message);
};

// Recursively copies or moves FileOpRequest::paths into destDirectory on a
// QThreadPool worker thread.
//
// GUI-owned state is accessed only through the backend callbacks, marshalled
// to guiContext when present. Standalone tasks can run synchronously with
// filesystem callbacks and no DirectoryModel.
class FileOperationTask final : public QRunnable {
public:
    FileOperationTask(FileOpRequest request,
                      FileOperationTaskBackend backend,
                      FileOpTaskNotifier &notifier,
                      std::shared_ptr<std::atomic<bool>> cancelled);

    void run() override;

private:
    void processCopy(const QString &path, const QString &destDirectory,
                     FileReplaceDecision &overwriteFiles, bool topLevel);
    void processMove(const QString &path, const QString &destDirectory,
                     FileReplaceDecision &overwriteFiles, bool topLevel);
    [[nodiscard]] bool isCancelled() const;
    // Runs the replace callback on its configured context.
    [[nodiscard]] FileReplaceDecision requestReplaceDecision(
        const FileReplaceRequest &replaceRequest);
    // Runs the backend filesystem callbacks on their configured context.
    [[nodiscard]] FileOpResult moveFile(const QString &path,
                                        const QString &destDirectory,
                                        const QString &destFileName,
                                        bool force);
    [[nodiscard]] FileOpResult removeDir(const QString &dirPath);
    void recordError(const QString &path, const QString &shortReason,
                     const QString &reportedDetail = {});
    void reportProgressThrottled(const QString &currentPath, int filesDone, bool isMove);
    void flushPendingProgress();
    void queueMovedFile(const QString &path);
    void queueMovedDir(const QString &path);
    void flushMovedBatch();

    FileOpRequest request;
    FileOperationTaskBackend backend;
    FileOpTaskNotifier &notifier;
    std::shared_ptr<std::atomic<bool>> cancelled;
    int filesProcessed = 0;
    int dirsProcessed = 0;
    int errorCount = 0;
    QStringList affectedDirectories;
    QString firstErrorName;
    QString firstErrorReason;
    QElapsedTimer progressTimer;
    QElapsedTimer batchFlushTimer;
    bool hasPendingProgress = false;
    FileOpProgress lastProgress;
    MovedEntriesBatch pendingMovedBatch;
};
