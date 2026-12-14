#pragma once

#include <QHash>
#include <QImageReader>
#include <QObject>
#include <QPdfDocument>
#include <QString>
#include <QThreadPool>
#include <QVector>
#include <QtTypes>
#include <atomic>
#include <memory>
#include <mutex>
#include <stop_token>
#include <vector>

#include "3rdparty/kimageformats/zipreader_p.h"
#include "gui/quick/ui/overlays/pagegridbackend.h"

class PageThumbnailCache;
class QFile;

// Decodes and caches multi-page document thumbnails off the GUI thread using two
// strategies:
// - Strategy A (ZIP/CBZ, PDF, DjVu, TIFF): priority-ordered viewport +/- 20
//   tasks dropping distant unstarted work. ZIP/DjVu/TIFF run on a 2-4 thread
//   pool with SessionReaderPool (promptly closing all idle handles on
//   pause/clear); PDF runs on a dedicated 1-thread pool serialized by PDFium's
//   process-wide mutex.
// - Strategy B (RAR/CBR, 7Z/CB7): single-threaded sequential pass through
//   UnrarReader::iterateImageEntries / SevenZipReader::iterateImageEntries
//   with batched model updates (every 6 previews or ~50 ms).
class PageThumbnailController final : public PageGridBackend {
    Q_OBJECT
public:
    static constexpr int kThumbnailMaxEdge = 320;
    static constexpr int kViewportPadding = 20;
    static constexpr int kMinPoolThreads = 2;
    static constexpr int kMaxPoolThreads = 4;
    static constexpr int kSequentialBatchSize = 6;
    static constexpr int kSequentialBatchIntervalMs = 50;

    PageThumbnailController(std::shared_ptr<PageThumbnailCache> cache,
                            int memoryAllocationLimitMb,
                            QObject *parent = nullptr);
    ~PageThumbnailController() override;

    void setMemoryAllocationLimitMb(int limitMb);

    void openDocument(quint64 generation, const PageDocumentSpec &spec) override;
    void requestVisibleRange(quint64 generation, int first, int last) override;
    void pauseOrCancel(quint64 generation) override;
    void clearDocument(quint64 generation) override;
    [[nodiscard]] bool hasCachedThumbnail(quint64 generation, int pageIndex) const override;

    struct WorkerReader {
        std::unique_ptr<QFile> zipFile;
        WynpixZipInternal::DeviceReadContext zipContext;
        std::unique_ptr<WynpixZipInternal::ZipReader> zipReader;
        bool zipFailed = false;

        std::unique_ptr<QPdfDocument> pdfDoc;
        bool pdfFailed = false;

        std::unique_ptr<QImageReader> imageReader;

        ~WorkerReader();
        void reset(QThreadPool *pdfCleanupPool = nullptr);
    };

    // Per-document reader pool: worker threads borrow an open WorkerReader for
    // the duration of one task and return it when idle. closeIdle() closes all
    // idle file/image handles immediately on the caller thread and dispatches
    // any open QPdfDocument cleanup to pdfPool so the GUI thread never blocks
    // on PDFium's mutex.
    class SessionReaderPool final {
    public:
        explicit SessionReaderPool(QThreadPool *pdfCleanupPool = nullptr);
        ~SessionReaderPool();

        SessionReaderPool(const SessionReaderPool &) = delete;
        SessionReaderPool &operator=(const SessionReaderPool &) = delete;

        [[nodiscard]] std::unique_ptr<WorkerReader> acquire();
        void release(std::unique_ptr<WorkerReader> reader, bool cancelled);
        void closeIdle();
        void reopen();

    private:
        QThreadPool *mPdfCleanupPool = nullptr;
        std::mutex mMutex;
        std::vector<std::unique_ptr<WorkerReader>> mIdle;
        bool mClosed = false;
    };

    struct SharedZipIndex {
        std::once_flag once;
        QVector<WynpixZipInternal::ZipPageEntry> pages;
        bool valid = false;
    };

private:
    enum class Strategy { None, RandomAccess, Sequential };
    enum class PageState { Pending, Queued, Ready, Failed };

    void stopActiveWorkers();
    void startSequentialPass();
    void onRandomAccessTaskFinished(
        quint64 generation, int pageIndex,
        const std::shared_ptr<std::atomic_bool> &taskCancel,
        double aspectRatio, bool ok, bool cancelled);

    std::shared_ptr<PageThumbnailCache> mCache;
    int mMemoryAllocationLimitMb = 2048;

    quint64 mGeneration = 0;
    quint64 mSequentialRunId = 0;
    PageDocumentSpec mSpec;
    Strategy mStrategy = Strategy::None;
    bool mSequentialRunning = false;
    bool mSequentialCompleted = false;

    std::shared_ptr<std::atomic_bool> mSessionCancel;
    std::shared_ptr<std::stop_source> mStopSource;
    std::shared_ptr<SharedZipIndex> mSharedZipIndex;
    std::shared_ptr<SessionReaderPool> mSessionReaders;

    QHash<int, std::shared_ptr<std::atomic_bool>> mQueuedTasks;
    QVector<PageState> mStates;

    QThreadPool mRandomAccessPool;
    QThreadPool mPdfPool;
    QThreadPool mSequentialPool;
};
