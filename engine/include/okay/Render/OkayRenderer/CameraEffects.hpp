#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's camera effects, the CPU form of their maths (docs/rendering/okay_renderer.md, "Camera effects"). The
// passes (PostPasses.cpp; exposure.okayshader, bloom.okayshader, bokeh.okayshader, motionblur.okayshader, finish.okayshader)
// compute the same on the GPU; the tests compare the two. Written by us from these sources, in our own words:
//
//  * Automatic exposure: a histogram of the frame's log2 luminance (kBins bins between kMinLog2 and kMaxLog2); the mean
//    of the pixels between the kLowShare and kHighShare fractions of the sorted histogram (so a few very dark or very
//    bright pixels do not swing it); the exposure that maps that mean to middle grey, by the saturation-based
//    exposure of ISO 12232 as used by Lagarde and de Rousiers, "Moving Frostbite to Physically Based Rendering" (2014):
//    EV100 = log2(L x 100 / 12.5) and exposure = 1 / (1.2 x 2^EV100) = 1 / (9.6 L), times 2^compensation. Eye
//    adaptation: the adapted luminance moves toward the measured one by 1 - exp(-dt x speed) each frame, in log2 space
//    (the exponential decay of Pattanaik et al., "Time-Dependent Visual Adaptation for Fast Realistic Image Display",
//    SIGGRAPH 2000); light-to-dark adapts more slowly than dark-to-light (kDarkSlowdown).
//  * Bloom: the frame halved kBloomLevels times; each halving reads 13 bilinear taps (a 4 x 4 box in the middle and four
//    3 x 3 boxes at the corners, weights 0.5 and 0.125 x 4), the first one weighing each of its 13 reads by
//    1 / (1 + luma) (so one very bright pixel cannot make a flickering blob: no fireflies); then back up, each
//    level a 3 x 3 tent of the smaller one added to its own. The result replaces strength of the frame:
//    out = mix(frame, bloom, strength), so light is moved, not added. After Jimenez, "Next Generation Post Processing in
//    Call of Duty: Advanced Warfare" (SIGGRAPH 2014 course), and Karis, "Real Time Rendering of Physically Based
//    Optics" (2013) for the luma-weighted average.
//  * Colour grading through a 3D lookup table: the Adobe / Resolve ".cube" text format (LUT_3D_SIZE, DOMAIN_MIN,
//    DOMAIN_MAX, then N^3 rows of "r g b" with red changing fastest), or a picture N^2 wide and N tall (N slices side by
//    side, blue choosing the slice); read with trilinear filtering (two bilinear reads in neighbouring slices, mixed).
//  * Depth of field: DofMath.hpp's thin-lens circle of confusion (ThinLensCoc).
//  * Motion blur: kMotionTaps reads along the pixel's own motion (TAA's motion picture), centred on the pixel, the
//    motion scaled by the shutter (0.5: half the frame time, a 180 degree shutter), longest kMotionMaxPixels.
//  * Film grain: per-pixel, per-frame interleaved gradient noise (GrainNoise) turned into noise of mean 0, scaled by the strength
//    and by sqrt(luma x (1 - luma)) x 2 so it shows most in the mid-tones.
//  * Lens flare (round 9; flare.okayshader): ghosts are copies of the bright parts magnified by kFlareGhostMag(k) about the
//    picture's centre (the lens's axis); the sun's star where the sun is in front of the camera (SunInPicture: the
//    direction projected by the view-projection with w = 0, a point infinitely far), its strength fading out as it
//    leaves the picture (FlareEdgeFade), its visibility the share of points on its disc the depth picture shows as sky
//    (SunVisibility, the same 16-point golden-angle spiral as the pass). Written from the physics of reflections
//    between lens surfaces and diffraction at the aperture, our own formulation.
// ---------------------------------------------------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace okay {
namespace okr {
namespace camfx {

// ---- automatic exposure ----
constexpr int kBins = 64;
constexpr float kMinLog2 = -12.0f, kMaxLog2 = 8.0f;     ///< luminance 1/4096 .. 256 (scene-linear)
constexpr float kLowShare = 0.5f, kHighShare = 0.95f;   ///< the middle of the histogram the mean is taken over
constexpr float kDarkSlowdown = 0.5f;                   ///< going darker adapts at half the speed
constexpr int kTilesX = 16, kTilesY = 16;               ///< the GPU's histogram tiles (MODE 0: one invocation per tile and bin)
constexpr int kTileSamples = 8;                         ///< each tile reads 8 x 8 points of the frame

/// Rec. 709 luma weights on linear light.
inline float Luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
/// The bin of a luminance (log2, clamped into the range). Black goes to bin 0.
inline int BinOf(float lum) {
    if (!(lum > 0.0f)) return 0;
    const float t = (std::log2(lum) - kMinLog2) / (kMaxLog2 - kMinLog2);
    return std::min(kBins - 1, std::max(0, (int)std::floor(t * (float)kBins)));
}
/// The log2 luminance at the middle of bin `b`.
inline float BinLog2(int b) { return kMinLog2 + ((float)b + 0.5f) / (float)kBins * (kMaxLog2 - kMinLog2); }
/// The mean log2 luminance of the pixels between kLowShare and kHighShare of the histogram (counts per bin; partial bins
/// count by their share). Returns kMinLog2 for an empty histogram.
inline float HistogramMeanLog2(const float* bins) {
    double total = 0.0;
    for (int b = 0; b < kBins; ++b) total += std::max(0.0f, bins[b]);
    if (total <= 0.0) return kMinLog2;
    const double lo = total * kLowShare, hi = total * kHighShare;
    double below = 0.0, sum = 0.0, weight = 0.0;
    for (int b = 0; b < kBins; ++b) {
        const double c = std::max(0.0f, bins[b]);
        const double a = std::max(below, lo), z = std::min(below + c, hi);   // this bin's part inside [lo, hi]
        if (z > a) { sum += (z - a) * BinLog2(b); weight += z - a; }
        below += c;
    }
    return weight > 0.0 ? (float)(sum / weight) : kMinLog2;
}
/// The exposure that brings average luminance `lum` to middle grey (Lagarde and de Rousiers' 1 / (9.6 L)), times
/// 2^compensation (EV).
inline float ExposureForLuminance(float lum, float compensationEv) {
    return std::pow(2.0f, compensationEv) / (9.6f * std::max(lum, 1e-5f));
}
/// One frame of eye adaptation in log2 space: from `adaptedLog2` toward `measuredLog2` over `dt` seconds at `speed` (1/s).
inline float AdaptLog2(float adaptedLog2, float measuredLog2, float dt, float speed) {
    const float s = measuredLog2 < adaptedLog2 ? speed * kDarkSlowdown : speed;
    return adaptedLog2 + (measuredLog2 - adaptedLog2) * (1.0f - std::exp(-std::max(dt, 0.0f) * std::max(s, 0.0f)));
}

// ---- bloom ----
constexpr int kBloomLevels = 5;   ///< half .. 1/32 size
/// The luma weight of the first halving's boxes (no fireflies).
inline float FireflyWeight(float luma) { return 1.0f / (1.0f + std::max(luma, 0.0f)); }
/// The bloom strength from the scene's bloom intensity: its old default 0.6 gives 0.04 (4 % of the light moved).
inline float BloomStrength(float intensity) { return std::min(1.0f, std::max(0.0f, intensity) * (0.04f / 0.6f)); }

// ---- 3D lookup table ----
struct Lut3D {
    int size = 0;                  ///< N (2..64)
    std::vector<float> rgb;        ///< N^3 x 3, red fastest, then green, then blue
    float domainMin[3] = {0, 0, 0}, domainMax[3] = {1, 1, 1};
    bool Valid() const { return size >= 2 && rgb.size() == (std::size_t)size * size * size * 3; }
    /// The table's colour for `in` (trilinear).
    void Apply(const float in[3], float out[3]) const {
        float t[3]; int i0[3], i1[3]; float f[3];
        for (int k = 0; k < 3; ++k) {
            const float d = domainMax[k] - domainMin[k];
            t[k] = std::min(1.0f, std::max(0.0f, d != 0.0f ? (in[k] - domainMin[k]) / d : 0.0f)) * (float)(size - 1);
            i0[k] = std::min(size - 1, (int)std::floor(t[k]));
            i1[k] = std::min(size - 1, i0[k] + 1);
            f[k] = t[k] - (float)i0[k];
        }
        auto at = [&](int r, int g, int b, int c) { return rgb[(((std::size_t)b * size + g) * size + r) * 3 + c]; };
        for (int c = 0; c < 3; ++c) {
            float v = 0.0f;
            for (int corner = 0; corner < 8; ++corner) {
                const int r = corner & 1 ? i1[0] : i0[0], g = corner & 2 ? i1[1] : i0[1], b = corner & 4 ? i1[2] : i0[2];
                const float w = (corner & 1 ? f[0] : 1.0f - f[0]) * (corner & 2 ? f[1] : 1.0f - f[1]) * (corner & 4 ? f[2] : 1.0f - f[2]);
                v += w * at(r, g, b, c);
            }
            out[c] = v;
        }
    }
};
/// Read the ".cube" text. False (with `error`) when it is not a 3D table this reads.
inline bool ParseCubeLut(const std::string& text, Lut3D& out, std::string* error = nullptr) {
    out = Lut3D{};
    std::istringstream in(text);
    std::string line;
    auto fail = [&](const std::string& why) { if (error) *error = why; out = Lut3D{}; return false; };
    while (std::getline(in, line)) {
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        std::string word;
        if (!(ls >> word)) continue;
        if (word == "TITLE") continue;
        if (word == "LUT_1D_SIZE") return fail("a 1D table (LUT_1D_SIZE): only 3D tables are read");
        if (word == "LUT_3D_SIZE") {
            int n = 0;
            if (!(ls >> n) || n < 2 || n > 64) return fail("LUT_3D_SIZE must be 2..64");
            out.size = n;
            out.rgb.reserve((std::size_t)n * n * n * 3);
            continue;
        }
        if (word == "DOMAIN_MIN" || word == "DOMAIN_MAX") {
            float* d = word == "DOMAIN_MIN" ? out.domainMin : out.domainMax;
            if (!(ls >> d[0] >> d[1] >> d[2])) return fail(word + " needs three numbers");
            continue;
        }
        // A data row: three numbers.
        float v[3];
        std::istringstream row(line);
        if (!(row >> v[0] >> v[1] >> v[2])) return fail("not a keyword or a row of three numbers: " + line);
        if (out.size == 0) return fail("a data row before LUT_3D_SIZE");
        out.rgb.insert(out.rgb.end(), v, v + 3);
    }
    if (!out.Valid()) return fail("expected " + std::to_string(out.size * out.size * out.size) + " rows");
    return true;
}
/// A table from a picture N^2 wide and N tall (rgba bytes, row 0 at the top): slice b at x = b N .. b N + N - 1, red along
/// x, green down the rows.
inline bool LutFromStrip(const std::uint8_t* rgba, int w, int h, Lut3D& out) {
    out = Lut3D{};
    if (!rgba || h < 2 || h > 64 || w != h * h) return false;
    out.size = h;
    out.rgb.resize((std::size_t)h * h * h * 3);
    for (int b = 0; b < h; ++b)
        for (int g = 0; g < h; ++g)
            for (int r = 0; r < h; ++r)
                for (int c = 0; c < 3; ++c)
                    out.rgb[(((std::size_t)b * h + g) * h + r) * 3 + c] = rgba[((std::size_t)g * w + (std::size_t)(b * h + r)) * 4 + c] / 255.0f;
    return true;
}
/// The table as that same strip picture, rgba bytes (what the device samples), domain folded in by the caller's input.
inline std::vector<std::uint8_t> LutStrip(const Lut3D& l) {
    std::vector<std::uint8_t> px;
    if (!l.Valid()) return px;
    const int n = l.size, w = n * n;
    px.resize((std::size_t)w * n * 4);
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) {
                std::uint8_t* p = &px[((std::size_t)g * w + (std::size_t)(b * n + r)) * 4];
                for (int c = 0; c < 3; ++c)
                    p[c] = (std::uint8_t)std::lround(std::min(1.0f, std::max(0.0f, l.rgb[(((std::size_t)b * n + g) * n + r) * 3 + c])) * 255.0f);
                p[3] = 255;
            }
    return px;
}
/// The identity table of size n (every colour to itself).
inline Lut3D IdentityLut(int n) {
    Lut3D l;
    l.size = n;
    l.rgb.resize((std::size_t)n * n * n * 3);
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) {
                float* p = &l.rgb[(((std::size_t)b * n + g) * n + r) * 3];
                p[0] = (float)r / (float)(n - 1); p[1] = (float)g / (float)(n - 1); p[2] = (float)b / (float)(n - 1);
            }
    return l;
}

// ---- motion blur ----
constexpr int kMotionTaps = 12;
constexpr float kMotionMaxPixels = 32.0f;

// ---- film grain ----
/// The grain's noise at pixel (x, y) in frame `frame`, 0..1: interleaved gradient noise (Jimenez, SIGGRAPH 2014 "Next
/// Generation Post Processing in Call of Duty: Advanced Warfare"; lit already uses it for its shadow taps), the pixel moved
/// by 5.588238 pixels a frame so the pattern changes every frame.
inline float GrainNoise(float x, float y, float frame) {
    const float px = x + 5.588238f * frame, py = y + 5.588238f * frame;
    const float d = 0.06711056f * px + 0.00583715f * py;
    const float f = d - std::floor(d);
    const float g = 52.9829189f * f;
    return g - std::floor(g);
}

// ---- lens flare (round 9) ----
constexpr int kFlareGhosts = 5;
constexpr float kFlareHalo = 0.32f;          ///< the halo's radius, picture heights
/// The bright pass's threshold on the frame's linear light (the HDR chain): above a sky's brightest parts (the gradient
/// sky's halo next to the sun is about 2.5), below the sun's disc (about 10) and a lit lamp's bulb.
constexpr float kFlareThresholdHdr = 4.0f;
constexpr float kFlareThresholdLdr = 0.98f;  ///< ... on a frame already in display values (the scene's tone curve off)
constexpr float kFlareSunStar = 0.5f;        ///< the sun's star: its light x this x the strength
/// Ghost k's magnification about the centre (negative: across the centre from the light; flare.okayshader's table).
inline float FlareGhostMag(int k) {
    static const float kMag[kFlareGhosts] = {-0.6f, -1.05f, 0.45f, -1.7f, -2.6f};
    return kMag[std::min(std::max(k, 0), kFlareGhosts - 1)];
}

/// Where the sun is in the picture: `vp` the view-projection (column-major, OpenGL clip space), `toSun` the direction
/// toward the sun, `discRadians` its disc's angular radius. False when it is behind the camera. `u`, `v` the picture
/// point (0..1, v = 0 at the bottom; outside 0..1 off the picture); `radius` the disc's radius in picture heights.
struct SunPlace { bool inFront = false; float u = 0.5f, v = 0.5f, radius = 0.0f; };
inline SunPlace SunInPicture(const float* vp, float tx, float ty, float tz, float discRadians) {
    SunPlace s;
    const float cx = vp[0] * tx + vp[4] * ty + vp[8] * tz;
    const float cy = vp[1] * tx + vp[5] * ty + vp[9] * tz;
    const float cw = vp[3] * tx + vp[7] * ty + vp[11] * tz;
    if (!(cw > 1e-6f)) return s;
    s.inFront = true;
    s.u = cx / cw * 0.5f + 0.5f;
    s.v = cy / cw * 0.5f + 0.5f;
    // P[1][1] is the length of the projection's second row (a rotation times the focal scale); half of it maps a tangent
    // at distance 1 to picture heights. For the sun near the axis this is its disc's radius; off the axis a little larger.
    const float p11 = std::sqrt(vp[1] * vp[1] + vp[5] * vp[5] + vp[9] * vp[9]);
    s.radius = std::tan(std::max(discRadians, 0.0f)) * p11 * 0.5f;
    return s;
}
/// The star's strength as the sun's place leaves the picture: 1 inside, falling to 0 a quarter of the picture outside.
inline float FlareEdgeFade(const SunPlace& s) {
    if (!s.inFront) return 0.0f;
    const float dx = std::max(std::max(-s.u, s.u - 1.0f), 0.0f), dy = std::max(std::max(-s.v, s.v - 1.0f), 0.0f);
    const float d = std::max(dx, dy);
    return std::max(0.0f, 1.0f - d / 0.25f);
}
/// The share of the sun's disc that is sky: `isSky(u, v)` says whether the depth picture shows nothing there; points off
/// the picture count as hidden. 16 points on a golden-angle spiral (flare.okayshader MODE 2 reads the same ones).
template <class SkyAt>
inline float SunVisibility(const SunPlace& s, float aspect, SkyAt isSky) {
    if (!s.inFront) return 0.0f;
    int seen = 0;
    for (int i = 0; i < 16; ++i) {
        const float rr = std::sqrt(((float)i + 0.5f) / 16.0f) * s.radius;
        const float a = (float)i * 2.3999632f;
        const float u = s.u + std::cos(a) * rr / std::max(aspect, 1e-4f), v = s.v + std::sin(a) * rr;
        if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f && isSky(u, v)) ++seen;
    }
    return (float)seen / 16.0f;
}

} // namespace camfx
} // namespace okr
} // namespace okay
