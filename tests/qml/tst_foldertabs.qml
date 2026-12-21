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

        SignalSpy {
            id: closeWindowSpy

            target: Fixture.folderView
            signalName: "closeWindowRequested"
        }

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
            Fixture.setFolderDropAction(SettingsEnums.FolderDropAction.Ask);
            Fixture.clearFolderRequest();
            Fixture.resetFolderTabManager(false);
            waitForRendering(view);
        }

        function cleanup() {
            Fixture.dragLeaveExternal(root.Window.window);
            Fixture.setFolderDropAction(SettingsEnums.FolderDropAction.Ask);
            Fixture.clearFolderRequest();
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

        function test_manyTabsOverflowAndAllTabsMenu() {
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
            verify(allBtn.mapToItem(tabBar, allBtn.width, 0).x <= leftBtn.mapToItem(tabBar, 0, 0).x);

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
            verify(tabBar.suppressTooltips);
            let allTip = null;
            for (let i = 0; i < allBtn.resources.length; ++i) {
                const res = allBtn.resources[i];
                if (res && res.toString().startsWith("ToolTip")) {
                    allTip = res;
                    break;
                }
            }
            verify(allTip !== null);
            const allPt = allBtn.mapToItem(view, allBtn.width * 0.5, allBtn.height * 0.5);
            mouseMove(view, allPt.x, allPt.y);
            tryVerify(() => allBtn.hovered);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!allTip.visible);
            const popupTabList = findByType(tabBar, "QQuickListView");
            verify(popupTabList !== null);
            const activeTabIndex = manager.activeIndex;
            const visibleTab = popupTabList.itemAtIndex(activeTabIndex);
            verify(visibleTab !== null);
            const visibleTabTip = findTabTip(visibleTab);
            verify(visibleTabTip !== null);
            const visibleTabPt = visibleTab.mapToItem(view, visibleTab.width * 0.3, visibleTab.height * 0.5);
            mouseMove(view, visibleTabPt.x, visibleTabPt.y);
            tryVerify(() => tabBar.hoveredIndex === activeTabIndex);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!visibleTabTip.visible);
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

            // Non-truncated short tab and truncated long tab both show tooltips when hovered.
            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            const shortTab = tabList.itemAtIndex(0);
            const longTab = tabList.itemAtIndex(1);
            verify(shortTab !== null && longTab !== null);
            const shortVisual = findByType(shortTab, "TabVisual");
            const longVisual = findByType(longTab, "TabVisual");
            verify(shortVisual !== null && longVisual !== null);
            const shortLabel = findTextItem(shortVisual, shortTab.title);
            const longLabel = findTextItem(longVisual, longTab.title);
            verify(shortLabel !== null && longLabel !== null);
            verify(!shortLabel.truncated);
            verify(longLabel.truncated);
            verify(shortTab.tooltip.length > 0);
            verify(longTab.tooltip.length > 0);

            const tooltipWaitMs = Math.max(1000, Application.styleHints.toolTipWakeUpDelayAsMSec + 500);
            const shortPt = shortTab.mapToItem(view, shortTab.width * 0.3, shortTab.height * 0.5);
            mouseMove(view, shortPt.x, shortPt.y);
            tryVerify(() => tabBar.hoveredIndex === 0);
            const shortTip = findTabTip(shortTab);
            verify(shortTip !== null);
            tryVerify(() => shortTip.visible, tooltipWaitMs);

            // Hovering the close button keeps the tab tooltip hidden.
            const closeBtn = findAccessibleItem(shortTab, qsTr("Close tab"));
            verify(closeBtn !== null);
            const closePt = closeBtn.mapToItem(view, closeBtn.width * 0.5, closeBtn.height * 0.5);
            mouseMove(view, closePt.x, closePt.y);
            tryVerify(() => closeBtn.hovered);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!shortTip.visible);

            // Dragging a tab keeps its tooltip hidden.
            const dragOffset = Qt.styleHints.startDragDistance + 4;
            mouseMove(view, shortPt.x, shortPt.y);
            tryVerify(() => tabBar.hoveredIndex === 0 && !closeBtn.hovered);
            mousePress(view, shortPt.x, shortPt.y, Qt.LeftButton);
            mouseMove(view, shortPt.x + dragOffset, shortPt.y, 0, Qt.LeftButton);
            verify(tabBar.dragging);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!shortTip.visible);
            keyClick(Qt.Key_Escape);
            verify(!tabBar.dragging);
            mouseRelease(view, shortPt.x + dragOffset, shortPt.y, Qt.LeftButton);

            // Truncated long tab tooltip also shows when hovered.
            const longPt = longTab.mapToItem(view, longTab.width * 0.3, longTab.height * 0.5);
            mouseMove(view, longPt.x, longPt.y);
            tryVerify(() => tabBar.hoveredIndex === 1);
            const longTip = findTabTip(longTab);
            verify(longTip !== null);
            tryVerify(() => longTip.visible, tooltipWaitMs);

            // Empty tooltip stays hidden when hovered.
            shortTab.tooltip = "";
            mouseMove(view, shortPt.x, shortPt.y);
            tryVerify(() => tabBar.hoveredIndex === 0);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!shortTip.visible);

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

        function findTabTip(tab) {
            const slide = tab.children[0];
            for (let i = 0; i < slide.resources.length; ++i) {
                const r = slide.resources[i];
                if (r && r.toString().startsWith("ToolTip"))
                    return r;
            }
            return null;
        }

        function findLoadedTabMenu(tabBar, typePrefix) {
            for (let i = 0; i < tabBar.resources.length; ++i) {
                const res = tabBar.resources[i];
                if (res && res.toString().startsWith("QQuickLoader")
                        && res.item && res.item.toString().startsWith(typePrefix)) {
                    return res.item;
                }
            }
            for (let i = 0; i < tabBar.children.length; ++i) {
                const child = tabBar.children[i];
                if (child && child.toString().startsWith("QQuickLoader")
                        && child.item && child.item.toString().startsWith(typePrefix)) {
                    return child.item;
                }
            }
            return null;
        }

        function findTabDropMenu(tabBar) {
            return findLoadedTabMenu(tabBar, "TabDropActionMenu");
        }

        function test_tabDropHighlightValidationAndMenu() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            const tabA = Fixture.createTempFolder("TabA");
            const tabB = Fixture.createTempFolder("TabB");
            const tabC = Fixture.createTempFolder("TabC");
            const tabSub = Fixture.createTempFolder("TabA/Sub");
            const tabErr = Fixture.createTempFolder("TabErr");
            const fileA = Fixture.createTempFile("TabA/photo.png");
            const fileUrl = Qt.resolvedUrl("file:///" + fileA);
            const tabAUrl = Qt.resolvedUrl("file:///" + tabA);

            manager.openPathInNewTab(tabA);
            manager.openPathInNewTab(tabB);
            manager.openPathInNewTab(tabC);
            manager.openPathInNewTab(tabErr);
            verify(Fixture.removeTempFolder("TabErr"));
            manager.retryActiveTab();
            manager.openPathInNewTab(tabSub);
            manager.activateTab(1);
            manager.duplicateTab(1);
            manager.activateTab(1);
            waitForRendering(view);

            // Tabs: 0=Home, 1=TabA (active), 2=TabA (dup), 3=TabB, 4=TabC, 5=TabErr, 6=TabA/Sub
            compare(manager.activeIndex, 1);
            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            const item1 = tabList.itemAtIndex(1);
            const item2 = tabList.itemAtIndex(2);
            const item3 = tabList.itemAtIndex(3);
            const item4 = tabList.itemAtIndex(4);
            const item5 = tabList.itemAtIndex(5);
            const item6 = tabList.itemAtIndex(6);
            verify(item1 !== null && item2 !== null && item3 !== null && item4 !== null
                   && item5 !== null && item6 !== null);

            const pt1 = item1.mapToItem(view, item1.width * 0.4, item1.height * 0.5);
            const pt2 = item2.mapToItem(view, item2.width * 0.4, item2.height * 0.5);
            const pt3 = item3.mapToItem(view, item3.width * 0.4, item3.height * 0.5);
            const ptGap = item3.mapToItem(view, item3.width + tabBar.tabSpacing * 0.5, item3.height * 0.5);
            const pt5 = item5.mapToItem(view, item5.width * 0.4, item5.height * 0.5);
            const pt6 = item6.mapToItem(view, item6.width * 0.4, item6.height * 0.5);

            // Hover valid file over TabB -> highlighted, active tab unchanged, bar height unchanged, tooltip suppressed.
            const item3Tip = findTabTip(item3);
            verify(item3Tip !== null);
            mouseMove(view, pt3.x, pt3.y);
            tryVerify(() => tabBar.hoveredIndex === 3);
            verify(Fixture.dragEnterExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(tabBar.dropTargetIndex, 3);
            verify(tabBar.suppressTooltips);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!item3Tip.visible);
            compare(manager.activeIndex, 1);
            compare(tabBar.height, Theme.metrics.topPanelHeight);

            // Moving onto the 2 px gap between adjacent valid tabs (TabB / TabC) keeps highlight and acceptance.
            verify(Fixture.dragMoveExternalUrls(root.Window.window, ptGap, [fileUrl]));
            verify(tabBar.dropTargetIndex !== -1);

            // Hover over active tab (same folder) and duplicate tab -> rejected, highlight cleared.
            verify(!Fixture.dragMoveExternalUrls(root.Window.window, pt1, [fileUrl]));
            compare(tabBar.dropTargetIndex, -1);
            verify(!Fixture.dragMoveExternalUrls(root.Window.window, pt2, [fileUrl]));
            compare(tabBar.dropTargetIndex, -1);

            // Hover over error tab -> rejected, highlight stays cleared.
            verify(!Fixture.dragMoveExternalUrls(root.Window.window, pt5, [fileUrl]));
            compare(tabBar.dropTargetIndex, -1);

            // Re-enter valid TabB and then leave -> highlight resets on exit.
            verify(Fixture.dragMoveExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(tabBar.dropTargetIndex, 3);
            Fixture.dragLeaveExternal(root.Window.window);
            compare(tabBar.dropTargetIndex, -1);

            // Entering over active/invalid tab (rejected) then sliding onto valid TabB works.
            verify(!Fixture.dragEnterExternalUrls(root.Window.window, pt1, [fileUrl]));
            compare(tabBar.dropTargetIndex, -1);
            verify(Fixture.dragMoveExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(tabBar.dropTargetIndex, 3);
            Fixture.dragLeaveExternal(root.Window.window);
            compare(tabBar.dropTargetIndex, -1);

            // Entering TabB through the bottom padding of the tab bar accepts immediately.
            verify(Fixture.dragEnterExternalUrls(root.Window.window,
                                                 Qt.point(pt3.x, tabBar.height - 2), [fileUrl]));
            compare(tabBar.dropTargetIndex, 3);
            Fixture.dragLeaveExternal(root.Window.window);
            compare(tabBar.dropTargetIndex, -1);

            // Hover parent folder TabA onto descendant tab TabA/Sub -> rejected.
            verify(!Fixture.dragEnterExternalUrls(root.Window.window, pt6, [tabAUrl]));
            compare(tabBar.dropTargetIndex, -1);
            Fixture.dragLeaveExternal(root.Window.window);

            // Drop in Ask mode opens Copy here / Move here / Cancel menu without switching tab.
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(tabBar.dropTargetIndex, -1);
            compare(manager.activeIndex, 1);
            tryVerify(() => tabBar.dropMenuCreated);
            const menu = findTabDropMenu(tabBar);
            verify(menu !== null);
            tryVerify(() => menu.opened);
            verify(tabBar.suppressTooltips);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!item3Tip.visible);
            waitForRendering(menu.contentItem);

            const openInNewTabItem = menu.itemAt(0);
            const copyHereItem = menu.itemAt(1);
            const moveHereItem = menu.itemAt(2);
            const cancelItem = menu.itemAt(3);
            compare(openInNewTabItem.text, qsTr("Open in new tab"));
            compare(copyHereItem.text, qsTr("Copy here"));
            compare(moveHereItem.text, qsTr("Move here"));
            compare(cancelItem.text, qsTr("Cancel"));
            verify(!openInNewTabItem.visible);
            verify(!openInNewTabItem.enabled);

            mouseClick(moveHereItem);
            tryVerify(() => !menu.visible);
            compare(Fixture.lastFolderRequest, "moveUrls:1:" + tabB);
            compare(manager.activeIndex, 1);

            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [fileUrl]));
            tryVerify(() => menu.opened);
            waitForRendering(menu.contentItem);
            mouseClick(copyHereItem);
            tryVerify(() => !menu.visible);
            compare(Fixture.lastFolderRequest, "copyUrls:1:" + tabB);

            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [fileUrl]));
            tryVerify(() => menu.opened);
            waitForRendering(menu.contentItem);
            mouseClick(cancelItem);
            tryVerify(() => !menu.visible);
            compare(Fixture.lastFolderRequest, "");

            // Dropping a folder onto an inactive tab in Ask mode shows 'Open in new tab' and
            // opens the folder immediately to the right of the target tab (index 4).
            const folderDrop = Fixture.createTempFolder("TabDropOpenFolder");
            const folderDropUrl = Qt.resolvedUrl("file:///" + folderDrop);
            const countBeforeFolderDrop = manager.count;
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [folderDropUrl]));
            tryVerify(() => menu.opened);
            waitForRendering(menu.contentItem);
            verify(openInNewTabItem.visible);
            verify(openInNewTabItem.enabled);
            mouseClick(openInNewTabItem);
            tryVerify(() => !menu.visible);
            compare(manager.count, countBeforeFolderDrop + 1);
            compare(manager.tabs.data(manager.tabs.index(3, 0), TabModel.TitleRole), "TabB");
            compare(manager.tabs.data(manager.tabs.index(4, 0), TabModel.TitleRole),
                    "TabDropOpenFolder");
            compare(manager.tabs.data(manager.tabs.index(5, 0), TabModel.TitleRole), "TabC");
            compare(Fixture.lastFolderRequest, "openInNewTab:" + folderDrop);
            manager.closeTab(4);
            manager.activateTab(1);
            waitForRendering(view);

            // Context menu on a tab also suppresses tab tooltips while open.
            mouseMove(view, pt3.x, pt3.y);
            mouseClick(view, pt3.x, pt3.y, Qt.RightButton);
            tryVerify(() => tabBar.contextMenuCreated);
            const ctxMenu = findLoadedTabMenu(tabBar, "TabContextMenu");
            verify(ctxMenu !== null);
            tryVerify(() => ctxMenu.opened);
            verify(tabBar.suppressTooltips);
            wait(Application.styleHints.toolTipWakeUpDelayAsMSec + 100);
            verify(!item3Tip.visible);
            ctxMenu.close();
            tryVerify(() => !ctxMenu.visible);

            // Copy and Move settings dispatch immediately without opening the menu.
            Fixture.setFolderDropAction(SettingsEnums.FolderDropAction.Copy);
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(Fixture.lastFolderRequest, "copyUrls:1:" + tabB);

            Fixture.setFolderDropAction(SettingsEnums.FolderDropAction.Move);
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalUrls(root.Window.window, pt3, [fileUrl]));
            compare(Fixture.lastFolderRequest, "moveUrls:1:" + tabB);
        }

        function test_stripAndNewTabButtonFolderDropAndAutoScroll() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            const initialOne = Fixture.createTempFolder("InitialOne");
            const initialTwo = Fixture.createTempFolder("InitialTwo");
            const folderX = Fixture.createTempFolder("DropFolderX");
            const folderY = Fixture.createTempFolder("DropFolderY");
            const folderZ = Fixture.createTempFolder("DropFolderZ");
            const folderBg = Fixture.createTempFolder("DropFolderBg");
            const regularFile = Fixture.createTempFile("DropFolderX/img.png");
            const folderXUrl = Qt.resolvedUrl("file:///" + folderX);
            const folderYUrl = Qt.resolvedUrl("file:///" + folderY);
            const folderZUrl = Qt.resolvedUrl("file:///" + folderZ);
            const folderBgUrl = Qt.resolvedUrl("file:///" + folderBg);
            const fileUrl = Qt.resolvedUrl("file:///" + regularFile);

            manager.openPathInNewTab(initialOne);
            manager.openPathInNewTab(initialTwo);
            manager.activateTab(0);
            waitForRendering(view);
            compare(manager.count, 3);
            compare(manager.activeIndex, 0);

            const newBtn = findAccessibleItem(tabBar, qsTr("New tab"));
            verify(newBtn !== null);
            const newBtnPt = newBtn.mapToItem(view, newBtn.width * 0.5, newBtn.height * 0.5);
            const emptyStripPt = newBtn.mapToItem(view, newBtn.width + 80, newBtn.height * 0.5);

            // Regular file on '+' or empty strip is rejected.
            verify(!Fixture.dragEnterExternalUrls(root.Window.window, newBtnPt, [fileUrl]));
            verify(!tabBar.dropTargetNewTab);
            verify(!Fixture.dragEnterExternalUrls(root.Window.window, emptyStripPt, [fileUrl]));
            verify(!tabBar.dropTargetEmptyStrip);
            Fixture.dragLeaveExternal(root.Window.window);

            // Folder on '+' is highlighted and opens at the end of the strip (index 3), not index 1.
            Fixture.clearFolderRequest();
            verify(Fixture.dragEnterExternalUrls(root.Window.window, newBtnPt, [folderXUrl]));
            verify(tabBar.dropTargetNewTab);
            Fixture.dragLeaveExternal(root.Window.window);
            verify(!tabBar.dropTargetNewTab);

            verify(Fixture.dropExternalUrls(root.Window.window, newBtnPt, [folderXUrl]));
            compare(manager.count, 4);
            compare(Fixture.lastFolderRequest, "openInNewTab:" + folderX);
            compare(manager.tabs.data(manager.tabs.index(1, 0), TabModel.TitleRole), "InitialOne");
            compare(manager.tabs.data(manager.tabs.index(2, 0), TabModel.TitleRole), "InitialTwo");
            compare(manager.tabs.data(manager.tabs.index(3, 0), TabModel.TitleRole), "DropFolderX");

            // Multiple folders on empty strip deduplicate FolderX and append FolderY, FolderZ at the end.
            waitForRendering(view);
            const emptyStripAfterBtnPt = newBtn.mapToItem(view, newBtn.width + 40, newBtn.height * 0.5);
            verify(Fixture.dragEnterExternalUrls(root.Window.window, emptyStripAfterBtnPt,
                                                 [folderXUrl, folderYUrl, folderZUrl]));
            verify(tabBar.dropTargetEmptyStrip);
            Fixture.dragLeaveExternal(root.Window.window);
            verify(!tabBar.dropTargetEmptyStrip);
            verify(Fixture.dropExternalUrls(root.Window.window, emptyStripAfterBtnPt,
                                            [folderXUrl, folderYUrl, folderZUrl]));
            verify(!tabBar.dropTargetEmptyStrip);
            compare(manager.count, 6);
            compare(manager.tabs.data(manager.tabs.index(1, 0), TabModel.TitleRole), "InitialOne");
            compare(manager.tabs.data(manager.tabs.index(2, 0), TabModel.TitleRole), "InitialTwo");
            compare(manager.tabs.data(manager.tabs.index(3, 0), TabModel.TitleRole), "DropFolderX");
            compare(manager.tabs.data(manager.tabs.index(4, 0), TabModel.TitleRole), "DropFolderY");
            compare(manager.tabs.data(manager.tabs.index(5, 0), TabModel.TitleRole), "DropFolderZ");

            // When tabs fill the strip without empty space, '+' remains droppable from any entry path.
            const folderFull = Fixture.createTempFolder("DropFolderFull");
            const folderFullUrl = Qt.resolvedUrl("file:///" + folderFull);
            const initialOneUrl = Qt.resolvedUrl("file:///" + initialOne);
            const fullStripWidth = 960;
            root.width = fullStripWidth;
            try {
                waitForRendering(view);
                verify(!tabBar.overflowing);
                const fullNewBtnPt = newBtn.mapToItem(view, newBtn.width * 0.5, newBtn.height * 0.5);
                const fullBottomPadPt = Qt.point(fullNewBtnPt.x, tabBar.height - 2);
                verify(Fixture.dragEnterExternalUrls(root.Window.window, fullBottomPadPt,
                                                     [folderFullUrl]));
                verify(tabBar.dropTargetNewTab);
                verify(Fixture.dragMoveExternalUrls(root.Window.window, fullNewBtnPt,
                                                    [folderFullUrl]));
                verify(tabBar.dropTargetNewTab);
                Fixture.dragLeaveExternal(root.Window.window);
                verify(!tabBar.dropTargetNewTab);

                // Sliding from an invalid tab onto '+' re-triggers '+' drop acceptance.
                const tabListForFull = findByType(tabBar, "QQuickListView");
                verify(tabListForFull !== null);
                const tab1Item = tabListForFull.itemAtIndex(1);
                verify(tab1Item !== null);
                const tab1Pt = tab1Item.mapToItem(view, tab1Item.width * 0.5, tab1Item.height * 0.5);
                verify(!Fixture.dragEnterExternalUrls(root.Window.window, tab1Pt, [initialOneUrl]));
                verify(Fixture.dragMoveExternalUrls(root.Window.window, fullNewBtnPt,
                                                    [initialOneUrl]));
                verify(tabBar.dropTargetNewTab);
                Fixture.dragLeaveExternal(root.Window.window);

                // Sliding from the 'All tabs' button onto '+' also accepts the drag.
                const allBtn = findAccessibleItem(tabBar, qsTr("All tabs"));
                verify(allBtn !== null);
                const allBtnPt = allBtn.mapToItem(view, allBtn.width * 0.5, allBtn.height * 0.5);
                verify(!Fixture.dragEnterExternalUrls(root.Window.window, allBtnPt,
                                                      [folderFullUrl]));
                verify(Fixture.dragMoveExternalUrls(root.Window.window, fullNewBtnPt,
                                                    [folderFullUrl]));
                verify(tabBar.dropTargetNewTab);
                Fixture.dragLeaveExternal(root.Window.window);

                verify(Fixture.dropExternalUrls(root.Window.window, fullNewBtnPt, [folderFullUrl]));
                compare(manager.count, 7);
                compare(manager.tabs.data(manager.tabs.index(6, 0), TabModel.TitleRole),
                        "DropFolderFull");
            } finally {
                root.width = 1200;
            }
            waitForRendering(view);

            // Overflow auto-scroll during URL drag moves tabList.contentX smoothly.
            for (let i = 0; i < overflowTabCount; ++i)
                manager.openPathInNewTab(Fixture.createTempFolder("AutoScroll_" + i));
            waitForRendering(view);
            verify(tabBar.overflowing);

            const tabList = findByType(tabBar, "QQuickListView");
            verify(tabList !== null);
            manager.activateTab(0);
            tryVerify(() => tabList.contentX === 0);
            waitForRendering(view);

            // Dropping onto '+' with openTabsInBackground enabled appends at end and scrolls it into view.
            manager.openTabsInBackground = true;
            const overflowNewBtnPt = newBtn.mapToItem(view, newBtn.width * 0.5, newBtn.height * 0.5);
            verify(Fixture.dropExternalUrls(root.Window.window, overflowNewBtnPt, [folderBgUrl]));
            compare(manager.activeIndex, 0);
            compare(manager.tabs.data(manager.tabs.index(manager.count - 1, 0), TabModel.TitleRole),
                    "DropFolderBg");
            tryVerify(() => tabList.contentX > 0);
            manager.openTabsInBackground = false;
            tabList.contentX = 0;
            waitForRendering(view);

            // Hovering a non-droppable scroll button keeps drag rejected and urlDragActive false.
            const scrollRightBtn = findAccessibleItem(tabBar, qsTr("Scroll tabs right"));
            verify(scrollRightBtn !== null && scrollRightBtn.visible);
            const scrollRightPt = scrollRightBtn.mapToItem(view, scrollRightBtn.width * 0.5,
                                                           scrollRightBtn.height * 0.5);
            verify(!Fixture.dragEnterExternalUrls(root.Window.window, scrollRightPt, [fileUrl]));
            verify(!tabBar.urlDragActive);
            Fixture.dragLeaveExternal(root.Window.window);

            const rightEdgePt = tabList.mapToItem(view, tabList.width - 8, tabList.height * 0.5);
            verify(Fixture.dragEnterExternalUrls(root.Window.window, rightEdgePt, [fileUrl]));
            verify(tabBar.urlDragActive);
            tryVerify(() => tabList.contentX > 0);
            Fixture.dragLeaveExternal(root.Window.window);
            verify(!tabBar.urlDragActive);
            compare(tabBar.dropTargetIndex, -1);
        }

        function test_fullscreenWindowControlsReserveSpaceAndDropArea() {
            const findObject = (item, objectName) => {
                if (!item)
                    return null;
                if (item.objectName === objectName)
                    return item;
                for (let i = 0; i < item.children.length; ++i) {
                    const found = findObject(item.children[i], objectName);
                    if (found)
                        return found;
                }
                return null;
            };

            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            const windowControls = findObject(view, "windowControls");
            verify(tabBar !== null);
            verify(windowControls !== null);

            const dragScope = findByType(tabBar, "QQuickFocusScope");
            verify(dragScope !== null);
            const dropAreas = [];
            for (let i = 0; i < dragScope.children.length; ++i) {
                const child = dragScope.children[i];
                if (child && child.toString().startsWith("QQuickDropArea"))
                    dropAreas.push(child);
            }
            compare(dropAreas.length, 3);

            const folder = Fixture.createTempFolder("FullscreenDropFolder");
            const folderUrl = Qt.resolvedUrl("file:///" + folder);
            manager.hideWhenSingleTab = true;
            Fixture.setFullscreen(true);
            try {
                // Open 2nd tab so FolderTabBar is visible alongside the shared window controls.
                manager.openPathInNewTab(Fixture.createTempFolder("SecondFullscreenTab"));
                waitForRendering(view);
                verify(tabBar.visible);
                verify(windowControls.visible);
                compare(windowControls.y, 0);
                compare(windowControls.x + windowControls.width, view.width);
                compare(tabBar.trailingReservedWidth, windowControls.width);

                // Every drop area in FolderTabBar ends strictly before windowControls.
                for (let i = 0; i < dropAreas.length; ++i) {
                    const area = dropAreas[i];
                    const rightEdge = area.mapToItem(view, area.width, 0).x;
                    verify(rightEdge <= windowControls.x,
                           "drop area " + i + " overlaps windowControls: " + rightEdge + " > " + windowControls.x);
                }

                // Dragging a folder over the window controls area is not accepted by FolderTabBar.
                const controlsPt = Qt.point(view.width - 10, tabBar.height / 2);
                verify(!Fixture.dragEnterExternalUrls(root.Window.window, controlsPt, [folderUrl]));
                verify(!tabBar.dropTargetEmptyStrip);
                verify(!tabBar.dropTargetNewTab);
                compare(tabBar.dropTargetIndex, -1);
                Fixture.dragLeaveExternal(root.Window.window);

                // Clicking top-right corner hits Close above FolderTabBar.
                closeWindowSpy.clear();
                mouseMove(view, view.width - 1, 0);
                mouseClick(view, view.width - 1, 0);
                compare(closeWindowSpy.count, 1);

                // Overflow tabs, scroll buttons, '+' and all-tabs button all stop before windowControls.
                for (let i = 0; i < overflowTabCount; ++i)
                    manager.openPathInNewTab(Fixture.createTempFolder("FsOverflow_" + i));
                waitForRendering(view);
                verify(tabBar.overflowing);

                const tabList = findByType(tabBar, "QQuickListView");
                const scrollRightBtn = findAccessibleItem(tabBar, qsTr("Scroll tabs right"));
                const newBtn = findAccessibleItem(tabBar, qsTr("New tab"));
                const allBtn = findAccessibleItem(tabBar, qsTr("All tabs"));
                verify(tabList !== null && scrollRightBtn !== null && newBtn !== null && allBtn !== null);
                verify(scrollRightBtn.visible && newBtn.visible && allBtn.visible);

                for (const item of [tabList, scrollRightBtn, newBtn, allBtn]) {
                    const rightEdge = item.mapToItem(view, item.width, 0).x;
                    verify(rightEdge <= windowControls.x,
                           "tab bar item overlaps windowControls: " + rightEdge + " > " + windowControls.x);
                }
            } finally {
                Fixture.dragLeaveExternal(root.Window.window);
                Fixture.setFullscreen(false);
                mouseMove(view, view.width / 2, view.height / 2);
            }
        }

        function test_tabAndBarButtonInsetsHighlightAndActivate() {
            const manager = Fixture.folderTabManager;
            const tabBar = findByType(view, "FolderTabBar");
            verify(tabBar !== null);

            manager.openPathInNewTab(Fixture.createTempFolder("InsetTab"));
            waitForRendering(view);
            compare(manager.count, 2);

            const allBtn = findAccessibleItem(tabBar, qsTr("All tabs"));
            const newBtn = findAccessibleItem(tabBar, qsTr("New tab"));
            const tabList = findByType(tabBar, "QQuickListView");
            verify(allBtn !== null && newBtn !== null && tabList !== null);
            const tab0 = tabList.itemAtIndex(0);
            verify(tab0 !== null);

            try {
                // Top-left corner and bottom inset of All tabs hover the button.
                mouseMove(view, 0, 0);
                tryVerify(() => allBtn.hovered);
                mouseMove(view, allBtn.width * 0.5, tabBar.height - 1);
                tryVerify(() => allBtn.hovered);

                // Top and bottom insets of '+' hover the button.
                const newBtnX = newBtn.mapToItem(view, newBtn.width * 0.5, 0).x;
                mouseMove(view, newBtnX, 0);
                tryVerify(() => newBtn.hovered);
                mouseMove(view, newBtnX, tabBar.height - 1);
                tryVerify(() => newBtn.hovered);

                // Top padding (y = 0) above an inactive tab highlights and activates it.
                const tab0X = tab0.mapToItem(view, tab0.width * 0.3, 0).x;
                mouseMove(view, tab0X, 0);
                tryVerify(() => tabBar.hoveredIndex === 0);
                mouseClick(view, tab0X, 0);
                compare(manager.activeIndex, 0);
            } finally {
                mouseMove(view, view.width / 2, view.height / 2);
            }
        }

        function test_gridRubberBandWithTabBarPresent() {
            const manager = Fixture.folderTabManager;
            Fixture.populateFolder(12, 3, manager.activeTabPath);
            waitForRendering(view);

            const grid = findByType(view, "QQuickGridView");
            verify(grid !== null);
            const cell0 = grid.itemAtIndex(0);
            const cell1 = grid.itemAtIndex(1);
            verify(cell0 !== null && cell1 !== null);

            const topLeft = cell0.mapToItem(view, 0, 0);
            const secondCenter = cell1.mapToItem(view, cell1.width * 0.5, cell1.height * 0.5);
            mousePress(view, topLeft.x - 4, topLeft.y + 4, Qt.LeftButton);
            mouseMove(view, secondCenter.x, secondCenter.y, -1, Qt.LeftButton);
            verify(Fixture.folderView.grid.rubberBand.width > 0);
            mouseRelease(view, secondCenter.x, secondCenter.y, Qt.LeftButton);
            compare(Fixture.folderView.grid.rubberBand.width, 0);
            compare(Fixture.folderView.grid.model.currentIndex, 1);
        }
    }
}
