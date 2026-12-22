#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "components/actionmanager/shortcutmap.h"
#include "components/foldertabs/tabdropvalidation.h"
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
    void tabManager_thirtyTabsNavigation();
    void tabManager_hideWhenSingleTabVisibility();
    void tabManager_sessionPersistenceAndMissingFolderRecovery();
    void settings_persistsTabSessionAndSingleTabBarOption();
    void shortcutRules_folderTabShortcutsPreserveViewerCtrlW();
    void tabManager_externalOpenBackStackIsolation();
    void tabManager_openTabsInBackgroundPreservesActiveAndSkipsLoad();
    void folderGridController_applyGlobalSettingsUpdatesSharedView();
    void tabDrop_validationRulesAndErrorRejection();
    void tabDrop_actionResolutionWithModifiers();
    void tabDrop_stripFolderClassificationAndDeduplication();
    void tabManager_openPathInNewTabAt();
    void folderViewController_tabDropDispatchAndPendingMenuCancellation();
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

    // External open also deduplicates case-insensitively without mutating history.
    QCOMPARE(manager.activateOrOpenExternalPath(variantPath, false), 0);
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.activeIndex(), 0);
    QVERIFY(manager.tabs()->tabAt(0)->backStack.isEmpty());

    // Duplicate tab copies name filter without deduplicating.
    TabActiveSnapshot snapshot;
    snapshot.nameFilter = u"portrait"_s;
    manager.saveActiveTabSnapshot(snapshot);

    const int dupIdx = manager.duplicateTab(0);
    QCOMPARE(dupIdx, 1);
    QCOMPARE(manager.count(), 3);
    const std::optional<TabState> dupTab = manager.tabs()->tabAt(dupIdx);
    QVERIFY(dupTab.has_value());
    QCOMPARE(dupTab->path, normalizeTabPath(exportsDir));
    QCOMPARE(dupTab->nameFilter, u"portrait"_s);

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
    liveSnapshot.scrollAnchorPath.clear();
    liveSnapshot.scrollFallbackY = kScrollPositionB;
    liveSnapshot.selectedPaths.clear();

    // Switching back to tab A saves B and loads A's independent state.
    manager.activateTab(0);
    QCOMPARE(restoredTab.nameFilter, u"render"_s);
    QCOMPARE(restoredTab.scrollAnchorPath, normalizeTabPath(dirA + u"/anchor.png"_s));
    QCOMPARE(restoredTab.scrollFallbackY, kScrollPositionA);
    QCOMPARE(restoredTab.selectedPaths.size(), 2);
    QCOMPARE(restoredTab.backStack, QStringList({temp.path()}));
    QCOMPARE(restoredTab.forwardStack, QStringList({subA}));
}

void FolderTabsTests::tabManager_thirtyTabsNavigation() {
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
    const bool oldRememberLastSession = s->rememberLastSession();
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
    s->setRememberLastSession(true);
    QCOMPARE(s->rememberLastSession(), true);
    s->setFolderTabSession(payload);
    QCOMPARE(s->folderTabSession(), payload);

    s->setRememberLastSession(false);
    QCOMPARE(s->rememberLastSession(), false);
    QVERIFY(s->folderTabSession().isEmpty());

    // Restore prior test settings state.
    s->setHideTabBarWhenSingle(oldHide);
    s->setOpenTabsInBackground(oldOpenInBackground);
    s->setRememberLastSession(oldRememberLastSession);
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

void FolderTabsTests::tabManager_externalOpenBackStackIsolation() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"Alpha"_s);
    const QString prevA = temp.filePath(u"AlphaPrev"_s);
    const QString fwdA = temp.filePath(u"AlphaFwd"_s);
    const QString dirB = temp.filePath(u"Beta"_s);
    const QString prevB = temp.filePath(u"BetaPrev"_s);
    const QString fwdB = temp.filePath(u"BetaFwd"_s);
    const QString dirC = temp.filePath(u"Gamma"_s);
    const QString prevC = temp.filePath(u"GammaPrev"_s);
    const QString fwdC = temp.filePath(u"GammaFwd"_s);
    const QString dirD = temp.filePath(u"Delta"_s);
    const QString dirD2 = temp.filePath(u"DeltaTwo"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(prevA));
    QVERIFY(QDir().mkpath(fwdA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(prevB));
    QVERIFY(QDir().mkpath(fwdB));
    QVERIFY(QDir().mkpath(dirC));
    QVERIFY(QDir().mkpath(prevC));
    QVERIFY(QDir().mkpath(fwdC));
    QVERIFY(QDir().mkpath(dirD));
    QVERIFY(QDir().mkpath(dirD2));

    TabActiveSnapshot liveSnapshot;
    liveSnapshot.scrollAnchorPath = dirB + u"/anchor.png"_s;
    liveSnapshot.scrollFallbackY = kScrollPositionA;
    liveSnapshot.selectedPaths = {dirB + u"/anchor.png"_s};
    liveSnapshot.nameFilter = u"portrait"_s;

    TabManager manager(dirA, true);
    manager.setSnapshotProvider([&liveSnapshot]() { return liveSnapshot; });
    manager.initializeWithPath(dirA);
    manager.setActiveTabNavigationStacks({prevA}, {fwdA});
    manager.openPathInNewTab(dirB);
    manager.setActiveTabNavigationStacks({prevB}, {fwdB});
    manager.openPathInNewTab(dirC);
    manager.setActiveTabNavigationStacks({prevC}, {fwdC});
    QCOMPARE(manager.activeIndex(), 2);

    manager.activateTab(1);
    QCOMPARE(manager.activeIndex(), 1);
    const quint64 activeTabIdBefore = manager.activeTabId();
    QCOMPARE(manager.tabs()->tabAt(1)->nameFilter, u"portrait"_s);

    QSignalSpy loadSpy(&manager, &TabManager::tabLoadRequested);
    QSignalSpy scrollSpy(&manager, &TabManager::scrollToTabRequested);
    QSignalSpy sessionSpy(&manager, &TabManager::sessionChanged);

    // 1) External open on a new folder reuses the active tab without increasing count,
    //    pushes the previous folder onto backStack, clears forwardStack, nameFilter,
    //    and scroll/selection, emits sessionChanged, and skips tabLoadRequested when
    //    requestLoad=false.
    const int idxD = manager.activateOrOpenExternalPath(dirD, false);
    QCOMPARE(idxD, 1);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.activeIndex(), 1);
    QCOMPARE(manager.activeTabId(), activeTabIdBefore);
    QCOMPARE(loadSpy.count(), 0);
    QCOMPARE(scrollSpy.count(), 1);
    QCOMPARE(scrollSpy.at(0).at(0).toInt(), 1);
    QCOMPARE(sessionSpy.count(), 1);

    const std::optional<TabState> tabD = manager.tabs()->tabAt(1);
    QVERIFY(tabD.has_value());
    QCOMPARE(tabD->path, normalizeTabPath(dirD));
    QCOMPARE(tabD->backStack, QStringList({prevB, normalizeTabPath(dirB)}));
    QVERIFY(tabD->forwardStack.isEmpty());
    QVERIFY(tabD->nameFilter.isEmpty());
    QVERIFY(tabD->scrollAnchorPath.isEmpty());
    QCOMPARE(tabD->scrollFallbackY, 0.0);
    QVERIFY(tabD->selectedPaths.isEmpty());

    // Inactive tabs' histories stay untouched.
    QCOMPARE(manager.tabs()->tabAt(0)->backStack, QStringList({prevA}));
    QCOMPARE(manager.tabs()->tabAt(0)->forwardStack, QStringList({fwdA}));
    QCOMPARE(manager.tabs()->tabAt(2)->backStack, QStringList({prevC}));
    QCOMPARE(manager.tabs()->tabAt(2)->forwardStack, QStringList({fwdC}));

    // 2) External open with requestLoad=true emits one load request on the reused tab
    //    and clears the active tab's name filter again.
    manager.saveActiveTabSnapshot({
        .hasSelectionAndAnchor = false,
        .nameFilter = u"landscape"_s,
    });
    QCOMPARE(manager.tabs()->tabAt(1)->nameFilter, u"landscape"_s);
    const int idxD2 = manager.activateOrOpenExternalPath(dirD2, true);
    QCOMPARE(idxD2, 1);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(loadSpy.count(), 1);
    QCOMPARE(loadSpy.at(0).at(0).value<quint64>(), activeTabIdBefore);
    const TabState loadedTab = loadSpy.at(0).at(1).value<TabState>();
    QCOMPARE(loadedTab.id, activeTabIdBefore);
    QCOMPARE(loadedTab.path, normalizeTabPath(dirD2));
    QVERIFY(loadedTab.nameFilter.isEmpty());
    QCOMPARE(loadedTab.backStack,
             QStringList({prevB, normalizeTabPath(dirB), normalizeTabPath(dirD)}));

    // 3) External open on a folder already open in a sibling tab switches to it
    //    without altering the source tab's history or the target tab's history.
    const QStringList sourceBackBefore = manager.tabs()->tabAt(1)->backStack;
    const int idxA = manager.activateOrOpenExternalPath(dirA, false);
    QCOMPARE(idxA, 0);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.tabs()->tabAt(1)->backStack, sourceBackBefore);
    QVERIFY(manager.tabs()->tabAt(1)->forwardStack.isEmpty());
    QCOMPARE(manager.tabs()->tabAt(0)->backStack, QStringList({prevA}));
    QCOMPARE(manager.tabs()->tabAt(0)->forwardStack, QStringList({fwdA}));

    // 4) External open when no tabs exist creates exactly one tab and keeps the bar hidden
    //    when hideWhenSingleTab is enabled.
    TabManager emptyManager(dirA, true);
    QCOMPARE(emptyManager.count(), 0);
    QCOMPARE(emptyManager.activateOrOpenExternalPath(dirD, false), 0);
    QCOMPARE(emptyManager.count(), 1);
    QCOMPARE(emptyManager.activeIndex(), 0);
    QCOMPARE(emptyManager.activeTabPath(), QDir::toNativeSeparators(dirD));
    QVERIFY(emptyManager.tabs()->tabAt(0)->backStack.isEmpty());
    QVERIFY(emptyManager.tabs()->tabAt(0)->forwardStack.isEmpty());
    QCOMPARE(emptyManager.tabBarVisible(), false);

    // Navigating again in the single tab still keeps count == 1 and the bar hidden.
    QCOMPARE(emptyManager.activateOrOpenExternalPath(dirA, false), 0);
    QCOMPARE(emptyManager.count(), 1);
    QCOMPARE(emptyManager.tabs()->tabAt(0)->backStack, QStringList({normalizeTabPath(dirD)}));
    QCOMPARE(emptyManager.tabBarVisible(), false);

    // 5) Reusing an error-state tab clears both hasError and errorMessage and emits
    //    sessionChanged without adding consecutive duplicates to backStack.
    emptyManager.setTabError(emptyManager.activeTabId(), true, u"Folder missing"_s);
    QVERIFY(emptyManager.activeTabHasError());
    emptyManager.setActiveTabNavigationStacks({normalizeTabPath(dirA)}, {normalizeTabPath(dirB)});
    QSignalSpy emptySessionSpy(&emptyManager, &TabManager::sessionChanged);
    QCOMPARE(emptyManager.activateOrOpenExternalPath(dirD2, false), 0);
    QCOMPARE(emptyManager.count(), 1);
    QVERIFY(!emptyManager.activeTabHasError());
    QVERIFY(emptyManager.activeTabErrorMessage().isEmpty());
    QCOMPARE(emptyManager.tabs()->tabAt(0)->backStack, QStringList({normalizeTabPath(dirA)}));
    QVERIFY(emptyManager.tabs()->tabAt(0)->forwardStack.isEmpty());
    QCOMPARE(emptySessionSpy.count(), 1);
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

void FolderTabsTests::folderGridController_applyGlobalSettingsUpdatesSharedView() {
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

    // Masonry & iconSize are shared across all tabs and follow global settings.
    QCOMPARE(grid.masonryEnabled(), false);
    QCOMPARE(grid.iconSize(), kSmallIconSize);

    // FolderViewController::applyTabState updates only per-tab name filter and path
    // without overriding shared masonry/iconSize/sorting/formatFilter settings.
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString home = temp.filePath(u"Home"_s);
    QVERIFY(QDir().mkpath(home));
    FolderViewController view(grid, updatedGlobal, home);
    view.setSortingMode(SettingsEnums::SortingMode::SizeDescending);
    view.setFolderSortingMode(SettingsEnums::SortingMode::Time);
    view.formatFilter()->setCheckedExtensions({u"png"_s});
    grid.setMasonryEnabled(true);
    grid.setIconSize(kLargeIconSize);

    TabState incoming;
    incoming.id = 1;
    incoming.path = home;
    incoming.nameFilter = u"portrait"_s;
    QSignalSpy masonrySpy(&grid, &FolderGridController::masonryEnabledChanged);
    QSignalSpy nameFilterSelectedSpy(&view, &FolderViewController::nameFilterSelected);
    view.applyTabState(incoming);
    QCOMPARE(masonrySpy.count(), 0);
    QCOMPARE(nameFilterSelectedSpy.count(), 0);
    QCOMPARE(view.nameFilter(), u"portrait"_s);
    QCOMPARE(grid.masonryEnabled(), true);
    QCOMPARE(grid.iconSize(), kLargeIconSize);
    QCOMPARE(view.sortingMode(), static_cast<int>(SettingsEnums::SortingMode::SizeDescending));
    QCOMPARE(view.folderSortingMode(), static_cast<int>(SettingsEnums::SortingMode::Time));
    QCOMPARE(view.formatFilter()->checkedExtensions(), QStringList({u"png"_s, u"apng"_s}));

    // Legacy JSON containing removed per-tab view keys still restores cleanly.
    const QByteArray legacyJson =
        QByteArrayLiteral(R"({"version":1,"activeIndex":0,"tabs":[{"path":")") +
        normalizeTabPath(home).toUtf8() +
        QByteArrayLiteral(
            R"(","sortingMode":3,"folderSortingMode":2,"iconSize":512,"masonryEnabled":true,"formatFilter":["png"],"nameFilter":"legacy"}]})");
    const std::optional<TabSessionData> legacySession = TabSessionData::fromJson(legacyJson);
    QVERIFY(legacySession.has_value());
    QCOMPARE(legacySession->tabs.size(), 1);
    QCOMPARE(legacySession->tabs.at(0).nameFilter, u"legacy"_s);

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

void FolderTabsTests::tabDrop_validationRulesAndErrorRejection() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString workDir = temp.filePath(u"Work"_s);
    const QString subDir = temp.filePath(u"Work/Sub"_s);
    const QString workshopDir = temp.filePath(u"Workshop"_s);
    const QString destDir = temp.filePath(u"Dest"_s);
    const QString missingDir = temp.filePath(u"Missing"_s);
    QVERIFY(QDir().mkpath(workDir));
    QVERIFY(QDir().mkpath(subDir));
    QVERIFY(QDir().mkpath(workshopDir));
    QVERIFY(QDir().mkpath(destDir));

    const QString workFile = workDir + u"/photo.png"_s;
    {
        QFile f(workFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("img");
    }

    TabManager manager(workDir);
    manager.initializeWithPath(workDir);
    const int destIdx = manager.openPathInNewTab(destDir);       // idx 1
    const int dupWorkIdx = manager.duplicateTab(0);               // idx 1 (Work duplicate)
    Q_UNUSED(dupWorkIdx);
    const int subIdx = manager.openPathInNewTab(subDir);          // Work/Sub
    const int workshopIdx = manager.openPathInNewTab(workshopDir); // Workshop
    const int missingIdx = manager.openPathInNewTab(missingDir);  // Missing
    manager.setTabError(manager.tabs()->tabAt(missingIdx)->id, true, u"missing"_s);

    const QList<QUrl> workFileUrl = {QUrl::fromLocalFile(workFile)};
    const int currentDestIdx = manager.tabs()->indexOfPath(destDir);
    const int currentWorkIdx = 0;
    const int currentDupWorkIdx = 1;

    // Valid file -> different tab allowed.
    const TabDropValidationResult validRes = manager.validateDropOnTab(currentDestIdx, workFileUrl);
    QVERIFY(validRes.valid);
    QCOMPARE(tabPathKey(validRes.destinationDir), tabPathKey(destDir));
    QCOMPARE(validRes.transferPaths, QStringList({normalizeTabPath(workFile)}));

    // Reject drop onto tab with hasError == true.
    QVERIFY(!manager.canDropOnTab(missingIdx, workFileUrl));

    // Reject drop onto tab whose folder does not exist even if hasError wasn't flagged yet.
    const QString deletedLaterDir = temp.filePath(u"DeletedLater"_s);
    QVERIFY(QDir().mkpath(deletedLaterDir));
    const int deletedIdx = manager.openPathInNewTab(deletedLaterDir);
    QVERIFY(QDir(deletedLaterDir).removeRecursively());
    QVERIFY(!manager.canDropOnTab(deletedIdx, workFileUrl));

    // Reject drop into same folder (case-insensitive, Windows separators, active tab and its duplicate).
    const QString upperNativeFile = QDir::toNativeSeparators(workFile).toUpper();
    const QList<QUrl> upperUrls = {QUrl::fromLocalFile(upperNativeFile)};
    QVERIFY(!manager.canDropOnTab(currentWorkIdx, upperUrls));
    QVERIFY(!manager.canDropOnTab(currentDupWorkIdx, upperUrls));

    // Reject dropping a folder onto itself or into its own descendant (e.g., Work -> Work/Sub).
    const QList<QUrl> workFolderUrl = {QUrl::fromLocalFile(QDir::toNativeSeparators(workDir) + u"\\"_s)};
    QVERIFY(!manager.canDropOnTab(currentWorkIdx, workFolderUrl));
    QVERIFY(!manager.canDropOnTab(currentDupWorkIdx, workFolderUrl));
    QVERIFY(!manager.canDropOnTab(subIdx, workFolderUrl));

    // Prefix-similar sibling folder ('Work' -> 'Workshop') is NOT an ancestor and must succeed.
    QVERIFY(manager.canDropOnTab(workshopIdx, workFolderUrl));

    // Windows read-only attribute on a directory (e.g. Pictures/Documents/custom icon folders)
    // must still allow drops into the tab.
    const QString readOnlyDir = temp.filePath(u"ReadOnlyDest"_s);
    QVERIFY(QDir().mkpath(readOnlyDir));
    const std::wstring readOnlyWide = QDir::toNativeSeparators(readOnlyDir).toStdWString();
    const DWORD originalAttrs = GetFileAttributesW(readOnlyWide.c_str());
    QVERIFY(originalAttrs != INVALID_FILE_ATTRIBUTES);
    QVERIFY(SetFileAttributesW(readOnlyWide.c_str(), originalAttrs | FILE_ATTRIBUTE_READONLY));
    const auto restoreAttrs = qScopeGuard([&]() {
        SetFileAttributesW(readOnlyWide.c_str(), originalAttrs);
    });
    TabState readOnlyTab;
    readOnlyTab.id = 99;
    readOnlyTab.path = readOnlyDir;
    const TabDropValidationResult readOnlyRes = validateTabDrop(readOnlyTab, workFileUrl);
    QVERIFY(readOnlyRes.valid);
    QCOMPARE(tabPathKey(readOnlyRes.destinationDir), tabPathKey(readOnlyDir));

    // Reject non-local URLs and non-existent local files.
    QVERIFY(!manager.canDropOnTab(currentDestIdx, {QUrl(u"https://example.com/a.png"_s)}));
    QVERIFY(!manager.canDropOnTab(currentDestIdx,
                                  {QUrl::fromLocalFile(workDir + u"/does_not_exist.png"_s)}));
    QVERIFY(!manager.canDropOnTab(currentDestIdx, {}));
}

void FolderTabsTests::tabDrop_actionResolutionWithModifiers() {
    QCOMPARE(resolveTabDropAction(DROP_ASK, Qt::NoModifier), ResolvedTabDropAction::Ask);
    QCOMPARE(resolveTabDropAction(DROP_ASK, Qt::ControlModifier), ResolvedTabDropAction::Copy);
    QCOMPARE(resolveTabDropAction(DROP_ASK, Qt::ShiftModifier), ResolvedTabDropAction::Move);

    QCOMPARE(resolveTabDropAction(DROP_COPY, Qt::NoModifier), ResolvedTabDropAction::Copy);
    QCOMPARE(resolveTabDropAction(DROP_COPY, Qt::ShiftModifier), ResolvedTabDropAction::Move);
    QCOMPARE(resolveTabDropAction(DROP_COPY, Qt::ControlModifier), ResolvedTabDropAction::Copy);

    QCOMPARE(resolveTabDropAction(DROP_MOVE, Qt::NoModifier), ResolvedTabDropAction::Move);
    QCOMPARE(resolveTabDropAction(DROP_MOVE, Qt::ControlModifier), ResolvedTabDropAction::Copy);
    QCOMPARE(resolveTabDropAction(DROP_MOVE, Qt::ShiftModifier), ResolvedTabDropAction::Move);

    // Holding both Ctrl and Shift falls back to configured default.
    QCOMPARE(resolveTabDropAction(DROP_ASK, Qt::ControlModifier | Qt::ShiftModifier),
             ResolvedTabDropAction::Ask);
}

void FolderTabsTests::tabDrop_stripFolderClassificationAndDeduplication() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString homeDir = temp.filePath(u"Home"_s);
    const QString tabOne = temp.filePath(u"TabOne"_s);
    const QString tabTwo = temp.filePath(u"TabTwo"_s);
    const QString folderA = temp.filePath(u"FolderA"_s);
    const QString folderB = temp.filePath(u"FolderB"_s);
    const QString folderX = temp.filePath(u"FolderX"_s);
    const QString folderY = temp.filePath(u"FolderY"_s);
    const QString folderZ = temp.filePath(u"FolderZ"_s);
    QVERIFY(QDir().mkpath(homeDir));
    QVERIFY(QDir().mkpath(tabOne));
    QVERIFY(QDir().mkpath(tabTwo));
    QVERIFY(QDir().mkpath(folderA));
    QVERIFY(QDir().mkpath(folderB));
    QVERIFY(QDir().mkpath(folderX));
    QVERIFY(QDir().mkpath(folderY));
    QVERIFY(QDir().mkpath(folderZ));

    const QString filePath = temp.filePath(u"image.png"_s);
    {
        QFile f(filePath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("img");
    }

    TabManager manager(homeDir);
    manager.initializeWithPath(homeDir);

    // Regular files and mixed (folder + file) lists are rejected on empty strip / '+'.
    QVERIFY(!manager.canDropFoldersOnStrip({QUrl::fromLocalFile(filePath)}));
    QVERIFY(!manager.canDropFoldersOnStrip(
        {QUrl::fromLocalFile(folderA), QUrl::fromLocalFile(filePath)}));
    QCOMPARE(manager.openDroppedFoldersInNewTabs({QUrl::fromLocalFile(filePath)}), 0);
    QCOMPARE(manager.count(), 1);

    // Folders open at the end in original order with case-insensitive deduplication.
    const QList<QUrl> folderUrls = {
        QUrl::fromLocalFile(folderA),
        QUrl::fromLocalFile(QDir::toNativeSeparators(folderA).toUpper() + u"\\"_s),
        QUrl::fromLocalFile(folderB),
        QUrl::fromLocalFile(homeDir),
    };
    QVERIFY(manager.canDropFoldersOnStrip(folderUrls));
    QCOMPARE(manager.openDroppedFoldersInNewTabs(folderUrls), 3);
    QCOMPARE(manager.count(), 3);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(homeDir));
    QCOMPARE(manager.tabs()->tabAt(1)->path, normalizeTabPath(folderA));
    QCOMPARE(manager.tabs()->tabAt(2)->path, normalizeTabPath(folderB));

    // With 3 open tabs and index 0 active, dropping multiple folders appends in original order
    // at indices 3 and 4 even when openTabsInBackground is enabled.
    TabManager bgManager(homeDir);
    bgManager.initializeWithPath(homeDir);
    QCOMPARE(bgManager.openPathInNewTab(tabOne), 1);
    QCOMPARE(bgManager.openPathInNewTab(tabTwo), 2);
    bgManager.activateTab(0);
    QCOMPARE(bgManager.activeIndex(), 0);
    bgManager.setOpenTabsInBackground(true);

    QSignalSpy scrollSpy(&bgManager, &TabManager::scrollToTabRequested);
    QCOMPARE(bgManager.openDroppedFoldersInNewTabs(
                 {QUrl::fromLocalFile(folderX), QUrl::fromLocalFile(folderY)}),
             2);
    QCOMPARE(bgManager.count(), 5);
    QCOMPARE(bgManager.activeIndex(), 0);
    QCOMPARE(bgManager.tabs()->tabAt(0)->path, normalizeTabPath(homeDir));
    QCOMPARE(bgManager.tabs()->tabAt(1)->path, normalizeTabPath(tabOne));
    QCOMPARE(bgManager.tabs()->tabAt(2)->path, normalizeTabPath(tabTwo));
    QCOMPARE(bgManager.tabs()->tabAt(3)->path, normalizeTabPath(folderX));
    QCOMPARE(bgManager.tabs()->tabAt(4)->path, normalizeTabPath(folderY));
    QCOMPARE(scrollSpy.count(), 2);
    QCOMPARE(scrollSpy.at(0).at(0).toInt(), 3);
    QCOMPARE(scrollSpy.at(1).at(0).toInt(), 4);

    // Regular openPathInNewTab still inserts immediately after the active tab (index 1).
    QCOMPARE(bgManager.openPathInNewTab(folderZ), 1);
    QCOMPARE(bgManager.count(), 6);
    QCOMPARE(bgManager.activeIndex(), 0);
    QCOMPARE(bgManager.tabs()->tabAt(1)->path, normalizeTabPath(folderZ));
    QCOMPARE(bgManager.tabs()->tabAt(4)->path, normalizeTabPath(folderX));
    QCOMPARE(bgManager.tabs()->tabAt(5)->path, normalizeTabPath(folderY));
}

void FolderTabsTests::tabManager_openPathInNewTabAt() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString homeDir = temp.filePath(u"Home"_s);
    const QString tabOne = temp.filePath(u"TabOne"_s);
    const QString tabTwo = temp.filePath(u"TabTwo"_s);
    const QString folderX = temp.filePath(u"FolderX"_s);
    const QString folderY = temp.filePath(u"FolderY"_s);
    const QString folderZ = temp.filePath(u"FolderZ"_s);
    QVERIFY(QDir().mkpath(homeDir));
    QVERIFY(QDir().mkpath(tabOne));
    QVERIFY(QDir().mkpath(tabTwo));
    QVERIFY(QDir().mkpath(folderX));
    QVERIFY(QDir().mkpath(folderY));
    QVERIFY(QDir().mkpath(folderZ));

    TabManager manager(homeDir);
    manager.initializeWithPath(homeDir);
    QCOMPARE(manager.openPathInNewTab(tabOne), 1);
    QCOMPARE(manager.openPathInNewTab(tabTwo), 2);
    manager.activateTab(0);
    manager.setOpenTabsInBackground(true);

    QSignalSpy scrollSpy(&manager, &TabManager::scrollToTabRequested);

    // Explicit insert at index 2 places FolderX between TabOne and TabTwo while preserving activeIndex.
    QCOMPARE(manager.openPathInNewTabAt(folderX, 2), 2);
    QCOMPARE(manager.count(), 4);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(manager.tabs()->tabAt(2)->path, normalizeTabPath(folderX));
    QCOMPARE(manager.tabs()->tabAt(3)->path, normalizeTabPath(tabTwo));
    QCOMPARE(scrollSpy.count(), 1);
    QCOMPARE(scrollSpy.last().at(0).toInt(), 2);

    // Existing tab path deduplicates without creating a duplicate.
    QCOMPARE(manager.openPathInNewTabAt(tabOne, 3), 1);
    QCOMPARE(manager.count(), 4);
    QCOMPARE(manager.activeIndex(), 0);
    QCOMPARE(scrollSpy.count(), 2);
    QCOMPARE(scrollSpy.last().at(0).toInt(), 1);

    // Out-of-range insert indices clamp to [0, count].
    QCOMPARE(manager.openPathInNewTabAt(folderY, -5), 0);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(folderY));
    QCOMPARE(manager.openPathInNewTabAt(folderZ, 999), 5);
    QCOMPARE(manager.tabs()->tabAt(5)->path, normalizeTabPath(folderZ));
}

void FolderTabsTests::folderViewController_tabDropDispatchAndPendingMenuCancellation() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dirA = temp.filePath(u"DirA"_s);
    const QString dirB = temp.filePath(u"DirB"_s);
    const QString dirC = temp.filePath(u"DirC"_s);
    const QString dirX = temp.filePath(u"DirX"_s);
    const QString dirY = temp.filePath(u"DirY"_s);
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(dirC));
    QVERIFY(QDir().mkpath(dirX));
    QVERIFY(QDir().mkpath(dirY));

    const QString fileA = dirA + u"/sample.png"_s;
    {
        QFile f(fileA);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("img");
    }

    UiSettingsSnapshot settings;
    settings.folderView.dropAction = SettingsEnums::FolderDropAction::Ask;
    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    FolderViewController view(grid, settings, dirA);

    TabManager manager(dirA);
    manager.initializeWithPath(dirA);
    manager.openPathInNewTab(dirB);
    manager.activateTab(0);
    view.setTabManager(&manager);

    QSignalSpy copySpy(&view, &FolderViewController::copyUrlsRequested);
    QSignalSpy moveSpy(&view, &FolderViewController::moveUrlsRequested);
    QSignalSpy menuSpy(&view, &FolderViewController::tabDropMenuRequested);
    QSignalSpy closedSpy(&view, &FolderViewController::tabDropMenuClosed);
    QSignalSpy newTabSpy(&view, &FolderViewController::openDirectoryInNewTabRequested);

    const QList<QUrl> urls = {QUrl::fromLocalFile(fileA)};

    // Ask mode without modifiers opens menu (canOpenInNewTab=false for regular files) and keeps active tab unchanged.
    QVERIFY(view.requestDropOnTab(1, urls, QPointF(160, 18), Qt::NoModifier));
    QCOMPARE(menuSpy.count(), 1);
    QCOMPARE(menuSpy.last().at(1).toBool(), false);
    QCOMPARE(copySpy.count(), 0);
    QCOMPARE(moveSpy.count(), 0);
    QCOMPARE(manager.activeIndex(), 0);

    // Mixed list (file + folder) also sets canOpenInNewTab=false.
    const QList<QUrl> mixedUrls = {QUrl::fromLocalFile(fileA), QUrl::fromLocalFile(dirC)};
    QVERIFY(view.requestDropOnTab(1, mixedUrls, QPointF(160, 18), Qt::NoModifier));
    QCOMPARE(menuSpy.count(), 2);
    QCOMPARE(menuSpy.last().at(1).toBool(), false);
    view.cancelPendingTabDrop();
    QCOMPARE(closedSpy.count(), 1);

    // Re-open with single file to test Move completion.
    QVERIFY(view.requestDropOnTab(1, urls, QPointF(160, 18), Qt::NoModifier));
    QCOMPARE(menuSpy.count(), 3);
    QCOMPARE(menuSpy.last().at(1).toBool(), false);

    view.completePendingTabDrop(Qt::MoveAction);
    QCOMPARE(moveSpy.count(), 1);
    QCOMPARE(moveSpy.last().at(0).toStringList(), QStringList({normalizeTabPath(fileA)}));
    QCOMPARE(moveSpy.last().at(1).toString(), normalizeTabPath(dirB));
    QCOMPARE(manager.activeIndex(), 0);

    // Ctrl modifier in Ask mode forces immediate Copy without menu.
    QVERIFY(view.requestDropOnTab(1, urls, QPointF(160, 18), Qt::ControlModifier));
    QCOMPARE(menuSpy.count(), 3);
    QCOMPARE(copySpy.count(), 1);

    // Shift modifier in Copy mode forces immediate Move without menu.
    settings.folderView.dropAction = SettingsEnums::FolderDropAction::Copy;
    view.applySettings(settings);
    QVERIFY(view.requestDropOnTab(1, urls, QPointF(160, 18), Qt::ShiftModifier));
    QCOMPARE(moveSpy.count(), 2);

    // Dropping folders-only in Ask mode sets canOpenInNewTab=true and opens right after target tab.
    settings.folderView.dropAction = SettingsEnums::FolderDropAction::Ask;
    view.applySettings(settings);
    QCOMPARE(manager.openPathInNewTabAt(dirC, 2), 2);
    manager.activateTab(0);
    QObject::connect(&view, &FolderViewController::openDirectoryInNewTabRequested, &manager,
                     [&manager](const QString &path, bool appendToEnd, int insertIndex) {
                         if (insertIndex >= 0)
                             manager.openPathInNewTabAt(path, insertIndex);
                         else
                             manager.openPathInNewTab(
                                 path, appendToEnd ? TabManager::TabInsertPosition::AtEnd
                                                   : TabManager::TabInsertPosition::AfterActive);
                     });
    const QList<QUrl> folderDropUrls = {
        QUrl::fromLocalFile(dirA), // already open at index 0 -> deduplicated, does not shift insertIndex
        QUrl::fromLocalFile(dirX),
        QUrl::fromLocalFile(dirY),
    };
    QVERIFY(view.requestDropOnTab(1, folderDropUrls, QPointF(160, 18), Qt::NoModifier));
    QCOMPARE(menuSpy.count(), 4);
    QCOMPARE(menuSpy.last().at(1).toBool(), true);
    view.completePendingTabDropOpenInNewTab();
    QCOMPARE(copySpy.count(), 1);
    QCOMPARE(moveSpy.count(), 2);
    QCOMPARE(newTabSpy.count(), 3);
    QCOMPARE(newTabSpy.at(0).at(2).toInt(), 2);
    QCOMPARE(newTabSpy.at(1).at(0).toString(), normalizeTabPath(dirX));
    QCOMPARE(newTabSpy.at(1).at(2).toInt(), 2);
    QCOMPARE(newTabSpy.at(2).at(0).toString(), normalizeTabPath(dirY));
    QCOMPARE(newTabSpy.at(2).at(2).toInt(), 3);
    QCOMPARE(manager.count(), 5);
    QCOMPARE(manager.tabs()->tabAt(0)->path, normalizeTabPath(dirA));
    QCOMPARE(manager.tabs()->tabAt(1)->path, normalizeTabPath(dirB));
    QCOMPARE(manager.tabs()->tabAt(2)->path, normalizeTabPath(dirX));
    QCOMPARE(manager.tabs()->tabAt(3)->path, normalizeTabPath(dirY));
    QCOMPARE(manager.tabs()->tabAt(4)->path, normalizeTabPath(dirC));
    newTabSpy.clear();

    // Closing the target tab while Ask menu is pending cancels the pending drop automatically.
    QVERIFY(view.requestDropOnTab(1, urls, QPointF(160, 18), Qt::NoModifier));
    QCOMPARE(menuSpy.count(), 5);
    manager.closeTab(1);
    QCOMPARE(closedSpy.count(), 2);
    view.completePendingTabDrop(Qt::CopyAction);
    QCOMPARE(copySpy.count(), 1);

    // Dropping folders on '+' / empty strip emits openDirectoryInNewTabRequested(path, true, -1)
    // without file transfer.
    QVERIFY(!view.requestDropFoldersOnNewTab(urls));
    QVERIFY(view.requestDropFoldersOnNewTab({QUrl::fromLocalFile(dirC)}));
    QCOMPARE(newTabSpy.count(), 1);
    QCOMPARE(newTabSpy.last().at(0).toString(), normalizeTabPath(dirC));
    QCOMPARE(newTabSpy.last().at(1).toBool(), true);
    QCOMPARE(newTabSpy.last().at(2).toInt(), -1);
    QCOMPARE(copySpy.count(), 1);
    QCOMPARE(moveSpy.count(), 2);
}

int runFolderTabsTests(int argc, char **argv) {
    FolderTabsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_foldertabs.moc"
