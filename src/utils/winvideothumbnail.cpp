#include "winvideothumbnail.h"

#include <QDir>
#include <QScopeGuard>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <propkey.h>
#include <wrl/client.h>

namespace {

constexpr ULONGLONG kDuration100NsPerMs = 10'000;
constexpr qint64 kMsPerSecond = 1'000;
constexpr qint64 kSecondsPerMinute = 60;
constexpr qint64 kSecondsPerHour = 3'600;
constexpr int kTwoDigitWidth = 2;

class ScopedComApartment final {
public:
    ScopedComApartment() noexcept {
        const HRESULT hr = CoInitializeEx(
            nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(hr)) {
            mNeedsUninitialize = true;
            mUsable = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // Thread already initialized COM in another apartment mode; keep using it
            // without calling CoUninitialize().
            mUsable = true;
        }
    }

    ~ScopedComApartment() noexcept {
        if (mNeedsUninitialize)
            CoUninitialize();
    }

    ScopedComApartment(const ScopedComApartment &) = delete;
    ScopedComApartment &operator=(const ScopedComApartment &) = delete;

    [[nodiscard]] bool isUsable() const noexcept { return mUsable; }

private:
    bool mNeedsUninitialize = false;
    bool mUsable = false;
};

[[nodiscard]] QImage normalizeVideoFrameFormat(QImage image) {
    if (image.isNull())
        return {};

    switch (image.format()) {
    case QImage::Format_RGB32:
        return image;
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
        // Video Shell providers may leave the alpha byte at 0. Reinterpret as
        // opaque RGB32 instead of convertToFormat() so frames never turn black.
        image.detach();
        image.reinterpretAsFormat(QImage::Format_RGB32);
        return image;
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
        image.detach();
        image.reinterpretAsFormat(QImage::Format_RGBX8888);
        return image.convertToFormat(QImage::Format_RGB32);
    default:
        return image.convertToFormat(QImage::Format_RGB32);
    }
}

} // namespace

namespace WinVideoThumbnail {

int bucketForLongSide(int longSidePx) noexcept {
    if (longSidePx <= kSmallBucketPx)
        return kSmallBucketPx;
    if (longSidePx <= kMediumBucketPx)
        return kMediumBucketPx;
    return kLargeBucketPx;
}

QString formatDuration(qint64 durationMs) {
    if (durationMs <= 0)
        return {};
    const qint64 totalSeconds = durationMs / kMsPerSecond;
    if (totalSeconds <= 0)
        return {};
    const qint64 hours = totalSeconds / kSecondsPerHour;
    const qint64 minutes = (totalSeconds % kSecondsPerHour) / kSecondsPerMinute;
    const qint64 seconds = totalSeconds % kSecondsPerMinute;
    const QString secStr =
        QString::number(seconds).rightJustified(kTwoDigitWidth, QLatin1Char('0'));
    if (hours > 0) {
        const QString minStr =
            QString::number(minutes).rightJustified(kTwoDigitWidth, QLatin1Char('0'));
        return QString::number(hours) + QLatin1Char(':') + minStr + QLatin1Char(':') + secStr;
    }
    return QString::number(minutes) + QLatin1Char(':') + secStr;
}

ExtractionResult extract(const QString &filePath, int bucketSizePx) {
    if (filePath.isEmpty())
        return {};

    const ScopedComApartment com;
    if (!com.isUsable())
        return {};

    const QString nativePath = QDir::toNativeSeparators(filePath);
    const std::wstring widePath = nativePath.toStdWString();

    Microsoft::WRL::ComPtr<IShellItem2> item;
    HRESULT hr = SHCreateItemFromParsingName(
        widePath.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(hr) || !item)
        return {};

    Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
    hr = item.As(&factory);
    if (FAILED(hr) || !factory)
        return {};

    const int bucket = bucketForLongSide(bucketSizePx);
    const SIZE requestedSize{bucket, bucket};
    HBITMAP bitmap = nullptr;
    hr = factory->GetImage(
        requestedSize, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
    if (FAILED(hr) || !bitmap)
        return {};

    const auto deleteBitmap = qScopeGuard([bitmap]() noexcept {
        DeleteObject(bitmap);
    });

    QImage image = QImage::fromHBITMAP(bitmap);
    if (image.isNull())
        return {};

    std::optional<qint64> durationMs;
    ULONGLONG duration100ns = 0;
    if (SUCCEEDED(item->GetUInt64(PKEY_Media_Duration, &duration100ns)) &&
        duration100ns > 0) {
        const qint64 ms = static_cast<qint64>(duration100ns / kDuration100NsPerMs);
        if (ms > 0)
            durationMs = ms;
    }

    return ExtractionResult{
        .image = normalizeVideoFrameFormat(std::move(image)),
        .durationMs = durationMs,
    };
}

} // namespace WinVideoThumbnail
