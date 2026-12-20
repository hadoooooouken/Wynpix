#include "thumbnailer.h"
#include "settings.h"
#include "utils/formatregistry.h"
#include <QDebug>
#include <QDir>
#include <utility>

Thumbnailer::Thumbnailer() {
    cache = std::make_unique<ThumbnailCache>();
    cacheWriter = std::make_unique<ThumbnailCacheWriter>(*cache);
    pool = std::make_unique<QThreadPool>();
    qRegisterMetaType<ThumbnailTaskResult>();
    qRegisterMetaType<ThumbnailTaskCompletion>();
    connect(&taskNotifier, &ThumbnailTaskNotifier::taskCompleted, this,
            &Thumbnailer::onTaskCompleted, Qt::QueuedConnection);
    int threads = settings->thumbnailerThreadCount();
    int globalThreads = QThreadPool::globalInstance()->maxThreadCount();
    if(threads > globalThreads)
        threads = globalThreads;
    pool->setMaxThreadCount(threads);

    if (settings->useThumbnailCache()) {
        cacheWriter->requestStartupMaintenance();
    }
}

Thumbnailer::~Thumbnailer() {
    clearTasks();
    pool->waitForDone();
    cacheWriter->waitForDone();

    // Member destruction stops the cache writer before destroying the cache.
}

void Thumbnailer::waitForDone() {
    pool->waitForDone();
    cacheWriter->waitForDone();
}

bool Thumbnailer::clearCache() {
    clearTasks();
    if (!pool->waitForDone()) {
        qWarning() << "Failed to stop thumbnail workers before clearing cache";
        return false;
    }

    {
        std::lock_guard lock(missingVideoMutex);
        missingVideoThumbnails.clear();
    }
    return cacheWriter->clear();
}

void Thumbnailer::clearTasks() {
    registry.cancelAll();
    pool->clear();
}

void Thumbnailer::getThumbnailAsync(QString path, QSize targetSize, bool crop,
                                    bool force, int priority) {
    getThumbnailAsync(ThumbnailAsyncRequest{
        .source = ThumbnailSource{std::move(path), std::nullopt},
        .targetSize = targetSize,
        .crop = crop,
        .force = force,
        .priority = priority,
    });
}

void Thumbnailer::getThumbnailAsync(QString path, int size, bool crop,
                                    bool force, int priority) {
    getThumbnailAsync(std::move(path), QSize(size, size), crop, force,
                      priority);
}

void Thumbnailer::getThumbnailAsync(ThumbnailSource source, QSize targetSize,
                                    bool crop, bool force, int priority) {
    getThumbnailAsync(ThumbnailAsyncRequest{
        .source = std::move(source),
        .targetSize = targetSize,
        .crop = crop,
        .force = force,
        .priority = priority,
    });
}

void Thumbnailer::getThumbnailAsync(ThumbnailAsyncRequest request) {
    if (m_selfDestructOnFinished) {
        qWarning() << "Ignoring thumbnail request after self-destruct was enabled"
                   << request.source.path;
        return;
    }

    if (FormatRegistry::isVideoFile(request.source.path)) {
        if (request.force) {
            forgetMissingVideoThumbnail(request.source.path);
        } else if (isVideoThumbnailKnownMissing(request.source.path,
                                                request.source.stamp)) {
            emit thumbnailFailed(request.source.path, request.targetSize);
            scheduleSelfDestructIfIdle();
            return;
        }
    }

    if (auto plan = registry.enqueue(std::move(request)))
        dispatchLaunchPlan(std::move(*plan));
}

void Thumbnailer::cancelThumbnailAsync(const QString &path, QSize targetSize,
                                       ConsumerId consumerId) {
    registry.cancel(path, targetSize, consumerId);
}

void Thumbnailer::cancelConsumerTasks(ConsumerId consumerId) {
    registry.cancelConsumer(consumerId);
}

void Thumbnailer::dispatchLaunchPlan(ThumbnailTaskRegistry::LaunchPlan plan) {
    ThumbnailRequest request;
    request.cache = settings->useThumbnailCache() ? cache.get() : nullptr;
    request.path = std::move(plan.source.path);
    request.sourceStamp = std::move(plan.source.stamp);
    request.targetSize = plan.targetSize;
    request.crop = plan.crop;
    request.force = plan.force;
    request.cacheOnly = plan.cacheOnly;
    request.cacheGeneration = cacheWriter->currentGeneration();
    request.taskId = plan.taskId;
    request.decodeContext.cancellationToken = std::move(plan.cancellationToken);

    auto runnable = std::make_unique<ThumbnailerRunnable>(
        std::move(request), taskNotifier);
    pool->start(runnable.release(), plan.priority);
}

void Thumbnailer::onTaskCompleted(ThumbnailTaskCompletion completion) {
    ThumbnailTaskRegistry::CompletionResult completed =
        registry.complete(completion.taskId);
    if (!completed.found)
        return;

    const QString &filePath = completed.path;
    const QSize targetSize = completed.targetSize;

    // Register the follow-up before publishing the completed result so a
    // synchronous receiver cannot start a duplicate task for this key.
    const bool hasNextLaunch = completed.nextLaunch.has_value();
    if (hasNextLaunch)
        dispatchLaunchPlan(std::move(*completed.nextLaunch));

    if (completed.cancelled) {
        scheduleSelfDestructIfIdle();
        return;
    }

    if (completion.status != ThumbnailTaskCompletionStatus::Finished) {
        qWarning() << "Thumbnail task was removed before execution"
                   << filePath;
        emit thumbnailFailed(filePath, targetSize);
        scheduleSelfDestructIfIdle();
        return;
    }

    ThumbnailTaskResult result = std::move(completion.result);
    if (result.videoThumbnailMissing) {
        rememberMissingVideoThumbnail(filePath, ThumbnailSourceStamp::fromPath(filePath));
        emit thumbnailFailed(filePath, targetSize);
        scheduleSelfDestructIfIdle();
        return;
    }
    if (result.cacheMiss) {
        if (!hasNextLaunch)
            emit thumbnailCacheMissed(filePath, targetSize);
        scheduleSelfDestructIfIdle();
        return;
    }
    const std::shared_ptr<Thumbnail> &thumbnail = result.thumbnail;
    if (thumbnail) {
        thumbnail->pixmap();
    } else {
        qWarning() << "Thumbnail worker returned no result for" << filePath;
    }
    if (thumbnail) {
        emit thumbnailReady(thumbnail, filePath);
    } else {
        emit thumbnailFailed(filePath, targetSize);
    }
    if (result.cacheCandidate &&
        !cacheWriter->enqueue(std::move(*result.cacheCandidate))) {
        qDebug() << "Dropped thumbnail cache write for" << filePath;
    }
    if (result.accessTouch &&
        !cacheWriter->enqueueAccessTouch(std::move(*result.accessTouch))) {
        qDebug() << "Dropped thumbnail cache access update for" << filePath;
    }

    scheduleSelfDestructIfIdle();
}

void Thumbnailer::scheduleSelfDestructIfIdle() {
    if (m_selfDestructOnFinished && registry.isIdle()) {
        deleteLater();
    }
}

void Thumbnailer::enableSelfDestruct() {
    m_selfDestructOnFinished = true;
    scheduleSelfDestructIfIdle();
}

QString Thumbnailer::normalizedMissingVideoKey(const QString &path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
}

bool Thumbnailer::isVideoThumbnailKnownMissing(
    const QString &path,
    const std::optional<ThumbnailSourceStamp> &sourceStamp) const {
    const QString key = normalizedMissingVideoKey(path);
    std::lock_guard lock(missingVideoMutex);
    const auto it = missingVideoThumbnails.constFind(key);
    if (it == missingVideoThumbnails.cend())
        return false;
    const std::optional<ThumbnailSourceStamp> stamp =
        sourceStamp ? sourceStamp : ThumbnailSourceStamp::fromPath(path);
    if (!stamp)
        return true;
    return it->size == stamp->size &&
           it->modifiedTimeTicks == stamp->modifiedTimeTicks;
}

void Thumbnailer::rememberMissingVideoThumbnail(
    const QString &path,
    const std::optional<ThumbnailSourceStamp> &sourceStamp) {
    if (!sourceStamp)
        return;
    const QString key = normalizedMissingVideoKey(path);
    std::lock_guard lock(missingVideoMutex);
    missingVideoThumbnails.insert(
        key, MissingVideoStamp{sourceStamp->size, sourceStamp->modifiedTimeTicks});
}

void Thumbnailer::forgetMissingVideoThumbnail(const QString &path) {
    const QString key = normalizedMissingVideoKey(path);
    std::lock_guard lock(missingVideoMutex);
    missingVideoThumbnails.remove(key);
}
