#pragma once
// One shared, seedable, allocation-free noise library: gradient noise (Perlin),
// simplex-lattice noise, value noise, Worley / cellular, plus fBm / ridged / turbulence layering.
//
//   NoiseField n(1234);                  // same seed => identical output on every platform
//   float h = n.Fbm2(NoiseType::Perlin, x * 0.01f, z * 0.01f);   // [-1, 1]
//
// Ranges: Perlin2/3, Simplex2/3, Value2/3 and the Fbm functions return [-1, 1];
// Ridged and Turbulence return [0, 1]; Worley returns distances in cell units.
// All results are pure functions of (seed, coordinates): no global state, any thread.
#include "okay/Math/Mathf.hpp"
#include <cstdint>

namespace okay {

enum class NoiseType { Perlin, Simplex, Value };

struct FractalParams {
    int   octaves    = 4;
    float lacunarity = 2.0f;   // frequency multiplier per octave
    float gain       = 0.5f;   // amplitude multiplier per octave
};

struct WorleyResult {
    float f1 = 0.0f;   // distance to the nearest feature point
    float f2 = 0.0f;   // distance to the second nearest
    float id = 0.0f;   // stable per-cell value in [0, 1) of the nearest point's cell
};

class NoiseField {
public:
    explicit NoiseField(std::uint32_t seed = 0) : m_seed(seed) {}
    std::uint32_t Seed() const { return m_seed; }
    void SetSeed(std::uint32_t s) { m_seed = s; }

    /// Lattice hash (the basis of every function here); exposed for custom noise.
    std::uint32_t Hash(int x, int y = 0, int z = 0) const {
        std::uint32_t h = m_seed * 0x9E3779B1u ^ ((std::uint32_t)x * 0x85EBCA6Bu) ^
                          ((std::uint32_t)y * 0xC2B2AE35u) ^ ((std::uint32_t)z * 0x27D4EB2Fu);
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
        return h;
    }
    /// Hash as a float in [0, 1).
    float Hash01(int x, int y = 0, int z = 0) const { return (Hash(x, y, z) >> 8) * (1.0f / 16777216.0f); }

    // ---- value noise ----
    float Value2(float x, float y) const {
        int xi = FloorI(x), yi = FloorI(y);
        float fx = Fade(x - xi), fy = Fade(y - yi);
        float a = V(xi, yi, 0), b = V(xi + 1, yi, 0), c = V(xi, yi + 1, 0), d = V(xi + 1, yi + 1, 0);
        return Lerp(Lerp(a, b, fx), Lerp(c, d, fx), fy);
    }
    float Value3(float x, float y, float z) const {
        int xi = FloorI(x), yi = FloorI(y), zi = FloorI(z);
        float fx = Fade(x - xi), fy = Fade(y - yi), fz = Fade(z - zi);
        float l[2];
        for (int k = 0; k < 2; ++k) {
            float a = V(xi, yi, zi + k), b = V(xi + 1, yi, zi + k), c = V(xi, yi + 1, zi + k), d = V(xi + 1, yi + 1, zi + k);
            l[k] = Lerp(Lerp(a, b, fx), Lerp(c, d, fx), fy);
        }
        return Lerp(l[0], l[1], fz);
    }

    // ---- gradient (Perlin) noise ----
    /// `period` > 0: the lattice repeats every `period` units on each axis, so a picture of `period` units tiles
    /// without a seam (the cloud noise textures, okr::CloudNoise). 0: no repeat.
    float Perlin2(float x, float y, int period = 0) const {
        int xi = FloorI(x), yi = FloorI(y);
        float xf = x - xi, yf = y - yi;
        float u = Fade(xf), v = Fade(yf);
        const int x0 = Wrap(xi, period), x1 = Wrap(xi + 1, period), y0 = Wrap(yi, period), y1 = Wrap(yi + 1, period);
        float n00 = G2(Hash(x0, y0), xf, yf),         n10 = G2(Hash(x1, y0), xf - 1, yf);
        float n01 = G2(Hash(x0, y1), xf, yf - 1), n11 = G2(Hash(x1, y1), xf - 1, yf - 1);
        return Clamp1(Lerp(Lerp(n00, n10, u), Lerp(n01, n11, u), v));
    }
    float Perlin3(float x, float y, float z, int period = 0) const {
        int xi = FloorI(x), yi = FloorI(y), zi = FloorI(z);
        float xf = x - xi, yf = y - yi, zf = z - zi;
        float u = Fade(xf), v = Fade(yf), w = Fade(zf);
        float n[2][2][2];
        for (int dz = 0; dz < 2; ++dz) for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx)
            n[dz][dy][dx] = G3(Hash(Wrap(xi + dx, period), Wrap(yi + dy, period), Wrap(zi + dz, period)), xf - dx, yf - dy, zf - dz);
        float x00 = Lerp(n[0][0][0], n[0][0][1], u), x10 = Lerp(n[0][1][0], n[0][1][1], u);
        float x01 = Lerp(n[1][0][0], n[1][0][1], u), x11 = Lerp(n[1][1][0], n[1][1][1], u);
        return Clamp1(Lerp(Lerp(x00, x10, v), Lerp(x01, x11, v), w));
    }

    // ---- simplex-lattice noise ----
    // Written from the idea only (Perlin's simplex grid): skew space so the integer lattice cubes split into
    // simplices, find the simplex around the point by ranking its fractional parts, and add one radial kernel
    // times a gradient for each of the simplex's D + 1 corners. Our own structure and our own numbers, each worked
    // out and checked by TestNoise in tests/test_math_geometry.cpp:
    //   - kernel (r^2 - d^2)^3 with r^2 = 1/2: the smallest distance^2 from a point to a lattice corner outside its
    //     own simplex is exactly 1/2 in 2D and in 3D (measured over random points), so a corner's kernel is zero
    //     before any other simplex begins and the noise is continuous; the cube makes it twice differentiable;
    //   - gradients: 16 unit directions at odd multiples of 11.25 degrees (2D) and the 12 icosahedron vertices
    //     (0, +-1, +-phi) and their cyclic shifts, normalised (3D);
    //   - output scale 1 / (largest corner sum when every corner takes its best gradient), found by search:
    //     0.030176 in 2D and 0.024307 in 3D, so 33 and 41 (rounded down) keep the result inside [-1, 1].
    float Simplex2(float x, float y) const { const float p[2] = {x, y}; return SimplexLattice<2>(p, 33.0f); }
    float Simplex3(float x, float y, float z) const { const float p[3] = {x, y, z}; return SimplexLattice<3>(p, 41.0f); }

    // ---- Worley / cellular ----
    /// `jitter` 0 = points on a regular lattice, 1 = fully random inside each cell.
    WorleyResult Worley2(float x, float y, float jitter = 1.0f) const {
        int xi = FloorI(x), yi = FloorI(y);
        WorleyResult r; float f1 = 1e30f, f2 = 1e30f; std::uint32_t best = 0;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            int cx = xi + dx, cy = yi + dy;
            std::uint32_t h = Hash(cx, cy, 0x51ED);
            float px = cx + 0.5f + (U(h) - 0.5f) * jitter;
            float py = cy + 0.5f + (U(h * 0x9E3779B1u + 0x7F4A7C15u) - 0.5f) * jitter;
            float d = (x - px) * (x - px) + (y - py) * (y - py);
            if (d < f1) { f2 = f1; f1 = d; best = h; } else if (d < f2) f2 = d;
        }
        r.f1 = Mathf::Sqrt(f1); r.f2 = Mathf::Sqrt(f2); r.id = U(best ^ 0xA5A5A5A5u);
        return r;
    }
    /// `period` > 0: the cells repeat every `period` units (as Perlin3's).
    WorleyResult Worley3(float x, float y, float z, float jitter = 1.0f, int period = 0) const {
        int xi = FloorI(x), yi = FloorI(y), zi = FloorI(z);
        WorleyResult r; float f1 = 1e30f, f2 = 1e30f; std::uint32_t best = 0;
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            int cx = xi + dx, cy = yi + dy, cz = zi + dz;
            std::uint32_t h = Hash(Wrap(cx, period), Wrap(cy, period), Wrap(cz, period));
            std::uint32_t h2 = h * 0x9E3779B1u + 0x7F4A7C15u, h3 = h2 * 0x9E3779B1u + 0x7F4A7C15u;
            float px = cx + 0.5f + (U(h) - 0.5f) * jitter;
            float py = cy + 0.5f + (U(h2) - 0.5f) * jitter;
            float pz = cz + 0.5f + (U(h3) - 0.5f) * jitter;
            float d = (x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz);
            if (d < f1) { f2 = f1; f1 = d; best = h; } else if (d < f2) f2 = d;
        }
        r.f1 = Mathf::Sqrt(f1); r.f2 = Mathf::Sqrt(f2); r.id = U(best ^ 0xA5A5A5A5u);
        return r;
    }

    // ---- selectable basis + layering ----
    float Sample2(NoiseType t, float x, float y) const {
        return t == NoiseType::Perlin ? Perlin2(x, y) : t == NoiseType::Simplex ? Simplex2(x, y) : Value2(x, y);
    }
    float Sample3(NoiseType t, float x, float y, float z) const {
        return t == NoiseType::Perlin ? Perlin3(x, y, z) : t == NoiseType::Simplex ? Simplex3(x, y, z) : Value3(x, y, z);
    }

    /// Fractal Brownian motion, normalised to [-1, 1].
    float Fbm2(NoiseType t, float x, float y, const FractalParams& p = {}) const {
        return Layer2(t, x, y, p, 0);
    }
    float Fbm3(NoiseType t, float x, float y, float z, const FractalParams& p = {}) const {
        return Layer3(t, x, y, z, p, 0);
    }
    /// Ridged multifractal: sharp crests where the base noise crosses zero. [0, 1].
    float Ridged2(NoiseType t, float x, float y, const FractalParams& p = {}) const {
        return Layer2(t, x, y, p, 1);
    }
    float Ridged3(NoiseType t, float x, float y, float z, const FractalParams& p = {}) const {
        return Layer3(t, x, y, z, p, 1);
    }
    /// Sum of |noise| octaves (billowy / cloud-like creases). [0, 1].
    float Turbulence2(NoiseType t, float x, float y, const FractalParams& p = {}) const {
        return Layer2(t, x, y, p, 2);
    }
    float Turbulence3(NoiseType t, float x, float y, float z, const FractalParams& p = {}) const {
        return Layer3(t, x, y, z, p, 2);
    }

private:
    static int FloorI(float v) { return (int)Mathf::Floor(v); }
    static int Wrap(int v, int period) { return period > 0 ? ((v % period) + period) % period : v; }
    static float Fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
    static float Lerp(float a, float b, float t) { return a + (b - a) * t; }
    static float Clamp1(float v) { return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v); }
    static float U(std::uint32_t h) { return (h >> 8) * (1.0f / 16777216.0f); }
    float V(int x, int y, int z) const { return Hash01(x, y, z) * 2.0f - 1.0f; }

    static float G2(std::uint32_t h, float x, float y) {
        static const float g[8][2] = {{1,1},{-1,1},{1,-1},{-1,-1},{1,0},{-1,0},{0,1},{0,-1}};
        const float* a = g[h & 7u];
        return a[0] * x + a[1] * y;
    }
    static float G3(std::uint32_t h, float x, float y, float z) {
        static const float g[12][3] = {{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},{1,0,1},{-1,0,1},
                                       {1,0,-1},{-1,0,-1},{0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1}};
        const float* a = g[(h >> 3) % 12u];
        return a[0] * x + a[1] * y + a[2] * z;
    }

    // Gradient of the simplex-lattice noise at one corner, dotted with the offset d from that corner.
    static float SimplexGrad(std::uint32_t h, const float* d, int dims) {
        if (dims == 2) {
            // cos and sin of 11.25 and 33.75 degrees; swap and signs give the other 14 directions.
            const bool wide = (h >> 7) & 1u;
            float gx = wide ? 0.83146961f : 0.98078528f, gy = wide ? 0.55557023f : 0.19509032f;
            if ((h >> 6) & 1u) { const float t = gx; gx = gy; gy = t; }
            if ((h >> 4) & 1u) gx = -gx;
            if ((h >> 5) & 1u) gy = -gy;
            return gx * d[0] + gy * d[1];
        }
        // 1 / sqrt(1 + phi^2) and phi / sqrt(1 + phi^2), phi the golden ratio.
        const std::uint32_t k = (h >> 4) % 12u;
        float g[3] = {0.0f, (k & 1u) ? -0.52573111f : 0.52573111f, (k & 2u) ? -0.85065081f : 0.85065081f};
        const int shift = (int)(k >> 2);       // 0, 1 or 2: rotate the axes
        return g[(3 - shift) % 3] * d[0] + g[(4 - shift) % 3] * d[1] + g[(5 - shift) % 3] * d[2];
    }
    template <int D>
    float SimplexLattice(const float* p, float scale) const {
        const float root = D == 2 ? 1.7320508f : 2.0f;            // sqrt(D + 1)
        const float skew = (root - 1.0f) / D, unskew = (1.0f - 1.0f / root) / D;
        float sum = 0.0f;
        for (int a = 0; a < D; ++a) sum += p[a];
        int cell[D], cellSum = 0, rank[D];
        float frac[D], off[D];
        for (int a = 0; a < D; ++a) {
            cell[a] = FloorI(p[a] + sum * skew);
            frac[a] = p[a] + sum * skew - (float)cell[a];
            cellSum += cell[a];
        }
        // Offset from the cell's first corner, back in unskewed space.
        for (int a = 0; a < D; ++a) off[a] = p[a] - (float)cell[a] + (float)cellSum * unskew;
        // Axis with the largest fractional part steps first (ties: lower axis first).
        for (int a = 0; a < D; ++a) {
            rank[a] = 0;
            for (int b = 0; b < D; ++b)
                if (frac[b] > frac[a] || (frac[b] == frac[a] && b < a)) ++rank[a];
        }
        float total = 0.0f;
        for (int c = 0; c <= D; ++c) {                            // corner c has taken c steps
            int at[3] = {0, 0, 0};
            float d[3] = {0.0f, 0.0f, 0.0f}, len2 = 0.0f;
            for (int a = 0; a < D; ++a) {
                const int step = rank[a] < c ? 1 : 0;
                at[a] = cell[a] + step;
                d[a] = off[a] - (float)step + (float)c * unskew;
                len2 += d[a] * d[a];
            }
            const float w = 0.5f - len2;
            if (w <= 0.0f) continue;
            total += w * w * w * SimplexGrad(Hash(at[0], at[1], at[2]), d, D);
        }
        return Clamp1(total * scale);
    }

    // mode 0 fbm, 1 ridged, 2 turbulence
    static float Combine(float n, int mode, float& weight) {
        if (mode == 0) return n;
        if (mode == 2) return n < 0 ? -n : n;
        float s = 1.0f - (n < 0 ? -n : n);   // ridged: crest at the zero crossing
        s *= s;
        float out = s * weight;
        weight = Mathf::Clamp01(out * 2.0f);
        return out;
    }
    float Layer2(NoiseType t, float x, float y, const FractalParams& p, int mode) const {
        float sum = 0, amp = 1, norm = 0, freq = 1, weight = 1;
        int oct = p.octaves < 1 ? 1 : (p.octaves > 16 ? 16 : p.octaves);
        for (int o = 0; o < oct; ++o) {
            // A per-octave offset keeps octaves from lining up on the lattice origin.
            float off = o * 17.37f;
            sum += Combine(Sample2(t, x * freq + off, y * freq - off), mode, weight) * amp;
            norm += amp; amp *= p.gain; freq *= p.lacunarity;
        }
        return norm > 0 ? sum / norm : 0.0f;
    }
    float Layer3(NoiseType t, float x, float y, float z, const FractalParams& p, int mode) const {
        float sum = 0, amp = 1, norm = 0, freq = 1, weight = 1;
        int oct = p.octaves < 1 ? 1 : (p.octaves > 16 ? 16 : p.octaves);
        for (int o = 0; o < oct; ++o) {
            float off = o * 17.37f;
            sum += Combine(Sample3(t, x * freq + off, y * freq - off, z * freq + off * 0.5f), mode, weight) * amp;
            norm += amp; amp *= p.gain; freq *= p.lacunarity;
        }
        return norm > 0 ? sum / norm : 0.0f;
    }

    std::uint32_t m_seed;
};

} // namespace okay
