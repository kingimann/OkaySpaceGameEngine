#pragma once
// ---------------------------------------------------------------------------
// The scene's post-processing chain on the RHI (docs/rendering/rhi.md, migration step 3). One chain for
// every renderer and backend: before it, the same effects were written four times (GLSL in the OpenGL
// renderer, HLSL shared by the Direct3D renderers, C++ in the software renderer, and the RHI bloom).
//
// Each effect's shader is written ONCE, in OkayShader (the engine's own shading language), and compiled by the
// OkayShader compiler into GLSL (OpenGL), HLSL (Direct3D 11 and 12), MSL (Metal) and the CPU program the Software
// device runs (rhi::ShaderFromPass, SurfaceShader.hpp). The sources are in PostChain.cpp (kPostSources).
//
// The chain, in order (the OpenGL renderer's, which the Direct3D 11 renderer matched):
//   1. ambient occlusion: 12 taps on a golden-angle spiral over a linear depth image (SsaoMath.hpp), one gaussian
//      round, multiplied onto the frame (strength, power: PostQualityMath.hpp);
//   2. bloom: a bright pass with a soft knee and a 2 x 2 downsample to half size, two gaussian rounds, a second
//      downsample to quarter size and two wider rounds;
//   3. the uber pass: exposure, both bloom levels added, the tone curve (none / ACES / filmic) and display gamma
//      for a linear frame, colour grading (white balance, saturation, contrast, lift / gain, gamma) and the
//      vignette, written as "colour at coverage" so the host's sky behind empty pixels is darkened too;
//   4. depth of field: a premultiplied half-size copy, two gaussian rounds, mixed in by the circle of confusion
//      (DofMath.hpp);
//   5. edge smoothing (the scene's "fxaa" switch; provenance audit A3: our own pass).
// BloomPass (BloomPass.hpp) is the glow for frames without this chain; it runs the same shader programs.
//
// Depth image: linear depth / far in 0..1, either packed in an RGBA8 image (value = r + g / 255, the OpenGL
// renderer's depth pre-pass) or a float image (g = 0, the Direct3D renderers'); the chain reads r + g / 255 with a
// nearest-texel sampler, so both work unchanged. Written by us; see PostChain.cpp for the sources of each effect.
// ---------------------------------------------------------------------------
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Scene/Scene.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace rhi {

/// What the chain does this frame. Everything off / neutral by default.
struct PostChainSettings {
    // 1. ambient occlusion
    bool  ao = false;
    float aoRadius = 0.5f, aoStrength = 0.8f, aoPower = 1.0f;
    float depthFar = 150.0f;       ///< world distance depth 1.0 stands for (ssao::kFar)
    // 2. bloom
    bool  bloom = false;
    float bloomThreshold = 1.0f, bloomIntensity = 0.6f, bloomRadius = 1.0f, bloomSoftness = 0.0f;
    // 3. uber pass
    float exposure = 1.0f;
    bool  linearIn = false;        ///< the frame is linear light (HDR target): tone curve + display gamma
    int   tonemap = 1;             ///< 0 none (clamp), 1 ACES, 2 filmic (Scene::RenderSettings::PostSettings)
    bool  grade = false;
    float temperature = 0.0f, tint = 0.0f, saturation = 1.0f, contrast = 1.0f;
    float lift[3] = {0, 0, 0}, gamma[3] = {0, 0, 0}, gain[3] = {0, 0, 0};
    float vignette = 0.0f, vignetteSmooth = 0.5f;
    // 4. depth of field
    bool  dof = false;
    float dofFocus = 10.0f, dofRange = 8.0f;
    // 5. edge smoothing
    bool  edgeSmooth = false;
    // OkayRenderer's camera effects (PostPasses; CameraEffects.hpp). The RHI chain of the old renderers ignores them.
    bool  autoExposure = false;
    float exposureCompensation = 0.0f, adaptationSpeed = 1.5f;
    std::string lut;               ///< the 3D lookup table's file ("" none)
    float lutStrength = 1.0f;
    float dofFStop = 0.0f, dofFocalLength = 50.0f, dofSensorHeight = 24.0f;   ///< fStop 0: the focus range
    bool  motionBlur = false;
    float motionShutter = 0.5f;
    float grain = 0.0f, grainSize = 1.0f;
    float lensFlare = 0.0f;        ///< the lens flare's strength (0: none)
};

/// The textures one frame of the chain reads and writes (all made by the caller or wrapped from a renderer).
struct PostFrame {
    TextureHandle frame;           ///< the resolved scene, RGBA8 or RGBA16F, a render target (AO is multiplied into it)
    int w = 0, h = 0;
    bool hdr = false;              ///< frame is RGBA16F: the bloom targets are made RGBA16F too
    TextureHandle depth;           ///< linear depth (see above); needed for ao and dof, else may be empty
    int dw = 0, dh = 0;
    TextureHandle out;             ///< w x h RGBA8 render target that receives the display image
};

/// Indices of the passes' programs, in PostSources() order. kBright and kAdd are BloomPass's (the glow without the
/// chain); the chain uses the rest.
enum PostProg { kPostBlur = 0, kPostBlurRgba, kPostAo, kPostAoApply, kPostDown, kPostUber, kPostDofCopy, kPostDof,
                kPostEdge, kPostBright, kPostAdd, kPostProgCount };

/// One effect's OkayShader source (name, text); PostSources()[i] is program i.
struct PostSource { const char* name; std::string text; };
const std::vector<PostSource>& PostSources();
/// Every program as a shader description for every backend, in PostProg order, compiled once per process. Lets the
/// HLSL and MSL text checks run where those backends do not exist. Empty (and `error` set) if a source did not
/// compile, which the `rhi` test rules out.
const std::vector<ShaderDesc>& PostShaderDescs(std::string* error = nullptr);
/// Property names of program `prog` in uniform order (property i at byte 16 + 16 i; bytes 0..15 hold the time).
const std::vector<std::string>& PostProgramProps(int prog);
/// The uniform block of one draw of a pass program, filled by property name.
struct PostUniforms {
    explicit PostUniforms(int prog);
    PostUniforms& Set(const char* name, float a, float b = 0.0f, float c = 0.0f);
    const float* Data() const { return v; }
    std::uint32_t Bytes() const { return bytes; }
private:
    int p = 0;
    std::uint32_t bytes = 16;
    float v[4 * 24] = {};
};
/// Pipeline description of a pass program (the full-screen quad layout; `blend` as the pass needs).
PipelineDesc PostPipelineDesc(ShaderHandle shader, const char* name, const BlendState& blend = BlendState{});
/// The two triangles every full-screen pass draws (6 vec2 clip positions, counter-clockwise).
extern const float kPostQuad[12];

/// A texture a pass reads, with a linear sampler or (nearest) a nearest-texel one (depth images).
struct PostBind { TextureHandle tex; bool nearest = false; };

class PostChain {
public:
    PostChain() = default;
    ~PostChain() { Shutdown(); }
    PostChain(const PostChain&) = delete;
    PostChain& operator=(const PostChain&) = delete;

    /// Make the passes' shaders and pipelines on `dev`. False when one fails (Error() says why).
    bool Init(Device& dev);
    void Shutdown();
    bool Ready() const { return m_dev != nullptr; }
    const std::string& Error() const { return m_error; }

    /// The whole chain: frame (+ depth) -> out. Steps whose switch is off are skipped; the uber pass always runs.
    /// Ambient occlusion and depth of field need f.depth; without it they are skipped.
    bool Apply(const PostFrame& f, const PostChainSettings& s);
    /// Only step 1, multiplied onto f.frame (renderers without the chain that still have Ambient Occlusion on).
    bool ApplyAo(const PostFrame& f, float radius, float strength, float power, float depthFar);

    static constexpr int kMaxSizes = 4;   ///< target sets kept (one per frame size and format, oldest forgotten)
    int TargetSets() const { return (int)m_sets.size(); }
    /// Passes (draws) recorded by the last Apply / ApplyAo (tests and statistics).
    int LastPasses() const { return m_lastPasses; }

private:
    struct Set {
        int w = 0, h = 0; bool hdr = false;
        TextureHandle bA, bB, bC, bD;       // half and quarter size, frame format (bloom, depth of field)
        TextureHandle ping[2];              // full size RGBA8
        TextureHandle aoA, aoB;             // depth size, RGBA8 (made when first needed)
        int dw = 0, dh = 0;
        std::uint64_t lastUse = 0;
    };
    Set* EnsureSet(const PostFrame& f);
    bool EnsureAo(Set& s, int dw, int dh);
    void Pass(TextureHandle dst, LoadOp load, PipelineHandle pipe, const PostUniforms& u, PostBind t0, PostBind t1 = PostBind{},
              PostBind t2 = PostBind{});
    void RecordAo(const PostFrame& f, Set& s, float radius, float strength, float power, float depthFar);
    void DestroySet(Set& s);

    Device* m_dev = nullptr;
    ShaderHandle m_shader[kPostProgCount];
    PipelineHandle m_pipe[kPostProgCount];   // kPostAoApply: frame *= ao blending
    BufferHandle m_quad;
    SamplerHandle m_linear, m_nearest;
    std::vector<Set> m_sets;
    std::uint64_t m_use = 0;
    CommandList m_list;
    int m_lastPasses = 0;
    std::string m_error;
};

/// Build the chain's settings from a scene's render settings and the process-wide switches (the View > Lighting
/// Bloom and Ambient Occlusion controls), as both GPU renderers did: the scene's own switch wins, else the
/// process-wide one with its values. `hdr`: the frame is linear (RGBA16F).
PostChainSettings PostSettingsFor(const Scene::RenderSettings& rs, bool hdr);

} // namespace rhi
} // namespace okay
