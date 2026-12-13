#include "components/trashundo/trashundocontroller.h"

#include <QDebug>
#include <QMetaObject>

#include <utility>

#include "utils/winrecyclebin.h"

TrashUndoController::TrashUndoController(RestoreFn restoreFn, QObject *parent)
    : QObject(parent), mRestoreFn(std::move(restoreFn)) {
    qRegisterMetaType<TrashedEntry>("TrashedEntry");
    qRegisterMetaType<TrashBatch>("TrashBatch");
    qRegisterMetaType<UndoRestoreReport>("UndoRestoreReport");
}

TrashUndoController::~TrashUndoController() {
    mActiveTaskId.reset();
    if (mWorkerThread) {
        mWorkerThread->quit();
        mWorkerThread->wait();
    }
    mWorker.reset();
    mWorkerThread.reset();
}

bool TrashUndoController::canUndo() const noexcept {
    return !mStack.isEmpty() && !mActiveTaskId.has_value();
}

bool TrashUndoController::isBusy() const noexcept {
    return mActiveTaskId.has_value();
}

int TrashUndoController::lastBatchSize() const noexcept {
    return mStack.isEmpty() ? 0 : static_cast<int>(mStack.constLast().entries.size());
}

int TrashUndoController::depth() const noexcept {
    return static_cast<int>(mStack.size());
}

void TrashUndoController::pushBatch(TrashBatch batch) {
    if (batch.entries.isEmpty())
        return;

    while (mStack.size() >= kMaxUndoDepth)
        mStack.removeFirst();

    mStack.append(std::move(batch));
    emit stateChanged();
}

void TrashUndoController::undoLast() {
    if (!canUndo())
        return;

    const TrashBatch batch = mStack.takeLast();
    const quint64 taskId = mNextTaskId++;
    mActiveTaskId = taskId;
    emit stateChanged();

    ensureWorkerStarted();

    const bool queued = QMetaObject::invokeMethod(
        mWorker.get(),
        [this, restoreFn = mRestoreFn, taskId, batch]() {
            const UndoRestoreReport report = restoreFn
                ? restoreFn(batch)
                : UndoRestoreReport{
                      .failed = batch.entries,
                      .sourceDir = batch.sourceDir,
                      .fromSourceList = batch.fromSourceList,
                  };
            const bool delivered = QMetaObject::invokeMethod(
                this,
                [this, taskId, report]() { onRestoreCompleted(taskId, report); },
                Qt::QueuedConnection);
            if (!delivered)
                qWarning() << "TrashUndoController: failed to post restore completion";
        },
        Qt::QueuedConnection);

    if (!queued) {
        qWarning() << "TrashUndoController: failed to queue restore task on STA worker";
        mActiveTaskId.reset();
        emit stateChanged();
        emit undoFinished({
            .failed = batch.entries,
            .sourceDir = batch.sourceDir,
            .fromSourceList = batch.fromSourceList,
        });
    }
}

void TrashUndoController::ensureWorkerStarted() {
    if (mWorkerThread)
        return;

    mWorkerThread = std::make_unique<RecycleBinStaThread>();
    mWorker = std::make_unique<QObject>();
    mWorker->moveToThread(mWorkerThread.get());
    mWorkerThread->start();
}

void TrashUndoController::onRestoreCompleted(quint64 taskId,
                                             const UndoRestoreReport &report) {
    if (!mActiveTaskId.has_value() || *mActiveTaskId != taskId)
        return;

    mActiveTaskId.reset();
    emit stateChanged();
    emit undoFinished(report);
}
