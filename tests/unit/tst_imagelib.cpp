#include <QColorSpace>
#include <QImage>
#include <QRgba64>
#include <QTest>

#include <array>
#include <cmath>
#include <memory>

#include "testsuites.h"
#include "utils/autocoloradjustments.h"
#include "utils/coloradjustments.h"
#include "utils/imagelib.h"

// CPU image operations of ImageLib (utils/imagelib.cpp). The SSE2 build runs
// their non-AVX2 paths, so these tests also run under Intel SDE (-mrm) there.
//
// Every float-to-8-bit conversion must round exactly once. A flat image keeps
// its level through any resampling whose weights sum to one, and a neutral
// colour adjustment is the identity, so any rounding bias shows up as a level
// change. The widths cover the 8-pixel AVX2 loops and their scalar tails.

namespace {
using namespace Qt::StringLiterals;

// Wider than two 8-pixel AVX2 blocks, with a remainder for the scalar tail.
constexpr int kOddWidth = 37;
constexpr int kOddHeight = 23;
// Upscale and downscale targets for kOddWidth x kOddHeight.
constexpr QSize kUpscaledSize(83, 51);
constexpr QSize kDownscaledSize(17, 11);
// A one-pixel-wide column and its vertical upscale (the sharpen pass of
// scaled_Smart then has no right neighbour at x = 0).
constexpr QSize kColumnSize(1, 9);
constexpr QSize kColumnUpscaledSize(1, 21);

constexpr int kMaxLevel = 255;
constexpr int kOpaque = 255;

// Odd channel levels: a +0.5 bias before round-to-nearest moves an exact odd
// level up by one (ties to even), so the bias cannot hide behind an even one.
constexpr int kFlatRed = 101;
constexpr int kFlatGreen = 37;
constexpr int kFlatBlue = 201;

enum class Scaler { Smart, Mks2021, Mks2021_26 };

QImage flatImage(QSize size) {
  QImage image(size, QImage::Format_ARGB32);
  image.fill(qRgba(kFlatRed, kFlatGreen, kFlatBlue, kOpaque));
  return image;
}

// Every 8-bit level in every channel at least once.
QImage levelRamp() {
  QImage image(kOddWidth, kOddHeight, QImage::Format_ARGB32);
  int level = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const int red = level % (kMaxLevel + 1);
      const int green = (level * 3) % (kMaxLevel + 1);
      const int blue = (kMaxLevel - level % (kMaxLevel + 1));
      image.setPixel(x, y, qRgba(red, green, blue, kOpaque));
      ++level;
    }
  }
  return image;
}

QImage scaledWith(Scaler scaler, const QImage &source, QSize target) {
  auto shared = std::make_shared<const QImage>(source);
  QImage result;
  if (scaler == Scaler::Smart)
    result = ImageLib::scaled_Smart(shared, target);
  else if (scaler == Scaler::Mks2021_26)
    result = ImageLib::scaled_MKS2021_26(shared, target);
  else
    result = ImageLib::scaled_MKS2021(shared, target);
  return result.convertToFormat(QImage::Format_ARGB32);
}

// Index of the first pixel that differs from expected, or -1.
int firstMismatch(const QImage &image, QRgb expected) {
  for (int y = 0; y < image.height(); ++y)
    for (int x = 0; x < image.width(); ++x)
      if (image.pixel(x, y) != expected)
        return y * image.width() + x;
  return -1;
}
} // namespace

Q_DECLARE_METATYPE(Scaler)

class ImageLibTests : public QObject {
  Q_OBJECT

private slots:
  void scalersKeepFlatLevels_data() {
    QTest::addColumn<Scaler>("scaler");
    QTest::addColumn<QSize>("target");

    QTest::newRow("smart upscale") << Scaler::Smart << kUpscaledSize;
    QTest::newRow("smart downscale") << Scaler::Smart << kDownscaledSize;
    QTest::newRow("mks2021 upscale") << Scaler::Mks2021 << kUpscaledSize;
    QTest::newRow("mks2021 downscale") << Scaler::Mks2021 << kDownscaledSize;
    QTest::newRow("mks2021/26 upscale") << Scaler::Mks2021_26 << kUpscaledSize;
    QTest::newRow("mks2021/26 downscale") << Scaler::Mks2021_26 << kDownscaledSize;
  }

  void mks2021_26HandlesTinyUpscales() {
    const QImage tiny2x2 = flatImage(QSize(2, 2));
    const QImage res2to5 = scaledWith(Scaler::Mks2021_26, tiny2x2, QSize(5, 5));
    QCOMPARE(res2to5.size(), QSize(5, 5));
    QCOMPARE(firstMismatch(res2to5, qRgba(kFlatRed, kFlatGreen, kFlatBlue, kOpaque)), -1);

    const QImage tiny1x1 = flatImage(QSize(1, 1));
    const QImage res1to4 = scaledWith(Scaler::Mks2021_26, tiny1x1, QSize(4, 4));
    QCOMPARE(res1to4.size(), QSize(4, 4));
    QCOMPARE(firstMismatch(res1to4, qRgba(kFlatRed, kFlatGreen, kFlatBlue, kOpaque)), -1);

    // Non-flat 2x1 step upscaled to 5x1 exercises the fixed-11-tap fast path
    // with fewer non-zero taps and clamped output/source edges.
    QImage step(2, 1, QImage::Format_ARGB32);
    step.setPixel(0, 0, qRgba(0, 0, 0, kOpaque));
    step.setPixel(1, 0, qRgba(kMaxLevel, kMaxLevel, kMaxLevel, kOpaque));
    const QImage resStep = scaledWith(Scaler::Mks2021_26, step, QSize(5, 1));
    QCOMPARE(resStep.size(), QSize(5, 1));
    QVERIFY(qRed(resStep.pixel(0, 0)) < qRed(resStep.pixel(4, 0)));
    // Linear-light midpoint of 0 and 255 is 0.5 linear (~188 sRGB).
    QVERIFY(qRed(resStep.pixel(2, 0)) >= 184 && qRed(resStep.pixel(2, 0)) <= 192);
  }

  void scalersKeepFlatLevels() {
    QFETCH(Scaler, scaler);
    QFETCH(QSize, target);

    const QImage result = scaledWith(scaler, flatImage(QSize(kOddWidth, kOddHeight)), target);
    QCOMPARE(result.size(), target);
    QCOMPARE(firstMismatch(result, qRgba(kFlatRed, kFlatGreen, kFlatBlue, kOpaque)), -1);
  }

  void smartUpscalesOnePixelWideColumn() {
    const QImage result = scaledWith(Scaler::Smart, flatImage(kColumnSize), kColumnUpscaledSize);
    QCOMPARE(result.size(), kColumnUpscaledSize);
    QCOMPARE(firstMismatch(result, qRgba(kFlatRed, kFlatGreen, kFlatBlue, kOpaque)), -1);
  }

  void neutralColorAdjustmentKeepsPixels() {
    const QImage source = levelRamp();
    const QImage result = ImageLib::applyColorAdjustments(
        std::make_shared<const QImage>(source), ColorAdjustments{});
    QCOMPARE(result.size(), source.size());
    for (int y = 0; y < source.height(); ++y)
      for (int x = 0; x < source.width(); ++x)
        QCOMPARE(result.pixel(x, y), source.pixel(x, y));
  }

  void smartEnhancePreservesMonochromeAndFlatImages() {
    // 1. A flat image gives no channel range to stretch: the white balance
    // leaves it as it is (the tone curve still applies).
    const QImage flat = flatImage(QSize(64, 64));
    const WhiteBalanceFactors factors = calculateWhiteBalanceFactors(&flat);
    for (int channel = 0; channel < 3; ++channel) {
      QCOMPARE(factors.scale[channel], 1.0f);
      QCOMPARE(factors.bias[channel], 0.0f);
    }
    ColorAdjustments adj;
    adj.smartEnhance = 1.0f;
    const QImage flatResult = ImageLib::applyColorAdjustments(
        std::make_shared<const QImage>(flat), adj);
    QCOMPARE(flatResult.size(), flat.size());

    // 2. Pure red image with near-zero green and blue should not blow up into cyan
    QImage redImage(32, 32, QImage::Format_ARGB32);
    redImage.fill(qRgb(200, 0, 0));
    const QImage redResult = ImageLib::applyColorAdjustments(
        std::make_shared<const QImage>(redImage), adj);
    QCOMPARE(qGreen(redResult.pixel(0, 0)), 0);
    QCOMPARE(qBlue(redResult.pixel(0, 0)), 0);
  }

  void vibranceLiftsMutedPixelsAndKeepsGreyAndAlpha() {
    constexpr int kMutedRed = 153;
    constexpr int kMutedOther = 128;
    constexpr int kAlpha = 200;
    QImage source(kOddWidth, kOddHeight, QImage::Format_ARGB32);
    source.fill(qRgba(kMutedRed, kMutedOther, kMutedOther, kAlpha));
    source.setPixel(0, 0, qRgba(kMutedOther, kMutedOther, kMutedOther, kAlpha));
    ColorAdjustments adj;
    adj.vibrance = 1.0f;
    // Vibrance alone, then together with a matrix adjustment: both run the
    // same fused pass.
    for (const float contrast : {ColorAdjustments::kNeutralContrast, 1.1f}) {
      adj.contrast = contrast;
      const QImage result = ImageLib::applyColorAdjustments(
          std::make_shared<const QImage>(source), adj);
      QCOMPARE(result.size(), source.size());
      QCOMPARE(qAlpha(result.pixel(1, 1)), kAlpha);
      if (contrast == ColorAdjustments::kNeutralContrast) {
        // Vibrance alone pivots on the peak channel (red here), which must
        // not move at all.
        QCOMPARE(qRed(result.pixel(1, 1)), qRed(source.pixel(1, 1)));
      } else {
        // With the contrast matrix the red peak is lifted by the matrix.
        QVERIFY(qRed(result.pixel(1, 1)) > qRed(source.pixel(1, 1)));
      }
      QVERIFY(qGreen(result.pixel(1, 1)) < qGreen(source.pixel(1, 1)));
      QCOMPARE(qRed(result.pixel(0, 0)), qGreen(result.pixel(0, 0)));
      QCOMPARE(qGreen(result.pixel(0, 0)), qBlue(result.pixel(0, 0)));
    }
  }

  void smartEnhancePreservesMonochromaticImagesWithNoise() {
    constexpr int kWidth = 64;
    constexpr int kHeight = 64;
    ColorAdjustments adj;
    adj.smartEnhance = 1.0f;

    // Test each primary channel as the dominant color (red, green, blue)
    // against dark regions containing small non-zero noise in secondary channels.
    for (int dominantChannel = 0; dominantChannel < 3; ++dominantChannel) {
      QImage image(kWidth, kHeight, QImage::Format_ARGB32);

      for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
          if (x < kWidth / 2) {
            const int noise = 5 + (x + y) % 14;
            image.setPixel(x, y, qRgba(noise, noise, noise, kOpaque));
          } else {
            const int dominantVal = 200 + (x % 21);
            const int r = (dominantChannel == 0) ? dominantVal : 0;
            const int g = (dominantChannel == 1) ? dominantVal : 0;
            const int b = (dominantChannel == 2) ? dominantVal : 0;
            image.setPixel(x, y, qRgba(r, g, b, kOpaque));
          }
        }
      }

      const QImage result = ImageLib::applyColorAdjustments(
          std::make_shared<const QImage>(image), adj);
      QCOMPARE(result.size(), image.size());

      // Dark region: subordinate channels must remain bounded noise floor (<= 30),
      // preventing blowout into complementary color casts (cyan, magenta, yellow).
      for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth / 2; ++x) {
          const QRgb pixel = result.pixel(x, y);
          if (dominantChannel != 0)
            QVERIFY2(qRed(pixel) <= 30, "Red channel blown up in dark area");
          if (dominantChannel != 1)
            QVERIFY2(qGreen(pixel) <= 30, "Green channel blown up in dark area");
          if (dominantChannel != 2)
            QVERIFY2(qBlue(pixel) <= 30, "Blue channel blown up in dark area");
        }
      }

      // Saturated region: dominant channel remains strong, subordinate channels near zero.
      for (int y = 0; y < kHeight; ++y) {
        for (int x = kWidth / 2; x < kWidth; ++x) {
          const QRgb pixel = result.pixel(x, y);
          const int dom = (dominantChannel == 0) ? qRed(pixel)
                        : (dominantChannel == 1) ? qGreen(pixel) : qBlue(pixel);
          const int sub1 = (dominantChannel == 0) ? qGreen(pixel) : qRed(pixel);
          const int sub2 = (dominantChannel == 2) ? qGreen(pixel) : qBlue(pixel);
          QVERIFY(dom >= 190);
          QVERIFY(sub1 <= 5);
          QVERIFY(sub2 <= 5);
        }
      }
    }
  }

  void smartEnhanceUsesProvidedWhiteBalanceFactors() {
    constexpr int kWidth = 64;
    constexpr int kHeight = 8;
    constexpr int kFirstLevel = 40;
    constexpr int kLevelStep = 2;
    // Low-contrast ramp: the measured stretch factors are clearly not neutral.
    QImage source(kWidth, kHeight, QImage::Format_ARGB32);
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x) {
        const int level = kFirstLevel + x * kLevelStep;
        source.setPixel(x, y, qRgba(level, level, level, kOpaque));
      }
    ColorAdjustments adj;
    adj.smartEnhance = 1.0f;
    const auto sourcePtr = std::make_shared<const QImage>(source);

    const WhiteBalanceFactors measured = calculateWhiteBalanceFactors(&source);
    QVERIFY(measured.scale[0] > 1.5f);

    const QImage implicitResult = ImageLib::applyColorAdjustmentsForBatch(sourcePtr, adj);
    const QImage explicitResult =
        ImageLib::applyColorAdjustmentsForBatch(sourcePtr, adj, &measured);
    const WhiteBalanceFactors neutral;
    const QImage neutralResult =
        ImageLib::applyColorAdjustmentsForBatch(sourcePtr, adj, &neutral);

    // Passing the factors the function would measure itself changes nothing...
    QCOMPARE(explicitResult, implicitResult);
    // ...while other factors are really used.
    QVERIFY(neutralResult != implicitResult);

    // The factors of the full-size image can be reused on a downscaled copy.
    const QImage small = source.scaled(kWidth / 2, kHeight / 2);
    const QImage smallResult = ImageLib::applyColorAdjustmentsForBatch(
        std::make_shared<const QImage>(small), adj, &measured);
    QCOMPARE(smallResult.size(), small.size());
    QVERIFY(qRed(smallResult.pixel(0, 0)) < qRed(small.pixel(0, 0)));
  }

  void whiteBalanceSamplesGiveTheFactorsOfTheImage() {
    // Large enough to be sampled down in both directions; low-contrast ramps
    // give each channel its own, clearly not neutral stretch.
    constexpr int kWidth = 1000;
    constexpr int kHeight = 700;
    constexpr int kRedBase = 16000;
    constexpr int kRedStep = 24;
    constexpr int kGreenBase = 20000;
    constexpr int kGreenStep = 40;
    constexpr int kBlueBase = 24000;
    constexpr int kBlueStep = 12;
    constexpr quint16 kOpaque16 = 0xffff;
    QImage source(kWidth, kHeight, QImage::Format_RGBA64);
    for (int y = 0; y < kHeight; ++y) {
      auto *line = reinterpret_cast<QRgba64 *>(source.scanLine(y));
      for (int x = 0; x < kWidth; ++x) {
        line[x] = QRgba64::fromRgba64(
            static_cast<quint16>(kRedBase + x * kRedStep),
            static_cast<quint16>(kGreenBase + y * kGreenStep),
            static_cast<quint16>(kBlueBase + (x + y) * kBlueStep), kOpaque16);
      }
    }
    const QColorSpace pq(QColorSpace::Primaries::Bt2020,
                         QColorSpace::TransferFunction::St2084);
    source.setColorSpace(pq);
    source.setText(u"HDR_IsHDR"_s, u"true"_s);

    const QImage samples = whiteBalanceSamples(source);
    QVERIFY(samples.width() < kWidth);
    QVERIFY(samples.height() < kHeight);
    QCOMPARE(samples.format(), source.format());
    QCOMPARE(samples.colorSpace(), pq);
    QCOMPARE(samples.text(u"HDR_IsHDR"_s), u"true"_s);

    const WhiteBalanceFactors expected = calculateWhiteBalanceFactors(&source);
    const WhiteBalanceFactors measured = calculateWhiteBalanceFactors(&samples);
    QVERIFY(expected.scale[0] > 1.0f);
    for (int channel = 0; channel < 3; ++channel) {
      QCOMPARE(measured.scale[channel], expected.scale[channel]);
      QCOMPARE(measured.bias[channel], expected.bias[channel]);
    }
  }

  void scaledEnforcesResolutionLimitModes() {
    const auto source = std::make_shared<const QImage>(flatImage(QSize(1, 1)));
    const ResolutionLimits standardLimits = ImageLib::limitsFor(ResolutionLimitMode::Standard);
    const ResolutionLimits upscaylLimits = ImageLib::limitsFor(ResolutionLimitMode::Upscayl);

    // Thin 1-px-high targets test the side limits without allocating gigabytes.
    QCOMPARE(ImageLib::scaled(source, QSize(standardLimits.maximumSide, 1), QI_FILTER_NEAREST)
                 .size(),
             QSize(standardLimits.maximumSide, 1));
    QVERIFY(ImageLib::scaled(source, QSize(standardLimits.maximumSide + 1, 1), QI_FILTER_NEAREST)
                .isNull());
    // Pixel-count limit is checked before allocating the destination image.
    QVERIFY(ImageLib::scaled(source, QSize(10001, 10000), QI_FILTER_NEAREST).isNull());

    QCOMPARE(ImageLib::scaled(source, QSize(upscaylLimits.maximumSide, 1), QI_FILTER_NEAREST,
                              ResolutionLimitMode::Upscayl)
                 .size(),
             QSize(upscaylLimits.maximumSide, 1));
    QVERIFY(ImageLib::scaled(source, QSize(upscaylLimits.maximumSide + 1, 1), QI_FILTER_NEAREST,
                             ResolutionLimitMode::Upscayl)
                .isNull());

    QVERIFY(ImageLib::scaledForBatch(source, QSize(standardLimits.maximumSide + 1, 1),
                                     QI_FILTER_NEAREST)
                .isNull());
    QCOMPARE(ImageLib::scaledForBatch(source, QSize(upscaylLimits.maximumSide, 1),
                                      QI_FILTER_NEAREST, ResolutionLimitMode::Upscayl)
                 .size(),
             QSize(upscaylLimits.maximumSide, 1));
  }

  void mks2021SrgbRoundTripAllLevels() {
    // One row per sRGB byte level 0..255, flat horizontally, upscaled 2x:
    // exercises srgbToLinearLut() and linearToSrgb8() across the full range,
    // including the dark linear segment and piecewise boundary.
    QImage source(8, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
      for (int x = 0; x < 8; ++x)
        source.setPixel(x, y, qRgb(y, 255 - y, y));
    }
    const QImage result = scaledWith(Scaler::Mks2021, source, QSize(17, 256));
    QCOMPARE(result.size(), QSize(17, 256));
    for (int y = 0; y < 256; ++y) {
      for (int x = 0; x < 17; ++x) {
        const QRgb px = result.pixel(x, y);
        QCOMPARE(qRed(px), y);
        QCOMPARE(qGreen(px), 255 - y);
        QCOMPARE(qBlue(px), y);
      }
    }
  }

  void mks2021PreservesLinearEnergy() {
    constexpr int kSize = 64;
    auto toLinear = [](int u8) {
      const double x = static_cast<double>(u8) / 255.0;
      return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
    };
    auto meanLinear = [&](const QImage &img) {
      double sum = 0.0;
      const double count = static_cast<double>(img.width()) * img.height();
      for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
          const QRgb px = img.pixel(x, y);
          sum += (toLinear(qRed(px)) + toLinear(qGreen(px)) + toLinear(qBlue(px))) / 3.0;
        }
      }
      return sum / count;
    };

    // High-contrast 1px checkerboard (0 and 255): linear mean is exactly 0.5.
    QImage checker(kSize, kSize, QImage::Format_RGB32);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const int v = ((x + y) & 1) ? 255 : 0;
        checker.setPixel(x, y, qRgb(v, v, v));
      }
    }
    const double srcMean = meanLinear(checker);
    QVERIFY(std::abs(srcMean - 0.5) < 1e-6);

    const QImage down = scaledWith(Scaler::Mks2021, checker, QSize(kSize / 2, kSize / 2));
    const QImage roundTrip = scaledWith(Scaler::Mks2021, down, QSize(kSize, kSize));
    QVERIFY(std::abs(meanLinear(down) - srcMean) < 0.01);
    QVERIFY(std::abs(meanLinear(roundTrip) - srcMean) < 0.015);
  }

  void mks2021IsTransposeSymmetric() {
    constexpr int kW = 37;
    constexpr int kH = 29;
    constexpr QSize kTarget(61, 19);
    // Sharp stripes and isolated impulses trigger strong negative/positive
    // kernel overshoot between the horizontal and vertical passes.
    QImage source(kW, kH, QImage::Format_RGB32);
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < kW; ++x) {
        const int r = ((x % 3 == 0) || (y % 5 == 0)) ? 255 : 0;
        const int g = ((x + y) % 4 == 0) ? 255 : 16;
        const int b = ((x * 2 + y) % 7 < 2) ? 240 : 0;
        source.setPixel(x, y, qRgb(r, g, b));
      }
    }
    QImage transposed(kH, kW, QImage::Format_RGB32);
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x < kW; ++x)
        transposed.setPixel(y, x, source.pixel(x, y));

    const QImage scaledA = scaledWith(Scaler::Mks2021, source, kTarget);
    const QImage scaledB =
        scaledWith(Scaler::Mks2021, transposed, QSize(kTarget.height(), kTarget.width()));
    int maxDiff = 0;
    for (int y = 0; y < kTarget.height(); ++y) {
      for (int x = 0; x < kTarget.width(); ++x) {
        const QRgb a = scaledA.pixel(x, y);
        const QRgb b = scaledB.pixel(y, x);
        maxDiff = std::max(maxDiff, std::abs(qRed(a) - qRed(b)));
        maxDiff = std::max(maxDiff, std::abs(qGreen(a) - qGreen(b)));
        maxDiff = std::max(maxDiff, std::abs(qBlue(a) - qBlue(b)));
      }
    }
    QVERIFY2(maxDiff <= 1, qPrintable(u"transpose max diff = %1"_s.arg(maxDiff)));
  }

  void mks2021PreservesAlphaAndRejectsGarbageRgb() {
    constexpr int kW = 32;
    constexpr int kH = 32;
    // 1. Hard opaque cutout over transparent black vs transparent white.
    QImage overBlack(kW, kH, QImage::Format_ARGB32);
    QImage overWhite(kW, kH, QImage::Format_ARGB32);
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < kW; ++x) {
        const bool inside = x >= 10 && x < 22 && y >= 10 && y < 22;
        overBlack.setPixel(x, y, inside ? qRgba(255, 40, 20, 255) : qRgba(0, 0, 0, 0));
        overWhite.setPixel(x, y, inside ? qRgba(255, 40, 20, 255) : qRgba(255, 255, 255, 0));
      }
    }
    const QImage outBlack =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(overBlack), QSize(64, 64));
    const QImage outWhite =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(overWhite), QSize(64, 64));
    QCOMPARE(outBlack.format(), QImage::Format_ARGB32);
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        QCOMPARE(outBlack.pixel(x, y), outWhite.pixel(x, y));
        if (qAlpha(outBlack.pixel(x, y)) == 0)
          QCOMPARE(outBlack.pixel(x, y), qRgba(0, 0, 0, 0));
      }
    }

    // 2. Translucent colored gradient: straight vs premultiplied input agree.
    QImage straight(64, 16, QImage::Format_ARGB32);
    for (int y = 0; y < 16; ++y) {
      for (int x = 0; x < 64; ++x) {
        const int a = (x * 255) / 63;
        const int r = (y < 8) ? 255 : 20;
        const int g = (y < 8) ? 80 : 220;
        const int b = (y < 8) ? 20 : 255;
        straight.setPixel(x, y, qRgba(r, g, b, a));
      }
    }
    const QImage premul = straight.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage outStraight =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(straight), QSize(128, 32));
    const QImage outPremul =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(premul), QSize(128, 32));
    int maxDiffHighAlpha = 0;
    int maxDiffLowAlpha = 0;
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 128; ++x) {
        const QRgb s = outStraight.pixel(x, y);
        const QRgb p = outPremul.pixel(x, y);
        // 8-bit premultiplication quantizes straight RGB by up to +-0.5 * 255 / a.
        // Check tight agreement at high alpha and bounded error at mid-low alpha.
        const int rgbDiff = std::max({std::abs(qRed(s) - qRed(p)),
                                      std::abs(qGreen(s) - qGreen(p)),
                                      std::abs(qBlue(s) - qBlue(p))});
        if (qAlpha(s) >= 128)
          maxDiffHighAlpha = std::max(maxDiffHighAlpha, rgbDiff);
        else if (qAlpha(s) >= 32)
          maxDiffLowAlpha = std::max(maxDiffLowAlpha, rgbDiff);
        maxDiffHighAlpha = std::max(maxDiffHighAlpha, std::abs(qAlpha(s) - qAlpha(p)));
      }
    }
    QVERIFY2(maxDiffHighAlpha <= 2,
             qPrintable(u"premul vs straight high-alpha max diff = %1"_s.arg(maxDiffHighAlpha)));
    QVERIFY2(maxDiffLowAlpha <= 6,
             qPrintable(u"premul vs straight low-alpha max diff = %1"_s.arg(maxDiffLowAlpha)));
  }

  void mks2021PreservesColorSpaceAndLinearTransfer() {
    const QColorSpace p3(QColorSpace::DisplayP3);
    const QColorSpace linear(QColorSpace::SRgbLinear);

    QImage checkerP3(32, 32, QImage::Format_RGB32);
    checkerP3.setColorSpace(p3);
    QImage checkerLin(32, 32, QImage::Format_RGB32);
    checkerLin.setColorSpace(linear);
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 32; ++x) {
        const int v = ((x + y) & 1) ? 255 : 0;
        checkerP3.setPixel(x, y, qRgb(v, v, v));
        checkerLin.setPixel(x, y, qRgb(v, v, v));
      }
    }

    // 1:1 preserves color space.
    const QImage sameP3 =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(checkerP3), QSize(32, 32));
    QCOMPARE(sameP3.colorSpace(), p3);

    // P3 uses sRGB TRC (0.5 linear average -> ~188 in sRGB/P3).
    const QImage downP3 =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(checkerP3), QSize(16, 16));
    QCOMPARE(downP3.colorSpace(), p3);
    const int centerP3 = qRed(downP3.pixel(8, 8));
    QVERIFY2(centerP3 >= 180 && centerP3 <= 196,
             qPrintable(u"P3 linear midpoint = %1"_s.arg(centerP3)));

    // Linear transfer skips sRGB EOTF/OETF (0.5 linear average -> ~128).
    const QImage downLin =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(checkerLin), QSize(16, 16));
    QCOMPARE(downLin.colorSpace(), linear);
    const int centerLin = qRed(downLin.pixel(8, 8));
    QVERIFY2(centerLin >= 122 && centerLin <= 134,
             qPrintable(u"Linear midpoint = %1"_s.arg(centerLin)));
  }

  void mks2021FlatCutoutHasNoBrightHalo() {
    constexpr int kSize = 32;
    constexpr int kLevel = 128;
    constexpr int kTolerance = 2;
    QImage cutout(kSize, kSize, QImage::Format_ARGB32);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const bool inside = x >= 10 && x < 22 && y >= 10 && y < 22;
        cutout.setPixel(x, y,
                        inside ? qRgba(kLevel, kLevel, kLevel, kOpaque)
                               : qRgba(0, 0, 0, 0));
      }
    }
    const QImage upscaled =
        ImageLib::scaled_MKS2021(std::make_shared<const QImage>(cutout),
                                 QSize(kSize * 2, kSize * 2));
    QCOMPARE(upscaled.format(), QImage::Format_ARGB32);
    for (int y = 0; y < upscaled.height(); ++y) {
      for (int x = 0; x < upscaled.width(); ++x) {
        const QRgb px = upscaled.pixel(x, y);
        if (qAlpha(px) < 16)
          continue;
        QVERIFY2(std::abs(qRed(px) - kLevel) <= kTolerance &&
                     std::abs(qGreen(px) - kLevel) <= kTolerance &&
                     std::abs(qBlue(px) - kLevel) <= kTolerance,
                 qPrintable(u"halo at (%1, %2): rgba=(%3,%4,%5,%6)"_s
                                .arg(x)
                                .arg(y)
                                .arg(qRed(px))
                                .arg(qGreen(px))
                                .arg(qBlue(px))
                                .arg(qAlpha(px))));
      }
    }
  }

  void mks2021ComplementaryCheckerboardsPreserveLinearColor() {
    constexpr int kSize = 64;
    constexpr int kExpectedMid = 188;
    constexpr int kCenterTol = 3;
    constexpr double kMeanTol = 0.015;
    auto toLin = [](int u8) {
      const double x = static_cast<double>(u8) / 255.0;
      return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
    };
    auto meanLin = [&](const QImage &img) {
      double r = 0.0, g = 0.0, b = 0.0;
      const double n = static_cast<double>(img.width()) * img.height();
      for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
          const QRgb px = img.pixel(x, y);
          r += toLin(qRed(px));
          g += toLin(qGreen(px));
          b += toLin(qBlue(px));
        }
      }
      return std::array<double, 3>{r / n, g / n, b / n};
    };

    // 1. Red / Green -> bright yellow ~(188, 188, 0).
    QImage rg(kSize, kSize, QImage::Format_RGB32);
    // 2. Blue / Yellow -> neutral light gray ~(188, 188, 188).
    QImage by(kSize, kSize, QImage::Format_RGB32);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const bool odd = ((x + y) & 1) != 0;
        rg.setPixel(x, y, odd ? qRgb(255, 0, 0) : qRgb(0, 255, 0));
        by.setPixel(x, y, odd ? qRgb(0, 0, 255) : qRgb(255, 255, 0));
      }
    }

    const QImage rgDown = scaledWith(Scaler::Mks2021, rg, QSize(kSize / 2, kSize / 2));
    const QImage rgRt = scaledWith(Scaler::Mks2021, rgDown, QSize(kSize, kSize));
    const QRgb rgCenter = rgDown.pixel(kSize / 4, kSize / 4);
    QVERIFY2(std::abs(qRed(rgCenter) - kExpectedMid) <= kCenterTol &&
                 std::abs(qGreen(rgCenter) - kExpectedMid) <= kCenterTol &&
                 qBlue(rgCenter) <= kCenterTol,
             qPrintable(u"RG center=(%1,%2,%3)"_s.arg(qRed(rgCenter)).arg(qGreen(rgCenter)).arg(qBlue(rgCenter))));
    for (const QImage &img : {rgDown, rgRt}) {
      const auto m = meanLin(img);
      QVERIFY2(std::abs(m[0] - 0.5) <= kMeanTol && std::abs(m[1] - 0.5) <= kMeanTol && m[2] <= kMeanTol,
               qPrintable(u"RG meanLin=(%1,%2,%3)"_s.arg(m[0]).arg(m[1]).arg(m[2])));
    }

    const QImage byDown = scaledWith(Scaler::Mks2021, by, QSize(kSize / 2, kSize / 2));
    const QImage byRt = scaledWith(Scaler::Mks2021, byDown, QSize(kSize, kSize));
    const QRgb byCenter = byDown.pixel(kSize / 4, kSize / 4);
    QVERIFY2(std::abs(qRed(byCenter) - kExpectedMid) <= kCenterTol &&
                 std::abs(qGreen(byCenter) - kExpectedMid) <= kCenterTol &&
                 std::abs(qBlue(byCenter) - kExpectedMid) <= kCenterTol &&
                 std::abs(qRed(byCenter) - qGreen(byCenter)) <= 2 &&
                 std::abs(qGreen(byCenter) - qBlue(byCenter)) <= 2,
             qPrintable(u"BY center=(%1,%2,%3)"_s.arg(qRed(byCenter)).arg(qGreen(byCenter)).arg(qBlue(byCenter))));
    for (const QImage &img : {byDown, byRt}) {
      const auto m = meanLin(img);
      QVERIFY2(std::abs(m[0] - 0.5) <= kMeanTol && std::abs(m[1] - 0.5) <= kMeanTol &&
                   std::abs(m[2] - 0.5) <= kMeanTol,
               qPrintable(u"BY meanLin=(%1,%2,%3)"_s.arg(m[0]).arg(m[1]).arg(m[2])));
    }
  }

  void mks2021DarkGradientsAreMonotonicAndMatchReference() {
    auto magic3 = [](double x) {
      if (x <= -1.5 || x >= 1.5)
        return 0.0;
      const double x2 = x * x;
      if (x <= -0.5)
        return 0.5 * x2 + 1.5 * x + 9.0 / 8.0;
      if (x <= 0.5)
        return -x2 + 0.75;
      return 0.5 * x2 - 1.5 * x + 9.0 / 8.0;
    };
    auto mksK = [&](double x) {
      if (x <= -4.5 || x >= 4.5)
        return 0.0;
      return (17.0 / 12.0) * magic3(x) +
             (-35.0 / 144.0) * (magic3(x - 1.0) + magic3(x + 1.0)) +
             (1.0 / 24.0) * (magic3(x - 2.0) + magic3(x + 2.0)) +
             (-1.0 / 144.0) * (magic3(x - 3.0) + magic3(x + 3.0));
    };
    auto toLin = [](double x) {
      return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
    };
    auto toSrgb = [](double y) {
      const double c = std::clamp(y, 0.0, 1.0);
      return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
    };
    auto refScale1D = [&](const QImage &src, int dstW, bool combinedUpscale) {
      constexpr int kSharpRadius = 3;
      constexpr std::array<double, 2 * kSharpRadius + 1> kSharpCoeffs = {
          -1.0 / 144.0, 1.0 / 24.0, -35.0 / 144.0, 17.0 / 12.0,
          -35.0 / 144.0, 1.0 / 24.0, -1.0 / 144.0};
      const int srcW = src.width();
      const int h = src.height();
      const double scale = double(srcW) / double(dstW);
      const bool useCombined = combinedUpscale && dstW > srcW;
      const double fScale = useCombined ? 1.0 : std::max(scale, 1.0);
      const double support =
          useCombined ? (1.5 + double(kSharpRadius) * scale) : (4.5 * fScale);
      QImage out(dstW, h, QImage::Format_RGB32);
      for (int o = 0; o < dstW; ++o) {
        const double u = (o + 0.5) * scale - 0.5;
        const int left = int(std::floor(u - support));
        const int right = std::max(left, int(std::ceil(u + support)));
        std::array<double, 2 * kSharpRadius + 1> shifted{};
        if (useCombined) {
          for (int s = -kSharpRadius; s <= kSharpRadius; ++s) {
            const int clamped = std::clamp(o + s, 0, dstW - 1);
            shifted[std::size_t(s + kSharpRadius)] = (clamped + 0.5) * scale - 0.5;
          }
        }
        std::vector<double> w;
        double sum = 0.0;
        for (int i = left; i <= right; ++i) {
          double wt = 0.0;
          if (useCombined) {
            for (int s = -kSharpRadius; s <= kSharpRadius; ++s) {
              const std::size_t idx = std::size_t(s + kSharpRadius);
              wt += kSharpCoeffs[idx] * magic3(shifted[idx] - i);
            }
          } else {
            wt = mksK((u - i) / fScale) / fScale;
          }
          w.push_back(wt);
          sum += wt;
        }
        for (double &wt : w)
          wt /= sum;
        for (int y = 0; y < h; ++y) {
          double r = 0.0, g = 0.0, b = 0.0;
          for (std::size_t t = 0; t < w.size(); ++t) {
            const QRgb px = src.pixel(std::clamp(left + int(t), 0, srcW - 1), y);
            r += toLin(qRed(px) / 255.0) * w[t];
            g += toLin(qGreen(px) / 255.0) * w[t];
            b += toLin(qBlue(px) / 255.0) * w[t];
          }
          out.setPixel(o, y, qRgb(int(std::lround(toSrgb(r) * 255.0)),
                                  int(std::lround(toSrgb(g) * 255.0)),
                                  int(std::lround(toSrgb(b) * 255.0))));
        }
      }
      return out;
    };

    constexpr int kW = 64;
    constexpr int kH = 8;
    QImage gray(kW, kH, QImage::Format_RGB32);
    QImage colored(kW, kH, QImage::Format_RGB32);
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < kW; ++x) {
        const int v = (x * 32) / (kW - 1);
        const int g = (x * 16) / (kW - 1);
        const int b = 4 + (x * 28) / (kW - 1);
        gray.setPixel(x, y, qRgb(v, v, v));
        colored.setPixel(x, y, qRgb(v, g, b));
      }
    }

    for (const Scaler scaler : {Scaler::Mks2021, Scaler::Mks2021_26}) {
      const bool combined = scaler == Scaler::Mks2021_26;
      for (const int dstW : {kW * 2, kW / 2}) {
        for (const QImage &src : {gray, colored}) {
          const QImage actual = scaledWith(scaler, src, QSize(dstW, kH));
          const QImage expected = refScale1D(src, dstW, combined);
          int maxDiff = 0;
          for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < dstW; ++x) {
              const QRgb a = actual.pixel(x, y);
              const QRgb e = expected.pixel(x, y);
              maxDiff = std::max({maxDiff, std::abs(qRed(a) - qRed(e)),
                                  std::abs(qGreen(a) - qGreen(e)),
                                  std::abs(qBlue(a) - qBlue(e))});
              if (x > 0 && y == kH / 2) {
                const QRgb prev = actual.pixel(x - 1, y);
                QVERIFY(qRed(a) >= qRed(prev));
                QVERIFY(qGreen(a) >= qGreen(prev));
                QVERIFY(qBlue(a) >= qBlue(prev));
              }
            }
          }
          // Verify dark ramp did not collapse to 0 across the shadow range.
          const QRgb mid = actual.pixel(dstW / 2, kH / 2);
          QVERIFY(qRed(mid) >= 12 && qRed(mid) <= 20);
          QVERIFY2(maxDiff <= 1,
                   qPrintable(u"dark gradient maxDiff=%1 dstW=%2 combined=%3"_s
                                  .arg(maxDiff)
                                  .arg(dstW)
                                  .arg(combined)));
        }
      }
    }
  }
};

int runImageLibTests(int argc, char **argv) {
  ImageLibTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_imagelib.moc"
