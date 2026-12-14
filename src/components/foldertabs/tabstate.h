#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

// Compact per-tab state owned by TabModel/TabManager. Inactive tabs keep only
// this value-object without live QML delegates or filesystem watchers.
struct TabState {
    static constexpr int kDefaultIconSize = 256;

    quint64 id = 0;
    QString path;
    QStringList backStack;
    QStringList forwardStack;
    QString scrollAnchorPath;
    qreal scrollFallbackY = 0.0;
    QStringList selectedPaths;
    QString nameFilter;
    QStringList formatFilter;
    int sortingMode = 0;
    int folderSortingMode = 0;
    int iconSize = kDefaultIconSize;
    bool masonryEnabled = false;
    bool hasError = false;
    QString errorMessage;

    friend bool operator==(const TabState &, const TabState &) = default;
};

// Subset of TabState captured from the active Folder View / Grid before
// switching away from a tab or persisting the session.
struct TabActiveSnapshot {
    QString scrollAnchorPath;
    qreal scrollFallbackY = 0.0;
    QStringList selectedPaths;
    bool hasSelectionAndAnchor = true;
    QString nameFilter;
    QStringList formatFilter;
    int sortingMode = 0;
    int folderSortingMode = 0;
    int iconSize = TabState::kDefaultIconSize;
    bool masonryEnabled = false;
};

// Defaults inherited by newly opened tabs that do not duplicate an existing tab.
struct TabViewDefaults {
    int sortingMode = 0;
    int folderSortingMode = 0;
    int iconSize = TabState::kDefaultIconSize;
    bool masonryEnabled = false;
};

// Serializable session payload stored between application launches.
struct TabSessionData {
    QList<TabState> tabs;
    int activeIndex = 0;

    [[nodiscard]] bool isEmpty() const { return tabs.isEmpty(); }
    [[nodiscard]] QByteArray toJson() const;
    [[nodiscard]] static std::optional<TabSessionData> fromJson(const QByteArray &json);
};

// Normalizes a Windows directory path with forward slashes and no trailing
// separator (preserving drive roots such as "C:/").
[[nodiscard]] QString normalizeTabPath(const QString &path);

// Case-folded normalized key for Windows path deduplication.
[[nodiscard]] QString tabPathKey(const QString &path);

// Formats a directory path with Windows native backslash separators.
[[nodiscard]] QString nativeTabPath(const QString &path);

// Base folder name (or drive root like "C:\\") for a normalized/raw path.
[[nodiscard]] QString tabBaseName(const QString &path);

// Computes minimal disambiguated titles for all tabs. Tabs sharing the same
// base name across distinct normalized paths receive the smallest distinguishing
// parent segment(s) with native separators (e.g., "Work\\Exports").
[[nodiscard]] QStringList computeTabDisplayTitles(const QList<TabState> &tabs);
