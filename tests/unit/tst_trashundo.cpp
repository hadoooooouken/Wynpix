#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include <objbase.h>
#include <windows.h>

#include "components/trashundo/trashundocontroller.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;

constexpr int kWaitTimeoutMs = 2000;

TrashBatch makeBatch(const QString &tag, int count, bool fromSourceList = false) {
    TrashBatch batch{
        .sourceDir = u"C:/photos"_s,
        .fromSourceList = fromSourceList,
    };
    for (int i = 0; i < count; ++i) {
        batch.entries.append({
            .originalPath = u"C:/photos/%1_%2.jpg"_s.arg(tag).arg(i),
            .trashPath = u"C:/$Recycle.Bin/S-1-5-21/$R%1_%2.jpg"_s.arg(tag).arg(i),
            .isDir = false,
        });
    }
    return batch;
}
} // namespace

class TrashUndoTests final : public QObject {
    Q_OBJECT

private slots:
    void lifoOrderAndBatchSizes() {
        QStringList restoredTags;
        TrashUndoController controller(
            [&restoredTags](const TrashBatch &batch) -> UndoRestoreReport {
                if (!batch.entries.isEmpty())
                    restoredTags.append(batch.entries.constFirst().originalPath);
                return {
                    .restored = batch.entries,
                    .sourceDir = batch.sourceDir,
                    .fromSourceList = batch.fromSourceList,
                };
            });

        QSignalSpy stateSpy(&controller, &TrashUndoController::stateChanged);
        QSignalSpy finishedSpy(&controller, &TrashUndoController::undoFinished);

        QVERIFY(!controller.canUndo());
        QCOMPARE(controller.depth(), 0);
        QCOMPARE(controller.lastBatchSize(), 0);

        // Empty batch must be ignored.
        controller.pushBatch({});
        QCOMPARE(stateSpy.count(), 0);
        QCOMPARE(controller.depth(), 0);

        controller.pushBatch(makeBatch(u"first"_s, 1));
        controller.pushBatch(makeBatch(u"second"_s, 3));
        controller.pushBatch(makeBatch(u"third"_s, 2));

        QVERIFY(controller.canUndo());
        QCOMPARE(controller.depth(), 3);
        QCOMPARE(controller.lastBatchSize(), 2);

        for (int expectedSize : {2, 3, 1}) {
            controller.undoLast();
            QVERIFY(finishedSpy.wait(kWaitTimeoutMs));
            const auto report =
                finishedSpy.takeFirst().at(0).value<UndoRestoreReport>();
            QCOMPARE(report.restored.size(), expectedSize);
        }

        QCOMPARE(restoredTags,
                 QStringList({u"C:/photos/third_0.jpg"_s,
                              u"C:/photos/second_0.jpg"_s,
                              u"C:/photos/first_0.jpg"_s}));
        QVERIFY(!controller.canUndo());
        QCOMPARE(controller.depth(), 0);
        QCOMPARE(controller.lastBatchSize(), 0);
    }

    void evictsOldestBeyondMaxDepth() {
        QStringList restoredPaths;
        TrashUndoController controller(
            [&restoredPaths](const TrashBatch &batch) -> UndoRestoreReport {
                restoredPaths.append(batch.entries.constFirst().originalPath);
                return {.restored = batch.entries};
            });

        constexpr int kOverflowCount = 5;
        const int totalPushed = TrashUndoController::kMaxUndoDepth + kOverflowCount;
        for (int i = 0; i < totalPushed; ++i)
            controller.pushBatch(makeBatch(QString::number(i), 1));

        QCOMPARE(controller.depth(), TrashUndoController::kMaxUndoDepth);

        QSignalSpy finishedSpy(&controller, &TrashUndoController::undoFinished);
        while (controller.canUndo()) {
            controller.undoLast();
            QVERIFY(finishedSpy.wait(kWaitTimeoutMs));
            finishedSpy.clear();
        }

        QCOMPARE(restoredPaths.size(), TrashUndoController::kMaxUndoDepth);
        QCOMPARE(restoredPaths.constFirst(),
                 u"C:/photos/%1_0.jpg"_s.arg(totalPushed - 1));
        QCOMPARE(restoredPaths.constLast(),
                 u"C:/photos/%1_0.jpg"_s.arg(kOverflowCount));
    }

    void rejectsReentrancyWhileBusy() {
        QSemaphore enteredWorker;
        QSemaphore releaseWorker;
        int invocationCount = 0;

        TrashUndoController controller(
            [&](const TrashBatch &batch) -> UndoRestoreReport {
                ++invocationCount;
                enteredWorker.release();
                releaseWorker.acquire();
                return {.restored = batch.entries};
            });

        controller.pushBatch(makeBatch(u"older"_s, 1));
        controller.pushBatch(makeBatch(u"newer"_s, 1));

        QSignalSpy finishedSpy(&controller, &TrashUndoController::undoFinished);

        controller.undoLast();
        QVERIFY(enteredWorker.tryAcquire(1, kWaitTimeoutMs));
        QVERIFY(controller.isBusy());
        QVERIFY(!controller.canUndo());
        QCOMPARE(controller.depth(), 1);

        // Second call while busy must be ignored and keep the older batch intact.
        controller.undoLast();
        QCOMPARE(controller.depth(), 1);

        releaseWorker.release();
        QVERIFY(finishedSpy.wait(kWaitTimeoutMs));
        QVERIFY(!controller.isBusy());
        QVERIFY(controller.canUndo());
        QCOMPARE(invocationCount, 1);

        // Remaining batch can now be undone cleanly.
        finishedSpy.clear();
        releaseWorker.release();
        controller.undoLast();
        QVERIFY(finishedSpy.wait(kWaitTimeoutMs));
        QCOMPARE(invocationCount, 2);
        QVERIFY(!controller.canUndo());
    }

    void preservesPartialReportAndRunsOnStaThread() {
        QThread *const uiThread = QThread::currentThread();
        QThread *workerThread = nullptr;
        HRESULT workerComStatus = E_FAIL;

        TrashUndoController controller(
            [&](const TrashBatch &batch) -> UndoRestoreReport {
                workerThread = QThread::currentThread();
                workerComStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (workerComStatus == S_OK || workerComStatus == S_FALSE)
                    CoUninitialize();

                UndoRestoreReport report{
                    .sourceDir = batch.sourceDir,
                    .fromSourceList = batch.fromSourceList,
                };
                report.restored.append(batch.entries.at(0));
                report.collisions.append(batch.entries.at(1));
                report.missing.append(batch.entries.at(2));
                report.failed.append(batch.entries.at(3));
                return report;
            });

        controller.pushBatch(makeBatch(u"mixed"_s, 4, true));
        QSignalSpy finishedSpy(&controller, &TrashUndoController::undoFinished);

        controller.undoLast();
        QVERIFY(finishedSpy.wait(kWaitTimeoutMs));

        QVERIFY(workerThread != nullptr);
        QVERIFY(workerThread != uiThread);
        QCOMPARE(workerComStatus, S_FALSE);

        const auto report = finishedSpy.takeFirst().at(0).value<UndoRestoreReport>();
        QCOMPARE(report.restored.size(), 1);
        QCOMPARE(report.collisions.size(), 1);
        QCOMPARE(report.missing.size(), 1);
        QCOMPARE(report.failed.size(), 1);
        QCOMPARE(report.sourceDir, u"C:/photos"_s);
        QVERIFY(report.fromSourceList);
    }
};

int runTrashUndoTests(int argc, char **argv) {
    TrashUndoTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_trashundo.moc"
