#include "directorymodel.h"
#include "utils/filenamevalidation.h"
#include "sourcecontainers/imagestatic.h"
#include "settings.h"
#include "utils/decodebudget.h"

#include <QSet>

namespace {
constexpr qint64 BytesPerMiB = 1024 * 1024;
// Decoded pixels the cache may hold before neighbours are no longer
// preloaded: this much on 16 GiB of RAM, scaled to the machine. The current
// image always loads.
constexpr qint64 PreloadBudgetAt16GiB = 1536 * BytesPerMiB;
constexpr qint64 MaxPreloadBudgetBytes = 8192 * BytesPerMiB;

qint64 preloadMemoryBudgetBytes() {
    static const qint64 budget =
        scaledToInstalledMemory(PreloadBudgetAt16GiB, MaxPreloadBudgetBytes);
    return budget;
}
}

DirectoryModel::DirectoryModel(QObject *parent) :
    QObject(parent),
    fileListSource(SOURCE_DIRECTORY)
{
    connect(&dirManager, &DirectoryManager::fileRemoved,  this, &DirectoryModel::onFileRemoved);
    connect(&dirManager, &DirectoryManager::filesRemoved, this, &DirectoryModel::onFilesRemoved);
    connect(&dirManager, &DirectoryManager::fileAdded,    this, &DirectoryModel::onFileAdded);
    connect(&dirManager, &DirectoryManager::fileRenamed,  this, &DirectoryModel::onFileRenamed);
    connect(&dirManager, &DirectoryManager::fileModified, this, &DirectoryModel::onFileModified);
    connect(&dirManager, &DirectoryManager::dirRemoved,  this, &DirectoryModel::dirRemoved);
    connect(&dirManager, &DirectoryManager::dirsRemoved, this, &DirectoryModel::dirsRemoved);
    connect(&dirManager, &DirectoryManager::dirAdded,    this, &DirectoryModel::dirAdded);
    connect(&dirManager, &DirectoryManager::dirRenamed,  this, &DirectoryModel::dirRenamed);

    connect(&dirManager, &DirectoryManager::loaded, this, &DirectoryModel::loaded);
    connect(&dirManager, &DirectoryManager::sortingChanged, this, &DirectoryModel::onSortingChanged);
    connect(&loader, &Loader::loadFinished, this, &DirectoryModel::onImageReady);
    connect(&loader, &Loader::loadFailed, this, &DirectoryModel::loadFailed);
}

DirectoryModel::~DirectoryModel() {
    loader.clearTasks();
}

int DirectoryModel::totalCount() const {
    return dirManager.totalCount();
}

int DirectoryModel::fileCount() const {
    return dirManager.fileCount();
}

int DirectoryModel::dirCount() const {
    return dirManager.dirCount();
}

int DirectoryModel::imageCount() const {
    return dirManager.imageCount();
}

bool DirectoryModel::hasImages() const {
    return dirManager.hasImages();
}

bool DirectoryModel::hasVideos() const {
    return dirManager.hasVideos();
}

bool DirectoryModel::isVideoAt(int index) const {
    return dirManager.isVideoAt(index);
}

bool DirectoryModel::isVideoFile(const QString &filePath) const {
    return dirManager.isVideoFile(filePath);
}

int DirectoryModel::indexOfFile(QString filePath) const {
    return dirManager.indexOfFile(filePath);
}

int DirectoryModel::indexOfDir(QString filePath) const {
    return dirManager.indexOfDir(filePath);
}

int DirectoryModel::imageIndexOfFile(const QString &filePath) const {
    return dirManager.imageIndexOfFile(filePath);
}

int DirectoryModel::imageIndexForFileIndex(int fileIndex) const {
    return dirManager.imageIndexForFileIndex(fileIndex);
}

int DirectoryModel::imageCountBefore(int fileIndex) const {
    return dirManager.imageCountBefore(fileIndex);
}

int DirectoryModel::fileIndexForImageIndex(int imageIndex) const {
    return dirManager.fileIndexForImageIndex(imageIndex);
}

QString DirectoryModel::imagePathAt(int imageIndex) const {
    return dirManager.imagePathAt(imageIndex);
}

SortingMode DirectoryModel::sortingMode() const {
    return dirManager.sortingMode();
}

const FSEntry &DirectoryModel::fileEntryAt(int index) const {
    return dirManager.fileEntryAt(index);
}

QString DirectoryModel::fileNameAt(int index) const {
    return dirManager.fileNameAt(index);
}

QString DirectoryModel::filePathAt(int index) const {
    return dirManager.filePathAt(index);
}

QString DirectoryModel::dirNameAt(int index) const {
    return dirManager.dirNameAt(index);
}

QString DirectoryModel::dirPathAt(int index) const {
    return dirManager.dirPathAt(index);
}

FileListSource DirectoryModel::source() {
    return dirManager.source();
}

QString DirectoryModel::directoryPath() const {
    return dirManager.directoryPath();
}

bool DirectoryModel::containsFile(QString filePath) const {
    return dirManager.containsFile(filePath);
}

bool DirectoryModel::containsDir(QString dirPath) const {
    return dirManager.containsDir(dirPath);
}

bool DirectoryModel::isEmpty() const {
    return dirManager.isEmpty();
}

QString DirectoryModel::firstFile() const {
    return dirManager.firstFile();
}

QString DirectoryModel::lastFile() const {
    return dirManager.lastFile();
}

QString DirectoryModel::firstImage() const {
    return dirManager.firstImage();
}

QString DirectoryModel::lastImage() const {
    return dirManager.lastImage();
}

std::expected<QString, std::error_code> DirectoryModel::nextSiblingDir(const QString &dirPath) const {
    return dirManager.nextSiblingDir(dirPath);
}

std::expected<QString, std::error_code> DirectoryModel::prevSiblingDir(const QString &dirPath) const {
    return dirManager.prevSiblingDir(dirPath);
}

QString DirectoryModel::nextOf(QString filePath) const {
    return dirManager.nextOfFile(filePath);
}

QString DirectoryModel::prevOf(QString filePath) const {
    return dirManager.prevOfFile(filePath);
}

QString DirectoryModel::nextImageOf(const QString &filePath) const {
    return dirManager.nextImageOf(filePath);
}

QString DirectoryModel::prevImageOf(const QString &filePath) const {
    return dirManager.prevImageOf(filePath);
}

QDateTime DirectoryModel::lastModified(QString filePath) const {
    return dirManager.lastModified(filePath);
}

// -----------------------------------------------------------------------------

bool DirectoryModel::forceInsert(QString filePath) {
    return dirManager.forceInsertFileEntry(filePath);
}

bool DirectoryModel::insertFile(const QString &filePath) {
    return dirManager.insertFileEntry(filePath);
}

bool DirectoryModel::insertDir(const QString &dirPath) {
    return dirManager.insertDirEntry(dirPath);
}

void DirectoryModel::setSortingMode(SortingMode mode) {
    dirManager.setSortingMode(mode);
}

void DirectoryModel::setFormatFilter(QStringList extensions) {
    dirManager.setFormatFilter(extensions);
    reloadDirectorySource();
}

void DirectoryModel::setShowVideoFiles(bool show) {
    if (dirManager.showVideoFiles() == show)
        return;
    dirManager.setShowVideoFiles(show);
    reloadDirectorySource();
}

bool DirectoryModel::showVideoFiles() const {
    return dirManager.showVideoFiles();
}

void DirectoryModel::setNameFilter(QString nameFilter) {
    dirManager.setNameFilter(std::move(nameFilter));
    reloadDirectorySource();
}

void DirectoryModel::setNameFilterQuiet(QString nameFilter) {
    dirManager.setNameFilter(std::move(nameFilter));
}

void DirectoryModel::reloadDirectorySource() {
    const QString path = dirManager.directoryPath();
    if (path.isEmpty())
        return;

    switch (dirManager.source()) {
    case SOURCE_DIRECTORY:
        dirManager.setDirectory(path);
        break;
    case SOURCE_DIRECTORY_RECURSIVE:
        dirManager.setDirectoryRecursive(path);
        break;
    case SOURCE_LIST:
        break;
    }
}

void DirectoryModel::removeFile(const QString &filePath, bool trash, FileOpResult &result,
                                QString *pathInTrash) {
    if (trash) {
        FileOperations::moveToTrash(filePath, result, pathInTrash);
    } else {
        if (pathInTrash)
            pathInTrash->clear();
        FileOperations::removeFile(filePath, result);
    }
    if(result != FileOpResult::SUCCESS)
        return;
    dirManager.removeFileEntry(filePath);
    return;
}

void DirectoryModel::renameEntry(const QString &oldPath, const QString &newName, bool force, FileOpResult &result) {
    const bool isDir = QFileInfo(oldPath).isDir() || dirManager.isDir(oldPath);
    FileOperations::rename(oldPath, newName, force, result);
    // chew through watcher events so they wont be processed out of order
    qApp->processEvents();
    if(result != FileOpResult::SUCCESS)
        return;
    if(isDir)
        dirManager.renameDirEntry(oldPath, newName);
    else
        dirManager.renameFileEntry(oldPath, newName);
}

bool DirectoryModel::releaseWatcherForMutation() {
    return dirManager.releaseWatcherForMutation();
}

void DirectoryModel::restoreWatcher() {
    dirManager.restoreWatcher();
}

void DirectoryModel::removeDir(const QString &dirPath, bool trash, bool recursive, FileOpResult &result,
                               QString *pathInTrash) {
    if (trash) {
        FileOperations::moveToTrash(dirPath, result, pathInTrash);
    } else {
        if (pathInTrash)
            pathInTrash->clear();
        FileOperations::removeDir(dirPath, recursive, result);
    }
    if(result != FileOpResult::SUCCESS)
        return;
    dirManager.removeDirEntry(dirPath);
    return;
}

void DirectoryModel::beginBatchRemoval(quint64 batchId, const QStringList &paths) {
    dirManager.beginBatchRemoval(batchId, paths);
}

void DirectoryModel::endBatchRemoval(quint64 batchId) {
    dirManager.endBatchRemoval(batchId);
}

void DirectoryModel::removeEntriesBatch(const MovedEntriesBatch &batch) {
    if (!batch.dirPaths.isEmpty())
        dirManager.removeDirEntries(batch.dirPaths);
    if (!batch.filePaths.isEmpty())
        dirManager.removeFileEntries(batch.filePaths);
}

void DirectoryModel::copyFileTo(const QString &srcFile, const QString &destDirPath, bool force, FileOpResult &result) {
    FileOperations::copyFileTo(srcFile, destDirPath, force, result);
}

void DirectoryModel::copyFileTo(const QString &srcFile, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result) {
    FileOperations::copyFileTo(srcFile, destDirPath, destFileName, force, result);
}

void DirectoryModel::moveFileTo(const QString &srcFile, const QString &destDirPath, bool force, FileOpResult &result) {
    moveFileTo(srcFile, destDirPath, {}, force, result);
}

void DirectoryModel::moveFileTo(const QString &srcFile, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result) {
    FileOperations::moveFileTo(srcFile, destDirPath, destFileName, force, result);
    if(result == FileOpResult::SUCCESS) {
        if(!isSameDirectoryPath(destDirPath, this->directoryPath()))
            dirManager.removeFileEntry(srcFile);
    }
}
bool DirectoryModel::setDirectory(QString path) {
    cache.clear();
    return dirManager.setDirectory(path);
}

bool DirectoryModel::setDirectoryWithNameFilter(QString dirPath, QString nameFilter) {
    cache.clear();
    return dirManager.setDirectoryWithNameFilter(std::move(dirPath), std::move(nameFilter));
}

bool DirectoryModel::setFileList(const QStringList &filePaths) {
    cache.clear();
    return dirManager.setFileList(filePaths);
}

void DirectoryModel::unload(int index) {
    QString filePath = this->filePathAt(index);
    cache.remove(filePath);
}

void DirectoryModel::unload(QString filePath) {
    cache.remove(filePath);
}

void DirectoryModel::unloadExcept(QString filePath, bool keepNearby) {
    QList<QString> list;
    list << filePath;
    if(keepNearby)  {
        list << prevImageOf(filePath);
        list << nextImageOf(filePath);
    }
    cache.trimTo(list);
}

bool DirectoryModel::loaderBusy() const {
    return loader.isBusy();
}

void DirectoryModel::onImageReady(std::shared_ptr<Image> img, const QString &path) {
    if(!img) {
        emit loadFailed(path);
        return;
    }
    synchronizePageOverride(img);
    cache.remove(path);
    cache.insert(img);
    emit imageReady(img, path);
}

ImageSaveResult DirectoryModel::saveFile(const QString &filePath) {
    return saveFile(filePath, filePath);
}

ImageSaveResult DirectoryModel::saveFile(const QString &filePath, const QString &destPath) {
    if(!containsFile(filePath) || !cache.contains(filePath))
        return {ImageSaveError::SourceUnavailable};

    // FileOperations writes destPath via a temp file + backup-and-replace
    // sequence. The filesystem watcher can observe that as the file being
    // removed/re-added and react on its own - suppress watcher reactions to
    // destPath for the duration of our own write; we push the real,
    // authoritative update to dirManager ourselves below once the save
    // actually succeeds.
    dirManager.beginSelfWrite(destPath);
    struct SelfWriteGuard {
        DirectoryManager &dm;
        QString path;
        // Hands off to DirectoryManager::scheduleEndSelfWrite(), which lifts
        // suppression once it has actually seen (or given up waiting for)
        // the watcher notification our own write triggers - see the
        // comment on that function for why a fixed delay here isn't
        // reliable enough.
        ~SelfWriteGuard() { dm.scheduleEndSelfWrite(path); }
    } selfWriteGuard{dirManager, destPath};

    auto img = cache.get(filePath);
    ImageSaveResult saveResult{ImageSaveError::FileCopyFailed};
    if(img->type() == ANIMATED) {
        if(filePath == destPath) {
            saveResult = {};
        } else {
            saveResult = FileOperations::copyFileAtomically(filePath, destPath);
        }
    } else if(img->type() == STATIC) {
        auto imgStatic = dynamic_cast<ImageStatic*>(img.get());
        // The SDR copy of an HDR image is built lazily and stays null when the
        // conversion failed.
        const std::shared_ptr<const QImage> sdrImage =
            imgStatic ? imgStatic->getImage() : nullptr;
        if(!sdrImage || sdrImage->isNull()) {
            saveResult = {ImageSaveError::InvalidSourceImage};
        } else {
            QFileInfo fi(destPath);
            QString ext = fi.suffix();
            int quality = 95;
            if (ext.compare("png", Qt::CaseInsensitive) == 0) {
                quality = settings->pngSaveQuality() * 10;
            } else if (ext.compare("jpg", Qt::CaseInsensitive) == 0 ||
                       ext.compare("jpeg", Qt::CaseInsensitive) == 0) {
                quality = settings->JPEGSaveQuality();
            } else if (ext.compare("jxl", Qt::CaseInsensitive) == 0 ||
                       ext.compare("webp", Qt::CaseInsensitive) == 0 ||
                       ext.compare("avif", Qt::CaseInsensitive) == 0) {
                quality = settings->modernSaveQuality();
            }
            saveResult = FileOperations::saveImage(*sdrImage, destPath, quality);
            if(saveResult.succeeded()) {
                bool isOverwrite = (destPath.compare(filePath, Qt::CaseInsensitive) == 0);
                if(isOverwrite) {
                    imgStatic->commitEdits();
                }
            }
        }
    }
    if(saveResult.succeeded()) {
        if(filePath == destPath) { // replace
            dirManager.updateFileEntry(destPath);
            emit fileModified(destPath);
        } else { // manually add if we are saving to the same dir
            QFileInfo fiSrc(filePath);
            QFileInfo fiDest(destPath);
            // handle same dir
            if(fiSrc.absolutePath() == fiDest.absolutePath()) {
                // overwrite
                if(!dirManager.containsFile(destPath) && dirManager.insertFileEntry(destPath))
                    emit fileModified(destPath);
            }
        }
    }
    return saveResult;
}

// dirManager events

void DirectoryModel::onSortingChanged() {
    emit sortingChanged(sortingMode());
}

void DirectoryModel::onFileAdded(QString filePath) {
    emit fileAdded(filePath);
}

void DirectoryModel::onFileModified(QString filePath) {
    QDateTime modTime = lastModified(filePath);
    if(modTime.isValid()) {
        auto img = cache.get(filePath);
        if(img) {
            // check if file on disk is different
            if(modTime != img->lastModified())
                reload(filePath);
        }
        emit fileModified(filePath);
    }
}

void DirectoryModel::onFileRemoved(QString filePath, int index) {
    unload(filePath);
    emit fileRemoved(filePath, index);
}

void DirectoryModel::onFilesRemoved(RemovedFilesBatch batch) {
    for (const QString &path : std::as_const(batch.paths))
        unload(path);
    emit filesRemoved(std::move(batch));
}

void DirectoryModel::onFileRenamed(QString fromPath, int indexFrom, QString toPath, int indexTo) {
    unload(fromPath);
    emit fileRenamed(fromPath, indexFrom, toPath, indexTo);
}

bool DirectoryModel::isLoaded(int index) const {
    return cache.contains(filePathAt(index));
}

bool DirectoryModel::isLoaded(QString filePath) const {
    return cache.contains(filePath);
}

// returns cached image
// if image is not cached, loads it in the main thread
// for async access use loadAsync(), then catch onImageReady()
std::shared_ptr<Image> DirectoryModel::getImage(QString filePath) {
    if (isVideoFile(filePath))
        return nullptr;
    std::shared_ptr<Image> img = cache.get(filePath);
    if(!img)
        img = loader.load(filePath);
    return img;
}

void DirectoryModel::updateImage(QString filePath, std::shared_ptr<Image> img) {
    if(containsFile(filePath) /*& cache.contains(filePath)*/) {
        if(!cache.contains(filePath)) {
            cache.insert(img);
        } else {
            cache.insert(img);
            emit imageUpdated(filePath);
        }
    }
}

void DirectoryModel::load(QString filePath, bool asyncHint) {
    if(!containsFile(filePath) || isVideoFile(filePath) || loader.isLoading(filePath))
        return;
    if(!cache.contains(filePath)) {
        forceLoad(filePath, asyncHint);
    } else {
        emit imageReady(cache.get(filePath), filePath);
    }
}

bool DirectoryModel::forceLoad(QString filePath, bool asyncHint) {
    if (isVideoFile(filePath))
        return false;
    if(asyncHint) {
        loader.loadAsyncPriority(filePath);
        return true;
    }
    auto img = loader.load(filePath);
    if(img && img->isLoaded()) {
        synchronizePageOverride(img);
        cache.insert(img);
        emit imageReady(img, filePath);
        return true;
    }
    emit loadFailed(filePath);
    return false;
}

void DirectoryModel::synchronizePageOverride(const std::shared_ptr<Image> &img) {
    if (const auto staticImage = std::dynamic_pointer_cast<ImageStatic>(img)) {
        ImageStatic::setPageOverrideForPath(staticImage->filePath(),
                                            staticImage->pageIndex());
    }
}

// Forces a synchronous re-read of filePath from disk, e.g. after
// ImageStatic's page override changes for a multi-page document. Always
// goes through forceLoad() instead of load(), because load() re-emits
// an already-cached Image unchanged when one is present -- which would
// silently turn a page-turn reload into a no-op. Returns true only if a
// fresh image was actually produced; callers that report the reload
// result to the user must gate that feedback on this return value.
bool DirectoryModel::reload(QString filePath) {
    if(!containsFile(filePath) || isVideoFile(filePath) || loader.isLoading(filePath))
        return false;
    cache.remove(filePath);
    return forceLoad(filePath, false);
}

void DirectoryModel::refreshFileEntry(const QString &filePath) {
    dirManager.updateFileEntry(filePath);
}

// The budget left after the cached images is split evenly between the
// neighbours still to load, so concurrent preloads stay within it together.
void DirectoryModel::preload(const QStringList &filePaths) {
    QStringList pending;
    QSet<QString> seen;
    for(const QString &filePath : filePaths) {
        if(seen.contains(filePath) || isVideoFile(filePath))
            continue;
        seen.insert(filePath);
        if(containsFile(filePath) && !cache.contains(filePath) &&
           !loader.isLoading(filePath))
            pending << filePath;
    }
    if(pending.isEmpty())
        return;

    const qint64 remainingBytes =
        preloadMemoryBudgetBytes() - cache.decodedBytes();
    const qint64 limitPerImage = remainingBytes / pending.size();
    if(limitPerImage <= 0) {
        qDebug() << "DirectoryModel: preload skipped, the cache fills the"
                    " memory budget";
        return;
    }
    for(const QString &filePath : std::as_const(pending))
        loader.loadAsync(filePath, limitPerImage);
}
