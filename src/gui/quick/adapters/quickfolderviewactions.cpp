#include "quickfolderviewactions.h"

#include <QDir>

#include "components/actionmanager/actionmanager.h"
#include "components/foldertabs/tabmanager.h"
#include "gui/quick/adapters/filesystemmodelcustom.h"
#include "gui/ports/uievents.h"
#include "gui/quick/adapters/directoryviewadapter.h"
#include "gui/quick/ui/folderview/foldergridcontroller.h"
#include "gui/quick/ui/folderview/folderpeekcontroller.h"
#include "gui/quick/ui/folderview/folderviewcontroller.h"
#include "settings.h"

QuickFolderViewActions::QuickFolderViewActions(const QuickFolderViewContext &context,
                                               QObject *parent)
    : QObject(parent),
      folderView(context.folderView),
      grid(context.grid),
      gridView(context.gridView),
      events(context.events),
      settings(context.settings),
      actions(context.actions),
      mTabManager(context.tabManager) {
    connect(&folderView, &FolderViewController::folderTreeRequested, this,
            &QuickFolderViewActions::createFolderTree);
    connect(&actions, &ActionManager::focusNameFilter, &folderView,
            &FolderViewController::focusNameFilter);
    connect(&actions, &ActionManager::toggleMasonry, &folderView,
            &FolderViewController::toggleMasonry);
    connect(&actions, &ActionManager::togglePlacesPanel, &folderView,
            &FolderViewController::togglePlacesPanel);
    if (context.peek) {
        connect(&actions, &ActionManager::folderQuickPreview, context.peek,
                &FolderPeekController::toggle);
        connect(context.peek, &FolderPeekController::itemPathRequested, &gridView,
                &DirectoryViewAdapter::itemPathRequested);
        connect(&gridView, &DirectoryViewAdapter::itemPathResolved, context.peek,
                &FolderPeekController::onItemPathResolved);
    }
    forwardIntents();
    forwardGridRequests();
    connectTabs(context.tabManager);
    storeLayout();
}

// The tree model is handed to QML through the controller, so the controller
// lets go of it before it is destroyed.
QuickFolderViewActions::~QuickFolderViewActions() {
    folderView.setFolderTree(nullptr);
}

// FolderView's constructor: folders only, watched from the root.
void QuickFolderViewActions::createFolderTree() {
    if (folderTree)
        return;
    folderTree = std::make_unique<FileSystemModelCustom>();
    folderTree->setFilter(QDir::NoDotAndDotDot | QDir::AllDirs);
    folderTree->setRootPath(QString());
    folderView.setFolderTree(folderTree.get());
}

// FolderView::refreshFilesystemModel().
void QuickFolderViewActions::refreshFolderTree(const QString &directoryPath) {
    // Before the first activation there is no tree to re-read; it lists the
    // current state when it is created.
    if (!folderTree)
        return;
    folderView.beginFolderTreeRefresh(directoryPath);
    folderTree->refreshPath(directoryPath);
    folderView.endFolderTreeRefresh();
}

void QuickFolderViewActions::setTrashUndoState(bool canUndo, int batchSize) {
    grid.setTrashUndoState(canUndo, batchSize);
}

// The SettingsEnums values mirror the settings enums one to one.
void QuickFolderViewActions::forwardIntents() {
    UiEvents *uiEvents = &events;
    connect(&folderView, &FolderViewController::sortingSelected, uiEvents,
            [uiEvents](SettingsEnums::SortingMode mode) {
                emit uiEvents->sortingSelected(static_cast<SortingMode>(mode));
            });
    connect(&folderView, &FolderViewController::folderSortingSelected, uiEvents,
            [uiEvents](SettingsEnums::SortingMode mode) {
                emit uiEvents->folderSortingSelected(static_cast<SortingMode>(mode));
            });
    connect(&folderView, &FolderViewController::formatFilterSelected, uiEvents,
            &UiEvents::formatFilterSelected);
    connect(&folderView, &FolderViewController::nameFilterSelected, uiEvents,
            &UiEvents::nameFilterSelected);
    connect(&folderView, &FolderViewController::directorySelected, uiEvents,
            &UiEvents::pathOpened);
    connect(&folderView, &FolderViewController::openDirectoryInNewTabRequested, uiEvents,
            &UiEvents::openFolderInNewTabRequested);
    connect(&folderView, &FolderViewController::createDirectoryInRequested, uiEvents,
            &UiEvents::createDirectoryInRequested);
    connect(&folderView, &FolderViewController::showPathInDirectoryRequested, uiEvents,
            &UiEvents::showPathInDirectoryRequested);
    connect(&folderView, &FolderViewController::renamePathDialogRequested, uiEvents,
            &UiEvents::renamePathDialogRequested);
    connect(&folderView, &FolderViewController::removePathsRequested, uiEvents,
            &UiEvents::removePathsRequested);
    connect(&folderView, &FolderViewController::addPathsToBatchRequested, uiEvents,
            &UiEvents::addPathsToBatchRequested);
    connect(&folderView, &FolderViewController::copyUrlsRequested, uiEvents,
            &UiEvents::copyUrlsRequested);
    connect(&folderView, &FolderViewController::moveUrlsRequested, uiEvents,
            &UiEvents::moveUrlsRequested);
    connect(&grid, &FolderGridController::batchConversionRequested, uiEvents,
            &UiEvents::batchConversionRequested);
    connect(&grid, &FolderGridController::batchAddRequested, uiEvents,
            &UiEvents::batchAddRequested);
    connect(&folderView, &FolderViewController::filesystemViewReady, uiEvents,
            &UiEvents::filesystemViewReady);
    connect(&gridView, &ThumbnailListModel::visibleThumbnailsReady, uiEvents,
            &UiEvents::visibleThumbnailsReady);
}

void QuickFolderViewActions::forwardGridRequests() {
    DirectoryViewAdapter *view = &gridView;
    connect(&grid, &FolderGridController::draggedOver, view, &DirectoryViewAdapter::draggedOver);
    connect(&grid, &FolderGridController::openSelectedRequested, view,
            &DirectoryViewAdapter::openSelectedRequested);
    connect(&grid, &FolderGridController::openDirectoryInNewTabRequested, &events,
            &UiEvents::openDirectoryIndexInNewTabRequested);
    connect(&grid, &FolderGridController::urlsDropped, view,
            &DirectoryViewAdapter::droppedInto);
    FolderGridController *gridController = &grid;
    connect(&actions, &ActionManager::folderOpenSelected, gridController,
            &FolderGridController::activateCurrent);
    connect(&actions, &ActionManager::folderSelectAll, gridController,
            &FolderGridController::selectAll);
    connect(&actions, &ActionManager::folderMoveLeft, gridController,
            &FolderGridController::selectPrevious);
    connect(&actions, &ActionManager::folderMoveRight, gridController,
            &FolderGridController::selectNext);
    connect(&actions, &ActionManager::folderMoveUp, gridController,
            &FolderGridController::selectAbove);
    connect(&actions, &ActionManager::folderMoveDown, gridController,
            &FolderGridController::selectBelow);
    connect(&actions, &ActionManager::folderPageUp, gridController,
            &FolderGridController::pageUp);
    connect(&actions, &ActionManager::folderPageDown, gridController,
            &FolderGridController::pageDown);
    connect(&actions, &ActionManager::folderFirstItem, gridController,
            &FolderGridController::selectFirst);
    connect(&actions, &ActionManager::folderLastItem, gridController,
            &FolderGridController::selectLast);
}

void QuickFolderViewActions::storeLayout() {
    Settings *store = &settings;
    connect(&grid, &FolderGridController::iconSizeCommitted, store,
            &Settings::setFolderViewIconSize);
    connect(&folderView, &FolderViewController::placesPanelEnabledRequested, store,
            &Settings::setPlacesPanel);
    connect(&folderView, &FolderViewController::masonryEnabledRequested, store,
            &Settings::setFolderViewMasonry);
    connect(&folderView, &FolderViewController::placesPanelWidthRequested, store,
            &Settings::setPlacesPanelWidth);
    connect(&folderView, &FolderViewController::bookmarksExpandedRequested, store,
            &Settings::setPlacesPanelBookmarksExpanded);
    connect(&folderView, &FolderViewController::treeExpandedRequested, store,
            &Settings::setPlacesPanelTreeExpanded);
    connect(&folderView, &FolderViewController::bookmarksRequested, store,
            &Settings::setBookmarks);
}

void QuickFolderViewActions::connectTabs(TabManager *tabManager) {
    if (!tabManager)
        return;

    connect(&actions, &ActionManager::folderNewTab, tabManager, &TabManager::createNewTab);
    connect(&actions, &ActionManager::folderCloseTab, tabManager, &TabManager::closeActiveTab);
    connect(&actions, &ActionManager::folderNextTab, tabManager, &TabManager::activateNextTab);
    connect(&actions, &ActionManager::folderPrevTab, tabManager, &TabManager::activatePreviousTab);
    connect(&actions, &ActionManager::folderTab1, tabManager, [tabManager]() { tabManager->activateTabByNumber(1); });
    connect(&actions, &ActionManager::folderTab2, tabManager, [tabManager]() { tabManager->activateTabByNumber(2); });
    connect(&actions, &ActionManager::folderTab3, tabManager, [tabManager]() { tabManager->activateTabByNumber(3); });
    connect(&actions, &ActionManager::folderTab4, tabManager, [tabManager]() { tabManager->activateTabByNumber(4); });
    connect(&actions, &ActionManager::folderTab5, tabManager, [tabManager]() { tabManager->activateTabByNumber(5); });
    connect(&actions, &ActionManager::folderTab6, tabManager, [tabManager]() { tabManager->activateTabByNumber(6); });
    connect(&actions, &ActionManager::folderTab7, tabManager, [tabManager]() { tabManager->activateTabByNumber(7); });
    connect(&actions, &ActionManager::folderTab8, tabManager, [tabManager]() { tabManager->activateTabByNumber(8); });
    connect(&actions, &ActionManager::folderTab9, tabManager, [tabManager]() { tabManager->activateTabByNumber(9); });

    connect(tabManager, &TabManager::tabLoadRequested, &events, &UiEvents::tabLoadRequested);

    const auto syncActiveTabState = [tabManager]() {
        tabManager->captureActiveTabState();
        emit tabManager->sessionChanged();
    };
    connect(&folderView, &FolderViewController::nameFilterSelected, tabManager, syncActiveTabState);
}
