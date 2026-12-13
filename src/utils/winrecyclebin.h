#pragma once

#include <QThread>

#include "components/trashundo/trashundotypes.h"

// Dedicated worker thread running a Windows COM Single-Threaded Apartment (STA)
// with an active Qt/Win32 event loop for Shell context-menu operations.
class RecycleBinStaThread final : public QThread {
    Q_OBJECT

public:
    explicit RecycleBinStaThread(QObject *parent = nullptr);
    ~RecycleBinStaThread() override;

    RecycleBinStaThread(const RecycleBinStaThread &) = delete;
    RecycleBinStaThread &operator=(const RecycleBinStaThread &) = delete;

protected:
    void run() override;
};

namespace WinRecycleBin {

// Restores all entries of batch from the Windows Recycle Bin in a single pass
// over FOLDERID_RecycleBinFolder using the Shell "undelete" verb. Must run on
// an STA thread (such as RecycleBinStaThread).
[[nodiscard]] UndoRestoreReport restore(const TrashBatch &batch);

} // namespace WinRecycleBin
