#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <QtTypes>

// Document metadata handed from PageOverviewController to the thumbnail backend.
struct PageDocumentSpec {
    QString filePath;
    QString format;
    int pageCount = 0;

    friend bool operator==(const PageDocumentSpec &, const PageDocumentSpec &) = default;
};

// Incremental thumbnail decode result emitted by the backend for one page.
struct PageThumbnailUpdate {
    int pageIndex = 0;
    double aspectRatio = 1.0;
    bool ready = false;
};

// Abstract backend interface for generating and caching multi-page document
// thumbnails off the GUI thread. Concrete implementation lives in
// components/pageoverview/ so wynpix.ui stays independent of archive/PDF/DjVu
// decoders. GUI thread only (signals arrive on GUI thread).
class PageGridBackend : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~PageGridBackend() override = default;

    // Prepares the backend for a new document generation. Previous work is
    // cancelled by clearDocument() or superseded by generation.
    virtual void openDocument(quint64 generation, const PageDocumentSpec &spec) = 0;

    // Requests thumbnails for the currently visible page range [first, last].
    // Random-access backends prioritize [first, last] +/- padding and drop
    // distant queued tasks; sequential backends ensure the single-pass stream
    // is running.
    virtual void requestVisibleRange(quint64 generation, int first, int last) = 0;

    // Stops active workers when the overview closes without changing document,
    // keeping already-cached thumbnails in RAM for quick re-open.
    virtual void pauseOrCancel(quint64 generation) = 0;

    // Cancels active workers and drops cached thumbnails for generation when
    // switching or closing the document.
    virtual void clearDocument(quint64 generation) = 0;

    // True when a thumbnail for (generation, pageIndex) is currently resident
    // in the RAM cache.
    [[nodiscard]] virtual bool hasCachedThumbnail(quint64 generation, int pageIndex) const = 0;

signals:
    void batchReady(quint64 generation, const QVector<PageThumbnailUpdate> &updates);
    void generationCompleted(quint64 generation, bool markRemainingFailed);
};
