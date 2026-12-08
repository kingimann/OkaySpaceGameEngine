#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's screen effects that need more than one frame or the surfaces' own data (docs/rendering/okay_renderer.md,
// "Stage 4 part 6"): temporal anti-aliasing and screen-space reflections, on okr::Device only.
//
//  * Temporal anti-aliasing (TAA): every frame is drawn with a sub-pixel offset from a Halton sequence (bases 2 and 3,
//    generated here); the motion pass (assets/shaders/okr/motion.okayshader) writes how far each surface moved on screen;
//    taa.okayshader blends the new frame into the earlier ones read where each pixel was last frame, with the history
//    clamped to the new frame's 3 x 3 neighbourhood in YCoCg and dropped where it comes from outside the picture. It runs
//    on the finished display picture (after the post chain), so its history is never touched by the post passes.
//  * Screen-space reflections (SSR): ssr.okayshader marches the reflected view ray through the motion pass's distances;
//    where it hits, what it hits takes the place of the sky term lit.okayshader added (the same weight: the motion pass's
//    MODE 2), where it misses lit's sky term stays. Before the post chain.
// Our own code, written from the general descriptions of these techniques (see each .okayshader file).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>

namespace okay {
namespace okr {

/// A frame-sized colour target kept between frames (an effect's output in place of the frame): made again when the size or
/// the format changes; read back where it is RGBA8 (the picture when no post chain follows). False when it cannot be made.
bool EnsureFrameTarget(Device& dev, RenderTargetHandle& t, int& tw, int& th, TextureFormat& tf, int w, int h, TextureFormat format);

/// The radical inverse of `index` in `base` (the Halton sequence: 1 -> 1/2, 2 -> 1/4, 3 -> 3/4 in base 2). index >= 1.
float Halton(std::uint32_t index, std::uint32_t base);
/// The sub-pixel offset of frame `frame` in pixels (-0.5 .. 0.5 on each axis): Halton bases 2 (x) and 3 (y) over a cycle
/// of `count` frames (index frame % count + 1).
void TaaJitter(std::uint64_t frame, int count, float* x, float* y);
/// A matrix that moves clip-space x and y by (ndcX, ndcY) times w (multiply it in front of a view-projection): the picture
/// shifts by ndcX * width / 2 pixels.
Mat4 JitterMatrix(float ndcX, float ndcY);

/// How the frame's edges are smoothed. Temporal (the default, owner rule 17: new features ship on): one sample, TAA (MSAA is
/// turned off). Msaa: multisampling (the host's count, at least 4), no edge smoothing. EdgeSmoothing: one sample, the post
/// chain's edge smoothing. Host: what it was before TAA (the host's MSAA sample count and the scene's FXAA setting).
/// Off: one sample, nothing.
enum class AntiAliasing : std::uint8_t { Temporal, Msaa, EdgeSmoothing, Host, Off };
const char* AntiAliasingName(AntiAliasing a);
/// "taa" / "temporal" / "default", "msaa", "edge" / "fxaa", "host" / "legacy", "off" / "none" (any case).
bool ParseAntiAliasing(const char* text, AntiAliasing& out);

struct TaaSettings {
    float historyWeight = 0.9f;   ///< how much of the history a pixel keeps each frame (0.9: about the last 10 frames)
    float sharpen = 0.25f;        ///< 0 off .. 1 strong: the new frame's unsharp mask before it is blended in
    int jitterFrames = 8;         ///< the Halton cycle's length
};

struct SsrSettings {
    bool on = true;               ///< OKAY_SSR=0 turns it off
    float strength = 1.0f;        ///< times lit's own sky-reflection weight (reflectivity or metalness, Fresnel, faded by roughness)
    float maxDistance = 30.0f;    ///< the march length in world units
    float thickness = 0.6f;       ///< how far behind a surface a ray point still counts as a hit (world units)
    int steps = 40;               ///< march steps (at most 48)
};

/// The screen effects' programs and targets.
class ScreenEffects {
public:
    ScreenEffects() = default;
    ~ScreenEffects() { Destroy(); }
    ScreenEffects(const ScreenEffects&) = delete;
    ScreenEffects& operator=(const ScreenEffects&) = delete;

    bool Init(Device& dev);
    void Destroy();
    bool Ready() const { return m_dev != nullptr; }
    const std::string& Error() const { return m_error; }

    /// The motion target (RGBA16F with depth: motion, distance) and, when `surface`, the surface target (normal) and the
    /// reflection weight target (lit's sky-reflection weight), w x h. False when they cannot be made.
    bool EnsureTargets(int w, int h, bool surface);
    RenderTargetHandle Motion() const { return m_motion; }
    RenderTargetHandle Surface() const { return m_surface; }
    RenderTargetHandle Weight() const { return m_weight; }   ///< lit's sky-reflection weight (motion.okayshader MODE 2)

    /// SSR from `frame` (its colour texture) into a target of the same size and format; returns it (invalid on failure).
    /// `vp` / `eye` the frame's camera (OpenGL clip space, without the jitter); `startOffset` 0..1 moves the first step.
    RenderTargetHandle ApplySsr(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, const Mat4& vp,
                                const Vec3& eye, const SsrSettings& s, float startOffset, const float skyTop[3],
                                const float skyHorizon[3], const float skyBottom[3], bool litSkyReflection,
                                TextureHandle envCube = TextureHandle{}, bool envOn = false, bool frameLinear = false,
                                float envTopLevel = 5.0f);
    /// Transmission (MeshRenderer::transmission): `frame` (w x h) copied into `atlas` (w x (h + h / 2), the same format) at
    /// full size at the top, the half-size blurred copy under it on the left and the quarter-size one beside that; the
    /// blurred copies are SSR's own (BlurChain), so this is SSR's blur chain with three copies into the atlas. 5 views.
    bool RefractionCopies(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, RenderTargetHandle atlas);
    /// Views one renderer draws in turn (the editor's Scene and Game views share it) each keep their own history: `slot`
    /// 0 .. kViews - 1 (SceneRenderer picks it by the camera).
    static constexpr int kViews = 4;
    /// TAA of the display picture `frame` (RGBA8, w x h) into the slot's next history target; returns it (the frame to show;
    /// it can be read back). The history starts again when the size changes or after ResetHistory.
    RenderTargetHandle ApplyTaa(std::uint16_t& view, TextureHandle frame, int w, int h, const TaaSettings& s, int slot = 0);
    void ResetHistory(int slot) { if (slot >= 0 && slot < kViews) m_hist[slot].valid = false; }
    void ResetHistory() { for (auto& h : m_hist) h.valid = false; }
    int LastPasses() const { return m_passes; }
    /// Also draw where SSR hit (ssr.okayshader MASK) after each ApplySsr: ray tracing's reflections trace only the misses.
    void WantSsrMask(bool on) { m_maskWanted = on; }
    /// The last ApplySsr's hit mask (r 1 where it hit), when it drew one.
    RenderTargetHandle SsrMask() const { return m_maskReady ? m_maskOut : RenderTargetHandle{}; }

private:
    void Pass(std::uint16_t view, RenderTargetHandle dst, int w, int h, PassProgram& p, int x = 0, int y = 0);
    /// The frame blurred at half and quarter size into m_blur (SSR's rough reflections); with `atlasCopies` the frame and
    /// both blurred copies also copied into `atlas`'s rectangles (RefractionCopies).
    bool BlurChain(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, RenderTargetHandle atlas, int atlasCopies);
    Device* m_dev = nullptr;
    PassProgram m_taa, m_ssr, m_ssrBlur;
    PassProgram m_ssrMask;               // ssr.okayshader MASK
    RenderTargetHandle m_maskOut;
    int m_mw2 = 0, m_mh2 = 0;
    TextureFormat m_mf = TextureFormat::RGBA8;
    bool m_maskWanted = false, m_maskReady = false;
    RenderTargetHandle m_blur[2];   // the frame blurred at half and quarter size (rough reflections)
    int m_bw = 0, m_bh = 0;
    TextureFormat m_bf = TextureFormat::RGBA8;
    ScreenQuad m_quad;
    RenderTargetHandle m_motion, m_surface, m_weight;
    int m_mw = 0, m_mh = 0;
    RenderTargetHandle m_ssrOut;
    int m_sw = 0, m_sh = 0;
    TextureFormat m_sf = TextureFormat::RGBA8;
    struct History { RenderTargetHandle t[2]; int w = 0, h = 0, cur = 0; bool valid = false; };
    History m_hist[kViews];
    int m_passes = 0;
    std::string m_error;
};

} // namespace okr
} // namespace okay
