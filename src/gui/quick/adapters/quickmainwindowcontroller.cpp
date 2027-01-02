#include "quickmainwindowcontroller.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QLocale>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>

#include "components/actionmanager/actionmanager.h"
#include "components/foldertabs/tabmanager.h"
#include "components/viewmode/viewmodecontroller.h"
#include "gui/ports/uievents.h"
#include "gui/quick/adapters/quickfolderviewactions.h"
#include "gui/quick/ui/crop/cropcontroller.h"
#include "gui/quick/ui/folderview/folderviewcontroller.h"
#include "gui/quick/ui/imageviewportcontroller.h"
#include "gui/quick/ui/mainwindowshell.h"
#include "gui/quick/ui/menus/contextmenumodel.h"
#include "gui/quick/ui/overlays/notificationoverlaymodel.h"
#include "gui/quick/ui/overlays/overlaycoordinator.h"
#include "gui/quick/ui/thumbnails/thumbnailpanelcontroller.h"
#include "settings.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

namespace {
using namespace Qt::StringLiterals;

constexpr auto exitActionName = "exit"_L1;
constexpr double kPercent = 100.0;

WindowPlacement savedPlacement(Settings &settings) {
    return {
        .geometry = settings.windowGeometry(),
        .maximized = settings.maximizedWindow(),
        .display = settings.lastDisplay(),
    };
}

// The messages reuse the widget UI's translations, which lupdate files under
// the main window's context ("MW"); lupdate needs the literal context in
// every QCoreApplication::translate() call.
QString sortingMessage(SortingMode mode) {
    switch (mode) {
    case SORT_NAME:
        return QCoreApplication::translate("MW", "Sorting: By Name");
    case SORT_NAME_DESC:
        return QCoreApplication::translate("MW", "Sorting: By Name (desc.)");
    case SORT_TIME:
        return QCoreApplication::translate("MW", "Sorting: By Time");
    case SORT_TIME_DESC:
        return QCoreApplication::translate("MW", "Sorting: By Time (desc.)");
    case SORT_SIZE:
        return QCoreApplication::translate("MW", "Sorting: By File Size");
    case SORT_SIZE_DESC:
        return QCoreApplication::translate("MW", "Sorting: By File Size (desc.)");
    }
    qWarning() << "QuickMainWindowController: no message for the sorting mode" << mode;
    return {};
}

QString folderSortingMessage(SortingMode mode) {
    switch (mode) {
    case SORT_NAME:
        return QCoreApplication::translate("MW", "Folder Cover: By Name");
    case SORT_NAME_DESC:
        return QCoreApplication::translate("MW", "Folder Cover: By Name (desc.)");
    case SORT_TIME:
        return QCoreApplication::translate("MW", "Folder Cover: Oldest");
    case SORT_TIME_DESC:
        return QCoreApplication::translate("MW", "Folder Cover: Newest");
    case SORT_SIZE:
        return QCoreApplication::translate("MW", "Folder Cover: By File Size");
    case SORT_SIZE_DESC:
        return QCoreApplication::translate("MW", "Folder Cover: By File Size (desc.)");
    }
    qWarning() << "QuickMainWindowController: no message for the folder sorting mode" << mode;
    return {};
}
} // namespace

QuickMainWindowController::QuickMainWindowController(
    const QuickMainWindowContext &context, QObject *parent)
    : QObject(parent),
      window(context.window),
      shell(context.shell),
      viewport(context.viewport),
      overlays(context.overlays),
      thumbnailPanel(context.thumbnailPanel),
      contextMenu(context.contextMenu),
      crop(context.crop),
      folderView(context.folderView),
      folderViewActions(context.folderViewActions),
      tabManager(context.tabManager),
      viewMode(context.viewMode),
      events(context.events),
      settings(context.settings),
      actions(context.actions),
      windowState(context.window, savedPlacement(context.settings)) {
    window.installEventFilter(this);

    connect(&windowState, &WindowStateController::placementChanged, this,
            &QuickMainWindowController::persistPlacement);
    connect(&windowState, &WindowStateController::fullscreenChanged, &shell,
            &MainWindowShell::setFullscreen);
    connect(&windowState, &WindowStateController::fullscreenChanged, &overlays,
            &OverlayCoordinator::setFullscreen);
    connect(&windowState, &WindowStateController::fullscreenChanged, &thumbnailPanel,
            &ThumbnailPanelController::setFullscreen);
    connect(&windowState, &WindowStateController::fullscreenChanged, &folderView,
            &FolderViewController::setFullscreen);
    connect(&window, &QWindow::widthChanged, this,
            [this]() { thumbnailPanel.setWindowSize(window.size()); });
    connect(&window, &QWindow::heightChanged, this,
            [this]() { thumbnailPanel.setWindowSize(window.size()); });
    connect(&window, &QWindow::activeChanged, this, [this]() {
        if (!window.isActive()) {
            overlays.pointerLeft();
            thumbnailPanel.pointerLeftWindow();
            contextMenu.close();
        }
    });
    // Saved also when the application quits while the window rests (the
    // debounced report may still be pending).
    connect(qGuiApp, &QGuiApplication::aboutToQuit, this,
            [this]() { windowState.savePlacement(); });

    connect(&shell, &MainWindowShell::urlsDropped, &events, &UiEvents::droppedIn);

    connect(&viewMode, &ViewModeController::viewModeApplied, this, [this](ViewMode mode) {
        shell.setFolderViewActive(mode == MODE_FOLDERVIEW);
        overlays.setFolderViewActive(mode == MODE_FOLDERVIEW);
        thumbnailPanel.setFolderViewActive(mode == MODE_FOLDERVIEW);
        contextMenu.setFolderViewActive(mode == MODE_FOLDERVIEW);
        crop.setFolderViewActive(mode == MODE_FOLDERVIEW);
        folderView.setActive(mode == MODE_FOLDERVIEW);
        actions.setFolderViewActive(mode == MODE_FOLDERVIEW);
        updateTitle();
    });
    shell.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    overlays.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    overlays.setFullscreen(windowState.isFullscreen());
    thumbnailPanel.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    thumbnailPanel.setFullscreen(windowState.isFullscreen());
    contextMenu.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    crop.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    folderView.setFullscreen(windowState.isFullscreen());
    folderView.setActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    actions.setFolderViewActive(viewMode.currentViewMode() == MODE_FOLDERVIEW);
    thumbnailPanel.setWindowSize(window.size());
    connect(&thumbnailPanel, &ThumbnailPanelController::shownChanged, this,
            &QuickMainWindowController::syncTopPanelShown);
    connect(&thumbnailPanel, &ThumbnailPanelController::positionChanged, this,
            &QuickMainWindowController::syncTopPanelShown);
    connect(&thumbnailPanel, &ThumbnailPanelController::enabledChanged, this,
            &QuickMainWindowController::syncTopPanelShown);
    syncTopPanelShown();

    // The title shows the zoom, the view locks and (by setting) extended
    // details. The lock actions run on the viewport before these
    // connections, which are made later.
    connect(&viewport, &ImageViewportController::scaleChanged, this,
            &QuickMainWindowController::updateTitle);
    connect(&actions, &ActionManager::lockZoom, this, &QuickMainWindowController::updateTitle);
    connect(&actions, &ActionManager::lockView, this, &QuickMainWindowController::updateTitle);
    connect(&settings, &Settings::settingsChanged, this, [this]() {
        updateTitle();
        windowState.setShowTaskbarInFullscreen(settings.showTaskbarInFullscreen());
    });
    windowState.setShowTaskbarInFullscreen(settings.showTaskbarInFullscreen());

    connect(&actions, &ActionManager::toggleFullscreen, this,
            [this]() { windowState.toggleFullscreen(); });
    connect(&actions, &ActionManager::folderToggleFullscreen, this,
            [this]() { windowState.toggleFullscreen(); });
    connect(&actions, &ActionManager::closeFullScreenOrExit, this,
            &QuickMainWindowController::closeFullscreenOrExit);
    connect(&actions, &ActionManager::toggleTaskbarInFullscreen, this,
            &QuickMainWindowController::toggleTaskbarInFullscreen);
    connect(overlays.fullscreenChrome(), &FullscreenChromeController::minimizeRequested, this,
            [this]() { windowState.showMinimized(); });
    connect(overlays.fullscreenChrome(), &FullscreenChromeController::restoreWindowedRequested, this,
            [this]() { windowState.showWindowed(); });
    connect(overlays.fullscreenChrome(), &FullscreenChromeController::closeWindowRequested, this,
            &QuickMainWindowController::onCloseRequested);
    connect(&thumbnailPanel, &ThumbnailPanelController::minimizeRequested, this,
            [this]() { windowState.showMinimized(); });
    connect(&thumbnailPanel, &ThumbnailPanelController::restoreWindowedRequested, this,
            [this]() { windowState.showWindowed(); });
    connect(&thumbnailPanel, &ThumbnailPanelController::closeWindowRequested, this,
            &QuickMainWindowController::onCloseRequested);
    connect(&folderView, &FolderViewController::minimizeRequested, this,
            [this]() { windowState.showMinimized(); });
    connect(&shell, &MainWindowShell::fullscreenDragMoveRequested, this,
            [this](const QPointF &globalPos) { windowState.tearOffAndStartMove(globalPos); });
    connect(&folderView, &FolderViewController::restoreWindowedRequested, this,
            [this]() { windowState.showWindowed(); });
    connect(&folderView, &FolderViewController::windowDragMoveRequested, this,
            [this](const QPointF &globalPos) { windowState.startDragMove(globalPos); });
    connect(&folderView, &FolderViewController::closeWindowRequested, this,
            &QuickMainWindowController::onCloseRequested);

    updateTitle();
}

bool QuickMainWindowController::isFullscreen() const {
    return windowState.isFullscreen();
}

//------------------------------------------------------------------------------
// IWindowPort

void QuickMainWindowController::showWindow() {
    if (window.isVisible())
        return;
    if (settings.fullscreenMode())
        windowState.showFullscreen();
    else
        windowState.showWindowed();
}

void QuickMainWindowController::hideWindow() {
    window.hide();
}

bool QuickMainWindowController::isWindowVisible() const {
    return window.isVisible();
}

void QuickMainWindowController::setWindowConcealed(bool concealed) {
    if (concealed == windowCloaked)
        return;
    // winId() creates the native window of a window that was never shown;
    // the graphics configuration is applied before Core can get here.
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd) {
        qWarning() << "QuickMainWindowController: the main window has no native"
                      " handle; it cannot be"
                   << (concealed ? "concealed" : "revealed");
        return;
    }
    const BOOL cloak = concealed ? TRUE : FALSE;
    const HRESULT result = DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
    if (FAILED(result)) {
        qWarning() << "QuickMainWindowController: DWM could not"
                   << (concealed ? "cloak" : "uncloak") << "the main window, HRESULT"
                   << Qt::hex << static_cast<quint32>(result);
        return;
    }
    windowCloaked = concealed;
    if (!concealed)
        windowState.reapplyFullscreenTaskbarPolicy();
}

void QuickMainWindowController::revealWindowAfterComposition() {
    // A presented frame reaches the screen with the next DWM composition;
    // uncloaking before it can show the window's previous frame once.
    if (FAILED(DwmFlush()))
        qWarning() << "DwmFlush failed; revealing the raised window anyway";
    setWindowConcealed(false);
}

bool QuickMainWindowController::isWindowMinimized() const {
    return IsIconic(reinterpret_cast<HWND>(window.winId()));
}

void QuickMainWindowController::raiseAndActivateWindow() {
    // SetWindowPos(..., SWP_SHOWWINDOW, ...) right after a hide/minimize can
    // present the window's raw backing surface for a frame (a white flash);
    // callers conceal the window around this call. The TOPMOST/NOTOPMOST
    // toggle steals the focus from other applications.
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    }

    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);

    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    window.raise();
    window.requestActivate();
}

void QuickMainWindowController::fitWindowToDocument(QSize size) {
    if (settings.autoResizeWindow())
        windowState.fitToContent(size, settings.autoResizeLimit());
}

void QuickMainWindowController::saveWindowGeometry() {
    windowState.savePlacement();
}

//------------------------------------------------------------------------------
// IShellPort

void QuickMainWindowController::setDirectoryPath(const QString &path) {
    folderView.setDirectoryPath(path);
}

void QuickMainWindowController::setFolderViewHasImages(bool hasImages) {
    folderView.setHasImages(hasImages);
}

void QuickMainWindowController::setCurrentInfo(const ShellFileInfo &info) {
    currentInfo = info;
    updateTitle();
    overlays.setFileInfo(info);
}

void QuickMainWindowController::setMetadata(const MetadataEntries &entries) {
    overlays.setMetadata(entries);
}

void QuickMainWindowController::setTrashUndoState(const TrashUndoState &state) {
    contextMenu.setTrashUndoState(state.canUndo, state.lastBatchSize);
    folderViewActions.setTrashUndoState(state.canUndo, state.lastBatchSize);
}

// The SettingsEnums values mirror the settings enums one to one. As in
// MW::onSortingChanged() / onFolderSortingChanged(), a message announces the
// new order only in the view whose items it sorts; the folder view shows
// both in its own controls.
void QuickMainWindowController::notifySortingChanged(SortingMode mode) {
    folderView.setSortingMode(static_cast<SettingsEnums::SortingMode>(mode));
    if (viewMode.currentViewMode() == MODE_DOCUMENT)
        showMessage(sortingMessage(mode));
}

void QuickMainWindowController::notifyFolderSortingChanged(SortingMode mode) {
    folderView.setFolderSortingMode(static_cast<SettingsEnums::SortingMode>(mode));
    if (viewMode.currentViewMode() == MODE_FOLDERVIEW)
        showMessage(folderSortingMessage(mode));
}

void QuickMainWindowController::refreshFolderTree(const QString &directoryPath) {
    folderViewActions.refreshFolderTree(directoryPath);
}

void QuickMainWindowController::setSaveOverlayVisible(bool visible) {
    overlays.setSaveConfirmVisible(visible);
}

bool QuickMainWindowController::isCropPanelActive() const {
    return crop.isActive();
}

void QuickMainWindowController::toggleCropPanel() {
    if (const QScreen *screen = window.screen())
        crop.setScreenSize(screen->geometry().size());
    else
        qWarning() << "QuickMainWindowController: the window has no screen;"
                      " the screen aspect preset keeps its ratio";
    crop.toggle();
}

void QuickMainWindowController::toggleFullscreenInfoBar() {
    overlays.fullscreenChrome()->toggleInfoBar();
}

void QuickMainWindowController::toggleRenamePrompt(const QString &currentName,
                                                   const QString &targetPath) {
    overlays.toggleRename(currentName, targetPath);
}

void QuickMainWindowController::onDirectoryRenamed(const QString &oldPath,
                                                   const QString &newPath) {
    folderView.onDirectoryRenamed(oldPath, newPath);
}

void QuickMainWindowController::onDirectoryRemoved(const QString &removedPath,
                                                   const QString &fallbackParent) {
    folderView.onDirectoryRemoved(removedPath, fallbackParent);
}

bool QuickMainWindowController::hasRestoredTabs() const {
    return tabManager.hasRestoredSession();
}

void QuickMainWindowController::loadInitialRestoredTab() {
    tabManager.loadActiveTab();
}

void QuickMainWindowController::activateOrOpenTabForPath(const QString &dirPath,
                                                         bool loadDirectory) {
    tabManager.activateOrOpenExternalPath(dirPath, loadDirectory);
}

void QuickMainWindowController::openFolderInNewTab(const QString &dirPath, bool appendToEnd,
                                                    int insertIndex) {
    if (insertIndex >= 0) {
        tabManager.openPathInNewTabAt(dirPath, insertIndex);
        return;
    }
    tabManager.openPathInNewTab(
        dirPath, appendToEnd ? TabManager::TabInsertPosition::AtEnd
                             : TabManager::TabInsertPosition::AfterActive);
}

std::optional<TabState> QuickMainWindowController::activeTabState() const {
    return tabManager.tabs()->activeTab();
}

void QuickMainWindowController::syncActiveTabNavigation(const QString &path,
                                                          const QStringList &backStack,
                                                          const QStringList &forwardStack) {
    tabManager.updateActiveTabNavigation(path, backStack, forwardStack);
}

void QuickMainWindowController::setActiveTabError(quint64 tabId, bool hasError,
                                                  const QString &message) {
    tabManager.setTabError(tabId, hasError, message);
}

int QuickMainWindowController::folderViewFirstVisibleIndex() const {
    return folderView.grid()->model()->firstVisibleIndex();
}

qreal QuickMainWindowController::folderViewScrollOffset() const {
    return folderView.grid()->model()->viewOffset();
}

void QuickMainWindowController::saveTabScrollAndSelection(
    quint64 tabId, const QString &anchorPath, qreal fallbackY,
    const QStringList &selectedPaths) {
    const int idx = tabManager.tabs()->indexOfId(tabId);
    TabState *tab = tabManager.tabs()->mutableTabAt(idx);
    if (!tab || tab->hasError)
        return;
    tab->scrollAnchorPath = normalizeTabPath(anchorPath);
    tab->scrollFallbackY = std::max<qreal>(0.0, fallbackY);
    tab->selectedPaths = selectedPaths;
}

void QuickMainWindowController::applyTabViewState(const TabState &tab) {
    folderView.applyTabState(tab);
}

void QuickMainWindowController::restoreFolderViewScroll(int anchorIndex,
                                                          qreal fallbackY) {
    folderView.grid()->restoreScrollPosition(anchorIndex, fallbackY);
}

void QuickMainWindowController::persistTabSession() {
    if (!settings.rememberLastSession()) {
        settings.clearFolderTabSession();
        settings.sync();
        return;
    }
    settings.setFolderTabSession(tabManager.exportSession().toJson());
    settings.sync();
}

//------------------------------------------------------------------------------

bool QuickMainWindowController::eventFilter(QObject *watched, QEvent *event) {
    // Every pointer move over the window, whichever item handles it, like
    // the application-wide filter of the widget main window.
    if (watched == &window && event->type() == QEvent::MouseMove) {
        const auto *mouseEvent = static_cast<const QMouseEvent *>(event);
        // Update the thumbnail panel first so a newly shown top panel
        // suppresses the standalone fullscreen info bar on the same event.
        thumbnailPanel.pointerMoved(mouseEvent->position(), mouseEvent->buttons());
        overlays.pointerMoved(mouseEvent->position(), window.isActive());
    }
    if (watched == &window && event->type() == QEvent::Leave) {
        overlays.pointerLeft();
        thumbnailPanel.pointerLeftWindow();
    }
    if (watched == &window && event->type() == QEvent::Close) {
        // The window stays; standby hides it, exit tears the UI down.
        event->ignore();
        onCloseRequested();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

// As in the widget UI: closing the window suspends to standby when enabled.
// At the end of the Windows session (shutdown, logoff) the application exits
// through the normal exit path, since the window closing alone would not quit
// it (quitOnLastWindowClosed is off for standby).
void QuickMainWindowController::onCloseRequested() {
    if (qGuiApp->isSavingSession() || !settings.standbyMode()) {
        actions.invokeAction(exitActionName);
        return;
    }
    emit events.suspendRequested();
}

void QuickMainWindowController::closeFullscreenOrExit() {
    if (windowState.isFullscreen())
        windowState.showWindowed();
    else
        actions.invokeAction(exitActionName);
}

void QuickMainWindowController::toggleTaskbarInFullscreen() {
    const bool show = !windowState.isTaskbarShownInFullscreen();
    settings.setShowTaskbarInFullscreen(show);
    windowState.setShowTaskbarInFullscreen(show);
}

void QuickMainWindowController::persistPlacement(const WindowPlacement &placement) {
    settings.setWindowGeometry(placement.geometry);
    settings.setMaximizedWindow(placement.maximized);
    settings.setLastDisplay(placement.display);
}

void QuickMainWindowController::showMessage(const QString &text) {
    // The message helpers have already reported a mode without a text.
    if (text.isEmpty())
        return;
    overlays.messages()->showMessage(text);
}

void QuickMainWindowController::syncTopPanelShown() {
    overlays.fullscreenChrome()->setTopPanelShown(
        thumbnailPanel.isEnabled() &&
        thumbnailPanel.position() == SettingsEnums::PanelPosition::Top &&
        thumbnailPanel.isShown());
}

void QuickMainWindowController::updateTitle() {
    const WindowTitleState state{
        .info = currentInfo,
        .viewMode = viewMode.currentViewMode(),
        .scalePercent = qRound(viewport.currentScale() * kPercent),
        .extendedInfo = settings.windowTitleExtendedInfo(),
        .zoomLocked = viewport.isZoomLocked(),
        .viewLocked = viewport.isViewLocked(),
    };
    const QString title = windowTitleFor(state, QLocale());
    if (window.title() != title)
        window.setTitle(title);
}

