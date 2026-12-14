#include "tabstate.h"

#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {
using namespace Qt::StringLiterals;

constexpr int kSessionVersion = 1;
constexpr auto kVersionKey = "version"_L1;
constexpr auto kActiveIndexKey = "activeIndex"_L1;
constexpr auto kTabsKey = "tabs"_L1;
constexpr auto kPathKey = "path"_L1;
constexpr auto kSortingModeKey = "sortingMode"_L1;
constexpr auto kFolderSortingModeKey = "folderSortingMode"_L1;
constexpr auto kIconSizeKey = "iconSize"_L1;
constexpr auto kMasonryEnabledKey = "masonryEnabled"_L1;
constexpr auto kFormatFilterKey = "formatFilter"_L1;
constexpr auto kNameFilterKey = "nameFilter"_L1;
constexpr auto kScrollAnchorPathKey = "scrollAnchorPath"_L1;
constexpr auto kScrollFallbackYKey = "scrollFallbackY"_L1;
constexpr auto kSelectedPathsKey = "selectedPaths"_L1;

QStringList pathSegmentsForDisplay(const QString &normalizedPath) {
    if (normalizedPath.isEmpty())
        return {};
    if (normalizedPath.size() == 3 && normalizedPath[1] == u':' && normalizedPath[2] == u'/')
        return {QDir::toNativeSeparators(normalizedPath)};

    QStringList parts = normalizedPath.split(u'/', Qt::SkipEmptyParts);
    if (normalizedPath.startsWith(u"//") && !parts.isEmpty())
        parts[0].prepend(u"\\\\"_s);
    return parts;
}

QString candidateTitle(const QStringList &segments, int depth) {
    if (segments.isEmpty())
        return {};
    const qsizetype count = segments.size();
    const qsizetype take = std::clamp<qsizetype>(depth, 1, count);
    QStringList slice = segments.mid(count - take);
    return slice.join(u'\\');
}

QJsonArray stringListToJson(const QStringList &values) {
    QJsonArray array;
    for (const QString &value : values)
        array.append(value);
    return array;
}

QStringList jsonToStringList(const QJsonValue &value) {
    if (!value.isArray())
        return {};
    const QJsonArray array = value.toArray();
    QStringList result;
    result.reserve(array.size());
    for (const QJsonValue &item : array) {
        if (item.isString())
            result.append(item.toString());
    }
    return result;
}
} // namespace

QString normalizeTabPath(const QString &path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty())
        return {};
    QString cleaned = QDir::cleanPath(QDir::fromNativeSeparators(trimmed));
    if (cleaned.size() == 2 && cleaned[1] == u':' && cleaned[0].isLetter())
        cleaned.append(u'/');
    return cleaned;
}

QString tabPathKey(const QString &path) {
    return normalizeTabPath(path).toCaseFolded();
}

QString nativeTabPath(const QString &path) {
    const QString normalized = normalizeTabPath(path);
    return normalized.isEmpty() ? QString() : QDir::toNativeSeparators(normalized);
}

QString tabBaseName(const QString &path) {
    const QStringList segments = pathSegmentsForDisplay(normalizeTabPath(path));
    return segments.isEmpty() ? QString() : segments.constLast();
}

QStringList computeTabDisplayTitles(const QList<TabState> &tabs) {
    const qsizetype count = tabs.size();
    QStringList result(count);
    if (count == 0)
        return result;

    QList<QStringList> allSegments(count);
    QStringList pathKeys(count);
    QList<int> depths(count, 1);

    for (qsizetype i = 0; i < count; ++i) {
        const QString normalized = normalizeTabPath(tabs.at(i).path);
        pathKeys[i] = normalized.toCaseFolded();
        allSegments[i] = pathSegmentsForDisplay(normalized);
    }

    while (true) {
        QHash<QString, QList<qsizetype>> groups;
        for (qsizetype i = 0; i < count; ++i) {
            const QString candidate = candidateTitle(allSegments.at(i), depths.at(i));
            result[i] = candidate;
            groups[candidate.toCaseFolded()].append(i);
        }

        bool expandedAny = false;
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
            const QList<qsizetype> &indices = it.value();
            if (indices.size() < 2)
                continue;

            bool hasDistinctPaths = false;
            const QString &firstKey = pathKeys.at(indices.constFirst());
            for (qsizetype idx : indices) {
                if (pathKeys.at(idx) != firstKey) {
                    hasDistinctPaths = true;
                    break;
                }
            }
            if (!hasDistinctPaths)
                continue;

            for (qsizetype idx : indices) {
                if (depths.at(idx) < allSegments.at(idx).size()) {
                    ++depths[idx];
                    expandedAny = true;
                }
            }
        }

        if (!expandedAny)
            break;
    }

    return result;
}

QByteArray TabSessionData::toJson() const {
    QJsonArray tabArray;
    for (const TabState &tab : tabs) {
        const QString normalized = normalizeTabPath(tab.path);
        if (normalized.isEmpty())
            continue;
        QJsonObject obj;
        obj.insert(kPathKey, normalized);
        obj.insert(kSortingModeKey, tab.sortingMode);
        obj.insert(kFolderSortingModeKey, tab.folderSortingMode);
        obj.insert(kIconSizeKey, tab.iconSize);
        obj.insert(kMasonryEnabledKey, tab.masonryEnabled);
        if (!tab.formatFilter.isEmpty())
            obj.insert(kFormatFilterKey, stringListToJson(tab.formatFilter));
        if (!tab.nameFilter.isEmpty())
            obj.insert(kNameFilterKey, tab.nameFilter);
        if (!tab.scrollAnchorPath.isEmpty())
            obj.insert(kScrollAnchorPathKey, normalizeTabPath(tab.scrollAnchorPath));
        if (tab.scrollFallbackY > 0.0)
            obj.insert(kScrollFallbackYKey, tab.scrollFallbackY);
        if (!tab.selectedPaths.isEmpty())
            obj.insert(kSelectedPathsKey, stringListToJson(tab.selectedPaths));
        tabArray.append(obj);
    }

    QJsonObject root;
    root.insert(kVersionKey, kSessionVersion);
    root.insert(kActiveIndexKey, activeIndex);
    root.insert(kTabsKey, tabArray);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::optional<TabSessionData> TabSessionData::fromJson(const QByteArray &json) {
    if (json.trimmed().isEmpty())
        return std::nullopt;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;

    const QJsonObject root = doc.object();
    if (root.value(kVersionKey).toInt() != kSessionVersion)
        return std::nullopt;

    const QJsonValue tabsVal = root.value(kTabsKey);
    if (!tabsVal.isArray())
        return std::nullopt;

    TabSessionData session;
    const QJsonArray tabArray = tabsVal.toArray();
    session.tabs.reserve(tabArray.size());
    for (const QJsonValue &entryVal : tabArray) {
        if (!entryVal.isObject())
            continue;
        const QJsonObject obj = entryVal.toObject();
        const QString normalized = normalizeTabPath(obj.value(kPathKey).toString());
        if (normalized.isEmpty())
            continue;

        TabState tab;
        tab.path = normalized;
        tab.sortingMode = obj.value(kSortingModeKey).toInt(0);
        tab.folderSortingMode = obj.value(kFolderSortingModeKey).toInt(0);
        tab.iconSize = obj.value(kIconSizeKey).toInt(TabState::kDefaultIconSize);
        tab.masonryEnabled = obj.value(kMasonryEnabledKey).toBool(false);
        tab.formatFilter = jsonToStringList(obj.value(kFormatFilterKey));
        tab.nameFilter = obj.value(kNameFilterKey).toString();
        tab.scrollAnchorPath = normalizeTabPath(obj.value(kScrollAnchorPathKey).toString());
        tab.scrollFallbackY = std::max<qreal>(0.0, obj.value(kScrollFallbackYKey).toDouble(0.0));
        tab.selectedPaths = jsonToStringList(obj.value(kSelectedPathsKey));
        session.tabs.append(std::move(tab));
    }

    if (session.tabs.isEmpty())
        return std::nullopt;

    const int rawActive = root.value(kActiveIndexKey).toInt(0);
    session.activeIndex = std::clamp(rawActive, 0, static_cast<int>(session.tabs.size()) - 1);
    return session;
}
