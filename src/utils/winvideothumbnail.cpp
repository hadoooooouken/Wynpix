#include "winvideothumbnail.h"

#include <QDir>
#include <QScopeGuard>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace {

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

QImage extract(const QString &filePath, int bucketSizePx) {
    if (filePath.isEmpty())
        return {};

    const ScopedComApartment com;
    if (!com.isUsable())
        return {};

    const QString nativePath = QDir::toNativeSeparators(filePath);
    const std::wstring widePath = nativePath.toStdWString();

    Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(
        widePath.c_str(), nullptr, IID_PPV_ARGS(&factory));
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

    return normalizeVideoFrameFormat(std::move(image));
}

} // namespace WinVideoThumbnail
