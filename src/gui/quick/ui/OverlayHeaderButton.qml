import QtQuick
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.style

// Icon button of overlay headers and of the fullscreen controls
// (OverlayHeaderButton / ActionButton in the widget UI): a glyph that is
// tinted while hovered or pressed. It never takes the keyboard focus.
T.AbstractButton {
    id: control

    // A FluentIcons value.
    required property int glyph
    property int glyphSize: Theme.compactIconSize
    property real glyphVerticalOffset: 0
    property color glyphColor: Theme.tokens.iconDefault
    // Edge of the square button.
    property int size: Theme.metrics.overlayHeaderSize
    // Inset of the tinted surface from the button edge.
    property int surfaceInset: 3
    property real surfaceRadius: StyleConstants.controlRadius
    // Fills of the hovered and the pressed button; HUD panels override them.
    property color hoverColor: Theme.tokens.fillHover
    property color pressedColor: Theme.tokens.fillPressed

    implicitWidth: size + leftInset + rightInset
    implicitHeight: size + topInset + bottomInset
    topPadding: topInset
    bottomPadding: bottomInset
    leftPadding: leftInset
    rightPadding: rightInset
    focusPolicy: Qt.NoFocus
    hoverEnabled: true

    Accessible.role: Accessible.Button

    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.margins: control.surfaceInset
            radius: control.surfaceRadius
            color: control.down ? control.pressedColor
                 : control.hovered ? control.hoverColor
                 : "transparent"
        }
    }

    contentItem: IconGlyph {
        icon: control.glyph
        size: control.glyphSize
        verticalOffset: control.glyphVerticalOffset
        color: control.glyphColor
    }
}
