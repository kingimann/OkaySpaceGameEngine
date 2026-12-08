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
#include <memory>
#include <string>
#include <vector>

namespace okay {
namespace okr {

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
