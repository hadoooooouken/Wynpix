#pragma once

#include <QImage>
#include <QString>
#include <QtGlobal>
#include <optional>

namespace WinVideoThumbnail {

inline constexpr int kSmallBucketPx = 256;
inline constexpr int kMediumBucketPx = 512;
inline constexpr int kLargeBucketPx = 1024;

struct ExtractionResult {
    QImage image;
    std::optional<qint64> durationMs;
};

// Quantizes a desired long-side length in physical device pixels into one of
// the Windows Shell thumbnail buckets (256 / 512 / 1024).
[[nodiscard]] int bucketForLongSide(int longSidePx) noexcept;

// Formats a video duration in milliseconds as M:SS or H:MM:SS.
// Truncates to whole seconds before splitting into H/M/S to avoid 0:60.
[[nodiscard]] QString formatDuration(qint64 durationMs);

// Extracts a video thumbnail and optional duration via Windows Shell
// (IShellItem2 + IShellItemImageFactory). Safely initializes COM as STA on
// worker threads and returns a null QImage when Shell cannot provide a frame.
[[nodiscard]] ExtractionResult extract(const QString &filePath, int bucketSizePx);

} // namespace WinVideoThumbnail
