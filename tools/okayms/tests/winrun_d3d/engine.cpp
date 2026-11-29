// The engine's own shaders, compiled and drawn (tools/okayms/tests/test_winrun_d3d.cpp builds this with MinGW g++ and
// the engine's headers and OkayShader.cpp).
//   engine.exe compile TAG ROOT   compiles every shader pair the engine compiles at run time and writes PAIR.TAG.vs and
//                                 PAIR.TAG.ps: the Direct3D 11 renderer's shaders (D3D11Hlsl.hpp with the Xbox overlay
//                                 pair), the renderer's custom-surface variant for each example .okayshader, the RHI
//                                 bloom pass, the Direct3D 12 renderer's shader (as written, vs_5_1 / ps_5_1, into
//                                 PAIR.TAG51.*, and as vs_5_0 / ps_5_0 so Direct3D 11 can draw it) and the Xbox
//                                 triangle. Texts that live in .cpp files are read from ROOT's sources. With TAG "wine"
//                                 the texts are first changed so Wine 9.0's compiler takes them, without changing what
//                                 they compute: [unroll] and [loop] are removed, acos / asin / atan / atan2 (which it
//                                 does not have) come from a prelude with the same polynomials as okay-winrun's, and the
//                                 Xbox triangle indexes its const arrays with (int)id (a uint index into them stops it on
//                                 an assertion). Pairs it still cannot compile (the custom surfaces: overloads) are skipped.
//   engine.exe draw TAG           draws each pair with Direct3D 11 into an 8x8 float target and prints its pixels
//                                 ("PAIR row y: ..."), or "PAIR refused" when a blob is refused.
//   engine.exe dis FILE           prints D3DDisassemble of a blob.
// Written for these tests from Microsoft's Direct3D 11 and D3DCompile / D3DReflect / D3DDisassemble documentation.
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "okay/Render/D3D11OverlayHlsl.hpp"
#include "okay/Render/OkayShader.hpp"

namespace {

struct Pair {
    std::string name, vsText, psText, vsEntry, psEntry, vsTarget, psTarget;
    bool wineCan = true;
    std::vector<std::pair<int, float>> cb0;  // floats of b0 set for this pair (so its main path runs)
};
// The renderer's b0 (D3D11Hlsl.hpp, the same head in the Direct3D 12 text): shadow-only pass off (uShadowAlpha < 0),
// lit, textured, normal-mapped, two lights, metal-roughness and emissive textures on.
const std::vector<std::pair<int, float>> kLitMaterial = {{58, -1}, {43, 0}, {47, 1}, {51, 1}, {63, 0}, {96, 2}, {97, 1}, {98, 1}, {36, 0}, {37, 0}, {38, 0}, {32, 0.8f}, {33, 0.6f}, {34, 0.4f}};

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// The C++ string literals assigned to `name` in a source file, joined (comments skipped, escapes decoded).
std::string Literal(const std::string& src, const std::string& name) {
    size_t i = src.find(name + " =");
    if (i == std::string::npos) return "";
    std::string out;
    for (i += name.size() + 2; i < src.size() && src[i] != ';'; ++i) {
        if (src.compare(i, 2, "//") == 0) {
            i = src.find('\n', i);
            if (i == std::string::npos) break;
            continue;
        }
        if (src[i] != '"') continue;
        for (++i; i < src.size() && src[i] != '"'; ++i) {
            if (src[i] != '\\') { out += src[i]; continue; }
            const char e = src[++i];
            out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
        }
    }
    return out;
}

std::string Replace(std::string s, const std::string& from, const std::string& to) {
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
    return s;
}

const char kWinePrelude[] =
    "float okw_acos(float x) { float a = abs(x); float r = sqrt(1.0 - a) * (1.5707288 + a * (-0.2121144 + a * (0.0742610 + a * -0.0187293))); return x < 0.0 ? 3.14159265 - r : r; }\n"
    "float okw_asin(float x) { return 1.57079633 - okw_acos(x); }\n"
    "float okw_atan(float x) { float a = abs(x); float t = a > 1.0 ? 1.0 / a : a; float t2 = t * t;\n"
    "  float r = t * (0.9998660 + t2 * (-0.3302995 + t2 * (0.1801410 + t2 * (-0.0851330 + t2 * 0.0208351))));\n"
    "  r = a > 1.0 ? 1.57079633 - r : r; return x < 0.0 ? -r : r; }\n"
    "float okw_atan2(float y, float x) { float r = okw_atan(y / x); if (x < 0.0) r += (y >= 0.0 ? 3.14159265 : -3.14159265);\n"
    "  if (x == 0.0) r = y > 0.0 ? 1.57079633 : (y < 0.0 ? -1.57079633 : 0.0); return r; }\n"
    "#define acos okw_acos\n#define asin okw_asin\n#define atan2 okw_atan2\n#define atan okw_atan\n";

// root empty: only the names and the drawing settings are wanted (no texts are read).
std::vector<Pair> Pairs(const std::string& root) {
    std::vector<Pair> v;
    auto add = [&](const std::string& name, const std::string& vs, const std::string& ps, const char* ve, const char* pe, const char* vt,
                   const char* pt) {
        Pair p;
        p.name = name;
        p.vsText = vs;
        p.psText = ps;
        p.vsEntry = ve;
        p.psEntry = pe;
        p.vsTarget = vt;
        p.psTarget = pt;
        v.push_back(p);
        return &v.back();
    };
    const std::string k11 = okay::D3D11BundleSourceText();
    add("d3d11_main", k11, k11, "VSMain", "PSMain", "vs_4_0", "ps_4_0")->cb0 = kLitMaterial;
    add("d3d11_skin", k11, k11, "VSSkin", "PSMain", "vs_4_0", "ps_4_0")->cb0 = kLitMaterial;
    add("d3d11_depth", k11, k11, "VSDepth", "PSAoDepth", "vs_4_0", "ps_4_0");
    add("d3d11_depthskin", k11, k11, "VSDepthSkin", "PSAoDepth", "vs_4_0", "ps_4_0");
    for (const char* ps : {"PSSky", "PSDown", "PSBlur", "PSUber", "PSEdgeSmooth", "PSAo", "PSAoMul", "PSDof", "PSDofCopy", "PSDofBlur"})
        add(std::string("d3d11_") + ps, k11, k11, "VSQuad", ps, "vs_4_0", "ps_4_0");
    add("d3d11_overlay", k11, k11, "VSOverlay", "PSOverlay", "vs_4_0", "ps_4_0");
    for (const char* n : {"dissolve", "lava", "rim_glow"}) {
        if (root.empty()) {
            add(std::string("custom_") + n, "", "", "VSMain", "PSMain", "vs_4_0", "ps_4_0")->cb0 = kLitMaterial;
            continue;
        }
        const okay::oshader::Compiled c = okay::oshader::Compile(ReadFile(root + "/examples/shaders/" + n + ".okayshader"));
        std::string src = okay::D3D11HlslSource();
        const size_t at = src.find("float4 PSMain(");
        if (!c.ok || at == std::string::npos) {
            std::printf("FAIL custom %s: the .okayshader did not compile\n", n);
            continue;
        }
        src.insert(at, "#define OKAY_SURFACE 1\n" + c.hlsl);
        Pair* c2 = add(std::string("custom_") + n, k11, src, "VSMain", "PSMain", "vs_4_0", "ps_4_0");
        c2->wineCan = false;
        c2->cb0 = kLitMaterial;
    }
    const std::string k12 = Literal(ReadFile(root + "/engine/src/Render/D3D12Renderer.cpp"), "kHLSL12");
    add("d3d12_main", k12, k12, "VSMain", "PSMain", "vs_5_0", "ps_5_0")->cb0 = kLitMaterial;
    const std::string bloom = ReadFile(root + "/engine/src/Render/RHI/BloomPass.cpp");
    const std::string prelude = Literal(ReadFile(root + "/engine/src/Render/RHI/D3D11Device.cpp"), "kHlslPrelude");
    for (const char* n : {"Bright", "Blur", "Add"})
        add(std::string("rhi_") + n, prelude + Literal(bloom, "kFullscreenVertHlsl"), prelude + Literal(bloom, std::string("k") + n + "Hlsl"),
            "VSMain", "PSMain", "vs_4_0", "ps_4_0")->cb0 = {{0, 0.2f}};  // uThresh, uDir, uStrength
    Pair* x = add("xbox_triangle", ReadFile(root + "/platform/xbox_uwp/app/shaders/tri_vs.hlsl"),
                  ReadFile(root + "/platform/xbox_uwp/app/shaders/tri_ps.hlsl"), "main", "main", "vs_4_0", "ps_4_0");
    x->cb0 = {{0, 0.1f}, {1, -0.05f}, {2, 1.25f}, {3, 0}};  // offset, aspect, pad
    return v;
}

bool CompileOne(const std::string& text, const std::string& entry, const std::string& target, const std::string& path, bool wine) {
    std::string src = text;
    if (wine) {
        src = Replace(Replace(src, "[unroll]", ""), "[loop]", "");
        src = Replace(src, "[id]", "[(int)id]");
        src = std::string(kWinePrelude) + src;
    }
    ID3DBlob* code = nullptr;
    ID3DBlob* err = nullptr;
    const HRESULT hr = D3DCompile(src.data(), src.size(), "engine", nullptr, nullptr, entry.c_str(), target.c_str(), 0, 0, &code, &err);
    if (FAILED(hr) || !code) {
        std::fprintf(stderr, "%s %s: %08lx %s\n", entry.c_str(), target.c_str(), static_cast<unsigned long>(hr),
                     err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        if (err) err->Release();
        return false;
    }
    std::ofstream(path, std::ios::binary).write(static_cast<const char*>(code->GetBufferPointer()), code->GetBufferSize());
    code->Release();
    if (err) err->Release();
    return true;
}

int Compile(const std::string& tag, const std::string& root) {
    const bool wine = tag == "wine";
    int failed = 0, n = 0;
    auto check = [&](bool ok, const std::string& what) {
        ++n;
        std::printf("%s %d %s\n", ok ? "ok" : "FAIL", n, what.c_str());
        failed += !ok;
    };
    for (const Pair& p : Pairs(root)) {
        if (wine && !p.wineCan) continue;
        check(CompileOne(p.vsText, p.vsEntry, p.vsTarget, p.name + "." + tag + ".vs", wine), p.name + " " + p.vsEntry + " " + p.vsTarget);
        check(CompileOne(p.psText, p.psEntry, p.psTarget, p.name + "." + tag + ".ps", wine), p.name + " " + p.psEntry + " " + p.psTarget);
    }
    if (!wine) {
        // The Direct3D 12 renderer's own targets (Wine's compiler has no shader model 5.1).
        const std::string k12 = Literal(ReadFile(root + "/engine/src/Render/D3D12Renderer.cpp"), "kHLSL12");
        check(CompileOne(k12, "VSMain", "vs_5_1", "d3d12_main." + tag + "51.vs", false), "d3d12 VSMain vs_5_1");
        check(CompileOne(k12, "PSMain", "ps_5_1", "d3d12_main." + tag + "51.ps", false), "d3d12 PSMain ps_5_1");
        check(CompileOne(k12, "VSDepth", "vs_5_1", "d3d12_depth." + tag + "51.vs", false), "d3d12 VSDepth vs_5_1");
        check(CompileOne(k12, "VSDepth", "vs_5_0", "d3d12_depth." + tag + ".vs", false), "d3d12 VSDepth vs_5_0");
    }
    std::printf("%d shaders, %d failed\n", n, failed);
    return failed;
}

std::vector<char> Slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

int Draw(const std::string& tag) {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0, got;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &dev, &got, &ctx))) {
        std::printf("no device\n");
        return 2;
    }
    D3D11_TEXTURE2D_DESC td = {8, 8, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ID3D11Texture2D *target = nullptr, *staging = nullptr;
    dev->CreateTexture2D(&td, nullptr, &target);
    ID3D11RenderTargetView* rtv = nullptr;
    dev->CreateRenderTargetView(target, nullptr, &rtv);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    dev->CreateTexture2D(&td, nullptr, &staging);

    // Six 64 KB constant buffers (b0-b5): every 16 floats an identity matrix plus small values, so matrices (the MVP,
    // the bones) keep the triangle on screen and the rest are ordinary numbers.
    // b1 (the bones, three float4 rows per bone) repeats a 3x4 identity instead.
    std::vector<float> k(16384), bones(16384);
    for (size_t i = 0; i < k.size(); ++i) {
        const float small = static_cast<float>(std::fmod(i * 0.37, 1.0) * 0.2);
        k[i] = (i % 16) % 5 == 0 ? 1.0f : small;
        bones[i] = (i % 12) % 5 == 0 ? 1.0f : small * 0.1f;
    }
    ID3D11Buffer* cbs[6] = {};
    D3D11_BUFFER_DESC bd = {65536, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    for (int c = 0; c < 6; ++c) {
        D3D11_SUBRESOURCE_DATA sd = {c == 1 ? bones.data() : k.data(), 0, 0};
        dev->CreateBuffer(&bd, &sd, &cbs[c]);
    }

    // A 4x4 texture in every slot t0-t15, a point sampler at s0, s2, s3 and a comparison sampler at s1.
    unsigned char texels[64];
    for (int i = 0; i < 64; ++i) texels[i] = static_cast<unsigned char>((i * 53 + 17) & 255);
    D3D11_TEXTURE2D_DESC xd = {4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA xs = {texels, 16, 0};
    ID3D11Texture2D* tex = nullptr;
    dev->CreateTexture2D(&xd, &xs, &tex);
    ID3D11ShaderResourceView* srv = nullptr;
    dev->CreateShaderResourceView(tex, nullptr, &srv);
    ID3D11ShaderResourceView* srvs[16];
    for (auto& s : srvs) s = srv;
    D3D11_SAMPLER_DESC smp = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP,
                              D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
    ID3D11SamplerState *point = nullptr, *cmp = nullptr;
    dev->CreateSamplerState(&smp, &point);
    smp.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
    smp.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    dev->CreateSamplerState(&smp, &cmp);
    ID3D11SamplerState* samplers[4] = {point, cmp, point, point};
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
    ID3D11RasterizerState* rs = nullptr;
    dev->CreateRasterizerState(&rd, &rs);

    for (const Pair& p : Pairs("")) {
        const std::vector<char> vsCode = Slurp(p.name + "." + tag + ".vs"), psCode = Slurp(p.name + "." + tag + ".ps");
        ID3D11VertexShader* vs = nullptr;
        ID3D11PixelShader* ps = nullptr;
        if (vsCode.empty() || psCode.empty()) continue;  // not compiled with this tag
        if (FAILED(dev->CreateVertexShader(vsCode.data(), vsCode.size(), nullptr, &vs)) ||
            FAILED(dev->CreatePixelShader(psCode.data(), psCode.size(), nullptr, &ps))) {
            std::printf("%s refused\n", p.name.c_str());
            continue;
        }
        // The input layout from the vertex shader's input signature: element n at float 4n of a 64-byte vertex.
        ID3D11ShaderReflection* refl = nullptr;
        std::vector<D3D11_INPUT_ELEMENT_DESC> els;
        std::vector<std::string> names;
        if (SUCCEEDED(D3DReflect(vsCode.data(), vsCode.size(), IID_ID3D11ShaderReflection, reinterpret_cast<void**>(&refl)))) {
            D3D11_SHADER_DESC d;
            refl->GetDesc(&d);
            names.reserve(d.InputParameters);
            for (UINT i = 0; i < d.InputParameters; ++i) {
                D3D11_SIGNATURE_PARAMETER_DESC s;
                refl->GetInputParameterDesc(i, &s);
                if (s.SystemValueType != D3D_NAME_UNDEFINED) continue;
                names.push_back(s.SemanticName);
                const DXGI_FORMAT f = s.ComponentType == D3D_REGISTER_COMPONENT_UINT32 ? DXGI_FORMAT_R32G32B32A32_UINT
                                      : s.ComponentType == D3D_REGISTER_COMPONENT_SINT32 ? DXGI_FORMAT_R32G32B32A32_SINT
                                                                                         : DXGI_FORMAT_R32G32B32A32_FLOAT;
                els.push_back({nullptr, s.SemanticIndex, f, 0, static_cast<UINT>(16 * els.size()), D3D11_INPUT_PER_VERTEX_DATA, 0});
            }
            refl->Release();
        }
        for (size_t i = 0; i < els.size(); ++i) els[i].SemanticName = names[i].c_str();
        ID3D11InputLayout* il = nullptr;
        ID3D11Buffer* vb = nullptr;
        if (!els.empty()) {
            if (FAILED(dev->CreateInputLayout(els.data(), static_cast<UINT>(els.size()), vsCode.data(), vsCode.size(), &il))) {
                std::printf("%s refused (input layout)\n", p.name.c_str());
                continue;
            }
            // Three vertices: element 0 is the position of a triangle covering the target; the others hold numbers
            // in 0..1 (whole numbers 0..3 for integer elements).
            float verts[3][16][4];
            const float pos[3][4] = {{-1, -1, 0.5f, 1}, {3, -1, 0.5f, 1}, {-1, 3, 0.5f, 1}};
            for (int vtx = 0; vtx < 3; ++vtx)
                for (int e = 0; e < 16; ++e)
                    for (int c = 0; c < 4; ++c) {
                        float val = static_cast<float>(std::fmod((vtx * 7 + e * 3 + c) * 0.29, 1.0));
                        if (e == 0) val = pos[vtx][c];
                        if (e < static_cast<int>(els.size()) && els[e].Format != DXGI_FORMAT_R32G32B32A32_FLOAT) {
                            const unsigned u = static_cast<unsigned>((vtx + e + c) % 4);
                            std::memcpy(&val, &u, 4);
                        }
                        verts[vtx][e][c] = val;
                    }
            D3D11_BUFFER_DESC vbd = {sizeof verts, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
            D3D11_SUBRESOURCE_DATA vsd = {verts, 0, 0};
            dev->CreateBuffer(&vbd, &vsd, &vb);
            UINT stride = 256, offset = 0;
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        }
        if (!p.cb0.empty()) {
            std::vector<float> c0(k);
            for (const auto& kv : p.cb0) c0[kv.first] = kv.second;
            ctx->UpdateSubresource(cbs[0], 0, nullptr, c0.data(), 0, 0);
        }
        ctx->IASetInputLayout(il);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 6, cbs);
        ctx->PSSetConstantBuffers(0, 6, cbs);
        ctx->VSSetShaderResources(0, 16, srvs);
        ctx->PSSetShaderResources(0, 16, srvs);
        ctx->PSSetSamplers(0, 4, samplers);
        ctx->VSSetSamplers(0, 4, samplers);
        ctx->RSSetState(rs);
        D3D11_VIEWPORT vp = {0, 0, 8, 8, 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        const float clear[4] = {0.9f, 0.1f, 0.9f, 0.5f};
        ctx->ClearRenderTargetView(rtv, clear);
        ctx->Draw(3, 0);
        ctx->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
            for (int y = 0; y < 8; ++y) {
                const float* row = reinterpret_cast<const float*>(static_cast<const char*>(m.pData) + y * m.RowPitch);
                std::printf("%s row %d:", p.name.c_str(), y);
                for (int i = 0; i < 32; ++i) std::printf(" %.6g", row[i]);
                std::printf("\n");
            }
            ctx->Unmap(staging, 0);
        }
        if (!p.cb0.empty()) ctx->UpdateSubresource(cbs[0], 0, nullptr, k.data(), 0, 0);
        if (il) il->Release();
        if (vb) vb->Release();
        vs->Release();
        ps->Release();
    }
    return 0;
}

int Disassemble(const std::string& path) {
    const std::vector<char> code = Slurp(path);
    ID3DBlob* text = nullptr;
    if (code.empty() || FAILED(D3DDisassemble(code.data(), code.size(), 0, nullptr, &text))) {
        std::printf("%s: D3DDisassemble failed\n", path.c_str());
        return 1;
    }
    std::fwrite(text->GetBufferPointer(), 1, text->GetBufferSize(), stdout);
    text->Release();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "compile" && argc > 3) return Compile(argv[2], argv[3]);
    if (mode == "draw" && argc > 2) return Draw(argv[2]);
    if (mode == "dis" && argc > 2) return Disassemble(argv[2]);
    std::printf("usage: engine.exe compile TAG ROOT | draw TAG | dis FILE\n");
    return 2;
}
