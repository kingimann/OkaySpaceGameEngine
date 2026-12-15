#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene path: a Scene drawn through an okr::Device (docs/rendering/okay_renderer.md, "Stage 1").
//
// Written only against Device.hpp: no graphics API and no bgfx here. Per frame (the OpenGL renderer's frame plan):
//   views 0..3    the sun's shadow cascades (PlanShadows, ShadowSetup.hpp), side by side in one depth atlas;
//   views 4..67   the spot / point / area lights' shadow tiles (one view per tile) in the local atlas (4 x 4, or 8 x 8 with the
//                 light clusters when more than 16 tiles are wanted);
//   view 68       the colour pass: the sky (FramePasses.hpp SkyPass) when the scene wants it in the frame, every visible
//                 item (visibility::Build), then the particles inside the frame (SetDrawParticles);
//   view 69       the opaque meshes' linear depth at half size, when ambient occlusion or depth of field runs;
//   views 70..    the post chain (PostPasses.hpp), one view per pass, into an RGBA8 picture;
//   the last view the read-back copy (inside the device).
// The colour pass is RGBA16F (linear light) when the post chain runs with filmic tone mapping, multisampled when asked.
// The lit material is the GL renderer's standard material (GLRendererShaders.cpp): base colour x vertex colour x picture,
// hemisphere ambient, up to 16 directional / point / spot lights with the same attenuation and cone, Blinn-Phong highlights
// tinted by metalness, sky reflection, emission, fog, the filmic (ACES) path and unlit materials.
// Shaders: the engine programs assets/shaders/okr/lit.okayshader and shadow.okayshader, written once in our own language and
// compiled for the device's backend (GLSL for OpenGL, SPIR-V for Vulkan, MSL for Metal, Direct3D bytecode on Windows;
// docs/rendering/okay_renderer_shaders.md). With OKAY_SHADER_DIR set to a folder holding copies, an edited copy is built
// again while the renderer runs and the new program replaces the old one (hot reload).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/EnvironmentLight.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Render/OkayRenderer/PostPasses.hpp"
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Core/ImportSidecar.hpp"   // TextureSampling
#include "okay/Render/OkayRenderer/Textures.hpp"
#include "okay/Render/OkayRenderer/ScreenEffects.hpp"
#include "okay/Render/OkayRenderer/VolumetricFog.hpp"
#include "okay/Render/OkayRenderer/Water.hpp"
#include "okay/Render/OkayRenderer/Sky.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Optimize/OcclusionBuffer.hpp"
#include "okay/Render/Visibility.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okay {

class Scene;
class GameObject;
class Mesh;
class SkinnedMesh;
struct LightSample;
struct ShadowPlan;

namespace visibility { struct Item; }

namespace okr {

class ShaderLibrary;
class ShaderCache;

/// Every program the scene path builds, compiled into `cache` for each of `targets` (the exporter's step: the game ships
/// the cache folder and its player never compiles them; SetRuntimeShaderCache): every engine program of assets/shaders/okr
/// with the variants the renderer makes (lit and shadow SKINNED / INSTANCED; linear depth, contact shadows, motion SKINNED;
/// gtao and motion per MODE; the compute passes volfog and cull per MODE / RESET), every post pass, the present copy,
/// lit with the engine surfaces (terrain, water) and with each custom surface file in `customShaders` (and their SKINNED
/// variants). Targets this machine cannot compile (Direct3D off Windows) are named in `skipped`. Returns the programs
/// now in the cache.
int PrecompileScenePrograms(ShaderCache& cache, const std::vector<ShaderTarget>& targets,
                            const std::vector<std::string>& customShaders, std::vector<std::string>* errors = nullptr,
                            std::vector<std::string>* skipped = nullptr);

/// The engine program and surface names PrecompileScenePrograms covers (a test checks every file of assets/shaders/okr is
/// among them).
std::vector<std::string> ScenePrecompileNames();

/// One of the scene's programs ("lit", "shadow") built for `target` from the engine programs (EngineShaders.hpp).
ProgramBinaries BuildSceneProgram(const char* name, ShaderTarget target,
                                  const std::vector<std::pair<std::string, float>>& defines = {});
/// The vertex layout the scene programs read: position 3, normal 3, tangent 3, uv 2, colour 4 floats.
VertexLayout SceneVertexLayout();
constexpr int kSceneFloatsPerVertex = 15;

/// One mesh expanded for the scene program: three vertices per triangle (flat face normals where the mesh has none,
/// box-projected uv where it has no uv, a face tangent from the uv, face colour times vertex colour). 15 floats per vertex.
/// `slotRanges` (optional): with material slots (Mesh::triSlot) the triangles are written grouped by slot and each
/// group's {slot, first vertex, vertex count} is recorded, so each slot can draw with its own picture (as the GL renderer).
void ExpandMesh(const Mesh& mesh, std::vector<float>& out, std::vector<std::array<int, 3>>* slotRanges = nullptr);

/// Index an expanded mesh (ExpandMesh's output, `floatsPerVertex` floats per corner): corners whose floats are all equal
/// become one vertex. `vertices` gets the distinct vertices in the order they first appear, `indices` one index per
/// corner, so corner i of the expansion is vertex indices[i] and every corner range stays a range of indices (material
/// slots draw their index range). Exact comparison: the picture is the same as drawing the expansion.
void IndexCorners(const std::vector<float>& corners, int floatsPerVertex, std::vector<float>& vertices,
                  std::vector<std::uint32_t>& indices);

/// The pass a view of SceneRenderer's frame belongs to, for per-pass timing (FrameStats::viewTimes): "shadows" (sun cascades
/// and local light tiles), "colour", "depth" (linear depth for the post chain), "post", "present" (the copy to a window or a
/// host texture), "readback" (the copy for a CPU read-back), or "other". `maxViews` is the device's Caps::maxViews.
const char* PassOfView(std::uint16_t view, std::uint32_t maxViews);

class SceneRenderer {
public:
    explicit SceneRenderer(Device& dev);
    ~SceneRenderer();
    /// Build the programs. False (with Error()) when the device cannot run them: no shader target for its backend
    /// (Direct3D off Windows), or the driver refused them.
    bool Init();
    const std::string& Error() const { return m_error; }

    /// Draw into the renderer's own w*h target and read it back into `rgbaTopDown` (w*h*4 bytes). False on failure.
    /// `samples` > 1 multisamples the colour pass (MSAA; lowered to what the device can do).
    bool Render(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                const GameObject* ignore, std::uint8_t* rgbaTopDown, int samples = 1);

    /// Read-back stream for Render (Device::StreamCopy): a live view drawn every frame gives a stable id (>= 0, one per
    /// view) and Render then returns that view's picture of one frame earlier instead of making the CPU wait for the GPU to
    /// finish this one. The first frame, a new size, or a view that has not drawn for a while waits once, as without a
    /// stream. -1 (the default): every Render waits for its own picture (one-off pictures, captures).
    void SetReadbackStream(int id) { m_readStream = id < 0 ? -1 : id; }
    int ReadbackStream() const { return m_readStream; }

    /// Draw into `display` (a window or host target, Device::CreateWindowTarget / CreateHostTarget) of w*h without a
    /// read-back: the finished picture is copied in by one full-screen pass and the device's frame runs. `flipRows`: the
    /// copy turns the picture upside down (a host texture whose rows start at the top on an OpenGL device).
    bool RenderTo(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                  const GameObject* ignore, RenderTargetHandle display, bool flipRows, int samples = 1);

    /// Draw the scene's Particle Systems inside the frame (depth-tested, after the meshes), as GLRenderer::SetDrawParticles.
    /// Off: the host paints them over the frame itself (the old renderers' default).
    void SetDrawParticles(bool on) { m_drawParticles = on; }
    /// GPU skinning (SkinnedMesh::GpuSkinning): the SKINNED programs were built; rigs up to GpuSkinJoints() joints.
    bool SupportsGpuSkinning() const { return m_skinProg.Valid(); }
    int GpuSkinJoints() const { return (int)m_dev.GetCaps().maxTransforms; }
    bool DrawParticles() const { return m_drawParticles; }

    struct Stats {
        // ---- the read-back (Render; SetReadbackStream) ----
        bool readBackStreamed = false;     ///< Render gave the stream's picture of an earlier frame: the CPU did not wait
        bool readBackWaited = false;       ///< Render waited for this frame's picture (no stream, or none of its size yet)
        std::uint32_t items = 0;           ///< visible items drawn in the colour pass
        std::uint32_t shadowCasters = 0;   ///< draws in the shadow views
        std::uint32_t casterList = 0;      ///< the frame's shadow casters (GatherCasters: the scene is walked once a frame)
        std::uint32_t casterTests = 0;     ///< caster x shadow view tests, at most (the cache keys and the draws walk only the casters)
        std::uint32_t cascades = 0;
        std::uint32_t fogCascades = 0;           ///< a traced frame's sun cascades, drawn for the volumetric fog only (views 62-65)
        std::uint32_t lights = 0;
        std::uint32_t meshUploads = 0;     ///< static meshes uploaded this frame
        std::uint32_t textures = 0;        ///< pictures on the device
        std::uint32_t localShadowTiles = 0;   ///< spot / point / area shadow tiles drawn
        std::uint32_t shadowViewsDrawn = 0;   ///< cascades and local tiles whose casters were drawn this frame
        std::uint32_t shadowViewsCached = 0;  ///< cascades and local tiles kept from an earlier frame (nothing in them moved)
        std::uint32_t cascadesDrawn = 0;      ///< bit c: cascade c was drawn this frame (not kept)
        std::uint64_t localTilesDrawn = 0;    ///< bit t: local tile t was drawn this frame (not kept)
        float cascadeSphere[4][4] = {};       ///< the sun cascades' spheres (centre xyz, radius w) lit picked them by
        float cascadeTexel[4] = {};           ///< the world size of one shadow texel in each cascade
        bool softShadows = false;             ///< lit widened the shadow edges by the gap to the caster (blocker search)
        bool screenContactShadows = false;    ///< the screen-shadow pass marched contact shadows before the colour pass
        std::uint32_t contactLights = 0;      ///< local lights (0-6; 0-2 without RGBA32F) given contact shadows this frame, besides the sun
        bool contactPacked = false;           ///< the screen shadows in the packed RGBA32F layout (six lamps; round 8)
        bool contactHistory = false;          ///< the contact shadows were blended with last frame's (their own history)
        std::uint32_t distanceDraws = 0;      ///< draws of the distance passes (DrawLinearDepth; instanced groups count once)
        std::uint32_t distanceInstancedDraws = 0;   ///< of those: draws of several copies of one mesh at once
        std::uint32_t motionDraws = 0;        ///< draws of the motion, surface and reflection-weight passes (DrawMotion; instanced groups count once)
        std::uint32_t motionInstancedDraws = 0;     ///< of those: draws of several copies of one mesh at once
        bool sky = false;                  ///< the sky pass ran
        bool atmosphere = false;           ///< the physical atmosphere drew the sky (Sky.hpp; the Procedural mode)
        bool clouds = false;               ///< the volumetric clouds were drawn (and cast their shadow)
        bool cloudsInFrame = false;        ///< they were drawn inside the frame, depth-tested against the meshes
        bool postChain = false;            ///< the post chain ran (else: ambient occlusion / bloom alone, or nothing)
        std::uint32_t postPasses = 0;
        // The camera effects the post chain ran (PostPasses; docs/rendering/okay_renderer.md "Camera effects").
        bool autoExposure = false, physicalBloom = false, colorLut = false, bokeh = false, motionBlur = false, filmGrain = false;
        bool lensFlare = false;            ///< the lens flare ran (round 9)
        bool sunStar = false;              ///< ... with the sun's star (the sun in front of the camera, near the picture)
        bool hdr = false;                  ///< the colour pass was linear light (RGBA16F)
        std::uint32_t samples = 1;         ///< MSAA samples asked for the colour pass
        std::uint32_t particles = 0;       ///< particles drawn inside the frame
        std::uint32_t particleBatches = 0;
        // Round 10: of those batches, the ones drawn with the scene's light, with the sun's shadow and with soft edges.
        std::uint32_t particlesLit = 0, particlesShadowed = 0, particlesSoft = 0;
        // Round 16: of those batches, the ones drawn with the lamps' shadow tiles and with the clouds' shadow.
        std::uint32_t particlesLampShadowed = 0, particlesCloudShadowed = 0;
        std::uint32_t particleSeenDepth = 0;   ///< round 16: a distance picture for collideSeen particles arrived this frame
        // Round 11, shadows from see-through things: the see-through shadow casters of the frame (alpha under 1, glass),
        // and their draws into the sun's and the local lights' tint maps (shadow_tint.okayshader).
        std::uint32_t tintCasters = 0, sunTintDraws = 0, localTintDraws = 0;
        std::uint32_t reliefDraws = 0;     ///< colour-pass draws with a height picture (parallax occlusion mapping)
        // Round 12, cut-out materials (MeshRenderer::alphaCutoff): their draws into the depth atlases (shadow_cutout) and
        // into the other depth-like passes (the distances, the motion pictures, the traced passes: their CUTOUT variants),
        // and the cut-out casters a traced frame draws into the tint maps instead of the shadow rays.
        std::uint32_t cutoutShadowDraws = 0, cutoutPassDraws = 0, cutoutTintCasters = 0;
        // Round 12, particle shadows: the batches drawn into the sun's and the local lights' tint maps.
        std::uint32_t particleShadowBatches = 0;
        std::uint32_t particleMotionBatches = 0;   ///< round 12: particle batches drawn into the motion picture
        std::uint32_t terrainLayerDraws = 0;       ///< round 13: colour-pass draws of a terrain's layers blended per pixel
        std::uint32_t contactShadows = 0;  ///< flat ground shadows drawn (shadow maps off)
        std::uint32_t shaderReloads = 0;   ///< programs rebuilt from OKAY_SHADER_DIR this frame
        std::uint32_t colorDraws = 0;      ///< draws in the colour pass for the items (instanced groups count once)
        std::uint32_t instancedDraws = 0;  ///< of all draws: those that drew several copies at once (colour and shadow)
        std::uint32_t instances = 0;       ///< copies drawn by those
        std::uint32_t shadowDraws = 0;     ///< draws in the shadow views (instanced groups count once)
        bool environment = false;          ///< the environment cube lit the frame (image-based light)
        bool environmentBaked = false;     ///< it was baked again before this frame (the environment changed)
        bool probes = false;               ///< the scene's baked light probes lit the frame's diffuse ambient
        std::uint32_t reflectionProbes = 0;    ///< ReflectionProbe cubes ready this frame
        std::uint32_t reflectionProbeBakes = 0;   ///< of them drawn again before this frame
        std::uint32_t lightProbeBakes = 0;     ///< light probes drawn on the GPU before this frame (LightProbeGrid::realtime)
        bool aoInLit = false;                  ///< lit applied the horizon AO to the ambient light (not multiplied onto the frame)
        std::uint32_t streamedTextures = 0;    ///< pictures resident from a level below their top (TextureStreamer)
        std::uint32_t compressedTextures = 0;  ///< pictures block-compressed on the device (DDS)
        std::uint32_t textureRemakes = 0;      ///< pictures made (again) this frame at a new base level
        bool taa = false;                      ///< temporal anti-aliasing resolved this frame
        float renderScale = 1.0f;              ///< the share of the output's width and height drawn this frame (UpscaleSettings)
        std::uint32_t renderWidth = 0, renderHeight = 0;   ///< the drawn size (the output's at full scale)
        bool upscaled = false;                 ///< TAA brought a smaller frame to the output's size
        bool sharpened = false;                ///< the adaptive sharpening ran after the upscale
        bool ssr = false;                      ///< screen-space reflections drawn this frame
        bool subsurfaceBlur = false;           ///< round 13: the light under subsurface materials spread (sss.okayshader)
        bool screenGi = false;                 ///< round 13: the light bounced on the screen (ssgi.okayshader)
        bool screenGiRestart = false;          ///< round 15: ... with its history started afresh (not drawn in this view's last frame)
        std::uint32_t oitItems = 0;            ///< round 13: see-through items mixed in any order (oit.okayshader)
        std::uint32_t oitGlass = 0;            ///< round 14: of them, glass with transmission (the sums after the frame copy)
        std::uint32_t oitParticleBatches = 0;  ///< round 14: alpha-blended particle systems drawn into the sums
        bool waterSplit = false;               ///< round 15: see-through things split at the water's level (ScreenSettings::waterSplit)
        std::uint32_t waterSplitWaters = 0;    ///< round 16: the waters the split used (at most 4)
        std::uint32_t waterSplitPanes = 0;     ///< round 16: alpha-blended items drawn split without "See-through in any order"
        std::uint32_t hairDraws = 0;           ///< round 13: colour-pass draws with the Hair shader
        bool cloudMotion = false;              ///< round 13: the clouds' own motion drawn into the motion picture
        std::uint32_t screenPasses = 0;        ///< the motion / surface passes, SSR, TAA and the volumetric fog's passes
        bool volumetricFog = false;            ///< the froxel fog replaced lit's analytic fog this frame
        bool volumetricFogKept = false;        ///< ... with last frame's cells (nothing they are made from changed)
        bool distanceKept = false;             ///< the full-size distance picture kept from last frame (OpaqueDistanceKey)
        bool aoHorizon = false;                ///< the ambient occlusion was the horizon-based one this frame
        std::uint32_t smallCastersSkipped = 0;   ///< casters left out of a cascade for being smaller than SmallCasterTexels()
        std::uint32_t occluders = 0;             ///< items drawn into this frame's occluder depth (OcclusionCulling)
        std::uint32_t occlusionCulled = 0;       ///< items left out of the colour pass: behind last frame's occluders
        bool occlusionReady = false;             ///< an occluder depth from an earlier frame was there to test against
        std::uint32_t occlusionOtherView = 0;    ///< 1: the occluder depth there was another view's, so nothing was tested
        std::uint32_t gpuCasters = 0;            ///< sun casters handed to the GPU culling pass (GpuShadowCulling)
        std::uint32_t gpuCasterGroups = 0;       ///< their mesh groups: one indirect draw per group and cascade
        std::uint64_t meshUploadBytes = 0;       ///< mesh bytes sent to the device this frame
        std::uint32_t meshDeferred = 0;          ///< mesh uploads put off to a later frame by MeshUploadCapBytes()
        std::uint32_t lodFallbacks = 0;          ///< objects drawn with a coarser, already uploaded LOD level meanwhile
        std::uint32_t lodFades = 0;              ///< LOD levels drawn a second time this frame while they fade out (dithered)
        std::uint32_t meshEvicted = 0;           ///< mesh entries dropped this frame to keep under MeshBudgetBytes()
        std::uint32_t meshPrefetched = 0;        ///< meshes of loaded streaming cells uploaded before they were seen
        std::uint64_t meshResidentBytes = 0;     ///< mesh bytes on the device after this frame
        std::uint32_t animatedMeshes = 0;        ///< meshes refilled as animated this frame (changing in place every frame)
        bool clustered = false;                  ///< lit read this frame's lights from the light clusters (ClusteredLighting)
        std::uint32_t lightsDropped = 0;         ///< lights past the limit (16 without clusters, kMaxClusterLights with)
        // ---- ray tracing (RayTracing() below) ----
        bool rayTraced = false;                  ///< this frame's sun shadow, occlusion and reflections came from rays
        std::uint32_t rtInstances = 0;           ///< objects in the frame's ray-traced scene
        std::uint64_t rtTriangles = 0;           ///< triangles in its distinct meshes' trees
        std::uint32_t rtMeshesBuilt = 0;         ///< mesh trees built this frame (new or changed meshes)
        bool rtTopRebuilt = false;               ///< the tree over the objects was built again (something moved)
        std::uint32_t rtUploadRecords = 0;       ///< vec4 records of the hierarchy sent to the device this frame
        std::uint32_t rtReflectors = 0;          ///< objects drawn into the reflection pass (smooth, reflective)
        bool rtOverBudget = false;               ///< the scene had more than RayTracingTriangleBudget(): shadow maps
        std::uint32_t rtDeforming = 0;           ///< skinned meshes in the ray scene (skinned on the CPU for it, refitted)
        std::uint32_t rtGpuSkinned = 0;          ///< of the GPU-skinned ones: skinned and refitted on the GPU (rtskin)
        std::uint32_t rtSkinDispatches = 0;      ///< rtskin.okayshader dispatches this frame (one skin, one per tree depth)
        std::uint32_t rtDraws = 0;               ///< draws of the trace passes (instanced groups count once)
        bool rtWater = false;                    ///< the water's reflections were ray traced (round 7)
        std::uint32_t rtWaterDraws = 0;          ///< water surfaces drawn with their mirror rays
        std::uint32_t rtInstancedDraws = 0;      ///< of those: draws of several copies at once
        std::uint32_t rtLocalLights = 0;         ///< spot / point lights whose shadows the rays traced (no shadow tiles)
        std::uint32_t rtSeeThrough = 0;          ///< see-through items traced for their sun shadow
        std::uint32_t rtPictures = 0;            ///< base-colour pictures in the reflection atlas
        std::uint32_t rtTerrainLayers = 0;       ///< round 16: traced instances with painted terrain layers (hits blend them)
        bool rtGI = false;                       ///< the ray-traced probes lit this frame's ambient (RayTracedGI)
        std::uint32_t rtGIProbes = 0;            ///< probes in their grid
        std::uint32_t rtGIUpdated = 0;           ///< probes that shot their rays this frame
        bool rtGIReset = false;                  ///< the grid changed: every probe starts again
        bool rtHistory = false;                  ///< the temporal denoise had last frame's results to blend in
        std::uint64_t rtHistoryBytes = 0;        ///< the denoise history's two buffers (16 bytes a pixel each; 0 off)
        bool rtSsrMask = false;                  ///< the reflection pass skipped last frame's SSR hits
        bool rtResultsFit = false;               ///< the buffer the traced results go into holds all of this frame's records
        std::uint32_t decals = 0;                ///< decals projected this frame (the ranked uniforms, or all in the clusters)
        bool decalsClustered = false;            ///< the decals went through the light clusters (lit CLUSTERED)
        std::uint32_t transmissive = 0;          ///< see-through items (MeshRenderer::transmission) drawn after the copy
        bool refraction = false;                 ///< the frame behind them was copied for them to refract
        // ---- water (Water.hpp; docs/rendering/okay_renderer.md "Water") ----
        std::uint32_t waterItems = 0;            ///< Water surfaces drawn with lit WATER (after the frame copy)
        bool oceanFft = false;                   ///< the FFT ocean ran on the GPU this frame (ocean.okayshader)
        bool waterGerstner = false;              ///< a water surface summed Gerstner waves per pixel instead
        bool caustics = false;                   ///< the caustics picture was drawn
        bool underwater = false;                 ///< the camera was under a water surface: the underwater pass ran
        std::uint32_t oceanFfts = 0;             ///< FFT oceans computed this frame (one per distinct spectrum and time)
        std::uint32_t causticWaters = 0;         ///< Water surfaces whose caustics were drawn this frame (one atlas tile each)
        std::uint32_t waterMotion = 0;           ///< Water surfaces drawn into the motion picture (their own motion for TAA)
        bool skyMotion = false;                  ///< the sky's motion (the camera's turning) drawn into the motion picture (round 8)
        std::uint32_t waterPatternMotion = 0;    ///< of them, those carried by their waves' pattern (round 8; waves::PatternFlow)
        bool waterReflections = false;           ///< the water marched its screen-space reflections
    };
    /// The environment atlas's bakes so far (a still scene bakes once).
    std::uint32_t EnvironmentBakes() const { return m_env.Bakes(); }
    /// The light-probe grid's uploads so far (an unchanged grid is uploaded once).
    std::uint32_t ProbeUploads() const { return m_lightData.uploads; }
    /// Light probes drawn on the GPU so far (LightProbeGrid::realtime; LightProbesGpu.cpp).
    std::uint32_t GpuProbeBakes() const { return m_gpuProbes.bakedTotal; }
    /// Light probes drawn on the GPU per frame at most, when the scene changed (none while it is still).
    static int& LightProbeBudget() { static int probes = 4; return probes; }
    /// Decals the lit program projects per frame at most without the light clusters (the most important first: the largest
    /// seen from the eye). With the clusters (lit CLUSTERED, where the device has compute) up to kMaxClusterDecals,
    /// each pixel looping over its cluster's list only.
    static int& DecalBudget() { static int decals = 8; return decals; }
    static constexpr int kMaxClusterDecals = 256;
    /// Decals the last frame projected (through the uniforms or the clusters).
    int FrameDecalCount() const { return (int)m_stats.decals; }
    /// Geometry streaming (stage 4 part 5): at most this many mesh bytes go to the device in one frame (the first mesh of
    /// a frame always goes, so a big one still arrives); the rest wait for the next frames, and an object with an LOD
    /// Group draws with a coarser level that is already there meanwhile (levels upload coarsest first).
    /// 32 MB; OKAY_MESH_STREAM_UPLOAD_MB gives another size at start (tests, comparisons), as the pictures' cap has.
    static std::uint64_t& MeshUploadCapBytes();
    /// Mesh memory on the device: past this, the entries unused for longest (not drawn this frame) are dropped.
    /// 512 MB; OKAY_MESH_STREAM_MB gives another size at start.
    static std::uint64_t& MeshBudgetBytes();
    /// The sun's instanceable casters culled on the GPU (stage 5, piece 4): gathered once per frame instead of tested on
    /// the CPU against every cascade; a compute pass (assets/shaders/okr/cull.okayshader) tests each against each
    /// cascade's frustum and the small-caster rule and writes the draw commands and copies; one indirect draw per mesh
    /// and cascade. Used where the device has compute and indirect draws and the frame has at least GpuShadowCullMin()
    /// such casters; skinned, deformed and single-mesh casters stay on the CPU path. On by default.
    static bool& GpuShadowCulling() { static bool on = true; return on; }
    /// Clustered lighting (stage 6, piece 2): where the device has compute, a compute pass (cluster.okayshader) sorts the
    /// frame's lights into a grid of clusters (kClusterTiles x kClusterTilesY tiles times kClusterSlices depth slices)
    /// and lit loops over its pixel's cluster only: up to kMaxClusterLights lights a frame, kMaxClusterList per cluster.
    /// Without compute (or off), lit takes the first 16 lights, as before. On by default; read when the renderer starts.
    static bool& ClusteredLighting() { static bool on = true; return on; }
    static constexpr std::uint32_t kMaxClusterLights = 1024, kMaxClusterList = 32;
    static constexpr std::uint32_t kClusterTiles = 16, kClusterTilesY = 9, kClusterSlices = 24;
    static std::uint32_t& GpuShadowCullMin() { static std::uint32_t casters = 64; return casters; }
    /// Occlusion against the depth of the big objects of an earlier frame (stage 5, piece 3): each frame the items that
    /// cover at least OccluderScreenSize() of the view height draw their distance into a small picture, read back without
    /// waiting; when it arrives (a frame or two later) it becomes an OcclusionBuffer, and items hidden behind it in that
    /// frame's view are left out of the colour pass (they still cast shadows). On by default.
    static bool& OcclusionCulling() { static bool on = true; return on; }
    static float& OccluderScreenSize() { static float fraction = 0.15f; return fraction; }
    /// Occlusion runs only in frames with at least this many visible items: the occluder pass and its read-back cost a
    /// little every frame (the read-back waits for the GPU on OpenGL and Direct3D through bgfx), which a small scene
    /// never wins back.
    static std::uint32_t& OcclusionMinItems() { static std::uint32_t items = 256; return items; }
    /// After a test that hides less than 1 / 20 of the items, occlusion rests this many frames before it tries again
    /// (a view with nothing big in front costs one occluder pass in that many frames, not one every frame).
    static int& OcclusionRestFrames() { static int frames = 30; return frames; }
    /// A caster whose bounding sphere is narrower than this many texels of a sun cascade is left out of that cascade (its
    /// shadow there would be under a texel: the filter could not show it). 0 keeps every caster. Stage 5, piece 2.
    static float& SmallCasterTexels() { static float texels = 1.0f; return texels; }
    // ---- ray tracing (docs/rendering/okay_renderer.md, "Ray tracing"; RayTracing.hpp) --------------------------------
    /// Ray-traced sun shadows (soft: a cone of rays the size of the sun's Soft Edges, smoothed by distance-aware
    /// filtering), ambient occlusion and mirror reflections, traced through the scene's two-level hierarchy in a pass before
    /// the colour pass (raytrace.okayshader, rtresolve.okayshader) and read by lit (RAYTRACED). They replace the sun's
    /// shadow cascades in that frame. On where the device has compute and the frame's distinct meshes hold at most
    /// RayTracingTriangleBudget() triangles (else the shadow maps, as before). OKAY_RAYTRACING=0 when the renderer starts,
    /// or this switch set to false at any time, gives the shadow maps back.
    static bool& RayTracing() { static bool on = true; return on; }
    static std::uint64_t& RayTracingTriangleBudget() { static std::uint64_t triangles = 1000000; return triangles; }
    /// The occlusion rays' length in metres (0: no ray-traced ambient occlusion).
    static float& RayTracedOcclusion() { static float metres = 1.0f; return metres; }
    /// Spot / point lights (those the shadow plan gives tiles to, in its order) whose shadows are traced instead of drawn
    /// into tiles: at most 4 a frame (0: none; the rest keep their tiles).
    static int& RayTracedLocalLights() { static int lights = 4; return lights; }
    /// The temporal denoise: how much of the reprojected history the traced shadow, occlusion, local shadows and reflections
    /// keep each frame (0: none, only the spatial filter; it is clamped to this frame's neighbourhood and dropped where the
    /// point was hidden last frame).
    static float& RayTracedHistory() { static float keep = 0.85f; return keep; }
    /// Meshes skinned on the GPU for drawing are skinned on the GPU for the rays too (rtskin.okayshader: no CPU copy, the
    /// tree refitted level by level on the GPU). Off (this switch, or OKAY_RT_GPU_SKIN=0 when the renderer starts): skinned
    /// on the CPU for the rays and refitted there, as before.
    static bool& RayTracedGpuSkinning() { static bool on = true; return on; }
    /// Ray-traced global illumination (docs/rendering/okay_renderer.md, "Ray-traced global illumination"): the scene's
    /// light-probe grid (LightProbeGrid; one is placed over the scene when it has none) is lit by rays each frame instead of
    /// a bake, light bouncing off every surface, and lit reads it with a visibility test so light does not leak through
    /// walls. On wherever the rays are (RayTracing()); OKAY_RAYTRACED_GI=0 when the renderer starts, or this switch, turns
    /// it off. RayTracedGIProbes() probes shoot RayTracedGIRays (64) rays a frame, in turn; RayTracedGIHysteresis() of a
    /// probe's old light is kept at each update.
    static bool& RayTracedGI() { static bool on = true; return on; }
    /// The mirror rays of smooth, reflective items (the reflection pass; off: their reflections from SSR and the
    /// environment, as without ray tracing).
    static bool& RayTracedReflections() { static bool on = true; return on; }
    static int& RayTracedGIProbes() { static int probes = 256; return probes; }
    static float& RayTracedGIHysteresis() { static float keep = 0.9f; return keep; }
    static constexpr int kRayTracedGIRays = 64, kRayTracedGITexels = 8;
    /// The ray-traced programs were built (the device has compute and the driver took them).
    bool RayTracingReady() const { return m_rtOn; }
    // ---- end of the ray tracing block ----
    /// Water surfaces drawn by lit WATER (Water.hpp: the waves per pixel, refraction, absorption, reflections, foam,
    /// caustics and the underwater view). Off (this switch, or OKAY_WATER=0 when the program starts): the Water's mesh drawn
    /// as any alpha-blended item, as before.
    static bool& WaterSurfaces() { static bool on = !(std::getenv("OKAY_WATER") && std::string(std::getenv("OKAY_WATER")) == "0"); return on; }
    const Stats& LastStats() const { return m_stats; }
    /// The pictures on the device: DDS pictures block-compressed, every picture streamed by mip level (Textures.hpp).
    TextureStreamer& Textures() { return *m_streamer; }

    // ---- anti-aliasing mode, temporal anti-aliasing and screen-space reflections (ScreenEffects.hpp) ----
    struct ScreenSettings {
        AntiAliasing antiAliasing = AntiAliasing::Temporal;  ///< OKAY_ANTIALIAS=taa|msaa|edge|host|off
        TaaSettings taa;
        UpscaleSettings upscale;                             ///< the render scale, its sharpening, dynamic resolution
        SsrSettings ssr;                                     ///< on; OKAY_SSR=0 turns it off
        VolumetricFogSettings fog;                           ///< on with the scene's fog; OKAY_VOLUMETRIC_FOG=0 turns it off
        SkySettings sky;                                     ///< the physical atmosphere and volumetric clouds; OKAY_ATMOSPHERE=0, OKAY_CLOUDS=0
        /// Ambient occlusion by horizons with normals (gtao.okayshader) where AO is on; false (OKAY_AO=legacy): the old
        /// depth-only SSAO surface the old renderers share, kept until they are deleted (like-for-like bench comparisons).
        bool aoHorizon = true;
        /// Ambient occlusion at all (DisplaySettings' "Shading in corners" Off turns it off even where the scene asks).
        bool ao = true;
        /// Shadows (DisplaySettings' Shadows switches): soft shadows whose edge widens with the gap between caster and
        /// receiver (a blocker search, then a filter sized by the penumbra); contact shadows (a short ray toward the sun
        /// through the depth picture, `contactLength` metres, in the horizon AO pass: they need `aoHorizon`); the shadow
        /// cache (a cascade or a local tile is drawn again only when what is in it moved).
        bool softShadows = true;
        bool contactShadows = true;
        float contactLength = 0.4f;
        /// The contact shadows' own temporal smoothing (round 7): how much of last frame's smoothed picture is kept, read
        /// where each point was then and clamped to this frame's 3 x 3 neighbourhood (0: none; TAA alone smooths them).
        float contactHistory = 0.8f;
        /// Round 8: how many shadowed local lights (the brightest at the camera) get contact shadows, at most 6; more than 2
        /// need an RGBA32F picture (the packed layout), else 2.
        int contactLamps = 6;
        bool shadowCache = true;
        /// The camera effects this renderer may run (a scene's post settings choose which a frame uses).
        CameraEffectSwitches camera;
        /// The sky's own motion when the camera turns (round 8): where the motion pass drew nothing, the camera's rotation
        /// (the sky is infinitely far: its moving does not shift it), so TAA reprojects it and motion blur smears it.
        bool skyMotion = true;
        /// The water pieces (DisplaySettings' water switches).
        WaterSettings water;
        /// Round 10, the particles: the scene's light and the sun's shadow on systems that ask for it
        /// (ParticleSystem::lighting; OKAY_PARTICLE_LIGHTING=0: every system shines by itself, as before), and soft edges
        /// where a particle meets a surface (ParticleSystem::softness; OKAY_SOFT_PARTICLES=0: the hard line).
        bool particleLighting = true;
        bool softParticles = true;
        /// Round 11: see-through and glass shadow casters cast partial, tinted shadows (the shadow tint maps,
        /// shadow_tint.okayshader; OKAY_SEETHROUGH_SHADOWS=0: as before, alpha under 1 casts nothing and glass a full
        /// shadow), and surfaces with a height picture show depth (parallax occlusion mapping, MeshRenderer::heightMap;
        /// OKAY_RELIEF=0: flat).
        bool seeThroughShadows = true;
        bool relief = true;
        /// Round 12: particle systems with ParticleSystem::castShadows draw their puffs into the shadow tint maps
        /// (OKAY_PARTICLE_SHADOWS=0: particles cast no shadow, as before).
        bool particleShadows = true;
        /// Round 12: moving particles write their own motion into the motion picture (TAA and motion blur follow them
        /// instead of what is behind them). No player switch: it is part of TAA being right; off only for comparisons.
        bool particleMotion = true;
        /// Round 13: a Terrain's painted layers are blended per pixel from its weights and the layer pictures (Terrain::
        /// BlendLayers, lit.okayshader matLayers; OKAY_TERRAIN_LAYERS=0: the baked ground picture, as before).
        bool terrainLayers = true;
        /// Round 14: with terrainLayers, cliffs read the layers along the world's axes too (triplanar; OKAY_TERRAIN_CLIFFS=0:
        /// along the terrain's flat map only, as round 13).
        bool terrainCliffs = true;
        /// Round 16: with terrainLayers, the ray-traced hits and the GI probes' rays blend the painted layers too (their
        /// pictures and the weights as atlas tiles; raytrace.okayshader). No player switch: part of "Sharp painted ground";
        /// off only for comparisons (the baked picture's tile, as round 15).
        bool rayTerrainLayers = true;
        /// Round 13: the diffuse light of Subsurface materials is spread across their surface in screen space by their
        /// Light Spread (sss.okayshader; OKAY_SUBSURFACE_BLUR=0: lit's wrapped light only, as before).
        bool subsurfaceBlur = true;
        /// Round 13: light bounced off nearby surfaces found on the screen (ssgi.okayshader; OKAY_SCREEN_GI=0: none).
        ScreenGiSettings screenGi;
        /// Round 13: see-through (alpha-blended) surfaces mixed by weighted blended order-independent transparency
        /// (OKAY_BLENDED_TRANSPARENCY=0: sorted back to front by their centres, as before).
        bool blendedTransparency = true;
        /// Round 15: in a frame with water, the see-through items, glass and particles are split at the water's level: the
        /// far side of it is mixed and composited before the water's frame copy (so the water refracts it), the near side
        /// after the water (so it shows in front of it). No player switch: part of "See-through in any order" being right
        /// (particles are split also when that switch is off); off only for comparisons (round 14's order). Round 16: by up
        /// to four waters at once, and with that switch off the alpha-blended items are split too (drawn sorted, each side).
        bool waterSplit = true;
        /// Round 13: the clouds' own motion (their drift) written into the motion picture over the sky's, so TAA and motion
        /// blur follow them. No player switch: part of TAA being right; off only for comparisons.
        bool cloudMotion = true;
        /// From DisplaySettings' renderer switches (the quality level, the player's own choices, the environment
        /// variables); a renderer then follows the switches whenever DisplaySettings::Generation() moves.
        ScreenSettings();
    };
    ScreenSettings& Screen() { return m_screenSettings; }
    /// Follow DisplaySettings' renderer switches now (as the next frame would), outside a frame: never between a frame's
    /// submissions (it may build programs). For a host that changed the settings between frames, and tests.
    void FollowSettingsNow() { FollowSettings(false); }
    /// The seconds eye adaptation (automatic exposure) counts per frame: -1 (the default) Time::DeltaTime(), clamped to
    /// 0..0.25 (1/60 while it is 0); a value >= 0 is used as it is (tests, recordings at a fixed rate).
    static float& ExposureFrameSeconds() { static float s = -1.0f; return s; }
    /// Start afresh in time: forget what every view keeps from earlier frames (the histories of the temporal
    /// anti-aliasing, the ambient occlusion, the contact shadows and the ray tracing's denoise, the ray-traced probes'
    /// light, the adapted exposure) and begin the frame-by-frame sequences again (the TAA jitter cycle, the noise's
    /// turns: SequenceFrame). The next frames then come out as on a renderer that has drawn nothing yet. For a cut to
    /// another scene or camera, and for tests whose numbers must not depend on the frames drawn before them.
    void RestartHistory();
    /// Forget the adapted exposure of every view (the next frame measures afresh).
    void ResetExposure() { for (int i = 0; i < 4; ++i) m_post.ResetExposure(i); }
    /// The post chain's look-up table (its size, 0 when none loaded, and why).
    int LutSize() const { return m_post.LutSize(); }
    /// Camera-effect draws that left a texture slot unbound (PostPasses::CameraEffectsUnboundDraws): 0 when right.
    std::uint32_t CameraEffectsUnboundDraws() const { return m_post.CameraEffectsUnboundDraws(); }
    /// The volumetric fog's passes (tests read its atlas back for diagnostics).
    VolumetricFog& VolumetricFogPasses() { return m_volFog; }
    /// The sky pass (tests read the atmosphere's tables and the clouds' shadow map back through SkyPass::Parts).
    SkyPass& SkyPasses() { return m_sky; }

private:
    struct MeshEntry {
        VertexBufferHandle vb;
        IndexBufferHandle ib;            // the distinct vertices' indices (IndexCorners); invalid: vb is the expansion itself
        std::uint32_t vertexCount = 0;
        std::uint32_t indexCount = 0;
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        const void* np = nullptr; std::size_t nn = 0;
        const void* up = nullptr; std::size_t un = 0;
        std::uint64_t sampleHash = 0;
        std::uint64_t lastUse = 0;
        std::vector<std::array<int, 3>> slotRanges;   // {slot, first corner, count} per material slot (empty: none):
                                                      // an index range with `ib`, a vertex range without
        std::uint32_t refs = 0;                       // static meshes (MeshLink) drawing with this entry
        std::uint64_t bytes = 0;                      // on the device (vertex + index buffers): the memory budget's count
    };
    /// A static mesh object and the shared entry its content uploaded to: objects whose meshes are equal in every value
    /// (MeshFull) draw with one entry, so their runs can be one instanced draw.
    struct MeshLink {
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        const void* np = nullptr; std::size_t nn = 0;
        const void* up = nullptr; std::size_t un = 0;
        std::uint64_t sampleHash = 0;
        std::uint64_t lastUse = 0;
        std::uint64_t key = 0;        // the content hash: m_meshes' key (or the link's own key once animated)
        MeshEntry* entry = nullptr;   // null: the mesh has nothing to draw
        std::uint64_t changedFrame = 0;   // the last frame its content changed
        std::uint32_t changeRun = 0;      // frames in a row it changed; from kAnimatedRun on it is animated: its own
                                          // entry, refilled as plain corners (no content hash, no IndexCorners)
    };
    /// Set `e`'s buffers for the next draw: all of it, or corners [first, first + count).
    void BindEntry(const MeshEntry& e, std::uint32_t first = 0, std::uint32_t count = 0xffffffffu);
    /// A mesh object stops using its entry; the entry is freed when no object uses it.
    void DropLinkEntry(MeshLink& l);
    /// The frame's shadow casters, gathered once a frame (GatherCasters, when shadows are on): every object that casts
    /// into some shadow view (visibility::Frame::ShadowCasterAnyView) with what each view's tests need. DrawCasters,
    /// ShadowViewKey and GpuCastersPrepare walk this list instead of the whole scene: they ran once per cascade and per
    /// local light tile, each looking up the object's components and working out its matrix and sphere again (editor
    /// speed, 2026-12-11: every object and every shadowed light added that work to every view).
    void GatherCasters(const Scene& scene, const GameObject* ignore);
public:
    struct FrameCaster {
        GameObject* go = nullptr;
        const Mesh* mesh = nullptr;             ///< the mesh it casts with (the camera's LOD, ShadowLodBias)
        const MeshRenderer* mr = nullptr;
        Mat4 model;                             ///< object -> world
        Vec3 c; float r = 0.0f;                 ///< world bounding sphere (ObjectWorldSphere) when `sphere`
        bool sphere = false;                    ///< false: no sphere, never culled (as CulledByFrustum)
        bool deformed = false;                  ///< a Character or SkinnedMesh on it: never instanced, never cached
        bool seeThrough = false;                ///< drawn into the tint maps instead in a frame that has them
        bool onGpu = false;                     ///< GpuCastersPrepare took it: the GPU culls and draws it in the cascades
    };
private:
    std::vector<FrameCaster> m_frameCasters;
    /// The shadow casters of one view (a cascade or a local tile): `lightVp` the light's view-projection, `range` the
    /// light whose range limits the casters (local tiles), null for the sun. Copies of one static mesh draw instanced.
    /// `minDiameter` (world units, sun cascades only; 0 = none): casters whose bounding sphere is narrower are left out.
    void DrawCasters(std::uint16_t view, const Scene& scene, const GameObject* ignore, const Mat4& lightVp,
                     const Mat4& toDevice, const LightSample* range, float minDiameter = 0.0f);
    /// GpuShadowCulling: gather the instanceable sun casters, upload them and dispatch the culling into view 0 (before
    /// cascade 0's draws). False (nothing done) when the path does not apply; then every caster takes the CPU path.
    bool GpuCastersPrepare(const Scene& scene, const GameObject* ignore, const ShadowPlan& plan);
    /// The GPU-culled casters of cascade `c`: one indirect draw per mesh group.
    void GpuCastersDraw(std::uint16_t view, int c, const Mat4& toDeviceLightVp);
    const MeshEntry* MeshFor(const Mesh& mesh, bool dynamic);
    /// The mesh an object draws with this frame: `mesh` when it is on the device or may go up now, else a coarser level
    /// of its LOD Group: first one that is on the device already (the nearest level to the one wanted, finer or coarser,
    /// so an object that was drawn last frame is drawn this frame too), else a coarser one that fits, the coarsest
    /// first. Null when neither (an object with no LOD Group, or none of its levels: drawn when its mesh arrives).
    const MeshEntry* MeshForStreamed(const GameObject* go, const Mesh& mesh);
    /// `mesh`'s entry when it is on the device as it was last looked up (no upload, no hashing); null otherwise.
    const MeshEntry* ResidentMesh(const Mesh& mesh);
    /// The meshes object `go` can draw with, in upload order: its LOD Group's levels coarsest first, then its own mesh.
    /// Empty for a skinned or Character object (those are not cached).
    static void StreamedMeshesOf(const GameObject& go, std::vector<const Mesh*>& order);
    /// Geometry streaming's per-frame work: meshes of newly loaded cells uploaded before they are seen (with the upload
    /// left in this frame's cap), and the memory budget kept by dropping the least recently drawn entries.
    void StreamMeshes();
    void CountMeshUpload(std::uint64_t bytes);
    void EvictToBudget();
    TextureHandle TextureFor(const std::string& name);
    SamplerDesc SamplerFor(TextureHandle t, bool pixel) const;
    std::unique_ptr<TextureStreamer> m_streamer;   // the pictures (made in the constructor)
    static TextureHandle TextureForCb(void* self, const std::string& name);
    bool EnsureTargets(int w, int h, bool hdr, int samples, bool needOut);
    /// The frame up to its finished picture (every view submitted, nothing run yet). The picture's target in `picture`.
    bool Draw(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4], const GameObject* ignore,
              int samples, RenderTargetHandle& picture);
    PassProgram m_presentProg;   // the copy into a window / host target
    bool EnsureDepthTarget(int w, int h);
    bool EnsureLocalAtlas(int size);
    bool BindDrawGeometry(GameObject* go, const Mesh& mesh, bool batched, const MeshEntry** entry = nullptr);
    /// Opaque items' distance from `eye` into `target` (w x h) in `view`; `minScreen` > 0 keeps only the items covering at
    /// least that fraction of the view height (the occluders).
    /// `skipWater`: leave the Water surfaces out (the water's own picture of what is behind it). `onlyWater` (round 15):
    /// the Water surfaces alone (the particles drawn after the water fade against them).
    void DrawLinearDepth(std::uint16_t view, RenderTargetHandle target, const Mat4& vp, const Vec3& eye, int w, int h, float minScreen,
                         bool skipWater = false, bool onlyWater = false);
    /// m_fogDepthRt at w x h (the frame's full-size distance picture: the volumetric fog's and the water's).
    bool EnsureFullDepthTarget(int w, int h);
    /// Occlusion culling: the occluder depth that has arrived becomes m_occ; the items it hides are left out of m_occItems;
    /// this frame's occluders are drawn and their read-back started. Returns the colour pass's item list. A picture is only
    /// tested in frames of the view it was drawn for (`vp` close to its camera, the same `w` x `h`, SameView): another
    /// view's occluders (the editor's Game view, a camera preview, viewport.screenshot) would hide what this one shows.
    const std::vector<visibility::Item>& OcclusionCull(const std::vector<visibility::Item>& items, const Mat4& vp, const Vec3& eye,
                                                       int w, int h);
    /// Round 16: for particles that collide with what the camera sees: the picture that has arrived goes into
    /// ParticleSeenDepth::Current(); this frame's opaque distances are drawn small (128 across) and read back without waiting.
    /// Only for a scene with such a live system. True when a picture arrived this frame.
    bool SeenDepthForParticles(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h);
    bool EnsureShadowAtlas(int w, int h);
    void Uniform(const char* name, const float* v, std::uint16_t n = 1);
    bool MakeProgram(int which, const ProgramBinaries& b);   // 0 lit, 1 shadow
    void BuildVariants();       // SKINNED / INSTANCED programs from the current engine texts
    void BuildPasses();         // sky, post, particles, linear depth, contact shadows, present copy
    void WatchEngineFiles();    // OKAY_SHADER_DIR's pass files
    void ReloadChanged();       // the frame's hot-reload check (before anything is submitted)
    struct WatchedFile { std::string path; std::uint64_t stamp = 0; };
    std::vector<WatchedFile> m_watch;
    std::chrono::steady_clock::time_point m_lastWatch{};
    bool m_variantsStale = false;
    // A custom .okayshader surface (MeshRenderer::Shader::Custom) spliced into lit.okayshader: one program per file,
    // built again when the file changes (oshader::LoadShaderFile's generation).
    struct CustomLit {
        std::uint64_t generation = ~0ull;
        ProgramHandle prog;
        std::unordered_map<std::string, std::uint8_t> stage;   // texture stages by sampler name (and b_lights / b_clusters)
        bool failed = false;
        bool writesAlpha = false;
    };
    CustomLit* CustomFor(const std::string& path, bool skinned = false);
    TextureHandle MaskAtlas();
    // GPU skinning (SkinnedMesh::UsesGpuSkinning): the bind pose with four joint indices and weights per vertex in one
    // static buffer, the joints' matrices per draw (bgfx's u_model, at most Caps::maxTransforms), and the SKINNED variants
    // of the programs.
    struct SkinEntry {
        VertexBufferHandle vb;
        std::uint32_t vertexCount = 0;
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        std::uint64_t bindVersion = 0, sampleHash = 0, lastUse = 0;
    };
    const SkinnedMesh* GpuSkin(GameObject* go, const Mesh& mesh, bool batched) const;
    /// Bind `skin`'s skinned buffer and its joints (`pre` times each skin matrix; null: the skin matrices alone).
    bool BindSkinned(const SkinnedMesh& skin, const Mesh& mesh, const Mat4* pre);
    std::unordered_map<const Mesh*, SkinEntry> m_skinMeshes;
    ProgramHandle m_skinProg, m_skinShadowProg;
    PassProgram m_skinDepthProg, m_skinContactProg;
    PassProgram m_depthInstProg;   // lineardepth INSTANCED: the distance passes' copies of one mesh in one draw
    std::vector<float> m_jointScratch;
    static constexpr int kMaskRows = 8;   // light masks in the atlas (the OpenGL renderer's limit)
    TextureHandle m_masks;
    std::size_t m_maskCount = 0;
    std::unordered_map<std::string, CustomLit> m_custom;
    const std::unordered_map<std::string, std::uint8_t>* m_bindStage = nullptr;   // the stages Bind uses (null: lit's)
    ProgramHandle m_bindProg;                                                     // the program Bind finds new samplers in
    void Bind(const char* sampler, TextureHandle tex, const SamplerDesc& s);

    // ---- screen effects (TAA, SSR): the motion / surface passes and the previous frame's matrices ----
    ScreenSettings m_screenSettings;
    ScreenEffects m_screenFx;
    // ---- water (Water.hpp): lit WATER, the ocean, caustics and underwater passes; this frame's water ----
    WaterPasses m_water;
    bool m_waterTried = false, m_waterOk = false;
    ProgramHandle m_waterProg;                                  // lit with WATER (and this renderer's CLUSTERED / RAYTRACED)
    std::unordered_map<std::string, std::uint8_t> m_waterStage; // its texture and buffer stages
    ProgramHandle m_waterNormalProg;                            // lit WATER 2 (ray tracing: the water's normals for its rays)
    std::unordered_map<std::string, std::uint8_t> m_waterNormalStage;
    std::unordered_map<std::string, UniformHandle> m_waterU;    // its own uniforms (u_water*)
    std::vector<std::size_t> m_waterItems;                      // this frame's water surfaces (indices into the drawn list)
    struct WaterFrame {
        // Per Water surface this frame (up to kMaxWaters; later ones take the Gerstner stand-in and no caustics): its FFT
        // ocean's slot in m_water (-1: none) and its caustics tile (-1: none) with the tile's square on the water.
        static constexpr int kMaxWaters = 8;
        struct PerWater {
            const void* water = nullptr;
            int ocean = -1;
            int causticTile = -1;
            float causticRect[3] = {0, 0, 0};
        } waters[kMaxWaters];
        int count = 0;
        const PerWater* Find(const void* w) const {
            for (int i = 0; i < count; ++i) if (waters[i].water == w) return &waters[i];
            return nullptr;
        }
        const void* main = nullptr;    // the Water the camera is under (else the first): the underwater pass's
        bool under = false;            // the camera is under the main water's surface
        float plane[4] = {0, 0, 0, 0}; // its surface at the camera: height, dh/dx, dh/dz, its level
        bool distance = false;         // m_fogDepthRt holds this frame's distances (drawn before the see-through view)
    } m_waterFrame;
    Vec3 m_eyeFrame{0, 0, 0};          // this frame's camera (the water's under-the-surface test per item)
    bool BuildWaterProgram();
    void PrepareWater(const Scene& scene, const std::vector<visibility::Item>& items, const Mat4& vp, const Vec3& eye, int w, int h);
    void SetWaterUniforms(const visibility::Item& it);
    VolumetricFog m_volFog;
    bool m_volTried = false, m_volOk = false;
    RenderTargetHandle m_fogDepthRt;   // the fog's full-size distance picture (the linear depth program)
    // The screen shadows (gtao.okayshader MODE 3; docs "Shadows"): drawn before the colour pass from this frame's distances
    // (m_fogDepthRt, drawn first): last frame's AO carried to this frame's pixels and the contact shadows toward the sun
    // and the two strongest local lights. m_distanceEarly: m_fogDepthRt already holds this frame's distances.
    PassProgram m_screenShadowProg;
    bool m_ssTried = false, m_ssOk = false;
    static constexpr int kContactLamps = 6;   // local lights with contact shadows in the packed RGBA32F picture (round 8)
    bool m_ssPackedOk = true;                 // false once an RGBA32F picture could not be made (then RGBA8, two lamps)
    bool m_ssHistPacked = false;              // the history pictures hold the packed layout
    RenderTargetHandle m_ssRt;
    int m_ssW = 0, m_ssH = 0;
    TextureFormat m_ssF = TextureFormat::RGBA8;
    // Their temporal smoothing (gtao.okayshader MODE 4, round 7): two pictures swapped every frame, the newest what lit reads.
    PassProgram m_ssHistProg;
    bool m_ssHistTried = false, m_ssHistOk = false;
    RenderTargetHandle m_ssHist[2];
    int m_ssHistW[2] = {0, 0}, m_ssHistH[2] = {0, 0};
    TextureFormat m_ssHistF[2] = {TextureFormat::RGBA8, TextureFormat::RGBA8};
    int m_ssHistCur = 0;
    bool m_ssHistValid = false;
    std::uint64_t m_ssHistFrame = 0;
    int m_ssHistSize[2] = {0, 0};
    Mat4 m_ssPrevVp;                   // the view-projection the newest history was made with (OpenGL clip space)
    bool m_distanceEarly = false;
    std::uint64_t m_earlyDistKey = 0;  // OpaqueDistanceKey of what m_fogDepthRt holds (0: nothing known; any other draw into it)
    int m_fdw = 0, m_fdh = 0;
    RenderTargetHandle m_waterSoftRt;   // round 15: the water surfaces' distances (the near side's particles fade against them)
    int m_wsw = 0, m_wsh = 0;
    // motion.okayshader MODE 0 / 1 / 2 (and round 13's MODE 3, the subsurface widths), plain and SKINNED
    static constexpr int kMotionModes = 5;   // 4: round 13's diffuse colour (the bounced light)
    PassProgram m_motionProg[kMotionModes], m_motionSkinProg[kMotionModes];
    PassProgram m_motionInstProg[kMotionModes];         // ... and INSTANCED (Caps::instancing)
    std::vector<std::uint8_t> m_motionDone;             // DrawMotion, per item: 0 not asked, 1 did not move, 2 moved
    std::vector<Mat4> m_motionPrev;                     // ... its world now -> world last frame
    PassProgram m_motionDeformProg;                     // MODE 0 with DEFORMED: CPU-deformed meshes' own motion
    bool DrawDeformedMotion(std::uint16_t view, const visibility::Item& it, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp,
                            const Vec3& eye, bool water = false);
    void DrawSkyMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp, const Vec3& eye, const Vec3& prevEye);
    bool m_screenTried = false, m_screenOk = false;
    bool m_sssTried = false, m_sssOk = false;   // round 13: the subsurface blur's programs (motion MODE 3, sss.okayshader)
    bool m_sssFrame = false;                    // ... drawn this frame (lit writes the diffuse share into alpha: u_frame.w)
    bool m_ssgiTried = false, m_ssgiOk = false; // round 13: the bounced light's programs (motion MODE 4, ssgi.okayshader)
    // Round 13: weighted blended see-through surfaces (oit.okayshader): the sums and the share left, drawn against the
    // colour pass's depth, and the composite.
    bool m_oitTried = false, m_oitOk = false;
    PassProgram m_oitProg;
    RenderTargetHandle m_oitAccum, m_oitReveal, m_oitDepthOf;
    int m_oitW = 0, m_oitH = 0;
    std::vector<std::size_t> m_oitItems;
    std::vector<std::size_t> m_oitGlass;   // round 14: glass with transmission mixed in too (the sums after the frame copy)
    bool EnsureOitTargets(int w, int h);
    void DestroyOitTargets();
    // Per view (one renderer draws the editor's Scene and Game views in turn): the last camera and object matrices that
    // view drew with, matched by the camera (a slot whose last view-projection is close) and the size.
    struct PrevModel { Mat4 model; std::uint64_t frame = 0; };
    struct ViewState {
        Mat4 vp;
        Vec3 eye{0, 0, 0};             // the camera's place last frame (the sky's motion: round 8)
        int w = 0, h = 0;
        std::uint64_t lastFrame = 0;   // 0: free
        std::uint64_t giFrame = 0;     // round 15: the frame the bounced light was last drawn in for this view (0: none)
        std::unordered_map<const GameObject*, PrevModel> models;
        struct PrevJoints { std::vector<float> m; std::uint64_t frame = 0; };   // a GPU-skinned object's joint matrices
        std::unordered_map<const GameObject*, PrevJoints> joints;
        // A CPU-deformed mesh's corners (world); for a Water also its model matrix and water time then (its waves' pattern
        // is carried from there: round 8).
        struct PrevCorners { std::vector<float> world; std::uint64_t frame = 0; Mat4 model; float waterTime = 0.0f; };
        std::unordered_map<const GameObject*, PrevCorners> corners;
    };
    SkySettings m_skyFrame;   // this frame's: ScreenSettings::sky with the scene's sky settings
    ViewState m_views[ScreenEffects::kViews];
    int m_viewSlot = 0;
    RenderScaleController m_scaleCtl;   // dynamic resolution (UpscaleSettings::dynamic)
    float m_lastScale = 1.0f;           // the scale the last frame was drawn at
    int PickViewSlot(const Mat4& vp, int w, int h);
    /// The slot PickViewSlot would pick for this camera, without taking one (-1: none matches).
    int FindViewSlot(const Mat4& vp, int w, int h) const;
    /// Whether two view-projections are one camera a frame or so apart (every element within a quarter of its size, plus a
    /// quarter): FindViewSlot's rule. `distance` gets the sum of the differences.
    static bool SameView(const Mat4& a, const Mat4& b, float* distance = nullptr);
    PassProgram* BindOpaqueItem(const visibility::Item& it, PassProgram& plain, PassProgram& skinned, bool seeThrough = false);
    void DrawMotion(std::uint16_t view, int mode, const Mat4& jitteredVp, const Mat4& vp, const Vec3& eye, int w, int h);

    Device& m_dev;
    std::string m_error;
    ProgramHandle m_prog, m_shadowProg;
    ProgramHandle m_instProg, m_instShadowProg;   // the INSTANCED variants (Caps::instancing); invalid: one draw per object
    std::vector<float> m_instScratch;
    /// meshhash::MeshSample of a mesh, once a frame (SampleOf).
    struct MeshFrameSample { const void* vp = nullptr; std::size_t vn = 0; const void* tp = nullptr; std::size_t tn = 0; std::uint64_t frame = 0, hash = 0; };
    mutable std::unordered_map<const Mesh*, MeshFrameSample> m_frameSamples;
    std::uint64_t SampleOf(const Mesh& mesh) const;
    std::vector<const MeshEntry*> m_runEntries;                 // the colour pass's current run, per item
    std::vector<std::pair<const MeshEntry*, std::vector<std::uint32_t>>> m_runGroups;   // ... grouped by mesh
    std::vector<std::uint8_t> m_drawn;                          // items already drawn this frame (instanced)
    struct CasterBatch { const MeshEntry* entry = nullptr; std::vector<float> models; };
    std::vector<CasterBatch> m_casterBatches;
    std::unordered_map<const MeshEntry*, std::size_t> m_casterIndex;
    std::unordered_map<std::string, UniformHandle> m_u;         // the lit program's uniforms and samplers
    std::unordered_map<std::string, std::uint8_t> m_stage;      // the lit program's texture stages by sampler name
    UniformHandle m_uShadowDepthMvp;
    ShaderTarget m_target = ShaderTarget::Glsl;
    std::unique_ptr<ShaderLibrary> m_library;                   // OKAY_SHADER_DIR's copies (hot reload); null: embedded
    int m_libId[2] = {-1, -1};
    std::unordered_map<const Mesh*, MeshLink> m_meshLinks;      // per mesh object
    std::unordered_map<std::uint64_t, MeshEntry> m_meshes;      // per content (MeshFull); node addresses stay put
    TextureHandle m_white;
    RenderTargetHandle m_colorTarget, m_shadow, m_noShadow;
    int m_tw = 0, m_th = 0, m_sw = 0, m_sh = 0;
    bool m_tHdr = false, m_tOut = false;
    int m_tSamples = 1;
    RenderTargetHandle m_out;                 // the post chain's display picture (RGBA8, read back)
    int m_readStream = -1;                    // SetReadbackStream
    struct StreamUse { std::uint64_t call = 0; std::chrono::steady_clock::time_point at{}; };
    std::unordered_map<int, StreamUse> m_streamUse;   // each read-back stream's last Render (an idle one is dropped)
    std::uint64_t m_renderCalls = 0;          // Render calls so far
    RenderTargetHandle m_depthRt;             // linear depth (half size) for AO / depth of field
    RenderTargetHandle m_occRt;               // the occluders' distance (kOccW x kOccH), read back without waiting
    bool m_occReading = false;                // a read-back of m_occRt is under way
    Mat4 m_occReadVp;                         // the view the picture under way was drawn with
    int m_occReadW = 0, m_occReadH = 0;       // and the size of the frame it was drawn for
    Mat4 m_occPicVp;                          // the view of the picture in m_occ (tested only in frames of that view)
    int m_occPicW = 0, m_occPicH = 0;
    bool m_occValid = false;                  // m_occ holds an arrived picture
    int m_occPause = 0;                       // frames left without occlusion (the last test hid almost nothing)
    optimize::OcclusionBuffer m_occ{160, 90};
    std::vector<std::uint8_t> m_occPixels;
    std::vector<float> m_occInv;
    std::vector<visibility::Item> m_occItems;
    // Round 16: the coarse distance picture particles collide with (ParticleSystem::collideSeen; ParticleSeenDepth).
    RenderTargetHandle m_seenRt;
    bool m_seenReading = false;
    int m_seenW = 0, m_seenH = 0;
    Mat4 m_seenVp;
    Vec3 m_seenEye{0, 0, 0};
    const Scene* m_seenScene = nullptr;
    std::vector<std::uint8_t> m_seenPixels;
    // Geometry streaming
    std::uint64_t m_frameUploadBytes = 0;   // mesh bytes uploaded this frame
    std::uint64_t m_meshBytes = 0;          // mesh bytes on the device
    bool m_lastDeferred = false;            // the last MeshFor put its upload off (the cap)
    std::vector<std::uint64_t> m_prefetchRoots;   // loaded cells' roots still to upload (WorldStreamer::LoadedCellRoots)
    std::vector<std::uint64_t> m_cellRoots;       // every loaded cell's root while it lives: its meshes are not forgotten by age
    // The capped light list's choice (ShadowSetup.hpp ChooseLights): steady across frames
    std::vector<std::uint8_t> m_lightKept;
    std::vector<std::uint8_t> m_fogLightKept;   // the volumetric fog's choice last frame (VolumetricFog::ChooseLights)
    std::vector<int> m_lightOrder, m_lightPlace;
    std::vector<float> m_lightImportance;
    // ClusteredLighting
    std::vector<std::pair<std::string, float>> LitDefines(std::vector<std::pair<std::string, float>> d) const;
    /// Upload the frame's lights and dispatch cluster.okayshader into view 0; false when the frame uses the fixed list.
    bool ClustersPrepare(const std::vector<LightSample>& lights, const std::vector<float>& lightData, const Mat4& vp, const Vec3& eye);
    void BindClusters(const std::unordered_map<std::string, std::uint8_t>& stages);
    void ClustersOff();   // lit CLUSTERED could not be made: the fixed list (logged once)
    bool BuildClusterProgram();   // cluster.okayshader on the device (m_clusterProg, m_clusterStage); false: none
    /// Light clusters on or off while running: lit and its variants are built again (at a frame's start only).
    void SetClustered(bool on);
    /// Ray tracing wanted or not while running: its programs and lit RAYTRACED are built the first time it is wanted
    /// (at a frame's start); off, the frame takes the shadow maps (the programs stay for a later "on").
    void SetRayTraced(bool on);
    void RebuildLit();   // lit again with this renderer's defines (LitDefines), then its variants and the custom surfaces
    bool m_rtWanted = true;    // DisplaySettings' "Ray-traced shadows" (and RayTracing()) this frame
    bool m_rtAllowed = true;   // RayTracing() when this renderer started
    /// DisplaySettings' renderer switches into this renderer (Screen(), GpuShadowCulling, the clusters, the texture
    /// budget) when DisplaySettings::Generation() moved; `force` at Init. Also reports what the device can run.
    void FollowSettings(bool force);
    int m_settingsGen = -1;
    bool m_clusterAllowed = true;   // ClusteredLighting() when this renderer started
    bool m_clusterOn = false;                 // lit was built CLUSTERED (the cluster program is there)
    ProgramHandle m_clusterProg;
    int m_clusterStage[2] = {0, 1};           // the cluster program's lights, clusters stages
    ComputeBufferHandle m_clusterLights, m_clusterLists;
    std::uint32_t m_clusterLightsCap = 0;
    float m_clusterU[6][4] = {};              // u_clusterX, Y, W, D, Grid, Depth of this frame
    std::vector<float> m_lightArrays[8];      // per light: position, direction, colour, cone, rectangle, right, up, shadow
    std::vector<float> m_clusterData;         // the same, 8 records per light (the lights buffer)
    // GpuShadowCulling
    bool m_cullTried = false;
    ProgramHandle m_cullReset, m_cull;
    int m_cullStage[4] = {0, 1, 2, 3};        // casters, groups, copies, draws: their binding stages
    ComputeBufferHandle m_cullCasters, m_cullGroups, m_cullCopies;
    IndirectBufferHandle m_cullDraws;
    std::uint32_t m_cullCastersCap = 0, m_cullGroupsCap = 0, m_cullCopiesCap = 0, m_cullDrawsCap = 0;
    std::vector<float> m_cullCasterData, m_cullGroupData;
    std::vector<const MeshEntry*> m_cullGroupEntries;
    std::unordered_set<const GameObject*> m_cullOnGpu;   // casters the GPU draws this frame (DrawCasters skips them)
    bool m_cullActive = false;
    int m_dw = 0, m_dh = 0;
    RenderTargetHandle m_local;               // spot / point / area shadow tiles
    int m_localSize = 0;
    // The shadow cache (ScreenSettings::shadowCache): per cascade tile and per local tile, the key of what was drawn there
    // last (0: nothing valid). An atlas made again forgets its keys.
    std::uint64_t m_cascadeKey[4] = {};
    std::uint64_t m_localKey[64] = {};      // ShadowPlan::kMaxLocalTilesAll (checked in the .cpp)
    /// The key of one shadow view's content: its matrices, the atlas, and every caster in it (object, place, mesh). 0
    /// when it cannot be kept (a skinned or deforming caster in it): drawn every frame.
    std::uint64_t ShadowViewKey(const Scene& scene, const GameObject* ignore, const Mat4& lightVp, const Mat4& toDevice,
                                const LightSample* range, float minDiameter, std::uint64_t atlas) const;
    /// The key of the full-size distance picture (DrawLinearDepth into m_fogDepthRt without the water): the camera, the size
    /// and every opaque item it draws (object, place, mesh and its device copy). 0 when it cannot be kept (a skinned,
    /// deforming or not yet uploaded mesh): drawn every frame. Editor speed round 3.
    std::uint64_t OpaqueDistanceKey(const Mat4& vp, const Vec3& eye, int w, int h) const;
    // The frame passes (made on first use; a pass that fails is not tried again until the renderer is made again).
    ScreenQuad m_quad;
    SkyPass m_sky;
    EnvironmentLight m_env;          // the image-based light's cube (built with the passes; baked when the sky changes)
    LightDataTarget m_lightData;     // the split-sum table, the light masks and the light probes on the device
    // Light probes drawn on the GPU (LightProbeGrid::realtime; LightProbesGpu.cpp): the scene captured from each probe
    // (CaptureCube) and projected onto its harmonics, a few probes a frame while the scene changes.
    struct GpuProbeState {
        std::vector<std::uint8_t> dirty;   // per probe of the grid
        std::uint64_t sceneHash = 0, gridKey = 0;
        std::size_t next = 0;
        bool complete = false;             // every probe drawn at least once since the grid was made
        bool started = false;              // the region holds data (a CPU bake copied in, or GPU probes)
        std::uint32_t bakedTotal = 0;
        TextureHandle capture;             // the 32 x 32 cube a probe's view of the scene is drawn into
    } m_gpuProbes;
    bool m_bakingLightProbe = false;   // inside a light probe's capture: no probes, no filmic curve, no AO in lit
    bool m_probesOn = false;           // this frame's lit reads the probe region
    // Projected decals (Decal; Decals.cpp): this frame's chosen ones as the lit program's uniforms.
    struct FrameDecals {
        static constexpr int kMax = 8;
        int count = 0;
        float toBox[kMax * 16] = {}, tex[kMax * 4] = {}, tint[kMax * 4] = {}, fade[kMax * 4] = {};
    } m_decals;
    float m_clusterDecalBase = 0.0f, m_clusterDecals = 0.0f;   // this frame's decals in the lights buffer: first record, count
    std::vector<float> m_decalRecords;           // every decal in view, 8 records each (lit CLUSTERED, cluster.okayshader)
    std::vector<std::uint64_t> m_decalTileUse;   // the frame each picture tile was last used
    /// The decals of the frame, and the picture tiles of the decals' and the visible materials' maps (copied in when new).
    void UpdateDecals(const Scene& scene, const Mat4& vp, const Vec3& eye);
    /// The picture tile holding `name` (-1: none or not copied yet); marks it used this frame.
    int PictureTile(const std::string& name);
    // Transmission (MeshRenderer::transmission): the opaque frame copied, at full, half and quarter size side by side, for
    // the see-through items drawn after it (Draw; bound in lit's screenAo slot).
    std::vector<std::size_t> m_transItems;   // this frame's see-through items (indices into the drawn list)
    RenderTargetHandle m_refractTarget;
    int m_refractW = 0, m_refractH = 0;
    TextureFormat m_refractFormat = TextureFormat::RGBA8;
    bool EnsureRefractTarget(int w, int h, TextureFormat f);
    bool m_refractBound = false;   // the see-through items are drawing: the screenAo slot holds the copy
    std::uint32_t m_lightProbeBakesThisFrame = 0;
    /// The data picture's table, masks and probes up to date (frames of its own when something changed); true when lit
    /// should read the probes.
    bool UpdateLightData(const Scene& scene);
    /// The scene seen from `pos` drawn into the one-level cube `cube` (`size` per face): six pictures through Draw, each
    /// laid into its face (envlight mode 6), one device frame each. `lightProbe`: the light probes' rules (no probes, no
    /// filmic curve, no AO, colours kept as lit makes them, the sky scaled by `skyScale`); else display colours turned
    /// linear (reflection probes).
    bool CaptureCube(const Scene& scene, const Vec3& pos, int size, TextureHandle cube, bool lightProbe, float skyScale);
    // Reflection probes (ReflectionProbe, ReflectionProbes.cpp): each one's prefiltered cube, drawn again (before the frame,
    // in frames of their own: the scene seen from the probe through Draw, six times) when the probe moved, its box or
    // resolution changed or it was asked to (bakeVersion).
    struct ProbeCube {
        TextureHandle cube;
        int size = 0, bakeVersion = 0;
        Vec3 centre{0, 0, 0}, half{0, 0, 0};
        float blend = 0.0f, intensity = 1.0f;
        bool boxProjection = true, baked = false;
        std::uint64_t lastUse = 0;
    };
    std::unordered_map<const void*, ProbeCube> m_reflProbes;   // per ReflectionProbe component
    std::vector<const ProbeCube*> m_frameProbes;             // this frame's ready ones, the smallest box first
    bool m_bakingProbe = false;                              // inside a probe's Draw (no post chain, no probe update)
    std::uint32_t m_probeBakesThisFrame = 0;
    void UpdateReflectionProbes(const Scene& scene);
    bool BakeReflectionProbe(const Scene& scene, ProbeCube& pc, int size);
    /// The (up to) two probes whose boxes hold `p`, the smaller first. Returns how many.
    int ProbesAt(const Vec3& p, const ProbeCube* out[2]) const;
    bool m_envTried = false, m_envOk = false;
    PostPasses m_post;
    // ---- round 11: shadows from see-through things (shadow_tint.okayshader; LightDataTarget regions 5 and 6) ----
    /// A see-through shadow caster of the frame: its mesh for the shadow passes and its bounding sphere (radius 0: none known).
    /// `cutout` (round 12): a cut-out caster of a frame the rays may trace (black where solid, the sun's map only).
    struct TintCaster { GameObject* go; const Mesh* mesh; const MeshRenderer* mr; Vec3 centre; float radius; bool cutout; };
    std::vector<TintCaster> m_tintCasters;
    bool m_tintFrame = false;        // this frame's see-through casters go into the tint maps (not the depth atlases)
    PassProgram m_tintProg, m_tintSkinProg;
    bool m_tintTried = false, m_tintOk = false;
    bool m_tintParticles = false;
    const Scene* m_frameScene = nullptr;        // round 12: the scene and the hidden object of the Draw under way
    const GameObject* m_frameIgnore = nullptr;    // round 12: this frame's particle systems that cast shadows go into the tint maps
    // ---- round 12: cut-out materials (MeshRenderer::alphaCutoff) ----
    PassProgram m_cutShadowProg, m_cutShadowSkinProg;   // shadow_cutout.okayshader (plain, SKINNED), built on first use
    bool m_cutShadowTried = false;
    /// The CUTOUT variants of the opaque meshes' pass programs (lineardepth, motion, raytrace), built on first use for
    /// each base program; rebuilt when the base was rebuilt (its handle changed). Null: that program has none.
    struct CutVariant { std::uint32_t baseGeneration = 0; std::unique_ptr<PassProgram> prog; bool failed = false; };
    std::unordered_map<const PassProgram*, CutVariant> m_cutVariants;
    PassProgram* CutVariantOf(PassProgram& base);
    /// Bind a cut-out material's picture and level to `p` (a CUTOUT program) for its next draw.
    void BindCutout(PassProgram& p, const MeshRenderer& mr);
    void PrepareCutouts(const Scene& scene);
    /// The frame's see-through casters (m_tintCasters), when the switch is on and the tint programs were built.
    /// `cutouts` (round 12): also the cut-out casters, when the frame may be traced (TintCaster::cutout).
    void GatherTintCasters(const Scene& scene, const GameObject* ignore, bool cutouts);
    void DropTintCutouts();
    /// Whether a see-through caster lies within a local light's reach (its tile is then drawn, never traced).
    bool TintCasterInRange(const LightSample& light) const;
    /// One light view's see-through casters into the tint map in `view`: `lightVp` the light's view-projection,
    /// `tileToDevice` the tile's place in the view's clip space, `toMap` world -> the depth tile's (u, v, depth),
    /// `atlas` the tile's rectangle in the depth atlas `depth`, `halfTexel` half a depth texel of the tile. Returns its draws.
    std::uint32_t DrawShadowTint(std::uint16_t view, const Mat4& lightVp, const Mat4& tileToDevice, const Mat4& toMap,
                                 const float atlas[4], float halfTexel, TextureHandle depth, const LightSample* range);
    ParticleFramePass m_particles;
    PassProgram m_depthProg;
    PassProgram m_contactProg;
    bool m_contactTried = false, m_contactOk = false;
    bool m_skyTried = false, m_postTried = false, m_particlesTried = false, m_depthTried = false;
    bool m_skyOk = false, m_postOk = false, m_particlesOk = false, m_depthOk = false;
    bool m_drawParticles = false;
    // ---- ray tracing (RayTracing() above; SceneRenderer.cpp's "Ray tracing" block) ----
    /// Build the ray-traced programs (Init). False: none (the shadow maps), with the reason logged.
    bool RayTracingInit();
    void RayTracingOff();
    /// The frame's ray-traced scene: gather, build what changed, upload. False when this frame takes the shadow maps.
    bool RayTracingPrepare(const Scene& scene, const GameObject* ignore, int w, int h);
    /// The traced passes (views 1 and 2, where the sun's cascades would be) and their smoothing into the results buffer
    /// (view 3): `sun` null for none; `sunShadows` the rays give the sun's shadow.
    /// `vp`: the colour pass's view-projection (with the TAA jitter), so the traced pixels are the lit ones.
    void RayTracingDraw(const Mat4& vp, const Vec3& eye, int w, int h, const LightSample* sun, bool sunShadows,
                        const Vec3& ambient, const Vec3& ambSky, const Vec3& ambGround);
    /// Draw the visible opaque items (not wireframe, not see-through) for which `pick` says yes into `view` with `prog`
    /// (`skinProg` for meshes skinned on the GPU), after `set` gave the item's uniforms. DrawLinearDepth's loop.
    /// `instProg` (optional): copies of one static mesh go in one instanced draw (their matrices as per-instance data).
    /// `seeThrough`: the see-through items instead of the opaque ones.
    /// `draws`, `instancedDraws`: the counters it adds to (null: Stats::rtDraws, rtInstancedDraws); `byShininess`: copies
    /// with another shininess are another group (the reflection pass's roughness is per draw; the distances need no such split).
    /// `groupKey` (optional): fills the values `set` gives an item besides its matrix; copies share a draw only when
    /// theirs are equal, and an item it returns false for draws alone (the motion passes).
    using PassKey = std::array<float, 8>;
    /// Per visible item of this frame (visibility::Current().items, by place), worked out once: kItemDecal (a Decal's cut
    /// mesh), kItemDeformed (a Character or SkinnedMesh on it). The passes that walk the items (DrawOpaqueItems for the
    /// colour, distance, motion and traced passes, DrawDeformedMotion) read these instead of asking every object for its
    /// components again in each pass (editor speed, 2026-12-11).
    enum : std::uint8_t { kItemDecal = 1, kItemDeformed = 2 };
    const std::vector<std::uint8_t>& ItemFacts();
    std::vector<std::uint8_t> m_itemFacts;
    const void* m_itemFactsOf = nullptr;
    std::size_t m_itemFactsCount = 0;
    std::uint64_t m_itemFactsFrame = ~std::uint64_t{0};
    void DrawOpaqueItems(std::uint16_t view, PassProgram& prog, PassProgram& skinProg,
                         const std::function<bool(const visibility::Item&)>& pick,
                         const std::function<void(PassProgram&, const visibility::Item&)>& set,
                         PassProgram* instProg = nullptr, bool seeThrough = false, std::uint32_t* draws = nullptr,
                         std::uint32_t* instancedDraws = nullptr, bool byShininess = true,
                         const std::function<bool(const visibility::Item&, PassKey&)>* groupKey = nullptr);
    /// The reflection atlas's tile of a base-colour picture (u, v, width, height; width 0: none), made on first use.
    void RayAtlasTile(const std::string& name, float tile[4]);
    /// Pick the spot / point lights whose shadows are traced this frame (from the shadow plan's lights with tiles).
    void RayTracingPickLocal(const ShadowPlan& plan, const std::vector<LightSample>& lights);
    std::unique_ptr<RayScene> m_rt;
    bool m_rtOn = false;                       // the programs were built
    bool m_rtFrame = false;                    // this frame traces
    PassProgram m_rtShadowProg, m_rtReflectProg, m_rtShadowSkin, m_rtReflectSkin;
    PassProgram m_rtShadowInst, m_rtReflectInst;                  // INSTANCED
    PassProgram m_rtLocalProg, m_rtLocalSkin, m_rtLocalInst;      // MODE 3: local lights' shadow rays
    ProgramHandle m_rtResolve;
    int m_rtResolveStage[8] = {0, 1, 2, 3, 4, 5, 6, 7};   // rtShadow, rtReflect, rtLocal, rtClear, rtOut, histIn, histOut, rtWater
    // The frame's values of every trace draw (RayTracingDraw fills them; RayTraceUniforms sets them for one item).
    struct RtDrawFrame {
        Mat4 clipVp;
        Vec3 eye{0, 0, 0};
        float scene[4] = {}, sun[4] = {}, sunColor[4] = {}, ambient[4] = {}, lights[4] = {};
        float localPos[16] = {}, localSize[16] = {}, giInfo[4] = {}, giGrid[4] = {};
        bool lightsBuf = false;
        ComputeBufferHandle out;
        RenderTargetHandle ssrMask;
    } m_rtDraw;
    void RayTraceUniforms(PassProgram& p, const visibility::Item& it, bool water);
    /// The water's mirror rays (round 7): MODE 1 WATER for this frame's water items, along lit WATER 2's normals.
    void RayTracingWater(const std::vector<visibility::Item>& items, int w, int h);
    PassProgram m_rtWaterProg;                 // raytrace MODE 1 WATER
    RenderTargetHandle m_rtWaterRt, m_rtWaterNrmRt;   // the water's mirror rays and its normals (RGBA16F, the frame's size)
    int m_rtWaterW = 0, m_rtWaterH = 0;
    bool m_rtWaterFrame = false;               // this traced frame has water in view: its reflections are traced
    // The temporal denoise's history (rtresolve.okayshader): one packed record a pixel, two buffers swapped every frame.
    ComputeBufferHandle m_rtHist[2];
    int m_rtHistLocals = 0;                    // the traced local lights the history was packed for
    std::uint32_t m_rtHistCap = 0;
    int m_rtHistCur = 0;
    bool m_rtHistValid = false;
    Mat4 m_rtPrevVp;                           // last traced frame's view-projection (with its jitter), OpenGL clip space
    Vec3 m_rtPrevEye;
    std::uint64_t m_rtSsrMaskFrame = 0;        // the frame that drew the SSR hit mask the reflection pass may read
    TextureHandle m_rtBlack;                   // a 1 x 1 picture of 0 (no SSR mask)
    const Scene* m_rtLastScene = nullptr;      // the scene the history and the probes belong to
    std::uint64_t m_rtLastSceneKey = 0;
    RenderTargetHandle m_rtLocalRt, m_rtClearRt;
    TextureHandle m_rtAtlas;                   // base-colour pictures, 64 x 64 tiles in 1024 x 1024 (reflected hits)
    std::vector<std::uint8_t> m_rtAtlasPixels;
    struct RtTile { int k = -1; std::uint64_t serial = 0; };   // the tile (-1: could not be made), the picture's serial in it
    std::unordered_map<std::string, RtTile> m_rtTiles;   // picture name -> tile
    bool m_rtAtlasDirty = false;
    int m_rtLocal[4] = {-1, -1, -1, -1};       // the traced local lights (light indices) this frame
    float m_rtLocalU[4] = {-1, -1, -1, -1};    // lit's u_rtLocal
    std::vector<Vec3> m_rtSkinPos, m_rtSkinNrm;   // a GPU-skinned mesh skinned on the CPU for the rays (no rtskin)
    // GPU skinning for the rays (rtskin.okayshader): MODE 0 skins the triangles, MODE 1 refits one tree depth.
    /// The frame's GPU-skinned meshes skinned into m_rtScene (view 0's compute, before every trace pass).
    void RayTracingSkin();
    ProgramHandle m_rtSkinProg[2];
    int m_rtSkinStage[2][6] = {{0, 1, 2, 3, 4, 5}, {0, 1, 2, 3, 4, 5}};   // skin, rtScene, corners, cornersIn, boxesIn, boxesOut
    struct RtSkinJob { const void* owner; const SkinnedMesh* skin; };
    std::vector<RtSkinJob> m_rtSkinJobs;       // this frame's AddSkinnedGpu calls
    ComputeBufferHandle m_rtSkinBuf, m_rtSkinCorners, m_rtSkinBoxes[2];
    std::uint32_t m_rtSkinCap = 0, m_rtSkinCornersCap = 0, m_rtSkinBoxesCap = 0;
    std::uint32_t m_rtSkinStatic = 0;          // records of the meshes' fixed tables (the palettes follow)
    std::uint64_t m_rtSkinKey = 0;             // which meshes those tables are for
    std::uint64_t m_rtSkinUploadedKey = 0;     // ... and the tables on the device
    std::vector<float> m_rtSkinData;
    std::vector<std::uint32_t> m_rtSkinBase;   // per job: its tables' first record (vertices, corners, node table, levels)
    ComputeBufferHandle m_rtScene, m_rtOut;    // the hierarchy; the results (when the light clusters do not hold them)
    std::uint32_t m_rtSceneCap = 0, m_rtOutCap = 0, m_clusterListsCap = 0;
    RenderTargetHandle m_rtShadowRt, m_rtReflectRt;
    int m_rtW = 0, m_rtH = 0;
    float m_rtU[4] = {0, 0, 0, 0};             // lit's u_rt this frame
    // Ray-traced global illumination (the probes' rays in view kGIRayView, their update in kGIUpdateView)
    bool RayTracingGIInit();
    /// The probe grid this frame (the scene's, or one placed over the ray scene) and its records. False: no GI this frame.
    bool RayTracingGIPrepare(const Scene& scene);
    void RayTracingGIDraw(ComputeBufferHandle probes, std::uint32_t base, const Vec3& toSun, const float sunColor[4],
                          const Vec3& ambSky, const Vec3& ambGround, bool lightsBuf);
    bool m_giOn = false, m_giFrame = false;
    PassProgram m_giRayProg;                   // raytrace.okayshader MODE 4
    ProgramHandle m_giUpdate;                  // ddgi.okayshader
    int m_giStage[2] = {0, 1};                 // probeRays, probes
    RenderTargetHandle m_giRaysRt;
    int m_giRows = 0;
    VertexBufferHandle m_giQuad;
    float m_giOrigin[4] = {0, 0, 0, 1};        // probe (0, 0, 0), spacing
    int m_giN[3] = {0, 0, 0};
    std::uint32_t m_giRecords = 0, m_giNext = 0;
    bool m_giReset = true;
    std::uint64_t m_giTurn = 0;
    float m_giLitU[4] = {0, 0, 0, 0};          // lit's u_ddgi
    std::uint32_t m_giBaseRec = 0;             // the probes' first record this frame (the fog reads them too)
    // ---- end of the ray tracing block ----
    std::vector<float> m_scratch;
    std::uint64_t m_frame = 0;
    std::uint64_t m_sequenceStart = 0;   // m_frame at the last RestartHistory
    /// The frame's number in the frame-by-frame sequences (the jitter cycle, the noise's turns): frames since the
    /// renderer started or since RestartHistory. m_frame itself only ages the caches.
    std::uint64_t SequenceFrame() const { return m_frame - m_sequenceStart; }
    Stats m_stats;
};

} // namespace okr
} // namespace okay
