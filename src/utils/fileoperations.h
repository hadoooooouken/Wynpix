#pragma once

#include "filenamevalidation.h"
#include <QCryptographicHash>
#include <QDebug>
#include <QString>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QStandardPaths>
#include <QtGlobal>

enum FileOpResult {
    SUCCESS,
    DESTINATION_FILE_EXISTS,
    DESTINATION_DIR_EXISTS,
    SOURCE_NOT_WRITABLE,
    DESTINATION_NOT_WRITABLE,
    SOURCE_DOES_NOT_EXIST,
    DESTINATION_DOES_NOT_EXIST,
    DIRECTORY_NOT_EMPTY,
    FILE_IN_USE,
    NOTHING_TO_DO,
    OTHER_ERROR
};

enum class ImageSaveError {
    None,
    InvalidSourceImage,
    InvalidDestinationPath,
    SourceUnavailable,
    TemporaryFileCreationFailed,
    ImageEncodingFailed,
    TemporaryFileFlushFailed,
    FileCopyFailed,
    CommitFailed,
    RecoveryFailed
};

enum class ImageSaveCleanupError {
    None,
    TemporaryFileRemovalFailed
};

enum class ExistingDestinationPolicy {
    Replace,
    Preserve
};

struct ImageSaveResult {
    ImageSaveError error = ImageSaveError::None;
    QString retainedBackupPath;
    quint32 nativeError = 0;
    QString retainedTemporaryPath;
    ImageSaveCleanupError cleanupError = ImageSaveCleanupError::None;

    [[nodiscard]] bool succeeded() const noexcept {
        return error == ImageSaveError::None;
    }

    [[nodiscard]] bool cleanupSucceeded() const noexcept {
        return cleanupError == ImageSaveCleanupError::None;
    }
};

struct AtomicFileRequest {
    QString destinationPath;
    ExistingDestinationPolicy existingDestinationPolicy =
        ExistingDestinationPolicy::Replace;
};

class AtomicFileTransaction {
public:
    explicit AtomicFileTransaction(AtomicFileRequest request);
    ~AtomicFileTransaction();

    AtomicFileTransaction(const AtomicFileTransaction &) = delete;
    AtomicFileTransaction &operator=(const AtomicFileTransaction &) = delete;
    AtomicFileTransaction(AtomicFileTransaction &&) = delete;
    AtomicFileTransaction &operator=(AtomicFileTransaction &&) = delete;

    [[nodiscard]] const ImageSaveResult &creationResult() const noexcept;
    [[nodiscard]] const QString &temporaryPath() const noexcept;
    [[nodiscard]] ImageSaveResult commit();
    [[nodiscard]] ImageSaveResult discard();

private:
    AtomicFileRequest m_request;
    QString m_temporaryPath;
    ImageSaveResult m_creationResult;
    bool m_active = false;
};

class QImage;

struct FileTransferRequest {
    QString srcFilePath;
    QString destDirPath;
    QString destFileName;
    bool force = false;
    bool isMove = false;
    // Callers moving many files into the same directory can validate the
    // destination once and set this to avoid repeating QFileInfo checks per
    // file. Error and cross-volume fallback paths always re-validate.
    bool destDirValidated = false;
};

class FileOperations {
public:
    static void copyFileTo(const QString &srcFilePath, const QString &destDirPath, bool force, FileOpResult &result);
    static void copyFileTo(const QString &srcFilePath, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result);
    static void moveFileTo(const QString &srcFilePath, const QString &destDirPath, bool force, FileOpResult &result);
    static void moveFileTo(const QString &srcFilePath, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result);
    static void transferFile(const FileTransferRequest &request, FileOpResult &result);
    static void rename(const QString &srcFilePath, const QString &newName, bool force, FileOpResult &result);
    static void removeFile(const QString &filePath, FileOpResult &result);
    static void removeDir(const QString &dirPath, bool recursive, FileOpResult &result);
    static void moveToTrash(const QString &filePath, FileOpResult &result,
                            QString *pathInTrash = nullptr);

    [[nodiscard]] static bool targetExistsInDir(const QString &destDirPath, const QString &fileName);
    [[nodiscard]] static QString uniqueTargetFileName(
        const QString &destDirPath,
        const QString &fileName,
        TargetEntryKind kind = TargetEntryKind::File);

    static QString decodeResult(const FileOpResult &result);
    static QString lastErrorMessage();
    static QString generateHash(const QString &str);
    // True if fileName is one of FileOperations' own staging/backup artifacts
    // (see saveImage()/copyFileAtomically()). Filesystem-watcher consumers
    // should ignore these, including artifacts retained for recovery.
    [[nodiscard]] static bool isInternalArtifact(const QString &fileName);
    [[nodiscard]] static ImageSaveResult copyFileAtomically(
        const QString &sourcePath, const QString &destPath);
    [[nodiscard]] static ImageSaveResult saveImage(const QImage &image,
                                                   const QString &destPath,
                                                   int quality);

private:
    static bool moveToTrashImpl(const QString &path, QString *pathInTrash);
};
