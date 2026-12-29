pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.render
import wynpix.style

// The folder view (FolderView in the widget UI): the top bar with the path,
// the selection count and batch conversion, the grid size slider, the
// folder and file sorting, the format and name filters and the window
// buttons, wrapping onto more rows when the width is short; below it the
// places panel and the thumbnail grid behind a splitter. FolderViewController holds the state and the rules; this file
// lays the parts out. Its strings keep the widget view's translation
// context.
FocusScope {
    id: root

    required property FolderViewController controller

    readonly property FolderGridController gridController: controller.grid
    readonly property FolderPeekController peekController: controller.peek
    readonly property TabManager tabManager: controller.tabManager
    readonly property bool hasTabError: tabManager !== null && tabManager.activeTabHasError
    readonly property int peekOverlayMargin: 28
    readonly property int peekCardBorderWidth: 1
    readonly property int errorOverlayIconSize: 32
    readonly property int errorOverlaySpacing: 12
    readonly property int errorOverlayPadding: 24
    readonly property int errorMaxTextWidth: 520
    readonly property int errorButtonSpacing: 8

    // FolderView::setupUi() sizes.
    readonly property int placesButtonWidth: 40
    readonly property int upButtonWidth: 34
    readonly property int topBarRightMargin: StyleConstants.topBarRightMargin
    readonly property int controlMarginV: StyleConstants.toolButtonVerticalInset
    readonly property int controlMarginH: 2
    // Compact square size for the right-side action buttons, matching their
    // height in the top bar (30 px at default metrics, like ControlsOverlay).
    readonly property int compactButtonSize: Theme.metrics.topPanelHeight - 2 * controlMarginV
    readonly property real minimizeGlyphOffset: 0.5
    readonly property int placesButtonLeftMargin: StyleConstants.topBarLeftMargin
    readonly property int pathTextRightPadding: 9
    readonly property int pathBarMinimumWidth: 80
    readonly property int pathBarSpacing: 12
    readonly property int selectionCountMargin: 8
    readonly property int batchButtonMargin: 8
    readonly property int batchIconGap: 14
    readonly property int batchTextPadding: 8
    readonly property int batchIconPadding: 38
    readonly property int gridSizeLabelMargin: 6
    readonly property int sliderWidth: 110
    readonly property int sliderSpacing: 3
    readonly property int comboSpacing: 4
    readonly property int nameFilterWidth: 163
    readonly property int nameFilterSpacing: 8
    readonly property int fieldBorderWidth: 2
    readonly property int buttonBorderWidth: 1
    readonly property int contentsBorderWidth: 1

    // Single fullscreen window-control cluster anchored at (top: 0, right: 0)
    // of FolderView. It overlays FolderTabBar when visible, or the raised
    // FolderView top bar otherwise, and only the active top strip reserves
    // space on its right edge (including the compactButtonSize separator gap
    // in single-tab mode, matching the previous top-bar layout).
    readonly property int windowControlsWidth: compactButtonSize * 3 + topBarRightMargin
    readonly property int windowControlsTopBarGap: compactButtonSize
    readonly property real windowControlsHeight: tabBar.visible
                                                 ? tabBar.height : Theme.metrics.topPanelHeight
    readonly property real topBarTrailingReservedWidth: (root.controller.fullscreen && !tabBar.visible)
                                                        ? (windowControlsWidth + windowControlsTopBarGap) : 0

    // The width the top bar groups share (see topBarFlow). The path bar may
    // shrink to its minimum before the groups wrap; the other groups keep
    // their natural widths.
    readonly property real topBarWidth: Math.max(0, width - topBarTrailingReservedWidth)
    readonly property real topBarWrappedWidth: Math.max(
        0, topBarWidth - (topBarTrailingReservedWidth > 0 ? 0 : topBarRightMargin))
    readonly property int navigationMinimumWidth: placesButtonLeftMargin + placesButtonWidth
                                                  + controlMarginH + controlMarginH
                                                  + pathBarMinimumWidth + controlMarginH
    // Guard against floating-point rounding wrapping Flow onto a second row
    // while keeping the rightmost button covering x = root.width - 1.
    readonly property real flowWrapEpsilon: 0.01
    readonly property real topBarTailWidth: Math.ceil(selectionGroup.implicitWidth
                                                      + sortingGroup.implicitWidth
                                                      + filterGroup.implicitWidth)
    readonly property real topBarTailActualWidth: selectionGroup.width
                                                  + sortingGroup.width
                                                  + filterGroup.width
    readonly property real navigationSingleRowWidth: topBarWidth - topBarTailWidth - pathBarSpacing
    readonly property bool topBarSingleRow: navigationSingleRowWidth >= navigationMinimumWidth

    readonly property list<string> sortingNames: [
        qsTr("A - Z"), qsTr("Z - A"), qsTr("Size"), qsTr("Size (desc)"), qsTr("Oldest"),
        qsTr("Newest")
    ]

    // The width is reported once the view is complete: while an
    // asynchronous Loader incubates it, it has the size the Loader had when
    // the incubation started, and the readiness must not follow that size.
    property bool viewCompleted: false
    property bool dropMenuCreated: false
    property point dropMenuPosition
    property bool pendingGridDrop: false
    property bool placesContextMenuCreated: false
    property point placesContextMenuPosition
    property string placesContextMenuPath
    property int placesContextMenuMode: FolderViewController.Tree

    function openPlacesContextMenu(path: string, mode: int, position: point): void {
        placesContextMenuPath = path;
        placesContextMenuMode = mode;
        placesContextMenuPosition = placesPanel.mapToItem(root, position.x, position.y);
        const menu = placesContextMenuLoader.item as FolderContextMenu;
        if (menu)
            menu.popup(root, placesContextMenuPosition);
        else
            placesContextMenuCreated = true;
    }

    function closePlacesContextMenu(): void {
        const menu = placesContextMenuLoader.item as FolderContextMenu;
        if (menu)
            menu.close();
    }

    function openDropMenu(sourceItem: Item, position: point, gridDrop: bool): void {
        pendingGridDrop = gridDrop;
        dropMenuPosition = sourceItem.mapToItem(root, position.x, position.y);
        const menu = dropMenuLoader.item as DropActionMenu;
        if (menu)
            menu.openAt(dropMenuPosition);
        else
            dropMenuCreated = true;
    }

    function completeDrop(action: int): void {
        if (pendingGridDrop)
            gridController.completePendingDrop(action);
        else
            controller.completePendingDrop(action);
    }

    function cancelDrop(): void {
        if (pendingGridDrop)
            gridController.cancelPendingDrop();
        else
            controller.cancelPendingDrop();
    }

    function closeDropMenu(): void {
        const menu = dropMenuLoader.item as DropActionMenu;
        if (menu)
            menu.close();
    }

    onWidthChanged: {
        if (viewCompleted)
            controller.setViewWidth(width);
    }
    Component.onCompleted: {
        viewCompleted = true;
        controller.setViewWidth(width);
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.tokens.surfaceView
    }

    FolderTabBar {
        id: tabBar

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        visible: root.tabManager !== null && root.tabManager.tabBarVisible
        trailingReservedWidth: (root.controller.fullscreen && visible) ? root.windowControlsWidth : 0
        tabManager: root.tabManager
        folderViewController: root.controller
        returnFocusTarget: folderGrid
    }

    Rectangle {
        id: topBar

        objectName: "topBar"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: tabBar.visible ? tabBar.bottom : parent.top
        height: topBarFlow.implicitHeight
        color: Theme.tokens.surfaceBar

        // The groups wrap onto new rows when they do not fit the width. On a
        // single row the spacer pushes every group but the first to the
        // right edge, as the one-row bar always laid them out.
        Flow {
            id: topBarFlow

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.rightMargin: root.topBarTrailingReservedWidth
            spacing: 0

            TopBarGroup {
                id: navigationGroup

                // On a single row the path bar gives up room to the other
                // groups; wrapped, the group is on a row of its own.
                width: root.topBarSingleRow ? Math.min(implicitWidth, root.navigationSingleRowWidth)
                                            : Math.min(implicitWidth, root.topBarWrappedWidth)

                TopBarButton {
                    Layout.preferredWidth: root.placesButtonWidth + leftInset
                    leftInset: root.placesButtonLeftMargin
                    glyph: FluentIcons.PanelLeft20
                    active: root.controller.placesPanelEnabled
                    toolTip: qsTr("Toggle side panel")
                    onPressed: Actions.invoke("togglePlacesPanel")
                }

                // Path bar: the up button and the directory. A layout item
                // without fillWidth keeps its preferred width, so the bar
                // must fill to shrink (elide the path) when the group is
                // narrower than its natural width.
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.leftMargin: root.controlMarginH
                    Layout.rightMargin: root.controlMarginH
                    Layout.minimumWidth: root.pathBarMinimumWidth
                    Layout.preferredWidth: root.upButtonWidth + pathText.implicitWidth

                    Rectangle {
                        anchors.fill: parent
                        anchors.topMargin: root.controlMarginV
                        anchors.bottomMargin: root.controlMarginV
                        radius: StyleConstants.controlRadius
                        color: Theme.tokens.fillRest
                    }

                    T.AbstractButton {
                        id: upButton

                        x: 0
                        y: 0
                        width: root.upButtonWidth
                        height: parent.height
                        topInset: root.controlMarginV
                        bottomInset: root.controlMarginV
                        topPadding: topInset
                        bottomPadding: bottomInset
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: true
                        onClicked: Actions.invoke("goUp")

                        ToolTip {
                            visible: upButton.hovered
                            text: qsTr("Go up")
                        }

                        background: Rectangle {
                            radius: StyleConstants.controlRadius
                            color: upButton.down ? Theme.tokens.fillPressed
                                 : upButton.hovered ? Theme.tokens.fillHover
                                 : "transparent"
                        }
                        contentItem: IconGlyph {
                            icon: FluentIcons.ChevronUp16
                            size: Theme.compactIconSize
                        }
                    }

                    Text {
                        id: pathText

                        x: upButton.width
                        y: root.controlMarginV
                        width: Math.max(0, parent.width - upButton.width)
                        height: Math.max(0, parent.height - 2 * root.controlMarginV)
                        rightPadding: root.pathTextRightPadding
                        text: root.controller.directoryPath
                        color: Theme.tokens.textSecondary
                        font: Theme.fonts.body
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter

                        HoverHandler {
                            cursorShape: Qt.IBeamCursor
                        }
                    }
                }
            }

            Item {
                id: topBarSpacer

                objectName: "topBarSpacer"
                width: Math.max(0, root.topBarSingleRow
                                   ? root.topBarWidth - navigationGroup.width - root.topBarTailActualWidth - root.flowWrapEpsilon
                                   : Math.floor(root.topBarWidth - navigationGroup.width))
                height: Theme.metrics.topPanelHeight

                WindowDragArea {
                    id: topBarDragArea

                    objectName: "topBarDragArea"
                    anchors.fill: parent
                    dragEnabled: root.controller !== null
                                 && topBarSpacer.width > 0
                                 && !tabBar.dragging
                    onDragStarted: globalPos => root.controller.requestWindowDragMove(globalPos)
                }
            }

            TopBarGroup {
                id: selectionGroup

                Label {
                    Layout.leftMargin: root.placesButtonLeftMargin
                    Layout.rightMargin: root.selectionCountMargin
                    visible: root.gridController.selectedImageCount > 0
                    text: root.gridController.selectedImageCount === 1
                          ? qsTr("1 image selected")
                          : qsTr("%1 images selected").arg(root.gridController.selectedImageCount)
                    color: Theme.tokens.textPrimary
                }

                T.AbstractButton {
                    id: batchButton

                    Layout.fillHeight: true
                    topInset: root.controlMarginV
                    bottomInset: root.controlMarginV
                    topPadding: topInset
                    bottomPadding: bottomInset
                    Layout.leftMargin: (root.gridController.selectedImageCount > 0)
                                       ? root.controlMarginH : root.placesButtonLeftMargin
                    Layout.rightMargin: root.batchButtonMargin
                    implicitWidth: batchLabel.implicitWidth + root.batchTextPadding + root.batchIconPadding
                    visible: root.gridController.selectedImageCount > 0
                             || root.gridController.batchListPending
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true
                    onClicked: root.gridController.requestBatchConversion()

                    background: Rectangle {
                        radius: StyleConstants.controlRadius
                        color: batchButton.down ? Theme.tokens.fillPressed
                             : batchButton.hovered ? Theme.tokens.fillHover
                             : Theme.tokens.fillRest
                    }
                    contentItem: Item {
                        Label {
                            id: batchLabel

                            x: root.batchTextPadding
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Batch convert")
                            color: Theme.tokens.textPrimary
                        }
                        IconGlyph {
                            x: batchButton.width - width - root.batchIconGap
                            anchors.verticalCenter: parent.verticalCenter
                            icon: FluentIcons.BatchConvert16
                            size: Theme.compactIconSize
                        }
                    }
                }

                Label {
                    Layout.leftMargin: batchButton.visible ? 0 : root.placesButtonLeftMargin
                    Layout.rightMargin: root.gridSizeLabelMargin
                    text: qsTr("Grid size")
                    color: Theme.tokens.textPrimary

                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        onDoubleClicked: mouse => {
                            mouse.accepted = true;
                            root.gridController.resetIconSize();
                        }
                    }
                }

                Slider {
                    id: zoomSlider

                    Layout.fillHeight: true
                    Layout.preferredWidth: root.sliderWidth
                    Layout.rightMargin: root.sliderSpacing
                    focusPolicy: Qt.NoFocus
                    from: root.gridController.zoomSliderMinimum
                    to: root.gridController.zoomSliderMaximum
                    stepSize: 1
                    value: root.gridController.zoomSliderValue

                    function setValueAt(x) {
                        const handleRadius = zoomSlider.handle.width / 2;
                        const trackLength = zoomSlider.availableWidth - zoomSlider.handle.width;
                        if (trackLength <= 0)
                            return;
                        const position = Math.max(0, Math.min(1,
                            (x - handleRadius - zoomSlider.leftPadding) / trackLength));
                        const logicalPosition = zoomSlider.mirrored ? 1 - position : position;
                        const rawValue = zoomSlider.valueAt(logicalPosition);
                        root.gridController.setZoomSliderValue(Math.round(rawValue));
                    }

                    MouseArea {
                        anchors.fill: parent
                        z: 1
                        acceptedButtons: Qt.LeftButton
                        onPressed: mouse => {
                            root.gridController.setZoomSliderPressed(true);
                            zoomSlider.setValueAt(mouse.x);
                        }
                        onPositionChanged: mouse => {
                            if (pressed)
                                zoomSlider.setValueAt(mouse.x);
                        }
                        onReleased: root.gridController.setZoomSliderPressed(false)
                        onCanceled: root.gridController.setZoomSliderPressed(false)
                        onDoubleClicked: mouse => {
                            mouse.accepted = true;
                            root.gridController.resetIconSize();
                        }
                    }
                }
            }

            TopBarGroup {
                id: sortingGroup

                PanelComboBox {
                    Layout.leftMargin: root.placesButtonLeftMargin
                    glyph: FluentIcons.Folder16
                    model: root.sortingNames
                    currentIndex: root.controller.folderSortingMode
                    toolTip: qsTr("Choose folder cover image")
                    onActivated: index => root.controller.selectFolderSorting(index)
                }

                PanelComboBox {
                    Layout.leftMargin: root.comboSpacing
                    glyph: FluentIcons.ArrowSort16
                    model: root.sortingNames
                    currentIndex: root.controller.sortingMode
                    toolTip: qsTr("Sort folders and images")
                    onActivated: index => root.controller.selectSorting(index)
                }

                FormatFilterComboBox {
                    id: formatFilterBox

                    Layout.fillHeight: true
                    topInset: root.controlMarginV
                    bottomInset: root.controlMarginV
                    Layout.leftMargin: root.comboSpacing + root.controlMarginH
                    Layout.rightMargin: root.comboSpacing
                    filter: root.controller.formatFilter

                    ToolTip {
                        visible: formatFilterBox.hovered && !formatFilterBox.popupOpen
                        text: qsTr("Filter by file format")
                    }
                }
            }

            TopBarGroup {
                id: filterGroup

                width: Math.min(implicitWidth, root.topBarWidth)

                SearchField {
                    id: nameFilter

                    Layout.preferredWidth: root.nameFilterWidth
                    Layout.fillHeight: true
                    topInset: root.controlMarginV
                    bottomInset: root.controlMarginV
                    Layout.leftMargin: root.placesButtonLeftMargin
                    Layout.rightMargin: root.controlMarginH
                    hoverEnabled: true
                    placeholderText: qsTr("Name filter")
                    text: root.controller.nameFilter
                    // Not textEdited: the clear button clears the text without
                    // it.
                    onTextChanged: root.controller.editNameFilter(text)
                    // Escape clears the filter, and in an empty field hands the
                    // focus back to the grid, as Enter and Down do (the filter
                    // stays).
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Escape && nameFilter.text.length > 0) {
                            root.controller.editNameFilter("");
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Escape || event.key === Qt.Key_Return
                                || event.key === Qt.Key_Enter || event.key === Qt.Key_Down) {
                            folderGrid.forceActiveFocus(Qt.OtherFocusReason);
                            event.accepted = true;
                        }
                    }

                    ToolTip {
                        visible: nameFilter.hovered && !nameFilter.activeFocus
                        text: qsTr("Filter folders and images by name")
                    }
                }

                TopBarButton {
                    compact: true
                    Layout.leftMargin: root.nameFilterSpacing
                    glyph: FluentIcons.Masonry20
                    active: root.controller.grid.masonryEnabled
                    toolTip: qsTr("Masonry view")
                    onPressed: root.controller.setMasonryEnabled(!root.controller.grid.masonryEnabled)
                }

                TopBarButton {
                    compact: true
                    glyph: FluentIcons.DocumentView20
                    enabled: root.controller.hasImages
                    toolTip: qsTr("Viewer")
                    onClicked: Actions.invoke("documentView")
                }

                TopBarButton {
                    compact: true
                    rightInset: !(root.controller.fullscreen && !tabBar.visible)
                                && !root.controller.exitButtonVisible
                                ? root.topBarRightMargin : 0
                    glyph: FluentIcons.Settings20
                    toolTip: qsTr("Settings")
                    onClicked: Actions.invoke("openSettings")
                }

                TopBarButton {
                    compact: true
                    visible: root.controller.exitButtonVisible
                    rightInset: !(root.controller.fullscreen && !tabBar.visible)
                                ? root.topBarRightMargin : 0
                    glyph: FluentIcons.ArrowExit20
                    toolTip: qsTr("Quit Wynpix")
                    onClicked: Actions.invoke("exit")
                }
            }
        }
    }

    Item {
        id: windowControls

        objectName: "windowControls"
        anchors.top: parent.top
        anchors.right: parent.right
        z: 1
        visible: root.controller.fullscreen
        width: root.windowControlsWidth
        height: root.windowControlsHeight

        Row {
            anchors.fill: parent
            spacing: 0

            OverlayHeaderButton {
                id: minimizeWindowButton

                width: root.compactButtonSize
                height: parent.height
                topInset: root.controlMarginV
                bottomInset: root.controlMarginV
                glyph: FluentIcons.Subtract16
                glyphSize: Theme.compactIconSize
                glyphVerticalOffset: root.minimizeGlyphOffset
                surfaceInset: 0
                Accessible.name: qsTr("Minimize")
                ToolTip {
                    visible: minimizeWindowButton.hovered
                    text: qsTr("Minimize")
                }
                onClicked: root.controller.requestMinimize()
            }

            OverlayHeaderButton {
                id: restoreWindowButton

                width: root.compactButtonSize
                height: parent.height
                topInset: root.controlMarginV
                bottomInset: root.controlMarginV
                glyph: FluentIcons.SquareMultiple16
                glyphSize: Theme.compactIconSize
                surfaceInset: 0
                Accessible.name: qsTr("Restore")
                ToolTip {
                    visible: restoreWindowButton.hovered
                    text: qsTr("Restore")
                }
                onClicked: root.controller.requestRestoreWindowed()
            }

            OverlayHeaderButton {
                id: closeWindowButton

                width: root.compactButtonSize + root.topBarRightMargin
                height: parent.height
                // Match ControlsOverlay and neighboring top-bar buttons;
                // insets keep the hover square rounded while the button's
                // hitbox still covers the corner pixel (window.width - 1, 0).
                topInset: root.controlMarginV
                bottomInset: root.controlMarginV
                rightInset: root.topBarRightMargin
                glyph: FluentIcons.Dismiss16
                glyphSize: Theme.compactIconSize
                surfaceInset: 0
                Accessible.name: qsTr("Close")
                ToolTip {
                    visible: closeWindowButton.hovered
                    text: qsTr("Close")
                }
                onClicked: root.controller.requestWindowClose()
            }
        }
    }

    // FolderViewContents' top border.
    Rectangle {
        id: contentsBorder

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: topBar.bottom
        height: root.contentsBorderWidth
        color: Qt.colorEqual(Theme.tokens.surfaceView, Theme.tokens.surfaceBar)
               ? Theme.tokens.surfaceView
               : StyleConstants.topBarBorderColor
    }

    SplitView {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: contentsBorder.bottom
        anchors.bottom: parent.bottom
        orientation: Qt.Horizontal

        onResizingChanged: {
            if (!resizing && placesPanel.visible)
                root.controller.resizePlacesPanel(placesPanel.width);
        }

        handle: Rectangle {
            id: splitHandle

            readonly property int visualWidth: 1
            readonly property int maskOffsetX: -2
            readonly property int maskWidth: 7

            implicitWidth: visualWidth
            color: Theme.tokens.surfaceViewRaised

            containmentMask: Item {
                x: splitHandle.maskOffsetX
                width: splitHandle.maskWidth
                height: splitHandle.height
            }
        }

        PlacesPanel {
            id: placesPanel

            SplitView.preferredWidth: root.controller.placesPanelWidth
            SplitView.minimumWidth: root.controller.placesPanelMinimumWidth
            visible: root.controller.placesPanelShown
            controller: root.controller
        }

        Item {
            SplitView.fillWidth: true

            FolderGridView {
                id: folderGrid

                anchors.fill: parent
                visible: !root.hasTabError
                controller: root.gridController
                focus: !root.hasTabError
            }

            Item {
                id: tabErrorState

                anchors.fill: parent
                visible: root.hasTabError

                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(root.errorMaxTextWidth, Math.max(0, parent.width - root.errorOverlayPadding * 2))
                    spacing: root.errorOverlaySpacing

                    IconGlyph {
                        Layout.alignment: Qt.AlignHCenter
                        icon: FluentIcons.ErrorCircle20
                        size: root.errorOverlayIconSize
                        color: Theme.tokens.statusError
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Folder is unavailable")
                        font.bold: true
                        color: Theme.tokens.textPrimary
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WrapAnywhere
                        text: root.tabManager ? root.tabManager.activeTabPath : ""
                        color: Theme.tokens.textSecondary
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        visible: text.length > 0
                        text: root.tabManager ? root.tabManager.activeTabErrorMessage : ""
                        color: Theme.tokens.textSecondary
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: root.errorButtonSpacing

                        Button {
                            text: qsTr("Retry")
                            highlighted: true
                            onClicked: {
                                if (root.tabManager)
                                    root.tabManager.retryActiveTab();
                            }
                        }

                        Button {
                            text: qsTr("Close tab")
                            onClicked: {
                                if (root.tabManager)
                                    root.tabManager.closeActiveTab();
                            }
                        }
                    }
                }
            }
        }
    }

    // The "focusNameFilter" action; the text is selected to be typed over.
    Connections {
        target: root.controller

        function onNameFilterFocusRequested() {
            nameFilter.forceActiveFocus(Qt.ShortcutFocusReason);
            nameFilter.contentItem.selectAll();
        }

        function onDropMenuRequested(position: point) {
            root.openDropMenu(placesPanel, position, false);
        }

        function onDropMenuClosed() {
            if (!root.pendingGridDrop)
                root.closeDropMenu();
        }

        function onFolderContextMenuRequested(path: string, mode: int, position: point) {
            root.openPlacesContextMenu(path, mode, position);
        }

        function onActiveChanged() {
            if (!root.controller.active) {
                root.closeDropMenu();
                root.closePlacesContextMenu();
            }
        }
    }

    Connections {
        target: root.gridController

        function onDropMenuRequested(position: point) {
            root.openDropMenu(folderGrid, position, true);
        }

        function onDropMenuClosed() {
            if (root.pendingGridDrop)
                root.closeDropMenu();
        }
    }

    Loader {
        id: dropMenuLoader

        active: root.dropMenuCreated
        sourceComponent: DropActionMenu {}
        onLoaded: (item as DropActionMenu).openAt(root.dropMenuPosition)
    }

    Loader {
        id: placesContextMenuLoader

        active: root.placesContextMenuCreated
        sourceComponent: FolderContextMenu {
            targetPath: root.placesContextMenuPath
            mode: root.placesContextMenuMode
            showShortcuts: false

            onOpenInNewTabTriggered: path => root.controller.openPathInNewTab(path)
            onAddToBatchTriggered: path => root.controller.requestAddPathToBatch(path)
            onAddFolderTriggered: path => root.controller.requestCreateDirectoryIn(path)
            onShowInFolderTriggered: path => root.controller.requestShowPathInDirectory(path)
            onRenameTriggered: path => root.controller.requestRenamePath(path)
            onMoveToTrashTriggered: path => root.controller.requestRemovePath(path, true)
            onDeletePermanentlyTriggered: path => root.controller.requestRemovePath(path, false)
        }
        onLoaded: (item as FolderContextMenu).popup(root, root.placesContextMenuPosition)
    }

    Connections {
        target: root.peekController

        function onActiveChanged() {
            if (root.peekController && !root.peekController.active
                    && root.controller.active && root.visible) {
                folderGrid.forceActiveFocus(Qt.OtherFocusReason);
            }
        }
    }

    Loader {
        id: peekOverlayLoader

        anchors.fill: parent
        z: 2
        active: root.peekController !== null && root.peekController.active
        asynchronous: false
        sourceComponent: PeekOverlay {}
        onLoaded: (item as PeekOverlay).forceActiveFocus(Qt.OtherFocusReason)
    }

    component PeekOverlay: FocusScope {
        id: peekOverlay

        readonly property FolderPeekController peek: root.peekController
        readonly property rect cardRect: peek.hasFullImage
                                         ? peek.imageRect
                                         : previewThumbnail.paintedRect

        focus: true
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape) {
                peek.close();
                event.accepted = true;
                return;
            }
            if (!event.isAutoRepeat && Actions.matchesShortcut("folderQuickPreview", event)) {
                peek.close();
                event.accepted = true;
                return;
            }
            event.accepted = true;
        }

        Rectangle {
            anchors.fill: parent
            color: StyleConstants.modalDimColor

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                hoverEnabled: true
                onPressed: mouse => {
                    mouse.accepted = true;
                    if (mouse.button === Qt.LeftButton)
                        peekOverlay.peek.close();
                }
                onReleased: mouse => mouse.accepted = true
                onDoubleClicked: mouse => mouse.accepted = true
                onWheel: wheel => wheel.accepted = true
            }
        }

        Item {
            anchors.fill: parent
            anchors.margins: root.peekOverlayMargin

            Rectangle {
                x: peekOverlay.cardRect.x - root.peekCardBorderWidth
                y: peekOverlay.cardRect.y - root.peekCardBorderWidth
                width: peekOverlay.cardRect.width + 2 * root.peekCardBorderWidth
                height: peekOverlay.cardRect.height + 2 * root.peekCardBorderWidth
                visible: peekOverlay.cardRect.width > 0 && peekOverlay.cardRect.height > 0
                color: Theme.tokens.surfaceCanvas
                border.width: root.peekCardBorderWidth
                border.color: Theme.tokens.strokeSubtle
            }

            ThumbnailItem {
                id: previewThumbnail

                anchors.fill: parent
                thumbnail: peekOverlay.peek.preview
                maximumSize: Qt.size(width, height)
                visible: !peekOverlay.peek.hasFullImage && peekOverlay.peek.preview.valid
            }

            ImageRenderItem {
                id: previewImage

                anchors.fill: parent
                backgroundColor: "transparent"
                visible: peekOverlay.peek.hasFullImage
            }

            Binding {
                target: peekOverlay.peek
                property: "view"
                value: previewImage
            }
        }
    }

    component DropActionMenu: Menu {
        id: dropMenu

        property int sessionId: 0
        property bool actionChosen: false

        function openAt(position: point): void {
            ++sessionId;
            actionChosen = false;
            popup(root, position);
        }

        popupType: T.Popup.Item
        width: Math.ceil(Math.max(copyHereItem.implicitWidth,
                                  moveHereItem.implicitWidth,
                                  cancelDropItem.implicitWidth))
               + leftPadding + rightPadding

        onOpened: currentIndex = -1
        onClosed: {
            const closedSession = sessionId;
            Qt.callLater(() => {
                if (dropMenu.sessionId === closedSession && !dropMenu.actionChosen)
                    root.cancelDrop();
            });
        }

        DropMenuRow {
            id: copyHereItem

            text: qsTr("Copy here")
            glyph: FluentIcons.CopyAdd20
            onTriggered: {
                dropMenu.actionChosen = true;
                root.completeDrop(Qt.CopyAction);
            }
        }

        DropMenuRow {
            id: moveHereItem

            text: qsTr("Move here")
            glyph: FluentIcons.Move20
            onTriggered: {
                dropMenu.actionChosen = true;
                root.completeDrop(Qt.MoveAction);
            }
        }

        DropMenuRow {
            id: cancelDropItem

            text: qsTr("Cancel")
            glyph: FluentIcons.Dismiss16
            glyphSize: Theme.compactIconSize
            onTriggered: {
                dropMenu.actionChosen = true;
                root.cancelDrop();
            }
        }
    }

    component DropMenuRow: MenuItem {
        hasGlyph: true
        shortcutText: ""
        onHoveredChanged: {
            if (!hovered && highlighted && menu)
                menu.currentIndex = -1;
        }
    }

    // A part of the top bar that is never split: the Flow wraps whole groups.
    component TopBarGroup: RowLayout {
        width: Math.min(implicitWidth, root.topBarWrappedWidth)
        height: Theme.metrics.topPanelHeight
        spacing: 0
    }

    // CheckableButtonLE / PanelButton of the widget stylesheet.
    component TopBarButton: T.AbstractButton {
        id: button

        required property int glyph
        property int glyphSize: Theme.standardIconSize
        property real glyphVerticalOffset: 0
        property string toolTip
        // Checked look, not toggled by a press.
        property bool active: false
        // Square button without horizontal gaps, matching ControlsOverlay.
        property bool compact: false

        Layout.fillHeight: true
        Layout.preferredWidth: compact ? root.compactButtonSize + leftInset + rightInset : -1
        Layout.rightMargin: compact ? 0 : root.controlMarginH
        topInset: root.controlMarginV
        bottomInset: root.controlMarginV
        topPadding: topInset
        bottomPadding: bottomInset
        leftPadding: leftInset
        rightPadding: rightInset
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        ToolTip {
            visible: button.hovered && text.length > 0
            text: button.toolTip
        }
        Accessible.role: Accessible.Button
        Accessible.name: toolTip

        background: Rectangle {
            readonly property color surface: button.down ? Theme.tokens.fillPressed
                                           : button.active ? (button.hovered ? Theme.tokens.accentTintHover
                                                                             : Theme.tokens.accentTint)
                                           : button.hovered ? Theme.tokens.fillHover
                                           : "transparent"

            radius: StyleConstants.controlRadius
            color: surface
            border.width: root.buttonBorderWidth
            border.color: surface
        }
        contentItem: IconGlyph {
            icon: button.glyph
            size: button.glyphSize
            verticalOffset: button.glyphVerticalOffset
        }
    }

    // PanelComboBox of the widget stylesheet: a field with an icon instead of
    // the chevron, as wide as its widest entry (QComboBox::sizeHint()).
    component PanelComboBox: ComboBox {
        id: combo

        required property int glyph
        property string toolTip
        Accessible.name: toolTip
        readonly property real widestText: {
            let width = 0;
            for (let i = 0; i < count; ++i)
                width = Math.max(width, comboMetrics.advanceWidth(textAt(i)));
            return Math.ceil(width);
        }

        implicitWidth: leftPadding + widestText + rightPadding
        Layout.fillHeight: true
        topInset: root.controlMarginV
        bottomInset: root.controlMarginV
        Layout.leftMargin: root.controlMarginH
        Layout.rightMargin: root.controlMarginH
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        ToolTip {
            visible: combo.hovered && !combo.popup.visible && text.length > 0
            text: combo.toolTip
        }

        FontMetrics {
            id: comboMetrics

            font: combo.font
        }

        indicator: IconGlyph {
            x: combo.width - width - combo.rightInset - StyleConstants.comboHorizontalPadding
            y: combo.topPadding + (combo.availableHeight - height) / 2
            icon: combo.glyph
            size: Theme.compactIconSize
        }
        background: Rectangle {
            radius: StyleConstants.controlRadius
            color: combo.hovered || combo.popup.visible ? Theme.tokens.fillHover
                                                        : Theme.tokens.fillRest
            border.width: root.fieldBorderWidth
            border.color: color
        }
    }
}
