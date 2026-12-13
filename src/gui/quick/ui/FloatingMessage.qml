import QtQuick
import wynpix.bridges
import wynpix.style

// Transient notification at the bottom centre of the window (FloatingMessage
// in the widget UI): icon, bold text, and an optional action button. It
// appears at once and fades out when its display time is over.
Item {
    id: root

    required property NotificationOverlayModel message
    property int bottomInset: 0
    property bool bottomFloatingPanelVisible: false

    readonly property int bottomMargin: 35
    readonly property int horizontalPadding: 12
    readonly property int verticalPadding: 11
    readonly property int spacing: 8

    Item {
        id: bubble

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.bottomMargin + root.bottomInset
        width: content.implicitWidth + 2 * root.horizontalPadding
        height: content.implicitHeight + 2 * root.verticalPadding
        visible: opacity > 0

        states: State {
            name: "hidden"
            when: !root.message.visible || root.bottomFloatingPanelVisible
            PropertyChanges {
                bubble.opacity: 0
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

        PopupBackground {
            anchors.fill: parent
        }

        Row {
            id: content

            anchors.centerIn: parent
            spacing: root.spacing

            IconGlyph {
                anchors.verticalCenter: parent.verticalCenter
                icon: root.message.icon
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: root.message.text
                visible: text.length > 0
                color: Theme.tokens.textPrimary
                font: Theme.fonts.bodyStrong
            }

            Button {
                id: actionButton

                anchors.verticalCenter: parent.verticalCenter
                visible: root.message.hasAction
                enabled: root.message.hasAction && root.message.visible
                flat: true
                text: root.message.actionLabel
                font: Theme.fonts.bodyStrong
                onClicked: root.message.triggerAction()
            }
        }
    }
}
