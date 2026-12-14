/*
    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#include "unrarreader_p.h"
#include "archivepageutils_p.h"

// Windows types (HANDLE, LPARAM, CALLBACK, …) must be visible before dll.hpp.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// Keep windows.h from defining min/max macros: they break std::numeric_limits<T>::max().
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// UnRAR embedded library API (RARDLL mode).
// Compiled definitions: RARDLL, UNRAR, SILENT are set on wynpix_unrar_sdk,
// not on this translation unit.  We only consume the public C API declared here.
#include "dll.hpp"

#include <QFileInfo>
#include <QString>
#include <QVector>

#include <algorithm>
#include <limits>
#include <utility>
#include <wchar.h>

namespace WynpixRarInternal {

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

namespace {

// Conservative limitation: the indexer reads names through
// RARHeaderDataEx::FileNameW, a fixed buffer that UnRAR fills with wcsncpyz(),
// so longer names are silently truncated to (buffer size - 1) characters.
// A name that fills the buffer cannot be told apart from a truncated one, so
// such entries are skipped instead of being matched on a possibly cut-off
// extension. Supporting longer names would require the FileNameEx buffer.
constexpr size_t kRarFileNameBufferChars =
    sizeof(RARHeaderDataEx::FileNameW) / sizeof(wchar_t);
constexpr size_t kRarMaximumReliableFileNameChars = kRarFileNameBufferChars - 1;

// Natural-order comparator used to sort collected image entries.
bool rarNaturalPathLessThan(const RarPageEntry &left, const RarPageEntry &right)
{
    return WynpixArchiveUtils::naturalPathLessThan(left.path, right.path);
}

// ---------------------------------------------------------------------------
// RAII wrapper for the opaque RAR HANDLE returned by RAROpenArchiveEx.
// ---------------------------------------------------------------------------
struct RarHandleDeleter {
    void operator()(HANDLE h) const noexcept
    {
        if (h)
            RARCloseArchive(h);
    }
};
using UniqueRarHandle = std::unique_ptr<void, RarHandleDeleter>;

// ---------------------------------------------------------------------------
// Context threaded through the extraction UNRARCALLBACK.
// ---------------------------------------------------------------------------
struct ExtractionContext {
    QByteArray *data = nullptr;
    quint64 maxBytes = 0;
    const UnrarReader::CancelCheck *isCancelled = nullptr;
    bool aborted = false;
};

// Reply to UCM_CHANGEVOLUME[W].  p2 is RAR_VOL_ASK when the next volume could
// not be found and RAR_VOL_NOTIFY when it was opened successfully.
int rarVolumeChangeResult(LPARAM p2) noexcept
{
    return p2 == RAR_VOL_NOTIFY ? 1 : -1;
}

// ---------------------------------------------------------------------------
// UNRARCALLBACK used during entry extraction (RAR_OM_EXTRACT).
//
// UCM_PROCESSDATA:
//   Accumulate the decompressed chunk (P1 = data pointer, P2 = byte count).
//   Return −1 to signal abort if the size limit is exceeded.
//
// UCM_CHANGEVOLUME / UCM_CHANGEVOLUMEW:
//   RAR_VOL_NOTIFY (next volume opened): return 1 (allow).
//   RAR_VOL_ASK (next volume is missing): return −1 (abort).  Returning 1 with
//   an unchanged name means "wait until the volume appears", which makes UnRAR
//   retry in a busy loop forever.  Aborting makes RARProcessFile return
//   ERAR_EOPEN, which we treat as a graceful failure.
//
// UCM_NEEDPASSWORD / UCM_NEEDPASSWORDW:
//   Return −1 (reject).  No password UI is provided for encrypted archives.
//
// UCM_LARGEDICT and any future message:
//   Return −1 (reject).
// ---------------------------------------------------------------------------
int CALLBACK rarExtractionCallback(UINT msg, LPARAM userData, LPARAM p1, LPARAM p2)
{
    switch (msg) {
    case UCM_PROCESSDATA: {
        auto *ctx = reinterpret_cast<ExtractionContext *>(static_cast<uintptr_t>(userData));
        if (!ctx || ctx->aborted
            || (ctx->isCancelled && (*ctx->isCancelled)())) {
            if (ctx)
                ctx->aborted = true;
            return -1;
        }

        // p1 is the data pointer (LPARAM is LONG_PTR, 64-bit on x64).
        const auto *addr = reinterpret_cast<const char *>(static_cast<uintptr_t>(p1));

        // p2 carries size_t cast to LPARAM.  For our capped sizes the value
        // is always positive and fits in quint64.
        if (p2 <= 0)
            return 1; // Zero-length write — nothing to do.
        const auto count = static_cast<quint64>(static_cast<DWORD_PTR>(p2));

        // Overflow-safe check: accumulated + count <= maxBytes
        const quint64 accumulated = static_cast<quint64>(ctx->data->size());
        if (count > ctx->maxBytes || accumulated > ctx->maxBytes - count) {
            ctx->aborted = true;
            return -1;
        }

        ctx->data->append(addr, static_cast<qsizetype>(count));
        return 1;
    }
    case UCM_CHANGEVOLUME:
    case UCM_CHANGEVOLUMEW:
        return rarVolumeChangeResult(p2);
    case UCM_NEEDPASSWORD:
    case UCM_NEEDPASSWORDW:
        return -1;
    default:
        // UCM_LARGEDICT (25) and any future messages: reject.
        return -1;
    }
}

// ---------------------------------------------------------------------------
// UNRARCALLBACK used during archive listing (RAR_OM_LIST).
// No data accumulation is needed; only volume / password messages matter.
// ---------------------------------------------------------------------------
int CALLBACK rarListingCallbackImpl(UINT msg, LPARAM /*userData*/, LPARAM /*p1*/, LPARAM p2)
{
    switch (msg) {
    case UCM_CHANGEVOLUME:
    case UCM_CHANGEVOLUMEW:
        return rarVolumeChangeResult(p2);
    case UCM_NEEDPASSWORD:
    case UCM_NEEDPASSWORDW:
        return -1;
    default:
        return -1;
    }
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// UnrarReader::Impl
// ---------------------------------------------------------------------------

struct UnrarReader::Impl {
    QString filePath;
    QVector<RarPageEntry> entries; // naturally-sorted image entries
    bool isSolidArchive = false;
    bool initialized = false;
};

// ---------------------------------------------------------------------------
// UnrarReader
// ---------------------------------------------------------------------------

UnrarReader::UnrarReader()
    : m_impl(std::make_unique<Impl>())
{
}

UnrarReader::~UnrarReader() = default;

bool UnrarReader::initialize(const QString &filePath, quint64 archiveSize)
{
    close();

    if (filePath.isEmpty()
        || archiveSize == 0
        || archiveSize > static_cast<quint64>(std::numeric_limits<qint64>::max())) {
        return false;
    }

    // Keep the wide path alive for the duration of the call.
    const std::wstring wpath = filePath.toStdWString();

    RAROpenArchiveDataEx openData{};
    openData.ArcNameW = const_cast<wchar_t *>(wpath.c_str());
    openData.OpenMode = RAR_OM_LIST;
    openData.OpFlags = ROADOF_SHARED;
    openData.Callback = rarListingCallbackImpl;
    openData.UserData = 0;

    UniqueRarHandle handle(RAROpenArchiveEx(&openData));

    if (!handle || openData.OpenResult != ERAR_SUCCESS)
        return false;

    // Reject archives with encrypted headers — no password UI.
    if (openData.Flags & ROADF_ENCHEADERS)
        return false;

    const bool isSolidArchive = (openData.Flags & ROADF_SOLID) != 0;

    quint32 scanOrder = 0;

    for (;;) {
        // Upper bound on the number of headers examined, regardless of how many
        // of them turn out to be images.
        if (scanOrder >= kRarMaximumScannedEntryCount)
            break;

        RARHeaderDataEx header{};
        const int readResult = RARReadHeaderEx(handle.get(), &header);

        if (readResult == ERAR_END_ARCHIVE)
            break;

        if (readResult != ERAR_SUCCESS) {
            // ERAR_BAD_DATA, ERAR_EOPEN (missing volume), ERAR_BAD_PASSWORD …
            // Stop scanning rather than hard-failing — entries collected so
            // far are still valid.
            break;
        }

        // Advance past the entry (list mode: just seeks to the next header).
        const int skipResult = RARProcessFileW(handle.get(), RAR_SKIP, nullptr, nullptr);
        if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE)
            break;

        // Skip directories.
        if (header.Flags & RHDF_DIRECTORY) {
            ++scanOrder;
            continue;
        }

        // Encrypted file data cannot be extracted without a password, so the
        // entry is never offered as a page.
        if (header.Flags & RHDF_ENCRYPTED) {
            // In the current implementation extractEntry() reopens the archive
            // and reaches the target with RAR_SKIP. In a solid archive that
            // skip may need to process the preceding entries, which is
            // impossible for an encrypted one without a password. Entries
            // after it therefore cannot be reliably extracted, so indexing
            // stops here. Entries indexed so far precede it and stay valid.
            if (isSolidArchive)
                break;
            ++scanOrder;
            continue;
        }

        // Build a normalized, null-safe path string.
        // RARHeaderDataEx.FileNameW is always null-terminated by the API, but
        // names that fill the buffer may have been truncated (see
        // kRarMaximumReliableFileNameChars).
        QString path = QString::fromWCharArray(header.FileNameW);
        if (path.isEmpty()
            || static_cast<size_t>(path.size()) >= kRarMaximumReliableFileNameChars) {
            ++scanOrder;
            continue;
        }
        path.replace(u'\\', u'/');

        // Reject traversal / hidden / junk entries.
        if (WynpixArchiveUtils::isHiddenOrJunkPath(path)) {
            ++scanOrder;
            continue;
        }

        // Only accept entries whose extension maps to a supported image format.
        const QByteArray fmt = WynpixArchiveUtils::pageFormat(path);
        if (fmt.isEmpty()) {
            ++scanOrder;
            continue;
        }

        // Combine the high and low 32-bit halves into a 64-bit uncompressed size.
        const quint64 unpSize = static_cast<quint64>(header.UnpSize)
            | (static_cast<quint64>(header.UnpSizeHigh) << 32);

        if (unpSize == 0 || unpSize > kRarMaximumPageSourceBytes) {
            ++scanOrder;
            continue;
        }

        // Hard cap on accepted image entries; nothing more can be added.
        if (m_impl->entries.size() >= static_cast<qsizetype>(kRarMaximumImageEntryCount))
            break;

        m_impl->entries.push_back({scanOrder, std::move(path), fmt, unpSize});
        ++scanOrder;
    }

    if (m_impl->entries.isEmpty())
        return false;

    std::sort(m_impl->entries.begin(), m_impl->entries.end(), rarNaturalPathLessThan);

    m_impl->filePath = filePath;
    m_impl->isSolidArchive = isSolidArchive;
    m_impl->initialized = true;
    return true;
}

quint32 UnrarReader::entryCount() const
{
    if (!m_impl->initialized)
        return 0;
    return static_cast<quint32>(m_impl->entries.size());
}

bool UnrarReader::entryInfo(quint32 sortedIndex, RarPageEntry &entry) const
{
    if (!m_impl->initialized
        || sortedIndex >= static_cast<quint32>(m_impl->entries.size())) {
        return false;
    }
    entry = m_impl->entries.at(static_cast<qsizetype>(sortedIndex));
    return true;
}

bool UnrarReader::extractEntry(quint32 archiveOrder, quint64 maxBytes, QByteArray &data)
{
    data.clear();

    if (!m_impl->initialized || m_impl->filePath.isEmpty() || maxBytes == 0)
        return false;

    const std::wstring wpath = m_impl->filePath.toStdWString();

    ExtractionContext ctx;
    ctx.data = &data;
    ctx.maxBytes = maxBytes;
    ctx.aborted = false;

    RAROpenArchiveDataEx openData{};
    openData.ArcNameW = const_cast<wchar_t *>(wpath.c_str());
    openData.OpenMode = RAR_OM_EXTRACT;
    openData.OpFlags = ROADOF_SHARED;
    openData.Callback = rarExtractionCallback;
    openData.UserData = reinterpret_cast<LPARAM>(&ctx);

    UniqueRarHandle handle(RAROpenArchiveEx(&openData));

    if (!handle || openData.OpenResult != ERAR_SUCCESS)
        return false;

    if (openData.Flags & ROADF_ENCHEADERS)
        return false;

    quint32 scanOrder = 0;
    bool found = false;

    for (;;) {
        RARHeaderDataEx header{};
        const int readResult = RARReadHeaderEx(handle.get(), &header);

        if (readResult == ERAR_END_ARCHIVE)
            break;

        if (readResult != ERAR_SUCCESS) {
            data.clear();
            return false;
        }

        if (scanOrder == archiveOrder) {
            // Extract this entry to memory via the UCM_PROCESSDATA callback.
            // RAR_TEST decompresses without writing to disk.
            const int processResult =
                RARProcessFileW(handle.get(), RAR_TEST, nullptr, nullptr);
            if (processResult != ERAR_SUCCESS || ctx.aborted) {
                data.clear();
                return false;
            }
            found = true;
            break;
        }

        // Skip entries before the target.
        // For solid archives, RAR_SKIP in RAR_OM_EXTRACT mode still
        // decompresses the entry internally (updating the LZ dictionary)
        // but does NOT invoke the UCM_PROCESSDATA callback, so our
        // accumulator stays clean.
        const int skipResult =
            RARProcessFileW(handle.get(), RAR_SKIP, nullptr, nullptr);
        if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE) {
            data.clear();
            return false;
        }

        ++scanOrder;
    }

    if (!found || data.isEmpty()) {
        data.clear();
        return false;
    }

    return true;
}

void UnrarReader::close()
{
    m_impl->entries.clear();
    m_impl->entries.squeeze();
    m_impl->filePath.clear();
    m_impl->isSolidArchive = false;
    m_impl->initialized = false;
}

bool UnrarReader::iterateImageEntries(const QString &filePath,
                                      const StreamEntryCallback &onEntry,
                                      const CancelCheck &isCancelled)
{
    if (!onEntry || filePath.isEmpty())
        return false;
    if (isCancelled && isCancelled())
        return false;

    const QFileInfo fileInfo(filePath);
    const qint64 rawSize = fileInfo.size();
    if (!fileInfo.isFile() || rawSize <= 0)
        return false;

    UnrarReader reader;
    if (!reader.initialize(filePath, static_cast<quint64>(rawSize)))
        return false;
    if (isCancelled && isCancelled())
        return false;

    struct TargetEntry {
        quint32 archiveOrder = 0;
        int sortedPageIndex = 0;
        QByteArray format;
        quint64 uncompressedSize = 0;
    };

    QVector<TargetEntry> targets;
    const QVector<RarPageEntry> &entries = reader.m_impl->entries;
    targets.reserve(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const RarPageEntry &entry = entries.at(i);
        targets.push_back({entry.archiveOrder, i, entry.format, entry.uncompressedSize});
    }

    std::sort(targets.begin(), targets.end(),
              [](const TargetEntry &left, const TargetEntry &right) {
                  return left.archiveOrder < right.archiveOrder;
              });

    const std::wstring wpath = filePath.toStdWString();
    QByteArray currentData;
    ExtractionContext ctx;
    ctx.data = &currentData;
    ctx.maxBytes = 0;
    ctx.isCancelled = &isCancelled;
    ctx.aborted = false;

    RAROpenArchiveDataEx openData{};
    openData.ArcNameW = const_cast<wchar_t *>(wpath.c_str());
    openData.OpenMode = RAR_OM_EXTRACT;
    openData.OpFlags = ROADOF_SHARED;
    openData.Callback = rarExtractionCallback;
    openData.UserData = reinterpret_cast<LPARAM>(&ctx);

    UniqueRarHandle handle(RAROpenArchiveEx(&openData));
    if (!handle || openData.OpenResult != ERAR_SUCCESS)
        return false;
    if (openData.Flags & ROADF_ENCHEADERS)
        return false;

    const bool isSolid = reader.m_impl->isSolidArchive
        || ((openData.Flags & ROADF_SOLID) != 0);

    quint32 scanOrder = 0;
    qsizetype targetCursor = 0;

    while (targetCursor < targets.size()) {
        if (isCancelled && isCancelled())
            return false;

        RARHeaderDataEx header{};
        const int readResult = RARReadHeaderEx(handle.get(), &header);
        if (readResult == ERAR_END_ARCHIVE || readResult != ERAR_SUCCESS)
            break;

        const TargetEntry &target = targets.at(targetCursor);
        if (scanOrder == target.archiveOrder) {
            if (header.Flags & RHDF_ENCRYPTED) {
                onEntry(target.sortedPageIndex, target.format, QByteArray(), false);
                ++targetCursor;
                if (isSolid)
                    break;
                const int skipResult = RARProcessFileW(handle.get(), RAR_SKIP, nullptr, nullptr);
                if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE)
                    break;
                ++scanOrder;
                continue;
            }

            currentData.clear();
            ctx.maxBytes = target.uncompressedSize;
            ctx.aborted = false;

            const int processResult =
                RARProcessFileW(handle.get(), RAR_TEST, nullptr, nullptr);

            if (isCancelled && isCancelled())
                return false;

            const bool ok = (processResult == ERAR_SUCCESS && !ctx.aborted && !currentData.isEmpty());
            onEntry(target.sortedPageIndex, target.format,
                    ok ? std::move(currentData) : QByteArray(), ok);
            currentData.clear();
            ++targetCursor;

            if (!ok && isSolid)
                break;
        } else {
            const int skipResult =
                RARProcessFileW(handle.get(), RAR_SKIP, nullptr, nullptr);
            if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE)
                break;
        }

        ++scanOrder;
    }

    if (isCancelled && isCancelled())
        return false;

    while (targetCursor < targets.size()) {
        if (isCancelled && isCancelled())
            return false;
        const TargetEntry &remaining = targets.at(targetCursor);
        onEntry(remaining.sortedPageIndex, remaining.format, QByteArray(), false);
        ++targetCursor;
    }

    return true;
}

} // namespace WynpixRarInternal
