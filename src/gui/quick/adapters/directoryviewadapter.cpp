#include "directoryviewadapter.h"

#include <QDebug>

#include "sourcecontainers/thumbnail.h"

DirectoryViewAdapter::DirectoryViewAdapter(QObject *parent) : ThumbnailListModel(parent) {
    connect(this, &ThumbnailListModel::activated, this, &DirectoryViewAdapter::itemActivated);
    connect(this, &ThumbnailListModel::thumbnailsNeeded, this,
            &DirectoryViewAdapter::thumbnailsRequested);
    connect(this, &ThumbnailListModel::cachedThumbnailsNeeded, this,
            &DirectoryViewAdapter::cachedThumbnailsRequested);
    connect(this, &ThumbnailListModel::thumbnailsCancelled, this,
            &DirectoryViewAdapter::thumbnailsCancelled);
    connect(this, &ThumbnailListModel::dragOutRequested, this, &DirectoryViewAdapter::draggedOut);
    connect(this, &ThumbnailListModel::backNavigationRequested, this,
            &DirectoryViewAdapter::backRequested);
    connect(this, &ThumbnailListModel::forwardNavigationRequested, this,
            &DirectoryViewAdapter::forwardRequested);
}

void DirectoryViewAdapter::populate(int count, int dirCount, const QList<QSize> &knownSizes) {
    ThumbnailListModel::populate(count, dirCount, knownSizes);
}

void DirectoryViewAdapter::setThumbnail(int pos, std::shared_ptr<Thumbnail> thumb) {
    if (!thumb) {
        qWarning() << "DirectoryViewAdapter: no thumbnail for item" << pos;
        return;
    }
    ThumbnailListModel::setThumbnail(
        pos,
        ThumbnailEntry{
            .handle = {.image = thumb->image(), .sourceSize = thumb->sourceSize()},
            .name = thumb->name(),
            .info = thumb->info(),
            .videoDurationText = thumb->videoDurationText(),
            .cropped = thumb->cropped(),
            .targetSize = thumb->targetSize(),
        });
}

void DirectoryViewAdapter::setThumbnailPending(int pos, bool pending) {
    ThumbnailListModel::setThumbnailPending(pos, pending);
}

void DirectoryViewAdapter::setThumbnailUnavailable(int pos, QSize targetSize) {
    ThumbnailListModel::setThumbnailUnavailable(pos, targetSize);
}

void DirectoryViewAdapter::clearThumbnailRequest(int pos, QSize targetSize) {
    ThumbnailListModel::clearThumbnailRequest(pos, targetSize);
}

void DirectoryViewAdapter::select(QList<int> indices) {
    ThumbnailListModel::select(std::move(indices));
}

void DirectoryViewAdapter::select(int index) {
    ThumbnailListModel::select(index);
}

void DirectoryViewAdapter::focusOn(int index) {
    ThumbnailListModel::focusOn(index);
}

void DirectoryViewAdapter::focusOnSelection() {
    ThumbnailListModel::focusOnSelection();
}

QList<int> DirectoryViewAdapter::selection() {
    return ThumbnailListModel::selection();
}

// The strip shows no path (ThumbnailStrip ignores it as well).
void DirectoryViewAdapter::setDirectoryPath(QString path) {
    Q_UNUSED(path)
}

void DirectoryViewAdapter::insertItem(int index) {
    ThumbnailListModel::insertItem(index);
}

void DirectoryViewAdapter::removeItem(int index) {
    ThumbnailListModel::removeItem(index);
}

void DirectoryViewAdapter::reloadItem(int index) {
    ThumbnailListModel::reloadItem(index);
}

void DirectoryViewAdapter::setDragHover(int index) {
    ThumbnailListModel::setDragHover(index);
}

void DirectoryViewAdapter::setDirCount(int count) {
    ThumbnailListModel::setDirCount(count);
}

void DirectoryViewAdapter::setVideoItems(const QList<int> &indices) {
    ThumbnailListModel::setVideoItems(indices);
}

void DirectoryViewAdapter::setItemVideo(int pos, bool isVideo) {
    ThumbnailListModel::setItemVideo(pos, isVideo);
}

void DirectoryViewAdapter::setImageSize(int pos, QSize size) {
    ThumbnailListModel::setSourceSize(pos, size);
}

void DirectoryViewAdapter::setImageSizes(const QList<QPair<int, QSize>> &sizes) {
    ThumbnailListModel::setSourceSizes(sizes);
}

bool DirectoryViewAdapter::imageSizesWanted() const {
    return ThumbnailListModel::imageSizesWanted();
}

bool DirectoryViewAdapter::hasThumbnail(int pos) const {
    return ThumbnailListModel::hasThumbnail(pos);
}

void DirectoryViewAdapter::setResolvedItemPath(int absoluteIndex, const QString &filePath) {
    emit itemPathResolved(absoluteIndex, filePath);
}
