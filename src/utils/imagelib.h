#pragma once
#include <QImage>
#include <QPainter>
#include <QPixmapCache>
#include <QDebug>
#include <memory>
#include <QElapsedTimer>
#include <QProcess>
#include "sourcecontainers/documentinfo.h"
#include "settings_types.h"
#include "utils/coloradjustments.h"
#include "utils/autocoloradjustments.h"
#include "utils/scalelimits.h"


class ImageLib {
    public:
        enum class ExecutionMode {
            Interactive,
            Batch
        };

        enum class MksUpscaleMode {
            PreConvolved,
            CombinedMkSharp
        };

        static QImage rotatedRaw(const QImage *src, int grad);
        static QImage rotated(std::shared_ptr<const QImage> src, int grad);

        static QImage croppedRaw(const QImage *src, QRect newRect);
        static QImage cropped(std::shared_ptr<const QImage> src, QRect newRect);

        static QImage flippedHRaw(const QImage *src);
        static QImage flippedH(std::shared_ptr<const QImage> src);

        static QImage flippedVRaw(const QImage *src);
        static QImage flippedV(std::shared_ptr<const QImage> src);

        [[nodiscard]] static constexpr ResolutionLimits limitsFor(
            ResolutionLimitMode mode) noexcept {
            return ScaleLimits::limitsFor(mode);
        }

        static QImage scaled(std::shared_ptr<const QImage> source, QSize destSize,
                             ScalingFilter filter,
                             ResolutionLimitMode limitMode = ResolutionLimitMode::Standard);
        static QImage scaledForBatch(
            std::shared_ptr<const QImage> source, QSize destSize, ScalingFilter filter,
            ResolutionLimitMode limitMode = ResolutionLimitMode::Standard);

        static QImage scaled_Qt(std::shared_ptr<const QImage> source, QSize destSize, bool smooth);

        static QImage scaled_Smart(std::shared_ptr<const QImage> source, QSize destSize);

        // Magic Kernel Sharp 2021 (a = 3, v = 3), see johncostella.com/magic.
        // Unlike scaled_Smart, this uses a single separable resampling kernel
        // for both up- and downscaling (the kernel support is widened by
        // 1 / scale when downscaling, which acts as the anti-aliasing step).
        static QImage scaled_MKS2021(std::shared_ptr<const QImage> source, QSize destSize);

        // Magic Kernel Sharp 2021/26: identical to scaled_MKS2021 at 1:1 and
        // when downscaling, and uses the combined MK -> Sharp 2021 1D kernel
        // (support 1.5 + 3.0 * ratio, clamped at output grid edges) when
        // upscaling to avoid ringing.
        static QImage scaled_MKS2021_26(std::shared_ptr<const QImage> source, QSize destSize);

        static std::unique_ptr<const QImage> exifRotated(std::unique_ptr<const QImage> src, int orientation);
        static std::unique_ptr<QImage> exifRotated(std::unique_ptr<QImage> src, int orientation);
        static void recolor(QPixmap &pixmap, QColor color);
        static void recolor(QImage &image, QColor color);
        static QImage applyColorAdjustments(std::shared_ptr<const QImage> source,
                                            const ColorAdjustments &adjustments);
        // wbOverride: precomputed Smart Enhance white-balance factors. When null
        // they are measured on `source` itself. The batch converter passes the
        // factors of the full-size original when it colours an already
        // downscaled image, so the result matches the full-size path.
        static QImage applyColorAdjustmentsForBatch(
            std::shared_ptr<const QImage> source, const ColorAdjustments &adjustments,
            const WhiteBalanceFactors *wbOverride = nullptr);
        static QImage loadICO(const QString &path);

    private:
        static QImage scaledWithMode(std::shared_ptr<const QImage> source, QSize destSize,
                                     ScalingFilter filter, ExecutionMode executionMode,
                                     ResolutionLimitMode limitMode);
        static QImage scaled_SmartWithMode(std::shared_ptr<const QImage> source, QSize destSize,
                                           ExecutionMode executionMode);
        static QImage scaled_MKS2021WithMode(std::shared_ptr<const QImage> source, QSize destSize,
                                             ExecutionMode executionMode,
                                             MksUpscaleMode upscaleMode);
        static QImage applyColorAdjustmentsWithMode(std::shared_ptr<const QImage> source,
                                                     const ColorAdjustments &adjustments,
                                                     ExecutionMode executionMode,
                                                     const WhiteBalanceFactors *wbOverride = nullptr);
};


// Compile-time bicubic weight calculator (Mitchell-Netravali, a = -0.5)
// constexpr (not consteval) so the functions are also callable at runtime
// with a fractional-pixel offset while still folding when given a
// constant-expression argument.
namespace BicubicWeights {
    constexpr float w0(float t) noexcept { return -0.5f*t*t*t +      t*t - 0.5f*t; }
    constexpr float w1(float t) noexcept { return  1.5f*t*t*t - 2.5f*t*t          + 1.0f; }
    constexpr float w2(float t) noexcept { return -1.5f*t*t*t + 2.0f*t*t + 0.5f*t; }
    constexpr float w3(float t) noexcept { return  0.5f*t*t*t - 0.5f*t*t; }
} // namespace BicubicWeights
