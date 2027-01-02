#include "directorypresenter.h"
#include "components/thumbnailer/thumbnailgeometry.h"
#include "utils/formatregistry.h"
#include "utils/imagelib.h"
#include <QDir>
#include <QPainter>
#include <QPainterPath>
#include <QFileInfo>
#include <QDebug>
#include "settings.h"

#include <algorithm>
#include <utility>

namespace {

const QString kFolderIconResource =
    QStringLiteral(":/res/icons/common/other/folder32-scalable.svg");
constexpr qreal kDefaultDevicePixelRatio = 1.0;
constexpr qreal kMinFolderThumbnailCornerRadius = 4.0;
constexpr qreal kMaxFolderCoverCornerRadius = 12.0;
constexpr qreal kFolderCoverCornerRadiusScale = 0.025;
constexpr qsizetype kDefaultFolderIconCacheCapacity = 16;

ThumbnailSource thumbnailSourceFromEntry(const FSEntry &entry)
{
  ThumbnailSource source{entry.path, std::nullopt};
  if (!entry.path.isEmpty()) {
    source.stamp = ThumbnailSourceStamp::fromMetadata(
        entry.path, entry.size, entry.modifyTime);
  }
  return source;
}

} // namespace

DirectoryPresenter::DirectoryPresenter(QObject *parent)
    : QObject(parent),
      folderCoverResolver(std::make_unique<FolderCoverResolver>()),
      mShowDirs(false),
      folderIconRenderer(kFolderIconResource),
      lastFolderIconSort(settings->folderIconSortingMode()),
      lastFolderIconColor(settings->colorScheme().thumbnail_folder_icons) {
  if (!folderIconRenderer.isValid()) {
    qWarning() << "[DirectoryPresenter] Could not load the default folder icon"
               << kFolderIconResource;
  }

  qRegisterMetaType<ThumbnailItemRequest>();
  qRegisterMetaType<QList<ThumbnailItemRequest>>();

  // Own instance by default so DirectoryPresenter keeps working
  // standalone; Core replaces it with a shared one via setThumbnailer()
  // so the thumbnail panel and folder view dedupe requests against each
  // other instead of each decoding the same image independently.
  thumbnailer = std::make_shared<Thumbnailer>();
  connect(thumbnailer.get(), &Thumbnailer::thumbnailReady, this,
          &DirectoryPresenter::onThumbnailReady);
  connect(thumbnailer.get(), &Thumbnailer::thumbnailFailed, this,
          &DirectoryPresenter::onThumbnailFailed);
  connect(thumbnailer.get(), &Thumbnailer::thumbnailCacheMissed, this,
          &DirectoryPresenter::onThumbnailCacheMissed);
  connect(folderCoverResolver.get(), &FolderCoverResolver::resultReady, this,
          &DirectoryPresenter::onFolderCoverResolved, Qt::QueuedConnection);
  connect(settings, &Settings::settingsChanged, this,
          &DirectoryPresenter::onSettingsChanged);
  imageSizeProvider = std::make_unique<ImageSizeProvider>();
  connect(imageSizeProvider.get(), &ImageSizeProvider::sizesReady, this,
          &DirectoryPresenter::onImageSizesReady);
  connect(imageSizeProvider.get(), &ImageSizeProvider::finished, this,
          &DirectoryPresenter::onImageSizesFinished);
}

DirectoryPresenter::~DirectoryPresenter() {
  cancelExpandedPathsScan();
  cancelAllThumbnailRequests();
}

void DirectoryPresenter::setThumbnailer(std::shared_ptr<Thumbnailer> newThumbnailer) {
  if (!newThumbnailer || newThumbnailer == thumbnailer)
    return;
  invalidateFolderThumbnailRequests();
  cancelAllThumbnailRequests();
  disconnect(thumbnailer.get(), &Thumbnailer::thumbnailReady, this,
             &DirectoryPresenter::onThumbnailReady);
  disconnect(thumbnailer.get(), &Thumbnailer::thumbnailFailed, this,
             &DirectoryPresenter::onThumbnailFailed);
  disconnect(thumbnailer.get(), &Thumbnailer::thumbnailCacheMissed, this,
             &DirectoryPresenter::onThumbnailCacheMissed);
  thumbnailer = newThumbnailer;
  connect(thumbnailer.get(), &Thumbnailer::thumbnailReady, this,
          &DirectoryPresenter::onThumbnailReady);
  connect(thumbnailer.get(), &Thumbnailer::thumbnailFailed, this,
          &DirectoryPresenter::onThumbnailFailed);
  connect(thumbnailer.get(), &Thumbnailer::thumbnailCacheMissed, this,
          &DirectoryPresenter::onThumbnailCacheMissed);
}

void DirectoryPresenter::unsetModel() {
  cancelExpandedPathsScan();
  invalidateFolderThumbnailRequests();
  cancelAllThumbnailRequests();
  disconnect(model.get(), &DirectoryModel::fileRemoved, this,
             &DirectoryPresenter::onFileRemoved);
  disconnect(model.get(), &DirectoryModel::filesRemoved, this,
             &DirectoryPresenter::onFilesRemoved);
  disconnect(model.get(), &DirectoryModel::fileAdded, this,
             &DirectoryPresenter::onFileAdded);
  disconnect(model.get(), &DirectoryModel::fileRenamed, this,
             &DirectoryPresenter::onFileRenamed);
  disconnect(model.get(), &DirectoryModel::fileModified, this,
             &DirectoryPresenter::onFileModified);
  disconnect(model.get(), &DirectoryModel::dirRemoved, this,
             &DirectoryPresenter::onDirRemoved);
  disconnect(model.get(), &DirectoryModel::dirsRemoved, this,
             &DirectoryPresenter::onDirsRemoved);
  disconnect(model.get(), &DirectoryModel::dirAdded, this,
             &DirectoryPresenter::onDirAdded);
  disconnect(model.get(), &DirectoryModel::dirRenamed, this,
             &DirectoryPresenter::onDirRenamed);
  model = nullptr;
  // also empty view?
}

void DirectoryPresenter::setView(std::shared_ptr<IDirectoryView> _view) {
  if (view)
    return;
  view = _view;
  if (model) {
    const int dirCount = visibleDirOffset();
    const int totalCount = dirCount + visibleFileCount();
    view->populate(totalCount, dirCount, collectKnownSizes());
    view->setDirCount(dirCount);
    view->setVideoItems(collectVideoIndices());
  }
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(itemActivated(int)), this,
          SLOT(onItemActivated(int)));
  // A string-based connection fails silently when the signatures differ, and
  // then no thumbnail is ever requested: report it.
  const QMetaObject::Connection requestsConnection =
      connect(dynamic_cast<QObject *>(view.get()),
              SIGNAL(thumbnailsRequested(QList<ThumbnailItemRequest>, bool, bool)), this,
              SLOT(generateThumbnails(QList<ThumbnailItemRequest>, bool, bool)));
  if (!requestsConnection)
    qWarning() << "[DirectoryPresenter] The view's thumbnailsRequested signal"
                  " is not connected to generateThumbnails; no thumbnails will"
                  " be generated";
  connect(dynamic_cast<QObject *>(view.get()),
          SIGNAL(cachedThumbnailsRequested(QList<ThumbnailItemRequest>, bool)), this,
          SLOT(generateCachedThumbnails(QList<ThumbnailItemRequest>, bool)));
  connect(dynamic_cast<QObject *>(view.get()),
          SIGNAL(thumbnailsCancelled(QList<ThumbnailItemRequest>)), this,
          SLOT(cancelThumbnails(QList<ThumbnailItemRequest>)));
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(draggedOut()), this,
          SLOT(onDraggedOut()));
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(draggedOver(int)), this,
          SLOT(onDraggedOver(int)));
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(openSelectedRequested()), this,
          SLOT(onOpenSelectedRequested()));
  connect(dynamic_cast<QObject *>(view.get()),
          SIGNAL(droppedInto(QList<QUrl>, QObject *, int, Qt::DropAction)), this,
          SLOT(onDroppedInto(QList<QUrl>, QObject *, int, Qt::DropAction)));
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(backRequested()), this,
          SIGNAL(backRequested()));
  connect(dynamic_cast<QObject *>(view.get()), SIGNAL(forwardRequested()), this,
          SIGNAL(forwardRequested()));
  const QMetaObject::Connection imageSizesConnection =
      connect(dynamic_cast<QObject *>(view.get()), SIGNAL(imageSizesWantedChanged()), this,
              SLOT(onImageSizesWantedChanged()));
  if (!imageSizesConnection)
    qWarning() << "[DirectoryPresenter] The view's imageSizesWantedChanged signal"
                  " is not connected to onImageSizesWantedChanged; the sizes of"
                  " the images will not be read";
  refreshImageSizes();
}

void DirectoryPresenter::setModel(std::shared_ptr<DirectoryModel> newModel) {
  if (model)
    unsetModel();
  if (!newModel)
    return;
  model = newModel;
  populateView();

  // filesystem changes
  connect(model.get(), &DirectoryModel::fileRemoved, this,
          &DirectoryPresenter::onFileRemoved);
  connect(model.get(), &DirectoryModel::filesRemoved, this,
          &DirectoryPresenter::onFilesRemoved);
  connect(model.get(), &DirectoryModel::fileAdded, this,
          &DirectoryPresenter::onFileAdded);
  connect(model.get(), &DirectoryModel::fileRenamed, this,
          &DirectoryPresenter::onFileRenamed);
  connect(model.get(), &DirectoryModel::fileModified, this,
          &DirectoryPresenter::onFileModified);
  connect(model.get(), &DirectoryModel::dirRemoved, this,
          &DirectoryPresenter::onDirRemoved);
  connect(model.get(), &DirectoryModel::dirsRemoved, this,
          &DirectoryPresenter::onDirsRemoved);
  connect(model.get(), &DirectoryModel::dirAdded, this,
          &DirectoryPresenter::onDirAdded);
  connect(model.get(), &DirectoryModel::dirRenamed, this,
          &DirectoryPresenter::onDirRenamed);
}

void DirectoryPresenter::reloadModel() { populateView(); }

void DirectoryPresenter::populateView() {
  if (!model || !view)
    return;
  invalidateFolderThumbnailRequests();
  cancelAllThumbnailRequests();
  // The directory we're entering may have accumulated changes while it
  // wasn't being watched (e.g. a file added externally). Any cover cached
  // for this path from a previous time it was shown as a tile can no
  // longer be trusted, so drop it - the next time this path is resolved
  // as a tile it will get a fresh scan instead of a stale cache hit.
  folderCoverResolver->invalidate(model->directoryPath());
  // Thumbnailer is shared with the other presenter. Clearing its pool here
  // would cancel that view's queued requests.
  const int dirCount = visibleDirOffset();
  const int totalCount = dirCount + visibleFileCount();
  view->populate(totalCount, dirCount, collectKnownSizes());
  view->setDirCount(dirCount);
  view->setVideoItems(collectVideoIndices());
  refreshImageSizes();
  selectAndFocus(0);
}

QList<QSize> DirectoryPresenter::collectKnownSizes() const {
  if (!model || !view || !view->imageSizesWanted())
    return {};
  const int dirCount = visibleDirOffset();
  const int fileCount = visibleFileCount();
  const int totalCount = dirCount + fileCount;
  QList<QSize> knownSizes;
  knownSizes.reserve(totalCount);
  for (int i = 0; i < dirCount; ++i)
    knownSizes.append(QSize());
  for (int i = 0; i < fileCount; ++i) {
    const int fileIndex = mShowVideos ? i : model->fileIndexForImageIndex(i);
    if (fileIndex < 0) {
      knownSizes.append(QSize());
      continue;
    }
    // Reuse sizes already learned from thumbnails (including video frame sizes
    // inserted by onThumbnailReady()) so revisiting a folder avoids a masonry
    // placeholder-to-actual relayout; header reads still skip videos elsewhere.
    knownSizes.append(imageSizeProvider->cachedSize(model->filePathAt(fileIndex)));
  }
  return knownSizes;
}

void DirectoryPresenter::refreshImageSizes() {
  imageSizeProvider->reset();
  if (!model || !view || !view->imageSizesWanted())
    return;
  const int fileCount = visibleFileCount();
  QStringList uncachedPaths;
  uncachedPaths.reserve(fileCount);
  for (int index = 0; index < fileCount; ++index) {
    const int fileIndex = mShowVideos ? index : model->fileIndexForImageIndex(index);
    if (fileIndex < 0 || model->isVideoAt(fileIndex))
      continue;
    const QString path = model->filePathAt(fileIndex);
    if (!imageSizeProvider->cachedSize(path).isValid())
      uncachedPaths.append(path);
  }
  if (!uncachedPaths.isEmpty())
    imageSizeProvider->request(uncachedPaths);
}

void DirectoryPresenter::requestImageSize(const QString &filePath) {
  if (view && view->imageSizesWanted() && (!model || !model->isVideoFile(filePath)))
    imageSizeProvider->request({filePath});
}

void DirectoryPresenter::onImageSizesWantedChanged() {
  refreshImageSizes();
}

void DirectoryPresenter::onImageSizesReady(QList<ImageSizeResult> results) {
  if (!view || !model)
    return;
  QList<QPair<int, QSize>> sizes;
  sizes.reserve(results.size());
  for (const ImageSizeResult &result : std::as_const(results)) {
    if (!result.size.isValid() || result.size.isEmpty())
      continue;
    const int viewIndex = viewIndexForFileIndex(model->indexOfFile(result.path));
    if (viewIndex < 0)
      continue;
    sizes.append({viewIndex, result.size});
  }
  if (!sizes.isEmpty())
    view->setImageSizes(sizes);
}

void DirectoryPresenter::onImageSizesFinished(int total, int failed) {
  // The images without a size take the proportions of their thumbnail.
  if (failed > 0)
    qInfo() << "[DirectoryPresenter] The size of" << failed << "of" << total
            << "images could not be read from the file header";
}

//------------------------------------------------------------------------------

void DirectoryPresenter::onFileRemoved(QString filePath, int index) {
  imageSizeProvider->invalidate(filePath);
  if (!view || !model)
    return;
  if (!mShowVideos) {
    if (FormatRegistry::isVideoFile(filePath))
      return;
    const int viewIndex = visibleDirOffset() + model->imageCountBefore(index);
    view->removeItem(viewIndex);
    return;
  }
  view->removeItem(visibleDirOffset() + index);
}

void DirectoryPresenter::onFilesRemoved(RemovedFilesBatch batch) {
  for (const QString &path : std::as_const(batch.paths))
    imageSizeProvider->invalidate(path);
  if (!view || !model)
    return;
  const int dirOffset = visibleDirOffset();
  const QList<int> &sourceIndices =
      mShowVideos ? batch.fileIndices : batch.imageIndices;
  if (sourceIndices.isEmpty())
    return;
  QList<int> viewIndices;
  viewIndices.reserve(sourceIndices.size());
  for (const int idx : sourceIndices)
    viewIndices.append(dirOffset + idx);
  view->removeItems(viewIndices);
}

void DirectoryPresenter::onFileRenamed(QString fromPath, int indexFrom,
                                       QString toPath, int indexTo) {
  const QSize size = imageSizeProvider->cachedSize(fromPath);
  imageSizeProvider->invalidate(fromPath);
  imageSizeProvider->invalidate(toPath);
  if (size.isValid())
    imageSizeProvider->insert(toPath, size);
  folderCoverResolver->invalidate(model->directoryPath());
  if (!view || !model)
    return;
  const bool fromIsVideo = FormatRegistry::isVideoFile(fromPath);
  const bool toIsVideo = model->isVideoAt(indexTo);
  if (!mShowVideos) {
    if (fromIsVideo && toIsVideo)
      return;
    if (fromIsVideo != toIsVideo || model->hasVideos()) {
      reloadModel();
      return;
    }
  }
  const int dirOffset = visibleDirOffset();
  indexFrom += dirOffset;
  indexTo += dirOffset;
  auto oldSelection = view->selection();
  view->removeItem(indexFrom);
  view->insertItem(indexTo);
  if (mShowVideos)
    view->setItemVideo(indexTo, toIsVideo);
  if (!toIsVideo)
    requestImageSize(toPath);
  // re-select if needed
  if (oldSelection.contains(indexFrom)) {
    if (oldSelection.count() == 1) {
      view->select(indexTo);
      view->focusOn(indexTo);
    } else if (oldSelection.count() > 1) {
      view->select(view->selection() << indexTo);
    }
  }
}

void DirectoryPresenter::onFileAdded(QString filePath) {
  imageSizeProvider->invalidate(filePath);
  folderCoverResolver->invalidate(model->directoryPath());
  if (!view || !model)
    return;
  const int fileIndex = model->indexOfFile(filePath);
  const int viewIndex = viewIndexForFileIndex(fileIndex);
  if (viewIndex < 0)
    return;
  view->insertItem(viewIndex);
  const bool isVideo = model->isVideoAt(fileIndex);
  if (mShowVideos)
    view->setItemVideo(viewIndex, isVideo);
  if (!isVideo)
    requestImageSize(filePath);
}

void DirectoryPresenter::onFileModified(QString filePath) {
  imageSizeProvider->invalidate(filePath);
  folderCoverResolver->invalidate(model->directoryPath());
  if (!view || !model)
    return;
  const int viewIndex = viewIndexForFileIndex(model->indexOfFile(filePath));
  if (viewIndex < 0)
    return;
  view->reloadItem(viewIndex);
}

void DirectoryPresenter::onDirRemoved(QString dirPath, int index) {
  Q_UNUSED(dirPath)
  if (!view || !mShowDirs)
    return;
  view->removeItem(index);
  view->setDirCount(model->dirCount());
}

void DirectoryPresenter::onDirsRemoved(RemovedDirsBatch batch) {
  if (!view || !mShowDirs || batch.dirIndices.isEmpty())
    return;
  view->removeItems(batch.dirIndices);
  view->setDirCount(model->dirCount());
}

void DirectoryPresenter::onDirRenamed(QString fromPath, int indexFrom,
                                      QString toPath, int indexTo) {
  Q_UNUSED(fromPath)
  Q_UNUSED(toPath)
  if (!view || !mShowDirs)
    return;
  auto oldSelection = view->selection();
  view->removeItem(indexFrom);
  view->insertItem(indexTo);
  // re-select if needed
  if (oldSelection.contains(indexFrom)) {
    if (oldSelection.count() == 1) {
      view->select(indexTo);
      view->focusOn(indexTo);
    } else if (oldSelection.count() > 1) {
      view->select(view->selection() << indexTo);
    }
  }
}

void DirectoryPresenter::onDirAdded(QString dirPath) {
  if (!view || !mShowDirs)
    return;
  int index = model->indexOfDir(dirPath);
  view->insertItem(index);
  view->setDirCount(model->dirCount());
}

void DirectoryPresenter::refreshFolderThumbnails(
    const QStringList &folderPaths) {
  QHash<QString, QString> affectedPaths;
  for (const QString &folderPath : folderPaths) {
    const QString folderKey = thumbnailPathKey(folderPath);
    if (folderKey.isEmpty() || affectedPaths.contains(folderKey))
      continue;

    affectedPaths.insert(folderKey, folderPath);
    folderCoverResolver->invalidate(folderPath);
  }
  if (affectedPaths.isEmpty())
    return;

  QList<QPair<QString, QSize>> pendingFolderRequests;
  QHash<QString, bool> foldersWithRequests;
  for (const PendingFolderResolveKey &pending :
       std::as_const(pendingFolderResolves)) {
    const auto path = affectedPaths.constFind(pending.folderKey);
    if (path != affectedPaths.cend()) {
      foldersWithRequests.insert(pending.folderKey, true);
      const QPair<QString, QSize> request{path.value(), pending.targetSize};
      if (!pendingFolderRequests.contains(request))
        pendingFolderRequests.append(request);
    }
  }
  for (const QList<PendingFolderThumbnail> &tasks :
       std::as_const(dirThumbnailTasks)) {
    for (const PendingFolderThumbnail &task : tasks) {
      const auto path =
          affectedPaths.constFind(thumbnailPathKey(task.folderPath));
      if (path != affectedPaths.cend()) {
        foldersWithRequests.insert(path.key(), true);
        const QPair<QString, QSize> request{path.value(), task.targetSize};
        if (!pendingFolderRequests.contains(request))
          pendingFolderRequests.append(request);
      }
    }
  }
  for (const QPair<QString, QSize> &request :
       std::as_const(pendingFolderRequests)) {
    cancelFolderThumbnail(request.first, request.second);
  }

  if (!view || !model || !mShowDirs)
    return;
  for (const QString &folderPath : std::as_const(affectedPaths)) {
    const QString folderKey = thumbnailPathKey(folderPath);
    const int directoryIndex = directoryIndexForPath(folderPath);
    if (directoryIndex >= 0 &&
        (view->hasThumbnail(directoryIndex) ||
         foldersWithRequests.contains(folderKey))) {
      view->reloadItem(directoryIndex);
    }
  }
}

bool DirectoryPresenter::showDirs() { return mShowDirs; }

void DirectoryPresenter::setShowDirs(bool mode) {
  if (mode == mShowDirs)
    return;
  mShowDirs = mode;
  populateView();
}

bool DirectoryPresenter::showVideos() const { return mShowVideos; }

void DirectoryPresenter::setShowVideos(bool mode) {
  if (mode == mShowVideos)
    return;
  mShowVideos = mode;
  populateView();
}

int DirectoryPresenter::visibleDirOffset() const {
  return (mShowDirs && model) ? model->dirCount() : 0;
}

int DirectoryPresenter::visibleFileCount() const {
  if (!model)
    return 0;
  return mShowVideos ? model->fileCount() : model->imageCount();
}

int DirectoryPresenter::fileIndexForViewIndex(int viewIndex) const {
  if (!model)
    return -1;
  const int filePos = viewIndex - visibleDirOffset();
  if (filePos < 0)
    return -1;
  if (mShowVideos)
    return filePos < model->fileCount() ? filePos : -1;
  return model->fileIndexForImageIndex(filePos);
}

int DirectoryPresenter::viewIndexForFileIndex(int fileIndex) const {
  if (!model || fileIndex < 0 || fileIndex >= model->fileCount())
    return -1;
  if (mShowVideos)
    return visibleDirOffset() + fileIndex;
  const int imageIndex = model->imageIndexForFileIndex(fileIndex);
  return imageIndex >= 0 ? (visibleDirOffset() + imageIndex) : -1;
}

QList<int> DirectoryPresenter::collectVideoIndices() const {
  QList<int> videos;
  if (!model || !mShowVideos || !model->hasVideos())
    return videos;
  const int dirOffset = visibleDirOffset();
  const int fileCount = model->fileCount();
  for (int i = 0; i < fileCount; ++i) {
    if (model->isVideoAt(i))
      videos.append(dirOffset + i);
  }
  return videos;
}

QList<QString> DirectoryPresenter::selectedPaths() const {
  QList<QString> paths;
  if (!view || !model)
    return paths;
  const int dirOffset = visibleDirOffset();
  for (auto i : view->selection()) {
    if (mShowDirs && i < dirOffset) {
      paths << model->dirPathAt(i);
    } else {
      const int fileIndex = fileIndexForViewIndex(i);
      if (fileIndex >= 0)
        paths << model->filePathAt(fileIndex);
    }
  }
  return paths;
}

void DirectoryPresenter::generateThumbnails(QList<ThumbnailItemRequest> requests,
                                            bool crop, bool force) {
  if (!view || !model) {
    qWarning() << "[DirectoryPresenter] Cannot generate thumbnails without view and model";
    return;
  }
  bool warnedOutOfRange = false;
  if (!mShowDirs) {
    for (const ThumbnailItemRequest &req : requests) {
      const int fileIndex = fileIndexForViewIndex(req.index);
      if (fileIndex < 0) {
        if (!warnedOutOfRange) {
          qWarning() << "[DirectoryPresenter] Ignoring out-of-range file thumbnail request:"
                     << req.index;
          warnedOutOfRange = true;
        }
        continue;
      }
      requestFileThumbnail(fileIndex, req.targetSize, crop, force);
    }
    return;
  }

  const SortingMode folderIconSort = lastFolderIconSort;
  const int visibleTotal = visibleDirOffset() + visibleFileCount();
  for (const ThumbnailItemRequest &req : requests) {
    const int i = req.index;
    const QSize targetSize = req.targetSize;
    if (i < 0 || i >= visibleTotal) {
      if (!warnedOutOfRange) {
        qWarning() << "[DirectoryPresenter] Ignoring out-of-range thumbnail request:" << i;
        warnedOutOfRange = true;
      }
      continue;
    }

    if (i < model->dirCount()) {
      lastThumbnailTargetSize = targetSize;
      const QString dirPath = model->dirPathAt(i);

      // The prepared default is published before cover discovery is queued,
      // so directory enumeration can never delay the first visible icon.
      // Existing thumbnails are kept so resizing doesn't flash the plain folder icon.
      view->setThumbnailPending(i, true);
      if (!view->hasThumbnail(i)) {
        view->setThumbnail(
            i, defaultFolderThumbnail(targetSize, model->dirNameAt(i)));
      }

      if (pendingFolderResolves
              .insert(PendingFolderResolveKey{thumbnailPathKey(dirPath), targetSize})
              .second) {
        folderCoverResolver->resolve(
            FolderCoverRequest{
                dirPath,
                folderIconSort,
                targetSize,
                folderThumbnailGeneration
            });
      }
    } else {
      const int fileIndex = fileIndexForViewIndex(i);
      if (fileIndex < 0) {
        if (!warnedOutOfRange) {
          qWarning() << "[DirectoryPresenter] Ignoring out-of-range file thumbnail index:"
                     << i;
          warnedOutOfRange = true;
        }
        continue;
      }
      requestFileThumbnail(fileIndex, targetSize, crop, force);
    }
  }
}

void DirectoryPresenter::generateCachedThumbnails(
    QList<ThumbnailItemRequest> requests, bool crop) {
  if (!view || !model || !thumbnailer)
    return;

  for (const ThumbnailItemRequest &req : std::as_const(requests)) {
    const int fileIndex = fileIndexForViewIndex(req.index);
    if (fileIndex < 0) {
      view->clearThumbnailRequest(req.index, req.targetSize);
      continue;
    }
    requestFileThumbnail(fileIndex, req.targetSize, crop, false, true);
  }
}

void DirectoryPresenter::cancelThumbnails(QList<ThumbnailItemRequest> requests) {
  if (!view || !model || !thumbnailer)
    return;

  for (const ThumbnailItemRequest &req : std::as_const(requests)) {
    if (mShowDirs && req.index >= 0 && req.index < model->dirCount()) {
      cancelFolderThumbnail(model->dirPathAt(req.index), req.targetSize);
      view->setThumbnailPending(req.index, false);
    } else {
      const int fileIndex = fileIndexForViewIndex(req.index);
      if (fileIndex >= 0)
        cancelFileThumbnail(fileIndex, req.targetSize);
    }
  }
}

void DirectoryPresenter::onFolderCoverResolved(FolderCoverResult result)
{
  if (result.request.generation != folderThumbnailGeneration ||
      !view || !model || !mShowDirs)
    return;

  if (!pendingFolderResolves.erase(PendingFolderResolveKey{
          thumbnailPathKey(result.request.folderPath),
          result.request.targetSize})) {
    return;
  }

  if (result.status == FolderCoverStatus::ReadError) {
    qWarning() << "[FolderCoverResolver]" << result.diagnostic;
  }
  if (result.status != FolderCoverStatus::CoverFound ||
      result.coverPath.isEmpty()) {
    const int directoryIndex =
        directoryIndexForPath(result.request.folderPath);
    if (directoryIndex >= 0) {
      view->setThumbnailPending(directoryIndex, false);
      view->setThumbnail(
          directoryIndex,
          defaultFolderThumbnail(result.request.targetSize,
                                 model->dirNameAt(directoryIndex)));
    }
    return;
  }

  const int directoryIndex =
      directoryIndexForPath(result.request.folderPath);
  if (directoryIndex < 0)
    return;

  const QSize computedCoverTarget =
      ThumbnailGeometry::folderWindowSize(result.request.targetSize);
  const QSize coverTargetSize = computedCoverTarget.isEmpty()
                                    ? result.request.targetSize
                                    : computedCoverTarget;

  const QString coverKey = thumbnailPathKey(result.coverPath);
  QList<PendingFolderThumbnail> &pending = dirThumbnailTasks[coverKey];
  const PendingFolderThumbnail newRequest{
      result.request.folderPath,
      result.coverPath,
      result.request.targetSize,
      coverTargetSize,
      result.request.generation
  };
  bool alreadyPending = false;
  for (const PendingFolderThumbnail &existing : std::as_const(pending)) {
    if (thumbnailPathKey(existing.folderPath) ==
            thumbnailPathKey(newRequest.folderPath) &&
        existing.targetSize == newRequest.targetSize &&
        existing.generation == newRequest.generation) {
      alreadyPending = true;
      break;
    }
  }
  if (alreadyPending)
    return;

  pending.append(newRequest);
  thumbnailer->getThumbnailAsync(Thumbnailer::ThumbnailAsyncRequest{
      .source = ThumbnailSource{result.coverPath, std::nullopt},
      .targetSize = coverTargetSize,
      .crop = false,
      .force = false,
      .priority = kFolderCoverThumbnailPriority,
      .consumerId = folderCoverConsumerId(),
  });
}

void DirectoryPresenter::onThumbnailReady(std::shared_ptr<Thumbnail> thumb,
                                          QString filePath) {
  if (!view || !model)
    return;

  if (!thumb) {
    qWarning() << "[DirectoryPresenter] Thumbnailer returned an empty result for"
               << filePath;
    return;
  }

  if (thumb->sourceSize().isValid())
    imageSizeProvider->insert(filePath, thumb->sourceSize());

  const QString coverKey = thumbnailPathKey(filePath);
  auto folderTasks = dirThumbnailTasks.find(coverKey);
  if (folderTasks != dirThumbnailTasks.end()) {
    QList<PendingFolderThumbnail> remaining;
    const QImage innerImage = thumb->image();
    for (const PendingFolderThumbnail &task :
         std::as_const(folderTasks.value())) {
      if (task.coverTargetSize != thumb->targetSize()) {
        remaining.append(task);
        continue;
      }
      if (task.generation != folderThumbnailGeneration || !mShowDirs)
        continue;

      const int directoryIndex = directoryIndexForPath(task.folderPath);
      if (directoryIndex < 0)
        continue;

      if (!innerImage.isNull()) {
        view->setThumbnail(
            directoryIndex,
            composeFolderThumbnail(
                task.targetSize, model->dirNameAt(directoryIndex),
                innerImage, thumb->sourceSize()));
      }
      view->setThumbnailPending(directoryIndex, false);
    }

    if (remaining.isEmpty())
      dirThumbnailTasks.erase(folderTasks);
    else
      folderTasks.value() = std::move(remaining);
  }

  const int viewIndex = viewIndexForFileIndex(model->indexOfFile(filePath));
  if (viewIndex < 0)
    return;
  view->setThumbnail(viewIndex, thumb);
}

void DirectoryPresenter::onThumbnailFailed(QString filePath, QSize targetSize) {
  if (!view || !model) {
    qWarning() << "Cannot publish thumbnail failure without a directory view"
                  " and model for"
               << filePath;
    return;
  }

  const QString coverKey = thumbnailPathKey(filePath);
  auto folderTasks = dirThumbnailTasks.find(coverKey);
  if (folderTasks != dirThumbnailTasks.end()) {
    QList<PendingFolderThumbnail> remaining;
    for (const PendingFolderThumbnail &task :
         std::as_const(folderTasks.value())) {
      if (task.coverTargetSize != targetSize) {
        remaining.append(task);
      } else if (task.generation == folderThumbnailGeneration && mShowDirs) {
        const int directoryIndex = directoryIndexForPath(task.folderPath);
        if (directoryIndex >= 0)
          view->setThumbnailPending(directoryIndex, false);
      }
    }
    if (remaining.isEmpty())
      dirThumbnailTasks.erase(folderTasks);
    else
      folderTasks.value() = std::move(remaining);
  }

  const int viewIndex = viewIndexForFileIndex(model->indexOfFile(filePath));
  if (viewIndex < 0)
    return;

  view->setThumbnailUnavailable(viewIndex, targetSize);
}

void DirectoryPresenter::onThumbnailCacheMissed(QString filePath, QSize targetSize) {
  if (!view || !model)
    return;

  const int viewIndex = viewIndexForFileIndex(model->indexOfFile(filePath));
  if (viewIndex < 0)
    return;

  view->clearThumbnailRequest(viewIndex, targetSize);
}

void DirectoryPresenter::onItemActivated(int absoluteIndex) {
  if (!model)
    return;

  auto selection = view->selection();
  if (selection.count() > 1 && selection.contains(absoluteIndex)) {
      const QString activePath = pathAtViewIndex(absoluteIndex);

      // A recursive scan of every selected directory here (as this branch
      // used to do inline) is fine for a couple of images, but freezes the
      // UI thread for as long as a large subtree takes to walk. Do the
      // scan on a background thread instead; onExpandScanFinished() emits
      // the same signal this branch used to emit inline once the
      // (cancellable) scan completes.
      startExpandedPathsScan(ExpandPurpose::ItemActivation, absoluteIndex, activePath);
      return;
  }

  const QString activatedPath = pathAtViewIndex(absoluteIndex);
  if (activatedPath.isEmpty())
    return;
  if (mShowDirs && absoluteIndex < model->dirCount())
    emit dirActivated(activatedPath);
  else
    emit fileActivated(activatedPath);
}

void DirectoryPresenter::onOpenSelectedRequested() {
  if (!model)
    return;

  // See the comment in onItemActivated(): run the recursive expansion on
  // a background thread instead of blocking here.
  startExpandedPathsScan(ExpandPurpose::OpenSelected, -1, QString());
}

void DirectoryPresenter::requestExpandedSelectedPathsAsync() {
  // Same background-worker path as onItemActivated()/
  // onOpenSelectedRequested() below - see the ExpandPurpose comment in
  // the header. No fallback index/path: BatchConvert either emits the
  // bounded complete result, reports a failure, or emits nothing
  // (see onExpandScanFinished()).
  startExpandedPathsScan(ExpandPurpose::BatchConvert, -1, QString());
}

void DirectoryPresenter::requestExpandedPathsAsync(const QList<QString> &paths,
                                                   const QString &defaultOutputDir) {
  if (paths.isEmpty())
    return;

  PendingExpandContext ctx;
  ctx.purpose = ExpandPurpose::BatchConvert;
  ctx.useExplicitPaths = true;
  ctx.explicitPaths = paths;
  ctx.batchConvertDefaultOutputDir = defaultOutputDir;
  startExpandContext(std::move(ctx));
}

void DirectoryPresenter::startExpandedPathsScan(ExpandPurpose purpose, int fallbackAbsoluteIndex,
                                                const QString &fallbackActivePath) {
  if (!model)
    return;

  PendingExpandContext ctx;
  ctx.purpose = purpose;
  ctx.fallbackAbsoluteIndex = fallbackAbsoluteIndex;
  ctx.fallbackActivePath = fallbackActivePath;
  startExpandContext(std::move(ctx));
}

void DirectoryPresenter::startExpandContext(PendingExpandContext ctx) {
  ctx.generation = ++expandEpoch;

  if (expandWorker) {
    // A scan is already running - cancel it and remember this request.
    // onExpandScanFinished() launches it once the in-flight worker has
    // actually stopped, so two QDirIterator scans never race against
    // each other over the same presenter/model state.
    expandNextContext = std::move(ctx);
    expandRestartPending = true;
    expandWorker->requestStop();
    return;
  }

  // A worker can be deleted before its queued completion is delivered, which
  // clears the QPointer above. This direct launch is the newest request and
  // therefore supersedes any deferred context left by that stale completion.
  expandRestartPending = false;
  expandNextContext = PendingExpandContext{};
  launchExpandScan(ctx);
}

void DirectoryPresenter::launchExpandScan(const PendingExpandContext &ctx) {
  expandContext = ctx;
  expandAccumulatedPaths.clear();

  // Computed here rather than passed in via ctx, so it reflects the same
  // selection the entries below are built from (matters if this launch
  // was deferred - see startExpandedPathsScan() - and the selection
  // changed while an earlier scan was still winding down).
  if (expandContext.purpose == ExpandPurpose::BatchConvert &&
      !expandContext.useExplicitPaths) {
    expandContext.batchConvertDefaultOutputDir = firstSelectedDirectoryPath();
  }

  QList<DirectoryExpandWorker::SelectedEntry> entries;
  if (expandContext.useExplicitPaths) {
    entries.reserve(expandContext.explicitPaths.size());
    for (const QString &path : expandContext.explicitPaths) {
      const QFileInfo info(path);
      if (!info.exists())
        continue;
      DirectoryExpandWorker::SelectedEntry entry;
      entry.path = info.absoluteFilePath();
      if (info.isDir()) {
        entry.isDirectory = true;
      } else {
        if (FormatRegistry::isVideoFile(info.fileName()))
          continue;
        entry.isDirectory = false;
      }
      entries << entry;
    }
  } else {
    // Classify each selected path as a file or a directory here, on the UI
    // thread, using cheap in-memory DirectoryModel lookups - the worker
    // itself never touches the model, since it lives on a background thread.
    const QList<QString> selected = selectedPaths();
    entries.reserve(selected.size());
    for (const QString &path : selected) {
      DirectoryExpandWorker::SelectedEntry entry;
      entry.path = path;
      if (model && model->containsFile(path)) {
        // Exclude videos from expanded image lists (Batch Convert / Open Selected).
        if (model->isVideoFile(path))
          continue;
        entry.isDirectory = false;
      } else if (model && model->containsDir(path)) {
        entry.isDirectory = true;
      } else {
        // Neither a known file nor a known directory any more (e.g. removed
        // from under the selection between the click and this scan
        // starting) - drop it, same as the old synchronous scan implicitly did.
        continue;
      }
      entries << entry;
    }
  }

  auto *thread = new QThread();
  auto *worker =
      new DirectoryExpandWorker(std::move(entries), settings->supportedFormatsRegex());
  worker->moveToThread(thread);

  connect(thread, &QThread::started, worker, &DirectoryExpandWorker::run);
  const quint64 launchGeneration = expandContext.generation;
  connect(worker, &DirectoryExpandWorker::pathsReady, this,
          [this, launchGeneration](QList<QString> paths) {
            onExpandBatchReady(launchGeneration, std::move(paths));
          });
  connect(worker, &DirectoryExpandWorker::resultLimitExceeded, this,
          [this, launchGeneration](int resultLimit) {
            onExpandScanFailed(
                {launchGeneration, expandResultLimitErrorMessage(resultLimit)});
          });
  connect(worker, &DirectoryExpandWorker::error, this,
          [this, launchGeneration](const QString &message) {
            onExpandScanFailed({
                launchGeneration,
                tr("Directory expansion failed: %1").arg(message),
            });
  });
  connect(worker, &DirectoryExpandWorker::finished, thread, &QThread::quit);
  connect(worker, &DirectoryExpandWorker::finished, this, [this, launchGeneration]() {
    onExpandScanFinished(launchGeneration);
  });
  connect(worker, &DirectoryExpandWorker::finished, worker, &QObject::deleteLater);
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);

  expandWorker = worker;
  expandThread = thread;
  thread->start();
}

void DirectoryPresenter::cancelExpandedPathsScan() {
  if (expandWorker)
    expandWorker->requestStop();
  expandRestartPending = false;
  expandNextContext = PendingExpandContext{};
  ++expandEpoch;
}

void DirectoryPresenter::onExpandBatchReady(quint64 generation, QList<QString> paths) {
  if (generation != expandEpoch || generation != expandContext.generation ||
      !expandContext.failureMessage.isEmpty())
    return;

  const qsizetype remainingCapacity =
      DirectoryExpandWorker::MAX_RESULT_COUNT - expandAccumulatedPaths.size();
  if (paths.size() > remainingCapacity) {
    onExpandScanFailed({
        generation,
        expandResultLimitErrorMessage(DirectoryExpandWorker::MAX_RESULT_COUNT),
    });
    if (expandWorker)
      expandWorker->requestStop();
    return;
  }

  expandAccumulatedPaths.append(std::move(paths));
}

QString DirectoryPresenter::expandResultLimitErrorMessage(int resultLimit) const {
  return tr("Directory expansion stopped because the selection contains more than "
            "%1 supported files. Narrow the selection and try again.")
      .arg(resultLimit);
}

void DirectoryPresenter::onExpandScanFailed(ExpandFailure failure) {
  if (failure.generation != expandEpoch ||
      failure.generation != expandContext.generation)
    return;

  qWarning() << "[DirectoryPresenter]" << failure.errorMessage;
  expandContext.failureMessage = std::move(failure.errorMessage);
  expandAccumulatedPaths.clear();
}

void DirectoryPresenter::onExpandScanFinished(quint64 generation) {
  // A newer worker may already have been launched if this worker was deleted
  // before its queued completion reached the presenter. Never let the stale
  // completion reset that newer worker's state.
  if (generation != expandContext.generation)
    return;

  PendingExpandContext finishedCtx = std::move(expandContext);
  QList<QString> filePaths = std::move(expandAccumulatedPaths);

  expandWorker = nullptr;
  expandThread = nullptr;
  expandContext = PendingExpandContext{};
  expandAccumulatedPaths.clear();

  if (expandRestartPending) {
    PendingExpandContext nextCtx = expandNextContext;
    expandRestartPending = false;
    expandNextContext = PendingExpandContext{};
    launchExpandScan(nextCtx);
    return; // superseded request - this (possibly partial, cancelled) scan's results are discarded
  }

  if (generation != expandEpoch || !model)
    return;

  if (!finishedCtx.failureMessage.isEmpty()) {
    emit selectionExpansionFailed(std::move(finishedCtx.failureMessage));
    return;
  }

  switch (finishedCtx.purpose) {
    case ExpandPurpose::OpenSelected:
      if (!filePaths.isEmpty()) {
        QString activePath = filePaths.first();
        emit filesActivated(std::move(filePaths), std::move(activePath));
      }
      break;

    case ExpandPurpose::ItemActivation: {
      if (filePaths.count() > 1) {
        QString activePath = filePaths.contains(finishedCtx.fallbackActivePath)
                                 ? std::move(finishedCtx.fallbackActivePath)
                                 : filePaths.first();
        emit filesActivated(std::move(filePaths), std::move(activePath));
        break;
      }
      // 0 or 1 matching files after expansion: fall back to activating
      // the originally-clicked item directly, exactly like the pre-scan
      // synchronous code path used to when selection.count() <= 1.
      const int absoluteIndex = finishedCtx.fallbackAbsoluteIndex;
      const QString fallbackPath = pathAtViewIndex(absoluteIndex);
      if (fallbackPath.isEmpty())
        break;
      if (mShowDirs && absoluteIndex < model->dirCount()) {
        emit dirActivated(fallbackPath);
      } else {
        emit fileActivated(fallbackPath);
      }
      break;
    }

    case ExpandPurpose::BatchConvert:
      // Mirrors the old synchronous helper's implicit behavior: do
      // nothing on an empty expansion instead of opening an empty batch
      // converter (see Core::onBatchConverterPathsReady()).
      if (!filePaths.isEmpty())
        emit expandedSelectedPathsReady(
            std::move(filePaths), std::move(finishedCtx.batchConvertDefaultOutputDir));
      break;
  }
}

QString DirectoryPresenter::firstSelectedDirectoryPath() const {
  if (!model)
    return {};

  for (const QString &path : selectedPaths()) {
    QFileInfo info(path);
    if (info.isDir()) {
      return info.absoluteFilePath();
    }
  }

  return {};
}

void DirectoryPresenter::onDraggedOut() { emit draggedOut(selectedPaths()); }

void DirectoryPresenter::onDraggedOver(int index) {
  if (!model || view->selection().contains(index))
    return;
  if (showDirs() && index < model->dirCount())
    view->setDragHover(index);
}

void DirectoryPresenter::onDroppedInto(const QList<QUrl> &urls, QObject *source,
                                       int targetIndex, Qt::DropAction action) {
  if (urls.isEmpty() || model->source() != SOURCE_DIRECTORY)
    return;

  // ignore drops into selected / current folder when we are the source of
  // dropEvent
  if (source && (view->selection().contains(targetIndex) || targetIndex == -1))
    return;
  // ignore drops into a file
  if (showDirs() && targetIndex >= model->dirCount())
    return;

  // convert urls to qstrings
  QStringList pathList;
  for (const QUrl &url : urls)
    pathList.append(url.toLocalFile());

  // get target dir path
  QString destDir;
  if (showDirs() && targetIndex < model->dirCount())
    destDir = model->dirPathAt(targetIndex);
  if (destDir.isEmpty()) // fallback to the current dir
    destDir = model->directoryPath();
  pathList.removeAll(destDir); // remove target dir from source list

  // pass to core
  emit droppedInto(pathList, destDir, action);
}

void DirectoryPresenter::selectAndFocus(QString path) {
  if (!model || !view || path.isEmpty())
    return;
  const int viewIndex = viewIndexForPath(path);
  if (viewIndex >= 0) {
    view->select(viewIndex);
    view->focusOn(viewIndex);
  }
}

void DirectoryPresenter::selectAndFocus(const QList<QString> &paths) {
  if (!model || !view || paths.isEmpty())
    return;
  QList<int> indices;
  indices.reserve(paths.size());
  for (const QString &path : paths) {
    const int viewIndex = viewIndexForPath(path);
    if (viewIndex >= 0)
      indices.append(viewIndex);
  }
  if (indices.isEmpty())
    return;
  view->select(indices);
  view->focusOn(indices.constFirst());
}

void DirectoryPresenter::selectAndFocus(int absoluteIndex) {
  if (!model || !view)
    return;
  view->select(absoluteIndex);
  view->focusOn(absoluteIndex);
}

void DirectoryPresenter::selectPathsWithoutFocus(const QList<QString> &paths) {
  if (!model || !view || paths.isEmpty())
    return;
  QList<int> indices;
  indices.reserve(paths.size());
  for (const QString &path : paths) {
    const int idx = viewIndexForPath(path);
    if (idx >= 0)
      indices.append(idx);
  }
  if (!indices.isEmpty())
    view->select(indices);
}

QString DirectoryPresenter::pathAtViewIndex(int absoluteIndex) const {
  if (!model || absoluteIndex < 0)
    return {};
  if (mShowDirs && absoluteIndex < model->dirCount())
    return model->dirPathAt(absoluteIndex);
  const int fileIndex = fileIndexForViewIndex(absoluteIndex);
  return fileIndex >= 0 ? model->filePathAt(fileIndex) : QString();
}

int DirectoryPresenter::viewIndexForPath(const QString &path) const {
  if (!model || path.isEmpty())
    return -1;
  if (mShowDirs && model->containsDir(path))
    return model->indexOfDir(path);
  if (model->containsFile(path))
    return viewIndexForFileIndex(model->indexOfFile(path));
  return -1;
}

void DirectoryPresenter::setFolderIconSortingMode(SortingMode mode) {
  lastFolderIconSort = mode;
}

std::shared_ptr<Thumbnail>
DirectoryPresenter::defaultFolderThumbnail(QSize targetSize,
                                           const QString &dirName)
{
  return std::make_shared<Thumbnail>(
      dirName, QString(), targetSize, defaultFolderImage(targetSize));
}

QImage DirectoryPresenter::defaultFolderImage(QSize targetSize)
{
  // Render at exact device-pixel targetSize so ThumbnailItem draws the folder
  // 1:1 without GPU upscaling from quantized SVG multiples.
  const QRect iconRect = ThumbnailGeometry::folderIconRect(targetSize);
  if (iconRect.isEmpty() || !folderIconRenderer.isValid())
    return {};

  const QColor iconColor =
      settings->colorScheme().thumbnail_folder_icons;
  const DefaultFolderIconKey key{
      targetSize,
      iconColor.rgba()
  };
  for (qsizetype i = 0; i < defaultFolderIconCache.size(); ++i) {
    if (defaultFolderIconCache.at(i).first == key) {
      if (i > 0)
        defaultFolderIconCache.move(i, 0);
      return defaultFolderIconCache.constFirst().second;
    }
  }

  QImage image(targetSize, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);

  {
    QPainter painter(&image);
    folderIconRenderer.render(&painter, QRectF(iconRect));
  }
  ImageLib::recolor(image, iconColor);

  if (defaultFolderIconCache.size() >= kDefaultFolderIconCacheCapacity)
    defaultFolderIconCache.removeLast();
  defaultFolderIconCache.prepend({key, image});
  return image;
}

std::shared_ptr<Thumbnail>
DirectoryPresenter::composeFolderThumbnail(QSize targetSize,
                                           const QString &dirName,
                                           const QImage &innerImage,
                                           QSize coverSourceSize) {
  QImage canvas = defaultFolderImage(targetSize);
  if (canvas.isNull())
    return std::make_shared<Thumbnail>(
        dirName, QString(), targetSize, QImage{});

  const QRect windowRect = ThumbnailGeometry::folderWindowRect(targetSize);
  if (windowRect.isEmpty() || innerImage.isNull()) {
    return std::make_shared<Thumbnail>(
        dirName, QString(), targetSize, std::move(canvas));
  }

  // Keep tiny native sources unscaled here: once enlargement is baked into
  // the folder image, ThumbnailItem can no longer recover original dimensions.
  const QSize coverSize = ThumbnailGeometry::folderCoverSize(
      innerImage.size(), coverSourceSize, windowRect.size());
  if (coverSize.isEmpty()) {
    qWarning() << "Folder cover for" << dirName
               << "has no drawable size; showing the plain folder icon";
    return std::make_shared<Thumbnail>(
        dirName, QString(), targetSize, std::move(canvas));
  }

  QImage cover = (innerImage.size() == coverSize)
                     ? innerImage
                     : innerImage.scaled(coverSize, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
  cover.setDevicePixelRatio(kDefaultDevicePixelRatio);

  const QRect targetRect(
      windowRect.left() + (windowRect.width() - coverSize.width()) / 2,
      windowRect.top() + (windowRect.height() - coverSize.height()) / 2,
      coverSize.width(), coverSize.height());

  {
    QPainter painter(&canvas);
    // Antialiasing smooths the rounded clip edge only; the cover itself is
    // copied 1:1 when it already matches coverSize.
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal cornerRadius = qBound(
        kMinFolderThumbnailCornerRadius,
        windowRect.width() * kFolderCoverCornerRadiusScale,
        kMaxFolderCoverCornerRadius);
    QPainterPath path;
    path.addRoundedRect(QRectF(targetRect), cornerRadius, cornerRadius);
    painter.setClipPath(path);
    painter.drawImage(targetRect.topLeft(), cover);
  }

  return std::make_shared<Thumbnail>(
      dirName, QString(), targetSize, std::move(canvas));
}

QString DirectoryPresenter::thumbnailPathKey(const QString &path)
{
  if (path.isEmpty())
    return {};
  return QDir::cleanPath(
             QDir::fromNativeSeparators(path))
      .toCaseFolded();
}

int DirectoryPresenter::directoryIndexForPath(const QString &path) const
{
  if (!model)
    return -1;

  const int directIndex = model->indexOfDir(path);
  if (directIndex >= 0)
    return directIndex;

  const QString expectedPath = thumbnailPathKey(path);
  for (int index = 0; index < model->dirCount(); ++index) {
    if (thumbnailPathKey(model->dirPathAt(index)) == expectedPath)
      return index;
  }
  return -1;
}

void DirectoryPresenter::invalidateFolderThumbnailRequests()
{
  ++folderThumbnailGeneration;
  pendingFolderResolves.clear();
  dirThumbnailTasks.clear();
}

Thumbnailer::ConsumerId DirectoryPresenter::fileConsumerId() const
{
  return reinterpret_cast<Thumbnailer::ConsumerId>(this);
}

Thumbnailer::ConsumerId DirectoryPresenter::folderCoverConsumerId() const
{
  // Distinct tag bit avoids collision with fileConsumerId() and any other object pointer.
  return reinterpret_cast<Thumbnailer::ConsumerId>(this) |
         Thumbnailer::ConsumerId{1};
}

void DirectoryPresenter::cancelAllThumbnailRequests()
{
  if (!thumbnailer)
    return;
  thumbnailer->cancelConsumerTasks(fileConsumerId());
  thumbnailer->cancelConsumerTasks(folderCoverConsumerId());
}

void DirectoryPresenter::requestFileThumbnail(int fileIndex, QSize targetSize,
                                              bool crop, bool force,
                                              bool cacheOnly)
{
  thumbnailer->getThumbnailAsync(Thumbnailer::ThumbnailAsyncRequest{
      .source = thumbnailSourceFromEntry(model->fileEntryAt(fileIndex)),
      .targetSize = targetSize,
      .crop = crop,
      .force = force,
      .cacheOnly = cacheOnly,
      .priority = cacheOnly ? kCacheOnlyThumbnailPriority
                            : kDefaultThumbnailPriority,
      .consumerId = fileConsumerId(),
  });
}

void DirectoryPresenter::cancelFileThumbnail(int fileIndex, QSize targetSize)
{
  if (fileIndex < 0 || fileIndex >= model->fileCount())
    return;
  thumbnailer->cancelThumbnailAsync(model->filePathAt(fileIndex), targetSize,
                                    fileConsumerId());
}

void DirectoryPresenter::cancelFolderThumbnail(const QString &folderPath,
                                               QSize targetSize)
{
  const QString targetFolderKey = thumbnailPathKey(folderPath);
  pendingFolderResolves.erase(PendingFolderResolveKey{targetFolderKey, targetSize});
  QList<QSize> cancelledCoverSizes;
  for (auto it = dirThumbnailTasks.begin(); it != dirThumbnailTasks.end();) {
    QList<PendingFolderThumbnail> &pending = it.value();
    QString cancelledCoverPath;
    cancelledCoverSizes.clear();
    for (qsizetype i = pending.size() - 1; i >= 0; --i) {
      const PendingFolderThumbnail &task = pending.at(i);
      if (thumbnailPathKey(task.folderPath) == targetFolderKey &&
          task.targetSize == targetSize) {
        cancelledCoverPath = task.coverPath;
        if (!cancelledCoverSizes.contains(task.coverTargetSize))
          cancelledCoverSizes.append(task.coverTargetSize);
        pending.removeAt(i);
      }
    }
    if (!cancelledCoverPath.isEmpty()) {
      for (const QSize &cancelledCoverSize : std::as_const(cancelledCoverSizes)) {
        const bool stillUsed = std::any_of(
            pending.cbegin(), pending.cend(),
            [cancelledCoverSize](const PendingFolderThumbnail &task) {
              return task.coverTargetSize == cancelledCoverSize;
            });
        if (!stillUsed) {
          thumbnailer->cancelThumbnailAsync(cancelledCoverPath, cancelledCoverSize,
                                            folderCoverConsumerId());
        }
      }
    }

    if (pending.isEmpty())
      it = dirThumbnailTasks.erase(it);
    else
      ++it;
  }
}

void DirectoryPresenter::onSettingsChanged() {
  const SortingMode currentSort = settings->folderIconSortingMode();
  const QColor currentColor = settings->colorScheme().thumbnail_folder_icons;
  if (currentSort == lastFolderIconSort && currentColor == lastFolderIconColor)
    return;
  lastFolderIconSort = currentSort;
  lastFolderIconColor = currentColor;

  if (!view || !model || !mShowDirs)
    return;
  invalidateFolderThumbnailRequests();
  // Nothing was requested yet: the view requests the folders itself.
  if (lastThumbnailTargetSize.isEmpty())
    return;
  QList<ThumbnailItemRequest> folderRequests;
  folderRequests.reserve(model->dirCount());
  for (int i = 0; i < model->dirCount(); ++i) {
    folderRequests.append({i, lastThumbnailTargetSize});
  }
  generateThumbnails(folderRequests, false, true);
}
