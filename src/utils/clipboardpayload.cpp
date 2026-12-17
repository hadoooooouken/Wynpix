#include "utils/clipboardpayload.h"

#include <QByteArray>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QMimeData>
#include <QSet>
#include <QUrl>
#include <QtEndian>

namespace {
using namespace Qt::StringLiterals;

constexpr auto kWinPreferredDropEffectFormat =
    "application/x-qt-windows-mime;value=\"Preferred DropEffect\""_L1;
constexpr auto kPreferredDropEffectFormat = "Preferred DropEffect"_L1;
constexpr quint32 kDropEffectCopy = 1;
constexpr quint32 kDropEffectMove = 2;
} // namespace

ClipboardInspection inspectClipboardMimeData(const QMimeData *mimeData) {
    if (!mimeData)
        return {};

    ClipboardInspection result;
    if (mimeData->hasUrls()) {
        QSet<QString> seenPaths;
        for (const QUrl &url : mimeData->urls()) {
            const QString localPath = url.toLocalFile();
            if (localPath.isEmpty())
                continue;

            const QString cleanPath = QDir::cleanPath(localPath);
            if (!QFileInfo::exists(cleanPath))
                continue;

            const QString dedupeKey = cleanPath.toLower();
            if (seenPaths.contains(dedupeKey))
                continue;

            seenPaths.insert(dedupeKey);
            result.localPaths.append(cleanPath);
        }
    }
    result.hasLocalFiles = !result.localPaths.isEmpty();

    const QByteArray sourcePathData = mimeData->data(kWynpixSourcePathMimeType);
    if (!sourcePathData.isEmpty()) {
        const QString sourcePath = QDir::cleanPath(QString::fromUtf8(sourcePathData));
        const QFileInfo sourceInfo(sourcePath);
        if (sourceInfo.exists() && sourceInfo.isFile()) {
            result.hasSourceFile = true;
            result.sourcePath = sourceInfo.absoluteFilePath();
        }
    }

    QByteArray effectData = mimeData->data(kWinPreferredDropEffectFormat);
    if (effectData.isEmpty())
        effectData = mimeData->data(kPreferredDropEffectFormat);
    if (effectData.size() >= static_cast<qsizetype>(sizeof(quint32))) {
        const quint32 effect = qFromLittleEndian<quint32>(
            reinterpret_cast<const uchar *>(effectData.constData()));
        if ((effect & kDropEffectMove) != 0 && (effect & kDropEffectCopy) == 0)
            result.dropEffect = ClipboardDropEffect::Move;
    }

    result.hasImage = mimeData->hasImage();
    return result;
}

void attachClipboardDropEffect(QMimeData &mimeData, ClipboardDropEffect effect) {
    const quint32 value =
        effect == ClipboardDropEffect::Move ? kDropEffectMove : kDropEffectCopy;
    QByteArray effectData(static_cast<qsizetype>(sizeof(quint32)), '\0');
    qToLittleEndian<quint32>(value, reinterpret_cast<uchar *>(effectData.data()));
    mimeData.setData(kWinPreferredDropEffectFormat, effectData);
}

bool canPasteFromClipboard(const QClipboard *clipboard) {
    return clipboard && inspectClipboardMimeData(clipboard->mimeData()).canPaste();
}
