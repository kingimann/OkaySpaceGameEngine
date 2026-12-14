// OkayRenderer's shader pipeline through bgfx itself (docs/rendering/okay_renderer_shaders.md, "Tests"):
//   1. bgfx's Noop renderer: every engine program, for every target we make (glsl, spirv, msl), handed to
//      Device::CreateProgram (ProgramDesc::binaries). bgfx's own createShader reads each file (its magic, version, uniform table,
//      code, attributes) and createProgram pairs the stages by their hashes, so a program that comes back valid passed
//      bgfx's own reader. A vertex and a fragment stage that do not belong together are refused (bgfx checks the hashes).
//   2. bgfx's OpenGL renderer on Mesa under Xvfb (skipped without a display): the clear program and the lit program with
//      one light drawn into a read-back target, pixels checked against hand-worked values.
#include "test_framework.hpp"
#include "okr_engine_programs.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/ShaderCache.hpp"
#include "okay/Render/RHI/PostChain.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::okr;

namespace {

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}
const std::string kDir = std::string(OKAY_SOURCE_DIR) + "/assets/shaders/okr/";

ProgramBinaries Build(const std::string& name, ShaderTarget t, const std::string& surface = std::string(),
                      std::vector<std::pair<std::string, float>> defines = {}) {
    oshader::ProgramOptions o;
    o.surface = surface;
    o.defines = std::move(defines);
    return BuildProgram(ReadFile(kDir + name + ".okayshader"), o, t, name);
}

ProgramHandle Make(Device& dev, const ProgramBinaries& b) {
    if (!b.ok) { std::printf("  build: %s\n", b.error.c_str()); return {}; }
    ProgramDesc d = ToProgramDesc(b);
    // bgfx's Noop renderer reads every container (createShader) and pairs the stages (createProgram) whatever the code
    // is for: label SPIR-V and MSL containers as the Noop device's language so they reach bgfx's reader too.
    if (dev.GetCaps().backend == Backend::Noop) for (ProgramBinary& pb : d.binaries) pb.language = dev.GetCaps().shaderLanguage;
    const ProgramHandle h = dev.CreateProgram(d);
    if (!h.Valid()) std::printf("  %s: %s\n", b.info.name.c_str(), dev.LastError().c_str());
    return h;
}

} // namespace

int main() {
    RUN_SUITE("okr_shaders_bgfx");

    TEST_STEP("bgfx Noop: every program, every target, through bgfx's own reader");
    {
        Config cfg; cfg.backend = Backend::Noop; cfg.readEnvironment = false; cfg.allowSoftwareFallback = false;
        auto r = OkayRenderer::Create(cfg);
        if (!r || r->ActiveBackend() != Backend::Noop || !r->GetDevice()) {
            std::printf("SKIP: bgfx's Noop renderer did not start (a build without bgfx?)\n");
            return 77;
        }
        Device& dev = *r->GetDevice();
        int made = 0;
        std::vector<std::pair<std::string, std::string>> cases;   // program, surface
        for (const std::string& n : okrtest::EnginePrograms()) cases.push_back({n, ""});
        cases.push_back({"lit", ReadFile(kDir + "terrain.okayshader")});
        cases.push_back({"lit", ReadFile(kDir + "water.okayshader")});
        for (const rhi::PostSource& ps : rhi::PostSources()) cases.push_back({"post", ps.text});
        for (ShaderTarget t : {ShaderTarget::Glsl, ShaderTarget::Spirv, ShaderTarget::Msl}) {
            for (const auto& c : cases) {
                const ProgramBinaries b = Build(c.first, t, c.second);
                CHECK(b.ok);
                const ProgramHandle h = Make(dev, b);
                CHECK(h.Valid());
                if (!h.Valid()) continue;
                ++made;
                for (const UniformDecl& u : UniformsOf(b)) CHECK(dev.FindUniform(h, u.name).Valid());
                dev.Destroy(h);
            }
            const ProgramBinaries skinned = Build("lit", t, "", {{"SKINNED", 1.0f}});
            const ProgramHandle hs = Make(dev, skinned);
            CHECK(hs.Valid());
            if (hs.Valid()) { ++made; dev.Destroy(hs); }
        }
        std::printf("  %d programs accepted by bgfx (Noop)\n", made);
        // The UI vertex stage with the clear fragment stage: other varyings, other hash: bgfx refuses the pair.
        const ProgramBinaries ui = Build("ui", ShaderTarget::Glsl), clear = Build("clear", ShaderTarget::Glsl);
        ProgramDesc mixed = ToProgramDesc(ui);
        mixed.binaries[0].fragment = clear.fragment;
        CHECK(!dev.CreateProgram(mixed).Valid());
        ProgramDesc empty;
        CHECK(!dev.CreateProgram(empty).Valid());
        // Capability: a backend is offered only when its shaders can be had.
        std::string why;
        CHECK(BackendShadersAvailable(Backend::OpenGL, false) && BackendShadersAvailable(Backend::Vulkan, false) && BackendShadersAvailable(Backend::Metal, false));
        CHECK(!BackendShadersAvailable(Backend::Software, true, &why));
#ifndef _WIN32
        CHECK(!BackendShadersAvailable(Backend::Direct3D11, false, &why) && BackendShadersAvailable(Backend::Direct3D11, true));
#endif
        ShaderTarget t;
        CHECK(ShaderTargetFor(Backend::Direct3D12, t) && t == ShaderTarget::Dxbc && !ShaderTargetFor(Backend::Auto, t));
    }

    TEST_STEP("bgfx OpenGL: the clear and lit programs drawn and read back");
    if (!std::getenv("DISPLAY")) {
        std::printf("  (no $DISPLAY: the OpenGL part runs under tests/run_under_xvfb.sh)\n");
        TEST_MAIN_RESULT();
    }
    {
        Config cfg; cfg.backend = Backend::OpenGL; cfg.readEnvironment = false; cfg.allowSoftwareFallback = false;
        auto r = OkayRenderer::Create(cfg);
        if (!r || r->ActiveBackend() != Backend::OpenGL || !r->GetDevice()) {
            std::printf("  (bgfx's OpenGL renderer did not start here: the OpenGL part was not run)\n");
            TEST_MAIN_RESULT();
        }
        Device& dev = *r->GetDevice();
        ShaderTarget t;
        CHECK(ShaderTargetFor(dev.GetCaps().backend, t) && t == ShaderTarget::Glsl);
        constexpr int W = 32, H = 32;
        RenderTargetDesc rd; rd.width = W; rd.height = H; rd.readBack = true;
        const RenderTargetHandle rt = dev.CreateRenderTarget(rd);
        CHECK(rt.Valid());
        ViewDesc vd; vd.target = rt; vd.width = W; vd.height = H; vd.clearColor = true; vd.clearDepth = true;
        RenderState st; st.depth = RenderState::Depth::Off; st.cull = RenderState::Cull::None;
        std::vector<std::uint8_t> px((std::size_t)W * H * 4);
        auto centre = [&](int c) { return (int)px[((std::size_t)(H / 2) * W + W / 2) * 4 + (std::size_t)c]; };

        {   // clear: one colour
            const ProgramHandle prog = Make(dev, Build("clear", t));
            CHECK(prog.Valid());
            if (prog.Valid()) {
                const float quad[] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
                VertexLayout L; L.Add(Attrib::Position, 2);
                const float col[4] = {0.25f, 0.5f, 0.75f, 1.0f};
                dev.SetView(0, vd);
                dev.SetUniform(dev.FindUniform(prog, "u_clearColor"), col);
                CHECK(dev.SetTransientVertices(L, quad, 6));
                dev.SetState(st);
                dev.Submit(0, prog);
                dev.Frame();
                CHECK(dev.ReadRenderTarget(rt, px.data()));
                std::printf("  clear: %d %d %d %d\n", centre(0), centre(1), centre(2), centre(3));
                CHECK(std::abs(centre(0) - 64) <= 1 && std::abs(centre(1) - 128) <= 1 && std::abs(centre(2) - 191) <= 1);
                dev.Destroy(prog);
            }
        }
        {   // lit: one white sun straight on, then 60 degrees off (u_object and u_viewProjection identity)
            const ProgramBinaries litB = Build("lit", t);
            const ProgramHandle prog = Make(dev, litB);
            CHECK(prog.Valid());
            // Every sampler gets a picture: a 1 x 1 white one, or a 1 x 1 black cube for lit's cube samplers (OpenGL
            // refuses a draw whose 2D and cube samplers share a unit, which unbound ones do).
            const std::uint8_t white[4] = {255, 255, 255, 255}, black[4] = {0, 0, 0, 255};
            TextureDesc wd; wd.width = wd.height = 1;
            const TextureHandle whiteTex = dev.CreateTexture(wd, white);
            TextureLevel faces[6];
            for (TextureLevel& f : faces) { f.data = black; f.bytes = 4; }
            TextureDesc cd; cd.width = cd.height = 1; cd.cube = true;
            const TextureHandle blackCube = dev.CreateTextureLevels(cd, faces, 1);
            CHECK(whiteTex.Valid() && blackCube.Valid());
            if (prog.Valid()) {
                const float v[] = {   // position, normal, colour
                    -1, -1, 0, 0, 0, 1, 1, 1, 1, 1,   1, -1, 0, 0, 0, 1, 1, 1, 1, 1,   1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                    -1, -1, 0, 0, 0, 1, 1, 1, 1, 1,   1, 1, 0, 0, 0, 1, 1, 1, 1, 1,   -1, 1, 0, 0, 0, 1, 1, 1, 1, 1};
                VertexLayout L; L.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::Color0, 4);
                auto set = [&](const char* n, float x, float y, float z, float w) {
                    const float val[4] = {x, y, z, w};
                    const UniformHandle u = dev.FindUniform(prog, n);
                    CHECK(u.Valid());
                    dev.SetUniform(u, val);
                };
                auto draw = [&](float dy, float dz) {
                    dev.SetView(0, vd);
                    const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                    dev.SetUniform(dev.FindUniform(prog, "u_object"), id);
                    dev.SetUniform(dev.FindUniform(prog, "u_viewProjection"), id);
                    set("okp_baseColor", 0.5f, 0.25f, 1.0f, 0);
                    set("okp_tiling", 1, 1, 0, 0);
                    set("okp_opacity", 1, 0, 0, 0);
                    set("okp_glossExponent", 32, 0, 0, 0);
                    set("u_eye", 0, 0, 5, 0);
                    set("u_lightCount", 1, 0, 0, 0);
                    set("u_lightPos", 0, 0, 0, 0);
                    set("u_lightDir", 0, dy, dz, 10);
                    set("u_lightColor", 1, 1, 1, 0);
                    for (std::size_t i = 0; i < litB.info.textures.size(); ++i) {
                        const UniformHandle su = dev.FindUniform(prog, ("s_" + litB.info.textures[i].name).c_str());
                        if (su.Valid()) dev.SetTexture((std::uint8_t)i, su, litB.info.textures[i].cube ? blackCube : whiteTex, SamplerDesc{});
                    }
                    CHECK(dev.SetTransientVertices(L, v, 6));
                    dev.SetState(st);
                    dev.Submit(0, prog);
                    dev.Frame();
                    CHECK(dev.ReadRenderTarget(rt, px.data()));
                };
                draw(0.0f, -1.0f);
                std::printf("  lit, light straight on: %d %d %d\n", centre(0), centre(1), centre(2));
                CHECK(std::abs(centre(0) - 128) <= 1 && std::abs(centre(1) - 64) <= 1 && std::abs(centre(2) - 255) <= 1);
                draw(0.8660254f, -0.5f);
                std::printf("  lit, light at 60 degrees: %d %d %d\n", centre(0), centre(1), centre(2));
                CHECK(std::abs(centre(0) - 64) <= 1 && std::abs(centre(1) - 32) <= 1 && std::abs(centre(2) - 128) <= 1);
                dev.Destroy(prog);
            }
            dev.Destroy(whiteTex);
            dev.Destroy(blackCube);
        }
        dev.Destroy(rt);
    }
    TEST_MAIN_RESULT();
}
