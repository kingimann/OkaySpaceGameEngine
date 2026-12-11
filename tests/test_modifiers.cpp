#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/Modifiers.hpp"
#include <cmath>
#include <string>

#ifndef CHECK_EQ
#define CHECK_EQ(a, b) CHECK((a) == (b))
#endif

using namespace okay;
using namespace okay::modeling;

// Modeling M4: Catmull-Clark subdivision, each modifier type, the
// non-destructive MeshModifiers component (base stays editable, result drawn),
// apply / reorder / toggle, Boolean targets, and save + reload.
namespace {
void MeshBounds(const Mesh& m, Vec3& lo, Vec3& hi) { m.Bounds(lo, hi); }
GameObject* MakeObj(Scene& s, const char* name, Mesh m, Vec3 pos = {0, 0, 0}) {
    GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = pos;
    go->AddComponent<MeshRenderer>()->mesh = std::move(m);
    return go;
}
} // namespace

int main() {
    RUN_SUITE("modifiers");

    // --- Catmull-Clark on a cube ------------------------------------------------
    {
        PolyMesh cube = PolyMesh::FromMesh(Mesh::Cube(1.0f));
        CHECK_EQ((int)cube.faces.size(), 6);
        PolyMesh s1 = CatmullClark(cube, 1);
        CHECK_EQ((int)s1.faces.size(), 24);
        CHECK_EQ(s1.CountFaces(4), 24);                  // all quads
        CHECK_EQ((int)s1.verts.size(), 8 + 12 + 6);       // corners + edge points + face points
        PolyMesh::Report r = s1.Check();
        CHECK(r.Closed() && r.Valid());
        CHECK_EQ(s1.EulerCharacteristic(), 2);
        // A cube corner moves to (F + 2R + (n-3)P)/n = 5/18 on each axis.
        bool cornerOk = false;
        for (const Vec3& v : s1.verts)
            if (std::fabs(v.x - 5.0f / 18.0f) < 1e-4f && std::fabs(v.y - 5.0f / 18.0f) < 1e-4f &&
                std::fabs(v.z - 5.0f / 18.0f) < 1e-4f) cornerOk = true;
        CHECK(cornerOk);
        // Face points stay on the face centres; the shape stays inside the cube.
        for (const Vec3& v : s1.verts) CHECK(std::fabs(v.x) <= 0.5f + 1e-5f && std::fabs(v.y) <= 0.5f + 1e-5f);
        // Normals keep pointing out (winding preserved): every face normal points away from the centre.
        int outward = 0;
        for (int f = 0; f < (int)s1.faces.size(); ++f) {
            Vec3 c{0, 0, 0};
            for (int v : s1.faces[f].verts) c = c + s1.verts[v];
            c = c * 0.25f;
            if (Vec3::Dot(s1.FaceNormal(f), c) > 0.0f) ++outward;
        }
        CHECK_EQ(outward, 24);
        PolyMesh s2 = CatmullClark(cube, 2);
        CHECK_EQ((int)s2.faces.size(), 96);
        CHECK(s2.Check().Closed());
        // Converges toward a rounded shape: corner distance shrinks each level.
        auto maxR = [](const PolyMesh& p) { float m = 0; for (const Vec3& v : p.verts) m = std::fmax(m, v.Magnitude()); return m; };
        CHECK(maxR(s2) < maxR(s1));
        CHECK(maxR(s1) < 0.8661f);
    }
    // --- Open border + UVs ---------------------------------------------------------
    {
        PolyMesh quad;
        quad.verts = {{0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}};
        PolyFace f; f.verts = {0, 1, 2, 3}; f.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}}; f.material = 2;
        quad.faces.push_back(f);
        PolyMesh s = CatmullClark(quad, 1);
        CHECK_EQ((int)s.faces.size(), 4);
        CHECK_EQ(s.Check().boundaryEdges, 8);
        // Border corner: 3/4 P + 1/8 (two border neighbours).
        CHECK_NEAR(s.verts[0].x, 0.125f, 1e-5f);
        CHECK_NEAR(s.verts[0].z, -0.125f, 1e-5f);
        for (const PolyFace& q : s.faces) { CHECK_EQ((int)q.uvs.size(), 4); CHECK_EQ(q.material, 2); }
        CHECK_NEAR(s.faces[0].uvs[0].x, 0.0f, 1e-6f);     // corners keep their UVs
        CHECK_NEAR(s.faces[0].uvs[2].x, 0.5f, 1e-6f);     // face centre UV
    }

    // --- Each modifier --------------------------------------------------------------
    ModifierContext ctx;
    {
        Mesh cube = Mesh::Cube(1.0f);
        Mesh out; std::string err;
        // Mirror: a half moved to +X becomes symmetric.
        Mesh half = Mesh::Cube(1.0f);
        for (Vec3& v : half.vertices) v.x += 1.0f;
        MeshModifier mir = MeshModifier::Make(MeshModifier::Type::Mirror);
        CHECK(ApplyModifier(half, mir, ctx, out, &err));
        Vec3 lo, hi; MeshBounds(out, lo, hi);
        CHECK_NEAR(lo.x, -1.5f, 1e-4f); CHECK_NEAR(hi.x, 1.5f, 1e-4f);
        CHECK_EQ(out.TriangleCount(), 2 * half.TriangleCount());
        // Array: 3 copies 10% apart.
        MeshModifier arr = MeshModifier::Make(MeshModifier::Type::Array);
        arr.count = 3; arr.relative = true; arr.offset = {1.1f, 0, 0};
        CHECK(ApplyModifier(cube, arr, ctx, out, &err));
        MeshBounds(out, lo, hi);
        CHECK_NEAR(hi.x - lo.x, 1.0f + 2.0f * 1.1f, 1e-4f);
        CHECK_EQ(out.TriangleCount(), 3 * cube.TriangleCount());
        CHECK_EQ((int)PolyMesh::FromMesh(out).faces.size(), 18);
        {   // A mesh carrying its polygon map keeps it across the copies.
            Mesh polyCube = PolyMesh::FromMesh(cube).ToMesh();
            CHECK_EQ((int)polyCube.polyFace.size(), polyCube.TriangleCount());
            Mesh arrOut;
            CHECK(ApplyModifier(polyCube, arr, ctx, arrOut, &err));
            CHECK_EQ((int)arrOut.polyFace.size(), arrOut.TriangleCount());
            CHECK_EQ((int)PolyMesh::FromMesh(arrOut).faces.size(), 18);
        }
        arr.relative = false; arr.offset = {0, 0, 2.0f};
        CHECK(ApplyModifier(cube, arr, ctx, out, &err));
        MeshBounds(out, lo, hi);
        CHECK_NEAR(hi.z - lo.z, 5.0f, 1e-4f);
        {   // Array and Curve Array are on the shared triangle budget (Mesh::CopiesFit): 100,352 triangles
            // times 1000 copies is refused with a reason and the mesh comes back as it was.
            const Mesh big = Mesh::Grid(100.0f, 100.0f, 224, 224);
            MeshModifier many = MeshModifier::Make(MeshModifier::Type::Array);
            many.count = 1000; many.relative = false; many.offset = {0, 0, 2.0f};
            Mesh bigOut; std::string why;
            CHECK(!ApplyModifier(big, many, ctx, bigOut, &why));
            CHECK(why.find("Too many triangles") != std::string::npos);
            CHECK_EQ(bigOut.TriangleCount(), big.TriangleCount());
            many.count = 14; why.clear();                              // 1,404,928: inside the budget
            CHECK(ApplyModifier(big, many, ctx, bigOut, &why));
            CHECK_EQ(bigOut.TriangleCount(), 14 * big.TriangleCount());
            MeshModifier along = MeshModifier::Make(MeshModifier::Type::CurveArray);
            along.count = 1000; along.path = {Vec3{0, 0, 0}, Vec3{50, 0, 0}};
            why.clear();
            CHECK(!ApplyModifier(big, along, ctx, bigOut, &why));
            CHECK(why.find("Too many triangles") != std::string::npos);
            CHECK_EQ(bigOut.TriangleCount(), big.TriangleCount());
        }
        // Subdivision: quads, smooth normals, rounder.
        MeshModifier sub = MeshModifier::Make(MeshModifier::Type::Subdivision);
        sub.levels = 2;
        CHECK(ApplyModifier(cube, sub, ctx, out, &err));
        CHECK_EQ((int)PolyMesh::FromMesh(out).faces.size(), 96);
        CHECK(out.HasNormals());
        sub.levels = 4;   // 6 * 256 faces: fine
        CHECK(ApplyModifier(cube, sub, ctx, out, &err));
        Mesh big = Mesh::Sphere(1.0f, 96, 128);   // ~24k triangles: 4 levels would be millions of faces
        CHECK(!ApplyModifier(big, sub, ctx, out, &err));   // runaway: refused with a reason
        CHECK(!err.empty());
        CHECK_EQ(out.TriangleCount(), big.TriangleCount()); // ...and left unchanged
        // Solidify a plane: becomes a closed slab.
        MeshModifier sol = MeshModifier::Make(MeshModifier::Type::Solidify);
        sol.thickness = 0.2f;
        Mesh plane = Mesh::Plane(2.0f);
        CHECK(ApplyModifier(plane, sol, ctx, out, &err));
        MeshBounds(out, lo, hi);
        CHECK_NEAR(hi.y - lo.y, 0.2f, 1e-3f);
        // Bevel: every cube edge rounded, size unchanged, more faces.
        MeshModifier bev = MeshModifier::Make(MeshModifier::Type::Bevel);
        bev.width = 0.1f; bev.segments = 2;
        err.clear();
        CHECK(ApplyModifier(cube, bev, ctx, out, &err));
        CHECK(err.empty());
        MeshBounds(out, lo, hi);
        CHECK_NEAR(hi.x, 0.5f, 1e-4f); CHECK_NEAR(lo.y, -0.5f, 1e-4f);
        CHECK((int)PolyMesh::FromMesh(out).faces.size() > 6 + 12);
        bev.angle = 120.0f;   // nothing that sharp on a cube: unchanged
        CHECK(ApplyModifier(cube, bev, ctx, out, &err));
        CHECK_EQ(out.TriangleCount(), cube.TriangleCount());
        // Decimate a dense sphere.
        Mesh sph = Mesh::Sphere(1.0f, 32, 48);
        MeshModifier dec = MeshModifier::Make(MeshModifier::Type::Decimate);
        dec.cellSize = 0.3f;
        CHECK(ApplyModifier(sph, dec, ctx, out, &err));
        CHECK(out.TriangleCount() < sph.TriangleCount() / 2);
        // Displace moves vertices, same topology.
        MeshModifier dis = MeshModifier::Make(MeshModifier::Type::Displace);
        dis.strength = 0.1f;
        CHECK(ApplyModifier(sph, dis, ctx, out, &err));
        CHECK_EQ(out.TriangleCount(), sph.TriangleCount());
        float moved = 0.0f;
        for (std::size_t i = 0; i < sph.vertices.size(); ++i) moved += (out.vertices[i] - sph.vertices[i]).Magnitude();
        CHECK(moved > 0.1f);
        // Boolean without a scene/target: refused with a reason, mesh untouched.
        MeshModifier boo = MeshModifier::Make(MeshModifier::Type::Boolean);
        err.clear();
        CHECK(!ApplyModifier(cube, boo, ctx, out, &err));
        CHECK(!err.empty());
        CHECK_EQ(out.TriangleCount(), cube.TriangleCount());

        // A stack: disabled modifiers are skipped; edit mode hides "not in edit mode" ones.
        std::vector<MeshModifier> stack = {arr, sub};
        stack[0].relative = true; stack[0].offset = {1.1f, 0, 0}; stack[0].count = 2;
        stack[1].levels = 1;
        std::vector<std::string> errs;
        Mesh r = EvaluateModifiers(cube, stack, ctx, &errs);
        CHECK_EQ((int)errs.size(), 2);
        CHECK_EQ((int)PolyMesh::FromMesh(r).faces.size(), 48);   // 2 cubes x 24
        stack[1].enabled = false;
        r = EvaluateModifiers(cube, stack, ctx);
        CHECK_EQ(r.TriangleCount(), 2 * cube.TriangleCount());
        stack[1].enabled = true; stack[1].showInEditMode = false;
        ModifierContext edit = ctx; edit.editMode = true;
        r = EvaluateModifiers(cube, stack, edit);
        CHECK_EQ(r.TriangleCount(), 2 * cube.TriangleCount());
        // Order matters: subdivide then array = same faces, different from array then
        // subdivide only in how the copies are joined (here: separate, so equal counts).
        std::vector<MeshModifier> rev = {stack[1], stack[0]}; rev[0].showInEditMode = true;
        CHECK_EQ((int)PolyMesh::FromMesh(EvaluateModifiers(cube, rev, ctx)).faces.size(), 48);
    }

    // --- The component: non-destructive, refresh, apply, reorder, remove -------------
    {
        Scene s("mods");
        GameObject* go = MakeObj(s, "Box", Mesh::Cube(1.0f));
        auto* mr = go->GetComponent<MeshRenderer>();
        auto* mm = go->AddComponent<MeshModifiers>();
        MeshModifier sub = MeshModifier::Make(MeshModifier::Type::Subdivision);
        mm->modifiers.push_back(sub);
        s.Start();
        CHECK(mr->modifiedMesh != nullptr);
        CHECK_EQ(mr->mesh.TriangleCount(), 12);                       // base untouched
        CHECK_EQ(mr->DisplayMesh().TriangleCount(), 48);              // result drawn
        const Mesh* resultObj = mr->modifiedMesh.get();
        CHECK(!mm->Refresh());                                         // nothing changed: no rebuild
        // Editing the base rebuilds the result (into the same Mesh object).
        for (Vec3& v : mr->mesh.vertices) v.y *= 2.0f;
        CHECK(mm->Refresh());
        CHECK(mr->modifiedMesh.get() == resultObj);
        Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
        CHECK(hi.y > 0.5f);
        // Changing a setting rebuilds too.
        mm->modifiers[0].levels = 2;
        s.Update(0.016f);                                              // Update refreshes in a game
        CHECK_EQ(mr->DisplayMesh().TriangleCount(), 192);
        // Toggle off: draws the base again.
        mm->modifiers[0].enabled = false;
        mm->Refresh();
        CHECK(mr->modifiedMesh == nullptr);
        CHECK(&mr->DisplayMesh() == &mr->mesh);
        mm->modifiers[0].enabled = true;
        // Reorder.
        MeshModifier arr = MeshModifier::Make(MeshModifier::Type::Array);
        arr.count = 2;
        mm->modifiers.push_back(arr);
        mm->Move(1, 0);
        CHECK(mm->modifiers[0].type == MeshModifier::Type::Array);
        mm->Refresh();
        CHECK_EQ(mr->DisplayMesh().TriangleCount(), 2 * 192);
        // Apply the first one: baked into the base, gone from the stack.
        std::string err;
        CHECK(mm->Apply(0, &err));
        CHECK_EQ((int)mm->modifiers.size(), 1);
        CHECK_EQ(mr->mesh.TriangleCount(), 24);
        CHECK_EQ(mr->DisplayMesh().TriangleCount(), 2 * 192);       // same look as before applying
        // Apply all.
        mm->ApplyAll();
        CHECK(mm->modifiers.empty());
        CHECK_EQ(mr->mesh.TriangleCount(), 2 * 192);
        CHECK(mr->modifiedMesh == nullptr);
        // Removing the component drops its result.
        mm->modifiers.push_back(sub);
        mm->Refresh();
        CHECK(mr->modifiedMesh != nullptr);
        go->RemoveComponent(mm);
        CHECK(mr->modifiedMesh == nullptr);
    }

    // --- Boolean against another object; follows the cutter ----------------------------
    {
        Scene s("bool");
        GameObject* a = MakeObj(s, "Block", Mesh::Cube(2.0f));
        MakeObj(s, "Cutter", Mesh::Cube(2.0f), {1.0f, 0, 0});        // covers the +X half
        auto* mm = a->AddComponent<MeshModifiers>();
        MeshModifier b = MeshModifier::Make(MeshModifier::Type::Boolean);
        b.target = "Cutter"; b.boolOp = 1; b.voxel = 0.1f;
        mm->modifiers.push_back(b);
        s.Start();
        CHECK(mm->errors.size() == 1 && mm->errors[0].empty());
        Vec3 lo, hi; a->GetComponent<MeshRenderer>()->DisplayMesh().Bounds(lo, hi);
        CHECK(hi.x < 0.2f);                                            // the +X half is cut away
        CHECK(lo.x < -0.8f);
        // Move the cutter away: the result follows on the next refresh.
        s.Find("Cutter")->transform->localPosition = {10, 0, 0};
        CHECK(mm->Refresh());
        a->GetComponent<MeshRenderer>()->DisplayMesh().Bounds(lo, hi);
        CHECK(hi.x > 0.8f);
        // A missing target reports why and leaves the mesh as it is.
        mm->modifiers[0].target = "Nope";
        mm->Refresh();
        CHECK(!mm->errors[0].empty());
        CHECK_EQ(a->GetComponent<MeshRenderer>()->DisplayMesh().TriangleCount(), 12);
    }

    // --- Save + reload ------------------------------------------------------------------
    {
        Scene s("save");
        GameObject* go = MakeObj(s, "Thing", Mesh::Cube(1.0f));
        auto* mm = go->AddComponent<MeshModifiers>();
        MeshModifier a = MeshModifier::Make(MeshModifier::Type::Array);
        a.count = 4; a.relative = false; a.offset = {0, 1.5f, 0}; a.showInEditMode = false;
        MeshModifier sub = MeshModifier::Make(MeshModifier::Type::Subdivision);
        sub.levels = 2; sub.smoothShading = false; sub.enabled = false;
        MeshModifier b = MeshModifier::Make(MeshModifier::Type::Boolean);
        b.target = "Cutter \"A\""; b.boolOp = 2; b.voxel = 0.07f;
        MeshModifier bev = MeshModifier::Make(MeshModifier::Type::Bevel);
        bev.width = 0.03f; bev.segments = 3; bev.angle = 45.0f;
        mm->modifiers = {a, sub, b, bev};
        std::string text = SceneSerializer::Serialize(s);
        Scene r("reload");
        std::string err;
        CHECK(SceneSerializer::Deserialize(r, text, &err));
        GameObject* g2 = r.Find("Thing");
        CHECK(g2 != nullptr);
        auto* m2 = g2 ? g2->GetComponent<MeshModifiers>() : nullptr;
        CHECK(m2 != nullptr);
        if (m2) {
            CHECK_EQ((int)m2->modifiers.size(), 4);
            CHECK(m2->modifiers[0].type == MeshModifier::Type::Array);
            CHECK_EQ(m2->modifiers[0].count, 4);
            CHECK(!m2->modifiers[0].relative);
            CHECK_NEAR(m2->modifiers[0].offset.y, 1.5f, 1e-5f);
            CHECK(!m2->modifiers[0].showInEditMode);
            CHECK(!m2->modifiers[1].enabled);
            CHECK_EQ(m2->modifiers[1].levels, 2);
            CHECK(!m2->modifiers[1].smoothShading);
            CHECK(m2->modifiers[2].target == "Cutter \"A\"");
            CHECK_EQ(m2->modifiers[2].boolOp, 2);
            CHECK_NEAR(m2->modifiers[2].voxel, 0.07f, 1e-5f);
            CHECK_EQ(m2->modifiers[3].segments, 3);
            CHECK_NEAR(m2->modifiers[3].angle, 45.0f, 1e-4f);
            r.Start();
            auto* mr2 = g2->GetComponent<MeshRenderer>();
            CHECK(mr2->modifiedMesh != nullptr);
            CHECK_EQ(mr2->mesh.TriangleCount(), 12);              // the base is what's saved
            Vec3 lo, hi; mr2->DisplayMesh().Bounds(lo, hi);
            CHECK_NEAR(hi.y - lo.y, 1.0f + 3.0f * 1.5f, 1e-3f);   // array evaluated on load
        }
        // An object without a stack writes nothing new.
        Scene p("plain");
        MakeObj(p, "Box", Mesh::Cube(1.0f));
        CHECK(SceneSerializer::Serialize(p).find("modstack") == std::string::npos);
        CHECK(SceneSerializer::Serialize(p).find("meshenabled") == std::string::npos);
        // A hidden cutter stays hidden after a reload.
        p.Find("Box")->GetComponent<MeshRenderer>()->enabled = false;
        Scene q("q");
        CHECK(SceneSerializer::Deserialize(q, SceneSerializer::Serialize(p), &err));
        CHECK(q.Find("Box") && !q.Find("Box")->GetComponent<MeshRenderer>()->enabled);
    }

    // --- The later types: weld, smooth, shrink wrap, lattice, weighted normals, UV project, triangulate, edge split -----
    {
        using T = MeshModifier::Type;
        ModifierContext none;
        auto run = [&](const Mesh& in, MeshModifier m, Mesh& out, const ModifierContext& ctx) {
            std::string err;
            const bool ok = ApplyModifier(in, m, ctx, out, &err);
            if (!ok) std::cout << "  (" << MeshModifier::TypeName(m.type) << ": " << err << ")\n";
            return ok;
        };
        // Weld: two copies of a cube side by side touching share their touching corners after it.
        Mesh two = Mesh::Cube(1.0f);
        Mesh other = Mesh::Cube(1.0f);
        for (Vec3& v : other.vertices) v.x += 1.0f;
        two.Combine(other);
        Mesh welded;
        MeshModifier weld = MeshModifier::Make(T::Weld);
        weld.distance = 1e-4f;
        CHECK(run(two, weld, welded, none) && welded.vertices.size() < two.vertices.size());
        // Smooth: a subdivided cube's corners pull in; limited to a part, the other part does not move.
        Mesh round = Mesh::Cube(1.0f);
        round.Subdivide(); round.Subdivide();
        round.SetWholePart("body");
        Mesh lid = Mesh::Cube(0.4f);
        for (Vec3& v : lid.vertices) v.y += 1.0f;
        lid.SetWholePart("lid");
        Mesh both = round;
        both.Combine(lid);
        MeshModifier sm = MeshModifier::Make(T::Smooth);
        sm.iterations = 4; sm.factor = 0.5f;
        Mesh smoothed;
        CHECK(run(round, sm, smoothed, none));
        { Vec3 lo, hi; smoothed.Bounds(lo, hi); CHECK(hi.x < 0.5f - 1e-3f); }   // shrank toward the middle
        sm.parts = "lid";
        Mesh onlyLid;
        CHECK(run(both, sm, onlyLid, none));
        int bodyMoved = 0, lidMoved = 0;
        for (int t = 0; t < both.TriangleCount(); ++t)
            for (int k = 0; k < 3; ++k) {
                const int v = both.triangles[(std::size_t)t * 3 + k];
                const bool moved = (onlyLid.vertices[(std::size_t)v] - both.vertices[(std::size_t)v]).Magnitude() > 1e-6f;
                (both.PartNameOf(t) == "lid" ? lidMoved : bodyMoved) += moved ? 1 : 0;
            }
        CHECK(bodyMoved == 0 && lidMoved > 0);
        // Shrink wrap: a subdivided box wrapped onto a ball of radius 1 ends up on its surface.
        Scene sw("wrap");
        Mesh blob = Mesh::Cube(1.0f);
        blob.Subdivide(); blob.Subdivide();
        GameObject* wrapped = MakeObj(sw, "Wrapped", blob);
        MakeObj(sw, "Ball", Mesh::Sphere(1.0f, 24, 32));
        ModifierContext wctx; wctx.scene = &sw; wctx.owner = wrapped;
        MeshModifier wrap = MeshModifier::Make(T::Shrinkwrap);
        wrap.target = "Ball";
        Mesh onBall;
        CHECK(run(blob, wrap, onBall, wctx));
        float worst = 0;
        for (const Vec3& v : onBall.vertices) worst = std::fmax(worst, std::fabs(v.Magnitude() - 1.0f));
        CHECK(worst < 0.02f);
        wrap.target = "Nobody";
        CHECK(!run(blob, wrap, onBall, wctx));
        // Lattice: lifting the cage's four top corners by 0.5 makes the cube 0.5 taller; the bottom stays.
        MeshModifier lat = MeshModifier::Make(T::Lattice);
        for (int c = 0; c < 8; ++c) if (c & 2) lat.path[(std::size_t)c] = Vec3{0, 0.5f, 0};
        Mesh tall;
        CHECK(run(Mesh::Cube(1.0f), lat, tall, none));
        { Vec3 lo, hi; tall.Bounds(lo, hi); CHECK_NEAR(hi.y - lo.y, 1.5f, 1e-4f); CHECK_NEAR(lo.y, -0.5f, 1e-4f); }
        // Weighted normals: a cube's side normals point straight out (no rounding across its sharp edges).
        MeshModifier wn = MeshModifier::Make(T::WeightedNormals);
        Mesh shaded;
        CHECK(run(Mesh::Cube(1.0f), wn, shaded, none) && shaded.normals.size() == shaded.vertices.size());
        int straight = 0;
        for (const Vec3& n : shaded.normals) straight += (std::fabs(n.x) > 0.999f || std::fabs(n.y) > 0.999f || std::fabs(n.z) > 0.999f) ? 1 : 0;
        CHECK(straight == (int)shaded.normals.size());
        // UV project: a mesh with no picture wrap gets one.
        MeshModifier uv = MeshModifier::Make(T::UVProject);
        Mesh bare = Mesh::Cube(1.0f);
        bare.uvs.clear();
        Mesh wrappedUV;
        CHECK(run(bare, uv, wrappedUV, none) && wrappedUV.HasUVs());
        // Triangulate: every triangle is its own polygon (six quads become twelve triangles in the polygon form).
        Mesh tri;
        CHECK(run(Mesh::Cube(1.0f), MeshModifier::Make(T::Triangulate), tri, none));
        CHECK_EQ((int)PolyMesh::FromMesh(tri).faces.size(), 12);
        CHECK_EQ((int)PolyMesh::FromMesh(Mesh::Cube(1.0f)).faces.size(), 6);
        // Edge split: a smooth-shaded cylinder keeps a smooth side and gets sharp cap rims (corners split there).
        Mesh cyl = Mesh::Cylinder(0.5f, 1.0f, 16);
        cyl.ComputeSmoothNormals();
        MeshModifier es = MeshModifier::Make(T::EdgeSplit);
        es.angle = 30.0f;
        Mesh split;
        CHECK(run(cyl, es, split, none) && split.vertices.size() >= cyl.vertices.size());
        int capUp = 0;
        for (const Vec3& n : split.normals) capUp += n.y > 0.999f ? 1 : 0;
        CHECK(capUp >= 16);
        // Order matters: lattice then mirror is not mirror then lattice when the cage leans one way.
        MeshModifier lean = MeshModifier::Make(T::Lattice);
        for (int c = 0; c < 8; ++c) if (c & 2) lean.path[(std::size_t)c] = Vec3{0.5f, 0, 0};
        MeshModifier mir = MeshModifier::Make(T::Mirror);
        Mesh half = Mesh::Cube(1.0f);
        for (Vec3& v : half.vertices) v.x += 0.5f;   // sits on the + side of the mirror plane
        const Mesh a = EvaluateModifiers(half, {lean, mir}, none), b = EvaluateModifiers(half, {mir, lean}, none);
        Vec3 alo, ahi, blo, bhi;
        a.Bounds(alo, ahi); b.Bounds(blo, bhi);
        CHECK(std::fabs(alo.x + ahi.x) < 1e-3f);            // mirrored last: symmetric
        CHECK(std::fabs(blo.x + bhi.x) > 0.1f);             // leaned last: not
        // Save and reload keep the later types' settings.
        Scene s("later");
        GameObject* g = MakeObj(s, "Stack", Mesh::Cube(1.0f));
        auto* mm = g->AddComponent<MeshModifiers>();
        MeshModifier l2 = lean; l2.factor = 0.75f; l2.parts = "lid, body";
        MeshModifier s2 = MeshModifier::Make(T::Smooth); s2.iterations = 7; s2.factor = 0.3f;
        MeshModifier u2 = MeshModifier::Make(T::UVProject); u2.mode = 2; u2.factor = 3.0f;
        MeshModifier w2 = MeshModifier::Make(T::Shrinkwrap); w2.target = "Ball"; w2.distance = 0.05f;
        mm->modifiers = {l2, s2, u2, w2, MeshModifier::Make(T::Weld), MeshModifier::Make(T::Triangulate)};
        std::string err;
        Scene r2("r2");
        CHECK(SceneSerializer::Deserialize(r2, SceneSerializer::Serialize(s), &err));
        auto* back = r2.Find("Stack") ? r2.Find("Stack")->GetComponent<MeshModifiers>() : nullptr;
        CHECK(back && back->modifiers.size() == 6);
        if (back && back->modifiers.size() == 6) {
            CHECK(SameModifiers(back->modifiers, mm->modifiers));
            CHECK(back->modifiers[0].path.size() == 8 && back->modifiers[0].parts == "lid, body");
        }
    }

    TEST_MAIN_RESULT();
}
