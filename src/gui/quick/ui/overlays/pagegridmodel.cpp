#include "pagegridmodel.h"

#include <algorithm>

using namespace Qt::StringLiterals;

PageGridModel::PageGridModel(PageGridBackend *backend, QObject *parent)
    : QAbstractListModel(parent),
      mBackend(backend)
{
    if (mBackend) {
        connect(mBackend, &PageGridBackend::batchReady,
                this, &PageGridModel::onBatchReady);
        connect(mBackend, &PageGridBackend::generationCompleted,
                this, &PageGridModel::onGenerationCompleted);
    }
}

int PageGridModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(mItems.size());
}

QVariant PageGridModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= mItems.size())
        return {};

    const PageItem &item = mItems.at(index.row());
    switch (role) {
    case PageIndexRole:
        return index.row();
    case StateRole:
        return static_cast<int>(item.state);
    case ThumbnailUrlRole:
        if (item.state != PageState::Ready)
            return QString();
        return u"image://pagegrid/%1/%2/%3"_s
            .arg(mGeneration)
            .arg(index.row())
            .arg(item.revision);
    case AspectRatioRole:
        return item.aspectRatio;
    default:
        return {};
    }
}

QHash<int, QByteArray> PageGridModel::roleNames() const
{
    return {
        {PageIndexRole, "pageIndex"},
        {StateRole, "state"},
        {ThumbnailUrlRole, "thumbnailUrl"},
        {AspectRatioRole, "aspectRatio"},
    };
}

int PageGridModel::currentPageIndex() const
{
    return mCurrentPageIndex;
}

quint64 PageGridModel::generation() const
{
    return mGeneration;
}

void PageGridModel::resetForDocument(const PageDocumentSpec &spec)
{
    if (mBackend && mGeneration != 0)
        mBackend->clearDocument(mGeneration);

    ++mGeneration;
    const int count = std::max(0, spec.pageCount);

    beginResetModel();
    mItems.assign(count, PageItem{});
    endResetModel();

    mCurrentPageIndex = count > 0 ? std::clamp(mCurrentPageIndex, 0, count - 1) : 0;

    if (mBackend && count > 0)
        mBackend->openDocument(mGeneration, spec);

    emit generationChanged();
    emit countChanged();
    emit currentPageIndexChanged();
}

void PageGridModel::clear()
{
    if (mBackend && mGeneration != 0)
        mBackend->clearDocument(mGeneration);

    ++mGeneration;
    const bool hadItems = !mItems.isEmpty();
    if (hadItems) {
        beginResetModel();
        mItems.clear();
        endResetModel();
    }

    if (mCurrentPageIndex != 0) {
        mCurrentPageIndex = 0;
        emit currentPageIndexChanged();
    }

    emit generationChanged();
    if (hadItems)
        emit countChanged();
}

void PageGridModel::pause()
{
    if (mBackend && mGeneration != 0)
        mBackend->pauseOrCancel(mGeneration);
}

void PageGridModel::setCurrentPageIndex(int pageIndex)
{
    const int clamped = mItems.isEmpty()
        ? std::max(0, pageIndex)
        : std::clamp(pageIndex, 0, static_cast<int>(mItems.size()) - 1);
    if (mCurrentPageIndex == clamped)
        return;
    mCurrentPageIndex = clamped;
    emit currentPageIndexChanged();
}

void PageGridModel::requestVisibleRange(int first, int last)
{
    if (mItems.isEmpty() || !mBackend)
        return;

    const int maxIndex = static_cast<int>(mItems.size()) - 1;
    const int clampedFirst = std::clamp(first, 0, maxIndex);
    const int clampedLast = std::clamp(std::max(clampedFirst, last), 0, maxIndex);
    const int windowFirst = std::max(0, clampedFirst - kEvictionCheckPadding);
    const int windowLast = std::min(maxIndex, clampedLast + kEvictionCheckPadding);

    QVector<int> evictedIndices;
    for (int idx = windowFirst; idx <= windowLast; ++idx) {
        if (mItems[idx].state == PageState::Ready
            && !mBackend->hasCachedThumbnail(mGeneration, idx)) {
            mItems[idx].state = PageState::Pending;
            evictedIndices.push_back(idx);
        }
    }
    if (!evictedIndices.isEmpty())
        emitDataChangedForIndices(evictedIndices);

    mBackend->requestVisibleRange(mGeneration, clampedFirst, clampedLast);
}

void PageGridModel::activatePage(int index)
{
    if (index < 0 || index >= mItems.size())
        return;
    emit pageActivated(index);
}

void PageGridModel::onBatchReady(quint64 generation, const QVector<PageThumbnailUpdate> &updates)
{
    if (generation != mGeneration || updates.isEmpty())
        return;

    QVector<int> changedIndices;
    changedIndices.reserve(updates.size());

    for (const PageThumbnailUpdate &update : updates) {
        if (update.pageIndex < 0 || update.pageIndex >= mItems.size())
            continue;
        PageItem &item = mItems[update.pageIndex];
        const double normalizedAspect = update.aspectRatio > 0.0 ? update.aspectRatio : 1.0;
        if (update.ready) {
            if (item.state == PageState::Ready
                && qFuzzyCompare(item.aspectRatio, normalizedAspect)) {
                continue;
            }
            item.state = PageState::Ready;
            item.aspectRatio = normalizedAspect;
            ++item.revision;
        } else {
            if (item.state == PageState::Failed)
                continue;
            item.state = PageState::Failed;
        }
        changedIndices.push_back(update.pageIndex);
    }

    emitDataChangedForIndices(changedIndices);
}

void PageGridModel::onGenerationCompleted(quint64 generation, bool markRemainingFailed)
{
    if (generation != mGeneration || !markRemainingFailed)
        return;

    QVector<int> changedIndices;
    for (int i = 0; i < mItems.size(); ++i) {
        if (mItems[i].state == PageState::Pending) {
            mItems[i].state = PageState::Failed;
            changedIndices.push_back(i);
        }
    }
    emitDataChangedForIndices(changedIndices);
}

void PageGridModel::emitDataChangedForIndices(QVector<int> &indices)
{
    if (indices.isEmpty())
        return;

    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());

    const QList<int> roles = {StateRole, ThumbnailUrlRole, AspectRatioRole};
    int runStart = indices.first();
    int runEnd = runStart;

    for (qsizetype i = 1; i < indices.size(); ++i) {
        const int idx = indices.at(i);
        if (idx == runEnd + 1) {
            runEnd = idx;
        } else {
            emit dataChanged(index(runStart), index(runEnd), roles);
            runStart = idx;
            runEnd = idx;
        }
    }
    emit dataChanged(index(runStart), index(runEnd), roles);
}
