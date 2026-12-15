// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer: choosing the backend, falling back to the CPU software renderer, and drawing a scene
// (okay/Render/OkayRenderer/OkayRenderer.hpp, docs/rendering/okay_renderer.md). No graphics API here: the device comes
// from CreateBgfxDevice (engine/src/Render/OkayRenderer/bgfx/), the software path is RenderMeshesSS.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"

#include "okay/Core/Log.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#if defined(__APPLE__)
#   include <TargetConditionals.h>
#endif

namespace okay {
namespace okr {

const char* BackendName(Backend b) {
    switch (b) {
        case Backend::Auto:       return "auto";
        case Backend::Direct3D11: return "Direct3D 11";
        case Backend::Direct3D12: return "Direct3D 12";
        case Backend::Vulkan:     return "Vulkan";
        case Backend::OpenGL:     return "OpenGL";
        case Backend::Metal:      return "Metal";
        case Backend::Software:   return "software";
        case Backend::Noop:       return "noop";
        default:                  return "?";
    }
}

const char* ShaderLanguageName(ShaderLanguage l) {
    switch (l) {
        case ShaderLanguage::Glsl430: return "GLSL 4.30";
        case ShaderLanguage::Hlsl5:   return "HLSL 5";
        case ShaderLanguage::SpirV:   return "SPIR-V";
        case ShaderLanguage::Msl:     return "MSL";
        default:                      return "no shader language";
    }
}

bool ParseBackend(const char* text, Backend& out) {
    if (!text) return false;
    std::string s;
    for (const char* p = text; *p; ++p) if (!std::isspace((unsigned char)*p)) s += (char)std::tolower((unsigned char)*p);
    struct Name { const char* n; Backend b; };
    static const Name kNames[] = {
        {"auto", Backend::Auto},       {"d3d11", Backend::Direct3D11}, {"direct3d11", Backend::Direct3D11},
        {"d3d12", Backend::Direct3D12}, {"direct3d12", Backend::Direct3D12}, {"vulkan", Backend::Vulkan}, {"vk", Backend::Vulkan},
        {"gl", Backend::OpenGL},       {"opengl", Backend::OpenGL},    {"gles", Backend::OpenGL},
        {"metal", Backend::Metal},     {"software", Backend::Software}, {"cpu", Backend::Software},
        {"noop", Backend::Noop},       {"none", Backend::Noop},
    };
    for (const Name& n : kNames) if (s == n.n) { out = n.b; return true; }
    return false;
}

Os CurrentOs() {
#if defined(__EMSCRIPTEN__)
    return Os::Web;
#elif defined(__ANDROID__)
    return Os::Android;
#elif defined(_WIN32)
    return Os::Windows;
#elif defined(__APPLE__)
#   if TARGET_OS_IPHONE
    return Os::IOS;
#   else
    return Os::MacOS;
#   endif
#elif defined(__linux__)
    return Os::Linux;
#else
    return Os::Other;
#endif
}

std::vector<Backend> AutoOrder(Os os) {
    switch (os) {
        // Direct3D 11 first: the most widely working API on Windows; 12 and Vulkan next; OpenGL last (drivers vary most).
        case Os::Windows: return {Backend::Direct3D11, Backend::Direct3D12, Backend::Vulkan, Backend::OpenGL};
        // OpenGL first on Linux: the scene program has GLSL today; Vulkan's (SPIR-V) is not written yet.
        case Os::Linux:   return {Backend::OpenGL, Backend::Vulkan};
        case Os::MacOS:
        case Os::IOS:     return {Backend::Metal};
        case Os::Android: return {Backend::OpenGL, Backend::Vulkan};
        case Os::Web:     return {Backend::OpenGL};
        default:          return {Backend::OpenGL};
    }
}

std::vector<Backend> CandidateOrder(Backend requested, Os os) {
    std::vector<Backend> out;
    if (requested == Backend::Noop) return {Backend::Noop};
    if (requested == Backend::Software) return {Backend::Software};
    if (requested == Backend::Auto) out = AutoOrder(os);
    else out.push_back(requested);
    out.push_back(Backend::Software);
    return out;
}

std::string CheckCaps(const Caps& caps) {
    if (caps.backend == Backend::Noop) return {};   // draws nothing: nothing to check
    if (caps.maxTextureSize < 2048) return "textures up to " + std::to_string(caps.maxTextureSize) + " pixels (2048 needed)";
    // Shadow views 0..67 (4 cascades, up to 64 local tiles), the colour pass, the linear depth, up to 22 post passes and the
    // occluders, present and read-back views at the end (SceneRenderer.hpp).
    if (caps.maxViews < 128) return "only " + std::to_string(caps.maxViews) + " views (128 needed)";
    if (caps.maxTextureSamplers < 4) return "fewer than 4 texture samplers";
    // The scene programs (assets/shaders/okr) are compiled for the backend when the renderer starts: GLSL, SPIR-V and MSL by
    // our own compiler everywhere, Direct3D bytecode only where D3DCompile exists (ShaderCompile.hpp).
    std::string why;
    if (caps.shaderLanguage == ShaderLanguage::None) return "the device takes no shader language";
    if (!BackendShadersAvailable(caps.backend, false, &why)) return "no scene programs for " + std::string(BackendName(caps.backend)) + ": " + why;
    return {};
}

#if !defined(OKAY_RENDERER_HAS_BGFX)
// A build without bgfx (OKAY_RENDERER_BGFX=OFF): only the software renderer exists.
std::unique_ptr<Device> CreateBgfxDevice(Backend b, std::string* why, const DeviceOptions&) {
    if (why) *why = std::string(BackendName(b)) + ": this build has no bgfx (OKAY_RENDERER_BGFX=OFF)";
    return nullptr;
}
bool BackendCompiled(Backend b) { return b == Backend::Software; }
#endif

std::string Choice::Summary() const {
    std::string s = std::string("OkayRenderer: ") + BackendName(active) + " (asked: " + BackendName(requested) + " from " + requestedFrom;
    if (!badRequest.empty()) s += "; OKAY_RENDERER=\"" + badRequest + "\" is not a backend, so auto";
    for (const Attempt& a : attempts) s += std::string("; ") + BackendName(a.backend) + ": " + a.result;
    return s + ")";
}

// The GPU timer of a device (Debug/GpuTimer.hpp): one whole-frame time per RenderScene, from the API's timer queries
// (bgfx's frame timer), handed out once the device has it. Scopes are not timed one by one (bgfx times whole frames
// unless its profiler is on); each frame reports its total only.
class OkayRenderer::FrameTimer final : public GpuTimer {
public:
    explicit FrameTimer(Device& d) : m_dev(d) {}
    const char* Name() const override { return "okayrenderer"; }
    bool IsHardware() const override { return true; }
    void SetEnabled(bool on) override { m_on = on; if (!on) m_pending.clear(); }
    bool Enabled() const override { return m_on; }
    void BeginFrame() override { if (m_on) ++m_frame; }
    void BeginScope(const char*) override {}
    void EndScope() override {}
    void EndFrame() override {
        if (!m_on) return;
        m_pending.push_back({m_frame, m_dev.LastFrame().apiFrame});
        if (m_pending.size() > 16) m_pending.erase(m_pending.begin());   // never answered (no timer): forget it
    }
    bool Poll(GpuFrameTiming& out) override {
        for (std::size_t i = 0; i < m_pending.size(); ++i) {
            double ms = 0.0;
            if (!m_dev.GpuTime(m_pending[i].second, ms)) continue;
            out = GpuFrameTiming{};
            out.frame = m_pending[i].first;
            out.totalMs = ms;
            out.fromHardware = true;
            m_pending.erase(m_pending.begin(), m_pending.begin() + (std::ptrdiff_t)i + 1);   // older ones will not come
            return true;
        }
        return false;
    }
private:
    Device& m_dev;
    bool m_on = true;
    std::uint64_t m_frame = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> m_pending;   // (timer frame, API frame)
};

GpuTimer* OkayRenderer::HardwareTimer() {
    if (!m_device || m_device->GetCaps().backend == Backend::Noop) return nullptr;
    if (!m_timer) m_timer = std::make_unique<FrameTimer>(*m_device);
    return m_timer.get();
}

struct OkayRenderer::SoftState {
    Raster raster;
    std::vector<std::uint32_t> down;
};

std::unique_ptr<OkayRenderer> OkayRenderer::Create(const Config& cfg) {
    std::unique_ptr<OkayRenderer> r(new OkayRenderer());
    Choice& ch = r->m_choice;
    ch.requested = cfg.backend;
    ch.requestedFrom = cfg.backend == Backend::Auto ? "default" : "config";
    if (cfg.readEnvironment) {
        if (const char* e = std::getenv("OKAY_RENDERER")) {
            if (*e) {
                Backend b;
                if (ParseBackend(e, b)) { ch.requested = b; ch.requestedFrom = "OKAY_RENDERER"; }
                else { ch.requested = Backend::Auto; ch.requestedFrom = "OKAY_RENDERER"; ch.badRequest = e; }
            }
        }
    }
    DeviceOptions devOpt = cfg.device;
    if (cfg.readEnvironment) {
        // OKAY_RENDERER_ADAPTER=warp: Direct3D on Windows' software adapter (CI runners have no GPU; DeviceOptions).
        if (const char* a = std::getenv("OKAY_RENDERER_ADAPTER")) {
            std::string v(a);
            for (char& c : v) c = (char)std::tolower((unsigned char)c);
            if (v == "warp" || v == "software") { devOpt.softwareAdapter = true; ch.requestedFrom += ", WARP from OKAY_RENDERER_ADAPTER"; }
        }
    }
    std::vector<Backend> order = CandidateOrder(ch.requested, CurrentOs());
    if (!cfg.allowSoftwareFallback && order.size() > 1 && order.back() == Backend::Software) order.pop_back();
    r->m_allowSoftware = cfg.allowSoftwareFallback;
    for (Backend b : order) {
        if (b == Backend::Software) { ch.active = Backend::Software; ch.attempts.push_back({b, "ok"}); break; }
        std::string why;
        std::unique_ptr<Device> dev = CreateBgfxDevice(b, &why, devOpt);
        if (!dev) { ch.attempts.push_back({b, why}); continue; }
        const std::string capsWhy = CheckCaps(dev->GetCaps());
        if (!capsWhy.empty()) { ch.attempts.push_back({b, "started, but " + capsWhy}); continue; }
        auto scene = std::make_unique<SceneRenderer>(*dev);
        if (!scene->Init()) { ch.attempts.push_back({b, "started, but the scene program failed: " + scene->Error()}); continue; }
        const Caps& c = dev->GetCaps();
        ch.attempts.push_back({b, std::string("ok (") + c.rendererName + ", " + c.adapter + (c.softwareRasterizer ? ", a CPU rasterizer" : "") + ")"});
        ch.active = b;
        r->m_scene = std::move(scene);
        r->m_device = std::move(dev);
        break;
    }
    if (!r->m_device && ch.active != Backend::Software) ch.active = Backend::Software;   // allowSoftwareFallback off and nothing worked
    Log::Info("[OkayRenderer] ", ch.Summary());
    return r;
}

OkayRenderer::~OkayRenderer() {
    if (m_timer && ActiveGpuTimer() == m_timer.get()) SetActiveGpuTimer(nullptr);
    m_timer.reset();
    if (m_device && m_present.Valid()) m_device->Destroy(m_present);
    m_scene.reset();    // its resources go before the device
    m_device.reset();
}

void OkayRenderer::DropToSoftware(const std::string& why) {
    m_fallbackWhy = why;
    Log::Warning("[OkayRenderer] ", BackendName(m_choice.active), " failed (", why, "); using the software renderer from now on");
    m_choice.attempts.push_back({m_choice.active, "failed while drawing: " + why});
    if (m_timer && ActiveGpuTimer() == m_timer.get()) SetActiveGpuTimer(nullptr);
    m_timer.reset();
    m_scene.reset();
    m_device.reset();
    m_present = RenderTargetHandle{};
    m_choice.active = Backend::Software;
}

bool OkayRenderer::SupportsGpuSkinning() const { return m_scene && m_device && m_scene->SupportsGpuSkinning(); }
int OkayRenderer::GpuSkinJoints() const { return m_scene ? m_scene->GpuSkinJoints() : 0; }

void OkayRenderer::SetDrawParticles(bool on) {
    m_drawParticles = on;
    if (m_scene) m_scene->SetDrawParticles(on);
}

void OkayRenderer::SetReadbackStream(int id) {
    if (m_scene) m_scene->SetReadbackStream(id);
}

const std::uint32_t* OkayRenderer::RenderScene(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h,
                                               const float clear[4], const GameObject* ignore, int samples) {
    if (w <= 0 || h <= 0) return nullptr;
    const float zero[4] = {0, 0, 0, 0};
    if (!clear) clear = zero;
    m_pixels.resize((std::size_t)w * (std::size_t)h);   // every path below writes all of it (no clearing pass of its own)
    if (m_scene && m_device) {
        m_scene->SetDrawParticles(m_drawParticles);
        GpuTimer* timer = ActiveGpuTimer();
        if (timer) timer->BeginFrame();
        const bool ok = m_scene->Render(scene, vp, eye, w, h, clear, ignore, reinterpret_cast<std::uint8_t*>(m_pixels.data()), samples);
        if (timer) timer->EndFrame();
        if (ok) {
            ++m_gpuFrames;
            return m_pixels.data();
        }
        DropToSoftware(m_scene->Error().empty() ? std::string("the frame failed") : m_scene->Error());
    }
    if (!m_allowSoftware) return nullptr;   // no device and no CPU fallback wanted: the caller draws another way
    if (!m_soft) m_soft = std::make_unique<SoftState>();
    const std::uint32_t* px = RenderMeshesSS(m_soft->raster, m_soft->down, scene, vp, eye, w, h, 1, ignore);
    ++m_softFrames;
    if (!px) { std::fill(m_pixels.begin(), m_pixels.end(), 0u); return m_pixels.data(); }
    std::memcpy(m_pixels.data(), px, m_pixels.size() * 4u);
    if (clear[3] > 0.0f) {   // the software pass leaves untouched pixels transparent; put the background under them
        std::uint8_t* p = reinterpret_cast<std::uint8_t*>(m_pixels.data());
        for (std::size_t i = 0; i < m_pixels.size(); ++i, p += 4) {
            const float a = p[3] / 255.0f;
            for (int k = 0; k < 3; ++k) p[k] = (std::uint8_t)std::min(255.0f, p[k] + clear[k] * 255.0f * (1.0f - a) + 0.5f);
            p[3] = (std::uint8_t)std::min(255.0f, p[3] + clear[3] * 255.0f * (1.0f - a) + 0.5f);
        }
    }
    return m_pixels.data();
}

bool OkayRenderer::PresentScene(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                                const PresentTarget& to, const GameObject* ignore, int samples) {
    if (w <= 0 || h <= 0 || !m_scene || !m_device) return false;
    const bool window = to.kind == PresentTarget::Kind::Window;
    if (window ? !to.window : !to.texture) return false;
    // The target is kept while the window (or texture) and the size stay the same.
    if (!m_present.Valid() || m_presentW != w || m_presentH != h ||
        (window ? m_presentWindow != to.window || m_presentTexture != 0 : m_presentTexture != to.texture || m_presentWindow)) {
        if (m_present.Valid()) m_device->Destroy(m_present);
        m_present = window ? m_device->CreateWindowTarget(to.window, w, h) : m_device->CreateHostTarget(to.texture, w, h);
        m_presentWindow = window ? to.window : nullptr;
        m_presentTexture = window ? 0 : to.texture;
        m_presentW = w; m_presentH = h;
        if (!m_present.Valid()) {
            static bool told = false;   // once: the host keeps reading frames back
            if (!told) { told = true; Log::Warning("[OkayRenderer] no read-back-free target here: ", m_device->LastError(), " (frames are read back)"); }
            return false;
        }
    }
    const float zero[4] = {0, 0, 0, 0};
    m_scene->SetDrawParticles(m_drawParticles);
    GpuTimer* timer = ActiveGpuTimer();
    if (timer) timer->BeginFrame();
    const bool ok = m_scene->RenderTo(scene, vp, eye, w, h, clear ? clear : zero, ignore, m_present,
                                      !window && to.topRowFirst && m_device->GetCaps().originBottomLeft, samples);
    if (timer) timer->EndFrame();
    if (ok) { ++m_gpuFrames; return true; }
    if (m_device->Failed()) DropToSoftware(m_scene->Error().empty() ? std::string("the frame failed") : m_scene->Error());
    return false;
}

std::string OkayRenderer::FrameLabel() const {
    if (m_device) {
        const Caps& c = m_device->GetCaps();
        return std::string("OkayRenderer: ") + c.rendererName + (c.softwareRasterizer ? " (CPU rasterizer)" : " (GPU)");
    }
    return FellBack() ? "OkayRenderer: software (CPU; the GPU backend failed)" : "OkayRenderer: software (CPU)";
}

namespace {
// Never destroyed by a static destructor: the holder is made once and kept. The editor and the player call ShutdownShared() in
// their own shutdown. A destructor at program exit would run bgfx::shutdown after bx's function-local statics (its allocator
// mutex) were destroyed, and EnterCriticalSection on that mutex crashed the editor on close (2.904.0.744). If a program forgets
// ShutdownShared, the renderer is simply left for the OS to free.
std::unique_ptr<OkayRenderer>& Shared() { static auto* r = new std::unique_ptr<OkayRenderer>(); return *r; }
}

// Stage 2 (docs/rendering/okay_renderer.md, "On by default"): whether the editor and the player draw through OkayRenderer
// when OKAY_RENDERER is not set. OKAY_RENDERER=legacy brings the old renderers back: a TEMPORARY opt-in, removed when
// OkayRenderer is finished (the finish line: docs/rendering/okay_renderer.md, "Deleting the old backends").
constexpr bool kOnByDefault = true;

bool OnByDefault() { return kOnByDefault; }

namespace {
bool AsksForLegacy(const char* e) {
    std::string v(e);
    for (char& c : v) c = (char)std::tolower((unsigned char)c);
    return v == "legacy" || v == "old" || v == "off" || v == "0";
}
}

bool LegacyRequested() {
    const char* e = std::getenv("OKAY_RENDERER");
    return e && *e && AsksForLegacy(e);
}

bool RendererWanted() {
    if (LegacyRequested()) {
        static bool warned = false;   // once per process: the old renderers are a temporary opt-in
        if (!warned) {
            warned = true;
            Log::Warning("[OkayRenderer] OKAY_RENDERER=legacy: the old renderers draw. This switch is temporary and is removed "
                         "when OkayRenderer is finished (docs/rendering/okay_renderer.md, \"Deleting the old backends\").");
        }
        return false;
    }
    return kOnByDefault;
}

Config EnvironmentConfig() {
    // The owner (2026-12-05): "i just want our main renderer no fall back". OkayRenderer always draws: on its GPU device,
    // or, when no GPU backend starts (or one fails while drawing), on its own software backend. Never on the old
    // GL / Direct3D renderers (only OKAY_RENDERER=legacy, a temporary opt-in, gives those).
    Config cfg;
    cfg.allowSoftwareFallback = true;
    return cfg;
}

OkayRenderer* FromEnvironment(const DeviceOptions& host) {
    if (!RendererWanted()) return nullptr;
    std::unique_ptr<OkayRenderer>& r = Shared();
    if (!r) {
        Config cfg = EnvironmentConfig();
        cfg.device = host;
        r = OkayRenderer::Create(cfg);
    }
    return r.get();
}

void ShutdownShared() { Shared().reset(); }

} // namespace okr
} // namespace okay
