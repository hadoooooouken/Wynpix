#pragma once

#include <QThreadPool>

#include <atomic>
#include <memory>
#include <stop_token>

#include "gui/quick/ui/folderview/folderpeekloader.h"

// Application implementation of FolderPeekLoader over ImageFactory.
// Runs at most one background decode at a time on a dedicated QThreadPool,
// cancels stale requests via std::stop_token, and validates requestId on the
// GUI thread before publishing the decoded display image. GUI thread only.
class AppFolderPeekLoader final : public FolderPeekLoader {
    Q_OBJECT

public:
    explicit AppFolderPeekLoader(QObject *parent = nullptr);
    ~AppFolderPeekLoader() override;

    void load(quint64 requestId, const QString &path) override;
    void cancel(quint64 requestId) override;

private:
    quint64 mActiveRequestId = 0;
    std::shared_ptr<std::stop_source> mCurrentStop;
    std::shared_ptr<std::atomic<bool>> mAlive = std::make_shared<std::atomic<bool>>(true);
    // Declared last: destroyed first, waiting for the active worker to finish.
    QThreadPool mPool;
};
