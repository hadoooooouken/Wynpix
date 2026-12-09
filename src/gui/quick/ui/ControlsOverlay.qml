import QtQuick
import wynpix.bridges
import wynpix.style

// Window controls in the top right corner in fullscreen (ControlsOverlay in
// the widget UI): folder view, settings and exit. They run their actions;
// FullscreenChromeController shows them on pointer moves and keeps them
// while hovered. Faded out, they let input through.
Item {
    id: root

    required property FullscreenChromeController chrome

    readonly property int verticalMargin: StyleConstants.toolButtonVerticalInset
    readonly property int rightMargin: StyleConstants.topBarRightMargin
    readonly property int leftMargin: StyleConstants.topBarLeftMargin
    // Matches FolderView's compact top bar buttons so glyphs stay at the same
    // vertical and horizontal coordinates when switching modes in fullscreen.
    readonly property int buttonSize: Theme.metrics.topPanelHeight - 2 * verticalMargin
    readonly property int largeGlyphSize: Theme.standardIconSize
    readonly property int smallGlyphSize: Theme.compactIconSize
    // Snaps centered Subtract16 (y = 7.49..8.51) onto a pixel row without
    // half-pixel SDF blurring while keeping it centered like Windows captions.
    readonly property real minimizeGlyphOffset: 0.5
    readonly property real backgroundOpacity: 0.9
    // Glyphs and fills on the HUD panel, which is dark in both schemes.
    readonly property color glyphColor: Theme.tokens.textOnHud
    readonly property color hoverColor: Theme.tokens.hudHover
    readonly property color pressedColor: Theme.tokens.hudPressed

    Rectangle {
        id: bar

        anchors.top: parent.top
        anchors.right: parent.right
        width: buttons.implicitWidth
        height: buttons.implicitHeight
        bottomLeftRadius: StyleConstants.surfaceRadius
        color: Color.transparent(Theme.tokens.surfaceHud, root.backgroundOpacity)
        visible: opacity > 0

        states: State {
            name: "hidden"
            when: !root.chrome.controlsShown
            PropertyChanges {
                bar.opacity: 0
            }
        }
        transitions: [
            Transition {
                to: "hidden"
                NumberAnimation {
                    property: "opacity"
                    duration: StyleConstants.hudFadeOutDuration
                    easing.type: Easing.OutQuart
                }
            },
            Transition {
                from: "hidden"
                NumberAnimation {
                    property: "opacity"
                    duration: StyleConstants.hudFadeInDuration
                    easing.type: Easing.OutCubic
                }
            }
        ]

        HoverHandler {
            onHoveredChanged: root.chrome.setControlsHovered(hovered)
        }

        Row {
            id: buttons

            OverlayHeaderButton {
                glyph: FluentIcons.Grid20
                glyphSize: root.largeGlyphSize
                glyphColor: root.glyphColor
                hoverColor: root.hoverColor
                pressedColor: root.pressedColor
                size: root.buttonSize
                surfaceInset: 0
                topInset: root.verticalMargin
                bottomInset: root.verticalMargin
                leftInset: root.leftMargin
                Accessible.name: qsTr("Folder view")
                onClicked: Actions.invoke("folderView")
            }
            OverlayHeaderButton {
                glyph: FluentIcons.Settings20
                glyphSize: root.largeGlyphSize
                glyphColor: root.glyphColor
                hoverColor: root.hoverColor
                pressedColor: root.pressedColor
                size: root.buttonSize
                surfaceInset: 0
                topInset: root.verticalMargin
                bottomInset: root.verticalMargin
                Accessible.name: qsTr("Settings")
                onClicked: Actions.invoke("openSettings")
            }
            Item {
                width: root.buttonSize
                height: Theme.metrics.topPanelHeight
            }
            OverlayHeaderButton {
                glyph: FluentIcons.Subtract16
                glyphSize: root.smallGlyphSize
                glyphVerticalOffset: root.minimizeGlyphOffset
                glyphColor: root.glyphColor
                hoverColor: root.hoverColor
                pressedColor: root.pressedColor
                size: root.buttonSize
                surfaceInset: 0
                topInset: root.verticalMargin
                bottomInset: root.verticalMargin
                Accessible.name: qsTr("Minimize")
                onClicked: root.chrome.requestMinimize()
            }
            OverlayHeaderButton {
                glyph: FluentIcons.SquareMultiple16
                glyphSize: root.smallGlyphSize
                glyphColor: root.glyphColor
                hoverColor: root.hoverColor
                pressedColor: root.pressedColor
                size: root.buttonSize
                surfaceInset: 0
                topInset: root.verticalMargin
                bottomInset: root.verticalMargin
                Accessible.name: qsTr("Restore")
                onClicked: root.chrome.requestRestoreWindowed()
            }
            OverlayHeaderButton {
                glyph: FluentIcons.Dismiss16
                glyphSize: root.smallGlyphSize
                glyphColor: root.glyphColor
                hoverColor: root.hoverColor
                pressedColor: root.pressedColor
                size: root.buttonSize
                surfaceInset: 0
                topInset: root.verticalMargin
                bottomInset: root.verticalMargin
                rightInset: root.rightMargin
                Accessible.name: qsTr("Exit")
                onClicked: Actions.invoke("exit")
            }
        }
    }
}
