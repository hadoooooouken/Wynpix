import QtQuick
import wynpix.bridges
import wynpix.style

// Info bar in the top left corner in fullscreen (FullscreenInfoOverlay in
// the widget UI): position, file name and details on the translucent overlay
// colour. FullscreenChromeController decides when it shows; it fades out.
// It takes no input.
Item {
    id: root

    required property FullscreenChromeController chrome
    property int leftInset: 0
    property int topInset: 0
    property int rightInset: 0
    property bool topLeftFloatingPanelVisible: false

    readonly property int maximumWidth: 600
    readonly property int horizontalPadding: 9
    readonly property int verticalPadding: 5
    readonly property int spacing: 12
    readonly property real backgroundOpacity: 0.9

    Rectangle {
        id: infoBar

        objectName: "fullscreenInfoBar"

        readonly property int availableWidth: Math.min(root.maximumWidth,
                                                       Math.max(0, root.width - root.leftInset - root.rightInset))

        x: root.leftInset
        y: root.topInset
        width: Math.min(row.implicitWidth + 2 * root.horizontalPadding, availableWidth)
        height: row.implicitHeight + 2 * root.verticalPadding
        bottomRightRadius: StyleConstants.surfaceRadius
        color: Color.transparent(Theme.tokens.surfaceHud, root.backgroundOpacity)
        clip: row.implicitWidth + 2 * root.horizontalPadding > availableWidth
        visible: opacity > 0

        states: State {
            name: "hidden"
            when: !root.chrome.infoBarShown || root.topLeftFloatingPanelVisible
            PropertyChanges {
                infoBar.opacity: 0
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

        Row {
            id: row

            x: root.horizontalPadding
            anchors.verticalCenter: parent.verticalCenter
            spacing: root.spacing

            Label {
                text: root.chrome.positionText
                visible: text.length > 0
                color: Theme.tokens.textOnHud
            }
            Label {
                text: root.chrome.nameText
                color: Theme.tokens.textOnHud
            }
            Label {
                text: root.chrome.detailsText
                visible: text.length > 0
                color: Theme.tokens.textOnHud
            }
        }
    }
}
