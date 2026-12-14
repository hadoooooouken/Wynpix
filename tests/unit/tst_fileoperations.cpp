#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "components/fileoptask/fileopresolution.h"
#include "testsuites.h"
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
};

int runFileOperationsTests(int argc, char **argv) {
    FileOperationsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_fileoperations.moc"
