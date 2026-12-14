#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/DisplayModes.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace okay {
namespace {

WindowMode g_mode = WindowMode::Windowed;
bool g_vsync = true;
bool g_vsyncRunOnly = false;   // SetVSyncForThisRun is in force: Save writes g_vsyncSaved, not g_vsync
bool g_vsyncSaved = true;
int  g_quality = 2;
bool g_qualityChosen = false;
bool g_qualityRunOnly = false;   // SetQualityForThisRun is in force: Save writes the saved level below, not g_quality
int  g_qualitySaved = 2;
bool g_qualitySavedChosen = false;
bool g_qualityAuto = false;       // the level in force was set by the automatic pick (saved as video.quality.auto=1)
bool g_qualitySavedAuto = false;  // the same for the saved level while a run-only level is in force
bool g_autoQualityEnabled = false;   // the game allows the automatic pick (Build Settings; hwstartup::Begin sets it)
int  g_detectedQuality = -1;     // the automatic pick for this PC (okay::hw::PickProfile), -1 = not given
DisplayResolution g_resolution;       // 0 x 0 = none chosen
DisplayResolution g_desktop;          // 0 x 0 = unknown
std::vector<DisplayResolution> g_custom;   // the host's mode list (empty = use the standard one)
std::vector<DisplayMonitor> g_monitors;
int  g_monitorIndex = -1;
std::string g_monitorName;
int  g_refresh = 0;
bool g_pending = false;                   // a confirm was saved and not finished
DisplaySaved g_prev;                      // the choice to restore (its main fields)
DisplayTrial g_trial;
const std::vector<DisplayMode> kNoModes;
int  g_generation = 0;

// The standard list a settings screen offers when the host gives none (4:3, 16:10, 16:9 and ultrawide).
const DisplayResolution kStandard[] = {
    {800, 600}, {1024, 768}, {1280, 720}, {1280, 800}, {1366, 768}, {1440, 900}, {1600, 900}, {1680, 1050},
    {1920, 1080}, {1920, 1200}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160},
};

// The quality table. Medium is the shipped look of the older renderers (2048 texel cascades, 80 units, 3 cascades,
// softness 2.5); Low drops shadows and the expensive passes; High adds per-pixel lighting, bloom and ambient occlusion
// with larger, longer shadows; Ultra reaches the shadows further and gives the textures more memory.
// OkayRenderer's switches (RendererSwitch order): anti-aliasing, reflections, light in the fog, ambient occlusion, many
// lights, GPU culling, shadow quality, texture memory, ray tracing, ray-traced occlusion, ray-traced GI, atmosphere,
// clouds, ray-traced reflections, the denoiser, decals, cloud shadows; then the camera effects (automatic exposure, bloom,
// colour grading, depth of field, motion blur, film grain: each allows what the scene asks for), render scale (0 = 100 %),
// sharpening and dynamic resolution. Ray tracing (and the parts that need it) only at Ultra: see
// docs/engine/display_settings.md for its measured cost. Exposure, bloom, the look-up table and grain at every level (grain
// stays off unless the scene sets it); depth of field and motion blur from Medium; Low draws at 67 % with sharpening,
// Medium at 85 %; dynamic resolution only when the player turns it on. Low smooths edges over time (TAA): TAA is what
// brings its 67 % picture back to full size (with the quick edge smoothing the render scale would do nothing).
// Shadows: soft shadows (widening with the gap to the caster) from Medium, contact shadows from High (they need the detailed
// corner shading, which starts there), the shadow cache at every level (the same picture, less drawing).
// The water: the FFT ocean and the caustics from High (Gerstner waves per pixel below), its screen-space reflections from
// Medium, refraction, foam and the underwater view at every level. The lens flare (round 9) at every level. The particles'
// light and soft edges (round 10) at every level.
// Detail of far objects (LOD): Low at Low up to Ultra at Ultra (LodBiasOf: each level kept 0.5 / 0.75 / 1 / 2 times as far).
// Smooth detail changes (the LOD cross-fade) at every level: it draws an object twice only for the few frames its level
// changes. Mesh memory as the texture memory: 256 MB at Low, 512 MB at Medium and High, 1 GB at Ultra.
const QualityPreset kPresets[DisplaySettings::kQualityLevels] = {
    {"Low",    false, false, false, false, false, 1024,  40.0f, 1, 1.0f, {3, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 0, 1, 2, 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 0, 0, 1, 0}},
    {"Medium", true,  false, false, false, true,  2048,  80.0f, 3, 2.5f, {3, 0, 0, 1, 1, 1, 2, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1}},
    {"High",   true,  true,  true,  true,  true,  4096, 120.0f, 4, 3.0f, {3, 1, 1, 2, 1, 1, 3, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1}},
    {"Ultra",  true,  true,  true,  true,  true,  4096, 200.0f, 4, 3.0f, {3, 1, 1, 2, 1, 1, 4, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 1, 2}},
};

// OkayRenderer's switches: their keys, labels (what they do, in plain words) and the accurate names for the tooltips.
const char* const kAaChoices[] = {"Off", "Quick", "Multisample", "Over time"};
const char* const kAoChoices[] = {"Off", "Simple", "Detailed"};
const char* const kShadowChoices[] = {"Off", "Low", "Medium", "High", "Ultra"};
const char* const kTextureChoices[] = {"256 MB", "512 MB", "1 GB", "2 GB"};
const char* const kScaleChoices[] = {"100 %", "85 %", "67 %", "50 %"};
const char* const kDynamicChoices[] = {"Off", "30 fps", "60 fps", "120 fps"};
const char* const kDetailChoices[] = {"Low", "Medium", "High", "Ultra"};
const RendererSwitchInfo kSwitches[kRendererSwitches] = {
    {"aa", 4, "Smooth edges",
     "Anti-aliasing. Quick: edge smoothing on the finished picture (FXAA-style). Multisample: MSAA, 4 samples a pixel. "
     "Over time: temporal anti-aliasing (TAA), the smoothest, with a little blur when things move fast.",
     kAaChoices, "OKAY_ANTIALIAS"},
    {"reflections", 2, "Reflections on shiny surfaces",
     "Screen-space reflections (SSR): shiny surfaces reflect what is on the screen.", nullptr, "OKAY_SSR"},
    {"volumetric_fog", 2, "Light beams in fog",
     "Volumetric fog: the fog lit by the sun and the lamps, with their shadows (a froxel grid; needs compute shaders).",
     nullptr, "OKAY_VOLUMETRIC_FOG"},
    {"ao", 3, "Shading in corners",
     "Ambient occlusion. Simple: screen-space ambient occlusion from depth only (SSAO). Detailed: horizon-based ambient "
     "occlusion with normals (GTAO).", kAoChoices, "OKAY_AO"},
    {"many_lights", 2, "Many lights at once",
     "Clustered lighting: up to 1,024 lights in a frame (32 per screen cluster), sorted on the GPU (needs compute "
     "shaders). Off: the 16 lights that matter most to the view.", nullptr, "OKAY_RENDERER_CLUSTERS"},
    {"gpu_culling", 2, "Faster shadows with many objects",
     "GPU shadow caster culling: the graphics card skips objects whose shadows cannot be seen (compute shaders and "
     "indirect draws).", nullptr, "OKAY_GPU_CULLING"},
    {"shadows", 5, "Shadow quality",
     "The sun's shadow maps: their size, how far they reach and how many cascades. Off draws no shadows.", kShadowChoices,
     "OKAY_SHADOW_QUALITY"},
    {"texture_memory", 4, "Texture memory",
     "Texture streaming budget: the graphics memory pictures may use before their finest levels are left out.",
     kTextureChoices, nullptr},
    {"ray_tracing", 2, "Ray-traced shadows",
     "Ray tracing: the sun's and up to four lamps' shadows traced on the graphics card (soft, exact) instead of shadow "
     "maps; needs compute shaders. The ray-traced parts below need it on.", nullptr, "OKAY_RAYTRACING"},
    {"rt_occlusion", 2, "Ray-traced corner shading",
     "Ray-traced ambient occlusion (rays a metre long), with ray-traced shadows on.", nullptr, nullptr},
    {"rt_gi", 2, "Light bouncing off walls",
     "Ray-traced global illumination: a grid of light probes lit by rays every frame (DDGI-style, with a visibility test so "
     "light does not leak through walls), with ray-traced shadows on.", nullptr, "OKAY_RAYTRACED_GI"},
    {"atmosphere", 2, "Realistic sky",
     "Physically based atmosphere: the sky's colour from light scattering in the air, from precomputed tables (LUTs), with "
     "aerial perspective. Off: the simple gradient sky.", nullptr, "OKAY_ATMOSPHERE"},
    {"clouds", 2, "Volumetric clouds",
     "Clouds drawn as a lit volume (ray marched) instead of a flat layer.", nullptr, "OKAY_CLOUDS"},
    {"rt_reflections", 2, "Ray-traced reflections",
     "Ray-traced mirror reflections of smooth, shiny surfaces (beyond what is on the screen), with ray-traced shadows on.",
     nullptr, nullptr},
    {"rt_denoise", 2, "Steady ray-traced lighting",
     "The temporal denoiser: the traced shadows, occlusion and reflections keep part of the last frames, so they do not "
     "flicker. Off: this frame's rays only (noisier).", nullptr, nullptr},
    {"decals", 2, "Decals",
     "Projected decals (marks, stains, signs on surfaces).", nullptr, nullptr},
    {"cloud_shadows", 2, "Cloud shadows",
     "The volumetric clouds' shadows on the ground and in the fog, with volumetric clouds on.", nullptr, nullptr},
    {"auto_exposure", 2, "Automatic brightness",
     "Automatic exposure: the picture's brightness measured every frame (a luminance histogram) and adjusted over time, "
     "as an eye adapts. Used where the scene turns it on; needs compute shaders.", nullptr, "OKAY_AUTO_EXPOSURE"},
    {"bloom", 2, "Glow around bright light",
     "Physically based bloom: bright light spreads into its surroundings without adding light. Used where the scene has "
     "bloom. Off: the older, simpler glow.", nullptr, "OKAY_PHYSICAL_BLOOM"},
    {"colour_grading", 2, "Colour grading",
     "Colour grading through the scene's 3D look-up table (LUT: a .cube file or a strip picture), where the scene sets one.",
     nullptr, "OKAY_LUT"},
    {"depth_of_field", 2, "Camera lens blur",
     "Depth of field from the camera's lens (f-stop, focal length) with round bokeh highlights, where the scene turns "
     "depth of field on. Off: the older, simpler blur by focus range.", nullptr, "OKAY_BOKEH"},
    {"motion_blur", 2, "Motion blur",
     "Per-object motion blur along each object's motion, as a camera's open shutter. Used where the scene turns it on.",
     nullptr, "OKAY_MOTION_BLUR"},
    {"film_grain", 2, "Film grain",
     "Fine moving noise like film's grain, where the scene sets it (an artistic choice; off in a new scene).", nullptr,
     "OKAY_FILM_GRAIN"},
    {"render_scale", 4, "Render scale",
     "The share of the screen's width and height the 3D picture is drawn at; temporal anti-aliasing brings it back to "
     "full size (TAA upscaling). Lower is faster and softer. Only with Smooth edges: Over time; otherwise full size.",
     kScaleChoices, "OKAY_RENDER_SCALE"},
    {"sharpening", 2, "Sharpening",
     "Adaptive sharpening after the picture is brought back to full size: an unsharp mask, weaker where there is already "
     "contrast. Only below a 100 % render scale.", nullptr, "OKAY_SHARPEN"},
    {"dynamic_resolution", 4, "Hold the frame rate",
     "Dynamic resolution: the render scale follows the frame time, between 50 % and 100 %, to keep this frame rate. "
     "Replaces the Render scale while on. Only with Smooth edges: Over time.", kDynamicChoices, "OKAY_DYNAMIC_RESOLUTION"},
    {"soft_shadows", 2, "Shadows soften with distance",
     "Percentage-closer soft shadows (PCSS): a blocker search in the shadow map finds how far the caster is, and the edge "
     "widens with that gap and the light's size (the sun's disc, a lamp's radius, both from its Soft Edges). Off: the same "
     "soft edge everywhere.", nullptr, "OKAY_SOFT_SHADOWS"},
    {"contact_shadows", 2, "Small contact shadows",
     "Screen-space contact shadows: a short ray toward the sun through the depth picture darkens small gaps and contacts "
     "the shadow map is too coarse for. Works with Shading in corners: Detailed (it rides on that pass).", nullptr,
     "OKAY_CONTACT_SHADOWS"},
    {"shadow_cache", 2, "Reuse still shadows",
     "Shadow caching: a sun cascade or a lamp's shadow face is drawn again only when something in it moved or the cascade "
     "itself moved; otherwise last frame's shadow map is kept. The picture is the same either way.", nullptr,
     "OKAY_SHADOW_CACHE"},
    {"ocean_waves", 2, "Ocean waves on the graphics card",
     "How the short waves of an ocean from a wind spectrum are drawn. On: thousands of waves summed by a fast "
     "Fourier transform (FFT) on the graphics card every frame (needs compute shaders). Off: its eight strongest "
     "short waves added per pixel (Gerstner waves). The big swell and floating things are the same either way.",
     nullptr, "OKAY_OCEAN_FFT"},
    {"water_refraction", 2, "Water bends what is under it",
     "Refraction: the picture under the water is bent by its waves (Snell's law). Off: seen straight through. The light "
     "fading with depth (Beer-Lambert absorption) stays either way.", nullptr, "OKAY_WATER_REFRACTION"},
    {"water_reflections", 2, "Reflections on water",
     "Screen-space reflections on the water: it mirrors what is on the screen, then the sky or a reflection probe. Off: the "
     "sky or the probe only.", nullptr, "OKAY_WATER_SSR"},
    {"water_foam", 2, "Foam on waves and shores",
     "White foam where waves bunch up and break (where the surface's Jacobian drops) and where the water is shallow at "
     "the shore.", nullptr, "OKAY_WATER_FOAM"},
    {"caustics", 2, "Light patterns under water",
     "Caustics: the moving net of bright sunlight on the bottom under waves, worked out from the waves' normals.",
     nullptr, "OKAY_CAUSTICS"},
    {"underwater", 2, "Underwater view",
     "Under the surface: the light fades with distance through the water and takes its colour, with a clean line where "
     "the camera crosses the surface. Used where the water turns its underwater look on.", nullptr, "OKAY_UNDERWATER"},
    {"lens_flare", 2, "Lens flare",
     "Lens flare: faint coloured copies and a ring of the brightest light, reflected inside the camera's lens, and a star of "
     "rays around the sun while it is in view and not hidden. Used where the scene keeps it on (on in a new scene).",
     nullptr, "OKAY_LENS_FLARE"},
    {"particle_lighting", 2, "Light and shadow on particles",
     "Lit particles: smoke, dust, rain and snow take the colour and brightness of the sun, the lamps near them and the "
     "ambient light, and go dark in the sun's shadow. Used by the particle effects that ask for it (Lit by Lights); "
     "fire and sparks shine by themselves either way.", nullptr, "OKAY_PARTICLE_LIGHTING"},
    {"soft_particles", 2, "Soft particle edges",
     "Soft particles: a particle fades out where it meets the ground or an object (its distance behind it is read from "
     "the depth picture) instead of being cut off along a hard line. Used by the particle effects that set a Soft Edge.",
     nullptr, "OKAY_SOFT_PARTICLES"},
    {"seethrough_shadows", 2, "Shadows from see-through objects",
     "Tinted shadows: a see-through object lets part of the light through, so its shadow is lighter, and coloured glass "
     "colours the light that passes it (a second shadow picture holds what each such object lets through). Off: a "
     "see-through object casts no shadow and glass casts a solid black one.", nullptr, "OKAY_SEETHROUGH_SHADOWS"},
    {"relief", 2, "Depth in flat surfaces",
     "Parallax occlusion mapping: a surface with a Height Picture (bricks, cobbles, bark) shows real depth as the camera "
     "moves, with the high parts hiding and shading the low parts, though the mesh stays flat. Off: such a surface is "
     "drawn flat.", nullptr, "OKAY_RELIEF"},
    {"particle_shadows", 2, "Shadows from particles",
     "Particle shadows: smoke, dust and other see-through particles block part of the sun's and the lamps' light, so they "
     "cast a soft, partial shadow on the ground and objects (each puff is drawn into the shadow picture of see-through "
     "objects, facing the light). Used by the particle effects that keep Cast Shadows on; glowing ones (added light) cast "
     "none. Off: particles cast no shadow.", nullptr, "OKAY_PARTICLE_SHADOWS"},
    {"terrain_layers", 2, "Sharp painted ground",
     "Terrain layers per pixel: the ground layers painted on a terrain (grass, sand, rock) are mixed for every pixel from "
     "their own pictures and the painted weights, so they stay sharp up close, and with Height Blend the stones of one "
     "layer stand out of the other where they meet. Off: the layers are baked into one ground picture of the terrain's "
     "Detail size, which blurs up close.", nullptr, "OKAY_TERRAIN_LAYERS"},
    {"subsurface_blur", 2, "Soft light in skin",
     "Screen-space subsurface scattering: in materials with Subsurface (skin, wax, marble, leaves) the light that soaks in "
     "comes out a little further on, so shadow edges and fine bumps soften and glow red in skin, by the material's Light "
     "Spread. The highlights stay sharp. From Medium. Off: only the softer lighting the material already has.", nullptr,
     "OKAY_SUBSURFACE_BLUR"},
    {"screen_gi", 2, "Bounced light on screen",
     "Screen-space global illumination: light that falls on a surface bounces on to the surfaces near it, so a sunlit red "
     "wall tints the floor beside it, found from what is on the screen (rays through the picture's depths), without ray "
     "tracing. What is off screen or hidden sends no bounce. From High; with ray-traced bounced light on, that is used "
     "instead.", nullptr, "OKAY_SCREEN_GI"},
    {"blended_transparency", 2, "See-through in any order",
     "Weighted blended order-independent transparency: overlapping see-through surfaces (glass panes, leaves, ghostly "
     "objects) are mixed by how see-through and how near each is, so the result does not flicker or swap as the camera "
     "moves and the order they are drawn in no longer matters. Off: they are sorted back to front by their centres, which "
     "can show the wrong one in front where they cross.", nullptr, "OKAY_BLENDED_TRANSPARENCY"},
    {"terrain_cliffs", 2, "Pictures on cliffs",
     "Triplanar mapping on steep slopes: on a terrain's cliffs the painted layers' pictures are also laid along the "
     "world's two upright axes and mixed by the slope, so rock on a cliff keeps its size instead of stretching down it. "
     "Costs two more picture reads per layer on steep ground only. Needs Sharp painted ground. From Medium. Off: the "
     "pictures follow the terrain's flat map and stretch on cliffs.", nullptr, "OKAY_TERRAIN_CLIFFS"},
    {"object_detail", 4, "Detail of far objects",
     "Level of detail (LOD): how far away objects that have simpler versions of their mesh switch to them. Low switches "
     "at half the distance, Medium at three quarters, High at the distances the objects were set up with, Ultra at twice "
     "those. Shadows draw one version simpler than the view.", kDetailChoices, nullptr},
    {"lod_cross_fade", 2, "Smooth detail changes",
     "LOD cross-fade: when an object switches to a simpler or a more detailed version of its mesh, the two are mixed "
     "over a few frames with a fine dot pattern (a dithered cross-fade) instead of popping. Off: the switch happens in "
     "one frame.", nullptr, "OKAY_LOD_CROSS_FADE"},
    {"mesh_memory", 4, "Mesh memory",
     "Mesh streaming budget: the graphics memory the objects' meshes may use before the ones not drawn for the longest "
     "are dropped (they load again when they are seen).", kTextureChoices, nullptr},
};

// The settings lists (the editor's Graphics features window, the game's Settings screen): every switch once, by group,
// with the switch it works with. Shading in corners must be "Detailed" (2) for the contact shadows (they ride on its
// horizon pass); Smooth edges must be "Over time" (3) for the render scale's rows (TAA brings the picture to full size);
// the shadows of see-through objects and of particles are a second picture beside the shadow maps, so they need Shadows
// on; the pictures on cliffs are the painted ground's layers, so they need Sharp painted ground. No group has more rows
// than the Settings screen has places (SettingsScreen::kGraphicsSlots, 6): that is why the fog stands with the particles,
// the colour grading with the grain, "Many lights at once" with the speed switches (it lets more lamps light a frame
// without slowing it) and the surfaces' own looks (depth, painted ground, skin, see-through order) in a group of theirs.
const char* const kGroupNames[kRendererSwitchGroups] = {
    "Edges and surfaces", "Light and shadow", "Speed and memory", "Ray tracing", "Sky", "Camera", "Film look",
    "Fog and particles", "Resolution", "Water", "Surfaces",
};
using RS = RendererSwitch;
const RendererSwitchRow kRows[kRendererSwitches] = {
    {RS::AntiAliasing, 0, RS::Count, -1}, {RS::Reflections, 0, RS::Count, -1}, {RS::AmbientOcclusion, 0, RS::Count, -1},
    {RS::Decals, 0, RS::Count, -1},
    {RS::ShadowQuality, 1, RS::Count, -1}, {RS::SoftShadows, 1, RS::ShadowQuality, -1},
    {RS::ContactShadows, 1, RS::AmbientOcclusion, 2}, {RS::ShadowCache, 1, RS::ShadowQuality, -1},
    {RS::SeeThroughShadows, 1, RS::ShadowQuality, -1}, {RS::ScreenGi, 1, RS::Count, -1},
    {RS::GpuCulling, 2, RS::Count, -1}, {RS::ManyLights, 2, RS::Count, -1}, {RS::TextureMemory, 2, RS::Count, -1},
    {RS::MeshMemory, 2, RS::Count, -1}, {RS::ObjectDetail, 2, RS::Count, -1}, {RS::LodCrossFade, 2, RS::Count, -1},
    {RS::RayTracing, 3, RS::Count, -1}, {RS::RayTracedOcclusion, 3, RS::RayTracing, -1},
    {RS::RayTracedReflections, 3, RS::RayTracing, -1}, {RS::RayTracedGi, 3, RS::RayTracing, -1},
    {RS::RayTracedDenoise, 3, RS::RayTracing, -1},
    {RS::Atmosphere, 4, RS::Count, -1}, {RS::Clouds, 4, RS::Count, -1}, {RS::CloudShadows, 4, RS::Clouds, -1},
    {RS::AutoExposure, 5, RS::Count, -1}, {RS::Bloom, 5, RS::Count, -1}, {RS::DepthOfField, 5, RS::Count, -1},
    {RS::MotionBlur, 5, RS::Count, -1}, {RS::LensFlare, 5, RS::Count, -1},
    {RS::ColourGrading, 6, RS::Count, -1}, {RS::FilmGrain, 6, RS::Count, -1},
    {RS::VolumetricFog, 7, RS::Count, -1}, {RS::ParticleLighting, 7, RS::Count, -1}, {RS::SoftParticles, 7, RS::Count, -1},
    {RS::ParticleShadows, 7, RS::ShadowQuality, -1},
    {RS::RenderScale, 8, RS::AntiAliasing, 3}, {RS::Sharpening, 8, RS::AntiAliasing, 3},
    {RS::DynamicResolution, 8, RS::AntiAliasing, 3},
    {RS::OceanWaves, 9, RS::Count, -1}, {RS::WaterRefraction, 9, RS::Count, -1}, {RS::WaterReflections, 9, RS::Count, -1},
    {RS::WaterFoam, 9, RS::Count, -1}, {RS::Caustics, 9, RS::Count, -1}, {RS::Underwater, 9, RS::Count, -1},
    {RS::Relief, 10, RS::Count, -1}, {RS::TerrainLayers, 10, RS::Count, -1}, {RS::TerrainCliffs, 10, RS::TerrainLayers, -1},
    {RS::SubsurfaceBlur, 10, RS::Count, -1}, {RS::BlendedTransparency, 10, RS::Count, -1},
};

int  g_switch[kRendererSwitches] = {};
bool g_switchChosen[kRendererSwitches] = {};
bool g_switchSupported[kRendererSwitches] = {};
std::string g_switchReason[kRendererSwitches];
bool g_switchInit = false;

void InitSwitches() {
    if (g_switchInit) return;
    g_switchInit = true;
    for (int i = 0; i < kRendererSwitches; ++i) {
        g_switchSupported[i] = true;   // until the renderer reports what the device can run
        g_switchReason[i].clear();
    }
}

int ClampSwitch(int i, int v) { return std::clamp(v, 0, kSwitches[i].values - 1); }

// The renderer as it ships, while nobody chose a level: every feature on (rule 17), the shadows and textures at High,
// each camera effect as the scene sets it, full render scale, no dynamic resolution.
const int kShipped[kRendererSwitches] = {3, 1, 1, 2, 1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1};

// Shadow quality levels: off, then texels per cascade, reach, cascades and softness.
struct ShadowLevel { int resolution; float distance; int cascades; float softness; };
const ShadowLevel kShadowLevels[5] = {
    {1024, 40.0f, 1, 1.0f}, {1024, 40.0f, 1, 1.0f}, {2048, 80.0f, 3, 2.5f}, {4096, 120.0f, 4, 3.0f}, {4096, 200.0f, 4, 3.0f},
};

int ClampQuality(int q) { return std::clamp(q, 0, DisplaySettings::kQualityLevels - 1); }

void SaveSwitches() {
    for (int i = 0; i < kRendererSwitches; ++i) {
        const std::string key = std::string("video.r.") + kSwitches[i].key;
        if (g_switchChosen[i]) Prefs::SetInt(key, g_switch[i]);
        else Prefs::Delete(key);
    }
}

bool BySize(const DisplayResolution& a, const DisplayResolution& b) {
    const long long aa = (long long)a.width * a.height, bb = (long long)b.width * b.height;
    if (aa != bb) return aa < bb;
    return a.width < b.width;
}

void Sanitize(std::vector<DisplayResolution>& list) {
    list.erase(std::remove_if(list.begin(), list.end(), [](const DisplayResolution& r) {
        return r.width < DisplaySettings::kMinWidth || r.height < DisplaySettings::kMinHeight ||
               r.width > DisplaySettings::kMaxWidth || r.height > DisplaySettings::kMaxHeight;
    }), list.end());
    std::sort(list.begin(), list.end(), BySize);
    list.erase(std::unique(list.begin(), list.end()), list.end());
}

std::string Lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// The list Resolutions() hands out; rebuilt when its inputs change.
std::vector<DisplayResolution>& ListCache() { static std::vector<DisplayResolution> v; return v; }
bool g_listDirty = true;

void Rebuild() {
    std::vector<DisplayResolution> list;
    if (!g_custom.empty()) {
        list = g_custom;
    } else {
        for (const DisplayResolution& r : kStandard)
            if (!g_desktop.Valid() || (r.width <= g_desktop.width && r.height <= g_desktop.height)) list.push_back(r);
        if (g_desktop.Valid()) list.push_back(g_desktop);
    }
    Sanitize(list);
    ListCache() = std::move(list);
    g_listDirty = false;
}

bool ReadInt(const char* key, int& out) {
    if (!Prefs::Has(key)) return false;
    out = Prefs::GetInt(key, out);
    return true;
}

void PublishMonitorResolutions() {
    if (g_monitors.empty()) return;
    int idx = g_monitorIndex;
    if (idx < 0 || idx >= (int)g_monitors.size()) idx = 0;
    const DisplayMonitor& mon = g_monitors[(std::size_t)idx];
    g_custom = ResolutionsFromModes(mon.modes);
    g_desktop = mon.Valid() ? DisplaySettings::ClampResolution(mon.width, mon.height) : DisplayResolution{};
    g_listDirty = true;
}

const std::vector<DisplayMode>& ModesFor(int index) {
    if (index < 0) index = 0;
    if (index < 0 || index >= (int)g_monitors.size()) return kNoModes;
    return g_monitors[(std::size_t)index].modes;
}

DisplaySaved Capture() {
    DisplaySaved s;
    s.mode = DisplaySettings::ModeName(g_mode);
    s.width = g_resolution.width;
    s.height = g_resolution.height;
    s.refreshHz = g_refresh;
    s.monitorName = g_monitorName;
    s.monitorIndex = g_monitorIndex;
    s.pending = g_pending || g_trial.active;
    if (s.pending) {
        s.hasPrevious = true;
        s.prevMode = g_prev.mode;
        s.prevWidth = g_prev.width;
        s.prevHeight = g_prev.height;
        s.prevRefresh = g_prev.refreshHz;
        s.prevMonitorName = g_prev.monitorName;
        s.prevMonitorIndex = g_prev.monitorIndex;
    }
    return s;
}

void RememberCurrentAsPrevious() {
    g_prev.mode = DisplaySettings::ModeName(g_mode);
    g_prev.width = g_resolution.width;
    g_prev.height = g_resolution.height;
    g_prev.refreshHz = g_refresh;
    g_prev.monitorName = g_monitorName;
    g_prev.monitorIndex = g_monitorIndex;
    g_prev.hasPrevious = true;
}

void ApplyPick(const DisplayPick& pick) {
    g_mode = pick.mode;
    g_resolution = (pick.width > 0 && pick.height > 0) ? DisplayResolution{pick.width, pick.height} : DisplayResolution{};
    g_refresh = pick.refreshHz < 0 ? 0 : pick.refreshHz;
    g_monitorIndex = pick.monitorIndex;
    g_monitorName = pick.monitorName;
    PublishMonitorResolutions();
}

bool SamePick(const DisplayPick& pick) {
    return g_mode == pick.mode && g_resolution.width == pick.width && g_resolution.height == pick.height &&
           g_refresh == pick.refreshHz && g_monitorIndex == pick.monitorIndex && g_monitorName == pick.monitorName;
}

void ClearPendingKeys() {
    Prefs::Delete("video.pending");
    Prefs::Delete("video.prev.windowmode");
    Prefs::Delete("video.prev.width");
    Prefs::Delete("video.prev.height");
    Prefs::Delete("video.prev.refresh");
    Prefs::Delete("video.prev.monitor");
    Prefs::Delete("video.prev.monitorindex");
}
} // namespace

// ---- Window mode ------------------------------------------------------------------------
WindowMode DisplaySettings::Mode() { return g_mode; }
bool DisplaySettings::Fullscreen() { return g_mode != WindowMode::Windowed; }

void DisplaySettings::SetMode(WindowMode mode) {
    if (mode != WindowMode::Windowed && mode != WindowMode::Borderless && mode != WindowMode::Fullscreen) mode = WindowMode::Windowed;
    if (g_mode == mode) return;
    g_mode = mode;
    ++g_generation;
    Save();
}
void DisplaySettings::SetFullscreen(bool on) {
    if (!on) SetMode(WindowMode::Windowed);
    else if (g_mode == WindowMode::Windowed) SetMode(WindowMode::Borderless);
}
std::vector<WindowMode> DisplaySettings::Modes() {
    return {WindowMode::Windowed, WindowMode::Borderless, WindowMode::Fullscreen};
}
const char* DisplaySettings::ModeName(WindowMode mode) {
    switch (mode) {
        case WindowMode::Borderless: return "borderless";
        case WindowMode::Fullscreen: return "fullscreen";
        case WindowMode::Windowed: break;
    }
    return "windowed";
}
bool DisplaySettings::ParseMode(const std::string& text, WindowMode& out) {
    std::string t = Lower(text);
    t.erase(std::remove_if(t.begin(), t.end(), [](char c) { return std::isspace((unsigned char)c) != 0; }), t.end());
    if (t == "windowed" || t == "window" || t == "0") out = WindowMode::Windowed;
    else if (t == "borderless" || t == "fullscreen_desktop" || t == "fullscreen-desktop" || t == "1") out = WindowMode::Borderless;
    else if (t == "fullscreen" || t == "exclusive" || t == "2") out = WindowMode::Fullscreen;
    else return false;
    return true;
}

// ---- Resolution -------------------------------------------------------------------------
bool DisplaySettings::HasResolution() { return g_resolution.Valid(); }
int  DisplaySettings::Width() { return g_resolution.width; }
int  DisplaySettings::Height() { return g_resolution.height; }
DisplayResolution DisplaySettings::Resolution() { return g_resolution; }

DisplayResolution DisplaySettings::ClampResolution(int width, int height) {
    return {std::clamp(width, kMinWidth, kMaxWidth), std::clamp(height, kMinHeight, kMaxHeight)};
}
void DisplaySettings::SetResolution(int width, int height) {
    const DisplayResolution r = ClampResolution(width, height);
    if (g_resolution == r) return;
    g_resolution = r;
    ++g_generation;
    Save();
}
void DisplaySettings::SetResolutionIndex(int index) {
    const auto& list = Resolutions();
    if (list.empty()) return;
    const DisplayResolution r = list[(std::size_t)std::clamp(index, 0, (int)list.size() - 1)];
    SetResolution(r.width, r.height);
}
void DisplaySettings::ClearResolution() {
    if (!g_resolution.Valid()) return;
    g_resolution = DisplayResolution{};
    ++g_generation;
    Save();
}

const std::vector<DisplayResolution>& DisplaySettings::Resolutions() {
    if (g_listDirty) Rebuild();
    return ListCache();
}
void DisplaySettings::SetSupportedResolutions(const std::vector<DisplayResolution>& modes) {
    g_custom = modes;
    Sanitize(g_custom);
    g_listDirty = true;
}
void DisplaySettings::SetDesktopResolution(int width, int height) {
    g_desktop = (width > 0 && height > 0) ? ClampResolution(width, height) : DisplayResolution{};
    g_listDirty = true;
}
DisplayResolution DisplaySettings::DesktopResolution() { return g_desktop; }

DisplayResolution DisplaySettings::NearestResolution(int width, int height) {
    const auto& list = Resolutions();
    DisplayResolution best;
    double bestDist = 0.0;
    for (const DisplayResolution& r : list) {
        if (r.width == width && r.height == height) return r;
        const double dw = (double)r.width - width, dh = (double)r.height - height;
        const double d = dw * dw + dh * dh;
        if (!best.Valid() || d < bestDist || (d == bestDist && BySize(r, best))) { best = r; bestDist = d; }
    }
    return best;
}
int DisplaySettings::ResolutionIndex() {
    if (!g_resolution.Valid()) return -1;
    const auto& list = Resolutions();
    for (std::size_t i = 0; i < list.size(); ++i) if (list[i] == g_resolution) return (int)i;
    return -1;
}
DisplayResolution DisplaySettings::EffectiveResolution() {
    switch (g_mode) {
        case WindowMode::Borderless:
            if (g_desktop.Valid()) return g_desktop;
            return g_resolution;
        case WindowMode::Fullscreen:
            if (!g_resolution.Valid()) return g_desktop;
            return NearestResolution(g_resolution.width, g_resolution.height);
        case WindowMode::Windowed: break;
    }
    return g_resolution;
}

// ---- Monitors, refresh, confirm ---------------------------------------------------------
const std::vector<DisplayMonitor>& DisplaySettings::Monitors() { return g_monitors; }

void DisplaySettings::SetMonitors(const std::vector<DisplayMonitor>& monitors) {
    g_monitors = monitors;
    for (DisplayMonitor& m : g_monitors) m.modes = FilterDisplayModes(std::move(m.modes));
    if (!g_monitorName.empty()) {
        bool replaced = false;
        const int idx = ChooseMonitorIndex(g_monitors, g_monitorName, -1, replaced);
        if (!replaced && idx >= 0) g_monitorIndex = idx;
    }
    PublishMonitorResolutions();
}

int DisplaySettings::MonitorIndex() { return g_monitorIndex; }
const std::string& DisplaySettings::MonitorName() { return g_monitorName; }

void DisplaySettings::SetMonitorIndex(int index) {
    if (g_monitors.empty()) {
        if (g_monitorIndex < 0 && g_monitorName.empty()) return;
        g_monitorIndex = -1;
        g_monitorName.clear();
        ++g_generation;
        Save();
        return;
    }
    if (index < 0) index = 0;
    if (index >= (int)g_monitors.size()) index = (int)g_monitors.size() - 1;
    const std::string& name = g_monitors[(std::size_t)index].name;
    if (g_monitorIndex == index && g_monitorName == name) return;
    g_monitorIndex = index;
    g_monitorName = name;
    PublishMonitorResolutions();
    ++g_generation;
    Save();
}

bool DisplaySettings::SetMonitorName(const std::string& name) {
    bool replaced = false;
    const int idx = ChooseMonitorIndex(g_monitors, name, -1, replaced);
    if (replaced || idx < 0) return false;
    SetMonitorIndex(idx);
    return true;
}

const std::vector<DisplayMode>& DisplaySettings::MonitorModes(int index) { return ModesFor(index); }

int DisplaySettings::RefreshHz() { return g_refresh; }
void DisplaySettings::SetRefreshHz(int hz) {
    if (hz < 0) hz = 0;
    if (hz > 1000) hz = 1000;
    if (g_refresh == hz) return;
    g_refresh = hz;
    ++g_generation;
    Save();
}

std::vector<int> DisplaySettings::RefreshRatesForResolution(int width, int height) {
    const int idx = g_monitorIndex >= 0 ? g_monitorIndex : 0;
    return okay::RefreshRatesFor(ModesFor(idx), width, height);
}
std::vector<int> DisplaySettings::RefreshRates() {
    return RefreshRatesForResolution(g_resolution.width, g_resolution.height);
}

void DisplaySettings::ResolveSaved() {
    DisplaySaved saved = Capture();
    if (g_pending) {
        saved.pending = true;
        saved.hasPrevious = g_prev.hasPrevious || !g_prev.mode.empty() || g_prev.width > 0 || !g_prev.monitorName.empty();
        saved.prevMode = g_prev.mode;
        saved.prevWidth = g_prev.width;
        saved.prevHeight = g_prev.height;
        saved.prevRefresh = g_prev.refreshHz;
        saved.prevMonitorName = g_prev.monitorName;
        saved.prevMonitorIndex = g_prev.monitorIndex;
    }
    const bool pending = saved.pending && saved.hasPrevious;
    const DisplayPick pick = ResolveDisplay(saved, g_monitors);
    const bool changed = !SamePick(pick);
    if (!changed && !pending) {
        PublishMonitorResolutions();
        return;
    }
    ApplyPick(pick);
    g_pending = false;
    g_trial.Clear();
    ++g_generation;
    Save();
}

DisplayApply DisplaySettings::CurrentApply() {
    DisplayApply a;
    a.mode = g_mode;
    int idx = g_monitorIndex;
    if (idx >= 0 && idx < (int)g_monitors.size()) {
        const DisplayMonitor& m = g_monitors[(std::size_t)idx];
        a.hasMonitor = true;
        a.monitorIndex = m.index;
        a.originX = m.x;
        a.originY = m.y;
        a.desktopWidth = m.width;
        a.desktopHeight = m.height;
    }
    const DisplayResolution r = EffectiveResolution();
    a.hasSize = r.Valid();
    a.width = r.width;
    a.height = r.height;
    a.refreshHz = g_refresh;
    if (a.mode == WindowMode::Fullscreen && a.hasSize && a.refreshHz > 0) {
        const std::vector<int> rates = okay::RefreshRatesFor(ModesFor(idx), r.width, r.height);
        if (!rates.empty()) a.refreshHz = NearestRefresh(rates, a.refreshHz);
    }
    return a;
}

bool DisplaySettings::TrialActive() { return g_trial.active; }
float DisplaySettings::TrialSecondsLeft() { return g_trial.active ? g_trial.secondsLeft : 0.f; }

void DisplaySettings::BeginTrial(float seconds) {
    if (g_trial.active) return;
    RememberCurrentAsPrevious();
    g_pending = true;
    g_trial.Start(seconds);
    Save();
}

void DisplaySettings::KeepTrial() {
    if (!g_trial.active && !g_pending) return;
    g_trial.Clear();
    g_pending = false;
    Save();
}

void DisplaySettings::RevertTrial() {
    if (!g_trial.active && !g_pending) return;
    DisplaySaved saved = Capture();
    saved.pending = true;
    saved.hasPrevious = true;
    const DisplayPick pick = ResolveDisplay(saved, g_monitors);
    ApplyPick(pick);
    g_trial.Clear();
    g_pending = false;
    ++g_generation;
    Save();
}

void DisplaySettings::TickTrial(float dt) {
    if (g_trial.Tick(dt)) RevertTrial();
}

// ---- VSync and quality ------------------------------------------------------------------
bool DisplaySettings::VSync() { return g_vsync; }
void DisplaySettings::SetVSync(bool on) {
    const bool wasRunOnly = g_vsyncRunOnly;
    g_vsyncRunOnly = false;   // the player's own choice: saved, and it ends a run-only value
    if (g_vsync == on && !wasRunOnly) return;
    g_vsync = on;
    ++g_generation;
    Save();
}
void DisplaySettings::SetVSyncForThisRun(bool on) {
    if (!g_vsyncRunOnly) { g_vsyncSaved = g_vsync; g_vsyncRunOnly = true; }
    if (g_vsync == on) return;
    g_vsync = on;
    ++g_generation;   // applied like any change, but Save keeps writing the player's saved choice
}

int  DisplaySettings::Quality() { return g_quality; }
bool DisplaySettings::QualityChosen() { return g_qualityChosen; }
const QualityPreset& DisplaySettings::Preset(int quality) { return kPresets[ClampQuality(quality)]; }
const char* DisplaySettings::QualityName(int quality) { return Preset(quality).name; }

void DisplaySettings::SetQuality(int q) {
    q = ClampQuality(q);
    const bool first = !g_qualityChosen, wasRunOnly = g_qualityRunOnly, wasAuto = g_qualityAuto;
    g_qualityChosen = true;
    g_qualityRunOnly = false;   // the player's own choice: saved, and it ends a run-only level
    g_qualityAuto = false;      // ... and it is no longer the automatic pick
    if (g_quality == q && !first && !wasRunOnly) { if (wasAuto) Save(); return; }
    g_quality = q;
    for (bool& c : g_switchChosen) c = false;   // a level chosen again sets every switch
    ++g_generation;
    ApplyPreset(q);
    Save();
}

void DisplaySettings::ApplyPreset(int quality) {
    const QualityPreset& p = Preset(quality);
    ShadowsEnabled() = p.shadows;
    PerPixelLighting() = p.perPixelLighting;
    BloomEnabled() = p.bloom;
    SSAOEnabled() = p.ssao;
    FXAAEnabled() = p.fxaa;
    ShadowMapResolution() = p.shadowResolution;
    ShadowDistance() = p.shadowDistance;
    ShadowCascades() = p.shadowCascades;
    ShadowSoftness() = p.shadowSoftness;
    if (g_switchChosen[(int)RendererSwitch::ShadowQuality]) ApplyShadowQuality(g_switch[(int)RendererSwitch::ShadowQuality]);
}

void DisplaySettings::ApplyQuality() {
    if (g_qualityChosen || g_qualityRunOnly) ApplyPreset(g_quality);
    else if (g_switchChosen[(int)RendererSwitch::ShadowQuality]) ApplyShadowQuality(g_switch[(int)RendererSwitch::ShadowQuality]);
}

// ---- OkayRenderer's switches ----------------------------------------------------------------------------------------
const RendererSwitchInfo& DisplaySettings::SwitchInfo(RendererSwitch s) {
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    return kSwitches[i];
}

// A switch's value from the level: the chosen level's row, or the renderer as it ships while no level was chosen.
static int BaseSwitch(int i) {
    return (g_qualityChosen || g_qualityRunOnly) ? DisplaySettings::Preset(g_quality).features[i] : kShipped[i];
}

int DisplaySettings::RendererSwitchValue(RendererSwitch s) {
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    return g_switchChosen[i] ? g_switch[i] : BaseSwitch(i);
}

bool DisplaySettings::RendererSwitchChosen(RendererSwitch s) {
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    return g_switchChosen[i];
}

bool DisplaySettings::SetRendererSwitch(RendererSwitch s, int value, std::string* why) {
    InitSwitches();
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    value = ClampSwitch(i, value);
    if (value != 0 && !g_switchSupported[i]) {
        if (why) *why = g_switchReason[i].empty() ? std::string("This graphics device cannot run it.") : g_switchReason[i];
        return false;
    }
    const int before = RendererSwitchValue(s);
    const bool wasChosen = g_switchChosen[i];
    g_switch[i] = value;
    g_switchChosen[i] = true;
    if (before == value && wasChosen) return true;
    if (i == (int)RendererSwitch::ShadowQuality) ApplyShadowQuality(value);
    ++g_generation;
    SaveSwitches();
    return true;
}

bool DisplaySettings::QualityCustom() {
    for (int i = 0; i < kRendererSwitches; ++i)
        if (g_switchChosen[i] && g_switch[i] != BaseSwitch(i)) return true;
    return false;
}

std::string DisplaySettings::QualityLabel() {
    std::string s = QualityName(g_quality);
    if (QualityCustom()) s += " (custom)";
    return s;
}

void DisplaySettings::ClearRendererChoices() {
    bool changed = false;
    for (int i = 0; i < kRendererSwitches; ++i) {
        if (g_switchChosen[i] && g_switch[i] != BaseSwitch(i)) changed = true;
        g_switchChosen[i] = false;
    }
    SaveSwitches();
    if (changed) { ++g_generation; ApplyQuality(); }
}

void DisplaySettings::SetRendererSupport(RendererSwitch s, bool supported, const std::string& reason) {
    InitSwitches();
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    if (g_switchSupported[i] == supported && g_switchReason[i] == reason) return;
    g_switchSupported[i] = supported;
    g_switchReason[i] = supported ? std::string() : reason;   // not a setting: Generation() stays (hosts read it each frame)
}

bool DisplaySettings::RendererSupported(RendererSwitch s, std::string* reason) {
    InitSwitches();
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    if (reason) *reason = g_switchReason[i];
    return g_switchSupported[i];
}

int DisplaySettings::EnvOverride(RendererSwitch s, const char* envValue) {
    if (!envValue || !*envValue) return -1;
    const std::string v = Lower(envValue);
    auto onOff = [&]() -> int {
        if (v == "0" || v == "off" || v == "no" || v == "false") return 0;
        if (v == "1" || v == "on" || v == "yes" || v == "true") return 1;
        return -1;
    };
    switch (s) {
        case RendererSwitch::AntiAliasing:
            if (v == "off" || v == "none" || v == "0") return 0;
            if (v == "edge" || v == "fxaa" || v == "quick") return 1;
            if (v == "msaa" || v == "multisample") return 2;
            if (v == "taa" || v == "temporal") return 3;
            return -1;   // "host" and the like: the renderer's own reading
        case RendererSwitch::AmbientOcclusion:
            // The older switch chose only the method: "legacy" / "old" (and "0" / "off") the depth-only SSAO.
            if (v == "none") return 0;
            if (v == "legacy" || v == "old" || v == "simple" || v == "0" || v == "off") return 1;
            if (v == "gtao" || v == "horizon" || v == "detailed" || v == "1" || v == "on") return 2;
            return -1;
        case RendererSwitch::RenderScale:   // 0.5 or 50 (per cent): the nearest choice
        case RendererSwitch::Sharpening:    // the strength: 0 off, more than 0 on
        case RendererSwitch::DynamicResolution: {   // the target frame time in ms: 0 off, else the nearest frame rate
            if (onOff() == 0) return 0;
            char* end = nullptr;
            float f = std::strtof(v.c_str(), &end);
            if (end == v.c_str() || !(f >= 0.0f)) return -1;
            if (s == RendererSwitch::Sharpening) return f > 0.0f ? 1 : 0;
            if (s == RendererSwitch::DynamicResolution) {
                if (f <= 0.0f) return 0;
                const float fps = 1000.0f / f;
                return fps < 42.4f ? 1 : fps < 84.9f ? 2 : 3;   // nearer 30, 60 or 120 (by ratio)
            }
            if (f <= 0.0f) return -1;
            if (f > 1.0f) f /= 100.0f;
            int best = 0;
            for (int k = 1; k < 4; ++k)
                if (std::fabs(RenderScaleOf(k) - f) < std::fabs(RenderScaleOf(best) - f)) best = k;
            return best;
        }
        case RendererSwitch::ShadowQuality: {
            for (int k = 0; k < 5; ++k) if (v == Lower(kShadowChoices[k])) return k;
            if (v.size() == 1 && v[0] >= '0' && v[0] <= '4') return v[0] - '0';
            return -1;
        }
        default:
            return SwitchInfo(s).values == 2 ? onOff() : -1;
    }
}

int DisplaySettings::EffectiveRendererSwitch(RendererSwitch s) {
    InitSwitches();
    const int i = std::clamp((int)s, 0, kRendererSwitches - 1);
    int v = RendererSwitchValue(s);
    if (const char* name = kSwitches[i].env) {
        const int o = EnvOverride(s, std::getenv(name));
        if (o >= 0) v = o;
    }
    return g_switchSupported[i] ? v : 0;
}

int DisplaySettings::RayTracingLevel() {
    using RS = RendererSwitch;
    if (RendererSwitchValue(RS::RayTracing) == 0) return 0;
    for (RS s : {RS::RayTracedOcclusion, RS::RayTracedGi, RS::RayTracedReflections, RS::RayTracedDenoise})
        if (RendererSwitchValue(s) == 0) return 1;
    return 2;
}

bool DisplaySettings::SetRayTracingLevel(int level, std::string* why) {
    using RS = RendererSwitch;
    level = std::clamp(level, 0, 2);
    if (level == 0) return SetRendererSwitch(RS::RayTracing, 0, why);
    if (!SetRendererSwitch(RS::RayTracing, 1, why)) return false;
    SetRendererSwitch(RS::RayTracedOcclusion, 1);
    SetRendererSwitch(RS::RayTracedDenoise, 1);
    SetRendererSwitch(RS::RayTracedReflections, level == 2 ? 1 : 0);
    SetRendererSwitch(RS::RayTracedGi, level == 2 ? 1 : 0);
    return true;
}

bool DisplaySettings::RealisticSky() { return RendererSwitchValue(RendererSwitch::Atmosphere) != 0; }

bool DisplaySettings::SetRealisticSky(bool on, std::string* why) {
    using RS = RendererSwitch;
    if (!SetRendererSwitch(RS::Atmosphere, on ? 1 : 0, why)) return false;
    SetRendererSwitch(RS::Clouds, on ? 1 : 0);
    SetRendererSwitch(RS::CloudShadows, on ? 1 : 0);
    return true;
}

void DisplaySettings::ApplyShadowQuality(int level) {
    level = std::clamp(level, 0, 4);
    const ShadowLevel& l = kShadowLevels[level];
    ShadowsEnabled() = level > 0;
    ShadowMapResolution() = l.resolution;
    ShadowDistance() = l.distance;
    ShadowCascades() = l.cascades;
    ShadowSoftness() = l.softness;
}

float DisplaySettings::RenderScaleOf(int value) {
    static const float kScale[4] = {1.0f, 0.85f, 0.67f, 0.5f};
    return kScale[std::clamp(value, 0, 3)];
}

float DisplaySettings::DynamicResolutionTargetMs(int value) {
    static const float kMs[4] = {0.0f, 1000.0f / 30.0f, 1000.0f / 60.0f, 1000.0f / 120.0f};
    return kMs[std::clamp(value, 0, 3)];
}

float DisplaySettings::LodBiasOf(int value) {
    static const float kBias[4] = {0.5f, 0.75f, 1.0f, 2.0f};
    return kBias[std::clamp(value, 0, 3)];
}

const RendererSwitchRow& DisplaySettings::SwitchRow(int i) { return kRows[std::clamp(i, 0, kRendererSwitches - 1)]; }
const char* DisplaySettings::SwitchGroupName(int group) { return kGroupNames[std::clamp(group, 0, kRendererSwitchGroups - 1)]; }

bool DisplaySettings::SwitchRowUsable(const RendererSwitchRow& row, std::string* why) {
    if (row.parent == RendererSwitch::Count) return true;
    const RendererSwitchInfo& p = SwitchInfo(row.parent);
    const int pv = RendererSwitchValue(row.parent);
    if (row.parentNeeds < 0 ? pv != 0 : pv == row.parentNeeds) return true;
    if (why)
        *why = std::string("it works with \"") + p.label + "\" " +
               (row.parentNeeds < 0 || !p.choices ? std::string("on.") : std::string("at \"") + p.choices[row.parentNeeds] + "\".");
    return false;
}

float DisplaySettings::TextureBudgetBytes(int level) {
    static const float kMb[4] = {256.0f, 512.0f, 1024.0f, 2048.0f};
    return kMb[std::clamp(level, 0, 3)] * 1024.0f * 1024.0f;
}

void DisplaySettings::SetQualityForThisRun(int q) {
    q = ClampQuality(q);
    if (!g_qualityRunOnly) {
        g_qualitySaved = g_quality; g_qualitySavedChosen = g_qualityChosen; g_qualitySavedAuto = g_qualityAuto; g_qualityRunOnly = true;
    }
    g_quality = q;
    ++g_generation;   // applied like any change; Save keeps writing what the player saved (or nothing)
    ApplyPreset(q);
}
bool DisplaySettings::QualityForThisRun() { return g_qualityRunOnly; }

void DisplaySettings::SetQualityAuto(int q) {
    q = ClampQuality(q);
    if (g_qualityRunOnly) {   // a run-only level stays in force; only the saved level becomes the automatic one
        g_qualitySaved = q; g_qualitySavedChosen = true; g_qualitySavedAuto = true;
        Save();
        return;
    }
    const bool same = g_qualityChosen && g_qualityAuto && g_quality == q;
    g_qualityChosen = true;
    g_qualityAuto = true;
    if (same) return;
    g_quality = q;
    ++g_generation;
    ApplyPreset(q);
    Save();
}
bool DisplaySettings::QualityAuto() { return g_qualityRunOnly ? g_qualitySavedAuto : g_qualityAuto; }
int  DisplaySettings::PlayerQuality() {
    if (g_qualityRunOnly) return g_qualitySavedChosen && !g_qualitySavedAuto ? g_qualitySaved : -1;
    return g_qualityChosen && !g_qualityAuto ? g_quality : -1;
}
void DisplaySettings::UseAutoQuality() {
    const int q = g_detectedQuality >= 0 ? g_detectedQuality : (g_qualityRunOnly ? g_qualitySaved : g_quality);
    const bool wasRunOnly = g_qualityRunOnly;
    g_qualityRunOnly = false;   // like SetQuality, the player's own action ends a run-only level
    const bool same = !wasRunOnly && g_qualityChosen && g_qualityAuto && g_quality == q;
    g_qualityChosen = true;
    g_qualityAuto = true;
    if (same) return;
    g_quality = q;
    ++g_generation;
    ApplyPreset(q);
    Save();
}
void DisplaySettings::SetAutoQualityEnabled(bool on) { g_autoQualityEnabled = on; }
bool DisplaySettings::AutoQualityEnabled() { return g_autoQualityEnabled; }
std::string DisplaySettings::AutoQualityLabel() {
    const int q = g_detectedQuality >= 0 ? g_detectedQuality : g_quality;
    return std::string("Auto (") + QualityName(q) + ")";
}

void DisplaySettings::SetDetectedQuality(int q) { g_detectedQuality = q < 0 ? -1 : ClampQuality(q); }
int  DisplaySettings::DetectedQuality() { return g_detectedQuality; }
std::string DisplaySettings::QualityOptionLabel(int quality) {
    std::string s = QualityName(quality);
    if (g_detectedQuality >= 0 && ClampQuality(quality) == g_detectedQuality) s += " (recommended)";
    return s;
}

// ---- Persistence ------------------------------------------------------------------------
int DisplaySettings::Generation() { return g_generation; }

void DisplaySettings::Load() {
    // The window mode: the new key, else the older on/off one (which drew a borderless full screen).
    WindowMode mode = g_mode;
    bool haveMode = false;
    if (Prefs::Has("video.windowmode")) haveMode = ParseMode(Prefs::GetString("video.windowmode"), mode);
    if (!haveMode && Prefs::Has("video.fullscreen")) {
        mode = Prefs::GetInt("video.fullscreen", g_mode != WindowMode::Windowed ? 1 : 0) != 0 ? WindowMode::Borderless : WindowMode::Windowed;
        haveMode = true;
    }
    if (haveMode) g_mode = mode;
    g_vsync = Prefs::GetInt("video.vsync", g_vsync ? 1 : 0) != 0;
    g_vsyncRunOnly = false;
    g_qualityRunOnly = false;
    if (Prefs::Has("video.quality")) {
        g_quality = ClampQuality(Prefs::GetInt("video.quality", g_quality));
        g_qualityChosen = true;
        // Marked as the automatic pick? A file from before round H3 has no mark: its level is the player's choice.
        g_qualityAuto = Prefs::GetInt("video.quality.auto", 0) != 0;
    }
    for (int i = 0; i < kRendererSwitches; ++i) {   // the player's own renderer choices (bad values clamped)
        const std::string key = std::string("video.r.") + kSwitches[i].key;
        g_switchChosen[i] = Prefs::Has(key);
        if (g_switchChosen[i]) g_switch[i] = ClampSwitch(i, Prefs::GetInt(key, 0));
    }
    int w = 0, h = 0;
    if (ReadInt("video.width", w) && ReadInt("video.height", h) && w > 0 && h > 0) g_resolution = ClampResolution(w, h);
    g_refresh = 0;
    if (Prefs::Has("video.refresh")) g_refresh = std::clamp(Prefs::GetInt("video.refresh", 0), 0, 1000);
    g_monitorName = Prefs::GetString("video.monitor");
    g_monitorIndex = Prefs::Has("video.monitorindex") ? Prefs::GetInt("video.monitorindex", -1) : -1;
    g_pending = Prefs::GetInt("video.pending", 0) != 0;
    g_prev = DisplaySaved{};
    g_trial.Clear();
    if (g_pending) {
        g_prev.mode = Prefs::GetString("video.prev.windowmode");
        g_prev.width = Prefs::GetInt("video.prev.width", 0);
        g_prev.height = Prefs::GetInt("video.prev.height", 0);
        g_prev.refreshHz = Prefs::GetInt("video.prev.refresh", 0);
        g_prev.monitorName = Prefs::GetString("video.prev.monitor");
        g_prev.monitorIndex = Prefs::Has("video.prev.monitorindex") ? Prefs::GetInt("video.prev.monitorindex", -1) : -1;
        g_prev.hasPrevious = Prefs::Has("video.prev.windowmode") || Prefs::Has("video.prev.width") || Prefs::Has("video.prev.monitor");
    }
}

void DisplaySettings::Save() {
    Prefs::SetInt("video.fullscreen", g_mode != WindowMode::Windowed ? 1 : 0);   // older readers
    Prefs::SetString("video.windowmode", ModeName(g_mode));
    Prefs::SetInt("video.vsync", (g_vsyncRunOnly ? g_vsyncSaved : g_vsync) ? 1 : 0);
    const bool qChosen = g_qualityRunOnly ? g_qualitySavedChosen : g_qualityChosen;
    const bool qAuto = g_qualityRunOnly ? g_qualitySavedAuto : g_qualityAuto;
    if (qChosen) {
        Prefs::SetInt("video.quality", g_qualityRunOnly ? g_qualitySaved : g_quality);
        if (qAuto) Prefs::SetInt("video.quality.auto", 1);
        else Prefs::Delete("video.quality.auto");
    }
    SaveSwitches();
    if (g_resolution.Valid()) {
        Prefs::SetInt("video.width", g_resolution.width);
        Prefs::SetInt("video.height", g_resolution.height);
    } else {
        Prefs::Delete("video.width");
        Prefs::Delete("video.height");
    }
    if (g_refresh > 0) Prefs::SetInt("video.refresh", g_refresh);
    else Prefs::Delete("video.refresh");
    if (!g_monitorName.empty()) Prefs::SetString("video.monitor", g_monitorName);
    else Prefs::Delete("video.monitor");
    if (g_monitorIndex >= 0) Prefs::SetInt("video.monitorindex", g_monitorIndex);
    else Prefs::Delete("video.monitorindex");
    if (g_pending || g_trial.active) {
        Prefs::SetInt("video.pending", 1);
        Prefs::SetString("video.prev.windowmode", g_prev.mode);
        if (g_prev.width > 0) Prefs::SetInt("video.prev.width", g_prev.width); else Prefs::Delete("video.prev.width");
        if (g_prev.height > 0) Prefs::SetInt("video.prev.height", g_prev.height); else Prefs::Delete("video.prev.height");
        if (g_prev.refreshHz > 0) Prefs::SetInt("video.prev.refresh", g_prev.refreshHz); else Prefs::Delete("video.prev.refresh");
        if (!g_prev.monitorName.empty()) Prefs::SetString("video.prev.monitor", g_prev.monitorName); else Prefs::Delete("video.prev.monitor");
        if (g_prev.monitorIndex >= 0) Prefs::SetInt("video.prev.monitorindex", g_prev.monitorIndex); else Prefs::Delete("video.prev.monitorindex");
    } else {
        ClearPendingKeys();
    }
}

void DisplaySettings::Restore() {
    const bool any = Prefs::Has("video.windowmode") || Prefs::Has("video.fullscreen") || Prefs::Has("video.vsync") ||
                     Prefs::Has("video.quality") || Prefs::Has("video.width") || Prefs::Has("video.refresh") ||
                     Prefs::Has("video.monitor") || Prefs::Has("video.pending");
    bool anySwitch = false;
    for (int i = 0; i < kRendererSwitches; ++i) anySwitch = anySwitch || Prefs::Has(std::string("video.r.") + kSwitches[i].key);
    Load();
    if (g_pending && g_prev.hasPrevious) {
        DisplaySaved saved = Capture();
        const DisplayPick pick = ResolveDisplay(saved, g_monitors);
        ApplyPick(pick);
        g_pending = false;
        g_trial.Clear();
        Save();
        ++g_generation;
        return;
    }
    if (any || anySwitch) ++g_generation;
}

std::string DisplaySettings::Summary() {
    std::string s = g_resolution.Valid() ? g_resolution.Label() : std::string("default size");
    s += ", ";
    s += ModeName(g_mode);
    s += g_vsync ? ", vsync on" : ", vsync off";
    s += ", quality ";
    s += QualityLabel();
    if (g_refresh > 0) { s += ", "; s += std::to_string(g_refresh); s += " Hz"; }
    if (!g_monitorName.empty()) { s += ", "; s += g_monitorName; }
    return s;
}

void DisplaySettings::ResetToDefaults() {
    g_mode = WindowMode::Windowed;
    g_vsync = true;
    g_vsyncRunOnly = false;
    g_quality = 2;
    g_qualityChosen = false;
    g_qualityRunOnly = false;
    g_qualitySaved = 2;
    g_qualitySavedChosen = false;
    g_qualityAuto = false;
    g_qualitySavedAuto = false;
    g_autoQualityEnabled = false;
    g_detectedQuality = -1;
    g_resolution = DisplayResolution{};
    g_desktop = DisplayResolution{};
    g_custom.clear();
    g_monitors.clear();
    g_monitorIndex = -1;
    g_monitorName.clear();
    g_refresh = 0;
    g_pending = false;
    g_prev = DisplaySaved{};
    g_trial.Clear();
    g_listDirty = true;
    for (int i = 0; i < kRendererSwitches; ++i) { g_switch[i] = 0; g_switchChosen[i] = false; }
    ++g_generation;
}

} // namespace okay
