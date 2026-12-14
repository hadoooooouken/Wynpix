#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVector>
#include <QtQml/qqmlregistration.h>
#include <QtTypes>

#include "gui/quick/ui/overlays/pagegridbackend.h"

// List model backing the Page Overview grid (PageGridView.qml).
// Exposes PageIndexRole, StateRole, ThumbnailUrlRole, and AspectRatioRole.
// Owned by PageOverviewController. GUI thread only.
class PageGridModel final : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by PageOverviewController")
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged FINAL)
    Q_PROPERTY(int currentPageIndex READ currentPageIndex NOTIFY currentPageIndexChanged FINAL)
    Q_PROPERTY(quint64 generation READ generation NOTIFY generationChanged FINAL)

public:
    static constexpr int kEvictionCheckPadding = 20;

    enum class PageState { Pending, Ready, Failed };
    Q_ENUM(PageState)

    enum Role {
        PageIndexRole = Qt::UserRole + 1,
        StateRole,
        ThumbnailUrlRole,
        AspectRatioRole
    };
    Q_ENUM(Role)

    explicit PageGridModel(PageGridBackend *backend = nullptr, QObject *parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int currentPageIndex() const;
    [[nodiscard]] quint64 generation() const;

    void resetForDocument(const PageDocumentSpec &spec);
    void clear();
    void pause();
    void setCurrentPageIndex(int pageIndex);

    Q_INVOKABLE void requestVisibleRange(int first, int last);
    Q_INVOKABLE void activatePage(int index);

signals:
    void countChanged();
    void currentPageIndexChanged();
    void generationChanged();
    void pageActivated(int pageIndex);

private slots:
    void onBatchReady(quint64 generation, const QVector<PageThumbnailUpdate> &updates);
    void onGenerationCompleted(quint64 generation, bool markRemainingFailed);

private:
    struct PageItem {
        PageState state = PageState::Pending;
        double aspectRatio = 1.0;
        quint32 revision = 0;
    };

    void emitDataChangedForIndices(QVector<int> &indices);

    PageGridBackend *mBackend = nullptr;
    quint64 mGeneration = 0;
    int mCurrentPageIndex = 0;
    QVector<PageItem> mItems;
};
