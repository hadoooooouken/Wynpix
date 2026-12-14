#pragma once

#include <QQuickImageProvider>
#include <memory>

class PageThumbnailCache;

// Serves decoded page overview thumbnails from PageThumbnailCache via
// image://pagegrid/{generation}/{pageIndex}/{revision}.
// Thread-safe: requestImage() runs on Qt Quick's pixmap loader thread.
class PageThumbnailImageProvider final : public QQuickImageProvider {
public:
    explicit PageThumbnailImageProvider(std::shared_ptr<PageThumbnailCache> cache);

    QImage requestImage(const QString &id, QSize *size,
                        const QSize &requestedSize) override;

private:
    std::shared_ptr<PageThumbnailCache> mCache;
};
