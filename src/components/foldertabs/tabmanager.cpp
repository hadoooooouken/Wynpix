#include "tabmanager.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>

namespace {
constexpr char kTranslationContext[] = "FolderTabBar";
constexpr int kLastTabShortcutNumber = 9;

[[nodiscard]] bool directoryExistsAndReadable(const QString &path) {
    const QString normalized = normalizeTabPath(path);
    if (normalized.isEmpty())
        return false;
    const QFileInfo info(normalized);
    return info.exists() && info.isDir() && info.isReadable();
}

[[nodiscard]] QString missingFolderErrorText() {
    return QCoreApplication::translate(kTranslationContext,
                                       "Folder not found or inaccessible");
}

void applySnapshotToTab(TabState &tab, const TabActiveSnapshot &snapshot) {
    if (!tab.hasError) {
        if (snapshot.hasSelectionAndAnchor) {
            tab.scrollAnchorPath = normalizeTabPath(snapshot.scrollAnchorPath);
            tab.selectedPaths = snapshot.selectedPaths;
        }
        tab.scrollFallbackY = std::max<qreal>(0.0, snapshot.scrollFallbackY);
    }
    tab.nameFilter = snapshot.nameFilter;
    tab.formatFilter = snapshot.formatFilter;
    tab.sortingMode = snapshot.sortingMode;
    tab.folderSortingMode = snapshot.folderSortingMode;
    tab.iconSize = snapshot.iconSize;
    tab.masonryEnabled = snapshot.masonryEnabled;
}
} // namespace

TabManager::TabManager(QString defaultHomePath, bool hideWhenSingleTab,
                       QObject *parent)
    : QObject(parent),
      mDefaultHomePath(normalizeTabPath(defaultHomePath)),
      mHideWhenSingleTab(hideWhenSingleTab) {
    mFilterModel.setSourceModel(&mModel);
    connect(&mModel, &TabModel::countChanged, this, &TabManager::countChanged);
    connect(&mModel, &TabModel::countChanged, this, &TabManager::tabBarVisibleChanged);
    connect(&mModel, &TabModel::activeIndexChanged, this, &TabManager::activeIndexChanged);
    connect(&mModel, &TabModel::activeIndexChanged, this, &TabManager::activeTabChanged);
    connect(&mModel, &TabModel::activeIndexChanged, this, &TabManager::activeTabErrorChanged);
    connect(&mFilterModel, &TabFilterModel::searchQueryChanged, this,
            &TabManager::searchQueryChanged);
}

TabModel *TabManager::tabs() {
    return &mModel;
}

const TabModel *TabManager::tabs() const {
    return &mModel;
}

TabFilterModel *TabManager::filteredTabs() {
    return &mFilterModel;
}

int TabManager::count() const {
    return mModel.count();
}

int TabManager::activeIndex() const {
    return mModel.activeIndex();
}

quint64 TabManager::activeTabId() const {
    const std::optional<TabState> tab = mModel.activeTab();
    return tab ? tab->id : 0;
}

bool TabManager::hideWhenSingleTab() const {
    return mHideWhenSingleTab;
}

bool TabManager::openTabsInBackground() const {
    return mOpenTabsInBackground;
}

bool TabManager::tabBarVisible() const {
    return !mHideWhenSingleTab || mModel.count() > 1;
}

bool TabManager::activeTabHasError() const {
    const std::optional<TabState> tab = mModel.activeTab();
    return tab && tab->hasError;
}

QString TabManager::activeTabPath() const {
    const std::optional<TabState> tab = mModel.activeTab();
    return tab ? nativeTabPath(tab->path) : QString();
}

QString TabManager::activeTabErrorMessage() const {
    const std::optional<TabState> tab = mModel.activeTab();
    return tab ? tab->errorMessage : QString();
}

QString TabManager::searchQuery() const {
    return mFilterModel.searchQuery();
}

QString TabManager::defaultHomePath() const {
    return mDefaultHomePath;
}

bool TabManager::hasRestoredSession() const {
    return !mModel.isEmpty();
}

void TabManager::setDefaultHomePath(const QString &path) {
    mDefaultHomePath = normalizeTabPath(path);
}

void TabManager::setHideWhenSingleTab(bool hide) {
    if (mHideWhenSingleTab == hide)
        return;
    mHideWhenSingleTab = hide;
    emit hideWhenSingleTabChanged();
    emit tabBarVisibleChanged();
}

void TabManager::setOpenTabsInBackground(bool background) {
    if (mOpenTabsInBackground == background)
        return;
    mOpenTabsInBackground = background;
    emit openTabsInBackgroundChanged();
}

void TabManager::setSearchQuery(const QString &query) {
    mFilterModel.setSearchQuery(query);
}

void TabManager::setViewDefaults(const TabViewDefaults &defaults) {
    mViewDefaults = defaults;
}

void TabManager::setSnapshotProvider(SnapshotProvider provider) {
    mSnapshotProvider = std::move(provider);
}

void TabManager::captureActiveTabState() {
    if (!mSnapshotProvider)
        return;
    saveActiveTabSnapshot(mSnapshotProvider());
}

void TabManager::saveActiveTabSnapshot(const TabActiveSnapshot &snapshot) {
    TabState *tab = mModel.mutableActiveTab();
    if (!tab)
        return;
    applySnapshotToTab(*tab, snapshot);
}

void TabManager::updateActiveTabNavigation(const QString &path,
                                           const QStringList &backStack,
                                           const QStringList &forwardStack) {
    const QString normalized = normalizeTabPath(path);
    if (normalized.isEmpty())
        return;
    if (mModel.isEmpty()) {
        TabState initial = makeDefaultTab(normalized);
        initial.backStack = backStack;
        initial.forwardStack = forwardStack;
        mLastLoadedTabId = initial.id;
        mModel.setTabs({std::move(initial)}, 0);
        emit activeTabChanged();
        emit activeTabErrorChanged();
        emit sessionChanged();
        return;
    }

    const int active = mModel.activeIndex();
    TabState *tab = mModel.mutableTabAt(active);
    if (!tab)
        return;
    const bool pathChanged = tabPathKey(tab->path) != tabPathKey(normalized);
    tab->backStack = backStack;
    tab->forwardStack = forwardStack;
    if (pathChanged) {
        mModel.setTabPath(active, normalized);
        tab->scrollAnchorPath.clear();
        tab->scrollFallbackY = 0.0;
        tab->selectedPaths.clear();
        emit activeTabChanged();
    }
    if (tab->hasError) {
        mModel.setTabError(active, false, {});
        emit activeTabErrorChanged();
    }
    emit sessionChanged();
}

void TabManager::setActiveTabNavigationStacks(const QStringList &backStack,
                                              const QStringList &forwardStack) {
    TabState *tab = mModel.mutableActiveTab();
    if (!tab)
        return;
    tab->backStack = backStack;
    tab->forwardStack = forwardStack;
}

void TabManager::initializeWithPath(const QString &path) {
    const QString normalized = normalizeTabPath(path);
    const QString effectivePath = normalized.isEmpty() ? mDefaultHomePath : normalized;
    TabState initial = makeDefaultTab(effectivePath);
    mLastLoadedTabId = initial.id;
    mRestoredSession = false;
    mModel.setTabs({std::move(initial)}, 0);
    emit activeTabChanged();
    emit activeTabErrorChanged();
    emit sessionChanged();
}

TabSessionData TabManager::exportSession() const {
    TabSessionData session;
    session.tabs = mModel.tabs();
    session.activeIndex = std::max(0, mModel.activeIndex());
    const int active = mModel.activeIndex();
    if (mSnapshotProvider && mModel.isValidIndex(active)) {
        const TabActiveSnapshot snapshot = mSnapshotProvider();
        applySnapshotToTab(session.tabs[active], snapshot);
    }
    return session;
}

void TabManager::restoreSession(const TabSessionData &session, bool verifyPaths) {
    if (session.tabs.isEmpty())
        return;

    QList<TabState> restored;
    restored.reserve(session.tabs.size());
    for (TabState tab : session.tabs) {
        tab.id = nextTabId();
        tab.path = normalizeTabPath(tab.path);
        if (tab.path.isEmpty())
            continue;
        if (verifyPaths && !directoryExistsAndReadable(tab.path)) {
            tab.hasError = true;
            tab.errorMessage = missingFolderErrorText();
        } else {
            tab.hasError = false;
            tab.errorMessage.clear();
        }
        restored.append(std::move(tab));
    }

    if (restored.isEmpty())
        return;

    const int clampedActive =
        std::clamp(session.activeIndex, 0, static_cast<int>(restored.size()) - 1);
    mLastLoadedTabId = 0;
    mRestoredSession = true;
    mModel.setTabs(std::move(restored), clampedActive);
    emit activeTabChanged();
    emit activeTabErrorChanged();
}

void TabManager::setTabError(quint64 tabId, bool hasError, const QString &errorMessage) {
    const int idx = mModel.indexOfId(tabId);
    if (idx < 0)
        return;
    mModel.setTabError(idx, hasError, errorMessage);
    if (idx == mModel.activeIndex())
        emit activeTabErrorChanged();
}

void TabManager::loadActiveTab() {
    emitActiveTabLoad();
}

int TabManager::activateOrOpenExternalPath(const QString &dirPath, bool requestLoad) {
    const QString normalized = normalizeTabPath(dirPath);
    if (normalized.isEmpty())
        return -1;

    const int existing = mModel.indexOfPath(normalized);
    if (existing >= 0) {
        if (existing != mModel.activeIndex()) {
            if (requestLoad) {
                switchActiveToIndex(existing, true);
            } else {
                captureActiveTabState();
                mModel.setActiveIndex(existing);
                mLastLoadedTabId = activeTabId();
                emit sessionChanged();
            }
        } else {
            TabState *tab = mModel.mutableTabAt(existing);
            if (tab && tab->hasError) {
                mModel.setTabError(existing, false, {});
                emit activeTabErrorChanged();
            }
            if (requestLoad)
                emitActiveTabLoad();
            else
                mLastLoadedTabId = activeTabId();
        }
        emit scrollToTabRequested(existing);
        return existing;
    }

    captureActiveTabState();
    TabState newTab = makeDefaultTab(normalized);
    const int insertAt = mModel.isEmpty() ? 0 : mModel.activeIndex() + 1;
    const int insertedIndex = mModel.insertTab(insertAt, std::move(newTab));
    mModel.setActiveIndex(insertedIndex);
    emit scrollToTabRequested(insertedIndex);
    if (requestLoad)
        emitActiveTabLoad();
    else
        mLastLoadedTabId = activeTabId();
    emit sessionChanged();
    return insertedIndex;
}

void TabManager::activateTab(int index) {
    if (!mModel.isValidIndex(index))
        return;
    if (index == mModel.activeIndex()) {
        emit scrollToTabRequested(index);
        return;
    }
    switchActiveToIndex(index, true);
    emit scrollToTabRequested(index);
}

void TabManager::activateTabById(quint64 tabId) {
    const int index = mModel.indexOfId(tabId);
    if (index >= 0)
        activateTab(index);
}

void TabManager::activateNextTab() {
    const int total = mModel.count();
    if (total <= 1)
        return;
    const int next = (mModel.activeIndex() + 1) % total;
    activateTab(next);
}

void TabManager::activatePreviousTab() {
    const int total = mModel.count();
    if (total <= 1)
        return;
    const int prev = (mModel.activeIndex() - 1 + total) % total;
    activateTab(prev);
}

void TabManager::activateTabByNumber(int number) {
    const int total = mModel.count();
    if (total == 0 || number < 1)
        return;
    if (number == kLastTabShortcutNumber) {
        activateTab(total - 1);
        return;
    }
    const int targetIndex = number - 1;
    if (targetIndex < total)
        activateTab(targetIndex);
}

bool TabManager::activateFirstFilteredTab() {
    if (mFilterModel.rowCount() <= 0)
        return false;
    const QModelIndex sourceIndex = mFilterModel.mapToSource(mFilterModel.index(0, 0));
    if (!sourceIndex.isValid())
        return false;
    activateTab(sourceIndex.row());
    return true;
}

int TabManager::createNewTab() {
    captureActiveTabState();
    const std::optional<TabState> current = mModel.activeTab();
    TabState newTab = makeDefaultTab(current ? current->path : mDefaultHomePath);
    if (current) {
        newTab.sortingMode = current->sortingMode;
        newTab.folderSortingMode = current->folderSortingMode;
        newTab.iconSize = current->iconSize;
        newTab.masonryEnabled = current->masonryEnabled;
    }

    const int insertAt = mModel.isEmpty() ? 0 : mModel.activeIndex() + 1;
    const int insertedIndex = mModel.insertTab(insertAt, std::move(newTab));
    mModel.setActiveIndex(insertedIndex);
    emit scrollToTabRequested(insertedIndex);
    emitActiveTabLoad();
    emit sessionChanged();
    return insertedIndex;
}

int TabManager::openPathInNewTab(const QString &path, TabInsertPosition insertPosition) {
    const int insertAt = (insertPosition == TabInsertPosition::AtEnd)
                             ? mModel.count()
                             : (mModel.isEmpty() ? 0 : mModel.activeIndex() + 1);
    return openPathInNewTabImpl(path, insertAt);
}

int TabManager::openPathInNewTabAt(const QString &path, int insertIndex) {
    const int insertAt = std::clamp(insertIndex, 0, mModel.count());
    return openPathInNewTabImpl(path, insertAt);
}

int TabManager::openPathInNewTabImpl(const QString &path, int insertAt) {
    const QString normalized = normalizeTabPath(path);
    if (normalized.isEmpty())
        return -1;

    const int existing = mModel.indexOfPath(normalized);
    if (existing >= 0) {
        if (!mOpenTabsInBackground && existing != mModel.activeIndex())
            switchActiveToIndex(existing, true);
        emit scrollToTabRequested(existing);
        return existing;
    }

    captureActiveTabState();
    TabState newTab = makeDefaultTab(normalized);
    const std::optional<TabState> current = mModel.activeTab();
    if (current) {
        newTab.sortingMode = current->sortingMode;
        newTab.folderSortingMode = current->folderSortingMode;
        newTab.iconSize = current->iconSize;
        newTab.masonryEnabled = current->masonryEnabled;
    }

    const bool activateNewTab = !mOpenTabsInBackground || mModel.isEmpty();
    const int clampedInsertAt = std::clamp(insertAt, 0, mModel.count());
    const int insertedIndex = mModel.insertTab(clampedInsertAt, std::move(newTab));
    if (activateNewTab) {
        mModel.setActiveIndex(insertedIndex);
        emit scrollToTabRequested(insertedIndex);
        emitActiveTabLoad();
    } else {
        emit scrollToTabRequested(insertedIndex);
    }
    emit sessionChanged();
    return insertedIndex;
}

int TabManager::duplicateTab(int index) {
    if (!mModel.isValidIndex(index))
        return -1;

    if (index == mModel.activeIndex())
        captureActiveTabState();

    const std::optional<TabState> source = mModel.tabAt(index);
    if (!source)
        return -1;

    TabState copy = *source;
    copy.id = nextTabId();
    copy.hasError = false;
    copy.errorMessage.clear();

    const int insertedIndex = mModel.insertTab(index + 1, std::move(copy));
    mModel.setActiveIndex(insertedIndex);
    emit scrollToTabRequested(insertedIndex);
    emitActiveTabLoad();
    emit sessionChanged();
    return insertedIndex;
}

void TabManager::closeTab(int index) {
    if (!mModel.isValidIndex(index))
        return;

    if (mModel.count() == 1) {
        const std::optional<TabState> onlyTab = mModel.tabAt(0);
        if (!onlyTab)
            return;
        if (tabPathKey(onlyTab->path) == tabPathKey(mDefaultHomePath))
            return;

        TabState resetTab = makeDefaultTab(mDefaultHomePath);
        resetTab.sortingMode = onlyTab->sortingMode;
        resetTab.folderSortingMode = onlyTab->folderSortingMode;
        resetTab.iconSize = onlyTab->iconSize;
        resetTab.masonryEnabled = onlyTab->masonryEnabled;
        mModel.setTabs({std::move(resetTab)}, 0);
        emit activeTabChanged();
        emit activeTabErrorChanged();
        emitActiveTabLoad();
        emit sessionChanged();
        return;
    }

    const bool closingActive = (index == mModel.activeIndex());
    if (!mModel.removeTab(index))
        return;

    if (closingActive)
        emitActiveTabLoad();
    emit scrollToTabRequested(mModel.activeIndex());
    emit sessionChanged();
}

void TabManager::closeActiveTab() {
    closeTab(mModel.activeIndex());
}

void TabManager::closeOtherTabs(int index) {
    if (!mModel.isValidIndex(index) || mModel.count() <= 1)
        return;

    const int currentActive = mModel.activeIndex();
    if (currentActive == index)
        captureActiveTabState();

    const std::optional<TabState> kept = mModel.tabAt(index);
    const quint64 previousActiveId = activeTabId();
    if (!kept || !mModel.removeTabsExcept(index))
        return;

    if (kept->id != previousActiveId)
        emitActiveTabLoad();
    emit sessionChanged();
}

void TabManager::closeTabsToLeft(int index) {
    if (!mModel.isValidIndex(index) || index <= 0)
        return;

    const quint64 previousActiveId = activeTabId();
    if (!mModel.removeTabsToLeft(index))
        return;

    if (activeTabId() != previousActiveId)
        emitActiveTabLoad();
    emit sessionChanged();
}

void TabManager::closeTabsToRight(int index) {
    if (!mModel.isValidIndex(index) || index >= mModel.count() - 1)
        return;

    const quint64 previousActiveId = activeTabId();
    if (!mModel.removeTabsToRight(index))
        return;

    if (activeTabId() != previousActiveId)
        emitActiveTabLoad();
    emit sessionChanged();
}

bool TabManager::moveTab(int fromIndex, int toIndex) {
    if (!mModel.moveTab(fromIndex, toIndex))
        return false;
    emit sessionChanged();
    return true;
}

void TabManager::copyTabPath(int index) {
    const std::optional<TabState> tab = mModel.tabAt(index);
    if (!tab)
        return;
    const QString native = nativeTabPath(tab->path);
    if (native.isEmpty())
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(native);
    emit notificationRequested(
        QCoreApplication::translate(kTranslationContext, "Folder path copied"));
}

void TabManager::retryActiveTab() {
    const int active = mModel.activeIndex();
    if (!mModel.isValidIndex(active))
        return;
    mModel.setTabError(active, false, {});
    emit activeTabErrorChanged();
    emitActiveTabLoad();
}

TabDropValidationResult TabManager::validateDropOnTab(int index,
                                                      const QList<QUrl> &urls) const {
    const std::optional<TabState> tab = mModel.tabAt(index);
    if (!tab)
        return {};
    return validateTabDrop(*tab, urls);
}

StripDropValidationResult TabManager::validateDropOnStrip(const QList<QUrl> &urls) const {
    return validateStripFolderDrop(urls);
}

bool TabManager::canDropOnTab(int index, const QList<QUrl> &urls) const {
    return validateDropOnTab(index, urls).valid;
}

bool TabManager::canDropFoldersOnStrip(const QList<QUrl> &urls) const {
    return validateDropOnStrip(urls).valid;
}

int TabManager::openDroppedFoldersInNewTabs(const QList<QUrl> &urls) {
    const StripDropValidationResult validation = validateDropOnStrip(urls);
    if (!validation.valid)
        return 0;

    int openedCount = 0;
    for (const QString &folderPath : validation.folderPaths) {
        if (openPathInNewTab(folderPath, TabInsertPosition::AtEnd) >= 0)
            ++openedCount;
    }
    return openedCount;
}

quint64 TabManager::nextTabId() {
    return mNextId++;
}

TabState TabManager::makeDefaultTab(const QString &path) {
    TabState tab;
    tab.id = nextTabId();
    tab.path = normalizeTabPath(path);
    tab.sortingMode = mViewDefaults.sortingMode;
    tab.folderSortingMode = mViewDefaults.folderSortingMode;
    tab.iconSize = mViewDefaults.iconSize;
    tab.masonryEnabled = mViewDefaults.masonryEnabled;
    return tab;
}

void TabManager::switchActiveToIndex(int index, bool captureOutgoing) {
    if (!mModel.isValidIndex(index) || index == mModel.activeIndex())
        return;
    if (captureOutgoing)
        captureActiveTabState();
    mModel.setActiveIndex(index);
    emitActiveTabLoad();
    emit sessionChanged();
}

void TabManager::emitActiveTabLoad() {
    const std::optional<TabState> tab = mModel.activeTab();
    if (!tab)
        return;
    const quint64 outgoingId = mLastLoadedTabId;
    mLastLoadedTabId = tab->id;
    emit tabLoadRequested(outgoingId, *tab);
    emit activeTabLoadRequested(*tab);
}
