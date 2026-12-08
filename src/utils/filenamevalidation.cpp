#include "filenamevalidation.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include <array>
#include <limits>

using namespace Qt::StringLiterals;

namespace {
constexpr ushort kMinPrintableAscii = 0x20;
constexpr quint64 kInitialCopyIndex = 2;
constexpr quint64 kMaxUniqueAttempts = 1000000;
constexpr QStringView kForbiddenChars = u"\\/:*?\"<>|";

constexpr std::array<QStringView, 22> kReservedDeviceNames = {
    u"CON",  u"PRN",  u"AUX",  u"NUL",
    u"COM1", u"COM2", u"COM3", u"COM4", u"COM5", u"COM6", u"COM7", u"COM8", u"COM9",
    u"LPT1", u"LPT2", u"LPT3", u"LPT4", u"LPT5", u"LPT6", u"LPT7", u"LPT8", u"LPT9",
};

bool isReservedWindowsDeviceName(const QString &fileName) {
    const qsizetype firstDot = fileName.indexOf(u'.');
    const QString stem = (firstDot < 0 ? fileName : fileName.left(firstDot)).toUpper();
    for (const QStringView reserved : kReservedDeviceNames) {
        if (stem == reserved)
            return true;
    }
    return false;
}

void splitBaseAndExtension(const QString &fileName, TargetEntryKind kind,
                           QString &base, QString &extWithDot) {
    if (kind == TargetEntryKind::Directory) {
        base = fileName;
        extWithDot.clear();
        return;
    }
    const qsizetype lastDot = fileName.lastIndexOf(u'.');
    if (lastDot > 0) {
        base = fileName.left(lastDot);
        extWithDot = fileName.mid(lastDot);
    } else {
        base = fileName;
        extWithDot.clear();
    }
}
} // namespace

FileNameValidationError validateFileName(const QString &fileName) {
    if (fileName.isEmpty())
        return FileNameValidationError::Empty;

    if (fileName == u"."_s || fileName == u".."_s)
        return FileNameValidationError::InvalidCharacters;

    for (const QChar ch : fileName) {
        if (ch.unicode() < kMinPrintableAscii || kForbiddenChars.contains(ch))
            return FileNameValidationError::InvalidCharacters;
    }

    if (fileName.endsWith(u' ') || fileName.endsWith(u'.'))
        return FileNameValidationError::TrailingDotOrSpace;

    if (isReservedWindowsDeviceName(fileName))
        return FileNameValidationError::ReservedDeviceName;

    return FileNameValidationError::None;
}

QString describeFileNameError(FileNameValidationError error) {
    switch (error) {
    case FileNameValidationError::None:
        return {};
    case FileNameValidationError::Empty:
        return QCoreApplication::translate("FileNameValidation", "Enter a file name.");
    case FileNameValidationError::InvalidCharacters:
        return QCoreApplication::translate(
            "FileNameValidation",
            "Name cannot contain \\ / : * ? \" < > | or control characters.");
    case FileNameValidationError::TrailingDotOrSpace:
        return QCoreApplication::translate(
            "FileNameValidation", "Name cannot end with a space or a period.");
    case FileNameValidationError::ReservedDeviceName:
        return QCoreApplication::translate(
            "FileNameValidation", "This name is reserved by Windows.");
    }
    return {};
}

QString normalizedDirectoryPath(const QString &dirPath) {
    if (dirPath.isEmpty())
        return {};
    const QFileInfo info(dirPath);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty())
        return QDir::cleanPath(canonical);
    return QDir::cleanPath(info.absoluteFilePath());
}

bool isSameDirectoryPath(const QString &leftDirPath, const QString &rightDirPath) {
    return normalizedDirectoryPath(leftDirPath)
               .compare(normalizedDirectoryPath(rightDirPath), Qt::CaseInsensitive) == 0;
}

bool isSameFilePath(const QString &leftFilePath, const QString &rightFilePath) {
    const QFileInfo left(QDir::cleanPath(leftFilePath));
    const QFileInfo right(QDir::cleanPath(rightFilePath));
    if (left.fileName().isEmpty() || right.fileName().isEmpty())
        return false;
    return isSameDirectoryPath(left.absolutePath(), right.absolutePath()) &&
           left.fileName().compare(right.fileName(), Qt::CaseInsensitive) == 0;
}

QString uniqueFileNameWithCheck(
    const QString &fileName,
    const std::function<bool(const QString &candidate)> &exists,
    TargetEntryKind kind) {
    if (fileName.isEmpty() || !exists || !exists(fileName))
        return fileName;

    QString base;
    QString extWithDot;
    splitBaseAndExtension(fileName, kind, base, extWithDot);

    static const QRegularExpression kCopySuffixPattern(u"^(.*) \\((\\d+)\\)$"_s);
    const QRegularExpressionMatch match = kCopySuffixPattern.match(base);

    QString stem = base;
    quint64 nextIndex = kInitialCopyIndex;
    if (match.hasMatch()) {
        bool ok = false;
        const quint64 parsed = match.captured(2).toULongLong(&ok);
        if (ok && parsed > 0 && parsed < std::numeric_limits<quint64>::max()) {
            stem = match.captured(1);
            nextIndex = parsed + 1;
        }
    }

    for (quint64 attempt = 0; attempt < kMaxUniqueAttempts; ++attempt) {
        const QString candidate = u"%1 (%2)%3"_s.arg(stem).arg(nextIndex).arg(extWithDot);
        if (!exists(candidate))
            return candidate;
        if (nextIndex == std::numeric_limits<quint64>::max())
            break;
        ++nextIndex;
    }
    return fileName;
}
