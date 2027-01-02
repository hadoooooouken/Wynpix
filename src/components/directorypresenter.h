#pragma once

#include <QObject>
#include <memory>
#include "gui/idirectoryview.h"
#include "components/foldercoverresolver.h"
#include "components/imagesizeprovider.h"
#include "components/thumbnailer/thumbnailer.h"
#include "directorymodel.h"
#include "directoryexpandworker.h"
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QSize>
#include <QThread>
#include <QtSvg/QSvgRenderer>

#include <set>
#include <utility>

class DirectoryPresenter : public QObject {
    Q_OBJECT
public:
    explicit DirectoryPresenter(QObject *parent = nullptr);
    ~DirectoryPresenter() override;

    void setView(std::shared_ptr<IDirectoryView>);
    void setModel(std::shared_ptr<DirectoryModel> newModel);
    void unsetModel();
    // Lets multiple DirectoryPresenter instances (e.g. the thumbnail panel
    // and the folder view, which always mirror the same DirectoryModel)
    // share one Thumbnailer. Sharing makes Thumbnailer's own request
    // deduplication (activeTasks/pendingReruns) effective
    // across both presenters instead of just within each one, so opening a
    // folder no longer decodes+resizes every image twice in parallel.
    // Must be called before the presenter starts requesting thumbnails
    // (i.e. right after construction) - swapping it later would silently
    // drop the connection for any thumbnail already in flight on the
    // previous instance.
    void setThumbnailer(std::shared_ptr<Thumbnailer> newThumbnailer);

    void selectAndFocus(int index);
    void selectAndFocus(QString path);
    void selectAndFocus(const QList<QString> &paths);
    void selectPathsWithoutFocus(const QList<QString> &paths);
    [[nodiscard]] QString pathAtViewIndex(int absoluteIndex) const;
    [[nodiscard]] int viewIndexForPath(const QString &path) const;
    void setFolderIconSortingMode(SortingMode mode);

    void onFileRemoved(QString filePath, int index);
    void onFilesRemoved(RemovedFilesBatch batch);
    void onFileRenamed(QString fromPath, int indexFrom, QString toPath, int indexTo);
    void onFileAdded(QString filePath);
    void onFileModified(QString filePath);

    void onDirRemoved(QString dirPath, int index);
    void onDirsRemoved(RemovedDirsBatch batch);
    void onDirRenamed(QString fromPath, int indexFrom, QString toPath, int indexTo);
    void onDirAdded(QString dirPath);
    void refreshFolderThumbnails(const QStringList &folderPaths);

    bool showDirs();
    void setShowDirs(bool mode);
    bool showVideos() const;
    void setShowVideos(bool mode);

    QList<QString> selectedPaths() const;
    QString firstSelectedDirectoryPath() const;

    // Asynchronous counterpart of the old (now removed) synchronous
    // expandedSelectedPaths(): expands the current selection into a bounded
    // list of matching files on the same background DirectoryExpandWorker
    // used by onItemActivated()/onOpenSelectedRequested() (see the
    // ExpandPurpose comment below), instead of walking the selected
    // directories synchronously on the UI thread. For
    // Core::showBatchConverter(), which needs the complete file list up
    // front rather than the activation-signal semantics the other two
    // call sites use. Emits expandedSelectedPathsReady() once a scan within
    // DirectoryExpandWorker::MAX_RESULT_COUNT completes; emits
    // selectionExpansionFailed() instead of returning a partial list if the
    // limit is exceeded.
    void requestExpandedSelectedPathsAsync();
    // Same background scan as requestExpandedSelectedPathsAsync(), but driven
    // by explicit filesystem paths (used for sidebar folders and bookmarks
    // that are not part of the active DirectoryModel).
    void requestExpandedPathsAsync(const QList<QString> &paths,
                                   const QString &defaultOutputDir = {});
    // Requests cancellation of any scan in progress and drops any queued
    // restart; safe to call unconditionally.
    void cancelExpandedPathsScan();


signals:
    void fileActivated(QString filePath);
    void filesActivated(QList<QString> filePaths, QString activePath);
    void dirActivated(QString dirPath);
    void draggedOut(QList<QString>);
    void droppedInto(QList<QString>, QString, Qt::DropAction);
    void backRequested();
    void forwardRequested();
    // Delivered from onExpandScanFinished() once a
    // requestExpandedSelectedPathsAsync() scan completes with a non-empty
    // result (see the BatchConvert case in ExpandPurpose below).
    void expandedSelectedPathsReady(QList<QString> filePaths, QString defaultOutputDir);
    // A user-facing failure for the current expansion. Partial paths are
    // discarded before this is emitted.
    void selectionExpansionFailed(QString errorMessage);

public slots:
    void reloadModel();

private slots:
    void onSettingsChanged();
    void generateThumbnails(QList<ThumbnailItemRequest>, bool, bool);
    void generateCachedThumbnails(QList<ThumbnailItemRequest> requests, bool crop);
    void cancelThumbnails(QList<ThumbnailItemRequest> requests);
    void onThumbnailReady(std::shared_ptr<Thumbnail> thumb, QString filePath);
    void onThumbnailFailed(QString filePath, QSize targetSize);
    void onThumbnailCacheMissed(QString filePath, QSize targetSize);
    void onFolderCoverResolved(FolderCoverResult result);
    void populateView();
    void onItemActivated(int absoluteIndex);
    void onOpenSelectedRequested();
    void onDraggedOut();
    void onDraggedOver(int index);
    // The view started or stopped laying images out by their proportions.
    void onImageSizesWantedChanged();
    void onImageSizesReady(QList<ImageSizeResult> results);
    void onImageSizesFinished(int total, int failed);

    void onDroppedInto(const QList<QUrl> &urls, QObject *source, int targetIndex, Qt::DropAction action);

    // Delivered from the background DirectoryExpandWorker thread (queued
    // connection) with the immutable generation captured for that launch.
    // See startExpandedPathsScan()/launchExpandScan() below.
    void onExpandBatchReady(quint64 generation, QList<QString> paths);
    void onExpandScanFinished(quint64 generation);
private:
    std::shared_ptr<IDirectoryView> view = nullptr;
    std::shared_ptr<DirectoryModel> model = nullptr;
    std::shared_ptr<Thumbnailer> thumbnailer;
    std::unique_ptr<FolderCoverResolver> folderCoverResolver;
    // Reads the sizes of the images for a view that wants them.
    std::unique_ptr<ImageSizeProvider> imageSizeProvider;
    bool mShowDirs;
    bool mShowVideos = true;

    [[nodiscard]] int visibleDirOffset() const;
    [[nodiscard]] int visibleFileCount() const;
    [[nodiscard]] int fileIndexForViewIndex(int viewIndex) const;
    [[nodiscard]] int viewIndexForFileIndex(int fileIndex) const;
    [[nodiscard]] QList<int> collectVideoIndices() const;

    struct PendingFolderThumbnail {
        QString folderPath;
        QString coverPath;
        // The target box the view asked for; it labels the published
        // thumbnail.
        QSize targetSize;
        // The target box passed to Thumbnailer for the embedded cover
        // (the folder window size inside targetSize).
        QSize coverTargetSize;
        quint64 generation = 0;
    };

    // Cached plain folder icon keyed by exact device-pixel targetSize and color.
    struct DefaultFolderIconKey {
        QSize targetSize;
        QRgb color = {};

        friend bool operator==(const DefaultFolderIconKey &left,
                               const DefaultFolderIconKey &right) = default;
    };

    struct PendingFolderResolveKey {
        QString folderKey;
        QSize targetSize;

        friend bool operator<(const PendingFolderResolveKey &left,
                              const PendingFolderResolveKey &right)
        {
            if (left.folderKey != right.folderKey)
                return left.folderKey < right.folderKey;
            if (left.targetSize.width() != right.targetSize.width())
                return left.targetSize.width() < right.targetSize.width();
            return left.targetSize.height() < right.targetSize.height();
        }
    };

    std::set<PendingFolderResolveKey> pendingFolderResolves;
    QHash<QString, QList<PendingFolderThumbnail>> dirThumbnailTasks;
    QSvgRenderer folderIconRenderer;
    QList<std::pair<DefaultFolderIconKey, QImage>> defaultFolderIconCache;
    quint64 folderThumbnailGeneration = {};
    SortingMode lastFolderIconSort;
    QColor lastFolderIconColor;
    // The target box of the last thumbnail request of the view. Only the
    // view knows the device pixel ratio and the cell layout, so the folder
    // thumbnails that must be made again without a new request (a changed
    // cover sorting or theme) use it.
    QSize lastThumbnailTargetSize;

    // Starts reading the sizes of all the images of the model when the view
    // wants them, and drops what was read for the previous directory.
    void refreshImageSizes();
    // Reads the size of one image that appeared in the directory.
    void requestImageSize(const QString &filePath);
    [[nodiscard]] QList<QSize> collectKnownSizes() const;

    QImage defaultFolderImage(QSize targetSize);
    std::shared_ptr<Thumbnail>
    defaultFolderThumbnail(QSize targetSize, const QString &dirName);
    std::shared_ptr<Thumbnail> composeFolderThumbnail(
        QSize targetSize, const QString &dirName, const QImage &innerImage,
        QSize coverSourceSize);
    static QString thumbnailPathKey(const QString &path);
    int directoryIndexForPath(const QString &path) const;
    void invalidateFolderThumbnailRequests();
    [[nodiscard]] Thumbnailer::ConsumerId fileConsumerId() const;
    [[nodiscard]] Thumbnailer::ConsumerId folderCoverConsumerId() const;
    void cancelAllThumbnailRequests();
    void requestFileThumbnail(int fileIndex, QSize targetSize, bool crop, bool force,
                              bool cacheOnly = false);
    void cancelFileThumbnail(int fileIndex, QSize targetSize);
    void cancelFolderThumbnail(const QString &folderPath, QSize targetSize);

    // ---- asynchronous, cancellable selection expansion ----
    // Backs onItemActivated()/onOpenSelectedRequested()/
    // requestExpandedSelectedPathsAsync() with a background
    // DirectoryExpandWorker (see directoryexpandworker.h) instead of a
    // synchronous QDirIterator scan on the UI thread, so activating a
    // multi-selection (or opening the batch converter) on a large
    // directory tree no longer freezes the UI thread.

    // Distinguishes which call site requested the scan, so
    // onExpandScanFinished() knows how to turn the resulting file list
    // back into the same signal that call site used to emit inline.
    enum class ExpandPurpose {
        ItemActivation, // from onItemActivated(): may fall back to a single fileActivated/dirActivated
        OpenSelected,   // from onOpenSelectedRequested(): emits filesActivated(), nothing, or a failure
        BatchConvert    // from requestExpandedSelectedPathsAsync(): emits ready, nothing, or a failure
    };

    struct PendingExpandContext {
        ExpandPurpose purpose = ExpandPurpose::OpenSelected;
        int fallbackAbsoluteIndex = -1;
        QString fallbackActivePath;
        // When true, launchExpandScan() classifies explicitPaths directly on
        // the filesystem instead of reading the active grid selection.
        bool useExplicitPaths = false;
        QList<QString> explicitPaths;
        // Only populated (in launchExpandScan() or caller) when purpose == BatchConvert.
        QString batchConvertDefaultOutputDir;
        // Assigned once when the request is made. Every queued worker callback
        // carries this value so it cannot be mistaken for a later request.
        quint64 generation = {};
        // Non-empty only when the worker rejected the scan. A failed scan
        // never exposes its partial aggregate to activation or batch conversion.
        QString failureMessage;
    };

    struct ExpandFailure {
        quint64 generation = {};
        QString errorMessage;
    };

    // Starts a scan, or - if one is already running - cancels it and
    // queues this request to start once the previous one has actually
    // stopped (see onExpandScanFinished()).
    void startExpandedPathsScan(ExpandPurpose purpose, int fallbackAbsoluteIndex,
                                 const QString &fallbackActivePath);
    void startExpandContext(PendingExpandContext ctx);
    void launchExpandScan(const PendingExpandContext &ctx);
    QString expandResultLimitErrorMessage(int resultLimit) const;
    void onExpandScanFailed(ExpandFailure failure);

    QPointer<QThread> expandThread;
    QPointer<DirectoryExpandWorker> expandWorker;
    QList<QString> expandAccumulatedPaths;
    PendingExpandContext expandContext;
    bool expandRestartPending = false;
    PendingExpandContext expandNextContext;

    // Incremented for every request and hard cancellation. The current value
    // identifies the only request allowed to append batches or consume a
    // completion, so callbacks queued before model replacement are harmless.
    quint64 expandEpoch = {};
};
