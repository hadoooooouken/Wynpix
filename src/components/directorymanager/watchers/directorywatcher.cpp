#include "directorywatcher_p.h"

#include "windows/windowswatcher.h"

namespace {
// Exceeds WindowsWorker's 2000 ms IOCP drain deadline so normal handle cleanup
// completes before the wait expires.
constexpr unsigned long kStopWaitTimeoutMs = 3000;
} // namespace

DirectoryWatcherPrivate::DirectoryWatcherPrivate(DirectoryWatcher* qq, WatcherWorker* w) :
    q_ptr(qq),
    worker(w),
    workerThread(new QThread())
{
}

DirectoryWatcher::~DirectoryWatcher() {
    delete d_ptr;
    d_ptr = nullptr;
}

// Move this function to some creational class
DirectoryWatcher *DirectoryWatcher::newInstance()
{
    DirectoryWatcher* watcher;

    watcher = new WindowsWatcher();

    return watcher;
}

void DirectoryWatcher::setWatchPath(const QString& path) {
    Q_D(DirectoryWatcher);
    d->currentDirectory = path;
}

QString DirectoryWatcher::watchPath() const {
    Q_D(const DirectoryWatcher);
    return d->currentDirectory;
}

void DirectoryWatcher::observe()
{
    Q_D(DirectoryWatcher);
    if(!d->workerThread->isRunning()) {
        d->pendingRestart = false;
        d->worker->setRunning(true);
        d->workerThread->start();
    } else if(!d->worker->isWorkerRunning()) {
        // Thread is currently shutting down from a previous stop request.
        // Queue restart after the thread has fully stopped.
        d->pendingRestart = true;
        d->worker->setRunning(true);
    }
}

void DirectoryWatcher::stopObserving()
{
    Q_D(DirectoryWatcher);
    d->pendingRestart = false;
    d->worker->setRunning(false);
}

bool DirectoryWatcher::stopObservingAndWait()
{
    Q_D(DirectoryWatcher);
    d->pendingRestart = false;
    d->worker->setRunning(false);
    // Tell the thread's event loop to exit directly: the finished()->quit()
    // connection is queued to the GUI thread, which would deadlock while we
    // block inside wait().
    d->workerThread->quit();
    if (!d->workerThread->isRunning())
        return true;
    const bool stopped = d->workerThread->wait(kStopWaitTimeoutMs);
    if (!stopped)
        qCritical() << "[DirectoryWatcher] Timed out waiting for watcher thread to stop for"
                    << d->currentDirectory;
    return stopped;
}

bool DirectoryWatcher::isObserving()
{
    Q_D(DirectoryWatcher);
    return d->workerThread->isRunning();
}

DirectoryWatcher::DirectoryWatcher(DirectoryWatcherPrivate* ptr) {
    d_ptr = ptr;
}
