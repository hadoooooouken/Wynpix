#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QImage>
#include <QMimeData>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QtEndian>

#include <memory>

#include "components/clipboard/clipboardcontroller.h"
#include "testsuites.h"
#include "utils/clipboardpayload.h"

namespace {
using namespace Qt::StringLiterals;

bool writeBytes(const QString &filePath, const QByteArray &data) {
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

void setDropEffect(QMimeData &mimeData, quint32 effect,
                   const QString &format = u"application/x-qt-windows-mime;value=\"Preferred DropEffect\""_s) {
    QByteArray bytes(static_cast<qsizetype>(sizeof(quint32)), '\0');
    qToLittleEndian<quint32>(effect, reinterpret_cast<uchar *>(bytes.data()));
    mimeData.setData(format, bytes);
}

class FakeClipboardPort final : public IClipboardPort {
public:
    [[nodiscard]] const QMimeData *mimeData() const override {
        return mData.get();
    }

    void setMimeData(QMimeData *data) override {
        mData.reset(data);
        emit dataChanged();
    }

    [[nodiscard]] QImage image() const override {
        return mData && mData->hasImage()
                   ? qvariant_cast<QImage>(mData->imageData())
                   : QImage();
    }

    void clear() override {
        mData.reset();
        emit dataChanged();
    }

    void setText(const QString &text) {
        auto mime = std::make_unique<QMimeData>();
        mime->setText(text);
        setMimeData(mime.release());
    }

    void setImage(const QImage &img) {
        auto mime = std::make_unique<QMimeData>();
        mime->setImageData(img);
        setMimeData(mime.release());
    }

private:
    std::unique_ptr<QMimeData> mData;
};

} // namespace

class ClipboardTests final : public QObject {
    Q_OBJECT

private slots:
    void inspectMimeDataRecognizesFilesImagesAndDropEffects() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString existingFile = root.filePath(u"photo.png"_s);
        QVERIFY(writeBytes(existingFile, "png-bytes"));
        const QString missingFile = root.filePath(u"missing.png"_s);

        QVERIFY(!inspectClipboardMimeData(nullptr).canPaste());

        QMimeData textOnly;
        textOnly.setText(u"hello"_s);
        QVERIFY(!inspectClipboardMimeData(&textOnly).canPaste());

        QMimeData filesMime;
        filesMime.setUrls({
            QUrl::fromLocalFile(existingFile),
            QUrl::fromLocalFile(existingFile.toUpper()),
            QUrl::fromLocalFile(missingFile),
            QUrl(u"https://example.com/pic.png"_s),
        });
        setDropEffect(filesMime, 2u); // DROPEFFECT_MOVE
        const ClipboardInspection moveInspection = inspectClipboardMimeData(&filesMime);
        QVERIFY(moveInspection.canPaste());
        QVERIFY(moveInspection.hasLocalFiles);
        QVERIFY(!moveInspection.hasImage);
        QCOMPARE(moveInspection.localPaths.size(), 1);
        QCOMPARE(moveInspection.dropEffect, ClipboardDropEffect::Move);

        // Explorer sets DROPEFFECT_COPY | DROPEFFECT_LINK (5) for copies.
        setDropEffect(filesMime, 5u);
        QCOMPARE(inspectClipboardMimeData(&filesMime).dropEffect,
                 ClipboardDropEffect::Copy);

        // Fallback format name when Preferred DropEffect is stored directly.
        QMimeData fallbackMoveMime;
        fallbackMoveMime.setUrls({QUrl::fromLocalFile(existingFile)});
        setDropEffect(fallbackMoveMime, 2u, u"Preferred DropEffect"_s);
        QCOMPARE(inspectClipboardMimeData(&fallbackMoveMime).dropEffect,
                 ClipboardDropEffect::Move);

        QMimeData browserImageMime;
        browserImageMime.setUrls({QUrl(u"https://example.com/pic.png"_s)});
        QImage image(8, 8, QImage::Format_ARGB32);
        image.fill(Qt::red);
        browserImageMime.setImageData(image);
        const ClipboardInspection imageInspection =
            inspectClipboardMimeData(&browserImageMime);
        QVERIFY(imageInspection.canPaste());
        QVERIFY(!imageInspection.hasLocalFiles);
        QVERIFY(imageInspection.hasImage);
    }

    void copyPathsPopulatesClipboardAndNotifies() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first = root.filePath(u"a.jpg"_s);
        const QString second = root.filePath(u"b.jpg"_s);
        QVERIFY(writeBytes(first, "a"));
        QVERIFY(writeBytes(second, "b"));

        auto port = std::make_unique<FakeClipboardPort>();
        FakeClipboardPort *clipboard = port.get();
        ClipboardController controller(ClipboardTransferBackend{}, std::move(port));
        QSignalSpy notifySpy(&controller, &ClipboardController::notificationRequested);

        controller.copyPathsToClipboard({first, second, root.filePath(u"nope.jpg"_s)});
        QCOMPARE(notifySpy.count(), 1);
        const auto req =
            notifySpy.first().first().value<NotificationRequest>();
        QCOMPARE(req.kind, NotificationKind::Info);

        const ClipboardInspection inspection =
            inspectClipboardMimeData(clipboard->mimeData());
        QVERIFY(inspection.hasLocalFiles);
        QCOMPARE(inspection.localPaths.size(), 2);
        QCOMPARE(inspection.dropEffect, ClipboardDropEffect::Copy);
        QVERIFY(clipboard->mimeData()->hasFormat(
            u"application/x-qt-windows-mime;value=\"Preferred DropEffect\""_s));
    }

    void cutPathsSetsMoveDropEffectForFilesAndDirectories() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(u"folder"_s);
        const QString file = root.filePath(u"file.jpg"_s);
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(writeBytes(file, "file-bytes"));

        auto port = std::make_unique<FakeClipboardPort>();
        FakeClipboardPort *clipboard = port.get();
        ClipboardController controller(ClipboardTransferBackend{}, std::move(port));

        controller.cutPathsToClipboard({folder, file});

        const ClipboardInspection inspection =
            inspectClipboardMimeData(clipboard->mimeData());
        QVERIFY(inspection.hasLocalFiles);
        QCOMPARE(inspection.localPaths.size(), 2);
        QCOMPARE(inspection.dropEffect, ClipboardDropEffect::Move);
    }

    void pathNotificationsMatchSelectedItemKinds_data() {
        QTest::addColumn<bool>("isCut");
        QTest::addColumn<int>("fileCount");
        QTest::addColumn<int>("folderCount");
        QTest::addColumn<QString>("expectedSource");
        QTest::addColumn<int>("pluralCount");

        QTest::newRow("copy one file") << false << 1 << 0 << QString("File copied") << -1;
        QTest::newRow("copy multiple files") << false << 2 << 0
                                             << QString("%n file(s) copied") << 2;
        QTest::newRow("copy one folder") << false << 0 << 1 << QString("Folder copied") << -1;
        QTest::newRow("copy multiple folders") << false << 0 << 2
                                               << QString("%n folder(s) copied") << 2;
        QTest::newRow("copy mixed selection") << false << 1 << 1
                                              << QString("%n item(s) copied") << 2;
        QTest::newRow("cut one file") << true << 1 << 0 << QString("File cut") << -1;
        QTest::newRow("cut multiple files") << true << 2 << 0
                                            << QString("%n file(s) cut") << 2;
        QTest::newRow("cut one folder") << true << 0 << 1 << QString("Folder cut") << -1;
        QTest::newRow("cut multiple folders") << true << 0 << 2
                                              << QString("%n folder(s) cut") << 2;
        QTest::newRow("cut mixed selection") << true << 1 << 1
                                             << QString("%n item(s) cut") << 2;
    }

    void pathNotificationsMatchSelectedItemKinds() {
        QFETCH(bool, isCut);
        QFETCH(int, fileCount);
        QFETCH(int, folderCount);
        QFETCH(QString, expectedSource);
        QFETCH(int, pluralCount);

        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QString> paths;
        for (int i = 0; i < fileCount; ++i) {
            const QString path = root.filePath(u"file_%1.jpg"_s.arg(i));
            QVERIFY(writeBytes(path, "file"));
            paths.append(path);
        }
        for (int i = 0; i < folderCount; ++i) {
            const QString path = root.filePath(u"folder_%1"_s.arg(i));
            QVERIFY(QDir().mkpath(path));
            paths.append(path);
        }
        paths.append(root.filePath(u"missing"_s));
        if (!paths.isEmpty())
            paths.append(paths.constFirst());

        auto port = std::make_unique<FakeClipboardPort>();
        ClipboardController controller(ClipboardTransferBackend{}, std::move(port));
        QSignalSpy notificationSpy(&controller, &ClipboardController::notificationRequested);

        if (isCut)
            controller.cutPathsToClipboard(paths);
        else
            controller.copyPathsToClipboard(paths);

        QCOMPARE(notificationSpy.count(), 1);
        const NotificationRequest notification =
            notificationSpy.first().first().value<NotificationRequest>();
        QCOMPARE(notification.kind, NotificationKind::Info);
        const QByteArray expectedSourceUtf8 = expectedSource.toUtf8();
        const QString expected = QCoreApplication::translate(
            "ClipboardController", expectedSourceUtf8.constData(), nullptr, pluralCount);
        QCOMPARE(notification.text, expected);
    }

    void copyImageRetainsRasterAndPasteCopiesTheOriginalPath() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sourcePath = root.filePath(u"source.jxl"_s);
        const QString destination = root.filePath(u"destination"_s);
        QVERIFY(writeBytes(sourcePath, "original-jxl-bytes"));
        QVERIFY(QDir().mkpath(destination));

        auto port = std::make_unique<FakeClipboardPort>();
        FakeClipboardPort *clipboard = port.get();
        QList<QString> copiedPaths;
        int savedImageCount = 0;
        ClipboardController controller(
            ClipboardTransferBackend{
                .startCopy = [&](QList<QString> paths, QString) {
                    copiedPaths = std::move(paths);
                    return quint64(1);
                },
                .registerCreatedFile = [&](const QString &) { ++savedImageCount; },
                .createImagePayload = [&](const std::shared_ptr<Image> &) {
                    auto mimeData = std::make_unique<QMimeData>();
                    QImage raster(2, 2, QImage::Format_ARGB32);
                    raster.fill(Qt::blue);
                    mimeData->setImageData(raster);
                    return MimePayloadResult{MimePayloadError::None,
                                             std::move(mimeData)};
                },
            },
            std::move(port));

        controller.copyImageToClipboard({}, sourcePath);

        QVERIFY(clipboard->mimeData()->hasImage());
        QVERIFY(!clipboard->mimeData()->hasUrls());
        QVERIFY(clipboard->mimeData()->hasFormat(kWynpixSourcePathMimeType));
        QVERIFY(controller.pasteIntoDirectory(destination, 90));
        QCOMPARE(copiedPaths, QList<QString>{QDir::cleanPath(sourcePath)});
        QCOMPARE(savedImageCount, 0);
        QVERIFY(clipboard->mimeData()->hasImage());
    }

    void pasteValidatesDestinationFolderAndPermissions() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcFile = root.filePath(u"src.png"_s);
        QVERIFY(writeBytes(srcFile, "bytes"));

        auto port = std::make_unique<FakeClipboardPort>();
        auto *mime = new QMimeData();
        mime->setUrls({QUrl::fromLocalFile(srcFile)});
        port->setMimeData(mime);

        int startCopyCalls = 0;
        ClipboardController controller(
            ClipboardTransferBackend{
                .startCopy = [&](QList<QString>, QString) {
                    ++startCopyCalls;
                    return quint64(1);
                },
            },
            std::move(port));
        QSignalSpy notifySpy(&controller, &ClipboardController::notificationRequested);

        QVERIFY(!controller.pasteIntoDirectory({}, 90));
        QCOMPARE(startCopyCalls, 0);
        QCOMPARE(notifySpy.count(), 1);
        QCOMPARE(notifySpy.last().first().value<NotificationRequest>().kind,
                 NotificationKind::Error);

        QVERIFY(!controller.pasteIntoDirectory(root.filePath(u"missing_dir"_s), 90));
        QCOMPARE(startCopyCalls, 0);
        QCOMPARE(notifySpy.count(), 2);
        QCOMPARE(notifySpy.last().first().value<NotificationRequest>().kind,
                 NotificationKind::Error);

        // Passing a file path instead of a directory must be rejected.
        QVERIFY(!controller.pasteIntoDirectory(srcFile, 90));
        QCOMPARE(startCopyCalls, 0);
        QCOMPARE(notifySpy.count(), 3);
        QCOMPARE(notifySpy.last().first().value<NotificationRequest>().kind,
                 NotificationKind::Error);
    }

    void pasteMoveClearsClipboardOnlyAfterCleanMatchingCompletion() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString srcDir = root.filePath(u"src"_s);
        const QString dstDir = root.filePath(u"dst"_s);
        QVERIFY(QDir().mkpath(srcDir));
        QVERIFY(QDir().mkpath(dstDir));

        const QString cutFile = QDir(srcDir).filePath(u"cut.png"_s);
        const QString emptyCutDir = QDir(srcDir).filePath(u"empty_folder"_s);
        const QString sameDirFile = QDir(dstDir).filePath(u"already_here.png"_s);
        const QString sameDirFolder = QDir(dstDir).filePath(u"already_here_folder"_s);
        QVERIFY(writeBytes(cutFile, "cut-bytes"));
        QVERIFY(QDir().mkpath(emptyCutDir));
        QVERIFY(writeBytes(sameDirFile, "stay-bytes"));
        QVERIFY(QDir().mkpath(sameDirFolder));

        auto port = std::make_unique<FakeClipboardPort>();
        FakeClipboardPort *clipboard = port.get();

        quint64 nextId = 10;
        QList<QString> movedPaths;
        int startMoveCalls = 0;
        ClipboardController controller(
            ClipboardTransferBackend{
                .startMove = [&](QList<QString> paths, QString) {
                    ++startMoveCalls;
                    movedPaths = std::move(paths);
                    return nextId++;
                },
            },
            std::move(port));

        // Cutting a file that is already in dstDir is a safe no-op.
        auto *sameDirMime = new QMimeData();
        sameDirMime->setUrls(
            {QUrl::fromLocalFile(sameDirFile), QUrl::fromLocalFile(sameDirFolder)});
        setDropEffect(*sameDirMime, 2u);
        clipboard->setMimeData(sameDirMime);
        QVERIFY(!controller.pasteIntoDirectory(dstDir, 90));
        QVERIFY(movedPaths.isEmpty());
        QCOMPARE(startMoveCalls, 0);
        QVERIFY(clipboard->mimeData() && clipboard->mimeData()->hasUrls());

        // Cutting src/cut.png + dst/already_here.png into dst only moves src/cut.png.
        auto *moveMime = new QMimeData();
        moveMime->setUrls({QUrl::fromLocalFile(cutFile), QUrl::fromLocalFile(sameDirFile)});
        setDropEffect(*moveMime, 2u);
        clipboard->setMimeData(moveMime);

        QVERIFY(controller.pasteIntoDirectory(dstDir, 90)); // id 10
        QCOMPARE(movedPaths, QList<QString>{QDir::cleanPath(cutFile)});
        QVERIFY(clipboard->mimeData() && clipboard->mimeData()->hasUrls());

        // Cancelled completion must NOT clear the clipboard.
        controller.onFileOperationFinished({
            .requestId = 10,
            .cancelled = true,
            .filesProcessed = 1,
            .dirsProcessed = 0,
            .errorCount = 0,
            .isMove = true,
        });
        QVERIFY(clipboard->mimeData() && clipboard->mimeData()->hasUrls());

        // Moving an empty directory (filesProcessed == 0, dirsProcessed == 1)
        // must still clear the clipboard upon clean completion.
        auto *emptyDirMime = new QMimeData();
        emptyDirMime->setUrls({QUrl::fromLocalFile(emptyCutDir)});
        setDropEffect(*emptyDirMime, 2u);
        clipboard->setMimeData(emptyDirMime);
        QVERIFY(controller.pasteIntoDirectory(dstDir, 90)); // id 11
        controller.onFileOperationFinished({
            .requestId = 11,
            .cancelled = false,
            .filesProcessed = 0,
            .dirsProcessed = 1,
            .errorCount = 0,
            .isMove = true,
        });
        QVERIFY(!inspectClipboardMimeData(clipboard->mimeData()).canPaste());
        const int moveCallsAfterCompletion = startMoveCalls;
        QVERIFY(!controller.pasteIntoDirectory(dstDir, 90));
        QCOMPARE(startMoveCalls, moveCallsAfterCompletion);
        QCOMPARE(movedPaths, QList<QString>{QDir::cleanPath(emptyCutDir)});

        // If clipboard changes before completion, the new clipboard is preserved.
        auto *moveMime2 = new QMimeData();
        moveMime2->setUrls({QUrl::fromLocalFile(cutFile)});
        setDropEffect(*moveMime2, 2u);
        clipboard->setMimeData(moveMime2);
        QVERIFY(controller.pasteIntoDirectory(dstDir, 90)); // id 12
        clipboard->setText(u"new user text"_s);
        controller.onFileOperationFinished({
            .requestId = 12,
            .cancelled = false,
            .filesProcessed = 1,
            .dirsProcessed = 0,
            .errorCount = 0,
            .isMove = true,
        });
        QVERIFY(clipboard->mimeData());
        QCOMPARE(clipboard->mimeData()->text(), u"new user text"_s);
    }

    void pasteRawImageSavesTimestampedPngWithCollisionCounter() {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        auto port = std::make_unique<FakeClipboardPort>();
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        port->setImage(img);

        QStringList createdFiles;
        ClipboardController controller(
            ClipboardTransferBackend{
                .registerCreatedFile = [&](const QString &path) { createdFiles.append(path); },
            },
            std::move(port));
        QSignalSpy notifySpy(&controller, &ClipboardController::notificationRequested);

        QVERIFY(controller.pasteIntoDirectory(root.path(), 90));
        QVERIFY(controller.pasteIntoDirectory(root.path(), 90));

        QCOMPARE(createdFiles.size(), 2);
        QCOMPARE(notifySpy.count(), 2);
        QCOMPARE(notifySpy.at(0).first().value<NotificationRequest>().kind,
                 NotificationKind::Success);
        QCOMPARE(notifySpy.at(1).first().value<NotificationRequest>().kind,
                 NotificationKind::Success);

        const QString firstName = QFileInfo(createdFiles.at(0)).fileName();
        const QString secondName = QFileInfo(createdFiles.at(1)).fileName();
        const QRegularExpression timestampPattern(
            uR"(^clipboard_\d{8}_\d{6}(?: \(\d+\))?\.png$)"_s);
        QVERIFY(timestampPattern.match(firstName).hasMatch());
        QVERIFY(timestampPattern.match(secondName).hasMatch());
        QVERIFY(firstName != secondName);
        QVERIFY(QFileInfo::exists(createdFiles.at(0)));
        QVERIFY(QFileInfo::exists(createdFiles.at(1)));
    }
};

int runClipboardTests(int argc, char **argv) {
    ClipboardTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_clipboard.moc"
