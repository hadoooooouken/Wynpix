#pragma once

#include <memory>
#include <optional>
#include <QSize>
#include <QThreadPool>
#include <QHash>
#include <mutex>
#include "components/cache/thumbnailcache.h"
#include "components/cache/thumbnailcachewriter.h"
#include "components/thumbnailer/thumbnailerrunnable.h"
#include "components/thumbnailer/thumbnailtaskregistry.h"

// QThreadPool::start() dequeues higher-priority runnables first.
// File thumbnails use the default (0); folder cover decodes use an
// elevated value so they are not starved by bulk file tasks that
// were submitted earlier. The preview of the file being stepped to
// (NavigationPreview) is shown in the viewer, so it goes first.
// Cache-only gesture lookups never decode from source files and run ahead of
// offscreen preload tasks so cached frames can appear during a fast scroll.
constexpr int kDefaultThumbnailPriority = 0;
constexpr int kCacheOnlyThumbnailPriority = 1;
constexpr int kFolderCoverThumbnailPriority = 1;
constexpr int kNavigationPreviewThumbnailPriority = 2;

class Thumbnailer : public QObject
{
    Q_OBJECT
public:
    using ConsumerId = ThumbnailTaskRegistry::ConsumerId;
    static constexpr ConsumerId kDefaultConsumerId = ThumbnailTaskRegistry::kDefaultConsumerId;
    using ThumbnailAsyncRequest = ThumbnailTaskRegistry::Request;

    explicit Thumbnailer();
    ~Thumbnailer();
    [[nodiscard]] bool clearCache();
    void clearTasks();
    void waitForDone();
    void enableSelfDestruct();
    // targetSize is the box, in device pixels, the thumbnail is made for: the
    // image is scaled to fit it, or cropped to the square of its shorter side.
    void getThumbnailAsync(QString path, QSize targetSize, bool crop,
                           bool force,
                           int priority = kDefaultThumbnailPriority);
    void getThumbnailAsync(ThumbnailSource source, QSize targetSize, bool crop,
                           bool force,
                           int priority = kDefaultThumbnailPriority);
    // Square target box of size x size device pixels (command line, batch
    // converter).
    void getThumbnailAsync(QString path, int size, bool crop, bool force,
                           int priority = kDefaultThumbnailPriority);
    void getThumbnailAsync(ThumbnailAsyncRequest request);
    // Withdraws consumerId's interest in a pending (path, targetSize) request.
    // Stops the underlying task only when no remaining consumer wants it.
    void cancelThumbnailAsync(const QString &path, QSize targetSize,
                              ConsumerId consumerId = kDefaultConsumerId);
    // Withdraws consumerId's interest in all pending tasks it requested.
    void cancelConsumerTasks(ConsumerId consumerId);

private:
    std::unique_ptr<ThumbnailCache> cache;
    std::unique_ptr<ThumbnailCacheWriter> cacheWriter;
    ThumbnailTaskNotifier taskNotifier;
    std::unique_ptr<QThreadPool> pool;
    ThumbnailTaskRegistry registry;
    bool m_selfDestructOnFinished = false;

    void dispatchLaunchPlan(ThumbnailTaskRegistry::LaunchPlan plan);
    void scheduleSelfDestructIfIdle();
    [[nodiscard]] bool isVideoThumbnailKnownMissing(
        const QString &path,
        const std::optional<ThumbnailSourceStamp> &sourceStamp) const;
    void rememberMissingVideoThumbnail(
        const QString &path,
        const std::optional<ThumbnailSourceStamp> &sourceStamp);
    void forgetMissingVideoThumbnail(const QString &path);
    [[nodiscard]] static QString normalizedMissingVideoKey(const QString &path);

    struct MissingVideoStamp {
        qint64 size = -1;
        qint64 modifiedTimeTicks = 0;
    };
    // Prevents repeatedly invoking Windows Shell for videos without a codec or
    // corrupt containers during scrolling, zooming, or revisiting the folder.
    mutable std::mutex missingVideoMutex;
    QHash<QString, MissingVideoStamp> missingVideoThumbnails;

private slots:
    void onTaskCompleted(ThumbnailTaskCompletion completion);

signals:
    void thumbnailReady(std::shared_ptr<Thumbnail> thumbnail, QString filePath);
    void thumbnailFailed(QString filePath, QSize targetSize);
    void thumbnailCacheMissed(QString filePath, QSize targetSize);
};
