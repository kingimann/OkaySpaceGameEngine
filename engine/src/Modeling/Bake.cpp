// Bake.cpp: normal, displacement and AO maps, and AO into vertex colours (see Bake.hpp for the method and sources).
#include "okay/Modeling/Bake.hpp"
#include "okay/Physics/TriMesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace okay::modeling {

namespace {

constexpr float kPi = 3.14159265358979f;

Vec3 Unit(const Vec3& v) {
    const float l = v.Magnitude();
    return l > 1e-20f ? v * (1.0f / l) : Vec3{0, 0, 1};
}
float ModelSize(const Mesh& m) {
    if (m.vertices.empty()) return 0.0f;
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    return std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
}
Vec3 TriangleFacing(const Mesh& m, int t) {
    const Vec3 a = m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3]];
    return Unit(Vec3::Cross(m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]] - a, m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]] - a));
}
// The facing at barycentric (u, v, w) of triangle t: the smooth normals when the model has them, else the face's.
Vec3 FacingAt(const Mesh& m, int t, float u, float v, float w) {
    if (!m.HasNormals()) return TriangleFacing(m, t);
    const int* i = &m.triangles[(std::size_t)t * 3];
    return Unit(m.normals[(std::size_t)i[0]] * u + m.normals[(std::size_t)i[1]] * v + m.normals[(std::size_t)i[2]] * w);
}

// A small fixed pseudo-random sequence (an integer hash), so a bake is the same every time.
std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
float Rand01(std::uint32_t& state) { state = Hash(state + 0x9E3779B9U); return (float)(state >> 8) * (1.0f / 16777216.0f); }

// Any two directions square to n and to each other.
void Frame(const Vec3& n, Vec3& t, Vec3& b) {
    const Vec3 up = std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    t = Unit(Vec3::Cross(up, n));
    b = Vec3::Cross(n, t);
}

// The share of `rays` cosine-weighted rays above (p, n) that travel `dist` without a hit on any of `trees`.
float Openness(const std::vector<const TriMesh*>& trees, const Vec3& p, const Vec3& n, int rays, float dist, std::uint32_t seed) {
    Vec3 t, b;
    Frame(n, t, b);
    const Vec3 start = p + n * (dist * 1e-3f);
    int open = 0;
    std::uint32_t s = Hash(seed);
    for (int r = 0; r < rays; ++r) {
        // Cosine-weighted direction: a point on the unit disc lifted onto the half sphere.
        const float r1 = Rand01(s), r2 = Rand01(s);
        const float rad = std::sqrt(r1), phi = 2.0f * kPi * r2;
        const float x = rad * std::cos(phi), y = rad * std::sin(phi), z = std::sqrt(std::max(0.0f, 1.0f - r1));
        const Vec3 d = t * x + b * y + n * z;
        bool hit = false;
        for (const TriMesh* tree : trees) {
            float th = 0;
            int tri = -1;
            if (tree->RayLocal(start, d, dist, th, tri)) { hit = true; break; }
        }
        if (!hit) ++open;
    }
    return rays > 0 ? (float)open / (float)rays : 1.0f;
}

// Fill empty texels from their filled neighbours, `rings` times.
void Dilate(Image& img, std::vector<char>& used, int rings) {
    const int w = img.Width(), h = img.Height();
    for (int ring = 0; ring < rings; ++ring) {
        std::vector<char> next = used;
        Image out = img;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (used[(std::size_t)y * w + x]) continue;
                float r = 0, g = 0, bl = 0, a = 0;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h || !used[(std::size_t)yy * w + xx]) continue;
                        const Color c = img.GetPixel(xx, yy);
                        r += c.r; g += c.g; bl += c.b; a += c.a; ++n;
                    }
                if (n == 0) continue;
                out.SetPixel(x, y, Color{r / n, g / n, bl / n, a / n});
                next[(std::size_t)y * w + x] = 1;
            }
        img = std::move(out);
        used = std::move(next);
    }
}

} // namespace

BakeResult BakeTextures(const Mesh& low, const Mesh* high, unsigned what, const BakeOptions& optIn) {
    BakeResult r;
    BakeOptions opt = optIn;
    opt.size = std::clamp(opt.size, 16, 2048);
    opt.aoRays = std::clamp(opt.aoRays, 4, 256);
    opt.dilate = std::clamp(opt.dilate, 0, 32);
    if (what == 0) { r.error = "Nothing to bake: ask for normal, displacement or ao."; return r; }
    if (low.triangles.empty() || low.triangles.size() % 3 != 0) { r.error = "The model has no triangles."; return r; }
    const bool corner = low.HasCornerUVs();
    if (!corner && !low.HasUVs()) { r.error = "The model has no picture wrap (UVs). Unwrap it first (model.apply op unwrap)."; return r; }
    const Mesh& detail = high && !high->triangles.empty() ? *high : low;
    const float size = std::max(ModelSize(low), ModelSize(detail));
    if (!(size > 0) || !std::isfinite(size)) { r.error = "The model has no size."; return r; }
    const float cage = opt.cage > 0 && std::isfinite(opt.cage) ? opt.cage : size * 0.03f;
    const float aoDist = opt.aoDistance > 0 && std::isfinite(opt.aoDistance) ? opt.aoDistance : size * 0.25f;

    TriMesh detailTree;
    detailTree.Build(detail);
    if (detailTree.Empty()) { r.error = "The detailed model has no usable triangles."; return r; }
    const std::vector<const TriMesh*> occluders{&detailTree};

    const int S = opt.size;
    const std::size_t texels = (std::size_t)S * S;
    std::vector<char> used(texels, 0);
    std::vector<float> disp(texels, 0.0f), aoValue(texels, 1.0f);
    std::vector<Vec3> nrm(texels, Vec3{0, 0, 1});
    float range = 0.0f;

    auto uvOf = [&](int t, int k) { return corner ? low.cornerUVs[(std::size_t)t * 3 + k] : low.uvs[(std::size_t)low.triangles[(std::size_t)t * 3 + k]]; };
    for (int t = 0; t < low.TriangleCount(); ++t) {
        if (!low.TriangleUsable(t)) continue;
        const Vec2 q0 = uvOf(t, 0), q1 = uvOf(t, 1), q2 = uvOf(t, 2);
        const float den = (q1.x - q0.x) * (q2.y - q0.y) - (q2.x - q0.x) * (q1.y - q0.y);
        if (!(std::fabs(den) > 1e-12f) || !std::isfinite(den)) continue;   // flat in the picture: no texels
        const int* vi = &low.triangles[(std::size_t)t * 3];
        const Vec3 p0 = low.vertices[(std::size_t)vi[0]], p1 = low.vertices[(std::size_t)vi[1]], p2 = low.vertices[(std::size_t)vi[2]];
        // Tangent frame from the UV derivatives of this triangle (dP/du and dP/dv).
        const Vec3 e1 = p1 - p0, e2 = p2 - p0;
        const float du1 = q1.x - q0.x, dv1 = q1.y - q0.y, du2 = q2.x - q0.x, dv2 = q2.y - q0.y;
        const float inv = 1.0f / den;
        const Vec3 tanU = (e1 * dv2 - e2 * dv1) * inv;
        const Vec3 tanV = (e2 * du1 - e1 * du2) * inv;
        // Texel range this triangle covers (texel centres at (x + 0.5) / S; v = 0 is the bottom row of the picture).
        const float minU = std::min(q0.x, std::min(q1.x, q2.x)), maxU = std::max(q0.x, std::max(q1.x, q2.x));
        const float minV = std::min(q0.y, std::min(q1.y, q2.y)), maxV = std::max(q0.y, std::max(q1.y, q2.y));
        const int x0 = std::max(0, (int)std::floor(minU * S - 0.5f)), x1 = std::min(S - 1, (int)std::ceil(maxU * S - 0.5f));
        const int y0 = std::max(0, (int)std::floor(minV * S - 0.5f)), y1 = std::min(S - 1, (int)std::ceil(maxV * S - 0.5f));
        for (int ty = y0; ty <= y1; ++ty)
            for (int tx = x0; tx <= x1; ++tx) {
                const float u = (tx + 0.5f) / S, v = (ty + 0.5f) / S;
                const float b1 = ((u - q0.x) * (q2.y - q0.y) - (q2.x - q0.x) * (v - q0.y)) * inv;
                const float b2 = ((q1.x - q0.x) * (v - q0.y) - (u - q0.x) * (q1.y - q0.y)) * inv;
                const float b0 = 1.0f - b1 - b2;
                const float tol = -1e-4f;
                if (b0 < tol || b1 < tol || b2 < tol) continue;
                const std::size_t at = (std::size_t)(S - 1 - ty) * S + tx;   // row 0 of the picture is its top (v = 1)
                if (used[at]) continue;
                used[at] = 1;
                ++r.texelsUsed;
                const Vec3 p = p0 * b0 + p1 * b1 + p2 * b2;
                const Vec3 n = FacingAt(low, t, b0, b1, b2);
                // Tangent frame square to n (Gram-Schmidt), bitangent keeping the UV handedness.
                const Vec3 T = Unit(tanU - n * Vec3::Dot(n, tanU));
                const Vec3 B = Vec3::Dot(Vec3::Cross(n, T), tanV) < 0 ? Vec3::Cross(n, T) * -1.0f : Vec3::Cross(n, T);
                Vec3 hitP = p, hitN = n;
                if (&detail != &low && (what & (BakeNormal | BakeDisplacement))) {
                    float th = 0;
                    int tri = -1;
                    if (detailTree.RayLocal(p + n * cage, n * -1.0f, 2.0f * cage, th, tri)) {
                        hitP = p + n * (cage - th);
                        const int src = detailTree.SourceTriangle(tri);
                        // Barycentric of the hit on the detailed triangle, for its smooth facing.
                        const int* hi = &detail.triangles[(std::size_t)src * 3];
                        const Vec3 a = detail.vertices[(std::size_t)hi[0]], bb = detail.vertices[(std::size_t)hi[1]], c = detail.vertices[(std::size_t)hi[2]];
                        const Vec3 fn = Vec3::Cross(bb - a, c - a);
                        const float area = Vec3::Dot(fn, fn);
                        float w1 = 0, w2 = 0;
                        if (area > 1e-30f) {
                            w1 = Vec3::Dot(Vec3::Cross(hitP - a, c - a), fn) / area;
                            w2 = Vec3::Dot(Vec3::Cross(bb - a, hitP - a), fn) / area;
                        }
                        hitN = FacingAt(detail, src, 1.0f - w1 - w2, w1, w2);
                        if (Vec3::Dot(hitN, n) < 0) hitN = hitN * -1.0f;   // a detail face wound the other way
                        disp[at] = cage - th;
                        range = std::max(range, std::fabs(cage - th));
                    } else {
                        ++r.texelsMissed;
                    }
                }
                nrm[at] = Vec3{Vec3::Dot(hitN, T), Vec3::Dot(hitN, B), Vec3::Dot(hitN, n)};
                if (what & BakeAO) {
                    aoValue[at] = Openness(occluders, hitP, hitN, opt.aoRays, aoDist, (std::uint32_t)at * 2654435761U);
                }
            }
    }
    if (r.texelsUsed == 0) { r.error = "The picture wrap covers no texel of a " + std::to_string(S) + " x " + std::to_string(S) + " picture (it may be outside 0..1)."; return r; }
    r.displacementRange = range > 0 ? range : cage;
    double aoSum = 0;
    for (std::size_t i = 0; i < texels; ++i) if (used[i]) aoSum += aoValue[i];
    r.meanAO = (float)(aoSum / r.texelsUsed);

    auto finish = [&](Image& img, auto colourOf, const Color& background) {
        img = Image(S, S);
        img.Fill(background);
        for (std::size_t i = 0; i < texels; ++i) if (used[i]) img.SetPixel((int)(i % S), (int)(i / S), colourOf(i));
        std::vector<char> filled = used;
        Dilate(img, filled, opt.dilate);
    };
    if (what & BakeNormal)
        finish(r.normal, [&](std::size_t i) { const Vec3 n = Unit(nrm[i]); return Color{n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, 1.0f}; }, Color{0.5f, 0.5f, 1.0f, 1.0f});
    if (what & BakeDisplacement)
        finish(r.displacement, [&](std::size_t i) { const float g = 0.5f + disp[i] / (2.0f * r.displacementRange); return Color{g, g, g, 1.0f}; }, Color{0.5f, 0.5f, 0.5f, 1.0f});
    if (what & BakeAO)
        finish(r.ao, [&](std::size_t i) { const float g = aoValue[i]; return Color{g, g, g, 1.0f}; }, Color{1, 1, 1, 1});
    r.ok = true;
    return r;
}

float BakeVertexAO(Mesh& m, int rays, float distance, const std::vector<const Mesh*>& occluders, const Color& tint) {
    if (m.vertices.empty() || m.triangles.empty()) return 1.0f;
    rays = std::clamp(rays, 4, 256);
    const float size = ModelSize(m);
    const float dist = distance > 0 && std::isfinite(distance) ? distance : size * 0.25f;
    std::vector<TriMesh> trees(1 + occluders.size());
    trees[0].Build(m);
    std::vector<const TriMesh*> list{&trees[0]};
    for (std::size_t i = 0; i < occluders.size(); ++i)
        if (occluders[i] && !occluders[i]->triangles.empty()) { trees[i + 1].Build(*occluders[i]); if (!trees[i + 1].Empty()) list.push_back(&trees[i + 1]); }
    // The facing at each vertex: its own normal, else the area-weighted average of the faces around it.
    std::vector<Vec3> n(m.vertices.size(), Vec3{0, 0, 0});
    if (m.HasNormals()) n = m.normals;
    else
        for (int t = 0; t < m.TriangleCount(); ++t) {
            if (!m.TriangleUsable(t)) continue;
            const int* i = &m.triangles[(std::size_t)t * 3];
            const Vec3 c = Vec3::Cross(m.vertices[(std::size_t)i[1]] - m.vertices[(std::size_t)i[0]], m.vertices[(std::size_t)i[2]] - m.vertices[(std::size_t)i[0]]);
            for (int k = 0; k < 3; ++k) n[(std::size_t)i[k]] += c;
        }
    m.vertexColors.assign(m.vertices.size(), tint);
    double sum = 0;
    for (std::size_t v = 0; v < m.vertices.size(); ++v) {
        const float open = Openness(list, m.vertices[v], Unit(n[v]), rays, dist, (std::uint32_t)v * 2654435761U + 7U);
        sum += open;
        m.vertexColors[v] = Color{tint.r * open, tint.g * open, tint.b * open, tint.a};
    }
    return (float)(sum / (double)m.vertices.size());
}

} // namespace okay::modeling
