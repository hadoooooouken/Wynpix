#pragma once

#include <QHash>
#include <QImage>
#include <QtTypes>
#include <list>
#include <mutex>

// Thread-safe in-memory LRU cache for scaled page overview thumbnails,
// bounded by total QImage::sizeInBytes() (~192 MiB by default).
// Keyed by (generation, pageIndex) so stale generations never collide.
class PageThumbnailCache final {
public:
    static constexpr qint64 kBytesPerMebibyte = 1024LL * 1024LL;
    static constexpr qint64 kDefaultMaximumBytes = 192LL * kBytesPerMebibyte;

    explicit PageThumbnailCache(qint64 maximumBytes = kDefaultMaximumBytes);
    ~PageThumbnailCache() = default;

    PageThumbnailCache(const PageThumbnailCache &) = delete;
    PageThumbnailCache &operator=(const PageThumbnailCache &) = delete;

    void insert(quint64 generation, int pageIndex, const QImage &image);
    [[nodiscard]] QImage lookup(quint64 generation, int pageIndex);
    [[nodiscard]] bool contains(quint64 generation, int pageIndex) const;
    void clearGeneration(quint64 generation);
    void clear();

    [[nodiscard]] qint64 currentBytes() const;
    [[nodiscard]] qsizetype count() const;

private:
    struct Key {
        quint64 generation = 0;
        int pageIndex = 0;

        friend bool operator==(const Key &, const Key &) = default;
    };

    friend size_t qHash(const Key &key, size_t seed = 0) noexcept
    {
        return qHashMulti(seed, key.generation, key.pageIndex);
    }

    struct Entry {
        QImage image;
        qint64 byteCost = 0;
        std::list<Key>::iterator recencyPosition;
    };

    void removeEntry(QHash<Key, Entry>::iterator it);
    void evictToFit(qint64 incomingByteCost);

    const qint64 mMaximumBytes;
    qint64 mCurrentBytes = 0;
    std::list<Key> mRecency;
    QHash<Key, Entry> mEntries;
    mutable std::mutex mMutex;
};
