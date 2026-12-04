#pragma once
// ---------------------------------------------------------------------------
// GPU scene renderer on Direct3D 11 (Windows only) — the DirectX sibling of
// GLRenderer. Same contract: RenderToPixels() renders the scene's solid meshes on
// the GPU (depth-tested, MSAA, per-pixel lit + textured) and reads the result back
// as a w*h RGBA8 buffer, a DROP-IN for RenderMeshesSS / GLRenderer so the editor
// feeds it through the exact same texture-upload path.
//
// Init() makes its OWN isolated D3D11 device and renders to an OFFSCREEN target (no
// swapchain). InitShared() builds it on the Direct3D 11 painter's device instead (the
// Windows player and editor), so RenderToTexture draws the frame straight into a painter
// texture with no read-back (docs/rendering/rhi.md, "Presentation"). The whole translation
// unit is guarded by _WIN32, so the Linux build / headless tests never reference Direct3D.
// ---------------------------------------------------------------------------
#if defined(_WIN32)

#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>

namespace okay {

class GpuTimer;

class D3D11Renderer {
public:
    /// Create the isolated device + pipeline objects. Returns false on failure
    /// (then the host should fall back to software). Safe to call once.
    bool Init();
    /// True once Init() succeeded.
    bool Available() const;

    /// Render the scene at w*h with `samples` MSAA into an offscreen depth-tested
    /// target, resolve, and read back as a w*h RGBA8 (ABGR8888-compatible) buffer.
    /// `clear*` is the background (alpha 0 = transparent). Returns nullptr on failure.
    /// The buffer is owned by this renderer (valid until the next call).
    const std::uint32_t* RenderToPixels(const Scene& scene, const Mat4& vp, const Vec3& eye,
                                        int w, int h, int samples,
                                        float clearR, float clearG, float clearB, float clearA,
                                        const GameObject* ignore = nullptr);

    /// Pipelined read-back for a live view redrawn every frame (Scene / Game view):
    /// give the view a stable id (>= 0) before RenderToPixels and the call returns
    /// that view's PREVIOUS frame instead of stalling the CPU until the GPU has
    /// finished this one (CPU and GPU then overlap; one frame of latency). The
    /// first frame, a resize, or a view idle for a moment reads synchronously.
    /// -1 (the default) = synchronous, for one-off renders.
    void SetReadbackStream(int id);

    /// Build on an EXISTING device + immediate context (the Direct3D 11 painter's:
    /// okay::platform::Painter::D3D11Device). Then RenderToTexture can draw straight
    /// into textures that device presents, with no CPU read-back. Takes its own
    /// references; `device` is an ID3D11Device*.
    bool InitShared(void* device);
    /// True when built on a shared device (InitShared).
    bool Shared() const;
    /// The GPU skinning shaders compiled and are ready (see SkinnedMesh::GpuSkinning).
    bool SupportsGpuSkinning() const;
    /// Render like RenderToPixels, but resolve into `dstTexture` (an
    /// ID3D11Texture2D* of the shared device, w*h, R8G8B8A8_UNORM, not
    /// multisampled) instead of reading back. Every piece of pipeline state the
    /// host renderer may have cached is saved first and restored after.
    bool RenderToTexture(const Scene& scene, const Mat4& vp, const Vec3& eye,
                         int w, int h, int samples,
                         float clearR, float clearG, float clearB, float clearA,
                         void* dstTexture, const GameObject* ignore = nullptr);

    /// The texture behind the render target currently bound on the shared
    /// context (an ID3D11Texture2D*, with a reference you release with
    /// ReleaseCom), or nullptr. Used to find the D3D texture of the editor painter's
    /// render target right after the painter has drawn into it.
    void* BoundRenderTargetTexture();
    /// Release a COM object handed out above.
    static void ReleaseCom(void* unknown);

    /// UWP only (OKAY_XBOX_UWP): the folder with the pre-compiled shaders (shaders.manifest + okay3d_*.cso), set before Init().
    /// A UWP app cannot call D3DCompile. On the desktop build this does nothing (the HLSL is compiled at run time as always).
    static void SetShaderBundleDir(const char* dir);
    /// Desktop: a folder (UTF-8) where the compiled shaders are kept between runs (shaderbundle::CompileCache), set before Init().
    /// Without it every start compiles the whole set again with D3DCompile. Does nothing on UWP (the bundle above is used).
    static void SetShaderCacheDir(const char* dir);
    /// UWP only: the pre-compiled bytes of one bundle entry (the Xbox UI overlay shaders); false on the desktop or when absent. Valid for the process lifetime.
    static bool BundleShader(const char* entry, const void** data, std::size_t* size);
    /// The device (an ID3D11Device*, no reference added) or nullptr. For the swap-chain presenter (D3D11Present.hpp).
    void* DeviceForPresent() const;

    /// A GPU timer on this renderer's device (Debug/GpuTimer.hpp): D3D11_QUERY_TIMESTAMP at each pass edge inside a
    /// D3D11_QUERY_TIMESTAMP_DISJOINT per frame, read a frame or more later without waiting. Null before Init().
    /// The host makes it active with SetActiveGpuTimer(); the renderer owns it (freed by Destroy()).
    GpuTimer* HardwareTimer();

    /// Draw the scene's Particle Systems INSIDE the 3D frame (rhi::ParticlePass): one instanced draw per system,
    /// depth-tested against the frame's depth buffer, before the post chain. Off by default; a host that turns it on
    /// stops drawing particles itself (GLRenderer::SetDrawParticles is the same switch). UNVERIFIED on Windows.
    /// Before Init() the switch is not kept.
    void SetDrawParticles(bool on);
    bool DrawsParticles() const;
    std::size_t LastParticleCount() const;   ///< particles the last frame drew
    std::size_t LastParticleDraws() const;   ///< their draw calls (one per system)

    /// Release all D3D resources + the device.
    void Destroy();
    ~D3D11Renderer();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace okay

#endif // _WIN32
