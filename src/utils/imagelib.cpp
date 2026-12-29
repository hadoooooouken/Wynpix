#include "imagelib.h"
#include "utils/autocoloradjustments.h"
#include "utils/batchresourcepolicy.h"
#include <array>
#include <thread>
#include <vector>
#include <cmath>
#include <algorithm>
#include <bit>
#include <ranges>
#include <span>
#include <QColorSpace>
#include <emmintrin.h>
#if defined(__AVX2__)
#include <immintrin.h>
#endif
#include <QThreadPool>
#include <QRunnable>
#include <QSemaphore>
#include <QCoreApplication>
#include <functional>
#include <QIcon>
#include <QPixmap>

namespace {

// Forward declarations for scanline helpers
inline std::span<uint32_t> scanlineSpan(QImage &img, int y);
inline std::span<const uint32_t> constScanlineSpan(const QImage &img, int y);

// Unsharp mask constants
constexpr float kUnsharpSharpStrength = 1.15f;
constexpr float kUnsharpBlurStrength = 0.15f;
constexpr float kColorMax = 255.0f;

// Sliding window size
constexpr int kSlidingWindowSize = 3;

// Gaussian blur constants
constexpr int kGaussianKernelSize = 9;
constexpr int kGaussianHalfWidth = 4;
constexpr float kGaussianWeights[kGaussianKernelSize] = {
  0.02763f, 0.06628f, 0.12384f, 0.18017f, 0.20416f, 0.18017f, 0.12384f, 0.06628f, 0.02763f
};

// --- SSE2 per-pixel helpers ---
// SSE2 is the x64 baseline, so these run in every build. They process the
// odd trailing pixels of the AVX2 loops and every pixel in non-AVX2 builds.
// One pixel occupies one __m128 as four float lanes in memory order
// (B, G, R, A). Rounding matches the AVX2 paths: clamp to [0, kColorMax],
// then convert with cvtps2dq, which already rounds to nearest (ties to even,
// the default MXCSR mode). Adding 0.5 before it would round twice and bias
// every result up by half a level.

// Expands one 32-bpp pixel into four float lanes.
inline __m128 unpackPixelSse2(uint32_t px) {
  const __m128i zero = _mm_setzero_si128();
  __m128i v = _mm_cvtsi32_si128(static_cast<int>(px));
  v = _mm_unpacklo_epi8(v, zero);
  v = _mm_unpacklo_epi16(v, zero);
  return _mm_cvtepi32_ps(v);
}

// Adds px * weight to a per-channel accumulator.
inline __m128 accumulatePixelSse2(__m128 acc, uint32_t px, float weight) {
  return _mm_add_ps(acc, _mm_mul_ps(unpackPixelSse2(px), _mm_set1_ps(weight)));
}

// Rounds, clamps and packs four float lanes back into one 32-bpp pixel.
inline uint32_t packPixelSse2(__m128 v) {
  v = _mm_min_ps(_mm_max_ps(v, _mm_setzero_ps()), _mm_set1_ps(kColorMax));
  __m128i i = _mm_cvtps_epi32(v);
  // The lanes are already in [0, kColorMax], so the signed 32 -> 16 pack
  // (SSE2) gives the same result as the unsigned one (SSE4.1).
  i = _mm_packs_epi32(i, i);
  i = _mm_packus_epi16(i, i);
  return static_cast<uint32_t>(_mm_cvtsi128_si32(i));
}

// --- Magic Kernel Sharp 2021 (a = 3, v = 3) ---
// Reference: johncostella.com/magic. MKS2021 is defined as
//   k(x) = sum_{s=-3}^{3} c_s * m3(x + s)
// where m3 is the "Magic Kernel" for a = 3 (a piecewise-quadratic kernel with
// support (-1.5, +1.5)) and c_s are the fixed "Magic Sharp" coefficients for
// a = 3, v = 3. k(x) itself has support (-4.5, +4.5).
constexpr double kMks3C0 = 17.0 / 12.0;
constexpr double kMks3C1 = -35.0 / 144.0;
constexpr double kMks3C2 = 1.0 / 24.0;
constexpr double kMks3C3 = -1.0 / 144.0;
constexpr double kMagicKernelA3Support = 1.5;
constexpr int kMksSharpRadius = 3;
constexpr int kMksSharpTapCount = 2 * kMksSharpRadius + 1;
constexpr std::array<double, kMksSharpTapCount> kMksSharpCoeffs = {
    kMks3C3, kMks3C2, kMks3C1, kMks3C0, kMks3C1, kMks3C2, kMks3C3};
constexpr double kMks2021Support =
    kMagicKernelA3Support + static_cast<double>(kMksSharpRadius);

// m3(x): the Magic Kernel for a = 3.
inline double magicKernelA3(double x) {
  if (x <= -kMagicKernelA3Support || x >= kMagicKernelA3Support)
    return 0.0;
  double x2 = x * x;
  if (x <= -0.5)
    return x2 / 2.0 + 1.5 * x + 9.0 / 8.0;
  if (x <= 0.5)
    return -x2 + 0.75;
  return x2 / 2.0 - 1.5 * x + 9.0 / 8.0;
}

// k(x): the full Magic Kernel Sharp 2021 kernel (always used for 2021, and
// used for 2021/26 when nDst <= nSrc).
inline double mks2021Kernel(double x) {
  if (x <= -kMks2021Support || x >= kMks2021Support)
    return 0.0;
  double sum = kMks3C0 * magicKernelA3(x);
  sum += kMks3C1 * (magicKernelA3(x - 1.0) + magicKernelA3(x + 1.0));
  sum += kMks3C2 * (magicKernelA3(x - 2.0) + magicKernelA3(x + 2.0));
  sum += kMks3C3 * (magicKernelA3(x - 3.0) + magicKernelA3(x + 3.0));
  return sum;
}

// One output sample's resampling taps: 'count' consecutive source indices
// starting at 'left' (not yet clamped to the source range), with weights
// stored in a shared pool at 'weightOffset'. Storing indices as a contiguous
// run (rather than a full index list) keeps this cheap to build and cheap to
// store, since MKS2021's support is contiguous in source space.
struct MksAxisTap {
  int left;
  int count;
  int weightOffset;
};

// Builds the per-output-sample resampling taps for one axis (horizontal or
// vertical).
// When upscaleMode is CombinedMkSharp and upscaling (nDst > nSrc), uses the
// combined MK -> Sharp 2021 kernel:
//   w_i = sum_{s=-3}^{3} c_s * m3(u_s - i)
// where u_s = (clamp(x + s, 0, nDst - 1) + 0.5) * ratio - 0.5, which applies
// Sharp 2021 on the output pixel grid after m3 interpolation (support in
// source pixels shrinks to 1.5 + 3.0 * ratio, continuously matching 4.5 at
// ratio = 1).
// Otherwise (PreConvolved mode, or downscaling / 1:1), the pre-convolved
// kernel is widened by max(ratio, 1.0) (standard single-pass anti-aliasing
// minification filter).
void buildMksAxisTaps(int nSrc, int nDst, ImageLib::MksUpscaleMode upscaleMode,
                      std::vector<MksAxisTap> &taps,
                      std::vector<float> &weightPool) {
  taps.resize(nDst);
  double scale = (double)nSrc / (double)nDst;
  bool combinedUpscale =
      upscaleMode == ImageLib::MksUpscaleMode::CombinedMkSharp && nDst > nSrc;
  double filterScale = combinedUpscale ? 1.0 : std::max(scale, 1.0);
  double support =
      combinedUpscale
          ? (kMagicKernelA3Support +
             static_cast<double>(kMksSharpRadius) * scale)
          : (kMks2021Support * filterScale);

  weightPool.clear();
  weightPool.reserve((size_t)nDst * (size_t)(support * 2.0 + 2.0));

  for (int x = 0; x < nDst; ++x) {
    double u = (x + 0.5) * scale - 0.5;
    int left = (int)std::floor(u - support);
    int right = (int)std::ceil(u + support);
    if (right < left)
      right = left;

    std::array<double, kMksSharpTapCount> shiftedCentres{};
    if (combinedUpscale) {
      for (int s = -kMksSharpRadius; s <= kMksSharpRadius; ++s) {
        int clamped = std::clamp(x + s, 0, nDst - 1);
        shiftedCentres[static_cast<size_t>(s + kMksSharpRadius)] =
            (clamped + 0.5) * scale - 0.5;
      }
    }

    int weightOffset = (int)weightPool.size();
    double sum = 0.0;
    for (int i = left; i <= right; ++i) {
      double w = 0.0;
      if (combinedUpscale) {
        for (int s = -kMksSharpRadius; s <= kMksSharpRadius; ++s) {
          size_t idx = static_cast<size_t>(s + kMksSharpRadius);
          w += kMksSharpCoeffs[idx] * magicKernelA3(shiftedCentres[idx] - i);
        }
      } else {
        w = mks2021Kernel((u - i) / filterScale) / filterScale;
      }
      weightPool.push_back((float)w);
      sum += w;
    }

    // Re-normalize: guards against the tiny discretization error introduced
    // by cutting the (theoretically infinite-precision) kernel off at
    // integer 'left'/'right' bounds, so output brightness never drifts.
    if (sum != 0.0) {
      float invSum = (float)(1.0 / sum);
      for (int i = weightOffset; i < (int)weightPool.size(); ++i)
        weightPool[i] *= invSum;
    }

    taps[x] = { left, right - left + 1, weightOffset };
  }
}

// --- Fixed-width (K = 11) AVX2 fast path ---
// buildMksAxisTaps() guarantees that scale <= 1 (upscaling, or no resize at
// all) always needs at most 11 taps for both upscale modes: PreConvolved keeps
// support at 4.5, CombinedMkSharp shrinks it to 1.5 + 3.0 * scale (< 4.5,
// typically 5..9 taps at high zoom), and at 1:1 support is 4.5 (+/-1 for
// integer floor/ceil alignment). Unused trailing slots in MksFixedTaps are
// zero-initialized. Any actual downscale exceeds 11 taps almost immediately
// (12+ at just 1% reduction), so this path is only ever selected for upscale /
// 1:1, which is exactly the interactive zoom / Fit-to-window / Resize-up
// case. Genuine downscaling always falls back to the variable-tap path
// below, which stays correct (just not AVX2-widened to 2 pixels/iteration)
// for arbitrary scale factors.
constexpr int kMksFixedTaps = 11;

struct MksFixedTaps {
  std::vector<int> left;
  std::vector<std::array<float, kMksFixedTaps>> weights;
};

// Only valid to call when every tap.count in 'taps' is <= kMksFixedTaps.
MksFixedTaps convertToFixedTaps(const std::vector<MksAxisTap> &taps,
                                 const std::vector<float> &weightPool) {
  MksFixedTaps fixed;
  fixed.left.resize(taps.size());
  fixed.weights.resize(taps.size());
  for (size_t x = 0; x < taps.size(); ++x) {
    fixed.left[x] = taps[x].left;
    std::array<float, kMksFixedTaps> arr{};
    for (int t = 0; t < taps[x].count; ++t)
      arr[t] = weightPool[taps[x].weightOffset + t];
    // Any remaining slots (t >= taps[x].count) stay 0.0f, which is safe:
    // they multiply a clamped (repeated) edge pixel by zero.
    fixed.weights[x] = arr;
  }
  return fixed;
}

// --- Linear-light sRGB helpers for MKS2021 ---
// Reference: IEC 61966-2-1 piecewise transfer function.
constexpr double kSrgbDecodeBreak = 0.04045;
constexpr double kSrgbDecodeSlope = 1.0 / 12.92;
constexpr double kSrgbEncodeBreak = 0.0031308;
constexpr double kSrgbEncodeSlope = 12.92;
constexpr double kSrgbScale = 1.055;
constexpr double kSrgbOffset = 0.055;
constexpr double kSrgbGamma = 2.4;
constexpr double kSrgbInverseGamma = 1.0 / 2.4;
constexpr float kMksMinAlpha = 1e-6f;
constexpr float kInvColorMax = 1.0f / 255.0f;
constexpr int kMksChannels = 4;

inline double exactSrgbToLinear(double encoded) {
  if (encoded <= kSrgbDecodeBreak)
    return encoded * kSrgbDecodeSlope;
  return std::pow((encoded + kSrgbOffset) / kSrgbScale, kSrgbGamma);
}

inline double exactLinearToSrgb(double linear) {
  if (linear <= kSrgbEncodeBreak)
    return linear * kSrgbEncodeSlope;
  return kSrgbScale * std::pow(linear, kSrgbInverseGamma) - kSrgbOffset;
}

inline float srgbToLinearFloat(float encoded) {
  if (!(encoded > 0.0f))
    return 0.0f;
  if (encoded >= 1.0f)
    return 1.0f;
  return static_cast<float>(exactSrgbToLinear(static_cast<double>(encoded)));
}

const std::array<float, 256> &srgbToLinearLut() {
  static const std::array<float, 256> lut = []() {
    std::array<float, 256> table{};
    for (int i = 0; i < 256; ++i)
      table[static_cast<size_t>(i)] =
          static_cast<float>(exactSrgbToLinear(static_cast<double>(i) / 255.0));
    return table;
  }();
  return lut;
}

// IEEE-754 bit-indexed piecewise linear float -> sRGB8 lookup table (same
// approach as Fabian Giesen's float_to_srgb8_fast, generated analytically from
// IEC 61966-2-1). Covers x in [2^-9, 1.0) across 9 binary exponents with 16
// mantissa buckets per exponent (144 entries, < 0.005 LSB max error); values
// <= kSrgbEncodeBreak use the exact linear segment directly.
struct LinearToSrgbTable {
  static constexpr uint32_t kMinExpBiased = 118u; // 2^-9 = 0.001953125 < 0.0031308
  static constexpr uint32_t kExpCount = 9u;       // exponents [118..126] -> [2^-9, 2^0)
  static constexpr uint32_t kBucketsPerExp = 16u;
  static constexpr uint32_t kMantissaShift = 19u; // 23 mantissa bits - 4 bucket bits
  static constexpr uint32_t kFracMask = (1u << kMantissaShift) - 1u;
  static constexpr float kInvFracScale = 1.0f / static_cast<float>(1u << kMantissaShift);
  static constexpr size_t kEntryCount = kExpCount * kBucketsPerExp;

  std::array<float, kEntryCount> base{};
  std::array<float, kEntryCount> slope{};

  LinearToSrgbTable() {
    for (uint32_t e = 0; e < kExpCount; ++e) {
      for (uint32_t b = 0; b < kBucketsPerExp; ++b) {
        const uint32_t bits0 = ((kMinExpBiased + e) << 23) | (b << kMantissaShift);
        const uint32_t bits1 = bits0 + (1u << kMantissaShift);
        const double v0 = static_cast<double>(std::bit_cast<float>(bits0));
        const double v1 = static_cast<double>(std::bit_cast<float>(bits1));
        const double s0 = exactLinearToSrgb(v0) * static_cast<double>(kColorMax);
        const double s1 = exactLinearToSrgb(v1) * static_cast<double>(kColorMax);
        const size_t idx = static_cast<size_t>(e * kBucketsPerExp + b);
        base[idx] = static_cast<float>(s0);
        slope[idx] = static_cast<float>(s1 - s0);
      }
    }
  }
};

const LinearToSrgbTable &linearToSrgbTable() {
  static const LinearToSrgbTable table;
  return table;
}

inline uint32_t linearToSrgb8(float x) {
  if (!(x > 0.0f))
    return 0u;
  if (x >= 1.0f)
    return 255u;
  if (x <= static_cast<float>(kSrgbEncodeBreak))
    return static_cast<uint32_t>(
        std::lrintf(x * static_cast<float>(kSrgbEncodeSlope * kColorMax)));
  const uint32_t bits = std::bit_cast<uint32_t>(x);
  const uint32_t idx =
      (bits >> LinearToSrgbTable::kMantissaShift) -
      (LinearToSrgbTable::kMinExpBiased * LinearToSrgbTable::kBucketsPerExp);
  const float frac =
      static_cast<float>(bits & LinearToSrgbTable::kFracMask) *
      LinearToSrgbTable::kInvFracScale;
  const LinearToSrgbTable &table = linearToSrgbTable();
  const float srgb = table.base[idx] + table.slope[idx] * frac;
  return static_cast<uint32_t>(std::clamp(static_cast<int>(std::lrintf(srgb)), 0, 255));
}

inline uint32_t linearToU8(float x) {
  if (!(x > 0.0f))
    return 0u;
  if (x >= 1.0f)
    return 255u;
  return static_cast<uint32_t>(std::lrintf(x * kColorMax));
}

inline bool isPremultipliedFormat(QImage::Format format) {
  switch (format) {
  case QImage::Format_ARGB32_Premultiplied:
  case QImage::Format_RGBA8888_Premultiplied:
  case QImage::Format_RGBA64_Premultiplied:
  case QImage::Format_A2BGR30_Premultiplied:
  case QImage::Format_A2RGB30_Premultiplied:
  case QImage::Format_RGBA16FPx4_Premultiplied:
  case QImage::Format_RGBA32FPx4_Premultiplied:
    return true;
  default:
    return false;
  }
}

inline bool isLinearTransfer(const QColorSpace &colorSpace) {
  return colorSpace.isValid() &&
         colorSpace.transferFunction() == QColorSpace::TransferFunction::Linear;
}

// Decodes one source row of 32-bpp ARGB32/RGB32 pixels into contiguous
// float4 (B, G, R, A) values premultiplied in linear light.
// For premultiplied sRGB inputs, safely un-premultiplies in sRGB first so
// sRGB -> linear is never applied to premultiplied sRGB values.
void linearizeMksRow(std::span<const uint32_t> srcRow, float *dstLinear,
                     bool hasAlpha, bool srcPremultiplied, bool linearInput) {
  const auto &lut = srgbToLinearLut();
  const size_t width = srcRow.size();
  for (size_t x = 0; x < width; ++x) {
    const uint32_t px = srcRow[x];
    const uint32_t b = px & 0xFFu;
    const uint32_t g = (px >> 8) & 0xFFu;
    const uint32_t r = (px >> 16) & 0xFFu;
    float *out = dstLinear + x * kMksChannels;
    if (!hasAlpha) {
      if (linearInput) {
        out[0] = static_cast<float>(b) * kInvColorMax;
        out[1] = static_cast<float>(g) * kInvColorMax;
        out[2] = static_cast<float>(r) * kInvColorMax;
      } else {
        out[0] = lut[b];
        out[1] = lut[g];
        out[2] = lut[r];
      }
      out[3] = 1.0f;
      continue;
    }

    const uint32_t a = (px >> 24) & 0xFFu;
    if (a == 0u) {
      out[0] = 0.0f;
      out[1] = 0.0f;
      out[2] = 0.0f;
      out[3] = 0.0f;
      continue;
    }

    const float af = static_cast<float>(a) * kInvColorMax;
    if (srcPremultiplied && a < 255u) {
      const float invA = 1.0f / static_cast<float>(a);
      const float bs = static_cast<float>(std::min(b, a)) * invA;
      const float gs = static_cast<float>(std::min(g, a)) * invA;
      const float rs = static_cast<float>(std::min(r, a)) * invA;
      if (linearInput) {
        out[0] = bs * af;
        out[1] = gs * af;
        out[2] = rs * af;
      } else {
        out[0] = srgbToLinearFloat(bs) * af;
        out[1] = srgbToLinearFloat(gs) * af;
        out[2] = srgbToLinearFloat(rs) * af;
      }
    } else {
      if (linearInput) {
        out[0] = static_cast<float>(b) * kInvColorMax * af;
        out[1] = static_cast<float>(g) * kInvColorMax * af;
        out[2] = static_cast<float>(r) * kInvColorMax * af;
      } else {
        out[0] = lut[b] * af;
        out[1] = lut[g] * af;
        out[2] = lut[r] * af;
      }
    }
    out[3] = af;
  }
}

// Encodes one filtered linear-light premultiplied float4 (B, G, R, A) pixel
// back to straight 32-bpp ARGB32/RGB32.
inline uint32_t packMksOutputPixel(const float *bgra, bool hasAlpha,
                                   bool linearInput) {
  if (!hasAlpha) {
    const uint32_t bu = linearInput ? linearToU8(bgra[0]) : linearToSrgb8(bgra[0]);
    const uint32_t gu = linearInput ? linearToU8(bgra[1]) : linearToSrgb8(bgra[1]);
    const uint32_t ru = linearInput ? linearToU8(bgra[2]) : linearToSrgb8(bgra[2]);
    return 0xFF000000u | (ru << 16) | (gu << 8) | bu;
  }

  const float rawA = bgra[3];
  if (!(rawA > kMksMinAlpha))
    return 0u;
  // Divide by the unclamped alpha so positive kernel overshoot (rawA > 1.0)
  // cancels out identically between RGB and alpha on flat opaque cutouts.
  const float invA = 1.0f / rawA;
  const float a = std::min(rawA, 1.0f);
  const uint32_t au = static_cast<uint32_t>(
      std::clamp(static_cast<int>(std::lrintf(a * kColorMax)), 0, 255));
  if (au == 0u)
    return 0u;
  const float bs = bgra[0] * invA;
  const float gs = bgra[1] * invA;
  const float rs = bgra[2] * invA;
  const uint32_t bu = linearInput ? linearToU8(bs) : linearToSrgb8(bs);
  const uint32_t gu = linearInput ? linearToU8(gs) : linearToSrgb8(gs);
  const uint32_t ru = linearInput ? linearToU8(rs) : linearToSrgb8(rs);
  return (au << 24) | (ru << 16) | (gu << 8) | bu;
}

// Horizontal fixed-11-tap pass on one linearized float4 row into one ring
// buffer row (unclamped linear premultiplied float4).
void mksHorizontalFloatFixed(const float *srcLinear, float *dstLinear,
                             const MksFixedTaps &taps, int W_src, int W_dst) {
  int x = 0;
#if defined(__AVX2__)
  for (; x + 1 < W_dst; x += 2) {
    const auto &w0 = taps.weights[x];
    const auto &w1 = taps.weights[x + 1];
    const int left0 = taps.left[x];
    const int left1 = taps.left[x + 1];

    __m256 acc = _mm256_setzero_ps();
    for (int t = 0; t < kMksFixedTaps; ++t) {
      const float *p0 =
          srcLinear + static_cast<size_t>(std::clamp(left0 + t, 0, W_src - 1)) * kMksChannels;
      const float *p1 =
          srcLinear + static_cast<size_t>(std::clamp(left1 + t, 0, W_src - 1)) * kMksChannels;
      const __m256 v_p = _mm256_insertf128_ps(
          _mm256_castps128_ps256(_mm_loadu_ps(p0)), _mm_loadu_ps(p1), 1);
      const __m256 v_w = _mm256_insertf128_ps(
          _mm256_castps128_ps256(_mm_set1_ps(w0[t])), _mm_set1_ps(w1[t]), 1);
      acc = _mm256_fmadd_ps(v_p, v_w, acc);
    }
    _mm256_storeu_ps(dstLinear + static_cast<size_t>(x) * kMksChannels, acc);
  }
#endif
  for (; x < W_dst; ++x) {
    const auto &w = taps.weights[x];
    const int left = taps.left[x];
    __m128 acc = _mm_setzero_ps();
    for (int t = 0; t < kMksFixedTaps; ++t) {
      const float *p =
          srcLinear + static_cast<size_t>(std::clamp(left + t, 0, W_src - 1)) * kMksChannels;
      acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(p), _mm_set1_ps(w[t])));
    }
    _mm_storeu_ps(dstLinear + static_cast<size_t>(x) * kMksChannels, acc);
  }
}

// Horizontal variable-tap pass on one linearized float4 row into one ring
// buffer row (unclamped linear premultiplied float4).
void mksHorizontalFloatGeneral(const float *srcLinear, float *dstLinear,
                               const std::vector<MksAxisTap> &taps,
                               const std::vector<float> &weightPool,
                               int W_src, int W_dst) {
  int x = 0;
#if defined(__AVX2__)
  for (; x + 1 < W_dst; x += 2) {
    const MksAxisTap &tap0 = taps[x];
    const MksAxisTap &tap1 = taps[x + 1];
    const int maxCount = std::max(tap0.count, tap1.count);

    __m256 acc = _mm256_setzero_ps();
    for (int t = 0; t < maxCount; ++t) {
      const float *p0 =
          srcLinear + static_cast<size_t>(std::clamp(tap0.left + t, 0, W_src - 1)) * kMksChannels;
      const float *p1 =
          srcLinear + static_cast<size_t>(std::clamp(tap1.left + t, 0, W_src - 1)) * kMksChannels;
      const float w0 = (t < tap0.count) ? weightPool[tap0.weightOffset + t] : 0.0f;
      const float w1 = (t < tap1.count) ? weightPool[tap1.weightOffset + t] : 0.0f;
      const __m256 v_p = _mm256_insertf128_ps(
          _mm256_castps128_ps256(_mm_loadu_ps(p0)), _mm_loadu_ps(p1), 1);
      const __m256 v_w = _mm256_insertf128_ps(
          _mm256_castps128_ps256(_mm_set1_ps(w0)), _mm_set1_ps(w1), 1);
      acc = _mm256_fmadd_ps(v_p, v_w, acc);
    }
    _mm256_storeu_ps(dstLinear + static_cast<size_t>(x) * kMksChannels, acc);
  }
#endif
  for (; x < W_dst; ++x) {
    const MksAxisTap &tap = taps[x];
    __m128 acc = _mm_setzero_ps();
    for (int t = 0; t < tap.count; ++t) {
      const float *p =
          srcLinear + static_cast<size_t>(std::clamp(tap.left + t, 0, W_src - 1)) * kMksChannels;
      acc = _mm_add_ps(
          acc, _mm_mul_ps(_mm_loadu_ps(p),
                          _mm_set1_ps(weightPool[tap.weightOffset + t])));
    }
    _mm_storeu_ps(dstLinear + static_cast<size_t>(x) * kMksChannels, acc);
  }
}

// Vertical fixed-11-tap pass from the ring buffer into one output row.
void mksVerticalFloatFixedRow(const std::array<const float *, kMksFixedTaps> &rows,
                              const std::array<float, kMksFixedTaps> &w,
                              std::span<uint32_t> dstRow, int W_dst,
                              bool hasAlpha, bool linearInput) {
  int x = 0;
#if defined(__AVX2__)
  alignas(32) float pairBuf[2 * kMksChannels];
  for (; x + 1 < W_dst; x += 2) {
    __m256 acc = _mm256_setzero_ps();
    const size_t offset = static_cast<size_t>(x) * kMksChannels;
    for (int t = 0; t < kMksFixedTaps; ++t) {
      const __m256 v_p = _mm256_loadu_ps(rows[t] + offset);
      acc = _mm256_fmadd_ps(v_p, _mm256_set1_ps(w[t]), acc);
    }
    _mm256_storeu_ps(pairBuf, acc);
    dstRow[x] = packMksOutputPixel(pairBuf, hasAlpha, linearInput);
    dstRow[x + 1] = packMksOutputPixel(pairBuf + kMksChannels, hasAlpha, linearInput);
  }
#endif
  alignas(16) float pixBuf[kMksChannels];
  for (; x < W_dst; ++x) {
    __m128 acc = _mm_setzero_ps();
    const size_t offset = static_cast<size_t>(x) * kMksChannels;
    for (int t = 0; t < kMksFixedTaps; ++t) {
      acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(rows[t] + offset), _mm_set1_ps(w[t])));
    }
    _mm_storeu_ps(pixBuf, acc);
    dstRow[x] = packMksOutputPixel(pixBuf, hasAlpha, linearInput);
  }
}

// Vertical variable-tap pass from the ring buffer into one output row.
void mksVerticalFloatGeneralRow(const std::vector<const float *> &rows,
                                const float *weights, int tapCount,
                                std::span<uint32_t> dstRow, int W_dst,
                                bool hasAlpha, bool linearInput) {
  int x = 0;
#if defined(__AVX2__)
  alignas(32) float pairBuf[2 * kMksChannels];
  for (; x + 1 < W_dst; x += 2) {
    __m256 acc = _mm256_setzero_ps();
    const size_t offset = static_cast<size_t>(x) * kMksChannels;
    for (int t = 0; t < tapCount; ++t) {
      const __m256 v_p = _mm256_loadu_ps(rows[t] + offset);
      acc = _mm256_fmadd_ps(v_p, _mm256_set1_ps(weights[t]), acc);
    }
    _mm256_storeu_ps(pairBuf, acc);
    dstRow[x] = packMksOutputPixel(pairBuf, hasAlpha, linearInput);
    dstRow[x + 1] = packMksOutputPixel(pairBuf + kMksChannels, hasAlpha, linearInput);
  }
#endif
  alignas(16) float pixBuf[kMksChannels];
  for (; x < W_dst; ++x) {
    __m128 acc = _mm_setzero_ps();
    const size_t offset = static_cast<size_t>(x) * kMksChannels;
    for (int t = 0; t < tapCount; ++t) {
      acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(rows[t] + offset), _mm_set1_ps(weights[t])));
    }
    _mm_storeu_ps(pixBuf, acc);
    dstRow[x] = packMksOutputPixel(pixBuf, hasAlpha, linearInput);
  }
}

// Task runner helper
class ScalerTask : public QRunnable {
    std::function<void()> m_func;
public:
    ScalerTask(std::function<void()> func) : m_func(func) {
        setAutoDelete(true);
    }
    void run() override {
        m_func();
    }
};

// Returns a writable span over one scan-line of a 32-bpp image.
inline std::span<uint32_t> scanlineSpan(QImage &img, int y) {
    return { reinterpret_cast<uint32_t *>(img.scanLine(y)),
             static_cast<size_t>(img.width()) };
}

// Returns a read-only span.
inline std::span<const uint32_t> constScanlineSpan(const QImage &img, int y) {
    return { reinterpret_cast<const uint32_t *>(img.constScanLine(y)),
             static_cast<size_t>(img.width()) };
}

// Thread pool helper childed to QCoreApplication to avoid static destruction issues
int scalingThreadCount(ImageLib::ExecutionMode executionMode) {
  if (executionMode == ImageLib::ExecutionMode::Batch)
    return BatchResourcePolicy::scalingLimit();
  int threads = std::thread::hardware_concurrency();
  return threads > 0 ? threads : 4;
}

QThreadPool *getScalingThreadPool(ImageLib::ExecutionMode executionMode) {
  if (executionMode == ImageLib::ExecutionMode::Batch) {
    static QThreadPool *batchPool = []() {
      auto *pool = new QThreadPool(QCoreApplication::instance());
      pool->setMaxThreadCount(BatchResourcePolicy::defaultLimits().scalingThreads);
      return pool;
    }();
    return batchPool;
  }

  static QThreadPool *interactivePool = []() {
    auto *pool = new QThreadPool(QCoreApplication::instance());
    int threads = std::thread::hardware_concurrency();
    if (threads <= 0)
      threads = 4;
    pool->setMaxThreadCount(threads);
    return pool;
  }();
  return interactivePool;
}
}

namespace {
void recolorPaintDevice(QPaintDevice &device, const QRect &rect, QColor color) {
  if (rect.isEmpty())
    return;
  QPainter p(&device);
  p.setCompositionMode(QPainter::CompositionMode_SourceIn);
  p.setBrush(color);
  p.setPen(color);
  p.drawRect(rect);
}
} // namespace

void ImageLib::recolor(QPixmap &pixmap, QColor color) {
  recolorPaintDevice(pixmap, pixmap.rect(), color);
}

void ImageLib::recolor(QImage &image, QColor color) {
  recolorPaintDevice(image, image.rect(), color);
}

QImage ImageLib::rotatedRaw(const QImage *src, int grad) {
  if (!src)
    return QImage();
  QImage img;
  QTransform transform;
  transform.rotate(grad);
  img = src->transformed(transform, Qt::SmoothTransformation);
  return img;
}
//------------------------------------------------------------------------------
QImage ImageLib::rotated(std::shared_ptr<const QImage> src, int grad) {
  return rotatedRaw(src.get(), grad);
}
//------------------------------------------------------------------------------
QImage ImageLib::croppedRaw(const QImage *src, QRect newRect) {
  if (src && src->rect().contains(newRect, false)) {
    return src->copy(newRect);
  } else {
    return QImage();
  }
}
//------------------------------------------------------------------------------
QImage ImageLib::cropped(std::shared_ptr<const QImage> src, QRect newRect) {
  return croppedRaw(src.get(), newRect);
}
//------------------------------------------------------------------------------
QImage ImageLib::flippedHRaw(const QImage *src) {
  if (!src)
    return QImage();
  else
    return src->mirrored(true, false);
}
//------------------------------------------------------------------------------
QImage ImageLib::flippedH(std::shared_ptr<const QImage> src) {
  return flippedHRaw(src.get());
}
//------------------------------------------------------------------------------
QImage ImageLib::flippedVRaw(const QImage *src) {
  if (!src)
    return QImage();
  else
    return src->mirrored(false, true);
}
//------------------------------------------------------------------------------
QImage ImageLib::flippedV(std::shared_ptr<const QImage> src) {
  return flippedVRaw(src.get());
}
//------------------------------------------------------------------------------
std::unique_ptr<const QImage>
ImageLib::exifRotated(std::unique_ptr<const QImage> src, int orientation) {
  switch (orientation) {
  case 1: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
  } break;
  case 2: {
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
  } break;
  case 3: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
  } break;
  case 4: {
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 5: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 6: {
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 7: {
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), -90)));
  } break;
  default: {
  } break;
  }
  return src;
}
//------------------------------------------------------------------------------
std::unique_ptr<QImage> ImageLib::exifRotated(std::unique_ptr<QImage> src,
                                              int orientation) {
  switch (orientation) {
  case 1: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
  } break;
  case 2: {
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
  } break;
  case 3: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
  } break;
  case 4: {
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 5: {
    src.reset(new QImage(ImageLib::flippedHRaw(src.get())));
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 6: {
    src.reset(new QImage(ImageLib::flippedVRaw(src.get())));
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), 90)));
  } break;
  case 7: {
    src.reset(new QImage(ImageLib::rotatedRaw(src.get(), -90)));
  } break;
  default: {
  } break;
  }
  return src;
}

QImage ImageLib::scaled(std::shared_ptr<const QImage> source, QSize destSize,
                        ScalingFilter filter, ResolutionLimitMode limitMode) {
  return scaledWithMode(std::move(source), destSize, filter, ExecutionMode::Interactive,
                        limitMode);
}

QImage ImageLib::scaledForBatch(std::shared_ptr<const QImage> source, QSize destSize,
                                ScalingFilter filter, ResolutionLimitMode limitMode) {
  return scaledWithMode(std::move(source), destSize, filter, ExecutionMode::Batch,
                        limitMode);
}

QImage ImageLib::scaledWithMode(std::shared_ptr<const QImage> source, QSize destSize,
                                ScalingFilter filter, ExecutionMode executionMode,
                                ResolutionLimitMode limitMode) {
  if (!source || ScaleLimits::exceedsLimits(destSize, limitMode))
    return QImage();
  auto scaleTarget = source;
  if (source->format() == QImage::Format_Indexed8) {
    auto newFmt = QImage::Format_RGB32;
    if (source->hasAlphaChannel())
      newFmt = QImage::Format_ARGB32;
    scaleTarget.reset(new QImage(source->convertToFormat(newFmt)));
  }
  switch (filter) {
  case QI_FILTER_NEAREST:
    return scaled_Qt(scaleTarget, destSize, false);
  case QI_FILTER_BILINEAR:
    return scaled_Qt(scaleTarget, destSize, true);
  case QI_FILTER_SMART:
    return scaled_SmartWithMode(scaleTarget, destSize, executionMode);
  case QI_FILTER_MKS2021:
    return scaled_MKS2021WithMode(scaleTarget, destSize, executionMode,
                                  MksUpscaleMode::PreConvolved);
  case QI_FILTER_MKS2021_26:
    return scaled_MKS2021WithMode(scaleTarget, destSize, executionMode,
                                  MksUpscaleMode::CombinedMkSharp);
  default:
    return scaled_Qt(scaleTarget, destSize, true);
  }
}

QImage ImageLib::scaled_Qt(std::shared_ptr<const QImage> source,
                           QSize destSize, bool smooth) {
  if (!source)
    return QImage();
  QImage dest;
  Qt::TransformationMode mode =
      smooth ? Qt::SmoothTransformation : Qt::FastTransformation;

  if (smooth && source->hasAlphaChannel()) {
    // Qt::SmoothTransformation interpolates QImage::Format_ARGB32 as straight
    // (non-premultiplied) alpha, so RGB baked into fully-transparent source
    // pixels (e.g. black, as exported by most design tools) bleeds a dark/light
    // fringe into neighboring opaque pixels. Converting to premultiplied alpha
    // first makes the RGB of transparent pixels 0, so they contribute nothing
    // to the blend regardless of what color was stored there.
    QImage premult = source->convertToFormat(QImage::Format_ARGB32_Premultiplied);
    dest = premult.scaled(destSize.width(), destSize.height(),
                          Qt::IgnoreAspectRatio, mode);
    dest = dest.convertToFormat(QImage::Format_ARGB32);
  } else {
    dest = source->scaled(destSize.width(), destSize.height(),
                          Qt::IgnoreAspectRatio, mode);
  }
  return dest;
}



QImage ImageLib::scaled_Smart(std::shared_ptr<const QImage> source, QSize destSize) {
  return scaled_SmartWithMode(std::move(source), destSize, ExecutionMode::Interactive);
}

QImage ImageLib::scaled_SmartWithMode(std::shared_ptr<const QImage> source,
                                      QSize destSize, ExecutionMode executionMode) {
  if (!source || source->isNull())
    return QImage();

  int W_src = source->width();
  int H_src = source->height();
  int W_dst = destSize.width();
  int H_dst = destSize.height();

  if (W_dst <= 0 || H_dst <= 0)
    return QImage();

  // Degenerate case: requested size matches the source, so there is nothing
  // to resample. Skip straight to the format conversion this function would
  // have produced anyway.
  if (W_dst == W_src && H_dst == H_src) {
    return source->convertToFormat(source->hasAlphaChannel() ? QImage::Format_ARGB32
                                                               : QImage::Format_RGB32);
  }

  // Convert source to a 32-bit format we can interpolate directly.
  // All the weighted-sum math below (bicubic, Gaussian blur, unsharp mask)
  // operates per-channel on raw R/G/B/A bytes, including alpha itself, with no
  // knowledge of alpha weighting. If the image has an alpha channel we must
  // work in *premultiplied* alpha (Format_ARGB32_Premultiplied) rather than
  // straight alpha (Format_ARGB32): with straight alpha, a fully-transparent
  // texel can still carry an arbitrary baked-in RGB color (most exporters
  // render transparent regions on a black backdrop), and that color gets
  // averaged into neighboring opaque pixels near an edge, producing a dark or
  // light fringe. With premultiplied alpha, fully-transparent texels are
  // exactly (0,0,0,0), so they contribute nothing to the weighted sum
  // regardless of what was stored there, and the fringe disappears.
  QImage srcImg = *source.get();
  bool workingPremultiplied = srcImg.hasAlphaChannel();
  QImage::Format workFmt = workingPremultiplied ? QImage::Format_ARGB32_Premultiplied
                                                 : QImage::Format_RGB32;
  if (srcImg.format() != workFmt) {
    srcImg = srcImg.convertToFormat(workFmt);
  }

  bool isUpscaling = (W_dst > W_src) || (H_dst > H_src);

  if (isUpscaling) {
    // --- 1. Custom Separable 1D Bicubic Scaling ---
    double s_x = (double)W_src / W_dst;
    double s_y = (double)H_src / H_dst;

    // Precompute horizontal weights and clamp indices
    struct HorizWeight {
      int x0, x1, x2, x3;
      float w0, w1, w2, w3;
    };
    std::vector<HorizWeight> hWeights(W_dst);
    for (int x = 0; x < W_dst; ++x) {
      double u = x * s_x;
      int xin = std::floor(u);
      float dx = u - xin;
      hWeights[x].x0 = std::clamp(xin - 1, 0, W_src - 1);
      hWeights[x].x1 = std::clamp(xin,     0, W_src - 1);
      hWeights[x].x2 = std::clamp(xin + 1, 0, W_src - 1);
      hWeights[x].x3 = std::clamp(xin + 2, 0, W_src - 1);
      hWeights[x].w0 = BicubicWeights::w0(dx);
      hWeights[x].w1 = BicubicWeights::w1(dx);
      hWeights[x].w2 = BicubicWeights::w2(dx);
      hWeights[x].w3 = BicubicWeights::w3(dx);
    }

    // Precompute vertical weights and clamp indices
    struct VertWeight {
      int y0, y1, y2, y3;
      float w0, w1, w2, w3;
    };
    std::vector<VertWeight> vWeights(H_dst);
    for (int y = 0; y < H_dst; ++y) {
      double v = y * s_y;
      int yin = std::floor(v);
      float dy = v - yin;
      vWeights[y].y0 = std::clamp(yin - 1, 0, H_src - 1);
      vWeights[y].y1 = std::clamp(yin,     0, H_src - 1);
      vWeights[y].y2 = std::clamp(yin + 1, 0, H_src - 1);
      vWeights[y].y3 = std::clamp(yin + 2, 0, H_src - 1);
      vWeights[y].w0 = BicubicWeights::w0(dy);
      vWeights[y].w1 = BicubicWeights::w1(dy);
      vWeights[y].w2 = BicubicWeights::w2(dy);
      vWeights[y].w3 = BicubicWeights::w3(dy);
    }

    // Horizontal pass: W_src x H_src -> W_dst x H_src
    QImage interImg(W_dst, H_src, srcImg.format());
    
    // Determine thread count
    int numThreads = scalingThreadCount(executionMode);

    QThreadPool* pool = getScalingThreadPool(executionMode);

    {
      QSemaphore semaphore;
      int rowsPerThread = H_src / numThreads;
      if (rowsPerThread == 0) rowsPerThread = 1;

      int numTasks = 0;
      for (int i = 0; i < numThreads; ++i) {
        int y_start = i * rowsPerThread;
        int y_end = (i == numThreads - 1) ? H_src : (i + 1) * rowsPerThread;
        if (y_start >= H_src) break;

        numTasks++;
        pool->start(new ScalerTask([&srcImg, &interImg, &hWeights, W_dst, y_start, y_end, &semaphore]() {
          for (int y = y_start; y < y_end; ++y) {
            auto srcRow   = constScanlineSpan(srcImg, y);
            auto interRow = scanlineSpan(interImg, y);

            int x = 0;
#if defined(__AVX2__)
            int limit = W_dst - 1;
            for (; x < limit; x += 2) {
              const auto& hw_a = hWeights[x];
              const auto& hw_b = hWeights[x + 1];

              uint32_t p0_a = srcRow[hw_a.x0];
              uint32_t p1_a = srcRow[hw_a.x1];
              uint32_t p2_a = srcRow[hw_a.x2];
              uint32_t p3_a = srcRow[hw_a.x3];

              uint32_t p0_b = srcRow[hw_b.x0];
              uint32_t p1_b = srcRow[hw_b.x1];
              uint32_t p2_b = srcRow[hw_b.x2];
              uint32_t p3_b = srcRow[hw_b.x3];

              __m256 v_p0 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p0_b, p0_a)));
              __m256 v_p1 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p1_b, p1_a)));
              __m256 v_p2 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p2_b, p2_a)));
              __m256 v_p3 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p3_b, p3_a)));

              __m256 w0 = _mm256_setr_ps(hw_a.w0, hw_a.w0, hw_a.w0, hw_a.w0, hw_b.w0, hw_b.w0, hw_b.w0, hw_b.w0);
              __m256 w1 = _mm256_setr_ps(hw_a.w1, hw_a.w1, hw_a.w1, hw_a.w1, hw_b.w1, hw_b.w1, hw_b.w1, hw_b.w1);
              __m256 w2 = _mm256_setr_ps(hw_a.w2, hw_a.w2, hw_a.w2, hw_a.w2, hw_b.w2, hw_b.w2, hw_b.w2, hw_b.w2);
              __m256 w3 = _mm256_setr_ps(hw_a.w3, hw_a.w3, hw_a.w3, hw_a.w3, hw_b.w3, hw_b.w3, hw_b.w3, hw_b.w3);

              __m256 res = _mm256_mul_ps(v_p0, w0);
              res = _mm256_fmadd_ps(v_p1, w1, res);
              res = _mm256_fmadd_ps(v_p2, w2, res);
              res = _mm256_fmadd_ps(v_p3, w3, res);

              __m256 rounded = _mm256_min_ps(_mm256_max_ps(res, _mm256_setzero_ps()), _mm256_set1_ps(kColorMax));

              __m256i res_i = _mm256_cvtps_epi32(rounded);

              __m256i packed_16 = _mm256_packus_epi32(res_i, res_i);
              __m256i packed_8 = _mm256_packus_epi16(packed_16, packed_16);

              interRow[x] = _mm_cvtsi128_si32(_mm256_castsi256_si128(packed_8));
              interRow[x + 1] = _mm_cvtsi128_si32(_mm256_extractf128_si256(packed_8, 1));
            }
#endif
            // SSE2 per-pixel loop: the odd trailing pixel after the AVX2
            // loop, or the whole row in non-AVX2 builds.
            for (; x < W_dst; ++x) {
              const auto& hw = hWeights[x];
              __m128 acc = _mm_setzero_ps();
              acc = accumulatePixelSse2(acc, srcRow[hw.x0], hw.w0);
              acc = accumulatePixelSse2(acc, srcRow[hw.x1], hw.w1);
              acc = accumulatePixelSse2(acc, srcRow[hw.x2], hw.w2);
              acc = accumulatePixelSse2(acc, srcRow[hw.x3], hw.w3);
              interRow[x] = packPixelSse2(acc);
            }
          }
          semaphore.release(1);
        }));
      }
      semaphore.acquire(numTasks);
    }

    // Vertical pass + Cross-kernel Sharpening combined in one step
    QImage destImg(W_dst, H_dst, srcImg.format());

    {
      QSemaphore semaphore;
      int rowsPerThread = H_dst / numThreads;
      if (rowsPerThread == 0) rowsPerThread = 1;

      int numTasks = 0;
      for (int i = 0; i < numThreads; ++i) {
        int y_start = i * rowsPerThread;
        int y_end = (i == numThreads - 1) ? H_dst : (i + 1) * rowsPerThread;
        if (y_start >= H_dst) break;

        numTasks++;
        pool->start(new ScalerTask([&interImg, &destImg, &vWeights, W_dst, H_dst, y_start, y_end, &semaphore]() {
          // Thread-local sliding window buffer
          std::vector<std::vector<uint32_t>> rowBuffers(kSlidingWindowSize, std::vector<uint32_t>(W_dst));

          auto fillRowBuffer = [&](int yd, int bufIdx) {
            int yd_clamped = std::clamp(yd, 0, H_dst - 1);
            const auto& vw = vWeights[yd_clamped];
            auto r0 = constScanlineSpan(interImg, vw.y0);
            auto r1 = constScanlineSpan(interImg, vw.y1);
            auto r2 = constScanlineSpan(interImg, vw.y2);
            auto r3 = constScanlineSpan(interImg, vw.y3);
            uint32_t* out = rowBuffers[bufIdx].data();

            int x = 0;
#if defined(__AVX2__)
            __m256 w0 = _mm256_set1_ps(vw.w0);
            __m256 w1 = _mm256_set1_ps(vw.w1);
            __m256 w2 = _mm256_set1_ps(vw.w2);
            __m256 w3 = _mm256_set1_ps(vw.w3);

            int limit = W_dst - 1;
            for (; x < limit; x += 2) {
              uint32_t p0_a = r0[x];
              uint32_t p0_b = r0[x + 1];
              uint32_t p1_a = r1[x];
              uint32_t p1_b = r1[x + 1];
              uint32_t p2_a = r2[x];
              uint32_t p2_b = r2[x + 1];
              uint32_t p3_a = r3[x];
              uint32_t p3_b = r3[x + 1];

              __m256 v_p0 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p0_b, p0_a)));
              __m256 v_p1 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p1_b, p1_a)));
              __m256 v_p2 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p2_b, p2_a)));
              __m256 v_p3 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, p3_b, p3_a)));

              __m256 res = _mm256_mul_ps(v_p0, w0);
              res = _mm256_fmadd_ps(v_p1, w1, res);
              res = _mm256_fmadd_ps(v_p2, w2, res);
              res = _mm256_fmadd_ps(v_p3, w3, res);

              __m256 rounded = _mm256_min_ps(_mm256_max_ps(res, _mm256_setzero_ps()), _mm256_set1_ps(kColorMax));

              __m256i res_i = _mm256_cvtps_epi32(rounded);

              __m256i packed_16 = _mm256_packus_epi32(res_i, res_i);
              __m256i packed_8 = _mm256_packus_epi16(packed_16, packed_16);

              out[x] = _mm_cvtsi128_si32(_mm256_castsi256_si128(packed_8));
              out[x + 1] = _mm_cvtsi128_si32(_mm256_extractf128_si256(packed_8, 1));
            }
#endif
            // SSE2 per-pixel loop: the odd trailing pixel after the AVX2
            // loop, or the whole row in non-AVX2 builds.
            for (; x < W_dst; ++x) {
              __m128 acc = _mm_setzero_ps();
              acc = accumulatePixelSse2(acc, r0[x], vw.w0);
              acc = accumulatePixelSse2(acc, r1[x], vw.w1);
              acc = accumulatePixelSse2(acc, r2[x], vw.w2);
              acc = accumulatePixelSse2(acc, r3[x], vw.w3);
              out[x] = packPixelSse2(acc);
            }
          };

          // Prime window
          fillRowBuffer(y_start - 1, 0);
          fillRowBuffer(y_start, 1);
          fillRowBuffer(y_start + 1, 2);

          for (int y = y_start; y < y_end; ++y) {
            auto dstRow = scanlineSpan(destImg, y);

            int idxT = (y - y_start) % kSlidingWindowSize;
            int idxC = (y - y_start + 1) % kSlidingWindowSize;
            int idxB = (y - y_start + 2) % kSlidingWindowSize;

            const uint32_t* rowT = rowBuffers[idxT].data();
            const uint32_t* rowC = rowBuffers[idxC].data();
            const uint32_t* rowB = rowBuffers[idxB].data();

            // Border x = 0. A one-pixel-wide row has no right neighbor, so the
            // pixel stands in for it, as at the right border below.
            {
              uint32_t c = rowC[0];
              uint32_t t = rowT[0];
              uint32_t b = rowB[0];
              uint32_t l = c;
              uint32_t r = (W_dst > 1) ? rowC[1] : c;
              uint32_t res = 0;
              for (int ch = 0; ch < 4; ++ch) {
                int valC = (c >> (ch * 8)) & 0xFF;
                int valT = (t >> (ch * 8)) & 0xFF;
                int valB = (b >> (ch * 8)) & 0xFF;
                int valL = (l >> (ch * 8)) & 0xFF;
                int valR = (r >> (ch * 8)) & 0xFF;
                int sh = valC + ((4 * valC - valT - valB - valL - valR) >> 4);
                res |= (uint32_t)std::clamp(sh, 0, 255) << (ch * 8);
              }
              dstRow[0] = res;
            }

            int x = 1;
#if defined(__AVX2__)
            int avx_end = W_dst - 8;
            for (; x < avx_end; x += 8) {
              __m256i reg_C = _mm256_loadu_si256((const __m256i*)&rowC[x]);
              __m256i reg_T = _mm256_loadu_si256((const __m256i*)&rowT[x]);
              __m256i reg_B = _mm256_loadu_si256((const __m256i*)&rowB[x]);
              __m256i reg_L = _mm256_loadu_si256((const __m256i*)&rowC[x - 1]);
              __m256i reg_R = _mm256_loadu_si256((const __m256i*)&rowC[x + 1]);

              __m256i zero = _mm256_setzero_si256();

              __m256i C_lo = _mm256_unpacklo_epi8(reg_C, zero);
              __m256i C_hi = _mm256_unpackhi_epi8(reg_C, zero);

              __m256i T_lo = _mm256_unpacklo_epi8(reg_T, zero);
              __m256i T_hi = _mm256_unpackhi_epi8(reg_T, zero);

              __m256i B_lo = _mm256_unpacklo_epi8(reg_B, zero);
              __m256i B_hi = _mm256_unpackhi_epi8(reg_B, zero);

              __m256i L_lo = _mm256_unpacklo_epi8(reg_L, zero);
              __m256i L_hi = _mm256_unpackhi_epi8(reg_L, zero);

              __m256i R_lo = _mm256_unpacklo_epi8(reg_R, zero);
              __m256i R_hi = _mm256_unpackhi_epi8(reg_R, zero);

              // Parallelizing additions to reduce latency
              __m256i TB_lo = _mm256_add_epi16(T_lo, B_lo);
              __m256i LR_lo = _mm256_add_epi16(L_lo, R_lo);
              __m256i env_lo = _mm256_add_epi16(TB_lo, LR_lo);
              __m256i C4_lo = _mm256_slli_epi16(C_lo, 2);
              __m256i sum_lo = _mm256_sub_epi16(C4_lo, env_lo);
              __m256i diff_lo = _mm256_srai_epi16(sum_lo, 4);
              __m256i res_lo = _mm256_add_epi16(C_lo, diff_lo);

              __m256i TB_hi = _mm256_add_epi16(T_hi, B_hi);
              __m256i LR_hi = _mm256_add_epi16(L_hi, R_hi);
              __m256i env_hi = _mm256_add_epi16(TB_hi, LR_hi);
              __m256i C4_hi = _mm256_slli_epi16(C_hi, 2);
              __m256i sum_hi = _mm256_sub_epi16(C4_hi, env_hi);
              __m256i diff_hi = _mm256_srai_epi16(sum_hi, 4);
              __m256i res_hi = _mm256_add_epi16(C_hi, diff_hi);

              __m256i res_pack = _mm256_packus_epi16(res_lo, res_hi);
              _mm256_storeu_si256((__m256i*)&dstRow[x], res_pack);
            }
#endif

            // Scalar loop: the columns left after the AVX2 loop, or the whole
            // row in non-AVX2 builds.
            for (; x < W_dst; ++x) {
              uint32_t c = rowC[x];
              uint32_t t = rowT[x];
              uint32_t b = rowB[x];
              uint32_t l = rowC[x - 1];
              uint32_t r = (x == W_dst - 1) ? c : rowC[x + 1];
              uint32_t res = 0;
              for (int ch = 0; ch < 4; ++ch) {
                int valC = (c >> (ch * 8)) & 0xFF;
                int valT = (t >> (ch * 8)) & 0xFF;
                int valB = (b >> (ch * 8)) & 0xFF;
                int valL = (l >> (ch * 8)) & 0xFF;
                int valR = (r >> (ch * 8)) & 0xFF;
                int sh = valC + ((4 * valC - valT - valB - valL - valR) >> 4);
                res |= (uint32_t)std::clamp(sh, 0, 255) << (ch * 8);
              }
              dstRow[x] = res;
            }

            // Advance window
            if (y < H_dst - 1) {
              fillRowBuffer(y + 2, idxT);
            }
          }
          semaphore.release(1);
        }));
      }
      semaphore.acquire(numTasks);
    }

    if (workingPremultiplied)
      return destImg.convertToFormat(QImage::Format_ARGB32);
    return destImg;

  } else {
    // --- 2. Downscaling ---
    // Base resize using Qt bilinear scaling (srcImg is already premultiplied
    // when it has alpha, so this inherits the same fringe-free interpolation)
    QImage scaledImg = srcImg.scaled(destSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    QImage destImg(W_dst, H_dst, srcImg.format());

    // Determine thread count
    int numThreads = scalingThreadCount(executionMode);

    QThreadPool* pool = getScalingThreadPool(executionMode);

    {
      QSemaphore semaphore;
      int rowsPerThread = H_dst / numThreads;
      if (rowsPerThread == 0) rowsPerThread = 1;

      int numTasks = 0;
      for (int i = 0; i < numThreads; ++i) {
        int y_start = i * rowsPerThread;
        int y_end = (i == numThreads - 1) ? H_dst : (i + 1) * rowsPerThread;
        if (y_start >= H_dst) break;

        numTasks++;
        pool->start(new ScalerTask([&scaledImg, &destImg, W_dst, H_dst, y_start, y_end, &semaphore]() {
          // Thread-local sliding window buffer: stores 9 rows of horizontally blurred floats
          std::vector<std::vector<float>> rowBuffers(kGaussianKernelSize, std::vector<float>(W_dst * 4));

          __m128 vGaussWeights128[kGaussianKernelSize];
          for (int k = 0; k < kGaussianKernelSize; ++k)
            vGaussWeights128[k] = _mm_set1_ps(kGaussianWeights[k]);
          const __m128 vSharp128    = _mm_set1_ps(kUnsharpSharpStrength);
          const __m128 vBlur128     = _mm_set1_ps(kUnsharpBlurStrength);
#if defined(__AVX2__)
          __m256 vGaussWeights256[kGaussianKernelSize];
          for (int k = 0; k < kGaussianKernelSize; ++k)
            vGaussWeights256[k] = _mm256_set1_ps(kGaussianWeights[k]);
          const __m256 vSharp256    = _mm256_set1_ps(kUnsharpSharpStrength);
          const __m256 vBlur256     = _mm256_set1_ps(kUnsharpBlurStrength);
          const __m256 vColorMax256 = _mm256_set1_ps(kColorMax);
#endif

          auto blurRowHorizontal = [&](int yd, float* outRow) {
            int yd_clamped = std::clamp(yd, 0, H_dst - 1);
            auto srcRow = constScanlineSpan(scaledImg, yd_clamped);

            int x = 0;
#if defined(__AVX2__)
            for (; x + 1 < W_dst; x += 2) {
              __m256 sum = _mm256_setzero_ps();
              for (int k = -kGaussianHalfWidth; k <= kGaussianHalfWidth; ++k) {
                int sxA = std::clamp(x + k, 0, W_dst - 1);
                int sxB = std::clamp(x + 1 + k, 0, W_dst - 1);
                __m256 v_p = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_set_epi32(0, 0, srcRow[sxB], srcRow[sxA])));
                sum = _mm256_fmadd_ps(vGaussWeights256[k + kGaussianHalfWidth], v_p, sum);
              }
              _mm256_storeu_ps(&outRow[x * 4], sum);
            }
#endif
            // SSE2 per-pixel loop: the odd trailing pixel after the AVX2
            // loop, or the whole row in non-AVX2 builds.
            for (; x < W_dst; ++x) {
              __m128 sum = _mm_setzero_ps();
              for (int k = -kGaussianHalfWidth; k <= kGaussianHalfWidth; ++k) {
                int sx = std::clamp(x + k, 0, W_dst - 1);
                sum = _mm_add_ps(sum, _mm_mul_ps(vGaussWeights128[k + kGaussianHalfWidth],
                                                 unpackPixelSse2(srcRow[sx])));
              }
              _mm_storeu_ps(&outRow[x * 4], sum);
            }
          };

          // Prime window
          for (int r = 0; r < kGaussianKernelSize; ++r) {
            blurRowHorizontal(y_start - kGaussianHalfWidth + r, rowBuffers[r].data());
          }

          for (int y = y_start; y < y_end; ++y) {
            auto dstRow  = scanlineSpan(destImg, y);
            auto origRow = constScanlineSpan(scaledImg, y);

            // Compute vertical Gaussian blur + Unsharp Mask blending on the fly
            int x = 0;
#if defined(__AVX2__)
            for (; x + 1 < W_dst; x += 2) {
              __m256 sum = _mm256_setzero_ps();
              for (int k = 0; k < kGaussianKernelSize; ++k) {
                int bufIdx = (y - y_start + k) % kGaussianKernelSize;
                __m256 r_val = _mm256_loadu_ps(&rowBuffers[bufIdx][x * 4]);
                sum = _mm256_fmadd_ps(vGaussWeights256[k], r_val, sum);
              }

              __m128i orig_loaded = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&origRow[x]));
              __m256 orig_f = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(orig_loaded));

              // strength: 0.15 unsharp mask -> 1.15 * original - 0.15 * blurred
              __m256 final_f = _mm256_fmsub_ps(vSharp256, orig_f, _mm256_mul_ps(vBlur256, sum));

              __m256 rounded = _mm256_min_ps(_mm256_max_ps(final_f, _mm256_setzero_ps()), vColorMax256);

              __m256i res_i = _mm256_cvtps_epi32(rounded);
              __m256i packed_16 = _mm256_packus_epi32(res_i, res_i);
              __m256i packed_8 = _mm256_packus_epi16(packed_16, packed_16);

              dstRow[x]     = _mm_cvtsi128_si32(_mm256_castsi256_si128(packed_8));
              dstRow[x + 1] = _mm_cvtsi128_si32(_mm256_extractf128_si256(packed_8, 1));
            }
#endif
            // SSE2 per-pixel loop: the odd trailing pixel after the AVX2
            // loop, or the whole row in non-AVX2 builds.
            for (; x < W_dst; ++x) {
              __m128 sum = _mm_setzero_ps();
              for (int k = 0; k < kGaussianKernelSize; ++k) {
                int bufIdx = (y - y_start + k) % kGaussianKernelSize;
                __m128 r_val = _mm_loadu_ps(&rowBuffers[bufIdx][x * 4]);
                sum = _mm_add_ps(sum, _mm_mul_ps(vGaussWeights128[k], r_val));
              }

              __m128 orig_f = unpackPixelSse2(origRow[x]);

              // strength: 0.15 unsharp mask -> 1.15 * original - 0.15 * blurred
              __m128 final_f = _mm_sub_ps(_mm_mul_ps(vSharp128, orig_f), _mm_mul_ps(vBlur128, sum));

              dstRow[x] = packPixelSse2(final_f);
            }

            // Advance window
            if (y < H_dst - 1) {
              int idx_to_replace = (y - y_start) % kGaussianKernelSize;
              blurRowHorizontal(y + 5, rowBuffers[idx_to_replace].data());
            }
          }
          semaphore.release(1);
        }));
      }
      semaphore.acquire(numTasks);
    }

    if (workingPremultiplied)
      return destImg.convertToFormat(QImage::Format_ARGB32);
    return destImg;
  }
}

QImage ImageLib::scaled_MKS2021(std::shared_ptr<const QImage> source, QSize destSize) {
  return scaled_MKS2021WithMode(std::move(source), destSize, ExecutionMode::Interactive,
                                MksUpscaleMode::PreConvolved);
}

QImage ImageLib::scaled_MKS2021_26(std::shared_ptr<const QImage> source, QSize destSize) {
  return scaled_MKS2021WithMode(std::move(source), destSize, ExecutionMode::Interactive,
                                MksUpscaleMode::CombinedMkSharp);
}

QImage ImageLib::scaled_MKS2021WithMode(std::shared_ptr<const QImage> source,
                                        QSize destSize, ExecutionMode executionMode,
                                        MksUpscaleMode upscaleMode) {
  if (!source || source->isNull())
    return QImage();

  const int W_src = source->width();
  const int H_src = source->height();
  const int W_dst = destSize.width();
  const int H_dst = destSize.height();

  if (W_dst <= 0 || H_dst <= 0)
    return QImage();

  const bool hasAlpha = source->hasAlphaChannel();
  const QColorSpace colorSpace = source->colorSpace();
  const QImage::Format outFmt =
      hasAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32;

  // Degenerate case: no resampling to do at all. Match the output format and
  // preserve the source colour space.
  if (W_dst == W_src && H_dst == H_src) {
    QImage out = (source->format() == outFmt)
                     ? *source
                     : source->convertToFormat(outFmt);
    out.setColorSpace(colorSpace);
    return out;
  }

  // Prefer straight sRGB input so we never incur a lossy premultiply ->
  // un-premultiply roundtrip on straight-alpha images. If the input is
  // already premultiplied, keep it premultiplied and safely un-premultiply
  // in sRGB inside linearizeMksRow().
  const bool srcPremultiplied = hasAlpha && isPremultipliedFormat(source->format());
  const QImage::Format workFmt =
      !hasAlpha ? QImage::Format_RGB32
                : (srcPremultiplied ? QImage::Format_ARGB32_Premultiplied
                                    : QImage::Format_ARGB32);
  QImage srcImg = *source;
  if (srcImg.format() != workFmt)
    srcImg = srcImg.convertToFormat(workFmt);

  // sRGB, Display P3 (which uses the sRGB TRC) and untagged images use the
  // exact piecewise sRGB EOTF/OETF. Linear-transfer images skip EOTF/OETF.
  const bool linearInput = isLinearTransfer(colorSpace);
  // Warm up the static lookup tables on the calling thread before fanning out.
  if (!linearInput) {
    (void)srgbToLinearLut();
    (void)linearToSrgbTable();
  }

  // Build resampling taps once per axis; identical logic handles upscaling
  // and downscaling (the kernel is simply widened for the latter).
  std::vector<MksAxisTap> hTaps, vTaps;
  std::vector<float> hWeightPool, vWeightPool;
  buildMksAxisTaps(W_src, W_dst, upscaleMode, hTaps, hWeightPool);
  buildMksAxisTaps(H_src, H_dst, upscaleMode, vTaps, vWeightPool);

  const bool hUseFixed = std::ranges::all_of(
      hTaps, [](const MksAxisTap &t) { return t.count <= kMksFixedTaps; });
  const bool vUseFixed = std::ranges::all_of(
      vTaps, [](const MksAxisTap &t) { return t.count <= kMksFixedTaps; });

  MksFixedTaps hFixedTaps, vFixedTaps;
  if (hUseFixed)
    hFixedTaps = convertToFixedTaps(hTaps, hWeightPool);
  if (vUseFixed)
    vFixedTaps = convertToFixedTaps(vTaps, vWeightPool);

  int maxVerticalTaps = 1;
  for (const MksAxisTap &t : vTaps)
    maxVerticalTaps = std::max(maxVerticalTaps, t.count);
  const int requiredRingSlots =
      vUseFixed ? std::max(maxVerticalTaps, kMksFixedTaps) : maxVerticalTaps;
  const int ringSlots = std::max(1, std::min(requiredRingSlots, H_src));

  const int numThreads = scalingThreadCount(executionMode);
  QThreadPool *pool = getScalingThreadPool(executionMode);

  // Streaming float ring buffer per worker band: avoids allocating a full
  // W_dst x H_src float4 intermediate image and keeps working sets in cache.
  QImage destImg(W_dst, H_dst, outFmt);
  destImg.setColorSpace(colorSpace);
  {
    QSemaphore semaphore;
    int rowsPerThread = H_dst / numThreads;
    if (rowsPerThread == 0)
      rowsPerThread = 1;

    int numTasks = 0;
    for (int i = 0; i < numThreads; ++i) {
      const int y_start = i * rowsPerThread;
      const int y_end = (i == numThreads - 1) ? H_dst : (i + 1) * rowsPerThread;
      if (y_start >= H_dst)
        break;

      numTasks++;
      pool->start(new ScalerTask([&srcImg, &destImg, &hTaps, &hWeightPool,
                                  &hFixedTaps, hUseFixed, &vTaps, &vWeightPool,
                                  &vFixedTaps, vUseFixed, ringSlots, W_src,
                                  H_src, W_dst, y_start, y_end, hasAlpha,
                                  srcPremultiplied, linearInput,
                                  &semaphore]() {
        const size_t dstRowFloats = static_cast<size_t>(W_dst) * kMksChannels;
        std::vector<float> linearSrcRow(static_cast<size_t>(W_src) * kMksChannels);
        std::vector<float> ringBuffer(static_cast<size_t>(ringSlots) * dstRowFloats);

        std::array<const float *, kMksFixedTaps> fixedRows{};
        std::vector<const float *> generalRows;
        if (!vUseFixed)
          generalRows.reserve(static_cast<size_t>(ringSlots));

        int nextSrcRow = std::clamp(vTaps[y_start].left, 0, H_src - 1);
        for (int y = y_start; y < y_end; ++y) {
          const MksAxisTap &vTap = vTaps[y];
          const int lastNeeded = std::clamp(vTap.left + vTap.count - 1, 0, H_src - 1);
          while (nextSrcRow <= lastNeeded) {
            linearizeMksRow(constScanlineSpan(srcImg, nextSrcRow),
                            linearSrcRow.data(), hasAlpha, srcPremultiplied,
                            linearInput);
            float *ringSlot =
                ringBuffer.data() + static_cast<size_t>(nextSrcRow % ringSlots) * dstRowFloats;
            if (hUseFixed) {
              mksHorizontalFloatFixed(linearSrcRow.data(), ringSlot, hFixedTaps,
                                      W_src, W_dst);
            } else {
              mksHorizontalFloatGeneral(linearSrcRow.data(), ringSlot, hTaps,
                                        hWeightPool, W_src, W_dst);
            }
            ++nextSrcRow;
          }

          auto dstRow = scanlineSpan(destImg, y);
          if (vUseFixed) {
            const int left = vFixedTaps.left[y];
            for (int t = 0; t < kMksFixedTaps; ++t) {
              const int srcY = std::clamp(left + t, 0, H_src - 1);
              fixedRows[t] = ringBuffer.data() +
                             static_cast<size_t>(srcY % ringSlots) * dstRowFloats;
            }
            mksVerticalFloatFixedRow(fixedRows, vFixedTaps.weights[y], dstRow,
                                     W_dst, hasAlpha, linearInput);
          } else {
            generalRows.resize(static_cast<size_t>(vTap.count));
            for (int t = 0; t < vTap.count; ++t) {
              const int srcY = std::clamp(vTap.left + t, 0, H_src - 1);
              generalRows[t] = ringBuffer.data() +
                               static_cast<size_t>(srcY % ringSlots) * dstRowFloats;
            }
            mksVerticalFloatGeneralRow(
                generalRows, vWeightPool.data() + vTap.weightOffset, vTap.count,
                dstRow, W_dst, hasAlpha, linearInput);
          }
        }
        semaphore.release(1);
      }));
    }
    semaphore.acquire(numTasks);
  }

  return destImg;
}

QImage ImageLib::applyColorAdjustments(std::shared_ptr<const QImage> source,
                                       const ColorAdjustments &adjustments) {
  return applyColorAdjustmentsWithMode(std::move(source), adjustments,
                                       ExecutionMode::Interactive);
}

QImage ImageLib::applyColorAdjustmentsForBatch(
    std::shared_ptr<const QImage> source, const ColorAdjustments &adjustments,
    const WhiteBalanceFactors *wbOverride) {
  return applyColorAdjustmentsWithMode(std::move(source), adjustments,
                                       ExecutionMode::Batch, wbOverride);
}

namespace {
// Smart Enhance of the rows [yStart, yEnd) of an ARGB32 image. Every pixel
// depends only on itself and wb, so disjoint row ranges can run in parallel.
void smartEnhanceRows(uchar *bits, int bytesPerLine, int width, int yStart,
                      int yEnd, const WhiteBalanceFactors &wb, float strength) {
  constexpr float kShadowCutoff = 0.392f;
  constexpr float kHighlightCutoff = 0.608f;
  constexpr float kShadowAmount = 0.25f;
  constexpr float kHighlightAmount = 0.25f;
  const auto overlay = [](float s, float b) noexcept {
    return s < 0.5f ? 2.0f * s * b : 1.0f - 2.0f * (1.0f - s) * (1.0f - b);
  };

  for (int y = yStart; y < yEnd; ++y) {
    QRgb *line = reinterpret_cast<QRgb*>(bits + y * bytesPerLine);
    for (int x = 0; x < width; ++x) {
      QRgb pixel = line[x];
      float origR = qRed(pixel) / 255.0f;
      float origG = qGreen(pixel) / 255.0f;
      float origB = qBlue(pixel) / 255.0f;

      // 1. Auto White Balance per-channel stretch
      float r = std::clamp(origR * wb.scale[0] + wb.bias[0], 0.0f, 1.0f);
      float g = std::clamp(origG * wb.scale[1] + wb.bias[1], 0.0f, 1.0f);
      float b = std::clamp(origB * wb.scale[2] + wb.bias[2], 0.0f, 1.0f);

      float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;

      float shadowWeight = 0.0f;
      if (lum < kShadowCutoff) {
        float t = lum / kShadowCutoff;
        shadowWeight = 1.0f - t * t;
      }

      float highlightWeight = 0.0f;
      if (lum > kHighlightCutoff) {
        float t = (1.0f - lum) / (1.0f - kHighlightCutoff);
        highlightWeight = 1.0f - t * t;
      }

      float rAdj = r;
      float gAdj = g;
      float bAdj = b;

      float sR = overlay(r, 1.0f - lum);
      float sG = overlay(g, 1.0f - lum);
      float sB = overlay(b, 1.0f - lum);
      rAdj = std::lerp(rAdj, sR, kShadowAmount * shadowWeight);
      gAdj = std::lerp(gAdj, sG, kShadowAmount * shadowWeight);
      bAdj = std::lerp(bAdj, sB, kShadowAmount * shadowWeight);

      float hR = overlay(r, lum);
      float hG = overlay(g, lum);
      float hB = overlay(b, lum);
      rAdj = std::lerp(rAdj, hR, kHighlightAmount * highlightWeight);
      gAdj = std::lerp(gAdj, hG, kHighlightAmount * highlightWeight);
      bAdj = std::lerp(bAdj, hB, kHighlightAmount * highlightWeight);

      float midR = rAdj - 0.5f;
      float midG = gAdj - 0.5f;
      float midB = bAdj - 0.5f;
      rAdj = std::clamp(rAdj + midR * (1.0f - 4.0f * midR * midR) * 0.10f, 0.0f, 1.0f);
      gAdj = std::clamp(gAdj + midG * (1.0f - 4.0f * midG * midG) * 0.10f, 0.0f, 1.0f);
      bAdj = std::clamp(bAdj + midB * (1.0f - 4.0f * midB * midB) * 0.10f, 0.0f, 1.0f);

      int finalR = std::clamp(static_cast<int>(std::round(std::lerp(origR, rAdj, strength) * 255.0f)), 0, 255);
      int finalG = std::clamp(static_cast<int>(std::round(std::lerp(origG, gAdj, strength) * 255.0f)), 0, 255);
      int finalB = std::clamp(static_cast<int>(std::round(std::lerp(origB, bAdj, strength) * 255.0f)), 0, 255);
      line[x] = (pixel & 0xFF000000) | (finalR << 16) | (finalG << 8) | finalB;
    }
  }
}

void applySmartEnhanceToImage(QImage &image, float amount,
                              ImageLib::ExecutionMode executionMode,
                              const WhiteBalanceFactors *wbOverride) {
  if (std::abs(amount) <= kColorAdjustmentEpsilon || image.isNull())
    return;
  const int width = image.width();
  const int height = image.height();
  if (width <= 0 || height <= 0)
    return;
  const int bytesPerLine = image.bytesPerLine();
  uchar *bits = image.bits();
  if (!bits)
    return;

  const WhiteBalanceFactors wb =
      wbOverride ? *wbOverride : calculateWhiteBalanceFactors(&image);
  const float strength = std::clamp(amount, 0.0f, 1.0f);

  // Same row split as the colour matrix pass below.
  const int numThreads = scalingThreadCount(executionMode);
  if (numThreads <= 1) {
    smartEnhanceRows(bits, bytesPerLine, width, 0, height, wb, strength);
    return;
  }
  QThreadPool *pool = getScalingThreadPool(executionMode);
  QSemaphore semaphore;
  int rowsPerThread = height / numThreads;
  if (rowsPerThread == 0)
    rowsPerThread = 1;

  int numTasks = 0;
  for (int i = 0; i < numThreads; ++i) {
    const int y_start = i * rowsPerThread;
    const int y_end = (i == numThreads - 1) ? height : (i + 1) * rowsPerThread;
    if (y_start >= height)
      break;

    numTasks++;
    pool->start(new ScalerTask([bits, bytesPerLine, width, y_start, y_end, &wb,
                                strength, &semaphore]() {
      smartEnhanceRows(bits, bytesPerLine, width, y_start, y_end, wb, strength);
      semaphore.release(1);
    }));
  }
  semaphore.acquire(numTasks);
}
} // namespace

QImage ImageLib::applyColorAdjustmentsWithMode(std::shared_ptr<const QImage> source,
                                               const ColorAdjustments &adjustments,
                                               ExecutionMode executionMode,
                                               const WhiteBalanceFactors *wbOverride) {
  if (!source)
    return QImage();

  QImage dst = source->convertToFormat(QImage::Format_ARGB32);
  if (adjustments.hasSmartEnhance()) {
    applySmartEnhanceToImage(dst, adjustments.smartEnhance, executionMode, wbOverride);
  }
  const bool vibranceActive = adjustments.hasVibrance();
  if (!adjustments.hasMatrixAdjustments() && !vibranceActive) {
    return dst;
  }
  // One pass: matrix, clamp, vibrance, one rounding (as the GPU does). Vibrance
  // alone skips the matrix: the identity would leave every value unchanged.
  const bool matrixActive = adjustments.hasMatrixAdjustments();
  ColorMatrix cm = matrixActive ? colorAdjustmentMatrix(adjustments) : ColorMatrix{};
  const float vibrance = adjustments.vibrance;

  int height = dst.height();
  int width = dst.width();

  dst.detach();
  uchar *bits = dst.bits();
  int bytesPerLine = dst.bytesPerLine();

  int numThreads = scalingThreadCount(executionMode);

  QThreadPool* pool = getScalingThreadPool(executionMode);

  {
    QSemaphore semaphore;
    int rowsPerThread = height / numThreads;
    if (rowsPerThread == 0) rowsPerThread = 1;

    int numTasks = 0;
    for (int i = 0; i < numThreads; ++i) {
      int y_start = i * rowsPerThread;
      int y_end = (i == numThreads - 1) ? height : (i + 1) * rowsPerThread;
      if (y_start >= height) break;

      numTasks++;
      pool->start(new ScalerTask([bits, bytesPerLine, cm, matrixActive, vibrance, vibranceActive, width, y_start, y_end, &semaphore]() {
#if defined(__AVX2__)
        // Set up AVX2 constants
        const __m256i mask_b_i = _mm256_set1_epi32(0x000000FF);
        const __m256i mask_g_i = _mm256_set1_epi32(0x0000FF00);
        const __m256i mask_r_i = _mm256_set1_epi32(0x00FF0000);
        const __m256i mask_a_i = _mm256_set1_epi32(0xFF000000);

        const __m256 v_zero = _mm256_setzero_ps();
        const __m256 v_255 = _mm256_set1_ps(255.0f);

        const __m256 v_m00 = _mm256_set1_ps(cm.m[0][0]);
        const __m256 v_m01 = _mm256_set1_ps(cm.m[0][1]);
        const __m256 v_m02 = _mm256_set1_ps(cm.m[0][2]);

        const __m256 v_m10 = _mm256_set1_ps(cm.m[1][0]);
        const __m256 v_m11 = _mm256_set1_ps(cm.m[1][1]);
        const __m256 v_m12 = _mm256_set1_ps(cm.m[1][2]);

        const __m256 v_m20 = _mm256_set1_ps(cm.m[2][0]);
        const __m256 v_m21 = _mm256_set1_ps(cm.m[2][1]);
        const __m256 v_m22 = _mm256_set1_ps(cm.m[2][2]);

        // Pre-scale offset to avoid doing it per pixel
        const __m256 v_offset_scaled = _mm256_set1_ps(cm.offset * 255.0f);

        // Vibrance (see applyColorAdjustmentVibrance()), computed on the
        // [0, 255] scale.
        // Negative: luma pivot, factor = max(0, base + slope * (peak - low)).
        const __m256 v_luma_r = _mm256_set1_ps(kColorLumaR);
        const __m256 v_luma_g = _mm256_set1_ps(kColorLumaG);
        const __m256 v_luma_b = _mm256_set1_ps(kColorLumaB);
        const __m256 v_vib_base = _mm256_set1_ps(1.0f + vibrance * kVibranceNegBase);
        const __m256 v_vib_slope = _mm256_set1_ps((vibrance * kVibranceNegSlope) / 255.0f);
        // Positive: peak pivot, factor = (1 + v * boost) - v * falloff * t,
        // t = clamp(S * tScale + tOffset, 0, 1).
        const bool vibPositive = vibrance >= 0.0f;
        const __m256 v_one = _mm256_set1_ps(1.0f);
        const __m256 v_min_peak = _mm256_set1_ps(kVibranceMinPeak * 255.0f);
        const __m256 v_pos_base = _mm256_set1_ps(1.0f + vibrance * kVibrancePosBoost);
        const __m256 v_pos_falloff = _mm256_set1_ps(vibrance * kVibrancePosFalloff);
        const __m256 v_t_scale = _mm256_set1_ps(1.0f / (1.0f - kVibrancePosFalloffStart));
        const __m256 v_t_offset = _mm256_set1_ps(-kVibrancePosFalloffStart / (1.0f - kVibrancePosFalloffStart));
#endif

        for (int y = y_start; y < y_end; ++y) {
          QRgb *line = reinterpret_cast<QRgb*>(bits + y * bytesPerLine);
          int x = 0;
#if defined(__AVX2__)
          int avx_end = width - 8;

          for (; x <= avx_end; x += 8) {
            __m256i pix = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&line[x]));

            // Extract channels as 32-bit integers
            __m256i b_i = _mm256_and_si256(pix, mask_b_i);
            __m256i g_i = _mm256_srli_epi32(_mm256_and_si256(pix, mask_g_i), 8);
            __m256i r_i = _mm256_srli_epi32(_mm256_and_si256(pix, mask_r_i), 16);
            __m256i a_i = _mm256_and_si256(pix, mask_a_i);

            // Convert to float in [0.0, 255.0] range directly without inverse division
            __m256 b_f = _mm256_cvtepi32_ps(b_i);
            __m256 g_f = _mm256_cvtepi32_ps(g_i);
            __m256 r_f = _mm256_cvtepi32_ps(r_i);

            // Apply matrix: out = M * in + pre_scaled_offset. Without it the
            // values are the unpacked bytes, already within [0, 255].
            __m256 out_r = r_f;
            __m256 out_g = g_f;
            __m256 out_b = b_f;
            if (matrixActive) {
              out_r = _mm256_fmadd_ps(v_m00, r_f, _mm256_fmadd_ps(v_m01, g_f, _mm256_fmadd_ps(v_m02, b_f, v_offset_scaled)));
              out_g = _mm256_fmadd_ps(v_m10, r_f, _mm256_fmadd_ps(v_m11, g_f, _mm256_fmadd_ps(v_m12, b_f, v_offset_scaled)));
              out_b = _mm256_fmadd_ps(v_m20, r_f, _mm256_fmadd_ps(v_m21, g_f, _mm256_fmadd_ps(v_m22, b_f, v_offset_scaled)));

              // Clamp to [0, 255]
              out_r = _mm256_min_ps(_mm256_max_ps(out_r, v_zero), v_255);
              out_g = _mm256_min_ps(_mm256_max_ps(out_g, v_zero), v_255);
              out_b = _mm256_min_ps(_mm256_max_ps(out_b, v_zero), v_255);
            }

            if (vibranceActive) {
              const __m256 peak = _mm256_max_ps(out_r, _mm256_max_ps(out_g, out_b));
              const __m256 low = _mm256_min_ps(out_r, _mm256_min_ps(out_g, out_b));
              const __m256 chroma = _mm256_sub_ps(peak, low);
              __m256 factor;
              __m256 pivot;
              if (vibPositive) {
                const __m256 sat = _mm256_div_ps(chroma, _mm256_max_ps(peak, v_min_peak));
                const __m256 t = _mm256_min_ps(
                    v_one, _mm256_max_ps(v_zero, _mm256_fmadd_ps(sat, v_t_scale, v_t_offset)));
                factor = _mm256_fnmadd_ps(v_pos_falloff, t, v_pos_base);
                pivot = peak;
              } else {
                factor = _mm256_max_ps(
                    v_zero, _mm256_fmadd_ps(v_vib_slope, chroma, v_vib_base));
                pivot = _mm256_fmadd_ps(
                    v_luma_r, out_r,
                    _mm256_fmadd_ps(v_luma_g, out_g, _mm256_mul_ps(v_luma_b, out_b)));
              }
              out_r = _mm256_fmadd_ps(_mm256_sub_ps(out_r, pivot), factor, pivot);
              out_g = _mm256_fmadd_ps(_mm256_sub_ps(out_g, pivot), factor, pivot);
              out_b = _mm256_fmadd_ps(_mm256_sub_ps(out_b, pivot), factor, pivot);
              out_r = _mm256_min_ps(_mm256_max_ps(out_r, v_zero), v_255);
              out_g = _mm256_min_ps(_mm256_max_ps(out_g, v_zero), v_255);
              out_b = _mm256_min_ps(_mm256_max_ps(out_b, v_zero), v_255);
            }

            // Convert back to integers (cvtps2dq rounds to nearest)
            __m256i out_r_i = _mm256_cvtps_epi32(out_r);
            __m256i out_g_i = _mm256_cvtps_epi32(out_g);
            __m256i out_b_i = _mm256_cvtps_epi32(out_b);

            // Repack channels into ARGB format
            __m256i out_r_shifted = _mm256_slli_epi32(out_r_i, 16);
            __m256i out_g_shifted = _mm256_slli_epi32(out_g_i, 8);

            __m256i out_pix = _mm256_or_si256(a_i, _mm256_or_si256(out_r_shifted, _mm256_or_si256(out_g_shifted, out_b_i)));

            _mm256_storeu_si256(reinterpret_cast<__m256i*>(&line[x]), out_pix);
          }
#endif

          // Scalar loop: the pixels left after the AVX2 loop, or the whole
          // row in non-AVX2 builds.
          for (; x < width; ++x) {
            QRgb pixel = line[x];
            unsigned int a = pixel & 0xFF000000;
            float r = ((pixel >> 16) & 0xFF);
            float g = ((pixel >> 8) & 0xFF);
            float b = (pixel & 0xFF);

            float out_r = r;
            float out_g = g;
            float out_b = b;
            if (matrixActive) {
              out_r = cm.m[0][0] * r + cm.m[0][1] * g + cm.m[0][2] * b + cm.offset * 255.0f;
              out_g = cm.m[1][0] * r + cm.m[1][1] * g + cm.m[1][2] * b + cm.offset * 255.0f;
              out_b = cm.m[2][0] * r + cm.m[2][1] * g + cm.m[2][2] * b + cm.offset * 255.0f;
            }

            if (vibranceActive) {
              constexpr float kByteMax = 255.0f;
              float rgb[3] = {std::clamp(out_r, 0.0f, kByteMax) / kByteMax,
                              std::clamp(out_g, 0.0f, kByteMax) / kByteMax,
                              std::clamp(out_b, 0.0f, kByteMax) / kByteMax};
              applyColorAdjustmentVibrance(rgb, vibrance);
              out_r = rgb[0] * kByteMax;
              out_g = rgb[1] * kByteMax;
              out_b = rgb[2] * kByteMax;
            }

            int nr = std::clamp(static_cast<int>(out_r + 0.5f), 0, 255);
            int ng = std::clamp(static_cast<int>(out_g + 0.5f), 0, 255);
            int nb = std::clamp(static_cast<int>(out_b + 0.5f), 0, 255);

            line[x] = a | (nr << 16) | (ng << 8) | nb;
          }
        }
        semaphore.release(1);
      }));
    }
    semaphore.acquire(numTasks);
  }

  return dst;
}

QImage ImageLib::loadICO(const QString &path) {
  QIcon icon(path);
  QList<QSize> sizes = icon.availableSizes();
  if (sizes.isEmpty()) {
    return QImage();
  }
  QSize maxSize = *std::ranges::max_element(sizes, {}, &QSize::width);
  QPixmap iconPix = icon.pixmap(maxSize);
  return iconPix.toImage();
}
