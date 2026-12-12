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
//  * Render scale: the frame may be drawn smaller than the output; TAA then resolves it into the output's size (its
//    history is at the output's size) and an adaptive sharpening pass follows (sharpen.okayshader); the scale can follow
//    a frame-time target (RenderScaleController).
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
    /// Round 9: how much less the history counts when it is read between its texels (x 1 - this x (fx + fy), f the distance
    /// from the nearest texel centre per axis): the reprojection's filter loses detail there, and frame after frame that
    /// blurs anything moving. 0: the history's weight as before round 9.
    float subTexel = 0.6f;
    int jitterFrames = 8;         ///< the Halton cycle's length
};

/// Drawing below the output's size and bringing it back with TAA (docs/rendering/okay_renderer.md, "Render scale and dynamic
/// resolution"). Only with temporal anti-aliasing: TAA's jittered history is what puts the detail back.
struct UpscaleSettings {
    float renderScale = 1.0f;     ///< the share of the output's width and height drawn, 0.5 .. 1 (OKAY_RENDER_SCALE: 0.5 or 50)
    float sharpen = 0.35f;        ///< the adaptive sharpening after the upscale, 0 off .. 1 (OKAY_SHARPEN); only below full scale
    bool dynamic = false;         ///< the scale follows `targetMs` (RenderScaleController; OKAY_DYNAMIC_RESOLUTION=<ms>)
    float targetMs = 16.7f;       ///< the frame time the dynamic scale aims for
    float minScale = 0.5f, maxScale = 1.0f;   ///< the dynamic scale's range
};
/// The drawn size for an output of `w` x `h` at `scale` (clamped to 0.25 .. 1; at least 1 x 1).
void DrawnSize(int w, int h, float scale, int& rw, int& rh);
/// The jitter cycle for a render scale: TaaSettings::jitterFrames at full scale, more below it (an output pixel needs
/// samples from every part of it: base / scale^2, at most 64).
int JitterFramesFor(int base, float scale);

/// Dynamic resolution: the render scale that keeps the frame time near a target. Its own design, from the general method
/// of a smoothed feedback loop with a dead band: the frame time is smoothed (an exponential moving average); inside
/// +/-8 % of the target nothing changes; above it the scale goes down at once by what the cost model (time proportional
/// to the pixels drawn, so to scale^2) says is needed; below it the scale goes up only when the larger size is predicted
/// to stay under 95 % of the target, and by at most 0.1; after every change it waits 8 frames (the smoothed time has to
/// see the new size). Steps of 0.05, so the sizes repeat and the targets made for them are kept.
class RenderScaleController {
public:
    /// One frame's time (GPU time where the device measures it, else the device's CPU time; <= 0: unknown, nothing
    /// changes). Returns the scale for the next frame.
    float Update(double frameMs, const UpscaleSettings& s);
    float Scale() const { return m_scale; }
    double Smoothed() const { return m_ema; }
    int Changes() const { return m_changes; }
    void Reset(float scale) { m_scale = scale; m_ema = -1.0; m_hold = 0; }
private:
    float m_scale = 1.0f;
    double m_ema = -1.0;
    int m_hold = 0;
    int m_changes = 0;
};

struct SsrSettings {
    bool on = true;               ///< OKAY_SSR=0 turns it off
    float strength = 1.0f;        ///< times lit's own sky-reflection weight (reflectivity or metalness, Fresnel, faded by roughness)
    float maxDistance = 30.0f;    ///< the march length in world units
    float thickness = 0.6f;       ///< how far behind a surface a ray point still counts as a hit (world units)
    int steps = 40;               ///< march steps (at most 48)
};

/// Round 13: light bounced off nearby surfaces found on the screen (ssgi.okayshader).
struct ScreenGiSettings {
    bool on = true;               ///< OKAY_SCREEN_GI=0 turns it off
    float strength = 1.0f;        ///< times the bounce (1: the diffuse rule)
    float reach = 3.0f;           ///< how far a ray goes (metres)
    float thickness = 0.5f;       ///< how far behind a surface a ray point still counts as a hit (metres)
    int rays = 6;                 ///< rays a pixel (at most 8)
    int steps = 12;               ///< steps a ray (at most 16)
    bool halfSize = true;         ///< round 14: gather at half the frame's size (false: every pixel, as round 13)
    float history = 0.85f;        ///< round 14: the share of last frame's result kept where it saw the same surface (0: none)
};

/// The screen effects' programs and targets.
class ScreenEffects {
public:
    ScreenEffects() = default;
    ~ScreenEffects() { Destroy(); }
    ScreenEffects(const ScreenEffects&) = delete;
    ScreenEffects& operator=(const ScreenEffects&) = delete;

    /// TAA at full scale reads the new frame with its jitter undone (bilinearly at each pixel's own point; taa.okayshader).
    /// false: the frame is read at the pixel's own texel, unfiltered (as before the owner's flicker report of 2.904.0.976);
    /// for tests that compare the two.
    static bool& UndoJitter() { static bool on = true; return on; }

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
    /// Round 13, light spread under the surface (sss.okayshader): its two programs, built before a frame (building runs a
    /// device frame). False with Error().
    bool InitSubsurface();
    /// The subsurface widths picture (motion.okayshader MODE 3: RGBA16F with depth), w x h. False when it cannot be made.
    bool EnsureSubsurfaceTarget(int w, int h);
    RenderTargetHandle SubsurfaceWidths() const { return m_sssWidths; }
    /// The subsurface blur of `frame` (w x h; its alpha the diffuse share on subsurface pixels, lit's u_frame.w) by the
    /// widths picture drawn this frame, into a target of the same size and format; returns it (invalid on failure).
    /// `focalPx`: the camera's focal length in pixels (a metre at 1 m spans this many). 2 views.
    RenderTargetHandle ApplySubsurface(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, float focalPx);
    /// Round 13, the bounced light: its two programs (built before a frame), the diffuse-colour picture (motion.okayshader
    /// MODE 4: RGBA8 with depth) and the pass: gather into a picture of its own, then smooth it and add it times the
    /// diffuse colour to `frame`. Needs this frame's motion and surface pictures. 2 views.
    bool InitScreenGi();
    bool EnsureAlbedoTarget(int w, int h);
    RenderTargetHandle Albedo() const { return m_albedo; }
    /// Round 14: the gather at half size (ScreenGiSettings::halfSize) and mixed with the slot's history (its own 3rd view).
    RenderTargetHandle ApplyScreenGi(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, const Mat4& vp,
                                     const Vec3& eye, const ScreenGiSettings& s, float turn, int slot = 0);
    /// Views one renderer draws in turn (the editor's Scene and Game views share it) each keep their own history: `slot`
    /// 0 .. kViews - 1 (SceneRenderer picks it by the camera).
    static constexpr int kViews = 4;
    /// TAA of the display picture `frame` (RGBA8, w x h) into the slot's next history target; returns it (the frame to show;
    /// it can be read back). The history starts again when the size changes or after ResetHistory.
    /// Upscaling: the frame is `w` x `h` and the history and the result `outW` x `outH` (0: the frame's size), `jitterX` /
    /// `jitterY` this frame's jitter in the frame's pixels (TaaJitter). The history starts again when the output size changes.
    RenderTargetHandle ApplyTaa(std::uint16_t& view, TextureHandle frame, int w, int h, const TaaSettings& s, int slot = 0,
                                int outW = 0, int outH = 0, float jitterX = 0.0f, float jitterY = 0.0f);
    /// Adaptive sharpening (sharpen.okayshader) of `frame` (`w` x `h`) into an `outW` x `outH` RGBA8 target that can be read
    /// back; a smaller frame is upscaled bilinearly on the way. Returns it (invalid on failure).
    RenderTargetHandle ApplySharpen(std::uint16_t& view, TextureHandle frame, int w, int h, int outW, int outH, float strength);
    void ResetHistory(int slot) { if (slot >= 0 && slot < kViews) m_hist[slot].valid = m_giHist[slot].valid = false; }
    void ResetHistory() { for (auto& h : m_hist) h.valid = false; for (auto& h : m_giHist) h.valid = false; }
    /// Round 15: forget only the bounced light's history of view `slot` (it was not drawn in that view's last frame).
    void ResetGiHistory(int slot) { if (slot >= 0 && slot < kViews) m_giHist[slot].valid = false; }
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
    PassProgram m_ssgi[3];               // round 13: ssgi.okayshader MODE 0 (gather) and 1 (smooth and add); round 14: 2 (history)
    RenderTargetHandle m_albedo, m_giGather, m_giOut;
    int m_albW = 0, m_albH = 0, m_ggW = 0, m_ggH = 0, m_goW = 0, m_goH = 0;
    TextureFormat m_ggF = TextureFormat::RGBA16F, m_goF = TextureFormat::RGBA8;
    PassProgram m_sss[2];                // round 13: sss.okayshader MODE 0 (along x) and 1 (along y and the highlights back)
    RenderTargetHandle m_sssWidths, m_sssTmp, m_sssOut;
    int m_sssWw = 0, m_sssWh = 0, m_sssW = 0, m_sssH = 0;
    TextureFormat m_sssF = TextureFormat::RGBA8;
    PassProgram m_sharpen;               // sharpen.okayshader (optional: without it the upscale is not sharpened)
    RenderTargetHandle m_sharpOut;
    int m_shw = 0, m_shh = 0;
    TextureFormat m_shf = TextureFormat::RGBA8;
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
    History m_giHist[kViews];   // round 14: the bounced light's history per view (half size, RGBA16F)
    int m_passes = 0;
    std::string m_error;
};

} // namespace okr
} // namespace okay
