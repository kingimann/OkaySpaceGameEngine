#pragma once
// The RHI test scene and picture helpers, shared by tests/test_rhi.cpp (Software, headless),
// tests/test_rhi_gl.cpp (OpenGL vs Software under Xvfb) and tests/rhi_device_checks.hpp (Direct3D 11 and 12 on WARP vs Software,
// Windows).
// Each shader has GLSL, HLSL and C++ twins. The scene uses every round 1 feature:
// a clear, a non-indexed triangle with vertex colours, an indexed cube with perspective, depth
// test and back-face culling, a textured quad (nearest and linear samplers, repeat wrap), and an
// alpha-blended quad over everything. The post chain (rhi::PostChain) runs on a fixed frame and depth image
// (PostInputs / RunPost).
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/RHI/SurfaceShader.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Render/RHI/SpirvStage.hpp"
#include "okay/Graphics/Image.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Quat.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rhitest {
using namespace okay;

// SPIR-V twins (Vulkan): the colour fragment (varying 0 -> colour) and a vertex stage clip = uMVP * (aPos, 1) passing one varying on.
inline std::vector<std::uint32_t> ColorFragSpirv(const rhi::ShaderDesc& d) {
    rhi::SpirvStage f(spirv::ExecModel::Fragment, d);
    f.Out(0, f.In(0, 4));
    return f.Finish();
}
inline std::vector<std::uint32_t> MvpVertSpirv(const rhi::ShaderDesc& d, int varyingWidth) {
    rhi::SpirvStage v(spirv::ExecModel::Vertex, d);
    const spirv::Id p = v.Attr(0, 3);
    v.Out(0, v.Attr(1, varyingWidth));
    v.Position(v.MatTimesVec(v.U("uMVP"), v.Join({p, v.F(1.0f)})));
    return v.Finish();
}

// ---- A vertex-colour shader: aPos vec3, aColor (UNorm8x4); uMVP ----
inline void ColorVert(const float (*a)[4], const void* u, const void*, float clip[4], float* var) {
    const float* m = static_cast<const float*>(u);
    for (int r = 0; r < 4; ++r) clip[r] = m[r] * a[0][0] + m[4 + r] * a[0][1] + m[8 + r] * a[0][2] + m[12 + r];
    for (int k = 0; k < 4; ++k) var[k] = a[1][k];
}
inline bool ColorFrag(const float* v, const rhi::FragmentContext&, float out[4]) {
    for (int k = 0; k < 4; ++k) out[k] = v[k];
    return true;
}
inline rhi::ShaderDesc ColorShader() {
    rhi::ShaderDesc d;
    d.debugName = "test colour";
    d.attributes = {"aPos", "aColor"};
    d.uniforms = {rhi::UniformField{"uMVP", rhi::UniformType::Mat4, 0}};
    d.uniformBytes = 64;
    d.glslVertex =
        "#version 120\n"
        "attribute vec3 aPos; attribute vec4 aColor; uniform mat4 uMVP; varying vec4 vCol;\n"
        "void main(){ vCol = aColor; gl_Position = uMVP * vec4(aPos, 1.0); }\n";
    d.glslFragment = "#version 120\nvarying vec4 vCol;\nvoid main(){ gl_FragColor = vCol; }\n";
    d.hlslVertex =
        "cbuffer U : register(b0) { float4x4 uMVP; };\n"   // dup-allow: an RHI test shader; its HLSL lives with its GLSL and C++ twins (docs/rendering/rhi.md)
        "struct VOut { float4 pos : SV_Position; float4 col : TEXCOORD0; };\n"
        "VOut VSMain(float3 aPos : TEXCOORD0, float4 aColor : TEXCOORD1) {\n"
        "  VOut o; o.col = aColor; o.pos = rhiClip(mul(uMVP, float4(aPos, 1.0))); return o;\n"
        "}\n";
    d.hlslFragment = "float4 PSMain(float4 pos : SV_Position, float4 col : TEXCOORD0) : SV_Target { return col; }\n";
    d.cpuVertex = &ColorVert; d.cpuFragment = &ColorFrag; d.cpuVaryings = 4;
    d.spirvVertex = MvpVertSpirv(d, 4); d.spirvFragment = ColorFragSpirv(d);
    return d;
}

// ---- A textured shader: aPos vec3, aUV vec2; uMVP, uTint vec4; texture uTex ----
inline void TexVert(const float (*a)[4], const void* u, const void*, float clip[4], float* var) {
    const float* m = static_cast<const float*>(u);
    for (int r = 0; r < 4; ++r) clip[r] = m[r] * a[0][0] + m[4 + r] * a[0][1] + m[8 + r] * a[0][2] + m[12 + r];
    var[0] = a[1][0]; var[1] = a[1][1];
}
inline bool TexFrag(const float* v, const rhi::FragmentContext& ctx, float out[4]) {
    const float* tint = static_cast<const float*>(ctx.uniforms) + 16;
    float c[4]; ctx.Sample(0, v[0], v[1], c);
    for (int k = 0; k < 4; ++k) out[k] = c[k] * tint[k];
    return true;
}
inline rhi::ShaderDesc TexturedShader() {
    rhi::ShaderDesc d;
    d.debugName = "test textured";
    d.attributes = {"aPos", "aUV"};
    d.uniforms = {rhi::UniformField{"uMVP", rhi::UniformType::Mat4, 0}, rhi::UniformField{"uTint", rhi::UniformType::Vec4, 64}};
    d.uniformBytes = 80;
    d.textures = {"uTex"};
    d.glslVertex =
        "#version 120\n"
        "attribute vec3 aPos; attribute vec2 aUV; uniform mat4 uMVP; varying vec2 vUV;\n"
        "void main(){ vUV = aUV; gl_Position = uMVP * vec4(aPos, 1.0); }\n";
    d.glslFragment =
        "#version 120\nuniform sampler2D uTex; uniform vec4 uTint; varying vec2 vUV;\n"
        "void main(){ gl_FragColor = texture2D(uTex, vUV) * uTint; }\n";
    d.hlslVertex =
        "cbuffer U : register(b0) { float4x4 uMVP; float4 uTint; };\n"   // dup-allow: an RHI test shader; its HLSL lives with its GLSL and C++ twins (docs/rendering/rhi.md)
        "struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
        "VOut VSMain(float3 aPos : TEXCOORD0, float2 aUV : TEXCOORD1) {\n"
        "  VOut o; o.uv = aUV; o.pos = rhiClip(mul(uMVP, float4(aPos, 1.0))); return o;\n"
        "}\n";
    d.hlslFragment =
        "cbuffer U : register(b0) { float4x4 uMVP; float4 uTint; };\n"   // dup-allow: an RHI test shader; its HLSL lives with its GLSL and C++ twins (docs/rendering/rhi.md)
        "Texture2D uTex : register(t0); SamplerState uTexS : register(s0);\n"
        "float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return uTex.Sample(uTexS, uv) * uTint; }\n";
    d.cpuVertex = &TexVert; d.cpuFragment = &TexFrag; d.cpuVaryings = 2;
    d.spirvVertex = MvpVertSpirv(d, 2);
    rhi::SpirvStage f(spirv::ExecModel::Fragment, d);
    f.Out(0, f.Bin(spirv::OpFMul, f.Tex(0, f.In(0, 2)), f.U("uTint")));
    d.spirvFragment = f.Finish();
    return d;
}

struct ColorVertex { float p[3]; std::uint8_t c[4]; };
struct TexVertex { float p[3]; float uv[2]; };

/// The cube: 24 vertices (4 per face, one colour per face), 36 U16 indices, counter-clockwise from outside.
inline void BuildCube(std::vector<ColorVertex>& v, std::vector<std::uint16_t>& idx) {
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const std::uint8_t col[6][4] = {{230, 60, 50, 255}, {60, 200, 70, 255}, {70, 90, 230, 255},
                                    {230, 210, 60, 255}, {200, 70, 210, 255}, {60, 210, 220, 255}};
    for (int f = 0; f < 6; ++f) {
        const float* N = n[f];
        const bool yFace = std::fabs(N[1]) > 0.5f;
        const float up[3] = {0.0f, yFace ? 0.0f : 1.0f, yFace ? 1.0f : 0.0f};
        const float U[3] = {up[1] * N[2] - up[2] * N[1], up[2] * N[0] - up[0] * N[2], up[0] * N[1] - up[1] * N[0]};   // up x N
        const float s[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const std::uint16_t base = (std::uint16_t)v.size();
        for (int k = 0; k < 4; ++k) {
            ColorVertex cv;
            for (int a = 0; a < 3; ++a) cv.p[a] = N[a] + U[a] * s[k][0] + up[a] * s[k][1];
            for (int a = 0; a < 4; ++a) cv.c[a] = col[f][a];
            v.push_back(cv);
        }
        const std::uint16_t t[6] = {0, 1, 2, 0, 2, 3};
        for (std::uint16_t i : t) idx.push_back((std::uint16_t)(base + i));
    }
}

/// Draw the scene into a W x H RGBA8 target on `dev` and read it back (row 0 = bottom).
inline bool DrawTestScene(rhi::Device& dev, int W, int H, std::vector<std::uint8_t>& out, std::string* err = nullptr) {
    auto failWith = [&](const std::string& e) { if (err) *err = e + " (" + dev.LastError() + ")"; return false; };
    rhi::ShaderHandle cs = dev.CreateShader(ColorShader()), ts = dev.CreateShader(TexturedShader());
    if (!cs || !ts) return failWith("shader");
    rhi::PipelineDesc pd;
    pd.shader = cs;
    pd.layout.stride = sizeof(ColorVertex);
    pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
    rhi::PipelineHandle flat = dev.CreatePipeline(pd);
    pd.depth.test = true; pd.depth.write = true; pd.depth.compare = rhi::CompareOp::Less; pd.cull = rhi::CullMode::Back;
    rhi::PipelineHandle solid = dev.CreatePipeline(pd);
    pd.depth = rhi::DepthState{}; pd.cull = rhi::CullMode::None; pd.blend = rhi::BlendState::Alpha();
    rhi::PipelineHandle blended = dev.CreatePipeline(pd);
    rhi::PipelineDesc tp;
    tp.shader = ts;
    tp.layout.stride = sizeof(TexVertex);
    tp.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::Float2, 12}};
    rhi::PipelineHandle textured = dev.CreatePipeline(tp);
    if (!flat || !solid || !blended || !textured) return failWith("pipeline");

    const ColorVertex tri[3] = {{{-0.95f, -0.95f, 0}, {255, 40, 40, 255}}, {{0.2f, -0.9f, 0}, {40, 255, 40, 255}},
                                {{-0.6f, 0.3f, 0}, {40, 40, 255, 255}}};
    const ColorVertex glass[6] = {{{-0.3f, -0.5f, 0}, {255, 255, 255, 110}}, {{0.9f, -0.5f, 0}, {255, 255, 255, 110}},
                                  {{0.9f, 0.1f, 0}, {255, 200, 120, 160}}, {{-0.3f, -0.5f, 0}, {255, 255, 255, 110}},
                                  {{0.9f, 0.1f, 0}, {255, 200, 120, 160}}, {{-0.3f, 0.1f, 0}, {255, 200, 120, 160}}};
    const TexVertex quad[6] = {{{0.35f, 0.35f, 0}, {0, 0}}, {{0.95f, 0.35f, 0}, {2, 0}}, {{0.95f, 0.95f, 0}, {2, 2}},
                               {{0.35f, 0.35f, 0}, {0, 0}}, {{0.95f, 0.95f, 0}, {2, 2}}, {{0.35f, 0.95f, 0}, {0, 2}}};
    std::vector<ColorVertex> cube; std::vector<std::uint16_t> cubeIdx;
    BuildCube(cube, cubeIdx);
    rhi::BufferDesc bd;
    bd.size = sizeof(tri); bd.initialData = tri; rhi::BufferHandle triVb = dev.CreateBuffer(bd);
    bd.size = sizeof(glass); bd.initialData = glass; rhi::BufferHandle glassVb = dev.CreateBuffer(bd);
    bd.size = sizeof(quad); bd.initialData = quad; rhi::BufferHandle quadVb = dev.CreateBuffer(bd);
    bd.size = cube.size() * sizeof(ColorVertex); bd.initialData = cube.data(); rhi::BufferHandle cubeVb = dev.CreateBuffer(bd);
    bd.usage = rhi::BufferUsage::Index; bd.size = cubeIdx.size() * 2; bd.initialData = cubeIdx.data();
    rhi::BufferHandle cubeIb = dev.CreateBuffer(bd);
    // A 4x4 checker (two colours) for the textured quad, read with a nearest sampler in repeat mode.
    std::uint8_t checker[4 * 4 * 4];
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            const bool a = ((x + y) & 1) == 0;
            std::uint8_t* p = &checker[(y * 4 + x) * 4];
            p[0] = a ? 250 : 30; p[1] = a ? 240 : 60; p[2] = a ? 90 : 160; p[3] = 255;
        }
    rhi::TextureDesc td; td.width = 4; td.height = 4; td.initialData = checker;
    rhi::TextureHandle tex = dev.CreateTexture(td);
    rhi::SamplerDesc sd; sd.minFilter = sd.magFilter = rhi::Filter::Nearest; sd.wrapU = sd.wrapV = rhi::Wrap::Repeat;
    rhi::SamplerHandle nearest = dev.CreateSampler(sd);
    rhi::TextureDesc cd; cd.width = W; cd.height = H; cd.renderTarget = true;
    rhi::TextureHandle color = dev.CreateTexture(cd);
    cd.format = rhi::Format::Depth;
    rhi::TextureHandle depth = dev.CreateTexture(cd);
    if (!triVb || !glassVb || !quadVb || !cubeVb || !cubeIb || !tex || !nearest || !color || !depth) return failWith("resource");

    const Mat4 ident;
    const Vec3 eye{2.2f, 1.8f, 3.4f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / (float)H, 0.5f, 20.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    const Mat4 cubeMvp = vp * Mat4::Translate(Vec3{0.3f, 0.1f, 0}) * Mat4::Rotate(Quat::Euler(0, -35, 0));
    float texU[20]; for (int i = 0; i < 16; ++i) texU[i] = ident.m[i];
    texU[16] = 1.0f; texU[17] = 1.0f; texU[18] = 1.0f; texU[19] = 1.0f;

    rhi::CommandList cl;
    rhi::RenderPassDesc rp; rp.color = color; rp.depth = depth;
    rp.colorLoad = rhi::LoadOp::Clear; rp.depthLoad = rhi::LoadOp::Clear;
    rp.clearColor[0] = 0.08f; rp.clearColor[1] = 0.10f; rp.clearColor[2] = 0.18f; rp.clearColor[3] = 1.0f;
    cl.BeginRenderPass(rp);
    cl.SetPipeline(flat); cl.SetVertexBuffer(triVb); cl.SetUniforms(ident.m, 64); cl.Draw(3);
    cl.SetPipeline(solid); cl.SetVertexBuffer(cubeVb); cl.SetIndexBuffer(cubeIb, rhi::IndexType::U16);
    cl.SetUniforms(cubeMvp.m, 64); cl.DrawIndexed((std::uint32_t)cubeIdx.size());
    cl.SetPipeline(textured); cl.SetVertexBuffer(quadVb); cl.SetTexture(0, tex, nearest); cl.SetUniforms(texU, sizeof(texU)); cl.Draw(6);
    cl.SetPipeline(blended); cl.SetVertexBuffer(glassVb); cl.SetUniforms(ident.m, 64); cl.Draw(6);
    cl.EndRenderPass();
    const bool ok = dev.Submit(cl) && dev.ReadTexture(color, out);
    for (rhi::PipelineHandle p : {flat, solid, blended, textured}) dev.Destroy(p);
    dev.Destroy(cs); dev.Destroy(ts);
    for (rhi::BufferHandle b : {triVb, glassVb, quadVb, cubeVb, cubeIb}) dev.Destroy(b);
    dev.Destroy(tex); dev.Destroy(nearest); dev.Destroy(color); dev.Destroy(depth);
    return ok ? true : failWith("submit/read");
}

/// An OkayShader surface (RHI shader from rhi::ShaderFromSurface) on a full-screen quad, uv 0..1 across it, into a
/// W x H RGBA8 target, read back. Everything made is destroyed again.
inline bool DrawSurfaceQuad(rhi::Device& d, const rhi::ShaderDesc& sd, const std::vector<std::uint8_t>& uniforms, int W, int H,
                            std::vector<std::uint8_t>& out) {
    struct V { float p[3], n[3], uv[2], c[3]; };
    const V q[6] = {{{-1, -1, 0}, {0, 0, 1}, {0, 0}, {1, 1, 1}}, {{1, -1, 0}, {0, 0, 1}, {1, 0}, {1, 1, 1}}, {{1, 1, 0}, {0, 0, 1}, {1, 1}, {1, 1, 1}},
                    {{-1, -1, 0}, {0, 0, 1}, {0, 0}, {1, 1, 1}}, {{1, 1, 0}, {0, 0, 1}, {1, 1}, {1, 1, 1}}, {{-1, 1, 0}, {0, 0, 1}, {0, 1}, {1, 1, 1}}};
    rhi::ShaderHandle sh = d.CreateShader(sd);
    rhi::BufferDesc bd; bd.size = sizeof(q); bd.initialData = q;
    rhi::BufferHandle vb = d.CreateBuffer(bd);
    rhi::PipelineDesc pd; pd.shader = sh; pd.layout.stride = sizeof(V);
    pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::Float3, 12},
                            rhi::VertexAttribute{2, rhi::VertexFormat::Float2, 24}, rhi::VertexAttribute{3, rhi::VertexFormat::Float3, 32}};
    rhi::PipelineHandle p = d.CreatePipeline(pd);
    rhi::TextureDesc td; td.width = W; td.height = H; td.renderTarget = true;
    rhi::TextureHandle t = d.CreateTexture(td);
    rhi::CommandList cl; rhi::RenderPassDesc rp; rp.color = t; rp.colorLoad = rhi::LoadOp::Clear;
    cl.BeginRenderPass(rp); cl.SetPipeline(p); cl.SetVertexBuffer(vb);
    cl.SetUniforms(uniforms.data(), (std::uint32_t)uniforms.size()); cl.Draw(6); cl.EndRenderPass();
    const bool ok = sh && vb && p && t && d.Submit(cl) && d.ReadTexture(t, out);
    d.Destroy(p); d.Destroy(sh); d.Destroy(vb); d.Destroy(t);
    return ok;
}

// ---- Instancing: one quad, many copies; per instance an offset (xyz), a scale and a colour ----
struct InstanceData { float off[3]; float scale; std::uint8_t c[4]; };   // 20 bytes, stream 1 (per instance)
inline void InstVert(const float (*a)[4], const void*, const void*, float clip[4], float* var) {
    clip[0] = a[0][0] * a[1][3] + a[1][0]; clip[1] = a[0][1] * a[1][3] + a[1][1]; clip[2] = a[1][2]; clip[3] = 1.0f;
    for (int k = 0; k < 4; ++k) var[k] = a[2][k];
}
inline rhi::ShaderDesc InstancedShader() {
    rhi::ShaderDesc d;
    d.debugName = "test instanced";
    d.attributes = {"aPos", "aInst", "aColor"};
    d.glslVertex =
        "#version 120\n"
        "attribute vec3 aPos; attribute vec4 aInst; attribute vec4 aColor; varying vec4 vCol;\n"
        "void main(){ vCol = aColor; gl_Position = vec4(aPos.xy * aInst.w + aInst.xy, aInst.z, 1.0); }\n";
    d.glslFragment = "#version 120\nvarying vec4 vCol;\nvoid main(){ gl_FragColor = vCol; }\n";
    d.hlslVertex =
        "struct VOut { float4 pos : SV_Position; float4 col : TEXCOORD0; };\n"
        "VOut VSMain(float3 aPos : TEXCOORD0, float4 aInst : TEXCOORD1, float4 aColor : TEXCOORD2) {\n"
        "  VOut o; o.col = aColor; o.pos = rhiClip(float4(aPos.xy * aInst.w + aInst.xy, aInst.z, 1.0)); return o;\n"
        "}\n";
    d.hlslFragment = "float4 PSMain(float4 pos : SV_Position, float4 col : TEXCOORD0) : SV_Target { return col; }\n";
    d.cpuVertex = &InstVert; d.cpuFragment = &ColorFrag; d.cpuVaryings = 4;
    rhi::SpirvStage v(spirv::ExecModel::Vertex, d);
    const spirv::Id p = v.Attr(0, 3), inst = v.Attr(1, 4);
    v.Out(0, v.Attr(2, 4));
    const spirv::Id xy = v.Add(v.Mul(v.Swz(p, {0, 1}), v.X(inst, 3)), v.Swz(inst, {0, 1}));
    v.Position(v.Join({xy, v.X(inst, 2), v.F(1.0f)}));
    d.spirvVertex = v.Finish(); d.spirvFragment = ColorFragSpirv(d);
    return d;
}
inline std::vector<InstanceData> TestInstances(int n) {
    std::vector<InstanceData> v((std::size_t)n);
    for (int i = 0; i < n; ++i) {
        InstanceData& d = v[(std::size_t)i];
        d.off[0] = -0.7f + 1.4f * (float)i / (float)(n > 1 ? n - 1 : 1);
        d.off[1] = 0.45f * std::sin((float)i * 1.3f);
        d.off[2] = 0.6f - 1.1f * (float)((i * 5) % n) / (float)n;   // depths out of order: the depth test matters
        d.scale = 0.25f + 0.05f * (float)(i % 3);
        d.c[0] = (std::uint8_t)(60 + (i * 53) % 190); d.c[1] = (std::uint8_t)(40 + (i * 97) % 200);
        d.c[2] = (std::uint8_t)(90 + (i * 31) % 160); d.c[3] = (std::uint8_t)(120 + (i * 17) % 120);
    }
    return v;
}

/// `n` alpha-blended, depth-tested copies of one quad, drawn as ONE instanced draw (instanced) or as n separate draws
/// that move the per-instance stream's offset (the reference), indexed or not. W x H RGBA8, read back.
inline bool DrawInstancedScene(rhi::Device& dev, int W, int H, int n, bool instanced, bool indexed, std::vector<std::uint8_t>& out,
                               std::string* err = nullptr) {
    auto failWith = [&](const std::string& e) { if (err) *err = e + " (" + dev.LastError() + ")"; return false; };
    rhi::ShaderHandle sh = dev.CreateShader(InstancedShader());
    if (!sh) return failWith("shader");
    rhi::PipelineDesc pd; pd.shader = sh;
    pd.layout.streams = {rhi::VertexStream{12, rhi::InputRate::PerVertex}, rhi::VertexStream{sizeof(InstanceData), rhi::InputRate::PerInstance}};
    pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::Float4, 0, 1},
                            rhi::VertexAttribute{2, rhi::VertexFormat::UNorm8x4, 16, 1}};
    pd.blend = rhi::BlendState::Alpha();
    pd.depth.test = true; pd.depth.write = true; pd.depth.compare = rhi::CompareOp::LessEqual;
    rhi::PipelineHandle pipe = dev.CreatePipeline(pd);
    const float quad[18] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
    const float corners[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    const std::uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    const std::vector<InstanceData> inst = TestInstances(n);
    rhi::BufferDesc bd;
    bd.size = indexed ? sizeof(corners) : sizeof(quad); bd.initialData = indexed ? (const void*)corners : (const void*)quad;
    rhi::BufferHandle vb = dev.CreateBuffer(bd);
    bd.size = inst.size() * sizeof(InstanceData); bd.initialData = inst.data(); bd.dynamic = true;
    rhi::BufferHandle ivb = dev.CreateBuffer(bd);
    bd = rhi::BufferDesc{}; bd.usage = rhi::BufferUsage::Index; bd.size = sizeof(idx); bd.initialData = idx;
    rhi::BufferHandle ib = dev.CreateBuffer(bd);
    rhi::TextureDesc cd; cd.width = W; cd.height = H; cd.renderTarget = true;
    rhi::TextureHandle color = dev.CreateTexture(cd);
    cd.format = rhi::Format::Depth;
    rhi::TextureHandle depth = dev.CreateTexture(cd);
    if (!pipe || !vb || !ivb || !ib || !color || !depth) return failWith("resource");
    rhi::CommandList cl;
    rhi::RenderPassDesc rp; rp.color = color; rp.depth = depth; rp.colorLoad = rhi::LoadOp::Clear;
    rp.clearColor[0] = 0.1f; rp.clearColor[1] = 0.12f; rp.clearColor[2] = 0.2f; rp.clearColor[3] = 1.0f;
    cl.BeginRenderPass(rp);
    cl.SetPipeline(pipe);
    cl.SetVertexStream(0, vb);
    if (indexed) cl.SetIndexBuffer(ib, rhi::IndexType::U16);
    if (instanced) {
        cl.SetVertexStream(1, ivb);
        if (indexed) cl.DrawIndexedInstanced(6, (std::uint32_t)n); else cl.DrawInstanced(6, (std::uint32_t)n);
    } else {
        for (int i = 0; i < n; ++i) {
            cl.SetVertexStream(1, ivb, (std::uint32_t)(i * sizeof(InstanceData)));
            if (indexed) cl.DrawIndexed(6); else cl.Draw(6);
        }
    }
    cl.EndRenderPass();
    const bool ok = dev.Submit(cl) && dev.ReadTexture(color, out);
    dev.Destroy(pipe); dev.Destroy(sh);
    for (rhi::BufferHandle b : {vb, ivb, ib}) dev.Destroy(b);
    dev.Destroy(color); dev.Destroy(depth);
    return ok ? true : failWith("submit/read");
}

// ---- Particles: rhi::ParticlePass over a wall that hides some of them ----
struct ParticleScene {
    int W = 96, H = 64;
    Vec3 eye{0.0f, 0.0f, 4.0f};
    Mat4 vp;
    std::uint8_t bg[4] = {26, 31, 51, 255};
    std::uint8_t wall[4] = {120, 120, 120, 255};
    std::vector<rhi::ParticleInstance> puffs, sprites, glow;   // alpha soft puffs, alpha pictures, additive puffs
    ParticleScene() {
        vp = Mat4::Perspective(60.0f, (float)W / (float)H, 0.5f, 20.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto P = [](float x, float y, float z, float hs, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
            rhi::ParticleInstance q; q.pos[0] = x; q.pos[1] = y; q.pos[2] = z; q.halfSize = hs;
            q.color[0] = r; q.color[1] = g; q.color[2] = b; q.color[3] = a; return q;
        };
        // Near ones FIRST: the pass must sort them back to front itself.
        puffs.push_back(P(0.7f, 0.0f, 0.5f, 0.35f, 250, 230, 40, 128));    // yellow, in front of the green one, same screen centre
        puffs.push_back(P(-0.8f, 0.3f, 0.8f, 0.3f, 230, 40, 40, 255));    // red, in front of the wall
        puffs.push_back(P(-0.8f, -0.5f, -0.8f, 0.4f, 40, 60, 230, 255));  // blue, behind the wall: hidden
        puffs.push_back(P(0.9f, 0.0f, -0.5f, 0.45f, 40, 220, 80, 200));   // green
        rhi::ParticleInstance streak = P(0.6f, -0.75f, 0.0f, 0.12f, 220, 60, 220, 255);
        streak.stretch[0] = 2.5f;                                         // laid along +x, 3.5 half sizes long
        puffs.push_back(streak);
        rhi::ParticleInstance sp = P(1.15f, 0.75f, 0.0f, 0.3f, 255, 255, 255, 255);
        sp.rotation = 0.5f; sprites.push_back(sp);
        sp = P(0.35f, 0.8f, 0.2f, 0.2f, 255, 200, 160, 220);
        sp.uv[0] = 0.25f; sp.uv[1] = 0.25f; sp.uv[2] = 0.75f; sp.uv[3] = 0.75f; sprites.push_back(sp);
        glow.push_back(P(-0.3f, -0.9f, 1.0f, 0.3f, 200, 90, 20, 180));
        glow.push_back(P(-0.28f, -0.88f, 1.05f, 0.3f, 200, 90, 20, 180));
    }
    /// Screen pixel (row 0 = bottom) of a world point.
    void Project(const float* p, float& x, float& y) const {
        float c[4];
        for (int r = 0; r < 4; ++r) c[r] = vp.m[r] * p[0] + vp.m[4 + r] * p[1] + vp.m[8 + r] * p[2] + vp.m[12 + r];
        x = (c[0] / c[3] * 0.5f + 0.5f) * (float)W; y = (c[1] / c[3] * 0.5f + 0.5f) * (float)H;
    }
};

/// Draw the particle scene on `dev`: a wall (x < 0, z = 0) into colour and depth, then the pass with three batches
/// (soft puffs, pictures with a 4x4 checker, additive puffs). instanced = false: the pass's one-draw-per-particle path.
inline bool DrawParticleScene(rhi::Device& dev, const ParticleScene& sc, bool instanced, std::vector<std::uint8_t>& out,
                              std::string* err = nullptr, std::size_t* batches = nullptr) {
    auto failWith = [&](const std::string& e) { if (err) *err = e + " (" + dev.LastError() + ")"; return false; };
    rhi::ParticlePass pass;
    if (!pass.Init(dev)) return failWith("particle pass init");
    rhi::ShaderHandle cs = dev.CreateShader(ColorShader());
    rhi::PipelineDesc pd; pd.shader = cs;
    pd.layout.stride = sizeof(ColorVertex);
    pd.layout.attributes = {rhi::VertexAttribute{0, rhi::VertexFormat::Float3, 0}, rhi::VertexAttribute{1, rhi::VertexFormat::UNorm8x4, 12}};
    pd.depth.test = true; pd.depth.write = true; pd.depth.compare = rhi::CompareOp::Less;
    rhi::PipelineHandle wallPipe = dev.CreatePipeline(pd);
    const std::uint8_t* wc = sc.wall;
    const ColorVertex wall[6] = {{{-3, -3, 0}, {wc[0], wc[1], wc[2], wc[3]}}, {{0, -3, 0}, {wc[0], wc[1], wc[2], wc[3]}}, {{0, 3, 0}, {wc[0], wc[1], wc[2], wc[3]}},
                                 {{-3, -3, 0}, {wc[0], wc[1], wc[2], wc[3]}}, {{0, 3, 0}, {wc[0], wc[1], wc[2], wc[3]}}, {{-3, 3, 0}, {wc[0], wc[1], wc[2], wc[3]}}};
    rhi::BufferDesc bd; bd.size = sizeof(wall); bd.initialData = wall;
    rhi::BufferHandle wallVb = dev.CreateBuffer(bd);
    std::uint8_t checker[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        const bool a = ((i % 4) + (i / 4)) % 2 == 0;
        checker[i * 4 + 0] = a ? 255 : 40; checker[i * 4 + 1] = a ? 240 : 90; checker[i * 4 + 2] = a ? 200 : 255; checker[i * 4 + 3] = a ? 255 : 160;
    }
    rhi::TextureDesc td; td.width = 4; td.height = 4; td.initialData = checker;
    rhi::TextureHandle pic = dev.CreateTexture(td);
    rhi::TextureDesc cd; cd.width = sc.W; cd.height = sc.H; cd.renderTarget = true;
    rhi::TextureHandle color = dev.CreateTexture(cd);
    cd.format = rhi::Format::Depth;
    rhi::TextureHandle depth = dev.CreateTexture(cd);
    bool ok = cs && wallPipe && wallVb && pic && color && depth;
    if (ok) {
        rhi::CommandList cl;
        rhi::RenderPassDesc rp; rp.color = color; rp.depth = depth; rp.colorLoad = rhi::LoadOp::Clear;
        for (int k = 0; k < 4; ++k) rp.clearColor[k] = sc.bg[k] / 255.0f;
        cl.BeginRenderPass(rp); cl.SetPipeline(wallPipe); cl.SetVertexBuffer(wallVb); cl.SetUniforms(sc.vp.m, 64); cl.Draw(6);
        cl.EndRenderPass();
        ok = dev.Submit(cl);
        pass.SetInstanced(instanced);
        pass.Begin(rhi::ParticleView::FromCamera(sc.vp, sc.eye));
        pass.AddBatch(sc.puffs.data(), sc.puffs.size(), rhi::TextureHandle{}, rhi::ParticleBlend::Alpha);
        pass.AddBatch(sc.sprites.data(), sc.sprites.size(), pic, rhi::ParticleBlend::Alpha);
        pass.AddBatch(sc.glow.data(), sc.glow.size(), rhi::TextureHandle{}, rhi::ParticleBlend::Additive);
        if (batches) *batches = pass.Batches();
        ok = ok && pass.Draw(color, depth) && dev.ReadTexture(color, out);
    }
    pass.Shutdown();
    dev.Destroy(wallPipe); dev.Destroy(cs); dev.Destroy(wallVb); dev.Destroy(pic); dev.Destroy(color); dev.Destroy(depth);
    return ok ? true : failWith("particle scene");
}

/// A 5 x 3 render-target texture made with data reads back byte for byte (and leaves no resource behind). `settle`, when
/// given, runs before the leak check (a device with frames in flight ends its frames there, so destroyed resources go).
inline bool UploadReadsBack(rhi::Device& dev, void (*settle)(rhi::Device&) = nullptr) {
    std::uint8_t px[5 * 3 * 4];
    for (int i = 0; i < 60; ++i) px[i] = (std::uint8_t)(i * 4 + 1);
    rhi::TextureDesc td; td.width = 5; td.height = 3; td.renderTarget = true; td.initialData = px;
    rhi::TextureHandle t = dev.CreateTexture(td);
    std::vector<std::uint8_t> back;
    const bool ok = t && dev.ReadTexture(t, back) && back.size() == 60 && std::memcmp(back.data(), px, 60) == 0;
    dev.Destroy(t);
    if (settle) settle(dev);
    return ok && dev.LiveResources() == 0;
}

// ---- Picture helpers ----
struct Diff { int maxDiff = 0; double mean = 0; int over = 0; };
/// Per-channel comparison of two RGBA8 pictures; `over` counts pixels with any channel off by more than `thr`.
inline Diff Compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int thr) {
    Diff d;
    if (a.size() != b.size() || a.empty()) { d.maxDiff = 255; d.over = 1 << 30; return d; }
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); i += 4) {
        int px = 0;
        for (int k = 0; k < 4; ++k) {
            const int e = std::abs((int)a[i + k] - (int)b[i + k]);
            px = e > px ? e : px; sum += e;
        }
        d.maxDiff = px > d.maxDiff ? px : d.maxDiff;
        if (px > thr) ++d.over;
    }
    d.mean = sum / (double)a.size();
    return d;
}
/// Compare two RGBA8 pictures as they are SEEN over a background: colour times coverage (alpha) and the coverage. The
/// post chain writes "colour at coverage": a pixel the frame barely covers (alpha a few / 255) keeps a colour divided by
/// that tiny alpha, where 8-bit rounding of the premultiplied copies is magnified up to the whole range, but it adds only
/// colour x alpha to the picture.
inline Diff ComparePremultiplied(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int thr) {
    std::vector<std::uint8_t> pa(a), pb(b);
    for (std::vector<std::uint8_t>* v : {&pa, &pb})
        for (std::size_t i = 0; i + 3 < v->size(); i += 4)
            for (int k = 0; k < 3; ++k) (*v)[i + k] = (std::uint8_t)(((int)(*v)[i + k] * (int)(*v)[i + 3] + 127) / 255);
    return Compare(pa, pb, thr);
}
/// Save an RHI read-back (row 0 = bottom) as an upright PNG.
inline bool SaveUpright(const std::string& path, const std::vector<std::uint8_t>& px, int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int k = 0; k < 4; ++k) img.Data()[((std::size_t)y * w + x) * 4 + k] = px[((std::size_t)(h - 1 - y) * w + x) * 4 + k];
    return img.SavePNG(path);
}
/// Load an upright PNG back into RHI row order (row 0 = bottom).
inline bool LoadUpright(const std::string& path, std::vector<std::uint8_t>& px, int& w, int& h) {
    Image img;
    if (!img.Load(path)) return false;
    w = img.Width(); h = img.Height();
    px.assign((std::size_t)w * h * 4, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int k = 0; k < 4; ++k) px[((std::size_t)(h - 1 - y) * w + x) * 4 + k] = img.Data()[((std::size_t)y * w + x) * 4 + k];
    return true;
}


// ---- The post chain (rhi::PostChain) on fixed inputs ----
/// A deterministic frame for the post chain, W x H, rows bottom first, 4 floats per pixel: an empty background
/// (alpha 0, where a host paints its sky) on the left third, a lit wall with a colour gradient and a diagonal
/// silhouette (sharp edges for edge smoothing), a bright patch (3.0 when hdr, else 1.0) that blooms, and a
/// part-covered fringe. `depth` is the matching linear depth / far at half size, packed like the OpenGL renderer's
/// pre-pass (r = the high byte, g = the low byte: value = r + g / 255): nothing drawn = 1.0, the wall a ramp from
/// near (3 world units) to far (33) with small steps in blocks (0.6 units), so ambient occlusion and the depth of
/// field have edges and slopes to find.
inline void PostInputs(int W, int H, bool hdr, std::vector<float>& frame, std::vector<std::uint8_t>& depth, int& dw, int& dh) {
    frame.assign((std::size_t)W * H * 4, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float* p = &frame[((std::size_t)y * W + x) * 4];
            const float u = ((float)x + 0.5f) / (float)W, v = ((float)y + 0.5f) / (float)H;
            if (u < 0.33f && v > 0.25f) continue;                          // empty: alpha 0
            const bool diag = (float)x - 1.3f * (float)y > (float)W * 0.55f;   // a darker wedge with a slanted edge
            p[0] = 0.15f + 0.6f * u; p[1] = 0.25f + 0.5f * v; p[2] = diag ? 0.1f : 0.55f; p[3] = 1.0f;
            if (u > 0.6f && u < 0.75f && v > 0.55f && v < 0.8f) { const float b = hdr ? 3.0f : 1.0f; p[0] = b; p[1] = b * 0.9f; p[2] = b * 0.6f; }
            if (u >= 0.33f && u < 0.36f && v > 0.25f) p[3] = 0.5f;            // a part-covered fringe
        }
    dw = W / 2 > 0 ? W / 2 : 1; dh = H / 2 > 0 ? H / 2 : 1;
    depth.assign((std::size_t)dw * dh * 4, 0);
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const float u = ((float)x + 0.5f) / (float)dw, v = ((float)y + 0.5f) / (float)dh;
            float d = 1.0f;
            if (!(u < 0.33f && v > 0.25f)) d = 0.02f + 0.2f * u + 0.004f * (float)(((x / 6) + (y / 5)) % 4);
            const float s = d * 255.0f;
            const float hi = std::floor(s);
            std::uint8_t* q = &depth[((std::size_t)y * dw + x) * 4];
            q[0] = (std::uint8_t)(hi > 255.0f ? 255.0f : hi);
            q[1] = (std::uint8_t)std::floor((s - hi) * 255.0f + 0.5f > 255.0f ? 255.0f : (s - hi) * 255.0f + 0.5f);
            q[2] = 0; q[3] = 255;
        }
}

/// A w x h RGBA8 picture of one colour (rows bottom first), alpha 255.
inline std::vector<std::uint8_t> FlatRgba8(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    std::vector<std::uint8_t> px((std::size_t)w * h * 4);
    for (std::size_t i = 0; i < px.size(); i += 4) { px[i] = r; px[i + 1] = g; px[i + 2] = b; px[i + 3] = 255; }
    return px;
}

/// Run the chain once on `dev` over PostInputs and read the RGBA8 output (rows bottom first). Every resource made here
/// is destroyed before it returns.
inline bool RunPost(rhi::Device& dev, int W, int H, bool hdr, const rhi::PostChainSettings& s, std::vector<std::uint8_t>& out,
                    std::string* err = nullptr) {
    std::vector<float> f; std::vector<std::uint8_t> d; int dw = 0, dh = 0;
    PostInputs(W, H, hdr, f, d, dw, dh);
    std::vector<std::uint8_t> f8;
    if (!hdr) {
        f8.resize(f.size());
        for (std::size_t i = 0; i < f.size(); ++i) { const float c = f[i] < 0 ? 0.0f : (f[i] > 1 ? 1.0f : f[i]); f8[i] = (std::uint8_t)(c * 255.0f + 0.5f); }
    }
    rhi::TextureDesc fd; fd.width = W; fd.height = H; fd.renderTarget = true;
    fd.format = hdr ? rhi::Format::RGBA16F : rhi::Format::RGBA8; fd.initialData = hdr ? (const void*)f.data() : (const void*)f8.data();
    fd.debugName = "post test frame";
    rhi::TextureDesc dd; dd.width = dw; dd.height = dh; dd.initialData = d.data(); dd.debugName = "post test depth";
    rhi::TextureDesc od; od.width = W; od.height = H; od.renderTarget = true; od.debugName = "post test out";
    rhi::PostFrame pf;
    pf.frame = dev.CreateTexture(fd); pf.w = W; pf.h = H; pf.hdr = hdr;
    pf.depth = dev.CreateTexture(dd); pf.dw = dw; pf.dh = dh;
    pf.out = dev.CreateTexture(od);
    bool ok = pf.frame && pf.depth && pf.out;
    {
        rhi::PostChain chain;
        ok = ok && chain.Init(dev);
        if (!ok && err && err->empty()) *err = chain.Error().empty() ? dev.LastError() : chain.Error();
        ok = ok && chain.Apply(pf, s) && dev.ReadTexture(pf.out, out);
        if (!ok && err && err->empty()) *err = dev.LastError();
    }
    dev.Destroy(pf.frame); dev.Destroy(pf.depth); dev.Destroy(pf.out);
    return ok;
}

/// The settings the post tests run, one per effect and all of them together (name, settings, hdr frame).
struct PostCase { const char* name; rhi::PostChainSettings s; bool hdr; };
inline std::vector<PostCase> PostCases() {
    std::vector<PostCase> c;
    rhi::PostChainSettings base;   // everything off: the uber pass alone (clamp, display range)
    c.push_back({"plain", base, false});
    { rhi::PostChainSettings s; s.exposure = 1.3f; s.linearIn = true; s.tonemap = 1; c.push_back({"aces", s, true}); }
    { rhi::PostChainSettings s; s.linearIn = true; s.tonemap = 2; s.grade = true; s.temperature = 0.4f; s.tint = -0.3f;
      s.saturation = 1.3f; s.contrast = 1.2f; s.lift[0] = 0.05f; s.lift[2] = 0.08f; s.gamma[1] = 0.3f; s.gain[0] = -0.1f; s.gain[2] = 0.2f;
      s.vignette = 0.8f; s.vignetteSmooth = 0.6f; c.push_back({"filmic_grade_vignette", s, true}); }
    { rhi::PostChainSettings s; s.linearIn = true; s.tonemap = 0; s.bloom = true; s.bloomThreshold = 0.8f; s.bloomIntensity = 0.9f;
      s.bloomRadius = 1.2f; s.bloomSoftness = 0.5f; c.push_back({"bloom", s, true}); }
    { rhi::PostChainSettings s; s.bloom = true; s.bloomThreshold = 0.6f; s.bloomIntensity = 0.7f; c.push_back({"bloom_ldr", s, false}); }
    { rhi::PostChainSettings s; s.ao = true; s.aoRadius = 1.0f; s.aoStrength = 0.9f; s.aoPower = 1.5f; c.push_back({"ambient_occlusion", s, false}); }
    { rhi::PostChainSettings s; s.dof = true; s.dofFocus = 12.0f; s.dofRange = 6.0f; c.push_back({"depth_of_field", s, false}); }
    { rhi::PostChainSettings s; s.edgeSmooth = true; c.push_back({"edge_smoothing", s, false}); }
    { rhi::PostChainSettings s; s.ao = true; s.aoRadius = 0.8f; s.bloom = true; s.bloomThreshold = 0.7f; s.exposure = 1.1f; s.linearIn = true;
      s.tonemap = 2; s.grade = true; s.saturation = 1.1f; s.vignette = 0.5f; s.dof = true; s.dofFocus = 10.0f; s.dofRange = 6.0f;
      s.edgeSmooth = true; c.push_back({"all", s, true}); }
    return c;
}

} // namespace rhitest
