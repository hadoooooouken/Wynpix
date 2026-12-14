#pragma once

#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QRunnable>
#include <QString>
#include <atomic>
#include <memory>

#include "components/fileoptask/fileoptypes.h"
#include "gui/ports/dialogport.h"
#include "utils/fileoperations.h"

class DirectoryModel;
class FileOpController;

// Lives on the GUI thread; FileOperationTask reports through it from a pool
// thread, so connections made from its signals are auto-queued by Qt based
// on the receiving object's thread affinity. Mirrors LoaderTaskNotifier.
class FileOpTaskNotifier final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // May be called by pool threads; receivers must use queued connections.
    void reportProgress(FileOpProgress progress);
    void reportFinished(FileOpSummary summary);
    void reportError(QString message);

signals:
    void progressReported(FileOpProgress progress);
    void operationFinished(FileOpSummary summary);
    void errorReported(QString message);
};

// Recursively copies or moves FileOpRequest::paths into destDirectory on a
// QThreadPool worker thread.
//
// GUI-owned state is never touched directly from run(): the file-replace
// prompt (FileOpController::resolveFileReplace()) and the DirectoryModel calls
// that also perform DirectoryManager bookkeeping (moveFileTo(), removeDir())
// are marshalled back onto the GUI thread as queued calls, and this worker
// waits for their results while polling the cancellation flag. It never uses
// Qt::BlockingQueuedConnection: after the GUI event loop has ended,
// ~FileOpController() waits for this task, and a blocking call the GUI thread
// never runs would hang the exit. On
// cancellation the worker stops waiting, and a call still queued skips its
// work. Plain filesystem calls (FileOperations::copyFileTo(),
// FileOperations::removeFile()) don't touch DirectoryManager and run directly
// on this thread, same as before.
class FileOperationTask final : public QRunnable {
public:
    FileOperationTask(FileOpRequest request,
                      QPointer<DirectoryModel> model,
                      QPointer<FileOpController> controller,
                      FileOpTaskNotifier &notifier,
                      std::shared_ptr<std::atomic<bool>> cancelled);

    void run() override;

private:
    void processCopy(const QString &path, const QString &destDirectory,
                     FileReplaceDecision &overwriteFiles);
    void processMove(const QString &path, const QString &destDirectory,
                     FileReplaceDecision &overwriteFiles);
    [[nodiscard]] bool isCancelled() const;
    // Waits until the person answers the replace prompt on the GUI thread;
    // returns a cancel decision when the controller is being destroyed.
    [[nodiscard]] FileReplaceDecision requestReplaceDecision(
        const FileReplaceRequest &replaceRequest);
    // Run DirectoryModel::moveFileTo() / removeDir() on the GUI thread and wait
    // for the result; OTHER_ERROR when cancelled or the model is gone, so
    // callers check isCancelled() before reporting it.
    [[nodiscard]] FileOpResult moveFileOnGuiThread(const QString &path,
                                                   const QString &destDirectory,
                                                   const QString &destFileName,
                                                   bool force);
    [[nodiscard]] FileOpResult removeDirOnGuiThread(const QString &dirPath);

    FileOpRequest request;
    QPointer<DirectoryModel> model;
    QPointer<FileOpController> controller;
    FileOpTaskNotifier &notifier;
    std::shared_ptr<std::atomic<bool>> cancelled;
    int filesProcessed = 0;
    int dirsProcessed = 0;
    int errorCount = 0;
};
