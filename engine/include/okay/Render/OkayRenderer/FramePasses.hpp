#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's frame passes besides the lit material (docs/rendering/okay_renderer.md, "Stage 2"): the sky, the opaque
// meshes' linear depth for the post chain, and the particles inside the frame. Each is an .okayshader program of
// assets/shaders/okr/ (EngineShaders.hpp: embedded, or OKAY_SHADER_DIR's copy), built for the running device's target by the shader
// pipeline (ShaderCompile.hpp BuildProgram) and drawn through okr::Device only: no graphics API here.
// The post chain is PostPasses.hpp.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okay {

class Scene;
class GameObject;
struct LightSample;

namespace okr {

/// `m` (OpenGL clip space, z from -w to w) as the device's clip space: unchanged where the depth runs -w..w, z' = (z+w)/2
/// where it runs 0..w (Direct3D, Vulkan, Metal). For programs that write `clip` from a matrix the renderer gives them.
Mat4 DeviceClip(const Mat4& m, const Caps& caps);

/// One program of the engine's own (an embedded .okayshader, optionally with a surface spliced in), built for the device.
/// Uniforms are found by name: Prop("x") sets the material property "okp_x", Uniform("u_x") a declared uniform, and
/// Texture("t") binds the texture slot "t" (sampler "s_t") at its own stage.
class PassProgram {
public:
    PassProgram() = default;
    ~PassProgram() { Destroy(); }
    PassProgram(const PassProgram&) = delete;
    PassProgram& operator=(const PassProgram&) = delete;

    /// Build the engine program `builtin` (EngineShaderSource name: "sky", "post", ...) with `surface` (surface text, may be empty) and `defines`. False with Error().
    bool Build(Device& dev, const char* builtin, const std::string& surface = std::string(),
               const std::vector<std::pair<std::string, float>>& defines = {});
    /// Build `base`'s engine program again with `define` set to `value` (added, or replacing its value): a variant of it
    /// (round 12: the CUTOUT variants of the opaque meshes' passes). False with Error() when `base` was never built.
    bool BuildVariant(Device& dev, const PassProgram& base, const char* define, float value);
    /// The engine program it was built from ("" before a Build).
    const std::string& Builtin() const { return m_builtin; }
    /// Changes with every successful Build of any pass program (0: never built): a variant made from this one is stale
    /// when this one's number moved.
    std::uint32_t Generation() const { return m_generation; }
    void Destroy();
    bool Valid() const { return m_prog.Valid(); }
    ProgramHandle Handle() const { return m_prog; }
    const ProgramInfo& Info() const { return m_info; }
    const std::string& Error() const { return m_error; }

    void Prop(const char* name, float x, float y = 0.0f, float z = 0.0f, float w = 0.0f);
    void Uniform(const char* name, const float* v, std::uint16_t count = 1);
    void Uniform4(const char* name, float x, float y = 0.0f, float z = 0.0f, float w = 0.0f);
    /// False when the program has no texture slot of that name.
    bool Texture(const char* name, TextureHandle tex, const SamplerDesc& s);
    /// Bind the compute buffer `b` to the program's read buffer `name` (`buffer name read;`) for the next draw. False when
    /// no stage of the program reads a buffer of that name.
    bool Buffer(const char* name, ComputeBufferHandle b, BufferAccess access = BufferAccess::Read);
    void Submit(std::uint16_t view, const RenderState& st);
    /// Draws submitted while one of the program's texture slots had no Texture() call since the program's last submit.
    /// bgfx forgets a draw's textures after each submit; OpenGL then still samples whatever the stage held before (often
    /// the right picture by luck), Direct3D 11 reads nothing (black / zero). A program that should never do that is
    /// checked by tests through this count.
    std::uint32_t UnboundDraws() const { return m_unboundDraws; }
    /// The same over every pass program of the process (the post chain, the screen effects, the fog, the sky...): tests
    /// check it stays 0, so a pass that would read nothing on Direct3D fails on OpenGL and Noop first. The first such
    /// draw of each program is also logged with the slot's name.
    static std::uint32_t& AllUnboundDraws() { static std::uint32_t n = 0; return n; }

private:
    UniformHandle Find(const std::string& name);
    std::uint32_t m_bound = 0;          // texture slots given since the last submit of any pass program (bit per slot)
    std::uint64_t m_boundAt = 0;        // the pass-program submit count when m_bound was started
    static std::uint64_t& Submits() { static std::uint64_t n = 0; return n; }   // every PassProgram submit (one thread)
    std::uint32_t m_unboundDraws = 0;
    std::uint32_t m_present = 0;        // the slots whose sampler the built program has (found once)
    std::string m_name;                 // the engine program and its defines (for the log)
    std::string m_builtin, m_surface;   // what it was built from (BuildVariant)
    std::vector<std::pair<std::string, float>> m_defines;
    std::uint32_t m_generation = 0;
    bool m_presentKnown = false;
    Device* m_dev = nullptr;
    ProgramHandle m_prog;
    ProgramInfo m_info;
    std::unordered_map<std::string, UniformHandle> m_u;
    std::string m_error;
};

/// The two triangles of a full-screen pass: a static vertex buffer of six clip-space corners (a_position, vec2).
class ScreenQuad {
public:
    ~ScreenQuad() { Destroy(); }
    bool Make(Device& dev);
    void Destroy();
    void Bind() const;   ///< set it as the draw's vertex buffer
    bool Valid() const { return m_vb.Valid(); }
private:
    Device* m_dev = nullptr;
    VertexBufferHandle m_vb;
};

/// The sky drawn behind the meshes (sky.okayshader): the procedural sky, or the Colour gradient while the post chain
/// runs (as the OpenGL renderer). Owns its clock and the clouds' drift.
struct SkyPhysical;      // Sky.hpp: the atmosphere's tables and the volumetric clouds
struct SkySettings;
struct CloudFrame;

class SkyPass {
public:
    SkyPass();
    ~SkyPass();
    SkyPass(const SkyPass&) = delete;
    SkyPass& operator=(const SkyPass&) = delete;
    bool Init(Device& dev);
    void Destroy();
    /// The physical sky (Sky.hpp), before the frame's views and the environment bake: in the Procedural mode with
    /// `s.atmosphere`, (re)draws the atmosphere's tables that changed (their own Frame()). Draw and DrawDirections then
    /// draw the atmosphere; false (and the analytic sky) where it is off or could not be made (no RGBA16F targets).
    bool UpdatePhysical(const Scene& scene, const SkySettings& s, const Vec3& eye, const ScreenQuad& quad);
    bool Physical() const { return m_physOn; }
    /// The volumetric clouds into views `view` .. `view + 2` (Sky.hpp CloudLayer::Draw) when the physical sky is on, the
    /// clouds are on and the scene has cloud cover; the next Draw puts them in the sky. False when none were drawn.
    bool DrawClouds(std::uint16_t view, const Scene& scene, const SkySettings& s, CloudFrame f, const ScreenQuad& quad);
    bool CloudsDrawn() const { return m_cloudsOn; }
    /// After the meshes in the colour view: the clouds inside the frame (CloudLayer::DrawInFrame), when this frame's
    /// DrawClouds put them there (the camera below the layer, SkySettings::cloudsInFrame). `deviceVp`: the colour pass's
    /// view-projection in the device's clip space.
    bool DrawCloudsInFrame(std::uint16_t view, const Mat4& deviceVp, bool linearOut);
    bool CloudsInFrame() const { return m_cloudsInFrame; }
    /// Round 13: the clouds' own motion into the motion picture's view (CloudLayer::DrawMotion), when this frame drew clouds.
    bool DrawCloudsMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp);
    /// Whether the environment bake puts the volumetric clouds in (its key: a change bakes it again).
    bool CloudsInEnvironment() const;
    /// The parts (tests, the fog, lit's cloud shadow); null before Init.
    SkyPhysical* Parts() { return m_phys; }
    /// Counts the atmosphere's sky changes (the environment bake keys on it).
    std::uint32_t PhysicalGeneration() const;
    /// Whether the scene wants the sky drawn in the frame this frame (skybox on, sky pass on, procedural or `postChain`).
    static bool Wanted(const Scene& scene, bool postChain);
    /// Submit the sky as the first draw of `view` (depth test off, nothing written but colour). `linearOut`: the frame is
    /// linear light (HDR chain).
    void Draw(std::uint16_t view, const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, bool linearOut,
              const ScreenQuad& quad);
    /// The sky in every direction through cube face `face` (0..5, sky.okayshader's CUBE variant, Pbr.hpp CubePoint) in
    /// linear light, into `view` (its target and rectangle set by the caller): the environment image-based light reads it
    /// (EnvironmentLight). Always the Procedural sky's maths; `zenith`, `horizon`, `ground` are its gradient, `sunOn` its
    /// disc and halo, `clouds` its cloud layer. `rowsFromTop`: the device's texture rows start at the top. False when the
    /// CUBE program could not be built.
    bool DrawDirections(std::uint16_t view, const Scene& scene, const Vec3& zenith, const Vec3& horizon, const Vec3& ground,
                        bool sunOn, bool clouds, int face, bool rowsFromTop, const ScreenQuad& quad);
    const std::string& Error() const { return m_prog.Error(); }
private:
    void SetSkyUniforms(PassProgram& p, const Scene& scene, const Vec3& eye, int w, int h);
    void SetPhysicalUniforms(PassProgram& p, bool clouds);
    bool EnsureClouds(const Scene& scene, const SkySettings& s);
    void FillCloudFrame(const Scene& scene, CloudFrame& f) const;
    PassProgram m_prog;
    PassProgram m_cubeProg;   // the CUBE variant (built with Init; invalid when it could not be)
    SkyPhysical* m_phys = nullptr;
    Device* m_dev = nullptr;
    bool m_physOn = false;
    bool m_cloudsOn = false;
    bool m_cloudsInFrame = false;
    bool m_cubeClouds = false;   // DrawDirections: the clouds follow in the cube face
    Vec3 m_cloudEye{0, 0, 0};    // the last camera the clouds were drawn for (the environment's clouds use its height)
    double m_fixedClock = -1.0;  // >= 0: SkySettings::clockSeconds (the sky's time and the clouds' drift)
    bool m_clockSet = false;
    double m_clock0 = 0.0;
    float m_time = 0.0f;
    float m_cloud[2] = {0.0f, 0.0f};
};

/// Copy `tex` (w x h) into an RGBA8 picture and read it back top-down (tests' diagnostics), with `copy` (built on first use
/// from post.okayshader) and `quad`, in the device's second-to-last views. False when the copy cannot be made or read.
bool ReadTextureBack(Device& dev, PassProgram& copy, ScreenQuad& quad, TextureHandle tex, int w, int h,
                     std::vector<std::uint8_t>& rgba);

/// The frame's light for the particles (round 10; particles.okayshader). A system with ParticleSystem::lighting takes the
/// ambient light and the first 16 lights of the frame (the lit program's fixed list: position and type, direction and
/// range, colour and falloff, cone), each brighter on the side of the puff that faces it, and the sun's shadow through its
/// cascades where the frame has them. A system with ParticleSystem::softness fades where it meets the opaque scene (the
/// frame's distance picture, lineardepth.okayshader's packing). Everything is optional: a default one draws the
/// particles as they were (unlit, hard).
struct ParticleFrameLight {
    bool lighting = false;              ///< the renderer's switch (ScreenSettings::particleLighting)
    float ambientSky[3] = {1, 1, 1};    ///< the ambient light from above and from below (lit's u_ambientSky / u_ambientGround)
    float ambientGround[3] = {1, 1, 1};
    int lights = 0;                     ///< how many of the arrays' entries count (at most 16)
    const float* pos = nullptr;         ///< 16 x (xyz position, w type: 0 directional, 1 point, 2 spot, 3 area)
    const float* dir = nullptr;         ///< 16 x (xyz direction, w range)
    const float* color = nullptr;       ///< 16 x (rgb colour x intensity, w falloff: 1 inverse square)
    const float* cone = nullptr;        ///< 16 x (x cos of the outer angle, y of the inner)
    int sun = -1;                       ///< the place of the light whose shadow the cascades hold (-1: none)
    int cascades = 0;                   ///< the sun's cascades (0: no shadow on the particles)
    const float* cascadeMatrices = nullptr;   ///< 4 x world -> a cascade's (u, v, depth)
    const float* cascadeSpheres = nullptr;    ///< 4 x (centre, radius)
    TextureHandle shadowMap;            ///< the cascades' depth atlas (side by side); always a depth texture when valid
    float shadowStrength = 1.0f;
    bool soft = false;                  ///< the renderer's switch (ScreenSettings::softParticles): soft edges (against the
                                        ///< distance picture where there is one, and near the camera always; round 15)
    TextureHandle distance;             ///< the opaque scene's distances at the frame's size (invalid: hard edges)
    float distanceFar = 1.0f;           ///< the distance its value 1 stands for
    /// Round 15: the water surfaces' distances (the same packing and far distance; invalid: none), for the puffs drawn
    /// after the water: they fade against its surface too.
    TextureHandle waterDistance;
    /// Round 14, see-through in any order (oit.okayshader): 0 every system drawn over the frame, back to front; 1 and 2
    /// the alpha-blended systems only, into the weighted sums (added up) and the share let through (multiplied); 3 the
    /// added-light systems only (after the composite: adding light does not depend on the order). 2 and 3 draw what the
    /// call before them gathered.
    int oit = 0;
    /// Round 15: only the part of each puff on one side of the waters (lit.okayshader's u_refract.w: 0 all; > 0 the part
    /// behind a water seen from the eye, < 0 the rest; round 16: the waters in `waterCut`).
    float waterSide = 0.0f;
    /// Round 16: the waters of the split (lit's u_waterCut: four times (centre x, z, level, used), (x axis x, z, half sizes));
    /// null: none.
    const float* waterCut = nullptr;
    /// Round 16: the lamps' shadow tiles on the particles (lit's): per light of the 16 its (first tile, strength, bias,
    /// texel size at 1 m) (null: none), the first 16 tiles' world -> tile matrices, the atlas (on, texels per tile, rows from
    /// the bottom, tiles a side) and its depth picture.
    const float* localShadow = nullptr;
    const float* localMatrices = nullptr;
    float localAtlas[4] = {0, 0, 0, 0};
    TextureHandle localMap;
    /// Round 16: the clouds' shadow on the sun (lit's u_cloudShadow): the sun's place among the lights (-1: none), its square
    /// on the ground (corner x, z, side), its region in the data picture `lightData`.
    int cloudSun = -1;
    float cloudRect[4] = {0, 0, 1, 0};
    float cloudRegion[4] = {0, 0, 0, 0};
    TextureHandle lightData;
};

/// Particle Systems inside the frame (particles.okayshader): every live particle as one instance of a camera-facing
/// quad, one instanced draw per system, alpha blended back to front, depth-tested against the frame's depth without
/// writing it (the RHI particle pass's rules; the gathering and sorting is rhi::ParticlePass's, run on the CPU).
class ParticleFramePass {
public:
    ParticleFramePass();
    ~ParticleFramePass();
    bool Init(Device& dev);
    void Destroy();
    /// Gather and submit into `view` (after the meshes). textureFor: the picture of a ParticleSystem::texture name
    /// (invalid: the soft round puff). Returns the particles drawn.
    std::size_t Draw(std::uint16_t view, const Scene& scene, const Mat4& vp, const Vec3& eye, bool linearOut,
                     const GameObject* ignore, TextureHandle (*textureFor)(void*, const std::string&), void* user,
                     const ParticleFrameLight& light = ParticleFrameLight());
    std::size_t LastBatches() const { return m_lastBatches; }
    /// Of the last Draw: the batches drawn with the scene's light, with the sun's shadow, and with soft edges.
    std::size_t LastLit() const { return m_lastLit; }
    std::size_t LastShadowed() const { return m_lastShadowed; }
    std::size_t LastSoft() const { return m_lastSoft; }
    /// Round 16: of the last Draw, the batches drawn with a lamp's shadow tiles, and with the clouds' shadow.
    std::size_t LastLampShadowed() const { return m_lastLampShadowed; }
    std::size_t LastCloudShadowed() const { return m_lastCloudShadowed; }
    /// Whether any live system of `scene` asks for soft edges (the renderer then draws the distance picture first).
    static bool WantsSoftEdges(const Scene& scene);
    /// Round 12: whether any live system of `scene` casts shadows (ParticleSystem::castShadows).
    static bool WantsShadows(const Scene& scene);
    /// Round 12, the particles' shadow: the live particles of the systems that cast shadows, as quads facing the light
    /// (`lightVp`, the light view's view-projection), into a shadow tint map in `view` (particles.okayshader TINT,
    /// Multiply blending: each pixel lets through 1 - its alpha). `tileToDevice`: the tile's place in the view's clip space;
    /// `toMap`, `atlas`, `halfTexel`, `depth`: the depth tile to compare with (SceneRenderer::DrawShadowTint's). `range`: a
    /// lamp's reach (null: the sun). Returns the batches drawn.
    std::size_t DrawShadowTint(std::uint16_t view, const Scene& scene, const Mat4& lightVp, const Mat4& tileToDevice,
                               const Mat4& toMap, const float atlas[4], float halfTexel, TextureHandle depth, const LightSample* range,
                               const GameObject* ignore, TextureHandle (*textureFor)(void*, const std::string&), void* user);
    bool ShadowsReady() const { return m_tintProg.Valid(); }
    /// Round 12: the particles into the motion picture (particles.okayshader MOTION; `view` is the motion pass's, its
    /// depth holds the opaque meshes): `jitDevice` the jittered view-projection in the device's clip space, `vp` and
    /// `prevVp` this and last frame's without the jitter (OpenGL clip space). Returns the batches drawn.
    std::size_t DrawMotion(std::uint16_t view, const Scene& scene, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp,
                           const Vec3& eye, const GameObject* ignore, TextureHandle (*textureFor)(void*, const std::string&), void* user);
    const std::string& Error() const { return m_error; }
private:
    struct Impl;
    Impl* m_impl = nullptr;
    PassProgram m_prog;
    PassProgram m_tintProg;   // round 12: particles.okayshader TINT
    PassProgram m_motionProg; // round 12: particles.okayshader MOTION
    /// Begin the gathering from `vp` / `eye` and gather `scene`'s live particles (Draw's, DrawShadowTint's, DrawMotion's).
    void Gather(const Scene& scene, const Mat4& vp, const Vec3& eye, bool linearOut, const GameObject* ignore,
                TextureHandle (*textureFor)(void*, const std::string&), void* user);
    Device* m_dev = nullptr;
    VertexBufferHandle m_corners;
    IndexBufferHandle m_indices;
    TextureHandle m_white;
    std::size_t m_lastBatches = 0, m_lastLit = 0, m_lastShadowed = 0, m_lastSoft = 0, m_lastLampShadowed = 0, m_lastCloudShadowed = 0;
    std::string m_error;
};

} // namespace okr
} // namespace okay
