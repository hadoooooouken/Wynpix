#version 440

// One axis of the Magic Kernel Sharp 2021 resampling, the GPU port of
// ImageLib::scaled_MKS2021() in utils/imagelib.cpp. ImageRenderer runs a
// horizontal pass into an intermediate texture and a vertical pass from it.
// Alpha is premultiplied, as in the CPU version.
//
// The taps of every destination index are built on the CPU exactly like
// buildMksAxisTaps() (Mks2021Axis::weights()) and uploaded as a weight table:
// evaluating the kernel per tap in the shader made the pass ALU-bound and
// many times slower than its memory traffic.

layout(location = 0) in vec2 dstPos;

layout(location = 0) out vec4 fragColor;

// Mirrored by ResampleUniforms in gui/quick/render/rhipassuniforms.h;
// identical in resample.vert.
layout(std140, binding = 0) uniform ResampleParams {
    mat4 mvp;
    vec2 dstSize;
    // kAxisHorizontal or kAxisVertical.
    int axis;
    // Taps are clamped to source texels [clampMin, clampMax] along the axis:
    // the image edge, or the edge of a tile's texture.
    int clampMin;
    int clampMax;
    // Source texel = destination index + crossOffset across the axis.
    int crossOffset;
    // Non-zero for the pass that produces the displayed texture.
    int finalPass;
    // Rows of weight data per destination index (the most taps of any).
    int tapCount;
    // kTransferSrgb or kTransferLinear.
    int transferMode;
};

layout(binding = 1) uniform sampler2D srcTexture;
// Column d holds destination index d: row 0 the first source texel of its
// taps (relative to srcTexture), rows 1..tapCount the normalized weights,
// zero past the index's own taps.
layout(binding = 2) uniform sampler2D weightTable;

const int kAxisHorizontal = 0;
const int kFirstTapRow = 0;
const int kFirstWeightRow = 1;
const int kTransferSrgb = 0;
const int kTransferLinear = 1;
const float kMinAlpha = 1e-6;

// IEC 61966-2-1 piecewise sRGB EOTF / OETF constants.
const float kSrgbDecodeBreak = 0.04045;
const float kSrgbDecodeSlope = 1.0 / 12.92;
const float kSrgbEncodeBreak = 0.0031308;
const float kSrgbEncodeSlope = 12.92;
const float kSrgbScale = 1.055;
const float kSrgbOffset = 0.055;
const float kSrgbGamma = 2.4;
const float kSrgbInverseGamma = 1.0 / 2.4;

vec3 srgbDecode(vec3 encoded)
{
    vec3 x = clamp(encoded, 0.0, 1.0);
    vec3 low = x * kSrgbDecodeSlope;
    vec3 high = pow((x + kSrgbOffset) / kSrgbScale, vec3(kSrgbGamma));
    return mix(high, low, lessThanEqual(x, vec3(kSrgbDecodeBreak)));
}

vec3 srgbEncode(vec3 linear)
{
    vec3 x = clamp(linear, 0.0, 1.0);
    vec3 low = x * kSrgbEncodeSlope;
    // Keep pow() base away from zero so strict backends never produce NaN.
    vec3 high = kSrgbScale * pow(max(x, vec3(kSrgbEncodeBreak)), vec3(kSrgbInverseGamma)) - kSrgbOffset;
    return mix(high, low, lessThanEqual(x, vec3(kSrgbEncodeBreak)));
}

void main()
{
    ivec2 index = ivec2(floor(dstPos));
    bool horizontal = axis == kAxisHorizontal;
    int along = horizontal ? index.x : index.y;
    int across = (horizontal ? index.y : index.x) + crossOffset;

    int first = int(texelFetch(weightTable, ivec2(along, kFirstTapRow), 0).r);
    vec4 accum = vec4(0.0);
    bool decodeInput = (finalPass == 0);
    for (int t = 0; t < tapCount; ++t) {
        float w = texelFetch(weightTable, ivec2(along, kFirstWeightRow + t), 0).r;
        int tap = clamp(first + t, clampMin, clampMax);
        ivec2 texel = horizontal ? ivec2(tap, across) : ivec2(across, tap);
        vec4 s = texelFetch(srcTexture, texel, 0);
        if (decodeInput) {
            float a = clamp(s.a, 0.0, 1.0);
            if (transferMode == kTransferSrgb) {
                // Tile textures store premultiplied sRGB: un-premultiply in
                // sRGB first, decode only RGB to linear, then premultiply in
                // linear light.
                vec3 straight = (a > 0.0) ? clamp(s.rgb, 0.0, a) / a : vec3(0.0);
                s = vec4(srgbDecode(straight) * a, a);
            } else {
                vec3 linearRgb = (a > 0.0) ? s.rgb : vec3(0.0);
                s = vec4(linearRgb, a);
            }
        }
        accum += s * w;
    }

    if (finalPass == 0) {
        // Leave the RGBA16F intermediate pass unclamped so negative lobes and
        // overshoot survive between horizontal and vertical passes.
        fragColor = accum;
        return;
    }

    float rawA = accum.a;
    if (!(rawA > kMinAlpha)) {
        fragColor = vec4(0.0);
        return;
    }
    // Divide by the unclamped alpha so positive kernel overshoot (rawA > 1.0)
    // cancels out identically between RGB and alpha on flat opaque cutouts.
    vec3 straightLinear = accum.rgb / rawA;
    float a = min(rawA, 1.0);
    vec3 encodedRgb = (transferMode == kTransferSrgb)
        ? srgbEncode(clamp(straightLinear, 0.0, 1.0))
        : max(straightLinear, vec3(0.0));
    fragColor = vec4(encodedRgb * a, a);
}
