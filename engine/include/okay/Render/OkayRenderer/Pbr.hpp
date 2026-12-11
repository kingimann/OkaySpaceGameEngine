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
//   * Lamps with a size (a ball or a tube; round 10): the "representative point" idea of B. Karis, "Real Shading in
//     Unreal Engine 4", SIGGRAPH 2013 course notes (the highlight is taken from the point of the lamp nearest the
//     mirror ray, and the lobe is widened by the lamp's size seen from the surface so the energy stays about right).
//     The closest-point formulas below are worked out here from the geometry (a point and a line; two lines).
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

// ---- the richer material models (lit.okayshader "Material models"; docs/rendering/okay_renderer.md) ---------------------

/// The "Charlie" sheen distribution for cloth: D(h) = (2 + 1/a) sin(theta_h)^(1/a) / (2 pi), a = sheen roughness^2
/// (A. Estevez, C. Kulla, "Production Friendly Microfacet Sheen BRDF", SIGGRAPH 2017 course notes).
inline float SheenD(float nh, float sheenRoughness) {
    const float a = std::max(1e-3f, sheenRoughness * sheenRoughness);
    const float s2 = std::max(0.0f, 1.0f - nh * nh);
    return (2.0f + 1.0f / a) * std::pow(s2, 0.5f / a) / (2.0f * kPi);
}
/// The cloth visibility 1 / (4 (n.l + n.v - n.l n.v)) (D. Neubelt, M. Pettineo, "Crafting a Next-Gen Material Pipeline
/// for The Order: 1886", SIGGRAPH 2013 course notes).
inline float SheenV(float nv, float nl) {
    const float d = nl + nv - nl * nv;
    return d > 1e-6f ? 0.25f / d : 0.0f;
}
/// GGX anisotropic distribution for alphas along the tangent `at` and bitangent `ab` (Burley 2012; Walter et al. 2007's
/// GGX stretched per axis). `th`, `bh`, `nh`: the half vector in the surface frame.
inline float GgxAnisoD(float th, float bh, float nh, float at, float ab) {
    const float d = (th * th) / (at * at) + (bh * bh) / (ab * ab) + nh * nh;
    return 1.0f / (kPi * at * ab * d * d);
}
/// The matching height-correlated Smith visibility (Heitz 2014, eq. 99 with the anisotropic Lambda).
inline float SmithAnisoVisibility(float tv, float bv, float nv, float tl, float bl, float nl, float at, float ab) {
    const float gv = nl * std::sqrt(at * at * tv * tv + ab * ab * bv * bv + nv * nv);
    const float gl = nv * std::sqrt(at * at * tl * tl + ab * ab * bl * bl + nl * nl);
    return gv + gl > 0.0f ? 0.5f / (gv + gl) : 0.0f;
}
/// The alphas of an anisotropic surface as the glTF KHR_materials_anisotropy specification defines them: along the
/// direction alpha_t = mix(alpha, 1, strength^2), across it alpha_b = alpha.
inline void AnisotropicAlphas(float alpha, float strength, float& at, float& ab) {
    const float s = std::min(1.0f, std::fabs(strength));
    at = std::max(alpha, alpha + (1.0f - alpha) * s * s);
    ab = std::max(alpha, 1e-3f);
}
/// The clear coat's Fresnel at normal incidence: a 1.5 index of refraction (glTF KHR_materials_clearcoat's), ((1.5-1)/(1.5+1))^2.
constexpr float kClearCoatF0 = 0.04f;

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

// ---- the light-probe grid as a picture ------------------------------------------------------------------------------

constexpr int kBrdfTableSize = 32;   ///< the split-sum table the lit program reads: 32 x 32 (x n.v, y roughness)

/// The split-sum table computed on the CPU (128 samples an entry): the reference the GPU's table (envlight mode 7) is
/// checked against. Entry (i, j) = (A, B) of EnvironmentBrdf(n.v = (i + 0.5) / 32, roughness = (j + 0.5) / 32).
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

/// A LightProbeGrid as raw floats for the lit program's data picture (LightDataTarget's probe region): per probe and
/// colour channel c one texel (L00, L1y, L1z, L1x) of that channel; columns c nx + x (so bilinear filtering blends x and y
/// inside a block and a slice, and the program blends two z slices itself), rows z ny + y. `out` gets width x height x 4
/// floats, row 0 first. False when the grid is not baked.
inline bool ProbeGridPicture(const LightProbeGrid& g, std::vector<float>& out, int& width, int& height) {
    out.clear();
    width = height = 0;
    if (!g.Baked()) return false;
    width = g.nx * 3;
    height = g.ny * g.nz;
    out.assign((std::size_t)width * (std::size_t)height * 4, 0.0f);
    for (int z = 0; z < g.nz; ++z)
        for (int y = 0; y < g.ny; ++y)
            for (int x = 0; x < g.nx; ++x) {
                const float* sh = &g.sh[((std::size_t)(z * g.ny + y) * g.nx + x) * 12];   // L00 rgb, L1y rgb, L1z rgb, L1x rgb
                for (int c = 0; c < 3; ++c) {
                    const std::size_t at = ((std::size_t)(z * g.ny + y) * (std::size_t)width + (std::size_t)(c * g.nx + x)) * 4;
                    for (int k = 0; k < 4; ++k) out[at + (std::size_t)k] = std::isfinite(sh[k * 3 + c]) ? sh[k * 3 + c] : 0.0f;
                }
            }
    return true;
}

// ---- transmission (lit.okayshader "transmission"; glTF KHR_materials_transmission, _volume, _ior) ----
/// The direction a ray from the eye takes inside a surface of index `ior` (from air): Snell's law n1 sin t1 = n2 sin t2,
/// in vector form (the refracted direction is eta (-V) + (eta cos ti - cos tt) N, eta = 1 / ior). `toEye` and `n` unit,
/// `n` facing the eye. Total internal reflection cannot happen going in, so this always bends.
inline Vec3 RefractInto(const Vec3& toEye, const Vec3& n, float ior) {
    const float eta = 1.0f / std::max(ior, 1.0f);
    const float ci = Vec3::Dot(n, toEye);
    const float k = 1.0f - eta * eta * (1.0f - ci * ci);
    if (k <= 0.0f) return toEye * -1.0f;
    return (toEye * -eta + n * (eta * ci - std::sqrt(k))).Normalized();
}
/// Where that ray leaves a slab `thickness` thick (measured along -n): the path is thickness / cos(tt); `path` gets it.
inline Vec3 TransmissionExit(const Vec3& p, const Vec3& toEye, const Vec3& n, float ior, float thickness, float* path = nullptr) {
    const Vec3 rd = RefractInto(toEye, n, ior);
    const float len = std::max(thickness, 0.0f) / std::max(Vec3::Dot(rd, n * -1.0f), 0.05f);
    if (path) *path = len;
    return p + rd * len;
}
/// Beer-Lambert absorption as KHR_materials_volume defines it: white light has `attenuationColor` after
/// `attenuationDistance` metres, so after `path` metres it keeps attenuationColor ^ (path / attenuationDistance) (0: none).
inline float VolumeTransmittance(float attenuationColor, float attenuationDistance, float path) {
    if (attenuationDistance <= 0.0f) return 1.0f;
    return std::pow(std::max(attenuationColor, 0.0001f), path / attenuationDistance);
}

// ---- lamps with a size (lit.okayshader's point and spot lights with Light::sourceRadius / sourceLength; round 10) ----
/// A ball lamp's highlight: the point of the ball nearest the mirror ray. `toCentre`: from the surface point to the
/// ball's centre; `r`: the mirror direction (unit). The ray's point nearest the centre is r (toCentre . r); the ball's
/// point nearest the ray lies from the centre toward it, at most `radius` away (the ray passes through the ball: the
/// ray's own point). Returns it relative to the surface point; its direction is the light direction for the highlight.
inline Vec3 SphereLightPoint(const Vec3& toCentre, const Vec3& r, float radius) {
    const Vec3 off = r * Vec3::Dot(toCentre, r) - toCentre;
    const float d = off.Magnitude();
    if (d <= 1e-6f) return toCentre;
    return toCentre + off * std::min(1.0f, std::max(radius, 0.0f) / d);
}
/// A tube lamp's highlight: the point of the segment a..b (its ends relative to the surface point) nearest the mirror
/// ray's line. With e = b - a, the squared distance of a + t e from the line through the origin along r is
/// |a + t e|^2 - ((a + t e) . r)^2; its derivative is zero at t = ((a . r)(e . r) - a . e) / (e . e - (e . r)^2), held to
/// 0..1 (a tube along the ray: its middle).
inline Vec3 TubeLightPoint(const Vec3& a, const Vec3& b, const Vec3& r) {
    const Vec3 e = b - a;
    const float er = Vec3::Dot(e, r);
    const float den = Vec3::Dot(e, e) - er * er;
    float t = 0.5f;
    if (den > 1e-8f) t = (Vec3::Dot(a, r) * er - Vec3::Dot(a, e)) / den;
    t = std::min(std::max(t, 0.0f), 1.0f);
    return a + e * t;
}
/// The GGX alpha a lamp of `size` metres (a ball's radius, a tube's half length) at `dist` metres is shaded with: the lobe
/// widened by half the angle the lamp covers, at most 1. The highlight's peak is then lowered by (alpha / this)^2 for a
/// ball and by alpha / this for a tube's length (GGX's peak is 1 / (pi alpha^2): the same light spread over the wider lobe).
inline float LampAlpha(float alpha, float size, float dist) {
    return std::min(1.0f, alpha + std::max(size, 0.0f) / (2.0f * std::max(dist, 1e-4f)));
}

// ---- shadows from see-through things (shadow_tint.okayshader; round 11) ----
/// What a see-through surface lets through of a light that crosses it once, per colour channel, as the shadow tint pass
/// draws it: `add` + `mul` x the surface's picture (white without one). Our own rule, from two ends that are fixed:
///   * an alpha-blended surface of opacity a hides the share a of what is behind it and shows its own colour c there, so
///     a white one lets 1 - a through (half see-through: a shadow half as dark); a coloured one also filters what passes
///     by its colour in proportion to its opacity: (1 - a) x mix(1, c, a). a = 0 casts nothing, a = 1 a full shadow;
///   * glass (`transmission` t, 0..1) passes its base colour's share of the light that is not reflected at the surface
///     (Fresnel at normal incidence, F0 = ((ior - 1) / (ior + 1))^2) and not absorbed on the way through `thickness`
///     metres (Beer-Lambert, VolumeTransmittance): (1 - F0) x c x absorb, behind the share a that the surface covers.
/// Between the two by t. A closed shape is crossed twice (in and out): the pass multiplies both crossings.
inline void ShadowTransmittance(const float color[3], float alpha, float transmission, float ior, const float attenuationColor[3],
                                float attenuationDistance, float thickness, float add[3], float mul[3]) {
    const float a = std::min(1.0f, std::max(alpha, 0.0f));
    const float t = std::min(1.0f, std::max(transmission, 0.0f));
    const float n = std::max(ior, 1.0f);
    const float f0 = ((n - 1.0f) / (n + 1.0f)) * ((n - 1.0f) / (n + 1.0f));
    for (int k = 0; k < 3; ++k) {
        const float c = std::min(1.0f, std::max(color[k], 0.0f));
        const float glass = a * (1.0f - f0) * c * VolumeTransmittance(attenuationColor[k], attenuationDistance, std::max(thickness, 0.0f));
        add[k] = (1.0f - a) * (1.0f - a) * (1.0f - t) + (1.0f - a) * t;
        mul[k] = (1.0f - a) * a * c * (1.0f - t) + glass * t;
    }
}

} // namespace pbr
} // namespace okr
} // namespace okay
