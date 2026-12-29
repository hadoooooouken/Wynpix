#pragma once

#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QtTypes>

#include <optional>

#include "components/foldertabs/tabstate.h"
#include "settings_types.h"

// Snapshot of the current file and navigation state shown in the window
// title, info bar and overlays.
struct ShellFileInfo {
    int index = -1;
    int fileCount = 0;
    QString filePath;
    QString fileName;
    QSize imageSize;
    qint64 fileSize = 0;
    QString format;
    QString colorProfile;
    bool slideshow = false;
    bool shuffle = false;
    bool edited = false;
    int pageIndex = 0;
    int pageCount = 1;
};

// Ordered (label, value) pairs; the order is kept for display.
using MetadataEntries = QList<QPair<QString, QString>>;

// Availability and size of the top undoable soft-delete batch.
struct TrashUndoState {
    bool canUndo = false;
    int lastBatchSize = 0;
};

// Outbound UI port for application-shell state: the window title and info
// bars, metadata overlay, folder view header and the panels/overlays the
// core opens. Must only be called on the GUI thread.
class IShellPort {
public:
    virtual ~IShellPort() = default;

    virtual void setDirectoryPath(const QString &path) = 0;
    virtual void setFolderViewHasImages(bool hasImages) { Q_UNUSED(hasImages) }
    virtual void setCurrentInfo(const ShellFileInfo &info) = 0;
    virtual void setMetadata(const MetadataEntries &entries) = 0;
    virtual void setTrashUndoState(const TrashUndoState &state) = 0;
    virtual void notifySortingChanged(SortingMode mode) = 0;
    virtual void notifyFolderSortingChanged(SortingMode mode) = 0;
    // Re-reads the given directory in the folder tree.
    virtual void refreshFolderTree(const QString &directoryPath) = 0;
    // Synchronizes bookmarks and open tabs after a folder is renamed/removed.
    virtual void onDirectoryRenamed(const QString &oldPath, const QString &newPath) {
        Q_UNUSED(oldPath)
        Q_UNUSED(newPath)
    }
    virtual void onDirectoryRemoved(const QString &removedPath, const QString &fallbackParent) {
        Q_UNUSED(removedPath)
        Q_UNUSED(fallbackParent)
    }

    virtual void setSaveOverlayVisible(bool visible) = 0;
    [[nodiscard]] virtual bool isCropPanelActive() const = 0;
    virtual void toggleCropPanel() = 0;
    virtual void toggleFullscreenInfoBar() = 0;
    // Opens (or closes, when open) the rename prompt pre-filled with
    // currentName for targetPath. The chosen name arrives via
    // UiEvents::renameRequested(targetPath, newName).
    virtual void toggleRenamePrompt(const QString &currentName,
                                    const QString &targetPath = {}) = 0;

    // Folder tabs synchronization
    [[nodiscard]] virtual bool hasRestoredTabs() const = 0;
    virtual void loadInitialRestoredTab() = 0;
    virtual void activateOrOpenTabForPath(const QString &dirPath, bool loadDirectory) = 0;
    virtual void openFolderInNewTab(const QString &dirPath, bool appendToEnd = false,
                                    int insertIndex = -1) = 0;
    [[nodiscard]] virtual std::optional<TabState> activeTabState() const = 0;
    virtual void syncActiveTabNavigation(const QString &path, const QStringList &backStack,
                                         const QStringList &forwardStack) = 0;
    virtual void setActiveTabError(quint64 tabId, bool hasError, const QString &message) = 0;
    [[nodiscard]] virtual int folderViewFirstVisibleIndex() const = 0;
    [[nodiscard]] virtual qreal folderViewScrollOffset() const = 0;
    virtual void saveTabScrollAndSelection(quint64 tabId, const QString &anchorPath,
                                           qreal fallbackY,
                                           const QStringList &selectedPaths) = 0;
    virtual void applyTabViewState(const TabState &tab) = 0;
    virtual void restoreFolderViewScroll(int anchorIndex, qreal fallbackY) = 0;
    virtual void persistTabSession() = 0;

protected:
    IShellPort() = default;
    IShellPort(const IShellPort &) = default;
    IShellPort &operator=(const IShellPort &) = default;
};
