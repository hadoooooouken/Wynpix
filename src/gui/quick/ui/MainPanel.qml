pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.style

// Thumbnail panel of the document view (MainPanel and SlidePanel in the
// widget UI): the thumbnail strip with the settings, strip mode, folder view,
// pin, page, preview size and (fullscreen) close buttons, at the side of the
// window the settings name. It
// slides in and out by the controller's slide distance while fading, or
// appears at once, as the controller says; while it slides, no thumbnails
// are requested. The content
// is loaded asynchronously once the controller allows it, so a pinned panel
// reserves its space from the first frame without creating the strip.
Item {
    id: panel

    required property ThumbnailPanelController controller
    // Source of the fullscreen file info texts shown in the top panel header.
    property FullscreenChromeController chrome: null

    signal fullscreenDragMoveRequested(point globalPos)

    readonly property thumbnailStripLayout stripLayout: controller.layout
    readonly property bool horizontal: stripLayout.horizontal
    readonly property int extent: controller.panelExtent
    readonly property bool atTop: controller.position === SettingsEnums.PanelPosition.Top
    readonly property bool atBottom: controller.position === SettingsEnums.PanelPosition.Bottom
    readonly property bool atLeft: controller.position === SettingsEnums.PanelPosition.Left
    readonly property bool atRight: controller.position === SettingsEnums.PanelPosition.Right
    // Space a docked (pinned) panel takes from the viewer at each side.
    readonly property int dockedTop: controller.docked && atTop ? extent : 0
    readonly property int dockedBottom: controller.docked && atBottom ? extent : 0
    readonly property int dockedLeft: controller.docked && atLeft ? extent : 0
    readonly property int dockedRight: controller.docked && atRight ? extent : 0

    // Linear time position of the slide, 1 while shown and 0 when slid out
    // (the timeline of SlidePanel). Set from the controller, not bound to it:
    // a binding would jump to the end before the slide could start.
    property real progress: 0
    // Easing of the visibility over the progress, chosen when a slide starts
    // from rest and kept when it reverses, so a reversal retraces the same
    // path instead of jumping to another curve. A slide out runs the in
    // curve backwards: it leaves quickly and settles gently.
    property int curve: Easing.OutCubic
    readonly property int cubicPower: 3
    readonly property real visibility: curve === Easing.OutCubic ? 1 - Math.pow(1 - progress, cubicPower)
                                                                 : Math.pow(progress, cubicPower)
    // 0 while shown, 1 when slid out.
    readonly property real slide: 1 - visibility

    // MainPanel: border line and the strip above a bottom panel, button size
    // and the spacing of the button group. The layout holds them, as the
    // masonry strip keeps the panel thick enough for its buttons.
    readonly property int borderWidth: stripLayout.borderWidth
    readonly property int bottomStrip: 3
    readonly property int buttonSize: stripLayout.buttonSize
    readonly property int buttonSpacing: stripLayout.buttonSpacing
    // Gap between the buttons and the panel edges, half of it on each side
    // across the button group. On a vertical panel the top button groups use
    // verticalButtonEdgeMargin (5 px, matching StyleConstants.topBarRightMargin)
    // symmetrically so icons line up with windowControls, ControlsOverlay and
    // FolderView in both windowed and fullscreen modes.
    readonly property int buttonInset: buttonSpacing / 2
    // Outer edge margin matching StyleConstants.topBarRightMargin (5 px) so
    // button columns align symmetrically with windowControls, ControlsOverlay
    // and FolderView on both horizontal and vertical panels.
    readonly property int buttonEdgeMargin: StyleConstants.topBarRightMargin
    readonly property int verticalButtonEdgeMargin: stripLayout.verticalButtonEdgeMargin
    // Held page buttons repeat only after a deliberate hold, and slowly
    // enough for each page scroll to finish and be seen.
    readonly property int pageRepeatDelay: 500
    readonly property int pageRepeatInterval: 250
    // Buttons along the secondary bar: preview size +/- and page buttons.
    readonly property int pageButtonCount: stripLayout.pageButtonCount
    readonly property int previewSizeButtonCount: 2
    // Fullscreen window controls row, matching FolderView and ControlsOverlay
    // metrics. For a top panel the controls sit inside topHeader alongside the
    // file info and drag-out strip; for a right panel they sit in a top row
    // above buttons.
    readonly property bool topHeaderVisible: controller.topHeaderVisible
    readonly property bool rightWindowControlsVisible: controller.exitButtonVisible && atRight
    readonly property int topHeaderHorizontalPadding: 9
    readonly property int topHeaderInfoSpacing: 12
    readonly property int windowControlButtonSize: Theme.metrics.topPanelHeight
                                                   - 2 * StyleConstants.toolButtonVerticalInset
    // Snaps centered Subtract16 onto a pixel row without half-pixel blurring.
    readonly property real minimizeGlyphOffset: 0.5

    x: atRight ? parent.width - width : 0
    y: atBottom ? parent.height - height : 0
    width: horizontal ? parent.width : extent
    height: horizontal ? extent : parent.height
    // Visible from the start of a slide in to the end of a slide out.
    visible: controller.enabled && (controller.shown || slide < 1)
    opacity: 1 - slide
    // Fades as one surface (QGraphicsOpacityEffect of SlidePanel): without a
    // layer every child is blended on its own and the thumbnails show through
    // the half transparent background; pixel snapped text also stays still
    // relative to the rest of the panel.
    layer.enabled: slideAnimation.running

    transform: Translate {
        x: panel.atLeft ? -panel.slide * panel.controller.slideDistance
         : panel.atRight ? panel.slide * panel.controller.slideDistance : 0
        y: panel.atTop ? -panel.slide * panel.controller.slideDistance
         : panel.atBottom ? panel.slide * panel.controller.slideDistance : 0
    }

    // The slide is driven here rather than by a binding Behavior: shown and
    // animated change together, so the order of two bindings must not decide
    // whether it animates.
    Connections {
        target: panel.controller

        function onShownChanged() {
            const reversing = slideAnimation.running;
            slideAnimation.stop();
            const target = panel.controller.shown ? 1 : 0;
            if (!panel.controller.animated) {
                panel.progress = target;
                return;
            }
            if (!reversing)
                panel.curve = panel.controller.shown ? Easing.OutCubic : Easing.InCubic;
            slideAnimation.to = target;
            // A reversal takes only the time already spent.
            const fullDuration = target === 1
                ? panel.controller.animationInDuration
                : panel.controller.animationOutDuration;
            slideAnimation.duration = fullDuration * Math.abs(target - panel.progress);
            slideAnimation.start();
        }
    }

    Component.onCompleted: progress = controller.shown ? 1 : 0

    NumberAnimation {
        id: slideAnimation

        target: panel
        property: "progress"
        onRunningChanged: panel.controller.setAnimationRunning(running)
    }

    // The panel takes the pointer: nothing under it reacts.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.tokens.surfaceChrome
    }

    // Border towards the viewer.
    Rectangle {
        color: Theme.tokens.surfaceChromeRaised
        x: panel.atRight ? 0 : panel.atLeft ? parent.width - panel.borderWidth : 0
        y: panel.atTop ? parent.height - panel.borderWidth : 0
        width: panel.horizontal ? parent.width : panel.borderWidth
        height: panel.horizontal ? panel.borderWidth : parent.height
    }

    Loader {
        anchors.fill: parent
        anchors.topMargin: panel.atBottom ? panel.bottomStrip : 0
        anchors.bottomMargin: panel.atTop ? panel.borderWidth : 0
        anchors.leftMargin: panel.atRight ? panel.borderWidth : 0
        anchors.rightMargin: panel.atLeft ? panel.borderWidth : 0
        active: panel.controller.enabled && panel.controller.creationAllowed
        asynchronous: true
        sourceComponent: Item {
            // Fullscreen header row for the top panel: file info on the left
            // (always visible while infoBarFullscreen is on), drag-out strip
            // across the free space, and window controls on the right.
            Item {
                id: topHeader

                objectName: "topPanelHeader"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: panel.topHeaderVisible ? panel.controller.topHeaderHeight : 0
                visible: panel.topHeaderVisible

                WindowDragArea {
                    objectName: "topHeaderDragArea"
                    anchors.left: parent.left
                    anchors.right: topWindowControls.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    dragEnabled: panel.topHeaderVisible
                    onDragStarted: globalPos => panel.fullscreenDragMoveRequested(globalPos)
                }

                Row {
                    id: topInfoBar

                    objectName: "topPanelInfoBar"
                    anchors.left: parent.left
                    anchors.right: topWindowControls.left
                    anchors.leftMargin: panel.topHeaderHorizontalPadding
                    anchors.rightMargin: panel.topHeaderHorizontalPadding
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: panel.topHeaderInfoSpacing
                    clip: true
                    visible: panel.chrome !== null && panel.chrome.infoBarActive

                    Label {
                        text: panel.chrome !== null ? panel.chrome.positionText : ""
                        visible: text.length > 0
                        color: Theme.tokens.textOnChrome
                    }
                    Label {
                        text: panel.chrome !== null ? panel.chrome.nameText : ""
                        color: Theme.tokens.textOnChrome
                    }
                    Label {
                        text: panel.chrome !== null ? panel.chrome.detailsText : ""
                        visible: text.length > 0
                        color: Theme.tokens.textOnChrome
                    }
                }

                WindowControlsRow {
                    id: topWindowControls

                    buttonPrefix: "topPanel"
                    objectName: "topPanelWindowControls"
                    anchors.top: parent.top
                    anchors.right: parent.right
                    height: parent.height
                }
            }

            ThumbnailStrip {
                controller: panel.controller
                x: panel.horizontal ? secondaryButtons.width : 0
                y: panel.horizontal ? (panel.topHeaderVisible ? topHeader.height : 0)
                                    : buttons.y + buttons.height
                width: panel.horizontal ? Math.max(0, parent.width - secondaryButtons.width - buttons.width)
                                        : parent.width
                height: panel.horizontal ? Math.max(0, parent.height - y)
                                         : Math.max(0, secondaryButtons.y - y)
            }

            // Button bar on the opposite end of the strip (left for a
            // horizontal panel, bottom for a vertical one): page buttons at the
            // top/right end and preview size +/- controls at the bottom-left.
            Item {
                id: secondaryButtons

                x: 0
                y: panel.horizontal ? (panel.topHeaderVisible ? topHeader.height : 0)
                                    : parent.height - height
                width: panel.horizontal ? panel.buttonSize + panel.buttonInset + panel.buttonEdgeMargin
                                        : parent.width
                height: panel.horizontal ? Math.max(0, parent.height - y)
                                         : panel.buttonSize + panel.buttonSpacing

                // Page buttons, backward before forward: top to bottom beside a
                // horizontal strip, left to right below a vertical one. Left
                // out when the bar is too short for them alongside +/-.
                Grid {
                    flow: panel.horizontal ? Grid.TopToBottom : Grid.LeftToRight
                    columns: panel.horizontal ? 1 : panel.pageButtonCount
                    x: panel.horizontal ? panel.buttonEdgeMargin : parent.width - width - panel.buttonInset
                    y: panel.horizontal ? panel.buttonInset : parent.height - height - panel.buttonInset
                    visible: (panel.previewSizeButtonCount + panel.pageButtonCount) * panel.buttonSize
                             - panel.buttonSpacing
                             <= (panel.horizontal ? secondaryButtons.height : secondaryButtons.width)

                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.ChevronDown20
                        glyphRotation: panel.horizontal ? StyleConstants.quarterTurn
                                                        : 2 * StyleConstants.quarterTurn
                        enabled: panel.controller.model.canScrollBackward
                        repeatHold: true
                        repeatDelay: panel.pageRepeatDelay
                        repeatInterval: panel.pageRepeatInterval
                        onTriggered: panel.controller.model.scrollPage(false)
                    }
                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.ChevronDown20
                        glyphRotation: panel.horizontal ? -StyleConstants.quarterTurn : 0
                        enabled: panel.controller.model.canScrollForward
                        repeatHold: true
                        repeatDelay: panel.pageRepeatDelay
                        repeatInterval: panel.pageRepeatInterval
                        onTriggered: panel.controller.model.scrollPage(true)
                    }
                }

                Grid {
                    flow: panel.horizontal ? Grid.TopToBottom : Grid.LeftToRight
                    columns: panel.horizontal ? 1 : panel.previewSizeButtonCount
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.leftMargin: panel.horizontal ? panel.buttonEdgeMargin : panel.buttonInset
                    anchors.bottomMargin: panel.buttonInset

                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.ZoomIn20
                        enabled: panel.controller.canIncreasePreviewSize
                        repeatHold: true
                        repeatDelay: panel.pageRepeatDelay
                        repeatInterval: panel.pageRepeatInterval
                        onTriggered: panel.controller.increasePreviewSize()
                    }
                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.ZoomOut20
                        enabled: panel.controller.canDecreasePreviewSize
                        repeatHold: true
                        repeatDelay: panel.pageRepeatDelay
                        repeatInterval: panel.pageRepeatInterval
                        onTriggered: panel.controller.decreasePreviewSize()
                    }
                }
            }

            // Fullscreen window controls row for the right panel, sitting on
            // the panel's own surface so the 4 toolbar buttons below keep full
            // width without overlapping at minimum masonry size.
            WindowControlsRow {
                id: windowControls

                buttonPrefix: "panel"
                objectName: "panelWindowControls"
                anchors.top: parent.top
                anchors.right: parent.right
                height: panel.rightWindowControlsVisible ? Theme.metrics.topPanelHeight : 0
                visible: panel.rightWindowControlsVisible
            }

            Item {
                id: buttons

                readonly property int sideMargin: panel.horizontal ? panel.buttonEdgeMargin
                                                                   : panel.verticalButtonEdgeMargin

                x: panel.horizontal ? parent.width - width : 0
                y: panel.horizontal ? (panel.topHeaderVisible ? topHeader.height : 0)
                                    : (panel.rightWindowControlsVisible ? windowControls.height : 0)
                width: panel.horizontal ? panel.buttonSize + panel.buttonInset + panel.buttonEdgeMargin
                                        : parent.width
                height: panel.horizontal ? Math.max(0, parent.height - y)
                                         : panel.buttonSize + panel.buttonSpacing

                // Near the strip end: pin and strip mode; the folder view and
                // settings buttons at the far end.
                Grid {
                    flow: panel.horizontal ? Grid.TopToBottom : Grid.LeftToRight
                    layoutDirection: panel.horizontal ? Qt.LeftToRight : Qt.RightToLeft
                    columns: panel.horizontal ? 1 : 2
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: panel.buttonInset
                    anchors.rightMargin: buttons.sideMargin

                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.Pin20
                        active: panel.controller.pinned
                        onPressed: panel.controller.togglePinned()
                    }
                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.Masonry20
                        active: panel.stripLayout.masonry
                        onPressed: panel.controller.toggleMasonry()
                    }
                }

                // The settings button ends the group; the folder view button
                // is next to it.
                Grid {
                    flow: panel.horizontal ? Grid.TopToBottom : Grid.LeftToRight
                    layoutDirection: panel.horizontal ? Qt.LeftToRight : Qt.RightToLeft
                    columns: panel.horizontal ? 1 : 2
                    x: panel.horizontal ? parent.width - width - buttons.sideMargin : buttons.sideMargin
                    y: panel.horizontal ? parent.height - height - panel.buttonInset : panel.buttonInset

                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.Grid20
                        onClicked: Actions.invoke("folderView")
                    }
                    PanelButton {
                        size: panel.buttonSize
                        glyph: FluentIcons.Settings20
                        onClicked: Actions.invoke("openSettings")
                    }
                }
            }
        }
    }

    // Fullscreen minimize, restore and close cluster shared by the top panel
    // header and the right panel top row.
    component WindowControlsRow: Row {
        id: controls

        required property string buttonPrefix

        spacing: 0

        OverlayHeaderButton {
            objectName: controls.buttonPrefix + "MinimizeButton"
            width: panel.windowControlButtonSize
            height: parent.height
            size: panel.windowControlButtonSize
            surfaceInset: 0
            topInset: StyleConstants.toolButtonVerticalInset
            bottomInset: StyleConstants.toolButtonVerticalInset
            glyph: FluentIcons.Subtract16
            glyphSize: Theme.compactIconSize
            glyphVerticalOffset: panel.minimizeGlyphOffset
            Accessible.name: qsTr("Minimize")
            onClicked: panel.controller.requestMinimize()
        }
        OverlayHeaderButton {
            objectName: controls.buttonPrefix + "RestoreButton"
            width: panel.windowControlButtonSize
            height: parent.height
            size: panel.windowControlButtonSize
            surfaceInset: 0
            topInset: StyleConstants.toolButtonVerticalInset
            bottomInset: StyleConstants.toolButtonVerticalInset
            glyph: FluentIcons.SquareMultiple16
            glyphSize: Theme.compactIconSize
            Accessible.name: qsTr("Restore")
            onClicked: panel.controller.requestRestoreWindowed()
        }
        OverlayHeaderButton {
            objectName: controls.buttonPrefix + "CloseButton"
            width: panel.windowControlButtonSize + StyleConstants.topBarRightMargin
            height: parent.height
            size: panel.windowControlButtonSize
            surfaceInset: 0
            topInset: StyleConstants.toolButtonVerticalInset
            bottomInset: StyleConstants.toolButtonVerticalInset
            rightInset: StyleConstants.topBarRightMargin
            glyph: FluentIcons.Dismiss16
            glyphSize: Theme.compactIconSize
            Accessible.name: qsTr("Close")
            onClicked: panel.controller.requestWindowClose()
        }
    }

    // ButtonSmall of the widget stylesheet: hover, pressed and checked
    // surfaces with a 1 px frame of the same colour.
    component PanelButton: T.AbstractButton {
        id: button

        required property int glyph
        // Edge of the square button.
        required property int size
        property int glyphSize: Theme.standardIconSize
        property real glyphRotation: 0
        // Checked look (the pinned state, the masonry mode), not toggled by a
        // press.
        property bool active: false
        // Hold-to-repeat via triggered() after release or after repeatDelay,
        // avoiding QQuickAbstractButton's stuck repeat when disabled on press.
        property bool repeatHold: false
        property int repeatDelay: 0
        property int repeatInterval: 0
        property bool holding: false
        property bool repeated: false

        signal triggered()

        implicitWidth: size
        implicitHeight: size
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        Accessible.role: Accessible.Button

        onPressed: {
            if (repeatHold) {
                repeated = false;
                holding = true;
            }
        }
        onReleased: holding = false
        onCanceled: holding = false
        onEnabledChanged: {
            if (!enabled)
                holding = false;
        }
        onClicked: {
            if (repeatHold && !repeated)
                triggered();
        }

        Timer {
            interval: button.repeated ? button.repeatInterval : button.repeatDelay
            running: button.repeatHold && button.holding && button.down && button.enabled
            repeat: true
            onTriggered: {
                button.repeated = true;
                button.triggered();
            }
        }

        background: Rectangle {
            readonly property color surface: button.down ? Theme.tokens.fillPressed
                                           : button.active ? (button.hovered ? Theme.tokens.accentTintHover
                                                                             : Theme.tokens.accentTint)
                                           : button.hovered ? Theme.tokens.fillHover
                                           : "transparent"

            radius: StyleConstants.controlRadius
            color: surface
            border.width: 1
            border.color: surface
        }

        contentItem: IconGlyph {
            icon: button.glyph
            size: button.glyphSize
            rotation: button.glyphRotation
            opacity: button.enabled ? 1.0 : StyleConstants.disabledOpacity
        }
    }
}
