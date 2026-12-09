// The OpenGL okay::platform::Painter (engine/src/Platform/GLPainter.cpp) on a real own-backend window under Xvfb
// (tests/run_under_xvfb.sh, Mesa's software GL): the same drawing sequence on the GL painter and on the software
// painter (the reference, OkayUI::soft::CreateBitmapPainter) must give the same picture within GPU rounding.
// Also: kind, driver name, output size, textures, render targets, read-back, two painters on two windows (each
// keeps its own GL context current), resize, and refusals. Exit 77 = skipped (no display, no GLX).
//
// Also the 3D frame shown with no read-back: the GL renderer (okay::GLRenderer) on a context that shares textures with the
// painter's draws straight into a painter texture (RenderToGLTexture), and the window shows the same pixels as the old
// read-back path (RenderToPixels, UpdateTexture), with no glReadPixels in the normal frame.
//
// Also: the editor's OpenGL views draw particles inside that frame (the renderer's particle pass; the editor's CPU billboard loop
// is guarded in its source), and a resize after a frame that did not end in a swap still gives the painter its whole window.
//
// OKAY_GL_PAINTER_SHOTS=<dir> writes gl.ppm and soft.ppm of the compared frame there (to look at, never committed).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Render/GLRenderer.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/Painter.hpp"
#include "OkayUI_SoftPainter.hpp"
#include "painter_test_scene.hpp"   // Compare, WritePpm, CheckTextureRules (shared with the Direct3D 11 painter's test)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace okay::platform;
namespace ui2d = okay::ui2d;

namespace {
constexpr int W = 320, H = 240;

void Pump(Backend& b, int ms) {
    const auto t0 = std::chrono::steady_clock::now();
    do {
        Event e;
        while (b.PollEvent(e)) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(ms));
}

std::vector<std::uint8_t> Checker(int n, std::uint8_t a = 255) {   // n x n, 1-texel cells: red / white, top-left texel blue
    std::vector<std::uint8_t> px((size_t)n * n * 4);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            std::uint8_t* p = &px[((size_t)y * n + x) * 4];
            const bool odd = ((x + y) & 1) != 0;
            p[0] = odd ? 255 : 230; p[1] = odd ? 255 : 20; p[2] = odd ? 255 : 20; p[3] = a;
        }
    px[0] = 0; px[1] = 0; px[2] = 255;
    return px;
}

// Every primitive the apps use, in one frame. `step` limits how far it goes (to locate a difference).
void Scene(Painter& p) {
    p.SetClipRect(nullptr);
    p.SetScale(1, 1);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(20, 40, 60, 255);
    p.Clear();
    // opaque fill, blended fill over it, a "None" fill that writes its alpha as it is
    p.SetDrawColor(220, 30, 30, 255);
    ui2d::Rect r{10, 10, 100, 50}; p.FillRect(&r);
    p.SetBlendMode(BlendMode::Blend);
    p.SetDrawColor(30, 220, 30, 128);
    r = {60, 30, 100, 50}; p.FillRect(&r);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(200, 200, 40, 90);
    r = {170, 10, 20, 20}; p.FillRect(&r);
    // float rectangle (pixel centre rule), outline, lines, points
    p.SetBlendMode(BlendMode::Blend);
    p.SetDrawColor(250, 250, 250, 255);
    ui2d::FRect fr{200.4f, 12.6f, 30.2f, 9.7f}; p.FillRectF(&fr);
    r = {240, 10, 40, 30}; p.DrawRect(&r);
    p.DrawLine(10, 70, 120, 110);
    p.DrawLine(10, 120, 150, 120);
    p.DrawLine(150, 70, 150, 115);
    p.DrawLineF(160.5f, 70.2f, 200.7f, 100.9f);
    p.DrawPoint(5, 5); p.DrawPoint(300, 230);
    // clip
    ui2d::Rect clip{250, 50, 40, 40}; p.SetClipRect(&clip);
    p.SetDrawColor(40, 90, 250, 255);
    r = {230, 30, 100, 100}; p.FillRect(&r);
    p.SetClipRect(nullptr);
    // scale 2
    p.SetScale(2, 2);
    p.SetDrawColor(250, 120, 0, 200);
    r = {150, 65, 10, 8}; p.FillRect(&r);
    p.SetScale(1, 1);
    // textures: nearest checker scaled, flipped, rotated 90, colour and alpha mod, linear
    TextureDesc td; td.width = 8; td.height = 8;
    const auto ck = Checker(8);
    ui2d::Tex t = p.CreateTexture(td, ck.data());
    ui2d::Rect dst{10, 130, 64, 64}; p.Copy(t, nullptr, &dst);
    ui2d::Rect src{0, 0, 4, 4}; ui2d::FRect fdst{80, 130, 32, 32}; p.CopyF(t, &src, &fdst);
    dst = {120, 130, 48, 48}; p.CopyEx(t, nullptr, &dst, 0.0, nullptr, 1);
    dst = {175, 130, 48, 48}; p.CopyEx(t, nullptr, &dst, 90.0, nullptr, 2);
    p.SetTextureColorMod(t, 128, 255, 64); p.SetTextureAlphaMod(t, 160);
    dst = {230, 130, 40, 40}; p.Copy(t, nullptr, &dst);
    p.SetTextureColorMod(t, 255, 255, 255); p.SetTextureAlphaMod(t, 255);
    // a sub-rectangle update with its own pitch
    std::vector<std::uint8_t> up((size_t)3 * 2 * 4 + 8, 0);   // 3 x 2 pixels, pitch 16 bytes
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 3; ++x) { std::uint8_t* q = &up[(size_t)y * 16 + (size_t)x * 4]; q[0] = 0; q[1] = 200; q[2] = 0; q[3] = 255; }
    ui2d::Rect ur{2, 3, 3, 2};
    CHECK(p.UpdateTexture(t, &ur, up.data(), 16));
    dst = {275, 130, 40, 40}; p.Copy(t, nullptr, &dst);
    TextureDesc ld; ld.width = 8; ld.height = 8; ld.scale = ScaleMode::Linear;
    ui2d::Tex tl = p.CreateTexture(ld, ck.data());
    dst = {10, 200, 80, 32}; p.Copy(tl, nullptr, &dst);
    // geometry: coloured triangles with indices, textured triangles, a texture drawn without blending
    const ui2d::RGBA c1{250, 250, 0, 255}, c2{0, 0, 255, 255}, c3{255, 0, 255, 120};
    ui2d::Vertex v[4] = {{{100, 200}, c1, {0, 0}}, {{160, 200}, c2, {1, 0}}, {{160, 236}, c3, {1, 1}}, {{100, 236}, c1, {0, 1}}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    p.Geometry(nullptr, v, 4, idx, 6);
    for (auto& q : v) { q.position.x += 70; q.color = ui2d::RGBA{255, 255, 255, 255}; }
    p.Geometry(t, v, 4, idx, 6);
    p.SetTextureBlendMode(t, BlendMode::None);
    const auto half = Checker(8, 100);
    CHECK(p.UpdateTexture(t, nullptr, half.data(), 32));
    dst = {240, 196, 36, 36}; p.Copy(t, nullptr, &dst);
    // a render target: drawn into, then drawn from
    TextureDesc rt; rt.width = 32; rt.height = 24; rt.target = true;
    ui2d::Tex target = p.CreateTexture(rt, nullptr);
    CHECK(target != nullptr);
    CHECK(p.SetRenderTarget(target));
    CHECK(p.GetRenderTarget() == target);
    int ow = 0, oh = 0; p.OutputSize(&ow, &oh);
    CHECK(ow == 32 && oh == 24);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(0, 0, 0, 0); p.Clear();
    p.SetDrawColor(255, 200, 0, 255);
    r = {0, 0, 16, 8}; p.FillRect(&r);
    p.SetDrawColor(0, 200, 255, 255);
    r = {16, 12, 16, 12}; p.FillRect(&r);
    CHECK(p.SetRenderTarget(nullptr));
    p.OutputSize(&ow, &oh);
    CHECK(ow == W && oh == H);
    dst = {280, 196, 32, 24}; p.Copy(target, nullptr, &dst);
    p.DestroyTexture(t); p.DestroyTexture(tl); p.DestroyTexture(target);
}

using paintertest::Compare;
using paintertest::Diff;
using paintertest::WritePpm;
const std::uint8_t* At(const std::vector<std::uint8_t>& px, int w, int x, int y) { return &px[((size_t)y * w + x) * 4]; }
} // namespace

// editor/main.cpp cannot be linked into a test, so its particle path is guarded in the source: on OpenGL the renderer draws the
// particles inside the 3D frame (checked on a real context below), and the view's CPU billboard loop and the particles' part of the
// software depth pass are skipped, so nothing is drawn twice. Camera stacks keep the CPU billboards.
void CheckEditorParticlePath() {
    RUN_SUITE("editor: GPU particles on the OpenGL scene view, CPU billboards only where still needed");
    std::string root = __FILE__;
    root = root.substr(0, root.find_last_of("/\\"));
    root = root.substr(0, root.find_last_of("/\\"));
    // The Scene view's drawing moved from main.cpp to SceneViews.cpp (#1680): the frame is set up in one, the billboards drawn in the other.
    std::string src;
    for (const char* name : {"/editor/main.cpp", "/editor/SceneViews.cpp"}) {
        const std::size_t before = src.size();
        if (FILE* f = std::fopen((root + name).c_str(), "rb")) {
            char buf[65536]; std::size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) src.append(buf, n);
            std::fclose(f);
        }
        CHECK(src.size() > before);
    }
    auto has = [&](const char* t) { return src.find(t) != std::string::npos; };
    CHECK(has("g_glRenderer->SetDrawParticles(true)"));                          // Render3DTexture: the GL renderer draws them
    CHECK(has("g_glRenderer->SetDrawParticles(false)"));                         // Render3DPassPixels: a stack is composited on the CPU
    CHECK(has("const bool gpuParticles = !stackTex && g_view3DGpuParticles;"));
    CHECK(has("SceneHasOverlayNeedingDepth(ed.scene(), gpuParticles)"));         // the depth pass only for lines and trails then
    CHECK(!has("SceneHasOverlayNeedingDepth(ed.scene())"));
    const std::size_t loop = src.find("// Particles: camera-facing billboards projected with the 3D camera.");
    const std::size_t gate = src.find("if (!gpuParticles) {", loop == std::string::npos ? 0 : loop);
    CHECK(loop != std::string::npos && gate != std::string::npos && gate - loop < 800);   // the billboard loop is skipped on the GPU path
}

int main() {
    CheckEditorParticlePath();
    RUN_SUITE("OpenGL painter on an own-backend window");
    if (!IsCompiledIn(BackendKind::Own)) { std::cout << "SKIP: own backend not compiled in\n"; return 77; }
    if (!std::getenv("DISPLAY")) { std::cout << "SKIP: no $DISPLAY (run through tests/run_under_xvfb.sh)\n"; return 77; }
    Backend* b = Get(BackendKind::Own);
    if (!b || !b->Init(InitFlags{true, false, false})) { std::cout << "SKIP: cannot open the display\n"; return 77; }

    WindowDesc d;
    d.title = "gl painter test"; d.x = 20; d.y = 20; d.width = W; d.height = H; d.opengl = true;
    std::unique_ptr<Window> win = b->MakeWindow(d);
    if (!win) { std::cout << "SKIP: no GL window: " << b->LastError() << "\n"; return 77; }
    Pump(*b, 200);

    // refusals: a window without a GL pixel format is still accepted on Windows (any window can take one), but never an sdl2 window
    PainterDesc pd; pd.vsync = false;
    std::string err;
    std::unique_ptr<Painter> p = CreateGLPainter(*win, *b, pd, &err);
    CHECK(p != nullptr);
    if (!p) { std::cerr << "  CreateGLPainter: " << err << "\n"; win.reset(); b->Shutdown(); TEST_MAIN_RESULT(); }
    CHECK(p->Kind() == PainterKind::OpenGL);
    CHECK(std::string(p->Name()) == "opengl");
    CHECK(p->DriverName() == "opengl");
    int ow = 0, oh = 0; p->OutputSize(&ow, &oh);
    CHECK(ow == W && oh == H);
    std::uint8_t dr = 0, dg = 0, db = 0, da = 0;
    p->SetDrawColor(1, 2, 3, 4);
    CHECK(p->GetDrawColor(&dr, &dg, &db, &da) && dr == 1 && dg == 2 && db == 3 && da == 4);
    paintertest::CheckTextureRules(*p);   // textures: size, a non-target cannot be a target, bad sizes refused, bad updates refused

    // the same frame on both painters
    std::unique_ptr<Painter> ref = OkayUI::soft::CreateBitmapPainter(W, H);
    CHECK(ref != nullptr);
    Scene(*p);
    Scene(*ref);
    std::vector<std::uint8_t> g, s; int gw = 0, gh = 0, sw = 0, sh = 0;
    CHECK(p->ReadPixels(g, gw, gh));
    CHECK(ref->ReadPixels(s, sw, sh));
    CHECK(gw == W && gh == H && sw == W && sh == H);
    if (gw == W && gh == H && sw == W && sh == H) {
        const Diff df = Compare(g, s, 8);
        std::cout << "  gl vs software: " << df.bad << " pixels differ by more than 8 (of " << W * H << "), mean " << df.mean << ", max " << df.maxd << "\n";
        CHECK(df.bad <= W * H / 200);   // 0.5 percent: edges of the rotated copy and linear sampling round differently
        CHECK(df.mean < 1.0);
        // exact spots: clear colour, opaque fill, blended fill, None fill keeps its colour, clip edge, scale-2 fill, nearest texel, render target
        auto is = [&](int x, int y, int r, int gg, int bb) { const std::uint8_t* q = At(g, W, x, y); return std::abs(q[0] - r) <= 1 && std::abs(q[1] - gg) <= 1 && std::abs(q[2] - bb) <= 1; };
        CHECK(is(315, 100, 20, 40, 60));
        CHECK(is(20, 20, 220, 30, 30));
        CHECK(is(80, 40, 125, 125, 30));     // 30*128 + 220*127 over 255 ...
        CHECK(is(175, 15, 200, 200, 40));
        CHECK(is(260, 60, 40, 90, 250) && !is(240, 60, 40, 90, 250));
        CHECK(is(10, 131, 0, 0, 255));       // the top-left texel of the nearest checker, scaled 8x
        CHECK(is(282, 198, 255, 200, 0) && is(310, 218, 0, 200, 255));
        for (int i = 0; i < 2; ++i) {
            const std::uint8_t* a = At(g, W, 305, 228 + i);
            const std::uint8_t* c = At(s, W, 305, 228 + i);
            CHECK(a[0] == c[0] && a[1] == c[1] && a[2] == c[2]);
        }
        if (const char* dir = std::getenv("OKAY_GL_PAINTER_SHOTS")) {
            WritePpm(std::string(dir) + "/gl.ppm", g, W, H);
            WritePpm(std::string(dir) + "/soft.ppm", s, W, H);
        }
    }
    p->Present();

    // two painters on two windows: each draws into its own window, whichever was used last
    {
        WindowDesc d2 = d; d2.title = "second"; d2.x = 400; d2.width = 160; d2.height = 120;
        std::unique_ptr<Window> win2 = b->MakeWindow(d2);
        CHECK(win2 != nullptr);
        std::unique_ptr<Painter> p2 = win2 ? CreateGLPainter(*win2, *b, pd, &err) : nullptr;
        CHECK(p2 != nullptr);
        if (p2) {
            Pump(*b, 100);
            p->SetBlendMode(BlendMode::None); p2->SetBlendMode(BlendMode::None);
            p->SetDrawColor(200, 0, 0, 255); p->Clear();
            p2->SetDrawColor(0, 0, 200, 255); p2->Clear();
            ui2d::Rect r{10, 10, 20, 20};
            p->SetDrawColor(0, 200, 0, 255); p->FillRect(&r);
            std::vector<std::uint8_t> a, c; int aw = 0, ah = 0, cw = 0, ch = 0;
            CHECK(p2->ReadPixels(c, cw, ch) && cw == 160 && ch == 120);
            CHECK(p->ReadPixels(a, aw, ah) && aw == W && ah == H);
            if (aw == W && cw == 160) {
                CHECK(At(a, W, 5, 5)[0] == 200 && At(a, W, 5, 5)[2] == 0);
                CHECK(At(a, W, 15, 15)[1] == 200);
                CHECK(At(c, 160, 5, 5)[2] == 200 && At(c, 160, 5, 5)[0] == 0);
                CHECK(At(c, 160, 15, 15)[2] == 200);   // the fill went to the first window only
            }
            p2->Present(); p->Present();
            p2.reset();
        }
        win2.reset();
    }

    // another GL user (the editor's 3D view, the player's GL path) makes its own context current between two frames of the
    // painter, not through a painter: the painter must notice and make its own context current again before it draws.
    // CurrentGL / RestoreGL of the own backend tell whose context is current and put it back.
    {
        WindowDesc d3 = d; d3.title = "other GL user"; d3.x = 600; d3.width = 64; d3.height = 48;
        std::unique_ptr<Window> win3 = b->MakeWindow(d3);
        CHECK(win3 != nullptr);
        if (win3) {
            Pump(*b, 100);
            p->SetDrawColor(1, 1, 1, 255); p->Clear();          // the painter's context is current now
            const GLCurrent mine = b->CurrentGL();
            CHECK(mine.context != nullptr);
            GLAttributes ga; ga.major = 3; ga.minor = 0; ga.compatibility = true; ga.depthBits = 0;
            CHECK(win3->CreateGLContext(ga));
            CHECK(win3->MakeCurrent());
            const GLCurrent other = b->CurrentGL();
            CHECK(other.context != nullptr && other.context != mine.context);
            p->SetBlendMode(BlendMode::None);
            p->SetDrawColor(0, 0, 250, 255); p->Clear();
            ui2d::Rect r{300, 200, 30, 30};
            p->SetDrawColor(250, 0, 0, 255); p->FillRect(&r);
            CHECK(b->CurrentGL().context == mine.context);       // the painter took its context back
            std::vector<std::uint8_t> a; int aw = 0, ah = 0;
            CHECK(p->ReadPixels(a, aw, ah) && aw == W && ah == H);
            if (aw == W && ah == H) {
                CHECK(At(a, W, 310, 210)[0] == 250 && At(a, W, 310, 210)[2] == 0);   // outside the 64x48 window: only the painter's window has it
                CHECK(At(a, W, 5, 5)[2] == 250 && At(a, W, 5, 5)[0] == 0);
            }
            CHECK(b->RestoreGL(other));                          // put the other user's context back, as it would expect
            CHECK(b->CurrentGL().context == other.context);
            CHECK(b->RestoreGL(GLCurrent()));                    // a null state releases
            CHECK(b->CurrentGL().context == nullptr);
            p->Present();
            win3->DestroyGLContext();
        }
        win3.reset();
    }

    // the output follows the window's size
    win->SetSize(400, 300);
    Pump(*b, 300);
    p->OutputSize(&ow, &oh);
    CHECK(ow == 400 && oh == 300);
    p->SetDrawColor(10, 20, 30, 255); p->Clear();
    ui2d::Rect r{390, 290, 10, 10};
    p->SetDrawColor(255, 255, 255, 255); p->FillRect(&r);
    std::vector<std::uint8_t> a; int aw = 0, ah = 0;
    CHECK(p->ReadPixels(a, aw, ah) && aw == 400 && ah == 300);
    if (aw == 400 && ah == 300) { CHECK(At(a, 400, 395, 295)[0] == 255); CHECK(At(a, 400, 380, 295)[0] == 10); }
    p->Present();

    // The 3D frame with no read-back (docs/rendering/rhi.md, "Presentation"): the renderer's context shares with the painter's,
    // RenderToGLTexture draws into the painter's texture, the painter draws that texture. The window must show exactly what the
    // old path shows (RenderToPixels, read back, UpdateTexture into a texture, the same Copy), and the direct frames read nothing back.
    win->SetSize(W, H);
    Pump(*b, 300);
    {
        WindowDesc hd = d; hd.title = "okay-gl"; hd.width = 16; hd.height = 16; hd.hidden = true; hd.resizable = false;
        std::unique_ptr<Window> hw = b->MakeWindow(hd);
        CHECK(hw != nullptr);
        GLAttributes none; none.shareWith = hw.get();   // a window with no context yet has nothing to share: refused, not made unshared
        CHECK(hw && !hw->CreateGLContext(none));
        GLAttributes ga;   // 3.2 compatibility, as the hosts ask for the renderer
        ga.shareWith = p->GLShareWindow();
        CHECK(ga.shareWith == win.get());
        {   // a painter without OpenGL offers nothing to share: the hosts keep the read-back path for it
            std::unique_ptr<Painter> soft = OkayUI::soft::CreateBitmapPainter(8, 8);
            CHECK(soft && soft->GLShareWindow() == nullptr && soft->GLFence() == nullptr && soft->GLTextureName(nullptr) == 0);
        }
        const bool shared = hw && ga.shareWith && hw->CreateGLContext(ga);
        CHECK(shared);
        const bool loaded = shared && okay::GLRenderer::LoadGL([](const char* n) -> void* { return Get(BackendKind::Own)->GLProcAddress(n); });
        CHECK(loaded);
        if (loaded) {
            auto gr = std::make_unique<okay::GLRenderer>();
            okay::Scene sc("present");
            okay::GameObject* cube = sc.CreateGameObject("Cube");
            cube->AddComponent<okay::MeshRenderer>()->mesh = okay::Mesh::Cube(1.5f);
            cube->transform->localPosition = okay::Vec3{1.2f, 0.9f, 0.0f};   // off centre, up and right: a flipped or mirrored frame differs
            cube->transform->localRotation = okay::Quat::Euler(20.0f, 30.0f, 0.0f);
            sc.CreateGameObject("Sun")->AddComponent<okay::Light>();
            const int RW = 200, RH = 150;
            const okay::Vec3 eye{0, 0, 6};
            const okay::Mat4 vp = okay::Mat4::Perspective(60.0f, (float)RW / RH, 0.1f, 100.0f) * okay::Mat4::LookAt(eye, okay::Vec3{0, 0, 0}, okay::Vec3{0, 1, 0});
            sc.Start(); sc.Update(0.0f);
            okay::ApplySceneLight(sc);
            TextureDesc vt; vt.width = RW; vt.height = RH; vt.streaming = true;
            const ui2d::Rect dst{30, 40, RW, RH};
            auto showOn = [&](ui2d::Tex t, std::vector<std::uint8_t>& out) {   // the host's layering: a background, the frame over it
                p->SetClipRect(nullptr); p->SetBlendMode(BlendMode::None);
                p->SetDrawColor(40, 60, 90, 255); p->Clear();
                p->Copy(t, nullptr, &dst);
                int ow2 = 0, oh2 = 0;
                CHECK(p->ReadPixels(out, ow2, oh2) && ow2 == W && oh2 == H);
            };
            // the old path: render, read back, upload, draw
            ui2d::Tex oldTex = p->CreateTexture(vt, nullptr);
            CHECK(hw->MakeCurrent());
            const std::uint32_t* px = gr->RenderToPixels(sc, vp, eye, RW, RH, 4, 0.0f, 0.0f, 0.0f, 0.0f);
            CHECK(px != nullptr);
            CHECK(gr->PixelReadbacks() == 1);
            std::vector<std::uint8_t> oldShot, newShot;
            if (px) { CHECK(p->UpdateTexture(oldTex, nullptr, px, RW * 4)); showOn(oldTex, oldShot); }
            // the new path, three frames: no read-back in any of them
            ui2d::Tex newTex = p->CreateTexture(vt, nullptr);
            CHECK(p->GLTextureName(newTex) != 0 && p->GLTextureName(newTex) != p->GLTextureName(oldTex));
            CHECK(p->GLTextureName(nullptr) == 0);
            bool drew = true;
            for (int f = 0; f < 3; ++f) {
                void* painterDone = p->GLFence();
                CHECK(hw->MakeCurrent());
                void* frameDone = nullptr;
                drew = gr->RenderToGLTexture(sc, vp, eye, RW, RH, 4, 0.0f, 0.0f, 0.0f, 0.0f, p->GLTextureName(newTex), painterDone, &frameDone) && drew;
                p->GLTextureWritten(newTex, frameDone);
                showOn(newTex, newShot);
                p->Present();
            }
            CHECK(drew);
            std::cout << "  shared-texture frames: " << gr->SharedTextureFrames() << ", read-backs: " << gr->PixelReadbacks() << "\n";
            CHECK(gr->SharedTextureFrames() == 3);
            CHECK(gr->PixelReadbacks() == 1);   // still only the old path's one
            CHECK(oldShot.size() == newShot.size() && !oldShot.empty());
            if (oldShot.size() == newShot.size() && !oldShot.empty()) {
                const Diff df = Compare(oldShot, newShot, 0);
                int alphaOff = 0;
                for (int i = 0; i < W * H; ++i) alphaOff += oldShot[(size_t)i * 4 + 3] != newShot[(size_t)i * 4 + 3];
                int cubePx = 0;   // the frame really has the cube in it (not two empty pictures that agree)
                for (int y = dst.y; y < dst.y + RH; ++y)
                    for (int x = dst.x; x < dst.x + RW; ++x) { const std::uint8_t* q = At(newShot, W, x, y); cubePx += !(q[0] == 40 && q[1] == 60 && q[2] == 90); }
                int upper = 0;    // and it is the right way up: the cube sits in the upper half of the view
                for (int y = dst.y; y < dst.y + RH / 2; ++y)
                    for (int x = dst.x; x < dst.x + RW; ++x) { const std::uint8_t* q = At(newShot, W, x, y); upper += !(q[0] == 40 && q[1] == 60 && q[2] == 90); }
                std::cout << "  direct vs read-back: " << df.bad << " pixels differ (max " << df.maxd << "), alpha differs at " << alphaOff
                          << "; cube covers " << cubePx << " pixels, " << upper << " in the upper half\n";
                CHECK(df.bad == 0);
                CHECK(alphaOff == 0);
                CHECK(cubePx > 1500);
                CHECK(upper > cubePx * 2 / 3);
            }
            // Frame time, both ways (Mesa's software GL here: CPU numbers, not a real GPU's).
            {
                const int RW2 = 1280, RH2 = 720, N = 20;
                const okay::Mat4 vp2 = okay::Mat4::Perspective(60.0f, (float)RW2 / RH2, 0.1f, 100.0f) * okay::Mat4::LookAt(eye, okay::Vec3{0, 0, 0}, okay::Vec3{0, 1, 0});
                TextureDesc bt; bt.width = RW2; bt.height = RH2; bt.streaming = true;
                ui2d::Tex a = p->CreateTexture(bt, nullptr), c = p->CreateTexture(bt, nullptr);
                const ui2d::Rect full{0, 0, W, H};
                auto ms = [](std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
                double readMs = 0, directMs = 0;
                for (int pass = 0; pass < 2; ++pass) {   // pass 0 warms up both paths
                    auto t0 = std::chrono::steady_clock::now();
                    for (int f = 0; f < N; ++f) {
                        hw->MakeCurrent();
                        const std::uint32_t* q = gr->RenderToPixels(sc, vp2, eye, RW2, RH2, 4, 0, 0, 0, 0);
                        if (q) p->UpdateTexture(a, nullptr, q, RW2 * 4);
                        p->Copy(a, nullptr, &full); p->Present();
                    }
                    p->ReadPixels(newShot, gw, gh);   // drain the queue before the clock stops
                    if (pass) readMs = ms(t0) / N;
                    t0 = std::chrono::steady_clock::now();
                    for (int f = 0; f < N; ++f) {
                        void* pd2 = p->GLFence();
                        hw->MakeCurrent();
                        void* fd = nullptr;
                        gr->RenderToGLTexture(sc, vp2, eye, RW2, RH2, 4, 0, 0, 0, 0, p->GLTextureName(c), pd2, &fd);
                        p->GLTextureWritten(c, fd);
                        p->Copy(c, nullptr, &full); p->Present();
                    }
                    p->ReadPixels(newShot, gw, gh);
                    if (pass) directMs = ms(t0) / N;
                }
                std::printf("  1280x720 frame, MSAA 4, llvmpipe: read-back path %.2f ms, direct path %.2f ms\n", readMs, directMs);
                p->DestroyTexture(a); p->DestroyTexture(c);
            }
            // The editor's Scene and Game views on OpenGL (editor/main.cpp, Render3DTexture): the renderer draws the particles inside
            // the frame it writes into the view's painter texture (SetDrawParticles), depth tested against the frame's own depth.
            {
                okay::Scene ps("particles");
                okay::GameObject* box = ps.CreateGameObject("Box");
                auto* bmr = box->AddComponent<okay::MeshRenderer>();
                bmr->mesh = okay::Mesh::Cube(1.4f);
                bmr->color = okay::Color::FromBytes(150, 150, 150);
                ps.CreateGameObject("Sun")->AddComponent<okay::Light>();
                auto addPuffs = [&](const char* name, okay::Vec3 at, okay::Color c) {
                    okay::GameObject* go = ps.CreateGameObject(name);
                    go->transform->localPosition = at;
                    auto* sys = go->AddComponent<okay::ParticleSystem>();
                    sys->emissionRate = 0.0f; sys->burstCount = 5; sys->startLifetime = 100.0f;
                    sys->startVelocity = okay::Vec3{0, 0, 0}; sys->velocityRandom = 0.0f; sys->gravityModifier = 0.0f; sys->windInfluence = 0.0f;
                    sys->fadeOverLife = false; sys->startSize = 0.5f; sys->startColor = c;
                };
                const okay::Vec3 front{-0.3f, 0.3f, 1.6f}, behind{0.45f, -0.4f, -1.6f};
                addPuffs("Front", front, okay::Color(1.0f, 0.1f, 0.1f, 1.0f));     // between the camera and the box
                addPuffs("Behind", behind, okay::Color(0.1f, 0.2f, 1.0f, 1.0f));   // hidden by the box
                ps.Start(); ps.Update(0.01f);
                okay::ApplySceneLight(ps);
                ui2d::Tex view = p->CreateTexture(vt, nullptr);
                auto viewFrame = [&](bool particles, std::vector<std::uint8_t>& out) {
                    gr->SetDrawParticles(particles);
                    void* painterDone = p->GLFence();
                    CHECK(hw->MakeCurrent());
                    void* frameDone = nullptr;
                    CHECK(gr->RenderToGLTexture(ps, vp, eye, RW, RH, 4, 0.0f, 0.0f, 0.0f, 0.0f, p->GLTextureName(view), painterDone, &frameDone));
                    p->GLTextureWritten(view, frameDone);
                    showOn(view, out);
                };
                auto at = [&](const std::vector<std::uint8_t>& img, okay::Vec3 w, int k) {   // the window pixel a world point lands on
                    const okay::Vec4 c = vp * okay::Vec4{w, 1.0f};
                    const int x = dst.x + (int)((c.x / c.w * 0.5f + 0.5f) * RW), y = dst.y + (int)((0.5f - c.y / c.w * 0.5f) * RH);
                    return (int)At(img, W, x, y)[k];
                };
                const auto readbacksBefore = gr->PixelReadbacks();
                std::vector<std::uint8_t> base, with;
                viewFrame(false, base);
                CHECK(gr->LastParticleCount() == 0);
                viewFrame(true, with);
                std::cout << "  editor view on OpenGL: " << gr->LastParticleCount() << " particles in " << gr->LastParticleDraws() << " draws; front puff red "
                          << at(base, front, 0) << " -> " << at(with, front, 0) << "\n";
                CHECK(gr->LastParticleCount() == 10 && gr->LastParticleDraws() == 2);   // drawn once, by the GPU, one draw per system
                CHECK(at(with, front, 0) > at(base, front, 0) + 60);                   // the front puff covers the box
                for (int k = 0; k < 3; ++k) CHECK(at(with, behind, k) == at(base, behind, k));   // the box's real depth hides the other
                CHECK(gr->PixelReadbacks() == readbacksBefore);                         // and nothing was read back for it
                gr->SetDrawParticles(false);
                p->DestroyTexture(view);
            }
            // Resize after a frame that did not end in a swap (here: the read-back above). Mesa's software GL on X11 takes a window's new
            // size only at a buffer swap, so the painter's first frame after the resize was drawn, and read back, at the old size (the
            // rest of the window empty: zeros). The painter's Clear now checks the corner and swaps once when the size is stale.
            // Growing, then shrinking (a stale larger buffer would put the picture off by the height difference).
            auto resizedFrame = [&](int nw, int nh) {
                win->SetSize(nw, nh);
                Pump(*b, 300);
                p->SetClipRect(nullptr); p->SetBlendMode(BlendMode::None);
                p->SetDrawColor(10, 20, 30, 255); p->Clear();
                ui2d::Rect rr{nw - 10, nh - 10, 10, 10};
                p->SetDrawColor(255, 255, 255, 255); p->FillRect(&rr);
                std::vector<std::uint8_t> a; int aw = 0, ah = 0;
                CHECK(p->ReadPixels(a, aw, ah) && aw == nw && ah == nh);
                if (aw == nw && ah == nh) {
                    int cleared = 0;
                    for (int i = 0; i < nw * nh; ++i) cleared += a[(size_t)i * 4] == 10 && a[(size_t)i * 4 + 1] == 20 && a[(size_t)i * 4 + 2] == 30;
                    std::cout << "  resized to " << nw << "x" << nh << " after a frame with no swap: corner " << (int)At(a, nw, nw - 5, nh - 5)[0]
                              << ", top-left " << (int)At(a, nw, 2, 2)[0] << ", cleared " << cleared << " of " << nw * nh - 100 << "\n";
                    CHECK(At(a, nw, nw - 5, nh - 5)[0] == 255 && At(a, nw, nw - 5, nh - 5)[2] == 255);
                    CHECK(At(a, nw, 2, 2)[0] == 10 && At(a, nw, 2, 2)[2] == 30);
                    CHECK(cleared == nw * nh - 100);
                }
            };
            resizedFrame(360, 270);   // the frame before ended in ReadPixels, not Present
            resizedFrame(300, 200);   // and again (the frame above was not presented either)
            p->Present();
            hw->MakeCurrent();
            gr->Destroy();
            gr.reset();
            p->DestroyTexture(oldTex); p->DestroyTexture(newTex);
        }
        if (hw) hw->DestroyGLContext();
        hw.reset();
    }

    p.reset();   // destroys the context before the window
    win.reset();
    b->Shutdown();
    TEST_MAIN_RESULT();
}
