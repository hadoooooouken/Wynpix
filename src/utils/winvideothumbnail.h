#pragma once

#include <QImage>
#include <QString>

namespace WinVideoThumbnail {

inline constexpr int kSmallBucketPx = 256;
inline constexpr int kMediumBucketPx = 512;
inline constexpr int kLargeBucketPx = 1024;

// Quantizes a desired long-side length in physical device pixels into one of
// the Windows Shell thumbnail buckets (256 / 512 / 1024).
[[nodiscard]] int bucketForLongSide(int longSidePx) noexcept;

// Extracts a video thumbnail via Windows Shell (IShellItemImageFactory).
// Safely initializes COM as STA on worker threads and returns a null QImage
// when Shell cannot provide a thumbnail.
[[nodiscard]] QImage extract(const QString &filePath, int bucketSizePx);

} // namespace WinVideoThumbnail
