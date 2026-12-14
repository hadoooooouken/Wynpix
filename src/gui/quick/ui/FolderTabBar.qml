pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.style

// Single-row horizontal folder tab bar shown at the top of FolderView.
// Handles tab switching, middle-click closing, horizontal overflow scrolling,
// searchable all-tabs dropdown, drag-to-reorder, context menu, and Qt Quick
// accessibility without creating multiple FolderView instances.
Rectangle {
    id: root

    required property TabManager tabManager
    property Item returnFocusTarget: null

    readonly property int barHeight: 34
    readonly property int tabVerticalPadding: 3
    readonly property int tabHeight: barHeight - tabVerticalPadding * 2
    readonly property int minTabWidth: 116
    readonly property int maxTabWidth: 220
    readonly property int tabSpacing: 2
    readonly property int closeButtonSize: 18
    readonly property int actionButtonSize: 26
    readonly property int tabHorizontalPadding: 8
    readonly property int tabContentSpacing: 6
    readonly property int accentIndicatorHeight: 2
    readonly property int accentIndicatorInset: 6
    readonly property int separatorWidth: 1
    readonly property int separatorVerticalInset: 7
    readonly property int buttonSpacing: 2
    readonly property int stripWheelStepPx: 96
    readonly property int autoScrollEdgePx: 32
    readonly property int autoScrollMinStepPx: 4
    readonly property int autoScrollMaxStepPx: 12
    readonly property int autoScrollIntervalMs: 16
    readonly property int reorderAnimationDurationMs: 120
    readonly property int allTabsPopupWidth: 320
    readonly property int allTabsPopupMaxHeight: 360
    readonly property int allTabsRowHeight: 42
    readonly property int allTabsRowHorizontalPadding: 8
    readonly property int errorBadgeSize: 14

    readonly property int tabCount: tabManager ? tabManager.count : 0
    readonly property int activeIndex: tabManager ? tabManager.activeIndex : -1
    readonly property real outerMargins: StyleConstants.topBarLeftMargin + StyleConstants.topBarRightMargin
    readonly property real baseReservedWidth: outerMargins + actionButtonSize * 2 + buttonSpacing * 3
    readonly property real availableStripNoScroll: Math.max(0, root.width - baseReservedWidth)
    readonly property bool overflowing: tabCount > 0
                                        && (tabCount * (minTabWidth + tabSpacing)) > availableStripNoScroll
    readonly property real stripWidth: overflowing
                                       ? Math.max(0, availableStripNoScroll - (actionButtonSize + buttonSpacing) * 2)
                                       : Math.min(availableStripNoScroll, tabCount * (maxTabWidth + tabSpacing))
    readonly property real tabWidth: overflowing
                                     ? minTabWidth
                                     : (tabCount > 0
                                        ? Math.max(minTabWidth, Math.min(maxTabWidth, Math.floor((availableStripNoScroll - tabCount * tabSpacing) / tabCount)))
                                        : minTabWidth)

    // Drag-to-reorder state (kept in tabList viewport coordinates).
    property bool dragging: false
    property int dragSourceIndex: -1
    property int dragTargetIndex: -1
    property string dragTitle: ""
    property bool dragIsActive: false
    property bool dragHasError: false
    property real dragVisualX: 0
    property real dragPointerXInList: 0
    property real dragGrabOffsetX: 0
    property bool dragCanceledByEscape: false

    // Context menu target tab index.
    property int contextMenuTabIndex: -1
    property point contextMenuPosition
    property bool contextMenuCreated: false

    function clampContentX(value: real): real {
        const maxX = Math.max(0, tabList.contentWidth - tabList.width);
        return Math.max(0, Math.min(maxX, value));
    }

    function scrollByDelta(deltaX: real): void {
        tabList.contentX = clampContentX(tabList.contentX + deltaX);
    }

    function ensureTabVisible(index: int): void {
        if (index >= 0 && index < tabList.count)
            tabList.positionViewAtIndex(index, ListView.Contain);
    }

    function computeDragTarget(pointerXInList: real): int {
        if (tabCount <= 0)
            return -1;
        const step = tabWidth + tabSpacing;
        if (step <= 0)
            return 0;
        const centerContentX = tabList.contentX + pointerXInList - dragGrabOffsetX + tabWidth / 2;
        return Math.max(0, Math.min(tabCount - 1, Math.floor(centerContentX / step)));
    }

    function beginDrag(index: int, tabId: var, title: string, isActive: bool, hasError: bool,
                       pointerXInList: real, grabOffsetX: real): void {
        dragCanceledByEscape = false;
        dragging = true;
        dragSourceIndex = index;
        dragTargetIndex = index;
        dragTitle = title;
        dragIsActive = isActive;
        dragHasError = hasError;
        dragGrabOffsetX = grabOffsetX;
        updateDragPosition(pointerXInList);
        dragScope.forceActiveFocus(Qt.MouseFocusReason);
    }

    function updateDragPosition(pointerXInList: real): void {
        dragPointerXInList = pointerXInList;
        const maxVisualX = Math.max(0, tabList.width - tabWidth);
        dragVisualX = Math.max(0, Math.min(maxVisualX, pointerXInList - dragGrabOffsetX));
        dragTargetIndex = computeDragTarget(pointerXInList);
    }

    function cancelDrag(): void {
        if (!dragging)
            return;
        dragCanceledByEscape = true;
        dragging = false;
        dragSourceIndex = -1;
        dragTargetIndex = -1;
        dragTitle = "";
        if (returnFocusTarget)
            returnFocusTarget.forceActiveFocus(Qt.OtherFocusReason);
    }

    function commitDrag(): void {
        if (!dragging)
            return;
        const from = dragSourceIndex;
        const to = dragTargetIndex;
        dragging = false;
        dragSourceIndex = -1;
        dragTargetIndex = -1;
        dragTitle = "";
        if (from >= 0 && to >= 0 && from !== to && tabManager)
            tabManager.moveTab(from, to);
        if (returnFocusTarget)
            returnFocusTarget.forceActiveFocus(Qt.OtherFocusReason);
    }

    function openContextMenu(index: int, sourceItem: Item, pos: point): void {
        contextMenuTabIndex = index;
        contextMenuPosition = sourceItem.mapToItem(root, pos.x, pos.y);
        const menu = tabContextMenuLoader.item as TabContextMenu;
        if (menu)
            menu.popup(root, contextMenuPosition);
        else
            contextMenuCreated = true;
    }

    implicitHeight: barHeight
    height: visible ? barHeight : 0
    color: Theme.tokens.surfaceBar
    clip: true

    Accessible.role: Accessible.PageTabList
    Accessible.name: qsTr("Folder tabs")

    Connections {
        target: root.tabManager

        function onScrollToTabRequested(index: int) {
            Qt.callLater(() => root.ensureTabVisible(index));
        }

        function onActiveIndexChanged() {
            Qt.callLater(() => root.ensureTabVisible(root.activeIndex));
        }
    }

    Timer {
        id: autoScrollTimer

        interval: root.autoScrollIntervalMs
        repeat: true
        running: root.dragging && root.overflowing
        onTriggered: {
            const x = root.dragPointerXInList;
            const maxX = Math.max(0, tabList.contentWidth - tabList.width);
            if (x < root.autoScrollEdgePx && tabList.contentX > 0) {
                const ratio = Math.max(0, Math.min(1, (root.autoScrollEdgePx - x) / root.autoScrollEdgePx));
                const step = root.autoScrollMinStepPx + ratio * (root.autoScrollMaxStepPx - root.autoScrollMinStepPx);
                tabList.contentX = Math.max(0, tabList.contentX - step);
                root.dragTargetIndex = root.computeDragTarget(x);
            } else if (x > tabList.width - root.autoScrollEdgePx && tabList.contentX < maxX) {
                const dist = x - (tabList.width - root.autoScrollEdgePx);
                const ratio = Math.max(0, Math.min(1, dist / root.autoScrollEdgePx));
                const step = root.autoScrollMinStepPx + ratio * (root.autoScrollMaxStepPx - root.autoScrollMinStepPx);
                tabList.contentX = Math.min(maxX, tabList.contentX + step);
                root.dragTargetIndex = root.computeDragTarget(x);
            }
        }
    }

    FocusScope {
        id: dragScope

        anchors.fill: parent
        Keys.onEscapePressed: event => {
            if (root.dragging) {
                root.cancelDrag();
                event.accepted = true;
            }
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: StyleConstants.topBarLeftMargin
            anchors.rightMargin: StyleConstants.topBarRightMargin
            spacing: root.buttonSpacing

            BarIconButton {
                id: scrollLeftButton

                visible: root.overflowing
                enabled: root.overflowing && tabList.contentX > 0.5
                glyph: FluentIcons.ChevronDown12
                glyphSize: StyleConstants.chevronSize
                glyphRotation: StyleConstants.quarterTurn
                toolTip: qsTr("Scroll tabs left")
                accessibleName: qsTr("Scroll tabs left")
                onClicked: root.scrollByDelta(-root.stripWidth * 0.6)
            }

            Item {
                id: stripContainer

                Layout.preferredWidth: root.stripWidth
                Layout.fillWidth: root.overflowing
                Layout.fillHeight: true
                clip: true

                ListView {
                    id: tabList

                    anchors.fill: parent
                    anchors.topMargin: root.tabVerticalPadding
                    anchors.bottomMargin: root.tabVerticalPadding
                    orientation: ListView.Horizontal
                    spacing: root.tabSpacing
                    interactive: false
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    model: root.tabManager ? root.tabManager.tabs : null

                    delegate: FocusScope {
                        id: tabDelegate

                        required property int index
                        required property var tabId
                        required property string path
                        required property string title
                        required property string fullName
                        required property string tooltip
                        required property bool isActive
                        required property bool hasError
                        required property string errorMessage

                        readonly property bool isDraggedItem: root.dragging && root.dragSourceIndex === index
                        readonly property real reorderShift: {
                            if (!root.dragging || root.dragSourceIndex < 0 || root.dragTargetIndex < 0)
                                return 0;
                            const step = root.tabWidth + root.tabSpacing;
                            if (root.dragSourceIndex < root.dragTargetIndex) {
                                if (index > root.dragSourceIndex && index <= root.dragTargetIndex)
                                    return -step;
                            } else if (root.dragSourceIndex > root.dragTargetIndex) {
                                if (index >= root.dragTargetIndex && index < root.dragSourceIndex)
                                    return step;
                            }
                            return 0;
                        }

                        property real animatedShift: reorderShift

                        Behavior on animatedShift {
                            enabled: root.dragging
                            NumberAnimation {
                                duration: root.reorderAnimationDurationMs
                                easing.type: Easing.OutCubic
                            }
                        }

                        width: root.tabWidth
                        height: root.tabHeight
                        opacity: isDraggedItem ? 0.0 : 1.0
                        activeFocusOnTab: true

                        Accessible.role: Accessible.PageTab
                        Accessible.name: tabDelegate.title
                        Accessible.selected: tabDelegate.isActive

                        Keys.onLeftPressed: event => {
                            const prevIndex = tabDelegate.index - 1;
                            if (prevIndex >= 0) {
                                root.ensureTabVisible(prevIndex);
                                const item = tabList.itemAtIndex(prevIndex);
                                if (item)
                                    item.forceActiveFocus(Qt.BacktabFocusReason);
                                event.accepted = true;
                            }
                        }
                        Keys.onRightPressed: event => {
                            const nextIndex = tabDelegate.index + 1;
                            if (nextIndex < tabList.count) {
                                root.ensureTabVisible(nextIndex);
                                const item = tabList.itemAtIndex(nextIndex);
                                if (item)
                                    item.forceActiveFocus(Qt.TabFocusReason);
                                event.accepted = true;
                            }
                        }
                        Keys.onReturnPressed: event => {
                            if (root.tabManager)
                                root.tabManager.activateTab(tabDelegate.index);
                            event.accepted = true;
                        }
                        Keys.onSpacePressed: event => {
                            if (root.tabManager)
                                root.tabManager.activateTab(tabDelegate.index);
                            event.accepted = true;
                        }

                        Item {
                            id: tabSlideContainer

                            x: tabDelegate.animatedShift
                            y: 0
                            width: parent.width
                            height: parent.height

                            TabVisual {
                                anchors.fill: parent
                                title: tabDelegate.title
                                isActive: tabDelegate.isActive
                                hasError: tabDelegate.hasError
                                hovered: tabMouseArea.containsMouse || closeButton.hovered
                                pressed: tabMouseArea.pressed
                                keyboardFocused: tabDelegate.activeFocus
                            }

                            // Subtle divider on the right edge of inactive tabs.
                            Rectangle {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                width: root.separatorWidth
                                height: Math.max(0, parent.height - root.separatorVerticalInset * 2)
                                visible: !tabDelegate.isActive
                                         && !tabMouseArea.containsMouse
                                         && tabDelegate.index < root.tabCount - 1
                                         && (tabDelegate.index + 1) !== root.activeIndex
                                color: Theme.tokens.strokeSubtle
                            }

                            MouseArea {
                                id: tabMouseArea

                                property real pressXInList: 0
                                property real grabOffsetX: 0
                                property bool trackingDrag: false

                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton

                                onPressed: mouse => {
                                    if (mouse.button === Qt.MiddleButton) {
                                        mouse.accepted = true;
                                        if (root.tabManager)
                                            root.tabManager.closeTab(tabDelegate.index);
                                        return;
                                    }
                                    if (mouse.button === Qt.RightButton) {
                                        mouse.accepted = true;
                                        root.openContextMenu(tabDelegate.index, tabMouseArea,
                                                             Qt.point(mouse.x, mouse.y));
                                        return;
                                    }
                                    if (mouse.button === Qt.LeftButton) {
                                        root.dragCanceledByEscape = false;
                                        const ptInList = tabMouseArea.mapToItem(tabList, mouse.x, mouse.y);
                                        pressXInList = ptInList.x;
                                        grabOffsetX = mouse.x;
                                        trackingDrag = true;
                                    }
                                }

                                onPositionChanged: mouse => {
                                    if (!trackingDrag || root.dragCanceledByEscape || !(mouse.buttons & Qt.LeftButton))
                                        return;
                                    const ptInList = tabMouseArea.mapToItem(tabList, mouse.x, mouse.y);
                                    if (!root.dragging) {
                                        if (Math.abs(ptInList.x - pressXInList) >= Qt.styleHints.startDragDistance) {
                                            root.beginDrag(tabDelegate.index, tabDelegate.tabId,
                                                           tabDelegate.title, tabDelegate.isActive,
                                                           tabDelegate.hasError, ptInList.x, grabOffsetX);
                                        }
                                    } else {
                                        root.updateDragPosition(ptInList.x);
                                    }
                                }

                                onReleased: mouse => {
                                    if (mouse.button !== Qt.LeftButton)
                                        return;
                                    trackingDrag = false;
                                    if (root.dragCanceledByEscape) {
                                        root.dragCanceledByEscape = false;
                                        return;
                                    }
                                    if (root.dragging) {
                                        root.commitDrag();
                                    } else if (root.tabManager) {
                                        root.tabManager.activateTab(tabDelegate.index);
                                    }
                                }

                                onCanceled: {
                                    trackingDrag = false;
                                    if (root.dragging)
                                        root.cancelDrag();
                                }

                                onWheel: wheel => {
                                    const delta = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.angleDelta.x;
                                    if (delta !== 0) {
                                        root.scrollByDelta(delta > 0 ? -root.stripWheelStepPx : root.stripWheelStepPx);
                                        wheel.accepted = true;
                                    }
                                }
                            }

                            ToolTip {
                                visible: tabMouseArea.containsMouse && !closeButton.hovered && !root.dragging
                                         && tabDelegate.tooltip.length > 0
                                text: tabDelegate.tooltip
                            }

                            T.AbstractButton {
                                id: closeButton

                                anchors.right: parent.right
                                anchors.rightMargin: root.tabHorizontalPadding / 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: root.closeButtonSize
                                height: root.closeButtonSize
                                focusPolicy: Qt.NoFocus
                                hoverEnabled: true
                                onClicked: {
                                    if (root.tabManager)
                                        root.tabManager.closeTab(tabDelegate.index);
                                }

                                Accessible.role: Accessible.Button
                                Accessible.name: qsTr("Close tab")

                                ToolTip {
                                    visible: closeButton.hovered && !root.dragging
                                    text: qsTr("Close tab")
                                }

                                background: Rectangle {
                                    radius: StyleConstants.controlRadius
                                    color: closeButton.down ? Theme.tokens.fillPressed
                                         : closeButton.hovered ? Theme.tokens.fillHover
                                         : "transparent"
                                }

                                contentItem: IconGlyph {
                                    icon: FluentIcons.Dismiss12
                                    size: StyleConstants.chevronSize
                                    color: closeButton.hovered || tabDelegate.isActive
                                           ? Theme.tokens.textPrimary
                                           : Theme.tokens.textSecondary
                                }
                            }
                        }
                    }
                }

                // Target insertion line shown while dragging across tabs.
                Rectangle {
                    visible: root.dragging && root.dragTargetIndex >= 0
                    x: {
                        if (!root.dragging || root.dragTargetIndex < 0)
                            return 0;
                        const step = root.tabWidth + root.tabSpacing;
                        const slot = root.dragSourceIndex < root.dragTargetIndex
                                     ? (root.dragTargetIndex + 1) * step - root.tabSpacing
                                     : root.dragTargetIndex * step;
                        return Math.max(0, Math.min(tabList.width - root.accentIndicatorHeight,
                                                    slot - tabList.contentX));
                    }
                    y: root.tabVerticalPadding + 2
                    width: root.accentIndicatorHeight
                    height: root.tabHeight - 4
                    radius: 1
                    color: Theme.tokens.accent
                    z: 9
                }

                // Floating visual proxy of the dragged tab.
                TabVisual {
                    visible: root.dragging
                    x: root.dragVisualX
                    y: root.tabVerticalPadding
                    width: root.tabWidth
                    height: root.tabHeight
                    title: root.dragTitle
                    isActive: root.dragIsActive
                    hasError: root.dragHasError
                    hovered: true
                    pressed: true
                    keyboardFocused: false
                    z: 10
                }
            }

            BarIconButton {
                id: scrollRightButton

                visible: root.overflowing
                enabled: root.overflowing && (tabList.contentX < tabList.contentWidth - tabList.width - 0.5)
                glyph: FluentIcons.ChevronDown12
                glyphSize: StyleConstants.chevronSize
                glyphRotation: -StyleConstants.quarterTurn
                toolTip: qsTr("Scroll tabs right")
                accessibleName: qsTr("Scroll tabs right")
                onClicked: root.scrollByDelta(root.stripWidth * 0.6)
            }

            BarIconButton {
                id: newTabButton

                glyph: FluentIcons.Add16
                glyphSize: Theme.compactIconSize
                toolTip: qsTr("New tab")
                accessibleName: qsTr("New tab")
                onClicked: {
                    if (root.tabManager)
                        root.tabManager.createNewTab();
                }
            }

            Item {
                Layout.fillWidth: !root.overflowing
            }

            BarIconButton {
                id: allTabsButton

                glyph: FluentIcons.ChevronDown12
                glyphSize: StyleConstants.chevronSize
                toolTip: qsTr("All tabs")
                accessibleName: qsTr("All tabs")
                onClicked: {
                    if (allTabsPopup.opened)
                        allTabsPopup.close();
                    else
                        allTabsPopup.open();
                }
            }
        }
    }

    // Bottom divider separating the tab strip from the FolderView topBar.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: StyleConstants.separatorThickness
        color: Theme.tokens.strokeSubtle
    }

    // Floating all-tabs popup with live search over title and native path.
    T.Popup {
        id: allTabsPopup

        x: Math.max(StyleConstants.topBarLeftMargin,
                    allTabsButton.mapToItem(root, allTabsButton.width, 0).x - width)
        y: root.height + 2
        width: Math.min(root.allTabsPopupWidth, Math.max(220, root.width - StyleConstants.topBarRightMargin * 2))
        padding: StyleConstants.popupListPadding
        modal: false
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

        onOpened: {
            if (root.tabManager)
                root.tabManager.searchQuery = "";
            allTabsSearchField.forceActiveFocus(Qt.PopupFocusReason);
        }
        onClosed: {
            if (root.tabManager)
                root.tabManager.searchQuery = "";
        }

        background: PopupBackground {
            radius: Theme.metrics.contextMenuBorderRadius
        }

        contentItem: ColumnLayout {
            spacing: StyleConstants.dialogSpacing

            SearchField {
                id: allTabsSearchField

                function activateFirstMatchAndClose(): void {
                    if (root.tabManager && allTabsList.count > 0) {
                        root.tabManager.activateFirstFilteredTab();
                        allTabsPopup.close();
                    }
                }

                Layout.fillWidth: true
                placeholderText: qsTr("Search tabs")
                text: root.tabManager ? root.tabManager.searchQuery : ""
                onTextChanged: {
                    if (root.tabManager)
                        root.tabManager.searchQuery = text;
                }
                Keys.onReturnPressed: event => {
                    activateFirstMatchAndClose();
                    event.accepted = true;
                }
                Keys.onEnterPressed: event => {
                    activateFirstMatchAndClose();
                    event.accepted = true;
                }
                Keys.onEscapePressed: event => {
                    allTabsPopup.close();
                    event.accepted = true;
                }
            }

            ListView {
                id: allTabsList

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, root.allTabsPopupMaxHeight)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.tabManager ? root.tabManager.filteredTabs : null

                T.ScrollBar.vertical: ScrollBar {}

                delegate: Item {
                    id: popupRow

                    required property var tabId
                    required property string path
                    required property string title
                    required property bool isActive
                    required property bool hasError

                    width: ListView.view ? ListView.view.width : 0
                    height: root.allTabsRowHeight

                    RowBackground {
                        anchors.fill: parent
                        selected: popupRow.isActive
                        hovered: popupRowArea.containsMouse
                        pressed: popupRowArea.pressed
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.allTabsRowHorizontalPadding
                        anchors.rightMargin: root.allTabsRowHorizontalPadding
                        spacing: root.tabContentSpacing

                        IconGlyph {
                            visible: popupRow.hasError
                            icon: FluentIcons.ErrorCircle20
                            size: root.errorBadgeSize
                            color: Theme.tokens.statusError
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            Label {
                                Layout.fillWidth: true
                                text: popupRow.title
                                font: popupRow.isActive ? Theme.fonts.bodyStrong : Theme.fonts.body
                                color: Theme.tokens.textPrimary
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }

                            Label {
                                Layout.fillWidth: true
                                text: popupRow.path
                                font: Theme.fonts.caption
                                color: Theme.tokens.textSecondary
                                elide: Text.ElideMiddle
                                textFormat: Text.PlainText
                            }
                        }
                    }

                    MouseArea {
                        id: popupRowArea

                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            if (root.tabManager)
                                root.tabManager.activateTabById(popupRow.tabId);
                            allTabsPopup.close();
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.margins: StyleConstants.dialogSpacing
                visible: allTabsList.count === 0
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No matching tabs")
                color: Theme.tokens.textSecondary
            }
        }
    }

    Loader {
        id: tabContextMenuLoader

        active: root.contextMenuCreated
        sourceComponent: TabContextMenu {}
        onLoaded: (item as TabContextMenu).popup(root, root.contextMenuPosition)
    }

    component TabContextMenu: Menu {
        id: tabMenu

        popupType: T.Popup.Item
        width: Theme.metrics.contextMenuWidth

        MenuItem {
            hasGlyph: true
            glyph: FluentIcons.Dismiss16
            text: qsTr("Close")
            onTriggered: {
                if (root.tabManager)
                    root.tabManager.closeTab(root.contextMenuTabIndex);
            }
        }
        MenuItem {
            hasGlyph: true
            glyph: FluentIcons.Dismiss20
            text: qsTr("Close other tabs")
            enabled: root.tabCount > 1
            onTriggered: {
                if (root.tabManager)
                    root.tabManager.closeOtherTabs(root.contextMenuTabIndex);
            }
        }
        MenuItem {
            hasGlyph: true
            glyph: FluentIcons.Dismiss20
            text: qsTr("Close tabs to the right")
            enabled: root.contextMenuTabIndex >= 0 && root.contextMenuTabIndex < root.tabCount - 1
            onTriggered: {
                if (root.tabManager)
                    root.tabManager.closeTabsToRight(root.contextMenuTabIndex);
            }
        }
        MenuSeparator {}
        MenuItem {
            hasGlyph: true
            glyph: FluentIcons.CopyAdd20
            text: qsTr("Duplicate tab")
            onTriggered: {
                if (root.tabManager)
                    root.tabManager.duplicateTab(root.contextMenuTabIndex);
            }
        }
        MenuItem {
            hasGlyph: true
            glyph: FluentIcons.Copy20
            text: qsTr("Copy folder path")
            onTriggered: {
                if (root.tabManager)
                    root.tabManager.copyTabPath(root.contextMenuTabIndex);
            }
        }
    }

    component TabVisual: Item {
        id: tabVisual

        required property string title
        required property bool isActive
        required property bool hasError
        required property bool hovered
        required property bool pressed
        required property bool keyboardFocused

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.controlRadius
            color: tabVisual.pressed ? Theme.tokens.fillPressed
                 : tabVisual.isActive ? Theme.tokens.rowSelected
                 : tabVisual.hovered ? Theme.tokens.fillHover
                 : "transparent"
            border.width: tabVisual.keyboardFocused ? StyleConstants.fieldBorderWidth : 0
            border.color: Theme.tokens.accent
        }

        // Calm 2 px accent underline on the active tab.
        Rectangle {
            visible: tabVisual.isActive
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: root.accentIndicatorInset
            anchors.rightMargin: root.accentIndicatorInset
            height: root.accentIndicatorHeight
            radius: 1
            color: Theme.tokens.accent
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: root.tabHorizontalPadding
            anchors.rightMargin: root.closeButtonSize + root.tabHorizontalPadding
            spacing: root.tabContentSpacing

            IconGlyph {
                visible: tabVisual.hasError
                icon: FluentIcons.ErrorCircle20
                size: root.errorBadgeSize
                color: Theme.tokens.statusError
            }

            Label {
                Layout.fillWidth: true
                text: tabVisual.title
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: tabVisual.isActive || tabVisual.hovered
                       ? Theme.tokens.textPrimary
                       : Theme.tokens.textSecondary
            }
        }
    }

    component BarIconButton: T.AbstractButton {
        id: barButton

        required property int glyph
        property int glyphSize: Theme.compactIconSize
        property real glyphRotation: 0
        property string toolTip
        property string accessibleName

        Layout.preferredWidth: root.actionButtonSize
        Layout.preferredHeight: root.actionButtonSize
        Layout.alignment: Qt.AlignVCenter
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        Accessible.role: Accessible.Button
        Accessible.name: accessibleName

        ToolTip {
            visible: barButton.hovered && text.length > 0
            text: barButton.toolTip
        }

        background: Rectangle {
            radius: StyleConstants.controlRadius
            color: !barButton.enabled ? "transparent"
                 : barButton.down ? Theme.tokens.fillPressed
                 : barButton.hovered ? Theme.tokens.fillHover
                 : "transparent"
        }

        contentItem: IconGlyph {
            icon: barButton.glyph
            size: barButton.glyphSize
            rotation: barButton.glyphRotation
            opacity: barButton.enabled ? 1.0 : StyleConstants.disabledOpacity
            color: Theme.tokens.iconDefault
        }
    }
}
