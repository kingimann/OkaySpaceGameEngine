// OkayRenderer on a real API (docs/rendering/okay_renderer.md): bgfx's OpenGL backend under Xvfb with Mesa
// (tests/run_under_xvfb.sh). Real pixels, compared with the renderers we have:
//   * the box scene against the CPU software renderer (rhitest::CheckAgainstSoftware, the check the D3D11 / D3D12
//     renderer tests use), and against the old OpenGL renderer's frame of the same scene (the reference picture: the
//     current renderer's output) within a tolerance;
//   * the material: an unlit box shows its colour exactly; a red point light lights only what it reaches;
//   * the sun's shadow: the floor under a raised box is darker than open floor, and darker than with shadows off;
//   * a texture; a transparent object blends.
// Skips (77) without a display or when bgfx's OpenGL does not start here.
//
// Another backend: OKAY_RENDERER_TEST_BACKEND=d3d11|d3d12|vulkan runs the same checks on it (Windows CI: Direct3D 11 and
// 12 on WARP with OKAY_RENDERER_ADAPTER=warp, the job "OkayRenderer on Windows (WARP)"). Then the backend must start
// (exit 1 if not, never a skip), and the comparisons with the old OpenGL renderer run only where it can draw ($DISPLAY).
#include "test_framework.hpp"
#include "test_sandbox.hpp"
#include "renderer_box_scene.hpp"
#include "gl_test_context.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/Sky.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "okay/Render/Visibility.hpp"
#include "okay/Render/LightingPresets.hpp"   // ApplyDefaultSceneLighting (the default look)
#include "okay/Render/ModelImport.hpp"       // the default look's model pictures (OKAY_TEST_MODEL)
#include "okay/Core/ImageWrite.hpp"
#include "okay/Render/ShadowSetup.hpp"   // PlanShadows, shadowmath (the shadow steps)
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include "okay/Render/OkayRenderer/CameraEffects.hpp"
#include "okay/Render/DofMath.hpp"
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Components/ReflectionProbe.hpp"
#include "okay/Components/Decal.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Environment/WaterShading.hpp"
#include "okay/Render/LightProbeBake.hpp"
#include "okay/Render/OkayRenderer/Textures.hpp"
#include "okay/Texture/Bc.hpp"
#include "okay/Texture/Dds.hpp"
#include "okay/Texture/Mip.hpp"
#include "okay/Texture/Texture.hpp"
#include <fstream>
#include <functional>

#include <filesystem>
#include <system_error>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace okay;
using namespace okay::okr;
namespace ws = okay::watershade;

namespace {

// Set or clear an environment variable; Windows has no setenv/unsetenv (an empty value clears it there).
void PutEnv(const char* name, const char* value) {   // dup-allow: three-line portable setenv, local to this test
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

// A light grey floor slab, 0.2 thick, its top at y = 0, `size` across (the shadow scenes below).
void AddLightFloor(Scene& s, float size) {
    GameObject* floor = s.CreateGameObject("Floor");
    auto* fr = floor->AddComponent<MeshRenderer>();
    fr->mesh = Mesh::Cube(1.0f);
    fr->color = Color::FromBytes(220, 220, 220);
    floor->transform->localPosition = Vec3{0, -0.1f, 0};
    floor->transform->localScale = Vec3{size, 0.2f, size};
}

double MeanAbs(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int* bigDiffs) {
    double sum = 0; int n = 0; int big = 0;
    for (std::size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
        if (a[i + 3] == 0 && b[i + 3] == 0) continue;
        int m = 0;
        for (int k = 0; k < 3; ++k) { const int d = std::abs((int)a[i + k] - (int)b[i + k]); sum += d; m = d > m ? d : m; }
        big += m > 40;
        ++n;
    }
    if (bigDiffs) *bigDiffs = big;
    return n ? sum / (3.0 * n) : 255.0;
}

// A 4 x 4 box average of `big` (W * 4 by H * 4, RGBA8): the 16-samples-a-pixel reference of a W x H frame.
std::vector<std::uint8_t> Downsample4Rect(const std::vector<std::uint8_t>& big, int W, int H) {
    std::vector<std::uint8_t> ref((std::size_t)W * H * 4, 255);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int k = 0; k < 3; ++k) {
                int sum = 0;
                for (int yy = 0; yy < 4; ++yy) for (int xx = 0; xx < 4; ++xx) sum += big[(((std::size_t)(y * 4 + yy) * W * 4) + (std::size_t)(x * 4 + xx)) * 4 + k];
                ref[((std::size_t)y * W + x) * 4 + k] = (std::uint8_t)((sum + 8) / 16);
            }
    return ref;
}
std::vector<std::uint8_t> Downsample4(const std::vector<std::uint8_t>& big, int W) { return Downsample4Rect(big, W, W); }

// A moving object's trail: background pixels of `moving` (W x W) more than two pixels from where it is in `still` (lit
// where red > 10) that are brighter than 24. `worst`: the brightest such pixel.
int TrailPixels(const std::vector<std::uint8_t>& moving, const std::vector<std::uint8_t>& still, int W, int* worst) {
    int ghosts = 0;
    if (worst) *worst = 0;
    for (int y = 1; y < W - 1; ++y)
        for (int x = 1; x < W - 1; ++x) {
            bool nearBox = false;
            for (int dy = -2; dy <= 2 && !nearBox; ++dy)
                for (int dx = -2; dx <= 2 && !nearBox; ++dx) {
                    const int xx = std::min(std::max(x + dx, 0), W - 1), yy = std::min(std::max(y + dy, 0), W - 1);
                    nearBox = still[((std::size_t)yy * W + xx) * 4] > 10;
                }
            if (nearBox) continue;
            const int v = moving[((std::size_t)y * W + x) * 4];
            if (worst) *worst = std::max(*worst, v);
            ghosts += v > 24;
        }
    return ghosts;
}

float Luma(const std::vector<std::uint8_t>& px, std::size_t at) {
    return at + 2 < px.size() ? 0.2126f * px[at] + 0.7152f * px[at + 1] + 0.0722f * px[at + 2] : -1.0f;
}

// Where the world point `p` lands in a picture of W x H drawn with `vp` (rows from the top): the byte offset of its pixel.
std::size_t ScenePixel(const Mat4& vp, int W, int H, Vec3 p) {
    const Vec4 c = vp * Vec4{p, 1.0f};
    const int x = (int)((c.x / c.w * 0.5f + 0.5f) * W), y = (int)((0.5f - c.y / c.w * 0.5f) * H);
    return ((std::size_t)std::min(std::max(y, 0), H - 1) * W + (std::size_t)std::min(std::max(x, 0), W - 1)) * 4;
}

// A sea of still waves (wave speed 0: a fixed pattern of foam and glints) under a sun, no sky and no tone mapping: the scene
// of the water's TAA and motion-blur steps, which carry it sideways or set its waves running. Gives the sea's object.
GameObject* StillSea(Scene& sc) {
    GameObject* go = sc.CreateGameObject("Sea");
    auto* w = go->AddComponent<Water>();
    w->size = 60.0f; w->resolution = 96;
    w->realisticLook = true; w->ripples = 0.0f; w->shoreFoamWidth = 0.0f; w->causticStrength = 0.0f;
    w->style = Water::WaveStyle::Ocean; w->waveHeight = 0.5f; w->waveLength = 4.0f; w->waveSteepness = 0.9f; w->waveCount = 6;
    w->waveSpeed = 0.0f;
    w->foamAmount = 1.0f; w->foamThreshold = 0.85f;
    w->shallowColor = Color::FromBytes(10, 40, 70); w->deepColor = Color::FromBytes(5, 20, 40);
    GameObject* sun = sc.CreateGameObject("Sun");
    auto* l = sun->AddComponent<Light>();
    l->intensity = 1.2f; l->ambient = 0.25f; l->castShadows = false;
    sun->transform->localRotation = Quat::Euler(35.0f, 180.0f, 0.0f);
    sc.renderSettings.skybox = false;
    sc.renderSettings.tonemap = false;
    return go;
}

// The mean difference in brightness between two W x H frames over their lower two thirds (the sea close to the camera in
// those steps, where the pattern is a few pixels across).
double LowerDiff(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int W, int H) {
    double e = 0.0;
    int n = 0;
    for (int y = H / 3; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const std::size_t i = ((std::size_t)y * W + x) * 4;
            e += std::fabs(Luma(a, i) - Luma(b, i)); ++n;
        }
    return e / std::max(n, 1);
}

// One measurement of the running-sea steps (rounds 8 and 9): the still sea with `count` waves toward the camera (down the
// picture), frames of 1/30 s with TAA, the waves running at `speed` and the sea itself carried `move` metres a frame toward
// the camera. Gives TAA's mean error (LowerDiff) against the same frames drawn without anti-aliasing, as the mean over one
// whole jitter cycle (the 8 frames after 16 to fill the history). One frame is not enough: a moving picture leans toward
// the newest frame, which is drawn up to half a pixel off (the jitter), so its error against the frame without jitter
// swings with the place in the cycle (measured for one running wave: 2.02 to 3.45 over the 8 places), and the place
// depends on how many frames were drawn before (other steps, pictures saved, a backend that skips steps). Each
// measurement also starts from SceneRenderer::RestartHistory (the jitter cycle at its start, nothing kept from earlier
// frames), so the same sea gives the same number in both steps of a plain run (the still seas: 0.85 and 0.48).
// `pattern`: the motion picture carries the waves' travel (round 8); `subTexel`: TaaSettings::subTexel (round 9).
// `patternItems`: the last TAA frame's count of pattern-carried waters.
double RunningSeaTaaError(OkayRenderer& r, SceneRenderer& sr, int count, float speed, float move, bool pattern, float subTexel,
                          std::uint32_t* patternItems = nullptr) {
    const int W = 160, H = 96;
    const Vec3 eye{0.0f, 7.0f, 7.0f};
    const Mat4 vp = Mat4::Perspective(45.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    Scene sc{"running sea"};
    GameObject* go = StillSea(sc);
    auto* w = go->GetComponent<Water>();
    w->waveCount = count; w->waveDirection = 90.0f;   // toward +z: toward the camera, down the picture
    w->waveSpeed = speed;
    sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
    const SceneRenderer::ScreenSettings keepS = sr.Screen();
    const float black[4] = {0, 0, 0, 1};
    sr.RestartHistory();   // the jitter cycle from its start, no history of the frames before: the same numbers wherever a step calls this
    sr.Screen().water.patternMotion = pattern;
    sr.Screen().taa.subTexel = subTexel;
    const int fill = 16, cycle = std::max(sr.Screen().taa.jitterFrames, 1);
    auto frame = [&](int f) {
        w->SetWaveTime(2.0f + (float)f * speed / 30.0f);
        go->transform->localPosition = Vec3{0.0f, 0.0f, move * (float)f};
        sc.Update(0.0f);   // the mesh at that time
        return rhitest::Bytes(r.RenderScene(sc, vp, eye, W, H, black), W, H);
    };
    // The cycle's frames without anti-aliasing first (a frame without TAA empties the history, so not in between).
    sr.Screen().antiAliasing = AntiAliasing::Off;
    std::vector<std::vector<std::uint8_t>> plain;
    for (int f = fill; f < fill + cycle; ++f) plain.push_back(frame(f));
    sr.Screen().antiAliasing = AntiAliasing::Temporal;
    double e = 0.0;
    for (int f = 0; f < fill + cycle; ++f) {
        const std::vector<std::uint8_t> taa = frame(f);
        if (f >= fill) e += LowerDiff(taa, plain[(std::size_t)(f - fill)], W, H);
    }
    if (patternItems) *patternItems = sr.LastStats().waterPatternMotion;
    sr.Screen() = keepS;
    return e / cycle;
}

// Draw one full-screen pass of `program` (an .okayshader program text with `attribute vec2 a_position;` and a texture
// slot `tex`) into a w x 1 RGBA8 target and read it back: the device-level probe of the texture checks (cube faces and
// levels, compressed formats). `lod` goes to the program's u_lod.x. Empty when anything fails (printed).
std::vector<std::uint8_t> Probe(Device& dev, const std::string& program, okr::TextureHandle tex, const SamplerDesc& sd, float lod, int w) {
    std::vector<std::uint8_t> out;
    ShaderTarget target;
    if (!ShaderTargetFor(dev.GetCaps().backend, target)) return out;
    const ProgramBinaries b = BuildProgram(program, oshader::ProgramOptions(), target, "probe.okayshader");
    if (!b.ok) { std::printf("  probe program: %s\n", b.error.c_str()); return out; }
    const ProgramHandle prog = dev.CreateProgram(ToProgramDesc(b));
    if (!prog.Valid()) { std::printf("  probe program refused: %s\n", dev.LastError().c_str()); return out; }
    RenderTargetDesc rd; rd.width = w; rd.height = 1; rd.depth = false; rd.readBack = true;
    const RenderTargetHandle rt = dev.CreateRenderTarget(rd);
    const float quad[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    VertexLayout vl; vl.Add(Attrib::Position, 2);
    const VertexBufferHandle vb = dev.CreateVertexBuffer(vl, quad, 6);
    ViewDesc v; v.target = rt; v.width = w; v.height = 1; v.clearColor = true;
    dev.SetView(0, v);
    const float l[4] = {lod, 0, 0, 0};
    dev.SetUniform(dev.FindUniform(prog, "u_lod"), l);
    dev.SetTexture(0, dev.FindUniform(prog, "s_tex"), tex, sd);
    dev.SetVertexBuffer(vb);
    RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
    dev.SetState(st);
    dev.Submit(0, prog);
    out.assign((std::size_t)w * 4u, 0);
    if (!dev.ReadRenderTarget(rt, out.data())) { std::printf("  probe read-back: %s\n", dev.LastError().c_str()); out.clear(); }
    dev.Destroy(vb); dev.Destroy(rt); dev.Destroy(prog);
    return out;
}

// Bits written lowest first into a 16-byte block (the BC7 block's bit order).
struct BlockBits {
    std::uint8_t b[16] = {};
    int at = 0;
    void Put(std::uint32_t v, int n) { for (int i = 0; i < n; ++i, ++at) if ((v >> i) & 1u) b[at / 8] |= (std::uint8_t)(1u << (at % 8)); }
};

// A solid BC7 block in mode 6 (written from the BC7 block layout: mode bits 0000001, then 7-bit R0 R1 G0 G1 B0 B1 A0 A1,
// one p-bit per endpoint, then sixteen indices of 4 bits, 3 for the first): both endpoints (c >> 1, p 1), so every
// index gives the colour (r, g, b, a) exactly; each channel must be odd.
void SolidBc7(int r, int g, int b, int a, std::uint8_t out[16]) {
    BlockBits w;
    w.Put(1u << 6, 7);
    for (int c : {r, r, g, g, b, b, a, a}) w.Put((std::uint32_t)(c >> 1), 7);
    w.Put(1, 1); w.Put(1, 1);
    w.Put(0, 3);
    for (int i = 1; i < 16; ++i) w.Put(0, 4);
    std::memcpy(out, w.b, 16);
}

// The byte offset (RGBA8, rows top-down) of the pixel a world point lands on in a w x h picture drawn with `vp`.
std::size_t PixelOf(const Mat4& vp, const Vec3& p, int w, int h) {
    const Vec4 c = vp * Vec4{p, 1.0f};
    const int x = (int)((c.x / c.w * 0.5f + 0.5f) * (float)w), y = (int)((0.5f - c.y / c.w * 0.5f) * (float)h);
    return ((std::size_t)y * (std::size_t)w + (std::size_t)x) * 4;
}

// A program that writes, at pixel x, the cube texture `tex` read in one direction: pixels 0..5 the six faces' centres
// (+X -X +Y -Y +Z -Z), then whatever `more` adds (lines of the fragment block that set d by i), at level u_lod.x.
std::string CubeFaceProgram(const std::string& more = std::string()) {
    return "program;\nattribute vec2 a_position;\ntexture tex cube;\nuniform vec4 u_lod;\n"
           "vertex { clip = vec4(a_position, 0.0, 1.0); }\n"
           "fragment {\n"
           "  float i = floor(fragcoord.x);\n"
           "  vec3 d = vec3(1.0, 0.0, 0.0);\n"
           "  if (i > 0.5) d = vec3(-1.0, 0.0, 0.0);\n"
           "  if (i > 1.5) d = vec3(0.0, 1.0, 0.0);\n"
           "  if (i > 2.5) d = vec3(0.0, -1.0, 0.0);\n"
           "  if (i > 3.5) d = vec3(0.0, 0.0, 1.0);\n"
           "  if (i > 4.5) d = vec3(0.0, 0.0, -1.0);\n" + more +
           "  color = sampleLevel(tex, d, u_lod.x);\n"
           "}\n";
}

// The fog scenes' back wall: a dark unlit plane far behind, so the fog has a surface to sit in front of.
void AddFogBackWall(Scene& s) {
    GameObject* wall = s.CreateGameObject("Wall");
    auto* wr = wall->AddComponent<MeshRenderer>();
    wr->mesh = Mesh::Cube(1.0f); wr->unlit = true; wr->color = Color::FromBytes(5, 5, 5);
    wall->transform->localPosition = Vec3{0, 0, -20.0f};
    wall->transform->localScale = Vec3{200.0f, 200.0f, 1.0f};
}

// The camera straight in front of a 2 m cube at the origin (the texture checks), the scene started and lit.
void FrontOfCube(Scene& s, Vec3& eye, Mat4& vp) {
    eye = Vec3{0, 0, 3.2f};
    vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
}

// A 64 x 64 frame of `s` (its lights applied first) and its centre pixel's byte offset.
std::vector<std::uint8_t> Shot64(OkayRenderer& r, Scene& s, const Mat4& vp, const Vec3& eye, const float clear[4]) {
    ApplySceneLight(s);
    return rhitest::Bytes(r.RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
}
constexpr std::size_t kMid64 = ((std::size_t)32 * 64 + 32) * 4;

bool Near(const std::uint8_t* px, int r, int g, int b, int tol) {
    return std::abs(px[0] - r) <= tol && std::abs(px[1] - g) <= tol && std::abs(px[2] - b) <= tol;
}

// ---- Everything at once: the courtyard (docs/rendering/okay_renderer.md, "All of it together") -----------------------
// One scene with every recent part of OkayRenderer in it: ray tracing (sun and lamp shadows, glossy reflections) and its
// global illumination, clustered decals, a glass panel, a clear-coat ball, the physical sky with volumetric clouds at
// sunset, TAA, SSR and the volumetric fog. A low wall with a window stands in the sun on the left (light shafts in the
// fog), a terracotta wall on the right throws red light on the floor, a red sail stretched above the courtyard (out of
// the frame) shows only in the floor's traced reflection. Built-in meshes only.
struct Courtyard {
    GameObject* glass = nullptr;
    GameObject* coat = nullptr;
    GameObject* sail = nullptr;
    GameObject* sun = nullptr;
    std::vector<GameObject*> decals;
    Vec3 eye{0.8f, 1.9f, 7.5f}, target{0.0f, 0.5f, -2.5f};
};

MeshRenderer* CourtyardBox(Scene& s, const char* name, Vec3 pos, Vec3 scale, Color c, Mesh mesh = Mesh::Cube(1.0f)) {
    GameObject* g = s.CreateGameObject(name);
    auto* mr = g->AddComponent<MeshRenderer>();
    mr->mesh = std::move(mesh);
    mr->color = c;
    g->transform->localPosition = pos;
    g->transform->localScale = scale;
    return mr;
}

void BuildCourtyard(Scene& s, Courtyard& c, float cloudCover) {
    // The floor: warm stone, glossy (traced reflections blur with its roughness).
    MeshRenderer* floor = CourtyardBox(s, "Floor", Vec3{0, -0.1f, -1.0f}, Vec3{200.0f, 0.2f, 200.0f}, Color{0.50f, 0.46f, 0.42f, 1.0f});
    floor->specular = 0.3f; floor->shininess = 400.0f;
    // The back wall (decals on it), the terracotta wall on the right, the low wall with a window on the left.
    CourtyardBox(s, "Back wall", Vec3{0, 2.25f, -6.4f}, Vec3{15.0f, 4.5f, 0.4f}, Color{0.82f, 0.77f, 0.68f, 1.0f});
    CourtyardBox(s, "Red wall", Vec3{6.8f, 1.75f, -2.4f}, Vec3{0.4f, 3.5f, 8.0f}, Color{0.72f, 0.24f, 0.16f, 1.0f});
    const Color stone{0.74f, 0.70f, 0.62f, 1.0f};
    const float wx = -4.6f, wz0 = -5.0f, wz1 = 0.0f, oz0 = -3.4f, oz1 = -2.0f, oy0 = 1.3f, oy1 = 3.0f, top = 4.0f;
    CourtyardBox(s, "Window wall low", Vec3{wx, oy0 * 0.5f, (wz0 + wz1) * 0.5f}, Vec3{0.35f, oy0, wz1 - wz0}, stone);
    CourtyardBox(s, "Window wall high", Vec3{wx, (oy1 + top) * 0.5f, (wz0 + wz1) * 0.5f}, Vec3{0.35f, top - oy1, wz1 - wz0}, stone);
    CourtyardBox(s, "Window wall back", Vec3{wx, (oy0 + oy1) * 0.5f, (wz0 + oz0) * 0.5f}, Vec3{0.35f, oy1 - oy0, oz0 - wz0}, stone);
    CourtyardBox(s, "Window wall front", Vec3{wx, (oy0 + oy1) * 0.5f, (oz1 + wz1) * 0.5f}, Vec3{0.35f, oy1 - oy0, wz1 - oz1}, stone);
    // A dark post behind the glass (the glass's offset shows on its edge), the glass panel, the clear-coat ball.
    CourtyardBox(s, "Post", Vec3{1.9f, 1.5f, -3.2f}, Vec3{0.3f, 3.0f, 0.3f}, Color{0.12f, 0.11f, 0.10f, 1.0f});
    MeshRenderer* g = CourtyardBox(s, "Glass", Vec3{1.7f, 1.1f, -1.2f}, Vec3{1.4f, 2.2f, 0.4f}, Color::White);   // a thick block
    g->specular = 0.5f; g->roughness = 0.05f; g->transmission = 1.0f; g->ior = 1.5f; g->thickness = 0.4f;
    g->attenuationColor = Color{0.75f, 0.9f, 0.95f, 1.0f}; g->attenuationDistance = 0.6f;
    c.glass = g->gameObject;
    c.glass->transform->localRotation = Quat::Euler(0, 40.0f, 0);
    MeshRenderer* ball = CourtyardBox(s, "Coat ball", Vec3{-1.4f, 0.65f, 1.6f}, Vec3{1.3f, 1.3f, 1.3f}, Color{0.04f, 0.10f, 0.42f, 1.0f},
                                      Mesh::Sphere(0.5f, 48, 32));
    ball->specular = 0.5f; ball->roughness = 0.55f; ball->clearCoat = 1.0f; ball->clearCoatRoughness = 0.04f;
    c.coat = ball->gameObject;
    // The sail: out of the frame above the courtyard; only the floor's reflection rays find it.
    MeshRenderer* sail = CourtyardBox(s, "Sail", Vec3{0.3f, 7.4f, -3.6f}, Vec3{5.0f, 0.08f, 0.6f}, Color{0.85f, 0.16f, 0.12f, 1.0f});
    sail->emissive = Color{1.0f, 0.15f, 0.06f, 1.0f};   // a glowing red canopy (lit from inside: its underside shows)
    c.sail = sail->gameObject;
    // A street lamp with a bench beside it: the lamp's traced soft shadow.
    Mesh lampMesh = Mesh::StreetLamp();
    float lampTop = 0.0f;
    for (const Vec3& v : lampMesh.vertices) lampTop = std::max(lampTop, v.y);
    CourtyardBox(s, "Lamp", Vec3{4.0f, 0.0f, 1.2f}, Vec3{1, 1, 1}, Color{0.15f, 0.15f, 0.16f, 1.0f}, lampMesh);
    CourtyardBox(s, "Bench", Vec3{3.2f, 0.0f, 2.2f}, Vec3{1, 1, 1}, Color{0.45f, 0.30f, 0.18f, 1.0f}, Mesh::Bench());
    GameObject* lamp = s.CreateGameObject("Lamp light");
    Light* ll = lamp->AddComponent<Light>();
    ll->type = Light::Type::Point;
    ll->color = Color{1.0f, 0.72f, 0.42f, 1.0f};
    ll->intensity = 2.2f; ll->range = 7.0f; ll->castShadows = true; ll->shadowSoftness = 0.8f;
    lamp->transform->localPosition = Vec3{4.0f, std::max(lampTop - 0.25f, 1.5f), 1.2f};
    // Decals on the back wall: a blue banner, a gold band low enough for the floor to reflect it, a green square.
    struct D { Vec3 at; Vec3 size; Color tint; };
    const D decals[3] = {{Vec3{-1.8f, 2.7f, -5.6f}, Vec3{2.4f, 1.6f, 1.0f}, Color{0.10f, 0.25f, 0.85f, 1.0f}},
                         {Vec3{2.2f, 0.9f, -5.6f}, Vec3{5.0f, 0.35f, 1.0f}, Color{0.95f, 0.70f, 0.10f, 1.0f}},
                         {Vec3{3.8f, 2.9f, -5.6f}, Vec3{1.0f, 1.0f, 1.0f}, Color{0.15f, 0.65f, 0.25f, 1.0f}}};
    for (const D& d : decals) {
        GameObject* go = s.CreateGameObject("Decal");
        go->transform->localPosition = d.at;
        go->transform->localRotation = Quat::Euler(0, 180.0f, 0);
        if (go->transform->Forward().z > 0.0f) go->transform->localRotation = Quat::Euler(0, 0, 0);   // projecting along -z
        auto* dc = go->AddComponent<Decal>();
        dc->size = d.size;
        dc->tint = d.tint;
        c.decals.push_back(go);
    }
    // The sun low in the west (from -x, a little from behind), the sunset sky with clouds, fog in the air.
    c.sun = s.CreateGameObject("Sun");
    Light* sl = c.sun->AddComponent<Light>();
    sl->intensity = 5.0f; sl->ambient = 0.2f; sl->shadowSoftness = 0.25f;   // (the air reddens and dims it near the horizon)
    c.sun->transform->localRotation = Quat::LookRotation(Vec3{1.0f, -0.06f, 0.10f}.Normalized());
    auto& rs = s.renderSettings;
    rs.skybox = true;
    rs.skyMode = Scene::RenderSettings::SkyProcedural;
    rs.cloudCover = cloudCover;
    rs.cloudDensity = 0.7f;
    rs.cloudSpeed = 0.0f;
    rs.cloudScale = 2.0f;   // (with the pinned clock: the courtyard in sunshine between the clouds)
    rs.tonemap = true;
    rs.fog = true;
    rs.fogMode = Scene::RenderSettings::FogExponential;
    rs.fogDensity = 0.01f;
    rs.fogColor = Color{0.42f, 0.38f, 0.36f, 1.0f};
    rs.ambientMode = Scene::RenderSettings::AmbientHemisphere;
    // The light-probe grid over the courtyard (the rays' GI lights it; without one the grid would be placed over
    // everything the rays can hit, the whole 200 m ground, and its probes would be 25 m apart).
    rs.probes.origin = Vec3{-6.0f, 0.6f, -5.5f};
    rs.probes.spacing = 1.5f;
    rs.probes.nx = 9; rs.probes.ny = 3; rs.probes.nz = 8;
}

// Switches everything this test combines on (on = true) or back to how it was.
struct ComboSwitches {
    bool rt = false, gi = false, shadows = false, sky = false;
    SceneRenderer::ScreenSettings screen;
};

// The pixel a world point lands on in RenderScene's read-back (top row first); -1 off the picture.
long CourtyardPixel(const Mat4& vp, int W, int H, Vec3 p) {
    const Vec4 c = vp * Vec4{p, 1.0f};
    if (c.w <= 0.0f) return -1;
    const int x = (int)std::floor((c.x / c.w * 0.5f + 0.5f) * W), yUp = (int)std::floor((c.y / c.w * 0.5f + 0.5f) * H);
    if (x < 0 || x >= W || yUp < 0 || yUp >= H) return -1;
    const int y = H - 1 - yUp;   // RenderScene's read-back: its top row first
    return (long)(((std::size_t)y * W + (std::size_t)x) * 4);
}

// The read-back's pixels a world box covers on screen (its 8 corners' rectangle, `margin` pixels wider), and the same for
// its mirror image in the floor (y -> -y) when `mirror`: where turning that object's feature off may change the picture.
std::vector<char> CourtyardRegion(const Mat4& vp, int W, int H, const std::vector<std::pair<Vec3, Vec3>>& boxes,
                                  int margin, bool mirror) {
    std::vector<char> in((std::size_t)W * H, 0);
    for (const auto& b : boxes)
        for (int m = 0; m < (mirror ? 2 : 1); ++m) {
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            bool behind = false;
            for (int k = 0; k < 8; ++k) {
                Vec3 p{(k & 1) ? b.second.x : b.first.x, (k & 2) ? b.second.y : b.first.y, (k & 4) ? b.second.z : b.first.z};
                if (m == 1) p.y = -p.y;
                const Vec4 c = vp * Vec4{p, 1.0f};
                if (c.w <= 0.01f) { behind = true; break; }
                const float x = (c.x / c.w * 0.5f + 0.5f) * W, yUp = (c.y / c.w * 0.5f + 0.5f) * H;
                x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, yUp); y1 = std::max(y1, yUp);
            }
            if (behind) { std::fill(in.begin(), in.end(), 1); continue; }
            for (int yUp = std::max(0, (int)y0 - margin); yUp <= std::min(H - 1, (int)y1 + margin); ++yUp)
                for (int x = std::max(0, (int)x0 - margin); x <= std::min(W - 1, (int)x1 + margin); ++x)
                    in[(std::size_t)(H - 1 - yUp) * W + (std::size_t)x] = 1;   // (top row first)
        }
    return in;
}

// Pixels outside `region` whose colour changed by more than `limit` in any channel between two pictures.
int CourtyardChangedOutside(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, const std::vector<char>& region, int limit) {
    int n = 0;
    for (std::size_t i = 0; i < region.size() && i * 4 + 2 < a.size() && i * 4 + 2 < b.size(); ++i) {
        if (region[i]) continue;
        for (int ch = 0; ch < 3; ++ch)
            if (std::abs((int)a[i * 4 + ch] - (int)b[i * 4 + ch]) > limit) { ++n; break; }
    }
    return n;
}

std::pair<Vec3, Vec3> CourtyardBounds(GameObject* go) {
    const MeshRenderer* mr = go->GetComponent<MeshRenderer>();
    Vec3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    const Mat4 m = go->transform->LocalToWorldMatrix();
    if (mr)
        for (const Vec3& v : mr->mesh.vertices) { const Vec3 w = m.MultiplyPoint(v); mn = Vec3::Min(mn, w); mx = Vec3::Max(mx, w); }
    return {mn, mx};
}

// Where a box's sun shadow falls on the floor (y = 0): its 8 corners carried along the light's direction (the sun's
// forward axis) down to the floor, and the box itself, as one box (at most 60 units long).
std::pair<Vec3, Vec3> CourtyardShadowFootprint(const std::pair<Vec3, Vec3>& b, GameObject* sun) {
    const Vec3 d = sun->transform->Forward().Normalized();
    Vec3 mn = b.first, mx = b.second;
    for (int k = 0; k < 8; ++k) {
        const Vec3 p{(k & 1) ? b.second.x : b.first.x, (k & 2) ? b.second.y : b.first.y, (k & 4) ? b.second.z : b.first.z};
        const float t = d.y < -1e-4f ? std::min(p.y / -d.y, 60.0f) : 60.0f;
        const Vec3 q = p + d * t;
        mn = Vec3::Min(mn, Vec3{q.x, 0.0f, q.z}); mx = Vec3::Max(mx, Vec3{q.x, 0.0f, q.z});
    }
    return {mn, mx};
}

std::pair<Vec3, Vec3> CourtyardDecalBounds(GameObject* go) {
    const Decal* d = go->GetComponent<Decal>();
    Vec3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    const Mat4 m = go->transform->LocalToWorldMatrix();
    for (int k = 0; k < 8; ++k) {
        const Vec3 p = m.MultiplyPoint(Vec3{(k & 1) ? d->size.x * 0.5f : -d->size.x * 0.5f, (k & 2) ? d->size.y * 0.5f : -d->size.y * 0.5f,
                                            (k & 4) ? d->size.z : 0.0f});
        mn = Vec3::Min(mn, p); mx = Vec3::Max(mx, p);
    }
    return {mn, mx};
}

// Every feature on (`on`), or the state before (restored from `keep`).
void CourtyardSwitches(SceneRenderer& sc, bool on, ComboSwitches& keep) {
    if (on) {
        keep.rt = SceneRenderer::RayTracing(); keep.gi = SceneRenderer::RayTracedGI(); keep.shadows = ShadowsEnabled();
        keep.sky = SkyPassEnabled(); keep.screen = sc.Screen();
        SceneRenderer::RayTracing() = true;
        SceneRenderer::RayTracedGI() = true;
        ShadowsEnabled() = true;
        SkyPassEnabled() = true;
        sc.Screen().antiAliasing = AntiAliasing::Temporal;
        sc.Screen().ssr.on = true;
        sc.Screen().fog.on = true;
        sc.Screen().sky = SkySettings();
        sc.Screen().sky.clockSeconds = 0.0;   // pinned: the same clouds every run
        sc.Screen().sky.atmosphere = true;
        sc.Screen().sky.clouds = true;
    } else {
        SceneRenderer::RayTracing() = keep.rt; SceneRenderer::RayTracedGI() = keep.gi; ShadowsEnabled() = keep.shadows;
        SkyPassEnabled() = keep.sky; sc.Screen() = keep.screen;
    }
}

void CombinationTest(OkayRenderer& r, const char* shots, const float clear[4]) {
    SceneRenderer* sc = r.Scene3D();
    if (!sc || !r.GetDevice()->GetComputeCaps().compute || !sc->RayTracingReady()) {
        std::printf("  (no compute or no ray tracing here: not run)\n");
        return;
    }
    ComboSwitches keep;
    CourtyardSwitches(*sc, true, keep);
    // Every warning or error the renderer logs while drawing it.
    std::vector<std::string> logged;
    const Log::Sink oldSink = Log::sink;
    Log::sink = [&](Log::Level lv, const std::string& line) {
        if (lv == Log::Level::Warning || lv == Log::Level::Error) logged.push_back(line);
        if (oldSink) oldSink(lv, line);
    };
    const int W = 256, H = 144;
    Courtyard c;
    Scene s{"courtyard"};
    BuildCourtyard(s, c, 0.3f);
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
    const Mat4 vp = Mat4::Perspective(65.0f, (float)W / H, 0.1f, 400.0f) * Mat4::LookAt(c.eye, c.target, Vec3{0, 1, 0});
    // `frames` frames, the picture the mean of the last eight (TAA's whole jitter cycle; the traced noise turns every frame).
    auto settle = [&](int frames) {
        std::vector<std::uint32_t> sum;
        std::vector<std::uint8_t> px;
        for (int k = 0; k < frames; ++k) {
            px = rhitest::Bytes(r.RenderScene(s, vp, c.eye, W, H, clear), W, H);
            if (k + 8 < frames) continue;
            if (sum.empty()) sum.assign(px.size(), 0);
            for (std::size_t i = 0; i < px.size(); ++i) sum[i] += px[i];
        }
        const std::uint32_t n = (std::uint32_t)std::min(frames, 8);
        for (std::size_t i = 0; i < px.size() && !sum.empty(); ++i) px[i] = (std::uint8_t)((sum[i] + n / 2) / n);
        return px;
    };
    const std::vector<std::uint8_t> base = settle(48);   // (the GI and the clouds settle over tens of frames)
    const SceneRenderer::Stats st = sc->LastStats();
    // 1. Drawn, every part in it, no NaN (a NaN reaches the picture as black: the sky and the ambient light leave none).
    int black = 0;
    for (std::size_t i = 0; i + 3 < base.size(); i += 4) black += (base[i] == 0 && base[i + 1] == 0 && base[i + 2] == 0) ? 1 : 0;
    std::printf("  courtyard: fog cascades %u, traced %s, GI %s (%u probes), clustered decals %s, see-through %u (frame copied %s), atmosphere %s,"
                " clouds %s, volumetric fog %s, SSR %s, TAA %s, traced local lights %u, reflectors %u; black pixels %d; %zu warnings\n",
                st.fogCascades, st.rayTraced ? "yes" : "no", st.rtGI ? "yes" : "no", st.rtGIProbes, st.decalsClustered ? "yes" : "no", st.transmissive,
                st.refraction ? "yes" : "no", st.atmosphere ? "yes" : "no", st.clouds ? "yes" : "no", st.volumetricFog ? "yes" : "no",
                st.ssr ? "yes" : "no", st.taa ? "yes" : "no", st.rtLocalLights, st.rtReflectors, black, logged.size());
    for (const std::string& l : logged) std::printf("    logged: %s\n", l.c_str());
    CHECK(st.fogCascades > 0);
    CHECK(st.rayTraced && st.rtGI && st.decalsClustered && st.transmissive >= 1 && st.refraction && st.atmosphere && st.clouds &&
          st.volumetricFog && st.ssr && st.taa);
    CHECK(black == 0);
    CHECK(logged.empty());
    // 2. Each part's own effect.
    // Decal: the blue banner's centre is blue.
    const long atBanner = CourtyardPixel(vp, W, H, Vec3{-1.8f, 2.7f, -6.2f});
    // Clear coat: its brightest point, against the coat off; the glass: the post's edge along a row through the glass.
    auto brightest = [&](const std::vector<std::uint8_t>& px, GameObject* go) {
        const auto bb = CourtyardBounds(go);
        const std::vector<char> reg = CourtyardRegion(vp, W, H, {bb}, 0, false);
        float best = 0.0f;
        for (std::size_t i = 0; i < reg.size(); ++i) if (reg[i]) best = std::max(best, Luma(px, i * 4));
        return best;
    };
    const long glassRow = CourtyardPixel(vp, W, H, Vec3{1.7f, 1.4f, -1.2f});
    auto postEdge = [&](const std::vector<std::uint8_t>& px) {   // the post's centre near it, along the glass's row: the
        if (glassRow < 0) return -1.0f;                            // darkness-weighted mean column (to a fraction of a pixel)
        const std::size_t row = (std::size_t)glassRow / 4 / (std::size_t)W;
        const long postCol = CourtyardPixel(vp, W, H, Vec3{1.9f, 1.4f, -3.2f});
        if (postCol < 0) return -1.0f;
        const int mid = (int)(((std::size_t)postCol / 4) % (std::size_t)W);
        float lightest = 0.0f;
        for (int x = std::max(mid - 8, 0); x <= std::min(mid + 8, W - 1); ++x) lightest = std::max(lightest, Luma(px, (row * W + (std::size_t)x) * 4));
        double sw = 0.0, sx = 0.0;
        for (int x = std::max(mid - 8, 0); x <= std::min(mid + 8, W - 1); ++x) {
            const double dark = std::max(0.0, (double)lightest - Luma(px, (row * W + (std::size_t)x) * 4) - 10.0);
            sw += dark; sx += dark * x;
        }
        return sw > 0.0 ? (float)(sx / sw) : -1.0f;
    };
    // GI: the floor at the foot of the red wall, red over green; the traced reflection: the sail's mirror image in the floor.
    const long atBleed = CourtyardPixel(vp, W, H, Vec3{5.9f, 0.0f, -2.0f});
    const Vec3 sailAt = c.sail->transform->localPosition;
    const long sailOnScreen = CourtyardPixel(vp, W, H, sailAt);
    // The floor point that mirrors the sail's centre: on the line from the eye to its image below the floor, at y = 0.
    const Vec3 image{sailAt.x, -sailAt.y, sailAt.z};
    const Vec3 mirrorAt = c.eye + (image - c.eye) * (c.eye.y / (c.eye.y - image.y));
    const long atMirror = CourtyardPixel(vp, W, H, mirrorAt);
    auto redness = [](const std::vector<std::uint8_t>& px, long at) { return at < 0 ? 0 : (int)px[(std::size_t)at] - (int)px[(std::size_t)at + 1]; };
    // The reddest point within 4 pixels of `at` (the glossy floor spreads the reflection around the mirror point).
    auto reddest = [&](const std::vector<std::uint8_t>& px, long at) {
        if (at < 0) return 0;
        const int x0 = (int)((at / 4) % W), y0 = (int)((at / 4) / W);
        int best = -255;
        for (int y = std::max(y0 - 4, 0); y <= std::min(y0 + 4, H - 1); ++y)
            for (int x = std::max(x0 - 4, 0); x <= std::min(x0 + 4, W - 1); ++x) best = std::max(best, redness(px, ((long)y * W + x) * 4));
        return best;
    };
    auto blueness = [](const std::vector<std::uint8_t>& px, long at) { return at < 0 ? 0 : (int)px[(std::size_t)at + 2] - (int)px[(std::size_t)at]; };
    // 3. Each part off in turn: only its own region changes (beyond what four more frames change anyway).
    struct Off { const char* name; std::function<void(bool)> set; std::vector<std::pair<Vec3, Vec3>> boxes; };
    std::vector<std::pair<Vec3, Vec3>> decalBoxes;
    for (GameObject* d : c.decals) decalBoxes.push_back(CourtyardDecalBounds(d));
    MeshRenderer* glassMr = c.glass->GetComponent<MeshRenderer>();
    MeshRenderer* coatMr = c.coat->GetComponent<MeshRenderer>();
    std::vector<Off> offs = {
        {"decals", [&](bool off) { for (GameObject* d : c.decals) d->active = !off; }, decalBoxes},
        {"glass", [&](bool off) { glassMr->transmission = off ? 0.0f : 1.0f; }, {CourtyardBounds(c.glass)}},
        {"clear coat", [&](bool off) { coatMr->clearCoat = off ? 0.0f : 1.0f; }, {CourtyardBounds(c.coat)}},
    };
    // Each against the pictures just before and after it with everything on: the GI's probes and the clouds still move a
    // little over tens of frames, so what those two differ by outside the region is what the region test allows.
    // Twice: with the rays (their GI's probes keep moving a little, so the allowance is what the pictures before and
    // after differ by there), then without them, where nothing else moves and the test is exact.
    std::vector<std::uint8_t> offPx[3];
    for (int pass = 0; pass < 2; ++pass) {
        SceneRenderer::RayTracing() = pass == 0;
        for (std::size_t k = 0; k < offs.size(); ++k) {
            const std::vector<std::uint8_t> before = settle(16);
            offs[k].set(true);
            std::vector<std::uint8_t> off = settle(16);
            offs[k].set(false);
            const std::vector<std::uint8_t> after = settle(16);
            // With the rays a see-through object's sun shadow is traced through it (lighter than an opaque one's), so in the
            // traced pass the glass's region also holds its shadow on the floor: its box carried along the sunlight to the
            // ground (the sun is low here, so that is a long strip behind it).
            std::vector<std::pair<Vec3, Vec3>> boxes = offs[k].boxes;
            if (pass == 0 && std::string(offs[k].name) == "glass") boxes.push_back(CourtyardShadowFootprint(boxes[0], c.sun));
            const std::vector<char> reg = CourtyardRegion(vp, W, H, boxes, 4, true);
            int inside = 0, total = 0;
            for (std::size_t i = 0; i < reg.size(); ++i) total += reg[i];
            for (std::size_t i = 0; i < reg.size(); ++i)
                if (reg[i]) for (int ch = 0; ch < 3; ++ch) if (std::abs((int)off[i * 4 + ch] - (int)after[i * 4 + ch]) > 12) { ++inside; break; }
            const int outside = CourtyardChangedOutside(after, off, reg, 12);
            const int drift = CourtyardChangedOutside(before, after, reg, 12);
            std::printf("  %s, %s off: %d of its %d pixels changed, %d outside them (on before and after differ there by %d)\n",
                        pass == 0 ? "traced" : "not traced", offs[k].name, inside, total, outside, drift);
            // Clear coat only adds a highlight (a thin bright streak), so fewer of its pixels move than for the decal or the
            // glass: 20 on WARP without the rays. Its brightness check below is the stricter one for it.
            CHECK(inside > (std::string(offs[k].name) == "clear coat" ? 8 : 20));
            CHECK(outside <= drift + (pass == 0 ? W * H / 200 : W * H / 2000));
            if (pass == 0) offPx[k] = std::move(off);
        }
    }
    SceneRenderer::RayTracing() = true;
    settle(16);
    const float coatOn = brightest(base, c.coat), coatOff = brightest(offPx[2], c.coat);
    // The glass's offset: the same glass with an index of refraction of 1 (its reflections the same, the post seen straight).
    std::vector<float> e15, e10;
    for (int round = 0; round < 2; ++round) {   // twice each, in turn
        glassMr->ior = 1.5f; e15.push_back(postEdge(settle(8)));
        glassMr->ior = 1.0f; e10.push_back(postEdge(settle(8)));
    }
    const float edgeGlass = 0.5f * (e15[0] + e15[1]), edgeNoGlass = 0.5f * (e10[0] + e10[1]);
    glassMr->ior = 1.5f;
    settle(12);   // back to everything on
    // The traced reflection: ray tracing off (SSR alone cannot see the sail).
    SceneRenderer::RayTracing() = false;
    const std::vector<std::uint8_t> noRt = settle(12);
    SceneRenderer::RayTracing() = true;
    settle(12);
    // GI off.
    SceneRenderer::RayTracedGI() = false;
    const std::vector<std::uint8_t> noGi = settle(8);
    SceneRenderer::RayTracedGI() = true;
    // The clouds' shadow: overcast against no clouds, on the sunlit floor in front of the red wall.
    // (The sun 40 degrees up for this: at sunset the clouds that shade a point are tens of kilometres away, past the
    // clouds' shadow map.)
    const long atSunlit = CourtyardPixel(vp, W, H, Vec3{1.0f, 0.0f, 3.5f});
    const Quat sunWas = c.sun->transform->localRotation;
    c.sun->transform->localRotation = Quat::LookRotation(Vec3{1.0f, -0.85f, 0.10f}.Normalized());
    ApplySceneLight(s);
    s.renderSettings.cloudCover = 1.0f;
    const std::vector<std::uint8_t> overcast = settle(16);
    sc->Screen().sky.clouds = false;
    const std::vector<std::uint8_t> noClouds = settle(8);
    sc->Screen().sky.clouds = true;
    s.renderSettings.cloudCover = 0.3f;
    c.sun->transform->localRotation = sunWas;
    ApplySceneLight(s);
    std::printf("  decal: the banner's blue over red %d (off %d); glass: the post's centre at column %.2f through it, %.2f through glass that does not bend light (index 1);"
                " clear coat: brightest %.1f (off %.1f)\n", blueness(base, atBanner), blueness(offPx[0], atBanner), edgeGlass,
                edgeNoGlass, coatOn, coatOff);
    std::printf("  the sail %s the frame; its mirror image in the floor: red over green %d traced, %d without the rays; GI: the floor"
                " by the red wall red over green %d, %d without; the sunlit floor %.1f under an overcast sky, %.1f without clouds\n",
                sailOnScreen < 0 ? "outside" : "INSIDE", reddest(base, atMirror), reddest(noRt, atMirror), redness(base, atBleed),
                redness(noGi, atBleed), Luma(overcast, (std::size_t)std::max(atSunlit, 0L)), Luma(noClouds, (std::size_t)std::max(atSunlit, 0L)));
    CHECK(blueness(base, atBanner) > blueness(offPx[0], atBanner) + 30);
    CHECK(edgeGlass >= 0.0f && edgeNoGlass >= 0.0f && std::fabs(edgeGlass - edgeNoGlass) >= 0.5f);
    CHECK(coatOn > coatOff + 8.0f);
    CHECK(sailOnScreen < 0 && atMirror >= 0);
    CHECK(reddest(base, atMirror) > reddest(noRt, atMirror) + 6);
    CHECK(redness(base, atBleed) > redness(noGi, atBleed) + 2);
    CHECK(atSunlit >= 0 && Luma(overcast, (std::size_t)atSunlit) < Luma(noClouds, (std::size_t)atSunlit) - 10.0f);
    CHECK(logged.empty());
    if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_combo_courtyard.png", rhitest::FlipRows(base.data(), W, H), W, H);
    Log::sink = oldSink;
    CourtyardSwitches(*sc, false, keep);
}

// The owner's showcase (1280 x 720, only with OKAY_TEST_SHOTS): the courtyard at sunset with everything on, and with
// everything new off (no rays, no GI, no SSR, no TAA, the flat fog, the gradient sky, no clouds, no glass or clear coat,
// no light clusters).
void CourtyardShowcase(OkayRenderer& r, const char* shots, const float clear[4]) {
    SceneRenderer* sc = r.Scene3D();
    if (!sc || !shots) return;
    ComboSwitches keep;
    CourtyardSwitches(*sc, true, keep);
    const int W = 1280, H = 720;
    for (int pass = 0; pass < 2; ++pass) {
        const bool on = pass == 0;
        Courtyard c;
        Scene s{"courtyard showcase"};
        BuildCourtyard(s, c, 0.3f);
        if (!on) {
            c.glass->GetComponent<MeshRenderer>()->transmission = 0.0f;
            c.coat->GetComponent<MeshRenderer>()->clearCoat = 0.0f;
        }
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        SceneRenderer::RayTracing() = on;
        SceneRenderer::RayTracedGI() = on;
        SceneRenderer::ClusteredLighting() = on;
        sc->Screen().antiAliasing = on ? AntiAliasing::Temporal : AntiAliasing::Host;
        sc->Screen().ssr.on = on;
        sc->Screen().fog.on = on;
        sc->Screen().sky.atmosphere = on;
        sc->Screen().sky.clouds = on;
        const Mat4 vp = Mat4::Perspective(65.0f, (float)W / H, 0.1f, 400.0f) * Mat4::LookAt(c.eye, c.target, Vec3{0, 1, 0});
        std::vector<std::uint8_t> px;
        for (int k = 0; k < (on ? 24 : 2); ++k) px = rhitest::Bytes(r.RenderScene(s, vp, c.eye, W, H, clear), W, H);
        rhitest::SaveUpright(std::string(shots) + (on ? "/okr_showcase_full_on.png" : "/okr_showcase_full_off.png"),
                             rhitest::FlipRows(px.data(), W, H), W, H);
    }
    SceneRenderer::ClusteredLighting() = true;
    CourtyardSwitches(*sc, false, keep);
}


// ---- Round 13 (docs/rendering/okay_renderer.md "Round 13"). Each part sets the settings it needs and puts them back;
// with OKAY_TEST_ROUND13_ONLY set main runs only these, right after starting the renderer. ----

// The pixel (column, row from the top) world point `p` falls on.
void PixelAt(const Mat4& vp, const Vec3& p, int W, int H, int& cx, int& cy) {
    const Vec4 c = vp * Vec4{p, 1.0f};
    cx = (int)((c.x / c.w * 0.5f + 0.5f) * (float)W); cy = (int)((0.5f - c.y / c.w * 0.5f) * (float)H);
}

// Mean of channel `ch` (3: the luma) over the (2 half + 1)^2 pixels around world point `p` (rows top-down, as Bytes gives them).
double MeanAt(const std::vector<std::uint8_t>& px, int W, int H, const Mat4& vp, const Vec3& p, int ch, int half) {
    int cx = 0, cy = 0;
    PixelAt(vp, p, W, H, cx, cy);
    double sum = 0.0;
    int n = 0;
    for (int y = cy - half; y <= cy + half; ++y)
        for (int x = cx - half; x <= cx + half; ++x) {
            if (x < 0 || y < 0 || x >= W || y >= H) continue;
            const std::size_t i = ((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4;
            sum += ch == 3 ? 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2] : (double)px[i + (std::size_t)ch];
            ++n;
        }
    return n ? sum / n : 0.0;
}

// Round 11's lights (round 14's receiver part shares them): the sun straight down (`lamp` 0), or a spot (1) or point
// light (2) at `at` looking straight down, with the sun kept only as a dim ambient. `lampI`: the spot's and the point's
// intensity.
void ShadowTestLights(Scene& s, int lamp, float sunI, const float lampI[2], float spotAngle, const Vec3& at) {
    GameObject* sun = s.CreateGameObject("Sun");
    Light* sl = sun->AddComponent<Light>();
    sl->intensity = lamp == 0 ? sunI : 0.0005f; sl->ambient = 0.15f; sl->castShadows = lamp == 0;
    sun->transform->localRotation = Quat::Euler(90.0f, 0, 0);   // straight down
    if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
    if (lamp != 0) {
        GameObject* lg = s.CreateGameObject("Lamp");
        Light* l = lg->AddComponent<Light>();
        l->type = lamp == 1 ? Light::Type::Spot : Light::Type::Point;
        l->spotAngle = spotAngle; l->range = 12.0f; l->intensity = lampI[lamp == 1 ? 0 : 1];
        lg->transform->localPosition = at;
        lg->transform->LookAt(Vec3{at.x, 0, at.z + 0.001f});
    }
}

// The settings a round 11 or later step changes, put back when the step ends.
struct R11Keep {
    SceneRenderer* fs; SceneRenderer::ScreenSettings p; bool rt, gi, sh;
    explicit R11Keep(SceneRenderer* f)
        : fs(f), p(f->Screen()), rt(SceneRenderer::RayTracing()), gi(SceneRenderer::RayTracedGI()), sh(ShadowsEnabled()) {}
    ~R11Keep() { SceneRenderer::RayTracing() = rt; SceneRenderer::RayTracedGI() = gi; ShadowsEnabled() = sh; fs->Screen() = p; }
    R11Keep(const R11Keep&) = delete; R11Keep& operator=(const R11Keep&) = delete;
};

// One sample a pixel and nothing that moves from frame to frame or draws over the scene (rounds 10 to 13 start from it).
void MeasuringFrame(SceneRenderer* fs) {
    fs->Screen().antiAliasing = AntiAliasing::Off; fs->Screen().ssr.on = false; fs->Screen().fog.on = false;
    fs->Screen().sky.atmosphere = false; fs->Screen().sky.clouds = false; fs->Screen().camera.lensFlare = false;
    fs->Screen().contactShadows = false;
    fs->Screen().screenGi.on = false;   // (round 13: its rays turn every frame; its own part turns it on)
}

// The standard deviation of the luma over the pixels x0..x1, y0..y1 (held to the picture).
double LumaSpreadIn(const std::vector<std::uint8_t>& px, int W, int H, int x0, int x1, int y0, int y1) {
    double s = 0.0, s2 = 0.0;
    int n = 0;
    for (int y = std::max(std::min(y0, y1), 0); y <= std::min(std::max(y0, y1), H - 1); ++y)
        for (int x = std::max(std::min(x0, x1), 0); x <= std::min(std::max(x0, x1), W - 1); ++x) {
            const std::uint8_t* q = &px[((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4];
            const double l = 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2];
            s += l; s2 += l * l; ++n;
        }
    const double m = n ? s / n : 0.0;
    return n ? std::sqrt(std::max(0.0, s2 / n - m * m)) : 0.0;
}

// The standard deviation of the luma over a w x h window centred on world point `p`.
double LumaSpread(const std::vector<std::uint8_t>& px, int W, int H, const Mat4& vp, const Vec3& p, int half) {
    int cx = 0, cy = 0;
    PixelAt(vp, p, W, H, cx, cy);
    return LumaSpreadIn(px, W, H, cx - half, cx + half, cy - half, cy + half);
}

void SaveRound13Shot(const char* shots, const char* name, const std::vector<std::uint8_t>& px, int W, int H) {
    if (!shots) return;
    rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), W, H), W, H);
}

// Two frames of a started scene (the second one read back): the temporal parts have their history.
std::vector<std::uint8_t> TwoFrames(OkayRenderer& r, Scene& s, const Mat4& vp, const Vec3& eye, int W, int H, const float bg[4]) {
    r.RenderScene(s, vp, eye, W, H, bg);
    return rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, bg), W, H);
}

// The mean wall time of `frames` frames of a started scene (read back each: the GPU's work included), after two to settle.
double FrameMs(OkayRenderer& r, Scene& s, const Mat4& vp, const Vec3& eye, int W, int H, int frames) {
    const float bg[4] = {0, 0, 0, 1};
    for (int k = 0; k < 2; ++k) r.RenderScene(s, vp, eye, W, H, bg);
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < frames; ++k) r.RenderScene(s, vp, eye, W, H, bg);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
}

// Round 15: a picture of a started scene after `frames` frames, saved as `name` (with OKAY_TEST_SHOTS), and its frame time.
void PictureShot(OkayRenderer& r, Scene& s, const Mat4& pvp, const Vec3& pe, int PW, int PH, const float bg[4], int frames,
                 const char* shots, const char* name) {
    std::vector<std::uint8_t> px;
    for (int k = 0; k < frames; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
    SaveRound13Shot(shots, name, px, PW, PH);
    std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
}

// Rounds 13 to 15's pictures: start `s` (one update of `dt`, its light applied), then PictureShot at 640 x 400 after two frames
// from `pe` looking at `at` (`fov` degrees, the far plane `farPlane`) over the clear colour `bg`.
void StartAndShoot(OkayRenderer& r, Scene& s, float dt, const Vec3& pe, const Vec3& at, float fov, float farPlane, const float bg[4],
                   const char* shots, const char* name) {
    s.Start(); s.Update(dt); ApplySceneLight(s);
    const int PW = 640, PH = 400;
    const Mat4 pvp = Mat4::Perspective(fov, (float)PW / PH, 0.05f, farPlane) * Mat4::LookAt(pe, at, Vec3{0, 1, 0});
    PictureShot(r, s, pvp, pe, PW, PH, bg, 2, shots, name);
}

// Rounds 14 to 16's picture scenes: still smoke, `count` puffs of `size` and colour `c` spread over `box` around `at` (the
// spread fixed by `seed`).
ParticleSystem* StillSmoke(Scene& s, const Vec3& at, int count, std::uint64_t seed, float size, const Color& c, const Vec3& box) {
    GameObject* go = s.CreateGameObject("Smoke");
    go->transform->localPosition = at;
    auto* ps = go->AddComponent<ParticleSystem>();
    ps->emissionRate = 0.0f; ps->burstCount = count; ps->startLifetime = 100.0f; ps->seed = seed;
    ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
    ps->fadeOverLife = false; ps->startSize = size; ps->startColor = c;
    ps->shape = ParticleSystem::Shape::Box; ps->boxSize = box;
    return ps;
}

// Rounds 13 to 15's hair pictures: a point lamp at `lampAt` and a ball of hair (strands from its top down) at (0, 0.5, 0).
MeshRenderer* HairBall(Scene& s, float lampIntensity, const Vec3& lampAt, int rings, int segments, const Color& c,
                       MeshRenderer::Shader shader) {
    GameObject* lamp = s.CreateGameObject("Lamp");
    Light* ll = lamp->AddComponent<Light>();
    ll->type = Light::Type::Point; ll->range = 6.0f; ll->intensity = lampIntensity;
    lamp->transform->localPosition = lampAt;
    GameObject* g = s.CreateGameObject("Hair");
    auto* m = g->AddComponent<MeshRenderer>();
    m->mesh = Mesh::Sphere(0.5f, rings, segments); m->color = c;
    m->shader = shader; m->roughness = 0.35f; m->anisotropyRotation = 90.0f;
    g->transform->localPosition = Vec3{0, 0.5f, 0};
    return m;
}

// A sun from above at `elevation` degrees with some ambient light.
void R13Sun(Scene& s, float elevation, float yaw, float intensity) {
    GameObject* sun = s.CreateGameObject("Sun");
    Light* sl = sun->AddComponent<Light>();
    sl->intensity = intensity; sl->ambient = 0.3f;
    sun->transform->localRotation = Quat::Euler(elevation, yaw, 0.0f);
    if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-elevation, yaw, 0.0f);
}

// Rounds 15 and 16's water steps: the Water surfaces drawn for the step, the setting put back at its end.
struct WaterOnForStep {
    bool keep = SceneRenderer::WaterSurfaces();
    WaterOnForStep() { SceneRenderer::WaterSurfaces() = true; }
    ~WaterOnForStep() { SceneRenderer::WaterSurfaces() = keep; }
    WaterOnForStep(const WaterOnForStep&) = delete; WaterOnForStep& operator=(const WaterOnForStep&) = delete;
};

// A lit box (a floor, a wall, a tube) of colour `c` at `at`, scaled by `scl`.
MeshRenderer* LitBox(Scene& s, const char* name, const Color& c, const Vec3& at, const Vec3& scl) {
    GameObject* g = s.CreateGameObject(name);
    auto* m = g->AddComponent<MeshRenderer>();
    m->mesh = Mesh::Cube(1.0f); m->color = c;
    g->transform->localPosition = at; g->transform->localScale = scl;
    return m;
}

// Round 13's bounce scene (round 14's and 15's bounced-light parts): a white floor, a wall of colour `wall` along z at
// x = 0 lit from +x by a low sun.
void R13BounceScene(Scene& s, const Color& wall) {
    s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
    GameObject* sun = s.CreateGameObject("Sun");
    Light* sl = sun->AddComponent<Light>();
    sl->intensity = 1.0f; sl->ambient = 0.1f;
    sun->transform->LookAt(Vec3{-1.0f, -0.35f, 0.0f});
    LitBox(s, "Floor", Color(0.9f, 0.9f, 0.9f, 1.0f), Vec3{2.0f, -0.05f, 0.0f}, Vec3{6.0f, 0.1f, 6.0f});
    LitBox(s, "Wall", wall, Vec3{-0.1f, 1.0f, 0.0f}, Vec3{0.2f, 2.0f, 4.0f});
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
}

// (b) A terrain's painted layers per pixel (Terrain::layers, lit.okayshader matLayers).
void Round13Terrain(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: painted terrain layers blended per pixel: sharp up close, the same colours as the bake, height blending");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    ShadowsEnabled() = false;
    // A 16 x 16 checker picture (8 x 8 texel blocks: crisp at any filter) and a picture whose left half has alpha 1, its
    // right half alpha 0 (its colour red throughout: the alpha is its height).
    Image checker(16, 16), halfAlpha(16, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            const bool on = ((x / 8) + (y / 8)) % 2 == 0;
            checker.SetPixel(x, y, on ? Color(0.95f, 0.95f, 0.95f, 1.0f) : Color(0.05f, 0.05f, 0.05f, 1.0f));
            halfAlpha.SetPixel(x, y, Color(0.9f, 0.1f, 0.1f, x < 8 ? 1.0f : 0.0f));
        }
    textures::Register("@r13checker", checker);
    textures::Register("@r13halfalpha", halfAlpha);
    const int W = 200, H = 120;
    // An 8 m terrain, flat; layer 0 the checker (64 repeats: 6.25 cm a block), layer 1 plain blue. `split`: layer 0 on the
    // left half (x < 0), layer 1 on the right; else each at half weight everywhere (`heightBlend`, the half-alpha picture).
    auto terrainShot = [&](bool split, float heightBlend, const Vec3& eye, const Vec3& at, SceneRenderer::Stats* st, bool savePic,
                           std::vector<std::uint8_t>* bakeColour) {
        Scene s{"terrain layers"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 90.0f, 0.0f, 0.6f);
        GameObject* g = s.CreateGameObject("Terrain");
        g->AddComponent<MeshRenderer>();
        auto* t = g->AddComponent<Terrain>();
        t->size = 8.0f; t->Resize(16); t->splatResolution = 64; t->layerHeightBlend = heightBlend;
        TerrainLayer a; a.texture = split ? "@r13checker" : "@r13halfalpha"; a.tiling = split ? 64.0f : 1.0f;
        TerrainLayer b; b.tint = Color(0.2f, 0.3f, 0.9f, 1.0f);
        t->AddLayer(a); t->AddLayer(b);
        const int dim = t->Dim();
        const std::size_t n = (std::size_t)dim * dim;
        for (int z = 0; z < dim; ++z)
            for (int x = 0; x < dim; ++x) {
                const std::size_t i = (std::size_t)z * dim + x;
                const std::uint8_t w1 = split ? (x >= dim / 2 ? 255 : 0) : 128;
                t->splat[n + i] = w1; t->splat[i] = (std::uint8_t)(255 - w1);
            }
        t->MarkSplatDirty();
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        if (bakeColour) {   // the baked ground picture's colour at the terrain's quarter points (x -2 and +2, z 0)
            const Image* bake = t->SplatImage();
            bakeColour->clear();
            for (float u : {0.25f, 0.75f}) {
                const Color c = bake ? bake->GetPixel((int)(u * 64), 32) : Color(0, 0, 0, 0);
                bakeColour->push_back((std::uint8_t)std::lround(c.r * 255)); bakeColour->push_back((std::uint8_t)std::lround(c.g * 255));
                bakeColour->push_back((std::uint8_t)std::lround(c.b * 255));
            }
        }
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 0, -1});
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        (void)savePic;
        return std::make_pair(px, vp);
    };
    // Up close over the checker side (1.2 m above it): per pixel the 6 cm blocks show; the 64-pixel bake (12.5 cm a texel)
    // read each block at the same place, so it is one flat grey.
    const Vec3 eyeC{-2.0f, 1.2f, 0.0f}, atC{-2.0f, 0.0f, 0.0f};
    SceneRenderer::Stats st{};
    fs->Screen().terrainLayers = true;
    auto on = terrainShot(true, 0.0f, eyeC, atC, &st, false, nullptr);
    fs->Screen().terrainLayers = false;
    SceneRenderer::Stats stOff{};
    auto off = terrainShot(true, 0.0f, eyeC, atC, &stOff, false, nullptr);
    const double spreadOn = LumaSpread(on.first, W, H, on.second, atC, 30), spreadOff = LumaSpread(off.first, W, H, off.second, atC, 30);
    std::printf("  up close over the checker layer: luma spread %.1f per pixel, %.1f from the bake (switch off); layer draws %u / %u\n",
                spreadOn, spreadOff, st.terrainLayerDraws, stOff.terrainLayerDraws);
    CHECK(st.terrainLayerDraws >= 1 && stOff.terrainLayerDraws == 0);
    CHECK(spreadOn > 60.0 && spreadOff < 15.0);
    // From further up, the blue side: per pixel and the bake show the same colour (the weights are read right).
    const Vec3 eyeF{0.0f, 9.0f, 0.01f}, atF{0.0f, 0.0f, 0.0f};
    std::vector<std::uint8_t> bake;
    fs->Screen().terrainLayers = true;
    auto farOn = terrainShot(true, 0.0f, eyeF, atF, nullptr, false, &bake);
    fs->Screen().terrainLayers = false;
    auto farOff = terrainShot(true, 0.0f, eyeF, atF, nullptr, false, nullptr);
    const Vec3 blueAt{2.0f, 0.0f, 0.0f}, checkerAt{-2.0f, 0.0f, 0.0f};
    double dBlue = 0.0, dChecker = 0.0;
    for (int ch = 0; ch < 3; ++ch) {
        dBlue = std::max(dBlue, std::fabs(MeanAt(farOn.first, W, H, farOn.second, blueAt, ch, 3) - MeanAt(farOff.first, W, H, farOff.second, blueAt, ch, 3)));
        dChecker = std::max(dChecker, std::fabs(MeanAt(farOn.first, W, H, farOn.second, checkerAt, ch, 6) - MeanAt(farOff.first, W, H, farOff.second, checkerAt, ch, 6)));
    }
    std::printf("  from 9 m up: the blue side per pixel %.0f %.0f %.0f, baked %.0f %.0f %.0f (largest difference %.1f); the checker side's mean differs by %.1f\n",
                MeanAt(farOn.first, W, H, farOn.second, blueAt, 0, 3), MeanAt(farOn.first, W, H, farOn.second, blueAt, 1, 3),
                MeanAt(farOn.first, W, H, farOn.second, blueAt, 2, 3), MeanAt(farOff.first, W, H, farOff.second, blueAt, 0, 3),
                MeanAt(farOff.first, W, H, farOff.second, blueAt, 1, 3), MeanAt(farOff.first, W, H, farOff.second, blueAt, 2, 3), dBlue, dChecker);
    CHECK(dBlue < 4.0);
    // Height blending: both layers at half weight everywhere; the red picture's alpha (its height) is 1 on its left half and
    // 0 on its right; the blue layer's height is its brightness (0.32). With Height Blend 0.5 the red pushes through on the
    // left and drops out on the right; with 0 the two mix evenly (purple), in the bake as per pixel.
    fs->Screen().terrainLayers = true;
    const Vec3 eyeH{0.0f, 9.0f, 0.01f};
    auto hb0 = terrainShot(false, 0.0f, eyeH, atF, nullptr, false, nullptr);
    std::vector<std::uint8_t> bakeHb;
    auto hb5 = terrainShot(false, 0.5f, eyeH, atF, nullptr, false, &bakeHb);
    fs->Screen().terrainLayers = false;
    auto hb5Off = terrainShot(false, 0.5f, eyeH, atF, nullptr, false, nullptr);
    const Vec3 leftAt{-2.0f, 0.0f, 0.0f}, rightAt{2.0f, 0.0f, 0.0f};
    auto rb = [&](const std::pair<std::vector<std::uint8_t>, Mat4>& p, const Vec3& at) {
        return MeanAt(p.first, W, H, p.second, at, 0, 3) - MeanAt(p.first, W, H, p.second, at, 2, 3);   // red minus blue
    };
    std::printf("  height blend (red minus blue): off %.0f left, %.0f right; 0.5 per pixel %.0f left, %.0f right; 0.5 baked %.0f, %.0f"
                " (the bake's texels: %d %d %d and %d %d %d)\n", rb(hb0, leftAt), rb(hb0, rightAt), rb(hb5, leftAt), rb(hb5, rightAt),
                rb(hb5Off, leftAt), rb(hb5Off, rightAt), bakeHb.size() == 6 ? bakeHb[0] : -1, bakeHb.size() == 6 ? bakeHb[1] : -1,
                bakeHb.size() == 6 ? bakeHb[2] : -1, bakeHb.size() == 6 ? bakeHb[3] : -1, bakeHb.size() == 6 ? bakeHb[4] : -1,
                bakeHb.size() == 6 ? bakeHb[5] : -1);
    CHECK(std::fabs(rb(hb0, leftAt) - rb(hb0, rightAt)) < 6.0);
    CHECK(rb(hb5, leftAt) > 60.0 && rb(hb5, rightAt) < -60.0);
    CHECK(rb(hb5Off, leftAt) > 60.0 && rb(hb5Off, rightAt) < -60.0);
    CHECK(std::fabs(rb(hb5, leftAt) - rb(hb5Off, leftAt)) < 12.0 && std::fabs(rb(hb5, rightAt) - rb(hb5Off, rightAt)) < 12.0);

    if (shots) {   // before / after for people to look at: grass, sand and rock painted on a 40 m hill, seen from low down
        const int PW = 640, PH = 400;
        auto hill = [&](bool perPixel, const char* name) {
            fs->Screen().terrainLayers = perPixel;
            Scene s{"terrain layers picture"};
            s.renderSettings.skybox = true; s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            s.renderSettings.skyTop = Color{0.35f, 0.5f, 0.8f, 1.0f}; s.renderSettings.skyHorizon = Color{0.85f, 0.85f, 0.8f, 1.0f};
            R13Sun(s, 35.0f, 150.0f, 1.0f);
            GameObject* g = s.CreateGameObject("Terrain");
            g->AddComponent<MeshRenderer>();
            auto* t = g->AddComponent<Terrain>();
            t->size = 40.0f; t->Resize(96); t->splatResolution = 512; t->layerHeightBlend = 0.6f;
            for (int z = 0; z < t->Dim(); ++z)
                for (int x = 0; x < t->Dim(); ++x) {
                    const float fx = (float)x / (t->Dim() - 1) - 0.5f, fz = (float)z / (t->Dim() - 1) - 0.5f;
                    t->SetHeight(x, z, 3.0f * std::exp(-(fx * fx + fz * fz) * 12.0f) + 0.15f * std::sin(fx * 40.0f) * std::cos(fz * 33.0f));
                }
            TerrainLayer grass; grass.texture = "assets/textures/grass.png"; grass.tiling = 20.0f;
            TerrainLayer sand; sand.texture = "assets/textures/dirt.png"; sand.tiling = 24.0f; sand.tint = Color(1.0f, 0.9f, 0.7f, 1.0f);
            TerrainLayer rock; rock.texture = "assets/textures/stone.png"; rock.tiling = 16.0f;
            t->AddLayer(grass); t->AddLayer(sand); t->AddLayer(rock);
            t->PaintLayerAt(1, 4.0f, 10.0f, 5.0f, 1.0f, 0.3f);
            t->PaintLayerAt(2, -2.5f, 13.0f, 3.5f, 1.0f, 0.2f);
            t->PaintLayerAt(1, -7.0f, 6.0f, 5.0f, 0.6f, 0.3f);
            t->MarkSplatDirty();
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0.0f, 2.2f, 19.0f};
            const Mat4 vp = Mat4::Perspective(55.0f, (float)PW / PH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0.0f, 0.3f, 9.0f}, Vec3{0, 1, 0});
            const float sky[4] = {0.45f, 0.6f, 0.8f, 1.0f};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, PW, PH, sky), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
        };
        ShadowsEnabled() = true;
        hill(false, "okr_r13_terrain_before.png");
        hill(true, "okr_r13_terrain_after.png");
    }
    textures::Unregister("@r13checker");
    textures::Unregister("@r13halfalpha");
}


// The 10 % to 90 % width (pixels) of the step in channel `ch` along row `y` between columns x0 and x1 (a bright left, a
// dark right): where the row crosses 90 % and 10 % of the way from the right plateau to the left one.
double StepWidth(const std::vector<std::uint8_t>& px, int W, int y, int x0, int x1, int ch) {
    auto at = [&](int x) { return (double)px[((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4 + (std::size_t)ch]; };
    double hi = 0.0, lo = 0.0;
    for (int k = 0; k < 4; ++k) { hi += at(x0 + k) / 4.0; lo += at(x1 - k) / 4.0; }
    if (hi - lo < 4.0) return 0.0;
    auto cross = [&](double level) {   // the first column (with a linear step between columns) where the row falls under it
        for (int x = x0; x < x1; ++x) {
            const double a = at(x), b = at(x + 1);
            if (a >= level && b < level) return x + (a - level) / std::max(a - b, 1e-9);
        }
        return (double)x1;
    };
    return cross(lo + 0.1 * (hi - lo)) - cross(lo + 0.9 * (hi - lo));
}

// (c) Light spread under the surface (sss.okayshader; MeshRenderer::subsurfaceRadius).
void Round13Subsurface(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: light spread under the surface: a skin panel's light edge widens by its Light Spread per colour (red most), energy kept");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    ShadowsEnabled() = false;
    Image half(256, 4);   // white on the left half, black on the right (4.7 mm a texel on the panel)
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 256; ++x) half.SetPixel(x, y, x < 128 ? Color(1, 1, 1, 1) : Color(0, 0, 0, 1));
    textures::Register("@r13half", half);
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 0.0f, 1.5f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    // A 1.2 x 0.8 m skin panel facing the camera, lit by the ambient light only (flat: no wrap or shading edge).
    auto skinPanel = [](Scene& s, float subsurface, float radius) {
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 0.0f, 0.0f, 0.0f);
        GameObject* g = s.CreateGameObject("Panel");
        auto* m = g->AddComponent<MeshRenderer>();
        m->mesh = Mesh::Cube(1.0f);
        g->transform->localScale = Vec3{1.2f, 0.8f, 0.02f};
        m->subsurface = subsurface; m->subsurfaceRadius = radius; m->subsurfaceColor = Color(1.0f, 0.35f, 0.25f, 1.0f);
        return m;
    };
    auto shot = [&](float subsurface, float radius, SceneRenderer::Stats* st) {
        Scene s{"subsurface"};
        skinPanel(s, subsurface, radius)->texture = "@r13half";
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    const float focal = 0.5f * (float)H / std::tan(25.0f * 3.14159265f / 180.0f);   // pixels a metre at 1 m
    const float radius = 0.05f;
    SceneRenderer::Stats st{};
    fs->Screen().subsurfaceBlur = true;
    const std::vector<std::uint8_t> on = shot(1.0f, radius, &st);
    const std::vector<std::uint8_t> plainOn = shot(0.0f, radius, nullptr);   // no Subsurface: nothing to spread
    fs->Screen().subsurfaceBlur = false;
    SceneRenderer::Stats stOff{};
    const std::vector<std::uint8_t> off = shot(1.0f, radius, &stOff);
    const std::vector<std::uint8_t> plainOff = shot(0.0f, radius, nullptr);
    fs->Screen().subsurfaceBlur = true;
    const int y = H / 2, x0 = W / 2 - 30, x1 = W / 2 + 30;
    const char* names[3] = {"red", "green", "blue"};
    const float colour[3] = {1.0f, 0.35f, 0.25f};
    for (int ch = 0; ch < 3; ++ch) {
        const double wOn = StepWidth(on, W, y, x0, x1, ch), wOff = StepWidth(off, W, y, x0, x1, ch);
        const double sigma = radius * colour[ch] * focal / 1.5;   // pixels
        const double want = std::sqrt(2.563 * sigma * 2.563 * sigma + wOff * wOff);
        double sumOn = 0.0, sumOff = 0.0;
        for (int x = x0; x <= x1; ++x) {
            sumOn += on[((std::size_t)y * W + (std::size_t)x) * 4 + (std::size_t)ch];
            sumOff += off[((std::size_t)y * W + (std::size_t)x) * 4 + (std::size_t)ch];
        }
        std::printf("  %s: the edge 10-90 %% %.2f px spread (want %.2f: sigma %.2f px), %.2f px without; the row's light %.0f / %.0f\n",
                    names[ch], wOn, want, sigma, wOff, sumOn, sumOff);
        CHECK(std::fabs(wOn - want) < 0.25 * want + 0.6);
        CHECK(std::fabs(sumOn - sumOff) < 0.03 * sumOff + 30.0);
    }
    // The highlights stay sharp: a small lamp 0.4 m in front of a glossy white skin panel; its highlight's peak (the
    // brightest pixel) with the spread on and off.
    auto glossy = [&](bool blur, float intensity) {
        fs->Screen().subsurfaceBlur = blur;
        Scene s{"subsurface highlight"};
        MeshRenderer* m = skinPanel(s, 1.0f, radius);
        m->color = Color(0.6f, 0.6f, 0.6f, 1.0f); m->roughness = 0.12f; m->specular = 1.0f;
        GameObject* lg = s.CreateGameObject("Lamp");
        Light* l = lg->AddComponent<Light>();
        l->type = Light::Type::Point; l->range = 3.0f; l->intensity = intensity;
        lg->transform->localPosition = Vec3{0.0f, 0.0f, 0.4f};
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        int peak = 0;
        for (std::size_t i = 0; i + 3 < px.size(); i += 4) peak = std::max(peak, (int)px[i]);   // red: spread the most
        return peak;
    };
    float lampI = 0.8f;   // the brightest lamp whose highlight is not clipped at white
    int peakOff = glossy(false, lampI);
    while (peakOff > 235 && lampI > 0.01f) { lampI *= 0.5f; peakOff = glossy(false, lampI); }
    const int peakOn = glossy(true, lampI);
    fs->Screen().subsurfaceBlur = true;
    std::printf("  a glossy skin panel's highlight (red, lamp %.3f): %d with the spread, %d without\n", lampI, peakOn, peakOff);
    CHECK(peakOff > 100 && peakOff < 250 && std::abs(peakOn - peakOff) <= 0.04 * peakOff + 2);
    int changedPlain = 0;
    int worstPlain = 0;   // (the panel's picture may still be streaming in finer levels between the shots in a long run)
    for (std::size_t i = 0; i < plainOn.size(); ++i) {
        const int d = std::abs((int)plainOn[i] - (int)plainOff[i]);
        changedPlain += d > 2 ? 1 : 0;
        worstPlain = std::max(worstPlain, d);
    }
    std::printf("  subsurface blur drawn: %d (switch off: %d); a panel without Subsurface: %d bytes differ by more than 2 with the"
                " switch on (largest %d)\n", st.subsurfaceBlur ? 1 : 0, stOff.subsurfaceBlur ? 1 : 0, changedPlain, worstPlain);
    CHECK(st.subsurfaceBlur && !stOff.subsurfaceBlur);
    CHECK(changedPlain == 0);
    if (shots) {   // before / after for people to look at: a skin-coloured head-sized ball and a wax candle in low light
        auto picture = [&](bool blur, const char* name) {
            fs->Screen().subsurfaceBlur = blur;
            Scene s{"skin picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            R13Sun(s, 20.0f, 70.0f, 1.2f);
            ShadowsEnabled() = true;
            auto put = [&](const Mesh& mesh, const Vec3& at, const Vec3& scl, const Color& c, float sss, float rad) {
                GameObject* g = s.CreateGameObject("Thing");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = mesh; m->color = c; m->roughness = 0.45f; m->specular = 0.5f;
                m->subsurface = sss; m->subsurfaceRadius = rad;
                g->transform->localPosition = at; g->transform->localScale = scl;
                return m;
            };
            put(Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{3, 0.2f, 3}, Color(0.4f, 0.4f, 0.42f, 1), 0.0f, 0.0f);
            put(Mesh::Sphere(0.5f, 48, 64), Vec3{-0.35f, 0.25f, 0}, Vec3{0.5f, 0.5f, 0.5f}, Color(0.85f, 0.62f, 0.5f, 1), 1.0f, 0.02f);
            MeshRenderer* candle = put(Mesh::Cylinder(0.5f, 1.0f, 40), Vec3{0.35f, 0.2f, 0.05f}, Vec3{0.18f, 0.4f, 0.18f},
                                       Color(0.95f, 0.9f, 0.75f, 1), 1.0f, 0.03f);
            candle->subsurfaceColor = Color(1.0f, 0.7f, 0.4f, 1.0f);
            put(Mesh::Cube(1.0f), Vec3{-0.05f, 0.35f, 0.45f}, Vec3{0.04f, 0.7f, 0.04f}, Color(0.2f, 0.2f, 0.2f, 1), 0.0f, 0.0f);   // a rod's shadow across both
            const float bg[4] = {0.05f, 0.05f, 0.06f, 1};
            StartAndShoot(r, s, 0.0f, Vec3{0.0f, 0.45f, 1.5f}, Vec3{0, 0.22f, 0}, 40.0f, 50.0f, bg, shots, name);
        };
        picture(false, "okr_r13_skin_before.png");
        picture(true, "okr_r13_skin_after.png");
    }
    textures::Unregister("@r13half");
}

// (d) Light bounced on the screen (ssgi.okayshader).
void Round13ScreenGi(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: light bounced on the screen: a sunlit red wall tints the white floor beside it, less further away");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
    const int W = 200, H = 120;
    const Vec3 eye{2.5f, 1.6f, 3.5f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 60.0f) * Mat4::LookAt(eye, Vec3{0.6f, 0.2f, 0.0f}, Vec3{0, 1, 0});
    // A white floor; a red wall standing on it along z at x = 0, its side toward +x lit by a low sun from +x.
    auto shot = [&](bool gi, SceneRenderer::Stats* st) {
        fs->Screen().screenGi.on = gi;
        Scene s{"bounce"};
        R13BounceScene(s, Color(0.9f, 0.1f, 0.1f, 1.0f));
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    SceneRenderer::Stats st{}, stOff{};
    const std::vector<std::uint8_t> on = shot(true, &st), off = shot(false, &stOff);
    const Vec3 nearPt{0.25f, 0.0f, 0.6f}, farPt{3.5f, 0.0f, 0.6f};   // (not "near"/"far": Windows headers define those)
    auto redness = [&](const std::vector<std::uint8_t>& px, const Vec3& p) {
        return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 1, 2);   // red minus green
    };
    std::printf("  the floor 0.25 m from the wall: red minus green %.1f with the bounce, %.1f without; 3.5 m away %.1f / %.1f;"
                " drawn %d / %d\n", redness(on, nearPt), redness(off, nearPt), redness(on, farPt), redness(off, farPt),
                st.screenGi ? 1 : 0, stOff.screenGi ? 1 : 0);
    CHECK(st.screenGi && !stOff.screenGi);
    CHECK(redness(on, nearPt) > redness(off, nearPt) + 8.0);
    CHECK(redness(on, nearPt) - redness(off, nearPt) > 2.0 * (redness(on, farPt) - redness(off, farPt)));
    CHECK(std::fabs(redness(off, nearPt)) < 3.0);
    // The wall itself is not lit by its own light (no self-hit): its sunlit face's red changes little.
    const Vec3 wallP{0.0f, 1.0f, 0.6f};
    const double wOn = MeanAt(on, W, H, vp, wallP, 0, 2), wOff = MeanAt(off, W, H, vp, wallP, 0, 2);
    std::printf("  the wall's sunlit face (red): %.1f with the bounce, %.1f without\n", wOn, wOff);
    CHECK(wOn - wOff < 0.1 * wOff + 6.0);
    if (shots) {
        const int PW = 640, PH = 400;
        auto picture = [&](bool gi, const char* name) {
            fs->Screen().screenGi.on = gi;
            Scene s{"bounce picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.6f; sl->ambient = 0.08f;
            sun->transform->LookAt(Vec3{-0.6f, -0.5f, -0.4f});
            ShadowsEnabled() = true;
            auto put = [&](const Vec3& at, const Vec3& scl, const Color& c) {
                GameObject* g = s.CreateGameObject("Box");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c;
                g->transform->localPosition = at; g->transform->localScale = scl;
            };
            put(Vec3{0, -0.05f, 0}, Vec3{6, 0.1f, 6}, Color(0.85f, 0.85f, 0.85f, 1));          // floor
            put(Vec3{-1.5f, 1.0f, 0}, Vec3{0.1f, 2.0f, 4.0f}, Color(0.9f, 0.12f, 0.1f, 1));   // red wall
            put(Vec3{0, 1.0f, -1.5f}, Vec3{3.0f, 2.0f, 0.1f}, Color(0.1f, 0.7f, 0.2f, 1));    // green wall
            put(Vec3{-0.4f, 0.4f, -0.5f}, Vec3{0.8f, 0.8f, 0.8f}, Color(0.9f, 0.9f, 0.9f, 1)); // white box
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 pe{2.2f, 1.6f, 2.8f};
            const Mat4 pvp = Mat4::Perspective(55.0f, (float)PW / PH, 0.05f, 60.0f) * Mat4::LookAt(pe, Vec3{-0.6f, 0.5f, -0.6f}, Vec3{0, 1, 0});
            const float bg[4] = {0.02f, 0.02f, 0.03f, 1};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
            std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
        };
        picture(false, "okr_r13_bounce_before.png");
        picture(true, "okr_r13_bounce_after.png");
    }
}

// (e) See-through surfaces in any order (oit.okayshader).
void Round13Blended(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: see-through surfaces in any order: two crossing half see-through panes, each nearer on its own side; one pane as before");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    ShadowsEnabled() = false;
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 0.0f, 3.0f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    // A grey wall behind; a red and a blue pane (alpha 0.5) crossing in an X seen from above: the red nearer on the left,
    // the blue on the right. `one`: the red pane alone, flat.
    auto shot = [&](bool oit, bool one, SceneRenderer::Stats* st) {
        fs->Screen().blendedTransparency = oit;
        Scene s{"crossing panes"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 0.0f, 0.0f, 0.0f);
        auto pane = [&](const char* n, const Color& c, float yaw, const Vec3& at, const Vec3& scl) {
            GameObject* g = s.CreateGameObject(n);
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f); m->color = c; m->unlit = true;
            g->transform->localPosition = at; g->transform->localScale = scl;
            g->transform->localRotation = Quat::Euler(0.0f, yaw, 0.0f);
        };
        pane("Wall", Color(0.5f, 0.5f, 0.5f, 1.0f), 0.0f, Vec3{0, 0, -1.5f}, Vec3{6, 4, 0.1f});
        pane("Red", Color(1.0f, 0.0f, 0.0f, 0.5f), one ? 0.0f : 25.0f, Vec3{0, 0, 0}, Vec3{2.0f, 1.0f, 0.01f});
        if (!one) pane("Blue", Color(0.0f, 0.0f, 1.0f, 0.5f), -25.0f, Vec3{0, 0, 0}, Vec3{2.0f, 1.0f, 0.01f});
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    const Vec3 left{-0.6f, 0.0f, 0.0f}, right{0.6f, 0.0f, 0.0f};
    auto rb = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 2, 2); };
    // Which pane is nearer on the left: the one whose yaw brings its left end toward the camera.
    SceneRenderer::Stats st{}, stOff{};
    const std::vector<std::uint8_t> on = shot(true, false, &st), off = shot(false, false, &stOff);
    std::printf("  red minus blue: in any order %.0f left, %.0f right; sorted %.0f left, %.0f right; mixed in any order %u (sorted %u)\n",
                rb(on, left), rb(on, right), rb(off, left), rb(off, right), st.oitItems, stOff.oitItems);
    CHECK(st.oitItems == 2 && stOff.oitItems == 0);
    // In any order each side shows its nearer pane more; sorted, one pane is over the other on both sides.
    CHECK(rb(on, left) * rb(on, right) < 0.0 && std::fabs(rb(on, left)) > 20.0 && std::fabs(rb(on, right)) > 20.0);
    CHECK(rb(off, left) * rb(off, right) > 0.0);
    const std::vector<std::uint8_t> oneOn = shot(true, true, nullptr), oneOff = shot(false, true, nullptr);
    double worst = 0.0;
    for (int ch = 0; ch < 3; ++ch) worst = std::max(worst, std::fabs(MeanAt(oneOn, W, H, vp, Vec3{0, 0, 0}, ch, 3) - MeanAt(oneOff, W, H, vp, Vec3{0, 0, 0}, ch, 3)));
    std::printf("  one pane alone: the largest channel difference between the two ways %.1f\n", worst);
    CHECK(worst < 3.0);
    if (shots) {
        const int PW = 640, PH = 400;
        auto picture = [&](bool oit, const char* name) {
            fs->Screen().blendedTransparency = oit;
            Scene s{"glass picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            R13Sun(s, 40.0f, 30.0f, 1.0f);
            auto box = [&](const Color& c, const Vec3& at, const Vec3& scl, float yaw) {
                GameObject* g = s.CreateGameObject("Box");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c;
                g->transform->localPosition = at; g->transform->localScale = scl;
                g->transform->localRotation = Quat::Euler(0.0f, yaw, 0.0f);
            };
            box(Color(0.6f, 0.6f, 0.6f, 1.0f), Vec3{0, -0.05f, 0}, Vec3{6, 0.1f, 6}, 0.0f);
            const Color cols[4] = {Color(1, 0.2f, 0.2f, 0.45f), Color(0.2f, 0.4f, 1, 0.45f), Color(0.2f, 1, 0.3f, 0.45f), Color(1, 0.9f, 0.2f, 0.45f)};
            for (int k = 0; k < 4; ++k) box(cols[k], Vec3{0, 0.6f, 0}, Vec3{2.0f, 1.2f, 0.02f}, 45.0f * k);   // four panes crossing
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 pe{1.2f, 1.6f, 2.6f};
            const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(pe, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.1f, 0.1f, 0.12f, 1};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
            std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
        };
        picture(false, "okr_r13_glass_before.png");
        picture(true, "okr_r13_glass_after.png");
    }
}

// (f) The Hair shading model (MeshRenderer::Shader::Hair).
void Round13Hair(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: hair: a flat patch of strands shows its highlight as a streak across the strands; turning the strands turns it");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    ShadowsEnabled() = false;
    const int W = 160, H = 160;
    const Vec3 eye{0.0f, 2.0f, 0.001f};
    const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
    // A 3 x 3 m flat patch under a small lamp beside the camera; its highlight's bright pixels' extent along x and z.
    auto shot = [&](MeshRenderer::Shader shader, float rotation, SceneRenderer::Stats* st) {
        Scene s{"hair patch"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 0.0f, 0.0f, 0.0f);
        GameObject* g = s.CreateGameObject("Patch");
        auto* m = g->AddComponent<MeshRenderer>();
        m->mesh = Mesh::Cube(1.0f); m->color = Color(0.35f, 0.2f, 0.1f, 1.0f);
        m->shader = shader; m->roughness = 0.3f; m->specular = 1.0f; m->anisotropyRotation = rotation;
        g->transform->localPosition = Vec3{0, -0.05f, 0}; g->transform->localScale = Vec3{3.0f, 0.1f, 3.0f};
        GameObject* lg = s.CreateGameObject("Lamp");
        Light* l = lg->AddComponent<Light>();
        l->type = Light::Type::Point; l->range = 6.0f; l->intensity = 0.6f;
        lg->transform->localPosition = Vec3{0.0f, 2.0f, 0.0f};
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    // The spread (standard deviation, pixels) of the brightest pixels' columns and rows (weighted by how far above the
    // patch's mean they are).
    auto extent = [&](const std::vector<std::uint8_t>& px, double& sx, double& sy) {
        double mean = 0.0;
        for (int i = 0; i < W * H; ++i) mean += px[(std::size_t)i * 4 + 1];
        mean /= W * H;
        double sw = 0, mx = 0, my = 0, mxx = 0, myy = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const double v = std::max(0.0, (double)px[((std::size_t)y * W + x) * 4 + 1] - mean - 20.0);
                sw += v; mx += v * x; my += v * y; mxx += v * x * x; myy += v * y * y;
            }
        if (sw <= 0.0) { sx = sy = 0.0; return; }
        mx /= sw; my /= sw;
        sx = std::sqrt(std::max(0.0, mxx / sw - mx * mx)); sy = std::sqrt(std::max(0.0, myy / sw - my * my));
    };
    SceneRenderer::Stats st{};
    double hx, hy, rx, ry, gx, gy;
    extent(shot(MeshRenderer::Shader::Hair, 0.0f, &st), hx, hy);
    extent(shot(MeshRenderer::Shader::Hair, 90.0f, nullptr), rx, ry);
    extent(shot(MeshRenderer::Shader::Standard, 0.0f, nullptr), gx, gy);
    std::printf("  the highlight's spread (x, y pixels): hair, strands along x %.1f, %.1f; strands turned 90 degrees %.1f, %.1f;"
                " Standard %.1f, %.1f; hair draws %u\n", hx, hy, rx, ry, gx, gy, st.hairDraws);
    CHECK(st.hairDraws >= 1);
    CHECK(hy > 2.0 * hx && rx > 2.0 * ry);           // a streak across the strands, turning with them
    CHECK(gx < 1.5 * gy && gy < 1.5 * gx);           // the Standard model's highlight is round
    if (shots) {
        const int PW = 640, PH = 400;
        auto picture = [&](MeshRenderer::Shader shader, const char* name) {
            Scene s{"hair picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            R13Sun(s, 30.0f, 200.0f, 1.3f);
            // A lamp up and to the right of the camera; a head of hair: a ball whose strands run from its top down (its
            // texture's v around a sphere), dark brown.
            HairBall(s, 1.0f, Vec3{0.7f, 1.4f, 1.4f}, 48, 64, Color(0.32f, 0.18f, 0.08f, 1.0f), shader)->specular = 1.0f;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 pe{0.0f, 0.8f, 1.8f};
            const Mat4 pvp = Mat4::Perspective(40.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(pe, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.12f, 0.12f, 0.14f, 1};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
        };
        picture(MeshRenderer::Shader::Standard, "okr_r13_hair_before.png");
        picture(MeshRenderer::Shader::Hair, "okr_r13_hair_after.png");
    }
}

// (g) The clouds' drift in the motion picture (clouds.okayshader MODE 5).
void Round13CloudMotion(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: the clouds' drift in the motion picture: with the camera still, motion blur smears drifting clouds");
    (void)shots;
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;   // (last frame's AO is read: pictures of one part would depend on the frames before)
    SkyPassEnabled() = true;
    fs->Screen().sky = SkySettings();
    fs->Screen().sky.atmosphere = true;
    fs->Screen().sky.clouds = true;
    fs->Screen().camera.motionBlur = true;
    const int W = 160, H = 96;
    const Vec3 eye{0.0f, 1.0f, 0.0f};
    const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 1000.0f) * Mat4::LookAt(eye, eye + Vec3{0.0f, 0.8f, -1.0f}, Vec3{0, 1, 0});
    // The same three frames each time (the sky's clock pinned at 0, 1, 2 s: the clouds drift about 0.2 km a frame), the
    // last one kept; with and without motion blur.
    auto run = [&](bool cloudMotion, bool blur, SceneRenderer::Stats* st) {
        fs->Screen().cloudMotion = cloudMotion;
        Scene s{"drifting clouds"};
        auto& rs = s.renderSettings;
        rs.skybox = true; rs.skyMode = Scene::RenderSettings::SkyProcedural; rs.tonemap = true;
        rs.cloudCover = 0.55f; rs.cloudDensity = 0.8f; rs.cloudSpeed = 4.0f;
        rs.post.motionBlur = blur; rs.post.motionBlurShutter = 1.0f;
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>()->intensity = 0.8f;
        sun->transform->localRotation = Quat::Euler(50.0f, 40.0f, 0.0f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px;
        for (int f = 0; f < 3; ++f) {
            fs->Screen().sky.clockSeconds = (double)f;
            px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);
        }
        if (st) *st = fs->LastStats();
        return px;
    };
    // Motion blur with the clouds' own motion against motion blur with the sky's only (the camera still: none), and the
    // latter twice (what differs from run to run anyway: the clouds' temporal history).
    SceneRenderer::Stats st{}, stOff{};
    const std::vector<std::uint8_t> blurOn = run(true, true, &st), blurOff = run(false, true, &stOff), blurOff2 = run(false, true, nullptr);
    const double moved = MeanAbs(blurOn, blurOff, nullptr), noise = MeanAbs(blurOff2, blurOff, nullptr);
    std::printf("  motion blur, the camera still: the clouds' motion changes the picture by %.2f (run to run %.2f); "
                "cloud motion drawn %d / %d\n", moved, noise, st.cloudMotion ? 1 : 0, stOff.cloudMotion ? 1 : 0);
    CHECK(st.cloudMotion && !stOff.cloudMotion);
    CHECK(moved > 3.0 * noise + 0.3);
}

// Round 12's gap: a GPU-skinned cut-out mesh through the skinned programs' CUTOUT variants.
void Round13SkinnedCutout(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 13: a GPU-skinned cut-out sheet is cut in the motion and distance passes too (their SKINNED CUTOUT variants)");
    (void)shots;
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    fs->Screen().antiAliasing = AntiAliasing::Temporal;   // the motion pass draws every opaque mesh
    const bool gpuWas = SkinnedMesh::GpuSkinning();
    SkinnedMesh::GpuSkinning() = true;
    Image half(16, 4);   // solid on the left, see-through on the right
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 16; ++x) half.SetPixel(x, y, Color(1, 0, 0, x < 8 ? 1.0f : 0.0f));
    textures::Register("@r13cut", half);
    auto drawsWith = [&](float cutoff) {
        Scene s{"skinned sheet"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        GameObject* go = s.CreateGameObject("Sheet");
        auto* mr = go->AddComponent<MeshRenderer>();
        mr->texture = "@r13cut"; mr->alphaCutoff = cutoff;
        auto* sm = go->AddComponent<SkinnedMesh>();
        const Mesh unit = Mesh::Cube(1.0f);
        for (std::size_t v = 0; v < unit.vertices.size(); ++v) {
            sm->bind.vertices.push_back(Vec3{unit.vertices[v].x * 2.0f, unit.vertices[v].y * 1.0f, unit.vertices[v].z * 0.02f});
            if (v < unit.normals.size()) sm->bind.normals.push_back(unit.normals[v]);
            if (v < unit.uvs.size()) sm->bind.uvs.push_back(unit.uvs[v]);
            sm->jointIdx.push_back({0, 0, 0, 0});
            sm->jointWt.push_back({1.0f, 0.0f, 0.0f, 0.0f});
        }
        sm->bind.triangles = unit.triangles;
        GameObject* j0 = s.CreateGameObject("Root");
        sm->joints = {j0->transform};
        sm->inverseBind = {Mat4::Identity()};
        mr->mesh = sm->bind;
        R13Sun(s, 60.0f, 0.0f, 0.5f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        CHECK(sm->UsesGpuSkinning());
        const Vec3 eye{0.0f, 0.0f, 3.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.5f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const float black[4] = {0, 0, 0, 1};
        for (int k = 0; k < 3; ++k) r.RenderScene(s, vp, eye, 120, 80, black);
        return fs->LastStats().cutoutPassDraws;
    };
    const std::uint32_t cut = drawsWith(0.5f), whole = drawsWith(0.0f);
    std::printf("  draws through the CUTOUT variants: %u with the cut-out level, %u without\n", cut, whole);
    CHECK(cut >= 1 && whole == 0);
    textures::Unregister("@r13cut");
    SkinnedMesh::GpuSkinning() = gpuWas;
}

void Round13(OkayRenderer& r, const char* shots) {
    Round13Terrain(r, shots);
    Round13Subsurface(r, shots);
    Round13ScreenGi(r, shots);
    Round13Blended(r, shots);
    Round13Hair(r, shots);
    Round13CloudMotion(r, shots);
    Round13SkinnedCutout(r, shots);
}


// ---- Round 14 (docs/rendering/okay_renderer.md "Round 14"). As round 13's: each part sets what it needs and puts it
// back; with OKAY_TEST_ROUND14_ONLY set main runs only these, right after starting the renderer. ----

// The light and shadow settings round 14's shadow parts share (round 11's: one sample, hard shadow edges).
void R14ShadowFrame(SceneRenderer* fs) {
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().softShadows = false; fs->Screen().ao = false;
    fs->Screen().seeThroughShadows = true;
    SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
}

// (a) A see-through surface takes the tint of the see-through casters in front of it (round 11's gap).
void Round14SeeThroughReceiver(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 14: a see-through surface takes the tint of see-through casters in front of it, not its own (sun, spot, point)");
    R11Keep keep(fs);
    R14ShadowFrame(fs);
    const int W = 200, H = 120;
    // A white half see-through sheet B (a plane) 1 m up, lit from straight above; a red half see-through sheet A 2.5 m up
    // over its left half only (x -2..0). The camera looks down on B from the right, past A. No floor: B alone on black.
    const Vec3 eye{3.5f, 4.0f, 3.0f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{-0.5f, 1.0f, 0}, Vec3{0, 1, 0});
    const Vec3 underA{-1.0f, 1.0f, 0.0f}, open{1.6f, 1.0f, 0.0f};   // (`open`: no ray from the lamps to it crosses A)
    // over: 0 no A, 1 a half red A, 2 an opaque A; lamp: 0 the sun, 1 a spot light, 2 a point light 4 m up.
    auto shot = [&](int over, int lamp, SceneRenderer::Stats* st) {
        Scene s{"two sheets"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        GameObject* b = s.CreateGameObject("B");
        auto* bm = b->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Plane(4.0f); bm->color = Color(1.0f, 1.0f, 1.0f, 0.5f);
        b->transform->localPosition = Vec3{0, 1.0f, 0};
        if (over > 0) {
            GameObject* a = s.CreateGameObject("A");
            auto* am = a->AddComponent<MeshRenderer>();
            am->mesh = Mesh::Plane(2.0f); am->color = over == 1 ? Color(1.0f, 0.0f, 0.0f, 0.5f) : Color(1.0f, 1.0f, 1.0f, 1.0f);
            a->transform->localPosition = Vec3{-1.0f, 2.5f, 0};
        }
        const float lampI[2] = {0.9f, 0.9f};   // (B stays under white: the shares are linear)
        ShadowTestLights(s, lamp, 0.5f, lampI, 100.0f, Vec3{-1.0f, 4.0f, 0});
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);
        if (st) *st = fs->LastStats();
        return px;
    };
    static const char* const kLamp[3] = {"the sun", "a spot light", "a point light"};
    for (int lamp = 0; lamp < 3; ++lamp) {
        SceneRenderer::Stats st{};
        const std::vector<std::uint8_t> none = shot(0, lamp, nullptr), red = shot(1, lamp, &st), dark = shot(2, lamp, nullptr);
        double share[3];
        for (int ch = 0; ch < 3; ++ch) {
            const double d = MeanAt(dark, W, H, vp, underA, ch, 2), o = MeanAt(none, W, H, vp, underA, ch, 2);
            share[ch] = (MeanAt(red, W, H, vp, underA, ch, 2) - d) / std::max(o - d, 1.0);
        }
        const double bOpenWith = MeanAt(red, W, H, vp, open, 3, 2), bOpenWithout = MeanAt(none, W, H, vp, open, 3, 2);
        std::printf("  %s: sheet B under A lit %.1f, under an opaque A %.1f; under the red A it keeps (r g b) %.2f %.2f %.2f"
                    " (the rule 0.50 0.25 0.25); B beside A %.1f with A, %.1f without; tint casters %u\n", kLamp[lamp],
                    MeanAt(none, W, H, vp, underA, 3, 2), MeanAt(dark, W, H, vp, underA, 3, 2), share[0], share[1], share[2],
                    bOpenWith, bOpenWithout, st.tintCasters);
        CHECK(MeanAt(none, W, H, vp, underA, 1, 2) > MeanAt(dark, W, H, vp, underA, 1, 2) + 25.0);   // (a shadow to measure against)
        CHECK(MeanAt(none, W, H, vp, underA, 3, 2) < 115.0);   // (B under white, half covering: its light is not clipped)
        CHECK(st.tintCasters == 2);
        CHECK(std::fabs(share[0] - 0.5) < 0.08 && std::fabs(share[1] - 0.25) < 0.08 && std::fabs(share[2] - 0.25) < 0.08);
        CHECK(std::fabs(bOpenWith - bOpenWithout) < 2.0);   // B does not tint itself where nothing is in front of it
    }
    if (shots) {   // a red and a blue pane over a white one over a floor, the sun low: the white pane shows their shadows
        const int PW = 640, PH = 400;
        auto picture = [&](bool on, const char* name) {
            Scene s{"stacked panes"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            AddLightFloor(s, 12.0f);
            R13Sun(s, 60.0f, 30.0f, 1.2f);
            auto pane = [&](const Color& c, const Vec3& at, float size) {
                GameObject* g = s.CreateGameObject("Pane");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Plane(size); m->color = c;
                g->transform->localPosition = at;
            };
            pane(Color(0.95f, 0.95f, 0.95f, 0.45f), Vec3{0, 1.0f, 0}, 3.0f);
            pane(Color(1.0f, 0.15f, 0.1f, 0.5f), Vec3{-0.6f, 2.0f, -0.3f}, 1.2f);
            pane(Color(0.1f, 0.3f, 1.0f, 0.5f), Vec3{0.7f, 2.4f, 0.4f}, 1.0f);
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            fs->Screen().seeThroughShadows = true;
            const Vec3 pe{3.2f, 4.2f, 4.0f};
            const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.1f, 100.0f) * Mat4::LookAt(pe, Vec3{0, 0.8f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.1f, 0.1f, 0.12f, 1};
            (void)on;
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
            std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
        };
        picture(true, std::getenv("OKAY_R14_BEFORE") ? "okr_r14_receiver_before.png" : "okr_r14_receiver_after.png");
    }
}

// (b) Particles and glass with transmission in see-through in any order (round 13's weighted sums).
void Round14BlendedMore(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 14: see-through in any order takes the particles and glass: a puff behind a pane shows less than one in front; glass and a pane crossing");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    fs->Screen().softParticles = false; fs->Screen().particleLighting = false;
    ShadowsEnabled() = false;
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 0.0f, 3.0f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    auto unlitBox = [](Scene& s, const char* n, const Color& c, float yaw, const Vec3& at, const Vec3& scl) {
        GameObject* g = s.CreateGameObject(n);
        auto* m = g->AddComponent<MeshRenderer>();
        m->mesh = Mesh::Cube(1.0f); m->color = c; m->unlit = true;
        g->transform->localPosition = at; g->transform->localScale = scl;
        g->transform->localRotation = Quat::Euler(0.0f, yaw, 0.0f);
        return m;
    };
    // A blue pane (alpha 0.5) over a dark wall; a white puff (alpha 0.6) 0.8 m in front of the pane or 0.8 m behind it.
    auto puff = [&](bool oit, float z, SceneRenderer::Stats* st) {
        fs->Screen().blendedTransparency = oit;
        Scene s{"puff and pane"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 0.0f, 0.0f, 0.0f);
        unlitBox(s, "Wall", Color(0.1f, 0.1f, 0.1f, 1.0f), 0.0f, Vec3{0, 0, -2.0f}, Vec3{8, 6, 0.1f});
        unlitBox(s, "Blue", Color(0.0f, 0.0f, 1.0f, 0.5f), 0.0f, Vec3{0, 0, 0}, Vec3{2.0f, 1.5f, 0.01f});
        GameObject* go = s.CreateGameObject("Puff");
        go->transform->localPosition = Vec3{0, 0, z};
        auto* ps = go->AddComponent<ParticleSystem>();
        ps->emissionRate = 0.0f; ps->burstCount = 1; ps->startLifetime = 100.0f;
        ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
        ps->fadeOverLife = false; ps->startSize = 0.8f; ps->startColor = Color(1.0f, 1.0f, 1.0f, 0.6f);
        ps->lighting = 0.0f; ps->softness = 0.0f;   // (shines by itself: the scene here has no light)
        s.Start(); s.Update(0.01f); ApplySceneLight(s);
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    const Vec3 mid{0, 0, 0};
    auto redOf = [&](const std::vector<std::uint8_t>& px) { return MeanAt(px, W, H, vp, mid, 0, 2); };
    SceneRenderer::Stats st{}, stOff{};
    r.SetDrawParticles(true);   // (off by default for the hosts that draw them themselves)
    const std::vector<std::uint8_t> fOn = puff(true, 0.8f, &st), bOn = puff(true, -0.8f, nullptr);
    const std::vector<std::uint8_t> fOff = puff(false, 0.8f, &stOff), bOff = puff(false, -0.8f, nullptr);
    r.SetDrawParticles(false);
    std::printf("  a white puff with a blue pane (red channel: the puff's share): in any order %.1f in front, %.1f behind;"
                " sorted %.1f in front, %.1f behind; particle systems in the sums %u (sorted %u)\n",
                redOf(fOn), redOf(bOn), redOf(fOff), redOf(bOff), st.oitParticleBatches, stOff.oitParticleBatches);
    CHECK(st.oitParticleBatches == 1 && stOff.oitParticleBatches == 0 && st.particles == 1);
    CHECK(redOf(fOn) > redOf(bOn) + 20.0);              // the nearer of the two counts more
    CHECK(std::fabs(redOf(fOff) - redOf(bOff)) < 3.0);  // sorted, the puff is over the pane either way (as before)
    // Glass (transmission, green) and a red pane (alpha 0.5) crossing in an X: each side shows its nearer more.
    auto cross = [&](bool oit, SceneRenderer::Stats* out) {
        fs->Screen().blendedTransparency = oit;
        Scene s{"glass and pane"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 30.0f, 0.0f, 0.6f);
        unlitBox(s, "Wall", Color(0.5f, 0.5f, 0.5f, 1.0f), 0.0f, Vec3{0, 0, -1.5f}, Vec3{6, 4, 0.1f});
        unlitBox(s, "Red", Color(1.0f, 0.0f, 0.0f, 0.5f), 25.0f, Vec3{0, 0, 0}, Vec3{2.0f, 1.0f, 0.01f});
        GameObject* g = s.CreateGameObject("Glass");
        auto* m = g->AddComponent<MeshRenderer>();
        m->mesh = Mesh::Cube(1.0f); m->color = Color(0.2f, 1.0f, 0.2f, 1.0f); m->transmission = 1.0f; m->thickness = 0.01f;
        g->transform->localScale = Vec3{2.0f, 1.0f, 0.01f};
        g->transform->localRotation = Quat::Euler(0.0f, -25.0f, 0.0f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (out) *out = fs->LastStats();
        return px;
    };
    const Vec3 left{-0.6f, 0.0f, 0.0f}, right{0.6f, 0.0f, 0.0f};
    auto rg = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 1, 2); };
    SceneRenderer::Stats cs{}, csOff{};
    const std::vector<std::uint8_t> cOn = cross(true, &cs), cOff = cross(false, &csOff);
    std::printf("  glass and a red pane crossing, red minus green: in any order %.0f left, %.0f right; sorted %.0f left, %.0f right;"
                " glass in the sums %u (sorted %u), items %u\n", rg(cOn, left), rg(cOn, right), rg(cOff, left), rg(cOff, right),
                cs.oitGlass, csOff.oitGlass, cs.oitItems);
    CHECK(cs.oitGlass == 1 && cs.oitItems == 2 && csOff.oitGlass == 0 && cs.transmissive == 0);
    CHECK(rg(cOn, left) - rg(cOn, right) > 20.0);   // the red pane nearer on the left, the glass on the right
    CHECK(std::fabs(rg(cOff, left) - rg(cOff, right)) < 0.5 * (rg(cOn, left) - rg(cOn, right)));   // sorted: glass over both sides
    if (shots) {
        const int PW = 640, PH = 400;
        auto picture = [&](bool oit, const char* name) {
            fs->Screen().blendedTransparency = oit;
            Scene s{"glass, panes and smoke"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            R13Sun(s, 40.0f, 30.0f, 1.0f);
            auto box = [&](const Color& c, const Vec3& at, const Vec3& scl, float yaw, float trans) {
                GameObject* g = s.CreateGameObject("Box");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c; m->transmission = trans; m->thickness = 0.02f;
                g->transform->localPosition = at; g->transform->localScale = scl;
                g->transform->localRotation = Quat::Euler(0.0f, yaw, 0.0f);
            };
            box(Color(0.6f, 0.6f, 0.6f, 1.0f), Vec3{0, -0.05f, 0}, Vec3{6, 0.1f, 6}, 0.0f, 0.0f);
            box(Color(1, 0.2f, 0.2f, 0.45f), Vec3{0, 0.6f, 0}, Vec3{2.0f, 1.2f, 0.02f}, 0.0f, 0.0f);
            box(Color(0.3f, 0.6f, 1.0f, 1.0f), Vec3{0, 0.6f, 0}, Vec3{2.0f, 1.2f, 0.02f}, 60.0f, 1.0f);    // glass
            box(Color(0.3f, 1.0f, 0.4f, 1.0f), Vec3{0, 0.6f, 0}, Vec3{2.0f, 1.2f, 0.02f}, 120.0f, 1.0f);   // glass
            StillSmoke(s, Vec3{0, 0.2f, 0}, 24, 7, 0.5f, Color(0.9f, 0.9f, 0.9f, 0.35f), Vec3{1.6f, 1.0f, 1.6f});
            s.Start(); s.Update(0.01f); ApplySceneLight(s);
            const Vec3 pe{1.2f, 1.6f, 2.6f};
            const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(pe, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.1f, 0.1f, 0.12f, 1};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
            std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
        };
        r.SetDrawParticles(true);
        picture(false, "okr_r14_glass_smoke_sorted.png");
        picture(true, "okr_r14_glass_smoke_anyorder.png");
        r.SetDrawParticles(false);
    }
}

// (c) The bounced light at half size with a history (ScreenGiSettings::halfSize, history): about as much bounce, less
// flicker from frame to frame, cheaper.
void Round14ScreenGi(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 14: the bounced light at half size with a history: the same bounce near the wall, steadier, cheaper");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
    const int W = 200, H = 120;
    const Vec3 eye{2.5f, 1.6f, 3.5f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 60.0f) * Mat4::LookAt(eye, Vec3{0.6f, 0.2f, 0.0f}, Vec3{0, 1, 0});
    // Round 13's scene: a white floor, a red wall along z at x = 0 lit from +x by a low sun. `frames` frames; the last two
    // returned.
    auto run = [&](bool gi, bool cheap, int frames, std::vector<std::uint8_t>* before) {
        fs->Screen().screenGi.on = gi;
        fs->Screen().screenGi.halfSize = cheap;
        fs->Screen().screenGi.history = cheap ? 0.85f : 0.0f;
        Scene s{"bounce"};
        R13BounceScene(s, Color(0.9f, 0.1f, 0.1f, 1.0f));
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px;
        for (int k = 0; k < frames; ++k) {
            if (before) *before = px;
            px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);
        }
        return px;
    };
    const Vec3 nearPt{0.25f, 0.0f, 0.6f}, farPt{3.5f, 0.0f, 0.6f};   // (not "near"/"far": Windows headers define those)
    auto redness = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 1, 2); };
    // The flicker: the mean change of the red channel between two frames over the floor near the wall (the rays turn every frame).
    auto flicker = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
        int cx = 0, cy = 0;
        PixelAt(vp, nearPt, W, H, cx, cy);
        double sum = 0.0;
        int n = 0;
        for (int y = cy - 6; y <= cy + 6; ++y)
            for (int x = cx - 10; x <= cx + 10; ++x) {
                if (x < 0 || y < 0 || x >= W || y >= H) continue;
                const std::size_t i = ((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4;
                sum += std::fabs((double)a[i] - (double)b[i]);
                ++n;
            }
        return n ? sum / n : 0.0;
    };
    std::vector<std::uint8_t> fullPrev, cheapPrev;
    const std::vector<std::uint8_t> off = run(false, true, 2, nullptr);
    const std::vector<std::uint8_t> full = run(true, false, 12, &fullPrev), cheap = run(true, true, 12, &cheapPrev);
    const double fNear = redness(full, nearPt) - redness(off, nearPt), cNear = redness(cheap, nearPt) - redness(off, nearPt);
    const double fFar = redness(full, farPt) - redness(off, farPt), cFar = redness(cheap, farPt) - redness(off, farPt);
    std::printf("  the bounce's red near the wall: every pixel %.1f, half size with history %.1f; 3.5 m away %.1f / %.1f;"
                " flicker frame to frame %.2f / %.2f\n", fNear, cNear, fFar, cFar, flicker(full, fullPrev), flicker(cheap, cheapPrev));
    CHECK(cNear > 8.0 && cNear > 0.7 * fNear && cNear < 1.3 * fNear + 3.0);
    CHECK(cNear > 2.0 * cFar);
    CHECK(flicker(cheap, cheapPrev) <= flicker(full, fullPrev) + 0.05);
    // The cost at 640 x 400 (round 13's picture scene), each way.
    {
        const int PW = 640, PH = 400;
        auto cost = [&](bool gi, bool cheapGi, const char* name) {
            fs->Screen().screenGi.on = gi;
            fs->Screen().screenGi.halfSize = cheapGi;
            fs->Screen().screenGi.history = cheapGi ? 0.85f : 0.0f;
            Scene s{"bounce picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.6f; sl->ambient = 0.08f;
            sun->transform->LookAt(Vec3{-0.6f, -0.5f, -0.4f});
            ShadowsEnabled() = true;
            auto put = [&](const Vec3& at, const Vec3& scl, const Color& c) {
                GameObject* g = s.CreateGameObject("Box");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c;
                g->transform->localPosition = at; g->transform->localScale = scl;
            };
            put(Vec3{0, -0.05f, 0}, Vec3{6, 0.1f, 6}, Color(0.85f, 0.85f, 0.85f, 1));
            put(Vec3{-1.5f, 1.0f, 0}, Vec3{0.1f, 2.0f, 4.0f}, Color(0.9f, 0.12f, 0.1f, 1));
            put(Vec3{0, 1.0f, -1.5f}, Vec3{3.0f, 2.0f, 0.1f}, Color(0.1f, 0.7f, 0.2f, 1));
            put(Vec3{-0.4f, 0.4f, -0.5f}, Vec3{0.8f, 0.8f, 0.8f}, Color(0.9f, 0.9f, 0.9f, 1));
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 pe{2.2f, 1.6f, 2.8f};
            const Mat4 pvp = Mat4::Perspective(55.0f, (float)PW / PH, 0.05f, 60.0f) * Mat4::LookAt(pe, Vec3{-0.6f, 0.5f, -0.6f}, Vec3{0, 1, 0});
            const double ms = FrameMs(r, s, pvp, pe, PW, PH, 6);
            if (shots && name) {
                const float bg[4] = {0.02f, 0.02f, 0.03f, 1};
                std::vector<std::uint8_t> px;
                for (int k = 0; k < 8; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
                SaveRound13Shot(shots, name, px, PW, PH);
            }
            return ms;
        };
        const double without = cost(false, true, nullptr), every = cost(true, false, "okr_r14_bounce_every_pixel.png");
        const double halfHist = cost(true, true, "okr_r14_bounce_half_history.png");
        std::printf("  the bounce's cost at 640 x 400: %.1f ms a frame without, %.1f every pixel (round 13), %.1f half size with history\n",
                    without, every, halfHist);
        CHECK(halfHist < every);
    }
}

// (d) Hair: a noise per strand in the highlights, the light through the strands, smooth tangents (no faces in the streak).
void Round14Hair(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 14: hair: strands vary in the highlight, light through the hair from behind, no faces in a ball's streak");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    const float black[4] = {0, 0, 0, 1};
    auto luma = [](const std::vector<std::uint8_t>& px, int W, int x, int y) {
        const std::uint8_t* q = &px[((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4];
        return 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2];
    };
    // 1. Round 13's flat patch under a lamp beside the camera (strands along x): down the middle column, through the
    // streak, the mean change from one pixel to the next where the streak is bright.
    {
        const int W = 160, H = 160;
        const Vec3 eye{0.0f, 2.0f, 0.001f};
        const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
        auto patch = [&](MeshRenderer::Shader shader) {
            Scene s{"hair patch"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 0.0f, 0.0f, 0.0f);
            GameObject* g = s.CreateGameObject("Patch");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f); m->color = Color(0.35f, 0.2f, 0.1f, 1.0f);
            m->shader = shader; m->roughness = 0.3f; m->specular = 1.0f; m->tiling = Vec2{0.25f, 0.25f};
            g->transform->localPosition = Vec3{0, -0.05f, 0}; g->transform->localScale = Vec3{3.0f, 0.1f, 3.0f};
            GameObject* lg = s.CreateGameObject("Lamp");
            Light* l = lg->AddComponent<Light>();
            l->type = Light::Type::Point; l->range = 6.0f; l->intensity = 0.6f;
            lg->transform->localPosition = Vec3{0.0f, 2.0f, 0.0f};
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            return px;
        };
        auto grain = [&](const std::vector<std::uint8_t>& px) {
            double sum = 0.0;
            int n = 0;
            for (int y = 40; y < H - 41; ++y) {
                const double a = luma(px, W, W / 2, y), b = luma(px, W, W / 2, y + 1);
                if (a < 40.0 && b < 40.0) continue;
                sum += std::fabs(a - b);
                ++n;
            }
            return n ? sum / n : 0.0;
        };
        const double hairGrain = grain(patch(MeshRenderer::Shader::Hair)), stdGrain = grain(patch(MeshRenderer::Shader::Standard));
        std::printf("  the streak's change from pixel to pixel across the strands: hair %.2f, Standard %.2f\n", hairGrain, stdGrain);
        CHECK(hairGrain > stdGrain + 1.5);
    }
    // 2. A ball of hair with the sun straight behind it (toward the camera): its outline glows with light through the strands.
    {
        const int W = 160, H = 160;
        const Vec3 eye{0.0f, 0.0f, 3.0f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto ball = [&](MeshRenderer::Shader shader, float sunYaw) {
            Scene s{"back-lit hair"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.0f; sl->ambient = 0.05f;
            sun->transform->LookAt(Vec3{std::sin(sunYaw), 0.25f, std::cos(sunYaw)});   // shining toward +z (the camera)
            GameObject* g = s.CreateGameObject("Hair");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Sphere(0.6f, 48, 64); m->color = Color(0.6f, 0.4f, 0.2f, 1.0f);
            m->shader = shader; m->roughness = 0.35f; m->specular = 1.0f; m->anisotropyRotation = 90.0f;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            return px;
        };
        // The mean light over the ring 0.85 .. 0.98 of the ball's radius on the screen.
        auto ring = [&](const std::vector<std::uint8_t>& px) {
            int cx = 0, cy = 0, ex = 0, ey = 0;
            PixelAt(vp, Vec3{0, 0, 0}, W, H, cx, cy);
            PixelAt(vp, Vec3{0.6f, 0, 0}, W, H, ex, ey);
            const double R = std::abs(ex - cx);
            double sum = 0.0;
            int n = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const double d = std::hypot(x - cx, y - cy) / std::max(R, 1.0);
                    if (d < 0.85 || d > 0.98) continue;
                    sum += luma(px, W, x, y);
                    ++n;
                }
            return n ? sum / n : 0.0;
        };
        const double hairBack = ring(ball(MeshRenderer::Shader::Hair, 0.0f)), stdBack = ring(ball(MeshRenderer::Shader::Standard, 0.0f));
        std::printf("  a ball lit from straight behind, its outline: hair %.1f, Standard %.1f\n", hairBack, stdBack);
        CHECK(hairBack > stdBack + 10.0);
    }
    // 3. A coarse ball (12 x 16 faces) against a fine one (64 x 96), strands around them, a lamp beside the camera: the
    // normals are smooth on both, so where the streak differs it is the strands' direction (a face's own tangent made
    // steps at the faces' edges). The mean difference over the ball's middle band.
    {
        const int W = 200, H = 200;
        const Vec3 eye{0.0f, 0.0f, 2.2f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto ballShot = [&](int rings, int segs) {
            Scene s{"hair ball"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 0.0f, 0.0f, 0.0f);
            GameObject* g = s.CreateGameObject("Hair");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Sphere(0.5f, rings, segs); m->color = Color(0.35f, 0.2f, 0.1f, 1.0f);
            m->shader = MeshRenderer::Shader::Hair; m->roughness = 0.3f; m->specular = 1.0f;
            m->tiling = Vec2{1.0f, 0.001f};   // (one strand row over the whole ball: the noise is the same everywhere)
            m->anisotropyRotation = 90.0f;   // (strands from pole to pole: the faces' tangents differ most there)
            GameObject* lg = s.CreateGameObject("Lamp");
            Light* l = lg->AddComponent<Light>();
            l->type = Light::Type::Point; l->range = 8.0f; l->intensity = 0.7f;
            lg->transform->localPosition = Vec3{0.6f, 0.3f, 2.0f};
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            return px;
        };
        const std::vector<std::uint8_t> coarse = ballShot(12, 16), fine = ballShot(64, 96);
        int cx = 0, cy = 0, ex = 0, ey = 0;
        PixelAt(vp, Vec3{0, 0, 0}, W, H, cx, cy);
        PixelAt(vp, Vec3{0.5f, 0, 0}, W, H, ex, ey);
        const int R = (int)(std::abs(ex - cx) * 0.7);
        double sum = 0.0;
        int n = 0;
        for (int y = cy - R / 3; y <= cy + R / 3; ++y)
            for (int x = cx - R; x <= cx + R; ++x) { sum += std::fabs(luma(coarse, W, x, y) - luma(fine, W, x, y)); ++n; }
        const double diff = n ? sum / n : 0.0;
        std::printf("  a coarse ball's strands against a fine ball's: mean difference %.2f over the middle band\n", diff);
        // Measured on llvmpipe: 4.04 with smooth tangents, 4.65 with each face's own (the lit program already turns the
        // tangent square to the smooth normal, which hides most of the faces; what is left of the difference is the
        // coarse ball's outline and normals).
        CHECK(diff < 4.35);
    }
    if (shots) {
        const int PW = 640, PH = 400;
        auto picture = [&](const char* name) {
            Scene s{"hair picture"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            R13Sun(s, 15.0f, 10.0f, 1.6f);   // low, behind the ball (the light through the strands)
            MeshRenderer* m = HairBall(s, 1.0f, Vec3{0.7f, 1.4f, 1.4f}, 24, 32, Color(0.32f, 0.18f, 0.08f, 1.0f), MeshRenderer::Shader::Hair);
            m->specular = 1.0f; m->tiling = Vec2{1.0f, 1.0f};
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 pe{0.0f, 0.8f, 1.8f};
            const Mat4 pvp = Mat4::Perspective(40.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(pe, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.12f, 0.12f, 0.14f, 1};
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
            SaveRound13Shot(shots, name, px, PW, PH);
        };
        picture(std::getenv("OKAY_R14_BEFORE") ? "okr_r14_hair_before.png" : "okr_r14_hair_after.png");
    }
}

// (e) A terrain's painted layers: each layer's own normal picture; cliffs read the layers along the world's axes.
void Round14Terrain(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 14: terrain layers: a layer's own normal picture shows its bumps; a cliff shows its picture at its size, not stretched");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    fs->Screen().terrainLayers = true;
    ShadowsEnabled() = false;
    // A normal picture of ridges: 16 x 16, its normal tilted 45 degrees toward -x on the left half, +x on the right half.
    Image ridges(16, 16), checker(16, 16);
    const float t45 = 0.5f * 0.70710678f;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            ridges.SetPixel(x, y, Color(x < 8 ? 0.5f - t45 : 0.5f + t45, 0.5f, 0.5f + t45, 1.0f));
            const bool on = ((x / 8) + (y / 8)) % 2 == 0;
            checker.SetPixel(x, y, on ? Color(0.95f, 0.95f, 0.95f, 1.0f) : Color(0.05f, 0.05f, 0.05f, 1.0f));
        }
    textures::Register("@r14ridges", ridges);
    textures::Register("@r14checker", checker);
    const int W = 200, H = 120;
    // An 8 m terrain; one layer (grey, or the checker) repeated `tiling` times; `cliff`: the right half 3 m higher, its edge
    // a 0.5 m wide slope (80 degrees).
    auto shot = [&](const char* normalMap, const char* texture, float tiling, bool cliff, const Vec3& eye, const Vec3& at,
                    SceneRenderer::Stats* st) {
        Scene s{"terrain layers"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 40.0f, 60.0f, 0.8f);
        GameObject* g = s.CreateGameObject("Terrain");
        g->AddComponent<MeshRenderer>();
        auto* t = g->AddComponent<Terrain>();
        t->size = 8.0f; t->Resize(16); t->splatResolution = 64;
        TerrainLayer a; a.tint = texture ? Color(1, 1, 1, 1) : Color(0.6f, 0.6f, 0.6f, 1.0f);
        if (texture) a.texture = texture;
        if (normalMap) a.normalMap = normalMap;
        a.tiling = tiling;
        t->AddLayer(a);
        if (cliff)
            for (int z = 0; z < t->Dim(); ++z)
                for (int x = t->Dim() / 2; x < t->Dim(); ++x) t->SetHeight(x, z, 3.0f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px;
        for (int k = 0; k < 3; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);   // (the tiles fill on the first)
        if (st) *st = fs->LastStats();
        return std::make_pair(px, vp);
    };
    // 1. Up close (1.5 m), the grey layer with and without the ridges (16 repeats: 50 cm a ridge pair).
    {
        const Vec3 eye{0.0f, 1.5f, 0.6f}, at{0.0f, 0.0f, 0.0f};
        SceneRenderer::Stats st{};
        auto with = shot("@r14ridges", nullptr, 16.0f, false, eye, at, &st), without = shot(nullptr, nullptr, 16.0f, false, eye, at, nullptr);
        const double sWith = LumaSpread(with.first, W, H, with.second, at, 30), sWithout = LumaSpread(without.first, W, H, without.second, at, 30);
        std::printf("  a layer's own normal picture (ridges), up close: luma spread %.1f with it, %.1f without; layer draws %u\n",
                    sWith, sWithout, st.terrainLayerDraws);
        CHECK(st.terrainLayerDraws >= 1);
        CHECK(sWith > sWithout + 8.0);
        // From far away (60 m up) the ridges fade to flat (no shimmer): the spread there stays small.
        const Vec3 eyeF{0.0f, 60.0f, 0.1f};
        auto farWith = shot("@r14ridges", nullptr, 16.0f, false, eyeF, at, nullptr), farWithout = shot(nullptr, nullptr, 16.0f, false, eyeF, at, nullptr);
        const double fWith = LumaSpread(farWith.first, W, H, farWith.second, at, 4), fWithout = LumaSpread(farWithout.first, W, H, farWithout.second, at, 4);
        std::printf("    from 60 m up: spread %.1f with it, %.1f without\n", fWith, fWithout);
        CHECK(fWith < fWithout + 4.0);
    }
    // 2. A cliff seen from the side: along a column down the cliff face, the checker's blocks (8 repeats: 50 cm a block)
    // change several times when read along the world's axes; stretched along the terrain's uv the face is about one block.
    {
        const Vec3 eye{-3.0f, 1.5f, 0.3f}, at{0.0f, 1.5f, 0.3f};
        auto c = shot(nullptr, "@r14checker", 8.0f, true, eye, at, nullptr);
        int cx = 0, cyTop = 0, cyBot = 0, dummy = 0;
        PixelAt(c.second, Vec3{-0.05f, 2.7f, 0.3f}, W, H, cx, cyTop);   // (the face runs from x -0.5 at the foot to 0 at the top)
        PixelAt(c.second, Vec3{-0.45f, 0.3f, 0.3f}, W, H, dummy, cyBot);
        int flips = 0;
        bool bright = false;
        for (int y = cyTop; y <= cyBot; ++y) {
            const std::uint8_t* q = &c.first[((std::size_t)y * (std::size_t)W + (std::size_t)cx) * 4];
            const double l = 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2];
            const bool b = l > 70.0;
            if (y > cyTop && b != bright) ++flips;
            bright = b;
        }
        std::printf("  a 3 m cliff with a checker layer (50 cm blocks): the blocks change %d times down the face (rows %d..%d)\n", flips, cyTop, cyBot);
        CHECK(flips >= 3);
        // The switch "Pictures on cliffs" off: along the flat map only, as round 13 (the face's colour hardly changes).
        fs->Screen().terrainCliffs = false;
        auto flat = shot(nullptr, "@r14checker", 8.0f, true, eye, at, nullptr);
        fs->Screen().terrainCliffs = true;
        int flatFlips = 0;
        bool fb = false;
        for (int y = cyTop; y <= cyBot; ++y) {
            const std::uint8_t* q = &flat.first[((std::size_t)y * (std::size_t)W + (std::size_t)cx) * 4];
            const bool b = 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2] > 70.0;
            if (y > cyTop && b != fb) ++flatFlips;
            fb = b;
        }
        std::printf("    with the switch off: %d changes\n", flatFlips);
        CHECK(flatFlips <= 1);
        if (shots) {
            const int PW = 640, PH = 400;
            auto picture = [&](const char* name) {
                Scene s{"terrain picture"};
                s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
                R13Sun(s, 35.0f, 50.0f, 1.3f);
                Image stone(64, 64), stoneN(64, 64), grass(32, 32);
                for (int y = 0; y < 64; ++y)
                    for (int x = 0; x < 64; ++x) {
                        // cobbles: a 4 x 4 grid of rounded cells; the normal leans away from each cell's middle
                        const float fx = (float)(x % 16) - 7.5f, fy = (float)(y % 16) - 7.5f;
                        const float d = std::sqrt(fx * fx + fy * fy) / 8.0f;
                        const float g = 0.45f + 0.25f * std::max(0.0f, 1.0f - d);
                        stone.SetPixel(x, y, Color(g, g * 0.95f, g * 0.9f, 1.0f));
                        const float lean = std::min(d, 1.0f) * 0.45f;
                        const float nx = d > 0.0f ? fx / (d * 8.0f) * lean : 0.0f, ny = d > 0.0f ? fy / (d * 8.0f) * lean : 0.0f;
                        stoneN.SetPixel(x, y, Color(0.5f + 0.5f * nx, 0.5f + 0.5f * ny, 0.5f + 0.5f * std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny)), 1.0f));
                    }
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 32; ++x) {
                        const float v = 0.3f + 0.15f * (float)(((x * 7 + y * 13) % 5)) / 4.0f;
                        grass.SetPixel(x, y, Color(v * 0.6f, v * 1.1f, v * 0.4f, 1.0f));
                    }
                textures::Register("@r14stone", stone);
                textures::Register("@r14stoneN", stoneN);
                textures::Register("@r14grass", grass);
                GameObject* g = s.CreateGameObject("Terrain");
                g->AddComponent<MeshRenderer>();
                auto* t = g->AddComponent<Terrain>();
                t->size = 20.0f; t->Resize(40); t->splatResolution = 256;
                TerrainLayer ga; ga.texture = "@r14grass"; ga.tiling = 20.0f;
                TerrainLayer st2; st2.texture = "@r14stone"; st2.tiling = 10.0f;
                if (!std::getenv("OKAY_R14_BEFORE")) st2.normalMap = "@r14stoneN";
                t->AddLayer(ga); t->AddLayer(st2);
                const int dim = t->Dim();
                for (int z = 0; z < dim; ++z)
                    for (int x = 0; x < dim; ++x) {
                        const float h = x > dim / 2 + 2 ? 5.0f : x > dim / 2 - 2 ? 5.0f * (float)(x - dim / 2 + 2) / 4.0f : 0.0f;
                        t->SetHeight(x, z, h + 0.3f * std::sin((float)z * 0.7f));
                    }
                const std::size_t n = (std::size_t)dim * dim;   // stone on the cliff and a path, grass elsewhere
                for (int z = 0; z < dim; ++z)
                    for (int x = 0; x < dim; ++x) {
                        const bool stoneHere = (x > dim / 2 - 3) || std::abs(z - dim / 2) < 3;
                        t->splat[n + (std::size_t)z * dim + x] = stoneHere ? 255 : 0;
                        t->splat[(std::size_t)z * dim + x] = stoneHere ? 0 : 255;
                    }
                t->MarkSplatDirty();
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 pe{-7.0f, 4.0f, 6.0f};
                const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.05f, 100.0f) * Mat4::LookAt(pe, Vec3{1.0f, 1.5f, 0.0f}, Vec3{0, 1, 0});
                const float bg[4] = {0.5f, 0.6f, 0.75f, 1};
                std::vector<std::uint8_t> px;
                for (int k = 0; k < 3; ++k) px = rhitest::Bytes(r.RenderScene(s, pvp, pe, PW, PH, bg), PW, PH);
                SaveRound13Shot(shots, name, px, PW, PH);
                std::printf("  (picture %s: %.1f ms a frame at 640 x 400)\n", name, FrameMs(r, s, pvp, pe, PW, PH, 6));
            };
            fs->Screen().terrainCliffs = false;   // (the cost of the cliffs' pictures: the same picture without them)
            picture("okr_r14_terrain_cliffs_off.png");
            fs->Screen().terrainCliffs = true;
            picture(std::getenv("OKAY_R14_BEFORE") ? "okr_r14_terrain_before.png" : "okr_r14_terrain_after.png");
        }
    }
}

void Round14(OkayRenderer& r, const char* shots) {
    Round14SeeThroughReceiver(r, shots);
    Round14BlendedMore(r, shots);
    Round14ScreenGi(r, shots);
    Round14Hair(r, shots);
    Round14Terrain(r, shots);
}


// ---- Round 15 (docs/rendering/okay_renderer.md "Round 15"). As round 14's: each part sets what it needs and puts it
// back; with OKAY_TEST_ROUND15_ONLY set main runs only these, right after starting the renderer. ----

// A calm, clear water square of side `size` centred on `at`, over a white floor 1 m under it (round 16: several in a scene).
Water* R15Water(Scene& s, const Vec3& at, float size) {
    GameObject* bed = s.CreateGameObject("Bed");
    auto* bm = bed->AddComponent<MeshRenderer>();
    bm->mesh = Mesh::Cube(1.0f); bm->unlit = true; bm->color = Color(0.9f, 0.9f, 0.9f, 1.0f);
    bed->transform->localScale = Vec3{size, 0.2f, size};
    bed->transform->localPosition = Vec3{at.x, at.y - 1.1f, at.z};
    GameObject* go = s.CreateGameObject("Lake");
    go->transform->localPosition = at;
    auto* w = go->AddComponent<Water>();
    w->size = size; w->resolution = 32; w->realisticLook = true; w->ripples = 0.0f;
    w->style = Water::WaveStyle::Calm; w->waveHeight = 0.0f;
    w->shallowColor = Color(0.05f, 0.2f, 0.25f, 1.0f); w->deepColor = Color(0.02f, 0.08f, 0.15f, 1.0f);
    w->clarity = 8.0f; w->foamAmount = 0.0f; w->shoreFoamWidth = 0.0f; w->causticStrength = 0.0f;
    w->underwaterEffect = false; w->interactive = false;
    return w;
}

// A calm, clear water square at y = 0 over a white floor 1 m down, lit by a sun from above (round 15's water scenes).
Water* R15Lake(Scene& s) {
    s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
    R13Sun(s, 70.0f, 20.0f, 0.5f);
    return R15Water(s, Vec3{0.0f, 0.0f, 0.0f}, 30.0f);
}

// An unlit see-through box (a pane when thin).
MeshRenderer* R15Box(Scene& s, const Color& c, const Vec3& at, const Vec3& scl, float transmission) {
    GameObject* g = s.CreateGameObject("Box");
    auto* m = g->AddComponent<MeshRenderer>();
    m->mesh = Mesh::Cube(1.0f); m->color = c; m->unlit = transmission <= 0.0f; m->transmission = transmission;
    m->thickness = 0.02f;
    g->transform->localPosition = at; g->transform->localScale = scl;
    return m;
}

// One still puff (shining by itself) at `at`.
ParticleSystem* R15Puff(Scene& s, const Vec3& at, float size, const Color& c) {
    GameObject* go = s.CreateGameObject("Puff");
    go->transform->localPosition = at;
    auto* ps = go->AddComponent<ParticleSystem>();
    ps->emissionRate = 0.0f; ps->burstCount = 1; ps->startLifetime = 100.0f;
    ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
    ps->fadeOverLife = false; ps->startSize = size; ps->startColor = c;
    ps->lighting = 0.0f; ps->softness = 0.0f;
    return ps;
}

// (a) Water in see-through in any order: what is in front of the water shows over it, what is under it is in the copy the
// water refracts (also with glass mixed in).
void Round15WaterSplit(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 15: water with see-through things: a pane and a puff above the water show over it, a pane under it through it (with glass too)");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false; fs->Screen().softParticles = false; fs->Screen().particleLighting = false;
    fs->Screen().blendedTransparency = true;
    ShadowsEnabled() = false;
    const WaterOnForStep waterOn;
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 3.0f, 5.0f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    const Vec3 abovePane{-1.6f, 0.8f, 0.0f}, underPane{0.0f, -0.4f, 0.0f}, puffAt{1.6f, 0.9f, 0.5f};
    // split: the round's way; glass: a glass box above the water elsewhere in view (the sums after the frame copy).
    auto shot = [&](bool split, bool glass, SceneRenderer::Stats* st) {
        fs->Screen().waterSplit = split;
        Scene s{"lake and panes"};
        R15Lake(s);
        R15Box(s, Color(1.0f, 0.0f, 0.0f, 0.5f), abovePane, Vec3{1.0f, 0.8f, 0.02f}, 0.0f);
        R15Box(s, Color(1.0f, 0.0f, 0.0f, 0.6f), underPane, Vec3{1.2f, 0.02f, 1.2f}, 0.0f);
        R15Puff(s, puffAt, 0.8f, Color(1.0f, 1.0f, 1.0f, 0.7f));
        if (glass) R15Box(s, Color(0.9f, 0.9f, 1.0f, 1.0f), Vec3{0.0f, 1.6f, -2.0f}, Vec3{0.8f, 0.8f, 0.8f}, 1.0f);
        s.Start(); s.Update(0.01f); ApplySceneLight(s);
        std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        if (st) *st = fs->LastStats();
        return px;
    };
    auto rg = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 1, 2); };
    r.SetDrawParticles(true);
    double underNoGlass = 0.0;   // the pane under the water without glass (in the water's copy since round 13)
    for (int glass = 0; glass < 2; ++glass) {
        SceneRenderer::Stats st{}, stOff{};
        const std::vector<std::uint8_t> on = shot(true, glass != 0, &st), off = shot(false, glass != 0, &stOff);
        std::printf("  %s: red minus green on the pane above the water %.1f split, %.1f not; on the pane under it %.1f / %.1f;"
                    " the puff above it (luma) %.1f / %.1f; split %d / %d, glass in the sums %u\n",
                    glass ? "with glass" : "no glass", rg(on, abovePane), rg(off, abovePane), rg(on, underPane), rg(off, underPane),
                    MeanAt(on, W, H, vp, puffAt, 3, 2), MeanAt(off, W, H, vp, puffAt, 3, 2), (int)st.waterSplit,
                    (int)stOff.waterSplit, st.oitGlass);
        CHECK(st.waterSplit && !stOff.waterSplit && st.waterItems == 1);
        CHECK(st.oitGlass == (glass ? 1u : 0u) && st.particles == 1);
        CHECK(rg(on, abovePane) > rg(off, abovePane) + 30.0);   // over the water now, not under it
        CHECK(rg(on, abovePane) > 60.0);
        CHECK(MeanAt(on, W, H, vp, puffAt, 3, 2) > MeanAt(off, W, H, vp, puffAt, 3, 2) + 30.0);
        if (!glass) underNoGlass = rg(on, underPane);
        if (glass) {   // the pane under the water seen through it as without glass (round 14: the copy held the opaque frame only)
            CHECK(std::fabs(rg(on, underPane) - underNoGlass) < 5.0);
            CHECK(rg(on, underPane) > rg(off, underPane) + 30.0);
        }
    }
    // The cost: the lake picture scene with glass, split against round 14's order.
    if (shots) {
        auto picture = [&](bool split, const char* name) {
            fs->Screen().waterSplit = split;
            Scene s{"lake, glass and smoke"};
            R15Lake(s);
            R15Box(s, Color(1.0f, 0.3f, 0.2f, 0.45f), Vec3{-1.2f, 0.5f, 0.6f}, Vec3{1.4f, 1.2f, 0.03f}, 0.0f);
            R15Box(s, Color(0.2f, 0.5f, 1.0f, 0.5f), Vec3{0.6f, -0.45f, -0.3f}, Vec3{1.6f, 0.03f, 1.6f}, 0.0f);
            R15Box(s, Color(0.7f, 1.0f, 0.8f, 1.0f), Vec3{1.5f, 0.6f, 0.9f}, Vec3{0.9f, 1.2f, 0.9f}, 1.0f);
            StillSmoke(s, Vec3{-0.4f, 0.9f, -1.0f}, 24, 3, 0.6f, Color(0.95f, 0.95f, 0.95f, 0.4f), Vec3{2.0f, 0.8f, 1.0f});
            const float bg[4] = {0.45f, 0.6f, 0.8f, 1};
            StartAndShoot(r, s, 0.01f, Vec3{0.5f, 2.4f, 4.4f}, Vec3{0, 0.1f, 0}, 50.0f, 60.0f, bg, shots, name);
        };
        picture(false, "okr_r15_water_before.png");
        picture(true, "okr_r15_water_after.png");
    }
    r.SetDrawParticles(false);
}

// (b) Soft particles everywhere (near the camera, against the water's surface), the sun's shadow softer on a puff,
// flipbooks with their frames mixed.
void Round15Particles(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 15: particles: fade near the camera and against the water, flipbook frames mixed, a softer sun shadow on a puff");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false; fs->Screen().particleLighting = false; fs->Screen().softParticles = true;
    ShadowsEnabled() = false;
    const WaterOnForStep waterOn;
    r.SetDrawParticles(true);
    const float black[4] = {0, 0, 0, 1};
    // 1. A small white puff straight ahead at `d` metres, Soft Edge 0.3 m: it keeps clamp((d - 0.1) / 0.3, 0, 1).
    {
        const int W = 64, H = 64;
        const Vec3 eye{0.0f, 0.0f, 0.0f};
        const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.02f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, -1}, Vec3{0, 1, 0});
        auto at = [&](float d, float soft) {
            Scene s{"near puff"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 90.0f, 0.0f, 0.0f);
            ParticleSystem* ps = R15Puff(s, Vec3{0, 0, -d}, 0.08f * d, Color(1.0f, 1.0f, 1.0f, 1.0f));
            ps->softness = soft;
            s.Start(); s.Update(0.01f); ApplySceneLight(s);
            const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            return MeanAt(px, W, H, vp, Vec3{0, 0, -d}, 0, 1) / 255.0;
        };
        const double k25 = at(0.25f, 0.3f), k32 = at(0.32f, 0.3f), k1 = at(1.0f, 0.3f), hard = at(0.25f, 0.0f);
        const double ref = at(1.0f, 0.0f);   // (the puff's own brightness: its core with its halo)
        std::printf("  a puff near the camera keeps %.2f at 0.25 m, %.2f at 0.32 m, %.2f at 1 m (the rule 0.50 0.73 1.00); hard edge %.2f\n",
                    k25 / ref, k32 / ref, k1 / ref, hard / ref);
        CHECK(std::fabs(k25 / ref - 0.5) < 0.06 && std::fabs(k32 / ref - 0.733) < 0.06 && k1 / ref > 0.97 && hard / ref > 0.97);
    }
    // 2. A white puff over round 15's lake, its lower part near the water seen from above: it fades against the water's
    // surface (Soft Edge 1 m) as against the ground.
    {
        const int W = 200, H = 120;
        const Vec3 eye{0.0f, 0.6f, 3.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0.1f, 0}, Vec3{0, 1, 0});
        auto lake = [&](bool puff) {
            Scene s{"puff over the lake"};
            R15Lake(s);
            if (puff) R15Puff(s, Vec3{0, 0.15f, 0}, 0.6f, Color(1.0f, 1.0f, 1.0f, 1.0f))->softness = 1.0f;
            s.Start(); s.Update(0.01f); ApplySceneLight(s);
            return TwoFrames(r, s, vp, eye, W, H, black);
        };
        const std::vector<std::uint8_t> with = lake(true), without = lake(false);
        const Vec3 low{0, 0.04f, 0}, high{0, 0.3f, 0};
        auto gain = [&](const Vec3& p) { return MeanAt(with, W, H, vp, p, 3, 1) - MeanAt(without, W, H, vp, p, 3, 1); };
        // the water's surface behind the low point along the view: the gap over the soft edge is the share it keeps
        const Vec3 dir = Vec3{low.x - eye.x, low.y - eye.y, low.z - eye.z};
        const float tHit = eye.y / -dir.y, gap = (tHit - 1.0f) * std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        std::printf("  a puff over the water: the puff adds %.1f just over the water, %.1f higher up (share %.2f; the water %.2f m behind)\n",
                    gain(low), gain(high), gain(low) / std::max(gain(high), 1.0), gap);
        CHECK(gain(high) > 60.0);
        CHECK(gain(low) / std::max(gain(high), 1.0) < 0.6);
    }
    // 3. A flipbook of two frames (red, then blue), a 10 s life seen at a quarter of it: half way from red to blue mixed,
    // red only stepped.
    {
        Image sheet(16, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 16; ++x) sheet.SetPixel(x, y, x < 8 ? Color(1.0f, 0.0f, 0.0f, 1.0f) : Color(0.0f, 0.0f, 1.0f, 1.0f));
        textures::Register("@r15sheet", sheet);
        const int W = 64, H = 64;
        const Vec3 eye{0.0f, 0.0f, 3.0f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto book = [&](bool blend, int cols) {
            Scene s{"flipbook"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 90.0f, 0.0f, 0.0f);
            ParticleSystem* ps = R15Puff(s, Vec3{0, 0, 0}, 1.0f, Color(1.0f, 1.0f, 1.0f, 1.0f));
            ps->texture = "@r15sheet"; ps->startLifetime = 10.0f; ps->softness = 0.0f;
            ps->sheetColumns = cols; ps->sheetRows = 1; ps->sheetBlend = blend;
            s.Start(); s.Update(0.01f);
            for (int k = 0; k < 25; ++k) s.Update(0.1f);   // (2.51 s of the 10 s life: frame position 0.5)
            ApplySceneLight(s);
            const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            return std::make_pair(MeanAt(px, W, H, vp, Vec3{0, 0, 0}, 0, 1), MeanAt(px, W, H, vp, Vec3{0, 0, 0}, 2, 1));
        };
        const auto mixed = book(true, 2), stepped = book(false, 2), whole = book(true, 1);
        std::printf("  a two-frame flipbook a quarter through its life (red, blue): mixed %.0f %.0f, stepped %.0f %.0f, not a flipbook %.0f %.0f\n",
                    mixed.first, mixed.second, stepped.first, stepped.second, whole.first, whole.second);
        CHECK(std::fabs(mixed.first - mixed.second) < 40.0 && mixed.first > 80.0);
        CHECK(stepped.first > 230.0 && stepped.second < 20.0);
    }
    // 4. A lit white puff 2 m wide half in a wall's shadow (the sun from straight above, the wall's edge over the puff's
    // middle): the pixels between lit and shadowed across the puff's middle row.
    {
        ShadowsEnabled() = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
        fs->Screen().particleLighting = true; fs->Screen().softShadows = false;
        const int W = 200, H = 120;
        const Vec3 eye{0.0f, 1.0f, 4.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 1.0f, 0}, Vec3{0, 1, 0});
        Scene s{"puff in a shadow"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 90.0f, 0.0f, 1.0f);
        GameObject* roof = s.CreateGameObject("Roof");
        auto* rm = roof->AddComponent<MeshRenderer>();
        rm->mesh = Mesh::Cube(1.0f); rm->color = Color(0.5f, 0.5f, 0.5f, 1.0f);
        roof->transform->localPosition = Vec3{-2.0f, 4.0f, 0.0f}; roof->transform->localScale = Vec3{4.0f, 0.1f, 4.0f};
        ParticleSystem* ps = R15Puff(s, Vec3{0, 1.0f, 0}, 1.4f, Color(1.0f, 1.0f, 1.0f, 1.0f));
        ps->lighting = 1.0f; ps->receiveShadows = true; ps->softness = 0.0f;
        s.Start(); s.Update(0.01f); ApplySceneLight(s);
        const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        int cx = 0, cy = 0, ex = 0, ey = 0;
        PixelAt(vp, Vec3{0, 1.0f, 0}, W, H, cx, cy);
        PixelAt(vp, Vec3{0.5f, 1.0f, 0}, W, H, ex, ey);
        const int half = std::abs(ex - cx);
        const double lo = MeanAt(px, W, H, vp, Vec3{-0.4f, 1.0f, 0}, 3, 1), hi = MeanAt(px, W, H, vp, Vec3{0.4f, 1.0f, 0}, 3, 1);
        int between = 0;
        for (int x = cx - half; x <= cx + half; ++x) {
            const std::uint8_t* q = &px[((std::size_t)cy * (std::size_t)W + (std::size_t)x) * 4];
            const double l = 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2];
            if (l > lo + 0.15 * (hi - lo) && l < lo + 0.85 * (hi - lo)) ++between;
        }
        std::printf("  a lit puff half in a roof's shadow: shadowed %.1f, lit %.1f; %d pixels between them across its middle row\n", lo, hi, between);
        CHECK(hi > lo + 40.0);
        CHECK(between >= 2);
        ShadowsEnabled() = false;
    }
    if (shots) {   // smoke over the lake: before (round 14: drawn before the water, cut by its surface) and after
        auto picture = [&](bool after, const char* name) {
            fs->Screen().waterSplit = after;
            fs->Screen().particleLighting = true;
            Scene s{"smoke over the lake"};
            R15Lake(s);
            StillSmoke(s, Vec3{0.0f, 0.2f, 0.0f}, 40, 11, 0.7f, Color(0.9f, 0.9f, 0.92f, 0.45f), Vec3{3.0f, 0.5f, 2.0f})->softness = 0.6f;
            const float bg[4] = {0.45f, 0.6f, 0.8f, 1};
            StartAndShoot(r, s, 0.01f, Vec3{0.0f, 1.2f, 4.0f}, Vec3{0, 0.1f, 0}, 50.0f, 60.0f, bg, shots, name);
        };
        picture(false, "okr_r15_smoke_lake_before.png");
        picture(true, "okr_r15_smoke_lake_after.png");
    }
    r.SetDrawParticles(false);
}

// (c) Hair: a picture's strands (their fading ends kept, their brightness in the highlights) and light inside the hair.
// Round 15's two sheets (round 16's light inside the hair for lamps and traced frames shares them): a 3 m sheet on the
// ground, a 2 m one `gap` higher over its left part (Thickness 1.2 m: 30 cm steps), lit at 45 degrees toward +x by the sun
// or (`lamp`) by a spot light 5.7 m back along the same line. The lower sheet's luma where the upper's shadow falls.
double R15HairSheets(OkayRenderer& r, const Mat4& vp, const Vec3& eye, int W, int H, float gap, MeshRenderer::Shader shader, bool lamp) {
    const float black[4] = {0, 0, 0, 1};
    Scene s{"hair sheets"};
    s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
    GameObject* sun = s.CreateGameObject("Sun");
    Light* sl = sun->AddComponent<Light>();
    sl->intensity = lamp ? 0.0005f : 1.0f; sl->ambient = 0.1f; sl->castShadows = !lamp;
    sun->transform->LookAt(Vec3{1.0f, -1.0f, 0.0f});   // toward +x and down: shadows fall gap metres toward +x
    if (lamp) {
        GameObject* lg = s.CreateGameObject("Lamp");
        Light* l = lg->AddComponent<Light>();
        l->type = Light::Type::Spot; l->spotAngle = 60.0f; l->range = 12.0f; l->intensity = 3.0f;
        lg->transform->localPosition = Vec3{-3.75f, 4.0f, 0.3f};
        lg->transform->LookAt(Vec3{0.25f, 0.0f, 0.3f});
    }
    auto sheet = [&](float x, float y, float size) {
        GameObject* g = s.CreateGameObject("Sheet");
        auto* m = g->AddComponent<MeshRenderer>();
        m->mesh = Mesh::Cube(1.0f); m->color = Color(0.6f, 0.45f, 0.3f, 1.0f); m->shader = shader;
        m->roughness = 0.6f; m->thickness = 1.2f;
        g->transform->localPosition = Vec3{x, y, 0}; g->transform->localScale = Vec3{size, 0.01f, 3.0f};
    };
    sheet(0.5f, 0.0f, 3.0f);   // the lower sheet, x -1 .. 2
    if (gap > 0.0f) sheet(-1.0f, gap, 2.0f);   // the upper one, x -2 .. 0, `gap` higher
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
    std::vector<std::uint8_t> px;
    for (int k = 0; k < 4; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);   // (the traced history settles)
    return MeanAt(px, W, H, vp, Vec3{0.25f, 0.005f, 0.3f}, 3, 1);   // (in the shadow, not under the upper sheet)
}

void Round15Hair(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 15: hair: a strand picture's thin ends kept by chance under the cut-out level; light inside the hair from the sun");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    const float black[4] = {0, 0, 0, 1};
    // 1. A hair card (a plane seen from above) whose picture's alpha is `a`, Cut-Out Level 0.5: with a = 0.75 solid; with
    // a = 0.25 the hair card keeps about half its pixels (alpha / level), a Standard card none.
    {
        Image lowA(8, 8), highA(8, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) { lowA.SetPixel(x, y, Color(0.9f, 0.7f, 0.4f, 0.25f)); highA.SetPixel(x, y, Color(0.9f, 0.7f, 0.4f, 0.75f)); }
        textures::Register("@r15cardLow", lowA);
        textures::Register("@r15cardHigh", highA);
        const int W = 120, H = 120;
        const Vec3 eye{0.0f, 3.0f, 0.001f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
        auto kept = [&](MeshRenderer::Shader shader, const char* pic) {
            Scene s{"hair card"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 90.0f, 0.0f, 0.8f);
            GameObject* g = s.CreateGameObject("Card");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Plane(2.0f); m->texture = pic; m->alphaCutoff = 0.5f; m->shader = shader;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0, n = 0, on = 0;
            PixelAt(vp, Vec3{-0.6f, 0, -0.6f}, W, H, cx0, cy0);
            PixelAt(vp, Vec3{0.6f, 0, 0.6f}, W, H, cx1, cy1);
            for (int y = std::min(cy0, cy1); y <= std::max(cy0, cy1); ++y)
                for (int x = std::min(cx0, cx1); x <= std::max(cx0, cx1); ++x) {
                    const std::uint8_t* q = &px[((std::size_t)y * (std::size_t)W + (std::size_t)x) * 4];
                    ++n;
                    if (q[0] + q[1] + q[2] > 30) ++on;
                }
            return n ? (double)on / n : 0.0;
        };
        const double hairLow = kept(MeshRenderer::Shader::Hair, "@r15cardLow"), hairHigh = kept(MeshRenderer::Shader::Hair, "@r15cardHigh");
        const double stdLow = kept(MeshRenderer::Shader::Standard, "@r15cardLow"), stdHigh = kept(MeshRenderer::Shader::Standard, "@r15cardHigh");
        std::printf("  a hair card, alpha 0.25 / 0.75 under a Cut-Out Level of 0.5: hair keeps %.2f / %.2f of the pixels, Standard %.2f / %.2f\n",
                    hairLow, hairHigh, stdLow, stdHigh);
        CHECK(hairLow > 0.35 && hairLow < 0.65 && hairHigh > 0.99);
        CHECK(stdLow < 0.01 && stdHigh > 0.99);
    }
    // 2. Light inside the hair: two hair sheets, the lower one's Thickness 1.2 m (a 30 cm step: larger than the shadow
    // map's texels and bias in any earlier step's settings), the sun at 45 degrees;
    // where the upper sheet's shadow falls on the lower, the lower keeps light by how far under the upper it is.
    {
        ShadowsEnabled() = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;   // (the cascades: a traced frame has none)
        fs->Screen().softShadows = false; fs->Screen().contactShadows = false;
        const int W = 160, H = 120;
        const Vec3 eye{2.0f, 2.5f, 2.5f};
        const Mat4 vp = Mat4::Perspective(45.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0.3f, 0, 0}, Vec3{0, 1, 0});
        auto sheets = [&](float gap, MeshRenderer::Shader shader) { return R15HairSheets(r, vp, eye, W, H, gap, shader, false); };
        const double open = sheets(0.0f, MeshRenderer::Shader::Hair);
        const double nearHair = sheets(0.45f, MeshRenderer::Shader::Hair), farHair = sheets(1.8f, MeshRenderer::Shader::Hair);
        const double nearStd = sheets(0.45f, MeshRenderer::Shader::Standard), openStd = sheets(0.0f, MeshRenderer::Shader::Standard);
        std::printf("  hair sheets: the lower one in the upper's shadow %.1f with a 45 cm gap, %.1f with 1.8 m, %.1f open;"
                    " Standard %.1f / %.1f open\n", nearHair, farHair, open, nearStd, openStd);
        CHECK(nearHair > farHair + 0.25 * (open - farHair));
        CHECK(nearStd < openStd - 0.5 * (open - farHair));   // (a Standard sheet takes the shadow whole)
        ShadowsEnabled() = false;
    }
    if (shots) {   // a fringe of hair cards over a ball of hair in a low sun, before (hard cut, no light inside) and after
        const int PW = 640, PH = 400;
        Image strands(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const float strand = 0.5f + 0.5f * std::sin((float)x * 1.9f + std::sin((float)x * 0.37f) * 3.0f);
                const float a = std::max(0.0f, 1.0f - (float)y / 64.0f) * (0.55f + 0.45f * strand);
                const float c = 0.75f + 0.25f * strand;
                strands.SetPixel(x, y, Color(0.42f * c, 0.26f * c, 0.12f * c, a));
            }
        textures::Register("@r15strands", strands);
        auto picture = [&](const char* name) {
            ShadowsEnabled() = true;
            SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
            Scene s{"hair cards"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = true;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.6f; sl->ambient = 0.35f;
            sun->transform->LookAt(Vec3{-0.4f, -0.7f, -0.6f});   // from above, in front and to the right
            HairBall(s, 0.8f, Vec3{0.7f, 1.2f, 1.6f}, 32, 48, Color(0.45f, 0.27f, 0.12f, 1.0f), MeshRenderer::Shader::Hair)->thickness = 0.08f;
            for (int k = 0; k < 7; ++k) {   // a fringe of cards hanging in front of the ball, facing the camera
                GameObject* c = s.CreateGameObject("Card");
                auto* cm = c->AddComponent<MeshRenderer>();
                Mesh card;   // a 0.3 x 0.45 m card in the x-y plane, the picture once across it (its fading ends down)
                card.vertices = {{-0.15f, 0.225f, 0}, {0.15f, 0.225f, 0}, {0.15f, -0.225f, 0}, {-0.15f, -0.225f, 0}};
                card.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                card.triangles = {0, 2, 1, 0, 3, 2};
                cm->mesh = card; cm->texture = "@r15strands"; cm->alphaCutoff = 0.5f;
                cm->shader = MeshRenderer::Shader::Hair; cm->roughness = 0.35f; cm->thickness = 0.08f; cm->anisotropyRotation = 90.0f;
                c->transform->localPosition = Vec3{-0.36f + 0.12f * (float)k, 0.62f - 0.03f * (float)(k % 2), 0.5f + 0.01f * (float)k};
            }
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            fs->Screen().antiAliasing = AntiAliasing::Temporal;
            const Vec3 pe{0.0f, 0.7f, 1.9f};
            const Mat4 pvp = Mat4::Perspective(40.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(pe, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            const float bg[4] = {0.3f, 0.32f, 0.36f, 1};
            PictureShot(r, s, pvp, pe, PW, PH, bg, 16, shots, name);
            fs->Screen().antiAliasing = AntiAliasing::Off;
            ShadowsEnabled() = false;
        };
        picture(std::getenv("OKAY_R15_BEFORE") ? "okr_r15_hair_before.png" : "okr_r15_hair_after.png");
    }
}

// (d) A terrain cliff's side projections bend by the layers' normal pictures.
void Round15Cliff(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 15: a terrain cliff shows its layer's normal picture across its face (the side projections)");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false; fs->Screen().terrainLayers = true; fs->Screen().terrainCliffs = true;
    ShadowsEnabled() = false;
    Image ridges(16, 16);   // round 14's ridges: the normal tilted 45 degrees toward -x on the left half, +x on the right
    const float t45 = 0.5f * 0.70710678f;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) ridges.SetPixel(x, y, Color(x < 8 ? 0.5f - t45 : 0.5f + t45, 0.5f, 0.5f + t45, 1.0f));
    textures::Register("@r15ridges", ridges);
    const int W = 200, H = 120;
    const Vec3 eye{-3.0f, 1.5f, 0.3f}, at{0.0f, 1.5f, 0.3f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
    auto cliff = [&](bool normals) {
        Scene s{"cliff"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 30.0f, 150.0f, 0.9f);
        GameObject* g = s.CreateGameObject("Terrain");
        g->AddComponent<MeshRenderer>();
        auto* t = g->AddComponent<Terrain>();
        t->size = 8.0f; t->Resize(16); t->splatResolution = 64;
        TerrainLayer a; a.tint = Color(0.6f, 0.6f, 0.6f, 1.0f); a.tiling = 16.0f;
        if (normals) a.normalMap = "@r15ridges";
        t->AddLayer(a);
        for (int z = 0; z < t->Dim(); ++z)
            for (int x = t->Dim() / 2; x < t->Dim(); ++x) t->SetHeight(x, z, 3.0f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        std::vector<std::uint8_t> px;
        const float black[4] = {0, 0, 0, 1};
        for (int k = 0; k < 3; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);   // (the tiles fill on the first)
        return px;
    };
    // Along a row across the face (world z changing), the luma's spread: the ridges run across z there.
    auto rowSpread = [&](const std::vector<std::uint8_t>& px) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        PixelAt(vp, Vec3{-0.25f, 1.5f, -1.2f}, W, H, x0, y0);
        PixelAt(vp, Vec3{-0.25f, 1.5f, 1.8f}, W, H, x1, y1);
        (void)y1;
        return LumaSpreadIn(px, W, H, x0, x1, y0, y0);
    };
    const double with = rowSpread(cliff(true)), without = rowSpread(cliff(false));
    std::printf("  a 3 m cliff with a ridged normal picture: luma spread across its face %.1f with it, %.1f without\n", with, without);
    CHECK(with > without + 5.0);
    (void)shots;
}

// (e) The bounced light's history restarts when it was not drawn in the view's last frame.
void Round15GiHistory(OkayRenderer& r, const char* shots) {
    (void)shots;
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 15: the bounced light's history restarts after frames without it (no old scene's bounce comes back)");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
    fs->Screen().screenGi.halfSize = true; fs->Screen().screenGi.history = 0.85f;
    const int W = 200, H = 120;
    const Vec3 eye{2.5f, 1.6f, 3.5f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 60.0f) * Mat4::LookAt(eye, Vec3{0.6f, 0.2f, 0.0f}, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    Scene red{"red bounce"}, green{"green bounce"};
    R13BounceScene(red, Color(0.9f, 0.1f, 0.1f, 1.0f));
    R13BounceScene(green, Color(0.1f, 0.9f, 0.1f, 1.0f));
    // `redFirst`: 12 frames of the red wall with the bounce; then 2 of the green wall without it, then 1 with it.
    auto run = [&](bool redFirst, SceneRenderer::Stats* st) {
        fs->RestartHistory();
        for (int k = 0; k < 12; ++k) { fs->Screen().screenGi.on = redFirst; r.RenderScene(redFirst ? red : green, vp, eye, W, H, black); }
        fs->Screen().screenGi.on = false;
        for (int k = 0; k < 2; ++k) r.RenderScene(green, vp, eye, W, H, black);
        fs->Screen().screenGi.on = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r.RenderScene(green, vp, eye, W, H, black), W, H);
        if (st) *st = fs->LastStats();
        return px;
    };
    SceneRenderer::Stats st{};
    const std::vector<std::uint8_t> after = run(true, &st), fresh = run(false, nullptr);
    const Vec3 nearPt{0.25f, 0.0f, 0.6f};
    auto rg = [&](const std::vector<std::uint8_t>& px) { return MeanAt(px, W, H, vp, nearPt, 0, 2) - MeanAt(px, W, H, vp, nearPt, 1, 2); };
    std::printf("  the floor by the green wall, red minus green: after a red wall's bounce and two frames without it %.1f,"
                " never red %.1f; history restarted %d\n", rg(after), rg(fresh), (int)st.screenGiRestart);
    CHECK(st.screenGiRestart);
    CHECK(std::fabs(rg(after) - rg(fresh)) < 1.0);   // (the neighbourhood clamp keeps most of an old bounce out anyway)
    r.RenderScene(green, vp, eye, W, H, black);   // the next frame with it: the history kept
    std::printf("    the next frame: history restarted %d\n", (int)fs->LastStats().screenGiRestart);
    CHECK(!fs->LastStats().screenGiRestart && fs->LastStats().screenGi);
}

void Round15(OkayRenderer& r, const char* shots) {
    Round15WaterSplit(r, shots);
    Round15Particles(r, shots);
    Round15Hair(r, shots);
    Round15Cliff(r, shots);
    Round15GiHistory(r, shots);
}


// ---- Round 16 (docs/rendering/okay_renderer.md "Round 16"). Each part sets the settings it needs and puts them back;
// with OKAY_TEST_ROUND16_ONLY set main runs only these, right after starting the renderer. ----

// Round 16: the ray-traced passes on after FollowSettingsNow (its quality level may have them off): the switch through its
// environment variable for that one call, the reflections' own setting. R11Keep puts RayTracing() back.
void R16RaysOn(SceneRenderer* fs) {
    PutEnv("OKAY_RAYTRACING", "1");
    fs->FollowSettingsNow();
    PutEnv("OKAY_RAYTRACING", nullptr);
    SceneRenderer::RayTracing() = true;
    SceneRenderer::RayTracedReflections() = true;
}

// (a) The ray-traced hits blend a Terrain's painted layers (raytrace.okayshader's layer block), not only its baked picture.
void Round16TerrainRays(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 16: the ray-traced reflection of a painted terrain shows its layers per hit, and a repaint reaches the rays");
    R11Keep keep(fs);
    R16RaysOn(fs);
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    fs->Screen().terrainLayers = true;
    SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
    // A 16 x 16 checker (8 x 8 texel blocks), 128 repeats over a 32 m terrain: 12.5 cm blocks; the 64-texel bake (50 cm a
    // texel) cannot hold them.
    Image checker(16, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            checker.SetPixel(x, y, ((x / 8) + (y / 8)) % 2 == 0 ? Color(0.95f, 0.95f, 0.95f, 1.0f) : Color(0.05f, 0.05f, 0.05f, 1.0f));
    textures::Register("@r16checker", checker);
    // A periscope: the camera looks level at a mirror turned 45 degrees down, which shows the ground right under it.
    Scene s{"terrain in the rays"};
    s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
    R13Sun(s, 90.0f, 0.0f, 0.6f);
    GameObject* g = s.CreateGameObject("Terrain");
    g->AddComponent<MeshRenderer>();
    auto* t = g->AddComponent<Terrain>();
    t->size = 32.0f; t->Resize(16); t->splatResolution = 64;
    TerrainLayer a; a.texture = "@r16checker"; a.tiling = 128.0f;
    TerrainLayer b; b.tint = Color(0.2f, 0.3f, 0.9f, 1.0f);
    t->AddLayer(a); t->AddLayer(b);
    t->FillLayer(0);
    GameObject* m = s.CreateGameObject("Mirror");
    auto* mm = m->AddComponent<MeshRenderer>();
    mm->mesh = Mesh::Cube(1.0f); mm->color = Color::FromBytes(230, 230, 230);
    mm->metallic = 1.0f; mm->specular = 1.0f; mm->shininess = 2000.0f; mm->castShadows = false;
    m->transform->localPosition = Vec3{0.0f, 1.0f, -2.0f};
    m->transform->localScale = Vec3{2.0f, 0.04f, 2.0f};
    m->transform->localRotation = Quat::Euler(-45.0f, 0.0f, 0.0f);
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 1.0f, 0.5f}, at{0.0f, 1.0f, -2.0f};
    const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    auto frames = [&](int n, const Mat4& v, const Vec3& e, int w, int h) {
        std::vector<std::uint8_t> px;
        for (int k = 0; k < n; ++k) px = rhitest::Bytes(r.RenderScene(s, v, e, w, h, black), w, h);
        return px;
    };
    fs->Screen().rayTerrainLayers = false;
    const std::vector<std::uint8_t> bakeOnly = frames(6, vp, eye, W, H);
    fs->Screen().rayTerrainLayers = true;
    const std::vector<std::uint8_t> layered = frames(6, vp, eye, W, H);
    const SceneRenderer::Stats st = fs->LastStats();
    const double sBake = LumaSpread(bakeOnly, W, H, vp, at, 10), sLayer = LumaSpread(layered, W, H, vp, at, 10);
    std::printf("  traced %s, terrains with layers in the rays %u; in the mirror: luma spread %.1f with the layers per hit, %.1f"
                " with the baked picture (mean luma %.1f / %.1f)\n", st.rayTraced ? "yes" : "no", st.rtTerrainLayers, sLayer, sBake,
                MeanAt(layered, W, H, vp, at, 3, 10), MeanAt(bakeOnly, W, H, vp, at, 3, 10));
    CHECK(st.rayTraced && st.rtTerrainLayers == 1);
    CHECK(sLayer > 25.0 && sBake < 10.0);
    // The whole terrain painted blue (a brush stroke's PublishSplat: the weights picture's serial moves): the rays see it.
    t->FillLayer(1); t->Apply();
    const std::vector<std::uint8_t> blue = frames(6, vp, eye, W, H);
    const double bR = MeanAt(blue, W, H, vp, at, 0, 10), bB = MeanAt(blue, W, H, vp, at, 2, 10);
    std::printf("  painted blue: the mirror's red %.1f, blue %.1f (before %.1f / %.1f)\n", bR, bB, MeanAt(layered, W, H, vp, at, 0, 10),
                MeanAt(layered, W, H, vp, at, 2, 10));
    CHECK(bB > bR + 30.0);
    if (shots) {
        t->FillLayer(0); t->Apply();
        const int PW = 640, PH = 400;
        const Mat4 pvp = Mat4::Perspective(40.0f, (float)PW / PH, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
        for (int on = 0; on < 2; ++on) {
            fs->Screen().rayTerrainLayers = on != 0;
            PictureShot(r, s, pvp, eye, PW, PH, black, 6, shots, on ? "okr_r16_terrain_rays_after.png" : "okr_r16_terrain_rays_before.png");
        }
    }
}

// A lit puff (round 15's R15Puff, taking the scene's light and its shadows).
ParticleSystem* R16LitPuff(Scene& s, const Vec3& at, float size) {
    ParticleSystem* ps = R15Puff(s, at, size, Color(1.0f, 1.0f, 1.0f, 1.0f));
    ps->lighting = 1.0f; ps->receiveShadows = true; ps->castShadows = false;
    return ps;
}

// (b) Particles: per-pixel light inside a large puff, a lamp's shadow, the clouds' shadow, collisions with what is seen.
void Round16Particles(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 16: particles lit per pixel, in a lamp's and the clouds' shadow, and bouncing off what the camera sees");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    fs->Screen().particleLighting = true;
    SceneRenderer::RayTracing() = false;   // (the lamps' shadow tiles: a lamp the rays trace has none)
    r.SetDrawParticles(true);
    const int W = 200, H = 120;
    const float black[4] = {0, 0, 0, 1};
    const Vec3 eye{0.0f, 1.0f, 4.0f}, at{0.0f, 1.0f, 0.0f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
    const float dim[2] = {3.0f, 4.0f};
    // 1. A 3 m puff with a small point light 0.4 m in front of its middle (reach 1 m): every corner is out of its reach.
    {
        Scene s{"puff lit per pixel"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        ShadowTestLights(s, 2, 0.0f, dim, 60.0f, Vec3{0.0f, 1.0f, 0.4f});
        for (Light* l : s.FindObjectsOfType<Light>()) if (l->type == Light::Type::Point) { l->range = 1.0f; l->castShadows = false; }
        R16LitPuff(s, at, 3.0f);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        ShadowsEnabled() = false;
        const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        const double mid = MeanAt(px, W, H, vp, at, 3, 2), side = MeanAt(px, W, H, vp, Vec3{0.6f, 1.0f, 0.0f}, 3, 2);
        std::printf("  a 3 m puff, a lamp 0.4 m in front of its middle (reach 1 m): luma %.1f in the middle, %.1f 0.6 m aside\n", mid, side);
        CHECK(mid > side + 30.0);
        if (shots) PictureShot(r, s, Mat4::Perspective(50.0f, 1.6f, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0}), eye, 640, 400,
                               black, 2, shots, "okr_r16_puff_lamp.png");
    }
    // 2. A spot light 2.2 m above a 3 m puff, a board between them over the puff's left half: that half is in the lamp's shadow.
    {
        Scene s{"puff in a lamp's shadow"};
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        ShadowTestLights(s, 1, 0.0f, dim, 70.0f, Vec3{0.0f, 3.2f, 0.0f});
        GameObject* bd = s.CreateGameObject("Board");
        auto* bm = bd->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Cube(1.0f); bm->color = Color(0.5f, 0.5f, 0.5f, 1.0f);
        bd->transform->localPosition = Vec3{-1.0f, 2.4f, 0.0f}; bd->transform->localScale = Vec3{2.0f, 0.05f, 3.0f};
        R16LitPuff(s, at, 3.0f);   // (its four shadow points a quarter of its half size apart: 0.375 m)
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        ShadowsEnabled() = true;
        const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
        const SceneRenderer::Stats st = fs->LastStats();
        const double left = MeanAt(px, W, H, vp, Vec3{-0.6f, 1.0f, 0.0f}, 3, 2), right = MeanAt(px, W, H, vp, Vec3{0.6f, 1.0f, 0.0f}, 3, 2);
        std::printf("  a puff under a spot light, a board over its left half: luma left %.1f, right %.1f; batches with the lamps'"
                    " shadows %u (traced %s, lamp shadow tiles %u)\n", left, right, st.particlesLampShadowed, st.rayTraced ? "yes" : "no",
                    st.localShadowTiles);
        CHECK(st.particlesLampShadowed >= 1);
        CHECK(right > left + 20.0);
        if (shots) PictureShot(r, s, Mat4::Perspective(50.0f, 1.6f, 0.05f, 100.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0}), eye, 640, 400,
                               black, 2, shots, "okr_r16_puff_spot_shadow.png");
    }
    // 3. Under a full cloud cover the sun on a puff is dimmed by the clouds' shadow (as on the ground). Seven puffs 4 m apart
    //    along x: none may get brighter, and the most shaded one must lose a clear share of its light.
    //    The sky's clock is pinned (as the physical sky's step does): unpinned, the clouds drift with the wind for as long as the
    //    test has run before this step, and the shadow map's square here is 8 km over 128 texels, so all seven puffs read the
    //    same one or two texels of it; in a gap there every puff kept exactly 1.00 of its light (WARP, run 48899896587).
    {
        const double clockWas = fs->Screen().sky.clockSeconds;
        fs->Screen().sky.clockSeconds = 0.0;   // pinned: the same clouds on every run and every backend
        fs->Screen().sky.atmosphere = true; fs->Screen().sky.clouds = true;
        const Vec3 e3{0.0f, 1.0f, 16.0f};
        const Mat4 v3 = Mat4::Perspective(90.0f, (float)W / H, 0.05f, 200.0f) * Mat4::LookAt(e3, at, Vec3{0, 1, 0});
        double luma[2][7] = {};
        SceneRenderer::Stats st{};
        for (int on = 0; on < 2; ++on) {
            fs->Screen().sky.cloudShadows = on != 0;
            Scene s{"puffs under clouds"};
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>()->ambient = 0.05f;
            sun->transform->localRotation = Quat::Euler(60.0f, 90.0f, 0.0f);
            auto& rs = s.renderSettings;
            rs.skybox = true; rs.skyMode = Scene::RenderSettings::SkyProcedural; rs.tonemap = false;
            rs.cloudCover = 1.0f; rs.cloudDensity = 1.0f; rs.cloudSpeed = 0.0f;
            for (int k = 0; k < 7; ++k) R16LitPuff(s, Vec3{(float)(k - 3) * 4.0f, 1.0f, 0.0f}, 2.0f);
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const std::vector<std::uint8_t> px = TwoFrames(r, s, v3, e3, W, H, black);
            if (on) st = fs->LastStats();
            for (int k = 0; k < 7; ++k) luma[on][k] = MeanAt(px, W, H, v3, Vec3{(float)(k - 3) * 4.0f, 1.0f, 0.0f}, 3, 1);
            if (on) {   // what the particles read: the clouds' shadow map (its middle texel: the puffs are near the square's middle)
                SkyPhysical* ph = fs->SkyPasses().Parts();
                std::vector<std::uint8_t> sh;
                int shSize = 0;
                if (ph && ph->clouds.DebugReadShadow(sh, shSize) && shSize > 0) {
                    const float* rc = ph->clouds.ShadowRect();
                    double sum = 0.0;
                    for (std::size_t i = 0; i < sh.size(); i += 4) sum += sh[i];
                    std::printf("   the clouds' shadow map: middle %u, mean %.1f of 255; its square x %.0f z %.0f side %.0f\n",
                                (unsigned)sh[((std::size_t)(shSize / 2) * shSize + shSize / 2) * 4u], sum / (double)(sh.size() / 4),
                                rc[0], rc[1], rc[2]);
                }
            }
        }
        double most = 1.0, least = 0.0;
        for (int k = 0; k < 7; ++k) {
            const double ratio = luma[1][k] / std::max(luma[0][k], 1.0);
            most = std::min(most, ratio); least = std::max(least, ratio);
        }
        std::printf("  seven puffs under a full cloud cover: with the clouds' shadow they keep %.2f to %.2f of their light (batches %u)\n",
                    most, least, st.particlesCloudShadowed);
        std::printf("   their luma without / with the clouds' shadow:");
        for (int k = 0; k < 7; ++k) std::printf(" %.1f/%.1f", luma[0][k], luma[1][k]);
        std::printf("\n");
        CHECK(st.clouds && st.particlesCloudShadowed >= 1);
        CHECK(most < 0.85 && least < 1.02);
        fs->Screen().sky.atmosphere = false; fs->Screen().sky.clouds = false;
        fs->Screen().sky.clockSeconds = clockWas;
    }
    // 4. Sparks falling onto a slab the camera sees (no Terrain, the plane far below): with "Collide with What the Camera
    //    Sees" they come to rest on it, without it they fall through to the plane.
    {
        int onSlab[2] = {0, 0}, alive[2] = {0, 0};
        std::uint64_t hits = 0;
        std::uint32_t pictures = 0;
        for (int seen = 0; seen < 2; ++seen) {
            Scene s{"sparks on a slab"};
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            R13Sun(s, 60.0f, 20.0f, 0.6f);
            GameObject* sl = s.CreateGameObject("Slab");
            auto* sm = sl->AddComponent<MeshRenderer>();
            sm->mesh = Mesh::Cube(1.0f); sm->color = Color(0.6f, 0.6f, 0.6f, 1.0f);
            sl->transform->localScale = Vec3{3.0f, 0.2f, 3.0f};   // its top at y = 0.1
            GameObject* go = s.CreateGameObject("Sparks");
            go->transform->localPosition = Vec3{0.0f, 2.0f, 0.0f};
            auto* ps = go->AddComponent<ParticleSystem>();
            ps->emissionRate = 0.0f; ps->burstCount = 40; ps->startLifetime = 100.0f; ps->startSize = 0.05f;
            ps->startVelocity = Vec3{0.0f, -1.0f, 0.0f}; ps->velocityRandom = 0.6f; ps->windInfluence = 0.0f;
            ps->collision = true; ps->collisionY = -5.0f; ps->bounce = 0.0f; ps->collisionFriction = 1.0f;
            ps->collideSeen = seen != 0;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 e2{0.0f, 3.0f, 4.0f};
            const Mat4 v2 = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(e2, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            for (int f = 0; f < 45; ++f) {
                s.Update(1.0f / 30.0f);
                r.RenderScene(s, v2, e2, W, H, black);
                pictures += seen ? fs->LastStats().particleSeenDepth : 0u;
            }
            for (const auto& p : ps->Particles()) {
                if (!p.alive) continue;
                ++alive[seen];
                if (p.position.y > -0.1f && p.position.y < 0.4f && std::fabs(p.position.x) < 1.5f && std::fabs(p.position.z) < 1.5f) ++onSlab[seen];
            }
            if (seen) hits = ps->SeenHits();
        }
        std::printf("  40 sparks onto a slab: %d of %d on it without, %d of %d with \"Collide with What the Camera Sees\""
                    " (%llu put back; %u pictures arrived)\n", onSlab[0], alive[0], onSlab[1], alive[1], (unsigned long long)hits, pictures);
        CHECK(onSlab[0] == 0 && alive[1] > 0 && onSlab[1] >= alive[1] * 8 / 10);
        CHECK(pictures >= 10 && hits > 0);
    }
    r.SetDrawParticles(false);
}

// (c) Light inside hair for lamps (their shadow tiles) and in ray-traced frames (the sun's and the lamps' traced rays).
void Round16Hair(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 16: light inside the hair also from a lamp's shadow tile and from the traced sun and lamp");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false; fs->Screen().softShadows = false;
    ShadowsEnabled() = true;
    SceneRenderer::RayTracedGI() = false;
    R16RaysOn(fs);
    MeasuringFrame(fs);
    fs->Screen().ao = false; fs->Screen().softShadows = false;
    const int W = 160, H = 120;
    const Vec3 eye{2.0f, 2.5f, 2.5f};
    const Mat4 vp = Mat4::Perspective(45.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0.3f, 0, 0}, Vec3{0, 1, 0});
    struct Way { const char* name; bool traced, lamp; };
    const Way ways[3] = {{"a lamp's shadow tile", false, true}, {"the traced sun", true, false}, {"a traced lamp", true, true}};
    for (const Way& w : ways) {
        SceneRenderer::RayTracing() = w.traced;
        auto sheets = [&](float gap, MeshRenderer::Shader shader) { return R15HairSheets(r, vp, eye, W, H, gap, shader, w.lamp); };
        const double open = sheets(0.0f, MeshRenderer::Shader::Hair);
        const double nearHair = sheets(0.45f, MeshRenderer::Shader::Hair), farHair = sheets(1.8f, MeshRenderer::Shader::Hair);
        const double nearStd = sheets(0.45f, MeshRenderer::Shader::Standard), openStd = sheets(0.0f, MeshRenderer::Shader::Standard);
        const SceneRenderer::Stats st = fs->LastStats();
        std::printf("  hair sheets, %s (traced %s, traced lamps %u): the lower one in the upper's shadow %.1f with a 45 cm gap,"
                    " %.1f with 1.8 m, %.1f open; Standard %.1f / %.1f open\n", w.name, st.rayTraced ? "yes" : "no", st.rtLocalLights,
                    nearHair, farHair, open, nearStd, openStd);
        CHECK(st.rayTraced == w.traced && (!w.traced || !w.lamp || st.rtLocalLights >= 1));
        CHECK(nearHair > farHair + 0.2 * (open - farHair));
        CHECK(nearStd < openStd - 0.5 * (open - farHair));
    }
    (void)shots;
}

// (d) Two waters at different levels in one frame, and the panes split by them also without "See-through in any order".
void Round16Waters(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 16: see-through things split by two waters at different levels, also with \"See-through in any order\" off");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    const WaterOnForStep waterOn;
    const int W = 200, H = 120;
    const Vec3 eye{0.5f, 6.0f, 6.0f};   // (nearer the right water: round 15's one level would be its)
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    // A low pond on the left (level 0) with a red pane 0.5 m above it; a high pond on the right (level 1.5) with a red pane
    // 0.5 m under its surface.
    const Vec3 aboveLow{-3.0f, 0.5f, 0.0f}, underHigh{3.0f, 1.0f, 0.0f};
    auto build = [&](Scene& s) {
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        R13Sun(s, 70.0f, 20.0f, 0.5f);
        R15Water(s, Vec3{-3.0f, 0.0f, 0.0f}, 4.0f);
        R15Water(s, Vec3{3.0f, 1.5f, 0.0f}, 4.0f);
        R15Box(s, Color(1.0f, 0.0f, 0.0f, 0.6f), aboveLow, Vec3{1.5f, 0.02f, 1.5f}, 0.0f);
        R15Box(s, Color(1.0f, 0.0f, 0.0f, 0.6f), underHigh, Vec3{1.5f, 0.02f, 1.5f}, 0.0f);
        s.Start(); s.Update(0.01f); ApplySceneLight(s);
    };
    auto rg = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return MeanAt(px, W, H, vp, p, 0, 2) - MeanAt(px, W, H, vp, p, 1, 2); };
    for (int anyOrder = 1; anyOrder >= 0; --anyOrder) {
        fs->Screen().blendedTransparency = anyOrder != 0;
        double above[2], under[2];
        SceneRenderer::Stats st{};
        for (int split = 0; split < 2; ++split) {
            fs->Screen().waterSplit = split != 0;
            Scene s{"two ponds"};
            build(s);
            const std::vector<std::uint8_t> px = TwoFrames(r, s, vp, eye, W, H, black);
            if (split) st = fs->LastStats();
            above[split] = rg(px, aboveLow); under[split] = rg(px, underHigh);
        }
        std::printf("  %s: red minus green on the pane above the low pond %.1f split, %.1f not; under the high pond's surface %.1f / %.1f"
                    " (waters in the split %u, panes split without the sums %u)\n", anyOrder ? "in any order" : "sorted", above[1],
                    above[0], under[1], under[0], st.waterSplitWaters, st.waterSplitPanes);
        CHECK(st.waterSplit && st.waterSplitWaters == 2 && st.waterItems == 2);
        CHECK(st.waterSplitPanes == (anyOrder ? 0u : 2u));
        CHECK(above[1] > 60.0 && above[1] > above[0] + 30.0);   // over its water, not under it
        CHECK(under[1] < above[1] - 30.0);                       // under its water's surface: seen through it
    }
    if (shots) {
        const int PW = 640, PH = 400;
        const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
        fs->Screen().blendedTransparency = false;
        for (int split = 0; split < 2; ++split) {
            fs->Screen().waterSplit = split != 0;
            Scene s{"two ponds"};
            build(s);
            PictureShot(r, s, pvp, eye, PW, PH, black, 2, shots, split ? "okr_r16_ponds_after.png" : "okr_r16_ponds_before.png");
        }
    }
}

// (e) A glowing object's light has the object's size and shape (a neon tube lights the floor along its length).
void Round16Glow(OkayRenderer& r, const char* shots) {
    SceneRenderer* fs = r.Scene3D();
    if (!fs) return;
    TEST_STEP("round 16: a glowing tube lights the floor along its whole length, from its middle, not as a pinpoint at its pivot");
    R11Keep keep(fs);
    fs->FollowSettingsNow();
    MeasuringFrame(fs);
    fs->Screen().ao = false;
    ShadowsEnabled() = false;
    const int W = 200, H = 120;
    const Vec3 eye{0.0f, 3.0f, 3.5f};
    const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    const float black[4] = {0, 0, 0, 1};
    auto scene = [&](Scene& s, bool sized) {
        s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
        GameObject* sun = s.CreateGameObject("Sun");
        Light* sl = sun->AddComponent<Light>();
        sl->intensity = 0.0005f; sl->ambient = 0.05f;
        LitBox(s, "Floor", Color(0.8f, 0.8f, 0.8f, 1.0f), Vec3{0.0f, -0.05f, 0.0f}, Vec3{8.0f, 0.1f, 8.0f});
        MeshRenderer* tm = LitBox(s, "Neon", Color(0.2f, 0.9f, 1.0f, 1.0f), Vec3{0.0f, 0.4f, 0.0f}, Vec3{3.0f, 0.08f, 0.08f});
        tm->emissive = Color(0.4f, 1.8f, 2.0f, 1.0f); tm->glowLightRange = 2.5f; tm->castShadows = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        if (!sized)   // round 15's lamp: a pinpoint at the pivot
            for (LightSample& l : SceneLights::List())
                if (l.range == 2.5f) { l.sourceRadius = 0.0f; l.sourceHalfLength = 0.0f; }
    };
    double mid[2], end[2];
    for (int sized = 0; sized < 2; ++sized) {
        Scene s{"neon"};
        scene(s, sized != 0);
        // (ApplySceneLight runs once here; RenderScene draws with the list as it is.)
        const std::vector<std::uint8_t> px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, black), W, H);
        mid[sized] = MeanAt(px, W, H, vp, Vec3{0.0f, 0.0f, 0.3f}, 3, 2);
        end[sized] = MeanAt(px, W, H, vp, Vec3{1.0f, 0.0f, 0.3f}, 3, 2);
    }
    std::printf("  a 3 m glowing tube 0.4 m over the floor: the floor under its middle / 1 m along %.1f / %.1f as a tube,"
                " %.1f / %.1f as a point\n", mid[1], end[1], mid[0], end[0]);
    CHECK(end[1] > 0.6 * mid[1] && end[0] < 0.5 * mid[0]);
    if (shots) {
        const int PW = 640, PH = 400;
        const Mat4 pvp = Mat4::Perspective(50.0f, (float)PW / PH, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        for (int sized = 0; sized < 2; ++sized) {
            Scene s{"neon"};
            scene(s, sized != 0);
            std::vector<std::uint8_t> px = rhitest::Bytes(r.RenderScene(s, pvp, eye, PW, PH, black), PW, PH);
            SaveRound13Shot(shots, sized ? "okr_r16_neon_after.png" : "okr_r16_neon_before.png", px, PW, PH);
        }
    }
}

void Round16(OkayRenderer& r, const char* shots) {
    Round16TerrainRays(r, shots);
    Round16Particles(r, shots);
    Round16Hair(r, shots);
    Round16Waters(r, shots);
    Round16Glow(r, shots);
}

// ---- The default look (owner, 2026-12-14: "fix the renderer": a model in sunlight cast no visible shadow on the ground).
// The editor's New 3D Scene (EditorState::NewScene3D: a 60 m ground plane, a rounded cube and a sphere standing on it, a
// warm sun 48 degrees up, the sky gradient, light fog), seen from the Scene view's orbit camera, drawn with the switches the
// renderer starts with (no test reductions): ray-traced sun shadows where the device can trace, the shadow maps otherwise.
// The ground where each shape's shadow falls (the shape's centre carried along the sunlight to y = 0) must be clearly darker
// than open ground beside it. With OKAY_TEST_SHOTS the pictures are saved as default_look_*.png. ----
struct DefaultLookScene {
    Scene s{"default look"};
    GameObject* sun = nullptr;
    Vec3 cube{-1.1f, 0.5f, 0.0f}, ball{0.9f, 0.55f, 0.4f};
    DefaultLookScene() {
        GameObject* ground = s.CreateGameObject("Ground");
        auto* gm = ground->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Plane(60.0f);
        gm->color = Color::FromBytes(150, 154, 150);
        gm->specular = 0.05f; gm->shininess = 16.0f; gm->groundShadow = false;
        GameObject* c = s.CreateGameObject("Cube");
        auto* cm = c->AddComponent<MeshRenderer>();
        cm->mesh = Mesh::RoundedBox();
        cm->color = Color::FromBytes(196, 128, 96);
        cm->specular = 0.3f; cm->shininess = 40.0f;
        c->transform->localPosition = cube;
        GameObject* b = s.CreateGameObject("Sphere");
        auto* bm = b->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Sphere(0.5f, 24, 32);
        bm->color = Color::FromBytes(150, 165, 190);
        bm->specular = 0.7f; bm->shininess = 90.0f; bm->metallic = 0.35f; bm->reflectivity = 0.25f;
        b->transform->localPosition = ball;
        b->transform->localScale = Vec3{1.1f, 1.1f, 1.1f};
        sun = ApplyDefaultSceneLighting(s)->gameObject;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
    }
    // Where the shadow of the shape whose centre is `at` falls on the ground.
    Vec3 ShadowOf(const Vec3& at) const {
        const Vec3 d = sun->transform->Forward().Normalized();
        const float t = d.y < -1e-3f ? at.y / -d.y : 0.0f;
        return Vec3{at.x + d.x * t, 0.0f, at.z + d.z * t};
    }
};

// The Scene view's orbit camera as the editor starts (yaw 35, pitch 22) around `target` at `dist`, 60 degrees.
void DefaultLookView(int W, int H, const Vec3& target, float dist, Mat4& vp, Vec3& eye) {
    const float yr = 35.0f * Mathf::Deg2Rad, pr = 22.0f * Mathf::Deg2Rad;
    eye = target + Vec3{std::cos(pr) * std::sin(yr), std::sin(pr), std::cos(pr) * std::cos(yr)} * dist;
    vp = Mat4::Perspective(60.0f, (float)W / (float)H, 0.1f, 1000.0f) * Mat4::LookAt(eye, target, Vec3{0, 1, 0});
}

void DefaultLook(OkayRenderer& r, const char* shots) {
    TEST_STEP("the default look: the editor's new 3D scene with the starting switches shows the sun's shadows on the ground");
    SceneRenderer* sc = r.Scene3D();
    if (!sc) { std::printf("  (no scene renderer)\n"); return; }
    // The switches a new renderer starts with, whatever the steps before left (put back at the end). The camera effects
    // stay as they are: late in a long run llvmpipe could not make their new targets, and the renderer fell back.
    const SceneRenderer::ScreenSettings keepScreen = sc->Screen();
    const bool keepGi = SceneRenderer::RayTracedGI(), keepShadows = ShadowsEnabled();
    auto restore = [&]() {
        SceneRenderer::RayTracedGI() = keepGi; ShadowsEnabled() = keepShadows;
        if (!r.FellBack()) sc->Screen() = keepScreen;   // (after a fall back the GPU scene renderer is gone)
    };
    {
        SceneRenderer::ScreenSettings fresh;
        fresh.camera = sc->Screen().camera;
        sc->Screen() = fresh;
    }
    ShadowsEnabled() = true;
    const bool canTrace = r.GetDevice()->GetComputeCaps().compute && sc->RayTracingReady();
    const int W = 640, H = 400;
    const float bg[4] = {0, 0, 0, 0};
    DefaultLookScene d;
    Mat4 vp; Vec3 eye;
    DefaultLookView(W, H, Vec3{0, 0.5f, 0}, 7.0f, vp, eye);
    for (int pass = 0; pass < 2; ++pass) {
        const bool traced = pass == 0;
        if (traced && !canTrace) { std::printf("  (no ray tracing here: the traced pass not run)\n"); continue; }
        const bool keepRt = SceneRenderer::RayTracing();
        SceneRenderer::RayTracing() = traced;
        std::vector<std::uint8_t> px;
        for (int k = 0; k < 4; ++k) px = rhitest::Bytes(r.RenderScene(d.s, vp, eye, W, H, bg, nullptr, 4), W, H);
        CHECK(!r.FellBack());
        if (r.FellBack()) { SceneRenderer::RayTracing() = keepRt; restore(); return; }
        const okr::FrameStats st = r.GetDevice()->LastFrame();
        const double ms = FrameMs(r, d.s, vp, eye, W, H, 4);
        SceneRenderer::RayTracing() = keepRt;
        const char* name = traced ? "default_look_traced.png" : "default_look_maps.png";
        SaveRound13Shot(shots, name, px, W, H);
        // Each shape's shadow against open sunlit ground in front of the shapes, right of the sphere (the shadows fall to
        // the left, away from the sun behind on the right).
        const Vec3 open{2.2f, 0.0f, 1.2f};
        for (int k = 0; k < 2; ++k) {
            // (a point 0.3 m above the centre, still inside the shape: its shadow lies clear of the shape in this view)
            const Vec3 at = (k == 0 ? d.cube : d.ball) + Vec3{0.0f, 0.3f, 0.0f};
            const Vec3 sh = d.ShadowOf(at);
            const double inShadow = MeanAt(px, W, H, vp, sh, 3, 2), lit = MeanAt(px, W, H, vp, open, 3, 2);
            std::printf("  %s, the %s: ground in its shadow %.1f, open ground %.1f (%.0f%% of it)\n", traced ? "traced" : "shadow maps",
                        k == 0 ? "cube" : "sphere", inShadow, lit, lit > 0.0 ? 100.0 * inShadow / lit : 0.0);
            CHECK(lit > 60.0);                      // the sunlit ground is lit
            CHECK(inShadow < lit * 0.75);           // the shadow reads: at least a quarter darker than open ground
        }
        std::printf("  %s: %.1f ms a frame at %d x %d (4 samples asked), %u draws, %u views\n", traced ? "traced" : "shadow maps",
                    ms, W, H, st.draws, st.views);
    }
    restore();
}

// A flat w x h picture of one colour (rows top to bottom), or with `split` its top half `top` and its bottom half `rgb`.
bool WriteTestPicture(const std::string& path, int w, int h, const std::uint8_t rgb[3], const std::uint8_t* top = nullptr) {
    std::vector<std::uint8_t> px((std::size_t)w * h * 4, 255);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int k = 0; k < 3; ++k) px[((std::size_t)y * w + x) * 4 + k] = (top && y < h / 2) ? top[k] : rgb[k];
    return ImageWrite::WritePNG(path, w, h, 4, px.data());
}

// A 2 x 2 m quad on y = 0 facing up, its uvs spread over it (u along x, v along z), u mirrored with `mirrorU`.
Mesh UvQuad(bool mirrorU) {
    Mesh m;
    m.vertices = {{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}};
    m.normals = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
    const float u0 = mirrorU ? 1.0f : 0.0f, u1 = mirrorU ? 0.0f : 1.0f;
    m.uvs = {{u0, 0}, {u1, 0}, {u1, 1}, {u0, 1}};
    m.triangles = {0, 2, 1, 0, 3, 2};
    return m;
}

// The normal map's green channel: a picture whose normals all lean toward the picture's top (green above 0.5, the
// OpenGL / Unity / Meshy convention) must light a surface more when the light comes from the side the picture's top lies
// on. The side is found first with a colour picture (white top half, black bottom half) on the same quad. Checked on a
// quad with plain uvs and on one whose u runs the other way (mirrored uvs, as the two halves of a character often are).
void NormalMapGreen(OkayRenderer& r, const std::string& dir, const char* shots) {
    TEST_STEP("the default look: a normal map's green leans the surface toward the picture's top (also on mirrored uvs)");
    const std::uint8_t black[3] = {0, 0, 0}, white[3] = {255, 255, 255}, lean[3] = {128, 228, 180};
    const std::string halves = dir + "/nm_halves.png", nrm = dir + "/nm_lean_up.png";
    CHECK(WriteTestPicture(halves, 64, 64, black, white));
    CHECK(WriteTestPicture(nrm, 64, 64, lean));
    const int W = 160, H = 160;
    const float bg[4] = {0, 0, 0, 1};
    const Vec3 eye{0, 4.0f, 0.001f};
    const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
    for (int mirrored = 0; mirrored < 2; ++mirrored) {
        // Which end (z) the picture's top lies at.
        float topZ = 0.0f;
        {
            Scene s{"nm halves"};
            GameObject* q = s.CreateGameObject("Quad");
            auto* mr = q->AddComponent<MeshRenderer>();
            mr->mesh = UvQuad(mirrored != 0); mr->texture = halves; mr->unlit = true;
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, bg), W, H);
            // (not "far"/"near": Windows headers define those)
            const double backLum = MeanAt(px, W, H, vp, Vec3{0, 0, -0.5f}, 3, 3), frontLum = MeanAt(px, W, H, vp, Vec3{0, 0, 0.5f}, 3, 3);
            CHECK(std::fabs(backLum - frontLum) > 100.0);
            topZ = backLum > frontLum ? -1.0f : 1.0f;
        }
        double lum[2] = {0, 0};   // [0] the light from the top's side, [1] from the other side
        for (int side = 0; side < 2; ++side) {
            Scene s{"nm lean"};
            GameObject* q = s.CreateGameObject("Quad");
            auto* mr = q->AddComponent<MeshRenderer>();
            mr->mesh = UvQuad(mirrored != 0); mr->normalMap = nrm; mr->color = Color::FromBytes(200, 200, 200);
            GameObject* sun = s.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 1.0f; l->ambient = 0.05f; l->castShadows = false;
            sun->transform->localRotation = Quat::Euler(30.0f, 0.0f, 0.0f);   // low, travelling along +z or -z
            const float travel = sun->transform->Forward().z;                 // + : comes from -z
            const bool fromTop = (travel > 0.0f) == (topZ < 0.0f);
            if (fromTop != (side == 0)) sun->transform->localRotation = Quat::Euler(30.0f, 180.0f, 0.0f);
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, bg), W, H);
            lum[side] = MeanAt(px, W, H, vp, Vec3{0, 0, 0}, 3, 6);
            if (shots && side == 0) SaveRound13Shot(shots, mirrored ? "default_look_nm_mirrored.png" : "default_look_nm.png", px, W, H);
        }
        std::printf("  %s uvs: the picture's top at z %+.0f; lit from the top's side %.1f, from the other side %.1f\n",
                    mirrored ? "mirrored" : "plain", topZ, lum[0], lum[1]);
        CHECK(lum[0] > lum[1] + 20.0);
    }
}

// Spheres of rising roughness (0.1 .. 0.9), plain (top row) and metal (bottom row), under the new scene's sun and sky: the
// smoother a sphere, the brighter and smaller its highlight; a metal one has no diffuse. Saved as default_look_spheres.png.
void RoughnessGrid(OkayRenderer& r, const char* shots) {
    TEST_STEP("the default look: the highlight follows roughness (a grid of spheres)");
    Scene s{"sphere grid"};
    const int cols = 5;
    std::vector<Vec3> at;
    for (int row = 0; row < 2; ++row)
        for (int c = 0; c < cols; ++c) {
            GameObject* go = s.CreateGameObject("Ball");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Sphere(0.45f, 32, 48);
            mr->color = row == 0 ? Color::FromBytes(180, 40, 40) : Color::FromBytes(230, 200, 140);
            mr->specular = 0.5f; mr->roughness = 0.1f + 0.2f * (float)c; mr->metallic = row == 0 ? 0.0f : 1.0f;
            go->transform->localPosition = Vec3{-2.2f + 1.1f * (float)c, 1.6f - 1.1f * (float)row, 0.0f};
            at.push_back(go->transform->localPosition);
        }
    GameObject* sun = ApplyDefaultSceneLighting(s)->gameObject;
    sun->transform->localRotation = Quat::Euler(35.0f, 160.0f, 0.0f);   // in front, a little above: the highlights face the camera
    s.renderSettings.fog = false; s.renderSettings.vignette = 0.0f;
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
    const int W = 800, H = 400;
    const float bg[4] = {0, 0, 0, 0};
    const Vec3 eye{0, 1.05f, 6.5f};
    const Mat4 vp = Mat4::Perspective(32.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 1.05f, 0}, Vec3{0, 1, 0});
    std::vector<std::uint8_t> px;
    for (int k = 0; k < 4; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, bg, nullptr, 4), W, H);
    SaveRound13Shot(shots, "default_look_spheres.png", px, W, H);
    for (int row = 0; row < 2; ++row) {
        double peak[cols], spread[cols];
        std::printf("  %s spheres, brightest pixel (and the spread of the luma) by roughness 0.1 .. 0.9:", row == 0 ? "plain" : "metal");
        for (int c = 0; c < cols; ++c) {
            int cx = 0, cy = 0;
            PixelAt(vp, at[(std::size_t)(row * cols + c)], W, H, cx, cy);
            double best = 0.0;
            for (int y = cy - 34; y <= cy + 34; ++y)
                for (int x = cx - 34; x <= cx + 34; ++x)
                    if (x >= 0 && y >= 0 && x < W && y < H) best = std::max(best, (double)Luma(px, ((std::size_t)y * W + x) * 4));
            peak[c] = best;
            spread[c] = LumaSpreadIn(px, W, H, cx - 24, cx + 24, cy - 24, cy + 24);
            std::printf(" %.0f (%.0f)", best, spread[c]);
        }
        std::printf("\n");
        if (row == 0) CHECK(peak[0] > peak[cols - 1] + 25.0);   // the smoothest plain sphere's highlight is clearly brighter
        else CHECK(spread[0] > spread[cols - 1] + 5.0);         // a smooth metal mirrors its surroundings sharply, a rough one blurs them
    }
}

// OKAY_TEST_MODEL=<a model file>: that model in the new scene (on a ground, the sun and sky of ApplyDefaultSceneLighting) from
// the front and from a corner at 900 x 900, at the High level (what the editor picks on a PC with a dedicated GPU), saved as
// default_look_model_front.png / _corner.png; and the same with the material and sky as they were before (the separate
// roughness / metal maps dropped, roughness from the shininess, the Colour sky, hemisphere ambient) as *_before.png.
// Pictures only (the file is never in the repository).
void ModelPictures(OkayRenderer& r, const char* shots, const char* model) {
    TEST_STEP("the default look: an imported model's pictures (OKAY_TEST_MODEL)");
    for (int variant = 0; variant < 4; ++variant) {
        const bool before = variant == 1, oldMat = variant == 1 || variant == 2, oldSky = variant == 1 || variant == 3;
        Scene s{"model"};
        GameObject* ground = s.CreateGameObject("Ground");
        auto* gm = ground->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Plane(60.0f); gm->color = Color::FromBytes(150, 154, 150); gm->groundShadow = false;
        bool ok = false;
        GameObject* root = ImportModelScene(s, model, &ok);
        CHECK(ok && root);
        if (!root) return;
        ApplyDefaultSceneLighting(s);
        int maps = 0;
        for (const auto& up : s.Objects())
            if (auto* mr = up->GetComponent<MeshRenderer>()) {
                maps += !mr->metallicRoughnessMap.empty();
                if (oldMat && !mr->metallicRoughnessMap.empty()) {   // the import as it was: the maps dropped
                    mr->metallicRoughnessMap.clear(); mr->metallic = 0.0f; mr->roughness = 0.553f;
                }
            }
        if (oldSky) {
            auto& rs = s.renderSettings;
            rs.skyMode = Scene::RenderSettings::SkyColour; rs.skySun = true; rs.skySunX = 0.34f; rs.skySunY = 0.24f;
            rs.skySunSize = 0.045f; rs.ambientMode = Scene::RenderSettings::AmbientHemisphere;
        } else {
            std::printf("  %d mesh renderers took a packed metal-roughness map\n", maps);
        }
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        Vec3 lo, hi;
        CHECK(ModelBounds(s, root, lo, hi));
        const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        const float size = std::max(hi.y - lo.y, std::max(hi.x - lo.x, hi.z - lo.z));
        std::printf("  model bounds (%.2f %.2f %.2f) .. (%.2f %.2f %.2f)\n", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
        const int W = 900, H = 900;
        const float bg[4] = {0, 0, 0, 0};
        for (int view = 0; view < (variant < 2 ? 2 : 1); ++view) {
            const float yaw = view == 0 ? 0.0f : 40.0f * Mathf::Deg2Rad;
            const Vec3 eye = c + Vec3{std::sin(yaw), 0.12f, std::cos(yaw)} * (size * 1.55f);
            const Mat4 vp = Mat4::Perspective(45.0f, 1.0f, 0.05f, 500.0f) * Mat4::LookAt(eye, c, Vec3{0, 1, 0});
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 6; ++k) px = rhitest::Bytes(r.RenderScene(s, vp, eye, W, H, bg, nullptr, 4), W, H);
            const char* tag[4] = {"", "_before", "_oldmaterial", "_oldsky"};
            std::string name = std::string("default_look_model_") + (view == 0 ? "front" : "corner") + tag[variant] + ".png";
            SaveRound13Shot(shots, name.c_str(), px, W, H);
            if (!before && view == 0) std::printf("  model front: %.1f ms a frame at 900 x 900\n", FrameMs(r, s, vp, eye, W, H, 3));
        }
    }
}

} // namespace

// The TAA steps' scene: an unlit light-grey 1 m cube turned 23 degrees, no sky, started and its (no) lights applied.
GameObject* TaaBoxScene(Scene& s) {
    GameObject* q = s.CreateGameObject("Box");
    auto* mr = q->AddComponent<MeshRenderer>();
    mr->mesh = Mesh::Cube(1.0f);
    mr->unlit = true;
    mr->color = Color::FromBytes(240, 240, 240);
    q->transform->localRotation = Quat::Euler(0.0f, 0.0f, 23.0f);
    s.renderSettings.skybox = false;
    s.Start(); s.Update(0.0f); ApplySceneLight(s);
    return q;
}

// Read-back streams (SceneRenderer::SetReadbackStream, Device::StreamCopy / StreamRead / StreamLatest): a live editor view
// gets its picture of one frame earlier without the CPU waiting for the GPU. The unlit box's colour changes every frame,
// so each picture says which frame it is from.
void StreamedReadback(OkayRenderer& r) {
    TEST_STEP("read-back streams: a live view gets its picture of the frame before, with no wait");
    Device* dev = r.GetDevice();
    SceneRenderer* sc = r.Scene3D();
    CHECK(dev != nullptr && sc != nullptr);
    if (!dev || !sc) return;
    rhitest::BoxScene b;
    MeshRenderer* box = b.s.Find("Box")->GetComponent<MeshRenderer>();
    const std::size_t at = b.Pixel(Vec3{0.0f, 0.0f, 0.6f});
    const float clear[4] = {0, 0, 0, 0};
    auto red = [](int k) { return 40 + 20 * k; };   // frame k's box: red 40, 60, 80 ...
    auto shoot = [&](int k, int w, int h, int stream, std::size_t pixel) {
        box->color = Color::FromBytes((std::uint8_t)red(k), 120, 40);
        r.SetReadbackStream(stream);
        const std::uint32_t* px = r.RenderScene(b.s, b.vp, b.eye, w, h, clear);
        r.SetReadbackStream(-1);
        return px ? (int)reinterpret_cast<const std::uint8_t*>(px)[pixel * 4] : -1;
    };
    const std::size_t atPx = at / 4;
    // Without a stream: each picture is this frame's, and the device runs two frames for it (the draw, then the read).
    {
        shoot(0, b.W, b.H, -1, atPx);   // (the first frame of a scene also makes its data pictures)
        const std::uint64_t f0 = dev->LastFrame().frame;
        const int got = shoot(0, b.W, b.H, -1, atPx);
        const std::uint64_t frames = dev->LastFrame().frame - f0;
        std::printf("  no stream: red %d (want %d), %llu device frames, waited %d\n", got, red(0), (unsigned long long)frames,
                    (int)sc->LastStats().readBackWaited);
        CHECK(std::abs(got - red(0)) <= 2 && sc->LastStats().readBackWaited && !sc->LastStats().readBackStreamed);
    }
    // Stream 0: the first frame waits for its own picture; every later one shows the frame before it.
    for (int k = 0; k < 6; ++k) {
        const std::uint64_t f0 = dev->LastFrame().frame;
        const int got = shoot(k, b.W, b.H, 0, atPx);
        const std::uint64_t frames = dev->LastFrame().frame - f0;
        const SceneRenderer::Stats st = sc->LastStats();
        const int want = k == 0 ? red(0) : red(k - 1);
        std::printf("  stream frame %d: red %d (want %d), %llu device frames, streamed %d waited %d, stream reads %u, read-backs %u\n",
                    k, got, want, (unsigned long long)frames, (int)st.readBackStreamed, (int)st.readBackWaited,
                    dev->LastFrame().streamReads, dev->LastFrame().readbacks);
        CHECK(std::abs(got - want) <= 2);
        if (k == 0) CHECK(st.readBackWaited);
        else {
            CHECK(st.readBackStreamed && !st.readBackWaited);
            CHECK(frames <= 2);                          // the read pass and the draw: no extra frames waiting for the copy
            // No read queued after this frame's draws (frame 1 still counts frame 0's: the device adds a read-back's
            // frames, which draw nothing, to the next frame that draws).
            if (k >= 2) CHECK(dev->LastFrame().readbacks == 0);
            CHECK(dev->LastFrame().streamReads == 1);    // the frame before's copy, queued before the draws
        }
    }
    // Two views of different sizes (the Scene and the Game view): each shows its own frame before, and one read pass serves
    // both: three device frames for the two views, not four.
    {
        const int W2 = 96, H2 = 64;
        const Mat4 vp2 = Mat4::Perspective(50.0f, (float)W2 / (float)H2, 0.1f, 100.0f) * Mat4::LookAt(b.eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const Vec4 c = vp2 * Vec4{Vec3{0.0f, 0.0f, 0.6f}, 1.0f};
        const int sx = (int)((c.x / c.w * 0.5f + 0.5f) * W2), sy = (int)((0.5f - c.y / c.w * 0.5f) * H2);
        const std::size_t at2 = (std::size_t)sy * W2 + (std::size_t)sx;
        auto shoot2 = [&](int k) {
            box->color = Color::FromBytes((std::uint8_t)red(k), 120, 40);
            r.SetReadbackStream(1);
            const std::uint32_t* px = r.RenderScene(b.s, vp2, b.eye, W2, H2, clear);
            r.SetReadbackStream(-1);
            return px ? (int)reinterpret_cast<const std::uint8_t*>(px)[at2 * 4] : -1;
        };
        int bad = 0;
        std::uint64_t pairFrames = 0;
        for (int k = 6; k < 12; ++k) {
            const std::uint64_t f0 = dev->LastFrame().frame;
            const int a = shoot(k, b.W, b.H, 0, atPx);
            const std::uint32_t upA = dev->LastFrame().uploads;
            const int g = shoot2(k);   // the second view: its own picture of the frame before (the first time: this one)
            pairFrames = dev->LastFrame().frame - f0;
            if (k == 11)   // (not checked: the renderer's frame pictures are shared by the views and remade at each new size)
                std::printf("  two views of different sizes: %u and %u device uploads (buffers, textures, targets made) in their frames\n",
                            upA, dev->LastFrame().uploads);
            const int wantA = red(k - 1), wantG = k == 6 ? red(k) : red(k - 1);
            if (std::abs(a - wantA) > 2 || std::abs(g - wantG) > 2) {
                ++bad;
                std::printf("  two views, frame %d: view 0 red %d (want %d), view 1 red %d (want %d)\n", k, a, wantA, g, wantG);
            }
        }
        std::printf("  two views: %d wrong pictures in 6 frames, %llu device frames for the pair\n", bad, (unsigned long long)pairFrames);
        CHECK(bad == 0);
        CHECK(pairFrames <= 3);
    }
    // A view that has not drawn while others drew many frames starts again: it waits once instead of showing an old picture.
    {
        for (int k = 12; k < 40; ++k) shoot(k, b.W, b.H, 0, atPx);
        box->color = Color::FromBytes((std::uint8_t)red(40), 120, 40);
        r.SetReadbackStream(1);
        r.RenderScene(b.s, b.vp, b.eye, 96, 64, clear);
        r.SetReadbackStream(-1);
        CHECK(sc->LastStats().readBackWaited);
        // A new size waits once too (nothing of that size has arrived).
        const int got = shoot(41, 64, 48, 0, 0);
        (void)got;
        CHECK(sc->LastStats().readBackWaited);
        shoot(42, 64, 48, 0, 0);
        CHECK(sc->LastStats().readBackStreamed);
    }
    // How long a frame takes either way (a software rasterizer here: the CPU does the GPU's work, so this shows the device
    // frames and copies saved, not a real GPU's time).
    {
        const int W3 = 640, H3 = 360;
        auto timeIt = [&](int stream) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 20; ++k) {
                box->color = Color::FromBytes((std::uint8_t)red(k % 8), 120, 40);
                r.SetReadbackStream(stream);
                r.RenderScene(b.s, b.vp, b.eye, W3, H3, clear);
                r.SetReadbackStream(-1);
            }
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0;
        };
        const double sync = timeIt(-1), streamed = timeIt(2);
        std::printf("  640x360, %s: %.2f ms a frame waiting for the picture, %.2f ms with a stream\n",
                    dev->GetCaps().rendererName.c_str(), sync, streamed);
    }
    dev->StreamDrop(0); dev->StreamDrop(1); dev->StreamDrop(2);
    box->color = Color::FromBytes(200, 120, 40);
}

int main() {
    RUN_SUITE("okay_renderer_gl");
    // This run's own temp folder: runs and agents share the system one, so a fixed name there can be removed or rewritten
    // by another run in the middle of this one.
    const okaytest::Sandbox tmpDir("okay_renderer_gl", std::string(), false);
    Backend want = Backend::OpenGL;
    const char* named = std::getenv("OKAY_RENDERER_TEST_BACKEND");
    if (named && *named && (!ParseBackend(named, want) || want == Backend::Auto || want == Backend::Software || want == Backend::Noop)) {
        std::printf("FAIL: OKAY_RENDERER_TEST_BACKEND=%s is not a GPU backend\n", named);
        return 1;
    }
    const bool asked = want != Backend::OpenGL;   // a backend named on purpose must run: no skip
    if (!asked && !std::getenv("DISPLAY")) { std::printf("SKIP: no $DISPLAY (run through tests/run_under_xvfb.sh)\n"); return 77; }
    Config cfg; cfg.backend = want; cfg.readEnvironment = false; cfg.allowSoftwareFallback = false;
    if (const char* a = std::getenv("OKAY_RENDERER_ADAPTER")) cfg.device.softwareAdapter = std::strcmp(a, "warp") == 0;
    auto r = OkayRenderer::Create(cfg);
    std::printf("  %s\n", r->GetChoice().Summary().c_str());
    if (r->ActiveBackend() != want) {
        if (asked) { std::printf("FAIL: %s did not start\n", BackendName(want)); return 1; }
        std::printf("SKIP: bgfx's OpenGL backend did not start here\n");
        return 77;
    }
    const bool canOldGl = std::getenv("DISPLAY") != nullptr;   // the old GL renderer's reference frames (Xvfb)
    const Caps& caps = r->GetDevice()->GetCaps();
    std::printf("  renderer %s, %s, depth %s, origin %s, max texture %u\n", caps.rendererName.c_str(), caps.adapter.c_str(),
                caps.homogeneousDepth ? "-1..1" : "0..1", caps.originBottomLeft ? "bottom-left" : "top-left", caps.maxTextureSize);
    const char* shots = std::getenv("OKAY_TEST_SHOTS") ? std::getenv("OKAY_TEST_SHOTS") : std::getenv("OKAY_SHOT_DIR");   // optional: save the pictures there
    // The default look first, with the switches the renderer starts with (the editor's), before the reductions below.
    if (std::getenv("OKAY_TEST_DEFAULT_LOOK_ONLY")) {   // the default look's steps alone (with OKAY_TEST_MODEL: that model's pictures)
        DefaultLook(*r, shots);
        NormalMapGreen(*r, tmpDir.Dir().generic_string(), shots);
        RoughnessGrid(*r, shots);
        if (const char* model = std::getenv("OKAY_TEST_MODEL"); model && *model) {
            DisplaySettings::SetQualityForThisRun(2);   // High, as the editor picks on a PC with a dedicated GPU
            ModelPictures(*r, shots, model);
        }
        r.reset();
        TEST_MAIN_RESULT();
    }
    // Ray tracing is on by default where the device has compute; the steps before the ray tracing ones check the shadow
    // maps and compare pictures with the old OpenGL renderer, so they take the shadow maps (the ray tracing steps below
    // turn it on and compare the two).
    const bool rtDefault = SceneRenderer::RayTracing();
    const bool giDefault = SceneRenderer::RayTracedGI();
    SceneRenderer::RayTracedGI() = false;   // the ray tracing steps compare shadows and reflections; the GI steps turn it on
    SceneRenderer::RayTracing() = false;
    // The comparisons below are with the CPU renderer's and the old OpenGL renderer's pictures, which have neither temporal
    // anti-aliasing nor screen-space reflections nor volumetric fog (all on by default): this test draws in the host's mode
    // (MSAA as asked, the scene's FXAA) with SSR and the froxel fog off, except the steps that set them; "the defaults" and
    // "volumetric fog" steps check them.
    if (SceneRenderer* sc0 = r->Scene3D()) {
        sc0->Screen().antiAliasing = AntiAliasing::Host; sc0->Screen().ssr.on = false;
        sc0->Screen().fog.on = false;   // the old renderers' fog is the analytic one
        sc0->Screen().sky.atmosphere = false;   // the old renderers' procedural sky is the analytic gradient
        sc0->Screen().sky.clouds = false;
        // ... nor soft shadows by distance nor contact shadows (the shadow steps below turn them on and measure them).
        sc0->Screen().softShadows = false;
        sc0->Screen().contactShadows = false;
        // ... nor a lens flare (round 9; its own step at the end turns it on and measures it).
        sc0->Screen().camera.lensFlare = false;
        // ... nor particles that take the scene's light or fade where they meet a surface (round 10; their own steps at
        // the end turn them on and measure them).
        sc0->Screen().particleLighting = false;
        sc0->Screen().softParticles = false;
        // ... nor shadows from see-through things (round 11: theirs cast none, their glass a black one; its own steps at the
        // end turn it on and measure it).
        sc0->Screen().seeThroughShadows = false;
        // ... nor round 13's painted terrain layers, light spread under the surface, bounced light on the screen,
        // see-through in any order and the clouds' own motion (round 13's parts turn them on and measure them).
        sc0->Screen().terrainLayers = false; sc0->Screen().subsurfaceBlur = false; sc0->Screen().screenGi.on = false;
        sc0->Screen().blendedTransparency = false; sc0->Screen().cloudMotion = false;
    }

    if (std::getenv("OKAY_TEST_STREAM_ONLY")) {   // the read-back streams alone
        StreamedReadback(*r);
        r.reset();
        TEST_MAIN_RESULT();
    }
    if (std::getenv("OKAY_TEST_ROUND16_ONLY")) {   // round 16's parts alone
        Round16(*r, shots);
        r.reset();
        TEST_MAIN_RESULT();
    }
    if (std::getenv("OKAY_TEST_ROUND15_ONLY")) {   // round 15's parts alone
        Round15(*r, shots);
        r.reset();
        TEST_MAIN_RESULT();
    }
    if (std::getenv("OKAY_TEST_ROUND14_ONLY")) {   // round 14's parts alone
        Round14(*r, shots);
        r.reset();
        TEST_MAIN_RESULT();
    }
    if (std::getenv("OKAY_TEST_ROUND13_ONLY")) {   // round 13's parts alone (a quicker run while working on them)
        Round13(*r, shots);
        r.reset();
        TEST_MAIN_RESULT();
    }

    TEST_STEP("the box scene: OkayRenderer (OpenGL) against the software renderer");
    rhitest::BoxScene b;
    const float clear[4] = {0, 0, 0, 0};
    std::vector<std::uint8_t> okr = rhitest::Bytes(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear), b.W, b.H);
    CHECK(r->GpuFrames() == 1 && !r->FellBack());
    rhitest::CheckAgainstSoftware(b, okr, (std::string("OkayRenderer ") + BackendName(want)).c_str(), shots, "okr_gl_box");
    {   // the unlit box shows exactly its colour (no lighting, no tone mapping)
        const std::size_t at = b.Pixel(Vec3{0.0f, 0.0f, 0.6f});
        std::printf("  unlit box pixel: %d %d %d %d\n", okr[at], okr[at + 1], okr[at + 2], okr[at + 3]);
        CHECK(std::abs((int)okr[at] - 200) <= 2 && std::abs((int)okr[at + 1] - 120) <= 2 && std::abs((int)okr[at + 2] - 40) <= 2);
        CHECK(okr[at + 3] == 255);
        const std::size_t corner = 0;   // top-left: sky, nothing drawn -> the clear colour (transparent)
        CHECK(okr[corner + 3] == 0);
    }

    StreamedReadback(*r);

    TEST_STEP("the same scene against the old OpenGL renderer (the reference picture)");
    {
        std::unique_ptr<platform::Window> win;
        const int rc = canOldGl ? gltest::OpenContext("okr-reference", 64, 64, win) : 77;
        if (rc != 0) {
            std::printf("  (old OpenGL renderer not available here: %d; reference comparison not run)\n", rc);
        } else {
            GLRenderer old;
            const std::uint32_t* px = old.RenderToPixels(b.s, b.vp, b.eye, b.W, b.H, 1, 0, 0, 0, 0, nullptr);
            const std::vector<std::uint8_t> ref = rhitest::Bytes(px, b.W, b.H);
            old.Destroy();
            platform::Default()->ReleaseCurrent();
            CHECK(px != nullptr);
            int big = 0, coverDiff = 0;
            for (std::size_t i = 3; i < ref.size(); i += 4) coverDiff += (ref[i] > 0) != (okr[i] > 0);
            const double mean = MeanAbs(okr, ref, &big);
            std::printf("  against the old GL renderer: mean colour difference %.2f, pixels off by more than 40: %d, coverage differs at %d of %d\n",
                        mean, big, coverDiff, b.W * b.H);
            CHECK(mean < 6.0);
            CHECK(big <= b.W * b.H / 50);
            CHECK(coverDiff <= b.W * b.H / 40);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_box_oldgl.png", rhitest::FlipRows(ref.data(), b.W, b.H), b.W, b.H);
            // A second OkayRenderer frame after the other GL context was used: still right.
            std::vector<std::uint8_t> again = rhitest::Bytes(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear), b.W, b.H);
            CHECK(again == okr);
        }
    }

    TEST_STEP("a red point light lights the floor near it, not far away");
    {
        Scene s{"point light"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(200, 200, 200);
        fr->specular = 0.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{10, 0.2f, 10};
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* l = lamp->AddComponent<Light>();
        l->type = Light::Type::Point;
        l->color = Color::FromBytes(255, 0, 0);
        l->intensity = 2.0f;
        l->range = 3.0f;
        lamp->transform->localPosition = Vec3{-2.0f, 1.0f, 0};
        s.renderSettings.skybox = false;
        const Vec3 eye{0, 6, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 128.0f / 96.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        auto pix = [&](Vec3 p) { return PixelOf(vp, p, 128, 96); };
        const std::size_t nearL = pix(Vec3{-2.0f, 0.0f, 0.0f}), farL = pix(Vec3{2.5f, 0.0f, 0.0f});
        std::printf("  near the lamp %d %d %d, far %d %d %d\n", px[nearL], px[nearL + 1], px[nearL + 2], px[farL], px[farL + 1], px[farL + 2]);
        CHECK(px[nearL] > px[nearL + 1] + 40);            // red light: red well above green near it
        CHECK(std::abs((int)px[farL] - (int)px[farL + 1]) <= 6);   // out of range: grey (ambient only)
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_point.png", rhitest::FlipRows(px.data(), 128, 96), 128, 96);
    }

    TEST_STEP("the sun's shadow: the floor under a raised box is darker");
    {
        Scene s{"shadow"};
        AddLightFloor(s, 12.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 1.5f, 0};
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(90.0f, 0, 0);   // straight down
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        const Vec3 eye{0, 7, 7};
        const Mat4 vp = Mat4::Perspective(50.0f, 128.0f / 96.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        auto pix = [&](Vec3 p) { return PixelOf(vp, p, 128, 96); };
        // A floor point the box does not cover in the picture but is under it from the sun: just behind the box's foot.
        const Vec3 under{0.0f, 0.0f, -0.35f}, open{3.0f, 0.0f, 2.0f};
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = false;
        std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        ShadowsEnabled() = wasOn;
        const float lUnder = Luma(on, pix(under)), lOpen = Luma(on, pix(open)), lUnderOff = Luma(off, pix(under));
        std::printf("  cascades %u, casters %u; floor under the box %.1f (shadows off %.1f), open floor %.1f\n",
                    st.cascades, st.shadowCasters, lUnder, lUnderOff, lOpen);
        CHECK(st.cascades >= 1 && st.shadowCasters >= 2);
        CHECK(lUnder < lOpen - 25.0f);
        CHECK(lUnder < lUnderOff - 25.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_shadow.png", rhitest::FlipRows(on.data(), 128, 96), 128, 96);
    }

    TEST_STEP("a picture on a material, and a transparent object");
    {
        Image img(2, 2);
        img.SetPixel(0, 0, Color::FromBytes(255, 0, 0)); img.SetPixel(1, 0, Color::FromBytes(255, 0, 0));
        img.SetPixel(0, 1, Color::FromBytes(255, 0, 0)); img.SetPixel(1, 1, Color::FromBytes(255, 0, 0));
        RegisterTexture("@okr_red", img);
        Scene s{"texture"};
        GameObject* q = s.CreateGameObject("Quad");
        auto* mr = q->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(2.0f);
        mr->unlit = true;
        mr->texture = "@okr_red";
        GameObject* glass = s.CreateGameObject("Glass");
        auto* gm = glass->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Cube(1.0f);
        gm->unlit = true;
        gm->color = Color{0.0f, 0.0f, 1.0f, 0.5f};
        glass->transform->localPosition = Vec3{0, 0, 2.0f};
        const Vec3 eye{0, 0, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
        const std::size_t centre = ((std::size_t)32 * 64 + 32) * 4;
        const std::size_t side = ((std::size_t)32 * 64 + 20) * 4;   // the textured box (x 18..46), beside the glass (x 23..41)
        std::printf("  textured %d %d %d; through the glass %d %d %d\n", px[side], px[side + 1], px[side + 2], px[centre], px[centre + 1], px[centre + 2]);
        CHECK(px[side] >= 250 && px[side + 1] <= 5 && px[side + 2] <= 5);                 // the picture's red
        // Both faces of the glass box blend (no culling, as the GL renderer): 0.5 blue over 0.5 blue over red.
        CHECK(std::abs((int)px[centre] - 64) <= 4 && px[centre + 1] <= 4 && std::abs((int)px[centre + 2] - 191) <= 4);
    }

    // ---- stage 2: the rest of the old renderers' look, each against the old OpenGL renderer's frame of the same scene ----
    std::unique_ptr<platform::Window> glWin;
    const bool haveGl = canOldGl && gltest::OpenContext("okr-stage2", 64, 64, glWin) == 0;
    std::unique_ptr<GLRenderer> oldGl;
    if (haveGl) { oldGl.reset(new GLRenderer()); platform::Default()->ReleaseCurrent(); }
    else std::printf("  (old OpenGL renderer not available here: the stage-2 reference comparisons are not run)\n");
    // The old renderer's frame (rows top-down, as OkayRenderer's).
    auto oldFrame = [&](const Scene& sc, const Mat4& vp, const Vec3& eye, int w, int h, int samples, bool particles) {
        std::vector<std::uint8_t> out;
        if (!oldGl || !glWin->MakeCurrent()) return out;
        oldGl->SetDrawParticles(particles);
        const std::uint32_t* px = oldGl->RenderToPixels(sc, vp, eye, w, h, samples, 0, 0, 0, 0, nullptr);
        if (px) out = rhitest::Bytes(px, w, h);
        platform::Default()->ReleaseCurrent();
        return out;
    };
    auto compare = [&](const char* what, const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& ref,
                       double maxMean, int maxBigPermille) {
        if (ref.empty()) { std::printf("  %s: no reference frame\n", what); return; }
        int big = 0;
        const double mean = MeanAbs(a, ref, &big);
        int px = 0;
        for (std::size_t i = 3; i < ref.size(); i += 4) px += ref[i] > 0 || a[i] > 0;
        std::printf("  %s against the old GL renderer: mean difference %.2f, off by more than 40: %d of %d\n", what, mean, big, px);
        CHECK(mean < maxMean);
        CHECK(big * 1000 <= px * maxBigPermille);
    };
    auto groundScene = [](Scene& sc) {
        GameObject* floor = sc.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(190, 190, 190);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{14, 0.2f, 14};
        GameObject* box = sc.CreateGameObject("Box");
        auto* bm = box->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Cube(1.0f);
        bm->color = Color::FromBytes(230, 120, 60);
        bm->emissive = Color{1.6f, 0.9f, 0.3f, 1.0f};   // bright: bloom has something to spread
        box->transform->localPosition = Vec3{0, 0.8f, 0};
        GameObject* sun = sc.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(50.0f, 30.0f, 0);
    };
    const int SW = 160, SH = 96;
    const Vec3 sEye{0, 3.0f, 7.0f};
    const Mat4 sVp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 200.0f) * Mat4::LookAt(sEye, Vec3{0, 1.0f, 0}, Vec3{0, 1, 0});

    TEST_STEP("the procedural sky drawn behind the meshes (both renderers' sky pass)");
    {
        Scene s{"sky"};
        groundScene(s);
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyProcedural;
        s.renderSettings.cloudCover = 0.5f;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        SkyPassEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        CHECK(st.sky);
        int sky = 0;
        for (int x = 0; x < SW; ++x) sky += px[((std::size_t)2 * SW + x) * 4 + 3] == 255;   // the top row: all sky, opaque
        CHECK(sky == SW);
        compare("procedural sky", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_sky.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("the post chain: filmic HDR, bloom, grading, vignette, ambient occlusion, depth of field, edge smoothing");
    {
        Scene s{"post"};
        groundScene(s);
        auto& rs = s.renderSettings;
        rs.skybox = true;
        rs.tonemap = true;
        rs.post.tonemap = Scene::RenderSettings::PostSettings::TonemapFilmic;
        rs.post.exposure = 1.2f;
        rs.post.bloom = true; rs.post.bloomThreshold = 0.8f; rs.post.bloomIntensity = 0.8f;
        rs.post.grading = true; rs.post.saturation = 1.3f; rs.post.contrast = 1.1f; rs.post.temperature = 0.2f;
        rs.vignette = 0.4f;
        rs.post.ssao = true;
        rs.post.dof = true; rs.post.dofFocus = 7.0f; rs.post.dofRange = 3.0f;
        rs.post.fxaa = true;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        std::printf("  post chain: %u passes, hdr %d, sky %d\n", st.postPasses, (int)st.hdr, (int)st.sky);
        CHECK(st.postChain && st.hdr && st.postPasses >= 15);
        compare("post chain", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 5.0, 40);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_post.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("MSAA: 4 samples smooth the box's edges");
    {
        Scene s{"msaa"};
        groundScene(s);
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const std::vector<std::uint8_t> one = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear, nullptr, 1), SW, SH);
        const std::vector<std::uint8_t> four = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear, nullptr, 4), SW, SH);
        CHECK(r->Scene3D()->LastStats().samples == 4);
        // Edge pixels against the empty background: partly covered (alpha strictly between 0 and 255) only with MSAA.
        int partial1 = 0, partial4 = 0;
        for (std::size_t i = 3; i < one.size(); i += 4) { partial1 += one[i] > 0 && one[i] < 255; partial4 += four[i] > 0 && four[i] < 255; }
        const std::vector<std::uint8_t> ref4 = oldFrame(s, sVp, sEye, SW, SH, 4, false);
        {
            const std::vector<std::uint8_t> ref1 = oldFrame(s, sVp, sEye, SW, SH, 1, false);
            int p1 = 0;
            for (std::size_t i = 3; i < ref1.size(); i += 4) p1 += ref1[i] > 0 && ref1[i] < 255;
            std::printf("  the old GL renderer asked for 1 sample: %d partly covered pixels; same as 4 samples: %s\n", p1, ref1 == ref4 ? "yes" : "no");
        }
        int partialGl = 0;
        for (std::size_t i = 3; i < ref4.size(); i += 4) partialGl += ref4[i] > 0 && ref4[i] < 255;
        std::printf("  partly covered pixels: %d with 1 sample, %d with 4 (device max %u samples); the old GL renderer at 4: %d\n",
                    partial1, partial4, (unsigned)r->GetDevice()->GetCaps().maxSamples, partialGl);
        CHECK(partial1 == 0);
        if (r->GetDevice()->GetCaps().maxSamples >= 4) CHECK(partial4 > 20);
        compare("MSAA x4", four, ref4, 3.0, 20);
    }

    TEST_STEP("particles inside the frame: depth-tested against the meshes");
    {
        rhitest::FrameParticleScene ps;
        r->SetDrawParticles(false);
        const std::vector<std::uint8_t> base = rhitest::Bytes(r->RenderScene(ps.s, ps.vp, ps.eye, ps.W, ps.H, clear), ps.W, ps.H);
        r->SetDrawParticles(true);
        const std::vector<std::uint8_t> with = rhitest::Bytes(r->RenderScene(ps.s, ps.vp, ps.eye, ps.W, ps.H, clear), ps.W, ps.H);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        r->SetDrawParticles(false);
        std::printf("  particles %u in %u batches\n", st.particles, st.particleBatches);
        CHECK(st.particles == 15 && st.particleBatches == 3);
        ps.Check(rhitest::FlipRows(base.data(), ps.W, ps.H), rhitest::FlipRows(with.data(), ps.W, ps.H));
        compare("particles", with, oldFrame(ps.s, ps.vp, ps.eye, ps.W, ps.H, 1, true), 4.0, 40);
    }

    TEST_STEP("spot and point light shadows (the local shadow tiles)");
    {
        Scene s{"local shadows"};
        AddLightFloor(s, 14.0f);
        GameObject* pillar = s.CreateGameObject("Pillar");
        pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        pillar->transform->localPosition = Vec3{0, 1.0f, 0};
        pillar->transform->localScale = Vec3{0.6f, 2.0f, 0.6f};
        GameObject* spot = s.CreateGameObject("Spot");
        auto* sl = spot->AddComponent<Light>();
        sl->type = Light::Type::Spot; sl->spotAngle = 80.0f; sl->range = 14.0f; sl->intensity = 3.0f;
        spot->transform->localPosition = Vec3{-3.0f, 3.0f, 0};
        spot->transform->LookAt(Vec3{1.0f, 0, 0});
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* pl = lamp->AddComponent<Light>();
        pl->type = Light::Type::Point; pl->range = 8.0f; pl->intensity = 2.0f;
        lamp->transform->localPosition = Vec3{2.5f, 2.0f, 2.5f};
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 8, 7};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto pix = [&](Vec3 p) { return PixelOf(vp, p, SW, SH); };
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        const std::vector<std::uint8_t> ref = oldFrame(s, vp, eye, SW, SH, 1, false);
        ShadowsEnabled() = false;
        const std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        ShadowsEnabled() = wasOn;
        const Vec3 behind{1.8f, 0.0f, 0.0f};   // the floor behind the pillar, seen from the spot light
        std::printf("  local tiles %u; behind the pillar %.1f (shadows off %.1f)\n", st.localShadowTiles, Luma(on, pix(behind)), Luma(off, pix(behind)));
        CHECK(st.localShadowTiles == 7);   // one spot tile + six point-light faces
        CHECK(Luma(on, pix(behind)) < Luma(off, pix(behind)) - 15.0f);
        compare("local shadows", on, ref, 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_local.png", rhitest::FlipRows(on.data(), SW, SH), SW, SH);
    }

    TEST_STEP("a rectangle area light and a light mask (cookie) on a spot light");
    {
        Scene s{"panels and masks"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(210, 210, 210);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{14, 0.2f, 14};
        GameObject* spot = s.CreateGameObject("Masked spot");
        auto* sl = spot->AddComponent<Light>();
        sl->type = Light::Type::Spot; sl->spotAngle = 70.0f; sl->range = 12.0f; sl->intensity = 3.0f;
        sl->cookie = "builtin:blinds"; sl->castShadows = false;
        spot->transform->localPosition = Vec3{-2.0f, 4.0f, 0};
        spot->transform->LookAt(Vec3{-2.0f, 0, 0}, Vec3{0, 0, 1});
        GameObject* panel = s.CreateGameObject("Panel");
        auto* al = panel->AddComponent<Light>();
        al->type = Light::Type::Area; al->areaWidth = 2.0f; al->areaHeight = 1.0f; al->range = 8.0f; al->intensity = 2.0f;
        al->color = Color::FromBytes(120, 160, 255); al->castShadows = false;
        panel->transform->localPosition = Vec3{2.5f, 2.0f, 0};
        panel->transform->LookAt(Vec3{2.5f, 0, 0}, Vec3{0, 0, 1});
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 8, 6};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        // The blinds: stripes under the spot, so the floor there is not one brightness.
        auto pix = [&](Vec3 p) { return PixelOf(vp, p, SW, SH); };
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < 24; ++k) { const float l = Luma(px, pix(Vec3{-2.0f, 0.0f, -1.2f + 0.1f * (float)k})); lo = std::min(lo, l); hi = std::max(hi, l); }
        std::printf("  under the masked spot: luma %.1f .. %.1f\n", lo, hi);
        CHECK(hi - lo > 20.0f);
        compare("area panel and light mask", px, oldFrame(s, vp, eye, SW, SH, 1, false), 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_masks.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("shading modes and a custom .okayshader surface");
    {
        Scene s{"modes"};
        groundScene(s);
        s.renderSettings.skybox = false;
        GameObject* toon = s.CreateGameObject("Toon");
        auto* tm = toon->AddComponent<MeshRenderer>();
        tm->mesh = Mesh::Sphere(0.7f, 16, 12);
        tm->shader = MeshRenderer::Shader::Toon; tm->toonBands = 3;
        toon->transform->localPosition = Vec3{-2.0f, 0.8f, 0};
        GameObject* grad = s.CreateGameObject("Gradient");
        auto* gm = grad->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Sphere(0.7f, 16, 12);
        gm->shader = MeshRenderer::Shader::Gradient;
        grad->transform->localPosition = Vec3{2.0f, 0.8f, 0};
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        compare("toon and gradient", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 4.0, 30);

        // A custom surface: an unlit flat green written by the surface.
        const std::string path = tmpDir.Path("okr_test_green.okayshader");
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fputs("shader \"okr test green\";\nmode unlit;\nproperty color tint = (0.0, 1.0, 0.0);\nsurface {\n  albedo = tint;\n  emission = vec3(0.0);\n}\n", f);
            std::fclose(f);
        }
        Scene c{"custom"};
        GameObject* q = c.CreateGameObject("Q");
        auto* qm = q->AddComponent<MeshRenderer>();
        qm->mesh = Mesh::Cube(2.0f);
        qm->shader = MeshRenderer::Shader::Custom;
        qm->customShader = path;
        qm->shaderParams = "tint=0.2,0.8,0.4";
        c.Start(); c.Update(0.0f); ApplySceneLight(c);
        const Vec3 eye{0, 0, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const std::vector<std::uint8_t> cp = rhitest::Bytes(r->RenderScene(c, vp, eye, 64, 64, clear), 64, 64);
        const std::size_t centre = ((std::size_t)32 * 64 + 32) * 4;
        std::printf("  custom surface pixel %d %d %d\n", cp[centre], cp[centre + 1], cp[centre + 2]);
        CHECK(std::abs((int)cp[centre] - 51) <= 3 && std::abs((int)cp[centre + 1] - 204) <= 3 && std::abs((int)cp[centre + 2] - 102) <= 3);
        std::remove(path.c_str());
    }

    TEST_STEP("shadow casters with an LOD Group draw one level coarser (visibility::ShadowLodBias)");
    {
        Scene s{"lod shadows"};
        AddLightFloor(s, 24.0f);
        const Mesh ball = Mesh::Sphere(0.45f, 24);
        for (int i = 0; i < 144; ++i) {
            GameObject* go = s.CreateGameObject("Ball");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(200, 150, 90);
            go->transform->localPosition = Vec3{(float)(i % 12) * 1.6f - 8.8f, 1.2f, (float)(i / 12) * 1.6f - 8.8f};
            go->AddComponent<LODGroup>()->Generate(mr->mesh);
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(60.0f, 30.0f, 0);
        const Vec3 eye{0, 9, 13};
        const int LW = 160, LH = 120;
        const Mat4 vp = Mat4::Perspective(50.0f, (float)LW / (float)LH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::GpuShadowCulling() = false;   // the CPU path: its triangle counts (indirect draws are not counted)
        // The shadow cache off: this step counts the shadow views' triangles, and a still scene's views are kept (not drawn)
        // after the first frame, which would leave only the colour pass's triangles to count.
        const bool cacheWas = r->Scene3D() ? r->Scene3D()->Screen().shadowCache : false;
        if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = false;
        auto run = [&](int bias, std::vector<std::uint8_t>& px, double& ms, std::uint64_t& tris) {
            visibility::ShadowLodBias() = bias;
            px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 12;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            tris = r->GetDevice()->LastFrame().triangles;
        };
        std::vector<std::uint8_t> same, coarse;
        double msSame = 0, msCoarse = 0;
        std::uint64_t trSame = 0, trCoarse = 0;
        run(0, same, msSame, trSame);
        run(1, coarse, msCoarse, trCoarse);
        run(0, same, msSame, trSame);   // again, in the other order's place, against the machine's drift
        int big = 0;
        const double mean = MeanAbs(same, coarse, &big);
        std::printf("  triangles drawn per frame: %llu with the camera's level, %llu one level coarser; %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.2f, %d pixels off by more than 40\n",
                    (unsigned long long)trSame, (unsigned long long)trCoarse, msSame, msCoarse, mean, big);
        CHECK(trCoarse < trSame);          // the shadow views draw fewer triangles
        CHECK(mean < 2.0);                 // and the picture barely changes
        visibility::ShadowLodBias() = 1;
        SceneRenderer::GpuShadowCulling() = true;
        ShadowsEnabled() = wasOn;
        if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = cacheWas;
    }

    // ---- physically based light: GGX highlights, metals, energy, the environment and the light probes ----
    // One sphere in front of the camera, a sun from above-front-left, the sky off unless a step turns it on.
    const int PW = 96, PH = 96;
    const Vec3 pEye{0, 0, 4.0f};
    const Mat4 pVp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(pEye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    auto sphereScene = [](Scene& sc, Color base, float metal, float specular, float shininess, float sunIntensity, float ambient) {
        GameObject* ball = sc.CreateGameObject("Ball");
        auto* mr = ball->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 48, 64);
        mr->color = base;
        mr->metallic = metal;
        mr->specular = specular;
        mr->shininess = shininess;
        GameObject* sun = sc.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = sunIntensity;
        l->ambient = ambient;
        // The light travels down and away from the camera (it comes from above, behind the camera, a little to the left).
        bool aimed = false;
        for (float pitch : {35.0f, -35.0f})
            for (float yaw : {25.0f, 205.0f, -25.0f, 155.0f}) {
                if (aimed) break;
                sun->transform->localRotation = Quat::Euler(pitch, yaw, 0);
                const Vec3 f = sun->transform->Forward();
                aimed = f.y < 0.0f && f.z < 0.0f && f.x > 0.0f;
            }
        sc.renderSettings.skybox = false;
        sc.renderSettings.tonemap = false;   // the plain path: colours in and out, no tone curve
        sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
    };
    auto renderBall = [&](Scene& sc) {
        sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
        return rhitest::Bytes(r->RenderScene(sc, pVp, pEye, PW, PH, clear), PW, PH);
    };
    // Pixels on the sphere (alpha 255) and its brightest one.
    auto onBall = [&](const std::vector<std::uint8_t>& px, std::size_t i) { return px[i * 4 + 3] == 255; };

    TEST_STEP("GGX: a smooth surface has a smaller, brighter highlight than a rough one");
    {
        // White metal spheres (F0 = 1: the highlight is all the light there is), the sun on against the sun off: the
        // difference is the sun's highlight alone. Its size: the pixels above half its peak.
        int area[2] = {0, 0};
        float peak[2] = {0, 0};
        const float shin[2] = {256.0f, 2.0f};   // roughness 0.30 and 0.84 (Pbr.hpp RoughnessFromShininess)
        for (int k = 0; k < 2; ++k) {
            Scene a{"ggx"}, b{"ggx no sun"};
            sphereScene(a, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, shin[k], 0.6f, 0.05f);
            sphereScene(b, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, shin[k], 0.0f, 0.05f);
            const std::vector<std::uint8_t> lit = renderBall(a), dark = renderBall(b);
            std::vector<float> d((std::size_t)PW * PH, 0.0f);
            for (std::size_t i = 0; i < d.size(); ++i)
                if (onBall(lit, i)) { d[i] = Luma(lit, i * 4) - Luma(dark, i * 4); peak[k] = std::max(peak[k], d[i]); }
            for (float v : d) area[k] += v > 0.5f * peak[k];
            if (shots) rhitest::SaveUpright(std::string(shots) + (k ? "/okr_pbr_rough.png" : "/okr_pbr_smooth.png"), rhitest::FlipRows(lit.data(), PW, PH), PW, PH);
        }
        std::printf("  the sun's highlight: smooth (roughness %.2f) peak %.1f, %d pixels above half of it; rough (%.2f) peak %.1f, %d pixels\n",
                    pbr::RoughnessFromShininess(shin[0]), peak[0], area[0], pbr::RoughnessFromShininess(shin[1]), peak[1], area[1]);
        CHECK(peak[0] > peak[1] + 20.0f);
        CHECK(peak[1] > 10.0f);
        CHECK(area[0] > 0 && area[0] * 4 < area[1]);
        // MeshRenderer::roughness (an import's glTF roughness) wins over the shininess: 1 with shininess 256 is rough.
        Scene a{"ggx roughness 1"}, b{"ggx roughness 1, no sun"};
        sphereScene(a, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, 256.0f, 0.6f, 0.05f);
        sphereScene(b, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, 256.0f, 0.0f, 0.05f);
        for (Scene* sc : {&a, &b})
            for (const auto& go : sc->Objects()) if (auto* mr = go->GetComponent<MeshRenderer>()) mr->roughness = 1.0f;
        const std::vector<std::uint8_t> lit = renderBall(a), dark = renderBall(b);
        float pk = 0.0f;
        int ar = 0;
        std::vector<float> d((std::size_t)PW * PH, 0.0f);
        for (std::size_t i = 0; i < d.size(); ++i)
            if (onBall(lit, i)) { d[i] = Luma(lit, i * 4) - Luma(dark, i * 4); pk = std::max(pk, d[i]); }
        for (float v : d) ar += v > 0.5f * pk;
        std::printf("  roughness 1 (shininess 256): peak %.1f, %d pixels above half of it\n", pk, ar);
        CHECK(pk < peak[0] - 20.0f && ar > area[0] * 4);
    }

    TEST_STEP("metal against dielectric: a metal's highlight takes its colour and it has no diffuse");
    {
        const Color red{0.9f, 0.15f, 0.1f, 1.0f};
        Scene m{"metal"}, d{"dielectric"}, m0{"metal, no sun"}, d0{"dielectric, no sun"};
        sphereScene(m, red, 1.0f, 0.5f, 64.0f, 1.0f, 0.05f);
        sphereScene(d, red, 0.0f, 0.5f, 64.0f, 1.0f, 0.05f);
        sphereScene(m0, red, 1.0f, 0.5f, 64.0f, 0.0f, 0.05f);
        sphereScene(d0, red, 0.0f, 0.5f, 64.0f, 0.0f, 0.05f);
        const std::vector<std::uint8_t> pm = renderBall(m), pd = renderBall(d), pm0 = renderBall(m0), pd0 = renderBall(d0);
        // The highlight's colour where it is not clipped: the pixel whose red rose most while staying under 200.
        std::size_t hm = 0, hd = 0;
        int bestM = -1, bestD = -1;
        for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) {
            if (!onBall(pm, i)) continue;
            const int rm = (int)pm[i * 4] - (int)pm0[i * 4];
            if (pm[i * 4] < 200 && rm > bestM) { bestM = rm; hm = i; }
            const int gd = (int)pd[i * 4 + 1] - (int)pd0[i * 4 + 1];
            if (pd[i * 4] < 255 && gd > bestD) { bestD = gd; hd = i; }
        }
        const int mR = (int)pm[hm * 4] - (int)pm0[hm * 4], mG = (int)pm[hm * 4 + 1] - (int)pm0[hm * 4 + 1];
        const int dR = (int)pd[hd * 4] - (int)pd0[hd * 4], dG = (int)pd[hd * 4 + 1] - (int)pd0[hd * 4 + 1];
        // A lit point away from the highlight: left of the centre.
        const std::size_t side = (std::size_t)(PH / 2) * PW + (std::size_t)(PW / 2 - 14);
        std::printf("  the sun adds to the metal %d red, %d green; to the non-metal %d red, %d green; beside the highlight: metal %d %d %d, non-metal %d %d %d\n",
                    mR, mG, dR, dG, pm[side * 4], pm[side * 4 + 1], pm[side * 4 + 2], pd[side * 4], pd[side * 4 + 1], pd[side * 4 + 2]);
        CHECK(mR > 40 && mG * 3 < mR);                         // the metal's highlight is red (F0 = its colour)
        CHECK(dG > 40);                                         // the non-metal's adds white: green rises too
        CHECK(Luma(pm, side * 4) + 20.0f < Luma(pd, side * 4)); // no diffuse on the metal
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_pbr_metal.png", rhitest::FlipRows(pm.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_pbr_dielectric.png", rhitest::FlipRows(pd.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("white furnace: a sphere inside an even grey sky with the same ambient shows that grey (energy kept)");
    {
        // No light, the sky one grey C everywhere and the ambient C: a non-metal shows C at every angle and roughness
        // (what it reflects of the environment it does not also diffuse); a white metal shows C too, now that the light
        // lost by one-bounce GGX (C x (1 - A - B) of Pbr.hpp EnvironmentBrdf) is added back by the multiple-scattering
        // compensation (Fdez-Aguera 2019).
        const float C = 0.5f;
        struct Case { float metal, shin; const char* name; };
        const Case cases[3] = {{0.0f, 256.0f, "smooth non-metal"}, {0.0f, 2.0f, "rough non-metal"}, {1.0f, 2.0f, "rough white metal"}};
        for (const Case& c : cases) {
            Scene s{"furnace"};
            sphereScene(s, Color::White, c.metal, 0.5f, c.shin, 0.0f, C);
            s.renderSettings.skybox = true;
            s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            s.renderSettings.skyTop = s.renderSettings.skyHorizon = s.renderSettings.skyBottom = Color{C, C, C, 1.0f};
            const std::vector<std::uint8_t> px = renderBall(s);
            CHECK(r->Scene3D()->LastStats().environment);
            double sum = 0; int n = 0, worst = 0;
            for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) {
                if (!onBall(px, i)) continue;
                for (int k = 0; k < 3; ++k) { sum += px[i * 4 + k]; worst = std::max(worst, std::abs((int)px[i * 4 + k] - (int)px[i * 4])); }
                ++n;
            }
            const double mean = n ? sum / (3.0 * n) : 0.0;
            const std::size_t centre = (std::size_t)(PH / 2) * PW + PW / 2;
            const float want = C * 255.0f;
            float A = 0, B = 0;   // what one bounce alone would give the metal's centre (n.v about 1)
            pbr::EnvironmentBrdf(0.984f, pbr::RoughnessFromShininess(c.shin), 256, A, B);
            std::printf("  %s: mean %.1f over %d pixels, centre %d (expected %.1f; one bounce alone %.1f), grey within %d\n",
                        c.name, mean, n, px[centre * 4], want, want * (A + B), worst);
            CHECK(n > 1000);
            CHECK(std::abs((float)px[centre * 4] - want) <= 4.0f);
            CHECK(worst <= 3);
            CHECK(std::fabs(mean - want) <= 4.0);
        }
    }

    // ---- the richer material models (MeshRenderer clearCoat, sheen*, subsurface*, anisotropy*, emissiveStrength/Nits) ----
    auto eachMr = [](Scene& sc, const std::function<void(MeshRenderer&)>& fn) {
        for (const auto& go : sc.Objects()) if (auto* mr = go->GetComponent<MeshRenderer>()) fn(*mr);
    };
    // Aim the scene's sun: travelling toward the camera (from behind the ball) when `fromBehind`.
    auto aimSun = [](Scene& sc, bool fromBehind) {
        for (const auto& go : sc.Objects())
            if (go->GetComponent<Light>()) {
                bool aimed = false;
                for (float pitch : {20.0f, -20.0f})
                    for (float yaw : {0.0f, 180.0f, 20.0f, 160.0f, -20.0f, 200.0f}) {
                        if (aimed) break;
                        go->transform->localRotation = Quat::Euler(pitch, yaw, 0);
                        const Vec3 f = go->transform->Forward();
                        aimed = f.y < 0.0f && (fromBehind ? f.z > 0.5f : f.z < -0.5f);
                    }
            }
    };
    auto ballMeanLuma = [&](const std::vector<std::uint8_t>& px) {
        double s = 0; int n = 0;
        for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) if (onBall(px, i)) { s += Luma(px, i * 4); ++n; }
        return n ? s / n : 0.0;
    };

    TEST_STEP("clear coat: a sharp second highlight on a rough base; the white furnace still keeps the grey");
    {
        const Color base{0.45f, 0.06f, 0.05f, 1.0f};
        Scene off{"coat off"}, on{"coat on"};
        sphereScene(off, base, 0.0f, 0.5f, 2.0f, 1.0f, 0.05f);
        sphereScene(on, base, 0.0f, 0.5f, 2.0f, 1.0f, 0.05f);
        eachMr(on, [](MeshRenderer& mr) { mr.clearCoat = 1.0f; mr.clearCoatRoughness = 0.05f; });
        const std::vector<std::uint8_t> a = renderBall(off), b = renderBall(on);
        float pa = 0, pb = 0;
        for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) if (onBall(a, i)) { pa = std::max(pa, Luma(a, i * 4)); pb = std::max(pb, Luma(b, i * 4)); }
        std::printf("  brightest point: coat off %.1f, on %.1f\n", pa, pb);
        CHECK(pb > pa + 60.0f);
        // Furnace (no light, grey sky C, ambient C): the coat's reflection takes from the layer below what it adds.
        const float C = 0.5f;
        for (float cr : {0.05f, 0.5f}) {
            Scene f{"coat furnace"};
            sphereScene(f, Color::White, 0.0f, 0.5f, 2.0f, 0.0f, C);
            f.renderSettings.skybox = true;
            f.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            f.renderSettings.skyTop = f.renderSettings.skyHorizon = f.renderSettings.skyBottom = Color{C, C, C, 1.0f};
            eachMr(f, [cr](MeshRenderer& mr) { mr.clearCoat = 1.0f; mr.clearCoatRoughness = cr; });
            const std::vector<std::uint8_t> px = renderBall(f);
            const double mean = ballMeanLuma(px);
            std::printf("  furnace with a clear coat of roughness %.2f: mean %.1f (expected %.1f)\n", cr, mean, C * 255.0f);
            CHECK(std::fabs(mean - C * 255.0) <= 6.0);
        }
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_coat_off.png", rhitest::FlipRows(a.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_coat_on.png", rhitest::FlipRows(b.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("sheen: a cloth's bright rim at grazing angles, little change facing the light");
    {
        Scene off{"sheen off"}, on{"sheen on"};
        sphereScene(off, Color{0.08f, 0.08f, 0.2f, 1.0f}, 0.0f, 0.0f, 2.0f, 1.0f, 0.02f);
        sphereScene(on, Color{0.08f, 0.08f, 0.2f, 1.0f}, 0.0f, 0.0f, 2.0f, 1.0f, 0.02f);
        aimSun(off, false); aimSun(on, false);   // light from behind the camera: the rim is where the sheen is
        eachMr(on, [](MeshRenderer& mr) { mr.sheenColor = Color{1.0f, 1.0f, 1.0f, 1.0f}; mr.sheenRoughness = 0.4f; });
        const std::vector<std::uint8_t> a = renderBall(off), b = renderBall(on);
        // The ball's centre and radius from its pixels; rim = the outer 15 %, middle = the inner 40 %.
        double cx = 0, cy = 0; int n = 0;
        for (int y = 0; y < PH; ++y) for (int x = 0; x < PW; ++x) if (onBall(a, (std::size_t)y * PW + x)) { cx += x; cy += y; ++n; }
        cx /= std::max(n, 1); cy /= std::max(n, 1);
        const double rad = std::sqrt(n / 3.14159265);
        double rimA = 0, rimB = 0, midA = 0, midB = 0; int nr = 0, nm = 0;
        for (int y = 0; y < PH; ++y) for (int x = 0; x < PW; ++x) {
            const std::size_t i = (std::size_t)y * PW + x;
            if (!onBall(a, i) || !onBall(b, i)) continue;
            const double d = std::hypot(x - cx, y - cy) / rad;
            if (d > 0.85) { rimA += Luma(a, i * 4); rimB += Luma(b, i * 4); ++nr; }
            else if (d < 0.4) { midA += Luma(a, i * 4); midB += Luma(b, i * 4); ++nm; }
        }
        rimA /= std::max(nr, 1); rimB /= std::max(nr, 1); midA /= std::max(nm, 1); midB /= std::max(nm, 1);
        std::printf("  rim: sheen off %.1f, on %.1f; middle: off %.1f, on %.1f\n", rimA, rimB, midA, midB);
        CHECK(rimB > rimA + 8.0);
        CHECK(rimB - rimA > 2.0 * (midB - midA));
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_sheen_off.png", rhitest::FlipRows(a.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_sheen_on.png", rhitest::FlipRows(b.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("subsurface: lit from behind, a thin ball lets red light through; a thick one much less");
    {
        Scene off{"sss off"}, thin{"sss thin"}, thick{"sss thick"};
        for (Scene* sc : {&off, &thin, &thick}) { sphereScene(*sc, Color{0.9f, 0.8f, 0.7f, 1.0f}, 0.0f, 0.5f, 8.0f, 1.5f, 0.02f); aimSun(*sc, true); }
        eachMr(thin, [](MeshRenderer& mr) { mr.subsurface = 1.0f; mr.thickness = 0.02f; });
        eachMr(thick, [](MeshRenderer& mr) { mr.subsurface = 1.0f; mr.thickness = 0.5f; });
        const std::vector<std::uint8_t> a = renderBall(off), b = renderBall(thin), c = renderBall(thick);
        auto meanRed = [&](const std::vector<std::uint8_t>& px) {
            double s = 0; int n = 0;
            for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) if (onBall(px, i)) { s += px[i * 4]; ++n; }
            return n ? s / n : 0.0;
        };
        const double ra = meanRed(a), rb = meanRed(b), rc = meanRed(c);
        std::printf("  mean red over the ball seen from the dark side: off %.1f, thin %.1f, thick %.1f\n", ra, rb, rc);
        CHECK(rb > ra + 15.0);
        CHECK(rc < rb - 10.0);
        CHECK(rc >= ra - 1.0);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_sss_off.png", rhitest::FlipRows(a.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_sss_on.png", rhitest::FlipRows(b.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("brushed highlights (GGX anisotropy along the mesh's tangent): the highlight stretches, turned 90 degrees the other way");
    {
        // The highlight's shape: the spread of the pixels above half its peak along x and along y.
        auto shape = [&](float aniso, float rotDeg, std::vector<std::uint8_t>* keep) {
            Scene a{"aniso"}, b{"aniso no sun"};
            sphereScene(a, Color{0.9f, 0.9f, 0.9f, 1.0f}, 1.0f, 0.5f, 64.0f, 0.8f, 0.02f);
            sphereScene(b, Color{0.9f, 0.9f, 0.9f, 1.0f}, 1.0f, 0.5f, 64.0f, 0.0f, 0.02f);
            for (Scene* sc : {&a, &b}) eachMr(*sc, [&](MeshRenderer& mr) { mr.anisotropy = aniso; mr.anisotropyRotation = rotDeg; });
            const std::vector<std::uint8_t> lit = renderBall(a), dark = renderBall(b);
            std::vector<float> d((std::size_t)PW * PH, 0.0f);
            float pk = 0;
            for (std::size_t i = 0; i < d.size(); ++i) if (onBall(lit, i)) { d[i] = Luma(lit, i * 4) - Luma(dark, i * 4); pk = std::max(pk, d[i]); }
            double sx = 0, sy = 0, sxx = 0, syy = 0, w = 0;
            for (int y = 0; y < PH; ++y) for (int x = 0; x < PW; ++x) {
                const float v = d[(std::size_t)y * PW + x];
                if (v <= 0.5f * pk) continue;
                sx += x; sy += y; sxx += (double)x * x; syy += (double)y * y; w += 1;
            }
            if (keep) *keep = lit;
            if (w < 2) return 1.0;
            const double vx = sxx / w - (sx / w) * (sx / w), vy = syy / w - (sy / w) * (sy / w);
            return std::sqrt(std::max(vx, 0.01) / std::max(vy, 0.01));
        };
        std::vector<std::uint8_t> isoPx, anPx, an90Px;
        const double iso = shape(0.0f, 0.0f, &isoPx), along = shape(0.85f, 0.0f, &anPx), across = shape(0.85f, 90.0f, &an90Px);
        std::printf("  the highlight's width over its height: none %.2f, brushed %.2f, brushed turned 90 degrees %.2f\n", iso, along, across);
        CHECK(std::fabs(std::log(along / iso)) > std::log(1.4));
        CHECK(std::fabs(std::log(across / iso)) > std::log(1.4));
        CHECK((along - iso) * (across - iso) < 0.0);   // the stretch turns with the rotation
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_aniso_off.png", rhitest::FlipRows(isoPx.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_aniso_on.png", rhitest::FlipRows(anPx.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_mat_aniso_90.png", rhitest::FlipRows(an90Px.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("glow strength and glow in nits: the emissive colour scaled, the nits on the lights' lux scale");
    {
        auto glow = [&](float strength, float nits) {
            Scene sc{"glow"};
            sphereScene(sc, Color::Black, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f);
            eachMr(sc, [&](MeshRenderer& mr) { mr.emissive = Color{0.2f, 0.1f, 0.05f, 1.0f}; mr.emissiveStrength = strength; mr.emissiveNits = nits; });
            const std::vector<std::uint8_t> px = renderBall(sc);
            const std::size_t centre = (std::size_t)(PH / 2) * PW + PW / 2;
            return (int)px[centre * 4];
        };
        const int one = glow(1.0f, 0.0f), three = glow(3.0f, 0.0f);
        // pi * nits / 20000 lux (no real-world lights: the default reference) = 2.
        const float nits2 = 2.0f * kDefaultReferenceLux / 3.14159265f;
        const int two = glow(2.0f, 0.0f), twoNits = glow(1.0f, nits2);
        std::printf("  centre red: strength 1 -> %d, 2 -> %d, 3 -> %d; %.0f nits -> %d\n", one, two, three, nits2, twoNits);
        CHECK(std::abs(one - 51) <= 3);
        CHECK(std::abs(three - 153) <= 5);
        CHECK(std::abs(twoNits - two) <= 2);
    }

    TEST_STEP("decals: a projected decal colours only inside its box, fades with the angle, follows a moving parent");
    {
        const Vec3 dEye{0, 7.0f, 0};
        const Mat4 dVp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(dEye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
        auto column = [&](const Vec3& p) {
            const Vec4 c = dVp * Vec4{p.x, p.y, p.z, 1.0f};
            return (c.x / c.w * 0.5f + 0.5f) * PW;
        };
        auto pointDown = [](GameObject* go) {
            for (float pitch : {90.0f, -90.0f}) {
                go->transform->localRotation = Quat::Euler(pitch, 0, 0);
                if (go->transform->Forward().y < -0.99f) return;
            }
        };
        // A grey floor seen from above, lit from above; `withBall` puts a white ball on it instead.
        auto floorScene = [&](Scene& sc, bool withBall) {
            GameObject* fl = sc.CreateGameObject("Floor");
            auto* mr = fl->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = Color{0.6f, 0.6f, 0.6f, 1.0f};
            fl->transform->localScale = Vec3{10.0f, 0.2f, 10.0f};
            if (withBall) {
                GameObject* b = sc.CreateGameObject("Ball");
                auto* bm = b->AddComponent<MeshRenderer>();
                bm->mesh = Mesh::Sphere(1.0f, 48, 64);
                bm->color = Color{0.9f, 0.9f, 0.9f, 1.0f};
                b->transform->localPosition = Vec3{0, 0.1f, 0};
            }
            GameObject* sun = sc.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 0.7f; l->ambient = 0.3f; l->castShadows = false;
            pointDown(sun);
            sc.renderSettings.skybox = false;
            sc.renderSettings.tonemap = false;
            sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        };
        auto addDecal = [&](Scene& sc, GameObject* parent) {
            GameObject* go = sc.CreateGameObject("Stain");
            if (parent) go->transform->SetParent(parent->transform, false);
            go->transform->localPosition = Vec3{0, 0.8f, 0};
            pointDown(go);
            auto* d = go->AddComponent<Decal>();
            d->tint = Color{1.0f, 0.0f, 0.0f, 1.0f};
            d->size = Vec3{2.0f, 2.0f, 1.5f};
            return d;
        };
        auto render = [&](Scene& sc) {
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            return rhitest::Bytes(r->RenderScene(sc, dVp, dEye, PW, PH, clear), PW, PH);
        };
        auto red = [](const std::vector<std::uint8_t>& px, std::size_t i) { return (int)px[i * 4] - (int)px[i * 4 + 1]; };

        // 1. Only inside the box: the box's footprint on the floor, columns lo..hi (and the same rows, it is square).
        Scene plain{"no decal"}, withD{"decal"};
        floorScene(plain, false); floorScene(withD, false);
        addDecal(withD, nullptr);
        const std::vector<std::uint8_t> p0 = render(plain), p1 = render(withD);
        const float lo = column(Vec3{-1.0f, 0.1f, 0}), hi = column(Vec3{1.0f, 0.1f, 0});
        const float flo = std::min(lo, hi), fhi = std::max(lo, hi), mid = 0.5f * (flo + fhi);
        int inside = 0, insideRed = 0, outsideRed = 0;
        for (int y = 0; y < PH; ++y) for (int x = 0; x < PW; ++x) {
            const std::size_t i = (std::size_t)y * PW + x;
            const float dx = std::fabs(x + 0.5f - mid), dy = std::fabs(y + 0.5f - PH * 0.5f), half = 0.5f * (fhi - flo);
            const bool isRed = red(p1, i) > 60;
            if (dx < half - 1.5f && dy < half - 1.5f) { ++inside; insideRed += isRed; }
            else if (dx > half + 1.5f || dy > half + 1.5f) outsideRed += isRed || std::abs((int)p1[i * 4] - (int)p0[i * 4]) > 2;
        }
        std::printf("  the box covers columns %.1f..%.1f: %d of %d pixels inside it red, %d red outside; decals drawn %d\n",
                    flo, fhi, insideRed, inside, outsideRed, r->Scene3D()->FrameDecalCount());
        CHECK(inside > 100 && insideRed == inside);
        CHECK(outsideRed == 0);
        CHECK(r->Scene3D()->FrameDecalCount() == 1);

        // 2. The angle fade on a ball: full where the surface faces the projector within (max angle - angle fade), none
        //    past the max angle, in between between.
        Scene bPlain{"ball"}, bDecal{"ball decal"};
        floorScene(bPlain, true); floorScene(bDecal, true);
        Decal* bd = addDecal(bDecal, nullptr);
        bd->size = Vec3{3.0f, 3.0f, 3.0f};
        bd->maxAngle = 40.0f; bd->angleFade = 20.0f;   // full up to 20 degrees, none past 40
        for (const auto& go : bDecal.Objects()) if (go->name == "Stain") go->transform->localPosition = Vec3{0, 1.6f, 0};
        const std::vector<std::uint8_t> b0 = render(bPlain), b1 = render(bDecal);
        // How much of the decal (0..1) at a point of the ball turned `deg` degrees from the top, averaged left and right.
        auto amount = [&](float deg) {
            const float s = std::sin(deg * 0.0174532925f), c = std::cos(deg * 0.0174532925f);
            float sum = 0;
            for (float side : {-1.0f, 1.0f}) {
                const int x = (int)column(Vec3{side * s, 0.1f + c, 0});
                const std::size_t i = (std::size_t)(PH / 2) * PW + (std::size_t)std::min(std::max(x, 0), PW - 1);
                // The ball is grey-white: green falls as the red decal comes in (green of the decal: 0).
                sum += b0[i * 4 + 1] > 0 ? 1.0f - (float)b1[i * 4 + 1] / (float)b0[i * 4 + 1] : 0.0f;
            }
            return sum * 0.5f;
        };
        const float a10 = amount(10.0f), a30 = amount(30.0f), a50 = amount(50.0f);
        std::printf("  decal amount on the ball: 10 degrees %.2f, 30 degrees %.2f, 50 degrees %.2f (max 40, fade 20)\n", a10, a30, a50);
        CHECK(a10 > 0.9f);
        CHECK(a30 > 0.15f && a30 < 0.85f);
        CHECK(a50 < 0.05f);

        // 3. Parented: the decal moves with its parent (no Project needed).
        Scene mv{"moving"};
        floorScene(mv, false);
        GameObject* cart = mv.CreateGameObject("Cart");
        addDecal(mv, cart);
        auto centreColumn = [&](const std::vector<std::uint8_t>& px) {
            double s = 0; int n = 0;
            for (int x = 0; x < PW; ++x) { const std::size_t i = (std::size_t)(PH / 2) * PW + x; if (red(px, i) > 60) { s += x + 0.5; ++n; } }
            return n ? s / n : -1.0;
        };
        const std::vector<std::uint8_t> m0 = render(mv);
        const double c0 = centreColumn(m0);
        cart->transform->localPosition = Vec3{1.5f, 0, 0};
        mv.Update(0.0f);
        const std::vector<std::uint8_t> m1 = rhitest::Bytes(r->RenderScene(mv, dVp, dEye, PW, PH, clear), PW, PH);
        const double c1 = centreColumn(m1);
        const double want0 = column(Vec3{0, 0.1f, 0}), want1 = column(Vec3{1.5f, 0.1f, 0});
        std::printf("  the red patch's middle column: %.1f (expected %.1f), after the parent moved %.1f (expected %.1f)\n", c0, want0, c1, want1);
        CHECK(std::fabs(c0 - want0) < 1.5);
        CHECK(std::fabs(c1 - want1) < 1.5);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_decal_floor.png", rhitest::FlipRows(p1.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_decal_ball.png", rhitest::FlipRows(b1.data(), PW, PH), PW, PH);
        }
    }

    // ---- transmission (MeshRenderer::transmission, ior, thickness, attenuation): glass refracting the frame behind ----
    {
        const int GW = 128, GH = 96;
        const Vec3 gEye{0, 0, 4.0f};
        const Mat4 gVp = Mat4::Perspective(40.0f, (float)GW / GH, 0.1f, 50.0f) * Mat4::LookAt(gEye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const Mat4 gInv = gVp.Inverse();
        const float wallZ = -0.6f;   // the backdrop's front face
        // A backdrop, black left of x = 0 and white right of it (unlit: its colour is the pixel), and a slab of glass in
        // front, turned `yawDeg` about y. The slab's material: no specular (the pixel is the refracted frame alone).
        auto glassScene = [&](Scene& sc, float yawDeg, float ior, float thick, float rough, Color att, float attDist, bool slab) {
            for (int side = 0; side < 2; ++side) {
                GameObject* w = sc.CreateGameObject(side ? "White" : "Black");
                auto* m = w->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->unlit = true;
                m->color = side ? Color::White : Color::Black;
                w->transform->localScale = Vec3{10.0f, 10.0f, 0.2f};
                w->transform->localPosition = Vec3{side ? 5.0f : -5.0f, 0.0f, wallZ - 0.1f};
            }
            if (slab) {
                GameObject* g = sc.CreateGameObject("Glass");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f);
                m->color = Color::White;
                m->specular = 0.0f; m->metallic = 0.0f; m->roughness = rough;
                m->transmission = 1.0f; m->ior = ior; m->thickness = thick;
                m->attenuationColor = att; m->attenuationDistance = attDist;
                g->transform->localScale = Vec3{1.6f, 1.6f, 0.1f};
                g->transform->localRotation = Quat::Euler(0, yawDeg, 0);
            }
            GameObject* sun = sc.CreateGameObject("Sun");
            sun->AddComponent<Light>()->intensity = 0.0f;
            sc.renderSettings.skybox = false;
            sc.renderSettings.tonemap = false;
            sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        };
        auto renderGlass = [&](Scene& sc) {
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            return rhitest::Bytes(r->RenderScene(sc, gVp, gEye, GW, GH, clear), GW, GH);
        };
        // The white edge along the middle row: the fractional column where the red channel crosses 128 (left to right),
        // and how many columns the change takes (between 10 % and 90 %).
        auto edgeOf = [&](const std::vector<std::uint8_t>& px, float* width) {
            const std::size_t row = (std::size_t)(GH / 2) * GW;
            float at = -1.0f;
            int lo = -1, hi = -1;
            for (int x = 0; x + 1 < GW; ++x) {
                const float a = px[(row + x) * 4], b = px[(row + x + 1) * 4];
                if (at < 0.0f && a < 128.0f && b >= 128.0f) at = x + 0.5f + (128.0f - a) / std::max(b - a, 1.0f);
                if (lo < 0 && b >= 25.5f) lo = x + 1;
                if (hi < 0 && b >= 229.5f) hi = x + 1;
            }
            if (width) *width = (float)(hi - lo);
            return at;
        };
        auto column = [&](const Vec3& p) { const Vec4 c = gVp * Vec4{p.x, p.y, p.z, 1.0f}; return (c.x / c.w * 0.5f + 0.5f) * GW; };
        // The model's prediction (Pbr.hpp TransmissionExit, as lit computes it): the column whose ray, entering the slab's
        // front face, leaves at a point seen where the backdrop's edge is.
        auto predicted = [&](float yawDeg, float ior, float thick) {
            const Quat q = Quat::Euler(0, yawDeg, 0);
            const Vec3 n = (q * Vec3{0, 0, 1}).Normalized();
            const Vec3 face = n * 0.05f;
            const float edgeCol = column(Vec3{0, 0, wallZ});
            float prev = -1e9f, prevX = 0.0f;
            for (float x = 0.0f; x < (float)GW; x += 0.02f) {
                const float ndc = x / GW * 2.0f - 1.0f;
                const Vec4 a = gInv * Vec4{ndc, 0.0f, -1.0f, 1.0f}, b = gInv * Vec4{ndc, 0.0f, 1.0f, 1.0f};
                const Vec3 pa{a.x / a.w, a.y / a.w, a.z / a.w}, pb{b.x / b.w, b.y / b.w, b.z / b.w};
                const Vec3 d = (pb - pa).Normalized();
                const float t = Vec3::Dot(face - pa, n) / Vec3::Dot(d, n);
                const Vec3 p = pa + d * t;
                const Vec3 exitP = pbr::TransmissionExit(p, (gEye - p).Normalized(), n, ior, thick);
                const float diff = column(exitP) - edgeCol;
                if (prev < 0.0f && diff >= 0.0f) return prevX + (x - prevX) * (-prev / std::max(diff - prev, 1e-6f));
                prev = diff; prevX = x;
            }
            return -1.0f;
        };

        TEST_STEP("transmission: a glass slab shifts the scene behind by the offset its index of refraction gives (Snell's law)");
        {
            Scene none{"no glass"};
            glassScene(none, 0.0f, 1.5f, 0.3f, 0.0f, Color::White, 0.0f, false);
            const float bare = edgeOf(renderGlass(none), nullptr);
            float measured[3], expect[3];
            const float iors[3] = {1.0f, 1.5f, 2.0f};
            std::vector<std::uint8_t> keep;
            for (int k = 0; k < 3; ++k) {
                Scene g{"glass"};
                glassScene(g, 35.0f, iors[k], 0.3f, 0.0f, Color::White, 0.0f, true);
                const std::vector<std::uint8_t> px = renderGlass(g);
                measured[k] = edgeOf(px, nullptr);
                expect[k] = predicted(35.0f, iors[k], 0.3f);
                if (k == 1) keep = px;
            }
            std::printf("  the backdrop's edge at column %.2f without glass; through the slab turned 35 degrees: ior 1.0 %.2f (expected %.2f),"
                        " 1.5 %.2f (%.2f), 2.0 %.2f (%.2f); see-through items %u, frame copied %d\n", bare, measured[0], expect[0],
                        measured[1], expect[1], measured[2], expect[2], r->Scene3D()->LastStats().transmissive, (int)r->Scene3D()->LastStats().refraction);
            CHECK(r->Scene3D()->LastStats().refraction && r->Scene3D()->LastStats().transmissive == 1);
            CHECK(std::fabs(measured[0] - bare) < 1.0f);   // ior 1: straight through
            for (int k = 0; k < 3; ++k) CHECK(std::fabs(measured[k] - expect[k]) < 1.0f);
            CHECK(std::fabs(measured[1] - bare) > 2.0f && std::fabs(measured[2] - bare) > std::fabs(measured[1] - bare));
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_glass_slab.png", rhitest::FlipRows(keep.data(), GW, GH), GW, GH);
        }

        TEST_STEP("transmission: tinted glass absorbs by Beer-Lambert (a thick block more than a thin one); rough glass blurs");
        {
            const Color att{1.0f, 0.5f, 0.25f, 1.0f};
            int green[2], blue[2];
            const float thick[2] = {0.05f, 0.4f};
            for (int k = 0; k < 2; ++k) {
                Scene g{"tint"};
                glassScene(g, 0.0f, 1.5f, thick[k], 0.0f, att, 0.2f, true);
                const std::vector<std::uint8_t> px = renderGlass(g);
                const std::size_t at = ((std::size_t)(GH / 2) * GW + (std::size_t)(GW / 2 + 12)) * 4;   // white behind
                green[k] = px[at + 1]; blue[k] = px[at + 2];
            }
            const float wantG[2] = {255.0f * pbr::VolumeTransmittance(0.5f, 0.2f, thick[0]), 255.0f * pbr::VolumeTransmittance(0.5f, 0.2f, thick[1])};
            const float wantB[2] = {255.0f * pbr::VolumeTransmittance(0.25f, 0.2f, thick[0]), 255.0f * pbr::VolumeTransmittance(0.25f, 0.2f, thick[1])};
            std::printf("  white seen through tinted glass (0.5 green, 0.25 blue after 0.2 m): 0.05 m thick green %d blue %d (expected %.0f %.0f),"
                        " 0.4 m green %d blue %d (expected %.0f %.0f)\n", green[0], blue[0], wantG[0], wantB[0], green[1], blue[1], wantG[1], wantB[1]);
            for (int k = 0; k < 2; ++k) CHECK(std::fabs(green[k] - wantG[k]) <= 4.0f && std::fabs(blue[k] - wantB[k]) <= 4.0f);
            CHECK(green[1] + 60 < green[0]);
            float wSmooth = 0, wRough = 0;
            Scene s0{"smooth"}, s1{"rough"};
            glassScene(s0, 0.0f, 1.0f, 0.1f, 0.0f, Color::White, 0.0f, true);
            glassScene(s1, 0.0f, 1.0f, 0.1f, 0.6f, Color::White, 0.0f, true);
            const std::vector<std::uint8_t> p0 = renderGlass(s0), p1 = renderGlass(s1);
            edgeOf(p0, &wSmooth); edgeOf(p1, &wRough);
            std::printf("  the edge behind smooth glass takes %.0f columns, behind rough glass (roughness 0.6) %.0f\n", wSmooth, wRough);
            CHECK(wSmooth <= 2.0f);
            CHECK(wRough >= wSmooth + 2.0f);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_glass_rough.png", rhitest::FlipRows(p1.data(), GW, GH), GW, GH);
        }
    }

    // ---- water (Render/OkayRenderer/Water.hpp, lit WATER; docs/rendering/okay_renderer.md "Water") ----
    {
        SceneRenderer* wsc = r->Scene3D();
        // A water square at y = 0 (its look neutral unless a step sets it), lit by a flat ambient only, no sky.
        auto waterOnly = [&](Scene& sc, float ambient) {
            GameObject* go = sc.CreateGameObject("Water");
            auto* w = go->AddComponent<Water>();
            w->size = 40.0f; w->resolution = 64;
            w->realisticLook = true; w->ripples = 0.0f;
            w->style = Water::WaveStyle::Calm; w->waveHeight = 0.0f;
            w->shallowColor = Color::Black; w->deepColor = Color::Black; w->foamColor = Color::White;
            w->clarity = 4.0f; w->foamAmount = 0.0f; w->shoreFoamWidth = 0.0f; w->causticStrength = 0.0f;
            w->underwaterEffect = false; w->interactive = false;
            GameObject* sun = sc.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 0.0f; l->ambient = ambient; l->castShadows = false;
            sc.renderSettings.skybox = false;
            sc.renderSettings.tonemap = false;
            sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
            return w;
        };
        auto floorAt = [&](Scene& sc, float topY, float x0, float x1, Color c) {
            GameObject* f = sc.CreateGameObject("Floor");
            auto* m = f->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f); m->unlit = true; m->color = c;
            f->transform->localScale = Vec3{x1 - x0, 0.2f, 40.0f};
            f->transform->localPosition = Vec3{(x0 + x1) * 0.5f, topY - 0.1f, 0.0f};
        };
        auto renderAt = [&](Scene& sc, const Mat4& vp, const Vec3& eye, int W, int H) {
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            return rhitest::Bytes(r->RenderScene(sc, vp, eye, W, H, clear), W, H);
        };
        const bool waterKeep = SceneRenderer::WaterSurfaces();
        SceneRenderer::WaterSurfaces() = true;

        TEST_STEP("water: absorption follows Beer-Lambert across depths (white bottom seen straight down through clear water)");
        {
            const int W = 32, H = 32;
            const Vec3 eye{0.0f, 6.0f, 0.0f};
            const Mat4 vp = Mat4::Perspective(20.0f, 1.0f, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
            const ws::RGB sigma = ws::Absorption(4.0f);
            const float depths[4] = {0.5f, 1.0f, 2.0f, 3.0f};
            for (float d : depths) {
                Scene sc{"absorption"};
                waterOnly(sc, 0.0f);
                floorAt(sc, -d, -20.0f, 20.0f, Color::White);
                const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
                const std::size_t at = ((std::size_t)(H / 2) * W + W / 2) * 4;
                // The pixel is the bottom's white x T (no water colour scattered in: it is black) x (1 - the 2 % reflected).
                const float want[3] = {255.0f * std::exp(-sigma.r * d) * 0.98f, 255.0f * std::exp(-sigma.g * d) * 0.98f, 255.0f * std::exp(-sigma.b * d) * 0.98f};
                std::printf("  %.1f m of water: %d %d %d (Beer-Lambert %.0f %.0f %.0f); water items %u, distances %d\n", d, px[at], px[at + 1], px[at + 2],
                            want[0], want[1], want[2], wsc->LastStats().waterItems, (int)wsc->LastStats().refraction);
                CHECK(wsc->LastStats().waterItems == 1);
                for (int c = 0; c < 3; ++c) CHECK(std::fabs((float)px[at + c] - want[c]) <= 5.0f);
            }
        }

        TEST_STEP("water: refraction moves an edge on the bottom to the row Snell's law (1.333) gives; off, it stays put");
        {
            const int W = 64, H = 128;
            const Vec3 eye{0.0f, 3.0f, 0.0f};
            const Vec3 at{2.0f, -1.0f, 0.0f};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 60.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
            const Mat4 inv = vp.Inverse();
            const float d = 1.5f, edgeX = 2.5f;
            auto shot = [&](bool refr) {
                Scene sc{"refraction"};
                Water* w = waterOnly(sc, 0.0f);
                w->clarity = 1000.0f;   // (clear: the edge's contrast stays)
                floorAt(sc, -d, -20.0f, edgeX, Color::Black);
                floorAt(sc, -d, edgeX, 20.0f, Color::White);
                wsc->Screen().water.refraction = refr;
                const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
                wsc->Screen().water.refraction = true;
                return px;
            };
            // The middle column (looking along +x: lower rows are nearer, black; higher rows reach past the edge, white):
            // the fractional row (counted from the bottom) where green crosses 128.
            auto edgeCol = [&](const std::vector<std::uint8_t>& px) {
                for (int y = 0; y + 1 < H; ++y) {
                    const int ra = H - 1 - y, rb = H - 2 - y;   // rows from the top
                    const float a = px[((std::size_t)ra * W + W / 2) * 4 + 1], b = px[((std::size_t)rb * W + W / 2) * 4 + 1];
                    if (a < 128.0f && b >= 128.0f) return y + 0.5f + (128.0f - a) / std::max(b - a, 1.0f);
                }
                return -1.0f;
            };
            // Where the edge should show: the row whose ray, bent at y = 0 by Snell's law into water, lands at x = edgeX.
            auto predict = [&](bool refr) {
                float prev = -1e9f, prevY = 0.0f;
                for (float y = 0.0f; y < (float)H; y += 0.01f) {
                    const float ndc = y / H * 2.0f - 1.0f;
                    const Vec4 a = inv * Vec4{0.0f, ndc, -1.0f, 1.0f}, b = inv * Vec4{0.0f, ndc, 1.0f, 1.0f};
                    const Vec3 pa{a.x / a.w, a.y / a.w, a.z / a.w}, pb{b.x / b.w, b.y / b.w, b.z / b.w};
                    const Vec3 dv = (pb - pa).Normalized();
                    if (dv.y >= -1e-4f) break;
                    const Vec3 hit = pa + dv * (-pa.y / dv.y);
                    Vec3 t = dv;
                    if (refr) {
                        const float eta = 1.0f / 1.333f, ci = dv.y * -1.0f;   // normal (0, 1, 0), -dot(d, n)
                        const float kk = 1.0f - eta * eta * (1.0f - ci * ci);
                        t = (dv * eta + Vec3{0, 1, 0} * (eta * ci - std::sqrt(kk))).Normalized();
                    }
                    const Vec3 bottom = hit + t * (d / -t.y);
                    const float diff = bottom.x - edgeX;
                    if (prev < 0.0f && diff >= 0.0f) return prevY + (y - prevY) * (-prev / std::max(diff - prev, 1e-6f));
                    prev = diff; prevY = y;
                }
                return -1.0f;
            };
            const std::vector<std::uint8_t> bent = shot(true), straight = shot(false);
            const float mb = edgeCol(bent), ms = edgeCol(straight), pb = predict(true), ps = predict(false);
            std::printf("  the bottom's edge: bent at row %.2f (Snell %.2f), straight %.2f (no refraction %.2f)\n", mb, pb, ms, ps);
            CHECK(std::fabs(mb - pb) < 1.0f && std::fabs(ms - ps) < 1.0f && std::fabs(pb - ps) > 3.0f);
        }

        // An orthographic camera straight down over [-10, 10]^2: a pixel's centre is world (x, z) exactly.
        const int FW = 128, FH = 128;
        const Vec3 fEye{0.0f, 20.0f, 0.0f};
        const Mat4 fVp = Mat4::Ortho(-10.0f, 10.0f, -10.0f, 10.0f, 0.1f, 60.0f) * Mat4::LookAt(fEye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
        auto pixelXZ = [&](int px, int py, float& x, float& z) { x = -10.0f + (px + 0.5f) / FW * 20.0f; z = -10.0f + (py + 0.5f) / FH * 20.0f; };
        // How well the foam follows the Jacobian: pixels with J below threshold - 0.45 should be foam (bright), pixels with J
        // above threshold + 0.05 not.
        struct FoamScore { int foamWant = 0, foamGot = 0, clearWant = 0, clearGot = 0; };
        auto scoreFoam = [&](const std::vector<std::uint8_t>& px, float threshold, const std::function<float(float, float)>& jacobian) {
            FoamScore s;
            for (int py = 0; py < FH; ++py)
                for (int pxi = 0; pxi < FW; ++pxi) {
                    float x, z;
                    pixelXZ(pxi, py, x, z);
                    const float J = jacobian(x, z);
                    const int v = px[((std::size_t)py * FW + pxi) * 4 + 1];
                    if (J < threshold - 0.45f) { ++s.foamWant; if (v > 60) ++s.foamGot; }
                    if (J > threshold + 0.05f) { ++s.clearWant; if (v < 12) ++s.clearGot; }
                }
            return s;
        };

        TEST_STEP("water: foam where the Jacobian is below its threshold, none on flat water (Gerstner waves per pixel)");
        {
            auto shot = [&](float height, Water** keep) {
                Scene sc{"foam"};
                Water* w = waterOnly(sc, 0.8f);
                w->style = Water::WaveStyle::Ocean; w->waveCount = 1; w->waveHeight = height; w->waveLength = 6.0f;
                w->waveSteepness = 1.0f; w->foamAmount = 1.0f; w->foamThreshold = 0.6f;
                std::vector<std::uint8_t> px = renderAt(sc, fVp, fEye, FW, FH);
                if (keep) *keep = nullptr;
                // The CPU's Jacobian at each pixel: the rest point under the sideways shift (two fixed-point steps, as lit),
                // then (1 + Jxx)(1 + Jzz) - Jxz^2 of the one wave.
                const waves::Field& f = w->WavesNow();
                const waves::Field::Wave wv = f.wave(0);
                const float t = w->WaveTime();
                auto J = [&](float x, float z) {
                    float rx = x, rz = z;
                    for (int it = 0; it < 2; ++it) {
                        const float th = wv.k * (wv.dx * rx + wv.dz * rz) - wv.omega * t + wv.phase;
                        rx = x - wv.Q * wv.A * wv.dx * std::cos(th);
                        rz = z - wv.Q * wv.A * wv.dz * std::cos(th);
                    }
                    const float qs = wv.Q * wv.k * wv.A * std::sin(wv.k * (wv.dx * rx + wv.dz * rz) - wv.omega * t + wv.phase);
                    const float jxx = -qs * wv.dx * wv.dx, jzz = -qs * wv.dz * wv.dz, jxz = -qs * wv.dx * wv.dz;
                    return (1.0f + jxx) * (1.0f + jzz) - jxz * jxz;
                };
                const FoamScore s = scoreFoam(px, 0.6f, J);
                return std::make_pair(px, s);
            };
            const auto rough = shot(0.9f, nullptr);
            const auto flat = shot(0.0f, nullptr);
            const FoamScore& a = rough.second;
            const FoamScore& b = flat.second;
            std::printf("  steep wave: foam where J < 0.15 at %d of %d pixels, clear where J > 0.65 at %d of %d; flat water: clear at %d of %d"
                        " (Gerstner per pixel %d)\n", a.foamGot, a.foamWant, a.clearGot, a.clearWant, b.clearGot, b.clearWant,
                        (int)wsc->LastStats().waterGerstner);
            CHECK(a.foamWant > 200 && a.clearWant > 200);
            CHECK(a.foamGot >= a.foamWant * 95 / 100 && a.clearGot >= a.clearWant * 95 / 100);
            CHECK(b.foamWant == 0 && b.clearGot == b.clearWant && b.clearWant == FW * FH);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_water_foam_gerstner.png", rhitest::FlipRows(rough.first.data(), FW, FH), FW, FH);
        }

        TEST_STEP("water: the FFT ocean on the GPU puts the foam where the CPU's FFT of the same waves gives J below the threshold");
        if (r->GetDevice()->GetComputeCaps().compute) {
            Scene sc{"fft"};
            Water* w = waterOnly(sc, 0.8f);
            w->style = Water::WaveStyle::Spectrum; w->windSpeed = 12.0f; w->patchSize = 40.0f; w->choppiness = 1.6f;
            w->foamAmount = 1.0f; w->foamThreshold = 0.9f;
            w->SetWaveTime(3.0f);
            sc.Start(); w->SetWaveTime(3.0f);
            std::vector<std::uint8_t> px = renderAt(sc, fVp, fEye, FW, FH);
            const SceneRenderer::Stats st = wsc->LastStats();
            // The same waves on the CPU: both cascades on the GPU's grid, evaluated at the water's time.
            const waves::SpectrumParams sp = w->SpectrumNow();
            waves::OceanCascade c0, c1;
            c0.Build(sp, 0, WaterPasses::kGpuGrid); c1.Build(sp, 1, WaterPasses::kGpuGrid);
            c0.Evaluate(w->WaveTime()); c1.Evaluate(w->WaveTime());
            auto fields = [&](float x, float z, float* f) {
                float a[waves::kOceanFields], b[waves::kOceanFields];
                c0.Sample(x, z, a); c1.Sample(x, z, b);
                for (int k = 0; k < waves::kOceanFields; ++k) f[k] = a[k] + b[k];
            };
            auto J = [&](float x, float z) {
                float rx = x, rz = z, f[waves::kOceanFields];
                for (int it = 0; it < 2; ++it) { fields(rx, rz, f); rx = x - f[waves::kODx]; rz = z - f[waves::kODz]; }
                fields(rx, rz, f);
                return waves::Ocean::Jacobian(f);
            };
            const FoamScore s = scoreFoam(px, 0.9f, J);
            std::printf("  FFT ocean (GPU %d, %d x %d per cascade): foam where J < 0.45 at %d of %d pixels, clear where J > 0.95 at %d of %d\n",
                        (int)st.oceanFft, WaterPasses::kGpuGrid, WaterPasses::kGpuGrid, s.foamGot, s.foamWant, s.clearGot, s.clearWant);
            CHECK(st.oceanFft && st.waterItems == 1);
            CHECK(s.foamWant > 30 && s.clearWant > 2000);
            CHECK(s.foamGot >= s.foamWant * 90 / 100 && s.clearGot >= s.clearWant * 95 / 100);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_water_foam_fft.png", rhitest::FlipRows(px.data(), FW, FH), FW, FH);
            // Flat (no wind's height): no foam anywhere.
            w->spectrumScale = 0.0f;
            px = renderAt(sc, fVp, fEye, FW, FH);
            int bright = 0;
            for (std::size_t i = 1; i < px.size(); i += 4) bright += px[i] > 12;
            std::printf("  the same with the wave heights at 0: %d foam pixels\n", bright);
            CHECK(bright == 0);
            // The Gerstner stand-in (the switch off): the strongest short waves summed per pixel, no FFT.
            w->spectrumScale = 1.0f;
            wsc->Screen().water.fftWaves = false;
            renderAt(sc, fVp, fEye, FW, FH);
            CHECK(!wsc->LastStats().oceanFft && wsc->LastStats().waterGerstner);
            wsc->Screen().water.fftWaves = true;
        } else {
            std::printf("  (no compute here: the FFT ocean was not run)\n");
        }

        TEST_STEP("water: caustics brighten and darken the bottom in a moving net, keeping its mean");
        {
            const int W = 96, H = 96;
            const Vec3 eye{0.0f, 8.0f, 0.0f};
            const Mat4 vp = Mat4::Perspective(30.0f, 1.0f, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
            auto shot = [&](float strength) {
                Scene sc{"caustics"};
                Water* w = waterOnly(sc, 0.0f);
                w->style = Water::WaveStyle::Ocean; w->waveCount = 4; w->waveHeight = 0.25f; w->waveLength = 3.0f; w->waveSteepness = 0.3f;
                w->clarity = 1000.0f; w->causticStrength = strength; w->causticDepth = 2.0f;
                floorAt(sc, -2.0f, -20.0f, 20.0f, Color{0.6f, 0.6f, 0.6f, 1.0f});
                wsc->Screen().water.refraction = false;   // (the bottom straight through: only the caustics change it)
                const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
                wsc->Screen().water.refraction = true;
                return px;
            };
            const std::vector<std::uint8_t> off = shot(0.0f), on = shot(1.0f);
            const bool drawn = wsc->LastStats().caustics;
            auto stats = [&](const std::vector<std::uint8_t>& px, double& mean, double& var) {
                double s1 = 0, s2 = 0; int n = 0;
                for (int y = H / 4; y < 3 * H / 4; ++y)
                    for (int x = W / 4; x < 3 * W / 4; ++x) { const double v = px[((std::size_t)y * W + x) * 4 + 1]; s1 += v; s2 += v * v; ++n; }
                mean = s1 / n; var = s2 / n - mean * mean;
            };
            double m0, v0, m1, v1;
            stats(off, m0, v0); stats(on, m1, v1);
            std::printf("  the bottom without caustics: mean %.1f, variance %.1f; with: mean %.1f, variance %.1f (drawn %d)\n", m0, v0, m1, v1, (int)drawn);
            CHECK(drawn);
            CHECK(v1 > v0 + 50.0);
            CHECK(std::fabs(m1 - m0) < 0.15 * m0);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_water_caustics.png", rhitest::FlipRows(on.data(), W, H), W, H);
        }

        TEST_STEP("water: screen-space reflections show a red block above the water in it; off, the sky's place stays dark");
        {
            const int W = 96, H = 64;
            const Vec3 eye{0.0f, 0.5f, 6.0f};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            auto shot = [&](bool ssr) {
                Scene sc{"reflections"};
                waterOnly(sc, 0.0f);
                GameObject* b = sc.CreateGameObject("Red");
                auto* m = b->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->unlit = true; m->color = Color{1.0f, 0.0f, 0.0f, 1.0f};
                b->transform->localScale = Vec3{2.0f, 2.0f, 0.5f};
                b->transform->localPosition = Vec3{0.0f, 1.5f, -2.0f};   // from y 0.5 to 2.5
                wsc->Screen().water.reflections = ssr;
                const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
                wsc->Screen().water.reflections = true;
                return px;
            };
            const std::vector<std::uint8_t> on = shot(true), off = shot(false);
            // The mirror image of the block's middle: where the ray from the eye to (0, -1.5, -2) crosses y = 0.
            const Vec4 c = vp * Vec4{0.0f, -1.5f, -2.0f, 1.0f};
            const int px = (int)((c.x / c.w * 0.5f + 0.5f) * W), py = (int)((1.0f - (c.y / c.w * 0.5f + 0.5f)) * H);
            const std::size_t at = ((std::size_t)py * W + px) * 4;
            std::printf("  in the water under the block (pixel %d, %d): with reflections red %d green %d, without red %d\n", px, py, on[at], on[at + 1], off[at]);
            CHECK(py > H / 2 && py < H);
            CHECK(on[at] >= off[at] + 15 && on[at] > on[at + 1] * 3 + 10 && off[at] <= on[at + 1] + 15);   // (off: the sky gradient's red only)
            CHECK(wsc->LastStats().waterReflections == false);   // (the last frame had them off)
        }

        TEST_STEP("water: under the surface the view fogs by Beer-Lambert with the water's colour, starting exactly at the surface");
        {
            const int W = 64, H = 64;
            auto shot = [&](float camY, bool under) {
                Scene sc{"underwater"};
                Water* w = waterOnly(sc, 0.0f);
                w->underwaterEffect = true; w->depth = 10.0f; w->clarity = 3.0f;
                w->shallowColor = Color{0.2f, 0.6f, 0.6f, 1.0f}; w->deepColor = Color{0.0f, 0.2f, 0.4f, 1.0f};
                GameObject* wall = sc.CreateGameObject("Wall");
                auto* m = wall->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->unlit = true; m->color = Color::White;
                wall->transform->localScale = Vec3{20.0f, 20.0f, 0.2f};
                wall->transform->localPosition = Vec3{0.0f, 0.0f, -5.1f};
                const Vec3 eye{0.0f, camY, 0.0f};
                const Mat4 vp = Mat4::Perspective(45.0f, 1.0f, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0.0f, camY, -1.0f}, Vec3{0, 1, 0});
                wsc->Screen().water.underwater = under;
                const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
                wsc->Screen().water.underwater = true;
                return std::make_pair(px, w);
            };
            const auto below = shot(-0.06f, true), above = shot(0.06f, true), off = shot(-0.06f, false);
            const std::size_t mid = ((std::size_t)(H / 2) * W + W / 2) * 4;
            const ws::RGB sg = ws::Absorption(3.0f);
            const ws::UnderwaterFog uf = ws::UnderwaterFogFor(ws::RGB{0.2f, 0.6f, 0.6f}, ws::RGB{0.0f, 0.2f, 0.4f}, 3.0f, 0.06f);
            const float dist = 5.0f;   // the wall straight ahead
            const float s3[3] = {sg.r, sg.g, sg.b}, f3[3] = {uf.color.r, uf.color.g, uf.color.b};
            float want[3];
            for (int c = 0; c < 3; ++c) { const float T = std::exp(-s3[c] * dist); want[c] = 255.0f * (T + f3[c] * (1.0f - T)); }
            std::printf("  the white wall 5 m ahead: from 6 cm under %d %d %d (expected %.0f %.0f %.0f), 6 cm over %d %d %d, under with the switch off %d %d %d\n",
                        below.first[mid], below.first[mid + 1], below.first[mid + 2], want[0], want[1], want[2], above.first[mid],
                        above.first[mid + 1], above.first[mid + 2], off.first[mid], off.first[mid + 1], off.first[mid + 2]);
            for (int c = 0; c < 3; ++c) CHECK(std::fabs((float)below.first[mid + c] - want[c]) <= 6.0f);
            CHECK(above.first[mid] >= 250 && above.first[mid + 1] >= 250 && above.first[mid + 2] >= 250);
            CHECK(off.first[mid] >= 250);
            // Straddling: the camera 5 mm under, so the near plane (0.1 m, 45 degrees: 4.1 cm half height) is cut by the surface
            // at a row; above it the wall is white, below it fogged, and the change happens within one row of that line.
            const auto cut = shot(-0.005f, true);
            const float halfH = 0.1f * std::tan(22.5f * 3.14159265f / 180.0f);
            const float lineRow = (1.0f - (0.005f / halfH * 0.5f + 0.5f)) * H;   // where the near plane's y is 0
            int first = -1;
            for (int y = 0; y < H; ++y) if (cut.first[((std::size_t)y * W + W / 2) * 4] < 200) { first = y; break; }
            std::printf("  camera 5 mm under: the fog starts at row %d (the surface crosses the near plane at row %.1f)\n", first, lineRow);
            CHECK(first >= 0 && std::fabs((float)first - lineRow) <= 1.5f);
            CHECK(wsc->LastStats().underwater);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_water_waterline.png", rhitest::FlipRows(cut.first.data(), W, H), W, H);
            }
        }
        TEST_STEP("water: from under the surface, the empty sky below the horizon takes the water's colour and is opaque (no see-through band)");
        {
            const int W = 160, H = 90;
            const bool atmoKeep = wsc->Screen().sky.atmosphere;
            wsc->Screen().sky.atmosphere = true;
            Scene sc{"under the sea, nothing below"};
            GameObject* go = sc.CreateGameObject("Sea");
            auto* w = go->AddComponent<Water>();
            // The showcase's sea: wind waves, so the surface over the camera slopes (the band showed where the slope's
            // plane, carried to the horizon, met rays going down).
            w->ApplyPreset(7);
            w->style = Water::WaveStyle::Spectrum; w->windSpeed = 7.0f; w->patchSize = 40.0f; w->choppiness = 1.2f;
            w->size = 400.0f; w->resolution = 64; w->lod = false; w->infinite = false; w->depth = 30.0f; w->underwaterEffect = true;
            w->foamAmount = 0.0f; w->shoreFoamWidth = 0.0f; w->causticStrength = 0.0f;
            w->SetWaveTime(4.0f);
            GameObject* sun = sc.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 1.1f; l->ambient = 0.35f;
            sun->transform->localRotation = Quat::Euler(50.0f, 30.0f, 0.0f);
            sc.renderSettings.skybox = true;
            // Looking along +x, the way the surface over the camera rises (its normal leans to -x).
            const Vec3 eye{0.0f, -1.2f, 9.0f}, look{9.0f, -0.6f, 9.0f};
            const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 300.0f) * Mat4::LookAt(eye, look, Vec3{0, 1, 0});
            sc.Start(); w->SetWaveTime(4.0f);
            const std::vector<std::uint8_t> px = renderAt(sc, vp, eye, W, H);
            Water::Surface su;
            w->SurfaceAt(eye, su);
            std::printf("  the surface over the camera: %.3f m, normal %.3f %.3f %.3f\n", su.height, su.normal.x, su.normal.y, su.normal.z);
            // The horizon's row: a point far away at the camera's height.
            const Vec4 hc = vp * Vec4{eye.x + 1000.0f, eye.y, eye.z, 1.0f};
            const int horizon = (int)((1.0f - (hc.y / hc.w * 0.5f + 0.5f)) * H);
            // Below it every ray goes down into open water and meets nothing: all of it is the water's colour, as in the
            // bottom row (the most water in front).
            // The band was these pixels left see-through: the sky there is drawn with the clear colour's alpha 0 (so a host's
            // own sky can show), and the fog kept it, so the host's backdrop (white in a picture file) showed instead of the
            // water. Water in front makes them opaque.
            int worst = 0, worstRow = -1, minAlpha = 255;
            const std::size_t ref = ((std::size_t)(H - 1) * W + W / 2) * 4;
            for (int y = std::max(horizon + 3, 0); y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const std::size_t at = ((std::size_t)y * W + x) * 4;
                    minAlpha = std::min(minAlpha, (int)px[at + 3]);
                    for (int c = 0; c < 3; ++c) {
                        const int d = (int)px[at + c] - (int)px[ref + c];
                        if (d > worst) { worst = d; worstRow = y; }
                    }
                }
            std::printf("  under the sea, horizon at row %d: the water's colour %d %d %d; brightest above it by %d (row %d); least opaque %d of 255;"
                        " underwater %d\n", horizon, px[ref], px[ref + 1], px[ref + 2], worst, worstRow, minAlpha, (int)wsc->LastStats().underwater);
            CHECK(wsc->LastStats().underwater);
            CHECK(horizon > 0 && horizon < H - 10);
            CHECK(worst <= 8);
            CHECK(minAlpha >= 250);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_water_under_horizon.png", rhitest::FlipRows(px.data(), W, H), W, H);
            wsc->Screen().sky.atmosphere = atmoKeep;
        }

        TEST_STEP("water: two Spectrum waters in one frame each get their own FFT ocean and caustics (as each drawn alone)");
        if (r->GetDevice()->GetComputeCaps().compute) {
            // Two seas side by side (different winds), a white floor 1.5 m under both, seen from above. The second sea's half
            // of the picture must be what it is when that sea is drawn alone (then it is the frame's only water): its own FFT
            // waves and caustics, not the first sea's, and not the Gerstner stand-in.
            const int W = 192, H = 96;
            const Vec3 eye{0.0f, 9.0f, 0.001f};
            const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 60.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
            auto sea = [&](Scene& sc, float x, float wind, int seed) {
                GameObject* go = sc.CreateGameObject("Sea");
                auto* w = go->AddComponent<Water>();
                w->size = 10.0f; w->resolution = 64;
                w->realisticLook = true; w->ripples = 0.0f; w->shoreFoamWidth = 0.0f;
                w->style = Water::WaveStyle::Spectrum; w->windSpeed = wind; w->patchSize = 20.0f; w->choppiness = 1.4f; w->waveSeed = seed;
                w->foamAmount = 1.0f; w->foamThreshold = 0.8f; w->causticStrength = 1.0f; w->causticDepth = 1.5f;
                w->shallowColor = Color::FromBytes(20, 60, 80); w->deepColor = Color::FromBytes(5, 20, 40); w->clarity = 8.0f;
                go->transform->localPosition = Vec3{x, 0.0f, 0.0f};
                return w;
            };
            auto scene = [&](Scene& sc, bool first) {
                if (first) sea(sc, -5.2f, 14.0f, 3);
                sea(sc, 5.2f, 8.0f, 11);
                floorAt(sc, -1.5f, -20.0f, 20.0f, Color::White);
                GameObject* sun = sc.CreateGameObject("Sun");
                auto* l = sun->AddComponent<Light>();
                l->intensity = 1.0f; l->ambient = 0.3f; l->castShadows = false;
                sun->transform->localRotation = Quat::Euler(60.0f, 20.0f, 0.0f);
                sc.renderSettings.skybox = false;
                sc.renderSettings.tonemap = false;
                sc.Start();
                for (Water* w : sc.FindObjectsOfType<Water>()) w->SetWaveTime(2.5f);
            };
            Scene both{"two seas"}, one{"one sea"};
            scene(both, true);
            scene(one, false);
            const std::vector<std::uint8_t> pb = rhitest::Bytes(r->RenderScene(both, vp, eye, W, H, clear), W, H);
            const SceneRenderer::Stats sb = wsc->LastStats();
            const std::vector<std::uint8_t> po = rhitest::Bytes(r->RenderScene(one, vp, eye, W, H, clear), W, H);
            const SceneRenderer::Stats so = wsc->LastStats();
            // The second sea's half (x > 0.3 m on the water, the columns right of the gap), its mean difference and spread.
            double diff = 0.0, spread = 0.0, mean = 0.0;
            int n = 0;
            std::vector<double> lum;
            for (int y = H / 8; y < H * 7 / 8; ++y)
                for (int x = W / 2 + W / 16; x < W - W / 16; ++x) {
                    const std::size_t i = ((std::size_t)y * W + x) * 4;
                    for (int c = 0; c < 3; ++c) diff += std::abs((int)pb[i + c] - (int)po[i + c]);
                    lum.push_back(Luma(po, i)); mean += Luma(po, i); ++n;
                }
            diff /= std::max(1, n * 3); mean /= std::max(1, n);
            for (double v : lum) spread += (v - mean) * (v - mean);
            spread = std::sqrt(spread / std::max(1, n));
            std::printf("  two seas: FFT oceans %u, caustics %u, water items %u; one sea: FFT %u, caustics %u; the second sea's half"
                        " differs by %.2f (its own spread %.1f)\n", sb.oceanFfts, sb.causticWaters, sb.waterItems, so.oceanFfts, so.causticWaters,
                        diff, spread);
            CHECK(sb.waterItems == 2 && so.waterItems == 1);
            CHECK(sb.oceanFfts == 2 && so.oceanFfts == 1);
            CHECK(sb.causticWaters == 2 && so.causticWaters == 1);
            CHECK(spread > 4.0);     // the half shows waves and caustics, not a flat colour
            CHECK(diff < 1.0);
            // Two seas with the same spectrum and time share one FFT.
            for (Water* w : both.FindObjectsOfType<Water>()) { w->windSpeed = 8.0f; w->waveSeed = 11; }
            r->RenderScene(both, vp, eye, W, H, clear);
            std::printf("  the same spectrum twice: FFT oceans %u\n", wsc->LastStats().oceanFfts);
            CHECK(wsc->LastStats().oceanFfts == 1 && wsc->LastStats().causticWaters == 2);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_water_two_seas.png", rhitest::FlipRows(pb.data(), W, H), W, H);
                rhitest::SaveUpright(std::string(shots) + "/okr_water_one_sea.png", rhitest::FlipRows(po.data(), W, H), W, H);
            }
        } else {
            std::printf("  (no compute here: the FFT ocean was not run)\n");
        }

        TEST_STEP("water: TAA follows the water's own motion (a moving sea leaves no smear; the motion picture holds the surface)");
        {
            // A sea of still waves (wave speed 0: a fixed pattern of foam and glints) carried sideways 0.12 m a frame, seen
            // from above at an angle against the empty sky (nothing behind it in the motion picture). With TAA the frame
            // must stay as close to the same frame without anti-aliasing as when the sea stands still: the history follows
            // the surface. Without the water's motion the history was read where the sea was, and its pattern smeared.
            const int W = 160, H = 96;
            const Vec3 eye{0.0f, 7.0f, 7.0f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            Scene sc{"moving sea"};
            GameObject* go = StillSea(sc);
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            const SceneRenderer::ScreenSettings keepS = wsc->Screen();
            const float black[4] = {0, 0, 0, 1};
            auto run = [&](float step, std::uint32_t& motionItems) {
                wsc->Screen().antiAliasing = AntiAliasing::Temporal;
                std::vector<std::uint8_t> taa;
                for (int f = 0; f < 16; ++f) {
                    go->transform->localPosition = Vec3{step * (float)f, 0.0f, 0.0f};
                    sc.Update(0.0f);
                    taa = rhitest::Bytes(r->RenderScene(sc, vp, eye, W, H, black), W, H);
                }
                motionItems = wsc->LastStats().waterMotion;
                wsc->Screen().antiAliasing = AntiAliasing::Off;
                const std::vector<std::uint8_t> ref = rhitest::Bytes(r->RenderScene(sc, vp, eye, W, H, black), W, H);
                return std::make_pair(LowerDiff(taa, ref, W, H), taa);
            };
            std::uint32_t mStill = 0, mMove = 0;
            const auto still = run(0.0f, mStill);
            const auto moving = run(0.12f, mMove);
            wsc->Screen() = keepS;
            std::printf("  TAA against the frame without it: still sea %.2f, sea moving 0.12 m a frame %.2f; water in the motion picture %u\n",
                        still.first, moving.first, mMove);
            CHECK(mMove == 1);
            CHECK(moving.first < still.first * 1.5 + 1.0);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_water_taa_moving.png", rhitest::FlipRows(moving.second.data(), W, H), W, H);
        }

        TEST_STEP("water, round 7: motion blur sees the water's own motion (a moving sea blurs; a still one does not)");
        {
            // The sea of still waves above, carried sideways 0.4 m a frame, without TAA: motion blur reads the motion picture,
            // which now holds the water (drawn into it just before motion blur, after the ambient occlusion). Against the
            // same frame without motion blur the moving sea's pattern changes; the still sea's does not.
            const int W = 160, H = 96;
            const Vec3 eye{0.0f, 7.0f, 7.0f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            Scene sc{"blurred sea"};
            GameObject* go = StillSea(sc);
            sc.renderSettings.post.motionBlurShutter = 0.5f;
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            const SceneRenderer::ScreenSettings keepS = wsc->Screen();
            wsc->Screen().antiAliasing = AntiAliasing::Off;
            const float black[4] = {0, 0, 0, 1};
            auto run = [&](float step, bool blur, SceneRenderer::Stats* st) {
                sc.renderSettings.post.motionBlur = blur;
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 3; ++f) {
                    go->transform->localPosition = Vec3{step * (float)f, 0.0f, 0.0f};
                    sc.Update(0.0f);
                    px = rhitest::Bytes(r->RenderScene(sc, vp, eye, W, H, black), W, H);
                }
                if (st) *st = wsc->LastStats();
                return px;
            };
            SceneRenderer::Stats stMove;
            const std::vector<std::uint8_t> moveBlur = run(0.4f, true, &stMove), movePlain = run(0.4f, false, nullptr);
            const std::vector<std::uint8_t> stillBlur = run(0.0f, true, nullptr), stillPlain = run(0.0f, false, nullptr);
            wsc->Screen() = keepS;
            sc.renderSettings.post.motionBlur = false;
            const double dMove = LowerDiff(moveBlur, movePlain, W, H), dStill = LowerDiff(stillBlur, stillPlain, W, H);
            std::printf("  motion blur against the same frame without it: sea moving 0.4 m a frame %.2f, still sea %.2f; blur ran %d;"
                        " water in the motion picture %u\n", dMove, dStill, (int)stMove.motionBlur, stMove.waterMotion);
            CHECK(stMove.motionBlur && stMove.waterMotion == 1);
            CHECK(dStill < 0.5);
            CHECK(dMove > dStill + 1.0);
        }

        TEST_STEP("water, round 8: the motion picture carries the waves' travelling pattern (TAA keeps a running wave sharp)");
        {
            // CPU: one wave's pattern flow is its phase speed w / k along it, every bit of the pattern explained.
            {
                Water one;
                one.style = Water::WaveStyle::Ocean; one.waveCount = 1; one.waveLength = 4.0f; one.waveDirection = 30.0f;
                const waves::Field::Wave& wv = one.WavesNow().wave(0);
                const waves::PatternFlow pf = one.PatternFlowNow();
                const float c = wv.omega / wv.k;
                std::printf("  one wave: pattern flow (%.4f, %.4f) m/s, coherence %.4f; its phase speed %.4f along (%.3f, %.3f)\n",
                            pf.vx, pf.vz, pf.coherence, c, wv.dx, wv.dz);
                CHECK(std::fabs(pf.vx - c * wv.dx) < 1e-3f * c && std::fabs(pf.vz - c * wv.dz) < 1e-3f * c);
                CHECK(pf.coherence > 0.999f);
                // Two equal waves running opposite ways: no single velocity carries both (a standing pattern).
                waves::PatternFlowFit fit;
                fit.Add(1.0, 1.0, 0.0, 3.0); fit.Add(1.0, -1.0, 0.0, 3.0);
                const waves::PatternFlow st = fit.Solve();
                std::printf("  two opposite waves: flow (%.4f, %.4f), coherence %.4f\n", st.vx, st.vz, st.coherence);
                CHECK(std::fabs(st.vx) < 1e-4f && st.coherence < 1e-3f);
                Water sea;
                sea.style = Water::WaveStyle::Spectrum;
                const waves::PatternFlow sp = sea.PatternFlowNow();
                std::printf("  the default JONSWAP sea: flow (%.3f, %.3f) m/s, coherence %.3f\n", sp.vx, sp.vz, sp.coherence);
                CHECK(sp.vx > 0.5f && std::fabs(sp.vz) < 0.2f * sp.vx && sp.coherence > 0.2f && sp.coherence < 1.0f);
            }
            // GPU: a sea whose waves run (the sea itself still), TAA on: against the same frame without anti-aliasing, the
            // pattern carried by its own travel stays as close as a sea of still waves; carried by the corners' heave only
            // (before round 8) the history is read where the pattern no longer is, and it smears.
            auto runSea = [&](int count, float speed, bool pattern, std::uint32_t* patternItems) {
                return RunningSeaTaaError(*r, *wsc, count, speed, 0.0f, pattern, wsc->Screen().taa.subTexel, patternItems);
            };
            std::uint32_t pOn = 0, pOff = 0;
            const double still1 = runSea(1, 0.0f, true, nullptr);
            const double heave1 = runSea(1, 1.0f, false, &pOff);
            const double carried1 = runSea(1, 1.0f, true, &pOn);
            const double still6 = runSea(6, 0.0f, true, nullptr);
            const double heave6 = runSea(6, 1.0f, false, nullptr);
            const double carried6 = runSea(6, 1.0f, true, nullptr);
            std::printf("  TAA against the frame without it, one running wave: still %.2f, heave only %.2f, carried by its pattern"
                        " %.2f (pattern-carried waters %u, before %u)\n", still1, heave1, carried1, pOn, pOff);
            std::printf("  six waves (coherence %.2f): still %.2f, heave only %.2f, carried %.2f\n",
                        [] { Water t; t.style = Water::WaveStyle::Ocean; t.waveCount = 6; t.waveLength = 4.0f; t.waveSteepness = 0.9f;
                             t.waveHeight = 0.5f; t.waveDirection = 90.0f; return t.PatternFlowNow().coherence; }(),
                        still6, heave6, carried6);
            CHECK(pOn == 1 && pOff == 0);
            // Measured on llvmpipe: one wave 0.97 still, 12.54 heave only, 4.57 carried; six waves 0.72 / 10.77 / 4.24. Most
            // of the smear goes; what is left (about 4 grey levels over the still sea, also with a mesh of 256 x 256 cells:
            // 1.02 / 6.63 / 4.45) is not explained yet (see okay_renderer.md, round 8). Margins: half and 0.6 of the heave's
            // error (llvmpipe gives 0.36 and 0.39), so WARP's slightly different rasterizing of the crests does not tip it.
            // Round 9 (the history's loss between its texels, the foam riding the waves; its own step below), and each
            // number now the mean over a whole jitter cycle from a restarted history (RunningSeaTaaError): one wave
            // 0.85 / 7.90 / 2.59, six waves 0.48 / 7.53 / 2.13 (carried: 0.33 and 0.28 of the heave's error).
            CHECK(carried1 < heave1 * 0.5);
            CHECK(carried6 < heave6 * 0.6);
        }

        // The pictures for the owner (only with OKAY_TEST_SHOTS): a tropical sea with the Ocean spectrum over a sloping sand
        // bottom and a few blocks, from above and from under the surface, with the water drawn as before (OKAY_WATER=0's
        // path) and as now.
        if (shots) {
            const int W = 640, H = 360;
            const bool atmoKeep = wsc->Screen().sky.atmosphere;
            wsc->Screen().sky.atmosphere = true;
            for (int view = 0; view < 2; ++view)
                for (int pass = 0; pass < 2; ++pass) {
                    const bool now = pass == 1;
                    Scene sc{"water showcase"};
                    GameObject* sand = sc.CreateGameObject("Sand");
                    auto* sm = sand->AddComponent<MeshRenderer>();
                    sm->mesh = Mesh::Cube(1.0f); sm->color = Color{0.85f, 0.76f, 0.55f, 1.0f};
                    sand->transform->localScale = Vec3{300.0f, 1.0f, 300.0f};
                    sand->transform->localRotation = Quat::Euler(-6.0f, 0.0f, 0.0f);   // rising toward -z: a shore
                    sand->transform->localPosition = Vec3{0.0f, -3.5f, 0.0f};
                    const Color blocks[3] = {Color{0.8f, 0.2f, 0.15f, 1.0f}, Color{0.2f, 0.6f, 0.3f, 1.0f}, Color{0.9f, 0.8f, 0.2f, 1.0f}};
                    const Vec3 at[3] = {Vec3{-3.0f, -2.2f, 2.0f}, Vec3{2.5f, -1.5f, -1.0f}, Vec3{0.5f, 0.4f, -4.0f}};
                    for (int k = 0; k < 3; ++k) {
                        GameObject* b = sc.CreateGameObject("Block");
                        auto* m = b->AddComponent<MeshRenderer>();
                        m->mesh = Mesh::Cube(1.0f); m->color = blocks[k];
                        b->transform->localScale = Vec3{1.5f, 1.5f, 1.5f};
                        b->transform->localPosition = at[k];
                    }
                    GameObject* go = sc.CreateGameObject("Sea");
                    auto* w = go->AddComponent<Water>();
                    w->ApplyPreset(7);   // Tropical
                    w->style = Water::WaveStyle::Spectrum; w->windSpeed = 7.0f; w->patchSize = 40.0f; w->choppiness = 1.2f;
                    w->size = 300.0f; w->resolution = 160; w->lod = false; w->infinite = false; w->depth = 8.0f;
                    w->underwaterEffect = true; w->causticStrength = 1.0f; w->causticDepth = 2.5f;
                    w->SetWaveTime(4.0f);
                    GameObject* sun = sc.CreateGameObject("Sun");
                    auto* l = sun->AddComponent<Light>();
                    l->intensity = 1.1f; l->ambient = 0.35f;
                    sun->transform->localRotation = Quat::Euler(50.0f, 30.0f, 0.0f);
                    sc.renderSettings.skybox = true;
                    const Vec3 eye = view == 0 ? Vec3{0.0f, 2.5f, 12.0f} : Vec3{0.0f, -1.2f, 9.0f};
                    const Vec3 look = view == 0 ? Vec3{0.0f, -0.5f, 0.0f} : Vec3{0.0f, -0.6f, 0.0f};
                    GameObject* camGo = sc.CreateGameObject("Camera");
                    camGo->transform->localPosition = eye;
                    sc.mainCamera = camGo->AddComponent<Camera>();   // (the older look's underwater fog follows the main camera)
                    SceneRenderer::WaterSurfaces() = now;
                    const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 300.0f) * Mat4::LookAt(eye, look, Vec3{0, 1, 0});
                    sc.Start(); w->SetWaveTime(4.0f); sc.Update(0.02f); ApplySceneLight(sc);
                    std::vector<std::uint8_t> px;
                    for (int k = 0; k < 2; ++k) px = rhitest::Bytes(r->RenderScene(sc, vp, eye, W, H, clear), W, H);
                    const std::string name = std::string(shots) + "/okr_water_" + (view == 0 ? "above_" : "under_") + (now ? "after" : "before") + ".png";
                    rhitest::SaveUpright(name, rhitest::FlipRows(px.data(), W, H), W, H);
                    std::printf("  wrote %s (water items %u, FFT %d, caustics %d, underwater %d)\n", name.c_str(), wsc->LastStats().waterItems,
                                (int)wsc->LastStats().oceanFft, (int)wsc->LastStats().caustics, (int)wsc->LastStats().underwater);
                }
            wsc->Screen().sky.atmosphere = atmoKeep;
        }
        SceneRenderer::WaterSurfaces() = waterKeep;
    }

    TEST_STEP("clustered decals: 64 decals on a wall, each in its cluster's list; the ranked 8 without clusters");
    {
        const int DW = 160, DH = 120;
        const Vec3 dEye{0, 0, 8.5f};   // the whole 8 x 8 grid in view
        const Mat4 dVp = Mat4::Perspective(45.0f, (float)DW / DH, 0.1f, 50.0f) * Mat4::LookAt(dEye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto wallScene = [&](Scene& sc) {
            GameObject* w = sc.CreateGameObject("Wall");
            auto* m = w->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f);
            m->color = Color{0.6f, 0.6f, 0.6f, 1.0f};
            w->transform->localScale = Vec3{8.0f, 8.0f, 0.2f};
            w->transform->localPosition = Vec3{0, 0, -0.1f};
            GameObject* sun = sc.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 0.6f; l->ambient = 0.4f; l->castShadows = false;
            sun->transform->localRotation = Quat::Euler(0, 180.0f, 0);   // along -z, onto the wall
            if (sun->transform->Forward().z > 0.0f) sun->transform->localRotation = Quat::Euler(0, 0, 0);
            for (int k = 0; k < 64; ++k) {
                GameObject* go = sc.CreateGameObject("Spot");
                go->transform->localPosition = Vec3{-2.8f + 0.8f * (float)(k % 8), -2.8f + 0.8f * (float)(k / 8), 0.5f};
                go->transform->localRotation = Quat::Euler(0, 180.0f, 0);
                if (go->transform->Forward().z > 0.0f) go->transform->localRotation = Quat::Euler(0, 0, 0);
                auto* d = go->AddComponent<Decal>();
                d->size = Vec3{0.5f, 0.5f, 1.0f};
                d->tint = Color{1.0f, 0.0f, 0.0f, 1.0f};
            }
            sc.renderSettings.skybox = false;
            sc.renderSettings.tonemap = false;
            sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
        };
        auto redAt = [&](const std::vector<std::uint8_t>& px, int k) {
            const Vec4 c = dVp * Vec4{-2.8f + 0.8f * (float)(k % 8), -2.8f + 0.8f * (float)(k / 8), 0.0f, 1.0f};
            const int x = (int)((c.x / c.w * 0.5f + 0.5f) * DW), yUp = (int)((c.y / c.w * 0.5f + 0.5f) * DH);
            // Rows: the read-back's row 0 is the bottom on a bottom-left device (FlipRows saves them upright).
            const int y = r->GetDevice()->GetCaps().originBottomLeft ? yUp : DH - 1 - yUp;
            const std::size_t i = ((std::size_t)std::min(std::max(y, 0), DH - 1) * DW + (std::size_t)std::min(std::max(x, 0), DW - 1)) * 4;
            return (int)px[i] - (int)px[i + 1] > 80;
        };
        Scene sc{"64 decals"};
        wallScene(sc);
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(sc, dVp, dEye, DW, DH, clear), DW, DH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        int red = 0;
        for (int k = 0; k < 64; ++k) red += redAt(px, k);
        const bool canCluster = r->GetDevice()->GetComputeCaps().compute;
        std::printf("  decals drawn %d (through the clusters: %d), %d of 64 decal centres red\n", r->Scene3D()->FrameDecalCount(), (int)st.decalsClustered, red);
        if (canCluster) {
            CHECK(st.decalsClustered && r->Scene3D()->FrameDecalCount() == 64);
            CHECK(red == 64);
        }
        // Without clusters (a renderer built with ClusteredLighting off, as on a device without compute): the 8 that
        // look largest (the ones nearest the middle, closest to the eye).
        SceneRenderer::ClusteredLighting() = false;
        SceneRenderer fixedR(*r->GetDevice());
        const bool fixedOk = fixedR.Init();
        SceneRenderer::ClusteredLighting() = true;
        CHECK(fixedOk);
        if (fixedOk) {
            fixedR.Screen() = r->Scene3D()->Screen();
            std::vector<std::uint8_t> fp((std::size_t)DW * DH * 4, 0);
            fixedR.Render(sc, dVp, dEye, DW, DH, clear, nullptr, fp.data());
            int fred = 0;
            for (int k = 0; k < 64; ++k) fred += redAt(fp, k);
            std::printf("  without clusters: %d decals drawn, %d centres red\n", fixedR.FrameDecalCount(), fred);
            CHECK(fixedR.FrameDecalCount() == 8 && fred == 8);
            CHECK(!redAt(fp, 0) && !redAt(fp, 63));   // the corners are the least important
        }
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_decals_64.png", rhitest::FlipRows(px.data(), DW, DH), DW, DH);
    }

    TEST_STEP("material maps: a clear coat / sheen map at half strength gives the halfway picture; the brushed map turns the stretch");
    {
        auto grey = [](const char* name, Color c) {
            Image im(4, 4);
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) im.SetPixel(x, y, c);
            RegisterTexture(name, im);
        };
        grey("@okr_map_half", Color{0.5f, 0.5f, 0.5f, 0.5f});
        grey("@okr_map_turn", Color{0.5f, 1.0f, 1.0f, 1.0f});   // anisotropy: direction (0, 1) (90 degrees), full strength
        auto ball = [&](const std::function<void(MeshRenderer&)>& fn, bool fromFront) {
            Scene s{"maps"};
            sphereScene(s, Color{0.3f, 0.12f, 0.1f, 1.0f}, 0.0f, 0.5f, 4.0f, 0.8f, 0.05f);
            if (!fromFront) aimSun(s, false);
            eachMr(s, fn);
            return renderBall(s);
        };
        auto meanDiff = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
            double sum = 0; int n = 0;
            for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) if (onBall(a, i)) { for (int k = 0; k < 3; ++k) sum += std::abs((int)a[i * 4 + k] - (int)b[i * 4 + k]); n += 3; }
            return n ? sum / n : 0.0;
        };
        auto halfway = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, const std::vector<std::uint8_t>& m) {
            double sum = 0; int n = 0;
            for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i)
                if (onBall(m, i)) for (int k = 0; k < 3; ++k) { sum += std::fabs(m[i * 4 + k] - 0.5 * (a[i * 4 + k] + b[i * 4 + k])); ++n; }
            return n ? sum / n : 0.0;
        };
        const std::vector<std::uint8_t> c0 = ball([](MeshRenderer&) {}, true);
        const std::vector<std::uint8_t> c1 = ball([](MeshRenderer& m) { m.clearCoat = 1.0f; m.clearCoatRoughness = 0.2f; }, true);
        const std::vector<std::uint8_t> cm = ball([](MeshRenderer& m) { m.clearCoat = 1.0f; m.clearCoatRoughness = 0.2f; m.clearCoatMap = "@okr_map_half"; }, true);
        const std::vector<std::uint8_t> s0 = ball([](MeshRenderer& m) { m.specular = 0.0f; }, false);
        const std::vector<std::uint8_t> s1 = ball([](MeshRenderer& m) { m.specular = 0.0f; m.sheenColor = Color{0.8f, 0.8f, 0.8f, 1.0f}; }, false);
        const std::vector<std::uint8_t> sm = ball([](MeshRenderer& m) { m.specular = 0.0f; m.sheenColor = Color{0.8f, 0.8f, 0.8f, 1.0f}; m.sheenColorMap = "@okr_map_half"; }, false);
        const std::vector<std::uint8_t> a90 = ball([](MeshRenderer& m) { m.metallic = 1.0f; m.color = Color{0.9f, 0.9f, 0.9f, 1.0f}; m.shininess = 64.0f; m.anisotropy = 0.85f; m.anisotropyRotation = 90.0f; }, true);
        const std::vector<std::uint8_t> a0 = ball([](MeshRenderer& m) { m.metallic = 1.0f; m.color = Color{0.9f, 0.9f, 0.9f, 1.0f}; m.shininess = 64.0f; m.anisotropy = 0.85f; }, true);
        const std::vector<std::uint8_t> am = ball([](MeshRenderer& m) { m.metallic = 1.0f; m.color = Color{0.9f, 0.9f, 0.9f, 1.0f}; m.shininess = 64.0f; m.anisotropy = 0.85f; m.anisotropyMap = "@okr_map_turn"; }, true);
        const double coatGap = meanDiff(c0, c1), coatHalf = halfway(c0, c1, cm);
        const double sheenGap = meanDiff(s0, s1), sheenHalf = halfway(s0, s1, sm);
        const double turnMap = meanDiff(am, a90), turnNone = meanDiff(a0, a90);
        std::printf("  clear coat: off vs on %.2f, the half map from halfway %.2f; sheen: off vs on %.2f, half map from halfway %.2f;"
                    " brushed map (90 degrees) vs rotation 90 %.2f (vs rotation 0: %.2f)\n", coatGap, coatHalf, sheenGap, sheenHalf, turnMap, turnNone);
        CHECK(coatGap > 1.5 && coatHalf < 1.0 && coatHalf < coatGap / 4.0);
        CHECK(sheenGap > 3.0 && sheenHalf < 1.0 && sheenHalf < sheenGap / 4.0);
        CHECK(turnNone > 1.0 && turnMap < 0.5 && turnMap < turnNone / 4.0);
    }

    // Large pictures for people to look at (only when OKAY_TEST_SHOTS is set): a row of spheres, one per material model,
    // and decals on a wall and a floor, each with the features on and off.
    if (shots) {
        TEST_STEP("showcase pictures (960 x 540): the material models and decals, on and off");
        const int SW = 960, SH = 540;
        const Vec3 sEye{0, 1.6f, 7.5f};
        const Mat4 sVp = Mat4::Perspective(38.0f, (float)SW / SH, 0.1f, 60.0f) * Mat4::LookAt(sEye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
        auto stage = [](Scene& sc) {
            GameObject* fl = sc.CreateGameObject("Floor");
            auto* fm = fl->AddComponent<MeshRenderer>();
            fm->mesh = Mesh::Cube(1.0f);
            fm->color = Color{0.55f, 0.55f, 0.58f, 1.0f};
            fm->specular = 0.5f; fm->shininess = 16.0f;
            fl->transform->localScale = Vec3{16.0f, 0.2f, 10.0f};
            fl->transform->localPosition = Vec3{0, -0.1f, 0};
            GameObject* wall = sc.CreateGameObject("Wall");
            auto* wm = wall->AddComponent<MeshRenderer>();
            wm->mesh = Mesh::Cube(1.0f);
            wm->color = Color{0.7f, 0.68f, 0.62f, 1.0f};
            wm->specular = 0.5f; wm->shininess = 8.0f;
            wall->transform->localScale = Vec3{16.0f, 6.0f, 0.2f};
            wall->transform->localPosition = Vec3{0, 3.0f, -2.5f};
            GameObject* sun = sc.CreateGameObject("Sun");
            auto* l = sun->AddComponent<Light>();
            l->intensity = 1.1f; l->ambient = 0.25f;
            sun->transform->localRotation = Quat::Euler(40.0f, 200.0f, 0);
            if (sun->transform->Forward().z > 0.0f) sun->transform->localRotation = Quat::Euler(40.0f, 20.0f, 0);
            GameObject* rim = sc.CreateGameObject("Back light");   // behind the spheres: the subsurface and sheen show
            auto* rl = rim->AddComponent<Light>();
            rl->type = Light::Type::Point; rl->intensity = 2.0f; rl->range = 6.0f;
            rl->color = Color{1.0f, 0.9f, 0.8f, 1.0f};
            rim->transform->localPosition = Vec3{0.0f, 1.2f, -1.6f};
            sc.renderSettings.skybox = true;
            sc.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            sc.renderSettings.skyTop = Color{0.25f, 0.45f, 0.85f, 1.0f};
            sc.renderSettings.skyHorizon = Color{0.75f, 0.78f, 0.8f, 1.0f};
            sc.renderSettings.skyBottom = Color{0.35f, 0.3f, 0.25f, 1.0f};
            sc.renderSettings.post.bloom = true;
        };
        auto shoot = [&](Scene& sc, const char* name) {
            sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
            std::vector<std::uint8_t> px;
            for (int f = 0; f < 6; ++f) px = rhitest::Bytes(r->RenderScene(sc, sVp, sEye, SW, SH, clear), SW, SH);   // TAA settles
            rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), SW, SH), SW, SH);
        };
        for (int on = 0; on < 2; ++on) {
            Scene sc{"materials"};
            stage(sc);
            const char* names[6] = {"Plain", "Clear coat", "Sheen", "Subsurface", "Brushed", "Glow"};
            for (int k = 0; k < 6; ++k) {
                GameObject* b = sc.CreateGameObject(names[k]);
                auto* mr = b->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Sphere(0.6f, 48, 64);
                b->transform->localPosition = Vec3{-3.75f + 1.5f * k, 0.6f, 0};
                mr->specular = 0.5f; mr->shininess = 16.0f;
                mr->color = Color{0.7f, 0.12f, 0.1f, 1.0f};
                if (k == 1) { mr->shininess = 4.0f; if (on) { mr->clearCoat = 1.0f; mr->clearCoatRoughness = 0.03f; } }
                if (k == 2) { mr->color = Color{0.08f, 0.1f, 0.3f, 1.0f}; mr->shininess = 2.0f; mr->specular = 0.0f;
                              if (on) { mr->sheenColor = Color{0.9f, 0.9f, 1.0f, 1.0f}; mr->sheenRoughness = 0.4f; } }
                if (k == 3) { mr->color = Color{0.85f, 0.65f, 0.55f, 1.0f}; if (on) { mr->subsurface = 1.0f; mr->thickness = 0.03f; } }
                if (k == 4) { mr->color = Color{0.9f, 0.9f, 0.92f, 1.0f}; mr->metallic = 1.0f; mr->shininess = 64.0f;
                              if (on) mr->anisotropy = 0.85f; }
                if (k == 5) { mr->color = Color{0.1f, 0.1f, 0.1f, 1.0f}; mr->emissive = Color{1.0f, 0.45f, 0.1f, 1.0f};
                              mr->emissiveStrength = on ? 4.0f : 1.0f; }
            }
            shoot(sc, on ? "okr_showcase_materials_on.png" : "okr_showcase_materials_off.png");
        }
        // Decal pictures, made here: a ring-shaped stain with soft alpha, and bumps (a tangent-space normal picture).
        Image stain(128, 128), bumps(128, 128);
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x) {
                const float u = (x + 0.5f) / 64.0f - 1.0f, v = (y + 0.5f) / 64.0f - 1.0f, d = std::sqrt(u * u + v * v);
                const float ring = std::max(0.0f, 1.0f - std::fabs(d - 0.65f) / 0.25f) + std::max(0.0f, 0.6f - d) * 0.8f;
                stain.SetPixel(x, y, Color{0.25f, 0.12f, 0.04f, std::min(1.0f, ring)});
                const float nx = 0.45f * std::sin(u * 9.0f) * std::cos(v * 9.0f), ny = 0.45f * std::cos(u * 9.0f) * std::sin(v * 9.0f);
                bumps.SetPixel(x, y, Color{nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 1.0f, d < 0.95f ? 1.0f : 0.0f});
            }
        RegisterTexture("@okr_decal_stain", stain);
        RegisterTexture("@okr_decal_bumps", bumps);
        for (int on = 0; on < 2; ++on) {
            Scene sc{"decals"};
            stage(sc);
            if (on) {
                auto put = [&](const char* name, Vec3 at, float pitch, float yaw, Vec3 size) {
                    GameObject* go = sc.CreateGameObject(name);
                    go->transform->localPosition = at;
                    go->transform->localRotation = Quat::Euler(pitch, yaw, 0);
                    auto* d = go->AddComponent<Decal>();
                    d->size = size;
                    return d;
                };
                // Floor: a stain, a wet patch (roughness only), bumps; wall: a stain and bumps. Each faces its surface.
                auto down = [&](Decal* d) { GameObject* g = d->gameObject; if (g->transform->Forward().y > -0.9f) g->transform->localRotation = Quat::Euler(-90.0f, 0, 0); };
                auto intoWall = [&](Decal* d) { GameObject* g = d->gameObject; if (g->transform->Forward().z > -0.9f) g->transform->localRotation = Quat::Euler(0, 180.0f, 0); };
                Decal* s1 = put("Floor stain", Vec3{-2.5f, 0.5f, 2.2f}, 90.0f, 0, Vec3{2.0f, 2.0f, 1.0f}); s1->texture = "@okr_decal_stain"; down(s1);
                Decal* s2 = put("Wet patch", Vec3{0.3f, 0.5f, 2.2f}, 90.0f, 0, Vec3{2.5f, 1.6f, 1.0f}); s2->tint = Color{0.6f, 0.6f, 0.65f, 0.6f}; s2->roughness = 0.05f; down(s2);
                Decal* s3 = put("Floor bumps", Vec3{2.8f, 0.5f, 2.2f}, 90.0f, 0, Vec3{1.8f, 1.8f, 1.0f});
                s3->normalMap = "@okr_decal_bumps"; s3->normalStrength = 1.5f; down(s3);
                Decal* w1 = put("Wall stain", Vec3{-1.5f, 2.2f, -1.6f}, 0, 180.0f, Vec3{2.2f, 2.2f, 1.5f}); w1->texture = "@okr_decal_stain"; intoWall(w1);
                Decal* w2 = put("Wall bumps", Vec3{1.8f, 2.0f, -1.6f}, 0, 180.0f, Vec3{2.0f, 2.0f, 1.5f});
                w2->normalMap = "@okr_decal_bumps"; w2->normalStrength = 1.5f; intoWall(w2);
            }
            shoot(sc, on ? "okr_showcase_decals_on.png" : "okr_showcase_decals_off.png");
        }
        // Version 2: glass (a clear sphere, a thick tinted block, frosted glass) in front of a checked wall, and 64 decals.
        Image checker(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const bool odd = ((x / 8) + (y / 8)) % 2 == 1;
                checker.SetPixel(x, y, odd ? Color{0.15f, 0.18f, 0.3f, 1.0f} : Color{0.95f, 0.9f, 0.75f, 1.0f});
            }
        RegisterTexture("@okr_checker", checker);
        auto checkedStage = [&](Scene& sc) {
            stage(sc);
            for (const auto& go : sc.Objects())
                if (go->name == "Wall" || go->name == "Floor")
                    if (auto* m = go->GetComponent<MeshRenderer>()) { m->texture = "@okr_checker"; m->tiling = Vec2{4.0f, 2.0f}; }
        };
        for (int on = 0; on < 2; ++on) {
            Scene sc{"glass"};
            checkedStage(sc);
            auto put = [&](const char* name, const Mesh& mesh, Vec3 at, Vec3 scale) {
                GameObject* g = sc.CreateGameObject(name);
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = mesh;
                m->color = Color::White; m->specular = 0.5f; m->roughness = 0.02f;
                g->transform->localPosition = at;
                g->transform->localScale = scale;
                g->transform->localRotation = Quat::Euler(0, 25.0f, 0);
                return m;
            };
            MeshRenderer* clearBall = put("Clear sphere", Mesh::Sphere(0.75f, 48, 64), Vec3{-2.6f, 0.75f, 0.5f}, Vec3{1, 1, 1});
            MeshRenderer* block = put("Tinted block", Mesh::Cube(1.0f), Vec3{0.0f, 0.7f, 0.5f}, Vec3{1.3f, 1.4f, 1.0f});
            MeshRenderer* frost = put("Frosted pane", Mesh::Cube(1.0f), Vec3{2.6f, 0.9f, 0.5f}, Vec3{1.6f, 1.8f, 0.08f});
            if (on) {
                clearBall->transmission = 1.0f; clearBall->ior = 1.5f; clearBall->thickness = 1.0f;
                block->transmission = 1.0f; block->ior = 1.5f; block->thickness = 1.0f;
                block->attenuationColor = Color{0.2f, 0.7f, 0.45f, 1.0f}; block->attenuationDistance = 0.6f;
                frost->transmission = 1.0f; frost->ior = 1.5f; frost->thickness = 0.08f; frost->roughness = 0.6f;
            } else {
                for (MeshRenderer* m : {clearBall, block, frost}) m->color = Color{0.75f, 0.8f, 0.85f, 1.0f};
            }
            shoot(sc, on ? "okr_showcase_glass_on_v2.png" : "okr_showcase_glass_off_v2.png");
        }
        for (int on = 0; on < 2; ++on) {
            Scene sc{"64 decals"};
            stage(sc);
            if (on)
                for (int k = 0; k < 64; ++k) {
                    GameObject* go = sc.CreateGameObject("Spot");
                    go->transform->localPosition = Vec3{-3.15f + 0.9f * (float)(k % 8), 0.3f + 0.36f * (float)(k / 8), -1.6f};
                    go->transform->localRotation = Quat::Euler(0, 180.0f, (float)(k * 23));
                    if (go->transform->Forward().z > -0.9f) go->transform->localRotation = Quat::Euler(0, 0, (float)(k * 23));
                    auto* d = go->AddComponent<Decal>();
                    d->size = Vec3{0.34f, 0.34f, 1.5f};
                    d->texture = k % 3 == 2 ? std::string() : "@okr_decal_stain";
                    if (k % 3 == 1) d->normalMap = "@okr_decal_bumps";
                    d->tint = Color{0.4f + 0.6f * (float)((k * 37) % 11) / 10.0f, 0.3f + 0.7f * (float)((k * 53) % 7) / 6.0f,
                                    0.3f + 0.7f * (float)((k * 19) % 5) / 4.0f, k % 3 == 2 ? 0.7f : 1.0f};
                }
            shoot(sc, on ? "okr_showcase_decals64_on_v2.png" : "okr_showcase_decals64_off_v2.png");
        }
    }

    TEST_STEP("the environment's reflection: a smooth metal shows the sky above and the ground below");
    {
        Scene s{"reflection"};
        sphereScene(s, Color::White, 1.0f, 0.5f, 256.0f, 0.0f, 0.1f);
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
        s.renderSettings.skyTop = Color{0.1f, 0.2f, 0.9f, 1.0f};
        s.renderSettings.skyHorizon = Color{0.6f, 0.6f, 0.6f, 1.0f};
        s.renderSettings.skyBottom = Color{0.6f, 0.3f, 0.1f, 1.0f};
        const std::vector<std::uint8_t> px = renderBall(s);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        const std::vector<std::uint8_t> again = renderBall(s);
        const SceneRenderer::Stats st2 = r->Scene3D()->LastStats();
        const std::uint32_t bakes = r->Scene3D()->EnvironmentBakes();
        const std::size_t top = (std::size_t)(PH / 2 - 26) * PW + PW / 2, bottom = (std::size_t)(PH / 2 + 26) * PW + PW / 2;
        std::printf("  upper sphere %d %d %d, lower sphere %d %d %d; baked this frame %d, then %d (%u bakes so far)\n",
                    px[top * 4], px[top * 4 + 1], px[top * 4 + 2], px[bottom * 4], px[bottom * 4 + 1], px[bottom * 4 + 2],
                    (int)st.environmentBaked, (int)st2.environmentBaked, bakes);
        CHECK(st.environment && st2.environment);
        CHECK(!st2.environmentBaked);   // nothing changed: the atlas is kept
        CHECK(px[top * 4 + 2] > px[top * 4] + 40);         // the sky's blue above
        CHECK(px[bottom * 4] > px[bottom * 4 + 2] + 30);   // the ground's brown below
        CHECK(again == px);
        s.renderSettings.skyTop = Color{0.9f, 0.2f, 0.1f, 1.0f};   // a red sky: baked again, and the reflection follows
        const std::vector<std::uint8_t> red = renderBall(s);
        CHECK(r->Scene3D()->LastStats().environmentBaked);
        CHECK(red[top * 4] > red[top * 4 + 2] + 40);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_pbr_reflection.png", rhitest::FlipRows(px.data(), PW, PH), PW, PH);
    }

    TEST_STEP("light probes on the GPU: the baked grid colours the ambient, and follows the grid");
    {
        Scene s{"probes"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(220, 220, 220);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{8, 0.2f, 8};
        GameObject* sun = s.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = 0.0f;   // the ambient alone
        l->ambient = 0.3f;
        s.renderSettings.skybox = false;
        s.renderSettings.tonemap = false;
        const Vec3 eye{0, 5, 5};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        // A 2 x 2 x 2 grid whose every probe sees one colour from every direction: L00 = colour / Y00 gives that colour back.
        auto fill = [&](Vec3 c) {
            LightProbeGrid& g = s.renderSettings.probes;
            g.enabled = true; g.origin = Vec3{-4, -1, -4}; g.spacing = 8.0f; g.nx = g.ny = g.nz = 2;
            g.realtime = false;   // this step checks the CPU grid's upload (the GPU drawing of probes is the next steps')
            g.sh.assign(8u * 12u, 0.0f);
            for (int p = 0; p < 8; ++p) { g.sh[p * 12 + 0] = c.x / LightProbeGrid::kY00; g.sh[p * 12 + 1] = c.y / LightProbeGrid::kY00; g.sh[p * 12 + 2] = c.z / LightProbeGrid::kY00; }
        };
        s.Start(); s.Update(0.0f);
        auto shot = [&]() { return Shot64(*r, s, vp, eye, clear); };
        const std::size_t mid = kMid64;
        const std::vector<std::uint8_t> plain = shot();
        CHECK(!r->Scene3D()->LastStats().probes);
        fill(Vec3{0.8f, 0.1f, 0.05f});
        const std::uint32_t up0 = r->Scene3D()->ProbeUploads();
        const std::vector<std::uint8_t> red = shot();
        CHECK(r->Scene3D()->LastStats().probes);
        const std::vector<std::uint8_t> red2 = shot();
        const std::uint32_t up1 = r->Scene3D()->ProbeUploads();
        fill(Vec3{0.05f, 0.1f, 0.8f});
        const std::vector<std::uint8_t> blue = shot();
        const std::uint32_t up2 = r->Scene3D()->ProbeUploads();
        s.renderSettings.probes.enabled = false;
        const std::vector<std::uint8_t> off = shot();
        // The CPU's ambient for the same point (LightProbeGrid::Ambient), times the floor's colour: the GPU's must match.
        fill(Vec3{0.8f, 0.1f, 0.05f});
        const Vec3 cpu = s.renderSettings.probes.Ambient(Vec3{0, 0, 0}, Vec3{0, 1, 0});
        std::printf("  no probes %d %d %d; red probes %d %d %d (CPU %.0f %.0f %.0f); blue probes %d %d %d; off again %d %d %d; uploads %u %u %u\n",
                    plain[mid], plain[mid + 1], plain[mid + 2], red[mid], red[mid + 1], red[mid + 2],
                    cpu.x * 220.0f, cpu.y * 220.0f, cpu.z * 220.0f, blue[mid], blue[mid + 1], blue[mid + 2],
                    off[mid], off[mid + 1], off[mid + 2], up0, up1, up2);
        CHECK(std::abs((int)plain[mid] - (int)plain[mid + 1]) <= 8);
        CHECK(red[mid] > red[mid + 1] + 80);
        CHECK(std::abs((float)red[mid] - cpu.x * 220.0f) <= 6.0f && std::abs((float)red[mid + 2] - cpu.z * 220.0f) <= 6.0f);
        CHECK(blue[mid + 2] > blue[mid] + 80);
        CHECK(red2 == red);
        CHECK(up1 == up0 + 1 && up2 == up1 + 1);   // uploaded when it changed, not every frame
        CHECK(off == plain);
        s.renderSettings.probes.Clear();
    }

    TEST_STEP("reflection probes: a mirror ball in a red room reflects the room, not the blue sky; baked once, again when moved");
    {
        Scene s{"probe room"};
        // A room 8 x 4 x 8 of red walls (thin boxes), lit only by the ambient; a smooth white metal ball in the middle.
        auto wall = [&](Vec3 pos, Vec3 scale) {
            GameObject* w = s.CreateGameObject("Wall");
            auto* mr = w->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = Color{0.9f, 0.1f, 0.05f, 1.0f};
            w->transform->localPosition = pos;
            w->transform->localScale = scale;
        };
        wall({0, -0.1f, 0}, {8, 0.2f, 8});  wall({0, 4.1f, 0}, {8, 0.2f, 8});
        wall({-4.1f, 2, 0}, {0.2f, 4, 8}); wall({4.1f, 2, 0}, {0.2f, 4, 8});
        wall({0, 2, -4.1f}, {8, 4, 0.2f}); wall({0, 2, 4.1f}, {8, 4, 0.2f});
        GameObject* ball = s.CreateGameObject("Ball");
        auto* bm = ball->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Sphere(0.8f, 48, 64);
        bm->color = Color::White;
        bm->metallic = 1.0f;
        bm->roughness = 0.05f;
        ball->transform->localPosition = Vec3{0, 2, 0};
        GameObject* sun = s.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = 0.0f;
        l->ambient = 0.6f;
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
        s.renderSettings.skyTop = s.renderSettings.skyHorizon = s.renderSettings.skyBottom = Color{0.1f, 0.3f, 0.9f, 1.0f};
        s.renderSettings.tonemap = false;
        s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        const Vec3 eye{0, 2, 3.5f};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 2, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        auto shot = [&]() { return Shot64(*r, s, vp, eye, clear); };
        const std::size_t mid = kMid64;   // the ball's centre: it reflects what is behind the camera
        const std::vector<std::uint8_t> sky = shot();
        GameObject* probeGo = s.CreateGameObject("Probe");
        auto* probe = probeGo->AddComponent<ReflectionProbe>();
        probe->size = Vec3{8, 4, 8};
        probe->blendDistance = 0.0f;
        probe->resolution = 64;
        probeGo->transform->localPosition = Vec3{0, 2, 0};
        const std::vector<std::uint8_t> room = shot();
        const SceneRenderer::Stats st1 = r->Scene3D()->LastStats();
        const std::vector<std::uint8_t> again = shot();
        const SceneRenderer::Stats st2 = r->Scene3D()->LastStats();
        probeGo->transform->localPosition = Vec3{0, 2.2f, 0};   // moved: drawn again
        shot();
        const SceneRenderer::Stats st3 = r->Scene3D()->LastStats();
        probe->Rebake();
        shot();
        const SceneRenderer::Stats st4 = r->Scene3D()->LastStats();
        std::printf("  ball centre without a probe %d %d %d, with it %d %d %d; probes %u, bakes %u, then %u, moved %u, Rebake %u\n",
                    sky[mid], sky[mid + 1], sky[mid + 2], room[mid], room[mid + 1], room[mid + 2], st1.reflectionProbes,
                    st1.reflectionProbeBakes, st2.reflectionProbeBakes, st3.reflectionProbeBakes, st4.reflectionProbeBakes);
        CHECK(sky[mid + 2] > sky[mid] + 40);     // the sky's blue
        CHECK(room[mid] > room[mid + 2] + 40);   // the room's red walls
        CHECK(st1.reflectionProbes == 1 && st1.reflectionProbeBakes == 1);
        CHECK(st2.reflectionProbeBakes == 0 && again == room);
        CHECK(st3.reflectionProbeBakes == 1 && st4.reflectionProbeBakes == 1);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_pbr_probe_room.png", rhitest::FlipRows(room.data(), 64, 64), 64, 64);
    }

    TEST_STEP("light probes on the GPU: the same harmonics as the CPU bake, drawn again when the scene changes, none when still");
    {
        // A grey floor, a red wall and the sun; the CPU bake is the reference. Then the GPU bake starts from a wrong value
        // (the grid zeroed) and must come back to the CPU's picture.
        Scene s{"gpu probes"};
        AddLightFloor(s, 10.0f);
        GameObject* wall = s.CreateGameObject("Red wall");
        auto* wm = wall->AddComponent<MeshRenderer>();
        wm->mesh = Mesh::Cube(1.0f);
        wm->color = Color{0.9f, 0.1f, 0.05f, 1.0f};
        wall->transform->localPosition = Vec3{0, 1.5f, -2.0f};
        wall->transform->localScale = Vec3{6.0f, 3.0f, 0.3f};
        GameObject* sun = s.CreateGameObject("Sun");
        auto* sl = sun->AddComponent<Light>();
        sl->intensity = 1.0f;
        sl->ambient = 0.3f;
        sun->transform->localRotation = Quat::Euler(50.0f, 160.0f, 0);
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
        s.renderSettings.skyTop = s.renderSettings.skyHorizon = s.renderSettings.skyBottom = Color{0.5f, 0.6f, 0.8f, 1.0f};
        s.renderSettings.tonemap = false;
        s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const LightProbeBakeResult br = BakeLightProbes(s, s.renderSettings.probes, 2.5f);
        s.renderSettings.probes.realtime = false;   // the CPU bake as it is first (on by default)
        std::printf("  CPU bake: %s\n", br.message.c_str());
        CHECK(br.ok);
        const Vec3 eye{0, 3.5f, 6.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, -1.0f}, Vec3{0, 1, 0});
        auto shot = [&]() { return Shot64(*r, s, vp, eye, clear); };
        const std::vector<std::uint8_t> cpu = shot();
        CHECK(r->Scene3D()->LastStats().probes && r->Scene3D()->LastStats().lightProbeBakes == 0);
        // The GPU: every probe drawn in one frame (a large budget), from a zeroed start.
        const std::vector<float> cpuSh = s.renderSettings.probes.sh;
        std::fill(s.renderSettings.probes.sh.begin(), s.renderSettings.probes.sh.end(), 0.0f);
        const std::vector<std::uint8_t> zero = shot();
        s.renderSettings.probes.realtime = true;
        const int budgetWas = SceneRenderer::LightProbeBudget();
        SceneRenderer::LightProbeBudget() = 1000;
        const std::vector<std::uint8_t> gpu = shot();
        const std::uint32_t first = r->Scene3D()->LastStats().lightProbeBakes;
        const std::vector<std::uint8_t> still = shot();
        const std::uint32_t second = r->Scene3D()->LastStats().lightProbeBakes;
        int bigC = 0, bigZ = 0;
        const double dCpu = MeanAbs(gpu, cpu, &bigC), dZero = MeanAbs(zero, cpu, &bigZ);
        std::printf("  %d probes: GPU against CPU mean %.2f (%d off by > 40); the zeroed grid against CPU %.2f; GPU bakes %u, then %u while still\n",
                    br.probes, dCpu, bigC, dZero, first, second);
        CHECK(first == (std::uint32_t)br.probes && second == 0);
        CHECK(dZero > 3.0);              // the probes matter in this picture
        CHECK(dCpu < 6.0 && bigC == 0 && dCpu < dZero / 5.0);
        // The wall moves: drawn again, two a frame with a budget of 2.
        SceneRenderer::LightProbeBudget() = 2;
        wall->transform->localPosition = Vec3{0.5f, 1.5f, -2.0f};
        shot();
        const std::uint32_t moved = r->Scene3D()->LastStats().lightProbeBakes;
        shot();
        const std::uint32_t next = r->Scene3D()->LastStats().lightProbeBakes;
        std::printf("  after the wall moved: %u probes this frame, %u the next (budget 2)\n", moved, next);
        CHECK(moved == 2 && next == 2);
        SceneRenderer::LightProbeBudget() = budgetWas;
        s.renderSettings.probes.realtime = false;
        s.renderSettings.probes.sh = cpuSh;
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_probes_cpu.png", rhitest::FlipRows(cpu.data(), 64, 64), 64, 64);
            rhitest::SaveUpright(std::string(shots) + "/okr_probes_gpu.png", rhitest::FlipRows(gpu.data(), 64, 64), 64, 64);
        }
    }

    TEST_STEP("a reflection probe's irradiance lights the diffuse inside its box");
    {
        Scene s{"probe irradiance"};
        auto wall = [&](Vec3 pos, Vec3 scale) {
            GameObject* w = s.CreateGameObject("Wall");
            auto* mr = w->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = Color{0.9f, 0.1f, 0.05f, 1.0f};
            mr->emissive = Color{0.6f, 0.05f, 0.02f, 1.0f};   // glowing red walls: the room's light is red
            w->transform->localPosition = pos;
            w->transform->localScale = scale;
        };
        wall({0, -0.1f, 0}, {8, 0.2f, 8});  wall({0, 4.1f, 0}, {8, 0.2f, 8});
        wall({-4.1f, 2, 0}, {0.2f, 4, 8}); wall({4.1f, 2, 0}, {0.2f, 4, 8});
        wall({0, 2, -4.1f}, {8, 4, 0.2f}); wall({0, 2, 4.1f}, {8, 4, 0.2f});
        GameObject* ball = s.CreateGameObject("Ball");
        auto* bm = ball->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Sphere(0.8f, 32, 48);
        bm->color = Color::White;   // a plain white non-metal: only diffuse
        ball->transform->localPosition = Vec3{1.0f, 1.5f, 0};
        GameObject* sun = s.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = 0.0f;
        l->ambient = 0.4f;   // a grey ambient
        s.renderSettings.skybox = false;
        s.renderSettings.tonemap = false;
        s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        const Vec3 eye{1.0f, 1.5f, 3.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{1.0f, 1.5f, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        auto shot = [&]() { return Shot64(*r, s, vp, eye, clear); };
        const std::size_t mid = kMid64;
        const std::vector<std::uint8_t> grey = shot();
        GameObject* pg = s.CreateGameObject("Probe");
        auto* probe = pg->AddComponent<ReflectionProbe>();
        probe->size = Vec3{8, 4, 8};
        probe->blendDistance = 0.0f;
        pg->transform->localPosition = Vec3{0, 2, 0};
        const std::vector<std::uint8_t> red = shot();
        std::printf("  white ball: grey ambient %d %d %d; with the probe in the red room %d %d %d\n",
                    grey[mid], grey[mid + 1], grey[mid + 2], red[mid], red[mid + 1], red[mid + 2]);
        CHECK(std::abs((int)grey[mid] - (int)grey[mid + 2]) <= 6);
        CHECK(red[mid] > red[mid + 2] + 40);
    }

    TEST_STEP("statistics and the GPU frame timer");
    {
        const okr::FrameStats f = r->GetDevice()->LastFrame();
        std::printf("  last frame: %u draws, %llu triangles, %u uploads, %u read-backs, gpu %.3f ms (frame %llu)\n", f.draws,
                    (unsigned long long)f.triangles, f.uploads, f.readbacks, f.gpuMs, (unsigned long long)f.gpuFrame);
        CHECK(f.draws > 0 && f.triangles > 0 && f.readbacks >= 1);   // the frame's own, and the occluder picture's when one started
        GpuTimer* t = r->HardwareTimer();
        CHECK(t != nullptr);
        if (t) {
            SetActiveGpuTimer(t);
            rhitest::BoxScene bb;
            for (int i = 0; i < 4; ++i) r->RenderScene(bb.s, bb.vp, bb.eye, bb.W, bb.H, clear);
            GpuFrameTiming gt;
            int got = 0;
            while (t->Poll(gt)) { ++got; CHECK(gt.fromHardware && gt.totalMs >= 0.0); }
            SetActiveGpuTimer(nullptr);
            std::printf("  GPU timer: %d frames answered (timer queries %s)\n", got, r->GetDevice()->GetCaps().gpuTiming ? "on" : "not offered");
            if (r->GetDevice()->GetCaps().gpuTiming) CHECK(got >= 1);
        }
    }
    TEST_STEP("cube textures: six faces with their levels, sampled by direction");
    {
        Device& dev = *r->GetDevice();
        const Caps& c = dev.GetCaps();
        std::printf("  cube formats 0x%x, native 2D formats 0x%x, emulated 0x%x\n", c.cubeFormats, c.textureFormats, c.emulatedFormats);
        CHECK(TextureFormatUsable(c, TextureFormat::RGBA8, true));
        // Faces 4 x 4 with 3 levels. Level 0 of face f: its own colour, except face 0 (+X) and face 2 (+Y), whose last
        // row (t > 0.75) is white; level 1: the face colour halved; level 2: black with the face index in blue.
        const int faceRgb[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255}};
        std::vector<std::vector<std::uint8_t>> data;
        std::vector<TextureLevel> levels;
        for (int f = 0; f < 6; ++f)
            for (int l = 0, sz = 4; l < 3; ++l, sz /= 2) {
                std::vector<std::uint8_t> px((std::size_t)sz * sz * 4u);
                for (int y = 0; y < sz; ++y)
                    for (int x = 0; x < sz; ++x) {
                        std::uint8_t* p = &px[((std::size_t)y * sz + x) * 4u];
                        const bool white = l == 0 && (f == 0 || f == 2) && y == sz - 1;
                        for (int k = 0; k < 3; ++k) p[k] = white ? 255 : l == 0 ? faceRgb[f][k] : l == 1 ? faceRgb[f][k] / 2 : 0;
                        if (l == 2) p[2] = (std::uint8_t)(f * 40);
                        p[3] = 255;
                    }
                data.push_back(std::move(px));
            }
        for (const auto& d : data) levels.push_back(TextureLevel{d.data(), (std::uint32_t)d.size()});
        TextureDesc td; td.width = td.height = 4; td.cube = true;
        const okr::TextureHandle cube = dev.CreateTextureLevels(td, levels.data(), 3);
        if (!cube.Valid()) std::printf("  cube refused: %s\n", dev.LastError().c_str());
        CHECK(cube.Valid());
        // Wrong inputs are refused with a reason.
        TextureDesc bad = td; bad.height = 2;
        CHECK(!dev.CreateTextureLevels(bad, levels.data(), 3).Valid() && !dev.LastError().empty());
        CHECK(!dev.CreateTextureLevels(td, levels.data(), 2).Valid());   // neither 1 level nor the whole chain
        // Pixels 6 and 7: +X below the middle and +Y towards +Z (t = 0.8, the white last row).
        const std::string program = CubeFaceProgram("  if (i > 5.5) d = vec3(1.0, -0.6, 0.0);\n  if (i > 6.5) d = vec3(0.0, 1.0, 0.6);\n");
        SamplerDesc sd; sd.linear = false; sd.clamp = true;
        for (int lod = 0; lod < 3 && cube.Valid(); ++lod) {
            const std::vector<std::uint8_t> px = Probe(dev, program, cube, sd, (float)lod, 8);
            CHECK(px.size() == 32);
            if (px.size() != 32) break;
            std::printf("  level %d:", lod);
            for (int i = 0; i < 8; ++i) std::printf(" (%d %d %d)", px[i * 4], px[i * 4 + 1], px[i * 4 + 2]);
            std::printf("\n");
            for (int f = 0; f < 6; ++f) {
                // Axis directions hit the middle of the face (rows 1 and 2, never the white last row).
                const bool white = false;
                const int want[3] = {white ? 255 : lod == 0 ? faceRgb[f][0] : lod == 1 ? faceRgb[f][0] / 2 : 0,
                                     white ? 255 : lod == 0 ? faceRgb[f][1] : lod == 1 ? faceRgb[f][1] / 2 : 0,
                                     white ? 255 : lod == 0 ? faceRgb[f][2] : lod == 1 ? faceRgb[f][2] / 2 : f * 40};
                CHECK(Near(&px[(std::size_t)f * 4u], want[0], want[1], want[2], 2));
            }
            if (lod == 0) { CHECK(Near(&px[24], 255, 255, 255, 2)); CHECK(Near(&px[28], 255, 255, 255, 2)); }
        }
        {   // the other way, t = 0.2: the face colour (row 0), so a face's rows run from t = 0 as given
            std::string p2 = program;
            p2.replace(p2.find("vec3(1.0, -0.6, 0.0)"), 20, "vec3(1.0, 0.6, 0.0)  ");
            p2.replace(p2.find("vec3(0.0, 1.0, 0.6)"), 19, "vec3(0.0, 1.0, -0.6)");
            const std::vector<std::uint8_t> px = cube.Valid() ? Probe(dev, p2, cube, sd, 0.0f, 8) : std::vector<std::uint8_t>();
            CHECK(px.size() == 32 && Near(&px[24], 255, 0, 0, 2) && Near(&px[28], 0, 0, 255, 2));
        }
        dev.Destroy(cube);
        // A 2D texture through the same call (one RGBA16F level, 2 x 1: half floats 1.0 and 0.5).
        const std::uint16_t half[8] = {0x3C00, 0x3800, 0x0000, 0x3C00, 0x0000, 0x3C00, 0x3800, 0x3C00};
        TextureDesc t2; t2.width = 2; t2.height = 1; t2.format = TextureFormat::RGBA16F;
        const TextureLevel hl{half, sizeof(half)};
        const okr::TextureHandle hdr = dev.CreateTextureLevels(t2, &hl, 1);
        CHECK(hdr.Valid());
        const std::string prog2 =
            "program;\nattribute vec2 a_position;\ntexture tex;\nuniform vec4 u_lod;\n"
            "vertex { clip = vec4(a_position, 0.0, 1.0); }\n"
            "fragment { color = sampleLevel(tex, vec2((floor(fragcoord.x) + 0.5) / 2.0, 0.5), u_lod.x); }\n";
        const std::vector<std::uint8_t> px = hdr.Valid() ? Probe(dev, prog2, hdr, sd, 0.0f, 2) : std::vector<std::uint8_t>();
        CHECK(px.size() == 8 && Near(&px[0], 255, 128, 0, 2) && Near(&px[4], 0, 255, 128, 2));
        dev.Destroy(hdr);
    }

    TEST_STEP("block-compressed textures on the device: BC1-BC5, BC6H and BC7 blocks sampled as their colours");
    {
        Device& dev = *r->GetDevice();
        const Caps& c = dev.GetCaps();
        const std::string prog2 =
            "program;\nattribute vec2 a_position;\ntexture tex;\nuniform vec4 u_lod;\n"
            "vertex { clip = vec4(a_position, 0.0, 1.0); }\n"
            "fragment { color = sampleLevel(tex, vec2(0.375, 0.375), u_lod.x); }\n";
        SamplerDesc sd; sd.linear = false; sd.clamp = true;
        // One 4 x 4 level (one block) each: a solid colour from our own encoder, compared with our own decoder's colour.
        std::vector<std::uint8_t> solid(64);
        for (int i = 0; i < 16; ++i) { solid[i * 4] = 200; solid[i * 4 + 1] = 120; solid[i * 4 + 2] = 40; solid[i * 4 + 3] = 255; }
        struct Case { TextureFormat f; tex::BcFormat bc; const char* name; };
        const Case cases[] = {{TextureFormat::BC1, tex::BcFormat::BC1, "BC1"}, {TextureFormat::BC2, tex::BcFormat::BC2, "BC2"},
                              {TextureFormat::BC3, tex::BcFormat::BC3, "BC3"}, {TextureFormat::BC4, tex::BcFormat::BC4, "BC4"},
                              {TextureFormat::BC5, tex::BcFormat::BC5, "BC5"}};
        for (const Case& k : cases) {
            const bool native = TextureFormatNative(c, k.f), usable = TextureFormatUsable(c, k.f);
            std::printf("  %s: %s\n", k.name, native ? "native" : usable ? "decoded by bgfx" : "not on this device");
            if (c.backend == Backend::OpenGL) CHECK(native);   // Mesa samples S3TC and RGTC
            if (!usable) continue;
            const std::vector<std::uint8_t> block = tex::EncodeBc(solid.data(), 4, 4, k.bc);
            const std::vector<std::uint8_t> want = tex::DecodeBc(block.data(), block.size(), 4, 4, k.bc);
            TextureDesc td; td.width = td.height = 4; td.format = k.f;
            const TextureLevel lv{block.data(), (std::uint32_t)block.size()};
            const okr::TextureHandle t = dev.CreateTextureLevels(td, &lv, 1);
            CHECK(t.Valid());
            const std::vector<std::uint8_t> px = t.Valid() ? Probe(dev, prog2, t, sd, 0.0f, 1) : std::vector<std::uint8_t>();
            if (px.size() == 4) std::printf("    sampled %d %d %d, our decoder %d %d %d\n", px[0], px[1], px[2], want[0], want[1], want[2]);
            CHECK(px.size() == 4 && Near(px.data(), want[0], want[1], want[2], 3));
            dev.Destroy(t);
        }
        {   // BC7: a mode-6 block of one colour
            std::uint8_t block[16];
            SolidBc7(201, 101, 51, 255, block);
            const bool usable = TextureFormatUsable(c, TextureFormat::BC7);
            std::printf("  BC7: %s\n", TextureFormatNative(c, TextureFormat::BC7) ? "native" : usable ? "decoded by bgfx" : "not on this device");
            if (usable) {
                TextureDesc td; td.width = td.height = 4; td.format = TextureFormat::BC7;
                const TextureLevel lv{block, 16};
                const okr::TextureHandle t = dev.CreateTextureLevels(td, &lv, 1);
                CHECK(t.Valid());
                const std::vector<std::uint8_t> px = t.Valid() ? Probe(dev, prog2, t, sd, 0.0f, 1) : std::vector<std::uint8_t>();
                if (px.size() == 4) std::printf("    sampled %d %d %d\n", px[0], px[1], px[2]);
                CHECK(px.size() == 4 && Near(px.data(), 201, 101, 51, 1));
                dev.Destroy(t);
            }
        }
        {   // BC6H: an all-zero block (mode 0, every endpoint 0) is black
            const std::uint8_t block[16] = {};
            const bool usable = TextureFormatUsable(c, TextureFormat::BC6H);
            std::printf("  BC6H: %s\n", TextureFormatNative(c, TextureFormat::BC6H) ? "native" : usable ? "decoded by bgfx" : "not on this device");
            if (usable) {
                TextureDesc td; td.width = td.height = 4; td.format = TextureFormat::BC6H;
                const TextureLevel lv{block, 16};
                const okr::TextureHandle t = dev.CreateTextureLevels(td, &lv, 1);
                CHECK(t.Valid());
                const std::vector<std::uint8_t> px = t.Valid() ? Probe(dev, prog2, t, sd, 0.0f, 1) : std::vector<std::uint8_t>();
                CHECK(px.size() == 4 && Near(px.data(), 0, 0, 0, 1));
                dev.Destroy(t);
            }
        }
        // A block format whose size is not a multiple of 4 is refused (Direct3D would): such a picture goes up decoded.
        std::vector<std::uint8_t> six(32);
        TextureDesc bad; bad.width = 6; bad.height = 4; bad.format = TextureFormat::BC1;
        const TextureLevel bl{six.data(), 16};
        CHECK(!dev.CreateTextureLevels(bad, &bl, 1).Valid() && dev.LastError().find("multiple of 4") != std::string::npos);
    }

    TEST_STEP("DDS pictures in the scene: BC1 and BC3 draw close to their RGBA8 version, compressed on the device");
    {
        // 64 x 64: a colour gradient with a soft checker; its BC chain from our own encoder, written as .dds files.
        const int N = 64;
        std::vector<std::uint8_t> base((std::size_t)N * N * 4);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                std::uint8_t* p = &base[((std::size_t)y * N + x) * 4];
                const int chk = ((x / 8) + (y / 8)) % 2 ? 40 : 0;
                p[0] = (std::uint8_t)(x * 4); p[1] = (std::uint8_t)(y * 3 + chk); p[2] = (std::uint8_t)(200 - chk); p[3] = 255;
            }
        const std::string dir = tmpDir.Dir().generic_string();
        SceneRenderer* sc = r->Scene3D();
        CHECK(sc != nullptr);
        for (tex::BcFormat bc : {tex::BcFormat::BC1, tex::BcFormat::BC3}) {
            if (!sc) break;
            tex::DdsImage dds;
            dds.format = tex::DdsFormatFromBc(bc);
            dds.width = dds.height = N;
            const std::vector<std::vector<std::uint8_t>> chain = tex::GenerateMipsRGBA8(base.data(), N, N);
            for (std::size_t l = 0; l < chain.size(); ++l) {
                int w = 0, h = 0;
                tex::MipSize(N, N, (int)l, &w, &h);
                dds.mips.push_back(tex::EncodeBc(chain[l].data(), w, h, bc));
            }
            const std::string path = dir + "/okr_tex_" + tex::BcName(bc) + ".dds";
            const std::vector<std::uint8_t> file = tex::WriteDds(dds);
            { std::ofstream f(path, std::ios::binary); f.write((const char*)file.data(), (std::streamsize)file.size()); }
            // The reference: the same compressed top level decoded by our own decoder, as an RGBA8 picture.
            const std::vector<std::uint8_t> dec = tex::DecodeBc(dds.mips[0].data(), dds.mips[0].size(), N, N, bc);
            Image ref(N, N);
            std::memcpy(ref.Data(), dec.data(), dec.size());
            const std::string refName = std::string("@okr_tex_ref_") + tex::BcName(bc);
            RegisterTexture(refName, ref);
            Image orig(N, N);
            std::memcpy(orig.Data(), base.data(), base.size());
            RegisterTexture("@okr_tex_orig", orig);
            auto frame = [&](const std::string& picture) {
                Scene s{"dds"};
                GameObject* q = s.CreateGameObject("Box");
                auto* mr = q->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(2.0f);
                mr->unlit = true;
                mr->texture = picture;
                const Vec3 eye{0, 0, 3.2f};
                const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
                s.Start(); s.Update(0.0f);
                ApplySceneLight(s);
                return rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
            };
            const std::vector<std::uint8_t> a = frame(path), b = frame(refName), o = frame("@okr_tex_orig");
            int big = 0, bigO = 0;
            const double mean = MeanAbs(a, b, &big), meanO = MeanAbs(a, o, &bigO);
            std::printf("  %s: device texture %s; against the CPU-decoded RGBA8 picture mean %.2f (%d off by > 40); against the"
                        " uncompressed picture mean %.2f\n", tex::BcName(bc), sc->Textures().Describe(path).c_str(), mean, big, meanO);
            CHECK(sc->Textures().Describe(path) == tex::DdsFormatName(dds.format));   // compressed on the device, not decoded
            // The reference's mip chain is built from its decoded top level, the file's from the original picture, so
            // the levels below the top differ a little: no pixel far off, a small mean.
            CHECK(mean < 2.5 && big == 0);
            CHECK(meanO < 6.0);
            if (oldGl) {   // and against the old OpenGL renderer's upload of the same file
                Scene s{"dds-old"};
                GameObject* q = s.CreateGameObject("Box");
                auto* mr = q->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(2.0f); mr->unlit = true; mr->texture = path;
                Vec3 eye; Mat4 vp;
                FrontOfCube(s, eye, vp);
                const std::vector<std::uint8_t> old = oldFrame(s, vp, eye, 64, 64, 1, false);
                mr->texture = refName;   // the two renderers' usual difference on this scene, with an RGBA8 picture
                const std::vector<std::uint8_t> oldRef = oldFrame(s, vp, eye, 64, 64, 1, false);
                if (!old.empty() && !oldRef.empty()) {
                    int bigRef = 0;
                    const double m = MeanAbs(a, old, &big), base = MeanAbs(b, oldRef, &bigRef);
                    std::printf("    against the old OpenGL renderer's frame of the .dds: mean %.2f (%d off by > 40); of the RGBA8"
                                " picture: %.2f (%d)\n", m, big, base, bigRef);
                    CHECK(m < base + 1.0 && big <= bigRef + 8);   // the box edges differ between the two renderers in both
                }
            }
            std::remove(path.c_str());
        }
    }

    TEST_STEP("BC7 and cube .dds files: a BC7 picture drawn from its blocks, a BC1 cube map made from a file");
    {
        SceneRenderer* sc = r->Scene3D();
        const std::string dir = tmpDir.Dir().generic_string();
        // An 8 x 8 BC7 picture, every block the colour (201, 101, 51) in mode 6, the whole chain (8, 4, 2, 1).
        tex::DdsImage d7;
        d7.format = tex::DdsFormat::BC7; d7.width = d7.height = 8;
        std::uint8_t blk[16];
        SolidBc7(201, 101, 51, 255, blk);
        for (int l = 0; l < 4; ++l) {
            int w = 0, h = 0; tex::MipSize(8, 8, l, &w, &h);
            const int blocks = ((w + 3) / 4) * ((h + 3) / 4);
            std::vector<std::uint8_t> m;
            for (int b = 0; b < blocks; ++b) m.insert(m.end(), blk, blk + 16);
            d7.mips.push_back(m);
        }
        const std::string p7 = dir + "/okr_tex_bc7.dds";
        { const std::vector<std::uint8_t> f = tex::WriteDds(d7); std::ofstream o(p7, std::ios::binary); o.write((const char*)f.data(), (std::streamsize)f.size()); }
        // The CPU renderers cannot decode it: the picture asset is refused with the reason.
        std::string why;
        CHECK(!textures::Load(p7, &why).Valid() && why.find("BPTC") != std::string::npos);
        Scene s{"bc7"};
        GameObject* q = s.CreateGameObject("Box");
        auto* mr = q->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(2.0f); mr->unlit = true; mr->texture = p7;
        Vec3 eye; Mat4 vp;
        FrontOfCube(s, eye, vp);
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
        const std::size_t c = ((std::size_t)32 * 64 + 32) * 4;
        std::printf("  BC7 .dds on a box: %s on the device, centre %d %d %d\n", sc->Textures().Describe(p7).c_str(), px[c], px[c + 1], px[c + 2]);
        if (TextureFormatUsable(r->GetDevice()->GetCaps(), TextureFormat::BC7)) {
            CHECK(sc->Textures().Describe(p7) == "BC7");
            CHECK(Near(&px[c], 201, 101, 51, 3));
        }
        std::remove(p7.c_str());
        // A BC1 cube map from a file: six solid faces of different colours, sampled by direction.
        tex::DdsImage dc;
        dc.format = tex::DdsFormat::BC1; dc.width = dc.height = 4; dc.faces = 6;
        const int faceRgb[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255}};
        for (int f = 0; f < 6; ++f) {
            std::vector<std::uint8_t> solid(64);
            for (int i = 0; i < 16; ++i) { solid[i * 4] = (std::uint8_t)faceRgb[f][0]; solid[i * 4 + 1] = (std::uint8_t)faceRgb[f][1]; solid[i * 4 + 2] = (std::uint8_t)faceRgb[f][2]; solid[i * 4 + 3] = 255; }
            dc.mips.push_back(tex::EncodeBc(solid.data(), 4, 4, tex::BcFormat::BC1));
        }
        const std::vector<std::uint8_t> cf = tex::WriteDds(dc);
        tex::DdsImage rc;
        std::string err;
        CHECK(tex::ReadDds(cf.data(), cf.size(), &rc, &err) && rc.faces == 6);
        SamplerDesc sd; sd.linear = false; sd.clamp = true;
        const okr::TextureHandle cube = CreateDdsCube(*r->GetDevice(), rc, sd, &err);
        if (!cube.Valid()) std::printf("  cube map refused: %s\n", err.c_str());
        CHECK(cube.Valid());
        const std::string program = CubeFaceProgram();
        const std::vector<std::uint8_t> faces = cube.Valid() ? Probe(*r->GetDevice(), program, cube, sd, 0.0f, 6) : std::vector<std::uint8_t>();
        CHECK(faces.size() == 24);
        for (int f = 0; f < 6 && faces.size() == 24; ++f) CHECK(Near(&faces[(std::size_t)f * 4], faceRgb[f][0], faceRgb[f][1], faceRgb[f][2], 8));
        if (cube.Valid()) r->GetDevice()->Destroy(cube);
    }

    TEST_STEP("texture streaming: far away only the small levels are on the device, close up the finer ones stream in");
    {
        SceneRenderer* sc = r->Scene3D();
        const int N = 256;
        Image img(N, N);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) img.SetPixel(x, y, ((x / 16) + (y / 16)) % 2 ? Color::FromBytes(230, 230, 230) : Color::FromBytes(30, 60, 200));
        RegisterTexture("@okr_stream", img);
        Scene s{"stream"};
        GameObject* q = s.CreateGameObject("Box");
        auto* mr = q->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.0f);
        mr->unlit = true;
        mr->texture = "@okr_stream";
        RegisterTexture("@okr_stream2", img);   // a second picture beside it: the upload cap lets one load a frame through
        GameObject* q2 = s.CreateGameObject("Box2");
        auto* mr2 = q2->AddComponent<MeshRenderer>();
        mr2->mesh = Mesh::Cube(1.0f);
        mr2->unlit = true;
        mr2->texture = "@okr_stream2";
        q2->transform->localPosition = Vec3{1.2f, 0, 0};
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        auto at = [&](float dist) {
            const Vec3 eye{0, 0, dist};
            const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            return rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
        };
        TextureStreamer& ts = sc->Textures();
        const std::vector<std::uint8_t> farFrame = at(60.0f);
        const int farMip = ts.ResidentMip("@okr_stream");
        std::printf("  60 units away: resident from level %d (%u streamed)\n", farMip, sc->LastStats().streamedTextures);
        CHECK(farMip >= 4);
        CHECK(sc->LastStats().streamedTextures >= 1);
        // The same far frame with every level on the device: the dropped levels were never sampled.
        ts.GetSettings().on = false;
        const std::vector<std::uint8_t> farWhole = at(60.0f);
        CHECK(ts.ResidentMip("@okr_stream") == 0);
        int big = 0;
        const double mean = MeanAbs(farFrame, farWhole, &big);
        std::printf("  far frame streamed vs whole: mean %.2f, %d pixels off by > 40\n", mean, big);
        CHECK(mean < 1.0 && big == 0);
        ts.GetSettings().on = true;
        at(60.0f);
        CHECK(ts.ResidentMip("@okr_stream") == farMip);
        // Closer with an upload cap of one byte: the most visible picture's finer levels go up (one load always does),
        // the other's wait a frame (it keeps its small levels), then come.
        const int farMip2 = ts.ResidentMip("@okr_stream2");
        const float cap = ts.GetSettings().plan.uploadBytesPerFrame;
        ts.GetSettings().plan.uploadBytesPerFrame = 1.0f;
        at(1.5f);
        std::printf("  1.5 units away, upload cap 1 byte: levels %d and %d (were %d and %d), %u held back\n", ts.ResidentMip("@okr_stream"),
                    ts.ResidentMip("@okr_stream2"), farMip, farMip2, ts.LastStats().deferred);
        CHECK(ts.ResidentMip("@okr_stream") == 0);
        CHECK(ts.ResidentMip("@okr_stream2") == farMip2);
        CHECK(ts.LastStats().deferred >= 1);
        ts.GetSettings().plan.uploadBytesPerFrame = cap;
        at(1.5f);
        std::printf("  next frame, cap back: levels %d and %d\n", ts.ResidentMip("@okr_stream"), ts.ResidentMip("@okr_stream2"));
        CHECK(ts.ResidentMip("@okr_stream") == 0);
        CHECK(ts.ResidentMip("@okr_stream2") >= 0 && ts.ResidentMip("@okr_stream2") < farMip2);
        // A small budget holds it back again (the planner drops levels until it fits).
        const float budget = ts.GetSettings().plan.budgetBytes;
        ts.GetSettings().plan.budgetBytes = 64.0f * 1024.0f;
        at(1.5f);
        std::printf("  with a 64 KB budget: resident from level %d (over budget: %s)\n", ts.ResidentMip("@okr_stream"), ts.LastStats().overBudget ? "yes" : "no");
        CHECK(ts.ResidentMip("@okr_stream") >= 1);
        ts.GetSettings().plan.budgetBytes = budget;
    }

    TEST_STEP("temporal anti-aliasing: a still frame converges to a supersampled reference; a moving box leaves no trail");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const float black[4] = {0, 0, 0, 1};
        Scene s{"taa"};
        GameObject* q = TaaBoxScene(s);
        const Vec3 eye{0, 0, 4};
        const int W = 64;
        auto frame = [&](int size) {
            const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            return rhitest::Bytes(r->RenderScene(s, vp, eye, size, size, black), size, size);
        };
        // The reference: four times the size with no anti-aliasing, each 4 x 4 block averaged (16 samples a pixel).
        sc->Screen().antiAliasing = AntiAliasing::Off;
        const std::vector<std::uint8_t> big = frame(W * 4);
        const std::vector<std::uint8_t> ref = Downsample4(big, W);
        std::vector<std::uint8_t> aliased;
        const auto a0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 32; ++f) aliased = frame(W);
        const double msOff = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a0).count() / 32.0;
        sc->Screen().antiAliasing = AntiAliasing::Temporal;
        std::vector<std::uint8_t> taa;
        const auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 32; ++f) taa = frame(W);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 32.0;
        CHECK(sc->LastStats().taa && sc->LastStats().samples == 1);
        int bigA = 0, bigT = 0;
        const double meanA = MeanAbs(aliased, ref, &bigA), meanT = MeanAbs(taa, ref, &bigT);
        // Edge pixels only (where the reference is between the box and the background) say most about the edges.
        double edgeA = 0, edgeT = 0; int edges = 0;
        for (std::size_t i = 0; i < ref.size(); i += 4)
            if (ref[i] > 20 && ref[i] < 220) { edgeA += std::abs((int)aliased[i] - (int)ref[i]); edgeT += std::abs((int)taa[i] - (int)ref[i]); ++edges; }
        if (edges) { edgeA /= edges; edgeT /= edges; }
        std::printf("  still box, against the 16-sample reference: no AA mean %.2f (edge pixels %.1f), TAA after 32 frames mean %.2f"
                     " (edge pixels %.1f, %d edge pixels); %.1f ms a frame with TAA, %.1f without\n", meanA, edgeA, meanT, edgeT, edges, ms, msOff);
        CHECK(edges > 20);
        CHECK(edgeT < edgeA * 0.6);
        CHECK(meanT < meanA);
        {   // A still frame must also stand still: after it settled, a pixel changes little from one frame to the next. The
            // drawn frame is read with its jitter undone, so an edge does not step back and forth by the sub-pixel offset
            // every frame (the owner's report of 2.904.0.976: models' edges flickering in the editor with a still camera).
            std::vector<std::uint8_t> prev = taa;
            double change = 0; int n = 0;
            for (int f = 0; f < 8; ++f) {
                const std::vector<std::uint8_t> next = frame(W);
                for (std::size_t i = 0; i < ref.size(); i += 4)
                    if (ref[i] > 20 && ref[i] < 220) { change += std::abs((int)next[i] - (int)prev[i]); ++n; }
                prev = next;
            }
            if (n) change /= n;
            std::printf("  still box, settled: an edge pixel changes by %.2f a frame (mean over 8 frames)\n", change);
            CHECK(n > 0 && change < 7.0);   // 4.9 here (OpenGL, llvmpipe); 10.1 before the jitter was undone
        }
        {   // The camera moving round the still box (as the bench's camera paths): the frame stays as close to the reference
            // of its own last view as a still one (the history follows the camera through the motion vectors).
            Vec3 e2 = eye;
            Mat4 vp2;
            auto camAt = [&](int f) {
                const float a = 0.02f * (float)f;
                e2 = Vec3{4.0f * std::sin(a), 0.3f * (float)f * 0.02f, 4.0f * std::cos(a)};
                vp2 = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(e2, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            };
            std::vector<std::uint8_t> orbit;
            for (int f = 0; f < 24; ++f) { camAt(f); orbit = rhitest::Bytes(r->RenderScene(s, vp2, e2, W, W, black), W, W); }
            sc->Screen().antiAliasing = AntiAliasing::Off;
            const std::vector<std::uint8_t> big2 = rhitest::Bytes(r->RenderScene(s, vp2, e2, W * 4, W * 4, black), W * 4, W * 4);
            const std::vector<std::uint8_t> one = rhitest::Bytes(r->RenderScene(s, vp2, e2, W, W, black), W, W);
            sc->Screen().antiAliasing = AntiAliasing::Temporal;
            const std::vector<std::uint8_t> ref2 = Downsample4(big2, W);
            // On the edge pixels (where the reference is between box and background) the moving TAA frame must still be
            // closer to the reference than one frame without anti-aliasing: the history followed the camera.
            double eT = 0, eN = 0; int n = 0;
            for (std::size_t i = 0; i < ref2.size(); i += 4)
                if (ref2[i] > 20 && ref2[i] < 220) { eT += std::abs((int)orbit[i] - (int)ref2[i]); eN += std::abs((int)one[i] - (int)ref2[i]); ++n; }
            if (n) { eT /= n; eN /= n; }
            std::printf("  camera moving round the box (3.5 pixels a frame): edge pixels TAA %.1f, no AA %.1f (%d edge pixels)\n", eT, eN, n);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_taa_orbit.png", rhitest::FlipRows(orbit.data(), W, W), W, W);
                rhitest::SaveUpright(std::string(shots) + "/okr_taa_orbit_ref.png", rhitest::FlipRows(ref2.data(), W, W), W, W);
                rhitest::SaveUpright(std::string(shots) + "/okr_taa_orbit_noaa.png", rhitest::FlipRows(one.data(), W, W), W, W);
            }
            CHECK(n > 20 && eT < eN * 0.8);
        }
        // A box moving right by 1.5 pixels a frame: after it moved on, the floor it left must be the background again.
        sc->Screen().antiAliasing = AntiAliasing::Temporal;
        std::vector<std::uint8_t> moving, still;
        int ghosts = 0, worst = 0;
        for (int f = 0; f < 20; ++f) {
            q->transform->localPosition = Vec3{-1.2f + 0.06f * (float)f, 0, 0};
            moving = frame(W);
        }
        sc->Screen().antiAliasing = AntiAliasing::Off;
        still = frame(W);   // the box where it ended, no AA
        ghosts = TrailPixels(moving, still, W, &worst);
        std::printf("  moving box: %d background pixels brighter than 24 (brightest %d) behind it\n", ghosts, worst);
        CHECK(ghosts == 0);
        {   // A thin bright line (about a pixel thick, tilted so it crosses every sub-pixel row) on a still frame: after
            // TAA settles it keeps its place and its brightness against the 16-sample reference. Each column's brightest
            // pixel and its brightness-weighted row are compared. Undoing the jitter with the wrong sign (or in the wrong
            // units) on a backend shifts every new frame by twice the jitter: the line smears over the rows around it and its
            // peak drops; a neighbourhood box taken from filtered reads clips the line's history and dims it too.
            Scene ls{"taa line"};
            GameObject* line = ls.CreateGameObject("Line");
            auto* lmr = line->AddComponent<MeshRenderer>();
            lmr->mesh = Mesh::Cube(1.0f);
            lmr->unlit = true;
            lmr->color = Color::FromBytes(255, 255, 255);
            line->transform->localScale = Vec3{2.2f, 0.05f, 0.05f};
            line->transform->localRotation = Quat::Euler(0.0f, 0.0f, 4.0f);
            ls.renderSettings.skybox = false;
            ls.Start(); ls.Update(0.0f); ApplySceneLight(ls);
            const Mat4 lvp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            sc->RestartHistory();   // the jitter cycle from its start: the same numbers whatever was drawn before
            sc->Screen().antiAliasing = AntiAliasing::Off;
            const std::vector<std::uint8_t> lref = Downsample4(rhitest::Bytes(r->RenderScene(ls, lvp, eye, W * 4, W * 4, black), W * 4, W * 4), W);
            sc->Screen().antiAliasing = AntiAliasing::Temporal;
            std::vector<std::uint8_t> ltaa;
            for (int f = 0; f < 32; ++f) ltaa = rhitest::Bytes(r->RenderScene(ls, lvp, eye, W, W, black), W, W);
            {   // (This scene has no light, so its frame has no light clusters and the traced results go into the rays' own
                // buffer: it must hold them. It was sized only with clustered lighting off, so here it kept 4 records and
                // every pixel's results were written past its end.)
                const SceneRenderer::Stats& lst = sc->LastStats();
                std::printf("  the thin line's frame: traced %d, clustered %d, the traced results fit their buffer %d\n",
                            (int)lst.rayTraced, (int)lst.clustered, (int)lst.rtResultsFit);
                if (lst.rayTraced) CHECK(!lst.clustered && lst.rtResultsFit);
            }
            double peakT = 0, peakR = 0, shift = 0; int cols = 0;
            for (int x = 12; x < W - 12; ++x) {
                int pr = 0, pt = 0; double sr = 0, sry = 0, st = 0, sty = 0;
                for (int y = 0; y < W; ++y) {
                    const int vr = lref[((std::size_t)y * W + x) * 4], vt = ltaa[((std::size_t)y * W + x) * 4];
                    pr = std::max(pr, vr); pt = std::max(pt, vt);
                    sr += vr; sry += (double)vr * y; st += vt; sty += (double)vt * y;
                }
                if (sr < 20.0 || st < 20.0) continue;
                peakR += pr; peakT += pt; shift += std::fabs(sty / st - sry / sr); ++cols;
            }
            if (cols) { peakR /= cols; peakT /= cols; shift /= cols; }
            std::printf("  a thin line, settled: its brightest pixel a column %.1f with TAA, %.1f in the 16-sample reference;"
                        " its row %.3f pixels from the reference's (%d columns)\n", peakT, peakR, shift, cols);
            CHECK(cols > 30);
            // Here (OpenGL, llvmpipe): 201.2 against 201.5 and 0.05 of a pixel; the y jitter undone with the wrong sign
            // 178.9 (and 0.08); the neighbourhood read where the jitter is undone 169.4; before the jitter was undone 216.5.
            CHECK(peakT > peakR * 0.9f);
            CHECK(shift < 0.15);
        }
        sc->Screen() = keep;
    }

    TEST_STEP("render scale: at 50 % TAA brings the edges close to a full-size frame's; a moving box leaves no trail");
    {
        // A rotated white box and thin bars: the 16-sample reference at 64 x 64, TAA at full size, and TAA drawing a 32 x 32
        // frame upscaled to 64 x 64. Edge pixels (where the reference is between white and background) compared.
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const float black[4] = {0, 0, 0, 1};
        Scene s{"upscale"};
        GameObject* q = s.CreateGameObject("Box");
        auto* mr = q->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.0f);
        mr->unlit = true;
        mr->color = Color::FromBytes(240, 240, 240);
        q->transform->localRotation = Quat::Euler(0.0f, 0.0f, 23.0f);
        q->transform->localScale = Vec3{0.8f, 0.8f, 0.8f};
        // Thin bars beside it, about 1.3 output pixels wide and 4 apart (two drawn pixels apart at 50 %, the most a drawn
        // frame can show): one drawn frame catches them or not; the jittered history puts them back.
        for (int k = 0; k < 5; ++k) {
            GameObject* bar = s.CreateGameObject("Bar");
            auto* bm = bar->AddComponent<MeshRenderer>();
            bm->mesh = Mesh::Cube(1.0f);
            bm->unlit = true;
            bm->color = Color::FromBytes(240, 240, 240);
            bar->transform->localPosition = Vec3{0.7f + 0.18f * (float)k, 0.0f, 0.0f};
            bar->transform->localScale = Vec3{0.06f, 2.4f, 0.1f};
            bar->transform->localRotation = Quat::Euler(0.0f, 0.0f, 4.0f);
        }
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 0, 4};
        const int W = 64;
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0.4f, 0, 0}, Vec3{0, 1, 0});
        auto frame = [&](int size) { return rhitest::Bytes(r->RenderScene(s, vp, eye, size, size, black), size, size); };
        sc->Screen().antiAliasing = AntiAliasing::Off;
        const std::vector<std::uint8_t> big = frame(W * 4);
        const std::vector<std::uint8_t> ref = Downsample4(big, W);
        auto edgeError = [&](const std::vector<std::uint8_t>& px, int* count) {
            double e = 0; int n = 0;
            for (std::size_t i = 0; i < ref.size(); i += 4)
                if (ref[i] > 20 && ref[i] < 220) { e += std::abs((int)px[i] - (int)ref[i]); ++n; }
            if (count) *count = n;
            return n ? e / n : 0.0;
        };
        sc->Screen().antiAliasing = AntiAliasing::Temporal;
        std::vector<std::uint8_t> native, first, half, halfPlain;
        // The jitter cycle from its start (SceneRenderer::RestartHistory): the edge errors after 64 frames depend on where
        // in the cycle the last frame falls, so without it they moved with the frames earlier steps drew (24.6 against
        // 23.5 at 50 % once a step before this one drew 33 more frames).
        sc->RestartHistory();
        for (int f = 0; f < 64; ++f) native = frame(W);
        const SceneRenderer::Stats stNative = sc->LastStats();
        sc->Screen().antiAliasing = AntiAliasing::Off;   // (one frame without TAA: its history starts again)
        frame(W);
        sc->Screen().antiAliasing = AntiAliasing::Temporal;
        sc->Screen().upscale.renderScale = 0.5f;
        sc->Screen().upscale.sharpen = 0.0f;
        for (int f = 0; f < 64; ++f) { halfPlain = frame(W); if (f == 0) first = halfPlain; }
        sc->Screen().upscale.sharpen = UpscaleSettings().sharpen;
        for (int f = 0; f < 64; ++f) half = frame(W);
        const SceneRenderer::Stats stHalf = sc->LastStats();
        int edges = 0;
        const double eNative = edgeError(native, &edges), eFirst = edgeError(first, nullptr), eHalf = edgeError(half, nullptr),
                     ePlain = edgeError(halfPlain, nullptr);
        std::printf("  edge pixels against the 16-sample reference (%d): TAA at full size %.1f; at 50 %% (32 x 32 drawn): first frame"
                    " %.1f, after 64 frames %.1f without sharpening, %.1f with it; drawn %u x %u, upscaled %s, sharpened %s, scale %.2f\n",
                    edges, eNative, eFirst, ePlain, eHalf, stHalf.renderWidth, stHalf.renderHeight, stHalf.upscaled ? "yes" : "no",
                    stHalf.sharpened ? "yes" : "no", stHalf.renderScale);
        CHECK(stNative.renderScale == 1.0f && stNative.renderWidth == (std::uint32_t)W && !stNative.upscaled && !stNative.sharpened);
        CHECK(stHalf.taa && stHalf.upscaled && stHalf.sharpened && stHalf.renderWidth == (std::uint32_t)W / 2 && stHalf.renderHeight == (std::uint32_t)W / 2);
        CHECK(edges > 20);
        CHECK(ePlain < eFirst * 0.75);           // the history gathered the jittered samples: far closer than one upscaled frame
        CHECK(ePlain < eNative + 12.0);          // and close to TAA at full size
        CHECK(eHalf < eNative + 14.0);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_box_native.png", rhitest::FlipRows(native.data(), W, W), W, W);
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_box_half_first.png", rhitest::FlipRows(first.data(), W, W), W, W);
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_box_half.png", rhitest::FlipRows(half.data(), W, W), W, W);
        }
        // A box moving right by 1.5 output pixels a frame at 50 %: the background it left must be the background again.
        for (const auto& up : s.Objects()) if (up->name == "Bar") up->active = false;
        std::vector<std::uint8_t> moving, still;
        int ghosts = 0, worst = 0;
        for (int f = 0; f < 24; ++f) {
            q->transform->localPosition = Vec3{-1.2f + 0.06f * (float)f, 0, 0};
            moving = frame(W);
        }
        sc->Screen().antiAliasing = AntiAliasing::Off;
        still = frame(W);
        ghosts = TrailPixels(moving, still, W, &worst);
        std::printf("  moving box at 50 %%: %d background pixels brighter than 24 (brightest %d) behind it\n", ghosts, worst);
        CHECK(ghosts == 0);
        q->transform->localPosition = Vec3{0, 0, 0};
        // The player's "Render scale" (DisplaySettings): 50 % is followed on the next frame (TAA on from the switches), 100 %
        // again after it. On a renderer of its own, so the main one draws no extra frames (the traced steps below depend on
        // its frame count for their noise); the process-wide switches the settings also set are put back after it.
        {
            const bool keepCull = SceneRenderer::GpuShadowCulling();
            const bool keepGi = SceneRenderer::RayTracedGI(), keepRefl = SceneRenderer::RayTracedReflections();
            const float keepOcc = SceneRenderer::RayTracedOcclusion(), keepHist = SceneRenderer::RayTracedHistory();
            const int keepDecals = SceneRenderer::DecalBudget();
            SceneRenderer scaleR(*r->GetDevice());
            CHECK(scaleR.Init());
            std::vector<std::uint8_t> px((std::size_t)W * W * 4, 0);
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::RenderScale, 3));
            scaleR.Render(s, vp, eye, W, W, black, nullptr, px.data());
            const SceneRenderer::Stats stSwitch = scaleR.LastStats();
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::RenderScale, 0));
            scaleR.Render(s, vp, eye, W, W, black, nullptr, px.data());
            const SceneRenderer::Stats stFull = scaleR.LastStats();
            std::printf("  the Render scale switch: 50 %% drew %u x %u (upscaled %s), 100 %% drew %u x %u\n", stSwitch.renderWidth,
                        stSwitch.renderHeight, stSwitch.upscaled ? "yes" : "no", stFull.renderWidth, stFull.renderHeight);
            CHECK(stSwitch.taa && stSwitch.upscaled && stSwitch.renderWidth == (std::uint32_t)W / 2 && stSwitch.renderScale == 0.5f);
            CHECK(!stFull.upscaled && stFull.renderWidth == (std::uint32_t)W);
            DisplaySettings::ClearRendererChoices();
            sc->FollowSettingsNow();
            SceneRenderer::GpuShadowCulling() = keepCull;
            SceneRenderer::RayTracedGI() = keepGi; SceneRenderer::RayTracedReflections() = keepRefl;
            SceneRenderer::RayTracedOcclusion() = keepOcc; SceneRenderer::RayTracedHistory() = keepHist;
            SceneRenderer::DecalBudget() = keepDecals;
        }
        sc->Screen() = keep;
    }

    TEST_STEP("the defaults: TAA and SSR on, the picture close to the host's mode; OKAY_ANTIALIAS / OKAY_SSR go back");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const SceneRenderer::ScreenSettings defaults;   // what a new renderer starts with (the environment unset)
        CHECK(defaults.antiAliasing == AntiAliasing::Temporal && defaults.ssr.on);
        rhitest::BoxScene bb;
        sc->Screen() = defaults;
        // (Round 9: the defaults have the lens flare on, and the box scene's sun is in view; the host's mode here has it
        // off, so this comparison of TAA and SSR leaves it out: its own step measures it. With it the mean was 3.33.)
        CHECK(defaults.camera.lensFlare);
        sc->Screen().camera.lensFlare = false;
        // (Round 13: the bounced light on screen is on by default too and adds light the host's mode has not; its own
        // part measures it.)
        CHECK(defaults.screenGi.on);
        sc->Screen().screenGi.on = false;
        std::vector<std::uint8_t> d;
        for (int f = 0; f < 8; ++f) d = rhitest::Bytes(r->RenderScene(bb.s, bb.vp, bb.eye, bb.W, bb.H, clear), bb.W, bb.H);
        CHECK(sc->LastStats().taa && sc->LastStats().ssr && sc->LastStats().samples == 1);
        sc->Screen() = keep;
        const std::vector<std::uint8_t> h = rhitest::Bytes(r->RenderScene(bb.s, bb.vp, bb.eye, bb.W, bb.H, clear), bb.W, bb.H);
        CHECK(!sc->LastStats().taa && !sc->LastStats().ssr);
        int big = 0;
        const double mean = MeanAbs(d, h, &big);
        std::printf("  box scene, defaults (TAA, SSR) against the host's mode: mean %.2f, %d off by > 40\n", mean, big);
        CHECK(mean < 3.0);
        // The switches back: what the environment variables give a new renderer's settings.
        PutEnv("OKAY_ANTIALIAS", "msaa"); PutEnv("OKAY_SSR", "0");
        const SceneRenderer::ScreenSettings fromEnv;
        CHECK(fromEnv.antiAliasing == AntiAliasing::Msaa && !fromEnv.ssr.on);
        PutEnv("OKAY_ANTIALIAS", "host"); PutEnv("OKAY_SSR", "off");
        const SceneRenderer::ScreenSettings fromEnv2;
        CHECK(fromEnv2.antiAliasing == AntiAliasing::Host && !fromEnv2.ssr.on);
        PutEnv("OKAY_ANTIALIAS", "edge"); PutEnv("OKAY_SSR", "1");
        const SceneRenderer::ScreenSettings fromEnv3;
        CHECK(fromEnv3.antiAliasing == AntiAliasing::EdgeSmoothing && fromEnv3.ssr.on);
        PutEnv("OKAY_ANTIALIAS", nullptr); PutEnv("OKAY_SSR", nullptr);
        // The camera effects' and the render scale's variables: exact values win over the switches' choices.
        PutEnv("OKAY_RENDER_SCALE", "0.6"); PutEnv("OKAY_SHARPEN", "0.5"); PutEnv("OKAY_DYNAMIC_RESOLUTION", "12");
        PutEnv("OKAY_MOTION_BLUR", "0"); PutEnv("OKAY_BOKEH", "off");
        const SceneRenderer::ScreenSettings fromEnv4;
        CHECK(std::fabs(fromEnv4.upscale.renderScale - 0.6f) < 1e-6f && std::fabs(fromEnv4.upscale.sharpen - 0.5f) < 1e-6f);
        CHECK(fromEnv4.upscale.dynamic && std::fabs(fromEnv4.upscale.targetMs - 12.0f) < 1e-6f);
        CHECK(!fromEnv4.camera.motionBlur && !fromEnv4.camera.bokeh && fromEnv4.camera.physicalBloom && fromEnv4.camera.filmGrain);
        PutEnv("OKAY_DYNAMIC_RESOLUTION", "0"); PutEnv("OKAY_SHARPEN", "0");
        const SceneRenderer::ScreenSettings fromEnv5;
        CHECK(!fromEnv5.upscale.dynamic && fromEnv5.upscale.sharpen == 0.0f);
        PutEnv("OKAY_RENDER_SCALE", nullptr); PutEnv("OKAY_SHARPEN", nullptr); PutEnv("OKAY_DYNAMIC_RESOLUTION", nullptr);
        PutEnv("OKAY_MOTION_BLUR", nullptr); PutEnv("OKAY_BOKEH", nullptr);
        const SceneRenderer::ScreenSettings plainAgain;
        CHECK(plainAgain.upscale.renderScale == 1.0f && !plainAgain.upscale.dynamic && plainAgain.camera.motionBlur);
    }

    TEST_STEP("screen-space reflections: a mirror floor reflects a red cube in place of the sky; a rough floor keeps the sky");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        auto make = [&](Scene& s, float shininess) {
            GameObject* floor = s.CreateGameObject("Floor");
            auto* fr = floor->AddComponent<MeshRenderer>();
            fr->mesh = Mesh::Cube(1.0f);
            fr->color = Color::FromBytes(90, 90, 90);
            fr->reflectivity = 1.0f;   // lit: F0 1 (a mirror's reflectance), the environment's weight SSR shares
            fr->shininess = shininess;
            // The roughness these exponents meant when this test was written (the importer's linear rule: 128 a mirror,
            // 66 half, 4 fully rough), set as the material's own (lit's Walter mapping would make 128 and 66 alike).
            fr->roughness = pbr::RoughnessFromImportedShininess(shininess);
            floor->transform->localPosition = Vec3{0, -0.1f, 0};
            floor->transform->localScale = Vec3{20.0f, 0.2f, 20.0f};
            GameObject* cube = s.CreateGameObject("Red");
            auto* cr = cube->AddComponent<MeshRenderer>();
            cr->mesh = Mesh::Cube(1.0f);
            cr->color = Color::FromBytes(230, 30, 30);
            cr->unlit = true;
            cube->transform->localPosition = Vec3{0, 0.8f, 0};
            s.renderSettings.skybox = true;   // lit reflects the sky gradient
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
        };
        const Vec3 eye{0, 1.2f, 5.0f};
        const int SW = 96, SH = 72;
        const Mat4 vp = Mat4::Perspective(50.0f, (float)SW / (float)SH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.3f, 0}, Vec3{0, 1, 0});
        const float black[4] = {0, 0, 0, 1};
        // The floor point whose mirror image is the cube's centre seen from the eye: where the line from the eye to the
        // centre's reflection (0, -0.8, 0) crosses y = 0.
        const Vec3 m{0, -0.8f, 0};
        const float t = eye.y / (eye.y - m.y);
        const Vec3 hit = eye + (m - eye) * t;
        const Vec4 c = vp * Vec4{hit, 1.0f};
        const int px = (int)((c.x / c.w * 0.5f + 0.5f) * SW), py = (int)((0.5f - c.y / c.w * 0.5f) * SH);
        const std::size_t at = ((std::size_t)py * SW + (std::size_t)px) * 4;
        // The reflection's edge along the row through the hit point: on a rough floor the cube's mirror image is blurred
        // (more pixels in the soft edge between the floor and the reflected cube).
        int edgeWidth = 0;
        auto softEdge = [&](const std::vector<std::uint8_t>& p) {
            int peak = 0, lo = 1 << 20, n = 0;
            for (int x = 0; x < SW; ++x) { const std::size_t i = ((std::size_t)py * SW + (std::size_t)x) * 4; const int rr = (int)p[i] - ((int)p[i + 1] + (int)p[i + 2]) / 2; peak = std::max(peak, rr); lo = std::min(lo, rr); }
            for (int x = 0; x < SW; ++x) {
                const std::size_t i = ((std::size_t)py * SW + (std::size_t)x) * 4;
                const int rr = (int)p[i] - ((int)p[i + 1] + (int)p[i + 2]) / 2;
                n += rr > lo + (peak - lo) / 5 && rr < lo + (peak - lo) * 4 / 5;
            }
            return n;
        };
        std::vector<std::uint8_t> lastPx;
        auto redness2 = [&](float shininess, bool on, double* ms) {
            Scene s{"ssr"};
            make(s, shininess);
            sc->Screen().ssr.on = on;
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 4; ++f) lastPx = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, black), SW, SH);
            if (ms) *ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4.0;
            std::printf("    shininess %.0f, SSR %s: floor pixel (%d, %d) = %d %d %d\n", shininess, on ? "on" : "off", px, py, lastPx[at], lastPx[at + 1], lastPx[at + 2]);
            return (int)lastPx[at] - ((int)lastPx[at + 1] + (int)lastPx[at + 2]) / 2;
        };
        double msOff = 0, msOn = 0;
        const int off = redness2(128.0f, false, &msOff);
        const int mirror = redness2(128.0f, true, &msOn);
        const int edgeMirror = softEdge(lastPx);
        const int half = redness2(66.0f, true, nullptr);
        const int edgeHalf = softEdge(lastPx);
        const int rough = redness2(4.0f, true, nullptr);
        edgeWidth = edgeHalf;
        std::printf("  the reflection's soft edge along the row: %d pixels on the mirror, %d on the half-rough floor\n", edgeMirror, edgeWidth);
        std::printf("  redness: SSR off %d, mirror %d, half rough %d, rough %d; %.1f ms a frame without, %.1f with SSR\n", off, mirror,
                    half, rough, msOff, msOn);
        CHECK(sc->LastStats().ssr);
        CHECK(off < 0);                   // lit's sky reflection: a bluish floor
        CHECK(mirror > 120);              // the red cube in the mirror, in place of the sky
        CHECK(half > off + 60 && half <= mirror);  // a half-rough floor: the cube's reflection is there ...
        CHECK(edgeHalf > edgeMirror);              // ... and blurred
        CHECK(rough < half && rough > off);        // the roughest: faint and blurred, mostly lit's sky
        sc->Screen() = keep;
    }

    TEST_STEP("TAA on a skinned arm (GPU and CPU skinning): last frame's joints / positions give the arm its own motion, no ghost");
    for (int gpuPass = 1; gpuPass >= 0; --gpuPass) {
        const bool gpu = gpuPass == 1;
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const bool gpuWas = SkinnedMesh::GpuSkinning();
        SkinnedMesh::GpuSkinning() = gpu;   // off: the rig deforms on the CPU (as dual quaternion and big rigs do)
        Scene s{"arm"};
        GameObject* meshGo = s.CreateGameObject("Arm");
        auto* mr = meshGo->AddComponent<MeshRenderer>();
        mr->unlit = true;
        mr->color = Color::FromBytes(240, 240, 240);
        auto* sm = meshGo->AddComponent<SkinnedMesh>();
        // Two boxes, 0..1 and 1..2 along x, 0.3 thick: the first on joint 0 (still), the second on joint 1 (the elbow at x 1).
        const Mesh unit = Mesh::Cube(1.0f);
        for (int part = 0; part < 2; ++part) {
            const int base = (int)sm->bind.vertices.size();
            for (std::size_t v = 0; v < unit.vertices.size(); ++v) {
                const Vec3 u = unit.vertices[v];
                sm->bind.vertices.push_back(Vec3{u.x + 0.5f + (float)part, u.y * 0.3f, u.z * 0.3f});
                if (v < unit.normals.size()) sm->bind.normals.push_back(unit.normals[v]);
                if (v < unit.uvs.size()) sm->bind.uvs.push_back(unit.uvs[v]);
                sm->jointIdx.push_back({part, 0, 0, 0});
                sm->jointWt.push_back({1.0f, 0.0f, 0.0f, 0.0f});
            }
            for (int t : unit.triangles) sm->bind.triangles.push_back(base + t);
        }
        GameObject* j0 = s.CreateGameObject("Shoulder");
        GameObject* j1 = s.CreateGameObject("Elbow");
        j1->transform->localPosition = Vec3{1.0f, 0, 0};
        sm->joints = {j0->transform, j1->transform};
        sm->inverseBind = {Mat4::Identity(), Mat4::Translate(Vec3{-1.0f, 0, 0})};
        mr->mesh = sm->bind;
        GameObject* wall = s.CreateGameObject("Wall");
        auto* wr = wall->AddComponent<MeshRenderer>();
        wr->mesh = Mesh::Cube(1.0f); wr->unlit = true; wr->color = Color::FromBytes(10, 10, 10);
        wall->transform->localPosition = Vec3{0, 0, -3.0f};
        wall->transform->localScale = Vec3{40.0f, 40.0f, 1.0f};
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        CHECK(sm->UsesGpuSkinning() == gpu);
        const int SW2 = 96, SH2 = 72;
        const Vec3 eye{1.0f, 0.5f, 4.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)SW2 / (float)SH2, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{1.0f, 0.5f, 0}, Vec3{0, 1, 0});
        const float blackBg[4] = {0, 0, 0, 1};
        auto pose = [&](int f) { j1->transform->localRotation = Quat::Euler(0.0f, 0.0f, 5.0f * (float)f); s.Update(0.0f); };
        auto ghosts = [&](int* worst) {
            sc->Screen().antiAliasing = AntiAliasing::Temporal;
            std::vector<std::uint8_t> taa;
            for (int f = 0; f < 14; ++f) {
                pose(f);
                taa = rhitest::Bytes(r->RenderScene(s, vp, eye, SW2, SH2, blackBg), SW2, SH2);
            }
            sc->Screen().antiAliasing = AntiAliasing::Off;
            const std::vector<std::uint8_t> ref = rhitest::Bytes(r->RenderScene(s, vp, eye, SW2, SH2, blackBg), SW2, SH2);
            // The arm itself: how far the TAA frame is from the frame without anti-aliasing where the arm is (a wrong motion
            // would blend in history from beside it).
            double armErr = 0; int armN = 0;
            for (std::size_t i = 0; i < ref.size(); i += 4) if (ref[i] > 200) { armErr += std::abs((int)taa[i] - (int)ref[i]); ++armN; }
            std::printf("  %s skinning, on the arm (%d pixels): mean difference from the frame without AA %.2f\n", gpu ? "GPU" : "CPU", armN, armN ? armErr / armN : 0.0);
            // Judged against a 16-sample reference (4 x 4 the size, averaged), not against that aliased frame: TAA's frame
            // reads the drawn frame with its jitter undone (a still edge stands still), which is softer than the aliased
            // frame but no further from the true picture. A wrong motion would blend in history from beside the arm.
            const std::vector<std::uint8_t> big = rhitest::Bytes(r->RenderScene(s, vp, eye, SW2 * 4, SH2 * 4, blackBg), SW2 * 4, SH2 * 4);
            const std::vector<std::uint8_t> ref16 = Downsample4Rect(big, SW2, SH2);
            double eT = 0, eN = 0; int n16 = 0;
            for (std::size_t i = 0; i < ref.size(); i += 4)
                if (ref16[i] > 20) { eT += std::abs((int)taa[i] - (int)ref16[i]); eN += std::abs((int)ref[i] - (int)ref16[i]); ++n16; }
            if (n16) { eT /= n16; eN /= n16; }
            std::printf("  ... against the 16-sample reference (%d pixels): TAA %.2f, without AA %.2f\n", n16, eT, eN);
            CHECK(armN > 50 && n16 > 50 && eT < eN * 0.7);   // 8.6 against 15.9 here (7.8 before the jitter was undone)
            int n = 0; *worst = 0;
            for (int y = 2; y < SH2 - 2; ++y)
                for (int x = 2; x < SW2 - 2; ++x) {
                    bool nearArm = false;   // pixels within 2 of the arm in the reference are its edge, not a ghost
                    for (int dy = -2; dy <= 2 && !nearArm; ++dy)
                        for (int dx = -2; dx <= 2 && !nearArm; ++dx) nearArm = ref[((std::size_t)(y + dy) * SW2 + (std::size_t)(x + dx)) * 4] > 40;
                    if (nearArm) continue;
                    const int v = taa[((std::size_t)y * SW2 + (std::size_t)x) * 4];
                    *worst = std::max(*worst, v);
                    n += v > 40;
                }
            return n;
        };
        int worst = 0;
        const int g = ghosts(&worst);
        std::printf("  a skinned arm swinging 5 degrees a frame under TAA: %d background pixels brighter than 40 away from it (brightest %d)\n", g, worst);
        CHECK(sc->LastStats().samples == 1);
        CHECK(g <= SW2 * SH2 / 400);
        SkinnedMesh::GpuSkinning() = gpuWas;
        sc->Screen() = keep;
    }

    TEST_STEP("ambient occlusion by horizons: a corner darker than open floor, a still frame settles, no halo behind a moving box");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const float sky[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        const int AW = 96, AH = 72;
        Scene s{"ao"};
        AddLightFloor(s, 20.0f);
        GameObject* wall = s.CreateGameObject("Wall");
        auto* wr = wall->AddComponent<MeshRenderer>();
        wr->mesh = Mesh::Cube(1.0f); wr->color = Color::FromBytes(220, 220, 220);
        wall->transform->localPosition = Vec3{0, 2.0f, -2.0f};
        wall->transform->localScale = Vec3{20.0f, 4.0f, 0.2f};
        GameObject* box = s.CreateGameObject("Box");
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f); br->color = Color::FromBytes(200, 80, 60);
        box->transform->localPosition = Vec3{-2.5f, 0.5f, 0.5f};
        // The ambient light alone first: lit applies the horizon AO to the ambient light only (not to the lights), so the
        // corner test needs a scene lit by its ambient.
        GameObject* lamp = s.CreateGameObject("Sun");
        auto* lampL = lamp->AddComponent<Light>();
        lampL->intensity = 0.0f;
        lampL->ambient = 0.6f;
        lamp->transform->localRotation = Quat::Euler(60.0f, 20.0f, 0);
        s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
        s.renderSettings.skybox = false;
        s.renderSettings.post.ssao = true;
        s.renderSettings.post.ssaoRadius = 0.6f;
        s.renderSettings.post.ssaoIntensity = 1.0f;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 2.2f, 4.0f};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)AW / (float)AH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.3f, -1.0f}, Vec3{0, 1, 0});
        auto pix = [&](Vec3 p) { return PixelOf(vp, p, AW, AH); };
        auto frames = [&](int n) { std::vector<std::uint8_t> px; for (int f = 0; f < n; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, AW, AH, sky), AW, AH); return px; };
        s.renderSettings.post.ssao = false;
        const std::vector<std::uint8_t> noAo = frames(1);
        s.renderSettings.post.ssao = true;
        sc->Screen().aoHorizon = true;
        std::vector<std::uint8_t> a15 = frames(15), a16 = frames(1);
        CHECK(sc->LastStats().aoHorizon);
        const std::size_t corner = pix(Vec3{1.0f, 0.02f, -1.85f}), open = pix(Vec3{1.5f, 0.02f, 1.6f}), wallLow = pix(Vec3{1.0f, 0.15f, -1.9f});
        auto ratio = [&](const std::vector<std::uint8_t>& a, std::size_t at) { return Luma(a, at) / std::max(Luma(noAo, at), 1.0f); };
        const float rc = ratio(a16, corner), ro = ratio(a16, open), rw = ratio(a16, wallLow);
        int bigS = 0;
        const double settle = MeanAbs(a15, a16, &bigS);
        std::printf("  horizon AO: corner %.2f, wall foot %.2f, open floor %.2f of the frame without AO; frame 15 vs 16: mean %.2f (%d off by > 40)\n",
                    rc, rw, ro, settle, bigS);
        if (shots) {   // the occlusion as a picture: the frame with AO over the frame without
            std::vector<std::uint8_t> q(a16.size(), 255);
            for (std::size_t i = 0; i < q.size(); i += 4) {
                const float v = std::min(255.0f, 255.0f * Luma(a16, i) / std::max(Luma(noAo, i), 1.0f));
                q[i] = q[i + 1] = q[i + 2] = (std::uint8_t)v;
            }
            rhitest::SaveUpright(std::string(shots) + "/okr_gtao_ratio.png", rhitest::FlipRows(q.data(), AW, AH), AW, AH);
            rhitest::SaveUpright(std::string(shots) + "/okr_gtao.png", rhitest::FlipRows(a16.data(), AW, AH), AW, AH);
        }
        CHECK(ro > 0.93f);              // open floor: almost nothing occluded
        CHECK(rc < ro - 0.1f);          // the corner where floor meets wall: darker
        CHECK(settle < 0.6 && bigS == 0);   // a still frame has settled
        CHECK(sc->LastStats().aoInLit);    // lit applied it (last frame's, where each point was), not a multiply on the frame
        // The sun alone (almost no ambient): the same corner is as bright with AO as without, since AO only darkens the
        // ambient light now.
        lampL->intensity = 1.0f;
        lampL->ambient = 0.001f;
        ApplySceneLight(s);
        s.renderSettings.post.ssao = false;
        const std::vector<std::uint8_t> sunNoAo = frames(16);   // settled: the anti-aliasing history holds the last light too
        s.renderSettings.post.ssao = true;
        const std::vector<std::uint8_t> sunAo = frames(16);
        // The pixels the AO darkened under the ambient light (to 0.93 or less) that the sun lights: as bright with AO.
        double sumAo = 0.0, sumNo = 0.0;
        int occluded = 0;
        for (std::size_t i = 0; i + 3 < sunAo.size(); i += 4) {
            if (Luma(a16, i) / std::max(Luma(noAo, i), 1.0f) > 0.93f || Luma(sunNoAo, i) < 15.0f) continue;
            sumAo += Luma(sunAo, i); sumNo += Luma(sunNoAo, i); ++occluded;
        }
        const double rSun = sumAo / std::max(sumNo, 1.0);
        std::printf("  sun only: %d sunlit pixels the AO darkens under ambient light are %.3f of their light without AO (in lit: %d)\n",
                    occluded, rSun, (int)sc->LastStats().aoInLit);
        CHECK(sc->LastStats().aoInLit && occluded >= 5 && rSun > 0.97);
        lampL->intensity = 0.0f;
        lampL->ambient = 0.6f;
        ApplySceneLight(s);
        // The old SSAO (OKAY_AO=legacy) still runs where asked.
        sc->Screen().aoHorizon = false;
        frames(1);
        CHECK(!sc->LastStats().aoHorizon);
        sc->Screen().aoHorizon = true;
        // The box slides along the floor; then the frame against a settled frame of the box where it stopped: the floor
        // it left must not stay darkened (history from the box's place is dropped by its distance).
        for (int f = 0; f < 16; ++f) { box->transform->localPosition = Vec3{-2.5f + 0.12f * (float)f, 0.5f, 0.5f}; frames(1); }
        const std::vector<std::uint8_t> moving = frames(1);
        // A settled frame at the end position: a new camera slot is not possible here, so the same scene drawn 24 more frames still.
        const std::vector<std::uint8_t> settled = frames(24);
        int halo = 0;
        for (std::size_t i = 0; i < moving.size(); i += 4) {
            const float m = Luma(moving, i), st = Luma(settled, i);
            halo += (st - m) > 25.0f;
        }
        std::printf("  a moving box: %d pixels darker by more than 25 than the settled frame (of %d)\n", halo, AW * AH);
        CHECK(halo <= AW * AH / 200);
        sc->Screen() = keep;
    }

    TEST_STEP("volumetric fog: the froxel grid matches the analytic fog without lights; the sun's shadow makes shafts");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const ComputeCaps cc = r->GetDevice()->GetComputeCaps();
        std::printf("  compute: %s\n", cc.compute ? "yes" : "no (the analytic fog stays)");
        const float sky[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        const int FW = 96, FH = 64;
        // 1. Boxes at 4 .. 40 units in exponential fog, the fog's light scattering off: the same picture as lit's analytic
        //    fog (the grid's slices are the difference).
        {
            Scene s{"fog"};
            for (int i = 0; i < 6; ++i) {
                GameObject* b = s.CreateGameObject("Box");
                auto* mr = b->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(1.0f);   // lit: lit's analytic fog is only on lit surfaces
                mr->color = Color::FromBytes(230, 120, 40);
                const float z = -4.0f - 7.2f * (float)i;
                b->transform->localPosition = Vec3{-3.0f + 1.2f * (float)i, 0, z};
                b->transform->localScale = Vec3{1.0f + 0.4f * (float)i, 1.0f + 0.4f * (float)i, 1.0f};
            }
            GameObject* wall = s.CreateGameObject("Wall");
            auto* wr = wall->AddComponent<MeshRenderer>();
            wr->mesh = Mesh::Cube(1.0f); wr->color = Color::FromBytes(40, 60, 90);
            wall->transform->localPosition = Vec3{0, 0, -48.0f};
            wall->transform->localScale = Vec3{200.0f, 200.0f, 1.0f};
            s.renderSettings.fog = true;
            s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
            s.renderSettings.fogDensity = 0.05f;
            s.renderSettings.fogColor = Color::FromBytes(180, 190, 205);
            s.renderSettings.skybox = false;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0, 0, 3};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)FW / (float)FH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
            sc->Screen().fog.on = false;
            const std::vector<std::uint8_t> analytic = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
            CHECK(!sc->LastStats().volumetricFog);
            sc->Screen().fog.on = true;
            sc->Screen().fog.lightStrength = 0.0f;
            const std::vector<std::uint8_t> vol = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
            if (cc.compute) {
                CHECK(sc->LastStats().volumetricFog);
                int big = 0;
                const double mean = MeanAbs(vol, analytic, &big);
                std::printf("  froxel fog (no light scattering) against the analytic fog: mean %.2f, %d of %d off by > 40\n", mean, big, FW * FH);
                CHECK(mean < 4.0 && big < FW * FH / 50);
                if (!(mean < 4.0)) {
                    // Diagnostics for a backend where it fails: the froxel atlas the apply pass read (L rgb, T alpha per cell,
                    // the slices side by side) at the middle column and row of a few slices, and frame pixels. A zero atlas
                    // means the compute or atlas passes failed; a right atlas and a wrong frame, the apply pass.
                    VolumetricFog& vf = sc->VolumetricFogPasses();
                    std::vector<std::uint8_t> atlas;
                    const int aw = vf.AtlasWidth(), ah = vf.AtlasHeight();
                    if (vf.DebugReadAtlas(atlas) && aw > 0) {
                        const VolumetricFogSettings& fs = sc->Screen().fog;
                        const int tiles = std::max(1, aw / std::max(fs.columns, 1));
                        for (int sl : {0, 6, 12, 24, std::min(47, fs.slices - 1)}) {
                            const int tx = sl % tiles, ty = sl / tiles;
                            const int x = tx * fs.columns + fs.columns / 2, y = ty * fs.rows + fs.rows / 2;
                            for (int yy : {y, ah - 1 - y}) {   // the atlas row from the bottom, and from the top
                                if (yy < 0 || yy >= ah || x >= aw) continue;
                                const std::uint8_t* t = &atlas[((std::size_t)yy * (std::size_t)aw + (std::size_t)x) * 4];
                                std::printf("    atlas %d x %d, slice %d (texel %d, %d): L %d %d %d, T %d\n", aw, ah, sl, x, yy, t[0], t[1], t[2], t[3]);
                            }
                        }
                    } else std::printf("    the atlas could not be read back\n");
                    for (int k = 0; k < 3; ++k) {
                        const std::size_t at = ((std::size_t)(FH / 2) * FW + (std::size_t)(FW / 4 + k * FW / 4)) * 4;
                        std::printf("    frame pixel %d: froxel %d %d %d %d, analytic %d %d %d %d\n", k, vol[at], vol[at + 1], vol[at + 2], vol[at + 3],
                                    analytic[at], analytic[at + 1], analytic[at + 2], analytic[at + 3]);
                    }
                }
                if (shots) {
                    rhitest::SaveUpright(std::string(shots) + "/okr_volfog_analytic.png", rhitest::FlipRows(analytic.data(), FW, FH), FW, FH);
                    rhitest::SaveUpright(std::string(shots) + "/okr_volfog_froxel.png", rhitest::FlipRows(vol.data(), FW, FH), FW, FH);
                }
            }
            sc->Screen() = keep;
        }
        // 2. Light shafts: the sun straight down, a roof over the left half; the fog under the roof is in the roof's
        //    shadow, so it scatters no sunlight: darker on the left than on the right, which the analytic fog cannot show.
        if (cc.compute) {
            Scene s{"shafts"};
            GameObject* roof = s.CreateGameObject("Roof");
            auto* rr = roof->AddComponent<MeshRenderer>();
            rr->mesh = Mesh::Cube(1.0f); rr->unlit = true; rr->color = Color::FromBytes(20, 20, 20);
            roof->transform->localPosition = Vec3{-15.0f, 8.0f, -10.0f};
            roof->transform->localScale = Vec3{30.0f, 0.5f, 40.0f};
            GameObject* wall = s.CreateGameObject("Wall");
            auto* wr = wall->AddComponent<MeshRenderer>();
            wr->mesh = Mesh::Cube(1.0f); wr->unlit = true; wr->color = Color::FromBytes(10, 10, 10);
            wall->transform->localPosition = Vec3{0, 0, -30.0f};
            wall->transform->localScale = Vec3{200.0f, 200.0f, 1.0f};
            GameObject* sunGo = s.CreateGameObject("Sun");
            Light* sl = sunGo->AddComponent<Light>();
            sl->type = Light::Type::Directional; sl->intensity = 1.5f;
            sunGo->transform->localRotation = Quat::Euler(89.0f, 0.0f, 0.0f);
            s.renderSettings.fog = true;
            s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
            s.renderSettings.fogDensity = 0.04f;
            s.renderSettings.fogColor = Color::FromBytes(60, 60, 70);
            s.renderSettings.skybox = false;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            const Vec3 eye{0, 2, 6};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)FW / (float)FH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 2, -10}, Vec3{0, 1, 0});
            auto lumaAt = [&](const std::vector<std::uint8_t>& px, int x, int y) { return Luma(px, ((std::size_t)y * FW + (std::size_t)x) * 4); };
            sc->Screen().fog.on = true;
            double msVol = 0, msAna = 0;
            std::vector<std::uint8_t> vol, ana;
            auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 4; ++f) vol = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
            msVol = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4.0;
            CHECK(sc->LastStats().volumetricFog);
            // A still frame keeps last frame's cells (no froxel passes: "Frame cost of a built map", round 2); they are the
            // cells the passes make again for the same view: the atlas the same byte for byte.
            {
                std::vector<std::uint8_t> keptAtlas, madeAtlas;
                const bool kept = sc->LastStats().volumetricFogKept;
                const bool readKept = sc->VolumetricFogPasses().DebugReadAtlas(keptAtlas);
                const Vec3 eye2{0.5f, 2, 6};
                const Mat4 vp2 = Mat4::Perspective(50.0f, (float)FW / (float)FH, 0.1f, 200.0f) * Mat4::LookAt(eye2, Vec3{0, 2, -10}, Vec3{0, 1, 0});
                r->RenderScene(s, vp2, eye2, FW, FH, sky);
                const bool movedKept = sc->LastStats().volumetricFogKept;
                r->RenderScene(s, vp, eye, FW, FH, sky);   // back: made again (the last frame's cells were for eye2)
                const bool backKept = sc->LastStats().volumetricFogKept;
                const bool readMade = sc->VolumetricFogPasses().DebugReadAtlas(madeAtlas);
                std::printf("  still frame kept the fog's cells: %s (moved: %s, back: %s); atlas read %s / %s, %s\n", kept ? "yes" : "no",
                            movedKept ? "yes" : "no", backKept ? "yes" : "no", readKept ? "yes" : "no", readMade ? "yes" : "no",
                            keptAtlas == madeAtlas ? "the same" : "DIFFERENT");
                CHECK(kept && !movedKept && !backKept);
                CHECK(readKept && readMade && !keptAtlas.empty() && keptAtlas == madeAtlas);
                for (int f = 0; f < 2; ++f) vol = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);   // settled again
            }
            sc->Screen().fog.on = false;
            t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 4; ++f) ana = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
            msAna = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4.0;
            const int yMid = FH / 2 + 4;   // a little below the middle: under the roof's height on the left
            const float vl = lumaAt(vol, FW / 5, yMid), vr = lumaAt(vol, FW * 4 / 5, yMid);
            const float al = lumaAt(ana, FW / 5, yMid), ar = lumaAt(ana, FW * 4 / 5, yMid);
            std::printf("  shafts: froxel fog luma left (under the roof) %.1f, right (sunlit) %.1f; analytic %.1f / %.1f;"
                        " %.1f ms a frame with the froxel fog, %.1f with the analytic\n", vl, vr, al, ar, msVol, msAna);
            CHECK(vr > vl + 15.0f);              // the sunlit fog scatters the sun, the shadowed fog does not
            CHECK(std::fabs(ar - al) < 3.0f);    // the analytic fog is the same everywhere
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_volfog_shafts.png", rhitest::FlipRows(vol.data(), FW, FH), FW, FH);
            ShadowsEnabled() = wasOn;
            sc->Screen() = keep;
        }
        // 3b. A spot light's shadow in the fog: a plate under the lamp covers the left half of its cone; with the lamp
        //     casting shadows the fog below the plate on the left gets none of its light, on the right it glows.
        if (cc.compute) {
            auto cone = [&](bool shadows, std::vector<std::uint8_t>& out) {
                Scene s{"spot fog"};
                AddFogBackWall(s);
                GameObject* plate = s.CreateGameObject("Plate");
                auto* pr = plate->AddComponent<MeshRenderer>();
                pr->mesh = Mesh::Cube(1.0f); pr->unlit = true; pr->color = Color::FromBytes(5, 5, 5);
                plate->transform->localPosition = Vec3{-2.0f, 2.5f, -6.0f};
                plate->transform->localScale = Vec3{4.0f, 0.1f, 4.0f};
                GameObject* dim = s.CreateGameObject("Dim sun");
                Light* dl = dim->AddComponent<Light>();
                dl->type = Light::Type::Directional; dl->intensity = 0.0f; dl->castShadows = false;
                GameObject* lg = s.CreateGameObject("Lamp");
                Light* sl = lg->AddComponent<Light>();
                sl->type = Light::Type::Spot; sl->spotAngle = 90.0f; sl->range = 9.0f; sl->intensity = 4.0f;
                sl->castShadows = shadows;
                lg->transform->localPosition = Vec3{0, 4.0f, -6.0f};
                lg->transform->LookAt(Vec3{0, -2.0f, -6.0f}, Vec3{0, 0, 1});
                s.renderSettings.fog = true;
                s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                s.renderSettings.fogDensity = 0.08f;
                s.renderSettings.fogColor = Color::FromBytes(5, 5, 8);
                s.renderSettings.skybox = false;
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 eye{0, 1.0f, 4.0f};
                const Mat4 vp = Mat4::Perspective(50.0f, (float)FW / (float)FH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 1.0f, -10}, Vec3{0, 1, 0});
                sc->Screen().fog.on = true;
                out = rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
                // The fog just below the plate's height, left (x -1.5) and right (x 1.5) of the lamp, 6 m in.
                auto at = [&](Vec3 pnt) { return PixelOf(vp, pnt, FW, FH); };
                return std::make_pair(Luma(out, at(Vec3{-1.5f, 1.2f, -6.0f})), Luma(out, at(Vec3{1.5f, 1.2f, -6.0f})));
            };
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            std::vector<std::uint8_t> a, b;
            const auto withShadow = cone(true, a), without = cone(false, b);
            ShadowsEnabled() = wasOn;
            std::printf("  a spot light's shadow in the fog: below the plate %.1f, beside it %.1f (shadows on); %.1f / %.1f (off)\n",
                        withShadow.first, withShadow.second, without.first, without.second);
            CHECK(withShadow.second > withShadow.first + 10.0f);              // the plate's shadow in the fog
            CHECK(std::fabs(without.second - without.first) < 6.0f);          // no shadow: the same on both sides
            CHECK(withShadow.second > without.second * 0.7f);                 // the lit side unchanged by the shadow
            sc->Screen() = keep;
        }
        // 3. A point light in the fog: the fog around it glows.
        if (cc.compute) {
            auto frameWith = [&](bool light) {
                Scene s{"glow"};
                AddFogBackWall(s);
                GameObject* sunGo = s.CreateGameObject("Dim sun");   // a light so the default sun does not light the fog
                Light* dl = sunGo->AddComponent<Light>();
                dl->type = Light::Type::Directional; dl->intensity = 0.0f;
                if (light) {
                    GameObject* lg = s.CreateGameObject("Lamp");
                    Light* pl = lg->AddComponent<Light>();
                    pl->type = Light::Type::Point; pl->range = 6.0f; pl->intensity = 3.0f;
                    pl->color = Color::FromBytes(255, 160, 60);
                    lg->transform->localPosition = Vec3{0, 0, -6.0f};
                }
                s.renderSettings.fog = true;
                s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                s.renderSettings.fogDensity = 0.08f;
                s.renderSettings.fogColor = Color::FromBytes(15, 15, 20);
                s.renderSettings.skybox = false;
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 eye{0, 0, 4};
                const Mat4 vp = Mat4::Perspective(50.0f, (float)FW / (float)FH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
                sc->Screen().fog.on = true;
                return rhitest::Bytes(r->RenderScene(s, vp, eye, FW, FH, sky), FW, FH);
            };
            const std::vector<std::uint8_t> dark = frameWith(false), glow = frameWith(true);
            const std::size_t centre = ((std::size_t)(FH / 2) * FW + (std::size_t)(FW / 2)) * 4, corner = ((std::size_t)4 * FW + 4) * 4;
            std::printf("  a point light in the fog: centre %d %d %d with it, %d %d %d without; a far corner %d with, %d without\n",
                        glow[centre], glow[centre + 1], glow[centre + 2], dark[centre], dark[centre + 1], dark[centre + 2], glow[corner], dark[corner]);
            CHECK(glow[centre] > dark[centre] + 30 && glow[centre] > glow[centre + 2]);   // a warm glow where the lamp is
            CHECK(std::abs((int)glow[corner] - (int)dark[corner]) < 25);                  // fading out of its range
            sc->Screen() = keep;
        }
    }

    if (oldGl && glWin->MakeCurrent()) { oldGl->Destroy(); platform::Default()->ReleaseCurrent(); }
    oldGl.reset();
    glWin.reset();

    TEST_STEP("the physical sky: its tables against the hand-worked integrals, a redder sunset, cloud cover and cloud shadows");
    {
        SceneRenderer* sc = r->Scene3D();
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        sc->Screen().sky = SkySettings();
        sc->Screen().sky.clockSeconds = 0.0;   // a pinned clock: no drift, the same clouds on every run
        SkyPassEnabled() = true;   // an earlier step may have turned the sky pass off (the host's "no sky")
        sc->Screen().sky.atmosphere = true;
        sc->Screen().sky.clouds = true;
        const bool bottomUp = r->GetDevice()->GetCaps().originBottomLeft;
        // A scene: a wide floor, a box, the sun at `elevation` degrees towards +x (yaw 0), the Procedural sky.
        auto skyScene = [](Scene& sc2, float elevation, float cover, bool floorOn) {
            if (floorOn) {
                GameObject* floor = sc2.CreateGameObject("Floor");
                auto* fr = floor->AddComponent<MeshRenderer>();
                fr->mesh = Mesh::Cube(1.0f);
                fr->color = Color::FromBytes(170, 170, 160);
                floor->transform->localPosition = Vec3{0, -0.1f, 0};
                floor->transform->localScale = Vec3{400, 0.2f, 400};
                GameObject* box = sc2.CreateGameObject("Box");
                auto* bm = box->AddComponent<MeshRenderer>();
                bm->mesh = Mesh::Cube(1.0f);
                bm->color = Color::FromBytes(200, 90, 50);
                box->transform->localPosition = Vec3{6.0f, 1.0f, -3.0f};
                box->transform->localScale = Vec3{2, 2, 2};
            }
            GameObject* sun = sc2.CreateGameObject("Sun");
            sun->AddComponent<Light>();
            sun->transform->localRotation = Quat::Euler(elevation, 90.0f, 0);
            auto& rs = sc2.renderSettings;
            rs.skybox = true;
            rs.skyMode = Scene::RenderSettings::SkyProcedural;
            rs.cloudCover = cover;
            rs.cloudDensity = 0.8f;
            rs.cloudSpeed = 0.0f;
            sc2.Start(); sc2.Update(0.0f); ApplySceneLight(sc2);
        };
        const float black[4] = {0, 0, 0, 1};
        // 1. The tables: the transmittance texel of the zenith from the ground against its closed form, and a texel in the
        //    middle against the CPU's numeric integral of the same (r, mu).
        {
            Scene s{"atmosphere"};
            skyScene(s, 40.0f, 0.0f, false);
            const int W = 64, H = 48;
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{1, 2.2f, 0}, Vec3{0, 1, 0});
            rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
            CHECK(sc->LastStats().atmosphere);
            SkyPhysical* ph = sc->SkyPasses().Parts();
            std::vector<std::uint8_t> t;
            int tw = 0, th = 0;
            CHECK(ph && ph->luts.DebugRead(0, t, tw, th));
            if (ph && !t.empty()) {
                const AtmosphereModel& m = sc->Screen().sky.model;
                auto texel = [&](int i, int j) {   // the texel whose parameters are (i / (w - 1), j / (h - 1))
                    const int row = bottomUp ? th - 1 - j : j;
                    const std::uint8_t* p = &t[((std::size_t)row * tw + i) * 4];
                    return Vec3{p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
                };
                const float top = m.topRadius - m.groundRadius;
                const Vec3 od = m.rayleighScattering * (m.rayleighHeight * (1.0f - std::exp(-top / m.rayleighHeight))) +
                                Vec3{1, 1, 1} * ((m.mieScattering + m.mieAbsorption) * m.mieHeight) + m.ozoneAbsorption * m.ozoneHalfWidth;
                const Vec3 hand{std::exp(-od.x), std::exp(-od.y), std::exp(-od.z)};
                const Vec3 gpu = texel(0, 0);
                std::printf("  transmittance table, zenith from the ground: %.3f %.3f %.3f (hand-worked %.3f %.3f %.3f)\n", gpu.x,
                            gpu.y, gpu.z, hand.x, hand.y, hand.z);
                CHECK(std::fabs(gpu.x - hand.x) < 0.012f && std::fabs(gpu.y - hand.y) < 0.012f && std::fabs(gpu.z - hand.z) < 0.012f);
                float worst = 0.0f;
                for (int j : {0, 10, 31, 63})
                    for (int i : {16, 128, 200, 250}) {
                        float rr = 0, mu = 0;
                        atmosphere::TransmittanceRMu(m, (float)i / (tw - 1), (float)j / (th - 1), rr, mu);
                        const Vec3 cpu = atmosphere::Transmittance(m, rr, mu, 512), g = texel(i, j);
                        worst = std::max(worst, std::max(std::fabs(cpu.x - g.x), std::max(std::fabs(cpu.y - g.y), std::fabs(cpu.z - g.z))));
                    }
                std::printf("  transmittance table against the CPU's integral: largest difference %.4f\n", worst);
                CHECK(worst < 0.03f);
            }
            std::vector<std::uint8_t> ms;
            int mw = 0, mh = 0;
            CHECK(ph && ph->luts.DebugRead(1, ms, mw, mh));
            if (!ms.empty()) {   // more light scattered again with the sun higher (blue, at the ground)
                const int row = bottomUp ? mh - 1 : 0;
                const int lowSun = ms[((std::size_t)row * mw + mw / 2) * 4 + 2], highSun = ms[((std::size_t)row * mw + mw - 1) * 4 + 2];
                std::printf("  multiple scattering at the ground, blue: sun on the horizon %d, overhead %d (of 255)\n", lowSun, highSun);
                CHECK(highSun > lowSun);
            }
        }
        // 2. Sunset: looking level, 30 degrees beside the sun; the band just above the horizon is redder than the sky high up,
        //    and redder than the same band at noon.
        auto redness = [](const std::vector<std::uint8_t>& px, int W, int row) {
            double rs2 = 0, bs = 0;
            for (int x = 0; x < W; ++x) { rs2 += px[((std::size_t)row * W + x) * 4]; bs += px[((std::size_t)row * W + x) * 4 + 2]; }
            return (float)(rs2 / std::max(bs, 1.0));
        };
        {
            const int W = 96, H = 64;
            const Vec3 eye{0, 2, 0};
            float red[2][2] = {};
            for (int k = 0; k < 2; ++k) {
                Scene s{"sunset"};
                skyScene(s, k == 0 ? 3.0f : 60.0f, 0.0f, false);
                const Vec3 toSun = SunDirection();
                std::printf("  sun towards %.2f %.2f %.2f\n", toSun.x, toSun.y, toSun.z);
                const float az = std::atan2(toSun.z, toSun.x) + 0.5236f;   // 30 degrees beside the sun
                const Vec3 look{std::cos(az), 0.0f, std::sin(az)};
                const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, eye + look, Vec3{0, 1, 0});
                const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().atmosphere);
                red[k][0] = redness(px, W, H / 2 - 3);   // about 3 degrees up
                red[k][1] = redness(px, W, 2);            // about 29 degrees up
            }
            std::printf("  red / blue: sunset horizon %.2f, sunset high %.2f, noon horizon %.2f, noon high %.2f\n", red[0][0], red[0][1],
                        red[1][0], red[1][1]);
            CHECK(red[0][0] > red[0][1] * 1.2f);
            CHECK(red[0][0] > red[1][0] * 1.5f);
            CHECK(red[1][1] < 1.0f);   // noon: blue overhead
        }
        // 3. Cloud cover: with the sun overhead and one weather map tile across the shadow map, the share of the ground in
        //    the clouds' shadow is the cover asked for (the weather map is equalised: CloudNoise::CoveredFraction) when the
        //    shadow follows the coverage only; following the clouds' shapes (the default), less of it, the edges eroded.
        float fractions[2] = {}, shaped[2] = {};
        auto shadedShare = [&]() {
            SkyPhysical* ph = sc->SkyPasses().Parts();
            std::vector<std::uint8_t> sh;
            int shSize = 0;
            CHECK(ph && ph->clouds.DebugReadShadow(sh, shSize));
            std::size_t shaded = 0;
            for (std::size_t i = 0; i < sh.size(); i += 4) shaded += sh[i] < 230;
            return sh.empty() ? 0.0f : (float)shaded / (float)(sh.size() / 4);
        };
        {
            sc->Screen().sky.cloudTile = sc->Screen().sky.cloudShadowSize;
            const int W = 64, H = 48;
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{1, 2.5f, 0}, Vec3{0, 1, 0});
            const float covers[2] = {0.3f, 0.6f};
            for (int k = 0; k < 2; ++k) {
                Scene s{"cover"};
                skyScene(s, 90.0f, covers[k], false);
                sc->Screen().sky.cloudShadowShape = false;
                rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().clouds);
                fractions[k] = shadedShare();
                sc->Screen().sky.cloudShadowShape = true;
                rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                shaped[k] = shadedShare();
                SkyPhysical* ph = sc->SkyPasses().Parts();
                const float expect = ph ? CloudNoise::CoveredFraction(ph->clouds.WeatherMap(), covers[k]) : covers[k];
                std::printf("  cover %.1f: %.3f of the ground in shadow by coverage (the weather map covers %.3f), %.3f by the"
                            " clouds' shapes\n", covers[k], fractions[k], expect, shaped[k]);
                CHECK(std::fabs(fractions[k] - expect) < 0.1f);
                CHECK(shaped[k] < fractions[k] && shaped[k] > 0.5f * fractions[k]);
            }
            CHECK(fractions[1] > fractions[0] && shaped[1] > shaped[0]);
            sc->Screen().sky.cloudTile = SkySettings().cloudTile;
        }
        // 4. The cloud shadow darkens the ground: the same view of the floor with and without clouds, and with the clouds
        //    but their shadow off (strength 0). One world unit is 50 m here, so the floor in view spans kilometres (a cloud's
        //    shadow is hundreds of metres across).
        {
            sc->Screen().sky.metresPerUnit = 50.0f;
            const int W = 96, H = 64;
            const Vec3 eye{0, 60, 0};   // 3 km up, looking down at about 10 km of floor
            const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.5f, 1000.0f) * Mat4::LookAt(eye, Vec3{60, 0, 0.5f}, Vec3{0, 1, 0});
            float mean[3] = {};
            for (int k = 0; k < 3; ++k) {
                Scene s{"cloud shadow"};
                skyScene(s, 60.0f, k == 0 ? 0.0f : 0.7f, true);
                sc->Screen().sky.cloudShadowStrength = k == 2 ? 0.0f : SkySettings().cloudShadowStrength;
                const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().clouds == (k != 0));
                double sum = 0;
                int n = 0;
                for (int y = H / 3; y < H; ++y)   // the lower two thirds: floor
                    for (int x = 0; x < W; ++x) { sum += Luma(px, ((std::size_t)y * W + x) * 4); ++n; }
                mean[k] = (float)(sum / std::max(n, 1));
                if (shots) {
                    const char* names[3] = {"sky_ground_clear", "sky_ground_cloud_shadow", "sky_ground_no_shadow"};
                    rhitest::SaveUpright(std::string(shots) + "/" + names[k] + ".png", rhitest::FlipRows(px.data(), W, H), W, H);
                }
            }
            sc->Screen().sky.cloudShadowStrength = SkySettings().cloudShadowStrength;
            sc->Screen().sky.metresPerUnit = 1.0f;
            std::printf("  the floor's mean brightness: clear %.1f, under clouds %.1f, clouds without their shadow %.1f\n", mean[0],
                        mean[1], mean[2]);
            CHECK(mean[1] < mean[0] * 0.9f);
            CHECK(std::fabs(mean[2] - mean[0]) < 4.0f);
        }
        // 6. Aerial perspective in the volumetric fog: a dark wall 150 units away behind a thin fog; the air (stretched
        //    300 times so 150 m count as 45 km) makes it lighter and bluer.
        if (r->GetDevice()->GetComputeCaps().compute) {
            const int W = 64, H = 48;
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{0, 2, -10}, Vec3{0, 1, 0});
            float rb[2][2] = {};
            for (int k = 0; k < 2; ++k) {
                Scene s{"aerial"};
                GameObject* wall = s.CreateGameObject("Wall");
                auto* wr = wall->AddComponent<MeshRenderer>();
                wr->mesh = Mesh::Cube(1.0f); wr->unlit = true; wr->color = Color::FromBytes(20, 20, 20);
                wall->transform->localPosition = Vec3{0, 0, -150.0f};
                wall->transform->localScale = Vec3{400.0f, 400.0f, 1.0f};
                skyScene(s, 40.0f, 0.0f, false);
                s.renderSettings.fog = true;
                s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                s.renderSettings.fogDensity = 0.0005f;
                s.renderSettings.fogColor = Color::FromBytes(20, 20, 20);
                sc->Screen().fog.on = true;
                sc->Screen().sky.aerialScale = k == 0 ? 0.0f : 300.0f;
                const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().volumetricFog && sc->LastStats().atmosphere);
                const std::size_t at = ((std::size_t)(H / 2) * W + W / 2) * 4;
                rb[k][0] = px[at];
                rb[k][1] = px[at + 2];
            }
            sc->Screen().fog.on = false;
            sc->Screen().sky.aerialScale = 1.0f;
            std::printf("  the far wall through the fog: red %.0f blue %.0f without the air, red %.0f blue %.0f with it\n", rb[0][0],
                        rb[0][1], rb[1][0], rb[1][1]);
            CHECK(rb[1][1] > rb[0][1] + 10.0f && rb[1][1] - rb[1][0] > rb[0][1] - rb[0][0]);
        }
        // 7. Cost (llvmpipe, 320 x 180, the HDR chain): the analytic sky, the atmosphere, the atmosphere and clouds.
        {
            const int W = 320, H = 180;
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{1, 2.3f, 0.3f}, Vec3{0, 1, 0});
            double ms[3] = {};
            for (int k = 0; k < 3; ++k) {
                sc->Screen().sky.atmosphere = k > 0;
                sc->Screen().sky.clouds = k > 1;
                Scene s{"cost"};
                skyScene(s, 40.0f, 0.5f, true);
                s.renderSettings.tonemap = true;
                rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);   // the tables and programs made
                const auto t0 = std::chrono::steady_clock::now();
                for (int f = 0; f < 5; ++f) rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                ms[k] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
            }
            // The sun moving every frame: the sky view table (and the environment bake, as before) drawn again each frame.
            double moving[2] = {};
            for (int k = 0; k < 2; ++k) {
                sc->Screen().sky.atmosphere = k == 1;
                Scene s{"cost moving"};
                skyScene(s, 40.0f, 0.5f, true);
                s.renderSettings.tonemap = true;
                GameObject* sunGo = s.Find("Sun");
                const auto t0 = std::chrono::steady_clock::now();
                for (int f = 0; f < 5; ++f) {
                    if (sunGo) sunGo->transform->localRotation = Quat::Euler(40.0f + 2.0f * (float)f, 90.0f, 0);
                    ApplySceneLight(s);
                    rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                }
                moving[k] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
            }
            std::printf("  a frame at 320 x 180: analytic sky %.1f ms, atmosphere %.1f ms, atmosphere and clouds %.1f ms; the sun"
                        " moving every frame (the environment baked again each frame): analytic %.1f ms, atmosphere and clouds"
                        " %.1f ms\n", ms[0], ms[1], ms[2], moving[0], moving[1]);
            sc->Screen().sky.atmosphere = true;
            sc->Screen().sky.clouds = true;
        }
        // 8. Clouds inside the frame: a dark mountain wall 10 km away (6 km high) seen from the ground 15 degrees up; the
        //    clouds' base along those rays is about 6 km away, so with the clouds inside the frame they cover the mountain
        //    where there are clouds, and behind everything (the old way) they never do. A box 20 m away stays as it is.
        auto mountainScene = [&](Scene& s2, float cover) {
            GameObject* m = s2.CreateGameObject("Mountain");
            auto* mr = m->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f); mr->unlit = true; mr->color = Color::FromBytes(30, 30, 30);
            m->transform->localPosition = Vec3{10000.0f, 3000.0f, 0.0f};
            m->transform->localScale = Vec3{10.0f, 6000.0f, 40000.0f};
            GameObject* closeBox = s2.CreateGameObject("Close box");
            auto* nr = closeBox->AddComponent<MeshRenderer>();
            nr->mesh = Mesh::Cube(1.0f); nr->unlit = true; nr->color = Color::FromBytes(200, 40, 40);
            closeBox->transform->localPosition = Vec3{20.0f, 6.0f, 0.0f};
            closeBox->transform->localScale = Vec3{2.0f, 2.0f, 2.0f};
            skyScene(s2, 50.0f, cover, false);
        };
        {
            const int W = 96, H = 64;
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.5f, 20000.0f) * Mat4::LookAt(eye, Vec3{100, 2.0f + 26.8f, 0}, Vec3{0, 1, 0});
            std::vector<std::uint8_t> px[3];
            for (int k = 0; k < 3; ++k) {   // 0 no clouds, 1 inside the frame, 2 behind everything
                Scene s{"mountain"};
                mountainScene(s, k == 0 ? 0.0f : 0.7f);
                sc->Screen().sky.cloudsInFrame = k != 2;
                px[k] = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().cloudsInFrame == (k == 1));
            }
            sc->Screen().sky.cloudsInFrame = true;
            int mountain = 0, coveredIn = 0, coveredBehind = 0, nearPx = 0, nearMoved = 0;
            for (int i = 0; i < W * H; ++i) {
                const std::uint8_t* c0 = &px[0][(std::size_t)i * 4];
                const bool isMountain = c0[0] == c0[1] && c0[1] == c0[2] && c0[0] < 40;
                const bool isNear = c0[0] > 150 && c0[1] < 80;
                auto moved = [&](int k) { const std::uint8_t* c = &px[k][(std::size_t)i * 4];
                    return std::abs((int)c[0] - c0[0]) + std::abs((int)c[1] - c0[1]) + std::abs((int)c[2] - c0[2]) > 30; };
                if (isMountain) { ++mountain; coveredIn += moved(1); coveredBehind += moved(2); }
                if (isNear) { ++nearPx; nearMoved += moved(1); }
            }
            std::printf("  the far mountain: %d pixels, %d covered by clouds inside the frame, %d behind everything; the near box"
                        " %d pixels, %d changed\n", mountain, coveredIn, coveredBehind, nearPx, nearMoved);
            CHECK(mountain > 500 && coveredIn > mountain / 10 && coveredBehind == 0);
            CHECK(nearPx > 10 && nearMoved == 0);
        }
        // 9. Clouds in the environment light: a mirror ball under a cloudy sky reflects the clouds (the environment bake
        //    draws them) and does not with them left out of the environment.
        {
            const int W = 64, H = 64;
            const Vec3 eye{0, 2, 3};
            const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{0, 2, 0}, Vec3{0, 1, 0});
            std::vector<std::uint8_t> px[2];
            for (int k = 0; k < 2; ++k) {
                Scene s{"mirror ball"};
                GameObject* b = s.CreateGameObject("Ball");
                auto* bm = b->AddComponent<MeshRenderer>();
                bm->mesh = Mesh::Sphere(1.0f, 32, 24);
                bm->color = Color{0.95f, 0.95f, 0.95f, 1.0f};
                bm->metallic = 1.0f;
                bm->roughness = 0.05f;
                b->transform->localPosition = Vec3{0, 2, 0};
                skyScene(s, 35.0f, 0.7f, false);
                sc->Screen().sky.cloudsInEnvironment = k == 0;
                px[k] = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().environment);
            }
            sc->Screen().sky.cloudsInEnvironment = true;
            const double d = MeanAbs(px[0], px[1], nullptr);
            std::printf("  the mirror ball with and without the clouds in the environment: mean difference %.2f\n", d);
            CHECK(d > 2.0);
        }
        // 10. The clouds' shadow in the volumetric fog: the light the fog's cells scatter (its atlas, read back) is less
        //     under clouds (one unit = 50 m, so the fog's 200 units are kilometres under the cloud layer).
        if (r->GetDevice()->GetComputeCaps().compute) {
            const int W = 64, H = 48;
            const Vec3 eye{0, 2, 0};
            sc->Screen().sky.metresPerUnit = 50.0f;
            sc->Screen().sky.aerialScale = 0.0f;   // the fog's own sunlight only (the air's sky light is not under the shadow)
            sc->Screen().fog.on = true;
            double light[2] = {};
            std::vector<std::uint8_t> px[2];
            for (int k = 0; k < 2; ++k) {
                Scene s{"fog under clouds"};
                skyScene(s, 60.0f, k == 0 ? 0.0f : 1.0f, false);   // overcast
                s.renderSettings.fog = true;
                s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                s.renderSettings.fogDensity = 0.01f;
                s.renderSettings.fogColor = Color::FromBytes(0, 0, 0);   // its light all the sun's
                const Vec3 toSun = SunDirection();
                const Vec3 look = Vec3{toSun.x, -0.3f, toSun.z}.Normalized();   // towards the sun's side, a little down
                const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 500.0f) * Mat4::LookAt(eye, eye + look, Vec3{0, 1, 0});
                px[k] = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                CHECK(sc->LastStats().volumetricFog && sc->LastStats().clouds == (k == 1));
                std::vector<std::uint8_t> atlas;
                CHECK(sc->VolumetricFogPasses().DebugReadAtlas(atlas));
                double sum = 0;
                for (std::size_t i = 0; i < atlas.size(); i += 4) sum += atlas[i] + atlas[i + 1] + atlas[i + 2];
                light[k] = atlas.empty() ? 0.0 : sum / (double)(atlas.size() / 4);
            }
            sc->Screen().fog.on = false;
            sc->Screen().sky.metresPerUnit = 1.0f;
            sc->Screen().sky.aerialScale = 1.0f;
            std::printf("  the fog's scattered light (atlas mean): %.1f clear, %.1f under clouds\n", light[0], light[1]);
            CHECK(light[1] < light[0] * 0.95);   // the shadow map averages about 0.8 over the fog's cells here
        }
        // 5. The switch back: OKAY_ATMOSPHERE=0 / sky.atmosphere false draws the analytic sky (no tables, no clouds).
        {
            sc->Screen().sky.atmosphere = false;
            Scene s{"analytic"};
            skyScene(s, 40.0f, 0.5f, false);
            const Vec3 eye{0, 2, 0};
            const Mat4 vp = Mat4::Perspective(60.0f, 1.5f, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{1, 2.5f, 0}, Vec3{0, 1, 0});
            rhitest::Bytes(r->RenderScene(s, vp, eye, 48, 32, black), 48, 32);
            CHECK(sc->LastStats().sky && !sc->LastStats().atmosphere && !sc->LastStats().clouds);
            sc->Screen().sky.atmosphere = true;
            // The scene's own switch (the editor's Realistic Sky) does the same; its Sun Strength brightens the sky.
            s.renderSettings.skyAtmosphere = false;
            rhitest::Bytes(r->RenderScene(s, vp, eye, 48, 32, black), 48, 32);
            CHECK(sc->LastStats().sky && !sc->LastStats().atmosphere);
            s.renderSettings.skyAtmosphere = true;
            s.renderSettings.cloudCover = 0.0f;
            double bright[2] = {};
            for (int k = 0; k < 2; ++k) {
                s.renderSettings.skySunStrength = k == 0 ? 8.0f : 16.0f;
                const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 48, 32, black), 48, 32);
                CHECK(sc->LastStats().atmosphere);
                for (int i = 0; i < 48 * 32; ++i) bright[k] += Luma(px, (std::size_t)i * 4);
            }
            std::printf("  the sky's mean brightness: sun strength 8 %.1f, 16 %.1f\n", bright[0] / (48 * 32), bright[1] / (48 * 32));
            CHECK(bright[1] > bright[0] * 1.1);
        }
        // Pictures (OKAY_TEST_SHOTS): noon, sunset and cloudy at 960 x 540, the atmosphere and the clouds each on and off.
        if (shots) {
            const int W = 960, H = 540;
            struct Shot { const char* name; float elevation; float cover; bool atm; bool clouds; float fromSun; };   // degrees
            const Shot list[] = {
                {"sky_noon_atmosphere", 55.0f, 0.0f, true, false, 150.0f},
                {"sky_noon_analytic", 55.0f, 0.0f, false, false, 150.0f},
                {"sky_sunset_atmosphere", 4.0f, 0.0f, true, false, 25.0f},
                {"sky_sunset_analytic", 4.0f, 0.0f, false, false, 25.0f},
                {"sky_cloudy_volumetric", 35.0f, 0.55f, true, true, 60.0f},
                {"sky_cloudy_flat_layer", 35.0f, 0.55f, true, false, 60.0f},
                {"sky_cloudy_analytic", 35.0f, 0.55f, false, false, 60.0f},
                {"sky_sunset_clouds", 6.0f, 0.45f, true, true, 20.0f},
            };
            for (const Shot& sh : list) {
                sc->Screen().sky.atmosphere = sh.atm;
                sc->Screen().sky.clouds = sh.clouds;
                Scene s{"shot"};
                skyScene(s, sh.elevation, sh.cover, true);
                s.renderSettings.tonemap = true;   // the HDR chain: the sky in linear light, tone-mapped
                sc->Screen().antiAliasing = AntiAliasing::Temporal;   // the default: the clouds' history settles over frames
                const Vec3 eye{0, 3, 0};
                const Vec3 toSun = SunDirection();
                const float yaw = std::atan2(toSun.z, toSun.x) + sh.fromSun * 0.0174533f;
                const Vec3 look{std::cos(yaw), 0.12f, std::sin(yaw)};
                const Mat4 vp = Mat4::Perspective(62.0f, (float)W / H, 0.1f, 2000.0f) * Mat4::LookAt(eye, eye + look, Vec3{0, 1, 0});
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 12; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                rhitest::SaveUpright(std::string(shots) + "/" + sh.name + ".png", rhitest::FlipRows(px.data(), W, H), W, H);
                std::printf("  saved %s.png (atmosphere %d, clouds %d)\n", sh.name, (int)sc->LastStats().atmosphere,
                            (int)sc->LastStats().clouds);
            }
            // The second round's pairs (960 x 540, TAA, 12 frames each): clouds in front of a far mountain or behind it;
            // a mirror ball with the clouds in the environment or without; the cloud shadow by the shapes or by coverage
            // only (the ground from 3 km, one unit = 50 m); sunlit fog under clouds or clear.
            sc->Screen().sky.atmosphere = true;
            sc->Screen().sky.clouds = true;
            auto bigShot = [&](const char* name, Scene& s, const Vec3& eye, const Vec3& at, float farPlane) {
                const Mat4 vp = Mat4::Perspective(55.0f, (float)W / H, 0.5f, farPlane) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 12; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, black), W, H);
                rhitest::SaveUpright(std::string(shots) + "/" + name + ".png", rhitest::FlipRows(px.data(), W, H), W, H);
                std::printf("  saved %s.png\n", name);
            };
            for (int k = 0; k < 2; ++k) {
                sc->Screen().sky.cloudsInFrame = k == 0;
                Scene s{"mountain shot"};
                mountainScene(s, 0.6f);
                s.renderSettings.tonemap = true;
                bigShot(k == 0 ? "sky_mountain_clouds_in_front_v2" : "sky_mountain_clouds_behind_v2", s, Vec3{0, 2, 0},
                        Vec3{100, 28.8f, 0}, 20000.0f);
            }
            sc->Screen().sky.cloudsInFrame = true;
            for (int k = 0; k < 2; ++k) {
                sc->Screen().sky.cloudsInEnvironment = k == 0;
                Scene s{"ball shot"};
                GameObject* b = s.CreateGameObject("Ball");
                auto* bm = b->AddComponent<MeshRenderer>();
                bm->mesh = Mesh::Sphere(1.0f, 48, 32);
                bm->color = Color{0.95f, 0.95f, 0.95f, 1.0f};
                bm->metallic = 1.0f;
                bm->roughness = 0.05f;
                b->transform->localPosition = Vec3{0, 2, 0};
                skyScene(s, 35.0f, 0.6f, true);
                s.renderSettings.tonemap = true;
                bigShot(k == 0 ? "sky_reflection_clouds_v2" : "sky_reflection_no_clouds_v2", s, Vec3{0, 2.6f, 3.2f}, Vec3{0, 2, 0}, 2000.0f);
            }
            sc->Screen().sky.cloudsInEnvironment = true;
            sc->Screen().sky.metresPerUnit = 50.0f;
            for (int k = 0; k < 2; ++k) {
                sc->Screen().sky.cloudShadowShape = k == 0;
                Scene s{"ground shot"};
                skyScene(s, 50.0f, 0.6f, true);
                s.renderSettings.tonemap = true;
                bigShot(k == 0 ? "sky_shadow_shapes_v2" : "sky_shadow_coverage_only_v2", s, Vec3{0, 60, 0}, Vec3{60, 0, 0.5f}, 1000.0f);
            }
            sc->Screen().sky.cloudShadowShape = true;
            if (r->GetDevice()->GetComputeCaps().compute)
                for (int k = 0; k < 2; ++k) {
                    sc->Screen().fog.on = true;
                    Scene s{"fog shot"};
                    skyScene(s, 25.0f, k == 0 ? 0.0f : 0.7f, true);
                    s.renderSettings.tonemap = true;
                    s.renderSettings.fog = true;
                    s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                    s.renderSettings.fogDensity = 0.01f;
                    s.renderSettings.fogColor = Color::FromBytes(20, 22, 26);
                    const Vec3 toSun = SunDirection();
                    const Vec3 eye{0, 2, 0};
                    bigShot(k == 0 ? "sky_fog_clear_v2" : "sky_fog_under_clouds_v2", s, eye, eye + Vec3{toSun.x, 0.05f, toSun.z}, 2000.0f);
                    sc->Screen().fog.on = false;
                }
            sc->Screen().sky.metresPerUnit = 1.0f;
        }
        sc->Screen() = keep;
    }

    TEST_STEP("small casters: ones narrower than a texel of a cascade are left out of it (SceneRenderer::SmallCasterTexels)");
    {
        Scene s{"pebbles"};
        AddLightFloor(s, 80.0f);
        const Mesh pebble = Mesh::Sphere(0.02f, 6);   // 4 cm: wider than a texel of the near cascade, narrower than the far ones'
        for (int i = 0; i < 2500; ++i) {
            GameObject* go = s.CreateGameObject("Pebble");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = pebble;
            mr->color = Color::FromBytes(150, 140, 130);
            go->transform->localPosition = Vec3{(float)(i % 50) * 1.4f - 35.0f, 0.02f, (float)(i / 50) * 1.4f - 35.0f};
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(55.0f, 30.0f, 0);
        const Vec3 eye{0, 6, 12};
        const int LW = 160, LH = 120;
        const Mat4 vp = Mat4::Perspective(55.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::GpuShadowCulling() = false;   // the CPU path counts what it leaves out (the GPU path is checked below)
        // The shadow cache off: this step counts the casters each frame draws, and a still scene's cascades are kept (not
        // drawn, nothing counted) after the first frame.
        const bool cacheWas = r->Scene3D() ? r->Scene3D()->Screen().shadowCache : false;
        if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = false;
        auto run = [&](float texels, std::vector<std::uint8_t>& px, double& ms, SceneRenderer::Stats& st) {
            SceneRenderer::SmallCasterTexels() = texels;
            px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 8;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        };
        std::vector<std::uint8_t> all, some;
        double msAll = 0, msSome = 0;
        SceneRenderer::Stats stAll, stSome;
        run(0.0f, all, msAll, stAll);
        run(1.0f, some, msSome, stSome);
        run(0.0f, all, msAll, stAll);   // again, in the other order's place
        int big = 0;
        const double mean = MeanAbs(all, some, &big);
        std::printf("  cascades %u; shadow casters drawn %u with every caster, %u with the rule (%u left out); %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.3f, %d pixels off by more than 40\n",
                    stSome.cascades, stAll.shadowCasters, stSome.shadowCasters, stSome.smallCastersSkipped, msAll, msSome, mean, big);
        CHECK(stSome.smallCastersSkipped > 0 && stSome.shadowCasters < stAll.shadowCasters);
        CHECK(mean < 0.5);
        SceneRenderer::SmallCasterTexels() = 1.0f;
        // The same scene with the casters culled on the GPU (compute + indirect draws where the device has them): the same
        // picture as the CPU path with the rule.
        SceneRenderer::GpuShadowCulling() = true;
        std::vector<std::uint8_t> gpu;
        double msGpu = 0;
        SceneRenderer::Stats stGpu;
        run(1.0f, gpu, msGpu, stGpu);
        run(1.0f, some, msSome, stSome);   // (GpuShadowCulling is on for this run too: only the picture is compared)
        int bigG = 0;
        const double meanG = MeanAbs(gpu, some, &bigG);
        SceneRenderer::GpuShadowCulling() = false;
        run(1.0f, some, msSome, stSome);
        const double meanCpu = MeanAbs(gpu, some, &bigG);
        SceneRenderer::GpuShadowCulling() = true;
        std::printf("  GPU-culled casters: %u in %u mesh groups; %.1f ms per frame (the CPU path %.1f); pictures GPU vs CPU path:"
                    " mean difference %.3f, %d pixels off by more than 40\n", stGpu.gpuCasters, stGpu.gpuCasterGroups, msGpu, msSome, meanCpu, bigG);
        if (r->GetDevice()->GetComputeCaps().compute && r->GetDevice()->GetComputeCaps().drawIndirect) {
            CHECK(stGpu.gpuCasters == 2501 && stGpu.gpuCasterGroups == 2);   // the pebbles and the floor
            CHECK(meanCpu < 0.05 && bigG == 0);
        }
        (void)meanG;
        ShadowsEnabled() = wasOn;
        if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = cacheWas;
    }

    TEST_STEP("occlusion: items behind an earlier frame's big occluders are left out of the colour pass");
    {
        Scene s{"behind the wall"};
        AddLightFloor(s, 60.0f);
        GameObject* wall = s.CreateGameObject("Wall");
        auto* wr = wall->AddComponent<MeshRenderer>();
        wr->mesh = Mesh::Cube(1.0f);
        wr->color = Color::FromBytes(120, 120, 130);
        wall->transform->localPosition = Vec3{0, 4, 0};
        wall->transform->localScale = Vec3{40, 8, 1};
        const Mesh ball = Mesh::Sphere(0.4f, 12);
        for (int i = 0; i < 400; ++i) {   // behind the wall
            GameObject* go = s.CreateGameObject("Hidden");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(200, 60, 60);
            go->transform->localPosition = Vec3{(float)(i % 20) * 1.5f - 14.0f, 0.5f + (float)((i / 20) % 4), -3.0f - (float)(i / 80) * 1.5f};
        }
        for (int i = 0; i < 20; ++i) {   // in front of it
            GameObject* go = s.CreateGameObject("Shown");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(60, 200, 60);
            go->transform->localPosition = Vec3{(float)i * 1.5f - 14.0f, 0.5f, 4.0f};
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(50.0f, 20.0f, 0);
        const Vec3 eye{0, 3, 16};
        const int LW = 160, LH = 90;
        const Mat4 vp = Mat4::Perspective(55.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 3, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        auto run = [&](bool occ, std::vector<std::uint8_t>& px, double& ms, SceneRenderer::Stats& st) {
            SceneRenderer::OcclusionCulling() = occ;
            for (int f = 0; f < 4; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // the picture arrives
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 8;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        };
        std::vector<std::uint8_t> off, on;
        double msOff = 0, msOn = 0;
        SceneRenderer::Stats stOff, stOn;
        run(false, off, msOff, stOff);
        run(true, on, msOn, stOn);
        run(false, off, msOff, stOff);   // again, in the other order's place
        int big = 0;
        const double mean = MeanAbs(off, on, &big);
        std::printf("  occluders %u; items drawn %u without occlusion, %u with it (%u left out); %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.3f, %d pixels off by more than 40\n",
                    stOn.occluders, stOff.items, stOn.items, stOn.occlusionCulled, msOff, msOn, mean, big);
        CHECK(stOn.occlusionReady && stOn.occluders >= 1);
        CHECK(stOn.occlusionCulled >= 300);              // most of the 400 behind the wall
        CHECK(stOn.items + stOn.occlusionCulled == stOff.items);
        CHECK(big == 0 && mean < 0.05);                  // nothing that shows was left out
        // Two views through one renderer, one frame each in turn (the editor: the Scene view and the Game view, a camera
        // preview, viewport.screenshot): a view from behind the wall sees the green balls hidden by it, and its occluder
        // picture must not leave them out of the front view (2026-12-11: the Scene view's meshes flickered away in scenes
        // big enough for occlusion culling, the ones the automation builds).
        SceneRenderer::OcclusionCulling() = true;
        const Vec3 eyeB{0, 3, -40};
        const Mat4 vpB = Mat4::Perspective(55.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eyeB, Vec3{0, 3, 0}, Vec3{0, 1, 0});
        double worstMean = 0.0;
        int worstBig = 0;
        std::uint32_t culledFront = 0, culledBack = 0, otherView = 0;
        std::vector<std::uint8_t> front;
        for (int f = 0; f < 12; ++f) {
            r->RenderScene(s, vpB, eyeB, LW, LH, clear);
            culledBack += r->Scene3D()->LastStats().occlusionCulled;
            otherView += r->Scene3D()->LastStats().occlusionOtherView;
            front = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            culledFront += r->Scene3D()->LastStats().occlusionCulled;
            otherView += r->Scene3D()->LastStats().occlusionOtherView;
            int b2 = 0;
            const double m2 = MeanAbs(off, front, &b2);
            worstMean = std::max(worstMean, m2);
            worstBig = std::max(worstBig, b2);
        }
        std::printf("  two views in turn: front view against its own picture: worst mean difference %.3f, %d pixels off by more"
                    " than 40; items left out: front %u, back %u; frames that found the other view's occluders %u\n",
                    worstMean, worstBig, culledFront, culledBack, otherView);
        CHECK(worstBig == 0 && worstMean < 0.05);        // the front view never loses what it shows
        CHECK(otherView > 0);                            // (the two views' pictures did meet)
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_occlusion_two_views.png", rhitest::FlipRows(front.data(), LW, LH), LW, LH);
        SceneRenderer::OcclusionCulling() = true;
    }

    TEST_STEP("geometry streaming: the mesh upload cap spreads a burst of new meshes over frames");
    {
        auto burst = [&](std::uint64_t cap, float salt, double& worstMs, int& framesToAll) {
            Scene s{"burst"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 400; ++i) {   // 400 different meshes appear at once (a cell's worth)
                Mesh m = Mesh::Sphere(0.3f, 32);
                for (Vec3& v : m.vertices) v.x += 0.0001f * (float)i + salt;   // new content each run: nothing on the device yet
                GameObject* go = s.CreateGameObject("New");
                go->AddComponent<MeshRenderer>()->mesh = m;
                go->transform->localPosition = Vec3{(float)(i % 20) - 9.5f, 0.3f, (float)(i / 20) - 9.5f};
            }
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>();
            sun->transform->localRotation = Quat::Euler(55.0f, 30.0f, 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const Vec3 eye{0, 12, 16};
            const Mat4 vp = Mat4::Perspective(55.0f, 160.0f / 90.0f, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            SceneRenderer::MeshUploadCapBytes() = cap;
            worstMs = 0; framesToAll = 0;
            for (int f = 0; f < 40; ++f) {
                const auto t0 = std::chrono::steady_clock::now();
                r->RenderScene(s, vp, eye, 160, 90, clear);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                worstMs = std::max(worstMs, ms);
                ++framesToAll;
                if (r->Scene3D() && r->Scene3D()->LastStats().meshDeferred == 0) break;
            }
        };
        const std::uint64_t cap0 = SceneRenderer::MeshUploadCapBytes();
        double worstNoCap = 0, worstCap = 0;
        int framesNoCap = 0, framesCap = 0;
        burst(~0ull, 0.01f, worstNoCap, framesNoCap);
        burst(4ull << 20, 0.02f, worstCap, framesCap);
        SceneRenderer::MeshUploadCapBytes() = cap0;
        std::printf("  400 new meshes (about 29 MB): no cap: worst frame %.1f ms, %d frame(s); a 4 MB cap: worst frame %.1f ms, all in after %d frames\n",
                    worstNoCap, framesNoCap, worstCap, framesCap);
        CHECK(framesNoCap == 1 && framesCap > 1 && framesCap < 40);
    }

    TEST_STEP("LOD: a far object drawn with a coarse level looks like its full mesh");
    {
        // A bumpy rock with the levels the import makes (chosen by screen size), far enough that a coarse level is
        // chosen. Its picture against the same view with the full mesh forced.
        const int LW = 480, LH = 360;
        Scene s{"far rock"};
        AddLightFloor(s, 60.0f);
        GameObject* rock = s.CreateGameObject("Rock");
        auto* mr = rock->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 90);
        for (Vec3& v : mr->mesh.vertices) {
            const float k = 1.0f + 0.07f * std::sin(v.x * 5.0f) * std::cos(v.y * 4.0f) + 0.05f * std::sin(v.z * 7.0f + v.x * 3.0f);
            v = v * k;
        }
        mr->mesh.normals.clear();
        mr->color = Color::FromBytes(170, 140, 110);
        rock->transform->localPosition = Vec3{0, 1.0f, 0};
        auto* g = rock->AddComponent<LODGroup>();
        g->Generate(mr->mesh);
        g->useScreenSize = true; g->cullScreen = 0.0f; g->cullDistance = 0.0f;
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(50.0f, 35.0f, 0);
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const float bias0 = visibility::LodBias();
        visibility::LodBias() = 1.0f;
        auto shot = [&](const Vec3& eye, int force, int& level) {
            const Mat4 vp = Mat4::Perspective(45.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 1, 0}, Vec3{0, 1, 0});
            g->forceLevel = force; g->ForgetLevels();
            std::vector<std::uint8_t> px;
            for (int f = 0; f < 3; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            level = g->activeLevel;
            return px;
        };
        const Vec3 farEye{0, 5, 26}, nearEye{0, 2.2f, 4.2f};
        int lvFull = 0, lvAuto = 0, lvNear = 0, lvNearForced = 0;
        const std::vector<std::uint8_t> full = shot(farEye, 0, lvFull);
        const std::vector<std::uint8_t> coarse = shot(farEye, -1, lvAuto);
        int big = 0;
        const double mean = MeanAbs(full, coarse, &big);
        // The same level up close (forced there) against the full mesh: what that level looks like when it matters.
        const std::vector<std::uint8_t> nearFull = shot(nearEye, 0, lvNear);
        const std::vector<std::uint8_t> nearCoarse = shot(nearEye, lvAuto, lvNearForced);
        int bigNear = 0;
        const double meanNear = MeanAbs(nearFull, nearCoarse, &bigNear);
        g->forceLevel = -1;
        const int trisFull = mr->mesh.TriangleCount();
        const int trisAuto = lvAuto >= 1 && lvAuto <= (int)g->lodMeshes.size() ? g->lodMeshes[(std::size_t)lvAuto - 1].TriangleCount() : trisFull;
        std::printf("  far: level %d chosen, %d triangles against %d of the full mesh; pictures: mean difference %.3f,"
                    " %d of %d pixels off by more than 40\n  near, the same level forced against the full mesh: mean difference %.3f,"
                    " %d pixels off by more than 40\n", lvAuto, trisAuto, trisFull, mean, big, LW * LH, meanNear, bigNear);
        CHECK(lvAuto >= 1);
        CHECK(trisAuto < trisFull / 2);
        // Measured on OpenGL / llvmpipe: mean 0.058, 29 pixels (the rock's outline and its shadow's edge). The limits leave
        // room for Direct3D 11 on WARP, whose edges and shadow filter land a little differently (unverified there).
        CHECK(mean < 0.5);
        CHECK(big < LW * LH / 400);                  // under a quarter of a per cent of the picture
        CHECK(meanNear > 4.0 * mean);                // the same level up close is a visible change: the choice matters
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_lod_far_full.png", rhitest::FlipRows(full.data(), LW, LH), LW, LH);
            rhitest::SaveUpright(std::string(shots) + "/okr_lod_far_coarse.png", rhitest::FlipRows(coarse.data(), LW, LH), LW, LH);
            rhitest::SaveUpright(std::string(shots) + "/okr_lod_near_full.png", rhitest::FlipRows(nearFull.data(), LW, LH), LW, LH);
            rhitest::SaveUpright(std::string(shots) + "/okr_lod_near_coarse.png", rhitest::FlipRows(nearCoarse.data(), LW, LH), LW, LH);
        }

        // The cross-fade. The camera stands close and still; the detail setting's bias takes the rock from its full
        // mesh to a coarse level, where the change shows. For 8 frames both levels draw, each the pixels the other
        // leaves out (a fixed 4 x 4 dither, no blending). Checked without anti-aliasing and with TAA (whose history
        // must not keep a trace of the pattern): the picture moves from the old level's to the new one's, no pixel
        // shows what is behind the rock (a hole: unlike both levels' pictures), and when it is over the picture is the
        // one a hard switch gives.
        SceneRenderer* fsc = r->Scene3D();
        const int fadeFrames0 = visibility::LodFadeFrames();
        visibility::LodFadeFrames() = visibility::kLodFadeFrames;
        g->forceLevel = -1;
        for (int pass = 0; pass < 2 && fsc; ++pass) {
            const AntiAliasing aa0 = fsc->Screen().antiAliasing;
            fsc->Screen().antiAliasing = pass == 0 ? AntiAliasing::Off : AntiAliasing::Temporal;
            const Mat4 vp = Mat4::Perspective(45.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(nearEye, Vec3{0, 1, 0}, Vec3{0, 1, 0});
            auto frame = [&]() { return rhitest::Bytes(r->RenderScene(s, vp, nearEye, LW, LH, clear), LW, LH); };
            auto settle = [&](float bias, int& level) {
                visibility::LodBias() = bias;
                std::vector<std::uint8_t> px;
                // TAA: two turns of its eight-frame jitter, so every settled picture is drawn at the same sub-pixel place.
                for (int f = 0; f < (pass == 0 ? 3 : 16); ++f) px = frame();
                level = g->activeLevel;
                return px;
            };
            g->ForgetLevels();
            int levelA = -1, levelB = -1, levelFresh = -1;
            const std::vector<std::uint8_t> a = settle(20.0f, levelA);
            visibility::LodBias() = 0.05f;
            std::vector<std::vector<std::uint8_t>> fade;
            int fading = 0;
            for (int f = 0; f < visibility::kLodFadeFrames; ++f) { fade.push_back(frame()); fading += fsc->LastStats().lodFades == 1; }
            const std::vector<std::uint8_t> b = settle(0.05f, levelB);
            const bool over = fsc->LastStats().lodFades == 0;
            g->ForgetLevels();   // a hard switch: no memory, so no fade
            const std::vector<std::uint8_t> fresh = settle(0.05f, levelFresh);
            int bigAB = 0, bigFresh = 0, worstHoles = 0;
            const double dAB = MeanAbs(a, b, &bigAB), dFresh = MeanAbs(b, fresh, &bigFresh);
            double toA[visibility::kLodFadeFrames] = {}, toB[visibility::kLodFadeFrames] = {};
            for (int f = 0; f < (int)fade.size(); ++f) {
                toA[f] = MeanAbs(fade[(std::size_t)f], a, nullptr);
                toB[f] = MeanAbs(fade[(std::size_t)f], b, nullptr);
                int holes = 0;
                for (std::size_t i = 0; i + 3 < a.size(); i += 4) {
                    int da = 0, db = 0;
                    for (int k = 0; k < 3; ++k) {
                        da = std::max(da, std::abs((int)fade[(std::size_t)f][i + k] - (int)a[i + k]));
                        db = std::max(db, std::abs((int)fade[(std::size_t)f][i + k] - (int)b[i + k]));
                    }
                    holes += da > 40 && db > 40;
                }
                worstHoles = std::max(worstHoles, holes);
            }
            const int last = visibility::kLodFadeFrames - 1;
            std::printf("  cross-fade, %s: level %d to %d (pictures %.3f apart, %d pixels by more than 40); frames 1, 4, 8 of the fade are"
                        " %.3f, %.3f, %.3f from the old level and %.3f, %.3f, %.3f from the new; at most %d pixels unlike both;"
                        " afterwards %.3f from a hard switch (%d pixels)\n", pass == 0 ? "no anti-aliasing" : "TAA", levelA, levelB,
                        dAB, bigAB, toA[0], toA[3], toA[last], toB[0], toB[3], toB[last], worstHoles, dFresh, bigFresh);
            CHECK(levelA == 0 && levelB >= 1 && levelFresh == levelB);
            CHECK(fading == visibility::kLodFadeFrames && over);        // both levels for 8 frames, then one
            CHECK(dAB > 0.3);                                           // the two levels differ enough here to tell
            CHECK(toA[0] < toA[last] && toB[last] < toB[0]);            // from the old picture toward the new one
            CHECK(toB[last] < 0.6 * dAB && toA[0] < 0.6 * dAB);
            CHECK(worstHoles <= bigAB / 2 + 40);                        // nothing shows through between the two levels
            CHECK(dFresh < 0.1 && bigFresh <= 20);                      // no trace of the fade left (TAA's history too)
            if (shots) {
                const std::string tag = pass == 0 ? "" : "_taa";
                rhitest::SaveUpright(std::string(shots) + "/okr_lod_fade" + tag + "_0_old.png", rhitest::FlipRows(a.data(), LW, LH), LW, LH);
                rhitest::SaveUpright(std::string(shots) + "/okr_lod_fade" + tag + "_1_mid.png", rhitest::FlipRows(fade[3].data(), LW, LH), LW, LH);
                rhitest::SaveUpright(std::string(shots) + "/okr_lod_fade" + tag + "_2_new.png", rhitest::FlipRows(b.data(), LW, LH), LW, LH);
            }
            fsc->Screen().antiAliasing = aa0;
        }
        visibility::LodFadeFrames() = fadeFrames0;
        visibility::LodBias() = bias0;
        ShadowsEnabled() = wasOn;
    }

    TEST_STEP("geometry streaming: while the upload cap delays meshes nothing flickers");
    {
        // 60 different meshes appear at once; the cap lets about two balls through a frame. Meanwhile an object with no LOD
        // Group is not drawn until its mesh arrives; one with an LOD Group ("rock") is drawn with the coarsest level it has
        // on the device, then finer ones. Every frame is compared with the settled picture: a pixel that has reached its
        // final colour must keep it (an object once drawn stays drawn), and the count of unfinished pixels must only fall.
        // Run twice: balls only (exact: nothing may go back), then every fifth a rock (a few pixels at a rock's outline
        // and its shadow's edge change again as its levels refine).
        const int LW = 480, LH = 270;
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const std::uint64_t cap0 = SceneRenderer::MeshUploadCapBytes();
        struct CapRun { int settled = -1, first = 0, mid = 0, went = 0, rose = 0, worstRise = 0, bigFresh = 0; double meanFresh = 0;
                        int pairs = 0, pairsApart = 0, latest = 0;   // balls whose own pixel and shadow pixel were watched
                        std::uint32_t drawnFirst = 0, drawnLast = 0, maxCoarser = 0; bool neverFewer = true; };
        auto capRun = [&](bool rocks, float salt, const char* shotName) {
            CapRun out;
            Scene s{"cap"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 60; ++i) {
                const bool isRock = rocks && (i % 5) == 2;
                Mesh m = Mesh::Sphere(isRock ? 0.6f : 0.42f, isRock ? 40 : 24);
                for (Vec3& v : m.vertices) v.y += 0.0002f * (float)i + salt;   // each its own content, new to the device
                GameObject* go = s.CreateGameObject(isRock ? "Rock" : "Ball");
                auto* mr = go->AddComponent<MeshRenderer>();
                mr->mesh = m;
                mr->color = isRock ? Color::FromBytes(150, 130, 110) : Color::FromBytes(90, 150, 210);
                go->transform->localPosition = Vec3{(float)(i % 10) * 1.6f - 7.2f, 0.6f, (float)(i / 10) * 1.6f - 4.0f};
                if (isRock) {
                    auto* g = go->AddComponent<LODGroup>();
                    g->Generate(mr->mesh);
                    g->useScreenSize = true; g->cullScreen = 0.0f; g->cullDistance = 0.0f;
                }
            }
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>();
            sun->transform->localRotation = Quat::Euler(55.0f, 30.0f, 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const Vec3 eye{0, 7, 12};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0.5f}, Vec3{0, 1, 0});
            SceneRenderer::MeshUploadCapBytes() = (std::uint64_t)Mesh::Sphere(0.42f, 24).triangles.size() * 64u * 2u;
            std::vector<std::vector<std::uint8_t>> frames;
            std::vector<std::uint32_t> drawn;
            for (int f = 0; f < 80; ++f) {
                frames.push_back(rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH));
                const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
                drawn.push_back(st.items);
                out.maxCoarser = std::max(out.maxCoarser, st.lodFallbacks);
                if (out.settled < 0 && st.meshDeferred == 0) out.settled = f;
                if (out.settled >= 0 && f >= out.settled + 3) break;
            }
            SceneRenderer::MeshUploadCapBytes() = cap0;
            const std::vector<std::uint8_t>& last = frames.back();
            std::vector<char> prev((std::size_t)LW * LH, 1), now((std::size_t)LW * LH, 0);
            int before = 0;
            for (std::size_t f = 0; f < frames.size(); ++f) {
                int count = 0;
                for (std::size_t i = 0; i + 3 < last.size(); i += 4) {
                    int m = 0;
                    for (int k = 0; k < 3; ++k) m = std::max(m, std::abs((int)frames[f][i + k] - (int)last[i + k]));
                    now[i / 4] = m > 24;
                    count += m > 24;
                }
                if (f == 0) out.first = count;
                if (f == frames.size() / 2) out.mid = count;
                if (f > 0) {
                    for (std::size_t p = 0; p < now.size(); ++p) out.went += now[p] && !prev[p];   // finished, then off again
                    if (count > before) { ++out.rose; out.worstRise = std::max(out.worstRise, count - before); }
                    if (drawn[f] < drawn[f - 1]) out.neverFewer = false;   // something that was drawn stopped being drawn
                }
                before = count;
                prev = now;
            }
            out.drawnFirst = drawn.front(); out.drawnLast = drawn.back();
            // An object with no LOD Group and its shadow arrive in the same frame: for every ball, a pixel on the ball
            // and a pixel in its shadow (beside the ball, on the side the camera sees). Balls whose two pixels both start
            // unlike the settled picture are watched; each pixel's first settled frame must be the same frame.
            {
                const Vec3 travel = sun->transform->Forward();   // the way the light goes
                const Vec3 onGround = Vec3{travel.x, 0.0f, travel.z}.Normalized();
                const Vec3 side{onGround.z, 0.0f, -onGround.x};
                auto settledAt = [&](std::size_t at) {
                    int f = (int)frames.size() - 1;
                    for (; f > 0; --f) {
                        int m = 0;
                        for (int k = 0; k < 3; ++k) m = std::max(m, std::abs((int)frames[(std::size_t)f - 1][at + k] - (int)last[at + k]));
                        if (m > 24) break;
                    }
                    return f;   // the first frame from which the pixel keeps its settled colour
                };
                for (const auto& up : s.Objects()) {
                    if (!up || up->name != "Ball") continue;
                    const Vec3 c = up->transform->Position();
                    const float reach = c.y / std::max(-travel.y, 0.05f) * std::sqrt(travel.x * travel.x + travel.z * travel.z);
                    const Vec3 shadowAt = Vec3{c.x, 0.0f, c.z} + onGround * reach + side * 0.3f;   // in the shadow, clear of the ball
                    const std::size_t shadowPx = ScenePixel(vp, LW, LH, shadowAt);
                    const int ballFrame = settledAt(ScenePixel(vp, LW, LH, c + Vec3{0, 0.25f, 0.3f}));
                    const int shadowFrame = settledAt(shadowPx);
                    if (ballFrame == 0 || shadowFrame == 0) continue;   // settled from the first frame: nothing to watch
                    // The shadow's pixel must end as shaded floor: grey and darker than the lit floor it started as (from
                    // this camera a ball of the next row stands in front of some of these places).
                    const bool grey = std::abs((int)last[shadowPx] - (int)last[shadowPx + 2]) < 16;
                    if (!grey || Luma(last, shadowPx) > Luma(frames[0], shadowPx) - 24.0f) continue;
                    ++out.pairs;
                    out.pairsApart += ballFrame != shadowFrame;
                    out.latest = std::max(out.latest, ballFrame);
                }
            }
            // The settled picture is the picture without the cap's history: the same view with the shadow cache off (a
            // cascade kept from a frame in which a caster was still waiting would show here as a missing shadow).
            const bool cacheWas = r->Scene3D() ? r->Scene3D()->Screen().shadowCache : false;
            if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = false;
            std::vector<std::uint8_t> fresh;
            for (int f = 0; f < 2; ++f) fresh = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            if (r->Scene3D()) r->Scene3D()->Screen().shadowCache = cacheWas;
            out.meanFresh = MeanAbs(last, fresh, &out.bigFresh);
            if (shots && shotName) {
                const std::string base = std::string(shots) + "/" + shotName;
                rhitest::SaveUpright(base + "_frame01.png", rhitest::FlipRows(frames[0].data(), LW, LH), LW, LH);
                rhitest::SaveUpright(base + "_half.png", rhitest::FlipRows(frames[(std::size_t)std::max(1, out.settled / 2)].data(), LW, LH), LW, LH);
                rhitest::SaveUpright(base + "_settled.png", rhitest::FlipRows(last.data(), LW, LH), LW, LH);
            }
            return out;
        };
        const CapRun balls = capRun(false, 0.05f, nullptr);
        const CapRun mixed = capRun(true, 0.09f, "okr_stream_cap");
        ShadowsEnabled() = wasOn;
        for (const CapRun* c : {&balls, &mixed})
            std::printf("  %s: frame 1 draws %u items, settled after %d frames (%u items); unfinished pixels %d, %d half way, 0 at the"
                        " end; pixels that finished and changed again: %d; frames whose unfinished count rose: %d (worst by %d);"
                        " objects drawn with a coarser level at most %u a frame; settled picture against a fresh one: mean %.3f,"
                        " %d off by more than 40\n", c == &balls ? "60 balls" : "48 balls and 12 rocks", c->drawnFirst, c->settled + 1,
                        c->drawnLast, c->first, c->mid, c->went, c->rose, c->worstRise, c->maxCoarser, c->meanFresh, c->bigFresh);
        for (const CapRun* c : {&balls, &mixed}) {
            CHECK(c->settled > 3 && c->settled < 70);          // the cap really spread the uploads
            CHECK(c->drawnFirst < c->drawnLast && c->drawnLast == 61);
            CHECK(c->neverFewer);                              // nothing that was drawn stops being drawn
            CHECK(c->first > 2000);
            CHECK(c->rose == 0);                               // the picture only ever gets nearer the settled one
            // The shadows are the settled ones: a cascade drawn while a caster waited is not kept by the shadow cache.
            CHECK(c->meanFresh < 0.1 && c->bigFresh <= LW * LH / 2000);
            // A ball (no LOD Group) arrives late under the spent cap, but never without its shadow or after it.
            std::printf("  %s: %d balls watched with their shadows, the last arriving in frame %d; ball and shadow in different frames: %d\n",
                        c == &balls ? "60 balls" : "48 balls and 12 rocks", c->pairs, c->latest + 1, c->pairsApart);
            CHECK(c->pairs >= 15 && c->latest > 3);
            CHECK(c->pairsApart == 0);
        }
        // Measured on OpenGL / llvmpipe: 0 pixels with balls only, 45 with rocks. A few are allowed for Direct3D 11 on
        // WARP (a shadow edge filtered differently as casters arrive; unverified there).
        CHECK(balls.went <= LW * LH / 4000);
        CHECK(mixed.went <= LW * LH / 500);
        CHECK(balls.maxCoarser == 0 && mixed.maxCoarser >= 1);   // rocks drew with a coarse level while their full mesh waited
    }

    TEST_STEP("clustered lighting: the lights sorted into clusters on the GPU; past 16 lights, every one shows");
    {
        // A floor under a grid of coloured point lights. `lamps` lights; the fixed-list renderer (a second SceneRenderer on
        // the same device, built without clusters) takes the first 16.
        auto scene = [&](Scene& s, int lamps) {
            AddLightFloor(s, 60.0f);
            for (int i = 0; i < lamps; ++i) {
                GameObject* lamp = s.CreateGameObject("Lamp");
                auto* l = lamp->AddComponent<Light>();
                l->type = Light::Type::Point;
                l->color = Color::FromBytes((std::uint8_t)(80 + (i * 53) % 176), (std::uint8_t)(80 + (i * 97) % 176), (std::uint8_t)(80 + (i * 31) % 176));
                l->intensity = 1.5f;
                l->range = 3.5f;
                l->castShadows = false;
                lamp->transform->localPosition = Vec3{(float)(i % 16) * 3.0f - 22.5f, 0.8f, -(float)(i / 16) * 3.0f + 4.0f};
            }
            s.renderSettings.skybox = false;
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
        };
        const int CW = 192, CH = 108;
        const Vec3 eye{0, 14, 14};
        const Mat4 vp = Mat4::Perspective(60.0f, (float)CW / (float)CH, 0.1f, 150.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
        SceneRenderer* clusteredR = r->Scene3D();
        SceneRenderer::ClusteredLighting() = false;
        SceneRenderer fixedR(*r->GetDevice());
        const bool fixedOk = fixedR.Init();
        SceneRenderer::ClusteredLighting() = true;
        CHECK(fixedOk);
        if (clusteredR) fixedR.Screen() = clusteredR->Screen();   // the same screen effects (anti-aliasing, SSR, AO, fog)
        const bool canCluster = r->GetDevice()->GetComputeCaps().compute;
        auto draw = [&](SceneRenderer& sr, Scene& s, std::vector<std::uint8_t>& px, double& ms) {
            px.assign((std::size_t)CW * CH * 4, 0);
            sr.Render(s, vp, eye, CW, CH, clear, nullptr, px.data());   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 5; ++f) sr.Render(s, vp, eye, CW, CH, clear, nullptr, px.data());
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
        };
        auto meanLuma = [&](const std::vector<std::uint8_t>& px) {
            double sum = 0;
            for (std::size_t i = 0; i + 3 < px.size(); i += 4) sum += Luma(px, i);
            return sum / (double)(px.size() / 4);
        };
        if (clusteredR && fixedOk) {
            // 16 lights: both paths shade the same lights, so the pictures match.
            Scene s16{"16 lamps"};
            scene(s16, 16);
            std::vector<std::uint8_t> a, b;
            double msA = 0, msB = 0;
            draw(*clusteredR, s16, a, msA);
            const SceneRenderer::Stats st16 = clusteredR->LastStats();
            draw(fixedR, s16, b, msB);
            int big = 0;
            const double mean = MeanAbs(a, b, &big);
            std::printf("  16 lights: clustered %s, %.1f ms; the fixed list %.1f ms; pictures: mean difference %.3f, %d pixels off by more than 40\n",
                        st16.clustered ? "yes" : "no", msA, msB, mean, big);
            CHECK(st16.clustered == canCluster);
            CHECK(mean < 0.5 && big == 0);
            // 160 lights: the clusters take all of them, the fixed list 16; the floor far from the first 16 is lit only with
            // clusters.
            Scene s160{"160 lamps"};
            scene(s160, 160);
            double msC = 0, msD = 0;
            draw(*clusteredR, s160, a, msC);
            const SceneRenderer::Stats stC = clusteredR->LastStats();
            draw(fixedR, s160, b, msD);
            const SceneRenderer::Stats stD = fixedR.LastStats();
            const double lumC = meanLuma(a), lumD = meanLuma(b);
            std::printf("  160 lights: clustered %u lights (%u dropped), mean brightness %.1f, %.1f ms; the fixed list %u lights (%u dropped),"
                        " mean brightness %.1f, %.1f ms\n", stC.lights, stC.lightsDropped, lumC, msC, stD.lights, stD.lightsDropped, lumD, msD);
            CHECK(stD.lights == 16 && stD.lightsDropped == 144 && !stD.clustered);
            if (canCluster) {
                CHECK(stC.clustered && stC.lights == 160 && stC.lightsDropped == 0);
                CHECK(lumC > lumD + 5.0);
                // The editor's or a game's "Many lights at once" (DisplaySettings): off, the next frame is the fixed list's
                // picture; on again, the clusters' (lit is built again between the frames). On a renderer of its own, so the
                // main one draws no extra frames (the traced steps below depend on its frame count for their noise).
                const SceneRenderer::ScreenSettings keepC = clusteredR->Screen(), keepF = fixedR.Screen();   // this test's choices
                const bool keepCull = SceneRenderer::GpuShadowCulling();   // the process-wide switches follow the settings too
                const bool keepGi = SceneRenderer::RayTracedGI(), keepRefl = SceneRenderer::RayTracedReflections();
                const float keepOcc = SceneRenderer::RayTracedOcclusion(), keepHist = SceneRenderer::RayTracedHistory();
                const int keepDecals = SceneRenderer::DecalBudget();
                SceneRenderer switchR(*r->GetDevice());
                CHECK(switchR.Init());
                CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::AntiAliasing, 0));   // no frame history: comparable pictures
                CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::ManyLights, 0));
                std::vector<std::uint8_t> offPx;
                double msOff = 0;
                draw(switchR, s160, offPx, msOff);
                const SceneRenderer::Stats stOff = switchR.LastStats();
                std::vector<std::uint8_t> fixedNow;   // the fixed-list renderer under the same switches (they followed too)
                draw(fixedR, s160, fixedNow, msOff);
                int bigOff = 0;
                const double meanOff = MeanAbs(offPx, fixedNow, &bigOff);
                CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::ManyLights, 1));
                std::vector<std::uint8_t> onPx;
                draw(switchR, s160, onPx, msOff);
                const SceneRenderer::Stats stOn = switchR.LastStats();
                std::printf("  the Many lights switch: off: %u lights, against the fixed list's picture %.3f; on: %u lights,"
                            " mean brightness %.1f against %.1f\n", stOff.lights, meanOff, stOn.lights, meanLuma(onPx), meanLuma(offPx));
                CHECK(!stOff.clustered && stOff.lights == 16 && meanOff < 0.05);
                CHECK(stOn.clustered && stOn.lights == 160 && meanLuma(onPx) > meanLuma(offPx) + 5.0);
                DisplaySettings::ClearRendererChoices();
                clusteredR->FollowSettingsNow(); fixedR.FollowSettingsNow();   // both follow the cleared choices (no frame) ...
                clusteredR->Screen() = keepC; fixedR.Screen() = keepF;   // ... then the rest of this test as before
                SceneRenderer::GpuShadowCulling() = keepCull;
                SceneRenderer::RayTracedGI() = keepGi; SceneRenderer::RayTracedReflections() = keepRefl;
                SceneRenderer::RayTracedOcclusion() = keepOcc; SceneRenderer::RayTracedHistory() = keepHist;
                SceneRenderer::DecalBudget() = keepDecals;
            }
            // More than two shadowed point lights: the local atlas grows to 8 x 8 tiles with the clusters (the fixed list
            // keeps 4 x 4: two point lights' twelve faces). Five lamps, each with a pillar beside it; the floor behind the
            // farthest pillar is in its lamp's shadow only where that lamp has tiles.
            Scene s5{"five shadowed lamps"};
            AddLightFloor(s5, 40.0f);
            for (int i = 0; i < 5; ++i) {
                const float z = 4.0f - 4.0f * (float)i;
                GameObject* lamp = s5.CreateGameObject("Lamp");
                auto* l = lamp->AddComponent<Light>();
                l->type = Light::Type::Point; l->range = 6.0f; l->intensity = 2.0f;
                lamp->transform->localPosition = Vec3{0.0f, 2.0f, z};
                GameObject* pillar = s5.CreateGameObject("Pillar");
                pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                pillar->transform->localPosition = Vec3{1.2f, 1.0f, z};
                pillar->transform->localScale = Vec3{0.4f, 2.0f, 0.4f};
            }
            s5.renderSettings.skybox = false;
            s5.Start(); s5.Update(0.0f); ApplySceneLight(s5);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            std::vector<std::uint8_t> withC(CW * CH * 4), withF(CW * CH * 4);
            const Vec3 eye5{0, 12, 12};
            const Mat4 vp5 = Mat4::Perspective(60.0f, (float)CW / (float)CH, 0.1f, 150.0f) * Mat4::LookAt(eye5, Vec3{0, 0, -4}, Vec3{0, 1, 0});
            clusteredR->Render(s5, vp5, eye5, CW, CH, clear, nullptr, withC.data());
            const SceneRenderer::Stats stT = clusteredR->LastStats();
            fixedR.Render(s5, vp5, eye5, CW, CH, clear, nullptr, withF.data());
            const SceneRenderer::Stats stF = fixedR.LastStats();
            ShadowsEnabled() = wasOn;
            auto pix5 = [&](Vec3 p) { const Vec4 c = vp5 * Vec4{p, 1.0f};
                const int x = (int)((c.x / c.w * 0.5f + 0.5f) * CW), y = (int)((0.5f - c.y / c.w * 0.5f) * CH);
                return ((std::size_t)y * CW + (std::size_t)x) * 4; };
            const Vec3 behindFar{2.4f, 0.0f, -12.0f};   // behind the farthest pillar, seen from its lamp
            std::printf("  five shadowed point lights: clustered %u local tiles, behind the far pillar %.1f; the fixed list %u tiles, %.1f\n",
                        stT.localShadowTiles, Luma(withC, pix5(behindFar)), stF.localShadowTiles, Luma(withF, pix5(behindFar)));
            CHECK(stF.localShadowTiles == 12);
            if (canCluster) {
                CHECK(stT.localShadowTiles == 30);
                CHECK(Luma(withC, pix5(behindFar)) < Luma(withF, pix5(behindFar)) - 8.0f);
            }
        }
    }

    TEST_STEP("compute: a compute pass writes per-instance data and indirect draw commands that a draw then reads");
    if (Device* dev = r->GetDevice()) {
        const ComputeCaps cc = dev->GetComputeCaps();
        std::printf("  compute %s, indirect draws %s\n", cc.compute ? "yes" : "no", cc.drawIndirect ? "yes" : "no");
        ShaderTarget target;
        if (!cc.compute || !cc.drawIndirect || !ShaderTargetFor(dev->GetCaps().backend, target)) {
            std::printf("  (no compute or indirect draws on this device: the step is not run)\n");
        } else {
            // 16 quads in a 4 x 4 grid; the compute pass places them and keeps the even ones (instance count 1, the odd
            // ones 0), one indexed command per quad whose first instance is the quad's record in the buffer it wrote.
            const char* kCull =
                "shader \"Test/PlaceQuads\";\nprogram;\nuniform vec4 u_count;\nbuffer quads write;\nindirect draws;\n"
                "compute(8) {\n"
                "    float i = globalId.x;\n"
                "    if (i < u_count.x) {\n"
                "        quads[i] = vec4(-0.75 + mod(i, 4.0) * 0.5, -0.75 + floor(i / 4.0) * 0.5, 0.15, 1.0);\n"
                "        drawIndexedIndirect(draws, i, 6.0, mod(i, 2.0) < 0.5 ? 1.0 : 0.0, 0.0, 0.0, i);\n"
                "    }\n"
                "}\n";
            const char* kQuad =
                "shader \"Test/Quad\";\nprogram;\nattribute vec3 a_position;\nattribute vec4 i_data0;\n"
                "vertex { clip = vec4(a_position.xy * i_data0.z + i_data0.xy, 0.5, 1.0); }\n"
                "fragment { color = vec4(1.0, 1.0, 1.0, 1.0); }\n";
            const ProgramBinaries cb = BuildProgram(kCull, oshader::ProgramOptions(), target);
            const ProgramBinaries qb = BuildProgram(kQuad, oshader::ProgramOptions(), target);
            if (!cb.ok) std::printf("  compute program: %s\n", cb.error.c_str());
            if (!qb.ok) std::printf("  quad program: %s\n", qb.error.c_str());
            CHECK(cb.ok && cb.info.isCompute && cb.info.buffers.size() == 2 && qb.ok);
            const ProgramHandle cp = cb.ok ? dev->CreateComputeProgram(ToComputeProgramDesc(cb)) : ProgramHandle{};
            const ProgramHandle qp = qb.ok ? dev->CreateProgram(ToProgramDesc(qb)) : ProgramHandle{};
            if (!cp.Valid()) std::printf("  CreateComputeProgram: %s\n", dev->LastError().c_str());
            CHECK(cp.Valid() && qp.Valid());
            if (cp.Valid() && qp.Valid() && cb.info.buffers.size() == 2) {
                const float corners[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
                const std::uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
                VertexLayout vl; vl.Add(Attrib::Position, 3);
                const VertexBufferHandle vb = dev->CreateVertexBuffer(vl, corners, 4);
                const IndexBufferHandle ib = dev->CreateIndexBuffer(idx, 6);
                const ComputeBufferHandle quads = dev->CreateComputeBuffer(16);
                const IndirectBufferHandle draws = dev->CreateIndirectBuffer(16);
                RenderTargetDesc td; td.width = 64; td.height = 64; td.depth = false; td.readBack = true;
                const RenderTargetHandle rt = dev->CreateRenderTarget(td);
                CHECK(vb.Valid() && ib.Valid() && quads.Valid() && draws.Valid() && rt.Valid());
                ViewDesc cv; cv.target = rt; cv.width = 64; cv.height = 64;
                dev->SetView(200, cv);
                ViewDesc dv; dv.target = rt; dv.width = 64; dv.height = 64; dv.clearColor = true;
                dev->SetView(201, dv);
                const float count[4] = {16, 0, 0, 0};
                dev->SetUniform(dev->FindUniform(cp, "u_count"), count);
                dev->SetComputeBuffer((std::uint8_t)cb.info.buffers[0].stage, quads, BufferAccess::Write);
                dev->SetComputeBuffer((std::uint8_t)cb.info.buffers[1].stage, draws, BufferAccess::Write);
                dev->Dispatch(200, cp, 2);   // 2 workgroups of 8
                dev->SetVertexBuffer(vb);
                dev->SetIndexBuffer(ib);
                dev->SetInstanceBuffer(quads, 0, 16);
                RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
                dev->SetState(st);
                dev->SubmitIndirect(201, qp, draws, 0, 16);
                std::vector<std::uint8_t> px(64 * 64 * 4, 0);
                CHECK(dev->ReadRenderTarget(rt, px.data()));
                // Which quads drew: one character per quad ('#' drawn, '.' not), and how many were right.
                auto look = [&](std::string& map) {
                    int right = 0;
                    map.clear();
                    for (int i = 0; i < 16; ++i) {   // each quad's centre: white where it was kept, the clear colour where not
                        const float cx = -0.75f + (float)(i % 4) * 0.5f, cy = -0.75f + (float)(i / 4) * 0.5f;
                        const int x = (int)((cx * 0.5f + 0.5f) * 64.0f), y = (int)((0.5f - cy * 0.5f) * 64.0f);
                        const std::uint8_t v = px[((std::size_t)y * 64 + (std::size_t)x) * 4];
                        const bool kept = i % 2 == 0;
                        if ((kept && v > 200) || (!kept && v < 50)) ++right;
                        map += v > 200 ? '#' : v < 50 ? '.' : '?';
                    }
                    return right;
                };
                std::string drawn;
                const int right = look(drawn);
                int white = 0;
                for (std::size_t k = 0; k < px.size(); k += 4) white += px[k] > 200 ? 1 : 0;
                std::printf("  quads right: %d of 16 (drawn %s, want #.#.#.#.#.#.#.#.); white pixels %d (8 quads of about %d)\n", right, drawn.c_str(),
                            white, (int)(0.15f * 32 * 0.15f * 32 * 4));
                if (right != 16) {
                    // Tell the parts apart for the next run: the same commands drawn one submit each (the device walking
                    // several commands, or the commands themselves?), then one plain instanced draw of the 16 records
                    // (the compute pass's per-instance data alone, no indirect buffer).
                    dev->SetView(201, dv);
                    for (std::uint32_t i = 0; i < 16; ++i) {
                        dev->SetVertexBuffer(vb); dev->SetIndexBuffer(ib); dev->SetInstanceBuffer(quads, 0, 16); dev->SetState(st);
                        dev->SubmitIndirect(201, qp, draws, i, 1);
                    }
                    CHECK(dev->ReadRenderTarget(rt, px.data()));
                    std::string one;
                    const int rightOne = look(one);
                    dev->SetView(201, dv);
                    dev->SetVertexBuffer(vb); dev->SetIndexBuffer(ib); dev->SetInstanceBuffer(quads, 0, 16); dev->SetState(st);
                    dev->Submit(201, qp);
                    CHECK(dev->ReadRenderTarget(rt, px.data()));
                    std::string plain;
                    look(plain);
                    std::printf("  diagnosis: one command per submit: %d right (drawn %s); the records as a plain instanced draw of 16: drawn %s"
                                " (want all '#': the positions the compute pass wrote)\n", rightOne, one.c_str(), plain.c_str());
                }
                CHECK(right == 16);
                dev->Destroy(vb); dev->Destroy(ib); dev->Destroy(quads); dev->Destroy(draws); dev->Destroy(rt);
                dev->SetView(200, ViewDesc{}); dev->SetView(201, ViewDesc{});   // the views no longer name the target
            }
            if (cp.Valid()) dev->Destroy(cp);
            if (qp.Valid()) dev->Destroy(qp);
        }
    }

    // ---- ray tracing (docs/rendering/okay_renderer.md, "Ray tracing") ------------------------------------------------
    SceneRenderer::RayTracing() = rtDefault;
    const bool rtReady = r->Scene3D() && r->Scene3D()->RayTracingReady();
    std::printf("  ray tracing on by default: %s; programs built: %s\n", rtDefault ? "yes" : "no", rtReady ? "yes" : "no");
    CHECK(rtDefault);
    // A top-down view of a floor and what stands on it, for the shadow steps.
    const auto rtScenePixel = &ScenePixel;
    auto rtSun = [](Scene& s, float pitch, float yaw, float soft) {
        GameObject* sun = s.CreateGameObject("Sun");
        Light* l = sun->AddComponent<Light>();
        l->shadowSoftness = soft;
        sun->transform->localRotation = Quat::Euler(pitch, yaw, 0);
        return sun;
    };

    // ---- shadows: soft by distance, contact shadows, stable cascades, the cache (docs/rendering/okay_renderer.md,
    // "Shadows: soft by distance, contact shadows, stable cascades, the cache"). The shadow maps (no rays) for all of them.
    SceneRenderer::RayTracing() = false;
    // The 10 % to 90 % width (metres) of a shadow edge across the floor at `at`, along `across` (unit, on the floor), each
    // sample the mean of 9 samples 5 cm apart along `along` (the filter's per-pixel noise averages out); and the contrast.
    auto shadowEdge = [&](const std::vector<std::uint8_t>& px, const Mat4& vp, int W, int H, Vec3 at, Vec3 across, Vec3 along) {
        std::vector<float> l;
        for (int k = 0; k <= 200; ++k) {
            float sum = 0.0f;
            for (int j = -4; j <= 4; ++j) sum += Luma(px, rtScenePixel(vp, W, H, at + across * (-1.0f + k * 0.01f) + along * (0.05f * j)));
            l.push_back(sum / 9.0f);
        }
        float lo = 255.0f, hi = 0.0f;
        for (float v : l) { lo = std::min(lo, v); hi = std::max(hi, v); }
        const float a = lo + 0.1f * (hi - lo), b = lo + 0.9f * (hi - lo);
        // From the dark side (-across) outward: the first sample above 10 % and the first above 90 %.
        std::size_t k10 = 0, k90 = 0;
        while (k10 + 1 < l.size() && l[k10] < a) ++k10;
        while (k90 + 1 < l.size() && l[k90] < b) ++k90;
        return std::make_pair((float)(k90 - k10) * 0.01f, hi - lo);
    };

    TEST_STEP("soft shadows: the sun's penumbra widens with the gap to the caster, as 2 tan(half angle) x gap");
    if (SceneRenderer* shs = r->Scene3D()) {
        // A thin wall (3 m wide, 5 m tall) across the sun's way, the sun 40 degrees up with Soft Edges 1, seen from above:
        // the wall's side edge casts a line along the shadow; across it the edge's 10-90 % width is measured 0.8, 2 and 4 m
        // from the wall's foot. A round light's edge goes 10 % to 90 % over 0.687 of the penumbra's full width
        // (shadowmath::DiscCoveredShare), and the penumbra is 2 tan(half angle) x gap (shadowmath::SunPenumbraWidth).
        Scene s{"pcss sun"};
        AddLightFloor(s, 24.0f);
        rtSun(s, 40.0f, 0.0f, 1.0f);
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const Vec3 sunDir = SceneLight::Direction().Normalized();
        Vec3 away{sunDir.x, 0.0f, sunDir.z};
        away = away.Normalized();
        const Vec3 across = Vec3::Cross(Vec3{0, 1, 0}, away).Normalized();
        const float elev = std::asin(std::min(1.0f, std::max(-sunDir.y, 0.0f)));
        GameObject* wall = s.CreateGameObject("Wall");
        wall->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        const bool alongZ = std::fabs(away.z) > std::fabs(away.x);
        wall->transform->localScale = alongZ ? Vec3{3.0f, 5.0f, 0.1f} : Vec3{0.1f, 5.0f, 3.0f};
        const Vec3 foot = away * -2.5f;
        wall->transform->localPosition = foot + Vec3{0, 2.5f, 0};
        s.Update(0.0f);
        const int W = 384, H = 384;
        const Vec3 eye{0.0f, 14.0f, 0.001f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const SceneRenderer::ScreenSettings keep = shs->Screen();
        auto draw = [&](bool soft) {
            shs->Screen().softShadows = soft;
            std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            return px;
        };
        std::vector<std::uint8_t> hard = draw(false);
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> soft = draw(true);
        const double msSoft = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const SceneRenderer::Stats st = shs->LastStats();
        const auto t1 = std::chrono::steady_clock::now();
        draw(false);
        const double msHard = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        shs->Screen() = keep;
        ShadowsEnabled() = wasOn;
        // The edge: the wall's side (+across) at 1.5 m from its middle line.
        const float half = shadowmath::SunHalfAngle(1.0f);
        const float alongAt[3] = {0.8f, 2.0f, 4.0f};
        float wSoft[3], wHard[3], want[3], cSoft[3];
        for (int i = 0; i < 3; ++i) {
            const Vec3 at = foot + away * alongAt[i] + across * 1.5f;
            const auto ps = shadowEdge(soft, vp, W, H, at, across, away), ph = shadowEdge(hard, vp, W, H, at, across, away);
            wSoft[i] = ps.first; cSoft[i] = ps.second; wHard[i] = ph.first;
            want[i] = 0.687f * shadowmath::SunPenumbraWidth(half, alongAt[i] / std::max(std::cos(elev), 0.1f));
            std::printf("  %.1f m from the wall: the edge's 10-90 %% width %.3f m soft (contrast %.0f), %.3f m without; the formula %.3f m\n",
                        alongAt[i], wSoft[i], cSoft[i], wHard[i], want[i]);
        }
        std::printf("  soft shadows by distance: %s; %.1f ms a frame with them, %.1f ms without (llvmpipe, one frame each)\n",
                    st.softShadows ? "on" : "off", msSoft, msHard);
        CHECK(st.softShadows && st.cascades >= 1);
        for (int i = 0; i < 3; ++i) CHECK(cSoft[i] > 40.0f);
        // Close to the formula where the penumbra is wider than the filter's floor (2 and 4 m), and growing with the gap.
        CHECK(wSoft[1] > 0.6f * want[1] && wSoft[1] < 1.5f * want[1] + 0.03f);
        CHECK(wSoft[2] > 0.6f * want[2] && wSoft[2] < 1.5f * want[2] + 0.03f);
        CHECK(wSoft[2] > 2.0f * wSoft[0] && wSoft[1] > wSoft[0]);
        // Without them the edge keeps about the same width all along (the old filter), much narrower far away.
        CHECK(wHard[2] < 0.6f * wSoft[2]);
        // All along the edge (2 to 5 m from the wall, every 0.25 m; nearer, the edge is a few pixels wide): the width over the formula's, and the cascade each
        // point is in (the first whose sphere holds it, as lit picks). The width must follow the formula smoothly (round
        // 5's blocker search gave a staircase: one ladder of penumbra steps for every tap, the width jumping by a third at
        // each rung) and must not jump where the cascade changes (the search and the filter work in the same metres on
        // both sides). Seen from above (one cascade here), and from a low camera beside the shadow looking along it (the
        // edge from about 1.5 to 4 m away, across the first two cascades).
        {
            const Vec3 eye2 = foot + away * 1.0f + across * 2.2f + Vec3{0, 1.2f, 0};
            const Mat4 vp2 = Mat4::Perspective(70.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye2, foot + away * 5.0f + across * 1.5f, Vec3{0, 1, 0});
            ShadowsEnabled() = true;
            shs->Screen().softShadows = true;
            const std::vector<std::uint8_t> soft2 = rhitest::Bytes(r->RenderScene(s, vp2, eye2, 512, 512, clear), 512, 512);
            const SceneRenderer::Stats st2 = shs->LastStats();
            shs->Screen() = keep;
            ShadowsEnabled() = wasOn;
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_soft_shadows_along.png", rhitest::FlipRows(soft2.data(), 512, 512), 512, 512);
            auto scan = [&](const char* label, const std::vector<std::uint8_t>& px, const Mat4& m, int PW, const SceneRenderer::Stats& sst,
                            float& worstJump, float& worstSeamJump, float& lo, float& hi, int& seams) {
                worstJump = worstSeamJump = 0.0f; lo = 10.0f; hi = 0.0f; seams = 0;
                int prevCas = -1;
                float prevRatio = 0.0f;
                std::string line;
                for (float d = 2.0f; d <= 5.001f; d += 0.25f) {
                    const Vec3 at = foot + away * d + across * 1.5f;
                    const float wnt = 0.687f * shadowmath::SunPenumbraWidth(half, d / std::max(std::cos(elev), 0.1f));
                    const float ratio = shadowEdge(px, m, PW, PW, at, across, away).first / wnt;
                    int cas = -1;
                    for (int c = 0; c < (int)sst.cascades && c < 4 && cas < 0; ++c)
                        if ((at - Vec3{sst.cascadeSphere[c][0], sst.cascadeSphere[c][1], sst.cascadeSphere[c][2]}).Magnitude() < sst.cascadeSphere[c][3]) cas = c;
                    if (prevCas >= 0) {
                        const float jump = std::fabs(ratio - prevRatio);
                        worstJump = std::max(worstJump, jump);
                        if (cas != prevCas) { ++seams; worstSeamJump = std::max(worstSeamJump, jump); }
                    }
                    lo = std::min(lo, ratio); hi = std::max(hi, ratio);
                    char b[48];
                    std::snprintf(b, sizeof b, " %.2f(c%d)", ratio, cas);
                    line += b;
                    prevCas = cas; prevRatio = ratio;
                }
                std::printf("  %s: width / formula along the edge, 2 to 5 m:%s\n    cascade texels %.4f %.4f %.4f %.4f m; %d seams crossed;"
                            " largest step between neighbours %.2f (at a seam %.2f); ratio %.2f to %.2f\n", label, line.c_str(),
                            sst.cascadeTexel[0], sst.cascadeTexel[1], sst.cascadeTexel[2], sst.cascadeTexel[3], seams, worstJump, worstSeamJump, lo, hi);
                for (int c = 0; c < (int)sst.cascades && c < 4; ++c)
                    std::printf("    cascade %d: centre %.2f %.2f %.2f, radius %.2f\n", c, sst.cascadeSphere[c][0], sst.cascadeSphere[c][1], sst.cascadeSphere[c][2], sst.cascadeSphere[c][3]);
            };
            float j1, sj1, lo1, hi1, j2, sj2, lo2, hi2;
            int seams1, seams2;
            scan("from above", soft, vp, W, st, j1, sj1, lo1, hi1, seams1);
            scan("along the shadow", soft2, vp2, 512, st2, j2, sj2, lo2, hi2, seams2);
            // A step of 0.2 between neighbours: the old staircase of fixed penumbra steps gave 0.35. Direct3D 11 (WARP)
            // measured 0.18 at one sample from above (1.00, 0.82, 1.00), OpenGL 0.10: one edge sample is noisy there.
            CHECK(j1 < 0.2f && lo1 > 0.75f && hi1 < 1.3f);
            CHECK(seams2 >= 1);
            CHECK(j2 < 0.2f && sj2 < 0.12f);   // (the low view's samples are noisier: fewer pixels across far edges)
            CHECK(lo2 > 0.78f && hi2 < 1.3f);
        }
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_soft_shadows_off.png", rhitest::FlipRows(hard.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_soft_shadows_on.png", rhitest::FlipRows(soft.data(), W, H), W, H);
        }
    }

    TEST_STEP("soft shadows: a point light's penumbra widens with the gap, as diameter x gap / (distance - gap)");
    if (SceneRenderer* shs = r->Scene3D()) {
        // The same wall (3 m wide across x, at z = 0), a point light 7 m up and 3 m in front of it with Soft Edges 1 (a
        // 0.32 m ball). The wall's +x edge throws the line x = 1.5 - 0.5 z on the floor behind it (z < 0); across that line
        // (along (1, 0.5), which is square to the light's rays there) the edge's width is measured at z = -0.5 and -2.5.
        Scene s{"pcss point"};
        AddLightFloor(s, 24.0f);
        GameObject* wall = s.CreateGameObject("Wall");
        wall->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        wall->transform->localScale = Vec3{3.0f, 5.0f, 0.1f};
        wall->transform->localPosition = Vec3{0, 2.5f, 0};
        GameObject* lamp = s.CreateGameObject("Lamp");
        Light* ll = lamp->AddComponent<Light>();
        ll->type = Light::Type::Point;
        ll->range = 40.0f; ll->intensity = 2.0f; ll->ambient = 0.1f;
        ll->shadowSoftness = 1.0f;
        const Vec3 lpos{0, 7.0f, 3.0f};
        lamp->transform->localPosition = lpos;
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const int W = 384, H = 384;
        const Vec3 eye{1.5f, 14.0f, -1.0f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{1.5f, 0, -1.001f}, Vec3{0, 0, -1});
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const SceneRenderer::ScreenSettings keep = shs->Screen();
        shs->Screen().softShadows = true;
        std::vector<std::uint8_t> soft = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = shs->LastStats();
        shs->Screen().softShadows = false;
        std::vector<std::uint8_t> hard = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        shs->Screen() = keep;
        ShadowsEnabled() = wasOn;
        const Vec3 lineDir = Vec3{-0.5f, 0, 1.0f}.Normalized();   // along the edge's line on the floor
        const Vec3 crossDir = Vec3{1.0f, 0, 0.5f}.Normalized();   // across it, away from the shadow
        const float zs[2] = {-0.5f, -2.5f};
        float wSoft[2], wHard[2], want[2], cSoft[2];
        for (int i = 0; i < 2; ++i) {
            const Vec3 f{1.5f - 0.5f * zs[i], 0.0f, zs[i]};
            const float dist = (lpos - f).Magnitude();
            const float gap = dist * (-zs[i]) / (lpos.z - zs[i]);   // where the ray to the lamp crosses the wall (z = 0)
            want[i] = 0.687f * shadowmath::PenumbraWidth(2.0f * shadowmath::LightSourceRadius(1.0f), dist, gap);
            const auto ps = shadowEdge(soft, vp, W, H, f, crossDir, lineDir), ph = shadowEdge(hard, vp, W, H, f, crossDir, lineDir);
            wSoft[i] = ps.first; cSoft[i] = ps.second; wHard[i] = ph.first;
            std::printf("  z %.1f (gap %.2f m of %.2f m): the edge's 10-90 %% width %.3f m soft (contrast %.0f), %.3f m without; the formula %.3f m\n",
                        zs[i], gap, dist, wSoft[i], cSoft[i], wHard[i], want[i]);
        }
        CHECK(st.softShadows && st.localShadowTiles >= 1);
        CHECK(cSoft[0] > 30.0f && cSoft[1] > 20.0f);
        // The filter's taps are placed on the disc square to the light's ray at the receiver and carried into the tile by
        // the map's own scale there (a cube face's texel is smaller off its axis), so the width follows the formula.
        std::printf("  width / formula at the larger gap: %.2f\n", wSoft[1] / std::max(want[1], 1e-6f));
        CHECK(wSoft[1] > 0.85f * want[1] && wSoft[1] < 1.2f * want[1]);
        CHECK(wSoft[1] > 1.8f * wSoft[0]);
        CHECK(wHard[1] < 0.7f * wSoft[1]);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_soft_point_off.png", rhitest::FlipRows(hard.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_soft_point_on.png", rhitest::FlipRows(soft.data(), W, H), W, H);
        }
    }

    TEST_STEP("contact shadows: a small object the shadow map leaves out still darkens the floor beside it");
    if (SceneRenderer* shs = r->Scene3D()) {
        // A 6 cm cube on the floor; the cascades leave out casters narrower than 1000 of their texels (SmallCasterTexels, set
        // high here so the map misses it, as a coarse cascade misses small detail: the near cascade's texel here is well
        // under a millimetre, so 40 texels still kept the cube's 10 cm bounding sphere). The shadow cache is off so the last
        // frame's statistics count the casters left out (a kept cascade counts none). The contact ray (0.4 m toward the sun,
        // through the depth picture) still finds it: the floor just behind it, away from the sun, is darker; open floor is not.
        Scene s{"contact"};
        AddLightFloor(s, 12.0f);
        GameObject* pebble = s.CreateGameObject("Pebble");
        auto* pr = pebble->AddComponent<MeshRenderer>();
        pr->mesh = Mesh::Cube(1.0f);
        pr->color = Color::FromBytes(200, 200, 200);
        pebble->transform->localScale = Vec3{0.06f, 0.06f, 0.06f};
        pebble->transform->localPosition = Vec3{0, 0.03f, 0};
        GameObject* sun = rtSun(s, 35.0f, 30.0f, 0.2f);
        sun->GetComponent<Light>()->ambient = 0.15f;
        s.renderSettings.skybox = false;
        s.renderSettings.post.ssao = true;   // the horizon pass the contact rays ride on
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const int W = 256, H = 256;
        const Vec3 eye{0.0f, 1.2f, 0.9f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const bool wasOn = ShadowsEnabled();
        const float smallWas = SceneRenderer::SmallCasterTexels();
        ShadowsEnabled() = true;
        SceneRenderer::SmallCasterTexels() = 1000.0f;
        const SceneRenderer::ScreenSettings keep = shs->Screen();
        shs->Screen().shadowCache = false;
        shs->Screen().aoHorizon = true;
        shs->Screen().ao = true;
        auto frames = [&](bool contact) {
            shs->Screen().contactShadows = contact;
            std::vector<std::uint8_t> px;
            for (int f = 0; f < 6; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            return px;
        };
        std::vector<std::uint8_t> off = frames(false);
        const SceneRenderer::Stats stOff = shs->LastStats();
        std::vector<std::uint8_t> on = frames(true);
        const SceneRenderer::Stats stOn = shs->LastStats();
        bool movedKept = false;   // editor speed round 3: a frame of the moved cube kept its distances (below)
        Vec3 away = SceneLight::Direction();
        away.y = 0.0f;
        away = away.Normalized();
        const Vec3 side = Vec3::Cross(Vec3{0, 1, 0}, away).Normalized();
        // The strip just behind a cube at `at` (5 cm past its far side, three points across it), away from the light along `dir`.
        auto strip = [&](const std::vector<std::uint8_t>& px, Vec3 at, Vec3 dir) {
            float sum = 0.0f;
            const Vec3 sd = Vec3::Cross(Vec3{0, 1, 0}, dir).Normalized();
            for (int k = -1; k <= 1; ++k) sum += Luma(px, rtScenePixel(vp, W, H, at + dir * 0.08f + sd * (0.015f * k))) / 3.0f;
            return sum;
        };
        // Just behind the cube, and open floor 1 m to the side.
        const Vec3 open = side * 1.0f;
        const float offB = strip(off, Vec3{0, 0, 0}, away), onB = strip(on, Vec3{0, 0, 0}, away);
        const float offO = Luma(off, rtScenePixel(vp, W, H, open)), onO = Luma(on, rtScenePixel(vp, W, H, open));
        std::printf("  small casters left out of the cascades: %u; behind the cube %.1f without contact shadows, %.1f with; open floor %.1f / %.1f;"
                    " marched: %d, in lit: %d\n", stOff.smallCastersSkipped, offB, onB, offO, onO, (int)stOn.screenContactShadows, (int)stOn.aoInLit);
        CHECK(stOff.smallCastersSkipped >= 1 && stOn.screenContactShadows && stOn.aoInLit && !stOff.screenContactShadows);
        CHECK(onB < offB - 15.0f);
        CHECK(std::fabs(onO - offO) < 3.0f);
        // No lag: the cube moved 0.3 m sideways for one frame. The contact shadow is behind it where it is now (drawn
        // before this frame's colour pass from this frame's distances), none where it stood a frame ago.
        // Round 8: the mean of four moves (each from 6 still frames): the first frame's strength depends on the frame's ray
        // jitter and the smoothing's 3 x 3 clamp (single moves measured 123 to 179 depending on the frame number, so one
        // move made the check depend on how many frames earlier steps drew).
        float nowB = 0.0f, wasB = 0.0f;
        std::vector<std::uint8_t> moved;
        for (int rep = 0; rep < 4; ++rep) {
            if (rep > 0) {
                pebble->transform->localPosition = Vec3{0, 0.03f, 0};
                s.Update(0.0f);
                for (int f = 0; f < 6; ++f) r->RenderScene(s, vp, eye, W, H, clear);
            }
            pebble->transform->localPosition = side * 0.3f + Vec3{0, 0.03f, 0};
            s.Update(0.0f);
            moved = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            movedKept = movedKept || shs->LastStats().distanceKept;
            nowB += strip(moved, side * 0.3f, away) * 0.25f;
            wasB += strip(moved, Vec3{0, 0, 0}, away) * 0.25f;
        }
        std::printf("  the cube moved 0.3 m (mean of 4): behind it now %.1f, behind where it was %.1f (open floor %.1f)\n", nowB, wasB, onO);
        CHECK(nowB < onO - 15.0f);
        CHECK(nowB < onO - 30.0f);   // round 7: with the contact shadows' own smoothing, most of the new shadow on its first frame
        CHECK(wasB > onO - 6.0f);
        CHECK(!movedKept);   // the moved cube's frame drew the distances again
        pebble->transform->localPosition = Vec3{0, 0.03f, 0};
        // Round 7: the contact shadows' own temporal smoothing. Without TAA, a still scene's contact shadow changes from frame
        // to frame (each frame's rays start at another step offset); with the smoothing (last frame's picture read where the
        // point was, clamped to this frame's neighbourhood) the mean change of a pixel around the cube falls. The moved cube
        // above ran with it on: no lag either way.
        {
            const AntiAliasing aaKeep = shs->Screen().antiAliasing;
            const float histKeep = shs->Screen().contactHistory;
            const bool aoKeep = shs->Screen().ao;
            shs->Screen().antiAliasing = AntiAliasing::Off;
            shs->Screen().ao = false;   // (the horizon AO turns every frame too: only the contact shadows' change is measured)
            s.Update(0.0f);
            auto flicker = [&](float history, bool* smoothed) {
                shs->Screen().contactHistory = history;
                std::vector<std::uint8_t> prev;
                double sum = 0.0;
                int n = 0;
                const std::size_t c = rtScenePixel(vp, W, H, away * 0.05f);
                const int cx = (int)((c / 4) % (std::size_t)W), cy = (int)((c / 4) / (std::size_t)W);
                for (int f = 0; f < 10; ++f) {
                    std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
                    if (f >= 4)
                        for (int y = std::max(cy - 24, 0); y <= std::min(cy + 24, H - 1); ++y)
                            for (int x = std::max(cx - 24, 0); x <= std::min(cx + 24, W - 1); ++x) {
                                const std::size_t i = ((std::size_t)y * W + x) * 4;
                                sum += std::fabs(Luma(px, i) - Luma(prev, i));
                                ++n;
                            }
                    prev = std::move(px);
                }
                *smoothed = shs->LastStats().contactHistory;
                return sum / std::max(n, 1);
            };
            bool sm0 = false, sm1 = false;
            const double raw = flicker(0.0f, &sm0), smooth = flicker(0.8f, &sm1);
            std::printf("  without TAA, a still scene: the mean change of a pixel around the cube from frame to frame %.3f without the"
                        " contact shadows' smoothing, %.3f with it (smoothed %d / %d)\n", raw, smooth, (int)sm0, (int)sm1);
            CHECK(!sm0 && sm1);
            CHECK(raw > 0.05);              // (there is flicker to remove)
            CHECK(smooth < raw * 0.6);
            shs->Screen().antiAliasing = aaKeep;
            shs->Screen().contactHistory = histKeep;
            shs->Screen().ao = aoKeep;
        }
        // A point light's contact shadow: the sun off, a lamp 1.5 m to the side and 0.6 m up; the cube casts no shadow-map
        // shadow (MeshRenderer::castShadows off), so only the contact ray toward the lamp can darken the floor behind it.
        {
            Light* sl = sun->GetComponent<Light>();
            const float sunI = sl->intensity;
            sl->intensity = 0.0f;
            pr->castShadows = false;
            GameObject* lamp = s.CreateGameObject("Lamp");
            Light* ll = lamp->AddComponent<Light>();
            ll->type = Light::Type::Point;
            ll->range = 8.0f; ll->intensity = 3.0f; ll->ambient = 0.0f;
            const Vec3 lampAt{-1.5f, 0.6f, -0.3f};
            lamp->transform->localPosition = lampAt;
            s.Update(0.0f);
            ApplySceneLight(s);
            const std::vector<std::uint8_t> lOff = frames(false);
            const std::vector<std::uint8_t> lOn = frames(true);
            const SceneRenderer::Stats stL = shs->LastStats();
            Vec3 fromLamp = Vec3{0, 0, 0} - Vec3{lampAt.x, 0.0f, lampAt.z};
            fromLamp = fromLamp.Normalized();
            const float bOff = strip(lOff, Vec3{0, 0, 0}, fromLamp), bOn = strip(lOn, Vec3{0, 0, 0}, fromLamp);
            const Vec3 open2 = Vec3::Cross(Vec3{0, 1, 0}, fromLamp).Normalized() * 0.5f;
            const float oOff = Luma(lOff, rtScenePixel(vp, W, H, open2)), oOn = Luma(lOn, rtScenePixel(vp, W, H, open2));
            std::printf("  a point lamp: behind the cube %.1f without contact shadows, %.1f with; open floor %.1f / %.1f; local lights"
                        " with contact shadows %u\n", bOff, bOn, oOff, oOn, stL.contactLights);
            CHECK(stL.contactLights == 1 && stL.screenContactShadows);
            CHECK(bOn < bOff - 15.0f);
            CHECK(std::fabs(oOn - oOff) < 3.0f);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_gl_contact_lamp_off.png", rhitest::FlipRows(lOff.data(), W, H), W, H);
                rhitest::SaveUpright(std::string(shots) + "/okr_gl_contact_lamp_on.png", rhitest::FlipRows(lOn.data(), W, H), W, H);
            }
            sl->intensity = sunI;
            // Round 8: six lamps on a ring around the cube (1.5 m out, 0.6 m up, 60 degrees apart), none casting a map
            // shadow from it. Behind the cube, away from each lamp, its own contact shadow darkens the floor: with the
            // packed RGBA32F picture all six; with two lamps (the RGBA8 layout, as before round 8) only the two picked.
            sl->intensity = 0.0f;
            lamp->active = false;
            std::vector<GameObject*> ring;
            std::vector<Vec3> ringAt;
            for (int k = 0; k < 6; ++k) {
                const float a = (float)k * 1.04719755f + 0.2f;
                GameObject* g = s.CreateGameObject("RingLamp");
                Light* rl = g->AddComponent<Light>();
                rl->type = Light::Type::Point;
                rl->range = 8.0f; rl->intensity = 0.9f; rl->ambient = 0.0f;
                const Vec3 at{std::cos(a) * 1.5f, 0.6f, std::sin(a) * 1.5f};
                g->transform->localPosition = at;
                ring.push_back(g); ringAt.push_back(at);
            }
            s.Update(0.0f);
            ApplySceneLight(s);
            auto behindEach = [&](int lamps, bool contact, SceneRenderer::Stats* st) {
                shs->Screen().contactLamps = lamps;
                const std::vector<std::uint8_t> px = frames(contact);
                if (st) *st = shs->LastStats();
                std::vector<float> out;
                for (const Vec3& at : ringAt) {
                    Vec3 d = Vec3{0, 0, 0} - Vec3{at.x, 0.0f, at.z};
                    out.push_back(strip(px, Vec3{0, 0, 0}, d.Normalized()));
                }
                return out;
            };
            SceneRenderer::Stats st6{}, st2{};
            const std::vector<float> none = behindEach(6, false, nullptr);
            const std::vector<float> six = behindEach(6, true, &st6);
            const std::vector<float> two = behindEach(2, true, &st2);
            int dark6 = 0, dark2 = 0;
            std::printf("  six lamps: behind the cube away from each, without / six / two contact shadows:");
            for (int k = 0; k < 6; ++k) {
                std::printf(" %.1f/%.1f/%.1f", none[(std::size_t)k], six[(std::size_t)k], two[(std::size_t)k]);
                // Each lamp is a sixth of the light there: its contact shadow takes about that much (8 grey levels is under
                // half of it on llvmpipe; WARP may round the packed values' light a little differently).
                dark6 += six[(std::size_t)k] < none[(std::size_t)k] - 8.0f;
                dark2 += two[(std::size_t)k] < none[(std::size_t)k] - 8.0f;
            }
            std::printf("\n  darkened: %d of 6 with six lamps (packed %d, lamps %u), %d with two (packed %d, lamps %u)\n", dark6,
                        (int)st6.contactPacked, st6.contactLights, dark2, (int)st2.contactPacked, st2.contactLights);
            CHECK(st6.contactPacked && st6.contactLights == 6);
            CHECK(!st2.contactPacked && st2.contactLights == 2);
            CHECK(dark6 == 6);
            CHECK(dark2 <= 3);
            if (shots) {
                shs->Screen().contactLamps = 6;
                shs->Screen().contactShadows = true;
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 6; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, 512, 512, clear), 512, 512);
                rhitest::SaveUpright(std::string(shots) + "/okr_r8_contact_six_lamps.png", rhitest::FlipRows(px.data(), 512, 512), 512, 512);
                shs->Screen().contactLamps = 2;
                for (int f = 0; f < 6; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, 512, 512, clear), 512, 512);
                rhitest::SaveUpright(std::string(shots) + "/okr_r8_contact_two_lamps.png", rhitest::FlipRows(px.data(), 512, 512), 512, 512);
            }
            for (GameObject* g : ring) g->active = false;
            lamp->active = true;
            sl->intensity = sunI;
        }
        // Editor speed round 3: a still frame keeps last frame's full-size distances (OpaqueDistanceKey); a moved object or
        // camera draws them again (the moved cube above: movedKept). Last in this step, so the frame counts above stay.
        shs->Screen().contactShadows = true;
        for (int f = 0; f < 2; ++f) r->RenderScene(s, vp, eye, W, H, clear);
        const bool settledKept = shs->LastStats().distanceKept;
        r->RenderScene(s, Mat4::Perspective(40.0f, 1.0f, 0.05f, 50.0f) * Mat4::LookAt(eye + Vec3{0.05f, 0, 0}, Vec3{0, 0, 0}, Vec3{0, 1, 0}),
                       eye + Vec3{0.05f, 0, 0}, W, H, clear);
        const bool camMovedKept = shs->LastStats().distanceKept;
        r->RenderScene(s, vp, eye, W, H, clear);
        const bool backKept = shs->LastStats().distanceKept;
        r->RenderScene(s, vp, eye, W, H, clear);
        const bool stillKept = shs->LastStats().distanceKept;
        std::printf("  distances kept: still %d, camera moved %d, back %d, still again %d\n", (int)settledKept, (int)camMovedKept,
                    (int)backKept, (int)stillKept);
        CHECK(settledKept && !camMovedKept && !backKept && stillKept);
        shs->Screen() = keep;
        SceneRenderer::SmallCasterTexels() = smallWas;
        ShadowsEnabled() = wasOn;
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_contact_off.png", rhitest::FlipRows(off.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_contact_on.png", rhitest::FlipRows(on.data(), W, H), W, H);
        }
    }

    TEST_STEP("stable cascades: moving the camera by less than a shadow texel changes no pixel of a still scene");
    if (r->Scene3D()) {
        // A big floor (the cascades follow the camera, not the scene's box) with posts and boxes, seen straight down by an
        // orthographic camera 4 m across at 256 pixels: one pixel is 1/64 m exactly. The camera moves one pixel sideways;
        // the cascade's texel is bigger than that (256 texels across). Where the shadows' grid is tied to the world
        // (shadowmath::CascadeSnapShift) the picture is the same picture moved by one pixel. Hard edges (softness 0) so the
        // per-pixel turn of the filter does not enter; one cascade, compared inside its inner part (the last 18 % fades).
        Scene s{"stable"};
        AddLightFloor(s, 200.0f);
        for (int i = 0; i < 6; ++i) {
            GameObject* p = s.CreateGameObject("Post");
            p->AddComponent<MeshRenderer>()->mesh = i % 2 ? Mesh::Cube(1.0f) : Mesh::Sphere(0.5f, 16, 12);
            p->transform->localScale = Vec3{0.25f + 0.1f * i, 0.4f + 0.3f * i, 0.25f + 0.05f * i};
            p->transform->localPosition = Vec3{-1.2f + 0.5f * i, 0.2f + 0.15f * i, (i % 3 - 1) * 0.7f};
            p->transform->localRotation = Quat::Euler(0.0f, 17.0f * i, 0.0f);
        }
        rtSun(s, 50.0f, 30.0f, 0.0f);
        s.renderSettings.skybox = false;
        s.renderSettings.post.ssao = false;   // nothing that changes from frame to frame
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const int W = 256, H = 256;
        const float px = 1.0f / 64.0f;
        const bool wasOn = ShadowsEnabled();
        const float softWas = ShadowSoftness();
        const int resWas = ShadowMapResolution(), casWas = ShadowCascades();
        ShadowsEnabled() = true;
        ShadowSoftness() = 0.0f;
        ShadowMapResolution() = 256;
        ShadowCascades() = 1;
        auto shot = [&](float dx) {
            const Vec3 eye{0.25f + dx, 20.0f, 0.25f};
            const Mat4 vp = Mat4::Ortho(-2.0f, 2.0f, -2.0f, 2.0f, 0.1f, 60.0f) * Mat4::LookAt(eye, eye - Vec3{0, 20.0f, 0}, Vec3{0, 0, -1});
            r->RenderScene(s, vp, eye, W, H, clear);
            return rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        };
        const std::vector<std::uint8_t> a = shot(0.0f), b = shot(px);
        ShadowPlan plan;
        {
            const Vec3 eye{0.25f, 20.0f, 0.25f};
            const Mat4 vp = Mat4::Ortho(-2.0f, 2.0f, -2.0f, 2.0f, 0.1f, 60.0f) * Mat4::LookAt(eye, eye - Vec3{0, 20.0f, 0}, Vec3{0, 0, -1});
            PlanShadows(s, vp, eye, plan);
        }
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        ShadowsEnabled() = wasOn;
        ShadowSoftness() = softWas;
        ShadowMapResolution() = resWas;
        ShadowCascades() = casWas;
        // b's pixel x shows what a's pixel x + 1 showed (or x - 1: whichever matches; the check is that one does).
        auto compare = [&](int shift, int* worst, int* off) {
            double sum = 0.0; int n = 0; *worst = 0; *off = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float wx = (x + 0.5f) / W * 4.0f - 2.0f, wy = (y + 0.5f) / H * 4.0f - 2.0f;
                    if (wx * wx + wy * wy > 1.6f * 1.6f) continue;   // inside the cascade's inner part
                    const int xa = x + shift;
                    if (xa < 0 || xa >= W) continue;
                    for (int k = 0; k < 3; ++k) {
                        const int d = std::abs((int)a[((std::size_t)y * W + xa) * 4 + k] - (int)b[((std::size_t)y * W + x) * 4 + k]);
                        sum += d; *worst = std::max(*worst, d);
                        *off += d > 3;
                    }
                    ++n;
                }
            return n ? sum / (3.0 * n) : 255.0;
        };
        int w1, o1, w2, o2, w0, o0;
        const double m1 = compare(1, &w1, &o1), m2 = compare(-1, &w2, &o2), m0 = compare(0, &w0, &o0);
        const bool firstMatches = m1 <= m2;
        const double m = firstMatches ? m1 : m2;
        const int worst = firstMatches ? w1 : w2, off = firstMatches ? o1 : o2;
        std::printf("  cascade texel %.4f m, the camera moved %.4f m: moved picture against the first, mean %.3f, worst %d, %d values off by"
                    " more than 3 (not moved back: mean %.2f); cascades %u\n", plan.cascades ? plan.cascade[0].texelWorld : 0.0f, px, m, worst,
                    off, m0, st.cascades);
        CHECK(plan.cascades == 1 && plan.cascade[0].texelWorld > px);
        CHECK(st.cascades == 1);
        CHECK(m0 > 0.5);                 // the scene is not flat: an unshifted comparison does differ
        CHECK(m < 0.05 && worst <= 3);   // shifted back by the pixel, the shadows are where they were
    }

    TEST_STEP("shadow cache: nothing moved, no shadow view is drawn again; one box moved, only the views it is in");
    if (SceneRenderer* shs = r->Scene3D()) {
        // The sun's cascades and a point lamp's six faces. Box A is beside the lamp on +x (the +X face), box B on -x.
        Scene s{"cache"};
        AddLightFloor(s, 20.0f);
        GameObject* boxA = s.CreateGameObject("A");
        boxA->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        boxA->transform->localScale = Vec3{0.4f, 0.4f, 0.4f};
        boxA->transform->localPosition = Vec3{2.5f, 1.4f, 0.0f};
        GameObject* boxB = s.CreateGameObject("B");
        boxB->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        boxB->transform->localScale = Vec3{0.4f, 0.4f, 0.4f};
        boxB->transform->localPosition = Vec3{-2.5f, 1.4f, 0.0f};
        rtSun(s, 55.0f, 30.0f, 0.3f);
        GameObject* lamp = s.CreateGameObject("Lamp");
        Light* ll = lamp->AddComponent<Light>();
        ll->type = Light::Type::Point;
        ll->range = 12.0f; ll->intensity = 1.5f;
        lamp->transform->localPosition = Vec3{0, 1.5f, 0};
        s.renderSettings.skybox = false;
        s.renderSettings.post.ssao = false;   // nothing that changes from frame to frame
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const int W = 192, H = 144;
        const Vec3 eye{0, 6.0f, 7.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const SceneRenderer::ScreenSettings keep = shs->Screen();
        shs->Screen().shadowCache = true;
        auto frame = [&]() { return rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H); };
        const std::vector<std::uint8_t> f1 = frame();
        const SceneRenderer::Stats s1 = shs->LastStats();
        const auto t0 = std::chrono::steady_clock::now();
        const std::vector<std::uint8_t> f2 = frame();
        const double msCached = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const SceneRenderer::Stats s2 = shs->LastStats();
        boxA->transform->localPosition = Vec3{2.5f, 1.4f, 0.3f};
        s.Update(0.0f);
        const std::vector<std::uint8_t> f3 = frame();
        const SceneRenderer::Stats s3 = shs->LastStats();
        shs->Screen().shadowCache = false;
        const auto t1 = std::chrono::steady_clock::now();
        const std::vector<std::uint8_t> f4 = frame();   // the same scene, every view drawn
        const double msAll = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        const SceneRenderer::Stats s4 = shs->LastStats();
        shs->Screen() = keep;
        ShadowsEnabled() = wasOn;
        // Which local tile is which face: the plan's first tile for the lamp, the faces in the order +X -X +Y -Y +Z -Z.
        ShadowPlan plan;
        PlanShadows(s, vp, eye, plan, 8192, ShadowPlan::kMaxLocalGrid);
        const int first = plan.local.empty() ? 0 : plan.local[0].firstTile;
        int big12 = 0, big34 = 0;
        const double d12 = MeanAbs(f1, f2, &big12), d34 = MeanAbs(f3, f4, &big34);
        std::printf("  frame 1: drawn %u, kept %u (%u draws); frame 2 (still): drawn %u, kept %u (%u shadow draws); box A moved: drawn %u"
                    " (cascades 0x%x, tiles 0x%llx), kept %u; cache off: drawn %u\n", s1.shadowViewsDrawn, s1.shadowViewsCached, s1.shadowDraws,
                    s2.shadowViewsDrawn, s2.shadowViewsCached, s2.shadowDraws, s3.shadowViewsDrawn, s3.cascadesDrawn,
                    (unsigned long long)s3.localTilesDrawn, s3.shadowViewsCached, s4.shadowViewsDrawn);
        std::printf("  pictures: still frame against the first, mean %.3f (%d off by > 40); after the move, cached against all drawn, mean %.3f"
                    " (%d); %.1f ms a frame kept, %.1f ms all drawn (llvmpipe, one frame each)\n", d12, big12, d34, big34, msCached, msAll);
        const std::uint32_t views = s1.cascades + 6u;
        CHECK(s1.localShadowTiles == 6 && s1.shadowViewsDrawn == views);
        CHECK(s2.shadowViewsDrawn == 0 && s2.shadowViewsCached == views && s2.shadowDraws == 0);
        CHECK(((s3.localTilesDrawn >> (first + 0)) & 1u) == 1u);   // +X: box A is there
        CHECK(((s3.localTilesDrawn >> (first + 1)) & 1u) == 0u);   // -X: only box B, which did not move
        CHECK(s3.shadowViewsDrawn >= 2 && s3.shadowViewsDrawn < views && s3.shadowViewsCached >= 1);
        CHECK(s4.shadowViewsDrawn == views && s4.shadowViewsCached == 0);
        CHECK(d12 == 0.0 && big12 == 0);
        CHECK(d34 < 0.05 && big34 == 0);
    }

    SceneRenderer::RayTracing() = rtDefault;

    TEST_STEP("ray tracing: the GPU's walk of the hierarchy finds what the CPU's walk finds");
    if (Device* dev = r->GetDevice()) {
        ShaderTarget target;
        std::string src;
        if (!dev->GetComputeCaps().compute || !ShaderTargetFor(dev->GetCaps().backend, target) || !EngineShaderSource("raytrace", src)) {
            std::printf("  (no compute here: not run)\n");
        } else {
            // 40 objects of three meshes, turned and scaled; one camera ray per pixel on the GPU (raytrace.okayshader
            // MODE 2), the same rays walked on the CPU (RayScene::Trace, the same layout).
            Mesh sphere = Mesh::Sphere(0.7f, 14, 10), cube = Mesh::Cube(1.0f), cyl = Mesh::Cylinder(0.4f, 1.5f, 12);
            RayScene rs;
            rs.Begin();
            std::uint32_t seed = 99u;
            auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
            for (int i = 0; i < 40; ++i) {
                const Mesh& m = i % 3 == 0 ? sphere : i % 3 == 1 ? cube : cyl;
                const Mat4 model = Mat4::TRS(Vec3{rnd() * 12.0f - 6.0f, rnd() * 6.0f - 3.0f, rnd() * 10.0f - 8.0f},
                                             Quat::Euler(rnd() * 360.0f, rnd() * 360.0f, rnd() * 360.0f),
                                             Vec3{0.6f + rnd(), 0.6f + rnd(), 0.6f + rnd()});
                rs.Add(m, model, RayMaterial{});
            }
            CHECK(rs.Commit(1000000));
            oshader::ProgramOptions po;
            po.defines = {{"MODE", 2.0f}};
            po.spirv = target == ShaderTarget::Spirv;
            const ProgramBinaries b = BuildProgram(src, po, target, "raytrace.okayshader (MODE 2)");
            if (!b.ok) std::printf("  %s\n", b.error.c_str());
            CHECK(b.ok);
            const ProgramHandle prog = b.ok ? dev->CreateProgram(ToProgramDesc(b)) : ProgramHandle{};
            CHECK(prog.Valid());
            if (prog.Valid()) {
                const int W = 96, H = 72;
                const Vec3 eye{0, 1, 9};
                const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, -2}, Vec3{0, 1, 0});
                const Mat4 inv = vp.Inverse();
                const ComputeBufferHandle buf = dev->CreateComputeBuffer(rs.Records(), rs.Data().data());
                const float quad[18] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
                VertexLayout vl; vl.Add(Attrib::Position, 3);
                const VertexBufferHandle vb = dev->CreateVertexBuffer(vl, quad, 6);
                RenderTargetDesc td; td.width = W; td.height = H; td.depth = false; td.readBack = true;
                const RenderTargetHandle rt = dev->CreateRenderTarget(td);
                ViewDesc v; v.target = rt; v.width = W; v.height = H; v.clearColor = true;
                dev->SetView(202, v);
                const float scale = 20.0f;
                const float sceneU[4] = {(float)rs.TopRoot(), (float)rs.TopEnd(), 1000.0f, scale};
                dev->SetUniform(dev->FindUniform(prog, "u_rtInvViewProj"), inv.m);
                dev->SetUniform(dev->FindUniform(prog, "u_rtScene"), sceneU);
                const float zero[4] = {0, 0, 0, 0};
                dev->SetUniform(dev->FindUniform(prog, "u_rtSun"), zero);
                for (const oshader::ProgramBuffer& pb : b.info.buffers)
                    if (pb.name == "rtScene" && pb.stage >= 0) dev->SetComputeBuffer((std::uint8_t)pb.stage, buf, BufferAccess::Read);
                dev->SetVertexBuffer(vb);
                RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
                dev->SetState(st);
                dev->Submit(202, prog);
                std::vector<std::uint8_t> px((std::size_t)W * H * 4, 0);
                CHECK(dev->ReadRenderTarget(rt, px.data()));
                int gpuHits = 0, cpuHits = 0, hitDiff = 0, instDiff = 0, tDiff = 0, cpuMaxSteps = 0;
                double gpuSteps = 0.0;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        const std::uint8_t* q = &px[((std::size_t)y * W + x) * 4];
                        const float nx = (x + 0.5f) / W * 2.0f - 1.0f, ny = 1.0f - (y + 0.5f) / H * 2.0f;
                        const Vec4 a = inv * Vec4{nx, ny, -1.0f, 1.0f}, c = inv * Vec4{nx, ny, 1.0f, 1.0f};
                        const Vec3 o{a.x / a.w, a.y / a.w, a.z / a.w};
                        const Vec3 d = (Vec3{c.x / c.w, c.y / c.w, c.z / c.w} - o).Normalized();
                        RayHit h;
                        int steps = 0;
                        const bool cpu = rs.Trace(o, d, 1000.0f, false, h, 0, 4096, &steps);
                        cpuMaxSteps = std::max(cpuMaxSteps, steps);
                        const bool gpu = q[3] > 127;
                        gpuHits += gpu; cpuHits += cpu;
                        gpuSteps += q[2] / 255.0 * 4096.0;
                        if (gpu != cpu) { ++hitDiff; continue; }
                        if (!gpu) continue;
                        if (q[1] != h.instance + 1) ++instDiff;
                        if (std::fabs(q[0] / 255.0f * scale - std::min(h.t, scale)) > scale / 255.0f + 0.01f) ++tDiff;
                    }
                std::printf("  %d x %d rays: GPU hits %d, CPU hits %d; hit or miss differs at %d, the object at %d, the distance at %d;"
                            " GPU steps per ray %.1f (CPU at most %d of 4096)\n",
                            W, H, gpuHits, cpuHits, hitDiff, instDiff, tDiff, gpuSteps / (W * H), cpuMaxSteps);
                CHECK(cpuHits > W * H / 10);
                CHECK(hitDiff <= W * H / 500);   // a ray grazing an edge may round either way on the two
                CHECK(instDiff <= W * H / 500 && tDiff <= W * H / 500);
                if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_camera.png", rhitest::FlipRows(px.data(), W, H), W, H);
                dev->SetView(202, ViewDesc{});
                dev->Destroy(rt); dev->Destroy(vb); dev->Destroy(buf); dev->Destroy(prog);
            }
        }
    }

    TEST_STEP("ray tracing: sun shadows match the shadow map's on a simple scene");
    {
        Scene s{"rt shadow"};
        AddLightFloor(s, 14.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 1.2f, 0};
        GameObject* sph = s.CreateGameObject("Ball");
        sph->AddComponent<MeshRenderer>()->mesh = Mesh::Sphere(0.6f, 24, 16);
        sph->transform->localPosition = Vec3{-2.5f, 0.6f, 1.0f};
        rtSun(s, 60.0f, 30.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 8, 8};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::RayTracing() = true;
        std::vector<std::uint8_t> rtPx = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> mapPx = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        // The cost, roughly (llvmpipe: the "GPU" is the CPU): five frames of each after one to settle.
        auto timeFrames = [&](bool traced) {
            SceneRenderer::RayTracing() = traced;
            ShadowsEnabled() = true;
            r->RenderScene(s, vp, eye, W, H, clear);
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 5; ++k) r->RenderScene(s, vp, eye, W, H, clear);
            ShadowsEnabled() = wasOn;
            SceneRenderer::RayTracing() = true;
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
        };
        const double msTraced = timeFrames(true), msMaps = timeFrames(false);
        std::printf("  %d x %d, OpenGL here: %.1f ms per frame traced, %.1f ms with the shadow maps\n", W, H, msTraced, msMaps);
        int big = 0;
        const double mean = MeanAbs(rtPx, mapPx, &big);
        // The shadow of the box on the floor: under it toward away from the sun.
        const Vec3 toSun = SceneLight::Direction() * -1.0f;
        const Vec3 shade = Vec3{0, 1.2f, 0} - toSun * (1.2f / std::max(toSun.y, 0.1f));
        const float rtShade = Luma(rtPx, rtScenePixel(vp, W, H, shade)), mapShade = Luma(mapPx, rtScenePixel(vp, W, H, shade));
        const float rtOpen = Luma(rtPx, rtScenePixel(vp, W, H, Vec3{4.5f, 0, 3.5f})), mapOpen = Luma(mapPx, rtScenePixel(vp, W, H, Vec3{4.5f, 0, 3.5f}));
        std::printf("  traced: %s, %u objects, %llu triangles, cascades %u (shadow maps: cascades %u); in the box's shadow %.1f"
                    " against %.1f, open floor %.1f against %.1f; mean difference %.2f, pixels off by more than 40: %d of %d\n",
                    st.rayTraced ? "yes" : "no", st.rtInstances, (unsigned long long)st.rtTriangles, st.cascades, st2.cascades,
                    rtShade, mapShade, rtOpen, mapOpen, mean, big, W * H);
        CHECK(st.rayTraced && st.cascades == 0 && st.rtInstances == 3);
        CHECK(!st2.rayTraced && st2.cascades >= 1);
        CHECK(rtShade < rtOpen - 25.0f);
        CHECK(std::fabs(rtShade - mapShade) < 20.0f && std::fabs(rtOpen - mapOpen) < 6.0f);
        CHECK(mean < 4.0 && big <= W * H / 50);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_shadow.png", rhitest::FlipRows(rtPx.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_shadow_maps.png", rhitest::FlipRows(mapPx.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing: soft shadows are hard where the caster touches and softer away from it");
    {
        // A tall thin post on the floor, the sun low from one side with wide Soft Edges, seen from straight above: across
        // the post's shadow, the edge's blur (10 % to 90 % of the way from open floor to full shadow) is measured near the
        // post's foot and near the far end of the shadow.
        Scene s{"rt penumbra"};
        AddLightFloor(s, 20.0f);
        GameObject* post = s.CreateGameObject("Post");
        post->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        post->transform->localScale = Vec3{0.3f, 5.0f, 0.3f};
        post->transform->localPosition = Vec3{-3.0f, 2.5f, 0};
        GameObject* sunGo = rtSun(s, 40.0f, 0.0f, 1.0f);
        s.renderSettings.skybox = false;
        const int W = 256, H = 256;
        const Vec3 eye{0.5f, 14, 0.001f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0.5f, 0, 0}, Vec3{0, 0, -1});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        // The shadow runs from the foot away from the sun along the floor.
        Vec3 away = SceneLight::Direction();
        away.y = 0.0f;
        away = away.Normalized();
        const Vec3 side = Vec3::Cross(Vec3{0, 1, 0}, away).Normalized();
        const Vec3 foot{-3.0f, 0, 0};
        auto blur = [&](float along) {   // metres of the 10-90 % edge across the shadow at `along` from the foot
            std::vector<float> l;
            for (int k = 0; k <= 160; ++k) l.push_back(Luma(px, rtScenePixel(vp, W, H, foot + away * along + side * (-2.0f + k * 0.025f))));
            float lo = 255.0f, hi = 0.0f;
            for (float v : l) { lo = std::min(lo, v); hi = std::max(hi, v); }
            const float a = lo + 0.1f * (hi - lo), b = lo + 0.9f * (hi - lo);
            // The edge on the side of +side: from the darkest sample outward.
            std::size_t c = 0;
            for (std::size_t k = 0; k < l.size(); ++k) if (l[k] < l[c]) c = k;
            std::size_t k10 = c, k90 = c;
            while (k10 + 1 < l.size() && l[k10] < a) ++k10;
            while (k90 + 1 < l.size() && l[k90] < b) ++k90;
            return std::make_pair((float)(k90 - k10) * 0.025f, hi - lo);
        };
        const auto nearB = blur(0.6f), farB = blur(4.8f);
        std::printf("  traced %s; the edge's blur near the foot %.3f m (contrast %.0f), 4.8 m along the shadow %.3f m (contrast %.0f)\n",
                    st.rayTraced ? "yes" : "no", nearB.first, nearB.second, farB.first, farB.second);
        CHECK(st.rayTraced);
        CHECK(nearB.second > 40.0f && farB.second > 20.0f);
        CHECK(nearB.first <= 0.2f);
        CHECK(farB.first >= nearB.first * 2.0f && farB.first >= 0.15f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_penumbra.png", rhitest::FlipRows(px.data(), W, H), W, H);
        (void)sunGo;
    }

    TEST_STEP("ray tracing: a mirror floor reflects an object that is off screen");
    {
        Scene s{"rt mirror"};
        GameObject* floor = s.CreateGameObject("Mirror");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(230, 230, 230);
        fr->metallic = 1.0f;
        fr->specular = 1.0f;
        fr->shininess = 2000.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{30, 0.2f, 30};
        GameObject* box = s.CreateGameObject("Red");
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f);
        br->color = Color::FromBytes(230, 20, 20);
        box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
        box->transform->localPosition = Vec3{0, 3.5f, -1.0f};   // above the camera's view: never on screen
        rtSun(s, 50.0f, 20.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        // Where the floor reflects the box: the mirror point between the eye and the box's centre's image below the floor.
        const Vec3 image{0, -3.5f, -1.0f};
        const float tt = eye.y / (eye.y - image.y);
        const Vec3 onFloor = eye + (image - eye) * tt;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracing() = true;
        // The reddest pixel within 8 pixels of where the box's centre is mirrored (the box's underside: lit by the
        // ambient only, so a dim red).
        std::size_t at = rtScenePixel(vp, W, H, onFloor);
        {
            const int cx = (int)((at / 4) % (std::size_t)W), cy = (int)((at / 4) / (std::size_t)W);
            int bestRed = -1000;
            for (int y = std::max(cy - 8, 0); y <= std::min(cy + 8, H - 1); ++y)
                for (int x = std::max(cx - 8, 0); x <= std::min(cx + 8, W - 1); ++x) {
                    const std::size_t q = ((std::size_t)y * W + x) * 4;
                    const int red = (int)on[q] - std::max((int)on[q + 1], (int)on[q + 2]);
                    if (red > bestRed) { bestRed = red; at = q; }
                }
        }
        const Vec4 boxClip = vp * Vec4{Vec3{0, 2.5f, -1.0f}, 1.0f};
        std::printf("  traced %s, reflectors %u, items in the colour pass %u (the box is a shadow caster; not on screen); the box's lowest edge at clip y %.2f (above the view);"
                    " the floor at the reflection: %d %d %d traced, %d %d %d without\n",
                    st.rayTraced ? "yes" : "no", st.rtReflectors, st.items, boxClip.y / boxClip.w,
                    on[at], on[at + 1], on[at + 2], off[at], off[at + 1], off[at + 2]);
        CHECK(st.rayTraced && st.rtReflectors == 1);
        CHECK(boxClip.y / boxClip.w > 1.0f);
        CHECK(on[at] >= on[at + 1] + 20 && on[at] >= on[at + 2] + 20);   // red in the mirror (its underside: ambient light only)
        CHECK(std::abs((int)off[at] - (int)off[at + 1]) < 20);           // without the rays: the plain environment
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_mirror.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_mirror_off.png", rhitest::FlipRows(off.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing: ambient occlusion darkens the floor where a box meets it");
    {
        Scene s{"rt occlusion"};
        AddLightFloor(s, 12.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 0.5f, 0};
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.2f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        sun->GetComponent<Light>()->intensity = 0.2f;   // mostly ambient light
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 5, 5};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const float keep = SceneRenderer::RayTracedOcclusion();
        std::vector<std::uint8_t> ao, noAo;
        for (int k = 0; k < 6; ++k) ao = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);   // (the history settles)
        SceneRenderer::RayTracedOcclusion() = 0.0f;
        for (int k = 0; k < 6; ++k) noAo = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracedOcclusion() = keep;
        const std::size_t nearBox = rtScenePixel(vp, W, H, Vec3{0.62f, 0, 0}), open = rtScenePixel(vp, W, H, Vec3{3.5f, 0, 0});
        std::printf("  floor beside the box %.1f with occlusion, %.1f without; open floor %.1f and %.1f\n",
                    Luma(ao, nearBox), Luma(noAo, nearBox), Luma(ao, open), Luma(noAo, open));
        CHECK(Luma(ao, nearBox) < Luma(noAo, nearBox) - 6.0f);   // (3 x 3 and history: a little softer than one 5 x 5 frame)
        CHECK(std::fabs(Luma(ao, open) - Luma(noAo, open)) < 4.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_occlusion.png", rhitest::FlipRows(ao.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: copies of one mesh trace in one instanced draw");
    {
        Scene s{"rt instanced"};
        AddLightFloor(s, 30.0f);
        for (int i = 0; i < 400; ++i) {
            GameObject* g = s.CreateGameObject("Crate");
            g->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(0.4f);
            g->transform->localPosition = Vec3{(i % 20) * 0.9f - 9.0f, 0.2f + (i % 3) * 0.3f, (i / 20) * 0.9f - 9.0f};
        }
        rtSun(s, 55.0f, 25.0f, 0.3f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 12, 12};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        // Against the shadow maps without the traced occlusion (which darkens between the crates on purpose).
        const float keepAo = SceneRenderer::RayTracedOcclusion();
        SceneRenderer::RayTracedOcclusion() = 0.0f;
        std::vector<std::uint8_t> noAo = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracedOcclusion() = keepAo;
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> maps = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        int big = 0;
        const double mean = MeanAbs(noAo, maps, &big);
        std::printf("  traced %s: %u visible items, %u trace-pass draws (%u instanced); without the occlusion against the"
                    " shadow maps: mean difference %.2f\n", st.rayTraced ? "yes" : "no", st.items, st.rtDraws, st.rtInstancedDraws, mean);
        CHECK(st.rayTraced && st.rtInstancedDraws >= 1 && st.rtDraws <= 8);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_instanced.png", rhitest::FlipRows(px.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_instanced_maps.png", rhitest::FlipRows(maps.data(), W, H), W, H);
        }
        CHECK(mean < 8.0 && big <= W * H / 25);   // soft traced edges against the maps' filter on 400 small crates
    }

    TEST_STEP("ray tracing, round 2: a mesh skinned on the GPU casts its traced shadow where it is posed, not in its bind pose");
    {
        Scene s{"rt skinned"};
        AddLightFloor(s, 16.0f);
        GameObject* rig = s.CreateGameObject("Rig");
        GameObject* bone = s.CreateGameObject("Bone");
        bone->transform->SetParent(rig->transform);
        auto* mr = rig->AddComponent<MeshRenderer>();
        Mesh body = Mesh::Cube(1.0f);
        for (Vec3& v : body.vertices) v = Vec3{v.x * 0.8f, v.y * 0.8f + 1.5f, v.z * 0.8f};   // a block floating at 1.5 m
        mr->mesh = body;
        auto* sk = rig->AddComponent<SkinnedMesh>();
        sk->bind = body;
        sk->jointIdx.assign(body.vertices.size(), {0, 0, 0, 0});
        sk->jointWt.assign(body.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
        sk->joints = {bone->transform};
        sk->inverseBind = {Mat4::Identity()};
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.1f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        s.renderSettings.skybox = false;
        const bool gpuSkin = SkinnedMesh::GpuSkinning();
        SkinnedMesh::GpuSkinning() = r->SupportsGpuSkinning();
        const int W = 160, H = 120;
        const Vec3 eye{0, 9, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start();
        bone->transform->localPosition = Vec3{3.0f, 0, 0};   // the pose: the block moved 3 m along x
        s.Update(0.0f);
        sk->Skin();
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        bone->transform->localPosition = Vec3{-2.0f, 0, 0};   // a second pose: refitted, not rebuilt
        s.Update(0.0f);
        sk->Skin();
        std::vector<std::uint8_t> px2 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        SkinnedMesh::GpuSkinning() = gpuSkin;
        // Floor points just beside the block's foot, so the block itself does not cover them in the picture.
        const Vec3 posed{3.0f, 0, -0.3f}, bindSpot{0.0f, 0, -0.3f}, second{-2.0f, 0, -0.3f};
        const float a = Luma(px, rtScenePixel(vp, W, H, posed)), b = Luma(px, rtScenePixel(vp, W, H, bindSpot));
        const float c = Luma(px2, rtScenePixel(vp, W, H, second)), d = Luma(px2, rtScenePixel(vp, W, H, posed));
        std::printf("  GPU skinning %s; traced %s, skinned meshes in the ray scene %u; first pose: floor under the block %.1f,"
                    " under its bind pose %.1f; second pose: under it %.1f, under the first pose %.1f; trees built %u then %u\n",
                    r->SupportsGpuSkinning() ? "yes" : "no", st.rayTraced ? "yes" : "no", st.rtDeforming, a, b, c, d, st.rtMeshesBuilt,
                    st2.rtMeshesBuilt);
        CHECK(r->SupportsGpuSkinning());
        CHECK(st.rayTraced && st.rtDeforming == 1);
        CHECK(a < b - 25.0f && c < d - 25.0f);
        CHECK(st2.rtMeshesBuilt == 0);   // the second pose refitted the tree
        std::printf("  skinned for the rays on the GPU: %u mesh(es), %u dispatches\n", st.rtGpuSkinned, st.rtSkinDispatches);
        CHECK(st.rtGpuSkinned == 1 && st2.rtGpuSkinned == 1 && st.rtSkinDispatches >= 2);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_skinned.png", rhitest::FlipRows(px.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 3: a mesh of many triangles skinned for the rays on the GPU matches the CPU's skinning");
    {
        // A ball of 768 triangles (a tree several levels deep), its top half on a second joint moved 2.5 m along x: the
        // GPU's skinning and level-by-level refit give the same picture as the CPU copy they replace.
        // The step is run three times, with 0, 3 and 6 other frames drawn before it (what earlier steps do: with
        // OKAY_TEST_SHOTS set they draw a different number). Its numbers must not depend on that. (Measured with 0 to 7
        // frames before the fix: 15 to 117 channels against 24 to 75; after it 78 against 90 every time.)
        struct SkinRun { SceneRenderer::Stats sg, sc; double noise = 0, diff = 0; int bigNoise = 0, big = 0; float under = 0, open = 0;
                         std::vector<std::uint8_t> gpu; };
        const int W = 160, H = 120;
        auto skinRun = [&](int framesBefore) {
            SkinRun out;
            {
                Scene other{"rt other frames"};
                AddLightFloor(other, 8.0f);
                rtSun(other, 60.0f, 20.0f, 0.1f);
                other.Start(); other.Update(0.0f);
                ApplySceneLight(other);
                const Vec3 oe{0, 4, 5};
                const Mat4 ovp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(oe, Vec3{0, 0, 0}, Vec3{0, 1, 0});
                for (int f = 0; f < framesBefore; ++f) r->RenderScene(other, ovp, oe, W, H, clear);
            }
            // The step starts from a known state: no history of the frames before, the sequences at their start
            // (SceneRenderer::RestartHistory). Without it the trace's noise and the TAA jitter of the three frames below
            // are wherever the renderer's frame count stood, and the numbers moved with it (15 to 117 against 24 to 75).
            if (r->Scene3D()) r->Scene3D()->RestartHistory();
            Scene s{"rt gpu skin"};
            AddLightFloor(s, 16.0f);
            GameObject* rig = s.CreateGameObject("Rig");
            GameObject* hip = s.CreateGameObject("Hip");
            GameObject* top = s.CreateGameObject("Top");
            hip->transform->SetParent(rig->transform);
            top->transform->SetParent(rig->transform);
            auto* mr = rig->AddComponent<MeshRenderer>();
            Mesh ball = Mesh::Sphere(0.7f, 16, 24);
            for (Vec3& v : ball.vertices) v.y += 1.5f;
            mr->mesh = ball;
            auto* sk = rig->AddComponent<SkinnedMesh>();
            sk->bind = ball;
            sk->jointIdx.assign(ball.vertices.size(), {0, 1, 0, 0});
            sk->jointWt.assign(ball.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
            for (std::size_t v = 0; v < ball.vertices.size(); ++v) {
                const float t = std::min(std::max((ball.vertices[v].y - 1.4f) / 0.2f, 0.0f), 1.0f);   // blended across the middle
                sk->jointWt[v] = {1.0f - t, t, 0.0f, 0.0f};
            }
            sk->joints = {hip->transform, top->transform};
            sk->inverseBind = {Mat4::Identity(), Mat4::Identity()};
            GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.1f);
            if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
            s.renderSettings.skybox = false;
            const bool gpuSkin = SkinnedMesh::GpuSkinning();
            SkinnedMesh::GpuSkinning() = r->SupportsGpuSkinning();
            const Vec3 eye{0, 9, 6};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            s.Start();
            top->transform->localPosition = Vec3{2.5f, 0, 0};
            s.Update(0.0f);
            sk->Skin();
            ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            const float keep = SceneRenderer::RayTracedHistory();
            SceneRenderer::RayTracedHistory() = 0.0f;   // each picture on its own (no history from the other path)
            // Two GPU frames first: the trace's noise turns every frame, so their difference is what noise alone gives.
            std::vector<std::uint8_t> gpu0 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            out.gpu = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            out.sg = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
            SceneRenderer::RayTracedGpuSkinning() = false;
            std::vector<std::uint8_t> cpu = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            out.sc = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
            SceneRenderer::RayTracedGpuSkinning() = true;
            SceneRenderer::RayTracedHistory() = keep;
            ShadowsEnabled() = wasOn;
            SkinnedMesh::GpuSkinning() = gpuSkin;
            const auto compare = [](const std::vector<std::uint8_t>& x, const std::vector<std::uint8_t>& y, int& big) {
                double sum = 0.0;
                big = 0;
                for (std::size_t i = 0; i < x.size() && i < y.size(); ++i) {
                    const int dd = std::abs((int)x[i] - (int)y[i]);
                    sum += dd;
                    big += dd > 24 ? 1 : 0;
                }
                return sum / (double)std::max<std::size_t>(x.size(), 1);
            };
            out.noise = compare(gpu0, out.gpu, out.bigNoise);
            out.diff = compare(out.gpu, cpu, out.big);
            out.under = Luma(out.gpu, rtScenePixel(vp, W, H, Vec3{2.5f, 0, -0.35f}));
            out.open = Luma(out.gpu, rtScenePixel(vp, W, H, Vec3{2.5f, 0, 2.5f}));
            return out;
        };
        const SkinRun first = skinRun(0);
        const SceneRenderer::Stats& sg = first.sg;
        const SceneRenderer::Stats& sc = first.sc;
        std::printf("  GPU path: %u mesh(es), %u dispatches, %u deforming; CPU path: %u on the GPU; mean difference %.2f,"
                    " channels off by more than 24: %d (two GPU frames: %.2f, %d); floor under the moved top %.1f, open floor %.1f\n",
                    sg.rtGpuSkinned, sg.rtSkinDispatches, sg.rtDeforming, sc.rtGpuSkinned, first.diff, first.big, first.noise,
                    first.bigNoise, first.under, first.open);
        CHECK(sg.rayTraced && sc.rayTraced);
        CHECK(sg.rtGpuSkinned == 1 && sg.rtSkinDispatches >= 4 && sc.rtGpuSkinned == 0);
        CHECK(first.diff < 1.0 && first.big <= first.bigNoise * 2 + 40);   // no more than the frames' own noise
        CHECK(first.under < first.open - 25.0f);
        int bigMin = first.big, bigMax = first.big, noiseMin = first.bigNoise, noiseMax = first.bigNoise, over = 0;
        std::printf("  with 0, 3, 6 other frames drawn before: GPU against CPU / two GPU frames, channels off by more than 24: %d / %d",
                    first.big, first.bigNoise);
        for (int before = 3; before <= 6; before += 3) {
            const SkinRun again = skinRun(before);
            std::printf(", %d / %d", again.big, again.bigNoise);
            bigMin = std::min(bigMin, again.big); bigMax = std::max(bigMax, again.big);
            noiseMin = std::min(noiseMin, again.bigNoise); noiseMax = std::max(noiseMax, again.bigNoise);
            over += !(again.diff < 1.0 && again.big <= again.bigNoise * 2 + 40);
        }
        std::printf("\n  spread: %d to %d against %d to %d; runs over the limit: %d\n", bigMin, bigMax, noiseMin, noiseMax, over);
        CHECK(over == 0);
        // From the same start the three runs draw the same frames (a few channels are allowed for a driver that is not
        // exact from run to run; llvmpipe gives the same numbers every time).
        CHECK(bigMax - bigMin <= 6 && noiseMax - noiseMin <= 6);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gpu_skin.png", rhitest::FlipRows(first.gpu.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: a non-caster shows in the mirror; a see-through surface gets the sun's traced shadow");
    {
        Scene s{"rt masks"};
        GameObject* floor = s.CreateGameObject("Mirror");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(230, 230, 230);
        fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{30, 0.2f, 30};
        GameObject* box = s.CreateGameObject("Red");
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f);
        br->color = Color::FromBytes(230, 20, 20);
        br->castShadows = false;   // seen by reflection rays only
        box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
        box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
        // A see-through panel standing on the right, half of it in the shadow of a post between it and the sun.
        GameObject* glass = s.CreateGameObject("Glass");
        auto* gm = glass->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Cube(1.0f);
        gm->color = Color{0.9f, 0.9f, 0.9f, 0.6f};
        glass->transform->localScale = Vec3{1.2f, 0.05f, 1.0f};
        glass->transform->localPosition = Vec3{-0.6f, 0.6f, 3.6f};
        GameObject* post = s.CreateGameObject("Shade");
        post->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        post->transform->localScale = Vec3{0.6f, 0.1f, 1.4f};
        post->transform->localPosition = Vec3{-0.3f, 2.5f, 3.6f};   // a slab above the panel's right half
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.1f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        // The reddest pixel near where the box is mirrored.
        const Vec3 image{0, -3.5f, -1.0f};
        const Vec3 onFloor = eye + (image - eye) * (eye.y / (eye.y - image.y));
        std::size_t at = rtScenePixel(vp, W, H, onFloor);
        int bestRed = -1000;
        {
            const int cx = (int)((at / 4) % (std::size_t)W), cy = (int)((at / 4) / (std::size_t)W);
            for (int y = std::max(cy - 8, 0); y <= std::min(cy + 8, H - 1); ++y)
                for (int x = std::max(cx - 8, 0); x <= std::min(cx + 8, W - 1); ++x) {
                    const std::size_t q = ((std::size_t)y * W + x) * 4;
                    const int red = (int)px[q] - std::max((int)px[q + 1], (int)px[q + 2]);
                    if (red > bestRed) { bestRed = red; at = q; }
                }
        }
        const float shaded = Luma(px, rtScenePixel(vp, W, H, Vec3{-0.15f, 0.63f, 3.6f}));
        const float sunny = Luma(px, rtScenePixel(vp, W, H, Vec3{-1.05f, 0.63f, 3.6f}));
        std::printf("  traced %s, see-through items traced %u; the non-caster in the mirror: red over the others by %d;"
                    " the glass panel under the slab %.1f, in the sun %.1f\n", st.rayTraced ? "yes" : "no", st.rtSeeThrough,
                    bestRed, shaded, sunny);
        CHECK(st.rayTraced && st.rtSeeThrough >= 1);
        CHECK(bestRed >= 20);
        CHECK(shaded < sunny - 15.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_masks.png", rhitest::FlipRows(px.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: a reflected hit has its picture, smooth normals and the local lights");
    {
        Image green(4, 4);
        for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) green.SetPixel(x, y, Color::FromBytes(20, 220, 40));
        RegisterTexture("@okr_rt_green", green);
        auto build = [&](Scene& s, bool lamp) {
            GameObject* floor = s.CreateGameObject("Mirror");
            auto* fr = floor->AddComponent<MeshRenderer>();
            fr->mesh = Mesh::Cube(1.0f);
            fr->color = Color::FromBytes(230, 230, 230);
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            floor->transform->localPosition = Vec3{0, -0.1f, 0};
            floor->transform->localScale = Vec3{30, 0.2f, 30};
            GameObject* box = s.CreateGameObject("Painted");
            auto* br = box->AddComponent<MeshRenderer>();
            br->mesh = Mesh::Cube(1.0f);
            br->texture = "@okr_rt_green";   // white albedo times a green picture
            box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
            box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
            if (lamp) {   // a lamp in front of the box's lower face: that face, seen in the mirror, gets brighter
                GameObject* l = s.CreateGameObject("Lamp");
                auto* li = l->AddComponent<Light>();
                li->type = Light::Type::Point;
                li->color = Color::FromBytes(255, 255, 255);
                li->intensity = 3.0f;
                li->range = 3.0f;
                li->castShadows = false;
                l->transform->localPosition = Vec3{0, 1.8f, 0.0f};   // in front of the box's face the mirror shows
            }
            rtSun(s, 50.0f, 20.0f, 0.2f);
            s.renderSettings.skybox = false;
        };
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        const Vec3 image{0, -3.5f, -1.0f};
        const std::size_t at = rtScenePixel(vp, W, H, eye + (image - eye) * (eye.y / (eye.y - image.y)));
        std::vector<std::uint8_t> plain, lit;
        SceneRenderer::Stats st;
        for (int lamp = 0; lamp < 2; ++lamp) {
            Scene s{"rt hits"};
            build(s, lamp != 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            r->RenderScene(s, vp, eye, W, H, clear);   // the picture loads into the atlas on first use
            (lamp ? lit : plain) = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            if (!lamp) st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        }
        std::printf("  clustered %s; traced %s, pictures in the atlas %u; in the mirror: %d %d %d (no lamp), %d %d %d (a lamp in front of the box)\n",
                    st.clustered ? "yes" : "no", st.rayTraced ? "yes" : "no", st.rtPictures, plain[at], plain[at + 1], plain[at + 2], lit[at], lit[at + 1], lit[at + 2]);
        CHECK(st.rayTraced && st.rtPictures >= 1);
        CHECK(plain[at + 1] > plain[at] + 10 && plain[at + 1] > plain[at + 2] + 10);   // the green picture, not the white albedo
        CHECK(Luma(lit, at) > Luma(plain, at) + 10.0f);                               // the lamp lights the reflected face
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_hits.png", rhitest::FlipRows(plain.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_hits_lamp.png", rhitest::FlipRows(lit.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing, round 2: a point light's shadow is traced instead of drawn into tiles");
    {
        Scene s{"rt local"};
        AddLightFloor(s, 14.0f);
        GameObject* pillar = s.CreateGameObject("Pillar");
        pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        pillar->transform->localScale = Vec3{0.6f, 2.5f, 0.6f};
        pillar->transform->localPosition = Vec3{0, 1.25f, 0};
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* l = lamp->AddComponent<Light>();
        l->type = Light::Type::Point;
        l->color = Color::FromBytes(255, 230, 200);
        l->intensity = 3.0f;
        l->range = 8.0f;
        l->shadowSoftness = 0.3f;
        lamp->transform->localPosition = Vec3{-2.0f, 1.5f, 0};
        GameObject* sun = rtSun(s, 50.0f, 0.0f, 0.2f);
        sun->GetComponent<Light>()->intensity = 0.15f;
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 7, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> maps = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        const Vec3 behind{1.4f, 0, 0}, beside{0, 0, 1.6f};
        std::printf("  traced lights %u, local tiles %u (shadow maps: %u); behind the pillar %.1f traced, %.1f with tiles;"
                    " beside it %.1f and %.1f\n", st.rtLocalLights, st.localShadowTiles, st2.localShadowTiles,
                    Luma(on, rtScenePixel(vp, W, H, behind)), Luma(maps, rtScenePixel(vp, W, H, behind)),
                    Luma(on, rtScenePixel(vp, W, H, beside)), Luma(maps, rtScenePixel(vp, W, H, beside)));
        CHECK(st.rayTraced && st.rtLocalLights == 1 && st.localShadowTiles == 0 && st2.localShadowTiles == 6);
        CHECK(Luma(on, rtScenePixel(vp, W, H, behind)) < Luma(on, rtScenePixel(vp, W, H, beside)) - 25.0f);
        CHECK(std::fabs(Luma(on, rtScenePixel(vp, W, H, behind)) - Luma(maps, rtScenePixel(vp, W, H, behind))) < 20.0f);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_local.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_local_tiles.png", rhitest::FlipRows(maps.data(), W, H), W, H);
        }
    }

    // ---- ray-traced global illumination (docs/rendering/okay_renderer.md, "Ray-traced global illumination") ------------
    // The classic box room: a white floor, ceiling and back wall, a red wall on the left and a green one on the right, a
    // window in the ceiling the sun shines through. Seen from inside, near the front wall.
    auto giRoom = [](Scene& s, float sunPitch, float sunYaw) {
        auto slab = [&](const char* n, Vec3 pos, Vec3 scl, Color c) {
            GameObject* g = s.CreateGameObject(n);
            auto* mr = g->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = c;
            g->transform->localPosition = pos;
            g->transform->localScale = scl;
        };
        const Color white = Color::FromBytes(190, 190, 190);   // (about 75 % reflected, as real white paint)
        slab("Floor", Vec3{0, -0.1f, 0}, Vec3{6.4f, 0.2f, 6.4f}, white);
        slab("Back", Vec3{0, 1.5f, -3.1f}, Vec3{6.4f, 3.4f, 0.2f}, white);
        slab("Front", Vec3{0, 1.5f, 3.1f}, Vec3{6.4f, 3.4f, 0.2f}, white);
        slab("Red", Vec3{-3.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 6.4f}, Color::FromBytes(220, 30, 30));
        slab("Green", Vec3{3.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 6.4f}, Color::FromBytes(30, 200, 40));
        // The ceiling with a 1.6 x 1.6 m window above x 0..1.6, z -0.8..0.8: four slabs around it.
        slab("CeilingL", Vec3{-1.6f, 3.1f, 0}, Vec3{3.2f, 0.2f, 6.4f}, white);
        slab("CeilingR", Vec3{2.4f, 3.1f, 0}, Vec3{1.6f, 0.2f, 6.4f}, white);
        slab("CeilingB", Vec3{0.8f, 3.1f, -2.0f}, Vec3{1.6f, 0.2f, 2.4f}, white);
        slab("CeilingF", Vec3{0.8f, 3.1f, 2.0f}, Vec3{1.6f, 0.2f, 2.4f}, white);
        GameObject* sun = s.CreateGameObject("Sun");
        Light* l = sun->AddComponent<Light>();
        l->shadowSoftness = 0.2f;
        l->intensity = 2.5f;
        sun->transform->localRotation = Quat::Euler(sunPitch, sunYaw, 0);
        s.renderSettings.skybox = false;
    };
    const int GW = 160, GH = 120;
    const Vec3 roomEye{0, 1.5f, 2.6f};
    const Mat4 roomVp = Mat4::Perspective(70.0f, (float)GW / GH, 0.05f, 100.0f) * Mat4::LookAt(roomEye, Vec3{0, 0.9f, -1.0f}, Vec3{0, 1, 0});
    auto frames = [&](Scene& s, int n) {
        std::vector<std::uint8_t> px;
        for (int k = 0; k < n; ++k) px = rhitest::Bytes(r->RenderScene(s, roomVp, roomEye, GW, GH, clear), GW, GH);
        return px;
    };
    auto redness = [&](const std::vector<std::uint8_t>& px, Vec3 p) {
        const std::size_t at = rtScenePixel(roomVp, GW, GH, p);
        return (int)px[at] - (int)px[at + 1];
    };

    TEST_STEP("ray-traced global illumination: the red wall bleeds red onto the white floor beside it");
    {
        Scene s{"gi bleed"};
        giRoom(s, 50.0f, -80.0f);   // its patch lands on the floor beside the red wall
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::RayTracedGI() = true;
        std::vector<std::uint8_t> on = frames(s, 25);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracedGI() = false;
        std::vector<std::uint8_t> off = frames(s, 2);
        ShadowsEnabled() = wasOn;
        const Vec3 nearRed{-2.7f, 0.0f, -2.2f}, nearGreen{2.7f, 0.0f, -2.2f};
        std::printf("  traced %s, GI %s: %u probes, %u updated a frame; floor by the red wall red-green %d (GI off %d),"
                    " by the green wall %d (GI off %d)\n", st.rayTraced ? "yes" : "no", st.rtGI ? "yes" : "no", st.rtGIProbes,
                    st.rtGIUpdated, redness(on, nearRed), redness(off, nearRed), redness(on, nearGreen), redness(off, nearGreen));
        CHECK(st.rayTraced && st.rtGI && st.rtGIProbes >= 8);
        CHECK(redness(on, nearRed) > redness(off, nearRed) + 8);
        CHECK(redness(on, nearGreen) < redness(off, nearGreen) - 3);   // green there: less red than green
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gi_bleed.png", rhitest::FlipRows(on.data(), GW, GH), GW, GH);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gi_bleed_off.png", rhitest::FlipRows(off.data(), GW, GH), GW, GH);
        }
    }

    TEST_STEP("ray-traced global illumination: light does not leak through a closed wall");
    {
        // Two closed rooms side by side sharing a wall; a bright lamp in the left one only. The camera is in the right one:
        // its floor must not change when the lamp is turned on (the probes beside the wall in the lit room cannot see it).
        auto build = [&](Scene& s, bool lamp) {
            auto slab = [&](const char* n, Vec3 pos, Vec3 scl) {
                GameObject* g = s.CreateGameObject(n);
                auto* mr = g->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(1.0f);
                mr->color = Color::FromBytes(220, 220, 220);
                g->transform->localPosition = pos;
                g->transform->localScale = scl;
            };
            slab("Floor", Vec3{0, -0.1f, 0}, Vec3{8.4f, 0.2f, 4.4f});
            slab("Roof", Vec3{0, 3.1f, 0}, Vec3{8.4f, 0.2f, 4.4f});
            slab("Back", Vec3{0, 1.5f, -2.1f}, Vec3{8.4f, 3.4f, 0.2f});
            slab("Front", Vec3{0, 1.5f, 2.1f}, Vec3{8.4f, 3.4f, 0.2f});
            slab("Left", Vec3{-4.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 4.4f});
            slab("Right", Vec3{4.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 4.4f});
            slab("Between", Vec3{0, 1.5f, 0}, Vec3{0.2f, 3.4f, 4.4f});
            if (lamp) {
                GameObject* g = s.CreateGameObject("Lamp");
                auto* l = g->AddComponent<Light>();
                l->type = Light::Type::Point;
                l->color = Color::FromBytes(255, 240, 220);
                l->intensity = 6.0f;
                l->range = 2.4f;   // (its direct light cannot reach the other room's floor)
                g->transform->localPosition = Vec3{-2.0f, 1.5f, 0};
            }
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>()->intensity = 0.0f;
            s.renderSettings.skybox = false;
        };
        const Vec3 eye{3.5f, 1.6f, 1.5f};
        const Mat4 vp = Mat4::Perspective(75.0f, (float)GW / GH, 0.05f, 100.0f) * Mat4::LookAt(eye, Vec3{0.6f, 0.3f, -0.5f}, Vec3{0, 1, 0});
        SceneRenderer::RayTracedGI() = true;
        std::vector<std::uint8_t> dark, lit, litOff;
        SceneRenderer::Stats st;
        for (int lamp = 0; lamp < 2; ++lamp) {
            Scene s{"gi leak"};
            build(s, lamp != 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            std::vector<std::uint8_t> px;
            for (int k = 0; k < 25; ++k) px = rhitest::Bytes(r->RenderScene(s, vp, eye, GW, GH, clear), GW, GH);
            (lamp ? lit : dark) = px;
            if (lamp) {   // (the same with GI off: what the lamp does without the probes)
                SceneRenderer::RayTracedGI() = false;
                std::vector<std::uint8_t> noGi = rhitest::Bytes(r->RenderScene(s, vp, eye, GW, GH, clear), GW, GH);
                SceneRenderer::RayTracedGI() = true;
                std::printf("  (GI off, lamp on: the dark room's floor %.1f)\n", Luma(noGi, rtScenePixel(vp, GW, GH, Vec3{0.5f, 0.0f, -0.5f})));
                for (int k = 0; k < 25; ++k) r->RenderScene(s, vp, eye, GW, GH, clear);
            }
            if (lamp) {
                st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
                // The left room itself does brighten: seen through a hole? No: measured with a second camera inside it.
                const Vec3 eyeL{-3.5f, 1.6f, 1.5f};
                const Mat4 vpL = Mat4::Perspective(75.0f, (float)GW / GH, 0.05f, 100.0f) * Mat4::LookAt(eyeL, Vec3{-0.6f, 0.3f, -0.5f}, Vec3{0, 1, 0});
                litOff = rhitest::Bytes(r->RenderScene(s, vpL, eyeL, GW, GH, clear), GW, GH);
            }
        }
        SceneRenderer::RayTracedGI() = false;
        // The right room's floor near the shared wall, and the left room's floor near it (seen from the left camera).
        const std::size_t at = rtScenePixel(vp, GW, GH, Vec3{0.5f, 0.0f, -0.5f});
        const Vec3 eyeL{-3.5f, 1.6f, 1.5f};
        const Mat4 vpL = Mat4::Perspective(75.0f, (float)GW / GH, 0.05f, 100.0f) * Mat4::LookAt(eyeL, Vec3{-0.6f, 0.3f, -0.5f}, Vec3{0, 1, 0});
        const std::size_t atL = rtScenePixel(vpL, GW, GH, Vec3{-0.5f, 0.0f, -0.5f});
        std::printf("  GI %s, %u probes; the dark room's floor by the wall %.1f without the lamp next door, %.1f with it;"
                    " the lit room's floor by the wall %.1f\n", st.rtGI ? "yes" : "no", st.rtGIProbes, Luma(dark, at), Luma(lit, at), Luma(litOff, atL));
        CHECK(st.rtGI);
        CHECK(std::fabs(Luma(lit, at) - Luma(dark, at)) < 4.0f);
        CHECK(Luma(litOff, atL) > Luma(lit, at) + 30.0f);   // the lamp's room is bright on its side of the wall
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gi_leak.png", rhitest::FlipRows(lit.data(), GW, GH), GW, GH);
    }

    TEST_STEP("ray-traced global illumination: moving the light changes the bounce within a few frames; the light stays bounded");
    {
        Scene s{"gi update"};
        giRoom(s, 50.0f, -80.0f);
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::RayTracedGI() = true;
        // Energy: the picture's mean brightness over 40 frames from a fresh start must settle, never running away.
        std::vector<double> mean;
        for (int k = 0; k < 40; ++k) {
            std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, roomVp, roomEye, GW, GH, clear), GW, GH);
            double sum = 0.0;
            for (std::size_t i = 0; i + 3 < px.size(); i += 4) sum += Luma(px, i);
            mean.push_back(sum / (GW * GH));
        }
        double peak = 0.0, lastMin = 1e9, lastMax = 0.0;
        for (std::size_t k = 0; k < mean.size(); ++k) {
            peak = std::max(peak, mean[k]);
            if (k >= 30) { lastMin = std::min(lastMin, mean[k]); lastMax = std::max(lastMax, mean[k]); }
        }
        // The sun moves: its patch leaves the red wall's side of the room for the green wall's, so the floor beside the red
        // wall loses its red bounce.
        const Vec3 nearRed{-2.7f, 0.0f, -2.2f};
        std::vector<std::uint8_t> before = rhitest::Bytes(r->RenderScene(s, roomVp, roomEye, GW, GH, clear), GW, GH);
        GameObject* sunGo = nullptr;
        for (const auto& up : s.Objects()) if (up->name == "Sun") sunGo = up.get();
        sunGo->transform->localRotation = Quat::Euler(50.0f, 100.0f, 0);
        s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<int> red;
        for (int k = 0; k < 30; ++k) red.push_back(redness(rhitest::Bytes(r->RenderScene(s, roomVp, roomEye, GW, GH, clear), GW, GH), nearRed));
        const int r0 = redness(before, nearRed), rEnd = red.back();
        int half = -1;
        for (int k = 0; k < (int)red.size(); ++k)
            if (std::abs(red[(std::size_t)k] - r0) * 2 >= std::abs(rEnd - r0)) { half = k + 1; break; }
        std::printf("  mean brightness: frame 1 %.1f, 10 %.1f, 20 %.1f, 40 %.1f (peak %.1f; frames 31-40 within %.1f..%.1f);"
                    " after the sun moved: red-green by the red wall %d -> %d, half way after %d frames\n",
                    mean[0], mean[9], mean[19], mean[39], peak, lastMin, lastMax, r0, rEnd, half);
        CHECK(lastMax - lastMin < 0.05 * lastMax + 1.0);   // settled
        CHECK(peak < lastMax * 1.15 + 2.0);               // never ran away above where it settles
        CHECK(std::abs(rEnd - r0) >= 8 && half >= 1 && half <= 12);
        ShadowsEnabled() = wasOn;
        SceneRenderer::RayTracedGI() = false;
    }

    // ---- the traced effects' third round: temporal denoise, glossy reflections, SSR first ----------------------------
    // High-frequency noise of a picture region: the mean difference of each pixel from its 3 x 3 neighbours' mean.
    auto noiseOf = [](const std::vector<std::uint8_t>& px, int W, int x0, int y0, int x1, int y1) {
        double sum = 0.0; int n = 0;
        for (int y = y0 + 1; y < y1 - 1; ++y)
            for (int x = x0 + 1; x < x1 - 1; ++x) {
                double m = 0.0;
                for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) m += Luma(px, ((std::size_t)(y + dy) * W + (x + dx)) * 4);
                sum += std::fabs(Luma(px, ((std::size_t)y * W + x) * 4) - m / 9.0);
                ++n;
            }
        return n ? sum / n : 0.0;
    };
    TEST_STEP("ray tracing, round 3: the temporal denoise: the noise falls frame over frame on a still scene");
    {
        // The soft-shadow post (wide Soft Edges, so its penumbra is sampled noisily) seen from above.
        Scene s{"rt temporal"};
        AddLightFloor(s, 20.0f);
        GameObject* post = s.CreateGameObject("Post");
        post->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        post->transform->localScale = Vec3{0.3f, 5.0f, 0.3f};
        post->transform->localPosition = Vec3{-3.0f, 2.5f, 0};
        rtSun(s, 40.0f, 0.0f, 1.0f);
        s.renderSettings.skybox = false;
        const int W = 192, H = 192;
        const Vec3 eye{0.5f, 14, 0.001f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0.5f, 0, 0}, Vec3{0, 0, -1});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const float keep = SceneRenderer::RayTracedHistory();
        // The noise turns every frame, so a still scene's noise shows as flicker: the mean change of a pixel from one frame
        // to the next. Without history (each frame only its own samples and the 5 x 5 filter), then with it, frame by frame.
        auto flicker = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
            double sum = 0.0;
            for (std::size_t i = 0; i + 3 < a.size(); i += 4) sum += std::fabs(Luma(a, i) - Luma(b, i));
            return sum / (W * H);
        };
        SceneRenderer::RayTracedHistory() = 0.0f;
        std::vector<std::uint8_t> raw = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        std::vector<std::uint8_t> raw2 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const double n0 = flicker(raw, raw2);
        SceneRenderer::RayTracedHistory() = keep;
        std::vector<double> noise;
        std::vector<std::uint8_t> px = raw2, prev;
        SceneRenderer::Stats st;
        for (int k = 0; k < 12; ++k) {
            prev = px;
            px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            noise.push_back(flicker(px, prev));
            if (k == 11) st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        }
        std::printf("  flicker (mean change of a pixel's brightness from the frame before): without history %.3f; with it"
                    " frame 2 %.3f, 4 %.3f, 8 %.3f, 12 %.3f (history used %s); single-frame noise %.3f, after 12 frames %.3f\n",
                    n0, noise[1], noise[3], noise[7], noise[11], st.rtHistory ? "yes" : "no", noiseOf(raw, W, 0, 0, W, H), noiseOf(px, W, 0, 0, W, H));
        // The cost of the history: 8 frames without it, 8 with it (llvmpipe: what the CPU pays, not a GPU's numbers).
        double msOff = 0.0, msOn = 0.0;
        for (int pass = 0; pass < 2; ++pass) {
            SceneRenderer::RayTracedHistory() = pass == 0 ? 0.0f : keep;
            r->RenderScene(s, vp, eye, W, H, clear);
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 8; ++k) r->RenderScene(s, vp, eye, W, H, clear);
            (pass == 0 ? msOff : msOn) = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8.0;
        }
        SceneRenderer::RayTracedHistory() = keep;
        std::printf("  %.1f ms a frame with the history, %.1f without (%d x %d)\n", msOn, msOff, W, H);
        std::printf("  history memory %llu bytes (%.1f a pixel)\n", (unsigned long long)st.rtHistoryBytes, (double)st.rtHistoryBytes / (W * H));
        CHECK(st.rtHistoryBytes == 32ull * W * H);   // one packed record a pixel in each of the two buffers
        CHECK(st.rtHistory);
        CHECK(noise[11] < n0 * 0.5);
        CHECK(noise[11] <= noise[1] + 0.01 && noise[7] <= noise[1] + 0.01);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_noisy.png", rhitest::FlipRows(raw.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_denoised.png", rhitest::FlipRows(px.data(), W, H), W, H);
        }
        ShadowsEnabled() = wasOn;
    }

    TEST_STEP("ray tracing, round 3: a moving object leaves no trail in the history");
    {
        Scene s{"rt trail"};
        AddLightFloor(s, 14.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{-2.0f, 1.0f, 0};
        rtSun(s, 55.0f, 20.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 9, 7};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        for (int k = 0; k < 10; ++k) r->RenderScene(s, vp, eye, W, H, clear);
        const Vec3 toSunT = SceneLight::Direction() * -1.0f;   // the box's shadow: under its centre along the sun's rays
        const Vec3 oldSpot = Vec3{-2.0f, 1.0f, 0} - toSunT * (1.0f / std::max(toSunT.y, 0.1f));
        std::vector<std::uint8_t> before = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        box->transform->localPosition = Vec3{2.0f, 1.0f, 0};
        s.Update(0.0f);
        std::vector<std::uint8_t> after1 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        std::vector<std::uint8_t> after2 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const Vec3 openSpot{0, 0, 2.5f};
        const float lb = Luma(before, rtScenePixel(vp, W, H, oldSpot)), l1 = Luma(after1, rtScenePixel(vp, W, H, oldSpot));
        const float l2 = Luma(after2, rtScenePixel(vp, W, H, oldSpot)), lo = Luma(after2, rtScenePixel(vp, W, H, openSpot));
        std::printf("  the old shadow's spot: %.1f before, %.1f one frame after the box left, %.1f two frames after; open floor %.1f\n",
                    lb, l1, l2, lo);
        CHECK(lb < lo - 25.0f);
        CHECK(l1 > lo - 8.0f && l2 > lo - 5.0f);
        ShadowsEnabled() = wasOn;
    }

    TEST_STEP("ray tracing, round 3: glossy reflections blur with roughness and fade only at the roughest");
    {
        // The mirror floor and the red box above the view, at three roughness levels (shininess 2000, 60, 2 -> roughness
        // about 0.18, 0.42, 0.84 by lit's mapping) plus a very rough one: the red stays while the edge widens.
        auto build = [&](Scene& s, float shininess) {
            GameObject* floor = s.CreateGameObject("Floor");
            auto* fr = floor->AddComponent<MeshRenderer>();
            fr->mesh = Mesh::Cube(1.0f);
            fr->color = Color::FromBytes(230, 230, 230);
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = shininess;
            floor->transform->localPosition = Vec3{0, -0.1f, 0};
            floor->transform->localScale = Vec3{30, 0.2f, 30};
            GameObject* box = s.CreateGameObject("Red");
            auto* br = box->AddComponent<MeshRenderer>();
            br->mesh = Mesh::Cube(1.0f);
            br->color = Color::FromBytes(230, 20, 20);
            box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
            box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
            rtSun(s, 50.0f, 180.0f, 0.2f);
            s.renderSettings.skybox = false;
        };
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        const Vec3 image{0, -3.5f, -1.0f};
        const std::size_t at = rtScenePixel(vp, W, H, eye + (image - eye) * (eye.y / (eye.y - image.y)));
        const float shine[3] = {2000.0f, 60.0f, 2.0f};
        int red[3], edge[3];
        for (int k = 0; k < 3; ++k) {
            Scene s{"rt glossy"};
            build(s, shine[k]);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            std::vector<std::uint8_t> px;
            for (int f = 0; f < 10; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            red[k] = (int)px[at] - (int)px[at + 1];
            // The reflection's side edge: how many pixels the red takes to fall from 80 % to 20 % along the row.
            const int cy = (int)((at / 4) / (std::size_t)W);
            int x80 = -1, x20 = -1;
            const int r0 = std::max(red[k], 1);
            for (int x = (int)((at / 4) % (std::size_t)W); x < W; ++x) {
                const std::size_t q = ((std::size_t)cy * W + x) * 4;
                const int rq = (int)px[q] - (int)px[q + 1];
                if (x80 < 0 && rq < r0 * 0.8) x80 = x;
                if (x20 < 0 && rq < r0 * 0.2) { x20 = x; break; }
            }
            edge[k] = (x80 >= 0 && x20 >= 0) ? x20 - x80 : W;
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_glossy_" + std::to_string(k) + ".png", rhitest::FlipRows(px.data(), W, H), W, H);
        }
        std::printf("  red over green in the reflection: %d (shininess 2000), %d (60), %d (2); its edge %d, %d, %d pixels wide\n",
                    red[0], red[1], red[2], edge[0], edge[1], edge[2]);
        CHECK(red[0] >= 20 && red[1] >= 10);
        CHECK(edge[1] >= edge[0]);
    }

    TEST_STEP("ray tracing, round 3: with SSR on, the reflection pass skips SSR's hits and traces the misses");
    if (SceneRenderer* sc = r->Scene3D()) {
        sc->Screen().ssr.on = true;
        Scene s{"rt ssr first"};
        GameObject* floor = s.CreateGameObject("Mirror");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(230, 230, 230);
        fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{30, 0.2f, 30};
        GameObject* ball = s.CreateGameObject("Green");   // on screen: SSR finds it
        auto* bm = ball->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Sphere(0.5f, 24, 16);
        bm->color = Color::FromBytes(30, 200, 40);
        ball->transform->localPosition = Vec3{-1.0f, 0.8f, 0.0f};
        GameObject* box = s.CreateGameObject("Red");      // above the view: only the rays find it
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f);
        br->color = Color::FromBytes(230, 20, 20);
        box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
        box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
        rtSun(s, 50.0f, 180.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<std::uint8_t> px;
        for (int f = 0; f < 4; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        const Vec3 image{0, -3.5f, -1.0f};
        std::size_t at = rtScenePixel(vp, W, H, eye + (image - eye) * (eye.y / (eye.y - image.y)));
        const Vec3 ballImage{-1.0f, -0.8f, 0.0f};
        const std::size_t atBall = rtScenePixel(vp, W, H, eye + (ballImage - eye) * (eye.y / (eye.y - ballImage.y)));
        std::printf("  SSR %s, its mask read %s; in the mirror: the off-screen box %d %d %d (rays), the ball %d %d %d (SSR)\n",
                    st.ssr ? "on" : "off", st.rtSsrMask ? "yes" : "no", px[at], px[at + 1], px[at + 2], px[atBall], px[atBall + 1], px[atBall + 2]);
        CHECK(st.ssr && st.rtSsrMask);
        CHECK(px[at] > px[at + 1] + 15);              // the rays still give what SSR cannot see
        CHECK(px[atBall + 1] > px[atBall] + 15);      // and SSR gives the ball
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_ssr_first.png", rhitest::FlipRows(px.data(), W, H), W, H);
        // The cost: 8 frames with SSR and its mask, 8 with the rays alone (llvmpipe).
        double ms[2] = {0.0, 0.0};
        for (int pass = 0; pass < 2; ++pass) {
            sc->Screen().ssr.on = pass == 0;
            r->RenderScene(s, vp, eye, W, H, clear);
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 8; ++k) r->RenderScene(s, vp, eye, W, H, clear);
            ms[pass] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8.0;
        }
        std::printf("  %.1f ms a frame with SSR first and its mask, %.1f with the rays alone\n", ms[0], ms[1]);
        sc->Screen().ssr.on = false;
    }

    TEST_STEP("ray tracing, round 3: the volumetric fog takes the probes' light: a closed room's fog is dark");
    if (SceneRenderer* sc = r->Scene3D()) {
        // A closed room filled with fog, no lamp: without GI the fog scatters its colour everywhere; with the probes it
        // scatters what light there is there (none: the room is shut).
        Scene s{"rt gi fog"};
        auto slab = [&](const char* n, Vec3 pos, Vec3 scl) {
            GameObject* g = s.CreateGameObject(n);
            auto* mr = g->AddComponent<MeshRenderer>();
            mr->mesh = Mesh::Cube(1.0f);
            mr->color = Color::FromBytes(200, 200, 200);
            g->transform->localPosition = pos;
            g->transform->localScale = scl;
        };
        slab("Floor", Vec3{0, -0.1f, 0}, Vec3{8.4f, 0.2f, 8.4f});
        slab("Roof", Vec3{0, 3.1f, 0}, Vec3{8.4f, 0.2f, 8.4f});
        slab("Back", Vec3{0, 1.5f, -4.1f}, Vec3{8.4f, 3.4f, 0.2f});
        slab("Front", Vec3{0, 1.5f, 4.1f}, Vec3{8.4f, 3.4f, 0.2f});
        slab("Left", Vec3{-4.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 8.4f});
        slab("Right", Vec3{4.1f, 1.5f, 0}, Vec3{0.2f, 3.4f, 8.4f});
        s.CreateGameObject("Sun")->AddComponent<Light>()->intensity = 0.5f;
        s.renderSettings.skybox = false;
        s.renderSettings.fog = true;
        s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
        s.renderSettings.fogDensity = 0.15f;
        s.renderSettings.fogColor = Color::FromBytes(200, 205, 215);
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 3.5f};
        const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 1.5f, -3.0f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        sc->Screen().fog.on = true;
        SceneRenderer::RayTracedGI() = true;
        std::vector<std::uint8_t> on, off;
        for (int k = 0; k < 15; ++k) on = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = sc->LastStats();
        SceneRenderer::RayTracedGI() = false;
        for (int k = 0; k < 3; ++k) off = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        sc->Screen().fog.on = false;
        const std::size_t at = ((std::size_t)(H / 2) * W + W / 2) * 4;   // the back wall, 7.6 m of fog away
        std::printf("  volumetric fog %s, GI %s; the back wall through the fog: %.1f with the probes, %.1f with the fog colour\n",
                    st.volumetricFog ? "yes" : "no", st.rtGI ? "yes" : "no", Luma(on, at), Luma(off, at));
        CHECK(st.volumetricFog && st.rtGI);
        CHECK(Luma(on, at) < Luma(off, at) - 20.0f);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gi_fog.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_gi_fog_off.png", rhitest::FlipRows(off.data(), W, H), W, H);
        }
    }

    TEST_STEP("render scale: the traced passes, their denoiser, SSR and the volumetric fog run at the drawn size and are upscaled");
    if (SceneRenderer* sc = r->Scene3D()) {
        // A mirror floor, a red box and a green ball on it, the sun low with traced soft shadows, fog in the air. Drawn at
        // 100 % and at 50 %: the traced shadow, the reflection and the fog land in the same places, and the traced passes
        // (their history: 32 bytes a drawn pixel) and SSR ran at the drawn size.
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        auto build = [&](Scene& s) {
            GameObject* floor = s.CreateGameObject("Floor");
            auto* fr = floor->AddComponent<MeshRenderer>();
            fr->mesh = Mesh::Cube(1.0f);
            fr->color = Color::FromBytes(200, 200, 205);
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            floor->transform->localPosition = Vec3{0, -0.1f, 0};
            floor->transform->localScale = Vec3{40, 0.2f, 40};
            GameObject* box = s.CreateGameObject("Red");
            auto* br = box->AddComponent<MeshRenderer>();
            br->mesh = Mesh::Cube(1.0f);
            br->color = Color::FromBytes(220, 40, 30);
            box->transform->localPosition = Vec3{-1.2f, 0.75f, -1.0f};
            box->transform->localScale = Vec3{1.5f, 1.5f, 1.5f};
            GameObject* ball = s.CreateGameObject("Green");
            auto* gm = ball->AddComponent<MeshRenderer>();
            gm->mesh = Mesh::Sphere(0.5f, 32, 24);
            gm->color = Color::FromBytes(40, 190, 70);
            ball->transform->localPosition = Vec3{1.4f, 0.6f, 0.3f};
            ball->transform->localScale = Vec3{1.2f, 1.2f, 1.2f};
            rtSun(s, 35.0f, 150.0f, 0.4f);
            s.renderSettings.skybox = false;
            s.renderSettings.fog = true;
            s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
            s.renderSettings.fogDensity = 0.03f;
            s.renderSettings.fogColor = Color::FromBytes(150, 160, 175);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
        };
        sc->Screen().antiAliasing = AntiAliasing::Temporal;
        sc->Screen().ssr.on = true;
        sc->Screen().fog.on = true;
        auto draw = [&](int W, int H, float scale, int frames, SceneRenderer::Stats* st) {
            Scene s{"upscale rt"};
            build(s);
            sc->Screen().upscale.renderScale = scale;
            const Vec3 eye{0, 2.4f, 6.5f};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.4f, -0.5f}, Vec3{0, 1, 0});
            std::vector<std::uint8_t> px;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            if (st) *st = sc->LastStats();
            return px;
        };
        const int W = 160, H = 120;
        SceneRenderer::Stats full{}, half{};
        const std::vector<std::uint8_t> a = draw(W, H, 1.0f, 32, &full);
        const std::vector<std::uint8_t> b = draw(W, H, 0.5f, 64, &half);
        // Compared over 8 x 8 blocks (the upscale may move an edge by a pixel, not a shadow or a reflection).
        double worst = 0.0, mean = 0.0;
        int blocks = 0;
        for (int by = 0; by + 8 <= H; by += 8)
            for (int bx = 0; bx + 8 <= W; bx += 8) {
                double sa = 0, sb = 0;
                for (int y = by; y < by + 8; ++y)
                    for (int x = bx; x < bx + 8; ++x) { sa += Luma(a, ((std::size_t)y * W + x) * 4); sb += Luma(b, ((std::size_t)y * W + x) * 4); }
                const double d = std::fabs(sa - sb) / 64.0;
                worst = std::max(worst, d); mean += d; ++blocks;
            }
        mean /= std::max(blocks, 1);
        std::printf("  100 %%: traced %s, SSR %s, volumetric fog %s, denoise history %llu bytes; 50 %%: drawn %u x %u, traced %s, SSR %s,"
                    " volumetric fog %s, upscaled %s, history %llu bytes (%.1f a drawn pixel); 8 x 8 blocks' brightness against 100 %%:"
                    " mean %.2f, largest %.2f\n", full.rayTraced ? "yes" : "no", full.ssr ? "yes" : "no", full.volumetricFog ? "yes" : "no",
                    (unsigned long long)full.rtHistoryBytes, half.renderWidth, half.renderHeight, half.rayTraced ? "yes" : "no",
                    half.ssr ? "yes" : "no", half.volumetricFog ? "yes" : "no", half.upscaled ? "yes" : "no",
                    (unsigned long long)half.rtHistoryBytes, (double)half.rtHistoryBytes / ((double)half.renderWidth * half.renderHeight), mean, worst);
        CHECK(full.rayTraced && full.ssr && full.volumetricFog && !full.upscaled && full.rtHistoryBytes == 32ull * W * H);
        CHECK(half.rayTraced && half.ssr && half.volumetricFog && half.upscaled);
        CHECK(half.renderWidth == (std::uint32_t)W / 2 && half.rtHistoryBytes == 32ull * (W / 2) * (H / 2));
        CHECK(mean < 4.0 && worst < 20.0);
        if (shots) {   // the owner's pictures: 1280 x 720 at 100 %, at 50 % with and without the sharpening
            const int SW = 1280, SH = 720;
            const std::vector<std::uint8_t> p100 = draw(SW, SH, 1.0f, 24, nullptr);
            sc->Screen().upscale.sharpen = 0.0f;
            const std::vector<std::uint8_t> p50plain = draw(SW, SH, 0.5f, 48, nullptr);
            sc->Screen().upscale.sharpen = UpscaleSettings().sharpen;
            const std::vector<std::uint8_t> p50 = draw(SW, SH, 0.5f, 48, nullptr);
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_scene_100.png", rhitest::FlipRows(p100.data(), SW, SH), SW, SH);
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_scene_50_nosharpen.png", rhitest::FlipRows(p50plain.data(), SW, SH), SW, SH);
            rhitest::SaveUpright(std::string(shots) + "/okr_upscale_scene_50.png", rhitest::FlipRows(p50.data(), SW, SH), SW, SH);
        }
        ShadowsEnabled() = wasOn;
        sc->Screen() = keep;
    }

    TEST_STEP("ray tracing, round 7: water reflects a block above the view by its traced rays (no screen-space hit there)");
    if (SceneRenderer* wsc = r->Scene3D()) {
        // A flat, dark, clear water; a red block that glows (emission: its traced hit is red whatever lights it) above the
        // top of the view, so the water's screen-space march cannot find it. With the rays the water shows it where the
        // mirror image's centre is seen; without them (the shadow maps' frame) the water keeps the environment there. Then
        // the ripples' picture (lit WATER's per-pixel normal, not the flat mesh's): the traced image breaks up over more rows.
        const bool waterKeep = SceneRenderer::WaterSurfaces();
        SceneRenderer::WaterSurfaces() = true;
        const int W = 160, H = 120;
        const Vec3 eye{0.0f, 3.0f, 8.0f};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto shot = [&](bool traced, float ripples, SceneRenderer::Stats* st) {
            Scene s{"rt water"};
            GameObject* go = s.CreateGameObject("Water");
            auto* w = go->AddComponent<Water>();
            w->size = 40.0f; w->resolution = 8;
            w->realisticLook = true; w->ripples = ripples;
            w->style = Water::WaveStyle::Calm; w->waveHeight = 0.0f;
            w->shallowColor = Color::Black; w->deepColor = Color::Black; w->foamColor = Color::White;
            w->clarity = 4.0f; w->foamAmount = 0.0f; w->shoreFoamWidth = 0.0f; w->causticStrength = 0.0f;
            w->underwaterEffect = false; w->interactive = false;
            GameObject* b = s.CreateGameObject("Red");
            auto* m = b->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f);
            m->color = Color{1.0f, 0.0f, 0.0f, 1.0f};
            m->emissive = Color{16.0f, 0.0f, 0.0f, 1.0f};   // bright: water reflects 2-6 % at these angles
            b->transform->localScale = Vec3{6.0f, 2.0f, 0.5f};
            b->transform->localPosition = Vec3{0.0f, 6.0f, -6.0f};   // from y 5 to 7, 14 m ahead: above the view's top
            GameObject* sun = rtSun(s, 50.0f, 20.0f, 0.2f);
            sun->GetComponent<Light>()->intensity = 0.0f;
            sun->GetComponent<Light>()->ambient = 0.2f;
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            SceneRenderer::RayTracing() = traced;
            std::vector<std::uint8_t> px;
            for (int f = 0; f < 3; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            SceneRenderer::RayTracing() = true;
            if (st) *st = wsc->LastStats();
            return px;
        };
        SceneRenderer::Stats stOn, stOff, stRip;
        const std::vector<std::uint8_t> on = shot(true, 0.0f, &stOn), off = shot(false, 0.0f, &stOff), rip = shot(true, 1.0f, &stRip);
        // The block's centre (0, 6, -6) mirrored in y = 0 is (0, -6, -6): the ray from the eye to it crosses the water at t = 1/3.
        const Vec3 image{0.0f, -6.0f, -6.0f};
        const Vec3 onWater = eye + (image - eye) * (eye.y / (eye.y - image.y));
        const std::size_t at = rtScenePixel(vp, W, H, onWater);
        const Vec4 top = vp * Vec4{0.0f, 5.0f, -6.0f, 1.0f};
        auto redness = [&](const std::vector<std::uint8_t>& px, std::size_t q) { return (int)px[q] - std::max((int)px[q + 1], (int)px[q + 2]); };
        // The rows with a clearly red pixel (the traced image's height on screen).
        auto redRows = [&](const std::vector<std::uint8_t>& px) {
            int rows = 0;
            for (int y = 0; y < H; ++y) {
                bool any = false;
                for (int x = 0; x < W && !any; ++x) any = redness(px, ((std::size_t)y * W + x) * 4) > 25;
                rows += any ? 1 : 0;
            }
            return rows;
        };
        const int rOn = redRows(on), rOff = redRows(off), rRip = redRows(rip);
        std::printf("  the block's lowest edge at clip y %.2f (above the view); the water at its mirror image: traced %d %d %d (red %d), without"
                    " the rays %d %d %d (red %d); water traced %d (%u draws), without the rays traced %d / %d; rows with red: flat %d,"
                    " rippled %d, without the rays %d\n",
                    top.y / top.w, on[at], on[at + 1], on[at + 2], redness(on, at), off[at], off[at + 1], off[at + 2], redness(off, at),
                    (int)stOn.rtWater, stOn.rtWaterDraws, (int)stOff.rayTraced, (int)stOff.rtWater, rOn, rRip, rOff);
        CHECK(top.y / top.w > 1.0f);
        CHECK(stOn.rayTraced && stOn.rtWater && stOn.rtWaterDraws == 1 && !stOff.rayTraced && !stOff.rtWater);
        CHECK(redness(on, at) >= 25);    // the block, red in the water
        CHECK(redness(off, at) < 10);    // without the rays: the environment's grey
        CHECK(rOff == 0 && rOn >= 3);
        CHECK(stRip.rtWater && rRip >= rOn + 3);   // the ripples' normals spread the traced image
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_rt_water_on.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_rt_water_off.png", rhitest::FlipRows(off.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_rt_water_ripples.png", rhitest::FlipRows(rip.data(), W, H), W, H);
        }
        SceneRenderer::WaterSurfaces() = waterKeep;
    }

    TEST_STEP("temporal anti-aliasing: a fast turn does not make edges shake more than without anti-aliasing");
    // (After the traced water step: run before it, this block's frames left the later traced water without its reflection
    // on Direct3D 11 (WARP); the cause is not found yet and has an issue of its own. The check itself is about TAA.)
    if (SceneRenderer* sc = r->Scene3D()) {
        const SceneRenderer::ScreenSettings keep = sc->Screen();
        const float black[4] = {0, 0, 0, 1};
        Scene s{"taa fast turn"};
        TaaBoxScene(s);
        const int W = 64;
        {   // A fast turn (the editor at 12 FPS: about 15 pixels a frame here) keeps little history, so the new frame shows: it
            // must not shake by its jitter. Each frame's error against its own 16-sample reference changes from one frame to
            // the next about as much as without anti-aliasing (68 against 71 here), not 1.5 times as much (110 before the jitter was undone).
            auto camAt = [&](int f, Vec3& e3) {
                const float a = 0.09f * (float)f;
                e3 = Vec3{4.0f * std::sin(a), 0.0f, 4.0f * std::cos(a)};
                return Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(e3, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            };
            auto run = [&](AntiAliasing mode) {
                sc->Screen().antiAliasing = mode;
                std::vector<int> lastErr;
                double change = 0; int n = 0;
                for (int f = 0; f < 16; ++f) {
                    Vec3 e3;
                    const Mat4 vp3 = camAt(f, e3);
                    const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp3, e3, W, W, black), W, W);
                    sc->Screen().antiAliasing = AntiAliasing::Off;
                    const std::vector<std::uint8_t> rf = Downsample4(rhitest::Bytes(r->RenderScene(s, vp3, e3, W * 4, W * 4, black), W * 4, W * 4), W);
                    sc->Screen().antiAliasing = mode;
                    std::vector<int> err(rf.size() / 4);
                    for (std::size_t i = 0; i < rf.size(); i += 4) err[i / 4] = (int)px[i] - (int)rf[i];
                    if (f >= 4)
                        for (std::size_t i = 0; i < err.size(); ++i)
                            if (rf[i * 4] > 20 && rf[i * 4] < 220) { change += std::abs(err[i] - lastErr[i]); ++n; }
                    lastErr = err;
                }
                return n ? change / n : 0.0;
            };
            const double flickNone = run(AntiAliasing::Off), flickTaa = run(AntiAliasing::Temporal);
            std::printf("  fast turn (about 15 pixels a frame): an edge pixel's error changes by %.1f a frame with TAA, %.1f without\n",
                        flickTaa, flickNone);
            CHECK(flickTaa < flickNone * 1.15);
            sc->Screen().antiAliasing = AntiAliasing::Temporal;
        }
        sc->Screen() = keep;
    }

    TEST_STEP("ray tracing: large pictures for people to look at (only with OKAY_TEST_SHOTS)");
    if (shots) {
        // Three small showcases at 960 x 540, each with ray tracing on and off, saved as okr_rt_<name>_large_on/off.png.
        const int W = 960, H = 540;
        auto add = [](Scene& s, const char* n, const Mesh& m, Vec3 pos, Vec3 scl, Color c) {
            GameObject* g = s.CreateGameObject(n);
            auto* mr = g->AddComponent<MeshRenderer>();
            mr->mesh = m; mr->color = c;
            g->transform->localPosition = pos; g->transform->localScale = scl;
            return mr;
        };
        auto shoot = [&](Scene& s, const char* name, Vec3 eye, Vec3 at) {
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 200.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            for (int on = 1; on >= 0; --on) {
                SceneRenderer::RayTracing() = on != 0;
                r->RenderScene(s, vp, eye, W, H, clear);   // settle (first-frame uploads)
                const auto t0 = std::chrono::steady_clock::now();
                std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
                std::printf("  %s, ray tracing %s: %.0f ms (traced %s, %u objects, %llu triangles)\n", name, on ? "on" : "off", ms,
                            st.rayTraced ? "yes" : "no", st.rtInstances, (unsigned long long)st.rtTriangles);
                if (on) CHECK(st.rayTraced);
                rhitest::SaveUpright(std::string(shots) + "/okr_rt_" + name + "_large_" + (on ? "on" : "off") + ".png",
                                     rhitest::FlipRows(px.data(), W, H), W, H);
            }
            SceneRenderer::RayTracing() = true;
            ShadowsEnabled() = wasOn;
        };
        {   // soft shadows: posts, a ball and a box under a low sun with wide Soft Edges
            Scene s{"rt showcase shadows"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 4; ++i)
                add(s, "Post", Mesh::Cube(1.0f), Vec3{-4.5f + i * 3.0f, 2.0f + i * 0.5f, -2.0f}, Vec3{0.3f, 4.0f + i, 0.3f}, Color::FromBytes(200, 190, 170));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 1.6f, 1.5f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(90, 140, 220));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{2.5f, 0.75f, 1.8f}, Vec3{1.5f, 1.5f, 1.5f}, Color::FromBytes(220, 120, 80));
            rtSun(s, 35.0f, 40.0f, 0.9f);
            shoot(s, "shadows", Vec3{0, 6, 11}, Vec3{0, 0.5f, 0});
        }
        {   // a mirror floor: a lit red banner hangs high ahead, above the top of the picture; the mirror shows it
            Scene s{"rt showcase mirror"};
            auto* fr = add(s, "Mirror", Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{40, 0.2f, 40}, Color::FromBytes(225, 225, 230));
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            add(s, "Banner", Mesh::Cube(1.0f), Vec3{0, 8.5f, -8.0f}, Vec3{14, 4.0f, 0.5f}, Color::FromBytes(220, 40, 40));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 0.8f, -1.0f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(60, 200, 90));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{1.8f, 0.6f, -2.5f}, Vec3{1.2f, 1.2f, 1.2f}, Color::FromBytes(70, 110, 230));
            rtSun(s, 40.0f, 180.0f, 0.3f);
            shoot(s, "mirror", Vec3{0, 2.2f, 7.0f}, Vec3{0, 0, -3.0f});
        }
        {   // ambient occlusion: a box against a wall in soft, mostly ambient light
            Scene s{"rt showcase occlusion"};
            AddLightFloor(s, 30.0f);
            add(s, "Wall", Mesh::Cube(1.0f), Vec3{0, 2.0f, -3.0f}, Vec3{12, 4.0f, 0.4f}, Color::FromBytes(220, 220, 220));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{-1.5f, 0.6f, -2.2f}, Vec3{1.2f, 1.2f, 1.2f}, Color::FromBytes(220, 220, 220));
            add(s, "Step", Mesh::Cube(1.0f), Vec3{1.8f, 0.3f, -1.6f}, Vec3{2.0f, 0.6f, 2.4f}, Color::FromBytes(220, 220, 220));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{0.3f, 0.5f, 0.2f}, Vec3{1, 1, 1}, Color::FromBytes(220, 220, 220));
            GameObject* sun = rtSun(s, 70.0f, 30.0f, 0.5f);
            sun->GetComponent<Light>()->intensity = 0.25f;
            shoot(s, "occlusion", Vec3{0, 3.5f, 6.5f}, Vec3{0, 0.8f, -1.5f});
        }
        {   // round 2: a mirror floor showing a checkered banner above the view, a smooth ball and a warm lamp
            Image check(8, 8);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check.SetPixel(x, y, ((x + y) & 1) ? Color::FromBytes(240, 200, 40) : Color::FromBytes(30, 60, 200));
            RegisterTexture("@okr_rt_check", check);
            Scene s{"rt showcase hits"};
            auto* fr = add(s, "Mirror", Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{40, 0.2f, 40}, Color::FromBytes(225, 225, 230));
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            auto* banner = add(s, "Banner", Mesh::Cube(1.0f), Vec3{0, 8.5f, -8.0f}, Vec3{14, 4.0f, 0.5f}, Color::FromBytes(255, 255, 255));
            banner->texture = "@okr_rt_check";
            banner->tiling = Vec2{4.0f, 1.0f};
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 0.8f, -1.0f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(230, 230, 230));
            GameObject* l = s.CreateGameObject("Lamp");
            auto* li = l->AddComponent<Light>();
            li->type = Light::Type::Point;
            li->color = Color::FromBytes(255, 150, 60);
            li->intensity = 4.0f;
            li->range = 6.0f;
            l->transform->localPosition = Vec3{1.5f, 1.2f, -2.0f};
            rtSun(s, 40.0f, 180.0f, 0.3f);
            shoot(s, "hits", Vec3{0, 2.2f, 7.0f}, Vec3{0, 0, -3.0f});
        }
        {   // round 2: a lamp among pillars, its shadows traced (on) or drawn into tiles (off)
            Scene s{"rt showcase local"};
            AddLightFloor(s, 30.0f);
            for (int i = 0; i < 6; ++i) {
                const float a = i * 1.0472f;
                add(s, "Pillar", Mesh::Cube(1.0f), Vec3{2.2f * std::cos(a), 1.0f, 2.2f * std::sin(a)}, Vec3{0.4f, 2.0f, 0.4f}, Color::FromBytes(210, 200, 190));
            }
            GameObject* l = s.CreateGameObject("Lamp");
            auto* li = l->AddComponent<Light>();
            li->type = Light::Type::Point;
            li->color = Color::FromBytes(255, 220, 170);
            li->intensity = 3.0f;
            li->range = 12.0f;
            li->shadowSoftness = 0.6f;
            l->transform->localPosition = Vec3{0, 1.2f, 0};
            GameObject* sun = rtSun(s, 60.0f, 30.0f, 0.3f);
            sun->GetComponent<Light>()->intensity = 0.1f;
            shoot(s, "local", Vec3{0, 9, 8}, Vec3{0, 0, 0});
        }
        {   // round 2: a block skinned on the GPU, posed away from its bind place: its traced shadow follows the pose
            Scene s{"rt showcase skinned"};
            AddLightFloor(s, 30.0f);
            GameObject* rig = s.CreateGameObject("Rig");
            GameObject* bone = s.CreateGameObject("Bone");
            bone->transform->SetParent(rig->transform);
            auto* mr = rig->AddComponent<MeshRenderer>();
            Mesh body = Mesh::Sphere(0.5f, 24, 16);
            for (Vec3& v : body.vertices) v = Vec3{v.x * 1.2f, v.y * 2.4f + 1.6f, v.z * 1.2f};
            mr->mesh = body;
            mr->color = Color::FromBytes(90, 160, 230);
            auto* sk = rig->AddComponent<SkinnedMesh>();
            sk->bind = body;
            sk->jointIdx.assign(body.vertices.size(), {0, 0, 0, 0});
            sk->jointWt.assign(body.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
            sk->joints = {bone->transform};
            sk->inverseBind = {Mat4::Identity()};
            rtSun(s, 45.0f, 30.0f, 0.5f);
            const bool gpuSkin = SkinnedMesh::GpuSkinning();
            SkinnedMesh::GpuSkinning() = r->SupportsGpuSkinning();
            s.Start();
            bone->transform->localPosition = Vec3{2.0f, 0, 0};
            bone->transform->localRotation = Quat::Euler(0, 0, 25.0f);
            s.Update(0.0f);
            sk->Skin();
            shoot(s, "skinned", Vec3{0, 6, 9}, Vec3{0.8f, 0.8f, 0});
            SkinnedMesh::GpuSkinning() = gpuSkin;
        }
        {   // ray-traced global illumination: the box room with the sun through the ceiling's window, GI on and off
            Scene s{"rt showcase gi"};
            giRoom(s, 50.0f, -80.0f);
            const Vec3 eye{0, 1.5f, 2.6f};
            const Mat4 vp = Mat4::Perspective(70.0f, (float)W / H, 0.05f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.9f, -1.0f}, Vec3{0, 1, 0});
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            for (int on = 1; on >= 0; --on) {
                SceneRenderer::RayTracedGI() = on != 0;
                for (int k = 0; k < 20; ++k) r->RenderScene(s, vp, eye, W, H, clear);   // the probes settle
                const auto t0 = std::chrono::steady_clock::now();
                std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
                std::printf("  gi room, GI %s: %.0f ms (%u probes, %u updated)\n", on ? "on" : "off", ms, st.rtGIProbes, st.rtGIUpdated);
                rhitest::SaveUpright(std::string(shots) + "/okr_rt_gi_room_large_" + (on ? "on" : "off") + ".png",
                                     rhitest::FlipRows(px.data(), W, H), W, H);
            }
            SceneRenderer::RayTracedGI() = giDefault;
            ShadowsEnabled() = wasOn;
        }
        {   // third round: a noisy still (no history, one frame) against the denoised picture, and glossy reflections at three
            // roughness levels
            Scene s{"rt showcase v2"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 4; ++i)
                add(s, "Post", Mesh::Cube(1.0f), Vec3{-4.5f + i * 3.0f, 2.0f + i * 0.5f, -2.0f}, Vec3{0.3f, 4.0f + i, 0.3f}, Color::FromBytes(200, 190, 170));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 1.6f, 1.5f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(90, 140, 220));
            rtSun(s, 35.0f, 40.0f, 1.0f);
            const Vec3 eye{0, 6, 11};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0.5f, 0}, Vec3{0, 1, 0});
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            const float keep = SceneRenderer::RayTracedHistory();
            SceneRenderer::RayTracedHistory() = 0.0f;
            std::vector<std::uint8_t> noisy = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            SceneRenderer::RayTracedHistory() = keep;
            std::vector<std::uint8_t> clean;
            for (int k = 0; k < 12; ++k) clean = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_rt_denoise_v2_noisy.png", rhitest::FlipRows(noisy.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_rt_denoise_v2_denoised.png", rhitest::FlipRows(clean.data(), W, H), W, H);
            ShadowsEnabled() = wasOn;
        }
        {
            const float shine[3] = {2000.0f, 60.0f, 6.0f};
            const char* names[3] = {"smooth", "glossy", "rough"};
            for (int k = 0; k < 3; ++k) {
                Scene s{"rt showcase glossy"};
                auto* fr = add(s, "Floor", Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{40, 0.2f, 40}, Color::FromBytes(225, 225, 230));
                fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = shine[k];
                add(s, "Banner", Mesh::Cube(1.0f), Vec3{0, 8.5f, -8.0f}, Vec3{14, 4.0f, 0.5f}, Color::FromBytes(220, 40, 40));
                add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 0.8f, -1.0f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(60, 200, 90));
                add(s, "Box", Mesh::Cube(1.0f), Vec3{1.8f, 0.6f, -2.5f}, Vec3{1.2f, 1.2f, 1.2f}, Color::FromBytes(70, 110, 230));
                rtSun(s, 40.0f, 180.0f, 0.3f);
                const Vec3 eye{0, 2.2f, 7.0f};
                const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -3.0f}, Vec3{0, 1, 0});
                s.Start(); s.Update(0.0f);
                ApplySceneLight(s);
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 12; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
                rhitest::SaveUpright(std::string(shots) + "/okr_rt_glossy_v2_" + names[k] + ".png", rhitest::FlipRows(px.data(), W, H), W, H);
            }
        }
    } else {
        std::printf("  (OKAY_TEST_SHOTS not set: not drawn)\n");
    }

    TEST_STEP("everything at once: the courtyard with ray tracing, GI, decals, glass, clear coat, sky, clouds, TAA, SSR, fog");
    CombinationTest(*r, shots, clear);
    TEST_STEP("the courtyard showcase at 1280 x 720, everything on and off (only with OKAY_TEST_SHOTS)");
    CourtyardShowcase(*r, shots, clear);

    // ---- camera effects (PostPasses; CameraEffects.hpp): measured against their formulas ----
    {
        const int CW = 128, CH = 96;
        const Vec3 cEye{0, 0, 5.0f};
        const Mat4 cVp = Mat4::Perspective(40.0f, (float)CW / CH, 0.1f, 100.0f) * Mat4::LookAt(cEye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        SceneRenderer* cs = r->Scene3D();
        // A scene in the HDR chain (the filmic switch on) with the plain curve: the picture is clamp(light x exposure) ^ (1 / 2.2).
        auto camScene = [](Scene& s) {
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = true;
            s.renderSettings.post.tonemap = Scene::RenderSettings::PostSettings::TonemapNone;
            s.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>()->intensity = 0.0f;
        };
        auto unlitBox = [](Scene& s, const char* name, Color c, Vec3 at, Vec3 scale) {
            GameObject* g = s.CreateGameObject(name);
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f); m->unlit = true; m->color = c;
            g->transform->localPosition = at; g->transform->localScale = scale;
            return g;
        };
        auto frame = [&](Scene& s) {
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            return rhitest::Bytes(r->RenderScene(s, cVp, cEye, CW, CH, clear), CW, CH);
        };
        auto at = [&](int x, int y) { return ((std::size_t)y * CW + (std::size_t)x) * 4; };
        auto lin = [](std::uint8_t v) { return std::pow(v / 255.0, 2.2); };

        TEST_STEP("automatic exposure: the histogram's exposure on the first frame, then the eye adapts at its rate");
        if (cs && r->GetDevice()->GetComputeCaps().compute) {
            const float keepSec = SceneRenderer::ExposureFrameSeconds();
            SceneRenderer::ExposureFrameSeconds() = 0.1f;
            cs->ResetExposure();
            Scene s{"exposure"};
            camScene(s);
            s.renderSettings.post.autoExposure = true;
            s.renderSettings.post.adaptationSpeed = 1.5f;
            GameObject* wall = unlitBox(s, "Wall", Color{0.5f, 0.5f, 0.5f, 1.0f}, Vec3{0, 0, -1}, Vec3{40, 40, 0.1f});
            // What the passes compute (CameraEffects.hpp): every pixel one luminance L (lit's linear light: colour ^ 2.2).
            auto expect = [&](float log2Adapted, float L) {
                const float e = camfx::ExposureForLuminance(std::pow(2.0f, log2Adapted), 0.0f);
                return 255.0f * std::pow(std::min(L * e, 1.0f), 1.0f / 2.2f);
            };
            const float L1 = std::pow(0.5f, 2.2f), L2 = std::pow(0.85f, 2.2f);
            const float m1 = camfx::BinLog2(camfx::BinOf(L1)), m2 = camfx::BinLog2(camfx::BinOf(L2));
            const std::vector<std::uint8_t> f0 = frame(s);
            const int c0 = f0[at(CW / 2, CH / 2)];
            std::printf("  first frame: %d (expected %.1f: luminance %.3f, bin centre 2^%.3f); exposure ran %d\n", c0, expect(m1, L1), L1, m1,
                        (int)cs->LastStats().autoExposure);
            CHECK(cs->LastStats().autoExposure);
            CHECK(std::fabs(c0 - expect(m1, L1)) <= 2.0f);
            // Brighter: the measured luminance jumps, the adapted one follows 1 - exp(-0.1 x 1.5) of the way a frame.
            wall->GetComponent<MeshRenderer>()->color = Color{0.85f, 0.85f, 0.85f, 1.0f};
            float adapted = m1;
            float worst = 0.0f;
            int last = 0;
            for (int f = 1; f <= 30; ++f) {
                adapted = camfx::AdaptLog2(adapted, m2, 0.1f, 1.5f);
                const std::vector<std::uint8_t> px = frame(s);
                last = px[at(CW / 2, CH / 2)];
                const float want = expect(adapted, L2);
                worst = std::max(worst, std::fabs(last - want));
                if (f == 1 || f == 5 || f == 30) std::printf("  frame %d after the change: %d (expected %.1f)\n", f, last, want);
            }
            CHECK(worst <= 2.0f);
            CHECK(std::fabs(last - expect(m2, L2)) <= 2.0f);   // converged
            // Darker again: half the speed.
            wall->GetComponent<MeshRenderer>()->color = Color{0.5f, 0.5f, 0.5f, 1.0f};
            const std::vector<std::uint8_t> d1 = frame(s);
            const float wantDark = expect(camfx::AdaptLog2(adapted, m1, 0.1f, 1.5f), L1);
            std::printf("  one frame after going darker: %d (expected %.1f; adapting at half the speed)\n", d1[at(CW / 2, CH / 2)], wantDark);
            CHECK(std::fabs(d1[at(CW / 2, CH / 2)] - wantDark) <= 2.0f);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_cam_exposure.png", rhitest::FlipRows(d1.data(), CW, CH), CW, CH);
            SceneRenderer::ExposureFrameSeconds() = keepSec;
        } else {
            std::printf("  SKIP: no compute on this device\n");
        }

        TEST_STEP("physically based bloom: light moved, not added (energy kept), spread past the object, no fireflies");
        if (cs) {
            // A bright square on black, emissive (lit, linear light): its light, decoded from the picture, summed.
            auto glowScene = [&](Scene& s, float strength, float size, bool bloom) {
                camScene(s);
                GameObject* g = s.CreateGameObject("Glow");
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = Color::Black; m->specular = 0.0f;
                m->emissive = Color{1.0f, 1.0f, 1.0f, 1.0f}; m->emissiveStrength = strength;
                g->transform->localScale = Vec3{size, size, 0.05f};
                unlitBox(s, "Back", Color::Black, Vec3{0, 0, -2}, Vec3{40, 40, 0.1f});
                s.renderSettings.post.bloom = bloom;
                s.renderSettings.post.bloomIntensity = 4.5f;   // strength 0.3 (CameraEffects.hpp BloomStrength)
            };
            auto energy = [&](const std::vector<std::uint8_t>& px, double* outside) {
                double sum = 0.0, out = 0.0;
                for (int y = 0; y < CH; ++y)
                    for (int x = 0; x < CW; ++x) {
                        const double v = lin(px[at(x, y)]);
                        sum += v;
                        if (std::abs(x - CW / 2) > 12 || std::abs(y - CH / 2) > 12) out += v;
                    }
                if (outside) *outside = out;
                return sum;
            };
            Scene a{"no bloom"}, b{"bloom"};
            glowScene(a, 0.5f, 0.6f, false);
            glowScene(b, 0.5f, 0.6f, true);
            double outA = 0, outB = 0;
            const std::vector<std::uint8_t> pa = frame(a);
            const std::vector<std::uint8_t> pb = frame(b);
            const double ea = energy(pa, &outA), eb = energy(pb, &outB);
            std::printf("  light in the picture without bloom %.2f, with %.2f (ratio %.3f); outside the square %.2f -> %.2f; physical %d\n",
                        ea, eb, eb / ea, outA, outB, (int)cs->LastStats().physicalBloom);
            CHECK(cs->LastStats().physicalBloom);
            CHECK(std::fabs(eb / ea - 1.0) < 0.04);   // energy kept (the frame's edges lose a little)
            CHECK(outB > outA + 0.05 * ea);           // and spread out
            // Fireflies: a dot about a pixel wide made 10 x brighter should not glow 10 x more, and the more it is made
            // brighter the less its glow grows (the first halving weighs each box by 1 / (1 + luma), so one very bright
            // pixel cannot flood its neighbourhood or flicker it as it moves between pixels).
            auto halo = [&](float strength, float size) {
                Scene d{"dot"};
                glowScene(d, strength, size, true);
                double h = 0;
                energy(frame(d), &h);
                return h;
            };
            const double dot6 = halo(6.0f, 0.06f), dot60 = halo(60.0f, 0.06f), dot600 = halo(600.0f, 0.06f);
            const double hc = halo(4.0f, 0.12f), hd = halo(40.0f, 0.12f);
            std::printf("  the glow of a pixel-wide dot at 6: %.3f, at 60: %.3f, at 600: %.3f (ratios %.2f, %.2f); a 3-pixel square at 4: %.3f,"
                        " at 40: %.3f (ratio %.2f)\n", dot6, dot60, dot600, dot60 / std::max(dot6, 1e-9), dot600 / std::max(dot60, 1e-9),
                        hc, hd, hd / std::max(hc, 1e-9));
            // Each 10 x brighter step glows less than 10 x more, and less with every step (it saturates).
            CHECK(dot6 > 0.0 && dot60 > dot6 && dot60 / dot6 < 9.0);
            CHECK(dot600 / dot60 < dot60 / dot6 && dot600 / dot60 < 6.0);
            CHECK(hd > hc && hd / std::max(hc, 1e-9) < 9.0);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_bloom_off.png", rhitest::FlipRows(pa.data(), CW, CH), CW, CH);
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_bloom_on.png", rhitest::FlipRows(pb.data(), CW, CH), CW, CH);
            }
        }

        TEST_STEP("depth of field from the lens: a line's blur matches the thin-lens circle of confusion; in focus it stays sharp");
        if (cs) {
            // A thin white upright line on a black wall far behind; the lens focused at 5 m (on the line) or at 2 m.
            auto lineAt = [&](float focus, float fStop, std::vector<std::uint8_t>& px) {
                Scene s{"dof"};
                camScene(s);
                unlitBox(s, "Line", Color::White, Vec3{0, 0, 0}, Vec3{0.05f, 3.0f, 0.05f});
                unlitBox(s, "Back", Color::Black, Vec3{0, 0, -60}, Vec3{200, 200, 0.1f});
                auto& p = s.renderSettings.post;
                p.dof = true; p.dofFocus = focus; p.dofFStop = fStop; p.dofFocalLength = 50.0f; p.dofSensorHeight = 24.0f;
                px = frame(s);
                // The width: columns of the middle row brighter than 2 % of the row's brightest.
                const std::size_t row = (std::size_t)(CH / 2);
                double peak = 0.0;
                for (int x = 0; x < CW; ++x) peak = std::max(peak, lin(px[(row * CW + x) * 4]));
                int n = 0;
                for (int x = 0; x < CW; ++x) n += lin(px[(row * CW + x) * 4]) > 0.02 * peak;
                return n;
            };
            std::vector<std::uint8_t> sharp, soft;
            const int wSharp = lineAt(5.0f, 1.4f, sharp);
            const float lineW = (float)wSharp;   // the line's own width in pixels
            const bool bokehRan = cs->LastStats().bokeh;
            const int wSoft = lineAt(0.7f, 1.4f, soft);
            const float coc = dof::ThinLensCoc(5.0f, 0.7f, 50.0f, 1.4f, 24.0f, (float)CH);
            const float maxCoc = std::max(12.0f, CH * 0.06f);
            const float want = std::min(coc, maxCoc);
            std::printf("  in focus: %d columns; focused at 0.7 m: %d columns (circle %.1f px, the largest drawn %.1f); bokeh %d\n",
                        wSharp, wSoft, coc, maxCoc, (int)bokehRan);
            CHECK(bokehRan);
            std::printf("  camera-effect draws with a texture slot left unbound: %u\n", cs->CameraEffectsUnboundDraws());
            CHECK(cs->CameraEffectsUnboundDraws() == 0);   // OpenGL hides a missing binding (Direct3D 11 read zero depth)
            CHECK(wSharp <= 3);
            CHECK(std::fabs(wSoft - (want + lineW)) <= std::max(3.0f, want * 0.25f));
            // A smaller aperture (f/8) focused nearer the line: its circle is a small fraction of a pixel.
            std::vector<std::uint8_t> f8;
            const int w8 = lineAt(4.0f, 8.0f, f8);
            const float coc8 = dof::ThinLensCoc(5.0f, 4.0f, 50.0f, 8.0f, 24.0f, (float)CH);
            std::printf("  f/8 focused at 4 m: %d columns (circle %.2f px)\n", w8, coc8);
            CHECK(std::fabs(w8 - (coc8 + lineW)) <= 3.0f);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_dof_sharp.png", rhitest::FlipRows(sharp.data(), CW, CH), CW, CH);
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_dof_soft.png", rhitest::FlipRows(soft.data(), CW, CH), CW, CH);
            }
        }

        TEST_STEP("motion blur: a moving box's edge spreads over its motion x the shutter; a still one stays sharp");
        if (cs) {
            auto edgeWidth = [&](const std::vector<std::uint8_t>& px) {
                const std::size_t row = (std::size_t)(CH / 2);
                int n = 0;
                for (int x = 0; x < CW; ++x) { const int v = px[(row * CW + x) * 4]; n += v > 25 && v < 230; }
                return n;   // both edges
            };
            auto run = [&](bool blur, float dx, std::vector<std::uint8_t>& last) {
                Scene s{"motion"};
                camScene(s);
                GameObject* box = unlitBox(s, "Box", Color::White, Vec3{0, 0, 0}, Vec3{1.0f, 1.0f, 0.2f});
                unlitBox(s, "Back", Color::Black, Vec3{0, 0, -3}, Vec3{40, 40, 0.1f});
                s.renderSettings.post.motionBlur = blur;
                s.renderSettings.post.motionBlurShutter = 0.5f;
                frame(s);
                box->transform->localPosition = Vec3{dx, 0, 0};
                s.Update(0.0f);
                last = rhitest::Bytes(r->RenderScene(s, cVp, cEye, CW, CH, clear), CW, CH);
            };
            std::vector<std::uint8_t> still, moving, plain;
            run(true, 0.0f, still);
            run(true, 0.3f, moving);
            const bool ran = cs->LastStats().motionBlur;
            run(false, 0.3f, plain);
            // The box moved 0.3 units at 5 m: in pixels, from the projection.
            auto colOf = [&](float x) { const Vec4 c = cVp * Vec4{x, 0.0f, 0.0f, 1.0f}; return (c.x / c.w * 0.5f + 0.5f) * CW; };
            const float movePx = colOf(0.3f) - colOf(0.0f);
            const int ws = edgeWidth(still), wm = edgeWidth(moving), wp = edgeWidth(plain);
            std::printf("  edge pixels: still %d, moving %.1f px a frame without blur %d, with blur %d (expected about 2 x 0.8 x %.1f); ran %d\n",
                        ws, movePx, wp, wm, movePx * 0.5f, (int)ran);
            CHECK(ran);
            CHECK(ws <= 4 && wp <= 4);
            // Each edge ramps over the smear (motion x shutter) on both sides of it; 10 % .. 90 % of the ramp is 0.8 of it.
            CHECK(std::fabs(wm - 2.0f * 0.8f * movePx * 0.5f) <= 3.0f);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_cam_motion_blur.png", rhitest::FlipRows(moving.data(), CW, CH), CW, CH);
            // The player's "Motion blur" switch (DisplaySettings) off: the renderer follows it and the scene's blur is not
            // drawn; on again, it is. (The rest of this test's screen settings kept: only the camera switches are taken.)
            const SceneRenderer::ScreenSettings keep = cs->Screen();
            auto follow = [&]() {
                cs->FollowSettingsNow();
                const CameraEffectSwitches cam = cs->Screen().camera;
                cs->Screen() = keep;
                cs->Screen().camera = cam;
            };
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::MotionBlur, 0));
            follow();
            std::vector<std::uint8_t> switchedOff, switchedOn;
            run(true, 0.3f, switchedOff);
            const bool ranOff = cs->LastStats().motionBlur;
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::MotionBlur, 1));
            follow();
            run(true, 0.3f, switchedOn);
            const bool ranOn = cs->LastStats().motionBlur;
            std::printf("  the Motion blur switch: off %d edge pixels (ran %d), on %d (ran %d)\n", edgeWidth(switchedOff), (int)ranOff,
                        edgeWidth(switchedOn), (int)ranOn);
            CHECK(!ranOff && edgeWidth(switchedOff) <= 4 && ranOn && std::abs(edgeWidth(switchedOn) - wm) <= 2);
            DisplaySettings::ClearRendererChoices();
            cs->FollowSettingsNow();
            cs->Screen() = keep;
        }

        TEST_STEP("round 8: the sky moves with the camera's turning (motion blur smears it, TAA keeps the sun sharp)");
        if (cs) {
            // The procedural sky with its sun disc, nothing else in view; the camera stands still and turns 1.5 degrees a
            // frame. Before round 8 the motion picture was empty over the sky (no surface: no motion), so motion blur left
            // it as it was and TAA read the history at the same pixel (the sun left a trail). Now the sky's motion is the
            // camera's rotation (SceneRenderer::DrawSkyMotion).
            int SW = 160, SH = 96;
            auto run = [&](bool sky, bool blur, bool taa, float turnDeg, SceneRenderer::Stats* st) {
                Scene s{"turning sky"};
                s.renderSettings.skybox = true;
                s.renderSettings.skyMode = Scene::RenderSettings::SkyProcedural;
                s.renderSettings.skySunDisc = 3.0f;
                s.renderSettings.skySunHalo = 0.0f;   // a sharp disc: an edge the blur can show
                s.renderSettings.tonemap = true;   // the HDR chain with its filmic curve (the sky not clipped to white)
                s.renderSettings.post.motionBlur = blur;
                s.renderSettings.post.motionBlurShutter = 0.5f;
                GameObject* sun = s.CreateGameObject("Sun");
                sun->AddComponent<Light>()->intensity = 0.6f;
                sun->transform->localRotation = Quat::Euler(20.0f, 30.0f, 0.0f);
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 toSun = sun->transform->Forward() * -1.0f;
                const float baseYaw = std::atan2(toSun.x, -toSun.z), pitch = std::asin(std::max(-1.0f, std::min(1.0f, toSun.y)));
                const SceneRenderer::ScreenSettings keep = cs->Screen();
                cs->Screen().skyMotion = sky;
                cs->Screen().antiAliasing = taa ? AntiAliasing::Temporal : AntiAliasing::Off;
                const Vec3 eyeS{0, 1, 0};
                std::vector<std::uint8_t> px;
                const int frames = taa ? 12 : 3;
                for (int f = 0; f < frames; ++f) {
                    // Turning right and up (across the sky's height gradient too); the sun ends near the middle of the picture.
                    const float yaw = baseYaw + (float)(f - frames + 1) * turnDeg * 0.0174533f;
                    const float pit = pitch + (float)(f - frames + 1) * turnDeg * 0.0174533f;
                    const Vec3 look{std::sin(yaw) * std::cos(pit), std::sin(pit), -std::cos(yaw) * std::cos(pit)};
                    const Mat4 vpS = Mat4::Perspective(50.0f, (float)SW / SH, 0.1f, 100.0f) * Mat4::LookAt(eyeS, eyeS + look, Vec3{0, 1, 0});
                    px = rhitest::Bytes(r->RenderScene(s, vpS, eyeS, SW, SH, clear), SW, SH);
                }
                if (st) *st = cs->LastStats();
                cs->Screen() = keep;
                return px;
            };
            auto meanDiff = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
                double e = 0.0;
                for (std::size_t i = 0; i < a.size(); i += 4) e += std::fabs(Luma(a, i) - Luma(b, i));
                return e / (double)(a.size() / 4);
            };
            auto changed = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
                int n = 0;
                for (std::size_t i = 0; i < a.size(); i += 4) n += std::fabs(Luma(a, i) - Luma(b, i)) > 8.0;
                return n;
            };
            auto bright = [&](const std::vector<std::uint8_t>& a) {
                int n = 0;
                for (std::size_t i = 0; i < a.size(); i += 4) n += Luma(a, i) > 235.0;
                return n;
            };
            SceneRenderer::Stats stOn{}, stOff{};
            const std::vector<std::uint8_t> plain = run(true, false, false, 1.5f, nullptr);
            const std::vector<std::uint8_t> blurOn = run(true, true, false, 4.0f, &stOn);
            const std::vector<std::uint8_t> blurOff = run(false, true, false, 4.0f, &stOff);
            const std::vector<std::uint8_t> stillBlur = run(true, true, false, 0.0f, nullptr);
            const std::vector<std::uint8_t> stillPlain = run(true, false, false, 0.0f, nullptr);
            // Against the still camera's blurred frame at the same final pose (the chain with motion blur on is the same
            // picture there; a frame without it may skip the chain): only the motion differs.
            const int dOn = changed(blurOn, stillBlur), dOff = changed(blurOff, stillBlur);
            std::printf("  motion blur, the camera turning 4 degrees a frame, against a still camera's blurred frame (pixels changed by"
                        " more than 8 grey levels): with the sky's motion %d, without (before) %d; sun pixels %d; sky motion drawn %d / %d\n",
                        dOn, dOff, bright(plain), (int)stOn.skyMotion, (int)stOff.skyMotion);
            double meanL = 0.0;
            for (std::size_t i = 0; i < plain.size(); i += 4) meanL += Luma(plain, i);
            std::printf("  motion blur ran %d / %d; the sky's mean grey %.1f\n", (int)stOn.motionBlur, (int)stOff.motionBlur,
                        meanL / (double)(plain.size() / 4));
            CHECK(bright(plain) > 10);   // the sun is in view
            CHECK(stOn.motionBlur && stOff.motionBlur);
            CHECK(stOn.skyMotion && !stOff.skyMotion);
            CHECK(dOff <= 5);
            CHECK(dOn > dOff + 40);   // the disc's edge smeared along its motion (about 13 pixels a frame x the shutter 0.5)
            // TAA: against the same last frame without anti-aliasing, the sun's trail of the old history is gone.
            const std::vector<std::uint8_t> taaOn = run(true, false, true, 1.5f, nullptr);
            const std::vector<std::uint8_t> taaOff = run(false, false, true, 1.5f, nullptr);
            const std::vector<std::uint8_t> taaStill = run(true, false, true, 0.0f, nullptr);
            const double tOn = meanDiff(taaOn, plain), tOff = meanDiff(taaOff, plain), tStill = meanDiff(taaStill, stillPlain);
            std::printf("  TAA against the frame without it, turning: with the sky's motion %.2f, without (before) %.2f; still %.2f\n",
                        tOn, tOff, tStill);
            // Margins: TAA softens the disc's edge a little even when still (Catmull-Rom history; WARP and llvmpipe differ
            // in the last bit), so "as close as a still camera" is 1.5x plus 0.3 grey levels.
            CHECK(tOn < tStill * 1.5 + 0.3);
            CHECK(tOn < tOff * 0.7);
            if (shots) {
                SW = 480; SH = 288;
                const std::vector<std::uint8_t> bigOn = run(true, true, false, 4.0f, nullptr), bigOff = run(false, true, false, 4.0f, nullptr);
                rhitest::SaveUpright(std::string(shots) + "/okr_r8_sky_blur.png", rhitest::FlipRows(bigOn.data(), SW, SH), SW, SH);
                rhitest::SaveUpright(std::string(shots) + "/okr_r8_sky_blur_before.png", rhitest::FlipRows(bigOff.data(), SW, SH), SW, SH);
            }
        }

        TEST_STEP("colour grading through a 3D look-up table (a strip picture and a .cube file); film grain of mean 0");
        if (cs) {
            // An inverting table, 8 x 8 x 8: every colour to 1 - itself.
            const int N = 8;
            Image strip(N * N, N);
            for (int b = 0; b < N; ++b)
                for (int g = 0; g < N; ++g)
                    for (int rr = 0; rr < N; ++rr)
                        strip.SetPixel(b * N + rr, g, Color{1.0f - rr / (float)(N - 1), 1.0f - g / (float)(N - 1), 1.0f - b / (float)(N - 1), 1.0f});
            RegisterTexture("@okr_lut_invert", strip);
            auto grey = [&](const std::string& lut, float strength, float grain, std::vector<std::uint8_t>* keep) {
                Scene s{"lut"};
                camScene(s);
                unlitBox(s, "Wall", Color{0.3f, 0.5f, 0.7f, 1.0f}, Vec3{0, 0, -1}, Vec3{40, 40, 0.1f});
                s.renderSettings.post.gradingLut = lut; s.renderSettings.post.lutStrength = strength;
                s.renderSettings.post.filmGrain = grain;
                std::vector<std::uint8_t> px = frame(s);
                if (keep) *keep = px;
                return px;
            };
            const std::vector<std::uint8_t> base = grey("", 1.0f, 0.0f, nullptr);
            const std::vector<std::uint8_t> inv = grey("@okr_lut_invert", 1.0f, 0.0f, nullptr);
            const bool lutRan = cs->LastStats().colorLut;
            const std::vector<std::uint8_t> half = grey("@okr_lut_invert", 0.5f, 0.0f, nullptr);
            const std::size_t c = at(CW / 2, CH / 2);
            std::printf("  picture %d %d %d; through the inverting table %d %d %d; at half strength %d %d %d; ran %d (size %d)\n",
                        base[c], base[c + 1], base[c + 2], inv[c], inv[c + 1], inv[c + 2], half[c], half[c + 1], half[c + 2], (int)lutRan, cs->LutSize());
            CHECK(lutRan && cs->LutSize() == N);
            for (int k = 0; k < 3; ++k) {
                CHECK(std::abs((int)inv[c + k] - (255 - (int)base[c + k])) <= 3);
                CHECK(std::abs((int)half[c + k] - 128) <= 3);
            }
            // The same table as a .cube file (Adobe / Resolve text): the same picture.
            const std::string cube = tmpDir.Path("okr_invert.cube");
            {
                std::ofstream f(cube);
                f << "# inverting\nLUT_3D_SIZE 4\n";
                for (int b = 0; b < 4; ++b) for (int g = 0; g < 4; ++g) for (int rr = 0; rr < 4; ++rr)
                    f << 1.0 - rr / 3.0 << " " << 1.0 - g / 3.0 << " " << 1.0 - b / 3.0 << "\n";
            }
            const std::vector<std::uint8_t> invCube = grey(cube, 1.0f, 0.0f, nullptr);
            std::printf("  the .cube file: %d %d %d\n", invCube[c], invCube[c + 1], invCube[c + 2]);
            for (int k = 0; k < 3; ++k) CHECK(std::abs((int)invCube[c + k] - (int)inv[c + k]) <= 3);
            // Film grain: the mean stays, the pixels spread, the pattern moves from frame to frame.
            std::vector<std::uint8_t> g1, g2;
            grey("", 1.0f, 0.5f, &g1);
            const bool grainRan = cs->LastStats().filmGrain;
            grey("", 1.0f, 0.5f, &g2);
            double m0 = 0, m1 = 0, v1 = 0; int diff = 0;
            for (int i = 0; i < CW * CH; ++i) { m0 += base[(std::size_t)i * 4 + 1]; m1 += g1[(std::size_t)i * 4 + 1]; diff += g1[(std::size_t)i * 4 + 1] != g2[(std::size_t)i * 4 + 1]; }
            m0 /= CW * CH; m1 /= CW * CH;
            for (int i = 0; i < CW * CH; ++i) { const double d = g1[(std::size_t)i * 4 + 1] - m1; v1 += d * d; }
            const double sd = std::sqrt(v1 / (CW * CH));
            std::printf("  grain 0.5: mean green %.1f (without %.1f), spread %.1f, %d of %d pixels differ in the next frame; ran %d\n", m1, m0, sd, diff, CW * CH, (int)grainRan);
            CHECK(grainRan && std::fabs(m1 - m0) < 2.0 && sd > 3.0 && diff > CW * CH / 4);
            if (shots) {
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_lut.png", rhitest::FlipRows(inv.data(), CW, CH), CW, CH);
                rhitest::SaveUpright(std::string(shots) + "/okr_cam_grain.png", rhitest::FlipRows(g1.data(), CW, CH), CW, CH);
            }
        }
        // Large before / after pictures for people to look at (only with OKAY_SHOT_DIR or OKAY_TEST_SHOTS set).
        if (shots && cs) {
            TEST_STEP("camera effects showcase (960 x 540): before and after");
            const int SW = 960, SH = 540;
            const Vec3 sEye{0, 1.4f, 6.5f};
            const Mat4 sVp = Mat4::Perspective(40.0f, (float)SW / SH, 0.1f, 80.0f) * Mat4::LookAt(sEye, Vec3{0, 0.8f, 0}, Vec3{0, 1, 0});
            // A warm look as a strip table: a little more red, less blue, crushed blacks (written here, no outside data).
            const int N = 16;
            Image warm(N * N, N);
            for (int b = 0; b < N; ++b)
                for (int g = 0; g < N; ++g)
                    for (int rr = 0; rr < N; ++rr) {
                        const float R = rr / (float)(N - 1), G = g / (float)(N - 1), B = b / (float)(N - 1);
                        auto curve = [](float v) { return std::min(1.0f, std::max(0.0f, (v - 0.04f) / 0.96f)); };
                        warm.SetPixel(b * N + rr, g, Color{curve(std::pow(R, 0.9f)), curve(G), curve(std::pow(B, 1.15f) * 0.92f), 1.0f});
                    }
            RegisterTexture("@okr_lut_warm", warm);
            auto show = [&](bool after, bool moving, const char* name) {
                Scene s{"show"};
                s.renderSettings.skybox = true;
                s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
                s.renderSettings.skyTop = Color{0.25f, 0.4f, 0.75f, 1.0f};
                s.renderSettings.skyHorizon = Color{0.8f, 0.75f, 0.65f, 1.0f};
                s.renderSettings.skyBottom = Color{0.3f, 0.28f, 0.25f, 1.0f};
                s.renderSettings.tonemap = true;
                GameObject* fl = s.CreateGameObject("Floor");
                auto* fm = fl->AddComponent<MeshRenderer>();
                fm->mesh = Mesh::Cube(1.0f); fm->color = Color{0.45f, 0.45f, 0.48f, 1.0f}; fm->specular = 0.5f; fm->roughness = 0.35f;
                fl->transform->localScale = Vec3{30.0f, 0.2f, 30.0f}; fl->transform->localPosition = Vec3{0, -0.1f, 0};
                const Color cols[5] = {{0.8f, 0.15f, 0.1f, 1}, {0.9f, 0.7f, 0.2f, 1}, {0.2f, 0.6f, 0.3f, 1}, {0.2f, 0.35f, 0.85f, 1}, {0.85f, 0.85f, 0.85f, 1}};
                for (int k = 0; k < 5; ++k) {
                    GameObject* b = s.CreateGameObject("Ball");
                    auto* m = b->AddComponent<MeshRenderer>();
                    m->mesh = Mesh::Sphere(0.5f, 32, 48); m->color = cols[k]; m->specular = 0.5f; m->roughness = 0.25f;
                    b->transform->localPosition = Vec3{-2.4f + 1.2f * k, 0.5f, 1.5f - 2.2f * k};
                }
                GameObject* lamp = s.CreateGameObject("Lamp");
                auto* lm = lamp->AddComponent<MeshRenderer>();
                lm->mesh = Mesh::Sphere(0.18f, 24, 32); lm->color = Color::Black; lm->specular = 0.0f;
                lm->emissive = Color{1.0f, 0.75f, 0.45f, 1.0f}; lm->emissiveStrength = 25.0f;
                lamp->transform->localPosition = Vec3{0.6f, 1.6f, 0.2f};
                GameObject* mover = s.CreateGameObject("Mover");
                auto* mm = mover->AddComponent<MeshRenderer>();
                mm->mesh = Mesh::Cube(0.6f); mm->color = Color{0.9f, 0.9f, 0.95f, 1.0f}; mm->specular = 0.5f;
                mover->transform->localPosition = Vec3{-1.2f, 0.3f, 2.4f};
                GameObject* sun = s.CreateGameObject("Sun");
                auto* l = sun->AddComponent<Light>();
                l->intensity = 1.3f; l->ambient = 0.25f;
                sun->transform->localRotation = Quat::Euler(35.0f, 200.0f, 0);
                if (sun->transform->Forward().z > 0.0f) sun->transform->localRotation = Quat::Euler(35.0f, 20.0f, 0);
                auto& p = s.renderSettings.post;
                p.bloom = true; p.bloomIntensity = 1.2f;
                p.dof = after; p.dofFocus = 6.5f; p.dofFStop = 1.8f; p.dofFocalLength = 85.0f;
                p.autoExposure = after; p.exposureCompensation = 0.6f;
                p.gradingLut = after ? "@okr_lut_warm" : ""; p.lutStrength = 1.0f;
                p.filmGrain = after ? 0.12f : 0.0f;
                p.motionBlur = moving;
                s.renderSettings.vignette = after ? 0.35f : 0.0f;
                SceneRenderer::ScreenSettings keep = cs->Screen();
                if (!after) cs->Screen().camera = CameraEffectSwitches{false, false, false, false, false, false, false};
                cs->ResetExposure();
                s.Start();
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 12; ++f) {
                    if (moving) mover->transform->localPosition = Vec3{-1.2f + 0.08f * f, 0.3f, 2.4f};
                    s.Update(0.0f); ApplySceneLight(s);
                    px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
                }
                rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), SW, SH), SW, SH);
                cs->Screen() = keep;
            };
            const float keepSec = SceneRenderer::ExposureFrameSeconds();
            SceneRenderer::ExposureFrameSeconds() = 0.5f;
            show(false, false, "okr_camera_effects_before.png");
            show(true, false, "okr_camera_effects_after.png");
            show(true, true, "okr_camera_effects_motion_blur.png");
            SceneRenderer::ExposureFrameSeconds() = keepSec;
        }
    }

    TEST_STEP("round 9: running waves under TAA as sharp as a sea moved rigidly (the history's loss between its texels; foam rides the waves)");
    if (SceneRenderer* rs9 = r->Scene3D()) {
        // Round 8 left about 4 grey levels of TAA error on a running wave over still waves. The cause, measured: not the
        // waves' motion (a sea of still waves moved rigidly at the same speed on screen, about a pixel a frame, has the
        // same error) but the history read between its texels every frame: the filter's small loss of fine detail, kept
        // frame after frame (the history's weight 0.9), blurs anything moving (TaaSettings::subTexel); and a little from
        // the foam's break-up pattern standing still while the crests ran through it (now it rides them). The same sea
        // as round 8's step, its waves running toward the camera (the crests move down the picture); "moved": still
        // waves, the sea itself carried toward the camera by the phase speed each frame.
        auto runSea = [&](int count, float speed, float move, float subTexel) {
            return RunningSeaTaaError(*r, *rs9, count, speed, move, true, subTexel);
        };
        const float phase = std::sqrt(9.81f * 4.0f / 6.2831853f) / 30.0f;   // the 4 m wave's phase speed x one frame (1/30 s)
        const float sub = TaaSettings().subTexel;
        const double still1 = runSea(1, 0.0f, 0.0f, sub), moved1 = runSea(1, 0.0f, phase, sub), carried1 = runSea(1, 1.0f, 0.0f, sub);
        const double movedOld = runSea(1, 0.0f, phase, 0.0f), carriedOld = runSea(1, 1.0f, 0.0f, 0.0f);
        const double carried6 = runSea(6, 1.0f, 0.0f, sub), still6 = runSea(6, 0.0f, 0.0f, sub), carried6Old = runSea(6, 1.0f, 0.0f, 0.0f);
        std::printf("  TAA against the frame without it, one wave: still %.2f, the sea moved rigidly %.2f (history's full weight"
                    " between texels, before: %.2f), its waves running %.2f (before: %.2f); six waves still %.2f, running %.2f"
                    " (before: %.2f)\n", still1, moved1, movedOld, carried1, carriedOld, still6, carried6, carried6Old);
        // Every number is the mean over a whole jitter cycle (RunningSeaTaaError). One frame's error swings with its place
        // in the cycle, and the place depends on how many frames were drawn before this step: measured for the 8 places,
        // the moved sea 1.87 to 3.25 and the running wave 2.02 to 3.45 (before round 9's weighting: 3.69 to 4.10 and 3.97
        // to 4.35); with one frame each, and each sea a frame further along the cycle, the checks failed on Direct3D 11
        // and with OKAY_TEST_SHOTS, which draw a different number of frames before this step. Measured on llvmpipe with
        // 0 to 7 frames drawn before the step (the 8 places to start in): moved 2.46 to 2.53 (before: 3.94 to 4.10),
        // running 2.55 to 2.60 (before: 4.11 to 4.26); six waves running 2.11 to 2.14 (before: 4.32 to 4.37); the still
        // seas 0.71 to 1.15 and 0.45 to 0.77 (16 frames do not quite settle a still picture's history). Since each
        // measurement restarts the history and the cycle, one place only: still 0.85 and 0.48, moved 2.51 (before: 3.98),
        // running 2.59 (before: 4.16), six waves running 2.13 (before: 4.33); with OKAY_TEST_SHOTS they differ by 0.01 to
        // 0.04 here (0.86, 2.50, 2.58, 2.15; 3.95, 4.13, 4.37: something outside the history still differs). The checks: a
        // running wave within 1.3 x + 0.3 of the rigidly moved sea (the waves' own motion adds little now; before round 9
        // the foam added about 0.4), and the history's weighting takes at least a quarter off the error of each (measured:
        // 36 to 40 % off the moved sea and the running wave, half off the six waves). The moved sea's limit was 0.67,
        // set from one frame at a kind place of the cycle (0.55); over the cycle it is 0.60 to 0.64, so 0.75 as the others.
        // Margins for WARP (it rasterizes the crests a little differently): 15 % or more.
        CHECK(carried1 < moved1 * 1.3 + 0.3);
        CHECK(moved1 < movedOld * 0.75);
        CHECK(carried1 < carriedOld * 0.75);
        CHECK(carried6 < carried6Old * 0.75);
        CHECK(carried1 < still1 * 4.0 + 0.3);   // before round 9: 4.11 to 4.26 against 3.14 to 4.9 (the still sea's 0.71 to 1.15)
    }

    TEST_STEP("round 9: lens flare (ghosts and a halo of the bright parts, the sun's star while it shows; the switch turns it off)");
    if (SceneRenderer* fs = r->Scene3D()) {
        // CPU: the sun's place in the picture (camfx::SunInPicture) for a sun straight ahead and one behind the camera.
        {
            const Mat4 vpC = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(Vec3{0, 0, 0}, Vec3{0, 0, -1}, Vec3{0, 1, 0});
            const camfx::SunPlace ahead = camfx::SunInPicture(vpC.m, 0.0f, 0.0f, -1.0f, 0.01f);
            const camfx::SunPlace behind = camfx::SunInPicture(vpC.m, 0.0f, 0.0f, 1.0f, 0.01f);
            // tan(30 deg) to the side: the picture's right edge (60 degrees across).
            const camfx::SunPlace edge = camfx::SunInPicture(vpC.m, std::tan(0.5235988f), 0.0f, -1.0f, 0.01f);
            std::printf("  the sun ahead at (%.3f, %.3f) radius %.4f picture heights; at 30 degrees right u %.3f; behind: in front %d\n",
                        ahead.u, ahead.v, ahead.radius, edge.u, (int)behind.inFront);
            CHECK(ahead.inFront && std::fabs(ahead.u - 0.5f) < 1e-4f && std::fabs(ahead.v - 0.5f) < 1e-4f);
            CHECK(std::fabs(ahead.radius - std::tan(0.01f) / (2.0f * std::tan(0.5235988f))) < 1e-4f);
            CHECK(std::fabs(edge.u - 1.0f) < 1e-3f && camfx::FlareEdgeFade(edge) == 1.0f);
            CHECK(!behind.inFront && camfx::FlareEdgeFade(behind) == 0.0f);
            camfx::SunPlace out = ahead; out.u = 1.2f;
            CHECK(std::fabs(camfx::FlareEdgeFade(out) - 0.2f) < 1e-4f);
            CHECK(camfx::SunVisibility(ahead, 1.0f, [](float, float) { return true; }) == 1.0f);
            CHECK(camfx::SunVisibility(ahead, 1.0f, [&](float u, float) { return u > ahead.u; }) > 0.3f &&
                  camfx::SunVisibility(ahead, 1.0f, [&](float u, float) { return u > ahead.u; }) < 0.7f);
        }
        // GPU: the procedural sky (its air off: the gradient sky, the same on every device here) with its sun disc up and to
        // the right of the picture's centre; a wall can be put in front of the sun. The flare on (the scene's default)
        // against the same frame with the scene's flare off.
        const int FW = 192, FH = 108;
        const float black[4] = {0, 0, 0, 1};
        const SceneRenderer::ScreenSettings keepF = fs->Screen();
        fs->Screen().antiAliasing = AntiAliasing::Off;
        fs->Screen().camera.lensFlare = true;   // (off for the comparisons with the old renderer above)
        // The physical sky: its sun's disc is as bright as the sun (thousands), the gradient sky's only about 10 (its
        // ghosts barely show).
        fs->Screen().sky.atmosphere = true;
        const Vec3 eyeF{0, 1, 0};
        Vec3 toSunF;
        Mat4 vpF;
        auto shoot = [&](bool flare, bool wall, bool sunBehind, SceneRenderer::Stats* st) {
            Scene s{"flare"};
            s.renderSettings.skybox = true;
            s.renderSettings.skyMode = Scene::RenderSettings::SkyProcedural;
            s.renderSettings.skySunDisc = 2.0f;
            s.renderSettings.tonemap = true;
            s.renderSettings.post.lensFlare = flare;
            // Both frames through the HDR chain (an exposure a hair from 1 starts it): only the flare differs, not the path.
            // (Not with the sun behind: that frame checks the flare does not start the chain by itself.)
            s.renderSettings.post.exposure = sunBehind ? 1.0f : 1.001f;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.0f; sl->castShadows = false;
            sun->transform->localRotation = Quat::Euler(18.0f, 25.0f, 0.0f);
            toSunF = (sun->transform->Forward() * -1.0f).Normalized();
            if (wall) {   // square to the view, 3 m along the line to the sun
                GameObject* wgo = s.CreateGameObject("Wall");
                auto* wm = wgo->AddComponent<MeshRenderer>();
                wm->mesh = Mesh::Cube(1.0f); wm->color = Color::FromBytes(90, 90, 90);
                wgo->transform->localScale = Vec3{1.6f, 1.6f, 0.1f};
                wgo->transform->localPosition = eyeF + toSunF * 3.0f;
                wgo->transform->localRotation = Quat::LookRotation(toSunF * -1.0f, Vec3{0, 1, 0});
            }
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            // The camera looks 12 degrees left of and 7 degrees below the sun: the sun sits up and to the right of the centre.
            const float yaw = std::atan2(toSunF.x, -toSunF.z) - (sunBehind ? 3.1415927f : 0.2094395f);
            const float pit = std::asin(std::max(-1.0f, std::min(1.0f, toSunF.y))) - (sunBehind ? 0.0f : 0.1221730f);
            const Vec3 look{std::sin(yaw) * std::cos(pit), std::sin(pit), -std::cos(yaw) * std::cos(pit)};
            vpF = Mat4::Perspective(55.0f, (float)FW / FH, 0.1f, 100.0f) * Mat4::LookAt(eyeF, eyeF + look, Vec3{0, 1, 0});
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vpF, eyeF, FW, FH, black), FW, FH);
            if (st) *st = fs->LastStats();
            return px;
        };
        SceneRenderer::Stats stOn{}, stOff{}, stWall{}, stBehind{};
        const std::vector<std::uint8_t> on = shoot(true, false, false, &stOn), off = shoot(false, false, false, &stOff);
        const camfx::SunPlace sp = camfx::SunInPicture(vpF.m, toSunF.x, toSunF.y, toSunF.z, 2.0f * 0.0174533f);
        const std::vector<std::uint8_t> wallOn = shoot(true, true, false, &stWall), wallOff = shoot(false, true, false, nullptr);
        const std::vector<std::uint8_t> behindOn = shoot(true, false, true, &stBehind);
        // The sun's place in the frame's pixels (Bytes reads row 0 at the top) and the brightest pixel there: the disc.
        const double sx = sp.u * FW - 0.5, sy = (1.0 - sp.v) * FH - 0.5;
        const int sxi = (int)std::lround(sx), syi = (int)std::lround(sy);
        const double sunGrey = sxi >= 0 && sxi < FW && syi >= 0 && syi < FH ? Luma(off, ((std::size_t)syi * FW + sxi) * 4) : 0.0;
        // Where the flare shows: the star's ring around the sun (2 to 10 disc radii) and the ghosts' side (the half of the
        // picture beyond the centre from the sun); the mean change in grey levels against the frame without it.
        const double rPx = sp.radius * FH;
        auto region = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int which) {
            double e = 0.0;
            int n = 0;
            for (int y = 0; y < FH; ++y)
                for (int x = 0; x < FW; ++x) {
                    const double dx = x - sx, dy = y - sy, d = std::sqrt(dx * dx + dy * dy);
                    const bool ring = d > 2.0 * rPx && d < 10.0 * rPx;
                    const bool beyond = (x - FW * 0.5) * (sx - FW * 0.5) + (y - FH * 0.5) * (sy - FH * 0.5) < 0.0;
                    if (which == 0 ? !ring : !beyond) continue;
                    const std::size_t i = ((std::size_t)y * FW + x) * 4;
                    e += std::fabs(Luma(a, i) - Luma(b, i)); ++n;
                }
            return e / std::max(n, 1);
        };
        const double starOpen = region(on, off, 0), ghostsOpen = region(on, off, 1);
        const double starWall = region(wallOn, wallOff, 0), ghostsWall = region(wallOn, wallOff, 1);
        std::printf("  the sun at (%.1f, %.1f) px, radius %.1f px, grey %.0f there\n", sx, sy, rPx, sunGrey);
        std::printf("  flare on against off (grey levels): the star's ring %.2f, the ghosts' side %.2f; with a wall over the sun"
                    " %.2f / %.2f; ran %d / %d, star %d, wall star %d; off %d\n", starOpen, ghostsOpen, starWall, ghostsWall,
                    (int)stOn.lensFlare, (int)stWall.lensFlare, (int)stOn.sunStar, (int)stWall.sunStar, (int)stOff.lensFlare);
        CHECK(sunGrey > 250.0);                          // the disc where SunInPicture puts it
        CHECK(sx > FW * 0.55 && sy < FH * 0.45);         // up and to the right of the centre
        CHECK(stOn.lensFlare && stOn.sunStar && !stOff.lensFlare);
        // Measured on llvmpipe: the star's ring 3.70, the ghosts' side 6.47; with the wall 0.01 / 0.00 (the wall hides the
        // disc: no star, and nothing above the bright pass's threshold left for ghosts). Margins: at least 1.5 and 2.0 grey
        // levels (about 40 % and 70 % under the measured), with the wall at most a fifth (WARP rasterizes the wall's edge
        // and filters the quarter-size pictures a little differently).
        CHECK(starOpen > 1.5);
        CHECK(ghostsOpen > 2.0);
        CHECK(starWall < starOpen * 0.2);
        CHECK(ghostsWall < ghostsOpen * 0.2);
        // The sun behind the camera and no other post effect: the flare does not start the post chain.
        std::printf("  the sun behind the camera: post chain %d, flare %d\n", (int)stBehind.postChain, (int)stBehind.lensFlare);
        CHECK(!stBehind.postChain && !stBehind.lensFlare);
        (void)behindOn;
        // The player's "Lens flare" switch (DisplaySettings, OKAY_LENS_FLARE) off: the renderer follows it and nothing is drawn;
        // on again, the flare is back.
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::LensFlare, 0));
        fs->FollowSettingsNow();
        const bool camOff = fs->Screen().camera.lensFlare;
        {
            const SceneRenderer::ScreenSettings now = fs->Screen();
            fs->Screen() = keepF;
            fs->Screen().antiAliasing = AntiAliasing::Off;
            fs->Screen().sky.atmosphere = true;
            fs->Screen().camera = now.camera;
        }
        SceneRenderer::Stats stSw{};
        const std::vector<std::uint8_t> switchedOff = shoot(true, false, false, &stSw);
        const double swStar = region(switchedOff, off, 0) + region(switchedOff, off, 1);
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::LensFlare, 1));
        fs->FollowSettingsNow();
        const bool camOn = fs->Screen().camera.lensFlare;
        DisplaySettings::ClearRendererChoices();
        std::printf("  the Lens flare switch off: camera switch %d, flare ran %d, change against the scene's flare off %.3f; on again %d\n",
                    (int)camOff, (int)stSw.lensFlare, swStar, (int)camOn);
        CHECK(!camOff && !stSw.lensFlare && swStar < 0.05 && camOn);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_flare_on.png", rhitest::FlipRows(on.data(), FW, FH), FW, FH);
            rhitest::SaveUpright(std::string(shots) + "/okr_flare_off.png", rhitest::FlipRows(off.data(), FW, FH), FW, FH);
            rhitest::SaveUpright(std::string(shots) + "/okr_flare_wall.png", rhitest::FlipRows(wallOn.data(), FW, FH), FW, FH);
        }
        fs->Screen() = keepF;
    }

    // ---- Round 10 (docs/rendering/okay_renderer.md "Round 10"). Each step sets the settings it needs and puts them back;
    // they come after every earlier step, so no earlier step's frame count or history moves. ----
    // Mean of channel `ch` (3: the luma) over the (2 half + 1)^2 pixels around world point `p` (rows top-down, as Bytes gives them).
    auto r10Mean = MeanAt;
    // One sample a pixel and nothing that moves from frame to frame or draws over the scene: the settings the measuring
    // steps of rounds 10 and 11 start from.
    auto plainFrame = MeasuringFrame;
    // One still puff (or `count` of them on one spot) that lives through the test.
    auto r10Puff = [](Scene& s, const Vec3& at, float size, int count) {
        GameObject* go = s.CreateGameObject("Puff");
        go->transform->localPosition = at;
        auto* ps = go->AddComponent<ParticleSystem>();
        ps->emissionRate = 0.0f; ps->burstCount = count; ps->startLifetime = 100.0f;
        ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
        ps->fadeOverLife = false; ps->startSize = size; ps->startColor = Color(1.0f, 1.0f, 1.0f, 1.0f);
        return ps;
    };

    TEST_STEP("round 10: particles take the scene's light and the sun's shadow (ParticleSystem::lighting; the switch turns it off)");
    if (SceneRenderer* fs = r->Scene3D()) {
        fs->FollowSettingsNow();   // (nothing of an earlier step's switches still waiting)
        const SceneRenderer::ScreenSettings keepP = fs->Screen();
        const bool keepRt = SceneRenderer::RayTracing(), keepGi = SceneRenderer::RayTracedGI(), keepSh = ShadowsEnabled();
        auto plain = [&]() {
            plainFrame(fs);
            fs->Screen().particleLighting = true; fs->Screen().softParticles = true;
        };
        plain();
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        r->SetDrawParticles(true);
        const int LW = 160, LH = 120;
        const float black[4] = {0, 0, 0, 1};
        const Vec3 eyeL{0, 0, 5};
        const Mat4 vpL = Mat4::Perspective(40.0f, (float)LW / LH, 0.1f, 100.0f) * Mat4::LookAt(eyeL, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        struct Shot { float sun = 1.0f; float lighting = 1.0f; bool lamp = false; bool wall = false; bool shadows = true; };
        auto shootL = [&](const Shot& o, SceneRenderer::Stats* st) {
            Scene s{"lit particles"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;   // the plain path: colours in and out
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = o.sun; sl->ambient = 0.2f;
            sun->transform->localRotation = Quat::Euler(0.0f, 90.0f, 0.0f);   // its light travels along +x: it comes from the left
            if (sun->transform->Forward().x < 0.9f) sun->transform->localRotation = Quat::Euler(0.0f, -90.0f, 0.0f);
            if (o.lamp) {   // a red lamp to the right of the puff
                GameObject* lg = s.CreateGameObject("Lamp");
                Light* ll = lg->AddComponent<Light>();
                ll->type = Light::Type::Point; ll->color = Color(1.0f, 0.1f, 0.1f, 1.0f); ll->intensity = 2.0f; ll->range = 8.0f;
                ll->castShadows = false;
                lg->transform->localPosition = Vec3{2.0f, 0.0f, 0.0f};
            }
            if (o.wall) {   // a wall to the left, outside the picture, between the sun and the puff
                GameObject* wg = s.CreateGameObject("Wall");
                wg->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                wg->transform->localScale = Vec3{0.3f, 5.0f, 5.0f};
                wg->transform->localPosition = Vec3{-3.2f, 0.0f, 0.0f};
            }
            ParticleSystem* ps = r10Puff(s, Vec3{0, 0, 0}, 1.5f, 3);
            ps->lighting = o.lighting; ps->receiveShadows = o.shadows; ps->softness = 0.0f;
            s.Start(); s.Update(0.01f); ApplySceneLight(s);
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vpL, eyeL, LW, LH, black), LW, LH);
            if (st) *st = fs->LastStats();
            return px;
        };
        // The puff's solid core is 0.6 m in radius (0.4 of its size); the samples: its middle, 0.3 m left and right.
        const Vec3 mid{0, 0, 0}, left{-0.3f, 0, 0}, right{0.3f, 0, 0};
        auto grey = [&](const std::vector<std::uint8_t>& px, const Vec3& p) { return r10Mean(px, LW, LH, vpL, p, 3, 2); };
        SceneRenderer::Stats stLit{}, stSelf{}, stShadow{}, stNoRecv{}, stRt{};
        Shot o;
        o.lighting = 0.0f;
        const std::vector<std::uint8_t> self = shootL(o, &stSelf);       // it shines by itself: white whatever the light
        o.lighting = 1.0f;
        const std::vector<std::uint8_t> lit = shootL(o, &stLit);         // the sun from the left, the ambient light
        o.sun = 0.0005f;
        const std::vector<std::uint8_t> ambient = shootL(o, nullptr);    // the ambient light alone
        o.lamp = true;
        const std::vector<std::uint8_t> lamp = shootL(o, nullptr);       // ... and a red lamp on the right
        o = Shot(); o.wall = true;
        const std::vector<std::uint8_t> shadow = shootL(o, &stShadow);   // a wall between the sun and the puff
        o.shadows = false;
        const std::vector<std::uint8_t> noRecv = shootL(o, &stNoRecv);   // ... which this system does not take
        o.shadows = true;
        SceneRenderer::RayTracing() = true;                              // a frame whose shadows the rays trace: the
        const std::vector<std::uint8_t> shadowRt = shootL(o, &stRt);     // cascades are drawn for the particles alone
        SceneRenderer::RayTracing() = false;
        fs->Screen().particleLighting = false;                           // the renderer's switch off: as lighting 0
        o = Shot();
        SceneRenderer::Stats stOffSw{};
        const std::vector<std::uint8_t> switched = shootL(o, &stOffSw);
        fs->Screen().particleLighting = true;
        const double selfMid = grey(self, mid), selfDiff = grey(self, left) - grey(self, right);
        const double litMid = grey(lit, mid), litLeft = grey(lit, left), litRight = grey(lit, right);
        const double ambMid = grey(ambient, mid);
        const double lampRL = r10Mean(lamp, LW, LH, vpL, right, 0, 2) - r10Mean(lamp, LW, LH, vpL, left, 0, 2);
        const double lampRedOverGreen = r10Mean(lamp, LW, LH, vpL, right, 0, 2) - r10Mean(lamp, LW, LH, vpL, right, 1, 2);
        const double shMid = grey(shadow, mid), noRecvMid = grey(noRecv, mid), rtMid = grey(shadowRt, mid);
        double swDiff = 0.0;
        for (std::size_t i = 0; i < self.size(); ++i) swDiff = std::max(swDiff, std::fabs((double)self[i] - (double)switched[i]));
        // The CPU form of particles.okayshader's light: the corners' made-up facing is the direction to the camera plus 1.5 x
        // the corner's own offset, blended across the quad (half size 0.8 x the particle's size = 1.2 m) and, since round 16,
        // normalised and lit per pixel: a light counts 0.25 + 0.75 max(N . L, 0). The sun here comes from -x, the camera
        // looks along -z: on the middle row at k = x / 1.2 the facing is (1.5 k, 0, 1), so N . L = -1.5 k / sqrt(2.25 k^2 + 1).
        auto sunAt = [&](double x) {
            const double k = x / 1.2;
            return 0.25 + 0.75 * std::max(0.0, -1.5 * k / std::sqrt(2.25 * k * k + 1.0));
        };
        const double wantMid = 255.0 * sunAt(0.0), wantSide = 255.0 * (sunAt(-0.3) - sunAt(0.3));
        std::printf("  shining by itself: middle %.1f, left - right %.1f; lit: middle %.1f (ambient alone %.1f; the sun adds %.1f, the"
                    " formula %.1f), left - right %.1f (formula %.1f)\n", selfMid, selfDiff, litMid, ambMid, litMid - ambMid, wantMid,
                    litLeft - litRight, wantSide);
        std::printf("  a red lamp on the right: red right - left %.1f, red - green on the right %.1f\n", lampRL, lampRedOverGreen);
        std::printf("  behind a wall: %.1f (ambient %.1f, open %.1f); not taking shadows %.1f; in a ray-traced frame %.1f (cascades for"
                    " it: %u); batches lit %u / shadowed %u (no wall %u, not taking %u, traced frame %u)\n", shMid, ambMid, litMid,
                    noRecvMid, rtMid, stRt.fogCascades, stShadow.particlesLit, stShadow.particlesShadowed, stLit.particlesShadowed,
                    stNoRecv.particlesShadowed, stRt.particlesShadowed);
        std::printf("  the switch off: largest difference from shining by itself %.1f, lit batches %u\n", swDiff, stOffSw.particlesLit);
        CHECK(selfMid > 250.0 && std::fabs(selfDiff) < 2.0 && stSelf.particlesLit == 0);
        // Margins: the formula within 10 grey levels of 255 in the middle and 6 of the side difference (the puff's three
        // overlapping quads are opaque in the core, so no blending is in the numbers; 8-bit steps and the pixel grid's
        // half-pixel offset of the samples are; Direct3D's WARP rasterizes the same quad a pixel differently at most).
        CHECK(stLit.particlesLit == 1 && stLit.particles == 3);
        CHECK(std::fabs((litMid - ambMid) - wantMid) < 10.0);
        CHECK(std::fabs((litLeft - litRight) - wantSide) < 6.0 && litLeft - litRight > 12.0);
        CHECK(ambMid > 20.0 && ambMid < 0.5 * litMid);
        CHECK(lampRL > 10.0 && lampRedOverGreen > 30.0);
        // The wall's shadow takes the sun's share (at most a fifth of it left: the cascade's filtered edge is far from the
        // puff, the rest is rounding); a system that does not take shadows keeps it all.
        // (With nothing that casts a shadow the frame has no cascades: the open frame's batch is lit, not shadowed.)
        CHECK(stShadow.particlesShadowed == 1 && stLit.particlesShadowed == 0 && stNoRecv.particlesShadowed == 0);
        CHECK(shMid - ambMid < 0.2 * (litMid - ambMid));
        CHECK(std::fabs(noRecvMid - litMid) < 4.0);
        CHECK(stRt.particlesShadowed == 1 && stRt.fogCascades > 0 && rtMid - ambMid < 0.2 * (litMid - ambMid));
        CHECK(swDiff < 1.5 && stOffSw.particlesLit == 0);
        // The player's switch (DisplaySettings, OKAY_PARTICLE_LIGHTING) reaches the renderer.
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::ParticleLighting, 0));
        fs->FollowSettingsNow();
        const bool swOff = fs->Screen().particleLighting;
        DisplaySettings::ClearRendererChoices();
        fs->FollowSettingsNow();
        CHECK(!swOff && fs->Screen().particleLighting);
        r->SetDrawParticles(false);
        SceneRenderer::RayTracing() = keepRt; SceneRenderer::RayTracedGI() = keepGi; ShadowsEnabled() = keepSh;
        fs->Screen() = keepP;
    }

    TEST_STEP("round 10: soft particle edges (the fade by the gap to the scene behind; ParticleSystem::softness; the switch)");
    if (SceneRenderer* fs = r->Scene3D()) {
        fs->FollowSettingsNow();
        const SceneRenderer::ScreenSettings keepP = fs->Screen();
        const bool keepRt = SceneRenderer::RayTracing(), keepGi = SceneRenderer::RayTracedGI();
        fs->Screen().antiAliasing = AntiAliasing::Off; fs->Screen().ssr.on = false; fs->Screen().fog.on = false;
        fs->Screen().sky.atmosphere = false; fs->Screen().sky.clouds = false; fs->Screen().camera.lensFlare = false;
        fs->Screen().particleLighting = true; fs->Screen().softParticles = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
        const int SW2 = 320, SH2 = 240;
        const float black[4] = {0, 0, 0, 1};
        const Vec3 eyeS{0, 1.2f, 4.0f}, centre{0, 0.1f, 0};
        const Mat4 vpS = Mat4::Perspective(40.0f, (float)SW2 / SH2, 0.1f, 100.0f) * Mat4::LookAt(eyeS, Vec3{0, 0.1f, 0}, Vec3{0, 1, 0});
        // The camera's up axis (the quad's): square to its forward and its right.
        const Vec3 fwdS = (Vec3{0, 0.1f, 0} - eyeS).Normalized();
        const Vec3 rightS = Vec3::Cross(fwdS, Vec3{0, 1, 0}).Normalized();
        const Vec3 camUp = Vec3::Cross(rightS, fwdS).Normalized();
        auto shootS = [&](float softness, bool particles, bool contact, SceneRenderer::Stats* st) {
            Scene s{"soft particles"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            GameObject* fl = s.CreateGameObject("Floor");
            auto* fm = fl->AddComponent<MeshRenderer>();
            fm->mesh = Mesh::Cube(1.0f); fm->color = Color::FromBytes(70, 70, 70);
            fl->transform->localScale = Vec3{12.0f, 0.2f, 12.0f};
            fl->transform->localPosition = Vec3{0, -0.1f, 0};   // its top at height 0
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>()->castShadows = false;
            sun->transform->localRotation = Quat::Euler(60.0f, 20.0f, 0.0f);
            ParticleSystem* ps = r10Puff(s, centre, 1.6f, 1);   // half in the floor: its core reaches 0.64 m around the centre
            ps->lighting = 0.0f; ps->softness = softness;
            s.Start(); s.Update(0.01f); ApplySceneLight(s);
            r->SetDrawParticles(particles);
            fs->Screen().contactShadows = contact;
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vpS, eyeS, SW2, SH2, black), SW2, SH2);
            if (st) *st = fs->LastStats();
            return px;
        };
        SceneRenderer::Stats stHard{}, stSoft{}, stSw{}, stContact{};
        const std::vector<std::uint8_t> base = shootS(0.0f, false, false, nullptr);
        const std::vector<std::uint8_t> hard = shootS(0.0f, true, false, &stHard);
        const std::vector<std::uint8_t> soft = shootS(1.0f, true, false, &stSoft);
        // With the contact shadows on, their distance picture (drawn before the colour pass) is the one the particles read.
        const std::vector<std::uint8_t> softContact = shootS(1.0f, true, true, &stContact);
        fs->Screen().softParticles = false;
        const std::vector<std::uint8_t> switched = shootS(1.0f, true, false, &stSw);
        fs->Screen().softParticles = true;
        // Points on the quad (through the puff's centre, facing the camera) at three heights over the floor; the gap behind
        // each: where the eye's ray through it meets the floor (height 0), less the point's own distance.
        const float heights[3] = {0.07f, 0.144f, 0.25f};
        double worstHard = 0.0, worstSoft = 0.0, worstContact = 0.0, got[3] = {}, want[3] = {};
        for (int k = 0; k < 3; ++k) {
            const Vec3 p = centre + camUp * ((heights[k] - centre.y) / camUp.y);
            const float mine = (p - eyeS).Magnitude();
            const float tFloor = eyeS.y / (eyeS.y - p.y);   // the ray eye + t (p - eye) reaches height 0
            const double fade = std::min(std::max((double)(tFloor * mine - mine) / 1.0, 0.0), 1.0);
            const double g = r10Mean(base, SW2, SH2, vpS, p, 3, 0);
            const double h = r10Mean(hard, SW2, SH2, vpS, p, 3, 0), sf = r10Mean(soft, SW2, SH2, vpS, p, 3, 0);
            const double sc = r10Mean(softContact, SW2, SH2, vpS, p, 3, 0), gc = g;   // (the sun casts no shadow here)
            got[k] = (sf - g) / std::max(h - g, 1.0);
            want[k] = fade;
            worstHard = std::max(worstHard, 255.0 - h);
            worstSoft = std::max(worstSoft, std::fabs(got[k] - want[k]));
            worstContact = std::max(worstContact, std::fabs((sc - gc) / std::max(h - g, 1.0) - want[k]));
        }
        double swDiff = 0.0;
        for (std::size_t i = 0; i < hard.size(); ++i) swDiff = std::max(swDiff, std::fabs((double)hard[i] - (double)switched[i]));
        std::printf("  the hard edge: at most %.1f under white at the three heights; the soft edge (1 m) keeps %.2f / %.2f / %.2f of the"
                    " puff at %.2f / %.3f / %.2f m over the floor (the gap behind gives %.2f / %.2f / %.2f); worst %.3f apart, %.3f with"
                    " the contact shadows' distance picture\n", worstHard, got[0], got[1], got[2], heights[0], heights[1], heights[2],
                    want[0], want[1], want[2], worstSoft, worstContact);
        std::printf("  soft batches: hard %u, soft %u, the switch off %u (largest difference from hard %.1f)\n", stHard.particlesSoft,
                    stSoft.particlesSoft, stSw.particlesSoft, swDiff);
        CHECK(worstHard < 3.0 && stHard.particlesSoft == 0);
        // Margin: one pixel is 0.013 m on the quad here, which moves the gap by about 0.05 m (the view is about 15 degrees
        // above the floor): 0.05 of the fade; the distance picture's 16 bits add under 0.01. Measured 0.004. 0.12 leaves
        // room for a device that puts the sample a pixel or two elsewhere (WARP's fill rule against Mesa's).
        CHECK(stSoft.particlesSoft == 1 && worstSoft < 0.12);
        CHECK(got[0] < got[1] && got[1] < got[2] && got[0] < 0.5 && got[2] > 0.6);
        CHECK(stContact.particlesSoft == 1 && worstContact < 0.12);
        CHECK(stSw.particlesSoft == 0 && swDiff < 1.5);
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::SoftParticles, 0));
        fs->FollowSettingsNow();
        const bool swOff = fs->Screen().softParticles;
        DisplaySettings::ClearRendererChoices();
        fs->FollowSettingsNow();
        CHECK(!swOff && fs->Screen().softParticles);
        r->SetDrawParticles(false);
        SceneRenderer::RayTracing() = keepRt; SceneRenderer::RayTracedGI() = keepGi;
        fs->Screen() = keepP;
    }

    TEST_STEP("round 10: lamps with a size: a ball lamp's round highlight, a tube lamp's streak and its light along the tube");
    if (SceneRenderer* fs = r->Scene3D()) {
        fs->FollowSettingsNow();
        const SceneRenderer::ScreenSettings keepP = fs->Screen();
        const bool keepRt = SceneRenderer::RayTracing(), keepGi = SceneRenderer::RayTracedGI();
        fs->Screen().antiAliasing = AntiAliasing::Off; fs->Screen().ssr.on = false; fs->Screen().fog.on = false;
        fs->Screen().sky.atmosphere = false; fs->Screen().sky.clouds = false; fs->Screen().camera.lensFlare = false;
        fs->Screen().contactShadows = false;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false;
        const int TW = 240, TH = 180;
        const float black[4] = {0, 0, 0, 1};
        // The lamp 1 m over a floor; `glossy`: the camera at the lamp's height looks at the floor half way to it (where
        // the lamp's mirror image shows); else it looks down on a rough floor from above (the diffuse pool).
        struct Lamp { float intensity = 0.25f; float radius = 0.0f; float length = 0.0f; float yaw = 0.0f; };
        auto shootT = [&](const Lamp& o, bool glossy, Mat4* vpOut) {
            Scene s{"lamps"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            GameObject* fl = s.CreateGameObject("Floor");
            auto* fm = fl->AddComponent<MeshRenderer>();
            fm->mesh = Mesh::Cube(1.0f);
            fm->color = glossy ? Color::FromBytes(30, 30, 30) : Color::FromBytes(200, 200, 200);
            fm->specular = glossy ? 0.5f : 0.0f;
            fm->roughness = glossy ? 0.3f : 1.0f;
            fl->transform->localScale = Vec3{16.0f, 0.2f, 16.0f};
            fl->transform->localPosition = Vec3{0, -0.1f, 0};
            GameObject* sun = s.CreateGameObject("Sun");   // only the ambient floor
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.0005f; sl->ambient = 0.05f; sl->castShadows = false;
            GameObject* lg = s.CreateGameObject("Lamp");
            Light* l = lg->AddComponent<Light>();
            l->type = Light::Type::Point; l->intensity = o.intensity; l->range = 12.0f; l->castShadows = false;
            l->sourceRadius = o.radius; l->sourceLength = o.length;
            lg->transform->localPosition = Vec3{0, 1.0f, 0};
            lg->transform->localRotation = Quat::Euler(0.0f, o.yaw, 0.0f);
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye = glossy ? Vec3{0, 1.0f, 4.0f} : Vec3{0, 7.0f, 0.01f};
            const Vec3 look = glossy ? Vec3{0, 0, 2.0f} : Vec3{0, 0, 0};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)TW / TH, 0.1f, 100.0f) * Mat4::LookAt(eye, look, Vec3{0, 1, 0});
            if (vpOut) *vpOut = vp;
            return rhitest::Bytes(r->RenderScene(s, vp, eye, TW, TH, black), TW, TH);
        };
        // The highlight: the lamp on less the lamp (nearly) off; its peak, how many columns of the peak's row and rows of
        // the peak's column are above half of it, and its sum over the picture.
        struct Spot { double peak = 0.0, sum = 0.0; int wide = 0, tall = 0, wideQ = 0, tallQ = 0; };
        Lamp offL; offL.intensity = 0.0005f;
        const std::vector<std::uint8_t> dark = shootT(offL, true, nullptr);
        auto highlight = [&](const std::vector<std::uint8_t>& on) {
            Spot sp;
            std::vector<double> d((std::size_t)TW * TH, 0.0);
            int px = 0, py = 0;
            for (int y = 0; y < TH; ++y)
                for (int x = 0; x < TW; ++x) {
                    const std::size_t i = (std::size_t)y * TW + x;
                    d[i] = Luma(on, i * 4) - Luma(dark, i * 4);
                    sp.sum += std::max(d[i], 0.0);
                    if (d[i] > sp.peak) { sp.peak = d[i]; px = x; py = y; }
                }
            for (int x = 0; x < TW; ++x) sp.wide += d[(std::size_t)py * TW + x] > 0.5 * sp.peak;
            for (int y = 0; y < TH; ++y) sp.tall += d[(std::size_t)y * TW + px] > 0.5 * sp.peak;
            for (int x = 0; x < TW; ++x) sp.wideQ += d[(std::size_t)py * TW + x] > 0.25 * sp.peak;
            for (int y = 0; y < TH; ++y) sp.tallQ += d[(std::size_t)y * TW + px] > 0.25 * sp.peak;
            return sp;
        };
        Lamp pin, ball, tube, tubeAway;
        pin.intensity = 0.05f;   // (a pinpoint's highlight is so sharp that 0.25 runs past white; the sums are compared per intensity)
        ball.radius = 0.4f;
        tube.length = 3.0f;                              // along the light's right axis: across the picture
        tubeAway.length = 3.0f; tubeAway.yaw = 90.0f;    // turned: along the view
        const std::vector<std::uint8_t> pinPx = shootT(pin, true, nullptr), ballPx = shootT(ball, true, nullptr);
        const std::vector<std::uint8_t> tubePx = shootT(tube, true, nullptr), tubeAwayPx = shootT(tubeAway, true, nullptr);
        const Spot hp = highlight(pinPx), hb = highlight(ballPx), ht = highlight(tubePx), ha = highlight(tubeAwayPx);
        std::printf("  the highlight on a glossy floor (peak, columns x rows above half of it, sum): a pinpoint %.1f, %d x %d, %.0f; a ball"
                    " of 0.4 m %.1f, %d x %d, %.0f; a 3 m tube across %.1f, %d x %d, %.0f; the tube turned along the view %.1f, %d x %d, %.0f\n",
                    hp.peak, hp.wide, hp.tall, hp.sum, hb.peak, hb.wide, hb.tall, hb.sum, ht.peak, ht.wide, ht.tall, ht.sum,
                    ha.peak, ha.wide, ha.tall, ha.sum);
        std::printf("  above a quarter of the peak: %d x %d, %d x %d, %d x %d, %d x %d\n", hp.wideQ, hp.tallQ, hb.wideQ, hb.tallQ,
                    ht.wideQ, ht.tallQ, ha.wideQ, ha.tallQ);
        // The diffuse pool on a rough floor from above: the floor 2.5 m along the tube against the floor under the lamp.
        Mat4 vpTop;
        const std::vector<std::uint8_t> darkTop = shootT(offL, false, &vpTop);
        pin.intensity = tube.intensity = 1.2f;
        const std::vector<std::uint8_t> pinTop = shootT(pin, false, nullptr), tubeTop = shootT(tube, false, nullptr);
        auto pool = [&](const std::vector<std::uint8_t>& on, const Vec3& p) {
            return r10Mean(on, TW, TH, vpTop, p, 3, 2) - r10Mean(darkTop, TW, TH, vpTop, p, 3, 2);
        };
        const double pinMid = pool(pinTop, Vec3{0, 0, 0}), pinOut = pool(pinTop, Vec3{2.5f, 0, 0}), pinSide = pool(pinTop, Vec3{0, 0, 2.5f});
        const double tubeMid = pool(tubeTop, Vec3{0, 0, 0}), tubeOut = pool(tubeTop, Vec3{2.5f, 0, 0}), tubeSide = pool(tubeTop, Vec3{0, 0, 2.5f});
        std::printf("  the light on a rough floor (under the lamp, 2.5 m along the tube, 2.5 m across it): a pinpoint %.1f / %.1f / %.1f;"
                    " the tube %.1f / %.1f / %.1f\n", pinMid, pinOut, pinSide, tubeMid, tubeOut, tubeSide);
        // Measured on llvmpipe (above half of the peak, columns x rows): a pinpoint 10 x 21, the ball 26 x 32, the tube across
        // 140 x 22, the tube along the view 8 x 28; above a quarter: 16 x 32, 34 x 55, 148 x 34, 12 x 53. Peak per unit of
        // intensity: 1040 / 428 / 268 / 536; sum per unit: 786,000 / 856,000 / 1,143,000 / 542,000. The margins below
        // are ratios with 15 to 40 % of room: the shading is worked out per pixel from the same formulas on every device,
        // so another rasterizer (WARP) can move a count by a pixel or two, not by a fifth.
        const double perPin = 1.0 / 0.05, perBig = 1.0 / 0.25;   // the glossy frames' intensities (the pinpoint's, the others')
        // A ball: wider and taller than a pinpoint's, with a lower peak; about the same light in all.
        CHECK(hb.wide >= 2 * hp.wide && hb.tallQ * 10 >= hp.tallQ * 14);
        CHECK(hb.peak * perBig < 0.6 * hp.peak * perPin && hp.peak < 200.0);   // (the pinpoint's peak not past white)
        CHECK(hb.sum * perBig > 0.6 * hp.sum * perPin && hb.sum * perBig < 1.6 * hp.sum * perPin);
        // A tube across the picture: a streak many times wider, no taller.
        CHECK(ht.wide >= 8 * hp.wide && ht.tall * 10 <= hp.tall * 13);
        // The same tube turned along the view: longer up the picture, no wider.
        CHECK(ha.tallQ * 10 >= hp.tallQ * 14 && ha.wide * 10 <= hp.wide * 13);
        CHECK(ht.sum * perBig > 0.4 * hp.sum * perPin && ht.sum * perBig < 2.5 * hp.sum * perPin);
        CHECK(ha.sum * perBig > 0.4 * hp.sum * perPin && ha.sum * perBig < 2.5 * hp.sum * perPin);
        // The rough floor (measured: a pinpoint 199.4 / 53.8 / 54.0, the tube 153.0 / 61.0 / 49.8): a pinpoint lights the
        // floor the same along and across; the tube spreads its light along itself: less under its middle, more out
        // along it than across it.
        CHECK(std::fabs(pinOut - pinSide) < 3.0 && pinMid < 250.0);
        CHECK(tubeMid < pinMid - 15.0 && tubeOut > tubeSide * 1.1);
        CHECK(tubeOut / std::max(tubeMid, 1.0) > 1.25 * pinOut / std::max(pinMid, 1.0));
        SceneRenderer::RayTracing() = keepRt; SceneRenderer::RayTracedGI() = keepGi;
        fs->Screen() = keepP;
    }

    TEST_STEP("round 10: large pictures for people to look at (only with OKAY_TEST_SHOTS)");
    if (SceneRenderer* fs = shots ? r->Scene3D() : nullptr) {
        fs->FollowSettingsNow();
        const SceneRenderer::ScreenSettings keepP = fs->Screen();
        const bool keepRt = SceneRenderer::RayTracing(), keepGi = SceneRenderer::RayTracedGI(), keepSh = ShadowsEnabled();
        fs->Screen().antiAliasing = AntiAliasing::Off; fs->Screen().ssr.on = false; fs->Screen().fog.on = false;
        fs->Screen().sky.atmosphere = false; fs->Screen().sky.clouds = false; fs->Screen().camera.lensFlare = false;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        const int BW = 640, BH = 400;
        const float skyBlue[4] = {0.16f, 0.20f, 0.30f, 1.0f};   // dusk
        // A smoke column behind a low wall: the sun comes from the left over the wall, so the column's foot is in the
        // wall's shadow and its top in the sun; a red lamp stands to its right; the smoke meets the ground at its foot.
        {
            Scene s{"round 10 smoke"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            auto box = [&](const char* name, Vec3 at, Vec3 scale, Color c) {
                GameObject* g = s.CreateGameObject(name);
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c;
                g->transform->localPosition = at; g->transform->localScale = scale;
            };
            box("Ground", Vec3{0, -0.1f, 0}, Vec3{30.0f, 0.2f, 30.0f}, Color::FromBytes(120, 125, 110));
            box("Wall", Vec3{-2.2f, 1.2f, 0}, Vec3{0.3f, 2.4f, 5.0f}, Color::FromBytes(170, 150, 130));
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.8f; sl->ambient = 0.12f; sl->color = Color(1.0f, 0.85f, 0.7f, 1.0f);
            sun->transform->localRotation = Quat::Euler(40.0f, 90.0f, 0.0f);
            if (sun->transform->Forward().x < 0.5f) sun->transform->localRotation = Quat::Euler(40.0f, -90.0f, 0.0f);
            GameObject* lg = s.CreateGameObject("Lamp");
            Light* ll = lg->AddComponent<Light>();
            ll->type = Light::Type::Point; ll->color = Color(1.0f, 0.3f, 0.1f, 1.0f); ll->intensity = 1.6f; ll->range = 4.0f;
            ll->castShadows = false;
            lg->transform->localPosition = Vec3{1.5f, 0.6f, 0.8f};
            GameObject* sg = s.CreateGameObject("Smoke");
            ParticleSystem* ps = sg->AddComponent<ParticleSystem>();
            ps->ApplyPreset(ParticleSystem::Preset::Smoke);
            ps->windInfluence = 0.0f; ps->emissionRate = 40.0f; ps->maxParticles = 600; ps->startSize = 0.55f;
            ps->noiseStrength = 0.3f;
            for (int k = 0; k < ps->colorGradient.count; ++k) {   // pale smoke: the light on it shows
                Color& c = ps->colorGradient.stops[k].color;
                c.r = c.g = c.b = 0.9f;
            }
            s.Start();
            for (int k = 0; k < 150; ++k) s.Update(1.0f / 30.0f);
            ApplySceneLight(s);
            const Vec3 eye{1.0f, 1.8f, 9.0f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)BW / BH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{-0.3f, 1.7f, 0}, Vec3{0, 1, 0});
            r->SetDrawParticles(true);
            fs->Screen().particleLighting = false; fs->Screen().softParticles = false;
            const std::vector<std::uint8_t> before = rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, skyBlue), BW, BH);
            fs->Screen().particleLighting = true; fs->Screen().softParticles = true;
            const std::vector<std::uint8_t> after = rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, skyBlue), BW, BH);
            const SceneRenderer::Stats st = fs->LastStats();
            std::printf("  smoke: %u particles, lit batches %u, shadowed %u, soft %u\n", st.particles, st.particlesLit, st.particlesShadowed, st.particlesSoft);
            rhitest::SaveUpright(std::string(shots) + "/okr_r10_smoke_before.png", rhitest::FlipRows(before.data(), BW, BH), BW, BH);
            rhitest::SaveUpright(std::string(shots) + "/okr_r10_smoke_after.png", rhitest::FlipRows(after.data(), BW, BH), BW, BH);
            r->SetDrawParticles(false);
        }
        // Three lamps over a glossy floor: as pinpoints (before), then a small bulb, a large ball and a tube (after).
        for (int pass = 0; pass < 2; ++pass) {
            Scene s{"round 10 lamps"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            GameObject* fl = s.CreateGameObject("Floor");
            auto* fm = fl->AddComponent<MeshRenderer>();
            fm->mesh = Mesh::Cube(1.0f); fm->color = Color::FromBytes(45, 45, 50); fm->specular = 0.6f; fm->roughness = 0.28f;
            fl->transform->localScale = Vec3{30.0f, 0.2f, 30.0f};
            fl->transform->localPosition = Vec3{0, -0.1f, 0};
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.0005f; sl->ambient = 0.08f; sl->castShadows = false;
            const float xs[3] = {-3.2f, 0.0f, 3.2f};
            const float radius[3] = {0.05f, 0.45f, 0.06f}, length[3] = {0.0f, 0.0f, 2.4f};
            const Color cols[3] = {Color(1.0f, 0.85f, 0.6f, 1.0f), Color(0.7f, 0.85f, 1.0f, 1.0f), Color(0.8f, 1.0f, 0.8f, 1.0f)};
            for (int k = 0; k < 3; ++k) {
                GameObject* lg = s.CreateGameObject("Lamp");
                Light* l = lg->AddComponent<Light>();
                l->type = Light::Type::Point; l->color = cols[k]; l->intensity = 0.6f; l->range = 10.0f; l->castShadows = false;
                if (pass == 1) { l->sourceRadius = radius[k]; l->sourceLength = length[k]; }
                lg->transform->localPosition = Vec3{xs[k], 1.1f, 0};
            }
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0, 1.3f, 6.0f};
            const Mat4 vp = Mat4::Perspective(55.0f, (float)BW / BH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.2f}, Vec3{0, 1, 0});
            const float night[4] = {0.02f, 0.02f, 0.03f, 1.0f};
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, night), BW, BH);
            rhitest::SaveUpright(std::string(shots) + (pass ? "/okr_r10_lamps_after.png" : "/okr_r10_lamps_before.png"),
                                 rhitest::FlipRows(px.data(), BW, BH), BW, BH);
        }
        SceneRenderer::RayTracing() = keepRt; SceneRenderer::RayTracedGI() = keepGi; ShadowsEnabled() = keepSh;
        fs->Screen() = keepP;
    }

    // ---- Round 11 (docs/rendering/okay_renderer.md "Round 11"). Each step sets the settings it needs and puts them back.
    // Anti-aliasing is off in all of them and every picture is compared with another of the same step, so no step depends
    // on how many frames an earlier one drew (TAA's jitter phase, the temporal histories). ----
    // The settings these steps share: one sample, nothing that moves from frame to frame, hard shadow edges.
    auto r11Plain = [&](SceneRenderer* fs) {
        fs->FollowSettingsNow();
        plainFrame(fs);
        fs->Screen().softShadows = false; fs->Screen().ao = false;
        fs->Screen().seeThroughShadows = true; fs->Screen().relief = true;
    };
    // A thin pane (2 x 0.05 x 2 m) 1.5 m over a light floor, lit from straight above by the sun (`lamp` 0), a spot light
    // (1) or a point light (2) 4 m up; the camera looks in under the pane from the side, so the floor under it is seen
    // past the pane, not through it. `pane` sets the pane's material; null: no pane.
    const int TPW = 200, TPH = 120;
    const Vec3 r11Eye{0, 1.3f, 5.0f};
    const Mat4 r11Vp = Mat4::Perspective(50.0f, (float)TPW / TPH, 0.1f, 100.0f) * Mat4::LookAt(r11Eye, Vec3{0, 0.3f, 0}, Vec3{0, 1, 0});
    // The lights of round 11's scene: the sun straight down (`lamp` 0), or a spot (1) or point light (2) 4 m up with the
    // sun kept only as a dim ambient.
    auto r11Lights = [](Scene& s, int lamp) {
        const float lampI[2] = {1.5f, 1.2f};   // (the open floor stays under white)
        ShadowTestLights(s, lamp, 0.55f, lampI, 80.0f, Vec3{0, 4.0f, 0});
    };

    // Draws round 11's view of `s` on black; `stOut` (if set) gets the frame's stats.
    auto r11Shot = [&](Scene& s, SceneRenderer::Stats* stOut) {
        const float black[4] = {0, 0, 0, 1};
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, r11Vp, r11Eye, TPW, TPH, black), TPW, TPH);
        if (stOut && r->Scene3D()) *stOut = r->Scene3D()->LastStats();
        return px;
    };
    auto r11Pane = [&](int lamp, const std::function<void(MeshRenderer&)>* pane, SceneRenderer::Stats* stOut) {
        Scene s{"see-through shadow"};
        s.renderSettings.skybox = false;
        s.renderSettings.tonemap = false;
        AddLightFloor(s, 12.0f);
        if (pane) {
            GameObject* g = s.CreateGameObject("Pane");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f);
            g->transform->localPosition = Vec3{0, 1.5f, 0};
            g->transform->localScale = Vec3{2.0f, 0.05f, 2.0f};
            (*pane)(*m);
        }
        r11Lights(s, lamp);
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        return r11Shot(s, stOut);
    };
    const Vec3 r11Under{0, 0, 0.3f};   // the floor under the pane's middle
    // Of the light at the floor under the pane, the share (per channel) the pane lets through: 0 the solid pane's shadow,
    // 1 the floor with no pane.
    struct Share { double r, g, b; };
    auto r11Share = [&](const std::vector<std::uint8_t>& px, const std::vector<std::uint8_t>& dark, const std::vector<std::uint8_t>& open) {
        double v[3];
        for (int ch = 0; ch < 3; ++ch) {
            const double d = r10Mean(dark, TPW, TPH, r11Vp, r11Under, ch, 2), o = r10Mean(open, TPW, TPH, r11Vp, r11Under, ch, 2);
            v[ch] = (r10Mean(px, TPW, TPH, r11Vp, r11Under, ch, 2) - d) / std::max(o - d, 1.0);
        }
        return Share{v[0], v[1], v[2]};
    };
    const std::function<void(MeshRenderer&)> r11Solid = [](MeshRenderer&) {};
    const std::function<void(MeshRenderer&)> r11HalfWhite = [](MeshRenderer& m) { m.color = Color{1.0f, 1.0f, 1.0f, 0.5f}; };
    const std::function<void(MeshRenderer&)> r11HalfRed = [](MeshRenderer& m) { m.color = Color{1.0f, 0.0f, 0.0f, 0.5f}; };
    const std::function<void(MeshRenderer&)> r11Glass = [](MeshRenderer& m) { m.color = Color{0.2f, 0.8f, 0.3f, 1.0f}; m.transmission = 1.0f; };

    TEST_STEP("round 11: shadows from see-through things: a half see-through pane casts half a shadow, coloured glass a coloured one (sun, spot, point)");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        // What one crossing lets through (test_okay_renderer checks ShadowTransmittance by hand): half white 0.5; half red
        // (0.5, 0.25, 0.25); the glass 0.96 x its colour. The pane is a box, so the light crosses two faces (its top and
        // its bottom, as the picture shows both): each share squared.
        const double w2 = 0.25, r2[3] = {0.25, 0.0625, 0.0625};
        const double g2[3] = {0.96 * 0.2 * 0.96 * 0.2, 0.96 * 0.8 * 0.96 * 0.8, 0.96 * 0.3 * 0.96 * 0.3};
        static const char* const kLamp[3] = {"the sun", "a spot light", "a point light"};
        for (int lamp = 0; lamp < 3; ++lamp) {
            SceneRenderer::Stats stSolid, stTint;
            const std::vector<std::uint8_t> open = r11Pane(lamp, nullptr, nullptr), dark = r11Pane(lamp, &r11Solid, &stSolid);
            const std::vector<std::uint8_t> white = r11Pane(lamp, &r11HalfWhite, &stTint), red = r11Pane(lamp, &r11HalfRed, nullptr);
            const std::vector<std::uint8_t> glass = r11Pane(lamp, &r11Glass, nullptr);
            const Share sw = r11Share(white, dark, open), sr = r11Share(red, dark, open), sg = r11Share(glass, dark, open);
            const double lOpen = r10Mean(open, TPW, TPH, r11Vp, r11Under, 3, 2), lDark = r10Mean(dark, TPW, TPH, r11Vp, r11Under, 3, 2);
            std::printf("  %s: the floor under the pane %.1f open, %.1f under a solid pane; let through (r g b): half white %.2f %.2f %.2f,"
                        " half red %.2f %.2f %.2f, green glass %.3f %.3f %.3f (the rule: %.3f %.3f %.3f); tint casters %u, draws sun %u lamps %u\n",
                        kLamp[lamp], lOpen, lDark, sw.r, sw.g, sw.b, sr.r, sr.g, sr.b, sg.r, sg.g, sg.b, g2[0], g2[1], g2[2],
                        stTint.tintCasters, stTint.sunTintDraws, stTint.localTintDraws);
            // Measured on llvmpipe: within 0.02 of the rule for every lamp. 0.06 of room: the shares are ratios of 8-bit
            // differences of about 100 levels (1 level is 0.01), and the map is read through a 3 x 3 tent well inside the
            // pane's shadow, so another rasterizer (WARP) moves them by a level or two, not by six.
            CHECK(lOpen > lDark + 60.0 && lOpen < 250.0);   // (a real shadow to measure against, nothing past white)
            CHECK(stSolid.tintCasters == 0 && stSolid.sunTintDraws + stSolid.localTintDraws == 0);
            CHECK(stTint.tintCasters == 1 && (lamp == 0 ? stTint.sunTintDraws >= 1 && stTint.localTintDraws == 0 : stTint.localTintDraws >= 1));
            CHECK(std::fabs(sw.r - w2) < 0.06 && std::fabs(sw.g - w2) < 0.06 && std::fabs(sw.b - w2) < 0.06);
            CHECK(std::fabs(sr.r - r2[0]) < 0.06 && std::fabs(sr.g - r2[1]) < 0.06 && std::fabs(sr.b - r2[2]) < 0.06);
            CHECK(std::fabs(sg.r - g2[0]) < 0.06 && std::fabs(sg.g - g2[1]) < 0.06 && std::fabs(sg.b - g2[2]) < 0.06);
            // The switch off (OKAY_SEETHROUGH_SHADOWS=0): as before, alpha under 1 casts nothing and glass a full shadow.
            fs->Screen().seeThroughShadows = false;
            const Share ow = r11Share(r11Pane(lamp, &r11HalfWhite, nullptr), dark, open), og = r11Share(r11Pane(lamp, &r11Glass, nullptr), dark, open);
            fs->Screen().seeThroughShadows = true;
            std::printf("    the switch off: half white %.2f, glass %.2f\n", ow.g, og.g);
            CHECK(ow.g > 0.97 && og.g < 0.03);
        }
        // The pane's own lit top takes no tint (it is the caster), and neither does an opaque box that stands above the
        // pane, nearer the sun: its top is as bright with the pane as without (the tint pass compares depths).
        {
            auto topOf = [&](bool withPane) {
                Scene s{"above the pane"};
                s.renderSettings.skybox = false;
                s.renderSettings.tonemap = false;
                AddLightFloor(s, 12.0f);
                if (withPane) {
                    GameObject* g = s.CreateGameObject("Pane");
                    auto* m = g->AddComponent<MeshRenderer>();
                    m->mesh = Mesh::Cube(1.0f);
                    r11HalfRed(*m);
                    g->transform->localPosition = Vec3{0, 1.5f, 0};
                    g->transform->localScale = Vec3{2.0f, 0.05f, 2.0f};
                }
                GameObject* box = s.CreateGameObject("Box");
                box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                box->transform->localPosition = Vec3{0, 2.2f, 0};
                box->transform->localScale = Vec3{0.8f, 0.4f, 0.8f};
                GameObject* sun = s.CreateGameObject("Sun");
                Light* sl = sun->AddComponent<Light>();
                sl->intensity = 0.55f; sl->ambient = 0.15f;
                sun->transform->localRotation = Quat::Euler(90.0f, 0, 0);
                if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 eye{0, 7, 5};
                const Mat4 vp = Mat4::Perspective(50.0f, (float)TPW / TPH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 1.5f, 0}, Vec3{0, 1, 0});
                const float black[4] = {0, 0, 0, 1};
                return r10Mean(rhitest::Bytes(r->RenderScene(s, vp, eye, TPW, TPH, black), TPW, TPH), TPW, TPH, vp, Vec3{0, 2.4f, 0}, 3, 2);
            };
            const double with = topOf(true), without = topOf(false);
            std::printf("  an opaque box above the pane: its top %.1f with the pane, %.1f without\n", with, without);
            CHECK(std::fabs(with - without) < 2.0 && without > 100.0);
        }
    }

    TEST_STEP("round 11: shadows from see-through things in a ray-traced frame: the rays pass the glass, the tint map colours the sun");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = true; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        if (fs->RayTracingReady()) {
            SceneRenderer::Stats st, stLamp;
            // (three frames each: the traced shadow is smoothed over frames; a still scene settles at once)
            auto settled = [&](int lamp, const std::function<void(MeshRenderer&)>* pane, SceneRenderer::Stats* out) {
                r11Pane(lamp, pane, nullptr); r11Pane(lamp, pane, nullptr);
                return r11Pane(lamp, pane, out);
            };
            const std::vector<std::uint8_t> open = settled(0, nullptr, nullptr), dark = settled(0, &r11Solid, nullptr);
            const std::vector<std::uint8_t> glass = settled(0, &r11Glass, &st);
            const Share sg = r11Share(glass, dark, open);
            settled(1, &r11Glass, &stLamp);
            std::printf("  traced frame %d, cascades drawn for the tint %u, sun tint draws %u; green glass lets through %.3f %.3f %.3f;"
                        " a spot light with the glass in reach: traced lamps %u, tiles %u, tint draws %u\n",
                        st.rayTraced ? 1 : 0, st.fogCascades, st.sunTintDraws, sg.r, sg.g, sg.b, stLamp.rtLocalLights, stLamp.localShadowTiles,
                        stLamp.localTintDraws);
            CHECK(st.rayTraced && st.fogCascades >= 1 && st.sunTintDraws >= 1);
            // The same rule as the shadow maps' (above); 0.08 of room: measured 0.000 / 0.556 / 0.051 against 0.037 / 0.590 /
            // 0.083, a little under the rule because the traced ambient occlusion also darkens the floor under a pane (the
            // open floor it is compared with has none).
            CHECK(std::fabs(sg.r - 0.96 * 0.2 * 0.96 * 0.2) < 0.08 && std::fabs(sg.g - 0.96 * 0.8 * 0.96 * 0.8) < 0.08 &&
                  std::fabs(sg.b - 0.96 * 0.3 * 0.96 * 0.3) < 0.08);
            // A lamp the glass stands in keeps its shadow tile (the tint is compared with its depths): not traced.
            CHECK(stLamp.rtLocalLights == 0 && stLamp.localShadowTiles >= 1 && stLamp.localTintDraws >= 1);
        } else {
            std::printf("  (no ray tracing on this device: skipped)\n");
        }
    }

    TEST_STEP("round 11: depth in a flat surface (parallax occlusion mapping): the shift by the view angle, a cliff hides the floor behind it, its shadow, the cut at the edge");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = false;
        // Pictures (64 x 64). Heights: `mid` grey 128 everywhere (a flat floor at 0.502 of the depth); `step`: the left half
        // high (white), the right half deep (black): a cliff along u = 0.5. Colours: `halves`: red left of u = 0.5, green
        // right of it; `strip`: blue on the high half, a red strip on the floor right under the cliff (u 0.5..0.625), green
        // beyond it.
        {
            Image mid(64, 64), step(64, 64), halves(64, 64), strip(64, 64);
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x) {
                    mid.SetPixel(x, y, Color::FromBytes(128, 128, 128));
                    step.SetPixel(x, y, x < 32 ? Color::FromBytes(255, 255, 255) : Color::FromBytes(0, 0, 0));
                    halves.SetPixel(x, y, x < 32 ? Color::FromBytes(255, 0, 0) : Color::FromBytes(0, 255, 0));
                    strip.SetPixel(x, y, x < 32 ? Color::FromBytes(0, 0, 255) : x < 40 ? Color::FromBytes(255, 0, 0) : Color::FromBytes(0, 255, 0));
                }
            RegisterTexture("@okr_r11_mid", mid); RegisterTexture("@okr_r11_step", step);
            RegisterTexture("@okr_r11_halves", halves); RegisterTexture("@okr_r11_strip", strip);
            Image halvesV(64, 64);   // red below v = 0.5, green above
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x) halvesV.SetPixel(x, y, y < 32 ? Color::FromBytes(255, 0, 0) : Color::FromBytes(0, 255, 0));
            RegisterTexture("@okr_r11_halves_v", halvesV);
        }
        const int RW = 240, RH = 160;
        // A 4 m square panel facing up (its texture once across it: u along +x), unlit-bright under a sun from straight
        // above or tilted `sunTilt` degrees toward -x (its light then travels toward +x); the camera `angle` degrees from
        // straight above, leaning toward `side` x (-1: it looks toward +x).
        struct Relief { const char* height = ""; const char* colour = ""; float scale = 0.1f; bool shadows = false; bool clip = false;
                        float angle = 45.0f; float side = -1.0f; float sunTilt = 0.0f; float turn = 0.0f; float fov = 35.0f; };
        auto shootR = [&](const Relief& o, Mat4* vpOut, SceneRenderer::Stats* stOut) {
            Scene s{"relief"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            GameObject* g = s.CreateGameObject("Panel");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Plane(4.0f);
            m->mesh.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};   // u along +x, v along +z: mirrored uvs (v does not grow along normal x tangent)
            g->transform->localRotation = Quat::Euler(0.0f, o.turn, 0.0f);
            m->texture = o.colour; m->texFilter = MeshRenderer::TexFilter::Pixel;
            m->heightMap = o.height; m->heightScale = o.scale; m->heightShadows = o.shadows; m->heightClipEdges = o.clip;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.6f; sl->ambient = 0.2f; sl->castShadows = false;
            sun->transform->localRotation = Quat::Euler(90.0f, 0, 0);
            if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
            if (o.sunTilt != 0.0f) {   // its light travels down and toward +x
                const float t = o.sunTilt * 0.0174532925f;
                sun->transform->LookAt(sun->transform->Position() + Vec3{std::sin(t), -std::cos(t), 0.0f});
            }
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const float a = o.angle * 0.0174532925f;
            const Vec3 eye{o.side * 9.0f * std::sin(a), 9.0f * std::cos(a), 0.0f};
            const Mat4 vp = Mat4::Perspective(o.fov, (float)RW / RH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 0, -1});
            if (vpOut) *vpOut = vp;
            const float black[4] = {0, 0, 0, 1};
            std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, RW, RH, black), RW, RH);
            if (stOut) *stOut = fs->LastStats();
            return px;
        };
        // In the picture's middle row band: the world x where red turns to green (found between pixel centres along the
        // panel's own x, through the view-projection), and counts of mostly-red and of drawn pixels over the whole picture.
        auto worldXOfColumn = [&](const Mat4& vp, int col) {   // the panel's x seen at the middle row's pixel `col`
            double lo = -2.5, hi = 2.5;
            const Vec4 a0 = vp * Vec4{Vec3{(float)lo, 0, 0}, 1.0f}, a1 = vp * Vec4{Vec3{(float)hi, 0, 0}, 1.0f};
            const bool rising = a1.x / a1.w > a0.x / a0.w;
            for (int k = 0; k < 40; ++k) {
                const double mdl = 0.5 * (lo + hi);
                const Vec4 c = vp * Vec4{Vec3{(float)mdl, 0, 0}, 1.0f};
                const double px = (c.x / c.w * 0.5 + 0.5) * RW;
                if ((px < col + 0.5) == rising) lo = mdl; else hi = mdl;
            }
            return 0.5 * (lo + hi);
        };
        auto edgeX = [&](const std::vector<std::uint8_t>& px, const Mat4& vp) {   // where red hands over to green, in world x
            double sum = 0.0; int n = 0;
            // Only the panel's inner 2 m: toward its far edge the texture repeats (the ray lands past the edge: the other colour).
            const Vec4 e0 = vp * Vec4{Vec3{-1.0f, 0, 0}, 1.0f}, e1 = vp * Vec4{Vec3{1.0f, 0, 0}, 1.0f};
            const int c0 = (int)((e0.x / e0.w * 0.5f + 0.5f) * (float)RW), c1 = (int)((e1.x / e1.w * 0.5f + 0.5f) * (float)RW);
            for (int y = RH / 2 - 3; y <= RH / 2 + 3; ++y) {
                int redFirst = -1, redLast = -1, greenFirst = -1, greenLast = -1;   // the red and the green runs' ends in this row
                for (int x = std::max(0, std::min(c0, c1)); x <= std::min(RW - 1, std::max(c0, c1)); ++x) {
                    const std::size_t i = ((std::size_t)y * RW + x) * 4;
                    if (px[i] > px[i + 1] + 30) { if (redFirst < 0) redFirst = x; redLast = x; }
                    if (px[i + 1] > px[i] + 30) { if (greenFirst < 0) greenFirst = x; greenLast = x; }
                }
                if (redFirst < 0 || greenFirst < 0) continue;
                // Between the two runs (a pixel on the edge may be a mix of both and belong to neither).
                if (redLast < greenFirst) sum += 0.5 * (worldXOfColumn(vp, redLast) + worldXOfColumn(vp, greenFirst));
                else if (greenLast < redFirst) sum += 0.5 * (worldXOfColumn(vp, greenLast) + worldXOfColumn(vp, redFirst));
                else continue;
                ++n;
            }
            return n ? sum / n : 1e9;
        };
        auto count = [&](const std::vector<std::uint8_t>& px, int mode) {   // 0: mostly red, 1: anything drawn
            int n = 0;
            for (std::size_t i = 0; i + 3 < px.size(); i += 4)
                n += mode == 0 ? (px[i] > px[i + 1] + 30 && px[i] > px[i + 2] + 30) : (px[i] + px[i + 1] + px[i + 2] > 24);
            return n;
        };
        // 1. A flat floor at 0.502 of the depth: every point of it is seen where the ray lands, further from the camera by
        //    tan(the ray's angle) x the floor's depth (Depth 0.1 of a 4 m repeat: 0.4 m; the floor 0.2008 m down).
        Relief flat; flat.colour = "@okr_r11_halves";
        Relief deep = flat; deep.height = "@okr_r11_mid";
        Mat4 vp45, vp75;
        SceneRenderer::Stats stFlat, stDeep;
        const std::vector<std::uint8_t> flat45 = shootR(flat, &vp45, &stFlat), deep45 = shootR(deep, nullptr, &stDeep);
        Relief flatG = flat, deepG = deep;
        flatG.angle = deepG.angle = 75.0f;
        flatG.fov = deepG.fov = 14.0f;   // (zoomed in: seen this flat the panel is narrow in the picture)
        const std::vector<std::uint8_t> flat75 = shootR(flatG, &vp75, nullptr), deep75 = shootR(deepG, nullptr, nullptr);
        const double floorDepth = 0.1 * 4.0 * (128.0 / 255.0);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_r11_relief_flat45.png", rhitest::FlipRows(flat45.data(), RW, RH), RW, RH);
            rhitest::SaveUpright(std::string(shots) + "/okr_r11_relief_deep45.png", rhitest::FlipRows(deep45.data(), RW, RH), RW, RH);
        }
        const double shift45 = edgeX(deep45, vp45) - edgeX(flat45, vp45), shift75 = edgeX(deep75, vp75) - edgeX(flat75, vp75);
        // The ray that lands on the colour edge (x = 0, the floor's depth down) from the eye (9 sin a to the side, 9 cos a
        // up) enters the surface s = depth x 9 sin a / (9 cos a + depth) before it (similar triangles).
        auto entry = [&](double degrees) {
            const double a = degrees * 0.0174532925;
            return floorDepth * 9.0 * std::sin(a) / (9.0 * std::cos(a) + floorDepth);
        };
        std::printf("  a floor %.3f m down: the colour edge is seen %.3f m further on at 45 degrees (similar triangles: %.3f), %.3f m at 75 (%.3f);"
                    " relief draws %u (flat %u)\n", floorDepth, shift45, entry(45.0), shift75, entry(75.0), stDeep.reliefDraws, stFlat.reliefDraws);
        CHECK(stDeep.reliefDraws == 1 && stFlat.reliefDraws == 0);
        // The camera leans toward -x, so the landing point is further toward +x: the edge is seen at a smaller x. A pixel
        // is about 0.05 m of the panel at 45 degrees and, zoomed in, 0.06 m at 75 (the panel foreshortened): the room
        // below is a pixel and a half, for a rasterizer (WARP) that puts the edge one pixel elsewhere.
        CHECK(std::fabs(-shift45 - entry(45.0)) < 0.07);
        CHECK(std::fabs(-shift75 - entry(75.0)) < 0.09);
        // The same along the texture's other axis (the panel turned a quarter: its v now lies along the view; this panel's
        // uvs are mirrored, which the march must know, or the floor would shift the wrong way).
        Relief flatV = flat, deepV = deep;
        flatV.turn = deepV.turn = 90.0f; flatV.colour = deepV.colour = "@okr_r11_halves_v";
        const double shiftV = edgeX(shootR(deepV, nullptr, nullptr), vp45) - edgeX(shootR(flatV, nullptr, nullptr), vp45);
        std::printf("  along v (the panel turned a quarter): %.3f m\n", shiftV);
        CHECK(std::fabs(-shiftV - entry(45.0)) < 0.07);
        // The switch off (OKAY_RELIEF=0): the flat picture exactly.
        fs->Screen().relief = false;
        const std::vector<std::uint8_t> offPx = shootR(deep, nullptr, nullptr);
        fs->Screen().relief = true;
        int differ = 0;
        for (std::size_t i = 0; i + 3 < offPx.size(); i += 4) differ += offPx[i] != flat45[i] || offPx[i + 1] != flat45[i + 1] || offPx[i + 2] != flat45[i + 2];
        CHECK(differ == 0);
        // 2. A cliff: seen from the high side the floor right under it (the red strip, 0.5 m wide, the cliff 0.4 m high)
        //    is hidden at 60 degrees (the cliff hides tan(60) x 0.4 = 0.69 m of floor); seen from the low side it shows.
        Relief cliff; cliff.colour = "@okr_r11_strip"; cliff.height = "@okr_r11_step"; cliff.angle = 60.0f;
        Relief cliffFlat = cliff; cliffFlat.height = "";
        Relief cliffBack = cliff; cliffBack.side = 1.0f;
        const int redFlat = count(shootR(cliffFlat, nullptr, nullptr), 0), redHidden = count(shootR(cliff, nullptr, nullptr), 0);
        const int redShown = count(shootR(cliffBack, nullptr, nullptr), 0);
        std::printf("  a cliff: red pixels of the strip under it: %d flat, %d seen from the high side, %d from the low side\n", redFlat, redHidden, redShown);
        // (the height picture is a 128 x 128 copy, so the cliff's edge is a texel's ramp: a few red pixels may be left)
        CHECK(redFlat > 400 && redHidden * 10 < redFlat && redShown * 2 > redFlat);
        // 3. Depth Shadows: the sun 45 degrees from the high side, the camera straight above (no shift): the floor within
        //    0.4 m of the cliff is in its shadow, the floor far from it is not; without Depth Shadows both are lit alike.
        Relief sh; sh.colour = ""; sh.height = "@okr_r11_step"; sh.angle = 0.0f; sh.sunTilt = 45.0f; sh.shadows = true;
        Relief noSh = sh; noSh.shadows = false;
        Mat4 vpTop;
        const std::vector<std::uint8_t> shPx = shootR(sh, &vpTop, nullptr), noShPx = shootR(noSh, nullptr, nullptr);
        const double nearOn = r10Mean(shPx, RW, RH, vpTop, Vec3{0.2f, 0, 0}, 3, 2), farOn = r10Mean(shPx, RW, RH, vpTop, Vec3{1.3f, 0, 0}, 3, 2);
        const double nearOff = r10Mean(noShPx, RW, RH, vpTop, Vec3{0.2f, 0, 0}, 3, 2), farOff = r10Mean(noShPx, RW, RH, vpTop, Vec3{1.3f, 0, 0}, 3, 2);
        const double highOn = r10Mean(shPx, RW, RH, vpTop, Vec3{-1.0f, 0, 0}, 3, 2);
        std::printf("  the cliff's shadow from the sun at 45 degrees: the floor 0.2 m from it %.1f, 1.3 m from it %.1f, the high part %.1f;"
                    " without Depth Shadows %.1f and %.1f\n", nearOn, farOn, highOn, nearOff, farOff);
        CHECK(nearOn < farOn - 40.0 && std::fabs(nearOff - farOff) < 3.0 && std::fabs(farOn - farOff) < 3.0 && std::fabs(highOn - farOn) < 3.0);
        // 4. Cut Off At Edges: at 45 degrees the floor 0.2 m down is cut where its ray leaves the panel: the panel's far
        //    0.2 m is gone (a twentieth of its 4 m), nothing else.
        Relief cut = deep; cut.clip = true;
        const int drawnAll = count(deep45, 1), drawnCut = count(shootR(cut, nullptr, nullptr), 1);
        std::printf("  Cut Off At Edges: %d pixels of the panel drawn, %d with the cut (%.3f; the far 0.2 m of 4 m: about 0.95)\n",
                    drawnAll, drawnCut, (double)drawnCut / std::max(drawnAll, 1));
        CHECK(drawnCut < drawnAll * 0.975 && drawnCut > drawnAll * 0.91);
    }

    // ---- round 12: cut-out materials (MeshRenderer::alphaCutoff) and shadows from particles ----
    // A 64 x 64 picture whose alpha is 1 where u < 0.5 and 0 elsewhere (`halfCut`), and a fence: wooden slats with gaps
    // and two rails (`fence`), both registered by name.
    {
        Image half(64, 64), fence(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                half.SetPixel(x, y, Color{1.0f, 1.0f, 1.0f, x < 32 ? 1.0f : 0.0f});
                const bool slat = (x % 16) < 9, rail = (y >= 10 && y < 16) || (y >= 46 && y < 52);
                const float grain = 0.85f + 0.15f * (float)((x * 7 + y * 3) % 5) / 4.0f;
                fence.SetPixel(x, y, Color{0.55f * grain, 0.36f * grain, 0.2f * grain, (slat || rail) ? 1.0f : 0.0f});
            }
        RegisterTexture("@r12_half_cut", half);
        RegisterTexture("@r12_fence", fence);
    }
    // The pane of round 11's scene as a thin flat sheet (one face, both sides drawn) with the half-cut picture.
    const std::function<void(MeshRenderer&)> r12Cut = [](MeshRenderer& m) {
        m.mesh = Mesh::Plane(2.0f); m.texture = "@r12_half_cut"; m.alphaCutoff = 0.5f;
    };
    const std::function<void(MeshRenderer&)> r12Uncut = [](MeshRenderer& m) { m.mesh = Mesh::Plane(2.0f); m.texture = "@r12_half_cut"; };
    // Four floor points under the sheet's quarters; a half-cut sheet lets the light through two of them (one side).
    const Vec3 r12Pts[4] = {{-0.5f, 0, -0.5f}, {0.5f, 0, -0.5f}, {-0.5f, 0, 0.5f}, {0.5f, 0, 0.5f}};
    auto r12Shares = [&](const std::vector<std::uint8_t>& px, const std::vector<std::uint8_t>& dark, const std::vector<std::uint8_t>& open,
                         double out[4]) {
        for (int k = 0; k < 4; ++k) {
            const double d = r10Mean(dark, TPW, TPH, r11Vp, r12Pts[k], 3, 2), o = r10Mean(open, TPW, TPH, r11Vp, r12Pts[k], 3, 2);
            out[k] = (r10Mean(px, TPW, TPH, r11Vp, r12Pts[k], 3, 2) - d) / std::max(o - d, 1.0);
        }
    };
    // Lit and dark quarters: exactly two with at least `hi` of the light and two with at most `lo`, the lit two on one side.
    auto r12Halved = [](const double v[4], double lo, double hi) {
        int lit = 0, dark = 0;
        for (int k = 0; k < 4; ++k) { lit += v[k] >= hi; dark += v[k] <= lo; }
        const bool side = (v[0] >= hi && v[1] >= hi) || (v[2] >= hi && v[3] >= hi) || (v[0] >= hi && v[2] >= hi) || (v[1] >= hi && v[3] >= hi);
        return lit == 2 && dark == 2 && side;
    };

    TEST_STEP("round 12: cut-out materials: a sheet whose picture is cut away on one half casts a shadow from the other half only (sun, spot, point)");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        static const char* const kLamp12[3] = {"the sun", "a spot light", "a point light"};
        for (int lamp = 0; lamp < 3; ++lamp) {
            SceneRenderer::Stats stCut{};
            const std::vector<std::uint8_t> open = r11Pane(lamp, nullptr, nullptr), dark = r11Pane(lamp, &r12Uncut, nullptr);
            const std::vector<std::uint8_t> cut = r11Pane(lamp, &r12Cut, &stCut);
            double v[4], u[4];
            r12Shares(cut, dark, open, v);
            r12Shares(dark, dark, open, u);
            std::printf("  %s: light at the four quarters under the half-cut sheet %.2f %.2f %.2f %.2f (uncut: %.2f %.2f %.2f %.2f);"
                        " cut-out shadow draws %u\n", kLamp12[lamp], v[0], v[1], v[2], v[3], u[0], u[1], u[2], u[3], stCut.cutoutShadowDraws);
            CHECK(r12Halved(v, 0.15, 0.85));
            CHECK(stCut.cutoutShadowDraws >= 1);
            // A blended sheet (alpha 0.5, no cut-out) with the same picture: the picture's alpha now counts in its tinted
            // shadow (round 11 read its colour only: half the light everywhere). Its cut half lets all through, the rest half.
            const std::function<void(MeshRenderer&)> blended = [](MeshRenderer& m) {
                m.mesh = Mesh::Plane(2.0f); m.texture = "@r12_half_cut"; m.color = Color{1.0f, 1.0f, 1.0f, 0.5f};
            };
            double b[4];
            r12Shares(r11Pane(lamp, &blended, nullptr), dark, open, b);
            int full = 0, halfLit = 0;
            for (int k = 0; k < 4; ++k) { full += b[k] > 0.9; halfLit += std::fabs(b[k] - 0.5) < 0.08; }
            std::printf("    a blended sheet with the picture: %.2f %.2f %.2f %.2f\n", b[0], b[1], b[2], b[3]);
            CHECK(full == 2 && halfLit == 2);
        }
        // The sheet itself, seen from above over a blue background: its cut half shows the background (lit discards it;
        // the uncut sheet draws the picture's see-through half dark, its colour premultiplied); a cut-out sheet with alpha
        // 0.5 is still solid where its picture is (not blended: no half-red pixels), its cut line within a texel.
        {
            auto sheetPixels = [&](const std::function<void(MeshRenderer&)>& mat, float alpha) {
                Scene s{"sheet"};
                s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
                GameObject* g = s.CreateGameObject("Sheet");
                auto* m = g->AddComponent<MeshRenderer>();
                mat(*m);
                m->color = Color{1.0f, 0.0f, 0.0f, alpha};
                m->unlit = true;
                GameObject* sun = s.CreateGameObject("Sun");
                sun->AddComponent<Light>()->castShadows = false;
                s.Start(); s.Update(0.0f); ApplySceneLight(s);
                const Vec3 eye{0, 4, 0.001f};
                const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
                const float blue[4] = {0, 0, 1, 1};
                std::vector<std::uint8_t> px;
                for (int f = 0; f < 3; ++f)   // (the picture is streamed in: its first frame may draw without it)
                    px = rhitest::Bytes(r->RenderScene(s, vp, eye, 96, 96, blue), 96, 96);
                int red = 0, half = 0, bg = 0;
                for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
                    red += px[i] > 200 && px[i + 1] < 40 && px[i + 2] < 40;
                    half += px[i] > 90 && px[i] < 170 && px[i + 2] < 40;
                    bg += px[i] < 40 && px[i + 2] > 200;
                }
                return std::array<int, 3>{red, half, bg};
            };
            const auto whole = sheetPixels(r12Uncut, 1.0f), cutP = sheetPixels(r12Cut, 1.0f), cutHalfAlpha = sheetPixels(r12Cut, 0.5f);
            std::printf("  the sheet seen from above: red / background pixels whole %d / %d, cut %d / %d, cut with alpha 0.5 %d / %d"
                        " (half-red pixels %d)\n", whole[0], whole[2], cutP[0], cutP[2], cutHalfAlpha[0], cutHalfAlpha[2], cutHalfAlpha[1]);
            // Measured: the cut adds the sheet's see-through half (about 2100 pixels) to the background; red stays.
            CHECK(whole[0] > 1000 && std::abs(cutP[0] - whole[0]) < whole[0] / 20);
            CHECK(cutP[2] - whole[2] > whole[0] * 8 / 10);
            CHECK(std::abs(cutHalfAlpha[0] - cutP[0]) < cutP[0] / 10 && cutHalfAlpha[1] < 20);
        }
        // The other depth-like passes draw it through their CUTOUT variants: with TAA (the motion picture) and the contact
        // shadows (the early distance picture) on, the cut-out sheet's draws there count.
        {
            fs->Screen().antiAliasing = AntiAliasing::Temporal;
            fs->Screen().contactShadows = true;
            SceneRenderer::Stats st{};
            r11Pane(0, &r12Cut, &st);
            std::printf("  with TAA and contact shadows: cut-out pass draws %u\n", st.cutoutPassDraws);
            CHECK(st.cutoutPassDraws >= 2);
            r11Plain(fs);
        }
    }

    TEST_STEP("round 12: cut-out materials in a ray-traced frame: the rays pass the sheet, the tint map holds its holes");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = true; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        if (fs->RayTracingReady()) {
            auto settled = [&](const std::function<void(MeshRenderer&)>* pane, SceneRenderer::Stats* out) {
                r11Pane(0, pane, nullptr); r11Pane(0, pane, nullptr);
                return r11Pane(0, pane, out);
            };
            SceneRenderer::Stats st{};
            const std::vector<std::uint8_t> open = settled(nullptr, nullptr), dark = settled(&r12Uncut, nullptr), cut = settled(&r12Cut, &st);
            double v[4];
            r12Shares(cut, dark, open, v);
            std::printf("  traced %d: the four quarters %.2f %.2f %.2f %.2f; cut-out tint casters %u, sun tint draws %u\n",
                        st.rayTraced ? 1 : 0, v[0], v[1], v[2], v[3], st.cutoutTintCasters, st.sunTintDraws);
            CHECK(st.rayTraced && st.cutoutTintCasters == 1 && st.sunTintDraws >= 1);
            CHECK(r12Halved(v, 0.25, 0.75));   // (the tint map's texels are coarser than the cascades')
        } else {
            std::printf("  (no ray tracing on this device: skipped)\n");
        }
    }

    // A still puff 2.2 m over the floor of round 11's scene (white, alpha `a`, `count` of them on one spot).
    auto r12Smoke = [&](int lamp, float a, int count, bool casts, SceneRenderer::Stats* stOut) {
        Scene s{"particle shadow"};
        s.renderSettings.skybox = false;
        s.renderSettings.tonemap = false;
        AddLightFloor(s, 12.0f);
        if (count > 0) {
            // (2 m across: its solid core 0.8 m in radius, several texels of the sun's tint map, 224 a cascade)
            ParticleSystem* ps = r10Puff(s, Vec3{0, 2.2f, 0}, 2.0f, count);
            ps->startColor = Color(1.0f, 1.0f, 1.0f, a);
            ps->lighting = 0.0f; ps->softness = 0.0f; ps->castShadows = casts;
        }
        r11Lights(s, lamp);
        // (a box far off to the side so the frame always has an opaque caster in the light's views)
        GameObject* b = s.CreateGameObject("Post");
        b->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(0.2f);
        b->transform->localPosition = Vec3{4.5f, 0.1f, -4.5f};
        s.Start(); s.Update(0.01f); ApplySceneLight(s);
        return r11Shot(s, stOut);
    };

    TEST_STEP("round 12: particles cast shadows: a puff of alpha a lets 1 - a of the light through (sun, spot, point); the switch turns it off");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        fs->Screen().particleShadows = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        r->SetDrawParticles(true);
        static const char* const kLampP[3] = {"the sun", "a spot light", "a point light"};
        // The floor under the puff, as a share of the open floor's light (0: the floor with the sun or lamp off).
        auto share = [&](const std::vector<std::uint8_t>& px, const std::vector<std::uint8_t>& open, const std::vector<std::uint8_t>& none) {
            const double o = r10Mean(open, TPW, TPH, r11Vp, r11Under, 3, 2), n = r10Mean(none, TPW, TPH, r11Vp, r11Under, 3, 2);
            return (r10Mean(px, TPW, TPH, r11Vp, r11Under, 3, 2) - n) / std::max(o - n, 1.0);
        };
        for (int lamp = 0; lamp < 3; ++lamp) {
            const std::vector<std::uint8_t> open = r12Smoke(lamp, 0.5f, 0, true, nullptr);
            // "No light": a solid box where the puff is (its full shadow).
            const std::vector<std::uint8_t> none = r11Pane(lamp, &r11Solid, nullptr);
            SceneRenderer::Stats st{};
            const double half = share(r12Smoke(lamp, 0.5f, 1, true, &st), open, none);
            const double two = share(r12Smoke(lamp, 0.5f, 2, true, nullptr), open, none);
            const double thick = share(r12Smoke(lamp, 0.9f, 1, true, nullptr), open, none);
            const double notCasting = share(r12Smoke(lamp, 0.5f, 1, false, nullptr), open, none);
            fs->Screen().particleShadows = false;
            const double off = share(r12Smoke(lamp, 0.5f, 1, true, nullptr), open, none);
            fs->Screen().particleShadows = true;
            std::printf("  %s: the floor under a puff of alpha 0.5 keeps %.2f of the light (two puffs %.2f, alpha 0.9 %.2f); not casting %.2f,"
                        " the switch off %.2f; batches into the tint maps %u\n", kLampP[lamp], half, two, thick, notCasting, off,
                        st.particleShadowBatches);
            CHECK(st.particleShadowBatches >= 1);
            CHECK(std::fabs(half - 0.5) < 0.08 && std::fabs(two - 0.25) < 0.08 && std::fabs(thick - 0.1) < 0.08);
            CHECK(notCasting > 0.95 && off > 0.95);
        }
    }

    TEST_STEP("round 12: particles in the motion picture: TAA follows a moving puff instead of the wall behind it");
    if (SceneRenderer* fs = r->Scene3D()) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = false;
        r->SetDrawParticles(true);
        const int MW = 160, MH = 96;
        const Vec3 eyeM{0, 1.0f, 6.0f};
        const Mat4 vpM = Mat4::Perspective(45.0f, (float)MW / MH, 0.1f, 100.0f) * Mat4::LookAt(eyeM, Vec3{0, 1.0f, 0}, Vec3{0, 1, 0});
        const float black[4] = {0, 0, 0, 1};
        // A dark wall behind a white puff that flies across the picture at 3 m/s (0.1 m a frame of 1/30 s).
        auto makeScene = [&](Scene& s) {
            s.renderSettings.skybox = false; s.renderSettings.tonemap = false;
            GameObject* w = s.CreateGameObject("Wall");
            auto* wm = w->AddComponent<MeshRenderer>();
            wm->mesh = Mesh::Cube(1.0f); wm->color = Color{0.15f, 0.15f, 0.2f, 1.0f}; wm->unlit = true;
            w->transform->localScale = Vec3{20.0f, 10.0f, 0.2f}; w->transform->localPosition = Vec3{0, 1.0f, -2.0f};
            ParticleSystem* ps = r10Puff(s, Vec3{-2.4f, 1.0f, 0}, 0.8f, 1);
            ps->shapeRadius = 0.0f; ps->startVelocity = Vec3{3.0f, 0, 0}; ps->lighting = 0.0f; ps->softness = 0.0f; ps->castShadows = false;
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>()->castShadows = false;
            s.Start(); s.Update(1.0f / 30.0f); ApplySceneLight(s);
        };
        auto taaError = [&](bool motion, SceneRenderer::Stats* st) {
            const int fill = 16, cycle = std::max(fs->Screen().taa.jitterFrames, 1);
            Scene a{"plain"}, b{"taa"};
            makeScene(a); makeScene(b);
            fs->Screen().antiAliasing = AntiAliasing::Off;
            std::vector<std::vector<std::uint8_t>> plain;
            for (int f = 1; f < fill + cycle; ++f) {
                a.Update(1.0f / 30.0f);
                if (f >= fill) plain.push_back(rhitest::Bytes(r->RenderScene(a, vpM, eyeM, MW, MH, black), MW, MH));
            }
            fs->Screen().antiAliasing = AntiAliasing::Temporal;
            fs->Screen().particleMotion = motion;
            fs->RestartHistory();
            double e = 0.0;
            for (int f = 1; f < fill + cycle; ++f) {
                b.Update(1.0f / 30.0f);
                const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(b, vpM, eyeM, MW, MH, black), MW, MH);
                if (f >= fill) {
                    const std::vector<std::uint8_t>& p0 = plain[(std::size_t)(f - fill)];
                    // Over the puff and its trail: the pixels brighter than the wall (38) in either frame.
                    double d = 0.0;
                    int n = 0;
                    for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
                        if (Luma(px, i) < 60.0 && Luma(p0, i) < 60.0) continue;
                        d += std::fabs(Luma(px, i) - Luma(p0, i));
                        ++n;
                    }
                    e += d / std::max(n, 1);
                }
            }
            if (st) *st = fs->LastStats();
            fs->Screen().antiAliasing = AntiAliasing::Off;
            fs->Screen().particleMotion = true;
            return e / cycle;
        };
        SceneRenderer::Stats stOn{};
        const double on = taaError(true, &stOn), off = taaError(false, nullptr);
        std::printf("  TAA against the frame without it, a puff flying at 3 m/s: with its own motion %.3f, with the wall's (before) %.3f;"
                    " particle batches in the motion picture %u\n", on, off, stOn.particleMotionBatches);
        CHECK(stOn.particleMotionBatches >= 1);
        CHECK(on < off * 0.75);
    }

    TEST_STEP("round 12: large pictures for people to look at (only with OKAY_TEST_SHOTS): a fence and leaves with cut-out shadows, smoke casting a shadow");
    if (SceneRenderer* fs = r->Scene3D(); fs && shots) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        fs->Screen().softShadows = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        r->SetDrawParticles(true);
        const int PW = 640, PH = 400;
        const float black[4] = {0, 0, 0, 1};
        auto lowSun = [](Scene& s) {
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 1.0f; sl->ambient = 0.3f; sl->color = Color{1.0f, 0.9f, 0.75f, 1.0f};
            sun->transform->localRotation = Quat::Euler(32.0f, 140.0f, 0.0f);
            if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-32.0f, 140.0f, 0.0f);
        };
        auto ground = [](Scene& s) {
            GameObject* g = s.CreateGameObject("Ground");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Cube(1.0f); m->color = Color{0.55f, 0.62f, 0.4f, 1.0f};
            g->transform->localScale = Vec3{30.0f, 0.2f, 30.0f}; g->transform->localPosition = Vec3{0, -0.1f, 0};
        };
        auto fenceShot = [&](bool cut, const char* name) {
            Scene s{"fence"};
            s.renderSettings.skybox = true; s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            s.renderSettings.skyTop = Color{0.35f, 0.5f, 0.8f, 1.0f}; s.renderSettings.skyHorizon = Color{0.85f, 0.8f, 0.7f, 1.0f};
            ground(s);
            lowSun(s);
            for (int k = 0; k < 4; ++k) {   // four fence panels 2 m wide, 1.2 m high, standing in a row
                GameObject* p = s.CreateGameObject("Fence");
                auto* m = p->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Plane(1.0f); m->texture = "@r12_fence"; m->alphaCutoff = cut ? 0.5f : 0.0f;
                p->transform->localScale = Vec3{2.0f, 1.0f, 1.2f};
                p->transform->localRotation = Quat::Euler(90.0f, 0.0f, 0.0f);
                p->transform->localPosition = Vec3{-3.0f + 2.0f * k, 0.6f, 0.0f};
            }
            for (int k = 0; k < 3; ++k) {   // leaves: crossed cards of the half-cut picture as a shrub
                GameObject* p = s.CreateGameObject("Leaves");
                auto* m = p->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Plane(1.0f); m->texture = "@r12_fence"; m->color = Color{0.35f, 0.75f, 0.3f, 1.0f};
                m->alphaCutoff = cut ? 0.5f : 0.0f; m->tiling = Vec2{3.0f, 3.0f};
                p->transform->localScale = Vec3{1.4f, 1.0f, 1.4f};
                p->transform->localRotation = Quat::Euler(90.0f, 60.0f * k, 0.0f);
                p->transform->localPosition = Vec3{2.2f, 0.75f, 2.0f};
            }
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0.5f, 2.6f, 6.5f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)PW / PH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0.4f, 0}, Vec3{0, 1, 0});
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, PW, PH, black), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), PW, PH), PW, PH);
        };
        fenceShot(false, "okr_r12_fence_before.png");
        fenceShot(true, "okr_r12_fence_after.png");
        auto smokeShot = [&](bool on, const char* name) {
            Scene s{"smoke"};
            s.renderSettings.skybox = true; s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            s.renderSettings.skyTop = Color{0.35f, 0.5f, 0.8f, 1.0f}; s.renderSettings.skyHorizon = Color{0.85f, 0.8f, 0.7f, 1.0f};
            ground(s);
            lowSun(s);
            GameObject* box = s.CreateGameObject("Chimney");
            auto* bm = box->AddComponent<MeshRenderer>();
            bm->mesh = Mesh::Cube(1.0f); bm->color = Color{0.6f, 0.35f, 0.3f, 1.0f};
            box->transform->localScale = Vec3{0.8f, 2.0f, 0.8f}; box->transform->localPosition = Vec3{-1.5f, 1.0f, -1.0f};
            GameObject* go = s.CreateGameObject("Smoke");
            go->transform->localPosition = Vec3{-1.5f, 2.0f, -1.0f};
            auto* ps = go->AddComponent<ParticleSystem>();
            ps->ApplyPreset(ParticleSystem::Preset::Smoke);
            ps->castShadows = true;
            s.Start();
            for (int f = 0; f < 150; ++f) s.Update(1.0f / 30.0f);   // a column of smoke
            ApplySceneLight(s);
            fs->Screen().particleShadows = on;
            const Vec3 eye{2.5f, 3.0f, 7.0f};
            const Mat4 vp = Mat4::Perspective(50.0f, (float)PW / PH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{-0.8f, 1.5f, -0.5f}, Vec3{0, 1, 0});
            const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, PW, PH, black), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), PW, PH), PW, PH);
            fs->Screen().particleShadows = true;
        };
        smokeShot(false, "okr_r12_smoke_shadow_before.png");
        smokeShot(true, "okr_r12_smoke_shadow_after.png");
    } else {
        std::printf("  (OKAY_TEST_SHOTS not set: not drawn)\n");
    }

    TEST_STEP("round 11: large pictures for people to look at (only with OKAY_TEST_SHOTS)");
    if (SceneRenderer* fs = shots ? r->Scene3D() : nullptr) {
        R11Keep keep(fs);   // (puts the settings back at the end of the step)
        r11Plain(fs);
        fs->Screen().softShadows = true;
        SceneRenderer::RayTracing() = false; SceneRenderer::RayTracedGI() = false; ShadowsEnabled() = true;
        const int BW = 640, BH = 400;
        const float sky[4] = {0.45f, 0.6f, 0.8f, 1.0f};
        auto save = [&](const char* name, const std::vector<std::uint8_t>& px) {
            rhitest::SaveUpright(std::string(shots) + "/" + name, rhitest::FlipRows(px.data(), BW, BH), BW, BH);
        };
        // Three panes of coloured glass and a half see-through white sheet standing on a floor, the sun low behind them,
        // a solid post beside them: before (the switch off) the glass casts black and the sheet nothing.
        {
            Scene s{"round 11 glass"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            AddLightFloor(s, 30.0f);
            auto slab = [&](const char* name, Vec3 at, Vec3 scale, Color c, float transmission) {
                GameObject* g = s.CreateGameObject(name);
                auto* m = g->AddComponent<MeshRenderer>();
                m->mesh = Mesh::Cube(1.0f); m->color = c; m->transmission = transmission; m->roughness = 0.1f; m->specular = 0.5f;
                g->transform->localPosition = at; g->transform->localScale = scale;
            };
            slab("Red glass", Vec3{-3.0f, 1.0f, 0}, Vec3{1.4f, 2.0f, 0.06f}, Color{0.95f, 0.25f, 0.2f, 1.0f}, 1.0f);
            slab("Green glass", Vec3{-1.3f, 1.0f, 0}, Vec3{1.4f, 2.0f, 0.06f}, Color{0.3f, 0.9f, 0.35f, 1.0f}, 1.0f);
            slab("Blue glass", Vec3{0.4f, 1.0f, 0}, Vec3{1.4f, 2.0f, 0.06f}, Color{0.3f, 0.45f, 0.95f, 1.0f}, 1.0f);
            slab("Sheet", Vec3{2.1f, 1.0f, 0}, Vec3{1.4f, 2.0f, 0.02f}, Color{1.0f, 1.0f, 1.0f, 0.5f}, 0.0f);
            slab("Post", Vec3{3.6f, 1.0f, 0}, Vec3{0.3f, 2.0f, 0.3f}, Color::FromBytes(150, 120, 90), 0.0f);
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.75f; sl->ambient = 0.18f;
            sun->transform->LookAt(sun->transform->Position() + Vec3{0.15f, -0.75f, 1.0f});   // from behind the panes, toward the camera
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0.5f, 3.2f, 7.5f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)BW / BH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0.3f, 0.5f, 1.2f}, Vec3{0, 1, 0});
            fs->Screen().seeThroughShadows = false;
            save("okr_r11_glass_before.png", rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, sky), BW, BH));
            fs->Screen().seeThroughShadows = true;
            save("okr_r11_glass_after.png", rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, sky), BW, BH));
        }
        // A cobbled floor seen along it: round stones (a height picture of domes, a colour picture of grey stones in dark
        // joints), the sun low from the side: before (the switch off) flat paint, after stones that hide and shade the joints.
        {
            Image hgt(128, 128), col(128, 128);
            for (int y = 0; y < 128; ++y)
                for (int x = 0; x < 128; ++x) {
                    const int row = y / 32;
                    const float fx = std::fmod((float)x + (row % 2 ? 16.0f : 0.0f), 32.0f) - 16.0f, fy = (float)(y % 32) - 16.0f;
                    const float d = std::sqrt(fx * fx + fy * fy) / 14.0f;   // 0 at a stone's middle, 1 at its rim
                    const float h = d < 1.0f ? std::sqrt(1.0f - d * d) : 0.0f;
                    const int stone = (x / 32 * 7 + row * 13) % 5;
                    const std::uint8_t g = (std::uint8_t)(d < 1.0f ? 120 + stone * 14 : 52);
                    hgt.SetPixel(x, y, Color::FromBytes((std::uint8_t)(h * 255.0f), (std::uint8_t)(h * 255.0f), (std::uint8_t)(h * 255.0f)));
                    col.SetPixel(x, y, Color::FromBytes(g, (std::uint8_t)(g - 6), (std::uint8_t)(g - 14)));
                }
            RegisterTexture("@okr_r11_cobble_h", hgt); RegisterTexture("@okr_r11_cobble_c", col);
            Scene s{"round 11 cobbles"};
            s.renderSettings.skybox = false;
            s.renderSettings.tonemap = false;
            GameObject* g = s.CreateGameObject("Cobbles");
            auto* m = g->AddComponent<MeshRenderer>();
            m->mesh = Mesh::Plane(8.0f);
            m->mesh.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            m->tiling = Vec2{4.0f, 4.0f};
            m->texture = "@okr_r11_cobble_c"; m->heightMap = "@okr_r11_cobble_h"; m->heightScale = 0.08f;
            GameObject* sun = s.CreateGameObject("Sun");
            Light* sl = sun->AddComponent<Light>();
            sl->intensity = 0.85f; sl->ambient = 0.2f; sl->castShadows = false;
            sun->transform->LookAt(sun->transform->Position() + Vec3{1.0f, -0.55f, 0.3f});
            s.Start(); s.Update(0.0f); ApplySceneLight(s);
            const Vec3 eye{0.0f, 1.1f, 4.6f};
            const Mat4 vp = Mat4::Perspective(45.0f, (float)BW / BH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 1.0f}, Vec3{0, 1, 0});
            fs->Screen().relief = false;
            save("okr_r11_cobbles_before.png", rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, sky), BW, BH));
            fs->Screen().relief = true;
            save("okr_r11_cobbles_after.png", rhitest::Bytes(r->RenderScene(s, vp, eye, BW, BH, sky), BW, BH));
        }
    }

    Round13(*r, shots);
    Round14(*r, shots);
    Round15(*r, shots);
    Round16(*r, shots);
    // (after the steps that expect a renderer that has drawn nothing yet)
    DefaultLook(*r, shots);
    NormalMapGreen(*r, tmpDir.Dir().generic_string(), shots);
    RoughnessGrid(*r, shots);

    TEST_STEP("every pass program bound every texture it samples, for each of its draws (Direct3D reads nothing otherwise)");
    std::printf("  draws with a sampled texture slot left unbound, over every pass program: %u\n", PassProgram::AllUnboundDraws());
    CHECK(PassProgram::AllUnboundDraws() == 0);

    TEST_STEP("shut down");
    r.reset();
    TEST_MAIN_RESULT();
}
