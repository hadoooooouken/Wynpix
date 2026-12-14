#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>

#include <optional>

#include "components/foldertabs/tabstate.h"

// Lightweight list model holding compact TabState entries for all open folder
// tabs. Disambiguated titles and native tooltips are derived automatically
// whenever the tab list or any tab's path changes. GUI thread only.
class TabModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
    Q_PROPERTY(int activeIndex READ activeIndex NOTIFY activeIndexChanged FINAL)

public:
    enum Role {
        TabIdRole = Qt::UserRole + 1,
        PathRole,
        TitleRole,
        FullNameRole,
        TooltipRole,
        ActiveRole,
        HasErrorRole,
        ErrorMessageRole,
    };
    Q_ENUM(Role)

    explicit TabModel(QObject *parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int count() const;
    [[nodiscard]] int activeIndex() const;
    [[nodiscard]] bool isEmpty() const;
    [[nodiscard]] bool isValidIndex(int index) const;

    [[nodiscard]] const QList<TabState> &tabs() const;
    [[nodiscard]] std::optional<TabState> tabAt(int index) const;
    [[nodiscard]] std::optional<TabState> activeTab() const;
    [[nodiscard]] TabState *mutableTabAt(int index);
    [[nodiscard]] TabState *mutableActiveTab();
    [[nodiscard]] Q_INVOKABLE QString titleAt(int index) const;
    [[nodiscard]] Q_INVOKABLE bool hasErrorAt(int index) const;

    [[nodiscard]] int indexOfId(quint64 tabId) const;
    [[nodiscard]] int indexOfPath(const QString &path) const;

    void setTabs(QList<TabState> tabs, int activeIndex);
    int insertTab(int index, TabState tab);
    bool removeTab(int index);
    bool removeTabsExcept(int keepIndex);
    bool removeTabsToLeft(int index);
    bool removeTabsToRight(int index);
    bool moveTab(int fromIndex, int toIndex);

    bool setActiveIndex(int index);
    void setTabPath(int index, const QString &path);
    void setTabError(int index, bool hasError, const QString &errorMessage);
    void notifyTabDataChanged(int index, const QList<int> &roles = {});

signals:
    void countChanged();
    void activeIndexChanged();

private:
    void refreshDisplayTitles();
    [[nodiscard]] QString tooltipFor(int index) const;

    QList<TabState> mTabs;
    QStringList mTitles;
    int mActiveIndex = -1;
};

// Filters TabModel by title or native folder path for the all-tabs popup menu.
class TabFilterModel : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchQueryChanged FINAL)

public:
    explicit TabFilterModel(QObject *parent = nullptr);

    [[nodiscard]] QString searchQuery() const;
    void setSearchQuery(const QString &query);

signals:
    void searchQueryChanged();

protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow,
                                        const QModelIndex &sourceParent) const override;

private:
    QString mSearchQuery;
};
