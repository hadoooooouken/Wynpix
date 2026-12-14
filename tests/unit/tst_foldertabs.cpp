#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "components/actionmanager/shortcutmap.h"
#include "components/foldertabs/tabmanager.h"
#include "components/foldertabs/tabmodel.h"
#include "components/foldertabs/tabstate.h"
#include "gui/quick/bridges/uisettings.h"
#include "gui/quick/ui/folderview/foldergridcontroller.h"
#include "gui/quick/ui/folderview/folderviewcontroller.h"
#include "gui/quick/ui/thumbnails/thumbnaillistmodel.h"
#include "settings.h"
#include "shortcutbuilder.h"
#include "testsuites.h"
#include "utils/actions.h"

namespace {
using namespace Qt::StringLiterals;

constexpr int kThirtyTabCount = 30;
constexpr int kLargeIconSize = 320;
constexpr int kSmallIconSize = 160;
constexpr qreal kScrollPositionA = 420.5;
constexpr qreal kScrollPositionB = 180.0;
constexpr int kShortcutTargetFifth = 5;
constexpr int kShortcutTargetLast = 9;
} // namespace

class FolderTabsTests : public QObject {
    Q_OBJECT

private slots:
    void tabState_pathNormalizationAndNativeFormatting();
    void tabState_disambiguatesDuplicateNamesMinimally();
    void tabManager_createSwitchAndCloseBehavior();
    void tabManager_caseInsensitiveDeduplicationAndExplicitExceptions();
    void tabManager_moveTabPreservesActiveAndOrder();
    void tabManager_independentTabStateSaveAndRestore();
    void tabManager_thirtyTabsNavigationAndFilter();
    void tabManager_hideWhenSingleTabVisibility();
    void tabManager_sessionPersistenceAndMissingFolderRecovery();
    void settings_persistsTabSessionAndSingleTabBarOption();
    void shortcutRules_folderTabShortcutsPreserveViewerCtrlW();
    void tabManager_activateFirstFilteredAndExternalBackStackIsolation();
    void tabManager_openTabsInBackgroundPreservesActiveAndSkipsLoad();
    void folderGridController_applyGlobalSettingsPreservesPerTabView();
};

void FolderTabsTests::tabState_pathNormalizationAndNativeFormatting() {
    QCOMPARE(normalizeTabPath(u"D:\\Work\\Exports\\"_s), u"D:/Work/Exports"_s);
    QCOMPARE(normalizeTabPath(u"  C:/Photos//Sub/ "_s), u"C:/Photos/Sub"_s);
    QCOMPARE(normalizeTabPath(u"C:\\"_s), u"C:/"_s);
    QCOMPARE(normalizeTabPath(u"D:"_s), u"D:/"_s);

    QCOMPARE(tabPathKey(u"D:\\Work\\Exports\\"_s), tabPathKey(u"d:/work/exports"_s));
    QCOMPARE(nativeTabPath(u"D:/Work/Exports/"_s), u"D:\\Work\\Exports"_s);
    QCOMPARE(tabBaseName(u"D:/Work/Exports/"_s), u"Exports"_s);
    QCOMPARE(tabBaseName(u"C:/"_s), u"C:\\"_s);
}

void FolderTabsTests::tabState_disambiguatesDuplicateNamesMinimally() {
    QList<TabState> tabs;
    tabs.append(TabState{.id = 1, .path = u"D:/Work/Exports"_s});
    tabs.append(TabState{.id = 2, .path = u"E:/Backup/Exports"_s});
    tabs.append(TabState{.id = 3, .path = u"C:/Photos/Portraits"_s});

    const QStringList titles = computeTabDisplayTitles(tabs);
    QCOMPARE(titles, QStringList({u"Work\\Exports"_s, u"Backup\\Exports"_s, u"Portraits"_s}));

    // Same parent folder requires two segments up to distinguish.
    QList<TabState> deepTabs;
    deepTabs.append(TabState{.id = 1, .path = u"D:/Alpha/Same/Out"_s});
    deepTabs.append(TabState{.id = 2, .path = u"D:/Beta/Same/Out"_s});
    deepTabs.append(TabState{.id = 3, .path = u"D:/Alpha/Same/Out"_s});
    const QStringList deepTitles = computeTabDisplayTitles(deepTabs);
    QCOMPARE(deepTitles, QStringList({u"Alpha\\Same\\Out"_s, u"Beta\\Same\\Out"_s,
                                      u"Alpha\\Same\\Out"_s}));

    // Duplicating the same single folder without another collision keeps just its base name.
    QList<TabState> sameOnly;
    sameOnly.append(TabState{.id = 1, .path = u"D:/Alpha/Exports"_s});
    sameOnly.append(TabState{.id = 2, .path = u"D:/Alpha/Exports"_s});
    QCOMPARE(computeTabDisplayTitles(sameOnly), QStringList({u"Exports"_s, u"Exports"_s}));

    // Tooltip formats native path without duplicating folder name, appending error reason if broken.
    TabModel model;
    model.setTabs({
        TabState{.id = 1, .path = u"D:/Work/Exports"_s},
        TabState{.id = 2, .path = u"E:/Missing"_s, .hasError = true, .errorMessage = u"Not found"_s},
    }, 0);
    QCOMPARE(model.data(model.index(0), TabModel::TooltipRole).toString(), u"D:\\Work\\Exports"_s);
    QCOMPARE(model.data(model.index(1), TabModel::TooltipRole).toString(),
             u"E:\\Missing\nNot found"_s);
}

void FolderTabsTests::tabManager_createSwitchAndCloseBehavior() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString homeDir = temp.filePath(u"Home"_s);
    const QString dirA = temp.filePath(u"Alpha"_s);
    const QString dirB = temp.filePath(u"Beta"_s);
    const QString dirC = temp.filePath(u"Gamma"_s);
    QVERIFY(QDir().mkpath(homeDir));
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(dirC));

    TabManager manager(homeDir);
    manager.initializeWithPath(dirA);
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.activeTabPath(), QDir::toNativeSeparators(dirA));

    QCOMPARE(manager.openPathInNewTab(dirB), 1);
    QCOMPARE(manager.openPathInNewTab(dirC), 2);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.activeIndex(), 2);

    // Ctrl+T / '+' inserts adjacent to active without deduplication and clears filters.
    manager.activateTab(1);
    QCOMPARE(manager.activeIndex(), 1);
    const quint64 betaId = manager.activeTabId();
    const int insertedIndex = manager.createNewTab();
    QCOMPARE(insertedIndex, 2);
    QCOMPARE(manager.count(), 4);
    QCOMPARE(manager.activeIndex(), 2);
    QVERIFY(manager.activeTabId() != betaId);
    QCOMPARE(manager.tabs()->tabAt(2)->path, normalizeTabPath(dirB));
    QVERIFY(manager.tabs()->tabAt(2)->nameFilter.isEmpty());
    QVERIFY(manager.tabs()->tabAt(2)->formatFilter.isEmpty());

    // Closing non-active tab preserves the active tab identity.
    const quint64 activeIdBeforeClose = manager.activeTabId();
    manager.closeTab(0);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.activeTabId(), activeIdBeforeClose);
    QCOMPARE(manager.activeIndex(), 1);

    // Closing active middle tab activates right neighbor.
    const quint64 rightId = manager.tabs()->tabAt(2)->id;
    manager.closeActiveTab();
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeTabId(), rightId);
    QCOMPARE(manager.activeIndex(), 1);

    // Closing rightmost active tab falls back to left neighbor.
    manager.closeActiveTab();
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.activeIndex(), 0);

    // Closing last tab resets it to defaultHomePath rather than emptying tabs.
    manager.closeActiveTab();
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(homeDir));

    // Closing last tab when already at defaultHomePath keeps that tab intact.
    const quint64 homeTabId = manager.activeTabId();
    manager.closeActiveTab();
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.activeTabId(), homeTabId);

    // Close others, close tabs to the left, and close tabs to the right.
    manager.initializeWithPath(dirA);
    manager.openPathInNewTab(dirB);
    manager.openPathInNewTab(dirC);
    QCOMPARE(manager.count(), 3);
    manager.closeTabsToRight(0);
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(dirA));

    manager.openPathInNewTab(dirB);
    manager.openPathInNewTab(dirC);
    QCOMPARE(manager.count(), 3);
    const quint64 gammaId = manager.tabs()->tabAt(2)->id;
    QSignalSpy leftLoadSpy(&manager, &TabManager::tabLoadRequested);
    manager.closeTabsToLeft(1);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(dirB));
    QCOMPARE(manager.tabs()->tabAt(1)->path, normalizeTabPath(dirC));
    QCOMPARE(manager.activeIndex(), 1);
    QCOMPARE(manager.activeTabId(), gammaId);
    QCOMPARE(leftLoadSpy.count(), 0);

    // Closing tabs to the left of an inactive tab when active was on the left activates the surviving leftmost tab.
    manager.activateTab(0);
    leftLoadSpy.clear();
    manager.closeTabsToLeft(1);
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(dirC));
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.activeTabId(), gammaId);
    QCOMPARE(leftLoadSpy.count(), 1);

    manager.initializeWithPath(dirA);
    manager.openPathInNewTab(dirB);
    manager.openPathInNewTab(dirC);
    manager.closeOtherTabs(1);
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(dirB));
}

void FolderTabsTests::tabManager_caseInsensitiveDeduplicationAndExplicitExceptions() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString homeDir = temp.filePath(u"Home"_s);
    const QString exportsDir = temp.filePath(u"Work/Exports"_s);
    const QString otherDir = temp.filePath(u"Other"_s);
    QVERIFY(QDir().mkpath(homeDir));
    QVERIFY(QDir().mkpath(exportsDir));
    QVERIFY(QDir().mkpath(otherDir));

    TabManager manager(homeDir);
    manager.initializeWithPath(exportsDir);
    manager.openPathInNewTab(otherDir);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeIndex(), 1);

    QSignalSpy scrollSpy(&manager, &TabManager::scrollToTabRequested);

    // Case-folded Windows separators + trailing slash deduplicate to tab 0.
    const QString variantPath = QDir::toNativeSeparators(exportsDir).toUpper() + u"\\"_s;
    const int dedupIndex = manager.openPathInNewTab(variantPath);
    QCOMPARE(dedupIndex, 0);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(scrollSpy.count(), 1);
    QCOMPARE(scrollSpy.at(0).at(0).toInt(), 0);

    // External open also deduplicates case-insensitively.
    QCOMPARE(manager.activateOrOpenExternalPath(variantPath, false), 0);
    QCOMPARE(manager.count(), 2);

    // Duplicate tab copies view settings and filters without deduplicating.
    TabActiveSnapshot snapshot;
    snapshot.nameFilter = u"portrait"_s;
    snapshot.formatFilter = {u"png"_s, u"webp"_s};
    snapshot.sortingMode = 3;
    snapshot.folderSortingMode = 2;
    snapshot.iconSize = kLargeIconSize;
    snapshot.masonryEnabled = true;
    manager.saveActiveTabSnapshot(snapshot);

    const int dupIdx = manager.duplicateTab(0);
    QCOMPARE(dupIdx, 1);
    QCOMPARE(manager.count(), 3);
    const std::optional<TabState> dupTab = manager.tabs()->tabAt(dupIdx);
    QVERIFY(dupTab.has_value());
    QCOMPARE(dupTab->path, normalizeTabPath(exportsDir));
    QCOMPARE(dupTab->nameFilter, u"portrait"_s);
    QCOMPARE(dupTab->formatFilter, QStringList({u"png"_s, u"webp"_s}));
    QCOMPARE(dupTab->sortingMode, 3);
    QCOMPARE(dupTab->folderSortingMode, 2);
    QCOMPARE(dupTab->iconSize, kLargeIconSize);
    QCOMPARE(dupTab->masonryEnabled, true);

    // Copy folder path uses native Windows separators.
    manager.copyTabPath(dupIdx);
    QCOMPARE(QGuiApplication::clipboard()->text(), QDir::toNativeSeparators(exportsDir));
}

void FolderTabsTests::tabManager_moveTabPreservesActiveAndOrder() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QStringList dirs;
    for (int i = 0; i < 4; ++i) {
        const QString d = temp.filePath(u"Dir%1"_s.arg(i));
        QVERIFY(QDir().mkpath(d));
        dirs.append(d);
    }

    TabManager manager(dirs.at(0));
    manager.initializeWithPath(dirs.at(0));
    for (int i = 1; i < dirs.size(); ++i)
        manager.openPathInNewTab(dirs.at(i));

    manager.activateTab(1);
    const quint64 activeId = manager.activeTabId();
    QSignalSpy loadSpy(&manager, &TabManager::tabLoadRequested);

    // Invalid moves return false and leave state untouched.
    QVERIFY(!manager.moveTab(-1, 2));
    QVERIFY(!manager.moveTab(0, 99));
    QVERIFY(!manager.moveTab(2, 2));
    QCOMPARE(manager.activeTabId(), activeId);
    QCOMPARE(loadSpy.count(), 0);

    // Move active tab from index 1 -> index 3.
    QVERIFY(manager.moveTab(1, 3));
    QCOMPARE(manager.activeIndex(), 3);
    QCOMPARE(manager.activeTabId(), activeId);
    QCOMPARE(loadSpy.count(), 0);

    // Move active tab back from index 3 -> index 1.
    QVERIFY(manager.moveTab(3, 1));
    QCOMPARE(manager.activeIndex(), 1);
    QCOMPARE(manager.activeTabId(), activeId);
    QCOMPARE(loadSpy.count(), 0);

    // Move inactive tab left-to-right across active (0 -> 3): active shifts 1 -> 0.
    QVERIFY(manager.moveTab(0, 3));
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.activeTabId(), activeId);
    QCOMPARE(loadSpy.count(), 0);

    // Move inactive tab right-to-left across active (3 -> 0) after activating index 2.
    manager.activateTab(2);
    const quint64 thirdId = manager.activeTabId();
    loadSpy.clear();
    QVERIFY(manager.moveTab(3, 0));
    QCOMPARE(manager.activeIndex(), 3);
    QCOMPARE(manager.activeTabId(), thirdId);
    QCOMPARE(loadSpy.count(), 0);

    // Ctrl+1 follows new visual order immediately.
    manager.activateTabByNumber(1);
    QCOMPARE(manager.activeIndex(), 0);
}

void FolderTabsTests::tabManager_independentTabStateSaveAndRestore() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"SetA"_s);
    const QString dirB = temp.filePath(u"SetB"_s);
    const QString subA = temp.filePath(u"SetA/Child"_s);
    QVERIFY(QDir().mkpath(subA));
    QVERIFY(QDir().mkpath(dirB));

    TabActiveSnapshot liveSnapshot;
    liveSnapshot.nameFilter = u"render"_s;
    liveSnapshot.formatFilter = {u"exr"_s};
    liveSnapshot.sortingMode = 4;
    liveSnapshot.folderSortingMode = 1;
    liveSnapshot.iconSize = kLargeIconSize;
    liveSnapshot.masonryEnabled = true;
    liveSnapshot.scrollAnchorPath = dirA + u"/anchor.png"_s;
    liveSnapshot.scrollFallbackY = kScrollPositionA;
    liveSnapshot.selectedPaths = {dirA + u"/sel1.png"_s, dirA + u"/sel2.png"_s};

    TabManager manager(dirA);
    manager.setSnapshotProvider([&liveSnapshot]() { return liveSnapshot; });
    manager.initializeWithPath(dirA);
    manager.setActiveTabNavigationStacks({temp.path()}, {subA});

    TabState restoredTab;
    connect(&manager, &TabManager::tabLoadRequested, this,
            [&restoredTab](quint64, const TabState &tab) { restoredTab = tab; });

    // Switch to new tab B -> liveSnapshot is captured onto tab A.
    manager.openPathInNewTab(dirB);
    QCOMPARE(manager.activeIndex(), 1);
    QCOMPARE(restoredTab.path, normalizeTabPath(dirB));

    liveSnapshot.nameFilter = u"draft"_s;
    liveSnapshot.formatFilter = {u"jpg"_s};
    liveSnapshot.sortingMode = 1;
    liveSnapshot.folderSortingMode = 0;
    liveSnapshot.iconSize = kSmallIconSize;
    liveSnapshot.masonryEnabled = false;
    liveSnapshot.scrollAnchorPath.clear();
    liveSnapshot.scrollFallbackY = kScrollPositionB;
    liveSnapshot.selectedPaths.clear();

    // Switching back to tab A saves B and loads A's independent state.
    manager.activateTab(0);
    QCOMPARE(restoredTab.nameFilter, u"render"_s);
    QCOMPARE(restoredTab.formatFilter, QStringList({u"exr"_s}));
    QCOMPARE(restoredTab.sortingMode, 4);
    QCOMPARE(restoredTab.folderSortingMode, 1);
    QCOMPARE(restoredTab.iconSize, kLargeIconSize);
    QCOMPARE(restoredTab.masonryEnabled, true);
    QCOMPARE(restoredTab.scrollAnchorPath, normalizeTabPath(dirA + u"/anchor.png"_s));
    QCOMPARE(restoredTab.scrollFallbackY, kScrollPositionA);
    QCOMPARE(restoredTab.selectedPaths.size(), 2);
    QCOMPARE(restoredTab.backStack, QStringList({temp.path()}));
    QCOMPARE(restoredTab.forwardStack, QStringList({subA}));
}

void FolderTabsTests::tabManager_thirtyTabsNavigationAndFilter() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    QStringList dirs;
    dirs.reserve(kThirtyTabCount);
    for (int i = 0; i < kThirtyTabCount; ++i) {
        const QString d = temp.filePath(u"Folder_%1"_s.arg(i, 2, 10, u'0'));
        QVERIFY(QDir().mkpath(d));
        dirs.append(d);
    }

    TabManager manager(dirs.first());
    manager.initializeWithPath(dirs.first());
    for (int i = 1; i < kThirtyTabCount; ++i)
        manager.openPathInNewTab(dirs.at(i));

    QCOMPARE(manager.count(), kThirtyTabCount);
    QCOMPARE(manager.activeIndex(), kThirtyTabCount - 1);

    // Cyclic next/prev across 30 tabs.
    manager.activateNextTab();
    QCOMPARE(manager.activeIndex(), 0);
    manager.activatePreviousTab();
    QCOMPARE(manager.activeIndex(), kThirtyTabCount - 1);

    // Ctrl+5 selects index 4; Ctrl+9 selects the last tab (index 29).
    manager.activateTabByNumber(kShortcutTargetFifth);
    QCOMPARE(manager.activeIndex(), kShortcutTargetFifth - 1);
    manager.activateTabByNumber(kShortcutTargetLast);
    QCOMPARE(manager.activeIndex(), kThirtyTabCount - 1);

    // All-tabs filter matches title and native path.
    manager.setSearchQuery(u"Folder_17"_s);
    QCOMPARE(manager.filteredTabs()->rowCount(), 1);
    QCOMPARE(manager.filteredTabs()->index(0, 0).data(TabModel::TitleRole).toString(),
             u"Folder_17"_s);
    manager.setSearchQuery(QDir::toNativeSeparators(dirs.at(5)));
    QCOMPARE(manager.filteredTabs()->rowCount(), 1);
    manager.setSearchQuery({});
    QCOMPARE(manager.filteredTabs()->rowCount(), kThirtyTabCount);
}

void FolderTabsTests::tabManager_hideWhenSingleTabVisibility() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"One"_s);
    const QString dirB = temp.filePath(u"Two"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));

    // Default: always visible even with 1 tab.
    TabManager manager(dirA, false);
    manager.initializeWithPath(dirA);
    QCOMPARE(manager.hideWhenSingleTab(), false);
    QCOMPARE(manager.tabBarVisible(), true);

    // Enable auto-hide: hidden when count == 1.
    manager.setHideWhenSingleTab(true);
    QCOMPARE(manager.tabBarVisible(), false);

    // Opening 2nd tab reveals bar automatically.
    manager.openPathInNewTab(dirB);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.tabBarVisible(), true);

    // Closing back down to 1 tab hides it again.
    manager.closeActiveTab();
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.tabBarVisible(), false);
}

void FolderTabsTests::tabManager_sessionPersistenceAndMissingFolderRecovery() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"PersistA"_s);
    const QString dirB = temp.filePath(u"PersistB"_s);
    const QString missingDir = temp.filePath(u"GoneFolder"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(missingDir));

    TabManager writer(dirA);
    writer.initializeWithPath(dirA);
    writer.openPathInNewTab(missingDir);
    writer.openPathInNewTab(dirB);
    QVERIFY(writer.moveTab(2, 1)); // Order is now A, B, GoneFolder.
    writer.activateTab(1);         // Active is B.
    TabActiveSnapshot snapB;
    snapB.nameFilter = u"saved"_s;
    snapB.masonryEnabled = true;
    writer.saveActiveTabSnapshot(snapB);

    const QByteArray json = writer.exportSession().toJson();
    QVERIFY(!json.isEmpty());
    const std::optional<TabSessionData> parsed = TabSessionData::fromJson(json);
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->tabs.size(), 3);
    QCOMPARE(parsed->activeIndex, 1);
    QCOMPARE(parsed->tabs.at(1).path, normalizeTabPath(dirB));

    // Remove GoneFolder before restoring.
    QVERIFY(QDir(missingDir).removeRecursively());

    TabManager reader(dirA);
    reader.restoreSession(*parsed, true);
    QCOMPARE(reader.count(), 3);
    QCOMPARE(reader.activeIndex(), 1);
    QCOMPARE(reader.activeTabHasError(), false);
    QCOMPARE(reader.tabs()->tabAt(1)->masonryEnabled, true);
    QCOMPARE(reader.tabs()->tabAt(1)->nameFilter, u"saved"_s);

    // Missing tab has error flag + message without breaking healthy tabs.
    const std::optional<TabState> errorTab = reader.tabs()->tabAt(2);
    QVERIFY(errorTab.has_value());
    QVERIFY(errorTab->hasError);
    QVERIFY(!errorTab->errorMessage.isEmpty());

    // Activating the broken tab exposes error to FolderView; Retry recovers after recreation.
    reader.activateTab(2);
    QCOMPARE(reader.activeTabHasError(), true);
    QVERIFY(!reader.activeTabErrorMessage().isEmpty());
    QVERIFY(QDir().mkpath(missingDir));
    reader.retryActiveTab();
    QCOMPARE(reader.activeTabHasError(), false);
}

void FolderTabsTests::settings_persistsTabSessionAndSingleTabBarOption() {
    Settings *s = Settings::getInstance();
    QVERIFY(s != nullptr);

    const bool oldHide = s->hideTabBarWhenSingle();
    const bool oldOpenInBackground = s->openTabsInBackground();
    const QByteArray oldSession = s->folderTabSession();

    s->setHideTabBarWhenSingle(true);
    QCOMPARE(s->hideTabBarWhenSingle(), true);
    s->setOpenTabsInBackground(false);
    QCOMPARE(s->openTabsInBackground(), false);
    s->setOpenTabsInBackground(true);
    QCOMPARE(s->openTabsInBackground(), true);

    TabSessionData session;
    session.tabs = {TabState{.id = 1, .path = u"C:/TempA"_s},
                    TabState{.id = 2, .path = u"D:/TempB"_s}};
    session.activeIndex = 1;
    const QByteArray payload = session.toJson();
    s->setFolderTabSession(payload);
    QCOMPARE(s->folderTabSession(), payload);

    // Restore prior test settings state.
    s->setHideTabBarWhenSingle(oldHide);
    s->setOpenTabsInBackground(oldOpenInBackground);
    s->setFolderTabSession(oldSession);
}

void FolderTabsTests::shortcutRules_folderTabShortcutsPreserveViewerCtrlW() {
    QVERIFY(!Actions::categoriesOverlap(ActionCategory::FolderView, ActionCategory::Viewer));

    ShortcutMap shortcuts;
    shortcuts.insert(u"Ctrl+W"_s, u"setWallpaper"_s);

    ShortcutMap defaults;
    defaults.insert(u"Ctrl+T"_s, u"folderNewTab"_s);
    defaults.insert(u"Ctrl+W"_s, u"folderCloseTab"_s);
    defaults.insert(u"Ctrl+Tab"_s, u"folderNextTab"_s);
    defaults.insert(u"Ctrl+Shift+Tab"_s, u"folderPrevTab"_s);
    defaults.insert(u"Ctrl+1"_s, u"folderTab1"_s);
    defaults.insert(u"Ctrl+9"_s, u"folderTab9"_s);

    QVERIFY(ShortcutRules::mergeMissingDefaults(defaults, shortcuts));

    // Ctrl+W stays setWallpaper in Viewer and runs folderCloseTab in FolderView.
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+W"_s, false), u"setWallpaper"_s);
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+W"_s, true), u"folderCloseTab"_s);

    // Folder tab shortcuts are scoped to FolderView.
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+T"_s, true), u"folderNewTab"_s);
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+Tab"_s, true), u"folderNextTab"_s);
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+Shift+Tab"_s, true), u"folderPrevTab"_s);
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+1"_s, true), u"folderTab1"_s);
    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+9"_s, true), u"folderTab9"_s);

    QCOMPARE(ShortcutRules::actionFor(shortcuts, u"Ctrl+T"_s, false), QString());
}

void FolderTabsTests::tabManager_activateFirstFilteredAndExternalBackStackIsolation() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"Alpha"_s);
    const QString prevA = temp.filePath(u"AlphaPrev"_s);
    const QString dirB = temp.filePath(u"Beta"_s);
    const QString dirC = temp.filePath(u"Gamma"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(prevA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(dirC));

    TabManager manager(dirA);
    manager.initializeWithPath(dirA);
    manager.setActiveTabNavigationStacks({prevA}, {});
    manager.openPathInNewTab(dirB);
    manager.openPathInNewTab(dirC);
    QCOMPARE(manager.activeIndex(), 2);

    // Filtering then activating first match picks Beta and resets filter cleanly via UI later.
    manager.setSearchQuery(u"Beta"_s);
    QVERIFY(manager.activateFirstFilteredTab());
    QCOMPARE(manager.activeIndex(), 1);
    manager.setSearchQuery(u"NoSuchFolder"_s);
    QVERIFY(!manager.activateFirstFilteredTab());
    QCOMPARE(manager.activeIndex(), 1);
    manager.setSearchQuery({});

    // External open on a file's folder creates/activates its tab next to active (idx 2)
    // with requestLoad = false while leaving tab A's backStack isolated and tab D's empty.
    const QString dirD = temp.filePath(u"Delta"_s);
    QVERIFY(QDir().mkpath(dirD));
    const int idxD = manager.activateOrOpenExternalPath(dirD, false);
    QCOMPARE(idxD, 2);
    QVERIFY(manager.tabs()->tabAt(idxD)->backStack.isEmpty());
    QCOMPARE(manager.tabs()->tabAt(0)->backStack, QStringList({prevA}));
}

void FolderTabsTests::tabManager_openTabsInBackgroundPreservesActiveAndSkipsLoad() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"Alpha"_s);
    const QString dirB = temp.filePath(u"Beta"_s);
    const QString dirC = temp.filePath(u"Gamma"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(dirC));

    TabManager manager(dirA);
    manager.initializeWithPath(dirA);
    manager.setOpenTabsInBackground(true);
    QCOMPARE(manager.openTabsInBackground(), true);

    QSignalSpy loadSpy(&manager, &TabManager::tabLoadRequested);
    QSignalSpy activeChangedSpy(&manager, &TabManager::activeIndexChanged);
    QSignalSpy scrollSpy(&manager, &TabManager::scrollToTabRequested);
    QSignalSpy sessionSpy(&manager, &TabManager::sessionChanged);

    const quint64 activeIdBefore = manager.activeTabId();
    const int idxB = manager.openPathInNewTab(dirB);
    QCOMPARE(idxB, 1);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.activeTabId(), activeIdBefore);
    QCOMPARE(manager.activeTabPath(), QDir::toNativeSeparators(dirA));
    QCOMPARE(loadSpy.count(), 0);
    QCOMPARE(activeChangedSpy.count(), 0);
    QCOMPARE(scrollSpy.count(), 1);
    QCOMPARE(scrollSpy.at(0).at(0).toInt(), 1);
    QCOMPARE(sessionSpy.count(), 1);

    // Deduplicating an existing inactive tab in background mode keeps focus on active tab.
    const int dedupIdx = manager.openPathInNewTab(dirB);
    QCOMPARE(dedupIdx, 1);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(loadSpy.count(), 0);

    // Explicit Ctrl+T / '+' creation still switches to the new tab.
    const int idxC = manager.createNewTab();
    QCOMPARE(idxC, 1);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.activeIndex(), 1);
    QCOMPARE(loadSpy.count(), 1);
}

void FolderTabsTests::folderGridController_applyGlobalSettingsPreservesPerTabView() {
    UiSettingsSnapshot initial;
    initial.folderView.iconSize = kLargeIconSize;
    initial.folderView.masonry = true;
    initial.folderView.placesPanel = false;
    initial.folderView.hideTabBarWhenSingle = false;

    ThumbnailListModel model;
    FolderGridController grid(model, initial);
    QCOMPARE(grid.masonryEnabled(), true);
    QCOMPARE(grid.iconSize(), kLargeIconSize);

    UiSettingsSnapshot updatedGlobal = initial;
    updatedGlobal.folderView.iconSize = kSmallIconSize;
    updatedGlobal.folderView.masonry = false;
    updatedGlobal.folderView.placesPanel = true;
    updatedGlobal.folderView.hideTabBarWhenSingle = true;
    grid.applyGlobalSettings(updatedGlobal);

    // Per-tab masonry & iconSize remain isolated from global defaults.
    QCOMPARE(grid.masonryEnabled(), true);
    QCOMPARE(grid.iconSize(), kLargeIconSize);

    QSignalSpy masonrySpy(&grid, &FolderGridController::masonryEnabledChanged);
    grid.setMasonryEnabled(false);
    QCOMPARE(masonrySpy.count(), 1);
    QCOMPARE(grid.masonryEnabled(), false);

    // FolderViewController::applyTabState scopes isApplyingTabState() around masonry toggle.
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString home = temp.filePath(u"Home"_s);
    QVERIFY(QDir().mkpath(home));
    FolderViewController view(grid, updatedGlobal, home);
    bool sawApplyingDuringSignal = false;
    QObject::connect(&grid, &FolderGridController::masonryEnabledChanged, &view,
                     [&view, &sawApplyingDuringSignal]() {
                         sawApplyingDuringSignal = view.isApplyingTabState();
                     });
    TabState incoming;
    incoming.id = 1;
    incoming.path = home;
    incoming.masonryEnabled = true;
    incoming.iconSize = kSmallIconSize;
    view.applyTabState(incoming);
    QVERIFY(sawApplyingDuringSignal);
    QVERIFY(!view.isApplyingTabState());

    // Error-state tab preserves scrollAnchorPath, scrollFallbackY, and selectedPaths
    // across saveActiveTabSnapshot() and exportSession().
    TabManager manager(home);
    manager.setSnapshotProvider([]() -> TabActiveSnapshot {
        return {
            .scrollAnchorPath = {},
            .scrollFallbackY = 0.0,
            .selectedPaths = {},
            .hasSelectionAndAnchor = false,
        };
    });
    manager.initializeWithPath(home);
    TabActiveSnapshot initialScroll;
    initialScroll.scrollAnchorPath = home + u"/anchor.png"_s;
    initialScroll.scrollFallbackY = kScrollPositionA;
    initialScroll.selectedPaths = {home + u"/anchor.png"_s};
    manager.saveActiveTabSnapshot(initialScroll);
    manager.setTabError(manager.activeTabId(), true, u"missing"_s);

    manager.captureActiveTabState();
    const TabSessionData exported = manager.exportSession();
    QCOMPARE(exported.tabs.size(), 1);
    QCOMPARE(exported.tabs.at(0).scrollFallbackY, kScrollPositionA);
    QCOMPARE(exported.tabs.at(0).scrollAnchorPath, normalizeTabPath(home + u"/anchor.png"_s));
    QCOMPARE(exported.tabs.at(0).selectedPaths, QStringList({home + u"/anchor.png"_s}));
}

int runFolderTabsTests(int argc, char **argv) {
    FolderTabsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_foldertabs.moc"
