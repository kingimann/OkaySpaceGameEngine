#pragma once
// ---------------------------------------------------------------------------
// ProcTexture — built-in procedural textures, generated in code (no files).
// Use them anywhere a texture path goes by name:
//
//   proc:checker  proc:grid   proc:brick  proc:wood   proc:stone  proc:tiles
//   proc:marble   proc:metal  proc:noise  proc:grass  proc:sand   proc:lava
//
// GetCachedTexture() recognizes the "proc:" prefix and generates the image on
// first use, so they work in the editor, every GPU renderer and the shipped
// player, and serialize as plain texture strings. All textures are 256x256,
// seamlessly tileable (noise wraps), and deterministic (same every run).
// proctex_detail::Noise3 is the noise in space (gradient and cellular) the
// layered materials (Modeling/MaterialLayers.hpp) lay on a model.
// ---------------------------------------------------------------------------
#include "okay/Graphics/Image.hpp"
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace okay {

namespace proctex_detail {

// Deterministic integer hash -> [0,1). Wrapped by `period` for tileability.
inline float Hash01(int x, int y, int period, std::uint32_t seed = 0) {
    x &= period - 1; y &= period - 1;                       // period must be a power of two
    std::uint32_t h = (std::uint32_t)x * 374761393u + (std::uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777216.0f;
}

// Tileable value noise at integer lattice `period`, sampled at (u,v) in [0,1).
inline float ValueNoise(float u, float v, int period, std::uint32_t seed = 0) {
    float fx = u * period, fy = v * period;
    int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    float tx = fx - ix, ty = fy - iy;
    tx = tx * tx * (3.0f - 2.0f * tx);                      // smoothstep
    ty = ty * ty * (3.0f - 2.0f * ty);
    float a = Hash01(ix, iy, period, seed),     b = Hash01(ix + 1, iy, period, seed);
    float c = Hash01(ix, iy + 1, period, seed), d = Hash01(ix + 1, iy + 1, period, seed);
    return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

// Fractal (4-octave) tileable noise in [0,1].
inline float Fbm(float u, float v, int basePeriod, std::uint32_t seed = 0) {
    float sum = 0.0f, amp = 0.5f, tot = 0.0f;
    int p = basePeriod;
    for (int o = 0; o < 4; ++o) {
        sum += ValueNoise(u, v, p, seed + o * 101u) * amp;
        tot += amp; amp *= 0.5f; p *= 2;
    }
    return sum / tot;
}

// Tileable Worley/cellular noise: distance to the nearest feature point of a
// wrapped `period` x `period` cell grid, normalized so ~1 = cell centre spans.
// `outF2` (optional) receives the SECOND-nearest distance — (F2-F1) is ~0 on
// the border between two cells, which draws connected joints (cobblestones).
// `outCell` (optional) receives a per-cell random in [0,1) for tinting.
inline float Worley(float u, float v, int period, std::uint32_t seed = 0,
                    float* outF2 = nullptr, float* outCell = nullptr) {
    float fx = u * period, fy = v * period;
    int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    float best = 8.0f, second = 8.0f, cell = 0.0f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            int cx = ix + dx, cy = iy + dy;
            float px = cx + Hash01(cx, cy, period, seed);
            float py = cy + Hash01(cx, cy, period, seed + 7u);
            float ddx = fx - px, ddy = fy - py;
            float d = std::sqrt(ddx * ddx + ddy * ddy);
            if (d < best) { second = best; best = d; cell = Hash01(cx, cy, period, seed + 13u); }
            else if (d < second) second = d;
        }
    if (outF2) *outF2 = second > 1.5f ? 1.5f : second;
    if (outCell) *outCell = cell;
    return best > 1.0f ? 1.0f : best;
}

// ---- Noise in space (3D), for patterns laid on a model by its surface places, so they run on across the cuts of
// its picture wrap. Written from the papers, our own code:
//   Gradient noise: Ken Perlin, "An Image Synthesizer" (SIGGRAPH 1985) and "Improving Noise" (SIGGRAPH 2002): a
//   pseudo-random gradient at every whole-number point, chosen from the twelve directions to the edges of a cube; the
//   value at a place is the blend of each of the eight surrounding gradients dotted with the offset from its point,
//   weighted by the curve 6t^5 - 15t^4 + 10t^3 (flat first and second derivative at 0 and 1). The permutation is our
//   own, shuffled from `seed` with our hash (no table from the paper). Result about -1..1.
//   Cellular noise: Steven Worley, "A Cellular Texture Basis Function" (SIGGRAPH 1996): one feature point at a
//   pseudo-random place in every unit cube; F1 and F2 are the distances to the nearest and second-nearest point.
struct Noise3 {
    std::uint8_t perm[512];
    explicit Noise3(std::uint32_t seed = 0) {
        for (int i = 0; i < 256; ++i) perm[i] = (std::uint8_t)i;
        std::uint32_t h = seed * 2654435761u + 0x9E3779B9u;
        for (int i = 255; i > 0; --i) {   // Fisher-Yates shuffle with our integer hash
            h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
            const int j = (int)(h % (std::uint32_t)(i + 1));
            const std::uint8_t t = perm[i]; perm[i] = perm[j]; perm[j] = t;
        }
        for (int i = 0; i < 256; ++i) perm[256 + i] = perm[i];
    }
    static float Fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
    static float Grad(int h, float x, float y, float z) {
        // The twelve cube-edge directions (two of the three axes, each + or -), picked by the low four bits.
        switch (h & 15) {
            case 0: return x + y;   case 1: return -x + y;  case 2: return x - y;   case 3: return -x - y;
            case 4: return x + z;   case 5: return -x + z;  case 6: return x - z;   case 7: return -x - z;
            case 8: return y + z;   case 9: return -y + z;  case 10: return y - z;  case 11: return -y - z;
            case 12: return x + y;  case 13: return -y + z; case 14: return -x + y; default: return -y - z;
        }
    }
    int Hash3(int x, int y, int z) const { return perm[perm[perm[x & 255] + (y & 255)] + (z & 255)]; }
    /// Gradient noise at (x, y, z), about -1..1, 0 at every whole-number point.
    float Gradient(float x, float y, float z) const {
        const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
        const int X = (int)fx, Y = (int)fy, Z = (int)fz;
        x -= fx; y -= fy; z -= fz;
        const float u = Fade(x), v = Fade(y), w = Fade(z);
        auto L = [](float a, float b, float t) { return a + (b - a) * t; };
        return L(L(L(Grad(Hash3(X, Y, Z), x, y, z), Grad(Hash3(X + 1, Y, Z), x - 1, y, z), u),
                   L(Grad(Hash3(X, Y + 1, Z), x, y - 1, z), Grad(Hash3(X + 1, Y + 1, Z), x - 1, y - 1, z), u), v),
                 L(L(Grad(Hash3(X, Y, Z + 1), x, y, z - 1), Grad(Hash3(X + 1, Y, Z + 1), x - 1, y, z - 1), u),
                   L(Grad(Hash3(X, Y + 1, Z + 1), x, y - 1, z - 1), Grad(Hash3(X + 1, Y + 1, Z + 1), x - 1, y - 1, z - 1), u), v), w);
    }
    /// `octaves` of gradient noise, each twice the frequency and half the strength, mapped to 0..1.
    float Fractal(float x, float y, float z, int octaves = 4) const {
        float sum = 0, amp = 1, tot = 0, f = 1;
        for (int o = 0; o < octaves; ++o) {
            sum += Gradient(x * f + 17.3f * o, y * f - 9.1f * o, z * f + 5.7f * o) * amp;
            tot += amp; amp *= 0.5f; f *= 2.0f;
        }
        const float v = 0.5f + 0.5f * sum / tot * 1.4f;
        return v < 0 ? 0 : (v > 1 ? 1 : v);
    }
    /// Cellular noise: F1 (returned) and F2 (in `f2`) in cell units, and a 0..1 random per nearest cell (`cell`).
    float Cellular(float x, float y, float z, float* f2 = nullptr, float* cell = nullptr) const {
        const int X = (int)std::floor(x), Y = (int)std::floor(y), Z = (int)std::floor(z);
        float best = 1e9f, second = 1e9f, id = 0;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int cx = X + dx, cy = Y + dy, cz = Z + dz;
                    const int h = Hash3(cx, cy, cz);
                    const float px = cx + perm[(h + 1) & 255] / 255.0f, py = cy + perm[(h + 2) & 255] / 255.0f, pz = cz + perm[(h + 3) & 255] / 255.0f;
                    const float d = std::sqrt((x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz));
                    if (d < best) { second = best; best = d; id = perm[(h + 4) & 255] / 255.0f; }
                    else if (d < second) second = d;
                }
        if (f2) *f2 = second;
        if (cell) *cell = id;
        return best;
    }
};

inline Color Lerp(const Color& a, const Color& b, float t) {
    return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                 a.b + (b.b - a.b) * t, 1.0f);
}

} // namespace proctex_detail

/// Names of every built-in procedural texture (for editor pickers), "proc:"-less.
inline const std::vector<std::string>& ProcTextureNames() {
    static const std::vector<std::string> names = {
        "checker", "grid", "brick", "wood", "stone", "tiles",
        "marble", "metal", "noise", "grass", "sand", "lava", "water_normal",
    };
    return names;
}

/// Generate a built-in procedural texture by its "proc:<name>" id (or bare
/// name). Returns an empty Image for unknown names.
inline Image GenerateProcTexture(const std::string& id) {
    using namespace proctex_detail;
    std::string name = id.rfind("proc:", 0) == 0 ? id.substr(5) : id;
    const int S = 256;
    Image img(S, S);

    auto forEach = [&](auto&& pixel) {
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x)
                img.SetPixel(x, y, pixel((x + 0.5f) / S, (y + 0.5f) / S, x, y));
    };

    if (name == "checker") {
        forEach([&](float, float, int x, int y) {
            bool a = ((x / 32) + (y / 32)) & 1;
            return a ? Color(0.82f, 0.82f, 0.84f, 1) : Color(0.32f, 0.33f, 0.36f, 1);
        });
    } else if (name == "grid") {
        forEach([&](float, float, int x, int y) {
            bool line = (x % 32) < 2 || (y % 32) < 2;
            return line ? Color(0.25f, 0.28f, 0.33f, 1) : Color(0.87f, 0.88f, 0.90f, 1);
        });
    } else if (name == "brick") {
        forEach([&](float u, float v, int, int) {
            const float bw = 1.0f / 4.0f, bh = 1.0f / 8.0f;   // 4x8 bricks
            int row = (int)(v / bh);
            float uu = u + (row & 1 ? bw * 0.5f : 0.0f);      // stagger odd rows
            float fx = std::fmod(uu, bw) / bw, fy = std::fmod(v, bh) / bh;
            bool mortar = fx < 0.06f || fy < 0.12f;
            if (mortar) return Color(0.75f, 0.73f, 0.70f, 1);
            int bx = (int)(uu / bw), by = row;
            float tint = 0.85f + 0.3f * Hash01(bx, by, 16);   // per-brick variation
            float n = 0.92f + 0.16f * Fbm(u, v, 32, 5u);      // surface roughness
            return Color(0.62f * tint * n, 0.30f * tint * n, 0.24f * tint * n, 1);
        });
    } else if (name == "wood") {
        forEach([&](float u, float v, int, int) {
            const int planks = 4;
            int plank = (int)(u * planks);
            float pu = u * planks - plank;
            float tint = 0.85f + 0.3f * Hash01(plank, 3, 8);          // per-plank tone
            float grain = std::sin((v * 24.0f + Fbm(u, v, 8, 11u) * 6.0f) * 3.14159f);
            float g = 0.82f + 0.14f * grain;
            if (pu < 0.03f) g *= 0.55f;                                // plank seam
            return Color(0.55f * tint * g, 0.36f * tint * g, 0.20f * tint * g, 1);
        });
    } else if (name == "stone") {
        forEach([&](float u, float v, int, int) {
            float f2, cell;
            float f1 = Worley(u, v, 6, 3u, &f2, &cell);
            float edge = f2 - f1;                                      // ~0 on cell borders
            float joint = edge < 0.08f ? 0.45f + edge * 4.0f : 1.0f;   // connected mortar lines
            float dome = 1.0f - 0.25f * f1;                            // stones bulge in the middle
            float tint = 0.82f + 0.3f * cell;                          // per-stone tone
            float n = 0.88f + 0.2f * Fbm(u, v, 32, 9u);
            float b = 0.60f * joint * dome * tint * n;
            return Color(b, b * 1.0f, b * 1.04f, 1);
        });
    } else if (name == "tiles") {
        forEach([&](float u, float v, int, int) {
            const int n = 8;
            float fx = std::fmod(u * n, 1.0f), fy = std::fmod(v * n, 1.0f);
            if (fx < 0.05f || fy < 0.05f) return Color(0.30f, 0.31f, 0.33f, 1);   // grout
            int tx = (int)(u * n), ty = (int)(v * n);
            float t = 0.85f + 0.25f * Hash01(tx, ty, n);
            return Color(0.62f * t, 0.72f * t, 0.74f * t, 1);
        });
    } else if (name == "marble") {
        forEach([&](float u, float v, int, int) {
            float vein = std::sin((u * 6.0f + Fbm(u, v, 8, 21u) * 5.0f) * 3.14159f);
            float m = 0.72f + 0.26f * vein * vein;                     // bright field, dark veins
            return Color(m, m * 0.99f, m * 1.02f, 1);
        });
    } else if (name == "metal") {
        forEach([&](float u, float v, int, int y) {
            float streak = 0.85f + 0.15f * ValueNoise(u * 0.02f, v, 128, 31u);   // horizontal brushing
            float n = 0.96f + 0.08f * Hash01((int)(u * 256), y, 256, 12u);
            float b = 0.62f * streak * n;
            return Color(b, b * 1.02f, b * 1.08f, 1);
        });
    } else if (name == "noise") {
        forEach([&](float u, float v, int, int) {
            float n = Fbm(u, v, 8, 42u);
            return Color(n, n, n, 1);
        });
    } else if (name == "water_normal") {
        // A tileable ripple NORMAL map for the Water component (RGB = tangent-space normal, blue is up).
        // Heights are fractal noise; the slope comes from wrapped neighbour differences, so it tiles.
        std::vector<float> h((std::size_t)S * S);
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) h[(std::size_t)y * S + x] = Fbm((x + 0.5f) / S, (y + 0.5f) / S, 8, 91u);
        forEach([&](float, float, int x, int y) {
            const float l = h[(std::size_t)y * S + ((x + S - 1) % S)], r = h[(std::size_t)y * S + ((x + 1) % S)];
            const float d = h[(std::size_t)((y + S - 1) % S) * S + x], u = h[(std::size_t)((y + 1) % S) * S + x];
            float nx = (l - r) * 9.0f, ny = (d - u) * 9.0f, nz = 1.0f;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= len; ny /= len; nz /= len;
            return Color(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, nz * 0.5f + 0.5f, 1);
        });
    } else if (name == "grass") {
        forEach([&](float u, float v, int, int) {
            float n = Fbm(u, v, 16, 51u);
            float blades = 0.85f + 0.3f * ValueNoise(u, v * 0.05f, 128, 52u);   // vertical strands
            return Color(0.20f * blades * (0.7f + 0.5f * n),
                         0.45f * blades * (0.75f + 0.5f * n),
                         0.16f * blades * (0.7f + 0.4f * n), 1);
        });
    } else if (name == "sand") {
        forEach([&](float u, float v, int, int) {
            float dune = 0.9f + 0.1f * std::sin((u * 5.0f + Fbm(u, v, 4, 61u) * 2.0f) * 6.2832f);
            float grainy = 0.92f + 0.16f * Fbm(u, v, 64, 62u);
            return Color(0.78f * dune * grainy, 0.68f * dune * grainy, 0.48f * dune * grainy, 1);
        });
    } else if (name == "lava") {
        forEach([&](float u, float v, int, int) {
            float w = Worley(u, v, 8, 71u);
            float glow = w > 0.75f ? 1.0f : Fbm(u, v, 16, 72u) * 0.25f;  // bright cracks
            return Color(0.25f + 0.75f * glow, 0.08f + 0.55f * glow * glow, 0.05f + 0.1f * glow, 1);
        });
    } else {
        return Image();   // unknown name
    }
    return img;
}

} // namespace okay
