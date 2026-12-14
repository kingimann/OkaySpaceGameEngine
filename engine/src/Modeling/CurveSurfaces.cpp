// CurveSurfaces.cpp: the surfaces made from curves (Curve.hpp): the shared grid builder, loft, sweep, revolve, the Coons
// patch and the skin over a stick skeleton. Every one is a grid of sections handed to one builder, so faces, UVs, caps,
// part ids and facing are done once.
// Written from: lofting (skinning) through cross sections as described by Piegl and Tiller ("The NURBS Book", 1997,
// section 10.3: sections brought to one parameterization, then a surface through them); sweeping a profile along a
// rotation-minimizing frame (Wang et al. 2008); a surface of revolution; the bilinearly blended Coons patch (Coons 1967);
// and the plain idea of a tube over each chain of a stick skeleton. Our own code and names; no other project's code.
#include "okay/Modeling/Curve.hpp"
#include "okay/Math/Curves.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace okay::modeling {

namespace {

constexpr float kPi = 3.14159265358979f;

bool Finite(const Vec3& v) { return std::isfinite(v.x + v.y + v.z); }

float Size(const std::vector<std::vector<Vec3>>& rows) {
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& r : rows) for (const Vec3& p : r) { lo = Vec3::Min(lo, p); hi = Vec3::Max(hi, p); }
    return std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-6f});
}

// Newell's normal of a loop of points (its length is twice the area of the loop's flat shadow).
Vec3 LoopNormal(const std::vector<Vec3>& s) {
    Vec3 n{0, 0, 0};
    for (std::size_t i = 0; i < s.size(); ++i) {
        const Vec3& a = s[i]; const Vec3& b = s[(i + 1) % s.size()];
        n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Add one grid of sections to `pm` as part `part`: faces of four corners (three where two corners share a place, none
// where fewer than three are left), UVs by length, caps on the two end loops, every face turned so the shell faces out.
// Points at the same place inside this grid are one vertex, so a tip or an axis point closes without a hole.
void AddGrid(PolyMesh& pm, const std::vector<std::vector<Vec3>>& rows, bool closedSection, bool closedAlong, bool caps, int part) {
    const int m = (int)rows.size(), n = (int)rows[0].size();
    const float size = Size(rows);
    const std::size_t firstFace = pm.faces.size();
    // One vertex per place.
    std::unordered_map<PositionKey, int, PositionKeyHash> at;
    std::vector<int> id((std::size_t)m * (std::size_t)n);
    const double steps = 1e5 / size;   // places closer than 1e-5 of the size are one
    for (int i = 0; i < m; ++i)
        for (int k = 0; k < n; ++k) {
            const Vec3& p = rows[(std::size_t)i][(std::size_t)k];
            const auto it = at.emplace(KeyOfPosition(p, steps), (int)pm.verts.size());
            if (it.second) pm.verts.push_back(p);
            id[(std::size_t)i * n + k] = it.first->second;
        }
    // UVs: u by length along the section (averaged over the sections), v by length across them.
    std::vector<float> u((std::size_t)n + 1, 0.0f), v((std::size_t)m + 1, 0.0f);
    for (int k = 0; k < n; ++k) {
        float sum = 0;
        if (k + 1 < n || closedSection) for (int i = 0; i < m; ++i) sum += (rows[(std::size_t)i][(std::size_t)((k + 1) % n)] - rows[(std::size_t)i][(std::size_t)k]).Magnitude();
        u[(std::size_t)k + 1] = u[(std::size_t)k] + sum / (float)m;
    }
    for (int i = 0; i < m; ++i) {
        float sum = 0;
        if (i + 1 < m || closedAlong) for (int k = 0; k < n; ++k) sum += (rows[(std::size_t)((i + 1) % m)][(std::size_t)k] - rows[(std::size_t)i][(std::size_t)k]).Magnitude();
        v[(std::size_t)i + 1] = v[(std::size_t)i] + sum / (float)n;
    }
    // One scale for u and v (the longer run is 1), so a square on the surface is a square in the picture.
    const float uLen = u[closedSection ? (std::size_t)n : (std::size_t)n - 1], vLen = v[closedAlong ? (std::size_t)m : (std::size_t)m - 1];
    const float span = std::max({uLen, vLen, 1e-9f});
    const int spansAlong = closedAlong ? m : m - 1, spansAcross = closedSection ? n : n - 1;
    for (int i = 0; i < spansAlong; ++i)
        for (int k = 0; k < spansAcross; ++k) {
            const int i2 = (i + 1) % m, k2 = (k + 1) % n;
            const int c[4] = {id[(std::size_t)i * n + k], id[(std::size_t)i2 * n + k], id[(std::size_t)i2 * n + k2], id[(std::size_t)i * n + k2]};
            const Vec2 t[4] = {{u[(std::size_t)k] / span, v[(std::size_t)i] / span}, {u[(std::size_t)k] / span, v[(std::size_t)i + 1] / span},
                               {u[(std::size_t)k + 1] / span, v[(std::size_t)i + 1] / span}, {u[(std::size_t)k + 1] / span, v[(std::size_t)i] / span}};
            PolyFace f;
            for (int q = 0; q < 4; ++q) {
                if (!f.verts.empty() && (f.verts.back() == c[q] || (q == 3 && f.verts.front() == c[q]))) continue;
                f.verts.push_back(c[q]); f.uvs.push_back(t[q]);
            }
            if (f.verts.size() >= 2 && f.verts.front() == f.verts.back()) { f.verts.pop_back(); f.uvs.pop_back(); }
            if (f.verts.size() < 3) continue;
            f.part = part;
            pm.faces.push_back(std::move(f));
        }
    const std::size_t firstCap = pm.faces.size();
    // Caps: the two end loops, run against the side faces next to them (the start loop forward, the end loop backward).
    if (caps && closedSection && !closedAlong)
        for (int end = 0; end < 2; ++end) {
            const int i = end == 0 ? 0 : m - 1;
            PolyFace f;
            for (int k = 0; k < n; ++k) {
                const int vv = id[(std::size_t)i * n + (end == 0 ? k : n - 1 - k)];
                if (f.verts.empty() || (f.verts.back() != vv && f.verts.front() != vv)) f.verts.push_back(vv);
            }
            if (f.verts.size() < 3) continue;
            std::vector<Vec3> loop;
            for (int vv : f.verts) loop.push_back(pm.verts[(std::size_t)vv]);
            if (LoopNormal(loop).SqrMagnitude() < 1e-20f * size * size * size * size) continue;   // a section with no area needs no cap
            f.part = part;
            pm.faces.push_back(std::move(f));
        }
    // Facing: a closed shell by its volume; an open tube by whether its faces look away from its middle.
    const bool closed = closedSection && (closedAlong || caps);
    double vol = 0, away = 0;
    Vec3 mid{0, 0, 0};
    int count = 0;
    for (std::size_t f = firstFace; f < pm.faces.size(); ++f) for (int vv : pm.faces[f].verts) { mid += pm.verts[(std::size_t)vv]; ++count; }
    if (count == 0) return;
    mid = mid * (1.0f / (float)count);
    for (std::size_t f = firstFace; f < pm.faces.size(); ++f) {
        const std::vector<int>& vs = pm.faces[f].verts;
        for (std::size_t q = 1; q + 1 < vs.size(); ++q) {
            const Vec3 a = pm.verts[(std::size_t)vs[0]] - mid, b = pm.verts[(std::size_t)vs[q]] - mid, c = pm.verts[(std::size_t)vs[q + 1]] - mid;
            vol += Vec3::Dot(a, Vec3::Cross(b, c));
            away += Vec3::Dot(Vec3::Cross(b - a, c - a), (a + b + c) * (1.0f / 3.0f));
        }
    }
    const bool flip = closedSection ? (closed ? vol < 0 : away < 0) : false;
    if (flip)
        for (std::size_t f = firstFace; f < pm.faces.size(); ++f) {
            std::reverse(pm.faces[f].verts.begin(), pm.faces[f].verts.end());
            std::reverse(pm.faces[f].uvs.begin(), pm.faces[f].uvs.end());
        }
    // The picture must run the same way round as the faces (a mirrored picture reads as turned over): mirror u if not.
    double uvArea = 0;
    for (std::size_t f = firstFace; f < firstCap; ++f) {
        const std::vector<Vec2>& t = pm.faces[f].uvs;
        for (std::size_t q = 1; q + 1 < t.size(); ++q) uvArea += (double)(t[q].x - t[0].x) * (t[q + 1].y - t[0].y) - (double)(t[q].y - t[0].y) * (t[q + 1].x - t[0].x);
    }
    if (uvArea < 0) for (std::size_t f = firstFace; f < firstCap; ++f) for (Vec2& t : pm.faces[f].uvs) t.x = -t.x;
    // Caps' pictures: each laid flat in its own plane, turned to run the same way as the face.
    for (std::size_t f = firstCap; f < pm.faces.size(); ++f) {
        std::vector<Vec3> loop;
        for (int vv : pm.faces[f].verts) loop.push_back(pm.verts[(std::size_t)vv]);
        const Vec3 nrm = LoopNormal(loop).Normalized();
        const Vec3 ax = std::fabs(nrm.y) < 0.9f ? Vec3::Cross(nrm, Vec3{0, 1, 0}).Normalized() : Vec3::Cross(nrm, Vec3{1, 0, 0}).Normalized();
        const Vec3 ay = Vec3::Cross(nrm, ax);
        pm.faces[f].uvs.clear();
        for (const Vec3& p : loop) pm.faces[f].uvs.push_back(Vec2{Vec3::Dot(p, ax) / span, Vec3::Dot(p, ay) / span});
    }
}

bool GoodRows(const std::vector<std::vector<Vec3>>& rows) {
    if (rows.size() < 2 || rows[0].size() < 2) return false;
    for (const auto& r : rows) {
        if (r.size() != rows[0].size()) return false;
        for (const Vec3& p : r) if (!Finite(p)) return false;
    }
    return true;
}

Mesh Finish(PolyMesh& pm, const SurfaceOptions& opt) {
    if (!opt.part.empty()) pm.partNames.push_back(opt.part);
    Mesh m = pm.ToMesh();
    m.name = "";
    if (Mesh::WouldExceedBudget(m.TriangleCount())) return Mesh{};
    m.ComputeAutoSmoothNormals(50.0f);   // curved runs shade round; caps and creases sharper than 50 degrees stay hard
    return m;
}

int PartOf(PolyMesh& pm, const std::string& name) {
    if (name.empty()) return -1;
    for (std::size_t i = 0; i < pm.partNames.size(); ++i) if (pm.partNames[i] == name) return (int)i;
    pm.partNames.push_back(name);
    return (int)pm.partNames.size() - 1;
}

} // namespace

Mesh GridSurface(const std::vector<std::vector<Vec3>>& sections, bool closedSection, bool closedAlong, const SurfaceOptions& opt) {
    if (!GoodRows(sections)) return Mesh{};
    PolyMesh pm;
    AddGrid(pm, sections, closedSection && sections[0].size() >= 3, closedAlong && sections.size() >= 3, opt.caps, opt.part.empty() ? -1 : 0);
    if (pm.faces.empty()) return Mesh{};
    return Finish(pm, opt);
}

Mesh Loft(const std::vector<std::vector<Vec3>>& sections, bool closedSection, bool closedAlong, int points, int smooth, const SurfaceOptions& opt) {
    if (sections.size() < 2) return Mesh{};
    std::size_t most = 0;
    bool same = true;
    for (const auto& s : sections) {
        if (s.empty()) return Mesh{};
        for (const Vec3& p : s) if (!Finite(p)) return Mesh{};
        most = std::max(most, s.size());
        same = same && s.size() == sections[0].size();
    }
    const int n = points > 0 ? std::clamp(points, 3, 512) : (int)std::min<std::size_t>(most, 512);
    if (n < 2) return Mesh{};
    // One point count: keep the sections as given when they already agree, else space each evenly by length.
    std::vector<std::vector<Vec3>> rows;
    for (const auto& s : sections) {
        if (s.size() == 1) { rows.emplace_back((std::size_t)n, s[0]); continue; }   // a tip
        if (same && points <= 0) { rows.push_back(s); continue; }
        rows.push_back(EvenPoints(s, n, closedSection));
    }
    // Closed sections: the same way round as the first, starting at the point nearest the previous section's start.
    if (closedSection && n >= 3) {
        Vec3 ref = LoopNormal(rows[0]);
        for (std::size_t i = 1; i < rows.size(); ++i) {
            std::vector<Vec3>& r = rows[i];
            const Vec3 nr = LoopNormal(r);
            if (nr.SqrMagnitude() > 1e-20f && ref.SqrMagnitude() > 1e-20f && Vec3::Dot(nr, ref) < 0) std::reverse(r.begin(), r.end());
            if (nr.SqrMagnitude() > 1e-20f) ref = LoopNormal(r);
            // Nearest start, measured about each section's own middle so a section moved or scaled still lines up.
            Vec3 c0{0, 0, 0}, c1{0, 0, 0};
            for (const Vec3& p : rows[i - 1]) c0 += p;
            for (const Vec3& p : r) c1 += p;
            c0 = c0 * (1.0f / (float)n); c1 = c1 * (1.0f / (float)n);
            const Vec3 want = rows[i - 1][0] - c0;
            int best = 0;
            float bestScore = -1e30f;
            for (int k = 0; k < n; ++k) {
                const Vec3 d = r[(std::size_t)k] - c1;
                const float dl = d.Magnitude(), wl = want.Magnitude();
                const float score = dl > 1e-12f && wl > 1e-12f ? Vec3::Dot(d, want) / (dl * wl) : -(r[(std::size_t)k] - rows[i - 1][0]).Magnitude();
                if (score > bestScore) { bestScore = score; best = k; }
            }
            std::rotate(r.begin(), r.begin() + best, r.end());
        }
    }
    // In-between rings on a smooth curve through the sections.
    if (smooth > 0) {
        smooth = std::min(smooth, 32);
        const int m = (int)rows.size();
        std::vector<std::vector<Vec3>> out;
        const int gaps = closedAlong ? m : m - 1;
        auto row = [&](int i) -> const std::vector<Vec3>& { return rows[(std::size_t)(closedAlong ? (i % m + m) % m : std::clamp(i, 0, m - 1))]; };
        for (int g = 0; g < gaps; ++g) {
            out.push_back(row(g));
            for (int s = 1; s <= smooth; ++s) {
                const float t = (float)s / (float)(smooth + 1);
                std::vector<Vec3> r((std::size_t)n);
                const auto &a = row(g - 1), &b = row(g), &c = row(g + 1), &d = row(g + 2);
                for (int k = 0; k < n; ++k) r[(std::size_t)k] = Curves::CatmullRom(a[(std::size_t)k], b[(std::size_t)k], c[(std::size_t)k], d[(std::size_t)k], t);
                out.push_back(std::move(r));
            }
        }
        if (!closedAlong) out.push_back(rows.back());
        rows = std::move(out);
    }
    return GridSurface(rows, closedSection, closedAlong, opt);
}

Mesh SweepAlong(const std::vector<Vec3>& path, bool closedPath, const std::vector<Vec2>& profile, bool closedProfile, float twistDeg,
                const std::vector<float>& scales, const SurfaceOptions& opt) {
    if (path.size() < 2 || profile.size() < 2 || !std::isfinite(twistDeg)) return Mesh{};
    for (const Vec2& q : profile) if (!std::isfinite(q.x + q.y)) return Mesh{};
    for (float s : scales) if (!std::isfinite(s)) return Mesh{};
    for (const Vec3& p : path) if (!Finite(p)) return Mesh{};
    const PathFrames fr = FramesAlong(path, closedPath);
    const int rings = (int)path.size();
    std::vector<std::vector<Vec3>> rows;
    for (int i = 0; i < rings; ++i) {
        const float t = (float)i / (float)(closedPath ? rings : rings - 1);
        float sc = 1.0f;
        if (scales.size() == 1) sc = scales[0];
        else if (scales.size() > 1) {   // the factors spread evenly from start to end, straight in between
            const float x = t * (float)(scales.size() - 1);
            const int j = std::min((int)x, (int)scales.size() - 2);
            sc = scales[(std::size_t)j] + (scales[(std::size_t)j + 1] - scales[(std::size_t)j]) * (x - (float)j);
        }
        const float a = twistDeg * t * kPi / 180.0f, ca = std::cos(a), sa = std::sin(a);
        std::vector<Vec3> r;
        for (const Vec2& q : profile) {
            const float x = (q.x * ca - q.y * sa) * sc, y = (q.x * sa + q.y * ca) * sc;
            r.push_back(path[(std::size_t)i] + fr.n[(std::size_t)i] * x + fr.b[(std::size_t)i] * y);
        }
        rows.push_back(std::move(r));
    }
    // GridSurface takes sections across the surface: here each ring is a section and the path runs along.
    return GridSurface(rows, closedProfile, closedPath, opt);
}

Mesh Revolve(const std::vector<Vec2>& profile, bool closedProfile, int sides, float fromDeg, float toDeg, const SurfaceOptions& opt) {
    if (profile.size() < 2 || !std::isfinite(fromDeg) || !std::isfinite(toDeg)) return Mesh{};
    for (const Vec2& q : profile) if (!std::isfinite(q.x + q.y) || q.x < 0.0f) return Mesh{};
    sides = std::clamp(sides, 3, 256);
    float sweep = toDeg - fromDeg;
    if (std::fabs(sweep) < 1e-3f) return Mesh{};
    const bool full = std::fabs(sweep) >= 360.0f;
    if (full) sweep = sweep > 0 ? 360.0f : -360.0f;
    float span = 0;
    for (const Vec2& q : profile) span = std::max({span, q.x, std::fabs(q.y)});
    const float onAxis = 1e-5f * std::max(span, 1e-6f);
    // A profile whose two ends touch the axis closes like a loop (its run along the axis has no area).
    const bool loop = closedProfile || (profile.front().x <= onAxis && profile.back().x <= onAxis && profile.size() >= 3);
    const int count = full ? sides : sides + 1;
    std::vector<std::vector<Vec3>> rows;
    for (int j = 0; j < count; ++j) {
        const float a = (fromDeg + sweep * (float)j / (float)sides) * kPi / 180.0f;
        std::vector<Vec3> r;
        for (const Vec2& q : profile) {
            const float x = q.x <= onAxis ? 0.0f : q.x;
            r.push_back(Vec3{x * std::cos(a), q.y, x * std::sin(a)});
        }
        rows.push_back(std::move(r));
    }
    return GridSurface(rows, loop, full, opt);
}

Mesh CoonsPatch(const std::vector<Vec3>& bottom, const std::vector<Vec3>& top, const std::vector<Vec3>& left, const std::vector<Vec3>& right,
                int nu, int nv, bool bothSides, std::string* error, const SurfaceOptions& opt) {
    auto fail = [&](const char* why) { if (error) *error = why; return Mesh{}; };
    if (bottom.size() < 2 || top.size() < 2 || left.size() < 2 || right.size() < 2) return fail("Each of the four curves needs at least two points.");
    nu = std::clamp(nu, 1, 256); nv = std::clamp(nv, 1, 256);
    const std::vector<Vec3> B = EvenPoints(bottom, nu + 1, false), T = EvenPoints(top, nu + 1, false);
    std::vector<Vec3> L = EvenPoints(left, nv + 1, false), R = EvenPoints(right, nv + 1, false);
    if (B.empty() || T.empty() || L.empty() || R.empty()) return fail("A curve has a point that is not a number.");
    const float size = Size({B, T, L, R});
    const float tol = 0.01f * size;
    if ((B.front() - L.front()).Magnitude() > tol || (B.back() - R.front()).Magnitude() > tol || (T.front() - L.back()).Magnitude() > tol ||
        (T.back() - R.back()).Magnitude() > tol)
        return fail("The four curves must meet at their ends: bottom and top run the same way, left and right run from the bottom to the top.");
    // The corners are the bottom's and the top's ends; the sides are moved onto them exactly.
    L.front() = B.front(); L.back() = T.front(); R.front() = B.back(); R.back() = T.back();
    const Vec3 P00 = B.front(), P10 = B.back(), P01 = T.front(), P11 = T.back();
    std::vector<std::vector<Vec3>> rows;
    for (int j = 0; j <= nv; ++j) {
        const float v = (float)j / (float)nv;
        std::vector<Vec3> r;
        for (int i = 0; i <= nu; ++i) {
            const float u = (float)i / (float)nu;
            const Vec3 ruled = B[(std::size_t)i] * (1 - v) + T[(std::size_t)i] * v + L[(std::size_t)j] * (1 - u) + R[(std::size_t)j] * u;
            const Vec3 corners = P00 * ((1 - u) * (1 - v)) + P10 * (u * (1 - v)) + P01 * ((1 - u) * v) + P11 * (u * v);
            r.push_back(ruled - corners);
        }
        rows.push_back(std::move(r));
    }
    Mesh m = GridSurface(rows, false, false, opt);
    if (bothSides && m.TriangleCount() > 0) {
        const Mesh front = m;
        Mesh back = front;
        back.FlipWinding();
        m.Add(back, Vec3{0, 0, 0});
        m.ComputeAutoSmoothNormals(50.0f);
    }
    if (m.triangles.empty()) return fail("The patch has no area.");
    return m;
}

Mesh SkinSticks(const StickSkeleton& s, int sides, int perBone, std::string* error, const SurfaceOptions& opt) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return Mesh{}; };
    const int nj = (int)s.joints.size();
    if (s.bones.empty()) return fail("A skeleton needs at least one bone.");
    if ((int)s.radii.size() != nj) return fail("Give one radius per joint.");
    for (int j = 0; j < nj; ++j) {
        if (!Finite(s.joints[(std::size_t)j])) return fail("Joint " + std::to_string(j) + " is not a number.");
        if (!(s.radii[(std::size_t)j] > 0.0f) || !std::isfinite(s.radii[(std::size_t)j])) return fail("Joint " + std::to_string(j) + "'s radius must be above 0.");
    }
    std::vector<std::vector<int>> nb((std::size_t)nj);
    for (const auto& b : s.bones) {
        if (b.first < 0 || b.first >= nj || b.second < 0 || b.second >= nj || b.first == b.second) return fail("A bone names a joint that does not exist (joints count from 0).");
        nb[(std::size_t)b.first].push_back(b.second);
        nb[(std::size_t)b.second].push_back(b.first);
    }
    sides = std::clamp(sides, 3, 64);
    perBone = std::clamp(perBone, 1, 64);
    // Chains: walks from every joint that is not a plain two-bone joint, through two-bone joints, to the next such joint.
    std::vector<std::vector<int>> chains;
    std::vector<bool> loops;
    std::vector<std::vector<char>> used((std::size_t)nj);
    for (int j = 0; j < nj; ++j) used[(std::size_t)j].assign(nb[(std::size_t)j].size(), 0);
    auto mark = [&](int a, int b) {
        for (std::size_t q = 0; q < nb[(std::size_t)a].size(); ++q) if (nb[(std::size_t)a][q] == b && !used[(std::size_t)a][q]) { used[(std::size_t)a][q] = 1; break; }
        for (std::size_t q = 0; q < nb[(std::size_t)b].size(); ++q) if (nb[(std::size_t)b][q] == a && !used[(std::size_t)b][q]) { used[(std::size_t)b][q] = 1; break; }
    };
    auto walk = [&](int start, std::size_t q) {
        std::vector<int> c{start};
        int prev = start, cur = nb[(std::size_t)start][q];
        mark(prev, cur);
        c.push_back(cur);
        while (nb[(std::size_t)cur].size() == 2 && cur != start) {
            int next = -1;
            for (std::size_t r = 0; r < 2; ++r) if (!used[(std::size_t)cur][r]) { next = nb[(std::size_t)cur][r]; break; }
            if (next < 0) break;
            mark(cur, next);
            prev = cur; cur = next;
            c.push_back(cur);
        }
        return c;
    };
    for (int j = 0; j < nj; ++j) {
        if (nb[(std::size_t)j].size() == 2) continue;
        for (std::size_t q = 0; q < nb[(std::size_t)j].size(); ++q)
            if (!used[(std::size_t)j][q]) { chains.push_back(walk(j, q)); loops.push_back(false); }
    }
    for (int j = 0; j < nj; ++j)   // rings: every joint has two bones
        for (std::size_t q = 0; q < nb[(std::size_t)j].size(); ++q)
            if (!used[(std::size_t)j][q]) {
                std::vector<int> c = walk(j, q);
                if (c.size() > 1 && c.back() == c.front()) c.pop_back();
                chains.push_back(c); loops.push_back(true);
            }
    PolyMesh pm;
    const std::string base = opt.part.empty() ? "limb" : opt.part;
    for (std::size_t ci = 0; ci < chains.size(); ++ci) {
        const std::vector<int>& c = chains[ci];
        const bool loop = loops[ci] && c.size() >= 3;
        // The middle line: a smooth curve through the joints, with the radius carried along each bone.
        std::vector<Vec3> pts;
        std::vector<float> rad;
        for (int j : c) { pts.push_back(s.joints[(std::size_t)j]); rad.push_back(s.radii[(std::size_t)j]); }
        const BezierCurve bc = CurveThrough(pts, loop, c.size() > 2 ? 0.5f : 0.0f);
        std::vector<Vec3> line = SampleCurve(bc, perBone);
        std::vector<float> r;
        const int bones = loop ? (int)c.size() : (int)c.size() - 1;
        for (int b = 0; b < bones; ++b)
            for (int k = 0; k < perBone; ++k) {
                const float t = (float)k / (float)perBone;
                r.push_back(rad[(std::size_t)b] + (rad[(std::size_t)((b + 1) % c.size())] - rad[(std::size_t)b]) * t);
            }
        if (!loop) r.push_back(rad.back());
        if (line.size() != r.size() || line.size() < 2) return fail("A chain of the skeleton could not be followed.");
        const PathFrames fr = FramesAlong(line, loop);
        // Rings round the line; open chains get rounded ends: rings that shrink over a quarter turn to a tip.
        std::vector<std::vector<Vec3>> rows;
        auto ring = [&](const Vec3& at, const Vec3& n, const Vec3& b, float radius) {
            std::vector<Vec3> q;
            for (int k = 0; k < sides; ++k) {
                const float a = 2.0f * kPi * (float)k / (float)sides;
                q.push_back(at + n * (std::cos(a) * radius) + b * (std::sin(a) * radius));
            }
            return q;
        };
        const int capRings = std::max(2, sides / 4);
        const std::size_t L = line.size();
        if (!loop)
            for (int h = capRings; h >= 1; --h) {
                const float phi = 0.5f * kPi * (float)h / (float)capRings;
                rows.push_back(ring(line[0] - fr.t[0] * (r[0] * std::sin(phi)), fr.n[0], fr.b[0], r[0] * std::cos(phi)));
            }
        for (std::size_t i = 0; i < L; ++i) rows.push_back(ring(line[i], fr.n[i], fr.b[i], r[i]));
        if (!loop)
            for (int h = 1; h <= capRings; ++h) {
                const float phi = 0.5f * kPi * (float)h / (float)capRings;
                rows.push_back(ring(line[L - 1] + fr.t[L - 1] * (r[L - 1] * std::sin(phi)), fr.n[L - 1], fr.b[L - 1], r[L - 1] * std::cos(phi)));
            }
        const std::string name = (std::size_t)c[0] < s.names.size() && !s.names[(std::size_t)c[0]].empty() ? s.names[(std::size_t)c[0]] : base + "/" + std::to_string(ci);
        AddGrid(pm, rows, true, loop, false, PartOf(pm, name));
    }
    if (pm.faces.empty()) return fail("The skeleton made no faces.");
    Mesh m = pm.ToMesh();
    m.name = "";
    if (Mesh::WouldExceedBudget(m.TriangleCount())) return fail(Mesh::BudgetText());
    m.ComputeAutoSmoothNormals(50.0f);
    return m;
}

} // namespace okay::modeling
