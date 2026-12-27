#pragma once

#include "components/cache/thumbnailcachewriter.h"
#include "sourcecontainers/thumbnail.h"

#include <QCryptographicHash>
#include <QMetaType>
#include <QObject>
#include <QRunnable>
#include <QSize>
#include <memory>
#include <optional>
#include <utility>

#include "utils/decodecontext.h"

struct ThumbnailRequest {
    ThumbnailCache *cache = nullptr;
    QString path;
    std::optional<ThumbnailSourceStamp> sourceStamp;
    // The box, in device pixels, the thumbnail is made for.
    QSize targetSize;
    bool crop = false;
    bool force = false;
    bool cacheOnly = false;
    quint64 cacheGeneration = 0;
    quint64 taskId = 0;
    DecodeContext decodeContext;
};

struct ThumbnailTaskResult {
    std::shared_ptr<Thumbnail> thumbnail;
    std::optional<ThumbnailCacheCandidate> cacheCandidate;
    std::optional<ThumbnailCache::AccessTouch> accessTouch;
    bool cacheMiss = false;
    bool videoThumbnailMissing = false;
};

Q_DECLARE_METATYPE(ThumbnailTaskResult)

enum class ThumbnailTaskCompletionStatus {
    RemovedBeforeRun,
    Finished,
};

struct ThumbnailTaskCompletion {
    quint64 taskId = 0;
    ThumbnailTaskCompletionStatus status =
        ThumbnailTaskCompletionStatus::RemovedBeforeRun;
    ThumbnailTaskResult result;
};

Q_DECLARE_METATYPE(ThumbnailTaskCompletion)

class ThumbnailTaskNotifier final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // May be called by pool threads; receivers must use queued connections.
    void reportCompletion(ThumbnailTaskCompletion completion);

signals:
    void taskCompleted(ThumbnailTaskCompletion completion);
};

class ThumbnailerRunnable final : public QRunnable {
public:
    ThumbnailerRunnable(ThumbnailRequest request,
                        ThumbnailTaskNotifier &notifier);
    ~ThumbnailerRunnable() override;
    void run() override;
    [[nodiscard]] static ThumbnailTaskResult
    generate(const ThumbnailRequest &request);
    // Parses/formats compact video cache metadata stored in ThumbnailCache's
    // label column without changing the database schema.
    struct VideoCacheMeta {
        int bucket = 0;
        bool capped = false;
        std::optional<qint64> durationMs;
    };
    [[nodiscard]] static int effectiveVideoBucket(int desiredBucket,
                                                  int extractedLongSide) noexcept;
    [[nodiscard]] static QString formatVideoCacheLabel(
        int bucket, bool capped, std::optional<qint64> durationMs = std::nullopt);
    [[nodiscard]] static std::optional<VideoCacheMeta>
    parseVideoCacheLabel(QStringView label);
    [[nodiscard]] static bool isVideoCacheSufficient(const VideoCacheMeta &meta,
                                                     int desiredBucket) noexcept;

private:
    struct ThumbnailDecodeSpec {
        std::optional<QSize> overrideDecodeBox;
        QSize targetSize;
        bool crop = false;
        int baseResolution = 0;
        bool autoResolution = false;
        bool transposed = false;
    };

    static QString generateIdString(QString path, int size, bool crop);
    static std::pair<QImage, QSize>
    createThumbnail(QString path, const char *format,
                    const ThumbnailDecodeSpec &spec,
                    const DecodeContext &context);
    // Whether a cache hit's tone-map metadata (as recorded at generation
    // time) still matches the current HDR tone-mapping settings. Returns
    // true (stale) when the entry predates this metadata entirely.
    static bool isToneMapCacheStale(const ThumbnailCache::ReadResult &cacheResult);
    ThumbnailRequest request;
    ThumbnailTaskNotifier &notifier;
    ThumbnailTaskCompletion completion;
};
