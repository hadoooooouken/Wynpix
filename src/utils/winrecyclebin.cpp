#include "utils/winrecyclebin.h"

#include <QDebug>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QVector>

#ifndef STRICT_TYPED_ITEMIDS
#define STRICT_TYPED_ITEMIDS
#endif
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstddef>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr UINT kContextMenuFirstId = 1;
constexpr UINT kContextMenuLastId = 0x7FFF;
constexpr char kUndeleteVerb[] = "undelete";
constexpr wchar_t kUndeleteVerbWide[] = L"undelete";
constexpr SHCONTF kRecycleBinEnumFlags =
    SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN;

template<typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() { reset(); }

    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;

    ComPtr(ComPtr &&other) noexcept : mPtr(std::exchange(other.mPtr, nullptr)) {}
    ComPtr &operator=(ComPtr &&other) noexcept {
        if (this != &other) {
            reset();
            mPtr = std::exchange(other.mPtr, nullptr);
        }
        return *this;
    }

    void reset() noexcept {
        if (mPtr) {
            mPtr->Release();
            mPtr = nullptr;
        }
    }

    [[nodiscard]] T *get() const noexcept { return mPtr; }
    [[nodiscard]] T **put() noexcept {
        reset();
        return &mPtr;
    }
    [[nodiscard]] T *operator->() const noexcept { return mPtr; }
    [[nodiscard]] explicit operator bool() const noexcept { return mPtr != nullptr; }

private:
    T *mPtr = nullptr;
};

template<typename T>
struct CoTaskMemDeleter {
    void operator()(T *ptr) const noexcept {
        if (ptr)
            CoTaskMemFree(ptr);
    }
};

template<typename T>
using CoTaskMemPtr = std::unique_ptr<T, CoTaskMemDeleter<T>>;

struct HMenuDeleter {
    void operator()(HMENU menu) const noexcept {
        if (menu)
            DestroyMenu(menu);
    }
};

using HMenuPtr = std::unique_ptr<std::remove_pointer_t<HMENU>, HMenuDeleter>;

class ComApartmentGuard {
public:
    ComApartmentGuard() noexcept
        : mResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartmentGuard() {
        if (mResult == S_OK || mResult == S_FALSE)
            CoUninitialize();
    }

    ComApartmentGuard(const ComApartmentGuard &) = delete;
    ComApartmentGuard &operator=(const ComApartmentGuard &) = delete;

    [[nodiscard]] bool isStaReady() const noexcept {
        return mResult == S_OK || mResult == S_FALSE;
    }
    [[nodiscard]] HRESULT result() const noexcept { return mResult; }

private:
    HRESULT mResult = E_FAIL;
};

enum class DiskPresence {
    Absent,
    ExistsAsFile,
    ExistsAsDir,
    AccessError
};

[[nodiscard]] QString normalizeWinPath(const QString &path) {
    return QDir::toNativeSeparators(QDir::cleanPath(path)).toLower();
}

[[nodiscard]] DiskPresence probeDiskPath(const QString &path) {
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    const DWORD attrs = GetFileAttributesW(native.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            return DiskPresence::Absent;
        return DiskPresence::AccessError;
    }
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0
        ? DiskPresence::ExistsAsDir
        : DiskPresence::ExistsAsFile;
}

[[nodiscard]] bool matchesExpectedType(const TrashedEntry &entry, DiskPresence presence) noexcept {
    return entry.isDir
        ? (presence == DiskPresence::ExistsAsDir)
        : (presence == DiskPresence::ExistsAsFile);
}

void classifyPendingEntries(const QList<TrashedEntry> &entries,
                            UndoRestoreReport &report,
                            QList<TrashedEntry> &pendingEntries,
                            QHash<QString, qsizetype> &indexByTrashPath) {
    QSet<QString> seenOriginalPaths;
    pendingEntries.reserve(entries.size());

    for (const TrashedEntry &entry : entries) {
        if (entry.originalPath.isEmpty()) {
            report.failed.append(entry);
            continue;
        }
        if (entry.trashPath.isEmpty()) {
            report.missing.append(entry);
            continue;
        }

        const QString normalizedOriginal = normalizeWinPath(entry.originalPath);
        const DiskPresence presence = probeDiskPath(entry.originalPath);
        if (presence == DiskPresence::ExistsAsFile ||
            presence == DiskPresence::ExistsAsDir ||
            seenOriginalPaths.contains(normalizedOriginal)) {
            report.collisions.append(entry);
            continue;
        }
        if (presence == DiskPresence::AccessError) {
            report.failed.append(entry);
            continue;
        }

        const QString normalizedTrash = normalizeWinPath(entry.trashPath);
        if (indexByTrashPath.contains(normalizedTrash)) {
            report.failed.append(entry);
            continue;
        }

        seenOriginalPaths.insert(normalizedOriginal);
        indexByTrashPath.insert(normalizedTrash, pendingEntries.size());
        pendingEntries.append(entry);
    }
}

struct MatchedRecycleItem {
    qsizetype pendingIndex = -1;
    CoTaskMemPtr<ITEMID_CHILD> childPidl;
};

[[nodiscard]] std::vector<MatchedRecycleItem> findMatchingRecycleItems(
    IShellFolder *recycleBinFolder,
    IEnumIDList *enumerator,
    const QList<TrashedEntry> &pendingEntries,
    const QHash<QString, qsizetype> &indexByTrashPath,
    UndoRestoreReport &report) {
    std::vector<MatchedRecycleItem> matchedItems;
    matchedItems.reserve(static_cast<std::size_t>(pendingEntries.size()));
    QVector<bool> matchedMask(pendingEntries.size(), false);

    while (matchedItems.size() < static_cast<std::size_t>(pendingEntries.size())) {
        PITEMID_CHILD rawChildPidl = nullptr;
        ULONG fetched = 0;
        const HRESULT nextHr = enumerator->Next(1, &rawChildPidl, &fetched);
        CoTaskMemPtr<ITEMID_CHILD> childPidl(rawChildPidl);
        if (nextHr != S_OK || fetched == 0 || !childPidl)
            break;

        ComPtr<IShellItem> shellItem;
        const HRESULT itemHr = SHCreateItemWithParent(
            nullptr, recycleBinFolder, childPidl.get(),
            IID_PPV_ARGS(shellItem.put()));
        if (FAILED(itemHr) || !shellItem)
            continue;

        wchar_t *rawPath = nullptr;
        const HRESULT nameHr = shellItem->GetDisplayName(SIGDN_FILESYSPATH, &rawPath);
        const CoTaskMemPtr<wchar_t> pathGuard(rawPath);
        if (FAILED(nameHr) || !pathGuard)
            continue;

        const QString normalized = normalizeWinPath(QString::fromWCharArray(pathGuard.get()));
        const auto it = indexByTrashPath.constFind(normalized);
        if (it == indexByTrashPath.constEnd())
            continue;

        const qsizetype pendingIndex = it.value();
        if (matchedMask.at(pendingIndex))
            continue;

        matchedMask[pendingIndex] = true;
        matchedItems.push_back({pendingIndex, std::move(childPidl)});
    }

    for (qsizetype i = 0; i < pendingEntries.size(); ++i) {
        if (!matchedMask.at(i))
            report.missing.append(pendingEntries.at(i));
    }

    return matchedItems;
}

void appendEntriesAsFailed(const std::vector<MatchedRecycleItem> &matchedItems,
                           const QList<TrashedEntry> &pendingEntries,
                           UndoRestoreReport &report) {
    for (const MatchedRecycleItem &item : matchedItems)
        report.failed.append(pendingEntries.at(item.pendingIndex));
}

} // namespace

RecycleBinStaThread::RecycleBinStaThread(QObject *parent)
    : QThread(parent) {}

RecycleBinStaThread::~RecycleBinStaThread() {
    quit();
    wait();
}

void RecycleBinStaThread::run() {
    const ComApartmentGuard comGuard;
    if (!comGuard.isStaReady()) {
        qWarning() << "RecycleBinStaThread: CoInitializeEx(STA) failed:"
                   << Qt::hex << comGuard.result();
    }
    exec();
}

namespace WinRecycleBin {

UndoRestoreReport restore(const TrashBatch &batch) {
    UndoRestoreReport report{
        .sourceDir = batch.sourceDir,
        .fromSourceList = batch.fromSourceList,
    };
    if (batch.entries.isEmpty())
        return report;

    QList<TrashedEntry> pendingEntries;
    QHash<QString, qsizetype> indexByTrashPath;
    classifyPendingEntries(batch.entries, report, pendingEntries, indexByTrashPath);
    if (pendingEntries.isEmpty())
        return report;

    const ComApartmentGuard comGuard;
    if (!comGuard.isStaReady()) {
        qWarning() << "WinRecycleBin::restore: STA COM initialization failed:"
                   << Qt::hex << comGuard.result();
        report.failed.append(pendingEntries);
        return report;
    }

    PIDLIST_ABSOLUTE rawRecycleBinPidl = nullptr;
    HRESULT hr = SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT,
                                        nullptr, &rawRecycleBinPidl);
    const CoTaskMemPtr<ITEMIDLIST_ABSOLUTE> recycleBinPidl(rawRecycleBinPidl);
    if (FAILED(hr) || !recycleBinPidl) {
        qWarning() << "WinRecycleBin::restore: SHGetKnownFolderIDList failed:"
                   << Qt::hex << hr;
        report.failed.append(pendingEntries);
        return report;
    }

    ComPtr<IShellFolder> recycleBinFolder;
    hr = SHBindToObject(nullptr, recycleBinPidl.get(), nullptr,
                        IID_PPV_ARGS(recycleBinFolder.put()));
    if (FAILED(hr) || !recycleBinFolder) {
        qWarning() << "WinRecycleBin::restore: SHBindToObject failed:"
                   << Qt::hex << hr;
        report.failed.append(pendingEntries);
        return report;
    }

    ComPtr<IEnumIDList> enumerator;
    hr = recycleBinFolder->EnumObjects(nullptr, kRecycleBinEnumFlags, enumerator.put());
    if (FAILED(hr)) {
        qWarning() << "WinRecycleBin::restore: EnumObjects failed:"
                   << Qt::hex << hr;
        report.failed.append(pendingEntries);
        return report;
    }
    if (!enumerator) {
        report.missing.append(pendingEntries);
        return report;
    }

    const std::vector<MatchedRecycleItem> matchedItems = findMatchingRecycleItems(
        recycleBinFolder.get(), enumerator.get(), pendingEntries, indexByTrashPath, report);
    if (matchedItems.empty())
        return report;

    std::vector<PCUITEMID_CHILD> pidlRefs;
    pidlRefs.reserve(matchedItems.size());
    for (const MatchedRecycleItem &item : matchedItems)
        pidlRefs.push_back(item.childPidl.get());

    ComPtr<IContextMenu> contextMenu;
    hr = recycleBinFolder->GetUIObjectOf(
        nullptr, static_cast<UINT>(pidlRefs.size()), pidlRefs.data(),
        IID_IContextMenu, nullptr, reinterpret_cast<void **>(contextMenu.put()));
    if (FAILED(hr) || !contextMenu) {
        qWarning() << "WinRecycleBin::restore: GetUIObjectOf(IContextMenu) failed:"
                   << Qt::hex << hr;
        appendEntriesAsFailed(matchedItems, pendingEntries, report);
        return report;
    }

    const HMenuPtr menu(CreatePopupMenu());
    if (!menu) {
        qWarning() << "WinRecycleBin::restore: CreatePopupMenu failed:" << GetLastError();
        appendEntriesAsFailed(matchedItems, pendingEntries, report);
        return report;
    }

    hr = contextMenu->QueryContextMenu(menu.get(), 0, kContextMenuFirstId,
                                       kContextMenuLastId, CMF_NORMAL);
    if (FAILED(hr)) {
        qWarning() << "WinRecycleBin::restore: QueryContextMenu failed:" << Qt::hex << hr;
        appendEntriesAsFailed(matchedItems, pendingEntries, report);
        return report;
    }

    CMINVOKECOMMANDINFOEX invokeInfo{};
    invokeInfo.cbSize = sizeof(invokeInfo);
    invokeInfo.fMask = CMIC_MASK_UNICODE | CMIC_MASK_FLAG_NO_UI;
    invokeInfo.lpVerb = kUndeleteVerb;
    invokeInfo.lpVerbW = kUndeleteVerbWide;
    invokeInfo.nShow = SW_HIDE;

    hr = contextMenu->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO *>(&invokeInfo));
    if (FAILED(hr)) {
        qWarning() << "WinRecycleBin::restore: InvokeCommand(undelete) failed:"
                   << Qt::hex << hr;
    }

    for (const MatchedRecycleItem &item : matchedItems) {
        const TrashedEntry &entry = pendingEntries.at(item.pendingIndex);
        const DiskPresence presence = probeDiskPath(entry.originalPath);
        if (matchesExpectedType(entry, presence))
            report.restored.append(entry);
        else
            report.failed.append(entry);
    }

    return report;
}

} // namespace WinRecycleBin
