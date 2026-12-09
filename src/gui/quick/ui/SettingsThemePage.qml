import QtQuick
import QtQuick.Layouts
import wynpix.style

// Settings page "Theme": theme mode and custom accent, window and thumbnail
// bar opacity, black background. The theme mode, the accent, the black
// background and the thumbnail bar opacity are previewed at once (on
// release while the slider is dragged).
SettingsPage {
    id: root

    required property SettingsEditorModel editor

    readonly property int opacityLabelWidth: 140
    readonly property int swatchWidth: 40
    readonly property int swatchHeight: 22

    title: qsTranslate("SettingsDialog", "Theme")

    SettingsSection {
        RowLayout {
            spacing: StyleConstants.dialogSpacing

            Label {
                text: qsTranslate("SettingsDialog", "Theme mode:")
            }
            SettingsComboBox {
                options: root.editor.themeModes
                value: root.editor.theme.themeMode
                onPicked: value => root.editor.setThemeMode(value)
            }
        }
        RowLayout {
            spacing: StyleConstants.dialogPadding

            CheckBox {
                text: qsTranslate("SettingsDialog", "Use custom accent")
                checked: root.editor.theme.customAccent
                onToggled: root.editor.setCustomAccent(checked)
            }
            Button {
                id: accentButton

                enabled: root.editor.theme.customAccent
                Accessible.name: qsTranslate("SettingsDialog", "Accent color")
                ToolTip {
                    text: qsTranslate("SettingsDialog", "Accent color")
                    visible: accentButton.hovered
                }
                contentItem: Rectangle {
                    implicitWidth: root.swatchWidth
                    implicitHeight: root.swatchHeight
                    radius: StyleConstants.controlRadius
                    color: root.editor.theme.accentColor
                    opacity: accentButton.enabled ? 1.0 : StyleConstants.disabledOpacity
                }
                onClicked: accentDialog.openWith(root.editor.theme.accentColor)
            }
        }
    }

    SettingsSection {
        title: qsTranslate("SettingsDialog", "Other window tweaks")

        SettingsSliderRow {
            label: qsTranslate("SettingsDialog", "Window opacity:")
            labelWidth: root.opacityLabelWidth
            range: root.editor.ranges.opacity
            value: root.editor.theme.backgroundOpacityPercent
            valueText: root.editor.percentText(value)
            onMoved: value => root.editor.theme.backgroundOpacityPercent = value
        }
        SettingsSliderRow {
            id: thumbnailOpacityRow

            label: qsTranslate("SettingsDialog", "Thumbnail bar opacity:")
            labelWidth: root.opacityLabelWidth
            range: root.editor.ranges.opacity
            value: root.editor.theme.thumbnailOpacityPercent
            valueText: root.editor.percentText(value)
            onMoved: value => root.editor.setThumbnailOpacityPercent(value, !thumbnailOpacityRow.pressed)
            onReleased: value => root.editor.setThumbnailOpacityPercent(value, true)
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Use black for background and thumbnail bar")
            checked: root.editor.theme.useBlackBackground
            onToggled: root.editor.setUseBlackBackground(checked)
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Show opaque background in fullscreen")
            enabled: root.editor.theme.backgroundOpacityPercent < root.editor.ranges.opacity.to
            checked: root.editor.theme.opaqueFullscreenBackground
            onToggled: root.editor.theme.opaqueFullscreenBackground = checked
        }
    }

    SettingsSection {
        RowLayout {
            spacing: StyleConstants.dialogSpacing

            Label {
                text: qsTranslate("SettingsDialog", "Text rendering:")
            }
            SettingsComboBox {
                options: root.editor.textRenderTypes
                value: root.editor.theme.textRenderType
                onPicked: value => root.editor.theme.textRenderType = value
            }
            SettingsNote {
                text: qsTranslate("SettingsDialog", "Requires application restart")
            }
        }
    }

    AccentColorDialog {
        id: accentDialog

        transientParent: root.Window.window
        onColorAccepted: picked => root.editor.setAccentColor(picked)
    }
}
