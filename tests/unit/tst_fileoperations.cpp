#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <memory>
#include <utility>

#include "components/clipboard/clipboardcontroller.h"
#include "components/foldercoverresolver.h"
#include "components/fileoptask/fileopresolution.h"
#include "components/fileoptask/fileoptaskrunnable.h"
#include "testsuites.h"
#include "utils/clipboardpayload.h"
#include "utils/fileoperations.h"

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
};

int runFileOperationsTests(int argc, char **argv) {
    FileOperationsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_fileoperations.moc"
