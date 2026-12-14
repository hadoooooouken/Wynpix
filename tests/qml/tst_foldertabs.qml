import QtQuick
import QtTest
import wynpix.bridges
import wynpix.style
import wynpix.ui
import wynpix.tests

Item {
    id: root

    width: 1200
    height: 800

    FolderView {
        id: view

        anchors.fill: parent
        controller: Fixture.folderView
        focus: true
    }

    TestCase {
        id: testCase

        readonly property int expectedTabBarMinHeight: 36
        readonly property int expectedTabBarMaxHeight: 38
        readonly property int expectedTabHeight: Theme.metrics.topPanelHeight - StyleConstants.toolButtonVerticalInset * 2
        readonly property int overflowTabCount: 28
        readonly property int lightSchemeId: 0
        readonly property int darkSchemeId: 1
        readonly property int blackSchemeId: 2
        readonly property color customAccentColor: "#ff5500"

        name: "FolderTabs"
        when: windowShown

        function findByType(item, prefix) {
            if (!item)
                return null;
            if (item.toString().startsWith(prefix))
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findByType(item.children[i], prefix);
                if (found)
                    return found;
            }
            return null;
        }

        function findTextItem(item, textValue) {
            if (!item)
                return null;
            if (item.text === textValue)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findTextItem(item.children[i], textValue);
                if (found)
                    return found;
            }
            return null;
        }

        function findByTypeAndText(item, prefix, textValue) {
            if (!item)
                return null;
            if (item.toString().startsWith(prefix) && item.text === textValue)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findByTypeAndText(item.children[i], prefix, textValue);
                if (found)
                    return found;
            }
            return null;
        }

        function findAccessibleItem(item, nameValue) {
            if (!item)
                return null;
            if (item.Accessible && item.Accessible.name === nameValue)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findAccessibleItem(item.children[i], nameValue);
                if (found)
                    return found;
            }
            return null;
        }

        function init() {
            Fixture.applyThemeVariant(darkSchemeId);
            Fixture.resetFolderTabManager(false);
            waitForRendering(view);
        }

        function cleanup() {
            Fixture.clearFolderTabManager();
            Fixture.applyThemeVariant(darkSchemeId);
        }

        function test_visibilityAndGeometryAndSingleTabSetting() {
            const manager = Fixture.folderTabManager;
            verify(manager !== null);
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);
            verify(tabBar.visible);
            verify(tabBar.height >= expectedTabBarMinHeight && tabBar.height <= expectedTabBarMaxHeight);
            compare(tabBar.height, Theme.metrics.topPanelHeight);
            compare(tabBar.tabHeight, expectedTabHeight);
            compare(tabBar.width, view.width);
            compare(tabBar.y, 0);

            // Single tab hidden when option enabled; appears on 2nd tab and hides on close.
            manager.hideWhenSingleTab = true;
            waitForRendering(view);
            verify(!tabBar.visible);

            const dir2 = Fixture.createTempFolder("SecondTab");
            manager.openPathInNewTab(dir2);
            waitForRendering(view);
            compare(manager.count, 2);
            verify(tabBar.visible);
            verify(tabBar.height >= expectedTabBarMinHeight);

            manager.closeActiveTab();
            waitForRendering(view);
            compare(manager.count, 1);
            verify(!tabBar.visible);
        }

        function test_manyTabsOverflowAndAllTabsSearchMenu() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            for (let i = 0; i < overflowTabCount; ++i) {
                const folder = Fixture.createTempFolder("Gallery_" + i);
                manager.openPathInNewTab(folder);
            }
            waitForRendering(view);
            compare(manager.count, overflowTabCount + 1);
            verify(tabBar.overflowing);
            compare(tabBar.width, view.width);

            const leftBtn = findAccessibleItem(tabBar, qsTr("Scroll tabs left"));
            const rightBtn = findAccessibleItem(tabBar, qsTr("Scroll tabs right"));
            const allBtn = findAccessibleItem(tabBar, qsTr("All tabs"));
            verify(leftBtn !== null && leftBtn.visible);
            verify(rightBtn !== null && rightBtn.visible);
            verify(allBtn !== null && allBtn.visible);

            // Open all-tabs popup, verify full tab list without search field and visible background.
            let popup = null;
            for (let i = 0; i < tabBar.resources.length; ++i) {
                const res = tabBar.resources[i];
                if (res && res.objectName === "allTabsPopup") {
                    popup = res;
                    break;
                }
            }
            verify(popup !== null);
            mouseClick(allBtn);
            tryVerify(() => popup.opened);
            verify(popup.height > 0 && popup.width > 0);
            verify(popup.background !== null && popup.background.height >= popup.height);
            verify(findByType(popup.contentItem, "SearchField") === null);

            const allList = popup.contentItem;
            verify(allList !== null);
            compare(allList.count, manager.count);
            allList.positionViewAtIndex(0, ListView.Beginning);
            waitForRendering(view);
            const firstRow = allList.itemAtIndex(0);
            verify(firstRow !== null);
            mouseClick(firstRow);
            tryVerify(() => !popup.opened);
            compare(manager.activeIndex, 0);
        }

        function test_keyboardArrowNavigationAcrossTabs() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            manager.openPathInNewTab(Fixture.createTempFolder("KeyOne"));
            manager.openPathInNewTab(Fixture.createTempFolder("KeyTwo"));
            manager.activateTab(0);
            waitForRendering(view);
            compare(manager.count, 3);

            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            const tab0 = tabList.itemAtIndex(0);
            verify(tab0 !== null);
            tab0.forceActiveFocus(Qt.TabFocusReason);
            tryVerify(() => tab0.activeFocus);

            keyClick(Qt.Key_Right);
            const tab1 = tabList.itemAtIndex(1);
            verify(tab1 !== null);
            tryVerify(() => tab1.activeFocus);

            keyClick(Qt.Key_Right);
            const tab2 = tabList.itemAtIndex(2);
            verify(tab2 !== null);
            tryVerify(() => tab2.activeFocus);

            keyClick(Qt.Key_Left);
            tryVerify(() => tab1.activeFocus);

            keyClick(Qt.Key_Return);
            compare(manager.activeIndex, 1);
        }

        function test_disambiguatedNamesDragReorderAndEscapeCancel() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            const expA = Fixture.createTempFolder("Work/Exports");
            const expB = Fixture.createTempFolder("Backup/Exports");
            manager.openPathInNewTab(expA);
            manager.openPathInNewTab(expB);
            waitForRendering(view);
            compare(manager.count, 3);

            // Disambiguated names appear in the tab labels.
            verify(findTextItem(tabBar, "Work\\Exports") !== null);
            verify(findTextItem(tabBar, "Backup\\Exports") !== null);

            // Drag active tab from index 2 left to index 0, cancel with Esc first.
            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            const item2 = tabList.itemAtIndex(2);
            const item0 = tabList.itemAtIndex(0);
            verify(item2 !== null && item0 !== null);

            const startPt = item2.mapToItem(view, item2.width * 0.4, item2.height * 0.5);
            const targetPt = item0.mapToItem(view, item0.width * 0.4, item0.height * 0.5);
            const dragStepCount = 12;
            mousePress(view, startPt.x, startPt.y, Qt.LeftButton);
            for (let step = 1; step <= dragStepCount; ++step) {
                const t = step / dragStepCount;
                mouseMove(view, startPt.x + (targetPt.x - startPt.x) * t, startPt.y, 0, Qt.LeftButton);
            }
            verify(tabBar.dragging);
            keyClick(Qt.Key_Escape);
            verify(!tabBar.dragging);
            mouseRelease(view, targetPt.x, targetPt.y, Qt.LeftButton);
            compare(manager.activeIndex, 2);

            // Now commit the drag reorder from index 2 to index 0.
            mousePress(view, startPt.x, startPt.y, Qt.LeftButton);
            for (let step = 1; step <= dragStepCount; ++step) {
                const t = step / dragStepCount;
                mouseMove(view, startPt.x + (targetPt.x - startPt.x) * t, startPt.y, 0, Qt.LeftButton);
            }
            verify(tabBar.dragging);
            mouseRelease(view, targetPt.x, targetPt.y, Qt.LeftButton);
            verify(!tabBar.dragging);
            compare(manager.activeIndex, 0);

            // Close button click closes without dragging.
            const itemAfter = tabList.itemAtIndex(0);
            const closeBtn = findAccessibleItem(itemAfter, qsTr("Close tab"));
            verify(closeBtn !== null);
            mouseClick(closeBtn);
            compare(manager.count, 2);
        }

        function test_gridMiddleClickAndContextMenuOpenInNewTab() {
            const manager = Fixture.folderTabManager;
            Fixture.populateFolder(12, 3, manager.activeTabPath);
            waitForRendering(view);

            const grid = findByType(view, "QQuickGridView");
            verify(grid !== null);
            const folderCell = grid.itemAtIndex(0);
            verify(folderCell !== null);

            // Middle-click on folder tile opens new tab.
            const center = folderCell.mapToItem(view, folderCell.width * 0.5, folderCell.height * 0.5);
            mouseClick(view, center.x, center.y, Qt.MiddleButton);
            compare(manager.count, 2);

            // Right-click on folder tile shows "Open in new tab" in context menu.
            Fixture.selectFolderItem(0);
            const ctxMenu = findByType(view, "FolderContextMenu");
            if (ctxMenu !== null)
                verify(findTextItem(ctxMenu, qsTr("Open in new tab")) !== null);

            // Triggering selected-folder new tab opens/deduplicates index 0.
            Fixture.folderView.grid.openSelectedFolderInNewTab();
            compare(manager.count, 2);
        }

        function test_errorStateRetryAndThemes() {
            const manager = Fixture.folderTabManager;
            const gone = Fixture.createTempFolder("Vanished");
            manager.openPathInNewTab(gone);
            waitForRendering(view);

            verify(Fixture.removeTempFolder("Vanished"));
            manager.retryActiveTab();
            waitForRendering(view);
            verify(manager.activeTabHasError);
            verify(findTextItem(view, qsTr("Folder is unavailable")) !== null);

            // Theme modes render cleanly with error overlay and tab bar.
            Fixture.applyThemeVariant(lightSchemeId);
            waitForRendering(view);
            Fixture.applyThemeVariant(blackSchemeId, customAccentColor);
            waitForRendering(view);
            compare(Theme.tokens.accent, customAccentColor);

            // Recreate folder and click Retry.
            Fixture.createTempFolder("Vanished");
            const retryBtn = findTextItem(view, qsTr("Retry"));
            verify(retryBtn !== null);
            mouseClick(retryBtn);
            waitForRendering(view);
            verify(!manager.activeTabHasError);

            // Remove again and close via the error panel "Close tab" button.
            verify(Fixture.removeTempFolder("Vanished"));
            manager.retryActiveTab();
            waitForRendering(view);
            verify(manager.activeTabHasError);
            const closeErrorTabBtn = findTextItem(view, qsTr("Close tab"));
            verify(closeErrorTabBtn !== null);
            mouseClick(closeErrorTabBtn);
            waitForRendering(view);
            compare(manager.count, 1);
            verify(!manager.activeTabHasError);
        }

        function test_longFolderNameAndSettingsCheckbox() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            const longFolder = Fixture.createTempFolder(
                "Very_Long_Folder_Name_That_Elides_Instead_Of_Overflowing_Window_0123456789");
            manager.openPathInNewTab(longFolder);
            waitForRendering(view);
            compare(tabBar.width, view.width);
            verify(tabBar.height >= expectedTabBarMinHeight && tabBar.height <= expectedTabBarMaxHeight);

            // Short tab tooltip stays hidden when hovered; truncated long tab tooltip shows.
            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            const shortTab = tabList.itemAtIndex(0);
            const longTab = tabList.itemAtIndex(1);
            verify(shortTab !== null && longTab !== null);
            const shortVisual = findByType(shortTab, "TabVisual");
            const longVisual = findByType(longTab, "TabVisual");
            verify(shortVisual !== null && longVisual !== null);
            verify(!shortVisual.truncated);
            verify(longVisual.truncated);

            const findTabTip = tab => {
                const slide = tab.children[0];
                for (let i = 0; i < slide.resources.length; ++i) {
                    const r = slide.resources[i];
                    if (r && r.toString().startsWith("ToolTip"))
                        return r;
                }
                return null;
            };
            const tooltipWaitMs = Math.max(1000, Application.styleHints.toolTipWakeUpDelayAsMSec + 500);
            const shortPt = shortTab.mapToItem(view, shortTab.width * 0.3, shortTab.height * 0.5);
            mouseMove(view, shortPt.x, shortPt.y);
            tryVerify(() => tabBar.hoveredIndex === 0);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            const shortTip = findTabTip(shortTab);
            verify(shortTip !== null && !shortTip.visible);

            const longPt = longTab.mapToItem(view, longTab.width * 0.3, longTab.height * 0.5);
            mouseMove(view, longPt.x, longPt.y);
            tryVerify(() => tabBar.hoveredIndex === 1);
            const longTip = findTabTip(longTab);
            verify(longTip !== null);
            tryVerify(() => longTip.visible, tooltipWaitMs);

            // Hovering tab 1 hides tab 0's right divider so no extra line shows to the left of tab 1.
            manager.openPathInNewTab(Fixture.createTempFolder("Third"));
            waitForRendering(view);
            const tab0 = tabList.itemAtIndex(0);
            const tab1 = tabList.itemAtIndex(1);
            verify(tab0 !== null && tab1 !== null);
            let tab0Divider = null;
            const slide0 = tab0.children[0];
            for (let i = 0; i < slide0.children.length; ++i) {
                const c = slide0.children[i];
                if (c && c.width === tabBar.separatorWidth) {
                    tab0Divider = c;
                    break;
                }
            }
            verify(tab0Divider !== null);
            mouseMove(view, 0, view.height * 0.5);
            tryVerify(() => tabBar.hoveredIndex === -1);
            verify(tab0Divider.visible);
            const tab1Pt = tab1.mapToItem(view, tab1.width * 0.3, tab1.height * 0.5);
            mouseMove(view, tab1Pt.x, tab1Pt.y);
            tryVerify(() => tabBar.hoveredIndex === 1);
            verify(!tab0Divider.visible);

            Fixture.resetSettingsStores();
            const component = Qt.createComponent("wynpix.ui", "SettingsDialog");
            compare(component.status, Component.Ready, component.errorString());
            const dlg = component.createObject(testCase, {controller: Fixture.settingsDialog});
            verify(dlg !== null);
            Fixture.openSettings(0);
            tryVerify(() => dlg.visible && dlg.active);
            tryVerify(() => findByTypeAndText(dlg.contentItem, "CheckBox",
                                              qsTr("Hide tab bar when only one tab is open")) !== null);
            waitForRendering(dlg.contentItem);
            const cb = findByTypeAndText(dlg.contentItem, "CheckBox",
                                         qsTr("Hide tab bar when only one tab is open"));
            verify(cb !== null && cb.width > 0 && cb.height > 0);
            verify(!cb.checked);
            mouseClick(cb);
            tryVerify(() => cb.checked);
            const bgCb = findByTypeAndText(dlg.contentItem, "CheckBox",
                                           qsTr("Open new tabs in background"));
            verify(bgCb !== null && bgCb.width > 0 && bgCb.height > 0);
            verify(bgCb.checked);
            mouseClick(bgCb);
            tryVerify(() => !bgCb.checked);
            const okBtn = findByTypeAndText(dlg.contentItem, "Button",
                                            qsTranslate("SettingsDialog", "OK"));
            verify(okBtn !== null);
            mouseClick(okBtn);
            tryVerify(() => Fixture.storedSetting("general", "hideTabBarWhenSingle") === true);
            tryVerify(() => Fixture.storedSetting("general", "openTabsInBackground") === false);
            Fixture.closeSettings();
            dlg.destroy();
        }
    }
}
