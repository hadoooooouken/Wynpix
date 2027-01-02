#include "fileoperations.h"
#include "filenamevalidation.h"
#include <QFile>
#include <QImage>
#include <QTemporaryFile>
#include <QUuid>
#include <array>
#include <string>
#include <utility>
#include <windows.h>

// Thread-local so worker-thread FileOperations calls do not race with
// single-file operations running on the GUI thread. FileOpController joins
// its worker pool before QCoreApplication teardown.
thread_local QString g_lastErrorMsg;

namespace {

constexpr DWORD kReplaceFileFlags = 0;
constexpr DWORD kMoveFileFlags = MOVEFILE_WRITE_THROUGH;
constexpr DWORD kAtomicMoveFlags = 0;
constexpr std::array<DWORD, 3> kTransientLockRetryDelaysMs = {20, 40, 80};
constexpr qsizetype kFileCopyBufferSizeBytes = 1024 * 1024;
constexpr size_t kErrorMessageBufferChars = 512;

// Shared with FileOperations::isInternalArtifact() below. These markers
// identify staging and backup artifacts of the atomic save mechanism,
// including files retained for recovery. Nothing outside this file should
// hardcode them.
const QString kTemporaryFileMarker = QStringLiteral(".wynpix_tmp_");
const QString kBackupFileMarker = QStringLiteral(".wynpix_bak_");

std::wstring nativePath(const QString &path) {
    return QDir::toNativeSeparators(path).toStdWString();
}

std::wstring extendedNativePath(const QString &path, bool alreadyAbsolute = false) {
    if (path.startsWith(QStringLiteral("\\\\?\\")))
        return path.toStdWString();
    const QString sourcePath =
        alreadyAbsolute ? path : QFileInfo(path).absoluteFilePath();
    const QString cleanedPath =
        QDir::cleanPath(sourcePath.isEmpty() ? path : sourcePath);
    std::wstring native = nativePath(cleanedPath);
    if (native.rfind(L"\\\\?\\", 0) == 0)
        return native;
    if (native.size() < MAX_PATH)
        return native;
    if (native.rfind(L"\\\\", 0) == 0)
        return L"\\\\?\\UNC\\" + native.substr(2);
    return L"\\\\?\\" + native;
}

[[nodiscard]] bool isTransientLockError(DWORD error) noexcept {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION;
}

QString formatWindowsError(DWORD error) {
    std::array<wchar_t, kErrorMessageBufferChars> buffer{};
    const DWORD chars = FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        buffer.data(), static_cast<DWORD>(buffer.size()), nullptr);
    if (chars == 0)
        return {};
    return QString::fromWCharArray(buffer.data(), static_cast<qsizetype>(chars)).trimmed();
}

void setFormattedWindowsError(const QString &action, const QString &details, DWORD error) {
    const QString systemText = formatWindowsError(error);
    if (systemText.isEmpty()) {
        g_lastErrorMsg = QObject::tr("%1 (%2, Error %3)").arg(action, details).arg(error);
    } else {
        g_lastErrorMsg = QObject::tr("%1 (%2): %3 (Error %4)")
                             .arg(action, details, systemText)
                             .arg(error);
    }
}

bool clearReadOnlyAttribute(const std::wstring &nativeFilePath, bool &wasReadOnly) {
    wasReadOnly = false;
    const DWORD attrs = GetFileAttributesW(nativeFilePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return false;
    if ((attrs & FILE_ATTRIBUTE_READONLY) == 0)
        return true;
    wasReadOnly = true;
    return SetFileAttributesW(nativeFilePath.c_str(),
                              attrs & ~FILE_ATTRIBUTE_READONLY) != FALSE;
}

void restoreReadOnlyAttribute(const std::wstring &nativeFilePath) {
    const DWORD attrs = GetFileAttributesW(nativeFilePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_READONLY) != 0)
        return;
    SetFileAttributesW(nativeFilePath.c_str(), attrs | FILE_ATTRIBUTE_READONLY);
}

bool deleteFileWithRetry(const QString &filePath, DWORD &errorOut) {
    const std::wstring nativeFile = extendedNativePath(filePath);
    for (size_t attempt = 0; attempt <= kTransientLockRetryDelaysMs.size(); ++attempt) {
        if (DeleteFileW(nativeFile.c_str())) {
            errorOut = ERROR_SUCCESS;
            return true;
        }
        errorOut = GetLastError();
        if (!isTransientLockError(errorOut) || attempt == kTransientLockRetryDelaysMs.size())
            break;
        Sleep(kTransientLockRetryDelaysMs[attempt]);
    }
    return false;
}

ImageSaveResult commitTemporaryFile(const QString &temporaryPath,
                                    const AtomicFileRequest &request) {
    const QString &destinationPath = request.destinationPath;
    const std::wstring nativeTemporaryPath = nativePath(temporaryPath);
    const std::wstring nativeDestinationPath = nativePath(destinationPath);

    if (request.existingDestinationPolicy == ExistingDestinationPolicy::Preserve) {
        if (MoveFileExW(nativeTemporaryPath.c_str(), nativeDestinationPath.c_str(),
                        kMoveFileFlags)) {
            return {};
        }

        const DWORD moveError = GetLastError();
        qWarning() << "FileOperations - MoveFileExW failed committing without overwrite"
                   << temporaryPath << "to" << destinationPath
                   << "Windows error:" << moveError;
        return {ImageSaveError::CommitFailed, {}, moveError};
    }

    if (!QFile::exists(destinationPath)) {
        if (MoveFileExW(nativeTemporaryPath.c_str(), nativeDestinationPath.c_str(),
                        kMoveFileFlags)) {
            return {};
        }

        const DWORD moveError = GetLastError();
        qWarning() << "FileOperations - MoveFileExW failed committing"
                   << temporaryPath << "to" << destinationPath
                   << "Windows error:" << moveError;
        return {ImageSaveError::CommitFailed, {}, moveError};
    }

    const QString backupPath =
        destinationPath + kBackupFileMarker +
        QUuid::createUuid().toString(QUuid::WithoutBraces);
    const std::wstring nativeBackupPath = nativePath(backupPath);

    if (ReplaceFileW(nativeDestinationPath.c_str(), nativeTemporaryPath.c_str(),
                     nativeBackupPath.c_str(), kReplaceFileFlags, nullptr, nullptr)) {
        if (QFile::exists(backupPath) && !QFile::remove(backupPath)) {
            qWarning() << "FileOperations - Saved file, but could not remove backup:"
                       << backupPath;
            return {ImageSaveError::None, backupPath, 0};
        }
        return {};
    }

    const DWORD commitError = GetLastError();
    if (commitError == ERROR_FILE_NOT_FOUND &&
        !QFile::exists(destinationPath) &&
        !QFile::exists(backupPath)) {
        if (MoveFileExW(nativeTemporaryPath.c_str(), nativeDestinationPath.c_str(),
                        kMoveFileFlags)) {
            return {};
        }
        const DWORD fallbackMoveError = GetLastError();
        qWarning() << "FileOperations - Fallback MoveFileExW failed committing"
                   << temporaryPath << "to" << destinationPath
                   << "Windows error:" << fallbackMoveError;
        return {ImageSaveError::CommitFailed, {}, fallbackMoveError};
    }

    if (!QFile::exists(backupPath)) {
        qWarning() << "FileOperations - ReplaceFileW failed before creating a backup for"
                   << destinationPath << "Windows error:" << commitError;
        return {ImageSaveError::CommitFailed, {}, commitError};
    }

    if (QFile::exists(destinationPath)) {
        qCritical() << "FileOperations - Replacement failed; recovery backup retained at:"
                    << backupPath;
        return {ImageSaveError::CommitFailed, backupPath, commitError};
    }

    if (MoveFileExW(nativeBackupPath.c_str(), nativeDestinationPath.c_str(),
                    kMoveFileFlags)) {
        qWarning() << "FileOperations - ReplaceFileW failed for" << destinationPath
                   << "Windows error:" << commitError
                   << "- original file restored from backup, no data lost.";
        return {ImageSaveError::CommitFailed, {}, commitError};
    }

    const DWORD recoveryError = GetLastError();
    qCritical() << "FileOperations - Replacement recovery failed; backup retained at:"
                << backupPath << "Windows error:" << recoveryError;
    return {ImageSaveError::RecoveryFailed, backupPath, recoveryError};
}

ImageSaveResult discardTemporaryFile(const QString &temporaryPath) {
    if (temporaryPath.isEmpty() || !QFile::exists(temporaryPath))
        return {};

    QFile temporaryFile(temporaryPath);
    if (temporaryFile.remove())
        return {};

    ImageSaveResult result;
    result.retainedTemporaryPath = temporaryPath;
    result.cleanupError = ImageSaveCleanupError::TemporaryFileRemovalFailed;
    qCritical() << "FileOperations - Could not remove staged file; retained at:"
                << temporaryPath << temporaryFile.errorString();
    return result;
}

ImageSaveResult finalizeFailedCommit(ImageSaveResult result,
                                     const QString &temporaryPath) {
    if (result.succeeded() || !QFile::exists(temporaryPath))
        return result;

    if (!result.retainedBackupPath.isEmpty()) {
        result.retainedTemporaryPath = temporaryPath;
        qCritical() << "FileOperations - Failed commit retained a staged file at:"
                    << temporaryPath;
        return result;
    }

    const ImageSaveResult cleanupResult = discardTemporaryFile(temporaryPath);
    result.retainedTemporaryPath = cleanupResult.retainedTemporaryPath;
    result.cleanupError = cleanupResult.cleanupError;
    return result;
}

ImageSaveResult finalizeStagedWriteFailure(AtomicFileTransaction &transaction,
                                           ImageSaveError error) {
    ImageSaveResult result = transaction.discard();
    result.error = error;
    return result;
}

} // namespace

AtomicFileTransaction::AtomicFileTransaction(AtomicFileRequest request)
    : m_request(std::move(request)) {
    if (m_request.destinationPath.isEmpty()) {
        qWarning() << "AtomicFileTransaction - Destination path is empty.";
        m_creationResult.error = ImageSaveError::InvalidDestinationPath;
        return;
    }

    const QString temporaryFileTemplate =
        m_request.destinationPath + kTemporaryFileMarker + QStringLiteral("XXXXXX");
    QTemporaryFile temporaryFile(temporaryFileTemplate);
    if (!temporaryFile.open()) {
        qWarning() << "AtomicFileTransaction - Could not create temporary file:"
                   << temporaryFile.errorString();
        m_creationResult.error = ImageSaveError::TemporaryFileCreationFailed;
        return;
    }

    m_temporaryPath = temporaryFile.fileName();
    temporaryFile.setAutoRemove(false);
    m_active = true;
}

AtomicFileTransaction::~AtomicFileTransaction() {
    if (!m_active)
        return;

    const ImageSaveResult cleanupResult = discard();
    if (!cleanupResult.cleanupSucceeded()) {
        qCritical() << "AtomicFileTransaction - Automatic cleanup failed;"
                       " staged file retained at:"
                    << cleanupResult.retainedTemporaryPath;
    }
}

const ImageSaveResult &AtomicFileTransaction::creationResult() const noexcept {
    return m_creationResult;
}

const QString &AtomicFileTransaction::temporaryPath() const noexcept {
    return m_temporaryPath;
}

ImageSaveResult AtomicFileTransaction::commit() {
    if (!m_creationResult.succeeded())
        return m_creationResult;

    if (!m_active || m_temporaryPath.isEmpty() || !QFile::exists(m_temporaryPath)) {
        qWarning() << "AtomicFileTransaction - Cannot commit an inactive or missing staged file:"
                   << m_temporaryPath;
        m_active = false;
        return {ImageSaveError::TemporaryFileCreationFailed};
    }

    ImageSaveResult result = finalizeFailedCommit(
        commitTemporaryFile(m_temporaryPath, m_request), m_temporaryPath);
    m_active = false;
    return result;
}

ImageSaveResult AtomicFileTransaction::discard() {
    if (!m_active)
        return {};

    m_active = false;
    return discardTemporaryFile(m_temporaryPath);
}

QString FileOperations::generateHash(const QString &str) {
    return QString(QCryptographicHash::hash(str.toUtf8(), QCryptographicHash::Md5).toHex());
}

void FileOperations::removeFile(const QString &filePath, FileOpResult &result) {
    QFileInfo file(filePath);
    if(!file.exists()) {
        result = FileOpResult::SOURCE_DOES_NOT_EXIST;
    } else if(!file.isWritable()) {
        result = FileOpResult::SOURCE_NOT_WRITABLE;
    } else {
        DWORD error = ERROR_SUCCESS;
        if (deleteFileWithRetry(file.absoluteFilePath(), error)) {
            g_lastErrorMsg.clear();
            result = FileOpResult::SUCCESS;
        } else {
            setFormattedWindowsError(QObject::tr("Delete failed"),
                                     file.absoluteFilePath(), error);
            qWarning() << "FileOperations - DeleteFileW failed for"
                       << file.absoluteFilePath() << "Windows error:" << error;
            result = isTransientLockError(error) ? FileOpResult::FILE_IN_USE
                                                 : FileOpResult::OTHER_ERROR;
        }
    }
    return;
}

namespace {
[[nodiscard]] bool isDriveRootPath(const QString &path) {
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    const QString candidate = info.exists() ? info.absoluteFilePath() : QDir::cleanPath(path);
    return QDir(candidate).isRoot();
}
} // namespace

// non-recursive
void FileOperations::removeDir(const QString &dirPath, bool recursive, FileOpResult &result) {
    if (isDriveRootPath(dirPath)) {
        g_lastErrorMsg = QObject::tr("Cannot remove a drive root directory.");
        result = FileOpResult::OTHER_ERROR;
        return;
    }
    QDir dir(dirPath);
    if(!dir.exists()) {
        result = FileOpResult::SOURCE_DOES_NOT_EXIST;
    } else {
        if(recursive ? dir.removeRecursively() : dir.rmdir(dirPath))
            result = FileOpResult::SUCCESS;
        else if(!recursive && !dir.isEmpty())
            result = FileOpResult::DIRECTORY_NOT_EMPTY;
        else
            result = FileOpResult::OTHER_ERROR;
    }
    return;
}

QString FileOperations::decodeResult(const FileOpResult &result) {
    switch(result) {
    case FileOpResult::SUCCESS:
        return QObject::tr("Operation completed succesfully.");
    case FileOpResult::DESTINATION_FILE_EXISTS:
        return QObject::tr("Destination file exists.");
    case FileOpResult::DESTINATION_DIR_EXISTS:
        return QObject::tr("Destination directory exists.");
    case FileOpResult::SOURCE_NOT_WRITABLE:
        return QObject::tr("Source file is not writable.");
    case FileOpResult::DESTINATION_NOT_WRITABLE:
        return QObject::tr("Destination is not writable.");
    case FileOpResult::SOURCE_DOES_NOT_EXIST:
        return QObject::tr("Source file does not exist.");
    case FileOpResult::DESTINATION_DOES_NOT_EXIST:
        return QObject::tr("Destination does not exist.");
    case FileOpResult::DIRECTORY_NOT_EMPTY:
        return QObject::tr("Directory is not empty.");
    case FileOpResult::FILE_IN_USE:
        return QObject::tr("File is in use by another process.");
    case FileOpResult::NOTHING_TO_DO:
        return QObject::tr("Nothing to do.");
    case FileOpResult::OTHER_ERROR:
        return g_lastErrorMsg.isEmpty() ? QObject::tr("Other error.") : g_lastErrorMsg;
    }
    return nullptr;
}

QString FileOperations::lastErrorMessage() {
    return g_lastErrorMsg;
}

void FileOperations::copyFileTo(const QString &srcFilePath, const QString &destDirPath, bool force, FileOpResult &result) {
    copyFileTo(srcFilePath, destDirPath, {}, force, result);
}

void FileOperations::copyFileTo(const QString &srcFilePath, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result) {
    transferFile({.srcFilePath = srcFilePath,
                  .destDirPath = destDirPath,
                  .destFileName = destFileName,
                  .force = force,
                  .isMove = false},
                 result);
}

void FileOperations::moveFileTo(const QString &srcFilePath, const QString &destDirPath, bool force, FileOpResult &result) {
    moveFileTo(srcFilePath, destDirPath, {}, force, result);
}

void FileOperations::moveFileTo(const QString &srcFilePath, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result) {
    transferFile({.srcFilePath = srcFilePath,
                  .destDirPath = destDirPath,
                  .destFileName = destFileName,
                  .force = force,
                  .isMove = true},
                 result);
}

void FileOperations::transferFile(const FileTransferRequest &request, FileOpResult &result) {
    QFileInfo srcFile(request.srcFilePath);
    if (!srcFile.exists()) {
        result = FileOpResult::SOURCE_DOES_NOT_EXIST;
        return;
    }

    const QString targetFileName =
        request.destFileName.isEmpty() ? srcFile.fileName() : request.destFileName;
    if (!request.destFileName.isEmpty() &&
        validateFileName(targetFileName) != FileNameValidationError::None) {
        result = FileOpResult::OTHER_ERROR;
        return;
    }

    const QString destFilePath = QDir(request.destDirPath).filePath(targetFileName);
    if (isSameFilePath(srcFile.absoluteFilePath(), destFilePath)) {
        result = FileOpResult::NOTHING_TO_DO;
        return;
    }

    if (request.isMove && !srcFile.isWritable()) {
        result = FileOpResult::SOURCE_NOT_WRITABLE;
        return;
    }

    auto validateDestDir = [&request, &result]() -> bool {
        const QFileInfo destDir(request.destDirPath);
        if (!destDir.exists()) {
            result = FileOpResult::DESTINATION_DOES_NOT_EXIST;
            return false;
        }
        if (!destDir.isWritable()) {
            result = FileOpResult::DESTINATION_NOT_WRITABLE;
            return false;
        }
        return true;
    };

    const bool fastUnforcedMove = request.isMove && !request.force;
    if (!fastUnforcedMove || !request.destDirValidated) {
        if (!validateDestDir())
            return;
    }

    if (fastUnforcedMove) {
        const QString srcAbsPath = srcFile.absoluteFilePath();
        const bool destIsAbsolute = QDir::isAbsolutePath(destFilePath);
        const std::wstring nativeSrc = extendedNativePath(srcAbsPath, true);
        const std::wstring nativeDst =
            extendedNativePath(destFilePath, destIsAbsolute);

        // Deliberately omit MOVEFILE_COPY_ALLOWED and MOVEFILE_REPLACE_EXISTING
        // so same-volume moves check target existence atomically and
        // cross-volume moves fail immediately with ERROR_NOT_SAME_DEVICE.
        DWORD moveError = ERROR_SUCCESS;
        for (size_t attempt = 0; attempt <= kTransientLockRetryDelaysMs.size(); ++attempt) {
            if (MoveFileExW(nativeSrc.c_str(), nativeDst.c_str(), kAtomicMoveFlags)) {
                g_lastErrorMsg.clear();
                result = FileOpResult::SUCCESS;
                return;
            }
            moveError = GetLastError();
            if (moveError == ERROR_NOT_SAME_DEVICE ||
                !isTransientLockError(moveError) ||
                attempt == kTransientLockRetryDelaysMs.size()) {
                break;
            }
            Sleep(kTransientLockRetryDelaysMs[attempt]);
        }

        if (moveError != ERROR_NOT_SAME_DEVICE) {
            const QFileInfo destFile(destFilePath);
            setFormattedWindowsError(
                QObject::tr("Move failed"),
                QStringLiteral("%1 -> %2").arg(srcAbsPath,
                                               destFile.absoluteFilePath()),
                moveError);
            qWarning() << "FileOperations - MoveFileExW failed for"
                       << srcAbsPath << "to"
                       << destFile.absoluteFilePath() << "Windows error:" << moveError;
            if (moveError == ERROR_FILE_EXISTS || moveError == ERROR_ALREADY_EXISTS) {
                result = destFile.isDir() ? FileOpResult::DESTINATION_DIR_EXISTS
                                          : FileOpResult::DESTINATION_FILE_EXISTS;
            } else if (moveError == ERROR_PATH_NOT_FOUND) {
                const QFileInfo destDir(request.destDirPath);
                result = !destDir.exists() ? FileOpResult::DESTINATION_DOES_NOT_EXIST
                                           : FileOpResult::OTHER_ERROR;
            } else if (moveError == ERROR_ACCESS_DENIED) {
                const QFileInfo destDir(request.destDirPath);
                if (!destDir.exists()) {
                    result = FileOpResult::DESTINATION_DOES_NOT_EXIST;
                } else if (destFile.exists() && destFile.isDir()) {
                    result = FileOpResult::DESTINATION_DIR_EXISTS;
                } else if (destFile.exists()) {
                    result = FileOpResult::DESTINATION_FILE_EXISTS;
                } else if (!destDir.isWritable()) {
                    result = FileOpResult::DESTINATION_NOT_WRITABLE;
                } else if (!srcFile.isWritable()) {
                    result = FileOpResult::SOURCE_NOT_WRITABLE;
                } else {
                    result = FileOpResult::OTHER_ERROR;
                }
            } else if (isTransientLockError(moveError)) {
                result = FileOpResult::FILE_IN_USE;
            } else {
                result = FileOpResult::OTHER_ERROR;
            }
            return;
        }

        // Cross-volume fallback: re-validate destination directory before
        // checking the destination entry and copying.
        if (request.destDirValidated && !validateDestDir())
            return;
    }

    QFileInfo destFile(destFilePath);
    const bool destExists = destFile.exists();
    if (destExists) {
        if (destFile.isDir()) {
            result = FileOpResult::DESTINATION_DIR_EXISTS;
            return;
        }
        if (!request.force) {
            if (!request.isMove && !destFile.isWritable()) {
                result = FileOpResult::DESTINATION_NOT_WRITABLE;
                return;
            }
            result = FileOpResult::DESTINATION_FILE_EXISTS;
            return;
        }
    }

    if (request.isMove && request.force) {
        const QString srcAbsPath = srcFile.absoluteFilePath();
        const QString dstAbsPath = destFile.absoluteFilePath();
        const std::wstring nativeSrc = extendedNativePath(srcAbsPath, true);
        const std::wstring nativeDst = extendedNativePath(dstAbsPath, true);
        bool destWasReadOnly = false;
        if (destExists) {
            if (!clearReadOnlyAttribute(nativeDst, destWasReadOnly)) {
                const DWORD attrError = GetLastError();
                setFormattedWindowsError(QObject::tr("Failed to clear read-only attribute"),
                                         dstAbsPath, attrError);
                qWarning() << "FileOperations - Failed to clear read-only attribute for"
                           << dstAbsPath << "Windows error:" << attrError;
                result = FileOpResult::DESTINATION_NOT_WRITABLE;
                return;
            }
        }

        // Deliberately omit MOVEFILE_COPY_ALLOWED so cross-volume moves fail
        // immediately with ERROR_NOT_SAME_DEVICE and fall back to copy + remove.
        const DWORD moveFlags = kAtomicMoveFlags | MOVEFILE_REPLACE_EXISTING;

        DWORD moveError = ERROR_SUCCESS;
        for (size_t attempt = 0; attempt <= kTransientLockRetryDelaysMs.size(); ++attempt) {
            if (MoveFileExW(nativeSrc.c_str(), nativeDst.c_str(), moveFlags)) {
                g_lastErrorMsg.clear();
                result = FileOpResult::SUCCESS;
                return;
            }
            moveError = GetLastError();
            if (moveError == ERROR_NOT_SAME_DEVICE ||
                !isTransientLockError(moveError) ||
                attempt == kTransientLockRetryDelaysMs.size()) {
                break;
            }
            Sleep(kTransientLockRetryDelaysMs[attempt]);
        }

        if (moveError != ERROR_NOT_SAME_DEVICE) {
            if (destWasReadOnly)
                restoreReadOnlyAttribute(nativeDst);
            setFormattedWindowsError(
                QObject::tr("Move failed"),
                QStringLiteral("%1 -> %2").arg(srcAbsPath, dstAbsPath),
                moveError);
            qWarning() << "FileOperations - MoveFileExW failed for"
                       << srcAbsPath << "to"
                       << dstAbsPath << "Windows error:" << moveError;
            if (moveError == ERROR_FILE_EXISTS || moveError == ERROR_ALREADY_EXISTS) {
                result = FileOpResult::DESTINATION_FILE_EXISTS;
            } else if (moveError == ERROR_ACCESS_DENIED) {
                const QFileInfo destDir(request.destDirPath);
                if (!destDir.exists()) {
                    result = FileOpResult::DESTINATION_DOES_NOT_EXIST;
                } else if (!destDir.isWritable()) {
                    result = FileOpResult::DESTINATION_NOT_WRITABLE;
                } else if (!srcFile.isWritable()) {
                    result = FileOpResult::SOURCE_NOT_WRITABLE;
                } else if (destExists && !destFile.isWritable()) {
                    result = FileOpResult::DESTINATION_NOT_WRITABLE;
                } else {
                    result = FileOpResult::OTHER_ERROR;
                }
            } else if (isTransientLockError(moveError)) {
                result = FileOpResult::FILE_IN_USE;
            } else {
                result = FileOpResult::OTHER_ERROR;
            }
            return;
        }
    }

    QString tmpPath;
    bool exists = false;
    if (destExists) {
        if (!request.isMove && !destFile.isWritable()) {
            result = FileOpResult::DESTINATION_NOT_WRITABLE;
            return;
        }
        tmpPath = destFile.absoluteFilePath() + "_" + generateHash(destFile.absoluteFilePath());
        QFile::remove(tmpPath);
        QFile::rename(destFile.absoluteFilePath(), tmpPath);
        exists = true;
    }

    const auto srcModTime = srcFile.lastModified();
    const auto srcReadTime = srcFile.lastRead();
    QFile sourceCopy(srcFile.absoluteFilePath());
    if (sourceCopy.copy(destFile.absoluteFilePath())) {
        if (request.isMove) {
            FileOpResult removeResult;
            removeFile(srcFile.absoluteFilePath(), removeResult);
            if (removeResult != FileOpResult::SUCCESS) {
                const QString removeErrorMsg = g_lastErrorMsg;
                result = FileOpResult::SOURCE_NOT_WRITABLE;
                if (QFile::remove(destFile.absoluteFilePath()))
                    result = removeResult;
                if (!removeErrorMsg.isEmpty())
                    g_lastErrorMsg = removeErrorMsg;
                if (exists)
                    QFile::rename(tmpPath, destFile.absoluteFilePath());
                return;
            }
        }
        g_lastErrorMsg.clear();
        result = FileOpResult::SUCCESS;
        QFile dstF(destFile.absoluteFilePath());
        (void)dstF.open(QIODevice::ReadWrite);
        dstF.setFileTime(srcModTime, QFileDevice::FileModificationTime);
        dstF.setFileTime(srcReadTime, QFileDevice::FileAccessTime);
        dstF.close();
        if (exists)
            QFile::remove(tmpPath);
        return;
    }

    const QString copyErrorText = sourceCopy.errorString();
    g_lastErrorMsg = QObject::tr("Copy failed (%1 -> %2): %3")
                         .arg(srcFile.absoluteFilePath(),
                              destFile.absoluteFilePath(),
                              copyErrorText);
    qWarning() << "FileOperations - QFile::copy failed for"
               << srcFile.absoluteFilePath() << "to"
               << destFile.absoluteFilePath() << "Error:" << copyErrorText;
    result = FileOpResult::OTHER_ERROR;
    if (exists)
        QFile::rename(tmpPath, destFile.absoluteFilePath());
}

bool FileOperations::targetExistsInDir(const QString &destDirPath, const QString &fileName) {
    if (destDirPath.isEmpty() || fileName.isEmpty())
        return false;
    const QFileInfo candidate(QDir(destDirPath).filePath(fileName));
    return candidate.exists() || candidate.isSymLink();
}

QString FileOperations::uniqueTargetFileName(const QString &destDirPath,
                                              const QString &fileName,
                                              TargetEntryKind kind) {
    return uniqueFileNameWithCheck(
        fileName,
        [&destDirPath](const QString &candidate) {
            return targetExistsInDir(destDirPath, candidate);
        },
        kind);
}

void FileOperations::rename(const QString &srcFilePath, const QString &newName, bool force, FileOpResult &result) {
    QFileInfo srcFile(srcFilePath);

    QString tmpPath;
    // error checks
    if(!srcFile.exists()) {
        result = FileOpResult::SOURCE_DOES_NOT_EXIST;
        return;
    }
    if (isDriveRootPath(srcFilePath)) {
        g_lastErrorMsg = QObject::tr("Cannot rename a drive root directory.");
        result = FileOpResult::OTHER_ERROR;
        return;
    }
    if(!srcFile.isDir() && !srcFile.isWritable()) {
        result = FileOpResult::SOURCE_NOT_WRITABLE;
        return;
    }
    if(newName.isEmpty() || newName == srcFile.fileName()) {
        result = FileOpResult::NOTHING_TO_DO;
        return;
    }
    if (validateFileName(newName) != FileNameValidationError::None) {
        result = FileOpResult::OTHER_ERROR;
        return;
    }
    QString newFilePath = srcFile.absolutePath() + "/" + newName;
    QFileInfo destFile(newFilePath);
    if (destFile.absolutePath() != srcFile.absolutePath()) {
        result = FileOpResult::OTHER_ERROR;
        return;
    }
    if(destFile.exists()) {
        if(!destFile.isWritable())
            result = FileOpResult::DESTINATION_NOT_WRITABLE;
        if(destFile.isDir()) {
            result = FileOpResult::DESTINATION_DIR_EXISTS;
            return;
        }
        if(!force) {
            result = FileOpResult::DESTINATION_FILE_EXISTS;
            return;
        }
        tmpPath = newFilePath + "_" + generateHash(newFilePath);
        QFile::remove(tmpPath);
        // move dest file
        QFile::rename(newFilePath, tmpPath);
    }
    bool renameSuccess = false;
    if(srcFile.isDir()) {
        renameSuccess = QDir().rename(srcFile.filePath(), newFilePath);
    } else {
        renameSuccess = QFile::rename(srcFile.filePath(), newFilePath);
    }

    if(renameSuccess) {
        g_lastErrorMsg.clear();
        result = FileOpResult::SUCCESS;
        if(QFile::exists(tmpPath))
            QFile::remove(tmpPath);
    } else {
        DWORD err = GetLastError();
        wchar_t buf[512];
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                       buf, (sizeof(buf) / sizeof(wchar_t)), NULL);
        g_lastErrorMsg = QObject::tr("Rename failed: %1 (Error %2)").arg(QString::fromWCharArray(buf).trimmed()).arg(err);
        result = FileOpResult::OTHER_ERROR;
        // restore dest file
        QFile::rename(tmpPath, newFilePath);
    }
}

void FileOperations::moveToTrash(const QString &filePath, FileOpResult &result,
                                 QString *pathInTrash) {
    if (pathInTrash)
        pathInTrash->clear();
    QFileInfo file(filePath);
    if(!file.exists()) {
        result = FileOpResult::SOURCE_DOES_NOT_EXIST;
    } else if (isDriveRootPath(filePath)) {
        g_lastErrorMsg = QObject::tr("Cannot move a drive root directory to trash.");
        result = FileOpResult::OTHER_ERROR;
    } else if(!file.isDir() && !file.isWritable()) {
        result = FileOpResult::SOURCE_NOT_WRITABLE;
    } else {
        if(moveToTrashImpl(filePath, pathInTrash))
            result = FileOpResult::SUCCESS;
        else
            result = FileOpResult::OTHER_ERROR;
    }
    return;
}

bool FileOperations::moveToTrashImpl(const QString &filePath, QString *pathInTrash) {
    return QFile::moveToTrash(filePath, pathInTrash);
}

ImageSaveResult FileOperations::copyFileAtomically(const QString &sourcePath,
                                                   const QString &destPath) {
    if (destPath.isEmpty()) {
        qWarning() << "FileOperations::copyFileAtomically() - Destination path is empty.";
        return {ImageSaveError::InvalidDestinationPath};
    }

    QFile sourceFile(sourcePath);
    if (!sourceFile.open(QIODevice::ReadOnly)) {
        qWarning() << "FileOperations::copyFileAtomically() - Could not open source file:"
                   << sourcePath << sourceFile.errorString();
        return {ImageSaveError::SourceUnavailable};
    }

    AtomicFileTransaction transaction(AtomicFileRequest{destPath});
    if (!transaction.creationResult().succeeded())
        return transaction.creationResult();

    ImageSaveError stagingError = ImageSaveError::None;
    {
        // Keep the writer scoped so its native handle is released before the
        // transaction attempts MoveFileExW/ReplaceFileW or cleanup.
        QFile temporaryFile(transaction.temporaryPath());
        if (!temporaryFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qWarning() << "FileOperations::copyFileAtomically() - Could not open staged file:"
                       << transaction.temporaryPath() << temporaryFile.errorString();
            stagingError = ImageSaveError::TemporaryFileCreationFailed;
        }

        QByteArray buffer;
        buffer.resize(kFileCopyBufferSizeBytes);
        while (stagingError == ImageSaveError::None && !sourceFile.atEnd()) {
            const qint64 bytesRead = sourceFile.read(buffer.data(), buffer.size());
            if (bytesRead < 0) {
                qWarning() << "FileOperations::copyFileAtomically() - Could not read source file:"
                           << sourcePath << sourceFile.errorString();
                stagingError = ImageSaveError::FileCopyFailed;
                break;
            }

            qint64 bytesWritten = 0;
            while (bytesWritten < bytesRead) {
                const qint64 writeResult =
                    temporaryFile.write(buffer.constData() + bytesWritten,
                                        bytesRead - bytesWritten);
                if (writeResult <= 0) {
                    qWarning() << "FileOperations::copyFileAtomically() - Could not write temporary file:"
                               << transaction.temporaryPath()
                               << temporaryFile.errorString();
                    stagingError = ImageSaveError::FileCopyFailed;
                    break;
                }
                bytesWritten += writeResult;
            }
        }

        if (stagingError == ImageSaveError::None && !temporaryFile.flush()) {
            qWarning() << "FileOperations::copyFileAtomically() - Failed to flush temporary file:"
                       << transaction.temporaryPath() << temporaryFile.errorString();
            stagingError = ImageSaveError::TemporaryFileFlushFailed;
        }
    } // temporaryFile is destroyed here, releasing its native handle.

    if (stagingError != ImageSaveError::None)
        return finalizeStagedWriteFailure(transaction, stagingError);

    return transaction.commit();
}

ImageSaveResult FileOperations::saveImage(const QImage &image,
                                          const QString &destPath,
                                          int quality) {
    if (image.isNull()) {
        qWarning() << "FileOperations::saveImage() - Source image is null.";
        return {ImageSaveError::InvalidSourceImage};
    }
    if (destPath.isEmpty()) {
        qWarning() << "FileOperations::saveImage() - Destination path is empty.";
        return {ImageSaveError::InvalidDestinationPath};
    }

    const QByteArray imageFormat = QFileInfo(destPath).suffix().toLatin1();
    AtomicFileTransaction transaction(AtomicFileRequest{destPath});
    if (!transaction.creationResult().succeeded())
        return transaction.creationResult();

    ImageSaveError stagingError = ImageSaveError::None;
    {
        QFile temporaryFile(transaction.temporaryPath());
        if (!temporaryFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qWarning() << "FileOperations::saveImage() - Could not open staged file:"
                       << transaction.temporaryPath() << temporaryFile.errorString();
            stagingError = ImageSaveError::TemporaryFileCreationFailed;
        }

        if (stagingError == ImageSaveError::None
            && !image.save(&temporaryFile, imageFormat.constData(), quality)) {
            qWarning() << "FileOperations::saveImage() - Failed to encode image in temporary file:"
                       << transaction.temporaryPath();
            stagingError = ImageSaveError::ImageEncodingFailed;
        }

        if (stagingError == ImageSaveError::None && !temporaryFile.flush()) {
            qWarning() << "FileOperations::saveImage() - Failed to flush temporary file:"
                       << transaction.temporaryPath() << temporaryFile.errorString();
            stagingError = ImageSaveError::TemporaryFileFlushFailed;
        }
    } // temporaryFile is destroyed here, releasing its native handle.

    if (stagingError != ImageSaveError::None)
        return finalizeStagedWriteFailure(transaction, stagingError);

    return transaction.commit();
}

// Any consumer that reacts to raw filesystem events (namely DirectoryManager's
// DirectoryWatcher handlers) needs to recognize and ignore the temp/backup
// files this class creates during an atomic save - they are internal staging
// or recovery artifacts, and the caller of saveImage()/copyFileAtomically()
// already pushes the real, user-facing update (DirectoryModel::saveFile()
// calls updateFileEntry()/emits fileModified() directly once the save
// succeeds).
bool FileOperations::isInternalArtifact(const QString &fileName) {
    return fileName.contains(kTemporaryFileMarker) || fileName.contains(kBackupFileMarker);
}
