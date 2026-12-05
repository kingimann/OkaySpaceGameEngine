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

private:
    struct Set;
    Set* EnsureSet(const PostTargets& t);
    bool EnsureAo(Set& s, int dw, int dh);
    struct Bind { const char* name; TextureHandle tex; bool nearest; };
    void Pass(std::uint16_t& view, RenderTargetHandle dst, int w, int h, int prog, std::initializer_list<Bind> tex,
              RenderState::Blend blend = RenderState::Blend::None);
    void RecordAo(std::uint16_t& view, const PostTargets& t, Set& s, float radius, float strength, float power, float depthFar);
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
