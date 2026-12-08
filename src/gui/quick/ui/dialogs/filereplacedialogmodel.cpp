#include "filereplacedialogmodel.h"

#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QStringList>

#include "utils/filenamevalidation.h"

using namespace Qt::StringLiterals;

namespace {
FileReplaceDialogModel::Collision collisionFor(FileReplaceMode mode) {
    using Collision = FileReplaceDialogModel::Collision;
    switch (mode) {
    case DIR_TO_DIR:
        return Collision::DirectoryOverDirectory;
    case FILE_TO_DIR:
        return Collision::FileOverDirectory;
    case DIR_TO_FILE:
        return Collision::DirectoryOverFile;
    case FILE_TO_FILE:
        break;
    }
    return Collision::FileOverFile;
}

FileReplaceDecision cancelledDecision() {
    return {.action = FileReplaceAction::Cancel};
}
constexpr QChar kExtensionSeparator = u'.';

QString displayPath(const QString &path) {
    return QDir::toNativeSeparators(QDir::cleanPath(path));
}

QString formatItemSummary(const std::optional<FileReplaceItemInfo> &info) {
    if (!info)
        return {};
    QStringList parts;
    const QLocale locale = QLocale::system();
    if (info->isImage && info->dimensions.isValid()) {
        parts << u"%1 \u00D7 %2"_s.arg(info->dimensions.width())
                     .arg(info->dimensions.height());
    }
    if (info->sizeBytes >= 0)
        parts << locale.formattedDataSize(info->sizeBytes);
    if (info->modified.isValid())
        parts << locale.toString(info->modified, QLocale::ShortFormat);
    return parts.join(u" \u2022 "_s);
}
} // namespace

FileReplaceDialogModel::FileReplaceDialogModel(QObject *parent) : DialogSession(parent) {}

FileReplaceDialogModel::Collision FileReplaceDialogModel::collision() const {
    return collisionFor(mRequest.mode);
}

QString FileReplaceDialogModel::source() const {
    return displayPath(mRequest.sourcePath);
}

QString FileReplaceDialogModel::destination() const {
    return displayPath(mRequest.targetPath);
}

QUrl FileReplaceDialogModel::sourceUrl() const {
    return mRequest.sourcePath.isEmpty() ? QUrl() : QUrl::fromLocalFile(mRequest.sourcePath);
}

QUrl FileReplaceDialogModel::destinationUrl() const {
    return mRequest.targetPath.isEmpty() ? QUrl() : QUrl::fromLocalFile(mRequest.targetPath);
}

bool FileReplaceDialogModel::sourceIsImage() const {
    return mRequest.sourceInfo && mRequest.sourceInfo->isImage;
}

bool FileReplaceDialogModel::destinationIsImage() const {
    return mRequest.targetInfo && mRequest.targetInfo->isImage;
}

QString FileReplaceDialogModel::sourceSummary() const {
    return formatItemSummary(mRequest.sourceInfo);
}

QString FileReplaceDialogModel::destinationSummary() const {
    return formatItemSummary(mRequest.targetInfo);
}

bool FileReplaceDialogModel::hasComparison() const {
    return mRequest.mode == FILE_TO_FILE &&
           (mRequest.sourceInfo.has_value() || mRequest.targetInfo.has_value());
}

bool FileReplaceDialogModel::isMultiple() const {
    return mRequest.multiple;
}

bool FileReplaceDialogModel::canKeepBoth() const {
    return mRequest.mode != DIR_TO_DIR;
}

bool FileReplaceDialogModel::canRename() const {
    return mRequest.mode != DIR_TO_DIR;
}

QString FileReplaceDialogModel::suggestedName() const {
    if (!mRequest.suggestedFileName.isEmpty())
        return mRequest.suggestedFileName;
    return QFileInfo(mRequest.sourcePath).fileName();
}

int FileReplaceDialogModel::renameSelectionEnd() const {
    const QString name = suggestedName();
    if (mRequest.mode == DIR_TO_FILE)
        return static_cast<int>(name.size());
    const qsizetype end = name.lastIndexOf(kExtensionSeparator);
    return static_cast<int>(end <= 0 ? name.size() : end);
}

QString FileReplaceDialogModel::renameText() const {
    return mRenameText;
}

QString FileReplaceDialogModel::renameError() const {
    return mRenameError;
}

bool FileReplaceDialogModel::canAcceptRename() const {
    return canRename() && !mRenameText.isEmpty() && mRenameError.isEmpty();
}

FileReplaceDecision FileReplaceDialogModel::result() const {
    return mResult;
}

bool FileReplaceDialogModel::start(const FileReplaceRequest &request) {
    if (!canStart("file replace"))
        return false;
    mResult = cancelledDecision();
    mRequest = request;
    mRenameText = suggestedName();
    mRenameError = validateCandidateName(mRenameText);
    emit requestChanged();
    emit renameStateChanged();
    open();
    return true;
}

void FileReplaceDialogModel::setRenameText(const QString &text) {
    const QString error = validateCandidateName(text);
    if (mRenameText == text && mRenameError == error)
        return;
    mRenameText = text;
    mRenameError = error;
    emit renameStateChanged();
}

void FileReplaceDialogModel::keepBoth(bool applyToAll) {
    if (!canKeepBoth())
        return;
    finish({.action = FileReplaceAction::KeepBoth,
            .applyToAll = mRequest.multiple && applyToAll});
}

void FileReplaceDialogModel::replace(bool applyToAll) {
    finish({.action = FileReplaceAction::Replace,
            .applyToAll = mRequest.multiple && applyToAll});
}

void FileReplaceDialogModel::skip(bool applyToAll) {
    finish({.action = FileReplaceAction::Skip,
            .applyToAll = mRequest.multiple && applyToAll});
}

void FileReplaceDialogModel::renameTo(const QString &newName) {
    if (!canRename())
        return;
    const QString error = validateCandidateName(newName);
    if (!error.isEmpty()) {
        if (mRenameText != newName || mRenameError != error) {
            mRenameText = newName;
            mRenameError = error;
            emit renameStateChanged();
        }
        return;
    }
    finish({.action = FileReplaceAction::Rename,
            .applyToAll = false,
            .customFileName = newName});
}

void FileReplaceDialogModel::cancel() {
    finish(cancelledDecision());
}

void FileReplaceDialogModel::dismiss() {
    finish(cancelledDecision());
}

QString FileReplaceDialogModel::validateCandidateName(const QString &candidate) const {
    const FileNameValidationError err = validateFileName(candidate);
    if (err != FileNameValidationError::None)
        return describeFileNameError(err);
    if (mRequest.targetNameExists && mRequest.targetNameExists(candidate))
        return tr("A file or folder with this name already exists.");
    return {};
}

void FileReplaceDialogModel::finish(FileReplaceDecision decision) {
    if (!isOpen())
        return;
    mResult = decision;
    conclude();
}
