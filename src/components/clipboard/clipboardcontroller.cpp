#include "components/clipboard/clipboardcontroller.h"

#include <QByteArray>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <optional>
#include <utility>

#include "utils/clipboardpayload.h"
#include "utils/filenamevalidation.h"

namespace {
using namespace Qt::StringLiterals;

constexpr auto kGnomeCopiedFilesFormat = "x-special/gnome-copied-files"_L1;
constexpr int kMinPngQuality = 0;
constexpr int kMaxPngQuality = 100;

class QtClipboardPort final : public IClipboardPort {
public:
    explicit QtClipboardPort(QClipboard *clipboard, QObject *parent = nullptr)
        : IClipboardPort(parent), mClipboard(clipboard) {
        if (mClipboard) {
            connect(mClipboard, &QClipboard::dataChanged, this,
                    &IClipboardPort::dataChanged);
        }
    }

    [[nodiscard]] const QMimeData *mimeData() const override {
        return mClipboard ? mClipboard->mimeData() : nullptr;
    }

    void setMimeData(QMimeData *data) override {
        if (mClipboard)
            mClipboard->setMimeData(data);
        else
            delete data;
    }

    [[nodiscard]] QImage image() const override {
        return mClipboard ? mClipboard->image() : QImage();
    }

    void clear() override {
        if (mClipboard)
            mClipboard->clear();
    }

private:
    QClipboard *mClipboard = nullptr;
};
} // namespace

ClipboardController::ClipboardController(ClipboardTransferBackend backend,
                                         std::unique_ptr<IClipboardPort> clipboardPort,
                                         QObject *parent)
    : QObject(parent),
      mBackend(std::move(backend)),
      mClipboard(clipboardPort
                     ? std::move(clipboardPort)
                     : std::make_unique<QtClipboardPort>(QGuiApplication::clipboard(), nullptr)) {
    if (mClipboard) {
        connect(mClipboard.get(), &IClipboardPort::dataChanged, this,
                &ClipboardController::onClipboardDataChanged);
    }
}

void ClipboardController::copyImageToClipboard(const std::shared_ptr<Image> &image) {
    copyImageToClipboard(image, {});
}

void ClipboardController::copyImageToClipboard(const std::shared_ptr<Image> &image,
                                               const QString &sourcePath) {
    if (!mBackend.createImagePayload)
        return;

    MimePayloadResult payloadResult = mBackend.createImagePayload(image);
    if (!payloadResult.succeeded()) {
        emit imagePayloadFailed(payloadResult.error);
        return;
    }

    if (!mClipboard)
        return;

    QMimeData *mimeData = payloadResult.mimeData.release();
    const QFileInfo sourceInfo(sourcePath);
    if (!sourcePath.isEmpty() && sourceInfo.exists() && sourceInfo.isFile()) {
        mimeData->setData(kWynpixSourcePathMimeType, sourcePath.toUtf8());
    }
    // mimeData->text() should already contain a file URL.
    const QByteArray gnomeFormat =
        QByteArray("copy\n").append(QUrl(mimeData->text()).toEncoded());
    mimeData->setData(kGnomeCopiedFilesFormat, gnomeFormat);
    attachClipboardDropEffect(*mimeData, ClipboardDropEffect::Copy);

    mClipboard->setMimeData(mimeData);
    emit notificationRequested(
        {tr("File copied"), NotificationKind::Info, std::nullopt});
}

void ClipboardController::copyPathsToClipboard(const QList<QString> &paths) {
    setPathsToClipboard(paths, ClipboardDropEffect::Copy);
}

void ClipboardController::cutPathsToClipboard(const QList<QString> &paths) {
    setPathsToClipboard(paths, ClipboardDropEffect::Move);
}

void ClipboardController::setPathsToClipboard(const QList<QString> &paths,
                                              ClipboardDropEffect dropEffect) {
    QList<QUrl> urlList;
    QSet<QString> seenPaths;
    int fileCount = 0;
    int folderCount = 0;
    urlList.reserve(paths.size());

    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;
        const QString cleanPath = QDir::cleanPath(path);
        const QFileInfo pathInfo(cleanPath);
        if (!pathInfo.exists())
            continue;
        const QString dedupeKey = cleanPath.toLower();
        if (seenPaths.contains(dedupeKey))
            continue;
        seenPaths.insert(dedupeKey);
        urlList.append(QUrl::fromLocalFile(cleanPath));
        if (pathInfo.isDir())
            ++folderCount;
        else
            ++fileCount;
    }

    if (urlList.isEmpty())
        return;

    if (!mClipboard)
        return;

    auto mimeData = std::make_unique<QMimeData>();
    mimeData->setUrls(urlList);
    attachClipboardDropEffect(*mimeData, dropEffect);
    mClipboard->setMimeData(mimeData.release());

    const bool isCut = dropEffect == ClipboardDropEffect::Move;
    const int itemCount = static_cast<int>(urlList.size());
    QString message;
    if (fileCount > 0 && folderCount > 0) {
        message = isCut ? tr("%n item(s) cut", "", itemCount)
                        : tr("%n item(s) copied", "", itemCount);
    } else if (folderCount > 0) {
        if (folderCount == 1)
            message = isCut ? tr("Folder cut") : tr("Folder copied");
        else
            message = isCut ? tr("%n folder(s) cut", "", folderCount)
                            : tr("%n folder(s) copied", "", folderCount);
    } else if (fileCount == 1) {
        message = isCut ? tr("File cut") : tr("File copied");
    } else {
        message = isCut ? tr("%n file(s) cut", "", fileCount)
                        : tr("%n file(s) copied", "", fileCount);
    }
    emit notificationRequested({message, NotificationKind::Info, std::nullopt});
}

bool ClipboardController::pasteIntoDirectory(const QString &destDirectory,
                                             int pngQuality) {
    const QMimeData *mimeData = mClipboard ? mClipboard->mimeData() : nullptr;
    const ClipboardInspection inspection = inspectClipboardMimeData(mimeData);

    if (!inspection.canPaste()) {
        if (mimeData && mimeData->hasUrls()) {
            const QList<QUrl> urls = mimeData->urls();
            if (!urls.isEmpty()) {
                const bool hadLocalUrl = std::ranges::any_of(
                    urls, [](const QUrl &url) { return !url.toLocalFile().isEmpty(); });
                const QString errorText =
                    hadLocalUrl
                        ? FileOperations::decodeResult(FileOpResult::SOURCE_DOES_NOT_EXIST)
                        : tr("Only local files and images can be pasted");
                emit notificationRequested(
                    {errorText, NotificationKind::Error, std::nullopt});
            }
        }
        return false;
    }

    if (!validateWritableDirectory(destDirectory))
        return false;

    if (!inspection.hasLocalFiles && inspection.hasSourceFile &&
        inspection.dropEffect != ClipboardDropEffect::Move) {
        return pasteLocalPaths({inspection.sourcePath}, false, destDirectory);
    }

    if (inspection.hasLocalFiles) {
        return pasteLocalPaths(
            inspection.localPaths,
            inspection.dropEffect == ClipboardDropEffect::Move,
            destDirectory);
    }

    if (inspection.hasImage)
        return pasteRawImage(destDirectory, pngQuality);

    return false;
}

void ClipboardController::onFileOperationFinished(const FileOpSummary &summary) {
    if (!mPendingMoveRequestIds.remove(summary.requestId))
        return;

    const bool superseded = mSupersededMoveRequestIds.remove(summary.requestId);
    if (!summary.cancelled && summary.errorCount == 0 &&
        summary.itemsProcessed() > 0 && !superseded && mClipboard) {
        mClipboard->clear();
    }
}

bool ClipboardController::validateWritableDirectory(const QString &destDirectory) {
    if (destDirectory.trimmed().isEmpty()) {
        emit notificationRequested(
            {tr("No destination folder is open"), NotificationKind::Error, std::nullopt});
        return false;
    }

    QNtfsPermissionCheckGuard permissionGuard;
    const QFileInfo destInfo(destDirectory);
    if (!destInfo.exists() || !destInfo.isDir()) {
        emit notificationRequested(
            {tr("Destination folder does not exist"), NotificationKind::Error, std::nullopt});
        return false;
    }
    if (!destInfo.isWritable()) {
        emit notificationRequested(
            {tr("Destination folder is not writable"), NotificationKind::Error, std::nullopt});
        return false;
    }
    return true;
}

bool ClipboardController::pasteLocalPaths(const QList<QString> &localPaths,
                                          bool isMove,
                                          const QString &destDirectory) {
    if (isMove) {
        QList<QString> movePaths;
        movePaths.reserve(localPaths.size());
        for (const QString &path : localPaths) {
            const QFileInfo info(path);
            if (!isSameDirectoryPath(info.absolutePath(), destDirectory))
                movePaths.append(path);
        }
        if (movePaths.isEmpty()) {
            emit notificationRequested(
                {tr("Selected items are already in this folder"),
                 NotificationKind::Info, std::nullopt});
            return false;
        }
        if (!mBackend.startMove)
            return false;
        const quint64 requestId = mBackend.startMove(std::move(movePaths), destDirectory);
        if (requestId != 0)
            mPendingMoveRequestIds.insert(requestId);
        return requestId != 0;
    }

    if (!mBackend.startCopy)
        return false;
    return mBackend.startCopy(localPaths, destDirectory) != 0;
}

bool ClipboardController::pasteRawImage(const QString &destDirectory,
                                        int pngQuality) {
    const QImage image = mClipboard ? mClipboard->image() : QImage();
    if (image.isNull()) {
        emit notificationRequested(
            {tr("Clipboard does not contain a valid image"),
             NotificationKind::Error, std::nullopt});
        return false;
    }

    const QString timestamp =
        QDateTime::currentDateTime().toString(u"yyyyMMdd_HHmmss"_s);
    const QString baseFileName = u"clipboard_%1.png"_s.arg(timestamp);
    const QString uniqueFileName = FileOperations::uniqueTargetFileName(
        destDirectory, baseFileName, TargetEntryKind::File);
    if (uniqueFileName.isEmpty()) {
        emit notificationRequested(
            {tr("Could not generate a unique file name"),
             NotificationKind::Error, std::nullopt});
        return false;
    }

    const QString destPath = QDir(destDirectory).filePath(uniqueFileName);
    const int clampedQuality = qBound(kMinPngQuality, pngQuality, kMaxPngQuality);
    const ImageSaveResult saveResult =
        FileOperations::saveImage(image, destPath, clampedQuality);
    if (!saveResult.succeeded()) {
        emit imageSaveFailed(saveResult);
        return false;
    }

    if (mBackend.registerCreatedFile)
        mBackend.registerCreatedFile(destPath);

    if (!saveResult.retainedBackupPath.isEmpty()) {
        emit imageSaveBackupRetained(saveResult);
    } else {
        emit notificationRequested(
            {tr("Saved clipboard image as %1").arg(uniqueFileName),
             NotificationKind::Success, std::nullopt});
    }
    return true;
}

void ClipboardController::onClipboardDataChanged() {
    mSupersededMoveRequestIds.unite(mPendingMoveRequestIds);
}
