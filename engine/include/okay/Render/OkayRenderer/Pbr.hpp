#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's physically based shading maths on the CPU (docs/rendering/okay_renderer.md, "Physically based light").
//
// The lit program (assets/shaders/okr/lit.okayshader) and the environment program (envlight.okayshader) run the same
// formulas on the GPU; this header is their CPU form, used by the renderer to prepare data (the material's roughness,
// the probe grid's texture) and by the tests as the reference the GPU pictures are checked against.
//
//   * GGX (Trowbridge-Reitz) normal distribution: B. Walter, S. Marschner, H. Li, K. Torrance, "Microfacet Models for
//     Refraction through Rough Surfaces", EGSR 2007 (eq. 33; the sampling of eq. 35-36; the Blinn-Phong exponent to
//     roughness relation alpha = sqrt(2 / (n + 2)) of section 5.2).
//   * Height-correlated Smith masking-shadowing for GGX: E. Heitz, "Understanding the Masking-Shadowing Function in
//     Microfacet-Based BRDFs", JCGT 3(2), 2014 (eq. 99 with GGX's Lambda), written as the visibility G / (4 n.l n.v).
//   * Fresnel: C. Schlick, "An Inexpensive BRDF Model for Physically-based Rendering", Eurographics 1994.
//   * Split-sum image lighting (the prefiltered environment and the 2D table of scale A and bias B on F0):
//     B. Karis, "Real Shading in Unreal Engine 4", SIGGRAPH 2013 course notes; the perceptual roughness (alpha = r^2) from
//     B. Burley, "Physically-Based Shading at Disney", SIGGRAPH 2012 course notes; the dielectric F0 = 0.08 x specular
//     from the same notes.
//   * Cube maps: the face selection rule of the OpenGL 4.6 specification (section 8.13, table 8.19); the solid angle of a
//     texel (the plane at distance 1: dOmega = dA / |p|^3) is our own short derivation.
//   * Hammersley points: the base-2 radical inverse (van der Corput) as a sum of halves, written with floats so the
//     shader can do the same without integer bit operations.
// All in our own words and structure; no code from another project.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Math/Vec3.hpp"
#include "okay/Render/LightProbes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace okay {
namespace okr {
namespace pbr {

constexpr float kPi = 3.14159265358979f;
/// The smallest roughness the renderer uses: a perfect mirror (0) would make point lights' highlights infinitely small and
/// bright. 0.045 keeps alpha^2 (about 4e-6) well inside half-float range.
constexpr float kMinRoughness = 0.045f;

/// The perceptual roughness (0 mirror .. 1 fully rough) of a material that only has a Blinn-Phong exponent
/// (MeshRenderer::shininess): Walter et al.'s alpha = sqrt(2 / (n + 2)), and roughness = sqrt(alpha) (Burley's alpha = r^2).
/// So the highlight keeps about the size it had: 16 -> 0.58, 32 -> 0.49, 64 -> 0.42, 128 -> 0.35, 256 -> 0.30.
inline float RoughnessFromShininess(float n) {
    if (!(n > 0.0f)) n = 0.0f;
    const float r = std::pow(2.0f / (n + 2.0f), 0.25f);
    return std::min(1.0f, std::max(kMinRoughness, r));
}

/// The roughness factor of a material with a glTF metal-roughness map: the importer (ModelImport.cpp) stores glTF's
/// roughness factor r as shininess 4 + (1 - r) x 124, so this inverts that line exactly (the map's green channel then
/// multiplies it, as glTF says).
inline float RoughnessFromImportedShininess(float n) {
    return std::min(1.0f, std::max(0.0f, 1.0f - (n - 4.0f) / 124.0f));
}

/// The reflectance at normal incidence of a non-metal: Burley's 0.08 x specular (MeshRenderer::specular 0.5 -> 0.04, the
/// usual 4 % of glass and plastics), raised toward a mirror by MeshRenderer::reflectivity.
inline float DielectricF0(float specular, float reflectivity) {
    const float s = std::min(1.0f, std::max(0.0f, specular)), k = std::min(1.0f, std::max(0.0f, reflectivity));
    return 0.08f * s + (1.0f - 0.08f * s) * k;
}

/// GGX's distribution of microfacet normals, D(h), for alpha = roughness^2.
inline float GgxD(float nh, float alpha) {
    const float a2 = alpha * alpha;
    const float d = nh * nh * (a2 - 1.0f) + 1.0f;
    return a2 / (kPi * d * d);
}

/// Height-correlated Smith visibility V = G2 / (4 n.l n.v) for GGX (Heitz 2014).
inline float SmithVisibility(float nv, float nl, float alpha) {
    const float a2 = alpha * alpha;
    const float gv = nl * std::sqrt(nv * nv * (1.0f - a2) + a2);
    const float gl = nv * std::sqrt(nl * nl * (1.0f - a2) + a2);
    const float s = gv + gl;
    return s > 0.0f ? 0.5f / s : 0.0f;
}

/// Schlick's Fresnel for one channel.
inline float FresnelSchlick(float f0, float vh) {
    const float m = std::min(1.0f, std::max(0.0f, 1.0f - vh));
    const float m5 = m * m * m * m * m;
    return f0 + (1.0f - f0) * m5;
}

/// One light's specular reflection toward the eye, per unit of the light's colour x n.l, as the lit program computes it:
/// pi x D x V x F (the pi because the engine's light colours already carry the 1/pi of a Lambert surface: a white
/// Lambert surface facing a light of colour C shows C).
inline float SpecularTerm(const Vec3& n, const Vec3& v, const Vec3& l, float roughness, float f0) {
    const float a = std::max(kMinRoughness, roughness);
    const float alpha = a * a;
    Vec3 h = v + l;
    const float hl = h.Magnitude();
    if (hl < 1e-6f) return 0.0f;
    h = h * (1.0f / hl);
    const float nl = std::max(0.0f, Vec3::Dot(n, l)), nv = std::max(1e-4f, Vec3::Dot(n, v));
    const float nh = std::max(0.0f, Vec3::Dot(n, h)), vh = std::max(0.0f, Vec3::Dot(v, h));
    return kPi * GgxD(nh, alpha) * SmithVisibility(nv, nl, alpha) * FresnelSchlick(f0, vh);
}

/// Base-2 radical inverse of i (van der Corput), with floats as the shader does it (exact for i < 2^24).
inline float RadicalInverse2(float i) {
    float r = 0.0f, f = 0.5f, x = i;
    for (int b = 0; b < 16; ++b) {
        r += f * std::fmod(x, 2.0f);
        x = std::floor(x * 0.5f);
        f *= 0.5f;
    }
    return r;
}

/// A GGX-distributed half vector around +Z for the Hammersley point (u1, u2) (Walter et al. eq. 35-36).
inline Vec3 SampleGgxHalf(float u1, float u2, float alpha) {
    const float phi = 2.0f * kPi * u1;
    const float ct = std::sqrt((1.0f - u2) / (1.0f + (alpha * alpha - 1.0f) * u2));
    const float st = std::sqrt(std::max(0.0f, 1.0f - ct * ct));
    return Vec3{st * std::cos(phi), st * std::sin(phi), ct};
}

/// The split-sum table entry for (n.v, roughness): the environment's specular reflection is prefiltered x (F0 A + B)
/// (Karis 2013), with the height-correlated Smith term. `samples` Hammersley points.
inline void EnvironmentBrdf(float nv, float roughness, int samples, float& A, float& B) {
    nv = std::max(1e-4f, std::min(1.0f, nv));
    const float a = std::max(kMinRoughness, roughness), alpha = a * a;
    const Vec3 v{std::sqrt(1.0f - nv * nv), 0.0f, nv};
    A = B = 0.0f;
    for (int i = 0; i < samples; ++i) {
        const Vec3 h = SampleGgxHalf(((float)i + 0.5f) / (float)samples, RadicalInverse2((float)i), alpha);
        const float vh = Vec3::Dot(v, h);
        const Vec3 l = h * (2.0f * vh) - v;
        const float nl = l.z, nh = h.z;
        if (nl <= 0.0f || vh <= 0.0f || nh <= 0.0f) continue;
        // The sample's weight D n.h / (4 v.h) cancels against the pdf, leaving V x 4 n.l x v.h / n.h.
        const float g = SmithVisibility(nv, nl, alpha) * 4.0f * nl * vh / nh;
        const float fc = std::pow(1.0f - vh, 5.0f);
        A += (1.0f - fc) * g;
        B += fc * g;
    }
    A /= (float)samples;
    B /= (float)samples;
}

// ---- cube maps ------------------------------------------------------------------------------------------------------

/// The direction through texel coordinates (s, t) (each 0..1) of cube face `face` (0..5: +X, -X, +Y, -Y, +Z, -Z), by the
/// face selection rule of the OpenGL 4.6 specification (section 8.13, table 8.19; Direct3D uses the same): a direction
/// picks the face of its largest axis ma, then s = (sc / |ma| + 1) / 2, t = (tc / |ma| + 1) / 2. Unnormalised: its length
/// gives the texel's solid angle.
inline Vec3 CubePoint(int face, float s, float t) {
    const float sc = s * 2.0f - 1.0f, tc = t * 2.0f - 1.0f;
    switch (face) {
        case 0: return Vec3{1.0f, -tc, -sc};
        case 1: return Vec3{-1.0f, -tc, sc};
        case 2: return Vec3{sc, 1.0f, tc};
        case 3: return Vec3{sc, -1.0f, -tc};
        case 4: return Vec3{sc, -tc, 1.0f};
        default: return Vec3{-sc, -tc, -1.0f};
    }
}
inline Vec3 CubeDirection(int face, float s, float t) { return CubePoint(face, s, t).Normalized(); }

/// The face and texel coordinates of direction `d` (the inverse of CubeDirection).
inline void CubeFaceOf(const Vec3& d, int& face, float& s, float& t) {
    const float ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
    float sc, tc, ma;
    if (ax >= ay && ax >= az) { ma = ax; face = d.x >= 0.0f ? 0 : 1; sc = d.x >= 0.0f ? -d.z : d.z; tc = -d.y; }
    else if (ay >= az) { ma = ay; face = d.y >= 0.0f ? 2 : 3; sc = d.x; tc = d.y >= 0.0f ? d.z : -d.z; }
    else { ma = az; face = d.z >= 0.0f ? 4 : 5; sc = d.z >= 0.0f ? d.x : -d.x; tc = -d.y; }
    s = (sc / ma + 1.0f) * 0.5f;
    t = (tc / ma + 1.0f) * 0.5f;
}

/// The solid angle of the texel centred at (s, t) of a size x size face: the face is the plane at distance 1, so a texel
/// of area (2 / size)^2 at the point p subtends (2 / size)^2 / |p|^3.
inline float CubeTexelSolidAngle(int face, float s, float t, int size) {
    const float l = CubePoint(face, s, t).Magnitude();
    const float da = (2.0f / (float)size) * (2.0f / (float)size);
    return da / (l * l * l);
}

// ---- the lit program's data picture: the split-sum table and the light-probe grid ----------------------------------

constexpr int kBrdfTableSize = 32;   ///< the split-sum table: 32 x 32 (x n.v, y roughness), at the picture's top-left

/// One RGBA8 picture for the lit program (texture lightData):
///   rows 0..31, columns 0..31: the split-sum table, texel (i, j) = (A, B) of EnvironmentBrdf(n.v = (i + 0.5) / 32,
///     roughness = (j + 0.5) / 32) in red and green (blue and alpha unused);
///   from row 32: the light-probe grid when there is one. Per probe and colour channel c one texel (L00, L1y, L1z, L1x) of
///     that channel; columns: channel c's block is columns [c nx, c nx + nx), probe x inside it; rows: 32 + z ny + y. So
///     bilinear filtering blends x and y inside a block and a slice, and the program blends two z slices itself. Values are
///     stored as v / scale x 0.5 + 0.5 (scale = the largest |coefficient|, at least a tiny number).
struct LightData {
    int width = 0, height = 0;
    float probeScale = 1.0f;
    bool probes = false;
    std::vector<std::uint8_t> rgba;   ///< width x height x 4, rows top-down (row 0 = texture v 0, as okr::Device takes it)
};

/// The table alone, computed once (128 samples per entry).
inline const std::vector<float>& BrdfTable() {
    static const std::vector<float> table = [] {
        std::vector<float> t((std::size_t)kBrdfTableSize * kBrdfTableSize * 2);
        for (int j = 0; j < kBrdfTableSize; ++j)
            for (int i = 0; i < kBrdfTableSize; ++i) {
                float A = 0, B = 0;
                EnvironmentBrdf(((float)i + 0.5f) / kBrdfTableSize, ((float)j + 0.5f) / kBrdfTableSize, 128, A, B);
                t[((std::size_t)j * kBrdfTableSize + i) * 2] = A;
                t[((std::size_t)j * kBrdfTableSize + i) * 2 + 1] = B;
            }
        return t;
    }();
    return table;
}

/// Pack the table and `g` (null or not baked: the table alone). A grid too big for one picture (more than 4096 texels on
/// a side) is left out (probes false).
inline void PackLightData(const LightProbeGrid* g, LightData& out) {
    out = LightData{};
    const bool grid = g && g->Baked() && (long long)g->nx * 3 <= 4096 && 32ll + (long long)g->ny * g->nz <= 4096;
    out.width = grid ? std::max(kBrdfTableSize, g->nx * 3) : kBrdfTableSize;
    out.height = kBrdfTableSize + (grid ? g->ny * g->nz : 0);
    out.rgba.assign((std::size_t)out.width * (std::size_t)out.height * 4, 128);
    const std::vector<float>& t = BrdfTable();
    auto u8 = [](float v) { return (std::uint8_t)std::lround(std::min(1.0f, std::max(0.0f, v)) * 255.0f); };
    for (int j = 0; j < kBrdfTableSize; ++j)
        for (int i = 0; i < kBrdfTableSize; ++i) {
            const std::size_t at = ((std::size_t)j * (std::size_t)out.width + (std::size_t)i) * 4;
            out.rgba[at + 0] = u8(t[((std::size_t)j * kBrdfTableSize + i) * 2]);
            out.rgba[at + 1] = u8(t[((std::size_t)j * kBrdfTableSize + i) * 2 + 1]);
            out.rgba[at + 2] = 0;
            out.rgba[at + 3] = 255;
        }
    if (!grid) return;
    float mx = 1e-6f;
    for (float c : g->sh) if (std::isfinite(c)) mx = std::max(mx, std::fabs(c));
    out.probeScale = mx;
    out.probes = true;
    auto enc = [&](float c) {
        if (!std::isfinite(c)) c = 0.0f;
        const float v = std::min(1.0f, std::max(0.0f, c / mx * 0.5f + 0.5f));
        return (std::uint8_t)std::lround(v * 255.0f);
    };
    for (int z = 0; z < g->nz; ++z)
        for (int y = 0; y < g->ny; ++y)
            for (int x = 0; x < g->nx; ++x) {
                const float* sh = &g->sh[((std::size_t)(z * g->ny + y) * g->nx + x) * 12];   // L00 rgb, L1y rgb, L1z rgb, L1x rgb
                for (int c = 0; c < 3; ++c) {
                    const std::size_t row = (std::size_t)(kBrdfTableSize + z * g->ny + y);
                    const std::size_t at = (row * (std::size_t)out.width + (std::size_t)(c * g->nx + x)) * 4;
                    out.rgba[at + 0] = enc(sh[0 + c]);
                    out.rgba[at + 1] = enc(sh[3 + c]);
                    out.rgba[at + 2] = enc(sh[6 + c]);
                    out.rgba[at + 3] = enc(sh[9 + c]);
                }
            }
}

} // namespace pbr
} // namespace okr
} // namespace okay
