#include "pagethumbnailcontroller.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QRunnable>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "3rdparty/kimageformats/archivepageutils_p.h"
#include "3rdparty/kimageformats/sevenzipreader_p.h"
#include "3rdparty/kimageformats/unrarreader_p.h"
#include "pagethumbnailcache.h"
#include "utils/djvureader.h"
#include "utils/hdrtonemapper.h"
#include "utils/pdfmutex.h"

namespace {

constexpr qint64 kMaximumImageDimension = 300'000;
constexpr quint64 kMaximumSourcePixels = 128ULL * 1024ULL * 1024ULL;
constexpr int kMaxTaskPriority = 1000;
constexpr int kCleanupTaskPriority = kMaxTaskPriority + 1;
constexpr int kDistancePriorityStep = 10;
constexpr int kPoolExpiryTimeoutMs = 15'000;
constexpr double kDefaultAspectRatio = 1.0;

struct DecodedThumbnail {
    QImage image;
    double aspectRatio = kDefaultAspectRatio;
    bool ok = false;
};

bool isSourceSizeAllowed(const QSize &size) noexcept
{
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0
        || size.width() > kMaximumImageDimension
        || size.height() > kMaximumImageDimension) {
        return false;
    }
    const quint64 pixels = static_cast<quint64>(size.width()) * static_cast<quint64>(size.height());
    return pixels <= kMaximumSourcePixels;
}

double computeAspectRatio(const QImage &image) noexcept
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return kDefaultAspectRatio;
    return static_cast<double>(image.width()) / static_cast<double>(image.height());
}

QImage finalizeThumbnailImage(QImage image, int maxEdge)
{
    if (image.isNull())
        return {};

    if (HdrToneMapper::isHdr(image)) {
        image = HdrToneMapper::toSdr(image, HdrToneMapParams{.enabled = true});
    }

    if (image.width() > maxEdge || image.height() > maxEdge) {
        QSize target = image.size();
        target.scale(maxEdge, maxEdge, Qt::KeepAspectRatio);
        image = image.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    if (image.format() != QImage::Format_RGB32
        && image.format() != QImage::Format_ARGB32_Premultiplied) {
        image = image.convertToFormat(
            image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                    : QImage::Format_RGB32);
    }

    return image;
}

DecodedThumbnail decodeThumbnailFromBuffer(const QByteArray &bytes,
                                           const QByteArray &format,
                                           int maxEdge,
                                           int allocationLimitMb)
{
    if (bytes.isEmpty() || format.isEmpty())
        return {};

    QBuffer buffer(const_cast<QByteArray *>(&bytes));
    if (!buffer.open(QIODevice::ReadOnly))
        return {};

    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(true);
    reader.setAllocationLimit(allocationLimitMb);

    const QSize sourceSize = reader.size();
    bool requestedScaled = false;
    if (sourceSize.isValid() && !sourceSize.isEmpty()) {
        if (!isSourceSizeAllowed(sourceSize))
            return {};
        if (reader.supportsOption(QImageIOHandler::ScaledSize)
            && (sourceSize.width() > maxEdge || sourceSize.height() > maxEdge)) {
            QSize scaled = sourceSize;
            scaled.scale(maxEdge, maxEdge, Qt::KeepAspectRatio);
            if (scaled.isValid() && !scaled.isEmpty() && scaled != sourceSize) {
                reader.setScaledSize(scaled);
                requestedScaled = true;
            }
        }
    }

    QImage decoded;
    bool readOk = reader.read(&decoded);
    if (!readOk && requestedScaled) {
        buffer.seek(0);
        QImageReader fallbackReader(&buffer, format);
        fallbackReader.setAutoDetectImageFormat(false);
        fallbackReader.setDecideFormatFromContent(false);
        fallbackReader.setAutoTransform(true);
        fallbackReader.setAllocationLimit(allocationLimitMb);
        readOk = fallbackReader.read(&decoded);
    }

    if (!readOk || decoded.isNull())
        return {};

    decoded = finalizeThumbnailImage(std::move(decoded), maxEdge);
    if (decoded.isNull())
        return {};

    const double aspect = computeAspectRatio(decoded);
    return {std::move(decoded), aspect, true};
}

DecodedThumbnail renderPdfPageThumbnail(QPdfDocument &doc, int pageIndex, int maxEdge)
{
    QImage rendered;
    {
        const std::lock_guard pdfLock(WynpixPdf::documentMutex());
        if (pageIndex < 0 || pageIndex >= doc.pageCount())
            return {};

        const QSizeF ptSize = doc.pagePointSize(pageIndex);
        if (!ptSize.isValid() || ptSize.isEmpty())
            return {};

        QSizeF scaled = ptSize;
        scaled.scale(static_cast<qreal>(maxEdge), static_cast<qreal>(maxEdge), Qt::KeepAspectRatio);
        const QSize pixelSize(std::max(1, qRound(scaled.width())),
                              std::max(1, qRound(scaled.height())));

        rendered = doc.render(pageIndex, pixelSize);
    }

    if (rendered.isNull())
        return {};

    QImage opaque(rendered.size(), QImage::Format_RGB32);
    opaque.fill(Qt::white);
    QPainter painter(&opaque);
    painter.drawImage(0, 0, rendered);
    painter.end();

    const double aspect = computeAspectRatio(opaque);
    return {std::move(opaque), aspect, true};
}

bool isZipFormat(const QString &format)
{
    return format == QLatin1String("zip") || format == QLatin1String("cbz");
}

bool isPdfFormat(const QString &format)
{
    return format == QLatin1String("pdf") || format == QLatin1String("ai");
}

bool isDjvuFormat(const QString &format)
{
    return format == QLatin1String("djvu") || format == QLatin1String("djv");
}

bool isSequentialFormat(const QString &format)
{
    return format == QLatin1String("rar") || format == QLatin1String("cbr")
        || format == QLatin1String("7z") || format == QLatin1String("cb7");
}

} // namespace

PageThumbnailController::WorkerReader::~WorkerReader()
{
    reset();
}

void PageThumbnailController::WorkerReader::reset(QThreadPool *pdfCleanupPool)
{
    if (zipReader) {
        zipReader->close();
        zipReader.reset();
    }
    zipFile.reset();
    zipContext = {};
    zipFailed = false;

    if (pdfDoc) {
        if (pdfCleanupPool) {
            auto docToClose = std::shared_ptr<QPdfDocument>(std::move(pdfDoc));
            pdfCleanupPool->start(
                QRunnable::create([docToClose = std::move(docToClose)]() mutable {
                    const std::lock_guard pdfLock(WynpixPdf::documentMutex());
                    docToClose->close();
                    docToClose.reset();
                }),
                kCleanupTaskPriority);
        } else {
            const std::lock_guard pdfLock(WynpixPdf::documentMutex());
            pdfDoc->close();
            pdfDoc.reset();
        }
    }
    pdfFailed = false;

    imageReader.reset();
}

PageThumbnailController::SessionReaderPool::SessionReaderPool(QThreadPool *pdfCleanupPool)
    : mPdfCleanupPool(pdfCleanupPool)
{
}

PageThumbnailController::SessionReaderPool::~SessionReaderPool()
{
    closeIdle();
}

std::unique_ptr<PageThumbnailController::WorkerReader>
PageThumbnailController::SessionReaderPool::acquire()
{
    std::lock_guard lock(mMutex);
    if (!mClosed && !mIdle.empty()) {
        auto reader = std::move(mIdle.back());
        mIdle.pop_back();
        return reader;
    }
    return std::make_unique<WorkerReader>();
}

void PageThumbnailController::SessionReaderPool::release(
    std::unique_ptr<WorkerReader> reader, bool cancelled)
{
    if (!reader)
        return;

    if (cancelled) {
        // Already running on a worker thread: reset directly without re-queuing.
        reader->reset();
        return;
    }

    {
        std::lock_guard lock(mMutex);
        if (!mClosed) {
            mIdle.push_back(std::move(reader));
            return;
        }
    }
    reader->reset();
}

void PageThumbnailController::SessionReaderPool::closeIdle()
{
    std::vector<std::unique_ptr<WorkerReader>> toClose;
    {
        std::lock_guard lock(mMutex);
        mClosed = true;
        toClose.swap(mIdle);
    }
    for (auto &reader : toClose) {
        if (reader)
            reader->reset(mPdfCleanupPool);
    }
}

void PageThumbnailController::SessionReaderPool::reopen()
{
    std::lock_guard lock(mMutex);
    mClosed = false;
}

PageThumbnailController::PageThumbnailController(
    std::shared_ptr<PageThumbnailCache> cache,
    int memoryAllocationLimitMb,
    QObject *parent)
    : PageGridBackend(parent),
      mCache(std::move(cache)),
      mMemoryAllocationLimitMb(memoryAllocationLimitMb)
{
    const int threads = std::clamp(QThread::idealThreadCount(), kMinPoolThreads, kMaxPoolThreads);
    mRandomAccessPool.setMaxThreadCount(threads);
    mRandomAccessPool.setExpiryTimeout(kPoolExpiryTimeoutMs);
    mPdfPool.setMaxThreadCount(1);
    mPdfPool.setExpiryTimeout(kPoolExpiryTimeoutMs);
    mSequentialPool.setMaxThreadCount(1);
    mSequentialPool.setExpiryTimeout(kPoolExpiryTimeoutMs);
}

PageThumbnailController::~PageThumbnailController()
{
    stopActiveWorkers();
    mRandomAccessPool.waitForDone();
    mSequentialPool.waitForDone();
    mSessionReaders.reset();
    mPdfPool.waitForDone();
}

void PageThumbnailController::setMemoryAllocationLimitMb(int limitMb)
{
    mMemoryAllocationLimitMb = limitMb;
}

void PageThumbnailController::openDocument(quint64 generation, const PageDocumentSpec &spec)
{
    stopActiveWorkers();
    ++mSequentialRunId;

    if (mCache && mGeneration != 0 && mGeneration != generation)
        mCache->clearGeneration(mGeneration);

    mGeneration = generation;
    mSpec = spec;
    mSpec.format = mSpec.format.toLower();
    mSequentialRunning = false;
    mSequentialCompleted = false;
    mSessionCancel = std::make_shared<std::atomic_bool>(false);
    mStopSource = std::make_shared<std::stop_source>();

    if (mSpec.pageCount <= 0 || mSpec.filePath.isEmpty()) {
        mStrategy = Strategy::None;
        mStates.clear();
        mSharedZipIndex.reset();
        mSessionReaders.reset();
        return;
    }

    mStates.assign(mSpec.pageCount, PageState::Pending);
    if (isSequentialFormat(mSpec.format)) {
        mStrategy = Strategy::Sequential;
        mSharedZipIndex.reset();
        mSessionReaders.reset();
    } else {
        mStrategy = Strategy::RandomAccess;
        mSharedZipIndex = isZipFormat(mSpec.format)
            ? std::make_shared<SharedZipIndex>()
            : nullptr;
        mSessionReaders = std::make_shared<SessionReaderPool>(&mPdfPool);
    }
}

void PageThumbnailController::requestVisibleRange(quint64 generation, int first, int last)
{
    if (generation == 0 || generation != mGeneration || mSpec.pageCount <= 0)
        return;

    const int maxIndex = mSpec.pageCount - 1;
    const int clampedFirst = std::clamp(first, 0, maxIndex);
    const int clampedLast = std::clamp(std::max(clampedFirst, last), 0, maxIndex);
    const int windowFirst = std::max(0, clampedFirst - kViewportPadding);
    const int windowLast = std::min(maxIndex, clampedLast + kViewportPadding);

    if (mStrategy == Strategy::Sequential) {
        bool anyEvicted = false;
        for (int idx = windowFirst; idx <= windowLast; ++idx) {
            if (mStates[idx] == PageState::Ready && mCache && !mCache->contains(mGeneration, idx)) {
                mStates[idx] = PageState::Pending;
                anyEvicted = true;
            }
        }
        if (anyEvicted && mSequentialCompleted)
            mSequentialCompleted = false;

        if (!mSequentialRunning && !mSequentialCompleted)
            startSequentialPass();
        return;
    }

    if (mStrategy != Strategy::RandomAccess)
        return;

    // Drop distant unstarted tasks outside the active window.
    for (auto it = mQueuedTasks.begin(); it != mQueuedTasks.end();) {
        const int pageIdx = it.key();
        if (pageIdx < windowFirst || pageIdx > windowLast) {
            if (it.value())
                it.value()->store(true, std::memory_order_release);
            if (pageIdx >= 0 && pageIdx < mStates.size() && mStates[pageIdx] == PageState::Queued)
                mStates[pageIdx] = PageState::Pending;
            it = mQueuedTasks.erase(it);
        } else {
            ++it;
        }
    }

    QVector<int> missing;
    missing.reserve(windowLast - windowFirst + 1);
    QVector<PageThumbnailUpdate> cacheHits;

    for (int idx = windowFirst; idx <= windowLast; ++idx) {
        if (mStates[idx] == PageState::Ready) {
            if (mCache && mCache->contains(mGeneration, idx))
                continue;
            // Evicted from LRU RAM cache: re-decode on return to viewport.
            mStates[idx] = PageState::Pending;
        }
        if (mStates[idx] == PageState::Failed || mStates[idx] == PageState::Queued)
            continue;
        if (mCache) {
            const QImage cached = mCache->lookup(mGeneration, idx);
            if (!cached.isNull()) {
                mStates[idx] = PageState::Ready;
                cacheHits.push_back({idx, computeAspectRatio(cached), true});
                continue;
            }
        }
        missing.push_back(idx);
    }

    if (!cacheHits.isEmpty())
        emit batchReady(mGeneration, cacheHits);

    if (missing.isEmpty())
        return;

    const int center = (clampedFirst + clampedLast) / 2;
    const auto distanceToRange = [clampedFirst, clampedLast](int idx) {
        if (idx < clampedFirst)
            return clampedFirst - idx;
        if (idx > clampedLast)
            return idx - clampedLast;
        return 0;
    };

    std::sort(missing.begin(), missing.end(), [&](int a, int b) {
        const int da = distanceToRange(a);
        const int db = distanceToRange(b);
        if (da != db)
            return da < db;
        return std::abs(a - center) < std::abs(b - center);
    });

    const bool usePdfPool = isPdfFormat(mSpec.format);
    QThreadPool &targetPool = usePdfPool ? mPdfPool : mRandomAccessPool;

    for (const int pageIdx : std::as_const(missing)) {
        auto taskCancel = std::make_shared<std::atomic_bool>(false);
        mQueuedTasks.insert(pageIdx, taskCancel);
        mStates[pageIdx] = PageState::Queued;

        const int dist = distanceToRange(pageIdx);
        const int priority = std::max(
            0, kMaxTaskPriority - dist * kDistancePriorityStep - std::abs(pageIdx - center));

        const quint64 taskGen = mGeneration;
        const PageDocumentSpec spec = mSpec;
        const std::shared_ptr<PageThumbnailCache> cache = mCache;
        const std::shared_ptr<std::atomic_bool> sessionCancel = mSessionCancel;
        const std::shared_ptr<std::stop_source> stopSource = mStopSource;
        const std::shared_ptr<SharedZipIndex> sharedZipIndex = mSharedZipIndex;
        const std::shared_ptr<SessionReaderPool> sessionReaders = mSessionReaders;
        const int allocLimitMb = mMemoryAllocationLimitMb;
        QPointer<PageThumbnailController> self(this);

        auto *runnable = QRunnable::create([self, taskGen, pageIdx, spec, cache,
                                            sessionCancel, taskCancel, stopSource,
                                            sharedZipIndex, sessionReaders, allocLimitMb]() {
            auto isCancelled = [&]() {
                return (sessionCancel && sessionCancel->load(std::memory_order_acquire))
                    || (taskCancel && taskCancel->load(std::memory_order_acquire));
            };

            if (isCancelled() || !sessionReaders) {
                QMetaObject::invokeMethod(
                    self,
                    [self, taskGen, pageIdx, taskCancel]() {
                        if (self)
                            self->onRandomAccessTaskFinished(taskGen, pageIdx, taskCancel,
                                                             kDefaultAspectRatio, false, true);
                    },
                    Qt::QueuedConnection);
                return;
            }

            std::unique_ptr<WorkerReader> reader = sessionReaders->acquire();
            DecodedThumbnail result;

            if (isZipFormat(spec.format)) {
                if (!reader->zipReader && !reader->zipFailed) {
                    reader->zipFile = std::make_unique<QFile>(spec.filePath);
                    if (reader->zipFile->open(QIODevice::ReadOnly) && reader->zipFile->size() > 0) {
                        reader->zipContext.device = reader->zipFile.get();
                        reader->zipContext.archiveSize = static_cast<quint64>(reader->zipFile->size());
                        reader->zipContext.failed = false;
                        reader->zipReader = std::make_unique<WynpixZipInternal::ZipReader>();
                        if (!reader->zipReader->initialize(reader->zipContext)) {
                            reader->zipReader.reset();
                            reader->zipFile.reset();
                            reader->zipFailed = true;
                        }
                    } else {
                        reader->zipFile.reset();
                        reader->zipFailed = true;
                    }
                }

                if (reader->zipReader && !reader->zipFailed && sharedZipIndex && !isCancelled()) {
                    std::call_once(sharedZipIndex->once, [&]() {
                        QVector<WynpixZipInternal::ZipPageEntry> indexed;
                        sharedZipIndex->valid =
                            WynpixZipInternal::collectZipPages(*reader->zipReader, indexed);
                        sharedZipIndex->pages = std::move(indexed);
                    });

                    if (sharedZipIndex->valid
                        && pageIdx >= 0
                        && pageIdx < sharedZipIndex->pages.size()
                        && !isCancelled()) {
                        const WynpixZipInternal::ZipPageEntry &entry =
                            sharedZipIndex->pages.at(pageIdx);
                        QByteArray extracted;
                        if (reader->zipReader->extractEntry(entry.index,
                                                            entry.uncompressedSize,
                                                            extracted,
                                                            entry.compressedSize)
                            && !isCancelled()) {
                            result = decodeThumbnailFromBuffer(
                                extracted, entry.format, kThumbnailMaxEdge, allocLimitMb);
                        }
                    }
                }
            } else if (isPdfFormat(spec.format)) {
                if (!reader->pdfDoc && !reader->pdfFailed) {
                    const std::lock_guard pdfLock(WynpixPdf::documentMutex());
                    auto doc = std::make_unique<QPdfDocument>();
                    if (doc->load(spec.filePath) == QPdfDocument::Error::None) {
                        reader->pdfDoc = std::move(doc);
                    } else {
                        doc->close();
                        reader->pdfFailed = true;
                    }
                }
                if (reader->pdfDoc && !reader->pdfFailed && !isCancelled()) {
                    result = renderPdfPageThumbnail(*reader->pdfDoc, pageIdx, kThumbnailMaxEdge);
                }
            } else if (isDjvuFormat(spec.format)) {
                const DjvuDecodeLimits limits = DjvuDecodeLimits::fromMemoryLimitMiB(
                    allocLimitMb, kThumbnailMaxEdge * 2);
                const DecodeContext ctx{
                    stopSource ? stopSource->get_token() : std::stop_token{}
                };
                if (limits.isValid() && !isCancelled()) {
                    DjvuRenderResult rendered =
                        DjvuReader::renderPage(spec.filePath, pageIdx, limits, ctx);
                    if (!rendered.image.isNull() && !isCancelled()) {
                        QImage img = finalizeThumbnailImage(std::move(rendered.image),
                                                            kThumbnailMaxEdge);
                        if (!img.isNull())
                            result = {std::move(img), computeAspectRatio(img), true};
                    }
                }
            } else {
                if (!reader->imageReader) {
                    reader->imageReader = std::make_unique<QImageReader>(
                        spec.filePath, spec.format.toLatin1());
                    reader->imageReader->setAllocationLimit(allocLimitMb);
                    reader->imageReader->setAutoTransform(true);
                }
                if (reader->imageReader && !isCancelled()) {
                    reader->imageReader->setScaledSize(QSize());
                    if (reader->imageReader->jumpToImage(pageIdx)) {
                        const QSize sz = reader->imageReader->size();
                        bool scaledSet = false;
                        if (sz.isValid() && !sz.isEmpty()
                            && isSourceSizeAllowed(sz)
                            && reader->imageReader->supportsOption(QImageIOHandler::ScaledSize)
                            && (sz.width() > kThumbnailMaxEdge || sz.height() > kThumbnailMaxEdge)) {
                            QSize scaled = sz;
                            scaled.scale(kThumbnailMaxEdge, kThumbnailMaxEdge, Qt::KeepAspectRatio);
                            if (scaled.isValid() && !scaled.isEmpty() && scaled != sz) {
                                reader->imageReader->setScaledSize(scaled);
                                scaledSet = true;
                            }
                        }

                        QImage img;
                        bool readOk = reader->imageReader->read(&img);
                        if (!readOk && scaledSet) {
                            reader->imageReader->setScaledSize(QSize());
                            if (reader->imageReader->jumpToImage(pageIdx))
                                readOk = reader->imageReader->read(&img);
                        }

                        if (readOk && !img.isNull() && !isCancelled()) {
                            img = finalizeThumbnailImage(std::move(img), kThumbnailMaxEdge);
                            if (!img.isNull()) {
                                const double aspect = computeAspectRatio(img);
                                result = {std::move(img), aspect, true};
                            }
                        }
                    }
                }
            }

            const bool sessionCancelled =
                sessionCancel && sessionCancel->load(std::memory_order_acquire);
            const bool cancelled = isCancelled();
            sessionReaders->release(std::move(reader), sessionCancelled);

            if (!cancelled && result.ok && cache)
                cache->insert(taskGen, pageIdx, result.image);

            QMetaObject::invokeMethod(
                self,
                [self, taskGen, pageIdx, taskCancel,
                 aspect = result.aspectRatio, ok = result.ok, cancelled]() {
                    if (self)
                        self->onRandomAccessTaskFinished(taskGen, pageIdx, taskCancel,
                                                         aspect, ok, cancelled);
                },
                Qt::QueuedConnection);
        });

        targetPool.start(runnable, priority);
    }
}

void PageThumbnailController::pauseOrCancel(quint64 generation)
{
    if (generation == 0 || generation != mGeneration)
        return;

    ++mSequentialRunId;
    stopActiveWorkers();
    for (PageState &state : mStates) {
        if (state == PageState::Queued)
            state = PageState::Pending;
    }
    mSessionCancel = std::make_shared<std::atomic_bool>(false);
    mStopSource = std::make_shared<std::stop_source>();
    if (mSessionReaders)
        mSessionReaders->reopen();
}

void PageThumbnailController::clearDocument(quint64 generation)
{
    if (generation != 0 && mCache)
        mCache->clearGeneration(generation);

    if (generation != mGeneration)
        return;

    ++mSequentialRunId;
    stopActiveWorkers();
    mGeneration = 0;
    mSpec = {};
    mStrategy = Strategy::None;
    mSequentialRunning = false;
    mSequentialCompleted = false;
    mStates.clear();
    mSharedZipIndex.reset();
    mSessionReaders.reset();
}

bool PageThumbnailController::hasCachedThumbnail(quint64 generation, int pageIndex) const
{
    return mCache && mCache->contains(generation, pageIndex);
}

void PageThumbnailController::stopActiveWorkers()
{
    if (mSessionCancel)
        mSessionCancel->store(true, std::memory_order_release);
    if (mStopSource)
        mStopSource->request_stop();

    for (auto it = mQueuedTasks.begin(); it != mQueuedTasks.end(); ++it) {
        if (it.value())
            it.value()->store(true, std::memory_order_release);
    }
    mQueuedTasks.clear();

    mRandomAccessPool.clear();
    mSequentialPool.clear();
    mSequentialRunning = false;

    if (mSessionReaders)
        mSessionReaders->closeIdle();
}

void PageThumbnailController::startSequentialPass()
{
    if (mSequentialRunning || mSequentialCompleted || mSpec.pageCount <= 0)
        return;

    mSequentialRunning = true;
    const quint64 taskGen = mGeneration;
    const quint64 runId = ++mSequentialRunId;
    const PageDocumentSpec spec = mSpec;
    const std::shared_ptr<PageThumbnailCache> cache = mCache;
    const std::shared_ptr<std::atomic_bool> sessionCancel = mSessionCancel;
    const int allocLimitMb = mMemoryAllocationLimitMb;
    QPointer<PageThumbnailController> self(this);

    auto *runnable = QRunnable::create(
        [self, taskGen, runId, spec, cache, sessionCancel, allocLimitMb]() {
            auto isCancelled = [&]() {
                return sessionCancel && sessionCancel->load(std::memory_order_acquire);
            };

            QVector<PageThumbnailUpdate> batch;
            batch.reserve(kSequentialBatchSize);
            QElapsedTimer batchTimer;
            batchTimer.start();

            auto flushBatch = [&]() {
                if (batch.isEmpty())
                    return;
                QVector<PageThumbnailUpdate> payload = std::move(batch);
                batch.clear();
                batch.reserve(kSequentialBatchSize);
                QMetaObject::invokeMethod(
                    self,
                    [self, taskGen, runId, payload = std::move(payload)]() {
                        if (!self || taskGen != self->mGeneration
                            || runId != self->mSequentialRunId) {
                            return;
                        }
                        for (const PageThumbnailUpdate &update : payload) {
                            if (update.pageIndex >= 0 && update.pageIndex < self->mStates.size()) {
                                self->mStates[update.pageIndex] =
                                    update.ready ? PageState::Ready : PageState::Failed;
                            }
                        }
                        emit self->batchReady(taskGen, payload);
                    },
                    Qt::QueuedConnection);
            };

            auto onEntry = [&](int sortedPageIndex, const QByteArray &format,
                               QByteArray data, bool extractedOk) {
                if (isCancelled() || sortedPageIndex < 0 || sortedPageIndex >= spec.pageCount)
                    return;

                if (cache) {
                    const QImage cached = cache->lookup(taskGen, sortedPageIndex);
                    if (!cached.isNull()) {
                        batch.push_back({sortedPageIndex, computeAspectRatio(cached), true});
                        if (batch.size() >= kSequentialBatchSize
                            || batchTimer.elapsed() >= kSequentialBatchIntervalMs) {
                            flushBatch();
                            batchTimer.restart();
                        }
                        return;
                    }
                }

                if (!extractedOk || data.isEmpty()) {
                    batch.push_back({sortedPageIndex, kDefaultAspectRatio, false});
                } else {
                    const DecodedThumbnail decoded = decodeThumbnailFromBuffer(
                        data, format, kThumbnailMaxEdge, allocLimitMb);
                    if (decoded.ok && cache) {
                        cache->insert(taskGen, sortedPageIndex, decoded.image);
                        batch.push_back({sortedPageIndex, decoded.aspectRatio, true});
                    } else {
                        batch.push_back({sortedPageIndex, kDefaultAspectRatio, false});
                    }
                }

                if (batch.size() >= kSequentialBatchSize
                    || batchTimer.elapsed() >= kSequentialBatchIntervalMs) {
                    flushBatch();
                    batchTimer.restart();
                }
            };

            const bool isRar = spec.format == QLatin1String("rar")
                || spec.format == QLatin1String("cbr");
            if (isRar) {
                WynpixRarInternal::UnrarReader::iterateImageEntries(
                    spec.filePath, onEntry, isCancelled);
            } else {
                WynpixSevenZipInternal::SevenZipReader::iterateImageEntries(
                    spec.filePath, onEntry, isCancelled);
            }

            if (!isCancelled())
                flushBatch();

            const bool finishedWithoutCancel = !isCancelled();
            QMetaObject::invokeMethod(
                self,
                [self, taskGen, runId, finishedWithoutCancel]() {
                    if (!self || taskGen != self->mGeneration
                        || runId != self->mSequentialRunId) {
                        return;
                    }
                    self->mSequentialRunning = false;
                    if (finishedWithoutCancel) {
                        self->mSequentialCompleted = true;
                        for (PageState &state : self->mStates) {
                            if (state != PageState::Ready)
                                state = PageState::Failed;
                        }
                        emit self->generationCompleted(taskGen, true);
                    }
                },
                Qt::QueuedConnection);
        });

    mSequentialPool.start(runnable);
}

void PageThumbnailController::onRandomAccessTaskFinished(
    quint64 generation, int pageIndex,
    const std::shared_ptr<std::atomic_bool> &taskCancel,
    double aspectRatio, bool ok, bool cancelled)
{
    if (generation != mGeneration)
        return;

    auto activeIt = mQueuedTasks.find(pageIndex);
    if (activeIt == mQueuedTasks.end() || activeIt.value() != taskCancel)
        return;
    mQueuedTasks.erase(activeIt);

    if (pageIndex < 0 || pageIndex >= mStates.size())
        return;

    if (cancelled) {
        if (mStates[pageIndex] == PageState::Queued)
            mStates[pageIndex] = PageState::Pending;
        return;
    }

    mStates[pageIndex] = ok ? PageState::Ready : PageState::Failed;
    emit batchReady(generation, {{pageIndex, aspectRatio, ok}});
}
