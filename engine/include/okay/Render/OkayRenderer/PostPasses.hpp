#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's post-processing chain (docs/rendering/okay_renderer.md, "Stage 2"): the scene's post chain of the old
// renderers (rhi::PostChain, PostChain.hpp) drawn through okr::Device, one view per pass. The effects are the SAME
// OkayShader surfaces the RHI chain runs (rhi::PostSources(): blur, ambient occlusion and its apply, the bloom
// downsample, the uber pass with exposure / tone curve / grading / vignette, depth of field, edge smoothing, and the
// glow-only bloom's bright and add passes), each spliced into assets/shaders/okr/post.okayshader and built for the
// device's target. The order and the uniforms per pass are the RHI chain's, so the pictures agree.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Render/RHI/PostChain.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay {
namespace okr {

/// OkayRenderer's camera effects (docs/rendering/okay_renderer.md "Camera effects"; CameraEffects.hpp): which of them
/// this renderer may run. Each is on (rule 17); the scene's post settings say whether a frame uses it (automatic exposure,
/// a look-up table, motion blur and film grain are off in a scene until set). Off falls back: the old glow, the old
/// depth of field, no motion blur. SceneRenderer::ScreenSettings::camera; the environment variables turn one off for
/// comparisons (OKAY_AUTO_EXPOSURE=0, OKAY_PHYSICAL_BLOOM=0, OKAY_LUT=0, OKAY_BOKEH=0, OKAY_MOTION_BLUR=0, OKAY_FILM_GRAIN=0,
/// OKAY_LENS_FLARE=0).
struct CameraEffectSwitches {
    bool autoExposure = true;    ///< measured exposure with eye adaptation (compute)
    bool physicalBloom = true;   ///< the downsample / upsample bloom (off: the old bright-pass glow)
    bool lut = true;             ///< colour grading through a 3D look-up table
    bool bokeh = true;           ///< depth of field with bokeh and the lens (off: the old blur by focus range)
    bool motionBlur = true;      ///< per-object motion blur from TAA's motion picture
    bool filmGrain = true;       ///< film grain (and the vignette, which the old chain already had)
    bool lensFlare = true;       ///< lens flare: ghosts and a halo of the brightest light, the sun's star (round 9)
};

/// The textures one frame of the chain reads and writes. `frame` is a render target (AO is multiplied into it, the
/// glow-only bloom added onto it); `out` the RGBA8 target that receives the display picture (Apply only).
struct PostTargets {
    RenderTargetHandle frame;
    int w = 0, h = 0;
    bool hdr = false;              ///< frame is RGBA16F: the bloom targets are too
    TextureHandle depth;           ///< linear depth (r + g / 255 of the distance / far), may be invalid (no AO, no DoF)
    int dw = 0, dh = 0;
    RenderTargetHandle out;
    // ---- horizon-based ambient occlusion (gtao.okayshader), used when `motion` and `surface` are given; else the old
    // depth-only SSAO surface (rhi::PostSources' "ao", kept while the old renderers use it; OKAY_AO=legacy) ----
    TextureHandle motion;          ///< the motion pass's motion and distance (motion.okayshader MODE 0), w x h
    TextureHandle surface;         ///< its normals (MODE 1)
    Mat4 invViewProj;              ///< the camera without the jitter, OpenGL clip space, inverted
    Vec3 eye;
    float focalHalf = 1.0f;        ///< 1 / (2 tan(fovY / 2)): world size to picture heights at distance 1
    int slot = 0;                  ///< the view's history (ScreenEffects::kViews)
    std::uint64_t frameNumber = 0; ///< turns the slices from frame to frame
    // Contact shadows, marched in the same pass (gtao.okayshader MODE 0, its blue channel; lit reads it next frame):
    Mat4 viewProj;                 ///< the camera without the jitter, OpenGL clip space (where a point on the ray falls)
    float contact[4] = {0, 0, 0, 0};   ///< xyz unit vector toward the sun, w the ray's length in metres (0: none)
    // ---- camera effects ----
    CameraEffectSwitches camera;
    TextureHandle velocity;        ///< the motion pass's picture (motion blur), w x h; invalid: no motion blur
    /// Called with the next free view just before motion blur (after the ambient occlusion, which wants the scene under the
    /// water): the renderer draws the water's own motion into `velocity`'s picture there. Returns the next free view.
    std::function<std::uint16_t(std::uint16_t)> beforeMotionBlur;
    float dt = 1.0f / 60.0f;       ///< seconds since the last frame (eye adaptation)
    // ---- lens flare (round 9): the sun's place (camfx::SunInPicture), for its star; `depth` gives its visibility ----
    bool sunStar = false;          ///< the sun is in front of the camera, near or in the picture, and the scene has a sun
    float sunUv[2] = {0.5f, 0.5f}; ///< its place in the picture (v = 0 at the bottom)
    float sunRadius = 0.0f;        ///< its disc's radius, picture heights
    float sunFade = 0.0f;          ///< 1 inside the picture, to 0 a quarter of the picture outside (camfx::FlareEdgeFade)
    float sunLight[3] = {0, 0, 0}; ///< its light in the frame's light (linear in the HDR chain)
};

class PostPasses {
public:
    PostPasses();
    ~PostPasses();
    PostPasses(const PostPasses&) = delete;
    PostPasses& operator=(const PostPasses&) = delete;

    /// Build every pass program on `dev`. False (Error()) when one fails.
    bool Init(Device& dev);
    void Destroy();
    bool Ready() const { return m_dev != nullptr; }
    const std::string& Error() const { return m_error; }

    /// The whole chain (rhi::PostChain::Apply's steps): AO, bloom, the uber pass, depth of field, edge smoothing.
    /// Views from `firstView` on, one per pass; returns the first view after them (firstView when it failed: Error()).
    std::uint16_t Apply(std::uint16_t firstView, const PostTargets& t, const rhi::PostChainSettings& s);
    /// Only the ambient occlusion, multiplied onto t.frame (frames without the chain that still have AO on).
    std::uint16_t ApplyAo(std::uint16_t firstView, const PostTargets& t, float radius, float strength, float power, float depthFar);
    /// The glow without the chain (rhi::BloomPass's steps): bright pass to half size, two blur rounds, added back.
    std::uint16_t ApplyBloom(std::uint16_t firstView, const PostTargets& t, float threshold, float intensity);

    /// Passes (views) submitted by the last call.
    int LastPasses() const { return m_lastPasses; }
    /// Forget a view's occlusion history (a new camera took the slot).
    void ResetAoHistory(int slot);
    /// The horizon-based occlusion ran in the last call (else the old SSAO, or none).
    bool LastAoHorizon() const { return m_lastHorizon; }
    /// The horizon-based occlusion last resolved for view slot `slot` of a w x h frame (`hdr`: the chain's linear frame),
    /// with the strength and power it was resolved for; invalid when there is none. lit.okayshader reads it in the next
    /// frame (where each point was) to darken only the ambient light.
    TextureHandle HorizonAo(int w, int h, bool hdr, int slot, float& strength, float& power) const;
    /// The camera effects the last Apply ran (stats and tests).
    struct CameraEffectsRan { bool autoExposure = false, physicalBloom = false, lut = false, bokeh = false, motionBlur = false, grain = false,
                              lensFlare = false, sunStar = false; };
    const CameraEffectsRan& LastCameraEffects() const { return m_lastFx; }
    /// Camera-effect draws so far that had a texture slot left unbound (PassProgram::UnboundDraws): always 0 when right.
    std::uint32_t CameraEffectsUnboundDraws() const;
    /// The 3D look-up table last loaded (a .cube file or a strip picture): its size (0: none or it failed, with the reason).
    int LutSize() const { return m_lutSize; }
    const std::string& LutError() const { return m_lutError; }
    /// Forget a view's adapted exposure (the next frame measures afresh).
    void ResetExposure(int slot);
    /// Off: the horizon-based occlusion is still computed (its history goes on) but not multiplied onto the frame, because
    /// lit.okayshader applied it to the ambient light. The old SSAO (no motion / surface pictures) always multiplies.
    void SetAoToFrame(bool on) { m_aoToFrame = on; }

private:
    struct Set;
    Set* EnsureSet(const PostTargets& t);
    bool EnsureAo(Set& s, int dw, int dh);
    struct Bind { const char* name; TextureHandle tex; bool nearest; };
    void Pass(std::uint16_t& view, RenderTargetHandle dst, int w, int h, int prog, std::initializer_list<Bind> tex,
              RenderState::Blend blend = RenderState::Blend::None);
    void PassOn(std::uint16_t& view, RenderTargetHandle dst, int w, int h, PassProgram& p, RenderState::Blend blend);
    void RecordAo(std::uint16_t& view, const PostTargets& t, Set& s, float radius, float strength, float power, float depthFar);
    bool RecordHorizonAo(std::uint16_t& view, const PostTargets& t, Set& s, float radius, float strength, float power);
    PassProgram m_gtao[3];   // gtao.okayshader MODE 0 / 1 / 2 (invalid: the old SSAO only)
    // ---- camera effects (built in Init; an effect whose programs failed is skipped) ----
    PassProgram m_bloom[4], m_bokeh[2], m_motionBlur, m_finish, m_aeApply, m_flare[3];
    ProgramHandle m_ae[3];                       // exposure.okayshader MODE 0 / 1 / 2 (compute)
    int m_aeStage[3][6] = {};                    // per mode: the stages of tiles, tilesIn, hist, histIn, stateIn, stateOut
    ComputeBufferHandle m_aeTiles, m_aeHist, m_aeState[4][2], m_aeDummy[6];
    int m_aeCur[4] = {0, 0, 0, 0};
    bool m_aeValid[4] = {false, false, false, false};
    TextureHandle m_lutTex;
    std::string m_lutName, m_lutError;
    int m_lutSize = 0;
    CameraEffectsRan m_lastFx;
    Device* m_fxDev = nullptr;                   // the device the camera effects' programs and buffers are on
    bool EnsureCameraTargets(Set& s, bool bloom, bool fx, bool flare = false);
    void RecordLensFlare(std::uint16_t& view, const PostTargets& t, const rhi::PostChainSettings& ps, Set& s, TextureHandle frame,
                         RenderTargetHandle dst);
    bool BuildCameraEffects(Device& dev);
    void DestroyCameraEffects();
    bool RecordAutoExposure(std::uint16_t& view, const PostTargets& t, const rhi::PostChainSettings& ps);
    bool EnsureLut(const std::string& name);
    bool m_lastHorizon = false;
    bool m_aoToFrame = true;
    TextureHandle Color(RenderTargetHandle rt) const;

    Device* m_dev = nullptr;
    std::vector<std::unique_ptr<PassProgram>> m_prog;   // rhi::PostProg order
    ScreenQuad m_quad;
    std::vector<std::unique_ptr<Set>> m_sets;
    std::uint64_t m_use = 0;
    int m_lastPasses = 0;
    std::string m_error;
};

} // namespace okr
} // namespace okay
