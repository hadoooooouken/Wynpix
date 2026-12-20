import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import wynpix.style

// Settings page "Advanced": preloading, the thumbnailer and its cache,
// saving, confirmations, multiple instances and the memory limit.
SettingsPage {
    id: root

    required property SettingsEditorModel editor

    readonly property int sliderLabelWidth: 260
    readonly property int spinBoxWidth: 110

    title: qsTranslate("SettingsDialog", "Advanced")

    SettingsSection {
        CheckBox {
            id: preloaderBox

            text: qsTranslate("SettingsDialog", "Use preloader (recommended)")
            checked: root.editor.advanced.usePreloader
            onToggled: root.editor.advanced.usePreloader = checked

            ToolTip {
                text: qsTranslate("SettingsDialog", "Preload the next/previous image.\nResults in a much faster image switching (at the expense of wasting more RAM).")
                visible: preloaderBox.hovered
            }
        }
        SettingsNote {
            text: qsTranslate("SettingsDialog", "Load adjacent images in background")
        }
        SettingsSliderRow {
            label: qsTranslate("SettingsDialog", "Thumbnailer thread count:")
            labelWidth: root.sliderLabelWidth
            range: root.editor.ranges.thumbnailerThreads
            value: root.editor.advanced.thumbnailerThreads
            valueText: value.toString()
            onMoved: value => root.editor.advanced.thumbnailerThreads = value
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Use thumbnail cache (recommended)")
            checked: root.editor.advanced.useThumbnailCache
            onToggled: root.editor.advanced.useThumbnailCache = checked
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: StyleConstants.dialogSpacing

            SettingsSliderRow {
                Layout.fillWidth: false
                fillRow: false
                label: qsTranslate("SettingsDialog", "Thumbnail cache resolution:")
                labelWidth: root.sliderLabelWidth
                range: root.editor.ranges.thumbnailResolution
                value: root.editor.advanced.thumbnailResolution
                valueText: root.editor.thumbnailResolutionText(value)
                onMoved: value => root.editor.advanced.thumbnailResolution = value
            }
            CheckBox {
                id: autoResolutionBox

                text: qsTranslate("SettingsDialog", "Auto")
                checked: root.editor.advanced.autoThumbnailResolution
                onToggled: root.editor.advanced.autoThumbnailResolution = checked

                ToolTip {
                    text: qsTranslate("SettingsDialog", "Automatically match tile resolution (1:1) up to 2048 px, using the slider value as the minimum")
                    visible: autoResolutionBox.hovered
                }
            }
            Item {
                Layout.fillWidth: true
            }
        }
        RowLayout {
            spacing: StyleConstants.dialogSpacing

            Label {
                Layout.preferredWidth: root.sliderLabelWidth
                text: qsTranslate("SettingsDialog", "Thumbnail cache size limit:")
            }
            SpinBox {
                id: cacheSizeBox

                Layout.preferredWidth: root.spinBoxWidth
                from: root.editor.ranges.thumbnailCacheSize.from
                to: root.editor.ranges.thumbnailCacheSize.to
                stepSize: root.editor.ranges.thumbnailCacheSize.step
                value: root.editor.advanced.thumbnailCacheMaxSizeMB
                editable: true
                textFromValue: value => value === cacheSizeBox.from
                               ? qsTranslate("SettingsDialog", "Unlimited") : value + " MB"
                valueFromText: text => text === qsTranslate("SettingsDialog", "Unlimited")
                               ? cacheSizeBox.from : parseInt(text, 10)
                onValueModified: root.editor.advanced.thumbnailCacheMaxSizeMB = cacheSizeBox.value
            }
        }
        RowLayout {
            spacing: StyleConstants.dialogSpacing

            Label {
                Layout.preferredWidth: root.sliderLabelWidth
                text: qsTranslate("SettingsDialog", "Current cache size:")
            }
            Label {
                text: root.editor.thumbnailCacheSizeText
            }
            Button {
                text: qsTranslate("SettingsDialog", "Clear")
                onClicked: root.editor.clearThumbnailCache()
            }
        }
        Label {
            text: qsTranslate("SettingsDialog", "Exclude paths from caching (separated by semicolon ';'):")
        }
        TextField {
            id: excludedPathsField

            Layout.fillWidth: true
            text: root.editor.advanced.excludedCachePaths
            onTextEdited: root.editor.advanced.excludedCachePaths = text

            ToolTip {
                // The example paths are an argument: lupdate drops the
                // backslashes of QML string literals from the text it extracts.
                text: qsTranslate("SettingsDialog", "Paths to folders that should not be cached, separated by ';'.\nExample: %1")
                      .arg("D:\\Downloads; E:\\Pictures")
                visible: excludedPathsField.hovered
            }
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Unload off-screen thumbnails")
            checked: root.editor.advanced.unloadThumbs
            onToggled: root.editor.advanced.unloadThumbs = checked
        }
        SettingsNote {
            text: qsTranslate("SettingsDialog", "Dynamically unload items to save memory")
        }
    }

    SettingsSection {
        title: qsTranslate("SettingsDialog", "Saving")

        CheckBox {
            text: qsTranslate("SettingsDialog", "Show save overlay when editing images")
            checked: root.editor.advanced.showSaveOverlay
            onToggled: root.editor.advanced.showSaveOverlay = checked
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Skip save overlay for rotate/flip only")
            enabled: root.editor.advanced.showSaveOverlay
            checked: root.editor.advanced.skipSaveOverlayForOrientationEdits
            onToggled: root.editor.advanced.skipSaveOverlayForOrientationEdits = checked
        }
        SettingsSliderRow {
            label: qsTranslate("SettingsDialog", "JPEG save quality:")
            labelWidth: root.sliderLabelWidth
            range: root.editor.ranges.quality
            value: root.editor.advanced.jpegQuality
            valueText: root.editor.percentText(value)
            onMoved: value => root.editor.advanced.jpegQuality = value
        }
        SettingsSliderRow {
            label: qsTranslate("SettingsDialog", "Modern formats quality (WebP, JXL, AVIF):")
            labelWidth: root.sliderLabelWidth
            range: root.editor.ranges.quality
            value: root.editor.advanced.modernQuality
            valueText: root.editor.percentText(value)
            onMoved: value => root.editor.advanced.modernQuality = value
        }
        SettingsSliderRow {
            label: qsTranslate("SettingsDialog", "PNG compression level:")
            labelWidth: root.sliderLabelWidth
            range: root.editor.ranges.pngCompression
            value: root.editor.advanced.pngCompression
            valueText: root.editor.pngCompressionText(value)
            onMoved: value => root.editor.advanced.pngCompression = value
        }
    }

    SettingsSection {
        CheckBox {
            text: qsTranslate("SettingsDialog", "Confirm moving to trash")
            checked: root.editor.advanced.confirmTrash
            onToggled: root.editor.advanced.confirmTrash = checked
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Confirm file delete (!)")
            checked: root.editor.advanced.confirmDelete
            onToggled: root.editor.advanced.confirmDelete = checked
        }
        CheckBox {
            text: qsTranslate("SettingsDialog", "Allow multiple instances")
            checked: root.editor.advanced.multiInstance
            onToggled: root.editor.advanced.multiInstance = checked
        }
        RowLayout {
            spacing: StyleConstants.dialogSpacing

            Label {
                text: qsTranslate("SettingsDialog", "Memory allocation limit per image, MB:")
            }
            SpinBox {
                id: memoryBox

                Layout.preferredWidth: root.spinBoxWidth
                from: root.editor.ranges.memoryLimit.from
                to: root.editor.ranges.memoryLimit.to
                stepSize: root.editor.ranges.memoryLimit.step
                value: root.editor.advanced.memoryLimitMB
                editable: true
                onValueModified: root.editor.advanced.memoryLimitMB = memoryBox.value
            }
        }
    }

    SettingsSection {
        title: qsTranslate("SettingsDialog", "Video")

        CheckBox {
            id: showVideoFilesBox

            text: qsTranslate("SettingsDialog", "Show video files")
            checked: root.editor.advanced.showVideoFiles
            onToggled: root.editor.advanced.showVideoFiles = checked
        }
        RowLayout {
            id: videoPlayerRow

            Layout.fillWidth: true
            spacing: StyleConstants.dialogSpacing
            enabled: root.editor.advanced.showVideoFiles

            Label {
                text: qsTranslate("SettingsDialog", "Video player:")
            }
            TextField {
                id: videoPlayerPathField

                Layout.fillWidth: true
                text: root.editor.advanced.videoPlayerPath
                placeholderText: qsTranslate("SettingsDialog", "System default")
                onTextEdited: root.editor.advanced.videoPlayerPath = text

                // Keep the editable field synchronized with model updates
                // (Clear, FileDialog selection, Cancel/reopen) without
                // breaking QML bindings via imperative button assignments.
                Connections {
                    target: root.editor

                    function onAdvancedChanged() {
                        const path = root.editor.advanced.videoPlayerPath;
                        if (videoPlayerPathField.text !== path)
                            videoPlayerPathField.text = path;
                    }
                }
            }
            Button {
                id: videoPlayerBrowseButton

                text: qsTranslate("SettingsDialog", "Browse...")
                onClicked: videoPlayerDialog.open()
            }
            Button {
                id: videoPlayerClearButton

                text: qsTranslate("SettingsDialog", "Clear")
                onClicked: root.editor.advanced.videoPlayerPath = ""
            }
        }
    }

    FileDialog {
        id: videoPlayerDialog

        title: root.editor.videoPlayerDialogTitle
        nameFilters: root.editor.videoPlayerFilters
        fileMode: FileDialog.OpenFile
        onAccepted: root.editor.setVideoPlayerFile(videoPlayerDialog.selectedFile)
    }
}
