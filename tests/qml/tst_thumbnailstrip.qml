import QtQuick
import QtTest
import wynpix.bridges
import wynpix.style
import wynpix.ui
import wynpix.tests

// The thumbnail panel over the Fixture's ThumbnailPanelController and
// ThumbnailListModel: the content waits for the creation permission, a
// pinned panel takes its place at each side, a large directory keeps the
// delegates and the requests to the visible range, delivered thumbnails are
// drawn, pointer input reaches the model, and a floating panel slides in.
// The panel is a sibling of the TestCase, which is not visible and would not
// get input.
Item {
    id: root

    width: 1200
    height: 800

    MainPanel {
        id: panel

        controller: Fixture.thumbnailPanel
        chrome: Fixture.overlays.fullscreenChrome
    }

    TestCase {
        id: testCase

        readonly property int createTimeout: 3000
        readonly property int largeDirectory: 10000
        // More than a screen of cells plus the reuse pool, far fewer than
        // the directory.
        readonly property int delegateLimit: 60
        // The preloaded range of kStripPreloadDistance on both sides, in cells
        // of the test layout (cell width 80 + 2 * (9 + 2) = 102 pixels).
        readonly property int requestLimit: 80
        // Settings, folder view, pin, masonry, preview size +/- and page back/forward.
        readonly property int visiblePanelButtonCount: 8
        readonly property int previewSizeMin: 104
        readonly property int previewSizeMax: 512
        readonly property int previewSizeStep: 24
        readonly property int previewSizeGridStep: 8

        name: "ThumbnailStrip"
        when: windowShown

        SignalSpy {
            id: panelMinimizeSpy

            target: panel.controller
            signalName: "minimizeRequested"
        }

        SignalSpy {
            id: panelRestoreSpy

            target: panel.controller
            signalName: "restoreWindowedRequested"
        }

        SignalSpy {
            id: panelCloseSpy

            target: panel.controller
            signalName: "closeWindowRequested"
        }

        SignalSpy {
            id: panelDragSpy

            target: panel
            signalName: "fullscreenDragMoveRequested"
        }

        function findType(item, typeName) {
            if (item.toString().startsWith(typeName))
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findType(item.children[i], typeName);
                if (found)
                    return found;
            }
            return null;
        }

        function findText(item, text) {
            if (item.text === text && item.visible)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findText(item.children[i], text);
                if (found)
                    return found;
            }
            return null;
        }

        function findNamed(item, objectName) {
            if (item.objectName === objectName)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findNamed(item.children[i], objectName);
                if (found)
                    return found;
            }
            return null;
        }

        function collectButtons(item) {
            const result = [];
            const visit = current => {
                if (current.glyph !== undefined && current.active !== undefined && current.visible)
                    result.push(current);
                for (let i = 0; i < current.children.length; ++i)
                    visit(current.children[i]);
            };
            visit(item);
            return result;
        }

        function findButtonsByGlyph(item, glyph) {
            const matches = [];
            const buttons = collectButtons(item);
            for (let i = 0; i < buttons.length; ++i) {
                if (buttons[i].glyph === glyph)
                    matches.push(buttons[i]);
            }
            return matches;
        }

        function findButtonByGlyph(item, glyph) {
            const matches = findButtonsByGlyph(item, glyph);
            return matches.length > 0 ? matches[0] : null;
        }

        // The strip's ListView once the asynchronous content exists.
        function list() {
            tryVerify(() => findType(panel, "QQuickListView") !== null, createTimeout,
                      "the strip was not created");
            return findType(panel, "QQuickListView");
        }

        function allDelegates(view) {
            const result = [];
            const children = view.contentItem.children;
            for (let i = 0; i < children.length; ++i) {
                if (children[i].toString().startsWith("ThumbnailWidget"))
                    result.push(children[i]);
            }
            return result;
        }

        function cells(view) {
            return allDelegates(view).filter(cell => cell.visible);
        }

        function rectsOverlap(a, b) {
            return a.x < b.x + b.width && a.x + a.width > b.x
                   && a.y < b.y + b.height && a.y + a.height > b.y;
        }

        function collectListCellIssues(view, itemCount) {
            const layout = panel.controller.layout;
            const step = layout.horizontal ? layout.cellWidth : layout.cellHeight;
            const extent = layout.horizontal ? view.width : view.height;
            const viewStart = layout.horizontal ? view.contentX - view.originX
                                                : view.contentY - view.originY;
            if (!view || step <= 0 || extent <= 0)
                return "strip layout is not ready";
            const visible = cells(view);
            if (visible.length === 0)
                return "no visible cells";
            const byIndex = {};
            for (let i = 0; i < visible.length; ++i) {
                const cell = visible[i];
                if (byIndex[cell.index] !== undefined)
                    return "duplicate visible delegate for index " + cell.index;
                byIndex[cell.index] = cell;
                for (let j = i + 1; j < visible.length; ++j) {
                    if (rectsOverlap(cell, visible[j])) {
                        return "overlapping visible delegates for indices "
                               + cell.index + " and " + visible[j].index;
                    }
                }
                if (!cell.loaded)
                    return "cell " + cell.index + " is not loaded";
                if (!cell.hasImage)
                    return "cell " + cell.index + " has no image";
                if (cell.name.length === 0)
                    return "cell " + cell.index + " has empty name";
            }
            const firstIndex = Math.max(0, Math.floor(viewStart / step));
            const lastIndex = Math.min(itemCount - 1, Math.floor((viewStart + extent - 1) / step));
            for (let idx = firstIndex; idx <= lastIndex; ++idx) {
                if (byIndex[idx] === undefined)
                    return "missing visible delegate for index " + idx;
            }
            return "";
        }

        function cellOf(view, index) {
            const all = cells(view);
            for (let i = 0; i < all.length; ++i) {
                if (all[i].index === index)
                    return all[i];
            }
            return null;
        }

        function pinnedAt(position, previewsSize) {
            Fixture.configureThumbnailPanel(true, position, false,
                                            previewsSize === undefined ? -1 : previewsSize);
            Fixture.setPanelWindowSize(root.width, root.height);
        }

        function initTestCase() {
            Fixture.setShortcut("folderView", "");
            Fixture.setShortcut("openSettings", "");
        }

        function cleanup() {
            Fixture.setFullscreen(false);
            Fixture.setPanelMasonry(false);
            Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        }

        // Runs first (alphabetical order): creation was not allowed yet.
        function test_aaContentWaitsForTheFirstDocument() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            Fixture.populateThumbnails(20);
            verify(panel.visible);
            verify(panel.controller.docked);
            compare(panel.dockedBottom, panel.controller.layout.panelExtent);
            compare(findType(panel, "QQuickListView"), null);
            compare(Fixture.thumbnailRequestCount, 0);

            Fixture.allowThumbnailPanelCreation();
            list();
            tryVerify(() => Fixture.thumbnailRequestCount > 0, createTimeout);
            compare(Fixture.requestedThumbnailCount, 20);
        }

        function test_pinnedPanelTakesItsSide_data() {
            return [
                { tag: "top", position: SettingsEnums.PanelPosition.Top, horizontal: true },
                { tag: "bottom", position: SettingsEnums.PanelPosition.Bottom, horizontal: true },
                { tag: "left", position: SettingsEnums.PanelPosition.Left, horizontal: false },
                { tag: "right", position: SettingsEnums.PanelPosition.Right, horizontal: false }
            ];
        }

        function test_pinnedPanelTakesItsSide(data) {
            pinnedAt(data.position);
            const extent = panel.controller.layout.panelExtent;
            const view = list();
            compare(view.orientation, data.horizontal ? ListView.Horizontal : ListView.Vertical);
            if (data.horizontal) {
                compare(panel.width, root.width);
                compare(panel.height, extent);
                compare(panel.y, data.position === SettingsEnums.PanelPosition.Top ? 0
                                                                                 : root.height - extent);
            } else {
                compare(panel.height, root.height);
                compare(panel.width, extent);
                compare(panel.x, data.position === SettingsEnums.PanelPosition.Left ? 0
                                                                                  : root.width - extent);
            }
            const docked = panel.dockedTop + panel.dockedBottom + panel.dockedLeft + panel.dockedRight;
            compare(docked, extent);
        }

        // The strip outlives a change of side, so the scroll bar of the new
        // orientation must still be shown with its marker afterwards.
        function test_scrollBarSurvivesAnOrientationChange() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(largeDirectory);
            Fixture.selectThumbnail(0);
            const sides = [
                { position: SettingsEnums.PanelPosition.Left, horizontal: false },
                { position: SettingsEnums.PanelPosition.Bottom, horizontal: true },
                { position: SettingsEnums.PanelPosition.Right, horizontal: false },
                { position: SettingsEnums.PanelPosition.Top, horizontal: true }
            ];
            for (const side of sides) {
                pinnedAt(side.position);
                compare(list(), view, "the strip was recreated");
                compare(view.orientation, side.horizontal ? ListView.Horizontal : ListView.Vertical);
                const bar = findNamed(view.parent, side.horizontal ? "horizontalScrollBar"
                                                                   : "verticalScrollBar");
                const idle = findNamed(view.parent, side.horizontal ? "verticalScrollBar"
                                                                    : "horizontalScrollBar");
                verify(bar !== null && idle !== null);
                compare(bar.parent, view.parent);
                verify(bar.visible, "the scroll bar is hidden");
                verify(bar.size < 1.0);
                verify(bar.contentItem.visible, "the scroll bar handle is hidden");
                verify(!idle.visible, "the other orientation's scroll bar is shown");
            }
        }

        // The masonry mode draws its tiles in a view of their own and leaves
        // the list without delegates; the mode button switches back.
        function test_masonryModeDrawsTilesInPlaceOfTheList() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(20);
            verify(cells(view).length > 0);
            const tiles = findNamed(panel, "masonryTiles");
            verify(tiles !== null);
            verify(!tiles.visible);

            panel.controller.toggleMasonry();
            verify(panel.stripLayout.masonry);
            verify(tiles.visible);
            verify(!view.visible);
            compare(cells(view).length, 0);
            tryVerify(() => cells(tiles).length > 0, createTimeout, "no tiles were drawn");
            const bar = findNamed(panel, "masonryHorizontalScrollBar");
            const idle = findNamed(panel, "horizontalScrollBar");
            verify(bar !== null && idle !== null);
            verify(bar.visible, "the scroll bar of the tiles is hidden");
            verify(bar.size < 1.0);
            verify(!idle.visible, "the scroll bar of the list is shown");

            panel.controller.toggleMasonry();
            verify(!panel.stripLayout.masonry);
            verify(view.visible);
            verify(!tiles.visible);
            tryVerify(() => cells(view).length > 0, createTimeout, "the list has no cells");
        }

        // A Flickable keeps its position across the strip, so the tiles of a
        // strip that turned would have stayed out of view.
        function test_masonryTilesStayInViewWhenTheStripTurns() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            list();
            Fixture.setPanelMasonry(true);
            Fixture.populateThumbnails(largeDirectory / 10);
            const tiles = findNamed(panel, "masonryTiles");
            verify(tiles !== null);
            Fixture.selectThumbnail(500);
            tryVerify(() => tiles.contentX > 0, createTimeout, "the selection was not brought into view");
            const sides = [
                { position: SettingsEnums.PanelPosition.Left, horizontal: false },
                { position: SettingsEnums.PanelPosition.Bottom, horizontal: true },
                { position: SettingsEnums.PanelPosition.Right, horizontal: false }
            ];
            for (const side of sides) {
                pinnedAt(side.position);
                verify(panel.stripLayout.masonry);
                tryVerify(() => cells(tiles).length > 0, createTimeout, "no tiles in view");
                // Nothing is scrolled across the strip.
                compare(side.horizontal ? tiles.contentY : tiles.contentX, 0);
                for (const cell of cells(tiles)) {
                    const along = side.horizontal ? cell.x - tiles.contentX : cell.y - tiles.contentY;
                    const cellAlong = side.horizontal ? cell.width : cell.height;
                    const viewAlong = side.horizontal ? tiles.width : tiles.height;
                    verify(along + cellAlong > -Fixture.masonryWindowMargin
                           && along < viewAlong + Fixture.masonryWindowMargin,
                           "a tile is far out of view along the strip");
                    const cross = side.horizontal ? cell.y - tiles.contentY : cell.x - tiles.contentX;
                    const cellCross = side.horizontal ? cell.height : cell.width;
                    const viewCross = side.horizontal ? tiles.height : tiles.width;
                    verify(cross >= 0 && cross + cellCross <= viewCross,
                           "a tile lies outside the strip cross bounds");
                }
            }
        }

        // The selection stays in view across the switch, in both directions:
        // the list is given its model again at the same moment as it is
        // scrolled to the selection.
        function test_masonryToggleKeepsTheSelectionInView() {
            const selected = 150;
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(200);
            Fixture.selectThumbnail(selected);
            tryVerify(() => cellOf(view, selected) !== null, createTimeout,
                      "the selection was not brought into view");
            const tiles = findNamed(panel, "masonryTiles");

            panel.controller.toggleMasonry();
            verify(tiles.visible);
            tryVerify(() => tiles.contentX > 0, createTimeout, "the tiles stayed at the start");
            tryVerify(() => cells(tiles).some(cell => cell.itemIndex === selected), createTimeout,
                      "the selection is not among the tiles");

            panel.controller.toggleMasonry();
            verify(view.visible);
            tryVerify(() => view.contentX > 0, createTimeout, "the list stayed at the start");
            tryVerify(() => cellOf(view, selected) !== null, createTimeout,
                      "the selection is not among the cells");
        }

        // Regression test: pooling/reusing delegates across scroll, masonry
        // toggle (which resets model to null) and preview-size/side changes
        // must never leave stale unloaded or overlapping delegates in ListView.
        function test_masonryToggleAndScrollKeepVisibleCellsLoaded() {
            const directorySize = 200;
            const initialSelection = 40;
            const secondSelection = 90;
            const wheelClicks = 6;
            const wheelStep = -120;
            const resizedPreviewSize = 144;
            Fixture.allowThumbnailPanelCreation();
            Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, true);
            Fixture.setPanelWindowSize(root.width, root.height);
            const view = list();
            Fixture.populateThumbnails(directorySize);
            Fixture.selectThumbnail(0);
            tryVerify(() => Fixture.thumbnailRequestCount > 0, createTimeout);
            Fixture.deliverRequestedThumbnails();

            Fixture.selectThumbnail(initialSelection);
            for (let i = 0; i < wheelClicks; ++i)
                mouseWheel(view, view.width / 2, view.height / 2, 0, wheelStep);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "strip cells before masonry toggle did not load");

            panel.controller.toggleMasonry();
            verify(panel.stripLayout.masonry);
            tryVerify(() => allDelegates(view).length === 0, createTimeout,
                      "pooled delegates were not drained");

            panel.controller.toggleMasonry();
            verify(!panel.stripLayout.masonry);
            verify(view.visible);
            Fixture.selectThumbnail(secondSelection);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "strip cells after masonry exit did not load");
            compare(collectListCellIssues(view, directorySize), "");

            Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Left, true);
            Fixture.setPanelPreviewsSize(resizedPreviewSize);
            Fixture.setPanelWindowSize(root.width, root.height);
            compare(panel.controller.layout.thumbnailSize, resizedPreviewSize);
            Fixture.selectThumbnail(initialSelection);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "vertical resized strip cells did not load");
            compare(collectListCellIssues(view, directorySize), "");
        }

        function test_largeDirectoryKeepsToTheVisibleRange() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(largeDirectory);
            const atStart = Fixture.requestedThumbnailCount;
            verify(atStart > 0 && atStart <= requestLimit, "requested " + atStart);
            Fixture.selectThumbnail(largeDirectory / 2);
            const atSelection = Fixture.requestedThumbnailCount - atStart;
            verify(atSelection > 0 && atSelection <= requestLimit, "requested " + atSelection);
            verify(cells(view).length <= delegateLimit, "delegates " + cells(view).length);
            verify(view.contentX > 0, "the selection was not brought into view");
            Fixture.deliverRequestedThumbnails();

            // Scrolling with the wheel moves by items and requests only what
            // came into range.
            const before = Fixture.requestedThumbnailCount;
            const start = view.contentX;
            for (let i = 0; i < 20; ++i)
                mouseWheel(view, view.width / 2, view.height / 2, 0, -120);
            verify(view.contentX > start);
            verify(Fixture.requestedThumbnailCount - before <= requestLimit);
            verify(cells(view).length <= delegateLimit, "delegates " + cells(view).length);
        }

        function test_deliveredThumbnailsAreDrawn() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(30);
            Fixture.selectThumbnail(0);
            tryVerify(() => Fixture.thumbnailRequestCount > 0, createTimeout);
            // The selection requests its thumbnails synchronously, before the
            // ListView has polished and created the delegate.
            tryVerify(() => cellOf(view, 0) !== null, createTimeout);
            verify(Fixture.deliverRequestedThumbnails() > 0);
            const cell = cellOf(view, 0);
            verify(cell.loaded);
            verify(cell.selected);
            const image = findType(cell, "ThumbnailItem");
            verify(image.visible);
            verify(image.paintedRect.width > 0 && image.paintedRect.height > 0);
            // The 4:3 thumbnail fills the 4:3 image area.
            compare(image.paintedRect.width, panel.controller.layout.imageArea.width);
        }

        function test_extendedStyleShowsTheLabels() {
            Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Left, true);
            Fixture.setPanelWindowSize(root.width, root.height);
            list();
            Fixture.populateThumbnails(5);
            Fixture.selectThumbnail(1);
            tryVerify(() => Fixture.thumbnailRequestCount > 0, createTimeout);
            Fixture.deliverRequestedThumbnails();
            tryVerify(() => findText(panel, "item 1") !== null, createTimeout);
            verify(findText(panel, "64 x 48") !== null);
        }

        function test_pressActivatesTheItemUnderThePointer() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            Fixture.populateThumbnails(10);
            Fixture.selectThumbnail(0);
            tryVerify(() => cellOf(view, 2) !== null, createTimeout);
            const cell = cellOf(view, 2);
            mousePress(cell, cell.width / 2, cell.height / 2);
            mouseRelease(cell, cell.width / 2, cell.height / 2);
            compare(Fixture.lastActivatedThumbnail, 2);
        }

        function test_pinButtonPublishesTheChange() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            list();
            // The panel buttons have a glyph and the checked look (active).
            const buttons = collectButtons(panel);
            compare(buttons.length, visiblePanelButtonCount);
            let pinButton = null;
            for (let i = 0; i < buttons.length; ++i) {
                if (buttons[i].active)
                    pinButton = buttons[i];
            }
            verify(pinButton !== null, "the pin button does not show the pinned state");
            mouseClick(pinButton);
            compare(Fixture.lastPinRequest, 0);
            verify(!panel.controller.pinned);
            verify(!pinButton.active);
        }

        function test_previewSizeButtonsAdjustTheStrip() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            list();
            const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
            const zoomOut = findButtonByGlyph(panel, FluentIcons.ZoomOut20);
            verify(zoomIn !== null && zoomOut !== null, "preview size buttons are missing");

            // In a horizontal panel the +/- buttons sit at the bottom-left.
            const inPos = zoomIn.mapToItem(panel, 0, 0);
            const outPos = zoomOut.mapToItem(panel, 0, 0);
            verify(inPos.x < panel.width / 2 && outPos.x < panel.width / 2);
            verify(outPos.y > inPos.y);
            verify(zoomIn.enabled);
            verify(!zoomOut.enabled);

            // Stepping up crosses into the settings slider range and enables "-".
            mouseClick(zoomIn);
            compare(panel.controller.previewSize, previewSizeMin);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMin);
            verify(!zoomOut.enabled);

            const previousExtent = panel.extent;
            mouseClick(zoomIn);
            compare(panel.controller.previewSize, previewSizeMin + previewSizeStep);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMin + previewSizeStep);
            verify(zoomOut.enabled);
            verify(panel.extent > previousExtent);

            mouseClick(zoomOut);
            compare(panel.controller.previewSize, previewSizeMin);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMin);
            verify(!zoomOut.enabled);

            // Increasing immediately after disabling "-" at minimum must not bounce back.
            mouseClick(zoomIn);
            compare(panel.controller.previewSize, previewSizeMin + previewSizeStep);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMin + previewSizeStep);
            verify(zoomOut.enabled);
            wait(panel.pageRepeatDelay + panel.pageRepeatInterval);
            compare(panel.controller.previewSize, previewSizeMin + previewSizeStep);

            // Holding "-" down to minimum and then clicking "+" also stays increased.
            mousePress(zoomOut);
            tryVerify(() => panel.controller.previewSize === previewSizeMin,
                      createTimeout, "holding - did not reach minimum");
            mouseRelease(zoomOut);
            verify(!zoomOut.enabled);
            mouseClick(zoomIn);
            compare(panel.controller.previewSize, previewSizeMin + previewSizeStep);
            wait(panel.pageRepeatDelay + panel.pageRepeatInterval);
            compare(panel.controller.previewSize, previewSizeMin + previewSizeStep);

            mouseClick(zoomOut);
            compare(panel.controller.previewSize, previewSizeMin);
            verify(!zoomOut.enabled);

            // Holding "+" triggers auto-repeat steps.
            mousePress(zoomIn);
            tryVerify(() => panel.controller.previewSize >= previewSizeMin + 2 * previewSizeStep,
                      createTimeout, "holding + did not auto-repeat");
            mouseRelease(zoomIn);

            // Clamps at the upper bound and disables "+".
            Fixture.setPanelPreviewsSize(previewSizeMax - previewSizeGridStep);
            verify(zoomIn.enabled);
            mouseClick(zoomIn);
            compare(panel.controller.previewSize, previewSizeMax);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMax);
            verify(!zoomIn.enabled);
            verify(zoomOut.enabled);

            // In a vertical panel the +/- buttons sit at the bottom of the panel.
            pinnedAt(SettingsEnums.PanelPosition.Left);
            const vInPos = zoomIn.mapToItem(panel, 0, 0);
            const vOutPos = zoomOut.mapToItem(panel, 0, 0);
            verify(vInPos.y > panel.height / 2 && vOutPos.y > panel.height / 2);
            verify(vOutPos.x > vInPos.x);
            const previousWidth = panel.width;
            mouseClick(zoomIn);
            compare(Fixture.lastPreviewSizeRequest, previewSizeMin);
            verify(panel.width > previousWidth);
        }

        function test_pageButtonsLiveAtTopOfSecondaryBar() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom, previewSizeMin);
            const view = list();
            Fixture.populateThumbnails(50);

            const pageButtons = findButtonsByGlyph(panel, FluentIcons.ChevronDown20);
            compare(pageButtons.length, 2);
            const backward = pageButtons[0];
            const forward = pageButtons[1];
            const bPos = backward.mapToItem(panel, 0, 0);
            const fPos = forward.mapToItem(panel, 0, 0);
            const inPos = findButtonByGlyph(panel, FluentIcons.ZoomIn20).mapToItem(panel, 0, 0);
            // Left column (secondary bar), above the preview size buttons.
            verify(bPos.x < panel.width / 2 && fPos.x < panel.width / 2);
            verify(bPos.y < fPos.y && fPos.y < inPos.y);
            verify(!backward.enabled);
            verify(forward.enabled);

            mouseClick(forward);
            tryVerify(() => view.contentX > 0, createTimeout, "forward page button did not scroll");
            verify(backward.enabled);

            // In a vertical panel the page buttons sit at the bottom-right end.
            pinnedAt(SettingsEnums.PanelPosition.Left, previewSizeMin);
            const vbPos = backward.mapToItem(panel, 0, 0);
            const vfPos = forward.mapToItem(panel, 0, 0);
            const vOutPos = findButtonByGlyph(panel, FluentIcons.ZoomOut20).mapToItem(panel, 0, 0);
            verify(vbPos.y > panel.height / 2 && vfPos.y > panel.height / 2);
            verify(vbPos.x > vOutPos.x && vfPos.x > vbPos.x);
        }

        function test_panelButtonsKeepTheirGeometryWhenThePanelTurns() {
            pinnedAt(SettingsEnums.PanelPosition.Bottom, previewSizeMin);
            list();

            const sides = [
                { position: SettingsEnums.PanelPosition.Right, horizontal: false },
                { position: SettingsEnums.PanelPosition.Bottom, horizontal: true },
                { position: SettingsEnums.PanelPosition.Left, horizontal: false },
                { position: SettingsEnums.PanelPosition.Top, horizontal: true },
                { position: SettingsEnums.PanelPosition.Bottom, horizontal: true }
            ];
            for (const side of sides) {
                pinnedAt(side.position, previewSizeMin);
                compare(panel.horizontal, side.horizontal);

                const pin = findButtonByGlyph(panel, FluentIcons.Pin20);
                const masonry = findButtonByGlyph(panel, FluentIcons.Masonry20);
                const folderView = findButtonByGlyph(panel, FluentIcons.Grid20);
                const settings = findButtonByGlyph(panel, FluentIcons.Settings20);
                const pageButtons = findButtonsByGlyph(panel, FluentIcons.ChevronDown20);
                verify(pin !== null && masonry !== null && folderView !== null && settings !== null);
                compare(pageButtons.length, 2);

                for (const button of [pin, masonry, folderView, settings, pageButtons[0], pageButtons[1]]) {
                    compare(button.width, panel.buttonSize);
                    compare(button.height, panel.buttonSize);
                    const pos = button.mapToItem(panel, 0, 0);
                    verify(pos.x >= 0 && pos.x + button.width <= panel.width);
                    verify(pos.y >= 0 && pos.y + button.height <= panel.height);
                }

                const pPos = pin.mapToItem(panel, 0, 0);
                const mPos = masonry.mapToItem(panel, 0, 0);
                const gPos = folderView.mapToItem(panel, 0, 0);
                const sPos = settings.mapToItem(panel, 0, 0);
                const bPos = pageButtons[0].mapToItem(panel, 0, 0);
                const fPos = pageButtons[1].mapToItem(panel, 0, 0);
                if (side.horizontal) {
                    compare(pPos.x, mPos.x);
                    compare(pPos.y + pin.height, mPos.y);
                    compare(gPos.x, sPos.x);
                    compare(gPos.y + folderView.height, sPos.y);
                    compare(bPos.x, fPos.x);
                    compare(bPos.y + pageButtons[0].height, fPos.y);
                } else {
                    compare(pPos.y, mPos.y);
                    compare(mPos.x + masonry.width, pPos.x);
                    compare(sPos.y, gPos.y);
                    compare(sPos.x + settings.width, gPos.x);
                    compare(bPos.y, fPos.y);
                    compare(bPos.x + pageButtons[0].width, fPos.x);
                }
            }
        }

        function test_floatingPanelSlidesIn() {
            Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Bottom, false);
            Fixture.setPanelWindowSize(root.width, root.height);
            // An unpinned panel stays until the pointer is away from it.
            Fixture.panelPointerMoved(Qt.point(root.width / 2, root.height / 2), Qt.NoButton);
            tryCompare(panel, "visible", false, createTimeout);
            compare(panel.dockedBottom, 0);
            Fixture.panelPointerMoved(Qt.point(root.width / 2, root.height - 2), Qt.NoButton);
            verify(panel.controller.shown);
            verify(panel.visible);
            tryCompare(panel, "slide", 0, createTimeout);
            compare(panel.dockedBottom, 0);
            // Away from the panel it slides out after the hide delay.
            Fixture.panelPointerMoved(Qt.point(root.width / 2, root.height / 2), Qt.NoButton);
            tryCompare(panel, "visible", false, createTimeout);
        }

        function test_resizeWhileScrolledAtEndAndEdgeSwipe_data() {
            return [
                { tag: "horizontal", position: SettingsEnums.PanelPosition.Bottom, horizontal: true },
                { tag: "vertical", position: SettingsEnums.PanelPosition.Left, horizontal: false }
            ];
        }

        // Regression test: shrinking thumbnails, right-button swiping to the
        // end, enlarging thumbnails several times, and swiping to the end again
        // must keep ListView origin at 0 and show all trailing thumbnails.
        function test_resizeWhileScrolledAtEndAndEdgeSwipe(data) {
            const directorySize = 104;
            const shrinkClicks = 4;
            const growClicks = 6;
            const gestureDragPx = 80;

            Fixture.allowThumbnailPanelCreation();
            pinnedAt(data.position);
            const view = list();
            const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
            const zoomOut = findButtonByGlyph(panel, FluentIcons.ZoomOut20);
            verify(zoomIn !== null && zoomOut !== null);

            Fixture.populateThumbnails(directorySize);
            Fixture.selectThumbnail(0);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "initial strip cells did not load");

            for (let i = 0; i < shrinkClicks && zoomOut.enabled; ++i)
                mouseClick(zoomOut);

            const swipeStart = Qt.point(view.width / 2, view.height / 2);
            const swipeToEndDelta = data.horizontal ? Qt.point(-gestureDragPx, 0)
                                                    : Qt.point(0, -gestureDragPx);
            mousePress(view, swipeStart.x, swipeStart.y, Qt.RightButton);
            mouseMove(view, swipeStart.x + swipeToEndDelta.x, swipeStart.y + swipeToEndDelta.y, 0, Qt.RightButton);
            mouseRelease(view, swipeStart.x + swipeToEndDelta.x, swipeStart.y + swipeToEndDelta.y, Qt.RightButton);

            tryVerify(() => !panel.controller.model.canScrollForward, createTimeout,
                      "first edge swipe did not reach the end");
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells at end after first swipe did not load");

            for (let i = 0; i < growClicks && zoomIn.enabled; ++i)
                mouseClick(zoomIn);

            tryCompare(view, data.horizontal ? "originX" : "originY", 0, createTimeout);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells after enlarging from end did not load");

            mousePress(view, swipeStart.x, swipeStart.y, Qt.RightButton);
            mouseMove(view, swipeStart.x + swipeToEndDelta.x, swipeStart.y + swipeToEndDelta.y, 0, Qt.RightButton);
            mouseRelease(view, swipeStart.x + swipeToEndDelta.x, swipeStart.y + swipeToEndDelta.y, Qt.RightButton);

            tryVerify(() => !panel.controller.model.canScrollForward, createTimeout,
                      "second edge swipe did not reach the end");
            tryCompare(view, data.horizontal ? "originX" : "originY", 0, createTimeout);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells at end after second swipe did not load");

            const visible = cells(view);
            verify(visible.length > 1, "expected multiple visible cells at end, got " + visible.length);
            verify(cellOf(view, directorySize - 1) !== null, "last item is not visible");
            compare(collectListCellIssues(view, directorySize), "");
        }

        // Regression test: increasing preview size preserves existing loaded
        // thumbnails (no clock placeholders) and subsequent non-reset settings
        // updates keep them loaded.
        function test_previewSizeIncreasePreservesLoadedThumbnails() {
            const directorySize = 60;
            const growClicks = 3;

            Fixture.allowThumbnailPanelCreation();
            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            const view = list();
            const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
            verify(zoomIn !== null);

            Fixture.populateThumbnails(directorySize);
            Fixture.selectThumbnail(1);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "initial cells did not load");

            for (let i = 0; i < growClicks && zoomIn.enabled; ++i) {
                mouseClick(zoomIn);
                for (const cell of cells(view)) {
                    verify(cell.loaded, "cell " + cell.index + " lost loaded state on zoom in");
                    verify(cell.hasImage, "cell " + cell.index + " lost image on zoom in");
                }
                tryVerify(() => collectListCellIssues(view, directorySize) === "", createTimeout,
                          "cells had layout issues after zoom in");
            }

            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells after preview size increase did not stay loaded");

            // Re-applying panel settings (e.g. toggling another panel option)
            // keeps loaded thumbnails intact.
            Fixture.setPanelPreviewsSize(panel.controller.previewSize);
            compare(collectListCellIssues(view, directorySize), "");
        }

        // Regression test: resizing while scrolled near the end keeps origin
        // normalized at 0 and preserves both the selected item and loaded
        // cells (both when focusOn scrolls and when selection stays in view).
        function test_resizeNearEndWithSelectionInViewKeepsOriginAndOffset() {
            const directorySize = 104;
            const selectedNearEnd = 96;
            const growClicks = 3;

            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            Fixture.allowThumbnailPanelCreation();
            const view = list();
            const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
            verify(zoomIn !== null);

            Fixture.populateThumbnails(directorySize);
            Fixture.selectThumbnail(selectedNearEnd);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells near end did not load");
            verify(view.contentX > 0);
            verify(cellOf(view, selectedNearEnd) !== null);

            for (let i = 0; i < growClicks && zoomIn.enabled; ++i)
                mouseClick(zoomIn);

            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return view.originX === 0
                    && cellOf(view, selectedNearEnd) !== null
                    && collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells near end after resize did not settle with selection in view");
            compare(view.originX, 0);
            compare(collectListCellIssues(view, directorySize), "");

            // Resizing once more while selection is already near the start of
            // the current viewport (no scrollTo() needed) preserves the
            // relative offset and keeps origin at 0.
            const firstVisible = Math.floor(view.contentX / panel.controller.layout.cellWidth) + 1;
            Fixture.selectThumbnail(firstVisible);
            const zoomOut = findButtonByGlyph(panel, FluentIcons.ZoomOut20);
            verify(zoomOut !== null && zoomOut.enabled);
            mouseClick(zoomOut);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return view.originX === 0
                    && cellOf(view, firstVisible) !== null
                    && collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells after zoom out with selection in view did not settle");
        }

        // Regression test: scrolling via ScrollBar after populate() must clear
        // any prior pending scroll target so a later zoom does not snap back to 0.
        function test_scrollBarDragThenZoomDoesNotSnapBackToZero() {
            const directorySize = 104;
            const targetBarFraction = 0.5;

            pinnedAt(SettingsEnums.PanelPosition.Bottom);
            Fixture.allowThumbnailPanelCreation();
            const view = list();
            const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
            const bar = findNamed(view.parent, "horizontalScrollBar");
            verify(zoomIn !== null && bar !== null);

            Fixture.populateThumbnails(directorySize);
            Fixture.selectThumbnail(0);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "initial cells did not load");

            // Drag the scroll bar to ~50% (populate() previously ran scrollTo(0, 0)).
            const startX = bar.position * bar.width + 4;
            const endX = bar.width * targetBarFraction;
            const midY = bar.height / 2;
            mousePress(bar, startX, midY, Qt.LeftButton);
            mouseMove(bar, endX, midY, 0, Qt.LeftButton);
            mouseRelease(bar, endX, midY, Qt.LeftButton);
            verify(view.contentX > view.width, "scroll bar drag did not scroll past first page");

            const visibleIdx = Math.floor(view.contentX / panel.controller.layout.cellWidth) + 2;
            Fixture.selectThumbnail(visibleIdx);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells after scrollbar drag did not load");

            mouseClick(zoomIn);
            tryVerify(() => {
                Fixture.deliverRequestedThumbnails();
                return view.originX === 0
                    && cellOf(view, visibleIdx) !== null
                    && collectListCellIssues(view, directorySize) === "";
            }, createTimeout, "cells after zoom following scrollbar drag did not settle");
            verify(view.contentX > view.width,
                   "strip snapped back toward 0 after zoom following scrollbar drag; contentX=" + view.contentX);
        }

        function test_fullscreenCloseButtonRequestsWindowClose_data() {
            return [
                { tag: "top", position: SettingsEnums.PanelPosition.Top },
                { tag: "right", position: SettingsEnums.PanelPosition.Right }
            ];
        }

        function test_fullscreenCloseButtonRequestsWindowClose(data) {
            pinnedAt(data.position, previewSizeMin);
            list();
            Fixture.setFullscreen(true);
            verify(panel.controller.exitButtonVisible);
            const isTop = data.position === SettingsEnums.PanelPosition.Top;
            const prefix = isTop ? "topPanel" : "panel";
            const windowControls = findNamed(panel, prefix + "WindowControls");
            const otherControls = findNamed(panel, (isTop ? "panel" : "topPanel") + "WindowControls");
            verify(windowControls !== null && windowControls.visible);
            verify(otherControls !== null && !otherControls.visible);
            const minimizeBtn = findNamed(panel, prefix + "MinimizeButton");
            const restoreBtn = findNamed(panel, prefix + "RestoreButton");
            const closeBtn = findNamed(panel, prefix + "CloseButton");
            verify(minimizeBtn !== null && restoreBtn !== null && closeBtn !== null);
            compare(minimizeBtn.Accessible.name, qsTr("Minimize"));
            compare(restoreBtn.Accessible.name, qsTr("Restore"));
            compare(closeBtn.Accessible.name, qsTr("Close"));
            compare(findButtonsByGlyph(panel, FluentIcons.Dismiss16).length, 0);
            // Let Row lay out the newly visible window controls row.
            waitForRendering(panel);

            Fixture.clearInputLog();
            panelMinimizeSpy.clear();
            panelRestoreSpy.clear();
            mouseClick(minimizeBtn);
            compare(panelMinimizeSpy.count, 1);
            mouseClick(restoreBtn);
            compare(panelRestoreSpy.count, 1);
            compare(Fixture.lastInvoked, "");

            Fixture.clearInputLog();
            panelCloseSpy.clear();
            // Fires on click (release), not on press, so button.down clears before standby hides the window.
            mousePress(closeBtn);
            verify(closeBtn.down, "press did not reach the fullscreen close button");
            compare(panelCloseSpy.count, 0);
            mouseRelease(closeBtn);
            compare(panelCloseSpy.count, 1);
            verify(!closeBtn.down);
            compare(Fixture.lastInvoked, "");
        }

        function test_topFullscreenHeaderShowsInfoDragAndWindowControls() {
            Fixture.setInfoBarFullscreen(true);
            Fixture.setInfoBarFileName("sample_photo.png");
            try {
                pinnedAt(SettingsEnums.PanelPosition.Top, previewSizeMin);
                const view = list();
                Fixture.setFullscreen(true);
                verify(panel.topHeaderVisible);
                compare(panel.controller.topHeaderHeight, Theme.metrics.topPanelHeight);
                compare(panel.extent, panel.stripLayout.panelExtent + Theme.metrics.topPanelHeight);
                compare(panel.height, panel.extent);

                const topHeader = findNamed(panel, "topPanelHeader");
                const infoBar = findNamed(panel, "topPanelInfoBar");
                const dragArea = findNamed(panel, "topHeaderDragArea");
                const windowControls = findNamed(panel, "topPanelWindowControls");
                verify(topHeader !== null && topHeader.visible);
                verify(infoBar !== null && infoBar.visible);
                verify(dragArea !== null && dragArea.dragEnabled);
                verify(windowControls !== null && windowControls.visible);
                waitForRendering(panel);

                compare(topHeader.height, Theme.metrics.topPanelHeight);
                // Info bar remains visible regardless of the floating fade timer.
                verify(Fixture.overlays.fullscreenChrome.infoBarActive);
                verify(findText(infoBar, "sample_photo.png") !== null);

                // Strip and both side button columns start below topHeader and do not overflow.
                const headerBottom = topHeader.mapToItem(panel, 0, 0).y + topHeader.height;
                const viewTop = view.mapToItem(panel, 0, 0).y;
                compare(viewTop, headerBottom);
                compare(viewTop + view.height, panel.height - panel.borderWidth);

                const toolbarButtons = [
                    findButtonByGlyph(panel, FluentIcons.Settings20),
                    findButtonByGlyph(panel, FluentIcons.Grid20),
                    findButtonByGlyph(panel, FluentIcons.Masonry20),
                    findButtonByGlyph(panel, FluentIcons.Pin20)
                ];
                const rects = [];
                for (const button of toolbarButtons) {
                    verify(button !== null && button.visible);
                    const pos = button.mapToItem(panel, 0, 0);
                    verify(pos.y >= headerBottom);
                    verify(pos.y + button.height <= panel.height - panel.borderWidth);
                    rects.push(Qt.rect(pos.x, pos.y, button.width, button.height));
                }
                for (let i = 0; i < rects.length; ++i) {
                    for (let j = i + 1; j < rects.length; ++j)
                        verify(!rectsOverlap(rects[i], rects[j]),
                               "top toolbar buttons overlap: " + rects[i] + " vs " + rects[j]);
                }

                // Right column aligns under the window close button (5 px right margin)
                // and secondaryButtons aligns symmetrically on the left (5 px left margin).
                const closeBtn = findNamed(panel, "topPanelCloseButton");
                verify(closeBtn !== null);
                const closeRight = closeBtn.mapToItem(panel, 0, 0).x + closeBtn.width - closeBtn.rightInset;
                for (const rect of rects)
                    compare(rect.x + rect.width, closeRight);
                const zoomIn = findButtonByGlyph(panel, FluentIcons.ZoomIn20);
                const zoomOut = findButtonByGlyph(panel, FluentIcons.ZoomOut20);
                const pageButtons = findButtonsByGlyph(panel, FluentIcons.ChevronDown20);
                verify(zoomIn !== null && zoomOut !== null);
                compare(zoomIn.mapToItem(panel, 0, 0).x, panel.buttonEdgeMargin);
                compare(zoomOut.mapToItem(panel, 0, 0).x, panel.buttonEdgeMargin);
                for (const pageButton of pageButtons)
                    compare(pageButton.mapToItem(panel, 0, 0).x, panel.buttonEdgeMargin);

                // Dragging the empty top header space emits fullscreenDragMoveRequested.
                panelDragSpy.clear();
                const startX = dragArea.width / 2;
                const startY = dragArea.height / 2;
                mousePress(dragArea, startX, startY, Qt.LeftButton);
                mouseMove(dragArea, startX + 30, startY + 20, 0, Qt.LeftButton);
                mouseRelease(dragArea, startX + 30, startY + 20, Qt.LeftButton);
                compare(panelDragSpy.count, 1);

                // Turning infoBarFullscreen off hides the info bar while keeping header & controls.
                Fixture.setInfoBarFullscreen(false);
                verify(!infoBar.visible);
                verify(topHeader.visible);
                verify(windowControls.visible);
            } finally {
                Fixture.setInfoBarFullscreen(false);
            }
        }

        function test_rightFullscreenMasonryMinSizeToolbarButtonsDoNotOverlap() {
            pinnedAt(SettingsEnums.PanelPosition.Right, previewSizeMin);
            list();
            Fixture.setPanelMasonry(true);
            Fixture.setFullscreen(true);
            verify(panel.stripLayout.masonry);
            compare(panel.controller.previewSize, previewSizeMin);
            verify(panel.controller.exitButtonVisible);
            const windowControls = findNamed(panel, "panelWindowControls");
            verify(windowControls !== null && windowControls.visible);
            waitForRendering(panel);

            const wcPos = windowControls.mapToItem(panel, 0, 0);
            verify(wcPos.x >= 0 && wcPos.x + windowControls.width <= panel.width);
            verify(wcPos.y >= 0 && wcPos.y + windowControls.height <= panel.height);
            const wcBottom = wcPos.y + windowControls.height;
            const settings = findButtonByGlyph(panel, FluentIcons.Settings20);
            const folderView = findButtonByGlyph(panel, FluentIcons.Grid20);
            const masonry = findButtonByGlyph(panel, FluentIcons.Masonry20);
            const pin = findButtonByGlyph(panel, FluentIcons.Pin20);
            const toolbarButtons = [settings, folderView, masonry, pin];
            const rects = [];
            for (const button of toolbarButtons) {
                verify(button !== null && button.visible);
                const pos = button.mapToItem(panel, 0, 0);
                verify(pos.x >= 0 && pos.x + button.width <= panel.width);
                verify(pos.y >= wcBottom);
                rects.push(Qt.rect(pos.x, pos.y, button.width, button.height));
            }
            for (let i = 0; i < rects.length; ++i) {
                for (let j = i + 1; j < rects.length; ++j)
                    verify(!rectsOverlap(rects[i], rects[j]),
                           "toolbar buttons overlap at minimum masonry size: "
                           + rects[i] + " vs " + rects[j]);
            }
            // Right-side toolbar buttons align horizontally with windowControls
            // (5 px right margin) and keep symmetric 5 px left margin plus gap.
            const closeBtn = findNamed(panel, "panelCloseButton");
            const restoreBtn = findNamed(panel, "panelRestoreButton");
            verify(closeBtn !== null && restoreBtn !== null);
            const closeRight = closeBtn.mapToItem(panel, 0, 0).x + closeBtn.width - closeBtn.rightInset;
            const restoreRight = restoreBtn.mapToItem(panel, 0, 0).x + restoreBtn.width;
            const settingsRect = rects[0];
            const folderRect = rects[1];
            const masonryRect = rects[2];
            const pinRect = rects[3];
            compare(pinRect.x + pinRect.width, closeRight);
            compare(masonryRect.x + masonryRect.width, restoreRight);
            compare(panel.width - (pinRect.x + pinRect.width), panel.verticalButtonEdgeMargin);
            compare(settingsRect.x, panel.stripLayout.borderWidth + panel.verticalButtonEdgeMargin);
            verify(masonryRect.x - (folderRect.x + folderRect.width) >= panel.buttonSpacing);
        }

        function test_viewAndSettingsButtonsFireOnRelease() {
            pinnedAt(SettingsEnums.PanelPosition.Right, previewSizeMin);
            list();
            waitForRendering(panel);

            const cases = [
                { glyph: FluentIcons.Grid20, action: "folderView" },
                { glyph: FluentIcons.Settings20, action: "openSettings" }
            ];
            for (const entry of cases) {
                const btn = findButtonByGlyph(panel, entry.glyph);
                verify(btn !== null && btn.visible);
                Fixture.clearInputLog();
                mousePress(btn);
                verify(btn.down, "press did not reach " + entry.action + " button");
                compare(Fixture.lastInvoked, "");
                mouseRelease(btn);
                compare(Fixture.lastInvoked, entry.action);
                verify(!btn.down, entry.action + " button stayed pressed after release");
            }
        }
    }
}
