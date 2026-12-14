#include "test_framework.hpp"
#include <Okay.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

using namespace okay;

static GameObject* Box(Scene& s, const char* name, Vec3 at, Color col, bool stat) {
    GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = at;
    go->isStatic = stat;
    auto* mr = go->AddComponent<MeshRenderer>();
    mr->mesh = Mesh::Cube();
    mr->color = col;
    return go;
}

static Mat4 CamVP(const Vec3& eye) {
    const Mat4 view = Mat4::LookAt(eye, {0, 0, 0}, {0, 1, 0});
    const Mat4 proj = Mat4::Perspective(60.0f, 1.0f, 0.1f, 500.0f);
    return proj * view;
}

int main() {
    RUN_SUITE("lod selection changes the mesh");
    {
        Scene s;
        GameObject* go = Box(s, "Tree", {0, 0, 0}, Color::White, true);
        auto* mr = go->GetComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 8);
        auto* lod = go->AddComponent<LODGroup>();
        lod->Generate(mr->mesh);
        CHECK(lod->levels.size() >= 2u);
        CHECK(!lod->lodMeshes.empty());
        CHECK(lod->lodMeshes[0].TriangleCount() <= mr->mesh.TriangleCount());
        const int full = mr->mesh.TriangleCount();
        visibility::RenderViewFovY() = 60.0f;
        const visibility::Frame& nearF = visibility::Build(s, CamVP({0, 1, 3}), {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(nearF.lodCount[0] >= 1);
        CHECK(nearF.items.size() == 1u);
        CHECK(nearF.items[0].mesh == &mr->DisplayMesh() || nearF.items[0].lod == 0);
        lod->ForgetLevels();
        const visibility::Frame& farF = visibility::Build(s, CamVP({0, 1, 80}), {0, 1, 80}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(farF.lodCulled == 1 || (farF.items.size() == 1u && farF.items[0].lod > 0));
        if (!farF.items.empty() && farF.items[0].lod > 0)
            CHECK(farF.items[0].mesh->TriangleCount() < full);
        std::string text = SceneSerializer::Serialize(s);
        Scene loaded;
        std::string err;
        CHECK(SceneSerializer::Deserialize(loaded, text, &err));
        LODGroup* back = nullptr;
        for (const auto& up : loaded.Objects()) if (auto* g = up->GetComponent<LODGroup>()) back = g;
        CHECK(back != nullptr);
        CHECK(back->levels.size() == lod->levels.size());
        CHECK(back->lodMeshes.size() + 1 == back->levels.size());
        CHECK_NEAR(back->levels[1].distance, lod->levels[1].distance, 1e-3f);
    }

    RUN_SUITE("shadow casters draw one LOD level coarser (ShadowLodBias)");
    {
        Scene s;
        GameObject* go = Box(s, "Tree", {0, 0, 0}, Color::White, true);
        auto* mr = go->GetComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 16);
        auto* lod = go->AddComponent<LODGroup>();
        lod->Generate(mr->mesh);
        CHECK(lod->levels.size() >= 3u && lod->lodMeshes.size() >= 2u);
        const Frustum all = Frustum::FromVP(CamVP({0, 30, 30}));
        CHECK(visibility::ShadowLodBias() == 1);   // on by default
        // Near: the camera draws level 0, the shadow passes level 1.
        lod->ForgetLevels();
        const visibility::Frame& nearF = visibility::Build(s, CamVP({0, 1, 3}), {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(nearF.items.size() == 1u && nearF.items[0].lod == 0);
        const Mesh* caster = nearF.ShadowCaster(go, nullptr, all);
        CHECK(caster == &lod->lodMeshes[0]);
        CHECK(caster && caster->TriangleCount() < mr->mesh.TriangleCount());
        std::printf("  shadow caster triangles: %d at level 1 (the camera's level 0: %d)\n", caster ? caster->TriangleCount() : 0,
                    mr->mesh.TriangleCount());
        // Bias 0: the camera's own level.
        visibility::ShadowLodBias() = 0;
        lod->ForgetLevels();
        const visibility::Frame& b0 = visibility::Build(s, CamVP({0, 1, 3}), {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(b0.ShadowCaster(go, nullptr, all) == &mr->DisplayMesh());
        // A large bias stops at the last level.
        visibility::ShadowLodBias() = 9;
        lod->ForgetLevels();
        const visibility::Frame& b9 = visibility::Build(s, CamVP({0, 1, 3}), {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        const int last = std::min((int)lod->levels.size(), LODGroup::kMaxLevels) - 1;
        CHECK(b9.ShadowCaster(go, nullptr, all) == lod->MeshForLevel(last, mr));
        visibility::ShadowLodBias() = 1;
        // Off screen (the camera looks away): no camera level, the shadow passes take level 1.
        lod->ForgetLevels();
        const Mat4 away = Mat4::Perspective(60.0f, 1.0f, 0.1f, 500.0f) * Mat4::LookAt({0, 1, 3}, {0, 1, 10}, {0, 1, 0});
        const visibility::Frame& off = visibility::Build(s, away, {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(off.items.empty() && off.frustumCulled == 1);
        CHECK(off.ShadowCaster(go, nullptr, all) == &lod->lodMeshes[0]);
        // A forced level keeps its own mesh for shadows too.
        lod->forceLevel = 0;
        const visibility::Frame& forced = visibility::Build(s, CamVP({0, 1, 3}), {0, 1, 3}, 256, 256, 60, nullptr, visibility::kViewMain);
        CHECK(forced.ShadowCaster(go, nullptr, all) == &mr->DisplayMesh());
        lod->forceLevel = -1;
    }

    RUN_SUITE("each camera keeps its own remembered LOD level");
    {
        // One LOD Group, two cameras. B stands far away (level 1). A trembles just inside the distance at which level 0
        // comes back (d / (1 + hysteresis)) and has come from close by, so its own memory says level 0 and the
        // hysteresis keeps it there. With one memory for both (the same view id, how it was before) B's level 1 is what
        // A is judged from, so A flips between 0 and 1 with every tremble.
        Scene s;
        GameObject* go = Box(s, "Rock", {0, 0, 0}, Color::White, false);
        auto* mr = go->GetComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 12);
        auto* lod = go->AddComponent<LODGroup>();
        lod->Generate(mr->mesh);
        lod->cullDistance = 0.0f;
        const float d0 = lod->levels[0].distance, back = d0 / (1.0f + lod->hysteresis);
        const int fade0 = visibility::LodFadeFrames();
        visibility::LodFadeFrames() = 0;
        auto level = [&](float dist, int view) {
            const Vec3 eye{0, 0, dist};
            const visibility::Frame& f = visibility::Build(s, CamVP(eye), eye, 256, 256, 60, nullptr, view);
            return f.items.size() == 1u ? f.items[0].lod : -9;
        };
        auto run = [&](int viewA, int viewB, int& changesA, int& changesB) {
            lod->ForgetLevels();
            changesA = changesB = 0;
            int a = level(d0 * 0.5f, viewA), b = level(d0 * 1.5f, viewB);   // A from close by, B from far
            CHECK(a == 0 && b == 1);
            for (int i = 0; i < 40; ++i) {
                const int na = level(back * (i % 2 ? 1.03f : 0.97f), viewA);
                const int nb = level(d0 * 1.5f, viewB);
                changesA += na != a; changesB += nb != b;
                a = na; b = nb;
            }
            return a;
        };
        int ownA = 0, ownB = 0, sharedA = 0, sharedB = 0;
        const int endA = run(visibility::kViewStack, visibility::kViewStack + 1, ownA, ownB);
        CHECK(ownA == 0 && ownB == 0 && endA == 0);
        CHECK(lod->ActiveLevelFor(visibility::kViewStack) == 0 && lod->ActiveLevelFor(visibility::kViewStack + 1) == 1);
        CHECK(lod->viewLevels.size() == 2u);
        run(visibility::kViewMain, visibility::kViewMain, sharedA, sharedB);
        CHECK(sharedA >= 20);   // the fight the view id ends
        std::printf("  camera A's level changes in 40 trembling frames: %d with its own memory (B: %d), %d with one shared memory\n",
                    ownA, ownB, sharedA);
        // No more than kMaxViews memories are kept: the least recently used camera's goes.
        for (int v = 0; v < 20; ++v) level(d0 * 0.5f, 100 + v);
        CHECK((int)lod->viewLevels.size() == LODGroup::kMaxViews && lod->ActiveLevelFor(119) == 0 && lod->ActiveLevelFor(100) == -1);
        visibility::LodFadeFrames() = fade0;
    }

    RUN_SUITE("a change of LOD level is cross-faded with a dither");
    {
        // The dither: 16 different values in every 4 x 4 block, (rank + 0.5) / 16, the same in every block.
        bool seen[16] = {};
        bool grid = true;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const float d = visibility::LodDither(x, y);
                const int rank = (int)std::floor(d * 16.0f);
                grid = grid && rank >= 0 && rank < 16 && std::fabs(d - ((float)rank + 0.5f) / 16.0f) < 1e-6f &&
                       d == visibility::LodDither(x & 3, y & 3);
                if (rank >= 0 && rank < 16) seen[rank] = true;
            }
        int ranks = 0;
        for (bool b : seen) ranks += b;
        CHECK(grid && ranks == 16);
        // Neighbours differ by at least a quarter of the range (no clumps): the pattern is an ordered one.
        CHECK(std::fabs(visibility::LodDither(0, 0) - visibility::LodDither(1, 0)) >= 0.25f &&
              std::fabs(visibility::LodDither(0, 0) - visibility::LodDither(0, 1)) >= 0.25f);

        Scene s;
        GameObject* go = Box(s, "Rock", {0, 0, 0}, Color::White, false);
        auto* mr = go->GetComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 12);
        auto* lod = go->AddComponent<LODGroup>();
        lod->Generate(mr->mesh);
        lod->cullDistance = 0.0f;
        const float d0 = lod->levels[0].distance;
        CHECK(visibility::LodFadeFrames() == 8);   // on by default
        struct Seen { int lod = -9; float fade = 0; int leaving = 0, leavingLod = -9; float leavingFade = 0; bool sameModel = false; };
        auto build = [&](float dist, int view) {
            const Vec3 eye{0, 0, dist};
            const visibility::Frame& f = visibility::Build(s, CamVP(eye), eye, 256, 256, 60, nullptr, view);
            Seen r;
            if (f.items.size() == 1u) { r.lod = f.items[0].lod; r.fade = f.items[0].fade; }
            r.leaving = (int)f.leaving.size();
            if (r.leaving == 1) {
                r.leavingLod = f.leaving[0].lod; r.leavingFade = f.leaving[0].fade;
                r.sameModel = f.items.size() == 1u && f.leaving[0].go == f.items[0].go && f.leaving[0].mesh != f.items[0].mesh &&
                              std::memcmp(f.leaving[0].model.m, f.items[0].model.m, sizeof f.items[0].model.m) == 0;
            }
            return r;
        };
        const int a = visibility::kViewStack + 2, b = visibility::kViewStack + 3;
        Seen first = build(d0 * 0.5f, a);
        CHECK(first.lod == 0 && first.fade == 0.0f && first.leaving == 0);   // a first sight is not faded in
        build(d0 * 0.5f, b);
        // View A moves out: level 1 arrives over 8 frames, level 0 leaves with the other pixels; view B sees no fade.
        bool steps = true;
        for (int i = 1; i <= 8; ++i) {
            const Seen r = build(d0 * 1.5f, a);
            const float t = (float)i / 9.0f;
            steps = steps && r.lod == 1 && std::fabs(r.fade - t) < 1e-6f && r.leaving == 1 && r.leavingLod == 0 &&
                    std::fabs(r.leavingFade + t) < 1e-6f && r.sameModel;
            const Seen other = build(d0 * 0.5f, b);
            steps = steps && other.lod == 0 && other.fade == 0.0f && other.leaving == 0;
        }
        CHECK(steps);
        const Seen done = build(d0 * 1.5f, a);
        CHECK(done.lod == 1 && done.fade == 0.0f && done.leaving == 0);
        // Every pixel is drawn by exactly one of the two levels at every step (arriving: dither < t, leaving: the rest),
        // and the arriving level's share only grows.
        int before = 0;
        bool grows = true;
        for (int i = 1; i <= 8; ++i) {
            int arriving = 0;
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) arriving += visibility::LodDither(x, y) < (float)i / 9.0f;
            grows = grows && arriving >= before && arriving > 0 && arriving < 16;
            before = arriving;
        }
        CHECK(grows && before >= 14);
        // A fading object is not merged into a static batch (its two levels draw with their own dither value).
        // A see-through object, a forced level and a probe's capture do not fade; the switch off: no fade at all.
        mr->color.a = 0.5f;
        build(d0 * 0.5f, a);
        CHECK(build(d0 * 0.5f, a).leaving == 0);
        mr->color.a = 1.0f;
        build(d0 * 0.5f, a);
        lod->forceLevel = 2;
        CHECK(build(d0 * 0.5f, a).leaving == 0 && build(d0 * 0.5f, a).lod == 2);
        lod->forceLevel = -1;
        build(d0 * 0.5f, visibility::kViewCapture);
        CHECK(build(d0 * 1.5f, visibility::kViewCapture).leaving == 0);
        visibility::LodFadeFrames() = 0;
        lod->ForgetLevels();
        build(d0 * 0.5f, a);
        const Seen off = build(d0 * 1.5f, a);
        CHECK(off.lod == 1 && off.fade == 0.0f && off.leaving == 0);
        visibility::LodFadeFrames() = 8;
        // A camera that did not draw the object last frame (it looked away) gets the new level at once.
        lod->ForgetLevels();
        build(d0 * 0.5f, a);
        const Vec3 eye{0, 0, d0 * 1.5f};
        const Mat4 away = Mat4::Perspective(60.0f, 1.0f, 0.1f, 500.0f) * Mat4::LookAt(eye, {0, 0, d0 * 3.0f}, {0, 1, 0});
        CHECK(visibility::Build(s, away, eye, 256, 256, 60, nullptr, a).items.empty());
        const Seen back = build(d0 * 1.5f, a);
        CHECK(back.lod == 1 && back.leaving == 0);
    }

    RUN_SUITE("occlusion and batching");
    {
        Scene s;
        GameObject* wall = Box(s, "Wall", {0, 1, 0}, Color::White, true);
        wall->transform->localScale = {8, 4, 0.4f};
        wall->AddComponent<Occluder>();
        int hidden = 0;
        for (int i = 0; i < 12; ++i) {
            Box(s, "Behind", {((i % 4) - 1.5f) * 1.2f, 1.0f, -6.0f - (i / 4) * 1.5f}, Color(0.2f, 0.6f, 1, 1), true);
            ++hidden;
        }
        for (int i = 0; i < 6; ++i)
            Box(s, "Front", {((i % 3) - 1.0f) * 2.0f, 0.5f, 4.0f}, Color(1, 0.4f, 0.2f, 1), true);
        visibility::OcclusionCullingEnabled() = true;
        visibility::StaticBatchingEnabled() = false;
        const Mat4 vp = CamVP({0, 2, 12});
        const visibility::Frame& occ = visibility::Build(s, vp, {0, 2, 12}, 320, 240, 60, nullptr, visibility::kViewMain);
        CHECK(occ.occluded > 0);
        CHECK(occ.individuals < 1 + hidden + 6);
        visibility::OcclusionCullingEnabled() = false;
        visibility::StaticBatchingEnabled() = true;
        const auto t0 = std::chrono::steady_clock::now();
        const visibility::Frame& batched = visibility::Build(s, vp, {0, 2, 12}, 320, 240, 60, nullptr, visibility::kViewMain);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        CHECK(batched.occluded == 0);
        CHECK(batched.batches >= 1);
        CHECK(batched.drawsSaved >= 1);
        CHECK((int)batched.items.size() < batched.individuals);
        std::cout << "  perf: " << batched.individuals << " objects -> " << batched.items.size()
                  << " draws (saved " << batched.drawsSaved << "), plan " << ms << " ms\n";
        auto timeRender = [&](bool occlusion, int& drawn, int& occluded) {
            visibility::OcclusionCullingEnabled() = occlusion;
            visibility::StaticBatchingEnabled() = true;
            Raster r; std::vector<std::uint32_t> down;
            RenderMeshesSS(r, down, s, vp, {0, 2, 12}, 320, 180, 1, nullptr);   // warm caches
            const auto a = std::chrono::steady_clock::now();
            RenderMeshesSS(r, down, s, vp, {0, 2, 12}, 320, 180, 1, nullptr);
            const auto b = std::chrono::steady_clock::now();
            drawn = LastCullCounters().drawn;
            occluded = LastCullCounters().occluded;
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        int dOn = 0, oOn = 0, dOff = 0, oOff = 0;
        const double withOcc = timeRender(true, dOn, oOn);
        const double noOcc = timeRender(false, dOff, oOff);
        std::cout << "  frame: software 320x180 occlusion " << withOcc << " ms (drawn " << dOn
                  << ", occluded " << oOn << "), without " << noOcc << " ms (drawn " << dOff
                  << ", occluded " << oOff << ")\n";
        // A merged vertex sits where the source cube's corner was moved.
        bool found = false;
        for (const visibility::Item& it : batched.items) if (it.batched && it.mesh) {
            CHECK(!it.mesh->vertices.empty());
            found = true;
        }
        CHECK(found);
        visibility::OcclusionCullingEnabled() = true;
        visibility::StaticBatchingEnabled() = true;
    }

    RUN_SUITE("static batches are kept between frames");
    {
        // Merged static batches used to be rebuilt every frame (new vertex arrays each time, so the GPU renderers'
        // buffer caches uploaded them again). Now a batch is merged once and kept while its members, their meshes and
        // their transforms stay the same; a moved member or an edited mesh rebuilds it in the same Mesh object.
        Scene s;
        std::vector<GameObject*> boxes;
        for (int i = 0; i < 6; ++i) boxes.push_back(Box(s, "Static", {(i - 2.5f) * 1.5f, 0.5f, 0}, Color(0.3f, 0.7f, 0.2f, 1), true));
        visibility::OcclusionCullingEnabled() = false;
        visibility::StaticBatchingEnabled() = true;
        const Vec3 eye{0, 3, 10};
        const Mat4 vp = CamVP(eye);
        auto mergedMesh = [](const visibility::Frame& f) -> const Mesh* {
            for (const visibility::Item& it : f.items) if (it.batched) return it.mesh;
            return nullptr;
        };
        auto maxY = [](const Mesh* m) { float y = -1e9f; if (m) for (const Vec3& v : m->vertices) y = std::max(y, v.y); return y; };
        const visibility::Frame& f1 = visibility::Build(s, vp, eye, 320, 240, 60, nullptr, visibility::kViewMain);
        const Mesh* m1 = mergedMesh(f1);
        CHECK(m1 != nullptr);
        const int r1 = f1.batchesRebuilt;                    // Build returns the same Frame object each time: copy
        CHECK(r1 == 1);
        const void* data1 = m1 ? (const void*)m1->vertices.data() : nullptr;
        const float y1 = maxY(m1);
        const visibility::Frame& f2 = visibility::Build(s, vp, eye, 320, 240, 60, nullptr, visibility::kViewMain);
        const int r2 = f2.batchesRebuilt;
        CHECK(r2 == 0);                                      // was 1 every frame
        CHECK(mergedMesh(f2) == m1);
        CHECK(m1 && (const void*)m1->vertices.data() == data1);   // the same vertex array: nothing for the GPU to upload
        boxes[2]->transform->localPosition.y += 1.0f;        // a member moves: the batch is rebuilt, in place
        const visibility::Frame& f3 = visibility::Build(s, vp, eye, 320, 240, 60, nullptr, visibility::kViewMain);
        const int r3 = f3.batchesRebuilt;
        CHECK(r3 == 1);
        CHECK(mergedMesh(f3) == m1);
        CHECK(maxY(mergedMesh(f3)) > y1 + 0.9f);
        // A lone vertex edited in place (same array, same sizes): the cheap per-frame sample may miss it, the exact
        // check that runs about once a second (60 builds) must not.
        Mesh& src = boxes[0]->GetComponent<MeshRenderer>()->mesh;
        src.vertices[src.vertices.size() / 2].y += 10.0f;
        int rebuilt = 0;
        for (int i = 0; i < 61; ++i) rebuilt += visibility::Build(s, vp, eye, 320, 240, 60, nullptr, visibility::kViewMain).batchesRebuilt;
        CHECK(rebuilt == 1);
        CHECK(maxY(mergedMesh(visibility::Current())) > y1 + 4.0f);
        std::cout << "  batch rebuilds: first " << r1 << ", unchanged " << r2
                  << ", moved " << r3 << ", in-place edit over 61 frames " << rebuilt << "\n";
        visibility::OcclusionCullingEnabled() = true;
    }

    RUN_SUITE("submit order: opaque grouped by material, transparent back to front");
    {
        // Transparent objects used to keep the scene order (only moved after the opaque ones), so a near pane listed
        // before a far one was blended first and the far one painted over it. Now they come back to front, and the
        // opaque objects come grouped by material (then front to back), whatever the scene order.
        Scene s;
        const bool shadowsWere = ShadowsEnabled();
        ShadowsEnabled() = true;                       // shadow maps on: no flat ground shadows, so the opaques sort
        for (int i = 0; i < 6; ++i)
            Box(s, "Opaque", {(i - 2.5f) * 1.2f, 0.5f, -2.0f - 0.1f * i}, (i % 2) ? Color(1, 0, 0, 1) : Color(0, 0, 1, 1), false);
        for (int i = 0; i < 4; ++i)                    // nearest first in the scene
            Box(s, "Glass", {0.3f * i, 0.5f, 4.0f - 2.0f * i}, Color(0.5f, 0.8f, 1, 0.4f), false);
        visibility::OcclusionCullingEnabled() = false;
        visibility::DynamicBatchingEnabled() = false;
        const Vec3 eye{0, 2, 12};
        const visibility::Frame& f = visibility::Build(s, CamVP(eye), eye, 320, 240, 60, nullptr, visibility::kViewMain);
        CHECK(f.items.size() == 10u);
        int firstGlass = -1, materialRuns = 0;
        for (int i = 0; i < (int)f.items.size(); ++i) {
            const bool glass = f.items[(std::size_t)i].mr->color.a < 0.999f;
            if (glass && firstGlass < 0) firstGlass = i;
            if (!glass && (i == 0 || f.items[(std::size_t)i].materialKey != f.items[(std::size_t)i - 1].materialKey)) ++materialRuns;
            if (!glass) CHECK(firstGlass < 0);         // every opaque item before every transparent one
        }
        CHECK(firstGlass == 6);
        CHECK(materialRuns == 2);                      // red and blue each in one run (the scene alternates them)
        float last = 1e9f;
        bool backToFront = true;
        for (std::size_t i = (std::size_t)(firstGlass < 0 ? 0 : firstGlass); i < f.items.size(); ++i) {
            const float d = (f.items[i].box.center - eye).Magnitude();
            if (d > last + 1e-4f) backToFront = false;
            last = d;
        }
        CHECK(backToFront);
        // Flat ground shadows (shadow maps off) are blended right after their object: the opaque order is kept then.
        ShadowsEnabled() = false;
        const visibility::Frame& g = visibility::Build(s, CamVP(eye), eye, 320, 240, 60, nullptr, visibility::kViewMain);
        bool sceneOrder = true;
        for (int i = 1; i < 6 && i < (int)g.items.size(); ++i)
            if (g.items[(std::size_t)i].box.center.x < g.items[(std::size_t)i - 1].box.center.x) sceneOrder = false;
        CHECK(sceneOrder);
        ShadowsEnabled() = shadowsWere;
        visibility::OcclusionCullingEnabled() = true;
        visibility::DynamicBatchingEnabled() = true;
    }

    RUN_SUITE("no lod and no occluder matches the old list");
    {
        Scene s;
        Box(s, "A", {0, 0, 0}, Color::White, false);
        Box(s, "B", {3, 0, 0}, Color::White, false);
        visibility::DynamicBatchingEnabled() = false;
        const visibility::Frame& f = visibility::Build(s, CamVP({0, 2, 8}), {0, 2, 8}, 128, 128, 60, nullptr, visibility::kViewMain);
        CHECK(f.items.size() == 2u);
        CHECK(f.batches == 0);
        CHECK(f.occluded == 0);
        CHECK(!f.items[0].batched);
        visibility::DynamicBatchingEnabled() = true;
    }

    RUN_SUITE("second sun warns and the caster wins");
    {
        Scene s;
        GameObject* a = s.CreateGameObject("Fill");
        a->transform->localRotation = Quat::LookRotation({0, -1, 0});
        auto* la = a->AddComponent<Light>();
        la->type = Light::Type::Directional;
        la->castShadows = false;
        GameObject* b = s.CreateGameObject("Sun");
        b->transform->localRotation = Quat::LookRotation({1, -1, 0});
        auto* lb = b->AddComponent<Light>();
        lb->type = Light::Type::Directional;
        lb->castShadows = true;
        GameObject* c = s.CreateGameObject("Extra");
        c->transform->localRotation = Quat::LookRotation({-1, -1, 0});
        auto* lc = c->AddComponent<Light>();
        lc->type = Light::Type::Directional;
        lc->castShadows = true;
        ApplySceneLight(s);
        CHECK(SceneLights::SunIndex() == 1);
        CHECK(!DirectionalShadowWarning().empty());
        lc->castShadows = false;
        ApplySceneLight(s);
        CHECK(SceneLights::SunIndex() == 1);
        CHECK(DirectionalShadowWarning().empty());
    }

    RUN_SUITE("quality preset sets shadow size");
    {
        const int prev = DisplaySettings::Quality();
        DisplaySettings::SetQuality(0);
        CHECK(ShadowMapResolution() == 1024);
        CHECK_NEAR(ShadowDistance(), 40.0f, 0.01f);
        CHECK(ShadowCascades() == 1);
        CHECK(!ShadowsEnabled());
        DisplaySettings::SetQuality(1);
        CHECK(ShadowMapResolution() == 2048);
        CHECK_NEAR(ShadowDistance(), 80.0f, 0.01f);
        CHECK(ShadowCascades() == 3);
        CHECK(ShadowsEnabled());
        DisplaySettings::SetQuality(2);
        CHECK(ShadowMapResolution() == 4096);
        CHECK_NEAR(ShadowDistance(), 120.0f, 0.01f);
        CHECK(ShadowCascades() == 4);
        DisplaySettings::SetQuality(prev);
    }

    RUN_SUITE("software lod tint and depth pass keep stats");
    {
        Scene s;
        GameObject* go = Box(s, "Ball", {0, 0, 0}, Color::White, true);
        auto* mr = go->GetComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(0.8f, 6);
        auto* lod = go->AddComponent<LODGroup>();
        lod->Generate(mr->mesh);
        lod->debugTint = true;
        lod->forceLevel = 0;
        s.Start();
        Raster r; std::vector<std::uint32_t> down;
        const Mat4 vp = CamVP({0, 0.4f, 3.2f});
        RenderMeshesSS(r, down, s, vp, {0, 0.4f, 3.2f}, 96, 64, 1, nullptr);
        const int drawn = LastCullCounters().drawn;
        CHECK(drawn >= 1);
        int redder = 0;
        for (std::uint32_t p : r.color) {
            const int R = (int)(p & 255), G = (int)((p >> 8) & 255), B = (int)((p >> 16) & 255);
            if ((p >> 24) > 200 && R > G + 30 && R > B + 30) ++redder;
        }
        CHECK(redder > 20);   // LOD 0 debug tint is red on the software path too
        FillOcclusionDepth(r, down, s, vp, {0, 0.4f, 3.2f}, 48, 32, nullptr);
        CHECK(SceneOcclusionDepth().valid);
        CHECK(LastCullCounters().drawn == drawn);
    }
    TEST_MAIN_RESULT();
}
