pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import wynpix.bridges

// Combo box: the flat rounded field ProxyStyle draws for plain QComboBoxes,
// with a chevron glyph, and a list popup on the widget surface whose rows
// follow the mouse (highlightOnHover).
T.ComboBox {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             implicitIndicatorHeight + topPadding + bottomPadding)

    topPadding: topInset + StyleConstants.comboVerticalPadding
    bottomPadding: bottomInset + StyleConstants.comboVerticalPadding
    leftPadding: leftInset + StyleConstants.comboHorizontalPadding
                 + (control.mirrored && indicator ? indicator.width + spacing : 0)
    rightPadding: rightInset + StyleConstants.comboHorizontalPadding
                  + (!control.mirrored && indicator ? indicator.width + spacing : 0)
    spacing: StyleConstants.indicatorSpacing
    highlightOnHover: true

    delegate: ItemDelegate {
        required property var model
        required property int index

        // Clear of the scroll bar, which lies over the list's right edge.
        width: ListView.view.width
               - (ListView.view.visibleArea.heightRatio < 1.0 ? StyleConstants.scrollBarThickness : 0)
        text: model[control.textRole]
        font.weight: control.currentIndex === index ? Theme.fonts.bodyStrong.weight
                                                    : Theme.fonts.body.weight
        highlighted: control.highlightedIndex === index
        hoverEnabled: control.hoverEnabled
    }

    indicator: IconGlyph {
        x: control.mirrored ? control.leftInset + StyleConstants.comboHorizontalPadding
                            : control.width - width - control.rightInset - StyleConstants.comboHorizontalPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        icon: FluentIcons.ChevronDown12
        size: StyleConstants.chevronSize
        opacity: control.enabled ? 1.0 : StyleConstants.disabledOpacity
    }

    contentItem: T.TextField {
        text: control.editable ? control.editText : control.displayText

        enabled: control.editable
        autoScroll: control.editable
        readOnly: control.down
        inputMethodHints: control.inputMethodHints
        validator: control.validator
        selectByMouse: control.selectTextByMouse

        font: control.font
        color: Theme.tokens.textPrimary
        opacity: control.enabled ? 1.0 : StyleConstants.disabledOpacity
        selectionColor: Theme.tokens.accent
        selectedTextColor: Theme.tokens.accentText
        verticalAlignment: Text.AlignVCenter
    }

    background: FieldBackground {
        implicitWidth: StyleConstants.comboImplicitWidth
        implicitHeight: Theme.metrics.buttonHeight
        restBorderWidth: StyleConstants.comboBorderWidth
        fieldEnabled: control.enabled
        hovered: control.hovered
        pressed: control.down || control.popup.visible
        // An editable combo box is a text entry and rings like TextField;
        // a plain one rings for keyboard focus only, like Button.
        focused: control.editable ? control.activeFocus : control.visualFocus
    }

    popup: T.Popup {
        x: control.leftInset
        y: control.height - control.bottomInset + StyleConstants.comboPopupGap
        width: control.width - control.leftInset - control.rightInset
        // An explicit height is never shrunk by the margins, so it is capped
        // to the window here; a longer list then scrolls inside the popup
        // instead of being cut off by the window edge.
        height: Math.min(contentItem.implicitHeight + topPadding + bottomPadding,
                         control.Window.height - topMargin - bottomMargin)
        topMargin: StyleConstants.popupListPadding
        bottomMargin: StyleConstants.popupListPadding
        padding: StyleConstants.popupListPadding
        font: control.font

        contentItem: ListView {
            id: popupList

            clip: true
            implicitHeight: contentHeight
            model: control.delegateModel
            currentIndex: control.highlightedIndex
            highlightMoveDuration: 0

            T.ScrollBar.vertical: ScrollBar {}

            DialogWheelScroller {
                flickable: popupList
            }
        }

        background: PopupBackground {
            radius: Theme.metrics.contextMenuBorderRadius
        }
    }
}
