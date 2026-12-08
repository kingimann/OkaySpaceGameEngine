#pragma once
// ---------------------------------------------------------------------------
// OkayShader: the engine's own small surface-shader language (.okayshader files).
//
// A shader file declares a few properties and textures and one `surface { ... }`
// block. The block reads the surface inputs (uv, position, view, normal, vcolor,
// time) and writes the surface outputs (albedo, emission, alpha, normal,
// metallic, specular, shininess). The renderers keep their own lighting: the
// surface block only decides what goes INTO it, so every renderer lights a
// custom surface exactly like a Standard one.
//
//   shader "Lava";
//   property float speed = 0.3 range(0, 2);
//   property color hot = (1.0, 0.55, 0.1);
//   surface {
//       float n = noise(uv * 4.0 + vec2(0.0, time * speed));
//       albedo = mix(vec3(0.2, 0.02, 0.0), hot, n);
//       emission = hot * smoothstep(0.6, 1.0, n);
//   }
//
// One source becomes five things: GLSL (OpenGL renderer), HLSL (Direct3D 11
// renderer), MSL (the Metal RHI backend, written but not compiled: no Mac here), SPIR-V
// binary modules (the Vulkan RHI backend; Spirv.hpp) and a register program that the
// software renderer runs per pixel.
// All five come from the same checked syntax tree, and the helper functions
// (noise, hash, mod, smoothstep, normalize) are written the same way in each,
// so the renderers agree.
//
// Written by us from the GLSL 1.20 / GLSL ES 3.00 and HLSL Shader Model 4
// language references, Apple's Metal Shading Language Specification (what the generated text must be), the SPIR-V and
// GLSL.std.450 specifications (the binary modules) and general compiler
// techniques (a hand-written lexer, a recursive-descent parser with precedence
// levels, a type-checking pass, tree-walking code emitters and a linear
// register code for the CPU). No code from any other shading language,
// compiler or engine. The language is laid out so a visual shader graph can
// compile to it later: a graph is a list of local definitions and output
// assignments, which is exactly the body of a surface block.
// See docs/rendering/shaders.md.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace okay {
namespace oshader {

/// Mat4 exists only in programs (CompileProgram): a 4x4 float matrix read from a uniform.
enum class Type : std::uint8_t { Void, Bool, Float, Vec2, Vec3, Vec4, Texture, Mat4 };
const char* TypeName(Type t);
int Width(Type t);   ///< floats in a value of the type (bool = 1, texture = 0, mat4 = 16)

/// One problem in a source file, with its 1-based line and column.
struct Diagnostic {
    int line = 0, col = 0;
    std::string message;
    /// Which text the line and column are in when it is not the file itself: "surface" for a surface spliced into a
    /// program (CompileProgram's ProgramOptions::surface). Empty for the file.
    std::string where;
    Diagnostic() = default;
    Diagnostic(int l, int c, std::string m, std::string w = std::string())
        : line(l), col(c), message(std::move(m)), where(std::move(w)) {}
    /// "file:line:col: error: message" (file may be empty).
    std::string ToString(const std::string& file = std::string()) const;
};

/// A declared property: a value the material sets (shown in the Inspector).
struct Property {
    std::string name;
    Type  type = Type::Float;
    bool  isColor = false;        ///< declared as `color` (a vec3 picked with a colour picker)
    float def[4] = {0, 0, 0, 0};  ///< default value
    bool  hasRange = false;
    float minV = 0.0f, maxV = 1.0f;
};

/// A declared texture: sampled with sample(name, uv). The material can name a
/// picture for it; otherwise `defaultPath` (may be empty: then it reads white).
struct TextureSlot {
    std::string name;
    std::string defaultPath;
    /// Programs only (`texture shadowMap compare;`): a depth texture read with the hardware depth compare
    /// (`sampleCompare(texture, uv, depth)`): GLSL sampler2DShadow, HLSL SamplerComparisonState, MSL depth2d and
    /// sample_compare, SPIR-V a Depth image and OpImageSampleDrefExplicitLod. Bound with SamplerDesc::compareLessEqual.
    bool compare = false;
    /// Programs only (`texture env cube;`): a cube texture (six square faces), read with a direction:
    /// `sample(env, dir)` (fragment stage) and `sampleLevel(env, dir, lod)` with a vec3 `dir`. GLSL samplerCube, HLSL
    /// TextureCube, MSL texturecube<float>, SPIR-V an image of Dim Cube; the bgfx container marks it as a cube sampler.
    bool cube = false;
};

struct CpuProgram;   // the software renderer's form (opaque)

/// The result of compiling one source text.
struct Compiled {
    bool ok = false;
    std::vector<Diagnostic> errors;   ///< empty when ok
    std::string name;                 ///< from `shader "Name";` (else empty)
    bool unlit = false;               ///< `mode unlit;`: no lighting, colour = albedo + emission
    bool usesDiscard = false;
    bool writesAlpha = false;         ///< assigns `alpha`: the renderers then blend it like a see-through material
    std::vector<Property> props;
    std::vector<TextureSlot> textures;
    /// GLSL 1.20-compatible text: the uniforms (okp_<name>, okt_<name>, uOkTime)
    /// and `OkaySurface okaySurface(...)`. Also valid GLSL ES 3.00 / 3.30 when
    /// texture2D is defined to texture (the renderer adds that line for those).
    std::string glsl;
    /// HLSL SM4 text: cbuffer OkayCustom : register(b4), textures t9.. and
    /// `OkaySurface okaySurface(...)`.
    std::string hlsl;
    /// Metal Shading Language text (Apple's MSL specification) for the Metal RHI backend:
    /// the helpers, `struct OkaySurface` and `OkaySurface okaySurface(...)` with the GLSL
    /// parameters followed by its resources: `constant float4* okp` (property i = okp[i],
    /// only when there are properties), `texture2d<float> okt_<name>` per texture and
    /// `sampler uSamp` (only when there are textures). No #include: the caller puts
    /// `#include <metal_stdlib>` / `using namespace metal;` first (rhi::kMslPrelude).
    /// Checked by our own text checks only; Apple's compiler has never seen it (no Mac here).
    std::string msl;
    /// SPIR-V 1.0 fragment modules for the RHI's Vulkan device (Spirv.hpp), one per RHI host, written from the same syntax
    /// tree: the whole fragment stage (entry point `main`), not a function to paste into one, because a binary module
    /// cannot be glued together like text. Binding rules (rhi.md "Vulkan"): descriptor set 0, the uniform block at binding
    /// 0 (with the host's byte layout), texture i at binding 1 + i (a combined image and sampler), colour out at location 0.
    ///   spirvPass     rhi::ShaderFromPass's fragment: varying uv at location 0; uOkTime at byte 0, property i at 16 + 16 i.
    ///   spirvSurface  rhi::ShaderFromSurface's fragment: varyings world position, normal, uv, colour at locations 0-3;
    ///                 uOkTime at 128, uEye at 144, property i at 160 + 16 i.
    /// Colour = albedo + emission, alpha = alpha (unlit). Checked by spirv::Validate in the tests. Written only when asked
    /// (CompileOptions::spirv, or rhiRegisters): empty otherwise, so the renderers' own compiles do not pay for it.
    std::vector<std::uint32_t> spirvPass, spirvSurface;
    std::shared_ptr<const CpuProgram> cpu;
    /// First error as "file:line:col: error: ..." (empty when ok).
    std::string FirstError(const std::string& file = std::string()) const;
};

/// Compile a source. Never throws; hostile input gives errors, not crashes.
Compiled Compile(const std::string& source);

/// How the text is laid out for its host.
struct CompileOptions {
    /// HLSL and MSL for an RHI pass (rhi::ShaderFromPass, the RHI's binding rules): the property cbuffer at
    /// register(b0) instead of b4, texture i at register(t i) instead of t9 + i, each texture with its own sampler
    /// okS_<name> at register(s i) (MSL: a `sampler okS_<name>` parameter after each texture, instead of one uSamp).
    /// GLSL and the CPU program are the same either way.
    bool rhiRegisters = false;
    /// Also write the SPIR-V modules (Compiled::spirvPass / spirvSurface) for the RHI's Vulkan device. rhiRegisters implies it.
    bool spirv = false;
};
Compiled Compile(const std::string& source, const CompileOptions& options);

/// The GPU texture unit / register the n-th declared texture uses.
constexpr int kFirstTextureUnit = 9;
constexpr int kMaxTextures = 4;
constexpr int kMaxProperties = 32;
/// HLSL constant buffer register of the property block.
constexpr int kHlslPropRegister = 4;

// ---- Running a shader on the CPU (software renderer) -------------------------

struct SurfaceIn {
    float uv[2] = {0, 0};
    float position[3] = {0, 0, 0};
    float view[3] = {0, 0, 1};      ///< unit vector from the surface to the eye
    float normal[3] = {0, 1, 0};    ///< unit world normal (after the normal map)
    float vcolor[3] = {1, 1, 1};
    float time = 0.0f;
    // Defaults the outputs start from (the material's own values).
    float albedo[3] = {1, 1, 1};
    float emission[3] = {0, 0, 0};
    float alpha = 1.0f;
    float metallic = 0.0f, specular = 0.0f, shininess = 16.0f;
};
struct SurfaceOut {
    float albedo[3], emission[3], alpha, normal[3], metallic, specular, shininess;
    bool discard = false;
};
/// Texture lookup for the CPU path: slot = declared texture index, rgba out.
using SampleFn = void (*)(const void* ctx, int slot, float u, float v, float rgba[4]);

/// Run the surface for one pixel. `props` holds 4 floats per declared property
/// (see ResolveProperties). Thread-safe: the program is read-only.
void RunCpu(const CpuProgram& prog, const SurfaceIn& in, const float* props,
            SampleFn sample, const void* sampleCtx, SurfaceOut& out);
/// The CPU program's size (instructions), for tests.
int CpuInstructionCount(const CpuProgram& prog);

// ---- Material property values ---------------------------------------------------
// A material stores its values as text: "speed=0.5;hot=1,0.5,0.1;tex:noise=a.png".
// Names it does not know are kept (a shader edit does not lose them) and ignored.

/// 4 floats per property, defaults first, then the values in `text`.
std::vector<float> ResolveProperties(const Compiled& c, const std::string& text);
/// The picture for texture slot i (the material's, else the default, else "").
std::string ResolveTexture(const Compiled& c, int slot, const std::string& text);
/// Read / write one value in the text (n = number of floats).
bool GetParam(const std::string& text, const std::string& name, float* out, int n);
std::string SetParam(const std::string& text, const std::string& name, const float* v, int n);
std::string GetTextParam(const std::string& text, const std::string& key);
std::string SetTextParam(const std::string& text, const std::string& key, const std::string& value);

// ---- Programs: a whole vertex + fragment program in one file -----------------------
// A program file declares `program;` and writes both stages in the same language as a surface:
//
//   shader "Okay/Unlit";
//   program;
//   attribute vec3 a_position;           // bgfx's attribute names (a_position, a_normal, a_texcoord0, ...)
//   attribute vec2 a_texcoord0;
//   varying vec2 v_uv;                   // written by the vertex stage, read by the fragment stage
//   uniform vec4 u_tint;                 // vec4 or mat4, optionally an array: uniform vec4 u_lights[8];
//   property color tint = (1, 1, 1);     // a material value: uniform okp_tint
//   texture albedo;                      // sampler s_albedo, texture stage = its place in the file
//   vertex {
//       v_uv = a_texcoord0;
//       clip = u_modelViewProj * vec4(a_position, 1.0);   // bgfx's own uniforms need no declaration
//   }
//   fragment {
//       color = sample(albedo, v_uv) * vec4(tint, 1.0);
//   }
//
// Stage values: the vertex stage writes `clip` (vec4, the clip-space position); the fragment stage reads `fragcoord`
// (vec4, the window position: like bgfx itself, y grows down on Direct3D, Metal and Vulkan and up on OpenGL) and
// writes `color` (vec4, colour attachment 0; a fragment stage that never writes it is depth-only). Arrays are indexed
// with a whole number or a loop variable whose whole range fits (checked when compiling, so no backend ever reads past
// an array). sample(t, uv) is fragment-only; sampleLevel(t, uv, lod) works in both stages. The statement `surface;`
// in the fragment stage splices in the statements of a surface file (ProgramOptions::surface): they read and write the
// fragment stage's locals named after the surface inputs and outputs (uv, position, view, vcolor, time, albedo,
// emission, alpha, normal, metallic, specular, shininess), so one lit program lights every custom surface. Without a
// surface `surface;` does nothing. Defines (ProgramOptions::defines) are read-only float names; the program also sees
// HAS_SURFACE and SURFACE_UNLIT (1 or 0).
//
// One program becomes, per stage: GLSL (no #version line: bgfx's OpenGL renderer adds `#version 430` and its OpenGL ES
// renderer `#version 300 es`; the text is valid for both), HLSL Shader Model 5 (for Direct3D 11 and 12 through
// D3DCompile), MSL (bgfx's Metal conventions) and SPIR-V 1.0 (bgfx's Vulkan binding model). The uniform layout
// (ProgramStage::uniforms) is what the bgfx shader binary lists (OkayRenderer/ShaderBinary.hpp). There is no CPU form:
// the software renderer runs surfaces only.
//
// A compute program writes `compute(x, y, z) { }` (the workgroup size; y and z default to 1) instead of the vertex and
// fragment blocks, and has no attributes or varyings:
//
//   program;
//   uniform vec4 u_count;                // the usual uniforms and textures (sampleLevel only)
//   buffer objects read;                 // vec4 elements; read, write or readwrite
//   buffer visible write;
//   indirect draws;                      // draw commands
//   compute(64) {
//       float i = globalId.x;            // the invocation's place in the whole dispatch (vec3)
//       if (i < u_count.x) {
//           vec4 o = objects[i];         // an element by a float index (its whole part)
//           visible[i] = o;
//           drawIndexedIndirect(draws, i, 36.0, 1.0, 0.0, 0.0, i);   // command i: index count, instances, first
//       }                                                            // index, base vertex, first instance
//   }
//
// An index past a buffer's end is the program's mistake, as in every shading language: keep it inside (the uniform
// count above). Per target: GLSL std430 storage blocks at binding = stage (bgfx's OpenGL), HLSL Buffer / RWBuffer at
// t / u = stage, MSL device pointers at buffer(stage + 1) and the workgroup size in the bgfx container, SPIR-V
// BufferBlock structs with a runtime array at set 0, binding 2 + stage (bgfx's Vulkan) and the GLCompute model.

enum class Stage : std::uint8_t { Vertex, Fragment, Compute };

/// One uniform a program stage reads.
struct ProgramUniform {
    enum class Kind : std::uint8_t { Vec4, Mat4, Sampler };
    std::string name;          ///< bgfx's name: "u_modelViewProj", "u_lights", "okp_tint" (a property), "s_albedo" (a texture)
    Kind kind = Kind::Vec4;
    int count = 1;             ///< array length (1 = one value)
    bool predefined = false;   ///< one of bgfx's own uniforms (bgfx sets it; the program does not create it)
    /// Vec4 / Mat4: byte offset in the stage's uniform block (16 per vec4, 64 per mat4, in order). Sampler: the
    /// texture stage (bgfx::setTexture's first argument).
    int offset = 0;
    /// Property uniforms: the property's index in CompiledProgram::props (else -1). Sampler: the texture index.
    int index = -1;
    bool compare = false;      ///< Sampler: a compare texture (TextureSlot::compare)
    bool cube = false;         ///< Sampler: a cube texture (TextureSlot::cube)
};
struct ProgramAttribute { std::string name; Type type = Type::Vec3; };
/// A compute program's buffer (`buffer <name> read|write|readwrite;`: vec4 elements; `indirect <name>;`: draw commands
/// of 32 bytes each, written with drawIndexedIndirect / drawIndirect). Its binding stage follows the textures': stage =
/// the number of textures + its place among the buffers (bgfx::setBuffer's first argument; textures and buffers share
/// the stage numbers). A vertex / fragment program may declare read buffers too (`buffer <name> read;`): each stage
/// declares only the buffers it reads (inVertex / inFragment), so a buffer read in a branch a define turns off costs
/// nothing.
struct ProgramBuffer {
    enum class Access : std::uint8_t { Read, Write, ReadWrite };
    std::string name;
    Access access = Access::ReadWrite;
    bool indirect = false;
    int stage = 0;
    bool inVertex = false, inFragment = false;   ///< a vertex / fragment program's stages that read it
};
struct ProgramVarying { std::string name; Type type = Type::Vec4; };

struct ProgramStage {
    std::vector<ProgramUniform> uniforms;   ///< the block's members in order, then the samplers
    int blockSize = 0;                      ///< bytes of the uniform block (0: none)
    std::string glsl, hlsl, msl;            ///< the stage in each text language (see above)
    std::vector<std::uint32_t> spirv;       ///< SPIR-V 1.0 module (empty unless ProgramOptions::spirv)
};

struct CompiledProgram {
    bool ok = false;
    std::vector<Diagnostic> errors;
    std::string name;
    std::vector<Property> props;              ///< material properties (the surface's first, then the program's)
    std::vector<TextureSlot> textures;        ///< texture i is sampler "s_<name>" at texture stage i
    std::vector<ProgramAttribute> attributes; ///< what the vertex stage reads, in input order (SPIR-V location i)
    std::vector<ProgramVarying> varyings;     ///< every declared varying, in order (location i)
    bool writesColor = false;                 ///< the fragment stage writes `color`
    bool usesDiscard = false;
    bool hasSurface = false, surfaceUnlit = false, surfaceWritesAlpha = false;
    ProgramStage vertex, fragment;
    /// A compute program (`compute(x, y, z) { }` instead of the vertex and fragment blocks): its one stage, its
    /// workgroup size and its buffers. vertex and fragment stay empty.
    bool isCompute = false;
    int localSize[3] = {1, 1, 1};
    std::vector<ProgramBuffer> buffers;
    ProgramStage compute;
    const ProgramStage& StageOf(Stage s) const { return s == Stage::Vertex ? vertex : s == Stage::Fragment ? fragment : compute; }
    std::string FirstError(const std::string& file = std::string()) const;
};

struct ProgramOptions {
    /// Read-only float names the program can test (`if (SHADOWS > 0.5)`); part of the shader cache key.
    std::vector<std::pair<std::string, float>> defines;
    /// A surface file's text, spliced in at `surface;` (empty: none).
    std::string surface;
    bool spirv = true;   ///< also write the SPIR-V modules
};
/// Compile a program file. Never throws; hostile input gives errors, not crashes.
CompiledProgram CompileProgram(const std::string& source, const ProgramOptions& options = ProgramOptions());
/// bgfx's attribute names a program may declare (a_position, a_normal, a_tangent, a_bitangent, a_color0..3,
/// a_indices, a_weight, a_texcoord0..7) and its per-instance data i_data0..15 (vec4 each).
bool IsProgramAttributeName(const std::string& name);
constexpr int kMaxProgramTextures = 16;   ///< bgfx's texture stages (BGFX_CONFIG_MAX_TEXTURE_SAMPLERS)
constexpr int kMaxVaryings = 15;
constexpr int kMaxProgramProperties = 64;   ///< a lit program's own properties plus a surface's

// ---- Shader files ---------------------------------------------------------------

/// Compiled shader of a file, cached. The file is checked again for changes at
/// most every `recheckMs` milliseconds (hot reload); a changed file is compiled
/// again and gets a new `generation`. Errors are logged once per generation.
/// Never null: a missing file gives a Compiled with ok=false.
struct ShaderFile {
    std::shared_ptr<const Compiled> compiled;
    std::uint64_t generation = 0;
    std::string path;
};
ShaderFile LoadShaderFile(const std::string& path, int recheckMs = 250);
/// Forget every cached file (tests; the editor after a project switch).
void ClearShaderFileCache();

/// Watches a folder's .okayshader files (the editor's project Assets): a file saved on disk is compiled again at once
/// (LoadShaderFile with no wait), so every renderer draws the new version at its next frame and the editor can say "reloaded"
/// or show the error, even for a file no object uses yet. The first look only records what is there.
class ShaderFileWatch {
public:
    struct Change {
        std::string path;
        bool ok = false;         ///< it compiled
        bool removed = false;    ///< the file is gone
        std::string error;       ///< the first error (Compiled::FirstError) when not ok
    };
    /// The folder to watch (searched with its sub-folders); empty turns the watch off. A new folder starts over.
    void SetRoot(const std::string& dir);
    const std::string& Root() const { return m_root; }
    /// Look at the folder at most every `everyMs` milliseconds and return what changed since the last look.
    std::vector<Change> Poll(int everyMs = 1000);
    std::size_t Watched() const { return m_seen.size(); }

private:
    struct Seen { std::string path; std::int64_t mtime = 0; std::uint64_t size = 0; };
    std::string m_root;
    std::vector<Seen> m_seen;      // sorted by path
    std::int64_t m_lastMs = -1;    // steady clock, ms
    bool m_primed = false;
};

/// The colour drawn for a shader that does not compile (magenta).
constexpr float kErrorColor[3] = {1.0f, 0.0f, 1.0f};

} // namespace oshader
} // namespace okay
