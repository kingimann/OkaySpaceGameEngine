// The RHI's OpenGL backend against its Software backend, on a real GL context (Mesa's software GL
// under Xvfb, through tests/run_under_xvfb.sh); skips (77) without a display or GL.
//   * device, capabilities, texture upload and read-back
//   * the RHI test scene (triangle, indexed cube with depth and culling, textured quad, blending)
//     drawn by both backends: the pictures agree within a small tolerance (edges and 8-bit rounding)
//   * an OkayShader surface through the RHI on both backends
//   * the bloom pass, the first feature moved onto the RHI:
//       - the OpenGL renderer's Bloom (GLRenderer::RenderToPixels with Bloom on and no post chain)
//         equals the bloom pass run by the RHI's OpenGL device on the same frame, pixel for pixel
//       - and the Software device's bloom on that frame within a tolerance
//   * the post chain (rhi::PostChain, round 4): every effect alone and all together, OpenGL against Software
//     (rhitest::RunPostChecks, the same check the Direct3D tests run)
//   OKAY_SHOT_DIR=<folder>          save rhi_gl.png, rhi_software_ref.png, rhi_bloom_*.png, rhi_gl_post_*.png there
//   OKAY_RHI_BLOOM_DUMP=<file>      write the renderer's bloom frame (raw RGBA8)
//   OKAY_RHI_BLOOM_REF=<file>       compare the renderer's bloom frame with such a file, pixel for pixel
//                                   (used once to compare the old OpenGL bloom code with the RHI one)
#include "test_framework.hpp"
#include "rhi_device_checks.hpp"   // rhi_test_scene.hpp, RunPostChecks
#include "frame_particle_scene.hpp"
#include "gl_test_context.hpp"
#include <Okay.hpp>
#include "okay/Platform/Platform.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include "okay/Render/RHI/BloomPass.hpp"
#include "okay/Render/RHI/SurfaceShader.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Debug/RenderStats.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>

using namespace okay;

namespace {

using rhitest::FlipRows;   // rows top-down (the renderer's read-back) <-> bottom-up (RHI order)

bool RunBloom(rhi::Device& dev, const std::vector<std::uint8_t>& frame, int w, int h, float thr, float inten, std::vector<std::uint8_t>& out) {
    rhi::BloomPass bloom;
    if (!bloom.Init(dev)) return false;
    rhi::TextureDesc td; td.width = w; td.height = h; td.renderTarget = true; td.initialData = frame.data();
    rhi::TextureHandle t = dev.CreateTexture(td);
    const bool ok = t && bloom.Apply(t, w, h, thr, inten) && dev.ReadTexture(t, out);
    dev.Destroy(t);
    return ok;
}

void Report(const char* what, const rhitest::Diff& d, std::size_t pixels) {
    std::printf("  %s: max %d, mean %.3f, pixels over the limit %d of %zu\n", what, d.maxDiff, d.mean, d.over, pixels);
}

} // namespace

int main() {
    RUN_SUITE("rhi_gl");
    std::unique_ptr<platform::Window> win;
    if (const int skip = gltest::OpenContext("rhi_gl", 64, 64, win)) return skip;
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    auto gl = rhi::CreateOpenGLDevice();
    auto sw = rhi::CreateSoftwareDevice();
    CHECK(gl != nullptr);
    if (!gl) TEST_MAIN_RESULT();
    std::printf("  device: %s\n", gl->GetCaps().deviceName.c_str());
    CHECK(gl->GetBackend() == rhi::Backend::OpenGL && gl->GetCaps().maxTextureSize >= 1024);

    // ---- Upload and read back ----
    CHECK(rhitest::UploadReadsBack(*gl));

    // ---- The test scene on both backends ----
    {
        const int W = 128, H = 128;
        std::vector<std::uint8_t> a, s; std::string err;
        CHECK(rhitest::DrawTestScene(*gl, W, H, a, &err));
        if (!err.empty()) std::printf("  gl scene: %s\n", err.c_str());
        CHECK(rhitest::DrawTestScene(*sw, W, H, s, &err));
        CHECK(gl->LiveResources() == 0);
        const rhitest::Diff d = rhitest::Compare(a, s, 8);
        Report("scene OpenGL vs Software (limit 8)", d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 50);   // only triangle edges may differ (2%)
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/rhi_gl.png", a, W, H);
            rhitest::SaveUpright(std::string(shots) + "/rhi_software_ref.png", s, W, H);
        }
    }

    // ---- Instanced draws: OpenGL (one glDraw*Instanced) against n separate draws, the fallback and Software ----
    {
        const int W = 96, H = 64, N = 9;
        std::printf("  instancing: %s\n", gl->GetCaps().instancing ? "instanced draws" : "one draw per instance (fallback)");
        rhi::GLDeviceOptions fo; fo.noInstancing = true;
        auto glFallback = rhi::CreateOpenGLDevice(fo);
        CHECK(glFallback != nullptr && !glFallback->GetCaps().instancing);
        for (int indexed = 0; indexed < 2; ++indexed) {
            std::vector<std::uint8_t> one, sep, fb, ref; std::string err;
            const rhi::Stats s0 = gl->GetStats();
            CHECK(rhitest::DrawInstancedScene(*gl, W, H, N, true, indexed != 0, one, &err));
            if (!err.empty()) std::printf("  gl instanced: %s\n", err.c_str());
            const rhi::Stats s1 = gl->GetStats();
            CHECK(s1.instances - s0.instances == (std::uint64_t)N);
            if (gl->GetCaps().instancing) CHECK(s1.draws - s0.draws == 1);
            CHECK(rhitest::DrawInstancedScene(*gl, W, H, N, false, indexed != 0, sep, &err));
            const rhitest::Diff exact = rhitest::Compare(one, sep, 0);
            Report(indexed ? "indexed instanced vs separate draws, OpenGL (exact)" : "instanced vs separate draws, OpenGL (exact)", exact, (std::size_t)W * H);
            CHECK(!one.empty() && exact.over == 0);
            const rhi::Stats f0 = glFallback->GetStats();
            CHECK(rhitest::DrawInstancedScene(*glFallback, W, H, N, true, indexed != 0, fb, &err));
            CHECK(glFallback->GetStats().draws - f0.draws == (std::uint64_t)N);   // one GL draw per instance
            const rhitest::Diff fall = rhitest::Compare(one, fb, 0);
            Report("instanced vs the one-draw-per-instance fallback, OpenGL (exact)", fall, (std::size_t)W * H);
            CHECK(fall.over == 0);
            CHECK(rhitest::DrawInstancedScene(*sw, W, H, N, true, indexed != 0, ref, &err));
            const rhitest::Diff d = rhitest::Compare(one, ref, 2);
            Report("instanced OpenGL vs Software (limit 2)", d, (std::size_t)W * H);
            CHECK(d.over <= W * H / 50 && d.mean < 1.0);   // only quad edges may differ
            if (shots && !indexed) {
                rhitest::SaveUpright(std::string(shots) + "/rhi_instanced_gl.png", one, W, H);
                rhitest::SaveUpright(std::string(shots) + "/rhi_instanced_software.png", ref, W, H);
            }
        }
        CHECK(gl->LiveResources() == 0 && glFallback->LiveResources() == 0);
    }

    // ---- Particles (rhi::ParticlePass): OpenGL against Software, instanced against one draw per particle ----
    {
        const rhitest::ParticleScene sc;
        std::vector<std::uint8_t> one, each, fb, ref; std::string err; std::size_t batches = 0;
        const rhi::Stats s0 = gl->GetStats();
        CHECK(rhitest::DrawParticleScene(*gl, sc, true, one, &err, &batches));
        if (!err.empty()) std::printf("  gl particles: %s\n", err.c_str());
        const rhi::Stats s1 = gl->GetStats();
        if (gl->GetCaps().instancing) CHECK(s1.draws - s0.draws == 1 + batches);
        CHECK(s1.uploads - s0.uploads == 1);   // the frame's instances: one upload
        CHECK(rhitest::DrawParticleScene(*gl, sc, false, each, &err));
        const rhitest::Diff same = rhitest::Compare(one, each, 0);
        Report("particles: one instanced draw per batch vs one draw per particle, OpenGL (exact)", same, (std::size_t)sc.W * sc.H);
        CHECK(!one.empty() && same.over == 0);
        rhi::GLDeviceOptions fo; fo.noInstancing = true;
        auto glFallback = rhi::CreateOpenGLDevice(fo);
        CHECK(glFallback && rhitest::DrawParticleScene(*glFallback, sc, true, fb, &err));
        const rhitest::Diff fall = rhitest::Compare(one, fb, 0);
        Report("particles: instanced vs the fallback, OpenGL (exact)", fall, (std::size_t)sc.W * sc.H);
        CHECK(fall.over == 0);
        CHECK(rhitest::DrawParticleScene(*sw, sc, true, ref, &err));
        const rhitest::Diff d = rhitest::Compare(one, ref, 3);
        Report("particles: OpenGL vs Software (limit 3)", d, (std::size_t)sc.W * sc.H);
        CHECK(d.over <= sc.W * sc.H / 50 && d.mean < 1.0);   // quad edges and sampling may differ a little
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/rhi_particles_gl.png", one, sc.W, sc.H);
            rhitest::SaveUpright(std::string(shots) + "/rhi_particles_software.png", ref, sc.W, sc.H);
        }
        CHECK(gl->LiveResources() == 0 && sw->LiveResources() == 0);
    }

    // ---- Particles inside the OpenGL renderer's frame (GLRenderer::SetDrawParticles; scene and checks: frame_particle_scene.hpp) ----
    {
        auto renderer = std::make_unique<GLRenderer>();
        rhitest::RunFrameParticles(*renderer, shots, "gl_renderer");
        renderer->Destroy();
    }

    // ---- An OkayShader surface on both backends ----
    {
        oshader::Compiled c = oshader::Compile(
            "mode unlit; property color tint = (1.0, 0.8, 0.6); surface { float n = noise(uv * 6.0); albedo = vec3(uv.x, n, uv.y) * tint; }");
        rhi::ShaderDesc sd; std::string err;
        CHECK(c.ok && rhi::ShaderFromSurface(c, sd, &err));
        const Mat4 I; const float eye[3] = {0, 0, 3};
        const std::vector<std::uint8_t> u = rhi::SurfaceUniforms(I.m, I.m, 0.0f, eye, oshader::ResolveProperties(c, ""));
        std::vector<std::uint8_t> pics[2];
        CHECK(rhitest::DrawSurfaceQuad(*gl, sd, u, 64, 64, pics[0]));
        CHECK(rhitest::DrawSurfaceQuad(*sw, sd, u, 64, 64, pics[1]));
        const rhitest::Diff d = rhitest::Compare(pics[0], pics[1], 4);
        Report("surface OpenGL vs Software (limit 4)", d, 64 * 64);
        CHECK(d.over <= 64 * 64 / 100 && d.mean < 1.0);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/rhi_surface_gl.png", pics[0], 64, 64);
            rhitest::SaveUpright(std::string(shots) + "/rhi_surface_software.png", pics[1], 64, 64);
        }
    }

    // ---- The moved feature: the OpenGL renderer's Bloom ----
    {
        const int W = 96, H = 64;
        auto renderer = std::make_unique<GLRenderer>();
        Scene s("bloom");
        GameObject* cube = s.CreateGameObject("Glow");
        auto* mr = cube->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.2f);
        mr->color = Color::FromBytes(255, 240, 200);
        mr->emissive = Color::FromBytes(255, 230, 160);
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(60, 70, 90);
        floor->transform->localPosition = Vec3{0, -1.2f, 0};
        floor->transform->localScale = Vec3{6, 0.2f, 6};
        s.CreateGameObject("Sun")->AddComponent<Light>();
        const Vec3 eye{0, 1.5f, 5};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)W / (float)H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        SkyPassEnabled() = false;
        const float thr = 0.55f, inten = 0.9f;
        BloomThreshold() = thr; BloomIntensity() = inten;
        auto frame = [&](bool bloomOn, std::vector<std::uint8_t>& out) {
            BloomEnabled() = bloomOn;
            const std::uint32_t* px = renderer->RenderToPixels(s, vp, eye, W, H, 1, 0.1f, 0.12f, 0.2f, 0.0f);
            CHECK(px != nullptr);
            out = px ? FlipRows(reinterpret_cast<const std::uint8_t*>(px), W, H) : std::vector<std::uint8_t>((std::size_t)W * H * 4, 0);
        };
        std::vector<std::uint8_t> withBloom, base;
        frame(false, base);
        frame(true, withBloom);
        BloomEnabled() = false;
        const rhitest::Diff changed = rhitest::Compare(withBloom, base, 0);
        std::printf("  renderer bloom changed %d pixels (max %d)\n", changed.over, changed.maxDiff);
        CHECK(changed.over > W * H / 20);   // the glow is visible

        std::vector<std::uint8_t> viaGl, viaSw;
        CHECK(RunBloom(*gl, base, W, H, thr, inten, viaGl));
        CHECK(RunBloom(*sw, base, W, H, thr, inten, viaSw));
        const rhitest::Diff exact = rhitest::Compare(withBloom, viaGl, 0);
        Report("renderer bloom vs RHI OpenGL bloom (exact)", exact, (std::size_t)W * H);
        CHECK(exact.over == 0);
        const rhitest::Diff ref = rhitest::Compare(withBloom, viaSw, 3);
        Report("renderer bloom vs RHI Software bloom (limit 3)", ref, (std::size_t)W * H);
        CHECK(ref.over <= W * H / 200 && ref.mean < 0.5);
        CHECK(gl->LiveResources() == 0 && sw->LiveResources() == 0);

        if (const char* dump = std::getenv("OKAY_RHI_BLOOM_DUMP")) {
            std::ofstream f(dump, std::ios::binary);
            f.write(reinterpret_cast<const char*>(withBloom.data()), (std::streamsize)withBloom.size());
        }
        if (const char* refFile = std::getenv("OKAY_RHI_BLOOM_REF")) {
            std::ifstream f(refFile, std::ios::binary);
            std::vector<std::uint8_t> old((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            const rhitest::Diff od = rhitest::Compare(withBloom, old, 0);
            Report("renderer bloom vs the saved frame (exact)", od, (std::size_t)W * H);
            CHECK(od.over == 0);
        }
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/rhi_bloom_before.png", base, W, H);
            rhitest::SaveUpright(std::string(shots) + "/rhi_bloom_gl.png", withBloom, W, H);
            rhitest::SaveUpright(std::string(shots) + "/rhi_bloom_software.png", viaSw, W, H);
        }
        renderer->Destroy();
    }

    rhitest::RunPostChecks(*gl, "OpenGL", "rhi_gl", shots, nullptr);

    gl.reset();
    win->DestroyGLContext();
    TEST_MAIN_RESULT();
}
