// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene path on an okr::Device (docs/rendering/okay_renderer.md, "Stage 1"). No graphics API here.
// What it draws and in which views: SceneRenderer.hpp. Our own code; the frame plan follows the GL renderer's
// (GLRenderer.cpp RenderFrame): visibility first, then the sun's cascades (ShadowSetup.hpp), then the colour pass.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include "okay/Render/OkayRenderer/CameraEffects.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include "okay/Render/OkayRenderer/ShaderCache.hpp"

#include "okay/Components/Character.hpp"
#include "okay/Components/Decal.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Components/WorldStreamer.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Render/LightMaskAtlas.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Render/RHI/PostChain.hpp"     // PostSettingsFor: the chain's settings from the scene, as the old renderers
#include "okay/Render/SsaoMath.hpp"           // ssao::kFar
#include "okay/Render/ShadowSetup.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Render/SoftwareRenderer.hpp"   // the shared texture cache, EnvSky, shadow settings, SceneAmbientColors
#include "okay/Render/TextureAsset.hpp"
#include "okay/Render/Visibility.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <unordered_map>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

namespace {
constexpr std::uint16_t kLocalViewBase = 4;
static_assert(ShadowPlan::kMaxLocalTilesAll == 64, "SceneRenderer::m_localKey holds one key per local tile");
// Views (okay_renderer.md, "Views"): 0..3 the sun's cascades; 4..67 the local lights' shadow tiles (up to 8 x 8), of which a
// ray-traced frame gives the last two to the GI probes, four before them to the fog's cascades and two before those to the
// water's traced reflections (its normals, then its mirror rays); 68 and 69 the shadow tint maps (round 11: the sun's, the
// local lights'; after every depth view, whose depths they compare with); 70 the ray-traced results' smoothing (compute,
// before the view's draws) and the opaque scene's distances drawn before the colour pass, 71 the screen shadows from them
// (contact shadows; gtao.okayshader MODE 3) and 72 their temporal smoothing (MODE 4); 73..75 the clouds' three passes
// (Sky.hpp); 76 the colour pass; 77..79 the alpha-blended items' weighted sums and their composite (round 13); 80 the post
// chain's half-size distances; 81..83 the screen effects' motion, surface and reflection weight passes (they read nothing
// the colour pass writes, so they come before the first view that does; editor speed round 3); 84..88 the opaque frame
// copied for the see-through items; 89..91 the weighted sums and composite when glass is mixed in any order too (round
// 14); 92 the water's distance picture (when 70 did not draw it); 93 the caustics (Water.hpp; the FFT ocean's dispatches go
// in view 0, before both); 94..98 the frame copied again for the water (round 15: glass and water); 99 the see-through
// items and the water; 100 the water surfaces' distances (round 15: the particles over the water fade against them),
// 101..105 the frame copied for the glass in front of the water and 106..108 the sums of the near side of the water
// (round 15); 109 on the rest of the screen effects and the post chain; 120 the probe captures' face copy
// (ReflectionProbes.cpp); the occluder, present and read-back views at the end.
constexpr std::uint16_t kLocalViewEnd = kLocalViewBase + ShadowPlan::kMaxLocalTilesAll;    // 68: after up to 64 local tiles
constexpr std::uint16_t kSunTintView = kLocalViewEnd, kLocalTintView = kLocalViewEnd + 1;  // 68, 69: shadow_tint.okayshader
constexpr std::uint16_t kEarlyDistView = kLocalViewEnd + 2;                                // 70
constexpr std::uint16_t kScreenShadowView = kEarlyDistView + 1;                            // 71
constexpr std::uint16_t kScreenShadowHistView = kEarlyDistView + 2;                        // 72
constexpr std::uint16_t kSkyViewBase = kEarlyDistView + 3;   // 73: the clouds' three passes (Sky.hpp)
constexpr std::uint16_t kColorView = kSkyViewBase + 3;     // 76
// The passes that only draw the opaque meshes (the half-size distances, the motion, surface and reflection-weight pictures)
// take the views just after the colour pass, before the frame copy for the see-through items: on a device that draws a
// view while the next ones are being sent (Mesa's llvmpipe), the copy waits for the colour pass to finish, and these
// passes' own work then no longer waits behind it (editor speed round 3: the island with the sea about 21 ms faster).
// Round 13: the see-through (alpha-blended) items' weighted sums against the colour pass's depth, then their composite over
// the colour target (and the particles after it), right after the colour pass (oit.okayshader).
constexpr std::uint16_t kOitAccumView = kColorView + 1, kOitRevealView = kColorView + 2, kOitCompositeView = kColorView + 3;
constexpr std::uint16_t kDepthView = kColorView + 4;     // linear depth for the post chain (half size)
constexpr std::uint16_t kMotionView = kColorView + 5;    // 3 views: DrawMotion's modes 0, 1 and 2
constexpr std::uint16_t kRefractView = kColorView + 8;   // 5 views: the opaque frame copied for the see-through items
// Round 14: in a frame whose glass (transmission) is mixed in any order too, the weighted sums and their composite come
// after the frame copy the glass refracts (then views 77..79 draw nothing).
constexpr std::uint16_t kOitLateAccumView = kColorView + 13, kOitLateRevealView = kColorView + 14;
constexpr std::uint16_t kOitLateCompositeView = kColorView + 15;
constexpr std::uint16_t kWaterDistView = kColorView + 16;     // the opaque scene's distances for the water (Water.hpp)
constexpr std::uint16_t kWaterCausticView = kColorView + 17;  // the caustics picture
// Round 15: in a frame with water and glass mixed in any order, the frame copied again after the far side's sums (5 views),
// so the water refracts the see-through things under it.
constexpr std::uint16_t kWaterCopyView = kColorView + 18;
constexpr std::uint16_t kTransView = kColorView + 23;    // the see-through items (MeshRenderer::transmission) and the water
// Round 15: the near side of the water's level after the water: the frame copied once more for the glass there (5 views),
// then its weighted sums and their composite.
constexpr std::uint16_t kWaterSoftView = kColorView + 24;   // the water surfaces' distances for those particles
constexpr std::uint16_t kOverCopyView = kColorView + 25;
constexpr std::uint16_t kOitOverAccumView = kColorView + 30, kOitOverRevealView = kColorView + 31;
constexpr std::uint16_t kOitOverCompositeView = kColorView + 32;
constexpr std::uint16_t kPostView = kColorView + 33;     // the post chain's first pass
// Ray-traced global illumination: the probes' rays and their update take the last two local-tile views (a traced frame
// then draws at most 62 local tiles).
constexpr std::uint16_t kGIRayView = kLocalViewEnd - 2, kGIUpdateView = kLocalViewEnd - 1;
// In a traced frame with the froxel fog: the sun's cascades for the fog only (lit takes the rays' shadow), in the local
// tile views just below the GI's (views 0-3, the cascades' own, are the trace passes').
constexpr std::uint16_t kFogCascadeView = kGIRayView - 4;
// In a traced frame with water: the water's per-pixel normals (lit WATER 2) and its mirror rays (raytrace MODE 1 WATER), in
// the two local tile views below the fog's cascades; the resolve that reads them runs in kEarlyDistView (compute first).
constexpr std::uint16_t kRtWaterNormalView = kFogCascadeView - 2, kRtWaterView = kFogCascadeView - 1;
constexpr std::uint16_t kRtResolveView = kEarlyDistView;
// The ray-traced results per pixel (rtresolve.okayshader): sun and occlusion, reflection, local lights, see-through, water.
constexpr std::uint32_t kRtRecordsPerPixel = 5;
constexpr int kFloatsPerVertex = kSceneFloatsPerVertex;   // SceneVertexLayout: position 3, normal 3, tangent 3, uv 2, colour 4

// The engine's clip space (OpenGL's: z from -w to w) to the device's: 0..w where the device wants it (Caps::homogeneousDepth).
Mat4 DeviceClip(const Caps& caps) {
    Mat4 r;
    if (!caps.homogeneousDepth) { r.m[10] = 0.5f; r.m[14] = 0.5f; }
    return r;
}
// Clip space of one tile to the clip space of the whole grid of `cols` x `rows` tiles it sits in (column `col` from the
// left, row `row` from the top, as view rectangles count): x' = x / cols + (2 col + 1) / cols - 1 (times w), y' likewise
// from the top. With the view covering the whole atlas and a scissor on the tile, a draw lands on exactly the pixels the
// tile's own viewport gave it, and the atlas can be cleared once instead of once per tile (stage 4 part 3: per-tile
// clears were about half the frame on Mesa llvmpipe, which turns only a whole-surface clear into a fast clear).
Mat4 AtlasTileClip(int col, int row, int cols, int rows) {
    Mat4 t;
    t.at(0, 0) = 1.0f / (float)cols;
    t.at(1, 1) = 1.0f / (float)rows;
    t.at(3, 0) = (2.0f * (float)col + 1.0f) / (float)cols - 1.0f;
    t.at(3, 1) = 1.0f - (2.0f * (float)row + 1.0f) / (float)rows;
    return t;
}
// Clip space of a cascade to its shadow-map (u, v, depth), each 0..1: u = x/2 + 1/2, depth = z/2 + 1/2 (what the depth
// pass stores on every backend), v = y/2 + 1/2 where texture row 0 is the bottom (OpenGL), else 1/2 - y/2.
Mat4 ShadowTexture(const Caps& caps) {
    Mat4 b;
    b.m[0] = 0.5f; b.m[12] = 0.5f;
    b.m[5] = caps.originBottomLeft ? 0.5f : -0.5f; b.m[13] = 0.5f;
    b.m[10] = 0.5f; b.m[14] = 0.5f;
    return b;
}
}

VertexLayout SceneVertexLayout() {
    VertexLayout l;
    l.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::Tangent, 3).Add(Attrib::TexCoord0, 2).Add(Attrib::Color0, 4);
    return l;
}

ProgramBinaries BuildSceneProgram(const char* name, ShaderTarget target, const std::vector<std::pair<std::string, float>>& defines) {
    std::string src, path;
    if (!EngineShaderSource(name, src, &path)) {
        ProgramBinaries b;
        b.error = std::string("no engine program '") + name + "'";
        return b;
    }
    oshader::ProgramOptions o;
    o.defines = defines;
    return BuildProgram(src, o, target, path.empty() ? std::string(name) + ".okayshader (built in)" : path);
}

void ExpandMesh(const Mesh& mesh, std::vector<float>& out, std::vector<std::array<int, 3>>* slotRanges) {
    out.clear();
    if (slotRanges) slotRanges->clear();
    const bool bySlot = slotRanges && mesh.HasSlots();
    std::vector<int> order;
    if (bySlot) order = mesh.GroupBySlot().order;
    const auto& V = mesh.vertices;
    const auto& T = mesh.triangles;
    const int nv = (int)V.size();
    const bool normals = mesh.HasNormals();
    const bool uvs = !mesh.uvs.empty() && mesh.uvs.size() == V.size();
    const bool faceColors = mesh.HasFaceColors();
    const bool vertexColors = mesh.HasVertexColors();
    out.reserve(T.size() * kFloatsPerVertex);
    const std::size_t triCount = T.size() / 3;
    // A face's tangent: the direction u grows along it (`du`, `dv`: its uv edges; `det` their determinant). The old
    // renderers' limits (GLRenderer, D3D11Renderer, the software renderer): uv deltas whose determinant is at most 1e-8 (a
    // face whose projected uvs nearly collapse) take the first edge as the tangent; a tangent of length at most 1e-6 is +x.
    auto faceTangent = [](const Vec3& e1, const Vec3& e2, float du1, float dv1, float du2, float dv2) {
        const float det = du1 * dv2 - du2 * dv1;
        Vec3 tan = std::fabs(det) > 1e-8f ? (e1 * dv2 - e2 * dv1) * (1.0f / det) : e1;
        const float tl = tan.Magnitude();
        return tl > 1e-6f ? tan * (1.0f / tl) : Vec3{1, 0, 0};
    };
    // Round 14: smooth tangents. Where the mesh has its own normals and uvs (a smooth surface), each corner takes the mean
    // of the tangents of the faces around its vertex, weighted by their areas, when it is within 60 degrees of its own
    // face's (not across a mirrored seam): a sphere's strands and brushed highlights no longer show its faces.
    std::vector<Vec3> smoothTan;
    if (normals && uvs) {
        smoothTan.assign((std::size_t)nv, Vec3{0, 0, 0});
        for (std::size_t t = 0; t + 2 < T.size(); t += 3) {
            const int i0 = T[t], i1 = T[t + 1], i2 = T[t + 2];
            if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const Vec3 e1 = V[i1] - V[i0], e2 = V[i2] - V[i0];
            const float area = Vec3::Cross(e1, e2).Magnitude();
            const Vec2& u0 = mesh.uvs[i0];
            const Vec3 ft = faceTangent(e1, e2, mesh.uvs[i1].x - u0.x, mesh.uvs[i1].y - u0.y, mesh.uvs[i2].x - u0.x, mesh.uvs[i2].y - u0.y) * area;
            for (int vi : {i0, i1, i2}) smoothTan[(std::size_t)vi] = smoothTan[(std::size_t)vi] + ft;
        }
    }
    for (std::size_t oi = 0; oi < triCount; ++oi) {
        const std::size_t t = (bySlot ? (std::size_t)order[oi] : oi) * 3;
        if (bySlot) {
            const int slot = mesh.triSlot[t / 3];
            const int firstVert = (int)(out.size() / kFloatsPerVertex);
            if (slotRanges->empty() || slotRanges->back()[0] != slot) slotRanges->push_back({slot, firstVert, 0});
        }
        const int corner[3] = {T[t], T[t + 1], T[t + 2]};
        bool ok = true;
        for (int k = 0; k < 3; ++k) ok = ok && corner[k] >= 0 && corner[k] < nv;
        if (!ok) continue;
        const Vec3& a = V[corner[0]];
        Vec3 n = Vec3::Cross(V[corner[1]] - a, V[corner[2]] - a);
        const float len = n.Magnitude();
        n = len > 1e-8f ? n * (1.0f / len) : Vec3{0, 1, 0};
        // A mesh without uv gets them projected along the face's main axis, as every renderer does.
        const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
        const Color face = faceColors ? mesh.triColors[t / 3] : Color{1, 1, 1, 1};
        // The uv of the three corners (as below), then the face tangent: the direction u grows along the face.
        float tu[3], tv[3];
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = V[corner[k]];
            if (uvs) { tu[k] = mesh.uvs[corner[k]].x; tv[k] = mesh.uvs[corner[k]].y; }
            else if (ax >= ay && ax >= az) { tu[k] = p.z + 0.5f; tv[k] = p.y + 0.5f; }
            else if (ay >= ax && ay >= az) { tu[k] = p.x + 0.5f; tv[k] = p.z + 0.5f; }
            else { tu[k] = p.x + 0.5f; tv[k] = p.y + 0.5f; }
        }
        const Vec3 e1 = V[corner[1]] - a, e2 = V[corner[2]] - a;
        const float du1 = tu[1] - tu[0], dv1 = tv[1] - tv[0], du2 = tu[2] - tu[0], dv2 = tv[2] - tv[0];
        const float det = du1 * dv2 - du2 * dv1;
        const Vec3 tan = faceTangent(e1, e2, du1, dv1, du2, dv2);
        // Round 11: which way v grows across the face, for lit's parallax march: 1 where it is cross(normal, tangent) (the
        // bitangent lit builds), 0 where the uvs are mirrored (v grows the other way; a face whose uvs are projected along
        // +y is one). It rides in the vertex colour's alpha, which lit reads for nothing else.
        float uvHand = 1.0f;
        if (std::fabs(det) > 1e-8f && Vec3::Dot(Vec3::Cross(n, tan), (e2 * du1 - e1 * du2) * (1.0f / det)) < 0.0f) uvHand = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const int vi = corner[k];
            const Vec3& p = V[vi];
            const Vec3 vn = normals ? mesh.normals[vi] : n;
            const float u = tu[k], v = tv[k];
            Vec3 ct = tan;   // (round 14: the vertex's smooth tangent where it agrees with the face's)
            if (!smoothTan.empty()) {
                const Vec3 st = smoothTan[(std::size_t)vi];
                const float sl = st.Magnitude();
                if (sl > 1e-12f && Vec3::Dot(st, tan) > 0.5f * sl) ct = st * (1.0f / sl);
            }
            Color c = face;
            if (vertexColors) { const Color& vc = mesh.vertexColors[vi]; c.r *= vc.r; c.g *= vc.g; c.b *= vc.b; }
            const float vert[kFloatsPerVertex] = {p.x, p.y, p.z, vn.x, vn.y, vn.z, ct.x, ct.y, ct.z, u, v, c.r, c.g, c.b, uvHand};
            out.insert(out.end(), vert, vert + kFloatsPerVertex);
        }
    }
    if (bySlot) {   // close the ranges: each runs up to the start of the next
        const int total = (int)(out.size() / kFloatsPerVertex);
        for (std::size_t r = 0; r < slotRanges->size(); ++r)
            (*slotRanges)[r][2] = (r + 1 < slotRanges->size() ? (*slotRanges)[r + 1][1] : total) - (*slotRanges)[r][1];
    }
}

void IndexCorners(const std::vector<float>& corners, int floatsPerVertex, std::vector<float>& vertices,
                  std::vector<std::uint32_t>& indices) {
    vertices.clear();
    indices.clear();
    if (floatsPerVertex <= 0) return;
    const std::size_t F = (std::size_t)floatsPerVertex, n = corners.size() / F;
    vertices.reserve(corners.size());
    indices.reserve(n);
    // An open-addressed table of vertex numbers keyed by the bytes of the vertex (meshhash::Bytes); equal bytes = one vertex.
    std::size_t cap = 16;
    while (cap < n * 2) cap <<= 1;
    std::vector<std::uint32_t> slot(cap, 0xffffffffu);
    for (std::size_t c = 0; c < n; ++c) {
        const float* v = &corners[c * F];
        const std::uint64_t h = meshhash::Bytes(v, F * sizeof(float));
        std::size_t at = (std::size_t)(h ^ (h >> 29)) & (cap - 1);
        std::uint32_t found = 0xffffffffu;
        while (slot[at] != 0xffffffffu) {
            if (std::memcmp(&vertices[(std::size_t)slot[at] * F], v, F * sizeof(float)) == 0) { found = slot[at]; break; }
            at = (at + 1) & (cap - 1);
        }
        if (found == 0xffffffffu) {
            found = (std::uint32_t)(vertices.size() / F);
            vertices.insert(vertices.end(), v, v + F);
            slot[at] = found;
        }
        indices.push_back(found);
    }
}

// Round 16 (c): a Hair material's step into the hair for its light inside (a quarter of Thickness, 1 cm when 0: lit's round
// 15 rule); 0 for any other material.
static float HairStep(const MeshRenderer& mr) {
    if (mr.shader != MeshRenderer::Shader::Hair || mr.unlit) return 0.0f;
    return mr.thickness > 0.0f ? mr.thickness * 0.25f : 0.01f;
}

const char* PassOfView(std::uint16_t view, std::uint32_t maxViews) {
    if (view < kSkyViewBase) return "shadows";   // 0-3 the sun's cascades, kLocalViewBase.. the local light tiles, the screen shadows
    if (view < kColorView) return "clouds";
    if (view == kColorView) return "colour";
    if (view == kDepthView) return "depth";
    const std::uint32_t present = maxViews >= 4 ? maxViews - 2 : 254;   // RenderTo's copy view
    if (view == present - 1) return "occluders";   // SceneRenderer::OcclusionCull
    if (view == present - 2) return "seen depth";  // SceneRenderer::SeenDepthForParticles (round 16)
    if (view == present) return "present";
    if (view < present) return "post";
    if (view == present + 1) return "readback";   // the device's copy view (BgfxDevice::ReadRenderTarget's blit)
    return "other";
}

namespace {
const char* const kPresentSurfaceText =
    "shader \"okr present\";\nmode unlit;\n"
    "texture src;\n"
    "surface {\n"
    "  vec4 c = sample(src, uv);\n"
    "  albedo = c.rgb;\n"
    "  alpha = c.a;\n"
    "}\n";
}

namespace {
// What PrecompileScenePrograms builds: an engine program by name, with a surface spliced in and defines. `engineSurface`
// names the engine surface file (assets/shaders/okr) it carries, if any.
struct PrecompileItem { const char* builtin; std::string surface; std::vector<std::pair<std::string, float>> defines; std::string label; std::string engineSurface; };

// Round 13: whether the scene has a lit Subsurface material with a Light Spread (the subsurface blur's programs are wanted).
bool SceneHasSubsurface(const Scene& scene) {
    for (const auto& up : scene.Objects()) {
        const GameObject* go = up.get();
        const MeshRenderer* mr = go && go->ActiveInHierarchy() ? go->GetComponent<MeshRenderer>() : nullptr;
        if (mr && mr->enabled && mr->subsurface > 0.0f && mr->subsurfaceRadius > 0.0f && !mr->unlit &&
            mr->shader != MeshRenderer::Shader::Unlit && mr->shader != MeshRenderer::Shader::Custom)
            return true;
    }
    return false;
}

// Whether lit CLUSTERED takes this surface: a surface with many pictures leaves no room for the two light buffers (16
// stages in all), and the renderer then draws it with the fixed light list (CustomFor), so that variant is not made.
bool ClusteredTakes(const std::string& surface) {
    std::string lit;
    if (!EngineShaderSource("lit", lit, nullptr)) return false;
    oshader::ProgramOptions o;
    o.surface = surface;
    o.defines = {{"CLUSTERED", 1.0f}};
    return oshader::CompileProgram(lit, o).ok;
}

std::vector<PrecompileItem> ScenePrecompileItems(const std::vector<std::string>& customShaders, std::vector<std::string>* errors) {
    // The same texts and options the renderer builds at run time (Init, PassProgram::Build, CustomFor, the compute passes),
    // so the keys match. Every program file of assets/shaders/okr is here (okr_shaders checks it), the ones only tests and
    // tools build (clear, ui, shadow_cutout) too, so a game never compiles one at first use.
    std::vector<PrecompileItem> list;
    const std::vector<std::pair<std::string, float>> none, skinned = {{"SKINNED", 1.0f}}, instanced = {{"INSTANCED", 1.0f}};
    for (const char* n : {"lit", "shadow"}) {
        list.push_back({n, "", none, n, ""});
        list.push_back({n, "", skinned, std::string(n) + " (SKINNED)", ""});
        list.push_back({n, "", instanced, std::string(n) + " (INSTANCED)", ""});
    }
    // ClusteredLighting: where the device has compute, lit and its variants are built CLUSTERED (and the cluster program).
    const std::vector<std::pair<std::string, float>> clustered = {{"CLUSTERED", 1.0f}},
        clusteredSkinned = {{"SKINNED", 1.0f}, {"CLUSTERED", 1.0f}}, clusteredInstanced = {{"INSTANCED", 1.0f}, {"CLUSTERED", 1.0f}};
    list.push_back({"lit", "", clustered, "lit (CLUSTERED)", ""});
    list.push_back({"lit", "", clusteredSkinned, "lit (SKINNED, CLUSTERED)", ""});
    list.push_back({"lit", "", clusteredInstanced, "lit (INSTANCED, CLUSTERED)", ""});
    list.push_back({"cluster", "", none, "cluster", ""});   // compute
    // Ray tracing: with the clusters (where the device has compute both are on), lit and its variants are RAYTRACED too,
    // and the traced passes (each mode, with its SKINNED and INSTANCED variants) and the resolve.
    const std::vector<std::pair<std::string, float>> traced = {{"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}},
        tracedSkinned = {{"SKINNED", 1.0f}, {"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}},
        tracedInstanced = {{"INSTANCED", 1.0f}, {"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}};
    list.push_back({"lit", "", traced, "lit (CLUSTERED, RAYTRACED)", ""});
    list.push_back({"lit", "", tracedSkinned, "lit (SKINNED, CLUSTERED, RAYTRACED)", ""});
    list.push_back({"lit", "", tracedInstanced, "lit (INSTANCED, CLUSTERED, RAYTRACED)", ""});
    // The water surface (Water.hpp): lit WATER with each of the renderer's light setups, the FFT ocean (compute), the
    // caustics (Gerstner and FFT) and the underwater pass.
    list.push_back({"lit", "", {{"WATER", 1.0f}}, "lit (WATER)", ""});
    list.push_back({"lit", "", {{"WATER", 1.0f}, {"CLUSTERED", 1.0f}}, "lit (WATER, CLUSTERED)", ""});
    list.push_back({"lit", "", {{"WATER", 1.0f}, {"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}}, "lit (WATER, CLUSTERED, RAYTRACED)", ""});
    // Ray tracing on water (round 7): its normals (lit WATER 2) and its mirror rays (raytrace MODE 1 WATER).
    list.push_back({"lit", "", {{"WATER", 2.0f}, {"CLUSTERED", 1.0f}, {"RAYTRACED", 1.0f}}, "lit (WATER 2, CLUSTERED, RAYTRACED)", ""});
    list.push_back({"raytrace", "", {{"MODE", 1.0f}, {"WATER", 1.0f}}, "raytrace (MODE 1, WATER)", ""});
    for (float mode : {0.0f, 1.0f, 2.0f}) list.push_back({"ocean", "", {{"MODE", mode}}, "ocean (MODE " + std::to_string((int)mode) + ")", ""});
    for (float mode : {0.0f, 1.0f}) list.push_back({"caustics", "", {{"MODE", mode}}, "caustics (MODE " + std::to_string((int)mode) + ")", ""});
    list.push_back({"underwater", "", none, "underwater", ""});
    for (float mode : {0.0f, 1.0f, 3.0f}) {
        const std::string m = std::to_string((int)mode);
        list.push_back({"raytrace", "", {{"MODE", mode}}, "raytrace (MODE " + m + ")", ""});
        list.push_back({"raytrace", "", {{"MODE", mode}, {"SKINNED", 1.0f}}, "raytrace (MODE " + m + ", SKINNED)", ""});
        list.push_back({"raytrace", "", {{"MODE", mode}, {"INSTANCED", 1.0f}}, "raytrace (MODE " + m + ", INSTANCED)", ""});
    }
    list.push_back({"rtresolve", "", none, "rtresolve", ""});   // compute
    list.push_back({"raytrace", "", {{"MODE", 4.0f}}, "raytrace (MODE 4)", ""});   // the light probes' rays
    list.push_back({"ddgi", "", none, "ddgi", ""});                                 // compute
    list.push_back({"rtskin", "", {{"MODE", 0.0f}}, "rtskin (MODE 0)", ""});        // compute: skinning for the rays
    list.push_back({"rtskin", "", {{"MODE", 1.0f}}, "rtskin (MODE 1)", ""});        // compute: their boxes
    for (const char* n : {"sky", "particles", "clear", "ui", "shadow_cutout", "taa", "sharpen", "ssr", "ssrblur", "volfog_atlas", "volfog_apply", "envlight", "oit"})
        list.push_back({n, "", none, n, ""});
    list.push_back({"sky", "", {{"CUBE", 1.0f}}, "sky (CUBE)", ""});
    list.push_back({"ssr", "", {{"MASK", 1.0f}}, "ssr (MASK)", ""});   // the hit mask the ray-traced reflections read
    for (const char* n : {"lineardepth", "contactshadow", "shadow_tint"}) {
        list.push_back({n, "", none, n, ""});
        list.push_back({n, "", skinned, std::string(n) + " (SKINNED)", ""});
    }
    // Round 12: cut-out materials (shadow_cutout's SKINNED, the passes' CUTOUT variants) and the particles' shadow (TINT).
    list.push_back({"shadow_cutout", "", skinned, "shadow_cutout (SKINNED)", ""});
    list.push_back({"lineardepth", "", {{"CUTOUT", 1.0f}}, "lineardepth (CUTOUT)", ""});
    // Round 13: the skinned programs' CUTOUT variants (a GPU-skinned cut-out mesh in the distance, motion and traced passes).
    list.push_back({"lineardepth", "", {{"SKINNED", 1.0f}, {"CUTOUT", 1.0f}}, "lineardepth (SKINNED, CUTOUT)", ""});
    for (float mode : {0.0f, 1.0f, 2.0f, 3.0f, 4.0f})
        list.push_back({"motion", "", {{"MODE", mode}, {"SKINNED", 1.0f}, {"CUTOUT", 1.0f}}, "motion (MODE " + std::to_string((int)mode) + ", SKINNED, CUTOUT)", ""});
    for (float mode : {0.0f, 1.0f, 3.0f})
        list.push_back({"raytrace", "", {{"MODE", mode}, {"SKINNED", 1.0f}, {"CUTOUT", 1.0f}}, "raytrace (MODE " + std::to_string((int)mode) + ", SKINNED, CUTOUT)", ""});
    for (float mode : {0.0f, 1.0f, 2.0f, 3.0f, 4.0f})
        list.push_back({"motion", "", {{"MODE", mode}, {"CUTOUT", 1.0f}}, "motion (MODE " + std::to_string((int)mode) + ", CUTOUT)", ""});
    for (float mode : {0.0f, 1.0f, 3.0f})
        list.push_back({"raytrace", "", {{"MODE", mode}, {"CUTOUT", 1.0f}}, "raytrace (MODE " + std::to_string((int)mode) + ", CUTOUT)", ""});
    list.push_back({"particles", "", {{"TINT", 1.0f}}, "particles (TINT)", ""});
    list.push_back({"particles", "", {{"MOTION", 1.0f}}, "particles (MOTION)", ""});
    list.push_back({"lineardepth", "", instanced, "lineardepth (INSTANCED)", ""});   // the distance passes' copies
    list.push_back({"motion", "", {{"MODE", 0.0f}, {"DEFORMED", 1.0f}}, "motion (MODE 0, DEFORMED)", ""});
    for (float mode : {0.0f, 1.0f, 2.0f, 3.0f, 4.0f})
        list.push_back({"motion", "", {{"MODE", mode}, {"INSTANCED", 1.0f}}, "motion (MODE " + std::to_string((int)mode) + ", INSTANCED)", ""});
    auto modes = [&](const char* name, const char* define, int count, bool alsoSkinned) {
        for (int m = 0; m < count; ++m) {
            const std::string label = std::string(name) + " (" + define + " " + std::to_string(m);
            list.push_back({name, "", {{define, (float)m}}, label + ")", ""});
            if (alsoSkinned) list.push_back({name, "", {{define, (float)m}, {"SKINNED", 1.0f}}, label + ", SKINNED)", ""});
        }
    };
    modes("gtao", "MODE", 5, false);   // 0-2 the AO, 3 the screen shadows, 4 their temporal smoothing
    modes("motion", "MODE", 5, true);   // 3, 4: round 13's subsurface widths and diffuse colour
    modes("sss", "MODE", 2, false);     // round 13: the subsurface blur's two passes
    modes("ssgi", "MODE", 3, false);    // round 13: the bounced light's gather and apply; round 14: its history
    modes("volfog", "MODE", 2, false);   // compute
    modes("atmosphere", "MODE", 3, false);
    modes("clouds", "MODE", 6, false);   // 5: round 13's cloud motion
    modes("cull", "RESET", 2, false);    // compute
    // The camera effects (PostPasses): bloom, bokeh, automatic exposure (compute), its apply pass, motion blur, the finish,
    // the lens flare.
    modes("bloom", "MODE", 4, false);
    modes("bokeh", "MODE", 2, false);
    modes("exposure", "MODE", 3, false);   // compute
    for (const char* n : {"exposure_apply", "motionblur", "finish"}) list.push_back({n, "", none, n, ""});
    modes("flare", "MODE", 3, false);      // lens flare (round 9): bright pass, ghosts and halo, composite
    for (const rhi::PostSource& ps : rhi::PostSources()) list.push_back({"post", ps.text, none, std::string("post: ") + ps.name, ""});
    list.push_back({"post", kPresentSurfaceText, none, "post: present", ""});
    // The engine's own surfaces (terrain, water) spliced into lit, as a custom surface is.
    for (const char* n : {"terrain", "water"}) {
        std::string src;
        if (EngineShaderSource(n, src, nullptr)) {
            list.push_back({"lit", src, none, std::string("lit + ") + n, n});
            list.push_back({"lit", src, skinned, std::string("lit + ") + n + " (SKINNED)", n});
            if (ClusteredTakes(src)) {
                list.push_back({"lit", src, clustered, std::string("lit + ") + n + " (CLUSTERED)", n});
                list.push_back({"lit", src, clusteredSkinned, std::string("lit + ") + n + " (SKINNED, CLUSTERED)", n});
            }
        } else if (errors) errors->push_back(std::string("no engine surface '") + n + "'");
    }
    for (const std::string& file : customShaders) {
        std::ifstream f(file, std::ios::binary);
        if (!f) { if (errors) errors->push_back(file + ": cannot read the shader file"); continue; }
        std::ostringstream ss;
        ss << f.rdbuf();
        list.push_back({"lit", ss.str(), none, file, ""});
        list.push_back({"lit", ss.str(), skinned, file + " (SKINNED)", ""});
        if (ClusteredTakes(ss.str())) {
            list.push_back({"lit", ss.str(), clustered, file + " (CLUSTERED)", ""});
            list.push_back({"lit", ss.str(), clusteredSkinned, file + " (SKINNED, CLUSTERED)", ""});
            list.push_back({"lit", ss.str(), traced, file + " (CLUSTERED, RAYTRACED)", ""});   // (no stage more than CLUSTERED)
            list.push_back({"lit", ss.str(), tracedSkinned, file + " (SKINNED, CLUSTERED, RAYTRACED)", ""});
        }
    }
    return list;
}
} // namespace

std::vector<std::string> ScenePrecompileNames() {
    std::vector<std::string> out;
    for (const PrecompileItem& it : ScenePrecompileItems({}, nullptr)) {
        const std::string n = it.engineSurface.empty() ? std::string(it.builtin) : it.engineSurface;
        if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    }
    return out;
}

int PrecompileScenePrograms(ShaderCache& cache, const std::vector<ShaderTarget>& targets,
                            const std::vector<std::string>& customShaders, std::vector<std::string>* errors,
                            std::vector<std::string>* skipped) {
    const std::vector<PrecompileItem> list = ScenePrecompileItems(customShaders, errors);
    int stored = 0;
    for (ShaderTarget t : targets) {
        std::string why;
        if (!CanCompileTarget(t, &why)) { if (skipped) skipped->push_back(std::string(ShaderTargetName(t)) + ": " + why); continue; }
        for (const PrecompileItem& it : list) {
            std::string src, path;
            if (!EngineShaderSource(it.builtin, src, &path)) { if (errors) errors->push_back(std::string("no engine program '") + it.builtin + "'"); continue; }
            oshader::ProgramOptions o;
            o.surface = it.surface;
            o.defines = it.defines;
            o.spirv = t == ShaderTarget::Spirv;
            const ProgramBinaries b = cache.Build(src, o, t, it.label);
            if (!b.ok) {
                if (errors) errors->push_back(std::string(ShaderTargetName(t)) + ": " + it.label + ": " + b.error);
                continue;
            }
            ++stored;
        }
    }
    return stored;
}

namespace {
// DisplaySettings' "Smooth edges" values (RendererSwitch::AntiAliasing) as the renderer's modes; OKAY_ANTIALIAS=host keeps
// the host's own smoothing (a value the setting does not offer).
AntiAliasing AntiAliasingOf(int v) {
    AntiAliasing a = v <= 0 ? AntiAliasing::Off : v == 1 ? AntiAliasing::EdgeSmoothing : v == 2 ? AntiAliasing::Msaa : AntiAliasing::Temporal;
    AntiAliasing env;
    if (const char* e = std::getenv("OKAY_ANTIALIAS"))
        if (ParseAntiAliasing(e, env) && env == AntiAliasing::Host) a = env;
    return a;
}
// The radius a local light's soft shadows are worked out with: its own size when it has one (round 10: the bulb's
// radius, plus half a tube's half length: a tube is wide one way only, and the filter is round), else the radius its
// Shadow Softness stands for.
float LampShadowRadius(const LightSample& ls) {
    if ((ls.type == 1 || ls.type == 2) && (ls.sourceRadius > 0.0f || ls.sourceHalfLength > 0.0f))
        return std::max(ls.sourceRadius + 0.5f * ls.sourceHalfLength, 0.02f);
    return shadowmath::LightSourceRadius(ls.shadowSoftness);
}
void ScreenFromSettings(SceneRenderer::ScreenSettings& s) {
    using RS = RendererSwitch;
    s.antiAliasing = AntiAliasingOf(DisplaySettings::EffectiveRendererSwitch(RS::AntiAliasing));
    s.ssr.on = DisplaySettings::EffectiveRendererSwitch(RS::Reflections) != 0;
    s.fog.on = DisplaySettings::EffectiveRendererSwitch(RS::VolumetricFog) != 0;
    const int ao = DisplaySettings::EffectiveRendererSwitch(RS::AmbientOcclusion);
    s.ao = ao != 0;
    s.aoHorizon = ao == 2;
    s.sky.atmosphere = DisplaySettings::EffectiveRendererSwitch(RS::Atmosphere) != 0;
    s.sky.clouds = DisplaySettings::EffectiveRendererSwitch(RS::Clouds) != 0;
    s.sky.cloudShadows = DisplaySettings::EffectiveRendererSwitch(RS::CloudShadows) != 0;
    s.softShadows = DisplaySettings::EffectiveRendererSwitch(RS::SoftShadows) != 0;
    s.contactShadows = DisplaySettings::EffectiveRendererSwitch(RS::ContactShadows) != 0;
    s.shadowCache = DisplaySettings::EffectiveRendererSwitch(RS::ShadowCache) != 0;
    // The camera effects: each allows what the scene's post settings ask for (its variable, 0 / off, turns it off).
    CameraEffectSwitches& cam = s.camera;
    cam.autoExposure = DisplaySettings::EffectiveRendererSwitch(RS::AutoExposure) != 0;
    cam.physicalBloom = DisplaySettings::EffectiveRendererSwitch(RS::Bloom) != 0;
    cam.lut = DisplaySettings::EffectiveRendererSwitch(RS::ColourGrading) != 0;
    cam.bokeh = DisplaySettings::EffectiveRendererSwitch(RS::DepthOfField) != 0;
    cam.motionBlur = DisplaySettings::EffectiveRendererSwitch(RS::MotionBlur) != 0;
    cam.filmGrain = DisplaySettings::EffectiveRendererSwitch(RS::FilmGrain) != 0;
    cam.lensFlare = DisplaySettings::EffectiveRendererSwitch(RS::LensFlare) != 0;
    s.particleLighting = DisplaySettings::EffectiveRendererSwitch(RS::ParticleLighting) != 0;
    s.softParticles = DisplaySettings::EffectiveRendererSwitch(RS::SoftParticles) != 0;
    s.seeThroughShadows = DisplaySettings::EffectiveRendererSwitch(RS::SeeThroughShadows) != 0;
    s.relief = DisplaySettings::EffectiveRendererSwitch(RS::Relief) != 0;
    s.particleShadows = DisplaySettings::EffectiveRendererSwitch(RS::ParticleShadows) != 0;
    s.terrainLayers = DisplaySettings::EffectiveRendererSwitch(RS::TerrainLayers) != 0;
    s.terrainCliffs = DisplaySettings::EffectiveRendererSwitch(RS::TerrainCliffs) != 0;
    s.subsurfaceBlur = DisplaySettings::EffectiveRendererSwitch(RS::SubsurfaceBlur) != 0;
    s.screenGi.on = DisplaySettings::EffectiveRendererSwitch(RS::ScreenGi) != 0;
    s.blendedTransparency = DisplaySettings::EffectiveRendererSwitch(RS::BlendedTransparency) != 0;
    // The water pieces (Water.hpp).
    WaterSettings& wat = s.water;
    wat.fftWaves = DisplaySettings::EffectiveRendererSwitch(RS::OceanWaves) != 0;
    wat.refraction = DisplaySettings::EffectiveRendererSwitch(RS::WaterRefraction) != 0;
    wat.reflections = DisplaySettings::EffectiveRendererSwitch(RS::WaterReflections) != 0;
    wat.foam = DisplaySettings::EffectiveRendererSwitch(RS::WaterFoam) != 0;
    wat.caustics = DisplaySettings::EffectiveRendererSwitch(RS::Caustics) != 0;
    wat.underwater = DisplaySettings::EffectiveRendererSwitch(RS::Underwater) != 0;
    // The render scale, its sharpening and dynamic resolution from the switches; their variables give exact values
    // (OKAY_RENDER_SCALE=0.6, OKAY_SHARPEN=0.5, OKAY_DYNAMIC_RESOLUTION=12) for tests and comparisons.
    UpscaleSettings& up = s.upscale;
    up.renderScale = DisplaySettings::RenderScaleOf(DisplaySettings::EffectiveRendererSwitch(RS::RenderScale));
    up.sharpen = DisplaySettings::EffectiveRendererSwitch(RS::Sharpening) != 0 ? UpscaleSettings().sharpen : 0.0f;
    const int dyn = DisplaySettings::EffectiveRendererSwitch(RS::DynamicResolution);
    up.dynamic = dyn != 0;
    up.targetMs = dyn != 0 ? DisplaySettings::DynamicResolutionTargetMs(dyn) : UpscaleSettings().targetMs;
    auto number = [](const char* name, float& out) {
        const char* v = std::getenv(name);
        if (!v || !*v) return false;
        char* end = nullptr;
        out = std::strtof(v, &end);
        return end != v;
    };
    float f = 0.0f;
    if (number("OKAY_RENDER_SCALE", f) && f > 0.0f)   // 0.5 or 50 (per cent)
        up.renderScale = std::min(std::max(f > 1.0f ? f / 100.0f : f, 0.5f), 1.0f);
    if (number("OKAY_SHARPEN", f)) up.sharpen = std::min(std::max(f, 0.0f), 1.0f);
    if (number("OKAY_DYNAMIC_RESOLUTION", f) && f > 0.0f) up.targetMs = f;   // the target frame time in ms
    // The water's look and motion carried by its waves' pattern (round 8 / 9; no player switch): 0 for comparisons with the
    // old renderers, whose foam stands still (tools/render_bench/check_backend.py).
    if (number("OKAY_WATER_PATTERN_MOTION", f)) wat.patternMotion = f != 0.0f;
}
} // namespace

SceneRenderer::ScreenSettings::ScreenSettings() { ScreenFromSettings(*this); }

SceneRenderer::SceneRenderer(Device& dev) : m_dev(dev) { m_streamer.reset(new TextureStreamer(dev)); }

SceneRenderer::~SceneRenderer() {
    for (auto& kv : m_meshes) { m_dev.Destroy(kv.second.vb); m_dev.Destroy(kv.second.ib); }
    m_streamer->Clear();
    m_screenFx.Destroy();
    m_volFog.Destroy();
    m_water.Destroy();
    m_dev.Destroy(m_waterProg);
    m_dev.Destroy(m_waterNormalProg);
    m_dev.Destroy(m_fogDepthRt);
    m_dev.Destroy(m_waterSoftRt);
    m_sky.Destroy();
    m_post.Destroy();
    m_particles.Destroy();
    m_depthProg.Destroy();
    m_contactProg.Destroy();
    m_screenShadowProg.Destroy();
    m_dev.Destroy(m_ssRt);
    m_ssHistProg.Destroy();
    for (RenderTargetHandle& t : m_ssHist) m_dev.Destroy(t);
    m_presentProg.Destroy();
    m_quad.Destroy();
    m_dev.Destroy(m_white);
    m_dev.Destroy(m_out);
    m_dev.Destroy(m_depthRt);
    m_dev.Destroy(m_occRt);
    m_dev.Destroy(m_seenRt); m_seenRt = RenderTargetHandle{}; m_seenReading = false; m_seenW = m_seenH = 0;
    m_dev.Destroy(m_cullReset); m_dev.Destroy(m_cull);
    m_dev.Destroy(m_clusterProg); m_dev.Destroy(m_clusterLights); m_dev.Destroy(m_clusterLists);
    RayTracingOff();   // the ray-traced passes' programs, buffers and targets
    m_dev.Destroy(m_cullCasters); m_dev.Destroy(m_cullGroups); m_dev.Destroy(m_cullCopies); m_dev.Destroy(m_cullDraws);
    m_dev.Destroy(m_local);
    m_dev.Destroy(m_refractTarget);
    DestroyOitTargets();
    m_oitProg.Destroy();
    m_dev.Destroy(m_colorTarget);
    m_dev.Destroy(m_shadow);
    m_dev.Destroy(m_noShadow);
    for (auto& kv : m_custom) m_dev.Destroy(kv.second.prog);
    m_dev.Destroy(m_masks);   // the light-mask atlas
    for (auto& kv : m_skinMeshes) m_dev.Destroy(kv.second.vb);
    m_dev.Destroy(m_skinProg);
    m_dev.Destroy(m_skinShadowProg);
    m_skinDepthProg.Destroy();
    m_skinContactProg.Destroy();
    m_depthInstProg.Destroy();
    m_dev.Destroy(m_prog);
    m_dev.Destroy(m_shadowProg);
    m_dev.Destroy(m_instProg);
    m_dev.Destroy(m_instShadowProg);
    m_cutVariants.clear();   // (each variant destroys its program)
    m_cutShadowProg.Destroy(); m_cutShadowSkinProg.Destroy();
    m_cutShadowTried = false;
}

// Make (or replace) one of the two programs on the device from built containers. The old program stays when the new
// one is refused.
bool SceneRenderer::MakeProgram(int which, const ProgramBinaries& b) {
    if (!b.ok) { m_error = b.error; return false; }
    const ProgramDesc desc = ToProgramDesc(b);
    const ProgramHandle h = m_dev.CreateProgram(desc);
    if (!h.Valid()) { m_error = m_dev.LastError(); return false; }
    if (which == 0) {
        m_dev.Destroy(m_prog);
        m_prog = h;
        m_u.clear();
        for (const UniformDecl& u : desc.uniforms) m_u[u.name] = m_dev.FindUniform(h, u.name);
        m_stage.clear();
        for (std::size_t i = 0; i < b.info.textures.size(); ++i) m_stage["s_" + b.info.textures[i].name] = (std::uint8_t)i;
        for (const oshader::ProgramBuffer& pb : b.info.buffers)   // CLUSTERED: the lights and the cluster lists
            if (pb.inFragment) m_stage["b_" + pb.name] = (std::uint8_t)pb.stage;
    } else {
        m_dev.Destroy(m_shadowProg);
        m_shadowProg = h;
        m_uShadowDepthMvp = m_dev.FindUniform(h, "u_shadowMvp");
    }
    return true;
}

bool SceneRenderer::Init() {
    m_error.clear();
    if (!ShaderTargetFor(m_dev.GetCaps().backend, m_target)) { m_error = std::string(BackendName(m_dev.GetCaps().backend)) + " takes no bgfx shaders"; return false; }
    const char* names[2] = {"lit", "shadow"};
    // ClusteredLighting: the cluster program first; lit is then built CLUSTERED. Where either fails, lit takes the fixed
    // list of 16 lights.
    m_clusterOn = false;
    m_clusterAllowed = ClusteredLighting();   // this renderer may use clusters (a test builds one without)
    FollowSettings(true);   // the switches, and what this device can run (before lit is built: the clusters)
    if (m_clusterAllowed && DisplaySettings::EffectiveRendererSwitch(RendererSwitch::ManyLights) != 0 && m_dev.GetComputeCaps().compute)
        m_clusterOn = BuildClusterProgram();
    // Ray tracing: its programs first; lit is then built RAYTRACED too (DisplaySettings' "Ray-traced shadows", which
    // OKAY_RAYTRACING=0 overrides; the RayTracing() switch can still turn it off for a test).
    m_rtOn = false;
    m_rtAllowed = RayTracing();
    m_rtWanted = m_rtAllowed && DisplaySettings::EffectiveRendererSwitch(RendererSwitch::RayTracing) != 0;
    if (m_rtWanted) m_rtOn = RayTracingInit();
    std::string src, path;
    if (EngineShaderSource("lit", src, &path) && !path.empty()) {
        // OKAY_SHADER_DIR holds the programs: build them through the hot-reload library.
        m_library = std::make_unique<ShaderLibrary>(m_target);
        for (int i = 0; i < 2; ++i) {
            std::string s2, p2;
            if (!EngineShaderSource(names[i], s2, &p2)) { m_error = std::string("no engine program '") + names[i] + "'"; return false; }
            const std::vector<std::pair<std::string, float>> defs = i == 0 ? LitDefines({}) : std::vector<std::pair<std::string, float>>();
            if (p2.empty()) {
                m_libId[i] = -1;
                if (i == 0 && (m_clusterOn || m_rtOn) && MakeProgram(0, BuildSceneProgram("lit", m_target, defs))) continue;
                if (i == 0) { RayTracingOff(); ClustersOff(); }
                if (!MakeProgram(i, BuildSceneProgram(names[i], m_target))) return false;
                continue;
            }
            m_libId[i] = m_library->Load(ProgramRequest{p2, "", defs});
            const ShaderLibrary::Program* p = m_library->Get(m_libId[i]);
            if (i == 0 && (m_clusterOn || m_rtOn)) {
                if (p && p->binaries.ok && MakeProgram(0, p->binaries)) continue;
                RayTracingOff();
                ClustersOff();   // lit CLUSTERED was refused: the fixed list
                m_libId[0] = m_library->Load(ProgramRequest{p2, "", {}});
                p = m_library->Get(m_libId[0]);
            }
            if (!p || !p->binaries.ok) { m_error = p ? p->error : "no program"; return false; }
            if (!MakeProgram(i, p->binaries)) return false;
        }
        m_library->OnSwap([this](int id, const ShaderLibrary::Program& p) {
            for (int i = 0; i < 2; ++i)
                if (id == m_libId[i] && MakeProgram(i, p.binaries)) { ++m_stats.shaderReloads; m_variantsStale = true; }
        });
    } else {
        // Lit RAYTRACED (and CLUSTERED); refused: without the rays, then without the clusters (the fixed list).
        if (m_rtOn && !MakeProgram(0, BuildSceneProgram("lit", m_target, LitDefines({})))) RayTracingOff();
        if (!m_prog.Valid() && m_clusterOn && !MakeProgram(0, BuildSceneProgram("lit", m_target, LitDefines({})))) ClustersOff();
        for (int i = m_prog.Valid() ? 1 : 0; i < 2; ++i)
            if (!MakeProgram(i, BuildSceneProgram(names[i], m_target))) return false;
    }
    BuildVariants();
    const std::uint8_t white[4] = {255, 255, 255, 255};
    TextureDesc td; td.width = td.height = 1;
    m_white = m_dev.CreateTexture(td, white);
    BuildPasses();
    WatchEngineFiles();
    // A shadow-map stand-in for frames without the sun's atlas: OpenGL refuses a draw whose 2D and shadow samplers both
    // read texture unit 0, which an unbound shadow sampler would do.
    RenderTargetDesc sd;
    sd.width = sd.height = 4; sd.color = false; sd.depth = true; sd.depthSampled = true;
    m_noShadow = m_dev.CreateRenderTarget(sd);
    return true;
}

// The SKINNED and INSTANCED variants of lit and shadow (and the SKINNED linear depth and contact shadow), built from the
// engine programs' current text: at start, and again when lit or shadow is reloaded from OKAY_SHADER_DIR.
void SceneRenderer::BuildVariants() {
    for (ProgramHandle* h : {&m_skinProg, &m_skinShadowProg, &m_instProg, &m_instShadowProg, &m_waterProg, &m_waterNormalProg}) {
        m_dev.Destroy(*h);
        *h = ProgramHandle{};
    }
    m_waterTried = false;   // lit WATER is built again on the next frame with water (BuildWaterProgram)
    m_skinDepthProg.Destroy();
    m_skinContactProg.Destroy();
    m_depthInstProg.Destroy();
    // The SKINNED variants (GPU skinning). Without them skinned meshes are drawn deformed on the CPU, as before; the
    // host asks for GPU skinning only when SupportsGpuSkinning() says so.
    {
        oshader::ProgramOptions so;
        so.defines = {{"SKINNED", 1.0f}};
        so.spirv = m_target == ShaderTarget::Spirv;
        std::string src2, path2;
        if (EngineShaderSource("lit", src2, &path2)) {
            oshader::ProgramOptions lo = so;
            lo.defines = LitDefines(so.defines);
            const ProgramBinaries b = BuildProgram(src2, lo, m_target, "lit.okayshader (SKINNED)");
            if (b.ok) m_skinProg = m_dev.CreateProgram(ToProgramDesc(b));
            if (!m_skinProg.Valid()) Log::Warning("[OkayRenderer] skinned lit program: ", b.ok ? m_dev.LastError() : b.error, " (skinning stays on the CPU)");
        }
        if (EngineShaderSource("shadow", src2, &path2)) {
            const ProgramBinaries b = BuildProgram(src2, so, m_target, "shadow.okayshader (SKINNED)");
            if (b.ok) m_skinShadowProg = m_dev.CreateProgram(ToProgramDesc(b));
        }
        if (!m_skinShadowProg.Valid() || !m_skinDepthProg.Build(m_dev, "lineardepth", std::string(), so.defines) ||
            !m_skinContactProg.Build(m_dev, "contactshadow", std::string(), so.defines)) {
            m_dev.Destroy(m_skinProg);   // all or nothing: a skinned mesh must look the same in every pass
            m_skinProg = ProgramHandle{};
        }
    }
    // The INSTANCED variants: many copies of one mesh with one material in one draw (each copy's matrix as per-instance
    // data). Both or neither; without them every object is its own draw, as before.
    if (m_dev.GetCaps().instancing) {
        oshader::ProgramOptions io;
        io.defines = {{"INSTANCED", 1.0f}};
        io.spirv = m_target == ShaderTarget::Spirv;
        std::string src2, path2;
        if (EngineShaderSource("lit", src2, &path2)) {
            oshader::ProgramOptions lo = io;
            lo.defines = LitDefines(io.defines);
            const ProgramBinaries b = BuildProgram(src2, lo, m_target, "lit.okayshader (INSTANCED)");
            if (b.ok) m_instProg = m_dev.CreateProgram(ToProgramDesc(b));
            if (!m_instProg.Valid()) Log::Warning("[OkayRenderer] instanced lit program: ", b.ok ? m_dev.LastError() : b.error, " (one draw per object)");
        }
        if (EngineShaderSource("shadow", src2, &path2)) {
            const ProgramBinaries b = BuildProgram(src2, io, m_target, "shadow.okayshader (INSTANCED)");
            if (b.ok) m_instShadowProg = m_dev.CreateProgram(ToProgramDesc(b));
        }
        if (!m_instProg.Valid() || !m_instShadowProg.Valid()) {
            m_dev.Destroy(m_instProg); m_dev.Destroy(m_instShadowProg);
            m_instProg = m_instShadowProg = ProgramHandle{};
        }
        // The distance passes (DrawLinearDepth: the pre-pass of the contact shadows, the water's and the fog's distances,
        // the occluders): copies of one mesh in one draw too. Without it they draw one by one, as before.
        if (!m_depthInstProg.Build(m_dev, "lineardepth", std::string(), io.defines))
            Log::Warning("[OkayRenderer] instanced distance program: ", m_depthInstProg.Error(), " (one draw per object)");
    }
}

// The frame passes, built now: making a program runs a device frame (to surface driver errors), which must never happen in
// the middle of a scene's submission. One that cannot be built is reported once and left out (the frame is complete
// without it), as the old renderers do with their RHI passes. Also run again when a pass's file in OKAY_SHADER_DIR changes.
void SceneRenderer::BuildPasses() {
    m_env.Destroy();
    m_sky.Destroy(); m_post.Destroy(); m_particles.Destroy(); m_depthProg.Destroy(); m_contactProg.Destroy();
    m_presentProg.Destroy();
    m_screenShadowProg.Destroy();
    m_ssTried = m_ssOk = false;   // built again on its next use
    m_ssHistProg.Destroy();
    m_ssHistTried = m_ssHistOk = false;
    auto pass = [&](bool& tried, bool& ok, const char* what, bool built, const std::string& why) {
        tried = true;
        ok = built;
        if (!ok) Log::Warning("[OkayRenderer] ", what, ": ", why.empty() ? m_dev.LastError() : why, " (left out)");
    };
    const bool quad = m_quad.Make(m_dev);
    pass(m_skyTried, m_skyOk, "sky pass", quad && m_sky.Init(m_dev), m_sky.Error());
    pass(m_postTried, m_postOk, "post chain", quad && m_post.Init(m_dev), m_post.Error());
    pass(m_particlesTried, m_particlesOk, "particle pass", m_particles.Init(m_dev), m_particles.Error());
    pass(m_depthTried, m_depthOk, "linear depth pass", m_depthProg.Build(m_dev, "lineardepth"), m_depthProg.Error());
    pass(m_contactTried, m_contactOk, "contact shadows", m_contactProg.Build(m_dev, "contactshadow"), m_contactProg.Error());
    m_tintProg.Destroy(); m_tintSkinProg.Destroy();
    m_cutVariants.clear();   // round 12: the CUTOUT variants and the cut-out shadow programs, made again on their next use
    m_cutShadowProg.Destroy(); m_cutShadowSkinProg.Destroy();
    m_cutShadowTried = false;
    pass(m_tintTried, m_tintOk, "shadows from see-through objects", m_tintProg.Build(m_dev, "shadow_tint"), m_tintProg.Error());
    if (m_tintOk && !m_tintSkinProg.Build(m_dev, "shadow_tint", std::string(), {{"SKINNED", 1.0f}}))
        Log::Warning("[OkayRenderer] skinned shadow tint program: ", m_tintSkinProg.Error(), " (skinned see-through casters cast no tint)");
    m_env.MakeBlackCube(m_dev);   // bound to every cube sampler that has nothing (also when the rest cannot be made)
    pass(m_envTried, m_envOk, "environment light", quad && m_skyOk && m_env.Init(m_dev), m_env.Error());
    // The screen effects are made again on their next use (they are off unless asked for).
    m_screenFx.Destroy();
    for (int i = 0; i < kMotionModes; ++i) { m_motionProg[i].Destroy(); m_motionSkinProg[i].Destroy(); m_motionInstProg[i].Destroy(); }
    m_motionDeformProg.Destroy();
    m_screenTried = m_screenOk = false;
    m_volFog.Destroy();
    m_volTried = m_volOk = false;
    m_dev.Destroy(m_fogDepthRt);
    m_fogDepthRt = RenderTargetHandle{};
    m_fdw = m_fdh = 0;
    m_dev.Destroy(m_waterSoftRt);
    m_waterSoftRt = RenderTargetHandle{};
    m_wsw = m_wsh = 0;
}

namespace {
bool FileStamp(const std::string& path, std::uint64_t& stamp) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec) return false;
    const auto size = std::filesystem::file_size(path, ec);
    stamp = (std::uint64_t)t.time_since_epoch().count() * 1000003ull ^ (std::uint64_t)(ec ? 0 : size);
    return true;
}
}

// OKAY_SHADER_DIR's copies of the pass programs (sky, post, particles, linear depth, contact shadows): watched like lit and
// shadow, so an edit shows on the next frame.
void SceneRenderer::WatchEngineFiles() {
    m_watch.clear();
    for (const char* n : {"sky", "post", "particles", "lineardepth", "contactshadow", "shadow_tint", "shadow_cutout", "motion", "taa", "sharpen", "ssr", "ssrblur", "volfog", "volfog_atlas", "volfog_apply", "gtao", "envlight", "cluster", "sss", "ssgi", "oit"}) {
        std::string src, path;
        if (!EngineShaderSource(n, src, &path) || path.empty()) continue;
        WatchedFile w;
        w.path = path;
        FileStamp(path, w.stamp);
        m_watch.push_back(w);
    }
}

// Called at the start of every frame, before anything is submitted (rebuilding runs device frames).
void SceneRenderer::ReloadChanged() {
    if (m_library) m_library->Poll(250);   // lit and shadow: an edited program is built again and replaces the old one
    const auto now = std::chrono::steady_clock::now();
    if (!m_watch.empty() && now - m_lastWatch >= std::chrono::milliseconds(250)) {
        m_lastWatch = now;
        bool changed = false;
        for (WatchedFile& w : m_watch) {
            std::uint64_t st = 0;
            if (FileStamp(w.path, st) && st != w.stamp) { w.stamp = st; changed = true; }
        }
        if (changed) {
            Log::Info("[OkayRenderer] a pass program changed on disk: the passes are built again");
            BuildPasses();
            ++m_stats.shaderReloads;
        }
    }
    if (m_variantsStale) {
        m_variantsStale = false;
        BuildVariants();
        // Custom surfaces are spliced into lit: they are built again from the new lit on their next use.
        for (auto& kv : m_custom) m_dev.Destroy(kv.second.prog);
        m_custom.clear();
        ++m_stats.shaderReloads;
    }
}

void SceneRenderer::Uniform(const char* name, const float* v, std::uint16_t n) {
    auto it = m_u.find(name);
    if (it != m_u.end() && it->second.Valid()) m_dev.SetUniform(it->second, v, n);
}

void SceneRenderer::Bind(const char* sampler, TextureHandle tex, const SamplerDesc& s) {
    const auto& stages = m_bindStage ? *m_bindStage : m_stage;
    auto st = stages.find(sampler);
    if (st == stages.end()) return;   // the program does not sample it
    UniformHandle uh;
    auto u = m_u.find(sampler);
    if (u != m_u.end()) uh = u->second;
    else if (m_bindProg.Valid()) uh = m_dev.FindUniform(m_bindProg, sampler);   // a custom surface's own picture
    if (!uh.Valid()) return;
    m_dev.SetTexture(st->second, uh, tex, s);
}

SceneRenderer::CustomLit* SceneRenderer::CustomFor(const std::string& path, bool skinned) {
    const oshader::ShaderFile sf = oshader::LoadShaderFile(path);
    CustomLit& c = m_custom[skinned ? path + "\n(skinned)" : path];
    if (c.generation == sf.generation) return c.failed ? nullptr : &c;
    if (c.prog.Valid()) m_dev.Destroy(c.prog);
    c = CustomLit{};
    c.generation = sf.generation;
    c.failed = true;
    const oshader::Compiled* comp = sf.compiled.get();
    if (!comp || !comp->ok) return nullptr;   // LoadShaderFile logged the error once
    std::ifstream f(sf.path.empty() ? path : sf.path, std::ios::binary);
    std::string litSrc, litPath;
    if (!f || !EngineShaderSource("lit", litSrc, &litPath)) return nullptr;
    std::ostringstream ss;
    ss << f.rdbuf();
    oshader::ProgramOptions opt;
    opt.surface = ss.str();
    opt.spirv = m_target == ShaderTarget::Spirv;
    if (skinned) opt.defines = {{"SKINNED", 1.0f}};
    const std::vector<std::pair<std::string, float>> plain = opt.defines;
    opt.defines = LitDefines(opt.defines);
    ProgramBinaries b = BuildProgram(litSrc, opt, m_target, path);
    if (!b.ok && opt.defines.size() != plain.size()) {
        // With the light clusters lit needs two more stages for its light buffers; a surface with many pictures can leave
        // no room (16 in all). It is then built with the fixed list: the first 16 lights, the first 16 local shadow tiles.
        Log::Warning("[OkayRenderer] custom shader ", path, ": ", b.error, " (drawn with the first 16 lights, no light clusters)");
        opt.defines = plain;
        b = BuildProgram(litSrc, opt, m_target, path);
    }
    if (!b.ok) { Log::Error("[OkayRenderer] custom shader ", path, ": ", b.error, " (drawn with the Standard material)"); return nullptr; }
    c.prog = m_dev.CreateProgram(ToProgramDesc(b));
    if (!c.prog.Valid()) { Log::Error("[OkayRenderer] custom shader ", path, ": ", m_dev.LastError()); return nullptr; }
    for (std::size_t i = 0; i < b.info.textures.size(); ++i) c.stage["s_" + b.info.textures[i].name] = (std::uint8_t)i;
    for (const oshader::ProgramBuffer& pb : b.info.buffers)   // CLUSTERED: after the surface's textures and lit's
        if (pb.inFragment) c.stage["b_" + pb.name] = (std::uint8_t)pb.stage;
    c.writesAlpha = b.info.surfaceWritesAlpha;
    c.failed = false;
    return &c;
}

// Transmission's copy of the opaque frame: w x (h + h / 2), the frame at the top, its half and quarter size blurred copies
// under it (ScreenEffects::RefractionCopies).
bool SceneRenderer::EnsureRefractTarget(int w, int h, TextureFormat f) {
    const int AH = h + std::max(h / 2, 1);
    if (m_refractTarget.Valid() && m_refractW == w && m_refractH == AH && m_refractFormat == f) return true;
    m_dev.Destroy(m_refractTarget);
    RenderTargetDesc d;
    d.width = w; d.height = AH;
    d.color = true; d.depth = false;
    d.colorFormat = f;
    m_refractTarget = m_dev.CreateRenderTarget(d);
    m_refractW = w; m_refractH = AH; m_refractFormat = f;
    return m_refractTarget.Valid();
}

// Round 13: the see-through items' weighted sums (RGBA16F) and what they let through, drawn against the colour target's
// depth (RenderTargetDesc::depthOf), at its size and samples. Made again with the colour target.
bool SceneRenderer::EnsureOitTargets(int w, int h) {
    if (m_oitAccum.Valid() && m_oitReveal.Valid() && m_oitDepthOf.id == m_colorTarget.id && m_oitW == w && m_oitH == h) return true;
    DestroyOitTargets();
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = true; d.colorFormat = TextureFormat::RGBA16F;
    d.depthOf = m_colorTarget;
    d.samples = (std::uint8_t)m_tSamples;
    m_oitAccum = m_dev.CreateRenderTarget(d);
    m_oitReveal = m_oitAccum.Valid() ? m_dev.CreateRenderTarget(d) : RenderTargetHandle{};
    if (!m_oitAccum.Valid() || !m_oitReveal.Valid()) {
        Log::Warning("[OkayRenderer] see-through in any order: ", m_dev.LastError(), " (drawn back to front)");
        DestroyOitTargets();
        return false;
    }
    m_oitDepthOf = m_colorTarget; m_oitW = w; m_oitH = h;
    return true;
}

void SceneRenderer::DestroyOitTargets() {
    m_dev.Destroy(m_oitAccum); m_dev.Destroy(m_oitReveal);
    m_oitAccum = m_oitReveal = m_oitDepthOf = RenderTargetHandle{};
    m_oitW = m_oitH = 0;
}

// The colour pass's target (RGBA16F for the HDR chain, multisampled when asked) and, while the post chain runs, the RGBA8
// picture it writes (the one read back).
bool SceneRenderer::EnsureTargets(int w, int h, bool hdr, int samples, bool needOut) {
    if (!(m_colorTarget.Valid() && m_tw == w && m_th == h && m_tHdr == hdr && m_tSamples == samples)) {
        DestroyOitTargets();   // (they borrow its depth)
        m_dev.Destroy(m_colorTarget);
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.depth = true;
        d.colorFormat = hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
        d.readBack = !hdr;                     // an HDR frame is only ever read through the chain
        d.samples = (std::uint8_t)samples;
        m_colorTarget = m_dev.CreateRenderTarget(d);
        m_tw = w; m_th = h; m_tHdr = hdr; m_tSamples = samples;
        m_dev.Destroy(m_out);
        m_out = RenderTargetHandle{};
        if (!m_colorTarget.Valid()) return false;
    }
    if (needOut && !m_out.Valid()) {
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.depth = false; d.readBack = true;
        m_out = m_dev.CreateRenderTarget(d);
        if (!m_out.Valid()) return false;
    }
    return true;
}

// The spot / point / area lights' shadow tiles: one square depth atlas of ShadowPlan::kLocalGrid x kLocalGrid tiles.
bool SceneRenderer::EnsureLocalAtlas(int size) {
    if (m_local.Valid() && m_localSize == size) return true;
    m_dev.Destroy(m_local);
    RenderTargetDesc d;
    d.width = d.height = size;
    d.color = false; d.depth = true; d.depthSampled = true; d.depthFormat = TextureFormat::Depth24;
    m_local = m_dev.CreateRenderTarget(d);
    m_localSize = size;
    for (std::uint64_t& k : m_localKey) k = 0;   // a new atlas holds nothing yet
    return m_local.Valid();
}

bool SceneRenderer::EnsureDepthTarget(int w, int h) {
    if (m_depthRt.Valid() && m_dw == w && m_dh == h) return true;
    m_dev.Destroy(m_depthRt);
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = true; d.depth = true;
    m_depthRt = m_dev.CreateRenderTarget(d);
    m_dw = w; m_dh = h;
    return m_depthRt.Valid();
}

// The light masks (LightCookies::Store()) in one picture: 64 x 64 each, one row of the atlas per mask, the value in every
// channel; remade when the store changes size (the OpenGL renderer's mask atlas).
TextureHandle SceneRenderer::MaskAtlas() {
    const auto& st = LightCookies::Store();
    if (m_masks.Valid() && m_maskCount == st.size()) return m_masks;
    m_dev.Destroy(m_masks);
    const std::vector<std::uint8_t> px = LightMaskAtlas(kMaskRows);   // shared with the GL renderer
    TextureDesc td;
    td.width = 64; td.height = 64 * kMaskRows;
    td.sampler.clamp = true;
    m_masks = m_dev.CreateTexture(td, px.data());
    m_maskCount = st.size();
    return m_masks.Valid() ? m_masks : m_white;
}

// ---- GPU skinning ----------------------------------------------------------------------------------------------------

const SkinnedMesh* SceneRenderer::GpuSkin(GameObject* go, const Mesh& mesh, bool batched) const {
    if (batched || !go || !m_skinProg.Valid()) return nullptr;
    if (go->GetComponent<Character>() != nullptr) return nullptr;   // a Character deforms on the CPU
    const SkinnedMesh* skin = go->GetComponent<SkinnedMesh>();
    if (!skin || !skin->UsesGpuSkinning() || skin->palette.empty()) return nullptr;
    if (skin->palette.size() > m_dev.GetCaps().maxTransforms) return nullptr;
    if (skin->jointIdx.size() != mesh.vertices.size() || skin->jointWt.size() != mesh.vertices.size()) return nullptr;
    return skin;
}

bool SceneRenderer::BindSkinned(const SkinnedMesh& skin, const Mesh& mesh, const Mat4* pre) {
    SkinEntry& e = m_skinMeshes[&mesh];
    e.lastUse = m_frame;
    bool same = e.vb.Valid() && e.vp == mesh.vertices.data() && e.vn == mesh.vertices.size() &&
                e.tp == mesh.triangles.data() && e.tn == mesh.triangles.size() && e.bindVersion == skin.bindVersion;
    std::uint64_t sample = 0;
    if (same) { sample = meshhash::MeshSample(mesh); same = sample == e.sampleHash; }
    if (!same) {
        m_dev.Destroy(e.vb);
        e.vb = VertexBufferHandle{};
        // The bind pose expanded as for every mesh, then four joint indices and four weights per corner, in the same
        // triangle order (an index outside the palette reads joint 0 with no weight, as the GL renderer clamps it).
        ExpandMesh(mesh, m_scratch);
        const std::size_t corners = m_scratch.size() / kFloatsPerVertex;
        std::vector<float> out;
        out.reserve(corners * (kFloatsPerVertex + 8));
        const auto& T = mesh.triangles;
        const int nv = (int)mesh.vertices.size();
        const int maxJ = (int)skin.palette.size() - 1;
        std::size_t c = 0;
        for (std::size_t t = 0; t + 2 < T.size() && c < corners; t += 3) {
            const int tri[3] = {T[t], T[t + 1], T[t + 2]};
            bool ok = true;
            for (int k = 0; k < 3; ++k) ok = ok && tri[k] >= 0 && tri[k] < nv;
            if (!ok) continue;   // ExpandMesh skipped it too
            for (int k = 0; k < 3; ++k, ++c) {
                const float* v = &m_scratch[c * kFloatsPerVertex];
                out.insert(out.end(), v, v + kFloatsPerVertex);
                const auto& ji = skin.jointIdx[(std::size_t)tri[k]];
                const auto& jw = skin.jointWt[(std::size_t)tri[k]];
                for (int j = 0; j < 4; ++j) out.push_back((float)(ji[j] < 0 ? 0 : ji[j] > maxJ ? maxJ : ji[j]));
                for (int j = 0; j < 4; ++j) out.push_back(ji[j] < 0 || ji[j] > maxJ ? 0.0f : jw[j]);
            }
        }
        VertexLayout L = SceneVertexLayout();
        L.Add(Attrib::Indices, 4).Add(Attrib::Weight, 4);
        e.vertexCount = (std::uint32_t)(out.size() / (kFloatsPerVertex + 8));
        if (e.vertexCount) e.vb = m_dev.CreateVertexBuffer(L, out.data(), e.vertexCount);
        e.vp = mesh.vertices.data(); e.vn = mesh.vertices.size();
        e.tp = mesh.triangles.data(); e.tn = mesh.triangles.size();
        e.bindVersion = skin.bindVersion;
        e.sampleHash = sample ? sample : meshhash::MeshSample(mesh);
        ++m_stats.meshUploads;
    }
    if (!e.vb.Valid()) return false;
    m_dev.SetVertexBuffer(e.vb);
    const std::size_t n = skin.palette.size();
    m_jointScratch.resize(n * 16);
    for (std::size_t j = 0; j < n; ++j) {
        const Mat4 m = pre ? *pre * skin.palette[j] : skin.palette[j];
        std::memcpy(&m_jointScratch[j * 16], m.m, sizeof(float) * 16);
    }
    m_dev.SetTransform(m_jointScratch.data(), (std::uint16_t)n);
    return true;
}

TextureHandle SceneRenderer::TextureForCb(void* self, const std::string& name) {
    return static_cast<SceneRenderer*>(self)->TextureFor(name);
}

// The vertices of one item for the next draw: a cached static buffer, or this frame's expansion of a deformed mesh.
bool SceneRenderer::BindDrawGeometry(GameObject* go, const Mesh& mesh, bool batched, const MeshEntry** entry) {
    if (entry) *entry = nullptr;
    const bool dynamic = !batched && (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr);
    if (dynamic) {
        ExpandMesh(mesh, m_scratch);
        return !m_scratch.empty() && m_dev.SetTransientVertices(SceneVertexLayout(), m_scratch.data(),
                                                                 (std::uint32_t)(m_scratch.size() / kFloatsPerVertex));
    }
    const MeshEntry* e = MeshForStreamed(go, mesh);
    if (!e) return false;
    BindEntry(*e);
    if (entry) *entry = e;
    return true;
}

void SceneRenderer::BindEntry(const MeshEntry& e, std::uint32_t first, std::uint32_t count) {
    if (e.ib.Valid()) {
        m_dev.SetVertexBuffer(e.vb);
        m_dev.SetIndexBuffer(e.ib, first, count);
    } else {
        m_dev.SetVertexBuffer(e.vb, first, count);
    }
}

// One shadow view's casters. Copies of one static mesh go in one instanced draw (their matrices as per-instance data; the
// depth picture does not depend on the order); skinned, deformed and single casters draw one by one as before.
namespace {
// One caster of a shadow view by the rules DrawCasters and the shadow cache share: what every GPU renderer draws
// (visibility::Frame::ShadowCaster), inside a local light's range, not narrower than the cascade's `minDiameter`. Its
// mesh, or null; `tooSmall`: left out for being narrower.
// Round 11: a see-through caster (alpha under 1, or glass: transmission on a lit material). In a frame with the shadow
// tint maps it is drawn into those (what it lets through) and left out of the depth atlases and of the shadow rays.
bool SeeThroughCaster(const MeshRenderer& mr) {
    const bool unlit = mr.unlit || mr.shader == MeshRenderer::Shader::Unlit;
    return mr.Blended() || (mr.transmission > 0.0f && !unlit);
}
// The tests of one view on a caster of the frame's list (SceneRenderer::GatherCasters): the light's frustum
// (CulledByFrustum's test on the same sphere), the see-through rule, the local light's range and the cascade's narrowest
// caster. True when it is drawn there; `tooSmall`: left out for being narrower.
bool CasterInView(const SceneRenderer::FrameCaster& fc, const Frustum& lightFr, const LightSample* range, float minDiameter,
                  bool* tooSmall, bool tintFrame) {
    if (tooSmall) *tooSmall = false;
    if (fc.sphere && FrustumCullingEnabled() && !lightFr.SphereVisible(fc.c, fc.r * 1.01f + 1e-3f)) return false;
    if (tintFrame && fc.seeThrough) return false;   // (glass: the tint maps take it)
    if ((range || minDiameter > 0.0f) && fc.sphere) {
        if (range && !CasterInLightRange(*range, fc.c, fc.r)) return false;
        if (2.0f * fc.r < minDiameter) { if (tooSmall) *tooSmall = true; return false; }
    }
    return true;
}
} // namespace

void SceneRenderer::GatherCasters(const Scene& scene, const GameObject* ignore) {
    const visibility::Frame& vis = visibility::Current();
    m_frameCasters.clear();
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        const MeshRenderer* cmr = nullptr;
        const Mesh* mesh = vis.ShadowCasterAnyView(go, ignore, &cmr);   // the casters every GPU renderer draws
        if (!mesh) continue;
        FrameCaster fc;
        fc.go = go;
        fc.mesh = mesh;
        fc.mr = cmr;
        fc.model = go->transform->LocalToWorldMatrix();
        fc.sphere = ObjectWorldSphere(go, cmr, fc.c, fc.r);
        fc.deformed = go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr;
        fc.seeThrough = SeeThroughCaster(*cmr);
        m_frameCasters.push_back(fc);
    }
    m_stats.casterList = (std::uint32_t)m_frameCasters.size();
}

void SceneRenderer::DrawCasters(std::uint16_t view, const Scene& scene, const GameObject* ignore, const Mat4& lightVp,
                                const Mat4& toDevice, const LightSample* range, float minDiameter) {
    (void)scene; (void)ignore;   // (the frame's casters: GatherCasters)
    const Frustum lightFr = Frustum::FromVP(lightVp);
    RenderState st;
    st.colorWrite = false; st.alphaWrite = false;
    st.depth = RenderState::Depth::LessEqual;
    st.cull = RenderState::Cull::None;   // both faces: thin and open meshes still cast
    const bool instancing = m_instShadowProg.Valid();
    for (CasterBatch& b : m_casterBatches) b.models.clear();
    m_casterIndex.clear();
    std::size_t batchesUsed = 0;
    auto drawOne = [&](GameObject* go, const Mesh& mesh, const Mat4& casterModel) {
        const SkinnedMesh* skin = GpuSkin(go, mesh, false);
        if (skin ? !BindSkinned(*skin, mesh, &casterModel) : !BindDrawGeometry(go, mesh, false)) return;
        const Mat4 dmvp = skin ? toDevice * lightVp : toDevice * (lightVp * casterModel);
        m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
        m_dev.SetState(st);
        m_dev.Submit(view, skin ? m_skinShadowProg : m_shadowProg);
        ++m_stats.shadowDraws;
    };
    // Round 12: a cut-out caster (MeshRenderer::alphaCutoff) through shadow_cutout.okayshader: its picture's holes cast no
    // shadow. One draw each (no instancing). False: no cut-out program here (it casts its whole mesh, as before).
    auto drawCut = [&](GameObject* go, const Mesh& mesh, const Mat4& casterModel, const MeshRenderer& mr) -> bool {
        const SkinnedMesh* skin = GpuSkin(go, mesh, false);
        PassProgram& p = skin ? m_cutShadowSkinProg : m_cutShadowProg;
        if (!p.Valid()) return false;
        if (skin ? !BindSkinned(*skin, mesh, &casterModel) : !BindDrawGeometry(go, mesh, false)) return true;
        const Mat4 dmvp = skin ? toDevice * lightVp : toDevice * (lightVp * casterModel);
        p.Uniform("u_shadowMvp", dmvp.m);
        p.Prop("cutoff", std::min(mr.alphaCutoff, 1.0f));
        p.Prop("opacity", mr.color.a);
        p.Prop("tiling", mr.tiling.x, mr.tiling.y);
        p.Prop("texOffset", mr.texOffset.x, mr.texOffset.y);
        const TextureHandle pic = TextureFor(mr.texture);
        p.Texture("albedoMap", pic.Valid() ? pic : m_white, SamplerFor(pic, mr.texFilter == MeshRenderer::TexFilter::Pixel));
        p.Submit(view, st);
        ++m_stats.shadowDraws;
        ++m_stats.cutoutShadowDraws;
        return true;
    };
    for (const FrameCaster& fc : m_frameCasters) {
        GameObject* go = fc.go;
        if (m_cullActive && range == nullptr && fc.onGpu) continue;   // the GPU culls and draws it (GpuCastersDraw)
        ++m_stats.casterTests;
        bool tooSmall = false;
        if (!CasterInView(fc, lightFr, range, minDiameter, &tooSmall, m_tintFrame)) { if (tooSmall) ++m_stats.smallCastersSkipped; continue; }
        const Mesh* mesh = fc.mesh;
        ++m_stats.shadowCasters;
        const Mat4& casterModel = fc.model;
        if (fc.mr->CutOut() && drawCut(go, *mesh, casterModel, *fc.mr)) continue;
        const MeshEntry* e = (instancing && !fc.deformed) ? MeshFor(*mesh, false) : nullptr;
        if (!e) { drawOne(go, *mesh, casterModel); continue; }
        auto it = m_casterIndex.find(e);
        std::size_t k;
        if (it == m_casterIndex.end()) {
            k = batchesUsed++;
            if (k >= m_casterBatches.size()) m_casterBatches.emplace_back();
            m_casterBatches[k].entry = e;
            m_casterBatches[k].models.clear();
            m_casterIndex.emplace(e, k);
        } else {
            k = it->second;
        }
        m_casterBatches[k].models.insert(m_casterBatches[k].models.end(), casterModel.m, casterModel.m + 16);
    }
    for (std::size_t k = 0; k < batchesUsed; ++k) {
        const CasterBatch& b = m_casterBatches[k];
        const std::uint32_t n = (std::uint32_t)(b.models.size() / 16);
        if (n == 0) continue;
        if (n >= 2) {
            BindEntry(*b.entry);
            if (m_dev.SetTransientInstances(b.models.data(), n, 64)) {
                const Mat4 dvp = toDevice * lightVp;
                m_dev.SetUniform(m_uShadowDepthMvp, dvp.m);
                m_dev.SetState(st);
                m_dev.Submit(view, m_instShadowProg);
                ++m_stats.shadowDraws;
                ++m_stats.instancedDraws;
                m_stats.instances += n;
                continue;
            }
        }
        for (std::uint32_t i = 0; i < n; ++i) {   // one copy, or the frame's instance space ran out
            Mat4 model;
            std::memcpy(model.m, &b.models[(std::size_t)i * 16], sizeof model.m);
            BindEntry(*b.entry);
            const Mat4 dmvp = toDevice * (lightVp * model);
            m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
            m_dev.SetState(st);
            m_dev.Submit(view, m_shadowProg);
            ++m_stats.shadowDraws;
        }
    }
}

// The shadow cache's key of one view: everything DrawCasters (and the GPU culling of the same casters) would draw there,
// with the same tests, hashed (meshhash::Bytes, chained). A view whose key equals the one drawn last time holds the same
// depths already. A skinned or Character caster changes every frame without moving: such a view is never kept (0).
std::uint64_t SceneRenderer::ShadowViewKey(const Scene& scene, const GameObject* ignore, const Mat4& lightVp, const Mat4& toDevice,
                                           const LightSample* range, float minDiameter, std::uint64_t atlas) const {
    (void)scene;   // (the frame's casters: GatherCasters)
    const Frustum lightFr = Frustum::FromVP(lightVp);
    std::uint64_t h = meshhash::Bytes(lightVp.m, sizeof lightVp.m);
    h = meshhash::Bytes(toDevice.m, sizeof toDevice.m, h);
    h = meshhash::Bytes(&minDiameter, sizeof minDiameter, h);
    h = meshhash::Bytes(&atlas, sizeof atlas, h);
    h = meshhash::Bytes(&ignore, sizeof ignore, h);
    if (range) {
        const float r[4] = {range->pos.x, range->pos.y, range->pos.z, range->range};
        h = meshhash::Bytes(r, sizeof r, h);
    }
    for (const FrameCaster& fc : m_frameCasters) {
        if (!CasterInView(fc, lightFr, range, minDiameter, nullptr, m_tintFrame)) continue;
        if (fc.deformed) return 0;
        const Mesh* mesh = fc.mesh;
        const void* ids[4] = {fc.go, mesh, mesh->vertices.data(), mesh->triangles.data()};
        h = meshhash::Bytes(ids, sizeof ids, h);
        h = meshhash::Bytes(fc.model.m, sizeof fc.model.m, h);
        h = meshhash::Fold(h, SampleOf(*mesh));
        // Round 12: a cut-out caster's holes come from its picture and level (a change draws the view again).
        if (const MeshRenderer* cmr = fc.mr; cmr->CutOut()) {
            const float cut[6] = {cmr->alphaCutoff, cmr->color.a, cmr->tiling.x, cmr->tiling.y, cmr->texOffset.x, cmr->texOffset.y};
            h = meshhash::Bytes(cut, sizeof cut, h);
            h = meshhash::Fold(h, std::hash<std::string>{}(cmr->texture));
        }
    }
    return h | 1u;   // never 0 (0: nothing kept)
}

// ---- round 11: shadows from see-through things (shadow_tint.okayshader; docs/rendering/okay_renderer.md "Round 11") ----
void SceneRenderer::GatherTintCasters(const Scene& scene, const GameObject* ignore, bool cutouts) {
    m_tintCasters.clear();
    if (!m_tintFrame) return;
    const visibility::Frame& vis = visibility::Current();
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        const MeshRenderer* mr = nullptr;
        const Mesh* mesh = vis.SolidAnyView(go, ignore, &mr);
        if (!mesh || !mr->castShadows) continue;
        // Round 12: in a frame the rays may trace, a cut-out caster (leaves, a fence) is drawn here too, black where it is
        // solid: the shadow rays cannot read its picture, so they pass it (RayTracingPrepare) and the tint map holds its holes.
        const bool cut = cutouts && !SeeThroughCaster(*mr) && mr->CutOut();
        if (!SeeThroughCaster(*mr) && !cut) continue;
        // A Water's surface is not a caster here (lit WATER shades what is under it itself); a Decal's cut mesh is no surface.
        if (go->GetComponent<Water>() != nullptr || go->GetComponent<Decal>() != nullptr) continue;
        TintCaster c{go, mesh, mr, Vec3{0, 0, 0}, 0.0f, cut};
        if (!ObjectWorldSphere(go, mr, c.centre, c.radius)) c.radius = 0.0f;
        m_tintCasters.push_back(c);
        if (cut) ++m_stats.cutoutTintCasters;
    }
    m_stats.tintCasters = (std::uint32_t)m_tintCasters.size();
}

// The cut-out casters' entries out of the frame's tint casters (a frame that did not trace after all: the depth atlases
// hold their holes).
void SceneRenderer::DropTintCutouts() {
    m_tintCasters.erase(std::remove_if(m_tintCasters.begin(), m_tintCasters.end(), [](const TintCaster& c) { return c.cutout; }),
                        m_tintCasters.end());
    m_stats.tintCasters = (std::uint32_t)m_tintCasters.size();
    m_stats.cutoutTintCasters = 0;
}

bool SceneRenderer::TintCasterInRange(const LightSample& light) const {
    for (const TintCaster& c : m_tintCasters)
        if (c.radius <= 0.0f || CasterInLightRange(light, c.centre, c.radius)) return true;
    return false;
}

std::uint32_t SceneRenderer::DrawShadowTint(std::uint16_t view, const Mat4& lightVp, const Mat4& tileToDevice, const Mat4& toMap,
                                            const float atlas[4], float halfTexel, TextureHandle depth, const LightSample* range) {
    const Frustum lightFr = Frustum::FromVP(lightVp);
    const Mat4 clip = tileToDevice * lightVp;
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;          // every face the light crosses filters it once
    // The map times what this face lets through; its alpha keeps the nearest face's 1 - depth (round 14: a see-through
    // receiver behind it takes the tint, shadow_tint.okayshader).
    st.blend = RenderState::Blend::MultiplyMax;
    SamplerDesc depthCompare;
    depthCompare.clamp = true; depthCompare.linear = true; depthCompare.compareLessEqual = true;
    std::uint32_t draws = 0;
    for (const TintCaster& c : m_tintCasters) {
        // Round 12: a cut-out caster is in a lamp's depth tile with its holes (DrawCasters' shadow_cutout draw); only the
        // traced sun needs it here.
        if (c.cutout && range) continue;
        if (c.radius > 0.0f) {
            if (range && !CasterInLightRange(*range, c.centre, c.radius)) continue;
            if (!lightFr.SphereVisible(c.centre, c.radius * 1.01f + 1e-3f)) continue;
        }
        const MeshRenderer& mr = *c.mr;
        const SkinnedMesh* skin = GpuSkin(c.go, *c.mesh, false);
        PassProgram& prog = skin ? m_tintSkinProg : m_tintProg;
        if (!prog.Valid()) continue;
        const Mat4 model = c.go->transform->LocalToWorldMatrix();
        if (skin ? !BindSkinned(*skin, *c.mesh, &model) : !BindDrawGeometry(c.go, *c.mesh, false)) continue;
        // What one crossing lets through (Pbr.hpp ShadowTransmittance); a glass's own colour only where it is lit glass.
        const bool unlit = mr.unlit || mr.shader == MeshRenderer::Shader::Unlit;
        const float rgb[3] = {mr.color.r, mr.color.g, mr.color.b};
        const float att[3] = {mr.attenuationColor.r, mr.attenuationColor.g, mr.attenuationColor.b};
        float add[4] = {0, 0, 0, 0}, mul[4] = {0, 0, 0, 0};
        if (!c.cutout)   // (a cut-out caster lets nothing through where it is solid)
            pbr::ShadowTransmittance(rgb, mr.color.a, unlit ? 0.0f : mr.transmission, mr.ior, att, mr.attenuationDistance, mr.thickness, add, mul);
        const TextureHandle pic = (mr.shader == MeshRenderer::Shader::Custom && !c.cutout) ? TextureHandle{} : TextureFor(mr.texture);
        add[3] = pic.Valid() ? 1.0f : 0.0f;
        // Round 12: a see-through caster that is not glass, with a picture: the picture's alpha counts too (leaves on a
        // blended card cast their shape); u_stMul then carries its colour.
        const bool byPicture = !c.cutout && pic.Valid() && !(mr.transmission > 0.0f && !unlit);
        if (byPicture) { mul[0] = rgb[0]; mul[1] = rgb[1]; mul[2] = rgb[2]; }
        prog.Uniform4("u_stCut", c.cutout ? std::min(mr.alphaCutoff, 1.0f) : 0.0f, mr.color.a, byPicture ? 1.0f : 0.0f);
        prog.Uniform("u_stModel", model.m);
        prog.Uniform("u_stClip", clip.m);
        prog.Uniform("u_stMap", toMap.m);
        prog.Uniform("u_stAtlas", atlas);
        prog.Uniform("u_stAdd", add);
        prog.Uniform("u_stMul", mul);
        // The depth bias: a see-through face lying on an opaque one still counts as in front of it.
        prog.Uniform4("u_stInfo", 0.0005f, halfTexel);
        prog.Uniform4("u_stUv", mr.tiling.x, mr.tiling.y, mr.texOffset.x, mr.texOffset.y);
        // Bound right before each submit (bgfx forgets a draw's textures after it; Direct3D 11 would read nothing).
        prog.Texture("albedoMap", pic.Valid() ? pic : m_white, SamplerFor(pic, mr.texFilter == MeshRenderer::TexFilter::Pixel));
        prog.Texture("depthMap", depth, depthCompare);
        prog.Submit(view, st);
        ++draws;
    }
    return draws;
}

// Start afresh in time (SceneRenderer.hpp): every view's history forgotten, the frame-by-frame sequences from their start.
void SceneRenderer::RestartHistory() {
    for (int i = 0; i < ScreenEffects::kViews; ++i) {
        m_views[i] = ViewState{};
        m_screenFx.ResetHistory(i);
        m_post.ResetAoHistory(i);
        m_post.ResetExposure(i);
    }
    m_ssHistValid = false;    // the contact shadows' history
    m_rtHistValid = false;    // the ray tracing's temporal denoise
    m_giReset = true;         // the ray-traced probes: every probe "never updated"
    m_giNext = 0;
    m_giTurn = 0;
    m_earlyDistKey = 0;          // the kept full-size distance picture (OpaqueDistanceKey)
    m_sequenceStart = m_frame;   // the jitter cycle and the noise's turns from their start (SequenceFrame)
}

// The full-size distance picture's key: what DrawLinearDepth(.., skipWater) would draw there, hashed as ShadowViewKey does.
// Each item's mesh must be on the device already (its link's entry; a mesh waiting for its upload, or drawn from the CPU
// every frame, gives 0), and its link's last change frame is in the key, so a mesh refilled in place is drawn again.
std::uint64_t SceneRenderer::OpaqueDistanceKey(const Mat4& vp, const Vec3& eye, int w, int h) const {
    std::uint64_t k = meshhash::Bytes(vp.m, sizeof vp.m);
    const float e[3] = {eye.x, eye.y, eye.z};
    const std::uint64_t target[3] = {(std::uint64_t)m_fogDepthRt.id, (std::uint64_t)w, (std::uint64_t)h};
    k = meshhash::Bytes(e, sizeof e, k);
    k = meshhash::Bytes(target, sizeof target, k);
    for (const visibility::Item& it : visibility::Current().items) {
        const GameObject* go = it.go;
        const MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh || mr->wireframe || mr->Blended()) continue;   // DrawOpaqueItems' own tests
        if (!it.batched && (go->GetComponent<Decal>() != nullptr || go->GetComponent<Water>() != nullptr)) continue;
        if (it.mesh->vertices.empty() || it.mesh->triangles.size() < 3) continue;
        if (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr) return 0;
        const auto l = m_meshLinks.find(it.mesh);
        if (l == m_meshLinks.end() || !l->second.entry || !l->second.entry->vertexCount) return 0;
        const void* ids[3] = {go, it.mesh, l->second.entry};
        k = meshhash::Bytes(ids, sizeof ids, k);
        k = meshhash::Bytes(it.model.m, sizeof it.model.m, k);
        k = meshhash::Bytes(&l->second.changedFrame, sizeof l->second.changedFrame, k);
        k = meshhash::Fold(k, SampleOf(*it.mesh));
        if (mr->CutOut()) {   // round 12: its holes come from its picture and level
            const float cut[6] = {mr->alphaCutoff, mr->color.a, mr->tiling.x, mr->tiling.y, mr->texOffset.x, mr->texOffset.y};
            k = meshhash::Bytes(cut, sizeof cut, k);
            k = meshhash::Fold(k, std::hash<std::string>{}(mr->texture));
        }
    }
    return k | 1u;   // never 0
}

// Opaque meshes as packed linear distance at half size (the post chain's ambient occlusion and depth of field read it),
// the OpenGL renderer's DrawLinearDepth: transparent and wireframe materials are left out; the far plane is "no occlusion".
// The view slot of this frame's camera: the slot of the same size whose last view-projection is close to this one (a
// camera moves a little between its frames; the editor's Scene and Game cameras differ a lot), else the least recently
// used slot, started afresh (its TAA history and matrices forgotten).
bool SceneRenderer::SameView(const Mat4& a, const Mat4& b, float* distance) {
    float d = 0.0f;
    bool close = true;
    for (int k = 0; k < 16; ++k) {
        const float diff = std::fabs(a.m[k] - b.m[k]);
        if (!(diff <= 0.25f * (1.0f + std::fabs(b.m[k])))) close = false;
        d += diff;
    }
    if (distance) *distance = d;
    return close;
}

int SceneRenderer::FindViewSlot(const Mat4& vp, int w, int h) const {
    int best = -1;
    float bestD = 1e30f;
    for (int i = 0; i < ScreenEffects::kViews; ++i) {
        const ViewState& v = m_views[i];
        if (!v.lastFrame || v.w != w || v.h != h) continue;
        float d = 0.0f;
        if (SameView(v.vp, vp, &d) && d < bestD) { bestD = d; best = i; }
    }
    return best;
}

int SceneRenderer::PickViewSlot(const Mat4& vp, int w, int h) {
    const int found = FindViewSlot(vp, w, h);
    if (found >= 0) return found;
    int old = 0;
    for (int i = 1; i < ScreenEffects::kViews; ++i) if (m_views[i].lastFrame < m_views[old].lastFrame) old = i;
    m_views[old] = ViewState{};
    m_screenFx.ResetHistory(old);
    m_post.ResetAoHistory(old);
    m_post.ResetExposure(old);   // a new camera does not start from the last one's adapted exposure
    return old;
}

// An opaque item of the frame for a pass that draws only the opaque meshes (linear depth, motion, surface): skips
// transparent, wireframe and empty ones, picks `plain` or (GPU-skinned) `skinned` and binds the geometry. Null: skip it.
PassProgram* SceneRenderer::BindOpaqueItem(const visibility::Item& it, PassProgram& plain, PassProgram& skinned, bool seeThrough) {
    GameObject* go = it.go;
    MeshRenderer* mr = it.mr;
    if (!go || !mr || !it.mesh || mr->wireframe || mr->Blended() != seeThrough) return nullptr;
    const Mesh& mesh = *it.mesh;
    if (mesh.vertices.empty() || mesh.triangles.size() < 3) return nullptr;
    const SkinnedMesh* skin = GpuSkin(go, mesh, it.batched);
    PassProgram& prog = skin ? skinned : plain;
    if (!prog.Valid()) return nullptr;
    if (skin ? !BindSkinned(*skin, mesh, &it.model) : !BindDrawGeometry(go, mesh, it.batched)) return nullptr;
    return &prog;
}

// ---- round 12: cut-out materials (MeshRenderer::alphaCutoff; docs/rendering/okay_renderer.md "Round 12") ----
// The CUTOUT variant of an opaque meshes' pass program (lineardepth, motion, raytrace: their CUTOUT define), made from it on
// first use and again whenever it was rebuilt. Null where the program has no such variant or it could not be built.
PassProgram* SceneRenderer::CutVariantOf(PassProgram& base) {
    if (!base.Valid()) return nullptr;
    const std::string& name = base.Builtin();
    if (name != "lineardepth" && name != "motion" && name != "raytrace") return nullptr;
    CutVariant& v = m_cutVariants[&base];
    if (v.baseGeneration != base.Generation()) {
        v.baseGeneration = base.Generation();
        if (!v.prog) v.prog = std::make_unique<PassProgram>();
        v.failed = !v.prog->BuildVariant(m_dev, base, "CUTOUT", 1.0f);
        if (v.failed) Log::Warning("[OkayRenderer] cut-out variant of ", name, ": ", v.prog->Error(), " (cut-out materials drawn whole there)");
    }
    return v.failed ? nullptr : v.prog.get();
}

void SceneRenderer::BindCutout(PassProgram& p, const MeshRenderer& mr) {
    const TextureHandle pic = TextureFor(mr.texture);
    p.Uniform4("u_cut", std::min(mr.alphaCutoff, 1.0f), mr.color.a);
    p.Uniform4("u_cutUv", mr.tiling.x, mr.tiling.y, mr.texOffset.x, mr.texOffset.y);
    p.Texture("cutMap", pic.Valid() ? pic : m_white, SamplerFor(pic, mr.texFilter == MeshRenderer::TexFilter::Pixel));
}

// Before anything of the frame is submitted (making a program runs a device frame): the cut-out shadow programs and the
// CUTOUT variants of the pass programs made so far, when the scene has a cut-out material.
void SceneRenderer::PrepareCutouts(const Scene& scene) {
    bool any = false;
    for (const auto& up : scene.Objects()) {
        const GameObject* go = up.get();
        const MeshRenderer* mr = go && go->ActiveInHierarchy() ? go->GetComponent<MeshRenderer>() : nullptr;
        if (mr && mr->enabled && mr->CutOut()) { any = true; break; }
    }
    if (!any) return;
    if (!m_cutShadowTried) {
        m_cutShadowTried = true;
        if (!m_cutShadowProg.Build(m_dev, "shadow_cutout"))
            Log::Warning("[OkayRenderer] cut-out shadows: ", m_cutShadowProg.Error(), " (cut-out materials cast their whole shape)");
        else if (m_skinShadowProg.Valid() && !m_cutShadowSkinProg.Build(m_dev, "shadow_cutout", std::string(), {{"SKINNED", 1.0f}}))
            Log::Warning("[OkayRenderer] skinned cut-out shadows: ", m_cutShadowSkinProg.Error());
    }
    for (PassProgram* p : {&m_depthProg, &m_motionProg[0], &m_motionProg[1], &m_motionProg[2], &m_motionProg[3], &m_motionProg[4], &m_rtShadowProg, &m_rtReflectProg,
                           &m_rtLocalProg,
                           // round 13: the skinned programs' CUTOUT variants (a GPU-skinned cut-out mesh)
                           &m_skinDepthProg, &m_motionSkinProg[0], &m_motionSkinProg[1], &m_motionSkinProg[2], &m_motionSkinProg[3],
                           &m_motionSkinProg[4], &m_rtShadowSkin, &m_rtReflectSkin, &m_rtLocalSkin})
        CutVariantOf(*p);
}

// A mesh deformed on the CPU (a CPU-skinned rig: dual quaternion, or more joints than the GPU path takes; a Character) in
// the motion pass: its corners as this frame expands them, each with its world position of last frame (this view's
// record; the same corner count is the same mesh), so the motion is the vertices' own. False: not such an item (the
// ordinary path draws it). `water`: a Water's surface (its mesh moved by the waves every frame, and by its object), drawn
// the same way into the motion picture just before TAA (see Draw).
bool SceneRenderer::DrawDeformedMotion(std::uint16_t view, const visibility::Item& it, const Mat4& jitDevice, const Mat4& vp,
                                       const Mat4& prevVp, const Vec3& eye, bool water) {
    GameObject* go = it.go;
    MeshRenderer* mr = it.mr;
    if (!m_motionDeformProg.Valid() || it.batched || !go || !mr || !it.mesh || mr->wireframe || (!water && mr->Blended())) return false;
    if (!water) {   // (a Character or SkinnedMesh on it: the frame's item facts, when `it` is one of this frame's items)
        const auto& items = visibility::Current().items;
        const std::uintptr_t at = (std::uintptr_t)&it, first = (std::uintptr_t)items.data();
        const std::size_t k = at >= first ? (std::size_t)((at - first) / sizeof(visibility::Item)) : items.size();
        const bool deformed = k < items.size() && &items[k] == &it ? (ItemFacts()[k] & kItemDeformed) != 0
                              : (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr);
        if (!deformed) return false;
    }
    const Mesh& mesh = *it.mesh;
    if (mesh.vertices.empty() || mesh.triangles.size() < 3 || GpuSkin(go, mesh, it.batched) != nullptr) return false;
    ExpandMesh(mesh, m_scratch);
    const std::size_t corners = m_scratch.size() / kFloatsPerVertex;
    if (corners == 0) return true;
    ViewState& vs = m_views[m_viewSlot];
    std::vector<float> world(corners * 3);
    for (std::size_t c = 0; c < corners; ++c) {
        const float* v = &m_scratch[c * kFloatsPerVertex];
        const Vec4 w = it.model * Vec4{v[0], v[1], v[2], 1.0f};
        world[c * 3 + 0] = w.x; world[c * 3 + 1] = w.y; world[c * 3 + 2] = w.z;
    }
    auto f = vs.corners.find(go);
    const bool havePrev = f != vs.corners.end() && f->second.frame == vs.lastFrame && f->second.world.size() == world.size();
    const std::vector<float>& prev = havePrev ? f->second.world : world;
    // Round 8: a Water's look (lit WATER shades its waves per pixel at each point's rest place) travels with its waves'
    // pattern, not with its corners' heave: the point now at local p showed, last frame, at p - v dt (v the pattern's best
    // single velocity, waves::PatternFlow; dt the water time between the frames), carried by last frame's model matrix.
    // Mixed with the corners' own last positions by how much of the pattern that one velocity explains (its coherence: 1
    // for one wave, where it is exact; a sea running every way keeps more of the heave).
    const Water* wt = water ? go->GetComponent<Water>() : nullptr;
    const float waterTime = wt ? wt->WaveTime() : 0.0f;
    float pat = 0.0f, pdx = 0.0f, pdz = 0.0f;
    Mat4 prevFromCur;
    if (wt && havePrev && m_screenSettings.water.patternMotion) {
        const waves::PatternFlow pf = wt->PatternFlowNow();
        const float dt = waterTime - f->second.waterTime;
        if (pf.coherence > 0.0f && std::isfinite(dt) && std::fabs(dt) < 1.0f) {
            pat = pf.coherence;
            pdx = pf.vx * dt; pdz = pf.vz * dt;
            prevFromCur = f->second.model * it.model.Inverse();
            ++m_stats.waterPatternMotion;
        }
    }
    std::vector<float> data(corners * 9);
    for (std::size_t c = 0; c < corners; ++c) {
        const float* v = &m_scratch[c * kFloatsPerVertex];
        for (int k = 0; k < 6; ++k) data[c * 9 + (std::size_t)k] = v[k];   // position, normal
        float* o = &data[c * 9 + 6];
        for (int k = 0; k < 3; ++k) o[k] = prev[c * 3 + (std::size_t)k];
        if (pat > 0.0f) {
            // Last frame's model applied to (local - pattern shift) = prevFromCur * world - prevModel's 3 x 3 * shift.
            const Vec4 pw = prevFromCur * Vec4{world[c * 3 + 0], world[c * 3 + 1], world[c * 3 + 2], 1.0f};
            const Vec4 sh = f->second.model * Vec4{pdx, 0.0f, pdz, 0.0f};
            const float px[3] = {pw.x - sh.x, pw.y - sh.y, pw.z - sh.z};
            for (int k = 0; k < 3; ++k) o[k] += (px[k] - o[k]) * pat;
        }
    }
    VertexLayout L;
    L.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::TexCoord1, 3);
    if (!m_dev.SetTransientVertices(L, data.data(), (std::uint32_t)corners)) return true;
    PassProgram& prog = m_motionDeformProg;
    const Mat4 id;
    prog.Uniform("u_mJitViewProj", jitDevice.m);
    prog.Uniform("u_mViewProj", vp.m);
    prog.Uniform("u_mPrevViewProj", prevVp.m);
    prog.Uniform("u_mModel", it.model.m);
    prog.Uniform("u_mPrevFromCur", id.m);
    prog.Uniform4("u_mEye", eye.x, eye.y, eye.z, 0.0f);
    prog.Uniform4("u_mMat", 0.0f, 0.0f, 0.0f, 0.0f);   // a surface (w -1 marks the sky: DrawSkyMotion)
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.cull = RenderState::Cull::None;
    prog.Submit(view, st);
    ViewState::PrevCorners& rec = vs.corners[go];
    rec.world = std::move(world);
    rec.frame = m_frame;
    rec.model = it.model;
    rec.waterTime = waterTime;
    return true;
}

// Round 8: the sky's motion. Where the motion pass drew nothing, the sky: a quad over the whole view just inside the far
// plane (its corners on the frustum's far corners, 0.999 of the way from the eye), each corner's last-frame place the same
// offset from last frame's eye. So the sky moves on screen by the camera's turning only (a point infinitely far does not
// shift when the camera moves; at its offset from the eye the projection is that of the direction alone), and the
// interpolated motion is exact per pixel (the corners' last places map to last frame's clip space linearly). Depth-tested
// against the opaque scene's motion depth, so it fills only the empty pixels. Alpha 0.25 (motion.okayshader, u_mMat.w -1):
// below every reader's 0.5 "a surface is here" test (AO, SSR, the contact shadows' history), above TAA's and motion blur's
// 0.1 "this pixel moves" test.
void SceneRenderer::DrawSkyMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp, const Vec3& eye,
                                  const Vec3& prevEye) {
    if (!m_motionDeformProg.Valid()) return;
    const Mat4 inv = vp.Inverse();
    float data[6 * 9];
    static const float kXY[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (int c = 0; c < 6; ++c) {
        // The far plane's corner (OpenGL clip: z = 1), a little past the view's edge so the jittered quad still covers it.
        Vec4 q = inv * Vec4{kXY[c][0] * 1.05f, kXY[c][1] * 1.05f, 1.0f, 1.0f};
        if (std::fabs(q.w) < 1e-12f) return;
        const Vec3 farPt{q.x / q.w, q.y / q.w, q.z / q.w};
        const Vec3 off = (farPt - eye) * 0.999f;
        const Vec3 cur = eye + off, prev = prevEye + off;
        float* d = &data[c * 9];
        d[0] = cur.x; d[1] = cur.y; d[2] = cur.z;
        d[3] = 0.0f; d[4] = 1.0f; d[5] = 0.0f;
        d[6] = prev.x; d[7] = prev.y; d[8] = prev.z;
    }
    VertexLayout L;
    L.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::TexCoord1, 3);
    if (!m_dev.SetTransientVertices(L, data, 6)) return;
    PassProgram& prog = m_motionDeformProg;
    const Mat4 id;
    prog.Uniform("u_mJitViewProj", jitDevice.m);
    prog.Uniform("u_mViewProj", vp.m);
    prog.Uniform("u_mPrevViewProj", prevVp.m);
    prog.Uniform("u_mModel", id.m);
    prog.Uniform("u_mPrevFromCur", id.m);
    prog.Uniform4("u_mEye", eye.x, eye.y, eye.z, 0.0f);
    prog.Uniform4("u_mMat", 0.0f, 0.0f, 0.0f, -1.0f);
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    prog.Submit(view, st);
    m_stats.skyMotion = true;
}

// The motion pass (mode 0: screen motion and distance) or the surface pass (mode 1: normal and how much it mirrors) of
// the opaque items, into the screen effects' targets (motion.okayshader). Rasterized with the jittered matrix; the motion
// from this and the last frame's matrices without the jitter, and each object's last model matrix (skinned objects: the
// object's motion only).
void SceneRenderer::DrawMotion(std::uint16_t view, int mode, const Mat4& jitteredVp, const Mat4& vp, const Vec3& eye, int w, int h) {
    ViewDesc v;
    v.target = mode == 0 ? m_screenFx.Motion() : mode == 1 ? m_screenFx.Surface() : mode == 2 ? m_screenFx.Weight() :
               mode == 3 ? m_screenFx.SubsurfaceWidths() : m_screenFx.Albedo();
    v.width = w; v.height = h;
    v.clearColor = true;   // alpha 0: no surface
    v.clearDepth = true;
    m_dev.SetView(view, v);
    const Caps& caps = m_dev.GetCaps();
    const Mat4 jit = DeviceClip(jitteredVp, caps);
    ViewState& vs = m_views[m_viewSlot];
    const Mat4 prevVp = vs.lastFrame ? vs.vp : vp;
    const std::vector<visibility::Item>& items = visibility::Current().items;
    // Each item's own motion (mode 0), found once: world now -> world last frame, from the model matrix this view drew
    // it with last frame. The identity for an object that did not move (the same matrix, bit for bit: no inverse is
    // worked out for it, and copies of its mesh can share an instanced draw), is first seen, or is a batch.
    m_motionDone.assign(items.size(), 0);   // 0: not asked yet, 1: did not move, 2: moved
    m_motionPrev.resize(items.size());
    auto motionOf = [&](const visibility::Item& it) -> const Mat4& {
        const std::size_t k = (std::size_t)(&it - items.data());
        if (m_motionDone[k]) return m_motionPrev[k];
        m_motionDone[k] = 1;
        m_motionPrev[k] = Mat4();
        if (mode == 0 && !it.batched) {
            auto pm = vs.models.find(it.go);
            if (pm == vs.models.end()) {
                vs.models.emplace(it.go, PrevModel{it.model, m_frame});
            } else {
                if (pm->second.frame == vs.lastFrame && std::memcmp(pm->second.model.m, it.model.m, sizeof it.model.m) != 0) {
                    m_motionPrev[k] = pm->second.model * it.model.Inverse();
                    m_motionDone[k] = 2;
                }
                pm->second = PrevModel{it.model, m_frame};
            }
        }
        return m_motionPrev[k];
    };
    // Mode 1's roughness and mode 2's reflected share, by lit's rules (Pbr.hpp): the material's roughness, else from the
    // shininess; the non-metal F0 from specular and reflectivity; none when unlit or a custom surface.
    auto lin = [&](float c) { return m_tHdr ? std::pow(std::max(c, 0.0f), 2.2f) : c; };
    auto materialOf = [&](const MeshRenderer* mr, float mat[4], float base[4]) {
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit || mr->shader == MeshRenderer::Shader::Custom;
        const float rough = mr->roughness >= 0.0f ? std::max(pbr::kMinRoughness, std::min(mr->roughness, 1.0f))
                                                  : pbr::RoughnessFromShininess(mr->shininess);
        const float metal = std::min(std::max(mr->metallic, 0.0f), 1.0f);
        const float f0d = unlit ? 0.0f : pbr::DielectricF0(mr->specular, mr->reflectivity);
        // The fade: a rough surface's reflection is blurred by SSR (ssr.okayshader), so only the roughest fade out.
        mat[0] = f0d; mat[1] = 1.0f - 0.7f * rough * rough; mat[2] = unlit ? 0.0f : metal; mat[3] = rough;
        base[0] = lin(mr->color.r); base[1] = lin(mr->color.g); base[2] = lin(mr->color.b); base[3] = 1.0f;
    };
    // Mode 3 (round 13): each colour's spread under the surface (Light Spread x Subsurface x Subsurface Colour, metres).
    auto subsurfaceOf = [&](const MeshRenderer* mr, float sw[4]) {
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit || mr->shader == MeshRenderer::Shader::Custom;
        const float k = unlit ? 0.0f : std::min(std::max(mr->subsurface, 0.0f), 1.0f) * std::min(std::max(mr->subsurfaceRadius, 0.0f), 0.5f);
        sw[0] = k * std::max(mr->subsurfaceColor.r, 0.0f); sw[1] = k * std::max(mr->subsurfaceColor.g, 0.0f);
        sw[2] = k * std::max(mr->subsurfaceColor.b, 0.0f); sw[3] = 0.0f;
    };
    float lt[4] = {0, 0, 0, 0}, lm[4], lp[4];
    if (mode == 2) m_lightData.Rects(lt, lm, lp);
    const auto pick = [&](const visibility::Item& it) {
        return !(mode == 0 && DrawDeformedMotion(view, it, jit, vp, prevVp, eye));   // a CPU-deformed mesh: its own draw
    };
    const auto set = [&](PassProgram& prog, const visibility::Item& it) {
        // (also the skinned program's CUTOUT variant, round 13: a GPU-skinned cut-out mesh)
        const auto cv = m_cutVariants.find(&m_motionSkinProg[mode]);
        if (&prog == &m_motionSkinProg[mode] || (cv != m_cutVariants.end() && cv->second.prog && &prog == cv->second.prog.get())) {
            // GPU skinned: BindSkinned left this frame's joint matrices (object -> world) in m_jointScratch; last frame's
            // come from this view's record (none or another rig: this frame's, so the skin has no motion of its own).
            const std::size_t n = std::min<std::size_t>(m_jointScratch.size() / 16, 32);
            const ViewState::PrevJoints* pj = nullptr;
            auto f = vs.joints.find(it.go);
            if (f != vs.joints.end() && f->second.frame == vs.lastFrame && f->second.m.size() == m_jointScratch.size()) pj = &f->second;
            prog.Uniform("u_mPrevJoints", pj ? pj->m.data() : m_jointScratch.data(), (std::uint16_t)n);
            if (mode == 0) { ViewState::PrevJoints& rec = vs.joints[it.go]; rec.m = m_jointScratch; rec.frame = m_frame; }
        }
        prog.Uniform("u_mJitViewProj", jit.m);
        prog.Uniform("u_mViewProj", vp.m);
        prog.Uniform("u_mPrevViewProj", prevVp.m);
        prog.Uniform("u_mModel", it.model.m);
        prog.Uniform("u_mPrevFromCur", motionOf(it).m);
        prog.Uniform4("u_mEye", eye.x, eye.y, eye.z, 0.0f);
        float mat[4], base[4];
        materialOf(it.mr, mat, base);
        prog.Uniform("u_mMat", mat);
        if (mode == 2) {
            prog.Uniform("u_ldTable", lt);
            SamplerDesc ls; ls.clamp = true; ls.linear = true;
            prog.Texture("lightData", m_lightData.Texture().Valid() ? m_lightData.Texture() : m_white, ls);
        }
        prog.Uniform("u_mBase", base);
        if (mode == 3) { float sw[4]; subsurfaceOf(it.mr, sw); prog.Uniform("u_mSss", sw); }
        if (mode == 4) {   // the diffuse colour: the material colour and its colour picture, as lit reads them
            const MeshRenderer* mr = it.mr;
            prog.Uniform4("u_mAlbedo", mr->color.r, mr->color.g, mr->color.b, m_tHdr ? 1.0f : 0.0f);
            const TextureHandle pic = TextureFor(mr->texture);
            prog.Uniform4("u_cutUv", mr->tiling.x, mr->tiling.y, mr->texOffset.x, mr->texOffset.y);
            prog.Texture("cutMap", pic.Valid() ? pic : m_white, SamplerFor(pic, mr->texFilter == MeshRenderer::TexFilter::Pixel));
        }
    };
    // Copies of one static mesh share an instanced draw when the values `set` gives besides the matrix are equal: the
    // motion pass's copies must not have moved (one u_mPrevFromCur, the identity), the surface pass reads the roughness,
    // the reflection-weight pass the whole material.
    const std::function<bool(const visibility::Item&, PassKey&)> key = [&](const visibility::Item& it, PassKey& k) {
        if (mode == 0) { motionOf(it); return m_motionDone[(std::size_t)(&it - items.data())] == 1; }
        float mat[4], base[4];
        materialOf(it.mr, mat, base);
        if (mode == 1) { k[0] = mat[3]; return true; }
        if (mode == 3) { float sw[4]; subsurfaceOf(it.mr, sw); for (int i = 0; i < 4; ++i) k[(std::size_t)i] = sw[i]; return true; }
        if (mode == 4) {
            const MeshRenderer* mr = it.mr;
            k = {mr->color.r, mr->color.g, mr->color.b, mat[2], mr->tiling.x, mr->tiling.y, mr->texOffset.x + 7.0f * mr->texOffset.y,
                 (float)TextureFor(mr->texture).id};
            return true;
        }
        for (int i = 0; i < 4; ++i) { k[(std::size_t)i] = mat[i]; k[(std::size_t)i + 4] = base[i]; }
        return true;
    };
    DrawOpaqueItems(view, m_motionProg[mode], m_motionSkinProg[mode], pick, set, &m_motionInstProg[mode], false, &m_stats.motionDraws,
                    &m_stats.motionInstancedDraws, false, &key);
    // Round 12: the moving particles' own motion (particles.okayshader MOTION), over the meshes'.
    if (mode == 0 && m_frameScene && m_drawParticles && m_particlesOk && m_screenSettings.particleMotion && !m_bakingProbe)
        m_stats.particleMotionBatches = (std::uint32_t)m_particles.DrawMotion(view, *m_frameScene, jit, vp, prevVp, eye, m_frameIgnore,
                                                                              &SceneRenderer::TextureForCb, this);
    if (mode == 0 && vs.lastFrame && m_screenSettings.skyMotion) DrawSkyMotion(view, jit, vp, prevVp, eye, vs.eye);
    // Round 13: the clouds' own drift (and their parallax) over the sky's motion where they cover it.
    if (mode == 0 && vs.lastFrame && m_screenSettings.cloudMotion && m_stats.clouds)
        m_stats.cloudMotion = m_sky.DrawCloudsMotion(view, jit, vp, prevVp);
}

void SceneRenderer::DrawLinearDepth(std::uint16_t view, RenderTargetHandle target, const Mat4& vp, const Vec3& eye, int w, int h,
                                    float minScreen, bool skipWater, bool onlyWater) {
    if (target.id == m_fogDepthRt.id) m_earlyDistKey = 0;   // what it held is gone (the early path records its key after this)
    ViewDesc v;
    v.target = target;
    v.width = w; v.height = h;
    v.clearColor = true; v.clear[0] = 1.0f; v.clear[1] = 1.0f; v.clear[2] = 0.0f; v.clear[3] = 1.0f;
    v.clearDepth = true;
    m_dev.SetView(view, v);
    const Caps& caps = m_dev.GetCaps();
    const float tanHalf = std::tan(0.5f * visibility::RenderViewFovY() * 3.14159265f / 180.0f);
    const Mat4 clipVp = DeviceClip(vp, caps);
    auto pick = [&](const visibility::Item& it) {
        if (minScreen > 0.0f) {   // occluders only: the bounding sphere covers at least minScreen of the view height
            if (it.box.IsEmpty()) return false;
            const float r = it.box.extents.Magnitude();
            const float d = (it.box.center - eye).Magnitude();
            if (d > r && r < minScreen * d * tanHalf) return false;
            ++m_stats.occluders;
        }
        const bool isWater = it.go && !it.batched && it.go->GetComponent<Water>() != nullptr;
        return onlyWater ? isWater : !(skipWater && isWater);   // (skipWater: the water's own picture)
    };
    auto set = [&](PassProgram& prog, const visibility::Item& it) {
        prog.Uniform("u_ldViewProj", clipVp.m);
        prog.Uniform("u_ldModel", it.model.m);
        prog.Uniform4("u_ldEye", eye.x, eye.y, eye.z, ssao::kFar);
    };
    // Copies of one static mesh in one draw each (round 7: the contact shadows' pre-pass drew them one by one).
    DrawOpaqueItems(view, m_depthProg, m_skinDepthProg, pick, set, &m_depthInstProg, false, &m_stats.distanceDraws,
                    &m_stats.distanceInstancedDraws, false);
    if (onlyWater)   // (a Water's own MeshRenderer may be see-through: its colour's alpha)
        DrawOpaqueItems(view, m_depthProg, m_skinDepthProg, pick, set, &m_depthInstProg, true, &m_stats.distanceDraws,
                        &m_stats.distanceInstancedDraws, false);
}

bool SceneRenderer::EnsureFullDepthTarget(int w, int h) {
    if (m_fogDepthRt.Valid() && m_fdw == w && m_fdh == h) return true;
    m_earlyDistKey = 0;
    m_dev.Destroy(m_fogDepthRt);
    RenderTargetDesc d;
    d.width = w; d.height = h; d.color = true; d.depth = true;
    m_fogDepthRt = m_dev.CreateRenderTarget(d);
    m_fdw = w; m_fdh = h;
    return m_fogDepthRt.Valid();
}

// ---- water (Water.hpp; docs/rendering/okay_renderer.md, "Water") ----------------------------------------------------
// lit WATER with this renderer's light setup, and the water passes. Built on the first frame with a Water in view (and
// again after lit is rebuilt: BuildVariants clears it). Where lit WATER cannot be built the water draws as before (lit,
// alpha blended).
bool SceneRenderer::BuildWaterProgram() {
    if (m_waterTried) return m_waterProg.Valid();
    m_waterTried = true;
    m_waterStage.clear();
    m_waterNormalStage.clear();
    m_waterU.clear();
    std::string src, path;
    if (!EngineShaderSource("lit", src, &path)) return false;
    oshader::ProgramOptions o;
    o.defines = LitDefines({{"WATER", 1.0f}});
    o.spirv = m_target == ShaderTarget::Spirv;
    const ProgramBinaries b = BuildProgram(src, o, m_target, path.empty() ? "lit.okayshader (WATER)" : path);
    if (!b.ok) { Log::Warning("[OkayRenderer] water surface: ", b.error, " (drawn as before)"); return false; }
    const ProgramDesc desc = ToProgramDesc(b);
    m_waterProg = m_dev.CreateProgram(desc);
    if (!m_waterProg.Valid()) { Log::Warning("[OkayRenderer] water surface: ", m_dev.LastError(), " (drawn as before)"); return false; }
    for (std::size_t i = 0; i < b.info.textures.size(); ++i) m_waterStage["s_" + b.info.textures[i].name] = (std::uint8_t)i;
    for (const oshader::ProgramBuffer& pb : b.info.buffers)
        if (pb.inFragment) m_waterStage["b_" + pb.name] = (std::uint8_t)pb.stage;
    for (const UniformDecl& u : desc.uniforms)
        if (u.name.compare(0, 7, "u_water") == 0) m_waterU[u.name] = m_dev.FindUniform(m_waterProg, u.name);
    // Ray tracing: WATER 2, the same surface writing its normal (the water's traced reflections send their rays along it).
    if (m_rtOn) {
        oshader::ProgramOptions no = o;
        no.defines = LitDefines({{"WATER", 2.0f}});
        const ProgramBinaries nb = BuildProgram(src, no, m_target, path.empty() ? "lit.okayshader (WATER 2)" : path);
        if (nb.ok) m_waterNormalProg = m_dev.CreateProgram(ToProgramDesc(nb));
        if (!m_waterNormalProg.Valid()) {
            Log::Warning("[OkayRenderer] water normals for the rays: ", nb.ok ? m_dev.LastError() : nb.error, " (the mesh's normal instead)");
        } else {
            for (std::size_t i = 0; i < nb.info.textures.size(); ++i) m_waterNormalStage["s_" + nb.info.textures[i].name] = (std::uint8_t)i;
            for (const oshader::ProgramBuffer& pb : nb.info.buffers)
                if (pb.inFragment) m_waterNormalStage["b_" + pb.name] = (std::uint8_t)pb.stage;
        }
    }
    if (!m_water.Ready() && !((m_quad.Valid() || m_quad.Make(m_dev)) && m_water.Init(m_dev)))
        Log::Warning("[OkayRenderer] water passes: ", m_water.Error(), " (no caustics or underwater view)");
    return true;
}

namespace {
// The camera under a Water's surface (inside its square, above its floor when it has a depth): the surface there.
bool CameraUnder(const Water& wt, const Vec3& eye, Water::Surface& s) {
    if (!wt.SurfaceAt(eye, s, 0.0f)) return false;
    return eye.y < s.height && (wt.depth <= 0.0f || eye.y > s.floorY);
}
}

void SceneRenderer::PrepareWater(const Scene& scene, const std::vector<visibility::Item>& items, const Mat4& vp, const Vec3& eye,
                                 int w, int h) {
    (void)scene; (void)vp; (void)w; (void)h;
    m_waterFrame = WaterFrame{};
    if (m_waterItems.empty()) return;
    const WaterSettings& ws = m_screenSettings.water;
    m_water.BeginFrame();
    const LightSample* sun = SceneLights::Sun();
    // Every visible Water (the first kMaxWaters): its FFT ocean (compute, view 0: before the caustics and the water draw;
    // waters with the same spectrum and time share one) and its caustics tile.
    for (std::size_t idx : m_waterItems) {
        const visibility::Item& it = items[idx];
        const Water* wt = it.go ? it.go->GetComponent<Water>() : nullptr;
        if (!wt || !wt->transform || m_waterFrame.Find(wt) || m_waterFrame.count >= WaterFrame::kMaxWaters) continue;
        WaterFrame::PerWater& pw = m_waterFrame.waters[m_waterFrame.count++];
        pw.water = wt;
        const float t = wt->WaveTime();
        if (wt->style == Water::WaveStyle::Spectrum && ws.fftWaves && m_water.OceanReady())
            pw.ocean = m_water.UpdateOcean(0, wt->SpectrumNow(), t);
        // The camera under this surface: the tangent plane of the waves there (the underwater pass splits the view at it).
        Water::Surface su;
        if (!m_waterFrame.under && CameraUnder(*wt, eye, su)) {
            m_waterFrame.main = wt;
            m_waterFrame.under = true;
            const float ny = std::max(su.normal.y, 0.05f);
            m_waterFrame.plane[0] = su.height;
            m_waterFrame.plane[1] = -su.normal.x / ny;
            m_waterFrame.plane[2] = -su.normal.z / ny;
            m_waterFrame.plane[3] = wt->transform->Position().y;
        }
        // The caustics: a square on the water around the camera, snapped to its texels (the pattern does not swim).
        if (ws.caustics && wt->causticStrength > 0.0f && wt->style != Water::WaveStyle::Classic && m_water.Ready() && !m_bakingProbe) {
            CausticsInput ci;
            const float side = 40.0f, texel = side / (float)WaterPasses::kCausticSize;
            ci.rect[0] = std::floor((eye.x - side * 0.5f) / texel) * texel;
            ci.rect[1] = std::floor((eye.z - side * 0.5f) / texel) * texel;
            ci.rect[2] = side;
            ci.surfaceY = wt->transform->Position().y;
            const Mat4 toWorld = wt->transform->LocalToWorldMatrix();
            ci.worldToLocal = toWorld.Inverse();
            Vec3 toSun = sun ? sun->dir * -1.0f : Vec3{0.3f, 0.9f, 0.2f};
            toSun = wt->transform->InverseTransformDirection(toSun);
            const float sl = std::sqrt(toSun.x * toSun.x + toSun.y * toSun.y + toSun.z * toSun.z);
            ci.toSunLocal = sl > 1e-6f ? Vec3{toSun.x / sl, toSun.y / sl, toSun.z / sl} : Vec3{0, 1, 0};
            if (ci.toSunLocal.y < 0.1f) ci.toSunLocal = Vec3{0, 1, 0};   // a sun under the horizon: straight down
            ci.depth = wt->causticDepth;
            ci.time = t;
            ci.fft = pw.ocean >= 0;
            waves::Field::Wave wv[8];
            int n = 0;
            if (wt->style == Water::WaveStyle::Spectrum) {
                const waves::Ocean& oc = wt->OceanNow();
                n = oc.Cascade(0).StrongestWaves(8, wv);   // (the short cascade is finer than the picture's texels)
            } else {
                const waves::Field& f = wt->WavesNow();
                n = std::min(f.count(), 8);
                for (int i = 0; i < n; ++i) wv[i] = f.wave(i);
            }
            ci.waveCount = PackGerstnerWaves(wv, n, ci.waves);
            pw.causticTile = m_water.DrawCaustics(kWaterCausticView, ci, m_water.OceanBuffer(pw.ocean), wt->SpectrumNow(), m_quad);
            std::copy(ci.rect, ci.rect + 3, pw.causticRect);
        }
        if (pw.ocean >= 0) m_stats.oceanFft = true;
        if (pw.causticTile >= 0) { m_stats.caustics = true; ++m_stats.causticWaters; }
    }
    if (!m_waterFrame.main && m_waterFrame.count > 0) m_waterFrame.main = m_waterFrame.waters[0].water;
    m_stats.oceanFfts = (std::uint32_t)m_water.OceansThisFrame();
}

void SceneRenderer::SetWaterUniforms(const visibility::Item& it) {
    const Water* wt = it.go ? it.go->GetComponent<Water>() : nullptr;
    if (!wt) return;
    auto set = [&](const char* name, const float* v, std::uint16_t n = 1) {
        auto u = m_waterU.find(name);
        if (u != m_waterU.end() && u->second.Valid()) m_dev.SetUniform(u->second, v, n);
    };
    const WaterSettings& ws = m_screenSettings.water;
    const WaterFrame::PerWater* pw = m_waterFrame.Find(wt);
    // The waves per pixel: the Ocean and Calm styles' own Gerstner waves; the Spectrum style's FFT ocean (where it ran for
    // this water) or its eight strongest short waves on the mesh's normal; nothing for Classic.
    float mode = 0.0f;
    waves::Field::Wave wv[8];
    int n = 0;
    if (wt->style == Water::WaveStyle::Spectrum) {
        if (pw && pw->ocean >= 0) mode = 3.0f;
        else { mode = 2.0f; n = wt->OceanNow().Cascade(1).StrongestWaves(8, wv); }
    } else if (wt->style != Water::WaveStyle::Classic) {
        mode = 1.0f;
        const waves::Field& f = wt->WavesNow();
        n = std::min(f.count(), 8);
        for (int i = 0; i < n; ++i) wv[i] = f.wave(i);
    }
    if (mode > 0.5f && mode < 2.5f) m_stats.waterGerstner = true;
    float packed[64];
    n = PackGerstnerWaves(wv, n, packed);
    Water::Surface su;
    const bool under = CameraUnder(*wt, m_eyeFrame, su);
    const Mat4 toLocal = it.model.Inverse();
    set("u_waterLocal", toLocal.m);
    const float waterU[4] = {mode, wt->WaveTime(), (float)n, under ? 1.0f : 0.0f};
    set("u_water", waterU);
    set("u_waterWave", packed, 16);
    const waves::SpectrumParams sp = wt->SpectrumNow();
    const float fftU[4] = {(float)WaterPasses::kGpuGrid, sp.patch, sp.detailPatch, 2.0f};
    set("u_waterFft", fftU);
    const Color deep = wt->realisticLook ? wt->deepColor : wt->color;
    const Color shallow = wt->realisticLook ? wt->shallowColor : wt->color;
    const float deepU[4] = {deep.r, deep.g, deep.b, std::max(wt->clarity, 0.05f)};
    set("u_waterDeep", deepU);
    const float shallowU[4] = {shallow.r, shallow.g, shallow.b, std::max(wt->refractionStrength, 0.0f)};
    set("u_waterShallow", shallowU);
    const float foamU[4] = {std::max(wt->foamAmount, 0.0f), wt->foamThreshold, std::max(wt->shoreFoamWidth, 0.0f), ws.foam ? 1.0f : 0.0f};
    set("u_waterFoam", foamU);
    // Round 9: the foam's break-up pattern rides the waves' pattern (the velocity the motion picture carries it by, times
    // how much of the pattern that velocity explains), with the pattern's motion on (WaterSettings::patternMotion; with
    // any anti-aliasing: the look does not depend on TAA). Off: it stands still, as the old renderers' foam.
    const waves::PatternFlow pfl = ws.patternMotion ? wt->PatternFlowNow() : waves::PatternFlow{};
    const float flowU[4] = {pfl.vx * pfl.coherence, pfl.vz * pfl.coherence, pfl.coherence, 0.0f};
    set("u_waterFlow", flowU);
    const float foamColU[4] = {wt->foamColor.r, wt->foamColor.g, wt->foamColor.b, ssao::kFar};
    set("u_waterFoamColor", foamColU);
    const bool caus = pw && pw->causticTile >= 0;
    const float optsU[4] = {ws.refraction ? 1.0f : 0.0f, ws.reflections ? 1.0f : 0.0f, caus ? std::max(wt->causticStrength, 0.0f) : 0.0f,
                            wt->depth > 0.0f ? wt->depth : std::max(wt->assumedDepth, 0.0f)};
    set("u_waterOpts", optsU);
    const float causU[4] = {caus ? pw->causticRect[0] : 0.0f, caus ? pw->causticRect[1] : 0.0f, caus ? std::max(pw->causticRect[2], 0.001f) : 1.0f,
                            caus ? 1.0f + (float)pw->causticTile : 0.0f};
    set("u_waterCaustic", causU);
}

const std::vector<std::uint8_t>& SceneRenderer::ItemFacts() {
    const auto& items = visibility::Current().items;
    if (m_itemFactsFrame == m_frame && m_itemFactsOf == items.data() && m_itemFactsCount == items.size()) return m_itemFacts;
    m_itemFacts.assign(items.size(), 0);
    for (std::size_t k = 0; k < items.size(); ++k) {
        const GameObject* go = items[k].go;
        if (!go) continue;
        std::uint8_t f = 0;
        if (go->GetComponent<Decal>() != nullptr) f |= kItemDecal;
        if (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr) f |= kItemDeformed;
        m_itemFacts[k] = f;
    }
    m_itemFactsFrame = m_frame;
    m_itemFactsOf = items.data();
    m_itemFactsCount = items.size();
    return m_itemFacts;
}

void SceneRenderer::DrawOpaqueItems(std::uint16_t view, PassProgram& prog, PassProgram& skinProg,
                                    const std::function<bool(const visibility::Item&)>& pick,
                                    const std::function<void(PassProgram&, const visibility::Item&)>& set,
                                    PassProgram* instProg, bool seeThrough, std::uint32_t* draws, std::uint32_t* instancedDraws,
                                    bool byShininess, const std::function<bool(const visibility::Item&, PassKey&)>* groupKey) {
    std::uint32_t& nDraws = draws ? *draws : m_stats.rtDraws;
    std::uint32_t& nInstanced = instancedDraws ? *instancedDraws : m_stats.rtInstancedDraws;
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.cull = RenderState::Cull::None;
    const auto& items = visibility::Current().items;
    // Copies of one static mesh (the colour pass's rule: no skinning, no deforming, not batched) are grouped by their
    // mesh entry and drawn as one instanced draw each (instProg); the rest one by one.
    // Copies that share the draw's per-item uniforms only: the reflection pass's roughness comes from the shininess, so
    // copies with another shininess are another group (one roughness for a whole group gave the wrong blur to all but one).
    std::vector<std::pair<const MeshEntry*, std::vector<std::size_t>>> groups;
    // `groupKey`: the caller's own values instead (the motion passes); an item it refuses draws alone.
    // Found by a hash of the mesh entry and the values (equal values: equal keys, 0 and -0 alike), and the last group used
    // first (the draw order puts copies of one mesh and material next to each other). It was a std::map compared value by
    // value for every item of every pass.
    struct GroupKey {
        const MeshEntry* e; PassKey v;
        bool operator==(const GroupKey& o) const { return e == o.e && v == o.v; }
    };
    struct GroupHash {
        std::size_t operator()(const GroupKey& k) const {
            std::uint64_t h = (std::uint64_t)(std::uintptr_t)k.e * 0x9E3779B97F4A7C15ull;
            for (float f : k.v) {
                std::uint32_t u = 0;
                if (f != 0.0f) std::memcpy(&u, &f, 4);   // (0 and -0 are equal values: one hash)
                h = (h ^ u) * 0x100000001B3ull;
            }
            return (std::size_t)(h ^ (h >> 29));
        }
    };
    std::unordered_map<GroupKey, std::size_t, GroupHash> groupOf;
    GroupKey lastKey{nullptr, {}};
    std::size_t lastGroup = 0;
    const std::vector<std::uint8_t>& facts = ItemFacts();
    for (std::size_t k = 0; k < items.size(); ++k) {
        const visibility::Item& it = items[k];
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh || mr->wireframe || mr->Blended() != seeThrough) continue;
        if (!it.batched && (facts[k] & kItemDecal)) continue;   // a Decal's cut mesh: lit projects the decal
        if (!pick(it)) continue;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) continue;
        // Round 12: a cut-out material draws alone through the program's CUTOUT variant (its picture cuts the holes).
        PassProgram* cutProg = mr->CutOut() ? CutVariantOf(prog) : nullptr;
        if (!cutProg && instProg && instProg->Valid() && !it.batched && !(facts[k] & kItemDeformed)) {
            PassKey values{};
            values[0] = byShininess ? mr->shininess : 0.0f;
            const bool together = !groupKey || (*groupKey)(it, values);
            if (const MeshEntry* e = together ? MeshFor(mesh, false) : nullptr) {
                const GroupKey key{e, values};
                if (!groups.empty() && key == lastKey) { groups[lastGroup].second.push_back(k); continue; }
                auto g = groupOf.find(key);
                if (g == groupOf.end()) { lastGroup = groups.size(); groupOf.emplace(key, lastGroup); groups.push_back({e, {k}}); }
                else { lastGroup = g->second; groups[lastGroup].second.push_back(k); }
                lastKey = key;
                continue;
            }
        }
        PassProgram* p = BindOpaqueItem(it, prog, skinProg, seeThrough);
        if (!p) continue;
        // Round 13: a GPU-skinned cut-out mesh through the skinned program's own CUTOUT variant (SKINNED and CUTOUT).
        if (mr->CutOut() && p == &skinProg && p != &prog) cutProg = CutVariantOf(skinProg);
        else if (p != &prog) cutProg = nullptr;
        if (cutProg) {
            set(*cutProg, it);
            BindCutout(*cutProg, *mr);
            cutProg->Submit(view, st);
            ++nDraws;
            ++m_stats.cutoutPassDraws;
            continue;
        }
        set(*p, it);
        p->Submit(view, st);
        ++nDraws;
    }
    for (const auto& g : groups) {
        bool together = g.second.size() >= 2;
        if (together) {
            m_instScratch.clear();
            for (std::size_t k : g.second) m_instScratch.insert(m_instScratch.end(), items[k].model.m, items[k].model.m + 16);
            BindEntry(*g.first);
            together = m_dev.SetTransientInstances(m_instScratch.data(), (std::uint32_t)g.second.size(), 64);
            if (together) {
                set(*instProg, items[g.second.front()]);
                instProg->Submit(view, st);
                ++nDraws;
                ++nInstanced;
                continue;
            }
        }
        for (std::size_t k : g.second) {   // one copy, or the frame's instance space ran out
            BindEntry(*g.first);
            set(prog, items[k]);
            prog.Submit(view, st);
            ++nDraws;
        }
    }
}

const std::vector<visibility::Item>& SceneRenderer::OcclusionCull(const std::vector<visibility::Item>& items, const Mat4& vp,
                                                                  const Vec3& eye, int w, int h) {
    constexpr int kOccW = 160, kOccH = 90;   // the OcclusionBuffer's size: a 16:9 view at about 1 / 8 of 1280 x 720
    if (m_occPause > 0 && !m_occReading) {   // resting: nothing drawn, nothing tested (the last picture is too old)
        --m_occPause;
        m_occValid = false;
        return items;
    }
    // 1. A picture that has arrived: distance / kFar packed in r + g / 255 (lineardepth.okayshader), rows top-down; the
    //    buffer keeps 1 / distance, rows from the bottom. 1 / distance is never above 1 / view depth, so the test made with
    //    it hides less than one with the true depth would: it can only miss culling, never cull what shows.
    if (m_occReading && m_dev.FinishRead(m_occRt, m_occPixels.data())) {
        m_occReading = false;
        m_occInv.assign((std::size_t)kOccW * kOccH, 0.0f);
        for (int y = 0; y < kOccH; ++y)
            for (int x = 0; x < kOccW; ++x) {
                const std::uint8_t* px = &m_occPixels[((std::size_t)y * kOccW + (std::size_t)x) * 4];
                const float d = (float)px[0] / 255.0f + (float)px[1] / (255.0f * 255.0f);
                // Nothing drawn there (the clear, 1 + 1/255), or no picture at all (0): no occluder.
                m_occInv[(std::size_t)(kOccH - 1 - y) * kOccW + (std::size_t)x] = d < 0.999f && d > 1e-3f ? 1.0f / (d * ssao::kFar) : 0.0f;
            }
        m_occ.SetViewProjection(m_occReadVp);
        m_occ.SetDepthBias(0.02f);
        m_occ.LoadInverseDepth(m_occInv.data(), true);
        m_occValid = true;
        m_occPicVp = m_occReadVp; m_occPicW = m_occReadW; m_occPicH = m_occReadH;
    }
    // 2. Test this frame's items against it (in the view it was drawn with: a box that has come into view since shows
    //    when the next picture arrives, a frame or two later). Only in a frame of that view: the editor draws several
    //    views through one renderer (the Scene view, the Game view, a camera preview, viewport.screenshot), and another
    //    view's occluders hid what this one shows (the Scene view's meshes flickered away, 2026-12-11).
    const bool sameView = m_occValid && m_occPicW == w && m_occPicH == h && SameView(m_occPicVp, vp);
    if (m_occValid && !sameView) ++m_stats.occlusionOtherView;
    const std::vector<visibility::Item>* out = &items;
    if (sameView) {
        m_stats.occlusionReady = true;
        m_occItems.clear();
        for (const visibility::Item& it : items) {
            if (!it.box.IsEmpty() && m_occ.IsOccluded(it.box)) { ++m_stats.occlusionCulled; continue; }
            m_occItems.push_back(it);
        }
        if (m_stats.occlusionCulled > 0) out = &m_occItems;
        if ((std::size_t)m_stats.occlusionCulled * 20 < items.size()) m_occPause = OcclusionRestFrames();
    }
    // 3. This frame's occluders, read back without waiting.
    if (!m_occReading && m_occPause == 0) {
        if (!m_occRt.Valid()) {
            RenderTargetDesc d;
            d.width = kOccW; d.height = kOccH;
            d.color = true; d.colorFormat = TextureFormat::RGBA8;
            d.depth = true; d.readBack = true;
            m_occRt = m_dev.CreateRenderTarget(d);
            m_occPixels.assign((std::size_t)kOccW * kOccH * 4, 0);
        }
        const std::uint32_t maxViews = m_dev.GetCaps().maxViews;
        const std::uint16_t view = (std::uint16_t)((maxViews >= 4 ? maxViews - 2 : 254) - 1);   // PassOfView's "occluders"
        if (m_occRt.Valid()) {
            DrawLinearDepth(view, m_occRt, vp, eye, kOccW, kOccH, OccluderScreenSize());
            m_occReadVp = vp;
            m_occReadW = w; m_occReadH = h;
            m_occReading = m_dev.StartRead(m_occRt);
        }
    }
    return *out;
}

bool SceneRenderer::SeenDepthForParticles(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h) {
    bool wanted = false;
    for (const auto& up : scene.Objects()) {
        const ParticleSystem* ps = up && up->ActiveInHierarchy() ? up->GetComponent<ParticleSystem>() : nullptr;
        if (ps && ps->enabled && ps->collision && ps->collideSeen && ps->AliveCount() > 0) { wanted = true; break; }
    }
    if (!wanted) return false;
    bool arrived = false;
    // 1. A picture that has arrived: distance / kFar in r + g / 255 (lineardepth.okayshader), rows top-down; the field keeps
    //    metres, rows from the bottom (clip y -1 first), 0 where nothing was drawn.
    if (m_seenReading && m_dev.FinishRead(m_seenRt, m_seenPixels.data())) {
        m_seenReading = false;
        ParticleSeenDepth& D = ParticleSeenDepth::Current();
        D.scene = m_seenScene;
        D.viewProj = m_seenVp;
        D.invViewProj = m_seenVp.Inverse();
        D.eye = m_seenEye;
        D.width = m_seenW; D.height = m_seenH;
        D.distance.assign((std::size_t)m_seenW * m_seenH, 0.0f);
        for (int y = 0; y < m_seenH; ++y)
            for (int x = 0; x < m_seenW; ++x) {
                const std::uint8_t* px = &m_seenPixels[((std::size_t)y * m_seenW + (std::size_t)x) * 4];
                const float d = (float)px[0] / 255.0f + (float)px[1] / (255.0f * 255.0f);
                D.distance[(std::size_t)(m_seenH - 1 - y) * m_seenW + (std::size_t)x] = d < 0.999f && d > 1e-4f ? d * ssao::kFar : 0.0f;
            }
        ++D.serial;
        ++m_stats.particleSeenDepth;
        arrived = true;
    }
    // 2. This frame's: 128 texels across, the view's shape (a 16:9 view 128 x 72).
    if (!m_seenReading) {
        const int sw = 128, sh = std::max(8, std::min(128, (int)std::lround(128.0 * (double)std::max(h, 1) / (double)std::max(w, 1))));
        if (!m_seenRt.Valid() || sw != m_seenW || sh != m_seenH) {
            m_dev.Destroy(m_seenRt);
            RenderTargetDesc d;
            d.width = sw; d.height = sh;
            d.color = true; d.colorFormat = TextureFormat::RGBA8;
            d.depth = true; d.readBack = true;
            m_seenRt = m_dev.CreateRenderTarget(d);
            m_seenW = sw; m_seenH = sh;
            m_seenPixels.assign((std::size_t)sw * sh * 4, 0);
        }
        const std::uint32_t maxViews = m_dev.GetCaps().maxViews;
        const std::uint16_t view = (std::uint16_t)((maxViews >= 4 ? maxViews - 2 : 254) - 2);   // PassOfView's "seen depth"
        if (m_seenRt.Valid()) {
            DrawLinearDepth(view, m_seenRt, vp, eye, sw, sh, 0.0f, true);
            m_seenVp = vp; m_seenEye = eye; m_seenScene = &scene;
            m_seenReading = m_dev.StartRead(m_seenRt);
        }
    }
    return arrived;
}

// ---- clustered lighting (stage 6, piece 2) ---------------------------------------------------------------------------
std::vector<std::pair<std::string, float>> SceneRenderer::LitDefines(std::vector<std::pair<std::string, float>> d) const {
    if (m_clusterOn) d.push_back({"CLUSTERED", 1.0f});
    if (m_rtOn) d.push_back({"RAYTRACED", 1.0f});
    return d;
}

bool SceneRenderer::BuildClusterProgram() {
    if (m_clusterProg.Valid()) return true;
    std::string csrc, cpath;
    if (!EngineShaderSource("cluster", csrc, &cpath)) return false;
    const ProgramBinaries cb = BuildProgram(csrc, oshader::ProgramOptions(), m_target, cpath.empty() ? "cluster.okayshader (built in)" : cpath);
    if (cb.ok) m_clusterProg = m_dev.CreateComputeProgram(ToComputeProgramDesc(cb));
    if (!m_clusterProg.Valid()) {
        Log::Warning("[OkayRenderer] light clusters: ", cb.ok ? m_dev.LastError() : cb.error, " (lit takes the 16 lights that matter most)");
        return false;
    }
    for (std::size_t k = 0; k < cb.info.buffers.size() && k < 2; ++k) m_clusterStage[k] = cb.info.buffers[k].stage;
    return true;
}

void SceneRenderer::SetClustered(bool on) {
    if (on == m_clusterOn) return;
    if (on && !(m_dev.GetComputeCaps().compute && BuildClusterProgram())) return;
    m_clusterOn = on;
    if (!on) { m_dev.Destroy(m_clusterProg); m_clusterProg = ProgramHandle{}; }
    RebuildLit();
}

void SceneRenderer::SetRayTraced(bool on) {
    m_rtWanted = on && m_rtAllowed;
    if (!m_rtWanted || m_rtOn) return;   // off: the frame takes the shadow maps; already built: nothing to do
    if (!m_dev.GetComputeCaps().compute) { m_rtWanted = false; return; }
    m_rtOn = RayTracingInit();
    if (!m_rtOn) { RayTracingOff(); m_rtWanted = false; return; }
    RebuildLit();
}

void SceneRenderer::RebuildLit() {
    // lit again with this renderer's defines (CLUSTERED, RAYTRACED as Init builds it), then its variants and the custom
    // surfaces. Where the device refuses it, the plain lit (the fixed list, the shadow maps).
    std::string src, path;
    EngineShaderSource("lit", src, &path);
    bool made = false;
    if (m_library && m_libId[0] >= 0 && !path.empty()) {
        m_libId[0] = m_library->Load(ProgramRequest{path, "", LitDefines({})});
        const ShaderLibrary::Program* p = m_library->Get(m_libId[0]);
        made = p && p->binaries.ok && MakeProgram(0, p->binaries);
    } else {
        made = MakeProgram(0, BuildSceneProgram("lit", m_target, LitDefines({})));
    }
    if (!made) { ClustersOff(); RayTracingOff(); m_rtWanted = false; MakeProgram(0, BuildSceneProgram("lit", m_target)); }
    BuildVariants();
    for (auto& kv : m_custom) m_dev.Destroy(kv.second.prog);
    m_custom.clear();
}

void SceneRenderer::FollowSettings(bool force) {
    using RS = RendererSwitch;
    if (force) {   // what this device can run (DisplaySettings greys the rest out, with the reason)
        const ComputeCaps cc = m_dev.GetComputeCaps();
        const std::string noCompute = "This graphics device has no compute shaders (" + std::string(BackendName(m_dev.GetCaps().backend)) + ").";
        DisplaySettings::SetRendererSupport(RS::VolumetricFog, cc.compute, noCompute);
        DisplaySettings::SetRendererSupport(RS::ManyLights, cc.compute, noCompute + " It lights with the 16 lights that matter most.");
        DisplaySettings::SetRendererSupport(RS::GpuCulling, cc.compute && cc.drawIndirect,
                                            cc.compute ? "This graphics device has no indirect draws." : noCompute);
        // Ray tracing and its parts: compute shaders (and the ray-tracing programs, reported when they fail to build).
        for (RS r : {RS::RayTracing, RS::RayTracedOcclusion, RS::RayTracedGi, RS::RayTracedReflections, RS::RayTracedDenoise})
            DisplaySettings::SetRendererSupport(r, cc.compute, noCompute);
        // Automatic exposure measures the picture in compute passes (without them the scene's fixed exposure is used).
        DisplaySettings::SetRendererSupport(RS::AutoExposure, cc.compute, noCompute + " The scene's fixed exposure is used.");
        // The FFT ocean runs in compute passes (without them the waves are summed per pixel as Gerstner waves).
        DisplaySettings::SetRendererSupport(RS::OceanWaves, cc.compute, noCompute + " The waves are summed per pixel instead.");
    }
    const int gen = DisplaySettings::Generation();
    if (!force && gen == m_settingsGen) return;
    m_settingsGen = gen;
    ScreenFromSettings(m_screenSettings);
    // The process-wide switches (GPU culling, the ray-traced parts, the decals): set when the settings change, and at
    // start only when someone chose (a level, or a switch of their own): a renderer starting up (a test's second one, an
    // editor view) does not undo what the process set them to.
    bool chosen = DisplaySettings::QualityChosen();
    for (int i = 0; i < kRendererSwitches && !chosen; ++i) chosen = DisplaySettings::RendererSwitchChosen((RS)i);
    // The LOD cross-fade's variable works without a chosen level too (comparisons: OKAY_LOD_CROSS_FADE=0).
    if (std::getenv(DisplaySettings::SwitchInfo(RS::LodCrossFade).env))
        visibility::LodFadeFrames() = DisplaySettings::EffectiveRendererSwitch(RS::LodCrossFade) != 0 ? visibility::kLodFadeFrames : 0;
    if (force && !chosen) return;
    GpuShadowCulling() = DisplaySettings::EffectiveRendererSwitch(RS::GpuCulling) != 0;
    RayTracedOcclusion() = DisplaySettings::EffectiveRendererSwitch(RS::RayTracedOcclusion) != 0 ? 1.0f : 0.0f;
    RayTracedGI() = DisplaySettings::EffectiveRendererSwitch(RS::RayTracedGi) != 0;
    RayTracedReflections() = DisplaySettings::EffectiveRendererSwitch(RS::RayTracedReflections) != 0;
    RayTracedHistory() = DisplaySettings::EffectiveRendererSwitch(RS::RayTracedDenoise) != 0 ? 0.85f : 0.0f;
    DecalBudget() = DisplaySettings::EffectiveRendererSwitch(RS::Decals) != 0 ? 8 : 0;
    if (!force) SetRayTraced(DisplaySettings::EffectiveRendererSwitch(RS::RayTracing) != 0);   // Init builds it itself
    if (!force) SetClustered(m_clusterAllowed && DisplaySettings::EffectiveRendererSwitch(RS::ManyLights) != 0);   // Init builds lit itself
    visibility::LodBias() = DisplaySettings::LodBiasOf(DisplaySettings::EffectiveRendererSwitch(RS::ObjectDetail));
    visibility::LodFadeFrames() = DisplaySettings::EffectiveRendererSwitch(RS::LodCrossFade) != 0 ? visibility::kLodFadeFrames : 0;
    if (!std::getenv("OKAY_MESH_STREAM_MB"))   // the variable sets an exact size (tests, comparisons), as the pictures' does
        MeshBudgetBytes() = (std::uint64_t)DisplaySettings::MeshBudgetBytes(DisplaySettings::EffectiveRendererSwitch(RS::MeshMemory));
    if (!std::getenv("OKAY_TEXTURE_STREAM_MB"))   // the variable sets an exact size (tests, comparisons)
        m_streamer->GetSettings().plan.budgetBytes = DisplaySettings::TextureBudgetBytes(DisplaySettings::EffectiveRendererSwitch(RS::TextureMemory));
}

void SceneRenderer::ClustersOff() {
    if (!m_clusterOn) return;
    Log::Warning("[OkayRenderer] lit with light clusters: ", m_error.empty() ? m_dev.LastError() : m_error, " (lit takes the first 16 lights)");
    m_error.clear();
    m_clusterOn = false;
    m_dev.Destroy(m_clusterProg);
    m_clusterProg = ProgramHandle{};
}

// The frame's lights (8 records each, lit's CLUSTERED layout) go up, and cluster.okayshader sorts them into the grid in
// view 0, before any view reads them. The camera's clusters: tiles in the view-projection's x / w and y / w, depth slices
// along the camera's forward axis (from the view-projection: its w row, or its z row for an orthographic camera).
bool SceneRenderer::ClustersPrepare(const std::vector<LightSample>& lights, const std::vector<float>& lightData, const Mat4& vp, const Vec3& eye) {
    if (!m_clusterOn || !m_clusterProg.Valid() || lights.empty()) return false;
    const std::uint32_t n = (std::uint32_t)lights.size(), records = (std::uint32_t)(lightData.size() / 4);
    const std::uint32_t clusters = kClusterTiles * kClusterTilesY * kClusterSlices, stride = 1 + kMaxClusterList;
    if (!m_clusterLights.Valid() || m_clusterLightsCap < records) {
        m_dev.Destroy(m_clusterLights);
        m_clusterLightsCap = std::max(records, std::max(m_clusterLightsCap * 2, 64u * 8u + 4u * (std::uint32_t)ShadowPlan::kMaxLocalTilesAll));
        m_clusterLights = m_dev.CreateComputeBuffer(m_clusterLightsCap);
    }
    // (ray tracing's results follow the lists when this frame traces: lit reads both through one buffer)
    const std::uint32_t listRecords = clusters * stride + (m_rtFrame ? m_giRecords + kRtRecordsPerPixel * (std::uint32_t)m_rtW * (std::uint32_t)m_rtH : 0u);
    if (!m_clusterLists.Valid() || m_clusterListsCap < listRecords) {
        m_dev.Destroy(m_clusterLists);
        m_clusterListsCap = listRecords;
        m_clusterLists = m_dev.CreateComputeBuffer(m_clusterListsCap);
    }
    if (!m_clusterLights.Valid() || !m_clusterLists.Valid() || records < n * 8) return false;
    m_dev.UpdateComputeBuffer(m_clusterLights, 0, lightData.data(), records);
    auto row = [&](int r, float* o) { for (int c = 0; c < 4; ++c) o[c] = vp.m[c * 4 + r]; };
    float rz[4];
    row(0, m_clusterU[0]); row(1, m_clusterU[1]); row(3, m_clusterU[2]); row(2, rz);
    Vec3 f{m_clusterU[2][0], m_clusterU[2][1], m_clusterU[2][2]};
    if (f.SqrMagnitude() < 1e-12f) f = Vec3{rz[0], rz[1], rz[2]};   // orthographic: clip w is constant, the depth is in z
    f = f.SqrMagnitude() > 1e-24f ? f.Normalized() : Vec3{0, 0, -1};
    m_clusterU[3][0] = f.x; m_clusterU[3][1] = f.y; m_clusterU[3][2] = f.z; m_clusterU[3][3] = -Vec3::Dot(f, eye);
    // Near and far: the depth of the points at the middle of the screen at clip depth -1 and 1 (either convention).
    const Mat4 inv = vp.Inverse();
    auto depthAt = [&](float z) {
        const Vec4 q = inv * Vec4{0.0f, 0.0f, z, 1.0f};
        const Vec3 pnt = std::fabs(q.w) > 1e-12f ? Vec3{q.x / q.w, q.y / q.w, q.z / q.w} : Vec3{q.x, q.y, q.z};
        return Vec3::Dot(f, pnt - eye);
    };
    const float dA = depthAt(-1.0f), dB = depthAt(1.0f);
    float nearD = std::min(dA, dB), farD = std::max(dA, dB);
    if (!(nearD > 0.05f)) nearD = 0.05f;
    if (!(farD > nearD * 1.5f)) farD = nearD * 1000.0f;
    const float grid[4] = {(float)kClusterTiles, (float)kClusterTilesY, (float)kClusterSlices, (float)n};
    const float depth[4] = {nearD, farD, std::log(farD / nearD), (float)stride};
    std::memcpy(m_clusterU[4], grid, sizeof grid);
    std::memcpy(m_clusterU[5], depth, sizeof depth);
    static const char* const kNames[6] = {"u_clusterX", "u_clusterY", "u_clusterW", "u_clusterD", "u_clusterGrid", "u_clusterDepth"};
    for (int k = 0; k < 6; ++k) m_dev.SetUniform(m_dev.FindUniform(m_clusterProg, kNames[k]), m_clusterU[k]);
    // The decals after the lights (UpdateDecals; y on, z their first record, w how many). x is lit's uniform count.
    const float decalsU[4] = {(float)m_decals.count, m_clusterDecals > 0.5f ? 1.0f : 0.0f, m_clusterDecalBase, m_clusterDecals};
    const UniformHandle du = m_dev.FindUniform(m_clusterProg, "u_decalCount");
    if (du.Valid()) m_dev.SetUniform(du, decalsU);
    m_dev.SetComputeBuffer((std::uint8_t)m_clusterStage[0], m_clusterLights, BufferAccess::Read);
    m_dev.SetComputeBuffer((std::uint8_t)m_clusterStage[1], m_clusterLists, BufferAccess::Write);
    m_dev.Dispatch(0, m_clusterProg, (clusters + 63) / 64);
    return true;
}

void SceneRenderer::BindClusters(const std::unordered_map<std::string, std::uint8_t>& stages) {
    auto a = stages.find("b_lights"), b = stages.find("b_clusters");
    if (a != stages.end()) m_dev.SetComputeBuffer(a->second, m_clusterLights, BufferAccess::Read);
    // (without the clusters, lit RAYTRACED reads ray tracing's results through the same name)
    if (b != stages.end()) m_dev.SetComputeBuffer(b->second, m_stats.clustered ? m_clusterLists : m_rtOut, BufferAccess::Read);
}

bool SceneRenderer::GpuCastersPrepare(const Scene& scene, const GameObject* ignore, const ShadowPlan& plan) {
    m_cullOnGpu.clear();
    const ComputeCaps cc = m_dev.GetComputeCaps();
    if (!cc.compute || !cc.drawIndirect || !m_instShadowProg.Valid() || plan.cascades < 1 || plan.cascades > 4) return false;
    if (!m_cullTried) {   // the two passes of cull.okayshader (RESET 1 / 0)
        m_cullTried = true;
        ShaderTarget target;
        std::string src, path;
        if (ShaderTargetFor(m_dev.GetCaps().backend, target) && EngineShaderSource("cull", src, &path)) {
            for (int reset = 0; reset < 2; ++reset) {
                oshader::ProgramOptions o;
                o.defines = {{"RESET", reset ? 1.0f : 0.0f}};
                o.spirv = target == ShaderTarget::Spirv;   // the same options as the exporter's precompile (its cache key)
                const ProgramBinaries b = BuildProgram(src, o, target, path.empty() ? "cull.okayshader (built in)" : path);
                if (!b.ok) { Log::Error("[OkayRenderer] shadow culling: ", b.error); continue; }
                (reset ? m_cullReset : m_cull) = m_dev.CreateComputeProgram(ToComputeProgramDesc(b));
                if (!reset)
                    for (std::size_t k = 0; k < b.info.buffers.size() && k < 4; ++k) m_cullStage[k] = b.info.buffers[k].stage;
            }
            if (!m_cull.Valid() || !m_cullReset.Valid()) Log::Error("[OkayRenderer] shadow culling: ", m_dev.LastError());
        }
    }
    if (!m_cull.Valid() || !m_cullReset.Valid()) return false;
    // The frame's instanceable sun casters (indexed static meshes), grouped by mesh; their place in a cascade's region.
    m_cullGroupEntries.clear();
    std::unordered_map<const MeshEntry*, std::uint32_t> groupOf;
    std::vector<std::uint32_t> groupSize;
    struct Caster { const GameObject* go; std::uint32_t group; Mat4 model; Vec3 c; float r; };
    std::vector<Caster> list;
    std::vector<std::size_t> listCaster;   // each list entry's place in m_frameCasters
    for (std::size_t k = 0; k < m_frameCasters.size(); ++k) {
        const FrameCaster& fc = m_frameCasters[k];
        if (m_tintFrame && fc.seeThrough) continue;
        if (fc.mr->CutOut()) continue;   // round 12: a cut-out caster needs its picture (DrawCasters' shadow_cutout draw)
        if (fc.deformed) continue;
        const MeshEntry* e = MeshFor(*fc.mesh, false);
        if (!e || !e->ib.Valid()) continue;
        if (!fc.sphere) continue;
        auto it = groupOf.find(e);
        std::uint32_t g;
        if (it == groupOf.end()) { g = (std::uint32_t)m_cullGroupEntries.size(); groupOf.emplace(e, g); m_cullGroupEntries.push_back(e); groupSize.push_back(0); }
        else g = it->second;
        ++groupSize[g];
        list.push_back({fc.go, g, fc.model, fc.c, fc.r});
        listCaster.push_back(k);
    }
    (void)scene; (void)ignore;   // (the frame's casters: GatherCasters)
    if (list.size() < GpuShadowCullMin()) return false;
    const std::uint32_t n = (std::uint32_t)list.size(), groups = (std::uint32_t)m_cullGroupEntries.size(), cascades = (std::uint32_t)plan.cascades;
    m_cullGroupData.assign((std::size_t)groups * 4, 0.0f);
    std::uint32_t base = 0;
    for (std::uint32_t g = 0; g < groups; ++g) {
        m_cullGroupData[g * 4 + 0] = (float)m_cullGroupEntries[g]->indexCount;
        m_cullGroupData[g * 4 + 2] = (float)base;
        base += groupSize[g];
    }
    m_cullCasterData.resize((std::size_t)n * 24);
    for (std::uint32_t i = 0; i < n; ++i) {
        float* d = &m_cullCasterData[(std::size_t)i * 24];
        std::memcpy(d, list[i].model.m, 16 * sizeof(float));
        d[16] = list[i].c.x; d[17] = list[i].c.y; d[18] = list[i].c.z; d[19] = list[i].r;
        d[20] = (float)list[i].group; d[21] = d[22] = d[23] = 0.0f;
        m_cullOnGpu.insert(list[i].go);
        m_frameCasters[listCaster[i]].onGpu = true;
    }
    // Buffers, grown when the frame needs more (vec4 counts).
    auto ensure = [&](ComputeBufferHandle& h, std::uint32_t& cap, std::uint32_t want, std::uint16_t rec) {
        if (h.Valid() && cap >= want) return true;
        m_dev.Destroy(h);
        cap = std::max(want, cap * 2);
        cap = (cap + rec - 1) / rec * rec;
        h = m_dev.CreateComputeBuffer(cap, nullptr, rec);
        return h.Valid();
    };
    if (!ensure(m_cullCasters, m_cullCastersCap, n * 6, 1) || !ensure(m_cullGroups, m_cullGroupsCap, groups, 1) ||
        !ensure(m_cullCopies, m_cullCopiesCap, cascades * n * 4, 4)) { m_cullOnGpu.clear(); return false; }
    if (!m_cullDraws.Valid() || m_cullDrawsCap < cascades * groups) {
        m_dev.Destroy(m_cullDraws);
        m_cullDrawsCap = std::max(cascades * groups, m_cullDrawsCap * 2);
        m_cullDraws = m_dev.CreateIndirectBuffer(m_cullDrawsCap);
        if (!m_cullDraws.Valid()) { m_cullOnGpu.clear(); return false; }
    }
    m_dev.UpdateComputeBuffer(m_cullCasters, 0, m_cullCasterData.data(), n * 6);
    m_dev.UpdateComputeBuffer(m_cullGroups, 0, m_cullGroupData.data(), groups);
    // Uniforms: each cascade's frustum planes (world space), its narrowest caster, the counts.
    float planes[24 * 4] = {}, minD[4 * 4] = {};
    for (std::uint32_t c = 0; c < cascades; ++c) {
        const Frustum f = Frustum::FromVP(plan.cascade[c].vp);
        for (int k = 0; k < 6; ++k)
            for (int q = 0; q < 4; ++q) planes[(c * 6 + (std::uint32_t)k) * 4 + (std::uint32_t)q] = f.pl[k][q];
        minD[c * 4] = SmallCasterTexels() * plan.cascade[c].texelWorld;
    }
    const float counts[4] = {(float)n, (float)groups, (float)cascades, (float)n};
    for (int pass = 0; pass < 2; ++pass) {   // reset every command, then add the copies (view 0: before cascade 0's draws)
        const ProgramHandle prog = pass == 0 ? m_cullReset : m_cull;
        m_dev.SetUniform(m_dev.FindUniform(prog, "u_cullPlanes"), planes, 24);
        m_dev.SetUniform(m_dev.FindUniform(prog, "u_cullMin"), minD, 4);
        m_dev.SetUniform(m_dev.FindUniform(prog, "u_cullCount"), counts);
        m_dev.SetComputeBuffer((std::uint8_t)m_cullStage[0], m_cullCasters, BufferAccess::Read);
        m_dev.SetComputeBuffer((std::uint8_t)m_cullStage[1], m_cullGroups, BufferAccess::Read);
        m_dev.SetComputeBuffer((std::uint8_t)m_cullStage[2], m_cullCopies, BufferAccess::Write);
        m_dev.SetComputeBuffer((std::uint8_t)m_cullStage[3], m_cullDraws, BufferAccess::ReadWrite);
        const std::uint32_t items = pass == 0 ? cascades * groups : n;
        m_dev.Dispatch(0, prog, (items + 63) / 64);
    }
    m_stats.gpuCasters = n;
    m_stats.gpuCasterGroups = groups;
    return true;
}

void SceneRenderer::GpuCastersDraw(std::uint16_t view, int c, const Mat4& toDeviceLightVp) {
    RenderState st;
    st.colorWrite = false; st.alphaWrite = false;
    st.depth = RenderState::Depth::LessEqual;
    st.cull = RenderState::Cull::None;   // as DrawCasters: both faces
    const std::uint32_t groups = (std::uint32_t)m_cullGroupEntries.size();
    for (std::uint32_t g = 0; g < groups; ++g) {
        BindEntry(*m_cullGroupEntries[g]);
        m_dev.SetInstanceBuffer(m_cullCopies, 0, m_cullCopiesCap / 4);
        m_dev.SetUniform(m_uShadowDepthMvp, toDeviceLightVp.m);
        m_dev.SetState(st);
        m_dev.SubmitIndirect(view, m_instShadowProg, m_cullDraws, (std::uint32_t)c * groups + g, 1);
        ++m_stats.shadowDraws;
        ++m_stats.instancedDraws;
    }
}

bool SceneRenderer::EnsureShadowAtlas(int w, int h) {
    if (m_shadow.Valid() && m_sw == w && m_sh == h) return true;
    m_dev.Destroy(m_shadow);
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = false; d.depth = true; d.depthSampled = true; d.depthFormat = TextureFormat::Depth24;
    m_shadow = m_dev.CreateRenderTarget(d);
    m_sw = w; m_sh = h;
    for (std::uint64_t& k : m_cascadeKey) k = 0;   // a new atlas holds nothing yet
    return m_shadow.Valid();
}

// meshhash::MeshSample of `mesh`, worked out once a frame: the same mesh is asked about in every pass and every shadow
// view of the frame (MeshFor, ShadowViewKey), and nothing changes a mesh between a frame's passes. On the island scene
// the repeated samples were two fifths of the renderer's CPU time.
std::uint64_t SceneRenderer::SampleOf(const Mesh& mesh) const {
    MeshFrameSample& fs = m_frameSamples[&mesh];
    if (fs.frame != m_frame || fs.vp != mesh.vertices.data() || fs.vn != mesh.vertices.size() ||
        fs.tp != mesh.triangles.data() || fs.tn != mesh.triangles.size()) {
        fs.frame = m_frame;
        fs.vp = mesh.vertices.data();  fs.vn = mesh.vertices.size();
        fs.tp = mesh.triangles.data(); fs.tn = mesh.triangles.size();
        fs.hash = meshhash::MeshSample(mesh);
    }
    return fs.hash;
}

const SceneRenderer::MeshEntry* SceneRenderer::MeshFor(const Mesh& mesh, bool dynamic) {
    if (dynamic) return nullptr;
    MeshLink& l = m_meshLinks[&mesh];
    l.lastUse = m_frame;
    bool same = l.key != 0 &&
        l.vp == mesh.vertices.data() && l.vn == mesh.vertices.size() &&
        l.tp == mesh.triangles.data() && l.tn == mesh.triangles.size() &&
        l.np == mesh.normals.data() && l.nn == mesh.normals.size() &&
        l.up == mesh.uvs.data() && l.un == mesh.uvs.size();
    std::uint64_t sample = 0;
    if (same) { sample = SampleOf(mesh); same = sample == l.sampleHash; }
    if (same) {
        if (l.entry) l.entry->lastUse = m_frame;
        return l.entry && l.entry->vertexCount ? l.entry : nullptr;
    }
    m_lastDeferred = false;
    // Geometry streaming: a mesh that is not on the device waits for a later frame when this frame's upload cap is spent
    // (the first upload of a frame always goes). Nothing of the link changes, so the wait is not mistaken for animation.
    // Only the same mesh object changing counts as animation: a mesh animated in place keeps its arrays (at least its
    // triangles or its vertices); a new mesh object that got a freed one's address (a scene replaced by another) has new
    // ones, and counting those made a new scene's static mesh "animated" (no index buffer, no GPU caster culling). The fix
    // is the texture branch's (f4426279c), made here by hand.
    const bool sameObject = l.tp == mesh.triangles.data() || l.vp == mesh.vertices.data();
    const bool wouldAnimate = l.key != 0 && l.changedFrame + 1 == m_frame && sameObject && l.changeRun + 1 >= 3u;
    std::uint64_t contentKey = 0;
    if (!wouldAnimate && m_frameUploadBytes > 0 && m_frameUploadBytes >= MeshUploadCapBytes()) {
        // The cap is spent: wait without hashing the content (a mesh whose content another object already uploaded is
        // found next frame; hashing every waiting mesh every frame cost as much as uploading it).
        m_lastDeferred = true;
        ++m_stats.meshDeferred;
        return nullptr;
    }
    if (!wouldAnimate) {
        contentKey = (meshhash::MeshFull(mesh) & ~(std::uint64_t{1} << 63)) | 1u;
        auto have = m_meshes.find(contentKey);
        const bool resident = have != m_meshes.end() && have->second.vb.Valid();
        const std::uint64_t estimate = (std::uint64_t)mesh.triangles.size() * (kFloatsPerVertex * 4u + 4u);
        if (!resident && m_frameUploadBytes > 0 && m_frameUploadBytes + estimate > MeshUploadCapBytes()) {
            m_lastDeferred = true;
            ++m_stats.meshDeferred;
            return nullptr;
        }
    }
    // New or changed. A mesh that changes every frame (water waves, a mesh a script animates) is animated: hashing its
    // content and indexing its corners again each frame would cost more than they save, so it gets an entry of its own,
    // refilled with plain corners (stage 4 part 3: in the bench's water scene the rebuild was a tenth of the frame).
    constexpr std::uint32_t kAnimatedRun = 3;
    l.changeRun = (l.key != 0 && l.changedFrame + 1 == m_frame && sameObject) ? l.changeRun + 1 : 1;
    l.changedFrame = m_frame;
    const bool animated = l.changeRun >= kAnimatedRun;
    l.vp = mesh.vertices.data();  l.vn = mesh.vertices.size();
    l.tp = mesh.triangles.data(); l.tn = mesh.triangles.size();
    l.np = mesh.normals.data();   l.nn = mesh.normals.size();
    l.up = mesh.uvs.data();       l.un = mesh.uvs.size();
    l.sampleHash = sample ? sample : SampleOf(mesh);
    if (animated) {
        // The link's own key: the top bit set (content keys never have it), from the link's address (stable: a map node).
        const std::uint64_t own = (std::uint64_t{1} << 63) | ((std::uint64_t)(std::uintptr_t)&l << 1) | 1u;
        if (l.key != own) { DropLinkEntry(l); l.key = own; l.entry = &m_meshes[own]; l.entry->refs = 1; }
        ++m_stats.animatedMeshes;
        MeshEntry& e = *l.entry;
        e.lastUse = m_frame;
        m_dev.Destroy(e.vb);
        m_dev.Destroy(e.ib);
        e.vb = VertexBufferHandle{}; e.ib = IndexBufferHandle{};
        ExpandMesh(mesh, m_scratch, &e.slotRanges);
        e.indexCount = 0;
        e.vertexCount = (std::uint32_t)(m_scratch.size() / kFloatsPerVertex);
        if (e.vertexCount) e.vb = m_dev.CreateVertexBuffer(SceneVertexLayout(), m_scratch.data(), e.vertexCount);
        m_meshBytes -= std::min(m_meshBytes, e.bytes);
        e.bytes = (std::uint64_t)e.vertexCount * kFloatsPerVertex * 4u;
        CountMeshUpload(e.bytes);
        return e.vb.Valid() ? &e : nullptr;
    }
    // Find its content among the uploaded meshes (equal meshes of many objects upload once).
    const std::uint64_t key = contentKey ? contentKey : ((meshhash::MeshFull(mesh) & ~(std::uint64_t{1} << 63)) | 1u);   // never 0
    if (l.key == key && l.entry) { l.entry->lastUse = m_frame; return l.entry->vertexCount ? l.entry : nullptr; }
    if (l.entry) DropLinkEntry(l);
    l.key = key;
    MeshEntry& e = m_meshes[key];
    e.lastUse = m_frame;
    ++e.refs;
    l.entry = &e;
    if (e.vb.Valid()) return e.vertexCount ? &e : nullptr;   // another object's mesh with the same content
    ExpandMesh(mesh, m_scratch, &e.slotRanges);
    // The distinct vertices once, with an index per corner (fewer vertices to transform where corners are shared). A
    // device without 32-bit indices keeps the expansion for a mesh of more than 65535 distinct vertices.
    const std::uint32_t corners = (std::uint32_t)(m_scratch.size() / kFloatsPerVertex);
    std::vector<float> unique;
    std::vector<std::uint32_t> idx;
    IndexCorners(m_scratch, kFloatsPerVertex, unique, idx);
    const std::uint32_t distinct = (std::uint32_t)(unique.size() / kFloatsPerVertex);
    e.indexCount = 0;
    e.vertexCount = 0;
    if (corners && (distinct <= 0xffffu || m_dev.GetCaps().index32) && distinct < corners) {
        e.vb = m_dev.CreateVertexBuffer(SceneVertexLayout(), unique.data(), distinct);
        e.ib = m_dev.CreateIndexBuffer(idx.data(), corners);
        if (e.ib.Valid()) { e.vertexCount = distinct; e.indexCount = corners; }
        else { m_dev.Destroy(e.vb); e.vb = VertexBufferHandle{}; }
    }
    if (!e.ib.Valid()) {
        e.vertexCount = corners;
        if (e.vertexCount) e.vb = m_dev.CreateVertexBuffer(SceneVertexLayout(), m_scratch.data(), e.vertexCount);
    }
    e.bytes = (std::uint64_t)e.vertexCount * kFloatsPerVertex * 4u + (std::uint64_t)e.indexCount * 4u;
    CountMeshUpload(e.bytes);
    return e.vb.Valid() ? &e : nullptr;
}

void SceneRenderer::CountMeshUpload(std::uint64_t bytes) {
    ++m_stats.meshUploads;
    m_frameUploadBytes += bytes;
    m_stats.meshUploadBytes += bytes;
    m_meshBytes += bytes;
}

std::uint64_t& SceneRenderer::MeshUploadCapBytes() {
    static std::uint64_t bytes = (std::uint64_t)EnvMegabytes("OKAY_MESH_STREAM_UPLOAD_MB", 32.0f * 1024.0f * 1024.0f);
    return bytes;
}

std::uint64_t& SceneRenderer::MeshBudgetBytes() {
    static std::uint64_t bytes = (std::uint64_t)EnvMegabytes("OKAY_MESH_STREAM_MB", 512.0f * 1024.0f * 1024.0f);
    return bytes;
}

const SceneRenderer::MeshEntry* SceneRenderer::ResidentMesh(const Mesh& mesh) {
    auto it = m_meshLinks.find(&mesh);
    if (it == m_meshLinks.end()) return nullptr;
    MeshLink& l = it->second;
    if (!l.entry || !l.entry->vb.Valid() || !l.entry->vertexCount) return nullptr;
    if (l.vp != mesh.vertices.data() || l.vn != mesh.vertices.size() || l.tp != mesh.triangles.data() || l.tn != mesh.triangles.size())
        return nullptr;   // another mesh at this address, or edited since: not what is on the device
    l.lastUse = m_frame;
    l.entry->lastUse = m_frame;
    return l.entry;
}

void SceneRenderer::StreamedMeshesOf(const GameObject& go, std::vector<const Mesh*>& order) {
    order.clear();
    const MeshRenderer* mr = go.GetComponent<MeshRenderer>();
    if (!mr || go.GetComponent<SkinnedMesh>() || go.GetComponent<Character>()) return;
    if (const LODGroup* g = go.GetComponent<LODGroup>()) {
        for (int lvl = std::min((int)g->levels.size(), LODGroup::kMaxLevels) - 1; lvl >= 1; --lvl)
            if (const Mesh* m = g->MeshForLevel(lvl, mr)) order.push_back(m);
    }
    order.push_back(&mr->DisplayMesh());
}

const SceneRenderer::MeshEntry* SceneRenderer::MeshForStreamed(const GameObject* go, const Mesh& mesh) {
    const MeshEntry* e = MeshFor(mesh, false);
    if (e || !m_lastDeferred || !go) return e;
    const LODGroup* g = go->GetComponent<LODGroup>();
    const MeshRenderer* mr = go->GetComponent<MeshRenderer>();
    if (!g || !mr || g->levels.empty()) return nullptr;
    const int n = std::min((int)g->levels.size(), LODGroup::kMaxLevels);
    // First a level that is on the device already, the nearest to the one wanted (the coarser one on a tie), finer ones
    // included: an object whose level changed while the cap was spent keeps the mesh it drew last frame, so it does
    // not disappear for the frames its new level waits (it used to: only coarser levels were looked at).
    int want = 0;
    for (int lvl = 1; lvl < n; ++lvl)
        if (g->MeshForLevel(lvl, mr) == &mesh) { want = lvl; break; }
    for (int step = 1; step < n; ++step) {
        for (int lvl : {want + step, want - step}) {
            if (lvl < 0 || lvl >= n) continue;
            const Mesh* m = g->MeshForLevel(lvl, mr);
            if (!m || m == &mesh || m->vertices.empty()) continue;
            if (const MeshEntry* c = ResidentMesh(*m)) { ++m_stats.lodFallbacks; m_lastDeferred = true; return c; }
        }
    }
    // Else a coarser level that may go up now: the coarsest first (the smallest upload, like the coarse mip levels of a
    // streamed picture).
    for (int lvl = n - 1; lvl >= 1; --lvl) {
        const Mesh* m = g->MeshForLevel(lvl, mr);
        if (!m || m == &mesh || m->vertices.empty()) continue;
        if (const MeshEntry* c = MeshFor(*m, false)) { ++m_stats.lodFallbacks; return c; }
    }
    m_lastDeferred = true;
    return nullptr;
}

void SceneRenderer::StreamMeshes() {
    // Newly loaded cells: their meshes (coarsest LOD level first) go up in what is left of this frame's cap, before the
    // objects come into view. What does not fit waits for the next frame.
    auto& fresh = WorldStreamer::LoadedCellRoots();
    m_prefetchRoots.insert(m_prefetchRoots.end(), fresh.begin(), fresh.end());
    m_cellRoots.insert(m_cellRoots.end(), fresh.begin(), fresh.end());
    fresh.clear();
    std::vector<const Mesh*> order;
    // A loaded cell's meshes are not forgotten by age while the cell lives (they were, 300 frames after the prefetch, so a
    // cell loaded behind the camera uploaded again when it was finally looked at). Only the budget drops them, the least
    // recently drawn first; an unloaded cell's root is gone and its meshes age out like any deleted object's.
    if ((m_frame % 100u) == 0u) {
        std::size_t kept = 0;
        for (std::uint64_t id : m_cellRoots) {
            GameObject* root = GameObject::FromInstanceId(id);
            if (!root) continue;
            m_cellRoots[kept++] = id;
            auto touch = [&](GameObject& go) {
                StreamedMeshesOf(go, order);
                for (const Mesh* m : order) {
                    auto it = m_meshLinks.find(m);
                    if (it != m_meshLinks.end()) it->second.lastUse = m_frame;   // the link only: the entry's age is the budget's
                }
            };
            touch(*root);
            root->ForEachDescendant(touch);
        }
        m_cellRoots.resize(kept);
    }
    std::size_t done = 0;
    for (; done < m_prefetchRoots.size(); ++done) {
        GameObject* root = GameObject::FromInstanceId(m_prefetchRoots[done]);
        if (!root) continue;
        bool full = false;
        auto visit = [&](GameObject& go) {
            if (full) return;
            StreamedMeshesOf(go, order);
            for (const Mesh* m : order) {
                if (m->vertices.empty() || m->triangles.size() < 3) continue;
                const std::uint32_t before = m_stats.meshUploads;
                MeshFor(*m, false);
                if (m_lastDeferred) { full = true; return; }
                if (m_stats.meshUploads != before) ++m_stats.meshPrefetched;
            }
        };
        visit(*root);
        root->ForEachDescendant(visit);
        if (full) break;   // this root again next frame (its uploaded meshes are found at once)
    }
    m_prefetchRoots.erase(m_prefetchRoots.begin(), m_prefetchRoots.begin() + (std::ptrdiff_t)done);
}

void SceneRenderer::EvictToBudget() {
    if (m_meshBytes > MeshBudgetBytes()) {
        // The entries not drawn this frame, least recently drawn first; their links let go of them.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> byAge;   // (last use, key)
        for (const auto& kv : m_meshes)
            if (kv.second.lastUse < m_frame && kv.second.vb.Valid()) byAge.push_back({kv.second.lastUse, kv.first});
        std::sort(byAge.begin(), byAge.end());
        std::unordered_set<std::uint64_t> drop;
        std::uint64_t bytes = m_meshBytes;
        for (const auto& a : byAge) {
            if (bytes <= MeshBudgetBytes()) break;
            bytes -= std::min(bytes, m_meshes[a.second].bytes);
            drop.insert(a.second);
        }
        for (auto it = m_meshLinks.begin(); it != m_meshLinks.end();) {
            if (it->second.entry && drop.count(it->second.key)) it = m_meshLinks.erase(it);   // the entry goes below
            else ++it;
        }
        for (std::uint64_t k : drop) {   // an entry no link held any more
            auto e = m_meshes.find(k);
            if (e == m_meshes.end()) continue;
            m_dev.Destroy(e->second.vb); m_dev.Destroy(e->second.ib);
            m_meshBytes -= std::min(m_meshBytes, e->second.bytes);
            m_meshes.erase(e);
        }
        m_stats.meshEvicted = (std::uint32_t)drop.size();
    }
    m_stats.meshResidentBytes = m_meshBytes;
}

void SceneRenderer::DropLinkEntry(MeshLink& l) {
    if (!l.entry) return;
    if (l.entry->refs > 0) --l.entry->refs;
    if (l.entry->refs == 0) {   // no object draws this content any more (an edited mesh): free it now
        m_dev.Destroy(l.entry->vb);
        m_dev.Destroy(l.entry->ib);
        m_meshBytes -= std::min(m_meshBytes, l.entry->bytes);
        m_meshes.erase(l.key);
    }
    l.entry = nullptr;
    l.key = 0;
}

// A picture on the device at the level the streamer planned (DDS pictures compressed where the device samples them).
TextureHandle SceneRenderer::TextureFor(const std::string& name) { return m_streamer->Get(name); }

// The sampler of a picture: its import Filter (point, bilinear, trilinear), Wrap and anisotropy (the GL renderer's
// ApplyTextureSampling); `pixel` (a material's Pixel filter) makes it crisp whatever the picture says.
SamplerDesc SceneRenderer::SamplerFor(TextureHandle t, bool pixel) const { return m_streamer->SamplerFor(t, pixel); }

bool SceneRenderer::Render(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                           const GameObject* ignore, std::uint8_t* rgbaTopDown, int samples) {
    ++m_renderCalls;
    const int stream = m_readStream;
    if (stream >= 0) {
        // A stream that has not drawn for a while (another view drew many frames since, or a second went by) would show a
        // picture from back then: it starts again and this frame waits for its own picture.
        const auto now = std::chrono::steady_clock::now();
        auto seen = m_streamUse.find(stream);
        if (seen != m_streamUse.end() &&
            (m_renderCalls - seen->second.call > 24 || now - seen->second.at > std::chrono::seconds(1)))
            m_dev.StreamDrop(stream);
        m_streamUse[stream] = StreamUse{m_renderCalls, now};
        // The CPU copies of the pictures the views copied in earlier frames, queued before this frame's draws: they wait
        // only for frames the GPU has had time to finish.
        if (m_dev.StreamRead(stream) > 0) m_dev.Frame();
    }
    RenderTargetHandle picture;
    if (!Draw(scene, vp, eye, w, h, clear, ignore, samples, picture)) return false;
    if (stream >= 0 && m_dev.StreamCopy(stream, picture)) {
        m_dev.Frame();   // draw this frame and copy its picture on the GPU; nothing waits
        if (m_dev.Failed()) { m_error = m_dev.LastError(); return false; }
        if (m_dev.StreamLatest(stream, rgbaTopDown, w, h)) { m_stats.readBackStreamed = true; return true; }
        // Nothing of this size has arrived yet (the stream's first frame, a new size): wait for this frame's picture once.
    }
    // Draw and copy the picture back (the device runs the frames this takes).
    m_stats.readBackWaited = true;
    if (!m_dev.ReadRenderTarget(picture, rgbaTopDown)) { m_error = m_dev.LastError(); return false; }
    if (m_dev.Failed()) { m_error = m_dev.LastError(); return false; }
    return true;
}

// The copy into a window or the host's texture: one full-screen pass of the finished picture (post.okayshader with a
// plain copy surface), in the view before the device's own read-back view.

bool SceneRenderer::RenderTo(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                             const GameObject* ignore, RenderTargetHandle display, bool flipRows, int samples) {
    if (!display.Valid()) { m_error = "no target to present into"; return false; }
    if (!m_presentProg.Valid() && !m_presentProg.Build(m_dev, "post", kPresentSurfaceText)) {
        m_error = "present pass: " + m_presentProg.Error();
        return false;
    }
    if (!m_quad.Valid() && !m_quad.Make(m_dev)) { m_error = "present pass: " + m_dev.LastError(); return false; }
    RenderTargetHandle picture;
    if (!Draw(scene, vp, eye, w, h, clear, ignore, samples, picture)) return false;
    const Caps& caps = m_dev.GetCaps();
    const std::uint16_t view = (std::uint16_t)(caps.maxViews >= 4 ? caps.maxViews - 2 : 254);
    ViewDesc v;
    v.target = display;
    v.width = w; v.height = h;
    m_dev.SetView(view, v);
    // post.okayshader reads v = 0 at the bottom row (u_uvFlip on devices whose rows start at the top); `flipRows` turns the
    // picture over for a host texture whose rows start at the top on a device whose pictures start at the bottom.
    const bool flip = (caps.originBottomLeft ? false : true) != flipRows;
    m_presentProg.Uniform4("u_uvFlip", flip ? 1.0f : 0.0f);
    m_presentProg.Uniform4("u_time", 0.0f);
    SamplerDesc sd;
    sd.clamp = true; sd.linear = false;
    m_presentProg.Texture("src", m_dev.RenderTargetColor(picture), sd);
    m_quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    m_presentProg.Submit(view, st);
    m_dev.Frame();
    if (m_dev.Failed()) { m_error = m_dev.LastError(); return false; }
    return true;
}

bool SceneRenderer::Draw(const Scene& scene, const Mat4& vp, const Vec3& eye, int outW, int outH, const float clear[4],
                         const GameObject* ignore, int samples, RenderTargetHandle& picture) {
    // (a probe's frames inside this one set their own and put these back: Draw runs nested for them)
    const Scene* const outerScene = m_frameScene;
    const GameObject* const outerIgnore = m_frameIgnore;
    struct PutBack { SceneRenderer* r; const Scene* s; const GameObject* i; ~PutBack() { r->m_frameScene = s; r->m_frameIgnore = i; } } putBack{this, outerScene, outerIgnore};
    m_frameScene = &scene;
    m_frameIgnore = ignore;
    // `outW` x `outH`: the picture asked for. `w` x `h` (set below): the size drawn, smaller at a render scale below 1.
    int w = outW, h = outH;
    // Reflection probes first: a probe that changed is drawn again in frames of its own (this function, once per face),
    // before anything of this frame is submitted.
    // The data picture too (split-sum table, light masks, light probes; GPU light probes drawn when the scene changed): its
    // captures are Draws as well, so all of them run before this frame makes its own targets.
    if (!m_bakingProbe && m_prog.Valid()) {
        UpdateReflectionProbes(scene);
        m_probesOn = UpdateLightData(scene);
        UpdateDecals(scene, vp, eye);
    }
    m_error.clear();
    m_stats = Stats{};
    m_eyeFrame = eye;
    m_waterFrame = WaterFrame{};
    m_distanceEarly = false;
    if (!m_bakingProbe) {
        m_stats.reflectionProbes = (std::uint32_t)m_frameProbes.size();
        m_stats.reflectionProbeBakes = m_probeBakesThisFrame;
        m_stats.lightProbeBakes = m_lightProbeBakesThisFrame;
    }
    ++m_frame;
    m_frameUploadBytes = 0;
    ReloadChanged();   // OKAY_SHADER_DIR: an edited program (lit, shadow, their variants, a pass) is built again
    FollowSettings(false);   // DisplaySettings' renderer switches changed (the editor, a game's options): from this frame
    // This renderer draws the view under the water itself: the Water component then leaves the scene's fog alone.
    if (!m_bakingProbe) Water::RendererDrawsUnderwater() = m_screenSettings.water.underwater && WaterSurfaces();
    if (!m_prog.Valid()) { m_error = "Init() did not succeed"; return false; }
    const Caps& caps = m_dev.GetCaps();
    const auto& rs = scene.renderSettings;
    if (samples < 1) samples = 1;
    // The anti-aliasing mode (ScreenEffects.hpp): TAA, edge smoothing and off draw one sample; MSAA at least four.
    // A probe's capture (m_bakingProbe) draws plain pictures: no anti-aliasing, SSR, AO, volumetric fog or glow, and it
    // touches no view's history.
    const AntiAliasing aa = m_bakingProbe ? AntiAliasing::Off : m_screenSettings.antiAliasing;
    if (aa == AntiAliasing::Temporal || aa == AntiAliasing::EdgeSmoothing || aa == AntiAliasing::Off) samples = 1;
    else if (aa == AntiAliasing::Msaa && samples < 4) samples = 4;
    if (samples > caps.maxSamples) samples = caps.maxSamples;
    const bool taaOn = aa == AntiAliasing::Temporal, ssrOn = !m_bakingProbe && m_screenSettings.ssr.on;
    if (!taaOn && !m_bakingProbe) m_screenFx.ResetHistory();

    // The frame passes, made on first use. One that cannot be built is reported once and left out from then on (the frame
    // is complete without it), as the old renderers do with their RHI passes.
    auto ensure = [&](bool& tried, bool& ok, const char* what, auto&& make) {
        if (tried) return ok;
        tried = true;
        std::string why;
        ok = (m_quad.Valid() || m_quad.Make(m_dev)) && make(why);
        if (!ok) Log::Error("[OkayRenderer] ", what, ": ", why.empty() ? m_dev.LastError() : why);
        return ok;
    };
    auto screenReady = [&]() {
        return ensure(m_screenTried, m_screenOk, "screen effects", [&](std::string& why) {
            bool k = m_screenFx.Init(m_dev);
            if (!k) { why = m_screenFx.Error(); return false; }
            for (int mode = 0; mode < 3 && k; ++mode) {
                k = m_motionProg[mode].Build(m_dev, "motion", std::string(), {{"MODE", (float)mode}});
                if (!k) { why = m_motionProg[mode].Error(); break; }
                // The SKINNED variant only where the lit program has one (GPU skinning on this device).
                if (m_skinProg.Valid()) m_motionSkinProg[mode].Build(m_dev, "motion", std::string(), {{"MODE", (float)mode}, {"SKINNED", 1.0f}});
                // The INSTANCED variant where the device draws instances (without it: one draw per object, as before).
                if (caps.instancing) m_motionInstProg[mode].Build(m_dev, "motion", std::string(), {{"MODE", (float)mode}, {"INSTANCED", 1.0f}});
            }
            if (k) m_motionDeformProg.Build(m_dev, "motion", std::string(), {{"MODE", 0.0f}, {"DEFORMED", 1.0f}});
            return k;
        });
    };
    // The linear depth program (the post chain's depth and the occluders' picture).
    auto linearDepthReady = [&]() {
        return ensure(m_depthTried, m_depthOk, "linear depth pass",
                      [&](std::string& why) { const bool k = m_depthProg.Build(m_dev, "lineardepth"); if (!k) why = m_depthProg.Error(); return k; });
    };
    if (OcclusionCulling()) linearDepthReady();   // built now: building runs a device frame, never inside this frame's passes
    // Round 10: particles with soft edges read the distance picture too.
    const bool softParticlesWanted = m_drawParticles && m_screenSettings.softParticles && !m_bakingProbe && ParticleFramePass::WantsSoftEdges(scene);
    if (softParticlesWanted) linearDepthReady();
    // ... and lit particles that take the sun's shadow need its cascades, also in a frame whose shadows the rays trace.
    bool particleSunShadow = false;
    if (m_drawParticles && m_screenSettings.particleLighting && !m_bakingProbe)
        for (const auto& up : scene.Objects()) {
            const ParticleSystem* ps = up && up->ActiveInHierarchy() ? up->GetComponent<ParticleSystem>() : nullptr;
            if (ps && ps->enabled && ps->lighting > 0.0f && ps->receiveShadows && ps->AliveCount() > 0) { particleSunShadow = true; break; }
        }
    // The post chain (bloom, grading, exposure, ...) wants linear colour out of the mesh shader into a float target when
    // the filmic tone curve is on; with everything off the frame takes the plain RGBA8 path (the OpenGL renderer's rule).
    // Volumetric fog wanted (built below): with the filmic curve it needs the frame in linear light (the HDR chain), so
    // the fog is added before the tone curve, as lit adds its analytic fog.
    const bool volWanted = !m_bakingProbe && m_screenSettings.fog.on && FogActive(rs) && m_dev.GetComputeCaps().compute;
    // The lens flare (round 9) runs inside the chain; on its own it starts the chain only while the sun is in front of the
    // camera, near or in the picture (camfx::FlareEdgeFade), and the sky is drawn: other bright light flares wherever the
    // chain runs anyway, so a scene with no post effects and no sun in view keeps the plain path.
    const LightSample* flareSunL = SceneLights::Sun();
    camfx::SunPlace flareSun;
    if (flareSunL && rs.skybox && rs.post.lensFlare && rs.post.lensFlareStrength > 0.0f && m_screenSettings.camera.lensFlare) {
        const Vec3 ts = flareSunL->dir.Normalized() * -1.0f;
        flareSun = camfx::SunInPicture(vp.m, ts.x, ts.y, ts.z, rs.skySunDisc * 0.0174532925f);
    }
    const bool flareSunWanted = !m_bakingProbe && camfx::FlareEdgeFade(flareSun) > 0.0f;
    const bool chain = !m_bakingProbe &&   // a probe's pictures: the lit colours, no post effects
        (PostActive(rs) || aa == AntiAliasing::EdgeSmoothing || (volWanted && rs.tonemap) || flareSunWanted) &&
        ensure(m_postTried, m_postOk, "post chain", [&](std::string& why) { const bool k = m_post.Init(m_dev); if (!k) why = m_post.Error(); return k; });
    const bool hdr = chain && rs.tonemap;
    // Volumetric fog (VolumetricFog.hpp) where the scene has fog and the device has compute: it replaces lit's analytic fog
    // this frame (which stays the fallback). Its programs are built now: building runs a device frame.
    const bool volOn = volWanted && (hdr || !rs.tonemap) && linearDepthReady() &&
        ensure(m_volTried, m_volOk, "volumetric fog", [&](std::string& why) { const bool k = m_volFog.Init(m_dev); if (!k) why = m_volFog.Error(); return k; });
    // Round 13: light spread under the surface (sss.okayshader) where the scene has a Subsurface material with a Light
    // Spread. Its programs are built now: building runs a device frame.
    m_sssFrame = false;
    if (!m_bakingProbe && m_screenSettings.subsurfaceBlur && SceneHasSubsurface(scene) && screenReady())
        m_sssFrame = ensure(m_sssTried, m_sssOk, "subsurface blur", [&](std::string& why) {
            if (!m_screenFx.InitSubsurface()) { why = m_screenFx.Error(); return false; }
            if (!m_motionProg[3].Build(m_dev, "motion", std::string(), {{"MODE", 3.0f}})) { why = m_motionProg[3].Error(); return false; }
            if (m_skinProg.Valid()) m_motionSkinProg[3].Build(m_dev, "motion", std::string(), {{"MODE", 3.0f}, {"SKINNED", 1.0f}});
            if (caps.instancing) m_motionInstProg[3].Build(m_dev, "motion", std::string(), {{"MODE", 3.0f}, {"INSTANCED", 1.0f}});
            CutVariantOf(m_motionProg[3]);
            return true;
        });
    // Round 13: the see-through items mixed in any order (oit.okayshader); its composite built now.
    const bool oitReady = !m_bakingProbe && m_screenSettings.blendedTransparency &&
        ensure(m_oitTried, m_oitOk, "see-through in any order",
               [&](std::string& why) { const bool k = m_oitProg.Build(m_dev, "oit"); if (!k) why = m_oitProg.Error(); return k; });
    // Round 13: light bounced on the screen (ssgi.okayshader); its programs built now (building runs a device frame).
    const bool ssgiReady = !m_bakingProbe && m_screenSettings.screenGi.on && screenReady() &&
        ensure(m_ssgiTried, m_ssgiOk, "bounced light on screen", [&](std::string& why) {
            if (!m_screenFx.InitScreenGi()) { why = m_screenFx.Error(); return false; }
            if (!m_motionProg[4].Build(m_dev, "motion", std::string(), {{"MODE", 4.0f}})) { why = m_motionProg[4].Error(); return false; }
            if (m_skinProg.Valid()) m_motionSkinProg[4].Build(m_dev, "motion", std::string(), {{"MODE", 4.0f}, {"SKINNED", 1.0f}});
            if (caps.instancing) m_motionInstProg[4].Build(m_dev, "motion", std::string(), {{"MODE", 4.0f}, {"INSTANCED", 1.0f}});
            CutVariantOf(m_motionProg[4]);
            return true;
        });
    // The render scale (UpscaleSettings; docs "Render scale and dynamic resolution"): with TAA the frame is drawn smaller
    // and TAA brings it to the output's size. Dynamic: the scale follows the frame time (the GPU's where it is measured,
    // else the device's CPU time for the last frame).
    float scale = 1.0f;
    if (taaOn && !m_bakingProbe && screenReady()) {   // (built now: building runs a device frame)
        const UpscaleSettings& up = m_screenSettings.upscale;
        if (up.dynamic) {
            const FrameStats fs = m_dev.LastFrame();
            scale = m_scaleCtl.Update(fs.gpuMs > 0.0 ? fs.gpuMs : fs.cpuMs, up);
        } else {
            scale = up.renderScale;
            m_scaleCtl.Reset(std::min(std::max(scale, up.minScale), up.maxScale));
        }
    }
    DrawnSize(outW, outH, scale, w, h);
    if (w == outW && h == outH) scale = 1.0f;
    m_lastScale = scale;
    m_stats.renderScale = scale;
    m_stats.renderWidth = (std::uint32_t)w; m_stats.renderHeight = (std::uint32_t)h;
    // Below full scale the material pictures are read at sharper mip levels (the levels a full-size frame would pick).
    const float mipBiasU[4] = {scale < 1.0f ? std::log2(scale) : 0.0f, 0.0f, 0.0f, 0.0f};
    if (w <= 0 || h <= 0 || !EnsureTargets(w, h, hdr, samples, chain)) {
        m_error = "the colour target could not be made: " + m_dev.LastError();
        return false;
    }
    m_stats.hdr = hdr;
    m_stats.samples = (std::uint32_t)samples;
    // Our matrices are OpenGL's (clip z from -w to w): the device's depth range is folded into them here, so the programs
    // are the same text on every backend.
    const Mat4 toDevice = DeviceClip(caps);

    // Forget static meshes not drawn for a while (deleted objects, replaced meshes).
    if ((m_frame % 300u) == 0u) {
        for (auto it = m_meshLinks.begin(); it != m_meshLinks.end();) {
            if (m_frame - it->second.lastUse > 300u) { DropLinkEntry(it->second); it = m_meshLinks.erase(it); }
            else ++it;
        }
        for (auto it = m_skinMeshes.begin(); it != m_skinMeshes.end();) {
            if (m_frame - it->second.lastUse > 300u) { m_dev.Destroy(it->second.vb); it = m_skinMeshes.erase(it); }
            else ++it;
        }
        for (auto it = m_frameSamples.begin(); it != m_frameSamples.end();) {
            if (m_frame - it->second.frame > 300u) it = m_frameSamples.erase(it);
            else ++it;
        }
    }

    // Each camera keeps its own remembered LOD levels (the host's view id); a probe's six pictures share one.
    visibility::Build(scene, vp, eye, w, h, visibility::RenderViewFovY(), ignore,
                      m_bakingProbe ? (int)visibility::kViewCapture : visibility::RenderViewId());
    const visibility::Frame& vis = visibility::Current();
    // Round 11: the frame's see-through shadow casters go into the tint maps (drawn after the depth atlases, below).
    const bool tintMapsOk = ShadowsEnabled() && m_tintOk && caps.backend != Backend::Noop;
    m_tintFrame = m_screenSettings.seeThroughShadows && tintMapsOk;
    // (round 12: with ray tracing on, the cut-out casters too: the shadow rays cannot read their pictures)
    GatherTintCasters(scene, ignore, m_rtOn && m_rtWanted && RayTracing());
    if (m_tintCasters.empty()) m_tintFrame = false;   // (nothing see-through casts: every caster rule is as before)
    PrepareCutouts(scene);   // round 12
    // Round 12: particle systems that cast shadows draw their puffs into the tint maps (ParticleFramePass::DrawShadowTint).
    m_tintParticles = tintMapsOk && m_screenSettings.particleShadows && m_drawParticles && m_particlesOk && !m_bakingProbe &&
                      ParticleFramePass::WantsShadows(scene);
    // Custom surfaces' programs are built (or rebuilt after an edit) before anything of this frame is submitted: making a
    // program runs a device frame to surface driver errors, which must not cut this frame in two.
    for (const visibility::Item& it : vis.items)
        if (it.mr && it.mesh && it.mr->shader == MeshRenderer::Shader::Custom)
            CustomFor(it.mr->customShader, it.go && GpuSkin(it.go, *it.mesh, it.batched) != nullptr);
    // The water's programs (lit WATER, the ocean, the caustics, the underwater pass), when a Water is in view: built now.
    for (const visibility::Item& it : vis.items)
        if (WaterSurfaces() && it.go && !it.batched && it.mr && it.go->GetComponent<Water>() != nullptr) { BuildWaterProgram(); break; }

    // ---- image-based light and light probes ----------------------------------------------------------------------------
    // The ambient colours (also the environment of a scene without a sky), then the environment atlas, baked again only when
    // the sky changed: in a device frame of its own, so before anything of this frame is submitted.
    Vec3 amb = SceneLights::AmbientColor();
    if (amb.x + amb.y + amb.z < 1e-4f) amb = Vec3{0.35f, 0.36f, 0.40f};
    Vec3 ambSky, ambGround;
    SceneAmbientColors(rs, amb, ambSky, ambGround);
    // The physical sky's tables (Sky.hpp), drawn again when the sun or the camera's height moved: in a device frame of their
    // own, before the environment bake (which draws that sky into its cube).
    // This frame's sky settings: the renderer's (the switches, OKAY_ATMOSPHERE / OKAY_CLOUDS) with the scene's own
    // (Scene::RenderSettings skyAtmosphere, skySunStrength, skyGroundAlbedo; the editor's Sky panel).
    m_skyFrame = m_screenSettings.sky;
    m_skyFrame.atmosphere = m_skyFrame.atmosphere && rs.skyAtmosphere;
    m_skyFrame.sunIlluminance = std::max(rs.skySunStrength, 0.0f);
    m_skyFrame.model.groundAlbedo = Vec3{rs.skyGroundAlbedo.r, rs.skyGroundAlbedo.g, rs.skyGroundAlbedo.b};
    const bool physSky = m_skyOk && m_sky.UpdatePhysical(scene, m_skyFrame, eye, m_quad);
    m_stats.atmosphere = physSky;
    // The sun's light as it reaches the camera: its colour (taken as the overhead sun's) through the air's transmittance for
    // its height now over the overhead one's (reddened toward the horizon) with the physical sky; as it is otherwise. The
    // volumetric fog's sunlight and the lens flare's star.
    auto SunLightThroughAir = [&](const Vec3& color, const Vec3& towardSun) {
        if (!physSky || !m_sky.Parts()) return color;
        const SkySettings& ss = m_skyFrame;
        const float alt = std::max(eye.y * ss.metresPerUnit * 0.001f, 0.002f);
        const Vec3 tNow = atmosphere::SunTransmittance(ss.model, alt, towardSun);
        const Vec3 tUp = atmosphere::SunTransmittance(ss.model, alt, Vec3{0, 1, 0});
        return Vec3{color.x * tNow.x / std::max(tUp.x, 1e-4f), color.y * tNow.y / std::max(tUp.y, 1e-4f),
                    color.z * tNow.z / std::max(tUp.z, 1e-4f)};
    };
    const std::uint32_t bakesBefore = m_env.Bakes();
    const bool envOn = m_envOk && m_skyOk && m_env.Update(scene, ambSky, ambGround, m_sky, m_quad);
    m_stats.environment = envOn;
    m_stats.environmentBaked = m_env.Bakes() != bakesBefore;
    // The data picture (split-sum table, light masks, light probes; GPU probes drawn when the scene changed). A capture
    // keeps the frame's own: a light probe's capture reads no probes (one bounce, as the CPU bake).
    const bool probesOn = m_probesOn && !m_bakingLightProbe;   // UpdateLightData ran at the top of this function
    m_stats.probes = probesOn;
    // Screen ambient occlusion in lit (on the ambient light only): last frame's horizon-based AO of this camera's view slot,
    // when this frame computes it again; the post passes then do not multiply it onto the frame.
    TextureHandle litAoTex;
    float litAoU[4] = {0, 0, 0, 0};
    Mat4 litAoPrevVp;
    {
        const bool aoWantedNow = m_screenSettings.ao && (chain ? rhi::PostSettingsFor(rs, hdr).ao : SSAOEnabled());
        const int slot = (!m_bakingProbe && aoWantedNow && m_screenSettings.aoHorizon) ? FindViewSlot(vp, outW, outH) : -1;
        float strength = 1.0f, power = 1.0f;
        if (slot >= 0) litAoTex = m_post.HorizonAo(w, h, hdr, slot, strength, power);
        if (litAoTex.Valid()) {
            litAoU[0] = 1.0f; litAoU[1] = strength; litAoU[2] = power; litAoU[3] = caps.originBottomLeft ? 0.0f : 1.0f;
            litAoPrevVp = m_views[slot].vp;
        }
        m_post.SetAoToFrame(!litAoTex.Valid());
        m_stats.aoInLit = litAoTex.Valid();
    }
    // Texture streaming: every picture a visible object uses, with the object's box and how often the picture repeats
    // across it; the planner picks each picture's base level (TextureStreamer, before any picture is bound this frame).
    m_streamer->BeginFrame(vp, eye, h);
    for (const visibility::Item& it : vis.items) {
        const MeshRenderer* mr = it.mr;
        if (!mr) continue;
        const Vec3 size = it.box.Size();
        const float longest = std::max(size.x, std::max(size.y, size.z));
        const float uv = m_streamer->UvScale(it.mesh, mr->tiling.x, mr->tiling.y, mr->triplanar, longest);
        for (const std::string* n : {&mr->texture, &mr->normalMap, &mr->specularMap, &mr->aoMap, &mr->metallicRoughnessMap, &mr->emissiveMap})
            if (!n->empty()) m_streamer->Use(*n, it.box, uv);
        for (const std::string& n : mr->slotTextures) if (!n.empty()) m_streamer->Use(n, it.box, uv);
    }
    m_streamer->Plan();

    // ---- the lights: the gathered list, or the global sun when the scene has none (as the GL renderer does) ----------
    std::vector<LightSample> lights;
    int sunIndex = -1;
    m_lightPlace.clear();   // a light's place in SceneLights::List() -> its place in `lights` (-1: not kept)
    if (SceneLights::List().empty()) {
        LightSample s;
        s.type = 0;
        s.dir = SceneLight::Direction();
        s.color = Vec3{0.85f, 0.85f, 0.85f};
        lights.push_back(s);
        sunIndex = 0;
        m_lightImportance.clear();
    } else {
        // The fixed list takes 16 lights, the light clusters up to kMaxClusterLights (ClusteredLighting): the most
        // important to this view (ChooseLights: directional lights first, then by brightness, reach and distance, a light
        // kept last frame counting a little more), most important first (the clusters keep the first 32 per cluster).
        const std::vector<LightSample>& all = SceneLights::List();
        const std::size_t maxLights = m_clusterOn ? (std::size_t)kMaxClusterLights : 16u;
        ChooseLights(all, vp, eye, maxLights, m_lightKept, m_lightOrder, &m_lightImportance);
        m_lightPlace.assign(all.size(), -1);
        for (std::size_t k = 0; k < m_lightOrder.size(); ++k) {
            m_lightPlace[(std::size_t)m_lightOrder[k]] = (int)k;
            lights.push_back(all[(std::size_t)m_lightOrder[k]]);
        }
        m_stats.lightsDropped = (std::uint32_t)(all.size() - lights.size());
        const int si = SceneLights::SunIndex();
        sunIndex = si >= 0 && si < (int)all.size() ? m_lightPlace[(std::size_t)si] : -1;
    }
    auto placeOf = [&](int sceneIndex) {   // SceneLights::List() place -> `lights` place (-1: not kept)
        return sceneIndex >= 0 && sceneIndex < (int)m_lightPlace.size() ? m_lightPlace[(std::size_t)sceneIndex] : -1;
    };
    m_stats.lights = (std::uint32_t)lights.size();

    // ---- ray tracing: the frame's scene for the rays (RayTracing()); when it traces, the rays replace the sun's cascades ----
    m_rtFrame = RayTracingPrepare(scene, ignore, w, h);
    if (!m_rtFrame && m_stats.cutoutTintCasters > 0) {   // (not traced after all: the depth atlases hold the cut-outs' holes)
        DropTintCutouts();
        if (m_tintCasters.empty()) m_tintFrame = false;
    }
    const bool tintMaps = m_tintFrame || m_tintParticles;   // the tint maps are drawn this frame (meshes, particles or both)

    // ---- the sun's cascades -------------------------------------------------------------------------------------------
    ShadowPlan plan;
    bool shadowOn = false, localOn = false;
    bool fogCascades = false;   // a traced frame's cascades, drawn for the volumetric fog only
    int sunTintCascades = 0;    // round 11: the sun's shadow tint map is drawn (its cascades), and the local lights'
    bool localTint = false;
    if (ShadowsEnabled()) {
        GatherCasters(scene, ignore);   // the frame's casters, once: every cascade and tile below tests only these
        const int maxTex = (int)std::min<std::uint32_t>(caps.maxTextureSize ? caps.maxTextureSize : 4096u, 8192u);
        // With the light clusters every light may cast and the local atlas may grow to 8 x 8 tiles; the fixed list: 16, 4 x 4.
        PlanShadows(scene, vp, eye, plan, maxTex, m_clusterOn ? ShadowPlan::kMaxLocalGrid : ShadowPlan::kLocalGrid,
                    &m_lightImportance);
        if (m_rtFrame) RayTracingPickLocal(plan, lights);   // spot / point lights whose shadows the rays trace (no tiles)
        const int S = plan.cascadeSize;
        // (the fog's, the lit particles', and round 11: the depths the sun's shadow tint is compared with)
        const bool forFog = m_rtFrame && (volOn || particleSunShadow || tintMaps) && plan.cascades <= 4;
        if (plan.cascades > 0 && S > 0 && (!m_rtFrame || forFog) && EnsureShadowAtlas(S * plan.cascades, S)) {
            shadowOn = !m_rtFrame;
            fogCascades = m_rtFrame;
            const std::uint16_t view0 = m_rtFrame ? kFogCascadeView : 0;
            // The shadow cache: a cascade whose key (its matrices and every caster in it) equals the one last drawn in its
            // tile keeps its depths. When all are drawn, one clear for the atlas as before; when only some are, each of
            // those is drawn in a view the size of its tile, cleared alone (bgfx clears a view's whole rectangle).
            const std::uint64_t atlasId = ((std::uint64_t)m_shadow.id << 32) ^ (std::uint64_t)(S * plan.cascades) ^ ((std::uint64_t)S << 16);
            std::uint64_t key[4] = {0, 0, 0, 0};
            bool keep[4] = {false, false, false, false};
            int kept = 0;
            for (int c = 0; c < plan.cascades && c < 4; ++c) {
                const Mat4 cascadeToDevice = AtlasTileClip(c, 0, plan.cascades, 1) * toDevice;
                if (m_screenSettings.shadowCache) {
                    key[c] = ShadowViewKey(scene, ignore, plan.cascade[c].vp, cascadeToDevice, nullptr,
                                           SmallCasterTexels() * plan.cascade[c].texelWorld, atlasId);
                    m_stats.casterTests += (std::uint32_t)m_frameCasters.size();
                }
                keep[c] = key[c] != 0 && key[c] == m_cascadeKey[c];   // (a traced frame's fog cascades are the same depths)
                kept += keep[c] ? 1 : 0;
            }
            // The casters culled on the GPU (compute, indirect draws), only when a cascade is drawn: with every cascade
            // kept the pass had nothing to draw for, yet uploaded every caster and ran its two dispatches each frame.
            m_cullActive = kept < plan.cascades && GpuShadowCulling() && GpuCastersPrepare(scene, ignore, plan);
            for (int c = 0; c < plan.cascades; ++c) {
                const std::uint16_t cv0 = (std::uint16_t)(view0 + c);
                const Mat4 cascadeToDevice = AtlasTileClip(c, 0, plan.cascades, 1) * toDevice;
                ViewDesc v;
                v.target = m_shadow;
                if (kept == 0) {
                    // Every cascade view covers the whole atlas, scissored to its tile; the first clears the atlas once.
                    v.width = S * plan.cascades; v.height = S;
                    v.scissorX = c * S; v.scissorY = 0; v.scissorWidth = S; v.scissorHeight = S;
                    v.clearDepth = c == 0;
                } else {
                    v.x = c * S; v.y = 0; v.width = S; v.height = S;   // its own tile only (kept: nothing drawn, no clear)
                    v.clearDepth = !keep[c];
                }
                m_dev.SetView(cv0, v);
                if (keep[c]) { ++m_stats.shadowViewsCached; continue; }
                ++m_stats.shadowViewsDrawn;
                m_stats.cascadesDrawn |= 1u << c;
                m_cascadeKey[c] = key[c];
                const Mat4 drawToDevice = kept == 0 ? cascadeToDevice : toDevice;
                // Geometry streaming: a caster whose mesh still waits for the upload cap (left out, or drawn with another
                // level) makes this cascade's depths provisional: it is not kept, so the shadow appears when the mesh does
                // (the cache used to keep the cascade without it until something moved).
                const std::uint32_t waiting = m_stats.meshDeferred + m_stats.lodFallbacks;
                DrawCasters(cv0, scene, ignore, plan.cascade[c].vp, drawToDevice, nullptr,
                            SmallCasterTexels() * plan.cascade[c].texelWorld);
                if (m_stats.meshDeferred + m_stats.lodFallbacks != waiting) m_cascadeKey[c] = 0;
                if (m_cullActive) GpuCastersDraw(cv0, c, drawToDevice * plan.cascade[c].vp);
            }
            m_cullActive = false;
            (shadowOn ? m_stats.cascades : m_stats.fogCascades) = (std::uint32_t)plan.cascades;
        }
        // Round 11: what the see-through casters let through of the sun, in the tint map's sun region: one view over the
        // region (cleared to white: all the light), the cascades side by side as in the depth atlas, each face compared
        // with the cascade's depths (this frame's or kept ones; a traced frame draws the cascades for it, above).
        if (tintMaps && (shadowOn || fogCascades) && m_lightData.Valid()) {
            int rx, ry, rw, rh;
            m_lightData.Region(5, rx, ry, rw, rh);
            ViewDesc tv;
            tv.target = m_lightData.Target();
            tv.x = rx; tv.y = ry; tv.width = rw; tv.height = rh;
            tv.clearColor = true;
            tv.clear[0] = tv.clear[1] = tv.clear[2] = 1.0f;
            tv.clear[3] = 0.0f;   // round 14: alpha the nearest caster's 1 - depth (0: none)
            m_dev.SetView(kSunTintView, tv);
            const Mat4 toMapBase = ShadowTexture(caps);
            const TextureHandle sunDepth = m_dev.RenderTargetDepth(m_shadow);
            for (int c = 0; c < plan.cascades && c < 4; ++c) {
                const float atlas[4] = {(float)c / (float)plan.cascades, 0.0f, 1.0f / (float)plan.cascades, 1.0f};
                m_stats.sunTintDraws += DrawShadowTint(kSunTintView, plan.cascade[c].vp, AtlasTileClip(c, 0, plan.cascades, 1) * toDevice,
                                                       toMapBase * plan.cascade[c].vp, atlas, 0.5f / (float)S, sunDepth, nullptr);
                if (m_tintParticles)   // round 12: the puffs facing the sun
                    m_stats.particleShadowBatches += (std::uint32_t)m_particles.DrawShadowTint(
                        kSunTintView, scene, plan.cascade[c].vp, AtlasTileClip(c, 0, plan.cascades, 1) * toDevice,
                        toMapBase * plan.cascade[c].vp, atlas, 0.5f / (float)S, sunDepth, nullptr, ignore, &SceneRenderer::TextureForCb, this);
            }
            sunTintCascades = plan.cascades;
        }
        // Spot / point / area lights: one perspective tile per spot light, six per point / area light (cube faces), in
        // the local atlas (PlanShadows assigns the tiles; the OpenGL renderer's local pass). One view per tile.
        const int T = plan.tileSize, G = plan.localGrid;
        if (!plan.local.empty() && T > 0 && EnsureLocalAtlas(T * G)) {
            localOn = true;
            const auto& L = SceneLights::List();
            // The shadow cache, as for the cascades: per tile the key of what it holds; a partial redraw draws each changed
            // tile in a view the size of the tile, cleared alone.
            const std::uint64_t atlasId = ((std::uint64_t)m_local.id << 32) ^ (std::uint64_t)(T * G) ^ ((std::uint64_t)G << 16);
            std::uint64_t tileKey[ShadowPlan::kMaxLocalTilesAll] = {};
            bool tileWanted[ShadowPlan::kMaxLocalTilesAll] = {};
            int tilesKept = 0, tilesWanted = 0;
            bool tileLive[ShadowPlan::kMaxLocalTilesAll] = {};   // its depths are this frame's (drawn or kept): the tint pass's tiles
            for (const LocalShadowGpu& ls : plan.local) {
                if (ls.light < 0 || ls.light >= (int)L.size()) continue;
                bool traced = false;
                for (int k = 0; k < 4; ++k) traced = traced || m_rtLocal[k] == ls.light;
                for (int f = 0; f < ls.tiles; ++f) {
                    const int t = ls.firstTile + f;
                    if (t < 0 || t >= G * G) continue;
                    if (traced || (m_giFrame && kLocalViewBase + t >= kGIRayView) || (fogCascades && kLocalViewBase + t >= kFogCascadeView) ||
                        (m_rtFrame && kLocalViewBase + t >= kRtWaterNormalView)) {
                        m_localKey[t] = 0;   // not drawn this frame: whatever is there is not this tile's
                        continue;
                    }
                    tileWanted[t] = true;
                    ++tilesWanted;
                    if (m_screenSettings.shadowCache) {
                        tileKey[t] = ShadowViewKey(scene, ignore, ls.vp[f], toDevice, &L[ls.light], 0.0f,
                                                   atlasId ^ ((std::uint64_t)t << 40));
                        m_stats.casterTests += (std::uint32_t)m_frameCasters.size();
                    }
                    if (tileKey[t] != 0 && tileKey[t] == m_localKey[t]) ++tilesKept;
                }
            }
            const bool partial = tilesKept > 0;
            if (!partial && tilesWanted > 0)   // the first drawn tile clears the whole atlas: no other tile keeps its depths
                for (int t = 0; t < ShadowPlan::kMaxLocalTilesAll; ++t) if (!tileWanted[t]) m_localKey[t] = 0;
            for (const LocalShadowGpu& ls : plan.local) {
                if (ls.light < 0 || ls.light >= (int)L.size()) continue;
                bool traced = false;   // ray tracing: its shadow is traced instead
                for (int k = 0; k < 4; ++k) traced = traced || m_rtLocal[k] == ls.light;
                if (traced) continue;
                for (int f = 0; f < ls.tiles; ++f) {
                    const int t = ls.firstTile + f;
                    if (m_giFrame && kLocalViewBase + t >= kGIRayView) continue;   // (those views are the probes')
                    if (fogCascades && kLocalViewBase + t >= kFogCascadeView) continue;   // (and these the fog's cascades)
                    if (m_rtFrame && kLocalViewBase + t >= kRtWaterNormalView) continue;   // (and these the water's traced reflections)
                    if (t < 0 || t >= G * G) continue;
                    const std::uint16_t view = (std::uint16_t)(kLocalViewBase + t);
                    const bool keepTile = tileWanted[t] && tileKey[t] != 0 && tileKey[t] == m_localKey[t];
                    ViewDesc v;
                    v.target = m_local;
                    if (!partial) {   // the whole atlas, scissored to the tile; the first tile's view clears it once
                        v.width = T * G; v.height = T * G;
                        v.scissorX = (t % G) * T; v.scissorY = (t / G) * T; v.scissorWidth = T; v.scissorHeight = T;
                        v.clearDepth = m_stats.localShadowTiles == 0;
                    } else {          // the tile's own rectangle, cleared alone when it is drawn again
                        v.x = (t % G) * T; v.y = (t / G) * T; v.width = T; v.height = T;
                        v.clearDepth = !keepTile;
                    }
                    m_dev.SetView(view, v);
                    ++m_stats.localShadowTiles;
                    tileLive[t] = true;
                    if (keepTile) { ++m_stats.shadowViewsCached; continue; }
                    ++m_stats.shadowViewsDrawn;
                    m_stats.localTilesDrawn |= std::uint64_t{1} << t;
                    m_localKey[t] = tileKey[t];
                    const std::uint32_t waiting = m_stats.meshDeferred + m_stats.lodFallbacks;
                    DrawCasters(view, scene, ignore, ls.vp[f], partial ? toDevice : AtlasTileClip(t % G, t / G, G, G) * toDevice, &L[ls.light]);
                    if (m_stats.meshDeferred + m_stats.lodFallbacks != waiting) m_localKey[t] = 0;   // a caster's mesh still waits
                }
            }
            // Round 11: what the see-through casters let through of each lamp, in the tint map's local region: one view over
            // the region (cleared to white: all the light), each tile at its depth tile's own place.
            if (tintMaps && m_lightData.Valid()) {
                int rx, ry, rw, rh;
                m_lightData.Region(6, rx, ry, rw, rh);
                ViewDesc tv;
                tv.target = m_lightData.Target();
                tv.x = rx; tv.y = ry; tv.width = rw; tv.height = rh;
                tv.clearColor = true;
                tv.clear[0] = tv.clear[1] = tv.clear[2] = 1.0f;
                tv.clear[3] = 0.0f;   // round 14: alpha the nearest caster's 1 - depth (0: none)
                m_dev.SetView(kLocalTintView, tv);   // (the device clears a set view also when nothing is drawn in it)
                const Mat4 toMapBase = ShadowTexture(caps);
                const TextureHandle localDepth = m_dev.RenderTargetDepth(m_local);
                for (const LocalShadowGpu& ls : plan.local) {
                    if (ls.light < 0 || ls.light >= (int)L.size()) continue;
                    for (int f = 0; f < ls.tiles; ++f) {
                        const int t = ls.firstTile + f;
                        if (t < 0 || t >= G * G || !tileLive[t]) continue;
                        const int col = t % G, row = t / G;
                        // The tile in the depth atlas as lit reads it (lit.okayshader's `org`).
                        const float atlas[4] = {(float)col / (float)G, (float)(caps.originBottomLeft ? G - 1 - row : row) / (float)G,
                                                1.0f / (float)G, 1.0f / (float)G};
                        m_stats.localTintDraws += DrawShadowTint(kLocalTintView, ls.vp[f], AtlasTileClip(col, row, G, G) * toDevice,
                                                                 toMapBase * ls.vp[f], atlas, 0.5f / (float)T, localDepth, &L[ls.light]);
                        if (m_tintParticles)   // round 12: the puffs facing the lamp
                            m_stats.particleShadowBatches += (std::uint32_t)m_particles.DrawShadowTint(
                                kLocalTintView, scene, ls.vp[f], AtlasTileClip(col, row, G, G) * toDevice, toMapBase * ls.vp[f], atlas,
                                0.5f / (float)T, localDepth, &L[ls.light], ignore, &SceneRenderer::TextureForCb, this);
                    }
                }
                localTint = true;
            }
        }
    }

    // ---- the colour pass ----------------------------------------------------------------------------------------------
    // With TAA every frame is drawn a sub-pixel off (the Halton cycle): `cvp` is the colour pass's view-projection.
    // Below full scale the cycle is longer (JitterFramesFor), so every output pixel gets drawn samples near it.
    Mat4 cvp = vp;
    float jx = 0.0f, jy = 0.0f;   // in drawn pixels
    if (taaOn) {
        TaaJitter(SequenceFrame(), JitterFramesFor(m_screenSettings.taa.jitterFrames, scale), &jx, &jy);
        cvp = JitterMatrix(2.0f * jx / (float)w, 2.0f * jy / (float)h) * vp;
    }
    // The volumetric clouds (Sky.hpp), in the views before the colour view: a quarter of the pixels, steadied over frames
    // with this camera's last view-projection (its view slot, when the frame chain keeps one).
    if (physSky && !m_bakingProbe && SkyPass::Wanted(scene, chain)) {
        CloudFrame cf;
        cf.vp = vp;
        cf.eye = eye;
        cf.width = w; cf.height = h;
        cf.frame = SequenceFrame();
        const int slot = FindViewSlot(vp, outW, outH);
        cf.slot = slot >= 0 ? slot : 0;
        cf.prevVp = slot >= 0 ? m_views[slot].vp : vp;
        cf.historyOk = slot >= 0;
        if (m_lightData.Valid()) {   // the shadow map into the light data picture's region 4, which lit reads
            cf.shadowTarget = m_lightData.Target();
            cf.shadowTargetSize[0] = m_lightData.Width();
            cf.shadowTargetSize[1] = m_lightData.Height();
            m_lightData.Region(4, cf.shadowRegion[0], cf.shadowRegion[1], cf.shadowRegion[2], cf.shadowRegion[3]);
        }
        m_stats.clouds = m_sky.DrawClouds(kSkyViewBase, scene, m_skyFrame, cf, m_quad);
    }
    ViewDesc cv;
    cv.target = m_colorTarget;
    cv.width = w; cv.height = h;
    cv.clearColor = true; cv.clearDepth = true;
    for (int i = 0; i < 4; ++i) cv.clear[i] = clear ? clear[i] : 0.0f;
    cv.camera = true;   // the particles read bgfx's u_viewProj
    std::memcpy(cv.proj, cvp.m, sizeof cv.proj);
    m_dev.SetView(kColorView, cv);

    // The sky first, behind everything (no depth): the procedural sky, or the Colour gradient while the chain runs.
    if (SkyPass::Wanted(scene, chain) &&
        ensure(m_skyTried, m_skyOk, "sky pass", [&](std::string& why) { const bool k = m_sky.Init(m_dev); if (!k) why = m_sky.Error(); return k; })) {
        m_sky.Draw(kColorView, scene, cvp, eye, w, h, hdr, m_quad);
        m_stats.sky = true;
    }

    // Frame-wide values (the ambient colours are above, with the environment).
    EnvSky().enabled = rs.skybox;
    EffectiveSkyColors(rs, EnvSky().top, EnvSky().horizon, EnvSky().bottom);
    const EnvSkyData& sky = EnvSky();
    // The lit program's frame-wide uniforms (lit.okayshader lists them).
    const float eyeU[4] = {eye.x, eye.y, eye.z, 0.0f};
    // w (round 13): lit writes a subsurface pixel's diffuse share into its alpha for the subsurface blur (sss.okayshader)
    const float frameU[4] = {rs.tonemap && !m_bakingLightProbe ? 1.0f : 0.0f, hdr ? 1.0f : 0.0f, sky.enabled ? 1.0f : 0.0f, m_sssFrame ? 1.0f : 0.0f};
    const float ambSkyU[4] = {ambSky.x, ambSky.y, ambSky.z, 0}, ambGroundU[4] = {ambGround.x, ambGround.y, ambGround.z, 0};
    // The environment atlas (lit.okayshader u_env*): on, its last level, the Sky ambient mode's tint for the irradiance.
    // z: the Sky mode's tint (> 0), or the Environment mode's strength as a negative number (the sky's own irradiance).
    const bool skyAmbient = rs.ambientMode == Scene::RenderSettings::AmbientSky;
    const bool envAmbient = rs.ambientMode == Scene::RenderSettings::AmbientEnvironment;
    const float envZ = !envOn ? 0.0f : skyAmbient ? std::max(rs.ambientSkyTint, 0.0f)
                     : envAmbient ? -std::max(rs.ambientSkyTint, 0.0001f) : 0.0f;
    const float envU[4] = {envOn ? 1.0f : 0.0f, (float)(CubePrefilter::kSpecLevels - 1), envZ, (float)EnvironmentLight::kIrradianceLevel};
    const TextureHandle envTex = envOn ? m_env.Cube() : m_env.BlackCube();
    float ldTable[4], ldMasks[4], ldProbes[4];
    m_lightData.Rects(ldTable, ldMasks, ldProbes);
    const LightProbeGrid& pg = rs.probes;
    const float pgSpacing = pg.spacing > 1e-4f ? pg.spacing : 1.0f;
    float probeOrigin[4] = {pg.origin.x, pg.origin.y, pg.origin.z, 1.0f / pgSpacing};
    float probeDims[4] = {(float)pg.nx, (float)pg.ny, (float)pg.nz, probesOn ? 1.0f : 0.0f};
    if (m_giFrame) {   // ray-traced global illumination: its grid (u_probeDims.w 2: lit reads the traced probes)
        probeOrigin[0] = m_giOrigin[0]; probeOrigin[1] = m_giOrigin[1]; probeOrigin[2] = m_giOrigin[2];
        probeOrigin[3] = 1.0f / m_giOrigin[3];
        probeDims[0] = (float)m_giN[0]; probeDims[1] = (float)m_giN[1]; probeDims[2] = (float)m_giN[2]; probeDims[3] = 2.0f;
    }
    const TextureHandle lightDataTex = m_lightData.Texture().Valid() ? m_lightData.Texture() : m_white;
    const float skyTop[4] = {sky.top.x, sky.top.y, sky.top.z, 0}, skyHor[4] = {sky.horizon.x, sky.horizon.y, sky.horizon.z, 0},
                skyBot[4] = {sky.bottom.x, sky.bottom.y, sky.bottom.z, 0};
    const Vec3 fc = EffectiveFogColor(rs);
    const float fogColor[4] = {fc.x, fc.y, fc.z, FogActive(rs) && !volOn ? 1.0f : 0.0f};   // volumetric fog replaces it
    const float fogParams[4] = {rs.fogStart, rs.fogEnd, rs.fogDensity, (float)rs.fogMode};
    const float fogHeight[4] = {rs.fogHeight, rs.fogFalloff, 0, 0};
    const float lightCount[4] = {(float)lights.size(), 0, 0, 0};
    // Per light: the fixed list's arrays (at least 16 each, the uniforms' size; with the clusters, one per light).
    const std::size_t NL = std::max<std::size_t>(lights.size(), 16);
    std::vector<float>& lpos = m_lightArrays[0]; std::vector<float>& ldir = m_lightArrays[1];
    std::vector<float>& lcol = m_lightArrays[2]; std::vector<float>& lcone = m_lightArrays[3];
    std::vector<float>& lrect = m_lightArrays[4]; std::vector<float>& lright = m_lightArrays[5];
    std::vector<float>& lup = m_lightArrays[6]; std::vector<float>& localL = m_lightArrays[7];
    for (std::vector<float>& a : m_lightArrays) a.assign(NL * 4, 0.0f);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const LightSample& ls = lights[i];
        const Vec3 d = ls.dir.Normalized();
        lpos[i * 4 + 0] = ls.pos.x; lpos[i * 4 + 1] = ls.pos.y; lpos[i * 4 + 2] = ls.pos.z; lpos[i * 4 + 3] = (float)ls.type;
        ldir[i * 4 + 0] = d.x; ldir[i * 4 + 1] = d.y; ldir[i * 4 + 2] = d.z; ldir[i * 4 + 3] = ls.range;
        lcol[i * 4 + 0] = ls.color.x; lcol[i * 4 + 1] = ls.color.y; lcol[i * 4 + 2] = ls.color.z; lcol[i * 4 + 3] = (float)ls.falloff;
        lcone[i * 4 + 0] = ls.cosOuter; lcone[i * 4 + 1] = ls.cosInner;
    }
    // Rectangle panels and light masks: half sizes, mask row + 1 (0: none) and scale, the light's axes (okay::Lighting).
    bool anyMask = false;
    for (int i = 0; i < (int)NL; ++i) {
        lrect[i * 4 + 0] = lrect[i * 4 + 1] = lrect[i * 4 + 3] = 0.0f;
        lrect[i * 4 + 2] = 0.0f;
        if (i >= (int)lights.size()) continue;
        const LightSample& ls = lights[(std::size_t)i];
        lrect[i * 4 + 0] = ls.halfW; lrect[i * 4 + 1] = ls.halfH;
        // Round 10: a point or spot lamp's own size in the same two places (lit tells them apart by the light's type).
        if (ls.type == 1 || ls.type == 2) { lrect[i * 4 + 0] = ls.sourceHalfLength; lrect[i * 4 + 1] = ls.sourceRadius; }
        lrect[i * 4 + 2] = (ls.cookie >= 0 && ls.cookie < kMaskRows) ? (float)(ls.cookie + 1) : 0.0f;
        // w: the sun's mask scale; a spot / point / area light's radius instead (soft shadows; lit's sun-only mask reads it
        // for directional lights alone).
        lrect[i * 4 + 3] = ls.type == 0 ? ls.cookieScale : LampShadowRadius(ls);
        if (lrect[i * 4 + 2] > 0.5f) anyMask = true;
        lright[i * 4 + 0] = ls.right.x; lright[i * 4 + 1] = ls.right.y; lright[i * 4 + 2] = ls.right.z;
        lup[i * 4 + 0] = ls.up.x; lup[i * 4 + 1] = ls.up.y; lup[i * 4 + 2] = ls.up.z;
    }
    const float masksU[4] = {(float)kMaskRows, 0.0f, 0.0f, 0.0f};
    (void)anyMask;   // the masks are in the data picture (LightDataTarget), copied when the store changes
    const int shadowSun = plan.sunLight >= 0 ? placeOf(plan.sunLight) : sunIndex;
    const LightSample* sun = (shadowSun >= 0 && shadowSun < (int)lights.size()) ? &lights[shadowSun] : nullptr;
    const Vec3 toSun = sun ? (sun->dir.Normalized() * -1.0f) : Vec3{0, 1, 0};
    const float shadowU[4] = {shadowOn ? 1.0f : 0.0f, (float)plan.cascades, (float)std::max(plan.cascadeSize, 1), std::max(ShadowSoftness(), 0.0f)};
    const float shadowSunU[4] = {(float)shadowSun, sun ? sun->shadowStrength : 1.0f, sun ? sun->shadowBias : 1.0f,
                                 ShadowDistance() > 0.0f ? ShadowDistance() : 0.0f};
    const float sunDirU[4] = {toSun.x, toSun.y, toSun.z, 0};
    // The clouds' shadow on the sun's light (lit.okayshader u_cloudShadow): x on, y the sun's place among the lights; its
    // square on the ground (u_cloudRect: corner x, z and side, world units).
    const bool cloudShadowOn = m_stats.clouds && m_screenSettings.sky.cloudShadows && m_sky.Parts() && m_lightData.Valid();
    const float* cloudRect = m_sky.Parts() ? m_sky.Parts()->clouds.ShadowRect() : nullptr;
    const float cloudShadowU[4] = {cloudShadowOn ? 1.0f : 0.0f, (float)sunIndex, 0.0f, 0.0f};
    const float cloudRectU[4] = {cloudRect ? cloudRect[0] : 0.0f, cloudRect ? cloudRect[1] : 0.0f,
                                 cloudRect ? std::max(cloudRect[2], 1e-3f) : 1.0f, 0.0f};
    float ldClouds[4] = {0, 0, 0, 0};
    if (m_lightData.Valid()) m_lightData.RectOf(4, ldClouds);
    // Round 11 (lit.okayshader u_tintMap): the tint maps' regions, the sun's cascades in its map, the local map, texels.
    float tintMapU[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    if (m_lightData.Valid() && (sunTintCascades > 0 || localTint)) {
        m_lightData.RectOf(5, &tintMapU[0]);
        m_lightData.RectOf(6, &tintMapU[4]);
        tintMapU[8] = (float)sunTintCascades;
        tintMapU[9] = localTint ? 1.0f : 0.0f;
        tintMapU[10] = (float)std::max(sunTintCascades, 1) / (float)LightDataTarget::kTintWidth;
        tintMapU[11] = 1.0f / (float)LightDataTarget::kTintSun;
        tintMapU[12] = (float)std::max(plan.localGrid, 1) / (float)LightDataTarget::kTintLocal;
        // Round 14: a cascade's depth range less four of its radii (ShadowSetup FitCascade: the same for every cascade),
        // so lit turns a gap in metres into the cascade's depth units for a see-through receiver.
        if (sunTintCascades > 0) tintMapU[13] = std::max(plan.cascade[0].depthRange - 4.0f * plan.cascade[0].radius, 0.0f);
    }
    // ---- the screen shadows (gtao.okayshader MODE 3; docs "Shadows"), before the colour pass: the opaque scene's distances
    // (view kEarlyDistView; the water and the volumetric fog then reuse them), then per pixel the contact shadows toward the
    // sun and the strongest local lights that cast shadows (six in an RGBA32F picture, round 8; two where the device cannot
    // draw RGBA32F), with last frame's AO carried to this frame's pixels, into one picture lit reads at its own pixel (the
    // screenAo slot: no sampler more). This frame's, so no lag.
    float contactLightsU[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    bool screenShadowsPacked = false;
    bool screenShadows = false;
    {
        const bool sunRay = sun && sun->type == 0 && sun->castShadows && sun->shadowStrength > 0.0f;
        // The packed layout needs RGBA32F render targets (gtao.okayshader MODE 3); else the two-lamp RGBA8 one.
        const int lampsWanted = std::max(0, std::min(m_screenSettings.contactLamps, kContactLamps));
        bool packedOk = (caps.targetFormats & (1u << (unsigned)TextureFormat::RGBA32F)) != 0 && m_ssPackedOk && lampsWanted > 2;
        TextureFormat ssFormat = packedOk ? TextureFormat::RGBA32F : TextureFormat::RGBA8;
        int lampSlots = std::min(lampsWanted, packedOk ? kContactLamps : 2);
        // The picture: RGBA32F, else (it could not be made: from then on) RGBA8 and two lamps.
        auto ensureSs = [&]() {
            if (EnsureFrameTarget(m_dev, m_ssRt, m_ssW, m_ssH, m_ssF, w, h, ssFormat)) return true;
            if (!packedOk) return false;
            Log::Warning("[OkayRenderer] screen shadows: no RGBA32F picture (", m_dev.LastError(), "): contact shadows for two lamps");
            m_ssPackedOk = false;
            packedOk = false;
            ssFormat = TextureFormat::RGBA8;
            lampSlots = std::min(lampSlots, 2);
            return EnsureFrameTarget(m_dev, m_ssRt, m_ssW, m_ssH, m_ssF, w, h, ssFormat);
        };
        int pickL[kContactLamps];
        float best[kContactLamps];
        for (int k = 0; k < kContactLamps; ++k) { pickL[k] = -1; best[k] = 0.0f; }
        for (std::size_t i = 0; i < lights.size(); ++i) {   // the shadowed local lights brightest at the camera, best first
            const LightSample& ls = lights[i];
            if ((ls.type != 1 && ls.type != 2) || !ls.castShadows || ls.shadowStrength <= 0.0f) continue;
            const float d = (ls.pos - eye).Magnitude();
            const float score = (ls.color.x + ls.color.y + ls.color.z) / std::max(d * d, 1.0f);
            int at = lampSlots;
            while (at > 0 && score > best[at - 1]) --at;
            if (at >= lampSlots) continue;
            for (int k = lampSlots - 1; k > at; --k) { best[k] = best[k - 1]; pickL[k] = pickL[k - 1]; }
            best[at] = score; pickL[at] = (int)i;
        }
        const float len = m_screenSettings.contactLength;
        const bool want = m_screenSettings.contactShadows && ShadowsEnabled() && !m_bakingProbe && len > 0.0f && (sunRay || pickL[0] >= 0) &&
            linearDepthReady() && EnsureFullDepthTarget(w, h) &&
            ensure(m_ssTried, m_ssOk, "screen shadows", [&](std::string& why) {
                const bool k = m_screenShadowProg.Build(m_dev, "gtao", std::string(), {{"MODE", 3.0f}});
                if (!k) why = m_screenShadowProg.Error();
                return k;
            }) &&
            ensureSs();
        if (want) {
            // Editor speed round 3: a still camera over an unchanged scene keeps last frame's distances (the same picture;
            // the view keeps its target without a clear, so ray tracing's resolve may still use it).
            const std::uint64_t distKey = OpaqueDistanceKey(vp, eye, w, h);
            if (distKey != 0 && distKey == m_earlyDistKey) {
                ViewDesc kv;
                kv.target = m_fogDepthRt;
                kv.width = w; kv.height = h;
                m_dev.SetView(kEarlyDistView, kv);
                m_stats.distanceKept = true;
            } else {
                DrawLinearDepth(kEarlyDistView, m_fogDepthRt, vp, eye, w, h, 0.0f, true);
                m_earlyDistKey = distKey;
            }
            m_distanceEarly = true;
            ViewDesc sv;
            sv.target = m_ssRt;
            sv.width = w; sv.height = h;
            m_dev.SetView(kScreenShadowView, sv);
            PassProgram& p = m_screenShadowProg;
            const Mat4 inv = vp.Inverse();
            const double g = (double)(SequenceFrame() % 1024u) * 0.6180339887;
            p.Uniform4("u_uvFlip", caps.originBottomLeft ? 0.0f : 1.0f);
            p.Uniform("u_aoInvViewProj", inv.m);
            p.Uniform4("u_aoEye", eye.x, eye.y, eye.z, (float)w / (float)h);
            p.Uniform4("u_aoParams", 0.0f, 0.0f, (float)(g - std::floor(g)), 0.0f);
            p.Uniform4("u_aoTexel", 1.0f / (float)w, 1.0f / (float)h, 0.0f, 0.0f);
            p.Uniform("u_aoViewProj", vp.m);
            p.Uniform("u_aoPrevVP", litAoPrevVp.m);
            p.Uniform4("u_ssInfo", litAoTex.Valid() ? 1.0f : 0.0f, ssao::kFar, 0.0f, packedOk ? 1.0f : 0.0f);
            float rays[4 * (1 + kContactLamps)];
            std::memset(rays, 0, sizeof rays);
            if (sunRay) { rays[0] = toSun.x; rays[1] = toSun.y; rays[2] = toSun.z; rays[3] = len; }
            // lit's u_contactLights: [0] xyzw, [1] xy the lamps' places + 1; [1] z the packed layout; [2], [3] strengths.
            for (int k = 0; k < lampSlots; ++k) {
                if (pickL[k] < 0) continue;
                const LightSample& ls = lights[(std::size_t)pickL[k]];
                float* ray = &rays[4 + k * 4];
                ray[0] = ls.pos.x; ray[1] = ls.pos.y; ray[2] = ls.pos.z; ray[3] = len;
                contactLightsU[k] = (float)(pickL[k] + 1);
                contactLightsU[8 + k] = ls.shadowStrength;
            }
            contactLightsU[6] = packedOk ? 1.0f : 0.0f;
            screenShadowsPacked = packedOk;
            p.Uniform("u_ssRay", rays, 1 + kContactLamps);
            SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
            SamplerDesc linear; linear.clamp = true;
            p.Texture("dist", m_dev.RenderTargetColor(m_fogDepthRt), nearest);
            p.Texture("hist", litAoTex.Valid() ? litAoTex : m_white, linear);
            m_quad.Bind();
            RenderState st;
            st.depth = RenderState::Depth::Off;
            st.depthWrite = false;
            st.cull = RenderState::Cull::None;
            p.Submit(kScreenShadowView, st);
            // Round 7: their own temporal smoothing (MODE 4, view kScreenShadowHistView): last frame's smoothed contact
            // shadows read where this pixel's point was then, clamped to this frame's 3 x 3 neighbourhood, blended in; the
            // result is what lit reads (and next frame's history). Without it (off, or its program or targets cannot be
            // made) lit reads this frame's raw picture, smoothed only by TAA.
            TextureHandle ssOut = m_dev.RenderTargetColor(m_ssRt);
            const bool histWanted = m_screenSettings.contactHistory > 0.0f &&
                ensure(m_ssHistTried, m_ssHistOk, "screen shadows' temporal smoothing", [&](std::string& why) {
                    const bool k = m_ssHistProg.Build(m_dev, "gtao", std::string(), {{"MODE", 4.0f}});
                    if (!k) why = m_ssHistProg.Error();
                    return k;
                }) &&
                EnsureFrameTarget(m_dev, m_ssHist[0], m_ssHistW[0], m_ssHistH[0], m_ssHistF[0], w, h, ssFormat) &&
                EnsureFrameTarget(m_dev, m_ssHist[1], m_ssHistW[1], m_ssHistH[1], m_ssHistF[1], w, h, ssFormat);
            if (histWanted) {
                // The history is last frame's, of this size: else this frame starts it again.
                const bool histOk = m_ssHistValid && m_ssHistFrame + 1 == m_frame && m_ssHistSize[0] == w && m_ssHistSize[1] == h &&
                                    m_ssHistPacked == packedOk;
                const int cur = m_ssHistCur ^ 1;
                ViewDesc hv;
                hv.target = m_ssHist[cur];
                hv.width = w; hv.height = h;
                m_dev.SetView(kScreenShadowHistView, hv);
                PassProgram& hp = m_ssHistProg;
                hp.Uniform4("u_uvFlip", caps.originBottomLeft ? 0.0f : 1.0f);
                hp.Uniform("u_aoInvViewProj", inv.m);
                hp.Uniform4("u_aoEye", eye.x, eye.y, eye.z, (float)w / (float)h);
                hp.Uniform4("u_aoTexel", 1.0f / (float)w, 1.0f / (float)h, 0.0f, 0.0f);
                hp.Uniform("u_aoPrevVP", m_ssPrevVp.m);
                hp.Uniform4("u_ssInfo", histOk ? 1.0f : 0.0f, ssao::kFar, std::min(std::max(m_screenSettings.contactHistory, 0.0f), 0.95f),
                            packedOk ? 1.0f : 0.0f);
                hp.Texture("dist", m_dev.RenderTargetColor(m_fogDepthRt), nearest);
                hp.Texture("ao", m_dev.RenderTargetColor(m_ssRt), nearest);
                // The packed layout is read texel by texel (MODE 4 blends it bilinearly itself, after taking it apart).
                hp.Texture("hist", m_dev.RenderTargetColor(m_ssHist[m_ssHistCur]), packedOk ? nearest : linear);
                m_quad.Bind();
                hp.Submit(kScreenShadowHistView, st);
                ssOut = m_dev.RenderTargetColor(m_ssHist[cur]);
                m_ssHistCur = cur;
                m_ssHistValid = true;
                m_ssHistFrame = m_frame;
                m_ssHistSize[0] = w; m_ssHistSize[1] = h;
                m_ssHistPacked = packedOk;
                m_ssPrevVp = vp;
                m_stats.contactHistory = histOk;
            } else {
                m_ssHistValid = false;
            }
            // lit reads the picture at its own pixel: this frame's matrix; the AO (red) only when there was last frame's.
            if (!litAoTex.Valid()) { litAoU[1] = 0.0f; litAoU[2] = 1.0f; }
            litAoU[0] = 1.0f;
            litAoU[3] = caps.originBottomLeft ? 0.0f : 1.0f;
            litAoPrevVp = vp;
            litAoTex = ssOut;
            screenShadows = true;
            m_stats.screenContactShadows = true;
            m_stats.contactLights = 0;
            for (int k = 0; k < lampSlots; ++k) m_stats.contactLights += pickL[k] >= 0 ? 1u : 0u;
            m_stats.contactPacked = packedOk;
        }
    }
    // y: this frame's screen shadows in the screenAo slot (above), z: tan of the sun's half angle, w: soft shadows by
    // distance (lit.okayshader's blocker search).
    const bool contactInLit = screenShadows;
    m_stats.softShadows = m_screenSettings.softShadows && (shadowOn || localOn);
    const float sunSoftU[4] = {sun ? sun->shadowSoftness : 0.5f, contactInLit ? 1.0f : 0.0f,
                               std::tan(shadowmath::SunHalfAngle(sun ? sun->shadowSoftness : 0.5f)),
                               m_screenSettings.softShadows ? 1.0f : 0.0f};
    float casM[16 * 4], casSphere[16], casInfo[16];
    std::memset(casM, 0, sizeof casM); std::memset(casSphere, 0, sizeof casSphere); std::memset(casInfo, 0, sizeof casInfo);
    const Mat4 toTexture = ShadowTexture(caps);
    for (int c = 0; c < plan.cascades && c < 4; ++c) {
        const Mat4 m = toTexture * plan.cascade[c].vp;   // world -> the cascade's (u, v, depth)
        std::memcpy(&casM[c * 16], m.m, sizeof(float) * 16);
        casSphere[c * 4 + 0] = plan.cascade[c].center.x; casSphere[c * 4 + 1] = plan.cascade[c].center.y;
        casSphere[c * 4 + 2] = plan.cascade[c].center.z; casSphere[c * 4 + 3] = plan.cascade[c].radius;
        casInfo[c * 4] = plan.cascade[c].texelWorld;
        for (int k = 0; k < 4; ++k) m_stats.cascadeSphere[c][k] = casSphere[c * 4 + k];
        m_stats.cascadeTexel[c] = plan.cascade[c].texelWorld;
    }
    // Local shadow tiles: per light the first tile (-1: none), strength, bias, texel size at 1 m; per tile its matrix.
    float localM[16 * ShadowPlan::kMaxLocalTilesAll];
    std::memset(localM, 0, sizeof localM);
    for (std::size_t i = 0; i < NL; ++i) localL[i * 4] = -1.0f;
    if (localOn) {
        for (const LocalShadowGpu& ls : plan.local) {
            const int li = placeOf(ls.light);   // PlanShadows names SceneLights::List() places
            if (li < 0 || li >= (int)lights.size()) continue;
            localL[li * 4 + 0] = (float)ls.firstTile;
            localL[li * 4 + 1] = lights[(std::size_t)li].shadowStrength;
            localL[li * 4 + 2] = lights[(std::size_t)li].shadowBias;
            localL[li * 4 + 3] = ls.texelAt1;
            for (int f = 0; f < ls.tiles && ls.firstTile + f < plan.localGrid * plan.localGrid; ++f) {
                const Mat4 m = toTexture * ls.vp[f];
                std::memcpy(&localM[(ls.firstTile + f) * 16], m.m, sizeof(float) * 16);
            }
        }
    }
    // Ray tracing's local lights: no tile, but their shadow strength (lit reads it with the traced visibility).
    for (int k = 0; k < 4; ++k) {
        const int li = m_rtLocal[k] >= 0 ? (int)m_rtLocalU[k] : -1;   // its place in `lights`
        if (li < 0 || li >= (int)lights.size()) continue;
        localL[(std::size_t)li * 4 + 0] = -1.0f;
        localL[(std::size_t)li * 4 + 1] = lights[(std::size_t)li].shadowStrength;
    }
    // The light clusters: every light's eight records (lit's CLUSTERED layout), then the compute pass in view 0.
    // After the lights, the local shadow tiles' matrices (4 records each, up to 8 x 8 tiles): lit CLUSTERED reads them there.
    if (m_clusterOn) {
        m_clusterData.resize(lights.size() * 32 + 16 * ShadowPlan::kMaxLocalTilesAll);
        for (std::size_t i = 0; i < lights.size(); ++i)
            for (int k = 0; k < 8; ++k) std::memcpy(&m_clusterData[i * 32 + (std::size_t)k * 4], &m_lightArrays[(std::size_t)k][i * 4], 4 * sizeof(float));
        std::memcpy(&m_clusterData[lights.size() * 32], localM, sizeof localM);
        // Then the decals (Decals.cpp, 8 records each): cluster.okayshader sorts them in after the lights.
        m_clusterDecalBase = (float)(m_clusterData.size() / 4);
        m_clusterDecals = (float)(m_decalRecords.size() / 32);
        m_clusterData.insert(m_clusterData.end(), m_decalRecords.begin(), m_decalRecords.end());
    } else {
        m_clusterDecalBase = m_clusterDecals = 0.0f;
    }
    m_stats.clustered = ClustersPrepare(lights, m_clusterData, vp, eye);
    m_stats.decalsClustered = m_stats.clustered && m_clusterDecals > 0.5f;
    m_stats.decals = m_stats.decalsClustered ? (std::uint32_t)m_clusterDecals : (std::uint32_t)m_decals.count;    const float localAtlasU[4] = {localOn ? 1.0f : 0.0f, (float)std::max(plan.tileSize, 1), caps.originBottomLeft ? 1.0f : 0.0f,
                                  (float)plan.localGrid};
    const TextureHandle localTex = m_dev.RenderTargetDepth(localOn ? m_local : m_noShadow);
    const Mat4 viewProj = toDevice * cvp;
    // Flat contact shadows stand in for real ones only when the sun casts but its shadow map is not drawn (Shadows off).
    const LightSample* sunL = SceneLights::Sun();
    const bool sunCasts = !sunL || (sunL->castShadows && sunL->shadowStrength > 0.0f);
    const bool rtSunShadow = m_rtFrame && ShadowsEnabled() && sunCasts;   // the rays give the sun's shadow
    const bool mapsWork = ShadowsEnabled() && (plan.cascades == 0 || shadowOn || m_rtFrame);
    if (m_rtFrame) RayTracingDraw(cvp, eye, w, h, sun, rtSunShadow, amb, ambSky, ambGround);   // views 1-3, after the clusters' buffer is ready
    const bool planarShadows = sunCasts && !mapsWork;
    const Vec3 lightTravel = SceneLight::Direction();
    const TextureHandle shadowTex = m_dev.RenderTargetDepth(shadowOn ? m_shadow : m_noShadow);

    // The frame-wide values of the lit programs, set once before the first item: bgfx keeps a uniform's value until it is
    // set again (its uniform store is per name and shared by every program), and nothing else in the colour pass sets
    // these names between the items (the sky draws before, the particles after). Per draw only the object's matrix and its
    // material go up (they were about 4 KB per draw before).
    bool frameUniformsSet = false;
    static const float kNoLodFade[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    auto setFrameUniforms = [&]() {
        if (frameUniformsSet) return;
        frameUniformsSet = true;
        Uniform("u_viewProjection", viewProj.m);
        Uniform("u_eye", eyeU);
        // a surface's `time` (Time::ElapsedTime, as GL); y (round 15) the frame's place in a 16-frame cycle (the hair ends' noise)
        const float timeU[4] = {Time::ElapsedTime(), (float)(SequenceFrame() % 16u), 0.0f, 0.0f};
        Uniform("u_time", timeU);
        Uniform("u_frame", frameU);
        Uniform("u_mipBias", mipBiasU);   // the render scale's mip bias (0 at full scale)
        Uniform("u_lodFade", kNoLodFade);   // no LOD cross-fade: drawItem sets it around the two draws of a fading object
        Uniform("u_ambientSky", ambSkyU);
        Uniform("u_ambientGround", ambGroundU);
        Uniform("u_skyTop", skyTop);
        Uniform("u_skyHorizon", skyHor);
        Uniform("u_skyBottom", skyBot);
        Uniform("u_fogColor", fogColor);
        Uniform("u_fogParams", fogParams);
        Uniform("u_fogHeight", fogHeight);
        Uniform("u_lightCount", lightCount);
        Uniform("u_lightPos", lpos.data(), 16);
        Uniform("u_lightDir", ldir.data(), 16);
        Uniform("u_lightColor", lcol.data(), 16);
        Uniform("u_lightCone", lcone.data(), 16);
        Uniform("u_shadow", shadowU);
        Uniform("u_shadowSun", shadowSunU);
        Uniform("u_cloudShadow", cloudShadowU);
        Uniform("u_cloudRect", cloudRectU);
        Uniform("u_ldClouds", ldClouds);
        Uniform("u_tintMap", tintMapU, 4);
        Uniform("u_sunDir", sunDirU);
        Uniform("u_cascadeMatrix", casM, 4);
        Uniform("u_cascadeSphere", casSphere, 4);
        Uniform("u_cascadeInfo", casInfo, 4);
        Uniform("u_localMatrix", localM, ShadowPlan::kMaxLocalTiles);   // the fixed list's 4 x 4 (CLUSTERED: in the lights buffer)
        Uniform("u_localShadow", localL.data(), 16);
        Uniform("u_localAtlas", localAtlasU);
        Uniform("u_lightRect", lrect.data(), 16);
        Uniform("u_lightRight", lright.data(), 16);
        Uniform("u_lightUp", lup.data(), 16);
        if (m_stats.clustered) {
            static const char* const kClusterNames[6] = {"u_clusterX", "u_clusterY", "u_clusterW", "u_clusterD", "u_clusterGrid", "u_clusterDepth"};
            for (int k = 0; k < 6; ++k) Uniform(kClusterNames[k], m_clusterU[k]);
        }
        Uniform("u_rt", m_rtU);   // RAYTRACED: this frame's traced results (x 0: none)
        Uniform("u_rtLocal", m_rtLocalU);   // ... and which lights' shadows were traced
        Uniform("u_ddgi", m_giLitU);        // ... and where the traced probes are
        Uniform("u_lightMasks", masksU);
        Uniform("u_sunSoft", sunSoftU);
        Uniform("u_env", envU);
        Uniform("u_probeOrigin", probeOrigin);
        Uniform("u_probeDims", probeDims);
        Uniform("u_ldTable", ldTable);
        Uniform("u_ldMasks", ldMasks);
        Uniform("u_ldProbes", ldProbes);
        // The frame's decals (Decals.cpp).
        float ldDecals[4];
        m_lightData.DecalRect(ldDecals);
        Uniform("u_ldDecals", ldDecals);
        const float decalCount[4] = {(float)m_decals.count, m_stats.decalsClustered ? 1.0f : 0.0f, m_clusterDecalBase, m_clusterDecals};
        Uniform("u_decalCount", decalCount);
        Uniform("u_decalBox", m_decals.toBox, FrameDecals::kMax * 4);   // each matrix as its four columns
        Uniform("u_decalTex", m_decals.tex, FrameDecals::kMax);
        Uniform("u_decalTint", m_decals.tint, FrameDecals::kMax);
        Uniform("u_decalFade", m_decals.fade, FrameDecals::kMax);
        const float noRefract[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // the colour pass: no copy of the scene (see-through items come after)
        Uniform("u_refract", noRefract);
        Uniform("u_aoInfo", litAoU);
        Uniform("u_aoPrevVP", litAoPrevVp.m);
        Uniform("u_contactLights", contactLightsU, 4);
    };

    // One item's material: the lit program's properties (uniform okp_<name>) and its pictures. Two items whose
    // Materials are equal (every byte) draw the same, so a run of them over one static mesh can be one instanced draw.
    static const char* const kProps[] = {
        "okp_baseColor", "okp_emissiveColor", "okp_metalness", "okp_specularAmount", "okp_glossExponent", "okp_opacity",
        "okp_reflectivity", "okp_normalStrength", "okp_aoStrength", "okp_tiling", "okp_texOffset", "okp_unlit",
        "okp_receiveShadows", "okp_useAlbedoMap", "okp_useNormalMap", "okp_useMrMap", "okp_useEmissiveMap", "okp_useAoMap",
        "okp_useGlossMap", "okp_rimGlowColor", "okp_rimGlowStrength", "okp_shadingMode", "okp_toonBands",
        "okp_gradientTop", "okp_gradientBottom", "okp_roughness",
        // the richer material models
        "okp_matCoat", "okp_matSheen", "okp_matSss", "okp_matExtra", "okp_matVolume", "okp_matTiles", "okp_matTiles2",
        "okp_matRelief",    // round 11: the height picture (parallax occlusion mapping)
        // round 13: a terrain's painted layers blended per pixel (count, height blend, weights size; each layer's tint and tiling)
        "okp_matLayers", "okp_matLayer0", "okp_matLayer1", "okp_matLayer2", "okp_matLayer3"};
    constexpr int kPropCount = (int)(sizeof kProps / sizeof kProps[0]);
    struct Material {
        float v[kPropCount][4];
        std::uint16_t tex[6];   // albedo, normal, gloss, ao, metal-roughness, emission (0xffff: none)
        std::uint8_t pixel;
        const ProbeCube* probe[2];   // the reflection probes whose boxes hold the item (null: none), the smaller first
    };
    auto material = [&](const visibility::Item& it, bool custBad, Material& m) {
        std::memset(&m, 0, sizeof m);
        const MeshRenderer* mr = it.mr;
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit;
        float tr = 1, tg = 1, tb = 1;
        if (it.lod >= 0) if (auto* lg = it.go->GetComponent<LODGroup>()) lg->DebugTint(it.lod, tr, tg, tb);
        const TextureHandle tex = custBad ? TextureHandle{} : TextureFor(mr->texture);
        const TextureHandle nTex = TextureFor(mr->normalMap), gTex = TextureFor(mr->specularMap), aoTex = TextureFor(mr->aoMap);
        const TextureHandle mrTex = TextureFor(mr->metallicRoughnessMap), eTex = TextureFor(mr->emissiveMap);
        auto set = [&](int k, float x, float y = 0, float z = 0, float w = 0) { m.v[k][0] = x; m.v[k][1] = y; m.v[k][2] = z; m.v[k][3] = w; };
        set(0, mr->color.r * tr, mr->color.g * tg, mr->color.b * tb);
        set(1, mr->emissive.r, mr->emissive.g, mr->emissive.b);
        set(2, unlit ? 0.0f : mr->metallic);
        set(3, unlit ? 0.0f : mr->specular);
        set(4, mr->shininess);
        set(5, mr->color.a);
        set(6, unlit ? 0.0f : mr->reflectivity);
        set(7, mr->normalStrength);
        set(8, mr->aoStrength);
        set(9, mr->tiling.x, mr->tiling.y);
        set(10, mr->texOffset.x, mr->texOffset.y);
        set(11, unlit ? 1.0f : 0.0f);
        // 1 receives shadows; 3 also casts them (round 14: a see-through receiver is in the tint maps itself and takes its
        // own share out of the tint, lit.okayshader).
        set(12, mr->receiveShadows ? (mr->castShadows ? 3.0f : 1.0f) : 0.0f);
        set(13, tex.Valid() ? 1.0f : 0.0f);
        set(14, nTex.Valid() ? 1.0f : 0.0f);
        set(15, mrTex.Valid() ? 1.0f : 0.0f);
        set(16, eTex.Valid() ? 1.0f : 0.0f);
        set(17, aoTex.Valid() ? 1.0f : 0.0f);
        set(18, gTex.Valid() ? 1.0f : 0.0f);
        set(19, mr->rimColor.r, mr->rimColor.g, mr->rimColor.b);
        set(20, mr->rimStrength);
        // The Standard shader's modes (Unlit is handled by okp_unlit; a Custom surface draws as Standard here).
        const int mode = (int)mr->shader;
        set(21, (mode >= 2 && mode <= 8) || mr->shader == MeshRenderer::Shader::Hair ? (float)mode : 0.0f);   // (round 13: Hair 10)
        set(22, (float)mr->toonBands);
        set(23, mr->gradientTop.r, mr->gradientTop.g, mr->gradientTop.b);
        set(24, mr->gradientBottom.r, mr->gradientBottom.g, mr->gradientBottom.b);
        set(25, mr->roughness < 0.0f ? -1.0f : std::min(mr->roughness, 1.0f));   // -1: from the shininess (older materials)
        // the richer material models, packed four to a property (lit.okayshader matCoat ...)
        set(26, unlit ? 0.0f : mr->clearCoat, mr->clearCoatRoughness, mr->sheenRoughness, unlit ? 0.0f : mr->subsurface);
        set(27, unlit ? 0.0f : mr->sheenColor.r, unlit ? 0.0f : mr->sheenColor.g, unlit ? 0.0f : mr->sheenColor.b, mr->thickness);
        set(28, mr->subsurfaceColor.r, mr->subsurfaceColor.g, mr->subsurfaceColor.b, unlit ? 0.0f : mr->anisotropy);
        set(29, mr->anisotropyRotation,
            mr->emissiveStrength * (mr->emissiveNits > 0.0f ? SimpleEmissionFromNits(mr->emissiveNits, SceneLights::ReferenceLux()) : 1.0f),
            unlit ? 0.0f : std::min(1.0f, std::max(0.0f, mr->transmission)), std::max(1.0f, mr->ior));
        set(30, mr->attenuationColor.r, mr->attenuationColor.g, mr->attenuationColor.b, std::max(0.0f, mr->attenuationDistance));
        set(31, (float)PictureTile(mr->clearCoatMap), (float)PictureTile(mr->clearCoatRoughnessMap), (float)PictureTile(mr->sheenColorMap),
            (float)PictureTile(mr->sheenRoughnessMap));
        // Round 11: the height picture's tile and its values (Depth 0 without a tile, with the switch off, or unlit: flat).
        const int reliefTile = m_screenSettings.relief && !unlit && mr->heightScale > 0.0f ? PictureTile(mr->heightMap) : -1;
        set(32, (float)PictureTile(mr->anisotropyMap), (float)reliefTile, -1.0f, -1.0f);
        // Round 12: w the cut-out level (MeshRenderer::alphaCutoff; lit cuts where opacity x the picture's alpha is under it).
        set(33, reliefTile >= 0 ? std::min(mr->heightScale, 0.5f) : 0.0f, mr->heightShadows ? 1.0f : 0.0f, mr->heightClipEdges ? 1.0f : 0.0f,
            mr->CutOut() ? std::min(mr->alphaCutoff, 1.0f) : 0.0f);
        TextureHandle t6[6] = {tex, nTex, gTex, aoTex, mrTex, eTex};
        // Round 13: a Terrain's painted layers per pixel. Its MeshRenderer carries the baked ground picture (what the other
        // renderers draw); here the colour slot holds the weights and the four slots a terrain does not use (gloss,
        // occlusion, metal-roughness, emission) hold the layers' own pictures, blended in lit by Terrain::BlendLayers.
        set(34, 0.0f, 0.0f, 0.0f, 0.0f);
        const Terrain* terr = m_screenSettings.terrainLayers && !custBad && !unlit && it.go && !it.batched && mr->shader == MeshRenderer::Shader::Standard
                                  ? it.go->GetComponent<Terrain>() : nullptr;
        if (terr && !terr->layers.empty() && mr->texture == terr->SplatName()) {
            const TextureHandle wTex = TextureFor(terr->WeightsName());
            if (wTex.Valid()) {
                const int nl = std::min((int)terr->layers.size(), (int)Terrain::kMaxLayers);
                // w (round 14): a uv unit in metres (the terrain's side; the layers' normal pictures fade by it); positive:
                // cliffs read the layers along the world's axes too, negative: the switch "Pictures on cliffs" off
                const Vec3 ts = it.go->transform->LossyScale();
                const float unit = std::max(terr->size * 0.5f * (std::fabs(ts.x) + std::fabs(ts.z)), 0.001f);
                set(34, (float)nl, std::min(1.0f, std::max(0.0f, terr->layerHeightBlend)), (float)terr->Dim(),
                    m_screenSettings.terrainCliffs ? unit : -unit);
                // Round 14: the layers' normal pictures' tiles in the data picture (PictureTile), two a number: (tile + 1)
                // + 64 x (the next's + 1); -1 none (matTiles2.zw).
                int nt[4] = {-1, -1, -1, -1};
                bool anyNormal = false;
                for (int k = 0; k < nl; ++k) { nt[k] = PictureTile(terr->layers[(std::size_t)k].normalMap); anyNormal = anyNormal || nt[k] >= 0; }
                if (anyNormal)
                    set(32, (float)PictureTile(mr->anisotropyMap), (float)reliefTile, (float)(nt[0] + 1 + 64 * (nt[1] + 1)), (float)(nt[2] + 1 + 64 * (nt[3] + 1)));
                t6[0] = wTex;
                for (int k = 0; k < 4; ++k) {
                    const TerrainLayer* l = k < nl ? &terr->layers[(std::size_t)k] : nullptr;
                    const TextureHandle lt = l && !l->texture.empty() ? TextureFor(l->texture) : TextureHandle{};
                    t6[2 + k] = lt;   // gloss, ao, metal-roughness, emission: none of them a terrain's own (their use flags 0)
                    // w: the repeats across the terrain, negative where the picture's alpha is its height
                    const float rep = l ? std::max(std::fabs(l->tiling), 0.001f) : 1.0f;
                    if (l) set(35 + k, l->tint.r, l->tint.g, l->tint.b, terr->LayerAlphaHeight(k) && lt.Valid() ? -rep : rep);
                    else set(35 + k, 0.0f, 0.0f, 0.0f, 1.0f);
                }
                set(15, 0.0f); set(16, 0.0f); set(17, 0.0f); set(18, 0.0f);
            }
        }
        for (int k = 0; k < 6; ++k) m.tex[k] = t6[k].id;
        m.pixel = mr->texFilter == MeshRenderer::TexFilter::Pixel ? 1 : 0;
        // The reflection probes around the item's centre (its object's position).
        if (!m_frameProbes.empty() && it.go && !m_bakingLightProbe) ProbesAt(it.go->transform->Position(), m.probe);
    };
    auto setMaterial = [&](const Material& m) {
        for (int k = 0; k < kPropCount; ++k) Uniform(kProps[k], m.v[k]);
        if (m.v[33][0] > 0.0f) ++m_stats.reliefDraws;
        if (m.v[34][0] > 0.5f) ++m_stats.terrainLayerDraws;
        if (m.v[21][0] > 9.5f) ++m_stats.hairDraws;
        // The item's reflection probes (lit.okayshader u_refl*): boxes, blend, intensity, capture point, box projection.
        float rInfo[4] = {0, 0, 0, 0}, rMin[8] = {0}, rMax[8] = {0}, rPos[8] = {0};
        for (int k = 0; k < 2; ++k) {
            const ProbeCube* pc = m.probe[k];
            if (!pc) break;
            rInfo[0] = (float)(k + 1);
            rMin[k * 4 + 0] = pc->centre.x - pc->half.x; rMin[k * 4 + 1] = pc->centre.y - pc->half.y; rMin[k * 4 + 2] = pc->centre.z - pc->half.z;
            rMin[k * 4 + 3] = pc->blend;
            rMax[k * 4 + 0] = pc->centre.x + pc->half.x; rMax[k * 4 + 1] = pc->centre.y + pc->half.y; rMax[k * 4 + 2] = pc->centre.z + pc->half.z;
            rMax[k * 4 + 3] = pc->intensity;
            rPos[k * 4 + 0] = pc->centre.x; rPos[k * 4 + 1] = pc->centre.y; rPos[k * 4 + 2] = pc->centre.z;
            rPos[k * 4 + 3] = pc->boxProjection ? 1.0f : 0.0f;
        }
        Uniform("u_reflInfo", rInfo);
        Uniform("u_reflMin", rMin, 2);
        Uniform("u_reflMax", rMax, 2);
        Uniform("u_reflPos", rPos, 2);
    };
    // The material's pictures and the frame's shadow atlases and masks (bgfx forgets texture bindings after each submit).
    auto bindPictures = [&](const Material& m, TextureHandle albedo) {
        const TextureHandle nTex{m.tex[1]}, gTex{m.tex[2]}, aoTex{m.tex[3]}, mrTex{m.tex[4]}, eTex{m.tex[5]};
        const float useAlbedo[4] = {albedo.Valid() ? 1.0f : 0.0f, 0, 0, 0};
        Uniform("okp_useAlbedoMap", useAlbedo);
        Bind("s_albedoMap", albedo.Valid() ? albedo : m_white, SamplerFor(albedo, m.pixel != 0));
        // A map the material has not gets the white picture (every sampler a program declares is bound).
        Bind("s_normalMap", nTex.Valid() ? nTex : m_white, SamplerFor(nTex, false));
        Bind("s_glossMap", gTex.Valid() ? gTex : m_white, SamplerFor(gTex, false));
        Bind("s_aoMap", aoTex.Valid() ? aoTex : m_white, SamplerFor(aoTex, false));
        Bind("s_mrMap", mrTex.Valid() ? mrTex : m_white, SamplerFor(mrTex, false));
        Bind("s_emissiveMap", eTex.Valid() ? eTex : m_white, SamplerFor(eTex, false));
        // The shadow atlases: the hardware depth compare (less or equal) with bilinear filtering, clamped: one tap
        // compares the 2 x 2 nearest texels and blends them, the GL renderer's filtered depth compare (lit.okayshader's
        // compare textures, sampleCompare).
        SamplerDesc depthCompare;
        depthCompare.clamp = true; depthCompare.linear = true; depthCompare.compareLessEqual = true;
        Bind("s_shadowMap", shadowTex, depthCompare);   // without the atlas: the stand-in (never read: u_shadow says off)
        Bind("s_localShadowMap", localTex, depthCompare);
        SamplerDesc envSmp; envSmp.clamp = true; envSmp.linear = true;   // the atlas and the probes: bilinear, no mips
        Bind("s_envMap", envTex, envSmp);
        Bind("s_lightData", lightDataTex, envSmp);
        SamplerDesc aoSmp; aoSmp.clamp = true; aoSmp.linear = true;
        // The packed screen shadows (round 8) are read texel by texel: a filtered read would mix the packed numbers.
        if (!m_refractBound && litAoTex.Valid() && screenShadowsPacked) aoSmp.linear = false;
        // The screen picture slot: the AO picture, or while the see-through items draw the opaque frame's copy (they take
        // no screen AO; the 16 samplers of lit CLUSTERED are all in use).
        Bind("s_screenAo", m_refractBound ? m_dev.RenderTargetColor(m_refractTarget) : (litAoTex.Valid() ? litAoTex : m_white), aoSmp);
        Bind("s_reflProbe0", m.probe[0] ? m.probe[0]->cube : m_env.BlackCube(), envSmp);
        Bind("s_reflProbe1", m.probe[1] ? m.probe[1]->cube : m_env.BlackCube(), envSmp);
        if (m_stats.clustered || m_rtOn) BindClusters(m_bindStage ? *m_bindStage : m_stage);   // lit CLUSTERED's two buffers
                                                                                                  // (RAYTRACED: the results)
    };
    auto enclosesEye = [&](const visibility::Item& it) {
        if (!m_bakingProbe || it.batched || it.box.extents.x < 0.0f) return false;
        const Vec3 d = eye - it.box.center;
        return std::fabs(d.x) <= it.box.extents.x && std::fabs(d.y) <= it.box.extents.y && std::fabs(d.z) <= it.box.extents.z;
    };
    // Left out of the colour pass: what enclosesEye says, and a Decal's own cut mesh (the older renderers' way of drawing
    // it; here the lit program projects the decal itself).
    auto leftOut = [&](const visibility::Item& it) {
        return enclosesEye(it) || (it.go && !it.batched && it.go->GetComponent<Decal>() != nullptr);
    };
    // See-through items (MeshRenderer::transmission > 0) are drawn after the opaque frame is copied (they refract it).
    auto transmissive = [&](const visibility::Item& it) {
        return it.mr && it.mr->transmission > 0.0f && !it.mr->unlit && it.mr->shader != MeshRenderer::Shader::Unlit;
    };
    m_transItems.clear();
    m_waterItems.clear();
    m_oitItems.clear();
    m_oitGlass.clear();
    // Round 16 (d): without "See-through in any order", in a frame with water the alpha-blended items are kept (in their
    // back-to-front order) and drawn split by the waters: the far side in the colour pass, the near side over the water.
    std::vector<std::size_t> lateBlend;
    bool splitPanes = false;
    // A Water component's surface: drawn with lit WATER after the frame copy (Water.hpp), when that program was built.
    auto waterOf = [&](const visibility::Item& it) -> const Water* {
        if (!WaterSurfaces() || !m_waterProg.Valid() || !it.go || it.batched || !it.mr || it.mr->shader == MeshRenderer::Shader::Custom) return nullptr;
        const Water* wt = it.go->GetComponent<Water>();
        return (wt && wt->enabled) ? wt : nullptr;
    };
    // Whether an item may share an instanced draw: a static mesh (not deformed, not skinned), opaque, the Standard
    // material without per-slot pictures, and no ground contact shadow drawn after it.
    auto instanceable = [&](const visibility::Item& it, const MeshEntry** entry) -> bool {
        if (!it.go || !it.mr || !it.mesh) return false;
        const MeshRenderer* mr = it.mr;
        if (mr->shader == MeshRenderer::Shader::Custom || mr->Blended()) return false;
        if (it.mesh->vertices.empty() || it.mesh->triangles.size() < 3) return false;
        if (leftOut(it) || transmissive(it) || waterOf(it)) return false;
        if (it.fade != 0.0f) return false;   // an LOD cross-fade: its own dither value per draw
        if (it.go->GetComponent<Character>() != nullptr || it.go->GetComponent<SkinnedMesh>() != nullptr) return false;
        const MeshEntry* e = MeshFor(*it.mesh, false);
        if (!e) return false;
        if (!e->slotRanges.empty() && !mr->slotTextures.empty()) return false;
        *entry = e;
        return true;
    };

    // Occlusion culling (stage 5, piece 3): needs the linear depth program.
    const bool occOn = !m_bakingProbe && OcclusionCulling() && caps.backend != Backend::Noop && vis.items.size() >= OcclusionMinItems() &&
                       linearDepthReady();   // Noop draws no pixels
    const std::vector<visibility::Item>& items = occOn ? OcclusionCull(vis.items, vp, eye, outW, outH) : vis.items;
    if (!oitReady && m_screenSettings.waterSplit && !m_bakingProbe)
        for (const visibility::Item& it : items) if (waterOf(it)) { splitPanes = true; break; }
    Material matA, matB;
    m_drawn.assign(items.size(), 0);
    // A reflection probe's pictures leave out every object whose box holds the probe (a mirror ball the probe sits in would
    // otherwise fill all six pictures: this renderer draws both faces of every triangle).
    for (std::size_t i = 0; i < items.size(); ++i) if (leftOut(items[i])) m_drawn[i] = 1;
    // One item of the colour pass, drawn one by one into `colorView` (kColorView; see-through items kTransView). With
    // waterNormalPass a Water's surface draws with lit WATER 2 instead (its normals for the traced reflections; not counted).
    bool waterNormalPass = false;
    int oitPass = 0;   // round 13: 1 the see-through items' weighted sums, 2 what they let through (oit.okayshader)
    float oitCut = 0.0f;   // round 15: the side of the water's level the sums drawn now take (u_refract.w; 0 both)
    float paneCut = 0.0f;  // round 16: the side of the waters a sorted alpha-blended item drawn now takes (no sums)
    auto drawItem = [&](const visibility::Item& it, std::uint16_t colorView) {
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh) return;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) return;
        const MeshEntry* entry = nullptr;
        const SkinnedMesh* gpuSkin = GpuSkin(go, mesh, it.batched);
        if (gpuSkin ? !BindSkinned(*gpuSkin, mesh, &it.model) : !BindDrawGeometry(go, mesh, it.batched, &entry)) return;
        const Mat4 model = it.model;
        // A custom surface: its own lit program (a file that does not compile draws with the Standard material).
        CustomLit* cust = mr->shader == MeshRenderer::Shader::Custom ? CustomFor(mr->customShader, gpuSkin != nullptr) : nullptr;
        const bool custBad = mr->shader == MeshRenderer::Shader::Custom && !cust;
        const bool water = !cust && !gpuSkin && waterOf(it) != nullptr;   // lit WATER (Water.hpp)
        if (waterNormalPass && !water) return;
        // An LOD cross-fade (visibility::Item::fade): the arriving level draws the pixels whose dither value is below
        // the fade, the leaving one (vis.leaving, fade < 0) the others; lit discards the rest. Only the Standard
        // program dithers, so any other draws the arriving level whole and the leaving one not at all.
        const bool fades = it.fade != 0.0f && !cust && !water && !gpuSkin && !transmissive(it);
        if (it.fade < 0.0f && !fades) return;
        const ProgramHandle waterProg = waterNormalPass ? m_waterNormalProg : m_waterProg;
        const std::unordered_map<std::string, std::uint8_t>& waterStage = waterNormalPass ? m_waterNormalStage : m_waterStage;
        Material mat;
        material(it, custBad, mat);
        const TextureHandle tex{mat.tex[0]};
        const float alpha = mr->Blended() ? mr->color.a : 1.0f;   // a cut-out material is solid where it is not cut
        m_bindStage = cust ? &cust->stage : water ? &waterStage : nullptr;
        m_bindProg = cust ? cust->prog : water ? waterProg : ProgramHandle{};
        setFrameUniforms();
        Uniform("u_object", model.m);
        setMaterial(mat);
        if (fades) {
            const float fadeU[4] = {std::fabs(it.fade), it.fade < 0.0f ? 1.0f : 0.0f, 0.0f, 0.0f};
            Uniform("u_lodFade", fadeU);
        }
        if (oitPass || paneCut != 0.0f) {   // (round 14: glass in the sums reads the frame copy, m_refractBound)
            const float rf[4] = {m_refractBound ? 1.0f : 0.0f, (float)oitPass, caps.originBottomLeft ? 0.0f : 1.0f, oitPass ? oitCut : paneCut};
            Uniform("u_refract", rf);
        }
        if (water) SetWaterUniforms(it);
        // Every binding of one draw (bgfx forgets them after each submit): the material's pictures, the shadow atlases, the
        // masks, a custom surface's own, then the state and the submit. Called once, or once per material slot.
        auto drawWith = [&](TextureHandle albedo) {
            bindPictures(mat, albedo);
            if (water) {   // the slots lit WATER uses for its own pictures, and the FFT ocean
                SamplerDesc nearest;
                nearest.clamp = true; nearest.linear = false;
                SamplerDesc lin;
                lin.clamp = true; lin.linear = true;
                Bind("s_mrMap", m_waterFrame.distance && m_refractBound ? m_dev.RenderTargetColor(m_fogDepthRt) : m_white, nearest);
                const WaterFrame::PerWater* pw = m_waterFrame.Find(waterOf(it));
                const TextureHandle ct = m_water.Caustics();
                Bind("s_emissiveMap", pw && pw->causticTile >= 0 && ct.Valid() ? ct : m_white, lin);
                // This water's ocean (another's, or the first slot's, when it has none: lit does not read it then, but the
                // buffer stage must hold one).
                ComputeBufferHandle ocean = m_water.OceanBuffer(pw && pw->ocean >= 0 ? pw->ocean : 0);
                auto ob = waterStage.find("b_ocean");
                if (ob != waterStage.end() && ocean.Valid()) m_dev.SetComputeBuffer(ob->second, ocean, BufferAccess::Read);
            }
            if (cust) {   // the surface's own properties and pictures (MeshRenderer::shaderParams)
                const oshader::ShaderFile sf = oshader::LoadShaderFile(mr->customShader);
                if (sf.compiled && sf.compiled->ok) {
                    const std::vector<float> pv = oshader::ResolveProperties(*sf.compiled, mr->shaderParams);
                    for (std::size_t i = 0; i < sf.compiled->props.size() && i * 4 + 3 < pv.size(); ++i) {
                        const UniformHandle uh = m_dev.FindUniform(cust->prog, "okp_" + sf.compiled->props[i].name);
                        if (uh.Valid()) m_dev.SetUniform(uh, &pv[i * 4], 1);
                    }
                    for (std::size_t i = 0; i < sf.compiled->textures.size(); ++i) {
                        const std::string pic = oshader::ResolveTexture(*sf.compiled, (int)i, mr->shaderParams);
                        const TextureHandle t = pic.empty() ? TextureHandle{} : TextureFor(pic);
                        Bind(("s_" + sf.compiled->textures[i].name).c_str(), t.Valid() ? t : m_white, SamplerFor(t, false));
                    }
                }
            }
            m_bindStage = nullptr;
            m_bindProg = ProgramHandle{};
            RenderState st;
            st.depth = RenderState::Depth::LessEqual;
            // (the water draws what is behind it itself: no blending, and its depth is written)
            if (!water && (alpha < 0.999f || (cust && cust->writesAlpha))) { st.alphaBlend = true; st.depthWrite = false; }
            if (oitPass) {   // the sums: added up, multiplied; against the colour pass's depth, writing none
                st.alphaBlend = false;
                st.blend = oitPass == 1 ? RenderState::Blend::Sum : RenderState::Blend::Multiply;
                st.depthWrite = false;
            }
            st.cull = RenderState::Cull::None;   // as the GL renderer: both faces (it never culls)
            m_dev.SetState(st);
            m_dev.Submit(colorView, cust ? cust->prog : water ? waterProg : (gpuSkin ? m_skinProg : m_prog));
            if (!waterNormalPass) ++m_stats.colorDraws;
        };
        if (entry && !entry->slotRanges.empty() && !mr->slotTextures.empty() && !custBad) {
            // Material slots with their own pictures (MeshRenderer::slotTextures): each slot's triangles drawn with its
            // picture, the object's own where the slot has none (the GL renderer's per-slot draw).
            for (const auto& rg : entry->slotRanges) {
                if (rg[2] <= 0) continue;
                TextureHandle want = tex;
                if (rg[0] >= 0 && rg[0] < (int)mr->slotTextures.size() && !mr->slotTextures[(std::size_t)rg[0]].empty()) {
                    const TextureHandle st = TextureFor(mr->slotTextures[(std::size_t)rg[0]]);
                    if (st.Valid()) want = st;
                }
                BindEntry(*entry, (std::uint32_t)rg[1], (std::uint32_t)rg[2]);
                m_bindStage = cust ? &cust->stage : nullptr;
                m_bindProg = cust ? cust->prog : ProgramHandle{};
                drawWith(want);
            }
        } else {
            drawWith(tex);
        }
        if (fades) Uniform("u_lodFade", kNoLodFade);   // uniforms keep their value between draws
        if (waterNormalPass || oitPass == 2) return;
        if (it.fade < 0.0f) { ++m_stats.lodFades; return; }   // the leaving level: not an item of its own, no ground shadow
        ++m_stats.items;
        if (oitPass) return;   // (no ground contact shadow for a see-through item drawn into the sums)

        // Ground contact shadow (only without working shadow maps): the same mesh flattened onto the ground plane along
        // the light, translucent black; a strict depth test with depth writes blends overlapping triangles once.
        if (planarShadows && !go->firstPersonOnly && mr->groundShadow && mr->castShadows && mr->groundShadowStrength > 0.001f &&
            ensure(m_contactTried, m_contactOk, "contact shadows",
                   [&](std::string& why) { const bool k = m_contactProg.Build(m_dev, "contactshadow"); if (!k) why = m_contactProg.Error(); return k; }) &&
            (gpuSkin ? BindSkinned(*gpuSkin, mesh, nullptr) : BindDrawGeometry(go, mesh, it.batched))) {
            PassProgram& cp = gpuSkin ? m_skinContactProg : m_contactProg;
            const Mat4 smvp = toDevice * (cvp * (Mat4::PlanarShadow(mr->groundShadowY + 0.01f, lightTravel) * model));
            cp.Uniform("u_csMvp", smvp.m);
            cp.Uniform4("u_csAlpha", mr->groundShadowStrength > 1.0f ? 1.0f : mr->groundShadowStrength);
            RenderState cs;
            cs.depth = RenderState::Depth::Less;
            cs.blend = RenderState::Blend::Alpha;
            cs.cull = RenderState::Cull::None;
            cp.Submit(colorView, cs);
            ++m_stats.contactShadows;
        }
    };
    bool instanceSpace = true;   // false once the frame's transient instance space ran out
    for (std::size_t i = 0; i < items.size();) {
        // A run of consecutive items with one material (the draw order groups equal materials), each a static mesh: its
        // items grouped by mesh content (equal meshes share one entry, MeshFor), one instanced draw per mesh, each copy's
        // matrix as per-instance data. Within one material only the order of equal-depth opaque pixels can differ.
        const MeshEntry* firstEntry = nullptr;
        if (instanceSpace && m_instProg.Valid() && !planarShadows && instanceable(items[i], &firstEntry)) {
            material(items[i], false, matA);
            std::size_t end = i + 1;
            const MeshEntry* e2 = nullptr;
            m_runEntries.clear();
            m_runEntries.push_back(firstEntry);
            while (end < items.size() && instanceable(items[end], &e2)) {
                material(items[end], false, matB);
                if (std::memcmp(&matA, &matB, sizeof matA) != 0) break;
                m_runEntries.push_back(e2);
                ++end;
            }
            if (end - i >= 2) {
                // Group by entry, in first-seen order (a short linear list: a run rarely has many different meshes).
                m_runGroups.clear();
                for (std::size_t k = 0; k < m_runEntries.size(); ++k) {
                    std::size_t g = 0;
                    while (g < m_runGroups.size() && m_runGroups[g].first != m_runEntries[k]) ++g;
                    if (g == m_runGroups.size()) m_runGroups.push_back({m_runEntries[k], {}});
                    m_runGroups[g].second.push_back((std::uint32_t)(i + k));
                }
                bool all = true;
                for (const auto& grp : m_runGroups) {
                    m_instScratch.clear();
                    for (std::uint32_t k : grp.second) m_instScratch.insert(m_instScratch.end(), items[k].model.m, items[k].model.m + 16);
                    const std::uint32_t n = (std::uint32_t)grp.second.size();
                    BindEntry(*grp.first);
                    if (!m_dev.SetTransientInstances(m_instScratch.data(), n, 64)) { all = false; instanceSpace = false; break; }
                    setFrameUniforms();
                    setMaterial(matA);
                    bindPictures(matA, TextureHandle{matA.tex[0]});
                    RenderState st;
                    st.depth = RenderState::Depth::LessEqual;
                    st.cull = RenderState::Cull::None;
                    m_dev.SetState(st);
                    m_dev.Submit(kColorView, m_instProg);
                    m_stats.items += n;
                    ++m_stats.colorDraws;
                    ++m_stats.instancedDraws;
                    m_stats.instances += n;
                    for (std::uint32_t k : grp.second) m_drawn[k] = 1;
                }
                if (all) { i = end; continue; }
                // the frame's instance space ran out: the rest of the run draws one by one below
            }
        }

        if (m_drawn[i]) { ++i; continue; }   // drawn in an instanced group before the instance space ran out
        const visibility::Item& it = items[i++];
        if (waterOf(it)) { m_waterItems.push_back(i - 1); continue; }        // after the copy of the frame (below)
        if (transmissive(it)) { (oitReady ? m_oitGlass : m_transItems).push_back(i - 1); continue; }   // after the frame copy
        if (oitReady && it.mr && it.mr->Blended()) { m_oitItems.push_back(i - 1); continue; }   // round 13: after the meshes
        if (splitPanes && it.mr && it.mr->Blended()) { lateBlend.push_back(i - 1); continue; }  // round 16: split by the waters
        drawItem(it, kColorView);
    }
    // The LOD levels being left (a cross-fade): after the opaque items, with the pixels their new levels left out.
    for (const visibility::Item& old : vis.leaving)
        if (!leftOut(old)) drawItem(old, kColorView);
    // ---- round 13: the alpha-blended items mixed in any order (weighted blended OIT, oit.okayshader): their sums against
    // the colour pass's depth (views 77, 78), then the composite over the colour target (view 79). Round 14: the
    // alpha-blended particles go into the sums too (the added-light ones after the composite), and so does glass with
    // transmission: in a frame that has glass the sums and the composite move after the frame copy the glass refracts
    // (views 89..91; the copy then holds the opaque frame only). Where the targets cannot be made the items are drawn in the
    // colour pass as before (back to front) and the glass after the copy. ----
    bool oitTargets = false;
    if (!m_oitItems.empty() || !m_oitGlass.empty()) {
        oitTargets = EnsureOitTargets(w, h);
        if (!oitTargets) {
            for (std::size_t idx : m_oitItems) drawItem(items[idx], kColorView);
            m_transItems.insert(m_transItems.end(), m_oitGlass.begin(), m_oitGlass.end());
            m_oitItems.clear();
            m_oitGlass.clear();
        }
    }
    // Round 15 (a): in a frame with water, the see-through things are split by the water (lit's u_refract.w, particles'
    // u_pLights.z): the far side of it from the camera first (mixed, composited, then in the copy the water refracts), the
    // near side after the water (over it). Round 16 (d): by up to four waters at once (u_waterCut: each a square at its
    // level; a point is on the far side when the line from the eye to it crosses one of them), the ones the camera is over
    // or under first, then the nearest.
    float waterCutFar = 0.0f;   // the far side's code (0: no split; 1 the far side, -1 the near side)
    float waterCutU[32] = {};
    if (m_screenSettings.waterSplit && !m_waterItems.empty() && !m_bakingProbe) {
        std::vector<std::pair<float, const Water*>> waters;
        for (std::size_t idx : m_waterItems) {
            const Water* wt = waterOf(items[idx]);
            if (!wt || !wt->transform || !(wt->size > 0.0f)) continue;
            bool seen = false;
            for (const auto& q : waters) seen = seen || q.second == wt;
            if (seen) continue;
            Water::Surface su;
            const Vec3 p = wt->transform->Position();
            const float d = wt->SurfaceAt(eye, su, 0.0f) ? -1.0f : (p.x - eye.x) * (p.x - eye.x) + (p.z - eye.z) * (p.z - eye.z);
            waters.push_back({d, wt});
        }
        std::stable_sort(waters.begin(), waters.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        int n = 0;
        for (const auto& q : waters) {
            if (n == 4) break;
            const Transform* t = q.second->transform;
            const Vec3 p = t->Position();
            const Vec3 sc = t->LossyScale();
            Vec3 ax = t->TransformDirection(Vec3{1.0f, 0.0f, 0.0f});
            const float al = std::sqrt(ax.x * ax.x + ax.z * ax.z);
            ax = al > 1e-6f ? Vec3{ax.x / al, 0.0f, ax.z / al} : Vec3{1.0f, 0.0f, 0.0f};
            float* u = &waterCutU[n * 8];
            u[0] = p.x; u[1] = p.z; u[2] = std::min(std::max(p.y, -9000.0f), 9000.0f); u[3] = 1.0f;
            u[4] = ax.x; u[5] = ax.z; u[6] = q.second->size * 0.5f * std::fabs(sc.x); u[7] = q.second->size * 0.5f * std::fabs(sc.z);
            ++n;
        }
        if (n > 0) {
            waterCutFar = 1.0f;
            m_stats.waterSplit = true;
            m_stats.waterSplitWaters = (std::uint32_t)n;
            Uniform("u_waterCut", waterCutU, 8);
        }
    }
    // Round 16 (d): the alpha-blended items kept aside (no sums): their far side now, in the colour pass, in their order.
    if (!lateBlend.empty()) {
        paneCut = waterCutFar;
        for (std::size_t idx : lateBlend) drawItem(items[idx], kColorView);
        paneCut = 0.0f;
        const float noCut[4] = {0.0f, 0.0f, caps.originBottomLeft ? 0.0f : 1.0f, 0.0f};
        Uniform("u_refract", noCut);
        if (waterCutFar == 0.0f) lateBlend.clear();   // (no water to split by after all: drawn whole)
        else m_stats.waterSplitPanes = (std::uint32_t)lateBlend.size();
    }
    // The sums (views accumV, revealV) of the items, the glass and the particles (drawParticlesOit: with pass 1 or 2), then
    // the composite (view composeV).
    std::function<void(int)> drawParticlesOit;
    auto oitSums = [&](std::uint16_t accumV, std::uint16_t revealV, std::uint16_t composeV) {
        ViewDesc ov = cv;
        ov.target = m_oitAccum; ov.clearDepth = false;
        for (float& c : ov.clear) c = 0.0f;
        m_dev.SetView(accumV, ov);
        ov.target = m_oitReveal;
        for (float& c : ov.clear) c = 1.0f;
        m_dev.SetView(revealV, ov);
        for (int pass = 1; pass <= 2; ++pass) {
            oitPass = pass;
            for (std::size_t idx : m_oitItems) drawItem(items[idx], pass == 1 ? accumV : revealV);
            for (std::size_t idx : m_oitGlass) drawItem(items[idx], pass == 1 ? accumV : revealV);
            if (drawParticlesOit) drawParticlesOit(pass);
        }
        oitPass = 0;
        ViewDesc compose = cv;
        compose.clearColor = false; compose.clearDepth = false;
        m_dev.SetView(composeV, compose);
        SamplerDesc pts;
        pts.clamp = true; pts.linear = false;
        m_oitProg.Uniform4("u_uvFlip", caps.originBottomLeft ? 0.0f : 1.0f);
        m_oitProg.Texture("accum", m_dev.RenderTargetColor(m_oitAccum), pts);
        m_oitProg.Texture("reveal", m_dev.RenderTargetColor(m_oitReveal), pts);
        m_quad.Bind();
        RenderState os;
        os.depth = RenderState::Depth::Off; os.depthWrite = false; os.cull = RenderState::Cull::None;
        os.blend = RenderState::Blend::Alpha;
        m_oitProg.Submit(composeV, os);
        m_stats.oitItems = (std::uint32_t)(m_oitItems.size() + m_oitGlass.size());
        m_stats.oitGlass = (std::uint32_t)m_oitGlass.size();
    };
    // The volumetric clouds inside the frame: in front of meshes farther than the clouds' base, behind nearer ones.
    if (m_stats.clouds) m_stats.cloudsInFrame = m_sky.DrawCloudsInFrame(kColorView, toDevice * cvp, hdr);
    {
        const TextureStreamer::Stats& ts = m_streamer->LastStats();
        m_stats.textures = ts.textures;
        m_stats.streamedTextures = ts.partial;
        m_stats.compressedTextures = ts.compressed;
        m_stats.textureRemakes = ts.remade;
    }

    // ---- particles inside the frame (after the meshes, depth-tested against them) -------------------------------------
    ParticleFrameLight particleLight;
    bool particlesReady = false;   // the particle pass made and the frame's light gathered (drawn below: over, or in the sums)
    if (m_drawParticles && !m_bakingProbe && !m_bakingLightProbe) SeenDepthForParticles(scene, vp, eye, w, h);   // round 16
    if (m_drawParticles) {
        bool any = false;   // nothing is made for a scene without live particles
        for (const auto& up : scene.Objects()) {
            const ParticleSystem* ps = up ? up->GetComponent<ParticleSystem>() : nullptr;
            if (ps && ps->enabled && ps->AliveCount() > 0) { any = true; break; }
        }
        if (any && ensure(m_particlesTried, m_particlesOk, "particle pass",
                          [&](std::string& why) { const bool k = m_particles.Init(m_dev); if (!k) why = m_particles.Error(); return k; })) {
            // Round 10: the frame's light on the particles (the lit program's fixed list: its first 16 lights, the sun's
            // cascades where this frame drew them) and soft edges against the opaque scene's distances. The distance
            // picture is drawn now when the screen shadows did not already (its view comes before the colour view).
            ParticleFrameLight pl;
            pl.lighting = m_screenSettings.particleLighting;
            for (int k = 0; k < 3; ++k) { pl.ambientSky[k] = ambSkyU[k]; pl.ambientGround[k] = ambGroundU[k]; }
            pl.lights = (int)std::min<std::size_t>(lights.size(), 16);
            pl.pos = lpos.data(); pl.dir = ldir.data(); pl.color = lcol.data(); pl.cone = lcone.data();
            pl.shadowMap = shadowTex;   // always a depth texture (the stand-in without cascades)
            if ((shadowOn || fogCascades) && sun && plan.cascades > 0 && sun->castShadows && sun->shadowStrength > 0.0f) {
                pl.sun = shadowSun;
                pl.cascades = plan.cascades;
                pl.cascadeMatrices = casM;
                pl.cascadeSpheres = casSphere;
                pl.shadowMap = shadowOn ? shadowTex : m_dev.RenderTargetDepth(m_shadow);
                pl.shadowStrength = sun->shadowStrength;
            }
            // Round 16: the lamps' shadow tiles (the fixed list's first 16) and the clouds' shadow on the particles too.
            if (localOn) {
                pl.localShadow = localL.data();
                pl.localMatrices = localM;
                for (int k = 0; k < 4; ++k) pl.localAtlas[k] = localAtlasU[k];
                pl.localMap = localTex;
            }
            if (cloudShadowOn) {
                pl.cloudSun = sunIndex;
                for (int k = 0; k < 4; ++k) { pl.cloudRect[k] = cloudRectU[k]; pl.cloudRegion[k] = ldClouds[k]; }
                pl.lightData = m_lightData.Texture();
            }
            pl.soft = m_screenSettings.softParticles;   // (round 15: near the camera even without the distance picture)
            if (softParticlesWanted) {
                if (!m_distanceEarly && linearDepthReady() && EnsureFullDepthTarget(w, h)) {
                    DrawLinearDepth(kEarlyDistView, m_fogDepthRt, vp, eye, w, h, 0.0f, true);
                    m_distanceEarly = true;
                }
                if (m_distanceEarly) {
                    pl.distance = m_dev.RenderTargetColor(m_fogDepthRt);
                    pl.distanceFar = ssao::kFar;
                }
            }
            particleLight = pl;
            particlesReady = true;
        }
    }
    // One particle draw (ParticleFrameLight::oit: 0 all over the frame, 1 and 2 the blended systems into the sums, 3 the
    // added-light ones after the composite), its counts added to the frame's.
    // Round 15: with the water's split (particleLight.waterSide) the second side's draws are not counted again.
    auto particlesDraw = [&](std::uint16_t view, int oit) {
        particleLight.oit = oit;
        particleLight.waterSide = oitCut;
        particleLight.waterCut = waterCutFar != 0.0f ? waterCutU : nullptr;
        const std::size_t n = m_particles.Draw(view, scene, cvp, eye, hdr, ignore, &SceneRenderer::TextureForCb, this, particleLight);
        if (waterCutFar != 0.0f && oitCut == -waterCutFar) return;   // (the near side's: counted with the far side's)
        if (oit == 2) { m_stats.oitParticleBatches += (std::uint32_t)m_particles.LastBatches(); return; }   // (pass 1 counted the particles)
        m_stats.particles += (std::uint32_t)n;
        m_stats.particleBatches += (std::uint32_t)m_particles.LastBatches();
        m_stats.particlesLit += (std::uint32_t)m_particles.LastLit();
        m_stats.particlesShadowed += (std::uint32_t)m_particles.LastShadowed();
        m_stats.particlesSoft += (std::uint32_t)m_particles.LastSoft();
        m_stats.particlesLampShadowed += (std::uint32_t)m_particles.LastLampShadowed();
        m_stats.particlesCloudShadowed += (std::uint32_t)m_particles.LastCloudShadowed();
    };
    if (particlesReady && oitTargets) drawParticlesOit = [&](int pass) { particlesDraw(pass == 1 ? kOitAccumView : kOitRevealView, pass); };
    oitCut = waterCutFar;   // (round 15: the far side of the water first; 0 without water)
    if (oitTargets && m_oitGlass.empty()) {   // round 13's place: right after the colour pass
        oitSums(kOitAccumView, kOitRevealView, kOitCompositeView);
        if (particlesReady) particlesDraw(kOitCompositeView, 3);
    } else if (particlesReady && !oitTargets) {
        particlesDraw(kColorView, 0);
    }

    // ---- see-through items (MeshRenderer::transmission): the opaque frame (with the sky, the alpha-blended items and the
    // particles) copied at full, half and quarter size (SSR's blur chain, ScreenEffects::RefractionCopies), then these
    // items drawn over it in a view of their own, reading the copy where their refracted rays leave (in lit's screenAo slot). With
    // no copy (reflection probe captures, a device that cannot make it) they read the environment instead. ---------------
    // ---- water (Water.hpp): the FFT ocean (view 0), the opaque scene's distances and the caustics, before the copy's view --
    if (!m_waterItems.empty()) {
        PrepareWater(scene, items, vp, eye, w, h);
        // Ray tracing: the water's normals per pixel (lit WATER 2), then its mirror rays (views before the resolve's).
        if (m_rtWaterFrame) {
            if (m_waterNormalProg.Valid()) {
                waterNormalPass = true;
                for (std::size_t idx : m_waterItems) drawItem(items[idx], kRtWaterNormalView);
                waterNormalPass = false;
            }
            RayTracingWater(items, w, h);
            m_stats.rtWater = m_stats.rtWaterDraws > 0;
        }
        if (m_distanceEarly) m_waterFrame.distance = true;   // drawn before the colour pass (the screen shadows)
        else if (!m_bakingProbe && linearDepthReady() && EnsureFullDepthTarget(w, h)) {
            DrawLinearDepth(kWaterDistView, m_fogDepthRt, vp, eye, w, h, 0.0f, true);
            m_waterFrame.distance = true;
        }
    }
    if (!m_transItems.empty() || !m_waterItems.empty() || !m_oitGlass.empty()) {
        bool copied = false;
        float rects[12] = {};
        const TextureFormat cf = hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
        if (!m_bakingProbe && screenReady() && EnsureRefractTarget(w, h, cf)) {
            std::uint16_t rv = kRefractView;
            copied = m_screenFx.RefractionCopies(rv, m_dev.RenderTargetColor(m_colorTarget), w, h, cf, m_refractTarget);
            if (copied) {
                const int hw2 = std::max(w / 2, 1), hh2 = std::max(h / 2, 1), qw2 = std::max(w / 4, 1), qh2 = std::max(h / 4, 1);
                const int AW = m_refractW, AH = m_refractH;
                const bool bl = caps.originBottomLeft;
                const int rx[3] = {0, 0, hw2}, ry[3] = {0, h, h}, rw[3] = {w, hw2, qw2}, rh[3] = {h, hh2, qh2};
                for (int k = 0; k < 3; ++k) {
                    rects[k * 4 + 0] = (float)rx[k] / (float)AW;
                    rects[k * 4 + 1] = bl ? (float)(AH - ry[k] - rh[k]) / (float)AH : (float)ry[k] / (float)AH;
                    rects[k * 4 + 2] = (float)rw[k] / (float)AW;
                    rects[k * 4 + 3] = (float)rh[k] / (float)AH;
                }
            }
        }
        setFrameUniforms();
        Uniform("u_refractRect", rects, 3);
        const Mat4 refractVp = cvp;
        Uniform("u_refractVP", refractVp.m);
        if (copied) { const float noAo[4] = {0.0f, 0.0f, 0.0f, 0.0f}; Uniform("u_aoInfo", noAo); }   // the slot holds the copy
        m_refractBound = copied;
        // Round 14: glass mixed in any order: the sums after the copy (the see-through items, the glass, the blended
        // particles), their composite, then the added-light particles over it.
        if (!m_oitGlass.empty()) {
            if (particlesReady) drawParticlesOit = [&](int pass) { particlesDraw(pass == 1 ? kOitLateAccumView : kOitLateRevealView, pass); };
            oitSums(kOitLateAccumView, kOitLateRevealView, kOitLateCompositeView);
            if (particlesReady) particlesDraw(kOitLateCompositeView, 3);
            // Round 15: the far side of the water is now in the frame: copied again for the water to refract.
            if (copied && waterCutFar != 0.0f && !m_waterItems.empty()) {
                std::uint16_t wv = kWaterCopyView;
                m_screenFx.RefractionCopies(wv, m_dev.RenderTargetColor(m_colorTarget), w, h, cf, m_refractTarget);
            }
        }
        ViewDesc tv = cv;
        tv.clearColor = false; tv.clearDepth = false;
        m_dev.SetView(kTransView, tv);
        const float refractU[4] = {copied ? 1.0f : 0.0f, 0.0f, caps.originBottomLeft ? 0.0f : 1.0f, 0.0f};
        Uniform("u_refract", refractU);
        for (std::size_t idx : m_waterItems) drawItem(items[idx], kTransView);   // the water first: glass may stand in it
        for (std::size_t idx : m_transItems) drawItem(items[idx], kTransView);
        // Round 15: the near side of the water's level over the water (its depth written): the glass reads the frame
        // copied once more (with the water), then the sums and their composite; without the sums the particles alone.
        if (waterCutFar != 0.0f && !m_waterItems.empty()) {
            oitCut = -waterCutFar;
            // Round 16 (d): the alpha-blended items without the sums: their near side over the water, in their order.
            paneCut = -waterCutFar;
            for (std::size_t idx : lateBlend) drawItem(items[idx], kTransView);
            paneCut = 0.0f;
            // The near side's particles fade against the water's surface too (soft edges): its distances, own picture.
            if (particlesReady && particleLight.soft && particleLight.distance.Valid()) {
                if (!(m_waterSoftRt.Valid() && m_wsw == w && m_wsh == h)) {
                    m_dev.Destroy(m_waterSoftRt);
                    RenderTargetDesc d;
                    d.width = w; d.height = h; d.color = true; d.depth = true;
                    m_waterSoftRt = m_dev.CreateRenderTarget(d);
                    m_wsw = w; m_wsh = h;
                }
                if (m_waterSoftRt.Valid()) {
                    DrawLinearDepth(kWaterSoftView, m_waterSoftRt, vp, eye, w, h, 0.0f, false, true);
                    particleLight.waterDistance = m_dev.RenderTargetColor(m_waterSoftRt);
                }
            }
            if (oitTargets) {
                if (copied && !m_oitGlass.empty()) {
                    std::uint16_t ov = kOverCopyView;
                    m_screenFx.RefractionCopies(ov, m_dev.RenderTargetColor(m_colorTarget), w, h, cf, m_refractTarget);
                }
                if (particlesReady) drawParticlesOit = [&](int pass) { particlesDraw(pass == 1 ? kOitOverAccumView : kOitOverRevealView, pass); };
                oitSums(kOitOverAccumView, kOitOverRevealView, kOitOverCompositeView);
                if (particlesReady) particlesDraw(kOitOverCompositeView, 3);
            } else if (particlesReady) {
                m_dev.SetView(kOitOverCompositeView, tv);
                particlesDraw(kOitOverCompositeView, 0);   // (after the water's distances: a view of their own)
            }
            particleLight.waterDistance = TextureHandle{};
            oitCut = 0.0f;
        }
        m_refractBound = false;
        m_stats.transmissive = (std::uint32_t)m_transItems.size();
        m_stats.waterItems = (std::uint32_t)m_waterItems.size();
        m_stats.waterReflections = copied && !m_waterItems.empty() && m_waterFrame.distance && m_screenSettings.water.reflections;
        m_stats.refraction = copied;
    }

    // ---- geometry streaming: loaded cells' meshes before they show (what is left of this frame's upload cap), then the
    // mesh memory budget --------------------------------------------------------------------------------------------------
    StreamMeshes();
    EvictToBudget();

    // ---- post-processing ----------------------------------------------------------------------------------------------
    RenderTargetHandle readFrom = m_colorTarget;
    PostTargets pt;
    pt.frame = m_colorTarget; pt.w = w; pt.h = h; pt.hdr = hdr; pt.out = m_out;
    pt.camera = m_screenSettings.camera;
    pt.frameNumber = SequenceFrame();
    {
        const float fixed = ExposureFrameSeconds();
        const float dt = fixed >= 0.0f ? fixed : Time::DeltaTime();
        pt.dt = fixed >= 0.0f ? dt : (dt > 0.0f ? std::min(dt, 0.25f) : 1.0f / 60.0f);
    }
    const int hw = w / 2 > 0 ? w / 2 : 1, hh = h / 2 > 0 ? h / 2 : 1;
    auto withDepth = [&]() {
        if (!linearDepthReady()) return false;
        if (!EnsureDepthTarget(hw, hh)) return false;
        DrawLinearDepth(kDepthView, m_depthRt, vp, eye, hw, hh, 0.0f);
        pt.depth = m_dev.RenderTargetColor(m_depthRt);
        pt.dw = hw; pt.dh = hh;
        return true;
    };
    PostVignetteHandled() = chain && rs.vignette + rs.vignettePulse > 0.0f;

    // ---- screen effects before the chain: the motion (and surface) pass, screen-space reflections ----------------------
    std::uint16_t postView = kPostView;
    // The water's own motion (its waves and its object) into the motion picture, in `view`: after every reader of that
    // picture that wants the opaque scene under the water (ambient occlusion and contact shadows, SSR), before the ones that
    // want the water (motion blur, TAA). The motion pass's depth is kept (no clear), so the opaque scene in front of the
    // water hides it there. Once a frame (its corners' last positions are recorded).
    bool waterMotionDrawn = false;
    auto drawWaterMotion = [&](std::uint16_t view) {
        if (waterMotionDrawn) return;
        waterMotionDrawn = true;
        ViewDesc mv;
        mv.target = m_screenFx.Motion();
        mv.width = w; mv.height = h;
        m_dev.SetView(view, mv);
        ViewState& vs = m_views[m_viewSlot];
        const Mat4 prevVp = vs.lastFrame ? vs.vp : vp;
        const Mat4 jit = DeviceClip(cvp, caps);
        for (std::size_t idx : m_waterItems)
            if (DrawDeformedMotion(view, items[idx], jit, vp, prevVp, eye, true)) ++m_stats.waterMotion;
        ++m_stats.screenPasses;
    };
    // ---- round 13: the light under subsurface surfaces spread across them (sss.okayshader), before SSR and the chain ----
    if (m_sssFrame && m_screenFx.EnsureSubsurfaceTarget(w, h)) {
        DrawMotion(postView++, 3, cvp, vp, eye, w, h);
        const float focalPx = 0.5f * std::sqrt(vp.m[1] * vp.m[1] + vp.m[5] * vp.m[5] + vp.m[9] * vp.m[9]) * (float)h;
        const RenderTargetHandle o = m_screenFx.ApplySubsurface(postView, m_dev.RenderTargetColor(readFrom), w, h,
                                                                hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8, focalPx);
        if (o.Valid()) { pt.frame = o; readFrom = o; m_stats.subsurfaceBlur = true; m_stats.screenPasses += 3; }
        else Log::Error("[OkayRenderer] subsurface blur: ", m_screenFx.Error());
    }
    // Ambient occlusion by horizons (PostPasses, gtao.okayshader) needs the motion pass's distances and normals.
    const bool aoWanted = !m_bakingProbe && m_screenSettings.ao && (chain ? rhi::PostSettingsFor(rs, hdr).ao : SSAOEnabled());
    const bool aoHorizon = aoWanted && m_screenSettings.aoHorizon;
    // Round 13: the bounced light needs the distances and normals too (not with the ray-traced GI, which bounces already).
    const bool giOn = ssgiReady && !m_giFrame && m_screenFx.EnsureAlbedoTarget(w, h);
    const bool needSurface = ssrOn || aoHorizon || giOn;
    // Motion blur reads the motion pass's picture (the same TAA uses).
    const bool mbWanted = chain && rs.post.motionBlur && m_screenSettings.camera.motionBlur;
    const bool screenFx = (taaOn || ssrOn || aoHorizon || mbWanted || giOn) &&
        screenReady() && m_screenFx.EnsureTargets(w, h, needSurface);
    if (screenFx) {
        m_viewSlot = PickViewSlot(vp, outW, outH);
        DrawMotion(kMotionView, 0, cvp, vp, eye, w, h);
        m_stats.screenPasses += needSurface ? 2 : 1;
        if (needSurface) DrawMotion(kMotionView + 1, 1, cvp, vp, eye, w, h);
        pt.slot = m_viewSlot;
        if (mbWanted) pt.velocity = m_dev.RenderTargetColor(m_screenFx.Motion());
        // The water's own motion (its waves and its object) into the motion picture: just before motion blur (round 7:
        // motion blur now sees the water), else just before TAA (below). After the ambient occlusion and SSR either way:
        // they want the opaque scene under the water.
        if (mbWanted && !m_waterItems.empty() && !m_bakingProbe)
            pt.beforeMotionBlur = [&](std::uint16_t view) { drawWaterMotion(view); return (std::uint16_t)(view + 1); };
        if (aoHorizon) {
            pt.motion = m_dev.RenderTargetColor(m_screenFx.Motion());
            pt.surface = m_dev.RenderTargetColor(m_screenFx.Surface());
            pt.invViewProj = vp.Inverse();
            pt.eye = eye;
            pt.focalHalf = 0.5f * std::sqrt(vp.m[1] * vp.m[1] + vp.m[5] * vp.m[5] + vp.m[9] * vp.m[9]);   // P[1][1] / 2
            pt.slot = m_viewSlot;
            pt.frameNumber = SequenceFrame();
        }
        if (giOn) {   // round 13: the bounced light, before SSR (what a mirror shows is bounced-lit too)
            // Round 15: its history only if it was drawn in this view's last frame (else it may hold a scene long gone).
            ViewState& gv = m_views[m_viewSlot];
            if (gv.giFrame == 0 || gv.giFrame != gv.lastFrame) { m_screenFx.ResetGiHistory(m_viewSlot); m_stats.screenGiRestart = true; }
            gv.giFrame = m_frame;
            DrawMotion(postView++, 4, cvp, vp, eye, w, h);
            const float turn = Halton((std::uint32_t)(SequenceFrame() % 16u) + 1u, 3);
            const RenderTargetHandle o = m_screenFx.ApplyScreenGi(postView, m_dev.RenderTargetColor(readFrom), w, h,
                                                                  hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8, vp, eye,
                                                                  m_screenSettings.screenGi, turn, m_viewSlot);
            if (o.Valid()) { pt.frame = o; readFrom = o; m_stats.screenGi = true; m_stats.screenPasses += 4; }
            else Log::Error("[OkayRenderer] bounced light on screen: ", m_screenFx.Error());
        }
        if (ssrOn) {
            DrawMotion(kMotionView + 2, 2, cvp, vp, eye, w, h);
            // lit's sky gradient (EnvSky) in the frame's light: linear when the frame is (the HDR chain), else as lit adds it.
            auto col = [&](const Vec3& c, float* out) {
                const float v[3] = {c.x, c.y, c.z};
                for (int i = 0; i < 3; ++i) out[i] = hdr ? std::pow(std::max(v[i], 0.0f), 2.2f) : v[i];
            };
            float top[3], hor[3], bot[3];
            col(sky.top, top); col(sky.horizon, hor); col(sky.bottom, bot);
            const float start = taaOn ? Halton((std::uint32_t)(SequenceFrame() % 8u) + 1u, 5) : 0.5f;
            m_screenFx.WantSsrMask(m_rtFrame);   // ray tracing: its reflection pass reads where SSR hit, next frame
            const RenderTargetHandle o = m_screenFx.ApplySsr(postView, m_dev.RenderTargetColor(readFrom), w, h,
                                                             hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8, vp, eye,
                                                             m_screenSettings.ssr, start, top, hor, bot, true,
                                                             envOn ? m_env.Cube() : m_env.BlackCube(), envOn, hdr,
                                                             (float)(CubePrefilter::kSpecLevels - 1));
            if (o.Valid()) { pt.frame = o; readFrom = o; m_stats.ssr = true; m_stats.screenPasses += 1 + (std::uint32_t)m_screenFx.LastPasses(); }
            else Log::Error("[OkayRenderer] screen-space reflections: ", m_screenFx.Error());
            // (Its hit mask is drawn only for a traced frame; without one, no mask and nothing to report.)
            if (o.Valid() && m_screenFx.SsrMask().Valid()) m_rtSsrMaskFrame = m_frame;
        }
    }
    // ---- volumetric fog: the froxel grid (compute), applied by distance --------------------------------------------------
    // Its own full-size distance picture (the post chain's is half size, which leaves halos at the edges of near objects).
    auto fogDepth = [&]() {
        if (!linearDepthReady()) return false;
        if (m_waterFrame.distance || m_distanceEarly) return true;   // drawn earlier this frame (the same opaque scene)
        if (!EnsureFullDepthTarget(w, h)) return false;
        DrawLinearDepth(postView++, m_fogDepthRt, vp, eye, w, h, 0.0f);
        return true;
    };
    // ---- the view under the water (Water.hpp, underwater.okayshader): before the fog and the chain ----------------------
    if (m_waterFrame.under && m_waterFrame.distance && m_screenSettings.water.underwater && !m_bakingProbe && m_water.Ready()) {
        const Water* wt = static_cast<const Water*>(m_waterFrame.main);
        if (wt && wt->underwaterEffect) {
            UnderwaterInput ui;
            ui.invViewProj = vp.Inverse();
            ui.eye = eye;
            ui.farDist = ssao::kFar;
            std::copy(m_waterFrame.plane, m_waterFrame.plane + 4, ui.plane);
            const watershade::RGB shallowC{wt->shallowColor.r, wt->shallowColor.g, wt->shallowColor.b};
            const watershade::RGB deepC{wt->deepColor.r, wt->deepColor.g, wt->deepColor.b};
            const watershade::UnderwaterFog uf = watershade::UnderwaterFogFor(shallowC, deepC, wt->clarity, m_waterFrame.plane[0] - eye.y);
            const float fc3[3] = {uf.color.r, uf.color.g, uf.color.b};
            for (int k = 0; k < 3; ++k) ui.color[k] = hdr ? std::pow(std::max(fc3[k], 0.0f), 2.2f) : fc3[k];
            const watershade::RGB sg = watershade::Absorption(wt->clarity);
            ui.sigma[0] = sg.r; ui.sigma[1] = sg.g; ui.sigma[2] = sg.b;
            const WaterFrame::PerWater* pw = m_waterFrame.Find(wt);
            if (pw && pw->causticTile >= 0) {
                std::copy(pw->causticRect, pw->causticRect + 3, ui.causticRect);
                ui.causticTile = pw->causticTile;
            }
            ui.causticStrength = pw && pw->causticTile >= 0 ? wt->causticStrength : 0.0f;
            ui.clarity = wt->clarity;
            ui.distance = m_dev.RenderTargetColor(m_fogDepthRt);
            const TextureHandle ct = m_water.Caustics();
            ui.caustics = ct.Valid() ? ct : m_white;
            const RenderTargetHandle o = m_water.ApplyUnderwater(postView++, m_dev.RenderTargetColor(pt.frame), w, h,
                                                                 hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8, ui, m_quad);
            if (o.Valid()) { pt.frame = o; readFrom = o; m_stats.underwater = true; ++m_stats.screenPasses; }
            else Log::Error("[OkayRenderer] underwater: ", m_water.Error());
        }
    }
    if (volOn && fogDepth()) {
        VolumetricFogInput vi;
        vi.vp = vp;
        vi.eye = eye;
        auto toFrame = [&](float c) { return hdr ? std::pow(std::max(c, 0.0f), 2.2f) : c; };   // the frame's light
        vi.fogColor[0] = toFrame(fc.x); vi.fogColor[1] = toFrame(fc.y); vi.fogColor[2] = toFrame(fc.z);
        if (m_giFrame) {   // ray-traced GI: the probes' light scales the fog's (their mean radiance against the ambient's)
            vi.giProbes = m_stats.clustered ? m_clusterLists : m_rtOut;
            vi.giGrid[0] = (float)m_giN[0]; vi.giGrid[1] = (float)m_giN[1]; vi.giGrid[2] = (float)m_giN[2]; vi.giGrid[3] = (float)m_giBaseRec;
            std::copy(m_giOrigin, m_giOrigin + 4, vi.giOrigin);
            vi.giStride = (float)(2 + 2 * kRayTracedGITexels * kRayTracedGITexels);
            vi.giAmbient = 0.2126f * amb.x + 0.7152f * amb.y + 0.0722f * amb.z;
        }
        vi.fogMode = rs.fogMode; vi.fogStart = rs.fogStart; vi.fogEnd = rs.fogEnd; vi.fogDensity = rs.fogDensity;
        vi.fogHeight = rs.fogHeight; vi.fogFalloff = rs.fogFalloff;
        if (sun) {
            vi.sun = true;
            vi.toSun = toSun;
            const Vec3 sl = SunLightThroughAir(sun->color, toSun);
            vi.sunColor[0] = sl.x; vi.sunColor[1] = sl.y; vi.sunColor[2] = sl.z;
        }
        if (physSky && m_sky.Parts()) {
            vi.atmosphere = &m_sky.Parts()->luts;
            vi.sky = &m_skyFrame;
        }
        if (cloudShadowOn && cloudRect) {   // the clouds' shadow on the fog's sunlight (the same map lit reads)
            vi.cloudShadow = lightDataTex;
            vi.cloudRect[0] = cloudRect[0]; vi.cloudRect[1] = cloudRect[1]; vi.cloudRect[2] = cloudRect[2];
            for (int k = 0; k < 4; ++k) vi.cloudUv[k] = ldClouds[k];
        }
        if (shadowOn || fogCascades) {
            vi.cascades = plan.cascades;
            vi.cascadeMatrices = casM;
            vi.cascadeSpheres = casSphere;
            vi.shadowMap = shadowOn ? shadowTex : m_dev.RenderTargetDepth(m_shadow);
        }
        if (localOn) {
            vi.localMatrices = localM;
            vi.localShadowMap = localTex;
            vi.localRowsFromBottom = caps.originBottomLeft;
            vi.localGrid = plan.localGrid;
        }
        // At most 8 point / spot lights: the most important to this view (VolumetricFog::ChooseLights, steady frame to frame).
        for (const int lix : VolumetricFog::ChooseLights(lights, vp, eye, m_fogLightKept)) {
            const std::size_t li = (std::size_t)lix;
            const LightSample& ls = lights[li];
            const int k = vi.lights++;
            // Its shadow tiles (PlanShadows), when they are among the first 16 the fog's matrices hold (the light clusters'
            // 8 x 8 atlas can place a light's tiles past them: that light lights the fog without its shadow).
            const int tiles = ls.type == 2 ? 1 : 6;
            if (localOn && li * 4 < localL.size() && localL[li * 4] > -0.5f && localL[li * 4] + (float)tiles <= 16.0f) {
                vi.lightShadow[k * 4 + 0] = localL[li * 4];
                vi.lightShadow[k * 4 + 1] = ls.type == 2 ? 1.0f : 6.0f;
                vi.lightShadow[k * 4 + 2] = localL[li * 4 + 1];
            }
            const Vec3 d = ls.dir.Normalized();
            vi.lightPos[k * 4 + 0] = ls.pos.x; vi.lightPos[k * 4 + 1] = ls.pos.y; vi.lightPos[k * 4 + 2] = ls.pos.z; vi.lightPos[k * 4 + 3] = (float)ls.type;
            vi.lightDir[k * 4 + 0] = d.x; vi.lightDir[k * 4 + 1] = d.y; vi.lightDir[k * 4 + 2] = d.z; vi.lightDir[k * 4 + 3] = ls.range;
            vi.lightColor[k * 4 + 0] = ls.color.x; vi.lightColor[k * 4 + 1] = ls.color.y; vi.lightColor[k * 4 + 2] = ls.color.z;
            vi.lightCone[k * 4 + 0] = ls.cosOuter; vi.lightCone[k * 4 + 1] = ls.cosInner;
        }
        vi.depthFar = ssao::kFar;
        vi.shadowsKept = m_stats.cascadesDrawn == 0 && m_stats.localTilesDrawn == 0;   // the shadow cache kept every view
        const RenderTargetHandle o = m_volFog.Apply(postView, m_screenSettings.fog, vi, m_dev.RenderTargetColor(pt.frame),
                                                    m_dev.RenderTargetColor(m_fogDepthRt), w, h,
                                                    hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8);
        if (o.Valid()) {
            pt.frame = o; readFrom = o; m_stats.volumetricFog = true; m_stats.screenPasses += (std::uint32_t)m_volFog.LastPasses();
            m_stats.volumetricFogKept = m_volFog.LastReused();
        }
        else Log::Error("[OkayRenderer] volumetric fog: ", m_volFog.Error());
    }
    std::uint16_t postEnd = postView;
    if (chain) {
        const rhi::PostChainSettings ps = rhi::PostSettingsFor(rs, hdr);
        if (ps.ao || ps.dof) withDepth();
        rhi::PostChainSettings psa = ps;
        // The lens flare's sun (its star; the depth picture gives how much of its disc shows).
        if (psa.lensFlare > 0.0f && m_screenSettings.camera.lensFlare && flareSunWanted && (pt.depth.Valid() || withDepth())) {
            pt.sunStar = true;
            pt.sunUv[0] = flareSun.u; pt.sunUv[1] = flareSun.v;
            pt.sunRadius = flareSun.radius;
            pt.sunFade = camfx::FlareEdgeFade(flareSun);
            const Vec3 sl = SunLightThroughAir(flareSunL->color, flareSunL->dir.Normalized() * -1.0f);
            pt.sunLight[0] = sl.x; pt.sunLight[1] = sl.y; pt.sunLight[2] = sl.z;
        }
        if (!m_screenSettings.ao) psa.ao = false;   // "Shading in corners: Off"
        if (aa == AntiAliasing::EdgeSmoothing) psa.edgeSmooth = true;
        else if (aa != AntiAliasing::Host) psa.edgeSmooth = false;
        const std::uint16_t end = m_post.Apply(postView, pt, psa);
        if (end == postView) { m_error = "post chain: " + m_post.Error(); return false; }
        postEnd = end;
        m_stats.postChain = true;
        m_stats.postPasses = (std::uint32_t)m_post.LastPasses();
        m_stats.aoHorizon = m_post.LastAoHorizon();
        const PostPasses::CameraEffectsRan& fx = m_post.LastCameraEffects();
        m_stats.autoExposure = fx.autoExposure; m_stats.physicalBloom = fx.physicalBloom; m_stats.colorLut = fx.lut;
        m_stats.bokeh = fx.bokeh; m_stats.motionBlur = fx.motionBlur; m_stats.filmGrain = fx.grain;
        m_stats.lensFlare = fx.lensFlare; m_stats.sunStar = fx.sunStar;
        readFrom = m_out;
    } else {
        // Without the chain: ambient occlusion, then the glow, from the process-wide switches (View > Lighting), as the
        // old renderers. Any failure skips the effect (the frame is complete without it).
        std::uint16_t view = postView;
        const bool wantAo = !m_bakingProbe && m_screenSettings.ao && SSAOEnabled(), wantBloom = !m_bakingProbe && BloomEnabled();
        if ((wantAo || wantBloom) &&
            ensure(m_postTried, m_postOk, "post chain", [&](std::string& why) { const bool k = m_post.Init(m_dev); if (!k) why = m_post.Error(); return k; })) {
            if (wantAo && withDepth()) {
                view = m_post.ApplyAo(view, pt, SSAORadius(), SSAOStrength(), 1.0f, ssao::kFar);
                m_stats.postPasses += (std::uint32_t)m_post.LastPasses();
                m_stats.aoHorizon = m_post.LastAoHorizon();
            }
            if (wantBloom) {
                view = m_post.ApplyBloom(view, pt, BloomThreshold(), BloomIntensity());
                m_stats.postPasses += (std::uint32_t)m_post.LastPasses();
            }
        }
        postEnd = view;
    }

    // ---- the water's own motion for TAA, when motion blur did not draw it already (drawWaterMotion, above) ------------------
    if (screenFx && taaOn && !m_waterItems.empty() && !m_bakingProbe && !waterMotionDrawn) drawWaterMotion(postEnd++);
    // ---- temporal anti-aliasing on the finished picture -----------------------------------------------------------------
    if (screenFx && taaOn) {
        const RenderTargetHandle t = m_screenFx.ApplyTaa(postEnd, m_dev.RenderTargetColor(readFrom), w, h, m_screenSettings.taa, m_viewSlot,
                                                         outW, outH, jx, jy);
        if (t.Valid()) { readFrom = t; m_stats.taa = true; m_stats.upscaled = w != outW || h != outH; m_stats.screenPasses += 1; }
        else Log::Error("[OkayRenderer] temporal anti-aliasing: ", m_screenFx.Error());
    }
    // ---- below full scale: adaptive sharpening of the upscaled picture (or, if TAA did not run, a plain upscale) ---------
    if (w != outW || h != outH) {
        const int inW = m_stats.taa ? outW : w, inH = m_stats.taa ? outH : h;
        const float strength = m_stats.taa ? m_screenSettings.upscale.sharpen : 0.0f;
        RenderTargetHandle sh;
        if (strength > 0.0f || !m_stats.taa) sh = m_screenFx.ApplySharpen(postEnd, m_dev.RenderTargetColor(readFrom), inW, inH, outW, outH, strength);
        if (sh.Valid()) { readFrom = sh; m_stats.sharpened = strength > 0.0f; m_stats.screenPasses += 1; }
        else if (!m_stats.taa) {
            m_error = "the render scale needs TAA or the sharpening pass to reach the output's size";
            return false;
        }
    }
    if (!screenFx && !m_bakingProbe) {   // round 15: a frame of this view without the screen passes: no bounced light in it
        const int seen = FindViewSlot(vp, outW, outH);
        if (seen >= 0) m_views[seen].giFrame = 0;
    }
    if (screenFx) {
        ViewState& vs = m_views[m_viewSlot];
        vs.vp = vp; vs.eye = eye; vs.w = outW; vs.h = outH; vs.lastFrame = m_frame;
        if ((m_frame % 300u) == 0u)
            for (auto it = vs.models.begin(); it != vs.models.end();)
                it = m_frame - it->second.frame > 300u ? vs.models.erase(it) : std::next(it);
        if ((m_frame % 300u) == 0u)
            for (auto it = vs.joints.begin(); it != vs.joints.end();)
                it = m_frame - it->second.frame > 300u ? vs.joints.erase(it) : std::next(it);
        if ((m_frame % 300u) == 0u)
            for (auto it = vs.corners.begin(); it != vs.corners.end();)
                it = m_frame - it->second.frame > 300u ? vs.corners.erase(it) : std::next(it);
    }

    picture = readFrom;
    return true;
}


// ---- Ray tracing (docs/rendering/okay_renderer.md, "Ray tracing"; RayTracing.hpp) -------------------------------------
// The frame's scene goes into a two-level hierarchy (RayScene: one tree per distinct mesh, one over the objects, built
// again only where something changed; a GPU-skinned mesh is skinned on the CPU for it and its tree refitted) uploaded as
// one compute buffer. Before the colour pass, in the views the sun's cascades would take, every visible item is drawn
// again with raytrace.okayshader (copies of one mesh instanced):
//   view 0  MODE 0 for the see-through items (their own sun share; the light clusters' compute pass is in this view too);
//   view 1  MODE 0 for the opaque items: the sun's cone of shadow rays and an occlusion ray per pixel;
//   view 2  MODE 1 for the smooth, reflective items: a mirror ray, its hit shaded with its picture, vertex normals, the sun
//           and the frame's first 16 lights;
//   view 3  MODE 3: shadow rays toward up to four spot / point lights (RayTracedLocalLights), when any;
//   view 4  (the first local tile's view, after all of these) rtresolve.okayshader smooths them into the buffer lit reads
//           its light clusters from (after the lists), or m_rtOut without clusters: four records per pixel.
// lit (RAYTRACED) takes them where its pixel's distance matches.

bool SceneRenderer::RayTracingInit() {
    if (!m_dev.GetComputeCaps().compute) return false;   // quietly: the shadow maps
    std::string csrc, cpath;
    if (!EngineShaderSource("rtresolve", csrc, &cpath)) return false;
    const ProgramBinaries cb = BuildProgram(csrc, oshader::ProgramOptions(), m_target, cpath.empty() ? "rtresolve.okayshader (built in)" : cpath);
    if (cb.ok) m_rtResolve = m_dev.CreateComputeProgram(ToComputeProgramDesc(cb));
    if (!m_rtResolve.Valid()) {
        Log::Warning("[OkayRenderer] ray tracing: ", cb.ok ? m_dev.LastError() : cb.error, " (the shadow maps instead)");
        return false;
    }
    static const char* const kTex[5] = {"rtShadow", "rtReflect", "rtLocal", "rtClear", "rtWater"};
    for (std::size_t i = 0; i < cb.info.textures.size(); ++i)
        for (int k = 0; k < 5; ++k) if (cb.info.textures[i].name == kTex[k]) m_rtResolveStage[k < 4 ? k : 7] = (int)i;
    static const char* const kBuf[3] = {"rtOut", "histIn", "histOut"};
    for (const oshader::ProgramBuffer& pb : cb.info.buffers)
        for (int k = 0; k < 3; ++k) if (pb.name == kBuf[k]) m_rtResolveStage[4 + k] = pb.stage;
    const std::uint8_t black[4] = {0, 0, 0, 0};
    TextureDesc bd; bd.width = bd.height = 1;
    m_rtBlack = m_dev.CreateTexture(bd, black);
    const bool ok = m_rtShadowProg.Build(m_dev, "raytrace", std::string(), {{"MODE", 0.0f}}) &&
                    m_rtReflectProg.Build(m_dev, "raytrace", std::string(), {{"MODE", 1.0f}}) &&
                    m_rtLocalProg.Build(m_dev, "raytrace", std::string(), {{"MODE", 3.0f}});
    if (!ok) {
        const std::string why = !m_rtShadowProg.Valid() ? m_rtShadowProg.Error() : !m_rtReflectProg.Valid() ? m_rtReflectProg.Error()
                                                                                                            : m_rtLocalProg.Error();
        Log::Warning("[OkayRenderer] ray tracing: ", why, " (the shadow maps instead)");
        RayTracingOff();
        return false;
    }
    // GPU-skinned meshes and instanced copies: their own variants (without them those items draw one by one, or are not
    // traced from: lit then keeps its plain light there).
    for (float mode : {0.0f, 1.0f, 3.0f}) {
        PassProgram& sk = mode < 0.5f ? m_rtShadowSkin : mode < 1.5f ? m_rtReflectSkin : m_rtLocalSkin;
        PassProgram& in = mode < 0.5f ? m_rtShadowInst : mode < 1.5f ? m_rtReflectInst : m_rtLocalInst;
        sk.Build(m_dev, "raytrace", std::string(), {{"MODE", mode}, {"SKINNED", 1.0f}});
        if (m_dev.GetCaps().instancing) in.Build(m_dev, "raytrace", std::string(), {{"MODE", mode}, {"INSTANCED", 1.0f}});
    }
    // The water's mirror rays (round 7; without it the water keeps its screen-space reflection and the environment).
    if (!m_rtWaterProg.Build(m_dev, "raytrace", std::string(), {{"MODE", 1.0f}, {"WATER", 1.0f}}))
        Log::Warning("[OkayRenderer] ray tracing, water: ", m_rtWaterProg.Error(), " (no traced reflections on water)");
    // GPU-skinned meshes skinned for the rays on the GPU (without these programs: on the CPU, as before).
    const char* skinEnv = std::getenv("OKAY_RT_GPU_SKIN");   // "0": skinned on the CPU for the rays
    for (int mode = 0; mode < 2 && !(skinEnv && skinEnv[0] == '0'); ++mode) {
        std::string ssrc, spath;
        if (!EngineShaderSource("rtskin", ssrc, &spath)) break;
        oshader::ProgramOptions so;
        so.defines = {{"MODE", (float)mode}};
        const ProgramBinaries sb = BuildProgram(ssrc, so, m_target, spath.empty() ? "rtskin.okayshader (built in)" : spath);
        if (sb.ok) m_rtSkinProg[mode] = m_dev.CreateComputeProgram(ToComputeProgramDesc(sb));
        if (!m_rtSkinProg[mode].Valid()) {
            Log::Warning("[OkayRenderer] ray tracing, GPU skinning: ", sb.ok ? m_dev.LastError() : sb.error, " (skinned on the CPU instead)");
            for (ProgramHandle& h : m_rtSkinProg) { m_dev.Destroy(h); h = ProgramHandle{}; }
            break;
        }
        static const char* const kSkinBuf[6] = {"skin", "rtScene", "corners", "cornersIn", "boxesIn", "boxesOut"};
        for (const oshader::ProgramBuffer& pb : sb.info.buffers)
            for (int k = 0; k < 6; ++k) if (pb.name == kSkinBuf[k]) m_rtSkinStage[mode][k] = pb.stage;
    }
    m_rtOut = m_dev.CreateComputeBuffer(m_rtOutCap = 4);   // lit RAYTRACED always has a buffer bound
    if (!m_rtOut.Valid()) return false;
    const char* giEnv = std::getenv("OKAY_RAYTRACED_GI");   // "0": no ray-traced global illumination
    m_giOn = !(giEnv && giEnv[0] == '0') && RayTracingGIInit();
    return true;
}

void SceneRenderer::RayTracingOff() {
    m_rtOn = false;
    m_rtFrame = false;
    m_dev.Destroy(m_rtResolve); m_rtResolve = ProgramHandle{};
    for (PassProgram* p : {&m_rtShadowProg, &m_rtReflectProg, &m_rtShadowSkin, &m_rtReflectSkin, &m_rtShadowInst, &m_rtReflectInst,
                           &m_rtLocalProg, &m_rtLocalSkin, &m_rtLocalInst, &m_rtWaterProg})
        p->Destroy();
    m_dev.Destroy(m_rtScene); m_rtScene = ComputeBufferHandle{}; m_rtSceneCap = 0;
    for (ProgramHandle& h : m_rtSkinProg) { m_dev.Destroy(h); h = ProgramHandle{}; }
    for (ComputeBufferHandle* b : {&m_rtSkinBuf, &m_rtSkinCorners, &m_rtSkinBoxes[0], &m_rtSkinBoxes[1]}) { m_dev.Destroy(*b); *b = ComputeBufferHandle{}; }
    m_rtSkinCap = m_rtSkinCornersCap = m_rtSkinBoxesCap = m_rtSkinStatic = 0;
    m_rtSkinKey = m_rtSkinUploadedKey = 0;
    m_rtSkinJobs.clear();
    m_dev.Destroy(m_rtOut); m_rtOut = ComputeBufferHandle{}; m_rtOutCap = 0;
    for (RenderTargetHandle* t : {&m_rtShadowRt, &m_rtReflectRt, &m_rtLocalRt, &m_rtClearRt, &m_rtWaterRt, &m_rtWaterNrmRt}) {
        m_dev.Destroy(*t);
        *t = RenderTargetHandle{};
    }
    m_rtWaterW = m_rtWaterH = 0;
    m_rtWaterFrame = false;
    m_dev.Destroy(m_rtAtlas); m_rtAtlas = TextureHandle{};
    m_dev.Destroy(m_rtBlack); m_rtBlack = TextureHandle{};
    for (ComputeBufferHandle& b : m_rtHist) { m_dev.Destroy(b); b = ComputeBufferHandle{}; }
    m_rtHistCap = 0; m_rtHistValid = false;
    m_rtAtlasPixels.clear();
    m_giOn = m_giFrame = false;
    m_giRayProg.Destroy();
    m_dev.Destroy(m_giUpdate); m_giUpdate = ProgramHandle{};
    m_dev.Destroy(m_giRaysRt); m_giRaysRt = RenderTargetHandle{};
    m_dev.Destroy(m_giQuad); m_giQuad = VertexBufferHandle{};
    m_giRows = 0; m_giRecords = 0; m_giReset = true;
    m_rtTiles.clear();
    m_rtW = m_rtH = 0;
    m_rt.reset();
}

void SceneRenderer::RayAtlasTile(const std::string& name, float tile[4]) {
    tile[0] = tile[1] = tile[2] = tile[3] = 0.0f;
    if (name.empty()) return;
    constexpr int kTile = 64, kAcross = 16;   // 256 pictures of 64 x 64 in 1024 x 1024
    // The picture's average over each of the tile's texels (a box filter), rows as the picture's own.
    auto fill = [&](int k, const TextureAsset& a) {
        if (m_rtAtlasPixels.empty()) m_rtAtlasPixels.assign((std::size_t)kTile * kAcross * kTile * kAcross * 4, 255);
        const int W = a.image.Width(), H = a.image.Height();
        const std::uint8_t* src = a.image.Data();
        const int ox = (k % kAcross) * kTile, oy = (k / kAcross) * kTile;
        for (int y = 0; y < kTile; ++y)
            for (int x = 0; x < kTile; ++x) {
                const int x0 = x * W / kTile, x1 = std::max(x0 + 1, (x + 1) * W / kTile);
                const int y0 = y * H / kTile, y1 = std::max(y0 + 1, (y + 1) * H / kTile);
                std::uint32_t sum[4] = {0, 0, 0, 0}, n = 0;
                for (int sy = y0; sy < y1 && sy < H; ++sy)
                    for (int sx = x0; sx < x1 && sx < W; ++sx, ++n)
                        for (int c = 0; c < 4; ++c) sum[c] += src[((std::size_t)sy * W + sx) * 4 + c];
                std::uint8_t* d = &m_rtAtlasPixels[((std::size_t)(oy + y) * kTile * kAcross + (std::size_t)(ox + x)) * 4];
                for (int c = 0; c < 4; ++c) d[c] = (std::uint8_t)(n ? sum[c] / n : 255);
            }
        m_rtAtlasDirty = true;
    };
    auto it = m_rtTiles.find(name);
    if (it == m_rtTiles.end()) {
        const TextureAsset* a = textures::ForRender(name);
        if (!a || !a->image.Valid()) return;   // not loaded yet: asked again next frame
        int k = -1;
        if ((int)m_rtTiles.size() < kAcross * kAcross) {
            k = 0;
            for (const auto& kv : m_rtTiles) k = std::max(k, kv.second.k + 1);
        }
        it = m_rtTiles.emplace(name, RtTile{k, a->serial}).first;
        if (k >= 0) fill(k, *a);
    } else if (it->second.k >= 0 && name[0] == '@') {
        // Round 16: a picture made in memory changes in place (a terrain's bake and painted weights, under a brush): its
        // tile is made again when its serial moved. (Pictures from files keep their first tile, as before.)
        const TextureAsset* a = textures::ForRender(name);
        if (a && a->image.Valid() && a->serial != it->second.serial) {
            it->second.serial = a->serial;
            fill(it->second.k, *a);
        }
    }
    if (it->second.k < 0) return;
    tile[0] = (float)(it->second.k % kAcross) / kAcross;
    tile[1] = (float)(it->second.k / kAcross) / kAcross;
    tile[2] = tile[3] = 1.0f / kAcross;
}

bool SceneRenderer::RayTracingPrepare(const Scene& scene, const GameObject* ignore, int w, int h) {
    m_rtWaterFrame = false;   // (RayTracingDraw decides it for a traced frame)
    for (float& v : m_rtU) v = 0.0f;
    for (float& v : m_giLitU) v = 0.0f;
    for (int k = 0; k < 4; ++k) { m_rtLocal[k] = -1; m_rtLocalU[k] = -1.0f; }
    m_giFrame = false;
    m_giRecords = 0;
    if (!m_rtOn || !m_rtWanted || !RayTracing() || m_dev.GetCaps().backend == Backend::Noop) return false;
    if (!m_rt) m_rt = std::make_unique<RayScene>();
    // Another scene (its address and name: a new scene can get a freed one's address): nothing of the last one's history or
    // probes may carry over.
    const std::uint64_t sceneKey = meshhash::Bytes(scene.Name().data(), scene.Name().size(), (std::uint64_t)(std::uintptr_t)&scene);
    if (&scene != m_rtLastScene || sceneKey != m_rtLastSceneKey) {
        m_rtLastScene = &scene;
        m_rtLastSceneKey = sceneKey;
        m_rtHistValid = false;
        m_giReset = true;
    }
    // Every opaque object, wherever it is (a shadow or a reflection may come from outside the view): shadow rays see the
    // ones that cast shadows, reflection rays all of them.
    const visibility::Frame& vis = visibility::Current();
    m_rt->Begin();
    m_stats.rtTerrainLayers = 0;
    m_rtSkinJobs.clear();
    const bool gpuSkin = RayTracedGpuSkinning() && m_rtSkinProg[0].Valid() && m_rtSkinProg[1].Valid();
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        const MeshRenderer* mr = nullptr;
        const Mesh* mesh = vis.OpaqueAnyView(go, ignore, &mr);
        if (!mesh || !mr) continue;
        if (go->GetComponent<Decal>() != nullptr) continue;   // a Decal's cut mesh is not a surface (lit projects the decal)
        RayMaterial mat;
        mat.albedo = Vec3{mr->color.r, mr->color.g, mr->color.b};
        // Round 16: a Terrain's painted layers (as lit draws them with "Sharp painted ground"): the weights picture and the
        // layers' pictures as atlas tiles, blended at the hit by the same rule; the baked picture's tile is then not needed.
        const Terrain* terr = m_screenSettings.terrainLayers && m_screenSettings.rayTerrainLayers && mr->shader == MeshRenderer::Shader::Standard
                                  ? go->GetComponent<Terrain>() : nullptr;
        if (terr && !terr->layers.empty() && mr->texture == terr->SplatName()) {
            RayAtlasTile(terr->WeightsName(), mat.weightsTile);
            if (mat.weightsTile[2] > 0.0f) {
                const int nl = std::min((int)terr->layers.size(), (int)Terrain::kMaxLayers);
                mat.layers[0] = (float)nl;
                mat.layers[1] = std::min(1.0f, std::max(0.0f, terr->layerHeightBlend));
                mat.layers[2] = (float)terr->Dim();
                for (int k = 0; k < nl; ++k) {
                    const TerrainLayer& l = terr->layers[(std::size_t)k];
                    RayAtlasTile(l.texture, mat.layerTile[k]);
                    const float rep = std::max(std::fabs(l.tiling), 0.001f);
                    mat.layerInfo[k][0] = l.tint.r; mat.layerInfo[k][1] = l.tint.g; mat.layerInfo[k][2] = l.tint.b;
                    mat.layerInfo[k][3] = terr->LayerAlphaHeight(k) && mat.layerTile[k][2] > 0.0f ? -rep : rep;
                }
                ++m_stats.rtTerrainLayers;
            }
        }
        if (mat.layers[0] < 0.5f) RayAtlasTile(mr->texture, mat.tile);
        mat.tiling[0] = mr->tiling.x; mat.tiling[1] = mr->tiling.y;
        mat.offset[0] = mr->texOffset.x; mat.offset[1] = mr->texOffset.y;
        mat.emission = Vec3{mr->emissive.r, mr->emissive.g, mr->emissive.b};
        // (round 11: glass is in the shadow tint maps, so the shadow rays pass it; reflection rays still see it)
        // (round 12: a cut-out caster in the tint maps too: the rays cannot read its picture)
        const bool raysShadow = mr->castShadows && !(m_tintFrame && (SeeThroughCaster(*mr) || (mr->CutOut() && m_stats.cutoutTintCasters > 0)));
        const std::uint32_t flags = kRayReflects | (raysShadow ? (std::uint32_t)kRayCastsShadow : 0u);
        const Mat4 model = go->transform->LocalToWorldMatrix();
        if (const SkinnedMesh* skin = GpuSkin(go, *mesh, false)) {
            ++m_stats.rtDeforming;
            if (gpuSkin) {
                // Skinned on the GPU for the rays too (RayTracingSkin): its tree is built once from the bind pose; its
                // box over every pose is the bind box moved by each joint's matrix (a vertex is a weighted mean of those).
                Vec3 bmn = mesh->vertices[0], bmx = bmn;
                for (const Vec3& v : mesh->vertices) { bmn = Vec3::Min(bmn, v); bmx = Vec3::Max(bmx, v); }
                Vec3 lmn{1e30f, 1e30f, 1e30f}, lmx{-1e30f, -1e30f, -1e30f};
                for (const Mat4& m : skin->palette)
                    for (int c = 0; c < 8; ++c) {
                        const Vec3 q = m.MultiplyPoint(Vec3{(c & 1) ? bmx.x : bmn.x, (c & 2) ? bmx.y : bmn.y, (c & 4) ? bmx.z : bmn.z});
                        lmn = Vec3::Min(lmn, q); lmx = Vec3::Max(lmx, q);
                    }
                if (m_rt->AddSkinnedGpu(go, *mesh, model, lmn, lmx, mat, flags)) {
                    m_rtSkinJobs.push_back(RtSkinJob{go, skin});
                    continue;
                }
            }
            // Without the rtskin programs (or with a tree they cannot refit): skinned here on the CPU for the rays (the palette's linear blend, as the
            // SKINNED programs do), and its tree refitted.
            const std::size_t nv = mesh->vertices.size();
            const int maxJ = (int)skin->palette.size() - 1;
            m_rtSkinPos.assign(nv, Vec3{0, 0, 0});
            m_rtSkinNrm.assign(mesh->normals.size() == nv ? nv : 0, Vec3{0, 0, 0});
            for (std::size_t v = 0; v < nv; ++v) {
                const auto& ji = skin->jointIdx[v];
                const auto& jw = skin->jointWt[v];
                for (int j = 0; j < 4; ++j) {
                    if (ji[j] < 0 || ji[j] > maxJ || jw[j] == 0.0f) continue;
                    const Mat4& m = skin->palette[(std::size_t)ji[j]];
                    m_rtSkinPos[v] = m_rtSkinPos[v] + m.MultiplyPoint(mesh->vertices[v]) * jw[j];
                    if (!m_rtSkinNrm.empty()) m_rtSkinNrm[v] = m_rtSkinNrm[v] + m.MultiplyVector(mesh->normals[v]) * jw[j];
                }
            }
            m_rt->AddDeforming(go, *mesh, m_rtSkinPos, m_rtSkinNrm, model, mat, flags);
            continue;
        }
        m_rt->Add(*mesh, model, mat, flags);
    }
    if (m_rtAtlasDirty && !m_rtAtlasPixels.empty()) {
        m_dev.Destroy(m_rtAtlas);
        TextureDesc td;
        td.width = td.height = 1024;
        td.sampler.clamp = true;
        m_rtAtlas = m_dev.CreateTexture(td, m_rtAtlasPixels.data());
        m_rtAtlasDirty = false;
    }
    m_stats.rtPictures = 0;
    for (const auto& kv : m_rtTiles) m_stats.rtPictures += kv.second.k >= 0 ? 1u : 0u;
    const bool ok = m_rt->Commit(RayTracingTriangleBudget());
    m_stats.rtInstances = (std::uint32_t)m_rt->Instances();
    m_stats.rtTriangles = m_rt->Triangles();
    m_stats.rtMeshesBuilt = m_rt->MeshesBuilt();
    m_stats.rtTopRebuilt = m_rt->TopRebuilt();
    if (!ok) { m_stats.rtOverBudget = m_rt->Triangles() > RayTracingTriangleBudget(); return false; }
    // The hierarchy on the device: all of it when it grew or a mesh came or went, else what was refitted or moved.
    const std::uint32_t records = m_rt->Records();
    if (!m_rtScene.Valid() || m_rtSceneCap < records) {
        m_dev.Destroy(m_rtScene);
        m_rtSceneCap = records + records / 4 + 1024;
        m_rtScene = m_dev.CreateComputeBuffer(m_rtSceneCap);
        if (!m_rtScene.Valid()) { m_rtSceneCap = 0; return false; }
        m_dev.UpdateComputeBuffer(m_rtScene, 0, m_rt->Data().data(), records);
        m_stats.rtUploadRecords = records;
    } else if (m_rt->DirtyCount() > 0) {
        m_dev.UpdateComputeBuffer(m_rtScene, m_rt->DirtyFirst(), m_rt->Data().data() + (std::size_t)m_rt->DirtyFirst() * 4, m_rt->DirtyCount());
        m_stats.rtUploadRecords = m_rt->DirtyCount();
    }
    if (!m_rt->SkinnedGpu().empty()) RayTracingSkin();
    // The traced pictures: linear values in 16-bit floats, each with its own depth buffer.
    if (!(m_rtShadowRt.Valid() && m_rtReflectRt.Valid() && m_rtLocalRt.Valid() && m_rtClearRt.Valid() && m_rtW == w && m_rtH == h)) {
        for (RenderTargetHandle* t : {&m_rtShadowRt, &m_rtReflectRt, &m_rtLocalRt, &m_rtClearRt}) m_dev.Destroy(*t);
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.colorFormat = TextureFormat::RGBA16F;
        d.depthFormat = TextureFormat::Depth32F;
        bool all = true;
        for (RenderTargetHandle* t : {&m_rtShadowRt, &m_rtReflectRt, &m_rtLocalRt, &m_rtClearRt}) {
            *t = m_dev.CreateRenderTarget(d);
            all = all && t->Valid();
        }
        if (!all) { m_rtW = m_rtH = 0; return false; }
        m_rtW = w; m_rtH = h;
    }
    // Ray-traced global illumination: its probe grid and records (in the results buffer, before the pixels' records).
    m_giFrame = m_giOn && RayTracedGI() && RayTracingGIPrepare(scene);
    if (!m_giFrame) m_giRecords = 0;
    // The temporal denoise's history: two buffers of one packed record a pixel (rtresolve.okayshader: 16 bytes, 32 for the
    // pair), swapped every frame (a new size starts again). With the history off, one record each (bound, not used).
    const bool histOn = RayTracedHistory() > 0.0f;
    const std::uint32_t histRecords = histOn ? (std::uint32_t)w * (std::uint32_t)h : 1u;
    if (!m_rtHist[0].Valid() || !m_rtHist[1].Valid() || m_rtHistCap != histRecords) {
        for (ComputeBufferHandle& b : m_rtHist) { m_dev.Destroy(b); b = m_dev.CreateComputeBuffer(histRecords); }
        m_rtHistCap = histRecords;
        m_rtHistValid = false;
        if (!m_rtHist[0].Valid() || !m_rtHist[1].Valid()) { m_rtHistCap = 0; return false; }
    }
    if (!histOn) m_rtHistValid = false;
    // (Without the light clusters the results have a buffer of their own: RayTracingDraw sizes it, once this frame's
    // clusters are known.)
    return true;
}

// The frame's GPU-skinned meshes skinned into the ray scene (rtskin.okayshader), in view 0: compute work sorts before that
// view's draws, so every trace pass after it sees this frame's pose. One dispatch skins every triangle of a mesh, then one
// per depth of its tree makes the boxes again from the deepest up. Their fixed tables go up once; the palettes every frame.
void SceneRenderer::RayTracingSkin() {
    const auto& meshes = m_rt->SkinnedGpu();
    // The jobs in SkinnedGpu()'s order (each has its SkinnedMesh), and the key of their fixed tables.
    std::vector<const SkinnedMesh*> skins(meshes.size(), nullptr);
    std::uint64_t key = 0x9e3779b97f4a7c15ull;
    for (std::size_t j = 0; j < meshes.size(); ++j) {
        for (const RtSkinJob& job : m_rtSkinJobs)
            if (job.owner == meshes[j].owner) { skins[j] = job.skin; break; }
        if (!skins[j]) return;   // (cannot happen: every AddSkinnedGpu has its job)
        const std::uint64_t parts[6] = {(std::uint64_t)(std::uintptr_t)meshes[j].owner, (std::uint64_t)(std::uintptr_t)meshes[j].corners,
                                        meshes[j].triangles, meshes[j].nodes, (std::uint64_t)skins[j]->bindVersion,
                                        meshhash::MeshSample(*meshes[j].bind)};
        key = meshhash::Bytes(parts, sizeof parts, key);
    }
    // The fixed tables: per mesh its vertices (4 records), triangles (3), node table (2 a node), levels (4 nodes a record).
    std::vector<float>& d = m_rtSkinData;
    if (key != m_rtSkinKey || m_rtSkinBase.size() != meshes.size() * 4) {
        d.clear();
        m_rtSkinBase.clear();
        for (std::size_t j = 0; j < meshes.size(); ++j) {
            const RayScene::GpuSkinned& g = meshes[j];
            const Mesh& mesh = *g.bind;
            const SkinnedMesh& sk = *skins[j];
            const std::size_t nv = mesh.vertices.size();
            const int maxJ = (int)sk.palette.size() - 1;
            m_rtSkinBase.push_back((std::uint32_t)(d.size() / 4));
            for (std::size_t v = 0; v < nv; ++v) {
                const Vec3& p = mesh.vertices[v];
                const Vec3 n = mesh.normals.size() == nv ? mesh.normals[v] : Vec3{0, 0, 0};
                const float rec[8] = {p.x, p.y, p.z, 0, n.x, n.y, n.z, 0};
                d.insert(d.end(), rec, rec + 8);
                for (int part = 0; part < 2; ++part)
                    for (int k = 0; k < 4; ++k) {
                        const int ji = sk.jointIdx[v][k];
                        const bool ok = ji >= 0 && ji <= maxJ;   // an index outside the palette: no weight, as drawn
                        d.push_back(part == 0 ? (ok ? (float)ji : 0.0f) : (ok ? sk.jointWt[v][k] : 0.0f));
                    }
            }
            m_rtSkinBase.push_back((std::uint32_t)(d.size() / 4));
            for (std::uint32_t t = 0; t < g.triangles; ++t) {
                const int* c = &(*g.corners)[(std::size_t)t * 3];
                const float* tr = &(*g.tris)[(std::size_t)t * 24];
                const float rec[12] = {(float)c[0], (float)c[1], (float)c[2], 0, tr[3], tr[7], tr[11], tr[15], tr[19], tr[23], 0, 0};
                d.insert(d.end(), rec, rec + 12);
            }
            m_rtSkinBase.push_back((std::uint32_t)(d.size() / 4));
            d.insert(d.end(), g.nodeTable->begin(), g.nodeTable->end());
            m_rtSkinBase.push_back((std::uint32_t)(d.size() / 4));
            for (const std::vector<int>& level : *g.levels)
                for (std::size_t k = 0; k < level.size(); k += 4)
                    for (std::size_t q = 0; q < 4; ++q) d.push_back(k + q < level.size() ? (float)level[k + q] : 0.0f);
        }
        m_rtSkinStatic = (std::uint32_t)(d.size() / 4);
        m_rtSkinKey = key;
    }
    // The palettes after them, every frame (4 records a joint, its matrix's columns).
    d.resize((std::size_t)m_rtSkinStatic * 4);
    std::vector<std::uint32_t> paletteAt(meshes.size(), 0);
    std::uint32_t corners = 0, boxes = 0;
    for (std::size_t j = 0; j < meshes.size(); ++j) {
        paletteAt[j] = (std::uint32_t)(d.size() / 4);
        for (const Mat4& m : skins[j]->palette) d.insert(d.end(), m.m, m.m + 16);
        corners += 3u * meshes[j].triangles;
        boxes += 2u * meshes[j].nodes;
    }
    const std::uint32_t records = (std::uint32_t)(d.size() / 4);
    const auto grow = [&](ComputeBufferHandle& b, std::uint32_t& cap, std::uint32_t need) {
        if (b.Valid() && cap >= need) return true;
        m_dev.Destroy(b);
        cap = need + need / 4 + 64;
        b = m_dev.CreateComputeBuffer(cap);
        if (!b.Valid()) cap = 0;
        return b.Valid();
    };
    const bool fresh = !m_rtSkinBuf.Valid() || m_rtSkinCap < records;
    if (!grow(m_rtSkinBuf, m_rtSkinCap, records) || !grow(m_rtSkinCorners, m_rtSkinCornersCap, corners)) return;
    if (!m_rtSkinBoxes[0].Valid() || !m_rtSkinBoxes[1].Valid() || m_rtSkinBoxesCap < boxes) {   // the pair, one size
        m_rtSkinBoxesCap = boxes + boxes / 4 + 64;
        for (ComputeBufferHandle& b : m_rtSkinBoxes) { m_dev.Destroy(b); b = m_dev.CreateComputeBuffer(m_rtSkinBoxesCap); }
        if (!m_rtSkinBoxes[0].Valid() || !m_rtSkinBoxes[1].Valid()) { m_rtSkinBoxesCap = 0; return; }
    }
    // All of it when the tables changed or the buffer is new; else only the palettes.
    if (fresh || m_rtSkinUploadedKey != m_rtSkinKey) {
        m_dev.UpdateComputeBuffer(m_rtSkinBuf, 0, d.data(), records);
        m_rtSkinUploadedKey = m_rtSkinKey;
    } else if (records > m_rtSkinStatic) {
        m_dev.UpdateComputeBuffer(m_rtSkinBuf, m_rtSkinStatic, d.data() + (std::size_t)m_rtSkinStatic * 4, records - m_rtSkinStatic);
    }
    std::uint32_t cornerAt = 0, boxAt = 0;
    for (std::size_t j = 0; j < meshes.size(); ++j) {
        const RayScene::GpuSkinned& g = meshes[j];
        const std::uint32_t* base = &m_rtSkinBase[j * 4];
        const float mesh[4] = {(float)g.root, (float)g.triBase, (float)g.triangles, (float)g.nodes};
        const float data[4] = {(float)base[0], (float)base[1], (float)base[2], (float)paletteAt[j]};
        const float cornersU[4] = {(float)cornerAt, 0, 0, 0};
        // MODE 0: the triangles.
        m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[0][0], m_rtSkinBuf, BufferAccess::Read);
        m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[0][1], m_rtScene, BufferAccess::Write);
        m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[0][2], m_rtSkinCorners, BufferAccess::Write);
        m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[0], "u_skMesh"), mesh);
        m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[0], "u_skData"), data);
        m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[0], "u_skCorners"), cornersU);
        m_dev.Dispatch(0, m_rtSkinProg[0], (g.triangles + 63u) / 64u);
        ++m_stats.rtSkinDispatches;
        // MODE 1: the boxes, one depth at a time from the deepest; the two box buffers swap between depths.
        std::uint32_t levelAt = base[3];
        std::vector<std::uint32_t> levelFirst;
        for (const std::vector<int>& level : *g.levels) { levelFirst.push_back(levelAt); levelAt += ((std::uint32_t)level.size() + 3u) / 4u; }
        for (std::size_t lv = g.levels->size(); lv-- > 0;) {
            const std::uint32_t n = (std::uint32_t)(*g.levels)[lv].size();
            const float levelU[4] = {(float)levelFirst[lv], (float)n, (float)boxAt, 0};
            m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[1][0], m_rtSkinBuf, BufferAccess::Read);
            m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[1][1], m_rtScene, BufferAccess::Write);
            m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[1][3], m_rtSkinCorners, BufferAccess::Read);
            m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[1][4], m_rtSkinBoxes[(lv + 1) % 2], BufferAccess::Read);
            m_dev.SetComputeBuffer((std::uint8_t)m_rtSkinStage[1][5], m_rtSkinBoxes[lv % 2], BufferAccess::Write);
            m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[1], "u_skMesh"), mesh);
            m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[1], "u_skData"), data);
            m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[1], "u_skLevel"), levelU);
            m_dev.SetUniform(m_dev.FindUniform(m_rtSkinProg[1], "u_skCorners"), cornersU);
            m_dev.Dispatch(0, m_rtSkinProg[1], (n + 63u) / 64u);
            ++m_stats.rtSkinDispatches;
        }
        cornerAt += 3u * g.triangles;
        boxAt += 2u * g.nodes;
        ++m_stats.rtGpuSkinned;
    }
}

void SceneRenderer::RayTracingPickLocal(const ShadowPlan& plan, const std::vector<LightSample>& lights) {
    const int budget = std::min(std::max(RayTracedLocalLights(), 0), 4);
    int n = 0;
    const auto& all = SceneLights::List();   // PlanShadows names SceneLights::List() places; lit counts `lights`' places
    for (const LocalShadowGpu& ls : plan.local) {
        if (n >= budget) break;
        if (ls.light < 0 || ls.light >= (int)all.size()) continue;
        const int type = all[(std::size_t)ls.light].type;
        if (type != 1 && type != 2) continue;   // point and spot lights (area lights keep their tiles)
        // Round 11: a lamp a see-through caster stands in keeps its tiles (the tint map is compared with their depths).
        if (m_tintFrame && TintCasterInRange(all[(std::size_t)ls.light])) continue;
        const int place = ls.light < (int)m_lightPlace.size() ? m_lightPlace[(std::size_t)ls.light] : -1;
        if (place < 0 || place >= (int)lights.size()) continue;
        m_rtLocal[n] = ls.light;
        m_rtLocalU[n] = (float)place;
        ++n;
    }
    m_stats.rtLocalLights = (std::uint32_t)n;
}

void SceneRenderer::RayTracingDraw(const Mat4& vp, const Vec3& eye, int w, int h, const LightSample* sun, bool sunShadows,
                                   const Vec3& ambient, const Vec3& ambSky, const Vec3& ambGround) {
    const Caps& caps = m_dev.GetCaps();
    const Mat4 clipVp = DeviceClip(vp, caps);
    // The sun: toward it, and the cone's half angle from its Soft Edges (0: about the real sun's 0.27 degrees).
    Vec3 toSun{0, 0, 0};
    float halfAngle = 0.0f;
    if (sun && sun->type == 0) {
        toSun = sun->dir.Normalized() * -1.0f;
        halfAngle = shadowmath::SunHalfAngle(sun->shadowSoftness);   // the soft shadow maps use the same size
    }
    const auto& L = SceneLights::List();
    const float sceneU[4] = {(float)m_rt->TopRoot(), (float)m_rt->TopEnd(), 2000.0f, 1.0f};
    const float sunU[4] = {toSun.x, toSun.y, toSun.z, halfAngle};
    const float sunColorU[4] = {sun ? sun->color.x : 0.0f, sun ? sun->color.y : 0.0f, sun ? sun->color.z : 0.0f, 0.0f};
    const float ambientU[4] = {ambient.x, ambient.y, ambient.z, std::max(RayTracedOcclusion(), 0.0f)};
    // Reflected hits are lit by the frame's first 16 lights (the light clusters' buffer; none without it).
    const bool lightsBuf = m_stats.clustered && m_clusterLights.Valid();
    const float lightsU[4] = {lightsBuf ? (float)std::min<std::size_t>(L.size(), 16) : 0.0f, m_rtAtlas.Valid() ? 1.0f : 0.0f, 0, 0};
    // The traced local lights: position and range, and a size for the soft edge (from their Soft Edges).
    float localPos[16] = {}, localSize[16] = {};
    for (int k = 0; k < 4; ++k) {
        const int li = m_rtLocal[k];
        if (li < 0 || li >= (int)L.size()) continue;
        const LightSample& ls = L[(std::size_t)li];
        localPos[k * 4] = ls.pos.x; localPos[k * 4 + 1] = ls.pos.y; localPos[k * 4 + 2] = ls.pos.z; localPos[k * 4 + 3] = ls.range;
        localSize[k * 4] = LampShadowRadius(ls);
    }
    // The results buffer: the light clusters' (after their lists) or the rays' own; the probes first, then the pixels.
    const std::uint32_t giBase = m_stats.clustered ? kClusterTiles * kClusterTilesY * kClusterSlices * (1 + kMaxClusterList) : 0u;
    const std::uint32_t base = giBase + m_giRecords;
    // Without this frame's light clusters (clustered lighting off, or on with no lights: ClustersPrepare said no) the
    // results go into a buffer of their own, sized here. It was sized in RayTracingPrepare only when clustered lighting
    // was off, so a frame with it on and no lights wrote past the end of a 4-record buffer (Direct3D 11 drops such writes:
    // lit read nothing traced there).
    if (!m_stats.clustered) {
        const std::uint32_t need = base + kRtRecordsPerPixel * (std::uint32_t)w * (std::uint32_t)h;
        if (!m_rtOut.Valid() || m_rtOutCap < need) {
            m_dev.Destroy(m_rtOut);
            m_rtOutCap = need;
            m_rtOut = m_dev.CreateComputeBuffer(m_rtOutCap);
            if (!m_rtOut.Valid()) {
                m_rtOutCap = 0;
                m_rtFrame = false;
                Log::Error("[OkayRenderer] ray tracing: no buffer for its results: ", m_dev.LastError());
                return;
            }
        }
    }
    const ComputeBufferHandle out = m_stats.clustered ? m_clusterLists : m_rtOut;
    m_stats.rtResultsFit = (m_stats.clustered ? m_clusterListsCap : m_rtOutCap) >=
                           base + kRtRecordsPerPixel * (std::uint32_t)w * (std::uint32_t)h;
    // The frame's values every trace draw takes (RayTraceUniforms; the water's pass draws later in the frame).
    RtDrawFrame& F = m_rtDraw;
    F.clipVp = clipVp;
    F.eye = eye;
    std::copy(sceneU, sceneU + 4, F.scene);
    std::copy(sunU, sunU + 4, F.sun);
    std::copy(sunColorU, sunColorU + 4, F.sunColor);
    std::copy(ambientU, ambientU + 4, F.ambient);
    std::copy(lightsU, lightsU + 4, F.lights);
    std::copy(localPos, localPos + 16, F.localPos);
    std::copy(localSize, localSize + 16, F.localSize);
    F.lightsBuf = lightsBuf;
    F.out = out;
    const float giInfo[4] = {(float)giBase, (float)kRayTracedGITexels, (float)kRayTracedGIRays, m_giFrame ? 1.0f : 0.0f};
    const float giGrid[4] = {(float)m_giN[0], (float)m_giN[1], (float)m_giN[2], (float)m_giNext};
    std::copy(giInfo, giInfo + 4, F.giInfo);
    std::copy(giGrid, giGrid + 4, F.giGrid);
    // Last frame's SSR hits, where SSR ran then (its pixels are SSR's; the rays take the rest).
    F.ssrMask = (m_rtHistValid && m_rtSsrMaskFrame + 1 == m_frame) ? m_screenFx.SsrMask() : RenderTargetHandle{};
    const RenderTargetHandle ssrMask = F.ssrMask;
    auto set = [&](PassProgram& p, const visibility::Item& it) { RayTraceUniforms(p, it, false); };
    auto all = [](const visibility::Item&) { return true; };
    ViewDesc v;
    v.width = w; v.height = h;
    v.clearColor = true; v.clearDepth = true;
    // View 0: the see-through items' own sun share (the nearest one per pixel). Cleared to "nothing traced here".
    v.target = m_rtClearRt;
    v.clear[0] = 1.0f; v.clear[1] = 1.0f; v.clear[2] = 0.0f; v.clear[3] = 0.0f;
    m_dev.SetView(0, v);
    const std::uint32_t before = m_stats.rtDraws;
    DrawOpaqueItems(0, m_rtShadowProg, m_rtShadowSkin, all, set, nullptr, true);
    m_stats.rtSeeThrough = m_stats.rtDraws - before;
    // View 1: the sun's shadow and the occlusion of every visible opaque item. (Round 16: copies are grouped by their hair
    // step too, u_rtHair being a per-draw value.)
    v.target = m_rtShadowRt;
    m_dev.SetView(1, v);
    const std::function<bool(const visibility::Item&, PassKey&)> byHair = [](const visibility::Item& it, PassKey& k) {
        k[1] = it.mr ? HairStep(*it.mr) : 0.0f;
        return true;
    };
    DrawOpaqueItems(1, m_rtShadowProg, m_rtShadowSkin, all, set, &m_rtShadowInst, false, nullptr, nullptr, false, &byHair);
    // View 2: the mirror rays of the smooth, reflective items (lit's own roughness from the shininess; maps not read here).
    v.target = m_rtReflectRt;
    v.clear[0] = v.clear[1] = v.clear[2] = v.clear[3] = 0.0f;
    m_dev.SetView(2, v);
    DrawOpaqueItems(2, m_rtReflectProg, m_rtReflectSkin, [&](const visibility::Item& it) {
        if (!RayTracedReflections()) return false;   // DisplaySettings' "Ray-traced reflections" off
        const MeshRenderer* mr = it.mr;
        if (mr->unlit || mr->shader == MeshRenderer::Shader::Unlit) return false;
        if (!(mr->metallic > 0.01f || mr->specular > 0.01f || mr->reflectivity > 0.01f)) return false;
        const float rough = std::pow(2.0f / (std::max(mr->shininess, 0.0f) + 2.0f), 0.25f);
        if (rough >= 0.95f && mr->metallicRoughnessMap.empty()) return false;   // (glossy: a cone of rays up to here)
        ++m_stats.rtReflectors;
        return true;
    }, set, &m_rtReflectInst);
    // View 3: the traced local lights' shadow rays (cleared to "seen" when there are none).
    v.target = m_rtLocalRt;
    v.clear[0] = v.clear[1] = v.clear[2] = v.clear[3] = 1.0f;
    m_dev.SetView(3, v);
    if (m_stats.rtLocalLights > 0) DrawOpaqueItems(3, m_rtLocalProg, m_rtLocalSkin, all, set, &m_rtLocalInst, false, nullptr, nullptr, false, &byHair);
    // The water's traced reflections (round 7): when a Water is in view, its normals (lit WATER 2) and its mirror rays
    // (MODE 1 WATER) are drawn into these two views later in the frame (RayTracingWater, after its waves are computed);
    // set and cleared here so the resolve below can rely on them.
    m_rtWaterFrame = false;
    if (RayTracedReflections() && WaterSurfaces() && m_rtWaterProg.Valid()) {
        for (const visibility::Item& it : visibility::Current().items) {
            const Water* wt = (it.go && !it.batched && it.mr && it.mr->shader != MeshRenderer::Shader::Custom) ? it.go->GetComponent<Water>() : nullptr;
            if (wt && wt->enabled) { m_rtWaterFrame = true; break; }
        }
    }
    if (m_rtWaterFrame && !(m_rtWaterRt.Valid() && m_rtWaterNrmRt.Valid() && m_rtWaterW == w && m_rtWaterH == h)) {
        for (RenderTargetHandle* t : {&m_rtWaterRt, &m_rtWaterNrmRt}) { m_dev.Destroy(*t); *t = RenderTargetHandle{}; }
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.colorFormat = TextureFormat::RGBA16F;
        d.depthFormat = TextureFormat::Depth32F;
        m_rtWaterRt = m_dev.CreateRenderTarget(d);
        m_rtWaterNrmRt = m_dev.CreateRenderTarget(d);
        m_rtWaterW = w; m_rtWaterH = h;
        if (!m_rtWaterRt.Valid() || !m_rtWaterNrmRt.Valid()) { m_rtWaterW = m_rtWaterH = 0; m_rtWaterFrame = false; }
    }
    if (m_rtWaterFrame) {
        v.clear[0] = v.clear[1] = v.clear[2] = v.clear[3] = 0.0f;
        v.target = m_rtWaterNrmRt;
        m_dev.SetView(kRtWaterNormalView, v);
        v.target = m_rtWaterRt;
        m_dev.SetView(kRtWaterView, v);
    }
    // View 4 (the first local tile's: after views 0-3, before the colour pass): smoothed into the buffer lit reads.
    // The probes' rays and their update (views kGIRayView, kGIUpdateView: after views 0-4, before the colour pass).
    if (m_giFrame) {
        RayTracingGIDraw(out, giBase, toSun, sunColorU, ambSky, ambGround, lightsBuf);
        m_giBaseRec = giBase;
        m_giLitU[0] = (float)giBase; m_giLitU[1] = (float)kRayTracedGITexels;
        m_giLitU[2] = m_giLitU[3] = 0.1f * m_giOrigin[3];   // biases: a tenth of the spacing along the normal and to the eye
    }
    SamplerDesc nearest;
    nearest.linear = false; nearest.clamp = true;
    static const char* const kSamplers[4] = {"s_rtShadow", "s_rtReflect", "s_rtLocal", "s_rtClear"};
    const RenderTargetHandle rts[4] = {m_rtShadowRt, m_rtReflectRt, m_rtLocalRt, m_rtClearRt};
    for (int k = 0; k < 4; ++k)
        m_dev.SetTexture((std::uint8_t)m_rtResolveStage[k], m_dev.FindUniform(m_rtResolve, kSamplers[k]), m_dev.RenderTargetColor(rts[k]), nearest);
    m_dev.SetTexture((std::uint8_t)m_rtResolveStage[7], m_dev.FindUniform(m_rtResolve, "s_rtWater"),
                     m_rtWaterFrame ? m_dev.RenderTargetColor(m_rtWaterRt) : m_rtBlack, nearest);
    m_dev.SetComputeBuffer((std::uint8_t)m_rtResolveStage[4], out, BufferAccess::Write);
    // The temporal history: last frame's in, this frame's out (swapped); with it the spatial filter is 3 x 3, else 5 x 5.
    m_dev.SetComputeBuffer((std::uint8_t)m_rtResolveStage[5], m_rtHist[m_rtHistCur], BufferAccess::Read);
    m_dev.SetComputeBuffer((std::uint8_t)m_rtResolveStage[6], m_rtHist[m_rtHistCur ^ 1], BufferAccess::Write);
    const float outU[4] = {(float)w, (float)h, (float)base, m_rtHistValid ? 1.0f : 2.0f};
    m_stats.rtHistory = m_rtHistValid && RayTracedHistory() > 0.0f;
    m_stats.rtHistoryBytes = (std::uint64_t)m_rtHistCap * 16u * 2u;
    m_stats.rtSsrMask = ssrMask.Valid();
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtOut"), outU);
    const Mat4 inv = vp.Inverse();
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtInv"), inv.m);
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtPrev"), m_rtPrevVp.m);
    const float camU[4] = {eye.x, eye.y, eye.z, caps.originBottomLeft ? 1.0f : 0.0f};
    // The packed history's local lights: as many as are traced, with as many bits each as fit (12, 8 or 6); another count
    // reads the last frame's record another way, so the history starts again.
    const int locals = (int)std::min<std::uint32_t>(m_stats.rtLocalLights, 4u);
    if (locals != m_rtHistLocals) { m_rtHistValid = false; m_rtHistLocals = locals; }
    const bool histOn = RayTracedHistory() > 0.0f && m_rtHistCap == (std::uint32_t)w * (std::uint32_t)h;
    const float histU[4] = {m_rtPrevEye.x, m_rtPrevEye.y, m_rtPrevEye.z,
                            (histOn && m_rtHistValid) ? std::min(std::max(RayTracedHistory(), 0.0f), 0.98f) : 0.0f};
    const float packU[4] = {(float)locals, locals <= 2 ? 4096.0f : locals == 3 ? 256.0f : 64.0f, histOn ? 1.0f : 0.0f,
                            m_rtWaterFrame ? 1.0f : 0.0f};
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtCam"), camU);
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtHist"), histU);
    m_dev.SetUniform(m_dev.FindUniform(m_rtResolve, "u_rtPack"), packU);
    m_dev.Dispatch(kRtResolveView, m_rtResolve, ((std::uint32_t)w + 7u) / 8u, ((std::uint32_t)h + 7u) / 8u);
    m_rtHistCur ^= 1;
    m_rtHistValid = histOn;
    m_rtPrevVp = vp;
    m_rtPrevEye = eye;
    m_rtU[0] = 1.0f; m_rtU[1] = (float)w; m_rtU[2] = (float)base;
    m_rtU[3] = (sunShadows ? 1.0f : 0.0f) + (RayTracedOcclusion() > 0.0f ? 2.0f : 0.0f);
    m_stats.rayTraced = true;
}

// One trace draw's uniforms and bindings (the frame's from RayTracingDraw, m_rtDraw; the item's matrix and roughness).
// `water`: a Water's surface (MODE 1 WATER): water's roughness, no SSR mask (lit WATER marches its own).
void SceneRenderer::RayTraceUniforms(PassProgram& p, const visibility::Item& it, bool water) {
    const RtDrawFrame& F = m_rtDraw;
    p.Uniform("u_rtViewProj", F.clipVp.m);
    p.Uniform("u_rtModel", it.model.m);
    p.Uniform4("u_rtEye", F.eye.x, F.eye.y, F.eye.z, 0.0f);
    p.Uniform("u_rtScene", F.scene);
    p.Uniform("u_rtSun", F.sun);
    p.Uniform("u_rtSunColor", F.sunColor);
    p.Uniform("u_rtAmbient", F.ambient);
    p.Uniform("u_rtLights", F.lights);
    p.Uniform("u_rtLocalPos", F.localPos, 4);
    p.Uniform("u_rtLocalSize", F.localSize, 4);
    p.Buffer("rtScene", m_rtScene);
    p.Buffer("lights", F.lightsBuf ? m_clusterLights : m_rtOut);
    p.Buffer("probes", F.out);
    p.Uniform("u_ddgiInfo", F.giInfo);
    p.Uniform("u_ddgiGrid", F.giGrid);
    p.Uniform("u_ddgiOrigin", m_giOrigin);
    SamplerDesc atlasSmp;
    atlasSmp.clamp = true;
    p.Texture("rtAtlas", m_rtAtlas.Valid() ? m_rtAtlas : m_white, atlasSmp);
    // The frame's turn of the noise (a golden-ratio walk: the temporal denoise sees new samples every frame), this
    // item's roughness (MODE 1's cone; lit's own from the shininess; water's 0.05 as lit WATER), and last frame's SSR hits
    // (MODE 1 skips them; not on water).
    const MeshRenderer* imr = it.mr;
    const float rough = water ? 0.05f
                              : imr ? std::min(std::max(std::pow(2.0f / (std::max(imr->shininess, 0.0f) + 2.0f), 0.25f), 0.045f), 1.0f) : 1.0f;
    const bool mask = !water && F.ssrMask.Valid();
    const float frameU[4] = {(float)std::fmod((double)SequenceFrame() * 0.6180339887, 1.0), rough, mask ? 1.0f : 0.0f,
                             m_dev.GetCaps().originBottomLeft ? 1.0f : 0.0f};
    p.Uniform("u_rtFrame", frameU);
    // Round 16 (c): a Hair material's step into the hair (a quarter of its Thickness, 1 cm when 0; lit's round 15 rule):
    // its shadow rays keep light by the nearest blocker's distance.
    const float hairU[4] = {imr && !water ? HairStep(*imr) : 0.0f, 0.0f, 0.0f, 0.0f};
    p.Uniform("u_rtHair", hairU);
    p.Uniform("u_rtPrevVP", m_rtPrevVp.m);
    SamplerDesc maskSmp;
    maskSmp.linear = false; maskSmp.clamp = true;
    p.Texture("ssrMask", mask ? m_dev.RenderTargetColor(F.ssrMask) : m_rtBlack, maskSmp);
}

// The water's traced reflections (round 7): one mirror ray per water pixel (raytrace MODE 1 WATER) into m_rtWaterRt,
// along the normal lit WATER 2 drew into m_rtWaterNrmRt just before (Draw, view kRtWaterNormalView); the resolve (view
// kRtResolveView, after both) writes it as the pixel's fifth record, which lit WATER reads. A water the camera is under is
// left out (from below lit WATER shows the air through the surface and mirrors the water past the critical angle).
void SceneRenderer::RayTracingWater(const std::vector<visibility::Item>& items, int w, int h) {
    SamplerDesc nearest;
    nearest.linear = false; nearest.clamp = true;
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.cull = RenderState::Cull::None;
    const TextureHandle normals = m_waterNormalProg.Valid() ? m_dev.RenderTargetColor(m_rtWaterNrmRt) : m_rtBlack;
    for (std::size_t idx : m_waterItems) {
        const visibility::Item& it = items[idx];
        const Water* wt = it.go ? it.go->GetComponent<Water>() : nullptr;
        if (!wt || !it.mesh) continue;
        Water::Surface su;
        if (CameraUnder(*wt, m_eyeFrame, su)) continue;
        if (!BindDrawGeometry(it.go, *it.mesh, it.batched)) continue;
        RayTraceUniforms(m_rtWaterProg, it, true);
        m_rtWaterProg.Texture("waterNormal", normals, nearest);
        m_rtWaterProg.Uniform4("u_rtWaterPx", 1.0f / (float)std::max(w, 1), 1.0f / (float)std::max(h, 1), 0.0f, 0.0f);
        m_rtWaterProg.Submit(kRtWaterView, st);
        ++m_stats.rtWaterDraws;
    }
}

// ---- Ray-traced global illumination (docs/rendering/okay_renderer.md, "Ray-traced global illumination") ---------------
// The scene's light-probe grid (LightProbeGrid's placement; one placed over the ray scene when the scene has none) lit by
// rays: each frame RayTracedGIProbes() probes shoot kRayTracedGIRays rays through the ray scene (raytrace.okayshader MODE 4,
// a full-screen quad of rays x probes in view kGIRayView), and ddgi.okayshader (view kGIUpdateView) blends what they found
// into each probe's octahedral irradiance and distance maps in the results buffer, before the pixels' records. lit reads
// them (u_probeDims.w 2, u_ddgi) with a visibility test. The ray hits are lit with the probes' own last irradiance, so
// every update adds one more bounce.

bool SceneRenderer::RayTracingGIInit() {
    if (!m_giRayProg.Build(m_dev, "raytrace", std::string(), {{"MODE", 4.0f}})) {
        Log::Warning("[OkayRenderer] ray-traced global illumination: ", m_giRayProg.Error(), " (left out)");
        return false;
    }
    std::string src, path;
    if (!EngineShaderSource("ddgi", src, &path)) return false;
    const ProgramBinaries cb = BuildProgram(src, oshader::ProgramOptions(), m_target, path.empty() ? "ddgi.okayshader (built in)" : path);
    if (cb.ok) m_giUpdate = m_dev.CreateComputeProgram(ToComputeProgramDesc(cb));
    if (!m_giUpdate.Valid()) {
        Log::Warning("[OkayRenderer] ray-traced global illumination: ", cb.ok ? m_dev.LastError() : cb.error, " (left out)");
        m_giRayProg.Destroy();
        return false;
    }
    if (!cb.info.buffers.empty()) m_giStage[1] = cb.info.buffers[0].stage;
    m_giStage[0] = 0;   // probeRays, its only texture
    // The rays' quad: three floats a corner (the trace program's a_position), clip space.
    const float quad[18] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
    VertexLayout vl;
    vl.Add(Attrib::Position, 3);
    m_giQuad = m_dev.CreateVertexBuffer(vl, quad, 6);
    return m_giQuad.Valid();
}

bool SceneRenderer::RayTracingGIPrepare(const Scene& scene) {
    // The grid: the scene's own probe grid when it has one, else one over everything the rays can hit, at most 8 x 4 x 8
    // probes with even spacing (half a spacing in from the scene's box, so few start inside a floor or a wall).
    const LightProbeGrid& pg = scene.renderSettings.probes;
    float origin[4];
    int n[3];
    if (pg.nx > 0 && pg.ny > 0 && pg.nz > 0 && pg.spacing > 1e-3f) {
        origin[0] = pg.origin.x; origin[1] = pg.origin.y; origin[2] = pg.origin.z; origin[3] = pg.spacing;
        n[0] = pg.nx; n[1] = pg.ny; n[2] = pg.nz;
    } else {
        Vec3 mn, mx;
        if (!m_rt || !m_rt->WorldBounds(mn, mx)) return false;
        const Vec3 ext = mx - mn, mid = (mn + mx) * 0.5f;
        const float sp = std::max(std::max(ext.x / 8.0f, ext.z / 8.0f), std::max(ext.y / 4.0f, 0.25f));
        n[0] = std::min(8, std::max(2, (int)std::ceil(ext.x / sp)));
        n[1] = std::min(4, std::max(2, (int)std::ceil(ext.y / sp)));
        n[2] = std::min(8, std::max(2, (int)std::ceil(ext.z / sp)));
        origin[3] = sp;
        origin[0] = mid.x - (float)(n[0] - 1) * sp * 0.5f;
        origin[1] = mid.y - (float)(n[1] - 1) * sp * 0.5f;
        origin[2] = mid.z - (float)(n[2] - 1) * sp * 0.5f;
    }
    const std::uint32_t total = (std::uint32_t)n[0] * (std::uint32_t)n[1] * (std::uint32_t)n[2];
    if (total == 0 || total > 65536u) return false;
    // A different grid starts again (every probe "never updated": the history is someone else's light).
    if (std::memcmp(origin, m_giOrigin, sizeof origin) != 0 || n[0] != m_giN[0] || n[1] != m_giN[1] || n[2] != m_giN[2]) {
        std::memcpy(m_giOrigin, origin, sizeof origin);
        m_giN[0] = n[0]; m_giN[1] = n[1]; m_giN[2] = n[2];
        m_giReset = true;
        m_giNext = 0;
    }
    m_giRecords = total * (2u + 2u * (std::uint32_t)(kRayTracedGITexels * kRayTracedGITexels));
    m_stats.rtGIProbes = total;
    return true;
}

void SceneRenderer::RayTracingGIDraw(ComputeBufferHandle probes, std::uint32_t base, const Vec3& toSun, const float sunColor[4],
                                     const Vec3& ambSky, const Vec3& ambGround, bool lightsBuf) {
    const std::uint32_t total = (std::uint32_t)m_giN[0] * (std::uint32_t)m_giN[1] * (std::uint32_t)m_giN[2];
    const int rows = (int)std::min<std::uint32_t>(total, (std::uint32_t)std::max(RayTracedGIProbes(), 1));
    if (m_giReset) {   // every probe back to "never updated"
        std::vector<float> zeros((std::size_t)m_giRecords * 4, 0.0f);
        m_dev.UpdateComputeBuffer(probes, base, zeros.data(), m_giRecords);
        m_giReset = false;
        m_stats.rtGIReset = true;
    }
    if (!m_giRaysRt.Valid() || m_giRows != rows) {
        m_dev.Destroy(m_giRaysRt);
        RenderTargetDesc d;
        d.width = kRayTracedGIRays; d.height = rows;
        d.colorFormat = TextureFormat::RGBA16F;
        d.depth = false;
        m_giRaysRt = m_dev.CreateRenderTarget(d);
        m_giRows = m_giRaysRt.Valid() ? rows : 0;
        if (!m_giRaysRt.Valid()) return;
    }
    // This frame's turn of the rays (a golden-ratio walk of rotations, so successive updates see different directions).
    ++m_giTurn;
    const float a = (float)m_giTurn * 137.50776f, b = (float)m_giTurn * 61.80340f;
    const Mat4 rot = Mat4::TRS(Vec3{0, 0, 0}, Quat::Euler(std::fmod(b, 360.0f), std::fmod(a, 360.0f), std::fmod(a * 0.5f + b, 360.0f)), Vec3{1, 1, 1});
    const float grid[4] = {(float)m_giN[0], (float)m_giN[1], (float)m_giN[2], (float)m_giNext};
    const float info[4] = {(float)base, (float)kRayTracedGITexels, (float)kRayTracedGIRays, 1.0f};
    const float sky[4] = {ambSky.x, ambSky.y, ambSky.z, 1000.0f};
    const float ground[4] = {ambGround.x, ambGround.y, ambGround.z, 0.0f};
    const float sunU[4] = {toSun.x, toSun.y, toSun.z, 0.0f};   // (a sharp sun for the probes' rays)
    const float sceneU[4] = {(float)m_rt->TopRoot(), (float)m_rt->TopEnd(), 1000.0f, 1.0f};
    const float lightsU[4] = {lightsBuf ? (float)std::min<std::size_t>(SceneLights::List().size(), 16) : 0.0f, m_rtAtlas.Valid() ? 1.0f : 0.0f, 0, 0};
    const float zero4[4] = {0, 0, 0, 0};
    // View kGIRayView: one pixel per ray.
    ViewDesc v;
    v.target = m_giRaysRt;
    v.width = kRayTracedGIRays; v.height = rows;
    m_dev.SetView(kGIRayView, v);
    PassProgram& p = m_giRayProg;
    p.Uniform("u_ddgiGrid", grid);
    p.Uniform("u_ddgiInfo", info);
    p.Uniform("u_ddgiOrigin", m_giOrigin);
    p.Uniform("u_ddgiRot", rot.m);
    p.Uniform("u_rtSky", sky);
    p.Uniform("u_rtGround", ground);
    p.Uniform("u_rtSun", sunU);
    p.Uniform("u_rtSunColor", sunColor);
    p.Uniform("u_rtAmbient", zero4);
    p.Uniform("u_rtScene", sceneU);
    p.Uniform("u_rtLights", lightsU);
    p.Buffer("rtScene", m_rtScene);
    p.Buffer("lights", lightsBuf ? m_clusterLights : m_rtOut);
    p.Buffer("probes", probes);
    SamplerDesc atlasSmp;
    atlasSmp.clamp = true;
    p.Texture("rtAtlas", m_rtAtlas.Valid() ? m_rtAtlas : m_white, atlasSmp);
    p.Texture("ssrMask", m_rtBlack, atlasSmp);   // (MODE 1 only)
    const float frameU[4] = {0, 0, 0, 0};
    p.Uniform("u_rtFrame", frameU);
    m_dev.SetVertexBuffer(m_giQuad);
    RenderState st;
    st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
    p.Submit(kGIRayView, st);
    // View kGIUpdateView: the rays blended into the probes.
    SamplerDesc nearest;
    nearest.linear = false; nearest.clamp = true;
    m_dev.SetTexture((std::uint8_t)m_giStage[0], m_dev.FindUniform(m_giUpdate, "s_probeRays"), m_dev.RenderTargetColor(m_giRaysRt), nearest);
    m_dev.SetComputeBuffer((std::uint8_t)m_giStage[1], probes, BufferAccess::ReadWrite);
    const float uInfo[4] = {(float)base, (float)kRayTracedGITexels, (float)kRayTracedGIRays, (float)rows};
    const float mix[4] = {std::min(std::max(RayTracedGIHysteresis(), 0.0f), 0.99f), 2.0f * m_giOrigin[3], m_giOrigin[3], 12.0f};
    m_dev.SetUniform(m_dev.FindUniform(m_giUpdate, "u_ddgiGrid"), grid);
    m_dev.SetUniform(m_dev.FindUniform(m_giUpdate, "u_ddgiInfo"), uInfo);
    m_dev.SetUniform(m_dev.FindUniform(m_giUpdate, "u_ddgiMix"), mix);
    m_dev.SetUniform(m_dev.FindUniform(m_giUpdate, "u_ddgiRot"), rot.m);
    const std::uint32_t inv = (std::uint32_t)rows * (std::uint32_t)(kRayTracedGITexels * kRayTracedGITexels);
    m_dev.Dispatch(kGIUpdateView, m_giUpdate, (inv + 63u) / 64u);
    m_giNext = (m_giNext + (std::uint32_t)rows) % total;
    m_stats.rtGI = true;
    m_stats.rtGIUpdated = (std::uint32_t)rows;
}
// ---- end of the ray tracing block ----

} // namespace okr
} // namespace okay
