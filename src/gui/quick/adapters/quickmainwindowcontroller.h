#pragma once

#include <QObject>
#include <QSize>
#include <QString>

#include "components/shellinfo/windowtitle.h"
#include "components/windowstate/windowstatecontroller.h"
#include "gui/ports/shellport.h"
#include "gui/ports/windowport.h"

class ActionManager;
class ContextMenuModel;
class CropController;
class FolderViewController;
class ImageViewportController;
class MainWindowShell;
class OverlayCoordinator;
class QQuickWindow;
class QuickFolderViewActions;
class Settings;
class TabManager;
class ThumbnailPanelController;
class UiEvents;
class ViewModeController;

// Everything the Quick main window controller works with. All referenced
// objects must outlive the controller.
struct QuickMainWindowContext {
    QQuickWindow &window;
    MainWindowShell &shell;
    ImageViewportController &viewport;
    OverlayCoordinator &overlays;
    ThumbnailPanelController &thumbnailPanel;
    ContextMenuModel &contextMenu;
    CropController &crop;
    FolderViewController &folderView;
    QuickFolderViewActions &folderViewActions;
    TabManager &tabManager;
    ViewModeController &viewMode;
    UiEvents &events;
    Settings &settings;
    ActionManager &actions;
};

// Window and shell ports of the Qt Quick UI. Owns the window states
// (WindowStateController: saved placement, pseudo-fullscreen, display
// memory) and persists them in Settings; keeps the window title and the
// MainWindowShell state current; turns window close requests into standby or
// exit, and dropped files into UiEvents::droppedIn. Runs the window actions
// of ActionManager (fullscreen, close fullscreen or exit).
//
// Concealing (IWindowPort::setWindowConcealed) cloaks the native window
// (DWMWA_CLOAK): it stays shown, keeps its size and renders, but DWM does not
// compose it, so neither the window-open animation nor the first frames at
// the restored size before maximizing nor the folder view filling in reach
// the screen. Window opacity is no option: it makes the window layered,
// which the Direct3D swap chain does not present to.
//
// The overlay parts of the shell port (metadata, save confirmation,
// fullscreen info bar, rename prompt, current file) and the window's pointer
// moves, fullscreen state and view mode go to the OverlayCoordinator. The
// thumbnail panel follows the window's pointer moves and exits, size,
// activation, fullscreen state and view mode. The context menu and the crop
// mode follow the view mode; the crop panel requests open and close the
// crop mode (CropController) with the size of the window's screen. The
// folder view (FolderViewController) follows the view mode and the
// fullscreen state and gets the folder view parts of the shell port: the
// directory path, the sorting indicators and the folder tree refresh. Sorting
// changes are also announced in the floating message, as in the widget UI.
// GUI thread only.
class QuickMainWindowController final : public QObject,
                                        public IWindowPort,
                                        public IShellPort {
    Q_OBJECT
public:
    explicit QuickMainWindowController(const QuickMainWindowContext &context,
                                       QObject *parent = nullptr);

    [[nodiscard]] bool isFullscreen() const;

    // With the "autoResizeWindow" setting, fits a plain window to a document
    // of the given size (QuickViewerPort::documentShown()).
    void fitWindowToDocument(QSize size);

    // IWindowPort
    void showWindow() override;
    void hideWindow() override;
    [[nodiscard]] bool isWindowVisible() const override;
    void setWindowConcealed(bool concealed) override;
    void revealWindowAfterComposition() override;
    [[nodiscard]] bool isWindowMinimized() const override;
    void raiseAndActivateWindow() override;
    void saveWindowGeometry() override;

    // IShellPort
    void setDirectoryPath(const QString &path) override;
    void setFolderViewHasImages(bool hasImages) override;
    void setCurrentInfo(const ShellFileInfo &info) override;
    void setMetadata(const MetadataEntries &entries) override;
    void setTrashUndoState(const TrashUndoState &state) override;
    void notifySortingChanged(SortingMode mode) override;
    void notifyFolderSortingChanged(SortingMode mode) override;
    void refreshFolderTree(const QString &directoryPath) override;
    void onDirectoryRenamed(const QString &oldPath, const QString &newPath) override;
    void onDirectoryRemoved(const QString &removedPath, const QString &fallbackParent) override;
    void setSaveOverlayVisible(bool visible) override;
    [[nodiscard]] bool isCropPanelActive() const override;
    void toggleCropPanel() override;
    void toggleFullscreenInfoBar() override;
    void toggleRenamePrompt(const QString &currentName,
                            const QString &targetPath = {}) override;
    [[nodiscard]] bool hasRestoredTabs() const override;
    void loadInitialRestoredTab() override;
    void activateOrOpenTabForPath(const QString &dirPath, bool loadDirectory) override;
    void openFolderInNewTab(const QString &dirPath, bool appendToEnd = false,
                            int insertIndex = -1) override;
    [[nodiscard]] std::optional<TabState> activeTabState() const override;
    void syncActiveTabNavigation(const QString &path, const QStringList &backStack,
                                 const QStringList &forwardStack) override;
    void setActiveTabError(quint64 tabId, bool hasError, const QString &message) override;
    [[nodiscard]] int folderViewFirstVisibleIndex() const override;
    [[nodiscard]] qreal folderViewScrollOffset() const override;
    void saveTabScrollAndSelection(quint64 tabId, const QString &anchorPath,
                                   qreal fallbackY,
                                   const QStringList &selectedPaths) override;
    void applyTabViewState(const TabState &tab) override;
    void restoreFolderViewScroll(int anchorIndex, qreal fallbackY) override;
    void persistTabSession() override;

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void onCloseRequested();
    void closeFullscreenOrExit();
    void toggleTaskbarInFullscreen();
    void persistPlacement(const WindowPlacement &placement);
    // Shows text in the floating message; an empty text shows nothing.
    void showMessage(const QString &text);
    void updateTitle();
    void syncTopPanelShown();

    QQuickWindow &window;
    MainWindowShell &shell;
    ImageViewportController &viewport;
    OverlayCoordinator &overlays;
    ThumbnailPanelController &thumbnailPanel;
    ContextMenuModel &contextMenu;
    CropController &crop;
    FolderViewController &folderView;
    QuickFolderViewActions &folderViewActions;
    TabManager &tabManager;
    ViewModeController &viewMode;
    UiEvents &events;
    Settings &settings;
    ActionManager &actions;
    WindowStateController windowState;
    ShellFileInfo currentInfo;
    bool windowCloaked = false;
};
