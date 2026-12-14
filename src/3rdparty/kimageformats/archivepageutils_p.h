/*
    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#pragma once

#include <QByteArray>
#include <QCollator>
#include <QString>
#include <QStringList>
#include <QtTypes>
#include <algorithm>

namespace WynpixArchiveUtils {

constexpr quint64 kBytesPerMebibyte = 1024ULL * 1024ULL;
constexpr quint64 kMaximumPageSourceBytes = 256ULL * kBytesPerMebibyte;

// Map an archive entry path to a canonical lowercase image format hint,
// or an empty QByteArray when the extension is not a supported page image.
inline QByteArray pageFormat(const QString &path)
{
    const qsizetype lastSlash = std::max(path.lastIndexOf(u'/'), path.lastIndexOf(u'\\'));
    const qsizetype dot = path.lastIndexOf(u'.');
    if (dot < 0 || dot < lastSlash)
        return {};

    const QByteArray suffix = path.mid(dot + 1).toLower().toLatin1();
    static const QByteArray kSupportedFormats[] = {
        "jpg", "jpeg", "png", "webp", "avif", "jxl",
        "heic", "heif", "bmp", "gif", "tif", "tiff", "qoi"
    };
    for (const QByteArray &supported : kSupportedFormats) {
        if (suffix == supported) {
            if (suffix == "tif")
                return QByteArrayLiteral("tiff");
            return suffix;
        }
    }
    return {};
}

// Reject path components that indicate junk, hidden, or traversal entries.
inline bool isHiddenOrJunkPath(QString path)
{
    path.replace(u'\\', u'/');
    if (path.startsWith(u'/'))
        return true;

    const QStringList components = path.split(u'/', Qt::SkipEmptyParts);
    if (components.isEmpty())
        return true;

    for (const QString &component : components) {
        if (component == u".." || component.startsWith(u'.')
            || component.compare(u"__MACOSX", Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

// Natural-order comparator matching all archive image plugins.
inline bool naturalPathLessThan(const QString &left, const QString &right)
{
    static thread_local QCollator collator = [] {
        QCollator value;
        value.setNumericMode(true);
        value.setCaseSensitivity(Qt::CaseInsensitive);
        return value;
    }();

    const int comparison = collator.compare(left, right);
    if (comparison != 0)
        return comparison < 0;
    return QString::compare(left, right, Qt::CaseSensitive) < 0;
}

} // namespace WynpixArchiveUtils
