// Sculpt strokes (see Sculpt.hpp for what each brush does and what this was written from).
#include "okay/Modeling/Sculpt.hpp"
#include "okay/Modeling/Measure.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace okay::modeling {

namespace {
using Clock = std::chrono::steady_clock;
double Since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

const char* const kBrushWords[] = {"grab", "inflate", "smooth", "flatten", "pinch", "draw", "clay", "crease", "layer", "mask"};
const char* const kFalloffWords[] = {"smooth", "linear", "sharp", "root", "sphere", "constant"};

std::uint64_t CellKey(long long x, long long y, long long z) {
    return ((std::uint64_t)(x & 0x1FFFFF) << 42) | ((std::uint64_t)(y & 0x1FFFFF) << 21) | (std::uint64_t)(z & 0x1FFFFF);
}

// The model as the stroke sees it: one group per point (copies welded), the triangles on groups, and a grid.
struct Session {
    Mesh& m;
    std::vector<int> group;                 // mesh vertex -> group
    std::vector<Vec3> pos;                  // group positions (current)
    std::vector<Vec3> start;                // group positions when the stroke began (Layer, and the write-back)
    std::vector<int> tri;                   // 3 groups per triangle (-1 = removed by dynamic detail)
    std::vector<std::vector<int>> vtris;    // group -> triangles
    std::vector<char> dead;                 // group removed by a collapse
    std::vector<float> mask;                // group mask (empty: none)
    // Grid of groups, cells `cell` wide.
    float cell = 1.0f;
    Vec3 lo{0, 0, 0};
    std::unordered_map<std::uint64_t, std::vector<int>> cells;
    explicit Session(Mesh& mesh) : m(mesh) {}

    void CellOf(const Vec3& p, long long& x, long long& y, long long& z) const {
        x = (long long)std::floor((p.x - lo.x) / cell); y = (long long)std::floor((p.y - lo.y) / cell); z = (long long)std::floor((p.z - lo.z) / cell);
    }
    void Insert(int g) { long long x, y, z; CellOf(pos[(std::size_t)g], x, y, z); cells[CellKey(x, y, z)].push_back(g); }
    void Remove(int g, const Vec3& at) {
        long long x, y, z; CellOf(at, x, y, z);
        auto it = cells.find(CellKey(x, y, z));
        if (it == cells.end()) return;
        auto& v = it->second;
        auto f = std::find(v.begin(), v.end(), g);
        if (f != v.end()) { *f = v.back(); v.pop_back(); }
    }
    void Move(int g, const Vec3& to) {
        long long x0, y0, z0, x1, y1, z1;
        CellOf(pos[(std::size_t)g], x0, y0, z0); CellOf(to, x1, y1, z1);
        if (x0 != x1 || y0 != y1 || z0 != z1) { Remove(g, pos[(std::size_t)g]); pos[(std::size_t)g] = to; Insert(g); }
        else pos[(std::size_t)g] = to;
    }
    // Groups strictly within `r` of `c`.
    void Query(const Vec3& c, float r, std::vector<int>& out) const {
        out.clear();
        long long x0, y0, z0, x1, y1, z1;
        CellOf(c - Vec3{r, r, r}, x0, y0, z0); CellOf(c + Vec3{r, r, r}, x1, y1, z1);
        const float r2 = r * r;
        for (long long x = x0; x <= x1; ++x) for (long long y = y0; y <= y1; ++y) for (long long z = z0; z <= z1; ++z) {
            auto it = cells.find(CellKey(x, y, z));
            if (it == cells.end()) continue;
            for (int g : it->second) if ((pos[(std::size_t)g] - c).SqrMagnitude() < r2) out.push_back(g);
        }
        std::sort(out.begin(), out.end());   // a fixed order, so the same stroke gives the same sums
    }
    Vec3 Normal(int g) const {             // area-weighted facing of a group
        Vec3 n{0, 0, 0};
        for (int t : vtris[(std::size_t)g]) {
            const int a = tri[(std::size_t)t * 3], b = tri[(std::size_t)t * 3 + 1], c = tri[(std::size_t)t * 3 + 2];
            if (a < 0) continue;
            n += Vec3::Cross(pos[(std::size_t)b] - pos[(std::size_t)a], pos[(std::size_t)c] - pos[(std::size_t)a]);
        }
        return n.SqrMagnitude() > 1e-20f ? n.Normalized() : n;
    }
    // The mean of the groups that share a triangle edge with g (g itself when it has none).
    Vec3 NeighbourMean(int g, std::vector<int>& scratch) const {
        scratch.clear();
        for (int t : vtris[(std::size_t)g]) {
            const int* c = &tri[(std::size_t)t * 3];
            if (c[0] < 0) continue;
            for (int k = 0; k < 3; ++k) if (c[k] == g) { for (int o : {c[(k + 1) % 3], c[(k + 2) % 3]}) if (o != g) scratch.push_back(o); }
        }
        std::sort(scratch.begin(), scratch.end());
        scratch.erase(std::unique(scratch.begin(), scratch.end()), scratch.end());
        if (scratch.empty()) return pos[(std::size_t)g];
        Vec3 s{0, 0, 0};
        for (int h : scratch) s += pos[(std::size_t)h];
        return s * (1.0f / (float)scratch.size());
    }
};

// Weld the mesh's copies into groups: points within 1e-5 of the model's size are one (a grid of cells twice that wide,
// each point checked against the groups in the 8 cells it can reach).
void BuildGroups(Session& s) {
    Mesh& m = s.m;
    const std::size_t n = m.vertices.size();
    Vec3 lo = m.vertices[0], hi = m.vertices[0];
    for (const Vec3& p : m.vertices) {
        lo.x = std::fmin(lo.x, p.x); lo.y = std::fmin(lo.y, p.y); lo.z = std::fmin(lo.z, p.z);
        hi.x = std::fmax(hi.x, p.x); hi.y = std::fmax(hi.y, p.y); hi.z = std::fmax(hi.z, p.z);
    }
    const float extent = std::fmax(std::fmax(hi.x - lo.x, hi.y - lo.y), std::fmax(hi.z - lo.z, 1e-3f));
    const float tol = extent * 1e-5f, w = 2.0f * tol;
    std::unordered_map<std::uint64_t, std::vector<int>> cells;   // cell -> groups whose first point is in it
    cells.reserve(n);
    s.group.assign(n, 0);
    s.pos.clear(); s.pos.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3 p = m.vertices[i];
        const float fx = (p.x - lo.x) / w, fy = (p.y - lo.y) / w, fz = (p.z - lo.z) / w;
        const long long cx = (long long)std::floor(fx), cy = (long long)std::floor(fy), cz = (long long)std::floor(fz);
        const long long sx = fx - (float)cx < 0.5f ? -1 : 1, sy = fy - (float)cy < 0.5f ? -1 : 1, sz = fz - (float)cz < 0.5f ? -1 : 1;
        int found = -1;
        for (int k = 0; k < 8 && found < 0; ++k) {
            auto it = cells.find(CellKey(cx + ((k & 1) ? sx : 0), cy + ((k & 2) ? sy : 0), cz + ((k & 4) ? sz : 0)));
            if (it == cells.end()) continue;
            for (int g : it->second) if ((s.pos[(std::size_t)g] - p).Magnitude() <= tol) { found = g; break; }
        }
        if (found < 0) { found = (int)s.pos.size(); s.pos.push_back(p); cells[CellKey(cx, cy, cz)].push_back(found); }
        s.group[i] = found;
    }
}

void BuildTopology(Session& s) {
    const Mesh& m = s.m;
    const int nv = (int)m.vertices.size();
    const std::size_t ng = s.pos.size();
    s.tri.clear(); s.tri.reserve(m.triangles.size());
    s.vtris.assign(ng, {});
    for (std::size_t t = 0; t + 2 < m.triangles.size(); t += 3) {
        const int a = m.triangles[t], b = m.triangles[t + 1], c = m.triangles[t + 2];
        int ga = -1, gb = -1, gc = -1;
        if (a >= 0 && b >= 0 && c >= 0 && a < nv && b < nv && c < nv) { ga = s.group[(std::size_t)a]; gb = s.group[(std::size_t)b]; gc = s.group[(std::size_t)c]; }
        const int id = (int)(s.tri.size() / 3);
        s.tri.push_back(ga); s.tri.push_back(gb); s.tri.push_back(gc);
        if (ga < 0) continue;
        s.vtris[(std::size_t)ga].push_back(id);
        if (gb != ga) s.vtris[(std::size_t)gb].push_back(id);
        if (gc != ga && gc != gb) s.vtris[(std::size_t)gc].push_back(id);
    }
    s.dead.assign(ng, 0);
}

void BuildGrid(Session& s, float radius) {
    s.cell = std::max(radius, 1e-6f);
    s.lo = s.pos.empty() ? Vec3{0, 0, 0} : s.pos[0];
    for (const Vec3& p : s.pos) { s.lo.x = std::fmin(s.lo.x, p.x); s.lo.y = std::fmin(s.lo.y, p.y); s.lo.z = std::fmin(s.lo.z, p.z); }
    s.cells.clear();
    for (int g = 0; g < (int)s.pos.size(); ++g) if (!s.dead[(std::size_t)g]) s.Insert(g);
}

// ---- Dynamic detail ---------------------------------------------------------------------------------------------
struct Detail {
    Session& s;
    std::vector<int> triSlot;     // carried per triangle (empty: none)
    std::vector<int> triPart;     // the part id, carried the same way (Mesh::triPart)
    std::vector<Color> triColor;
    long long liveTris = 0;
    int split = 0, collapsed = 0;
    explicit Detail(Session& ss) : s(ss) {}

    // The triangles that use both a and b.
    void Shared(int a, int b, std::vector<int>& out) const {
        out.clear();
        for (int t : s.vtris[(std::size_t)a]) {
            const int* c = &s.tri[(std::size_t)t * 3];
            if (c[0] >= 0 && (c[0] == b || c[1] == b || c[2] == b)) out.push_back(t);
        }
    }
    int AddTri(int a, int b, int c, int from) {
        const int id = (int)(s.tri.size() / 3);
        s.tri.push_back(a); s.tri.push_back(b); s.tri.push_back(c);
        s.vtris[(std::size_t)a].push_back(id); s.vtris[(std::size_t)b].push_back(id); s.vtris[(std::size_t)c].push_back(id);
        if (!triSlot.empty()) triSlot.push_back(triSlot[(std::size_t)from]);
        if (!triPart.empty()) triPart.push_back(triPart[(std::size_t)from]);
        if (!triColor.empty()) triColor.push_back(triColor[(std::size_t)from]);
        ++liveTris;
        return id;
    }
    static void Drop(std::vector<int>& v, int x) { auto f = std::find(v.begin(), v.end(), x); if (f != v.end()) { *f = v.back(); v.pop_back(); } }

    // Split edge a-b at its middle. Returns the new group, or -1.
    int Split(int a, int b, std::vector<int>& scratch) {
        Shared(a, b, scratch);
        if (scratch.empty()) return -1;
        const int mid = (int)s.pos.size();
        s.pos.push_back((s.pos[(std::size_t)a] + s.pos[(std::size_t)b]) * 0.5f);
        s.start.push_back((s.start[(std::size_t)a] + s.start[(std::size_t)b]) * 0.5f);
        s.vtris.emplace_back();
        s.dead.push_back(0);
        if (!s.mask.empty()) s.mask.push_back((s.mask[(std::size_t)a] + s.mask[(std::size_t)b]) * 0.5f);
        s.Insert(mid);
        const std::vector<int> faces = scratch;
        for (int t : faces) {
            int* c = &s.tri[(std::size_t)t * 3];
            int k = 0;                                     // the corner where the edge starts, in this triangle's order
            for (; k < 3; ++k) if ((c[k] == a && c[(k + 1) % 3] == b) || (c[k] == b && c[(k + 1) % 3] == a)) break;
            if (k == 3) continue;
            const int x = c[k], y = c[(k + 1) % 3], o = c[(k + 2) % 3];
            c[(k + 1) % 3] = mid;                          // (x, mid, o)
            Drop(s.vtris[(std::size_t)y], t);
            s.vtris[(std::size_t)mid].push_back(t);
            AddTri(mid, y, o, t);                          // (mid, y, o)
        }
        ++split;
        return mid;
    }

    // Collapse edge a-b into a at its middle. False (nothing changed) when it would tear or fold the surface.
    bool Collapse(int a, int b, std::vector<int>& shared, std::vector<int>& scratch) {
        Shared(a, b, shared);
        if (shared.size() != 2) return false;              // a border or a non-manifold edge stays
        // Link condition: the corners joined to both a and b are exactly the two across the edge.
        std::vector<int> opp;
        for (int t : shared) { const int* c = &s.tri[(std::size_t)t * 3]; for (int k = 0; k < 3; ++k) if (c[k] != a && c[k] != b) opp.push_back(c[k]); }
        scratch.clear();
        for (int t : s.vtris[(std::size_t)a]) { const int* c = &s.tri[(std::size_t)t * 3]; if (c[0] >= 0) for (int k = 0; k < 3; ++k) if (c[k] != a) scratch.push_back(c[k]); }
        std::sort(scratch.begin(), scratch.end());
        scratch.erase(std::unique(scratch.begin(), scratch.end()), scratch.end());
        int common = 0;
        for (int t : s.vtris[(std::size_t)b]) {
            const int* c = &s.tri[(std::size_t)t * 3];
            if (c[0] < 0) continue;
            for (int k = 0; k < 3; ++k) if (c[k] != b && c[k] != a && std::binary_search(scratch.begin(), scratch.end(), c[k])) ++common;
        }
        // Each common neighbour appears in two of b's triangles (it is on the fan twice); the two across the edge are expected.
        if (common > 4 || opp.size() != 2 || opp[0] == opp[1]) return false;
        const Vec3 at = (s.pos[(std::size_t)a] + s.pos[(std::size_t)b]) * 0.5f;
        // No triangle may turn over (or fold sharply) when its corner moves to `at`.
        for (int v : {a, b})
            for (int t : s.vtris[(std::size_t)v]) {
                const int* c = &s.tri[(std::size_t)t * 3];
                if (c[0] < 0 || std::find(shared.begin(), shared.end(), t) != shared.end()) continue;
                Vec3 p[3], q[3];
                for (int k = 0; k < 3; ++k) { p[k] = s.pos[(std::size_t)c[k]]; q[k] = (c[k] == a || c[k] == b) ? at : p[k]; }
                const Vec3 n0 = Vec3::Cross(p[1] - p[0], p[2] - p[0]), n1 = Vec3::Cross(q[1] - q[0], q[2] - q[0]);
                if (Vec3::Dot(n0, n1) <= 0.2f * n0.Magnitude() * n1.Magnitude()) return false;
            }
        for (int t : shared) {
            int* c = &s.tri[(std::size_t)t * 3];
            for (int k = 0; k < 3; ++k) Drop(s.vtris[(std::size_t)c[k]], t);
            c[0] = c[1] = c[2] = -1;
            --liveTris;
        }
        for (int t : s.vtris[(std::size_t)b]) {
            int* c = &s.tri[(std::size_t)t * 3];
            for (int k = 0; k < 3; ++k) if (c[k] == b) c[k] = a;
            s.vtris[(std::size_t)a].push_back(t);
        }
        s.vtris[(std::size_t)b].clear();
        s.Remove(b, s.pos[(std::size_t)b]);
        s.dead[(std::size_t)b] = 1;
        s.Move(a, at);
        s.start[(std::size_t)a] = (s.start[(std::size_t)a] + s.start[(std::size_t)b]) * 0.5f;
        if (!s.mask.empty()) s.mask[(std::size_t)a] = std::max(s.mask[(std::size_t)a], s.mask[(std::size_t)b]);
        ++collapsed;
        return true;
    }

    // Before a dab: refine and coarsen the triangles under the brush toward edges of `detail`.
    bool Refine(const std::vector<Vec3>& centres, float radius, float detail, std::vector<int>& region) {
        const float maxLen = detail, minLen = detail * 0.4f;
        std::vector<int> shared, scratch, cand;
        for (int pass = 0; pass < 6; ++pass) {
            int changed = 0;
            // Long edges under the brush, longest first.
            std::vector<std::pair<float, std::pair<int, int>>> longEdges;
            for (const Vec3& c : centres) {
                s.Query(c, radius, region);
                for (int g : region)
                    for (int t : s.vtris[(std::size_t)g]) {
                        const int* cc = &s.tri[(std::size_t)t * 3];
                        if (cc[0] < 0) continue;
                        for (int k = 0; k < 3; ++k) {
                            const int x = cc[k], y = cc[(k + 1) % 3];
                            if (x != g && y != g) continue;
                            const float len = (s.pos[(std::size_t)x] - s.pos[(std::size_t)y]).Magnitude();
                            if (len > maxLen) longEdges.push_back({len, {std::min(x, y), std::max(x, y)}});
                        }
                    }
            }
            std::sort(longEdges.begin(), longEdges.end(), [](const auto& p, const auto& q) { return p.first > q.first || (p.first == q.first && p.second < q.second); });
            longEdges.erase(std::unique(longEdges.begin(), longEdges.end(), [](const auto& p, const auto& q) { return p.second == q.second; }), longEdges.end());
            for (const auto& e : longEdges) {
                if (liveTris + 2 > (long long)Mesh::kMaxDetailTriangles) return false;
                const int a = e.second.first, b = e.second.second;
                if (s.dead[(std::size_t)a] || s.dead[(std::size_t)b]) continue;
                if ((s.pos[(std::size_t)a] - s.pos[(std::size_t)b]).Magnitude() <= maxLen) continue;
                if (Split(a, b, shared) >= 0) ++changed;
            }
            // Short edges under the brush.
            cand.clear();
            for (const Vec3& c : centres) {
                s.Query(c, radius, region);
                for (int g : region)
                    for (int t : s.vtris[(std::size_t)g]) {
                        const int* cc = &s.tri[(std::size_t)t * 3];
                        if (cc[0] < 0) continue;
                        for (int k = 0; k < 3; ++k) {
                            const int x = cc[k], y = cc[(k + 1) % 3];
                            if (x == g && (s.pos[(std::size_t)x] - s.pos[(std::size_t)y]).Magnitude() < minLen) { cand.push_back(std::min(x, y)); cand.push_back(std::max(x, y)); }
                        }
                    }
            }
            for (std::size_t i = 0; i + 1 < cand.size(); i += 2) {
                const int a = cand[i], b = cand[i + 1];
                if (s.dead[(std::size_t)a] || s.dead[(std::size_t)b]) continue;
                if ((s.pos[(std::size_t)a] - s.pos[(std::size_t)b]).Magnitude() >= minLen) continue;
                if (Collapse(a, b, shared, scratch)) ++changed;
            }
            if (changed == 0) break;
        }
        return true;
    }
};

float Clamp01(float v) { return std::min(std::max(v, 0.0f), 1.0f); }

} // namespace

const char* SculptBrushWord(SculptBrushKind k) { const int i = (int)k; return i >= 0 && i < 10 ? kBrushWords[i] : "draw"; }
int SculptBrushFromWord(const std::string& word) { for (int i = 0; i < 10; ++i) if (word == kBrushWords[i]) return i; return -1; }
namespace { const char* const kSnapWords[6] = {"off", "nearest", "along_x", "along_y", "along_z", "toward_axis"}; }
const char* SculptSnapWord(SculptSnap s) { const int i = (int)s; return i >= 0 && i < 6 ? kSnapWords[i] : "off"; }
int SculptSnapFromWord(const std::string& word) { for (int i = 0; i < 6; ++i) if (word == kSnapWords[i]) return i; return word == "on" ? 1 : -1; }
const char* SculptFalloffWord(SculptFalloff f) { const int i = (int)f; return i >= 0 && i < 6 ? kFalloffWords[i] : "smooth"; }
int SculptFalloffFromWord(const std::string& word) { for (int i = 0; i < 6; ++i) if (word == kFalloffWords[i]) return i; return -1; }

float SculptWeight(SculptFalloff f, float distance, float radius) {
    if (!(radius > 0.0f) || !(distance < radius)) return 0.0f;
    const float t = 1.0f - distance / radius;
    switch (f) {
        case SculptFalloff::Linear: return t;
        case SculptFalloff::Sharp: return t * t;
        case SculptFalloff::Root: return std::sqrt(t);
        case SculptFalloff::Sphere: { const float u = distance / radius; return std::sqrt(std::max(0.0f, 1.0f - u * u)); }
        case SculptFalloff::Constant: return 1.0f;
        case SculptFalloff::Smooth: default: return t * t * (3.0f - 2.0f * t);
    }
}

SculptStrokeReport SculptStroke(Mesh& m, const std::vector<Vec3>& pathIn, const SculptStrokeOptions& optIn) {
    SculptStrokeReport rep;
    const auto t0 = Clock::now();
    SculptStrokeOptions opt = optIn;
    rep.trianglesBefore = rep.trianglesAfter = m.TriangleCount();
    auto refuse = [&](const char* why) { rep.message = why; rep.totalSeconds = Since(t0); return rep; };
    if (m.vertices.empty()) return refuse("The model has no corners.");
    if (pathIn.empty()) return refuse("The stroke has no points.");
    for (const Vec3& p : pathIn) if (!Finite(p)) return refuse("A point of the stroke is not a number.");
    if (!std::isfinite(opt.radius + opt.strength + opt.spacing + opt.detail) || !Finite(opt.dir)) return refuse("A brush setting is not a number.");
    if (!(opt.radius > 1e-6f)) return refuse("The brush radius must be above 0.");
    for (const Vec3& p : m.vertices) if (!Finite(p)) return refuse("A corner of the model is not a number; repair it first.");
    const int brush = (int)opt.brush;
    if (brush < 0 || brush > 9) return refuse("Unknown brush.");
    opt.spacing = std::clamp(opt.spacing, 0.01f, 4.0f);
    const bool dyn = opt.detail > 0.0f && opt.brush != SculptBrushKind::Mask;
    if (dyn && opt.detail < opt.radius * 0.01f) return refuse("The detail size is too small for this brush (at least 1/100 of the radius).");

    // ---- Set up: groups, triangles, grid ----
    Session s(m);
    BuildGroups(s);
    BuildTopology(s);
    s.start = s.pos;
    const std::vector<Vec3> groupStart = s.pos;           // the write-back measures each group's move from here
    const bool maskOn = m.sculptMask.size() == m.vertices.size();
    if (maskOn || opt.brush == SculptBrushKind::Mask) {
        s.mask.assign(s.pos.size(), 0.0f);
        if (maskOn) for (std::size_t i = 0; i < m.vertices.size(); ++i) s.mask[(std::size_t)s.group[i]] = std::max(s.mask[(std::size_t)s.group[i]], Clamp01(m.sculptMask[i]));
    }
    BuildGrid(s, opt.radius);
    Detail detail(s);
    if (dyn) {
        // Welded, a triangle with two corners at one place (a pole of a UV sphere) has no area: it goes.
        for (std::size_t t = 0; t * 3 < s.tri.size(); ++t) {
            int* c = &s.tri[t * 3];
            if (c[0] < 0 || (c[0] != c[1] && c[1] != c[2] && c[0] != c[2])) continue;
            for (int k = 0; k < 3; ++k) Detail::Drop(s.vtris[(std::size_t)c[k]], (int)t);
            c[0] = c[1] = c[2] = -1;
        }
        detail.liveTris = 0;
        for (std::size_t t = 0; t * 3 < s.tri.size(); ++t) if (s.tri[t * 3] >= 0) ++detail.liveTris;
        if ((int)m.triSlot.size() == m.TriangleCount()) detail.triSlot = m.triSlot;
        if (m.HasParts()) detail.triPart = m.triPart;
        if (m.HasFaceColors()) detail.triColor = m.triColors;
    }
    rep.setupSeconds = Since(t0);

    // ---- Dabs along the path (each point first on the surface, when asked) ----
    std::vector<Vec3> snapped;
    const bool snapping = opt.snap != SculptSnap::Off;
    if (snapping) {
        // Points at most a radius apart are snapped, so a line between two points on a curved or cornered surface
        // follows the surface instead of cutting through it.
        std::vector<Vec3> dense;
        dense.push_back(pathIn[0]);
        for (std::size_t i = 1; i < pathIn.size(); ++i) {
            const Vec3 a = pathIn[i - 1], b = pathIn[i];
            const int pieces = std::clamp((int)std::ceil((b - a).Magnitude() / opt.radius), 1, 256);
            for (int k = 1; k <= pieces; ++k) dense.push_back(a + (b - a) * ((float)k / (float)pieces));
        }
        snapped.reserve(dense.size());
        for (const Vec3& q : dense) {
            Vec3 at = q;
            if (opt.snap == SculptSnap::Nearest) {
                float best = 1e30f;
                for (std::size_t g = 0; g < s.pos.size(); ++g) {
                    const Vec3 dv = s.pos[g] - q;
                    const float d = dv.x * dv.x + dv.y * dv.y + dv.z * dv.z;
                    if (d < best) { best = d; at = s.pos[g]; }
                }
            } else {
                // A ray each way along the line; the hit nearest the point wins (no hit: the point stays).
                Vec3 dir = opt.snap == SculptSnap::AlongX ? Vec3{1, 0, 0} : opt.snap == SculptSnap::AlongY ? Vec3{0, 1, 0} : opt.snap == SculptSnap::AlongZ ? Vec3{0, 0, 1} : Vec3{-q.x, 0, -q.z};
                const float len = dir.Magnitude();
                if (len > 1e-9f) {
                    dir = dir * (1.0f / len);
                    const RayHit a = RayMeshHit(m, q, dir), b = RayMeshHit(m, q, dir * -1.0f);
                    if (a.found && (!b.found || a.t <= b.t)) at = a.point;
                    else if (b.found) at = b.point;
                }
            }
            snapped.push_back(at);
        }
    }
    const std::vector<Vec3>& path = snapping ? snapped : pathIn;
    std::vector<Vec3> dabs;
    {
        const float step = opt.spacing * opt.radius;
        dabs.push_back(path[0]);
        float carry = 0.0f;                               // distance walked since the last dab
        for (std::size_t i = 1; i < path.size(); ++i) {
            const Vec3 a = path[i - 1], b = path[i];
            const float len = (b - a).Magnitude();
            float at = step - carry;
            while (at <= len) { dabs.push_back(a + (b - a) * (at / len)); at += step; }
            carry = len - (at - step);
            if (dabs.size() > 100000) return refuse("The stroke is too long for its spacing (over 100000 dabs); use a bigger spacing.");
        }
        if (path.size() > 1 && carry > step * 0.5f) dabs.push_back(path.back());
    }
    const int axis = opt.symmetryAxis;
    const bool sym = axis >= 0 && axis <= 2;
    auto mirror = [&](Vec3 v) { if (sym) (&v.x)[axis] = -(&v.x)[axis]; return v; };
    const auto t1 = Clock::now();
    std::vector<int> regA, regB, region, scratch;
    std::vector<Vec3> dispA, dispB;
    std::vector<float> maskA, maskB;
    std::vector<float> layerW;                            // Layer: the most weight each group got this stroke
    std::vector<Vec3> startN;                             // Layer: each group's facing when the stroke began
    if (opt.brush == SculptBrushKind::Layer) layerW.assign(s.pos.size(), 0.0f);
    std::vector<char> moved(s.pos.size(), 0);
    for (const Vec3& c : dabs) {
        const Vec3 cB = mirror(c), dB = mirror(opt.dir);
        if (dyn) {
            std::vector<Vec3> centres{c};
            if (sym) centres.push_back(cB);
            if (!detail.Refine(centres, opt.radius, opt.detail, region)) {
                rep.message = "Dynamic detail stopped at the triangle budget (" + std::to_string(Mesh::kMaxDetailTriangles) + ").";
                break;
            }
            if (!layerW.empty()) layerW.resize(s.pos.size(), 0.0f);
            moved.resize(s.pos.size(), 0);
        }
        // One dab's change for every group under it, all read from the positions before the dab.
        auto dab = [&](const Vec3& centre, const Vec3& d, std::vector<int>& reg, std::vector<Vec3>& disp, std::vector<float>& dmask) {
            s.Query(centre, opt.radius, reg);
            disp.assign(reg.size(), Vec3{0, 0, 0});
            dmask.assign(reg.size(), 0.0f);
            if (reg.empty()) return;
            const bool needN = brush == 1 || brush == 3 || brush == 5 || brush == 6 || brush == 7 || brush == 8;
            std::vector<Vec3> nrm;
            if (needN) { nrm.resize(reg.size()); for (std::size_t i = 0; i < reg.size(); ++i) nrm[i] = s.Normal(reg[i]); }
            Vec3 planeC{0, 0, 0}, planeN{0, 1, 0};
            if (brush == 3 || brush == 5 || brush == 6 || brush == 7) {   // the plane under the brush: mean position, mean facing
                Vec3 nsum{0, 0, 0};
                for (std::size_t i = 0; i < reg.size(); ++i) { planeC += s.pos[(std::size_t)reg[i]]; nsum += nrm[i]; }
                planeC = planeC * (1.0f / (float)reg.size());
                const float len = nsum.Magnitude();
                if (len > 1e-6f) planeN = nsum * (1.0f / len);
            }
            for (std::size_t i = 0; i < reg.size(); ++i) {
                const int g = reg[i];
                const Vec3 p = s.pos[(std::size_t)g];
                float w = SculptWeight(opt.falloff, (p - centre).Magnitude(), opt.radius);
                if (w <= 0.0f) continue;
                if (brush == 9) { dmask[i] = opt.strength * w; continue; }
                if (opt.useMask && !s.mask.empty()) w *= 1.0f - s.mask[(std::size_t)g];
                if (w <= 0.0f) continue;
                const float k = std::fmin(opt.strength * w, 1.0f);
                Vec3& out = disp[i];
                switch (brush) {
                    case 0: out = d * (opt.strength * w); break;                                  // grab
                    case 1: out = nrm[i] * (opt.strength * w); break;                             // inflate
                    case 2: out = (s.NeighbourMean(g, scratch) - p) * k; break;                   // smooth
                    case 3: out = planeN * (-Vec3::Dot(p - planeC, planeN) * k); break;          // flatten
                    case 4: out = (centre - p) * k; break;                                        // pinch
                    case 5: out = planeN * (opt.strength * w); break;                             // draw
                    case 6: {                                                                     // clay: up to a plane `strength` above
                        const float h = Vec3::Dot(p - planeC, planeN);
                        const float gap = opt.strength - h;
                        if ((opt.strength >= 0.0f) == (gap > 0.0f)) out = planeN * (gap * std::fmin(w, 1.0f));
                        break;
                    }
                    case 7: {                                                                     // crease: in toward the line, and down
                        Vec3 toC = centre - p;
                        toC = toC - planeN * Vec3::Dot(toC, planeN);
                        out = toC * (0.5f * std::fmin(w, 1.0f)) - planeN * (opt.strength * w);
                        break;
                    }
                    case 8: {                                                                     // layer: a fixed height over the start
                        if (startN.size() < s.pos.size()) startN.resize(s.pos.size(), Vec3{0, 0, 0});
                        if (layerW[(std::size_t)g] == 0.0f) startN[(std::size_t)g] = nrm[i];
                        if (w <= layerW[(std::size_t)g]) break;
                        layerW[(std::size_t)g] = w;
                        out = s.start[(std::size_t)g] + startN[(std::size_t)g] * (opt.strength * w) - p;
                        break;
                    }
                    default: break;
                }
            }
        };
        dab(c, opt.dir, regA, dispA, maskA);
        if (sym) dab(cB, dB, regB, dispB, maskB);
        // Combine: without symmetry stroke A; with it each group takes the stroke on its own side and the plane the average.
        const bool aPlus = !sym || (&c.x)[axis] >= 0.0f;
        std::vector<std::pair<int, std::pair<Vec3, float>>> change;   // group -> (move, mask change)
        change.reserve(regA.size() + regB.size());
        std::size_t i = 0, j = 0;
        while (i < regA.size() || j < regB.size()) {
            int g; Vec3 a{0, 0, 0}, b{0, 0, 0}; float ma = 0, mb = 0;
            if (j >= regB.size() || (i < regA.size() && regA[i] < regB[j])) { g = regA[i]; a = dispA[i]; ma = maskA[i]; ++i; }
            else if (i >= regA.size() || regB[j] < regA[i]) { g = regB[j]; b = dispB[j]; mb = maskB[j]; ++j; }
            else { g = regA[i]; a = dispA[i]; ma = maskA[i]; b = dispB[j]; mb = maskB[j]; ++i; ++j; }
            Vec3 dv = a; float dm = ma;
            if (sym) {
                const float x = (&s.pos[(std::size_t)g].x)[axis];
                if (x == 0.0f) { dv = (a + b) * 0.5f; dm = (ma + mb) * 0.5f; }
                else if ((x > 0.0f) != aPlus) { dv = b; dm = mb; }
            }
            change.push_back({g, {dv, dm}});
        }
        for (const auto& ch : change) {
            const int g = ch.first;
            if (brush == 9) {
                if (ch.second.second == 0.0f) continue;
                const float before = s.mask[(std::size_t)g];
                s.mask[(std::size_t)g] = Clamp01(before + ch.second.second);
                if (s.mask[(std::size_t)g] != before) moved[(std::size_t)g] = 1;
                continue;
            }
            const Vec3 dv = ch.second.first;
            if (dv.x == 0.0f && dv.y == 0.0f && dv.z == 0.0f) continue;
            s.Move(g, s.pos[(std::size_t)g] + dv);
            moved[(std::size_t)g] = 1;
        }
        ++rep.dabs;
    }
    rep.dabSeconds = Since(t1);
    for (std::size_t g = 0; g < moved.size(); ++g) if (moved[g] && !(g < s.dead.size() && s.dead[g])) ++rep.moved;

    // ---- Write back ----
    if (!dyn) {
        if (brush != 9)
            for (std::size_t i = 0; i < m.vertices.size(); ++i) {
                const int g = s.group[i];
                if (moved[(std::size_t)g]) m.vertices[i] = m.vertices[i] + (s.pos[(std::size_t)g] - groupStart[(std::size_t)g]);
            }
        if (!s.mask.empty()) {
            m.sculptMask.assign(m.vertices.size(), 0.0f);
            for (std::size_t i = 0; i < m.vertices.size(); ++i) m.sculptMask[i] = s.mask[(std::size_t)s.group[i]];
        }
    } else {
        // One corner per point now: compact the live groups and triangles.
        std::vector<int> remap(s.pos.size(), -1);
        std::vector<char> used(s.pos.size(), 0);
        for (std::size_t t = 0; t * 3 < s.tri.size(); ++t) if (s.tri[t * 3] >= 0) for (int k = 0; k < 3; ++k) used[(std::size_t)s.tri[t * 3 + (std::size_t)k]] = 1;
        Mesh out;
        out.name.clear();
        std::vector<float> mask;
        for (std::size_t g = 0; g < s.pos.size(); ++g) {
            if (!used[g] || s.dead[g]) continue;
            remap[g] = (int)out.vertices.size();
            out.vertices.push_back(s.pos[g]);
            if (!s.mask.empty()) mask.push_back(s.mask[g]);
        }
        for (std::size_t t = 0; t * 3 < s.tri.size(); ++t) {
            if (s.tri[t * 3] < 0) continue;
            for (int k = 0; k < 3; ++k) out.triangles.push_back(remap[(std::size_t)s.tri[t * 3 + (std::size_t)k]]);
            if (!detail.triSlot.empty()) out.triSlot.push_back(detail.triSlot[t]);
            if (!detail.triPart.empty()) out.triPart.push_back(detail.triPart[t]);
            if (!detail.triColor.empty()) out.triColors.push_back(detail.triColor[t]);
        }
        if (!out.triSlot.empty()) out.slotColors = m.slotColors;
        if (!out.triPart.empty()) out.partNames = m.partNames;
        out.sculptMask = std::move(mask);
        m = std::move(out);
        rep.split = detail.split; rep.collapsed = detail.collapsed;
    }
    rep.trianglesAfter = m.TriangleCount();
    if (brush != 9 && (rep.moved > 0 || dyn)) {
        m.name = "";
        if (opt.refreshNormals || dyn) m.ComputeSmoothNormals();
    }
    rep.ok = true;
    if (rep.message.empty())
        rep.message = rep.moved == 0 ? std::string("No corner is within the brush radius, so nothing changed. Put the stroke on the surface or make the radius bigger.")
                                     : std::to_string(rep.moved) + (brush == 9 ? " corners' mask changed" : " corners moved") + " in " + std::to_string(rep.dabs) + (rep.dabs == 1 ? " dab" : " dabs") +
                                           (dyn ? "; dynamic detail split " + std::to_string(rep.split) + " and collapsed " + std::to_string(rep.collapsed) + " edges (" +
                                                      std::to_string(rep.trianglesBefore) + " -> " + std::to_string(rep.trianglesAfter) + " triangles; picture wrap not kept)" : std::string()) + ".";
    rep.totalSeconds = Since(t0);
    return rep;
}

int SculptPanelLine(Mesh& m, int axis, float position, float depth, float width) {
    if (axis < 0 || axis > 2 || !std::isfinite(position + depth + width) || !(width > 0.0f) || m.vertices.empty()) return 0;
    Mesh tmp; tmp.vertices = m.vertices; tmp.triangles = m.triangles;
    tmp.ComputeSmoothNormals();                           // copies of a point share one facing, so they move together
    const bool masked = m.sculptMask.size() == m.vertices.size();
    int moved = 0;
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const float u = std::fabs((&m.vertices[i].x)[axis] - position) / width;
        if (!(u < 1.0f)) continue;
        float k = std::sqrt(std::max(0.0f, 1.0f - u * u));
        if (masked) k *= 1.0f - Clamp01(m.sculptMask[i]);
        if (k <= 0.0f) continue;
        m.vertices[i] = m.vertices[i] - tmp.normals[i] * (depth * k);
        ++moved;
    }
    if (moved) { m.name = ""; m.RefreshNormals(); }
    return moved;
}

int SculptDisplaceImage(Mesh& m, const Image& height, float amount, float mid) {
    if (!height.Valid() || !m.HasUVs() || m.vertices.empty() || !std::isfinite(amount + mid)) return 0;
    Mesh tmp; tmp.vertices = m.vertices; tmp.triangles = m.triangles;
    tmp.ComputeSmoothNormals();
    // One reading per point: the mean over its copies.
    Session s(m);
    BuildGroups(s);
    std::vector<float> sum(s.pos.size(), 0.0f);
    std::vector<int> count(s.pos.size(), 0);
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const Color c = height.Sample(m.uvs[i].x, m.uvs[i].y);
        sum[(std::size_t)s.group[i]] += (c.r + c.g + c.b) / 3.0f;
        ++count[(std::size_t)s.group[i]];
    }
    const bool masked = m.sculptMask.size() == m.vertices.size();
    int moved = 0;
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const std::size_t g = (std::size_t)s.group[i];
        float d = amount * (sum[g] / (float)count[g] - mid);
        if (masked) d *= 1.0f - Clamp01(m.sculptMask[i]);
        if (d == 0.0f) continue;
        m.vertices[i] = m.vertices[i] + tmp.normals[i] * d;
        ++moved;
    }
    if (moved) { m.name = ""; m.RefreshNormals(); }
    return moved;
}

int SculptMaskClear(Mesh& m) { m.sculptMask.clear(); return 0; }
int SculptMaskInvert(Mesh& m) {
    if (m.sculptMask.size() != m.vertices.size()) m.sculptMask.assign(m.vertices.size(), 0.0f);
    int held = 0;
    for (float& v : m.sculptMask) { v = 1.0f - Clamp01(v); if (v > 0.5f) ++held; }
    return held;
}
int SculptMaskByFacing(Mesh& m, const Vec3& dir, float degrees) {
    if (!Finite(dir) || !(dir.SqrMagnitude() > 1e-12f) || !std::isfinite(degrees)) return 0;
    const Vec3 d = dir.Normalized();
    const float cosLimit = std::cos(std::clamp(degrees, 0.0f, 180.0f) * 3.14159265f / 180.0f);
    Mesh tmp; tmp.vertices = m.vertices; tmp.triangles = m.triangles;
    tmp.ComputeSmoothNormals();
    m.sculptMask.assign(m.vertices.size(), 0.0f);
    int held = 0;
    for (std::size_t i = 0; i < m.vertices.size(); ++i)
        if (Vec3::Dot(tmp.normals[i], d) >= cosLimit) { m.sculptMask[i] = 1.0f; ++held; }
    return held;
}

} // namespace okay::modeling
