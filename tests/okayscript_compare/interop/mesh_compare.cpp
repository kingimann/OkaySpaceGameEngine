// The engine's mesh simplifier and LOD chain (engine/src/Optimize/MeshSimplify.cpp, MakeLodGroup from LodGroup.cpp),
// static mesh merge (MergeStaticMeshes, BuildMergedMeshes in BatchPlanner.cpp), the Mesh operations they use
// (SplitCornerUVs, ComputeSmoothNormals), the Mat4 operations (product, inverse, transpose, MultiplyPoint,
// MultiplyVector, Perspective, LookAt) and OcclusionBuffer::SetCamera, against their OkayScript ports
// (okayscript/engine/stream/math3d.okay, mesh.okay, mesh_simplify.okay, mesh_merge.okay through mesh_c.okay, and
// occlusion.okay through occlusion_c.okay). Every float must be the same bits, every list the same items in order.
//
// - Matrices: random, scaled, singular and nearly singular ones; look-at views along and against `up` and with no
//   direction at all; perspective matrices from 1 to 179 degrees.
// - Meshes: grids with bumps (open, with borders), UV spheres (a UV seam and two poles), cubes with split faces (hard
//   normals and UV seams), triangle soups over a few points (non-manifold edges, bow ties, repeated and zero-area
//   triangles, bad indices), each with or without UVs, corner UVs, normals, face colours and a skin, under random
//   options (ratios, triangle targets, error limits, locked borders and seams, no optimal places, weld tolerances, the
//   skin policies, a skin of the wrong size). Every simplified mesh, skin, count, error bit and note; whole LOD chains
//   with their switch distances and the LodGroup made from them; the surface area.
// - Merges: lists of meshes under random, mirrored and singular matrices, missing and empty meshes; and plans from the
//   batch planner merged batch by batch.
//
// The C++ tangent is the C library's tanf; where it is not correctly rounded the C++ is run again with a correctly
// rounded tangent (rounded_libm.hpp) and must then agree; those cases are counted and printed only with
// OKAY_INTEROP_TIMING=1. Our own code.
#include "c_abi.hpp"
#include "rounded_libm.hpp"

#include "../../../engine/src/Optimize/MeshSimplify.cpp"
#include "../../../engine/src/Optimize/LodGroup.cpp"
#include "../../../engine/src/Optimize/BatchPlanner.cpp"
#include "../../../engine/src/Optimize/OcclusionBuffer.cpp"
#undef tan
#undef log2

#include "batch_planner_c.hpp"
#include "compare_util.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::Color;
using okay::Mat4;
using okay::Mesh;
using okay::Quat;
using okay::Vec2;
using okay::Vec3;
using namespace okay::optimize;

struct CMesh {
    const char* name;
    uint64_t nameLen;
    const Vec3* vertices;
    uint64_t vertexCount;
    const int32_t* triangles;
    uint64_t indexCount;
    const Vec2* uvs;
    uint64_t uvCount;
    const Vec2* cornerUVs;
    uint64_t cornerUVCount;
    const Vec3* normals;
    uint64_t normalCount;
    const Color* triColors;
    uint64_t triColorCount;
    float autoSmoothAngle;
};
struct CSizes {
    uint64_t nameLen, vertexCount, indexCount, uvCount, cornerUVCount, normalCount, triColorCount;
    float autoSmoothAngle;
};
struct CSimplifyInfo {
    int32_t trianglesBefore, trianglesAfter, verticesBefore, verticesAfter, collapses;
    float error;
    bool reachedTarget, skinned, skinSupported;
};
struct CLevel {
    float ratio;
    int32_t triangles;
    float error, switchDistance, switchScreenHeight;
    bool reachedTarget;
};
struct CChainInfo {
    float objectSize;
    bool skinSupported;
    float groupSize, groupCull;
};
struct CLodLevel {
    float screenHeight;
    int32_t meshIndex, triangles;
};
struct CMergeInput {
    int32_t mesh;
    Mat4 transform;
};
struct CMergeInfo {
    int32_t batchIndex, skipped;
    uint64_t inputs;
};
// mesh_simplify.okay's Options: SimplifyOptions without the skin pointer.
struct COptions {
    float targetRatio;
    int32_t targetTriangles;
    float maxError, boundaryWeight, seamWeight, uvWeight;
    bool lockBoundary, lockSeams, optimalPosition;
    float weldTolerance, minNormalDot;
    int32_t minTriangles, skinPolicy;
    float skinTolerance;
};
struct CChainOptions {
    COptions base;
    float fovYDeg, viewportHeightPx, pixelError, objectSize;
};
using Joints = std::array<int, 4>;
using Weights = std::array<float, 4>;

extern "C" {
OKAY_C void okay_mesh_perspective(float fov, float aspect, float n, float f, Mat4* out);
OKAY_C void okay_mesh_look_at(Vec3 eye, Vec3 center, Vec3 up, Mat4* out);
OKAY_C void okay_mesh_multiply(Mat4 a, Mat4 b, Mat4* out);
OKAY_C void okay_mesh_inverse(Mat4 a, Mat4* out);
OKAY_C void okay_mesh_transpose(Mat4 a, Mat4* out);
OKAY_C Vec3 okay_mesh_multiply_point(Mat4 a, Vec3 p);
OKAY_C Vec3 okay_mesh_multiply_vector(Mat4 a, Vec3 v);
OKAY_C Vec3 okay_mesh_normalized(Vec3 v);
OKAY_C uint64_t okay_mesh_split_corner_uvs(CMesh m);
OKAY_C uint64_t okay_mesh_smooth_normals(CMesh m);
OKAY_C float okay_mesh_surface_area(CMesh m);
OKAY_C uint64_t okay_mesh_simplify(CMesh m, COptions opt, const Joints* j, uint64_t nj, const Weights* w, uint64_t nw,
                                   CSimplifyInfo* info);
OKAY_C uint64_t okay_mesh_lod_chain(CMesh m, const float* ratios, uint64_t nr, CChainOptions opt, const Joints* j,
                                    uint64_t nj, const Weights* w, uint64_t nw, float cull, CChainInfo* info,
                                    CLevel* levels, uint64_t nl, CLodLevel* group, uint64_t ng);
OKAY_C uint64_t okay_mesh_merge(const CMesh* meshes, uint64_t nm, const CMergeInput* in, uint64_t ni);
OKAY_C uint64_t okay_mesh_build_merged(const CDrawItem* items, uint64_t n, CBatchOptions opt, const Mat4* transforms,
                                       uint64_t nt, const CMesh* meshes, uint64_t nm);
OKAY_C void okay_mesh_destroy(uint64_t h);
OKAY_C uint64_t okay_mesh_mesh_count(uint64_t h);
OKAY_C void okay_mesh_sizes(uint64_t h, uint64_t i, CSizes* s);
OKAY_C void okay_mesh_copy_mesh(uint64_t h, uint64_t i, char* name, uint64_t nn, Vec3* v, uint64_t nv, int32_t* t,
                                uint64_t nt, Vec2* uv, uint64_t nuv, Vec2* cuv, uint64_t ncuv, Vec3* n, uint64_t nnorm,
                                Color* c, uint64_t nc);
OKAY_C uint64_t okay_mesh_copy_skin(uint64_t h, uint64_t i, Joints* j, uint64_t nj, Weights* w, uint64_t nw);
OKAY_C void okay_mesh_merge_info(uint64_t h, uint64_t i, CMergeInfo* info, int32_t* fv, uint64_t nfv, int32_t* ft,
                                 uint64_t nft);
OKAY_C uint64_t okay_mesh_note(uint64_t h, char* out, uint64_t room);

OKAY_C uint64_t okay_occlusion_create(int32_t w, int32_t h);
OKAY_C void okay_occlusion_destroy(uint64_t h);
OKAY_C void okay_occlusion_set_camera(uint64_t h, Vec3 eye, Vec3 target, Vec3 up, float fov, float aspect, float n,
                                      float f);
OKAY_C void okay_occlusion_view_projection(uint64_t h, Mat4* out);
}

namespace {

InputRandom rnd(0x3E5A51F1ULL);

Vec3 RV(float s) { return Vec3{rnd.Range(-s, s), rnd.Range(-s, s), rnd.Range(-s, s)}; }
bool SameInt(long long a, long long b, const char* what, int i) { return SameIntShown(a, b, what, i); }
bool SameMat(const Mat4& a, const Mat4& b, const char* what, int i) {
    for (int k = 0; k < 16; ++k)
        if (!SameBits(a.m[k], b.m[k], what, i)) return false;
    return true;
}
bool SameV2(const Vec2& a, const Vec2& b, const char* what, int i) {
    return SameBits(a.x, b.x, what, i) && SameBits(a.y, b.y, what, i);
}
bool SameColor(const Color& a, const Color& b, const char* what, int i) {
    return SameBits(a.r, b.r, what, i) && SameBits(a.g, b.g, what, i) && SameBits(a.b, b.b, what, i) &&
           SameBits(a.a, b.a, what, i);
}

CMesh ToC(const Mesh& m) {
    return CMesh{m.name.data(), m.name.size(), m.vertices.data(), m.vertices.size(), m.triangles.data(),
                 m.triangles.size(), m.uvs.data(), m.uvs.size(), m.cornerUVs.data(), m.cornerUVs.size(),
                 m.normals.data(), m.normals.size(), m.triColors.data(), m.triColors.size(), m.autoSmoothAngle};
}

Mesh ReadMesh(uint64_t h, uint64_t i) {
    CSizes s{};
    okay_mesh_sizes(h, i, &s);
    Mesh m;
    m.name.assign(s.nameLen, ' ');
    m.vertices.resize(s.vertexCount);
    m.triangles.resize(s.indexCount);
    m.uvs.resize(s.uvCount);
    m.cornerUVs.resize(s.cornerUVCount);
    m.normals.resize(s.normalCount);
    m.triColors.resize(s.triColorCount);
    m.autoSmoothAngle = s.autoSmoothAngle;
    okay_mesh_copy_mesh(h, i, &m.name[0], m.name.size(), m.vertices.data(), m.vertices.size(), m.triangles.data(),
                        m.triangles.size(), m.uvs.data(), m.uvs.size(), m.cornerUVs.data(), m.cornerUVs.size(),
                        m.normals.data(), m.normals.size(), m.triColors.data(), m.triColors.size());
    return m;
}

template <class T, class F>
bool SameList(const std::vector<T>& a, const std::vector<T>& b, const char* what, int i, F same) {
    if (!SameInt((long long)a.size(), (long long)b.size(), what, i)) return false;
    for (size_t k = 0; k < a.size(); ++k)
        if (!same(a[k], b[k], what, i)) return false;
    return true;
}

bool SameMesh(const Mesh& a, const Mesh& b, int i) {
    bool ok = SameInt(a.name == b.name, 1, "mesh name", i);
    ok = SameList(a.vertices, b.vertices, "vertices", i, [](const Vec3& x, const Vec3& y, const char* w, int n) { return SameVec3(x, y, w, n); }) && ok;
    ok = SameList(a.triangles, b.triangles, "triangles", i, [](int x, int y, const char* w, int n) { return SameInt(x, y, w, n); }) && ok;
    ok = SameList(a.uvs, b.uvs, "uvs", i, SameV2) && ok;
    ok = SameList(a.cornerUVs, b.cornerUVs, "corner uvs", i, SameV2) && ok;
    ok = SameList(a.normals, b.normals, "normals", i, [](const Vec3& x, const Vec3& y, const char* w, int n) { return SameVec3(x, y, w, n); }) && ok;
    ok = SameList(a.triColors, b.triColors, "triangle colours", i, SameColor) && ok;
    return SameBits(a.autoSmoothAngle, b.autoSmoothAngle, "autoSmoothAngle", i) && ok;
}

bool SameSkin(const SkinData& a, uint64_t h, uint64_t k, int i) {
    std::vector<Joints> j(a.joints.size() + 1);
    std::vector<Weights> w(a.weights.size() + 1);
    const uint64_t n = okay_mesh_copy_skin(h, k, j.data(), j.size(), w.data(), w.size());
    if (!SameInt((long long)a.joints.size(), (long long)n, "skin size", i)) return false;
    for (size_t v = 0; v < n; ++v)
        for (int q = 0; q < 4; ++q)
            if (!SameInt(a.joints[v][q], j[v][q], "skin joint", i) || !SameBits(a.weights[v][q], w[v][q], "skin weight", i))
                return false;
    return true;
}

// ---------------------------------------------------------------------------------------------- matrices

// A rotation: a random unit quaternion (no sine or cosine, whose last bits differ between platforms and would change
// the counts this prints).
Quat RandomRotation() {
    const float x = rnd.Range(-1, 1), y = rnd.Range(-1, 1), z = rnd.Range(-1, 1), w = rnd.Range(-1, 1);
    return Quat{x, y, z, w}.Normalized();
}
// A rotation about the X axis by at most 90 degrees either way: the half angle's cosine and sine from t = tan(angle / 4).
Quat RandomRotationX() {
    const float t = rnd.Range(-0.4142f, 0.4142f), d = 1.0f + t * t;
    return Quat{2.0f * t / d, 0.0f, 0.0f, (1.0f - t * t) / d};
}

Mat4 RandomMatrix() {
    Mat4 m;
    switch (rnd.Below(5)) {
    case 0: for (float& f : m.m) f = rnd.Range(-3.0f, 3.0f); break;
    case 1: {
        const Vec3 t = RV(10.0f);
        const Quat q = RandomRotation();
        m = Mat4::TRS(t, q, Vec3{rnd.Range(-3, 3), rnd.Range(-3, 3), rnd.Range(-3, 3)});
        break;
    }
    case 2: for (float& f : m.m) f = rnd.Range(-1.0f, 1.0f) * 0.0001f; break;   // tiny but well formed or not
    case 3: {   // singular: two equal columns
        for (float& f : m.m) f = rnd.Range(-3.0f, 3.0f);
        for (int r = 0; r < 4; ++r) m.m[4 + r] = m.m[r];
        break;
    }
    default: {
        const Vec3 t = RV(5.0f);
        m = Mat4::TRS(t, RandomRotationX(), Vec3{1, 1, 1});
        m.m[3] = rnd.Range(-0.2f, 0.2f);
        break;
    }
    }
    return m;
}

int g_libmReruns = 0;

// The C++ value once with the C library's tangent; when it differs, again with the correctly rounded one.
template <class F, class S>
bool WithRerun(F cpp, S same) {
    if (same(cpp(), true)) return true;
    g_roundedLibm = true;
    const bool ok = same(cpp(), false);
    g_roundedLibm = false;
    if (ok) ++g_libmReruns;
    return ok;
}
bool MatEqual(const Mat4& a, const Mat4& b) {
    return std::memcmp(a.m, b.m, sizeof(a.m)) == 0;
}

int CompareMatrices(int& count) {
    int bad = 0;
    for (int i = 0; i < 40000; ++i, ++count) {
        const Mat4 a = RandomMatrix(), b = RandomMatrix();
        Mat4 o;
        okay_mesh_multiply(a, b, &o);
        bool ok = SameMat(a * b, o, "product", i);
        okay_mesh_inverse(a, &o);
        ok = SameMat(a.Inverse(), o, "Inverse", i) && ok;
        okay_mesh_transpose(a, &o);
        ok = SameMat(a.Transpose(), o, "Transpose", i) && ok;
        const Vec3 p = rnd.OneIn(10) ? Vec3{0, 0, 0} : RV(10.0f);
        ok = SameVec3(a.MultiplyPoint(p), okay_mesh_multiply_point(a, p), "MultiplyPoint", i) && ok;
        ok = SameVec3(a.MultiplyVector(p), okay_mesh_multiply_vector(a, p), "MultiplyVector", i) && ok;
        const Vec3 q = rnd.OneIn(10) ? RV(0.000001f) : RV(5.0f);
        ok = SameVec3(q.Normalized(), okay_mesh_normalized(q), "Normalized", i) && ok;
        // Views: along up, against up, no direction, any.
        const Vec3 eye = RV(20.0f);
        Vec3 center = eye + RV(10.0f), up = rnd.OneIn(4) ? RV(1.0f) : Vec3{0, 1, 0};
        switch (rnd.Below(6)) {
        case 0: center = eye + Vec3{0, rnd.Range(0.5f, 5.0f), 0}; break;
        case 1: center = eye - Vec3{0, rnd.Range(0.5f, 5.0f), 0}; break;
        case 2: center = eye; break;
        case 3: center = eye + Vec3{0, 0, rnd.Range(1, 5)}; up = Vec3{0, 0, 1}; break;
        default: break;
        }
        okay_mesh_look_at(eye, center, up, &o);
        ok = SameMat(Mat4::LookAt(eye, center, up), o, "LookAt", i) && ok;
        const float fov = rnd.OneIn(20) ? rnd.Range(0.01f, 1.0f) : rnd.Range(1.0f, 179.0f);
        const float aspect = rnd.Range(0.2f, 4.0f), zn = rnd.Range(0.01f, 2.0f), zf = rnd.Range(3.0f, 1000.0f);
        okay_mesh_perspective(fov, aspect, zn, zf, &o);
        ok = WithRerun([&] { return Mat4::Perspective(fov, aspect, zn, zf); },
                       [&](const Mat4& c, bool first) { return first ? MatEqual(c, o) : SameMat(c, o, "Perspective", i); }) && ok;
        // OcclusionBuffer::SetCamera on both sides.
        OcclusionBuffer ob(8, 8);
        const uint64_t h = okay_occlusion_create(8, 8);
        okay_occlusion_set_camera(h, eye, center, up, fov, aspect, zn, zf);
        okay_occlusion_view_projection(h, &o);
        ok = WithRerun([&] { ob.SetCamera(eye, center, up, fov, aspect, zn, zf); return ob.ViewProjection(); },
                       [&](const Mat4& c, bool first) { return first ? MatEqual(c, o) : SameMat(c, o, "SetCamera", i); }) && ok;
        okay_occlusion_destroy(h);
        if (!ok) ++bad;
    }
    return bad;
}

// ---------------------------------------------------------------------------------------------- meshes

struct Made {
    Mesh mesh;
    SkinData skin;
};

void Attributes(Made& md, bool uv, bool cornerUV, bool normals, bool colours, bool skin) {
    Mesh& m = md.mesh;
    const int nv = int(m.vertices.size()), nt = m.TriangleCount();
    if (uv && m.uvs.size() != m.vertices.size()) {
        m.uvs.clear();
        for (const Vec3& v : m.vertices) m.uvs.push_back(Vec2{v.x * 0.25f + 0.5f, v.z * 0.25f + 0.5f});
    }
    if (uv && rnd.OneIn(3))   // small UV steps around the simplifier's 1e-4 tolerance between welded copies
        for (Vec2& t : m.uvs)
            if (rnd.OneIn(4)) t = Vec2{t.x + rnd.Range(-0.0015f, 0.0015f), t.y + rnd.Range(-0.0015f, 0.0015f)};
    if (!uv) m.uvs.clear();
    if (cornerUV) {
        m.cornerUVs.clear();
        for (int t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k) {
                const int v = m.triangles[t * 3 + k];
                const Vec2 base = (v >= 0 && v < nv && !m.uvs.empty()) ? m.uvs[v] : Vec2{0.1f * float(k), 0.2f};
                // Some corners split: across in x, in y or both, or by steps near SplitCornerUVs' 1e-6.
                Vec2 c = base;
                switch (rnd.Below(10)) {
                case 0: c.x += 0.5f; break;
                case 1: c.y += 0.5f; break;
                case 2: c = Vec2{base.x + rnd.Range(-3e-6f, 3e-6f), base.y + rnd.Range(-3e-6f, 3e-6f)}; break;
                default: break;
                }
                m.cornerUVs.push_back(c);
            }
    }
    if (normals && m.normals.size() != m.vertices.size()) {
        m.normals.clear();
        for (int v = 0; v < nv; ++v) m.normals.push_back(rnd.OneIn(8) ? RV(1.0f) : Vec3{0, 1, 0});
    }
    if (!normals) m.normals.clear();
    if (colours)
        for (int t = 0; t < nt; ++t) m.triColors.push_back(Color{rnd.Range(0, 1), rnd.Range(0, 1), rnd.Range(0, 1), 1.0f});
    if (skin) {
        const int nj = rnd.OneIn(10) ? nv + 1 : nv;   // now and then the wrong size
        for (int v = 0; v < nj; ++v) {
            Joints j{{int(rnd.Below(6)), int(rnd.Below(6)), int(rnd.Below(6)), int(rnd.Below(6))}};
            Weights w{{rnd.Range(0, 1), rnd.Range(0, 1), rnd.OneIn(2) ? 0.0f : rnd.Range(0, 1), 0.0f}};
            if (v > 0 && rnd.OneIn(2)) { j = md.skin.joints.back(); w = md.skin.weights.back(); }   // smooth regions
            md.skin.joints.push_back(j);
            md.skin.weights.push_back(w);
        }
    }
}

// Sine and cosine for making inputs, with only + - * / in double (so the same bits on every platform, where the C
// library's sinf and cosf differ in the last bit): the angle less a whole number of turns, then the Taylor series.
float Sin(float a) {
    const double turn = 6.283185307179586;
    double x = double(a);
    const double k = x / turn;
    x -= turn * double((long long)(k < 0 ? k - 0.5 : k + 0.5));
    double term = x, sum = x;
    for (int n = 1; n < 14; ++n) {
        term *= -x * x / double((2 * n) * (2 * n + 1));
        sum += term;
    }
    return float(sum);
}
float Cos(float a) { return Sin(float(double(a) + 1.5707963267948966)); }

Made Grid() {
    Made md;
    const int nx = rnd.Between(1, 24), nz = rnd.Between(1, 24);
    const float bump = rnd.OneIn(3) ? 0.0f : rnd.Range(0.0f, 0.5f);
    for (int z = 0; z <= nz; ++z)
        for (int x = 0; x <= nx; ++x) {
            const float fx = float(x) / float(nx) * 4.0f - 2.0f, fz = float(z) / float(nz) * 4.0f - 2.0f;
            md.mesh.vertices.push_back(Vec3{fx, bump * Sin(fx * 2.0f) * Cos(fz * 1.5f) + (rnd.OneIn(10) ? rnd.Range(-0.05f, 0.05f) : 0.0f), fz});
        }
    for (int z = 0; z < nz; ++z)
        for (int x = 0; x < nx; ++x) {
            const int a = z * (nx + 1) + x, b = a + 1, c = a + nx + 1, d = c + 1;
            md.mesh.triangles.insert(md.mesh.triangles.end(), {a, c, b, b, c, d});
        }
    return md;
}

Made Sphere() {
    Made md;
    const int lat = rnd.Between(3, 16), lon = rnd.Between(3, 20);
    const float r = rnd.Range(0.5f, 3.0f);
    for (int i = 0; i <= lat; ++i)
        for (int j = 0; j <= lon; ++j) {   // the last column repeats the first: a UV seam
            const float th = 3.14159265f * float(i) / float(lat), ph = 6.2831853f * float(j) / float(lon);
            md.mesh.vertices.push_back(Vec3{r * Sin(th) * Cos(ph), r * Cos(th), r * Sin(th) * Sin(ph)});
            md.mesh.uvs.push_back(Vec2{float(j) / float(lon), float(i) / float(lat)});
            md.mesh.normals.push_back(Vec3{Sin(th) * Cos(ph), Cos(th), Sin(th) * Sin(ph)});
        }
    for (int i = 0; i < lat; ++i)
        for (int j = 0; j < lon; ++j) {
            const int a = i * (lon + 1) + j, b = a + 1, c = a + lon + 1, d = c + 1;
            md.mesh.triangles.insert(md.mesh.triangles.end(), {a, b, c, b, d, c});
        }
    return md;
}

Made Cube() {
    Made md;
    const float s = rnd.Range(0.5f, 2.0f);
    const int n = rnd.Between(1, 5);   // each face an n x n grid of its own vertices
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int f = 0; f < 6; ++f) {
        const Vec3 nrm = axes[f / 2] * (f % 2 ? -1.0f : 1.0f);
        const Vec3 u = axes[(f / 2 + 1) % 3], v = Vec3::Cross(nrm, u);
        const int base = int(md.mesh.vertices.size());
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) {
                const float fx = float(x) / float(n) * 2.0f - 1.0f, fy = float(y) / float(n) * 2.0f - 1.0f;
                md.mesh.vertices.push_back((nrm + u * fx + v * fy) * s);
                md.mesh.uvs.push_back(Vec2{float(x) / float(n), float(y) / float(n)});
                md.mesh.normals.push_back(nrm);
            }
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int a = base + y * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
                md.mesh.triangles.insert(md.mesh.triangles.end(), {a, b, c, b, d, c});
            }
    }
    return md;
}

Made Soup(bool badIndices) {
    Made md;
    const int nv = rnd.Between(3, 14), nt = rnd.Between(1, 40);
    for (int v = 0; v < nv; ++v) {
        Vec3 p = RV(2.0f);
        if (v > 0 && rnd.OneIn(6)) p = md.mesh.vertices[0];                          // the same place
        else if (v > 0 && rnd.OneIn(5)) p = md.mesh.vertices[0] + RV(0.0006f);       // near it (1/2048 is 0.00049)
        md.mesh.vertices.push_back(p);
    }
    for (int t = 0; t < nt * 3; ++t)
        md.mesh.triangles.push_back(badIndices && rnd.OneIn(20) ? rnd.Between(-2, nv + 2) : rnd.Between(0, nv - 1));
    if (rnd.OneIn(4)) md.mesh.triangles.push_back(0);   // a stray index
    return md;
}

Made RandomMesh(bool badIndices) {
    Made md;
    switch (rnd.Below(5)) {
    case 0: md = Sphere(); break;
    case 1: md = Cube(); break;
    case 2: md = Soup(badIndices); break;
    default: md = Grid(); break;
    }
    const bool uv = !md.mesh.uvs.empty() ? !rnd.OneIn(4) : rnd.OneIn(2);
    const bool normals = !md.mesh.normals.empty() ? !rnd.OneIn(4) : rnd.OneIn(3);
    // No skin with corner UVs: the C++ splits the corners into new vertices and then reads the skin at those new
    // vertices, past its end (MeshSimplify.cpp Build; the port stops with an index error there instead).
    const bool cornerUV = rnd.OneIn(6);
    const bool colors = rnd.OneIn(3);
    const bool skin = !cornerUV && rnd.OneIn(4);
    Attributes(md, uv, cornerUV, normals, colors, skin);
    if (rnd.OneIn(3)) {   // move it all somewhere
        const Vec3 off = RV(50.0f);
        for (Vec3& v : md.mesh.vertices) v = v + off;
    }
    md.mesh.name = rnd.OneIn(4) ? std::string() : "mesh" + std::to_string(rnd.Below(100));
    md.mesh.autoSmoothAngle = rnd.OneIn(3) ? rnd.Range(0, 60) : 0.0f;
    return md;
}

SimplifyOptions RandomOptions() {
    SimplifyOptions o;
    if (rnd.OneIn(5)) return o;
    o.targetRatio = rnd.OneIn(8) ? rnd.Range(-0.2f, 1.2f) : rnd.Range(0.0f, 1.0f);
    o.targetTriangles = rnd.OneIn(4) ? rnd.Between(0, 300) : -1;
    o.maxError = rnd.OneIn(4) ? rnd.Range(0.0f, 0.3f) : -1.0f;
    o.boundaryWeight = rnd.Range(0.0f, 64.0f);
    o.seamWeight = rnd.Range(0.0f, 16.0f);
    o.uvWeight = rnd.Range(0.0f, 0.1f);
    o.lockBoundary = rnd.OneIn(4);
    o.lockSeams = rnd.OneIn(4);
    o.optimalPosition = !rnd.OneIn(4);
    o.weldTolerance = rnd.OneIn(4) ? rnd.Range(0.0f, 0.05f) : 1e-5f;
    o.minNormalDot = rnd.Range(-0.5f, 0.9f);
    o.minTriangles = rnd.Between(0, 20);
    o.skinPolicy = rnd.OneIn(6) ? SkinPolicy::Refuse : SkinPolicy::Preserve;
    o.skinTolerance = rnd.Range(0.0f, 1.0f);
    return o;
}
COptions ToC(const SimplifyOptions& o) {
    return COptions{o.targetRatio, o.targetTriangles, o.maxError, o.boundaryWeight, o.seamWeight, o.uvWeight,
                    o.lockBoundary, o.lockSeams, o.optimalPosition, o.weldTolerance, o.minNormalDot, o.minTriangles,
                    int32_t(o.skinPolicy), o.skinTolerance};
}

struct MeshStats {
    int meshes = 0, bad = 0, chains = 0, chainBad = 0, mesh2 = 0, mesh2Bad = 0;
    long long trianglesIn = 0, trianglesOut = 0, collapses = 0, levels = 0, notes = 0, skinned = 0;
};

void CompareSimplify(MeshStats& st) {
    std::vector<char> note(256);
    for (int i = 0; i < 1500; ++i) {
        Made md = RandomMesh(true);
        SimplifyOptions opt = RandomOptions();
        if (!md.skin.joints.empty()) opt.skin = &md.skin;
        const SimplifyResult a = SimplifyMesh(md.mesh, opt);
        CSimplifyInfo b{};
        const uint64_t h = okay_mesh_simplify(ToC(md.mesh), ToC(opt), md.skin.joints.data(), md.skin.joints.size(),
                                              md.skin.weights.data(), md.skin.weights.size(), &b);
        bool ok = SameMesh(a.mesh, ReadMesh(h, 0), i);
        ok = SameSkin(a.skin, h, 0, i) && ok;
        ok = SameInt(a.trianglesBefore, b.trianglesBefore, "trianglesBefore", i) && ok;
        ok = SameInt(a.trianglesAfter, b.trianglesAfter, "trianglesAfter", i) && ok;
        ok = SameInt(a.verticesBefore, b.verticesBefore, "verticesBefore", i) && ok;
        ok = SameInt(a.verticesAfter, b.verticesAfter, "verticesAfter", i) && ok;
        ok = SameInt(a.collapses, b.collapses, "collapses", i) && ok;
        ok = SameBits(a.error, b.error, "error", i) && ok;
        ok = SameInt(a.reachedTarget, b.reachedTarget, "reachedTarget", i) && ok;
        ok = SameInt(a.skinned, b.skinned, "skinned", i) && ok;
        ok = SameInt(a.skinSupported, b.skinSupported, "skinSupported", i) && ok;
        const uint64_t nn = okay_mesh_note(h, note.data(), note.size());
        ok = SameInt(a.note == std::string(note.data(), nn), 1, "note", i) && ok;
        okay_mesh_destroy(h);
        ok = SameBits(MeshSurfaceArea(md.mesh), okay_mesh_surface_area(ToC(md.mesh)), "MeshSurfaceArea", i) && ok;
        st.trianglesIn += a.trianglesBefore;
        st.trianglesOut += a.trianglesAfter;
        st.collapses += a.collapses;
        st.notes += a.note.empty() ? 0 : 1;
        st.skinned += a.skinned ? 1 : 0;
        ++st.meshes;
        if (!ok) ++st.bad;
    }
}

void CompareChains(MeshStats& st) {
    for (int i = 0; i < 300; ++i) {
        Made md = RandomMesh(true);
        LodChainOptions opt;
        opt.base = RandomOptions();
        if (!md.skin.joints.empty()) opt.base.skin = &md.skin;
        opt.fovYDeg = rnd.OneIn(10) ? rnd.Range(-5.0f, 1.0f) : rnd.Range(20.0f, 120.0f);
        opt.viewportHeightPx = rnd.Range(100.0f, 2160.0f);
        opt.pixelError = rnd.OneIn(10) ? 0.0f : rnd.Range(0.1f, 4.0f);
        opt.objectSize = rnd.OneIn(3) ? rnd.Range(0.5f, 10.0f) : -1.0f;
        std::vector<float> ratios;
        const int nl = rnd.Between(0, 5);
        float r = 1.0f;
        for (int k = 0; k < nl; ++k) {
            ratios.push_back(rnd.OneIn(6) ? rnd.Range(-0.2f, 1.5f) : r);
            r *= rnd.Range(0.3f, 0.8f);
        }
        const float cull = rnd.Range(-0.1f, 0.2f);
        const CChainOptions co{ToC(opt.base), opt.fovYDeg, opt.viewportHeightPx, opt.pixelError, opt.objectSize};
        CChainInfo info{};
        std::vector<CLevel> lv(8);
        std::vector<CLodLevel> gl(8);
        const uint64_t h = okay_mesh_lod_chain(ToC(md.mesh), ratios.data(), ratios.size(), co, md.skin.joints.data(),
                                               md.skin.joints.size(), md.skin.weights.data(), md.skin.weights.size(),
                                               cull, &info, lv.data(), lv.size(), gl.data(), gl.size());
        auto same = [&](const LodChain& c, bool quiet) {
            const LodGroup g = MakeLodGroup(c, cull);
            auto bits = [&](float x, float y, const char* w) {
                return quiet ? std::memcmp(&x, &y, 4) == 0 : SameBits(x, y, w, i);
            };
            auto ints = [&](long long x, long long y, const char* w) { return quiet ? x == y : SameInt(x, y, w, i); };
            bool ok = bits(c.objectSize, info.objectSize, "objectSize") && ints(c.skinSupported, info.skinSupported, "chain skin");
            ok = ok && bits(g.size, info.groupSize, "group size") && bits(g.cullScreenHeight, info.groupCull, "group cull");
            ok = ok && ints((long long)c.levels.size() * 2, (long long)okay_mesh_mesh_count(h), "levels");
            for (size_t k = 0; ok && k < c.levels.size(); ++k) {
                const LodMeshLevel& x = c.levels[k];
                const CLevel& y = lv[k];
                ok = bits(x.ratio, y.ratio, "ratio") && ints(x.triangles, y.triangles, "level triangles") &&
                     bits(x.error, y.error, "level error") && bits(x.switchDistance, y.switchDistance, "switchDistance") &&
                     bits(x.switchScreenHeight, y.switchScreenHeight, "switchScreenHeight") &&
                     ints(x.reachedTarget, y.reachedTarget, "level reached");
                const LodLevel& gx = g.levels[k];
                ok = ok && bits(gx.screenHeight, gl[k].screenHeight, "group level height") &&
                     ints(gx.meshIndex, gl[k].meshIndex, "group mesh index") && ints(gx.triangles, gl[k].triangles, "group triangles");
                ok = ok && ints(gx.name == ReadMesh(h, c.levels.size() + k).name, 1, "group level name");
            }
            return ok;
        };
        // The numbers (the switch distances use the tangent) with the rerun; the meshes, which do not, in full below.
        const bool ok = WithRerun([&] { return GenerateLodChain(md.mesh, ratios, opt); },
                                  [&](const LodChain& c, bool first) { return same(c, first); });
        const bool meshes = [&] {
            const LodChain c = GenerateLodChain(md.mesh, ratios, opt);
            for (size_t k = 0; k < c.levels.size(); ++k)
                if (!SameMesh(c.levels[k].mesh, ReadMesh(h, k), i) || !SameSkin(c.levels[k].skin, h, k, i)) return false;
            return true;
        }();
        okay_mesh_destroy(h);
        st.levels += (long long)ratios.size();
        ++st.chains;
        if (!ok || !meshes) ++st.chainBad;
    }
}

void CompareMeshOps(MeshStats& st) {
    for (int i = 0; i < 1500; ++i) {
        Made md = RandomMesh(false);   // ComputeSmoothNormals does not check indices
        if (rnd.OneIn(2) && md.mesh.cornerUVs.empty()) Attributes(md, !md.mesh.uvs.empty(), true, !md.mesh.normals.empty(), false, false);
        uint64_t h = okay_mesh_split_corner_uvs(ToC(md.mesh));
        bool ok = SameMesh(md.mesh.SplitCornerUVs(), ReadMesh(h, 0), i);
        okay_mesh_destroy(h);
        Mesh m = md.mesh;
        m.ComputeSmoothNormals();
        h = okay_mesh_smooth_normals(ToC(md.mesh));
        ok = SameMesh(m, ReadMesh(h, 0), i) && ok;
        okay_mesh_destroy(h);
        ++st.mesh2;
        if (!ok) ++st.mesh2Bad;
    }
}

// ---------------------------------------------------------------------------------------------- merges

struct MergeStats {
    int merges = 0, bad = 0, plans = 0, planBad = 0;
    long long vertices = 0, skipped = 0, merged = 0;
};

bool SameMerge(const MergeResult& a, uint64_t h, uint64_t k, int i) {
    bool ok = SameMesh(a.mesh, ReadMesh(h, k), i);
    CMergeInfo info{};
    std::vector<int32_t> fv(a.firstVertex.size() + 1), ft(a.firstTriangle.size() + 1);
    okay_mesh_merge_info(h, k, &info, fv.data(), fv.size(), ft.data(), ft.size());
    ok = SameInt(a.batchIndex, info.batchIndex, "batchIndex", i) && ok;
    ok = SameInt(a.skipped, info.skipped, "skipped", i) && ok;
    if (SameInt((long long)a.firstVertex.size(), (long long)info.inputs, "inputs", i))
        for (size_t q = 0; q < a.firstVertex.size(); ++q)
            ok = SameInt(a.firstVertex[q], fv[q], "firstVertex", i) && SameInt(a.firstTriangle[q], ft[q], "firstTriangle", i) && ok;
    else
        ok = false;
    return ok;
}

std::vector<Made> MeshLibrary() {
    std::vector<Made> lib;
    const int n = rnd.Between(0, 6);
    for (int k = 0; k < n; ++k) {
        Made md = RandomMesh(false);
        // Bad indices only where normals exist (a mesh without them gets smooth normals, which read every index).
        if (!md.mesh.normals.empty() && rnd.OneIn(4)) md.mesh.triangles[0] = int(md.mesh.vertices.size()) + 3;
        if (rnd.OneIn(10)) md.mesh.vertices.clear();          // empty: skipped
        if (rnd.OneIn(10)) md.mesh.triangles.resize(2);       // fewer than 3 indices: skipped
        lib.push_back(md);
    }
    return lib;
}

void CompareMerges(MergeStats& st) {
    for (int i = 0; i < 800; ++i) {
        const std::vector<Made> lib = MeshLibrary();
        std::vector<CMesh> cm;
        for (const Made& md : lib) cm.push_back(ToC(md.mesh));
        std::vector<MergeInput> in;
        std::vector<CMergeInput> cin;
        const int ni = rnd.Between(0, 8);
        for (int k = 0; k < ni; ++k) {
            const int id = lib.empty() || rnd.OneIn(8) ? -1 : rnd.Between(0, int(lib.size()) - 1);
            const Mat4 t = RandomMatrix();
            in.push_back(MergeInput{id >= 0 ? &lib[size_t(id)].mesh : nullptr, t});
            cin.push_back(CMergeInput{id, t});
        }
        const MergeResult a = MergeStaticMeshes(in);
        const uint64_t h = okay_mesh_merge(cm.data(), cm.size(), cin.data(), cin.size());
        const bool ok = SameMerge(a, h, 0, i);
        okay_mesh_destroy(h);
        st.vertices += (long long)a.mesh.vertices.size();
        st.skipped += a.skipped;
        ++st.merges;
        if (!ok) ++st.bad;
    }
    for (int i = 0; i < 400; ++i) {
        const std::vector<Made> lib = MeshLibrary();
        std::vector<CMesh> cm;
        for (const Made& md : lib) cm.push_back(ToC(md.mesh));
        std::vector<DrawItem> items;
        std::vector<CDrawItem> citems;
        std::vector<Mat4> transforms;
        const int n = rnd.Between(0, 60);
        for (int k = 0; k < n; ++k) {
            DrawItem it;
            it.id = k;
            it.meshId = rnd.Between(-1, int(lib.size()) + 1);
            it.materialId = rnd.Between(0, 2);
            it.stateKey = rnd.Below(2);
            it.transform = RandomMatrix();
            it.isStatic = !rnd.OneIn(4);
            it.transparent = rnd.OneIn(10);
            it.bounds.center = RV(20.0f);
            it.bounds.extents = Vec3{1, 1, 1};
            it.vertexCount = rnd.Between(0, 3000);
            it.triangleCount = rnd.Between(0, 2000);
            items.push_back(it);
            citems.push_back(CDrawItem{it.stateKey, it.id, it.meshId, it.materialId, it.isStatic, it.transparent,
                                       it.skinned, it.bounds, it.vertexCount, it.triangleCount});
            transforms.push_back(it.transform);
        }
        BatchOptions o;
        o.staticVertexBudget = rnd.OneIn(2) ? 65535 : rnd.Between(100, 8000);
        o.staticInstancingThreshold = rnd.Between(2, 40);
        const CBatchOptions co{o.enableInstancing, o.minInstances, o.maxInstancesPerBatch, o.mergeStatic,
                               o.staticVertexBudget, o.minMergeItems, o.staticInstancingThreshold, o.cameraPosition,
                               o.shaderChangeCost, o.materialChangeCost, o.meshChangeCost};
        const BatchPlan plan = PlanBatches(items, o);
        const std::vector<MergeResult> a = BuildMergedMeshes(plan, items, [&](int id) -> const Mesh* {
            return id >= 0 && id < int(lib.size()) ? &lib[size_t(id)].mesh : nullptr;
        });
        const uint64_t h = okay_mesh_build_merged(citems.data(), citems.size(), co, transforms.data(), transforms.size(),
                                                  cm.data(), cm.size());
        bool ok = SameInt((long long)a.size(), (long long)okay_mesh_mesh_count(h), "merged meshes", i);
        for (size_t k = 0; ok && k < a.size(); ++k) ok = SameMerge(a[k], h, k, i);
        okay_mesh_destroy(h);
        st.merged += (long long)a.size();
        ++st.plans;
        if (!ok) ++st.planBad;
    }
}

}  // namespace

int main() {
    int mats = 0;
    const int matBad = CompareMatrices(mats);
    ReportCount("matrices (product, Inverse, Transpose, MultiplyPoint, MultiplyVector, Normalized, LookAt, Perspective, SetCamera)",
                mats, matBad);
    MeshStats ms;
    CompareMeshOps(ms);
    ReportCount("SplitCornerUVs and ComputeSmoothNormals", ms.mesh2, ms.mesh2Bad);
    CompareSimplify(ms);
    std::printf("simplified: %lld triangles to %lld in %lld collapses; %lld skinned, %lld refused or mismatched\n",
                ms.trianglesIn, ms.trianglesOut, ms.collapses, ms.skinned, ms.notes);
    ReportCount("SimplifyMesh and MeshSurfaceArea", ms.meshes, ms.bad);
    CompareChains(ms);
    std::printf("LOD chains: %lld levels\n", ms.levels);
    ReportCount("GenerateLodChain and MakeLodGroup", ms.chains, ms.chainBad);
    MergeStats mg;
    CompareMerges(mg);
    std::printf("merges: %lld vertices, %lld inputs skipped; %lld merged meshes from plans\n", mg.vertices, mg.skipped,
                mg.merged);
    ReportCount("MergeStaticMeshes", mg.merges, mg.bad);
    ReportCount("BuildMergedMeshes", mg.plans, mg.planBad);
    if (TimingWanted()) std::fprintf(stderr, "C library tangent reruns: %d\n", g_libmReruns);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
