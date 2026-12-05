#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer: the engine-facing device API (docs/rendering/okay_renderer.md).
//
// Everything the engine and the editor draw with OkayRenderer goes through these plain types and the abstract Device.
// No bgfx, bx or bimg type appears here: the one implementation that talks to bgfx lives in
// engine/src/Render/OkayRenderer/bgfx/ and is the only code allowed to include their headers
// (scripts/branch_lint.py bgfx fails otherwise). The C interface for other languages (OkayScript later) is
// OkayRendererC.h, built on the same calls.
//
// Conventions (the engine's, so callers convert nothing):
//   * matrices are column-major float[16] (okay::Mat4::m), clip space is OpenGL's (-w..w on all three axes);
//     a device whose depth range is 0..w remaps it in the vertex stage (Caps::homogeneousDepth tells shaders which);
//   * pictures given to and read from the device are RGBA8, rows top-down; render targets read back top-down too.
// ---------------------------------------------------------------------------------------------------------------------
#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {

/// The graphics API a device runs on. Auto is only a request ("pick for me"); a running device is never Auto.
enum class Backend : std::uint8_t {
    Auto,
    Direct3D11,
    Direct3D12,
    Vulkan,
    OpenGL,       ///< desktop OpenGL 4.3, or OpenGL ES 3.0 on the web and Android builds
    Metal,
    Software,     ///< our CPU software renderer (RenderMeshesSS): the emergency fallback, no Device
    Noop,         ///< bgfx's Noop renderer: every call accepted, nothing drawn (API and logic tests)
    Count
};

/// The shading language a device takes program sources in.
enum class ShaderLanguage : std::uint8_t {
    None,
    Glsl430,      ///< GLSL 4.30 core without the #version line (OpenGL; also accepted by Noop)
    Hlsl5,        ///< HLSL shader model 5 text, compiled at run time (Direct3D 11 and 12, Windows only)
    SpirV,        ///< SPIR-V (Vulkan): not produced for OkayRenderer programs yet
    Msl,          ///< Metal Shading Language (Metal): not produced for OkayRenderer programs yet
};

/// What the running device can do. Filled once after it starts.
struct Caps {
    Backend backend = Backend::Software;
    std::string rendererName;               ///< "OpenGL", "Direct3D 11", "Noop", ...
    std::string adapter;                    ///< vendor and device ids when the API reports them ("pci 10de:2484")
    ShaderLanguage shaderLanguage = ShaderLanguage::None;
    bool homogeneousDepth = true;           ///< clip z is -w..w (OpenGL); false: 0..w (Direct3D, Vulkan, Metal)
    bool originBottomLeft = true;           ///< texture row 0 is the bottom of a rendered picture (OpenGL)
    bool index32 = false;                   ///< 32-bit index buffers
    bool softwareRasterizer = false;        ///< the API runs on a CPU rasterizer (Mesa llvmpipe, WARP)
    std::uint32_t maxTextureSize = 0;
    std::uint32_t maxViews = 0;
    std::uint32_t maxTextureSamplers = 0;
    std::uint8_t maxSamples = 1;            ///< the most samples per pixel a render target can have (MSAA)
    bool gpuTiming = false;                 ///< FrameStats::gpuMs is measured (timer queries)
    bool instancing = false;                ///< SetTransientInstances works
};

/// Resource handles: small ids (an id may be given again after its resource was destroyed). id 0xffff = none.
struct VertexBufferHandle { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct IndexBufferHandle  { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct TextureHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct RenderTargetHandle { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct ProgramHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct UniformHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };

enum class Attrib : std::uint8_t { Position, Normal, Tangent, Color0, TexCoord0, TexCoord1, Count };

/// One vertex stream: float attributes, packed in order.
struct VertexLayout {
    struct Element { Attrib attrib = Attrib::Position; std::uint8_t floats = 3; };
    Element elements[8];
    std::uint8_t count = 0;
    VertexLayout& Add(Attrib a, std::uint8_t floats) { if (count < 8) elements[count++] = Element{a, floats}; return *this; }
    std::uint32_t Stride() const { std::uint32_t s = 0; for (int i = 0; i < count; ++i) s += elements[i].floats * 4u; return s; }
};

enum class TextureFormat : std::uint8_t { RGBA8, RGBA16F, Depth24, Depth32F };

/// Sampling of a texture stage.
struct SamplerDesc {
    bool linear = true;          ///< bilinear; false = nearest
    bool clamp = false;          ///< clamp to edge; false = repeat
    bool compareLessEqual = false;   ///< a depth texture sampled as a shadow map (hardware depth compare, 0 or 1 per tap)
};

struct TextureDesc {
    int width = 0, height = 0;
    TextureFormat format = TextureFormat::RGBA8;
    SamplerDesc sampler;
};

/// An off-screen target: a colour picture and/or a depth buffer. A sampled depth target is a shadow map.
struct RenderTargetDesc {
    int width = 0, height = 0;
    bool color = true;
    TextureFormat colorFormat = TextureFormat::RGBA8;
    bool depth = true;
    TextureFormat depthFormat = TextureFormat::Depth24;
    bool depthSampled = false;   ///< the depth buffer can be bound as a texture (RenderTargetDepth)
    bool readBack = false;       ///< ReadRenderTarget works on it (a CPU copy is kept ready)
    /// Samples per pixel: 1, 2, 4, 8 or 16 (multisampling). The colour is resolved to one sample when it is sampled or
    /// read back; a multisampled depth buffer cannot be sampled (depthSampled is ignored). A count the device cannot do
    /// is lowered to the nearest one it can (Caps::maxSamples).
    std::uint8_t samples = 1;
};

/// Sampler: a 2D picture; ShadowSampler: a depth texture read with a hardware depth compare (a shadow map).
enum class UniformType : std::uint8_t { Vec4, Mat4, Sampler, ShadowSampler };

struct UniformDecl {
    std::string name;
    UniformType type = UniformType::Vec4;
    std::uint16_t count = 1;     ///< array length
};

/// A program's sources, one entry per shading language it was written in. The device takes the one it runs.
/// The device writes the declarations itself, from ProgramDesc::uniforms and ::attribs, so the stages hold only the rest:
///   GLSL 4.30: `uniform vec4 name[count]; uniform mat4 name; uniform sampler2D name; uniform sampler2DShadow name;`
///              vertex inputs a_position, a_normal, a_tangent, a_color0, a_texcoord0, a_texcoord1; the fragment stage
///              writes `bgfx_FragColor` (declared for it). Varyings are the stages' own `out` / `in` lines.
///   HLSL 5:    one `cbuffer` at b0 holding every Vec4 / Mat4 in declaration order (column-major), sampler i as
///              `Texture2D <name>Tex : register(ti)` with `SamplerState` (or `SamplerComparisonState`) `<name>Smp :
///              register(si)`; entry point `main` in both stages (ShaderCompile.hpp CompileHlsl); vertex inputs use the semantics POSITION, NORMAL, TANGENT,
///              COLOR0, TEXCOORD0, TEXCOORD1.
///   Both get OKR_SAMPLE(name, uv) and OKR_SHADOW(name, uvz) to read a picture or a shadow map.
///   bgfx's own uniform names (u_model, u_view, u_proj, u_viewProj, u_modelViewProj ...) are refused.
struct ProgramSource {
    ShaderLanguage language = ShaderLanguage::None;
    std::string vertex, fragment;
};

/// Both stages already built as bgfx shader containers for one language: what OkayRenderer's shader pipeline makes from an
/// .okayshader program (ShaderCompile.hpp BuildProgram, ShaderBinary.hpp), the way SPIR-V (Vulkan) and MSL (Metal)
/// programs reach a device. The uniform list in ProgramDesc must name the uniforms the containers read.
struct ProgramBinary {
    ShaderLanguage language = ShaderLanguage::None;
    std::vector<std::uint8_t> vertex, fragment;
};

struct ProgramDesc {
    std::string name;
    std::vector<ProgramSource> sources;
    std::vector<ProgramBinary> binaries;   ///< used before `sources` when one matches the device's language
    std::vector<UniformDecl> uniforms;   ///< every uniform and sampler either stage reads (GLSL names = HLSL names)
    std::vector<Attrib> attribs;         ///< the vertex inputs, in the vertex stage's order
};

/// A program the OkayRenderer shader pipeline built (ShaderCompile.hpp: okr::BuildProgram, the shader cache or the hot-reload
/// library) for this device's target (ShaderTargetFor(caps.backend)): the two bgfx shader files as they are, and the
/// uniforms and samplers either stage reads (okr::UniformsOf), so FindUniform knows them by name.
struct ProgramBinaryDesc {
    std::string name;
    std::vector<std::uint8_t> vertex, fragment;
    std::vector<UniformDecl> uniforms;
};

/// A view: a numbered pass drawn in order (view 0 first) into a target (none = the device's own back buffer).
struct ViewDesc {
    RenderTargetHandle target;
    int x = 0, y = 0, width = 0, height = 0;
    bool clearColor = false;
    float clear[4] = {0, 0, 0, 0};
    bool clearDepth = false;
    float clearDepthValue = 1.0f;
    bool sequential = true;      ///< draw in submit order (the scene sorts its items itself)
    /// The view's camera, for programs that read bgfx's own camera uniforms (u_viewProj, u_invViewProj, u_view,
    /// u_proj, u_modelViewProj, ...): column-major, OpenGL clip space as everywhere here. Without it those are identity.
    bool camera = false;
    float view[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float proj[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

/// Fixed-function state of one draw.
struct RenderState {
    enum class Depth : std::uint8_t { Off, Less, LessEqual };
    enum class Cull : std::uint8_t { None, Back, Front };   ///< counter-clockwise front faces
    Depth depth = Depth::Less;
    bool depthWrite = true;
    bool colorWrite = true;
    bool alphaWrite = true;
    bool alphaBlend = false;     ///< src*a + dst*(1-a) on all four channels (same as blend = Blend::Alpha)
    /// How the colour is combined with the target (used when alphaBlend is false):
    ///   Alpha     colour and alpha: src*a + dst*(1-a)
    ///   Over      colour src*a + dst*(1-a), alpha a + dst*(1-a): the coverage grows (particles over a cleared sky)
    ///   Add       colour src*a + dst, alpha kept
    ///   Sum       colour and alpha: src + dst
    ///   Multiply  colour and alpha: src * dst (a picture multiplied onto the target)
    enum class Blend : std::uint8_t { None, Alpha, Over, Add, Sum, Multiply };
    Blend blend = Blend::None;
    Cull cull = Cull::Back;
};

/// Counts of the last finished frame, kept by the device itself (they do not depend on the API reporting them).
struct FrameStats {
    std::uint32_t draws = 0;
    std::uint32_t views = 0;
    std::uint64_t frame = 0;
    std::uint64_t triangles = 0;        ///< primitives the API drew in that frame (as bgfx counted them)
    std::uint32_t blits = 0;            ///< texture copies (the read-back's among them)
    double cpuMs = 0.0;                 ///< the device's own CPU time to run the frame
    /// GPU time of the newest frame the timer queries have answered for (Caps::gpuTiming; may lag a frame or two);
    /// negative when not measured.
    double gpuMs = -1.0;
    std::uint64_t gpuFrame = 0;         ///< which frame gpuMs belongs to (the API's frame number, as apiFrame)
    std::uint64_t apiFrame = 0;         ///< the API's number of the frame that drew (GpuTime finds its GPU time later)
    std::int64_t textureBytes = -1;     ///< memory of textures and render targets as the device counts it (-1: unknown)
    std::uint32_t uploads = 0;          ///< buffers and textures created or updated during the frame
    std::uint64_t uploadBytes = 0;
    std::uint32_t readbacks = 0;        ///< ReadRenderTarget calls
};

/// The device. One per process: the bgfx device is a process-wide singleton (CreateDevice refuses a second one).
class Device {
public:
    virtual ~Device() = default;

    virtual const Caps& GetCaps() const = 0;
    /// Why the last call that returned an invalid handle or false failed; empty when it did not.
    virtual const std::string& LastError() const = 0;
    /// True after the API reported a fatal error (device lost, a shader the driver refused). Nothing more is drawn;
    /// the owner (OkayRenderer) falls back to the software renderer.
    virtual bool Failed() const = 0;

    virtual VertexBufferHandle CreateVertexBuffer(const VertexLayout& layout, const void* data, std::uint32_t vertexCount) = 0;
    virtual IndexBufferHandle  CreateIndexBuffer(const std::uint32_t* indices, std::uint32_t count) = 0;
    /// `rgba` is width*height RGBA8, rows top-down (row 0 is texture coordinate v = 0); null leaves it undefined.
    virtual TextureHandle      CreateTexture(const TextureDesc& desc, const void* rgba) = 0;
    virtual RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc) = 0;
    /// The colour or depth texture of a target, to sample in a later view.
    virtual TextureHandle      RenderTargetColor(RenderTargetHandle rt) = 0;
    virtual TextureHandle      RenderTargetDepth(RenderTargetHandle rt) = 0;
    /// Invalid (with LastError) when the device has no source in its language or the driver refuses it.
    virtual ProgramHandle      CreateProgram(const ProgramDesc& desc) = 0;
    /// A program from bgfx shader files the shader pipeline made (ProgramBinaryDesc). Invalid (with LastError) when bgfx
    /// refuses a file, the two stages do not pair or the driver refuses the code.
    virtual ProgramHandle      CreateProgramFromBinaries(const ProgramBinaryDesc& desc) = 0;
    /// A uniform of `program` by name (as declared in its ProgramDesc or ProgramBinaryDesc).
    virtual UniformHandle      FindUniform(ProgramHandle program, const std::string& name) = 0;

    virtual void Destroy(VertexBufferHandle h) = 0;
    virtual void Destroy(IndexBufferHandle h) = 0;
    virtual void Destroy(TextureHandle h) = 0;
    virtual void Destroy(RenderTargetHandle h) = 0;
    virtual void Destroy(ProgramHandle h) = 0;

    virtual void SetView(std::uint16_t view, const ViewDesc& desc) = 0;

    // ---- one draw: set what it needs, then Submit (which clears the draw's settings) ----
    virtual void SetUniform(UniformHandle u, const float* values, std::uint16_t count = 1) = 0;
    virtual void SetTexture(std::uint8_t stage, UniformHandle sampler, TextureHandle tex, const SamplerDesc& s) = 0;
    virtual void SetVertexBuffer(VertexBufferHandle vb) = 0;
    /// Vertices for this draw only (copied now; gone after the frame). False when the frame's space ran out.
    virtual bool SetTransientVertices(const VertexLayout& layout, const void* data, std::uint32_t vertexCount) = 0;
    /// Per-instance data for this draw only (instancing, Caps::instancing): `count` records of `stride` bytes (a
    /// multiple of 16, at most 64), read by the vertex stage as i_data0, i_data1, ... (one vec4 per 16 bytes). The
    /// draw is repeated once per record. False when the frame's space ran out or instancing is missing.
    virtual bool SetTransientInstances(const void* data, std::uint32_t count, std::uint16_t stride) = 0;
    /// The object's matrix (column-major) for programs that read bgfx's u_model / u_modelViewProj.
    virtual void SetTransform(const float* model) = 0;
    virtual void SetIndexBuffer(IndexBufferHandle ib, std::uint32_t first = 0, std::uint32_t count = 0xffffffffu) = 0;
    virtual void SetState(const RenderState& s) = 0;
    virtual void Submit(std::uint16_t view, ProgramHandle program) = 0;

    /// Finish the frame: every view is drawn, in order.
    virtual void Frame() = 0;
    /// Copy a readBack target's colour into `rgbaTopDown` (width*height*4 bytes). Runs the frames this takes (one or two);
    /// false when the target is not readable or the device failed.
    virtual bool ReadRenderTarget(RenderTargetHandle rt, std::uint8_t* rgbaTopDown) = 0;
    virtual FrameStats LastFrame() const = 0;
    /// The GPU time of API frame `apiFrame` (FrameStats::apiFrame) once the timer queries have answered for it (a frame
    /// or two later). False while unknown or when the device has no timer.
    virtual bool GpuTime(std::uint64_t apiFrame, double& ms) const = 0;
};

const char* BackendName(Backend b);
/// "d3d11", "d3d12", "vulkan", "gl" / "opengl", "metal", "software" / "cpu", "noop", "auto" (any case). False for anything else.
bool ParseBackend(const char* text, Backend& out);
const char* ShaderLanguageName(ShaderLanguage l);

} // namespace okr
} // namespace okay
