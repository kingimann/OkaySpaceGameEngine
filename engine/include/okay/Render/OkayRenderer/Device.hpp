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
    std::uint16_t maxTransforms = 1;        ///< matrices one SetTransform may give a draw (u_model's size)

    // ---- textures: formats and cube textures (CreateTextureLevels) ----
    /// Bit (1 << TextureFormat) set: 2D textures of that format are sampled natively. TextureFormatNative() reads it.
    std::uint32_t textureFormats = 0;
    /// Bit set: the device takes 2D textures of that format but decodes them to RGBA8 on the CPU when they are made
    /// (bgfx's own decode, for a format the API lacks): they look the same and use four bytes a texel.
    std::uint32_t emulatedFormats = 0;
    /// Bit set: cube textures of that format can be made (natively or decoded as above).
    std::uint32_t cubeFormats = 0;
    /// Bit set (1 << TextureFormat): CreateCubeTarget can make cube render targets of that format (cube render target block).
    std::uint32_t cubeTargetFormats = 0;
    /// Bit set (1 << TextureFormat): 2D render targets of that format can be drawn into and sampled (round 8: RGBA32F).
    std::uint32_t targetFormats = 0;
};

/// Resource handles: small ids (an id may be given again after its resource was destroyed). id 0xffff = none.
struct VertexBufferHandle { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct IndexBufferHandle  { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct TextureHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct RenderTargetHandle { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct ProgramHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct UniformHandle      { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };

/// Vertex inputs. Indices and Weight: four joint indices and four weights (GPU skinning), read as a_indices / a_weight.
enum class Attrib : std::uint8_t { Position, Normal, Tangent, Color0, TexCoord0, TexCoord1, Indices, Weight, Count };

/// One vertex stream: float attributes, packed in order.
struct VertexLayout {
    struct Element { Attrib attrib = Attrib::Position; std::uint8_t floats = 3; };
    Element elements[8];
    std::uint8_t count = 0;
    VertexLayout& Add(Attrib a, std::uint8_t floats) { if (count < 8) elements[count++] = Element{a, floats}; return *this; }
    std::uint32_t Stride() const { std::uint32_t s = 0; for (int i = 0; i < count; ++i) s += elements[i].floats * 4u; return s; }
};

/// Colour, depth and block-compressed formats. The block formats (4 x 4 texels a block, CreateTextureLevels only):
/// BC1 (RGB + 1-bit alpha, 8 bytes a block), BC2 (explicit 4-bit alpha, 16), BC3 (interpolated alpha, 16), BC4 (one
/// channel, read as red, 8), BC5 (two channels, red and green, 16), BC6H (unsigned half-float RGB, HDR, 16), BC7 (RGBA,
/// 16). Which ones a device has: Caps::textureFormats / emulatedFormats (TextureFormatUsable).
/// RGBA32F (last, so the earlier values stay the C interface's okr_format): four 32-bit floats, render targets that hold
/// whole numbers exactly (the screen shadows pack three 8-bit values in each channel; round 8).
enum class TextureFormat : std::uint8_t { RGBA8, RGBA16F, Depth24, Depth32F, BC1, BC2, BC3, BC4, BC5, BC6H, BC7, RGBA32F };

// ---- Compressed, cube and partly resident textures (CreateTextureLevels; docs/rendering/okay_renderer.md "Textures") ----
/// One level of one face for CreateTextureLevels: its bytes in the texture's format (TextureLevelBytes).
struct TextureLevel {
    const void* data = nullptr;
    std::uint32_t bytes = 0;
};
/// Bytes of one w x h level of `f`: RGBA8 4 a texel, RGBA16F 8, RGBA32F 16 (rows top-down, no padding); a block format 8 or 16 per
/// 4 x 4 block, edge blocks whole (a 1 x 1 level is one block). 0 for depth formats or a bad size.
std::uint32_t TextureLevelBytes(TextureFormat f, int w, int h);
/// True for BC1 ... BC7.
inline bool IsBlockFormat(TextureFormat f) { return f >= TextureFormat::BC1 && f <= TextureFormat::BC7; }
inline bool TextureFormatNative(const Caps& c, TextureFormat f) { return ((c.textureFormats >> (unsigned)f) & 1u) != 0; }
/// The device takes `f` at all (natively or decoded at creation); `cube`: as a cube texture.
inline bool TextureFormatUsable(const Caps& c, TextureFormat f, bool cube = false) {
    const std::uint32_t bit = 1u << (unsigned)f;
    return cube ? (c.cubeFormats & bit) != 0 : ((c.textureFormats | c.emulatedFormats) & bit) != 0;
}
// ---- end of the texture block ----

/// Sampling of a texture stage.
struct SamplerDesc {
    bool linear = true;          ///< bilinear; false = nearest (also between mip levels)
    bool clamp = false;          ///< clamp to edge; false = repeat
    bool mirror = false;         ///< mirrored repeat (when not clamped)
    bool mipNearest = false;     ///< the nearest mip level instead of a blend of two (bilinear rather than trilinear)
    bool anisotropic = false;    ///< anisotropic filtering at the device's maximum (textures seen at grazing angles)
    bool compareLessEqual = false;   ///< a depth texture sampled as a shadow map (hardware depth compare, 0 or 1 per tap)
};

struct TextureDesc {
    int width = 0, height = 0;
    TextureFormat format = TextureFormat::RGBA8;
    SamplerDesc sampler;
    /// A mip chain (RGBA8): `mipCount` levels, level i at mipLevels[i], each half the size of the one before (at least 1)
    /// down to 1 x 1; level 0 is `rgba` of CreateTexture. 0 or 1: no mip levels. A chain that is not complete is ignored.
    const void* const* mipLevels = nullptr;
    int mipCount = 0;
    /// CreateTextureLevels only: a cube texture, six square faces (width == height) in the order +X, -X, +Y, -Y, +Z, -Z.
    /// A face's row 0 is t = 0 and its first texel s = 0 of the face as the cube map face selection of OpenGL and
    /// Direct3D defines them (the same on both): a direction picks the face of its largest axis, then s and t.
    bool cube = false;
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
    /// Round 13: draw against another target's depth buffer instead of a new one (`depth` is then ignored): the same size
    /// and samples. The see-through surfaces' weighted sums are drawn against the colour pass's depth this way.
    RenderTargetHandle depthOf;
};

/// Sampler: a 2D picture; ShadowSampler: a depth texture read with a hardware depth compare (a shadow map).
enum class UniformType : std::uint8_t { Vec4, Mat4, Sampler, ShadowSampler };

struct UniformDecl {
    std::string name;
    UniformType type = UniformType::Vec4;
    std::uint16_t count = 1;     ///< array length
};

/// Both stages built as bgfx shader containers for one language: what OkayRenderer's shader pipeline makes from an
/// .okayshader program (ShaderCompile.hpp BuildProgram / ToProgramDesc). Every program reaches a device this way; there
/// are no hand-written shader sources.
struct ProgramBinary {
    ShaderLanguage language = ShaderLanguage::None;
    std::vector<std::uint8_t> vertex, fragment;
};

struct ProgramDesc {
    std::string name;
    std::vector<ProgramBinary> binaries;   ///< the device takes the one for its language
    std::vector<UniformDecl> uniforms;     ///< every uniform and sampler either stage reads (okr::UniformsOf); not bgfx's own names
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
    /// Pixels outside this rectangle (same coordinates as x, y) are not drawn; scissorWidth 0: no scissor. The clear
    /// still covers the whole view rectangle. Lets several views draw tiles of one target whose first view clears all
    /// of it at once (a whole-target clear is far cheaper than one clear per tile on some drivers).
    int scissorX = 0, scissorY = 0, scissorWidth = 0, scissorHeight = 0;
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
    ///   MultiplyMax  colour src * dst, alpha max(src, dst) (round 14: the shadow tint maps keep the nearest caster's depth)
    enum class Blend : std::uint8_t { None, Alpha, Over, Add, Sum, Multiply, MultiplyMax };
    Blend blend = Blend::None;
    Cull cull = Cull::Back;
};

/// The time one view took in a frame (Device::SetProfiling): CPU time to submit it, GPU time from the API's timer queries.
struct ViewTiming {
    std::uint16_t view = 0;
    double cpuMs = 0.0;
    double gpuMs = -1.0;      ///< negative: no GPU time for this view (no timer, or not answered yet)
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
    std::uint32_t readbacks = 0;        ///< ReadRenderTarget and StartRead calls (the CPU copy queued after the frame's draws)
    std::uint32_t streamReads = 0;      ///< read-back stream copies queued (StreamRead: before the frame's draws, nothing waits)
    std::uint32_t presents = 0;         ///< window and host targets drawn (frames shown without a read-back)
    /// Per view, in the order the API ran them (only while SetProfiling(true)): the newest GPU times the timer queries have
    /// answered for, which may be a frame or two old (as gpuMs).
    std::vector<ViewTiming> viewTimes;
};

/// How a device starts (CreateBgfxDevice). Everything off by default: headless, its own API device.
struct DeviceOptions {
    /// The host's own API device, so the device draws into the host's textures with no read-back (CreateHostTarget):
    /// ID3D11Device* for Direct3D 11; for OpenGL on Windows the host's HGLRC, current on this thread when the device starts.
    /// Null: the device makes its own.
    void* sharedDevice = nullptr;
    /// The backend `sharedDevice` belongs to (Direct3D 11 for a painter's ID3D11Device*). Any other backend the device tries
    /// starts on its own API device, as without one: a host's device is never handed to the wrong API.
    Backend sharedFor = Backend::Direct3D11;
    /// The native display for window targets on Linux (X11 Display*); null: the default display.
    void* nativeDisplay = nullptr;
    /// Direct3D 11 / 12 only: start on Windows' software adapter, WARP (DXGI's "Microsoft Basic Render Driver", vendor
    /// 0x1414, device 0x008C), even when a GPU is present. For CI and for comparing a GPU's pictures with a CPU rasterizer.
    /// A device asked for WARP that gets another adapter refuses to start (the reason names the adapter it got).
    /// OkayRenderer::Create sets it from OKAY_RENDERER_ADAPTER=warp. Other backends ignore it.
    bool softwareAdapter = false;
};

// ---- Compute and indirect draws (GPU-driven rendering, docs/rendering/okay_renderer.md "Stage 5") -------------------
// A compute program is an .okayshader `compute(x, y, z) { }` program (OkayShader.hpp), built by ShaderCompile's
// BuildProgram and handed over as a ComputeProgramDesc (okr::ToComputeProgramDesc). Its buffers are vec4 arrays
// (ComputeBuffer) and draw-command arrays (IndirectBuffer); both bind at the stage the compiler gave them
// (oshader::ProgramBuffer::stage, after the textures). A compute buffer is also usable as per-instance data
// (SetInstanceBuffer), so a compute pass can write what a draw reads without a trip through the CPU.
struct ComputeBufferHandle  { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
struct IndirectBufferHandle { std::uint16_t id = 0xffff; bool Valid() const { return id != 0xffff; } };
enum class BufferAccess : std::uint8_t { Read, Write, ReadWrite };
/// What the device can do here (bgfx's BGFX_CAPS_COMPUTE, BGFX_CAPS_DRAW_INDIRECT).
struct ComputeCaps {
    bool compute = false;        ///< compute programs, compute buffers and Dispatch
    bool drawIndirect = false;   ///< indirect buffers and SubmitIndirect
};
/// One compute stage in one language: a bgfx compute container (ShaderBinary.hpp, kind 'C').
struct ComputeBinary {
    ShaderLanguage language = ShaderLanguage::None;
    std::vector<std::uint8_t> code;
};
struct ComputeProgramDesc {
    std::string name;
    std::vector<ComputeBinary> binaries;   ///< the device takes the one for its language
    std::vector<UniformDecl> uniforms;     ///< every uniform and sampler it reads (okr::UniformsOf)
};
/// One indirect draw command's size in bytes (bgfx's BGFX_CONFIG_DRAW_INDIRECT_STRIDE): two uint4.
constexpr std::uint32_t kIndirectCommandBytes = 32;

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
    /// A texture from its levels in any colour format, 2D or cube (desc.cube): `levelCount` levels per face, 1 or the
    /// complete chain (optimize::FullMipCount, Optimize/MipBudget.hpp), largest first; a cube's faces one after the other (face 0's levels, then face
    /// 1's ...), so `levels` holds levelCount (2D) or 6 * levelCount (cube) entries, each exactly TextureLevelBytes long.
    /// desc.mipLevels / mipCount are not used. Invalid (LastError) for a wrong count or size, a cube that is not square,
    /// a format the device cannot take (TextureFormatUsable), or a block format whose top level is not a multiple of 4 on
    /// both sides (Direct3D refuses those; decode such a picture to RGBA8).
    virtual TextureHandle      CreateTextureLevels(const TextureDesc& desc, const TextureLevel* levels, int levelCount) = 0;
    virtual RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc) = 0;
    /// The colour or depth texture of a target, to sample in a later view.
    virtual TextureHandle      RenderTargetColor(RenderTargetHandle rt) = 0;
    virtual TextureHandle      RenderTargetDepth(RenderTargetHandle rt) = 0;
    /// A target that is a window (a swap chain): HWND on Windows, the X11 Window id on Linux, ANativeWindow* on Android,
    /// CAMetalLayer* on Apple. Colour only, w*h; Frame() shows what its view drew. Invalid (LastError) where the API
    /// cannot draw to a second window.
    virtual RenderTargetHandle CreateWindowTarget(void* nativeWindow, int width, int height) = 0;
    /// A target that is a texture the host made on the device it shared (DeviceOptions::sharedDevice): ID3D11Texture2D*
    /// (made with render-target binding) or an OpenGL texture name. Colour only, w*h RGBA8. Drawing into it needs no
    /// read-back: the host shows its texture. Invalid (LastError) when the device was not started on the host's device.
    virtual RenderTargetHandle CreateHostTarget(std::uint64_t nativeTexture, int width, int height) = 0;
    /// Invalid (with LastError) when the device has no source in its language or the driver refuses it.
    virtual ProgramHandle      CreateProgram(const ProgramDesc& desc) = 0;
    /// A uniform of `program` by name (as declared in its ProgramDesc).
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
    /// Vertices [first, first + count) of `vb` for this draw (all of them by default).
    virtual void SetVertexBuffer(VertexBufferHandle vb, std::uint32_t first = 0, std::uint32_t count = 0xffffffffu) = 0;
    /// Vertices for this draw only (copied now; gone after the frame). False when the frame's space ran out.
    virtual bool SetTransientVertices(const VertexLayout& layout, const void* data, std::uint32_t vertexCount) = 0;
    /// Per-instance data for this draw only (instancing, Caps::instancing): `count` records of `stride` bytes (a
    /// multiple of 16, at most 80: i_data0 .. i_data4, the five a bgfx shader declares), read by the vertex stage as i_data0,
    /// i_data1, ... (one vec4 per 16 bytes). The
    /// draw is repeated once per record. False when the frame's space ran out or instancing is missing.
    virtual bool SetTransientInstances(const void* data, std::uint32_t count, std::uint16_t stride) = 0;
    /// The object's matrix (column-major) for programs that read bgfx's u_model / u_modelViewProj; `count` > 1 fills
    /// u_model[0..count-1] (GPU skinning: one matrix per joint, at most Caps::maxTransforms).
    virtual void SetTransform(const float* model, std::uint16_t count = 1) = 0;
    virtual void SetIndexBuffer(IndexBufferHandle ib, std::uint32_t first = 0, std::uint32_t count = 0xffffffffu) = 0;
    virtual void SetState(const RenderState& s) = 0;
    virtual void Submit(std::uint16_t view, ProgramHandle program) = 0;

    /// Finish the frame: every view is drawn, in order.
    virtual void Frame() = 0;
    /// Copy a readBack target's colour into `rgbaTopDown` (width*height*4 bytes). Runs the frames this takes (one or two);
    /// false when the target is not readable or the device failed.
    virtual bool ReadRenderTarget(RenderTargetHandle rt, std::uint8_t* rgbaTopDown) = 0;
    virtual FrameStats LastFrame() const = 0;
    /// Time every view (FrameStats::viewTimes): bgfx's profiler, with a GPU timer query per view where the API has them.
    virtual void SetProfiling(bool on) = 0;
    /// The GPU time of API frame `apiFrame` (FrameStats::apiFrame) once the timer queries have answered for it (a frame
    /// or two later). False while unknown or when the device has no timer.
    virtual bool GpuTime(std::uint64_t apiFrame, double& ms) const = 0;

    // ---- Cube render targets (the environment light's and the reflection probes' bakes; EnvironmentLight.hpp) ----
    /// A cube texture views can draw into: `size` x `size` faces of `format` (RGBA8 or RGBA16F) with `mipCount` levels
    /// (1 .. the full chain), sampled like any cube texture (`texture <name> cube;`). Invalid (LastError) where the device
    /// cannot (Caps::cubeTargetFormats).
    virtual TextureHandle      CreateCubeTarget(int size, TextureFormat format, int mipCount) = 0;
    /// A render target on face `face` (0..5: +X, -X, +Y, -Y, +Z, -Z) and level `mip` of a cube made by CreateCubeTarget,
    /// with its own depth buffer when `depth` (scenes drawn into the face). The face's row 0 is t = 0, as for uploaded cube
    /// textures: a view drawing into it puts clip y = -1 at t = 0 where Caps::originBottomLeft, else at t = 1. Destroying
    /// the target leaves the cube alone; destroy the cube (Destroy(TextureHandle)) after its face targets.
    virtual RenderTargetHandle CubeFaceTarget(TextureHandle cube, int face, int mip, bool depth) = 0;
    // ---- end of the cube render target block ----
    // ---- compute and indirect draws (the block above the class) ----
    virtual ComputeCaps GetComputeCaps() const = 0;
    /// Invalid (LastError) without compute, without a build for the device's language, or when the driver refuses it.
    virtual ProgramHandle CreateComputeProgram(const ComputeProgramDesc& desc) = 0;
    /// `count` vec4 elements, filled from `data` (count * 16 bytes) or zero when null; read and written by compute
    /// programs, read by draws as per-instance data.
    /// `recordVec4s`: vec4s per record when the buffer is per-instance data (4: a matrix, i_data0..3), else 1.
    virtual ComputeBufferHandle CreateComputeBuffer(std::uint32_t count, const float* data = nullptr, std::uint16_t recordVec4s = 1) = 0;
    /// Elements [first, first + count) from the CPU (count * 16 bytes), seen by the next dispatch or draw. In a buffer of
    /// records, `first` is the start of a record.
    virtual void UpdateComputeBuffer(ComputeBufferHandle b, std::uint32_t first, const float* data, std::uint32_t count) = 0;
    /// `commands` draw commands (kIndirectCommandBytes each), written by compute programs.
    virtual IndirectBufferHandle CreateIndirectBuffer(std::uint32_t commands) = 0;
    virtual void Destroy(ComputeBufferHandle h) = 0;
    virtual void Destroy(IndirectBufferHandle h) = 0;
    /// Bind a buffer for the next Dispatch or draw at `stage` (the program's ProgramBuffer::stage; a draw's program reads it).
    virtual void SetComputeBuffer(std::uint8_t stage, ComputeBufferHandle b, BufferAccess access) = 0;
    virtual void SetComputeBuffer(std::uint8_t stage, IndirectBufferHandle b, BufferAccess access) = 0;
    /// Run `program` over x * y * z workgroups in `view` (in view order with the draws; uniforms and textures are set as
    /// for a draw). Clears the dispatch's settings.
    virtual void Dispatch(std::uint16_t view, ProgramHandle program, std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) = 0;
    /// Per-instance data for the next draw from a compute buffer: records [first, first + count) of the buffer's record
    /// size (CreateComputeBuffer's recordVec4s: i_data0 .. i_data<n-1>). An indirect command's first instance counts from `first`.
    virtual void SetInstanceBuffer(ComputeBufferHandle b, std::uint32_t first, std::uint32_t count) = 0;
    /// Draw with commands [first, first + count) of `indirect` (indexed when an index buffer is set, as by
    /// SetIndexBuffer, else plain). The vertex / index buffers, state and instance data are set as for Submit.
    virtual void SubmitIndirect(std::uint16_t view, ProgramHandle program, IndirectBufferHandle indirect, std::uint32_t first,
                                std::uint32_t count) = 0;
    /// A read-back that does not wait (GPU-driven rendering reads small pictures one or two frames late): start copying
    /// a readBack target's colour after this frame's views (false when one is already under way for it or it cannot be
    /// read); FinishRead copies it into `rgbaTopDown` (width*height*4) once it has arrived, else returns false.
    virtual bool StartRead(RenderTargetHandle rt) = 0;
    virtual bool FinishRead(RenderTargetHandle rt, std::uint8_t* rgbaTopDown) = 0;
    /// Read-back streams: the pictures of a live view drawn every frame (an editor view), read back without the CPU waiting
    /// for the GPU (docs/rendering/okay_renderer.md, "Read-back streams"). ReadRenderTarget queues its CPU copy after the
    /// frame's draws, so the copy waits for all of them; a stream copies the picture on the GPU in one frame and takes the
    /// CPU copy in a later frame, before that frame's draws, when the GPU has had time to finish it. The host then shows the
    /// view's picture of one frame earlier.
    /// StreamCopy: after this frame's views, copy `rt`'s colour (an RGBA8 readBack target) into a buffer of stream `stream`
    ///   (>= 0) on the GPU. False when it cannot (not readable, or every buffer of the stream is still being read).
    /// StreamRead: when `stream` has a copy from an earlier frame waiting, queue the CPU copies of every stream's copies from
    ///   earlier frames (one pass for all the views of a host frame) and return how many were queued; 0 otherwise. Call it
    ///   before submitting this frame's draws, and run Frame() right after when it queued any.
    /// StreamLatest: the newest picture of `stream` that has arrived, if it is w x h: copied into `rgbaTopDown` rows top-down.
    ///   False when none of that size has arrived (the first frame, a new size).
    /// StreamDrop: forget a stream's pictures and free its buffers (a view that stopped drawing).
    virtual bool StreamCopy(int stream, RenderTargetHandle rt) = 0;
    virtual std::uint32_t StreamRead(int stream) = 0;
    virtual bool StreamLatest(int stream, std::uint8_t* rgbaTopDown, int w, int h) = 0;
    virtual void StreamDrop(int stream) = 0;
};

const char* BackendName(Backend b);
/// "d3d11", "d3d12", "vulkan", "gl" / "opengl", "metal", "software" / "cpu", "noop", "auto" (any case). False for anything else.
bool ParseBackend(const char* text, Backend& out);
const char* ShaderLanguageName(ShaderLanguage l);

} // namespace okr
} // namespace okay
