import QtQuick
import QtTest
import wynpix.bridges
import wynpix.style
import wynpix.ui
import wynpix.tests

// The overlay layer over the Fixture's OverlayCoordinator: every overlay is
// created on first use and reachable from its request, the keyboard overlays
// take the focus, the folder view closes the document overlays, and the
// overlays report their requests. The layer is a sibling of the TestCase,
// which is not visible and would not get input.
Item {
    id: root

    width: 800
    height: 600

    FocusScope {
        id: viewer

        anchors.fill: parent
        focus: !Fixture.overlays.keyboardOverlayOpen
    }

    OverlayLayer {
        id: layer

        anchors.fill: parent
        coordinator: Fixture.overlays
        focus: Fixture.overlays.keyboardOverlayOpen
    }

    TestCase {
        id: testCase

        // Loader order in OverlayLayer.qml.
        readonly property int infoBarLoader: 0
        readonly property int controlsLoader: 1
        readonly property int pageNavigationLoader: 2
        readonly property int animationPlaybackLoader: 3
        readonly property int imageInfoLoader: 4
        readonly property int colorAdjustmentsLoader: 5
        readonly property int casSettingsLoader: 6
        readonly property int saveConfirmLoader: 7
        readonly property int copyLoader: 8
        readonly property int renameLoader: 9
        readonly property int pageOverviewLoader: 10
        readonly property int messageLoader: 11
        readonly property int loaderCount: 12

        readonly property int messageTimeout: 3000
        readonly property int chromeTimeout: 4000

        name: "Overlays"
        when: windowShown

        SignalSpy {
            id: controlsCloseSpy

            target: Fixture.overlays.fullscreenChrome
            signalName: "closeWindowRequested"
        }

        function loader(index) {
            return layer.children[index];
        }

        // Waits for the asynchronous creation of the overlay of loader index.
        function overlay(index) {
            const item = loader(index);
            tryVerify(() => item.status === Loader.Ready, messageTimeout,
                      "overlay " + index + " was not created");
            return item.item;
        }

        function findText(item, text) {
            if (item.text === text && item.visible)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findText(item.children[i], text);
                if (found)
                    return found;
            }
            return null;
        }

        function findObject(item, objectName) {
            if (item.objectName === objectName)
                return item;
            for (let i = 0; i < item.children.length; ++i) {
                const found = findObject(item.children[i], objectName);
                if (found)
                    return found;
            }
            return null;
        }

        function initTestCase() {
            Fixture.setShortcut("exit", "");
        }

        function init() {
            Fixture.showTestImage(400, 300);
            Fixture.overlays.colorAdjustmentsEditor.resetAll();
        }

        function cleanup() {
            Fixture.closeOverlays();
            Fixture.setFolderViewActive(false);
            Fixture.setFullscreen(false);
            mouseMove(root, root.width / 2, root.height / 2);
        }

        // Runs first (alphabetical order): nothing was requested yet.
        function test_aaNothingIsCreatedAtStartup() {
            compare(layer.children.length, loaderCount);
            for (let i = 0; i < loaderCount; ++i)
                verify(loader(i).item === null, "overlay " + i + " exists at startup");
        }

        function test_messageShowsAndFades() {
            Fixture.showMessage("Hello");
            const message = overlay(messageLoader);
            verify(findText(message, "Hello") !== null);
            verify(Fixture.overlays.messages.visible);
            tryCompare(Fixture.overlays.messages, "visible", false, messageTimeout);
            tryVerify(() => findText(message, "Hello") === null, messageTimeout);
        }

        function test_messageActionButtonClicksAndHides() {
            Fixture.clearInputLog();
            Fixture.setShortcut("undoTrash", "Ctrl+Z");
            Fixture.showActionMessage("Moved to trash", "Undo", "undoTrash");
            const message = overlay(messageLoader);
            const undoText = findText(message, "Undo");
            verify(undoText !== null);
            verify(Fixture.overlays.messages.visible);
            mouseClick(undoText);
            compare(Fixture.lastInvoked, "undoTrash");
            tryCompare(Fixture.overlays.messages, "visible", false, messageTimeout);
        }

        function test_imageInfoListsMetadata() {
            Fixture.setMetadataEntries(3);
            Fixture.toggleImageInfo();
            const info = overlay(imageInfoLoader);
            verify(info.visible);
            verify(findText(info, "Name 2") !== null);
            verify(findText(info, "Value 0") !== null);

            Fixture.setMetadataEntries(0);
            verify(findText(info, "<no metadata found>") !== null);

            Fixture.toggleImageInfo();
            verify(!info.visible);
        }

        function test_folderViewHidesAndRestoresImageInfo() {
            Fixture.toggleImageInfo();
            const info = overlay(imageInfoLoader);
            Fixture.setFolderViewActive(true);
            verify(!info.visible);
            Fixture.toggleImageInfo();
            verify(!Fixture.overlays.imageInfo.open, "image info opened in folder view");
            Fixture.setFolderViewActive(false);
            verify(info.visible);
        }

        function test_copyTakesFocusAndDigitsPickFolders() {
            Fixture.toggleCopy();
            const copy = overlay(copyLoader);
            verify(copy.visible);
            verify(findText(copy, "Copy to...") !== null);
            tryVerify(() => copy.activeFocus);

            keyClick(Qt.Key_2);
            compare(Fixture.lastFileRequest, "copy:C:/fixture/second");

            Fixture.clearInputLog();
            keyClick(Qt.Key_Right);
            compare(Fixture.lastKey, Qt.Key_Right);

            Fixture.toggleMove();
            verify(copy.visible);
            verify(findText(copy, "Move to...") !== null);
            keyClick(Qt.Key_1);
            compare(Fixture.lastFileRequest, "move:C:/fixture/first");

            Fixture.toggleMove();
            verify(!copy.visible);
            tryVerify(() => viewer.activeFocus);
        }

        function test_copyRowClickRequestsTheFolder() {
            Fixture.toggleCopy();
            const copy = overlay(copyLoader);
            const row = findText(copy, "third");
            verify(row !== null);
            mouseClick(row);
            compare(Fixture.lastFileRequest, "copy:C:/fixture/third");
        }

        function test_renameEditsTheBaseName() {
            Fixture.toggleRename("photo.jpg");
            const rename = overlay(renameLoader);
            verify(rename.visible);
            tryVerify(() => rename.activeFocus);
            const field = findText(rename, "photo.jpg");
            verify(field !== null);
            compare(field.selectedText, "photo");

            keyClick(Qt.Key_X);
            keyClick(Qt.Key_Return);
            compare(Fixture.lastFileRequest, "rename:x.jpg");
            verify(!Fixture.overlays.rename.open);
        }

        function test_renameEscapeCancelsAndEmptyIsRejected() {
            Fixture.toggleRename("photo.jpg");
            const rename = overlay(renameLoader);
            tryVerify(() => rename.activeFocus);
            keyClick(Qt.Key_A, Qt.ControlModifier);
            keyClick(Qt.Key_Delete);
            keyClick(Qt.Key_Return);
            verify(Fixture.overlays.rename.open, "an empty name was accepted");
            keyClick(Qt.Key_Escape);
            verify(!Fixture.overlays.rename.open);
            compare(Fixture.lastFileRequest, "");
        }

        function test_colorAdjustmentsOpenAtThePointer() {
            Fixture.pointerMoved(Qt.point(100, 120));
            Fixture.toggleColorAdjustments();
            const adjustments = overlay(colorAdjustmentsLoader);
            verify(adjustments.visible);
            const title = findText(adjustments, "Color adjustments");
            verify(title !== null);
            const origin = title.mapToItem(root, 0, 0);
            verify(origin.x >= 100 && origin.x < 200, "panel x " + origin.x);
            verify(origin.y >= 120 && origin.y < 170, "panel y " + origin.y);
            verify(findText(adjustments, "+0.00") !== null);
            Fixture.toggleColorAdjustments();
            verify(!adjustments.visible);
        }

        function test_colorAdjustmentSliderDoubleClickResetsAfterSliderInput() {
            Fixture.toggleColorAdjustments();
            const adjustments = overlay(colorAdjustmentsLoader);
            const slider = findObject(adjustments, "adjustmentSlider_1");
            const label = findObject(adjustments, "adjustmentLabel_1");
            const valueText = findObject(adjustments, "adjustmentValue_1");
            verify(slider !== null);
            verify(label !== null);
            verify(valueText !== null);

            mouseClick(slider, slider.width - 1, slider.height / 2);
            tryVerify(() => slider.value > 100);

            Fixture.overlays.colorAdjustmentsEditor.setValue(1, 150);
            compare(slider.value, 150);

            mouseDoubleClickSequence(slider, slider.width / 2, slider.height / 2);

            tryCompare(slider, "value", 0);
            verify(findText(adjustments, "+0.00") !== null);

            Fixture.overlays.colorAdjustmentsEditor.setValue(1, 150);
            mouseDoubleClickSequence(label, label.width / 2, label.height / 2);
            tryCompare(slider, "value", 0);

            Fixture.overlays.colorAdjustmentsEditor.setValue(1, 150);
            mouseDoubleClickSequence(valueText, valueText.width / 2, valueText.height / 2);
            tryCompare(slider, "value", 0);
        }

        function test_colorAdjustmentWheelOverParameterChangesItsValue() {
            Fixture.toggleColorAdjustments();
            const adjustments = overlay(colorAdjustmentsLoader);
            const label = findObject(adjustments, "adjustmentLabel_1");
            const slider = findObject(adjustments, "adjustmentSlider_1");
            const valueText = findObject(adjustments, "adjustmentValue_1");
            verify(label !== null);
            verify(slider !== null);
            verify(valueText !== null);

            mouseWheel(label, label.width / 2, label.height / 2, 0, 120);
            tryCompare(slider, "value", 1);

            mouseWheel(slider, slider.width / 2, slider.height / 2, 0, -120);
            tryCompare(slider, "value", 0);

            mouseWheel(valueText, valueText.width / 2, valueText.height / 2, 0, -120);
            tryCompare(slider, "value", -1);
        }

        function test_casSettingsShowTheParameters() {
            Fixture.toggleCasSettings();
            const cas = overlay(casSettingsLoader);
            verify(cas.visible);
            verify(findText(cas, "CAS Settings") !== null);
            verify(findText(cas, "Sharpening") !== null);
        }

        function test_saveConfirmFollowsTheSetting() {
            // The fixture settings have showSaveOverlay off.
            Fixture.setSaveConfirmVisible(true);
            verify(!Fixture.overlays.saveConfirm.open);
            verify(loader(saveConfirmLoader).item === null);
        }

        function test_fullscreenControlsShowAndFade() {
            Fixture.setFullscreen(true);
            const controls = overlay(controlsLoader);
            verify(Fixture.overlays.fullscreenChrome.controlsShown);
            tryCompare(Fixture.overlays.fullscreenChrome, "controlsShown", false, chromeTimeout);
            Fixture.pointerMoved(Qt.point(10, Fixture.overlays.fullscreenChrome.topEdgeTriggerPx + 1));
            verify(!Fixture.overlays.fullscreenChrome.controlsShown);
            Fixture.pointerMoved(Qt.point(10, 0));
            verify(Fixture.overlays.fullscreenChrome.controlsShown);
            Fixture.setFullscreen(false);
            verify(!Fixture.overlays.fullscreenChrome.controlsActive);
            tryVerify(() => loader(controlsLoader).item === null);
            verify(controls !== null);
        }

        function test_fullscreenControlsMatchTopBarAlignmentAndCornerHitArea() {
            Fixture.setFullscreen(true);
            const controls = overlay(controlsLoader);
            const bar = controls.children[0];
            verify(bar !== null);
            compare(bar.height, Theme.metrics.topPanelHeight);
            compare(bar.children.length, 1);
            const row = bar.children[0];
            verify(row !== null && row.children.length === 3);

            const expectedInset = StyleConstants.toolButtonVerticalInset;
            const expectedSize = Theme.metrics.topPanelHeight - 2 * expectedInset;
            const minimizeButton = row.children[0];
            const exitButton = row.children[2];
            compare(minimizeButton.contentItem.x, controls.leftMargin);
            compare(minimizeButton.contentItem.y, expectedInset);
            compare(minimizeButton.contentItem.width, expectedSize);
            compare(minimizeButton.contentItem.height, expectedSize);
            compare(exitButton.contentItem.x, 0);
            compare(exitButton.contentItem.y, expectedInset);
            compare(exitButton.contentItem.width, expectedSize);
            compare(exitButton.contentItem.height, expectedSize);
            compare(exitButton.rightInset, StyleConstants.topBarRightMargin);

            const minimizeOrigin = minimizeButton.contentItem.mapToItem(root, 0, 0);
            const exitOrigin = exitButton.contentItem.mapToItem(root, 0, 0);
            compare(minimizeOrigin.x, bar.x + controls.leftMargin);
            compare(minimizeOrigin.y, expectedInset);
            compare(exitOrigin.x, root.width - StyleConstants.topBarRightMargin - expectedSize);
            compare(exitOrigin.y, expectedInset);

            Fixture.clearInputLog();
            controlsCloseSpy.clear();
            compare(exitButton.Accessible.name, qsTr("Close"));
            mouseMove(root, root.width - 1, 0);
            verify(exitButton.hovered);
            mouseClick(root, root.width - 1, 0);
            compare(controlsCloseSpy.count, 1);
            compare(Fixture.lastInvoked, "");
        }

        function test_fullscreenControlsDisabledInFolderView() {
            Fixture.setFullscreen(true);
            verify(Fixture.overlays.fullscreenChrome.controlsActive);
            overlay(controlsLoader);

            // Switching to Folder View disables ControlsOverlay so FolderView owns the single cluster.
            Fixture.setFolderViewActive(true);
            verify(!Fixture.overlays.fullscreenChrome.controlsActive);
            tryVerify(() => loader(controlsLoader).item === null);

            // Switching back to Document View restores ControlsOverlay cleanly.
            Fixture.setFolderViewActive(false);
            verify(Fixture.overlays.fullscreenChrome.controlsActive);
            overlay(controlsLoader);

            Fixture.setFullscreen(false);
            verify(!Fixture.overlays.fullscreenChrome.controlsActive);
            tryVerify(() => loader(controlsLoader).item === null);
        }
    }
}
