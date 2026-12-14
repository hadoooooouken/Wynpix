#include "pagethumbnailcache.h"

PageThumbnailCache::PageThumbnailCache(qint64 maximumBytes)
    : mMaximumBytes(maximumBytes > 0 ? maximumBytes : kDefaultMaximumBytes)
{
}

void PageThumbnailCache::insert(quint64 generation, int pageIndex, const QImage &image)
{
    if (generation == 0 || pageIndex < 0 || image.isNull())
        return;

    const qint64 byteCost = static_cast<qint64>(image.sizeInBytes());
    if (byteCost <= 0 || byteCost > mMaximumBytes)
        return;

    const Key key{generation, pageIndex};
    std::lock_guard lock(mMutex);

    if (auto existing = mEntries.find(key); existing != mEntries.end()) {
        mRecency.erase(existing->recencyPosition);
        mCurrentBytes -= existing->byteCost;
        mEntries.erase(existing);
    }

    evictToFit(byteCost);

    mRecency.push_front(key);
    mEntries.insert(key, Entry{
        .image = image,
        .byteCost = byteCost,
        .recencyPosition = mRecency.begin(),
    });
    mCurrentBytes += byteCost;
}

QImage PageThumbnailCache::lookup(quint64 generation, int pageIndex)
{
    if (generation == 0 || pageIndex < 0)
        return {};

    const Key key{generation, pageIndex};
    std::lock_guard lock(mMutex);

    auto it = mEntries.find(key);
    if (it == mEntries.end())
        return {};

    mRecency.splice(mRecency.begin(), mRecency, it->recencyPosition);
    return it->image;
}

bool PageThumbnailCache::contains(quint64 generation, int pageIndex) const
{
    if (generation == 0 || pageIndex < 0)
        return false;

    std::lock_guard lock(mMutex);
    return mEntries.contains(Key{generation, pageIndex});
}

void PageThumbnailCache::clearGeneration(quint64 generation)
{
    if (generation == 0)
        return;

    std::lock_guard lock(mMutex);
    for (auto it = mEntries.begin(); it != mEntries.end();) {
        if (it.key().generation == generation) {
            mRecency.erase(it->recencyPosition);
            mCurrentBytes -= it->byteCost;
            it = mEntries.erase(it);
        } else {
            ++it;
        }
    }
}

void PageThumbnailCache::clear()
{
    std::lock_guard lock(mMutex);
    mEntries.clear();
    mRecency.clear();
    mCurrentBytes = 0;
}

qint64 PageThumbnailCache::currentBytes() const
{
    std::lock_guard lock(mMutex);
    return mCurrentBytes;
}

qsizetype PageThumbnailCache::count() const
{
    std::lock_guard lock(mMutex);
    return mEntries.size();
}

void PageThumbnailCache::removeEntry(QHash<Key, Entry>::iterator it)
{
    mRecency.erase(it->recencyPosition);
    mCurrentBytes -= it->byteCost;
    mEntries.erase(it);
}

void PageThumbnailCache::evictToFit(qint64 incomingByteCost)
{
    while (!mRecency.empty() && mCurrentBytes + incomingByteCost > mMaximumBytes) {
        const Key oldestKey = mRecency.back();
        auto oldest = mEntries.find(oldestKey);
        if (oldest != mEntries.end()) {
            removeEntry(oldest);
        } else {
            mRecency.pop_back();
        }
    }
}
