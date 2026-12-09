// OkayRenderer's shader pipeline (docs/rendering/okay_renderer_shaders.md): .okayshader programs to bgfx shader
// binaries, without a GPU and without any other project's tool.
//   1. every engine program (assets/shaders/okr) compiles for every target, alone and with every surface it hosts
//      (the example surfaces, terrain, water, every post-chain pass), with and without SKINNED
//   2. every SPIR-V module passes our own checker, with bgfx's Vulkan bindings (set 0; vertex block 0, fragment block 1;
//      texture stage t: image 2 + t, sampler 18 + t) and locations (attribute i, varying i, colour 0)
//   3. every bgfx container is read back: the magic, the hashes that pair the stages, each uniform's type / count /
//      offset / register count, the samplers' stages, the attribute ids and the block size; damaged containers are
//      refused at every cut length
//   4. the MSL text passes the RHI's MSL checker; the HLSL text declares exactly the offsets the container lists
//   5. the language's program rules (one error each), defines and dead branches, surface splicing
//   6. the shader cache: miss, hit, a changed define / text is a new entry, a damaged entry is a miss, read-only,
//      Precompile over the engine programs
//   7. hot reload: an edit swaps the program, a broken edit keeps the last good one, a surface edit rebuilds the host
#include "test_framework.hpp"
#include "test_sandbox.hpp"
#include "okr_engine_programs.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/Spirv.hpp"
#include "okay/Render/OkayRenderer/ShaderBinary.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/ShaderCache.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include <cmath>
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Render/RHI/RHI.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
using oshader::CompiledProgram;
using oshader::ProgramOptions;
using oshader::ProgramUniform;
using oshader::Stage;

namespace {

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::string();
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}
void WriteFile(const std::string& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}
const std::string kDir = std::string(OKAY_SOURCE_DIR) + "/assets/shaders/okr/";
const std::vector<std::string> kPrograms = okrtest::EnginePrograms();

int g_modules = 0, g_containers = 0, g_programs = 0;

bool Has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

// Everything a compiled program must satisfy, for one compile. `what` names it in failures.
void CheckProgram(const CompiledProgram& p, const std::string& what) {
    if (!p.ok) { std::cerr << "  " << what << ": " << p.FirstError() << "\n"; CHECK(p.ok); return; }
    ++g_programs;
    for (int s = 0; s < 2; ++s) {
        const Stage st = s == 0 ? Stage::Vertex : Stage::Fragment;
        const oshader::ProgramStage& L = p.StageOf(st);
        // SPIR-V: our checker, then bgfx's binding model.
        spirv::ModuleInfo info;
        const std::string bad = spirv::Validate(L.spirv, &info);
        if (!bad.empty()) std::cerr << "  " << what << (s ? " fs" : " vs") << ": " << bad << "\n";
        CHECK(bad.empty());
        ++g_modules;
        CHECK(info.stage == (s == 0 ? spirv::ExecModel::Vertex : spirv::ExecModel::Fragment));
        if (s == 0) {
            CHECK(info.writesPosition);
            CHECK(info.inputLocations.size() == p.attributes.size());
            CHECK(info.outputLocations.size() == p.varyings.size());
        } else {
            CHECK(info.inputLocations.size() == p.varyings.size());
            CHECK(info.outputLocations.size() == (p.writesColor ? 1u : 0u));
        }
        std::set<std::uint32_t> want;
        if (L.blockSize > 0) want.insert(s == 0 ? 0u : 1u);
        for (const ProgramUniform& u : L.uniforms)
            if (u.kind == ProgramUniform::Kind::Sampler) { want.insert(2u + (std::uint32_t)u.offset); want.insert(18u + (std::uint32_t)u.offset); }
        std::size_t stageBuffers = 0;   // read buffers (lit's CLUSTERED lights): binding 2 + stage, as a compute program's
        for (const oshader::ProgramBuffer& pb : p.buffers)
            if (s == 0 ? pb.inVertex : pb.inFragment) { want.insert(2u + (std::uint32_t)pb.stage); ++stageBuffers; }
        const std::set<std::uint32_t> got(info.bindings.begin(), info.bindings.end());   // set 0: (0 << 16) | binding
        CHECK(got == want);
        // The block: in order, 16 per vec4 and 64 per mat4, no gaps; the size is the end of the last member.
        int at = 0;
        for (const ProgramUniform& u : L.uniforms) {
            if (u.kind == ProgramUniform::Kind::Sampler) continue;
            CHECK(u.offset == at);
            at += u.count * (u.kind == ProgramUniform::Kind::Mat4 ? 64 : 16);
        }
        CHECK(at == L.blockSize);
        // MSL: the RHI's own structural checker; the entry point and bgfx's uniform buffer name.
        const std::string msl = rhi::CheckMslText(L.msl);
        if (!msl.empty()) std::cerr << "  " << what << (s ? " fs" : " vs") << " MSL: " << msl << "\n";
        CHECK(msl.empty());
        CHECK(Has(L.msl, std::string(s == 0 ? "vertex " : "fragment ")));
        CHECK(Has(L.msl, " xlatMtlMain("));
        if (L.blockSize > 0) { CHECK(Has(L.msl, "constant _Global& _mtl_u [[buffer(0)]]")); }
        // HLSL: the packoffset of every block member is the container's offset; each sampler at its stage.
        for (const ProgramUniform& u : L.uniforms) {
            if (u.kind == ProgramUniform::Kind::Sampler) {
                CHECK(Has(L.hlsl, u.name + "Texture : register(t" + std::to_string(u.offset) + ")"));
                // A compare texture (a shadow map): the comparison sampler types of each language.
                // A cube texture: the cube sampler and texture types of each language.
                CHECK(Has(L.glsl, u.compare ? "uniform highp sampler2DShadow " + u.name + ";"
                                  : u.cube  ? "uniform samplerCube " + u.name + ";" : "uniform sampler2D " + u.name + ";"));
                CHECK(Has(L.hlsl, (u.compare ? "SamplerComparisonState " : "SamplerState ") + u.name + "Sampler : register(s"));
                CHECK(Has(L.hlsl, (u.cube ? "TextureCube " : "Texture2D ") + u.name + "Texture : register(t"));
                CHECK(Has(L.msl, (u.compare ? "depth2d<float> " : u.cube ? "texturecube<float> " : "texture2d<float> ") + u.name + " [[texture("));
            } else {
                CHECK(Has(L.hlsl, " " + u.name) && Has(L.hlsl, "packoffset(c" + std::to_string(u.offset / 16) + ")"));
                CHECK(Has(L.msl, " " + u.name));
            }
        }
        // GLSL: no #version (bgfx writes it), the fragment output bgfx binds.
        CHECK(!Has(L.glsl, "#version"));
        if (s == 1 && p.writesColor) { CHECK(Has(L.glsl, "out vec4 bgfx_FragColor;")); }
        // The bgfx containers for every target this machine makes, read back.
        for (okr::ShaderTarget t : {okr::ShaderTarget::Glsl, okr::ShaderTarget::Spirv, okr::ShaderTarget::Msl}) {
            const std::vector<std::uint8_t> bytes = okr::WriteShaderBinary(okr::MakeStageBinary(p, st, t));
            okr::ShaderBinary b;
            std::string err;
            CHECK(okr::ReadShaderBinary(bytes.data(), bytes.size(), b, &err));
            ++g_containers;
            CHECK(b.kind == (s == 0 ? 'V' : 'F'));
            CHECK(b.version == okr::kBgfxShaderVersion);
            CHECK(b.uniforms.size() == L.uniforms.size() + (t == okr::ShaderTarget::Spirv ? stageBuffers : 0u));
            for (std::size_t i = 0; i < b.uniforms.size() && i < L.uniforms.size(); ++i) {
                const okr::BinaryUniform& bu = b.uniforms[i];
                const ProgramUniform& u = L.uniforms[i];
                CHECK(bu.name == u.name);
                CHECK(((bu.type & okr::kUniformFragmentBit) != 0) == (s == 1));
                CHECK(bu.num == u.count);
                if (u.kind == ProgramUniform::Kind::Sampler) {
                    CHECK((bu.type & 0x0F) == okr::kUniformSampler && (bu.type & okr::kUniformSamplerBit));
                    CHECK(((bu.type & okr::kUniformCompareBit) != 0) == u.compare);
                    CHECK(bu.regIndex == u.offset + (t == okr::ShaderTarget::Spirv ? 2 : 0));
                    CHECK(bu.texDimension == (u.cube ? okr::kTexDimensionCube : okr::kTexDimension2D));
                } else {
                    const bool mat = u.kind == ProgramUniform::Kind::Mat4;
                    CHECK((bu.type & 0x0F) == (mat ? okr::kUniformMat4 : okr::kUniformVec4));
                    CHECK(bu.regIndex == u.offset);
                    CHECK(bu.regCount == u.count * (mat ? 4 : 1));
                }
            }
            CHECK(b.blockSize == L.blockSize);
            if (s == 0) {
                CHECK(b.attributes.size() == p.attributes.size());
                for (std::uint16_t id : b.attributes) CHECK(id != 0);
                CHECK(b.hashOut == okr::VaryingHash(p));
            } else {
                CHECK(b.hashIn == okr::VaryingHash(p));
                CHECK(b.hashOut == (okr::kFragDataValid | (p.writesColor ? 1u : 0u)));
                CHECK(b.attributes.empty());
            }
            if (t == okr::ShaderTarget::Glsl) { CHECK(std::string(b.code.begin(), b.code.end()) == L.glsl); }
            if (t == okr::ShaderTarget::Msl) { CHECK(std::string(b.code.begin(), b.code.end()) == L.msl); }
            if (t == okr::ShaderTarget::Spirv) {
                CHECK(b.code.size() == L.spirv.size() * 4);
                CHECK(b.code.size() >= 4 && b.code[0] == 0x03 && b.code[1] == 0x02 && b.code[2] == 0x23 && b.code[3] == 0x07);
            }
        }
    }
}

CompiledProgram CompileFile(const std::string& name, const std::string& surface = std::string(),
                            std::vector<std::pair<std::string, float>> defines = {}) {
    ProgramOptions o;
    o.surface = surface;
    o.defines = std::move(defines);
    return oshader::CompileProgram(ReadFile(kDir + name + ".okayshader"), o);
}

const char* kTiny =
    "shader \"tiny\";\nprogram;\n"
    "attribute vec3 a_position;\nattribute vec2 a_texcoord0;\nvarying vec2 v_uv;\n"
    "uniform vec4 u_tint;\nuniform vec4 u_list[4];\nproperty float gain = 2;\ntexture tex;\n"
    "vertex { v_uv = a_texcoord0; clip = u_modelViewProj * vec4(a_position, 1.0); }\n"
    "fragment { vec4 c = sample(tex, v_uv) * u_tint * gain; for i in 0..4 { c += u_list[i]; } color = c; }\n";

// The first error of a program source ("" when it compiles).
std::string ErrorOf(const std::string& src, const ProgramOptions& o = ProgramOptions()) {
    const CompiledProgram p = oshader::CompileProgram(src, o);
    return p.ok ? std::string() : p.errors[0].message;
}
std::string Prog(const std::string& decls, const std::string& vert, const std::string& frag) {
    return "program;\nattribute vec3 a_position;\n" + decls + "\nvertex { " + vert + " }\nfragment { " + frag + " }\n";
}
const std::string kClip = "clip = vec4(a_position, 1.0);";

} // namespace

int main() {
    RUN_SUITE("okr_shaders");

    TEST_STEP("engine programs alone");
    for (const std::string& n : kPrograms) {
        const CompiledProgram p = CompileFile(n);
        CheckProgram(p, n);
        CHECK(p.name.compare(0, 5, "Okay/") == 0);
    }

    TEST_STEP("lit with every surface, and skinned");
    std::vector<std::string> surfaces;
    for (const char* e : {"lava", "rim_glow", "dissolve"}) surfaces.push_back(ReadFile(std::string(OKAY_SOURCE_DIR) + "/examples/shaders/" + e + ".okayshader"));
    surfaces.push_back(ReadFile(kDir + "terrain.okayshader"));
    surfaces.push_back(ReadFile(kDir + "water.okayshader"));
    for (const std::string& s : surfaces) {
        CHECK(!s.empty());
        CHECK(oshader::Compile(s).ok);   // each is a valid surface on its own too (the OpenGL / software renderers)
        const CompiledProgram p = CompileFile("lit", s);
        CheckProgram(p, "lit + surface");
        CHECK(p.hasSurface);
        const CompiledProgram sk = CompileFile("lit", s, {{"SKINNED", 1.0f}});
        CheckProgram(sk, "lit skinned + surface");
        // CLUSTERED adds two buffer stages after lit's and the surface's pictures: a surface that would pass 16 is refused
        // with the reason (the renderer then builds it without clusters, CustomFor), every other one compiles.
        const CompiledProgram cs = CompileFile("lit", s, {{"CLUSTERED", 1.0f}});
        if (p.ok && p.textures.size() + 2 > 16) CHECK(!cs.ok && Has(cs.FirstError(), "too many textures and buffers"));
        else CheckProgram(cs, "lit clustered + surface");
    }
    {   // CLUSTERED: the lights from the two buffers (stages after the textures), none of the fixed list's per-light
        // uniforms; without it, no buffer at all (a device without compute builds that one).
        for (const auto& defs : std::vector<std::vector<std::pair<std::string, float>>>{
                 {{"CLUSTERED", 1.0f}}, {{"CLUSTERED", 1.0f}, {"SKINNED", 1.0f}}, {{"CLUSTERED", 1.0f}, {"INSTANCED", 1.0f}}}) {
            const CompiledProgram cl = CompileFile("lit", "", defs);
            CheckProgram(cl, "lit clustered");
            // (the third, WATER's `ocean`, is read by no stage here: it takes none)
            CHECK(cl.buffers.size() == 3 && cl.buffers[0].name == "lights" && cl.buffers[0].inFragment && cl.buffers[1].inFragment &&
                  cl.buffers[0].stage == (int)cl.textures.size() && cl.buffers[1].stage == (int)cl.textures.size() + 1 &&
                  cl.buffers[1].stage < 16 && cl.buffers[2].name == "ocean" && cl.buffers[2].stage == -1);
            CHECK(Has(cl.fragment.glsl, "okb_clusters") && !Has(cl.fragment.glsl, "u_lightPos") && !Has(cl.fragment.glsl, "u_localShadow"));
        }
        // WATER (the Water's surface): its FFT ocean is the third buffer, the 16th stage with the clusters' two.
        {
            const CompiledProgram wt = CompileFile("lit", "", {{"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}, {"WATER", 1.0f}});
            CheckProgram(wt, "lit clustered raytraced water");
            CHECK(wt.buffers.size() == 3 && wt.buffers[2].name == "ocean" && wt.buffers[2].inFragment && wt.buffers[2].stage == 15);
            // Round 7, ray-traced reflections on water: no sampler more. The water's traced colour is the fifth record per pixel
            // in the `clusters` buffer lit RAYTRACED already reads (stride 5), so lit CLUSTERED RAYTRACED WATER stays at 13
            // textures + 3 buffers = 16 stages; WATER 2 (the normals pass) is the same program with its normal as the colour.
            auto reads = [](const std::string& t) {
                std::size_t n = 0;
                for (std::size_t at = t.find("okb_clusters["); at != std::string::npos; at = t.find("okb_clusters[", at + 1)) ++n;
                return n;
            };
            const CompiledProgram lt = CompileFile("lit", "", {{"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}});
            std::printf("  lit clustered raytraced: %zu reads of the clusters buffer, with WATER %zu (the water's own traced record)\n",
                        reads(lt.fragment.glsl), reads(wt.fragment.glsl));
            CHECK(wt.textures.size() == 13 && reads(wt.fragment.glsl) == reads(lt.fragment.glsl) + 1);
            const CompiledProgram wn = CompileFile("lit", "", {{"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}, {"WATER", 2.0f}});
            CheckProgram(wn, "lit clustered raytraced water 2");
            CHECK(wn.textures.size() == 13 && wn.buffers.size() == 3 && wn.buffers[2].stage == 15);
            // The water's mirror rays: raytrace MODE 1 WATER reads the normals picture; the plain MODE 1 has no such sampler.
            const CompiledProgram rw = CompileFile("raytrace", "", {{"MODE", 1.0f}, {"WATER", 1.0f}});
            const CompiledProgram r1 = CompileFile("raytrace", "", {{"MODE", 1.0f}});
            CheckProgram(rw, "raytrace MODE 1 WATER");
            auto samples = [](const CompiledProgram& p, const char* n) { return Has(p.fragment.glsl, std::string("s_") + n); };
            CHECK(samples(rw, "waterNormal") && !samples(r1, "waterNormal"));
            // The resolve writes it (rtWater, the fifth record) and the distance pass has an instanced variant (round 7).
            const CompiledProgram rr = CompileFile("rtresolve");
            bool hasWater = false;
            for (const auto& t : rr.textures) hasWater = hasWater || t.name == "rtWater";
            CHECK(rr.ok && hasWater);
            const CompiledProgram ldi = CompileFile("lineardepth", "", {{"INSTANCED", 1.0f}});
            CheckProgram(ldi, "lineardepth INSTANCED");
            CHECK(Has(ldi.vertex.glsl, "i_data0") && !Has(CompileFile("lineardepth").vertex.glsl, "i_data0"));
            // The screen shadows' temporal smoothing (gtao MODE 4) reads this frame's picture, its history and the distances.
            const CompiledProgram g4 = CompileFile("gtao", "", {{"MODE", 4.0f}});
            CheckProgram(g4, "gtao MODE 4");
            CHECK(samples(g4, "ao") && samples(g4, "hist") && samples(g4, "dist") && !samples(g4, "motion"));
        }
        const CompiledProgram fixed = CompileFile("lit");
        CHECK(!Has(fixed.fragment.glsl, "okb_") && Has(fixed.fragment.glsl, "u_lightPos") && !Has(fixed.fragment.glsl, "u_clusterGrid"));
        for (const char* u : {"u_lightRect", "u_lightRight", "u_lightUp", "u_localShadow", "u_lightCone"}) CHECK(Has(fixed.fragment.glsl, u));
    }
    {
        const CompiledProgram plain = CompileFile("lit");
        const CompiledProgram skinned = CompileFile("lit", "", {{"SKINNED", 1.0f}});
        CheckProgram(skinned, "lit skinned");
        auto hasAttr = [](const CompiledProgram& p, const char* n) {
            for (const auto& a : p.attributes) if (a.name == n) return true;
            return false;
        };
        // The dead branch is gone: no skinning attributes without SKINNED, both with it.
        CHECK(!hasAttr(plain, "a_indices") && !hasAttr(plain, "a_weight"));
        CHECK(hasAttr(skinned, "a_indices") && hasAttr(skinned, "a_weight"));
        CHECK(Has(skinned.vertex.glsl, "clamp(int(") && !Has(plain.vertex.glsl, "clamp(int("));
        CHECK(!plain.hasSurface);
        // Lit's samplers: its thirteen textures at stages 0..12 (the material's, the two shadow atlases, then the environment
        // cube, the data picture with the split-sum table, light masks and light probes, the screen AO and the two
        // reflection probes' cubes); the two shadow atlases are compare textures, each tap one hardware depth compare at
        // level 0. A surface may add 3 (16 in all, bgfx's limit).
        CHECK(plain.textures.size() == 13);
        CHECK(plain.textures[8].name == "envMap" && plain.textures[8].cube && plain.textures[9].name == "lightData");
        CHECK(plain.textures[10].name == "screenAo" && !plain.textures[10].cube);
        CHECK(plain.textures[11].name == "reflProbe0" && plain.textures[11].cube && plain.textures[12].name == "reflProbe1" && plain.textures[12].cube);
        int compareTextures = 0;
        for (const auto& t : plain.textures) compareTextures += t.compare ? 1 : 0;
        CHECK(compareTextures == 2);
        CHECK(Has(plain.fragment.glsl, "textureLod(s_shadowMap, vec3(") && Has(plain.fragment.glsl, "textureLod(s_localShadowMap, vec3("));
        CHECK(Has(plain.fragment.hlsl, "s_shadowMapTexture.SampleCmpLevelZero(s_shadowMapSampler"));
        CHECK(Has(plain.fragment.msl, "s_shadowMap.sample_compare(s_shadowMapSampler"));
        // A surface's textures come first: terrain's three, then lit's thirteen.
        const CompiledProgram terr = CompileFile("lit", surfaces[3]);
        CHECK(terr.textures.size() == 16 && terr.textures[0].name == "grass" && terr.textures[3].name == "albedoMap");
        // The sky's CUBE variant (the environment's source): the direction through a cube face instead of the camera's.
        const CompiledProgram cub = CompileFile("sky", "", {{"CUBE", 1.0f}});
        CheckProgram(cub, "sky (CUBE)");
        CHECK(Has(cub.fragment.glsl, "u_skyCube") && !Has(cub.fragment.glsl, "u_skyInvVP"));
        CHECK(!Has(CompileFile("sky").fragment.glsl, "u_skyCube"));
        const CompiledProgram env = CompileFile("envlight");
        CHECK(env.textures.size() == 3 && env.textures[0].cube && env.textures[1].cube && !env.textures[2].cube);
    }

    TEST_STEP("physically based maths (Pbr.hpp): the CPU form of lit's and envlight's formulas");
    {
        using namespace okay::okr::pbr;
        // Blinn-Phong exponent -> roughness (Walter et al. 2007's alpha = sqrt(2 / (n + 2)), roughness = sqrt(alpha)).
        CHECK(std::fabs(RoughnessFromShininess(32.0f) - std::pow(2.0f / 34.0f, 0.25f)) < 1e-6f);
        CHECK(RoughnessFromShininess(256.0f) < RoughnessFromShininess(32.0f) && RoughnessFromShininess(32.0f) < RoughnessFromShininess(1.0f));
        CHECK(RoughnessFromShininess(1e9f) == kMinRoughness && RoughnessFromShininess(-5.0f) == 1.0f);
        CHECK(std::fabs(RoughnessFromImportedShininess(4.0f + 0.3f * 124.0f) - 0.7f) < 1e-5f);
        CHECK(std::fabs(DielectricF0(0.5f, 0.0f) - 0.04f) < 1e-6f && DielectricF0(0.0f, 0.0f) == 0.0f && DielectricF0(0.5f, 1.0f) == 1.0f);
        // GGX is a distribution: the integral of D(h) (n.h) over the hemisphere is 1 (midpoint rule in theta).
        for (float alpha : {0.1f, 0.3f, 0.7f, 1.0f}) {
            double sum = 0.0;
            const int steps = 20000;
            for (int i = 0; i < steps; ++i) {
                const double th = (i + 0.5) * (kPi * 0.5) / steps;
                sum += GgxD((float)std::cos(th), alpha) * std::cos(th) * std::sin(th) * 2.0 * kPi * (kPi * 0.5 / steps);
            }
            std::printf("  GGX alpha %.1f: integral of D cos = %.4f\n", alpha, sum);
            CHECK(std::fabs(sum - 1.0) < 0.01);
        }
        // The split-sum table: a mirror reflects everything at normal incidence; rough surfaces lose a little (one bounce);
        // never more than all of it; the grazing part B is small facing the light and large at grazing angles.
        float A = 0, B = 0;
        EnvironmentBrdf(1.0f, kMinRoughness, 256, A, B);
        std::printf("  split sum n.v 1 roughness 0.045: A %.3f B %.3f\n", A, B);
        CHECK(std::fabs(A + B - 1.0f) < 0.02f && B < 0.01f);
        for (float r : {0.25f, 0.5f, 0.75f, 1.0f})
            for (float nv : {0.1f, 0.5f, 1.0f}) {
                EnvironmentBrdf(nv, r, 256, A, B);
                CHECK(A >= 0.0f && B >= 0.0f && A + B <= 1.001f);
            }
        float Ag = 0, Bg = 0;
        EnvironmentBrdf(0.1f, 0.3f, 256, Ag, Bg);
        EnvironmentBrdf(1.0f, 0.3f, 256, A, B);
        CHECK(Bg > B + 0.1f);
        // The same table as a numeric integral of the BRDF (white furnace with F = 1): pi x D x V x n.l over the hemisphere.
        for (float r : {0.3f, 0.8f}) {
            const float nv = 0.7f;
            const Vec3 n{0, 0, 1}, v{std::sqrt(1.0f - nv * nv), 0.0f, nv};
            double sum = 0.0;
            const int T = 600, P = 600;
            for (int i = 0; i < T; ++i)
                for (int j = 0; j < P; ++j) {
                    const double th = (i + 0.5) * (kPi * 0.5) / T, ph = (j + 0.5) * 2.0 * kPi / P;
                    const Vec3 l{(float)(std::sin(th) * std::cos(ph)), (float)(std::sin(th) * std::sin(ph)), (float)std::cos(th)};
                    sum += SpecularTerm(n, v, l, r, 1.0f) / kPi * std::cos(th) * std::sin(th) * (kPi * 0.5 / T) * (2.0 * kPi / P);
                }
            EnvironmentBrdf(nv, r, 1024, A, B);
            std::printf("  roughness %.1f n.v 0.7: integral %.4f, table A + B %.4f\n", r, sum, A + B);
            CHECK(sum <= 1.0 && std::fabs(sum - (A + B)) < 0.02);
        }
        // Cube maps: the face table and its inverse agree, every direction lands on a face, and the texels' solid angles
        // cover the sphere.
        float worst = 0.0f;
        for (int i = 0; i < 2000; ++i) {
            const float y = 1.0f - 2.0f * (i + 0.5f) / 2000.0f, rr = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = i * 2.39996323f;
            const Vec3 d{rr * std::cos(a), y, rr * std::sin(a)};
            int face = -1;
            float u, v;
            CubeFaceOf(d, face, u, v);
            CHECK(face >= 0 && face < 6 && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f);
            worst = std::max(worst, (CubeDirection(face, u, v) - d).Magnitude());
        }
        CHECK(worst < 1e-4f);
        // The OpenGL table's corners: +X face at s = 0, t = 0 and +Y face at s = 1, t = 1 both look along (1, 1, 1).
        CHECK((CubeDirection(0, 0.0f, 0.0f) - Vec3{1, 1, 1}.Normalized()).Magnitude() < 1e-5f);
        CHECK((CubeDirection(2, 1.0f, 1.0f) - Vec3{1, 1, 1}.Normalized()).Magnitude() < 1e-5f);
        CHECK((CubeDirection(5, 0.5f, 0.5f) - Vec3{0, 0, -1}).Magnitude() < 1e-6f);
        for (int size : {16, 128}) {
            double total = 0.0;
            for (int f = 0; f < 6; ++f)
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x) total += CubeTexelSolidAngle(f, (x + 0.5f) / size, (y + 0.5f) / size, size);
            std::printf("  cube %d x %d x 6: solid angles sum to %.4f (4 pi = %.4f)\n", size, size, total, 4.0 * kPi);
            CHECK(std::fabs(total - 4.0 * kPi) < 0.01 * 4.0 * kPi);
        }
        // The grid as a picture: every coefficient at its texel (column c nx + x, row z ny + y), as raw floats.
        LightProbeGrid g;
        g.nx = 3; g.ny = 2; g.nz = 2; g.origin = Vec3{-1, 0, -1}; g.spacing = 2.0f;
        g.sh.resize((std::size_t)g.nx * g.ny * g.nz * 12);
        for (std::size_t i = 0; i < g.sh.size(); ++i) g.sh[i] = std::sin((float)i * 1.7f) * 0.8f + (i % 12 < 3 ? 0.9f : 0.0f);
        std::vector<float> pic;
        int pw = 0, ph = 0;
        CHECK(ProbeGridPicture(g, pic, pw, ph));
        CHECK(pw == 9 && ph == 4 && pic.size() == 9u * 4u * 4u);
        int wrong = 0;
        for (int z = 0; z < g.nz; ++z) for (int y = 0; y < g.ny; ++y) for (int x = 0; x < g.nx; ++x)
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 4; ++k) {
                    const float got = pic[((std::size_t)(z * g.ny + y) * pw + (std::size_t)(c * g.nx + x)) * 4 + (std::size_t)k];
                    wrong += got != g.sh[((std::size_t)(z * g.ny + y) * g.nx + x) * 12 + (std::size_t)(k * 3 + c)];
                }
        CHECK(wrong == 0);
        LightProbeGrid none;
        CHECK(!ProbeGridPicture(none, pic, pw, ph) && pic.empty());
        // The CPU table the GPU's is checked against (okay_renderer_gl): a mirror facing the eye keeps all, A + B <= 1.
        const std::vector<float>& tb = BrdfTable();
        CHECK(tb.size() == 32u * 32u * 2u);
        CHECK(tb[(31u * 32u + 31u) * 2] + tb[(31u * 32u + 31u) * 2 + 1] < tb[(0u * 32u + 31u) * 2] + tb[(0u * 32u + 31u) * 2 + 1]);
        for (std::size_t i = 0; i + 1 < tb.size(); i += 2) CHECK(tb[i] >= 0.0f && tb[i + 1] >= 0.0f && tb[i] + tb[i + 1] <= 1.001f);
    }

    TEST_STEP("post with every post-chain pass");
    for (const rhi::PostSource& ps : rhi::PostSources()) {
        const CompiledProgram p = CompileFile("post", ps.text);
        CheckProgram(p, std::string("post + ") + ps.name);
    }

    TEST_STEP("the uniform table of a small program, by hand");
    {
        const CompiledProgram p = oshader::CompileProgram(kTiny);
        CheckProgram(p, "tiny");
        // Vertex: bgfx's u_modelViewProj only (mat4 at 0). Fragment: u_tint 0, u_list[4] 16..80, okp_gain 80, s_tex stage 0.
        CHECK(p.vertex.uniforms.size() == 1 && p.vertex.uniforms[0].name == "u_modelViewProj" && p.vertex.uniforms[0].predefined);
        CHECK(p.vertex.blockSize == 64);
        const auto& F = p.fragment.uniforms;
        CHECK(F.size() == 4);
        if (F.size() == 4) {
            CHECK(F[0].name == "u_tint" && F[0].offset == 0 && F[0].count == 1);
            CHECK(F[1].name == "u_list" && F[1].offset == 16 && F[1].count == 4);
            CHECK(F[2].name == "okp_gain" && F[2].offset == 80 && F[2].index == 0);
            CHECK(F[3].name == "s_tex" && F[3].kind == ProgramUniform::Kind::Sampler && F[3].offset == 0);
        }
        CHECK(p.fragment.blockSize == 96);
        CHECK(p.attributes.size() == 2 && okr::AttributeId(p.attributes[0].name) == 0x0001 && okr::AttributeId(p.attributes[1].name) == 0x0010);
        // The container bytes, field by field, for the GLSL fragment stage.
        const std::vector<std::uint8_t> b = okr::WriteShaderBinary(okr::MakeStageBinary(p, Stage::Fragment, okr::ShaderTarget::Glsl));
        CHECK(b.size() > 20 && b[0] == 'F' && b[1] == 'S' && b[2] == 'H' && b[3] == 14);
        CHECK(b[16] == 0 && b[17] == 0 && b[18] == 0 && b[19] == 0 && b[20] == 4 && b[21] == 0);   // raw masks 0, 4 uniforms
        CHECK(b[22] == 6 && std::string(b.begin() + 23, b.begin() + 29) == "u_tint" && b[29] == (okr::kUniformVec4 | okr::kUniformFragmentBit));
        CHECK(b[30] == 1 && b[31] == 0 && b[32] == 0 && b[33] == 0 && b[34] == 1 && b[35] == 0);   // num 1, regIndex 0, regCount 1
        CHECK(b[b.size() - 2] == 96 && b[b.size() - 1] == 0 && b[b.size() - 3] == 0);              // block 96, no attributes
        // Every cut-short container is refused (and never read past its end), as is any trailing byte.
        const std::vector<std::uint8_t> v = okr::WriteShaderBinary(okr::MakeStageBinary(p, Stage::Vertex, okr::ShaderTarget::Spirv));
        okr::ShaderBinary out;
        int refused = 0;
        for (std::size_t n = 0; n < v.size(); ++n) refused += okr::ReadShaderBinary(v.data(), n, out) ? 0 : 1;
        CHECK(refused == (int)v.size());
        std::vector<std::uint8_t> extra = v; extra.push_back(0);
        CHECK(!okr::ReadShaderBinary(extra.data(), extra.size(), out));
        std::vector<std::uint8_t> magic = v; magic[1] = 'X';
        CHECK(!okr::ReadShaderBinary(magic.data(), magic.size(), out));
        std::vector<std::uint8_t> old = v; old[3] = 11;
        CHECK(!okr::ReadShaderBinary(old.data(), old.size(), out));
        CHECK(okr::ReadShaderBinary(v.data(), v.size(), out) && out.attributes.size() == 2);
        // Write(Read(x)) == x.
        CHECK(okr::WriteShaderBinary(out) == v);
        // Per-instance data ids.
        CHECK(okr::AttributeId("i_data0") == 0x0100 && okr::AttributeId("i_data15") == 0x010f && okr::AttributeId("i_data16") == 0);
        CHECK(okr::AttributeId("a_color2") == 0x0018 && okr::AttributeId("a_nope") == 0);
    }

    TEST_STEP("compute programs: buffers, indirect draw commands, every target");
    {
        const std::string src =
            "shader \"Test/Cull\";\nprogram;\nuniform vec4 u_count;\ntexture heights;\n"
            "buffer objects read;\nbuffer visible readwrite;\nindirect draws;\n"
            "compute(64) {\n"
            "    float i = globalId.x;\n"
            "    if (i < u_count.x) {\n"
            "        vec4 o = objects[i] + sampleLevel(heights, vec2(0.5), 0.0);\n"
            "        visible[i] = visible[i] + o;\n"
            "        drawIndexedIndirect(draws, i, 36.0, 1.0, 0.0, -2.0, i);\n"
            "        drawIndirect(draws, i + 64.0, 3.0, 2.0, 0.0, i);\n"
            "        float slot = addInstance(draws, 200.0);\n"
            "        visible[200.0 + slot] = o;\n"
            "    }\n"
            "}\n";
        const CompiledProgram c = oshader::CompileProgram(src);
        if (!c.ok) std::cerr << "  compute: " << c.FirstError() << "\n";
        CHECK(c.ok && c.isCompute);
        if (c.ok) {
            CHECK(c.localSize[0] == 64 && c.localSize[1] == 1 && c.localSize[2] == 1);
            CHECK(c.buffers.size() == 3);
            if (c.buffers.size() == 3) {   // after the one texture (stage 0)
                CHECK(c.buffers[0].name == "objects" && c.buffers[0].stage == 1 && c.buffers[0].access == oshader::ProgramBuffer::Access::Read);
                CHECK(c.buffers[1].stage == 2 && c.buffers[1].access == oshader::ProgramBuffer::Access::ReadWrite);
                CHECK(c.buffers[2].indirect && c.buffers[2].stage == 3);
            }
            CHECK(c.vertex.glsl.empty() && c.fragment.glsl.empty());
            const oshader::ProgramStage& L = c.compute;
            CHECK(L.uniforms.size() == 2);   // u_count, s_heights
            CHECK(Has(L.glsl, "layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;"));
            CHECK(Has(L.glsl, "layout(std430, binding = 1) readonly buffer OkayBuf_objects { vec4 okb_objects[]; };"));
            CHECK(Has(L.glsl, "layout(std430, binding = 2) buffer OkayBuf_visible"));
            CHECK(Has(L.glsl, "layout(std430, binding = 3) buffer OkayBuf_draws { uvec4 okb_draws[]; };"));
            CHECK(Has(L.glsl, "atomicAdd(okb_draws[") && Has(L.glsl, " * 2u].y, 1u)"));
            CHECK(Has(L.glsl, "vec3(gl_GlobalInvocationID)") && Has(L.glsl, "okb_draws[uint(max("));
            CHECK(Has(L.hlsl, "[numthreads(64, 1, 1)]") && Has(L.hlsl, "SV_DispatchThreadID"));
            CHECK(Has(L.hlsl, "Buffer<float4> okb_objects : register(t1);") && Has(L.hlsl, "RWBuffer<float4> okb_visible : register(u2);"));
            CHECK(Has(L.hlsl, "RWByteAddressBuffer okb_draws : register(u3);") && Has(L.hlsl, "okb_draws.InterlockedAdd(cmd * 32u + 4u, 1u, old)"));
            CHECK(Has(L.hlsl, "okb_draws.Store4(") && Has(L.hlsl, "ok_addInstance_draws("));
            CHECK(Has(L.msl, "kernel void xlatMtlMain(uint3 okGlobalId [[thread_position_in_grid]]"));
            CHECK(Has(L.msl, "const device float4* okb_objects [[buffer(2)]]") && Has(L.msl, "device uint* okb_draws [[buffer(4)]]"));
            CHECK(Has(L.msl, "atomic_fetch_add_explicit((device atomic_uint*)(okb_draws + "));
            const std::string msl = rhi::CheckMslText(L.msl);
            if (!msl.empty()) std::cerr << "  compute MSL: " << msl << "\n";
            CHECK(msl.empty());
            spirv::ModuleInfo info;
            const std::string bad = spirv::Validate(L.spirv, &info);
            if (!bad.empty()) std::cerr << "  compute SPIR-V: " << bad << "\n";
            CHECK(bad.empty());
            CHECK(info.stage == spirv::ExecModel::GLCompute);
            const std::set<std::uint32_t> got(info.bindings.begin(), info.bindings.end());
            CHECK(got == std::set<std::uint32_t>({0u, 2u, 18u, 3u, 4u, 5u}));   // block 0; texture 2 / sampler 18; buffers 2 + stage
            const std::string dis = spirv::Disassemble(L.spirv);
            CHECK(Has(dis, "OpTypeRuntimeArray") && Has(dis, "OpConvertFToU") && Has(dis, "OpBitcast") && Has(dis, "OpAtomicIAdd"));
        }
        // The engine's compute programs (assets/shaders/okr): the shadow caster culling, both passes.
        for (float reset : {0.0f, 1.0f}) {
            ProgramOptions co; co.defines = {{"RESET", reset}};
            const CompiledProgram cull = oshader::CompileProgram(ReadFile(kDir + "cull.okayshader"), co);
            if (!cull.ok) std::cerr << "  cull.okayshader: " << cull.FirstError() << "\n";
            CHECK(cull.ok && cull.isCompute && cull.buffers.size() == 4);
            if (cull.ok) {
                CHECK(spirv::Validate(cull.compute.spirv).empty());
                CHECK(rhi::CheckMslText(cull.compute.msl).empty());
            }
        }
        // The volumetric fog's two passes (scatter, integrate): a compare texture (the sun's cascades) read in a compute
        // program, two buffers.
        for (float mode : {0.0f, 1.0f}) {
            ProgramOptions co; co.defines = {{"MODE", mode}};
            const CompiledProgram vf = oshader::CompileProgram(ReadFile(kDir + "volfog.okayshader"), co);
            if (!vf.ok) std::cerr << "  volfog.okayshader: " << vf.FirstError() << "\n";
            CHECK(vf.ok && vf.isCompute && vf.buffers.size() == 4);   // (+ probes: ray-traced GI)
            // Direct3D: no pass loads from a read-write buffer (a typed UAV load of four floats is not in Direct3D 11);
            // the pass that reads the cells reads them through a read-only Buffer (an SRV).
            if (vf.ok) {
                CHECK(Has(vf.compute.hlsl, "Buffer<float4> okb_cellsIn : register(t") && Has(vf.compute.hlsl, "RWBuffer<float4> okb_cellsOut : register(u"));
                CHECK(!Has(vf.compute.hlsl, "RWBuffer<float4> okb_cellsIn"));
            }
            if (vf.ok) {
                const std::string bad = spirv::Validate(vf.compute.spirv);
                if (!bad.empty()) std::cerr << "  volfog MODE " << mode << " SPIR-V: " << bad << "\n";
                CHECK(bad.empty());
                CHECK(rhi::CheckMslText(vf.compute.msl).empty());
                if (mode < 0.5f) { CHECK(Has(vf.compute.glsl, "sampler2DShadow") && Has(vf.compute.hlsl, "SampleCmpLevelZero")); }
            }
        }
        {   // the light clusters (lit's CLUSTERED lists)
            const CompiledProgram cl = oshader::CompileProgram(ReadFile(kDir + "cluster.okayshader"));
            if (!cl.ok) std::cerr << "  cluster.okayshader: " << cl.FirstError() << "\n";
            CHECK(cl.ok && cl.isCompute && cl.buffers.size() == 2 && cl.localSize[0] == 64);
            if (cl.ok) {
                const std::string bad = spirv::Validate(cl.compute.spirv);
                if (!bad.empty()) std::cerr << "  cluster SPIR-V: " << bad << "\n";
                CHECK(bad.empty());
                CHECK(rhi::CheckMslText(cl.compute.msl).empty());
            }
        }
        // The rules, one error each.
        auto err = [](const std::string& body, const std::string& decls = "buffer b readwrite; indirect d;") {
            return oshader::CompileProgram("program;\n" + decls + "\ncompute(8) {\n" + body + "\n}\n").FirstError();
        };
        CHECK(err("b[0.0] = vec4(1.0);") == "");
        CHECK(Has(err("b[0.0] = vec4(1.0);", "buffer b read;"), "read-only"));
        CHECK(Has(err("vec4 x = b[0.0];", "buffer b write;"), "write-only"));
        CHECK(Has(err("b[0.0] = 1.0;"), "vec4"));
        CHECK(Has(err("b[vec2(0.0)] = vec4(1.0);"), "a buffer index is a float"));
        CHECK(Has(err("drawIndexedIndirect(d, 0.0, 1.0, 1.0);"), "takes the buffer and 6 values"));
        CHECK(Has(err("drawIndirect(b, 0.0, 1.0, 1.0, 0.0, 0.0);"), "not an indirect buffer"));
        CHECK(Has(err("d[0.0] = vec4(1.0);"), "read-only"));
        CHECK(err("float n = addInstance(d, 3.0);") == "");
        CHECK(Has(err("float n = addInstance(b, 3.0);"), "not an indirect buffer"));
        CHECK(Has(oshader::CompileProgram(Prog("indirect d;", kClip, "float n = addInstance(d, 0.0);")).FirstError(), "compute"));
        CHECK(Has(err("color = vec4(1.0);"), "fragment stage"));
        CHECK(Has(err("vec4 c = sample(t, vec2(0.0));", "texture t;"), "fragment stage"));
        CHECK(Has(oshader::CompileProgram("program;\ncompute(64, 32) { }\n").FirstError(), "at most 1024"));
        CHECK(Has(oshader::CompileProgram("program;\ncompute(0) { }\n").FirstError(), "workgroup size"));
        CHECK(Has(oshader::CompileProgram("program;\nattribute vec3 a_position;\ncompute(8) { }\n").FirstError(), "no attributes"));
        CHECK(Has(oshader::CompileProgram(Prog("buffer b readwrite;", kClip, "")).FirstError(), "only reads buffers"));
        CHECK(Has(oshader::CompileProgram(Prog("indirect d;", kClip, "")).FirstError(), "only reads buffers"));
        CHECK(Has(oshader::CompileProgram(Prog("", kClip, "vec3 g = globalId;")).FirstError(), "compute block"));
        CHECK(Has(oshader::CompileProgram(Prog("", kClip, "") + "compute(8) { }\n").FirstError(), "no vertex or fragment block"));
        // Direct3D: the indirect buffer is raw in the HLSL (RWByteAddressBuffer), so its stage's bit is in the container's
        // raw UAV mask (bgfx then binds the raw view); the typed vec4 buffers are not.
        if (c.ok) {
            const okr::ShaderBinary db = okr::MakeStageBinary(c, Stage::Compute, okr::ShaderTarget::Dxbc, {0x44, 0x58, 0x42, 0x43});
            std::uint32_t want = 0;
            for (const oshader::ProgramBuffer& pb : c.buffers) if (pb.indirect) want |= 1u << (unsigned)pb.stage;
            CHECK(want != 0 && db.rawUavMask == want && db.rawSrvMask == 0);
            CHECK(Has(c.compute.hlsl, "RWByteAddressBuffer okb_"));
            CHECK(okr::MakeStageBinary(c, Stage::Compute, okr::ShaderTarget::Spirv).rawUavMask == 0);
        }
        // The bgfx compute containers: 'C', the uniform table; Vulkan lists each buffer (type End, binding 2 + stage).
        if (c.ok) {
            for (okr::ShaderTarget t : {okr::ShaderTarget::Glsl, okr::ShaderTarget::Spirv, okr::ShaderTarget::Msl}) {
                const std::vector<std::uint8_t> bytes = okr::WriteShaderBinary(okr::MakeStageBinary(c, Stage::Compute, t));
                okr::ShaderBinary b;
                std::string e;
                CHECK(okr::ReadShaderBinary(bytes.data(), bytes.size(), b, &e));
                if (!e.empty()) std::cerr << "  compute container: " << e << "\n";
                CHECK(b.kind == 'C');
                CHECK(b.uniforms.size() == (t == okr::ShaderTarget::Spirv ? 5u : 2u));
                if (t == okr::ShaderTarget::Msl) { CHECK(b.numThreads[0] == 64 && b.numThreads[1] == 1 && b.numThreads[2] == 1); }
                if (t == okr::ShaderTarget::Spirv && b.uniforms.size() == 5) {
                    CHECK(b.uniforms[2].name == "okb_objects" && (b.uniforms[2].type & 0x0F) == okr::kUniformBuffer &&
                          b.uniforms[2].regIndex == 3 && b.uniforms[2].regCount == okr::kVulkanStorageBuffer);
                }
                CHECK(okr::WriteShaderBinary(b) == bytes);
            }
        }
    }

    TEST_STEP("read buffers in a vertex / fragment program (clustered lights)");
    {
        // The fragment stage reads a buffer; a buffer read only in a branch a define turns off is not declared.
        const std::string src = Prog("buffer list read;\nbuffer spare read;\ndefine USE_SPARE = 0;", kClip,
                                     "vec4 c = list[2.0]; if (USE_SPARE > 0.5) { c += spare[0.0]; } color = c;");
        const CompiledProgram p = oshader::CompileProgram(src, [] { ProgramOptions o; o.spirv = true; return o; }());
        CHECK(p.ok);
        if (!p.ok) std::cerr << "  read buffers: " << p.FirstError() << "\n";
        CHECK(p.buffers.size() == 2 && p.buffers[0].inFragment && !p.buffers[0].inVertex && !p.buffers[1].inFragment);
        CHECK(p.buffers[0].stage == 0 && p.buffers[1].stage == -1);   // a buffer nothing reads takes no stage
        {   // textures and read buffers share bgfx's 16 stages; a buffer nothing reads does not count
            std::string many;
            for (int k = 0; k < 16; ++k) many += "texture t" + std::to_string(k) + ";\n";
            CHECK(ErrorOf(Prog(many + "buffer b read;\ndefine USE_B = 0;", kClip, "vec4 c = sample(t0, vec2(0.0)); if (USE_B > 0.5) { c += b[0.0]; } color = c;")) == "");
            CHECK(Has(ErrorOf(Prog(many + "buffer b read;", kClip, "color = sample(t0, vec2(0.0)) + b[0.0];")), "too many textures and buffers"));
        }
        CHECK(Has(p.fragment.glsl, "readonly buffer OkayBuf_list") && !Has(p.fragment.glsl, "okb_spare"));
        CHECK(!Has(p.vertex.glsl, "okb_list"));
        CHECK(Has(p.fragment.hlsl, "Buffer<float4> okb_list : register(t0)"));
        CHECK(Has(p.fragment.msl, "const device float4* okb_list [[buffer(1)]]"));
        CHECK(rhi::CheckMslText(p.fragment.msl).empty());
        const std::string bad = spirv::Validate(p.fragment.spirv);
        CHECK(bad.empty());
        if (!bad.empty()) std::cerr << "  read buffers SPIR-V: " << bad << "\n";
        // Vulkan's fragment container lists the buffer it reads (type End, binding 2 + stage), the vertex one none.
        const okr::ShaderBinary fb = okr::MakeStageBinary(p, Stage::Fragment, okr::ShaderTarget::Spirv);
        const okr::ShaderBinary vb = okr::MakeStageBinary(p, Stage::Vertex, okr::ShaderTarget::Spirv);
        int fbuf = 0, vbuf = 0;
        for (const okr::BinaryUniform& u : fb.uniforms) if ((u.type & 0x0F) == okr::kUniformBuffer && u.name == "okb_list" && u.regIndex == 2) ++fbuf;
        for (const okr::BinaryUniform& u : vb.uniforms) if ((u.type & 0x0F) == okr::kUniformBuffer) ++vbuf;
        CHECK(fbuf == 1 && vbuf == 0);
        // With the define on, both are read.
        ProgramOptions on; on.defines = {{"USE_SPARE", 1.0f}};
        const CompiledProgram q = oshader::CompileProgram(src, on);
        CHECK(q.ok && q.buffers[1].inFragment && Has(q.fragment.glsl, "okb_spare"));
        // The cache keeps the buffers and their stages.
        namespace fs = std::filesystem;
        const okaytest::Sandbox bbox("okr_shaders_readbuf", std::string(), false);   // this run's own (runs share the temp folder)
        const fs::path bdir = bbox.Dir() / "cache";
        std::error_code bec;
        fs::remove_all(bdir, bec);
        okr::ShaderCache bcache(bdir.string());
        const okr::ProgramBinaries b1 = bcache.Build(src, ProgramOptions(), okr::ShaderTarget::Glsl);
        const okr::ProgramBinaries b2 = bcache.Build(src, ProgramOptions(), okr::ShaderTarget::Glsl);
        CHECK(b1.ok && b2.ok && b2.fromCache && !b2.info.isCompute && b2.info.buffers.size() == 2 && b2.info.buffers[0].inFragment &&
              !b2.info.buffers[1].inFragment && b2.info.buffers[0].stage == 0);
        fs::remove_all(bdir, bec);
    }

    TEST_STEP("program rules");
    {
        CHECK(ErrorOf(Prog("", kClip, "")) == "");
        CHECK(Has(ErrorOf("attribute vec3 a_position; vertex { clip = vec4(a_position, 1.0); } fragment { }"), "program;"));
        CHECK(Has(ErrorOf(Prog("", "", "")), "never writes clip"));
        CHECK(Has(ErrorOf(Prog("varying vec3 v;", kClip, "color = vec4(a_position, 1.0);")), "vertex stage"));
        CHECK(Has(ErrorOf(Prog("varying vec3 v;", kClip, "v = vec3(1.0);")), "only read here"));
        CHECK(Has(ErrorOf(Prog("", kClip + std::string(" color = vec4(1.0);"), "")), "fragment stage"));
        CHECK(Has(ErrorOf(Prog("", kClip, "clip = vec4(1.0);")), "vertex stage"));
        CHECK(Has(ErrorOf(Prog("attribute vec3 a_bogus;", kClip, "")), "not an attribute name"));
        CHECK(Has(ErrorOf(Prog("attribute vec3 i_data0;", kClip, "")), "vec4"));
        CHECK(Has(ErrorOf(Prog("uniform vec3 u_x;", kClip, "")), "vec4 or a mat4"));
        CHECK(Has(ErrorOf(Prog("uniform vec4 u_a[4];", kClip, "color = u_a[4];")), "outside"));
        CHECK(Has(ErrorOf(Prog("uniform vec4 u_a[4];", kClip, "for i in 0..5 { color = u_a[i]; }")), "outside"));
        CHECK(ErrorOf(Prog("uniform vec4 u_a[4];", kClip, "for i in 0..4 { color = u_a[i]; }")) == "");
        CHECK(ErrorOf(Prog("uniform vec4 u_a[4];", kClip, "color = u_a[fragcoord.x * 0.01];")) == "");   // any float: clamped
        CHECK(Has(ErrorOf(Prog("uniform vec4 u_a[4];", kClip, "color = u_a;")), "write u_a[i]"));
        CHECK(Has(ErrorOf(Prog("uniform vec4 u_a;", kClip, "color = u_a[0];")), "not an array"));
        CHECK(Has(ErrorOf(Prog("", "mat4 m = mat4(1.0); " + kClip, "")), "come from uniforms"));
        CHECK(Has(ErrorOf(Prog("", "mat4 m; " + kClip, "")), "needs a value"));
        CHECK(ErrorOf(Prog("", "mat4 m = u_viewProj * u_model[0]; clip = m * vec4(a_position, 1.0);", "")) == "");
        CHECK(Has(ErrorOf(Prog("", "vec3 x = u_view * a_position; " + kClip, "")), "mat4 multiplies"));
        CHECK(Has(ErrorOf(Prog("texture t;", "vec4 c = sample(t, vec2(0.0)); " + kClip, "")), "fragment stage"));
        CHECK(ErrorOf(Prog("texture t;", "vec4 c = sampleLevel(t, vec2(0.0), 0.0); " + kClip, "")) == "");
        // sampleBias: fragment stage, programs only; each target's own form (GLSL texture(t, uv, b), HLSL SampleBias,
        // MSL bias(), SPIR-V's Bias image operand, which our checker validates).
        CHECK(Has(ErrorOf(Prog("texture t;", "vec4 c = sampleBias(t, vec2(0.0), -1.0); " + kClip, "")), "fragment stage"));
        CHECK(Has(oshader::Compile("texture t; surface { albedo = sampleBias(t, uv, -1.0).rgb; }").FirstError(), "only in programs"));
        {
            const CompiledProgram b = oshader::CompileProgram(Prog("texture t; uniform vec4 u_b;", kClip, "color = sampleBias(t, vec2(0.5), u_b.x);"));
            CHECK(b.ok);
            CHECK(Has(b.fragment.glsl, "texture(") && Has(b.fragment.glsl, "u_b.x)") && Has(b.fragment.hlsl, "SampleBias(") && Has(b.fragment.msl, "bias("));
            spirv::ModuleInfo binfo;
            CHECK(!b.fragment.spirv.empty() && spirv::Validate(b.fragment.spirv, &binfo).empty());
        }
        CHECK(Has(ErrorOf(Prog("", kClip + std::string(" discard;"), "")), "fragment stage"));
        CHECK(Has(ErrorOf(Prog("", kClip, "surface; surface;")), "once"));
        CHECK(Has(ErrorOf(Prog("", kClip, "") + "surface { }"), "belongs in a surface"));
        // A program is not a surface, and sampleLevel is not in surfaces.
        CHECK(Has(oshader::Compile(Prog("", kClip, "")).FirstError(), "CompileProgram"));
        CHECK(Has(oshader::Compile("texture t; surface { albedo = sampleLevel(t, uv, 0.0).rgb; }").FirstError(), "only in programs"));
        // Compare textures (shadow maps): read only with sampleCompare, which reads only them; a float in every stage.
        {
            const CompiledProgram c = oshader::CompileProgram(Prog("texture sm compare;", "float v = sampleCompare(sm, vec2(0.5), 0.25); " + kClip,
                                                                   "color = vec4(sampleCompare(sm, fragcoord.xy * 0.01, 0.5));"));
            CheckProgram(c, "compare texture");
            CHECK(c.ok && c.textures.size() == 1 && c.textures[0].compare);
            if (c.ok) {
                CHECK(c.fragment.uniforms.size() == 1 && c.fragment.uniforms[0].compare);
                CHECK(Has(c.fragment.glsl, "textureLod(s_sm, vec3("));
                CHECK(Has(c.fragment.hlsl, "s_smTexture.SampleCmpLevelZero(s_smSampler, "));
                CHECK(Has(c.fragment.msl, "s_sm.sample_compare(s_smSampler, ") && Has(c.fragment.msl, "level(0))"));
                spirv::ModuleInfo info;
                CHECK(spirv::Validate(c.vertex.spirv, &info).empty());
                bool dref = false;
                for (std::size_t w = 5; w < c.fragment.spirv.size(); w += std::max<std::uint32_t>(1u, c.fragment.spirv[w] >> 16))
                    if ((c.fragment.spirv[w] & 0xFFFFu) == spirv::OpImageSampleDrefExplicitLod) dref = true;
                CHECK(dref);
                const okr::ProgramBinaries b = okr::BuildProgram(c, okr::ShaderTarget::Glsl);
                const std::vector<okr::UniformDecl> ud = okr::UniformsOf(b);
                CHECK(ud.size() == 1 && ud[0].type == okr::UniformType::ShadowSampler && ud[0].name == "s_sm");
            }
            CHECK(Has(ErrorOf(Prog("texture sm compare;", kClip, "color = sample(sm, vec2(0.5));")), "read with sampleCompare"));
            CHECK(Has(ErrorOf(Prog("texture sm compare;", kClip, "color = sampleLevel(sm, vec2(0.5), 0.0);")), "read with sampleCompare"));
            CHECK(Has(ErrorOf(Prog("texture t;", kClip, "color = vec4(sampleCompare(t, vec2(0.5), 0.5));")), "texture <name> compare"));
            CHECK(Has(ErrorOf(Prog("texture sm compare;", kClip, "color = sampleCompare(sm, vec2(0.5), 0.5);")), "float"));
            CHECK(Has(ErrorOf(Prog("texture sm compare;", kClip, "color = vec4(sampleCompare(sm, vec3(0.5), 0.5));")), "no version"));
            CHECK(Has(oshader::Compile("texture sm compare; surface { albedo = vec3(1.0); }").FirstError(), "only in programs"));
            CHECK(Has(oshader::Compile("texture t; surface { albedo = vec3(sampleCompare(t, uv, 0.5)); }").FirstError(), "only in programs"));
        }
        // Cube textures: read with a vec3 direction (sample in the fragment stage, sampleLevel anywhere); programs only.
        {
            const CompiledProgram c = oshader::CompileProgram(Prog("texture env cube; varying vec3 v_dir;",
                                                                   "v_dir = a_position; vec4 far = sampleLevel(env, a_position, 2.0); " + kClip,
                                                                   "color = sample(env, normalize(v_dir)) + sampleLevel(env, v_dir, 1.5);"));
            CheckProgram(c, "cube texture");
            CHECK(c.ok && c.textures.size() == 1 && c.textures[0].cube && !c.textures[0].compare);
            if (c.ok) {
                CHECK(c.fragment.uniforms.size() == 1 && c.fragment.uniforms[0].cube);
                CHECK(Has(c.fragment.glsl, "uniform samplerCube s_env;") && Has(c.fragment.glsl, "texture(s_env, ") &&
                      Has(c.fragment.glsl, "textureLod(s_env, "));
                CHECK(Has(c.fragment.hlsl, "TextureCube s_envTexture : register(t0)") && Has(c.fragment.hlsl, "s_envTexture.Sample(s_envSampler, ") &&
                      Has(c.fragment.hlsl, "s_envTexture.SampleLevel(s_envSampler, "));
                CHECK(Has(c.fragment.msl, "texturecube<float> s_env [[texture(0)]]") && Has(c.fragment.msl, "s_env.sample(s_envSampler, "));
                CHECK(Has(c.vertex.glsl, "uniform samplerCube s_env;") && Has(c.vertex.glsl, "textureLod(s_env, "));
                // SPIR-V: the image is Dim Cube (3) in both stages.
                for (const std::vector<std::uint32_t>* words : {&c.vertex.spirv, &c.fragment.spirv}) {
                    bool cubeImage = false;
                    for (std::size_t w = 5; w < words->size(); w += std::max<std::uint32_t>(1u, (*words)[w] >> 16))
                        if (((*words)[w] & 0xFFFFu) == spirv::OpTypeImage && w + 3 < words->size() && (*words)[w + 3] == 3u) cubeImage = true;
                    CHECK(cubeImage);
                }
                const okr::ProgramBinaries b = okr::BuildProgram(c, okr::ShaderTarget::Glsl);
                const std::vector<okr::UniformDecl> ud = okr::UniformsOf(b);
                CHECK(ud.size() == 1 && ud[0].type == okr::UniformType::Sampler && ud[0].name == "s_env");
            }
            CHECK(Has(ErrorOf(Prog("texture env cube;", kClip, "color = sample(env, vec2(0.5));")), "no version"));
            CHECK(Has(ErrorOf(Prog("texture env cube;", kClip, "color = sampleLevel(env, vec2(0.5), 0.0);")), "no version"));
            CHECK(Has(ErrorOf(Prog("texture t;", kClip, "color = sample(t, vec3(0.5));")), "no version"));
            CHECK(Has(ErrorOf(Prog("texture env cube;", kClip, "color = vec4(sampleCompare(env, vec2(0.5), 0.5));")), "texture <name> compare"));
            CHECK(Has(ErrorOf(Prog("texture env cube;", "vec4 c = sample(env, a_position); " + kClip, "")), "fragment stage"));
            CHECK(Has(oshader::Compile("texture env cube; surface { albedo = vec3(1.0); }").FirstError(), "only in programs"));
        }
        // Defines: from the options, with a file default, overriding it; the compiler's own names are refused.
        ProgramOptions o; o.defines = {{"FANCY", 1.0f}};
        CHECK(Has(ErrorOf(Prog("", kClip, "color = vec4(FANCY);")), "unknown name"));
        CHECK(ErrorOf(Prog("", kClip, "color = vec4(FANCY);"), o) == "");
        CHECK(ErrorOf(Prog("define FANCY = 0;", kClip, "color = vec4(FANCY);"), o) == "");
        CHECK(Has(ErrorOf(Prog("define FANCY = 0; define FANCY = 1;", kClip, "")), "twice"));
        CHECK(Has(ErrorOf(Prog("define HAS_SURFACE = 1;", kClip, "")), "set by the compiler"));
        ProgramOptions bad; bad.defines = {{"if", 1.0f}};
        CHECK(Has(ErrorOf(Prog("", kClip, ""), bad), "not a free name"));
        const CompiledProgram d0 = oshader::CompileProgram(Prog("define FANCY = 0; uniform vec4 u_only;", kClip, "if (FANCY > 0.5) color = u_only; else color = vec4(1.0);"));
        CHECK(d0.ok && d0.fragment.uniforms.empty() && !Has(d0.fragment.glsl, "u_only"));
        const CompiledProgram d1 = oshader::CompileProgram(Prog("define FANCY = 0; uniform vec4 u_only;", kClip, "if (FANCY > 0.5) color = u_only; else color = vec4(1.0);"), o);
        CHECK(d1.ok && d1.fragment.uniforms.size() == 1 && Has(d1.fragment.glsl, "u_only"));
        // A dead branch is still checked.
        CHECK(Has(ErrorOf(Prog("define FANCY = 0;", kClip, "if (FANCY > 0.5) color = vec3(1.0);")), "cannot assign"));
        // Hostile input: deep nesting, a huge array, a NUL byte: errors, not crashes.
        CHECK(!ErrorOf(Prog("", kClip, std::string(3000, '(') + "1.0" + std::string(3000, ')') + ";")).empty());
        CHECK(Has(ErrorOf(Prog("uniform vec4 u_a[100000];", kClip, "")), "1 to 1024"));
        CHECK(!ErrorOf(Prog("", kClip, std::string("color = vec4(1.0);\0", 19))).empty());
    }

    TEST_STEP("surface splicing");
    {
        const std::string host = Prog("uniform vec4 u_secret; varying vec2 v_uv;", "v_uv = a_position.xy; " + kClip,
                                      "vec2 uv = v_uv; vec3 albedo = vec3(0.0); float alpha = 1.0; surface; color = vec4(albedo, alpha);");
        ProgramOptions o;
        o.surface = "property color tint = (1, 0, 0); surface { albedo = tint * uv.x; alpha = 0.5; }";
        const CompiledProgram p = oshader::CompileProgram(host, o);
        CheckProgram(p, "splice");
        CHECK(p.hasSurface && p.surfaceWritesAlpha && p.props.size() == 1 && p.props[0].name == "tint");
        // The surface sees what a surface sees: not the program's uniforms; its inputs stay read-only.
        o.surface = "surface { albedo = u_secret.rgb; }";
        CHECK(Has(ErrorOf(host, o), "unknown name 'u_secret'"));
        CHECK(oshader::CompileProgram(host, o).errors[0].where == "surface");
        o.surface = "surface { uv = vec2(0.0); }";
        CHECK(Has(ErrorOf(host, o), "read-only"));
        o.surface = "mode unlit; surface { albedo = vec3(1.0); }";
        const CompiledProgram u = oshader::CompileProgram(Prog("", kClip, "vec3 albedo = vec3(0.0); surface; color = vec4(albedo * SURFACE_UNLIT, HAS_SURFACE);"), o);
        CHECK(u.ok && u.surfaceUnlit);
        // Each side keeps its own names: a program local may reuse a surface property's name, a surface local may reuse
        // a program local's or property's name, and neither sees the other's (only the surface inputs and outputs).
        const std::string host2 = Prog("property float secret = 1.0;", kClip,
                                       "vec3 base = vec3(0.5); vec3 albedo = base; surface; float edge = 2.0; color = vec4(albedo * edge, 1.0);");
        o.surface = "property float edge = 0.3; surface { float base = edge; float secret = 2.0; albedo = vec3(base * secret); }";
        const CompiledProgram iso = oshader::CompileProgram(host2, o);
        CHECK(iso.ok);
        if (iso.ok) { CHECK(Has(iso.fragment.glsl, "l_edge") && Has(iso.fragment.glsl, "okp_edge")); }
        o.surface = "surface { albedo = vec3(secret); }";
        CHECK(Has(ErrorOf(host2, o), "unknown name 'secret'"));
        o.surface = "surface { albedo = base; }";
        CHECK(Has(ErrorOf(host2, o), "unknown name 'base'"));
        o.surface = "texture secret; surface { }";   // a program property or texture may not reuse a surface's
        CHECK(Has(ErrorOf(host2, o), "already declared"));
        o.surface = "surface { albedo = vec3(1.0); ";
        CHECK(Has(ErrorOf(host, o), "never closed"));
        CHECK(Has(oshader::CompileProgram(host, o).FirstError("host.okayshader"), "host.okayshader (surface):"));
    }

    TEST_STEP("targets");
    {
        std::string why;
        CHECK(okr::CanCompileTarget(okr::ShaderTarget::Glsl) && okr::CanCompileTarget(okr::ShaderTarget::Spirv) && okr::CanCompileTarget(okr::ShaderTarget::Msl));
#ifndef _WIN32
        CHECK(!okr::CanCompileTarget(okr::ShaderTarget::Dxbc, &why) && Has(why, "Windows"));
        const okr::ProgramBinaries dx = okr::BuildProgram(kTiny, ProgramOptions(), okr::ShaderTarget::Dxbc);
        CHECK(!dx.ok && Has(dx.error, "Windows"));
#endif
        const okr::ProgramBinaries gl = okr::BuildProgram(kTiny, ProgramOptions(), okr::ShaderTarget::Glsl);
        CHECK(gl.ok && gl.info.props.size() == 1 && gl.info.textures.size() == 1);
        const okr::ProgramBinaries broken = okr::BuildProgram("program;", ProgramOptions(), okr::ShaderTarget::Spirv, "x.okayshader");
        CHECK(!broken.ok && Has(broken.error, "x.okayshader:"));
        okr::ShaderTarget t;
        CHECK(okr::ShaderTargetFromName("spirv", t) && t == okr::ShaderTarget::Spirv && !okr::ShaderTargetFromName("vulkan", t));
    }

    namespace fs = std::filesystem;
    const okaytest::Sandbox tmpBox("okr_shaders_test", std::string(), false);   // this run's own (runs share the temp folder)
    const fs::path tmp = tmpBox.Dir();
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    TEST_STEP("shader cache");
    {
        okr::ShaderCache cache((tmp / "cache").string());
        ProgramOptions o;
        const okr::ProgramBinaries a = cache.Build(kTiny, o, okr::ShaderTarget::Spirv);
        CHECK(a.ok && !a.fromCache && cache.Misses() == 1 && cache.Hits() == 0);
        const okr::ProgramBinaries b = cache.Build(kTiny, o, okr::ShaderTarget::Spirv);
        CHECK(b.ok && b.fromCache && cache.Hits() == 1);
        {   // a compute program: its container and its buffers come back from the cache
            const std::string kComp = "program;\nbuffer a read;\nindirect d;\ncompute(16) { drawIndirect(d, globalId.x, 3.0, 1.0, 0.0, 0.0); }\n";
            okr::ShaderCache ccache((tmp / "cache_compute").string());
            const okr::ProgramBinaries c1 = ccache.Build(kComp, o, okr::ShaderTarget::Spirv);
            const okr::ProgramBinaries c2 = ccache.Build(kComp, o, okr::ShaderTarget::Spirv);
            CHECK(c1.ok && !c1.fromCache && c1.info.isCompute && c1.vertex.empty() && !c1.compute.empty());
            CHECK(c2.ok && c2.fromCache && c2.info.isCompute && c2.compute == c1.compute && c2.vertex.empty() && c2.fragment.empty());
            CHECK(c2.info.buffers.size() == 2 && c2.info.buffers[1].indirect && c2.info.buffers[1].stage == 1 && c2.info.buffers[0].name == "a");
            const okr::ComputeProgramDesc cd = okr::ToComputeProgramDesc(c2);
            CHECK(cd.binaries.size() == 1 && cd.binaries[0].language == okr::ShaderLanguage::SpirV && cd.uniforms.empty());   // buffer entries are not uniforms
        }
        CHECK(b.vertex == a.vertex && b.fragment == a.fragment);
        CHECK(b.info.props.size() == 1 && b.info.props[0].name == "gain" && b.info.props[0].def[0] == 2.0f && b.info.textures[0].name == "tex");
        // Another target, define, surface or text: a new entry.
        cache.Build(kTiny, o, okr::ShaderTarget::Glsl);
        ProgramOptions od; od.defines = {{"X", 1.0f}};
        cache.Build(kTiny, od, okr::ShaderTarget::Spirv);
        cache.Build(std::string(kTiny) + "\n// edited\n", o, okr::ShaderTarget::Spirv);
        CHECK(cache.Misses() == 4 && cache.Hits() == 1);
        // Defines are sorted into the key: the same set in another order is the same entry.
        ProgramOptions d2a, d2b;
        d2a.defines = {{"A", 1.0f}, {"B", 2.0f}};
        d2b.defines = {{"B", 2.0f}, {"A", 1.0f}};
        CHECK(okr::ShaderCache::Key(kTiny, d2a, okr::ShaderTarget::Glsl) == okr::ShaderCache::Key(kTiny, d2b, okr::ShaderTarget::Glsl));
        CHECK(okr::ShaderCache::Key(kTiny, d2a, okr::ShaderTarget::Glsl) != okr::ShaderCache::Key(kTiny, d2a, okr::ShaderTarget::Msl));
        // A broken source is never stored.
        const okr::ProgramBinaries bad = cache.Build("program; nonsense", o, okr::ShaderTarget::Spirv);
        CHECK(!bad.ok && !fs::exists(cache.PathFor(okr::ShaderCache::Key("program; nonsense", o, okr::ShaderTarget::Spirv), okr::ShaderTarget::Spirv)));
        // Damage an entry at many places: always a miss (rebuilt and stored again), never a crash.
        const std::string path = cache.PathFor(okr::ShaderCache::Key(kTiny, o, okr::ShaderTarget::Spirv), okr::ShaderTarget::Spirv);
        const std::string good = ReadFile(path);
        CHECK(!good.empty());
        int misses = 0;
        for (std::size_t at = 0; at < good.size(); at += 97) {
            std::string damaged = good;
            damaged[at] = (char)(damaged[at] ^ 0x5A);
            WriteFile(path, damaged);
            okr::ProgramBinaries r;
            misses += cache.Load(okr::ShaderCache::Key(kTiny, o, okr::ShaderTarget::Spirv), okr::ShaderTarget::Spirv, r) ? 0 : 1;
        }
        CHECK(misses == (int)((good.size() + 96) / 97));
        WriteFile(path, good.substr(0, good.size() / 2));
        okr::ProgramBinaries r;
        CHECK(!cache.Load(okr::ShaderCache::Key(kTiny, o, okr::ShaderTarget::Spirv), okr::ShaderTarget::Spirv, r));
        CHECK(cache.Build(kTiny, o, okr::ShaderTarget::Spirv).ok && ReadFile(path) == good);   // rebuilt byte for byte
        // Read-only (an exported game): hits work, nothing is written.
        okr::ShaderCache ro((tmp / "cache").string(), true);
        CHECK(ro.Build(kTiny, o, okr::ShaderTarget::Spirv).fromCache);
        CHECK(ro.Build(std::string(kTiny) + "// new", o, okr::ShaderTarget::Spirv).ok && ro.Misses() == 1);
        CHECK(!fs::exists(ro.PathFor(okr::ShaderCache::Key(std::string(kTiny) + "// new", o, okr::ShaderTarget::Spirv), okr::ShaderTarget::Spirv)));
        // Precompile the engine programs (plus lit with each built-in surface) as an export would.
        okr::ShaderCache exportCache((tmp / "export").string());
        std::vector<okr::ProgramRequest> reqs;
        for (const std::string& n : kPrograms) reqs.push_back({kDir + n + ".okayshader", "", {}});
        reqs.push_back({kDir + "lit.okayshader", kDir + "terrain.okayshader", {}});
        reqs.push_back({kDir + "lit.okayshader", kDir + "water.okayshader", {}});
        reqs.push_back({kDir + "lit.okayshader", "", {{"SKINNED", 1.0f}}});
        std::vector<std::string> errors, skipped;
        const int stored = okr::Precompile(exportCache, reqs,
                                           {okr::ShaderTarget::Glsl, okr::ShaderTarget::Spirv, okr::ShaderTarget::Msl, okr::ShaderTarget::Dxbc},
                                           &errors, &skipped);
        for (const std::string& e : errors) std::cerr << "  precompile: " << e << "\n";
        CHECK(errors.empty());
#ifndef _WIN32
        CHECK(stored == (int)reqs.size() * 3 && skipped.size() == 1 && Has(skipped[0], "dxbc"));
#endif
        // A second export of the same files compiles nothing.
        okr::ShaderCache again((tmp / "export").string(), true);
        CHECK(okr::Precompile(again, reqs, {okr::ShaderTarget::Glsl, okr::ShaderTarget::Spirv, okr::ShaderTarget::Msl}) == (int)reqs.size() * 3);
        CHECK(again.Hits() == (int)reqs.size() * 3 && again.Misses() == 0);
        std::cout << "  precompiled " << stored << " entries\n";
    }

    TEST_STEP("hot reload");
    {
        const std::string prog = (tmp / "hot.okayshader").string();
        const std::string surf = (tmp / "hot_surface.okayshader").string();
        const std::string host = Prog("", kClip, "vec3 albedo = vec3(0.0); surface; color = vec4(albedo, 1.0);");
        WriteFile(prog, host);
        WriteFile(surf, "surface { albedo = vec3(1.0, 0.0, 0.0); }");
        okr::ShaderCache cache((tmp / "hotcache").string());
        okr::ShaderLibrary lib(okr::ShaderTarget::Glsl, &cache);
        int swaps = 0;
        std::string lastFrag;
        lib.OnSwap([&](int, const okr::ShaderLibrary::Program& p) {
            ++swaps;
            okr::ShaderBinary b;
            if (okr::ReadShaderBinary(p.binaries.fragment.data(), p.binaries.fragment.size(), b)) lastFrag.assign(b.code.begin(), b.code.end());
        });
        const int id = lib.Load({prog, surf, {}});
        CHECK(lib.Load({prog, surf, {}}) == id && lib.Count() == 1);
        const okr::ShaderLibrary::Program* p = lib.Get(id);
        CHECK(p && p->binaries.ok && p->generation == 1 && swaps == 1 && Has(lastFrag, "vec3(1.0, 0.0, 0.0)"));
        CHECK(lib.Poll(0) == 0 && swaps == 1);                        // nothing changed
        WriteFile(surf, "surface { albedo = vec3(0.0, 1.0, 0.0); }");   // the surface edited
        CHECK(lib.Poll(0) == 1 && swaps == 2 && lib.Get(id)->generation == 2 && Has(lastFrag, "vec3(0.0, 1.0, 0.0)"));
        WriteFile(surf, "surface { albedo = vec3(0.0, 1.0; }");        // a broken edit: the last good one stays
        CHECK(lib.Poll(0) == 0 && swaps == 2 && lib.Get(id)->generation == 2 && !lib.Get(id)->error.empty());
        CHECK(lib.Get(id)->binaries.ok && Has(lastFrag, "vec3(0.0, 1.0, 0.0)"));
        CHECK(lib.Poll(0) == 0 && swaps == 2);                        // the same broken text: not built again
        WriteFile(surf, "surface { albedo = vec3(0.0, 0.0, 1.0); }");   // fixed
        CHECK(lib.Poll(0) == 1 && swaps == 3 && lib.Get(id)->error.empty() && Has(lastFrag, "vec3(0.0, 0.0, 1.0)"));
        WriteFile(prog, host + "\n// a comment changes the text\n");  // the program file itself
        CHECK(lib.Poll(0) == 1 && swaps == 4 && lib.Get(id)->generation == 4);
        WriteFile(prog, host);                                         // both files back to the first texts: a cache hit
        WriteFile(surf, "surface { albedo = vec3(1.0, 0.0, 0.0); }");
        const int hits = cache.Hits();
        CHECK(lib.Poll(0) == 1 && cache.Hits() == hits + 1 && lib.Get(id)->binaries.fromCache);
        WriteFile(surf, "surface { albedo = vec3(0.5); }");             // looked at again only after the interval
        CHECK(lib.Poll(100000) == 0 && lib.Poll(0) == 1);
        fs::remove(prog);                                              // a deleted file: an error, the last good one stays
        CHECK(lib.Poll(0) == 0 && Has(lib.Get(id)->error, "cannot read") && lib.Get(id)->binaries.ok);
        okr::ShaderLibrary missing(okr::ShaderTarget::Spirv);
        const int mid = missing.Load({(tmp / "nope.okayshader").string(), "", {}});
        CHECK(!missing.Get(mid)->binaries.ok && missing.Get(mid)->generation == 0);
    }
    {   // The editor's .okayshader watch (oshader::ShaderFileWatch): a saved file is compiled again at once.
        const fs::path w = tmp / "watch";
        fs::create_directories(w / "sub");
        fs::create_directories(w / ".hidden");
        WriteFile((w / "a.okayshader").string(), "surface { albedo = vec3(1.0); }");
        WriteFile((w / ".hidden" / "x.okayshader").string(), "surface { albedo = vec3(1.0); }");   // hidden folders are skipped
        oshader::ShaderFileWatch watch;
        watch.SetRoot(w.string());
        CHECK(watch.Poll(0).empty() && watch.Watched() == 1);   // the first look only records what is there
        CHECK(watch.Poll(0).empty());
        WriteFile((w / "sub" / "b.okayshader").string(), "surface { albedo = vec3(0.5); }");   // a new file
        std::vector<oshader::ShaderFileWatch::Change> c = watch.Poll(0);
        CHECK(c.size() == 1 && c[0].ok && !c[0].removed && Has(c[0].path, "b.okayshader"));
        WriteFile((w / "a.okayshader").string(), "surface { albedo = vec3(1.0; }");   // a broken edit
        c = watch.Poll(0);
        CHECK(c.size() == 1 && !c[0].ok && !c[0].error.empty() && Has(c[0].path, "a.okayshader"));
        CHECK(!oshader::LoadShaderFile((w / "a.okayshader").string(), 100000).compiled->ok);   // compiled again already
        WriteFile((w / "a.okayshader").string(), "surface { albedo = vec3(0.25); }");   // fixed
        CHECK(watch.Poll(100000).empty());   // looked at only after the interval
        c = watch.Poll(0);
        CHECK(c.size() == 1 && c[0].ok);
        CHECK(oshader::LoadShaderFile((w / "a.okayshader").string(), 100000).compiled->ok);
        fs::remove(w / "sub" / "b.okayshader");
        c = watch.Poll(0);
        CHECK(c.size() == 1 && c[0].removed);
        watch.SetRoot("");
        CHECK(watch.Poll(0).empty() && watch.Watched() == 0);
        oshader::ClearShaderFileCache();
    }
    {   // The exporter's step (PrecompileScenePrograms) and the player's read-only runtime cache (SetRuntimeShaderCache).
        const fs::path dir = tmp / "ShaderCache";
        const fs::path custom = tmp / "custom.okayshader";
        WriteFile(custom.string(), "surface { albedo = vec3(0.2, 0.4, 0.6); }");
        okr::ShaderCache pc(dir.string());
        std::vector<std::string> errors, skipped;
        const int n = okr::PrecompileScenePrograms(pc, {okr::ShaderTarget::Glsl, okr::ShaderTarget::Spirv}, {custom.string()}, &errors, &skipped);
        for (const std::string& e : errors) std::cerr << "  precompile: " << e << "\n";
        CHECK(errors.empty() && skipped.empty());
        CHECK(n >= 2 * 40 && pc.Hits() + pc.Misses() == n);   // every engine program and its variants, posts, present, surfaces, custom x2
        okr::ShaderCache again(dir.string(), true);   // a second export finds every program already there
        CHECK(okr::PrecompileScenePrograms(again, {okr::ShaderTarget::Glsl}, {custom.string()}, &errors) == n / 2);
        CHECK(again.Hits() == n / 2 && again.Misses() == 0);
        okr::SetRuntimeShaderCache(dir.string(), true);
        std::string lit;
        CHECK(okr::EngineShaderSource("lit", lit));
        ProgramOptions o;
        o.defines = {{"INSTANCED", 1.0f}};
        const okr::ProgramBinaries b = okr::BuildProgram(lit, o, okr::ShaderTarget::Glsl, "lit");
        CHECK(b.ok && b.fromCache && okr::RuntimeShaderCache()->Hits() == 1);   // the player compiles nothing
        // The newer passes too, built the way the renderer builds them: the volumetric fog's compute pass, the AO's
        // temporal pass, the motion pass of a skinned mesh, the SSR blur.
        {
            std::string src;
            ProgramOptions vo; vo.defines = {{"MODE", 0.0f}};
            CHECK(okr::EngineShaderSource("volfog", src) && okr::BuildProgram(src, vo, okr::ShaderTarget::Glsl, "volfog").fromCache);
            ProgramOptions go; go.defines = {{"MODE", 1.0f}};
            CHECK(okr::EngineShaderSource("gtao", src) && okr::BuildProgram(src, go, okr::ShaderTarget::Glsl, "gtao").fromCache);
            ProgramOptions mo; mo.defines = {{"MODE", 0.0f}, {"SKINNED", 1.0f}};
            CHECK(okr::EngineShaderSource("motion", src) && okr::BuildProgram(src, mo, okr::ShaderTarget::Glsl, "motion").fromCache);
            CHECK(okr::EngineShaderSource("ssrblur", src) && okr::BuildProgram(src, ProgramOptions(), okr::ShaderTarget::Glsl, "ssrblur").fromCache);
            ProgramOptions co; co.defines = {{"RESET", 1.0f}}; co.spirv = true;
            CHECK(okr::EngineShaderSource("cull", src) && okr::BuildProgram(src, co, okr::ShaderTarget::Spirv, "cull").fromCache);
        }
        // Every file of assets/shaders/okr is in the precompile list: a new program missing from it fails here.
        {
            const std::vector<std::string> names = okr::ScenePrecompileNames();
            int files = 0;
            for (const auto& e : fs::directory_iterator(kDir)) {
                if (e.path().extension() != ".okayshader") continue;
                ++files;
                const std::string n = e.path().stem().string();
                const bool listed = std::find(names.begin(), names.end(), n) != names.end();
                if (!listed) std::cerr << "  " << n << ".okayshader is not precompiled for exported games (PrecompileScenePrograms)\n";
                CHECK(listed);
            }
            CHECK(files >= 20);
        }
        okr::SetRuntimeShaderCache("", true);
        CHECK(okr::RuntimeShaderCache() == nullptr);
    }
    fs::remove_all(tmp);

    std::cout << "  " << g_programs << " program builds, " << g_modules << " SPIR-V modules checked, " << g_containers << " containers read back\n";
    TEST_MAIN_RESULT();
}
