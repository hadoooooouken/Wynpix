#include "tabmodel.h"

#include <QCoreApplication>

#include <algorithm>

namespace {
constexpr char kTabTranslationContext[] = "FolderTabBar";
} // namespace

TabModel::TabModel(QObject *parent) : QAbstractListModel(parent) {}

int TabModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(mTabs.size());
}

QVariant TabModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || !isValidIndex(index.row()))
        return {};

    const int row = index.row();
    const TabState &tab = mTabs.at(row);
    switch (role) {
    case TabIdRole:
        return QVariant::fromValue(tab.id);
    case PathRole:
        return nativeTabPath(tab.path);
    case TitleRole:
        return titleAt(row);
    case FullNameRole:
        return tabBaseName(tab.path);
    case TooltipRole:
        return tooltipFor(row);
    case ActiveRole:
        return row == mActiveIndex;
    case HasErrorRole:
        return hasErrorAt(row);
    case ErrorMessageRole:
        return tab.errorMessage;
    default:
        return {};
    }
}

QHash<int, QByteArray> TabModel::roleNames() const {
    return {
        {TabIdRole, "tabId"},
        {PathRole, "path"},
        {TitleRole, "title"},
        {FullNameRole, "fullName"},
        {TooltipRole, "tooltip"},
        {ActiveRole, "isActive"},
        {HasErrorRole, "hasError"},
        {ErrorMessageRole, "errorMessage"},
    };
}

int TabModel::count() const {
    return static_cast<int>(mTabs.size());
}

int TabModel::activeIndex() const {
    return mActiveIndex;
}

bool TabModel::isEmpty() const {
    return mTabs.isEmpty();
}

bool TabModel::isValidIndex(int index) const {
    return index >= 0 && index < mTabs.size();
}

const QList<TabState> &TabModel::tabs() const {
    return mTabs;
}

std::optional<TabState> TabModel::tabAt(int index) const {
    if (!isValidIndex(index))
        return std::nullopt;
    return mTabs.at(index);
}

std::optional<TabState> TabModel::activeTab() const {
    return tabAt(mActiveIndex);
}

TabState *TabModel::mutableTabAt(int index) {
    if (!isValidIndex(index))
        return nullptr;
    return &mTabs[index];
}

TabState *TabModel::mutableActiveTab() {
    return mutableTabAt(mActiveIndex);
}

QString TabModel::titleAt(int index) const {
    if (!isValidIndex(index))
        return {};
    return index < mTitles.size() ? mTitles.at(index) : tabBaseName(mTabs.at(index).path);
}

bool TabModel::hasErrorAt(int index) const {
    return isValidIndex(index) && mTabs.at(index).hasError;
}

int TabModel::indexOfId(quint64 tabId) const {
    if (tabId == 0)
        return -1;
    for (int i = 0; i < mTabs.size(); ++i) {
        if (mTabs.at(i).id == tabId)
            return i;
    }
    return -1;
}

int TabModel::indexOfPath(const QString &path) const {
    const QString key = tabPathKey(path);
    if (key.isEmpty())
        return -1;
    for (int i = 0; i < mTabs.size(); ++i) {
        if (tabPathKey(mTabs.at(i).path) == key)
            return i;
    }
    return -1;
}

void TabModel::setTabs(QList<TabState> tabs, int activeIndex) {
    beginResetModel();
    mTabs = std::move(tabs);
    mTitles = computeTabDisplayTitles(mTabs);
    if (mTabs.isEmpty()) {
        mActiveIndex = -1;
    } else {
        mActiveIndex = std::clamp(activeIndex, 0, static_cast<int>(mTabs.size()) - 1);
    }
    endResetModel();
    emit countChanged();
    emit activeIndexChanged();
}

int TabModel::insertTab(int index, TabState tab) {
    const int insertPos = std::clamp(index, 0, static_cast<int>(mTabs.size()));
    const int previousActive = mActiveIndex;
    beginInsertRows(QModelIndex(), insertPos, insertPos);
    mTabs.insert(insertPos, std::move(tab));
    if (mActiveIndex >= insertPos)
        ++mActiveIndex;
    endInsertRows();

    refreshDisplayTitles();
    emit countChanged();
    if (mActiveIndex != previousActive)
        emit activeIndexChanged();
    return insertPos;
}

bool TabModel::removeTab(int index) {
    if (!isValidIndex(index))
        return false;

    const int previousActive = mActiveIndex;
    beginRemoveRows(QModelIndex(), index, index);
    mTabs.removeAt(index);
    if (mTabs.isEmpty()) {
        mActiveIndex = -1;
    } else if (mActiveIndex == index) {
        // Prefer the right neighbor (now at `index`), falling back to the left neighbor.
        mActiveIndex = std::min(index, static_cast<int>(mTabs.size()) - 1);
    } else if (mActiveIndex > index) {
        --mActiveIndex;
    }
    endRemoveRows();

    refreshDisplayTitles();
    emit countChanged();
    if (mActiveIndex != previousActive || previousActive == index) {
        if (isValidIndex(mActiveIndex))
            notifyTabDataChanged(mActiveIndex, {ActiveRole});
        emit activeIndexChanged();
    }
    return true;
}

bool TabModel::removeTabsExcept(int keepIndex) {
    if (!isValidIndex(keepIndex))
        return false;
    if (mTabs.size() <= 1)
        return false;

    const TabState kept = mTabs.at(keepIndex);
    setTabs({kept}, 0);
    return true;
}

bool TabModel::removeTabsToLeft(int index) {
    if (!isValidIndex(index) || index <= 0)
        return false;

    const int lastToRemove = index - 1;
    const int previousActive = mActiveIndex;
    beginRemoveRows(QModelIndex(), 0, lastToRemove);
    mTabs.remove(0, index);
    if (mActiveIndex >= index) {
        mActiveIndex -= index;
    } else if (mActiveIndex >= 0) {
        mActiveIndex = 0;
    }
    endRemoveRows();

    refreshDisplayTitles();
    emit countChanged();
    if (mActiveIndex != previousActive || (previousActive >= 0 && previousActive < index)) {
        if (isValidIndex(mActiveIndex))
            notifyTabDataChanged(mActiveIndex, {ActiveRole});
        emit activeIndexChanged();
    }
    return true;
}

bool TabModel::removeTabsToRight(int index) {
    if (!isValidIndex(index) || index >= mTabs.size() - 1)
        return false;

    const int firstToRemove = index + 1;
    const int lastToRemove = static_cast<int>(mTabs.size()) - 1;
    const int previousActive = mActiveIndex;
    beginRemoveRows(QModelIndex(), firstToRemove, lastToRemove);
    mTabs.remove(firstToRemove, lastToRemove - firstToRemove + 1);
    if (mActiveIndex > index)
        mActiveIndex = index;
    endRemoveRows();

    refreshDisplayTitles();
    emit countChanged();
    if (mActiveIndex != previousActive) {
        if (isValidIndex(mActiveIndex))
            notifyTabDataChanged(mActiveIndex, {ActiveRole});
        emit activeIndexChanged();
    }
    return true;
}

bool TabModel::moveTab(int fromIndex, int toIndex) {
    if (!isValidIndex(fromIndex) || !isValidIndex(toIndex) || fromIndex == toIndex)
        return false;

    const int destRow = (fromIndex < toIndex) ? (toIndex + 1) : toIndex;
    if (!beginMoveRows(QModelIndex(), fromIndex, fromIndex, QModelIndex(), destRow))
        return false;

    mTabs.move(fromIndex, toIndex);
    if (fromIndex < mTitles.size() && toIndex < mTitles.size())
        mTitles.move(fromIndex, toIndex);

    const int previousActive = mActiveIndex;
    if (mActiveIndex == fromIndex) {
        mActiveIndex = toIndex;
    } else if (fromIndex < mActiveIndex && mActiveIndex <= toIndex) {
        --mActiveIndex;
    } else if (toIndex <= mActiveIndex && mActiveIndex < fromIndex) {
        ++mActiveIndex;
    }
    endMoveRows();

    if (mActiveIndex != previousActive)
        emit activeIndexChanged();
    return true;
}

bool TabModel::setActiveIndex(int index) {
    if (!isValidIndex(index) || index == mActiveIndex)
        return false;

    const int previous = mActiveIndex;
    mActiveIndex = index;
    if (isValidIndex(previous))
        notifyTabDataChanged(previous, {ActiveRole});
    notifyTabDataChanged(mActiveIndex, {ActiveRole});
    emit activeIndexChanged();
    return true;
}

void TabModel::setTabPath(int index, const QString &path) {
    if (!isValidIndex(index))
        return;
    const QString normalized = normalizeTabPath(path);
    if (tabPathKey(mTabs.at(index).path) == tabPathKey(normalized) &&
        mTabs.at(index).path == normalized) {
        return;
    }
    mTabs[index].path = normalized;
    refreshDisplayTitles();
    notifyTabDataChanged(index, {PathRole, TitleRole, FullNameRole, TooltipRole});
}

void TabModel::setTabError(int index, bool hasError, const QString &errorMessage) {
    if (!isValidIndex(index))
        return;
    TabState &tab = mTabs[index];
    if (tab.hasError == hasError && tab.errorMessage == errorMessage)
        return;
    tab.hasError = hasError;
    tab.errorMessage = errorMessage;
    notifyTabDataChanged(index, {HasErrorRole, ErrorMessageRole, TooltipRole});
}

void TabModel::notifyTabDataChanged(int index, const QList<int> &roles) {
    if (!isValidIndex(index))
        return;
    const QModelIndex modelIdx = createIndex(index, 0);
    emit dataChanged(modelIdx, modelIdx, roles);
}

void TabModel::refreshDisplayTitles() {
    const QStringList nextTitles = computeTabDisplayTitles(mTabs);
    const QStringList oldTitles = std::move(mTitles);
    mTitles = nextTitles;
    for (int i = 0; i < mTabs.size(); ++i) {
        if (i >= oldTitles.size() || oldTitles.at(i) != mTitles.at(i))
            notifyTabDataChanged(i, {TitleRole, FullNameRole, TooltipRole});
    }
}

QString TabModel::tooltipFor(int index) const {
    if (!isValidIndex(index))
        return {};
    const TabState &tab = mTabs.at(index);
    const QString native = nativeTabPath(tab.path);
    if (tab.hasError) {
        const QString reason = tab.errorMessage.isEmpty()
            ? QCoreApplication::translate(kTabTranslationContext, "Folder is unavailable")
            : tab.errorMessage;
        return native.isEmpty() ? reason : QStringLiteral("%1\n%2").arg(native, reason);
    }
    return native;
}

//------------------------------------------------------------------------------

TabFilterModel::TabFilterModel(QObject *parent) : QSortFilterProxyModel(parent) {}

QString TabFilterModel::searchQuery() const {
    return mSearchQuery;
}

void TabFilterModel::setSearchQuery(const QString &query) {
    if (mSearchQuery == query)
        return;
    mSearchQuery = query;
    emit searchQueryChanged();
    invalidateFilter();
}

bool TabFilterModel::filterAcceptsRow(int sourceRow,
                                      const QModelIndex &sourceParent) const {
    if (mSearchQuery.trimmed().isEmpty())
        return true;
    const QAbstractItemModel *src = sourceModel();
    if (!src)
        return true;
    const QModelIndex idx = src->index(sourceRow, 0, sourceParent);
    const QString needle = mSearchQuery.trimmed();
    const QString title = src->data(idx, TabModel::TitleRole).toString();
    const QString path = src->data(idx, TabModel::PathRole).toString();
    return title.contains(needle, Qt::CaseInsensitive) ||
           path.contains(needle, Qt::CaseInsensitive);
}
