#include "okay/Components/Terrain.hpp"
#include "okay/Render/MeshNormals.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Graphics/Image.hpp"

#include "okay/Render/SoftwareRenderer.hpp"

#include <atomic>
#include <cmath>
#include <algorithm>
#include <cstdlib>

namespace okay {

namespace {

// Cells the brush can touch, padded by one so rounding can't skip a sample the
// old whole-grid walk would have edited. Callers still reject d > radius.
void BrushSpan(const Terrain& t, float localX, float localZ, float radius,
               int& x0, int& z0, int& x1, int& z1) {
    const int dim = t.Dim();
    const float cell = t.CellSize();
    const float half = t.size * 0.5f;
    if (dim <= 0) { x0 = z0 = 0; x1 = z1 = -1; return; }
    if (!(cell > 1e-8f)) { x0 = z0 = 0; x1 = z1 = dim - 1; return; }
    x0 = (int)std::floor((localX - radius + half) / cell) - 1;
    x1 = (int)std::ceil ((localX + radius + half) / cell) + 1;
    z0 = (int)std::floor((localZ - radius + half) / cell) - 1;
    z1 = (int)std::ceil ((localZ + radius + half) / cell) + 1;
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 >= dim) x1 = dim - 1;
    if (z1 >= dim) z1 = dim - 1;
}

} // namespace

void Terrain::ForgetFloor() { floorCaptured_ = false; }

void Terrain::CaptureFloor() {
    if (digDepth < 0.0f || floorCaptured_) return;
    float lo = 0.0f, hi = 0.0f;
    HeightRange(lo, hi);
    floorY_ = lo - digDepth;
    floorCaptured_ = true;
}

void Terrain::ClampFloor(float& h) const {
    if (digDepth < 0.0f || !floorCaptured_) return;
    if (h < floorY_) h = floorY_;
}

Terrain::Terrain() {
    static std::atomic<unsigned> counter{0};
    const unsigned id = ++counter;
    splatName_ = "@terrainsplat:" + std::to_string(id);
    weightsName_ = "@terrainweights:" + std::to_string(id);
    Resize(resolution);
}

// The grid is resampled, not cleared (#888 finding 146): every new vertex reads the old grid
// bilinearly at the same place on the terrain (0..1 across it), so sculpting survives a resolution
// change. Painted layer weights are resampled the same way and kept summing to 255.
void Terrain::Resize(int res) {
    if (res < 1) res = 1;
    const int oldRes = resolution;
    const std::size_t oldDim = (std::size_t)oldRes + 1, oldN = oldDim * oldDim;
    const bool keepHeights = oldRes >= 1 && heights.size() == oldN;
    const std::size_t L = layers.size();
    const bool keepSplat = keepHeights && L > 0 && splat.size() == oldN * L;
    std::vector<float> oldH; oldH.swap(heights);
    std::vector<std::uint8_t> oldS; if (keepSplat) oldS.swap(splat);
    resolution = res;
    const std::size_t dim = (std::size_t)Dim(), n = dim * dim;
    heights.assign(n, 0.0f);
    if (keepHeights) {
        // Where new index i lands on the old grid: cell c0, next cell c1, fraction f.
        std::vector<int> c0(dim), c1(dim); std::vector<float> f(dim);
        for (std::size_t i = 0; i < dim; ++i) {
            const double p = (double)i * oldRes / res;
            int a = (int)std::floor(p);
            if (a < 0) a = 0;
            if (a > oldRes) a = oldRes;
            c0[i] = a; c1[i] = a < oldRes ? a + 1 : a;
            f[i] = (float)(p - a);
            if (f[i] < 0.0f) f[i] = 0.0f;
            if (f[i] > 1.0f) f[i] = 1.0f;
        }
        auto at = [&](const auto& v, std::size_t base, int x, int z) { return (float)v[base + (std::size_t)z * oldDim + (std::size_t)x]; };
        auto bilerp = [&](const auto& v, std::size_t base, std::size_t x, std::size_t z) {
            const float top = at(v, base, c0[x], c0[z]) + (at(v, base, c1[x], c0[z]) - at(v, base, c0[x], c0[z])) * f[x];
            const float bot = at(v, base, c0[x], c1[z]) + (at(v, base, c1[x], c1[z]) - at(v, base, c0[x], c1[z])) * f[x];
            return top + (bot - top) * f[z];
        };
        for (std::size_t z = 0; z < dim; ++z)
            for (std::size_t x = 0; x < dim; ++x) heights[z * dim + x] = bilerp(oldH, 0, x, z);
        if (keepSplat) {
            splat.assign(n * L, 0);
            std::vector<int> w(L);
            for (std::size_t z = 0; z < dim; ++z)
                for (std::size_t x = 0; x < dim; ++x) {
                    int sum = 0; std::size_t big = 0;
                    for (std::size_t k = 0; k < L; ++k) {
                        w[k] = (int)std::lround(bilerp(oldS, k * oldN, x, z));
                        if (w[k] < 0) w[k] = 0;
                        if (w[k] > 255) w[k] = 255;
                        sum += w[k];
                        if (w[k] > w[big]) big = k;
                    }
                    if (sum <= 0) { w.assign(L, 0); w[0] = 255; }
                    else w[big] += 255 - sum;   // rounding left over goes to the strongest layer
                    if (w[big] < 0) w[big] = 0;
                    for (std::size_t k = 0; k < L; ++k) splat[k * n + z * dim + x] = (std::uint8_t)w[k];
                }
            splatSized_ = 0;
        }
    }
    ForgetFloor();
    if (!keepSplat) ResetSplat();
}

float Terrain::GetHeight(int x, int z) const {
    if (x < 0 || z < 0 || x >= Dim() || z >= Dim()) return 0.0f;
    return heights[(std::size_t)z * Dim() + x];
}

void Terrain::SetHeight(int x, int z, float h) {
    if (x < 0 || z < 0 || x >= Dim() || z >= Dim()) return;
    heights[(std::size_t)z * Dim() + x] = h;
}

void Terrain::Flatten(float h) {
    for (auto& v : heights) v = h;
    ForgetFloor();
}

void Terrain::Smooth() {
    std::vector<float> out = heights;
    for (int z = 0; z < Dim(); ++z)
        for (int x = 0; x < Dim(); ++x) {
            float sum = 0.0f; int n = 0;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nz < 0 || nx >= Dim() || nz >= Dim()) continue;
                    sum += GetHeight(nx, nz); ++n;
                }
            out[(std::size_t)z * Dim() + x] = n ? sum / n : GetHeight(x, z);
        }
    heights.swap(out);
    ForgetFloor();
}

void Terrain::Randomize(float amount, unsigned seed) {
    Random rng(seed);
    for (auto& v : heights) v += rng.Range(-amount, amount);
    ForgetFloor();
}

void Terrain::Hills(int count, float maxHeight, unsigned seed) {
    Random rng(seed);
    for (int i = 0; i < count; ++i) {
        float cx = rng.Range(0.0f, (float)resolution);
        float cz = rng.Range(0.0f, (float)resolution);
        float r  = rng.Range(resolution * 0.08f, resolution * 0.3f);
        float h  = rng.Range(maxHeight * 0.3f, maxHeight);
        for (int z = 0; z < Dim(); ++z)
            for (int x = 0; x < Dim(); ++x) {
                float dx = x - cx, dz = z - cz;
                float d2 = dx * dx + dz * dz;
                float falloff = std::exp(-d2 / (2.0f * r * r));   // gaussian bump
                heights[(std::size_t)z * Dim() + x] += h * falloff;
            }
    }
    ForgetFloor();
}

// --- Fractal value noise (Perlin-like): smooth, tileable-ish hills in [0,1]. ---
static float ValueNoise(float x, float z, unsigned seed) {
    int xi = (int)std::floor(x), zi = (int)std::floor(z);
    float xf = x - xi, zf = z - zi;
    auto r = [&](int a, int b) {
        unsigned h = seed + 0x9E3779B9u;
        h ^= (unsigned)a * 0x85EBCA6Bu; h = (h ^ (h >> 13)) * 0xC2B2AE35u;
        h ^= (unsigned)b * 0x27D4EB2Fu; h = (h ^ (h >> 16));
        return (h & 0xFFFFu) / 65535.0f;
    };
    float u = xf * xf * (3.0f - 2.0f * xf), v = zf * zf * (3.0f - 2.0f * zf);
    float a = r(xi, zi), b = r(xi + 1, zi), c = r(xi, zi + 1), d = r(xi + 1, zi + 1);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}
static float Fractal(float x, float z, int octaves, unsigned seed) {
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int o = 0; o < octaves; ++o) {
        sum += ValueNoise(x * freq, z * freq, seed + (unsigned)o * 1013u) * amp;
        norm += amp; amp *= 0.5f; freq *= 2.0f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;   // [0,1]
}

// Ridged multifractal: folds each octave into a sharp crease (1-|2n-1|) and
// squares it, so peaks become knife-edge ridgelines instead of rounded blobs —
// the look of real eroded mountain ranges and canyon walls.
static float RidgedFractal(float x, float z, int octaves, unsigned seed) {
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int o = 0; o < octaves; ++o) {
        float n = ValueNoise(x * freq, z * freq, seed + (unsigned)o * 1013u);
        float r = 1.0f - std::fabs(2.0f * n - 1.0f);   // crease at the midline
        r *= r;                                         // sharpen the ridge
        sum += r * amp;
        norm += amp; amp *= 0.5f; freq *= 2.0f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;   // [0,1]
}

// Domain warp: perturb the sample coordinates by a low-frequency noise field so
// straight features bend and meander, killing the grid-aligned regularity of raw
// fBm and giving organic, weather-beaten shapes.
static void DomainWarp(float& x, float& z, unsigned seed, float amount) {
    float wx = Fractal(x * 0.5f + 11.3f, z * 0.5f + 7.1f, 2, seed ^ 0xA53Cu) - 0.5f;
    float wz = Fractal(x * 0.5f + 3.7f,  z * 0.5f + 19.9f, 2, seed ^ 0x91E7u) - 0.5f;
    x += wx * amount;
    z += wz * amount;
}

void Terrain::Generate(int type, float amplitude, float frequency, int octaves, unsigned seed) {
    ForgetFloor();
    if (octaves < 1) octaves = 1;
    const int dim = Dim();
    const float cx = (dim - 1) * 0.5f, cz = (dim - 1) * 0.5f;
    const float maxr = std::sqrt(cx * cx + cz * cz) + 1e-3f;
    for (int z = 0; z < dim; ++z)
        for (int x = 0; x < dim; ++x) {
            float fx = (float)x / resolution * frequency;
            float fz = (float)z / resolution * frequency;
            float n = Fractal(fx, fz, octaves, seed);     // [0,1]
            float h = 0.0f;
            switch (type) {
                case 0:  h = std::pow(n, 1.6f) * amplitude; break;            // Mountains (sharp peaks)
                case 1:  h = n * amplitude * 0.6f; break;                     // Hills (rolling)
                case 2:  h = (n - 0.5f) * amplitude * 0.4f; break;            // Plains (gentle)
                case 3: {                                                     // Plateau (mesas)
                    float t = (n - 0.45f) / 0.25f; t = t < 0 ? 0 : (t > 1 ? 1 : t);
                    h = t * t * (3.0f - 2.0f * t) * amplitude; break;
                }
                case 4: {                                                     // Islands (radial falloff)
                    float dx = x - cx, dz = z - cz;
                    float d = std::sqrt(dx * dx + dz * dz) / maxr;            // 0 center .. 1 edge
                    float island = n - d * 1.15f;
                    h = (island > 0.0f ? island : 0.0f) * amplitude; break;
                }
                case 5: {                                                     // Ridged Mountains
                    float wx = fx, wz = fz;
                    DomainWarp(wx, wz, seed, 0.6f);                           // meandering ridges
                    float r = RidgedFractal(wx, wz, octaves, seed);
                    h = std::pow(r, 1.3f) * amplitude; break;
                }
                default: {                                                    // Canyons (carved channels)
                    float wx = fx, wz = fz;
                    DomainWarp(wx, wz, seed, 0.8f);                           // winding canyon walls
                    float r = RidgedFractal(wx, wz, octaves, seed);
                    // High plateau gouged by deep, narrow ridged channels.
                    float carved = 1.0f - std::pow(r, 0.7f);
                    h = carved * amplitude; break;
                }
            }
            heights[(std::size_t)z * dim + x] = h;
        }
}

float Terrain::SampleHeight(float localX, float localZ) const {
    float cell = CellSize(), half = size * 0.5f;
    if (!(cell > 1e-8f) || heights.empty()) return heights.empty() ? 0.0f : GetHeight(0, 0);   // size 0 (or NaN)
    float gx = (localX + half) / cell, gz = (localZ + half) / cell;
    // Points just past the edge read the edge row, not height 0 beyond the grid (that made the last cell slope down
    // to 0: wrong normals for bodies and plants at the edge of a raised terrain).
    const float gmax = (float)resolution;
    gx = gx < 0.0f ? 0.0f : (gx > gmax ? gmax : gx);
    gz = gz < 0.0f ? 0.0f : (gz > gmax ? gmax : gz);
    int x0 = (int)std::floor(gx), z0 = (int)std::floor(gz);
    float fx = gx - x0, fz = gz - z0;
    float h00 = GetHeight(x0, z0), h10 = GetHeight(x0 + 1, z0);
    float h01 = GetHeight(x0, z0 + 1), h11 = GetHeight(x0 + 1, z0 + 1);
    return (h00 * (1 - fx) + h10 * fx) * (1 - fz) + (h01 * (1 - fx) + h11 * fx) * fz;
}

float Terrain::BrushWeight(float dist, float radius, float hardness) {
    if (radius <= 0.0f) return dist <= 0.0f ? 1.0f : 0.0f;
    if (dist >= radius) return 0.0f;
    if (hardness < 0.0f) hardness = 0.0f; if (hardness > 1.0f) hardness = 1.0f;
    float core = radius * hardness;            // full-strength inner disc
    if (dist <= core) return 1.0f;
    float t = 1.0f - (dist - core) / (radius - core);   // 1 at core edge .. 0 at rim
    return t * t * (3.0f - 2.0f * t);          // smoothstep skirt (soft, natural)
}

void Terrain::RaiseAt(float localX, float localZ, float radius, float delta, float hardness) {
    CaptureFloor();
    int x0, z0, x1, z1;
    BrushSpan(*this, localX, localZ, radius, x0, z0, x1, z1);
    const float cell = CellSize();
    const float half = size * 0.5f;
    const int dim = Dim();
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            float vx = x * cell - half, vz = z * cell - half;
            float dx = vx - localX, dz = vz - localZ;
            float d = std::sqrt(dx * dx + dz * dz);
            if (d > radius) continue;
            float& h = heights[(std::size_t)z * dim + x];
            h += delta * BrushWeight(d, radius, hardness);
            ClampFloor(h);
        }
}

void Terrain::SmoothAt(float localX, float localZ, float radius, float amount, float hardness) {
    CaptureFloor();
    int x0, z0, x1, z1;
    BrushSpan(*this, localX, localZ, radius, x0, z0, x1, z1);
    const float cell = CellSize(), half = size * 0.5f;
    const int dim = Dim();
    std::vector<float> src = heights;   // read from a snapshot so it relaxes evenly
    auto at = [&](int x, int z) {
        if (x < 0) x = 0; if (z < 0) z = 0;
        if (x >= dim) x = dim - 1; if (z >= dim) z = dim - 1;
        return src[(std::size_t)z * dim + x];
    };
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            float vx = x * cell - half, vz = z * cell - half;
            float dx = vx - localX, dz = vz - localZ;
            float d = std::sqrt(dx * dx + dz * dz);
            if (d > radius) continue;
            // Wider 3x3 average for a stronger relax than the old 5-tap cross.
            float avg = (at(x, z) + at(x - 1, z) + at(x + 1, z) + at(x, z - 1) + at(x, z + 1)
                       + at(x - 1, z - 1) + at(x + 1, z - 1) + at(x - 1, z + 1) + at(x + 1, z + 1)) * (1.0f / 9.0f);
            float falloff = BrushWeight(d, radius, hardness) * amount;
            float& h = heights[(std::size_t)z * dim + x];
            h += (avg - h) * falloff;
            ClampFloor(h);
        }
}

void Terrain::FlattenAt(float localX, float localZ, float radius, float target, float amount, float hardness) {
    CaptureFloor();
    int x0, z0, x1, z1;
    BrushSpan(*this, localX, localZ, radius, x0, z0, x1, z1);
    const float cell = CellSize(), half = size * 0.5f;
    const int dim = Dim();
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            float vx = x * cell - half, vz = z * cell - half;
            float dx = vx - localX, dz = vz - localZ;
            float d = std::sqrt(dx * dx + dz * dz);
            if (d > radius) continue;
            float falloff = BrushWeight(d, radius, hardness) * amount;
            float& h = heights[(std::size_t)z * dim + x];
            h += (target - h) * falloff;
            ClampFloor(h);
        }
}

void Terrain::NoiseAt(float localX, float localZ, float radius, float amount, unsigned seed, float hardness) {
    CaptureFloor();
    int x0, z0, x1, z1;
    BrushSpan(*this, localX, localZ, radius, x0, z0, x1, z1);
    const float cell = CellSize(), half = size * 0.5f;
    const int dim = Dim();
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            float vx = x * cell - half, vz = z * cell - half;
            float dx = vx - localX, dz = vz - localZ;
            float d = std::sqrt(dx * dx + dz * dz);
            if (d > radius) continue;
            // Fractal bump centred on zero so it adds texture without a net rise.
            float n = Fractal((float)x * 0.35f, (float)z * 0.35f, 3, seed) - 0.5f;
            float& h = heights[(std::size_t)z * dim + x];
            h += n * 2.0f * amount * BrushWeight(d, radius, hardness);
            ClampFloor(h);
        }
}

void Terrain::ErodeAt(float localX, float localZ, float radius, float amount) {
    CaptureFloor();
    // A localized hydraulic pass: scatter droplets that start inside the brush so
    // only the patch under the cursor gets weathered.
    const int dim = Dim();
    if (dim < 3) return;
    float cell = CellSize(), half = size * 0.5f;
    int droplets = (int)(radius / std::fmax(cell, 1e-3f)) * 12 + 20;
    Random rng((unsigned)(localX * 131.0f + localZ * 977.0f) ^ 0xBEEF);
    auto idx = [&](int x, int z) { return (std::size_t)z * dim + x; };
    auto heightGrad = [&](float px, float pz, float& gx, float& gz) {
        int x = (int)px, z = (int)pz;
        if (x < 0) x = 0; if (z < 0) z = 0;
        if (x > dim - 2) x = dim - 2; if (z > dim - 2) z = dim - 2;
        float u = px - x, v = pz - z;
        float h00 = heights[idx(x, z)],     h10 = heights[idx(x + 1, z)];
        float h01 = heights[idx(x, z + 1)], h11 = heights[idx(x + 1, z + 1)];
        gx = (h10 - h00) * (1 - v) + (h11 - h01) * v;
        gz = (h01 - h00) * (1 - u) + (h11 - h10) * u;
        return (h00 * (1 - u) + h10 * u) * (1 - v) + (h01 * (1 - u) + h11 * u) * v;
    };
    auto deposit = [&](float px, float pz, float a) {
        int x = (int)px, z = (int)pz;
        if (x < 0 || z < 0 || x > dim - 2 || z > dim - 2) return;
        float u = px - x, v = pz - z;
        heights[idx(x, z)]     += a * (1 - u) * (1 - v);
        heights[idx(x + 1, z)] += a * u * (1 - v);
        heights[idx(x, z + 1)] += a * (1 - u) * v;
        heights[idx(x + 1, z + 1)] += a * u * v;
    };
    float erodeRate = 0.3f * amount;
    for (int d = 0; d < droplets; ++d) {
        // Start somewhere in the brush disc (local XZ -> grid coords).
        float ang = rng.Range(0.0f, 6.2831853f), rr = rng.Range(0.0f, radius);
        float lx = localX + std::cos(ang) * rr, lz = localZ + std::sin(ang) * rr;
        float px = (lx + half) / cell, pz = (lz + half) / cell;
        if (px < 1 || pz < 1 || px > dim - 2 || pz > dim - 2) continue;
        float dx = 0, dz = 0, speed = 1, water = 1, sediment = 0;
        for (int life = 0; life < dim; ++life) {
            float gx, gz; float hOld = heightGrad(px, pz, gx, gz);
            dx = dx * 0.05f - gx * 0.95f; dz = dz * 0.05f - gz * 0.95f;
            float len = std::sqrt(dx * dx + dz * dz); if (len < 1e-6f) break;
            dx /= len; dz /= len;
            float nx = px + dx, nz = pz + dz;
            if (nx < 1 || nz < 1 || nx > dim - 2 || nz > dim - 2) break;
            float ngx, ngz; float dh = heightGrad(nx, nz, ngx, ngz) - hOld;
            float cap = std::fmax(-dh, 0.01f) * speed * water * 4.0f;
            if (sediment > cap || dh > 0.0f) {
                float a = (dh > 0.0f) ? std::fmin(dh, sediment) : (sediment - cap) * 0.3f;
                deposit(px, pz, a); sediment -= a;
            } else {
                float a = std::fmin((cap - sediment) * erodeRate, -dh);
                deposit(px, pz, -a); sediment += a;
            }
            speed = std::sqrt(std::fmax(0.0f, speed * speed + (-dh) * 4.0f));
            water *= 0.98f; px = nx; pz = nz;
        }
    }
    // Droplets can wander, so clamp the whole map — a channel must not punch
    // through the dig floor.
    if (digDepth >= 0.0f && floorCaptured_)
        for (float& h : heights) if (h < floorY_) h = floorY_;
}

Vec3 Terrain::NormalAt(float localX, float localZ) const {
    const float e = CellSize(), half = size * 0.5f;
    if (!(e > 1e-8f)) return Vec3{0, 1, 0};
    // Central differences inside the terrain; at the edge the sample that would fall outside is taken on the edge
    // and the step is shortened to match (a one-sided difference), so the slope there is the real one.
    auto clampIn = [half](float v) { return v < -half ? -half : (v > half ? half : v); };
    const float xl = clampIn(localX - e), xr = clampIn(localX + e);
    const float zd = clampIn(localZ - e), zu = clampIn(localZ + e);
    const float sx = xr - xl > 1e-8f ? xr - xl : 2.0f * e, sz = zu - zd > 1e-8f ? zu - zd : 2.0f * e;
    float hl = SampleHeight(xl, localZ), hr = SampleHeight(xr, localZ);
    float hd = SampleHeight(localX, zd), hu = SampleHeight(localX, zu);
    // Surface normal (Y up) from the slope in x and z.
    Vec3 n{-(hr - hl) / sx, 1.0f, -(hu - hd) / sz};
    float m = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return m > 1e-6f ? Vec3{n.x / m, n.y / m, n.z / m} : Vec3{0, 1, 0};
}

void Terrain::Erode(int droplets, float strength, unsigned seed) {
    ForgetFloor();
    const int dim = Dim();
    if (dim < 3 || droplets <= 0) return;
    if (strength < 0.0f) strength = 0.0f;

    // Droplet ("particle") hydraulic erosion. Each drop flows downhill along the
    // height gradient, eroding where the slope is steep and the drop is moving,
    // depositing where it slows or climbs — carving channels and building fans.
    const float inertia      = 0.05f;   // 0 = follow gradient exactly, 1 = keep momentum
    const float capacityK    = 4.0f;    // how much sediment a fast drop can hold
    const float minSlope     = 0.01f;   // floor so flat ground still carries a little
    const float erodeRate    = 0.3f * strength;
    const float depositRate   = 0.3f;
    const float evaporate    = 0.02f;
    const float gravity      = 4.0f;
    const int   maxLifetime  = dim * 2;

    Random rng(seed);
    auto idx = [&](int x, int z) { return (std::size_t)z * dim + x; };

    // Height + gradient at a fractional grid position (bilinear over the cell).
    auto heightGrad = [&](float px, float pz, float& gx, float& gz) {
        int x = (int)px, z = (int)pz;
        if (x < 0) x = 0; if (z < 0) z = 0;
        if (x > dim - 2) x = dim - 2; if (z > dim - 2) z = dim - 2;
        float u = px - x, v = pz - z;
        float h00 = heights[idx(x, z)],     h10 = heights[idx(x + 1, z)];
        float h01 = heights[idx(x, z + 1)], h11 = heights[idx(x + 1, z + 1)];
        gx = (h10 - h00) * (1 - v) + (h11 - h01) * v;
        gz = (h01 - h00) * (1 - u) + (h11 - h10) * u;
        return (h00 * (1 - u) + h10 * u) * (1 - v) + (h01 * (1 - u) + h11 * u) * v;
    };
    // Distribute a height change to the 4 corners of the cell containing (px,pz).
    auto deposit = [&](float px, float pz, float amount) {
        int x = (int)px, z = (int)pz;
        if (x < 0 || z < 0 || x > dim - 2 || z > dim - 2) return;
        float u = px - x, v = pz - z;
        heights[idx(x, z)]     += amount * (1 - u) * (1 - v);
        heights[idx(x + 1, z)] += amount * u * (1 - v);
        heights[idx(x, z + 1)] += amount * (1 - u) * v;
        heights[idx(x + 1, z + 1)] += amount * u * v;
    };

    for (int d = 0; d < droplets; ++d) {
        float px = rng.Range(0.0f, (float)(dim - 1));
        float pz = rng.Range(0.0f, (float)(dim - 1));
        float dx = 0.0f, dz = 0.0f;     // direction
        float speed = 1.0f, water = 1.0f, sediment = 0.0f;

        for (int life = 0; life < maxLifetime; ++life) {
            float gx, gz;
            float hOld = heightGrad(px, pz, gx, gz);
            // Blend momentum with the downhill (negative gradient) direction.
            dx = dx * inertia - gx * (1.0f - inertia);
            dz = dz * inertia - gz * (1.0f - inertia);
            float len = std::sqrt(dx * dx + dz * dz);
            if (len < 1e-6f) break;                  // settled in a pit
            dx /= len; dz /= len;
            float nx = px + dx, nz = pz + dz;
            if (nx < 0 || nz < 0 || nx > dim - 1 || nz > dim - 1) break;   // ran off the edge

            float ngx, ngz;
            float hNew = heightGrad(nx, nz, ngx, ngz);
            float dh = hNew - hOld;                  // >0 = climbing

            float capacity = std::fmax(-dh, minSlope) * speed * water * capacityK;
            if (sediment > capacity || dh > 0.0f) {
                // Drop carries too much (or hit an upslope): deposit.
                float amount = (dh > 0.0f) ? std::fmin(dh, sediment)
                                           : (sediment - capacity) * depositRate;
                deposit(px, pz, amount);
                sediment -= amount;
            } else {
                // Erode, but never dig deeper than the step down (avoids spikes).
                float amount = std::fmin((capacity - sediment) * erodeRate, -dh);
                deposit(px, pz, -amount);
                sediment += amount;
            }
            speed = std::sqrt(std::fmax(0.0f, speed * speed + (-dh) * gravity));
            water *= (1.0f - evaporate);
            if (water < 0.01f) break;
            px = nx; pz = nz;
        }
    }
}

void Terrain::ThermalErode(int iterations, float talus, float strength) {
    ForgetFloor();
    const int dim = Dim();
    if (dim < 3 || iterations <= 0) return;
    if (strength < 0.0f) strength = 0.0f; if (strength > 1.0f) strength = 1.0f;
    if (talus <= 0.0f) talus = 0.01f;
    auto idx = [&](int x, int z) { return (std::size_t)z * dim + x; };
    static const int NX[4] = {1, -1, 0, 0};
    static const int NZ[4] = {0, 0, 1, -1};
    std::vector<float> delta(heights.size());

    for (int it = 0; it < iterations; ++it) {
        std::fill(delta.begin(), delta.end(), 0.0f);
        for (int z = 0; z < dim; ++z)
            for (int x = 0; x < dim; ++x) {
                float h = heights[idx(x, z)];
                // Total material above talus relative to lower neighbours.
                float over = 0.0f;
                float diff[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; ++k) {
                    int nx = x + NX[k], nz = z + NZ[k];
                    if (nx < 0 || nz < 0 || nx >= dim || nz >= dim) continue;
                    float d = h - heights[idx(nx, nz)];
                    if (d > talus) { diff[k] = d - talus; over += diff[k]; }
                }
                if (over <= 0.0f) continue;
                // Move a fraction of the excess, split toward the steeper drops.
                float move = over * 0.5f * strength;
                delta[idx(x, z)] -= move;
                for (int k = 0; k < 4; ++k) {
                    if (diff[k] <= 0.0f) continue;
                    int nx = x + NX[k], nz = z + NZ[k];
                    delta[idx(nx, nz)] += move * (diff[k] / over);
                }
            }
        for (std::size_t i = 0; i < heights.size(); ++i) heights[i] += delta[i];
    }
}

void Terrain::HeightRange(float& lo, float& hi) const {
    lo = 0.0f; hi = 0.0f;
    if (heights.empty()) return;
    lo = hi = heights[0];
    for (float h : heights) { if (h < lo) lo = h; if (h > hi) hi = h; }
}

void Terrain::Terrace(int steps) {
    ForgetFloor();
    if (steps < 2 || heights.empty()) return;
    float lo, hi; HeightRange(lo, hi);
    float range = hi - lo;
    if (range < 1e-5f) return;
    float n = (float)(steps - 1);
    for (float& h : heights) {
        float t = (h - lo) / range;                  // 0..1
        h = lo + (std::round(t * n) / n) * range;     // snap to the nearest band
    }
}

float Terrain::SlopeAt(float localX, float localZ) const {
    Vec3 nrm = NormalAt(localX, localZ);
    float c = nrm.y;                                  // cos(angle from straight up)
    if (c > 1.0f) c = 1.0f; if (c < -1.0f) c = -1.0f;
    return std::acos(c) * 57.29577951308232f;         // radians -> degrees
}

void Terrain::Normalize(float lowY, float highY) {
    ForgetFloor();
    if (heights.empty()) return;
    float lo, hi; HeightRange(lo, hi);
    float range = hi - lo;
    if (range < 1e-6f) { for (float& h : heights) h = lowY; return; }
    float scale = (highY - lowY) / range;
    for (float& h : heights) h = lowY + (h - lo) * scale;
}

void Terrain::Invert() {
    ForgetFloor();
    if (heights.empty()) return;
    float lo, hi; HeightRange(lo, hi);
    float mid = (lo + hi) * 0.5f;
    for (float& h : heights) h = 2.0f * mid - h;       // reflect about the mid elevation
}

bool Terrain::ExportHeightmap(const std::string& path) const {
    const int dim = Dim();
    if (dim < 1) return false;
    float lo, hi; HeightRange(lo, hi);
    float range = hi - lo;
    Image img(dim, dim);
    for (int z = 0; z < dim; ++z)
        for (int x = 0; x < dim; ++x) {
            float g = range > 1e-6f ? (GetHeight(x, z) - lo) / range : 0.0f;
            img.SetPixel(x, z, Color(g, g, g, 1.0f));
        }
    return img.SavePNG(path);
}

bool Terrain::ImportHeightmap(const std::string& path, float lowY, float highY) {
    Image img;
    if (!img.Load(path) || !img.Valid()) return false;
    const int dim = Dim();
    for (int z = 0; z < dim; ++z)
        for (int x = 0; x < dim; ++x) {
            float u = (dim > 1) ? (float)x / (dim - 1) : 0.0f;
            float v = (dim > 1) ? (float)z / (dim - 1) : 0.0f;
            Color c = img.Sample(u, v);                 // resample to our resolution
            float g = (c.r + c.g + c.b) * (1.0f / 3.0f); // luminance (grayscale heightmap)
            heights[(std::size_t)z * dim + x] = lowY + g * (highY - lowY);
        }
    ForgetFloor();
    return true;
}

bool Terrain::Raycast(const Vec3& origin, const Vec3& dir, float maxDistance, Vec3& hitWorld) const {
    if (!transform || heights.empty()) return false;
    const Mat4 M = transform->LocalToWorldMatrix();
    const Mat4 Mi = M.Inverse();
    const Vec3 o = Mi.MultiplyPoint(origin);
    Vec3 d = Mi.MultiplyVector(dir);
    const float k = d.Magnitude();
    if (k < 1e-9f) return false;
    d = d * (1.0f / k);
    const float lmax = maxDistance * k;
    const float half = size * 0.5f;
    // The part of the ray over the terrain's square (slab test in XZ).
    float t0 = 0.0f, t1 = lmax;
    const float oo[2] = {o.x, o.z}, dd[2] = {d.x, d.z};
    for (int a = 0; a < 2; ++a) {
        if (std::fabs(dd[a]) < 1e-9f) { if (oo[a] < -half || oo[a] > half) return false; continue; }
        float ta = (-half - oo[a]) / dd[a], tb = (half - oo[a]) / dd[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::fmax(t0, ta); t1 = std::fmin(t1, tb);
        if (t0 > t1) return false;
    }
    const float step = std::fmax(CellSize() * 0.5f, 1e-3f);
    auto above = [&](float t) { const Vec3 p = o + d * t; return p.y - SampleHeight(p.x, p.z); };
    float prevT = t0, prev = above(t0);
    if (prev < 0.0f) { hitWorld = M.MultiplyPoint(o + d * t0); return true; }   // starts under the ground
    for (float t = t0 + step; ; t += step) {
        const float tc = std::fmin(t, t1);
        const float cur = above(tc);
        if (cur < 0.0f) {
            float lo = prevT, hi = tc;
            for (int i = 0; i < 12; ++i) { const float mid = 0.5f * (lo + hi); (above(mid) < 0.0f ? hi : lo) = mid; }
            hitWorld = M.MultiplyPoint(o + d * (0.5f * (lo + hi)));
            return true;
        }
        if (tc >= t1) return false;
        prevT = tc; prev = cur;
    }
}

Mesh Terrain::BuildMesh() const {
    Mesh m;
    m.name = "Terrain";
    const int dim = Dim();
    const float cell = CellSize();
    const float half = size * 0.5f;
    m.vertices.reserve((std::size_t)dim * dim);
    m.uvs.reserve((std::size_t)dim * dim);
    for (int z = 0; z < dim; ++z)
        for (int x = 0; x < dim; ++x) {
            m.vertices.push_back({x * cell - half, GetHeight(x, z), z * cell - half});
            m.uvs.push_back({(float)x / (dim - 1), (float)z / (dim - 1)});
        }
    m.triangles.reserve((std::size_t)resolution * resolution * 6);
    if (autoColor && layers.empty()) m.triColors.reserve((std::size_t)resolution * resolution * 2);
    // Pick a layer color for a face from its elevation + steepness.
    auto faceColor = [&](int a, int b, int c) {
        const Vec3& va = m.vertices[a]; const Vec3& vb = m.vertices[b]; const Vec3& vc = m.vertices[c];
        float y = (va.y + vb.y + vc.y) * (1.0f / 3.0f);
        Vec3 n = Vec3::Cross(vb - va, vc - va).Normalized();
        float slope = 1.0f - std::fabs(n.y);                 // 0 flat .. 1 vertical
        if (y <= waterLevel) return waterColor;
        if (y <= waterLevel + std::fmax(0.4f, snowLevel * 0.06f)) return sandColor;
        if (slope >= rockSlope) return rockColor;
        if (y >= snowLevel) return snowColor;
        // Blend grass->rock as the slope approaches the rock threshold for a
        // softer transition.
        float t = slope / rockSlope; t = t < 0 ? 0 : (t > 1 ? 1 : t);
        return Color{grassColor.r + (rockColor.r - grassColor.r) * t * 0.5f,
                     grassColor.g + (rockColor.g - grassColor.g) * t * 0.5f,
                     grassColor.b + (rockColor.b - grassColor.b) * t * 0.5f, 1.0f};
    };
    for (int z = 0; z < resolution; ++z)
        for (int x = 0; x < resolution; ++x) {
            int i00 = z * dim + x, i10 = z * dim + x + 1;
            int i01 = (z + 1) * dim + x, i11 = (z + 1) * dim + x + 1;
            // Wound so the face normal points up (+Y).
            m.triangles.push_back(i00); m.triangles.push_back(i01); m.triangles.push_back(i10);
            m.triangles.push_back(i10); m.triangles.push_back(i01); m.triangles.push_back(i11);
            if (autoColor && layers.empty()) {
                m.triColors.push_back(faceColor(i00, i01, i10));
                m.triColors.push_back(faceColor(i10, i01, i11));
            }
        }
    // Smooth (Gouraud) shading for rolling hills. The vertices of a grid never share a position, so the welding step of
    // ComputeSmoothNormals (a std::map walk per vertex, more than half of this function) is skipped: same normals.
    if (meshnormals::GridCellsAreDistinct(cell)) meshnormals::SmoothNoWeld(m);
    else m.ComputeSmoothNormals();
    return m;
}

void Terrain::Apply() {
    if (!gameObject) return;
    auto* mr = gameObject->GetComponent<MeshRenderer>();
    if (!mr) mr = gameObject->AddComponent<MeshRenderer>();
    mr->mesh = BuildMesh();
    mr->color = color;
    if (!layers.empty()) {
        // Texture layers: one baked ground picture over the whole terrain (UVs run 0..1).
        if (!SplatImage() || splatSized_ != splatResolution) { BakeSplat(); PublishSplat(); }   // else already current
        mr->color = Color(1.0f, 1.0f, 1.0f, color.a);   // the layers carry the colours: the Terrain colour would darken them
        mr->doubleSided = true;
        mr->texture = splatName_;
        mr->tiling = {1.0f, 1.0f};
        mr->triplanar = false;
        mr->normalMap = normalMap;
        mr->normalStrength = normalStrength;
        return;
    }
    mr->doubleSided = true;   // visible from above and below regardless of winding
    // Ground texture via the material pipeline. Triplanar keeps cliffs from smearing;
    // tiling repeats the texture across the surface. Auto-colours (per-face) tint it.
    mr->texture = texture;
    if (!texture.empty()) {
        mr->tiling = {textureTiling, textureTiling};
        mr->triplanar = triplanarTex;
    } else {
        mr->triplanar = false;
    }
    mr->normalMap = normalMap;
    mr->normalStrength = normalStrength;
}

// ---- Texture layers -------------------------------------------------------

void Terrain::ResetSplat() {
    const std::size_t n = (std::size_t)Dim() * Dim();
    splat.assign(n * layers.size(), 0);
    if (!layers.empty()) std::fill(splat.begin(), splat.begin() + n, (std::uint8_t)255);
    splatSized_ = 0;
}

int Terrain::AddLayer(const TerrainLayer& l) {
    if ((int)layers.size() >= kMaxLayers) return -1;
    const std::size_t n = (std::size_t)Dim() * Dim();
    const bool first = layers.empty();
    layers.push_back(l);
    splat.resize(n * layers.size(), 0);
    if (first) std::fill(splat.begin(), splat.begin() + n, (std::uint8_t)255);
    splatSized_ = 0;
    return (int)layers.size() - 1;
}

bool Terrain::RemoveLayer(int i) {
    if (i < 0 || i >= (int)layers.size()) return false;
    const std::size_t n = (std::size_t)Dim() * Dim();
    if (splat.size() != n * layers.size()) ResetSplat();
    splat.erase(splat.begin() + i * n, splat.begin() + (i + 1) * n);
    layers.erase(layers.begin() + i);
    const int L = (int)layers.size();
    if (L == 0) {
        splat.clear();
        textures::Unregister(splatName_);   // the renderers let go of the splat picture
        MipCacheMap().erase(splatName_);
        textures::Unregister(weightsName_);
        ++TextureCacheGeneration();
    } else {
        for (std::size_t v = 0; v < n; ++v) {   // renormalise what is left to 255
            int sum = 0;
            for (int k = 0; k < L; ++k) sum += splat[k * n + v];
            if (sum <= 0) { splat[v] = 255; continue; }
            int total = 0, big = 0;
            for (int k = 0; k < L; ++k) {
                splat[k * n + v] = (std::uint8_t)(splat[k * n + v] * 255 / sum);
                total += splat[k * n + v];
                if (splat[k * n + v] > splat[big * n + v]) big = k;
            }
            splat[big * n + v] = (std::uint8_t)(splat[big * n + v] + (255 - total));
        }
    }
    splatSized_ = 0;
    return true;
}

float Terrain::LayerWeight(int i, int x, int z) const {
    const int dim = Dim();
    const std::size_t n = (std::size_t)dim * dim;
    if (i < 0 || i >= (int)layers.size() || x < 0 || z < 0 || x >= dim || z >= dim || splat.size() != n * layers.size())
        return 0.0f;
    return splat[i * n + (std::size_t)z * dim + x] * (1.0f / 255.0f);
}

float Terrain::LayerWeightAt(int i, float localX, float localZ) const {
    const int dim = Dim();
    const float cell = CellSize();
    if (!(cell > 1e-8f)) return 0.0f;
    float fx = (localX + size * 0.5f) / cell, fz = (localZ + size * 0.5f) / cell;
    fx = std::fmin(std::fmax(fx, 0.0f), (float)(dim - 1));
    fz = std::fmin(std::fmax(fz, 0.0f), (float)(dim - 1));
    int x0 = (int)fx, z0 = (int)fz;
    int x1 = std::min(x0 + 1, dim - 1), z1 = std::min(z0 + 1, dim - 1);
    float ax = fx - x0, az = fz - z0;
    float a = LayerWeight(i, x0, z0) * (1 - ax) + LayerWeight(i, x1, z0) * ax;
    float b = LayerWeight(i, x0, z1) * (1 - ax) + LayerWeight(i, x1, z1) * ax;
    return a * (1 - az) + b * az;
}

void Terrain::PaintLayerAt(int i, float localX, float localZ, float radius, float amount, float hardness) {
    const int L = (int)layers.size();
    const int dim = Dim();
    const std::size_t n = (std::size_t)dim * dim;
    if (i < 0 || i >= L || amount == 0.0f) return;
    if (splat.size() != n * L) ResetSplat();
    int x0, z0, x1, z1;
    BrushSpan(*this, localX, localZ, radius, x0, z0, x1, z1);
    const float cell = CellSize(), half = size * 0.5f;
    int bx0 = dim, bz0 = dim, bx1 = -1, bz1 = -1;
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            const float dx = x * cell - half - localX, dz = z * cell - half - localZ;
            const float w = BrushWeight(std::sqrt(dx * dx + dz * dz), radius, hardness);
            if (w <= 0.0f) continue;
            float k = std::fmin(1.0f, std::fabs(amount) * w);
            float wt[kMaxLayers];
            for (int j = 0; j < L; ++j) wt[j] = splat[j * n + (std::size_t)z * dim + x] * (1.0f / 255.0f);
            if (amount > 0.0f) {
                for (int j = 0; j < L; ++j) wt[j] = (j == i) ? wt[j] + (1.0f - wt[j]) * k : wt[j] * (1.0f - k);
            } else {
                const float take = wt[i] * k;           // the base layer (or layer 0 when erasing the base's neighbour) gets it back
                wt[i] -= take;
                const int to = (i == 0 && L > 1) ? 1 : 0;
                if (i == 0 && L == 1) wt[i] += take;    // a lone base layer cannot be erased
                else wt[to] += take;
            }
            float sum = 0.0f;
            for (int j = 0; j < L; ++j) sum += wt[j];
            if (sum <= 1e-6f) { wt[0] = 1.0f; sum = 1.0f; }
            int total = 0, big = 0;
            for (int j = 0; j < L; ++j) {
                int v = (int)std::lround(wt[j] / sum * 255.0f);
                splat[j * n + (std::size_t)z * dim + x] = (std::uint8_t)v;
                total += v;
                if (wt[j] > wt[big]) big = j;
            }
            const int fix = (int)splat[big * n + (std::size_t)z * dim + x] + (255 - total);
            splat[big * n + (std::size_t)z * dim + x] = (std::uint8_t)std::min(255, std::max(0, fix));
            bx0 = std::min(bx0, x); bx1 = std::max(bx1, x); bz0 = std::min(bz0, z); bz1 = std::max(bz1, z);
        }
    if (bx1 < 0) return;
    // Texels of the baked picture that these vertices influence (one cell of padding).
    const int res = splatResolution;
    auto toPix = [&](int g) { return (int)std::floor((float)g / (dim - 1) * res); };
    BakeRect(toPix(std::max(bx0 - 1, 0)) - 1, toPix(std::max(bz0 - 1, 0)) - 1,
             toPix(std::min(bx1 + 1, dim - 1)) + 1, toPix(std::min(bz1 + 1, dim - 1)) + 1);
}

void Terrain::FillLayer(int i) {
    const int L = (int)layers.size();
    const std::size_t n = (std::size_t)Dim() * Dim();
    if (i < 0 || i >= L) return;
    splat.assign(n * L, 0);
    std::fill(splat.begin() + i * n, splat.begin() + (i + 1) * n, (std::uint8_t)255);
    splatSized_ = 0;
}

const Image* Terrain::SplatImage() const {
    if (layers.empty()) return nullptr;
    const TextureHandle h = textures::Find(splatName_);
    return h.Valid() ? h.GetImage() : nullptr;
}

void Terrain::BakeSplat() {
    if (layers.empty()) return;
    splatResolution = std::min(4096, std::max(64, splatResolution));
    BakeRect(0, 0, splatResolution - 1, splatResolution - 1);
}

void Terrain::BakeRect(int x0, int y0, int x1, int y1) {
    const int L = (int)layers.size();
    if (L == 0) return;
    const int dim = Dim();
    const std::size_t n = (std::size_t)dim * dim;
    if (splat.size() != n * L) ResetSplat();
    splatResolution = std::min(4096, std::max(64, splatResolution));
    const int res = splatResolution;
    Image& img = textures::RegisteredImage(splatName_);   // painted in place; PublishSplat tells the renderers
    bool fullBake = x0 <= 0 && y0 <= 0 && x1 >= res - 1 && y1 >= res - 1;
    if (img.Width() != res || img.Height() != res || splatSized_ != res) {
        img = Image(res, res);               // a new size, or the layers changed: bake everything
        splatSized_ = res;
        fullBake = true;
        x0 = 0; y0 = 0; x1 = res - 1; y1 = res - 1;
    }
    x0 = std::max(x0, 0); y0 = std::max(y0, 0); x1 = std::min(x1, res - 1); y1 = std::min(y1, res - 1);
    const Image* pics[kMaxLayers] = {};
    bool alphaHeight[kMaxLayers] = {};
    for (int k = 0; k < L && k < kMaxLayers; ++k)
        if (!layers[k].texture.empty()) {
            pics[k] = GetCachedTexture(layers[k].texture);
            // (looked at on a whole bake only: a brush stroke re-bakes a corner with the layers unchanged)
            if (fullBake) layerAlphaHeight_[k] = pics[k] && PictureHasAlpha(*pics[k]);
            alphaHeight[k] = layerAlphaHeight_[k];
        }
    const float depth = std::min(1.0f, std::max(0.0f, layerHeightBlend));
    for (int py = y0; py <= y1; ++py) {
        const float v = (py + 0.5f) / res;
        const float gz = std::fmin(v * (dim - 1), (float)(dim - 1));
        const int z0 = (int)gz, z1 = std::min(z0 + 1, dim - 1);
        const float az = gz - z0;
        for (int px = x0; px <= x1; ++px) {
            const float u = (px + 0.5f) / res;
            const float gx = std::fmin(u * (dim - 1), (float)(dim - 1));
            const int xa = (int)gx, xb = std::min(xa + 1, dim - 1);
            const float ax = gx - xa;
            float wk[kMaxLayers] = {}, hk[kMaxLayers] = {}, share[kMaxLayers] = {};
            Color ck[kMaxLayers];
            const int nk = std::min(L, (int)kMaxLayers);
            for (int k = 0; k < nk; ++k) {
                const std::uint8_t* s = &splat[k * n];
                const float w00 = s[(std::size_t)z0 * dim + xa], w10 = s[(std::size_t)z0 * dim + xb];
                const float w01 = s[(std::size_t)z1 * dim + xa], w11 = s[(std::size_t)z1 * dim + xb];
                wk[k] = ((w00 * (1 - ax) + w10 * ax) * (1 - az) + (w01 * (1 - ax) + w11 * ax) * az) * (1.0f / 255.0f);
                Color c = layers[k].tint;
                Color t(1.0f, 1.0f, 1.0f, 1.0f);
                if (pics[k] && wk[k] > 0.0f) {
                    float tu = u * layers[k].tiling, tv = v * layers[k].tiling;
                    tu -= std::floor(tu); tv -= std::floor(tv);
                    t = pics[k]->Sample(tu, tv);
                    c = Color(t.r * c.r, t.g * c.g, t.b * c.b, 1.0f);
                }
                ck[k] = c;
                hk[k] = LayerHeight(Color(c.r, c.g, c.b, t.a), alphaHeight[k]);   // (the tinted colour's brightness, or the picture's alpha)
            }
            BlendLayers(wk, hk, nk, depth, share);
            float r = 0, g = 0, b = 0;
            for (int k = 0; k < nk; ++k) { r += ck[k].r * share[k]; g += ck[k].g * share[k]; b += ck[k].b * share[k]; }
            img.SetPixel(px, py, Color(r, g, b, 1.0f));
        }
    }
    // The weights picture for OkayRenderer's per-pixel blend: the vertices these texels read.
    auto toVert = [&](int p, bool up) {
        const float g = std::fmin((p + 0.5f) / res * (dim - 1), (float)(dim - 1));
        return up ? std::min(dim - 1, (int)std::ceil(g)) : std::max(0, (int)std::floor(g));
    };
    UpdateWeights(toVert(x0, false), toVert(y0, false), toVert(x1, true), toVert(y1, true));
}

void Terrain::UpdateWeights(int x0, int z0, int x1, int z1) {
    const int L = (int)layers.size();
    const int dim = Dim();
    const std::size_t n = (std::size_t)dim * dim;
    if (L == 0 || splat.size() != n * L) return;
    Image& w = textures::RegisteredImage(weightsName_);
    if (w.Width() != dim || w.Height() != dim) { w = Image(dim, dim); x0 = 0; z0 = 0; x1 = dim - 1; z1 = dim - 1; }
    x0 = std::max(x0, 0); z0 = std::max(z0, 0); x1 = std::min(x1, dim - 1); z1 = std::min(z1, dim - 1);
    std::uint8_t* d = w.Data();
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            std::uint8_t* t = d + ((std::size_t)z * dim + x) * 4;
            for (int k = 0; k < 4; ++k) t[k] = k < L ? splat[k * n + (std::size_t)z * dim + x] : (std::uint8_t)0;
        }
}

void Terrain::BlendLayers(const float* w, const float* h, int n, float depth, float* out) {
    n = std::min(std::max(n, 0), (int)kMaxLayers);
    if (depth <= 0.0f) { for (int k = 0; k < n; ++k) out[k] = w[k]; return; }
    float best = -1e30f;
    for (int k = 0; k < n; ++k) if (w[k] > 0.0f) best = std::max(best, w[k] + depth * h[k]);
    float sum = 0.0f;
    for (int k = 0; k < n; ++k) {
        out[k] = w[k] > 0.0f ? std::max(w[k] + depth * h[k] - (best - 0.1f), 0.0f) * w[k] : 0.0f;
        sum += out[k];
    }
    if (sum <= 0.0f) { for (int k = 0; k < n; ++k) out[k] = w[k]; return; }
    for (int k = 0; k < n; ++k) out[k] /= sum;
}

float Terrain::LayerHeight(const Color& texel, bool alphaHeight) {
    const float v = alphaHeight ? texel.a : 0.2126f * texel.r + 0.7152f * texel.g + 0.0722f * texel.b;
    return std::min(1.0f, std::max(0.0f, v));
}

bool Terrain::PictureHasAlpha(const Image& img) {
    const std::uint8_t* d = img.Data();
    const std::size_t px = (std::size_t)img.Width() * (std::size_t)img.Height();
    if (!d) return false;
    for (std::size_t i = 0; i < px; ++i) if (d[i * 4 + 3] < 255) return true;
    return false;
}

void Terrain::PublishSplat() {
    if (layers.empty()) return;
    textures::TouchRegistered(splatName_);   // a new serial: every renderer rebuilds its mips / re-uploads this one picture
    textures::TouchRegistered(weightsName_);
}

namespace {
const char* kHex = "0123456789abcdef";
}

std::string Terrain::EncodeSplat() const {
    std::string out;
    std::size_t i = 0;
    while (i < splat.size()) {
        std::size_t j = i;
        while (j < splat.size() && splat[j] == splat[i]) ++j;
        out += kHex[splat[i] >> 4]; out += kHex[splat[i] & 15];
        out += std::to_string(j - i); out += ';';
        i = j;
    }
    return out;
}

bool Terrain::DecodeSplat(const std::string& text) {
    const std::size_t want = (std::size_t)Dim() * Dim() * layers.size();
    std::vector<std::uint8_t> out;
    out.reserve(want);
    auto hv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::size_t i = 0;
    while (i < text.size()) {
        if (i + 2 >= text.size()) return false;
        int a = hv(text[i]), b = hv(text[i + 1]);
        if (a < 0 || b < 0) return false;
        i += 2;
        std::size_t cnt = 0, digits = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') { cnt = cnt * 10 + (text[i] - '0'); ++i; if (++digits > 9) return false; }
        if (digits == 0 || i >= text.size() || text[i] != ';') return false;
        ++i;
        if (out.size() + cnt > want) return false;
        out.insert(out.end(), cnt, (std::uint8_t)(a * 16 + b));
    }
    if (out.size() != want) return false;
    splat = std::move(out);
    splatSized_ = 0;
    return true;
}

} // namespace okay
