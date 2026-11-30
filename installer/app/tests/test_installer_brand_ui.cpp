// OkayInstaller stage 4 drawn headless (OkayUI's software renderer, okayui/tests/OkayUITestKit.hpp): the real installer
// window's Welcome page with a game's branding (its header colour, accent, logo and background), the plain OkaySpace look
// kept without one, and the editor's File > Game Installer... window (editor/InstallerBuilderPanel.cpp) with its live preview,
// then its Build installer button. The software renderer draws no textures, so this test draws them itself: it renders the
// frame command by command and, for a command with one of its own textures, fills the textured quad from the decoded picture
// (nearest pixel, the quad's corner texture coordinates, the command's clip, source-over with the vertex colour). Everything
// else is OkayUI's own rendering. OKAY_INSTALLER_SHOTS=<folder> saves the pictures. Written for this repository.
#include <cstdlib>
#include <map>

#include "InstallerBuilderPanel.hpp"
#include "InstallerUI.hpp"
#include "OkayUIAppKit.hpp"
#include "OkayUITestKit.hpp"
#include "TestSupport.hpp"
#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okayinstall/app/GameInstaller.hpp"

using namespace okayinstall;
using namespace okayinstall::app;
using namespace okayinstall::test;
using okayuitest::Sim;

namespace {

std::string g_shots;

// Our "painter": textures are kept as RGBA in memory, named by fake pointers.
struct Tex { int w = 0, h = 0; std::vector<std::uint8_t> rgba; };
std::map<const void*, Tex> g_tex;
std::uintptr_t g_nextTex = 0x7000;
OkayUI::Tex MakeTex(int w, int h, const std::uint8_t* rgba) {
    const void* id = reinterpret_cast<const void*>(g_nextTex += 0x10);
    Tex& t = g_tex[id];
    t.w = w;
    t.h = h;
    t.rgba.assign(rgba, rgba + std::size_t(w) * std::size_t(h) * 4);
    return const_cast<void*>(id);
}

// Render the current frame's draw data, textures included (see the top of the file).
const OkayUI::soft::Bitmap& DrawAll(Sim& sim) {
    sim.bmp = OkayUI::soft::Bitmap((int)sim.W, (int)sim.H);
    sim.bmp.Clear(10, 10, 10);
    const OkayUI::DrawData& dd = OkayUI::GetDrawData();
    for (int c = 0; c < dd.cmdCount; ++c) {
        const OkayUI::DrawCmd& cmd = dd.cmds[c];
        auto it = g_tex.find(cmd.texture);
        if (it == g_tex.end()) {
            OkayUI::DrawData one = dd;
            one.cmds = &cmd;
            one.cmdCount = 1;
            OkayUI::soft::Render(one, sim.bmp);
            continue;
        }
        const Tex& t = it->second;
        const auto* v = static_cast<const unsigned char*>(dd.vertices);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, u0 = 0, v0 = 0, u1 = 1, v1 = 1;
        unsigned char tint[4] = {255, 255, 255, 255};
        for (int k = 0; k < cmd.idxCount; ++k) {
            const OkayUI::DrawVertex& q = *reinterpret_cast<const OkayUI::DrawVertex*>(v + std::size_t(dd.indices[cmd.idxOffset + k]) * std::size_t(dd.vertexStride));
            if (q.x <= x0 && q.y <= y0) { u0 = q.u; v0 = q.v; }
            if (q.x >= x1 && q.y >= y1) { u1 = q.u; v1 = q.v; }
            x0 = std::min(x0, q.x); y0 = std::min(y0, q.y); x1 = std::max(x1, q.x); y1 = std::max(y1, q.y);
            tint[0] = q.r; tint[1] = q.g; tint[2] = q.b; tint[3] = q.a;
        }
        int cx0 = 0, cy0 = 0, cx1 = sim.bmp.w, cy1 = sim.bmp.h;
        if (cmd.clipOn) { cx0 = cmd.clipX; cy0 = cmd.clipY; cx1 = cmd.clipX + cmd.clipW; cy1 = cmd.clipY + cmd.clipH; }
        for (int y = std::max(cy0, int(y0)); y < std::min(cy1, int(y1 + 0.5f)); ++y)
            for (int x = std::max(cx0, int(x0)); x < std::min(cx1, int(x1 + 0.5f)); ++x) {
                const float fx = (float(x) + 0.5f - x0) / std::max(1.0f, x1 - x0), fy = (float(y) + 0.5f - y0) / std::max(1.0f, y1 - y0);
                const int sx = std::clamp(int((u0 + (u1 - u0) * fx) * float(t.w)), 0, t.w - 1);
                const int sy = std::clamp(int((v0 + (v1 - v0) * fy) * float(t.h)), 0, t.h - 1);
                const std::uint8_t* s = &t.rgba[(std::size_t(sy) * std::size_t(t.w) + std::size_t(sx)) * 4];
                std::uint8_t* d = &sim.bmp.rgba[(std::size_t(y) * std::size_t(sim.bmp.w) + std::size_t(x)) * 4];
                const float a = float(s[3]) * float(tint[3]) / (255.0f * 255.0f);
                for (int ch = 0; ch < 3; ++ch) d[ch] = std::uint8_t(float(s[ch]) * float(tint[ch]) / 255.0f * a + float(d[ch]) * (1.0f - a) + 0.5f);
                d[3] = 255;
            }
    }
    return sim.bmp;
}

void Save(const OkayUI::soft::Bitmap& b, const char* name) {
    if (g_shots.empty()) return;
    const std::string p = g_shots + "/" + name + ".png";
    std::printf("%s %s\n", okayuitest::WritePng(p, b) ? "wrote" : "FAILED to write", p.c_str());
}

unsigned Rgb(std::uint32_t c) { return okayuitest::Rgba(int((c >> 16) & 0xff), int((c >> 8) & 0xff), int(c & 0xff)); }

// A picture with a pattern: a filled disc on a background, so a picture of it shows where it is.
std::string Picture(int w, int h, std::uint32_t back, std::uint32_t disc) {
    std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float dx = (float(x) - w * 0.5f) / (w * 0.5f), dy = (float(y) - h * 0.5f) / (h * 0.5f);
            const std::uint32_t c = dx * dx + dy * dy < 0.6f ? disc : back;
            std::uint8_t* p = &px[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4];
            p[0] = std::uint8_t(c >> 16); p[1] = std::uint8_t(c >> 8); p[2] = std::uint8_t(c); p[3] = 255;
        }
    const std::vector<std::uint8_t> png = okay::ImageWrite::EncodePNG(w, h, 4, px.data());
    return std::string(png.begin(), png.end());
}

bool EngineCheck(const std::vector<std::uint8_t>& png, std::string& err) {
    okay::DecodedImage img;
    return okay::DecodeImage(png.data(), png.size(), img, &err);
}

}  // namespace

int main() {
    if (const char* d = std::getenv("OKAY_INSTALLER_SHOTS")) g_shots = d;
    if (!g_shots.empty()) fs::create_directories(g_shots);
    okayuitest::Reset();
    OkayUI::UseLauncherLook(true);
    const fs::path base = fs::temp_directory_path() / ("okayinstall-brand-ui-" + RandomTag());
    const fs::path project = base / "Project";
    fs::create_directories(project / "ProjectSettings");
    Put(project / "Builds/StarMiner/StarMiner.exe", std::string(40000, 'P'));
    Put(project / "Builds/StarMiner/StarMiner_Data/level.okayscene", std::string(9000, 'l'));
    Put(project / "Builds/StarMiner/Movies/intro.mp4", std::string(90000, 'm'));
    Put(project / "Art/logo.png", Picture(96, 96, 0xffffff, 0xe0662a));
    Put(project / "Art/back.png", Picture(640, 400, 0x1c3a5c, 0x3b6e9e));
    const fs::path program = base / "bin" / "okay-installer";
    Put(program, std::string(4096, 'p'));

    GameInstallerSettings gs;
    gs.productName = "Star Miner";
    gs.publisher = "Okay Games";
    gs.version = "1.2.0";
    gs.description = "Dig deep, build a base and fly home before the air runs out.";
    gs.website = "https://example.com/starminer";
    gs.accent = "#e0662a";
    gs.header = "#101820";
    gs.logo = "Art/logo.png";
    gs.background = "Art/back.png";
    gs.licenceText = "Star Miner licence (test text).";
    InstallerGroup movies;
    movies.name = "Movies";
    movies.description = "The intro movie (90 KB).";
    movies.patterns = {"Movies/"};
    gs.groups = {movies};
    GameBuildInput in;
    in.settings = gs;
    in.projectDir = project;
    in.exportDir = project / "Builds/StarMiner";
    in.installerProgram = program;
    in.outDir = base / "out";
    in.checkImage = EngineCheck;
    GameBuildResult built;
    CHECK_MSG(BuildGameInstaller(in, built), built.error);

    const float W = 820, H = 600;
    // 1. The real window, branded: Welcome and Options.
    {
        ProgramState st;
        std::string err;
        CHECK(ParseArgs({}, st.options, err));
        st.platform.reset(new FakePlatform(base / "machine"));
        st.env.platform = st.platform.get();
        st.env.logFolder = base / "logs";
        FindSourceInput fi;
        fi.selfExe = built.setupExe;
        CHECK_MSG(FindSource(fi, st.source, err), err);
        InstallerWindow win(st);
        win.SetRunJobs(false);
        win.SetTextureMaker(MakeTex);
        CHECK(win.WindowTitle().rfind("Star Miner Setup - ", 0) == 0);
        Sim sim(W, H);
        sim.Frames(3, [&] { win.Frame(0, 0, W, H); });
        const auto& b = DrawAll(sim);
        const BrandRects& r = win.LastBrandRects();
        CHECK(r.logo && r.background && win.Look().branded && win.Look().logo.tex && win.Look().background.tex);
        CHECK_MSG(okayuitest::PixelAt(b, int(W) - 10, 10) == Rgb(0x101820), std::to_string(okayuitest::PixelAt(b, int(W) - 10, 10)));
        CHECK(okayuitest::PixelAt(b, int(W) - 10, 68) == Rgb(0xe0662a));                                   // the accent line
        CHECK(okayuitest::PixelAt(b, int(r.lx + r.lw / 2), int(r.ly + r.lh / 2)) == Rgb(0xe0662a));        // the logo's disc
        CHECK(okayuitest::PixelAt(b, int(r.lx + 1), int(r.ly + 1)) == Rgb(0xffffff));                      // its corner
        const int textOnHeader = okayuitest::CountNot(b, int(r.lx + r.lw + 10), 12, 600, 60, Rgb(0x101820));
        CHECK(textOnHeader > 200);   // the title and the product line in white on the header
        Save(b, "1-welcome-branded");
        win.model().Go(Page::Options);
        sim.Frames(3, [&] { win.Frame(0, 0, W, H); });
        CHECK(!win.LastBrandRects().background && win.LastBrandRects().logo);   // the background is the Welcome page's only
        Save(DrawAll(sim), "2-options-branded");
        win.model().Go(Page::Licence);
        sim.Frames(3, [&] { win.Frame(0, 0, W, H); });
        Save(DrawAll(sim), "3-licence-branded");
    }
    // 2. The plain look stays without a branding: the header is the design's panel colour, no pictures.
    {
        okayuitest::Reset();
        OkayUI::UseLauncherLook(true);
        ProgramState st;
        std::string err;
        CHECK(ParseArgs({}, st.options, err));
        st.platform.reset(new FakePlatform(base / "machine2"));
        st.env.platform = st.platform.get();
        st.options.payload = PathText(base / "plain");
        Manifest m;
        m.product = "okayspace";
        m.displayName = "OkaySpace";
        m.version = "2.905.0";
        m.components = {{"launcher", "Launcher", "", true, true}};
        Put(base / "plain/OkaySpace.exe", "x");
        m.files.push_back({"OkaySpace.exe", 1, ShaOf("x"), "launcher", ""});
        Put(base / "plain/install-manifest.json", WriteManifest(m));
        FindSourceInput fi;
        fi.options = st.options;
        CHECK_MSG(FindSource(fi, st.source, err), err);
        InstallerWindow win(st);
        win.SetRunJobs(false);
        win.SetTextureMaker(MakeTex);
        Sim sim(W, H);
        sim.Frames(3, [&] { win.Frame(0, 0, W, H); });
        const auto& b = DrawAll(sim);
        CHECK(!win.Look().branded && !win.LastBrandRects().logo && !win.LastBrandRects().background && win.WindowTitle().rfind("OkayInstaller - ", 0) == 0);
        CHECK(okayuitest::PixelAt(b, int(W) - 10, 10) == okayuitest::Rgba(int(okayuiapp::kPanel & 0xff), int((okayuiapp::kPanel >> 8) & 0xff), int((okayuiapp::kPanel >> 16) & 0xff)));
        Save(b, "4-welcome-plain");
    }
    // 3. The editor's Game Installer window: the settings, the live preview, then Build installer.
    {
        okayuitest::Reset();
        OkayUI::UseLauncherLook(true);
        const float PW = 1180, PH = 760;
        oked::instbuild::PanelFacts f;
        f.projectDir = PathText(project);
        f.gameName = "Star Miner";
        f.version = "1.2.0";
        f.company = "Okay Games";
        f.outputDir = "Builds/StarMiner";
        f.editorDir = PathText(base / "bin");
        oked::instbuild::SetTextureMaker(MakeTex);
        Sim sim(PW, PH);
        auto frame = [&] {
            if (okayuiapp::BeginFilled("##panel", 0, 0, PW, PH, okayuiapp::kBack)) oked::instbuild::DrawContents(f, PW - 16, PH - 16);
            OkayUI::End();
        };
        sim.Frames(3, frame);
        oked::instbuild::Model& m = oked::instbuild::PanelModel();
        CHECK(m.s.productName == "Star Miner" && m.s.publisher == "Okay Games" && m.Problems().empty());
        // The developer picks the colours and pictures (as the fields would), and the preview follows.
        m.s.description = gs.description;
        m.s.website = gs.website;
        m.s.accent = gs.accent;
        m.s.header = gs.header;
        m.s.logo = gs.logo;
        m.s.background = gs.background;
        m.s.groups = gs.groups;
        m.Touch();
        sim.Frames(3, frame);
        const auto& b = DrawAll(sim);
        const BrandRects& r = oked::instbuild::LastPreviewRects();
        CHECK(r.logo && r.background);
        CHECK(okayuitest::PixelAt(b, int(r.lx + r.lw / 2), int(r.ly + r.lh / 2)) == Rgb(0xe0662a));
        CHECK(okayuitest::PixelAt(b, int(r.bx + r.bw * 0.9f), int(r.by) - 30) == Rgb(0x101820));   // the preview's header, right of its text
        CHECK(fs::exists(project / "ProjectSettings/installer.json"));                          // saved as it changed
        Save(b, "5-builder-panel");
        std::string err;
        CHECK_MSG(oked::instbuild::BuildNowForTests(f, err), err + " " + m.last().error);
        sim.Frames(3, frame);
        CHECK(fs::exists(project / "Builds/Installer/StarMiner-Setup.exe"));
        Save(DrawAll(sim), "6-builder-panel-built");
        // A JPEG chosen as the logo: refused in red, the button greyed out.
        Put(project / "Art/photo.png", std::string("\xff\xd8\xff\xe0", 4) + std::string(100, 'j'));
        m.s.logo = "Art/photo.png";
        m.Touch();
        sim.Frames(3, frame);
        CHECK(!m.Problems().empty() && m.Problems()[0].find("JPEG") != std::string::npos);
        Save(DrawAll(sim), "7-builder-panel-jpeg-refused");
    }
    std::error_code ec;
    fs::remove_all(base, ec);
    std::printf("installer_brand_ui: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
