import QtQuick
import QtQuick.Templates as T
import wynpix.bridges

// Spin box for real numbers: the rounded field of the crop panel's
// QDoubleSpinBox, with chevron step buttons on either side (the crop panel
// hides them; the settings dialog's spin boxes have them, so they are kept
// here).
// Keep in sync with SpinBox.qml.
T.DoubleSpinBox {
    id: control

    // When true, emits liveValueEdited(value) as the user types acceptable
    // text while keeping the typed text intact until commit (Enter, focus
    // loss, step button, arrow key, or wheel).
    property bool liveEdit: false
    signal liveValueEdited(real value)

    QtObject {
        id: internal

        property bool editingText: false
        property bool emittingLiveValue: false

        function finishTextEdit() {
            editingText = false
        }
    }

    // The step buttons are part of the horizontal padding.
    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            contentItem.implicitWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             StyleConstants.spinBoxMinimumContentHeight + topPadding + bottomPadding,
                             up.implicitIndicatorHeight, down.implicitIndicatorHeight)

    topPadding: StyleConstants.spinBoxVerticalPadding + StyleConstants.fieldBorderWidth
    bottomPadding: StyleConstants.spinBoxVerticalPadding + StyleConstants.fieldBorderWidth
    leftPadding: StyleConstants.fieldBorderWidth
                 + (control.mirrored ? (up.indicator ? up.indicator.width : 0)
                                     : (down.indicator ? down.indicator.width : 0))
    rightPadding: StyleConstants.fieldBorderWidth
                  + (control.mirrored ? (down.indicator ? down.indicator.width : 0)
                                      : (up.indicator ? up.indicator.width : 0))

    validator: DoubleValidator {
        locale: control.locale.name
        bottom: Math.min(control.from, control.to)
        top: Math.max(control.from, control.to)
        decimals: control.decimals
    }

    valueFromText: function(text, locale) {
        if (text.trim().length === 0 || !input.acceptableInput)
            return control.value
        return Number.fromLocaleString(locale, text)
    }

    onValueChanged: {
        if (internal.editingText && !internal.emittingLiveValue)
            internal.finishTextEdit()
    }

    onValueModified: internal.finishTextEdit()

    onVisibleChanged: {
        if (!control.visible)
            internal.finishTextEdit()
    }

    onLiveEditChanged: {
        if (!control.liveEdit)
            internal.finishTextEdit()
    }

    up.onPressedChanged: {
        if (control.up.pressed)
            internal.finishTextEdit()
    }

    down.onPressedChanged: {
        if (control.down.pressed)
            internal.finishTextEdit()
    }

    contentItem: TextInput {
        id: input

        z: 2
        clip: width < implicitWidth

        font: control.font
        color: Theme.tokens.textSecondary
        opacity: control.enabled ? 1.0 : StyleConstants.disabledOpacity
        selectionColor: Theme.tokens.accent
        selectedTextColor: Theme.tokens.accentText
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter

        readOnly: !control.editable
        validator: control.validator
        inputMethodHints: control.inputMethodHints

        onTextEdited: {
            if (!control.liveEdit)
                return
            internal.editingText = true
            if (input.acceptableInput) {
                internal.emittingLiveValue = true
                try {
                    control.liveValueEdited(control.valueFromText(input.text, control.locale))
                } finally {
                    internal.emittingLiveValue = false
                }
            }
        }

        onEditingFinished: internal.finishTextEdit()

        onActiveFocusChanged: {
            if (!input.activeFocus)
                internal.finishTextEdit()
        }

        Keys.onPressed: event => {
            event.accepted = false
            if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                internal.finishTextEdit()
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                       && !input.acceptableInput) {
                internal.finishTextEdit()
            }
        }
    }

    Binding {
        target: input
        property: "text"
        value: control.displayText
        when: !internal.editingText
        restoreMode: Binding.RestoreNone
    }

    WheelHandler {
        enabled: control.liveEdit && control.wheelEnabled
        blocking: false
        onWheel: event => {
            internal.finishTextEdit()
            event.accepted = false
        }
    }

    up.indicator: SpinStepIndicator {
        x: control.mirrored ? StyleConstants.fieldBorderWidth
                            : control.width - width - StyleConstants.fieldBorderWidth
        y: StyleConstants.fieldBorderWidth
        height: control.height - 2 * StyleConstants.fieldBorderWidth
        icon: FluentIcons.ChevronUp20
        pressed: control.up.pressed
        hovered: control.up.hovered
        enabled: control.enabled
                 && (control.wrap || control.value < Math.max(control.from, control.to))
    }

    down.indicator: SpinStepIndicator {
        x: control.mirrored ? control.width - width - StyleConstants.fieldBorderWidth
                            : StyleConstants.fieldBorderWidth
        y: StyleConstants.fieldBorderWidth
        height: control.height - 2 * StyleConstants.fieldBorderWidth
        icon: FluentIcons.ChevronDown20
        pressed: control.down.pressed
        hovered: control.down.hovered
        enabled: control.enabled
                 && (control.wrap || control.value > Math.min(control.from, control.to))
    }

    background: FieldBackground {
        implicitWidth: StyleConstants.comboImplicitWidth
        fieldEnabled: control.enabled
        hovered: control.hovered
        focused: control.activeFocus
    }
}
