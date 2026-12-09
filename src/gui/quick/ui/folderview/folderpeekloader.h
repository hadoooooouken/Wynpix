#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QtTypes>

#include <memory>

// Asynchronous full-image decode service for FolderPeekController.
// The application provides the implementation over ImageFactory so the
// wynpix.ui module keeps no direct dependency on format decoders or Settings.
// GUI thread only; signals arrive on the GUI thread.
class FolderPeekLoader : public QObject {
    Q_OBJECT

public:
    ~FolderPeekLoader() override;

    virtual void load(quint64 requestId, const QString &path) = 0;
    virtual void cancel(quint64 requestId) = 0;

signals:
    void loaded(quint64 requestId, std::shared_ptr<const QImage> image);
    void failed(quint64 requestId, const QString &errorMessage);

protected:
    explicit FolderPeekLoader(QObject *parent = nullptr);
};
