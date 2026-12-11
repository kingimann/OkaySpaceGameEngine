#pragma once
// ---------------------------------------------------------------------------
// The particle pass on the RHI: the scene's Particle Systems drawn as camera-facing quads INSIDE the 3D frame,
// one instanced draw per system (docs/rendering/rhi.md, "Particles"). The simulation stays on the CPU
// (ParticleSystem::Update); this pass only draws what it made:
//   * per particle one ParticleInstance (52 bytes: centre, half size, stretch, rotation, picture rectangle,
//     colour), all of a frame's systems in ONE reused dynamic buffer, uploaded once (Device::UpdateBufferDiscard);
//   * the quad's corners are turned to face the camera in the vertex stage (camera right and up vectors as
//     uniforms; Stretch mode lays the quad along the velocity instead), so the CPU writes 52 bytes a particle,
//     not four corners;
//   * depth-tested against the frame's real depth buffer (the renderer's own, wrapped with WrapGLFramebuffer /
//     WrapD3D11Targets), depth writes off, so geometry hides particles with no software occlusion pass;
//   * alpha-blended batches are sorted back to front on the CPU (a reused index buffer); additive batches are
//     not sorted (adding is order-free).
// The same pass runs on every RHI backend: GLSL (OpenGL), HLSL (Direct3D 11) and the same maths in C++ (Software,
// the reference the OpenGL picture is checked against in tests/test_rhi_gl.cpp).
//
// Written by us from the OpenGL 3.3 specification (instanced arrays, section 2.8.3; buffer orphaning, 2.9.2),
// Microsoft's public Direct3D 11 documentation (per-instance input elements, DrawIndexedInstanced, Map with
// WRITE_DISCARD) and the usual camera-facing quad ("billboard") construction from the camera's right and up axes.
// ---------------------------------------------------------------------------
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okay {
class Scene;
class GameObject;
namespace rhi {

/// One particle as the pass draws it: the per-instance vertex stream (52 bytes).
struct ParticleInstance {
    float pos[3] = {0, 0, 0};       ///< world-space centre
    float halfSize = 0.0f;          ///< half the quad's width, world units
    float stretch[3] = {0, 0, 0};   ///< Stretch mode: world direction x extra length in half sizes; zero: a plain billboard
    float rotation = 0.0f;          ///< radians, counter-clockwise on screen (billboards only)
    float uv[4] = {0, 0, 1, 1};     ///< picture rectangle u0 v0 u1 v1; v0 is the picture's top edge (row 0 uploaded first)
    std::uint8_t color[4] = {255, 255, 255, 255};   ///< tint, straight (not premultiplied) alpha
};
static_assert(sizeof(ParticleInstance) == 52, "ParticleInstance is the instance stream's layout");

enum class ParticleBlend : std::uint8_t { Alpha, Additive };

/// The camera the particles face. FromCamera takes what the renderers get (view-projection and eye).
struct ParticleView {
    Mat4 viewProj;
    Vec3 eye, right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, -1};
    bool linearColor = false;   ///< the target holds linear colour (the HDR post chain): colours are raised to 2.2
    /// right / up / forward from the rows of the view-projection matrix (any perspective or orthographic camera).
    /// `rowsTopDown`: the target is a renderer's own image whose row 0 is the TOP (NDC y = +1), as the Direct3D 11
    /// renderer's scene target, while the RHI stores row 0 at the bottom (Direct3D's rhiClip flips y for it). Clip y is
    /// then negated in viewProj so the particles land where the renderer drew the meshes; the axes (and so each quad's
    /// orientation and picture) are still the camera's own. Without it the particles came out mirrored top to bottom
    /// on Direct3D 11 (the Windows test run of 2026-12-04: the front puff missed the box it should cover).
    static ParticleView FromCamera(const Mat4& viewProj, const Vec3& eye, bool linearColor = false, bool rowsTopDown = false);
};

/// The pass's shader for every backend (GLSL, HLSL and the CPU functions): what Init makes. Also lets the HLSL
/// rules check (ValidateHlslDesc) run on platforms without Direct3D.
ShaderDesc ParticleShaderDesc();
/// The vertex layout: stream 0 the quad corner (vec2, per vertex), stream 1 a ParticleInstance (per instance).
VertexLayout ParticleLayout();

class ParticlePass {
public:
    ParticlePass() = default;
    ~ParticlePass() { Shutdown(); }
    ParticlePass(const ParticlePass&) = delete;
    ParticlePass& operator=(const ParticlePass&) = delete;

    /// Make the shader, the two pipelines (alpha, additive), the corner and index buffers, a 1x1 white picture and
    /// the sampler on `dev`. False when the device refused one (dev.LastError() says why).
    bool Init(Device& dev);
    void Shutdown();
    bool Ready() const { return m_dev != nullptr; }

    /// Start a frame: forget the batches gathered for the last one (the buffers are kept).
    void Begin(const ParticleView& view);
    /// One batch: `n` particles with one picture (an empty handle: the soft round puff, ParticleSystem's look with no
    /// texture) and one blend. Alpha batches are sorted back to front here. At most kMaxInstances a frame in all.
    void AddBatch(const ParticleInstance* p, std::size_t n, TextureHandle picture, ParticleBlend blend);
    /// Every live particle of the scene's active Particle Systems, one batch each (alpha blended: ParticleSystem has
    /// no blend setting yet). textureFor: the picture for a ParticleSystem::texture name (empty: the soft puff).
    /// Objects hidden from the camera (GameObject::HiddenFromCamera(ignore)) are left out.
    void AddScene(const Scene& scene, const std::function<TextureHandle(const std::string&)>& textureFor,
                  const GameObject* ignore = nullptr);
    /// Upload the frame's instances (one UpdateBufferDiscard) and record the draws into `cl`, which must be inside a
    /// render pass with the frame's colour and depth. False when the upload failed.
    bool Record(CommandList& cl);
    /// Begin a pass on (color, depth) that keeps their contents (LoadOp::Load), Record, end it and Submit: what the
    /// renderers call with their wrapped scene target. True with nothing to draw.
    bool Draw(TextureHandle color, TextureHandle depth);

    /// Off: one draw per particle (SetVertexStream offsets) instead of one per batch; the same picture. For the tests
    /// and the benchmark's comparison only.
    void SetInstanced(bool on) { m_instanced = on; }

    std::size_t Instances() const { return m_instances.size(); }   ///< particles gathered this frame
    std::size_t Batches() const { return m_batches.size(); }
    static constexpr std::size_t kMaxInstances = std::size_t(1) << 20;

    /// One batch of the frame: instances [first, first + count) of InstanceData(), one picture and blend; depth = the
    /// batch's mean distance along the view (draw the batches far to near).
    /// lighting / softness / shadows: the system's ParticleSystem::lighting, softness and receiveShadows (AddScene; an
    /// AddBatch batch is unlit and hard). Only OkayRenderer's particle pass reads them; Record draws as before.
    struct Batch { std::uint32_t first = 0, count = 0; TextureHandle picture; ParticleBlend blend = ParticleBlend::Alpha; float depth = 0.0f;
                   float lighting = 0.0f, softness = 0.0f; bool shadows = false; bool castShadows = false;
                   /// Round 15: a flipbook whose frames are mixed (SheetData holds the next frame's offset and its share).
                   bool sheetBlend = false; };
    /// What Begin / AddBatch / AddScene gathered, sorted as Record draws it within each batch: for a renderer that draws
    /// the instances itself (OkayRenderer's particle pass gathers through here without a device: Init is not needed).
    const std::vector<ParticleInstance>& InstanceData() const { return m_instances; }
    /// Round 12: per instance of InstanceData(), three floats: how far it moved in its system's last step (its velocity
    /// times ParticleSystem::LastStep(); zero for AddBatch's). OkayRenderer's motion picture reads it.
    const std::vector<float>& MoveData() const { return m_moves; }
    /// Round 15: per instance of InstanceData(), three floats for a flipbook batch with sheetBlend: the next frame's cell
    /// offset in u and v from this one's, and how much of it to mix in (0 elsewhere).
    const std::vector<float>& SheetData() const { return m_sheet; }
    const std::vector<Batch>& BatchData() const { return m_batches; }

private:
    bool EnsureCapacity(std::size_t n);
    Device* m_dev = nullptr;
    ShaderHandle m_shader;
    PipelineHandle m_alpha, m_additive;
    BufferHandle m_corners, m_indices, m_instanceBuf;
    std::size_t m_capacity = 0;   // instances m_instanceBuf holds
    TextureHandle m_white;
    SamplerHandle m_linear;
    ParticleView m_view;
    bool m_instanced = true;
    std::vector<ParticleInstance> m_instances;   // the frame's instances, batch after batch (reused)
    std::vector<float> m_moves;                  // 3 per instance (MoveData)
    std::vector<float> m_sheet;                  // 3 per instance (SheetData)
    std::vector<Batch> m_batches;
    std::vector<std::uint64_t> m_order;          // sort scratch (reused): back-to-front key << 32 | index
    std::vector<std::size_t> m_batchOrder;
    CommandList m_list;
};

} // namespace rhi
} // namespace okay
