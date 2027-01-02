#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QUrl>

#include <atomic>
#include <memory>
#include <optional>
#include <thread>
#include <utility>

#include "components/clipboard/clipboardcontroller.h"
#include "components/directorymanager/directorymanager.h"
#include "components/foldercoverresolver.h"
#include "components/fileoptask/fileopresolution.h"
#include "components/fileoptask/fileoptaskrunnable.h"
#include "testsuites.h"
#include "utils/clipboardpayload.h"
#include "utils/fileoperations.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {
using namespace Qt::StringLiterals;

bool writeBytes(const QString &filePath, const QByteArray &data) {
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

QByteArray readBytes(const QString &filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool makeNestedTree(const QString &root, const QByteArray &rootFile,
                    const QByteArray &nestedFile) {
    const QString nested = QDir(root).filePath(u"nested/deeper"_s);
    return QDir().mkpath(nested) &&
           writeBytes(QDir(root).filePath(u"root.bin"_s), rootFile) &&
           writeBytes(QDir(nested).filePath(u"nested.bin"_s), nestedFile);
}

FileOperationTaskBackend filesystemTaskBackend() {
    return {
        .resolveFileReplace = [](const FileReplaceRequest &) {
            return FileReplaceDecision{.action = FileReplaceAction::Skip};
        },
        .moveFile = [](const QString &source, const QString &destination,
                       const QString &name, bool force) {
            FileOpResult result = FileOpResult::OTHER_ERROR;
            FileOperations::moveFileTo(source, destination, name, force, result);
            return result;
        },
        .removeDir = [](const QString &path) {
            FileOpResult result = FileOpResult::OTHER_ERROR;
            FileOperations::removeDir(path, false, result);
            return result;
        },
    };
}

FileOpSummary runFileOperation(const QString &source, const QString &destination,
                               bool isMove) {
    FileOpTaskNotifier notifier;
    FileOpSummary summary;
    QObject::connect(&notifier, &FileOpTaskNotifier::operationFinished,
                     [&summary](FileOpSummary result) { summary = std::move(result); });

    FileOperationTask task(
        {.requestId = 1,
         .paths = {source},
         .destDirectory = destination,
         .isMove = isMove},
        filesystemTaskBackend(), notifier,
        std::make_shared<std::atomic<bool>>(false));
    task.run();
    return summary;
}

class TestClipboardPort final : public IClipboardPort {
public:
    [[nodiscard]] const QMimeData *mimeData() const override {
        return mData.get();
    }

    void setMimeData(QMimeData *data) override { mData.reset(data); }
    [[nodiscard]] QImage image() const override { return {}; }
    void clear() override { mData.reset(); }

private:
    std::unique_ptr<QMimeData> mData;
};
} // namespace

class FileOperationsTests final : public QObject {
    Q_OBJECT

private slots:
    void copyAndMoveWithCustomTargetName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString srcCopy = QDir(srcDir).filePath(u"1.jpg"_s);
        const QString srcMove = QDir(srcDir).filePath(u"2.jpg"_s);
        QVERIFY(writeBytes(srcCopy, "copy-data"));
        QVERIFY(writeBytes(srcMove, "move-data"));

        FileOpResult result = FileOpResult::OTHER_ERROR;
        FileOperations::copyFileTo(srcCopy, dstDir, u"renamed_copy.jpg"_s, false, result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(QFile::exists(srcCopy));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"renamed_copy.jpg"_s)), QByteArray("copy-data"));

        FileOperations::moveFileTo(srcMove, dstDir, u"renamed_move.jpg"_s, false, result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(!QFile::exists(srcMove));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"renamed_move.jpg"_s)), QByteArray("move-data"));
    }

    void sameFilePathCaseInsensitiveReturnsNothingToDoEvenWhenForced() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(u"MixedCaseDir"_s);
        QVERIFY(QDir().mkpath(folder));
        const QString filePath = QDir(folder).filePath(u"1.jpg"_s);
        QVERIFY(writeBytes(filePath, "precious"));

        const QString upperDir = folder.toUpper() + u"/"_s;
        FileOpResult result = FileOpResult::OTHER_ERROR;
        FileOperations::moveFileTo(filePath, upperDir, u"1.JPG"_s, true, result);
        QCOMPARE(result, FileOpResult::NOTHING_TO_DO);
        QCOMPARE(readBytes(filePath), QByteArray("precious"));

        FileOperations::copyFileTo(filePath, upperDir, {}, true, result);
        QCOMPARE(result, FileOpResult::NOTHING_TO_DO);
        QCOMPARE(readBytes(filePath), QByteArray("precious"));
    }

    void overwriteReplacesAndRejectsInvalidTargetName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString srcPath = QDir(srcDir).filePath(u"1.jpg"_s);
        const QString dstPath = QDir(dstDir).filePath(u"1.jpg"_s);
        QVERIFY(writeBytes(srcPath, "new-bytes"));
        QVERIFY(writeBytes(dstPath, "old-bytes"));

        FileOpResult result = FileOpResult::SUCCESS;
        FileOperations::copyFileTo(srcPath, dstDir, {}, false, result);
        QCOMPARE(result, FileOpResult::DESTINATION_FILE_EXISTS);
        QCOMPARE(readBytes(dstPath), QByteArray("old-bytes"));

        FileOperations::copyFileTo(srcPath, dstDir, {}, true, result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QCOMPARE(readBytes(dstPath), QByteArray("new-bytes"));

        FileOperations::copyFileTo(srcPath, dstDir, u"CON.jpg"_s, false, result);
        QCOMPARE(result, FileOpResult::OTHER_ERROR);
        FileOperations::copyFileTo(srcPath, dstDir, u"trailing "_s, false, result);
        QCOMPARE(result, FileOpResult::OTHER_ERROR);
    }

    void batchConflictKeepBothApplyToAllRenamesMultipleCollisions() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcA = root.filePath(u"a"_s);
        const QString srcB = root.filePath(u"b"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcA));
        QVERIFY(QDir().mkpath(srcB));
        QVERIFY(QDir().mkpath(dstDir));

        const QString fileA = QDir(srcA).filePath(u"1.jpg"_s);
        const QString fileB = QDir(srcB).filePath(u"1.jpg"_s);
        const QString fileUnique = QDir(srcA).filePath(u"unique.jpg"_s);
        const QString existing = QDir(dstDir).filePath(u"1.jpg"_s);
        QVERIFY(writeBytes(existing, "existing"));
        QVERIFY(writeBytes(fileA, "from-a"));
        QVERIFY(writeBytes(fileB, "from-b"));
        QVERIFY(writeBytes(fileUnique, "unique"));

        FileReplaceDecision remembered;
        int promptCount = 0;
        const auto runItem = [&](const QString &srcPath) {
            return transferSingleFileWithConflictResolution(
                srcPath, dstDir, remembered,
                {
                    .transfer = [&](const QString &destFileName, bool force) {
                        FileOpResult opResult;
                        FileOperations::moveFileTo(srcPath, dstDir, destFileName, force, opResult);
                        return opResult;
                    },
                    .resolveConflict = [&](const FileReplaceRequest &) {
                        ++promptCount;
                        return FileReplaceDecision{
                            .action = FileReplaceAction::KeepBoth,
                            .applyToAll = true,
                        };
                    },
                    .isCancelled = []() { return false; },
                });
        };

        QCOMPARE(runItem(fileA), FileOpResult::SUCCESS);
        QCOMPARE(runItem(fileUnique), FileOpResult::SUCCESS);
        QCOMPARE(runItem(fileB), FileOpResult::SUCCESS);

        QCOMPARE(promptCount, 1);
        QCOMPARE(readBytes(existing), QByteArray("existing"));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"1 (2).jpg"_s)), QByteArray("from-a"));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"1 (3).jpg"_s)), QByteArray("from-b"));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"unique.jpg"_s)), QByteArray("unique"));
    }

    void batchConflictManualRenameDoesNotPersistApplyToAll() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcA = root.filePath(u"a"_s);
        const QString srcB = root.filePath(u"b"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcA));
        QVERIFY(QDir().mkpath(srcB));
        QVERIFY(QDir().mkpath(dstDir));

        const QString fileA = QDir(srcA).filePath(u"1.jpg"_s);
        const QString fileB = QDir(srcB).filePath(u"1.jpg"_s);
        QVERIFY(writeBytes(QDir(dstDir).filePath(u"1.jpg"_s), "existing"));
        QVERIFY(writeBytes(fileA, "from-a"));
        QVERIFY(writeBytes(fileB, "from-b"));

        FileReplaceDecision remembered;
        int promptCount = 0;
        const auto resolveFn = [&](const FileReplaceRequest &) {
            ++promptCount;
            if (promptCount == 1) {
                return FileReplaceDecision{
                    .action = FileReplaceAction::Rename,
                    .applyToAll = true,
                    .customFileName = u"manual.jpg"_s,
                };
            }
            return FileReplaceDecision{.action = FileReplaceAction::Skip};
        };

        QCOMPARE(transferSingleFileWithConflictResolution(
                     fileA, dstDir, remembered,
                     {
                         .transfer = [&](const QString &name, bool force) {
                             FileOpResult r;
                             FileOperations::copyFileTo(fileA, dstDir, name, force, r);
                             return r;
                         },
                         .resolveConflict = resolveFn,
                         .isCancelled = []() { return false; },
                     }),
                 FileOpResult::SUCCESS);

        QCOMPARE(transferSingleFileWithConflictResolution(
                     fileB, dstDir, remembered,
                     {
                         .transfer = [&](const QString &name, bool force) {
                             FileOpResult r;
                             FileOperations::copyFileTo(fileB, dstDir, name, force, r);
                             return r;
                         },
                         .resolveConflict = resolveFn,
                         .isCancelled = []() { return false; },
                     }),
                 FileOpResult::DESTINATION_FILE_EXISTS);

        QCOMPARE(promptCount, 2);
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"manual.jpg"_s)), QByteArray("from-a"));
    }

    void batchConflictAutoRenameExhaustionFallsBackToPromptAndRespectsCancel() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(dstDir));
        QVERIFY(writeBytes(QDir(dstDir).filePath(u"1.jpg"_s), "existing"));

        FileReplaceDecision remembered{
            .action = FileReplaceAction::KeepBoth,
            .applyToAll = true,
        };
        int transferCalls = 0;
        int promptCalls = 0;

        const FileOpResult res = transferSingleFileWithConflictResolution(
            u"C:/src/1.jpg"_s, dstDir, remembered,
            {
                .transfer = [&](const QString &destFileName, bool) {
                    ++transferCalls;
                    // Simulate an external writer racing on each generated name.
                    if (!destFileName.isEmpty())
                        (void)writeBytes(QDir(dstDir).filePath(destFileName), "raced");
                    return FileOpResult::DESTINATION_FILE_EXISTS;
                },
                .resolveConflict = [&](const FileReplaceRequest &) {
                    ++promptCalls;
                    return FileReplaceDecision{.action = FileReplaceAction::Cancel};
                },
                .isCancelled = []() { return false; },
            });

        QCOMPARE(res, FileOpResult::DESTINATION_FILE_EXISTS);
        // 1 initial attempt + 2 bounded KeepBoth retries, then fallback to prompt.
        QCOMPARE(transferCalls, 3);
        QCOMPARE(promptCalls, 1);
        QVERIFY(remembered.cancels());

        int cancelledTransferCalls = 0;
        QCOMPARE(transferSingleFileWithConflictResolution(
                     u"C:/src/1.jpg"_s, dstDir, remembered,
                     {
                         .transfer = [&](const QString &, bool) {
                             ++cancelledTransferCalls;
                             return FileOpResult::SUCCESS;
                         },
                         .resolveConflict = [](const FileReplaceRequest &) {
                             return FileReplaceDecision{};
                         },
                         .isCancelled = []() { return true; },
                     }),
                 FileOpResult::NOTHING_TO_DO);
        QCOMPARE(cancelledTransferCalls, 0);
    }

    void sameDirectoryCopyCreatesUniqueCopyWithoutSelfOverwrite() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dir = root.filePath(u"pics"_s);
        QVERIFY(QDir().mkpath(dir));
        const QString srcFile = QDir(dir).filePath(u"photo.jpg"_s);
        QVERIFY(writeBytes(srcFile, "original-photo"));

        const QString targetName =
            resolveSameDirectoryCopyName(srcFile, dir, TargetEntryKind::File);
        QCOMPARE(targetName, u"photo (2).jpg"_s);

        // Even with remembered Replace/applyToAll, initialTargetFileName keeps
        // the source untouched and creates the numbered copy without prompting.
        FileReplaceDecision remembered{
            .action = FileReplaceAction::Replace,
            .applyToAll = true,
        };
        int promptCount = 0;
        const FileOpResult res = transferSingleFileWithConflictResolution(
            srcFile, dir, remembered,
            {
                .transfer = [&](const QString &destFileName, bool force) {
                    FileOpResult r;
                    FileOperations::copyFileTo(srcFile, dir, destFileName, force, r);
                    return r;
                },
                .resolveConflict = [&](const FileReplaceRequest &) {
                    ++promptCount;
                    return FileReplaceDecision{.action = FileReplaceAction::Cancel};
                },
                .isCancelled = []() { return false; },
                .initialTargetFileName = targetName,
            });

        QCOMPARE(res, FileOpResult::SUCCESS);
        QCOMPARE(promptCount, 0);
        QCOMPARE(readBytes(srcFile), QByteArray("original-photo"));
        QCOMPARE(readBytes(QDir(dir).filePath(u"photo (2).jpg"_s)),
                 QByteArray("original-photo"));

        const QString subDir = QDir(dir).filePath(u"album"_s);
        QVERIFY(QDir().mkpath(subDir));
        QCOMPARE(resolveSameDirectoryCopyName(subDir, dir, TargetEntryKind::Directory),
                 u"album (2)"_s);
        QVERIFY(resolveSameDirectoryCopyName(srcFile, root.path(), TargetEntryKind::File).isEmpty());
    }

    void fileOperationTaskRecursivelyCopiesAndMovesRealDirectories() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString copySource = root.filePath(u"copy_source"_s);
        const QString moveSource = root.filePath(u"move_source"_s);
        const QString copyDestination = root.filePath(u"copy_destination"_s);
        const QString moveDestination = root.filePath(u"move_destination"_s);
        QVERIFY(makeNestedTree(copySource, "copy-root", "copy-nested"));
        QVERIFY(makeNestedTree(moveSource, "move-root", "move-nested"));
        QVERIFY(QDir().mkpath(copyDestination));
        QVERIFY(QDir().mkpath(moveDestination));

        const FileOpSummary copySummary =
            runFileOperation(copySource, copyDestination, false);
        QCOMPARE(copySummary.errorCount, 0);
        QCOMPARE(copySummary.itemsProcessed(), 5);
        QCOMPARE(copySummary.affectedDirectories,
                 QStringList{QDir(copyDestination).filePath(u"copy_source"_s)});
        QCOMPARE(readBytes(QDir(copyDestination).filePath(u"copy_source/root.bin"_s)),
                 QByteArray("copy-root"));
        QCOMPARE(readBytes(QDir(copyDestination)
                               .filePath(u"copy_source/nested/deeper/nested.bin"_s)),
                 QByteArray("copy-nested"));
        QVERIFY(QFileInfo(copySource).isDir());

        const FileOpSummary moveSummary =
            runFileOperation(moveSource, moveDestination, true);
        QCOMPARE(moveSummary.errorCount, 0);
        QCOMPARE(moveSummary.itemsProcessed(), 5);
        QCOMPARE(moveSummary.affectedDirectories,
                 QStringList{QDir(moveDestination).filePath(u"move_source"_s)});
        QCOMPARE(readBytes(QDir(moveDestination).filePath(u"move_source/root.bin"_s)),
                 QByteArray("move-root"));
        QCOMPARE(readBytes(QDir(moveDestination)
                               .filePath(u"move_source/nested/deeper/nested.bin"_s)),
                 QByteArray("move-nested"));
        QVERIFY(!QFileInfo::exists(moveSource));
    }

    void completedFolderCopyInvalidatesAndRequeriesItsCover() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(u"album"_s);
        const QString destination = root.filePath(u"destination"_s);
        const QString target = QDir(destination).filePath(u"album"_s);
        QVERIFY(QDir().mkpath(source));
        QVERIFY(QDir().mkpath(target));
        QVERIFY(writeBytes(QDir(source).filePath(u"a-cover.webp"_s), "new"));
        QVERIFY(writeBytes(QDir(target).filePath(u"z-cover.webp"_s), "existing"));

        FolderCoverResolver resolver;
        QList<FolderCoverResult> results;
        connect(&resolver, &FolderCoverResolver::resultReady, &resolver,
                [&results](FolderCoverResult result) {
                    results.append(std::move(result));
                });
        const FolderCoverRequest request{
            target, SORT_NAME, QSize(64, 64), 1
        };
        resolver.resolve(request);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 5000);
        QCOMPARE(results.takeFirst().coverPath,
                 QDir(target).filePath(u"z-cover.webp"_s));

        const FileOpSummary summary = runFileOperation(source, destination, false);
        QCOMPARE(summary.errorCount, 0);
        QCOMPARE(summary.affectedDirectories, QStringList{target});

        resolver.invalidate(summary.affectedDirectories.constFirst());
        resolver.resolve(request);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 5000);
        const FolderCoverResult refreshed = results.takeFirst();
        QCOMPARE(refreshed.status, FolderCoverStatus::CoverFound);
        QCOMPARE(refreshed.coverPath,
                 QDir(target).filePath(u"a-cover.webp"_s));
    }

    void sameDirectoryFolderCopyReportsTheRenamedTarget() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(u"album"_s);
        QVERIFY(QDir().mkpath(source));
        QVERIFY(writeBytes(QDir(source).filePath(u"cover.webp"_s), "image"));

        const FileOpSummary summary = runFileOperation(source, root.path(), false);
        QCOMPARE(summary.errorCount, 0);
        QCOMPARE(summary.affectedDirectories.size(), 1);
        const QString copiedFolder = summary.affectedDirectories.constFirst();
        QVERIFY(copiedFolder != source);
        QVERIFY(QFileInfo::exists(
            QDir(copiedFolder).filePath(u"cover.webp"_s)));
    }

    void fileCopyReportsDestinationForFolderCoverRefresh() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sourceDir = root.filePath(u"source"_s);
        const QString destination = root.filePath(u"album"_s);
        const QString sourceFile = QDir(sourceDir).filePath(u"cover.webp"_s);
        QVERIFY(QDir().mkpath(sourceDir));
        QVERIFY(QDir().mkpath(destination));
        QVERIFY(writeBytes(sourceFile, "cover"));

        const FileOpSummary summary =
            runFileOperation(sourceFile, destination, false);
        QCOMPARE(summary.errorCount, 0);
        QCOMPARE(summary.filesProcessed, 1);
        QCOMPARE(summary.affectedDirectories, QStringList{destination});
        QCOMPARE(readBytes(QDir(destination).filePath(u"cover.webp"_s)),
                 QByteArray("cover"));
    }

    void fileOperationTaskRejectsDirectorySelfAndDescendantTargets() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(u"source"_s);
        const QString descendant = QDir(source).filePath(u"inside"_s);
        QVERIFY(makeNestedTree(source, "keep-root", "keep-nested"));
        QVERIFY(QDir().mkpath(descendant));

        QCOMPARE(runFileOperation(source, source, false).errorCount, 1);
        QCOMPARE(runFileOperation(source, descendant, false).errorCount, 1);
        const FileOpSummary sameDirMoveSummary = runFileOperation(source, source, true);
        QCOMPARE(sameDirMoveSummary.errorCount, 1);
        QCOMPARE(sameDirMoveSummary.itemsProcessed(), 0);

        QCOMPARE(runFileOperation(source, descendant, true).errorCount, 1);

        QCOMPARE(readBytes(QDir(source).filePath(u"root.bin"_s)), QByteArray("keep-root"));
        QCOMPARE(readBytes(QDir(source).filePath(u"nested/deeper/nested.bin"_s)),
                 QByteArray("keep-nested"));
        QVERIFY(!QFileInfo::exists(QDir(descendant).filePath(u"source"_s)));
    }

    void fileOperationTaskDoesNotRunGuiCallbackAfterContextDestruction() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sourceDir = root.filePath(u"source"_s);
        const QString destination = root.filePath(u"destination"_s);
        QVERIFY(QDir().mkpath(sourceDir));
        QVERIFY(QDir().mkpath(destination));
        const QString source = QDir(sourceDir).filePath(u"file.bin"_s);
        QVERIFY(writeBytes(source, "keep-file"));

        auto context = std::make_unique<QObject>();
        FileOperationTaskBackend backend = filesystemTaskBackend();
        backend.marshalToGuiThread = true;
        backend.guiContext = context.get();
        int moveCallbackCount = 0;
        backend.moveFile = [&moveCallbackCount](const QString &, const QString &,
                                                const QString &, bool) {
            ++moveCallbackCount;
            return FileOpResult::SUCCESS;
        };
        context.reset();

        FileOpTaskNotifier notifier;
        FileOpSummary summary;
        QObject::connect(&notifier, &FileOpTaskNotifier::operationFinished,
                         [&summary](FileOpSummary result) { summary = std::move(result); });
        FileOperationTask task(
            {.requestId = 1, .paths = {source}, .destDirectory = destination, .isMove = true},
            std::move(backend), notifier,
            std::make_shared<std::atomic<bool>>(false));
        task.run();

        QCOMPARE(moveCallbackCount, 0);
        QCOMPARE(summary.errorCount, 1);
        QVERIFY(QFileInfo::exists(source));
    }

    void cutAndPasteDirectoryIntoItsParentIsANoOpOnDisk() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString destination = root.filePath(u"destination"_s);
        const QString source = QDir(destination).filePath(u"folder"_s);
        QVERIFY(makeNestedTree(source, "keep-root", "keep-nested"));
        QVERIFY(QDir().mkpath(destination));

        auto clipboardPort = std::make_unique<TestClipboardPort>();
        TestClipboardPort *clipboard = clipboardPort.get();
        int startMoveCalls = 0;
        ClipboardController clipboardController(
            ClipboardTransferBackend{
                .startMove = [&startMoveCalls](QList<QString>, QString) {
                    ++startMoveCalls;
                    return quint64(0);
                },
            },
            std::move(clipboardPort));

        clipboardController.cutPathsToClipboard({source});

        QVERIFY(!clipboardController.pasteIntoDirectory(destination, 90));
        QCOMPARE(startMoveCalls, 0);
        QCOMPARE(inspectClipboardMimeData(clipboard->mimeData()).dropEffect,
                 ClipboardDropEffect::Move);
        QVERIFY(QFileInfo(source).isDir());
        QCOMPARE(readBytes(QDir(source).filePath(u"root.bin"_s)), QByteArray("keep-root"));
        QCOMPARE(readBytes(QDir(source).filePath(u"nested/deeper/nested.bin"_s)),
                 QByteArray("keep-nested"));
        QVERIFY(clipboard->mimeData() && clipboard->mimeData()->hasUrls());
    }

    void atomicSameVolumeMovePreservesFileIdentityAndHandlesCyrillic() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"\u0438\u0441\u0442\u043e\u0447\u043d\u0438\u043a"_s);
        const QString dstDir = root.filePath(u"\u043d\u0430\u0437\u043d\u0430\u0447\u0435\u043d\u0438\u0435"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString srcPath = QDir(srcDir).filePath(u"\u043a\u0430\u0440\u0442\u0438\u043d\u043a\u0430_01.jpg"_s);
        const QString dstPath = QDir(dstDir).filePath(u"\u043a\u0430\u0440\u0442\u0438\u043d\u043a\u0430_01.jpg"_s);
        QVERIFY(writeBytes(srcPath, "atomic-move-payload"));

        auto fileIndexFor = [](const QString &path) -> std::optional<quint64> {
            HANDLE handle = CreateFileW(
                QDir::toNativeSeparators(path).toStdWString().c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return std::nullopt;
            BY_HANDLE_FILE_INFORMATION info{};
            const bool ok = GetFileInformationByHandle(handle, &info) != FALSE;
            CloseHandle(handle);
            if (!ok)
                return std::nullopt;
            return (static_cast<quint64>(info.nFileIndexHigh) << 32) |
                   static_cast<quint64>(info.nFileIndexLow);
        };

        const auto srcIndex = fileIndexFor(srcPath);
        QVERIFY(srcIndex.has_value());

        FileOpResult result = FileOpResult::OTHER_ERROR;
        FileOperations::moveFileTo(srcPath, dstDir, {}, false, result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(!QFile::exists(srcPath));
        QCOMPARE(readBytes(dstPath), QByteArray("atomic-move-payload"));

        const auto dstIndex = fileIndexFor(dstPath);
        QVERIFY(dstIndex.has_value());
        QCOMPARE(*dstIndex, *srcIndex);
    }

    void atomicMoveOverwriteReplacesReadOnlyDestinationOnlyWhenForced() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString srcPath = QDir(srcDir).filePath(u"photo.jpg"_s);
        const QString dstPath = QDir(dstDir).filePath(u"photo.jpg"_s);
        QVERIFY(writeBytes(srcPath, "replacement-data"));
        QVERIFY(writeBytes(dstPath, "existing-readonly-data"));

        const std::wstring nativeDst =
            QDir::toNativeSeparators(dstPath).toStdWString();
        const DWORD attrs = GetFileAttributesW(nativeDst.c_str());
        QVERIFY(attrs != INVALID_FILE_ATTRIBUTES);
        QVERIFY(SetFileAttributesW(nativeDst.c_str(), attrs | FILE_ATTRIBUTE_READONLY));

        FileOpResult result = FileOpResult::SUCCESS;
        FileOperations::moveFileTo(srcPath, dstDir, {}, false, result);
        QCOMPARE(result, FileOpResult::DESTINATION_FILE_EXISTS);
        QVERIFY(QFile::exists(srcPath));
        QCOMPARE(readBytes(dstPath), QByteArray("existing-readonly-data"));

        FileOperations::moveFileTo(srcPath, dstDir, {}, true, result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(!QFile::exists(srcPath));
        QCOMPARE(readBytes(dstPath), QByteArray("replacement-data"));
    }

    void partialBatchMoveFailureReportsCountsAndFileName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString goodFile = QDir(srcDir).filePath(u"good.jpg"_s);
        const QString failingFile = QDir(srcDir).filePath(u"broken_file.jpg"_s);
        QVERIFY(writeBytes(goodFile, "ok"));
        QVERIFY(writeBytes(failingFile, "stays"));

        FileOpTaskNotifier notifier;
        FileOpSummary summary;
        QStringList errors;
        QObject::connect(&notifier, &FileOpTaskNotifier::operationFinished,
                         [&summary](FileOpSummary result) { summary = std::move(result); });
        QObject::connect(&notifier, &FileOpTaskNotifier::errorReported,
                         [&errors](const QString &msg) { errors.append(msg); });

        FileOperationTaskBackend backend = filesystemTaskBackend();
        backend.moveFile = [&failingFile](const QString &source, const QString &destination,
                                          const QString &name, bool force) {
            if (isSameFilePath(source, failingFile))
                return FileOpResult::SOURCE_NOT_WRITABLE;
            FileOpResult result = FileOpResult::OTHER_ERROR;
            FileOperations::moveFileTo(source, destination, name, force, result);
            return result;
        };

        FileOperationTask task(
            {.requestId = 1,
             .paths = {goodFile, failingFile},
             .destDirectory = dstDir,
             .isMove = true},
            std::move(backend), notifier,
            std::make_shared<std::atomic<bool>>(false));
        task.run();

        QVERIFY(summary.isMove);
        QCOMPARE(summary.filesProcessed, 1);
        QCOMPARE(summary.errorCount, 1);
        QCOMPARE(summary.firstErrorName, u"broken_file.jpg"_s);
        QVERIFY(!summary.firstErrorReason.isEmpty());
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.constFirst().contains(u"broken_file.jpg"_s));
        QVERIFY(!QFile::exists(goodFile));
        QVERIFY(QFile::exists(QDir(dstDir).filePath(u"good.jpg"_s)));
        QVERIFY(QFile::exists(failingFile));
    }

    void transientWin32SharingLockRetriesAndSucceeds() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString srcPath = QDir(srcDir).filePath(u"locked_briefly.jpg"_s);
        const QString dstPath = QDir(dstDir).filePath(u"locked_briefly.jpg"_s);
        QVERIFY(writeBytes(srcPath, "released-after-delay"));

        const std::wstring nativeSrc =
            QDir::toNativeSeparators(srcPath).toStdWString();
        HANDLE lockHandle = CreateFileW(
            nativeSrc.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        QVERIFY(lockHandle != INVALID_HANDLE_VALUE);

        constexpr DWORD kReleaseDelayMs = 35;
        std::thread releaser([lockHandle]() {
            Sleep(kReleaseDelayMs);
            CloseHandle(lockHandle);
        });
        const auto joinReleaser = qScopeGuard([&releaser]() {
            if (releaser.joinable())
                releaser.join();
        });

        FileOpResult result = FileOpResult::OTHER_ERROR;
        FileOperations::moveFileTo(srcPath, dstDir, {}, false, result);
        releaser.join();

        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(!QFile::exists(srcPath));
        QCOMPARE(readBytes(dstPath), QByteArray("released-after-delay"));
    }

    void persistentWin32SharingLockInBatchReportsErrorCode32AndFileName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString freeFile = QDir(srcDir).filePath(u"free.jpg"_s);
        const QString lockedFile = QDir(srcDir).filePath(u"locked.jpg"_s);
        QVERIFY(writeBytes(freeFile, "free-data"));
        QVERIFY(writeBytes(lockedFile, "locked-data"));

        const std::wstring nativeLocked =
            QDir::toNativeSeparators(lockedFile).toStdWString();
        HANDLE lockHandle = CreateFileW(
            nativeLocked.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        QVERIFY(lockHandle != INVALID_HANDLE_VALUE);
        const auto closeLock = qScopeGuard([lockHandle]() {
            CloseHandle(lockHandle);
        });

        FileOpTaskNotifier notifier;
        FileOpSummary summary;
        QStringList errors;
        QObject::connect(&notifier, &FileOpTaskNotifier::operationFinished,
                         [&summary](FileOpSummary result) { summary = std::move(result); });
        QObject::connect(&notifier, &FileOpTaskNotifier::errorReported,
                         [&errors](const QString &msg) { errors.append(msg); });

        FileOperationTask task(
            {.requestId = 1,
             .paths = {freeFile, lockedFile},
             .destDirectory = dstDir,
             .isMove = true},
            filesystemTaskBackend(), notifier,
            std::make_shared<std::atomic<bool>>(false));
        task.run();

        QVERIFY(summary.isMove);
        QCOMPARE(summary.filesProcessed, 1);
        QCOMPARE(summary.errorCount, 1);
        QCOMPARE(summary.firstErrorName, u"locked.jpg"_s);
        QVERIFY2(summary.firstErrorReason.contains(u"in use"_s, Qt::CaseInsensitive),
                 qPrintable(summary.firstErrorReason));
        QCOMPARE(errors.size(), 1);
        QVERIFY2(errors.constFirst().contains(u"locked.jpg"_s),
                 qPrintable(errors.constFirst()));
        QVERIFY2(errors.constFirst().contains(u"in use"_s, Qt::CaseInsensitive),
                 qPrintable(errors.constFirst()));
        const QString lastError = FileOperations::lastErrorMessage();
        QVERIFY2(lastError.contains(u"locked.jpg"_s), qPrintable(lastError));
        QVERIFY2(lastError.contains(u"32"_s), qPrintable(lastError));
        QVERIFY(!QFile::exists(freeFile));
        QVERIFY(QFile::exists(QDir(dstDir).filePath(u"free.jpg"_s)));
        QVERIFY(QFile::exists(lockedFile));
        QVERIFY(!QFile::exists(QDir(dstDir).filePath(u"locked.jpg"_s)));
    }

    void optimizedMovePreservesErrorCodesWithValidatedDestDir() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        const QString missingDir = root.filePath(u"does_not_exist"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        // DESTINATION_FILE_EXISTS
        const QString srcExisting = QDir(srcDir).filePath(u"dup.jpg"_s);
        const QString dstExisting = QDir(dstDir).filePath(u"dup.jpg"_s);
        QVERIFY(writeBytes(srcExisting, "new"));
        QVERIFY(writeBytes(dstExisting, "old"));
        FileOpResult result = FileOpResult::SUCCESS;
        FileOperations::transferFile({.srcFilePath = srcExisting,
                                      .destDirPath = dstDir,
                                      .force = false,
                                      .isMove = true,
                                      .destDirValidated = true},
                                     result);
        QCOMPARE(result, FileOpResult::DESTINATION_FILE_EXISTS);
        QCOMPARE(readBytes(srcExisting), QByteArray("new"));
        QCOMPARE(readBytes(dstExisting), QByteArray("old"));

        // DESTINATION_DIR_EXISTS
        const QString srcDirClash = QDir(srcDir).filePath(u"clash"_s);
        QVERIFY(writeBytes(srcDirClash, "file-vs-dir"));
        QVERIFY(QDir().mkpath(QDir(dstDir).filePath(u"clash"_s)));
        FileOperations::transferFile({.srcFilePath = srcDirClash,
                                      .destDirPath = dstDir,
                                      .force = false,
                                      .isMove = true,
                                      .destDirValidated = true},
                                     result);
        QCOMPARE(result, FileOpResult::DESTINATION_DIR_EXISTS);
        QVERIFY(QFile::exists(srcDirClash));

        // DESTINATION_DOES_NOT_EXIST even when caller passed destDirValidated = true
        FileOperations::transferFile({.srcFilePath = srcDirClash,
                                      .destDirPath = missingDir,
                                      .force = false,
                                      .isMove = true,
                                      .destDirValidated = true},
                                     result);
        QCOMPARE(result, FileOpResult::DESTINATION_DOES_NOT_EXIST);
        QVERIFY(QFile::exists(srcDirClash));

        // SOURCE_NOT_WRITABLE for read-only source file
        const QString readOnlySrc = QDir(srcDir).filePath(u"readonly.jpg"_s);
        QVERIFY(writeBytes(readOnlySrc, "ro"));
        const std::wstring nativeRoSrc =
            QDir::toNativeSeparators(readOnlySrc).toStdWString();
        const DWORD attrs = GetFileAttributesW(nativeRoSrc.c_str());
        QVERIFY(attrs != INVALID_FILE_ATTRIBUTES);
        QVERIFY(SetFileAttributesW(nativeRoSrc.c_str(), attrs | FILE_ATTRIBUTE_READONLY));
        const auto clearRo = qScopeGuard([&nativeRoSrc, attrs]() {
            SetFileAttributesW(nativeRoSrc.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        });
        FileOperations::transferFile({.srcFilePath = readOnlySrc,
                                      .destDirPath = dstDir,
                                      .force = false,
                                      .isMove = true,
                                      .destDirValidated = true},
                                     result);
        QCOMPARE(result, FileOpResult::SOURCE_NOT_WRITABLE);
        QVERIFY(QFile::exists(readOnlySrc));

        // Normal unforced move succeeds cleanly with destDirValidated = true
        const QString okSrc = QDir(srcDir).filePath(u"ok.jpg"_s);
        QVERIFY(writeBytes(okSrc, "moved"));
        FileOperations::transferFile({.srcFilePath = okSrc,
                                      .destDirPath = dstDir,
                                      .force = false,
                                      .isMove = true,
                                      .destDirValidated = true},
                                     result);
        QCOMPARE(result, FileOpResult::SUCCESS);
        QVERIFY(!QFile::exists(okSrc));
        QCOMPARE(readBytes(QDir(dstDir).filePath(u"ok.jpg"_s)), QByteArray("moved"));

        // DESTINATION_NOT_WRITABLE for read-only destination file on copy and
        // non-writable destination directory when destDirValidated is false.
        const QString copySrc = QDir(srcDir).filePath(u"ro_copy_src.jpg"_s);
        const QString roCopyDst = QDir(dstDir).filePath(u"ro_copy_src.jpg"_s);
        QVERIFY(writeBytes(copySrc, "new-copy"));
        QVERIFY(writeBytes(roCopyDst, "existing-ro-copy"));
        const std::wstring nativeRoDst =
            QDir::toNativeSeparators(roCopyDst).toStdWString();
        const DWORD dstAttrs = GetFileAttributesW(nativeRoDst.c_str());
        QVERIFY(dstAttrs != INVALID_FILE_ATTRIBUTES);
        QVERIFY(SetFileAttributesW(nativeRoDst.c_str(), dstAttrs | FILE_ATTRIBUTE_READONLY));
        const auto clearRoDst = qScopeGuard([&nativeRoDst, dstAttrs]() {
            SetFileAttributesW(nativeRoDst.c_str(), dstAttrs & ~FILE_ATTRIBUTE_READONLY);
        });
        FileOperations::transferFile({.srcFilePath = copySrc,
                                      .destDirPath = dstDir,
                                      .force = false,
                                      .isMove = false},
                                     result);
        QCOMPARE(result, FileOpResult::DESTINATION_NOT_WRITABLE);
        QCOMPARE(readBytes(roCopyDst), QByteArray("existing-ro-copy"));
    }

    void workerFileIoRunsOffGuiThreadWhileConflictPromptMarshals() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString firstFile = QDir(srcDir).filePath(u"01_first.jpg"_s);
        const QString conflictFile = QDir(srcDir).filePath(u"02_conflict.jpg"_s);
        const QString lastFile = QDir(srcDir).filePath(u"03_last.jpg"_s);
        QVERIFY(writeBytes(firstFile, "first"));
        QVERIFY(writeBytes(conflictFile, "conflict-new"));
        QVERIFY(writeBytes(QDir(dstDir).filePath(u"02_conflict.jpg"_s), "conflict-old"));
        QVERIFY(writeBytes(lastFile, "last"));

        QThread *const guiThread = QThread::currentThread();
        std::atomic<int> moveCallsOnWorker{0};
        std::atomic<int> moveCallsOnGui{0};
        int promptCallsOnGui = 0;
        int batchesBeforePrompt = 0;

        FileOpTaskNotifier notifier;
        QList<MovedEntriesBatch> batches;
        bool finished = false;
        FileOpSummary summary;
        QObject::connect(&notifier, &FileOpTaskNotifier::movedBatchReported, this,
                         [&batches](MovedEntriesBatch batch) {
                             batches.append(std::move(batch));
                         },
                         Qt::QueuedConnection);
        QObject::connect(&notifier, &FileOpTaskNotifier::operationFinished, this,
                         [&finished, &summary](FileOpSummary result) {
                             summary = std::move(result);
                             finished = true;
                         },
                         Qt::QueuedConnection);

        FileOperationTaskBackend backend;
        backend.marshalToGuiThread = true;
        backend.marshalFileIoToGuiThread = false;
        backend.guiContext = this;
        backend.moveFile = [&moveCallsOnWorker, &moveCallsOnGui, guiThread](
                               const QString &src, const QString &dst,
                               const QString &name, bool force) {
            if (QThread::currentThread() == guiThread)
                ++moveCallsOnGui;
            else
                ++moveCallsOnWorker;
            FileOpResult r = FileOpResult::OTHER_ERROR;
            FileOperations::moveFileTo(src, dst, name, force, r);
            return r;
        };
        backend.resolveFileReplace = [&promptCallsOnGui, &batchesBeforePrompt, &batches,
                                      guiThread](const FileReplaceRequest &) {
            if (QThread::currentThread() == guiThread)
                ++promptCallsOnGui;
            QCoreApplication::processEvents();
            batchesBeforePrompt = static_cast<int>(batches.size());
            return FileReplaceDecision{.action = FileReplaceAction::Skip};
        };

        auto cancelled = std::make_shared<std::atomic<bool>>(false);
        auto *task = new FileOperationTask(
            {.requestId = 7,
             .paths = {firstFile, conflictFile, lastFile},
             .destDirectory = dstDir,
             .isMove = true},
            std::move(backend), notifier, cancelled);

        std::thread worker([task]() {
            task->run();
            delete task;
        });

        constexpr int kWaitMs = 5000;
        QTRY_VERIFY_WITH_TIMEOUT(finished, kWaitMs);
        worker.join();

        QCOMPARE(moveCallsOnGui.load(), 0);
        QCOMPARE(moveCallsOnWorker.load(), 3);
        QCOMPARE(promptCallsOnGui, 1);
        QVERIFY(batchesBeforePrompt >= 1);
        QCOMPARE(summary.filesProcessed, 2);

        QStringList allMoved;
        for (const MovedEntriesBatch &batch : std::as_const(batches))
            allMoved.append(batch.filePaths);
        QCOMPARE(allMoved.size(), 2);
        QVERIFY(allMoved.contains(firstFile));
        QVERIFY(allMoved.contains(lastFile));
    }

    void batchRemovalInDirectoryManagerRemovesSortedUniqueAndSuppressesWatcher() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(writeBytes(root.filePath(u"a.jpg"_s), "a"));
        QVERIFY(writeBytes(root.filePath(u"b.mkv"_s), "b"));
        QVERIFY(writeBytes(root.filePath(u"c.jpg"_s), "c"));
        QVERIFY(writeBytes(root.filePath(u"d.jpg"_s), "d"));
        QVERIFY(writeBytes(root.filePath(u"e.png"_s), "e"));

        DirectoryManager dm;
        dm.setSortingMode(SORT_NAME);
        dm.setShowVideoFiles(true);
        QSignalSpy loadedSpy(&dm, &DirectoryManager::loaded);
        QVERIFY(dm.setDirectory(root.path()));
        constexpr int kWaitMs = 5000;
        QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);
        QCOMPARE(dm.fileCount(), 5UL);

        const QString pathA = dm.filePathAt(0);
        const QString pathB = dm.filePathAt(1);
        const QString pathD = dm.filePathAt(3);
        const QString unknownPath = root.filePath(u"other_folder/missing.jpg"_s);

        constexpr quint64 kBatchId = 42;
        dm.beginBatchRemoval(kBatchId, {pathA, pathB, pathD});
        QVERIFY(dm.isBatchRemovalSuppressed(pathA));
        QVERIFY(!dm.isBatchRemovalSuppressed(dm.filePathAt(2)));

        qRegisterMetaType<RemovedFilesBatch>("RemovedFilesBatch");
        QSignalSpy singleRemovedSpy(&dm, &DirectoryManager::fileRemoved);
        QSignalSpy batchRemovedSpy(&dm, &DirectoryManager::filesRemoved);

        // Unsorted input with duplicates and an unknown path (folder switch case).
        dm.removeFileEntries({pathD, unknownPath, pathA, pathD, pathB});

        QCOMPARE(singleRemovedSpy.count(), 0);
        QCOMPARE(batchRemovedSpy.count(), 1);
        const RemovedFilesBatch batch =
            batchRemovedSpy.constFirst().constFirst().value<RemovedFilesBatch>();
        QCOMPARE(batch.fileIndices, (QList<int>{0, 1, 3}));
        // Video b.mkv (file index 1) has no image index; a.jpg -> 0, d.jpg -> 2.
        QCOMPARE(batch.imageIndices, (QList<int>{0, 2}));
        QCOMPARE(dm.fileCount(), 2UL);
        QCOMPARE(dm.fileNameAt(0), u"c.jpg"_s);
        QCOMPARE(dm.fileNameAt(1), u"e.png"_s);

        // Calling again with already-removed / unknown paths is a no-op.
        dm.removeFileEntries({pathA, unknownPath});
        QCOMPARE(batchRemovedSpy.count(), 1);
        QCOMPARE(singleRemovedSpy.count(), 0);

        dm.endBatchRemoval(kBatchId, 10, 10);
        QTRY_VERIFY_WITH_TIMEOUT(!dm.isBatchRemovalSuppressed(pathA), kWaitMs);
    }
};

int runFileOperationsTests(int argc, char **argv) {
    FileOperationsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_fileoperations.moc"
