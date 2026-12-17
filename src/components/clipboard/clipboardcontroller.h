#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

#include "components/fileoptask/fileoptypes.h"
#include "components/mimepayload/mimepayloadmanager.h"
#include "gui/ports/notificationport.h"
#include "utils/clipboardpayload.h"
#include "utils/fileoperations.h"

class Image;
class QMimeData;

// Minimal clipboard port so ClipboardController can be tested without touching
// the system clipboard.
class IClipboardPort : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~IClipboardPort() override = default;

    [[nodiscard]] virtual const QMimeData *mimeData() const = 0;
    virtual void setMimeData(QMimeData *data) = 0;
    [[nodiscard]] virtual QImage image() const = 0;
    virtual void clear() = 0;

signals:
    void dataChanged();
};

struct ClipboardTransferBackend {
    std::function<quint64(QList<QString> paths, QString destDirectory)> startCopy;
    std::function<quint64(QList<QString> paths, QString destDirectory)> startMove;
    std::function<void(const QString &filePath)> registerCreatedFile;
    std::function<MimePayloadResult(const std::shared_ptr<Image> &image)> createImagePayload;
};

// Coordinates clipboard copy and paste operations for files, directories, and
// raw clipboard images without embedding transfer or MIME logic in Core.
class ClipboardController final : public QObject {
    Q_OBJECT
public:
    explicit ClipboardController(ClipboardTransferBackend backend,
                                 std::unique_ptr<IClipboardPort> clipboardPort = nullptr,
                                 QObject *parent = nullptr);
    ~ClipboardController() override = default;

    ClipboardController(const ClipboardController &) = delete;
    ClipboardController &operator=(const ClipboardController &) = delete;

    void copyImageToClipboard(const std::shared_ptr<Image> &image);
    void copyImageToClipboard(const std::shared_ptr<Image> &image,
                              const QString &sourcePath);
    void copyPathsToClipboard(const QList<QString> &paths);
    void cutPathsToClipboard(const QList<QString> &paths);
    bool pasteIntoDirectory(const QString &destDirectory, int pngQuality);

public slots:
    void onFileOperationFinished(const FileOpSummary &summary);

signals:
    void notificationRequested(const NotificationRequest &request);
    void imagePayloadFailed(MimePayloadError error);
    void imageSaveFailed(const ImageSaveResult &result);
    void imageSaveBackupRetained(const ImageSaveResult &result);

private:
    [[nodiscard]] bool validateWritableDirectory(const QString &destDirectory);
    [[nodiscard]] bool pasteLocalPaths(const QList<QString> &localPaths,
                                       bool isMove,
                                       const QString &destDirectory);
    [[nodiscard]] bool pasteRawImage(const QString &destDirectory, int pngQuality);
    void setPathsToClipboard(const QList<QString> &paths,
                             ClipboardDropEffect dropEffect);
    void onClipboardDataChanged();

    ClipboardTransferBackend mBackend;
    std::unique_ptr<IClipboardPort> mClipboard;
    QSet<quint64> mPendingMoveRequestIds;
    QSet<quint64> mSupersededMoveRequestIds;
};
