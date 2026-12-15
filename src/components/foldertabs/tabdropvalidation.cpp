#include "tabdropvalidation.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace {
[[nodiscard]] bool isDirectoryEntry(const QFileInfo &info) {
    if (info.isDir())
        return true;
    return info.isSymLink() && QFileInfo(info.symLinkTarget()).isDir();
}

[[nodiscard]] QString normalizedCanonicalKey(const QFileInfo &info) {
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QString() : tabPathKey(canonical);
}

[[nodiscard]] bool isSameOrAncestorPath(const QString &sourceKey, bool sourceIsDir,
                                        const QString &destKey) {
    if (sourceKey.isEmpty() || destKey.isEmpty())
        return false;
    if (sourceKey == destKey)
        return true;
    if (!sourceIsDir)
        return false;
    const QString prefix = sourceKey.endsWith(u'/') ? sourceKey : (sourceKey + u'/');
    return destKey.startsWith(prefix);
}
} // namespace

TabDropValidationResult validateTabDrop(const TabState &targetTab,
                                        const QList<QUrl> &urls) {
    if (targetTab.hasError || urls.isEmpty())
        return {};

    const QString destDir = normalizeTabPath(targetTab.path);
    if (destDir.isEmpty())
        return {};

    const QFileInfo destInfo(destDir);
    if (!destInfo.exists() || !isDirectoryEntry(destInfo))
        return {};

    const QString destKey = tabPathKey(destDir);
    const QString destCanonicalKey = normalizedCanonicalKey(destInfo);

    QStringList transferPaths;
    transferPaths.reserve(urls.size());
    QSet<QString> seenSourceKeys;

    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            return {};

        const QString cleanSrc = normalizeTabPath(url.toLocalFile());
        if (cleanSrc.isEmpty())
            return {};

        const QFileInfo srcInfo(cleanSrc);
        if (!srcInfo.exists())
            return {};

        const QString srcKey = tabPathKey(cleanSrc);
        const bool srcIsDir = isDirectoryEntry(srcInfo);
        if (isSameOrAncestorPath(srcKey, srcIsDir, destKey))
            return {};

        const QString srcCanonicalKey = normalizedCanonicalKey(srcInfo);
        if (!srcCanonicalKey.isEmpty() && !destCanonicalKey.isEmpty() &&
            isSameOrAncestorPath(srcCanonicalKey, srcIsDir, destCanonicalKey)) {
            return {};
        }

        if (srcInfo.isRoot())
            return {};

        const QString parentPath = srcInfo.absolutePath();
        const QString parentKey = tabPathKey(parentPath);
        if (parentKey == destKey)
            continue;

        const QString parentCanonicalKey = normalizedCanonicalKey(QFileInfo(parentPath));
        if (!parentCanonicalKey.isEmpty() && !destCanonicalKey.isEmpty() &&
            parentCanonicalKey == destCanonicalKey) {
            continue;
        }

        if (!seenSourceKeys.contains(srcKey)) {
            seenSourceKeys.insert(srcKey);
            transferPaths.append(cleanSrc);
        }
    }

    if (transferPaths.isEmpty())
        return {};

    return TabDropValidationResult{
        .valid = true,
        .destinationDir = destDir,
        .transferPaths = std::move(transferPaths),
    };
}

StripDropValidationResult validateStripFolderDrop(const QList<QUrl> &urls) {
    if (urls.isEmpty())
        return {};

    QStringList folderPaths;
    folderPaths.reserve(urls.size());
    QSet<QString> seenKeys;

    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            return {};

        const QString cleanPath = normalizeTabPath(url.toLocalFile());
        if (cleanPath.isEmpty())
            return {};

        const QFileInfo info(cleanPath);
        if (!info.exists() || !isDirectoryEntry(info))
            return {};

        const QString key = tabPathKey(cleanPath);
        if (!seenKeys.contains(key)) {
            seenKeys.insert(key);
            folderPaths.append(cleanPath);
        }
    }

    if (folderPaths.isEmpty())
        return {};

    return StripDropValidationResult{
        .valid = true,
        .folderPaths = std::move(folderPaths),
    };
}

ResolvedTabDropAction resolveTabDropAction(FolderDropAction configuredAction,
                                           Qt::KeyboardModifiers modifiers) {
    const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    if (ctrl && !shift)
        return ResolvedTabDropAction::Copy;
    if (shift && !ctrl)
        return ResolvedTabDropAction::Move;

    switch (configuredAction) {
    case DROP_COPY:
        return ResolvedTabDropAction::Copy;
    case DROP_MOVE:
        return ResolvedTabDropAction::Move;
    case DROP_ASK:
        return ResolvedTabDropAction::Ask;
    }
    return ResolvedTabDropAction::Ask;
}
