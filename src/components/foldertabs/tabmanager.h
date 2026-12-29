#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>

#include "components/foldertabs/tabdropvalidation.h"
#include "components/foldertabs/tabmodel.h"
#include "components/foldertabs/tabstate.h"

// Coordinates all folder-view tabs: creation, deduplicated vs explicit
// opening, closing, drag-to-reorder, keyboard/menu navigation, error tracking,
// visibility when a single tab is open, and session persistence.
// GUI thread only.
class TabManager final : public QObject {
    Q_OBJECT
    Q_PROPERTY(TabModel *tabs READ tabs CONSTANT FINAL)
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
    Q_PROPERTY(int activeIndex READ activeIndex NOTIFY activeIndexChanged FINAL)
    Q_PROPERTY(bool hideWhenSingleTab READ hideWhenSingleTab WRITE setHideWhenSingleTab NOTIFY hideWhenSingleTabChanged FINAL)
    Q_PROPERTY(bool openTabsInBackground READ openTabsInBackground WRITE setOpenTabsInBackground NOTIFY openTabsInBackgroundChanged FINAL)
    Q_PROPERTY(bool tabBarVisible READ tabBarVisible NOTIFY tabBarVisibleChanged FINAL)
    Q_PROPERTY(bool activeTabHasError READ activeTabHasError NOTIFY activeTabErrorChanged FINAL)
    Q_PROPERTY(QString activeTabPath READ activeTabPath NOTIFY activeTabChanged FINAL)
    Q_PROPERTY(QString activeTabErrorMessage READ activeTabErrorMessage NOTIFY activeTabErrorChanged FINAL)

public:
    enum class TabInsertPosition {
        AfterActive,
        AtEnd,
    };
    Q_ENUM(TabInsertPosition)

    using SnapshotProvider = std::function<TabActiveSnapshot()>;

    explicit TabManager(QString defaultHomePath, bool hideWhenSingleTab = false,
                        QObject *parent = nullptr);

    [[nodiscard]] TabModel *tabs();
    [[nodiscard]] const TabModel *tabs() const;

    [[nodiscard]] int count() const;
    [[nodiscard]] int activeIndex() const;
    [[nodiscard]] quint64 activeTabId() const;
    [[nodiscard]] bool hideWhenSingleTab() const;
    [[nodiscard]] bool openTabsInBackground() const;
    [[nodiscard]] bool tabBarVisible() const;
    [[nodiscard]] bool activeTabHasError() const;
    [[nodiscard]] QString activeTabPath() const;
    [[nodiscard]] QString activeTabErrorMessage() const;
    [[nodiscard]] QString defaultHomePath() const;
    [[nodiscard]] bool hasRestoredSession() const;

    void setDefaultHomePath(const QString &path);
    void setHideWhenSingleTab(bool hide);
    void setOpenTabsInBackground(bool background);
    void setSnapshotProvider(SnapshotProvider provider);

    // Captures current UI state into the active tab via SnapshotProvider or
    // explicit snapshot.
    void captureActiveTabState();
    void saveActiveTabSnapshot(const TabActiveSnapshot &snapshot);

    // Updates the active tab's path and navigation history on in-tab navigation.
    void updateActiveTabNavigation(const QString &path, const QStringList &backStack,
                                   const QStringList &forwardStack);
    void setActiveTabNavigationStacks(const QStringList &backStack,
                                      const QStringList &forwardStack);

    // Initializes a single tab when no session was restored.
    void initializeWithPath(const QString &path);

    // Session persistence.
    [[nodiscard]] TabSessionData exportSession() const;
    void restoreSession(const TabSessionData &session, bool verifyPaths = true);

    // Error state management for a tab identified by its monotonic id.
    void setTabError(quint64 tabId, bool hasError, const QString &errorMessage = {});

    // Synchronizes open tabs and their navigation histories after a folder is
    // renamed or removed (case-insensitive prefix match on Windows).
    // Returns whether the active tab's path changed.
    bool renameDirectoryPrefix(const QString &oldPath, const QString &newPath);
    bool handleDirectoryRemoved(const QString &removedPath, const QString &fallbackParent);

    // Requests loading the active tab into Folder View (e.g., on startup).
    void loadActiveTab();

    // Opens or activates a folder path from external launches / drops
    // (deduplicated, case-insensitive). When no matching tab exists, reuses
    // the active tab (pushing its previous folder onto backStack and clearing
    // forwardStack and nameFilter), or creates the first tab when empty.
    // Returns the activated tab index.
    int activateOrOpenExternalPath(const QString &dirPath, bool requestLoad = true);

    // --- UI / Action intents ---------------------------------------------
    Q_INVOKABLE void activateTab(int index);
    Q_INVOKABLE void activateTabById(quint64 tabId);
    Q_INVOKABLE void activateNextTab();
    Q_INVOKABLE void activatePreviousTab();
    // 1..8 selects tab index 0..7 when present; 9 selects the last tab.
    Q_INVOKABLE void activateTabByNumber(int number);

    // Explicit creation without deduplication (button '+' and Ctrl+T).
    Q_INVOKABLE int createNewTab();
    // Explicit opening in a new tab with deduplication (middle-click / menu / strip drop).
    Q_INVOKABLE int openPathInNewTab(
        const QString &path,
        TabInsertPosition insertPosition = TabInsertPosition::AfterActive);
    // Explicit opening in a new tab with deduplication at a clamped index [0, count].
    Q_INVOKABLE int openPathInNewTabAt(const QString &path, int insertIndex);
    // Explicit duplication without deduplication (context menu).
    Q_INVOKABLE int duplicateTab(int index);

    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void closeActiveTab();
    Q_INVOKABLE void closeOtherTabs(int index);
    Q_INVOKABLE void closeTabsToLeft(int index);
    Q_INVOKABLE void closeTabsToRight(int index);

    Q_INVOKABLE bool moveTab(int fromIndex, int toIndex);
    Q_INVOKABLE void copyTabPath(int index);
    Q_INVOKABLE void retryActiveTab();

    // Drag-and-drop validation and strip folder opening.
    [[nodiscard]] TabDropValidationResult validateDropOnTab(int index,
                                                            const QList<QUrl> &urls) const;
    [[nodiscard]] StripDropValidationResult validateDropOnStrip(const QList<QUrl> &urls) const;
    Q_INVOKABLE [[nodiscard]] bool canDropOnTab(int index, const QList<QUrl> &urls) const;
    Q_INVOKABLE [[nodiscard]] bool canDropFoldersOnStrip(const QList<QUrl> &urls) const;
    Q_INVOKABLE int openDroppedFoldersInNewTabs(const QList<QUrl> &urls);

signals:
    void countChanged();
    void activeIndexChanged();
    void hideWhenSingleTabChanged();
    void openTabsInBackgroundChanged();
    void tabBarVisibleChanged();
    void activeTabChanged();
    void activeTabErrorChanged();

    void scrollToTabRequested(int index);
    void activeTabLoadRequested(const TabState &tab);
    void tabLoadRequested(quint64 outgoingTabId, const TabState &tab);
    void notificationRequested(const QString &message);
    void sessionChanged();

private:
    [[nodiscard]] int openPathInNewTabImpl(const QString &path, int insertAt);
    [[nodiscard]] quint64 nextTabId();
    [[nodiscard]] TabState makeDefaultTab(const QString &path);
    void switchActiveToIndex(int index, bool captureOutgoing);
    void emitActiveTabLoad();

    TabModel mModel;
    QString mDefaultHomePath;
    SnapshotProvider mSnapshotProvider;
    quint64 mNextId = 1;
    quint64 mLastLoadedTabId = 0;
    bool mHideWhenSingleTab = false;
    bool mOpenTabsInBackground = false;
    bool mRestoredSession = false;
};
