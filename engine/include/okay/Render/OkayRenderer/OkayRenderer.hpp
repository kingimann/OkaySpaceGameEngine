#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer: the one rendering system, built on bgfx (docs/rendering/okay_renderer.md).
//
// OkayRenderer::Create picks the graphics API (Backend) for this machine, starts a Device on it and, when that cannot
// work, falls back to our CPU software renderer, so the 3D view always shows something. RenderScene draws a Scene the
// way the old renderers' RenderToPixels did (w*h RGBA8, rows top-down), on the device or on the CPU.
//
// Choosing the backend:
//   1. the request: OKAY_RENDERER=d3d11|d3d12|vulkan|gl|metal|software|noop|auto (environment), else Config::backend;
//   2. Auto tries, per OS: Windows Direct3D 11, Direct3D 12, Vulkan, OpenGL; Linux OpenGL, Vulkan; macOS/iOS Metal;
//      web and Android OpenGL (ES); then the software renderer. A named backend is tried alone, then software;
//   3. a backend counts as working only when the API starts, its capabilities are enough (CheckCaps) and the scene
//      program builds on it. The report (Choice) says what was asked, tried and why each one was refused.
//
// OkayRenderer is the one renderer (owner, 2026-12-05: "i just want our main renderer no fall back"): the editor and the
// player draw through it, on its GPU device or its own software backend, never on the old renderers (only the temporary
// OKAY_RENDERER=legacy opt-in gives those, until OkayRenderer is finished).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okay {

class Scene;
class GameObject;
class GpuTimer;

namespace okr {

class SceneRenderer;

enum class Os : std::uint8_t { Windows, Linux, MacOS, IOS, Android, Web, Other };
Os CurrentOs();

/// The order Auto tries backends in on `os`, without Software (always last).
std::vector<Backend> AutoOrder(Os os);
/// The backends to try for a request on `os`, in order; always ends with Software unless the request is Noop.
std::vector<Backend> CandidateOrder(Backend requested, Os os);
/// True when this build has the backend (compiled in for this OS). Software is always there.
bool BackendCompiled(Backend b);

/// The minimum a device must offer for the scene path. Empty when `caps` are enough, else the reason.
std::string CheckCaps(const Caps& caps);

struct Config {
    Backend backend = Backend::Auto;   ///< used when OKAY_RENDERER is not set
    bool readEnvironment = true;       ///< false: ignore OKAY_RENDERER (tests)
    bool allowSoftwareFallback = true;
    /// Handed to the GPU device (DeviceOptions): the host's API device (Direct3D 11 painter) for PresentScene into its
    /// textures, the display for window targets.
    DeviceOptions device;
};

/// Where PresentScene shows a frame without reading it back.
struct PresentTarget {
    enum class Kind : std::uint8_t { Window, HostTexture };
    Kind kind = Kind::Window;
    void* window = nullptr;              ///< Kind::Window: the native window (Device::CreateWindowTarget)
    std::uint64_t texture = 0;           ///< Kind::HostTexture: the host's texture (Device::CreateHostTarget)
    /// Rows of the host's texture start at the top (a painter that uploads pictures top row first). On a device whose
    /// pictures start at the bottom (OpenGL) the frame is flipped on the way in. Ignored for windows.
    bool topRowFirst = true;
};

/// What Create decided and why.
struct Choice {
    Backend requested = Backend::Auto;
    std::string requestedFrom;         ///< "OKAY_RENDERER", "config" or "default"
    std::string badRequest;            ///< the OKAY_RENDERER text when it named no backend (then Auto was used)
    struct Attempt { Backend backend; std::string result; };   ///< result: "ok" or why it was refused
    std::vector<Attempt> attempts;
    Backend active = Backend::Software;
    std::string Summary() const;       ///< one line for the log: "OkayRenderer: OpenGL (asked: auto; ...)"
};

/// Makes the bgfx device for one backend (engine/src/Render/OkayRenderer/bgfx/). Null with `why` when it cannot start.
/// Only one may exist at a time in a process.
std::unique_ptr<Device> CreateBgfxDevice(Backend b, std::string* why, const DeviceOptions& options = DeviceOptions{});

class OkayRenderer {
public:
    /// Never null: at worst the software renderer.
    static std::unique_ptr<OkayRenderer> Create(const Config& cfg = Config{});
    ~OkayRenderer();

    Backend ActiveBackend() const { return m_choice.active; }
    const Choice& GetChoice() const { return m_choice; }
    /// The GPU device, or null on the software renderer.
    Device* GetDevice() { return m_device.get(); }
    /// The scene path on the device (null on software).
    SceneRenderer* Scene3D() { return m_scene.get(); }

    /// Draw `scene` from `vp` / `eye` at w*h, the background `clear` (alpha 0 lets the host's sky show through).
    /// Returns w*h RGBA8 pixels, rows top-down, owned here until the next call; null when w or h is 0, or when there is no
    /// device and Config::allowSoftwareFallback was off (the caller then draws with something else).
    /// A device that fails falls back to the software renderer for this and every later frame (FellBack() says why).
    /// `samples` > 1: multisampled colour pass (MSAA) on the device; the software renderer ignores it.
    const std::uint32_t* RenderScene(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h,
                                     const float clear[4], const GameObject* ignore = nullptr, int samples = 1);
    /// Read-back stream for the next RenderScene calls (SceneRenderer::SetReadbackStream): a live view redrawn every frame
    /// gives its own stable id (>= 0) and gets its picture of one frame earlier, without the CPU waiting for the GPU; -1
    /// (the default) waits for each picture. The software renderer draws on the CPU and ignores it.
    void SetReadbackStream(int id);
    /// Draw `scene` straight into a window or a host texture of w*h: no CPU read-back (the GPU keeps the frame). False when
    /// there is no GPU device, the target cannot be made, or the frame failed (then the caller uses RenderScene, which
    /// falls back to the software renderer as usual). Only on the GPU device; the software renderer has nothing to present.
    bool PresentScene(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                      const PresentTarget& to, const GameObject* ignore = nullptr, int samples = 1);
    /// Particle Systems inside the frame (SceneRenderer::SetDrawParticles); off by default, as the old renderers.
    void SetDrawParticles(bool on);
    /// Whether skinned meshes can deform in the vertex stage (the device runs and built the SKINNED programs), and for
    /// how many joints: what the host gives SkinnedMesh::GpuSkinning / GpuMaxJoints while this renderer draws.
    bool SupportsGpuSkinning() const;
    int GpuSkinJoints() const;
    /// The device's GPU frame timer (Debug/GpuTimer.hpp): whole frames from the API's timer queries, a frame or two late.
    /// Null on the software renderer and on Noop. RenderScene stamps whatever ActiveGpuTimer() is (as GLRenderer does).
    GpuTimer* HardwareTimer();
    /// Name for the frame overlay ("OkayRenderer: OpenGL (GPU)", "OkayRenderer: software (CPU)").
    std::string FrameLabel() const;
    bool FellBack() const { return !m_fallbackWhy.empty(); }
    /// Whether RenderScene draws frames: a device runs, or the software fallback is allowed. False: the host keeps its
    /// own renderers (and their skinning and no-read-back paths).
    bool Draws() const { return m_device != nullptr || m_allowSoftware; }
    const std::string& FallbackReason() const { return m_fallbackWhy; }
    /// Frames drawn on the device and on the CPU since Create.
    std::uint64_t GpuFrames() const { return m_gpuFrames; }
    std::uint64_t SoftwareFrames() const { return m_softFrames; }

private:
    OkayRenderer() = default;
    void DropToSoftware(const std::string& why);
    Choice m_choice;
    std::unique_ptr<Device> m_device;
    std::unique_ptr<SceneRenderer> m_scene;
    std::string m_fallbackWhy;
    std::vector<std::uint32_t> m_pixels;
    std::uint64_t m_gpuFrames = 0, m_softFrames = 0;
    bool m_drawParticles = false;
    bool m_allowSoftware = true;   // Config::allowSoftwareFallback: false makes RenderScene return null without a device
    RenderTargetHandle m_present;          // PresentScene's target, kept while the window / texture and size stay
    void* m_presentWindow = nullptr;
    std::uint64_t m_presentTexture = 0;
    int m_presentW = 0, m_presentH = 0;
    struct SoftState;
    std::unique_ptr<SoftState> m_soft;
    class FrameTimer;
    std::unique_ptr<FrameTimer> m_timer;
};

/// Whether OkayRenderer draws when nobody asked (OKAY_RENDERER not set). See RendererWanted.
bool OnByDefault();
/// OKAY_RENDERER=legacy (also "old", "off", "0"): the old renderers (GLRenderer, D3D11Renderer, D3D12Renderer) were asked
/// for. A TEMPORARY opt-in (owner, 2026-12-05): removed when OkayRenderer is finished (docs/rendering/okay_renderer.md,
/// "Deleting the old backends").
bool LegacyRequested();
/// Whether the editor and the player draw through OkayRenderer: always, except OKAY_RENDERER=legacy (a warning is logged
/// once when that is used). Any other value asks for OkayRenderer with that backend.
bool RendererWanted();
/// The settings FromEnvironment makes its renderer with: the software backend is always allowed, so a GPU backend that
/// does not start (or fails) goes to OkayRenderer's own software backend, never to the old renderers.
Config EnvironmentConfig();
/// The renderer the editor and player share when RendererWanted() (made on first use, on the calling thread, which must
/// then be the only thread that draws with it). Null when the old renderers were asked for. `host`: the host's own API
/// device (Config::device), used only by the call that makes the renderer: the Direct3D 11 painter's device, so the views
/// can be drawn straight into its textures (PresentScene with a HostTexture target).
OkayRenderer* FromEnvironment(const DeviceOptions& host = DeviceOptions{});
/// Drop the shared renderer (program exit; tests).
void ShutdownShared();

} // namespace okr
} // namespace okay
