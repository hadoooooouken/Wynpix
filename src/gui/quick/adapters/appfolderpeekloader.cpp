#include "appfolderpeekloader.h"

#include <QDebug>
#include <QFileInfo>
#include <QMetaObject>

#include <utility>

#include "sourcecontainers/image.h"
#include "utils/decodecontext.h"
#include "utils/imagefactory.h"

namespace {
constexpr int kPeekWorkerThreadCount = 1;
} // namespace

AppFolderPeekLoader::AppFolderPeekLoader(QObject *parent)
    : FolderPeekLoader(parent) {
    mPool.setMaxThreadCount(kPeekWorkerThreadCount);
}

AppFolderPeekLoader::~AppFolderPeekLoader() {
    mAlive->store(false, std::memory_order_release);
    if (mCurrentStop) {
        mCurrentStop->request_stop();
        mCurrentStop.reset();
    }
    mActiveRequestId = 0;
    mPool.waitForDone();
}

void AppFolderPeekLoader::load(quint64 requestId, const QString &path) {
    cancel(mActiveRequestId);
    mActiveRequestId = requestId;

    auto stopSource = std::make_shared<std::stop_source>();
    mCurrentStop = stopSource;
    const std::stop_token token = stopSource->get_token();
    std::shared_ptr<std::atomic<bool>> alive = mAlive;

    mPool.start([this, requestId, path, token, alive = std::move(alive)]() {
        if (token.stop_requested() || !alive->load(std::memory_order_acquire))
            return;

        const DecodeContext context{.cancellationToken = token};
        std::shared_ptr<Image> image = ImageFactory::createImage(path, context);
        std::shared_ptr<const QImage> displayImage;
        if (image && image->isLoaded() && !token.stop_requested())
            displayImage = image->getDisplayImage();

        if (token.stop_requested() || !alive->load(std::memory_order_acquire))
            return;

        QString errorMessage;
        if (!displayImage || displayImage->isNull()) {
            qWarning() << "AppFolderPeekLoader: failed to decode" << path;
            errorMessage = tr("Could not open \"%1\".").arg(QFileInfo(path).fileName());
        }

        if (!alive->load(std::memory_order_acquire))
            return;

        const bool queued = QMetaObject::invokeMethod(
            this,
            [this, requestId, displayImage = std::move(displayImage),
             errorMessage = std::move(errorMessage)]() mutable {
                if (requestId != mActiveRequestId)
                    return;
                if (displayImage && !displayImage->isNull())
                    emit loaded(requestId, std::move(displayImage));
                else
                    emit failed(requestId, errorMessage);
            },
            Qt::QueuedConnection);
        if (!queued) {
            qWarning() << "AppFolderPeekLoader: failed to deliver decode result for"
                       << path;
        }
    });
}

void AppFolderPeekLoader::cancel(quint64 requestId) {
    if (requestId == 0 || requestId != mActiveRequestId)
        return;
    mActiveRequestId = 0;
    if (mCurrentStop) {
        mCurrentStop->request_stop();
        mCurrentStop.reset();
    }
}
