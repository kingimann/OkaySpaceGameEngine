#include "test_framework.hpp"
#include <Okay.hpp>
#include <cstdio>
#include <vector>

using namespace okay;

int main() {
    RUN_SUITE("software_renderer");

    // --- Depth test (W-buffer: depth = 1/w, so LARGER = nearer) ---
    {
        Raster r; r.Resize(10, 10);
        r.Clear(0xFF000000u);                       // opaque black
        std::uint32_t red  = 0xFF0000FFu;           // ABGR: red
        std::uint32_t blue = 0xFFFF0000u;           // ABGR: blue
        // A big FAR blue triangle (small 1/w), then a big NEAR red one (large 1/w).
        r.Triangle(0, 0, 0.2f,  10, 0, 0.2f,  0, 10, 0.2f, blue);   // far
        r.Triangle(0, 0, 1.0f,  10, 0, 1.0f,  0, 10, 1.0f, red);    // near
        CHECK(r.Get(1, 1) == red);                  // near wins
        CHECK(r.Depth(1, 1) >= 0.99f);              // stored the near 1/w

        // Now draw a FARTHER triangle (even smaller 1/w) AFTER — it must NOT overwrite.
        r.Triangle(0, 0, 0.1f,  10, 0, 0.1f,  0, 10, 0.1f, blue);
        CHECK(r.Get(1, 1) == red);                  // still red (depth rejected the far one)
    }

    // --- Pixels outside the triangle are untouched ---
    {
        Raster r; r.Resize(8, 8);
        r.Clear(0xFF112233u);
        r.Triangle(0, 0, 1.0f, 2, 0, 1.0f, 0, 2, 1.0f, 0xFFFFFFFFu); // small corner tri
        CHECK(r.Get(7, 7) == 0xFF112233u);          // far corner unchanged
    }

    // --- RenderMeshes fills the buffer for a cube facing the camera ---
    {
        Scene scene("R");
        GameObject* go = scene.CreateGameObject("Cube");
        go->AddComponent<MeshRenderer>()->color = Color::FromBytes(200, 50, 50);

        Raster r; r.Resize(64, 64);
        r.Clear(0xFF000000u);
        // Camera at +Z looking at origin.
        Mat4 view = Mat4::LookAt({0, 0, 4}, {0, 0, 0}, Vec3::Up);
        Mat4 proj = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
        RenderMeshes(r, scene, proj * view, {0, 0, 4});

        // The center pixel should be covered by the cube (not the black clear).
        CHECK(r.Get(32, 32) != 0xFF000000u);
        // Depth there is finite (something was drawn).
        CHECK(r.Depth(32, 32) < 1e29f);
    }

    // --- Frustum cull: a mesh far off to the side isn't drawn ---
    {
        Scene scene("Cull");
        GameObject* go = scene.CreateGameObject("Cube");
        go->AddComponent<MeshRenderer>()->color = Color::FromBytes(200, 50, 50);
        go->transform->localPosition = {1000, 0, 0};   // way off-screen to the right

        Raster r; r.Resize(64, 64);
        r.Clear(0xFF000000u);
        Mat4 view = Mat4::LookAt({0, 0, 4}, {0, 0, 0}, Vec3::Up);
        Mat4 proj = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
        RenderMeshes(r, scene, proj * view, {0, 0, 4});
        CHECK(r.Get(32, 32) == 0xFF000000u);           // nothing rasterized
    }

    // --- Distance fog tints a far surface toward the fog color ---
    {
        auto centerColor = [](bool fog) {
            Scene scene("Fog");
            GameObject* go = scene.CreateGameObject("Plane");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube();
            mr->color = Color::FromBytes(200, 0, 0);   // red
            mr->unlit = true;                          // isolate fog from shading
            go->transform->localPosition = {0, 0, -40};
            scene.renderSettings.fog = fog;
            scene.renderSettings.fogColor = Color::FromBytes(0, 0, 255); // blue
            scene.renderSettings.fogStart = 10.0f;
            scene.renderSettings.fogEnd = 60.0f;
            Raster r; r.Resize(64, 64); r.Clear(0xFF000000u);
            Mat4 view = Mat4::LookAt({0, 0, 4}, {0, 0, 0}, Vec3::Up);
            Mat4 proj = Mat4::Perspective(60.0f, 1.0f, 0.1f, 200.0f);
            RenderMeshes(r, scene, proj * view, {0, 0, 4});
            return r.Get(32, 32);
        };
        std::uint32_t noFog = centerColor(false);
        std::uint32_t withFog = centerColor(true);
        CHECK(noFog != 0xFF000000u);                   // the cube was drawn
        CHECK(withFog != noFog);                       // fog changed the color
        // With blue fog, the blue channel (ABGR: bits 16-23) should rise.
        int bNo = (int)((noFog >> 16) & 0xFF);
        int bFog = (int)((withFog >> 16) & 0xFF);
        CHECK(bFog > bNo);
    }

    // --- Watertight: a quad split into two triangles sharing a diagonal must have
    //     NO crack (every interior pixel covered) and the top-left fill rule means no
    //     pixel is owned by both triangles (no overlap z-fight shimmer). ---
    {
        Raster r; r.Resize(32, 32);
        r.Clear(0xFF000000u);                       // black background
        std::uint32_t white = 0xFFFFFFFFu;
        // Quad corners (4..28). Two triangles share the diagonal (4,4)-(28,28).
        r.Triangle(4, 4, 1.0f,  28, 4, 1.0f,  28, 28, 1.0f, white);  // upper-right
        r.Triangle(4, 4, 1.0f,  28, 28, 1.0f, 4, 28, 1.0f, white);   // lower-left
        // Every pixel well inside the quad must be filled — no dashed crack on the
        // shared diagonal.
        int gaps = 0;
        for (int y = 6; y <= 26; ++y)
            for (int x = 6; x <= 26; ++x)
                if (r.Get(x, y) != white) ++gaps;
        CHECK(gaps == 0);

        // The diagonal pixels themselves are covered (the shared edge isn't dropped).
        CHECK(r.Get(16, 16) == white);
        CHECK(r.Get(10, 10) == white);
        CHECK(r.Get(22, 22) == white);
    }

    // --- Bands on the job system: the picture is the same whatever the split (one thread, a pool of 3, a pool of 7) ---
    //     ParallelRows hands bands of rows to EngineJobs(); every pixel must come out exactly as one thread draws it.
    {
        Scene scene("Bands");
        GameObject* ground = scene.CreateGameObject("Ground");
        auto* gm = ground->AddComponent<MeshRenderer>(); gm->mesh = Mesh::Plane(20.0f); gm->color = Color::FromBytes(150, 154, 150);
        for (int i = 0; i < 6; ++i) {
            GameObject* go = scene.CreateGameObject("S" + std::to_string(i));
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = (i % 2) ? Mesh::Sphere() : Mesh::Cube();
            mr->color = Color::FromBytes((std::uint8_t)(60 + 30 * i), 90, (std::uint8_t)(200 - 25 * i));
            go->transform->localPosition = {-3.0f + 1.2f * (float)i, 0.5f, (float)(i % 3) - 1.0f};
        }
        GameObject* sun = scene.CreateGameObject("Sun");
        sun->AddComponent<Light>()->type = Light::Type::Directional;
        sun->transform->SetRotation(Quat::Euler(50.0f, -30.0f, 0.0f));
        const Vec3 eye{4.0f, 4.0f, 7.0f};
        const Mat4 vp = Mat4::Perspective(60.0f, 200.0f / 150.0f, 0.1f, 200.0f) * Mat4::LookAt(eye, {0, 0, 0}, Vec3::Up);
        auto draw = [&](int workers) {
            JobSystem js(workers);
            SetEngineJobs(&js);
            Raster r; std::vector<std::uint32_t> down;
            ApplySceneLight(scene);
            const std::uint32_t* px = RenderMeshesSS(r, down, scene, vp, eye, 200, 150, 1, nullptr);
            std::vector<std::uint32_t> out(px, px + 200 * 150);
            SetEngineJobs(nullptr);
            return out;
        };
        const std::vector<std::uint32_t> one = draw(0), three = draw(3), seven = draw(7);
        int lit = 0;
        for (std::uint32_t p : one) if (p >> 24) ++lit;
        CHECK(lit > 200 * 150 / 4);                    // the scene covers the picture
        CHECK(one == three);
        CHECK(one == seven);
    }

    // --- Edge anti-aliasing (FXAA, on by default): a slanted edge drawn at one sample per pixel is nearer the 4x4
    //     supersampled picture (the reference: 16 samples per pixel averaged) than the same edge without it. ---
    {
        Scene scene("AA");
        GameObject* go = scene.CreateGameObject("Tilted");
        auto* mr = go->AddComponent<MeshRenderer>(); mr->mesh = Mesh::Cube(); mr->color = Color::FromBytes(240, 240, 240); mr->unlit = true;
        go->transform->SetRotation(Quat::Euler(0.0f, 0.0f, 17.0f));
        const Vec3 eye{0, 0, 3.2f};
        const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, {0, 0, 0}, Vec3::Up);
        const int N = 96;
        auto draw = [&](int ss, bool fxaa) {
            const bool was = FXAAEnabled();
            FXAAEnabled() = fxaa;
            Raster r; std::vector<std::uint32_t> down;
            const std::uint32_t* px = RenderMeshesSS(r, down, scene, vp, eye, N, N, ss, nullptr);
            std::vector<std::uint32_t> out(px, px + N * N);
            FXAAEnabled() = was;
            return out;
        };
        const std::vector<std::uint32_t> ref = draw(4, false), aa = draw(1, true), hard = draw(1, false);
        auto err = [&](const std::vector<std::uint32_t>& a) {   // mean difference in green over the pixels near an edge
            double sum = 0; int n = 0;
            for (int i = 0; i < N * N; ++i) {
                const int rg = (int)((ref[(std::size_t)i] >> 8) & 255u);
                if (rg < 8 || rg > 232) continue;   // only where the reference is part covered: the edge
                sum += std::abs((int)((a[(std::size_t)i] >> 8) & 255u) - rg); ++n;
            }
            return n ? sum / n : 0.0;
        };
        const double eAA = err(aa), eHard = err(hard);
        std::printf("    edge error against 4x4 supersampling: FXAA %.1f, none %.1f (of 255)\n", eAA, eHard);
        CHECK(eHard > 0.0);
        CHECK(eAA < eHard);     // closer to the reference
        CHECK(eAA < 60.0);      // and within a plain tolerance of it
    }

    // --- An unlit surface shows its material colour, as on the GPU renderers (their unlit shader returns before the
    //     filmic tonemap they give lit surfaces). The software renderer tonemapped the whole frame afterwards, so an
    //     unlit (200, 120, 40) came out (191, 152, 58) and the Direct3D 11 / 12 checks against it failed (Windows test
    //     run, 2026-12-04). A lit surface still gets the curve, and with a post chain (here the scene's exposure) every
    //     pixel goes through it, as on the GPU. ---
    {
        auto centre = [](bool unlit, float exposure) {
            Scene scene("unlit");
            GameObject* go = scene.CreateGameObject("Box");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.2f); mr->color = Color::FromBytes(200, 120, 40); mr->unlit = unlit;
            scene.CreateGameObject("Sun")->AddComponent<Light>();
            scene.renderSettings.post.exposure = exposure;
            scene.Start(); scene.Update(0.0f);
            ApplySceneLight(scene);
            const Vec3 eye{0, 0, 4};
            const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, {0, 0, 0}, Vec3::Up);
            Raster r; std::vector<std::uint32_t> down;
            const std::uint32_t* px = RenderMeshesSS(r, down, scene, vp, eye, 32, 32, 1, nullptr);
            return px[16 * 32 + 16];
        };
        const std::uint32_t u = centre(true, 1.0f);
        std::printf("  unlit box: %u %u %u (material 200 120 40)\n", u & 255u, (u >> 8) & 255u, (u >> 16) & 255u);
        CHECK((u & 255u) == 200 && ((u >> 8) & 255u) == 120 && ((u >> 16) & 255u) == 40);
        const std::uint32_t chain = centre(true, 2.0f);   // the scene's exposure: a post chain on the GPU, the curve for all
        CHECK(chain != u);
        CHECK(centre(false, 1.0f) != u);                   // lit: shaded and tonemapped
    }

    TEST_MAIN_RESULT();
}
