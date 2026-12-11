// Deform.cpp: shape-keeping deform (Deform.hpp): the lattice through the Lattice modifier, the cage by mean value
// coordinates (Ju, Schaefer and Warren 2005), and the handle move by as-rigid-as-possible surface modeling (Sorkine and
// Alexa 2007). Our own code from those papers.
#include "okay/Modeling/Deform.hpp"
#include "okay/Math/SparseSolve.hpp"
#include "okay/Modeling/Modifiers.hpp"
#include "okay/Modeling/PositionKey.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace okay::modeling {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct D3 {
    double x = 0, y = 0, z = 0;
    D3() = default;
    D3(double a, double b, double c) : x(a), y(b), z(c) {}
    explicit D3(const Vec3& v) : x(v.x), y(v.y), z(v.z) {}
    D3 operator+(const D3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(const D3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
    double Dot(const D3& o) const { return x * o.x + y * o.y + z * o.z; }
    D3 Cross(const D3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    double Len() const { return std::sqrt(Dot(*this)); }
    double& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};

// Points at one place are one: the welded places of a mesh and each vertex's place.
struct Places {
    std::vector<D3> at;
    std::vector<int> of;   // mesh vertex -> place
};
Places Weld(const Mesh& m) {
    Places p;
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const Vec3 s = hi - lo;
    const double size = std::max({(double)s.x, (double)s.y, (double)s.z, 1e-9});
    std::unordered_map<PositionKey, int, PositionKeyHash> seen;
    p.of.resize(m.vertices.size());
    for (std::size_t v = 0; v < m.vertices.size(); ++v) {
        const auto it = seen.emplace(KeyOfPosition(m.vertices[v], 1e6 / size), (int)p.at.size());
        if (it.second) p.at.push_back(D3(m.vertices[v]));
        p.of[v] = it.first->second;
    }
    return p;
}

// Eigen pairs of a symmetric 3x3 matrix by Jacobi rotations (values in `w`, vectors as the columns of V), largest first.
void Eigen3(double A[3][3], double w[3], double V[3][3]) {
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) V[i][j] = i == j ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 32; ++sweep) {
        const double off = A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::fabs(A[p][q]) < 1e-300) continue;
                const double theta = (A[q][q] - A[p][p]) / (2.0 * A[p][q]);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) {   // A = J^T A J
                    const double akp = A[k][p], akq = A[k][q];
                    A[k][p] = c * akp - s * akq; A[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = A[p][k], aqk = A[q][k];
                    A[p][k] = c * apk - s * aqk; A[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq; V[k][q] = s * vkp + c * vkq;
                }
            }
    }
    for (int i = 0; i < 3; ++i) w[i] = A[i][i];
    for (int i = 0; i < 2; ++i)   // sort largest first
        for (int j = i + 1; j < 3; ++j)
            if (w[j] > w[i]) { std::swap(w[i], w[j]); for (int k = 0; k < 3; ++k) std::swap(V[k][i], V[k][j]); }
}

// The rotation R closest to taking the edge fan's rest directions onto its current ones: from the covariance
// S = sum w e e'^T = U Sigma V^T, R = V U^T with the sign of its smallest direction fixed so R is a turn, not a mirror.
void BestRotation(const double S[3][3], double R[3][3]) {
    double StS[3][3];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { StS[i][j] = 0; for (int k = 0; k < 3; ++k) StS[i][j] += S[k][i] * S[k][j]; }
    double lam[3], V[3][3];
    Eigen3(StS, lam, V);
    D3 v[3], u[3];
    for (int c = 0; c < 3; ++c) v[c] = D3(V[0][c], V[1][c], V[2][c]);
    const double big = std::max(lam[0], 1e-300);
    for (int c = 0; c < 3; ++c) {
        const double sg = std::sqrt(std::max(lam[c], 0.0));
        D3 sv(S[0][0] * v[c].x + S[0][1] * v[c].y + S[0][2] * v[c].z, S[1][0] * v[c].x + S[1][1] * v[c].y + S[1][2] * v[c].z,
              S[2][0] * v[c].x + S[2][1] * v[c].y + S[2][2] * v[c].z);
        if (c == 2 || lam[c] < 1e-12 * big) {   // a flat fan: its third direction is square to the other two
            if (c == 0) { for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) R[i][j] = i == j ? 1.0 : 0.0; return; }
            if (c == 1) { u[1] = u[0].Cross(D3(1, 0, 0)); if (u[1].Len() < 1e-6) u[1] = u[0].Cross(D3(0, 1, 0)); u[1] = u[1] * (1.0 / u[1].Len()); }
            if (c == 2) {
                D3 t = sg > 1e-12 * std::sqrt(big) ? sv * (1.0 / sg) : u[0].Cross(u[1]);
                t = t - u[0] * t.Dot(u[0]) - u[1] * t.Dot(u[1]);
                u[2] = t.Len() > 1e-9 ? t * (1.0 / t.Len()) : u[0].Cross(u[1]);
            }
            continue;
        }
        u[c] = sv * (1.0 / sg);
        if (c == 1) { u[1] = u[1] - u[0] * u[1].Dot(u[0]); const double l = u[1].Len(); u[1] = l > 1e-12 ? u[1] * (1.0 / l) : u[1]; }
    }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) R[i][j] = v[0][i] * u[0][j] + v[1][i] * u[1][j] + v[2][i] * u[2][j];
    const double det = R[0][0] * (R[1][1] * R[2][2] - R[1][2] * R[2][1]) - R[0][1] * (R[1][0] * R[2][2] - R[1][2] * R[2][0]) + R[0][2] * (R[1][0] * R[2][1] - R[1][1] * R[2][0]);
    if (det < 0) for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) R[i][j] -= 2.0 * v[2][i] * u[2][j];
}

} // namespace

bool LatticeDeform(Mesh& m, const Vec3 offsets[8], float amount, const std::string& parts, std::string* error) {
    MeshModifier mod = MeshModifier::Make(MeshModifier::Type::Lattice);
    mod.path.assign(offsets, offsets + 8);
    mod.factor = amount;
    mod.parts = parts;
    Mesh out;
    if (!ApplyModifier(m, mod, ModifierContext{}, out, error)) return false;
    m = std::move(out);
    return true;
}

DeformCage BoxCage(const Mesh& m, float margin, int cuts) {
    DeformCage c;
    if (m.vertices.empty()) return c;
    cuts = std::clamp(cuts, 1, 8);
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    const Vec3 s = hi - lo;
    const float grow = std::max(1e-4f, std::max({s.x, s.y, s.z}) * std::max(0.0f, margin));
    lo = lo - Vec3{grow, grow, grow}; hi = hi + Vec3{grow, grow, grow};
    // Corners of a (cuts+1)^3 grid that lie on the box's skin, one each.
    std::map<int, int> id;
    auto at = [&](int i, int j, int k) {
        const int key = (i * 9 + j) * 9 + k;
        const auto it = id.find(key);
        if (it != id.end()) return it->second;
        const float fx = (float)i / cuts, fy = (float)j / cuts, fz = (float)k / cuts;
        c.verts.push_back(Vec3{lo.x + (hi.x - lo.x) * fx, lo.y + (hi.y - lo.y) * fy, lo.z + (hi.z - lo.z) * fz});
        id[key] = (int)c.verts.size() - 1;
        return (int)c.verts.size() - 1;
    };
    // Each side: a grid in two axes at one end of the third, wound so it faces out.
    for (int axis = 0; axis < 3; ++axis)
        for (int end = 0; end < 2; ++end) {
            const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
            for (int p = 0; p < cuts; ++p)
                for (int q = 0; q < cuts; ++q) {
                    int corner[4];
                    const int pp[4] = {p, p + 1, p + 1, p}, qq[4] = {q, q, q + 1, q + 1};
                    for (int n = 0; n < 4; ++n) {
                        int g[3];
                        g[axis] = end * cuts; g[a1] = pp[n]; g[a2] = qq[n];
                        corner[n] = at(g[0], g[1], g[2]);
                    }
                    // (a1, a2, axis) is right-handed, so a1 x a2 points along +axis: that winding faces out at the high end.
                    if (end == 1) c.tris.insert(c.tris.end(), {corner[0], corner[1], corner[2], corner[0], corner[2], corner[3]});
                    else c.tris.insert(c.tris.end(), {corner[0], corner[2], corner[1], corner[0], corner[3], corner[2]});
                }
        }
    return c;
}

bool MeanValueWeights(const DeformCage& cage, const Vec3& xf, std::vector<double>& w) {
    const int n = (int)cage.verts.size();
    w.assign((std::size_t)n, 0.0);
    if (n == 0 || cage.tris.size() < 3 || !std::isfinite(xf.x + xf.y + xf.z)) return false;
    const D3 x(xf);
    std::vector<double> d((std::size_t)n);
    std::vector<D3> u((std::size_t)n);
    double scale = 0;
    for (int j = 0; j < n; ++j) scale = std::max(scale, (D3(cage.verts[(std::size_t)j]) - x).Len());
    const double eps = 1e-9 * std::max(scale, 1e-12);
    for (int j = 0; j < n; ++j) {
        const D3 v = D3(cage.verts[(std::size_t)j]) - x;
        d[(std::size_t)j] = v.Len();
        if (d[(std::size_t)j] < eps) { w[(std::size_t)j] = 1.0; return true; }   // on a corner
        u[(std::size_t)j] = v * (1.0 / d[(std::size_t)j]);
    }
    double total = 0;
    for (std::size_t t = 0; t + 2 < cage.tris.size(); t += 3) {
        const int p[3] = {cage.tris[t], cage.tris[t + 1], cage.tris[t + 2]};
        double l[3], th[3];
        for (int i = 0; i < 3; ++i) {
            l[i] = (u[(std::size_t)p[(i + 1) % 3]] - u[(std::size_t)p[(i + 2) % 3]]).Len();
            th[i] = 2.0 * std::asin(std::min(1.0, l[i] * 0.5));
        }
        const double h = 0.5 * (th[0] + th[1] + th[2]);
        if (kPi - h < 1e-9) {   // x lies on this triangle: its plane's own (barycentric) weights
            std::fill(w.begin(), w.end(), 0.0);
            double sum = 0;
            for (int i = 0; i < 3; ++i) {
                const double wi = std::sin(th[i]) * d[(std::size_t)p[(i + 2) % 3]] * d[(std::size_t)p[(i + 1) % 3]];
                w[(std::size_t)p[i]] += wi; sum += wi;
            }
            if (sum > 0) for (double& v : w) v /= sum;
            return sum > 0;
        }
        double c[3], s[3];
        const double det = u[(std::size_t)p[0]].Dot(u[(std::size_t)p[1]].Cross(u[(std::size_t)p[2]]));
        const double sign = det < 0 ? -1.0 : 1.0;
        bool skip = false;
        for (int i = 0; i < 3; ++i) {
            c[i] = 2.0 * std::sin(h) * std::sin(h - th[i]) / (std::sin(th[(i + 1) % 3]) * std::sin(th[(i + 2) % 3])) - 1.0;
            s[i] = sign * std::sqrt(std::max(0.0, 1.0 - c[i] * c[i]));
            if (std::fabs(s[i]) <= 1e-12) skip = true;   // x is in this triangle's plane but outside it: it adds nothing
        }
        if (skip) continue;
        for (int i = 0; i < 3; ++i) {
            const int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
            const double wi = (th[i] - c[i1] * th[i2] - c[i2] * th[i1]) / (d[(std::size_t)p[i]] * std::sin(th[i1]) * s[i2]);
            w[(std::size_t)p[i]] += wi;
            total += wi;
        }
    }
    if (!(std::fabs(total) > 1e-300) || !std::isfinite(total)) return false;
    for (double& v : w) v /= total;
    return true;
}

bool CageDeform(Mesh& m, const DeformCage& rest, const std::vector<Vec3>& moved, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (rest.verts.empty() || rest.tris.size() < 12) return fail("The cage has no faces.");
    if (moved.size() != rest.verts.size()) return fail("Give one moved corner for every corner of the cage.");
    for (const Vec3& v : moved) if (!std::isfinite(v.x + v.y + v.z)) return fail("A moved cage corner is not a number.");
    const Places pl = Weld(m);
    std::vector<Vec3> out(pl.at.size());
    std::vector<double> w;
    for (std::size_t i = 0; i < pl.at.size(); ++i) {
        const Vec3 x{(float)pl.at[i].x, (float)pl.at[i].y, (float)pl.at[i].z};
        if (!MeanValueWeights(rest, x, w)) return fail("A point of the model could not be placed in the cage.");
        D3 p;
        for (std::size_t j = 0; j < w.size(); ++j) p = p + D3(moved[j]) * w[j];
        out[i] = Vec3{(float)p.x, (float)p.y, (float)p.z};
    }
    for (std::size_t v = 0; v < m.vertices.size(); ++v) m.vertices[v] = out[(std::size_t)pl.of[v]];
    m.RefreshNormals();
    return true;
}

bool HandleMove(Mesh& m, const std::vector<int>& handle, const Vec3& offset, const Quat& turn, const std::vector<int>& held, float radius,
                int rounds, HandleMoveReport* report, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (handle.empty()) return fail("Pick the part to move first (the handle).");
    if (!std::isfinite(offset.x + offset.y + offset.z) || !std::isfinite(radius)) return fail("The move must be numbers.");
    rounds = std::clamp(rounds, 1, 50);
    const Places pl = Weld(m);
    const int n = (int)pl.at.size();
    // What is moved, what is held. 0 free, 1 handle, 2 held.
    std::vector<int> role((std::size_t)n, 0);
    D3 mid;
    int hc = 0;
    for (int v : handle) {
        if (v < 0 || (std::size_t)v >= m.vertices.size()) return fail("A handle corner number is out of range.");
        if (role[(std::size_t)pl.of[(std::size_t)v]] == 0) { role[(std::size_t)pl.of[(std::size_t)v]] = 1; mid = mid + pl.at[(std::size_t)pl.of[(std::size_t)v]]; ++hc; }
    }
    mid = mid * (1.0 / hc);
    for (int v : held) if (v >= 0 && (std::size_t)v < m.vertices.size() && role[(std::size_t)pl.of[(std::size_t)v]] == 0) role[(std::size_t)pl.of[(std::size_t)v]] = 2;
    if (radius > 0) {
        std::vector<D3> hp;
        for (int i = 0; i < n; ++i) if (role[(std::size_t)i] == 1) hp.push_back(pl.at[(std::size_t)i]);
        for (int i = 0; i < n; ++i) {
            if (role[(std::size_t)i] != 0) continue;
            double best = 1e300;
            for (const D3& q : hp) best = std::min(best, (pl.at[(std::size_t)i] - q).Len());
            if (best > radius) role[(std::size_t)i] = 2;
        }
    }
    // Where the handle goes: turned about its middle, then moved.
    std::vector<D3> cur = pl.at;
    for (int i = 0; i < n; ++i)
        if (role[(std::size_t)i] == 1) {
            const D3 r = pl.at[(std::size_t)i] - mid;
            const Vec3 t = turn * Vec3{(float)r.x, (float)r.y, (float)r.z};
            cur[(std::size_t)i] = mid + D3(t) + D3(offset);
        }
    // Edges with cotangent weights (half the sum of the cotangents of the corners facing the edge), from the triangles.
    std::map<std::pair<int, int>, double> wgt;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const int c[3] = {pl.of[(std::size_t)m.triangles[(std::size_t)t * 3]], pl.of[(std::size_t)m.triangles[(std::size_t)t * 3 + 1]], pl.of[(std::size_t)m.triangles[(std::size_t)t * 3 + 2]]};
        if (c[0] == c[1] || c[1] == c[2] || c[0] == c[2]) continue;
        for (int k = 0; k < 3; ++k) {
            const int a = c[(k + 1) % 3], b = c[(k + 2) % 3], o = c[k];
            const D3 e1 = pl.at[(std::size_t)a] - pl.at[(std::size_t)o], e2 = pl.at[(std::size_t)b] - pl.at[(std::size_t)o];
            const double cr = e1.Cross(e2).Len();
            const double cot = cr > 1e-20 ? e1.Dot(e2) / cr : 0.0;
            wgt[{std::min(a, b), std::max(a, b)}] += 0.5 * cot;
        }
    }
    struct Nb { int j; double w; };
    std::vector<std::vector<Nb>> nb((std::size_t)n);
    double mean = 0;
    for (const auto& kv : wgt) mean += std::fabs(kv.second);
    mean = wgt.empty() ? 1.0 : mean / (double)wgt.size();
    for (const auto& kv : wgt) {
        const double w = std::max(kv.second, 1e-3 * mean);   // obtuse corners make a cotangent below 0: kept small and positive
        nb[(std::size_t)kv.first.first].push_back({kv.first.second, w});
        nb[(std::size_t)kv.first.second].push_back({kv.first.first, w});
    }
    // A part of the surface with nothing moved or held in it is left as it is (it would float).
    std::vector<int> comp((std::size_t)n, -1);
    std::vector<char> anchored;
    for (int s = 0; s < n; ++s) {
        if (comp[(std::size_t)s] >= 0) continue;
        const int id = (int)anchored.size();
        anchored.push_back(0);
        std::vector<int> stack{s};
        comp[(std::size_t)s] = id;
        while (!stack.empty()) {
            const int v = stack.back(); stack.pop_back();
            if (role[(std::size_t)v] != 0) anchored[(std::size_t)id] = 1;
            for (const Nb& e : nb[(std::size_t)v]) if (comp[(std::size_t)e.j] < 0) { comp[(std::size_t)e.j] = id; stack.push_back(e.j); }
        }
    }
    std::vector<int> col((std::size_t)n, -1);
    int nf = 0;
    for (int i = 0; i < n; ++i) if (role[(std::size_t)i] == 0 && anchored[(std::size_t)comp[(std::size_t)i]]) col[(std::size_t)i] = nf++;
    if (report) {
        report->moved = 0; report->held = 0;
        for (int r : role) { if (r == 1) ++report->moved; if (r == 2) ++report->held; }
        report->free = nf;
    }
    if (nf > 0) {
        // The Laplacian over the free places (symmetric, positive definite: each free part touches a moved or held one).
        sparse::Csr L;
        L.n = nf;
        L.start.push_back(0);
        for (int i = 0; i < n; ++i) {
            if (col[(std::size_t)i] < 0) continue;
            double diag = 0;
            std::vector<std::pair<int, double>> row;
            for (const Nb& e : nb[(std::size_t)i]) {
                diag += e.w;
                if (col[(std::size_t)e.j] >= 0) row.push_back({col[(std::size_t)e.j], -e.w});
            }
            row.push_back({col[(std::size_t)i], diag});
            std::sort(row.begin(), row.end());
            for (const auto& x : row) { L.col.push_back(x.first); L.val.push_back(x.second); }
            L.start.push_back((int)L.col.size());
        }
        // The first rotations: with nothing held the answer is the handle's own turn everywhere (a rigid move), so start
        // there; with places held, start unturned.
        bool anyHeld = false;
        for (int rr : role) anyHeld = anyHeld || rr == 2;
        double R0[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        if (!anyHeld) {
            const Vec3 ex = turn * Vec3{1, 0, 0}, ey = turn * Vec3{0, 1, 0}, ez = turn * Vec3{0, 0, 1};   // the columns
            const double M[9] = {ex.x, ey.x, ez.x, ex.y, ey.y, ez.y, ex.z, ey.z, ez.z};
            for (int k = 0; k < 9; ++k) R0[k] = M[k];
        }
        std::vector<double> R((std::size_t)n * 9, 0.0);
        for (int i = 0; i < n; ++i) for (int k = 0; k < 9; ++k) R[(std::size_t)i * 9 + k] = R0[k];
        for (int round = 0; round < rounds; ++round) {
            // Global step: L p' = sum_j w_ij / 2 (R_i + R_j)(p_i - p_j), with moved and held places on the right.
            for (int axis = 0; axis < 3; ++axis) {
                std::vector<double> b((std::size_t)nf, 0.0), x((std::size_t)nf);
                for (int i = 0; i < n; ++i) {
                    const int ci = col[(std::size_t)i];
                    if (ci < 0) continue;
                    x[(std::size_t)ci] = cur[(std::size_t)i][axis];
                    double s = 0;
                    for (const Nb& e : nb[(std::size_t)i]) {
                        const D3 d = pl.at[(std::size_t)i] - pl.at[(std::size_t)e.j];
                        const double* Ri = &R[(std::size_t)i * 9];
                        const double* Rj = &R[(std::size_t)e.j * 9];
                        const double rd = (Ri[axis * 3] + Rj[axis * 3]) * d.x + (Ri[axis * 3 + 1] + Rj[axis * 3 + 1]) * d.y + (Ri[axis * 3 + 2] + Rj[axis * 3 + 2]) * d.z;
                        s += 0.5 * e.w * rd;
                        if (col[(std::size_t)e.j] < 0) s += e.w * cur[(std::size_t)e.j][axis];
                    }
                    b[(std::size_t)ci] = s;
                }
                if (!sparse::SolveCG(L, b, x, std::max(500, nf * 2), 1e-10)) return fail("The shape could not be solved.");
                for (int i = 0; i < n; ++i) if (col[(std::size_t)i] >= 0) cur[(std::size_t)i][axis] = x[(std::size_t)col[(std::size_t)i]];
            }
            if (report) report->rounds = round + 1;
            if (round + 1 == rounds) break;
            // Local step: each place's best rotation of its edge fan.
            for (int i = 0; i < n; ++i) {
                if (nb[(std::size_t)i].empty()) continue;
                double S[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
                for (const Nb& e : nb[(std::size_t)i]) {
                    const D3 a = pl.at[(std::size_t)i] - pl.at[(std::size_t)e.j], b = cur[(std::size_t)i] - cur[(std::size_t)e.j];
                    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) S[r][c] += e.w * a[r] * b[c];
                }
                double Rm[3][3];
                BestRotation(S, Rm);
                for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) R[(std::size_t)i * 9 + r * 3 + c] = Rm[r][c];
            }
        }
    }
    // Back onto the mesh, and how much the edges stretched.
    double stretch = 0;
    int edges = 0;
    for (const auto& kv : wgt) {
        const double l0 = (pl.at[(std::size_t)kv.first.first] - pl.at[(std::size_t)kv.first.second]).Len();
        if (l0 <= 0) continue;
        stretch += std::fabs((cur[(std::size_t)kv.first.first] - cur[(std::size_t)kv.first.second]).Len() - l0) / l0;
        ++edges;
    }
    if (report) report->stretch = edges ? (float)(stretch / edges) : 0.0f;
    for (std::size_t v = 0; v < m.vertices.size(); ++v) {
        const D3& p = cur[(std::size_t)pl.of[v]];
        m.vertices[v] = Vec3{(float)p.x, (float)p.y, (float)p.z};
    }
    m.RefreshNormals();
    return true;
}

} // namespace okay::modeling
