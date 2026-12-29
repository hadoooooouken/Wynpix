import QtQuick
import QtQuick.Controls
import QtTest
import wynpix.tests

// The modal dialog windows of the dialog port (DialogLayer): each opens with
// its request, answers through its view-model and closes with it.
TestCase {
    id: testCase

    name: "Dialogs"
    when: windowShown

    // Positions of the dialogs in DialogLayer.
    readonly property int confirmationIndex: 0
    readonly property int fileReplaceIndex: 1
    readonly property int resizeIndex: 2
    readonly property int textInputIndex: 3

    // FileReplaceMode values.
    readonly property int fileToFile: 0
    readonly property int dirToDir: 1

    // FileReplaceAction values.
    readonly property int actionReplace: 0
    readonly property int actionSkip: 1
    readonly property int actionKeepBoth: 2
    readonly property int actionRename: 3
    readonly property int actionCancel: 4

    // Row of "1920 x 1080 (FullHD)" in ResizeDialogModel.commonSizes.
    readonly property int fullHdRow: 5
    readonly property int activationTimeoutMs: 5000

    // ScalingFilter value of Magic Kernel Sharp 2021 (QI_FILTER_MKS2021).
    readonly property int magicKernelFilter: 5

    property var dialogLayer: null

    function initTestCase() {
        const component = Qt.createComponent("wynpix.ui", "DialogLayer");
        compare(component.status, Component.Ready, component.errorString());
        dialogLayer = component.createObject(testCase, {coordinator: Fixture.dialogs});
        verify(dialogLayer !== null, "wynpix.ui/DialogLayer could not be instantiated");
    }

    function cleanupTestCase() {
        dialogLayer.destroy();
    }

    function init() {
        Fixture.clearDialogAnswer();
    }

    // A failed test must not leave a modal window over the next one.
    function cleanup() {
        Fixture.abandonDialogs();
    }

    function findType(item, typeName) {
        if (item.toString().startsWith(typeName))
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const found = findType(item.children[i], typeName);
            if (found)
                return found;
        }
        return null;
    }

    function findAll(item, typeName, found) {
        if (item.toString().startsWith(typeName))
            found.push(item);
        for (let i = 0; i < item.children.length; ++i)
            findAll(item.children[i], typeName, found);
        return found;
    }

    function findByObjectName(item, name) {
        if (item.objectName === name)
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const found = findByObjectName(item.children[i], name);
            if (found)
                return found;
        }
        return null;
    }

    // The window of the dialog at index, once open and active.
    function openedWindow(index) {
        const loader = dialogLayer.children[index];
        tryVerify(() => loader.item !== null && loader.item.visible);
        const window = loader.item;
        tryVerify(() => window.active, activationTimeoutMs, "the dialog window was not activated");
        tryVerify(() => window.activeFocusItem !== null, activationTimeoutMs, "nothing in the dialog has the focus");
        waitForRendering(window.contentItem);
        return window;
    }

    // The dialogs declare their own buttons (translated texts), one per role.
    function roleButton(window, role) {
        const box = findType(window.contentItem, "DialogButtonBox");
        verify(box !== null, "no DialogButtonBox");
        // Standard button texts come from Qt's own translations, which are
        // not shipped (audit A-12).
        compare(box.standardButtons, DialogButtonBox.NoButton, "standard buttons are not translated");
        for (let i = 0; i < box.count; ++i) {
            const button = box.itemAt(i);
            if (button.DialogButtonBox.buttonRole === role)
                return button;
        }
        fail("no button with role " + role);
        return null;
    }

    function test_dialogsAreCreatedOnTheirFirstRequest() {
        compare(dialogLayer.children[resizeIndex].item, null);
        verify(Fixture.requestResize(Qt.size(100, 50), Qt.size(1920, 1080), [], false));
        const window = openedWindow(resizeIndex);
        verify(window !== null);
        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "resize:none");
    }

    function test_confirmationEnterAcceptsEscapeRejects() {
        verify(Fixture.requestConfirmation("Delete permanently", "Delete photo.png?"));
        let window = openedWindow(confirmationIndex);
        compare(window.title, "Delete permanently");
        verify(findType(window.contentItem, "Label").text.length > 0);
        // Yes is the default button.
        Fixture.sendKey(window, Qt.Key_Return);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "confirm:1");

        verify(Fixture.requestConfirmation("Move to trash", "Move photo.png to trash?"));
        window = openedWindow(confirmationIndex);
        compare(window.title, "Move to trash");
        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "confirm:0");
    }

    function test_confirmationButtons() {
        verify(Fixture.requestConfirmation("File exists", "Overwrite file?"));
        const window = openedWindow(confirmationIndex);
        mouseClick(roleButton(window, DialogButtonBox.NoRole));
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "confirm:0");

        verify(Fixture.requestConfirmation("File exists", "Overwrite file?"));
        mouseClick(roleButton(openedWindow(confirmationIndex), DialogButtonBox.YesRole));
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "confirm:1");
    }

    function test_closingTheConfirmationWindowRejects() {
        verify(Fixture.requestConfirmation("File exists", "Overwrite file?"));
        const window = openedWindow(confirmationIndex);
        window.close();
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "confirm:0");
    }

    function test_fileReplaceSingleCollision() {
        verify(Fixture.requestFileReplace("C:/a/photo.png", "C:/b/photo.png", fileToFile, false));
        const window = openedWindow(fileReplaceIndex);
        compare(window.title, "File already exists");
        const applyAll = findType(window.contentItem, "CheckBox");
        verify(!applyAll.visible);
        const skipButton = findByObjectName(window.contentItem, "skipButton");
        verify(skipButton !== null);
        verify(!skipButton.visible);
        const keepBothButton = findByObjectName(window.contentItem, "keepBothButton");
        verify(keepBothButton !== null && keepBothButton.visible);
        mouseClick(keepBothButton);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionKeepBoth + ":0:");
    }

    function test_fileReplaceApplyToAllAndCancel() {
        verify(Fixture.requestFileReplace("C:/a/dir", "C:/b/dir", dirToDir, true));
        let window = openedWindow(fileReplaceIndex);
        compare(window.title, "Directory already exists");
        const applyAll = findType(window.contentItem, "CheckBox");
        verify(applyAll.visible);
        verify(!applyAll.checked);
        mouseClick(applyAll);
        verify(applyAll.checked);
        const replaceButton = findByObjectName(window.contentItem, "replaceButton");
        verify(replaceButton !== null);
        mouseClick(replaceButton);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionReplace + ":1:");

        // The next question starts with "Apply to all" cleared.
        verify(Fixture.requestFileReplace("C:/a/dir2", "C:/b/dir2", dirToDir, true));
        window = openedWindow(fileReplaceIndex);
        verify(!applyAll.checked);
        const cancelButton = findByObjectName(window.contentItem, "cancelButton");
        verify(cancelButton !== null);
        mouseClick(cancelButton);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionCancel + ":0:");
    }

    function test_fileReplaceEscapeCancelsTheOperation() {
        verify(Fixture.requestFileReplace("C:/a/photo.png", "C:/b/photo.png", fileToFile, true));
        const window = openedWindow(fileReplaceIndex);
        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionCancel + ":0:");
    }

    function test_fileReplaceSkipShortcut() {
        verify(Fixture.requestFileReplace("C:/a/photo.png", "C:/b/photo.png", fileToFile, true));
        const window = openedWindow(fileReplaceIndex);
        Fixture.sendKey(window, Qt.Key_S);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionSkip + ":0:");
    }

    function test_fileReplaceManualRename() {
        verify(Fixture.requestFileReplace("C:/a/photo.png", "C:/b/photo.png", fileToFile, false));
        const window = openedWindow(fileReplaceIndex);
        Fixture.sendKey(window, Qt.Key_R);
        const renameField = findByObjectName(window.contentItem, "renameField");
        const confirmButton = findByObjectName(window.contentItem, "confirmRenameButton");
        verify(renameField !== null);
        verify(confirmButton !== null);
        tryVerify(() => renameField.visible && renameField.activeFocus);
        compare(renameField.text, "photo (2).png");
        verify(confirmButton.enabled);

        renameField.selectAll();
        Fixture.sendText(window, "photo.png");
        verify(!confirmButton.enabled);

        renameField.selectAll();
        Fixture.sendText(window, "custom.png");
        verify(confirmButton.enabled);
        Fixture.sendKey(window, Qt.Key_Return);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionRename + ":0:custom.png");
    }

    function test_fileReplaceEscapeExitsRenameModeBeforeCancelling() {
        verify(Fixture.requestFileReplace("C:/a/photo.png", "C:/b/photo.png", fileToFile, false));
        const window = openedWindow(fileReplaceIndex);
        const renameField = findByObjectName(window.contentItem, "renameField");
        const keepBothButton = findByObjectName(window.contentItem, "keepBothButton");
        verify(renameField !== null);
        verify(keepBothButton !== null);

        Fixture.sendKey(window, Qt.Key_R);
        tryVerify(() => renameField.visible && renameField.activeFocus);

        // First Escape collapses rename mode without closing the dialog.
        Fixture.sendKey(window, Qt.Key_Escape);
        tryVerify(() => !renameField.visible && keepBothButton.visible);
        verify(window.visible);

        // Second Escape cancels the operation and closes the dialog.
        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "replace:" + actionCancel + ":0:");
    }

    function test_resizeTypedWidthIsCommittedByEnter() {
        verify(Fixture.requestResize(Qt.size(1000, 500), Qt.size(1920, 1080), [], false));
        const window = openedWindow(resizeIndex);
        const spinBoxes = findAll(window.contentItem, "SpinBox", []);
        compare(spinBoxes.length, 2);
        const widthBox = spinBoxes[0];
        compare(widthBox.value, 1000);
        mouseClick(widthBox);
        tryVerify(() => widthBox.activeFocus);
        widthBox.contentItem.selectAll();
        Fixture.sendText(window, "2000");
        Fixture.sendKey(window, Qt.Key_Return);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "resize:2000x1000:" + magicKernelFilter + ":0:");
    }

    function test_resizePercentLiveEditEnablesUpscaylWithoutBlur() {
        verify(Fixture.requestResize(Qt.size(2560, 1440), Qt.size(1920, 1080), ["modelA"], false));
        const window = openedWindow(resizeIndex);
        const dialog = Fixture.dialogs.resize;
        const percentBox = findType(window.contentItem, "DoubleSpinBox");
        const checkBoxes = findAll(window.contentItem, "CheckBox", []);
        verify(percentBox !== null);
        compare(checkBoxes.length, 2);
        const upscaylBox = checkBoxes[1];
        verify(!upscaylBox.enabled);

        mouseClick(percentBox);
        tryVerify(() => percentBox.activeFocus);
        percentBox.contentItem.selectAll();
        Fixture.sendText(window, "200");

        verify(percentBox.activeFocus);
        compare(percentBox.contentItem.text, "200");
        compare(dialog.percent, 200);
        compare(dialog.targetWidth, 5120);
        compare(dialog.targetHeight, 2880);
        verify(dialog.upscaylApplies);
        verify(upscaylBox.enabled);

        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
    }

    function test_resizeStepAfterManualEditUpdatesValueAndText() {
        verify(Fixture.requestResize(Qt.size(1000, 500), Qt.size(1920, 1080), ["modelA"], false));
        const window = openedWindow(resizeIndex);
        const dialog = Fixture.dialogs.resize;
        const percentBox = findType(window.contentItem, "DoubleSpinBox");
        verify(percentBox !== null);

        mouseClick(percentBox);
        tryVerify(() => percentBox.activeFocus);
        percentBox.contentItem.selectAll();
        Fixture.sendText(window, "200");
        compare(percentBox.value, 200);
        compare(percentBox.contentItem.text, "200");

        Fixture.sendKey(window, Qt.Key_Up);
        compare(percentBox.value, 201);
        compare(dialog.percent, 201);
        compare(percentBox.contentItem.text, percentBox.displayText);

        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
    }

    function test_resizeIncompleteAndEmptyEditRevertOnBlur() {
        verify(Fixture.requestResize(Qt.size(1000, 500), Qt.size(1920, 1080), ["modelA"], false));
        const window = openedWindow(resizeIndex);
        const dialog = Fixture.dialogs.resize;
        const percentBox = findType(window.contentItem, "DoubleSpinBox");
        const spinBoxes = findAll(window.contentItem, "SpinBox", []);
        verify(percentBox !== null);
        compare(spinBoxes.length, 2);
        const widthBox = spinBoxes[0];

        // Clearing the field and moving focus out restores displayText.
        mouseClick(percentBox);
        tryVerify(() => percentBox.activeFocus);
        percentBox.contentItem.selectAll();
        Fixture.sendKey(window, Qt.Key_Backspace);
        compare(percentBox.contentItem.text, "");
        mouseClick(widthBox);
        tryVerify(() => !percentBox.activeFocus);
        compare(dialog.percent, 100);
        compare(percentBox.contentItem.text, percentBox.displayText);

        // Trailing decimal separator is replaced by formatted displayText on blur.
        const incomplete = "150" + percentBox.locale.decimalPoint;
        mouseClick(percentBox);
        tryVerify(() => percentBox.activeFocus);
        percentBox.contentItem.selectAll();
        Fixture.sendText(window, incomplete);
        mouseClick(widthBox);
        tryVerify(() => !percentBox.activeFocus);
        compare(percentBox.contentItem.text, percentBox.displayText);
        verify(percentBox.contentItem.text !== incomplete);

        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
    }

    function test_resizeWidthAndHeightLiveEditEnableUpscaylWithoutBlur() {
        verify(Fixture.requestResize(Qt.size(2560, 1440), Qt.size(1920, 1080), ["modelA"], false));
        const window = openedWindow(resizeIndex);
        const dialog = Fixture.dialogs.resize;
        const spinBoxes = findAll(window.contentItem, "SpinBox", []);
        const checkBoxes = findAll(window.contentItem, "CheckBox", []);
        compare(spinBoxes.length, 2);
        compare(checkBoxes.length, 2);
        const widthBox = spinBoxes[0];
        const heightBox = spinBoxes[1];
        const upscaylBox = checkBoxes[1];
        verify(!upscaylBox.enabled);

        mouseClick(widthBox);
        tryVerify(() => widthBox.activeFocus);
        widthBox.contentItem.selectAll();
        Fixture.sendText(window, "5");
        compare(dialog.targetWidth, 5);
        compare(dialog.targetHeight, 2);
        verify(!upscaylBox.enabled);
        Fixture.sendText(window, "120");
        verify(widthBox.activeFocus);
        compare(dialog.targetWidth, 5120);
        compare(dialog.targetHeight, 2880);
        verify(upscaylBox.enabled);

        mouseClick(heightBox);
        tryVerify(() => heightBox.activeFocus);
        heightBox.contentItem.selectAll();
        Fixture.sendText(window, "720");
        verify(heightBox.activeFocus);
        compare(dialog.targetWidth, 1280);
        compare(dialog.targetHeight, 720);
        verify(!upscaylBox.enabled);
        heightBox.contentItem.selectAll();
        Fixture.sendText(window, "2880");
        verify(heightBox.activeFocus);
        compare(dialog.targetWidth, 5120);
        compare(dialog.targetHeight, 2880);
        verify(upscaylBox.enabled);

        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
    }

    function test_resizeCommonSizeAndUpscaylModel() {
        verify(Fixture.requestResize(Qt.size(1000, 500), Qt.size(1920, 1080), ["modelA", "modelB"], true));
        const window = openedWindow(resizeIndex);
        const dialog = Fixture.dialogs.resize;
        // The aspect ratio is kept.
        dialog.selectCommonSize(fullHdRow);
        compare(dialog.targetWidth, 1920);
        compare(dialog.targetHeight, 960);
        verify(dialog.upscaylApplies);
        dialog.setUpscaylModelIndex(1);
        mouseClick(roleButton(window, DialogButtonBox.AcceptRole));
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "resize:1920x960:" + magicKernelFilter + ":1:modelB");
    }

    function test_textInputStartsSelectedAndReturnsTheText() {
        verify(Fixture.requestText("Add folder", "Folder name:", "New folder"));
        let window = openedWindow(textInputIndex);
        compare(window.title, "Add folder");
        const field = findType(window.contentItem, "TextField");
        compare(field.text, "New folder");
        compare(field.selectedText, "New folder");
        tryVerify(() => field.activeFocus);
        Fixture.sendText(window, "photos");
        Fixture.sendKey(window, Qt.Key_Return);
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "text:1:photos");

        verify(Fixture.requestText("Add folder", "Folder name:", ""));
        window = openedWindow(textInputIndex);
        compare(field.text, "");
        mouseClick(roleButton(window, DialogButtonBox.RejectRole));
        tryCompare(window, "visible", false);
        compare(Fixture.lastDialogAnswer, "text:0:");
    }

    function test_aSecondRequestWhileOpenIsDeclined() {
        verify(Fixture.requestConfirmation("First", "First question"));
        const window = openedWindow(confirmationIndex);
        ignoreWarning(/the confirmation dialog is already open/);
        verify(!Fixture.requestConfirmation("Second", "Second question"));
        compare(window.title, "First");
        Fixture.sendKey(window, Qt.Key_Escape);
        tryCompare(window, "visible", false);
    }
}
