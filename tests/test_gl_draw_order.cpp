#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Platform/Platform.hpp"
#include "gl_test_context.hpp"
#include "okay/Debug/RenderStats.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include <cstdio>
#include <memory>
#include <vector>

using namespace okay;

// The OpenGL renderer's draw order (docs/rendering/rhi.md "Upgrade round"). Transparent objects are drawn back to front
// whatever their order in the scene: two half-transparent panes, the NEAR one first in the scene, must show the near
// pane's colour on top where they overlap (the far pane blended first, then the near one over it). Before the change
// they were drawn in scene order, so the far pane was blended over the near one. Also: objects with the same material
// set only their matrices (the colour pass skips per-object constants that did not change), and static meshes draw
// through an index buffer with the same pixels as before. Runs on a real GL context (Mesa's software GL under Xvfb,
// through tests/run_under_xvfb.sh); skips (77) without a display or GL.
namespace {
int Ch(std::uint32_t v, int k) { return (int)((v >> (k * 8)) & 0xFF); }

MeshRenderer* Pane(Scene& s, const char* name, float z, Color c) {
    GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = {0, 0, z};
    go->transform->localScale = {3, 3, 0.05f};
    auto* mr = go->AddComponent<MeshRenderer>();
    mr->mesh = Mesh::Cube(1.0f);
    mr->color = c;
    mr->unlit = true;
    mr->castShadows = false;
    mr->groundShadow = false;
    return mr;
}
}

int main() {
    RUN_SUITE("gl_draw_order");
    std::unique_ptr<platform::Window> win;
    if (const int skip = gltest::OpenContext("gl_draw_order", 64, 64, win)) return skip;
    auto gl = std::make_unique<GLRenderer>();
    SkyPassEnabled() = false;
    const int W = 64, H = 64;
    const Vec3 eye{0, 0, 6};
    const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});

    {
        Scene s("panes");
        Pane(s, "Near red", 1.0f, Color(1, 0, 0, 0.5f));    // first in the scene
        Pane(s, "Far blue", -1.0f, Color(0, 0, 1, 0.5f));
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const std::uint32_t* px = gl->RenderToPixels(s, vp, eye, W, H, 1, 0.0f, 0.0f, 0.0f, 1.0f);
        CHECK(px != nullptr);
        if (px) {
            const std::uint32_t c = px[32 * W + 32];
            // Back to front over black: blue first, then the red pane blended over it, so red dominates the overlap and
            // blue is what shows through. Measured on Mesa llvmpipe: 192,0,48 now; 48,0,192 with the old scene order
            // (the far blue pane blended last, over the near red one): the same numbers with red and blue swapped.
            std::printf("  overlap rgb=%d,%d,%d (near red on top: red above blue)\n", Ch(c, 0), Ch(c, 1), Ch(c, 2));
            CHECK(Ch(c, 0) > Ch(c, 2) + 100);
            CHECK(Ch(c, 2) > 20);                       // the far pane still shows through
            CHECK(Ch(c, 1) == 0);
        }
    }

    {
        // Twenty boxes in two materials, interleaved in the scene: grouped by material, the colour pass sets the
        // material's constants once per group instead of once per object.
        Scene s("boxes");
        s.CreateGameObject("Sun")->AddComponent<Light>();
        for (int i = 0; i < 20; ++i) {
            GameObject* go = s.CreateGameObject("Box");
            go->transform->localPosition = {(float)(i % 5) - 2.0f, (float)(i / 5) - 1.5f, 0.0f};
            go->transform->localScale = {0.5f, 0.5f, 0.5f};
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = (i % 2) ? Color(0.9f, 0.4f, 0.1f, 1) : Color(0.1f, 0.5f, 0.9f, 1);
        }
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const std::uint32_t* px = nullptr;
        for (int i = 0; i < 3; ++i) px = gl->RenderToPixels(s, vp, eye, W, H, 1, 0.0f, 0.0f, 0.0f, 1.0f);
        CHECK(px != nullptr);
        const GpuFrameStats st = RenderStatsCollector::Global().Last();
        std::printf("  20 boxes, 2 materials: %u draws, %u constants set, %u material switches, %u uploads\n",
                    st.drawCalls, st.uniformSets, st.materialSwitches, st.bufferUploads);
        CHECK(st.materialSwitches <= 2u);           // grouped: one switch per material
        CHECK(st.uniformSets < 20u * 10u);          // was about 30 per object; now the matrices and the changes
        CHECK(st.bufferUploads == 0u);              // nothing re-uploaded on a steady frame
    }

    gl->Destroy();
    gl.reset();
    win->DestroyGLContext();
    TEST_MAIN_RESULT();
}
