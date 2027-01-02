import QtQuick
import QtTest
import wynpix.bridges
import wynpix.style
import wynpix.ui
import wynpix.tests

// The folder view over the Fixture's FolderViewController, FolderGridController
// and their ThumbnailListModel: a large directory keeps the delegates and the
// requests to the visible rows, the pointer selects, activates, draws the
// rubber band and asks for the context menu, keys move and letters do not,
// drops keep their target, the name filter is published and focused by its
// action, the top bar wraps, and the places panel shows the bookmarks. The view is a sibling of the
// TestCase, which is not visible and would not get input.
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

        readonly property int createTimeout: 3000
        readonly property int largeDirectory: 10000
        readonly property int dirCount: 3
        // More than a screen of cells plus the reuse pool, far fewer than the
        // directory.
        readonly property int delegateLimit: 200
        readonly property int compactWidth: 500
        // Far into the directory, far from its end at any width.
        readonly property int scrolledPages: 30
        readonly property int scrollSettleMs: 100
        readonly property int treeSettleMs: 200
        // Its end in the wide grid comes well before its end in the compact one.
        readonly property int smallDirectory: 73
        readonly property int nameFilterTimeout: 1000
        readonly property url droppedFile: "file:///C:/images/dropped.png"
        readonly property int copyAction: 1
        readonly property int moveAction: 2

        name: "FolderView"
        when: windowShown

        SignalSpy {
            id: closeWindowSpy

            target: Fixture.folderView
            signalName: "closeWindowRequested"
        }

        SignalSpy {
            id: placesDirectorySpy

            target: Fixture.folderView
            signalName: "directorySelected"
        }

        SignalSpy {
            id: placesNewTabSpy

            target: Fixture.folderView
            signalName: "openDirectoryInNewTabRequested"
        }

        SignalSpy {
            id: placesCopySpy

            target: Fixture.folderView
            signalName: "copyUrlsRequested"
        }

        SignalSpy {
            id: placesDropMenuSpy

            target: Fixture.folderView
            signalName: "dropMenuRequested"
        }

        SignalSpy {
            id: windowDragMoveSpy

            target: Fixture.folderView
            signalName: "windowDragMoveRequested"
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
            if (item.text === text)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findText(item.children[i], text);
                if (found)
                    return found;
            }
            return null;
        }

        function findButtonByGlyph(item, glyph) {
            if (item.glyph === glyph && item.visible)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findButtonByGlyph(item.children[i], glyph);
                if (found)
                    return found;
            }
            return null;
        }

        function findDropMenu() {
            for (let i = 0; i < view.children.length; ++i) {
                const child = view.children[i];
                if (child.toString().startsWith("QQuickLoader") && child.item
                        && child.item.toString().startsWith("DropActionMenu")) {
                    return child.item;
                }
            }
            return null;
        }

        function grid() {
            return findType(view, "QQuickGridView");
        }

        function cellOf(index) {
            const children = grid().contentItem.children;
            for (let i = 0; i < children.length; ++i) {
                const child = children[i];
                if (child.toString().startsWith("ThumbnailWidget") && child.visible
                        && child.index === index)
                    return child;
            }
            return null;
        }

        function centreOf(index) {
            const cell = cellOf(index);
            verify(cell !== null, "no cell for item " + index);
            return cell.mapToItem(root, cell.width / 2, cell.height / 2);
        }

        function initTestCase() {
            Fixture.setShortcut("documentView", "");
            Fixture.setShortcut("exit", "");
            Fixture.setShortcut("goUp", "");
            Fixture.setShortcut("openSettings", "");
            Fixture.setShortcut("togglePlacesPanel", "");
            Fixture.setFolderViewActive(true);
        }

        function init() {
            root.width = 1200;
            Fixture.setFolderScrollOptions(false, false);
            Fixture.populateFolder(40, dirCount, "C:/");
            Fixture.deliverFolderThumbnails();
            tryVerify(() => cellOf(0) !== null, createTimeout, "the grid shows no cells");
        }

        function cleanup() {
            Fixture.dragLeaveExternal(root.Window.window);
            Fixture.setFolderScrollOptions(false, false);
            root.width = 1200;
        }

        function visibleCells() {
            const result = [];
            const children = grid().contentItem.children;
            for (let i = 0; i < children.length; ++i) {
                const child = children[i];
                if (child.toString().startsWith("ThumbnailWidget") && child.visible)
                    result.push(child);
            }
            return result;
        }

        function rectsOverlap(a, b) {
            return a.x < b.x + b.width && a.x + a.width > b.x
                   && a.y < b.y + b.height && a.y + a.height > b.y;
        }

        function waitForGridToSettle() {
            tryVerify(() => {
                const contentY = grid().contentY;
                wait(scrollSettleMs);
                return grid().contentY === contentY;
            }, createTimeout, "the grid did not settle");
        }

        function waitForTreeToSettle(tree, model, targetIndex) {
            let dirty = false;
            const markDirty = function() { dirty = true; };
            model.layoutChanged.connect(markDirty);
            model.rowsInserted.connect(markDirty);
            model.rowsRemoved.connect(markDirty);
            try {
                tryVerify(() => {
                    dirty = false;
                    const rowsBefore = tree.rows;
                    const targetRowBefore = tree.rowAtIndex(targetIndex);
                    if (targetRowBefore < 0)
                        return false;
                    wait(treeSettleMs);
                    return !dirty && tree.rows === rowsBefore
                           && tree.rowAtIndex(targetIndex) === targetRowBefore;
                }, createTimeout, "the folder tree did not settle");
            } finally {
                model.layoutChanged.disconnect(markDirty);
                model.rowsInserted.disconnect(markDirty);
                model.rowsRemoved.disconnect(markDirty);
            }
        }

        function collectGridCellIssues(itemCount) {
            const g = grid();
            const layout = Fixture.folderView.grid.layout;
            if (!g || layout.columns <= 0 || layout.cellHeight <= 0)
                return "grid layout is not ready";
            const cells = visibleCells();
            if (cells.length === 0)
                return "no visible cells";
            const byIndex = {};
            for (let i = 0; i < cells.length; ++i) {
                const cell = cells[i];
                if (byIndex[cell.index] !== undefined)
                    return "duplicate visible delegate for index " + cell.index;
                byIndex[cell.index] = cell;
                for (let j = i + 1; j < cells.length; ++j) {
                    if (rectsOverlap(cell, cells[j])) {
                        return "overlapping visible delegates for indices "
                               + cell.index + " and " + cells[j].index;
                    }
                }
                if (!cell.loaded)
                    return "cell " + cell.index + " is not loaded";
                if (!cell.hasImage)
                    return "cell " + cell.index + " has no image";
                if (cell.name.length === 0)
                    return "cell " + cell.index + " has empty name";
            }
            const totalRows = Math.ceil(itemCount / layout.columns);
            const viewTop = g.contentY - g.originY;
            const firstRow = Math.max(0, Math.floor(viewTop / layout.cellHeight));
            const lastRow = Math.min(totalRows - 1,
                                     Math.floor((viewTop + g.height - 1) / layout.cellHeight));
            const lastItem = Math.min(itemCount - 1, (lastRow + 1) * layout.columns - 1);
            for (let idx = firstRow * layout.columns; idx <= lastItem; ++idx) {
                if (byIndex[idx] === undefined)
                    return "missing visible delegate for index " + idx;
            }
            return "";
        }

        function deliverAndVerifyCells(itemCount, label) {
            tryVerify(() => {
                Fixture.deliverFolderThumbnails();
                return collectGridCellIssues(itemCount) === "";
            }, createTimeout, label);
            compare(collectGridCellIssues(itemCount), "");
        }

        function test_narrowTopBarWrapsControls() {
            const label = findText(view, qsTranslate("FolderView", "Grid size"));
            verify(label !== null);
            verify(label.visible);
            const singleRowY = label.mapToItem(view, 0, 0).y;
            root.width = compactWidth;
            tryVerify(() => label.mapToItem(view, 0, 0).y > singleRowY);
            verify(label.visible);
        }

        function test_doubleClickActivates() {
            const point = centreOf(5);
            mouseClick(root, point.x, point.y);
            compare(Fixture.folderView.grid.model.currentIndex, 5);
            compare(Fixture.lastFolderRequest, "");
            mouseDoubleClickSequence(root, point.x, point.y);
            compare(Fixture.lastFolderRequest, "activated:5");
        }

        function test_dropOpensMenuForCopyMoveAndCancel() {
            // External drop onto a file targets the current directory (-1).
            const filePoint = centreOf(4);
            verify(Fixture.dropExternalFile(root.Window.window, filePoint, droppedFile));
            compare(Fixture.lastFolderRequest, "");
            tryVerify(() => view.dropMenuCreated, createTimeout);
            const menu = findDropMenu();
            verify(menu !== null);
            tryVerify(() => menu.opened, createTimeout);
            waitForRendering(menu.contentItem);

            const copyItem = menu.itemAt(0);
            const moveItem = menu.itemAt(1);
            const cancelItem = menu.itemAt(2);
            compare(copyItem.text, qsTranslate("FolderView", "Copy here"));
            compare(moveItem.text, qsTranslate("FolderView", "Move here"));
            compare(cancelItem.text, qsTranslate("FolderView", "Cancel"));

            mouseClick(copyItem);
            tryVerify(() => !menu.visible, createTimeout);
            compare(Fixture.lastFolderRequest, "drop:-1:" + copyAction);

            // Dropping onto a folder opens the Copy here/Move here/Cancel menu without running yet.
            Fixture.clearFolderRequest();
            const folderPoint = centreOf(1);
            verify(Fixture.dropExternalFile(root.Window.window, folderPoint, droppedFile));
            compare(Fixture.lastFolderRequest, "");
            tryVerify(() => menu.opened, createTimeout);
            waitForRendering(menu.contentItem);
            mouseClick(moveItem);
            tryVerify(() => !menu.visible, createTimeout);
            compare(Fixture.lastFolderRequest, "drop:1:" + moveAction);

            // Clicking Cancel closes the menu without transferring.
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalFile(root.Window.window, folderPoint, droppedFile));
            tryVerify(() => menu.opened, createTimeout);
            waitForRendering(menu.contentItem);
            mouseClick(cancelItem);
            tryVerify(() => !menu.visible, createTimeout);
            compare(Fixture.lastFolderRequest, "");

            // Dismissing with Escape cancels without transferring.
            Fixture.clearFolderRequest();
            verify(Fixture.dropExternalFile(root.Window.window, folderPoint, droppedFile));
            tryVerify(() => menu.opened, createTimeout);
            keyClick(Qt.Key_Escape);
            tryVerify(() => !menu.visible, createTimeout);
            compare(Fixture.lastFolderRequest, "");

            // Resetting the directory while the menu is open closes it.
            verify(Fixture.dropExternalFile(root.Window.window, folderPoint, droppedFile));
            tryVerify(() => menu.opened, createTimeout);
            Fixture.populateFolder(40, dirCount, "C:/");
            tryVerify(() => !menu.visible, createTimeout);
            compare(Fixture.lastFolderRequest, "");
        }

        // The grid's keys are action shortcuts: the grid does not move on
        // its own.
        function test_keysGoToTheActions() {
            const point = centreOf(2);
            mouseClick(root, point.x, point.y);
            Fixture.clearInputLog();
            keyClick(Qt.Key_Right);
            compare(Fixture.lastKey, Qt.Key_Right);
            compare(Fixture.folderView.grid.model.currentIndex, 2);
            keyClick(Qt.Key_X);
            compare(Fixture.lastKey, Qt.Key_X);
            compare(Fixture.lastFolderRequest, "");
        }

        // The mouse back and forward buttons are action shortcuts over the
        // grid ("folderBack", "folderForward") and leave the selection alone.
        function test_backAndForwardButtonsGoToTheActions() {
            const point = centreOf(2);
            mouseClick(root, point.x, point.y);
            Fixture.clearInputLog();
            mousePress(root, point.x, point.y, Qt.BackButton);
            mouseRelease(root, point.x, point.y, Qt.BackButton);
            mousePress(root, point.x, point.y, Qt.ForwardButton);
            mouseRelease(root, point.x, point.y, Qt.ForwardButton);
            tryCompare(Fixture, "mouseButtons", [Qt.BackButton, Qt.ForwardButton]);
            compare(Fixture.folderView.grid.model.currentIndex, 2);
        }

        // Middle-click selects an unselected item under the pointer and forwards
        // the button to Actions, while keeping existing multi-selection or
        // selection on empty space intact.
        function test_middleButtonSelectsUnselectedItemAndGoesToActions() {
            const firstImage = centreOf(3);
            const secondImage = centreOf(4);
            mouseClick(root, firstImage.x, firstImage.y);
            Fixture.clearInputLog();

            mousePress(root, secondImage.x, secondImage.y, Qt.MiddleButton);
            mouseRelease(root, secondImage.x, secondImage.y, Qt.MiddleButton);
            tryCompare(Fixture, "mouseButtons", [Qt.MiddleButton]);
            compare(Fixture.folderView.grid.model.currentIndex, 4);
            compare(Fixture.folderView.grid.selectedImageCount, 1);
            verify(!cellOf(3).selected);
            verify(cellOf(4).selected);

            // Rapid middle-clicking must not trigger double-click activation.
            Fixture.clearInputLog();
            mouseDoubleClickSequence(root, secondImage.x, secondImage.y, Qt.MiddleButton);
            tryCompare(Fixture, "mouseButtons", [Qt.MiddleButton, Qt.MiddleButton]);
            compare(Fixture.lastFolderRequest, "");

            // Extra buttons beyond Back/Forward reach Actions without altering selection.
            Fixture.clearInputLog();
            mousePress(root, firstImage.x, firstImage.y, Qt.ExtraButton3);
            mouseRelease(root, firstImage.x, firstImage.y, Qt.ExtraButton3);
            tryCompare(Fixture, "mouseButtons", [Qt.ExtraButton3]);
            compare(Fixture.folderView.grid.model.currentIndex, 4);

            mouseClick(root, firstImage.x, firstImage.y);
            mouseClick(root, secondImage.x, secondImage.y, Qt.LeftButton, Qt.ControlModifier);
            compare(Fixture.folderView.grid.selectedImageCount, 2);
            Fixture.clearInputLog();

            mousePress(root, firstImage.x, firstImage.y, Qt.MiddleButton);
            mouseRelease(root, firstImage.x, firstImage.y, Qt.MiddleButton);
            tryCompare(Fixture, "mouseButtons", [Qt.MiddleButton]);
            compare(Fixture.folderView.grid.selectedImageCount, 2);
            verify(cellOf(3).selected);
            verify(cellOf(4).selected);

            Fixture.populateFolder(2, 0, "C:/");
            tryVerify(() => cellOf(0) !== null && cellOf(1) !== null, createTimeout);
            mouseClick(root, centreOf(0).x, centreOf(0).y);
            Fixture.clearInputLog();
            const emptyPoint = grid().mapToItem(root, grid().width / 2, grid().height - 10);
            mousePress(root, emptyPoint.x, emptyPoint.y, Qt.MiddleButton);
            mouseRelease(root, emptyPoint.x, emptyPoint.y, Qt.MiddleButton);
            tryCompare(Fixture, "mouseButtons", [Qt.MiddleButton]);
            compare(Fixture.folderView.grid.selectedImageCount, 1);
            compare(Fixture.folderView.grid.model.currentIndex, 0);
        }

        // If a modal confirmation dialog swallows the middle-button release,
        // hovering other thumbnails must still work afterwards.
        function test_hoverStaysActiveAfterMiddleClickWithoutRelease() {
            const firstImage = centreOf(3);
            const secondImage = centreOf(4);
            Fixture.clearInputLog();

            mouseMove(root, firstImage.x, firstImage.y);
            verify(cellOf(3).hovered);

            mousePress(root, firstImage.x, firstImage.y, Qt.MiddleButton);
            tryCompare(Fixture, "mouseButtons", [Qt.MiddleButton]);

            mouseMove(root, secondImage.x, secondImage.y);
            verify(!cellOf(3).hovered);
            verify(cellOf(4).hovered);
            mouseRelease(root, secondImage.x, secondImage.y, Qt.MiddleButton);
        }

        function test_largeDirectoryKeepsTheDelegatesBounded() {
            Fixture.populateFolder(largeDirectory, dirCount, "C:/");
            tryVerify(() => Fixture.folderThumbnailRequestCount > 0, createTimeout);
            const delivered = Fixture.deliverFolderThumbnails();
            verify(delivered > 0 && delivered < largeDirectory / 10,
                   "requested " + delivered + " thumbnails");
            verify(grid().contentItem.children.length < delegateLimit);
            tryVerify(() => cellOf(0) !== null && cellOf(0).loaded, createTimeout);
            // Scrolling to the end requests the last rows.
            const point = centreOf(0);
            mouseClick(root, point.x, point.y);
            Fixture.selectLastFolderItem();
            tryVerify(() => cellOf(largeDirectory - 1) !== null, createTimeout);
            verify(grid().contentItem.children.length < delegateLimit);
        }

        // GridView keeps the row of its first delegate when the columns change;
        // a grid widened inside the directory still starts at the top, where
        // the model scrolls to.
        function test_widenedGridKeepsItsRowsInPlace() {
            const wideColumns = Fixture.folderView.grid.layout.columns;
            root.width = compactWidth;
            tryVerify(() => Fixture.folderView.grid.layout.columns < wideColumns);
            Fixture.populateFolder(largeDirectory, dirCount, "C:/");
            const model = Fixture.folderView.grid.model;
            for (let page = 0; page < scrolledPages; ++page)
                model.scrollPage(true);
            tryVerify(() => {
                const contentY = grid().contentY;
                wait(scrollSettleMs);
                return contentY > 0 && grid().contentY === contentY;
            }, createTimeout, "the grid did not settle");
            root.width = 1200;
            tryVerify(() => Fixture.folderView.grid.layout.columns === wideColumns);
            tryCompare(grid(), "originY", 0);
            // The delegates sit where the model expects their rows.
            const layout = Fixture.folderView.grid.layout;
            const first = grid().indexAt(0, grid().contentY + grid().topMargin);
            verify(first > 0);
            compare(cellOf(first).y, Math.floor(first / layout.columns) * layout.cellHeight);
        }

        // Regression test (without originY shift): partial thumbnail delivery,
        // small scroll, narrowing, further scrolling, full delivery and
        // re-maximizing keep every visible delegate loaded and non-overlapping.
        function test_resizeAndScrollWithoutOriginShiftKeepsCellsValid() {
            const directorySize = 400;
            const partialDeliveryCount = 12;
            const smallWheelStep = -40;
            const minCompactColumns = 2;
            const maxCompactColumns = 3;
            const wideWidth = 1200;
            const wideColumns = Fixture.folderView.grid.layout.columns;
            Fixture.setFolderScrollOptions(true, true);
            Fixture.populateFolder(directorySize, dirCount, "C:/");
            tryVerify(() => cellOf(0) !== null, createTimeout, "the grid shows no cells");
            Fixture.selectFolderItem(0);
            tryVerify(() => Fixture.folderThumbnailRequestCount > 0, createTimeout);
            verify(Fixture.deliverFolderThumbnailsUpTo(partialDeliveryCount) > 0);

            const g = grid();
            const centerX = g.x + g.width / 2;
            const centerY = g.y + g.height / 2;
            mouseWheel(root, centerX, centerY, 0, smallWheelStep);
            waitForGridToSettle();
            verify(g.contentY > 0);
            compare(g.originY, 0);

            root.width = compactWidth;
            tryVerify(() => {
                const cols = Fixture.folderView.grid.layout.columns;
                return cols >= minCompactColumns && cols <= maxCompactColumns;
            }, createTimeout);
            compare(g.originY, 0);

            const model = Fixture.folderView.grid.model;
            model.scrollPage(true);
            waitForGridToSettle();
            deliverAndVerifyCells(directorySize, "compact grid cells did not load");

            root.width = wideWidth;
            tryVerify(() => Fixture.folderView.grid.layout.columns === wideColumns, createTimeout);
            tryCompare(g, "originY", 0);
            waitForGridToSettle();
            deliverAndVerifyCells(directorySize, "re-maximized grid cells did not load");
        }

        // Regression test (with originY shift and normalizeOrigin()): deep
        // scroll, narrowing to 2-3 columns, scrolling, thumbnail delivery and
        // re-maximizing must not leave pooled/unloaded delegates in the grid.
        function test_resizeAndScrollWithNormalizeOriginKeepsCellsValid() {
            const directorySize = largeDirectory;
            const selectedItemIndex = 21;
            const deepScrollPages = 6;
            const minRowsScrolled = 3;
            const minCompactColumns = 2;
            const maxCompactColumns = 3;
            const minOriginChanges = 2;
            const wideWidth = 1200;
            const wideColumns = Fixture.folderView.grid.layout.columns;
            Fixture.setFolderScrollOptions(true, true);
            Fixture.populateFolder(directorySize, dirCount, "C:/");
            tryVerify(() => cellOf(0) !== null, createTimeout, "the grid shows no cells");
            tryVerify(() => Fixture.folderThumbnailRequestCount > 0, createTimeout);
            Fixture.deliverFolderThumbnails();

            Fixture.selectFolderItem(selectedItemIndex);
            const model = Fixture.folderView.grid.model;
            for (let page = 0; page < deepScrollPages; ++page)
                model.scrollPage(true);
            waitForGridToSettle();
            const g = grid();
            verify(g.contentY > Fixture.folderView.grid.layout.cellHeight * minRowsScrolled);

            const originSpy = Qt.createQmlObject(
                'import QtTest; SignalSpy { signalName: "originYChanged" }',
                testCase, "originSpy");
            originSpy.target = g;
            try {
                root.width = compactWidth;
                tryVerify(() => {
                    const cols = Fixture.folderView.grid.layout.columns;
                    return cols >= minCompactColumns && cols <= maxCompactColumns;
                }, createTimeout);
                tryVerify(() => originSpy.count >= minOriginChanges && g.originY === 0,
                          createTimeout, "normalizeOrigin did not restore originY");
            } finally {
                originSpy.destroy();
            }

            model.scrollPage(true);
            waitForGridToSettle();
            deliverAndVerifyCells(directorySize,
                                  "compact grid cells after normalizeOrigin did not load");

            root.width = wideWidth;
            tryVerify(() => Fixture.folderView.grid.layout.columns === wideColumns, createTimeout);
            tryCompare(g, "originY", 0);
            waitForGridToSettle();
            deliverAndVerifyCells(directorySize,
                                  "re-maximized grid cells after normalizeOrigin did not load");
        }

        // A grid widened at the end of a small directory shows its last row
        // rather than the space past it.
        function test_widenedGridShowsTheLastRow() {
            const wideColumns = Fixture.folderView.grid.layout.columns;
            root.width = compactWidth;
            tryVerify(() => Fixture.folderView.grid.layout.columns < wideColumns);
            Fixture.populateFolder(smallDirectory, dirCount, "C:/");
            Fixture.selectLastFolderItem();
            tryVerify(() => cellOf(smallDirectory - 1) !== null, createTimeout);
            root.width = 1200;
            tryVerify(() => Fixture.folderView.grid.layout.columns === wideColumns);
            tryCompare(grid(), "originY", 0);
            const last = cellOf(smallDirectory - 1);
            verify(last !== null);
            verify(last.y >= grid().contentY && last.y + last.height <= grid().contentY + grid().height,
                   "the last cell at " + last.y + " is out of the viewport at " + grid().contentY);
        }

        function test_nameFilterIsPublished() {
            const field = findType(view, "SearchField");
            verify(field !== null);
            mouseClick(field);
            keyClick(Qt.Key_A);
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:a", nameFilterTimeout);
            // The field follows the controller.
            Fixture.folderView.editNameFilter("");
            compare(field.text, "");
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:", nameFilterTimeout);

            keyClick(Qt.Key_A);
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:a", nameFilterTimeout);
            // So does the clear button.
            mouseClick(field, field.width - field.rightPadding / 2, field.height / 2);
            compare(Fixture.folderView.nameFilter, "");
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:", nameFilterTimeout);
            // The typing goes on in the field.
            keyClick(Qt.Key_B);
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:b", nameFilterTimeout);
            mouseClick(field, field.width - field.rightPadding / 2, field.height / 2);
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:", nameFilterTimeout);
        }

        // The action focuses the field with its text selected; Enter and Down
        // hand the focus back to the grid and keep the filter.
        function test_nameFilterActionFocusesTheField() {
            const field = findType(view, "SearchField");
            verify(field !== null);
            Fixture.folderView.editNameFilter("ab");
            const keys = [Qt.Key_Return, Qt.Key_Enter, Qt.Key_Down];
            for (const key of keys) {
                const point = centreOf(2);
                mouseClick(root, point.x, point.y);
                Fixture.focusNameFilter();
                verify(field.contentItem.activeFocus, "no focus for key " + key);
                compare(field.contentItem.selectedText, "ab");
                keyClick(key);
                verify(!field.activeFocus, "the field kept the focus on key " + key);
                compare(field.text, "ab");
                // The next key goes to the actions, not to the field.
                Fixture.clearInputLog();
                keyClick(Qt.Key_Right);
                compare(Fixture.lastKey, Qt.Key_Right);
            }
            Fixture.folderView.editNameFilter("");
        }

        // Escape clears the filter first, then hands the focus to the grid.
        function test_escapeClearsTheNameFilterThenLeaves() {
            const field = findType(view, "SearchField");
            verify(field !== null);
            const point = centreOf(2);
            mouseClick(root, point.x, point.y);
            Fixture.folderView.editNameFilter("ab");
            Fixture.focusNameFilter();
            keyClick(Qt.Key_Escape);
            compare(Fixture.folderView.nameFilter, "");
            compare(field.text, "");
            verify(field.contentItem.activeFocus);
            keyClick(Qt.Key_Escape);
            verify(!field.activeFocus);
            Fixture.clearInputLog();
            keyClick(Qt.Key_Right);
            compare(Fixture.lastKey, Qt.Key_Right);
            // The cleared filter is published late; it stays out of the next
            // test.
            tryCompare(Fixture, "lastFolderRequest", "nameFilter:", nameFilterTimeout);
            Fixture.clearFolderRequest();
        }

        function test_placesPanelShowsTheBookmarks() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            verify(!places.visible);
            Fixture.folderView.setPlacesPanelEnabled(true);
            tryVerify(() => places.visible && places.width > 0);
            waitForRendering(view);
            const list = findType(places, "QQuickListView");
            verify(list !== null);
            compare(list.count, Fixture.folderView.bookmarks.items.rowCount());
            verify(list.count > 0);
            // The grid keeps the remaining width.
            tryVerify(() => grid().mapToItem(view, 0, 0).x > places.width);
            Fixture.folderView.setPlacesPanelEnabled(false);
            tryVerify(() => !places.visible);
        }

        function findSplitHandle(splitView) {
            const containers = splitView.contentItem
                               ? [splitView, splitView.contentItem]
                               : [splitView];
            for (let c = 0; c < containers.length; ++c) {
                const items = containers[c].children;
                for (let i = 0; i < items.length; ++i) {
                    const child = items[i];
                    if (child.toString().startsWith("QQuickRectangle")
                            && child.containmentMask !== null) {
                        return child;
                    }
                }
            }
            return null;
        }

        function test_placesPanelSplitHandleAlignsWithDividerAndResizes() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            let splitView = places.parent;
            while (splitView !== null && !splitView.toString().includes("SplitView_"))
                splitView = splitView.parent;
            verify(splitView !== null, "SplitView ancestor of PlacesPanel not found");

            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            const originalWidth = Fixture.folderView.placesPanelWidth;
            try {
                // Hidden PlacesPanel hides the divider handle too.
                Fixture.folderView.setPlacesPanelEnabled(false);
                tryVerify(() => !places.visible);
                waitForRendering(view);
                const hiddenHandle = findSplitHandle(splitView);
                verify(hiddenHandle === null || !hiddenHandle.visible);

                Fixture.folderView.setPlacesPanelEnabled(true);
                tryVerify(() => places.visible && places.width > 0 && places.height > 0);
                waitForRendering(view);

                const handle = findSplitHandle(splitView);
                verify(handle !== null, "SplitView handle not found");
                verify(handle.visible);
                compare(handle.width, 1);
                compare(handle.x, places.x + places.width);

                const mask = handle.containmentMask;
                verify(mask !== null);
                verify(mask.x < 0);
                verify(mask.x + mask.width > handle.width);

                // Dragging directly along the visible 1 px divider line resizes PlacesPanel.
                const startWidth = places.width;
                const handleCenter = handle.mapToItem(root, handle.width / 2, handle.height / 2);
                const dragDelta = 60;
                mousePress(root, handleCenter.x, handleCenter.y, Qt.LeftButton);
                mouseMove(root, handleCenter.x + dragDelta, handleCenter.y, -1, Qt.LeftButton);
                mouseRelease(root, handleCenter.x + dragDelta, handleCenter.y, Qt.LeftButton);

                tryVerify(() => Math.abs(places.width - (startWidth + dragDelta)) <= 2,
                          createTimeout, "dragging the divider did not resize PlacesPanel");
                compare(handle.x, places.x + places.width);
            } finally {
                Fixture.folderView.resizePlacesPanel(originalWidth);
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_driveShortcutsNavigateAndScrollToDriveRoot() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            const wasBookmarksExpanded = Fixture.folderView.bookmarksExpanded;
            const previousHeight = root.height;
            try {
                Fixture.folderView.setPlacesPanelEnabled(true);
                tryVerify(() => places.visible && places.width > 0 && places.height > 0);
                if (!wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                const bookmarkList = findType(places, "QQuickListView");
                verify(bookmarkList !== null);
                tryVerify(() => bookmarkList.itemAtIndex(0) !== null);
                const bookmarkRowBackground = findType(bookmarkList.itemAtIndex(0), "RowBackground");
                verify(bookmarkRowBackground !== null);
                const rowBackgroundLeft = bookmarkRowBackground.mapToItem(places, 0, 0).x;

                root.height = 180;
                if (Fixture.folderView.bookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();

                const model = Fixture.folderView.folderTree;
                tryVerify(() => model && model.rowCount() > 0);
                const shortcuts = findType(places, "QQuickFlow");
                verify(shortcuts !== null);
                compare(shortcuts.visible, model.rowCount() > 1);
                if (model.rowCount() <= 1)
                    return;
                let drivePaths = "";
                let drivePathsStableSince = Date.now();
                tryVerify(() => {
                    const paths = [];
                    for (let i = 0; i < shortcuts.children.length; ++i) {
                        const child = shortcuts.children[i];
                        if (child.drivePath !== undefined)
                            paths.push(child.drivePath);
                    }
                    const currentPaths = paths.join("|");
                    if (currentPaths !== drivePaths) {
                        drivePaths = currentPaths;
                        drivePathsStableSince = Date.now();
                    }
                    return paths.length === model.rowCount() && paths.length > 1
                           && Date.now() - drivePathsStableSince >= 250;
                }, createTimeout, "drive roots did not settle");

                function buttonAtIndex(driveIndex) {
                    for (let i = 0; i < shortcuts.children.length; ++i) {
                        const child = shortcuts.children[i];
                        if (child.index === driveIndex)
                            return child;
                    }
                    return null;
                }

                const tree = findType(places, "QQuickTreeView");
                verify(tree !== null);
                const firstIndex = model.index(0, 0);
                const secondIndex = model.index(1, 0);
                const firstButton = buttonAtIndex(0);
                const secondButton = buttonAtIndex(1);
                verify(firstButton !== null);
                verify(secondButton !== null);
                verify(firstButton.visible && secondButton.visible);
                verify(firstButton.enabled && secondButton.enabled);
                verify(firstButton.width >= 30 && secondButton.width >= 30);
                compare(firstButton.height, 23);
                compare(secondButton.height, 23);
                verify(Math.abs(firstButton.mapToItem(places, 0, 0).x - rowBackgroundLeft) <= 1);

                const firstPath = firstButton.drivePath;
                const secondPath = secondButton.drivePath;
                const firstNormalizedPath = firstPath.replace(/\\/g, "/").toLowerCase();
                const secondNormalizedPath = secondPath.replace(/\\/g, "/").toLowerCase();
                Fixture.populateFolder(40, dirCount, firstPath + "shortcut-test");
                verify(firstButton.activeDrive);
                verify(!secondButton.activeDrive);
                compare(firstButton.background.color, Theme.tokens.rowSelected);

                const firstRow = tree.rowAtIndex(firstIndex);
                verify(firstRow >= 0);
                if (!tree.isExpanded(firstRow))
                    tree.expand(firstRow);
                tryVerify(() => tree.isExpanded(tree.rowAtIndex(firstIndex)));
                tryVerify(() => tree.height > 0);
                tryVerify(() => tree.contentHeight > tree.height);
                // Wait for the first drive's asynchronous QFileSystemModel
                // listing to settle so rows inserted above secondIndex cannot
                // shift it after the drive button aligns it to the top.
                const driveTreeSettleMs = 250;
                const contentHeightEpsilon = 0.5;
                let lastSecondRow = -1;
                let lastContentHeight = -1;
                let treeLayoutStableSince = Date.now();
                tryVerify(() => {
                    const row = tree.rowAtIndex(secondIndex);
                    const contentHeight = tree.contentHeight;
                    if (row !== lastSecondRow
                            || Math.abs(contentHeight - lastContentHeight) > contentHeightEpsilon) {
                        lastSecondRow = row;
                        lastContentHeight = contentHeight;
                        treeLayoutStableSince = Date.now();
                    }
                    return row > 0 && contentHeight > tree.height
                           && Date.now() - treeLayoutStableSince >= driveTreeSettleMs;
                }, createTimeout, "expanded drive tree did not settle");
                const secondRowBeforeClick = tree.rowAtIndex(secondIndex);
                verify(secondRowBeforeClick > 0);
                const maxContentY = Math.max(0, tree.contentHeight - tree.height);
                const targetContentY = Math.min(secondRowBeforeClick * places.rowHeight,
                                                 maxContentY);
                tree.contentY = targetContentY > 0
                                ? Math.max(0, targetContentY - 2 * places.rowHeight)
                                : maxContentY;
                const oldContentY = tree.contentY;
                verify(Math.abs(oldContentY - targetContentY) >= 1);

                placesDirectorySpy.clear();
                mouseClick(secondButton);
                tryVerify(() => placesDirectorySpy.count === 1);
                compare(placesDirectorySpy.signalArguments[0][0].replace(/\\/g, "/").toLowerCase(),
                        secondNormalizedPath);
                compare(tree.selectionModel.currentIndex, secondIndex);
                tryVerify(() => tree.isExpanded(tree.rowAtIndex(secondIndex)));
                verify(tree.isExpanded(tree.rowAtIndex(firstIndex)));
                Fixture.populateFolder(40, dirCount, secondPath + "shortcut-test");
                verify(secondButton.activeDrive);
                verify(!firstButton.activeDrive);

                tryVerify(() => tree.rowAtIndex(secondIndex) >= 0
                                && tree.contentY !== oldContentY, createTimeout,
                          "contentY did not move: before=" + oldContentY + ", after="
                          + tree.contentY + ", targetRow=" + tree.rowAtIndex(secondIndex)
                          + ", target="
                          + targetContentY + ", max=" + maxContentY);
                const pollIntervalMs = 50;
                let aligned = false;
                let scrollDiag = "";
                const deadline = Date.now() + createTimeout;
                while (Date.now() < deadline) {
                    const row = tree.rowAtIndex(secondIndex);
                    const targetY = row * places.rowHeight;
                    const expectedTop = targetY - Math.min(targetY,
                                                           Math.max(0, tree.contentHeight
                                                                    - tree.height));
                    let matchedTop = null;
                    for (let i = 0; i < tree.contentItem.children.length; ++i) {
                        const item = tree.contentItem.children[i];
                        if (item.toString().startsWith("TreeRow") && item.row === row
                                && item.visible) {
                            const top = item.mapToItem(tree, 0, 0).y;
                            matchedTop = top;
                            if (Math.abs(top - expectedTop) <= 1) {
                                aligned = true;
                                break;
                            }
                        }
                    }
                    if (aligned)
                        break;
                    scrollDiag = "row=" + row + ", top=" + matchedTop
                                 + ", expectedTop=" + expectedTop
                                 + ", contentY=" + tree.contentY
                                 + ", contentHeight=" + tree.contentHeight
                                 + ", height=" + tree.height;
                    wait(pollIntervalMs);
                }
                verify(aligned, "drive row did not align: " + scrollDiag);

                placesDirectorySpy.clear();
                mouseClick(secondButton);
                tryVerify(() => placesDirectorySpy.count === 1);
                compare(placesDirectorySpy.signalArguments[0][0].replace(/\\/g, "/").toLowerCase(),
                        secondNormalizedPath);
                compare(tree.selectionModel.currentIndex, secondIndex);

                Fixture.populateFolder(40, dirCount, firstPath + "shortcut-test");
                verify(firstButton.activeDrive);
                verify(!secondButton.activeDrive);
                placesDirectorySpy.clear();
                mouseClick(firstButton);
                tryVerify(() => placesDirectorySpy.count === 1);
                compare(placesDirectorySpy.signalArguments[0][0].replace(/\\/g, "/").toLowerCase(),
                        firstNormalizedPath);
                compare(tree.selectionModel.currentIndex, firstIndex);
                verify(tree.isExpanded(tree.rowAtIndex(firstIndex)));
            } finally {
                root.height = previousHeight;
                if (Fixture.folderView.bookmarksExpanded !== wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_placesPanelMiddleClickOpensBookmarksAndTreeFoldersInNewTab() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            try {
                Fixture.folderView.setPlacesPanelEnabled(true);
                tryVerify(() => places.visible);
                waitForRendering(view);

                // Middle-click on a bookmark opens it in a new tab without navigating the current one.
                const list = findType(places, "QQuickListView");
                verify(list !== null);
                tryVerify(() => list.itemAtIndex(0) !== null);
                const bookmarkRow = list.itemAtIndex(0);
                const bookmarkPt = bookmarkRow.mapToItem(root, bookmarkRow.width / 2, bookmarkRow.height / 2);
                placesDirectorySpy.clear();
                placesNewTabSpy.clear();
                Fixture.clearFolderRequest();
                mouseClick(root, bookmarkPt.x, bookmarkPt.y, Qt.MiddleButton);
                compare(placesDirectorySpy.count, 0);
                compare(placesNewTabSpy.count, 1);
                compare(placesNewTabSpy.signalArguments[0][0], bookmarkRow.path);
                compare(Fixture.lastFolderRequest, "openInNewTab:" + bookmarkRow.path);

                // Middle-click on a filesystem tree row opens it in a new tab without changing selection.
                const tree = findType(places, "QQuickTreeView");
                verify(tree !== null);
                let targetRow = null;
                tryVerify(() => {
                    const children = tree.contentItem.children;
                    let fallbackRow = null;
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i];
                        if (child.toString().startsWith("TreeRow") && child.visible) {
                            if (!fallbackRow)
                                fallbackRow = child;
                            if (!child.current) {
                                targetRow = child;
                                return true;
                            }
                        }
                    }
                    if (fallbackRow) {
                        targetRow = fallbackRow;
                        return true;
                    }
                    return false;
                }, createTimeout, "no visible TreeRow in PlacesPanel");
                const wasCurrent = targetRow.current;
                const treePt = targetRow.mapToItem(root, targetRow.width / 2, targetRow.height / 2);
                placesDirectorySpy.clear();
                placesNewTabSpy.clear();
                Fixture.clearFolderRequest();
                mouseClick(root, treePt.x, treePt.y, Qt.MiddleButton);
                compare(placesDirectorySpy.count, 0);
                compare(placesNewTabSpy.count, 1);
                verify(placesNewTabSpy.signalArguments[0][0].length > 0);
                compare(targetRow.current, wasCurrent);
            } finally {
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_placesPanelTreeDragAutoScrollsAndUpdatesTarget() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            const wasBookmarksExpanded = Fixture.folderView.bookmarksExpanded;
            const wasTreeExpanded = Fixture.folderView.treeExpanded;
            const previousHeight = root.height;
            const testFolder = Fixture.createTempFolder("TreeAutoScroll");
            const tempSubfolders = [];
            for (let i = 0; i < 16; ++i)
                tempSubfolders.push(Fixture.createTempFolder("TreeAutoScroll/sub_" + i));
            const tempFile = Fixture.createTempFile("TreeAutoScrollSrc/dragged.png");
            const dragUrl = Qt.resolvedUrl("file:///" + tempFile);
            try {
                root.height = 360;
                Fixture.folderView.setPlacesPanelEnabled(true);
                if (!wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                if (!wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                tryVerify(() => places.visible && places.width > 0 && places.height > 0);
                const tree = findType(places, "QQuickTreeView");
                verify(tree !== null);
                const model = Fixture.folderView.folderTree;
                tryVerify(() => model && model.rowCount() > 0);

                // Expand the test folder directly inside the tree so it reliably overflows.
                Fixture.populateFolder(40, dirCount, testFolder);
                tryVerify(() => Fixture.folderView.hasCurrentFolder);
                tree.expandToIndex(Fixture.folderView.currentFolder);
                tryVerify(() => tree.contentHeight > tree.height + 2 * places.rowHeight,
                          createTimeout, "tree did not overflow for auto-scroll test");
                waitForTreeToSettle(tree, model, Fixture.folderView.currentFolder);
                tryVerify(() => {
                    const children = tree.contentItem.children;
                    for (let i = 0; i < children.length; ++i) {
                        if (children[i].toString().startsWith("TreeRow") && children[i].visible)
                            return true;
                    }
                    return false;
                }, createTimeout, "no visible TreeRow in PlacesPanel");

                function treeRowDelegate(row) {
                    const children = tree.contentItem.children;
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i];
                        if (child.toString().startsWith("TreeRow") && child.visible
                                && child.row === row) {
                            return child;
                        }
                    }
                    return null;
                }

                // Scroll to the top and hold a dragged file near the bottom edge.
                tree.contentY = tree.originY;
                waitForRendering(view);
                const treeOriginInRoot = tree.mapToItem(root, 0, 0);
                const bottomHoldPt = Qt.point(treeOriginInRoot.x + tree.width * 0.5,
                                              treeOriginInRoot.y + tree.height - 6);
                const initialContentY = tree.contentY;
                verify(Fixture.dragEnterExternalUrls(root.Window.window, bottomHoldPt, [dragUrl]));
                verify(places.treeUrlDragActive);
                const initialTargetRow = tree.dragTargetRow;
                verify(initialTargetRow >= 0);
                verify(places.treeInAutoScrollZone);
                tryVerify(() => {
                    const delegate = treeRowDelegate(tree.dragTargetRow);
                    const bg = delegate ? findType(delegate, "RowBackground") : null;
                    return bg !== null && !bg.hovered;
                }, createTimeout, "row hover stayed visible while auto-scrolling started");

                // Without moving the cursor, contentY scrolls down and dragTargetRow advances,
                // while row hover stays hidden during active scrolling.
                tryVerify(() => tree.contentY > initialContentY + places.rowHeight
                                && tree.dragTargetRow > initialTargetRow,
                          createTimeout, "tree did not auto-scroll down or update target row");
                tryVerify(() => {
                    const currentRow = tree.dragTargetRow;
                    if (currentRow <= initialTargetRow)
                        return false;
                    const delegate = treeRowDelegate(currentRow);
                    const bg = delegate ? findType(delegate, "RowBackground") : null;
                    if (!bg)
                        return false;
                    return places.treeInAutoScrollZone ? !bg.hovered : bg.hovered;
                }, createTimeout, "row hover did not match active auto-scroll state");

                // Moving out of the edge zone stops auto-scroll and highlights the target row.
                const centerHoldPt = Qt.point(treeOriginInRoot.x + tree.width * 0.5,
                                              treeOriginInRoot.y + tree.height * 0.5);
                verify(Fixture.dragMoveExternalUrls(root.Window.window, centerHoldPt, [dragUrl]));
                verify(!places.treeInAutoScrollZone);
                tryVerify(() => {
                    const delegate = treeRowDelegate(tree.dragTargetRow);
                    const bg = delegate ? findType(delegate, "RowBackground") : null;
                    return bg !== null && bg.hovered;
                }, createTimeout, "target row was not highlighted outside the edge zone");

                // Move near the top edge (still inside TreeView) to auto-scroll back up.
                const topHoldPt = Qt.point(treeOriginInRoot.x + tree.width * 0.5,
                                           treeOriginInRoot.y + 6);
                const midContentY = tree.contentY;
                verify(Fixture.dragMoveExternalUrls(root.Window.window, topHoldPt, [dragUrl]));
                const midTargetRow = tree.dragTargetRow;
                verify(midTargetRow >= 0);
                tryVerify(() => tree.contentY < midContentY - places.rowHeight
                                && tree.dragTargetRow < midTargetRow,
                          createTimeout, "tree did not auto-scroll up or update target row");

                // Reaching the top boundary stops auto-scroll and restores hover on dragTargetRow.
                // Start a couple of rows below the top so the test completes quickly even when
                // the system temp directory has hundreds of sibling rows.
                tree.contentY = places.treeAutoScrollMinY + 2 * places.rowHeight;
                waitForRendering(view);
                verify(Fixture.dragMoveExternalUrls(root.Window.window, topHoldPt, [dragUrl]));
                tryVerify(() => tree.contentY <= places.treeAutoScrollMinY,
                          createTimeout,
                          "tree did not reach top auto-scroll boundary: contentY=" + tree.contentY
                          + ", minY=" + places.treeAutoScrollMinY
                          + ", originY=" + tree.originY
                          + ", dragY=" + places.treeDragY
                          + ", active=" + places.treeUrlDragActive
                          + ", inZone=" + places.treeInAutoScrollZone
                          + ", midContentY=" + midContentY
                          + ", rows=" + tree.rows
                          + ", targetRow=" + tree.dragTargetRow);
                verify(!places.treeInAutoScrollZone);
                tryVerify(() => {
                    const delegate = treeRowDelegate(tree.dragTargetRow);
                    const bg = delegate ? findType(delegate, "RowBackground") : null;
                    return bg !== null && bg.hovered;
                }, createTimeout, "target row was not highlighted after reaching top boundary");

                // Drop hits the exact row currently under the stationary pointer after scrolling.
                // BridgeTestFixture.dropExternalUrls sends DragEnter before Drop, so close
                // the active hover drag first to avoid two consecutive DragEnter events.
                const dropRow = tree.dragTargetRow;
                const dropIndex = tree.index(dropRow, 0);
                placesNewTabSpy.clear();
                Fixture.folderView.openFolderInNewTab(dropIndex);
                compare(placesNewTabSpy.count, 1);
                const expectedDestination = placesNewTabSpy.signalArguments[0][0];
                verify(expectedDestination.length > 0);
                Fixture.dragLeaveExternal(root.Window.window);
                verify(!places.treeUrlDragActive);
                compare(tree.dragTargetRow, -1);
                placesDropMenuSpy.clear();
                placesCopySpy.clear();
                verify(Fixture.dropExternalUrls(root.Window.window, topHoldPt, [dragUrl]));
                verify(!places.treeUrlDragActive);
                compare(tree.dragTargetRow, -1);
                if (placesDropMenuSpy.count > 0)
                    Fixture.folderView.completePendingDrop(copyAction);
                tryVerify(() => placesCopySpy.count === 1, createTimeout);
                compare(placesCopySpy.signalArguments[0][1].replace(/\\/g, "/").toLowerCase(),
                        expectedDestination.replace(/\\/g, "/").toLowerCase());

                // Dragging over Bookmarks above the tree must not activate tree auto-scroll.
                const bookmarkList = findType(places, "QQuickListView");
                verify(bookmarkList !== null);
                tryVerify(() => bookmarkList.count > 0 && bookmarkList.itemAtIndex(0) !== null);
                const lastBookmark = bookmarkList.itemAtIndex(bookmarkList.count - 1);
                verify(lastBookmark !== null);
                const bookmarkPt = lastBookmark.mapToItem(root, lastBookmark.width * 0.5,
                                                          lastBookmark.height * 0.5);
                const contentYBeforeBookmarkDrag = tree.contentY;
                verify(Fixture.dragEnterExternalUrls(root.Window.window, bookmarkPt, [dragUrl]));
                verify(!places.treeUrlDragActive);
                compare(tree.dragTargetRow, -1);
                wait(places.treeAutoScrollIntervalMs * 4);
                compare(tree.contentY, contentYBeforeBookmarkDrag);
                Fixture.dragLeaveExternal(root.Window.window);

                // Collapsing the tree while dragging clears drag state and stops scrolling.
                verify(Fixture.dragEnterExternalUrls(root.Window.window, bottomHoldPt, [dragUrl]));
                verify(places.treeUrlDragActive);
                Fixture.folderView.toggleTree();
                tryVerify(() => !tree.visible);
                verify(!places.treeUrlDragActive);
                compare(tree.dragTargetRow, -1);
                Fixture.dragLeaveExternal(root.Window.window);
            } finally {
                Fixture.dragLeaveExternal(root.Window.window);
                Fixture.folderView.cancelPendingDrop();
                root.height = previousHeight;
                if (Fixture.folderView.treeExpanded !== wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                if (Fixture.folderView.bookmarksExpanded !== wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_placesPanelTreeDragAutoExpandsCollapsedFolders() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            const wasBookmarksExpanded = Fixture.folderView.bookmarksExpanded;
            const wasTreeExpanded = Fixture.folderView.treeExpanded;
            const previousHeight = root.height;
            const rootFolder = Fixture.createTempFolder("TreeAutoExpand");
            const childAPath = Fixture.createTempFolder("TreeAutoExpand/a_parent/child_a");
            Fixture.createTempFolder("TreeAutoExpand/b_parent/child_b");
            for (let i = 0; i < 16; ++i)
                Fixture.createTempFolder("TreeAutoExpand/pad_" + i);
            const tempFile = Fixture.createTempFile("TreeAutoExpandSrc/dragged.png");
            const dragUrl = Qt.resolvedUrl("file:///" + tempFile);
            try {
                root.height = 360;
                Fixture.folderView.setPlacesPanelEnabled(true);
                if (!wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                if (!wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                tryVerify(() => places.visible && places.width > 0 && places.height > 0);
                const tree = findType(places, "QQuickTreeView");
                verify(tree !== null);
                const model = Fixture.folderView.folderTree;
                tryVerify(() => model && model.rowCount() > 0);

                Fixture.populateFolder(40, dirCount, rootFolder);
                tryVerify(() => Fixture.folderView.hasCurrentFolder);
                tree.expandToIndex(Fixture.folderView.currentFolder);
                tryVerify(() => tree.contentHeight > tree.height + 2 * places.rowHeight,
                          createTimeout, "tree did not overflow for auto-expand test");

                function treeRowByName(name) {
                    const children = tree.contentItem.children;
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i];
                        if (child.toString().startsWith("TreeRow") && child.visible
                                && child.display === name) {
                            return child;
                        }
                    }
                    return null;
                }

                // Bring TreeAutoExpand children into view with a_parent/b_parent near the middle
                // (outside the top/bottom auto-scroll edge zones). Re-resolve the row after
                // QFileSystemModel finishes fetching so async insertions above cannot shift it.
                const rootIndex = Fixture.folderView.currentFolder;
                const initialRootRow = tree.rowAtIndex(rootIndex);
                verify(initialRootRow >= 0);
                if (!tree.isExpanded(initialRootRow))
                    tree.expand(initialRootRow);
                Fixture.folderView.listFolder(rootIndex);
                tryVerify(() => {
                    const row = tree.rowAtIndex(rootIndex);
                    if (row < 0)
                        return false;
                    if (!tree.isExpanded(row))
                        tree.expand(row);
                    return model.rowCount(rootIndex) >= 18
                           && tree.rowAtIndex(model.index(0, 0, rootIndex)) >= 0;
                }, createTimeout, "TreeAutoExpand children were not fetched: count="
                   + model.rowCount(rootIndex));
                waitForTreeToSettle(tree, model, rootIndex);
                let parentADelegate = null;
                let parentBDelegate = null;
                tryVerify(() => {
                    const currentRootRow = tree.rowAtIndex(rootIndex);
                    if (currentRootRow < 0)
                        return false;
                    tree.positionViewAtRow(currentRootRow + 1, TableView.AlignVCenter);
                    tree.forceLayout();
                    parentADelegate = treeRowByName("a_parent");
                    parentBDelegate = treeRowByName("b_parent");
                    return parentADelegate !== null && parentBDelegate !== null;
                }, createTimeout, "a_parent/b_parent rows were not populated");

                function centreOfRow(rowItem) {
                    return rowItem.mapToItem(root, rowItem.width * 0.5, rowItem.height * 0.5);
                }

                const parentAIndex = model.index(0, 0, rootIndex);
                const parentBIndex = model.index(1, 0, rootIndex);
                const parentARow = parentADelegate.row;
                const parentBRow = parentBDelegate.row;
                compare(tree.rowAtIndex(parentAIndex), parentARow);
                compare(tree.rowAtIndex(parentBIndex), parentBRow);
                verify(!tree.isExpanded(parentARow));
                verify(!tree.isExpanded(parentBRow));

                // 1. Moving to another row before the delay cancels expansion of the first row.
                verify(Fixture.dragEnterExternalUrls(root.Window.window,
                                                     centreOfRow(parentADelegate), [dragUrl]));
                verify(!places.treeInAutoScrollZone);
                wait(Math.floor(places.treeAutoExpandDelayMs / 2));
                verify(!tree.isExpanded(tree.rowAtIndex(parentAIndex)));
                verify(Fixture.dragMoveExternalUrls(root.Window.window,
                                                    centreOfRow(parentBDelegate), [dragUrl]));
                wait(places.treeAutoExpandDelayMs / 2);
                verify(!tree.isExpanded(tree.rowAtIndex(parentAIndex)));

                // 2. Leaving drag before the delay cancels expansion of parent_b.
                verify(!tree.isExpanded(tree.rowAtIndex(parentBIndex)));
                Fixture.dragLeaveExternal(root.Window.window);
                compare(places.treeAutoExpandPendingRow, -1);
                wait(places.treeAutoExpandDelayMs + 100);
                verify(!tree.isExpanded(tree.rowAtIndex(parentAIndex)));
                verify(!tree.isExpanded(tree.rowAtIndex(parentBIndex)));

                // 3. During active auto-scroll, collapsed rows passing under the cursor do not expand.
                tree.contentY = tree.originY;
                waitForRendering(view);
                const treeOriginInRoot = tree.mapToItem(root, 0, 0);
                const bottomHoldPt = Qt.point(treeOriginInRoot.x + tree.width * 0.5,
                                              treeOriginInRoot.y + tree.height - 6);
                const rowsBeforeScroll = tree.rows;
                const initialContentY = tree.contentY;
                verify(Fixture.dragEnterExternalUrls(root.Window.window, bottomHoldPt, [dragUrl]));
                verify(places.treeInAutoScrollZone);
                tryVerify(() => tree.contentY > initialContentY + 2 * places.rowHeight,
                          createTimeout, "tree did not auto-scroll");
                compare(places.treeAutoExpandPendingRow, -1);
                compare(tree.rows, rowsBeforeScroll);
                Fixture.dragLeaveExternal(root.Window.window);

                // 4. Holding on collapsed a_parent expands it after the delay (not immediately)
                //    and reveals child_a so a file can be dropped into it.
                let parentAForExpand = null;
                tryVerify(() => {
                    const currentParentARow = tree.rowAtIndex(parentAIndex);
                    if (currentParentARow < 0)
                        return false;
                    tree.positionViewAtRow(currentParentARow, TableView.AlignVCenter);
                    tree.forceLayout();
                    parentAForExpand = treeRowByName("a_parent");
                    return parentAForExpand !== null;
                }, createTimeout, "a_parent row was not visible for auto-expand");
                const parentARowForExpand = tree.rowAtIndex(parentAIndex);
                verify(parentARowForExpand >= 0);
                compare(parentAForExpand.row, parentARowForExpand);
                verify(!tree.isExpanded(parentARowForExpand));
                const rowsBeforeExpand = tree.rows;
                verify(Fixture.dragEnterExternalUrls(root.Window.window,
                                                     centreOfRow(parentAForExpand), [dragUrl]));
                verify(!places.treeInAutoScrollZone);
                wait(Math.floor(places.treeAutoExpandDelayMs / 2));
                verify(!tree.isExpanded(tree.rowAtIndex(parentAIndex)));
                tryVerify(() => tree.isExpanded(tree.rowAtIndex(parentAIndex))
                                && tree.rows > rowsBeforeExpand
                                && treeRowByName("child_a") !== null,
                          createTimeout, "parent_a did not auto-expand after delay");
                Fixture.dragLeaveExternal(root.Window.window);
                // Expanded branch stays expanded after drag cancellation.
                verify(tree.isExpanded(tree.rowAtIndex(parentAIndex)));

                // Drop onto the newly visible child_a folder.
                const childADelegate = treeRowByName("child_a");
                verify(childADelegate !== null);
                placesDropMenuSpy.clear();
                placesCopySpy.clear();
                verify(Fixture.dropExternalUrls(root.Window.window,
                                                centreOfRow(childADelegate), [dragUrl]));
                if (placesDropMenuSpy.count > 0)
                    Fixture.folderView.completePendingDrop(copyAction);
                tryVerify(() => placesCopySpy.count === 1, createTimeout);
                compare(placesCopySpy.signalArguments[0][1].replace(/\\/g, "/").toLowerCase(),
                        childAPath.replace(/\\/g, "/").toLowerCase());
                verify(tree.isExpanded(tree.rowAtIndex(parentAIndex)));
            } finally {
                Fixture.dragLeaveExternal(root.Window.window);
                Fixture.folderView.cancelPendingDrop();
                root.height = previousHeight;
                if (Fixture.folderView.treeExpanded !== wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                if (Fixture.folderView.bookmarksExpanded !== wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_placesPanelTreeDragResyncsWhenRowsShift() {
            const places = findType(view, "PlacesPanel");
            verify(places !== null);
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            const wasBookmarksExpanded = Fixture.folderView.bookmarksExpanded;
            const wasTreeExpanded = Fixture.folderView.treeExpanded;
            const previousHeight = root.height;
            const rootFolder = Fixture.createTempFolder("TreeDragShift");
            Fixture.createTempFolder("TreeDragShift/b_neighbor/child_b");
            Fixture.createTempFolder("TreeDragShift/m_target/child_m");
            for (let i = 0; i < 16; ++i)
                Fixture.createTempFolder("TreeDragShift/pad_" + i);
            const tempFile = Fixture.createTempFile("TreeDragShiftSrc/dragged.png");
            const dragUrl = Qt.resolvedUrl("file:///" + tempFile);
            try {
                root.height = 360;
                Fixture.folderView.setPlacesPanelEnabled(true);
                if (!wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                if (!wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                tryVerify(() => places.visible && places.width > 0 && places.height > 0);
                const tree = findType(places, "QQuickTreeView");
                verify(tree !== null);
                const model = Fixture.folderView.folderTree;
                tryVerify(() => model && model.rowCount() > 0);

                Fixture.populateFolder(40, dirCount, rootFolder);
                tryVerify(() => Fixture.folderView.hasCurrentFolder);
                const rootIndex = Fixture.folderView.currentFolder;
                const initialRootRow = tree.rowAtIndex(rootIndex);
                verify(initialRootRow >= 0);
                if (!tree.isExpanded(initialRootRow))
                    tree.expand(initialRootRow);
                Fixture.folderView.listFolder(rootIndex);
                tryVerify(() => {
                    const row = tree.rowAtIndex(rootIndex);
                    if (row < 0)
                        return false;
                    if (!tree.isExpanded(row))
                        tree.expand(row);
                    return model.rowCount(rootIndex) >= 18;
                }, createTimeout, "TreeDragShift children were not fetched");
                waitForTreeToSettle(tree, model, rootIndex);

                function findChildIndexByName(name) {
                    const count = model.rowCount(rootIndex);
                    for (let i = 0; i < count; ++i) {
                        const idx = model.index(i, 0, rootIndex);
                        if (model.data(idx) === name)
                            return idx;
                    }
                    return null;
                }

                function treeRowByName(name) {
                    const children = tree.contentItem.children;
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i];
                        if (child.toString().startsWith("TreeRow") && child.visible
                                && child.display === name) {
                            return child;
                        }
                    }
                    return null;
                }

                const neighborIndex = findChildIndexByName("b_neighbor");
                const targetIndex = findChildIndexByName("m_target");
                verify(neighborIndex !== null);
                verify(targetIndex !== null);
                let targetDelegate = null;
                tryVerify(() => {
                    const row = tree.rowAtIndex(targetIndex);
                    if (row < 0)
                        return false;
                    tree.positionViewAtRow(row, TableView.AlignVCenter);
                    tree.forceLayout();
                    targetDelegate = treeRowByName("m_target");
                    return targetDelegate !== null;
                }, createTimeout, "m_target row was not visible");

                const targetRowBefore = tree.rowAtIndex(targetIndex);
                verify(targetRowBefore >= 0);
                compare(targetDelegate.row, targetRowBefore);
                verify(!tree.isExpanded(targetRowBefore));
                verify(!tree.isExpanded(tree.rowAtIndex(neighborIndex)));

                // 1. Hold a dragged URL over m_target so its auto-expand timer is ticking.
                const holdPt = targetDelegate.mapToItem(root, targetDelegate.width * 0.5,
                                                        targetDelegate.height * 0.5);
                verify(Fixture.dragEnterExternalUrls(root.Window.window, holdPt, [dragUrl]));
                verify(places.treeUrlDragActive);
                verify(!places.treeInAutoScrollZone);
                compare(tree.dragTargetRow, targetRowBefore);
                compare(places.treeAutoExpandPendingRow, targetRowBefore);

                // Observe rowsInserted after PlacesPanel's Connections handler (connected earlier)
                // so pending/handled must already be cleared synchronously even if the numeric row
                // index under the cursor stays unchanged or QFileSystemWatcher delivers late.
                let sawRowsInserted = false;
                let pendingAtRowsInserted = -999;
                let handledAtRowsInserted = -999;
                let shiftedTargetExpandedAtInsert = false;
                const onRowsInserted = function() {
                    if (sawRowsInserted)
                        return;
                    sawRowsInserted = true;
                    pendingAtRowsInserted = places.treeAutoExpandPendingRow;
                    handledAtRowsInserted = places.treeAutoExpandHandledRow;
                    const idx = findChildIndexByName("m_target");
                    if (idx !== null)
                        shiftedTargetExpandedAtInsert = tree.isExpanded(tree.rowAtIndex(idx));
                };
                const rowsBeforeInsert = tree.rows;
                model.rowsInserted.connect(onRowsInserted);
                try {
                    Fixture.createTempFolder("TreeDragShift/000_inserted");
                    tryVerify(() => {
                        const currentTargetIndex = findChildIndexByName("m_target");
                        return sawRowsInserted
                               && tree.rows > rowsBeforeInsert
                               && currentTargetIndex !== null
                               && tree.rowAtIndex(currentTargetIndex) > targetRowBefore;
                    }, createTimeout, "inserting folder above m_target did not shift rows");
                } finally {
                    model.rowsInserted.disconnect(onRowsInserted);
                }

                // Without Connections.onRowsInserted, pending (before timeout) or handled (if a
                // loaded disk delayed the watcher past treeAutoExpandDelayMs) stays non-negative.
                compare(pendingAtRowsInserted, -1);
                compare(handledAtRowsInserted, -1);

                tryVerify(() => tree.dragTargetRow === places.treeRowAt(places.treeDragY),
                          createTimeout, "dragTargetRow did not resync after rowsInserted");
                const shiftedTargetIndex = findChildIndexByName("m_target");
                verify(shiftedTargetIndex !== null);
                const shiftedTargetRow = tree.rowAtIndex(shiftedTargetIndex);
                const rowUnderCursor = places.treeRowAt(places.treeDragY);
                compare(tree.dragTargetRow, rowUnderCursor);
                verify(rowUnderCursor >= 0);

                // If another folder moved under the cursor before the old timer fired, m_target
                // must stay collapsed while the row under the cursor auto-expands on a fresh cycle.
                if (rowUnderCursor !== shiftedTargetRow && !shiftedTargetExpandedAtInsert)
                    verify(!tree.isExpanded(shiftedTargetRow));
                tryVerify(() => tree.isExpanded(rowUnderCursor),
                          createTimeout, "row under cursor did not auto-expand after resync");
                if (rowUnderCursor !== shiftedTargetRow && !shiftedTargetExpandedAtInsert)
                    verify(!tree.isExpanded(shiftedTargetRow));

                // 2. model.layoutChanged during an active drag clears pending/handled auto-expand
                //    state synchronously and resyncs a guaranteed-stale dragTargetRow.
                const staleTargetRow = rowUnderCursor > 0 ? rowUnderCursor - 1 : rowUnderCursor + 1;
                verify(staleTargetRow !== rowUnderCursor);
                verify(staleTargetRow >= 0 && staleTargetRow < tree.rows);
                tree.dragTargetRow = staleTargetRow;
                places.treeAutoExpandHandledRow = staleTargetRow;
                places.treeAutoExpandPendingRow = staleTargetRow;
                model.layoutChanged();
                compare(places.treeAutoExpandPendingRow, -1);
                compare(places.treeAutoExpandHandledRow, -1);
                verify(places.treeUrlDragActive);
                tryVerify(() => tree.dragTargetRow === rowUnderCursor,
                          createTimeout, "dragTargetRow did not resync after layoutChanged");

                // 3. When resync lands outside valid rows (row < 0) while the drag stays inside
                //    treeDropArea, dragTargetRow and auto-expand clear without killing the session.
                const savedDragY = places.treeDragY;
                places.treeDragY = tree.height + places.rowHeight * 2;
                places.treeAutoExpandHandledRow = rowUnderCursor;
                places.treeAutoExpandPendingRow = rowUnderCursor;
                model.layoutChanged();
                tryVerify(() => tree.dragTargetRow === -1,
                          createTimeout, "dragTargetRow did not clear when row < 0");
                verify(places.treeUrlDragActive);
                compare(places.treeAutoExpandPendingRow, -1);
                compare(places.treeAutoExpandHandledRow, -1);
                places.treeDragY = savedDragY;
                model.layoutChanged();
                tryVerify(() => tree.dragTargetRow === rowUnderCursor,
                          createTimeout, "drag did not recover after rows returned under cursor");

                // 4. modelReset clears target/auto-expand while keeping the active drag session
                //    alive so subsequent moves continue targeting rows cleanly. Emit the matching
                //    modelAboutToBeReset/modelReset pair expected by QTreeModelToTableModelAdaptor.
                places.treeAutoExpandHandledRow = tree.dragTargetRow;
                places.treeAutoExpandPendingRow = tree.dragTargetRow;
                model.modelAboutToBeReset();
                model.modelReset();
                verify(places.treeUrlDragActive);
                compare(tree.dragTargetRow, -1);
                compare(places.treeAutoExpandPendingRow, -1);
                compare(places.treeAutoExpandHandledRow, -1);
                // TreeView collapses expanded branches on reset, leaving only drive roots;
                // aim at the first visible root row (row === 0) so this works with a single drive.
                let firstRootDelegate = null;
                tryVerify(() => {
                    tree.forceLayout();
                    const children = tree.contentItem.children;
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i];
                        if (child.toString().startsWith("TreeRow") && child.visible
                                && child.row === 0) {
                            firstRootDelegate = child;
                            return true;
                        }
                    }
                    return false;
                }, createTimeout, "first root TreeRow not visible after modelReset");
                const recoveryPt = firstRootDelegate.mapToItem(root,
                                                               firstRootDelegate.width * 0.5,
                                                               firstRootDelegate.height * 0.5);
                verify(Fixture.dragMoveExternalUrls(root.Window.window, recoveryPt, [dragUrl]));
                verify(places.treeUrlDragActive);
                compare(tree.dragTargetRow, places.treeRowAt(places.treeDragY));
                compare(tree.dragTargetRow, 0);
            } finally {
                Fixture.dragLeaveExternal(root.Window.window);
                Fixture.folderView.cancelPendingDrop();
                root.height = previousHeight;
                if (Fixture.folderView.treeExpanded !== wasTreeExpanded)
                    Fixture.folderView.toggleTree();
                if (Fixture.folderView.bookmarksExpanded !== wasBookmarksExpanded)
                    Fixture.folderView.toggleBookmarks();
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
            }
        }

        function test_rightClickAsksForTheMenu() {
            const point = centreOf(6);
            mouseClick(root, point.x, point.y, Qt.RightButton);
            compare(Fixture.lastFolderRequest, "contextMenu");
            compare(Fixture.folderView.grid.model.currentIndex, 6);
            const gridView = findType(view, "FolderGridView");
            verify(gridView !== null);
            tryVerify(() => gridView.contextMenuCreated);
        }

        function test_rubberBandSelectsTheTouchedCells() {
            const first = cellOf(0);
            const topLeft = first.mapToItem(root, 0, 0);
            const second = centreOf(1);
            // From the left margin, beside the first cell, into the second one.
            mousePress(root, topLeft.x - 4, topLeft.y + 4);
            mouseMove(root, second.x, second.y, -1, Qt.LeftButton);
            const band = Fixture.folderView.grid.rubberBand;
            verify(band.width > 0 && band.height > 0);
            mouseRelease(root, second.x, second.y);
            compare(Fixture.folderView.grid.model.currentIndex, 1);
            verify(Fixture.folderView.grid.rubberBand.width === 0);
        }

        // Top and bottom paddings (and the top window corners for the edge
        // buttons) are part of the top bar controls' hit areas.
        function test_topBarCornersAndInsetsActivateControls() {
            const combo = findType(view, "PanelComboBox");
            const formatFilter = findType(view, "FormatFilterComboBox");
            const field = findType(view, "SearchField");
            const folderGrid = findType(view, "FolderGridView");
            const slider = findType(view, "Slider");
            const pathText = findText(view, Fixture.folderView.directoryPath);
            const upButton = pathText ? findType(pathText.parent, "QQuickAbstractButton") : null;
            verify(combo !== null);
            verify(formatFilter !== null);
            verify(field !== null);
            verify(folderGrid !== null);
            verify(slider !== null);
            verify(upButton !== null);

            const initialWidth = root.width;
            const wasPlacesEnabled = Fixture.folderView.placesPanelEnabled;
            try {
                // Top-right corner closes the fullscreen folder view without aiming inside the glyph.
                for (const barWidth of [1200, 1201]) {
                    root.width = barWidth;
                    Fixture.setFullscreen(true);
                    waitForRendering(view);
                    closeWindowSpy.clear();
                    mouseMove(root, root.width - 1, 0);
                    mouseClick(root, root.width - 1, 0);
                    compare(closeWindowSpy.count, 1);

                    // In non-fullscreen mode, the top-right corner switches from Settings to Quit
                    // when exitButtonVisible is enabled. Settings fires on release so down clears
                    // before opening the settings window.
                    Fixture.setFullscreen(false);
                    Fixture.setFolderExitButtonVisible(false);
                    waitForRendering(view);
                    Fixture.clearInputLog();
                    mouseMove(root, root.width - 1, 0);
                    mousePress(root, root.width - 1, 0);
                    compare(Fixture.lastInvoked, "");
                    mouseRelease(root, root.width - 1, 0);
                    compare(Fixture.lastInvoked, "openSettings");

                    Fixture.setFolderExitButtonVisible(true);
                    waitForRendering(view);
                    Fixture.clearInputLog();
                    mouseMove(root, root.width - 1, 0);
                    mouseClick(root, root.width - 1, 0);
                    compare(Fixture.lastInvoked, "exit");
                    Fixture.setFolderExitButtonVisible(false);
                    waitForRendering(view);
                }
                root.width = 1200;
                waitForRendering(view);

                // Top-left corner activates the side panel button.
                Fixture.clearInputLog();
                mouseMove(root, 0, 0);
                mouseClick(root, 0, 0);
                compare(Fixture.lastInvoked, "togglePlacesPanel");

                // Viewer button fires on release so down clears before switching to the viewer.
                const viewerButton = findButtonByGlyph(view, FluentIcons.DocumentView20);
                verify(viewerButton !== null && viewerButton.enabled);
                Fixture.clearInputLog();
                mousePress(viewerButton);
                verify(viewerButton.down, "press did not reach documentView button");
                compare(Fixture.lastInvoked, "");
                mouseRelease(viewerButton);
                compare(Fixture.lastInvoked, "documentView");
                verify(!viewerButton.down, "documentView button stayed pressed after release");

                // Up button top and bottom insets hover and trigger goUp.
                const upTop = upButton.mapToItem(root, upButton.width / 2, 1);
                const upBottom = upButton.mapToItem(root, upButton.width / 2, upButton.height - 2);
                Fixture.clearInputLog();
                mouseMove(root, upTop.x, upTop.y);
                verify(upButton.hovered);
                mouseMove(root, upBottom.x, upBottom.y);
                verify(upButton.hovered);
                mouseClick(root, upTop.x, upTop.y);
                compare(Fixture.lastInvoked, "goUp");

                // Zoom slider fills top bar height for hit testing while keeping its groove thin and centered.
                compare(slider.background.height, StyleConstants.sliderGrooveThickness);
                compare(slider.background.y, (slider.height - slider.background.height) / 2);

                // ComboBox top and bottom insets hover and open the popup.
                const comboTop = combo.mapToItem(root, combo.width / 2, 1);
                const comboBottom = combo.mapToItem(root, combo.width / 2, combo.height - 2);
                mouseMove(root, comboTop.x, comboTop.y);
                verify(combo.hovered);
                mouseMove(root, comboBottom.x, comboBottom.y);
                verify(combo.hovered);
                mouseClick(root, comboTop.x, comboTop.y);
                tryCompare(combo.popup, "opened", true);
                combo.popup.close();
                tryCompare(combo.popup, "opened", false);

                // FormatFilterComboBox top and bottom insets hover and open its popup.
                const filterTop = formatFilter.mapToItem(root, formatFilter.width / 2, 1);
                const filterBottom = formatFilter.mapToItem(root, formatFilter.width / 2, formatFilter.height - 2);
                mouseMove(root, filterTop.x, filterTop.y);
                verify(formatFilter.hovered);
                mouseMove(root, filterBottom.x, filterBottom.y);
                verify(formatFilter.hovered);
                mouseClick(root, filterTop.x, filterTop.y);
                tryCompare(formatFilter, "popupOpen", true);
                keyClick(Qt.Key_Escape);
                tryCompare(formatFilter, "popupOpen", false);
                verify(folderGrid.activeFocus);
                Fixture.clearInputLog();
                keyClick(Qt.Key_Right);
                compare(Fixture.lastKey, Qt.Key_Right);

                mouseClick(root, filterTop.x, filterTop.y);
                tryCompare(formatFilter, "popupOpen", true);
                mouseClick(root, slider.mapToItem(root, -4, 1).x, 1);
                tryCompare(formatFilter, "popupOpen", false);
                verify(folderGrid.activeFocus);

                // SearchField top and bottom insets hover and focus the text input.
                const gridPoint = centreOf(0);
                mouseClick(root, gridPoint.x, gridPoint.y);
                verify(!field.contentItem.activeFocus);
                const fieldTop = field.mapToItem(root, field.width / 2, 1);
                const fieldBottom = field.mapToItem(root, field.width / 2, field.height - 2);
                mouseMove(root, fieldTop.x, fieldTop.y);
                verify(field.hovered);
                mouseMove(root, fieldBottom.x, fieldBottom.y);
                verify(field.hovered);
                mouseClick(root, fieldTop.x, fieldTop.y);
                verify(field.contentItem.activeFocus);
            } finally {
                if (combo.popup.opened)
                    combo.popup.close();
                if (formatFilter.popupOpen) {
                    keyClick(Qt.Key_Escape);
                    tryCompare(formatFilter, "popupOpen", false);
                }
                Fixture.setFolderExitButtonVisible(false);
                Fixture.folderView.setPlacesPanelEnabled(wasPlacesEnabled);
                Fixture.setFullscreen(false);
                root.width = initialWidth;
            }
        }

        function test_fullscreenWindowControlsStayTopRightAcrossTabBarToggle() {
            const lightSchemeId = 0;
            const darkSchemeId = 1;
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
            const findAccessible = (item, nameValue) => {
                if (!item)
                    return null;
                if (item.Accessible && item.Accessible.name === nameValue)
                    return item;
                for (let i = 0; i < item.children.length; ++i) {
                    const found = findAccessible(item.children[i], nameValue);
                    if (found)
                        return found;
                }
                return null;
            };

            const tabBar = findType(view, "FolderTabBar");
            const topBar = findObject(view, "topBar");
            const windowControls = findObject(view, "windowControls");
            verify(tabBar !== null);
            verify(topBar !== null);
            verify(windowControls !== null);
            const minimizeBtn = findAccessible(windowControls, qsTr("Minimize"));
            const restoreBtn = findAccessible(windowControls, qsTr("Restore"));
            const closeBtn = findAccessible(windowControls, qsTr("Close"));
            const settingsBtn = findAccessible(topBar, qsTr("Settings"));
            verify(minimizeBtn !== null && restoreBtn !== null && closeBtn !== null);
            verify(settingsBtn !== null);

            const manager = Fixture.resetFolderTabManager(true);
            try {
                // Windowed: custom fullscreen controls are hidden and neither bar reserves width.
                Fixture.setFullscreen(false);
                waitForRendering(view);
                verify(!tabBar.visible);
                verify(!windowControls.visible);
                compare(tabBar.trailingReservedWidth, 0);
                compare(view.topBarTrailingReservedWidth, 0);

                // Fullscreen with 1 tab (tab bar hidden): controls sit on topBar at (right, top = 0)
                // with the compactButtonSize separator gap before Minimize.
                Fixture.setFullscreen(true);
                waitForRendering(view);
                verify(!tabBar.visible);
                verify(windowControls.visible);
                const singleTabX = windowControls.x;
                const singleTabY = windowControls.y;
                compare(singleTabY, 0);
                compare(singleTabX + windowControls.width, view.width);
                compare(windowControls.height, Theme.metrics.topPanelHeight);
                compare(tabBar.trailingReservedWidth, 0);
                compare(view.topBarTrailingReservedWidth,
                        windowControls.width + view.windowControlsTopBarGap);
                compare(topBar.y, 0);
                const settingsRightSingle = settingsBtn.mapToItem(view, settingsBtn.width, 0).x;
                verify(settingsRightSingle <= windowControls.x - view.windowControlsTopBarGap + 0.5);
                compare(settingsBtn.rightInset, 0);

                // Close button keeps the rounded 30x30 hover square matching neighboring buttons
                // and ControlsOverlay, while its hitbox still covers (view.width - 1, 0).
                const closeFill = closeBtn.background.children[0];
                verify(closeFill !== null);
                compare(closeFill.radius, StyleConstants.controlRadius);
                compare(closeFill.width, view.compactButtonSize);
                compare(closeFill.height, view.compactButtonSize);
                const closeFillOrigin = closeFill.mapToItem(view, 0, 0);
                compare(closeFillOrigin.y, StyleConstants.toolButtonVerticalInset);
                compare(closeFillOrigin.x + closeFill.width, view.width - StyleConstants.topBarRightMargin);
                compare(closeBtn.rightInset, StyleConstants.topBarRightMargin);
                compare(closeBtn.topInset, StyleConstants.toolButtonVerticalInset);
                compare(closeBtn.bottomInset, StyleConstants.toolButtonVerticalInset);
                for (const schemeId of [lightSchemeId, darkSchemeId]) {
                    Fixture.applyThemeVariant(schemeId);
                    waitForRendering(view);
                    mouseMove(root, root.width / 2, root.height / 2);
                    tryVerify(() => !closeBtn.hovered);
                    compare(closeFill.color.a, 0);
                    mouseMove(root, root.width - 1, 0);
                    tryVerify(() => closeBtn.hovered);
                    verify(closeFill.color.a > 0);
                }
                closeWindowSpy.clear();
                mouseClick(root, root.width - 1, 0);
                compare(closeWindowSpy.count, 1);

                // Open 2nd tab: tab bar appears at y = 0, controls stay pinned without jumping,
                // tab bar takes the reserve and topBar releases it so Settings shifts right.
                const secondFolder = Fixture.createTempFolder("FullscreenSecondTab");
                manager.openPathInNewTab(secondFolder);
                waitForRendering(view);
                verify(tabBar.visible);
                compare(topBar.y, tabBar.height);
                verify(windowControls.visible);
                compare(windowControls.x, singleTabX);
                compare(windowControls.y, singleTabY);
                compare(windowControls.x + windowControls.width, view.width);
                compare(windowControls.height, tabBar.height);
                compare(closeBtn.bottomInset, StyleConstants.toolButtonVerticalInset);
                compare(tabBar.trailingReservedWidth, windowControls.width);
                compare(view.topBarTrailingReservedWidth, 0);
                compare(settingsBtn.rightInset, StyleConstants.topBarRightMargin);
                const settingsRightTwoTabs = settingsBtn.mapToItem(view, settingsBtn.width, 0).x;
                verify(settingsRightTwoTabs > settingsRightSingle);
                verify(Math.abs(settingsRightTwoTabs - view.width) <= 0.5);

                // Top-right pixel still hits Close above the visible tab strip.
                mouseMove(root, root.width / 2, root.height / 2);
                closeWindowSpy.clear();
                mouseMove(root, root.width - 1, 0);
                tryVerify(() => closeBtn.hovered);
                mouseClick(root, root.width - 1, 0);
                compare(closeWindowSpy.count, 1);

                // Closing back to 1 tab returns the reserve to topBar without moving controls.
                manager.closeActiveTab();
                waitForRendering(view);
                verify(!tabBar.visible);
                compare(windowControls.x, singleTabX);
                compare(windowControls.y, singleTabY);
                compare(tabBar.trailingReservedWidth, 0);
                compare(view.topBarTrailingReservedWidth,
                        windowControls.width + view.windowControlsTopBarGap);

                // Exiting fullscreen hides controls and clears both reserves.
                Fixture.setFullscreen(false);
                waitForRendering(view);
                verify(!windowControls.visible);
                compare(tabBar.trailingReservedWidth, 0);
                compare(view.topBarTrailingReservedWidth, 0);
            } finally {
                Fixture.applyThemeVariant(darkSchemeId);
                Fixture.setFullscreen(false);
                Fixture.clearFolderTabManager();
                mouseMove(root, root.width / 2, root.height / 2);
            }
        }

        function test_topBarSpacerDragsWindowWithoutOverlappingControls() {
            const topBarSpacer = findChild(view, "topBarSpacer");
            const topBarDragArea = findChild(view, "topBarDragArea");
            const tabBar = findType(view, "FolderTabBar");
            const windowControls = findChild(view, "windowControls");
            verify(topBarSpacer !== null);
            verify(topBarDragArea !== null);
            verify(tabBar !== null);
            verify(windowControls !== null);
            compare(topBarDragArea.parent, topBarSpacer);

            const initialWidth = root.width;
            const dragOffset = Qt.styleHints.startDragDistance + 4;
            const dragSpacer = () => {
                const start = topBarSpacer.mapToItem(root, 4, topBarSpacer.height * 0.5);
                const endX = start.x + dragOffset;
                windowDragMoveSpy.clear();
                mousePress(root, start.x, start.y, Qt.LeftButton);
                try {
                    mouseMove(root, endX, start.y, 0, Qt.LeftButton);
                    tryVerify(() => windowDragMoveSpy.count === 1);
                } finally {
                    mouseRelease(root, endX, start.y, Qt.LeftButton);
                }
            };

            Fixture.resetFolderTabManager(true);
            try {
                Fixture.populateFolder(1, 0, "C:/");
                Fixture.setFullscreen(false);
                waitForRendering(view);
                verify(!tabBar.visible);
                verify(topBarSpacer.width > dragOffset + 8);
                compare(topBarDragArea.width, topBarSpacer.width);
                compare(topBarDragArea.height, topBarSpacer.height);
                verify(topBarDragArea.dragEnabled);

                // Dragging the empty top-bar spacer emits windowDragMoveRequested in windowed mode.
                dragSpacer();

                // In single-tab fullscreen, the spacer drags the window without overlapping controls.
                Fixture.setFullscreen(true);
                waitForRendering(view);
                verify(!tabBar.visible);
                verify(windowControls.visible);
                verify(topBarSpacer.width > dragOffset + 8);
                verify(topBarDragArea.dragEnabled);
                const dragAreaRight = topBarDragArea.mapToItem(view, topBarDragArea.width, 0).x;
                verify(dragAreaRight <= windowControls.x - view.windowControlsTopBarGap + 0.5);
                dragSpacer();

                // When the top bar wraps onto multiple rows in single-tab fullscreen, the spacer
                // extends to the end of row 1 and must still stop before windowControls + gap.
                root.width = compactWidth;
                waitForRendering(view);
                verify(!view.topBarSingleRow);
                verify(topBarSpacer.width > 0);
                verify(topBarDragArea.dragEnabled);
                const wrappedDragRight = topBarDragArea.mapToItem(view, topBarDragArea.width, 0).x;
                verify(wrappedDragRight <= windowControls.x - view.windowControlsTopBarGap + 0.5);

                // When the spacer collapses at a narrow width, dragEnabled turns off.
                Fixture.populateFolder(1, 0, "C:/Very/Long/Folder/Path/To/Collapse/The/Top/Bar/Spacer");
                root.width = view.navigationMinimumWidth + view.topBarTrailingReservedWidth;
                waitForRendering(view);
                compare(topBarSpacer.width, 0);
                verify(!topBarDragArea.dragEnabled);
            } finally {
                root.width = initialWidth;
                Fixture.setFullscreen(false);
                Fixture.clearFolderTabManager();
                mouseMove(root, root.width / 2, root.height / 2);
            }
        }

        function test_pathTextElidesOnlyWhenConstrained() {
            const initialWidth = root.width;
            const wideWidth = 1280;
            try {
                Fixture.populateFolder(1, 0, "E:/DeviantArt");
                root.width = wideWidth;
                waitForRendering(view);
                const pathText = findText(view, Fixture.folderView.directoryPath);
                verify(pathText !== null);
                verify(view.topBarSingleRow);
                verify(pathText.width >= Math.ceil(pathText.implicitWidth) + view.pathTextWidthSlack);
                verify(!pathText.truncated);

                // Narrowing the bar below the path's natural width still elides it.
                Fixture.populateFolder(1, 0, "E:/DeviantArt/Very/Long/Nested/Folder/Path/To/Force/Elision");
                root.width = view.navigationMinimumWidth + view.topBarTrailingReservedWidth;
                waitForRendering(view);
                verify(pathText.width < pathText.implicitWidth);
                verify(pathText.truncated);
            } finally {
                root.width = initialWidth;
            }
        }

        function test_videoBadgePlaceholderAndMasonryRole() {
            Fixture.populateFolder(6, 0, "C:/");
            Fixture.setFolderVideoItems([1, 2]);
            Fixture.deliverFolderThumbnails();
            tryVerify(() => cellOf(1) !== null && cellOf(2) !== null, createTimeout);
            verify(cellOf(0).isVideo === false);
            verify(cellOf(1).isVideo === true);
            verify(cellOf(1).videoBadgeVisible);
            verify(!cellOf(1).videoPlaceholderVisible);

            Fixture.deliverFolderVideoUnavailable(2);
            tryVerify(() => cellOf(2).videoPlaceholderVisible, createTimeout);
            verify(!cellOf(2).videoBadgeVisible);
            // In labelled Grid View the placeholder covers only the image area
            // and must not overlap the filename label below it.
            const placeholderCell = cellOf(2);
            let placeholderRect = null;
            for (let i = 0; i < placeholderCell.children.length; ++i) {
                const child = placeholderCell.children[i];
                if (child.visible
                        && child.toString().startsWith("QQuickRectangle")
                        && Math.abs(child.width - placeholderCell.cellLayout.imageArea.width) < 1
                        && Math.abs(child.height - placeholderCell.cellLayout.imageArea.height) < 1) {
                    placeholderRect = child;
                    break;
                }
            }
            verify(placeholderRect !== null, "videoPlaceholder rect not sized to imageArea");
            if (placeholderCell.cellLayout.labels)
                verify(placeholderRect.y + placeholderRect.height <= placeholderCell.cellLayout.labelTop,
                       "videoPlaceholder overlaps filename label");

            // Masonry view also binds isVideo onto ThumbnailWidget delegates.
            Fixture.folderView.setMasonryEnabled(true);
            try {
                const masonryView = findType(view, "FolderMasonryView");
                verify(masonryView !== null);
                tryVerify(() => {
                    Fixture.deliverFolderThumbnails();
                    Fixture.deliverFolderVideoUnavailable(2);
                    for (let i = 0; i < masonryView.contentItem.children.length; ++i) {
                        const child = masonryView.contentItem.children[i];
                        if (child.toString().startsWith("ThumbnailWidget") && child.itemIndex === 1)
                            return child.isVideo === true && child.videoBadgeVisible;
                    }
                    return false;
                }, createTimeout, "masonry video tile did not receive isVideo or show badge");
                tryVerify(() => {
                    Fixture.deliverFolderVideoUnavailable(2);
                    for (let i = 0; i < masonryView.contentItem.children.length; ++i) {
                        const child = masonryView.contentItem.children[i];
                        if (child.toString().startsWith("ThumbnailWidget") && child.itemIndex === 2)
                            return child.isVideo === true && child.videoPlaceholderVisible;
                    }
                    return false;
                }, createTimeout, "masonry unavailable video tile did not show placeholder");
            } finally {
                Fixture.folderView.setMasonryEnabled(false);
            }
        }

        function test_videoContextMenuAndViewerButtonDisabledWhenNoImages() {
            Fixture.populateFolder(5, 0, "C:/");
            Fixture.setFolderVideoItems([1, 2]);
            Fixture.deliverFolderThumbnails();
            tryVerify(() => cellOf(1) !== null, createTimeout);

            const folderGrid = findType(view, "FolderGridView");
            verify(folderGrid !== null);

            // Single video: Open in player visible, image-open/batch hidden.
            const videoPoint = centreOf(1);
            mouseClick(root, videoPoint.x, videoPoint.y, Qt.RightButton);
            let folderMenu = null;
            tryVerify(() => {
                for (let i = 0; i < folderGrid.children.length; ++i) {
                    const child = folderGrid.children[i];
                    if (child.toString().startsWith("QQuickLoader") && child.item
                            && child.item.toString().startsWith("FolderContextMenu")) {
                        folderMenu = child.item;
                        return folderMenu.opened;
                    }
                }
                return false;
            }, createTimeout);
            waitForRendering(folderMenu.contentItem);
            const menuRow = label => {
                for (let i = 0; i < folderMenu.count; ++i) {
                    const item = folderMenu.itemAt(i);
                    if (item && item.text === label)
                        return item;
                }
                return null;
            };
            const openInPlayer = menuRow(qsTranslate("FolderGridView", "Open in player"));
            const openOnlySelected = menuRow(qsTranslate("FolderGridView", "Open only selected"));
            const addToBatch = menuRow(qsTranslate("FolderGridView", "Add to Batch Converter"));
            verify(openInPlayer !== null);
            verify(openOnlySelected !== null);
            verify(addToBatch !== null);
            verify(openInPlayer.visible);
            verify(!openOnlySelected.visible);
            verify(!addToBatch.visible);

            // Two videos: Open in player hidden, image-open/batch still hidden.
            Fixture.selectFolderItems([1, 2]);
            verify(!openInPlayer.visible);
            verify(!openOnlySelected.visible);
            verify(!addToBatch.visible);

            // Mixed selection: Open in player hidden, image-open/batch visible.
            Fixture.selectFolderItems([0, 1]);
            verify(!openInPlayer.visible);
            verify(openOnlySelected.visible);
            verify(addToBatch.visible);

            // Triggering Open in player on a single video must activate it
            // through the real FolderGridController (deferred by Qt.callLater).
            // Fixture captures ThumbnailListModel::activated as a string without
            // launching an external player.
            Fixture.selectFolderItems([1]);
            tryVerify(() => openInPlayer.visible && openInPlayer.enabled && openInPlayer.height > 0,
                      createTimeout);
            waitForRendering(folderMenu.contentItem);
            Fixture.clearFolderRequest();
            mouseClick(openInPlayer);
            tryVerify(() => !folderMenu.opened, createTimeout);
            tryCompare(Fixture, "lastFolderRequest", "activated:1", createTimeout);

            // Viewer button disabled when folder has no images.
            const findViewerButton = item => {
                if (item.toolTip === qsTranslate("FolderView", "Viewer"))
                    return item;
                for (let i = 0; i < item.children.length; ++i) {
                    const found = findViewerButton(item.children[i]);
                    if (found)
                        return found;
                }
                return null;
            };
            const viewerBtn = findViewerButton(view);
            verify(viewerBtn !== null);
            Fixture.setFolderHasImages(false);
            verify(!viewerBtn.enabled);
            Fixture.setFolderHasImages(true);
            verify(viewerBtn.enabled);
            folderMenu.close();
        }
    }
}
