#include "pagethumbnailimageprovider.h"

#include "pagethumbnailcache.h"

#include <QStringView>

PageThumbnailImageProvider::PageThumbnailImageProvider(
    std::shared_ptr<PageThumbnailCache> cache)
    : QQuickImageProvider(QQuickImageProvider::Image),
      mCache(std::move(cache))
{
}

QImage PageThumbnailImageProvider::requestImage(const QString &id, QSize *size,
                                                const QSize & /*requestedSize*/)
{
    if (!mCache) {
        if (size)
            *size = QSize();
        return {};
    }

    const QStringView view(id);
    const qsizetype firstSlash = view.indexOf(u'/');
    if (firstSlash <= 0) {
        if (size)
            *size = QSize();
        return {};
    }

    const qsizetype secondSlash = view.indexOf(u'/', firstSlash + 1);
    const QStringView genView = view.left(firstSlash);
    const QStringView pageView = (secondSlash > firstSlash)
        ? view.mid(firstSlash + 1, secondSlash - firstSlash - 1)
        : view.mid(firstSlash + 1);

    bool okGen = false;
    bool okPage = false;
    const quint64 generation = genView.toULongLong(&okGen);
    const int pageIndex = pageView.toInt(&okPage);
    if (!okGen || !okPage || generation == 0 || pageIndex < 0) {
        if (size)
            *size = QSize();
        return {};
    }

    QImage image = mCache->lookup(generation, pageIndex);
    if (image.isNull()) {
        if (size)
            *size = QSize();
        return {};
    }

    if (size)
        *size = image.size();
    return image;
}
