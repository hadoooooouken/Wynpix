#include "folderviewcontroller.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QGuiApplication>

#include <utility>

#include "components/foldertabs/tabdropvalidation.h"

namespace {
constexpr int kFirstSortingMode = static_cast<int>(SettingsEnums::SortingMode::Name);
constexpr int kLastSortingMode = static_cast<int>(SettingsEnums::SortingMode::TimeDescending);

// Directories are compared case-insensitively with forward slashes.
QString normalizedDirectory(const QString &path) {
    if (path.isEmpty())
        return {};
    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
}

bool isSortingMode(int mode) {
    return mode >= kFirstSortingMode && mode <= kLastSortingMode;
}

// A folder, or a link to one.
bool isFolder(const QFileInfo &info) {
    if (info.isDir())
        return true;
    return info.isSymLink() && QFileInfo(info.symLinkTarget()).isDir();
}

bool isDriveRootPath(const QString &path) {
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    const QString candidate = info.exists() ? info.absoluteFilePath() : QDir::cleanPath(path);
    return QDir(candidate).isRoot();
}

Qt::KeyboardModifiers effectiveDropModifiers(int modifiers) {
    if (modifiers >= 0)
        return Qt::KeyboardModifiers::fromInt(modifiers);
    return QGuiApplication::queryKeyboardModifiers();
}
} // namespace

FolderViewController::FolderViewController(FolderGridController &grid,
                                           const UiSettingsSnapshot &settings,
                                           const QString &homePath, QObject *parent)
    : QObject(parent),
      mGrid(grid),
      mBookmarks(homePath),
      mHomePath(homePath),
      mSortingMode(settings.folderView.sortingMode) {
    connect(&mBookmarks, &BookmarksModel::pathsChanged, this,
            &FolderViewController::bookmarksRequested);
    connect(&mFormatFilter, &FormatFilterModel::filterSelected, this,
            &FolderViewController::formatFilterSelected);
    connect(&mGrid, &FolderGridController::dropMenuRequested, this, [this]() {
        cancelPendingDrop();
        cancelPendingTabDrop();
    });
    mNameFilterTimer.setSingleShot(true);
    mNameFilterTimer.setInterval(kNameFilterDelayMs);
    connect(&mNameFilterTimer, &QTimer::timeout, this,
            [this]() { emit nameFilterSelected(mNameFilter); });
    applySettings(settings);
}

FolderViewController::~FolderViewController() = default;

FolderGridController *FolderViewController::grid() const {
    return &mGrid;
}

FolderPeekController *FolderViewController::peek() const {
    return mPeek.data();
}

void FolderViewController::setPeek(FolderPeekController *peek) {
    if (mPeek == peek)
        return;
    mPeek = peek;
    emit peekChanged();
}

TabManager *FolderViewController::tabManager() const {
    return mTabManager.data();
}

void FolderViewController::setTabManager(TabManager *tabManager) {
    if (mTabManager == tabManager)
        return;
    if (mTabManager)
        disconnect(mTabManager->tabs(), nullptr, this, nullptr);
    cancelPendingTabDrop();
    mTabManager = tabManager;
    if (mTabManager) {
        TabModel *tabs = mTabManager->tabs();
        connect(tabs, &QAbstractItemModel::rowsRemoved, this,
                &FolderViewController::validatePendingTabDrop);
        connect(tabs, &QAbstractItemModel::modelReset, this,
                &FolderViewController::validatePendingTabDrop);
        connect(tabs, &QAbstractItemModel::dataChanged, this,
                &FolderViewController::validatePendingTabDrop);
    }
    emit tabManagerChanged();
}

BookmarksModel *FolderViewController::bookmarks() {
    return &mBookmarks;
}

FormatFilterModel *FolderViewController::formatFilter() {
    return &mFormatFilter;
}

QAbstractItemModel *FolderViewController::folderTree() const {
    return mTree.data();
}

QModelIndex FolderViewController::currentFolder() const {
    return mCurrentFolder;
}

bool FolderViewController::hasCurrentFolder() const {
    return mCurrentFolder.isValid();
}

bool FolderViewController::isActive() const {
    return mActive;
}

bool FolderViewController::isCreated() const {
    return mCreated;
}

bool FolderViewController::isFullscreen() const {
    return mFullscreen;
}

QString FolderViewController::directoryPath() const {
    return QDir::toNativeSeparators(mDirectoryPath);
}

QUrl FolderViewController::bookmarkDialogFolder() const {
    const bool exists = !mDirectoryPath.isEmpty() && QDir(mDirectoryPath).exists();
    return QUrl::fromLocalFile(exists ? mDirectoryPath : mHomePath);
}

int FolderViewController::sortingMode() const {
    return static_cast<int>(mSortingMode);
}

int FolderViewController::folderSortingMode() const {
    return static_cast<int>(mFolderSortingMode);
}

QString FolderViewController::nameFilter() const {
    return mNameFilter;
}

bool FolderViewController::isPlacesPanelEnabled() const {
    return mPlacesPanelEnabled;
}

bool FolderViewController::isPlacesPanelShown() const {
    return mPlacesPanelEnabled && (mViewWidth == 0 || mViewWidth >= kPlacesPanelMinimumViewWidth);
}

int FolderViewController::placesPanelWidth() const {
    return mPlacesPanelWidth;
}

int FolderViewController::placesPanelMinimumWidth() {
    return kPlacesPanelMinimumWidth;
}

bool FolderViewController::bookmarksExpanded() const {
    return mBookmarksExpanded;
}

bool FolderViewController::treeExpanded() const {
    return mTreeExpanded;
}

bool FolderViewController::isExitButtonVisible() const {
    return mExitButtonVisible;
}

bool FolderViewController::hasImages() const {
    return mHasImages;
}

void FolderViewController::setHasImages(bool hasImages) {
    if (mHasImages == hasImages)
        return;
    mHasImages = hasImages;
    emit hasImagesChanged();
}

//------------------------------------------------------------------------------
// Application

// FolderView::readSettings().
void FolderViewController::applySettings(const UiSettingsSnapshot &settings) {
    const FolderViewSettings &folderView = settings.folderView;
    setPlacesPanelState(folderView.placesPanel, folderView.placesPanelWidth,
                        folderView.bookmarksExpanded, folderView.treeExpanded);
    setSortingMode(folderView.sortingMode);
    setFolderSortingMode(folderView.folderSortingMode);
    mDropAction = folderView.dropAction;
    mFormatFilter.setVideoFormatsVisible(folderView.showVideoFiles);
    mFormatFilter.setCheckedExtensions(folderView.formatFilter);
    mBookmarks.setPaths(folderView.bookmarks);
    if (mExitButtonVisible != folderView.standbyMode) {
        mExitButtonVisible = folderView.standbyMode;
        emit exitButtonVisibleChanged();
    }
    mGrid.applySettings(settings);
}

void FolderViewController::applyGlobalSettings(const UiSettingsSnapshot &settings) {
    applySettings(settings);
}

void FolderViewController::applyTabState(const TabState &tab) {
    mNameFilterTimer.stop();
    if (mNameFilter != tab.nameFilter) {
        mNameFilter = tab.nameFilter;
        emit nameFilterChanged();
    }
    mGrid.clearPendingScrollRestore();
    setDirectoryPath(nativeTabPath(tab.path));
}

void FolderViewController::setActive(bool active) {
    if (active == mActive)
        return;
    mActive = active;
    emit activeChanged();
    if (!active) {
        if (mPeek)
            mPeek->close();
        cancelPendingDrop();
        cancelPendingTabDrop();
        mGrid.cancelPendingDrop();
        mGrid.focusLost();
        return;
    }
    if (!mCreated) {
        mCreated = true;
        emit createdChanged();
    }
    if (!mTree)
        emit folderTreeRequested();
}

void FolderViewController::setFullscreen(bool fullscreen) {
    if (fullscreen == mFullscreen)
        return;
    mFullscreen = fullscreen;
    emit fullscreenChanged();
}

void FolderViewController::setFolderTree(QFileSystemModel *tree) {
    if (tree == mTree)
        return;
    if (mTree)
        disconnect(mTree, nullptr, this, nullptr);
    mTree = tree;
    mCurrentFolder = {};
    if (mTree) {
        connect(mTree, &QFileSystemModel::directoryLoaded, this,
                &FolderViewController::onDirectoryLoaded);
    }
    emit folderTreeChanged();
    updateCurrentFolder();
    notifyIfFilesystemViewReady();
}

// FolderView::setDirectoryPath().
void FolderViewController::setDirectoryPath(const QString &path) {
    if (mPeek)
        mPeek->close();
    if (path != mDirectoryPath) {
        mDirectoryPath = path;
        emit directoryPathChanged();
    }
    mReadyReported = false;
    mDirectoryToLoad = normalizedDirectory(QFileInfo(path).absolutePath());
    mBookmarks.setCurrentPath(path);
    updateCurrentFolder();
    notifyIfFilesystemViewReady();
}

void FolderViewController::setSortingMode(SettingsEnums::SortingMode mode) {
    if (mode == mSortingMode)
        return;
    mSortingMode = mode;
    emit sortingModeChanged();
}

void FolderViewController::setFolderSortingMode(SettingsEnums::SortingMode mode) {
    if (mode == mFolderSortingMode)
        return;
    mFolderSortingMode = mode;
    emit folderSortingModeChanged();
}

// FolderView::refreshFilesystemModel().
void FolderViewController::beginFolderTreeRefresh(const QString &path) {
    mLoadedDirectories.clear();
    mReadyReported = false;
    mDirectoryToLoad = path.isEmpty() ? QString()
                                      : normalizedDirectory(QFileInfo(path).absolutePath());
}

void FolderViewController::endFolderTreeRefresh() {
    notifyIfFilesystemViewReady();
}

// The view exists only once active: a hidden view has no field to focus.
void FolderViewController::focusNameFilter() {
    if (!mActive)
        return;
    if (mPeek)
        mPeek->close();
    emit nameFilterFocusRequested();
}

// The tree knows the folders up to path once asked for its index; the
// folders above it are listed here, as the widget tree view listed them when
// it expanded to the folder. The readiness waits for the parent; the tree
// scrolls to the folder now and after each of them was listed.
void FolderViewController::updateCurrentFolder() {
    QModelIndex folder;
    if (mTree && !mDirectoryPath.isEmpty())
        folder = mTree->index(mDirectoryPath);
    if (folder != QModelIndex(mCurrentFolder)) {
        mCurrentFolder = folder;
        emit currentFolderChanged();
    }
    mListingAncestors.clear();
    if (!folder.isValid())
        return;
    for (QModelIndex ancestor = folder.parent(); ancestor.isValid(); ancestor = ancestor.parent()) {
        if (!mTree->canFetchMore(ancestor))
            continue;
        mListingAncestors.insert(normalizedDirectory(mTree->filePath(ancestor)));
        mTree->fetchMore(ancestor);
    }
    emit currentFolderScrollRequested();
}

void FolderViewController::onDirectoryLoaded(const QString &path) {
    const QString directory = normalizedDirectory(path);
    mLoadedDirectories.insert(directory);
    if (mListingAncestors.remove(directory))
        emit currentFolderScrollRequested();
    notifyIfFilesystemViewReady();
}

// FolderView::notifyFilesystemViewReady().
void FolderViewController::notifyIfFilesystemViewReady() {
    if (mReadyReported || mViewWidth == 0)
        return;
    if (!isPlacesPanelShown() || !mTreeExpanded) {
        mReadyReported = true;
        emit filesystemViewReady();
        return;
    }
    // A drive root has no parent in the tree model, so no directoryLoaded can
    // arrive for the directory to wait for: its row is all there is to load.
    if (mCurrentFolder.isValid() && !mCurrentFolder.parent().isValid()) {
        mReadyReported = true;
        emit filesystemViewReady();
        return;
    }
    if (mDirectoryToLoad.isEmpty() || !mLoadedDirectories.contains(mDirectoryToLoad))
        return;
    mReadyReported = true;
    emit filesystemViewReady();
}

void FolderViewController::setPlacesPanelState(bool enabled, int width, bool bookmarks,
                                               bool tree) {
    const int boundedWidth = qMax(kPlacesPanelMinimumWidth, width);
    if (enabled == mPlacesPanelEnabled && boundedWidth == mPlacesPanelWidth &&
        bookmarks == mBookmarksExpanded && tree == mTreeExpanded)
        return;
    mPlacesPanelEnabled = enabled;
    mPlacesPanelWidth = boundedWidth;
    mBookmarksExpanded = bookmarks;
    mTreeExpanded = tree;
    emit placesPanelChanged();
    notifyIfFilesystemViewReady();
}

//------------------------------------------------------------------------------
// View

void FolderViewController::setViewWidth(qreal width) {
    const int viewWidth = qMax(0, static_cast<int>(width));
    if (viewWidth == mViewWidth)
        return;
    const bool shown = isPlacesPanelShown();
    mViewWidth = viewWidth;
    if (shown != isPlacesPanelShown())
        emit placesPanelChanged();
    notifyIfFilesystemViewReady();
}

void FolderViewController::selectSorting(int mode) {
    if (!isSortingMode(mode)) {
        qWarning() << "FolderViewController ignores the sorting mode" << mode;
        return;
    }
    emit sortingSelected(static_cast<SettingsEnums::SortingMode>(mode));
}

void FolderViewController::selectFolderSorting(int mode) {
    if (!isSortingMode(mode)) {
        qWarning() << "FolderViewController ignores the folder sorting mode" << mode;
        return;
    }
    emit folderSortingSelected(static_cast<SettingsEnums::SortingMode>(mode));
}

void FolderViewController::editNameFilter(const QString &text) {
    if (text != mNameFilter) {
        mNameFilter = text;
        emit nameFilterChanged();
    }
    mNameFilterTimer.start();
}

void FolderViewController::setPlacesPanelEnabled(bool enabled) {
    if (enabled == mPlacesPanelEnabled)
        return;
    setPlacesPanelState(enabled, mPlacesPanelWidth, mBookmarksExpanded, mTreeExpanded);
    emit placesPanelEnabledRequested(enabled);
}

void FolderViewController::setMasonryEnabled(bool enabled) {
    if (enabled == mGrid.masonryEnabled())
        return;
    mGrid.setMasonryEnabled(enabled);
    emit masonryEnabledRequested(enabled);
}

void FolderViewController::toggleMasonry() {
    setMasonryEnabled(!mGrid.masonryEnabled());
}

void FolderViewController::togglePlacesPanel() {
    setPlacesPanelEnabled(!mPlacesPanelEnabled);
}

void FolderViewController::resizePlacesPanel(int width) {
    const int boundedWidth = qMax(kPlacesPanelMinimumWidth, width);
    if (boundedWidth == mPlacesPanelWidth)
        return;
    setPlacesPanelState(mPlacesPanelEnabled, boundedWidth, mBookmarksExpanded, mTreeExpanded);
    emit placesPanelWidthRequested(boundedWidth);
}

void FolderViewController::toggleBookmarks() {
    setPlacesPanelState(mPlacesPanelEnabled, mPlacesPanelWidth, !mBookmarksExpanded,
                        mTreeExpanded);
    emit bookmarksExpandedRequested(mBookmarksExpanded);
}

void FolderViewController::toggleTree() {
    setPlacesPanelState(mPlacesPanelEnabled, mPlacesPanelWidth, mBookmarksExpanded,
                        !mTreeExpanded);
    emit treeExpandedRequested(mTreeExpanded);
}

QString FolderViewController::folderPathForIndex(const QModelIndex &index) const {
    if (!mTree || !index.isValid() || index.model() != mTree) {
        qWarning() << "FolderViewController cannot open a folder outside the folder tree";
        return {};
    }
    return mTree->fileInfo(index).absoluteFilePath();
}

void FolderViewController::openBookmark(const QString &path) {
    if (!path.isEmpty())
        emit directorySelected(path);
}

void FolderViewController::openBookmarkInNewTab(const QString &path) {
    if (!path.isEmpty())
        emit openDirectoryInNewTabRequested(path, false, -1);
}

void FolderViewController::openFolder(const QModelIndex &index) {
    const QString path = folderPathForIndex(index);
    if (!path.isEmpty())
        emit directorySelected(path);
}

void FolderViewController::openFolderInNewTab(const QModelIndex &index) {
    const QString path = folderPathForIndex(index);
    if (!path.isEmpty())
        emit openDirectoryInNewTabRequested(path, false, -1);
}

void FolderViewController::openPathInNewTab(const QString &path) {
    if (!path.isEmpty())
        emit openDirectoryInNewTabRequested(path, false, -1);
}

void FolderViewController::requestBookmarkContextMenu(const QString &path, QPointF position) {
    if (path.isEmpty() || isDriveRootPath(path))
        return;
    const QFileInfo info(path);
    if (!info.exists() || !isFolder(info))
        return;
    emit folderContextMenuRequested(info.absoluteFilePath(),
                                    static_cast<int>(ContextMenuMode::Bookmark), position);
}

void FolderViewController::requestTreeFolderContextMenu(const QModelIndex &index,
                                                        QPointF position) {
    const QString path = folderPathForIndex(index);
    if (path.isEmpty() || isDriveRootPath(path))
        return;
    emit folderContextMenuRequested(path, static_cast<int>(ContextMenuMode::Tree), position);
}

void FolderViewController::requestCreateDirectoryIn(const QString &path) {
    if (!path.isEmpty())
        emit createDirectoryInRequested(path);
}

void FolderViewController::requestShowPathInDirectory(const QString &path) {
    if (!path.isEmpty())
        emit showPathInDirectoryRequested(path);
}

void FolderViewController::requestRenamePath(const QString &path) {
    if (path.isEmpty() || isDriveRootPath(path))
        return;
    emit renamePathDialogRequested(path);
}

void FolderViewController::requestRemovePath(const QString &path, bool trash) {
    if (path.isEmpty() || isDriveRootPath(path))
        return;
    emit removePathsRequested({path}, trash);
}

void FolderViewController::requestAddPathToBatch(const QString &path) {
    if (!path.isEmpty())
        emit addPathsToBatchRequested({path});
}

void FolderViewController::onDirectoryRenamed(const QString &oldPath, const QString &newPath) {
    mBookmarks.renamePathPrefix(oldPath, newPath);
    if (mTabManager)
        mTabManager->renameDirectoryPrefix(oldPath, newPath);
}

void FolderViewController::onDirectoryRemoved(const QString &removedPath,
                                              const QString &fallbackParent) {
    mBookmarks.removePathPrefix(removedPath);
    if (mTabManager)
        mTabManager->handleDirectoryRemoved(removedPath, fallbackParent);
}

void FolderViewController::listFolder(const QModelIndex &index) {
    if (!mTree || !index.isValid() || index.model() != mTree) {
        qWarning() << "FolderViewController cannot list a folder outside the folder tree";
        return;
    }
    if (mTree->canFetchMore(index))
        mTree->fetchMore(index);
}

void FolderViewController::addBookmark(const QUrl &folder) {
    const QString path = folder.toLocalFile();
    if (path.isEmpty()) {
        qWarning() << "FolderViewController cannot bookmark" << folder;
        return;
    }
    mBookmarks.add(path);
}

// FolderView::onDroppedInByIndex().
bool FolderViewController::requestDropOnFolder(const QList<QUrl> &urls, const QModelIndex &index,
                                                 QPointF position) {
    if (!mTree || !index.isValid() || index.model() != mTree) {
        qWarning() << "FolderViewController cannot drop onto a folder outside the folder tree";
        return false;
    }
    const QString destination = mTree->filePath(index);
    if (destination.isEmpty())
        return false;
    const QString normalizedDestination = normalizedDirectory(destination);
    QList<QString> paths;
    for (const QUrl &url : urls) {
        const QString localPath = url.toLocalFile();
        if (localPath.isEmpty() || normalizedDirectory(localPath) == normalizedDestination)
            continue;
        paths.append(localPath);
    }
    if (paths.isEmpty())
        return false;
    dispatchDrop(std::move(paths), destination, position);
    return true;
}

// BookmarksItem::dropEvent(): folders become bookmarks, files go into the
// bookmarked folder.
bool FolderViewController::requestDropOnBookmark(const QList<QUrl> &urls, const QString &path,
                                                   QPointF position) {
    bool bookmarked = false;
    QList<QString> files;
    for (const QUrl &url : urls) {
        const QString localPath = url.toLocalFile();
        if (localPath.isEmpty())
            continue;
        const QFileInfo info(localPath);
        if (isFolder(info)) {
            mBookmarks.add(localPath);
            bookmarked = true;
        } else if (info.isFile()) {
            files.append(localPath);
        }
    }
    if (files.isEmpty() || path.isEmpty())
        return bookmarked;
    dispatchDrop(std::move(files), path, position);
    return true;
}

void FolderViewController::dispatchDrop(QList<QString> paths, QString destination,
                                        QPointF position) {
    mGrid.cancelPendingDrop();
    cancelPendingTabDrop();
    if (mDropAction == SettingsEnums::FolderDropAction::Copy) {
        cancelPendingDrop();
        requestTransfer(paths, destination, Qt::CopyAction);
        return;
    }
    if (mDropAction == SettingsEnums::FolderDropAction::Move) {
        cancelPendingDrop();
        requestTransfer(paths, destination, Qt::MoveAction);
        return;
    }
    mPendingDrop = PendingDrop{
        .paths = std::move(paths),
        .destination = std::move(destination),
    };
    emit dropMenuRequested(position);
}

void FolderViewController::completePendingDrop(int action) {
    if (!mPendingDrop)
        return;
    const PendingDrop pending = std::move(*mPendingDrop);
    mPendingDrop.reset();
    requestTransfer(pending.paths, pending.destination, static_cast<Qt::DropAction>(action));
}

void FolderViewController::cancelPendingDrop() {
    if (!mPendingDrop)
        return;
    mPendingDrop.reset();
    emit dropMenuClosed();
}

bool FolderViewController::canDropOnTab(int index, const QList<QUrl> &urls) const {
    return mTabManager && mTabManager->canDropOnTab(index, urls);
}

int FolderViewController::resolvedTabDropCursorAction(int index, const QList<QUrl> &urls,
                                                      int supportedActions,
                                                      int modifiers) const {
    if (!mTabManager || !mTabManager->canDropOnTab(index, urls))
        return static_cast<int>(Qt::IgnoreAction);

    const ResolvedTabDropAction resolved = resolveTabDropAction(
        static_cast<FolderDropAction>(mDropAction), effectiveDropModifiers(modifiers));
    const Qt::DropAction desired =
        (resolved == ResolvedTabDropAction::Move) ? Qt::MoveAction : Qt::CopyAction;
    const Qt::DropActions supported = Qt::DropActions::fromInt(supportedActions);
    if (supported.testFlag(desired))
        return static_cast<int>(desired);
    if (supported.testFlag(Qt::CopyAction))
        return static_cast<int>(Qt::CopyAction);
    if (supported.testFlag(Qt::MoveAction))
        return static_cast<int>(Qt::MoveAction);
    return static_cast<int>(Qt::IgnoreAction);
}

bool FolderViewController::canDropFoldersOnNewTab(const QList<QUrl> &urls) const {
    return mTabManager && mTabManager->canDropFoldersOnStrip(urls);
}

bool FolderViewController::requestDropOnTab(int index, const QList<QUrl> &urls, QPointF position,
                                            int modifiers) {
    if (!mTabManager)
        return false;
    const TabDropValidationResult validation = mTabManager->validateDropOnTab(index, urls);
    if (!validation.valid)
        return false;

    const std::optional<TabState> targetTab = mTabManager->tabs()->tabAt(index);
    if (!targetTab)
        return false;

    mGrid.cancelPendingDrop();
    cancelPendingDrop();

    const ResolvedTabDropAction action = resolveTabDropAction(
        static_cast<FolderDropAction>(mDropAction), effectiveDropModifiers(modifiers));
    if (action == ResolvedTabDropAction::Copy) {
        cancelPendingTabDrop();
        requestTransfer(validation.transferPaths, validation.destinationDir, Qt::CopyAction);
        return true;
    }
    if (action == ResolvedTabDropAction::Move) {
        cancelPendingTabDrop();
        requestTransfer(validation.transferPaths, validation.destinationDir, Qt::MoveAction);
        return true;
    }

    const StripDropValidationResult folderValidation = mTabManager->validateDropOnStrip(urls);
    mPendingTabDrop = PendingTabDrop{
        .tabId = targetTab->id,
        .paths = validation.transferPaths,
        .destination = validation.destinationDir,
        .folderPaths = folderValidation.valid ? folderValidation.folderPaths : QStringList{},
    };
    emit tabDropMenuRequested(position, folderValidation.valid);
    return true;
}

std::optional<FolderViewController::ValidatedPendingTabDrop>
FolderViewController::takeValidPendingTabDrop() {
    if (!mPendingTabDrop)
        return std::nullopt;
    PendingTabDrop pending = std::move(*mPendingTabDrop);
    mPendingTabDrop.reset();

    if (!mTabManager)
        return std::nullopt;
    const int tabIndex = mTabManager->tabs()->indexOfId(pending.tabId);
    const std::optional<TabState> tab = mTabManager->tabs()->tabAt(tabIndex);
    if (!tab || tab->hasError || tabPathKey(tab->path) != tabPathKey(pending.destination))
        return std::nullopt;
    return ValidatedPendingTabDrop{std::move(pending), tabIndex};
}

void FolderViewController::completePendingTabDrop(int action) {
    const std::optional<ValidatedPendingTabDrop> pending = takeValidPendingTabDrop();
    if (!pending)
        return;

    requestTransfer(pending->drop.paths, pending->drop.destination,
                    static_cast<Qt::DropAction>(action));
}

void FolderViewController::completePendingTabDropOpenInNewTab() {
    const std::optional<ValidatedPendingTabDrop> pending = takeValidPendingTabDrop();
    if (!pending || pending->drop.folderPaths.isEmpty())
        return;

    int nextInsertIndex = pending->tabIndex + 1;
    for (const QString &folderPath : pending->drop.folderPaths) {
        const int countBefore = mTabManager->count();
        const bool alreadyOpen =
            mTabManager->tabs()->indexOfPath(normalizeTabPath(folderPath)) >= 0;
        emit openDirectoryInNewTabRequested(folderPath, false, nextInsertIndex);
        if (mTabManager->count() > countBefore || !alreadyOpen)
            ++nextInsertIndex;
    }
}

void FolderViewController::cancelPendingTabDrop() {
    if (!mPendingTabDrop)
        return;
    mPendingTabDrop.reset();
    emit tabDropMenuClosed();
}

void FolderViewController::validatePendingTabDrop() {
    if (!mPendingTabDrop)
        return;
    if (!mTabManager) {
        cancelPendingTabDrop();
        return;
    }
    const int tabIndex = mTabManager->tabs()->indexOfId(mPendingTabDrop->tabId);
    const std::optional<TabState> tab = mTabManager->tabs()->tabAt(tabIndex);
    if (!tab || tab->hasError ||
        tabPathKey(tab->path) != tabPathKey(mPendingTabDrop->destination)) {
        cancelPendingTabDrop();
    }
}

bool FolderViewController::requestDropFoldersOnNewTab(const QList<QUrl> &urls) {
    if (!mTabManager)
        return false;
    const StripDropValidationResult validation = mTabManager->validateDropOnStrip(urls);
    if (!validation.valid)
        return false;

    for (const QString &folderPath : validation.folderPaths)
        emit openDirectoryInNewTabRequested(folderPath, true, -1);
    return true;
}

bool FolderViewController::dropFoldersOnBookmarks(const QList<QUrl> &urls) {
    return mBookmarks.addFolders(urls);
}

void FolderViewController::requestMinimize() {
    if (!mFullscreen)
        return;
    emit minimizeRequested();
}

void FolderViewController::requestRestoreWindowed() {
    if (!mFullscreen)
        return;
    emit restoreWindowedRequested();
}

void FolderViewController::requestWindowDragMove(const QPointF &globalPos) {
    emit windowDragMoveRequested(globalPos);
}

void FolderViewController::requestWindowClose() {
    emit closeWindowRequested();
}

void FolderViewController::requestTransfer(const QList<QString> &paths,
                                           const QString &destination, Qt::DropAction action) {
    if (action == Qt::CopyAction)
        emit copyUrlsRequested(paths, destination);
    else if (action == Qt::MoveAction)
        emit moveUrlsRequested(paths, destination);
    else
        qWarning() << "FolderViewController ignores a drop with action" << action;
}
