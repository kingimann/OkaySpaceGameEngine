// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's bgfx backend: okr::Device on bgfx (docs/rendering/okay_renderer.md, "The bgfx backend").
//
// THE ONLY PLACE (with the other files in this folder) that includes bgfx, bx or bimg headers; scripts/branch_lint.py
// bgfx fails a branch that includes them anywhere else. Compiled with C++20 in its own library (okay_renderer_bgfx),
// because bx needs it; the rest of the engine stays C++17 and sees only okay/Render/OkayRenderer/Device.hpp.
//
// Written from bgfx's public header (bgfx/bgfx.h, the pinned version in third_party/bgfx/README.okay.md). Shader
// containers come from OkayRenderer's shader pipeline (okay/Render/OkayRenderer/ShaderBinary.hpp, ShaderCompile.hpp:
// one writer and one D3DCompile call for the whole engine). Our own code.
//
// bgfx runs single-threaded here (BGFX_CONFIG_MULTITHREADED=0): every call is made on the thread that created the device.
// It starts headless (no window: SwapChain::nwh null): everything is drawn into our own render targets and read back,
// like the old renderers' RenderToPixels. A bgfx fatal error does not end the program: our callback records it, the
// device reports Failed() and OkayRenderer falls back to the software renderer.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Render/OkayRenderer/ShaderBinary.hpp"
#include "okay/Optimize/MipBudget.hpp"   // FullMipCount

#include <bgfx/bgfx.h>
#include <bx/allocator.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <algorithm>
#include "okay/Optimize/MipBudget.hpp"
#include <vector>

#if defined(_WIN32)
#   include <windows.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#   include <dlfcn.h>
#endif

namespace okay {
namespace okr {

namespace {

std::atomic<bool> g_deviceAlive{false};

// bgfx reports here. fatal() must not end the program: it is remembered and the device stops drawing.
struct Callback final : bgfx::CallbackI {
    std::string fatalText;
    bool failed = false;
    ~Callback() override = default;
    void fatal(const char* file, uint16_t line, bgfx::Fatal::Enum code, const char* str) override {
        char head[96];
        std::snprintf(head, sizeof head, "bgfx fatal 0x%08x: ", (unsigned)code);
        fatalText = std::string(head) + (str ? str : "") + " (" + (file ? file : "?") + ":" + std::to_string(line) + ")";
        if (code != bgfx::Fatal::DebugCheck) failed = true;
        Log::Error("[OkayRenderer] ", fatalText);
    }
    // bgfx's trace lines (only in a bgfx built with BGFX_CONFIG_DEBUG=1) go to stderr when OKAY_RENDERER_TRACE is set.
    void traceVargs(const char* file, uint16_t line, const char* format, va_list args) override {
        static const bool on = std::getenv("OKAY_RENDERER_TRACE") != nullptr;
        if (!on) return;
        std::fprintf(stderr, "[bgfx] %s:%u: ", file ? file : "?", (unsigned)line);
        std::vfprintf(stderr, format, args);
    }
    void profilerBegin(const char*, uint32_t, const char*, uint16_t) override {}
    void profilerBeginLiteral(const char*, uint32_t, const char*, uint16_t) override {}
    void profilerEnd() override {}
    uint32_t cacheReadSize(uint64_t) override { return 0; }
    bool cacheRead(uint64_t, void*, uint32_t) override { return false; }
    void cacheWrite(uint64_t, const void*, uint32_t) override {}
    void screenShot(const char*, uint32_t, uint32_t, uint32_t, bgfx::TextureFormat::Enum, const void*, uint32_t, bool) override {}
    void captureBegin(uint32_t, uint32_t, uint32_t, bgfx::TextureFormat::Enum, bool) override {}
    void captureEnd() override {}
    void captureFrame(const void*, uint32_t) override {}
};

bgfx::RendererType::Enum ToBgfx(Backend b) {
    switch (b) {
        case Backend::Direct3D11: return bgfx::RendererType::Direct3D11;
        case Backend::Direct3D12: return bgfx::RendererType::Direct3D12;
        case Backend::Vulkan:     return bgfx::RendererType::Vulkan;
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
        case Backend::OpenGL:     return bgfx::RendererType::OpenGLES;
#else
        case Backend::OpenGL:     return bgfx::RendererType::OpenGL;
#endif
        case Backend::Metal:      return bgfx::RendererType::Metal;
        case Backend::Noop:       return bgfx::RendererType::Noop;
        default:                  return bgfx::RendererType::Count;
    }
}

Backend FromBgfx(bgfx::RendererType::Enum t) {
    switch (t) {
        case bgfx::RendererType::Direct3D11: return Backend::Direct3D11;
        case bgfx::RendererType::Direct3D12: return Backend::Direct3D12;
        case bgfx::RendererType::Vulkan:     return Backend::Vulkan;
        case bgfx::RendererType::OpenGL:
        case bgfx::RendererType::OpenGLES:   return Backend::OpenGL;
        case bgfx::RendererType::Metal:      return Backend::Metal;
        case bgfx::RendererType::Noop:       return Backend::Noop;
        default:                             return Backend::Count;
    }
}

bgfx::Attrib::Enum ToBgfx(Attrib a) {
    switch (a) {
        case Attrib::Position:  return bgfx::Attrib::Position;
        case Attrib::Normal:    return bgfx::Attrib::Normal;
        case Attrib::Tangent:   return bgfx::Attrib::Tangent;
        case Attrib::Color0:    return bgfx::Attrib::Color0;
        case Attrib::TexCoord0: return bgfx::Attrib::TexCoord0;
        case Attrib::TexCoord1: return bgfx::Attrib::TexCoord1;
        case Attrib::Indices:   return bgfx::Attrib::Indices;
        case Attrib::Weight:    return bgfx::Attrib::Weight;
        default:                return bgfx::Attrib::Count;
    }
}

bgfx::VertexLayout ToBgfx(const VertexLayout& l) {
    bgfx::VertexLayout out;
    out.begin();
    for (int i = 0; i < l.count; ++i) out.add(ToBgfx(l.elements[i].attrib), l.elements[i].floats, bgfx::AttribType::Float);
    out.end();
    return out;
}

bgfx::TextureFormat::Enum ToBgfx(TextureFormat f) {
    switch (f) {
        case TextureFormat::RGBA8:    return bgfx::TextureFormat::RGBA8;
        case TextureFormat::RGBA16F:  return bgfx::TextureFormat::RGBA16F;
        case TextureFormat::RGBA32F:  return bgfx::TextureFormat::RGBA32F;
        case TextureFormat::Depth24: {
            // Depth only (no stencil: nothing here uses one), where the device can draw into it and sample it: 32-bit
            // float, else 24-bit. The float one first so every API keeps the same depth precision (OpenGL on Mesa offers no
            // sampleable D24 and always took D32F; Direct3D took D24, and its shadow edges and bias then differed from
            // OpenGL's). Both are 32 bits a texel (D24 is D24X8). Clearing the depth of a depth + stencil buffer must keep the stencil, which some
            // drivers do pixel by pixel instead of as a fast clear (Mesa llvmpipe: about a third of the frame in the
            // shadowed bench scenes, stage 4 part 3). Depth + stencil stays the last choice.
            const std::uint16_t need = BGFX_CAPS_FORMAT_TEXTURE_2D | BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER;
            const bgfx::Caps* c = bgfx::getCaps();
            for (bgfx::TextureFormat::Enum f : {bgfx::TextureFormat::D32F, bgfx::TextureFormat::D24})
                if (c && (c->formats[f] & need) == need) return f;
            return bgfx::TextureFormat::D24S8;
        }
        case TextureFormat::Depth32F: return bgfx::TextureFormat::D32F;
        case TextureFormat::BC1:      return bgfx::TextureFormat::BC1;
        case TextureFormat::BC2:      return bgfx::TextureFormat::BC2;
        case TextureFormat::BC3:      return bgfx::TextureFormat::BC3;
        case TextureFormat::BC4:      return bgfx::TextureFormat::BC4;
        case TextureFormat::BC5:      return bgfx::TextureFormat::BC5;
        case TextureFormat::BC6H:     return bgfx::TextureFormat::BC6HU;   // unsigned half floats (DXGI BC6H_UF16)
        case TextureFormat::BC7:      return bgfx::TextureFormat::BC7;
    }
    return bgfx::TextureFormat::RGBA8;
}

// The colour formats a texture can have (Caps::textureFormats, CreateTextureLevels).
constexpr TextureFormat kColorFormats[] = {TextureFormat::RGBA8, TextureFormat::RGBA16F, TextureFormat::BC1, TextureFormat::BC2,
                                           TextureFormat::BC3, TextureFormat::BC4, TextureFormat::BC5, TextureFormat::BC6H,
                                           TextureFormat::BC7, TextureFormat::RGBA32F};

std::uint64_t SamplerFlags(const SamplerDesc& s) {
    std::uint64_t f = BGFX_SAMPLER_NONE;
    if (s.clamp) f |= BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
    else if (s.mirror) f |= BGFX_SAMPLER_U_MIRROR | BGFX_SAMPLER_V_MIRROR;
    if (!s.linear) f |= BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
    else {
        if (s.mipNearest) f |= BGFX_SAMPLER_MIP_POINT;
        if (s.anisotropic) f |= BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC;
    }
    if (s.compareLessEqual) f |= BGFX_SAMPLER_COMPARE_LEQUAL;
    return f;
}

std::uint64_t StateBits(const RenderState& s) {
    std::uint64_t st = BGFX_STATE_MSAA;   // multisampled rasterization (it only matters on a multisampled target)
    if (s.colorWrite) st |= BGFX_STATE_WRITE_RGB;
    if (s.alphaWrite) st |= BGFX_STATE_WRITE_A;
    if (s.depthWrite) st |= BGFX_STATE_WRITE_Z;
    if (s.depth == RenderState::Depth::Less) st |= BGFX_STATE_DEPTH_TEST_LESS;
    else if (s.depth == RenderState::Depth::LessEqual) st |= BGFX_STATE_DEPTH_TEST_LEQUAL;
    // Front faces are counter-clockwise: culling back faces culls the clockwise ones.
    if (s.cull == RenderState::Cull::Back) st |= BGFX_STATE_CULL_CW;
    else if (s.cull == RenderState::Cull::Front) st |= BGFX_STATE_CULL_CCW;
    RenderState::Blend b = s.alphaBlend ? RenderState::Blend::Alpha : s.blend;
    switch (b) {
        case RenderState::Blend::None: break;
        case RenderState::Blend::Alpha: st |= BGFX_STATE_BLEND_ALPHA; break;
        case RenderState::Blend::Over:
            st |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA,
                                                 BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);
            break;
        case RenderState::Blend::Add:
            st |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE,
                                                 BGFX_STATE_BLEND_ZERO, BGFX_STATE_BLEND_ONE);
            break;
        case RenderState::Blend::Sum:
            st |= BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE);
            break;
        case RenderState::Blend::Multiply:
            st |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_DST_COLOR, BGFX_STATE_BLEND_ZERO,
                                                 BGFX_STATE_BLEND_DST_ALPHA, BGFX_STATE_BLEND_ZERO);
            break;
        case RenderState::Blend::MultiplyMax:   // (the factors of a max equation are not used)
            st |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_DST_COLOR, BGFX_STATE_BLEND_ZERO,
                                                 BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE)
                | BGFX_STATE_BLEND_EQUATION_SEPARATE(BGFX_STATE_BLEND_EQUATION_ADD, BGFX_STATE_BLEND_EQUATION_MAX);
            break;
    }
    return st;
}


// bgfx's multisampled render-target flag for a sample count (rounded down to a power of two, at most 16).
std::uint64_t MsaaFlag(int samples) {
    if (samples >= 16) return BGFX_TEXTURE_RT_MSAA_X16;
    if (samples >= 8) return BGFX_TEXTURE_RT_MSAA_X8;
    if (samples >= 4) return BGFX_TEXTURE_RT_MSAA_X4;
    if (samples >= 2) return BGFX_TEXTURE_RT_MSAA_X2;
    return BGFX_TEXTURE_RT;
}

// Our matrices are OpenGL's clip space (z from -w to w). A device whose depth runs 0..w takes z' = (z + w) / 2: in a
// column-major matrix that is row 2 replaced by (row 2 + row 3) / 2.
void ToDeviceDepth(const float* in, float* out, bool homogeneousDepth) {
    std::memcpy(out, in, sizeof(float) * 16);
    if (homogeneousDepth) return;
    for (int c = 0; c < 4; ++c) out[c * 4 + 2] = 0.5f * (in[c * 4 + 2] + in[c * 4 + 3]);
}

// ---- OpenGL: bgfx's own context must not leak into the host's ------------------------------------------------------
// bgfx makes its context current when it starts and keeps believing it is current (it remembers, and does not ask again).
// The editor and the player draw with their own GL context on the same thread, and Mesa's GL dispatch (glvnd) lets only
// one of EGL and GLX be current on a thread. So around every bgfx call that runs GL (init, frame, shutdown) we put bgfx's
// context back first, and afterwards we remember it and leave the thread with no context current; the host then makes
// its own current again (it does that before drawing anyway). Linux: EGL (bgfx loads libEGL.so.1; so do we). Windows:
// WGL from opengl32.dll.
class GlContextGuard {
public:
    void Load() {
#if defined(_WIN32)
        HMODULE m = GetModuleHandleA("opengl32.dll");
        if (!m) m = LoadLibraryA("opengl32.dll");
        if (!m) return;
        m_getCtx = (void* (WINAPI*)())(void*)GetProcAddress(m, "wglGetCurrentContext");
        m_getDc = (void* (WINAPI*)())(void*)GetProcAddress(m, "wglGetCurrentDC");
        m_make = (int (WINAPI*)(void*, void*))(void*)GetProcAddress(m, "wglMakeCurrent");
        m_ok = m_getCtx && m_getDc && m_make;
#elif defined(__linux__) && !defined(__ANDROID__)
        void* h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!h) return;
        m_getCtx = (void* (*)())dlsym(h, "eglGetCurrentContext");
        m_getDpy = (void* (*)())dlsym(h, "eglGetCurrentDisplay");
        m_getSurf = (void* (*)(int))dlsym(h, "eglGetCurrentSurface");
        m_make = (unsigned (*)(void*, void*, void*, void*))dlsym(h, "eglMakeCurrent");
        m_ok = m_getCtx && m_getDpy && m_getSurf && m_make;
#endif
    }
    bool Active() const { return m_ok && m_saved; }
    /// Put bgfx's context back before bgfx runs GL.
    void Enter() {
        if (!m_ok || !m_saved) return;
#if defined(_WIN32)
        m_make(m_dc, m_ctx);
#elif defined(__linux__) && !defined(__ANDROID__)
        m_make(m_dpy, m_draw, m_read, m_ctx);
#endif
    }
    /// After bgfx ran GL: remember its context, then leave none current.
    void Leave() {
        if (!m_ok) return;
#if defined(_WIN32)
        void* ctx = m_getCtx();
        if (!ctx) return;
        m_ctx = ctx; m_dc = m_getDc(); m_saved = true;
        m_make(nullptr, nullptr);
#elif defined(__linux__) && !defined(__ANDROID__)
        void* ctx = m_getCtx();
        if (!ctx) return;
        m_ctx = ctx; m_dpy = m_getDpy(); m_draw = m_getSurf(0x3059 /*EGL_DRAW*/); m_read = m_getSurf(0x305A /*EGL_READ*/);
        m_saved = true;
        m_make(m_dpy, nullptr, nullptr, nullptr);
#endif
    }
private:
    bool m_ok = false, m_saved = false;
    void* m_ctx = nullptr;
#if defined(_WIN32)
    void* m_dc = nullptr;
    void* (WINAPI* m_getCtx)() = nullptr;
    void* (WINAPI* m_getDc)() = nullptr;
    int (WINAPI* m_make)(void*, void*) = nullptr;
#else
    void* m_dpy = nullptr; void* m_draw = nullptr; void* m_read = nullptr;
    void* (*m_getCtx)() = nullptr;
    void* (*m_getDpy)() = nullptr;
    void* (*m_getSurf)(int) = nullptr;
    unsigned (*m_make)(void*, void*, void*, void*) = nullptr;
#endif
};

// DXGI's software adapter (WARP, "Microsoft Basic Render Driver"): Microsoft's vendor id and the adapter's device id.
constexpr std::uint16_t kWarpVendor = 0x1414;
constexpr std::uint16_t kWarpDevice = 0x008C;

bool IsSampler(UniformType t) { return t == UniformType::Sampler || t == UniformType::ShadowSampler; }



// ---------------------------------------------------------------------------------------------------------------------
class BgfxDevice final : public Device {
public:
    bool Start(Backend want, std::string* why, const DeviceOptions& opt) {
        bgfx::Init init;
        // The host's device (Direct3D 11 painter, a WGL context): bgfx draws on it, so a host texture can be a target.
        void* const shared = opt.sharedFor == want ? opt.sharedDevice : nullptr;   // only to the API it belongs to
        init.platformData.context = shared;
        init.swapChain.ndt = opt.nativeDisplay;
        m_shared = shared != nullptr;
        init.type = ToBgfx(want);
        init.vendorId = BGFX_PCI_ID_NONE;
        // WARP (DeviceOptions::softwareAdapter): DXGI lists Windows' software adapter, the "Microsoft Basic Render Driver",
        // as vendor 0x1414 device 0x008C (Microsoft's DXGI_ADAPTER_DESC documentation and the WARP guide). bgfx's Dxgi picks
        // the adapter whose ids match, and Direct3D 11 / 12 created on that adapter run on WARP. (bgfx's own
        // BGFX_PCI_ID_SOFTWARE_RASTERIZER matches no adapter and ends on adapter 0, a GPU when there is one.)
        const bool warp = opt.softwareAdapter && (want == Backend::Direct3D11 || want == Backend::Direct3D12);
        if (warp) { init.vendorId = kWarpVendor; init.deviceId = kWarpDevice; }
        init.fallback = false;                 // OkayRenderer chooses the next backend itself and records why
        init.swapChain.nwh = nullptr;          // headless: we draw into our own targets
        init.swapChain.width = 0;              // bgfx refuses a headless device with a back buffer size
        init.swapChain.height = 0;
        init.reset = BGFX_RESET_MAXANISOTROPY;   // anisotropic samplers use the device's maximum
        init.callback = &m_cb;
        init.debug = false;
        init.profile = false;
        if (init.type == bgfx::RendererType::Count) { if (why) *why = "not a bgfx backend"; return false; }
        m_gl = want == Backend::OpenGL;
        if (m_gl) m_guard.Load();
        const bool started = bgfx::init(init);
        if (m_gl) m_guard.Leave();
        if (!started) {
            if (why) *why = m_cb.failed ? m_cb.fatalText : std::string("the API did not start (bgfx::init failed)");
            return false;
        }
        const bgfx::Caps* c = bgfx::getCaps();
        m_caps.backend = FromBgfx(c->rendererType);
        if (m_caps.backend != want) {
            Shutdown();
            if (why) *why = std::string("bgfx started ") + bgfx::getRendererName(c->rendererType) + " instead";
            return false;
        }
        m_caps.rendererName = bgfx::getRendererName(c->rendererType);
        char adapter[48];
        std::snprintf(adapter, sizeof adapter, "pci %04x:%04x", (unsigned)c->vendorId, (unsigned)c->deviceId);
        m_caps.adapter = adapter;
        const bool onWarp = c->vendorId == kWarpVendor && c->deviceId == kWarpDevice;
        m_caps.softwareRasterizer = c->vendorId == BGFX_PCI_ID_SOFTWARE_RASTERIZER || onWarp;
        if (warp && !onWarp) {
            Shutdown();
            if (why) *why = std::string("asked for WARP (OKAY_RENDERER_ADAPTER=warp) but bgfx started on adapter ") + adapter;
            return false;
        }
        if (onWarp) m_caps.adapter += " (WARP)";
        m_caps.homogeneousDepth = c->homogeneousDepth;
        m_caps.originBottomLeft = c->originBottomLeft;
        m_caps.index32 = (c->supported & BGFX_CAPS_INDEX32) != 0;
        m_caps.maxTextureSize = c->limits.maxTextureSize;
        m_caps.maxViews = c->limits.maxViews;
        m_caps.maxTextureSamplers = c->limits.maxTextureSamplers;
        m_caps.maxSamples = (c->formats[bgfx::TextureFormat::RGBA8] & BGFX_CAPS_FORMAT_TEXTURE_MSAA) ? 16 : 1;   // bgfx lowers it to the API's limit
        m_caps.maxTransforms = 32;   // u_model[32]: the size our shader compiler declares (OkayShader.cpp); bgfx uploads at most that
        m_caps.instancing = c->limits.maxInstanceData >= 4;
        // Which colour formats textures can have (CreateTextureLevels): natively, decoded by bgfx at creation, as cubes.
        for (TextureFormat f : kColorFormats) {
            const std::uint16_t fc = c->formats[ToBgfx(f)];
            const std::uint32_t bit = 1u << (unsigned)f;
            if (fc & BGFX_CAPS_FORMAT_TEXTURE_2D) m_caps.textureFormats |= bit;
            else if (fc & BGFX_CAPS_FORMAT_TEXTURE_2D_EMULATED) m_caps.emulatedFormats |= bit;
            if (fc & (BGFX_CAPS_FORMAT_TEXTURE_CUBE | BGFX_CAPS_FORMAT_TEXTURE_CUBE_EMULATED)) m_caps.cubeFormats |= bit;
            // Cube render targets: a native cube format the API can also draw into.
            if ((fc & BGFX_CAPS_FORMAT_TEXTURE_CUBE) && (fc & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)) m_caps.cubeTargetFormats |= bit;
            if ((fc & BGFX_CAPS_FORMAT_TEXTURE_2D) && (fc & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)) m_caps.targetFormats |= bit;
        }
        m_compute.compute = (c->supported & BGFX_CAPS_COMPUTE) != 0;
        m_compute.drawIndirect = (c->supported & BGFX_CAPS_DRAW_INDIRECT) != 0;
        m_swapChains = (c->supported & BGFX_CAPS_SWAP_CHAIN) != 0;   // i_data0..3 (this bgfx has no instancing cap bit: it reports the slots)
        switch (m_caps.backend) {
            case Backend::OpenGL:     m_caps.shaderLanguage = ShaderLanguage::Glsl430; break;
            case Backend::Noop:       m_caps.shaderLanguage = ShaderLanguage::Glsl430; break;
            case Backend::Direct3D11:
            case Backend::Direct3D12: m_caps.shaderLanguage = ShaderLanguage::Hlsl5; break;
            case Backend::Vulkan:     m_caps.shaderLanguage = ShaderLanguage::SpirV; break;
            case Backend::Metal:      m_caps.shaderLanguage = ShaderLanguage::Msl; break;
            default:                  m_caps.shaderLanguage = ShaderLanguage::None; break;
        }
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
        if (m_caps.backend == Backend::OpenGL) m_caps.shaderLanguage = ShaderLanguage::None;   // GLSL ES sources: not written yet
#endif
        m_started = true;
        return true;
    }

    ~BgfxDevice() override {
        if (!m_started) return;
        for (auto& p : m_programs) if (p.used) FreeProgram(p);
        for (auto& rt : m_targets) if (rt.used) FreeTarget(rt);
        while (!m_streams.empty()) StreamDrop(m_streams.begin()->first);
        RunFrame();   // let the destroys run before shutdown
        Shutdown();
        g_deviceAlive = false;
    }

    const Caps& GetCaps() const override { return m_caps; }
    const std::string& LastError() const override { return m_error; }
    bool Failed() const override { return m_cb.failed; }

    VertexBufferHandle CreateVertexBuffer(const VertexLayout& layout, const void* data, std::uint32_t vertexCount) override {
        m_error.clear();
        if (!data || vertexCount == 0 || layout.count == 0) { m_error = "empty vertex buffer"; return {}; }
        const bgfx::VertexLayout bl = ToBgfx(layout);
        const bgfx::VertexBufferHandle h = bgfx::createVertexBuffer(bgfx::copy(data, vertexCount * layout.Stride()), bl);
        if (!bgfx::isValid(h)) { m_error = "out of vertex buffer handles"; return {}; }
        Upload((std::uint64_t)vertexCount * layout.Stride());
        return VertexBufferHandle{h.idx};
    }

    IndexBufferHandle CreateIndexBuffer(const std::uint32_t* indices, std::uint32_t count) override {
        m_error.clear();
        if (!indices || count == 0) { m_error = "empty index buffer"; return {}; }
        bgfx::IndexBufferHandle h;
        if (m_caps.index32) {
            h = bgfx::createIndexBuffer(bgfx::copy(indices, count * 4u), BGFX_BUFFER_INDEX32);
        } else {
            std::vector<std::uint16_t> narrow(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                if (indices[i] > 0xffffu) { m_error = "index above 65535 on a device without 32-bit indices"; return {}; }
                narrow[i] = (std::uint16_t)indices[i];
            }
            h = bgfx::createIndexBuffer(bgfx::copy(narrow.data(), count * 2u));
        }
        if (!bgfx::isValid(h)) { m_error = "out of index buffer handles"; return {}; }
        Upload((std::uint64_t)count * (m_caps.index32 ? 4u : 2u));
        m_index32[h.idx] = m_caps.index32;
        return IndexBufferHandle{h.idx};
    }

    TextureHandle CreateTexture(const TextureDesc& d, const void* rgba) override {
        m_error.clear();
        const std::uint32_t maxSize = m_caps.maxTextureSize ? m_caps.maxTextureSize : 16384u;   // Noop reports none
        if (d.width <= 0 || d.height <= 0 || (std::uint32_t)d.width > maxSize || (std::uint32_t)d.height > maxSize) {
            m_error = "texture size out of range"; return {};
        }
        const bgfx::Memory* mem = nullptr;
        // A complete mip chain (each level half the last, down to 1 x 1) goes up in one block, level after level.
        bool mips = false;
        if (rgba && d.format == TextureFormat::RGBA8 && d.mipLevels && d.mipCount > 1) {
            int w = d.width, h = d.height, n = 1;
            std::uint32_t bytes = (std::uint32_t)w * (std::uint32_t)h * 4u;
            while (w > 1 || h > 1) { w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; bytes += (std::uint32_t)w * (std::uint32_t)h * 4u; ++n; }
            if (n == d.mipCount) {
                mem = bgfx::alloc(bytes);
                std::uint8_t* out = mem->data;
                w = d.width; h = d.height;
                for (int l = 0; l < n; ++l) {
                    const std::size_t sz = (std::size_t)w * (std::size_t)h * 4u;
                    std::memcpy(out, l == 0 ? rgba : d.mipLevels[l], sz);
                    out += sz;
                    w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
                }
                mips = true;
            }
        }
        if (!mem && rgba && d.format == TextureFormat::RGBA8) mem = bgfx::copy(rgba, (std::uint32_t)d.width * (std::uint32_t)d.height * 4u);
        const bgfx::TextureHandle h = bgfx::createTexture2D((std::uint16_t)d.width, (std::uint16_t)d.height, mips, 1,
                                                            ToBgfx(d.format), SamplerFlags(d.sampler), mem);
        if (!bgfx::isValid(h)) { m_error = "out of texture handles"; return {}; }
        if (mem) Upload(mem->size);
        return TextureHandle{h.idx};
    }

    TextureHandle CreateTextureLevels(const TextureDesc& d, const TextureLevel* levels, int levelCount) override {
        m_error.clear();
        const std::uint32_t maxSize = m_caps.maxTextureSize ? m_caps.maxTextureSize : 16384u;
        if (d.width <= 0 || d.height <= 0 || (std::uint32_t)d.width > maxSize || (std::uint32_t)d.height > maxSize) {
            m_error = "texture size out of range"; return {};
        }
        if (d.cube && d.width != d.height) { m_error = "a cube texture's faces must be square"; return {}; }
        if (!TextureFormatUsable(m_caps, d.format, d.cube)) {
            m_error = std::string(m_caps.rendererName) + " cannot make " + (d.cube ? "cube " : "") + "textures of this format";
            return {};
        }
        if (IsBlockFormat(d.format) && (d.width % 4 != 0 || d.height % 4 != 0)) {
            m_error = "a block-compressed texture's size must be a multiple of 4"; return {};
        }
        const int full = optimize::FullMipCount(d.width, d.height);
        if (!levels || (levelCount != 1 && levelCount != full)) {
            m_error = "a texture needs 1 level or the complete chain (" + std::to_string(full) + ")"; return {};
        }
        // bgfx's layout of the data: face after face, each face's levels from the largest (the same order as `levels`).
        const int faces = d.cube ? 6 : 1;
        std::uint64_t total = 0;
        for (int f = 0; f < faces; ++f) {
            int w = d.width, h = d.height;
            for (int l = 0; l < levelCount; ++l) {
                const TextureLevel& lv = levels[f * levelCount + l];
                const std::uint32_t want = TextureLevelBytes(d.format, w, h);
                if (!lv.data || want == 0 || lv.bytes != want) {
                    m_error = "level " + std::to_string(l) + (d.cube ? " of face " + std::to_string(f) : std::string()) + " has " +
                              std::to_string(lv.bytes) + " bytes, " + std::to_string(want) + " expected";
                    return {};
                }
                total += want;
                w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
            }
        }
        if (total > 0xffffffffull) { m_error = "texture too big"; return {}; }
        const bgfx::Memory* mem = bgfx::alloc((std::uint32_t)total);
        std::uint8_t* out = mem->data;
        for (int i = 0; i < faces * levelCount; ++i) { std::memcpy(out, levels[i].data, levels[i].bytes); out += levels[i].bytes; }
        const bool mips = levelCount > 1;
        const bgfx::TextureHandle h = d.cube
            ? bgfx::createTextureCube((std::uint16_t)d.width, mips, 1, ToBgfx(d.format), SamplerFlags(d.sampler), mem)
            : bgfx::createTexture2D((std::uint16_t)d.width, (std::uint16_t)d.height, mips, 1, ToBgfx(d.format), SamplerFlags(d.sampler), mem);
        if (!bgfx::isValid(h)) { m_error = "out of texture handles"; return {}; }
        Upload(total);
        return TextureHandle{h.idx};
    }

    RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& d) override {
        m_error.clear();
        if (d.width <= 0 || d.height <= 0 || (!d.color && !d.depth)) { m_error = "bad render target"; return {}; }
        Target t;
        t.width = d.width; t.height = d.height;
        bgfx::TextureHandle att[2];
        std::uint8_t n = 0;
        const int samples = d.samples > m_caps.maxSamples ? m_caps.maxSamples : (d.samples < 1 ? 1 : d.samples);
        t.samples = samples;
        if (d.color) {
            t.color = bgfx::createTexture2D((std::uint16_t)d.width, (std::uint16_t)d.height, false, 1, ToBgfx(d.colorFormat),
                                            MsaaFlag(samples) | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
            att[n++] = t.color;
        }
        if (d.depthOf.Valid()) {   // round 13: another target's depth buffer, shared (not destroyed with this one)
            const Target* o = TargetOf(d.depthOf);
            if (!o || !bgfx::isValid(o->depth) || o->width != d.width || o->height != d.height || o->samples != samples) {
                FreeTarget(t);
                m_error = "depthOf: no target of the same size and samples with a depth buffer";
                return {};
            }
            t.depth = o->depth;
            t.borrowedDepth = true;
            att[n++] = t.depth;
        } else if (d.depth) {
            const std::uint64_t df = d.depthSampled && samples <= 1
                ? (BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_COMPARE_LEQUAL)
                : (BGFX_TEXTURE_RT_WRITE_ONLY | (samples > 1 ? MsaaFlag(samples) : 0));
            t.depth = bgfx::createTexture2D((std::uint16_t)d.width, (std::uint16_t)d.height, false, 1, ToBgfx(d.depthFormat), df);
            att[n++] = t.depth;
        }
        t.fb = bgfx::createFrameBuffer(n, att, false);
        Upload((std::uint64_t)d.width * (std::uint64_t)d.height * (d.color ? 8u : 4u));
        if (!bgfx::isValid(t.fb)) { FreeTarget(t); m_error = "the frame buffer could not be made"; return {}; }
        if (d.readBack && d.color) {
            t.readback = bgfx::createTexture2D((std::uint16_t)d.width, (std::uint16_t)d.height, false, 1, ToBgfx(d.colorFormat),
                                               BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
            t.colorFormat = d.colorFormat;
        }
        return AddTarget(t);
    }

    // ---- cube render targets ----
    TextureHandle CreateCubeTarget(int size, TextureFormat format, int mipCount) override {
        m_error.clear();
        const std::uint32_t maxSize = m_caps.maxTextureSize ? m_caps.maxTextureSize : 16384u;
        if (size <= 0 || (std::uint32_t)size > maxSize) { m_error = "cube size out of range"; return {}; }
        if (!((m_caps.cubeTargetFormats >> (unsigned)format) & 1u)) {
            m_error = m_caps.rendererName + " cannot draw into cube textures of this format"; return {};
        }
        const int full = optimize::FullMipCount(size, size);
        if (mipCount < 1 || mipCount > full) { m_error = "a cube target has 1 to " + std::to_string(full) + " levels"; return {}; }
        // bgfx makes the whole chain or one level; a shorter chain is the whole one with the small levels never drawn.
        const bgfx::TextureHandle h = bgfx::createTextureCube((std::uint16_t)size, mipCount > 1, 1, ToBgfx(format),
                                                              BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_W_CLAMP);
        if (!bgfx::isValid(h)) { m_error = "out of texture handles"; return {}; }
        std::uint64_t bytes = 0;
        for (int l = 0, s = size; l < (mipCount > 1 ? full : 1); ++l, s = s > 1 ? s / 2 : 1) bytes += 6ull * TextureLevelBytes(format, s, s);
        Upload(bytes);
        m_cubeSizes[h.idx] = size;
        return TextureHandle{h.idx};
    }
    RenderTargetHandle CubeFaceTarget(TextureHandle cube, int face, int mip, bool depth) override {
        m_error.clear();
        const auto it = m_cubeSizes.find(cube.id);
        if (!cube.Valid() || it == m_cubeSizes.end()) { m_error = "not a cube made by CreateCubeTarget"; return {}; }
        if (face < 0 || face > 5) { m_error = "a cube has faces 0..5"; return {}; }
        const int full = optimize::FullMipCount(it->second, it->second);
        if (mip < 0 || mip >= full) { m_error = "no such level"; return {}; }
        const int s = std::max(1, it->second >> mip);
        Target t;
        t.width = t.height = s;
        t.borrowedColor = true;
        t.color = bgfx::TextureHandle{cube.id};
        bgfx::Attachment att[2];
        att[0].init(t.color, bgfx::Access::Write, (std::uint16_t)face, 1, (std::uint16_t)mip, BGFX_ATTACHMENT_NONE);
        std::uint8_t n = 1;
        if (depth) {
            t.depth = bgfx::createTexture2D((std::uint16_t)s, (std::uint16_t)s, false, 1, ToBgfx(TextureFormat::Depth24), BGFX_TEXTURE_RT_WRITE_ONLY);
            att[n++].init(t.depth);
        }
        t.fb = bgfx::createFrameBuffer(n, att, false);
        if (!bgfx::isValid(t.fb)) { FreeTarget(t); m_error = "the cube face could not be drawn into"; return {}; }
        return AddTarget(t);
    }

    RenderTargetHandle CreateWindowTarget(void* nativeWindow, int w, int h) override {
        m_error.clear();
        if (!nativeWindow || w <= 0 || h <= 0) { m_error = "no window"; return {}; }
        if (!m_swapChains) { m_error = m_caps.rendererName + " cannot draw to a window here (no swap chains)"; return {}; }
        bgfx::SwapChain sc;
        sc.nwh = nativeWindow;
        sc.width = (std::uint32_t)w; sc.height = (std::uint32_t)h;
        sc.formatDepthStencil = bgfx::TextureFormat::Count;   // colour only: the frame is copied in by one pass
        Target t;
        t.width = w; t.height = h;
        t.fb = bgfx::createFrameBuffer(sc);
        if (!bgfx::isValid(t.fb)) { m_error = "the window's swap chain could not be made"; return {}; }
        t.present = true;
        return AddTarget(t);
    }
    RenderTargetHandle CreateHostTarget(std::uint64_t nativeTexture, int w, int h) override {
        m_error.clear();
        if (!nativeTexture || w <= 0 || h <= 0) { m_error = "no host texture"; return {}; }
        if (!m_shared) { m_error = "the device was not started on the host's device (DeviceOptions::sharedDevice)"; return {}; }
        Target t;
        t.width = w; t.height = h;
        // bgfx wraps the host's texture (it does not own it: destroying the handle leaves the host's texture alone).
        t.color = bgfx::createTexture2D((std::uint16_t)w, (std::uint16_t)h, false, 1, bgfx::TextureFormat::RGBA8,
                                        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP, nullptr, nativeTexture);
        if (!bgfx::isValid(t.color)) { m_error = "the host texture could not be wrapped"; return {}; }
        t.fb = bgfx::createFrameBuffer(1, &t.color, false);
        if (!bgfx::isValid(t.fb)) { FreeTarget(t); m_error = "the host texture cannot be drawn into"; return {}; }
        t.present = true;
        return AddTarget(t);
    }

    TextureHandle RenderTargetColor(RenderTargetHandle rt) override {
        const Target* t = TargetOf(rt);
        return t && bgfx::isValid(t->color) ? TextureHandle{t->color.idx} : TextureHandle{};
    }
    TextureHandle RenderTargetDepth(RenderTargetHandle rt) override {
        const Target* t = TargetOf(rt);
        return t && bgfx::isValid(t->depth) ? TextureHandle{t->depth.idx} : TextureHandle{};
    }

    ProgramHandle CreateProgram(const ProgramDesc& d) override {
        m_error.clear();
        // Programs come built by the shader pipeline (ShaderCompile.hpp BuildProgram: .okayshader to bgfx's container) for
        // the device's language; there is no hand-written shader path.
        const ProgramBinary* prebuilt = nullptr;
        for (const ProgramBinary& b : d.binaries)
            if (b.language == m_caps.shaderLanguage && !b.vertex.empty() && !b.fragment.empty()) prebuilt = &b;
        if (!prebuilt) {
            m_error = std::string("program '") + d.name + "' has no " + ShaderLanguageName(m_caps.shaderLanguage) +
                      " build (" + m_caps.rendererName + " needs it)";
            return {};
        }
        const std::vector<std::uint8_t>& vb = prebuilt->vertex;
        const std::vector<std::uint8_t>& fb = prebuilt->fragment;
        // bgfx fills its own uniform names itself (u_model, u_viewProj, ...) and refuses to make them: a program uses others.
        for (const UniformDecl& u : d.uniforms)
            if (IsPredefinedUniform(u.name)) { m_error = std::string("program '") + d.name + "': '" + u.name + "' is a name bgfx keeps for itself"; return {}; }
        Program p;
        if (!MakeUniforms(d.uniforms, p)) return {};
        const bgfx::ShaderHandle vsh = bgfx::createShader(bgfx::copy(vb.data(), (std::uint32_t)vb.size()));
        const bgfx::ShaderHandle fsh = bgfx::createShader(bgfx::copy(fb.data(), (std::uint32_t)fb.size()));
        if (!bgfx::isValid(vsh) || !bgfx::isValid(fsh)) {
            if (bgfx::isValid(vsh)) bgfx::destroy(vsh);
            if (bgfx::isValid(fsh)) bgfx::destroy(fsh);
            FreeProgram(p);
            m_error = std::string("program '") + d.name + "': bgfx refused a shader";
            return {};
        }
        p.program = bgfx::createProgram(vsh, fsh, true);
        return KeepProgram(std::move(p), d.name);
    }

    // ---- compute and indirect draws ----
    ComputeCaps GetComputeCaps() const override { return m_compute; }
    ProgramHandle CreateComputeProgram(const ComputeProgramDesc& d) override {
        m_error.clear();
        if (!m_compute.compute) { m_error = m_caps.rendererName + " has no compute shaders here"; return {}; }
        const ComputeBinary* built = nullptr;
        for (const ComputeBinary& b : d.binaries)
            if (b.language == m_caps.shaderLanguage && !b.code.empty()) built = &b;
        if (!built) { m_error = std::string("compute program '") + d.name + "' has no " + ShaderLanguageName(m_caps.shaderLanguage) + " build"; return {}; }
        for (const UniformDecl& u : d.uniforms)
            if (IsPredefinedUniform(u.name)) { m_error = std::string("compute program '") + d.name + "': '" + u.name + "' is a name bgfx keeps for itself"; return {}; }
        Program p;
        if (!MakeUniforms(d.uniforms, p)) return {};
        const bgfx::ShaderHandle csh = bgfx::createShader(bgfx::copy(built->code.data(), (std::uint32_t)built->code.size()));
        if (!bgfx::isValid(csh)) { FreeProgram(p); m_error = std::string("compute program '") + d.name + "': bgfx refused the shader"; return {}; }
        p.program = bgfx::createProgram(csh, true);
        return KeepProgram(std::move(p), d.name);
    }
    ComputeBufferHandle CreateComputeBuffer(std::uint32_t count, const float* data, std::uint16_t recordVec4s) override {
        m_error.clear();
        if (!m_compute.compute || count == 0 || recordVec4s < 1 || recordVec4s > 4 || count % recordVec4s != 0) {
            m_error = count ? "no compute here, or a record that is not 1 to 4 vec4 dividing the count" : "an empty compute buffer";
            return {};
        }
        bgfx::VertexLayout l;   // a record of recordVec4s vec4: the instance data stride a draw reads it with
        static const bgfx::Attrib::Enum kAttr[4] = {bgfx::Attrib::TexCoord7, bgfx::Attrib::TexCoord6, bgfx::Attrib::TexCoord5, bgfx::Attrib::TexCoord4};
        l.begin();
        for (int k = 0; k < recordVec4s; ++k) l.add(kAttr[k], 4, bgfx::AttribType::Float);
        l.end();
        count /= recordVec4s;   // bgfx counts records
        const std::uint16_t flags = BGFX_BUFFER_COMPUTE_READ_WRITE;   // the element format comes from the layout (4 floats)
        const bgfx::DynamicVertexBufferHandle h = data ? bgfx::createDynamicVertexBuffer(bgfx::copy(data, count * recordVec4s * 16u), l, flags)
                                                       : bgfx::createDynamicVertexBuffer(count, l, flags);
        if (!bgfx::isValid(h)) { m_error = "out of compute buffer handles"; return {}; }
        if (data) Upload((std::uint64_t)count * recordVec4s * 16u);
        m_computeRecord[h.idx] = recordVec4s;
        return ComputeBufferHandle{h.idx};
    }
    void UpdateComputeBuffer(ComputeBufferHandle b, std::uint32_t first, const float* data, std::uint32_t count) override {
        if (!b.Valid() || !data || count == 0) return;
        // bgfx updates whole records: `first` and `count` are in vec4s, so a record buffer is updated from a record start.
        const std::uint16_t rec = RecordOf(b);
        bgfx::update(bgfx::DynamicVertexBufferHandle{b.id}, first / rec, bgfx::copy(data, count * 16u));
        Upload((std::uint64_t)count * 16u);
    }
    IndirectBufferHandle CreateIndirectBuffer(std::uint32_t commands) override {
        m_error.clear();
        if (!m_compute.drawIndirect || commands == 0) { m_error = commands ? "no indirect draws here" : "an empty indirect buffer"; return {}; }
        const bgfx::IndirectBufferHandle h = bgfx::createIndirectBuffer(commands);
        if (!bgfx::isValid(h)) { m_error = "out of indirect buffer handles"; return {}; }
        return IndirectBufferHandle{h.idx};
    }
    void Destroy(ComputeBufferHandle h) override { if (h.Valid()) { bgfx::destroy(bgfx::DynamicVertexBufferHandle{h.id}); m_computeRecord.erase(h.id); } }
    std::uint16_t RecordOf(ComputeBufferHandle b) const { auto it = m_computeRecord.find(b.id); return it == m_computeRecord.end() ? 1 : it->second; }
    void Destroy(IndirectBufferHandle h) override { if (h.Valid()) bgfx::destroy(bgfx::IndirectBufferHandle{h.id}); }
    static bgfx::Access::Enum AccessOf(BufferAccess a) {
        return a == BufferAccess::Read ? bgfx::Access::Read : a == BufferAccess::Write ? bgfx::Access::Write : bgfx::Access::ReadWrite;
    }
    void SetComputeBuffer(std::uint8_t stage, ComputeBufferHandle b, BufferAccess access) override {
        if (b.Valid()) bgfx::setBuffer(stage, bgfx::DynamicVertexBufferHandle{b.id}, AccessOf(access));
    }
    void SetComputeBuffer(std::uint8_t stage, IndirectBufferHandle b, BufferAccess access) override {
        if (b.Valid()) bgfx::setBuffer(stage, bgfx::IndirectBufferHandle{b.id}, AccessOf(access));
    }
    void Dispatch(std::uint16_t view, ProgramHandle program, std::uint32_t x, std::uint32_t y, std::uint32_t z) override {
        if (program.id >= m_programs.size() || !m_programs[program.id].used || !m_compute.compute) { bgfx::discard(); return; }
        bgfx::dispatch((bgfx::ViewId)view, m_programs[program.id].program, x, y, z);
    }
    void SetInstanceBuffer(ComputeBufferHandle b, std::uint32_t first, std::uint32_t count) override {
        if (b.Valid() && count > 0) bgfx::setInstanceDataBuffer(bgfx::DynamicVertexBufferHandle{b.id}, first, count);
    }
    void SubmitIndirect(std::uint16_t view, ProgramHandle program, IndirectBufferHandle indirect, std::uint32_t first, std::uint32_t count) override {
        if (program.id >= m_programs.size() || !m_programs[program.id].used || !indirect.Valid() || !m_compute.drawIndirect) { bgfx::discard(); return; }
        ScissorFor(view);
        bgfx::submit((bgfx::ViewId)view, m_programs[program.id].program, bgfx::IndirectBufferHandle{indirect.id}, first, count);
        ++m_draws;
    }

    UniformHandle FindUniform(ProgramHandle program, const std::string& name) override {
        if (program.id >= m_programs.size() || !m_programs[program.id].used) return {};
        auto it = m_programs[program.id].uniforms.find(name);
        return it == m_programs[program.id].uniforms.end() ? UniformHandle{} : UniformHandle{it->second.idx};
    }

    void Destroy(VertexBufferHandle h) override { if (h.Valid()) bgfx::destroy(bgfx::VertexBufferHandle{h.id}); }
    void Destroy(IndexBufferHandle h) override { if (h.Valid()) { bgfx::destroy(bgfx::IndexBufferHandle{h.id}); m_index32.erase(h.id); } }
    void Destroy(TextureHandle h) override {
        if (!h.Valid()) return;
        m_cubeSizes.erase(h.id);
        bgfx::destroy(bgfx::TextureHandle{h.id});
    }
    void Destroy(RenderTargetHandle h) override {
        if (Target* t = TargetOf(h)) {
            // bgfx may still write a started read into the buffer: keep it alive until that frame has run.
            if (t->asyncPending && t->asyncBuf) m_lateReads.push_back({t->asyncReady, t->asyncBuf});
            FreeTarget(*t);
            *t = Target{};
        }
    }
    void Destroy(ProgramHandle h) override {
        if (h.id < m_programs.size() && m_programs[h.id].used) { FreeProgram(m_programs[h.id]); m_programs[h.id] = Program{}; }
    }

    void SetView(std::uint16_t view, const ViewDesc& d) override {
        const bgfx::ViewId v = (bgfx::ViewId)view;
        const Target* t = TargetOf(d.target);
        bgfx::setViewFrameBuffer(v, t ? t->fb : bgfx::FrameBufferHandle{bgfx::kInvalidHandle});
        if (t && t->present) ++m_presents;
        bgfx::setViewRect(v, (std::int16_t)d.x, (std::int16_t)d.y, (std::uint16_t)d.width, (std::uint16_t)d.height);
        // ViewDesc: the clear covers the whole view rectangle, whatever the scissor. bgfx's Direct3D 11, OpenGL and Metal
        // clear that way, but its Direct3D 12 and Vulkan clear only the view rectangle cut by the view's scissor (seen on
        // WARP, run 48188614179: a shadow atlas whose first view clears "all of it" kept every tile but the first
        // uncleared, so cascades 2 and up and most local tiles read as all in shadow). So a view that both clears and
        // has a scissor gets no view scissor: each of its draws carries the rectangle instead (ScissorFor), on every backend.
        const bool scissored = d.scissorWidth > 0 && d.scissorHeight > 0, clears = d.clearColor || d.clearDepth;
        for (std::size_t i = 0; i < m_drawScissor.size(); ++i)
            if (m_drawScissor[i].view == v) { m_drawScissor[i] = m_drawScissor.back(); m_drawScissor.pop_back(); break; }
        if (scissored && clears)
            m_drawScissor.push_back({v, (std::uint16_t)d.scissorX, (std::uint16_t)d.scissorY, (std::uint16_t)d.scissorWidth, (std::uint16_t)d.scissorHeight, UINT16_MAX});
        if (scissored && !clears)
            bgfx::setViewScissor(v, (std::uint16_t)d.scissorX, (std::uint16_t)d.scissorY, (std::uint16_t)d.scissorWidth, (std::uint16_t)d.scissorHeight);
        else
            bgfx::setViewScissor(v);   // none
        std::uint16_t flags = 0;
        if (d.clearColor) flags |= BGFX_CLEAR_COLOR;
        if (d.clearDepth) flags |= BGFX_CLEAR_DEPTH;
        auto to8 = [](float f) { f = f < 0 ? 0 : (f > 1 ? 1 : f); return (std::uint32_t)(f * 255.0f + 0.5f); };
        const std::uint32_t rgba = (to8(d.clear[0]) << 24) | (to8(d.clear[1]) << 16) | (to8(d.clear[2]) << 8) | to8(d.clear[3]);
        bgfx::setViewClear(v, flags, rgba, d.clearDepthValue, 0);
        bgfx::setViewMode(v, d.sequential ? bgfx::ViewMode::Sequential : bgfx::ViewMode::Default);
        float proj[16];
        static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ToDeviceDepth(d.camera ? d.proj : kIdentity, proj, m_caps.homogeneousDepth);
        bgfx::setViewTransform(v, d.camera ? d.view : kIdentity, proj);
        // A view with only a clear must still clear: it gets an empty draw (bgfx::touch) just before the frame runs. Not
        // here: bgfx's touch is a submit, and the uniforms set since the last submit would go to that empty draw and be lost
        // for the draw they were set for.
        m_touch.push_back(v);
        if (view + 1u > m_viewsUsed) m_viewsUsed = view + 1u;
    }

    void SetUniform(UniformHandle u, const float* values, std::uint16_t count) override {
        if (u.Valid() && values) bgfx::setUniform(bgfx::UniformHandle{u.id}, values, count);
    }
    void SetTexture(std::uint8_t stage, UniformHandle sampler, TextureHandle tex, const SamplerDesc& s) override {
        if (sampler.Valid() && tex.Valid())
            bgfx::setTexture(stage, bgfx::UniformHandle{sampler.id}, bgfx::TextureHandle{tex.id}, (std::uint32_t)SamplerFlags(s));
    }
    void SetVertexBuffer(VertexBufferHandle vb, std::uint32_t first, std::uint32_t count) override {
        if (vb.Valid()) bgfx::setVertexBuffer(0, bgfx::VertexBufferHandle{vb.id}, first, count == 0xffffffffu ? UINT32_MAX : count);
    }
    bool SetTransientVertices(const VertexLayout& layout, const void* data, std::uint32_t vertexCount) override {
        const bgfx::VertexLayout bl = ToBgfx(layout);
        if (!data || vertexCount == 0 || bgfx::getAvailTransientVertexBuffer(vertexCount, bl) < vertexCount) return false;
        bgfx::TransientVertexBuffer tvb;
        bgfx::allocTransientVertexBuffer(&tvb, vertexCount, bl);
        std::memcpy(tvb.data, data, (std::size_t)vertexCount * layout.Stride());
        bgfx::setVertexBuffer(0, &tvb);
        Upload((std::uint64_t)vertexCount * layout.Stride());
        return true;
    }
    bool SetTransientInstances(const void* data, std::uint32_t count, std::uint16_t stride) override {
        if (!m_caps.instancing || !data || count == 0 || stride == 0 || (stride % 16) != 0 || stride > 80) return false;
        if (bgfx::getAvailInstanceDataBuffer(count, stride) < count) return false;
        bgfx::InstanceDataBuffer idb;
        bgfx::allocInstanceDataBuffer(&idb, count, stride);
        std::memcpy(idb.data, data, (std::size_t)count * stride);
        bgfx::setInstanceDataBuffer(&idb);
        Upload((std::uint64_t)count * stride);
        return true;
    }
    void SetTransform(const float* model, std::uint16_t count) override {
        if (model && count > 0) bgfx::setTransform(model, count > m_caps.maxTransforms ? m_caps.maxTransforms : count);
    }
    void SetIndexBuffer(IndexBufferHandle ib, std::uint32_t first, std::uint32_t count) override {
        if (ib.Valid()) bgfx::setIndexBuffer(bgfx::IndexBufferHandle{ib.id}, first, count == 0xffffffffu ? UINT32_MAX : count);
    }
    void SetState(const RenderState& s) override { bgfx::setState(StateBits(s)); }
    void Submit(std::uint16_t view, ProgramHandle program) override {
        if (program.id >= m_programs.size() || !m_programs[program.id].used) { bgfx::discard(); return; }
        ScissorFor(view);
        bgfx::submit((bgfx::ViewId)view, m_programs[program.id].program);
        ++m_draws;
    }

    void Frame() override {
        Account(RunFrame());
    }

    bool StartRead(RenderTargetHandle rt) override {
        Target* t = TargetOf(rt);
        if (!t || !bgfx::isValid(t->readback) || t->colorFormat != TextureFormat::RGBA8 || t->asyncPending) return false;
        const bgfx::ViewId copyView = (bgfx::ViewId)(m_caps.maxViews > 0 ? m_caps.maxViews - 1 : 255);   // after every drawing view
        bgfx::TextureRegion dst, src;
        dst.init(t->readback);
        src.init(t->color);
        bgfx::blit(copyView, dst, src);
        t->asyncBuf = std::make_shared<std::vector<std::uint8_t>>((std::size_t)t->width * (std::size_t)t->height * 4u, 0);
        bgfx::TextureRegion rd;
        rd.init(t->readback);
        t->asyncReady = bgfx::read(rd, t->asyncBuf->data());
        t->asyncPending = true;
        ++m_readbacks;
        return true;
    }
    bool FinishRead(RenderTargetHandle rt, std::uint8_t* rgba) override {
        Target* t = TargetOf(rt);
        if (!t || !t->asyncPending || !rgba || m_apiFrame < t->asyncReady) return false;
        t->asyncPending = false;
        const std::size_t row = (std::size_t)t->width * 4u;
        for (int y = 0; y < t->height; ++y) {
            const int sy = m_caps.originBottomLeft ? t->height - 1 - y : y;
            std::memcpy(rgba + (std::size_t)y * row, t->asyncBuf->data() + (std::size_t)sy * row, row);
        }
        return true;
    }

    bool ReadRenderTarget(RenderTargetHandle rt, std::uint8_t* rgba) override {
        m_error.clear();
        Target* t = TargetOf(rt);
        if (!t || !bgfx::isValid(t->readback) || !rgba) { m_error = "not a readable target"; return false; }
        if (t->colorFormat != TextureFormat::RGBA8) { m_error = "only RGBA8 targets are read back"; return false; }
        // The copy goes in the last view, after every view that draws into the target.
        const bgfx::ViewId copyView = (bgfx::ViewId)(m_caps.maxViews > 0 ? m_caps.maxViews - 1 : 255);
        bgfx::TextureRegion dst, src;
        dst.init(t->readback);
        src.init(t->color);
        bgfx::blit(copyView, dst, src);
        const std::size_t bytes = (std::size_t)t->width * (std::size_t)t->height * 4u;
        m_readScratch.assign(bytes, 0);
        bgfx::TextureRegion rd;
        rd.init(t->readback);
        const std::uint32_t ready = bgfx::read(rd, m_readScratch.data());
        ++m_readbacks;
        std::uint32_t now = 0;
        for (int i = 0; i < 4 && now < ready; ++i) { now = RunFrame(); Account(now); }
        if (m_cb.failed) { m_error = m_cb.fatalText; return false; }
        if (now < ready) { m_error = "the read-back did not arrive"; return false; }
        // Rows: bottom first where the API's pictures start at the bottom (OpenGL); our callers want them top-down.
        const std::size_t row = (std::size_t)t->width * 4u;
        for (int y = 0; y < t->height; ++y) {
            const int sy = m_caps.originBottomLeft ? t->height - 1 - y : y;
            std::memcpy(rgba + (std::size_t)y * row, m_readScratch.data() + (std::size_t)sy * row, row);
        }
        return true;
    }

    // Read-back streams (Device.hpp). A buffer is a BLIT_DST | READ_BACK texture: StreamCopy blits the picture into it in
    // this frame's last view; StreamRead queues bgfx::read of it in a later frame whose draws are not submitted yet, so the
    // API's copy (Map / glGetTexImage / a fence wait, run after that frame's draws) has only finished frames before it.
    bool StreamCopy(int stream, RenderTargetHandle rt) override {
        Target* t = TargetOf(rt);
        if (stream < 0 || !t || !bgfx::isValid(t->color) || t->colorFormat != TextureFormat::RGBA8 || !bgfx::isValid(t->readback))
            return false;
        ReadbackStream& s = m_streams[stream];
        StreamBuf* use = nullptr;
        for (StreamBuf& b : s.bufs)   // a free buffer, else the oldest copy not yet being read (it is replaced by a newer one)
            if (b.state == StreamBuf::Free) { use = &b; break; }
        if (!use)
            for (StreamBuf& b : s.bufs)
                if (b.state == StreamBuf::Copied && (!use || b.seq < use->seq)) use = &b;
        if (!use) return false;   // both are being read (the CPU copy has not run yet)
        if (!bgfx::isValid(use->tex) || use->w != t->width || use->h != t->height) {
            if (bgfx::isValid(use->tex)) bgfx::destroy(use->tex);
            use->tex = bgfx::createTexture2D((std::uint16_t)t->width, (std::uint16_t)t->height, false, 1, bgfx::TextureFormat::RGBA8,
                                             BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
            use->w = t->width; use->h = t->height;
            if (!bgfx::isValid(use->tex)) { use->state = StreamBuf::Free; return false; }
        }
        const bgfx::ViewId copyView = (bgfx::ViewId)(m_caps.maxViews > 0 ? m_caps.maxViews - 1 : 255);   // after every drawing view
        bgfx::TextureRegion dst, src;
        dst.init(use->tex);
        src.init(t->color);
        bgfx::blit(copyView, dst, src);
        use->state = StreamBuf::Copied;
        use->copiedIn = m_apiFrame;   // the frame being submitted (bgfx::frame returned its number)
        use->seq = ++s.seq;
        return true;
    }
    std::uint32_t StreamRead(int stream) override {
        auto own = m_streams.find(stream);
        if (own == m_streams.end()) return 0;
        bool due = false;
        for (const StreamBuf& b : own->second.bufs) due = due || (b.state == StreamBuf::Copied && b.copiedIn < m_apiFrame);
        if (!due) return 0;
        std::uint32_t queued = 0;
        for (auto& kv : m_streams)
            for (StreamBuf& b : kv.second.bufs) {
                if (b.state != StreamBuf::Copied || b.copiedIn >= m_apiFrame) continue;
                b.data.resize((std::size_t)b.w * (std::size_t)b.h * 4u);
                bgfx::TextureRegion rd;
                rd.init(b.tex);
                const std::uint32_t ready = bgfx::read(rd, b.data.data());
#if BGFX_CONFIG_MULTITHREADED
                b.arrives = ready;
#else
                // Single-threaded (this build): bgfx runs the read inside the bgfx::frame call that submits it, which returns
                // ready - 1; ready itself is the multi-threaded promise, one frame later.
                b.arrives = ready - 1;
#endif
                b.state = StreamBuf::Reading;
                ++queued;
                ++m_streamReads;
            }
        return queued;
    }
    bool StreamLatest(int stream, std::uint8_t* rgba, int w, int h) override {
        auto it = m_streams.find(stream);
        if (it == m_streams.end() || !rgba) return false;
        const ReadbackStream& s = it->second;
        if (!s.haveLatest || s.lw != w || s.lh != h) return false;
        const std::size_t row = (std::size_t)w * 4u;
        for (int y = 0; y < h; ++y) {   // rows top-down (OpenGL's pictures start at the bottom)
            const int sy = m_caps.originBottomLeft ? h - 1 - y : y;
            std::memcpy(rgba + (std::size_t)y * row, s.latest.data() + (std::size_t)sy * row, row);
        }
        return true;
    }
    void StreamDrop(int stream) override {
        auto it = m_streams.find(stream);
        if (it == m_streams.end()) return;
        for (StreamBuf& b : it->second.bufs) {
            if (b.state == StreamBuf::Reading)   // bgfx still writes it: keep the memory until that frame has run
                m_lateReads.push_back({b.arrives, std::make_shared<std::vector<std::uint8_t>>(std::move(b.data))});
            if (bgfx::isValid(b.tex)) bgfx::destroy(b.tex);
        }
        m_streams.erase(it);
    }

    FrameStats LastFrame() const override { return m_last; }
    void SetProfiling(bool on) override {
        m_profiling = on;
        bgfx::setDebug(on ? BGFX_DEBUG_PROFILER : BGFX_DEBUG_NONE);
    }
    bool GpuTime(std::uint64_t apiFrame, double& ms) const override {
        for (const GpuResult& r : m_gpuRing)
            if (r.frame == apiFrame && r.frame != 0) { ms = r.ms; return true; }
        return false;
    }

private:
    // The next draw's scissor when its view keeps one per draw (SetView). bgfx stores a frame's rectangles in a table of
    // limited size, so the view's rectangle goes in once a frame and its other draws name that entry.
    void ScissorFor(std::uint16_t view) {
        for (DrawScissor& ds : m_drawScissor) {
            if (ds.view != view) continue;
            if (ds.cache == UINT16_MAX) ds.cache = bgfx::setScissor(ds.x, ds.y, ds.w, ds.h);
            else bgfx::setScissor(ds.cache);
            return;
        }
    }
    std::uint32_t RunFrame() {
        for (const bgfx::ViewId v : m_touch) bgfx::touch(v);
        m_touch.clear();
        if (m_gl) m_guard.Enter();
        const std::uint32_t n = bgfx::frame();
        if (m_gl) m_guard.Leave();
        for (DrawScissor& ds : m_drawScissor) ds.cache = UINT16_MAX;   // bgfx's table of rectangles is per frame
        m_apiFrame = n;
        for (std::size_t i = 0; i < m_lateReads.size();)
            if (m_lateReads[i].first <= n) { m_lateReads[i] = m_lateReads.back(); m_lateReads.pop_back(); } else ++i;
        for (auto& kv : m_streams)   // read-back streams: the copies that arrived become the stream's newest picture
            for (StreamBuf& b : kv.second.bufs) {
                if (b.state != StreamBuf::Reading || b.arrives > n) continue;
                ReadbackStream& s = kv.second;
                if (!s.haveLatest || b.seq > s.latestSeq) {
                    s.latest.swap(b.data);
                    s.lw = b.w; s.lh = b.h; s.latestSeq = b.seq; s.haveLatest = true;
                }
                b.state = StreamBuf::Free;
            }
        return n;
    }
    void Shutdown() {
        if (m_gl) m_guard.Enter();
        bgfx::shutdown();
    }
    struct Target {
        bool used = false;
        bool present = false;   // a window's swap chain or the host's texture (drawn without a read-back)
        bool borrowedColor = false;   // `color` is a cube's (CubeFaceTarget): not destroyed with the target
        bool borrowedDepth = false;   // `depth` is another target's (RenderTargetDesc::depthOf): not destroyed with this one
        int width = 0, height = 0, samples = 1;
        TextureFormat colorFormat = TextureFormat::RGBA8;
        bgfx::FrameBufferHandle fb = BGFX_INVALID_HANDLE;
        bgfx::TextureHandle color = BGFX_INVALID_HANDLE, depth = BGFX_INVALID_HANDLE, readback = BGFX_INVALID_HANDLE;
        // StartRead / FinishRead: bgfx writes the picture into asyncBuf when it runs API frame asyncReady.
        std::shared_ptr<std::vector<std::uint8_t>> asyncBuf;
        std::uint32_t asyncReady = 0;
        bool asyncPending = false;
    };
    // A read-back stream (StreamCopy / StreamRead / StreamLatest): two buffers, so a new copy never waits for the read of
    // the one before it.
    struct StreamBuf {
        enum State : std::uint8_t { Free, Copied, Reading };
        bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
        int w = 0, h = 0;
        State state = Free;
        std::uint32_t copiedIn = 0;   // the API frame whose views copied the picture in
        std::uint32_t arrives = 0;    // the API frame after which bgfx has written `data`
        std::uint64_t seq = 0;        // the stream's copy number (the newest arrived one is shown)
        std::vector<std::uint8_t> data;
    };
    struct ReadbackStream {
        StreamBuf bufs[2];
        std::vector<std::uint8_t> latest;   // the newest arrived picture, in the API's row order
        int lw = 0, lh = 0;
        bool haveLatest = false;
        std::uint64_t seq = 0, latestSeq = 0;
    };
    struct Program {
        bool used = false;
        bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
        std::unordered_map<std::string, bgfx::UniformHandle> uniforms;
    };
    RenderTargetHandle AddTarget(Target t) {
        t.used = true;
        for (std::size_t i = 0; i < m_targets.size(); ++i)
            if (!m_targets[i].used) { m_targets[i] = t; return RenderTargetHandle{(std::uint16_t)i}; }
        m_targets.push_back(t);
        return RenderTargetHandle{(std::uint16_t)(m_targets.size() - 1)};
    }
    Target* TargetOf(RenderTargetHandle h) {
        return h.id < m_targets.size() && m_targets[h.id].used ? &m_targets[h.id] : nullptr;
    }
    static void FreeTarget(Target& t) {
        if (bgfx::isValid(t.fb)) bgfx::destroy(t.fb);
        if (bgfx::isValid(t.color) && !t.borrowedColor) bgfx::destroy(t.color);
        if (bgfx::isValid(t.depth) && !t.borrowedDepth) bgfx::destroy(t.depth);
        if (bgfx::isValid(t.readback)) bgfx::destroy(t.readback);
        t.fb = BGFX_INVALID_HANDLE; t.color = t.depth = t.readback = BGFX_INVALID_HANDLE;
    }
    // A program's uniform handles, with the declared types and counts (bgfx then finds them by name).
    bool MakeUniforms(const std::vector<UniformDecl>& decls, Program& p) {
        for (const UniformDecl& u : decls) {
            const bgfx::UniformType::Enum t = IsSampler(u.type) ? bgfx::UniformType::Sampler
                                            : u.type == UniformType::Mat4 ? bgfx::UniformType::Mat4 : bgfx::UniformType::Vec4;
            const bgfx::UniformHandle uh = bgfx::createUniform(u.name.c_str(), t, IsSampler(u.type) ? 1 : u.count);
            if (!bgfx::isValid(uh)) { FreeProgram(p); m_error = "out of uniform handles"; return false; }
            p.uniforms[u.name] = uh;
        }
        return true;
    }
    // A linked program kept in the table. Shader compile errors surface when bgfx runs the creation (the next frame): one
    // is run now so a broken program is reported here, not in the middle of a scene.
    ProgramHandle KeepProgram(Program&& p, const std::string& name) {
        if (!bgfx::isValid(p.program)) { FreeProgram(p); m_error = std::string("program '") + name + "': bgfx refused to link it"; return {}; }
        RunFrame();
        if (m_cb.failed) { m_error = m_cb.fatalText; FreeProgram(p); return {}; }
        p.used = true;
        for (std::size_t i = 0; i < m_programs.size(); ++i)
            if (!m_programs[i].used) { m_programs[i] = std::move(p); return ProgramHandle{(std::uint16_t)i}; }
        m_programs.push_back(std::move(p));
        return ProgramHandle{(std::uint16_t)(m_programs.size() - 1)};
    }
    static void FreeProgram(Program& p) {
        if (bgfx::isValid(p.program)) bgfx::destroy(p.program);
        for (auto& kv : p.uniforms) bgfx::destroy(kv.second);
        p.uniforms.clear();
        p.program = BGFX_INVALID_HANDLE;
    }
    void Upload(std::uint64_t bytes) { ++m_uploads; m_uploadBytes += bytes; }
    // After each bgfx frame: the counts of a frame that drew something (the read-back's extra frames draw nothing and
    // keep the drawing frame's numbers), the API's own statistics, and the GPU timer's newest answer.
    void Account(std::uint32_t apiFrame) {
        const bgfx::Stats* st = bgfx::getStats();
        if (m_draws || m_viewsUsed) {
            m_last.draws = m_draws; m_last.views = m_viewsUsed;
            m_last.apiFrame = apiFrame;
            m_last.uploads = m_uploads; m_last.uploadBytes = m_uploadBytes; m_last.readbacks = m_readbacks;
            m_last.streamReads = m_streamReads;
            m_last.presents = m_presents;
            if (st) {
                m_last.triangles = st->numPrims[bgfx::Topology::TriList] + st->numPrims[bgfx::Topology::TriStrip];
                m_last.blits = st->numBlit;
                m_last.cpuMs = st->cpuTimerFreq > 0 ? (double)(st->cpuTimeEnd - st->cpuTimeBegin) * 1000.0 / (double)st->cpuTimerFreq : 0.0;
                const std::int64_t tex = st->textureMemoryUsed, rt = st->rtMemoryUsed;
                m_last.textureBytes = tex >= 0 && rt >= 0 ? tex + rt : -1;
            }
            m_uploads = 0; m_uploadBytes = 0; m_readbacks = 0; m_streamReads = 0; m_presents = 0;
            // Per view (bgfx's profiler): CPU submit time and the GPU time its timer query last answered.
            m_last.viewTimes.clear();
            if (m_profiling && st) {
                for (std::uint16_t i = 0; i < st->numViewStats; ++i) {
                    const bgfx::ViewStats& vs = st->viewStats[i];
                    ViewTiming vt;
                    vt.view = vs.view;
                    vt.cpuMs = st->cpuTimerFreq > 0 ? (double)(vs.cpuTimeEnd - vs.cpuTimeBegin) * 1000.0 / (double)st->cpuTimerFreq : 0.0;
                    if (st->gpuTimerFreq > 0 && vs.gpuTimeEnd > vs.gpuTimeBegin)
                        vt.gpuMs = (double)(vs.gpuTimeEnd - vs.gpuTimeBegin) * 1000.0 / (double)st->gpuTimerFreq;
                    m_last.viewTimes.push_back(vt);
                }
            }
        }
        if (st && st->gpuTimerFreq > 0 && st->gpuTimeEnd > st->gpuTimeBegin) {
            m_last.gpuMs = (double)(st->gpuTimeEnd - st->gpuTimeBegin) * 1000.0 / (double)st->gpuTimerFreq;
            m_last.gpuFrame = st->gpuFrameNum;
            m_caps.gpuTiming = true;
            m_gpuRing[m_gpuNext % kGpuRing] = {st->gpuFrameNum, m_last.gpuMs};
            ++m_gpuNext;
        }
        ++m_last.frame;
        m_draws = 0; m_viewsUsed = 0;
    }

    Callback m_cb;
    GlContextGuard m_guard;
    bool m_gl = false;
    Caps m_caps;
    bool m_started = false;
    std::string m_error;
    std::vector<Target> m_targets;
    std::unordered_map<std::uint16_t, int> m_cubeSizes;   // cube render targets (CreateCubeTarget): their face size
    std::vector<Program> m_programs;
    std::unordered_map<std::uint16_t, bool> m_index32;
    std::vector<std::uint8_t> m_readScratch;
    std::uint32_t m_draws = 0, m_viewsUsed = 0, m_uploads = 0, m_readbacks = 0, m_presents = 0;
    ComputeCaps m_compute;
    std::unordered_map<std::uint16_t, std::uint16_t> m_computeRecord;   // compute buffer -> vec4s per record
    std::uint32_t m_apiFrame = 0;   // the number bgfx::frame returned last
    std::vector<std::pair<std::uint32_t, std::shared_ptr<std::vector<std::uint8_t>>>> m_lateReads;   // destroyed targets' reads in flight
    std::unordered_map<int, ReadbackStream> m_streams;   // read-back streams by the host's id
    std::uint32_t m_streamReads = 0;
    bool m_shared = false, m_swapChains = false, m_profiling = false;
    std::vector<bgfx::ViewId> m_touch;   // views set this frame (touched just before bgfx::frame so their clears run)
    struct DrawScissor { bgfx::ViewId view; std::uint16_t x, y, w, h, cache; };   // cache: bgfx's entry this frame, UINT16_MAX none yet
    std::vector<DrawScissor> m_drawScissor;   // views whose scissor goes with each draw (they clear: SetView); kept like bgfx keeps a view
    std::uint64_t m_uploadBytes = 0;
    struct GpuResult { std::uint64_t frame = 0; double ms = 0.0; };
    static constexpr std::size_t kGpuRing = 16;
    GpuResult m_gpuRing[kGpuRing];
    std::size_t m_gpuNext = 0;
    FrameStats m_last;
};

} // namespace

std::unique_ptr<Device> CreateBgfxDevice(Backend b, std::string* why, const DeviceOptions& options) {
    if (b == Backend::Software || b == Backend::Auto || b == Backend::Count) { if (why) *why = "not a bgfx backend"; return nullptr; }
    if (!BackendCompiled(b)) { if (why) *why = std::string(BackendName(b)) + " is not in this build"; return nullptr; }
    bool expected = false;
    if (!g_deviceAlive.compare_exchange_strong(expected, true)) {
        if (why) *why = "another OkayRenderer device is running (bgfx allows one per process)";
        return nullptr;
    }
#if BGFX_CONFIG_MULTITHREADED
    bgfx::renderFrame();   // a bgfx built with its render thread: this thread renders (single-threaded use)
#endif
    auto dev = std::make_unique<BgfxDevice>();
    if (!dev->Start(b, why, options)) { dev.reset(); g_deviceAlive = false; return nullptr; }
    return dev;
}

bool BackendCompiled(Backend b) {
    switch (b) {
        case Backend::Software:   return true;
#if defined(OKAY_RENDERER_HAS_BGFX)
        case Backend::Noop:       return true;
        case Backend::Direct3D11: return BGFX_CONFIG_RENDERER_DIRECT3D11 != 0;
        case Backend::Direct3D12: return BGFX_CONFIG_RENDERER_DIRECT3D12 != 0;
        case Backend::Vulkan:     return BGFX_CONFIG_RENDERER_VULKAN != 0;
        case Backend::OpenGL:     return BGFX_CONFIG_RENDERER_OPENGL != 0 || BGFX_CONFIG_RENDERER_OPENGLES != 0;
        case Backend::Metal:      return BGFX_CONFIG_RENDERER_METAL != 0;
#endif
        default:                  return false;
    }
}

} // namespace okr
} // namespace okay
