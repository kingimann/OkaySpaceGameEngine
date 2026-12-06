// The engine's portal visibility, software occlusion buffer and draw call batch planner (engine/src/Optimize/
// PortalCells.cpp, OcclusionBuffer.cpp, BatchPlanner.cpp) against their OkayScript ports (okayscript/engine/stream/
// portal_cells.okay, occlusion.okay, batch_planner.okay, through their *_c.okay C interfaces, compiled with
// `okayscript build --emit obj` and linked here). Every float must be the same bits, every list the same items in the
// same order.
//
// - Portals: FromViewProjection, ContainsPoint, IntersectsBounds, IntersectsSphere and ClipPolygon on random regions
//   and polygons; then random worlds of box rooms joined by rectangular and odd-shaped portals (some closed, some cells
//   overlapping), seen from random eyes (inside rooms, in doorways, outside every room) with random cameras and walk
//   limits: the cell found, the counters, the visible cells, every narrowed region's planes (per cell, in order),
//   CellVisible and BoundsVisible on random boxes, and FindCell on random points.
// - Occlusion: random buffers (1 x 1 up to 320 x 200) and cameras; occluders drawn as triangles, quads, boxes (with
//   rotated, scaled and mirrored model matrices) and meshes (with bad indices, with and without back-face culling),
//   compared after every occluder: every pixel's depth, the counters; then Test on random boxes (in front, behind, half
//   behind the camera, off screen, tiny, huge), Coverage, InverseDepthAt and the text picture; Resize, Clear and the
//   depth bias between rounds.
// - Batches: random draw lists (shared and distinct meshes, materials and states; static, transparent, skinned; sizes
//   0 to 300) under random options: every batch (kind, mesh, material, state, transparent, items in order, vertex and
//   triangle counts, bounds bits) and every statistic; DrawOrder with and without keepOpaqueOrder.
//
// The inputs are made without the C library's sine, cosine and tangent (whose last bits differ between platforms, and
// with them the counts this prints): the projection takes its focal value straight (Mat4::Perspective's f, without
// the tan), rotations are random unit quaternions, and the points on a circle come from the rational parametrization
// ((1 - t^2) / (1 + t^2), 2t / (1 + t^2)). LookAt and Normalized use only sqrt, which is correctly rounded everywhere.
// Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/Optimize/PortalCells.cpp"
#include "../../../engine/src/Optimize/OcclusionBuffer.cpp"
#include "../../../engine/src/Optimize/BatchPlanner.cpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::Bounds;
using okay::Mat4;
using okay::Quat;
using okay::Vec3;
using namespace okay::optimize;

struct PortalSummary {
    int32_t cameraCell;
    bool cameraOutside;
    int32_t portalsTested, portalsPassed, nodesVisited;
    bool truncated;
    int32_t visibleCount, regionCount;
};
// batch_planner.okay's own layouts.
struct CDrawItem {
    uint64_t stateKey;
    int32_t id, meshId, materialId;
    bool isStatic, transparent, skinned;
    Bounds bounds;
    int32_t vertexCount, triangleCount;
};
struct CBatchOptions {
    bool enableInstancing;
    int32_t minInstances, maxInstancesPerBatch;
    bool mergeStatic;
    int32_t staticVertexBudget, minMergeItems, staticInstancingThreshold;
    Vec3 cameraPosition;
    float shaderChangeCost, materialChangeCost, meshChangeCost;
};
struct CBatch {
    uint64_t stateKey;
    int32_t kind, meshId, materialId;
    bool transparent;
    int32_t first, count, vertexCount, triangleCount;
    Bounds bounds;
};
struct CBatchStats {
    int64_t triangles;
    int32_t items, drawCallsBefore, drawCallsAfter, singleBatches, instancedBatches, mergedBatches, instancedItems,
        mergedItems, shaderBefore, materialBefore, meshBefore, shaderAfter, materialAfter, meshAfter;
    float costBefore, costAfter;
};

extern "C" {
OKAY_C void okay_portal_from_view_projection(Mat4 m, VisPlane* out, uint64_t room);
OKAY_C bool okay_portal_contains_point(const VisPlane* p, uint64_t n, Vec3 q);
OKAY_C bool okay_portal_intersects_bounds(const VisPlane* p, uint64_t n, Bounds b);
OKAY_C bool okay_portal_intersects_sphere(const VisPlane* p, uint64_t n, Vec3 c, float r);
OKAY_C uint64_t okay_portal_clip_polygon(const Vec3* poly, uint64_t np, const VisPlane* p, uint64_t n, Vec3* out, uint64_t room);
OKAY_C uint64_t okay_portal_create();
OKAY_C void okay_portal_destroy(uint64_t h);
OKAY_C int32_t okay_portal_add_cell(uint64_t h, Bounds b);
OKAY_C int32_t okay_portal_add_portal(uint64_t h, int32_t a, int32_t b, const Vec3* poly, uint64_t n, bool open);
OKAY_C int32_t okay_portal_add_portal_rect(uint64_t h, int32_t a, int32_t b, Vec3 c, Vec3 hu, Vec3 hv, bool open);
OKAY_C void okay_portal_set_open(uint64_t h, int32_t portal, bool open);
OKAY_C int32_t okay_portal_find_cell(uint64_t h, Vec3 p);
OKAY_C void okay_portal_compute(uint64_t h, Vec3 eye, Mat4 vp, int32_t maxDepth, int32_t maxVisits, PortalSummary* s);
OKAY_C uint64_t okay_portal_visible_cells(uint64_t h, int32_t* out, uint64_t room);
OKAY_C uint64_t okay_portal_region_at(uint64_t h, uint64_t k, int32_t* cell, VisPlane* out, uint64_t room);
OKAY_C bool okay_portal_cell_visible(uint64_t h, int32_t cell);
OKAY_C bool okay_portal_bounds_visible(uint64_t h, int32_t cell, Bounds b);

OKAY_C uint64_t okay_occlusion_create(int32_t w, int32_t h);
OKAY_C void okay_occlusion_destroy(uint64_t h);
OKAY_C void okay_occlusion_resize(uint64_t h, int32_t w, int32_t hh);
OKAY_C void okay_occlusion_clear(uint64_t h);
OKAY_C void okay_occlusion_set_view_projection(uint64_t h, Mat4 vp);
OKAY_C void okay_occlusion_set_depth_bias(uint64_t h, float b);
OKAY_C void okay_occlusion_triangle(uint64_t h, Vec3 a, Vec3 b, Vec3 c);
OKAY_C void okay_occlusion_quad(uint64_t h, Vec3 a, Vec3 b, Vec3 c, Vec3 d);
OKAY_C void okay_occlusion_box(uint64_t h, Bounds box, Mat4 model);
OKAY_C void okay_occlusion_mesh(uint64_t h, const Vec3* v, uint64_t nv, const int32_t* t, uint64_t nt, Mat4 model, bool cull);
OKAY_C int32_t okay_occlusion_test(uint64_t h, Bounds box);
OKAY_C float okay_occlusion_inverse_depth_at(uint64_t h, int32_t x, int32_t y);
OKAY_C float okay_occlusion_coverage(uint64_t h);
OKAY_C void okay_occlusion_stats(uint64_t h, OcclusionStats* s);
OKAY_C uint64_t okay_occlusion_depths(uint64_t h, float* out, uint64_t room);
OKAY_C uint64_t okay_occlusion_to_ascii(uint64_t h, int32_t columns, int32_t rows, char* out, uint64_t room);

OKAY_C int64_t okay_batch_plan(const CDrawItem* items, uint64_t n, CBatchOptions opt, CBatch* batches, uint64_t nb,
                               int32_t* order, uint64_t no, CBatchStats* stats);
OKAY_C uint64_t okay_batch_draw_order(const CDrawItem* items, uint64_t n, Vec3 cam, bool keep, int32_t* out, uint64_t room);
}

namespace {

InputRandom rnd(0x0B7A1C0DE5ULL);

Vec3 RV(float s) { return Vec3{rnd.Range(-s, s), rnd.Range(-s, s), rnd.Range(-s, s)}; }

bool SameInt(long long a, long long b, const char* what, int i) { return SameIntShown(a, b, what, i); }
bool SamePlane(const VisPlane& a, const VisPlane& b, const char* what, int i) {
    bool ok = SameVec3(a.n, b.n, what, i);
    return SameBits(a.d, b.d, what, i) && ok;
}
bool SameBox(const Bounds& a, const Bounds& b, const char* what, int i) {
    bool ok = SameVec3(a.center, b.center, what, i);
    return SameVec3(a.extents, b.extents, what, i) && ok;
}

// Mat4::Perspective with its focal value f = 1 / tan(fov / 2) given (0.58 to 5.7: a field of view of about 120 to 20
// degrees), so no tan is called.
Mat4 Projection(float f, float aspect, float zNear, float zFar) {
    Mat4 r;
    for (int i = 0; i < 16; ++i) r.m[i] = 0.0f;
    r.at(0, 0) = f / aspect;
    r.at(1, 1) = f;
    r.at(2, 2) = (zFar + zNear) / (zNear - zFar);
    r.at(2, 3) = -1.0f;
    r.at(3, 2) = (2.0f * zFar * zNear) / (zNear - zFar);
    return r;
}
Mat4 CameraAt(const Vec3& eye, const Vec3& target) {
    const Vec3 up = rnd.OneIn(5) ? RV(1.0f) : Vec3{0, 1, 0};
    const float f = rnd.Range(0.58f, 5.7f), aspect = rnd.Range(0.5f, 2.5f), zNear = rnd.Range(0.05f, 2.0f);
    return Projection(f, aspect, zNear, rnd.Range(10.0f, 400.0f)) * Mat4::LookAt(eye, target, up);
}
// A rotation: a random unit quaternion (no sine or cosine).
Quat RandomRotation() {
    const float x = rnd.Range(-1, 1), y = rnd.Range(-1, 1), z = rnd.Range(-1, 1), w = rnd.Range(-1, 1);
    return Quat{x, y, z, w}.Normalized();
}
// A rotation about the X axis by at most 90 degrees either way: the half angle's cosine and sine from t = tan(angle / 4).
Quat RandomRotationX() {
    const float t = rnd.Range(-0.4142f, 0.4142f), d = 1.0f + t * t;
    return Quat{2.0f * t / d, 0.0f, 0.0f, (1.0f - t * t) / d};
}
Mat4 RandomCamera(const Vec3& eye) {
    Vec3 target = eye + RV(10.0f);
    if (rnd.OneIn(10)) target = eye + Vec3{0, rnd.Range(1, 5), 0};   // looking straight up (LookAt's up falls back)
    return CameraAt(eye, target);
}
Mat4 RandomMatrix() {
    Mat4 m;
    for (float& f : m.m) f = rnd.Range(-2.0f, 2.0f);
    return m;
}
Bounds RandomBox(float spread, float size) {
    Bounds b;
    b.center = RV(spread);
    b.extents = Vec3{rnd.Range(0, size), rnd.Range(0, size), rnd.Range(0, size)};
    if (rnd.OneIn(30)) b.extents.y = -1.0f;   // empty
    return b;
}

// ---------------------------------------------------------------------------------------------------- portals

std::vector<VisPlane> RandomRegion() {
    std::vector<VisPlane> r;
    if (rnd.OneIn(3)) {
        r = ConvexRegion::FromViewProjection(RandomCamera(RV(5.0f))).planes;
    } else {
        const int n = rnd.Between(0, 8);
        for (int i = 0; i < n; ++i) {
            Vec3 nn = RV(1.0f);
            const float l = nn.Magnitude();
            if (l > 1e-3f) nn = nn * (1.0f / l);
            r.push_back(VisPlane{nn, rnd.Range(-3.0f, 3.0f)});
        }
    }
    return r;
}
std::vector<Vec3> RandomPolygon() {
    std::vector<Vec3> p;
    const int n = rnd.Between(rnd.OneIn(10) ? 0 : 3, 8);
    const Vec3 c = RV(4.0f), u = RV(3.0f), v = RV(3.0f);
    for (int i = 0; i < n; ++i) {   // around the circle in order: x from -1 to 1 gives t = x / (1 - x^2) from -inf to inf
        const float x = -1.0f + float(2 * i + 1) / float(n), t = x / (1.0f - x * x), d = 1.0f + t * t;
        p.push_back(c + u * ((1.0f - t * t) / d) + v * (2.0f * t / d));
    }
    return p;
}

int ComparePortalPieces(int& count) {
    int bad = 0;
    std::vector<Vec3> out(64);
    for (int i = 0; i < 30000; ++i, ++count) {
        bool ok = true;
        {   // the six planes of a matrix (cameras and arbitrary matrices, zero rows included)
            Mat4 m = rnd.OneIn(2) ? RandomCamera(RV(20.0f)) : RandomMatrix();
            if (rnd.OneIn(20)) for (int k = 0; k < 4; ++k) m.m[k * 4] = m.m[k * 4 + 3];   // a degenerate plane
            const std::vector<VisPlane> a = ConvexRegion::FromViewProjection(m).planes;
            VisPlane b[6];
            okay_portal_from_view_projection(m, b, 6);
            for (int k = 0; k < 6; ++k) ok = SamePlane(a[size_t(k)], b[k], "FromViewProjection", i) && ok;
        }
        ConvexRegion reg;
        reg.planes = RandomRegion();
        const VisPlane* rp = reg.planes.data();
        const uint64_t rn = reg.planes.size();
        const Vec3 p = RV(5.0f);
        const Bounds bx = RandomBox(5.0f, 3.0f);
        const float r = rnd.Range(-1.0f, 3.0f);
        ok = SameInt(reg.ContainsPoint(p), okay_portal_contains_point(rp, rn, p), "ContainsPoint", i) && ok;
        ok = SameInt(reg.IntersectsBounds(bx), okay_portal_intersects_bounds(rp, rn, bx), "IntersectsBounds", i) && ok;
        ok = SameInt(reg.IntersectsSphere(p, r), okay_portal_intersects_sphere(rp, rn, p, r), "IntersectsSphere", i) && ok;
        const std::vector<Vec3> poly = RandomPolygon();
        const std::vector<Vec3> ca = ClipPolygon(poly, reg);
        const uint64_t cn = okay_portal_clip_polygon(poly.data(), poly.size(), rp, rn, out.data(), out.size());
        if (SameInt((long long)ca.size(), (long long)cn, "ClipPolygon count", i))
            for (size_t k = 0; k < ca.size(); ++k) ok = SameVec3(ca[k], out[k], "ClipPolygon", i) && ok;
        else
            ok = false;
        if (!ok) ++bad;
    }
    return bad;
}

struct PortalStats {
    int worlds = 0, views = 0, bad = 0;
    long long visible = 0, regions = 0, planes = 0, outside = 0, truncated = 0, doorway = 0;
};

// A grid of box rooms (nx by nz, one or two floors), doors between neighbours, a few odd portals and overlaps.
void BuildWorld(PortalCells& a, uint64_t h, int w, int& bad) {
    const int nx = rnd.Between(1, 5), ny = rnd.Between(1, 2), nz = rnd.Between(1, 5);
    const float sx = rnd.Range(2.0f, 8.0f), sy = rnd.Range(2.5f, 4.0f), sz = rnd.Range(2.0f, 8.0f);
    auto id = [&](int x, int y, int z) { return (y * nz + z) * nx + x; };
    for (int y = 0; y < ny; ++y)
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                Bounds b;
                b.center = Vec3{(float(x) + 0.5f) * sx, (float(y) + 0.5f) * sy, (float(z) + 0.5f) * sz};
                b.extents = Vec3{sx * 0.5f, sy * 0.5f, sz * 0.5f};
                if (!SameInt(a.AddCell(b), okay_portal_add_cell(h, b), "AddCell", w)) ++bad;
            }
    if (rnd.OneIn(3)) {   // an overlapping smaller cell (FindCell picks the smallest)
        Bounds b;
        b.center = Vec3{sx * 0.5f, sy * 0.5f, sz * 0.5f};
        b.extents = Vec3{sx * 0.25f, sy * 0.25f, sz * 0.25f};
        if (!SameInt(a.AddCell(b), okay_portal_add_cell(h, b), "AddCell", w)) ++bad;
    }
    auto door = [&](int ca, int cb, Vec3 c, Vec3 hu, Vec3 hv) {
        const bool open = !rnd.OneIn(6);
        if (!SameInt(a.AddPortalRect(ca, cb, c, hu, hv, open), okay_portal_add_portal_rect(h, ca, cb, c, hu, hv, open),
                     "AddPortalRect", w))
            ++bad;
    };
    for (int y = 0; y < ny; ++y)
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                const float dw = rnd.Range(0.2f, 0.45f), dh = rnd.Range(0.2f, 0.45f);
                if (x + 1 < nx && !rnd.OneIn(5))
                    door(id(x, y, z), id(x + 1, y, z), Vec3{float(x + 1) * sx, (float(y) + 0.5f) * sy, (float(z) + rnd.Range(0.3f, 0.7f)) * sz},
                         Vec3{0, 0, sz * dw}, Vec3{0, sy * dh, 0});
                if (z + 1 < nz && !rnd.OneIn(5))
                    door(id(x, y, z), id(x, y, z + 1), Vec3{(float(x) + rnd.Range(0.3f, 0.7f)) * sx, (float(y) + 0.5f) * sy, float(z + 1) * sz},
                         Vec3{sx * dw, 0, 0}, Vec3{0, sy * dh, 0});
                if (y + 1 < ny && rnd.OneIn(2))
                    door(id(x, y, z), id(x, y + 1, z), Vec3{(float(x) + 0.5f) * sx, float(y + 1) * sy, (float(z) + 0.5f) * sz},
                         Vec3{sx * dw, 0, 0}, Vec3{0, 0, sz * dh});
            }
    // Odd portals: random outlines (some degenerate: all on a line, fewer than 3 points), bad cell ids.
    const int odd = rnd.Between(0, 3);
    const int cells = a.CellCount();
    for (int k = 0; k < odd; ++k) {
        std::vector<Vec3> poly = RandomPolygon();
        if (rnd.OneIn(4) && poly.size() >= 3) for (Vec3& v : poly) v = poly[0] + Vec3{1, 1, 1} * float(&v - &poly[0]);
        const int ca = rnd.Between(-1, cells), cb = rnd.Between(-1, cells);
        const bool open = !rnd.OneIn(4);
        if (!SameInt(a.AddPortal(ca, cb, poly, open), okay_portal_add_portal(h, ca, cb, poly.data(), poly.size(), open),
                     "AddPortal", w))
            ++bad;
    }
    if (a.PortalCount() > 0 && rnd.OneIn(3)) {
        const int p = rnd.Between(-1, a.PortalCount());
        const bool open = rnd.OneIn(2);
        a.SetPortalOpen(p, open);
        okay_portal_set_open(h, p, open);
    }
}

void ComparePortalWorlds(PortalStats& st) {
    std::vector<int32_t> cells(256);
    std::vector<VisPlane> planes(4096);
    for (int w = 0; w < 600; ++w) {
        PortalCells a;
        const uint64_t h = okay_portal_create();
        int bad = 0;
        BuildWorld(a, h, w, bad);
        for (int v = 0; v < 25; ++v) {
            const int id = w * 100 + v;
            // The eye: inside a room, in a doorway, on a portal's edge, or outside every room.
            Vec3 eye;
            const uint32_t kind = rnd.Below(8);
            if (kind == 0 && a.PortalCount() > 0) {
                const Portal& p = a.GetPortal(rnd.Between(0, a.PortalCount() - 1));
                Vec3 c{0, 0, 0};
                for (const Vec3& q : p.polygon) c += q;
                eye = c * (1.0f / float(p.polygon.size())) + RV(0.1f);
                if (rnd.OneIn(2) && p.polygon.size() >= 3) {
                    // Just inside or just outside one edge of the doorway (the inside-polygon tolerance), a little
                    // in front of or behind the portal's plane.
                    const size_t e = size_t(rnd.Between(0, int(p.polygon.size()) - 1));
                    const Vec3 q0 = p.polygon[e], q1 = p.polygon[(e + 1) % p.polygon.size()];
                    const Vec3 mid = (q0 + q1) * 0.5f;
                    Vec3 in = c * (1.0f / float(p.polygon.size())) - mid;
                    const float l = in.Magnitude();
                    if (l > 1e-6f) in = in * (1.0f / l);
                    Vec3 n = Vec3::Cross(q1 - q0, p.polygon[(e + 2) % p.polygon.size()] - q0);
                    const float nl = n.Magnitude();
                    if (nl > 1e-6f) n = n * (1.0f / nl);
                    const float across = rnd.Range(-0.001f, 0.001f), off = rnd.Range(-0.14f, 0.14f);
                    eye = mid + in * across + n * off;
                }
                ++st.doorway;
            } else if (kind == 1) {
                eye = RV(60.0f);
            } else {
                const Bounds& b = a.Cell(rnd.Between(0, a.CellCount() - 1)).bounds;
                eye = b.center + Vec3{b.extents.x * rnd.Range(-0.95f, 0.95f), b.extents.y * rnd.Range(-0.95f, 0.95f),
                                      b.extents.z * rnd.Range(-0.95f, 0.95f)};
            }
            Mat4 vp = RandomCamera(eye);
            if (a.PortalCount() > 0 && rnd.OneIn(2)) {   // looking at a doorway: the walk goes further
                const Portal& p = a.GetPortal(rnd.Between(0, a.PortalCount() - 1));
                if (!p.polygon.empty()) vp = CameraAt(eye, p.polygon[0] + RV(1.0f));
            }
            const int maxDepth = rnd.OneIn(5) ? rnd.Between(0, 3) : 32;
            const int maxVisits = rnd.OneIn(5) ? rnd.Between(1, 10) : 4096;
            const PortalVisibility va = a.ComputeVisibility(eye, vp, maxDepth, maxVisits);
            PortalSummary vb{};
            okay_portal_compute(h, eye, vp, maxDepth, maxVisits, &vb);
            bool ok = SameInt(va.cameraCell, vb.cameraCell, "cameraCell", id);
            ok = SameInt(va.cameraOutside, vb.cameraOutside, "cameraOutside", id) && ok;
            ok = SameInt(va.portalsTested, vb.portalsTested, "portalsTested", id) && ok;
            ok = SameInt(va.portalsPassed, vb.portalsPassed, "portalsPassed", id) && ok;
            ok = SameInt(va.nodesVisited, vb.nodesVisited, "nodesVisited", id) && ok;
            ok = SameInt(va.truncated, vb.truncated, "truncated", id) && ok;
            const uint64_t nv = okay_portal_visible_cells(h, cells.data(), cells.size());
            if (SameInt((long long)va.visibleCells.size(), (long long)nv, "visibleCells", id))
                for (size_t k = 0; k < nv; ++k) ok = SameInt(va.visibleCells[k], cells[k], "visibleCells", id) && ok;
            else
                ok = false;
            // Regions: the OkayScript list is in the order found; per cell that is the C++ order.
            std::vector<std::vector<std::vector<VisPlane>>> got(va.regions.size());
            long long total = 0;
            for (const auto& r : va.regions) total += (long long)r.size();
            ok = SameInt(total, vb.regionCount, "region count", id) && ok;
            for (int k = 0; k < vb.regionCount; ++k) {
                int32_t cell = -1;
                const uint64_t np = okay_portal_region_at(h, uint64_t(k), &cell, planes.data(), planes.size());
                if (cell >= 0 && size_t(cell) < got.size())
                    got[size_t(cell)].emplace_back(planes.begin(), planes.begin() + std::ptrdiff_t(np));
            }
            for (size_t c = 0; c < va.regions.size() && ok; ++c) {
                if (!SameInt((long long)va.regions[c].size(), (long long)got[c].size(), "regions per cell", id)) {
                    ok = false;
                    break;
                }
                for (size_t r = 0; r < got[c].size(); ++r) {
                    const std::vector<VisPlane>& pa = va.regions[c][r].planes;
                    if (!SameInt((long long)pa.size(), (long long)got[c][r].size(), "planes per region", id)) {
                        ok = false;
                        break;
                    }
                    for (size_t q = 0; q < pa.size(); ++q) ok = SamePlane(pa[q], got[c][r][q], "region plane", id) && ok;
                    st.planes += (long long)pa.size();
                }
            }
            for (int q = 0; q < 8; ++q) {
                const int cell = rnd.Between(-1, a.CellCount());
                const Bounds b = RandomBox(30.0f, 4.0f);
                ok = SameInt(va.CellVisible(cell), okay_portal_cell_visible(h, cell), "CellVisible", id) && ok;
                ok = SameInt(va.BoundsVisible(cell, b), okay_portal_bounds_visible(h, cell, b), "BoundsVisible", id) && ok;
                Vec3 p = RV(40.0f);
                if (!rnd.OneIn(3)) {
                    const int c = rnd.Between(0, a.CellCount() - 1);
                    p = a.Cell(c).bounds.center + RV(3.0f);
                }
                ok = SameInt(a.FindCell(p), okay_portal_find_cell(h, p), "FindCell", id) && ok;
            }
            st.visible += (long long)va.visibleCells.size();
            st.regions += total;
            st.outside += va.cameraOutside ? 1 : 0;
            st.truncated += va.truncated ? 1 : 0;
            ++st.views;
            if (!ok) ++bad;
        }
        okay_portal_destroy(h);
        ++st.worlds;
        if (bad) ++st.bad;
    }
}

// ---------------------------------------------------------------------------------------------------- occlusion

struct OccStats {
    int rounds = 0, bad = 0;
    long long occluders = 0, tests = 0, selfTests = 0, occluded = 0, visible = 0, offScreen = 0, nearClipped = 0, pixels = 0;
};

bool SameBuffer(const OcclusionBuffer& a, uint64_t h, int id) {
    static std::vector<float> d;
    d.resize(size_t(a.Width()) * size_t(a.Height()) + 1);
    const uint64_t n = okay_occlusion_depths(h, d.data(), d.size());
    if (!SameInt((long long)n, (long long)a.Width() * a.Height(), "depth count", id)) return false;
    for (int y = 0; y < a.Height(); ++y)
        for (int x = 0; x < a.Width(); ++x)
            if (!SameBits(a.InverseDepthAt(x, y), d[size_t(y) * size_t(a.Width()) + size_t(x)], "depth", id)) return false;
    OcclusionStats sb{};
    okay_occlusion_stats(h, &sb);
    const OcclusionStats& sa = a.Stats();
    bool ok = SameInt(sa.trianglesIn, sb.trianglesIn, "trianglesIn", id);
    ok = SameInt(sa.trianglesRasterized, sb.trianglesRasterized, "trianglesRasterized", id) && ok;
    ok = SameInt(sa.pixelsWritten, sb.pixelsWritten, "pixelsWritten", id) && ok;
    ok = SameInt(sa.queries, sb.queries, "queries", id) && ok;
    return SameInt(sa.occluded, sb.occluded, "occluded", id) && ok;
}

Mat4 RandomModel() {
    switch (rnd.Below(5)) {
    case 0: return Mat4::Identity();
    case 1: {   // mirrored
        const Vec3 t = RV(5.0f);
        return Mat4::TRS(t, RandomRotation(), Vec3{-1, 1, 1});
    }
    case 2: {   // a projective last row: MultiplyPoint divides by w
        const Vec3 t = RV(5.0f);
        Mat4 m = Mat4::TRS(t, RandomRotationX(), Vec3{1, 1, 1});
        m.m[3] = rnd.Range(-0.1f, 0.1f);
        return m;
    }
    default: {
        const Vec3 t = RV(8.0f);
        const Quat q = RandomRotation();
        return Mat4::TRS(t, q, Vec3{rnd.Range(0.2f, 3.0f), rnd.Range(0.2f, 3.0f), rnd.Range(0.2f, 3.0f)});
    }
    }
}

void CompareOcclusion(OccStats& st) {
    std::vector<char> text(70000);
    for (int round = 0; round < 1500; ++round) {
        const int W = rnd.OneIn(10) ? rnd.Between(1, 4) : rnd.Between(16, 320), H = rnd.OneIn(10) ? rnd.Between(1, 4) : rnd.Between(8, 200);
        OcclusionBuffer a(W, H);
        const uint64_t h = okay_occlusion_create(W, H);
        const Vec3 eye = RV(10.0f);
        Vec3 dir = RV(1.0f);
        if (dir.Magnitude() < 0.1f) dir = Vec3{0, 0, 1};
        dir = dir * (1.0f / dir.Magnitude());
        const Mat4 vp = rnd.OneIn(15) ? RandomMatrix() : CameraAt(eye, eye + dir * 10.0f);
        // Most things go in front of the camera, so that occluders hide test boxes; some anywhere.
        auto ahead = [&](float lo, float hi, float side) {
            if (rnd.OneIn(5)) return eye + RV(15.0f);
            const float along = rnd.Range(lo, hi);
            return eye + dir * along + RV(side);
        };
        a.SetViewProjection(vp);
        okay_occlusion_set_view_projection(h, vp);
        if (rnd.OneIn(2)) {
            const float bias = rnd.OneIn(2) ? -rnd.Range(0.0f, 0.05f) : rnd.Range(0.0f, 0.05f);
            a.SetDepthBias(bias);
            okay_occlusion_set_depth_bias(h, bias);
        }
        bool ok = true;
        const int id = round;
        const int occluders = rnd.Between(0, 12);
        std::vector<Bounds> drawn;   // the plain boxes drawn: tested again below, where only the depth bias decides
        for (int k = 0; k < occluders && ok; ++k) {
            const Vec3 base = ahead(1.0f, 12.0f, 3.0f);
            switch (rnd.Below(5)) {
            case 0: {
                const Vec3 p0 = base + RV(6.0f), p1 = base + RV(6.0f), p2 = rnd.OneIn(10) ? p0 : base + RV(6.0f);
                a.RasterizeTriangle(p0, p1, p2);
                okay_occlusion_triangle(h, p0, p1, p2);
                break;
            }
            case 1: {
                const Vec3 u = RV(5.0f), v = RV(5.0f);
                const Vec3 p0 = base - u - v, p1 = base + u - v, p2 = base + u + v, p3 = base - u + v;
                a.RasterizeQuad(p0, p1, p2, p3);
                okay_occlusion_quad(h, p0, p1, p2, p3);
                break;
            }
            case 2: {
                Bounds b;
                b.center = base;
                b.extents = Vec3{rnd.Range(0, 4), rnd.Range(0, 4), rnd.Range(0, 4)};
                a.RasterizeBox(b);
                okay_occlusion_box(h, b, Mat4::Identity());
                drawn.push_back(b);
                break;
            }
            case 3: {
                Bounds b;
                b.center = RV(2.0f);
                b.extents = Vec3{rnd.Range(0, 3), rnd.Range(0, 3), rnd.Range(0, 3)};
                Mat4 model = RandomModel();
                model.m[12] += base.x;
                model.m[13] += base.y;
                model.m[14] += base.z;
                a.RasterizeBox(b, model);
                okay_occlusion_box(h, b, model);
                break;
            }
            default: {
                okay::Mesh mesh;
                const int nv = rnd.Between(0, 12), nt = rnd.Between(0, 10);
                for (int q = 0; q < nv; ++q) mesh.vertices.push_back(RV(4.0f));
                for (int q = 0; q < nt * 3; ++q) mesh.triangles.push_back(rnd.OneIn(15) ? rnd.Between(-2, nv + 2) : rnd.Between(0, std::max(nv - 1, 0)));
                if (rnd.OneIn(5)) mesh.triangles.push_back(0);   // a stray index past the last whole triangle
                Mat4 model = RandomModel();
                model.m[12] += base.x;
                model.m[13] += base.y;
                model.m[14] += base.z;
                const bool cull = rnd.OneIn(2);
                a.RasterizeMesh(mesh, model, cull);
                okay_occlusion_mesh(h, mesh.vertices.data(), mesh.vertices.size(), mesh.triangles.data(),
                                    mesh.triangles.size(), model, cull);
                break;
            }
            }
            ++st.occluders;
            ok = SameBuffer(a, h, id) && ok;
        }
        for (int q = 0; q < 40 && ok; ++q) {
            Bounds b;
            b.center = rnd.OneIn(3) ? eye + RV(rnd.OneIn(2) ? 60.0f : 20.0f) : ahead(5.0f, 40.0f, 4.0f);
            const float s = rnd.OneIn(5) ? rnd.Range(0.0f, 0.05f) : (rnd.OneIn(10) ? rnd.Range(10.0f, 50.0f) : rnd.Range(0.1f, 3.0f));
            b.extents = Vec3{rnd.Range(0, s), rnd.Range(0, s), rnd.Range(0, s)};
            if (rnd.OneIn(10)) b.center = eye + RV(0.5f);   // around the eye: near plane
            const OcclusionResult ra = a.Test(b);
            const int rb = okay_occlusion_test(h, b);
            ok = SameInt(int(ra), rb, "Test", id) && ok;
            ++st.tests;
            switch (ra) {
            case OcclusionResult::Occluded: ++st.occluded; break;
            case OcclusionResult::Visible: ++st.visible; break;
            case OcclusionResult::OffScreen: ++st.offScreen; break;
            case OcclusionResult::NearClipped: ++st.nearClipped; break;
            }
        }
        for (const Bounds& d : drawn) {
            for (int q = 0; q < 3; ++q) {
                Bounds b = d;
                b.extents = b.extents * (q == 0 ? 1.0f : rnd.Range(0.8f, 1.0f));
                b.center = b.center + RV(q == 2 ? 0.05f : 0.0f);
                ok = SameInt(int(a.Test(b)), okay_occlusion_test(h, b), "Test drawn box", id) && ok;
                ++st.selfTests;
            }
        }
        ok = ok && SameBuffer(a, h, id);
        ok = SameBits(a.Coverage(), okay_occlusion_coverage(h), "Coverage", id) && ok;
        for (int q = 0; q < 6; ++q) {
            const int x = rnd.Between(-2, W + 1), y = rnd.Between(-2, H + 1);
            ok = SameBits(a.InverseDepthAt(x, y), okay_occlusion_inverse_depth_at(h, x, y), "InverseDepthAt", id) && ok;
        }
        {
            const int cols = rnd.Between(-1, 80), rows = rnd.Between(-1, 30);
            const std::string ta = a.ToAscii(cols, rows);
            const uint64_t n = okay_occlusion_to_ascii(h, cols, rows, text.data(), text.size());
            ok = SameInt((long long)ta.size(), (long long)n, "ToAscii length", id) && ok;
            if (ta.size() == n && std::memcmp(ta.data(), text.data(), n) != 0) ok = SameInt(0, 1, "ToAscii text", id) && ok;
        }
        for (int y = 0; y < a.Height(); ++y)
            for (int x = 0; x < a.Width(); ++x) st.pixels += a.Covered(x, y) ? 1 : 0;
        // Between rounds: clear or resize, then one more occluder and test.
        if (rnd.OneIn(2)) {
            a.Clear();
            okay_occlusion_clear(h);
        } else {
            const int w2 = rnd.Between(-1, 100), h2 = rnd.Between(-1, 60);
            a.Resize(w2, h2);
            okay_occlusion_resize(h, w2, h2);
        }
        Bounds b;
        b.center = ahead(2.0f, 10.0f, 2.0f);
        b.extents = Vec3{rnd.Range(0, 3), rnd.Range(0, 3), rnd.Range(0, 3)};
        a.RasterizeBox(b);
        okay_occlusion_box(h, b, Mat4::Identity());
        ok = SameInt(int(a.Test(b)), okay_occlusion_test(h, b), "Test after", id) && ok;
        ok = SameBuffer(a, h, id) && ok;
        okay_occlusion_destroy(h);
        ++st.rounds;
        if (!ok) ++st.bad;
    }
}

// ---------------------------------------------------------------------------------------------------- batches

struct BatchTotals {
    int plans = 0, bad = 0, orders = 0, orderBad = 0;
    long long batches = 0, single = 0, instanced = 0, merged = 0;
};

void CompareBatches(BatchTotals& st) {
    std::vector<CBatch> cb(1024);
    std::vector<int32_t> order(4096);
    for (int i = 0; i < 6000; ++i) {
        const int n = rnd.OneIn(20) ? 0 : rnd.Between(1, 300);
        const int states = rnd.Between(1, 4), materials = rnd.Between(1, 6), meshes = rnd.Between(1, 8);
        std::vector<DrawItem> items;
        std::vector<CDrawItem> citems;
        const float spread = rnd.OneIn(5) ? 0.0f : rnd.Range(1.0f, 200.0f);   // 0: every item at one spot
        for (int k = 0; k < n; ++k) {
            DrawItem it;
            it.id = k + 100;
            it.meshId = rnd.Between(0, meshes - 1);
            it.materialId = rnd.Between(0, materials - 1);
            const uint64_t state = uint64_t(rnd.Between(0, states - 1)) << 40;
            it.stateKey = state | (rnd.OneIn(3) ? 0x8000000000000000ULL : 0);
            it.isStatic = !rnd.OneIn(3);
            it.transparent = rnd.OneIn(8);
            it.skinned = rnd.OneIn(12);
            it.bounds.center = RV(spread);
            it.bounds.extents = Vec3{rnd.Range(0, 3), rnd.Range(0, 3), rnd.Range(0, 3)};
            if (rnd.OneIn(40)) it.bounds.extents.x = -rnd.Range(0, 3);   // a bad (inside-out) box: the union keeps |max - min|
            it.vertexCount = rnd.OneIn(10) ? rnd.Between(20000, 90000) : rnd.Between(0, 4000);
            it.triangleCount = rnd.Between(0, 3000);
            items.push_back(it);
            citems.push_back(CDrawItem{it.stateKey, it.id, it.meshId, it.materialId, it.isStatic, it.transparent,
                                       it.skinned, it.bounds, it.vertexCount, it.triangleCount});
        }
        BatchOptions o;
        o.enableInstancing = !rnd.OneIn(4);
        o.minInstances = rnd.Between(-1, 5);
        o.maxInstancesPerBatch = rnd.OneIn(3) ? rnd.Between(-1, 4) : 1024;
        o.mergeStatic = !rnd.OneIn(4);
        o.staticVertexBudget = rnd.OneIn(3) ? rnd.Between(-1, 5000) : 65535;
        o.minMergeItems = rnd.Between(-1, 5);
        o.staticInstancingThreshold = rnd.Between(0, 12);
        o.cameraPosition = RV(100.0f);
        o.shaderChangeCost = rnd.Range(0, 8);
        o.materialChangeCost = rnd.Range(0, 4);
        o.meshChangeCost = rnd.Range(0, 2);
        const CBatchOptions co{o.enableInstancing, o.minInstances, o.maxInstancesPerBatch, o.mergeStatic,
                               o.staticVertexBudget, o.minMergeItems, o.staticInstancingThreshold, o.cameraPosition,
                               o.shaderChangeCost, o.materialChangeCost, o.meshChangeCost};
        const BatchPlan pa = PlanBatches(items, o);
        CBatchStats sb{};
        const int64_t nb = okay_batch_plan(citems.data(), citems.size(), co, cb.data(), cb.size(), order.data(),
                                           order.size(), &sb);
        bool ok = SameInt((long long)pa.batches.size(), nb, "batch count", i);
        for (size_t k = 0; ok && k < pa.batches.size(); ++k) {
            const Batch& x = pa.batches[k];
            const CBatch& y = cb[k];
            ok = SameInt(int(x.kind), y.kind, "kind", i) && ok;
            ok = SameInt(x.meshId, y.meshId, "meshId", i) && ok;
            ok = SameInt(x.materialId, y.materialId, "materialId", i) && ok;
            ok = SameInt((long long)x.stateKey, (long long)y.stateKey, "stateKey", i) && ok;
            ok = SameInt(x.transparent, y.transparent, "transparent", i) && ok;
            ok = SameInt(x.vertexCount, y.vertexCount, "vertexCount", i) && ok;
            ok = SameInt(x.triangleCount, y.triangleCount, "triangleCount", i) && ok;
            ok = SameBox(x.bounds, y.bounds, "bounds", i) && ok;
            if (SameInt((long long)x.items.size(), y.count, "items", i))
                for (size_t q = 0; q < x.items.size(); ++q) ok = SameInt(x.items[q], order[size_t(y.first) + q], "item", i) && ok;
            else
                ok = false;
            switch (x.kind) {
            case BatchKind::Single: ++st.single; break;
            case BatchKind::Instanced: ++st.instanced; break;
            case BatchKind::StaticMerged: ++st.merged; break;
            }
        }
        const BatchStats& sa = pa.stats;
        ok = SameInt(sa.items, sb.items, "stats.items", i) && ok;
        ok = SameInt(sa.drawCallsBefore, sb.drawCallsBefore, "drawCallsBefore", i) && ok;
        ok = SameInt(sa.drawCallsAfter, sb.drawCallsAfter, "drawCallsAfter", i) && ok;
        ok = SameInt(sa.singleBatches, sb.singleBatches, "singleBatches", i) && ok;
        ok = SameInt(sa.instancedBatches, sb.instancedBatches, "instancedBatches", i) && ok;
        ok = SameInt(sa.mergedBatches, sb.mergedBatches, "mergedBatches", i) && ok;
        ok = SameInt(sa.instancedItems, sb.instancedItems, "instancedItems", i) && ok;
        ok = SameInt(sa.mergedItems, sb.mergedItems, "mergedItems", i) && ok;
        ok = SameInt(sa.changesBefore.shader, sb.shaderBefore, "shaderBefore", i) && ok;
        ok = SameInt(sa.changesBefore.material, sb.materialBefore, "materialBefore", i) && ok;
        ok = SameInt(sa.changesBefore.mesh, sb.meshBefore, "meshBefore", i) && ok;
        ok = SameInt(sa.changesAfter.shader, sb.shaderAfter, "shaderAfter", i) && ok;
        ok = SameInt(sa.changesAfter.material, sb.materialAfter, "materialAfter", i) && ok;
        ok = SameInt(sa.changesAfter.mesh, sb.meshAfter, "meshAfter", i) && ok;
        ok = SameBits(sa.costBefore, sb.costBefore, "costBefore", i) && ok;
        ok = SameBits(sa.costAfter, sb.costAfter, "costAfter", i) && ok;
        ok = SameInt(sa.triangles, sb.triangles, "triangles", i) && ok;
        st.batches += (long long)pa.batches.size();
        ++st.plans;
        if (!ok) ++st.bad;

        for (int keep = 0; keep < 2; ++keep) {
            const std::vector<int> da = DrawOrder(items, o.cameraPosition, keep != 0);
            const uint64_t dn = okay_batch_draw_order(citems.data(), citems.size(), o.cameraPosition, keep != 0,
                                                      order.data(), order.size());
            bool same = SameInt((long long)da.size(), (long long)dn, "DrawOrder count", i);
            for (size_t q = 0; same && q < da.size(); ++q) same = SameInt(da[q], order[q], "DrawOrder", i);
            ++st.orders;
            if (!same) ++st.orderBad;
        }
    }
}

}  // namespace

int main() {
    int pieces = 0;
    const int pieceBad = ComparePortalPieces(pieces);
    ReportCount("portal pieces (FromViewProjection, ContainsPoint, IntersectsBounds, IntersectsSphere, ClipPolygon)",
                pieces, pieceBad);
    PortalStats ps;
    ComparePortalWorlds(ps);
    std::printf("portal worlds: %d views, %lld visible cells, %lld regions, %lld planes, %lld eyes outside every cell, "
                "%lld near a doorway, %lld walks cut short\n",
                ps.views, ps.visible, ps.regions, ps.planes, ps.outside, ps.doorway, ps.truncated);
    ReportCount("portal worlds", ps.worlds, ps.bad);

    OccStats os;
    CompareOcclusion(os);
    std::printf("occlusion: %lld occluders, %lld tests (%lld occluded, %lld visible, %lld off screen, %lld at the near "
                "plane), %lld tests of drawn boxes, %lld covered pixels\n",
                os.occluders, os.tests, os.occluded, os.visible, os.offScreen, os.nearClipped, os.selfTests, os.pixels);
    ReportCount("occlusion rounds", os.rounds, os.bad);

    BatchTotals bt;
    CompareBatches(bt);
    std::printf("batch plans: %lld batches (%lld single, %lld instanced, %lld merged)\n", bt.batches, bt.single,
                bt.instanced, bt.merged);
    ReportCount("batch plans", bt.plans, bt.bad);
    ReportCount("draw orders", bt.orders, bt.orderBad);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
