#include "fileopcontroller.h"

#include <utility>

#include "components/directorymodel.h"
#include "gui/ports/dialogport.h"

namespace {
// Serializes copy/move requests so a second one queues behind the first
// instead of racing it on overlapping source/destination trees - mirrors
// the Upscaler's single-worker pool.
constexpr int kFileOpThreadCount = 1;
} // namespace

FileOpController::FileOpController(QPointer<DirectoryModel> model, IDialogPort &dialogs,
                                   QObject *parent)
    : QObject(parent),
      model(model),
      dialogs(dialogs),
      cancelled(std::make_shared<std::atomic<bool>>(false)) {
    pool = std::make_unique<QThreadPool>();
    pool->setMaxThreadCount(kFileOpThreadCount);
    qRegisterMetaType<FileOpProgress>();
    qRegisterMetaType<FileOpSummary>();
    connect(&notifier, &FileOpTaskNotifier::progressReported, this,
            &FileOpController::progress, Qt::QueuedConnection);
    connect(&notifier, &FileOpTaskNotifier::operationFinished, this,
            &FileOpController::finished, Qt::QueuedConnection);
    connect(&notifier, &FileOpTaskNotifier::errorReported, this,
            &FileOpController::operationFailed, Qt::QueuedConnection);
}

// Runs after the GUI event loop has ended. The task polls the flag while it
// waits for GUI-thread calls, so waitForDone() returns within one poll
// interval instead of waiting for calls nothing will run.
FileOpController::~FileOpController() {
    cancelled->store(true);
    pool->waitForDone();
}

quint64 FileOpController::startCopy(QList<QString> paths, QString destDirectory) {
    FileOpRequest request;
    request.paths = std::move(paths);
    request.destDirectory = std::move(destDirectory);
    request.isMove = false;
    return submit(std::move(request));
}

quint64 FileOpController::startMove(QList<QString> paths, QString destDirectory) {
    FileOpRequest request;
    request.paths = std::move(paths);
    request.destDirectory = std::move(destDirectory);
    request.isMove = true;
    return submit(std::move(request));
}

FileReplaceDecision FileOpController::resolveFileReplace(const FileReplaceRequest &request) {
    return dialogs.resolveFileReplace(request);
}

quint64 FileOpController::submit(FileOpRequest request) {
    if (request.paths.isEmpty())
        return 0;
    const quint64 requestId = nextRequestId++;
    request.requestId = requestId;
    FileOperationTaskBackend backend;
    backend.marshalToGuiThread = true;
    backend.guiContext = this;
    const QPointer<FileOpController> controller(this);
    const QPointer<DirectoryModel> directoryModel = model;
    backend.resolveFileReplace =
        [controller](const FileReplaceRequest &replaceRequest) {
            return controller ? controller->resolveFileReplace(replaceRequest)
                              : FileReplaceDecision{};
        };
    backend.moveFile =
        [directoryModel](const QString &path, const QString &destDirectory,
                         const QString &destFileName, bool force) {
            FileOpResult result = FileOpResult::OTHER_ERROR;
            if (directoryModel)
                directoryModel->moveFileTo(path, destDirectory, destFileName, force, result);
            return result;
        };
    backend.removeDir = [directoryModel](const QString &dirPath) {
        FileOpResult result = FileOpResult::OTHER_ERROR;
        if (directoryModel)
            directoryModel->removeDir(dirPath, false, false, result);
        return result;
    };
    auto *task =
        new FileOperationTask(std::move(request), std::move(backend), notifier, cancelled);
    pool->start(task);
    return requestId;
}
