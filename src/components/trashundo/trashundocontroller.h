#pragma once

#include <QList>
#include <QObject>

#include <functional>
#include <memory>
#include <optional>

#include "components/trashundo/trashundotypes.h"

class RecycleBinStaThread;

// Owns the LIFO undo stack for soft-deleted batches and runs Recycle Bin
// restoration on a dedicated COM STA worker thread.
class TrashUndoController final : public QObject {
    Q_OBJECT

public:
    using RestoreFn = std::function<UndoRestoreReport(const TrashBatch &)>;

    static constexpr int kMaxUndoDepth = 50;

    explicit TrashUndoController(RestoreFn restoreFn, QObject *parent = nullptr);
    ~TrashUndoController() override;

    TrashUndoController(const TrashUndoController &) = delete;
    TrashUndoController &operator=(const TrashUndoController &) = delete;

    [[nodiscard]] bool canUndo() const noexcept;
    [[nodiscard]] bool isBusy() const noexcept;
    [[nodiscard]] int lastBatchSize() const noexcept;
    [[nodiscard]] int depth() const noexcept;

    void pushBatch(TrashBatch batch);
    void undoLast();

signals:
    void stateChanged();
    void undoFinished(const UndoRestoreReport &report);

private:
    void ensureWorkerStarted();
    void onRestoreCompleted(quint64 taskId, const UndoRestoreReport &report);

    RestoreFn mRestoreFn;
    QList<TrashBatch> mStack;
    std::optional<quint64> mActiveTaskId;
    quint64 mNextTaskId = 1;
    std::unique_ptr<QObject> mWorker;
    std::unique_ptr<RecycleBinStaThread> mWorkerThread;
};
