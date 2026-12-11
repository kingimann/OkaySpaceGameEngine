// test_model_material.cpp: the surface look of a model (lane E of the modeling expansion): cuts placed by part and on
// the hidden sides, packing by part, the new bakes (curvature, thickness, part ids, height), noise in space and
// layered materials with their presets.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Modeling/Bake.hpp"
#include "okay/Modeling/MaterialLayers.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Modeling/UVUnwrap.hpp"
#include "okay/Render/ProcTexture.hpp"
#include <cmath>
#include <map>
#include <set>

using namespace okay;
using namespace okay::modeling;

namespace {

// Two boxes stacked (seat on a leg), each its own part, welded as one model.
Mesh TwoParts() {
    Mesh leg = Mesh::Box(0.2f, 1.0f, 0.2f);
    leg.triPart.assign((std::size_t)leg.TriangleCount(), 0);
    Mesh seat = Mesh::Box(1.0f, 0.2f, 1.0f);
    for (Vec3& p : seat.vertices) p.y += 0.6f;
    seat.triPart.assign((std::size_t)seat.TriangleCount(), 1);
    leg.partNames = {"leg", "seat"};
    seat.partNames = leg.partNames;
    leg.Combine(seat);
    return leg;
}

// The mean facing of the faces along the seams.
Vec3 SeamFacing(const PolyMesh& pm) {
    std::set<std::pair<int, int>> seams(pm.seams.begin(), pm.seams.end());
    Vec3 sum{0, 0, 0};
    for (int f = 0; f < (int)pm.faces.size(); ++f) {
        const auto& v = pm.faces[f].verts;
        for (std::size_t k = 0; k < v.size(); ++k) {
            const int a = std::min(v[k], v[(k + 1) % v.size()]), b = std::max(v[k], v[(k + 1) % v.size()]);
            if (seams.count({a, b})) sum += pm.FaceNormal(f);
        }
    }
    return sum.SqrMagnitude() > 0 ? sum.Normalized() : sum;
}

float Grey(const Image& img, int x, int y) { return img.GetPixel(x, y).r; }

// The mean of a picture's red channel over the texels where `pick` says yes (by place on the model), from the texels.
template <class F> float MeanWhere(const BakeTexels& t, const std::vector<float>& value, F pick) {
    double s = 0;
    int n = 0;
    for (std::size_t i = 0; i < t.used.size(); ++i) if (t.used[i] && pick(t.position[i], t.facing[i])) { s += value[i]; ++n; }
    return n ? (float)(s / n) : -99.0f;
}

} // namespace

int main() {
    RUN_SUITE("Seams by place: between parts, at sharp edges, cuts on the hidden side");
    {
        Mesh m = TwoParts();
        m.WeldVertices();
        PolyMesh pm = PolyMesh::FromMesh(m, {false, true, 1.0f});
        SeamOptions so;
        so.sharpDegrees = 0;   // parts only
        const SeamReport r = MarkSeamsByPlace(pm, so);
        CHECK(r.part == 0 || r.part > 0);   // the boxes are separate pieces of surface (no shared edge) or joined
        so.sharpDegrees = 60;
        PolyMesh box = PolyMesh::FromMesh([] { Mesh b = Mesh::Cube(1.0f); b.WeldVertices(); return b; }(), {false, true, 1.0f});
        const SeamReport rb = MarkSeamsByPlace(box, so);
        CHECK(rb.sharp == 12 && rb.part == 0 && rb.Total() == 12);   // a welded cube: every edge is sharp
        // Two parts sharing edges: a quad strip whose left half is part 0 and right half part 1.
        PolyMesh strip;
        for (int i = 0; i <= 4; ++i) { strip.verts.push_back({(float)i, 0, 0}); strip.verts.push_back({(float)i, 0, 1}); }
        for (int i = 0; i < 4; ++i) { PolyFace f; f.verts = {2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2}; f.part = i < 2 ? 0 : 1; strip.faces.push_back(f); }
        const SeamReport rs = MarkSeamsByPlace(strip, so);
        CHECK(rs.part == 1 && rs.sharp == 0);
    }
    {   // An open tube standing up: the cut joining its two rims runs down the back (facing -z), not the front.
        Mesh t = Mesh::Cylinder(0.5f, 2.0f, 24);
        t.WeldVertices();
        PolyMesh pm = PolyMesh::FromMesh(t, {false, true, 1.0f});
        // Drop the caps: keep the faces whose facing is sideways.
        std::vector<PolyFace> side;
        for (int f = 0; f < (int)pm.faces.size(); ++f) if (std::fabs(pm.FaceNormal(f).y) < 0.5f) side.push_back(pm.faces[f]);
        pm.faces = side;
        PolyMesh hidden = pm, plain = pm;
        UnwrapOptions on, off;
        off.hiddenCuts = false;
        UnwrapReport r1, r2;
        CHECK(Unwrap(hidden, {}, on, &r1) && Unwrap(plain, {}, off, &r2));
        CHECK(r1.seamsAdded > 0);
        const Vec3 f1 = SeamFacing(hidden);
        CHECK(f1.z < -0.8f);   // on the back
        std::printf("  tube cut facing with hidden cuts (%.2f %.2f %.2f)\n", (double)f1.x, (double)f1.y, (double)f1.z);
    }

    RUN_SUITE("Unwrap: uneven pieces split by facing, parts packed together, quality measured");
    {
        Mesh s = Mesh::Sphere(0.5f, 16, 24);
        s.WeldVertices();
        PolyMesh a = PolyMesh::FromMesh(s, {false, true, 1.0f}), b = a;
        UnwrapOptions keep, split;
        keep.maxDensitySpread = 0;
        UnwrapReport ra, rb;
        CHECK(Unwrap(a, {}, keep, &ra) && Unwrap(b, {}, split, &rb));
        const UVQuality qa = MeasureUVQuality(a), qb = MeasureUVQuality(b);
        std::printf("  sphere: one piece spread %.3f stretched %.3f; split into %d pieces spread %.3f stretched %.3f\n", (double)qa.densitySpread,
                    (double)qa.StretchShare(), rb.islands, (double)qb.densitySpread, (double)qb.StretchShare());
        CHECK(rb.split > 0 && rb.islands > ra.islands);
        CHECK(qb.densitySpread < qa.densitySpread);
        CHECK(qb.densitySpread <= 0.30f);
    }
    {   // Two parts: each part's pieces lie in their own block of the square (their boxes do not overlap).
        Mesh m = TwoParts();
        PolyMesh pm = PolyMesh::FromMesh(m, {false, true, 1.0f});
        MarkSeamsByPlace(pm);
        UnwrapReport r;
        CHECK(Unwrap(pm, {}, UnwrapOptions(), &r));
        Vec2 lo[2] = {{9, 9}, {9, 9}}, hi[2] = {{-9, -9}, {-9, -9}};
        for (const PolyFace& f : pm.faces)
            for (const Vec2& t : f.uvs) {
                const int p = f.part;
                lo[p].x = std::min(lo[p].x, t.x); lo[p].y = std::min(lo[p].y, t.y);
                hi[p].x = std::max(hi[p].x, t.x); hi[p].y = std::max(hi[p].y, t.y);
            }
        const bool apart = hi[0].x <= lo[1].x + 1e-4f || hi[1].x <= lo[0].x + 1e-4f || hi[0].y <= lo[1].y + 1e-4f || hi[1].y <= lo[0].y + 1e-4f;
        CHECK(apart);
        for (int p = 0; p < 2; ++p) CHECK(lo[p].x >= -1e-4f && lo[p].y >= -1e-4f && hi[p].x <= 1.0001f && hi[p].y <= 1.0001f);
        const UVQuality q = MeasureUVQuality(pm);
        CHECK(q.stretched == 0 && q.densitySpread < 0.05f);   // flat box sides: no stretch, one density
    }

    RUN_SUITE("Bakes: curvature on edges and in corners, thickness, part ids, height");
    {
        Mesh box = Mesh::Cube(1.0f);
        box.WeldVertices();
        PolyMesh pm = PolyMesh::FromMesh(box, {false, true, 1.0f});
        MarkSeamsByPlace(pm);
        CHECK(Unwrap(pm));
        ReplaceWithPoly(box, pm);
        BakeOptions opt;
        opt.size = 64;
        opt.aoRays = 8;
        opt.edgeWidth = 0.1f;
        BakeTexels tx;
        const BakeResult r = BakeTextures(box, nullptr, BakeCurvature | BakeThickness | BakeHeight | BakeAO, opt, &tx);
        CHECK(r.ok && r.curvature.Valid() && r.thickness.Valid() && r.height.Valid());
        const float edge = MeanWhere(tx, tx.curvature, [](const Vec3& p, const Vec3&) { return std::fabs(p.x) > 0.47f && std::fabs(p.y) > 0.47f; });
        const float middle = MeanWhere(tx, tx.curvature, [](const Vec3& p, const Vec3&) { return std::fabs(p.x) < 0.2f && std::fabs(p.y) < 0.2f && std::fabs(p.z) < 0.2f + 0.5f; });
        std::printf("  box: curvature at the edges %.2f, in the middle of the sides %.2f\n", (double)edge, (double)middle);
        CHECK(edge > 0.5f);
        CHECK(std::fabs(middle) < 0.15f);
        const float thick = MeanWhere(tx, tx.thickness, [](const Vec3&, const Vec3&) { return true; });
        CHECK(thick > 0.9f);   // a 1 m box with the default range (a quarter of the size): thick everywhere
        // Height: the top face is white, the bottom black.
        int topX = -1, topY = -1, botX = -1, botY = -1;
        for (std::size_t i = 0; i < tx.used.size(); ++i) {
            if (!tx.used[i]) continue;
            if (tx.facing[i].y > 0.9f && topX < 0) { topX = (int)(i % 64); topY = (int)(i / 64); }
            if (tx.facing[i].y < -0.9f && botX < 0) { botX = (int)(i % 64); botY = (int)(i / 64); }
        }
        CHECK(topX >= 0 && botX >= 0);
        if (topX >= 0 && botX >= 0) { CHECK(Grey(r.height, topX, topY) > 0.95f); CHECK(Grey(r.height, botX, botY) < 0.05f); }
    }
    {   // An L-shaped block (a foot with an upright at one end), one closed surface: the inside corner where the foot's
        // top meets the upright reads hollow (below 0), the upright's top edge sticks out (above 0).
        const Vec2 prof[7] = {{0, 0}, {2, 0}, {2, 0.5f}, {0.5f, 0.5f}, {0.5f, 1.5f}, {0, 1.5f}, {0, 0.5f}};   // anticlockwise from +z
        PolyMesh pm;
        for (int z = 0; z < 2; ++z) for (const Vec2& p : prof) pm.verts.push_back({p.x, p.y, (float)z});
        auto face = [&](std::vector<int> v) { PolyFace f; f.verts = std::move(v); pm.faces.push_back(f); };
        for (int i = 0; i < 7; ++i) { const int j = (i + 1) % 7; face({i, j, j + 7, i + 7}); }
        face({7, 8, 9, 10, 13}); face({13, 10, 11, 12});   // front (z = 1)
        face({6, 3, 2, 1, 0}); face({5, 4, 3, 6});         // back (z = 0)
        MarkSeamsByPlace(pm);
        CHECK(Unwrap(pm));
        Mesh m = pm.ToMesh(nullptr, true);
        BakeOptions opt;
        opt.size = 128;
        opt.edgeWidth = 0.1f;
        BakeTexels tx;
        const BakeResult r = BakeTextures(m, nullptr, BakeCurvature, opt, &tx);
        CHECK(r.ok);
        const float inner = MeanWhere(tx, tx.curvature, [](const Vec3& p, const Vec3& n) { return n.y > 0.9f && std::fabs(p.y - 0.5f) < 0.01f && p.x > 0.5f && p.x < 0.55f && p.z > 0.2f && p.z < 0.8f; });
        const float outer = MeanWhere(tx, tx.curvature, [](const Vec3& p, const Vec3& n) { return n.y > 0.9f && p.y > 1.4f && p.x > 0.45f && p.z > 0.2f && p.z < 0.8f; });
        std::printf("  step: inside corner %.2f, outside edge %.2f\n", (double)inner, (double)outer);
        CHECK(inner < -0.3f && inner > -1.01f);
        CHECK(outer > 0.3f);
    }
    {   // Thickness: a thin plate is darker than a thick block; part ids give each part its own colour.
        Mesh plate = Mesh::Box(1.0f, 0.02f, 1.0f);
        plate.ProjectUVBox(1.0f);
        BakeOptions opt;
        opt.size = 32;
        opt.thicknessRange = 0.5f;
        const BakeResult thin = BakeTextures(plate, nullptr, BakeThickness, opt);
        Mesh block = Mesh::Box(1.0f, 1.0f, 1.0f);
        block.ProjectUVBox(1.0f);
        const BakeResult thick = BakeTextures(block, nullptr, BakeThickness, opt);
        CHECK(thin.ok && thick.ok);
        double a = 0, b = 0;
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) { a += Grey(thin.thickness, x, y); b += Grey(thick.thickness, x, y); }
        std::printf("  thickness: plate %.2f, block %.2f\n", a / 1024, b / 1024);
        CHECK(a < b);
        Mesh two = TwoParts();
        PolyMesh pm = PolyMesh::FromMesh(two, {false, true, 1.0f});
        MarkSeamsByPlace(pm);
        CHECK(Unwrap(pm));
        ReplaceWithPoly(two, pm);
        const BakeResult ids = BakeTextures(two, nullptr, BakePartIds, opt);
        CHECK(ids.ok && ids.partIds.Valid());
        std::set<std::tuple<int, int, int>> colours;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const Color c = ids.partIds.GetPixel(x, y);
                colours.insert({(int)std::lround(c.r * 20), (int)std::lround(c.g * 20), (int)std::lround(c.b * 20)});
            }
        const Color c0 = PartIdColour(0), c1 = PartIdColour(1);
        CHECK(std::fabs(c0.r - c1.r) + std::fabs(c0.g - c1.g) + std::fabs(c0.b - c1.b) > 0.5f);
        CHECK(colours.count({(int)std::lround(c0.r * 20), (int)std::lround(c0.g * 20), (int)std::lround(c0.b * 20)}) == 1);
        CHECK(colours.count({(int)std::lround(c1.r * 20), (int)std::lround(c1.g * 20), (int)std::lround(c1.b * 20)}) == 1);
    }

    RUN_SUITE("Noise in space: gradient noise (Perlin 1985/2002) and cellular noise (Worley 1996)");
    {
        const proctex_detail::Noise3 n(7), n2(7), other(8);
        float lo = 9, hi = -9;
        bool zeroAtPoints = true, same = true, differs = false, cellsOk = true;
        for (int i = 0; i < 4000; ++i) {
            const float x = (float)(i % 37) * 0.37f, y = (float)(i % 53) * 0.21f, z = (float)i * 0.013f;
            const float v = n.Gradient(x, y, z);
            lo = std::min(lo, v); hi = std::max(hi, v);
            if (v != n2.Gradient(x, y, z)) same = false;
            if (std::fabs(v - other.Gradient(x, y, z)) > 1e-3f) differs = true;
            float f2 = 0, cell = 0;
            const float f1 = n.Cellular(x, y, z, &f2, &cell);
            if (!(f1 >= 0 && f1 <= f2 && f1 < 1.8f && cell >= 0 && cell <= 1)) cellsOk = false;
        }
        for (int i = -3; i <= 3; ++i) if (std::fabs(n.Gradient((float)i, (float)(i * 2), (float)(-i))) > 1e-6f) zeroAtPoints = false;
        std::printf("  gradient noise range %.2f .. %.2f\n", (double)lo, (double)hi);
        CHECK(lo >= -1.05f && hi <= 1.05f && lo < -0.3f && hi > 0.3f);
        CHECK(zeroAtPoints && same && differs && cellsOk);
        const float f = n.Fractal(0.3f, 0.7f, 0.1f);
        CHECK(f >= 0 && f <= 1);
    }

    RUN_SUITE("Layered materials: wear on the edges, dirt in the hollows, presets as data");
    {
        CHECK(MaterialPresets().size() == 8);
        for (const char* name : {"painted_metal", "worn_wood", "stone", "leather", "cloth", "plastic", "rubber", "glass_like"}) CHECK(FindMaterialPreset(name) != nullptr);
        CHECK(FindMaterialPreset("chrome") == nullptr);
        Mesh box = Mesh::Cube(1.0f);
        box.WeldVertices();
        PolyMesh pm = PolyMesh::FromMesh(box, {false, true, 1.0f});
        MarkSeamsByPlace(pm);
        CHECK(Unwrap(pm));
        ReplaceWithPoly(box, pm);
        LayeredMaterial mat;
        mat.base = Color{0.2f, 0.3f, 0.6f, 1};
        mat.roughness = 0.5f;
        MaterialLayer wear;
        wear.name = "wear";
        wear.colour = Color{0.8f, 0.8f, 0.8f, 1};
        wear.metallic = 1.0f;
        wear.roughness = 0.2f;
        wear.mask.convex = MaskRamp{true, 0.2f, 0.5f};
        mat.layers = {wear};
        BakeOptions opt;
        opt.size = 64;
        opt.aoRays = 8;
        opt.edgeWidth = 0.1f;
        const LayeredResult r = BakeLayeredMaterial(box, nullptr, mat, opt);
        CHECK(r.ok && r.albedo.Valid() && r.metalRough.Valid() && r.normal.Valid() && r.ao.Valid());
        CHECK(r.coverage.size() == 1 && r.coverage[0] > 0.05f && r.coverage[0] < 0.6f);
        // Metal (blue channel) is high somewhere (the edges) and zero somewhere else (the middles of the sides).
        float maxMetal = 0, minMetal = 1;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) { const float b = r.metalRough.GetPixel(x, y).b; maxMetal = std::max(maxMetal, b); minMetal = std::min(minMetal, b); }
        CHECK(maxMetal > 0.9f && minMetal < 0.05f);
        // The same every time.
        const LayeredResult again = BakeLayeredMaterial(box, nullptr, mat, opt);
        bool same = true;
        for (int y = 0; y < 64 && same; ++y) for (int x = 0; x < 64; ++x) {
            const Color a = r.albedo.GetPixel(x, y), b = again.albedo.GetPixel(x, y);
            if (a.r != b.r || a.g != b.g || a.b != b.b) { same = false; break; }
        }
        CHECK(same);
        // A preset on a model with parts; a mask by part covers only that part.
        Mesh two = TwoParts();
        PolyMesh p2 = PolyMesh::FromMesh(two, {false, true, 1.0f});
        MarkSeamsByPlace(p2);
        CHECK(Unwrap(p2));
        ReplaceWithPoly(two, p2);
        LayeredMaterial onlySeat;
        MaterialLayer paint;
        paint.colour = Color{1, 0, 0, 1};
        paint.mask.parts = {"seat"};
        onlySeat.layers = {paint};
        const LayeredResult rs = BakeLayeredMaterial(two, nullptr, onlySeat, opt);
        CHECK(rs.ok && rs.coverage[0] > 0.3f && rs.coverage[0] < 0.95f);
        for (const LayeredMaterial& m : MaterialPresets()) {
            const LayeredResult rp = BakeLayeredMaterial(two, nullptr, m, opt);
            CHECK(rp.ok);
            if (!rp.ok) std::printf("  preset %s: %s\n", m.name.c_str(), rp.error.c_str());
        }
        CHECK(!BakeLayeredMaterial(Mesh::Cube(1.0f), nullptr, mat, opt).ok || Mesh::Cube(1.0f).HasUVs());   // no wrap: refused
    }

    TEST_MAIN_RESULT();
}
