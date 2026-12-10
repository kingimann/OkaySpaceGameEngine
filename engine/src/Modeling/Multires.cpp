// Multiresolution stack (see Multires.hpp for what it does and what it was written from).
#include "okay/Modeling/Multires.hpp"
#include "okay/Modeling/PolyOps.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>

namespace okay::modeling {

namespace {
using Clock = std::chrono::steady_clock;

// Each corner's frame on a smooth level: its facing (area-weighted over the faces around it) and a direction along the
// surface toward its lowest-numbered neighbour (the same neighbour at every shape, so the frame turns with the surface).
struct Frames {
    std::vector<Vec3> n, t, b;
    Vec3 Local(std::size_t i, const Vec3& v) const { return Vec3{Vec3::Dot(v, t[i]), Vec3::Dot(v, b[i]), Vec3::Dot(v, n[i])}; }
    Vec3 World(std::size_t i, const Vec3& v) const { return t[i] * v.x + b[i] * v.y + n[i] * v.z; }
};
Frames MakeFrames(const PolyMesh& p) {
    const std::size_t nv = p.verts.size();
    Frames f;
    f.n.assign(nv, Vec3{0, 0, 0});
    std::vector<int> nb(nv, -1);
    for (const PolyFace& face : p.faces) {
        const int k = face.Size();
        bool ok = k >= 3;
        for (int v : face.verts) if (v < 0 || (std::size_t)v >= nv) ok = false;
        if (!ok) continue;
        Vec3 newell{0, 0, 0};                             // twice the area times the facing
        for (int i = 0; i < k; ++i) {
            const Vec3& a = p.verts[(std::size_t)face.verts[(std::size_t)i]];
            const Vec3& c = p.verts[(std::size_t)face.verts[(std::size_t)((i + 1) % k)]];
            newell.x += (a.y - c.y) * (a.z + c.z); newell.y += (a.z - c.z) * (a.x + c.x); newell.z += (a.x - c.x) * (a.y + c.y);
        }
        for (int i = 0; i < k; ++i) {
            const int v = face.verts[(std::size_t)i];
            f.n[(std::size_t)v] += newell;
            for (int o : {face.verts[(std::size_t)((i + 1) % k)], face.verts[(std::size_t)((i + k - 1) % k)]})
                if (o != v && (nb[(std::size_t)v] < 0 || o < nb[(std::size_t)v])) nb[(std::size_t)v] = o;
        }
    }
    f.t.resize(nv); f.b.resize(nv);
    for (std::size_t i = 0; i < nv; ++i) {
        Vec3 n = f.n[i];
        n = n.SqrMagnitude() > 1e-30f ? n.Normalized() : Vec3{0, 1, 0};
        Vec3 t = nb[i] >= 0 ? p.verts[(std::size_t)nb[i]] - p.verts[i] : Vec3{1, 0, 0};
        t = t - n * Vec3::Dot(t, n);
        if (!(t.SqrMagnitude() > 1e-30f)) { t = std::fabs(n.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 0, 1}; t = t - n * Vec3::Dot(t, n); }
        t = t.Normalized();
        f.n[i] = n; f.t[i] = t; f.b[i] = Vec3::Cross(n, t);
    }
    return f;
}

// The smooth level k (topology, picture wrap and smooth positions, no detail).
PolyMesh Level(const Multires& mr, int k) { return k <= 0 ? mr.base : CatmullClark(mr.base, k, Mesh::kMaxDetailTriangles); }

// Level k as it is shown: the base itself at 0; above it the smooth level with the detail of its corners added.
PolyMesh Shown(const Multires& mr, int k) {
    PolyMesh lvl = Level(mr, k);
    if (k <= 0 || mr.detail.empty()) return lvl;
    const Frames fr = MakeFrames(lvl);
    const std::size_t n = std::min(lvl.verts.size(), mr.detail.size());
    for (std::size_t i = 0; i < n; ++i) lvl.verts[i] = lvl.verts[i] + fr.World(i, mr.detail[i]);
    return lvl;
}

// Write level k into the mesh, keeping how it is shaded.
void Put(Mesh& m, const std::shared_ptr<Multires>& mr, const PolyMesh& shown) {
    const bool smooth = m.HasNormals();
    Mesh out = shown.ToMesh();
    out.name.clear();
    if (smooth || mr->shown > 0) out.ComputeSmoothNormals();
    mr->shownVertices = (int)out.vertices.size();
    mr->shownTriangles = out.TriangleCount();
    out.multires = mr;
    m = std::move(out);
}

MultiresReport Done(MultiresReport r, const Mesh& m, Clock::time_point t0) {
    r.triangles = m.TriangleCount();
    if (m.multires) {
        r.levels = m.multires->levels; r.shown = m.multires->shown;
        long long faces = 0;
        CatmullClarkFits(m.multires->base, m.multires->levels, &faces, Mesh::kMaxDetailTriangles);
        r.topTriangles = m.multires->levels == 0 ? (long long)m.multires->base.ToMesh().TriangleCount() : faces * 2;
    }
    r.seconds = std::chrono::duration<double>(Clock::now() - t0).count();
    return r;
}

// The stack with the edit made to the shown level taken in. Null with `why` when the mesh no longer matches.
std::shared_ptr<Multires> Synced(const Mesh& m, std::string* why) {
    const Multires& old = *m.multires;
    if ((int)m.vertices.size() != old.shownVertices || m.TriangleCount() != old.shownTriangles) {
        if (why) *why = "The model was changed by a tool that adds or removes corners or faces, so its multiresolution levels no longer fit. Use multires 'off' to keep the model as it is (the levels are dropped), or undo that change.";
        return nullptr;
    }
    auto mr = std::make_shared<Multires>(old);
    const int k = old.shown;
    if (k == 0) {                                          // the base cage itself was edited
        for (std::size_t i = 0; i < mr->base.verts.size() && i < m.vertices.size(); ++i) mr->base.verts[i] = m.vertices[i];
        return mr;
    }
    const PolyMesh shownBefore = Shown(old, k);
    const std::size_t nk = shownBefore.verts.size();
    if (nk > m.vertices.size()) { if (why) *why = "The model does not match its multiresolution levels."; return nullptr; }
    PolyMesh delta = shownBefore;                          // the edit at level k, as a field on that level's corners
    bool any = false;
    for (std::size_t i = 0; i < nk; ++i) { delta.verts[i] = m.vertices[i] - shownBefore.verts[i]; if (delta.verts[i].SqrMagnitude() > 0.0f) any = true; }
    if (!any) return mr;
    const PolyMesh top = Level(old, old.levels);
    const Frames fr = MakeFrames(top);
    if (mr->detail.size() != top.verts.size()) mr->detail.assign(top.verts.size(), Vec3{0, 0, 0});
    if (k == old.levels) {
        for (std::size_t i = 0; i < nk; ++i) mr->detail[i] = fr.Local(i, m.vertices[i] - top.verts[i]);
        return mr;
    }
    // A middle level: subdivide the edit up to the top (Catmull-Clark is linear in the positions) and add it there.
    for (PolyFace& f : delta.faces) f.uvs.clear();
    delta.seams.clear();
    const PolyMesh up = CatmullClark(delta, old.levels - k, Mesh::kMaxDetailTriangles);
    for (std::size_t i = 0; i < top.verts.size() && i < up.verts.size(); ++i) mr->detail[i] += fr.Local(i, up.verts[i]);
    return mr;
}
} // namespace

bool MultiresSync(Mesh& m, std::string* why) {
    if (!m.multires) { if (why) *why = "The model has no multiresolution levels."; return false; }
    std::shared_ptr<Multires> mr = Synced(m, why);
    if (!mr) return false;
    m.multires = mr;
    return true;
}

MultiresReport MultiresAddLevels(Mesh& m, int count, long long maxTriangles) {
    const auto t0 = Clock::now();
    MultiresReport r;
    if (count < 1 || count > 8) { r.message = "Add 1 to 8 levels at a time."; return Done(r, m, t0); }
    maxTriangles = std::clamp<long long>(maxTriangles, 0, Mesh::kMaxDetailTriangles);
    std::shared_ptr<Multires> mr;
    if (m.multires) {
        std::string why;
        mr = Synced(m, &why);
        if (!mr) { r.message = why; return Done(r, m, t0); }
    } else {
        if (m.TriangleCount() == 0) { r.message = "The model has no faces."; return Done(r, m, t0); }
        mr = std::make_shared<Multires>();
        mr->base = PolyMesh::FromMesh(m);
        if (mr->base.faces.empty()) { r.message = "The model has no usable faces."; return Done(r, m, t0); }
    }
    long long faces = 0;
    if (!CatmullClarkFits(mr->base, mr->levels + count, &faces, maxTriangles)) {
        r.message = "That would make about " + std::to_string(faces * 2) + " triangles at the top level, over the budget of " + std::to_string(maxTriangles) + ". Add fewer levels.";
        return Done(r, m, t0);
    }
    if (!mr->detail.empty()) {
        // The new top is the old top (with its detail) subdivided; its detail is measured against the new smooth level.
        PolyMesh oldTop = Shown(*mr, mr->levels);
        const PolyMesh newTop = CatmullClark(oldTop, count, Mesh::kMaxDetailTriangles);
        mr->levels += count;
        const PolyMesh smooth = Level(*mr, mr->levels);
        const Frames fr = MakeFrames(smooth);
        mr->detail.assign(smooth.verts.size(), Vec3{0, 0, 0});
        for (std::size_t i = 0; i < smooth.verts.size() && i < newTop.verts.size(); ++i) mr->detail[i] = fr.Local(i, newTop.verts[i] - smooth.verts[i]);
    } else {
        mr->levels += count;
    }
    mr->shown = mr->levels;
    Put(m, mr, Shown(*mr, mr->shown));
    r.ok = true;
    r.message = "The model now has " + std::to_string(mr->levels) + " levels above its base and shows the top one (" + std::to_string(m.TriangleCount()) + " triangles).";
    return Done(r, m, t0);
}

MultiresReport MultiresShow(Mesh& m, int level) {
    const auto t0 = Clock::now();
    MultiresReport r;
    if (!m.multires) { r.message = "The model has no multiresolution levels; add some first."; return Done(r, m, t0); }
    if (level < 0 || level > m.multires->levels) { r.message = "Level must be from 0 (the base) to " + std::to_string(m.multires->levels) + " (the top)."; return Done(r, m, t0); }
    std::string why;
    std::shared_ptr<Multires> mr = Synced(m, &why);
    if (!mr) { r.message = why; return Done(r, m, t0); }
    mr->shown = level;
    Put(m, mr, Shown(*mr, level));
    r.ok = true;
    r.message = "Showing level " + std::to_string(level) + (level == 0 ? " (the base)" : level == mr->levels ? " (the top)" : "") + ": " + std::to_string(m.TriangleCount()) + " triangles.";
    return Done(r, m, t0);
}

MultiresReport MultiresApply(Mesh& m) {
    const auto t0 = Clock::now();
    MultiresReport r;
    if (!m.multires) { r.message = "The model has no multiresolution levels."; return Done(r, m, t0); }
    std::string why;
    std::shared_ptr<Multires> mr = Synced(m, &why);
    if (!mr) { r.message = why; return Done(r, m, t0); }
    mr->shown = mr->levels;
    Put(m, mr, Shown(*mr, mr->levels));
    m.multires.reset();
    r.ok = true;
    r.message = "The top level is now the model itself (" + std::to_string(m.TriangleCount()) + " triangles); the levels were removed.";
    return Done(r, m, t0);
}

MultiresReport MultiresDeleteHigher(Mesh& m) {
    const auto t0 = Clock::now();
    MultiresReport r;
    if (!m.multires) { r.message = "The model has no multiresolution levels."; return Done(r, m, t0); }
    std::string why;
    std::shared_ptr<Multires> mr = Synced(m, &why);
    if (!mr) { r.message = why; return Done(r, m, t0); }
    const int k = mr->shown;
    const int dropped = mr->levels - k;
    if (k == 0) mr->detail.clear();
    else if (!mr->detail.empty()) {
        const std::size_t nk = Level(*mr, k).verts.size();   // the shown level's corners are the first nk of the top's
        mr->detail.resize(std::min(nk, mr->detail.size()));
    }
    mr->levels = k;
    Put(m, mr, Shown(*mr, k));
    r.ok = true;
    r.message = dropped == 0 ? "The top level is shown already; nothing was removed." : std::to_string(dropped) + " higher levels were removed; level " + std::to_string(k) + " is the top now.";
    return Done(r, m, t0);
}

MultiresReport MultiresOff(Mesh& m) {
    const auto t0 = Clock::now();
    MultiresReport r;
    r.ok = true;
    r.message = m.multires ? "The levels were removed; the model stays as it is shown." : "The model had no multiresolution levels.";
    m.multires.reset();
    return Done(r, m, t0);
}

// ---- Text --------------------------------------------------------------------------------------------------------
std::string MultiresToText(const Multires& mr) {
    std::string o;
    char buf[64];
    auto num = [&](double v) { std::snprintf(buf, sizeof buf, " %.9g", v); o += buf; };
    auto in = [&](long long v) { o += ' '; o += std::to_string(v); };
    o += "multires 1";
    in(mr.levels); in(mr.shown); in(mr.shownVertices); in(mr.shownTriangles);
    const PolyMesh& b = mr.base;
    in((long long)b.verts.size());
    for (const Vec3& v : b.verts) { num(v.x); num(v.y); num(v.z); }
    in((long long)b.faces.size());
    for (const PolyFace& f : b.faces) {
        in(f.Size());
        for (int v : f.verts) in(v);
        const bool uv = f.uvs.size() == f.verts.size();
        in(uv ? 1 : 0);
        if (uv) for (const Vec2& t : f.uvs) { num(t.x); num(t.y); }
        in(f.material);
        in(f.hasColor ? 1 : 0);
        if (f.hasColor) { num(f.color.r); num(f.color.g); num(f.color.b); num(f.color.a); }
    }
    in((long long)b.slotColors.size());
    for (const Color& c : b.slotColors) { num(c.r); num(c.g); num(c.b); num(c.a); }
    in((long long)b.creases.size());
    for (const EdgeCrease& c : b.creases) { in(c.a); in(c.b); num(c.w); }
    in((long long)b.seams.size());
    for (const auto& s : b.seams) { in(s.first); in(s.second); }
    in((long long)mr.detail.size());
    for (const Vec3& v : mr.detail) { num(v.x); num(v.y); num(v.z); }
    return o;
}

bool MultiresFromText(const std::string& text, Multires& out, std::string* error) {
    std::istringstream in(text);
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    std::string word; int version = 0;
    if (!(in >> word >> version) || word != "multires" || version != 1) return fail("not a multires record");
    Multires mr;
    long long nv = 0, nf = 0;
    if (!(in >> mr.levels >> mr.shown >> mr.shownVertices >> mr.shownTriangles >> nv)) return fail("multires: bad header");
    if (mr.levels < 0 || mr.levels > 12 || mr.shown < 0 || mr.shown > mr.levels || nv < 0 || nv > 50000000) return fail("multires: bad counts");
    auto finite = [](float v) { return std::isfinite(v); };
    mr.base.verts.resize((std::size_t)nv);
    for (Vec3& v : mr.base.verts) if (!(in >> v.x >> v.y >> v.z) || !finite(v.x + v.y + v.z)) return fail("multires: bad corner");
    if (!(in >> nf) || nf < 0 || nf > 50000000) return fail("multires: bad face count");
    mr.base.faces.resize((std::size_t)nf);
    for (PolyFace& f : mr.base.faces) {
        int k = 0, uv = 0, col = 0;
        if (!(in >> k) || k < 3 || k > 100000) return fail("multires: bad face");
        f.verts.resize((std::size_t)k);
        for (int& v : f.verts) if (!(in >> v) || v < 0 || v >= nv) return fail("multires: bad face corner");
        if (!(in >> uv)) return fail("multires: bad face");
        if (uv) { f.uvs.resize((std::size_t)k); for (Vec2& t : f.uvs) if (!(in >> t.x >> t.y)) return fail("multires: bad uv"); }
        if (!(in >> f.material >> col)) return fail("multires: bad face");
        f.hasColor = col != 0;
        if (f.hasColor && !(in >> f.color.r >> f.color.g >> f.color.b >> f.color.a)) return fail("multires: bad colour");
    }
    long long n = 0;
    if (!(in >> n) || n < 0 || n > 100000) return fail("multires: bad slots");
    mr.base.slotColors.resize((std::size_t)n);
    for (Color& c : mr.base.slotColors) if (!(in >> c.r >> c.g >> c.b >> c.a)) return fail("multires: bad slot");
    if (!(in >> n) || n < 0 || n > 50000000) return fail("multires: bad creases");
    for (long long i = 0; i < n; ++i) { EdgeCrease c; if (!(in >> c.a >> c.b >> c.w)) return fail("multires: bad crease"); if (c.a >= 0 && c.b >= 0 && c.a < nv && c.b < nv && finite(c.w)) mr.base.creases.push_back(c); }
    if (!(in >> n) || n < 0 || n > 50000000) return fail("multires: bad seams");
    for (long long i = 0; i < n; ++i) { int a, b; if (!(in >> a >> b)) return fail("multires: bad seam"); if (a >= 0 && b >= 0 && a < nv && b < nv) mr.base.seams.push_back({a, b}); }
    if (!(in >> n) || n < 0 || n > 50000000) return fail("multires: bad detail count");
    mr.detail.resize((std::size_t)n);
    for (Vec3& v : mr.detail) if (!(in >> v.x >> v.y >> v.z) || !finite(v.x + v.y + v.z)) return fail("multires: bad detail");
    out = std::move(mr);
    return true;
}

} // namespace okay::modeling
