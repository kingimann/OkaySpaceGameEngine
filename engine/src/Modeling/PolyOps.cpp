#include "okay/Modeling/PolyOps.hpp"
#include <unordered_map>
#include <cstdint>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace okay::modeling {

namespace {
// The look (material slot and colour) a face made out of nothing takes: that of the first of the first `limit` faces
// that uses one of `verts`, so a bridge, a fill, a grid fill, a spin or a bevel cap matches the surface it joins.
struct Look { int material = 0; bool hasColor = false; Color color{1, 1, 1, 1}; int part = -1; };
Look LookNear(const PolyMesh& pm, const std::vector<int>& verts, int limit) {
    Look lk;
    const int n = std::min(limit, (int)pm.faces.size());
    for (int f = 0; f < n; ++f)
        for (int v : pm.faces[(std::size_t)f].verts)
            if (std::find(verts.begin(), verts.end(), v) != verts.end()) {
                const PolyFace& F = pm.faces[(std::size_t)f];
                lk.material = F.material; lk.hasColor = F.hasColor; lk.color = F.color; lk.part = F.part; return lk;
            }
    if (n > 0) { const PolyFace& F = pm.faces[0]; lk.material = F.material; lk.hasColor = F.hasColor; lk.color = F.color; lk.part = F.part; }   // nothing touches those vertices: match the mesh
    return lk;
}
void ApplyLook(PolyFace& f, const Look& lk) { f.material = lk.material; f.hasColor = lk.hasColor; f.color = lk.color; f.part = lk.part; }

std::pair<int, int> Key(int a, int b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); }

int CornerIn(const PolyFace& f, int v) {
    for (int i = 0; i < f.Size(); ++i) if (f.verts[i] == v) return i;
    return -1;
}
// Does face f run u -> v (v right after u)?
bool Runs(const PolyFace& f, int u, int v) {
    const int i = CornerIn(f, u);
    return i >= 0 && f.verts[(i + 1) % f.Size()] == v;
}
int Next(const PolyFace& f, int v) { const int i = CornerIn(f, v); return i < 0 ? -1 : f.verts[(i + 1) % f.Size()]; }
int Prev(const PolyFace& f, int v) { const int i = CornerIn(f, v); return i < 0 ? -1 : f.verts[(i + f.Size() - 1) % f.Size()]; }
bool HasUV(const PolyFace& f) { return !f.uvs.empty() && f.uvs.size() == f.verts.size(); }
Vec2 UVOf(const PolyFace& f, int v) {
    const int i = CornerIn(f, v);
    return (i >= 0 && HasUV(f)) ? f.uvs[i] : Vec2{0, 0};
}
Vec2 Lerp2(const Vec2& a, const Vec2& b, float t) { return Vec2{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
Vec3 Lerp3(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
// Edges whose two ends are real, different vertices (a hand-built or stale selection can name ones that are not).
EdgeList ValidEdges(const PolyMesh& pm, const EdgeList& in) {
    EdgeList out;
    for (const auto& e : in) if (e.first >= 0 && e.second >= 0 && e.first < (int)pm.verts.size() && e.second < (int)pm.verts.size() && e.first != e.second) out.push_back(e);
    return out;
}


// Remove repeated corners and back-and-forth spikes (x v x) left by merging faces.
void CleanFace(PolyFace& f) {
    const bool uv = HasUV(f);
    bool changed = true;
    while (changed && f.Size() >= 3) {
        changed = false;
        for (int i = 0; i < f.Size() && f.Size() >= 3; ++i) {
            const int n = f.Size();
            const int j = (i + 1) % n;
            if (f.verts[i] == f.verts[j]) {   // repeated corner
                f.verts.erase(f.verts.begin() + j);
                if (uv) f.uvs.erase(f.uvs.begin() + j);
                changed = true; break;
            }
            const int k = (i + 2) % n;
            if (n > 3 && f.verts[i] == f.verts[k]) {   // spike i -> j -> i: drop j and the second i
                const int hi = std::max(j, k), lo = std::min(j, k);
                f.verts.erase(f.verts.begin() + hi); f.verts.erase(f.verts.begin() + lo);
                if (uv) { f.uvs.erase(f.uvs.begin() + hi); f.uvs.erase(f.uvs.begin() + lo); }
                changed = true; break;
            }
        }
    }
}

// Merge the two faces on edge a-b into the first. False if they aren't two different faces.
bool MergeAcross(PolyMesh& pm, int a, int b) {
    int f0 = -1, f1 = -1;
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        if (Runs(pm.faces[f], a, b)) f0 = f;
        else if (Runs(pm.faces[f], b, a)) f1 = f;
    }
    if (f0 < 0 || f1 < 0 || f0 == f1) return false;
    const PolyFace& A = pm.faces[f0];
    const PolyFace& B = pm.faces[f1];
    const bool uv = HasUV(A) && HasUV(B);
    PolyFace m;
    m.material = A.material; m.hasColor = A.hasColor; m.color = A.color; m.part = A.part;
    // A from b round to a, then B from just after a round to just before b.
    const int ib = CornerIn(A, b), n = A.Size();
    for (int k = 0; k < n; ++k) {
        const int c = (ib + k) % n;
        m.verts.push_back(A.verts[c]);
        if (uv) m.uvs.push_back(A.uvs[c]);
    }
    const int ia = CornerIn(B, a), nb = B.Size();
    for (int k = 1; k < nb - 1; ++k) {
        const int c = (ia + k) % nb;
        m.verts.push_back(B.verts[c]);
        if (uv) m.uvs.push_back(B.uvs[c]);
    }
    CleanFace(m);
    pm.faces[f0] = m;
    pm.faces.erase(pm.faces.begin() + f1);
    return true;
}

// Take vertex v out of every face (faces left with fewer than 3 corners go).
void RemoveVertexFromFaces(PolyMesh& pm, int v) {
    for (int f = (int)pm.faces.size() - 1; f >= 0; --f) {
        PolyFace& F = pm.faces[f];
        const bool uv = HasUV(F);
        for (int i = F.Size() - 1; i >= 0; --i)
            if (F.verts[i] == v) { F.verts.erase(F.verts.begin() + i); if (uv) F.uvs.erase(F.uvs.begin() + i); }
        CleanFace(F);
        if (F.Size() < 3) pm.faces.erase(pm.faces.begin() + f);
    }
}

// The UV a vertex has in any face (in edit mode every corner of a vertex shares it).
bool AnyUV(const PolyMesh& pm, int v, Vec2& out) {
    for (const PolyFace& f : pm.faces)
        if (HasUV(f)) { const int i = CornerIn(f, v); if (i >= 0) { out = f.uvs[i]; return true; } }
    return false;
}
bool MeshHasUV(const PolyMesh& pm) {
    for (const PolyFace& f : pm.faces) if (HasUV(f)) return true;
    return false;
}
} // namespace

// ---------------------------------------------------------------------------
PolyTopology::PolyTopology(const PolyMesh& pm) : m_pm(pm), m_nbr(pm.verts.size()) {
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        const auto& v = pm.faces[f].verts;
        for (int i = 0; i < (int)v.size(); ++i) {
            const int a = v[i], b = v[(i + 1) % v.size()];
            if (a == b || a < 0 || b < 0 || a >= (int)pm.verts.size() || b >= (int)pm.verts.size()) continue;
            auto& list = m_edgeFaces[Key(a, b)];
            if (list.empty()) { m_nbr[a].push_back(b); m_nbr[b].push_back(a); }
            if (std::find(list.begin(), list.end(), f) == list.end()) list.push_back(f);
        }
    }
}
const std::vector<int>& PolyTopology::FacesOf(int a, int b) const {
    auto it = m_edgeFaces.find(Key(a, b));
    return it == m_edgeFaces.end() ? m_none : it->second;
}
const std::vector<int>& PolyTopology::Neighbours(int v) const {
    return (v >= 0 && v < (int)m_nbr.size()) ? m_nbr[v] : m_none;
}
bool PolyTopology::IsEdge(int a, int b) const { return m_edgeFaces.count(Key(a, b)) != 0; }
int PolyTopology::Corner(int f, int v) const {
    return (f >= 0 && f < (int)m_pm.faces.size()) ? CornerIn(m_pm.faces[f], v) : -1;
}

// ---------------------------------------------------------------------------
EdgeList EdgeLoop(const PolyMesh& pm, int a, int b) {
    PolyTopology T(pm);
    if (!T.IsEdge(a, b)) return {};
    const bool border = T.IsBoundary(a, b);
    std::set<std::pair<int, int>> seen{Key(a, b)};
    auto walk = [&](int prev, int cur) {
        EdgeList out;
        for (int guard = 0; guard < 100000; ++guard) {
            int next = -1;
            if (border) {
                for (int n : T.Neighbours(cur))
                    if (n != prev && T.IsBoundary(cur, n)) { if (next >= 0) return out; next = n; }
            } else {
                // A 4-way vertex: the way on is the one edge that shares no face with the way in.
                if (T.Neighbours(cur).size() != 4) return out;
                const std::vector<int>& in = T.FacesOf(prev, cur);
                if (in.size() != 2) return out;
                for (int n : T.Neighbours(cur)) {
                    if (n == prev) continue;
                    const std::vector<int>& fs = T.FacesOf(cur, n);
                    if (fs.size() != 2) continue;
                    bool shares = false;
                    for (int f : fs) if (f == in[0] || f == in[1]) shares = true;
                    if (shares) continue;
                    if (next >= 0) return out;
                    next = n;
                }
            }
            if (next < 0 || !seen.insert(Key(cur, next)).second) return out;
            out.push_back({cur, next});
            prev = cur; cur = next;
        }
        return out;
    };
    EdgeList fwd = walk(a, b);
    EdgeList bwd = walk(b, a);
    EdgeList out;
    for (auto it = bwd.rbegin(); it != bwd.rend(); ++it) out.push_back({it->second, it->first});
    out.push_back({a, b});
    out.insert(out.end(), fwd.begin(), fwd.end());
    return out;
}

namespace {
// The ring through a-b, with edges oriented so each edge's first vertex sits
// next to the previous edge's first vertex, and the quads between them
// (quads[i] joins edges[i] and edges[i + 1], wrapping when closed).
struct Ring { EdgeList edges; std::vector<int> quads; bool closed = false; };
Ring RingWalk(const PolyMesh& pm, const PolyTopology& T, int a, int b) {
    Ring r;
    if (!T.IsEdge(a, b)) return r;
    const std::vector<int> start = T.FacesOf(a, b);
    std::set<std::pair<int, int>> seen{Key(a, b)};
    std::set<int> used;
    // The edge facing (s, t) across quad f, oriented the same way.
    auto opposite = [&](int f, int s, int t) {
        const PolyFace& F = pm.faces[f];
        const int ns = Next(F, s) == t ? Prev(F, s) : Next(F, s);
        const int nt = Next(F, t) == s ? Prev(F, t) : Next(F, t);
        return std::make_pair(ns, nt);
    };
    auto walk = [&](int face, EdgeList& edges, std::vector<int>& quads) {
        int s = a, t = b;
        for (int guard = 0; guard < 100000 && face >= 0; ++guard) {
            if (pm.faces[face].Size() != 4 || used.count(face)) return;
            const auto o = opposite(face, s, t);
            used.insert(face);
            quads.push_back(face);
            if (Key(o.first, o.second) == Key(a, b)) { r.closed = true; return; }
            if (!seen.insert(Key(o.first, o.second)).second) { quads.pop_back(); return; }
            edges.push_back(o);
            int nextFace = -1;
            const std::vector<int>& fs = T.FacesOf(o.first, o.second);
            if (fs.size() != 2) return;
            for (int g : fs) if (g != face) nextFace = g;
            face = nextFace; s = o.first; t = o.second;
        }
    };
    EdgeList fe, be;
    std::vector<int> fq, bq;
    if (!start.empty()) walk(start[0], fe, fq);
    if (!r.closed && start.size() == 2) walk(start[1], be, bq);
    for (auto it = be.rbegin(); it != be.rend(); ++it) r.edges.push_back(*it);
    r.edges.push_back({a, b});
    r.edges.insert(r.edges.end(), fe.begin(), fe.end());
    for (auto it = bq.rbegin(); it != bq.rend(); ++it) r.quads.push_back(*it);
    r.quads.insert(r.quads.end(), fq.begin(), fq.end());
    return r;
}
} // namespace

EdgeList EdgeRing(const PolyMesh& pm, int a, int b) {
    PolyTopology T(pm);
    return RingWalk(pm, T, a, b).edges;
}

std::vector<EdgeChain> OrderChains(const EdgeList& edges) {
    std::map<int, std::vector<int>> adj;
    std::set<std::pair<int, int>> left;
    for (const auto& e : edges) {
        if (e.first == e.second || !left.insert(Key(e.first, e.second)).second) continue;
        adj[e.first].push_back(e.second);
        adj[e.second].push_back(e.first);
    }
    std::vector<EdgeChain> out;
    auto take = [&](int a, int b) { return left.erase(Key(a, b)) != 0; };
    auto extend = [&](std::vector<int>& chain) {
        for (;;) {
            const int cur = chain.back();
            int next = -1;
            for (int n : adj[cur]) if (left.count(Key(cur, n))) { next = n; break; }
            if (next < 0) return;
            take(cur, next);
            chain.push_back(next);
        }
    };
    // Open chains first (start at an end), then whatever is left are loops.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& kv : adj) {
            if (pass == 0 && kv.second.size() != 1) continue;
            for (int n : kv.second) {
                if (!left.count(Key(kv.first, n))) continue;
                EdgeChain c;
                c.verts = {kv.first, n};
                take(kv.first, n);
                extend(c.verts);
                if (c.verts.size() > 2 && c.verts.front() == c.verts.back()) { c.verts.pop_back(); c.closed = true; }
                out.push_back(c);
            }
        }
    }
    return out;
}

// How many triangles the mesh is when drawn: a face with n sides is n - 2 triangles.
static long long TriangleCountOf(const PolyMesh& pm) {
    long long n = 0;
    for (const PolyFace& f : pm.faces) if (f.verts.size() >= 3) n += (long long)f.verts.size() - 2;
    return n;
}

// ---------------------------------------------------------------------------
EdgeList LoopCut(PolyMesh& pm, int a, int b, int cuts, float position, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return EdgeList{}; };
    if (!std::isfinite(position)) return fail("The cut position is not a number.");
    cuts = std::clamp(cuts, 1, kMaxLoopCuts);
    PolyTopology T(pm);
    const Ring r = RingWalk(pm, T, a, b);
    if (r.edges.empty() || r.quads.empty()) return fail("No ring of four-sided faces runs through that edge.");
    // Each cut adds one four-sided face (two triangles) per quad of the ring: refuse (mesh unchanged) above
    // the shared budget, counted in triangles like every other tool.
    if (Mesh::WouldExceedBudget(TriangleCountOf(pm) + 2LL * (long long)r.quads.size() * cuts)) return fail(Mesh::BudgetText());
    const int n = (int)r.edges.size();
    const float pos = std::clamp(position, 0.01f, 0.99f);
    auto frac = [&](int k) { return cuts == 1 ? pos : (float)k / (float)(cuts + 1); };
    // New vertices along each ring edge, from its first vertex to its second.
    std::vector<std::vector<int>> along(n);
    for (int i = 0; i < n; ++i) {
        const Vec3 A = pm.verts[r.edges[i].first], B = pm.verts[r.edges[i].second];
        along[i].push_back(r.edges[i].first);
        for (int k = 1; k <= cuts; ++k) { along[i].push_back((int)pm.verts.size()); pm.verts.push_back(Lerp3(A, B, frac(k))); }
        along[i].push_back(r.edges[i].second);
        // A seam on a cut edge carries on along both halves.
        if (pm.IsSeam(r.edges[i].first, r.edges[i].second)) {
            pm.SetSeam(r.edges[i].first, r.edges[i].second, false);
            for (std::size_t j = 0; j + 1 < along[i].size(); ++j) pm.SetSeam(along[i][j], along[i][j + 1], true);
        }
    }
    auto fracOf = [&](int j) { return j == 0 ? 0.0f : j == cuts + 1 ? 1.0f : frac(j); };
    const std::set<int> ringQuads(r.quads.begin(), r.quads.end());
    // Faces on the ring edges that aren't ring quads (the ends of an open ring)
    // get the new vertices on their side, so the mesh stays connected.
    for (int i = 0; i < n; ++i) {
        const int s = r.edges[i].first, t = r.edges[i].second;
        for (int g : T.FacesOf(s, t)) {
            if (ringQuads.count(g)) continue;
            PolyFace& G = pm.faces[g];
            const bool uv = HasUV(G);
            const bool st = Runs(G, s, t);
            const int at = CornerIn(G, st ? s : t);
            const Vec2 us = UVOf(G, s), ut = UVOf(G, t);
            std::vector<int> ins; std::vector<Vec2> insUV;
            for (int k = 1; k <= cuts; ++k) {
                const int j = st ? k : cuts + 1 - k;
                ins.push_back(along[i][j]);
                insUV.push_back(Lerp2(us, ut, fracOf(j)));
            }
            G.verts.insert(G.verts.begin() + at + 1, ins.begin(), ins.end());
            if (uv) G.uvs.insert(G.uvs.begin() + at + 1, insUV.begin(), insUV.end());
        }
    }
    // Each ring quad becomes cuts + 1 quads.
    const int nq = (int)r.quads.size();
    for (int q = 0; q < nq; ++q) {
        const int i = q, i2 = (q + 1) % n;
        const PolyFace Q = pm.faces[r.quads[q]];
        const bool uv = HasUV(Q);
        const bool fwd = Runs(Q, r.edges[i].first, r.edges[i].second);
        auto uvAt = [&](int edge, int j) {
            return Lerp2(UVOf(Q, r.edges[edge].first), UVOf(Q, r.edges[edge].second), fracOf(j));
        };
        for (int j = 0; j <= cuts; ++j) {
            PolyFace F;
            F.material = Q.material; F.hasColor = Q.hasColor; F.color = Q.color; F.part = Q.part;
            const int ja = fwd ? j : j + 1, jb = fwd ? j + 1 : j;
            F.verts = {along[i][ja], along[i][jb], along[i2][jb], along[i2][ja]};
            if (uv) F.uvs = {uvAt(i, ja), uvAt(i, jb), uvAt(i2, jb), uvAt(i2, ja)};
            if (j == 0) pm.faces[r.quads[q]] = F; else pm.faces.push_back(F);
        }
    }
    EdgeList made;
    for (int k = 1; k <= cuts; ++k)
        for (int q = 0; q < nq; ++q) made.push_back({along[q][k], along[(q + 1) % n][k]});
    return made;
}

// ---------------------------------------------------------------------------
int EdgeSlide(PolyMesh& pm, const EdgeList& loop, float amount, const std::vector<Vec3>* from) {
    if (!std::isfinite(amount)) return 0;
    const std::vector<Vec3> start = from ? *from : pm.verts;
    if (start.size() < pm.verts.size()) return 0;
    const float t = std::clamp(std::fabs(amount), 0.0f, 1.0f);
    const bool left = amount > 0;
    std::set<int> onLoop;
    for (const auto& e : loop) { onLoop.insert(e.first); onLoop.insert(e.second); }
    // The face that runs u -> v.
    auto faceRunning = [&](int u, int v) -> const PolyFace* {
        for (const PolyFace& f : pm.faces) if (Runs(f, u, v)) return &f;
        return nullptr;
    };
    struct Move { int v; int rail; };
    std::vector<Move> moves;
    for (const EdgeChain& c : OrderChains(loop)) {
        const int m = (int)c.verts.size();
        for (int k = 0; k < m; ++k) {
            const int v = c.verts[k];
            int rail = -1;
            const bool hasAfter = k + 1 < m || c.closed;
            if (hasAfter) {
                const int w = c.verts[(k + 1) % m];
                const PolyFace* f = left ? faceRunning(v, w) : faceRunning(w, v);
                if (f) rail = left ? Prev(*f, v) : Next(*f, v);
            } else if (k > 0) {
                const int u = c.verts[k - 1];
                const PolyFace* f = left ? faceRunning(u, v) : faceRunning(v, u);
                if (f) rail = left ? Next(*f, v) : Prev(*f, v);
            }
            if (rail >= 0 && !onLoop.count(rail)) moves.push_back({v, rail});
        }
    }
    std::vector<Vec3> target = pm.verts;
    std::vector<char> moved(pm.verts.size(), 0);
    for (const Move& mv : moves) { target[mv.v] = Lerp3(start[mv.v], start[mv.rail], t); moved[mv.v] = 1; }
    // UVs. Inside one face the texture is (close to) an affine map of the surface, so a
    // corner that moves by d changes its UV by d read through that map. The map is taken
    // from the corner and two other corners of the same face (its two neighbours when they
    // make a proper triangle, which includes the rail, so a slide toward the rail moves the
    // UV exactly that fraction toward the rail's UV). Faces on the far side of the loop get
    // the same displacement through their own map. Every face uses only its own corner UVs,
    // so a seam stays split. Read against the current positions, so calling again from the
    // same start (interactive use) replaces the last slide instead of adding to it.
    for (PolyFace& f : pm.faces) {
        if (!HasUV(f)) continue;
        const int n = f.Size();
        std::vector<Vec2> nuv = f.uvs;
        for (int i = 0; i < n; ++i) {
            const int v = f.verts[i];
            if (v < 0 || v >= (int)moved.size() || !moved[v]) continue;
            const Vec3 d = target[v] - pm.verts[v];
            if (d.SqrMagnitude() <= 0.0f) continue;
            const Vec3 p0 = pm.verts[v];
            // Solve d = a*e1 + b*e2 (least squares in the triangle's plane) for corners j, k.
            auto solve = [&](int j, int k, Vec2& out) {
                const Vec3 e1 = pm.verts[f.verts[j]] - p0, e2 = pm.verts[f.verts[k]] - p0;
                const float a11 = Vec3::Dot(e1, e1), a12 = Vec3::Dot(e1, e2), a22 = Vec3::Dot(e2, e2);
                const float det = a11 * a22 - a12 * a12;
                if (!(det > 1e-6f * a11 * a22) || !std::isfinite(det)) return false;   // (nearly) a straight line
                const float b1 = Vec3::Dot(d, e1), b2 = Vec3::Dot(d, e2);
                const float a = (b1 * a22 - b2 * a12) / det, b = (a11 * b2 - a12 * b1) / det;
                const Vec2 u0 = f.uvs[i], u1 = f.uvs[j], u2 = f.uvs[k];
                out = Vec2{u0.x + a * (u1.x - u0.x) + b * (u2.x - u0.x), u0.y + a * (u1.y - u0.y) + b * (u2.y - u0.y)};
                return std::isfinite(out.x) && std::isfinite(out.y);
            };
            Vec2 uv;
            bool ok = solve((i + 1) % n, (i + n - 1) % n, uv);
            // A straight corner (an n-gon with a vertex in the middle of a side): use the
            // best-shaped triangle with any two other corners.
            for (int j = 0; j < n && !ok; ++j)
                for (int k = j + 1; k < n && !ok; ++k)
                    if (j != i && k != i) ok = solve(j, k, uv);
            if (ok) nuv[i] = uv;
        }
        f.uvs = std::move(nuv);
    }
    for (const Move& mv : moves) pm.verts[mv.v] = target[mv.v];
    return (int)moves.size();
}

// ---------------------------------------------------------------------------
int DissolveEdges(PolyMesh& pm, const EdgeList& edges, bool cleanVerts) {
    // Works on a directed-edge -> face table kept up to date as faces merge, so the cost
    // grows with the number of edges, not edges x faces (audit: dissolving every edge of a
    // 100k-triangle mesh took minutes with the old whole-mesh scan per edge).
    const int nv = (int)pm.verts.size();
    auto key = [&](int a, int b) { return (std::int64_t)a * (nv + 1) + b; };
    std::unordered_map<std::int64_t, int> owner;
    owner.reserve(pm.faces.size() * 4);
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        const PolyFace& F = pm.faces[f];
        for (int k = 0; k < F.Size(); ++k) {
            const int a = F.verts[k], b = F.verts[(k + 1) % F.Size()];
            if (a >= 0 && b >= 0 && a < nv && b < nv) owner[key(a, b)] = f;
        }
    }
    std::vector<char> dead(pm.faces.size(), 0);
    auto find = [&](int a, int b) {
        if (a < 0 || b < 0 || a >= nv || b >= nv) return -1;
        auto it = owner.find(key(a, b));
        if (it == owner.end() || dead[it->second] || !Runs(pm.faces[it->second], a, b)) return -1;
        return it->second;
    };
    int done = 0;
    std::set<int> ends;
    for (const auto& e : edges) {
        const int f0 = find(e.first, e.second), f1 = find(e.second, e.first);
        if (f0 < 0 || f1 < 0 || f0 == f1) continue;
        PolyFace A = pm.faces[f0];
        const PolyFace B = pm.faces[f1];
        const int a = e.first, b = e.second;
        const bool uv = HasUV(A) && HasUV(B);
        PolyFace m;
        m.material = A.material; m.hasColor = A.hasColor; m.color = A.color; m.part = A.part;
        const int ib = CornerIn(A, b), n = A.Size();
        for (int k = 0; k < n; ++k) {
            const int c = (ib + k) % n;
            m.verts.push_back(A.verts[c]);
            if (uv) m.uvs.push_back(A.uvs[c]);
        }
        const int ia = CornerIn(B, a), nb = B.Size();
        for (int k = 1; k < nb - 1; ++k) {
            const int c = (ia + k) % nb;
            m.verts.push_back(B.verts[c]);
            if (uv) m.uvs.push_back(B.uvs[c]);
        }
        CleanFace(m);
        if (m.Size() < 3) continue;       // the two faces together enclose nothing: keep them
        dead[f1] = 1;
        pm.faces[f0] = m;
        for (int k = 0; k < m.Size(); ++k) owner[key(m.verts[k], m.verts[(k + 1) % m.Size()])] = f0;
        ++done; ends.insert(a); ends.insert(b);
    }
    {
        std::vector<PolyFace> kept;
        kept.reserve(pm.faces.size());
        for (int f = 0; f < (int)pm.faces.size(); ++f) if (!dead[f]) kept.push_back(std::move(pm.faces[f]));
        pm.faces = std::move(kept);
    }
    if (cleanVerts && done > 0) {
        // A vertex left with two edges sits in the middle of a side: take it out, as long as
        // every face around it keeps at least three corners (so dissolving can never erase
        // the whole mesh; audit: 4 edges of a cube used to leave 0 faces).
        std::unordered_map<int, std::vector<int>> vf;      // faces around each end vertex
        std::unordered_map<int, std::set<int>> nbr;
        for (int f = 0; f < (int)pm.faces.size(); ++f) {
            const PolyFace& F = pm.faces[f];
            for (int k = 0; k < F.Size(); ++k) {
                const int v = F.verts[k];
                if (!ends.count(v)) continue;
                vf[v].push_back(f);
                nbr[v].insert(F.verts[(k + 1) % F.Size()]);
                nbr[v].insert(F.verts[(k + F.Size() - 1) % F.Size()]);
            }
        }
        std::vector<char> gone(pm.faces.size(), 0);
        for (int v : ends) {
            auto it = nbr.find(v);
            if (it == nbr.end() || it->second.size() != 2) continue;
            bool ok = true;
            for (int f : vf[v]) if (gone[f] || pm.faces[f].Size() <= 3) ok = false;
            if (!ok) continue;
            const int p = *it->second.begin(), q = *it->second.rbegin();
            for (int f : vf[v]) {
                PolyFace& F = pm.faces[f];
                const bool uv = HasUV(F);
                for (int i = F.Size() - 1; i >= 0; --i)
                    if (F.verts[i] == v) { F.verts.erase(F.verts.begin() + i); if (uv) F.uvs.erase(F.uvs.begin() + i); }
                CleanFace(F);
                if (F.Size() < 3) gone[f] = 1;
            }
            for (int w : {p, q}) {
                auto nw = nbr.find(w);
                if (nw == nbr.end()) continue;
                nw->second.erase(v);
                nw->second.insert(w == p ? q : p);
            }
        }
        std::vector<PolyFace> kept;
        for (int f = 0; f < (int)pm.faces.size(); ++f) if (!gone[f]) kept.push_back(std::move(pm.faces[f]));
        pm.faces = std::move(kept);
    }
    return done;
}

int DissolveVerts(PolyMesh& pm, const std::vector<int>& verts) {
    int done = 0;
    for (int v : verts) {
        if (v < 0 || v >= (int)pm.verts.size()) continue;
        bool used = false;
        for (const PolyFace& f : pm.faces) if (CornerIn(f, v) >= 0) used = true;
        if (!used) continue;
        for (int guard = 0; guard < 1000; ++guard) {
            PolyTopology T(pm);
            bool merged = false;
            for (int n : T.Neighbours(v))
                if (MergeAcross(pm, v, n) || MergeAcross(pm, n, v)) { merged = true; break; }
            if (!merged) break;
        }
        RemoveVertexFromFaces(pm, v);
        ++done;
    }
    return done;
}

// ---------------------------------------------------------------------------
int BridgeEdgeLoops(PolyMesh& pm, const EdgeList& edges, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return 0; };
    PolyTopology T(pm);
    for (const auto& e : edges)
        if (!T.IsBoundary(e.first, e.second)) return fail("Bridge needs edges on an open border of the mesh (select the rims of two holes or tube ends).");
    std::vector<EdgeChain> chains = OrderChains(ValidEdges(pm, edges));
    if (chains.size() != 2) return fail("Select exactly two separate edge loops to bridge.");
    EdgeChain A = chains[0], B = chains[1];
    if (A.closed != B.closed) return fail("Both loops need to be closed, or both open.");
    if (A.verts.size() != B.verts.size()) return fail("Both loops need the same number of edges.");
    for (int v : A.verts) if (std::find(B.verts.begin(), B.verts.end(), v) != B.verts.end())
        return fail("The two loops share a vertex.");
    const int n = (int)A.verts.size();
    // Orient each loop so the new faces run its border edges the other way round
    // from the faces already there (consistent normals).
    auto runs = [&](int u, int v) { for (const PolyFace& f : pm.faces) if (Runs(f, u, v)) return true; return false; };
    if (runs(A.verts[0], A.verts[1])) std::reverse(A.verts.begin(), A.verts.end());
    if (runs(B.verts[1], B.verts[0])) std::reverse(B.verts.begin(), B.verts.end());
    int shift = 0;
    if (A.closed) {
        float best = 1e30f;
        for (int r = 0; r < n; ++r) {
            float d = 0;
            for (int i = 0; i < n; ++i) d += (pm.verts[A.verts[i]] - pm.verts[B.verts[(i + r) % n]]).SqrMagnitude();
            if (d < best) { best = d; shift = r; }
        }
    }
    const bool uv = MeshHasUV(pm);
    const int faces = A.closed ? n : n - 1;
    std::vector<int> rim = A.verts; rim.insert(rim.end(), B.verts.begin(), B.verts.end());
    const Look bridgeLook = LookNear(pm, rim, (int)pm.faces.size());
    for (int i = 0; i < faces; ++i) {
        const int a0 = A.verts[i], a1 = A.verts[(i + 1) % n];
        const int b0 = B.verts[(i + shift) % n], b1 = B.verts[(i + 1 + shift) % n];
        PolyFace f;
        f.verts = {a0, a1, b1, b0};
        ApplyLook(f, bridgeLook);
        if (uv) for (int v : f.verts) { Vec2 t{0, 0}; AnyUV(pm, v, t); f.uvs.push_back(t); }
        pm.faces.push_back(f);
    }
    return faces;
}

// ---------------------------------------------------------------------------
int BridgeFaces(PolyMesh& pm, const std::vector<int>& faces, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return 0; };
    std::set<int> sel;
    for (int f : faces) {
        if (f < 0 || f >= (int)pm.faces.size()) return fail("A selected face does not exist (select the faces again).");
        sel.insert(f);
    }
    if (sel.size() < 2) return fail("Select two groups of faces to bridge, one on each side (for example two facing faces).");
    // Group the selected faces by shared edges (a small union-find).
    const std::vector<int> list(sel.begin(), sel.end());
    std::map<int, int> slot;
    for (int i = 0; i < (int)list.size(); ++i) slot[list[i]] = i;
    std::vector<int> parent(list.size());
    for (int i = 0; i < (int)parent.size(); ++i) parent[i] = i;
    auto root = [&](int i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
    std::map<std::pair<int, int>, std::vector<int>> edgeFaces;   // selected faces on each edge
    for (int f : list) {
        const PolyFace& F = pm.faces[f];
        for (int i = 0; i < F.Size(); ++i) edgeFaces[Key(F.verts[i], F.verts[(i + 1) % F.Size()])].push_back(f);
    }
    for (const auto& ef : edgeFaces)
        for (std::size_t k = 1; k < ef.second.size(); ++k) parent[root(slot[ef.second[k]])] = root(slot[ef.second[0]]);
    std::map<int, int> groupOf;   // root -> 0 / 1
    for (int i = 0; i < (int)list.size(); ++i) {
        const int r = root(i);
        if (!groupOf.count(r)) groupOf.emplace(r, (int)groupOf.size());
    }
    if (groupOf.size() != 2) return fail("Select exactly two separate groups of faces (the two groups must not share an edge).");
    // Each group's outline: its edges used by just one of its faces, in the direction its face runs them.
    EdgeList rims;
    for (int g = 0; g < 2; ++g) {
        EdgeList rim;
        for (int f : list) {
            if (groupOf[root(slot[f])] != g) continue;
            const PolyFace& F = pm.faces[f];
            for (int i = 0; i < F.Size(); ++i) {
                const int u = F.verts[i], v = F.verts[(i + 1) % F.Size()];
                int inGroup = 0;
                for (int h : edgeFaces[Key(u, v)]) if (groupOf[root(slot[h])] == g) ++inGroup;
                if (inGroup == 1) rim.push_back({u, v});
            }
        }
        const std::vector<EdgeChain> chains = OrderChains(rim);
        if (chains.size() != 1 || !chains[0].closed)
            return fail("Each group of faces needs one outline (a group with a hole in it, or faces joined only at a corner, can't be bridged).");
        rims.insert(rims.end(), rim.begin(), rim.end());
    }
    // Delete the faces, then bridge the two holes they leave. Any refusal puts everything back.
    const PolyMesh keep = pm;
    for (auto it = sel.rbegin(); it != sel.rend(); ++it) pm.faces.erase(pm.faces.begin() + *it);
    const int made = BridgeEdgeLoops(pm, rims, error);
    if (made <= 0) { pm = keep; return 0; }
    return made;
}

// ---------------------------------------------------------------------------
int SplitEdge(PolyMesh& pm, int a, int b, float t) {
    if (!std::isfinite(t)) return -1;
    t = std::clamp(t, 0.0f, 1.0f);                      // outside 0..1 the new vertex would leave the edge
    bool any = false;
    for (const PolyFace& f : pm.faces) if (Runs(f, a, b) || Runs(f, b, a)) any = true;
    if (!any) return -1;
    const int nv = (int)pm.verts.size();
    pm.verts.push_back(Lerp3(pm.verts[a], pm.verts[b], t));
    if (!pm.vertColors.empty()) {                       // the new vertex blends its two neighbours' colours
        pm.vertColors.resize(nv, Color{1, 1, 1, 1});
        const Color ca = a < (int)pm.vertColors.size() ? pm.vertColors[a] : Color{1, 1, 1, 1};
        const Color cb = b < (int)pm.vertColors.size() ? pm.vertColors[b] : Color{1, 1, 1, 1};
        pm.vertColors.push_back(Color{ca.r + (cb.r - ca.r) * t, ca.g + (cb.g - ca.g) * t, ca.b + (cb.b - ca.b) * t, ca.a + (cb.a - ca.a) * t});
    }
    if (pm.IsSeam(a, b)) { pm.SetSeam(a, b, false); pm.SetSeam(a, nv, true); pm.SetSeam(nv, b, true); }
    for (PolyFace& f : pm.faces) {
        const bool ab = Runs(f, a, b), ba = Runs(f, b, a);
        if (!ab && !ba) continue;
        const int at = CornerIn(f, ab ? a : b);
        if (HasUV(f)) {
            const Vec2 uv = Lerp2(UVOf(f, a), UVOf(f, b), t);
            f.uvs.insert(f.uvs.begin() + at + 1, uv);
        }
        f.verts.insert(f.verts.begin() + at + 1, nv);
    }
    return nv;
}

int SplitFace(PolyMesh& pm, int f, int u, int v) {
    if (f < 0 || f >= (int)pm.faces.size()) return -1;
    const PolyFace F = pm.faces[f];
    const int i = CornerIn(F, u), j = CornerIn(F, v), n = F.Size();
    if (i < 0 || j < 0 || i == j || (i + 1) % n == j || (j + 1) % n == i) return -1;
    const bool uv = HasUV(F);
    auto part = [&](int from, int to) {
        PolyFace P;
        P.material = F.material; P.hasColor = F.hasColor; P.color = F.color; P.part = F.part;
        for (int k = from;; k = (k + 1) % n) {
            P.verts.push_back(F.verts[k]);
            if (uv) P.uvs.push_back(F.uvs[k]);
            if (k == to) break;
        }
        return P;
    };
    pm.faces[f] = part(i, j);
    pm.faces.push_back(part(j, i));
    return (int)pm.faces.size() - 1;
}

EdgeList KnifeCut(PolyMesh& pm, const std::vector<KnifePoint>& points, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return EdgeList{}; };
    if (points.size() < 2) return fail("The knife needs at least two points.");
    PolyMesh work = pm;
    // Turn every point into a vertex (splitting the edge it's on).
    std::vector<int> vs;
    for (const KnifePoint& p : points) {
        if (p.a < 0 || p.a >= (int)work.verts.size()) return fail("A knife point is off the mesh.");
        if (p.b < 0 || p.t <= 1e-4f) { vs.push_back(p.a); continue; }
        if (p.b >= (int)work.verts.size()) return fail("A knife point is off the mesh.");
        if (p.t >= 1.0f - 1e-4f) { vs.push_back(p.b); continue; }
        const Vec3 A = pm.verts[p.a], B = pm.verts[p.b];
        const Vec3 P = Lerp3(A, B, p.t);
        // The edge may already have been cut by an earlier point: walk the pieces from a to b.
        int cur = p.a, made = -1;
        for (int guard = 0; guard < 1000 && made < 0; ++guard) {
            PolyTopology T(work);
            if (T.IsEdge(cur, p.b)) {
                const Vec3 C = work.verts[cur], D = work.verts[p.b];
                const float len = (D - C).Magnitude();
                made = SplitEdge(work, cur, p.b, len > 1e-9f ? (P - C).Magnitude() / len : 0.5f);
                break;
            }
            int step = -1;
            for (int nb : T.Neighbours(cur)) {
                const Vec3 Q = work.verts[nb];
                const Vec3 ab = B - A;
                const float L2 = ab.SqrMagnitude();
                const float s = L2 > 0 ? Vec3::Dot(Q - A, ab) / L2 : 0;
                const Vec3 onLine = A + ab * s;
                if ((Q - onLine).SqrMagnitude() > 1e-10f * std::max(1.0f, L2)) continue;
                const float sc = L2 > 0 ? Vec3::Dot(work.verts[cur] - A, ab) / L2 : 0;
                if (s <= sc + 1e-6f || s > 1.0f) continue;
                if (s >= p.t) {   // P lies between cur and nb
                    const float len = (Q - work.verts[cur]).Magnitude();
                    made = SplitEdge(work, cur, nb, len > 1e-9f ? (P - work.verts[cur]).Magnitude() / len : 0.5f);
                } else step = nb;
                break;
            }
            if (made >= 0) break;
            if (step < 0) return fail("A knife point's edge was lost.");
            cur = step;
        }
        if (made < 0) return fail("A knife point's edge was lost.");
        vs.push_back(made);
    }
    EdgeList cut;
    for (std::size_t k = 0; k + 1 < vs.size(); ++k) {
        const int u = vs[k], v = vs[k + 1];
        if (u == v) continue;
        PolyTopology T(work);
        if (T.IsEdge(u, v)) { cut.push_back({u, v}); continue; }
        int face = -1;
        for (int f = 0; f < (int)work.faces.size() && face < 0; ++f)
            if (CornerIn(work.faces[f], u) >= 0 && CornerIn(work.faces[f], v) >= 0) face = f;
        if (face < 0) return fail("Knife points " + std::to_string(k + 1) + " and " + std::to_string(k + 2) + " aren't on the same face.");
        if (SplitFace(work, face, u, v) < 0) return fail("Couldn't split a face for the knife.");
        cut.push_back({u, v});
    }
    pm = std::move(work);
    return cut;
}

// ---------------------------------------------------------------------------
int BevelEdges(PolyMesh& pm, const EdgeList& edgesIn, float width, std::string* error, int segments, float profile) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return 0; };
    if (!(width > 0) || !std::isfinite(width)) return fail("Bevel width must be a number more than 0.");
    segments = std::clamp(segments, 1, 64);
    profile = std::clamp(profile, 0.0f, 1.0f);
    PolyTopology T(pm);
    std::set<std::pair<int, int>> sel;
    for (const auto& e : edgesIn) {
        if (!T.IsEdge(e.first, e.second)) continue;
        if (T.FacesOf(e.first, e.second).size() != 2) return fail("Bevel needs edges with a face on both sides (not on an open border).");
        sel.insert(Key(e.first, e.second));
    }
    if (sel.empty()) return fail("Select edges to bevel.");
    // The ring of faces round a vertex: spokes s[i] and faces f[i] between s[i] and s[i+1].
    struct Fan { std::vector<int> spokes, faces; };
    std::map<int, Fan> fans;
    for (const auto& e : sel) for (int v : {e.first, e.second}) {
        if (fans.count(v)) continue;
        Fan fan;
        int f0 = -1;
        for (int f = 0; f < (int)pm.faces.size() && f0 < 0; ++f) if (CornerIn(pm.faces[f], v) >= 0) f0 = f;
        int f = f0, p = Prev(pm.faces[f0], v);
        for (int guard = 0; guard < 256; ++guard) {
            fan.spokes.push_back(p);
            fan.faces.push_back(f);
            const int n = Next(pm.faces[f], v);
            int g = -1;
            for (int h : T.FacesOf(v, n)) if (h != f && Runs(pm.faces[h], n, v)) g = h;
            if (g < 0) return fail("Bevel needs vertices with faces all the way round them (no open borders or holes).");
            if (g == f0) break;
            f = g; p = n;
        }
        if ((int)fan.spokes.size() != (int)T.Neighbours(v).size())
            return fail("Bevel needs vertices with faces all the way round them (no open borders or holes).");
        fans[v] = fan;
    }
    auto dir = [&](int v, int u) { return (pm.verts[u] - pm.verts[v]).Normalized(); };
    auto sinBetween = [&](const Vec3& x, const Vec3& y) { return Vec3::Cross(x, y).Magnitude(); };
    // What each (vertex, face) corner turns into, and each vertex's corner patch.
    std::map<std::pair<int, int>, std::vector<int>> rep;
    std::map<std::pair<int, int>, std::vector<Vec2>> repUV;
    std::map<int, std::vector<int>> patch;
    std::map<int, bool> endWithMiddle;   // a chain end with 3+ plain edges: the original vertex stays in the bevel face
    std::vector<Vec3>& V = pm.verts;
    for (auto& kv : fans) {
        const int v = kv.first;
        const Fan& fan = kv.second;
        const int d = (int)fan.spokes.size();
        std::vector<int> K;
        for (int i = 0; i < d; ++i) if (sel.count(Key(v, fan.spokes[i]))) K.push_back(i);
        const int k = (int)K.size();
        std::vector<int> patchList;
        for (int j = 0; j < k; ++j) {
            const int ka = K[j], kb = K[(j + 1) % k];
            const int m = k == 1 ? d - 1 : ((kb - ka - 1) % d + d) % d;
            const Vec3 eA = dir(v, fan.spokes[ka]), eB = dir(v, fan.spokes[kb]);
            auto onSpoke = [&](int spokeIdx, float sinv) {
                const int u = fan.spokes[spokeIdx];
                const float len = (V[u] - V[v]).Magnitude();
                const float t = std::min(width / std::max(sinv, 0.2f), 0.45f * len);
                const int id = (int)V.size();
                V.push_back(V[v] + dir(v, u) * t);
                return std::make_pair(id, len > 1e-9f ? t / len : 0.0f);
            };
            auto faceAt = [&](int q) { return fan.faces[(ka + q) % d]; };
            auto setRep = [&](int q, std::vector<int> ids, std::vector<Vec2> uvs) {
                rep[{v, faceAt(q)}] = std::move(ids); repUV[{v, faceAt(q)}] = std::move(uvs);
            };
            const auto uvF = [&](int face, int vert) { return UVOf(pm.faces[face], vert); };
            if (m == 0) {
                // Two beveled edges on one face: a point inside it, width away from both.
                const int face = faceAt(0);
                const Vec3 sum = eA + eB;
                Vec3 bis;
                float off;
                if (sum.SqrMagnitude() > 1e-8f) {
                    bis = sum.Normalized();
                    const float s = std::sqrt(std::max(0.0f, (1.0f - Vec3::Dot(eA, eB)) * 0.5f));   // sin(theta / 2)
                    off = width / std::max(s, 0.2f);
                } else {
                    bis = Vec3::Cross(pm.FaceNormal(face), eA).Normalized();
                    off = width;
                }
                const float lim = 0.45f * std::min((V[fan.spokes[ka]] - V[v]).Magnitude(), (V[fan.spokes[kb]] - V[v]).Magnitude());
                off = std::min(off, lim / std::max(Vec3::Dot(bis, eA), 0.2f));
                const int id = (int)V.size();
                V.push_back(V[v] + bis * off);
                // UV: write the offset in terms of the two edges.
                const Vec3 a = V[fan.spokes[ka]] - V[v], b = V[fan.spokes[kb]] - V[v], p = V[id] - V[v];
                const float aa = Vec3::Dot(a, a), bb = Vec3::Dot(b, b), ab = Vec3::Dot(a, b);
                const float pa = Vec3::Dot(p, a), pb = Vec3::Dot(p, b), det = aa * bb - ab * ab;
                float al = 0, be = 0;
                if (std::fabs(det) > 1e-12f) { al = (pa * bb - pb * ab) / det; be = (pb * aa - pa * ab) / det; }
                const Vec2 u0 = uvF(face, v), ua = uvF(face, fan.spokes[ka]), ub = uvF(face, fan.spokes[kb]);
                const Vec2 uv{u0.x + (ua.x - u0.x) * al + (ub.x - u0.x) * be, u0.y + (ua.y - u0.y) * al + (ub.y - u0.y) * be};
                setRep(0, {id}, {uv});
                patchList.push_back(id);
            } else if (m == 1) {
                if (k == 1) return fail("Can't bevel an edge ending at a vertex with only two edges.");
                const int sp = (ka + 1) % d;
                const auto P = onSpoke(sp, 0.5f * (sinBetween(eA, dir(v, fan.spokes[sp])) + sinBetween(eB, dir(v, fan.spokes[sp]))));
                for (int q = 0; q <= 1; ++q) {
                    const int face = faceAt(q);
                    setRep(q, {P.first}, {Lerp2(uvF(face, v), uvF(face, fan.spokes[sp]), P.second)});
                }
                patchList.push_back(P.first);
            } else {
                const int s1 = (ka + 1) % d, sm = (ka + m) % d;
                const auto A1 = onSpoke(s1, sinBetween(eA, dir(v, fan.spokes[s1])));
                const auto B1 = onSpoke(sm, sinBetween(eB, dir(v, fan.spokes[sm])));
                auto uvA = [&](int face) { return Lerp2(uvF(face, v), uvF(face, fan.spokes[s1]), A1.second); };
                auto uvB = [&](int face) { return Lerp2(uvF(face, v), uvF(face, fan.spokes[sm]), B1.second); };
                setRep(0, {A1.first}, {uvA(faceAt(0))});
                setRep(m, {B1.first}, {uvB(faceAt(m))});
                if (m == 2) {
                    setRep(1, {A1.first, B1.first}, {uvA(faceAt(1)), uvB(faceAt(1))});
                    patchList.insert(patchList.end(), {A1.first, B1.first});
                } else {
                    setRep(1, {A1.first, v}, {uvA(faceAt(1)), uvF(faceAt(1), v)});
                    setRep(m - 1, {v, B1.first}, {uvF(faceAt(m - 1), v), uvB(faceAt(m - 1))});
                    for (int q = 2; q <= m - 2; ++q) setRep(q, {v}, {uvF(faceAt(q), v)});
                    patchList.insert(patchList.end(), {A1.first, v, B1.first});
                    if (k == 1) endWithMiddle[v] = true;
                }
            }
        }
        if (k >= 2 && patchList.size() >= 3) {
            std::reverse(patchList.begin(), patchList.end());
            patch[v] = patchList;
        }
    }
    // Rebuild the faces with the new corners.
    const std::vector<PolyFace> old = pm.faces;
    for (int f = 0; f < (int)old.size(); ++f) {
        const PolyFace& F = old[f];
        const bool uv = HasUV(F);
        PolyFace N;
        N.material = F.material; N.hasColor = F.hasColor; N.color = F.color; N.part = F.part;
        for (int c = 0; c < F.Size(); ++c) {
            auto it = rep.find({F.verts[c], f});
            if (it == rep.end()) { N.verts.push_back(F.verts[c]); if (uv) N.uvs.push_back(F.uvs[c]); continue; }
            const std::vector<Vec2>& u = repUV[{F.verts[c], f}];
            for (std::size_t i = 0; i < it->second.size(); ++i) {
                N.verts.push_back(it->second[i]);
                if (uv) N.uvs.push_back(u[i]);
            }
        }
        pm.faces[f] = N;
    }
    const bool anyUV = MeshHasUV(pm);
    auto uvIn = [&](int face, int vert) { return UVOf(pm.faces[face], vert); };
    // The rounded profile across a bevel at one corner: the points between the
    // two corners a and b (made once, shared by both faces that meet there),
    // bulging toward the original vertex `around`.
    std::map<std::pair<int, int>, std::vector<int>> arcs;   // (lower, higher) -> points from lower to higher
    auto arcBetween = [&](int a, int b, int around) {
        std::vector<int> out;
        if (segments <= 1 || a == b) return out;
        const std::pair<int, int> key = Key(a, b);
        auto it = arcs.find(key);
        if (it == arcs.end()) {
            const Vec3 A = V[key.first], B = V[key.second];
            const Vec3 mid = (A + B) * 0.5f;
            const Vec3 C = mid + (V[around] - mid) * (2.0f * profile);   // profile 0.5: control at the old corner
            std::vector<int> pts;
            for (int i = 1; i < segments; ++i) {
                const float t = (float)i / (float)segments, u = 1.0f - t;
                pts.push_back((int)V.size());
                V.push_back(A * (u * u) + C * (2.0f * u * t) + B * (t * t));
            }
            it = arcs.emplace(key, pts).first;
        }
        out = it->second;
        if (a != key.first) std::reverse(out.begin(), out.end());
        return out;
    };
    std::map<std::pair<int, int>, int> arcAround;   // which original vertex each arc bulges toward
    std::vector<int> strips;                         // the faces made for the bevels (get no arcs inserted)
    // The faces for each beveled edge: one strip of `segments` quads.
    for (const auto& e : sel) {
        const int v = e.first, w = e.second;
        const Fan& fv = fans[v];
        const int d = (int)fv.spokes.size();
        int kv = -1;
        for (int i = 0; i < d; ++i) if (fv.spokes[i] == w) kv = i;
        if (kv < 0) continue;
        const int fR = fv.faces[kv], fL = fv.faces[(kv + d - 1) % d];
        const std::vector<int>& rvR = rep[{v, fR}];
        const std::vector<int>& rvL = rep[{v, fL}];
        const std::vector<int>& rwR = rep[{w, fR}];
        const std::vector<int>& rwL = rep[{w, fL}];
        if (rvR.empty() || rvL.empty() || rwR.empty() || rwL.empty()) continue;
        // The cross-section at each end, from the fR side to the fL side.
        std::vector<int> rimV{rvR.front()}, rimW{rwR.back()};
        for (int p : arcBetween(rvR.front(), rvL.back(), v)) rimV.push_back(p);
        for (int p : arcBetween(rwR.back(), rwL.front(), w)) rimW.push_back(p);
        rimV.push_back(rvL.back());
        rimW.push_back(rwL.front());
        arcAround[Key(rvR.front(), rvL.back())] = v;
        arcAround[Key(rwR.back(), rwL.front())] = w;
        const PolyFace& src = old[fR];
        const bool uvFace = anyUV;
        const Vec2 uvR = uvIn(fR, rvR.front()), uvX = uvIn(fR, rwR.back()), uvY = uvIn(fL, rwL.front()), uvL = uvIn(fL, rvL.back());
        for (int i = 0; i + 1 < (int)rimV.size() && i + 1 < (int)rimW.size(); ++i) {
            PolyFace B;
            B.material = src.material; B.hasColor = src.hasColor; B.color = src.color; B.part = src.part;
            B.verts = {rimV[i], rimW[i], rimW[i + 1], rimV[i + 1]};
            if (uvFace) {
                const float t0 = (float)i / (float)segments, t1 = (float)(i + 1) / (float)segments;
                B.uvs = {Lerp2(uvR, uvL, t0), Lerp2(uvX, uvY, t0), Lerp2(uvX, uvY, t1), Lerp2(uvR, uvL, t1)};
            }
            CleanFace(B);
            if (B.Size() >= 3) { strips.push_back((int)pm.faces.size()); pm.faces.push_back(B); }
        }
        // A chain end with three or more plain edges keeps its vertex: close the
        // gap between it and the bevel's two corners there with a cap.
        for (int end = 0; end < 2; ++end) {
            const int at = end == 0 ? v : w;
            if (!endWithMiddle.count(at)) continue;
            const int r = end == 0 ? rvR.front() : rwL.front();   // the corners as the cap runs past them
            const int l = end == 0 ? rvL.back() : rwR.back();
            PolyFace C;
            C.verts = {l, at, r};
            ApplyLook(C, LookNear(pm, {at}, (int)pm.faces.size()));
            if (anyUV) for (int vert : C.verts) { Vec2 t{0, 0}; AnyUV(pm, vert, t); C.uvs.push_back(t); }
            pm.faces.push_back(C);
        }
    }
    // Corner patches where three or more bevels meet.
    for (const auto& kv : patch) {
        PolyFace P;
        P.verts = kv.second;
        ApplyLook(P, LookNear(pm, kv.second, (int)pm.faces.size()));
        if (anyUV) for (int vert : P.verts) { Vec2 t{0, 0}; AnyUV(pm, vert, t); P.uvs.push_back(t); }
        pm.faces.push_back(P);
    }
    // Faces that run straight across a rounded bevel's end (corner patches, the
    // end faces at a chain end, caps) take its profile points too.
    if (segments > 1) {
        const std::set<int> stripSet(strips.begin(), strips.end());
        for (int f = 0; f < (int)pm.faces.size(); ++f) {
            if (stripSet.count(f)) continue;
            PolyFace& F = pm.faces[f];
            for (int c = 0; c < F.Size(); ++c) {
                const int a = F.verts[c], b = F.verts[(c + 1) % F.Size()];
                auto ar = arcAround.find(Key(a, b));
                if (ar == arcAround.end()) continue;
                const std::vector<int> pts = arcBetween(a, b, ar->second);
                if (pts.empty()) continue;
                const bool uv = HasUV(F);
                const Vec2 ua = uv ? F.uvs[c] : Vec2{0, 0}, ub = uv ? F.uvs[(c + 1) % F.Size()] : Vec2{0, 0};
                F.verts.insert(F.verts.begin() + c + 1, pts.begin(), pts.end());
                if (uv) {
                    std::vector<Vec2> t;
                    for (std::size_t i = 0; i < pts.size(); ++i) t.push_back(Lerp2(ua, ub, (float)(i + 1) / (float)(pts.size() + 1)));
                    F.uvs.insert(F.uvs.begin() + c + 1, t.begin(), t.end());
                }
                c += (int)pts.size();
            }
        }
    }
    return (int)sel.size();
}

// ---------------------------------------------------------------------------
namespace {
// Orient a loop / chain of border vertices so new faces along it run against the
// faces already there: an existing face must not already run verts[i] -> verts[i+1].
void OrientAgainstNeighbours(const PolyMesh& pm, std::vector<int>& vs) {
    for (std::size_t i = 0; i + 1 < vs.size(); ++i) {
        for (const PolyFace& f : pm.faces) {
            if (Runs(f, vs[i], vs[i + 1])) { std::reverse(vs.begin(), vs.end()); return; }
            if (Runs(f, vs[i + 1], vs[i])) return;
        }
    }
}
} // namespace

int FillFaces(PolyMesh& pm, const EdgeList& edges, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return 0; };
    PolyTopology T(pm);
    std::vector<EdgeChain> chains = OrderChains(ValidEdges(pm, edges));
    if (chains.empty()) return fail("Select the edges round a hole (or a chain of three or more vertices).");
    const bool uv = MeshHasUV(pm);
    const int facesBefore = (int)pm.faces.size();
    int made = 0;
    bool flat = false;
    for (EdgeChain& c : chains) {
        if (c.verts.size() < 3) continue;
        bool allBorder = true;
        for (std::size_t i = 0; i + 1 < c.verts.size() || (c.closed && i < c.verts.size()); ++i) {
            const int a = c.verts[i], b = c.verts[(i + 1) % c.verts.size()];
            if (T.FacesOf(a, b).size() >= 2) allBorder = false;
        }
        if (!allBorder) continue;   // filling across faces that are already there would double them up
        // A chain whose vertices lie on one straight line would make a face with no area (invisible, no normal):
        // compare the polygon's area (half the length of the sum of edge cross products) with its perimeter squared.
        Vec3 twiceArea{0, 0, 0};
        float perimeter = 0.0f;
        for (std::size_t i = 0; i < c.verts.size(); ++i) {
            const Vec3 p = pm.verts[(std::size_t)c.verts[i]], q = pm.verts[(std::size_t)c.verts[(i + 1) % c.verts.size()]];
            twiceArea += Vec3::Cross(p, q);
            perimeter += (q - p).Magnitude();
        }
        if (!(twiceArea.Magnitude() > 1e-6f * perimeter * perimeter)) { flat = true; continue; }
        OrientAgainstNeighbours(pm, c.verts);
        PolyFace f;
        f.verts = c.verts;
        ApplyLook(f, LookNear(pm, c.verts, facesBefore));
        if (uv) for (int v : f.verts) { Vec2 t{0, 0}; AnyUV(pm, v, t); f.uvs.push_back(t); }
        pm.faces.push_back(f);
        ++made;
    }
    if (!made && flat) return fail("Those vertices are in a straight line, so the face would have no area: select edges that go round a corner or a hole.");
    if (!made) return fail("Fill needs edges on an open border (the rim of a hole), not edges between two faces.");
    return made;
}

int GridFill(PolyMesh& pm, const EdgeList& edges, int span, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return 0; };
    PolyTopology T(pm);
    std::vector<EdgeChain> chains = OrderChains(ValidEdges(pm, edges));
    if (chains.size() != 1 || !chains[0].closed) return fail("Grid Fill needs one closed loop of edges round a hole.");
    std::vector<int> L = chains[0].verts;
    const int n = (int)L.size();
    if (n < 4 || n % 2) return fail("Grid Fill needs an even number of edges round the hole (it has " + std::to_string(n) + ").");
    for (int i = 0; i < n; ++i)
        if (!T.IsBoundary(L[i], L[(i + 1) % n])) return fail("Grid Fill needs the rim of a hole: every edge on the open border.");
    OrientAgainstNeighbours(pm, L);
    const int half = n / 2;
    int a = span > 0 ? span : std::max(1, (n + 2) / 4);
    a = std::clamp(a, 1, half - 1);
    const int b = half - a;
    // Start the loop at the corner that makes the four sides squarest: the vertex
    // where the rim turns most.
    int best = 0;
    float sharpest = 2.0f;
    for (int i = 0; i < n; ++i) {
        const Vec3 p = pm.verts[L[i]];
        const Vec3 d0 = (p - pm.verts[L[(i + n - 1) % n]]).Normalized(), d1 = (pm.verts[L[(i + 1) % n]] - p).Normalized();
        const float c = Vec3::Dot(d0, d1);
        if (c < sharpest) { sharpest = c; best = i; }
    }
    std::rotate(L.begin(), L.begin() + best, L.end());
    // The grid: g[i][j], i along the first side (0..a), j up the second (0..b).
    std::vector<std::vector<int>> g(a + 1, std::vector<int>(b + 1, -1));
    for (int i = 0; i <= a; ++i) { g[i][0] = L[i]; g[i][b] = L[(a + b + (a - i)) % n]; }
    for (int j = 0; j <= b; ++j) { g[a][j] = L[a + j]; g[0][j] = L[(n - j) % n]; }
    const Vec3 P00 = pm.verts[g[0][0]], P10 = pm.verts[g[a][0]], P01 = pm.verts[g[0][b]], P11 = pm.verts[g[a][b]];
    for (int i = 1; i < a; ++i)
        for (int j = 1; j < b; ++j) {
            const float u = (float)i / (float)a, v = (float)j / (float)b;
            const Vec3 P = pm.verts[g[0][j]] * (1 - u) + pm.verts[g[a][j]] * u + pm.verts[g[i][0]] * (1 - v) + pm.verts[g[i][b]] * v
                         - (P00 * ((1 - u) * (1 - v)) + P10 * (u * (1 - v)) + P01 * ((1 - u) * v) + P11 * (u * v));
            g[i][j] = (int)pm.verts.size();
            pm.verts.push_back(P);
        }
    // UVs: the rim keeps its own; inner points blend the rim the same way.
    const bool uv = MeshHasUV(pm);
    std::vector<std::vector<Vec2>> gu(a + 1, std::vector<Vec2>(b + 1, Vec2{0, 0}));
    if (uv) {
        auto rimUV = [&](int v) { Vec2 t{0, 0}; AnyUV(pm, v, t); return t; };
        for (int i = 0; i <= a; ++i) { gu[i][0] = rimUV(g[i][0]); gu[i][b] = rimUV(g[i][b]); }
        for (int j = 0; j <= b; ++j) { gu[0][j] = rimUV(g[0][j]); gu[a][j] = rimUV(g[a][j]); }
        for (int i = 1; i < a; ++i)
            for (int j = 1; j < b; ++j) {
                const float u = (float)i / (float)a, v = (float)j / (float)b;
                auto blend = [&](float Vec2::*c) {
                    return gu[0][j].*c * (1 - u) + gu[a][j].*c * u + gu[i][0].*c * (1 - v) + gu[i][b].*c * v
                         - (gu[0][0].*c * ((1 - u) * (1 - v)) + gu[a][0].*c * (u * (1 - v)) + gu[0][b].*c * ((1 - u) * v) + gu[a][b].*c * (u * v));
                };
                gu[i][j] = Vec2{blend(&Vec2::x), blend(&Vec2::y)};
            }
    }
    int made = 0;
    const Look gridLook = LookNear(pm, L, (int)pm.faces.size());
    for (int i = 0; i < a; ++i)
        for (int j = 0; j < b; ++j) {
            PolyFace f;
            ApplyLook(f, gridLook);
            f.verts = {g[i][j], g[i + 1][j], g[i + 1][j + 1], g[i][j + 1]};
            if (uv) f.uvs = {gu[i][j], gu[i + 1][j], gu[i + 1][j + 1], gu[i][j + 1]};
            pm.faces.push_back(f);
            ++made;
        }
    return made;
}

int MergeVerts(PolyMesh& pm, const std::vector<int>& verts, const Vec3& at) {
    if (verts.size() < 2 || !std::isfinite(at.x + at.y + at.z)) return 0;
    const int keep = verts[0];
    if (keep < 0 || keep >= (int)pm.verts.size()) return 0;
    std::set<int> gone(verts.begin() + 1, verts.end());
    gone.erase(keep);
    pm.verts[keep] = at;
    for (int f = (int)pm.faces.size() - 1; f >= 0; --f) {
        PolyFace& F = pm.faces[f];
        for (int& v : F.verts) if (gone.count(v)) v = keep;
        CleanFace(F);
        std::vector<int> sorted = F.verts;
        std::sort(sorted.begin(), sorted.end());
        if (F.Size() < 3 || std::unique(sorted.begin(), sorted.end()) != sorted.end()) pm.faces.erase(pm.faces.begin() + f);
    }
    return (int)gone.size();
}

std::vector<int> CompactVerts(PolyMesh& pm) {
    std::vector<char> used(pm.verts.size(), 0);
    for (const PolyFace& f : pm.faces) for (int v : f.verts) if (v >= 0 && v < (int)used.size()) used[v] = 1;
    std::vector<int> remap(pm.verts.size(), -1);
    std::vector<Vec3> kept;
    for (std::size_t i = 0; i < pm.verts.size(); ++i)
        if (used[i]) { remap[i] = (int)kept.size(); kept.push_back(pm.verts[i]); }
    pm.verts = std::move(kept);
    if (!pm.vertColors.empty()) {                       // the colours follow their vertices
        std::vector<Color> vc;
        for (std::size_t i = 0; i < used.size(); ++i) if (used[i]) vc.push_back(i < pm.vertColors.size() ? pm.vertColors[i] : Color{1, 1, 1, 1});
        pm.vertColors = std::move(vc);
    }
    for (PolyFace& f : pm.faces) for (int& v : f.verts) v = remap[v];
    std::vector<std::pair<int, int>> seams;
    for (const auto& e : pm.seams) {
        if (e.first < 0 || e.second < 0 || e.first >= (int)remap.size() || e.second >= (int)remap.size()) continue;
        const int a = remap[e.first], b = remap[e.second];
        if (a >= 0 && b >= 0 && a != b) seams.push_back(a < b ? std::make_pair(a, b) : std::make_pair(b, a));
    }
    pm.seams = std::move(seams);
    for (std::vector<EdgeCrease>* list : {&pm.creases, &pm.bevelWeights}) {
        std::vector<EdgeCrease> cr;
        for (const EdgeCrease& c : *list) {
            if (c.a < 0 || c.b < 0 || c.a >= (int)remap.size() || c.b >= (int)remap.size()) continue;
            const int a = remap[c.a], b = remap[c.b];
            if (a >= 0 && b >= 0 && a != b) cr.push_back({std::min(a, b), std::max(a, b), c.w});
        }
        *list = std::move(cr);
    }
    return remap;
}

// ---- Catmull-Clark --------------------------------------------------------------
// Written from E. Catmull and J. Clark, "Recursively generated B-spline surfaces on arbitrary topological meshes"
// (1978): face points, edge points, vertex points (F + 2R + (n - 3) P) / n; and for creases from T. DeRose, M. Kass and
// T. Truong, "Subdivision Surfaces in Character Animation" (1998): an edge of sharpness s >= 1 uses the sharp (midpoint)
// rule, 0 < s < 1 blends the two; a vertex with two creased edges uses the crease rule (1/8, 3/4, 1/8), with three or
// more it is a corner, blended by its sharpness (the average of its creased edges, at most 1); each half of a creased
// edge keeps (s_next + 3 s) / 4 - 1, where s_next is the other creased edge at that end (s itself when the end does not
// have exactly two). Edges are found with a bucket per lower vertex (no tree), so a level of a million faces is a
// fraction of a second.
namespace {
PolyMesh CatmullClarkOnce(const PolyMesh& pm) {
    const int nv = (int)pm.verts.size();
    const int nf = (int)pm.faces.size();
    std::vector<char> faceOk((std::size_t)nf, 0);
    // Corners per lower vertex: an upper bound of the edges stored under it.
    std::vector<int> bucketStart((std::size_t)nv + 1, 0);
    for (int f = 0; f < nf; ++f) {
        const auto& vs = pm.faces[(std::size_t)f].verts;
        bool ok = vs.size() >= 3;
        for (int v : vs) if (v < 0 || v >= nv) ok = false;
        if (!ok) continue;
        faceOk[(std::size_t)f] = 1;
        for (std::size_t i = 0; i < vs.size(); ++i) {
            const int a = vs[i], b = vs[(i + 1) % vs.size()];
            if (a != b) ++bucketStart[(std::size_t)std::min(a, b) + 1];
        }
    }
    for (int v = 0; v < nv; ++v) bucketStart[(std::size_t)v + 1] += bucketStart[(std::size_t)v];
    std::vector<int> bucketFill(bucketStart.begin(), bucketStart.end() - 1);
    std::vector<int> bucketEdge((std::size_t)bucketStart[(std::size_t)nv], -1);
    struct E { int a, b, f0, f1, count; };
    std::vector<E> edges;
    edges.reserve((std::size_t)bucketStart[(std::size_t)nv] / 2 + 4);
    auto findEdge = [&](int a, int b) -> int {          // -1 when a-b is not an edge
        const int lo = std::min(a, b), hi = std::max(a, b);
        if (lo < 0 || hi >= nv) return -1;
        for (int i = bucketStart[(std::size_t)lo]; i < bucketFill[(std::size_t)lo]; ++i)
            if (edges[(std::size_t)bucketEdge[(std::size_t)i]].b == hi) return bucketEdge[(std::size_t)i];
        return -1;
    };
    for (int f = 0; f < nf; ++f) {
        if (!faceOk[(std::size_t)f]) continue;
        const auto& vs = pm.faces[(std::size_t)f].verts;
        for (std::size_t i = 0; i < vs.size(); ++i) {
            const int a = vs[i], b = vs[(i + 1) % vs.size()];
            if (a == b) continue;
            int e = findEdge(a, b);
            if (e < 0) {
                e = (int)edges.size();
                edges.push_back({std::min(a, b), std::max(a, b), f, -1, 0});
                bucketEdge[(std::size_t)bucketFill[(std::size_t)std::min(a, b)]++] = e;
            } else if (edges[(std::size_t)e].count == 1) edges[(std::size_t)e].f1 = f;
            ++edges[(std::size_t)e].count;
        }
    }
    const std::size_t ne = edges.size();
    // Sharpness of each edge (0 = smooth) and seams, looked up once.
    std::vector<float> sharp;
    if (!pm.creases.empty()) {
        sharp.assign(ne, 0.0f);
        for (const EdgeCrease& c : pm.creases) {
            const int e = findEdge(c.a, c.b);
            if (e >= 0 && std::isfinite(c.w) && c.w > 0.0f) sharp[(std::size_t)e] = std::max(sharp[(std::size_t)e], c.w);
        }
    }
    auto sharpOf = [&](std::size_t e) { return sharp.empty() ? 0.0f : sharp[e]; };
    // Face points.
    std::vector<Vec3> facePt((std::size_t)nf, Vec3{0, 0, 0});
    for (int f = 0; f < nf; ++f) {
        if (!faceOk[(std::size_t)f]) continue;
        Vec3 c{0, 0, 0};
        for (int v : pm.faces[(std::size_t)f].verts) c = c + pm.verts[(std::size_t)v];
        facePt[(std::size_t)f] = c * (1.0f / (float)pm.faces[(std::size_t)f].verts.size());
    }
    // Edge points: interior = average of the ends and the two face points; else the midpoint. A creased edge is cut
    // at its middle (s >= 1) or part of the way there (s < 1).
    std::vector<Vec3> edgePt(ne);
    for (std::size_t e = 0; e < ne; ++e) {
        const E& ed = edges[e];
        const Vec3 mid = (pm.verts[(std::size_t)ed.a] + pm.verts[(std::size_t)ed.b]) * 0.5f;
        if (ed.count == 2)
            edgePt[e] = (pm.verts[(std::size_t)ed.a] + pm.verts[(std::size_t)ed.b] + facePt[(std::size_t)ed.f0] + facePt[(std::size_t)ed.f1]) * 0.25f;
        else
            edgePt[e] = mid;
        const float cw = std::clamp(sharpOf(e), 0.0f, 1.0f);
        if (cw > 0.0f) edgePt[e] = edgePt[e] + (mid - edgePt[e]) * cw;
    }
    // The edges and faces around each vertex (in edge and face order), as flat lists.
    std::vector<int> vEdgeStart((std::size_t)nv + 1, 0), vFaceStart((std::size_t)nv + 1, 0);
    for (const E& ed : edges) { ++vEdgeStart[(std::size_t)ed.a + 1]; ++vEdgeStart[(std::size_t)ed.b + 1]; }
    for (int f = 0; f < nf; ++f) if (faceOk[(std::size_t)f]) for (int v : pm.faces[(std::size_t)f].verts) ++vFaceStart[(std::size_t)v + 1];
    for (int v = 0; v < nv; ++v) { vEdgeStart[(std::size_t)v + 1] += vEdgeStart[(std::size_t)v]; vFaceStart[(std::size_t)v + 1] += vFaceStart[(std::size_t)v]; }
    std::vector<int> vEdges((std::size_t)vEdgeStart[(std::size_t)nv]), vFaces((std::size_t)vFaceStart[(std::size_t)nv]);
    std::vector<int> vEdgeFill(vEdgeStart.begin(), vEdgeStart.end() - 1), vFaceFill(vFaceStart.begin(), vFaceStart.end() - 1);
    for (std::size_t e = 0; e < ne; ++e) { vEdges[(std::size_t)vEdgeFill[(std::size_t)edges[e].a]++] = (int)e; vEdges[(std::size_t)vEdgeFill[(std::size_t)edges[e].b]++] = (int)e; }
    for (int f = 0; f < nf; ++f) {
        if (!faceOk[(std::size_t)f]) continue;
        for (int v : pm.faces[(std::size_t)f].verts) {
            int& fill = vFaceFill[(std::size_t)v];
            if (fill == vFaceStart[(std::size_t)v] || vFaces[(std::size_t)fill - 1] != f) vFaces[(std::size_t)fill++] = f;   // a face once
        }
    }
    std::vector<Vec3> vertPt(pm.verts);
    for (int v = 0; v < nv; ++v) {
        const int e0 = vEdgeStart[(std::size_t)v], e1 = vEdgeStart[(std::size_t)v + 1];
        if (e0 == e1) continue;
        int boundary = 0; bool nonManifold = false;
        Vec3 bsum{0, 0, 0};
        for (int i = e0; i < e1; ++i) {
            const E& ed = edges[(std::size_t)vEdges[(std::size_t)i]];
            if (ed.count == 1) { ++boundary; bsum = bsum + pm.verts[(std::size_t)(ed.a == v ? ed.b : ed.a)]; }
            else if (ed.count > 2) nonManifold = true;
        }
        const Vec3& P = pm.verts[(std::size_t)v];
        if (nonManifold) continue;                         // keep put
        if (boundary == 2) { vertPt[(std::size_t)v] = P * 0.75f + bsum * 0.125f; continue; }   // open border
        if (boundary != 0) continue;                       // a corner of several borders: keep
        const int f0 = vFaceStart[(std::size_t)v], f1 = vFaceFill[(std::size_t)v];
        const float n = (float)(f1 - f0);
        if (n < 3.0f) continue;
        Vec3 F{0, 0, 0}, R{0, 0, 0};
        for (int i = f0; i < f1; ++i) F = F + facePt[(std::size_t)vFaces[(std::size_t)i]];
        F = F * (1.0f / n);
        for (int i = e0; i < e1; ++i) { const E& ed = edges[(std::size_t)vEdges[(std::size_t)i]]; R = R + (pm.verts[(std::size_t)ed.a] + pm.verts[(std::size_t)ed.b]) * 0.5f; }
        R = R * (1.0f / (float)(e1 - e0));
        vertPt[(std::size_t)v] = (F + R * 2.0f + P * (n - 3.0f)) * (1.0f / n);
    }
    // Creases at vertices: two creased edges slide along the crease (1/8, 3/4, 1/8); three or more make a corner that
    // stays. Blended by the vertex's sharpness, the average of its creased edges (at most 1).
    std::vector<int> nextAt;   // per creased edge end: the other creased edge at that vertex when it has exactly two (2e = end a, 2e+1 = end b)
    if (!sharp.empty()) {
        nextAt.assign(ne * 2, -1);
        for (int v = 0; v < nv; ++v) {
            int cs[3]; float sum = 0.0f; int count = 0;
            for (int i = vEdgeStart[(std::size_t)v]; i < vEdgeStart[(std::size_t)v + 1]; ++i) {
                const int e = vEdges[(std::size_t)i];
                const float w = sharp[(std::size_t)e];
                if (w <= 0.0f) continue;
                if (count < 3) cs[count] = e;
                ++count; sum += std::min(w, 1.0f);
            }
            if (count == 2) {
                for (int k = 0; k < 2; ++k) {
                    const E& ed = edges[(std::size_t)cs[k]];
                    nextAt[(std::size_t)cs[k] * 2 + (ed.a == v ? 0 : 1)] = cs[1 - k];
                }
            }
            if (count < 2) continue;
            const Vec3& P = pm.verts[(std::size_t)v];
            Vec3 target = P;
            if (count == 2) {
                const E& x = edges[(std::size_t)cs[0]]; const E& y = edges[(std::size_t)cs[1]];
                target = P * 0.75f + (pm.verts[(std::size_t)(x.a == v ? x.b : x.a)] + pm.verts[(std::size_t)(y.a == v ? y.b : y.a)]) * 0.125f;
            }
            const float k = std::min(sum / (float)count, 1.0f);
            vertPt[(std::size_t)v] = vertPt[(std::size_t)v] + (target - vertPt[(std::size_t)v]) * k;
        }
    }
    // New mesh: original verts (moved), then edge points, then face points.
    PolyMesh out;
    out.verts = vertPt;
    out.slotColors = pm.slotColors;
    const bool vcol = !pm.vertColors.empty();
    auto vcOf = [&](int v) { return v < (int)pm.vertColors.size() ? pm.vertColors[(std::size_t)v] : Color{1, 1, 1, 1}; };
    if (vcol) { out.vertColors.assign(out.verts.size(), Color{1, 1, 1, 1}); for (int v = 0; v < nv; ++v) out.vertColors[(std::size_t)v] = vcOf(v); }
    const int edgeBase = (int)out.verts.size();
    out.verts.insert(out.verts.end(), edgePt.begin(), edgePt.end());
    if (!sharp.empty()) {                                // each level uses up one unit of sharpness (DeRose's rule per half)
        for (std::size_t e = 0; e < ne; ++e) {
            const float s = sharp[e];
            if (s <= 0.0f) continue;
            const int ep = edgeBase + (int)e;
            for (int end = 0; end < 2; ++end) {
                const int nb = nextAt[e * 2 + (std::size_t)end];
                const float sn = nb >= 0 ? sharp[(std::size_t)nb] : s;
                const float child = (sn + 3.0f * s) * 0.25f - 1.0f;
                const int v = end == 0 ? edges[e].a : edges[e].b;
                if (child > 0.0f) out.creases.push_back({std::min(v, ep), std::max(v, ep), std::min(child, 10.0f)});
            }
        }
    }
    if (!pm.seams.empty()) {                             // a seam goes on along both halves of its edge
        for (const auto& s : pm.seams) {
            const int e = findEdge(s.first, s.second);
            if (e < 0) continue;
            const int ep = edgeBase + e;
            out.seams.push_back({std::min(edges[(std::size_t)e].a, ep), std::max(edges[(std::size_t)e].a, ep)});
            out.seams.push_back({std::min(edges[(std::size_t)e].b, ep), std::max(edges[(std::size_t)e].b, ep)});
        }
    }
    if (vcol) for (const auto& ed : edges) {            // an edge point is halfway between its ends' colours
        const Color a = vcOf(ed.a), b = vcOf(ed.b);
        out.vertColors.push_back(Color{(a.r + b.r) * 0.5f, (a.g + b.g) * 0.5f, (a.b + b.b) * 0.5f, (a.a + b.a) * 0.5f});
    }
    std::vector<int> faceIdx((std::size_t)nf, -1);
    for (int f = 0; f < nf; ++f) {
        if (!faceOk[(std::size_t)f]) continue;
        faceIdx[(std::size_t)f] = (int)out.verts.size();
        out.verts.push_back(facePt[(std::size_t)f]);
        if (vcol) {                                      // a face point takes the average colour of its corners
            float r = 0, g = 0, b = 0, a = 0;
            for (int v : pm.faces[(std::size_t)f].verts) { const Color c = vcOf(v); r += c.r; g += c.g; b += c.b; a += c.a; }
            const float k = 1.0f / (float)pm.faces[(std::size_t)f].verts.size();
            out.vertColors.push_back(Color{r * k, g * k, b * k, a * k});
        }
    }
    std::size_t corners = 0;
    for (int f = 0; f < nf; ++f) if (faceOk[(std::size_t)f]) corners += pm.faces[(std::size_t)f].verts.size();
    out.faces.reserve(corners);
    for (int f = 0; f < nf; ++f) {
        const PolyFace& src = pm.faces[(std::size_t)f];
        if (!faceOk[(std::size_t)f]) continue;
        const int k = src.Size();
        const bool uv = (int)src.uvs.size() == k;
        Vec2 uvc{0, 0};
        if (uv) { for (const Vec2& t : src.uvs) { uvc.x += t.x; uvc.y += t.y; } uvc.x /= (float)k; uvc.y /= (float)k; }
        for (int i = 0; i < k; ++i) {
            const int prev = (i + k - 1) % k, next = (i + 1) % k;
            const int enE = findEdge(src.verts[(std::size_t)i], src.verts[(std::size_t)next]);
            const int epE = findEdge(src.verts[(std::size_t)prev], src.verts[(std::size_t)i]);
            if (enE < 0 || epE < 0) continue;
            PolyFace q;
            q.verts = {src.verts[(std::size_t)i], edgeBase + enE, faceIdx[(std::size_t)f], edgeBase + epE};
            if (uv) {
                const Vec2& a = src.uvs[(std::size_t)i]; const Vec2& b = src.uvs[(std::size_t)next]; const Vec2& c = src.uvs[(std::size_t)prev];
                q.uvs = {a, Vec2{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}, uvc, Vec2{(a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f}};
            }
            q.material = src.material; q.hasColor = src.hasColor; q.color = src.color; q.part = src.part;
            out.faces.push_back(std::move(q));
        }
    }
    return out;
}
} // namespace

bool CatmullClarkFits(const PolyMesh& pm, int levels, long long* resultFaces, long long maxTriangles) {
    // The first round makes one four-sided face per CORNER (a face with n sides becomes n of them); every
    // later round makes 4 from each. A four-sided face is 2 triangles, and the budget is in triangles.
    // Stop counting once over the budget so a huge level number cannot overflow the sum.
    maxTriangles = std::clamp<long long>(maxTriangles, 0, Mesh::kMaxDetailTriangles);
    auto over = [&](long long faces) { return faces < 0 || faces * 2 > maxTriangles; };
    long long faces = (long long)pm.faces.size();
    if (levels <= 0) { if (resultFaces) *resultFaces = faces; return true; }   // nothing is made
    faces = 0;
    for (const PolyFace& f : pm.faces) faces += (long long)f.verts.size();
    for (int i = 1; i < levels && !over(faces); ++i) faces *= 4;
    if (resultFaces) *resultFaces = faces;
    return !over(faces);
}

PolyMesh CatmullClark(const PolyMesh& pm, int levels, long long maxTriangles) {
    if (!CatmullClarkFits(pm, levels, nullptr, maxTriangles)) return pm;   // refused: the mesh comes back as it was
    if (levels <= 0) return pm;
    PolyMesh cur = CatmullClarkOnce(pm);
    for (int i = 1; i < levels; ++i) cur = CatmullClarkOnce(cur);
    return cur;
}

// ---------------------------------------------------------------------------
int SpinEdges(PolyMesh& pm, const EdgeList& edges, const Vec3& center, const Vec3& axis, float angleDegrees,
              int steps, std::string* error, bool merge) {
    auto fail = [&](const char* why) { if (error) *error = why; return 0; };
    if (edges.empty()) return fail("Select some edges to spin first.");
    if (!(axis.SqrMagnitude() > 1e-12f) || !std::isfinite(axis.x + axis.y + axis.z)) return fail("The spin axis has no direction.");
    if (!std::isfinite(angleDegrees) || std::fabs(angleDegrees) < 1e-3f) return fail("The angle is zero.");
    if (!std::isfinite(center.x + center.y + center.z)) return fail("The spin centre is not a number.");
    steps = std::clamp(steps, 1, 512);
    const int nv = (int)pm.verts.size();
    std::vector<int> used;                            // the vertices the edges touch, in order
    std::map<int, int> slot;
    for (const auto& e : edges) {
        if (e.first < 0 || e.second < 0 || e.first >= nv || e.second >= nv || e.first == e.second) continue;
        for (int v : {e.first, e.second}) if (!slot.count(v)) { slot[v] = (int)used.size(); used.push_back(v); }
    }
    if (used.empty()) return fail("None of the selected edges exist.");
    const bool full = std::fabs(angleDegrees) >= 359.999f;
    const int rings = full ? steps : steps + 1;       // ring 0 is the original vertices
    const Vec3 ax = axis.Normalized();
    const float stepRad = (full ? (angleDegrees < 0 ? -6.28318530718f : 6.28318530718f) : angleDegrees * 0.01745329252f) / (float)steps;
    // ring[r][k]: vertex index of used[k] at step r. A vertex on the axis does not move: it is kept as one vertex.
    std::vector<std::vector<int>> ring((std::size_t)rings, std::vector<int>(used.size(), -1));
    for (std::size_t k = 0; k < used.size(); ++k) ring[0][k] = used[k];
    for (int r = 1; r < rings; ++r) {
        const Quat q = Quat::AngleAxis(stepRad * (float)r * 57.29577951f, ax);
        for (std::size_t k = 0; k < used.size(); ++k) {
            const Vec3 rel = pm.verts[used[k]] - center;
            const Vec3 along = ax * Vec3::Dot(rel, ax);
            const bool onAxis = (rel - along).SqrMagnitude() < 1e-10f;
            if (merge && onAxis) { ring[r][k] = used[k]; continue; }
            ring[r][k] = (int)pm.verts.size();
            pm.verts.push_back(center + along + q * (rel - along));
        }
    }
    int made = 0;
    const int spinFaces = (int)pm.faces.size();
    for (const auto& e : edges) {
        auto ia = slot.find(e.first), ib = slot.find(e.second);
        if (ia == slot.end() || ib == slot.end()) continue;
        const Look spinLook = LookNear(pm, {e.first, e.second}, spinFaces);
        for (int r = 0; r < steps; ++r) {
            const int r2 = (r + 1) % rings;
            const int a0 = ring[r][ia->second], b0 = ring[r][ib->second];
            const int a1 = ring[r2][ia->second], b1 = ring[r2][ib->second];
            PolyFace f;
            ApplyLook(f, spinLook);
            for (int v : {a0, a1, b1, b0}) if (f.verts.empty() || f.verts.back() != v) f.verts.push_back(v);
            if (f.verts.size() > 1 && f.verts.front() == f.verts.back()) f.verts.pop_back();
            if (f.verts.size() < 3) continue;           // collapsed onto the axis
            pm.faces.push_back(f);
            ++made;
        }
    }
    if (made == 0) return fail("The spin made no faces (the edges lie on the axis).");
    return made;
}

// ---------------------------------------------------------------------------
int ExtrudeAlongPath(PolyMesh& pm, const std::vector<int>& faces, const std::vector<Vec3>& path, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return 0; };
    if (path.size() < 2) return fail("The path needs at least two points.");
    for (const Vec3& q : path) if (!std::isfinite(q.x + q.y + q.z)) return fail("A point of the path is not a number.");
    std::vector<int> sel;
    for (int f : faces) if (f >= 0 && f < (int)pm.faces.size() && std::find(sel.begin(), sel.end(), f) == sel.end()) sel.push_back(f);
    if (sel.empty()) return fail("Select some faces to extrude first.");
    // Directed edges of the selection that have no partner inside it are the walls.
    std::set<std::pair<int, int>> directed;
    std::vector<int> used;
    std::map<int, int> slot;
    Vec3 centre{0, 0, 0};
    for (int f : sel) {
        const PolyFace& F = pm.faces[f];
        for (int k = 0; k < F.Size(); ++k) {
            const int a = F.verts[k], b = F.verts[(k + 1) % F.Size()];
            directed.insert({a, b});
            if (!slot.count(a)) { slot[a] = (int)used.size(); used.push_back(a); centre += pm.verts[a]; }
        }
    }
    centre = centre * (1.0f / (float)used.size());
    // Step transforms: the path's first segment is the starting direction; each later segment
    // turns the face by the smallest rotation from the previous direction (parallel transport).
    std::vector<Vec3> dir;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        Vec3 d = path[i + 1] - path[i];
        dir.push_back(d.SqrMagnitude() < 1e-12f ? (dir.empty() ? Vec3{0, 1, 0} : dir.back()) : d.Normalized());
    }
    Vec3 nsum{0, 0, 0};
    for (int f : sel) nsum += pm.FaceNormal(f);
    const bool againstNormal = Vec3::Dot(nsum, dir[0]) < 0.0f;   // pushing into the face: walls must turn round
    const int K = (int)path.size() - 1;                 // number of new rings
    std::vector<std::vector<int>> ring((std::size_t)K + 1, std::vector<int>(used.size(), -1));
    for (std::size_t k = 0; k < used.size(); ++k) ring[0][k] = used[k];
    Quat acc = Quat::Identity;
    Vec3 prev = dir[0];
    for (int r = 1; r <= K; ++r) {
        // The ring at path point r turns by the average of the segments around it (a mitre).
        Vec3 d = dir[r - 1];
        if (r < K) { Vec3 m = dir[r - 1] + dir[r]; if (m.SqrMagnitude() > 1e-9f) d = m.Normalized(); }
        acc = Quat::FromToRotation(dir[0], d);
        (void)prev;
        for (std::size_t k = 0; k < used.size(); ++k) {
            const Vec3 rel = pm.verts[used[k]] - centre;
            ring[r][k] = (int)pm.verts.size();
            pm.verts.push_back(centre + (path[r] - path[0]) + acc * rel);
        }
    }
    int made = 0;
    for (int f : sel) {
        const PolyFace F = pm.faces[f];
        for (int k = 0; k < F.Size(); ++k) {
            const int a = F.verts[k], b = F.verts[(k + 1) % F.Size()];
            if (directed.count({b, a})) continue;       // shared with another selected face: no wall
            for (int r = 0; r < K; ++r) {
                PolyFace w;
                w.verts = {ring[r][slot[a]], ring[r][slot[b]], ring[r + 1][slot[b]], ring[r + 1][slot[a]]};
                if (againstNormal) std::reverse(w.verts.begin(), w.verts.end());
                w.material = F.material; w.hasColor = F.hasColor; w.color = F.color; w.part = F.part;
                pm.faces.push_back(w);
                ++made;
            }
        }
    }
    // The selected faces become the end caps.
    for (int f : sel) {
        PolyFace& F = pm.faces[f];
        for (int& v : F.verts) v = ring[K][slot[v]];
        F.uvs.clear();                                  // stretched caps keep no stale UVs
    }
    return made + (int)sel.size();
}

// ---- Selection helpers -------------------------------------------------------------
namespace {
// Vertex -> (neighbour, edge length) for every edge of a valid face.
std::vector<std::vector<std::pair<int, float>>> EdgeGraph(const PolyMesh& pm) {
    const int nv = (int)pm.verts.size();
    std::vector<std::vector<std::pair<int, float>>> g((std::size_t)nv);
    std::set<std::pair<int, int>> seen;
    for (const PolyFace& f : pm.faces) {
        const int n = f.Size();
        for (int i = 0; i < n; ++i) {
            const int a = f.verts[(std::size_t)i], b = f.verts[(std::size_t)((i + 1) % n)];
            if (a < 0 || b < 0 || a >= nv || b >= nv || a == b || !seen.insert(Key(a, b)).second) continue;
            float d = (pm.verts[(std::size_t)a] - pm.verts[(std::size_t)b]).Magnitude();
            if (!std::isfinite(d)) d = 1e30f;
            g[(std::size_t)a].push_back({b, d});
            g[(std::size_t)b].push_back({a, d});
        }
    }
    return g;
}
bool FaceOk(const PolyMesh& pm, int f) {
    if (f < 0 || f >= (int)pm.faces.size() || pm.faces[(std::size_t)f].Size() < 3) return false;
    for (int v : pm.faces[(std::size_t)f].verts) if (v < 0 || v >= (int)pm.verts.size()) return false;
    return true;
}
// Face -> faces sharing an edge with it (valid faces only).
std::vector<std::vector<int>> FaceGraph(const PolyMesh& pm) {
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        if (!FaceOk(pm, f)) continue;
        const PolyFace& F = pm.faces[(std::size_t)f];
        for (int i = 0; i < F.Size(); ++i) {
            const int a = F.verts[(std::size_t)i], b = F.verts[(std::size_t)((i + 1) % F.Size())];
            if (a != b) byEdge[Key(a, b)].push_back(f);
        }
    }
    std::vector<std::vector<int>> g(pm.faces.size());
    for (const auto& e : byEdge)
        for (int x : e.second) for (int y : e.second)
            if (x != y && std::find(g[(std::size_t)x].begin(), g[(std::size_t)x].end(), y) == g[(std::size_t)x].end()) g[(std::size_t)x].push_back(y);
    return g;
}
// Dijkstra on an adjacency list with weights; returns the node path from s to t, or empty.
std::vector<int> Dijkstra(const std::vector<std::vector<std::pair<int, float>>>& g, int s, int t) {
    const int n = (int)g.size();
    std::vector<double> dist((std::size_t)n, 1e300);
    std::vector<int> prev((std::size_t)n, -1);
    using Item = std::pair<double, int>;
    std::vector<Item> heap;   // min-heap through std::greater
    dist[(std::size_t)s] = 0.0;
    heap.push_back({0.0, s});
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end(), std::greater<Item>());
        const Item cur = heap.back(); heap.pop_back();
        if (cur.first > dist[(std::size_t)cur.second]) continue;
        if (cur.second == t) break;
        for (const auto& e : g[(std::size_t)cur.second]) {
            const double nd = cur.first + (double)e.second;
            if (nd < dist[(std::size_t)e.first]) {
                dist[(std::size_t)e.first] = nd; prev[(std::size_t)e.first] = cur.second;
                heap.push_back({nd, e.first}); std::push_heap(heap.begin(), heap.end(), std::greater<Item>());
            }
        }
    }
    if (s != t && prev[(std::size_t)t] < 0) return {};
    std::vector<int> path;
    for (int v = t; v != -1; v = (v == s ? -1 : prev[(std::size_t)v])) path.push_back(v);
    std::reverse(path.begin(), path.end());
    return path;
}
// Keep the selected nodes an even number of steps from the first of each connected part.
std::vector<int> Checker(const std::vector<std::vector<int>>& g, const std::vector<int>& sel, int n) {
    std::vector<char> in((std::size_t)n, 0);
    std::vector<int> list;
    for (int x : sel) if (x >= 0 && x < n && !in[(std::size_t)x]) { in[(std::size_t)x] = 1; list.push_back(x); }
    std::vector<int> depth((std::size_t)n, -1);
    for (int seed : list) {
        if (depth[(std::size_t)seed] >= 0) continue;
        std::vector<int> queue{seed};
        depth[(std::size_t)seed] = 0;
        for (std::size_t q = 0; q < queue.size(); ++q) {
            const int x = queue[q];
            for (int y : g[(std::size_t)x])
                if (in[(std::size_t)y] && depth[(std::size_t)y] < 0) { depth[(std::size_t)y] = depth[(std::size_t)x] + 1; queue.push_back(y); }
        }
    }
    std::vector<int> out;
    for (int x : list) if (depth[(std::size_t)x] % 2 == 0) out.push_back(x);
    return out;
}
} // namespace

std::vector<int> ShortestVertPath(const PolyMesh& pm, int from, int to) {
    const auto g = EdgeGraph(pm);
    const int nv = (int)g.size();
    if (from < 0 || to < 0 || from >= nv || to >= nv || g[(std::size_t)from].empty() || g[(std::size_t)to].empty()) return {};
    return Dijkstra(g, from, to);
}

std::vector<int> ShortestFacePath(const PolyMesh& pm, int from, int to) {
    if (!FaceOk(pm, from) || !FaceOk(pm, to)) return {};
    const auto adj = FaceGraph(pm);
    std::vector<Vec3> centre(pm.faces.size(), Vec3{0, 0, 0});
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        if (!FaceOk(pm, f)) continue;
        Vec3 c{0, 0, 0};
        for (int v : pm.faces[(std::size_t)f].verts) c += pm.verts[(std::size_t)v];
        centre[(std::size_t)f] = c * (1.0f / (float)pm.faces[(std::size_t)f].Size());
    }
    std::vector<std::vector<std::pair<int, float>>> g(pm.faces.size());
    for (std::size_t f = 0; f < adj.size(); ++f)
        for (int h : adj[f]) {
            float d = (centre[f] - centre[(std::size_t)h]).Magnitude();
            if (!std::isfinite(d)) d = 1e30f;
            g[f].push_back({h, d});
        }
    return Dijkstra(g, from, to);
}

std::vector<int> CheckerVerts(const PolyMesh& pm, const std::vector<int>& verts) {
    const auto eg = EdgeGraph(pm);
    std::vector<std::vector<int>> g(eg.size());
    for (std::size_t v = 0; v < eg.size(); ++v) for (const auto& e : eg[v]) g[v].push_back(e.first);
    return Checker(g, verts, (int)pm.verts.size());
}

std::vector<int> CheckerFaces(const PolyMesh& pm, const std::vector<int>& faces) {
    std::vector<int> ok;
    for (int f : faces) if (FaceOk(pm, f)) ok.push_back(f);
    return Checker(FaceGraph(pm), ok, (int)pm.faces.size());
}

EdgeList RegionOutline(const PolyMesh& pm, const std::vector<int>& faces) {
    std::set<int> sel;
    for (int f : faces) if (FaceOk(pm, f)) sel.insert(f);
    std::map<std::pair<int, int>, int> uses;
    for (int f : sel) {
        const PolyFace& F = pm.faces[(std::size_t)f];
        for (int i = 0; i < F.Size(); ++i) {
            const int a = F.verts[(std::size_t)i], b = F.verts[(std::size_t)((i + 1) % F.Size())];
            if (a != b) ++uses[Key(a, b)];
        }
    }
    EdgeList out;
    for (int f : sel) {
        const PolyFace& F = pm.faces[(std::size_t)f];
        for (int i = 0; i < F.Size(); ++i) {
            const int a = F.verts[(std::size_t)i], b = F.verts[(std::size_t)((i + 1) % F.Size())];
            if (a != b && uses[Key(a, b)] == 1) out.push_back({a, b});
        }
    }
    return out;
}

EdgeList ProblemEdges(const PolyMesh& pm, bool borders, bool nonManifold) {
    EdgeList out;
    for (const PolyMesh::Edge& e : pm.Edges()) {
        if (e.a < 0 || e.b < 0 || e.a >= (int)pm.verts.size() || e.b >= (int)pm.verts.size()) continue;
        if ((borders && e.faceCount == 1) || (nonManifold && e.faceCount >= 3)) out.push_back({e.a, e.b});
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace okay::modeling
