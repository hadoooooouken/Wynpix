#pragma once

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QtTypes>

#include <memory>

#include "gui/quick/bridges/uisettings.h"
#include "gui/quick/render/imagerenderitem.h"
#include "gui/quick/render/thumbnailitem.h"

class FolderPeekLoader;
class QQuickWindow;
class ThumbnailListModel;

// Quick-preview overlay controller for the folder view: toggles a modal preview
// of the focused file without switching to document mode. Shows the item's
// cached thumbnail immediately while FolderPeekLoader decodes the full image in
// the background, and cancels stale requests on close or context changes.
// GUI thread only.
class FolderPeekController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by FolderViewController")
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged FINAL)
    Q_PROPERTY(ThumbnailHandle preview READ preview NOTIFY previewChanged FINAL)
    Q_PROPERTY(bool hasFullImage READ hasFullImage NOTIFY fullImageChanged FINAL)
    Q_PROPERTY(QRectF imageRect READ imageRect NOTIFY imageRectChanged FINAL)
    Q_PROPERTY(ImageRenderItem *view READ view WRITE setView NOTIFY viewChanged FINAL)

public:
    FolderPeekController(ThumbnailListModel &model, FolderPeekLoader &loader,
                         const UiSettingsSnapshot &settings,
                         QObject *parent = nullptr);
    ~FolderPeekController() override;

    [[nodiscard]] bool isActive() const;
    [[nodiscard]] ThumbnailHandle preview() const;
    [[nodiscard]] bool hasFullImage() const;
    [[nodiscard]] QRectF imageRect() const;
    [[nodiscard]] ImageRenderItem *view() const;
    void setView(ImageRenderItem *view);

    void applySettings(const UiSettingsSnapshot &settings);

    // Toggles the quick preview for the focused file of the grid. Ignores
    // empty selections and directory items.
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void open();
    Q_INVOKABLE void close();

    // Delivers the resolved filesystem path for index requested via
    // itemPathRequested(). Empty path cancels the pending preview.
    void onItemPathResolved(int index, const QString &filePath);

signals:
    void activeChanged();
    void previewChanged();
    void fullImageChanged();
    void imageRectChanged();
    void viewChanged();
    void itemPathRequested(int index);
    void notificationRequested(const QString &errorMessage);

private slots:
    void onImageLoaded(quint64 requestId, std::shared_ptr<const QImage> image);
    void onImageFailed(quint64 requestId, const QString &errorMessage);

private:
    void attachWindow(QQuickWindow *window);
    void pushViewState();
    void updatePlacement();
    void setImageRect(const QRectF &rect);
    void clearImageState();

    ThumbnailListModel &mModel;
    FolderPeekLoader &mLoader;
    UiSettingsSnapshot mSettings;
    QPointer<ImageRenderItem> mView;
    QPointer<QQuickWindow> mWindow;

    bool mActive = false;
    int mPendingIndex = -1;
    quint64 mRequestId = 0;
    ThumbnailHandle mPreview;
    std::shared_ptr<const QImage> mImage;
    QRectF mImageRect;
};
