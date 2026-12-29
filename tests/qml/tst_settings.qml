import QtQuick
import QtTest
import wynpix.tests

// The settings window (SettingsDialog) over an editor with in-memory
// stores: lazily created pages, OK / Apply / Cancel, the previewed theme
// values, the accent picker, the shortcut creator and the script editor.
TestCase {
    id: testCase

    name: "Settings"
    when: windowShown

    // SettingsEditorModel.Page values.
    readonly property int generalPage: 0
    readonly property int viewerPage: 1
    readonly property int themePage: 2
    readonly property int controlsPage: 3
    readonly property int scriptsPage: 4
    readonly property int advancedPage: 5
    readonly property int pageCount: 8
    // ThemeMode values of the light and black themes.
    readonly property int lightTheme: 2
    readonly property int blackTheme: 3
    readonly property int activationTimeoutMs: 5000
    // How long the shortcut list may take to lay its rows out.
    readonly property int layoutTimeoutMs: 1000
    // How long a view takes to scroll by a wheel turn.
    readonly property int wheelScrollMs: 300

    property var settingsWindow: null

    function initTestCase() {
        const component = Qt.createComponent("wynpix.ui", "SettingsDialog");
        compare(component.status, Component.Ready, component.errorString());
        settingsWindow = component.createObject(testCase, {controller: Fixture.settingsDialog});
        verify(settingsWindow !== null, "wynpix.ui/SettingsDialog could not be instantiated");
    }

    function cleanupTestCase() {
        settingsWindow.destroy();
    }

    function init() {
        Fixture.resetSettingsStores();
    }

    // A failed test must not leave a modal window over the next one.
    function cleanup() {
        Fixture.closeSettings();
    }

    function findAll(item, typeName, found) {
        if (item.toString().startsWith(typeName))
            found.push(item);
        for (let i = 0; i < item.children.length; ++i)
            findAll(item.children[i], typeName, found);
        return found;
    }

    function findText(item, typeName, text) {
        const found = findAll(item, typeName, []).filter(candidate => candidate.text === text);
        return found.length > 0 ? found[0] : null;
    }

    function pageLoaders() {
        return findAll(settingsWindow.contentItem, "QQuickLoader", [])
            .filter(loader => loader.index !== undefined);
    }

    function currentPage() {
        const loaders = pageLoaders();
        for (let i = 0; i < loaders.length; ++i) {
            if (loaders[i].visible && loaders[i].item)
                return loaders[i].item;
        }
        return null;
    }

    function openOn(page) {
        Fixture.openSettings(page);
        tryVerify(() => settingsWindow.visible);
        tryVerify(() => settingsWindow.active, activationTimeoutMs, "the settings window was not activated");
        tryVerify(() => currentPage() !== null);
        return currentPage();
    }

    function button(item, text) {
        const found = findText(item, "Button", text);
        verify(found !== null, "no button " + text);
        return found;
    }

    // The row of action on the Controls page.
    function rowOf(page, action) {
        // By the view, once it has laid the rows out: rows of a reset model
        // may wait for deletion.
        const list = findAll(page, "QQuickListView", [])[0];
        let found = null;
        tryVerify(() => {
            for (let i = 0; i < list.count && !found; ++i) {
                const row = list.itemAtIndex(i);
                if (row && row.action === action)
                    found = row;
            }
            return found !== null;
        }, layoutTimeoutMs, "no row of " + action);
        return found;
    }

    // The "+" button of the row of action on the Controls page.
    function addButtonOf(page, action) {
        return findAll(rowOf(page, action), "ToolButton", [])[0];
    }

    // The chip of shortcut in the row of action on the Controls page.
    function chipOf(page, action, shortcut) {
        const chips = findAll(rowOf(page, action), "", [])
            .filter(chip => chip.objectName === "shortcutChip" && chip.shortcut === shortcut);
        verify(chips.length === 1, "no chip " + shortcut + " of " + action);
        return chips[0];
    }

    // The number of rows the Controls page shows.
    function shortcutRowCount(page) {
        return findAll(page, "QQuickListView", [])[0].count;
    }

    // The sub-dialog window of a Loader in the settings window, once open
    // and active.
    function subDialog(typeName) {
        let window = null;
        tryVerify(() => {
            const loaders = findAll(settingsWindow.contentItem, "QQuickLoader", [])
                .filter(loader => loader.item && loader.item.toString().startsWith(typeName));
            window = loaders.length > 0 ? loaders[0].item : null;
            return window !== null && window.visible;
        });
        return activated(window, typeName);
    }

    // The accent picker of the Theme page, opened by its swatch button once
    // the custom accent is on; it is a resource of the page, not a child.
    function openAccentPicker(page) {
        const customAccent = findText(page, "CheckBox", "Use custom accent");
        if (!customAccent.checked)
            mouseClick(customAccent);
        const swatch = findAll(customAccent.parent, "Button", [])[0];
        verify(swatch.enabled);
        mouseClick(swatch);
        const pickers = [];
        for (const item of findAll(page, "", [])) {
            for (let i = 0; i < item.resources.length; ++i) {
                if (item.resources[i].toString().startsWith("AccentColorDialog"))
                    pickers.push(item.resources[i]);
            }
        }
        compare(pickers.length, 1);
        tryVerify(() => pickers[0].visible);
        return activated(pickers[0], "AccentColorDialog");
    }

    function activated(window, typeName) {
        tryVerify(() => window.active, activationTimeoutMs,
                  typeName + " was not activated (settings window active: " + settingsWindow.active + ")");
        tryVerify(() => window.activeFocusItem !== null, activationTimeoutMs,
                  "nothing in " + typeName + " has the focus");
        return window;
    }

    function test_onlyTheShownPageIsCreated() {
        openOn(advancedPage);
        const created = pageLoaders().filter(loader => loader.item !== null);
        compare(created.length, 1);
        compare(created[0].index, advancedPage);
        compare(pageLoaders().length, pageCount);
    }

    function test_okAppliesTheEditedValuesAndCloses() {
        const page = openOn(generalPage);
        const fullscreen = findText(page, "CheckBox", "Open in fullscreen");
        verify(fullscreen !== null);
        verify(!fullscreen.checked);
        mouseClick(fullscreen);
        compare(Fixture.settingsApplyCount, 0);
        mouseClick(button(settingsWindow.contentItem, "OK"));
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.settingsApplyCount, 1);
        compare(Fixture.storedSetting("general", "fullscreenMode"), true);
    }

    function test_applyKeepsTheWindowOpen() {
        openOn(generalPage);
        mouseClick(button(settingsWindow.contentItem, "Apply"));
        compare(Fixture.settingsApplyCount, 1);
        verify(settingsWindow.visible);
    }

    function test_cancelAndEscapeCloseWithoutApplying() {
        let page = openOn(generalPage);
        mouseClick(findText(page, "CheckBox", "Open in fullscreen"));
        mouseClick(button(settingsWindow.contentItem, "Cancel"));
        tryVerify(() => !settingsWindow.visible);

        // Reopened, the page shows the stored values again.
        page = openOn(generalPage);
        verify(!findText(page, "CheckBox", "Open in fullscreen").checked);
        Fixture.sendKey(settingsWindow, Qt.Key_Escape);
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.settingsApplyCount, 0);
    }

    function test_theThemeModeIsPreviewedAtOnce() {
        const page = openOn(themePage);
        const combos = findAll(page, "SettingsComboBox", []);
        verify(combos.length > 0);
        combos[0].activated(lightTheme);
        compare(Fixture.previewedThemeMode, lightTheme);
        combos[0].activated(blackTheme);
        compare(Fixture.previewedThemeMode, blackTheme);
        compare(Fixture.settingsApplyCount, 0);
    }

    function test_opaqueFullscreenBackgroundCheckboxAppliesOnOk() {
        const page = openOn(themePage);
        const checkbox = findText(page, "CheckBox", "Show opaque background in fullscreen");
        verify(checkbox !== null);
        verify(!checkbox.enabled);
        verify(!checkbox.checked);

        const sliders = findAll(page, "SettingsSliderRow", []);
        verify(sliders.length > 0);
        sliders[0].moved(80);
        verify(checkbox.enabled);

        mouseClick(checkbox);
        compare(Fixture.settingsApplyCount, 0);
        mouseClick(button(settingsWindow.contentItem, "OK"));
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.settingsApplyCount, 1);
        compare(Fixture.storedSetting("theme", "opaqueFullscreenBackground"), true);
    }

    function test_theAccentPickerReturnsAnUnchangedAccentAsItWas() {
        const page = openOn(themePage);
        const editor = Fixture.settingsDialog.editor;
        const accent = editor.theme.accentColor;
        const picker = openAccentPicker(page);
        compare(findAll(picker.contentItem, "TextField", [])[0].text, accent.toString());
        mouseClick(findText(picker.contentItem, "Button", "OK"));
        tryVerify(() => !picker.visible);
        verify(Qt.colorEqual(editor.theme.accentColor, accent));
    }

    function test_theAccentPickerTakesATypedHexCodeAndAClickedShade() {
        const page = openOn(themePage);
        const editor = Fixture.settingsDialog.editor;
        let picker = openAccentPicker(page);
        const hexField = findAll(picker.contentItem, "TextField", [])[0];
        hexField.forceActiveFocus();
        hexField.selectAll();
        Fixture.sendText(picker, "#ff8800");
        mouseClick(findText(picker.contentItem, "Button", "OK"));
        tryVerify(() => !picker.visible);
        verify(Qt.colorEqual(editor.theme.accentColor, "#ff8800"));

        // Near the top right corner: the hue at about full saturation, full
        // value. Cancel keeps the accent.
        picker = openAccentPicker(page);
        const field = findAll(picker.contentItem, "QQuickRectangle", [])
            .filter(rectangle => rectangle.height === picker.fieldHeight)[0];
        mouseClick(field, field.width - 1, 0);
        compare(picker.value, 1.0);
        verify(picker.saturation > 0.99);
        verify(Qt.colorEqual(picker.selectedColor, Qt.hsva(picker.hue, picker.saturation, picker.value, 1.0)));
        compare(hexField.text, picker.selectedColor.toString());
        mouseClick(findText(picker.contentItem, "Button", "Cancel"));
        tryVerify(() => !picker.visible);
        verify(Qt.colorEqual(editor.theme.accentColor, "#ff8800"));
    }

    function test_aCapturedKeyBecomesANewShortcut() {
        const page = openOn(controlsPage);
        addButtonOf(page, "nextImage").clicked();
        const creator = subDialog("ShortcutCreatorDialog");
        const ok = findText(creator.contentItem, "Button", "OK");
        verify(!ok.enabled);
        Fixture.sendKey(creator, Qt.Key_K);
        tryCompare(Fixture.settingsDialog.editor.shortcutEditor, "shortcut", "K");
        verify(ok.enabled);
        mouseClick(ok);
        tryVerify(() => !creator.visible);
        mouseClick(button(settingsWindow.contentItem, "Apply"));
        // A new shortcut goes after the other shortcuts of its action.
        compare(Fixture.appliedShortcuts, "nextImage=Right;nextImage=K;prevImage=Left");
    }

    function test_aMouseButtonCanBeCaptured() {
        const page = openOn(controlsPage);
        addButtonOf(page, "nextImage").clicked();
        const creator = subDialog("ShortcutCreatorDialog");
        const field = findAll(creator.contentItem, "ShortcutCaptureField", [])[0];
        verify(field !== undefined);
        mouseClick(field);
        compare(Fixture.settingsDialog.editor.shortcutEditor.shortcut, "LMB");
        mouseDoubleClickSequence(field, field.width / 2, field.height / 2, Qt.LeftButton);
        compare(Fixture.settingsDialog.editor.shortcutEditor.shortcut, "LMB_DoubleClick");
        mouseWheel(field, field.width / 2, field.height / 2, 0, 120);
        compare(Fixture.settingsDialog.editor.shortcutEditor.shortcut, "WheelUp");
        mouseClick(findText(creator.contentItem, "Button", "Cancel"));
        tryVerify(() => !creator.visible);
    }

    function test_aClickOnARowAddsAShortcutToItsAction() {
        const page = openOn(controlsPage);
        const row = rowOf(page, "prevImage");
        mouseClick(row, row.width / 4, row.height / 2);
        const creator = subDialog("ShortcutCreatorDialog");
        compare(Fixture.settingsDialog.editor.shortcutEditor.title, "Add shortcut");
        compare(Fixture.settingsDialog.editor.shortcutEditor.actionTitle, "prevImage");
        mouseClick(findText(creator.contentItem, "Button", "Cancel"));
        tryVerify(() => !creator.visible);
    }

    function test_aChipEditsItsShortcutAndItsCrossRemovesIt() {
        const page = openOn(controlsPage);
        let chip = chipOf(page, "nextImage", "Right");
        // On its text, clear of the cross.
        mouseClick(chip, chip.height / 2, chip.height / 2);
        const creator = subDialog("ShortcutCreatorDialog");
        compare(Fixture.settingsDialog.editor.shortcutEditor.title, "Edit shortcut");
        compare(Fixture.settingsDialog.editor.shortcutEditor.shortcut, "Right");
        mouseClick(findText(creator.contentItem, "Button", "Cancel"));
        tryVerify(() => !creator.visible);

        chip = chipOf(page, "nextImage", "Right");
        mouseClick(chip, chip.width - page.chipRemovePadding - page.chipRemoveSize / 2, chip.height / 2);
        mouseClick(button(settingsWindow.contentItem, "Apply"));
        compare(Fixture.appliedShortcuts, "prevImage=Left");
    }

    function test_theSearchFiltersTheRowsUntilItIsCleared() {
        const page = openOn(controlsPage);
        const allRows = shortcutRowCount(page);
        const field = findAll(page, "SearchField", [])[0];
        verify(field !== undefined);

        field.forceActiveFocus();
        Fixture.sendText(settingsWindow, "prev");
        tryCompare(Fixture.settingsDialog.editor, "shortcutFilter", "prev");
        compare(shortcutRowCount(page), 1);
        // Escape clears the search and keeps the window open.
        Fixture.sendKey(settingsWindow, Qt.Key_Escape);
        tryCompare(Fixture.settingsDialog.editor, "shortcutFilter", "");
        compare(shortcutRowCount(page), allRows);
        verify(settingsWindow.visible);

        Fixture.sendText(settingsWindow, "zoom");
        tryCompare(Fixture.settingsDialog.editor, "shortcutFilter", "zoom");
        compare(shortcutRowCount(page), 1);
        // So does the clear button.
        mouseClick(field, field.width - field.rightPadding / 2, field.height / 2);
        tryCompare(Fixture.settingsDialog.editor, "shortcutFilter", "");
        compare(shortcutRowCount(page), allRows);
    }

    function test_theWheelOverTheShortcutListLeavesThePage() {
        const page = openOn(controlsPage);
        const list = findAll(page, "QQuickListView", [])[0];
        verify(page.contentItem.contentHeight > page.height, "the page does not scroll");
        compare(page.contentItem.contentY, 0);
        mouseWheel(list, list.width / 2, list.height / 2, 0, -120);
        wait(wheelScrollMs);
        compare(page.contentItem.contentY, 0);
    }

    function test_aNewScriptIsAddedAtOnce() {
        const page = openOn(scriptsPage);
        button(page, "Add").clicked();
        const scriptEditor = subDialog("ScriptEditorDialog");
        const create = findText(scriptEditor.contentItem, "Button", "Create");
        verify(!create.enabled);
        Fixture.sendText(scriptEditor, "krita");
        tryVerify(() => create.enabled);
        mouseClick(create);
        tryVerify(() => !scriptEditor.visible);
        compare(Fixture.storedScripts, ["gimp", "krita"]);
        compare(Fixture.settingsApplyCount, 0);
    }

    // No alternate fills: only a hovered or selected row is filled, and a gap
    // keeps two filled rows apart.
    function test_theScriptRowsAreFilledApart() {
        const page = openOn(scriptsPage);
        button(page, "Add").clicked();
        const scriptEditor = subDialog("ScriptEditorDialog");
        Fixture.sendText(scriptEditor, "krita");
        mouseClick(findText(scriptEditor.contentItem, "Button", "Create"));
        tryVerify(() => !scriptEditor.visible);
        // The focus back in the settings window, as the system gives it back,
        // or the next test's first key goes to the closed editor ("active"
        // holds while the editor has it).
        settingsWindow.requestActivate();
        tryVerify(() => settingsWindow.activeFocusItem !== null, activationTimeoutMs,
                  "the focus did not come back to the settings window");
        const list = findAll(page, "QQuickListView", [])[0];
        tryCompare(list, "count", 2);
        const first = list.itemAtIndex(0);
        const second = list.itemAtIndex(1);
        verify(second.y > first.y + first.height, "the rows touch");
        compare(first.hovered || first.selected, false);
        compare(first.color.a, 0);
        compare(second.color.a, 0);
        mouseClick(first);
        verify(first.selected);
        verify(first.color.a > 0, "the selected row is not filled");
    }

    function test_anEmptyScriptListSaysSo() {
        const page = openOn(scriptsPage);
        const hint = findText(page, "Label", "No scripts yet");
        verify(hint !== null, "no empty list hint");
        verify(!hint.visible);
        const list = findAll(page, "QQuickListView", [])[0];
        tryCompare(list, "count", 1);
        mouseClick(list.itemAtIndex(0));
        button(page, "Remove").clicked();
        compare(Fixture.storedScripts, []);
        tryVerify(() => hint.visible);
    }

    function test_clearingTheCacheRequestsItAtOnce() {
        const page = openOn(advancedPage);
        button(page, "Clear").clicked();
        compare(Fixture.cacheClearCount, 1);
    }

    function test_videoSettingsEnablePlayerRowAndClearPath() {
        const page = openOn(advancedPage);
        const flickable = findAll(page, "QQuickFlickable", [])[0];
        if (flickable && flickable.contentHeight > flickable.height)
            flickable.contentY = flickable.contentHeight - flickable.height;

        const checkbox = findText(page, "CheckBox", "Show video files");
        verify(checkbox !== null, "missing Show video files checkbox");
        verify(checkbox.checked);

        const fields = findAll(page, "TextField", [])
            .filter(field => field.placeholderText === "System default");
        compare(fields.length, 1);
        const playerField = fields[0];
        const playerRow = playerField.parent;
        verify(playerRow.enabled);

        mouseClick(checkbox);
        tryVerify(() => !checkbox.checked);
        verify(!playerRow.enabled);

        mouseClick(checkbox);
        tryVerify(() => checkbox.checked);
        verify(playerRow.enabled);

        playerField.text = "C:/players/mpv.exe";
        playerField.textEdited();
        const clearBtn = button(playerRow, "Clear");
        mouseClick(clearBtn);
        compare(playerField.text, "");

        playerField.text = "C:/players/vlc.exe";
        playerField.textEdited();
        mouseClick(button(settingsWindow.contentItem, "OK"));
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.storedSetting("advanced", "showVideoFiles"), true);
        compare(Fixture.storedSetting("advanced", "videoPlayerPath"), "C:/players/vlc.exe");

        // Cancel after editing and reopening must resync the TextField without
        // leaving a broken binding from Clear/FileDialog.
        const reopened = openOn(advancedPage);
        const reopenedField = findAll(reopened, "TextField", [])
            .filter(field => field.placeholderText === "System default")[0];
        compare(reopenedField.text, "C:/players/vlc.exe");
        reopenedField.text = "C:/players/cancelled.exe";
        reopenedField.textEdited();
        mouseClick(button(settingsWindow.contentItem, "Cancel"));
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.storedSetting("advanced", "videoPlayerPath"), "C:/players/vlc.exe");

        const afterCancel = openOn(advancedPage);
        const afterCancelField = findAll(afterCancel, "TextField", [])
            .filter(field => field.placeholderText === "System default")[0];
        compare(afterCancelField.text, "C:/players/vlc.exe");
    }

    function test_snapWheelToRowsFollowsSmoothScrollAndPersists() {
        const page = openOn(generalPage);
        const smoothBox = findText(page, "CheckBox", "Smooth thumbnail scrolling");
        const snapBox = findText(page, "CheckBox", "Snap folder grid scrolling to rows");
        verify(smoothBox !== null, "missing Smooth thumbnail scrolling checkbox");
        verify(snapBox !== null, "missing Snap folder grid scrolling to rows checkbox");
        verify(!snapBox.checked);

        if (!smoothBox.checked) {
            verify(!snapBox.enabled);
            mouseClick(smoothBox);
            tryVerify(() => smoothBox.checked);
        }
        verify(snapBox.enabled);

        mouseClick(snapBox);
        tryVerify(() => snapBox.checked);

        // Disabling smooth scroll disables the checkbox without clearing its value.
        mouseClick(smoothBox);
        tryVerify(() => !smoothBox.checked);
        verify(!snapBox.enabled);
        verify(snapBox.checked);

        mouseClick(smoothBox);
        tryVerify(() => smoothBox.checked);
        verify(snapBox.enabled);
        verify(snapBox.checked);

        mouseClick(button(settingsWindow.contentItem, "OK"));
        tryVerify(() => !settingsWindow.visible);
        compare(Fixture.storedSetting("general", "folderViewSnapWheelToRows"), true);
    }

    function test_scalingFilterHintShowsOnlyForMksFilters() {
        const page = openOn(viewerPage);
        const hints = findAll(page, "", []).filter(item => item.objectName === "scalingFilterHint");
        compare(hints.length, 1);
        const hint = hints[0];
        const combos = findAll(page, "SettingsComboBox", []).filter(combo => combo.options !== undefined);
        const filterCombos = combos.filter(combo =>
            combo.options.some(option => option.text === "Magic Kernel Sharp 2021/26 (GPU)"));
        compare(filterCombos.length, 1);
        const combo = filterCombos[0];

        const indexOfText = text => combo.options.findIndex(option => option.text === text);
        const mks2021Idx = indexOfText("Magic Kernel Sharp 2021 (GPU)");
        const mks2021_26Idx = indexOfText("Magic Kernel Sharp 2021/26 (GPU)");
        const bilinearIdx = indexOfText("Bilinear");
        compare(mks2021_26Idx, mks2021Idx + 1);

        combo.picked(combo.options[mks2021Idx].value);
        tryCompare(hint, "text", "Sharper upscaling");
        verify(hint.visible);
        verify(hint.x + hint.width <= hint.parent.width);

        combo.picked(combo.options[mks2021_26Idx].value);
        tryCompare(hint, "text", "Non-ringing upscaling");
        verify(hint.visible);
        verify(hint.x + hint.width <= hint.parent.width);

        combo.picked(combo.options[bilinearIdx].value);
        tryCompare(hint, "text", "");
        verify(!hint.visible);
    }
}
