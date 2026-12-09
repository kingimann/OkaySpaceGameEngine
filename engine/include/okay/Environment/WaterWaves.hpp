#pragma once
// WaterWaves: a sum of a few travelling waves, the same function for the picture and for the physics.
//
// Written from the published Gerstner ("trochoidal") wave formula, in our own words and structure (no code from
// any other project). A point of water that rests at (x0, z0) is carried round a small circle by each wave i:
//
//     theta_i = k_i * (D_i . (x0, z0)) - omega_i * t + phase_i
//     x = x0 + sum Q_i * A_i * D_i.x * cos(theta_i)
//     z = z0 + sum Q_i * A_i * D_i.z * cos(theta_i)
//     y =      sum A_i * sin(theta_i)
//
// A_i amplitude, k_i = 2 pi / wavelength, D_i the direction the wave runs in, omega_i = sqrt(g * k_i) (deep-water
// dispersion, so long waves run faster), Q_i how pointed the crest is (0 = plain sine, sum of Q*k*A <= 1 never
// loops). Because the points move sideways as well as up, the crests are sharper than the troughs, which looks
// like the sea.
//
// Height(x, z, t) is "how high is the surface above this world x/z": the rest position behind (x, z) is found by
// a short fixed-point loop (the sideways shift is a contraction while the steepness is below 1). Normal and
// Velocity are the exact derivatives of the same formula, so a boat, a crate and the drawn mesh all agree.
// Everything is seeded and deterministic: the same Params and time give the same numbers on any machine.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

#include "okay/Core/Random.hpp"

namespace okay {
namespace waves {

constexpr int kMaxWaves = 8;

/// The few numbers a person sets. Everything else follows from them and the seed.
struct Params {
    int   count        = 4;       ///< how many waves are added (1..8)
    float height       = 0.35f;   ///< crest to trough of the whole swell, metres
    float length       = 9.0f;    ///< main wavelength, metres (the other waves are shorter)
    float directionDeg = 0.0f;    ///< direction the main wave runs in, degrees from +X towards +Z
    float spreadDeg    = 35.0f;   ///< how far the other waves may differ in direction
    float steepness    = 0.5f;    ///< 0 = smooth sine .. 1 = sharpest crest that still does not fold over
    std::uint32_t seed = 7u;      ///< same seed = same sea

    bool operator==(const Params& o) const {
        return count == o.count && height == o.height && length == o.length && directionDeg == o.directionDeg &&
               spreadDeg == o.spreadDeg && steepness == o.steepness && seed == o.seed;
    }
    bool operator!=(const Params& o) const { return !(*this == o); }
};

/// What the surface does at one place and time.
struct Sample {
    float height = 0.0f;                  ///< surface height (y)
    float nx = 0.0f, ny = 1.0f, nz = 0.0f;    ///< unit normal, pointing up
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;    ///< velocity of the water there, metres per second
};

/// How the waves' pattern travels as a whole: the one sideways velocity (water-local metres per second of water time)
/// that best carries the surface's slopes from one moment to the next. The optical-flow constraint ds/dt + v . grad s = 0
/// over a sum of travelling waves h = sum A_i cos(k_i . x - w_i t + p_i): for each wave the residual's amplitude is
/// A_i |k_i| (w_i - v . k_i) (its slope times how far v is from the wave's own phase speed along k_i), and with the
/// phases independent the cross terms average out, so the mean squared residual is sum A_i^2 |k_i|^2 (w_i - v . k_i)^2 / 2.
/// Its least-squares minimum solves (sum W_i k_i k_i^T) v = sum W_i w_i k_i, W_i = A_i^2 |k_i|^2 (a 2 x 2 system). One wave:
/// its phase speed w / |k| along it (the system is singular across the wave: the smallest v, nothing sideways), exact.
/// `coherence` = 1 - the residual left / the residual at v = 0: 1 when one velocity moves the whole pattern (one wave, or
/// waves of one speed and way), near 0 when it is a mix running every way at once (no single motion fits it).
/// Our own derivation from the optical-flow constraint (brightness constancy, as Horn and Schunck 1981 state it).
struct PatternFlow {
    float vx = 0.0f, vz = 0.0f;   ///< water-local metres per second of water time
    float coherence = 0.0f;       ///< 0 .. 1: how much of the pattern's change this velocity explains
};
class PatternFlowFit {
public:
    /// One travelling wave: amplitude (any consistent unit), wave vector, angular frequency.
    void Add(double amp, double kx, double kz, double omega) {
        const double W = amp * amp * (kx * kx + kz * kz);
        if (!(W > 0.0) || !std::isfinite(W)) return;
        m_a += W * kx * kx; m_b += W * kx * kz; m_d += W * kz * kz;
        m_bx += W * omega * kx; m_bz += W * omega * kz;
        m_c += W * omega * omega;
    }
    PatternFlow Solve() const {
        PatternFlow f;
        if (!(m_c > 0.0)) return f;
        // A tiny ridge (1e-9 of the trace) makes the one-wave case's singular system give the smallest solution.
        const double eps = (m_a + m_d) * 1e-9;
        const double a = m_a + eps, d = m_d + eps, det = a * d - m_b * m_b;
        if (!(std::fabs(det) > 0.0)) return f;
        const double vx = (d * m_bx - m_b * m_bz) / det, vz = (a * m_bz - m_b * m_bx) / det;
        // The residual left: c - 2 v.b + v^T M v.
        const double res = m_c - 2.0 * (vx * m_bx + vz * m_bz) + (vx * (m_a * vx + m_b * vz) + vz * (m_b * vx + m_d * vz));
        f.vx = (float)vx; f.vz = (float)vz;
        f.coherence = (float)std::min(1.0, std::max(0.0, 1.0 - res / m_c));
        return f;
    }

private:
    double m_a = 0, m_b = 0, m_d = 0, m_bx = 0, m_bz = 0, m_c = 0;
};

class Field {
public:
    Field() { Build(Params{}); }
    explicit Field(const Params& p) { Build(p); }

    const Params& params() const { return m_params; }
    int count() const { return m_n; }

    void Build(const Params& in) {
        m_params = in;
        Params p = in;
        if (!(p.count >= 1)) p.count = 1;
        if (p.count > kMaxWaves) p.count = kMaxWaves;
        if (!std::isfinite(p.height) || p.height < 0.0f) p.height = 0.0f;
        if (!std::isfinite(p.length) || p.length < 0.1f) p.length = 0.1f;
        if (!std::isfinite(p.steepness)) p.steepness = 0.0f;
        p.steepness = std::min(1.0f, std::max(0.0f, p.steepness));
        if (!std::isfinite(p.directionDeg)) p.directionDeg = 0.0f;
        if (!std::isfinite(p.spreadDeg)) p.spreadDeg = 0.0f;
        m_n = p.count;

        // Each wave gets 0.65 times the amplitude of the one before; together they add up to half the height.
        float weights[kMaxWaves], total = 0.0f;
        for (int i = 0; i < m_n; ++i) { weights[i] = std::pow(0.65f, (float)i); total += weights[i]; }
        const float halfHeight = p.height * 0.5f;
        std::uint64_t rng = 0x9E3779B97F4A7C15ull ^ ((std::uint64_t)p.seed * 0xD1B54A32D192ED03ull);
        const float kTwoPi = 6.28318530718f, kDeg = 0.01745329252f, kG = 9.81f;
        for (int i = 0; i < m_n; ++i) {
            Wave& w = m_w[i];
            const float r1 = Next(rng), r2 = Next(rng), r3 = Next(rng);
            w.A = halfHeight * weights[i] / total;
            const float len = p.length / (1.0f + 0.55f * (float)i) * (0.9f + 0.2f * r1);
            w.k = kTwoPi / std::max(0.05f, len);
            w.omega = std::sqrt(kG * w.k);
            const float ang = (p.directionDeg + (i == 0 ? (r2 * 2.0f - 1.0f) * 0.25f : (r2 * 2.0f - 1.0f)) * p.spreadDeg) * kDeg;
            w.dx = std::cos(ang); w.dz = std::sin(ang);
            w.phase = r3 * kTwoPi;
            w.Q = (w.A > 1e-6f) ? p.steepness / (w.k * w.A * (float)m_n) : 0.0f;
        }
    }

    /// Where the bit of water that rests at (x0, z0) is at time t (the drawn mesh uses this, one call per vertex).
    void Displace(float x0, float z0, float t, float& x, float& y, float& z) const {
        x = x0; y = 0.0f; z = z0;
        for (int i = 0; i < m_n; ++i) {
            const Wave& w = m_w[i];
            const float th = w.k * (w.dx * x0 + w.dz * z0) - w.omega * t + w.phase;
            const float c = std::cos(th), s = std::sin(th);
            x += w.Q * w.A * w.dx * c;
            z += w.Q * w.A * w.dz * c;
            y += w.A * s;
        }
    }

    /// Height, normal and water velocity at a world x/z.
    Sample At(float x, float z, float t) const {
        float x0, z0;
        RestPosition(x, z, t, x0, z0);
        Sample out;
        float nx = 0.0f, nz = 0.0f, ny = 1.0f, vx = 0.0f, vy = 0.0f, vz = 0.0f, h = 0.0f;
        for (int i = 0; i < m_n; ++i) {
            const Wave& w = m_w[i];
            const float th = w.k * (w.dx * x0 + w.dz * z0) - w.omega * t + w.phase;
            const float c = std::cos(th), s = std::sin(th);
            h += w.A * s;
            nx -= w.dx * w.k * w.A * c;
            nz -= w.dz * w.k * w.A * c;
            ny -= w.Q * w.k * w.A * s;
            vx += w.Q * w.A * w.omega * w.dx * s;
            vz += w.Q * w.A * w.omega * w.dz * s;
            vy -= w.A * w.omega * c;
        }
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        out.height = h;
        if (len > 1e-6f) { out.nx = nx / len; out.ny = ny / len; out.nz = nz / len; }
        out.vx = vx; out.vy = vy; out.vz = vz;
        return out;
    }

    float Height(float x, float z, float t) const { return At(x, z, t).height; }

    /// Largest height the surface can reach above its rest level (sum of the amplitudes).
    float MaxAmplitude() const { float a = 0.0f; for (int i = 0; i < m_n; ++i) a += m_w[i].A; return a; }
    /// How the waves' pattern travels as a whole (PatternFlow; OkayRenderer's motion picture moves the water's look by it).
    PatternFlow Flow() const {
        PatternFlowFit fit;
        for (int i = 0; i < m_n; ++i) fit.Add(m_w[i].A, m_w[i].k * m_w[i].dx, m_w[i].k * m_w[i].dz, m_w[i].omega);
        return fit.Solve();
    }

    /// One of the waves, as Displace adds it (OkayRenderer sums the same waves per pixel: lit.okayshader WATER).
    struct Wave { float A = 0, k = 1, omega = 1, dx = 1, dz = 0, phase = 0, Q = 0; };
    const Wave& wave(int i) const { return m_w[i < 0 ? 0 : (i >= m_n ? m_n - 1 : i)]; }

private:
    Params m_params;
    Wave m_w[kMaxWaves];
    int m_n = 1;

    // SplitMix64, mapped to [0, 1).
    static float Next(std::uint64_t& s) {
        s += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return (float)((z >> 40) & 0xFFFFFFu) / 16777216.0f;
    }

    // The rest position (x0, z0) of the water that is at world (x, z) at time t: undo the sideways shift by iterating.
    void RestPosition(float x, float z, float t, float& x0, float& z0) const {
        x0 = x; z0 = z;
        for (int it = 0; it < 12; ++it) {
            float sx = 0.0f, sz = 0.0f;
            for (int i = 0; i < m_n; ++i) {
                const Wave& w = m_w[i];
                const float th = w.k * (w.dx * x0 + w.dz * z0) - w.omega * t + w.phase;
                const float c = std::cos(th);
                sx += w.Q * w.A * w.dx * c;
                sz += w.Q * w.A * w.dz * c;
            }
            const float nx0 = x - sx, nz0 = z - sz;
            const float moved = std::fabs(nx0 - x0) + std::fabs(nz0 - z0);
            x0 = nx0; z0 = nz0;
            if (moved < 1e-5f) break;
        }
    }
};


// ---- The ocean from a wave spectrum (the "FFT ocean") -------------------------------------------------------------------
// Written from J. Tessendorf, "Simulating Ocean Water" (SIGGRAPH 2001 course notes): the sea surface as a sum of many
// travelling waves whose random amplitudes follow an oceanographic spectrum, summed for a whole grid at once by an
// inverse fast Fourier transform. The spectra: O. M. Phillips (1958) in Tessendorf's form, and JONSWAP (K. Hasselmann et
// al. 1973, "Measurements of wind-wave growth and swell decay during the Joint North Sea Wave Project") with its published
// fetch laws. Our own code and structure; the derivations below are worked out here.
//
// One cascade: an N x N grid over a square of `patch` metres that repeats. Wave vector k = 2 pi (n, m) / patch for whole
// n, m in [-N/2, N/2). At rest, each wave has a complex amplitude a(k) = xi sqrt(E(k) dk^2 / 2), xi a complex Gaussian of
// mean square 1, E(k) the spectrum as a variance density over the wave-vector plane (m^4), dk = 2 pi / patch. Then
//     h^(k, t) = a(k) e^(-i w t) + conj(a(-k)) e^(+i w t),   w = sqrt(g |k|)  (deep water)
// is Hermitian (h^(-k) = conj h^(k)), so the height h(x) = sum h^(k) e^(i k.x) is real and its variance is sum E(k) dk^2
// (Parseval). a(k) e^(i(k.x - w t)) runs along +k. The sideways ("choppy") shift that sharpens crests is
// D(x) = lambda sum i (k / |k|) h^(k) e^(i k.x): for h = A cos(k x) it gives Dx = -lambda A sin(k x), the Gerstner shift
// (points gather at the crests). Its derivatives give the Jacobian J = (1 + dDx/dx)(1 + dDz/dz) - (dDx/dz)^2 of the
// surface's sideways squeeze: J < 1 where water bunches up on a crest, J < 0 where the surface folds over (breaking
// water: where foam goes). Two cascades hide the repeat: cascade 0 (the big swell, `patch`) keeps the waves with
// |k| < 2 pi 24 / patch, cascade 1 (`detailPatch`, not a whole fraction of `patch`) the shorter ones, so no wave is
// counted twice and the two repeats do not line up. Each mode's random numbers come from a hash of its whole indices
// (n, m) and the seed, so a finer grid (the GPU's) has exactly the same waves plus shorter ones.
enum class SpectrumKind : int { Phillips = 0, Jonswap = 1 };

struct SpectrumParams {
    SpectrumKind kind = SpectrumKind::Jonswap;
    float windSpeed = 10.0f;     ///< metres per second, 10 m above the water
    float windDirDeg = 0.0f;     ///< the way the wind blows, degrees from +X towards +Z
    float fetchKm = 200.0f;      ///< JONSWAP: how far the wind has blown over open water, km
    float patch = 120.0f;        ///< cascade 0's square, metres (it repeats)
    float detailPatch = 22.7f;   ///< cascade 1's square, metres
    float scale = 1.0f;          ///< multiplies every height
    float choppiness = 1.0f;     ///< lambda: 0 round waves .. 1 sharp crests (more can fold over)
    float gamma = 3.3f;          ///< JONSWAP's peak enhancement (1 = Pierson-Moskowitz)
    std::uint32_t seed = 7u;
    bool operator==(const SpectrumParams& o) const {
        return kind == o.kind && windSpeed == o.windSpeed && windDirDeg == o.windDirDeg && fetchKm == o.fetchKm &&
               patch == o.patch && detailPatch == o.detailPatch && scale == o.scale && choppiness == o.choppiness &&
               gamma == o.gamma && seed == o.seed;
    }
    bool operator!=(const SpectrumParams& o) const { return !(*this == o); }
};

constexpr float kGravity = 9.81f;
constexpr int kOceanGrid = 64;     ///< the CPU's grid per cascade (geometry and floating things use cascade 0)
constexpr int kSplitIndex = 24;    ///< cascade 0 keeps |k| < 2 pi kSplitIndex / patch, cascade 1 the rest
/// Phillips' constant, worked out so that the spectrum's height variance A pi L^2 / 2 (L = V^2 / g; the integral of
/// exp(-1 / (k L)^2) / k^3 is L^2 / 2) gives the fully developed sea's significant height 0.21 V^2 / g (= 4 sigma).
constexpr float kPhillipsA = 0.00175f;

/// Phillips spectrum (variance density, m^4) at wave vector (kx, kz): A exp(-1 / (k L)^2) / k^4 cos^2(angle to the
/// wind) exp(-(k l)^2), l = L / 1000 the small-wave cut-off.
inline float PhillipsSpectrum(float kx, float kz, const SpectrumParams& p) {
    const float k2 = kx * kx + kz * kz;
    if (k2 < 1e-12f) return 0.0f;
    const float V = std::max(p.windSpeed, 0.01f);
    const float L = V * V / kGravity, l = L * 0.001f;
    const float a = p.windDirDeg * 0.01745329252f;
    const float c = (kx * std::cos(a) + kz * std::sin(a)) / std::sqrt(k2);
    return kPhillipsA * std::exp(-1.0f / (k2 * L * L)) / (k2 * k2) * c * c * std::exp(-k2 * l * l);
}
/// JONSWAP's alpha and peak angular frequency from the wind and the fetch (Hasselmann et al. 1973's fit).
inline float JonswapAlpha(const SpectrumParams& p) {
    const float U = std::max(p.windSpeed, 0.01f), F = std::max(p.fetchKm, 0.001f) * 1000.0f;
    return 0.076f * std::pow(U * U / (F * kGravity), 0.22f);
}
inline float JonswapPeak(const SpectrumParams& p) {
    const float U = std::max(p.windSpeed, 0.01f), F = std::max(p.fetchKm, 0.001f) * 1000.0f;
    return 22.0f * std::pow(kGravity * kGravity / (U * F), 1.0f / 3.0f);
}
/// JONSWAP frequency spectrum S(w) (m^2 s): alpha g^2 / w^5 exp(-5/4 (wp / w)^4) gamma^r, r = exp(-(w - wp)^2 / (2 s^2
/// wp^2)), s = 0.07 below the peak and 0.09 above.
inline float JonswapOmega(float w, const SpectrumParams& p) {
    if (w <= 1e-4f) return 0.0f;
    const float wp = JonswapPeak(p);
    const float s = w <= wp ? 0.07f : 0.09f;
    const float r = std::exp(-(w - wp) * (w - wp) / (2.0f * s * s * wp * wp));
    const float x = wp / w;
    return JonswapAlpha(p) * kGravity * kGravity / (w * w * w * w * w) * std::exp(-1.25f * x * x * x * x) * std::pow(std::max(p.gamma, 1.0f), r);
}
/// JONSWAP over the wave-vector plane: S(w) (dw/dk) / k times the spreading D(theta) = (2 / pi) cos^2(theta) downwind
/// (0 upwind), with w = sqrt(g k), dw/dk = g / (2 w); its integral over the plane is the integral of S(w) dw.
inline float JonswapSpectrum(float kx, float kz, const SpectrumParams& p) {
    const float k = std::sqrt(kx * kx + kz * kz);
    if (k < 1e-6f) return 0.0f;
    const float a = p.windDirDeg * 0.01745329252f;
    const float c = (kx * std::cos(a) + kz * std::sin(a)) / k;
    if (c <= 0.0f) return 0.0f;
    const float w = std::sqrt(kGravity * k);
    return JonswapOmega(w, p) * (kGravity / (2.0f * w)) / k * (0.63661977f * c * c);
}
inline float SpectrumAt(float kx, float kz, const SpectrumParams& p) {
    const float e = p.kind == SpectrumKind::Phillips ? PhillipsSpectrum(kx, kz, p) : JonswapSpectrum(kx, kz, p);
    return e * p.scale * p.scale;
}

/// In-place radix-2 FFT of n (a power of two) complex values: sum_j x_j e^(sign 2 pi i j k / n), no scaling.
/// The iterative Cooley-Tukey form (bit-reversed order, then log2 n rounds of butterflies).
inline void Fft(std::complex<float>* x, int n, int sign) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = sign * 6.283185307179586 / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; ++k) {
                const std::complex<float> w((float)std::cos(ang * k), (float)std::sin(ang * k));
                const std::complex<float> u = x[i + k], v = x[i + k + len / 2] * w;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
            }
    }
}

/// The fields a cascade gives at each point of its grid (water-local metres, per metre or per second).
enum OceanField : int { kOH = 0, kODx, kODz, kOSx, kOSz, kOJxx, kOJzz, kOJxz, kOVx, kOVy, kOVz, kOceanFields };

class OceanCascade {
public:
    /// cascade 0 or 1 of `p`, on an n x n grid (a power of two, 4 .. 1024).
    void Build(const SpectrumParams& p, int cascade, int n) {
        m_p = p; m_c = cascade;
        m_n = 4; while (m_n < n && m_n < 1024) m_n <<= 1;
        m_size = std::max(cascade == 0 ? p.patch : p.detailPatch, 0.1f);
        m_lambda = std::max(0.0f, std::isfinite(p.choppiness) ? p.choppiness : 0.0f);
        const int N = m_n;
        m_a.assign((std::size_t)N * N, {0.0f, 0.0f});
        const float dk = 6.283185307f / m_size;
        const float split = 6.283185307f * (float)kSplitIndex / std::max(p.patch, 0.1f);
        m_var = 0.0f;
        for (int m = 0; m < N; ++m)
            for (int nn = 0; nn < N; ++nn) {
                const int ni = nn - N / 2, mi = m - N / 2;
                if (ni == -N / 2 || mi == -N / 2 || (ni == 0 && mi == 0)) continue;   // no partner on the grid; no mean
                const float kx = dk * ni, kz = dk * mi, k = std::sqrt(kx * kx + kz * kz);
                if (cascade == 0 ? k >= split : k < split) continue;
                const float e = SpectrumAt(kx, kz, p);
                if (!(e > 0.0f) || !std::isfinite(e)) continue;
                float g1, g2;
                Gaussian(p.seed, cascade, ni, mi, g1, g2);
                const float amp = std::sqrt(e * dk * dk * 0.5f);
                m_a[(std::size_t)m * N + nn] = {g1 * amp * 0.70710678f, g2 * amp * 0.70710678f};
                m_var += e * dk * dk;
            }
        m_t = -1e30f;
        m_f.assign((std::size_t)kOceanFields * N * N, 0.0f);
    }
    int N() const { return m_n; }
    float Size() const { return m_size; }
    float Choppiness() const { return m_lambda; }
    /// The spectrum's height variance (sum of E(k) dk^2 over this cascade's waves): sigma^2 of the height.
    float Variance() const { return m_var; }
    /// a(k) at grid index (n, m) (k = 2 pi (n - N/2, m - N/2) / Size()).
    std::complex<float> Amplitude(int n, int m) const { return m_a[(std::size_t)m * m_n + n]; }
    float K(int i) const { return 6.283185307f * (float)(i - m_n / 2) / m_size; }

    /// The spectra of every field at time t for the mode at grid index (n, m) (OceanField order).
    void ModeSpectra(int n, int m, float t, std::complex<float>* out) const {
        const int N = m_n;
        for (int f = 0; f < kOceanFields; ++f) out[f] = {0.0f, 0.0f};
        const std::complex<float> a = m_a[(std::size_t)m * N + n];
        const int pn = n == 0 ? 0 : N - n, pm = m == 0 ? 0 : N - m;   // -k's index (only n, m > 0 carry waves)
        const std::complex<float> b = std::conj(m_a[(std::size_t)pm * N + pn]);
        if (a == std::complex<float>{} && b == std::complex<float>{}) return;
        const float kx = K(n), kz = K(m), k = std::sqrt(kx * kx + kz * kz);
        const float w = std::sqrt(kGravity * k);
        const std::complex<float> e(std::cos(w * t), -std::sin(w * t));   // e^(-i w t)
        const std::complex<float> A = a * e, B = b * std::conj(e);
        const std::complex<float> h = A + B, I(0.0f, 1.0f);
        const std::complex<float> ht = (B - A) * I * w;   // dh^/dt = -i w A + i w B
        const float L = m_lambda;
        out[kOH] = h;
        out[kODx] = I * (kx / k) * h * L;
        out[kODz] = I * (kz / k) * h * L;
        out[kOSx] = I * kx * h;
        out[kOSz] = I * kz * h;
        out[kOJxx] = -(kx * kx / k) * h * L;
        out[kOJzz] = -(kz * kz / k) * h * L;
        out[kOJxz] = -(kx * kz / k) * h * L;
        out[kOVx] = I * (kx / k) * ht * L;
        out[kOVy] = ht;
        out[kOVz] = I * (kz / k) * ht * L;
    }

    /// Every field on the grid at time t (six complex inverse FFTs: two real fields packed in each).
    void Evaluate(float t) {
        if (t == m_t || m_a.empty()) return;
        m_t = t;
        const int N = m_n;
        std::vector<std::complex<float>> spec((std::size_t)kOceanFields);
        std::vector<std::complex<float>> buf[6];
        for (auto& b : buf) b.assign((std::size_t)N * N, {0.0f, 0.0f});
        const std::complex<float> I(0.0f, 1.0f);
        for (int m = 0; m < N; ++m)
            for (int n = 0; n < N; ++n) {
                ModeSpectra(n, m, t, spec.data());
                const std::size_t i = (std::size_t)m * N + n;
                for (int q = 0; q < 6; ++q) {
                    const int f0 = q * 2, f1 = q * 2 + 1;
                    buf[q][i] = spec[(std::size_t)f0] + (f1 < kOceanFields ? I * spec[(std::size_t)f1] : std::complex<float>{});
                }
            }
        std::vector<std::complex<float>> col((std::size_t)N);
        for (int q = 0; q < 6; ++q) {
            std::vector<std::complex<float>>& b = buf[q];
            for (int m = 0; m < N; ++m) Fft(&b[(std::size_t)m * N], N, +1);   // along x
            for (int n = 0; n < N; ++n) {                                      // along z
                for (int m = 0; m < N; ++m) col[(std::size_t)m] = b[(std::size_t)m * N + n];
                Fft(col.data(), N, +1);
                for (int m = 0; m < N; ++m) b[(std::size_t)m * N + n] = col[(std::size_t)m];
            }
            for (int j = 0; j < N; ++j)
                for (int i = 0; i < N; ++i) {
                    // k index n - N/2: e^(i 2 pi (n - N/2) i / N) = (-1)^i e^(i 2 pi n i / N)
                    const float sgn = ((i + j) & 1) ? -1.0f : 1.0f;
                    const std::complex<float> v = b[(std::size_t)j * N + i] * sgn;
                    const std::size_t at = (std::size_t)j * N + i;
                    m_f[(std::size_t)(q * 2) * N * N + at] = v.real();
                    if (q * 2 + 1 < kOceanFields) m_f[(std::size_t)(q * 2 + 1) * N * N + at] = v.imag();
                }
        }
    }
    /// A field at grid point (i, j) (x = i Size / N, z = j Size / N) after Evaluate.
    float Grid(int field, int i, int j) const {
        const int N = m_n;
        i = ((i % N) + N) % N; j = ((j % N) + N) % N;
        return m_f[(std::size_t)field * N * N + (std::size_t)j * N + i];
    }
    /// Every field at water-local (x, z), bilinear between the grid points (the grid repeats every Size metres).
    void Sample(float x, float z, float* out) const {
        if (m_f.empty()) { for (int f = 0; f < kOceanFields; ++f) out[f] = 0.0f; return; }
        const float u = x / m_size * (float)m_n, v = z / m_size * (float)m_n;
        const float fu = std::floor(u), fv = std::floor(v);
        const float tx = u - fu, tz = v - fv;
        const int i = (int)fu, j = (int)fv;
        for (int f = 0; f < kOceanFields; ++f) {
            const float a = Grid(f, i, j), b = Grid(f, i + 1, j), c = Grid(f, i, j + 1), d = Grid(f, i + 1, j + 1);
            out[f] = (a + (b - a) * tx) * (1.0f - tz) + (c + (d - c) * tx) * tz;
        }
    }
    /// The same fields by summing every wave directly at any point and time (slow: the tests' reference).
    void DirectSum(float x, float z, float t, double* out) const {
        for (int f = 0; f < kOceanFields; ++f) out[f] = 0.0;
        std::vector<std::complex<float>> spec((std::size_t)kOceanFields);
        for (int m = 0; m < m_n; ++m)
            for (int n = 0; n < m_n; ++n) {
                ModeSpectra(n, m, t, spec.data());
                const double ph = (double)K(n) * x + (double)K(m) * z;
                const std::complex<double> e(std::cos(ph), std::sin(ph));
                for (int f = 0; f < kOceanFields; ++f)
                    out[f] += (std::complex<double>(spec[(std::size_t)f].real(), spec[(std::size_t)f].imag()) * e).real();
            }
    }
    /// Every wave of this cascade into a PatternFlowFit (a(k) runs along +k at w = sqrt(g |k|)).
    void AddFlow(PatternFlowFit& fit) const {
        for (int m = 0; m < m_n; ++m)
            for (int n = 0; n < m_n; ++n) {
                const float amp = std::abs(m_a[(std::size_t)m * m_n + n]);
                if (!(amp > 0.0f)) continue;
                const float kx = K(n), kz = K(m);
                fit.Add(amp, kx, kz, std::sqrt(kGravity * std::sqrt(kx * kx + kz * kz)));
            }
    }
    /// The `count` strongest waves of this cascade as Gerstner waves (y = A sin(k d.x - w t + phase), the sideways shift
    /// Q = lambda): a(k) e^(i(k.x - w t)) and its conjugate are the travelling wave 2 |a| cos(k.x - w t + arg a).
    int StrongestWaves(int count, Field::Wave* out) const {
        struct M { float amp; int n, m; };
        std::vector<M> modes;
        for (int m = 0; m < m_n; ++m)
            for (int n = 0; n < m_n; ++n) {
                const float amp = std::abs(m_a[(std::size_t)m * m_n + n]);
                if (amp > 0.0f) modes.push_back({amp, n, m});
            }
        const int c = std::min(count, (int)modes.size());
        std::partial_sort(modes.begin(), modes.begin() + c, modes.end(), [](const M& a, const M& b) { return a.amp > b.amp; });
        for (int i = 0; i < c; ++i) {
            const float kx = K(modes[(std::size_t)i].n), kz = K(modes[(std::size_t)i].m), k = std::sqrt(kx * kx + kz * kz);
            const std::complex<float> a = m_a[(std::size_t)modes[(std::size_t)i].m * m_n + modes[(std::size_t)i].n];
            Field::Wave& w = out[i];
            w.A = 2.0f * std::abs(a); w.k = k; w.omega = std::sqrt(kGravity * k);
            w.dx = kx / k; w.dz = kz / k;
            w.phase = std::arg(a) + 1.5707963f;
            w.Q = m_lambda;
        }
        return c;
    }

private:
    SpectrumParams m_p;
    int m_c = 0, m_n = 4;
    float m_size = 1.0f, m_lambda = 1.0f, m_var = 0.0f, m_t = -1e30f;
    std::vector<std::complex<float>> m_a;
    std::vector<float> m_f;
    // Two independent unit Gaussians for mode (n, m) of a cascade: the engine's generator (Core/Random.hpp) seeded by the
    // whole numbers, so a mode's waves do not depend on the grid's size.
    static void Gaussian(std::uint32_t seed, int cascade, int n, int m, float& g1, float& g2) {
        Random rng(((std::uint64_t)seed << 32) ^ ((std::uint64_t)(std::uint32_t)(n + 4096) << 16) ^
                   (std::uint64_t)(std::uint32_t)(m + 4096) ^ ((std::uint64_t)cascade << 62));
        g1 = rng.Gaussian();
        g2 = rng.Gaussian();
    }
};

/// The whole sea from a spectrum: cascade 0 on the CPU's grid moves the mesh and floats things (the same Displace / At /
/// Height as Field, so Water uses either); cascade 1 is the fine detail OkayRenderer adds per pixel.
class Ocean {
public:
    Ocean() = default;   // empty until Build
    explicit Ocean(const SpectrumParams& p) { Build(p); }
    void Build(const SpectrumParams& p) {
        m_p = p;
        m_c[0].Build(p, 0, kOceanGrid);
        m_c[1].Build(p, 1, kOceanGrid);
        PatternFlowFit fit;   // once per spectrum (8,192 modes)
        m_c[0].AddFlow(fit);
        m_c[1].AddFlow(fit);
        m_flow = fit.Solve();
    }
    const SpectrumParams& params() const { return m_p; }
    const OceanCascade& Cascade(int i) const { return m_c[i ? 1 : 0]; }
    OceanCascade& Cascade(int i) { return m_c[i ? 1 : 0]; }

    void Displace(float x0, float z0, float t, float& x, float& y, float& z) const {
        float f[kOceanFields];
        SampleAt(x0, z0, t, f);
        x = x0 + f[kODx]; y = f[kOH]; z = z0 + f[kODz];
    }
    Sample At(float x, float z, float t) const {
        float x0 = x, z0 = z, f[kOceanFields];
        for (int it = 0; it < 12; ++it) {   // the rest point whose shifted place is (x, z)
            SampleAt(x0, z0, t, f);
            const float nx0 = x - f[kODx], nz0 = z - f[kODz];
            const float moved = std::fabs(nx0 - x0) + std::fabs(nz0 - z0);
            x0 = nx0; z0 = nz0;
            if (moved < 1e-5f) break;
        }
        SampleAt(x0, z0, t, f);
        Sample s;
        s.height = f[kOH];
        float nx, ny, nz;
        NormalFrom(f, nx, ny, nz);
        s.nx = nx; s.ny = ny; s.nz = nz;
        s.vx = f[kOVx]; s.vy = f[kOVy]; s.vz = f[kOVz];
        return s;
    }
    float Height(float x, float z, float t) const { return At(x, z, t).height; }
    /// How the whole sea's pattern travels (both cascades' waves; PatternFlow).
    PatternFlow Flow() const { return m_flow; }
    /// Three standard deviations of cascade 0's height (crests above it are rare).
    float MaxAmplitude() const { return 3.0f * std::sqrt(std::max(m_c[0].Variance(), 0.0f)); }
    /// The Jacobian of the sideways squeeze at a rest point (1 flat, < 1 bunched on a crest, < 0 folded over).
    float JacobianAt(float x0, float z0, float t) const {
        float f[kOceanFields];
        SampleAt(x0, z0, t, f);
        return Jacobian(f);
    }
    static float Jacobian(const float* f) { return (1.0f + f[kOJxx]) * (1.0f + f[kOJzz]) - f[kOJxz] * f[kOJxz]; }
    /// The unit normal of the shifted surface: the cross product of its two tangents (1 + Jxx, sx, Jxz) and (Jxz, sz, 1 + Jzz).
    static void NormalFrom(const float* f, float& nx, float& ny, float& nz) {
        nx = f[kOSz] * f[kOJxz] - (1.0f + f[kOJzz]) * f[kOSx];
        ny = Jacobian(f);
        nz = f[kOJxz] * f[kOSx] - f[kOSz] * (1.0f + f[kOJxx]);
        if (ny < 0.05f) ny = 0.05f;   // a folded crest: keep the normal pointing up
        const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
        nx /= l; ny /= l; nz /= l;
    }

private:
    SpectrumParams m_p;
    mutable OceanCascade m_c[2];
    PatternFlow m_flow;
    void SampleAt(float x0, float z0, float t, float* f) const {
        m_c[0].Evaluate(t);
        m_c[0].Sample(x0, z0, f);
    }
};

} // namespace waves
} // namespace okay
