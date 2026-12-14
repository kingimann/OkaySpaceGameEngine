// ModelViews.cpp: one model drawn flat from fixed sides, outlines from pictures and text, and outline comparison
// (see ModelViews.hpp for the method).
#include "okay/Modeling/ModelViews.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace okay::modeling {

namespace {

const Color kBackground{0.92f, 0.93f, 0.95f, 1.0f};

Vec3 Unit(const Vec3& v) {
    const float l = v.Magnitude();
    return l > 1e-20f ? v * (1.0f / l) : Vec3{0, 0, 1};
}

// The viewer's forward (into the model), right and up for a side.
void Axes(ViewSide s, Vec3& f, Vec3& r, Vec3& u) {
    switch (s) {
        case ViewSide::Front:  f = {0, 0, -1}; r = {1, 0, 0};  u = {0, 1, 0}; break;
        case ViewSide::Back:   f = {0, 0, 1};  r = {-1, 0, 0}; u = {0, 1, 0}; break;
        case ViewSide::Right:  f = {-1, 0, 0}; r = {0, 0, -1}; u = {0, 1, 0}; break;
        case ViewSide::Left:   f = {1, 0, 0};  r = {0, 0, 1};  u = {0, 1, 0}; break;
        case ViewSide::Top:    f = {0, -1, 0}; r = {1, 0, 0};  u = {0, 0, -1}; break;
        case ViewSide::Bottom: f = {0, 1, 0};  r = {1, 0, 0};  u = {0, 0, 1}; break;
        default: {
            // From the front, right and above: the usual corner look at a prop.
            f = Unit(Vec3{-1.0f, -0.8f, -1.0f});
            const Vec3 up{0, 1, 0};
            u = Unit(up - f * Vec3::Dot(up, f));
            r = Vec3::Cross(f, u);
            break;
        }
    }
}

Color FaceColour(const Mesh& m, int t) {
    if (m.HasFaceColors()) return m.triColors[(std::size_t)t];
    if (m.HasSlots() && m.triSlot[(std::size_t)t] >= 0 && m.triSlot[(std::size_t)t] < (int)m.slotColors.size()) return m.slotColors[(std::size_t)m.triSlot[(std::size_t)t]];
    if (m.HasVertexColors()) {
        Color c{0, 0, 0, 1};
        for (int k = 0; k < 3; ++k) {
            const Color v = m.vertexColors[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
            c.r += v.r / 3; c.g += v.g / 3; c.b += v.b / 3;
        }
        return c;
    }
    return Color{0.78f, 0.78f, 0.80f, 1.0f};
}

// Crop an outline to its covered bounds and sample it onto an n x n grid (cell centres, nearest cell).
std::vector<std::uint8_t> Normalised(const ModelView& v, int n, float& aspect) {
    int x0 = v.width, y0 = v.height, x1 = -1, y1 = -1;
    for (int y = 0; y < v.height; ++y)
        for (int x = 0; x < v.width; ++x)
            if (v.covered[(std::size_t)y * v.width + x]) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
    std::vector<std::uint8_t> out((std::size_t)n * n, 0);
    if (x1 < 0) { aspect = 0; return out; }
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    aspect = (float)w / (float)h;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const int sx = x0 + std::min(w - 1, (int)((x + 0.5f) * w / n));
            const int sy = y0 + std::min(h - 1, (int)((y + 0.5f) * h / n));
            out[(std::size_t)y * n + x] = v.covered[(std::size_t)sy * v.width + sx];
        }
    return out;
}

} // namespace

const char* ViewSideName(ViewSide s) {
    switch (s) {
        case ViewSide::Front:  return "front";
        case ViewSide::Back:   return "back";
        case ViewSide::Right:  return "right";
        case ViewSide::Left:   return "left";
        case ViewSide::Top:    return "top";
        case ViewSide::Bottom: return "bottom";
        default:               return "corner";
    }
}
bool ViewSideFromName(const std::string& name, ViewSide& out) {
    std::string w;
    for (char c : name) w += (char)std::tolower((unsigned char)c);
    for (ViewSide s : {ViewSide::Front, ViewSide::Back, ViewSide::Right, ViewSide::Left, ViewSide::Top, ViewSide::Bottom, ViewSide::Corner})
        if (w == ViewSideName(s)) { out = s; return true; }
    return false;
}

std::vector<Vec3> CornerFacings(const Mesh& m, float angleDegrees) {
    const int nt = m.TriangleCount();
    std::vector<Vec3> out((std::size_t)nt * 3, Vec3{0, 0, 1});
    std::vector<Vec3> fn((std::size_t)nt, Vec3{0, 0, 0});   // area-weighted face facings
    for (int t = 0; t < nt; ++t)
        if (m.TriangleUsable(t)) {
            const int* i = &m.triangles[(std::size_t)t * 3];
            fn[(std::size_t)t] = Vec3::Cross(m.vertices[(std::size_t)i[1]] - m.vertices[(std::size_t)i[0]], m.vertices[(std::size_t)i[2]] - m.vertices[(std::size_t)i[0]]);
        }
    if (m.HasNormals()) {
        for (int t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k) {
                const int v = m.triangles[(std::size_t)t * 3 + k];
                out[(std::size_t)t * 3 + k] = v >= 0 && v < (int)m.normals.size() ? Unit(m.normals[(std::size_t)v]) : Unit(fn[(std::size_t)t]);
            }
        return out;
    }
    for (int t = 0; t < nt; ++t) for (int k = 0; k < 3; ++k) out[(std::size_t)t * 3 + k] = Unit(fn[(std::size_t)t]);
    if (!(angleDegrees > 0.0f) || nt == 0) return out;
    // Corners at one place (copies split for the picture wrap count as one point), and the faces around each point.
    const std::vector<int> rep = m.CoincidentReps();
    const std::size_t nv = m.vertices.size();
    std::vector<int> first(nv + 1, 0), list;
    for (int t = 0; t < nt; ++t) if (m.TriangleUsable(t)) for (int k = 0; k < 3; ++k) ++first[(std::size_t)rep[(std::size_t)m.triangles[(std::size_t)t * 3 + k]] + 1];
    for (std::size_t v = 0; v < nv; ++v) first[v + 1] += first[v];
    list.assign((std::size_t)first[nv], 0);
    std::vector<int> fill(first.begin(), first.end() - 1);
    for (int t = 0; t < nt; ++t) if (m.TriangleUsable(t)) for (int k = 0; k < 3; ++k) list[(std::size_t)fill[(std::size_t)rep[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]]++] = t * 3 + k;
    // Creased edges, as pairs of points.
    std::vector<std::uint64_t> creased;
    for (const EdgeCrease& c : m.creases)
        if (c.w > 0 && c.a >= 0 && c.b >= 0 && c.a < (int)nv && c.b < (int)nv) {
            const std::uint64_t a = (std::uint64_t)rep[(std::size_t)c.a], b = (std::uint64_t)rep[(std::size_t)c.b];
            creased.push_back(std::min(a, b) << 32 | std::max(a, b));
        }
    std::sort(creased.begin(), creased.end());
    auto isCreased = [&](int a, int b) {
        if (creased.empty()) return false;
        const std::uint64_t k = (std::uint64_t)std::min(a, b) << 32 | (std::uint64_t)std::max(a, b);
        return std::binary_search(creased.begin(), creased.end(), k);
    };
    const float cosLimit = std::cos(std::min(angleDegrees, 180.0f) * 0.0174532925f);
    std::vector<int> group;
    for (std::size_t v = 0; v < nv; ++v) {
        const int b = first[v], e = first[v + 1], n = e - b;
        if (n == 0) continue;
        // Faces around the point join a group when they share an edge from it that is not creased and they meet at
        // less than the angle (a small union-find over the fan).
        group.resize((std::size_t)n);
        for (int i = 0; i < n; ++i) group[(std::size_t)i] = i;
        auto root = [&](int i) { while (group[(std::size_t)i] != i) i = group[(std::size_t)i] = group[(std::size_t)group[(std::size_t)i]]; return i; };
        for (int i = 0; i < n; ++i) {
            const int ci = list[(std::size_t)(b + i)], ti = ci / 3;
            const Vec3 ui = Unit(fn[(std::size_t)ti]);
            for (int j = i + 1; j < n; ++j) {
                const int cj = list[(std::size_t)(b + j)], tj = cj / 3;
                if (Vec3::Dot(ui, Unit(fn[(std::size_t)tj])) < cosLimit) continue;
                // A shared edge from this point: another point both triangles use.
                int shared = -1;
                for (int ki = 0; ki < 3 && shared < 0; ++ki) {
                    const int pi = rep[(std::size_t)m.triangles[(std::size_t)ti * 3 + ki]];
                    if (pi == (int)v) continue;
                    for (int kj = 0; kj < 3; ++kj) if (rep[(std::size_t)m.triangles[(std::size_t)tj * 3 + kj]] == pi) { shared = pi; break; }
                }
                if (shared < 0 || isCreased((int)v, shared)) continue;
                const int ri = root(i), rj = root(j);
                if (ri != rj) group[(std::size_t)rj] = ri;
            }
        }
        // Each corner takes the summed facing of its group.
        for (int i = 0; i < n; ++i) {
            Vec3 sum{0, 0, 0};
            const int ri = root(i);
            for (int j = 0; j < n; ++j) if (root(j) == ri) sum = sum + fn[(std::size_t)(list[(std::size_t)(b + j)] / 3)];
            out[(std::size_t)list[(std::size_t)(b + i)]] = Unit(sum);
        }
    }
    return out;
}

namespace {

// Linear light from a colour (a plain 2.2 gamma), and back.
float ToLinear(float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f); }
float ToDisplay(float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f); }

// The model drawn into a grid `w` x `h` of cells `cell` units wide, its top-left corner at (originR, originU) across
// and up. depth gets the nearest depth along f (1e30 where nothing is), covered 1 where the model is.
void Rasterise(const Mesh& mesh, const Vec3& f, const Vec3& r, const Vec3& u, float originR, float originU, float cell, int w, int h,
               const ViewLook& look, std::vector<std::uint8_t>& covered, std::vector<float>& depth, std::vector<Color>& colour) {
    const std::size_t n = (std::size_t)w * h;
    covered.assign(n, 0);
    depth.assign(n, 1e30f);
    colour.assign(n, kBackground);
    std::vector<Vec3> facing;
    if (look.shaded) facing = CornerFacings(mesh, look.smoothAngle);
    const bool cornerUV = mesh.HasCornerUVs(), vertexUV = mesh.HasUVs();
    const bool maps = (look.normalMap && look.normalMap->Valid()) || (look.aoMap && look.aoMap->Valid()) || (look.colourMap && look.colourMap->Valid());
    const bool useUV = look.shaded && maps && (cornerUV || vertexUV);
    // Three lights in view terms (toward the light): the key above and to the left, the fill from the right, the rim behind.
    const Vec3 toViewer = f * -1.0f;
    const Vec3 key = Unit(toViewer * 0.6f + u * 0.8f + r * -0.85f);
    const Vec3 fill = Unit(toViewer * 0.8f + r * 1.0f + u * -0.15f);
    const Vec3 rim = Unit(toViewer * -1.0f + u * 0.6f + r * 0.45f);
    const Vec3 half = Unit(key + toViewer);
    const Vec3 flatLight = Unit(f * -1.0f + u * 0.6f + r * 0.35f);
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        if (!mesh.TriangleUsable(t)) continue;
        float px[3], py[3], pd[3];
        Vec3 corner[3];
        bool finite = true;
        for (int k = 0; k < 3; ++k) {
            corner[k] = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            if (!std::isfinite(corner[k].x + corner[k].y + corner[k].z)) finite = false;
            px[k] = (Vec3::Dot(corner[k], r) - originR) / cell;   // in cells, x to the right
            py[k] = (originU - Vec3::Dot(corner[k], u)) / cell;   // in cells, y down
            pd[k] = Vec3::Dot(corner[k], f);
        }
        if (!finite) continue;
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (!(std::fabs(area) > 1e-12f)) continue;   // seen edge-on: covers no cell centre
        Vec3 nrm = Unit(Vec3::Cross(corner[1] - corner[0], corner[2] - corner[0]));
        const bool away = Vec3::Dot(nrm, f) > 0;
        if (away) nrm = nrm * -1.0f;   // two-sided: the side toward the viewer
        const Color base = FaceColour(mesh, t);
        Color flatShade{};
        if (!look.shaded) {
            const float lit = 0.3f + 0.7f * std::max(0.0f, Vec3::Dot(nrm, flatLight));
            flatShade = Color{base.r * lit, base.g * lit, base.b * lit, 1.0f};
        }
        // The triangle's picture wrap and its tangent frame (as Modeling/Bake builds it).
        Vec2 q[3]{};
        Vec3 tanU{1, 0, 0}, tanV{0, 1, 0};
        bool hasFrame = false;
        if (useUV) {
            for (int k = 0; k < 3; ++k) q[k] = cornerUV ? mesh.cornerUVs[(std::size_t)t * 3 + k] : mesh.uvs[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            const float du1 = q[1].x - q[0].x, dv1 = q[1].y - q[0].y, du2 = q[2].x - q[0].x, dv2 = q[2].y - q[0].y;
            const float den = du1 * dv2 - du2 * dv1;
            if (std::fabs(den) > 1e-12f && std::isfinite(den)) {
                const Vec3 e1 = corner[1] - corner[0], e2 = corner[2] - corner[0];
                tanU = (e1 * dv2 - e2 * dv1) * (1.0f / den);
                tanV = (e2 * du1 - e1 * du2) * (1.0f / den);
                hasFrame = true;
            }
        }
        const Color baseLin{ToLinear(base.r), ToLinear(base.g), ToLinear(base.b), 1.0f};
        const int x0 = std::max(0, (int)std::floor(std::min(px[0], std::min(px[1], px[2])))), x1 = std::min(w - 1, (int)std::ceil(std::max(px[0], std::max(px[1], px[2]))));
        const int y0 = std::max(0, (int)std::floor(std::min(py[0], std::min(py[1], py[2])))), y1 = std::min(h - 1, (int)std::ceil(std::max(py[0], std::max(py[1], py[2]))));
        const float inv = 1.0f / area;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float cx = x + 0.5f, cy = y + 0.5f;
                const float w0 = ((px[1] - cx) * (py[2] - cy) - (px[2] - cx) * (py[1] - cy)) * inv;
                const float w1 = ((px[2] - cx) * (py[0] - cy) - (px[0] - cx) * (py[2] - cy)) * inv;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
                const float d = w0 * pd[0] + w1 * pd[1] + w2 * pd[2];
                const std::size_t at = (std::size_t)y * w + x;
                if (d >= depth[at]) continue;
                depth[at] = d;
                covered[at] = 1;
                if (!look.shaded) { colour[at] = flatShade; continue; }
                const Vec3* fc = &facing[(std::size_t)t * 3];
                Vec3 nS = Unit(fc[0] * w0 + fc[1] * w1 + fc[2] * w2);
                if (away) nS = nS * -1.0f;
                float ao = 1.0f;
                Color tex{1, 1, 1, 1};
                if (useUV) {
                    const float uu = q[0].x * w0 + q[1].x * w1 + q[2].x * w2, vv = q[0].y * w0 + q[1].y * w1 + q[2].y * w2;
                    // (v = 0 is the bottom of the picture, row 0 its top)
                    if (look.aoMap && look.aoMap->Valid()) { const Color a = look.aoMap->Sample(uu, 1.0f - vv); ao = (a.r + a.g + a.b) / 3.0f; }
                    if (look.colourMap && look.colourMap->Valid()) { const Color c = look.colourMap->Sample(uu, 1.0f - vv); tex = Color{ToLinear(c.r), ToLinear(c.g), ToLinear(c.b), 1}; }
                    if (hasFrame && look.normalMap && look.normalMap->Valid() && look.normalStrength > 0.0f) {
                        const Color c = look.normalMap->Sample(uu, 1.0f - vv);
                        const Vec3 nGeo = away ? nS * -1.0f : nS;   // the frame is built on the model's own side
                        const Vec3 T = Unit(tanU - nGeo * Vec3::Dot(nGeo, tanU));
                        const Vec3 Bc = Vec3::Cross(nGeo, T);
                        const Vec3 B = Vec3::Dot(Bc, tanV) < 0 ? Bc * -1.0f : Bc;
                        const float s = std::min(look.normalStrength, 4.0f);
                        Vec3 tn{(c.r * 2.0f - 1.0f) * s, (c.g * 2.0f - 1.0f) * s, c.b * 2.0f - 1.0f};
                        Vec3 mapped = Unit(T * tn.x + B * tn.y + nGeo * tn.z);
                        nS = away ? mapped * -1.0f : mapped;
                    }
                }
                // (the key and fill wrap a little past the edge of the lit side, so the light fades out softly)
                const float kd = std::max(0.0f, (Vec3::Dot(nS, key) + 0.15f) / 1.15f);
                const float fd = std::max(0.0f, (Vec3::Dot(nS, fill) + 0.3f) / 1.3f);
                const float rd = std::max(0.0f, Vec3::Dot(nS, rim));
                const float sky = 0.5f + 0.5f * Vec3::Dot(nS, u);              // soft light from above, darker below
                const float spec = std::pow(std::max(0.0f, Vec3::Dot(nS, half)), 40.0f) * 0.22f * std::min(1.0f, kd * 4.0f);
                const float diffuse = 1.1f * kd + 0.28f * fd * (0.5f + 0.5f * ao) + 0.14f * (0.4f + 0.6f * sky) * ao;
                const float rimLight = 0.45f * rd * rd;
                Color o;
                o.r = ToDisplay(baseLin.r * tex.r * diffuse * (0.35f + 0.65f * ao) + spec * ao + rimLight);
                o.g = ToDisplay(baseLin.g * tex.g * diffuse * (0.35f + 0.65f * ao) + spec * ao + rimLight);
                o.b = ToDisplay(baseLin.b * tex.b * diffuse * (0.35f + 0.65f * ao) + spec * ao + rimLight * 1.05f);
                o.a = 1.0f;
                colour[at] = o;
            }
    }
}

} // namespace

ModelView ViewModel(const Mesh& mesh, ViewSide side, int cells) { return ViewModel(mesh, side, cells, ViewLook()); }

ModelView ViewModel(const Mesh& mesh, ViewSide side, int cells, const ViewLook& look) {
    ModelView v;
    v.side = side;
    cells = std::clamp(cells, 8, 1024);
    Vec3 f, r, u;
    Axes(side, f, r, u);
    // The model's extent across (r), up (u) and in depth (f), over the usable triangles' corners.
    float r0 = 1e30f, r1 = -1e30f, u0 = 1e30f, u1 = -1e30f, d0 = 1e30f, d1 = -1e30f;
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        if (!mesh.TriangleUsable(t)) continue;
        for (int k = 0; k < 3; ++k) {
            const Vec3 p = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            if (!std::isfinite(p.x + p.y + p.z)) continue;
            const float a = Vec3::Dot(p, r), b = Vec3::Dot(p, u), c = Vec3::Dot(p, f);
            r0 = std::min(r0, a); r1 = std::max(r1, a); u0 = std::min(u0, b); u1 = std::max(u1, b); d0 = std::min(d0, c); d1 = std::max(d1, c);
        }
    }
    if (!(r1 >= r0) || !(u1 >= u0)) { v.width = v.height = cells; v.covered.assign((std::size_t)cells * cells, 0); v.depth.assign(v.covered.size(), 0.0f); v.colour.assign(v.covered.size(), kBackground); return v; }
    v.worldWidth = r1 - r0;
    v.worldHeight = u1 - u0;
    const float longest = std::max(v.worldWidth, v.worldHeight);
    v.cell = longest > 1e-12f ? longest / (float)(cells - 2) : 1.0f;
    v.width = std::clamp((int)std::ceil(v.worldWidth / v.cell - 1e-4f) + 2, 3, cells);
    v.height = std::clamp((int)std::ceil(v.worldHeight / v.cell - 1e-4f) + 2, 3, cells);
    const std::size_t n = (std::size_t)v.width * v.height;
    // Centre the model in the grid.
    const float originR = (r0 + r1) * 0.5f - v.width * v.cell * 0.5f;
    const float originU = (u0 + u1) * 0.5f + v.height * v.cell * 0.5f;
    const float depthSpan = std::max(d1 - d0, 1e-9f);
    const int s = look.shaded ? std::clamp(look.samples, 1, 4) : 1;
    if (s == 1) {
        Rasterise(mesh, f, r, u, originR, originU, v.cell, v.width, v.height, look, v.covered, v.depth, v.colour);
    } else {
        // Several samples per cell: covered where the middle sample is (so the outline is the plain view's), the colour
        // the mean of the samples (the background where a sample misses), the depth the nearest.
        std::vector<std::uint8_t> cov;
        std::vector<float> dep;
        std::vector<Color> col;
        const int W = v.width * s, H = v.height * s;
        Rasterise(mesh, f, r, u, originR, originU, v.cell / (float)s, W, H, look, cov, dep, col);
        v.covered.assign(n, 0);
        v.depth.assign(n, 1e30f);
        v.colour.assign(n, kBackground);
        std::vector<std::uint8_t> middle;
        std::vector<float> middleDepth;
        std::vector<Color> unused;
        Rasterise(mesh, f, r, u, originR, originU, v.cell, v.width, v.height, ViewLook(), middle, middleDepth, unused);
        for (int y = 0; y < v.height; ++y)
            for (int x = 0; x < v.width; ++x) {
                float cr = 0, cg = 0, cb = 0;
                for (int sy = 0; sy < s; ++sy)
                    for (int sx = 0; sx < s; ++sx) {
                        const Color c = col[(std::size_t)(y * s + sy) * W + (std::size_t)(x * s + sx)];
                        cr += c.r; cg += c.g; cb += c.b;
                    }
                const float k = 1.0f / (float)(s * s);
                const std::size_t at = (std::size_t)y * v.width + x;
                v.colour[at] = Color{cr * k, cg * k, cb * k, 1.0f};
                v.covered[at] = middle[at];
                v.depth[at] = middleDepth[at];
            }
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (v.covered[i]) { ++v.coveredCells; v.depth[i] = std::clamp((v.depth[i] - d0) / depthSpan, 0.0f, 1.0f); }
        else v.depth[i] = 0.0f;
    }
    return v;
}

Image ModelView::ToImage(int scale) const {
    scale = std::clamp(scale, 1, 64);
    Image img(width * scale, height * scale);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const std::size_t at = (std::size_t)y * width + x;
            const Color c = at < colour.size() ? colour[at] : (covered[at] ? Color{0.2f, 0.2f, 0.2f, 1} : kBackground);
            for (int sy = 0; sy < scale; ++sy)
                for (int sx = 0; sx < scale; ++sx) img.SetPixel(x * scale + sx, y * scale + sy, c);
        }
    return img;
}

std::string ViewText(const ModelView& v) {
    static const char kRamp[] = "@%#*+=-:.";   // near to far
    std::string out;
    out.reserve((std::size_t)(v.width + 1) * v.height);
    for (int y = 0; y < v.height; ++y) {
        std::string row;
        for (int x = 0; x < v.width; ++x) {
            const std::size_t at = (std::size_t)y * v.width + x;
            if (!v.covered[at]) { row += ' '; continue; }
            const float d = at < v.depth.size() ? v.depth[at] : 0.0f;
            row += kRamp[std::clamp((int)(d * 8.999f), 0, 8)];
        }
        while (!row.empty() && row.back() == ' ') row.pop_back();
        out += row;
        out += '\n';
    }
    return out;
}

ModelView SilhouetteFromImage(const Image& img, float threshold) {
    ModelView v;
    if (!img.Valid()) return v;
    v.width = img.Width();
    v.height = img.Height();
    v.covered.assign((std::size_t)v.width * v.height, 0);
    bool seeThrough = false;
    for (int y = 0; y < v.height && !seeThrough; ++y)
        for (int x = 0; x < v.width; ++x) if (img.GetPixel(x, y).a < 0.5f) { seeThrough = true; break; }
    const Color corner = img.GetPixel(0, 0);
    threshold = std::isfinite(threshold) ? std::clamp(threshold, 0.0f, 1.0f) : 0.25f;
    for (int y = 0; y < v.height; ++y)
        for (int x = 0; x < v.width; ++x) {
            const Color c = img.GetPixel(x, y);
            const bool on = seeThrough ? c.a >= 0.5f
                                       : std::max(std::fabs(c.r - corner.r), std::max(std::fabs(c.g - corner.g), std::fabs(c.b - corner.b))) > threshold;
            if (on) { v.covered[(std::size_t)y * v.width + x] = 1; ++v.coveredCells; }
        }
    return v;
}

ModelView SilhouetteFromText(const std::vector<std::string>& rows) {
    ModelView v;
    std::size_t w = 0;
    for (const std::string& r : rows) w = std::max(w, r.size());
    if (w == 0 || rows.empty() || w > 4096 || rows.size() > 4096) return v;
    v.width = (int)w;
    v.height = (int)rows.size();
    v.covered.assign(w * rows.size(), 0);
    for (std::size_t y = 0; y < rows.size(); ++y)
        for (std::size_t x = 0; x < rows[y].size(); ++x)
            if (rows[y][x] != ' ' && rows[y][x] != '.') { v.covered[y * w + x] = 1; ++v.coveredCells; }
    return v;
}

SilhouetteMatch CompareSilhouettes(const ModelView& model, const ModelView& reference, int cells) {
    SilhouetteMatch m;
    cells = std::clamp(cells, 8, 512);
    if (model.coveredCells == 0 || reference.coveredCells == 0) return m;
    const std::vector<std::uint8_t> a = Normalised(model, cells, m.aspectModel);
    const std::vector<std::uint8_t> b = Normalised(reference, cells, m.aspectReference);
    int both = 0, either = 0;
    for (std::size_t i = 0; i < a.size(); ++i) { both += a[i] && b[i]; either += a[i] || b[i]; }
    m.overlap = either > 0 ? (float)both / (float)either : 0.0f;
    m.ok = true;
    return m;
}

Image OutlineOverlay(const ModelView& model, const ModelView& reference, int cells, int scale) {
    cells = std::clamp(cells, 8, 512);
    scale = std::clamp(scale, 1, 16);
    float am = 0, ar = 0;
    const std::vector<std::uint8_t> a = Normalised(model, cells, am);
    const std::vector<std::uint8_t> b = Normalised(reference, cells, ar);
    Image img(cells * scale, cells * scale);
    for (int y = 0; y < cells; ++y)
        for (int x = 0; x < cells; ++x) {
            const std::size_t i = (std::size_t)y * cells + x;
            const Color c = a[i] && b[i] ? Color{0.55f, 0.55f, 0.55f, 1} : a[i] ? Color{0.85f, 0.2f, 0.2f, 1} : b[i] ? Color{0.2f, 0.35f, 0.9f, 1} : Color{1, 1, 1, 1};
            for (int py = 0; py < scale; ++py)
                for (int px = 0; px < scale; ++px) img.SetPixel(x * scale + px, y * scale + py, c);
        }
    return img;
}

} // namespace okay::modeling
