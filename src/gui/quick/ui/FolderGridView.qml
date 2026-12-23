pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.style

// The thumbnail grid of the folder view (FolderGridView in the widget UI): a
// GridView of ThumbnailWidget cells that reuses its delegates, or, in the
// masonry layout, a FolderMasonryView, with the rubber band, the scroll bar
// and the context menu. FolderGridController lays it out and decides what to
// select, load and where to scroll; the grid reports its width, viewport,
// pointer, keys and drops, and runs the scroll animations the model asks
// for. Its strings keep the widget grid's translation context.
FocusScope {
    id: root

    required property FolderGridController controller

    readonly property ThumbnailListModel thumbnails: controller.model
    readonly property folderGridLayout gridLayout: controller.layout
    // The images are laid out in rows of equal height instead of cells.
    readonly property bool masonry: controller.masonryEnabled
    // The view that is shown, and that scrolls.
    readonly property Flickable activeView: masonry ? masonryView : grid
    // Item under the pointer, -1 for none.
    property int hoveredIndex: -1
    // The context menu exists from its first opening on.
    property bool contextMenuCreated: false
    property point contextMenuPosition

    // QRubberBand look: a translucent accent fill with an accent frame.
    readonly property real rubberBandFillOpacity: 0.25
    readonly property int rubberBandFrameWidth: 1

    // The grid is rebuilding its delegates and does not report its viewport.
    property bool regenerating: false

    // Content coordinates of the model start at the first row's top margin;
    // those of the masonry view at the top of its content.
    function reportViewport() {
        if (regenerating)
            return;
        if (masonry) {
            thumbnails.setViewport(masonryView.contentY, masonryView.height);
            controller.tiles.setViewport(masonryView.contentY, masonryView.height);
        } else {
            thumbnails.setViewport(grid.contentY + grid.topMargin, grid.height);
        }
    }

    // GridView keeps the row of its first visible delegate when the columns or
    // the cell size change and lays the others out from it, so a grid scrolled
    // into the directory moves its origin: the model's offsets then point at
    // other rows, and the top of the directory is an empty band. Rebuilding
    // the delegates lays them out from the first row again. The offset was
    // kept within the moved bounds and may lie past the end of the content.
    function normalizeOrigin() {
        if (masonry || grid.originY === 0)
            return;
        const contentY = grid.contentY;
        regenerating = true;
        grid.model = null;
        grid.model = Qt.binding(() => root.masonry ? null : root.thumbnails);
        const lastContentY = grid.contentHeight + grid.bottomMargin - grid.height;
        grid.contentY = Math.max(-grid.topMargin, Math.min(contentY, lastContentY));
        regenerating = false;
        reportViewport();
        updateHoveredIndex();
    }

    function itemAt(x: real, y: real): int {
        if (masonry)
            return controller.masonryItemAt(x, y + masonryView.contentY);
        const gridX = x - grid.x;
        if (gridX < 0 || gridX >= grid.width)
            return -1;
        return grid.indexAt(gridX + grid.contentX, y + grid.contentY);
    }

    function updateHoveredIndex() {
        hoveredIndex = pointerArea.containsMouse ? itemAt(pointerArea.mouseX, pointerArea.mouseY) : -1;
    }

    function scrollTo(offset: real, durationMs: int) {
        scrollAnimation.stop();
        const contentY = masonry ? offset : offset - grid.topMargin;
        if (durationMs <= 0) {
            activeView.contentY = contentY;
            return;
        }
        scrollAnimation.to = contentY;
        scrollAnimation.duration = durationMs;
        scrollAnimation.start();
    }

    clip: true
    onVisibleChanged: thumbnails.setActive(visible)
    onActiveFocusChanged: {
        if (!activeFocus)
            controller.focusLost();
    }
    Component.onCompleted: {
        controller.setViewWidth(pointerArea.width);
        reportViewport();
        thumbnails.setActive(visible);
    }
    Component.onDestruction: thumbnails.setActive(false)
    // The other view starts from its own position until the model scrolls it.
    onMasonryChanged: {
        scrollAnimation.stop();
        Qt.callLater(reportViewport);
        updateHoveredIndex();
    }

    Keys.onPressed: event => {
        if (event.isAutoRepeat && Actions.matchesShortcut("folderQuickPreview", event)) {
            event.accepted = true;
            return;
        }
        event.accepted = root.controller.keyPressed(event.key, event.modifiers)
                         || Actions.handleKeyEvent(event);
    }
    Keys.onReleased: event => root.controller.keyReleased(event.key)

    Connections {
        target: root.thumbnails

        function onScrollRequested(offset: real, durationMs: int) {
            root.scrollTo(offset, durationMs);
        }
    }

    Connections {
        target: root.controller

        // The tiles moved under a pointer that did not.
        function onMasonryLayoutChanged() {
            root.updateHoveredIndex();
        }

        function onContextMenuRequested(position: point) {
            root.contextMenuPosition = position;
            const menu = menuLoader.item as FolderContextMenu;
            if (menu)
                menu.popup(root, position);
            else
                root.contextMenuCreated = true;
        }
    }

    NumberAnimation {
        id: scrollAnimation

        target: root.activeView
        property: "contentY"
        easing.type: Easing.OutCubic
        onFinished: root.thumbnails.scrollAnimationFinished()
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.tokens.surfaceView
    }

    GridView {
        id: grid

        x: root.gridLayout.left
        width: root.gridLayout.columns * root.gridLayout.cellWidth
        height: parent.height
        topMargin: root.gridLayout.top
        cellWidth: root.gridLayout.cellWidth
        cellHeight: root.gridLayout.cellHeight
        visible: !root.masonry
        // The masonry view draws the items in its layout.
        model: root.masonry ? null : root.thumbnails
        interactive: false
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: !root.regenerating && !root.masonry

        ScrollBar.vertical: scrollBar

        onContentYChanged: {
            root.reportViewport();
            root.updateHoveredIndex();
        }
        onHeightChanged: root.reportViewport()
        // The origin moves during the grid's layout, which is no place to
        // replace its model.
        onOriginYChanged: Qt.callLater(root.normalizeOrigin)

        delegate: ThumbnailWidget {
            cellLayout: root.gridLayout.cell
            hoveredIndex: root.hoveredIndex
            surfaceColor: Theme.tokens.surfaceView
            hoverColor: Theme.tokens.surfaceViewRaised
            labelOnSurface: root.controller.labelTextColor(Theme.tokens.surfaceView)
            labelOnHover: root.controller.labelTextColor(Theme.tokens.surfaceViewRaised)
            selectedLabelColor: Theme.tokens.textOnView
        }
    }

    FolderMasonryView {
        id: masonryView

        anchors.left: parent.left
        anchors.right: scrollBar.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        visible: root.masonry
        controller: root.controller
        hoveredIndex: root.hoveredIndex

        ScrollBar.vertical: masonryScrollBar

        onViewportChanged: {
            root.reportViewport();
            root.updateHoveredIndex();
        }
    }

    MouseArea {
        id: pointerArea

        // Left and right buttons drive selection, drag and the context menu;
        // every other button is an action shortcut.
        function isShortcutButton(button: int): bool {
            return button !== Qt.LeftButton && button !== Qt.RightButton;
        }

        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: scrollBar.left
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons

        onWidthChanged: root.controller.setViewWidth(width)
        onContainsMouseChanged: root.updateHoveredIndex()
        onPressed: mouse => {
            root.forceActiveFocus(Qt.MouseFocusReason);
            if (mouse.button === Qt.MiddleButton) {
                const hitIndex = root.itemAt(mouse.x, mouse.y);
                if (root.controller.isDirectoryItem(hitIndex)) {
                    root.controller.openDirectoryInNewTab(hitIndex);
                    mouse.accepted = true;
                    return;
                }
            }
            if (isShortcutButton(mouse.button)) {
                // Reject the press and defer dispatch so modal dialogs never
                // swallow the release and leave pointerArea grabbed/pressed.
                mouse.accepted = false;
                root.controller.prepareShortcutPress(root.itemAt(mouse.x, mouse.y), mouse.button);
                Actions.scheduleMousePress(mouse);
                return;
            }
            root.controller.press(root.itemAt(mouse.x, mouse.y), mouse.button, mouse.modifiers,
                                  Qt.point(mouse.x, mouse.y));
        }
        onPositionChanged: mouse => {
            root.updateHoveredIndex();
            root.controller.move(Qt.point(mouse.x, mouse.y), mouse.buttons, mouse.modifiers);
        }
        onReleased: mouse => {
            if (isShortcutButton(mouse.button))
                return;
            root.controller.release(root.itemAt(mouse.x, mouse.y), mouse.button,
                                    Qt.point(mouse.x, mouse.y));
        }
        onDoubleClicked: mouse => {
            if (isShortcutButton(mouse.button))
                return;
            root.controller.doubleClick(root.itemAt(mouse.x, mouse.y), mouse.button);
        }
        onWheel: wheel => {
            root.controller.wheel(wheel.angleDelta, wheel.pixelDelta, wheel.modifiers);
            wheel.accepted = true;
        }
    }

    Rectangle {
        readonly property rect band: root.controller.rubberBand

        visible: band.width > 0 || band.height > 0
        x: band.x
        y: band.y
        width: band.width
        height: band.height
        color: Color.transparent(Theme.tokens.accent, root.rubberBandFillOpacity)
        border.width: root.rubberBandFrameWidth
        border.color: Theme.tokens.accent
    }

    // Copy and move drops onto folders or into the current directory.
    DropArea {
        anchors.fill: pointerArea
        onEntered: drag => {
            drag.accepted = drag.hasUrls && root.controller.acceptsDropAction(drag.proposedAction);
        }
        onPositionChanged: drag => {
            if (!root.controller.acceptsDropAction(drag.proposedAction)) {
                drag.accepted = false;
                root.controller.dragLeft();
                return;
            }
            root.controller.dragMoved(root.itemAt(drag.x, drag.y));
        }
        onExited: root.controller.dragLeft()
        onDropped: drop => {
            if (!root.controller.acceptsDropAction(drop.proposedAction)) {
                root.controller.dragLeft();
                return;
            }
            if (root.controller.requestDrop(drop.urls, drop.source, root.itemAt(drop.x, drop.y),
                                            Qt.point(drop.x, drop.y))) {
                drop.accept(Qt.CopyAction);
            }
        }
    }

    // Each view has a scroll bar of its own; the one of the view that is not
    // shown is hidden but keeps the width the pointer area is anchored to.
    ScrollBar {
        id: scrollBar

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        orientation: Qt.Vertical
        policy: ScrollBar.AlwaysOn
        visible: !root.masonry
    }

    ScrollBar {
        id: masonryScrollBar

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        orientation: Qt.Vertical
        policy: ScrollBar.AlwaysOn
        visible: root.masonry
    }

    Loader {
        id: menuLoader

        active: root.contextMenuCreated
        sourceComponent: FolderContextMenu {}
        onLoaded: (item as FolderContextMenu).popup(root, root.contextMenuPosition)
    }

    // FolderGridView::mouseReleaseEvent(): the selection rows are enabled
    // while something is selected; the actions run after the menu closed.
    component FolderContextMenu: Menu {
        id: folderMenu

        readonly property bool hasSelection: root.thumbnails.currentIndex >= 0

        popupType: T.Popup.Item
        width: Theme.metrics.contextMenuWidth

        MenuRow {
            text: qsTr("Open in new tab")
            glyph: FluentIcons.FolderAdd20
            visible: root.controller.singleFolderSelected
            enabled: root.controller.singleFolderSelected
            height: visible ? implicitHeight : 0
            onTriggered: Qt.callLater(() => {
                if (root && root.controller)
                    root.controller.openSelectedFolderInNewTab();
            })
        }
        MenuRow {
            text: qsTr("Open in player")
            glyph: FluentIcons.Video20
            visible: root.controller.singleVideoSelected
            enabled: root.controller.singleVideoSelected
            height: visible ? implicitHeight : 0
            onTriggered: Qt.callLater(() => {
                if (root && root.controller)
                    root.controller.activateCurrent();
            })
        }
        MenuRow {
            text: qsTr("Open only selected")
            glyph: FluentIcons.OpenOnlySelected20
            visible: !root.controller.onlyVideosSelected
            enabled: folderMenu.hasSelection && !root.controller.onlyVideosSelected
            height: visible ? implicitHeight : 0
            onTriggered: Qt.callLater(() => {
                if (root && root.controller)
                    root.controller.openSelected();
            })
        }
        MenuRow {
            text: qsTr("Add to Batch Converter")
            glyph: FluentIcons.BatchConvert20
            visible: !root.controller.onlyVideosSelected
            enabled: folderMenu.hasSelection && !root.controller.onlyVideosSelected
            height: visible ? implicitHeight : 0
            onTriggered: root.controller.requestAddToBatch()
        }
        MenuSeparator {}
        MenuRow {
            text: qsTr("Add folder")
            glyph: FluentIcons.FolderAdd20
            shortcutText: ShortcutText.of(Actions.shortcutFor("createDirectory"))
            onTriggered: Actions.invoke("createDirectory")
        }
        MenuRow {
            text: qsTr("Show in folder")
            glyph: FluentIcons.ShowInFolder20
            shortcutText: ShortcutText.of(Actions.shortcutFor("showInDirectory"))
            enabled: folderMenu.hasSelection
            onTriggered: Actions.invoke("showInDirectory")
        }
        MenuRow {
            text: qsTr("Rename")
            glyph: FluentIcons.Rename20
            enabled: folderMenu.hasSelection
            onTriggered: Actions.invoke("renameFile")
        }
        MenuSeparator {}
        MenuRow {
            text: root.controller.undoTrashCount > 1
                  ? qsTr("Undo delete (%1)").arg(root.controller.undoTrashCount)
                  : qsTr("Undo delete")
            glyph: FluentIcons.ArrowUndo20
            shortcutText: ShortcutText.of(Actions.shortcutFor("undoTrash"))
            visible: root.controller.canUndoTrash
            enabled: root.controller.canUndoTrash
            height: visible ? implicitHeight : 0
            onTriggered: Actions.invoke("undoTrash")
        }
        MenuRow {
            text: qsTr("Move to trash")
            glyph: FluentIcons.Delete20
            glyphColor: Theme.tokens.trash
            labelColor: Theme.tokens.trash
            enabled: folderMenu.hasSelection
            onTriggered: Actions.invoke("moveToTrash")
        }
        MenuRow {
            text: qsTr("Delete permanently")
            glyph: FluentIcons.Dismiss20
            glyphColor: Theme.tokens.danger
            labelColor: Theme.tokens.danger
            enabled: folderMenu.hasSelection
            onTriggered: Actions.invoke("removeFile")
        }
    }

    component MenuRow: MenuItem {
        hasGlyph: true
        shortcutText: ""
    }
}
