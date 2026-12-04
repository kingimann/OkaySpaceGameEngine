#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Render/RHI/PostChain.hpp"
#include <fstream>
#include <sstream>
#include <string>

// The post chain's HLSL (Direct3D 11 and 12) since round 4: the OkayShader compiler writes it from the one source of each
// pass (rhi::PostChain, PostChain.cpp), with the RHI's binding rules. Text checks only: this cannot compile HLSL (no
// D3DCompile on Linux) and it runs on no GPU, so the HLSL is UNVERIFIED there; tests/rhi_device_checks.hpp runs it on
// WARP in the windows-tests workflow. Also checks that the Direct3D renderer no longer carries a copy of its own.
namespace {
std::string Slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); std::ostringstream o; o << f.rdbuf(); return o.str(); }
bool Has(const std::string& h, const std::string& n) { return h.find(n) != std::string::npos; }
int Count(const std::string& h, char c) { int n = 0; for (char x : h) n += x == c; return n; }
}

int main() {
    RUN_SUITE("d3d_post_hlsl");
    std::string err;
    const std::vector<okay::rhi::ShaderDesc>& descs = okay::rhi::PostShaderDescs(&err);
    if (!err.empty()) std::printf("  compile: %s\n", err.c_str());
    CHECK(descs.size() == (std::size_t)okay::rhi::kPostProgCount);
    for (const okay::rhi::ShaderDesc& d : descs) {
        const std::string h = okay::rhi::ValidateHlslDesc(d), m = okay::rhi::ValidateMslDesc(d), v = okay::rhi::ValidateShaderDesc(d);
        if (!h.empty() || !m.empty() || !v.empty()) std::printf("  %s: hlsl '%s' msl '%s' desc '%s'\n", d.debugName, h.c_str(), m.c_str(), v.c_str());
        CHECK(h.empty() && m.empty() && v.empty());
        // Braces and parentheses balance (a dropped line would show here).
        CHECK(Count(d.hlslFragment, '{') == Count(d.hlslFragment, '}'));
        CHECK(Count(d.hlslFragment, '(') == Count(d.hlslFragment, ')'));
        CHECK(Has(d.hlslFragment, "register(b0)") && !Has(d.hlslFragment, "register(b4)"));   // the RHI's uniform block
        CHECK(!Has(d.hlslFragment, "uSamp"));                                                   // each texture its own sampler
        for (std::size_t t = 0; t < d.textures.size(); ++t)
            CHECK(Has(d.hlslFragment, "register(t" + std::to_string(t) + ")") && Has(d.hlslFragment, "register(s" + std::to_string(t) + ")"));
    }
    // The uber pass's tone curves (provenance audit A10: the published formulas, used as published), in its one source; its
    // HLSL reads every setting from the cbuffer.
    const std::string uberSrc = okay::rhi::PostSources()[okay::rhi::kPostUber].text;
    CHECK(Has(uberSrc, "(c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14)"));   // ACES fit (Narkowicz)
    CHECK(Has(uberSrc, "float w = 11.2;") && Has(uberSrc, "0.15 * x2 + 0.10 * 0.50"));   // Hable's curve
    if (descs.size() == (std::size_t)okay::rhi::kPostProgCount)
        for (const char* n : {"okp_exposureV", "okp_tonemapV", "okp_liftV", "okp_gammaAdjV", "okp_vignetteSmoothV"})
            CHECK(Has(descs[okay::rhi::kPostUber].hlslFragment, n));

    std::string here = OKAY_TESTS_DIR "/test_d3d_post_hlsl.cpp";
    std::string root = here.substr(0, here.find_last_of("/\\") + 1) + "../engine/";
    const std::string d11 = Slurp(root + "src/Render/D3D11Renderer.cpp") + Slurp(root + "include/okay/Render/D3D11Hlsl.hpp");
    CHECK(!d11.empty());
    // Direct3D 11 runs the RHI chain and has no post shaders of its own (the shared header is gone).
    CHECK(Has(d11, "rhiPost->Apply(pf, ps)"));
    for (const char* gone : {"OKAY_POST_HLSL", "D3DPostHLSL.hpp", "PSUber", "PSDown", "PSEdgeSmooth", "PSAoMul", "PSDofBlur"})
        CHECK(!Has(d11, gone));
    CHECK(Slurp(root + "include/okay/Render/D3DPostHLSL.hpp").empty());
    TEST_MAIN_RESULT();
}
