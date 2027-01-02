#include "fileopcontroller.h"

#include <QDir>
#include <QSet>
#include <utility>

#include "components/directorymodel.h"
#include "gui/ports/dialogport.h"
#include "utils/fileoperations.h"

namespace {
// Serializes copy/move requests so a second one queues behind the first
// instead of racing it on overlapping source/destination trees - mirrors
// the Upscaler's single-worker pool.
constexpr int kFileOpThreadCount = 1;

QString normalizedDirKey(const QString &dirPath) {
    return QDir::cleanPath(QDir(dirPath).absolutePath()).toLower();
}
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
    qRegisterMetaType<MovedEntriesBatch>();
    connect(&notifier, &FileOpTaskNotifier::progressReported, this,
            &FileOpController::progress, Qt::QueuedConnection);
    connect(&notifier, &FileOpTaskNotifier::movedBatchReported, this,
            [this](MovedEntriesBatch batch) {
                if (this->model)
                    this->model->removeEntriesBatch(batch);
            },
            Qt::QueuedConnection);
    connect(&notifier, &FileOpTaskNotifier::operationFinished, this,
            [this](FileOpSummary summary) {
                if (this->model && summary.isMove && summary.requestId != 0)
                    this->model->endBatchRemoval(summary.requestId);
                emit finished(std::move(summary));
            },
            Qt::QueuedConnection);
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
    if (model && request.isMove)
        model->beginBatchRemoval(requestId, request.paths);

    FileOperationTaskBackend backend;
    backend.marshalToGuiThread = true;
    backend.marshalFileIoToGuiThread = false;
    backend.guiContext = this;
    const QPointer<FileOpController> controller(this);
    backend.resolveFileReplace =
        [controller](const FileReplaceRequest &replaceRequest) {
            return controller ? controller->resolveFileReplace(replaceRequest)
                              : FileReplaceDecision{};
        };
    // Worker-thread filesystem callbacks: let FileOperations::transferFile()
    // validate each destination directory on first use so error state
    // (g_lastErrorMsg) stays consistent and avoid duplicating checks here.
    auto validatedDestDirs = std::make_shared<QSet<QString>>();
    backend.moveFile =
        [validatedDestDirs](const QString &path, const QString &destDirectory,
                            const QString &destFileName, bool force) {
            const QString dirKey = normalizedDirKey(destDirectory);
            const bool destDirValidated = validatedDestDirs->contains(dirKey);
            FileOpResult result = FileOpResult::OTHER_ERROR;
            FileOperations::transferFile({.srcFilePath = path,
                                          .destDirPath = destDirectory,
                                          .destFileName = destFileName,
                                          .force = force,
                                          .isMove = true,
                                          .destDirValidated = destDirValidated},
                                         result);
            if (!destDirValidated &&
                result != FileOpResult::DESTINATION_DOES_NOT_EXIST &&
                result != FileOpResult::DESTINATION_NOT_WRITABLE) {
                validatedDestDirs->insert(dirKey);
            }
            return result;
        };
    backend.removeDir = [](const QString &dirPath) {
        FileOpResult result = FileOpResult::OTHER_ERROR;
        FileOperations::removeDir(dirPath, false, result);
        return result;
    };
    auto *task =
        new FileOperationTask(std::move(request), std::move(backend), notifier, cancelled);
    pool->start(task);
    return requestId;
}
