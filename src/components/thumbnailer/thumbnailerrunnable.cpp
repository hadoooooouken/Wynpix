#include "thumbnailerrunnable.h"
#include "settings.h"
#include "thumbnailgeometry.h"
#include "utils/blendreader.h"
#include "utils/colormanager.h"
#include "utils/decodebudget.h"
#include "utils/djvureader.h"
#include "utils/fontpreview.h"
#include "utils/formatregistry.h"
#include "utils/hdrtonemapper.h"
#include "utils/imagelib.h"
#include "utils/winvideothumbnail.h"
#include <QDebug>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <limits>
#include <memory>
#include <utility>

#include <QColorSpace>

namespace {
constexpr QLatin1StringView kVideoCacheLabelPrefix("[v:");
constexpr QChar kVideoCacheLabelCappedFlag(u'c');
constexpr QChar kVideoCacheLabelSeparator(u';');
constexpr QLatin1StringView kVideoCacheLabelDurationPrefix("d:");
constexpr QChar kVideoCacheLabelSuffix(u']');

// Memory the thumbnail pool's full-size decodes hold at once. Readers that
// cannot scale on read (.hdr, .exr, PNG) decode the whole image for a
// thumbnail; unbounded, a folder of five 50 MP .exr images peaked at 9.3 GB.
// This much on 16 GiB of RAM, scaled to the machine.
constexpr qint64 FullDecodeBudgetAt16GiB = qint64{1024} * 1024 * 1024;
constexpr qint64 MaxFullDecodeBudgetBytes = 4 * FullDecodeBudgetAt16GiB;
static_assert(ThumbnailGeometry::kMaxAdaptiveCacheExtent ==
                  Settings::MaxThumbnailResolution,
              "Adaptive cache ceiling must match Settings::MaxThumbnailResolution");

DecodeBudget &fullDecodeBudget() {
  static DecodeBudget budget(
      scaledToInstalledMemory(FullDecodeBudgetAt16GiB, MaxFullDecodeBudgetBytes));
  return budget;
}

// The format QImage::smoothScaled() (Qt 6.12) converts a copy of the image to
// before scaling; nullopt when it scales the format as it is.
std::optional<QImage::Format> smoothScaleCopyFormat(QImage::Format format,
                                                    bool hasAlpha) {
  switch (format) {
  case QImage::Format_RGB32:
  case QImage::Format_ARGB32_Premultiplied:
  case QImage::Format_RGBX8888:
  case QImage::Format_RGBA8888_Premultiplied:
  case QImage::Format_RGBX64:
  case QImage::Format_RGBA64_Premultiplied:
  case QImage::Format_RGBX32FPx4:
  case QImage::Format_RGBA32FPx4_Premultiplied:
  case QImage::Format_CMYK8888:
    return std::nullopt;
  case QImage::Format_RGBA64:
  case QImage::Format_Grayscale16:
    return QImage::Format_RGBA64_Premultiplied;
  case QImage::Format_RGBX16FPx4:
    return QImage::Format_RGBX32FPx4;
  case QImage::Format_RGBA16FPx4:
  case QImage::Format_RGBA16FPx4_Premultiplied:
  case QImage::Format_RGBA32FPx4:
    return QImage::Format_RGBA32FPx4_Premultiplied;
  default:
    return hasAlpha ? QImage::Format_ARGB32_Premultiplied
                    : QImage::Format_RGB32;
  }
}

// Peak bytes of a full-size read that is then smooth-scaled: the decoded
// image and the copy the scaler converts it to. 0 when the reader cannot
// report the dimensions.
qint64 fullDecodePeakBytes(QImageReader &reader) {
  const std::optional<qint64> decoded = estimateDecodedBytes(reader);
  if (!decoded)
    return 0;
  const QImage::Format format = reader.imageFormat();
  // An unreported format is taken as 32-bit, converted to a 32-bit copy.
  if (format == QImage::Format_Invalid)
    return 2 * *decoded;
  const QPixelFormat pixelFormat = QImage::toPixelFormat(format);
  const std::optional<QImage::Format> copyFormat = smoothScaleCopyFormat(
      format, pixelFormat.alphaUsage() == QPixelFormat::UsesAlpha);
  if (!copyFormat)
    return *decoded;
  return *decoded + *decoded *
                        QImage::toPixelFormat(*copyFormat).bitsPerPixel() /
                        pixelFormat.bitsPerPixel();
}

[[nodiscard]] QImage toPremultipliedThumbnail(QImage image) {
  if (!image.hasAlphaChannel())
    return image;

  switch (image.format()) {
  case QImage::Format_ARGB32_Premultiplied:
  case QImage::Format_RGBA8888_Premultiplied:
    return image;
  case QImage::Format_RGBA8888:
    return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
  case QImage::Format_ARGB32:
  default:
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  }
}

[[nodiscard]] QImage scalePreview(const QImage &fullSize, QSize box) {
  const QSize scaledSize = ThumbnailGeometry::noUpscaleScaledSize(
      fullSize.size(), box, Qt::KeepAspectRatio);
  return (scaledSize == fullSize.size())
             ? fullSize
             : fullSize.scaled(scaledSize, Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
}
} // namespace

void ThumbnailTaskNotifier::reportCompletion(
    ThumbnailTaskCompletion completion) {
  emit taskCompleted(std::move(completion));
}

ThumbnailerRunnable::ThumbnailerRunnable(ThumbnailRequest request,
                                         ThumbnailTaskNotifier &notifier)
    : request(std::move(request)), notifier(notifier)
{
  completion.taskId = this->request.taskId;
  setAutoDelete(true);
}

ThumbnailerRunnable::~ThumbnailerRunnable() {
  notifier.reportCompletion(std::move(completion));
}

void ThumbnailerRunnable::run() {
  completion.result = generate(request);
  // The result reaches every view; it records the crop it was made for so
  // that a view of the other crop does not take it.
  if (completion.result.thumbnail)
    completion.result.thumbnail->setCropped(request.crop);
  completion.status = ThumbnailTaskCompletionStatus::Finished;
}

QString ThumbnailerRunnable::generateIdString(QString path, int size,
                                              bool crop) {
  QString queryStr = path + QString::number(size);
  if (crop)
    queryStr.append(QLatin1Char('s'));
  return QString::fromLatin1(
      QCryptographicHash::hash(queryStr.toUtf8(), QCryptographicHash::Md5)
          .toHex());
}

int ThumbnailerRunnable::effectiveVideoBucket(int desiredBucket,
                                              int extractedLongSide) noexcept {
  const int actualBucket =
      (extractedLongSide >= WinVideoThumbnail::kLargeBucketPx)
          ? WinVideoThumbnail::kLargeBucketPx
      : (extractedLongSide >= WinVideoThumbnail::kMediumBucketPx)
          ? WinVideoThumbnail::kMediumBucketPx
          : WinVideoThumbnail::kSmallBucketPx;
  return qMax(desiredBucket, actualBucket);
}

QString ThumbnailerRunnable::formatVideoCacheLabel(
    int bucket, bool capped, std::optional<qint64> durationMs) {
  QString label = QStringLiteral("[v:") + QString::number(bucket);
  if (capped)
    label.append(kVideoCacheLabelCappedFlag);
  if (durationMs.has_value() && *durationMs > 0) {
    label.append(kVideoCacheLabelSeparator);
    label.append(kVideoCacheLabelDurationPrefix);
    label.append(QString::number(*durationMs));
  }
  label.append(kVideoCacheLabelSuffix);
  return label;
}

std::optional<ThumbnailerRunnable::VideoCacheMeta>
ThumbnailerRunnable::parseVideoCacheLabel(QStringView label) {
  if (!label.startsWith(kVideoCacheLabelPrefix) ||
      !label.endsWith(kVideoCacheLabelSuffix)) {
    return std::nullopt;
  }
  const QStringView inner =
      label.mid(kVideoCacheLabelPrefix.size(),
                label.size() - kVideoCacheLabelPrefix.size() - 1);
  if (inner.isEmpty())
    return std::nullopt;

  const qsizetype sepIndex = inner.indexOf(kVideoCacheLabelSeparator);
  QStringView bucketPart = (sepIndex >= 0) ? inner.left(sepIndex) : inner;
  if (bucketPart.isEmpty())
    return std::nullopt;

  bool capped = false;
  if (bucketPart.endsWith(kVideoCacheLabelCappedFlag)) {
    capped = true;
    bucketPart.chop(1);
  }
  bool ok = false;
  const int bucket = bucketPart.toInt(&ok);
  if (!ok || bucket <= 0)
    return std::nullopt;

  std::optional<qint64> durationMs;
  if (sepIndex >= 0) {
    QStringView rest = inner.mid(sepIndex + 1);
    while (!rest.isEmpty()) {
      const qsizetype nextSep = rest.indexOf(kVideoCacheLabelSeparator);
      const QStringView token = (nextSep >= 0) ? rest.left(nextSep) : rest;
      if (token.startsWith(kVideoCacheLabelDurationPrefix)) {
        const QStringView valueView =
            token.mid(kVideoCacheLabelDurationPrefix.size());
        bool durationOk = false;
        const qint64 parsedDuration = valueView.toLongLong(&durationOk);
        if (!durationOk || parsedDuration <= 0)
          return std::nullopt;
        durationMs = parsedDuration;
      }
      if (nextSep < 0)
        break;
      rest = rest.mid(nextSep + 1);
    }
  }

  return VideoCacheMeta{
      .bucket = bucket, .capped = capped, .durationMs = durationMs};
}

bool ThumbnailerRunnable::isVideoCacheSufficient(const VideoCacheMeta &meta,
                                                 int desiredBucket) noexcept {
  return meta.capped || meta.bucket >= desiredBucket;
}

ThumbnailTaskResult
ThumbnailerRunnable::generate(const ThumbnailRequest &request) {
  if (request.decodeContext.isCancellationRequested())
    return {};

  const QString &path = request.path;
  const QString fileName = QFileInfo(path).fileName();
  const QSize targetSize = request.targetSize;
  const bool crop = request.crop;
  const int baseResolution = settings->thumbnailResolution();
  const bool autoResolution = settings->autoThumbnailResolution();
  const bool isVideo = FormatRegistry::isVideoFile(path);
  QString thumbnailId = generateIdString(path, baseResolution, false);
  std::unique_ptr<QImage> image;
  std::optional<ThumbnailCacheCandidate> cacheCandidate;
  std::optional<ThumbnailCache::AccessTouch> accessTouch;
  bool isPdf = false;

  ThumbnailCache *activeCache = request.cache;
  if (activeCache && settings->isPathExcludedFromCache(path)) {
    activeCache = nullptr;
  }

  std::optional<ThumbnailSourceStamp> sourceStamp = request.sourceStamp;
  if (activeCache && !sourceStamp)
    sourceStamp = ThumbnailSourceStamp::fromPath(path);

  if (!request.force && activeCache && sourceStamp) {
    ThumbnailCache::ReadResult cacheResult =
        activeCache->readThumbnail(thumbnailId, *sourceStamp);
    image = std::move(cacheResult.image);
    if (cacheResult.accessTouch) {
      cacheResult.accessTouch->generation = request.cacheGeneration;
      accessTouch = std::move(cacheResult.accessTouch);
    }
    if (image && !isVideo && cacheResult.requiresLinearColorSpace) {
      *image =
          image->convertedToColorSpace(QColorSpace(QColorSpace::SRgbLinear));
    }
    // std::nullopt (entry predates this check) is treated the same as true:
    // we don't know whether it was tone-map dependent, so assume the worst
    // and let it fall through to a fresh decode below.
    if (image && !isVideo && isToneMapCacheStale(cacheResult)) {
      image.reset();
      accessTouch.reset();
    }
  }

  if (request.decodeContext.isCancellationRequested())
    return {};

  std::optional<qint64> videoDurationMs;
  if (isVideo) {
    const int requestedLongSide = qMax(targetSize.width(), targetSize.height());
    const int effectiveLongSide =
        autoResolution ? requestedLongSide
                       : qMin(requestedLongSide, baseResolution);
    const int desiredBucket =
        WinVideoThumbnail::bucketForLongSide(effectiveLongSide);

    if (image && !request.cacheOnly) {
      const std::optional<VideoCacheMeta> meta =
          parseVideoCacheLabel(image->text(QStringLiteral("label")));
      if (!meta || !isVideoCacheSufficient(*meta, desiredBucket)) {
        image.reset();
        accessTouch.reset();
      } else {
        videoDurationMs = meta->durationMs;
      }
    } else if (image && request.cacheOnly) {
      if (const std::optional<VideoCacheMeta> meta =
              parseVideoCacheLabel(image->text(QStringLiteral("label")))) {
        videoDurationMs = meta->durationMs;
      }
    }

    if (!image && request.cacheOnly) {
      ThumbnailTaskResult missResult;
      missResult.cacheMiss = true;
      return missResult;
    }

    if (!image) {
      WinVideoThumbnail::ExtractionResult extracted =
          WinVideoThumbnail::extract(path, desiredBucket);
      if (request.decodeContext.isCancellationRequested())
        return {};
      if (extracted.image.isNull()) {
        ThumbnailTaskResult missing;
        missing.videoThumbnailMissing = true;
        return missing;
      }

      videoDurationMs = extracted.durationMs;
      const int extractedLongSide =
          qMax(extracted.image.width(), extracted.image.height());
      const int effectiveBucket =
          effectiveVideoBucket(desiredBucket, extractedLongSide);
      const bool capped = extractedLongSide < desiredBucket;
      const QString metaLabel =
          formatVideoCacheLabel(effectiveBucket, capped, videoDurationMs);
      // Leave originalWidth/originalHeight at 0 so bucket dimensions never
      // masquerade as the video's native resolution or block future upgrades.
      extracted.image.setText(QStringLiteral("originalWidth"),
                              QStringLiteral("0"));
      extracted.image.setText(QStringLiteral("originalHeight"),
                              QStringLiteral("0"));
      extracted.image.setText(QStringLiteral("label"), metaLabel);
      image = std::make_unique<QImage>(std::move(extracted.image));

      if (activeCache && sourceStamp &&
          !request.decodeContext.isCancellationRequested()) {
        constexpr bool requiresLinearColorSpace = false;
        constexpr bool toneMapDependent = false;
        cacheCandidate = ThumbnailCacheCandidate{
            *image, thumbnailId, *sourceStamp, requiresLinearColorSpace,
            request.cacheGeneration, toneMapDependent, false, 0, 0};
        activeCache->storeDecodedThumbnail(
            thumbnailId, *sourceStamp, *image, requiresLinearColorSpace,
            toneMapDependent, false, 0, 0);
      }
    }
  }

  std::optional<QSize> overrideDecodeBox;
  if (!isVideo && image && autoResolution && !request.cacheOnly) {
    const QSize storedOriginal(
        image->text(QStringLiteral("originalWidth")).toInt(),
        image->text(QStringLiteral("originalHeight")).toInt());
    const QSize orientedOriginal =
        (storedOriginal.isValid() && !storedOriginal.isEmpty())
            ? ThumbnailGeometry::sizeInThumbnailOrientation(image->size(),
                                                              storedOriginal)
            : QSize();
    const ThumbnailGeometry::CacheDecodePlan plan =
        ThumbnailGeometry::planCacheDecode(image->size(), orientedOriginal,
                                           targetSize, crop, baseResolution);
    if (!plan.cacheSufficient) {
      // Cached entry is smaller than this tile needs; re-decode at higher
      // resolution and upgrade the single cache entry in-place.
      image.reset();
      accessTouch.reset();
      overrideDecodeBox = plan.decodeBox;
    }
  }

  if (!image && request.cacheOnly) {
    ThumbnailTaskResult missResult;
    missResult.cacheMiss = true;
    return missResult;
  }

  if (!isVideo && !image) {
    DocumentInfo imgInfo(path);
    if (imgInfo.type() == DocumentType::NONE) {
      return {
          std::make_shared<Thumbnail>(fileName, QString(), targetSize, nullptr),
          std::nullopt};
    }
    const QString format = imgInfo.format();
    isPdf = format == QLatin1String("pdf");
    const QByteArray formatName = format.toLatin1();
    const int exifOrientation = imgInfo.exifOrientation();
    const bool transposed =
        ThumbnailGeometry::isExifOrientationTransposed(exifOrientation);
    const ThumbnailDecodeSpec spec{
        .overrideDecodeBox =
            overrideDecodeBox.has_value()
                ? std::optional<QSize>(ThumbnailGeometry::orientSize(
                      *overrideDecodeBox, transposed))
                : std::nullopt,
        .targetSize = targetSize,
        .crop = crop,
        .baseResolution = baseResolution,
        .autoResolution = autoResolution,
        .transposed = transposed,
    };
    std::pair<QImage, QSize> pair = createThumbnail(
        imgInfo.filePath(), formatName.constData(), spec,
        request.decodeContext);
    if (request.decodeContext.isCancellationRequested())
      return {};
    image = std::make_unique<QImage>(pair.first);
    QSize originalSize = pair.second;

    if (image && isPdf) {
      QImage opaqueImg(image->size(), QImage::Format_RGB32);
      opaqueImg.fill(Qt::white);
      QPainter painter(&opaqueImg);
      painter.drawImage(0, 0, *image);
      painter.end();
      *image = opaqueImg;
    }

    if (image) {
      image = ImageLib::exifRotated(std::move(image), exifOrientation);
    }

    // Tone-map HDR images to SDR before thumbnailing, mirroring the
    // logic in ImageStatic::loadGeneric(). Without this, raw PQ/HLG/
    // linear-float pixel values would be interpreted as SDR by the
    // thumbnail downscale and color manager, producing extremely dark
    // thumbnails.
    const bool sourceWasHdr = image && HdrToneMapper::isHdr(*image);
    if (sourceWasHdr) {
      const HdrToneMapParams params =
          settings ? settings->hdrToneMapParams() : HdrToneMapParams{.enabled = false};
      image = std::make_unique<QImage>(HdrToneMapper::toSdr(*image, params));
    }

    if (image) {
      // put in image info
      image->setText(QStringLiteral("originalWidth"), QString::number(originalSize.width()));
      image->setText(QStringLiteral("originalHeight"), QString::number(originalSize.height()));

      if (imgInfo.type() == ANIMATED)
        image->setText(QStringLiteral("label"), QStringLiteral(" [a]"));

      if (activeCache && sourceStamp &&
          !request.decodeContext.isCancellationRequested()) {
        if (originalSize.width() > baseResolution ||
            originalSize.height() > baseResolution) {
          // Always false at this point: the HDR branch above (sourceWasHdr)
          // unconditionally converts to Format_ARGB32/RGB32 before we get
          // here, so a linear float pixel format can never survive to this
          // check. Kept as an explicit constant - rather than the format
          // check that used to compute it - because it reads as "this is
          // known not to require it", not as a no-op left by accident. This
          // predates tone-mapping being applied at generation time; back
          // when HDR thumbnails were cached as raw linear data and
          // converted on read, the format check here was meaningful.
          constexpr bool requiresLinearColorSpace = false;

          // toneMapDependent records whether this cached thumbnail's
          // pixels depend on the current HDR tone-map settings - a
          // property of the persisted thumbnail, not of the decoded
          // source. sourceWasHdr answers a different question (was the
          // source HDR data that needed tone-mapping at all). In the
          // current pipeline every tone-mapped source yields a dependent
          // thumbnail and every non-HDR source does not, so the two
          // happen to coincide, but they are conceptually distinct.
          const std::optional<bool> toneMapDependent = sourceWasHdr;
          bool toneMapEnabled = false;
          int toneMapOperator = 0;
          int toneMapWhiteLevel = 0;
          if (sourceWasHdr) {
            toneMapEnabled = settings->hdrToneMappingEnabled();
            if (toneMapEnabled) {
              toneMapOperator = settings->hdrToneMappingOperator();
              toneMapWhiteLevel = settings->hdrTargetWhiteLevel();
            }
          }

          cacheCandidate = ThumbnailCacheCandidate{
              *image, thumbnailId, *sourceStamp,
              requiresLinearColorSpace, request.cacheGeneration,
              toneMapDependent, toneMapEnabled, toneMapOperator,
              toneMapWhiteLevel};
          activeCache->storeDecodedThumbnail(
              thumbnailId, *sourceStamp, *image,
              requiresLinearColorSpace, toneMapDependent,
              toneMapEnabled, toneMapOperator, toneMapWhiteLevel);
        }
      }
    }
  }

  if (!image) {
    return {
        std::make_shared<Thumbnail>(fileName, QStringLiteral("error"),
                                    targetSize, nullptr),
        std::nullopt};
  }
  if (request.decodeContext.isCancellationRequested())
    return {};

  // Preserve the unscaled video bucket frame dimensions so Thumbnail::sourceSize()
  // does not vary with targetSize and cause masonry layout feedback loops.
  const QSize unscaledVideoFrameSize = isVideo ? image->size() : QSize();

  // scale and crop to the requested target box; a cropped thumbnail is the
  // square of the box's shorter side. In manual mode, clamp to baseResolution.
  const QSize effectiveTarget =
      autoResolution
          ? targetSize
          : QSize(qMin(targetSize.width(), baseResolution),
                  qMin(targetSize.height(), baseResolution));
  const QSize outputBox = ThumbnailGeometry::outputBox(effectiveTarget, crop);
  Qt::AspectRatioMode ARMode = crop ? (Qt::KeepAspectRatioByExpanding) : (Qt::KeepAspectRatio);
  const QSize scaledSize =
      ThumbnailGeometry::noUpscaleScaledSize(image->size(), outputBox, ARMode);
  bool needsScaling = (image->size() != scaledSize);
  if (needsScaling) {
    QImage scaled = image->scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    for (const QString &key : image->textKeys()) {
      scaled.setText(key, image->text(key));
    }
    
    if (crop) {
      const QRect clip = ThumbnailGeometry::cropRect(scaled.size(), outputBox);

      QImage croppedVal = ImageLib::croppedRaw(&scaled, clip);
      if (!croppedVal.isNull()) {
        std::unique_ptr<QImage> cropped = std::make_unique<QImage>(croppedVal);
        for (const QString &key : image->textKeys()) {
          cropped->setText(key, image->text(key));
        }
        image = std::move(cropped);
      } else {
        // source too small to fill the crop box without
        // upscaling - keep it uncropped at native resolution instead
        image = std::make_unique<QImage>(scaled);
      }
    } else {
      image = std::make_unique<QImage>(scaled);
    }
  }


  if (image && isPdf && image->hasAlphaChannel()) {
    QImage opaqueImg(image->size(), QImage::Format_RGB32);
    opaqueImg.fill(Qt::white);
    QPainter painter(&opaqueImg);
    painter.drawImage(0, 0, *image);
    painter.end();
    *image = opaqueImg;
  }
  QImage colorManaged = ColorManager::applyColorManagement(*image);

  if (request.decodeContext.isCancellationRequested())
    return {};

  colorManaged = toPremultipliedThumbnail(std::move(colorManaged));

  QString label;
  if (colorManaged.width() == 0) {
    label = QStringLiteral("error");
  } else if (!isVideo) {
    // put info into Thumbnail object
    label = image->text(QStringLiteral("originalWidth")) + QLatin1Char('x') + image->text(QStringLiteral("originalHeight")) +
            image->text(QStringLiteral("label"));
  }
  auto thumbnail = std::make_shared<Thumbnail>(
      fileName, label, targetSize, colorManaged, unscaledVideoFrameSize);
  if (isVideo && videoDurationMs.has_value()) {
    thumbnail->setVideoDurationText(
        WinVideoThumbnail::formatDuration(*videoDurationMs));
  }
  return {
      std::move(thumbnail),
      std::move(cacheCandidate),
      std::move(accessTouch),
      false,
      false};
}

bool ThumbnailerRunnable::isToneMapCacheStale(
    const ThumbnailCache::ReadResult &cacheResult) {
  if (!cacheResult.toneMapDependent.has_value())
    return true;
  if (!*cacheResult.toneMapDependent)
    return false;

  const bool currentEnabled = settings->hdrToneMappingEnabled();
  if (cacheResult.toneMapEnabled != currentEnabled)
    return true;
  if (!currentEnabled)
    return false;

  return cacheResult.toneMapOperator != settings->hdrToneMappingOperator() ||
         cacheResult.toneMapWhiteLevel != settings->hdrTargetWhiteLevel();
}

std::pair<QImage, QSize>
ThumbnailerRunnable::createThumbnail(QString path, const char *format,
                                     const ThumbnailDecodeSpec &spec,
                                     const DecodeContext &context) {
  if (context.isCancellationRequested())
    return std::make_pair(QImage(), QSize());

  const auto resolveRawDecodeBox = [&spec](QSize rawOriginalSize) -> QSize {
    if (spec.overrideDecodeBox.has_value())
      return *spec.overrideDecodeBox;
    if (!spec.autoResolution)
      return QSize(spec.baseResolution, spec.baseResolution);
    const QSize orientedOriginal =
        ThumbnailGeometry::orientSize(rawOriginalSize, spec.transposed);
    const ThumbnailGeometry::CacheDecodePlan plan =
        ThumbnailGeometry::planCacheDecode(QSize(), orientedOriginal,
                                           spec.targetSize, spec.crop,
                                           spec.baseResolution);
    return ThumbnailGeometry::orientSize(plan.decodeBox, spec.transposed);
  };

  const bool isDjvu =
      format &&
      QString::compare(QString::fromLatin1(format), QStringLiteral("djvu"),
                       Qt::CaseInsensitive) == 0;
  if (isDjvu) {
    const QSize targetBox = resolveRawDecodeBox(QSize());
    const int maxEdge = qMax(targetBox.width(), targetBox.height());
    const int decodeEdge =
        maxEdge <= std::numeric_limits<int>::max() / 2 ? maxEdge * 2 : maxEdge;
    const DjvuDecodeLimits limits = DjvuDecodeLimits::fromMemoryLimitMiB(
        settings->memoryAllocationLimit(), decodeEdge);
    DjvuRenderResult rendered =
        DjvuReader::renderPage(path, 0, limits, context);
    if (rendered.image.isNull())
      return std::make_pair(QImage(), QSize());

    return std::make_pair(std::move(rendered.image), rendered.originalSize);
  }
  const bool isBlend =
      format &&
      QString::compare(QString::fromLatin1(format), QStringLiteral("blend"),
                       Qt::CaseInsensitive) == 0;
  if (isBlend) {
    QImage fullSize = BlendReader::readPreview(path, context);
    if (fullSize.isNull())
      return std::make_pair(QImage(), QSize());

    const QSize originalSize = fullSize.size();
    return std::make_pair(
        scalePreview(fullSize, resolveRawDecodeBox(originalSize)),
        originalSize);
  }

  const bool isFont =
      format &&
      QString::compare(QString::fromLatin1(format), QStringLiteral("font"),
                       Qt::CaseInsensitive) == 0;
  if (isFont) {
    QImage fullSize = FontPreview::render(path);
    if (fullSize.isNull())
      return std::make_pair(QImage(), QSize());

    const QSize originalSize = fullSize.size();
    return std::make_pair(
        scalePreview(fullSize, resolveRawDecodeBox(originalSize)),
        originalSize);
  }

  bool isIco = (format && QString::compare(QString::fromLatin1(format), QStringLiteral("ico"), Qt::CaseInsensitive) == 0);
  if (isIco) {
    QImage fullSize = ImageLib::loadICO(path);
    if (!fullSize.isNull()) {
      const QSize originalSize = fullSize.size();
      return std::make_pair(
          scalePreview(fullSize, resolveRawDecodeBox(originalSize)),
          originalSize);
    }
  }

  auto reader = std::make_unique<QImageReader>(path, format);
  reader->setAllocationLimit(settings->memoryAllocationLimit());

  const QSize readerSize = reader->supportsOption(QImageIOHandler::Size)
                               ? reader->size()
                               : QSize();
  const QSize targetBox = resolveRawDecodeBox(readerSize);
  const int maxEdge = qMax(targetBox.width(), targetBox.height());

  // Only multi-resolution formats should choose a frame by thumbnail size.
  // Multipage documents such as TIFF and CBZ must use page 0 as their cover.
  const bool isDds =
      format &&
      QString::compare(QString::fromLatin1(format), QStringLiteral("dds"),
                       Qt::CaseInsensitive) == 0;
  const bool selectBestResolution = isIco || isDds;
  int bestIndex = 0;
  int imageCount = reader->imageCount();
  if (selectBestResolution && imageCount > 1) {
    int bestDiff = 999999;
    for (int i = 0; i < imageCount; ++i) {
      if (reader->jumpToImage(i)) {
        QSize frameSize = reader->size();
        if (frameSize.isValid()) {
          int diff = qAbs(frameSize.width() - maxEdge);
          if (diff < bestDiff) {
            bestDiff = diff;
            bestIndex = i;
          }
        }
      }
    }
    reader->jumpToImage(bestIndex);
  }

  QImage result;
  QSize originalSize;
  bool indexed = (reader->imageFormat() == QImage::Format_Indexed8);
  bool manualResize = indexed || !reader->supportsOption(QImageIOHandler::Size);
  // Held from before a full-size read until the thumbnail is made from it.
  std::optional<DecodeBudget::Reservation> fullDecode;
  const auto reserveFullDecode = [&] {
    fullDecode =
        fullDecodeBudget().reserve(fullDecodePeakBytes(*reader), context);
    return fullDecode.has_value();
  };
  if ((manualResize || !reader->supportsOption(QImageIOHandler::ScaledSize)) &&
      !reserveFullDecode())
    return std::make_pair(QImage(), QSize());
  if (!manualResize) { // resize during read via QImageReader (faster)
    QSize scaledSize = ThumbnailGeometry::noUpscaleScaledSize(
        reader->size(), targetBox, Qt::KeepAspectRatio);
    if (scaledSize != reader->size())
      reader->setScaledSize(scaledSize);
    originalSize = reader->size();
    if (!reader->read(&result)) {
      // If read() returns false there's no guarantee that size conversion
      // worked properly. So we fallback to manual. Se far I've seen this happen
      // only on some weird (corrupted?) jpeg saved from camera
      manualResize = true;
      result = QImage();
      // Force reset reader because it is really finicky
      // and can fail on the second read attempt (yeah wtf)
      reader->setFileName("");
      reader = std::make_unique<QImageReader>(path, format);
      reader->setAllocationLimit(settings->memoryAllocationLimit());
      if (selectBestResolution && imageCount > 1) {
        reader->jumpToImage(bestIndex);
      }
      if (!fullDecode && !reserveFullDecode())
        return std::make_pair(QImage(), QSize());
    }
  }
  if (manualResize) { // manual resize & crop. slower but should just work
    QImage fullSize;
    reader->read(&fullSize);
    if (indexed) {
      auto newFmt = QImage::Format_RGB32;
      if (fullSize.hasAlphaChannel())
        newFmt = QImage::Format_ARGB32;
      QImage tmp = fullSize.convertToFormat(newFmt);
      fullSize = tmp;
    }
    originalSize = fullSize.size();
    result = scalePreview(fullSize, resolveRawDecodeBox(originalSize));
  }
  // force reader to close file so it can be deleted later
  reader->setFileName("");
  return std::make_pair(result, originalSize);
}
