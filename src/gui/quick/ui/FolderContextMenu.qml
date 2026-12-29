pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import wynpix.bridges
import wynpix.style

// Shared context menu for folders and grid items. FolderGridView owns an
// instance configured in Grid mode (driving selection/global actions), while
// FolderView owns an instance in Tree or Bookmark mode (driving explicit
// path-based actions so it never depends on PlacesPanel width or clipping).
// Strings keep the FolderGridView translation context to reuse existing
// translations.
Menu {
    id: menu

    property string targetPath: ""
    property int mode: FolderViewController.Grid
    property bool showShortcuts: true

    // Grid-only selection/undo state.
    property bool hasSelection: false
    property bool singleFolderSelected: false
    property bool singleVideoSelected: false
    property bool onlyVideosSelected: false
    property bool canUndoTrash: false
    property int undoTrashCount: 0

    readonly property bool isGrid: mode === FolderViewController.Grid
    readonly property bool isTree: mode === FolderViewController.Tree
    readonly property bool isBookmark: mode === FolderViewController.Bookmark

    signal openInNewTabTriggered(string targetPath)
    signal openInPlayerTriggered()
    signal openOnlySelectedTriggered()
    signal addToBatchTriggered(string targetPath)
    signal addFolderTriggered(string targetPath)
    signal showInFolderTriggered(string targetPath)
    signal renameTriggered(string targetPath)
    signal undoTrashTriggered()
    signal moveToTrashTriggered(string targetPath)
    signal deletePermanentlyTriggered(string targetPath)

    popupType: T.Popup.Item
    width: Theme.metrics.contextMenuWidth

    MenuRow {
        text: qsTranslate("FolderGridView", "Open in new tab")
        glyph: FluentIcons.FolderAdd20
        visible: menu.isGrid ? menu.singleFolderSelected : true
        enabled: visible
        onTriggered: {
            const path = menu.targetPath;
            Qt.callLater(() => menu.openInNewTabTriggered(path));
        }
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Open in player")
        glyph: FluentIcons.Video20
        visible: menu.isGrid && menu.singleVideoSelected
        enabled: visible
        onTriggered: Qt.callLater(() => menu.openInPlayerTriggered())
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Open only selected")
        glyph: FluentIcons.OpenOnlySelected20
        visible: menu.isGrid && !menu.onlyVideosSelected
        enabled: visible && menu.hasSelection
        onTriggered: Qt.callLater(() => menu.openOnlySelectedTriggered())
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Add to Batch Converter")
        glyph: FluentIcons.BatchConvert20
        visible: menu.isGrid ? !menu.onlyVideosSelected : true
        enabled: visible && (menu.isGrid ? menu.hasSelection : true)
        onTriggered: menu.addToBatchTriggered(menu.targetPath)
    }
    ContextMenuSeparator {
        visible: true
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Add folder")
        glyph: FluentIcons.FolderAdd20
        shortcutText: menu.showShortcuts ? ShortcutText.of(Actions.shortcutFor("createDirectory")) : ""
        visible: !menu.isBookmark
        enabled: visible
        onTriggered: menu.addFolderTriggered(menu.targetPath)
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Show in Explorer")
        glyph: FluentIcons.ShowInFolder20
        shortcutText: menu.showShortcuts ? ShortcutText.of(Actions.shortcutFor("showInDirectory")) : ""
        enabled: menu.isGrid ? menu.hasSelection : true
        onTriggered: menu.showInFolderTriggered(menu.targetPath)
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Rename")
        glyph: FluentIcons.Rename20
        visible: !menu.isBookmark
        enabled: visible && (menu.isGrid ? menu.hasSelection : true)
        onTriggered: menu.renameTriggered(menu.targetPath)
    }
    ContextMenuSeparator {
        visible: !menu.isBookmark
    }
    MenuRow {
        text: menu.undoTrashCount > 1
              ? qsTranslate("FolderGridView", "Undo delete (%1)").arg(menu.undoTrashCount)
              : qsTranslate("FolderGridView", "Undo delete")
        glyph: FluentIcons.ArrowUndo20
        shortcutText: menu.showShortcuts ? ShortcutText.of(Actions.shortcutFor("undoTrash")) : ""
        visible: menu.isGrid && menu.canUndoTrash
        enabled: visible
        onTriggered: menu.undoTrashTriggered()
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Move to trash")
        glyph: FluentIcons.Delete20
        glyphColor: Theme.tokens.trash
        labelColor: Theme.tokens.trash
        visible: !menu.isBookmark
        enabled: visible && (menu.isGrid ? menu.hasSelection : true)
        onTriggered: menu.moveToTrashTriggered(menu.targetPath)
    }
    MenuRow {
        text: qsTranslate("FolderGridView", "Delete permanently")
        glyph: FluentIcons.Dismiss20
        glyphColor: Theme.tokens.danger
        labelColor: Theme.tokens.danger
        visible: !menu.isBookmark
        enabled: visible && (menu.isGrid ? menu.hasSelection : true)
        onTriggered: menu.deletePermanentlyTriggered(menu.targetPath)
    }

    component MenuRow: MenuItem {
        hasGlyph: true
        shortcutText: ""
        height: visible ? implicitHeight : 0
    }

    component ContextMenuSeparator: MenuSeparator {
        height: visible ? implicitHeight : 0
        topPadding: visible ? StyleConstants.menuSeparatorVerticalPadding : 0
        bottomPadding: visible ? StyleConstants.menuSeparatorVerticalPadding : 0
    }
}
