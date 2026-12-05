#pragma once
// Pieces shared by the own 3MF / AMF / X3D / DXF / LWO readers. Internal: not installed.
//   * number parsing that does not depend on the process locale (NumParse.hpp), finite and bounded
//   * a triangle "soup" (corner positions, optional UVs / normals) turned into an ImportedPart: smooth normals
//     with a crease angle, vertices welded per (position, normal cluster, uv), degenerate triangles dropped
//   * 3x4 / 4x4 transform helpers in double precision, and the Z-up -> Y-up root of the model
#include "BinReader.hpp"
#include "FileOpen.hpp"
#include "NumParse.hpp"
#include "WeldMap.hpp"
#include "okay/Render/ModelData.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {
namespace detail {
namespace rc {

constexpr double kMaxCoord = 1e15;   // larger coordinates would overflow the float arithmetic that follows

inline bool Ws(char c) { return c == ' ' || (unsigned char)(c - 9) < 5u; }   // ' ' and '\t' '\n' '\v' '\f' '\r' (9 to 13)

// One number from the whole of [b, e) (no trailing junk). Finite, |v| <= kMaxCoord.
inline bool ParseNumber(const char* b, const char* e, double& v) {
    while (b < e && Ws(*b)) ++b;
    while (e > b && Ws(e[-1])) --e;
    if (b >= e || e - b > 63) return false;
    // the fast way first: it reads only plain decimal numbers (the characters the check below allows), whole
    if (DecimalWithoutStrtod(b, e, v)) return std::isfinite(v) && std::fabs(v) <= kMaxCoord;
    char buf[64];
    std::memcpy(buf, b, (std::size_t)(e - b));
    buf[e - b] = 0;
    // strtod would also take "inf", "nan" and hex floats: only plain decimal numbers are file numbers
    for (const char* c = buf; *c; ++c) if (!((*c >= '0' && *c <= '9') || *c == '+' || *c == '-' || *c == '.' || *c == 'e' || *c == 'E')) return false;
    char* end = nullptr;
    v = StrToD(buf, &end);
    if (end != buf + (e - b)) return false;
    return std::isfinite(v) && std::fabs(v) <= kMaxCoord;
}
inline bool ParseNumber(const std::string& s, double& v) { return ParseNumber(s.data(), s.data() + s.size(), v); }
// ParseNumber of the token that starts at `p` (not white space) and ends at the next white space or `e`, read in one pass
// for the usual plain decimal (ScanDecimal); `p` is left at the token's end. The same result as ParseNumber(token).
inline bool ScanNumber(const char*& p, const char* e, double& v) {
    if (ScanDecimal(p, e, v, 63)) return std::isfinite(v) && std::fabs(v) <= kMaxCoord;
    const char* const a = p;
    while (p < e && !Ws(*p)) ++p;
    return ParseNumber(a, p, v);
}

// A list of numbers separated by white space (and by commas when `commas`). False on any bad token or when
// more than `maxCount` numbers are present.
inline bool ParseList(const std::string& t, std::vector<double>& out, std::size_t maxCount, bool commas = false) {
    out.clear();
    const char* p = t.data();
    const char* end = p + t.size();
    for (;;) {
        while (p < end && (Ws(*p) || (commas && *p == ','))) ++p;
        if (p >= end) return true;
        const char* q = p;
        while (q < end && !Ws(*q) && !(commas && *q == ',')) ++q;
        double v;
        if (!ParseNumber(p, q, v)) return false;
        if (out.size() >= maxCount) return false;
        out.push_back(v);
        p = q;
    }
}

// Integers (index lists), same rules. Values must be within int range.
inline bool ParseIntList(const std::string& t, std::vector<long long>& out, std::size_t maxCount, bool commas = false) {
    out.clear();
    const char* p = t.data();
    const char* end = p + t.size();
    for (;;) {
        while (p < end && (Ws(*p) || (commas && *p == ','))) ++p;
        if (p >= end) return true;
        const char* q = p;
        while (q < end && !Ws(*q) && !(commas && *q == ',')) ++q;
        const char* d = p;
        bool neg = false;
        if (d < q && (*d == '-' || *d == '+')) { neg = *d == '-'; ++d; }
        if (d >= q || q - d > 10) return false;
        long long v = 0;
        for (; d < q; ++d) { if (*d < '0' || *d > '9') return false; v = v * 10 + (*d - '0'); }
        if (v > 2147483647LL) return false;
        if (out.size() >= maxCount) return false;
        out.push_back(neg ? -v : v);
        p = q;
    }
}

inline std::string Lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }

// ---- 4x4 transforms, double precision, column-vector convention: p' = M p, m[col*4 + row] ----
struct M4 {
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double& at(int col, int row) { return m[col * 4 + row]; }
    double at(int col, int row) const { return m[col * 4 + row]; }
};
inline M4 Mul(const M4& a, const M4& b) {
    M4 r;
    for (int c = 0; c < 4; ++c) for (int row = 0; row < 4; ++row) {
        double s = 0;
        for (int k = 0; k < 4; ++k) s += a.at(k, row) * b.at(c, k);
        r.at(c, row) = s;
    }
    return r;
}
inline M4 Translate(double x, double y, double z) { M4 r; r.at(3, 0) = x; r.at(3, 1) = y; r.at(3, 2) = z; return r; }
inline M4 ScaleM(double x, double y, double z) { M4 r; r.at(0, 0) = x; r.at(1, 1) = y; r.at(2, 2) = z; return r; }
// Rotation by `angle` radians about the (not necessarily unit) axis; a zero axis gives the identity.
inline M4 AxisAngle(double ax, double ay, double az, double angle) {
    M4 r;
    const double l = std::sqrt(ax * ax + ay * ay + az * az);
    if (!(l > 1e-12) || !std::isfinite(angle)) return r;
    const double x = ax / l, y = ay / l, z = az / l, c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    r.at(0, 0) = t * x * x + c;     r.at(1, 0) = t * x * y - s * z; r.at(2, 0) = t * x * z + s * y;
    r.at(0, 1) = t * x * y + s * z; r.at(1, 1) = t * y * y + c;     r.at(2, 1) = t * y * z - s * x;
    r.at(0, 2) = t * x * z - s * y; r.at(1, 2) = t * y * z + s * x; r.at(2, 2) = t * z * z + c;
    return r;
}
inline double Det3(const M4& a) {
    return a.at(0, 0) * (a.at(1, 1) * a.at(2, 2) - a.at(2, 1) * a.at(1, 2)) - a.at(1, 0) * (a.at(0, 1) * a.at(2, 2) - a.at(2, 1) * a.at(0, 2)) +
           a.at(2, 0) * (a.at(0, 1) * a.at(1, 2) - a.at(1, 1) * a.at(0, 2));
}
inline bool Finite(const M4& a) { for (double v : a.m) if (!std::isfinite(v) || std::fabs(v) > 1e30) return false; return true; }
inline void Apply(const M4& a, double x, double y, double z, double& ox, double& oy, double& oz) {
    ox = a.at(0, 0) * x + a.at(1, 0) * y + a.at(2, 0) * z + a.at(3, 0);
    oy = a.at(0, 1) * x + a.at(1, 1) * y + a.at(2, 1) * z + a.at(3, 1);
    oz = a.at(0, 2) * x + a.at(1, 2) * y + a.at(2, 2) * z + a.at(3, 2);
}

// ---- triangle soup -> ImportedPart ------------------------------------------------------------------------
struct Soup {
    std::vector<Vec3> pos;
    std::vector<std::uint32_t> ci;   // corner position indices, 3 per triangle
    std::vector<Vec2> cuv;           // empty, or one per corner
    std::vector<Vec3> cnrm;          // empty, or one explicit unit normal per corner (then no crease smoothing)
    std::size_t Tris() const { return ci.size() / 3; }
};

// Appends one triangle to soup s (AMF and 3MF): corner k is point src[k] of v (x y z per point) moved by xf. Each point is
// moved and stored once per remap key (soupKey << 32 | point), so corners that share a point share it in the soup. False
// when a moved coordinate is not finite or beyond kMaxCoord; the caller then fails the file.
inline bool AddMovedTri(Soup& s, std::unordered_map<std::uint64_t, std::uint32_t>& remap, unsigned soupKey, const M4& xf,
                        const std::vector<double>& v, const std::uint32_t src[3]) {
    std::uint32_t ix[3];
    for (int k = 0; k < 3; ++k) {
        const std::uint64_t key = (std::uint64_t)soupKey << 32 | src[k];
        auto it = remap.find(key);
        if (it != remap.end()) { ix[k] = it->second; continue; }
        double x, y, z;
        Apply(xf, v[src[k] * 3], v[src[k] * 3 + 1], v[src[k] * 3 + 2], x, y, z);
        if (!std::isfinite(x + y + z) || std::fabs(x) > kMaxCoord || std::fabs(y) > kMaxCoord || std::fabs(z) > kMaxCoord) return false;
        s.pos.push_back(Vec3{(float)x, (float)y, (float)z});
        ix[k] = (std::uint32_t)s.pos.size() - 1;
        remap.emplace(key, ix[k]);
    }
    s.ci.push_back(ix[0]); s.ci.push_back(ix[1]); s.ci.push_back(ix[2]);
    return true;
}

struct BuildStats { int degenerate = 0; };

// creaseDeg: faces meeting at a vertex share a smooth normal when their normals are within this angle. 0 = flat,
// >= 180 = fully smooth. Positions are never merged here: two corners share an output vertex only when they use the
// same position index, the same normal cluster and the same UV.
// srcPos (optional): for each output vertex, the position index of `s` it came from (skin weights follow the position).
inline bool BuildMesh(const Soup& s, double creaseDeg, Mesh& out, BuildStats* st, std::size_t maxOutVerts = 40000000, std::vector<std::uint32_t>* srcPos = nullptr) {
    out = Mesh{};
    const std::size_t nt = s.Tris();
    const bool haveUv = s.cuv.size() == s.ci.size() && !s.cuv.empty();
    const bool haveN = s.cnrm.size() == s.ci.size() && !s.cnrm.empty();
    // face normals and corner angle weights
    std::vector<std::uint8_t> keep(nt, 1);
    std::vector<Vec3> fn(nt);
    std::vector<std::array<float, 3>> ang(haveN ? 0 : nt);   // corner angles weight the made normals: not needed with explicit ones
    for (std::size_t t = 0; t < nt; ++t) {
        const Vec3 a = s.pos[s.ci[t * 3]], b = s.pos[s.ci[t * 3 + 1]], c = s.pos[s.ci[t * 3 + 2]];
        const double ux = (double)b.x - a.x, uy = (double)b.y - a.y, uz = (double)b.z - a.z;
        const double vx = (double)c.x - a.x, vy = (double)c.y - a.y, vz = (double)c.z - a.z;
        double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!(l > 1e-30) || !std::isfinite(l)) { keep[t] = 0; if (st) ++st->degenerate; continue; }
        fn[t] = Vec3{(float)(nx / l), (float)(ny / l), (float)(nz / l)};
        auto angle = [&](const Vec3& p, const Vec3& q, const Vec3& r) {
            const double ax = (double)q.x - p.x, ay = (double)q.y - p.y, az = (double)q.z - p.z;
            const double bx = (double)r.x - p.x, by = (double)r.y - p.y, bz = (double)r.z - p.z;
            const double la = std::sqrt(ax * ax + ay * ay + az * az), lb = std::sqrt(bx * bx + by * by + bz * bz);
            if (!(la > 0) || !(lb > 0)) return 0.0f;
            double d = (ax * bx + ay * by + az * bz) / (la * lb);
            d = std::max(-1.0, std::min(1.0, d));
            return (float)std::acos(d);
        };
        if (!haveN) ang[t] = {angle(a, b, c), angle(b, c, a), angle(c, a, b)};
    }
    // per-position incident corners (CSR); only the made normals need them
    const std::size_t np = s.pos.size();
    std::vector<std::uint32_t> start(haveN ? 0 : np + 1, 0), corner;
    if (!haveN) {
        for (std::size_t t = 0; t < nt; ++t) if (keep[t]) for (int k = 0; k < 3; ++k) ++start[s.ci[t * 3 + (std::size_t)k] + 1];
        for (std::size_t i = 0; i < np; ++i) start[i + 1] += start[i];
        corner.resize(start[np]);
    }
    if (!haveN) {
        std::vector<std::uint32_t> fill(start.begin(), start.end() - 1);
        for (std::size_t t = 0; t < nt; ++t) if (keep[t]) for (int k = 0; k < 3; ++k) corner[fill[s.ci[t * 3 + (std::size_t)k]]++] = (std::uint32_t)(t * 3 + (std::size_t)k);
    }
    const double cosCrease = creaseDeg >= 179.9 ? -2.0 : std::cos(creaseDeg * 3.14159265358979323846 / 180.0);
    constexpr int kMaxClusters = 8;
    std::vector<std::uint8_t> cluster(haveN ? 0 : nt * 3, 0);
    // the clusters of one position are made one after the other, so they sit side by side in one array
    std::vector<Vec3> csum;                           // summed angle-weighted normals, one per cluster
    std::vector<std::uint32_t> cbase(haveN ? 0 : np, 0);   // first cluster of each position
    if (!haveN) {
        csum.reserve(corner.size() / 2 + 8);
        Vec3 rep[kMaxClusters];
        for (std::size_t p = 0; p < np; ++p) {
            int used = 0;
            cbase[p] = (std::uint32_t)csum.size();
            for (std::uint32_t ci = start[p]; ci < start[p + 1]; ++ci) {
                const std::uint32_t c = corner[ci];
                const std::size_t t = c / 3, k = c % 3;
                const Vec3& f = fn[t];
                int best = -1;
                double bestDot = -3;
                for (int j = 0; j < used; ++j) {
                    const double d = (double)rep[j].x * f.x + (double)rep[j].y * f.y + (double)rep[j].z * f.z;
                    if (d >= cosCrease) { best = j; break; }
                }
                if (best < 0) {
                    if (used < kMaxClusters) { rep[used] = f; csum.push_back(Vec3{0, 0, 0}); best = used++; }
                    else {   // out of clusters (a hostile vertex): join the closest one
                        for (int j = 0; j < used; ++j) { const double d = (double)rep[j].x * f.x + (double)rep[j].y * f.y + (double)rep[j].z * f.z; if (d > bestDot) { bestDot = d; best = j; } }
                    }
                }
                cluster[c] = (std::uint8_t)best;
                Vec3& n = csum[cbase[p] + (std::uint32_t)best];
                const float w = ang[t][k];
                n = Vec3{n.x + f.x * w, n.y + f.y * w, n.z + f.z * w};
            }
        }
    }
    struct Key { std::uint32_t w[7]; };   // position index, normal cluster, uv, explicit normal: compared bit for bit
    WeldMap<7> map;
    map.Reserve(np);
    auto bits = [](float f) { std::uint32_t u; std::memcpy(&u, &f, 4); return u; };
    for (std::size_t t = 0; t < nt; ++t) {
        if (!keep[t]) continue;
        for (int k = 0; k < 3; ++k) {
            const std::size_t c = t * 3 + (std::size_t)k;
            Key key;
            key.w[0] = s.ci[c];
            key.w[1] = haveN ? 0u : (std::uint32_t)cluster[c];
            key.w[2] = haveUv ? bits(s.cuv[c].x) : 0u; key.w[3] = haveUv ? bits(s.cuv[c].y) : 0u;
            key.w[4] = haveN ? bits(s.cnrm[c].x) : 0u; key.w[5] = haveN ? bits(s.cnrm[c].y) : 0u; key.w[6] = haveN ? bits(s.cnrm[c].z) : 0u;
            bool added = false;
            const int got = map.Get(key.w, (int)out.vertices.size(), added);
            if (added) {
                if (out.vertices.size() >= maxOutVerts) return false;
                const int idx = got;
                out.vertices.push_back(s.pos[s.ci[c]]);
                if (srcPos) srcPos->push_back(s.ci[c]);
                Vec3 n = haveN ? s.cnrm[c] : csum[cbase[s.ci[c]] + cluster[c]];
                const double l = std::sqrt((double)n.x * n.x + (double)n.y * n.y + (double)n.z * n.z);
                n = l > 1e-20 ? Vec3{(float)(n.x / l), (float)(n.y / l), (float)(n.z / l)} : fn[t];
                out.normals.push_back(n);
                if (haveUv) out.uvs.push_back(s.cuv[c]);
                out.triangles.push_back(idx);
            } else out.triangles.push_back(got);
        }
    }
    return true;
}

// The model's root node, Z-up to Y-up like the 3DS reader: (x, y, z) -> (x, z, -y). `flatten` bakes that into the
// vertices and keeps the root at the identity.
inline void ApplyUpAxis(ImportedModel& m, bool zUp, bool flatten) {
    if (!zUp || m.nodes.empty()) return;
    if (!flatten) {
        // rotation of -90 degrees about X: (x,y,z) -> (x, z, -y)
        const float h = 0.70710678118654752f;
        m.nodes[0].rotation = Quat{-h, 0, 0, h};
        return;
    }
    for (ImportedPart& p : m.parts) {
        for (Vec3& v : p.mesh.vertices) v = Vec3{v.x, v.z, -v.y};
        for (Vec3& v : p.mesh.normals) v = Vec3{v.x, v.z, -v.y};
    }
}

// True when the upper 3x3 of `a` cannot be inverted (a zero or nearly zero scale on some axis, or axes that lie flat): Mat4::Inverse() would
// hand back the identity for it without saying so. Scale independent: the determinant is compared with the product of the axis lengths.
inline bool Singular3(const Mat4& a) {
    const double c0[3] = {a.m[0], a.m[1], a.m[2]}, c1[3] = {a.m[4], a.m[5], a.m[6]}, c2[3] = {a.m[8], a.m[9], a.m[10]};
    auto len = [](const double* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    const double l0 = len(c0), l1 = len(c1), l2 = len(c2);
    if (!(l0 > 1e-9) || !(l1 > 1e-9) || !(l2 > 1e-9)) return true;
    const double det = c0[0] * (c1[1] * c2[2] - c2[1] * c1[2]) - c1[0] * (c0[1] * c2[2] - c2[1] * c0[2]) + c2[0] * (c0[1] * c1[2] - c1[1] * c0[2]);
    return !(std::fabs(det) > 1e-6 * l0 * l1 * l2);
}

inline bool PartInRange(const ImportedPart& p) {
    for (const Vec3& v : p.mesh.vertices) if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    for (const Vec3& v : p.mesh.normals) if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    return true;
}

inline std::string ReadAllBounded(std::FILE* fp, std::size_t cap, bool* tooLarge) {
    std::string bytes;
    ReserveForFile(fp, bytes, cap);
    char buf[65536];
    if (tooLarge) *tooLarge = false;
    for (;;) {
        const std::size_t k = std::fread(buf, 1, sizeof(buf), fp);
        if (k == 0) break;
        if (bytes.size() + k > cap) { if (tooLarge) *tooLarge = true; return std::string(); }
        bytes.append(buf, k);
    }
    return bytes;
}

// Quake's packed frame vertices (MD2 and Quake 1 MDL): per vertex three unsigned bytes, scaled and offset per axis, then a
// byte that indexes Quake's table of normals (skipped: smooth normals are made instead). Fills every element of `pos`;
// the caller checks `b.bad` afterwards.
inline void ReadQuakeFrameVerts(bin::Br& b, const float scale[3], const float trans[3], std::vector<Vec3>& pos) {
    for (Vec3& p : pos) {
        const float x = (float)b.U8(), y = (float)b.U8(), z = (float)b.U8();
        b.U8();
        p = Vec3{x * scale[0] + trans[0], y * scale[1] + trans[1], z * scale[2] + trans[2]};
    }
}

// An "aarrggbb" hex colour (Irrlicht's .irrmesh and .irr files), spaces around it allowed; false when it is not 1 to 8
// hex digits.
inline bool HexColor(const std::string& s, std::uint32_t& v) {
    std::size_t a = 0, b = s.size();
    while (a < b && Ws(s[a])) ++a;
    while (b > a && Ws(s[b - 1])) --b;
    if (a >= b || b - a > 8) return false;
    std::uint32_t r = 0;
    for (std::size_t i = a; i < b; ++i) {
        const char c = s[i];
        const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        r = (r << 4) | (std::uint32_t)d;
    }
    v = r;
    return true;
}
// That colour as a Color (alpha in the top byte).
inline Color ArgbToColor(std::uint32_t v) {
    return Color{(float)((v >> 16) & 255) / 255.0f, (float)((v >> 8) & 255) / 255.0f, (float)(v & 255) / 255.0f, (float)(v >> 24) / 255.0f};
}

// Corner k (0, 1, 2) of the triangle that starts at index t of `me.triangles`.
inline const Vec3& TriCorner(const Mesh& me, std::size_t t, int k) { return me.vertices[(std::size_t)me.triangles[t + (std::size_t)k]]; }

// A copy of part sp of a model placed in a scene (.irr, .lws) whose nodes were copied into the scene from index `base`
// (m.nodes.size() of them). Its material moves into out.materials the first time a part uses it: matMap[i] is the output
// index of m's material i, -1 while not copied yet. A part with no material (or one out of range) keeps -1.
inline ImportedPart PlacedPart(const ImportedPart& sp, const ImportedModel& m, int base, std::vector<int>& matMap, ImportedModel& out) {
    ImportedPart q = sp;
    q.node = base + std::max(0, std::min(sp.node, (int)m.nodes.size() - 1));
    if (sp.material >= 0 && (std::size_t)sp.material < matMap.size()) {
        int& mm = matMap[(std::size_t)sp.material];
        if (mm < 0) { out.materials.push_back(m.materials[(std::size_t)sp.material]); mm = (int)out.materials.size() - 1; }
        q.material = mm;
    } else q.material = -1;
    return q;
}

} // namespace rc
} // namespace detail
} // namespace okay
