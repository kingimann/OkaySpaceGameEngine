#pragma once
// ---------------------------------------------------------------------------
// GPU scene renderer on Direct3D 12 (Windows only) — the explicit-API sibling of
// D3D11Renderer / GLRenderer. Same contract: RenderToPixels() renders the scene's
// solid meshes on the GPU (depth-tested, per-vertex lit + base-textured) into an
// OFFSCREEN target and reads the result back as a w*h RGBA8 buffer, a DROP-IN for
// RenderMeshesSS / the other GPU renderers.
//
// It owns its OWN isolated D3D12 device, command queue/list and offscreen target
// (no swap chain), so it never touches the host's window device. The whole
// translation unit is guarded by _WIN32, so the Linux build / headless tests never
// reference Direct3D.
//
// Frames in flight: a ring of 3 frame slots (command allocator, upload buffers,
// shader-visible descriptor range and a fence value each). The CPU waits only when
// the slot it takes next still has GPU work from 3 frames ago; texture uploads,
// resizes and buffer growth record or defer instead of waiting. The read-back is the
// one other wait (see SetReadbackStream for the one that does not wait).
//
// Scope (v1): directional + point/spot scene lights, ambient, vertex colours, a
// base colour texture, emissive and per-material alpha (blended), normal / gloss /
// AO / metallic-roughness / emissive maps, sky-gradient reflections, up-to-4x MSAA
// (resolved before read-back) and one directional shadow map. PREVIEW backend: no
// post-processing (exposure, tonemap, bloom, grading, FXAA, SSAO, depth of field),
// no sun cascades, no spot / point light shadows, no procedural sky detail, CPU
// skinning only. It's an OPT-IN alternative to the (default) D3D11 backend.
// RendererFeatures.hpp lists what it ignores.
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

class D3D12Renderer {
public:
    /// Create the isolated device + pipeline objects. Returns false on failure
    /// (then the host should fall back to D3D11 / OpenGL / software). `adapter`: an
    /// IDXGIAdapter* to make the device on (the tests give WARP's), null = the default one.
    bool Init(void* adapter = nullptr);
    /// True once Init() succeeded.
    bool Available() const;

    /// Render the scene at w*h into an offscreen depth-tested target and read it
    /// back as a w*h RGBA8 (ABGR8888-compatible) buffer. `samples` is accepted for
    /// signature parity (MSAA not yet applied). `clear*` is the background (alpha 0
    /// = transparent). Returns nullptr on failure; the buffer is owned by this
    /// renderer (valid until the next call).
    const std::uint32_t* RenderToPixels(const Scene& scene, const Mat4& vp, const Vec3& eye,
                                        int w, int h, int samples,
                                        float clearR, float clearG, float clearB, float clearA,
                                        const GameObject* ignore = nullptr);

    /// Pipelined read-back for a view redrawn every frame (the same contract as
    /// D3D11Renderer::SetReadbackStream): give it a stable id (>= 0) before RenderToPixels
    /// and the call returns the newest frame of that view the GPU has finished, without
    /// waiting for the one it just sent (one or two frames of latency). The first frame,
    /// a resize or a view idle for a moment reads synchronously. -1 (the default) =
    /// synchronous: this frame's pixels, one wait for them.
    void SetReadbackStream(int id);

    /// A GPU timer on this renderer's queue (Debug/GpuTimer.hpp): timestamp queries in a
    /// query heap at each pass edge, resolved into a read-back buffer at the end of the
    /// frame and read once that frame's fence is reached, never waited for. Null before
    /// Init(). The host makes it active with SetActiveGpuTimer(); the renderer owns it.
    GpuTimer* HardwareTimer();

    /// Times the CPU waited for the GPU since Init (frame slots, read-backs, everything),
    /// and how many of those waited for the frame just sent (the queue drained: the
    /// synchronous read-back). For tests and the statistics overlay.
    std::uint64_t CpuWaits() const;
    std::uint64_t FullGpuWaits() const;

    /// Release all D3D resources + the device.
    void Destroy();
    ~D3D12Renderer();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace okay

#endif // _WIN32
