pragma ComponentBehavior: Bound

import QtQuick
import wynpix.bridges
import wynpix.style

// Full-window modal grid of page thumbnails for multi-page documents and
// archives. Minimalistic wynpix presentation with no per-cell text captions:
// current page is highlighted, arrow keys navigate the grid, Enter / click
// activates the page, Esc / toggle shortcut or clicking empty space closes the
// overview. All other keys and pointer events are consumed so nothing leaks to
// the viewer.
FocusScope {
    id: root

    required property PageOverviewController controller

    readonly property int targetCellSize: 216
    readonly property int gridMargin: 16
    readonly property int cellPadding: 4
    readonly property int imageInset: 6
    readonly property int frameWidth: 2
    readonly property int statusIconSize: 48
    readonly property int scrollDebounceMs: 50
    readonly property int wheelLineHeight: 24
    readonly property real wheelStepDivisor: 120.0
    readonly property int wheelScrollDurationMs: 160
    readonly property real backdropOpacity: 0.94

    property bool pendingInitialScroll: false
    property real wheelTargetY: 0

    function scrollByWheel(angleDeltaY: real, pixelDeltaY: real): void {
        const minY = grid.originY - grid.topMargin;
        const maxY = Math.max(
            minY,
            grid.originY + grid.contentHeight + grid.bottomMargin - grid.height);
        if (maxY <= minY)
            return;

        if (pixelDeltaY !== 0) {
            wheelScrollAnimation.stop();
            grid.contentY = Math.max(minY, Math.min(maxY, grid.contentY - pixelDeltaY));
            return;
        }
        if (angleDeltaY === 0)
            return;

        const base = wheelScrollAnimation.running ? wheelTargetY : grid.contentY;
        const step = Qt.styleHints.wheelScrollLines * root.wheelLineHeight;
        const delta = -(angleDeltaY / root.wheelStepDivisor) * step;
        const target = Math.max(minY, Math.min(maxY, base + delta));
        wheelTargetY = target;
        wheelScrollAnimation.to = target;
        wheelScrollAnimation.restart();
    }

    function syncToCurrentPage(): void {
        if (!controller.open || grid.count <= 0)
            return;
        if (grid.width <= 0 || grid.height <= 0) {
            pendingInitialScroll = true;
            return;
        }
        pendingInitialScroll = false;
        wheelScrollAnimation.stop();
        const target = Math.max(0, Math.min(controller.currentPageIndex, grid.count - 1));
        grid.currentIndex = target;
        grid.positionViewAtIndex(target, GridView.Center);
        updateVisibleRange();
        root.forceActiveFocus();
    }

    function updateVisibleRange(): void {
        if (!controller.open || grid.count <= 0 || grid.height <= 0 || grid.cellHeight <= 0)
            return;
        const cols = Math.max(1, grid.columns);
        const firstRow = Math.max(0, Math.floor((grid.contentY - grid.originY) / grid.cellHeight));
        const lastRow = Math.max(
            firstRow,
            Math.floor((grid.contentY - grid.originY + grid.height) / grid.cellHeight));
        const first = Math.min(grid.count - 1, firstRow * cols);
        const last = Math.min(grid.count - 1, (lastRow + 1) * cols - 1);
        controller.gridModel.requestVisibleRange(first, last);
    }

    function moveSelection(delta: int): void {
        if (grid.count <= 0)
            return;
        const current = grid.currentIndex >= 0 ? grid.currentIndex : 0;
        const next = Math.max(0, Math.min(grid.count - 1, current + delta));
        if (next === grid.currentIndex)
            return;
        wheelScrollAnimation.stop();
        grid.currentIndex = next;
        grid.positionViewAtIndex(next, GridView.Contain);
        visibleRangeTimer.restart();
    }

    visible: controller.open
    focus: controller.open

    onVisibleChanged: {
        if (visible) {
            Qt.callLater(syncToCurrentPage);
        } else {
            visibleRangeTimer.stop();
            wheelScrollAnimation.stop();
        }
    }

    Component.onCompleted: {
        if (controller.open)
            Qt.callLater(syncToCurrentPage);
    }

    Connections {
        target: root.controller

        function onOpenChanged(): void {
            if (root.controller.open) {
                Qt.callLater(root.syncToCurrentPage);
            } else {
                visibleRangeTimer.stop();
                wheelScrollAnimation.stop();
            }
        }
    }

    // Intercept all keyboard input while open so viewer actions (Left/Right,
    // Delete, Space, etc.) cannot fire on the underlying image.
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape
            || Actions.matchesShortcut("togglePageOverview", event)) {
            root.controller.closeOverview();
            event.accepted = true;
            return;
        }
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            const target = grid.currentIndex >= 0
                ? grid.currentIndex
                : root.controller.currentPageIndex;
            root.controller.activatePage(target);
            event.accepted = true;
            return;
        }
        if (event.key === Qt.Key_Left) {
            root.moveSelection(-1);
        } else if (event.key === Qt.Key_Right) {
            root.moveSelection(1);
        } else if (event.key === Qt.Key_Up) {
            root.moveSelection(-grid.columns);
        } else if (event.key === Qt.Key_Down) {
            root.moveSelection(grid.columns);
        } else if (event.key === Qt.Key_Home) {
            root.moveSelection(-grid.count);
        } else if (event.key === Qt.Key_End) {
            root.moveSelection(grid.count);
        } else if (event.key === Qt.Key_PageUp) {
            const rows = Math.max(1, Math.floor(grid.height / Math.max(1, grid.cellHeight)));
            root.moveSelection(-grid.columns * rows);
        } else if (event.key === Qt.Key_PageDown) {
            const rows = Math.max(1, Math.floor(grid.height / Math.max(1, grid.cellHeight)));
            root.moveSelection(grid.columns * rows);
        }
        event.accepted = true;
    }

    Timer {
        id: visibleRangeTimer

        interval: root.scrollDebounceMs
        repeat: false
        onTriggered: root.updateVisibleRange()
    }

    NumberAnimation {
        id: wheelScrollAnimation

        target: grid
        property: "contentY"
        duration: root.wheelScrollDurationMs
        easing.type: Easing.OutCubic
    }

    Rectangle {
        anchors.fill: parent
        color: Color.transparent(Theme.tokens.surfaceView, root.backdropOpacity)
    }

    // Handle wheel scrolling for the non-interactive grid and close on left or
    // right click anywhere outside thumbnail cards; consume all other events.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onPressed: mouse => mouse.accepted = true
        onClicked: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.controller.closeOverview();
                return;
            }
            if (mouse.button === Qt.LeftButton) {
                const gx = mouse.x - grid.x;
                const gy = mouse.y - grid.y;
                const insideGrid = gx >= 0 && gx < grid.width && gy >= 0 && gy < grid.height;
                if (!insideGrid || grid.indexAt(gx + grid.contentX, gy + grid.contentY) === -1)
                    root.controller.closeOverview();
            }
        }
        onWheel: wheel => {
            root.scrollByWheel(wheel.angleDelta.y, wheel.pixelDelta.y);
            wheel.accepted = true;
        }
    }

    GridView {
        id: grid

        readonly property int columns: Math.max(1, Math.floor(width / root.targetCellSize))

        anchors.fill: parent
        anchors.margins: root.gridMargin
        clip: true
        interactive: false
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth
        model: root.controller.gridModel

        ScrollBar.vertical: ScrollBar {
            id: verticalScrollBar

            onPressedChanged: {
                if (verticalScrollBar.pressed)
                    wheelScrollAnimation.stop();
            }
        }

        onContentYChanged: visibleRangeTimer.restart()
        onWidthChanged: {
            if (root.pendingInitialScroll)
                Qt.callLater(root.syncToCurrentPage);
            else
                visibleRangeTimer.restart();
        }
        onHeightChanged: {
            if (root.pendingInitialScroll)
                Qt.callLater(root.syncToCurrentPage);
            else
                visibleRangeTimer.restart();
        }

        delegate: Item {
            id: cell

            required property int index
            required property int pageIndex
            required property int state
            required property string thumbnailUrl
            required property real aspectRatio

            readonly property bool isCurrentPage: cell.index === root.controller.currentPageIndex
            readonly property bool isCursorItem: cell.GridView.isCurrentItem
            readonly property bool isHighlighted: cell.isCursorItem || cell.isCurrentPage
            readonly property bool isReady: cell.state === PageGridModel.Ready
            readonly property bool isFailed: cell.state === PageGridModel.Failed

            width: grid.cellWidth
            height: grid.cellHeight

            GridView.onPooled: visible = false
            GridView.onReused: visible = true

            Rectangle {
                id: card

                anchors.fill: parent
                anchors.margins: root.cellPadding
                radius: StyleConstants.surfaceRadius
                color: cell.isHighlighted ? Theme.tokens.accentTint
                     : cellMouse.containsMouse ? Theme.tokens.surfaceViewRaised
                     : "transparent"
                border.width: cell.isHighlighted ? root.frameWidth : 0
                border.color: cell.isCursorItem ? Theme.tokens.accentFrame
                            : cell.isCurrentPage ? Theme.tokens.strokeStrong
                            : "transparent"
            }

            Image {
                id: thumbImage

                anchors.fill: card
                anchors.margins: root.imageInset
                asynchronous: true
                cache: false
                fillMode: Image.PreserveAspectFit
                smooth: true
                source: cell.isReady ? cell.thumbnailUrl : ""
                visible: cell.isReady && status === Image.Ready
                onStatusChanged: {
                    if (status === Image.Error && cell.isReady)
                        visibleRangeTimer.restart();
                }
            }

            IconGlyph {
                anchors.centerIn: card
                visible: !thumbImage.visible
                icon: cell.isFailed ? FluentIcons.ClockDismiss24 : FluentIcons.Clock24
                size: root.statusIconSize
                color: cell.isHighlighted ? Theme.tokens.accent : Theme.tokens.surfaceChromeRaised
            }

            MouseArea {
                id: cellMouse

                anchors.fill: card
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    if (mouse.button === Qt.LeftButton)
                        root.controller.activatePage(cell.index);
                    else if (mouse.button === Qt.RightButton)
                        root.controller.closeOverview();
                }
            }
        }
    }
}
