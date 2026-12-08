import QtQuick
import QtQuick.Layouts
import wynpix.bridges
import wynpix.style

// Name collision question of a copy or move: offers Keep both (auto-rename),
// manual Rename, Replace (or Merge), Skip (for multi-item operations), and
// Cancel. Keep both is the default action on Enter (or Replace for folders);
// Escape and the close button cancel the operation.
DialogWindow {
    id: root

    required property FileReplaceDialogModel dialog

    readonly property int minimumDialogWidth: 420
    readonly property int maximumPathWidth: 600
    readonly property int comparisonCardWidth: 220
    readonly property int previewHeight: 110
    readonly property int previewFallbackIconSize: 32
    readonly property int previewDecodeScale: 2

    property bool renameMode: false

    function enterRenameMode() {
        if (!root.dialog.canRename)
            return;
        root.renameMode = true;
        renameField.text = root.dialog.suggestedName;
        root.dialog.setRenameText(renameField.text);
        renameField.forceActiveFocus();
        renameField.select(0, root.dialog.renameSelectionEnd);
    }

    function exitRenameMode() {
        root.renameMode = false;
        shortcutScope.forceActiveFocus();
    }

    title: {
        switch (root.dialog.collision) {
        case FileReplaceDialogModel.DirectoryOverDirectory:
            return qsTr("Directory already exists");
        case FileReplaceDialogModel.FileOverDirectory:
        case FileReplaceDialogModel.DirectoryOverFile:
            return qsTr("Destination already exists");
        default:
            return qsTr("File already exists");
        }
    }
    initialFocusItem: shortcutScope
    visible: root.dialog.open
    minimumContentWidth: root.minimumDialogWidth - 2 * StyleConstants.dialogPadding

    onAcceptRequested: {
        if (root.renameMode) {
            if (root.dialog.canAcceptRename)
                root.dialog.renameTo(renameField.text);
            return;
        }
        if (root.dialog.canKeepBoth)
            root.dialog.keepBoth(applyAll.checked);
        else
            root.dialog.replace(applyAll.checked);
    }
    onDismissRequested: root.dialog.cancel()

    onVisibleChanged: {
        if (root.visible) {
            applyAll.checked = false;
            root.renameMode = false;
            renameField.text = root.dialog.suggestedName;
        } else {
            root.renameMode = false;
        }
    }

    Item {
        id: shortcutScope

        Layout.fillWidth: true
        implicitHeight: contentColumn.implicitHeight
        implicitWidth: contentColumn.implicitWidth
        focus: !root.renameMode

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape && root.renameMode) {
                event.accepted = true;
                root.exitRenameMode();
                return;
            }
            if (renameField.activeFocus || event.modifiers !== Qt.NoModifier)
                return;
            switch (event.key) {
            case Qt.Key_K:
                if (root.dialog.canKeepBoth && !root.renameMode) {
                    event.accepted = true;
                    root.dialog.keepBoth(applyAll.checked);
                }
                break;
            case Qt.Key_R:
                if (root.dialog.canRename && !root.renameMode) {
                    event.accepted = true;
                    root.enterRenameMode();
                }
                break;
            case Qt.Key_O:
                if (!root.renameMode) {
                    event.accepted = true;
                    root.dialog.replace(applyAll.checked);
                }
                break;
            case Qt.Key_S:
                if (root.dialog.multiple && !root.renameMode) {
                    event.accepted = true;
                    root.dialog.skip(applyAll.checked);
                }
                break;
            case Qt.Key_A:
                if (root.dialog.multiple && !root.renameMode) {
                    event.accepted = true;
                    applyAll.checked = !applyAll.checked;
                }
                break;
            default:
                break;
            }
        }

        ColumnLayout {
            id: contentColumn

            anchors.fill: parent
            spacing: StyleConstants.dialogSpacing

            Label {
                Layout.fillWidth: true
                text: {
                    switch (root.dialog.collision) {
                    case FileReplaceDialogModel.DirectoryOverDirectory:
                        return qsTr("Merge directories?");
                    case FileReplaceDialogModel.FileOverDirectory:
                        return qsTr("There is a folder with that name. Replace?");
                    case FileReplaceDialogModel.DirectoryOverFile:
                        return qsTr("There is a file with that name. Replace?");
                    default:
                        return qsTr("A file with the same name already exists in the destination.");
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: root.dialog.hasComparison
                spacing: StyleConstants.dialogSpacing

                Repeater {
                    model: [
                        {
                            heading: qsTr("Source"),
                            pathText: root.dialog.source,
                            imageUrl: root.dialog.sourceUrl,
                            isImage: root.dialog.sourceIsImage,
                            summary: root.dialog.sourceSummary
                        },
                        {
                            heading: qsTr("Existing"),
                            pathText: root.dialog.destination,
                            imageUrl: root.dialog.destinationUrl,
                            isImage: root.dialog.destinationIsImage,
                            summary: root.dialog.destinationSummary
                        }
                    ]

                    delegate: Rectangle {
                        required property var modelData

                        Layout.fillWidth: true
                        Layout.preferredWidth: root.comparisonCardWidth
                        implicitHeight: cardLayout.implicitHeight + 2 * StyleConstants.popupPadding
                        color: Theme.tokens.surfaceCard
                        border.color: Theme.tokens.strokeSubtle
                        border.width: 1
                        radius: StyleConstants.itemRadius

                        ColumnLayout {
                            id: cardLayout

                            anchors.fill: parent
                            anchors.margins: StyleConstants.popupPadding
                            spacing: StyleConstants.dialogSpacing

                            Label {
                                text: modelData.heading
                                font: Theme.fonts.bodyStrong
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.preferredHeight: root.previewHeight

                                Image {
                                    id: previewImage

                                    anchors.fill: parent
                                    visible: modelData.isImage && status === Image.Ready
                                    source: modelData.isImage ? modelData.imageUrl : ""
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: true
                                    autoTransform: true
                                    cache: false
                                    sourceSize.width: root.comparisonCardWidth * root.previewDecodeScale
                                    sourceSize.height: root.previewHeight * root.previewDecodeScale
                                }

                                IconGlyph {
                                    anchors.centerIn: parent
                                    visible: !modelData.isImage || previewImage.status !== Image.Ready
                                    icon: FluentIcons.DocumentView20
                                    size: root.previewFallbackIconSize
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                visible: modelData.summary.length > 0
                                text: modelData.summary
                                textFormat: Text.PlainText
                                font: Theme.fonts.caption
                                color: Theme.tokens.textSecondary
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                text: modelData.pathText
                                textFormat: Text.PlainText
                                font: Theme.fonts.caption
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: !root.dialog.hasComparison
                spacing: StyleConstants.dialogSpacing

                Label {
                    text: qsTr("Source:")
                    font: Theme.fonts.bodyStrong
                }

                Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: root.maximumPathWidth
                    text: root.dialog.source
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                }

                Label {
                    text: qsTr(">>>")
                }

                Label {
                    text: qsTr("Destination:")
                    font: Theme.fonts.bodyStrong
                }

                Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: root.maximumPathWidth
                    text: root.dialog.destination
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.renameMode && root.dialog.canRename
                spacing: StyleConstants.dialogSpacing

                Label {
                    text: qsTr("New name:")
                    font: Theme.fonts.bodyStrong
                }

                TextField {
                    id: renameField

                    objectName: "renameField"
                    Layout.fillWidth: true
                    onTextChanged: root.dialog.setRenameText(text)
                }

                Label {
                    objectName: "renameErrorLabel"
                    Layout.fillWidth: true
                    visible: root.dialog.renameError.length > 0
                    text: root.dialog.renameError
                    textFormat: Text.PlainText
                    font: Theme.fonts.caption
                    color: Theme.tokens.statusError
                    wrapMode: Text.Wrap
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: StyleConstants.dialogSpacing
                spacing: StyleConstants.dialogButtonSpacing

                CheckBox {
                    id: applyAll

                    visible: root.dialog.multiple && !root.renameMode
                    text: qsTr("Apply to all")
                }

                Item {
                    Layout.fillWidth: true
                }

                Button {
                    objectName: "keepBothButton"
                    visible: root.dialog.canKeepBoth && !root.renameMode
                    text: qsTr("Keep both")
                    highlighted: root.dialog.canKeepBoth && !root.renameMode
                    onClicked: root.dialog.keepBoth(applyAll.checked)
                }

                Button {
                    objectName: "renameButton"
                    visible: root.dialog.canRename && !root.renameMode
                    text: qsTr("Rename")
                    onClicked: root.enterRenameMode()
                }

                Button {
                    objectName: "confirmRenameButton"
                    visible: root.renameMode
                    enabled: root.dialog.canAcceptRename
                    text: qsTr("Rename")
                    highlighted: root.renameMode
                    onClicked: root.dialog.renameTo(renameField.text)
                }

                Button {
                    objectName: "backButton"
                    visible: root.renameMode
                    text: qsTr("Back")
                    onClicked: root.exitRenameMode()
                }

                Button {
                    objectName: "replaceButton"
                    visible: !root.renameMode
                    text: root.dialog.collision === FileReplaceDialogModel.DirectoryOverDirectory
                          ? qsTr("Merge")
                          : qsTr("Replace")
                    highlighted: !root.dialog.canKeepBoth && !root.renameMode
                    onClicked: root.dialog.replace(applyAll.checked)
                }

                Button {
                    objectName: "skipButton"
                    visible: root.dialog.multiple && !root.renameMode
                    text: qsTr("Skip")
                    onClicked: root.dialog.skip(applyAll.checked)
                }

                Button {
                    objectName: "cancelButton"
                    text: qsTr("Cancel")
                    onClicked: root.dialog.cancel()
                }
            }
        }
    }
}
