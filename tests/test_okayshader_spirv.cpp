// SPIR-V (okay/Render/Spirv.hpp): OkayShader's binary output and the RHI's hand-built stages, checked without a GPU or any
// other project's tool (no spirv-val, no glslang: rule 19a). Four parts:
//   1. golden instruction streams worked out by hand from the SPIR-V specification: a minimal fragment module word for
//      word, the full-screen vertex stage as text, and the block structure OkayShader writes for `if` + `discard` and for
//      a `for` loop
//   2. our checker refuses broken modules (each mutation names the rule it breaks), so a pass below means something
//   3. every module the RHI uses passes the checker and the RHI's Vulkan rules (ValidateSpirvDesc): the 11 post-chain
//      programs, the bloom pass, the particle pass, the pixel blit, the shared test shaders, surfaces from every example
//      .okayshader file and a source that uses every built-in function, a loop, if / else, swizzle stores and discard
//   4. the RHI's binding rules: uniform block at set 0 / binding 0, texture i at binding 1 + i, varyings by location
#include "test_framework.hpp"
#include "okayshader_cases.hpp"
#include "rhi_test_scene.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/Spirv.hpp"
#include "okay/Render/RHI/BloomPass.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Render/RHI/PixelBlit.hpp"
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Render/RHI/SpirvStage.hpp"
#include "okay/Render/RHI/SurfaceShader.hpp"

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;

namespace {

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::string();
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

bool Passes(const std::vector<std::uint32_t>& w, const std::string& what) {
    const std::string e = spirv::Validate(w);
    if (!e.empty()) std::cerr << "    " << what << ": " << e << "\n";
    return e.empty();
}
bool Refused(const std::vector<std::uint32_t>& w, const std::string& part) {
    const std::string e = spirv::Validate(w);
    if (e.find(part) == std::string::npos) { std::cerr << "    expected a refusal containing '" << part << "', got '" << e << "'\n"; return false; }
    return true;
}

// The opcodes of a module's instructions from its first OpFunction on.
std::vector<std::string> BodyOps(const std::vector<std::uint32_t>& w) {
    std::vector<std::string> out;
    bool in = false;
    for (std::size_t at = 5; at < w.size() && (w[at] >> 16);) {
        const std::uint32_t op = w[at] & 0xFFFFu;
        if (op == spirv::OpFunction) in = true;
        if (in) out.push_back(spirv::OpcodeName(op));
        at += w[at] >> 16;
    }
    return out;
}
std::vector<std::string> Ops(std::initializer_list<std::pair<const char*, int>> runs) {
    std::vector<std::string> v;
    for (const auto& r : runs) for (int i = 0; i < r.second; ++i) v.push_back(r.first);
    return v;
}
bool SameOps(const std::vector<std::string>& got, const std::vector<std::string>& want) {
    if (got == want) return true;
    std::cerr << "    body differs; got:";
    for (const std::string& s : got) std::cerr << " " << s;
    std::cerr << "\n";
    return false;
}

// The instruction at the first occurrence of `op` (its words), empty if none.
std::vector<std::uint32_t> First(const std::vector<std::uint32_t>& w, std::uint32_t op, int nth = 0) {
    for (std::size_t at = 5; at < w.size() && (w[at] >> 16);) {
        const std::uint32_t n = w[at] >> 16;
        if ((w[at] & 0xFFFFu) == op && nth-- == 0) return std::vector<std::uint32_t>(w.begin() + (std::ptrdiff_t)at, w.begin() + (std::ptrdiff_t)(at + n));
        at += n;
    }
    return {};
}

// The minimal fragment module of golden 1: outColor (location 0) = vec4(1, 0, 0, 1).
std::vector<std::uint32_t> MinimalFragment() {
    spirv::Module m(spirv::ExecModel::Fragment);
    const spirv::Id out = m.Output(m.TVec(4), 0, "outColor");
    m.BeginMain();
    m.Store(out, m.CVec({1.0f, 0.0f, 0.0f, 1.0f}));
    m.EndMain();
    return m.Finish();
}

void CheckDesc(const rhi::ShaderDesc& d, const std::string& what) {
    const std::string e = rhi::ValidateSpirvDesc(d);
    if (!e.empty()) std::cerr << "    " << what << ": " << e << "\n";
    CHECK(e.empty());
}

} // namespace

int main() {
    RUN_SUITE("okayshader_spirv");

    // ---- 1a. Golden: a minimal fragment module, word for word ---------------------------------------------------------
    // Worked out by hand from the specification: ids are handed out in the order the builder makes things (float 1, vec4
    // 2, pointer 3, outColor 4, void 5, function type 6, main 7, its label 8, constants 1.0 = 9, 0.0 = 10, the vec4 11), so
    // the bound is 12. Strings are UTF-8 bytes, the first in the low byte, nul-terminated and padded to a word.
    {
        const std::vector<std::uint32_t> want = {
            0x07230203u, 0x00010000u, 0u, 12u, 0u,                 // magic, version 1.0, generator 0, bound 12, schema 0
            0x00020011u, 1u,                                       // OpCapability Shader
            0x0003000Eu, 0u, 1u,                                   // OpMemoryModel Logical GLSL450
            0x0006000Fu, 4u, 7u, 0x6E69616Du, 0u, 4u,              // OpEntryPoint Fragment %7 "main" %4
            0x00030010u, 7u, 7u,                                   // OpExecutionMode %7 OriginUpperLeft
            0x00050005u, 4u, 0x4374756Fu, 0x726F6C6Fu, 0u,         // OpName %4 "outColor"
            0x00040005u, 7u, 0x6E69616Du, 0u,                      // OpName %7 "main"
            0x00040047u, 4u, 30u, 0u,                              // OpDecorate %4 Location 0
            0x00030016u, 1u, 32u,                                  // %1 = OpTypeFloat 32
            0x00040017u, 2u, 1u, 4u,                               // %2 = OpTypeVector %1 4
            0x00040020u, 3u, 3u, 2u,                               // %3 = OpTypePointer Output %2
            0x0004003Bu, 3u, 4u, 3u,                               // %4 = OpVariable %3 Output
            0x00020013u, 5u,                                       // %5 = OpTypeVoid
            0x00030021u, 6u, 5u,                                   // %6 = OpTypeFunction %5
            0x0004002Bu, 1u, 9u, 0x3F800000u,                      // %9 = OpConstant %1 1.0
            0x0004002Bu, 1u, 10u, 0u,                              // %10 = OpConstant %1 0.0
            0x0007002Cu, 2u, 11u, 9u, 10u, 10u, 9u,                // %11 = OpConstantComposite %2 %9 %10 %10 %9
            0x00050036u, 5u, 7u, 0u, 6u,                           // %7 = OpFunction %5 None %6
            0x000200F8u, 8u,                                       // %8 = OpLabel
            0x0003003Eu, 4u, 11u,                                  // OpStore %4 %11
            0x000100FDu,                                           // OpReturn
            0x00010038u,                                           // OpFunctionEnd
        };
        const std::vector<std::uint32_t> got = MinimalFragment();
        CHECK(got == want);
        if (got != want) std::cerr << spirv::Disassemble(got);
        CHECK(Passes(got, "minimal fragment"));
    }

    // ---- 1b. Golden: the full-screen vertex stage (BloomPass.hpp), as text ------------------------------------------------
    // uv = aPos * 0.5 + 0.5 (the 0.5 widened to a vec2 for the add), Position = rhiClip(vec4(aPos, 0, 1)): z' = (z + w) * 0.5.
    {
        const std::string want =
            "; SPIR-V 1.0, bound 29\n"
            "OpCapability 1\n"
            "OpMemoryModel 0 1\n"
            "OpEntryPoint 0 %3 \"main\" %8 %15 %21\n"
            "OpName %3 \"main\"\n"
            "OpName %8 \"a0\"\n"
            "OpName %15 \"v0\"\n"
            "OpName %21 \"gl_Position\"\n"
            "OpDecorate %8 30 0\n"
            "OpDecorate %15 30 0\n"
            "OpDecorate %21 11 0\n"
            "%1 = OpTypeVoid\n"
            "%2 = OpTypeFunction %1\n"
            "%5 = OpTypeFloat 32\n"
            "%6 = OpTypeVector %5 2\n"
            "%7 = OpTypePointer 1 %6\n"
            "%8 = OpVariable %7 1\n"
            "%10 = OpConstant %5 1056964608\n"
            "%14 = OpTypePointer 3 %6\n"
            "%15 = OpVariable %14 3\n"
            "%16 = OpConstant %5 0\n"
            "%17 = OpConstant %5 1065353216\n"
            "%18 = OpTypeVector %5 4\n"
            "%20 = OpTypePointer 3 %18\n"
            "%21 = OpVariable %20 3\n"
            "%3 = OpFunction %1 0 %2\n"
            "%4 = OpLabel\n"
            "%9 = OpLoad %6 %8\n"
            "%11 = OpVectorTimesScalar %6 %9 %10\n"
            "%12 = OpCompositeConstruct %6 %10 %10\n"
            "%13 = OpFAdd %6 %11 %12\n"
            "OpStore %15 %13\n"
            "%19 = OpCompositeConstruct %18 %9 %16 %17\n"
            "%22 = OpCompositeExtract %5 %19 2\n"
            "%23 = OpCompositeExtract %5 %19 3\n"
            "%24 = OpFAdd %5 %22 %23\n"
            "%25 = OpFMul %5 %24 %10\n"
            "%26 = OpCompositeExtract %5 %19 0\n"
            "%27 = OpCompositeExtract %5 %19 1\n"
            "%28 = OpCompositeConstruct %18 %26 %27 %25 %23\n"
            "OpStore %21 %28\n"
            "OpReturn\n"
            "OpFunctionEnd\n";
        const std::string got = spirv::Disassemble(rhi::FullscreenVertSpirv());
        CHECK(got == want);
        if (got != want) std::cerr << got;
        CHECK(Passes(rhi::FullscreenVertSpirv(), "full-screen vertex"));
    }

    // ---- 1c. Golden: OkayShader's block structure for if + discard, and for a loop (pass host) ------------------------------
    // The start of main is the same for every pass: 7 Function variables (the surface outputs; a loop adds its counter and
    // its float), time (access chain + load), uv (load), the 7 outputs' starting values (stores).
    {
        oshader::CompileOptions o; o.rhiRegisters = true;
        const oshader::Compiled c = oshader::Compile("mode unlit;\nsurface { if (uv.x > 0.5) { discard; } alpha = 0.5; }\n", o);
        CHECK(c.ok);
        const std::vector<std::string> want = Ops({
            {"OpFunction", 1}, {"OpLabel", 1}, {"OpVariable", 7}, {"OpAccessChain", 1}, {"OpLoad", 2}, {"OpStore", 7},
            {"OpCompositeExtract", 1}, {"OpFOrdGreaterThan", 1}, {"OpSelectionMerge", 1}, {"OpBranchConditional", 1},
            {"OpLabel", 1}, {"OpKill", 1},                                      // then: discard ends the block
            {"OpLabel", 1}, {"OpStore", 1},                                     // the merge block: alpha = 0.5
            {"OpLoad", 2}, {"OpFAdd", 1}, {"OpLoad", 1}, {"OpCompositeConstruct", 1}, {"OpStore", 1},   // colour out
            {"OpReturn", 1}, {"OpFunctionEnd", 1}});
        CHECK(SameOps(BodyOps(c.spirvPass), want));
        // No else: the false target of the branch is the merge block.
        const std::vector<std::uint32_t> merge = First(c.spirvPass, spirv::OpSelectionMerge), br = First(c.spirvPass, spirv::OpBranchConditional);
        CHECK(merge.size() == 3 && br.size() == 4 && merge[1] == br[3]);
        CHECK(Passes(c.spirvPass, "if + discard"));
    }
    {
        oshader::CompileOptions o; o.rhiRegisters = true;
        const oshader::Compiled c = oshader::Compile("mode unlit;\nsurface { for i in 0..3 { alpha += 0.25; } }\n", o);
        CHECK(c.ok);
        const std::vector<std::string> want = Ops({
            {"OpFunction", 1}, {"OpLabel", 1}, {"OpVariable", 9}, {"OpAccessChain", 1}, {"OpLoad", 2}, {"OpStore", 7},
            {"OpStore", 1}, {"OpBranch", 1},                                    // counter = 0, into the loop header
            {"OpLabel", 1}, {"OpLoopMerge", 1}, {"OpBranch", 1},                // header
            {"OpLabel", 1}, {"OpLoad", 1}, {"OpSLessThan", 1}, {"OpBranchConditional", 1},   // condition: i < 3
            {"OpLabel", 1}, {"OpLoad", 1}, {"OpConvertSToF", 1}, {"OpStore", 1},  // body: the float loop variable
            {"OpLoad", 1}, {"OpFAdd", 1}, {"OpStore", 1}, {"OpBranch", 1},        // alpha += 0.25, to the continue block
            {"OpLabel", 1}, {"OpLoad", 1}, {"OpIAdd", 1}, {"OpStore", 1}, {"OpBranch", 1},   // continue: i++, back edge
            {"OpLabel", 1},                                                     // merge
            {"OpLoad", 2}, {"OpFAdd", 1}, {"OpLoad", 1}, {"OpCompositeConstruct", 1}, {"OpStore", 1},
            {"OpReturn", 1}, {"OpFunctionEnd", 1}});
        CHECK(SameOps(BodyOps(c.spirvPass), want));
        // The loop merge names the condition's exit as its merge block and the block that branches back as its continue target.
        const std::vector<std::uint32_t> lm = First(c.spirvPass, spirv::OpLoopMerge), cond = First(c.spirvPass, spirv::OpBranchConditional);
        CHECK(lm.size() == 4 && cond.size() == 4 && lm[1] == cond[3]);
        CHECK(Passes(c.spirvPass, "loop"));
    }

    // ---- 2. The checker refuses broken modules ------------------------------------------------------------------------
    {
        const std::vector<std::uint32_t> good = MinimalFragment();
        auto mutate = [&](std::size_t at, std::uint32_t v) { std::vector<std::uint32_t> w = good; w[at] = v; return w; };
        auto find = [&](std::uint32_t word) { for (std::size_t i = 5; i < good.size(); ++i) if (good[i] == word) return i; return (std::size_t)0; };
        CHECK(Refused(mutate(0, 0x03022307u), "magic"));
        CHECK(Refused(mutate(3, 5u), "not below the bound"));
        const std::size_t em = find(0x00030010u);   // OpExecutionMode -> OpName of the same size would break layout; use OpNop words
        CHECK(em != 0);
        {   // the execution mode removed (its 3 words dropped): a fragment entry point without OriginUpperLeft
            std::vector<std::uint32_t> w = good; w.erase(w.begin() + (std::ptrdiff_t)em, w.begin() + (std::ptrdiff_t)em + 3);
            CHECK(Refused(w, "OriginUpperLeft"));
        }
        {   // a second OpTypeFloat 32 (ids 12, bound 13)
            std::vector<std::uint32_t> w = good; const std::size_t f = find(0x00030016u);
            w.insert(w.begin() + (std::ptrdiff_t)f + 3, {0x00030016u, 12u, 32u}); w[3] = 13u;
            CHECK(Refused(w, "declared twice"));
        }
        {   // OpStore into a constant (not a pointer)
            std::vector<std::uint32_t> w = good; const std::size_t s = find(0x0003003Eu); w[s + 1] = 9u;
            CHECK(Refused(w, "not a pointer"));
        }
        {   // a vector constant built from a type id
            std::vector<std::uint32_t> w = good; const std::size_t s = find(0x0007002Cu); w[s + 3] = 2u;
            CHECK(Refused(w, "constituent"));
        }
        {   // the OpReturn replaced by OpNop: the block has no terminator
            std::vector<std::uint32_t> w = good; const std::size_t s = find(0x000100FDu); w[s] = 0x00010000u;
            CHECK(Refused(w, "no terminator"));
        }
        {   // an id used before it is defined: the store names the label's id... made later: give the store a fresh id 12
            std::vector<std::uint32_t> w = good; const std::size_t s = find(0x0003003Eu); w[s + 2] = 12u; w[3] = 13u;
            CHECK(Refused(w, "before it is defined"));
        }
        {   // an Output without a Location (Vulkan)
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id out = m.GlobalVar(spirv::Output, m.TVec(4), "c");
            m.BeginMain(); m.Store(out, m.CVec({0, 0, 0, 1})); m.EndMain();
            CHECK(Refused(m.Finish(), "without a Location"));
        }
        {   // a store into an Input
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id in = m.Input(m.TVec(4), 0, "i");
            const spirv::Id out = m.Output(m.TVec(4), 0, "o");
            m.BeginMain(); m.Store(in, m.CVec({0, 0, 0, 1})); m.Store(out, m.Load(in)); m.EndMain();
            CHECK(Refused(m.Finish(), "read-only"));
        }
        {   // a Block member without an Offset (Vulkan)
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id st = m.TStruct({m.TVec(4)});
            m.Decorate(st, spirv::DecBlock);
            const spirv::Id ub = m.GlobalVar(spirv::Uniform, st, "u");
            m.Decorate(ub, spirv::DecDescriptorSet, {0}); m.Decorate(ub, spirv::DecBinding, {0});
            const spirv::Id out = m.Output(m.TVec(4), 0, "o");
            m.BeginMain(); m.Store(out, m.Member(ub, 0)); m.EndMain();
            CHECK(Refused(m.Finish(), "without an Offset"));
        }
        {   // a vec3 member at an offset that is not a multiple of 16 (Vulkan's alignment)
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id ub = m.UniformBlock({spirv::BlockMember{"a", spirv::MemberType::Float, 0}, spirv::BlockMember{"b", spirv::MemberType::Vec3, 4}}, 0, 0, "u");
            const spirv::Id out = m.Output(m.TVec(4), 0, "o");
            m.BeginMain(); m.Store(out, m.Construct(m.TVec(4), {m.Member(ub, 1), m.Member(ub, 0)})); m.EndMain();
            CHECK(Refused(m.Finish(), "alignment"));
        }
        {   // implicit-LOD sampling in a vertex stage
            spirv::Module m(spirv::ExecModel::Vertex);
            const spirv::Id tex = m.SampledImage(0, 1, "t");
            const spirv::Id pos = m.BuiltInVar(spirv::Output, m.TVec(4), spirv::BuiltInPosition, "p");
            m.BeginMain(); m.Store(pos, m.Sample(tex, m.CVec({0.5f, 0.5f}))); m.EndMain();
            CHECK(Refused(m.Finish(), "fragment stage"));
        }
        {   // a select of vectors by a scalar condition (not allowed in SPIR-V 1.0): written by hand, the builder widens it
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id out = m.Output(m.TVec(4), 0, "o");
            m.BeginMain();
            m.Store(out, m.Emit(spirv::OpSelect, m.TVec(4), {m.CBool(true), m.CVec({1, 1, 1, 1}), m.CVec({0, 0, 0, 1})}));
            m.EndMain();
            CHECK(Refused(m.Finish(), "component count"));
        }
        {   // a selection merge that is not just before the conditional branch
            spirv::Module m(spirv::ExecModel::Fragment);
            const spirv::Id out = m.Output(m.TVec(4), 0, "o");
            m.BeginMain();
            const spirv::Id a = m.NewLabel(), b = m.NewLabel();
            m.SelectionMerge(b);
            m.Store(out, m.CVec({0, 0, 0, 1}));
            m.BranchIf(m.CBool(true), a, b);
            m.StartBlock(a); m.Branch(b); m.StartBlock(b);
            m.EndMain();
            CHECK(Refused(m.Finish(), "just before"));
        }
    }

    // ---- 3. Every module the RHI uses ---------------------------------------------------------------------------------
    {
        std::string err;
        const std::vector<rhi::ShaderDesc>& post = rhi::PostShaderDescs(&err);
        CHECK(post.size() == rhi::PostSources().size() && !post.empty());
        for (std::size_t i = 0; i < post.size(); ++i) CheckDesc(post[i], std::string("post ") + rhi::PostSources()[i].name);
        for (const rhi::ShaderDesc& d : rhi::BloomPassShaderDescs()) CheckDesc(d, "bloom");
        CheckDesc(rhi::ParticleShaderDesc(), "particles");
        CheckDesc(rhi::PixelBlitShaderDesc(), "pixel blit");
        CheckDesc(rhitest::ColorShader(), "test colour");
        CheckDesc(rhitest::TexturedShader(), "test textured");
        CheckDesc(rhitest::InstancedShader(), "test instanced");
        std::cerr << "  " << post.size() + 8 << " RHI shaders checked\n";
    }
    {
        const char* files[] = {"examples/shaders/lava.okayshader", "examples/shaders/rim_glow.okayshader", "examples/shaders/dissolve.okayshader"};
        std::vector<std::pair<std::string, std::string>> sources = {{"everything", okayshadertest::kEverything}};
        for (const char* f : files) sources.push_back({f, ReadFile(std::string(OKAY_SOURCE_DIR) + "/" + f)});
        oshader::CompileOptions withSpirv; withSpirv.spirv = true;
        for (const auto& s : sources) {
            CHECK(!s.second.empty());
            // The renderers' own compiles (no options) write no SPIR-V: they do not pay for it.
            CHECK(oshader::Compile(s.second).spirvPass.empty());
            const oshader::Compiled c = oshader::Compile(s.second, withSpirv);
            CHECK(c.ok);
            if (!c.ok) { std::cerr << "    " << s.first << ": " << c.FirstError() << "\n"; continue; }
            CHECK(Passes(c.spirvPass, s.first + " (pass)"));
            CHECK(Passes(c.spirvSurface, s.first + " (surface)"));
            spirv::ModuleInfo mi;
            CHECK(spirv::Validate(c.spirvSurface, &mi).empty());
            CHECK(mi.stage == spirv::ExecModel::Fragment && mi.outputLocations == std::vector<int>{0});
            // Bindings: the uniform block at 0, texture i at 1 + i.
            std::vector<std::uint32_t> want = {0u};
            for (std::size_t t = 0; t < c.textures.size(); ++t) want.push_back(1u + (std::uint32_t)t);
            CHECK(mi.bindings == want);
            if (c.unlit) {   // the whole RHI shader (the surface vertex stage too)
                rhi::ShaderDesc d; std::string e;
                CHECK(rhi::ShaderFromSurface(c, d, &e));
                CheckDesc(d, s.first + " surface");
            }
            if (c.usesDiscard) CHECK(!First(c.spirvPass, spirv::OpKill).empty());
            std::cerr << "  " << s.first << ": pass " << c.spirvPass.size() << " words, surface " << c.spirvSurface.size() << " words\n";
        }
        // The everything source uses all GLSL.std.450 instructions OkayShader writes, a loop, an if / else and a discard.
        const oshader::Compiled e = oshader::Compile(okayshadertest::kEverything, withSpirv);
        const std::string dis = spirv::Disassemble(e.spirvSurface);
        CHECK(dis.find("OpLoopMerge") != std::string::npos && dis.find("OpSelectionMerge") != std::string::npos);
        CHECK(dis.find("OpKill") != std::string::npos && dis.find("OpImageSampleImplicitLod") != std::string::npos);
        CHECK(dis.find("OpExtInstImport \"GLSL.std.450\"") != std::string::npos);
    }

    // ---- 4. The Vulkan rules of a description: mismatches are refused ----------------------------------------------------
    {
        rhi::ShaderDesc d = rhitest::TexturedShader();
        CHECK(rhi::ValidateSpirvDesc(d).empty());
        rhi::ShaderDesc noTex = d; noTex.textures.clear();   // the fragment samples binding 1, which is no longer a slot
        CHECK(rhi::ValidateSpirvDesc(noTex).find("binding 1") != std::string::npos);
        rhi::ShaderDesc oneAttr = d; oneAttr.attributes = {"aPos"};   // the vertex stage reads location 1
        CHECK(rhi::ValidateSpirvDesc(oneAttr).find("location 1") != std::string::npos);
        rhi::ShaderDesc swapped = d; std::swap(swapped.spirvVertex, swapped.spirvFragment);
        CHECK(!rhi::ValidateSpirvDesc(swapped).empty());
        rhi::ShaderDesc noVarying = rhitest::ColorShader();   // a vertex stage that writes no varying 0 for the fragment's input
        rhi::SpirvStage v(spirv::ExecModel::Vertex, noVarying);
        v.Position(v.MatTimesVec(v.U("uMVP"), v.Join({v.Attr(0, 3), v.F(1.0f)})));
        noVarying.spirvVertex = v.Finish();
        CHECK(rhi::ValidateSpirvDesc(noVarying).find("varying 0") != std::string::npos);
        rhi::ShaderDesc none; CHECK(rhi::ValidateSpirvDesc(none) == "no SPIR-V");
        // A uniform name the description does not have: SpirvStage gives no module.
        rhi::SpirvStage bad(spirv::ExecModel::Vertex, d);
        bad.U("uNotThere");
        CHECK(bad.Finish().empty());
    }

    TEST_MAIN_RESULT();
}
