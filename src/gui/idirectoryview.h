#pragma once

#include <QtPlugin>
#include <QList>
#include <QSize>
#include <QUrl>
#include <algorithm>
#include <memory>

#include <QDropEvent>

#include "gui/thumbnailitemrequest.h"

class Thumbnail;
class QString;

class IDirectoryView {
public:
    virtual ~IDirectoryView() {}

    virtual void populate(int totalCount, int dirCount = 0, const QList<QSize> &knownSizes = {}) = 0;
    virtual void setThumbnail(int pos, std::shared_ptr<Thumbnail> thumb) = 0;
    virtual void setThumbnailPending(int pos, bool pending) {
        Q_UNUSED(pos)
        Q_UNUSED(pending)
    }
    // targetSize is the target box of the failed request.
    virtual void setThumbnailUnavailable(int pos, QSize targetSize) = 0;
    // Clears a pending cache-only request without marking the item unavailable.
    virtual void clearThumbnailRequest(int pos, QSize targetSize) {
        Q_UNUSED(pos)
        Q_UNUSED(targetSize)
    }
    virtual void select(QList<int>) = 0;
    virtual void select(int) = 0;
    virtual void focusOn(int) = 0;
    virtual void focusOnSelection() = 0;
    virtual QList<int> selection() = 0;
    virtual void setDirectoryPath(QString path) = 0;
    virtual void insertItem(int index) = 0;
    virtual void removeItem(int index) = 0;
    virtual void removeItems(const QList<int> &indices) {
        QList<int> sorted = indices;
        std::sort(sorted.begin(), sorted.end(), std::greater<int>());
        sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
        for (const int index : std::as_const(sorted))
            removeItem(index);
    }
    virtual void reloadItem(int index) = 0;
    virtual void setDragHover(int index) = 0;
    virtual void setDirCount(int count) { Q_UNUSED(count) }
    virtual void setVideoItems(const QList<int> &indices) { Q_UNUSED(indices) }
    virtual void setItemVideo(int pos, bool isVideo) {
        Q_UNUSED(pos)
        Q_UNUSED(isVideo)
    }
    // The size of the image at pos, read from its file. A view that lays
    // images out by their proportions uses it.
    virtual void setImageSize(int pos, QSize size) {
        Q_UNUSED(pos)
        Q_UNUSED(size)
    }
    virtual void setImageSizes(const QList<QPair<int, QSize>> &sizes) {
        for (const auto &pair : sizes)
            setImageSize(pair.first, pair.second);
    }
    // Whether the view lays images out by their proportions, and so wants
    // setImageSize() for every image; reading them costs file accesses.
    [[nodiscard]] virtual bool imageSizesWanted() const { return false; }
    [[nodiscard]] virtual bool hasThumbnail(int pos) const { Q_UNUSED(pos); return false; }

//signals
    virtual void itemActivated(int) = 0;
    // Requested items with per-item target boxes in device pixels, crop, force.
    virtual void thumbnailsRequested(QList<ThumbnailItemRequest>, bool, bool) = 0;
    // Cache-only requests for transient scroll frames (must not decode sources).
    virtual void cachedThumbnailsRequested(QList<ThumbnailItemRequest>, bool) {}
    // Pending items that left the view's preload range and are no longer needed.
    virtual void thumbnailsCancelled(QList<ThumbnailItemRequest>) {}
    virtual void draggedOut() = 0;
    virtual void draggedOver(int) = 0;
    virtual void droppedInto(QList<QUrl>, QObject*, int, Qt::DropAction) = 0;
    virtual void backRequested() = 0;
    virtual void forwardRequested() = 0;
    virtual void openSelectedRequested() {}
};

Q_DECLARE_INTERFACE(IDirectoryView, "IDirectoryView")
