/*
    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#include "7z_p.h"
#include "sevenzipreader_p.h"

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QVector>

#include <limits>
#include <utility>

namespace
{

constexpr qint64 kMaximumImageDimension = 300'000;
constexpr quint64 kMaximumSourcePixels = 128ULL * 1024ULL * 1024ULL;
constexpr quint64 kMaximumDecodedImageBytes = 512ULL * WynpixSevenZipInternal::kBytesPerMebibyte;

bool checkedMultiply(quint64 lhs, quint64 rhs, quint64 &result)
{
    if (rhs != 0 && lhs > std::numeric_limits<quint64>::max() / rhs) {
        return false;
    }
    result = lhs * rhs;
    return true;
}

bool isSourceImageSizeAllowed(const QSize &size)
{
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0
        || size.width() > kMaximumImageDimension || size.height() > kMaximumImageDimension) {
        return false;
    }

    quint64 pixelCount = 0;
    return checkedMultiply(static_cast<quint64>(size.width()), static_cast<quint64>(size.height()), pixelCount)
        && pixelCount <= kMaximumSourcePixels;
}

bool isDecodedImageAllowed(const QImage &image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0
        || image.width() > kMaximumImageDimension || image.height() > kMaximumImageDimension) {
        return false;
    }

    const qsizetype bytes = image.sizeInBytes();
    return bytes > 0 && static_cast<quint64>(bytes) <= kMaximumDecodedImageBytes;
}

} // namespace

class SevenZipHandlerPrivate
{
public:
    bool ensureIndex(QIODevice *device) const
    {
        if (indexAttempted) {
            return !pages.isEmpty();
        }
        if (!device || !device->isOpen() || !device->isReadable() || device->isSequential()) {
            return false;
        }

        const qint64 originalPosition = device->pos();
        const qint64 archiveSize = device->size();
        if (originalPosition < 0 || archiveSize <= 0 || !device->seek(0)) {
            return false;
        }
        indexAttempted = true;

        const auto restoreDevicePosition = [&]() {
            return device->seek(originalPosition);
        };

        if (!sevenZipReader.initialize(device, static_cast<quint64>(archiveSize))) {
            restoreDevicePosition();
            return false;
        }

        if (!sevenZipReader.collectImagePages(pages)) {
            restoreDevicePosition();
            return false;
        }
        if (currentPage >= pages.size()) {
            currentPage = 0;
        }
        if (!restoreDevicePosition()) {
            pages.clear();
            return false;
        }
        return !pages.isEmpty();
    }

    bool loadCurrentPage(QIODevice *device) const
    {
        if (!ensureIndex(device) || currentPage < 0 || currentPage >= pages.size()) {
            return false;
        }
        if (cachedPage == currentPage && !pageData.isEmpty()) {
            return true;
        }

        const WynpixSevenZipInternal::SevenZipPageEntry &page = pages.at(currentPage);
        QByteArray extracted;
        if (!sevenZipReader.extractEntry(page.index, page.uncompressedSize, extracted)) {
            clearPageCache();
            return false;
        }

        pageData = std::move(extracted);
        cachedPage = currentPage;
        return true;
    }

    QSize currentPageSize(QIODevice *device) const
    {
        if (!loadCurrentPage(device)) {
            return {};
        }

        QBuffer buffer(&pageData);
        if (!buffer.open(QIODevice::ReadOnly)) {
            return {};
        }

        QImageReader reader(&buffer, pages.at(currentPage).format);
        reader.setAutoDetectImageFormat(false);
        reader.setDecideFormatFromContent(false);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        return isSourceImageSizeAllowed(size) ? size : QSize();
    }

    void clearPageCache() const
    {
        pageData.clear();
        pageData.squeeze();
        cachedPage = -1;
    }

    mutable bool indexAttempted = false;
    mutable WynpixSevenZipInternal::SevenZipReader sevenZipReader;
    mutable QVector<WynpixSevenZipInternal::SevenZipPageEntry> pages;
    mutable int currentPage = 0;
    mutable QByteArray pageData;
    mutable int cachedPage = -1;
    QSize scaledSize;
    QRect scaledClipRect;
};

SevenZipHandler::SevenZipHandler()
    : d(std::make_unique<SevenZipHandlerPrivate>())
{
}

SevenZipHandler::~SevenZipHandler() = default;

bool SevenZipHandler::canRead() const
{
    if (!d->ensureIndex(device())) {
        return false;
    }
    const QByteArray requestedFormat = format().toLower();
    setFormat(requestedFormat == "7z" ? QByteArrayLiteral("7z") : QByteArrayLiteral("cb7"));
    return true;
}

bool SevenZipHandler::read(QImage *image)
{
    if (!image || !d->loadCurrentPage(device())) {
        return false;
    }

    QBuffer buffer(&d->pageData);
    if (!buffer.open(QIODevice::ReadOnly)) {
        return false;
    }

    QImageReader reader(&buffer, d->pages.at(d->currentPage).format);
    reader.setAutoDetectImageFormat(false);
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(true);

    const QSize sourceSize = reader.size();
    if (!isSourceImageSizeAllowed(sourceSize)) {
        d->clearPageCache();
        return false;
    }

    if (d->scaledSize.isValid() && !d->scaledSize.isEmpty()) {
        reader.setScaledSize(d->scaledSize);
    }
    if (d->scaledClipRect.isValid() && !d->scaledClipRect.isEmpty()) {
        reader.setScaledClipRect(d->scaledClipRect);
    }

    QImage decoded;
    const bool success = reader.read(&decoded) && isDecodedImageAllowed(decoded);
    d->clearPageCache();
    if (!success) {
        return false;
    }

    *image = std::move(decoded);
    return true;
}

int SevenZipHandler::imageCount() const
{
    return d->ensureIndex(device()) ? d->pages.size() : 0;
}

int SevenZipHandler::currentImageNumber() const
{
    return d->ensureIndex(device()) ? d->currentPage : 0;
}

bool SevenZipHandler::jumpToImage(int imageNumber)
{
    if (!d->ensureIndex(device()) || imageNumber < 0 || imageNumber >= d->pages.size()) {
        return false;
    }

    if (d->currentPage != imageNumber) {
        d->currentPage = imageNumber;
        d->clearPageCache();
    }
    return true;
}

bool SevenZipHandler::jumpToNextImage()
{
    return jumpToImage(currentImageNumber() + 1);
}

bool SevenZipHandler::supportsOption(ImageOption option) const
{
    return option == Size || option == ScaledSize || option == ScaledClipRect;
}

QVariant SevenZipHandler::option(ImageOption option) const
{
    switch (option) {
    case Size: {
        const QSize size = d->currentPageSize(device());
        return size.isValid() ? QVariant::fromValue(size) : QVariant();
    }
    case ScaledSize:
        return QVariant::fromValue(d->scaledSize);
    case ScaledClipRect:
        return QVariant::fromValue(d->scaledClipRect);
    default:
        return {};
    }
}

void SevenZipHandler::setOption(ImageOption option, const QVariant &value)
{
    if (option == ScaledSize) {
        d->scaledSize = value.toSize();
    } else if (option == ScaledClipRect) {
        d->scaledClipRect = value.toRect();
    }
}

QImageIOPlugin::Capabilities SevenZipPlugin::capabilities(QIODevice *, const QByteArray &format) const
{
    if (format.compare("7z", Qt::CaseInsensitive) == 0
        || format.compare("cb7", Qt::CaseInsensitive) == 0) {
        return Capabilities(CanRead);
    }
    return {};
}

QImageIOHandler *SevenZipPlugin::create(QIODevice *device, const QByteArray &format) const
{
    auto *handler = new SevenZipHandler;
    handler->setDevice(device);
    handler->setFormat(format.isEmpty() ? QByteArrayLiteral("cb7") : format);
    return handler;
}

#include "moc_7z_p.cpp"
