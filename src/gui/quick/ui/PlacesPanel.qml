pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQml.Models
import wynpix.bridges
import wynpix.style

// The places panel of the folder view (FolderView's placesPanel in the widget
// UI): the bookmarks (BookmarksWidget) and the folder tree (TreeViewCustom),
// each under a header that collapses it. Bookmarks open on click (in a new tab
// on middle-click), show their move and remove buttons under the pointer,
// reorder by dragging and take dropped folders (bookmarked) and files (copied
// or moved into them). The tree follows the directory of the grid, opens a
// folder on click or Enter (in a new tab on middle-click) and takes dropped
// files. Its strings keep the widget view's translation context.
Rectangle {
    id: root

    required property FolderViewController controller

    readonly property BookmarksModel bookmarks: controller.bookmarks

    // FolderView::setupUi() and stylesheet sizes.
    readonly property int topMargin: 7
    readonly property int sectionSpacing: 6
    readonly property int sectionGap: 10
    readonly property int headerLeftMargin: 8
    readonly property int headerRightMargin: 5
    readonly property int headerButtonSize: 26
    readonly property int headerSpacing: 16
    // Matches the 2 px left overhang of FolderView's split-handle mask so
    // the scrollbar track stays outside the resize hit area.
    readonly property int scrollBarRightMargin: 2
    // Current and hovered rows of the bookmarks and the tree: a rounded
    // shade inset from the panel edges (and from the scroll bar).
    readonly property int rowInset: 4
    // Rows of the bookmarks and the tree: the folder glyph or a line of text,
    // whichever is taller, between the vertical paddings, so both sections
    // grow alike with the text size (28 px at the default font).
    readonly property int rowVerticalPadding: 6
    readonly property int rowHeight: Math.max(Theme.compactIconSize, Math.ceil(rowFontMetrics.height))
                                     + 2 * rowVerticalPadding
    // BookmarksItem layout margin and the translucent text_hc2 shades of its
    // buttons.
    readonly property int bookmarkMarginH: 10
    readonly property int bookmarkSpacing: 6
    readonly property real bookmarkButtonHoverOpacity: 0.14
    readonly property real bookmarkButtonPressedOpacity: 0.26
    readonly property int dropIndicatorHeight: 2
    // QTreeView indentation.
    readonly property int treeIndentation: 20
    readonly property int treeBranchPadding: 6
    readonly property int treeTextSpacing: 4
    readonly property real collapsedRotation: -StyleConstants.quarterTurn
    readonly property int treeBranchAnimationDuration: 120
    // Drag-and-drop auto-scroll zone and step range (matching FolderTabBar).
    readonly property int treeAutoScrollEdgePx: 32
    readonly property int treeAutoScrollMinStepPx: 4
    readonly property int treeAutoScrollMaxStepPx: 12
    readonly property int treeAutoScrollIntervalMs: 16
    // Spring-loaded folder expansion delay while holding a dragged URL over a row.
    readonly property int treeAutoExpandDelayMs: 600

    property bool treeUrlDragActive: false
    property real treeDragY: -1
    property int treeAutoExpandPendingRow: -1
    property int treeAutoExpandHandledRow: -1
    readonly property real treeAutoScrollMinY: tree.originY
    readonly property real treeAutoScrollMaxY: Math.max(tree.originY,
                                                        tree.originY + tree.contentHeight - tree.height)
    readonly property bool treeInAutoScrollZone: {
        const edgePx = treeAutoScrollEdge();
        if (edgePx <= 0 || tree.contentHeight <= tree.height)
            return false;
        return (treeDragY >= 0 && treeDragY < edgePx && tree.contentY > treeAutoScrollMinY)
               || (treeDragY > tree.height - edgePx && treeDragY < tree.height
                   && tree.contentY < treeAutoScrollMaxY);
    }

    color: Theme.tokens.surfaceView

    onVisibleChanged: {
        if (!visible)
            clearTreeDragState();
    }

    function clearTreeAutoExpand(): void {
        treeAutoExpandTimer.stop();
        treeAutoExpandPendingRow = -1;
        treeAutoExpandHandledRow = -1;
    }

    function clearTreeDragTarget(): void {
        tree.dragTargetRow = -1;
        clearTreeAutoExpand();
    }

    function clearTreeDragState(): void {
        treeUrlDragActive = false;
        treeDragY = -1;
        clearTreeDragTarget();
    }

    function handleTreeModelReset(): void {
        if (treeDropArea.containsDrag)
            clearTreeDragTarget();
        else
            clearTreeDragState();
    }

    // Stop auto-expand synchronously so a stale pending/handled row cannot fire
    // before TreeView updates its row layout, then re-hit-test treeDragY once
    // layout finishes.
    function handleTreeModelStructureChanged(): void {
        if (!treeUrlDragActive || !treeDropArea.containsDrag)
            return;
        clearTreeAutoExpand();
        Qt.callLater(root.resyncTreeDragTarget);
    }

    function resyncTreeDragTarget(): void {
        if (!root || !tree || !tree.model || !treeUrlDragActive
                || !treeDropArea.containsDrag || !root.visible || !tree.visible) {
            return;
        }
        tree.forceLayout();
        if (!root || !tree || !tree.model || !treeUrlDragActive
                || !treeDropArea.containsDrag || !root.visible || !tree.visible) {
            return;
        }
        const row = treeRowAt(treeDragY);
        if (row < 0) {
            clearTreeDragTarget();
            return;
        }
        tree.dragTargetRow = row;
        syncTreeAutoExpand();
    }

    function syncTreeAutoExpand(): void {
        const row = tree.dragTargetRow;
        if (!treeUrlDragActive || !treeDropArea.containsDrag || !root.visible || !tree.visible
                || treeAutoScrollTimer.running || row < 0 || row >= tree.rows) {
            treeAutoExpandTimer.stop();
            treeAutoExpandPendingRow = -1;
            if (!treeUrlDragActive || !treeDropArea.containsDrag || row < 0
                    || row !== treeAutoExpandHandledRow) {
                treeAutoExpandHandledRow = -1;
            }
            return;
        }
        if (row !== treeAutoExpandHandledRow)
            treeAutoExpandHandledRow = -1;
        if (tree.isExpanded(row) || row === treeAutoExpandHandledRow) {
            treeAutoExpandTimer.stop();
            treeAutoExpandPendingRow = -1;
            return;
        }
        if (treeAutoExpandPendingRow !== row || !treeAutoExpandTimer.running) {
            treeAutoExpandPendingRow = row;
            treeAutoExpandTimer.restart();
        }
    }

    function triggerTreeAutoExpand(): void {
        const row = treeAutoExpandPendingRow;
        treeAutoExpandPendingRow = -1;
        if (!treeUrlDragActive || !treeDropArea.containsDrag || !root.visible || !tree.visible
                || treeAutoScrollTimer.running || row < 0 || row >= tree.rows
                || row !== tree.dragTargetRow) {
            return;
        }
        treeAutoExpandHandledRow = row;
        if (!tree.isExpanded(row)) {
            const index = tree.index(row, 0);
            tree.expand(row);
            root.controller.listFolder(index);
        }
    }

    function treeAutoScrollEdge(): real {
        return Math.min(root.treeAutoScrollEdgePx, tree.height / 2);
    }

    function treeRowAt(yInTree: real): int {
        if (tree.rows <= 0 || root.rowHeight <= 0
                || yInTree < 0 || yInTree >= tree.height)
            return -1;
        const ptInContent = tree.mapToItem(tree.contentItem, 0, yInTree);
        const children = tree.contentItem.children;
        for (let i = 0; i < children.length; ++i) {
            const item = children[i];
            if (item.visible && item.row !== undefined && item.row >= 0 && item.column === 0
                    && ptInContent.y >= item.y
                    && ptInContent.y < item.y + item.height) {
                return item.row;
            }
        }
        const row = Math.floor((tree.contentY - tree.originY + yInTree) / root.rowHeight);
        return row >= 0 && row < tree.rows ? row : -1;
    }

    function updateTreeUrlDrag(drag: var): void {
        if (!root.visible || !tree.visible || !drag.hasUrls) {
            clearTreeDragState();
            drag.accepted = false;
            return;
        }
        const row = treeRowAt(drag.y);
        if (row < 0) {
            clearTreeDragState();
            drag.accepted = false;
            return;
        }
        treeDragY = drag.y;
        treeUrlDragActive = true;
        tree.dragTargetRow = row;
        drag.accepted = true;
    }

    function handleTreeUrlDrop(drop: var): void {
        const row = treeRowAt(drop.y);
        const dropPos = treeDropArea.mapToItem(root, drop.x, drop.y);
        clearTreeDragState();
        if (!drop.hasUrls || row < 0) {
            drop.accepted = false;
            return;
        }
        const index = tree.index(row, 0);
        if (root.controller.requestDropOnFolder(drop.urls, index, dropPos))
            drop.accept(Qt.CopyAction);
        else
            drop.accepted = false;
    }

    function stepTreeAutoScroll(): void {
        if (!treeUrlDragActive || !root.visible || !tree.visible) {
            clearTreeDragState();
            return;
        }
        const edgePx = treeAutoScrollEdge();
        if (edgePx <= 0 || tree.contentHeight <= tree.height)
            return;
        const minY = treeAutoScrollMinY;
        const maxY = treeAutoScrollMaxY;
        const y = treeDragY;
        const stepRange = root.treeAutoScrollMaxStepPx - root.treeAutoScrollMinStepPx;
        if (y >= 0 && y < edgePx && tree.contentY > minY) {
            const ratio = Math.max(0, Math.min(1, (edgePx - y) / edgePx));
            const step = root.treeAutoScrollMinStepPx + ratio * stepRange;
            tree.contentY = Math.max(minY, tree.contentY - step);
            tree.dragTargetRow = treeRowAt(y);
        } else if (y > tree.height - edgePx && y < tree.height && tree.contentY < maxY) {
            const dist = y - (tree.height - edgePx);
            const ratio = Math.max(0, Math.min(1, dist / edgePx));
            const step = root.treeAutoScrollMinStepPx + ratio * stepRange;
            tree.contentY = Math.min(maxY, tree.contentY + step);
            tree.dragTargetRow = treeRowAt(y);
        }
    }

    Timer {
        id: treeAutoScrollTimer

        interval: root.treeAutoScrollIntervalMs
        repeat: true
        running: root.treeUrlDragActive && treeDropArea.containsDrag && root.visible && tree.visible
                 && tree.dragTargetRow >= 0 && root.treeInAutoScrollZone
        onRunningChanged: root.syncTreeAutoExpand()
        onTriggered: root.stepTreeAutoScroll()
    }

    Timer {
        id: treeAutoExpandTimer

        interval: root.treeAutoExpandDelayMs
        repeat: false
        onTriggered: root.triggerTreeAutoExpand()
    }

    // The row labels use the application font (Theme.fonts.body).
    FontMetrics {
        id: rowFontMetrics

        font: Theme.fonts.body
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: root.topMargin
        spacing: root.sectionSpacing

        SectionHeader {
            text: qsTranslate("FolderView", "Bookmarks")
            buttonGlyph: FluentIcons.BookmarkAdd20
            acceptsFolders: true
            onHeaderClicked: root.controller.toggleBookmarks()
            onButtonClicked: folderDialog.open()
        }

        ListView {
            id: bookmarkList

            // Row the dragged bookmark would go to, -1 while none is dragged.
            property int dropRow: -1

            Layout.fillWidth: true
            Layout.preferredHeight: contentHeight
            visible: root.controller.bookmarksExpanded
            interactive: false
            model: root.bookmarks.items

            delegate: BookmarkRow {}

            // Folders dropped between the rows are bookmarked too.
            DropArea {
                anchors.fill: parent
                z: -1
                onEntered: drag => drag.accepted = drag.hasUrls
                onDropped: drop => {
                    if (root.controller.dropFoldersOnBookmarks(drop.urls))
                        drop.acceptProposedAction();
                }
            }

            // Row in front of which a bookmark dropped at y goes.
            function dropRowAt(y: real): int {
                for (let target = 0; target < count; ++target) {
                    const item = itemAtIndex(target);
                    if (item && y < item.y + item.height / 2)
                        return target;
                }
                return count;
            }

            function dropIndicatorY(): real {
                const item = dropRow < count ? itemAtIndex(dropRow) : null;
                return item ? item.y : contentHeight - root.dropIndicatorHeight;
            }

            Rectangle {
                visible: bookmarkList.dropRow >= 0
                width: parent.width
                height: root.dropIndicatorHeight
                y: bookmarkList.dropRow >= 0 ? bookmarkList.dropIndicatorY() : 0
                color: Theme.tokens.accent
            }
        }

        Item {
            Layout.preferredHeight: root.sectionGap - root.sectionSpacing
        }

        SectionHeader {
            text: qsTranslate("FolderView", "Filesystem")
            onHeaderClicked: root.controller.toggleTree()
        }

        Flow {
            id: driveShortcuts

            Layout.fillWidth: true
            Layout.preferredHeight: visible ? implicitHeight : 0
            Layout.leftMargin: root.rowInset
            Layout.rightMargin: root.rowInset
            spacing: 4
            visible: root.controller.treeExpanded && driveRepeater.count > 1

            Repeater {
                id: driveRepeater

                model: tree.model

                delegate: T.AbstractButton {
                    id: driveButton

                    required property int index
                    required property string filePath

                    readonly property string drivePath: filePath
                    readonly property string driveLetter: drivePath.substring(0, 2)
                    readonly property bool activeDrive: driveLetter.length > 0
                                                        && driveLetter.toLowerCase()
                                                            === root.controller.directoryPath
                                                                .substring(0, 2).toLowerCase()

                    implicitWidth: Math.max(30, Math.ceil(driveLabel.implicitWidth) + 12)
                    implicitHeight: 23
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    onClicked: {
                        const model = tree.model;
                        const driveIndex = model.index(index, 0);
                        const row = tree.rowAtIndex(driveIndex);
                        if (row >= 0) {
                            if (!tree.isExpanded(row))
                                tree.expand(row);
                            tree.selectionModel.setCurrentIndex(driveIndex,
                                                                ItemSelectionModel.ClearAndSelect);
                        }
                        root.controller.openFolder(driveIndex);
                        if (row >= 0) {
                            Qt.callLater(() => {
                                if (!root || !root.visible || !tree || !tree.visible
                                        || !driveIndex.valid || tree.model !== model)
                                    return;
                                tree.forceLayout();
                                if (!root || !root.visible || !tree || !tree.visible
                                        || !driveIndex.valid
                                        || tree.model !== model)
                                    return;
                                const updatedRow = tree.rowAtIndex(driveIndex);
                                if (updatedRow >= 0)
                                    tree.positionViewAtRow(updatedRow, TableView.AlignTop);
                            });
                        }
                    }

                    background: Rectangle {
                        radius: StyleConstants.rowRadius
                        color: driveButton.down ? Theme.tokens.rowPressed
                             : driveButton.activeDrive
                               ? (driveButton.hovered ? Theme.tokens.rowSelectedHover
                                  : Theme.tokens.rowSelected)
                             : driveButton.hovered ? Theme.tokens.rowHover
                             : "transparent"
                    }
                    contentItem: Text {
                        id: driveLabel

                        text: driveButton.driveLetter
                        color: Theme.tokens.textOnView
                        font: Theme.fonts.body
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        Item {
            id: treeContainer

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.rightMargin: root.scrollBarRightMargin
            visible: root.controller.treeExpanded

            onVisibleChanged: {
                if (!visible)
                    root.clearTreeDragState();
            }

            TreeView {
                id: tree

                // Row under an active URL drag, -1 while none is over the tree.
                property int dragTargetRow: -1

                onDragTargetRowChanged: root.syncTreeAutoExpand()

                function followCurrentFolder() {
                    if (!root.controller.hasCurrentFolder)
                        return;
                    const folder = root.controller.currentFolder;
                    expandToIndex(folder);
                    selectionModel.setCurrentIndex(folder, ItemSelectionModel.ClearAndSelect);
                }

                function scrollToCurrentFolder() {
                    if (!root.controller.hasCurrentFolder)
                        return;
                    const row = rowAtIndex(root.controller.currentFolder);
                    if (row >= 0)
                        positionViewAtRow(row, TableView.AlignVCenter);
                }

                anchors.fill: parent
                clip: true
                model: root.controller.folderTree
                boundsBehavior: Flickable.StopAtBounds
                selectionModel: ItemSelectionModel {
                    model: tree.model
                    onModelChanged: {
                        tree.followCurrentFolder();
                        Qt.callLater(tree.scrollToCurrentFolder);
                    }
                }
                onModelChanged: root.clearTreeDragState()
                // Only the name column (QFileSystemModel has size, type and date).
                columnWidthProvider: function(column) {
                    return column === 0 ? tree.width : 0;
                }

                ScrollBar.vertical: ScrollBar {
                    id: treeScrollBar
                }

                Component.onCompleted: {
                    followCurrentFolder();
                    Qt.callLater(scrollToCurrentFolder);
                }
                // QFileSystemModel lists a folder once asked (QTreeView did so
                // when it expanded one).
                onExpanded: (row, depth) => root.controller.listFolder(index(row, 0))
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        const current = tree.selectionModel.currentIndex;
                        if (tree.rowAtIndex(current) >= 0)
                            root.controller.openFolder(current);
                        event.accepted = true;
                    }
                }

                Connections {
                    target: root.controller

                    function onCurrentFolderChanged() {
                        tree.followCurrentFolder();
                    }

                    function onCurrentFolderScrollRequested() {
                        tree.scrollToCurrentFolder();
                    }
                }

                Connections {
                    target: tree.model

                    function onLayoutChanged() {
                        root.handleTreeModelStructureChanged();
                    }

                    function onRowsInserted() {
                        root.handleTreeModelStructureChanged();
                    }

                    function onRowsRemoved() {
                        root.handleTreeModelStructureChanged();
                    }

                    function onRowsMoved() {
                        root.handleTreeModelStructureChanged();
                    }

                    function onModelReset() {
                        root.handleTreeModelReset();
                    }
                }

                delegate: TreeRow {}
            }

            // Single drop area pinned to the tree viewport (not contentItem) so
            // edge auto-scrolling and drop targeting share one consistent hit test
            // and never overlap Bookmarks above.
            DropArea {
                id: treeDropArea

                anchors.fill: parent
                onContainsDragChanged: {
                    if (containsDrag)
                        root.syncTreeAutoExpand();
                    else
                        root.clearTreeAutoExpand();
                }
                onEntered: drag => root.updateTreeUrlDrag(drag)
                onPositionChanged: drag => root.updateTreeUrlDrag(drag)
                onExited: root.clearTreeDragState()
                onDropped: drop => root.handleTreeUrlDrop(drop)
            }
        }

        Item {
            Layout.fillHeight: true
            visible: !tree.visible
        }
    }

    FolderDialog {
        id: folderDialog

        title: qsTranslate("FolderView", "Select directory")
        currentFolder: root.controller.bookmarkDialogFolder
        onAccepted: root.controller.addBookmark(selectedFolder)
    }

    // PanelSectionHeader with an optional PlacesPanelButton.
    component SectionHeader: Item {
        id: header

        required property string text
        // Negative when the header has no action button.
        property int buttonGlyph: -1
        property string buttonToolTip
        // Folders dropped onto the header are bookmarked.
        property bool acceptsFolders: false

        signal headerClicked
        signal buttonClicked

        Layout.fillWidth: true
        Layout.leftMargin: root.headerLeftMargin
        Layout.rightMargin: root.headerRightMargin
        implicitHeight: Math.max(root.headerButtonSize, headerRow.implicitHeight)

        DropArea {
            anchors.fill: parent
            enabled: header.acceptsFolders
            onEntered: drag => drag.accepted = drag.hasUrls
            onDropped: drop => {
                if (root.controller.dropFoldersOnBookmarks(drop.urls))
                    drop.acceptProposedAction();
            }
        }

        RowLayout {
            id: headerRow

            anchors.fill: parent
            spacing: root.headerSpacing

            Text {
                Layout.fillWidth: true
                text: header.text
                color: headerArea.containsMouse ? Theme.tokens.textOnView : Theme.tokens.textPrimary
                font: Theme.fonts.bodyStrong

                MouseArea {
                    id: headerArea

                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: header.headerClicked()
                }
            }

            Loader {
                active: header.buttonGlyph >= 0
                visible: active
                Layout.preferredWidth: root.headerButtonSize
                Layout.preferredHeight: root.headerButtonSize

                sourceComponent: T.AbstractButton {
                    id: headerButton

                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    onClicked: header.buttonClicked()

                    ToolTip {
                        visible: headerButton.hovered && text.length > 0
                        text: header.buttonToolTip
                    }

                    background: Rectangle {
                        radius: StyleConstants.controlRadius
                        color: headerButton.down ? Theme.tokens.fillPressed
                             : headerButton.hovered ? Theme.tokens.fillHover
                             : "transparent"
                    }
                    contentItem: IconGlyph {
                        icon: header.buttonGlyph
                    }
                }
            }
        }
    }

    // BookmarksItem: folder glyph, name, and the move and remove buttons
    // while the pointer is over the row.
    component BookmarkRow: Item {
        id: row

        required property int index
        required property string name
        required property string path

        readonly property bool highlighted: path === root.bookmarks.currentPath
        readonly property bool showButtons: rowHover.hovered || rowArea.dragging

        width: ListView.view.width
        implicitHeight: root.rowHeight

        RowBackground {
            anchors.fill: parent
            anchors.leftMargin: root.rowInset
            anchors.rightMargin: root.rowInset
            anchors.topMargin: StyleConstants.rowFillInset
            anchors.bottomMargin: StyleConstants.rowFillInset
            selected: row.highlighted
            hovered: rowHover.hovered || dropArea.containsDrag
        }

        HoverHandler {
            id: rowHover
        }

        MouseArea {
            id: rowArea

            property bool dragging: false
            property point pressPosition

            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
            onPressed: mouse => {
                if (mouse.button !== Qt.LeftButton)
                    return;
                pressPosition = Qt.point(mouse.x, mouse.y);
                dragging = false;
            }
            onPositionChanged: mouse => {
                if (!(mouse.buttons & Qt.LeftButton))
                    return;
                if (!dragging && Math.abs(mouse.x - pressPosition.x) + Math.abs(mouse.y - pressPosition.y)
                        >= Application.styleHints.startDragDistance)
                    dragging = true;
                if (dragging) {
                    const point = mapToItem(bookmarkList.contentItem, mouse.x, mouse.y);
                    bookmarkList.dropRow = bookmarkList.dropRowAt(point.y);
                }
            }
            onReleased: mouse => {
                if (mouse.button === Qt.LeftButton && dragging) {
                    const target = bookmarkList.dropRow;
                    dragging = false;
                    bookmarkList.dropRow = -1;
                    // The row goes in front of the target row.
                    root.bookmarks.move(row.index, target > row.index ? target - 1 : target);
                } else if (mouse.button === Qt.LeftButton && containsMouse) {
                    root.controller.openBookmark(row.path);
                } else if (mouse.button === Qt.MiddleButton && !dragging && containsMouse) {
                    root.controller.openBookmarkInNewTab(row.path);
                } else if (mouse.button === Qt.RightButton && !dragging && containsMouse) {
                    const pos = rowArea.mapToItem(root, mouse.x, mouse.y);
                    root.controller.requestBookmarkContextMenu(row.path, pos);
                }
            }
            onCanceled: {
                dragging = false;
                bookmarkList.dropRow = -1;
            }
        }

        DropArea {
            id: dropArea

            anchors.fill: parent
            onEntered: drag => drag.accepted = drag.hasUrls
            onDropped: drop => {
                const pos = dropArea.mapToItem(root, drop.x, drop.y);
                if (root.controller.requestDropOnBookmark(drop.urls, row.path, pos))
                    drop.accept(Qt.CopyAction);
            }
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: root.bookmarkMarginH
            anchors.rightMargin: root.bookmarkMarginH
            spacing: root.bookmarkSpacing

            IconGlyph {
                icon: FluentIcons.Folder16
                size: Theme.compactIconSize
                color: Theme.tokens.iconFolder
            }

            Label {
                Layout.fillWidth: true
                text: row.name
                color: Theme.tokens.textOnView
                elide: Text.ElideRight
            }

            BookmarkButton {
                visible: row.showButtons
                glyph: FluentIcons.ChevronUp20
                onClicked: root.bookmarks.moveUp(row.path)
            }
            BookmarkButton {
                visible: row.showButtons
                glyph: FluentIcons.ChevronDown20
                onClicked: root.bookmarks.moveDown(row.path)
            }
            BookmarkButton {
                visible: row.showButtons
                glyph: FluentIcons.BookmarkRemove20
                onClicked: root.bookmarks.remove(row.path)
            }
        }
    }

    component BookmarkButton: T.AbstractButton {
        id: bookmarkButton

        required property int glyph

        implicitWidth: Theme.compactIconSize
        implicitHeight: Theme.compactIconSize
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        background: Rectangle {
            radius: StyleConstants.controlRadius
            color: bookmarkButton.down
                   ? Color.transparent(Theme.tokens.textOnView, root.bookmarkButtonPressedOpacity)
                   : bookmarkButton.hovered
                     ? Color.transparent(Theme.tokens.textOnView, root.bookmarkButtonHoverOpacity)
                     : "transparent"
        }
        contentItem: IconGlyph {
            icon: bookmarkButton.glyph
            size: Theme.compactIconSize
        }
    }

    // A folder of the tree: branch chevron, folder glyph and name; hover and
    // current row shades across the width, up to the scroll bar. A click on
    // the chevron only expands or collapses (QTreeView), elsewhere it opens
    // the folder; a double click expands or collapses.
    component TreeRow: Item {
        id: treeRow

        required property TreeView treeView
        required property bool expanded
        required property bool hasChildren
        required property int depth
        required property int row
        required property int column
        required property bool current
        required property string display

        implicitWidth: treeView.width
        implicitHeight: root.rowHeight

        readonly property real branchLeft: root.rowInset + root.treeBranchPadding
                                           + depth * root.treeIndentation
        readonly property real branchWidth: root.treeIndentation - root.treeBranchPadding

        RowBackground {
            anchors.fill: parent
            anchors.leftMargin: root.rowInset
            anchors.rightMargin: root.rowInset
                                 + (treeScrollBar.size < 1.0 ? StyleConstants.scrollBarThickness : 0)
            anchors.topMargin: StyleConstants.rowFillInset
            anchors.bottomMargin: StyleConstants.rowFillInset
            selected: treeRow.current
            hovered: !treeAutoScrollTimer.running
                     && (treeHover.hovered || tree.dragTargetRow === treeRow.row)
        }

        HoverHandler {
            id: treeHover
        }

        MouseArea {
            id: treeRowArea

            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
            onClicked: mouse => {
                const index = treeRow.treeView.index(treeRow.row, treeRow.column);
                if (mouse.button === Qt.MiddleButton) {
                    root.controller.openFolderInNewTab(index);
                    return;
                }
                if (mouse.button === Qt.RightButton) {
                    const pos = treeRowArea.mapToItem(root, mouse.x, mouse.y);
                    root.controller.requestTreeFolderContextMenu(index, pos);
                    return;
                }
                if (treeRow.hasChildren && mouse.x >= treeRow.branchLeft
                        && mouse.x < treeRow.branchLeft + treeRow.branchWidth) {
                    treeRow.treeView.toggleExpanded(treeRow.row);
                    return;
                }
                treeRow.treeView.selectionModel.setCurrentIndex(index,
                                                                ItemSelectionModel.ClearAndSelect);
                root.controller.openFolder(index);
            }
            onDoubleClicked: mouse => {
                if (mouse.button === Qt.LeftButton)
                    treeRow.treeView.toggleExpanded(treeRow.row);
            }
        }

        Row {
            x: treeRow.branchLeft
            height: parent.height
            spacing: root.treeTextSpacing

            Item {
                width: treeRow.branchWidth
                height: parent.height

                IconGlyph {
                    anchors.centerIn: parent
                    visible: treeRow.hasChildren
                    icon: FluentIcons.ChevronDown12
                    size: StyleConstants.chevronSize
                    rotation: treeRow.expanded ? 0 : root.collapsedRotation

                    Behavior on rotation {
                        NumberAnimation {
                            duration: root.treeBranchAnimationDuration
                            easing.type: Easing.OutCubic
                        }
                    }
                }
            }

            IconGlyph {
                anchors.verticalCenter: parent.verticalCenter
                icon: FluentIcons.Folder16
                size: Theme.compactIconSize
                color: Theme.tokens.iconFolder
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: treeRow.display
                color: Theme.tokens.textOnView
            }
        }
    }
}
