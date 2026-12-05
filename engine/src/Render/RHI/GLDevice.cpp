// RHI OpenGL backend. It uses the OpenGL renderer's loaded entry points (gl_render::g, filled by GLRenderer::LoadGL
// through the one OpenGL loader, okay/Render/GLFunctions.hpp), so there is one GL loader in the engine.
//
// Mapping (OpenGL 2.1 with framebuffer objects; the hosts make a 3.2 compatibility context):
//   Buffer -> buffer object; Texture -> 2D texture (sampler state is applied to the texture
//   when it is bound, GL 2.1 has no sampler objects); Shader -> program, GLSL 1.20, attribute
//   locations bound by name, the uniform block set field by field with glUniform*;
//   Pipeline -> the state applied on SetPipeline; render pass -> a framebuffer object per
//   (colour, depth) pair, cached; a swap chain's back buffer -> framebuffer 0.
// Submit leaves GL as it found the parts the OpenGL renderer relies on: no program, framebuffer
// 0, blending, depth test and culling off, masks on, texture unit 0 active with nothing bound
// on the units it used, and the vertex array object that was bound before. The clear colour is
// not restored. GL errors are left for the caller to read (GLRenderer checks once per frame).
// Written by us from the OpenGL 2.1 and 3.3 specifications.
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Debug/RenderStats.hpp"   // ShaderBuildScope: shader build count and time (tools/render_bench)
#include "okay/Core/Log.hpp"

#include "../GLRendererInternal.hpp"
#include "BackendTables.hpp"

#include <cstring>
#include <map>
#include <unordered_map>
#include <utility>

#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif

namespace okay {
namespace rhi {

namespace {
using gl_render::g;

struct GLBuf {
    GLuint id = 0; GLenum target = GL_ARRAY_BUFFER; std::size_t size = 0;
    std::vector<std::uint8_t> shadow;   // a CPU copy, kept only without instancing (the per-instance loop reads it)
};
struct GLTex {
    GLuint id = 0; int w = 0, h = 0; Format fmt = Format::RGBA8;
    bool rt = false, sampled = true, owned = true;
    std::uint32_t swapChain = 0;   // back buffer of this swap chain: framebuffer 0
    GLuint extFbo = 0;             // WrapGLFramebuffer: a framebuffer made by other code (colour and depth records)
    std::uint32_t extDepth = 0;    // on the colour record: its depth record (0: the framebuffer has no depth)
    SamplerDesc applied; bool appliedValid = false;
};
struct GLShader { GLuint prog = 0; std::vector<UniformField> fields; std::vector<GLint> loc; };
struct GLPipe { PipelineDesc desc; };

void FormatOf(Format f, GLint& internal, GLenum& format, GLenum& type) {
    switch (f) {
        case Format::RGBA8: internal = GL_RGBA8; format = GL_RGBA; type = GL_UNSIGNED_BYTE; return;
        case Format::RGBA16F: internal = GL_RGBA16F; format = GL_RGBA; type = GL_FLOAT; return;
        case Format::RGBA32F: internal = GL_RGBA32F; format = GL_RGBA; type = GL_FLOAT; return;
        case Format::Depth: internal = GL_DEPTH_COMPONENT24; format = GL_DEPTH_COMPONENT; type = GL_FLOAT; return;
    }
}

GLenum BlendGL(BlendFactor f) {
    switch (f) {
        case BlendFactor::Zero: return GL_ZERO;
        case BlendFactor::One: return GL_ONE;
        case BlendFactor::SrcColor: return GL_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return GL_ONE_MINUS_SRC_COLOR;
        case BlendFactor::DstColor: return GL_DST_COLOR;
        case BlendFactor::OneMinusDstColor: return GL_ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlpha: return GL_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha: return GL_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return GL_ONE_MINUS_DST_ALPHA;
    }
    return GL_ONE;
}

GLenum CompareGL(CompareOp c) {
    switch (c) {
        case CompareOp::Never: return GL_NEVER;
        case CompareOp::Less: return GL_LESS;
        case CompareOp::Equal: return GL_EQUAL;
        case CompareOp::LessEqual: return GL_LEQUAL;
        case CompareOp::Greater: return GL_GREATER;
        case CompareOp::NotEqual: return GL_NOTEQUAL;
        case CompareOp::GreaterEqual: return GL_GEQUAL;
        case CompareOp::Always: return GL_ALWAYS;
    }
    return GL_LEQUAL;
}

class GLDevice final : public Device {
public:
    explicit GLDevice(const GLDeviceOptions& opt) : m_opt(opt) {
        m_caps = QueryOpenGLCaps();
        if (opt.noInstancing) m_caps.instancing = false;
        if (g.GenVertexArrays && g.BindVertexArray) g.GenVertexArrays(1, &m_vao);
    }
    ~GLDevice() override {
        if (m_abandoned) return;
        ReleaseAllDeferred();
        std::vector<std::pair<Kind, std::uint32_t>> all;
        for (auto& kv : m_pipes) all.push_back({Kind::Pipeline, kv.first});
        for (auto& kv : m_shaders) all.push_back({Kind::Shader, kv.first});
        for (auto& kv : m_buffers) all.push_back({Kind::Buffer, kv.first});
        for (auto& kv : m_swap) all.push_back({Kind::SwapChain, kv.first});
        for (auto& kv : m_textures) all.push_back({Kind::Texture, kv.first});
        for (auto& p : all) Release(p.first, p.second);
        for (auto& kv : m_fbos) g.DeleteFramebuffers(1, &kv.second);
        if (m_vao && g.DeleteVertexArrays) g.DeleteVertexArrays(1, &m_vao);
    }
    void Abandon() { m_abandoned = true; }

    const Caps& GetCaps() const override { return m_caps; }

    BufferHandle CreateBuffer(const BufferDesc& d) override {
        if (d.size == 0) { SetError("CreateBuffer: size 0"); return {}; }
        GLBuf b; b.size = d.size; b.target = d.usage == BufferUsage::Index ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
        g.GenBuffers(1, &b.id);
        if (!b.id) { SetError("CreateBuffer: glGenBuffers failed"); return {}; }
        // Index buffers are filled through GL_ARRAY_BUFFER too, so the element binding of whatever
        // vertex array object is bound is never touched outside Submit.
        g.BindBuffer(GL_ARRAY_BUFFER, b.id);
        g.BufferData(GL_ARRAY_BUFFER, (GLsizeiptrOK)d.size, d.initialData, d.dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
        g.BindBuffer(GL_ARRAY_BUFFER, 0);
        if (!m_caps.instancing && d.usage == BufferUsage::Vertex) {
            b.shadow.assign(d.size, 0);
            if (d.initialData) std::memcpy(b.shadow.data(), d.initialData, d.size);
        }
        BufferHandle h{NextId()}; m_buffers[h.id] = std::move(b); return h;
    }
    TextureHandle CreateTexture(const TextureDesc& d) override {
        if (d.width <= 0 || d.height <= 0 || d.width > m_caps.maxTextureSize || d.height > m_caps.maxTextureSize) {
            SetError("CreateTexture: bad size"); return {};
        }
        if (d.renderTarget && (d.format == Format::RGBA16F || d.format == Format::RGBA32F) && !m_caps.floatRenderTargets) {
            SetError("CreateTexture: float render targets need OpenGL 3"); return {};
        }
        GLTex t; t.w = d.width; t.h = d.height; t.fmt = d.format; t.rt = d.renderTarget; t.sampled = d.sampled;
        GLint internal; GLenum format, type; FormatOf(d.format, internal, format, type);
        g.GenTextures(1, &t.id);
        if (!t.id) { SetError("CreateTexture: glGenTextures failed"); return {}; }
        g.ActiveTexture(GL_TEXTURE0);
        g.BindTexture(GL_TEXTURE_2D, t.id);
        g.TexImage2D(GL_TEXTURE_2D, 0, internal, d.width, d.height, 0, format, type, d.initialData);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);   // no mip levels: a mipmap filter would make it incomplete
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        g.BindTexture(GL_TEXTURE_2D, 0);
        TextureHandle h{NextId()}; m_textures[h.id] = t; return h;
    }
    TextureHandle Wrap(GLuint id, const TextureDesc& d) {
        if (!id || d.width <= 0 || d.height <= 0) { SetError("WrapGLTexture: bad texture"); return {}; }
        GLTex t; t.id = id; t.w = d.width; t.h = d.height; t.fmt = d.format; t.rt = d.renderTarget; t.sampled = d.sampled; t.owned = false;
        TextureHandle h{NextId()}; m_textures[h.id] = t; return h;
    }
    bool WrapFramebuffer(GLuint fbo, int w, int h, bool hasDepth, TextureHandle& color, TextureHandle& depth) {
        color = {}; depth = {};
        if (!fbo || w <= 0 || h <= 0) { SetError("WrapGLFramebuffer: bad framebuffer"); return false; }
        GLTex c; c.w = w; c.h = h; c.rt = true; c.sampled = false; c.owned = false; c.extFbo = fbo;
        if (hasDepth) {
            GLTex d = c; d.fmt = Format::Depth; d.rt = false;
            depth = TextureHandle{NextId()};
            m_textures[depth.id] = d;
            c.extDepth = depth.id;
        }
        color = TextureHandle{NextId()};
        m_textures[color.id] = c;
        return true;
    }
    SamplerHandle CreateSampler(const SamplerDesc& d) override { SamplerHandle h{NextId()}; m_samplers[h.id] = d; return h; }
    ShaderHandle CreateShader(const ShaderDesc& d) override;
    PipelineHandle CreatePipeline(const PipelineDesc& d) override {
        if (!CheckPipeline(d, m_shaders.count(d.shader.id) != 0)) return {};
        PipelineHandle h{NextId()}; m_pipes[h.id] = GLPipe{d}; return h;
    }
    SwapChainHandle CreateSwapChain(int width, int height) override {
        if (width <= 0 || height <= 0) { SetError("CreateSwapChain: bad size"); return {}; }
        SwapChainHandle s{NextId()};
        GLTex t; t.id = 0; t.w = width; t.h = height; t.rt = true; t.sampled = false; t.owned = false; t.swapChain = s.id;
        TextureHandle th{NextId()};
        m_textures[th.id] = t;
        m_swap[s.id] = th.id;
        return s;
    }

    bool UpdateBuffer(BufferHandle h, std::size_t offset, const void* data, std::size_t bytes) override {
        auto it = m_buffers.find(h.id);
        if (it == m_buffers.end() || offset + bytes > it->second.size) { SetError("UpdateBuffer: bad buffer or range"); return false; }
        if (!it->second.shadow.empty() && bytes) std::memcpy(it->second.shadow.data() + offset, data, bytes);
        g.BindBuffer(GL_ARRAY_BUFFER, it->second.id);
        // The whole buffer: glBufferData gives it new storage ("orphaning", GL 3.3 section 2.9.2), so a draw still
        // reading last frame's contents never makes this upload wait. A part: glBufferSubData.
        if (offset == 0 && bytes == it->second.size) g.BufferData(GL_ARRAY_BUFFER, (GLsizeiptrOK)bytes, data, GL_DYNAMIC_DRAW);
        else if (g.BufferSubData) g.BufferSubData(GL_ARRAY_BUFFER, (GLsizeiptrOK)offset, (GLsizeiptrOK)bytes, data);
        else if (offset == 0 && bytes == it->second.size) g.BufferData(GL_ARRAY_BUFFER, (GLsizeiptrOK)bytes, data, GL_DYNAMIC_DRAW);
        else { g.BindBuffer(GL_ARRAY_BUFFER, 0); SetError("UpdateBuffer: glBufferSubData missing"); return false; }
        g.BindBuffer(GL_ARRAY_BUFFER, 0);
        CountUpload(bytes);
        return true;
    }
    bool UpdateBufferDiscard(BufferHandle h, const void* data, std::size_t bytes) override {
        GLBuf* bp = table::DiscardTarget(m_buffers, h.id, bytes, data);
        if (!bp) { SetError("UpdateBufferDiscard: bad buffer or size"); return false; }
        GLBuf& b = *bp;
        if (!b.shadow.empty() && bytes) std::memcpy(b.shadow.data(), data, bytes);
        g.BindBuffer(GL_ARRAY_BUFFER, b.id);
        if (bytes == b.size || !g.BufferSubData) {
            g.BufferData(GL_ARRAY_BUFFER, (GLsizeiptrOK)b.size, bytes == b.size ? data : nullptr, GL_DYNAMIC_DRAW);
            if (bytes != b.size && bytes) { g.BindBuffer(GL_ARRAY_BUFFER, 0); SetError("UpdateBufferDiscard: glBufferSubData missing"); return false; }
        } else {
            g.BufferData(GL_ARRAY_BUFFER, (GLsizeiptrOK)b.size, nullptr, GL_DYNAMIC_DRAW);   // new storage (orphan)
            if (bytes) g.BufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptrOK)bytes, data);
        }
        g.BindBuffer(GL_ARRAY_BUFFER, 0);
        CountUpload(bytes);
        return true;
    }
    bool UpdateTexture(TextureHandle h, const void* pixels) override {
        auto it = m_textures.find(h.id);
        if (it == m_textures.end() || !it->second.id || !pixels) { SetError("UpdateTexture: bad texture"); return false; }
        const GLTex& t = it->second;
        GLint internal; GLenum format, type; FormatOf(t.fmt, internal, format, type);
        g.ActiveTexture(GL_TEXTURE0);
        g.BindTexture(GL_TEXTURE_2D, t.id);
        g.TexImage2D(GL_TEXTURE_2D, 0, internal, t.w, t.h, 0, format, type, pixels);
        g.BindTexture(GL_TEXTURE_2D, 0);
        CountUpload((std::size_t)t.w * t.h * BytesPerPixel(t.fmt));
        return true;
    }
    bool ReadTexture(TextureHandle h, std::vector<std::uint8_t>& out) override {
        auto it = m_textures.find(h.id);
        if (it == m_textures.end() || IsDepth(it->second.fmt)) { SetError("ReadTexture: bad texture (depth cannot be read back on OpenGL)"); return false; }
        if (it->second.extFbo) { SetError("ReadTexture: a wrapped framebuffer cannot be read back"); return false; }
        const GLTex& t = it->second;
        GLuint fbo = 0;
        if (!t.swapChain && !Framebuffer(h.id, 0, fbo)) return false;
        g.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        const bool fl = t.fmt != Format::RGBA8;
        out.assign((std::size_t)t.w * t.h * (fl ? 16 : 4), 0);
        g.ReadPixels(0, 0, t.w, t.h, GL_RGBA, fl ? GL_FLOAT : GL_UNSIGNED_BYTE, out.data());
        CountReadback(out.size());
        g.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return true;
    }
    bool TextureSize(TextureHandle h, int& w, int& hh) const override { return table::TextureSize(m_textures, h.id, w, hh); }
    TextureHandle BackBuffer(SwapChainHandle s) override { return table::BackBuffer(m_swap, s.id); }
    bool ResizeSwapChain(SwapChainHandle s, int width, int height) override {
        auto it = m_swap.find(s.id);
        if (it == m_swap.end() || width <= 0 || height <= 0) return false;
        GLTex& t = m_textures[it->second]; t.w = width; t.h = height;
        return true;
    }
    bool Present(SwapChainHandle s) override {
        if (!m_swap.count(s.id)) return false;
        if (m_opt.swapBuffers) m_opt.swapBuffers();
        return true;
    }
    std::size_t LiveResources() const override {
        return table::Count(m_buffers, m_textures, m_samplers, m_shaders, m_pipes, m_swap);
    }
    bool Submit(const CommandList& list) override;

protected:
    void Release(Kind k, std::uint32_t id) override {
        if (m_abandoned) {   // the context is gone (AbandonGLDevice): forget the record, make no GL call
            switch (k) {
                case Kind::Buffer: m_buffers.erase(id); break;
                case Kind::Texture: { auto it = m_textures.find(id); if (it != m_textures.end() && !it->second.swapChain) m_textures.erase(it); break; }
                case Kind::Sampler: m_samplers.erase(id); break;
                case Kind::Shader: m_shaders.erase(id); break;
                case Kind::Pipeline: m_pipes.erase(id); break;
                case Kind::SwapChain: { auto it = m_swap.find(id); if (it != m_swap.end()) { m_textures.erase(it->second); m_swap.erase(it); } break; }
            }
            return;
        }
        switch (k) {
            case Kind::Buffer: table::Erase(m_buffers, id, [](GLBuf& b) { g.DeleteBuffers(1, &b.id); }); break;
            case Kind::Texture: {
                auto it = m_textures.find(id);
                if (it == m_textures.end() || it->second.swapChain) break;   // a back buffer goes with its swap chain
                DropFramebuffers(id);
                if (it->second.owned && it->second.id) g.DeleteTextures(1, &it->second.id);
                m_textures.erase(it);
                break;
            }
            case Kind::Sampler: m_samplers.erase(id); break;
            case Kind::Shader: { auto it = m_shaders.find(id); if (it != m_shaders.end()) { g.DeleteProgram(it->second.prog); m_shaders.erase(it); } break; }
            case Kind::Pipeline: m_pipes.erase(id); break;
            case Kind::SwapChain: {
                auto it = m_swap.find(id);
                if (it != m_swap.end()) { m_textures.erase(it->second); m_swap.erase(it); }
                break;
            }
        }
    }

private:
    bool Framebuffer(std::uint32_t color, std::uint32_t depth, GLuint& out);
    void DropFramebuffers(std::uint32_t tex) {
        for (auto it = m_fbos.begin(); it != m_fbos.end();) {
            if (it->first.first == tex || it->first.second == tex) { g.DeleteFramebuffers(1, &it->second); it = m_fbos.erase(it); }
            else ++it;
        }
    }
    void ApplySampler(GLTex& t, const SamplerDesc& s) {
        if (t.appliedValid && std::memcmp(&t.applied, &s, sizeof(SamplerDesc)) == 0) return;
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s.minFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s.magFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, s.wrapU == Wrap::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, s.wrapV == Wrap::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        t.applied = s; t.appliedValid = true;
    }

    GLDeviceOptions m_opt;
    Caps m_caps;
    GLuint m_vao = 0;
    bool m_abandoned = false;
    std::unordered_map<std::uint32_t, GLBuf> m_buffers;
    std::unordered_map<std::uint32_t, GLTex> m_textures;
    std::unordered_map<std::uint32_t, SamplerDesc> m_samplers;
    std::unordered_map<std::uint32_t, GLShader> m_shaders;
    std::unordered_map<std::uint32_t, GLPipe> m_pipes;
    std::unordered_map<std::uint32_t, std::uint32_t> m_swap;   // swap chain -> its back buffer texture
    std::map<std::pair<std::uint32_t, std::uint32_t>, GLuint> m_fbos;
};

ShaderHandle GLDevice::CreateShader(const ShaderDesc& d) {
    const std::string err = ValidateShaderDesc(d);
    if (!err.empty()) { SetError("CreateShader: " + err); return {}; }
    if (d.glslVertex.empty() || d.glslFragment.empty()) { SetError(std::string("CreateShader '") + d.debugName + "': no GLSL for the OpenGL backend"); return {}; }
    for (const UniformField& f : d.uniforms)
        if (f.type == UniformType::Vec4 && !g.Uniform4fv) { SetError("CreateShader: vec4 uniforms need glUniform4fv"); return {}; }
    GLuint vs = gl_render::compile(GL_VERTEX_SHADER, d.glslVertex.c_str());
    GLuint fs = gl_render::compile(GL_FRAGMENT_SHADER, d.glslFragment.c_str());
    if (!vs || !fs) {
        if (vs) g.DeleteShader(vs);
        if (fs) g.DeleteShader(fs);
        SetError(std::string("CreateShader '") + d.debugName + "': GLSL did not compile (see the log)");
        return {};
    }
    GLuint prog = g.CreateProgram();
    g.AttachShader(prog, vs); g.AttachShader(prog, fs);
    for (std::size_t i = 0; i < d.attributes.size(); ++i) g.BindAttribLocation(prog, (GLuint)i, d.attributes[i].c_str());
    { ShaderBuildScope build; g.LinkProgram(prog); }
    GLint ok = 0; g.GetProgramiv(prog, GL_LINK_STATUS, &ok);
    g.DeleteShader(vs); g.DeleteShader(fs);
    if (!ok) {
        char log[512] = {0}; g.GetProgramInfoLog(prog, 512, nullptr, log);
        Log::Error("[rhi gl] link '", d.debugName, "': ", log);
        g.DeleteProgram(prog);
        SetError(std::string("CreateShader '") + d.debugName + "': link failed");
        return {};
    }
    GLShader s; s.prog = prog; s.fields = d.uniforms;
    for (const UniformField& f : d.uniforms) s.loc.push_back(g.GetUniformLocation(prog, f.name.c_str()));
    g.UseProgram(prog);
    for (std::size_t i = 0; i < d.textures.size(); ++i) {
        const GLint l = g.GetUniformLocation(prog, d.textures[i].c_str());
        if (l >= 0) g.Uniform1i(l, (GLint)i);
    }
    g.UseProgram(0);
    ShaderHandle h{NextId()}; m_shaders[h.id] = std::move(s); return h;
}

bool GLDevice::Framebuffer(std::uint32_t color, std::uint32_t depth, GLuint& out) {
    auto key = std::make_pair(color, depth);
    auto it = m_fbos.find(key);
    if (it != m_fbos.end()) { out = it->second; return true; }
    GLuint fbo = 0;
    g.GenFramebuffers(1, &fbo);
    g.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    if (color) g.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_textures[color].id, 0);
    else if (g.DrawBuffer && g.ReadBuffer) { g.DrawBuffer(GL_NONE); g.ReadBuffer(GL_NONE); }
    if (depth) g.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_textures[depth].id, 0);
    const bool complete = g.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    g.BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) { g.DeleteFramebuffers(1, &fbo); SetError("render pass: framebuffer incomplete"); return false; }
    m_fbos[key] = fbo;
    out = fbo;
    return true;
}

bool GLDevice::Submit(const CommandList& list) {
    if (!list.Error().empty()) { SetError("Submit: the list has an error: " + list.Error()); return false; }
    ++m_stats.submits;
    GLint prevVao = 0;
    if (m_vao) { if (g.GetIntegerv) g.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao); g.BindVertexArray(m_vao); }
    const GLShader* shader = nullptr;
    const GLPipe* pipe = nullptr;
    const GLBuf* vb[kMaxVertexStreams] = {}; std::uint32_t vbOffset[kMaxVertexStreams] = {};
    const GLBuf* ib = nullptr; IndexType ibType = IndexType::U16; std::uint32_t ibOffset = 0;
    const std::uint8_t* uniforms = nullptr;
    bool vbDirty = true, uniformsDirty = true;
    unsigned enabledAttribs = 0, usedUnits = 0;
    unsigned divisors = 0;          // attribute locations whose divisor is 1 (put back to 0 at the end)
    bool instanceConsts = false;    // the bound layout has per-instance attributes the fallback sets as constants
    const bool hwInstancing = m_caps.instancing;
    bool ok = true;
    auto fail = [&](const std::string& e) { SetError("Submit: " + e); ok = false; };

    for (const CommandList::Command& c : list.Commands()) {
        if (!ok) break;
        switch (c.op) {
            case CommandList::Op::Transition: ++m_stats.transitions; break;   // GL tracks hazards itself
            case CommandList::Op::BeginPass: {
                const RenderPassDesc& p = list.Pass(c.a);
                auto ct = p.color ? m_textures.find(p.color.id) : m_textures.end();
                auto dt = p.depth ? m_textures.find(p.depth.id) : m_textures.end();
                if ((p.color && (ct == m_textures.end() || !ct->second.rt || IsDepth(ct->second.fmt))) ||
                    (p.depth && (dt == m_textures.end() || !IsDepth(dt->second.fmt)))) { fail("bad render pass attachment"); break; }
                GLuint fbo = 0;
                const bool backBuffer = p.color && ct->second.swapChain != 0;
                if (backBuffer && p.depth) { fail("a back buffer pass cannot take a depth texture yet"); break; }
                const GLuint ext = p.color ? ct->second.extFbo : (p.depth ? dt->second.extFbo : 0);
                if (ext) {   // WrapGLFramebuffer: the colour and depth records of one framebuffer go together
                    if (!p.color || ct->second.extFbo != ext || p.depth.id != ct->second.extDepth) {
                        fail("a wrapped framebuffer's pass takes its colour and its depth handle together"); break;
                    }
                    fbo = ext;
                } else if (p.depth && dt->second.extFbo) {
                    fail("a wrapped framebuffer's depth handle goes only with its colour handle"); break;
                } else if (!backBuffer && !Framebuffer(p.color.id, p.depth.id, fbo)) { ok = false; break; }
                g.BindFramebuffer(GL_FRAMEBUFFER, fbo);
                const GLTex& any = p.color ? ct->second : dt->second;
                g.Viewport(0, 0, any.w, any.h);
                GLbitfield mask = 0;
                if (p.color && p.colorLoad == LoadOp::Clear) {
                    g.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                    g.ClearColor(p.clearColor[0], p.clearColor[1], p.clearColor[2], p.clearColor[3]);
                    mask |= GL_COLOR_BUFFER_BIT;
                }
                if (p.depth && p.depthLoad == LoadOp::Clear) {
                    g.DepthMask(GL_TRUE);
                    if (g.ClearDepth) g.ClearDepth((GLdouble)p.clearDepth);
                    mask |= GL_DEPTH_BUFFER_BIT;
                }
                if (mask) g.Clear(mask);
                // Everything bound in a pass ends with it (as on every backend): pipeline, buffers, uniforms, textures.
                pipe = nullptr; shader = nullptr; ib = nullptr; uniforms = nullptr;
                for (int k = 0; k < kMaxVertexStreams; ++k) { vb[k] = nullptr; vbOffset[k] = 0; }
                for (int u = 0; u < kMaxTextureSlots; ++u)
                    if (usedUnits & (1u << u)) { g.ActiveTexture(GL_TEXTURE0 + u); g.BindTexture(GL_TEXTURE_2D, 0); }
                usedUnits = 0;
                ++m_stats.passes;
                break;
            }
            case CommandList::Op::EndPass: break;
            case CommandList::Op::Viewport: g.Viewport((GLint)c.a, (GLint)c.b, (GLsizei)c.c, (GLsizei)c.d); break;
            case CommandList::Op::Pipeline: {
                if (const char* e = table::FindPipeline(m_pipes, m_shaders, c.a, pipe, shader)) { fail(e); break; }
                const PipelineDesc& d = pipe->desc;
                g.UseProgram(shader->prog);
                if (d.blend.enable) {
                    g.Enable(GL_BLEND);
                    if (d.blend.srcColor == d.blend.srcAlpha && d.blend.dstColor == d.blend.dstAlpha)
                        g.BlendFunc(BlendGL(d.blend.srcColor), BlendGL(d.blend.dstColor));
                    else if (g.BlendFuncSeparate)
                        g.BlendFuncSeparate(BlendGL(d.blend.srcColor), BlendGL(d.blend.dstColor), BlendGL(d.blend.srcAlpha), BlendGL(d.blend.dstAlpha));
                    else { fail("separate alpha blending needs glBlendFuncSeparate"); break; }
                } else {
                    g.Disable(GL_BLEND);
                }
                const std::uint8_t m = d.blend.writeMask;
                g.ColorMask((m & 1) ? GL_TRUE : GL_FALSE, (m & 2) ? GL_TRUE : GL_FALSE, (m & 4) ? GL_TRUE : GL_FALSE, (m & 8) ? GL_TRUE : GL_FALSE);
                if (d.depth.test) { g.Enable(GL_DEPTH_TEST); g.DepthFunc(CompareGL(d.depth.compare)); }
                else g.Disable(GL_DEPTH_TEST);
                g.DepthMask(d.depth.test && d.depth.write ? GL_TRUE : GL_FALSE);
                if (d.cull == CullMode::None) g.Disable(GL_CULL_FACE);
                else { g.Enable(GL_CULL_FACE); g.CullFace(d.cull == CullMode::Back ? GL_BACK : GL_FRONT); }
                vbDirty = uniformsDirty = true;
                CountPipelineBind(c.a);
                break;
            }
            case CommandList::Op::VertexBuffer: {
                auto it = m_buffers.find(c.a);
                if (it == m_buffers.end()) { fail("unknown vertex buffer"); break; }
                vb[c.c] = &it->second; vbOffset[c.c] = c.b; vbDirty = true; break;
            }
            case CommandList::Op::IndexBuffer: {
                auto it = m_buffers.find(c.a);
                if (it == m_buffers.end()) { fail("unknown index buffer"); break; }
                ib = &it->second; ibType = (IndexType)c.b; ibOffset = c.c; break;
            }
            case CommandList::Op::Texture: {
                g.ActiveTexture(GL_TEXTURE0 + c.a);
                usedUnits |= 1u << c.a;
                if (c.b == 0) { g.BindTexture(GL_TEXTURE_2D, 0); break; }
                auto it = m_textures.find(c.b);
                auto sm = m_samplers.find(c.c);
                if (it == m_textures.end() || sm == m_samplers.end() || !it->second.id) { fail("unknown texture or sampler"); break; }
                if (!it->second.sampled) { fail("texture was not made to be sampled"); break; }
                g.BindTexture(GL_TEXTURE_2D, it->second.id);
                ApplySampler(it->second, sm->second);
                break;
            }
            case CommandList::Op::Uniforms: uniforms = c.b ? list.UniformData(c.a) : nullptr; uniformsDirty = true; break;
            case CommandList::Op::Draw:
            case CommandList::Op::DrawIndexed: {
                if (!pipe) { fail("draw without a pipeline"); break; }
                const bool indexed = c.op == CommandList::Op::DrawIndexed;
                if (indexed && (!ib || (std::int32_t)c.c != 0)) { fail(ib ? "baseVertex is not supported on OpenGL yet (Caps::drawBaseVertex)" : "DrawIndexed without an index buffer"); break; }
                const VertexLayout& L = pipe->desc.layout;
                const std::uint32_t count = c.a - c.a % 3;
                const std::uint32_t instances = c.d ? c.d : 1;
                {   // every stream the layout reads has a buffer, and the draw stays inside it
                    const char* bad = nullptr;
                    for (int st = 0; st < L.StreamCount() && !bad; ++st) {
                        if (table::StreamElementEnd(L, st) == 0) continue;
                        if (!vb[st]) { bad = "the pipeline reads a vertex stream that has no buffer set"; break; }
                        const bool perInst = L.Stream(st).rate == InputRate::PerInstance;
                        if (perInst && !table::StreamFits(L, st, vb[st]->size, vbOffset[st], 0, instances)) bad = "instance read past the end of its vertex buffer";
                        else if (!perInst && !indexed && !table::StreamFits(L, st, vb[st]->size, vbOffset[st], c.b, count)) bad = "vertex read past the end of the vertex buffer";
                    }
                    if (bad) { fail(bad); break; }
                }
                if (vbDirty) {
                    unsigned want = 0, wantDiv = 0;
                    instanceConsts = false;
                    for (const VertexAttribute& a : L.attributes) {
                        const VertexStream st = L.Stream(a.stream);
                        const bool perInst = st.rate == InputRate::PerInstance;
                        if (perInst && !hwInstancing) { instanceConsts = true; continue; }   // set per instance below
                        GLint n = 4; GLenum type = GL_FLOAT; GLboolean norm = GL_FALSE;
                        switch (a.format) {
                            case VertexFormat::Float1: n = 1; break;
                            case VertexFormat::Float2: n = 2; break;
                            case VertexFormat::Float3: n = 3; break;
                            case VertexFormat::Float4: n = 4; break;
                            case VertexFormat::UNorm8x4: n = 4; type = GL_UNSIGNED_BYTE; norm = GL_TRUE; break;
                        }
                        g.BindBuffer(GL_ARRAY_BUFFER, vb[a.stream]->id);
                        g.EnableVertexAttribArray((GLuint)a.location);
                        g.VertexAttribPointer((GLuint)a.location, n, type, norm, (GLsizei)st.stride,
                                              (const void*)(std::uintptr_t)(vbOffset[a.stream] + a.offset));
                        want |= 1u << a.location;
                        if (perInst) wantDiv |= 1u << a.location;
                    }
                    for (int l = 0; l < kMaxAttributes; ++l) {
                        const unsigned bit = 1u << l;
                        if ((enabledAttribs & bit) && !(want & bit)) g.DisableVertexAttribArray((GLuint)l);
                        if (hwInstancing && (divisors & bit) != (wantDiv & bit)) g.VertexAttribDivisor((GLuint)l, (wantDiv & bit) ? 1u : 0u);
                    }
                    enabledAttribs = want;
                    divisors = wantDiv;
                    vbDirty = false;
                }
                if (uniformsDirty && uniforms) {
                    for (std::size_t i = 0; i < shader->fields.size(); ++i) {
                        const GLint l = shader->loc[i];
                        if (l < 0) continue;
                        const UniformField& f = shader->fields[i];
                        const float* v = reinterpret_cast<const float*>(uniforms + f.offset);
                        switch (f.type) {
                            case UniformType::Float: g.Uniform1f(l, v[0]); break;
                            case UniformType::Vec2: g.Uniform2f(l, v[0], v[1]); break;
                            case UniformType::Vec3: g.Uniform3f(l, v[0], v[1], v[2]); break;
                            case UniformType::Vec4: g.Uniform4fv(l, 1, v); break;
                            case UniformType::Mat4: g.UniformMatrix4fv(l, 1, GL_FALSE, v); break;
                            case UniformType::Int: { std::int32_t iv; std::memcpy(&iv, v, 4); g.Uniform1i(l, iv); break; }
                        }
                    }
                    uniformsDirty = false;
                }
                const GLenum itype = ibType == IndexType::U16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
                const void* iptr = indexed ? (const void*)(std::uintptr_t)(ibOffset + (std::size_t)c.b * (ibType == IndexType::U16 ? 2 : 4)) : nullptr;
                if (indexed) g.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->id);
                if (hwInstancing && (instances > 1 || divisors)) {
                    // One draw for every instance (GL 3.3 section 2.8.3: attributes with divisor 1 advance per instance).
                    if (indexed) g.DrawElementsInstanced(GL_TRIANGLES, (GLsizei)count, itype, iptr, (GLsizei)instances);
                    else g.DrawArraysInstanced(GL_TRIANGLES, (GLint)c.b, (GLsizei)count, (GLsizei)instances);
                    CountDraw(count, instances);
                } else if (instances > 1 || instanceConsts) {
                    // No instanced draws on this context: one draw per instance, in order, its per-instance attributes
                    // set as constant attributes (glVertexAttrib4fv, what an attribute with no array reads; GL 2.1
                    // section 2.7) from the buffer's CPU copy. The same picture as the instanced draw.
                    if (instanceConsts && !g.VertexAttrib4fv) { fail("per-instance attributes need glVertexAttrib4fv or instanced draws"); break; }
                    for (std::uint32_t inst = 0; inst < instances && ok; ++inst) {
                        for (const VertexAttribute& a : L.attributes) {
                            const VertexStream st = L.Stream(a.stream);
                            if (st.rate != InputRate::PerInstance) continue;
                            const GLBuf& b = *vb[a.stream];
                            if (b.shadow.empty()) { fail("instancing fallback: the per-instance buffer has no CPU copy"); break; }
                            const std::size_t at = (std::size_t)vbOffset[a.stream] + (std::size_t)inst * st.stride + a.offset;
                            float v[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                            const std::uint8_t* src = b.shadow.data() + at;
                            if (a.format == VertexFormat::UNorm8x4) for (int k = 0; k < 4; ++k) v[k] = src[k] * (1.0f / 255.0f);
                            else std::memcpy(v, src, (std::size_t)VertexFormatBytes(a.format));
                            g.VertexAttrib4fv((GLuint)a.location, v);
                        }
                        if (!ok) break;
                        if (indexed) g.DrawElements(GL_TRIANGLES, (GLsizei)count, itype, iptr);
                        else g.DrawArrays(GL_TRIANGLES, (GLint)c.b, (GLsizei)count);
                        CountDraw(count);
                    }
                } else {
                    if (indexed) g.DrawElements(GL_TRIANGLES, (GLsizei)count, itype, iptr);
                    else g.DrawArrays(GL_TRIANGLES, (GLint)c.b, (GLsizei)count);
                    CountDraw(count);
                }
                break;
            }
        }
    }
    // Leave GL the way the rest of the engine expects it.
    for (int l = 0; l < kMaxAttributes; ++l) {
        if (enabledAttribs & (1u << l)) g.DisableVertexAttribArray((GLuint)l);
        if (divisors & (1u << l)) g.VertexAttribDivisor((GLuint)l, 0);
    }
    for (int u = kMaxTextureSlots - 1; u >= 0; --u)
        if (usedUnits & (1u << u)) { g.ActiveTexture(GL_TEXTURE0 + u); g.BindTexture(GL_TEXTURE_2D, 0); }
    g.ActiveTexture(GL_TEXTURE0);
    g.BindBuffer(GL_ARRAY_BUFFER, 0);
    if (!m_vao) g.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    g.UseProgram(0);
    g.BindFramebuffer(GL_FRAMEBUFFER, 0);
    g.Disable(GL_BLEND); g.Disable(GL_DEPTH_TEST); g.Disable(GL_CULL_FACE);
    g.DepthMask(GL_TRUE);
    g.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (m_vao) g.BindVertexArray((GLuint)prevVao);
    return ok;
}

} // namespace

Caps QueryOpenGLCaps() {
    Caps c;
    if (!g.ok) return c;
    c.backend = Backend::OpenGL;
    c.deviceName = "OpenGL";
    if (g.GetString) {
        if (const GLubyte* r = g.GetString(GL_RENDERER)) c.deviceName = std::string("OpenGL: ") + (const char*)r;
        if (const GLubyte* vd = g.GetString(GL_VENDOR)) c.vendor = (const char*)vd;
        if (const GLubyte* v = g.GetString(GL_VERSION)) {
            c.version = (const char*)v;
            const char* s = (const char*)v;
            if (std::strncmp(s, "OpenGL ES ", 10) == 0) s += 10;
            c.floatRenderTargets = s[0] >= '3' && s[0] <= '9';
        }
    }
    GLint maxTex = 2048;
    if (g.GetIntegerv) g.GetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    c.maxTextureSize = (int)maxTex;
    c.depthTextures = true;
    c.drawBaseVertex = false;   // glDrawElementsBaseVertex (GL 3.2) is not loaded yet
    c.instancing = g.VertexAttribDivisor && g.DrawArraysInstanced && g.DrawElementsInstanced &&
                   gl_render::ContextHas(3, 3, "GL_ARB_instanced_arrays", "GL_ARB_draw_instanced");
    c.needsBarriers = false;
    c.framesInFlight = 1;
    return c;
}

std::unique_ptr<Device> CreateOpenGLDevice(const GLDeviceOptions& opt) {
    if (!g.ok || !g.ColorMask || !g.CullFace || !g.DrawElements) return nullptr;
    return std::unique_ptr<Device>(new GLDevice(opt));
}

TextureHandle WrapGLTexture(Device& dev, unsigned int glTexture, const TextureDesc& d) {
    if (dev.GetBackend() != Backend::OpenGL) return {};
    return static_cast<GLDevice&>(dev).Wrap(glTexture, d);
}

bool WrapGLFramebuffer(Device& dev, unsigned int fbo, int width, int height, bool hasDepth, TextureHandle& color, TextureHandle& depth) {
    color = {}; depth = {};
    if (dev.GetBackend() != Backend::OpenGL) return false;
    return static_cast<GLDevice&>(dev).WrapFramebuffer(fbo, width, height, hasDepth, color, depth);
}

void AbandonGLDevice(Device& dev) {
    if (dev.GetBackend() == Backend::OpenGL) static_cast<GLDevice&>(dev).Abandon();
}

} // namespace rhi
} // namespace okay
