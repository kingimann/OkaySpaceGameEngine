// OkaySpace Player: the game run itself (player/PlayerRun.hpp). main() (player/main.cpp), Android's okay_player_main and the
// mobile app's in-app player all start a game through here.
//
// With no game folder it loads the game beside the executable. The editor's "Build Game" writes that game's data and
// copies the player beside it, so a shipped game is just <Game>.exe + its data. A project folder runs too: its main scene.
#include "PlayerRun.hpp"
#include "ProjectCreate.hpp"           // okayproj::HasSettingsFile, MainScene: a project folder as the game
#include "okay/Debug/ConsoleModel.hpp" // the on-screen error list reads the engine log through it
#include <ctime>
#include <cstdint>
#include "OwnStack.hpp"            // the OKAY_OWN_STACK=1 dogfood switch and the one-line startup stack report
#include "okay/Platform/Platform.hpp"   // okay::platform: window, GL context, events, input, timers, audio, controllers

#include <Okay.hpp>
#include "PlatformClipboard.hpp"     // OS clipboard for games (through okay::platform)
#include "okay/Animation/AnimationLogic.hpp"
#include "okay/Components/SettingsScreen.hpp"
#include "okay/Components/CaptionOverlay.hpp"
#include "PlatformDisplays.hpp"        // monitor list and display modes through okay::platform
#include "okay/Input/PlatformKeys.hpp"   // F1-F12, nav keys, left / right modifiers (physical keys, via okay::platform)
#include "okay/Core/BuildPipeline.hpp"   // FindDataDir (<Name>_Data layout) and build.json
#include "okay/Core/AssetDatabase.hpp"   // scene files name assets by id; the index resolves them
#include "okay/Core/BuildConfigExtra.hpp"   // game speed, start volumes, language, logging, environment variables from Build Settings > Game
#include "okay/Core/Paths.hpp"
#include <filesystem>
#if defined(__linux__)
#include <unistd.h>
#endif
#include "okay/Input/PlatformGamepad.hpp"   // controller -> Input (sticks, triggers, rumble), via okay::platform
#include "okay/Input/InputRuntime.hpp"      // the game's own input asset at start-up
#include "okay/Input/PadCapture.hpp"        // OkayInput stage 3: --pad-capture / --pad-replay
#include "okay/Input/PadRemap.hpp"          // controller remapping profiles (input.okayremap)
#include "okay/Core/Random.hpp"
#include "okay/Scene/EnsureCamera.hpp"
#include "okay/Core/SystemCost.hpp"       // F3 second page: ms per system
#include "okay/Core/FrameOverlay.hpp"     // the F3 overlay text (shared with the editor)
#include "okay/Input/InputLogic.hpp"      // okay::inputlogic: which version of the input glue runs, logged at start-up
#include "okay/Core/HardwareStartup.hpp"  // okay::hw: what this PC is and the quality profile, logged at start-up
#include "okay/Render/RHI/RHI.hpp"        // rhi::Caps of the renderer that started (okay::hw)
#include "okay/Render/TextureAsset.hpp"   // textures::Pump once a frame
#include "okay/Core/GameLoop.hpp"        // the per-frame driver (clamp, smoothing, Time, update, quit)
#include "okay/Core/Jobs.hpp"            // the engine job system a run installs (RunPlayer: RunJobs)
#include "okay/Core/ConsoleHost.hpp"     // the ` console: typed line, --cvar, standard cvars (game.speed, r.vsync, debug.*)
#include "okay/Core/Cvar.hpp"
#include "okay/Core/LiveUpdates.hpp"   // the script hooks of Live Updates (LiveUpdate.* / live_update_*)
#include "okay/Core/LoopConsole.hpp"     // time.stats, time.scale ... on the run's GameLoop
#include "okay/Net/DedicatedServer.hpp"
#if !defined(_WIN32)
#include <termios.h>
#endif
#include <iostream>
#include <map>
#include "okay/Net/JoinLink.hpp"
#include "okay/Net/Matchmaker.hpp"
#include "okay/Net/SessionPresence.hpp"
#include "okay/Net/ServerBrowser.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Platform/Account/Account.hpp"
#include "okay/Render/SkyStars.hpp"      // deterministic skybox star field
#include "okay/Render/GLRenderer.hpp"    // optional GPU (OpenGL) 3D renderer
#include "okay/Render/OcclusionOverlay.hpp"
#include "okay/Render/D3D11Renderer.hpp" // optional GPU (Direct3D 11) 3D renderer (Windows)
#include "okay/Render/D3D12Renderer.hpp" // optional GPU (Direct3D 12) 3D renderer (Windows, opt-in)
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"   // OkayRenderer (bgfx): the 3D frame first when OKAY_RENDERER is set
#include "okay/Render/OkayRenderer/ShaderCache.hpp"    // SetRuntimeShaderCache: the game's precompiled programs
#include "Splash.hpp"                   // branded boot loading frame (no black screen at launch)
#include "okay/UI/UIRenderer.hpp"       // the in-game UI pass (engine)
#include "okay/UI/TooltipPlace.hpp"
#include "okay/Platform/Painter.hpp"    // ...drawn through the platform painter
#include "okay/UI/UIBatcher.hpp"        // ...batched into a few geometry calls
#include "okay/AntiCheat/AntiCheatChecks.hpp"          // opt-in anti-cheat: integrity manifest + runtime checks
#include "okay/AntiCheat/AntiCheatBackend.hpp"         // ...and the one report a run files about what they found
#include "okay/AntiCheat/AntiCheatHardware.hpp"        // (with the salted hardware hash)
#include "okay/AntiCheat/TicketJoin.hpp"                // session tickets: the join gate (okay_tickets.cfg)
#include "okay/AntiCheat/ClientDetectors.hpp"           // OkayAntiCheat: the client detectors, driven by the rule pack
#include "okay/AntiCheat/RulePack.hpp"                  // ...the signed, remotely updated rules database
#ifdef OKAY_HAVE_OKAYUI
#include "okay/UI/OkayUI.hpp"
#include "OkayUI_SoftPainter.hpp"   // the software painter of the own platform backend (own code, not ready)
#include "OwnPainter.hpp"           // OpenGL painter first when the 3D frame is OpenGL too (no read-back), else software
#include "OkayScriptUIBridge.hpp"
#include "OkayTestPanel.hpp"
#endif
#include "DevLog.hpp"             // development-build log file (used with or without OkayUI)
#include "okay/Core/BuildInfo.hpp"
#include "okay/Modules/ModuleRegistry.hpp"
#include "GameContent.hpp"         // optional downloaded game content (off unless a content URL is configured; docs/release/content_delivery.md)
#include "GameContentValidators.hpp"  // graph / script checks for downloaded scripts

#include "okay/Platform/Lifecycle.hpp"       // the app lifecycle events: pause, save on suspend, resume
#include "okay/Platform/Mobile.hpp"          // the lifecycle and screen events into DeviceStatus and the scripts
#include "okay/Platform/MobilePower.hpp"     // battery saving on a phone or tablet
#include "okay/Platform/MobileSettings.hpp"  // the mobile_* lines of game.okayconfig
#include "okay/Scene/SceneDeviceEvents.hpp"  // on_application_pause, on_low_memory, on_permission_result to the scripts

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "WebPlayer.hpp"   // platform/web: the IndexedDB save folder and the prefs write timing (the page side is okay_web.js)
// The page (platform/web/okay_web.js) calls this when it is hidden or closed: write the prefs now, then it stores the saves.
static std::function<void()> g_webFlush;
extern "C" EMSCRIPTEN_KEEPALIVE void okay_web_flush() { if (g_webFlush) g_webFlush(); }
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace okay;

// ---- the run's shared state: the debug views, the last frame's numbers, the error list ----------------------------
namespace okay::player {
namespace {
struct RunState {
    Overlay overlay = Overlay::Off;
    bool consoleOpen = false;
    bool consoleAllowed = false;
    bool errorListOpen = false;
    FrameStats last;
    okay::ConsoleModel errors{256};   // attached to the log while a run goes on
};
RunState& S() { static RunState s; return s; }
}  // namespace

void SetOverlay(Overlay page) { S().overlay = page; }
Overlay CurrentOverlay() { return S().overlay; }
Overlay CycleOverlay() {
    S().overlay = S().overlay == Overlay::Off ? Overlay::Frame : S().overlay == Overlay::Frame ? Overlay::Systems : Overlay::Off;
    return S().overlay;
}
void SetConsoleOpen(bool open) { S().consoleOpen = open && S().consoleAllowed; }
bool ConsoleOpen() { return S().consoleOpen; }
bool ToggleConsole() { SetConsoleOpen(!S().consoleOpen); return S().consoleOpen; }
void SetErrorListOpen(bool open) { S().errorListOpen = open; }
bool ErrorListOpen() { return S().errorListOpen; }
FrameStats LastStats() { return S().last; }

const char* KindName(ErrorItem::Kind kind) {
    switch (kind) {
        case ErrorItem::Kind::Script: return "Script";
        case ErrorItem::Kind::Load: return "Load";
        case ErrorItem::Kind::MissingAsset: return "Missing file";
        default: return "Other";
    }
}

ErrorItem::Kind ClassifyError(const std::string& message) {
    std::string m = message;
    for (char& c : m) c = (char)std::tolower((unsigned char)c);
    auto has = [&m](const char* w) { return m.find(w) != std::string::npos; };
    if (m.compare(0, 10, "okayscript") == 0 || m.compare(0, 8, "[script]") == 0 || has("script error")) return ErrorItem::Kind::Script;
    // A scene or file that did not load is a load error even when the reason is a missing file ("could not load 'x': cannot open x").
    if (has("could not load") || has("couldn't load") || has("failed to load") || has("can't load") || has("could not read")) return ErrorItem::Kind::Load;
    if (has("missing") || has("not found") || has("can't open") || has("cannot open") || has("can't read") || has("no such file"))
        return ErrorItem::Kind::MissingAsset;
    return ErrorItem::Kind::Other;
}

std::vector<ErrorItem> Errors(std::size_t max) {
    okay::ConsoleFilter f;
    f.levelMask = okay::ConsoleModel::LevelBit(okay::Log::Level::Error) | okay::ConsoleModel::LevelBit(okay::Log::Level::Warning);
    const std::vector<okay::ConsoleRow> rows = S().errors.Rows(f, true);
    std::vector<ErrorItem> out;
    const std::size_t from = rows.size() > max ? rows.size() - max : 0;
    for (std::size_t i = from; i < rows.size(); ++i) {
        const okay::ConsoleEntry& e = rows[i].entry;
        ErrorItem it;
        it.message = e.category.empty() ? e.message : "[" + e.category + "] " + e.message;
        it.kind = ClassifyError(it.message);
        it.warning = e.level == okay::Log::Level::Warning;
        it.file = e.source.path;
        it.line = e.source.line;
        it.column = e.source.column;
        it.repeat = rows[i].repeat;
        out.push_back(std::move(it));
    }
    return out;
}
void ClearErrors() { S().errors.Clear(); }

}  // namespace okay::player


static ui2d::Point W2S(const Vec3& p, const Vec3& camPos, float scale, int w, int h) {
    return ui2d::Point{(int)(w * 0.5f + (p.x - camPos.x) * scale),
                     (int)(h * 0.5f - (p.y - camPos.y) * scale)};
}

// UI drawing helpers. The implementations live in the engine (okay::ui2d in
// UIRenderer.hpp, shared with the in-game UI pass); these keep the player's own
// overlays (inventory, crafting, loading screen, effects) on the platform painter.
static void FillUIShape(okay::platform::Painter* ren, const ui2d::Rect& r, UIShape shape, float radius,
                        const Color& top, const Color& bottom, bool gradient, bool horizontal,
                        float op, int diag = 0, int cornerMask = UICornerAll) {
    ui2d::FillUIShape(*ren, r, shape, radius, top, bottom, gradient, horizontal, op, diag, cornerMask);
}

// A stable, distinct color for each non-zero tile id (no palette is stored).
static ui2d::RGBA TileColor(int id) {
    unsigned char c[3];
    Tilemap::TileColor(id, c);   // the one rule, shared with the touch editor's picture
    return ui2d::RGBA{c[0], c[1], c[2], 255};
}

// Draw a world-space axis-aligned quad (used for tiles and particles).
static void FillWorldQuad(okay::platform::Painter* r, const Vec3& center, float wWorld, float hWorld,
                          const Vec3& camPos, float scale, int w, int h, ui2d::RGBA col) {
    ui2d::Point c = W2S(center, camPos, scale, w, h);
    int hw = (int)(wWorld * 0.5f * scale), hh = (int)(hWorld * 0.5f * scale);
    ui2d::Rect rect{c.x - hw, c.y - hh, hw * 2 > 0 ? hw * 2 : 1, hh * 2 > 0 ? hh * 2 : 1};
    r->SetDrawColor(col.r, col.g, col.b, col.a);
    r->FillRect((const ui2d::Rect*)&rect);
}

static void MMFillCircle(okay::platform::Painter* r, int cx, int cy, int rad, ui2d::RGBA col) {
    ui2d::MMFillCircle(*r, cx, cy, rad, col);
}
static void MMThickLine(okay::platform::Painter* r, float x0, float y0, float x1, float y1, float width, ui2d::RGBA col) {
    ui2d::MMThickLine(*r, x0, y0, x1, y1, width, col);
}
// Width of `text` in screen pixels at font-pixel size `px` (the scene's UI font while
// one is set, else the 8x8 bitmap font).
static float UITextW(const std::string& text, float px) { return ui2d::UITextW(text, px); }
static void DrawText(okay::platform::Painter* r, const std::string& text, float ox, float oy,
                     float px, ui2d::RGBA col, float letterSp = 0.0f, float lineSp = 0.0f,
                     bool italic = false, bool gradient = false, ui2d::RGBA col2 = ui2d::RGBA{0, 0, 0, 0},
                     okay::TtfFont* ttf = nullptr) {
    ui2d::DrawUIText(*r, text, ox, oy, px, col, letterSp, lineSp, italic, gradient,
                   col2, ttf);
}
// Load (and cache) a sprite texture; nullptr if the image can't be read (callers fall
// back to a flat colored quad).
static ui2d::Tex GetTexture(okay::platform::Painter* r, const std::string& path) {
    return r->LoadTexture(path);
}

// Line and Trail Renderers seen through `vp`, in the view rect: SDL geometry with a
// colour per vertex, alpha-blended like the particles (the same on every backend).
static void DrawLineDraws(okay::platform::Painter* r, const Scene& scene, const Mat4& vp, const Vec3& eye, float vx, float vy,
                          float vw, float vh, const GameObject* ignore, int cullingMask, LineOcclusionFn occluded) {
    static std::vector<LineDraw> draws;
    static std::vector<ui2d::Vertex> verts;
    CollectLineDraws(scene, vp, eye, vx, vy, vw, vh, draws, ignore, cullingMask, occluded);
    if (draws.empty()) return;
    auto byte = [](float c) { return (std::uint8_t)(c <= 0.0f ? 0 : c >= 1.0f ? 255 : (int)(c * 255.0f + 0.5f)); };
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    for (const LineDraw& d : draws) {
        ui2d::Tex tex = d.texture.empty() ? nullptr : GetTexture(r, d.texture);
        if (tex) {   // the vertex colours tint it
            r->SetTextureBlendMode(tex, okay::platform::BlendMode::Blend);
            r->SetTextureColorMod(tex, 255, 255, 255);
            r->SetTextureAlphaMod(tex, 255);
        }
        verts.clear();
        for (const LineDrawVertex& q : d.tris)
            verts.push_back(ui2d::Vertex{ui2d::FPoint{q.x, q.y}, ui2d::RGBA{byte(q.color.r), byte(q.color.g), byte(q.color.b), byte(q.color.a)},
                                       ui2d::FPoint{q.u, q.v}});
        r->Geometry(tex, (const ui2d::Vertex*)verts.data(), (int)verts.size(), nullptr, 0);
    }
}

// An item's icon (okay::ItemIconPath), or null when it has none (the name is drawn).
static ui2d::Tex IconTexture(okay::platform::Painter* r, const std::string& path) {
    return path.empty() ? nullptr : GetTexture(r, path);
}

// The item's picture, or a colour tile with its initials when the file is missing.
// An atlas definition samples a UV cell of the sheet.
static void DrawItemIcon(okay::platform::Painter* r, const std::string& folder, const std::string& item,
                         float x, float y, float w, float h) {
    const okay::ItemIconRef ref = okay::ItemIconOf(folder, item);
    if (ui2d::Tex tex = IconTexture(r, ref.path)) {
        ui2d::Rect dst{(int)x, (int)y, (int)w, (int)h};
        ui2d::Rect src{};
        ui2d::Rect* sp = nullptr;
        if (ref.atlas) {
            int tw = 0, th = 0;
            r->QueryTexture(tex, &tw, &th);
            if (tw > 0 && th > 0) {
                src.x = (int)(ref.u0 * tw); src.y = (int)(ref.v0 * th);
                src.w = std::max(1, (int)((ref.u1 - ref.u0) * tw));
                src.h = std::max(1, (int)((ref.v1 - ref.v0) * th));
                sp = &src;
            }
        }
        r->Copy(tex, (const ui2d::Rect*)sp, (const ui2d::Rect*)&dst);
        return;
    }
    const okay::ItemGlyph g = okay::GlyphFor(item);
    ui2d::Rect tile{(int)x, (int)y, (int)w, (int)h};
    FillUIShape(r, tile, UIShape::Rounded, 3.0f, g.bg, g.bg, false, false, 1.0f);
    if (g.letters.empty()) return;
    float px = h / ((Font8x8::Height + 1) * (g.letters.size() > 1 ? 2.4f : 1.8f));
    if (px < 1.0f) px = 1.0f;
    const float tw = UITextW(g.letters, px);
    DrawText(r, g.letters, x + (w - tw) * 0.5f, y + (h - Font8x8::Height * px) * 0.5f, px,
             ui2d::RGBA{(std::uint8_t)(g.fg.r * 255), (std::uint8_t)(g.fg.g * 255), (std::uint8_t)(g.fg.b * 255), 255});
}

static void DrawItemTip(okay::platform::Painter* r, const okay::ItemTip& tip, float mx, float my, float px,
                        const Color& bg, const Color& text, int W, int H) {
    if (tip.lines.empty()) return;
    if (px < 1.0f) px = 1.0f;
    float maxW = 0;
    for (const auto& ln : tip.lines) maxW = std::max(maxW, UITextW(ln.text, px));
    const float lineH = (Font8x8::Height + 2) * px, pad = 6.0f;
    const float bw = maxW + pad * 2, bh = lineH * (float)tip.lines.size() + pad * 2;
    const okay::TooltipBox tipBox = okay::PlaceTooltip(mx, my, bw, bh, 0.0f, 0.0f, (float)W, (float)H);
    const float x = tipBox.x, y = tipBox.y;
    ui2d::Rect box{(int)x, (int)y, (int)tipBox.w, (int)tipBox.h};
    FillUIShape(r, box, UIShape::Rounded, 4.0f, bg, bg, false, false, 1.0f);
    for (std::size_t i = 0; i < tip.lines.size(); ++i) {
        const Color c = tip.lines[i].useTint ? tip.lines[i].tint : text;
        DrawText(r, tip.lines[i].text, x + pad, y + pad + lineH * (float)i, px,
                 ui2d::RGBA{(std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255), 255});
    }
}


// Screen-space vignette (RenderSettings.vignette): darken the frame's edges toward
// the corners. A cheap post overlay of stepped 1px border frames fading inward, so
// it looks the same regardless of which 3D backend rendered the scene beneath it.
static void DrawVignette(okay::platform::Painter* r, float strength) {
    if (strength <= 0.0f) return;
    if (strength > 1.0f) strength = 1.0f;
    int w = 0, h = 0;
    r->OutputSize(&w, &h);
    if (w <= 2 || h <= 2) return;
    const okay::platform::BlendMode prev = r->GetBlendMode();
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    const int steps = 56;
    const float maxInset = 0.42f * (float)std::min(w, h);   // how far the fade reaches
    for (int i = 0; i < steps; ++i) {
        float t = (float)i / (float)(steps - 1);            // 0 at edge .. 1 inward
        int inset = (int)(t * maxInset);
        if (w - 2 * inset <= 0 || h - 2 * inset <= 0) break;
        std::uint8_t a = (std::uint8_t)(strength * 160.0f * (1.0f - t) * (1.0f - t));   // strongest at edge
        if (a == 0) continue;
        r->SetDrawColor(0, 0, 0, a);
        ui2d::Rect top{inset, inset, w - 2 * inset, 1};
        ui2d::Rect bot{inset, h - inset - 1, w - 2 * inset, 1};
        ui2d::Rect lft{inset, inset, 1, h - 2 * inset};
        ui2d::Rect rgt{w - inset - 1, inset, 1, h - 2 * inset};
        r->FillRect((const ui2d::Rect*)&top); r->FillRect((const ui2d::Rect*)&bot);
        r->FillRect((const ui2d::Rect*)&lft); r->FillRect((const ui2d::Rect*)&rgt);
    }
    r->SetBlendMode(prev);
}

// Draw an overlay's command list (a loading screen, a cutscene's fade and
// subtitle); the editor's Play view draws the same list, so both look the same.
static void DrawOverlayCmds(okay::platform::Painter* r, const std::vector<okay::LoadingDrawCmd>& cmds) {
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    auto sc = [](const Color& c, float a) {
        return ui2d::RGBA{(std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255),
                         (std::uint8_t)(std::clamp(a * c.a, 0.0f, 1.0f) * 255)};
    };
    using K = okay::LoadingDrawCmd::Kind;
    for (const okay::LoadingDrawCmd& d : cmds) {
        ui2d::Rect box{(int)std::lround(d.x), (int)std::lround(d.y), (int)std::lround(d.w), (int)std::lround(d.h)};
        switch (d.kind) {
        case K::Rect: {
            UIShape shp = d.radius > 0.5f ? UIShape::Rounded : UIShape::Rectangle;
            FillUIShape(r, box, shp, d.radius, d.color, d.color, false, false, d.alpha);
            break;
        }
        case K::Gradient:
            FillUIShape(r, box, UIShape::Rectangle, 0.0f, d.color, d.color2, true, false, d.alpha);
            break;
        case K::Outline: {
            ui2d::RGBA c = sc(d.color, d.alpha);
            r->SetDrawColor(c.r, c.g, c.b, c.a);
            r->DrawRect((const ui2d::Rect*)&box);
            break;
        }
        case K::Image: {
            ui2d::Tex tex = GetTexture(r, d.text);
            if (!tex) break;
            int tw = 0, th = 0; r->QueryTexture(tex, &tw, &th);
            ui2d::Rect src{(int)(d.u0 * tw), (int)(d.v0 * th), (int)((d.u1 - d.u0) * tw), (int)((d.v1 - d.v0) * th)};
            r->SetTextureAlphaMod(tex, (std::uint8_t)(std::clamp(d.alpha, 0.0f, 1.0f) * 255));
            r->Copy(tex, (const ui2d::Rect*)&src, (const ui2d::Rect*)&box);
            break;
        }
        case K::Text: {
            const float px = std::max(1.0f, d.h / (float)Font8x8::Height);
            const float tw = UITextW(d.text, px);
            const float x = d.align == 1 ? d.x - tw * 0.5f : d.align == 2 ? d.x - tw : d.x;
            DrawText(r, d.text, x, d.y, px, sc(d.color, d.alpha));
            break;
        }
        case K::Circle:
            MMFillCircle(r, (int)std::lround(d.x), (int)std::lround(d.y), std::max(1, (int)std::lround(d.w)), sc(d.color, d.alpha));
            break;
        case K::Line:
            MMThickLine(r, d.x, d.y, d.w, d.h, d.radius, sc(d.color, d.alpha));
            break;
        case K::Arc: {   // exact pixel spans of the ring, so a see-through track has no seams
            ui2d::RGBA c = sc(d.color, d.alpha);
            r->SetDrawColor(c.r, c.g, c.b, c.a);
            const float ro = d.w + d.radius * 0.5f, ri = std::max(0.0f, d.w - d.radius * 0.5f);
            const float span = d.u1 - d.u0;
            const bool full = std::fabs(span) >= 6.2831853f - 1e-3f;
            const float lo = std::min(d.u0, d.u1);
            auto inArc = [&](float px, float py) {
                float ang = std::atan2(py - d.y, px - d.x) - lo;
                ang = std::fmod(ang, 6.2831853f); if (ang < 0) ang += 6.2831853f;
                return ang <= std::fabs(span);
            };
            for (int yy = (int)std::floor(d.y - ro); yy <= (int)std::ceil(d.y + ro); ++yy) {
                const float dy = yy + 0.5f - d.y;
                if (std::fabs(dy) > ro) continue;
                const float xo = std::sqrt(ro * ro - dy * dy);
                const float xi = std::fabs(dy) < ri ? std::sqrt(ri * ri - dy * dy) : 0.0f;
                const int spans[2][2] = {{(int)std::lround(d.x - xo), (int)std::lround(d.x - xi)},
                                         {(int)std::lround(d.x + xi), (int)std::lround(d.x + xo)}};
                for (int k = 0; k < (xi > 0.0f ? 2 : 1); ++k) {
                    int s0 = spans[k][0], s1 = xi > 0.0f ? spans[k][1] : spans[1][1];
                    if (full) { if (s1 > s0) r->DrawLine(s0, yy, s1 - 1, yy); continue; }
                    int run = -1;   // draw the runs of pixels inside the arc's angle range
                    for (int xx = s0; xx <= s1; ++xx) {
                        const bool in = xx < s1 && inArc(xx + 0.5f, yy + 0.5f);
                        if (in && run < 0) run = xx;
                        else if (!in && run >= 0) { r->DrawLine(run, yy, xx - 1, yy); run = -1; }
                    }
                }
            }
            break;
        }
        }
    }
}

// Full-screen loading-screen overlay: the layout BuildLoadingScreen() makes.
static void DrawLoadingScreen(okay::platform::Painter* r, okay::LoadingScreen& ls) {
    int W = 0, H = 0; r->OutputSize(&W, &H);
    if (W <= 0 || H <= 0) return;
    DrawOverlayCmds(r, okay::BuildLoadingScreen(ls, (float)W, (float)H));
}

// "okay://match?mode=duel&players=2&min=2&region=EU" — the launcher's "Find match"
// (via --find-match or a running game's join file). False if it isn't one.
static bool ParseMatchLink(const std::string& link, okay::MatchRequest& out) {
    const std::string pre = "okay://match";
    if (link.compare(0, pre.size(), pre) != 0) return false;
    out = okay::MatchRequest{};
    std::size_t q = link.find('?');
    while (q != std::string::npos && q + 1 < link.size()) {
        const std::size_t st = q + 1, amp = link.find('&', st);
        const std::string kv = link.substr(st, amp == std::string::npos ? std::string::npos : amp - st);
        const std::size_t eq = kv.find('=');
        std::string k = kv.substr(0, eq), v, raw = eq == std::string::npos ? std::string() : kv.substr(eq + 1);
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '%' && i + 2 < raw.size()) { v += (char)std::strtol(raw.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
            else v += raw[i] == '+' ? ' ' : raw[i];
        }
        if (k == "mode") out.mode = v;
        else if (k == "players") out.players = std::max(2, std::atoi(v.c_str()));
        else if (k == "min") out.minPlayers = std::atoi(v.c_str());
        else if (k == "region") out.region = v;
        else if (k == "game") out.game = v;
        q = amp;
    }
    return true;
}

// A Minecraft-style hotbar (+ openable backpack) drawn from an Inventory.
#ifdef OKAY_HAVE_OKAYUI
// The built-in in-game server browser ("Find a server"): public servers for this
// game plus the LAN, with ping, players, filters, a password prompt and Join. A
// game opens it with net_browser_open() (or the Open Server Browser action).
static void DrawServerBrowserWindow(okay::Scene& scene, okay::platform::Window* window) {
    okay::ServerBrowser& sb = okay::ServerBrowser::Shared();
    static bool wasOpen = false;
    static int tab = 0, shownTab = -1, sel = -1;
    static char search[64] = "", pass[64] = "", direct[128] = "";
    static bool notFull = false, noPassword = false;
    static std::string status;
    static okay::NetworkManager* joining = nullptr;
    static std::uint32_t lastClick = 0; static int lastClickRow = -1;
    static bool cursorWasShown = true;
    if (!sb.windowOpen) {
        if (wasOpen) { wasOpen = false; okay::platform::Default()->ShowCursor(cursorWasShown); }
        return;
    }
    if (!wasOpen) {   // just opened: fresh search, free the mouse (FPS games capture it)
        wasOpen = true; shownTab = -1; sel = -1; status.clear(); joining = nullptr;
        cursorWasShown = okay::platform::Default()->IsCursorShown();
        okay::Cursor::Capture(false);
        okay::platform::Default()->ShowCursor(true);
    }
    const int sources = tab == 1 ? okay::ServerBrowser::kInternet : tab == 2 ? okay::ServerBrowser::kLan : okay::ServerBrowser::kAll;
    if (shownTab != tab && !sb.Busy()) { shownTab = tab; sb.Refresh(sources); sel = -1; }

    auto joinLink = [&](const okay::JoinLink& l) {
        okay::NetworkManager* nm = scene.FindObjectOfType<okay::NetworkManager>();
        if (nm) { nm->JoinByLink(l.Format()); joining = nm; status = "Joining " + (l.name.empty() ? l.addr : l.name) + "\xE2\x80\xA6"; }
        else { okay::NetworkManager::SetLaunchJoin(l.Format()); sb.windowOpen = false; }
    };
    if (joining) {   // close once we're in; say why if refused
        if (joining->Joined()) { sb.windowOpen = false; joining = nullptr; return; }
        if (joining->JoinRejected()) {
            const std::string& why = joining->JoinRejectReason();
            status = why.empty() ? "Couldn't join: the server is full or the password is wrong."
                                 : "Couldn't join: " + why;
            joining = nullptr;
        }
    }

    int ww = 960, wh = 600; window->GetSize(ww, wh);
    const float W = (float)std::min(780, ww - 40), H = (float)std::min(620, wh - 40);
    bool open = true;
    if (OkayUI::Begin("Find a server", (ww - W) * 0.5f, (wh - H) * 0.5f, W, H, &open)) {
        const char* tabs[] = {"All", "Internet", "LAN"};
        OkayUI::TabBar(tabs, 3, &tab);
        OkayUI::SetNextItemWidth(200.0f);
        OkayUI::InputText("Search", search, sizeof(search));
        OkayUI::SameLine(); OkayUI::Checkbox("Not full", &notFull);
        OkayUI::SameLine(); OkayUI::Checkbox("No password", &noPassword);
        OkayUI::SameLine();
        if (OkayUI::Button(sb.Busy() ? "Searching..." : "Refresh") && !sb.Busy()) { sb.Refresh(sources); sel = -1; }

        const auto all = sb.Results();
        std::string q = search; for (auto& c : q) c = (char)std::tolower((unsigned char)c);
        std::vector<int> rows;
        for (int i = 0; i < (int)all.size(); ++i) {
            const auto& e = all[i];
            if (tab == 1 && !e.listed) continue;
            if (tab == 2 && e.listed) continue;
            if (notFull && e.info.maxPlayers > 0 && e.info.players >= e.info.maxPlayers) continue;
            if (noPassword && e.info.password) continue;
            if (!q.empty()) {
                std::string hay = e.info.name + " " + e.info.map; for (auto& c : hay) c = (char)std::tolower((unsigned char)c);
                if (hay.find(q) == std::string::npos) continue;
            }
            rows.push_back(i);
        }
        if (OkayUI::BeginChild("##servers", 0.0f, H - 300.0f, true)) {
            const char* hdr[] = {"Server", "Players", "Map", "Ping"};
            const float weights[] = {3.2f, 1.1f, 1.4f, 1.0f};
            const float nameW = (W - 60.0f) * weights[0] / 6.7f - 12.0f;
            auto fit = [](std::string t, float maxW) {   // trim with "..." to fit the column
                if (OkayUI::CalcTextWidth(t.c_str()) <= maxW) return t;
                while (!t.empty() && OkayUI::CalcTextWidth((t + "...").c_str()) > maxW) t.pop_back();
                return t + "...";
            };
            if (OkayUI::BeginTable("##srvtable", 4, hdr, weights)) {
                for (int i : rows) {
                    const auto& e = all[i];
                    OkayUI::TableNextRow();
                    OkayUI::TableNextColumn();
                    OkayUI::PushID(i);
                    const std::string label = fit(std::string(e.info.password ? "(locked) " : "") + (e.info.name.empty() ? e.info.Address() : e.info.name), nameW);
                    if (OkayUI::Selectable(label.c_str(), sel == i)) {
                        const std::uint32_t now = okay::platform::TicksMs32();
                        if (lastClickRow == i && now - lastClick < 400 && !e.info.password) joinLink(e.Link());   // double-click joins
                        lastClick = now; lastClickRow = i; sel = i;
                    }
                    OkayUI::PopID();
                    OkayUI::TableNextColumn();
                    char pl[32];
                    if (e.info.maxPlayers > 0) std::snprintf(pl, sizeof(pl), "%d / %d", e.info.players, e.info.maxPlayers); else std::snprintf(pl, sizeof(pl), "-");
                    OkayUI::Text(pl);
                    OkayUI::TableNextColumn();
                    OkayUI::Text(e.info.map.empty() ? "-" : e.info.map.c_str());
                    OkayUI::TableNextColumn();
                    if (e.info.pingMs < 0) OkayUI::TextDisabled("-");
                    else {
                        char pg[16]; std::snprintf(pg, sizeof(pg), "%d ms", e.info.pingMs);
                        if (e.info.pingMs < 60) OkayUI::TextColored(115, 209, 143, pg);
                        else if (e.info.pingMs < 130) OkayUI::TextColored(235, 199, 97, pg);
                        else OkayUI::TextColored(240, 128, 115, pg);
                    }
                }
                OkayUI::EndTable();
            }
            if (rows.empty())
                OkayUI::TextDisabled(sb.Busy() ? "Looking for servers..." : all.empty() ? "No servers found. Try Refresh, or connect by address below." : "No servers match your filters.");
        }
        OkayUI::EndChild();

        // Selected server: join (with a password if it's locked).
        if (sel >= 0 && sel < (int)all.size()) {
            const auto& e = all[sel];
            const float lineW = W - 40.0f;
            auto fitLine = [&](std::string t) {
                if (OkayUI::CalcTextWidth(t.c_str()) <= lineW) return t;
                while (!t.empty() && OkayUI::CalcTextWidth((t + "...").c_str()) > lineW) t.pop_back();
                return t + "...";
            };
            OkayUI::Text(fitLine(e.info.name.empty() ? e.info.Address() : e.info.name).c_str());
            std::string line = e.info.Address();
            if (e.info.dedicated) line += "  dedicated";
            if (e.info.auth) line += "  sign-in";
            if (e.info.password) line += "  password";
            OkayUI::TextDisabled(fitLine(line).c_str());
            if (e.info.password) { OkayUI::SetNextItemWidth(200.0f); OkayUI::InputText("Password", pass, sizeof(pass)); OkayUI::SameLine(); }
            if (OkayUI::PrimaryButton("Join")) {
                okay::JoinLink l = e.Link();
                if (e.info.password) l.password = pass;
                if (e.info.password && !pass[0]) status = "This server needs a password.";
                else joinLink(l);
            }
        } else OkayUI::TextDisabled("Pick a server (double-click to join).");
        OkayUI::Separator();
        {   // Matchmaking: get put in a match with other players (Steam's "Find match").
            static int players = 2;
            okay::Matchmaker& mm = okay::Matchmaker::Shared();
            const auto st = mm.GetState();
            const bool busy = st == okay::Matchmaker::State::Searching || st == okay::Matchmaker::State::Waiting;
            OkayUI::SetNextItemWidth(160.0f);
            OkayUI::SliderInt("Players", &players, 2, 16);
            OkayUI::SameLine();
            char plText[16]; std::snprintf(plText, sizeof(plText), "%d", players);
            OkayUI::Badge(plText);
            OkayUI::SameLine();
            if (busy) { if (OkayUI::Button("Cancel search")) mm.Cancel(); }
            else if (OkayUI::PrimaryButton("Find match")) {
                okay::MatchRequest r; r.players = players; r.minPlayers = players > 2 ? 2 : 0;
                mm.Start(r);
                sb.windowOpen = false;   // the "Finding a match" banner takes over
            }
        }
        OkayUI::Separator();
        // Direct connect by address (or a pasted okay://join link).
        OkayUI::SetNextItemWidth(260.0f);
        OkayUI::InputText("Address", direct, sizeof(direct));
        OkayUI::SameLine();
        if (OkayUI::Button("Connect") && direct[0]) {
            okay::JoinLink l;
            if (!okay::JoinLink::Parse(direct, l)) {
                std::string h; std::uint16_t port = 0;
                if (okay::SplitHostPort(direct, h, port)) { l = okay::JoinLink{}; l.game = sb.Game(); l.addr = h + ":" + std::to_string(port); }
            }
            if (!l.addr.empty() || l.Relayed()) { if (pass[0] && l.password.empty()) l.password = pass; joinLink(l); }
            else status = "That isn't an address (try host:port).";
        }
        if (!status.empty()) OkayUI::TextColored(235, 199, 97, status.c_str());
    }
    OkayUI::End();
    if (!open) sb.windowOpen = false;
}

// "Finding a match 0:23 · 6 searching [Cancel]" while matchmaking runs (top of the
// screen), "Match found" as it connects, and why it stopped if it failed.
static void DrawMatchmakingBanner(okay::platform::Window* window) {
    okay::Matchmaker& mm = okay::Matchmaker::Shared();
    const auto st = mm.GetState();
    static std::uint32_t foundAt = 0, failedAt = 0;
    if (st != okay::Matchmaker::State::Found) foundAt = 0;
    if (st != okay::Matchmaker::State::Failed) failedAt = 0;
    if (st == okay::Matchmaker::State::Idle) return;
    const std::uint32_t now = okay::platform::TicksMs32();
    if (st == okay::Matchmaker::State::Found) { if (!foundAt) foundAt = now; if (now - foundAt > 4000) return; }
    if (st == okay::Matchmaker::State::Failed) { if (!failedAt) failedAt = now; if (now - failedAt > 8000) { mm.Cancel(); return; } }
    int ww = 960, wh = 600; window->GetSize(ww, wh);
    const float W = std::min(440.0f, (float)ww - 20.0f), H = 184.0f;
    bool open = true;
    if (OkayUI::Begin("Matchmaking", (ww - W) * 0.5f, 14.0f, W, H, &open)) {
        const int secs = (int)mm.Elapsed();
        char line[160];
        const okay::MatchRequest rq = mm.Request();
        if (st == okay::Matchmaker::State::Searching || st == okay::Matchmaker::State::Waiting) {
            const bool waiting = st == okay::Matchmaker::State::Waiting;
            OkayUI::Spinner(); OkayUI::SameLine();
            std::snprintf(line, sizeof(line), "%s   %d:%02d", waiting ? "Match found - starting" : "Finding a match", secs / 60, secs % 60);
            OkayUI::Text(line);
            if (waiting) std::snprintf(line, sizeof(line), "Waiting for the host to start the match...");
            else std::snprintf(line, sizeof(line), "%s%s%d players  -  %d in the queue", rq.mode.c_str(), rq.mode.empty() ? "" : "  -  ", rq.players, mm.Searching());
            OkayUI::TextDisabled(line);
            if (OkayUI::Button("Cancel")) mm.Cancel();
        } else if (st == okay::Matchmaker::State::Found) {
            const okay::MatchAssignment a = mm.Assignment();
            OkayUI::Caption("MATCH FOUND");
            std::snprintf(line, sizeof(line), "%s - %d players", a.isHost ? "You're hosting" : !a.serverName.empty() ? a.serverName.c_str() : "Joining", a.players);
            OkayUI::Text(line);
        } else {
            OkayUI::Caption("COULDN'T FIND A MATCH", 240, 128, 115);
            const std::string e = mm.Error();
            OkayUI::TextWrapped(e.empty() ? "Something went wrong." : e.c_str());
            if (OkayUI::Button("OK")) mm.Cancel();
        }
    }
    OkayUI::End();
    if (!open) mm.Cancel();
}
#endif

static void DrawInventoryUI(okay::platform::Painter* r, okay::InventoryUI& ui) {
    okay::Inventory* inv = ui.Inv();
    int W = 0, H = 0; r->OutputSize(&W, &H);
    if (W <= 0 || H <= 0) return;
    // Layout + input are shared with the editor Play view (okay/Inventory/InventoryInput).
    const okay::InventoryInput::HotbarLayout L = okay::InventoryInput::LayoutHotbar(ui, (float)W, (float)H);
    const int n = L.hotbar, total = L.total, bpRows = L.rows;
    const float uiScale = L.scale, sz = L.sz, gap = L.gap, panelPad = ui.panelPad * uiScale;
    auto setc = [&](const Color& c, int a = -1) {
        r->SetDrawColor((std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255), (std::uint8_t)(a < 0 ? c.a * 255 : a));
    };
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    const float cr = ui.cornerRadius;
    const UIShape shp = cr > 0.5f ? UIShape::Rounded : UIShape::Rectangle;
    // Draw one slot at (x,y) for inventory stack index `idx`, highlighted if selected.
    auto slot = [&](float x, float y, int idx, bool sel) {
        // Selected hotbar slot "pop": grow it about its centre by selectedScale.
        float S = sz, X = x, Y = y;
        if (sel && ui.selectedScale != 1.0f && ui.selectedScale > 0.01f) {
            S = sz * ui.selectedScale; X = x - (S - sz) * 0.5f; Y = y - (S - sz) * 0.5f;
        }
        float b = (ui.borderWidth < 0 ? 0 : ui.borderWidth) + (sel ? 1.0f : 0.0f);
        ui2d::Rect outer{(int)X, (int)Y, (int)S, (int)S};
        Color bc = sel ? ui.selectedColor : ui.slotBorder;
        bool empty = !(inv && idx >= 0 && idx < (int)inv->slots.size() && !inv->slots[idx].item.empty());
        if (!sel && !empty)
            if (const Color* rc = ui.RarityOf(inv->slots[idx].item)) bc = *rc;   // rarity tint
        FillUIShape(r, outer, shp, cr, bc, bc, false, false, 1.0f);
        ui2d::Rect inner{(int)(X + b), (int)(Y + b), (int)(S - 2 * b), (int)(S - 2 * b)};
        float ir = cr > 0.5f ? (cr - b < 0 ? 0 : cr - b) : 0.0f;
        Color fillc = empty ? ui.emptySlotColor : (idx < n ? ui.hotbarColor : ui.slotColor);
        FillUIShape(r, inner, ir > 0.5f ? UIShape::Rounded : UIShape::Rectangle, ir, fillc, fillc, false, false, 1.0f);
        // Count shown in the slot: the source of a split-drag still shows its remainder
        // (a whole-stack drag lifts everything, so the source draws empty).
        int shown = (inv && idx >= 0 && idx < (int)inv->slots.size()) ? inv->slots[idx].count : 0;
        if (idx == ui.dragIndex) shown -= (ui.dragAmount > 0 ? ui.dragAmount : shown);
        if (shown > 0 && inv && idx >= 0 && idx < (int)inv->slots.size() && !inv->slots[idx].item.empty()) {
            const auto& it = inv->slots[idx];
            int ins = (int)(ui.iconInset * uiScale);
            DrawItemIcon(r, ui.iconFolder, it.item, (float)(inner.x + ins), (float)(inner.y + ins),
                         (float)(inner.w - 2 * ins), (float)(inner.h - 2 * ins));
            if (ui.showCounts && shown > 1) {
                std::string cs = std::to_string(shown);
                float px = S * 0.038f * ui.labelScale; if (px < 1.0f) px = 1.0f;
                float tw = UITextW(cs, px);
                DrawText(r, cs, X + S - tw - 3, Y + S - (Font8x8::Height + 1) * px - 3, px,
                         ui2d::RGBA{(std::uint8_t)(ui.countColor.r*255),(std::uint8_t)(ui.countColor.g*255),(std::uint8_t)(ui.countColor.b*255),255});
            }
        }
    };
    // Hotbar docked to the bottom (or top); the backpack grows away from that edge.
    const float rowW = L.rowW, hx = L.hx, hy = L.hy;
    auto bpY = [&](int row) { return L.RowY(row); };
    auto panel = [&](float x, float y, float w, float h) {
        ui2d::Rect rc{(int)x, (int)y, (int)w, (int)h};
        UIShape psh = cr > 0.5f ? UIShape::Rounded : UIShape::Rectangle;
        FillUIShape(r, rc, psh, cr + 2.0f, ui.panelColor, ui.panelColor, false, false, 1.0f);
        // Optional outline (alpha 0 = off): a few inset frames approximate a border.
        if (ui.panelBorder.a > 0.001f && ui.panelBorderWidth > 0.0f) {
            int bw = (int)(ui.panelBorderWidth * uiScale); if (bw < 1) bw = 1;
            setc(ui.panelBorder);
            for (int k = 0; k < bw; ++k) {
                ui2d::Rect fr{rc.x + k, rc.y + k, rc.w - 2 * k, rc.h - 2 * k};
                if (fr.w > 0 && fr.h > 0) r->DrawRect((const ui2d::Rect*)&fr);
            }
        }
    };
    // Backpack (when open): darken, then the grid.
    if (ui.open && bpRows > 0) {
        if (ui.darkenWhenOpen) { setc(Color::FromBytes(0, 0, 0, 150)); ui2d::Rect full{0, 0, W, H}; r->FillRect((const ui2d::Rect*)&full); }
        if (ui.showPanel) {
            float t = bpY(0), b = bpY(bpRows - 1);
            float top = t < b ? t : b, bot = (t > b ? t : b) + sz, pad = panelPad;
            panel(hx - pad, top - pad, rowW + 2 * pad, (bot - top) + 2 * pad);
        }
        // Backpack header title above the grid.
        if (ui.showTitle && !ui.backpackTitle.empty()) {
            float t = bpY(0), b = bpY(bpRows - 1);
            float top = (t < b ? t : b);
            float px = 2.0f * ui.labelScale * uiScale; if (px < 1.0f) px = 1.0f;
            float tw = UITextW(ui.backpackTitle, px);
            DrawText(r, ui.backpackTitle, hx + rowW * 0.5f - tw * 0.5f,
                     top - panelPad - (Font8x8::Height + 1) * px - 2.0f, px,
                     ui2d::RGBA{(std::uint8_t)(ui.titleColor.r*255),(std::uint8_t)(ui.titleColor.g*255),(std::uint8_t)(ui.titleColor.b*255),255});
        }
        for (int row = 0; row < bpRows; ++row)
            for (int c = 0; c < n && n + row * n + c < total; ++c)
                slot(hx + c * (sz + gap), bpY(row), n + row * n + c, false);
    }
    if (ui.showPanel) panel(hx - panelPad, hy - panelPad, rowW + 2 * panelPad, sz + 2 * panelPad);
    for (int i = 0; i < n && i < total; ++i) slot(hx + i * (sz + gap), hy, i, i == ui.selected);
    // Equipment column (worn items) beside the open backpack.
    auto equipIcon = [&](const std::string& item, float x, float y) {
        int ins = (int)(ui.iconInset * uiScale);
        DrawItemIcon(r, ui.iconFolder, item, x + ins, y + ins, sz - 2 * ins, sz - 2 * ins);
    };
    if (L.equip && L.equipN > 0) {
        float x0, y0, x1, y1; L.EquipXY(0, x0, y0); L.EquipXY(L.equipN - 1, x1, y1);
        if (ui.showPanel) panel(x0 - panelPad, y0 - panelPad, sz + 2 * panelPad, (y1 - y0) + sz + 2 * panelPad);
        for (int e = 0; e < L.equipN; ++e) {
            float x, y; L.EquipXY(e, x, y);
            const std::string& it = L.equip->ItemIn(e);
            ui2d::Rect outer{(int)x, (int)y, (int)sz, (int)sz};
            FillUIShape(r, outer, shp, cr, ui.slotBorder, ui.slotBorder, false, false, 1.0f);
            float b = ui.borderWidth < 0 ? 0 : ui.borderWidth;
            ui2d::Rect inner{(int)(x + b), (int)(y + b), (int)(sz - 2 * b), (int)(sz - 2 * b)};
            const Color fc = it.empty() ? ui.emptySlotColor : ui.slotColor;
            FillUIShape(r, inner, shp, cr, fc, fc, false, false, 1.0f);
            if (!it.empty() && e != ui.equipDrag) equipIcon(it, x, y);
            else if (it.empty()) {   // the slot's name, small, so you know what goes there
                const std::string& nm = L.equip->slots[e].name;
                float px = (sz - 6.0f) / ((float)(nm.size() < 4 ? 4 : nm.size()) * (Font8x8::Width + 1));
                if (px < 1.0f) px = 1.0f;
                DrawText(r, nm, x + 3, y + sz * 0.5f - Font8x8::Height * px * 0.5f, px,
                         ui2d::RGBA{(std::uint8_t)(ui.textColor.r*255),(std::uint8_t)(ui.textColor.g*255),(std::uint8_t)(ui.textColor.b*255),110});
            }
        }
    }
    // Hotbar slot numbers (1–9) in the top-left corner.
    if (ui.slotNumbers) {
        float px = sz * 0.030f * ui.labelScale; if (px < 1.0f) px = 1.0f;
        for (int i = 0; i < n && i < 9; ++i)
            DrawText(r, std::to_string(i + 1), hx + i * (sz + gap) + 3, hy + 2, px,
                     ui2d::RGBA{(std::uint8_t)(ui.numberColor.r*255),(std::uint8_t)(ui.numberColor.g*255),(std::uint8_t)(ui.numberColor.b*255),255});
    }
    // Keyboard / gamepad cursor: an outline on the slot A will pick up or drop into.
    if (ui.open && ui.navSlot >= 0 && ui.navSlot < total) {
        float sx, sy; L.SlotXY(ui.navSlot, sx, sy);
        setc(ui.selectedColor);
        ui2d::Rect nr{(int)sx - 2, (int)sy - 2, (int)sz + 4, (int)sz + 4};
        r->DrawRect((const ui2d::Rect*)&nr);
    }
    // Tooltip: the item's definition, and a compare against whatever is worn in that slot.
    okay::Vec2 mpos = okay::Input::MousePosition();
    const okay::Equipment* worn = inv ? okay::Equipment::Of(inv->gameObject) : nullptr;
    auto drawTip = [&](const okay::ItemTip& tip) {
        if (!ui.showTooltips) return;
        float px = sz * 0.028f * ui.labelScale; if (px < 1.0f) px = 1.0f;
        DrawItemTip(r, tip, mpos.x, mpos.y, px, ui.tooltipColor, ui.tooltipText, W, H);
    };
    auto slotTip = [&](const Inventory::Slot& it) {
        return okay::DescribeItem(it.item, it.count, &it.data, worn);
    };
    // Hotbar tooltip on hover (shown even when the backpack is closed).
    if (inv && ui.showTooltips && !ui.open && ui.dragIndex < 0)
        for (int i = 0; i < n && i < (int)inv->slots.size(); ++i) {
            float sx = hx + i * (sz + gap);
            if (mpos.x >= sx && mpos.x < sx + sz && mpos.y >= hy && mpos.y < hy + sz &&
                !inv->slots[i].item.empty()) { drawTip(slotTip(inv->slots[i])); break; }
        }
    // Minecraft-style held-item name above (or below) the hotbar.
    if (ui.showSelectedName) {
        std::string nm = ui.SelectedItem();
        if (!nm.empty()) {
            float px = 2.0f * ui.labelScale * uiScale; if (px < 1.0f) px = 1.0f;
            float tw = UITextW(nm, px);
            float ty = ui.anchorTop ? hy + sz + panelPad + 4.0f : hy - (Font8x8::Height + 1) * px - panelPad - 4.0f;
            DrawText(r, nm, hx + rowW * 0.5f - tw * 0.5f, ty, px,
                     ui2d::RGBA{(std::uint8_t)(ui.textColor.r*255),(std::uint8_t)(ui.textColor.g*255),(std::uint8_t)(ui.textColor.b*255),255});
        }
    }

    // Drag-and-drop (only while the backpack is open): pick, split, quick-move, drop.
    const okay::Vec2 mp = mpos;
    const okay::InventoryInput::HotbarFrame fr = okay::InventoryInput::HandleHotbar(ui, L, mp);
    if (!ui.open || !ui.dragItems || !inv) return;
    auto hilite = [&](int idx, const Color& c) {
        if (idx < 0) return; float sx, sy; L.SlotXY(idx, sx, sy);
        ui2d::Rect hr{(int)sx, (int)sy, (int)sz, (int)sz};
        FillUIShape(r, hr, cr > 0.5f ? UIShape::Rounded : UIShape::Rectangle, cr, c, c, false, false, 1.0f);
    };
    if (L.equip && fr.equipHover >= 0) {   // equipment slot under the cursor: highlight + what's worn
        float ex, ey; L.EquipXY(fr.equipHover, ex, ey);
        ui2d::Rect hr{(int)ex, (int)ey, (int)sz, (int)sz};
        FillUIShape(r, hr, cr > 0.5f ? UIShape::Rounded : UIShape::Rectangle, cr, ui.hoverColor, ui.hoverColor, false, false, 1.0f);
        const std::string& it = L.equip->ItemIn(fr.equipHover);
        if (it.empty()) {
            okay::ItemTip t; okay::TipLine ln; ln.text = L.equip->slots[fr.equipHover].name; t.lines.push_back(ln);
            drawTip(t);
        } else drawTip(okay::DescribeItem(it, 1, &L.equip->slots[fr.equipHover].data, nullptr));
    }
    if (L.equip && ui.equipDrag >= 0 && ui.equipDrag < L.equipN) {   // a worn item following the cursor
        const float x = mp.x - sz * 0.5f, y = mp.y - sz * 0.5f;
        slot(x, y, -2, false);
        equipIcon(L.equip->ItemIn(ui.equipDrag), x, y);
    }
    // Highlight the slot under the cursor while hovering, or where a held stack will land.
    if (fr.hover >= 0) {
        hilite(fr.hover, ui.hoverColor);
        if (fr.hover < (int)inv->slots.size() && !inv->slots[fr.hover].item.empty()) drawTip(slotTip(inv->slots[fr.hover]));
    }
    hilite(fr.target, Color{ui.selectedColor.r, ui.selectedColor.g, ui.selectedColor.b, 0.40f});
    if (ui.dragIndex >= 0 && ui.dragIndex < (int)inv->slots.size()) {
        const auto& it = inv->slots[ui.dragIndex];
        float x = mp.x - sz * 0.5f, y = mp.y - sz * 0.5f;
        slot(x, y, -2, false);   // an empty slot frame floating under the cursor
        DrawItemIcon(r, ui.iconFolder, it.item, x + 4, y + 4, sz - 8, sz - 8);
        // The carried count (the split amount, or the whole stack).
        int carried = ui.dragAmount > 0 ? ui.dragAmount : it.count;
        if (ui.showCounts && carried > 1) {
            std::string ccs = std::to_string(carried);
            float px = sz * 0.038f * ui.labelScale; if (px < 1.0f) px = 1.0f;
            float tw = UITextW(ccs, px);
            DrawText(r, ccs, x + sz - tw - 3, y + sz - (Font8x8::Height + 1) * px - 3, px,
                     ui2d::RGBA{(std::uint8_t)(ui.countColor.r*255),(std::uint8_t)(ui.countColor.g*255),(std::uint8_t)(ui.countColor.b*255),255});
        }
    }
}

// A DayZ/Unturned grid inventory: multi-cell items, drag-and-drop within the grid.
// Unturned-style multi-container inventory: the player's own grid + every worn
// clothing/bag grid stacked in a left column, and nearby ground containers in a
// right column. Drag-and-drop works across all of them (cross-bag / loot moves).
static void DrawGridInventory(okay::platform::Painter* r, okay::GridInventoryUI& ui) {
    okay::GridInventory* primary = ui.Inv();
    if (!primary || !primary->open) { ui.CancelDrag(); return; }
    int W = 0, H = 0; r->OutputSize(&W, &H);
    if (W <= 0 || H <= 0) return;
    // Layout + input are shared with the editor Play view (okay/Inventory/InventoryInput).
    const okay::InventoryInput::GridLayout GL = okay::InventoryInput::LayoutGrid(ui, *primary, (float)W, (float)H);
    const float cs = GL.cs, gp = GL.gp;
    const float cr = ui.cornerRadius < 0.0f ? 0.0f : ui.cornerRadius;
    auto setc = [&](const Color& c, int a = -1) {
        r->SetDrawColor((std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255), (std::uint8_t)(a < 0 ? c.a * 255 : a));
    };
    auto sc = [&](const Color& c) { return ui2d::RGBA{(std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255), 255}; };
    auto fill = [&](float x, float y, float w, float h, const Color& c, float rad) {
        ui2d::Rect rc{(int)x, (int)y, (int)w, (int)h};
        FillUIShape(r, rc, rad > 0.5f ? UIShape::Rounded : UIShape::Rectangle, rad, c, c, false, false, 1.0f);
    };
    auto fillG = [&](float x, float y, float w, float h, const Color& a, const Color& b, float rad) {
        ui2d::Rect rc{(int)x, (int)y, (int)w, (int)h};
        if (ui.useGradients) FillUIShape(r, rc, rad > 0.5f ? UIShape::Rounded : UIShape::Rectangle, rad, a, b, true, false, 1.0f);
        else                 FillUIShape(r, rc, rad > 0.5f ? UIShape::Rounded : UIShape::Rectangle, rad, a, a, false, false, 1.0f);
    };
    auto lighten = [&](Color c, float f) { return Color{c.r + (1 - c.r) * f, c.g + (1 - c.g) * f, c.b + (1 - c.b) * f, c.a}; };
    auto darken  = [&](Color c, float f) { return Color{c.r * (1 - f), c.g * (1 - f), c.b * (1 - f), c.a}; };
    auto shadow  = [&](float x, float y, float w, float h, float rad) { if (ui.dropShadows) fill(x + 3, y + 5, w, h, Color{0, 0, 0, 0.35f}, rad); };
    auto stroke  = [&](float x, float y, float w, float h, const Color& c, int a) {
        setc(c, a); ui2d::Rect bx{(int)x, (int)y, (int)w, (int)h}; r->DrawRect((const ui2d::Rect*)&bx);
    };

    const std::vector<okay::GridInventory*>& equipped = GL.equipped;
    const std::vector<okay::InventoryInput::GridPanel>& panels = GL.panels;
    const float labelH = GL.labelH, colGap = GL.colGap, pad = GL.pad, headH = GL.headH, headGap = GL.headGap;
    const float lw = GL.lw, lh = GL.lh, rw = GL.rw, rh = GL.rh, startX = GL.startX, startY = GL.startY;
    const bool hasNear = GL.hasNear;

    r->SetBlendMode(okay::platform::BlendMode::Blend);
    if (ui.darkenWhenOpen) { setc(Color{0, 0, 0, ui.backdropDim}); ui2d::Rect full{0, 0, W, H}; r->FillRect((const ui2d::Rect*)&full); }
    // Backing panels (drop shadow + soft vertical gradient + hairline rim) per column.
    auto backing = [&](float x, float y, float w, float h) {
        shadow(x, y, w, h, cr + 3);
        fillG(x, y, w, h, lighten(ui.panelColor, 0.05f), darken(ui.panelColor, 0.14f), cr + 3);
        stroke(x, y, w, h, lighten(ui.panelColor, 0.16f), 110);
    };
    backing(startX - pad, startY - pad, lw + pad*2, lh + pad*2);
    if (hasNear) backing(startX + lw + colGap - pad, startY - pad, rw + pad*2, rh + pad*2);

    // One slim centred title over the equipped column (the per-bag headers below
    // carry the container names), plus an aggregate weight bar.
    if (ui.showMasterTitle) {
        float hbX = startX - pad, hbW = lw + pad*2, hbY = startY - pad - headH - headGap;
        if (hbW < 200.0f) hbW = 200.0f;
        const std::string& mt = ui.masterTitle; float px = ui.titleScale;
        float tw = UITextW(mt, px);
        DrawText(r, mt, hbX + (hbW - tw) * 0.5f, hbY, px, sc(ui.textColor));
        float totW = 0, totL = 0; for (auto* g : equipped) { totW += g->TotalWeight(); totL += g->weightLimit; }
        if (ui.showWeight && totL > 0.0f) {
            bool over = totW > totL; float frac = totW / totL; if (frac > 1.0f) frac = 1.0f; if (frac < 0.0f) frac = 0.0f;
            float bx = hbX + 4, bw = hbW - 8, by = hbY + 20.0f;
            fill(bx, by, bw, 5, darken(ui.panelColor, 0.4f), 2);
            Color bc = over ? ui.overweightColor : (frac > 0.85f ? ui.weightWarn : ui.weightGood);
            fill(bx, by, bw * frac, 5, bc, 2);
        }
    }
    if (hasNear) {
        float nx = startX + lw + colGap;
        fill(nx - 4, startY - pad - headH - headGap + 2, 4, 14, Color::FromBytes(200, 170, 110, 255), 0);
        DrawText(r, ui.nearbyTitle, nx + 6, startY - pad - headH - headGap, 1.6f, sc(ui.textColor));
    }

    okay::Vec2 mp = okay::Input::MousePosition();
    const okay::InventoryInput::GridFrame hov = okay::InventoryInput::HoverGrid(GL, mp);   // panel + cell under the cursor
    const int hovPanel = hov.panel, hovCx = hov.cx, hovCy = hov.cy;

    auto drawItem = [&](okay::GridInventoryUI& u, const okay::GridItem& it, float px0, float py0, bool ghost, bool hover) {
        float w = it.w * cs + (it.w - 1) * gp, h = it.h * cs + (it.h - 1) * gp;
        const Color* rar = u.RarityOf(it.name);
        Color accent = rar ? *rar : u.Accent(it.name);
        Color top = lighten(u.itemColor, hover ? 0.16f : 0.08f), bot = darken(u.itemColor, 0.16f);
        if (ghost) { top.a *= 0.72f; bot.a *= 0.72f; }
        fillG(px0, py0, w, h, top, bot, cr);
        if (u.useGradients) fill(px0 + 2, py0 + 2, w - 4, 2, Color{1, 1, 1, ghost ? 0.10f : 0.18f}, 0);   // top sheen
        if (u.accentBars) fill(px0, py0, 3, h, accent, 0);                            // rarity/category bar
        ui2d::Rect box{(int)px0, (int)py0, (int)w, (int)h};
        stroke(px0, py0, w, h, rar ? *rar : u.itemBorder, ghost ? 170 : 235);
        if (hover) { fill(px0, py0, w, h, u.hoverColor, cr); stroke(px0, py0, w, h, lighten(u.itemBorder, 0.35f), 255); }
        if (ui2d::Tex icon = IconTexture(r, okay::ItemIconOf(u.iconFolder, it.name).path)) {
            r->SetTextureAlphaMod(icon, ghost ? 160 : 255);
            const okay::ItemIconRef ref = okay::ItemIconOf(u.iconFolder, it.name);
            ui2d::Rect src{}, d{box.x + 6, box.y + 6, box.w - 12, box.h - 12};
            ui2d::Rect* sp = nullptr;
            if (ref.atlas) {
                int tw = 0, th = 0; r->QueryTexture(icon, &tw, &th);
                if (tw > 0 && th > 0) {
                    src.x = (int)(ref.u0 * tw); src.y = (int)(ref.v0 * th);
                    src.w = std::max(1, (int)((ref.u1 - ref.u0) * tw));
                    src.h = std::max(1, (int)((ref.v1 - ref.v0) * th));
                    sp = &src;
                }
            }
            r->Copy(icon, (const ui2d::Rect*)sp, (const ui2d::Rect*)&d);
            if (ghost) r->SetTextureAlphaMod(icon, 255);
        } else {
            const okay::ItemGlyph g = okay::GlyphFor(it.name);
            fill(px0 + 4, py0 + 4, w - 8, h - 8, g.bg, cr);
            if (!g.letters.empty()) {
                float px = std::min(u.itemNameScale, (h - 10) / (Font8x8::Height + 1));
                if (px < 1.0f) px = 1.0f;
                DrawText(r, g.letters, box.x + 8, box.y + 8, px, sc(g.fg));
            }
        }
        if (it.count > 1) {
            std::string cstr = std::to_string(it.count); float px = 1.3f;
            float tw = UITextW(cstr, px), ph = Font8x8::Height * px;
            float pwid = tw + 7, phgt = ph + 5;
            fill(box.x + box.w - pwid - 2, box.y + box.h - phgt - 2, pwid, phgt, Color::FromBytes(10, 12, 18, 225), 3);
            DrawText(r, cstr, box.x + box.w - tw - 5, box.y + box.h - ph - 4, px, ui2d::RGBA{255, 255, 255, 255});
        }
    };

    // Draw every container: accent header, inset cells, drop highlight, items.
    for (int pi = 0; pi < (int)panels.size(); ++pi) {
        const okay::InventoryInput::GridPanel& P = panels[pi]; okay::GridInventory* inv = P.inv;
        Color acc = ui.Accent(P.label);
        float hy = P.oy - labelH - 2;
        fillG(P.ox - 6, hy, P.gw + 12, labelH, lighten(ui.headerColor, 0.08f), darken(ui.headerColor, 0.05f), cr);
        if (ui.accentBars) fill(P.ox - 6, hy, 3, labelH, acc, 0);    // category accent stripe
        DrawText(r, P.label, P.ox + (ui.accentBars ? 2.0f : 6.0f), hy + 5, 1.4f, sc(ui.textColor));
        if (P.ground && P.actW > 0)
            DrawText(r, "Take all", P.actX + 2, P.actY + 4, 1.1f, sc(ui.textColor));
        if (ui.showWeight && inv->weightLimit > 0.0f) {
            char wb[48]; std::snprintf(wb, sizeof(wb), "%.1f/%.0f", inv->TotalWeight(), inv->weightLimit);
            float px = 1.2f, tw = UITextW(wb, px);
            DrawText(r, wb, P.ox + P.gw - tw, hy + 6, px, sc(inv->OverWeight() ? ui.overweightColor : ui.textColor));
        }
        for (int y = 0; y < inv->rows; ++y)
            for (int x = 0; x < inv->cols; ++x) {
                float cxp = P.ox + x * (cs + gp), cyp = P.oy + y * (cs + gp);
                fillG(cxp, cyp, cs, cs, darken(ui.cellColor, 0.04f), darken(ui.cellColor, 0.18f), cr);
                stroke(cxp, cyp, cs, cs, darken(ui.cellColor, 0.32f), 130);
            }
        if (ui.dragInv && hovPanel == pi) {
            const okay::GridItem it = ui.HeldItem();
            int tx = hovCx - ui.grabX, ty = hovCy - ui.grabY;
            bool ok = ui.CanDrop(inv, hovCx, hovCy);
            for (int yy = 0; yy < it.h; ++yy)
                for (int xx = 0; xx < it.w; ++xx) {
                    int gxc = tx + xx, gyc = ty + yy;
                    if (gxc < 0 || gyc < 0 || gxc >= inv->cols || gyc >= inv->rows) continue;
                    fill(P.ox + gxc * (cs + gp), P.oy + gyc * (cs + gp), cs, cs, ok ? ui.dropOk : ui.dropBad, cr);
                }
        }
        int hovered = (!ui.dragInv && hovPanel == pi) ? inv->ItemAtCell(hovCx, hovCy) : -1;
        for (int i = 0; i < (int)inv->items.size(); ++i) {
            if (inv == ui.dragInv && i == ui.dragIndex) continue;
            const auto& it = inv->items[i];
            drawItem(ui, it, P.ox + it.x * (cs + gp), P.oy + it.y * (cs + gp), false, i == hovered);
        }
    }

    // Hover tooltip.
    if (ui.showTooltips && !ui.dragInv && hovPanel >= 0) {
        okay::GridInventory* inv = panels[hovPanel].inv;
        int hov = inv->ItemAtCell(hovCx, hovCy);
        if (hov >= 0) {
            const auto& it = inv->items[hov];
            DrawItemTip(r, okay::DescribeItem(it.name, it.count, &it.data, nullptr, it.weight, it.w, it.h),
                        mp.x, mp.y, 1.3f, ui.tooltipColor, ui.tooltipText, W, H);
        }
    }
    // Rotate (applied only on a good drop), pick up, right-click split, drop / transfer / merge.
    okay::InventoryInput::HandleGrid(ui, GL, hov);
    // The lifted item floats under the cursor (with a soft drop shadow).
    if (ui.dragInv) {
        const okay::GridItem it = ui.HeldItem();
        float gx = mp.x - ui.grabX * (cs + gp) - cs * 0.5f, gy = mp.y - ui.grabY * (cs + gp) - cs * 0.5f;
        float gw = it.w * cs + (it.w - 1) * gp, gh = it.h * cs + (it.h - 1) * gp;
        shadow(gx, gy, gw, gh, cr);
        drawItem(ui, it, gx, gy, true, false);
    }
}

// Crafting bench panel: lists recipes, tints by affordability, crafts on click.
static void DrawCrafting(okay::platform::Painter* r, okay::CraftingStation& cs) {
    if (!cs.open) return;
    okay::Inventory* inv = cs.Inv();
    int W = 0, H = 0; r->OutputSize(&W, &H);
    if (W <= 0 || H <= 0) return;
    const float cr = cs.cornerRadius;
    auto sc = [&](const Color& c) { return ui2d::RGBA{(std::uint8_t)(c.r*255),(std::uint8_t)(c.g*255),(std::uint8_t)(c.b*255),255}; };
    auto fill = [&](float x, float y, float w, float h, const Color& c, float rad) {
        ui2d::Rect rc2{(int)x, (int)y, (int)w, (int)h};
        FillUIShape(r, rc2, rad > 0.5f ? UIShape::Rounded : UIShape::Rectangle, rad, c, c, false, false, 1.0f);
    };
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    // Layout + input are shared with the editor Play view (okay/Inventory/InventoryInput).
    const okay::InventoryInput::CraftingLayout L = okay::InventoryInput::LayoutCrafting(cs, (float)W, (float)H);
    const float px = L.px, py = L.py, pw = L.pw, ph = L.ph;
    const auto recipes = cs.Recipes();
    const bool busy = !cs.Queue().Jobs().empty();
    fill(px, py - 26, pw, ph + 26 + (busy ? 16.0f : 0.0f), cs.panelColor, cr + 2);
    fill(px, py - 26, pw, 24, cs.titleBar, cr + 2);
    DrawText(r, cs.title, px + 8, py - 20, 1.6f, sc(cs.textColor));
    auto label = [](const std::string& item) {
        const okay::ItemDefinition* d = okay::ItemDatabase::Get().Find(item);
        return d ? d->DisplayName() : item;
    };
    const int hover = okay::InventoryInput::HandleCrafting(cs, L, okay::Input::MousePosition());   // click: craft one, shift: max
    for (int i = 0; i < L.rows && i < (int)recipes.size(); ++i) {
        const auto& rec = recipes[i];
        const float ry = L.RowY(i);
        const bool can = inv && cs.CanCraft(rec, *inv);
        fill(px + 4, ry, pw - 8, cs.rowHeight - 2, can ? cs.canColor : cs.cantColor, cr);
        if (i == hover) fill(px + 4, ry, pw - 8, cs.rowHeight - 2, cs.hoverColor, cr);
        std::string out = label(rec.output) + (rec.outputCount > 1 ? " x" + std::to_string(rec.outputCount) : std::string());
        DrawText(r, out, px + 10, ry + 4, 1.4f, sc(cs.textColor));
        std::string ins;
        for (std::size_t k = 0; k < rec.inputs.size(); ++k) { if (k) ins += ", "; ins += std::to_string(rec.inputs[k].count) + " " + label(rec.inputs[k].item); }
        float tw = UITextW(ins, 1.0f);
        DrawText(r, ins, px + pw - 10 - tw, ry + 6, 1.0f, sc(cs.textColor));
    }
    if (busy) {   // the queue: progress of the item being made, and how many are waiting
        const float by = py + ph + 2.0f;
        fill(px + 6, by, pw - 12, 8, cs.cantColor, 3);
        fill(px + 6, by, (pw - 12) * cs.Queue().Progress(), 8, cs.canColor, 3);
        const int waiting = (int)cs.Queue().Jobs().size();
        if (waiting > 1) DrawText(r, "x" + std::to_string(waiting), px + pw - 30, by - 1, 1.0f, sc(cs.textColor));
    }
}

// A lootable chest: chest contents on top, your inventory below. Click a stack to
// move the whole thing to the other side (take loot / stash items).
static void DrawChest(okay::platform::Painter* r, okay::ChestInventory& ch) {
    if (!ch.open) return;
    int W = 0, H = 0; r->OutputSize(&W, &H); if (W <= 0 || H <= 0) return;
    // Layout + input are shared with the editor Play view (okay/Inventory/InventoryInput).
    const okay::InventoryInput::ChestLayout L = okay::InventoryInput::LayoutChest(ch, (float)W, (float)H);
    if (!L.chest) return;
    const float cr = ch.cornerRadius;
    r->SetBlendMode(okay::platform::BlendMode::Blend);
    if (ch.darkenWhenOpen) { r->SetDrawColor(0, 0, 0, 150); ui2d::Rect f{0, 0, W, H}; r->FillRect((const ui2d::Rect*)&f); }
    auto sc = [&](const Color& c) { return ui2d::RGBA{(std::uint8_t)(c.r*255),(std::uint8_t)(c.g*255),(std::uint8_t)(c.b*255),255}; };
    auto fill = [&](float x, float y, float w, float h, const Color& c, float rad) {
        ui2d::Rect rc2{(int)x, (int)y, (int)w, (int)h};
        FillUIShape(r, rc2, rad > 0.5f ? UIShape::Rounded : UIShape::Rectangle, rad, c, c, false, false, 1.0f);
    };
    okay::Vec2 mp = okay::Input::MousePosition();
    const float bodyH = L.drawH > 0 ? L.drawH : L.totalH + 46.0f;
    fill(L.panelX - 12, L.topY - 34, L.panelW + 24, bodyH, ch.panelColor, cr + 2);
    fill(L.panelX - 12, L.topY - 34, L.panelW + 24, 26, ch.titleBar, cr + 2);
    DrawText(r, ch.title, L.panelX, L.topY - 28, 1.6f, sc(ch.textColor));
    auto btn = [&](const okay::InventoryInput::ClickRect& b, const char* label) {
        fill(b.x, b.y, b.w, b.h, ch.slotColor, 3);
        DrawText(r, label, b.x + 4, b.y + 3, 1.0f, sc(ch.textColor));
    };
    btn(L.takeAll, "Take all"); btn(L.stash, "Stash"); btn(L.sort, "Sort");
    int hovSide = -1, hovIdx = -1;   // which grid + slot the cursor is over
    L.Pick(mp.x, mp.y, hovSide, hovIdx);
    auto stack = [&](const okay::Inventory::Slot& it, float x, float y, float sz) {
        DrawItemIcon(r, ch.iconFolder, it.item, x + 4, y + 4, sz - 8, sz - 8);
        if (it.count > 1) { std::string c = std::to_string(it.count); float px = 1.2f;
            float tw = UITextW(c, px);
            DrawText(r, c, x + sz - tw - 3, y + sz - (Font8x8::Height + 1) * px - 2, px, ui2d::RGBA{255,255,255,255}); }
    };
    auto grid = [&](int side) {
        okay::Inventory* inv = L.Inv(side);
        const float sz = L.Size(side);
        for (int i = 0; i < L.Count(side); ++i) {
            float x, y; L.SlotXY(side, i, x, y);
            fill(x, y, sz, sz, ch.slotBorder, cr);
            fill(x + 2, y + 2, sz - 4, sz - 4, ch.slotColor, cr > 2 ? cr - 2 : 0);
            if (side == hovSide && i == hovIdx) fill(x, y, sz, sz, ch.hoverColor, cr);
            bool dragged = (side == ch.dragSide && i == ch.dragIndex);   // hide the lifted item
            if (!dragged && inv && i < (int)inv->slots.size() && !inv->slots[i].item.empty()) stack(inv->slots[i], x, y, sz);
        }
    };
    if (L.scrolling) {
        ui2d::Rect clip{(int)(L.panelX - 12), (int)L.viewY, (int)(L.panelW + 24), (int)L.viewH};
        r->SetClipRect((const ui2d::Rect*)&clip);
    }
    grid(0);
    DrawText(r, "Your inventory", L.playOx, L.topY + L.chestH + 6 - (L.scrolling ? ch.scroll : 0.0f), 1.2f, sc(ch.textColor));
    if (L.player) grid(1);
    if (L.scrolling) r->SetClipRect(nullptr);
    // Hover tooltip on whichever stack the cursor is over.
    if (hovIdx >= 0) {
        okay::Inventory* hinv = L.Inv(hovSide);
        if (hinv && hovIdx < (int)hinv->slots.size() && !hinv->slots[hovIdx].item.empty() &&
            !(hovSide == ch.dragSide && hovIdx == ch.dragIndex)) {
            const auto& it = hinv->slots[hovIdx];
            const okay::Equipment* worn = L.player ? okay::Equipment::Of(L.player->gameObject) : nullptr;
            DrawItemTip(r, okay::DescribeItem(it.item, it.count, &it.data, hovSide == 1 ? worn : nullptr),
                        mp.x, mp.y, 1.3f, ch.panelColor, ch.textColor, W, H);
        }
    }
    okay::InventoryInput::HandleChest(ch, L, mp);   // buttons, lift / drop (move, swap, merge)
    // The lifted item floats under the cursor, at its source grid's slot size.
    if (ch.dragSide >= 0) {
        const auto& it = L.Inv(ch.dragSide)->slots[ch.dragIndex];
        const float sz = L.Size(ch.dragSide), x = mp.x - sz * 0.5f, y = mp.y - sz * 0.5f;
        fill(x, y, sz, sz, ch.slotBorder, cr);
        fill(x + 2, y + 2, sz - 4, sz - 4, ch.slotColor, cr > 2 ? cr - 2 : 0);
        stack(it, x, y, sz);
    }
}

// The game's own name as the file system knows it: the exe's name without ".exe". The _Data folder beside it
// is called after it (<Name>.exe + <Name>_Data/).
static std::string PlayerExeStem(const char* argv0) {
    std::string self = argv0 ? argv0 : "";
#if defined(__linux__)
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = 0; self = buf; }
#endif
    return std::filesystem::path(self).stem().string();
}

// Where the game's files are: <Name>_Data/ beside the exe (the Folder layout), else Data/ (the compact layout),
// else the exe's own folder (the oldest flat layout). Ends in '/'.
static std::string ResolveGameBaseDir(const char* argv0) {
    std::string baseDir;
    if (okay::platform::Backend* b = okay::platform::Default()) baseDir = b->BasePath();
    return okay::buildpipe::FindDataDir(baseDir, PlayerExeStem(argv0));
}

// The run. `opts` is null for a command line run; Run() passes its options (headless, frames, the frame callback).
static int RunPlayer(int argc, char** argv, const okay::player::RunOptions* opts) {
    okay::player::RunState& runState = okay::player::S();
    runState.last = okay::player::FrameStats();
    runState.errors.Clear();
    runState.errors.Attach();   // the error list hears the log from here on (the previous sink still gets every line)
    struct DetachErrors { ~DetachErrors() { okay::player::S().errors.Detach(); } } detachErrors;
    const bool headless = opts && opts->headless;
    // The engine's job system for this run, unless the host already installed one (the editor's in-app player): made on
    // the main thread, pumped by the GameLoop each frame (RunOnMainThread work runs), stopped before the renderers go
    // and when the run returns. Nothing installed or pumped one before (docs/status/lifecycle.md LC-78, LC-91).
    struct RunJobs {
        std::unique_ptr<okay::JobSystem> own;
        RunJobs() { if (!okay::RunningEngineJobs()) { own = std::make_unique<okay::JobSystem>(); okay::SetEngineJobs(own.get()); } }
        void Stop() { if (own) own->Shutdown(true); }   // cancel what has not started, wait for what runs
        ~RunJobs() { Stop(); if (own) okay::SetEngineJobs(nullptr); }
    } runJobs;
    okay::ownstack::Startup("none");   // OKAY_OWN_STACK=1 sets the own-backend switches; logs which parts are ours (docs/status/own_stack_rollout.md)
    okay::Log::Info("[okay] modules: ", okay::ModuleRegistry::Get().Summary());   // engine modules in this player (docs/engine/modular_engine.md)
    // Which version of the engine's input glue runs (okay/Input/InputLogic.hpp; OKAY_OKAYSCRIPT_INPUT, docs/try_it.md).
    okay::Log::Info("[input] input glue: ", okay::inputlogic::ImplementationName());
    okay::Log::Info("[anim] animation math: ", okay::animlogic::ImplementationName());   // OkayScript or C++ (AnimationLogic.hpp)
    // The window, events, input and GL context go through okay::platform (our own backend: X11 / Win32 on the desktop,
    // the browser page on the web; see docs/platform/platform_layer.md).
    okay::platform::Backend* pb = okay::platform::Default();
    if (!pb) { std::fprintf(stderr, "no okay::platform backend is compiled in\n"); return 1; }
    // Windows 11 / high-DPI: per-monitor-DPI-aware so the game renders at native
    // resolution instead of being bitmap-stretched (blurry) on scaled displays.
    pb->SetPerMonitorDpiAware();   // Windows only; nothing elsewhere
    // `--server`: run headless as the game's dedicated server (no window, GPU or
    // audio). See okay/Net/DedicatedServer.hpp for the flags.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--help" || std::string(argv[i]) == "-h") {
            std::printf("Usage: %s [scene.okayscene] [--join LINK | --connect HOST:PORT [--password P] [--room R]]\n"
                        "       %s --server [options]\n\n"
                        "Joining (what the OkaySpace launcher passes):\n"
                        "  --join LINK          join the session in an okay://join link\n"
                        "  --connect HOST:PORT  join a server directly\n"
                        "  --password P         its password\n"
                        "  --room R             its lobby room\n"
                        "  --find-match [MODE]  matchmaking: get put in a match (--match-players N, --match-min N, --region R)\n\n"
                        "Account (for headless servers):\n"
                        "  --login NAME         sign this machine in (password from OKAY_LOGIN_PASSWORD or typed)\n"
                        "  --logout             sign out\n\n"
                        "A game from the browser (browser/, docs/platform/browser_plan.md):\n"
                        "  --game-dir DIR       run the game in DIR instead of the one beside this program\n"
                        "  --save-dir DIR       write saves and settings in DIR\n\n"
                        "Controllers (OkayInput, docs/engine/input_plan.md section 13.2):\n"
                        "  --pad-capture FILE   write every controller's input to FILE (.okaypadcap), with the scene and random seed\n"
                        "  --pad-replay FILE    play FILE back instead of the real controllers (same seed; warns on another scene)\n"
                        "  OKAY_PAD_REMAP=FILE  use this remapping profile (.okayremap) instead of <saves>/input.okayremap\n\n"
                        "Build:\n"
                        "  --build-info         print which build this is (version, build number, engine, date) and exit\n\n%s", argv[0], argv[0], okay::DedicatedServerUsage());
            return 0;
        }
    // `--build-info`: what build this is (the build.json the editor wrote beside the game's data), then exit.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--build-info") {
            const std::string dataDir = ResolveGameBaseDir(argv[0]);
            std::ifstream bf(dataDir + "build.json", std::ios::binary);
            std::stringstream bs; bs << bf.rdbuf();
            okay::buildpipe::BuildManifest bm;
            std::string berr;
            if (!bf || !okay::buildpipe::ParseManifestJson(bs.str(), bm, &berr)) {
                std::fprintf(stderr, "no build info found in %s (%s)\n", dataDir.c_str(), berr.empty() ? "build.json is missing" : berr.c_str());
                return 1;
            }
            std::printf("%s\nidentifier: %s\ndata: %s\nsettings: %s, layout %s, assets %s, %d asset file(s), %llu bytes\n", okay::buildpipe::ManifestSummary(bm).c_str(), bm.bundleId.c_str(),
                        dataDir.c_str(), bm.settingsHash.c_str(), bm.layout.c_str(), bm.stripped ? "stripped" : "all", bm.assetCount, (unsigned long long)bm.totalBytes);
            return 0;
        }
    // Which arguments take a value, so a positional scene path is found wherever it is
    // (`player --windowed scene.okayscene`, `player --log out.txt scene.okayscene`)
    // without mistaking a flag's value for it. Unknown flags are tolerated.
    okay::CommandLine pcl;
    for (const char* v : {"join", "connect", "password", "room", "match-players", "match-min", "region",
                          "login", "log", "config", "scene", "port", "name", "max-players", "tick",
                          "status", "run-for", "public-addr", "max-speed", "rate-limit", "kick-after",
                          "anticheat", "host-key", "game-dir", "save-dir", "pad-capture", "pad-replay",
                          "renderer"})   // --renderer NAME: OkayRenderer's backend (as OKAY_RENDERER)
        pcl.Value(v, "VALUE");
    pcl.OptionalValue("find-match", "MODE");
    for (const char* f : {"server", "auth", "no-encryption", "report-kicks", "fixed-tick", "authoritative",
                          "advertise", "logout", "help", "build-info"})
        pcl.Flag(f);
    okay::consolehost::DeclareOptions(pcl);   // --cvar NAME=VALUE (repeatable), --console
    pcl.AllowUnknown();
    pcl.Parse(argc, argv);   // a flag missing its value is reported by the code that reads it
    // `--login NAME` / `--logout`: sign this machine in to OkaySpace without the
    // launcher (a headless server needs it to list itself with --advertise).
    // The password comes from OKAY_LOGIN_PASSWORD or is typed (not echoed).
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--logout") { okay::Account::Logout(); std::printf("Signed out.\n"); return 0; }
        if (a != "--login") continue;
        if (i + 1 >= argc) { std::fprintf(stderr, "--login needs your OkaySpace username\n"); return 1; }
        const std::string user = argv[i + 1];
        std::string pass;
        if (const char* e = std::getenv("OKAY_LOGIN_PASSWORD")) pass = e;
        else {
            std::printf("Password for %s: ", user.c_str()); std::fflush(stdout);
#if defined(_WIN32)
            HANDLE hin = GetStdHandle(STD_INPUT_HANDLE); DWORD mode = 0;
            const bool tty = GetConsoleMode(hin, &mode) != 0;
            if (tty) SetConsoleMode(hin, mode & ~ENABLE_ECHO_INPUT);
#else
            termios old{}; const bool tty = tcgetattr(0, &old) == 0;
            if (tty) { termios t = old; t.c_lflag &= ~ECHO; tcsetattr(0, TCSANOW, &t); }
#endif
            std::getline(std::cin, pass);
#if defined(_WIN32)
            if (tty) SetConsoleMode(hin, mode);
#else
            if (tty) tcsetattr(0, TCSANOW, &old);
#endif
            std::printf("\n");
        }
        const okay::account::Result r = okay::Account::Login(user, pass);
        if (!r.ok) { std::fprintf(stderr, "Sign-in failed: %s\n", r.error.c_str()); return 1; }
        std::printf("Signed in as %s. Servers on this machine can now use --advertise.\n", okay::Account::Username().c_str());
        return 0;
    }
    // The scene to open: `--scene FILE`, else the first positional argument (any position).
    const std::string launchScene = pcl.Has("scene") ? pcl.Get("scene") : pcl.Positional(0);
    okay::DedicatedServerOptions serverOpts;
    std::string serverArgErr;
    const bool dedicatedServer = okay::ParseDedicatedServerArgs(argc, argv, serverOpts, &serverArgErr);
    if (!serverArgErr.empty()) { std::fprintf(stderr, "%s\n\n%s", serverArgErr.c_str(), okay::DedicatedServerUsage()); return 1; }
    // --log FILE: send stdout + stderr (the engine log, [server] lines, script
    // prints) to a file. The Windows player has no console, so without this a
    // server's output is lost. Unbuffered so a crash still leaves the last lines.
    // Also works for a normal (windowed) player: the Windows player has no console.
    const std::string logPath = dedicatedServer ? serverOpts.logPath : pcl.Get("log");
    if (!logPath.empty()) {
        // Start it empty, then open both streams for appending, so each line lands
        // at the end whichever stream wrote it.
        if (std::FILE* f = std::fopen(logPath.c_str(), "w")) std::fclose(f);
        if (!std::freopen(logPath.c_str(), "a", stdout) ||
            !std::freopen(logPath.c_str(), "a", stderr)) {
            std::fprintf(stderr, "Couldn't open the log file %s\n", logPath.c_str());
            return 1;
        }
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
    // `--server --cheat-sim`: a self-test of the anti-cheat. It needs no game, window or scene: a server and a
    // cheating client on this machine, a report of what was caught, then exit. (Use --log FILE on Windows.)
    // `--server --ban IDENT` / `--unban IDENT` / `--bans`: change or list the server's ban file and exit (no game needed).
    if (dedicatedServer && (serverOpts.cheatSim || serverOpts.banTool != okay::DedicatedServerOptions::BanTool::None)) {
        okay::Scene cheatSimScene("CheatSim");
        return okay::RunDedicatedServer(cheatSimScene, serverOpts);
    }
    // `--join LINK` / `--connect HOST:PORT`: the launcher started us to join a
    // friend, an invite or a server from the browser (Steam's "+connect").
    std::string launchJoin;
    std::string launchFindMatch;   // --find-match [MODE] [--match-players N]: start matchmaking once the game is up
    if (!dedicatedServer) {
        okay::JoinLink cl; bool direct = false;
        for (int i = 1; i + 1 < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--join") launchJoin = argv[++i];
            else if (a == "--connect") { cl.addr = argv[++i]; direct = true; }
            else if (a == "--password") cl.password = argv[++i];
            else if (a == "--room") cl.room = argv[++i];
        }
        std::string fmMode, fmPlayers = "2", fmMin, fmRegion; bool findMatch = false;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--find-match") { findMatch = true; if (i + 1 < argc && argv[i + 1][0] != '-') fmMode = argv[++i]; }
            else if (a == "--match-players" && i + 1 < argc) fmPlayers = argv[++i];
            else if (a == "--match-min" && i + 1 < argc) fmMin = argv[++i];
            else if (a == "--region" && i + 1 < argc) fmRegion = argv[++i];
        }
        if (findMatch) launchFindMatch = "okay://match?mode=" + fmMode + "&players=" + fmPlayers + "&min=" + fmMin + "&region=" + fmRegion;
        okay::JoinLink jl;
        if (!launchJoin.empty() && okay::JoinLink::Parse(launchJoin, jl)) {
            if (!cl.password.empty()) { jl.password = cl.password; launchJoin = jl.Format(); }
        } else if (direct) { cl.game = "game"; launchJoin = cl.Format(); }
        else launchJoin.clear();
    }
    if (dedicatedServer || headless) {
        okay::platform::InitFlags none; none.video = none.audio = none.gamepad = false;   // headless: timers only
        if (!pb->Init(none)) { std::fprintf(stderr, "the window system could not start: %s\n", pb->LastError().c_str()); return 1; }
    } else if (!pb->Init(okay::platform::InitFlags())) {   // video + audio + game controllers
        pb->Log("the window system could not start: " + pb->LastError());
        return 1;
    }
    // Games copy and paste through okay::platform. The memory clipboard stays the default
    // everywhere else (tests, a headless run), so this does not turn okay::platform on.
    static okay::PlatformClipboard s_osClipboard;
    okay::InstallGameClipboard(&s_osClipboard);

    // Resolve where the game files live: <Name>_Data/ beside the exe (the Folder layout), Data/ (the compact
    // layout), or the exe's own folder (the flat layout older builds used), so every build the editor ever made still runs.
    // `--game-dir DIR` (the browser runs a web game it unpacked there): the same lookup, in DIR instead of beside the exe.
    // A project folder (ProjectSettings/project.okayproj, the mobile app's Projects) runs as it is: its files are the game's and
    // it starts on the project's main scene (okayproj::MainScene: the Scene Manager's first ticked scene, else the first in Assets).
    const std::string gameDirArg = pcl.Get("game-dir");
    std::string projectScene;
    const std::string baseDir = [&] {
        std::error_code pec;
        if (!gameDirArg.empty() && std::filesystem::is_directory(std::filesystem::u8path(gameDirArg), pec) &&
            okayproj::HasSettingsFile(std::filesystem::u8path(gameDirArg))) {
            projectScene = okayproj::MainScene(gameDirArg);
            pb->Log("project: " + gameDirArg + (projectScene.empty() ? std::string(" (no scene yet)") : ", scene " + projectScene));
            return (gameDirArg.back() == '/' || gameDirArg.back() == '\\') ? gameDirArg : gameDirArg + "/";
        }
        return okay::buildpipe::FindDataDir(gameDirArg.empty() ? pb->BasePath() : gameDirArg, PlayerExeStem(argv[0]));
    }();
    okay::Paths::SetStreamingAssetsDir(std::filesystem::is_directory(std::filesystem::u8path(baseDir) / "StreamingAssets") ? baseDir + "StreamingAssets/" : std::string());
    // OkayRenderer's precompiled programs (the exporter's ShaderCache folder): read first, never written, so a shipped game
    // compiles none of the programs it carries (docs/rendering/okay_renderer_shaders.md, "Export").
    {
        std::error_code sec;
        const std::filesystem::path sc = std::filesystem::u8path(baseDir) / okay::okr::kProjectShaderCacheFolder;
        if (std::filesystem::is_directory(sc, sec)) {
            okay::okr::SetRuntimeShaderCache(sc.u8string(), true);
            pb->Log("OkayRenderer: precompiled programs from " + sc.u8string());
        }
    }

    // Build settings (written by the editor's Build Settings) live in an optional
    // game.okayconfig beside the exe: window size/title/flags, the scene list (so
    // load_scene_index works) and which scene starts. Sensible defaults if absent.
    struct GameConfig {
        std::string title = "OkaySpace Game";
        std::string version;       // the public version (1.2.0) and the build counter, from the build
        int buildNumber = 0;
        int  width = 960, height = 600;
        bool fullscreen = false, borderless = false, resizable = true, vsync = true;
        bool smoothDt = true;   // even frame steps (Time::SmoothDelta) for movement and cameras
        bool showCursor = true, quitOnEscape = true, showFps = false;
        int  fpsCap = 0;
        float volume = 1.0f;
        bool lockCursor = false, perPixel = false, shadows = true, bloom = false, ssao = false, fxaa = true;
        int cursorMode = 0;          // 0 none, 1 locked, 2 confined
        bool sawCursorMode = false;
        float shadowDistance = 80.0f, shadowSoftness = 2.5f;
        int  shadowCascades = 3, shadowResolution = 2048;
        int  antialias = 1;
        bool gpu = true;   // try the GPU (D3D11/OpenGL) 3D renderer; fall back to software
        bool d3d12 = false; // opt-in: prefer the Direct3D 12 backend (Windows) over D3D11
        std::string startup;
        std::vector<std::string> scenes;
        // Presentation.
        std::string icon;          // window icon PNG (in the Data folder)
        bool runInBackground = true;
        bool fullscreenToggle = true;    // Alt+Enter / F11 switches fullscreen
        bool muteOnFocusLoss = false;
        bool development = false;        // Build Settings > Development build: allows the F1 developer test panel
        bool startMaximized = false;
        int  minWidth = 0, minHeight = 0;
        std::string company = "OkaySpace";
        bool saveToUserDir = true; // saves -> per-user app folder (persistentDataPath)
        std::string splash;        // startup logo PNG (in the Data folder)
        float splashTime = 2.0f;   // seconds the splash shows
        int   splashBg[3] = {12, 12, 16};  // splash background colour
        // Boot splash — the project's branded loading frame, shown immediately on
        // launch (before the renderer/scene are up) so the game never flashes a
        // black window and matches the editor/launcher loading screen.
        std::string bootLogo;      // optional PNG (in the Data folder)
        float bootBgTop[3] = {0.094f, 0.094f, 0.106f};
        float bootBgBot[3] = {0.051f, 0.051f, 0.059f};
        bool  bootAccentOn = false;
        float bootAccent[3] = {0.235f, 0.475f, 0.800f};
        bool  bootBar = true;
        std::string antiCheat;     // "" / off, report, enforce (docs/online/anticheat.md)
        float physicsHz = 50.0f;     // project setting; 50 matches the old fixed step
        bool smoothPhysics = true;
        bool sawPhysics = false;
        okay::buildpipe::ExtraConfig extra;   // Build Settings > Game (docs/editor/build_settings_upgrade.md)
        okay::mobile::Settings mobile;        // Project Settings > Mobile: orientations, safe area, battery, tiers (okay/Platform/MobileSettings.hpp)
    } cfg;
    {
        // Read the whole config and transparently decode it if it was obfuscated at
        // build time (DataPack), so encrypted builds load their settings too.
        std::ifstream cfRaw(baseDir + "game.okayconfig", std::ios::binary);
        std::stringstream cfBuf; cfBuf << cfRaw.rdbuf();
        std::istringstream cf(okay::DataPack::Unpack(cfBuf.str()));
        std::string line;
        while (std::getline(cf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if      (k == "title")      cfg.title = v;
            else if (k == "width")      cfg.width = std::atoi(v.c_str());
            else if (k == "height")     cfg.height = std::atoi(v.c_str());
            else if (k == "fullscreen") cfg.fullscreen = std::atoi(v.c_str()) != 0;
            else if (k == "borderless") cfg.borderless = std::atoi(v.c_str()) != 0;
            else if (k == "resizable")  cfg.resizable = std::atoi(v.c_str()) != 0;
            else if (k == "vsync")      cfg.vsync = std::atoi(v.c_str()) != 0;
            else if (k == "smooth_dt")  cfg.smoothDt = std::atoi(v.c_str()) != 0;
            else if (k == "cursor")     cfg.showCursor = std::atoi(v.c_str()) != 0;
            else if (k == "fps_cap")    cfg.fpsCap = std::atoi(v.c_str());
            else if (k == "quit_on_escape") cfg.quitOnEscape = std::atoi(v.c_str()) != 0;
            else if (k == "volume")     cfg.volume = (float)std::atof(v.c_str());
            else if (k == "show_fps")   cfg.showFps = std::atoi(v.c_str()) != 0;
            else if (k == "development") cfg.development = std::atoi(v.c_str()) != 0;
            else if (k == "lock_cursor") cfg.lockCursor = std::atoi(v.c_str()) != 0;
            else if (k == "cursor_lock") {
                cfg.sawCursorMode = true;
                if (v == "locked" || v == "1") cfg.cursorMode = 1;
                else if (v == "confined" || v == "2") cfg.cursorMode = 2;
                else cfg.cursorMode = 0;
            }
            else if (k == "perpixel")   cfg.perPixel = std::atoi(v.c_str()) != 0;
            else if (k == "shadows")    cfg.shadows = std::atoi(v.c_str()) != 0;
            else if (k == "shadow_distance")   cfg.shadowDistance = (float)std::atof(v.c_str());
            else if (k == "shadow_softness")   cfg.shadowSoftness = (float)std::atof(v.c_str());
            else if (k == "shadow_cascades")   cfg.shadowCascades = std::atoi(v.c_str());
            else if (k == "shadow_resolution") cfg.shadowResolution = std::atoi(v.c_str());
            else if (k == "bloom")      cfg.bloom = std::atoi(v.c_str()) != 0;
            else if (k == "ssao")       cfg.ssao = std::atoi(v.c_str()) != 0;
            else if (k == "fxaa")       cfg.fxaa = std::atoi(v.c_str()) != 0;
            else if (k == "antialias")  cfg.antialias = std::atoi(v.c_str());
            else if (k == "gpu")        cfg.gpu = std::atoi(v.c_str()) != 0;
            else if (k == "d3d12")      cfg.d3d12 = std::atoi(v.c_str()) != 0;
            else if (k == "startup")    cfg.startup = v;
            else if (k == "scene")      cfg.scenes.push_back(v);
            else if (k == "icon")           cfg.icon = v;
            else if (k == "run_background") cfg.runInBackground = std::atoi(v.c_str()) != 0;
            else if (k == "fullscreen_toggle") cfg.fullscreenToggle = std::atoi(v.c_str()) != 0;
            else if (k == "mute_unfocused") cfg.muteOnFocusLoss = std::atoi(v.c_str()) != 0;
            else if (k == "start_maximized")cfg.startMaximized = std::atoi(v.c_str()) != 0;
            else if (k == "min_width")      cfg.minWidth = std::atoi(v.c_str());
            else if (k == "min_height")     cfg.minHeight = std::atoi(v.c_str());
            else if (k == "company")        cfg.company = v;
            else if (k == "version")        cfg.version = v;
            else if (k == "build_number")   cfg.buildNumber = std::atoi(v.c_str());
            else if (k == "save_userdir")   cfg.saveToUserDir = std::atoi(v.c_str()) != 0;
            else if (k == "splash")         cfg.splash = v;
            else if (k == "splash_time")    cfg.splashTime = (float)std::atof(v.c_str());
            else if (k == "splash_bg")      std::sscanf(v.c_str(), "%d,%d,%d", &cfg.splashBg[0], &cfg.splashBg[1], &cfg.splashBg[2]);
            else if (k == "boot_logo")      cfg.bootLogo = v;
            else if (k == "boot_bg_top")    std::sscanf(v.c_str(), "%f %f %f", &cfg.bootBgTop[0], &cfg.bootBgTop[1], &cfg.bootBgTop[2]);
            else if (k == "boot_bg_bot")    std::sscanf(v.c_str(), "%f %f %f", &cfg.bootBgBot[0], &cfg.bootBgBot[1], &cfg.bootBgBot[2]);
            else if (k == "boot_accent")  { std::sscanf(v.c_str(), "%f %f %f", &cfg.bootAccent[0], &cfg.bootAccent[1], &cfg.bootAccent[2]); cfg.bootAccentOn = true; }
            else if (k == "boot_bar")       cfg.bootBar = std::atoi(v.c_str()) != 0;
            else if (k == "anticheat")      cfg.antiCheat = v;
            else if (k == "physics_hz") {
                cfg.physicsHz = (float)std::atof(v.c_str());
                cfg.sawPhysics = true;
            }
            else if (k == "physics_smooth") {
                cfg.smoothPhysics = std::atoi(v.c_str()) != 0;
                cfg.sawPhysics = true;
            }
            else if (k.compare(0, 7, "mobile_") == 0) okay::mobile::ApplySettingLine(cfg.mobile, k, v);   // a mobile build's settings
            else okay::buildpipe::ApplyExtraKey(cfg.extra, k, v);   // time_scale, music_volume, log_level, env ...
        }
    }
    // Environment variables from Build Settings > Game, set before anything below reads the environment.
    for (const auto& kv : cfg.extra.env) {
#if defined(_WIN32)
        _putenv_s(kv.first.c_str(), kv.second.c_str());
#else
        ::setenv(kv.first.c_str(), kv.second.c_str(), 1);
#endif
    }
    okay::mobile::ApplyAtStart(cfg.mobile);   // the orientation allow-list, the permission texts, the safe-area mode (a desktop: no effect)
    // Where the game WRITES saves: a per-user, writable
    // app folder when enabled — so saving works even from a read-only install (e.g.
    // Program Files) and two games never clash. Falls back to beside-the-exe.
    std::string saveDir = baseDir;
    const std::string saveDirArg = pcl.Get("save-dir");   // the browser's per-site save folder: no per-user folder is made
    if (cfg.saveToUserDir && saveDirArg.empty()) {
        const char* org = cfg.company.empty() ? "OkaySpace" : cfg.company.c_str();
        const char* app = cfg.title.empty() ? "Game" : cfg.title.c_str();
        const std::string pref = pb->PrefPath(org, app);
        if (!pref.empty()) saveDir = pref;
    }
#ifdef __EMSCRIPTEN__
    // In the browser the save folder is the one the page keeps in IndexedDB (platform/web/okay_web.js), whatever the
    // build's save setting: any other folder lives only in memory and is gone after a reload.
    {
        const std::string webSaves = okay::web::SaveDirFromEnv(std::getenv("OKAY_WEB_SAVE_DIR"));
        if (!webSaves.empty()) saveDir = webSaves;
        else pb->Log("web: no browser save folder; saves last until the page is closed");
    }
#endif
    // `--save-dir DIR` (the browser's per-site save folder): it wins over the build's setting.
    if (!saveDirArg.empty()) {
        std::error_code sdec;
        std::filesystem::create_directories(std::filesystem::u8path(saveDirArg), sdec);
        saveDir = (saveDirArg.back() == '/' || saveDirArg.back() == '\\') ? saveDirArg : saveDirArg + "/";
    }
    okay::Save::SetBaseDir(saveDir);  // relative SaveData files (save.okaysave, ...) land here
    // Build Settings > Game: how much the game logs, and an optional log file in the save folder.
    if (!cfg.extra.logLevel.empty()) okay::Log::Configure(cfg.extra.logLevel);
    if (!cfg.extra.logFile.empty()) okay::Log::OpenFile(saveDir + cfg.extra.logFile);
    if (!cfg.extra.description.empty()) pb->Log("game: " + cfg.title + " - " + cfg.extra.description);

    // Live Updates (docs/design/live_updates.md, feature map 18.11): OFF unless a content address is set (content.okayconfig beside the game,
    // which Build Game writes from the project's Live Updates settings, or OKAY_CONTENT_URL). With none, nothing below does anything and the
    // game is exactly as before. With one: the start-up guard (a content version the game keeps failing to start with is rolled back), a
    // version downloaded last time is applied before anything loads, then the game looks for each file in the shown content first and in
    // the installed files second, and a background thread looks for newer versions while it runs (applied by Tick, a scene load or a
    // script, by the version's policy). Data and scripts only, never code; a failed or offline check keeps the last good content.
    okaycontent::LiveUpdates& live = okaycontent::LiveUpdates::Global();
    auto unixNow = [] { const std::time_t t = std::time(nullptr); return t > 0 ? static_cast<std::uint64_t>(t) : 0ull; };
    {
        std::string cfgWhy;
        okaycontent::GameContentConfig gcc = okaycontent::ResolveConfig(okaycontent::SlurpFile(baseDir + "content.okayconfig"), okaycontent::RealEnv(), &cfgWhy);
        if (!cfgWhy.empty()) pb->Log("content: " + cfgWhy);
        if (dedicatedServer) gcc.syncAtStart = true;   // a server has no frames to apply in: it takes the newest content before it opens
        okaycontent::LiveUpdates::Options lo;
        lo.contentRoot = saveDir + "content/";
        lo.installRoot = baseDir;
        lo.appVersion = okay::BuildInfo::Version();
        lo.gameVersion = cfg.version;
        lo.validate = okaycontent::ValidateContentFile;
        lo.log = [pb](const std::string& l) { pb->Log(l); };
        lo.applyConfig = [](const std::string& k, const std::string& v) { okay::Cvar* c = okay::Cvars::Find(k); return c && c->Set(v); };
        lo.sleepMs = [](int ms) { okay::thr::SleepMs(ms); };
        lo.backgroundChecks = !dedicatedServer;
        live.Start(gcc, std::move(lo), unixNow());   // the one status line is logged by Start
    }
    // A file of the game: the shown content version first (when there is one), else beside the game.
    auto contentPath = [&baseDir](const std::string& rel) {
        const std::string d = okaycontent::Overlay::Global().Find(rel);
        return d.empty() ? baseDir + rel : d;
    };
    // What the scripts see (okay/Core/LiveUpdates.hpp: LiveUpdate.* / live_update_*), and the versions a multiplayer join reports.
    auto liveNetVersions = [&live, &cfg] {
        okay::NetworkManager::LiveVersions v;
        v.enabled = live.Enabled();
        v.game = cfg.version;
        v.content = live.Version();
        okay::NetworkManager::SetDefaultLiveVersions(v);
    };
    liveNetVersions();
    {
        okay::liveupdates::Hooks& h = okay::liveupdates::Current();
        h.state = [&live] { return std::string(okaycontent::LiveStateName(live.State())); };
        h.progress = [&live] { return live.Progress(); };
        h.version = [&live] { return static_cast<double>(live.Version()); };
        h.pending = [&live] { return static_cast<double>(live.PendingVersion()); };
        h.message = [&live] { return live.Message(); };
        h.checkNow = [&live] { live.CheckNow(); };
        h.setInMatch = [&live](bool m) { live.SetInMatch(m); };
        h.value = [unixNow](const std::string& k, const std::string& fb) { return okaycontent::LiveConfig::Global().Get(k, unixNow(), fb); };
        h.isOn = [unixNow](const std::string& k, bool fb) { return okaycontent::LiveConfig::Global().IsOn(k, unixNow(), fb); };
        // applyNow is set below, once the scene list exists (an apply re-points it at the new version)
    }

    // Register the build's scenes so scripts can load_scene_index / load_next.
    SceneManager::ClearScenes();
    std::vector<std::string> sceneNames;   // build index -> game file name, to re-point the list after a Live Updates apply
    for (const std::string& s : cfg.scenes) {
        const int at = SceneManager::AddScene(contentPath(s));
        if (at >= (int)sceneNames.size()) sceneNames.resize(at + 1);
        sceneNames[at] = s;
    }
    // After a Live Updates apply: the scene list and the multiplayer versions follow the new version; the live config was handed over
    // by the apply. Scenes, graphs, models, textures and sounds that changed are read from the new version at the next scene load.
    auto onLiveApplied = [&](const okaycontent::LiveApplied& a) {
        if (!a.applied) return;
        for (int i = 0; i < (int)sceneNames.size(); ++i) if (!sceneNames[i].empty()) SceneManager::SetScenePath(i, contentPath(sceneNames[i]));
        liveNetVersions();
        const bool more = !a.delta.added.empty() || !a.delta.changed.empty() || !a.delta.removed.empty();
        if (more) pb->Log("content: version " + std::to_string(a.to) + " is shown; changed scenes and assets are read from it at the next scene load");
    };
    okay::liveupdates::Current().applyNow = [&live, &onLiveApplied, unixNow] {
        okaycontent::LiveApplied a;
        const bool ok = live.ApplyNow(unixNow(), &a);
        onLiveApplied(a);
        return ok;
    };
    // A scene load is the "loading screen" moment: a version published for it is applied first, and the scene comes from it.
    okay::Scene::BeforeFileLoad() = [&live, &onLiveApplied, &contentPath, unixNow](const std::string& path) {
        if (!live.Enabled()) return path;
        const std::string name = live.NameOf(path);
        onLiveApplied(live.AtLoad(unixNow()));
        return name.empty() ? path : contentPath(name);
    };

    // Resolve the scene path: CLI arg > config startup > game.okayscene.
    std::string scenePath;
    if (dedicatedServer && !serverOpts.scenePath.empty()) {   // --scene: as given, else beside the game
        scenePath = serverOpts.scenePath;
        if (!std::ifstream(scenePath).good()) scenePath = baseDir + serverOpts.scenePath;
    }
    else if (!dedicatedServer && !launchScene.empty()) scenePath = launchScene;
    else if (!projectScene.empty()) scenePath = projectScene;
    else if (!cfg.startup.empty()) scenePath = contentPath(cfg.startup);
    else scenePath = contentPath("game.okayscene");

    // OkayInput stage 3 and remapping (docs/engine/input_plan.md section 13.2). Set up before the scene loads so the random
    // seed a capture or replay uses is in place for the scene's own start-up.
    okay::PadStreamSession padStream;
    if (!dedicatedServer && !headless) {
        const std::string padCapturePath = !pcl.Get("pad-capture").empty() ? pcl.Get("pad-capture") : std::string(std::getenv("OKAY_PAD_CAPTURE") ? std::getenv("OKAY_PAD_CAPTURE") : "");
        const std::string padReplayPath = !pcl.Get("pad-replay").empty() ? pcl.Get("pad-replay") : std::string(std::getenv("OKAY_PAD_REPLAY") ? std::getenv("OKAY_PAD_REPLAY") : "");
        if (!padReplayPath.empty()) {
            std::string perr;
            if (!padStream.BeginReplay(padReplayPath, &perr)) {
                okay::Log::Error("[input] controller replay: ", perr);
            } else {
                const okay::PadCapture& cap = padStream.Replay().Capture();
                if (cap.hasSeed) okay::Random::Shared().Seed(cap.seed);
                const std::string want = "scene=" + scenePath;
                if (!cap.note.empty() && cap.note != want) okay::Log::Warning("[input] controller replay was captured with '", cap.note, "', this run has '", want, "'");
                okay::Log::Info("[input] replaying ", padReplayPath, ": ", cap.events.size(), " records, ", cap.ConnectCount(), " controller(s), ", cap.endFrame, " frames; real controllers are ignored");
            }
        } else if (!padCapturePath.empty()) {
            const std::uint64_t seed = okay::Random::HashSeed(std::to_string(okay::platform::PerfCounter()) + scenePath);
            okay::Random::Shared().Seed(seed);
            padStream.BeginCapture(padCapturePath, "scene=" + scenePath, seed);
            okay::Log::Info("[input] capturing controllers to ", padCapturePath, " (seed ", seed, ")");
        }
        // The game's own remapping profile (<data>/Assets/input.okayremap), then the player's (OKAY_PAD_REMAP, else
        // <saves>/input.okayremap, else the one the launcher's Controllers page saves for every game: padremap::SharedUserFile).
        std::string rerr;
        std::vector<std::string> rwarn;
        const std::string gameRemap = baseDir + okay::padremap::kProjectRef;
        if (std::ifstream(gameRemap).good()) {
            if (okay::PadRemaps::LoadFile(okay::PadRemaps::Game, gameRemap, &rerr, &rwarn)) okay::Log::Info("[input] remapping profile: ", gameRemap);
            else okay::Log::Error("[input] ", rerr);
        }
        const char* userRemapEnv = std::getenv("OKAY_PAD_REMAP");
        std::string userRemap = userRemapEnv && *userRemapEnv ? std::string(userRemapEnv) : saveDir + okay::padremap::kUserFile;
        if (!(userRemapEnv && *userRemapEnv) && !std::ifstream(userRemap).good()) {
            const std::string shared = okay::padremap::SharedUserFile();
            if (!shared.empty()) userRemap = shared;
        }
        if (std::ifstream(userRemap).good()) {
            if (okay::PadRemaps::LoadFile(okay::PadRemaps::User, userRemap, &rerr, &rwarn)) okay::Log::Info("[input] remapping profile: ", userRemap);
            else okay::Log::Error("[input] ", rerr);
        } else if (userRemapEnv && *userRemapEnv) {
            okay::Log::Error("[input] OKAY_PAD_REMAP: cannot open ", userRemap);
        }
        for (const std::string& w : rwarn) okay::Log::Warning("[input] remapping profile ", w);
    }


    // Persistent prefs (high scores, settings) live in the save folder.
    std::string prefsPath = saveDir + "game.okayprefs";
    Prefs::Load(prefsPath);
#ifdef __EMSCRIPTEN__
    // The desktop writes the prefs when the game closes; a browser tab just goes away, so write them half a second after
    // the last change (and when the page is hidden, through okay_web_flush).
    static okay::web::PendingWrite s_webPrefs(0.5);
    Prefs::AddListener([](const std::string& key) { if (!key.empty()) s_webPrefs.Touch(okay::platform::TicksMs() / 1000.0); });
    g_webFlush = [prefsPath] { if (s_webPrefs.Pending()) { Prefs::Save(prefsPath); s_webPrefs.Done(); } };
#endif
    okay::Accessibility::Load();   // the player's saved accessibility choices (text size, contrast, motion, colour filter)
    okay::DisplaySettings::Restore();   // the player's saved fullscreen, vsync and quality apply on the first frame (the watcher below)
    // What this PC is (CPU, memory, OS, drives, graphics cards) and which quality profile applies: logged as "[hw]" lines and
    // shown on the F3 overlay. OKAY_QUALITY=low|medium|high|auto sets the level for this run. Nothing leaves the machine.
    // Build Settings > Graphics > "Pick quality for this PC on first run" (on by default): a player who never chose a level starts
    // at the automatic pick, saved as "Auto" (round H3).
    okay::hwstartup::Begin({{"game", baseDir}, {"saves", saveDir}}, true, cfg.extra.autoQuality);
    DataAsset::SetBaseDir(baseDir);   // read-only .okaydata assets stay beside the game
    Character::SetAssetBaseDir(baseDir);   // a Character's relative clips file, too
    AntiCheatConfig::SetAssetBaseDir(baseDir);   // a relative anti-cheat rules file (.okayac) is looked for in the data folder
    BehaviorTreeRunner::SetAssetBaseDir(baseDir);   // a Behavior Tree Runner's relative .okaybt
    ItemDatabase::Get().Load(contentPath("items.okayitems"));   // the project's item definitions (shipped by Build Game)
    WeaponBook::Get().Load(contentPath("weapons.okayweapon")); // the project's weapons (shipped by Build Game)
    // The project's strings in every language (shipped by Build Game), and the
    // language to show: the one the player chose before, else the OS language
    // when the game has it, else the table's default.
    if (std::ifstream(contentPath("strings.okayloc")).good()) {
        std::string locErr;
        if (!Localization::LoadTable(contentPath("strings.okayloc"), &locErr)) pb->Log("strings.okayloc: " + locErr);
    }
    {
        std::vector<std::string> osLocales = pb->PreferredLocales();
        // Build Settings > Game > Starting language: tried first, but the language the player chose before still wins.
        if (!cfg.extra.defaultLanguage.empty()) osLocales.insert(osLocales.begin(), cfg.extra.defaultLanguage);
        Localization::LoadSettings(osLocales);
    }

    // Anti-cheat (okayac::DecideStart). Without trusted keys built in: off unless
    // the build (anticheat=) or OKAY_ANTICHEAT turns it on (either only makes it
    // stricter); then the files are checked against Data/manifest.json before
    // anything loads; report logs, enforce refuses. With trusted keys built in
    // (-DOKAY_AC_TRUSTED_KEYS): the game needs a valid trusted manifest to start
    // at all, and its signed mode can't be lowered by editing game.okayconfig.
    // The runtime checks run in the frame loop. (Dedicated servers: not checked.)
    std::string acRoot;
    acRoot = pb->BasePath();
    auto acLog = [&saveDir, pb](const std::string& line) {
        pb->Log(line);
        std::ofstream(saveDir + "anticheat.log", std::ios::app) << line << "\n";
    };
    okayac::StartDecision acStart;
    // What anti-cheat found goes to the backend (docs/sql/anticheat.sql) as one
    // client_check report per run, when the player is signed in.
    bool acReported = false;
    auto acFileReport = [&](const std::string& check, const std::string& detail) {
        if (acReported || (acStart.mode == okayac::Mode::Off && !acStart.result.ran) || !okay::Account::IsLoggedIn()) return;
        acReported = true;
        okayac::backend::Request q;
        if (okayac::backend::FileClientCheck(cfg.title, check, detail, okayac::MachineHash(), q))
            okay::Account::Api(q.path, q.method, q.body, q.header);
    };
    if (!dedicatedServer && !headless) {
        const char* acEnv = std::getenv("OKAY_ANTICHEAT");
        const std::string acScene = launchScene;
        const okayac::TrustedKeySet acTrusted = okayac::TrustedKeys();
        acStart = okayac::DecideStart(std::filesystem::u8path(acRoot), okayac::ParseMode(cfg.antiCheat),
                                      okayac::ParseMode(acEnv ? acEnv : ""), acTrusted, acScene);
        if (acStart.result.ran) {
            acLog("[anti-cheat] " + std::string(okayac::ModeName(acStart.mode)) + ": " + acStart.result.Summary());
            for (const std::string& n : acStart.result.notes) acLog("[anti-cheat] note: " + n);
            for (const std::string& p : acStart.result.problems) acLog("[anti-cheat] problem: " + p);
            if (!acStart.result.ok) {
                std::string all;
                for (const std::string& p : acStart.result.problems) all += p + "\n";
                acFileReport("integrity", all);
            }
        }
        if (!acStart.allow) {
            pb->ShowErrorBox(cfg.title, acStart.message);
            pb->Shutdown();
            return 1;
        }
    }
    const okayac::Mode acMode = acStart.mode;
    okayac::Integrity& acManifest = acStart.manifest;
    const bool acHaveManifest = !acManifest.files.empty();

    Scene scene("Game");
    if (cfg.sawPhysics) okay::Scene::SetProjectPhysicsRate(cfg.physicsHz, cfg.smoothPhysics);
    scene.UseFixedStepPhysics(true);   // same physics at any frame rate, drawn smoothly
    std::string err;
    // Development build: write <game>.log (see shared/DevLog.hpp). Release builds write nothing.
    const bool devPanels = cfg.development || (std::getenv("OKAY_DEV") && std::getenv("OKAY_DEV")[0] && std::getenv("OKAY_DEV")[0] != '0');
    okay::devlog::Start(devPanels, okay::devlog::LogPathFor(argv[0], baseDir), saveDir + "game.log",
                        cfg.title, cfg.version.empty() ? std::string() : cfg.version + " (build " + std::to_string(cfg.buildNumber) + ")", scenePath);
    okay::devlog::HitchWatch hitchWatch;
    {   // The editor writes a sprite's asset id. The player resolves it from the same folder.
        static okay::AssetDatabase* index = new okay::AssetDatabase();
        okay::ScanOptions opt;
        opt.createMetas = false;
        opt.indexUnmetaed = true;
        opt.detectMoves = false;
        opt.verifyHashes = false;
        opt.buildDependencies = false;
        opt.logWarnings = false;
        index->Scan(baseDir, opt);
        okay::SetSceneAssetIndex(index);
    }
    if (!SceneSerializer::LoadFromFile(scene, scenePath, &err)) {
        pb->Log("Could not load " + scenePath + ": " + err);
        okay::Log::Error("[scene] could not load '", scenePath, "': ", err);
        // Keep running with an empty scene rather than failing outright.
    } else {
        okay::Log::Info("[scene] loaded '", scenePath, "'");
    }
    if (dedicatedServer) {   // headless: run the scene as the server until stopped
        std::printf("[server] scene %s\n", scenePath.c_str());
        if (serverOpts.game.empty())   // what the server browser shows as the game
            serverOpts.game = !cfg.title.empty() && cfg.title != "OkaySpace Game" ? cfg.title : scene.Name();
        scene.interpolatePhysics = false;   // nothing is drawn; snapshots send the real physics poses
        const int rc = okay::RunDedicatedServer(scene, serverOpts);
        if (rc == 0) live.MarkGood();   // the server ran and stopped cleanly: its content version is trusted (start-up guard)
        okay::Scene::BeforeFileLoad() = nullptr;
        okay::liveupdates::Current() = okay::liveupdates::Hooks();
        live.Stop();
        Prefs::Save(prefsPath);
        pb->Shutdown();
        return rc;
    }
    {   // A scene without a camera would render nothing: add one.
        bool made = false;
        okay::EnsureSceneCamera(scene, okay::SceneLooks2D(scene), &made);
        if (made) pb->Log("Scene has no camera; added a Main Camera.");
    }
    // Multiplayer: a signed-in OkaySpace player presents their account when joining
    // (servers started with --auth only let signed-in accounts in).
    for (const auto& up : scene.Objects())
        if (auto* nm = up ? up->GetComponent<okay::NetworkManager>() : nullptr)
            if (nm->AuthToken().empty() && okay::Account::IsLoggedIn()) nm->SetAuthToken(okay::Account::Token());
    if (okay::Account::IsLoggedIn())   // also for networks scripts create later
        okay::NetworkManager::SetDefaultIdentity(okay::Account::Token(), okay::Account::Username());
    // Bans (docs/online/anticheat.md "Bans: account, address, device"): this machine's device id for THIS game (salted with the
    // game's title, so two games' ids can't be linked), sent only inside a sealed join and to the ticket service. Salted
    // one-way hashes only: the raw machine id, disk serial and CPU name never leave okayac::DeviceId.
    const std::string deviceSalt = !cfg.title.empty() && cfg.title != "OkaySpace Game" ? cfg.title : scene.Name();
    okay::NetworkManager::SetDefaultDeviceId(okayac::MachineDeviceId(deviceSalt));
    {   // Session tickets (docs/online/anticheat.md "Joining a server that needs a ticket"): with okay_tickets.cfg next to the game, every join
        // (the launcher's --join, a reconnect, a script's net_join) first gets a ticket from the ticket service and never goes out without
        // one when the file says `mode required`. No file = no gate: joins behave as before.
        okayac::ticket::Config tcfg = okayac::ticket::LoadConfig((std::filesystem::u8path(baseDir) / okayac::ticket::kConfigName).u8string());
        if (tcfg.mode != okayac::ticket::Mode::Off) {
            okayac::ticket::Hooks th;
            th.hwHash = [] { return okayac::MachineHash(); };
            th.deviceId = [deviceSalt] { return okayac::MachineDeviceId(deviceSalt); };
            th.onBanned = [pb] { pb->Log("Not joining: this account or machine has an anti-cheat ban. The launcher shows the details and how to appeal."); };
            okayac::ticket::InstallJoinGate(tcfg, th);
            pb->Log(std::string("Session tickets: ") + okayac::ticket::ModeName(tcfg.mode) + (tcfg.badLine ? " (some lines of okay_tickets.cfg were not understood)" : ""));
        }
    }
    if (!launchJoin.empty()) {
        pb->Log("Joining " + launchJoin);
        okay::NetworkManager::SetLaunchJoin(launchJoin);
    }

    if (headless) {   // RunOptions::headless (the mobile app's checks, tests): the scene, scripts and physics, no window or sound
        okay::GameLoop::Options hlo;
        hlo.maxDelta = 0.1f;
        hlo.smoothDelta = false;   // the steps are exact already
        if (cfg.extra.maxFixedSteps > 0) hlo.maxFixedSteps = cfg.extra.maxFixedSteps;
        okay::GameLoop hloop(hlo);
        hloop.OnUpdate = [&scene](float dt) { scene.Update(dt); };
        hloop.BeginSession();
        if (cfg.extra.timeScale != 1.0f) okay::Time::SetTimeScale(cfg.extra.timeScale);
        okay::consolehost::RegisterStandard();
        runState.consoleAllowed = true;   // nothing is drawn; the console's commands still run through okay::Console
        scene.Start();
        const float step = opts->frameSeconds > 0.0f ? opts->frameSeconds : 1.0f / 60.0f;
        for (std::uint64_t n = 1;; ++n) {
            okay::Prof().enabled = true;   // the systems' milliseconds are part of every frame's numbers
            okay::Prof().BeginFrame();
            const std::uint64_t t0 = okay::platform::PerfCounter();
            onLiveApplied(live.Tick(step, unixNow()));
            const bool more = hloop.BeginFrame((double)step);
            okay::textures::Pump();
            okay::Prof().EndFrame((okay::platform::PerfCounter() - t0) * 1000.0 / (double)okay::platform::PerfFrequency());
            okay::player::FrameStats& st = runState.last;
            st.frame = n;
            st.dt = step;
            st.overlayLines = okay::FrameOverlay::Lines(hloop);
            st.systems.clear();
            for (const okay::SystemCost::Row& r : okay::SystemCost::Rows(okay::Prof())) st.systems.push_back({r.name, r.avgMs, r.peakMs});
            runState.errors.NextFrame();
            const bool keep = !opts->onFrame || opts->onFrame(st);
            if (!more || !keep || (opts->frames > 0 && n >= (std::uint64_t)opts->frames)) break;
        }
        okay::devlog::Stop();
        Prefs::Save(prefsPath);
        okay::Scene::BeforeFileLoad() = nullptr;
        okay::liveupdates::Current() = okay::liveupdates::Hooks();
        live.Stop();
        pb->Shutdown();
        return 0;
    }

    okay::platform::WindowDesc wd;
    wd.highDpi = true;
    wd.resizable = cfg.resizable;
#ifdef __EMSCRIPTEN__
    wd.resizable = true;   // the page sizes the canvas (platform/web/shell.html); the web backend follows its CSS size
#endif
    wd.fullscreen = cfg.fullscreen;
    wd.borderless = cfg.borderless;
    wd.maximized = cfg.startMaximized && cfg.resizable && !cfg.fullscreen;
    wd.hidden = false;
#if !defined(__EMSCRIPTEN__)
    // Create hidden so the game never flashes a black window during renderer /
    // GPU setup; we draw the boot splash then reveal it (see below).
    wd.hidden = !cfg.fullscreen;
#endif
    if (!cfg.showCursor) pb->ShowCursor(false);
    std::string title = !cfg.title.empty() ? cfg.title : scene.Name();
    wd.title = title;
    // A zero or negative size in the config would make every backend refuse the window.
    cfg.width  = okay::platform::ValidWindowExtent(cfg.width, 960);
    cfg.height = okay::platform::ValidWindowExtent(cfg.height, 600);
    wd.width = cfg.width; wd.height = cfg.height;
#if !defined(__EMSCRIPTEN__) && defined(OKAY_HAVE_OKAYUI)
    // The 2D painter is OpenGL when OpenGL will draw the 3D frame: the renderer's context then shares textures with the painter's
    // and the frame reaches the screen with no read-back (docs/rendering/rhi.md, "Presentation"). Build Settings > 3D renderer:
    // 1 = Direct3D 11 only, 2 = OpenGL only, 3 = software. On Windows Direct3D 11 draws first, so there only "OpenGL only" asks for it.
    // OKAY_OWN_PAINTER=software keeps the software painter.
#if defined(_WIN32)
    const bool glPainterWanted = cfg.gpu && cfg.extra.renderer == 2;
    // Direct3D 11 draws the 3D (any choice but "OpenGL only" and "software"): the Direct3D 11 painter, whose device the renderer
    // shares, so the frame is drawn straight into a painter texture and presented through a flip-model swap chain (no read-back).
    // The window then carries no GL pixel format. OKAY_OWN_PAINTER=opengl or software keeps those painters.
    const bool d3dPainterWanted = cfg.gpu && cfg.extra.renderer != 2 && cfg.extra.renderer != 3 && okay::pb::WindowsWantD3D11Painter(pb);
#else
    const bool glPainterWanted = cfg.gpu && cfg.extra.renderer != 1 && cfg.extra.renderer != 3;
#endif
    wd.opengl = glPainterWanted && okay::pb::OwnWindowsWantGL(pb);
#endif
    std::unique_ptr<okay::platform::Window> windowOwner = pb->MakeWindow(wd);
    okay::platform::Window* window = windowOwner.get();
    if (!window) {   // the main loop reads the window every frame: stop here with a message, not a crash
        pb->Log("could not create the game window: " + pb->LastError());
        pb->Shutdown();
        return 1;
    }
    if (window && cfg.minWidth > 0 && cfg.minHeight > 0)
        window->SetMinimumSize(cfg.minWidth, cfg.minHeight);
    // Window/taskbar icon: load the PNG and apply it.
    if (window && !cfg.icon.empty()) {
        okay::Image ico;
        if (ico.Load(cfg.icon) || ico.Load(baseDir + cfg.icon))
            window->SetIcon((const uint8_t*)ico.Data(), ico.Width(), ico.Height());
    }
    // Monitors and the saved display choice, through okay::platform on either backend.
    auto applyDisplay = [&]() {
        if (window) okay::platformdisplay::Apply(window, okay::DisplaySettings::CurrentApply());
    };
    if (window) {
        okay::DisplaySettings::SetMonitors(okay::platformdisplay::ListMonitors(pb));
        okay::DisplaySettings::ResolveSaved();
    }
    applyDisplay();
    // The 2D drawing goes through okay::platform::Painter: on the desktop the software painter (okayui/soft), which draws
    // into a frame buffer on the CPU and hands it to the window; on the web the OpenGL painter on the canvas's WebGL 2
    // context (docs/platform/platform_layer.md).
    std::unique_ptr<okay::platform::Painter> painterOwner;
    if (window) {
        okay::platform::PainterDesc pd;
        pd.vsync = cfg.vsync;
        std::string perr;
#if defined(__EMSCRIPTEN__)
        painterOwner = okay::platform::CreateGLPainter(*window, *pb, pd, &perr);
#elif defined(OKAY_HAVE_OKAYUI)
#if defined(_WIN32)
        if (d3dPainterWanted) {   // the software painter below when it cannot start (the reason is logged)
            painterOwner = okay::platform::CreateD3D11Painter(*window, pd, &perr);
            if (!painterOwner) pb->Log("Direct3D 11 painter could not start (" + perr + "); using the software painter");
            perr.clear();
        }
#endif
        if (wd.opengl) painterOwner = okay::pb::MakeOwnPainter(*window, pd);   // OpenGL, else the software painter (the reason is logged)
        if (!painterOwner) painterOwner = OkayUI::soft::CreateWindowPainter(*window, pd, &perr);
#else
        perr = "this build has no software painter (OkayUI is not part of it)";
#endif
        if (!painterOwner) {
            pb->Log(std::string("no 2D painter for backend '") + pb->Name() + "': " + perr);
            windowOwner.reset();
            pb->Shutdown();
            return 2;
        }
        painterOwner->SetBaseDir(baseDir);
        pb->Log(std::string("2D painter: ") + painterOwner->Name());
    }
    okay::platform::Painter* renderer = painterOwner.get();

    // ---- Boot splash: the project's branded loading frame, shown immediately so
    // the game doesn't flash a black window while the renderer / GPU / scene set
    // up. Matches the editor/launcher loading screen. Reveal the window on it.
    ui2d::Tex bootTex = nullptr;
    if (renderer && window) {
        okay::SplashStyle st;
        if (cfg.bootAccentOn) { st.ar = cfg.bootAccent[0]; st.ag = cfg.bootAccent[1]; st.ab = cfg.bootAccent[2]; }
        auto C = [](const float* c) -> ui2d::RGBA {
            auto u = [](float v){ return (std::uint8_t)((!(v > 0) ? 0 : v > 1 ? 1 : v) * 255.0f + 0.5f); };   // nan counts as 0 (a nan cast is undefined)
            return ui2d::RGBA{u(c[0]), u(c[1]), u(c[2]), 255}; };
        st.bgTop = C(cfg.bootBgTop); st.bgBottom = C(cfg.bootBgBot); st.showProgress = cfg.bootBar;
        if (!cfg.bootLogo.empty()) {
            okay::Image img;
            if (img.Load(cfg.bootLogo) || img.Load(baseDir + cfg.bootLogo)) {
                okay::platform::TextureDesc td;
                td.width = img.Width(); td.height = img.Height();
                bootTex = renderer->CreateTexture(td, (const std::uint8_t*)img.Data());
            }
        }
        st.logo = bootTex;
        int bw = cfg.width, bh = cfg.height; renderer->OutputSize(&bw, &bh);
        okay::DrawSplashStyled(renderer, bw, bh, st);
#if !defined(__EMSCRIPTEN__)
        window->Show(); window->Raise();
        okay::DrawSplashStyled(renderer, bw, bh, st);
#endif
    }

    // Apply the build's graphics/quality settings to the renderer + cursor.
    PerPixelLighting() = cfg.perPixel;
    ShadowsEnabled()   = cfg.shadows;
    ShadowDistance()   = cfg.shadowDistance;
    ShadowSoftness()   = cfg.shadowSoftness;
    ShadowCascades()   = cfg.shadowCascades;
    ShadowMapResolution() = cfg.shadowResolution;
    BloomEnabled()     = cfg.bloom;
    okay::ParticleSystem::GlobalCap() = cfg.extra.particleCap;   // Build Settings > Graphics > Particle limit
    if (cfg.extra.gamepadDeadzone != 0.18f)   // Build Settings > Audio & Input > Gamepad dead zone (every player's sticks)
        for (int gp = 0; gp < okay::Input::kMaxGamepads; ++gp) {
            okay::Input::GamepadSettings(gp).left.deadZone = cfg.extra.gamepadDeadzone;
            okay::Input::GamepadSettings(gp).right.deadZone = cfg.extra.gamepadDeadzone;
        }
    SSAOEnabled()      = cfg.ssao;
    FXAAEnabled()      = cfg.fxaa;
    if (!cfg.sawCursorMode && cfg.lockCursor) cfg.cursorMode = 1;
    if (cfg.cursorMode == 1) Cursor::Capture(true);
    else if (cfg.cursorMode == 2) { Cursor::SetLock(Cursor::LockMode::Confined); Cursor::SetVisible(true); }
    pb->StartTextInput();   // deliver text-input events for UI input fields

    // Optional GPU 3D renderer — the same hardware path the editor's Scene view uses,
    // now shipped with the game. Picks the best backend for this machine (Direct3D 11
    // on Windows, OpenGL elsewhere); each renders the scene to an offscreen target and
    // reads back RGBA8, a drop-in for the software rasterizer. If a GPU backend can't
    // be created (or a frame fails repeatedly), the player silently uses software, so
    // a build never fails to display 3D. Toggle in Build Game > GPU renderer.
    okay::GLRenderer*    glRenderer = nullptr;   // OpenGL backend (any platform)
#if defined(_WIN32)
    okay::D3D11Renderer* d3dRenderer = nullptr;  // Direct3D 11 backend (Windows)
    okay::D3D12Renderer* d3d12Renderer = nullptr;// Direct3D 12 backend (Windows, opt-in)
#endif
    std::unique_ptr<okay::platform::Window> glWindow;   // hidden context window for the GL path
    bool                 glCtx = false;                 // its GL context exists
    bool                 glShared = false;              // it shares textures with the painter's: the frame needs no read-back
    bool                 d3dShared = false;             // the Direct3D 11 renderer is on the Direct3D 11 painter's device: no read-back either
    bool                 glReady = false, d3dReady = false, d3d12Ready = false;
    okay::rhi::Caps      glCaps;                         // the GL context's caps once it started (okay::hw)
#ifndef __EMSCRIPTEN__
    // Build Settings > Graphics > 3D renderer: 1 = only Direct3D 11, 2 = only OpenGL, 3 = software only. Whatever is
    // chosen and cannot start falls back to software, as before.
    const int rendererChoice = cfg.extra.renderer;
    if (rendererChoice == 3) cfg.gpu = false;
    if (cfg.gpu) {
#if defined(_WIN32)
        // Opt-in Direct3D 12 backend, preferred when enabled; otherwise D3D11.
        if (cfg.d3d12 && rendererChoice != 2) {
            d3d12Renderer = new okay::D3D12Renderer();
            if (d3d12Renderer->Init()) d3d12Ready = true;
            else { delete d3d12Renderer; d3d12Renderer = nullptr; }
        }
        if (rendererChoice != 2) {
            d3dRenderer = new okay::D3D11Renderer();
            // On the Direct3D 11 painter's device when there is one (the frame then goes straight into a painter texture), else its
            // own isolated device and the read-back path, as before.
            void* painterDevice = renderer ? renderer->D3D11Device() : nullptr;
            if (painterDevice && d3dRenderer->InitShared(painterDevice)) { d3dReady = true; d3dShared = true; }
            else if (d3dRenderer->Init()) d3dReady = true;
            else { delete d3dRenderer; d3dRenderer = nullptr; }
        }
#endif
        // A 3.2 compatibility context: core FBOs/MSAA + our #version 120 shaders
        // (GLAttributes' defaults: 3.2, compatibility profile, 24-bit depth).
        okay::platform::WindowDesc gd;
        gd.title = "okay-gl"; gd.x = 0; gd.y = 0; gd.width = 16; gd.height = 16;
        gd.resizable = false; gd.opengl = true; gd.hidden = true;
        if (rendererChoice != 1) glWindow = pb->MakeWindow(gd);   // "Direct3D 11 only" never starts OpenGL
        if (glWindow) {
            okay::platform::GLAttributes ga;   // shares with the OpenGL painter's context when there is one; else isolated, as before
            ga.shareWith = renderer ? renderer->GLShareWindow() : nullptr;
            glShared = ga.shareWith && glWindow->CreateGLContext(ga);
            if (!glShared) { ga.shareWith = nullptr; glCtx = glWindow->CreateGLContext(ga); }
            else glCtx = true;
            if (glCtx) {   // CreateGLContext also made it current
                if (okay::GLRenderer::LoadGL([](const char* n) -> void* { return okay::platform::Default()->GLProcAddress(n); })) {
                    glRenderer = new okay::GLRenderer();
                    glReady = true;
                    glCaps = okay::rhi::QueryOpenGLCaps();   // GL_RENDERER / GL_VERSION / limits, for okay::hw (the context is current here)
                }
                pb->ReleaseCurrent();
            }
        }
    }
#endif
    // OkayRenderer (docs/rendering/okay_renderer.md): set OKAY_RENDERER=auto|d3d11|d3d12|vulkan|gl|software (or
    // --renderer <name>) and the 3D frame goes through it first: its own device (bgfx) chosen for this machine, the software
    // renderer if that cannot start. Without it the renderers above draw, as before (stage 1: OkayRenderer does not draw
    // everything they do yet). It reads pixels back, so the no-read-back paths are off while it runs.
    if (!pcl.Get("renderer").empty()) {
#if defined(_WIN32)
        _putenv_s("OKAY_RENDERER", pcl.Get("renderer").c_str());
#else
        setenv("OKAY_RENDERER", pcl.Get("renderer").c_str(), 1);
#endif
    }
    okay::okr::OkayRenderer* okRenderer = nullptr;
    // OKAY_RENDERER_DIRECT=1 (Windows, Direct3D 11 painter; a trial, off by default until the owner has checked it): OkayRenderer
    // starts on the painter's Direct3D 11 device and draws the 3D frame straight into the painter's texture, no read-back.
    bool okDirect = false;
    {
        const okay::platform::GLCurrent prevGL = pb->CurrentGL();
        pb->ReleaseCurrent();                         // bgfx's OpenGL context and ours never current together
        okay::okr::DeviceOptions okHost;
#if defined(_WIN32)
        if (const char* e = std::getenv("OKAY_RENDERER_DIRECT"); e && e[0] == '1' && renderer && renderer->D3D11Device()) {
            okHost.sharedDevice = renderer->D3D11Device();   // only ever handed to bgfx's Direct3D 11
            okHost.sharedFor = okay::okr::Backend::Direct3D11;
            okDirect = true;
        }
#endif
        okRenderer = okay::okr::FromEnvironment(okHost);
        if (!okRenderer || !okRenderer->GetDevice() || okRenderer->ActiveBackend() != okay::okr::Backend::Direct3D11) okDirect = false;
        if (okDirect) pb->Log("OKAY_RENDERER_DIRECT=1: OkayRenderer draws the 3D frame straight into the painter's texture.");
        pb->RestoreGL(prevGL);
        if (okRenderer) {
            pb->Log(okRenderer->GetChoice().Summary().c_str());
            if (okRenderer->Draws()) {   // it reads its frame back: the old renderers' no-read-back paths are not used
                glShared = false;
                d3dShared = false;
            } else {
                pb->Log("OkayRenderer has nothing to draw with (it always has its software backend: this is a bug).");
            }
        }
    }
#ifndef __EMSCRIPTEN__
    {   // The renderer that will draw (the same order as the frame loop: D3D12, D3D11, OpenGL, else software), for okay::hw.
        okay::rhi::Caps used;   // default: Software
#if defined(_WIN32)
        if (d3d12Ready) { used.backend = okay::rhi::Backend::D3D12; used.deviceName = "Direct3D 12"; used.floatRenderTargets = used.depthTextures = true; }
        else if (d3dReady) used = okay::rhi::QueryD3D11Caps(d3dRenderer->DeviceForPresent());
        else
#endif
        if (glReady) used = glCaps;
        okay::hwstartup::NoteRenderer(okay::rhi::ToHardwareInfo(used));
    }
#endif
    // Reused scratch buffer for GPU downscale/readback (mirrors the editor's path).
    std::vector<std::uint32_t> mesh3DGpu;
    int gpuFails = 0;   // self-heal: after repeated GPU failures, fall back for good

    okay::platform::AudioSpec want, have;
    want.freq = cfg.extra.sampleRate > 0 ? cfg.extra.sampleRate : 44100;   // Build Settings > Audio & Input > Sound quality
     want.format = okay::platform::SampleFormat::F32; want.channels = 2; want.frames = 1024;
    want.allowChange = true;
    // Float output at whatever rate and channel count the device gives us.
    std::unique_ptr<okay::platform::AudioDevice> audioDev;
    if (okay::platform::Backend* pb = okay::platform::Default()) audioDev = pb->OpenAudio(want, false, nullptr, &have);
    if (audioDev) { AudioMixer::sampleRate = have.freq; audioDev->Pause(false); }
    AudioFeed audioFeed;   // tops the device queue up each frame (shared with the editor's Play mode)
    AudioMixer::masterVolume = cfg.volume;   // global mix scale from build settings
    AudioMixer::groupVolume[(int)AudioGroup::Music] = cfg.extra.musicVolume;   // Build Settings > Game: starting group volumes
    AudioMixer::groupVolume[(int)AudioGroup::SFX] = cfg.extra.sfxVolume;
    AudioMixer::LoadSettings();   // the player's own volume settings win over it
    okay::InputRuntime::UseProjectAsset(baseDir);   // the game's own input asset (<data>/Assets/input.okayinput, shipped by the export), else the default one
    InputActions::Load();   // the player's own control bindings

    // baseDir (resolved above) is where the game files live, for relative paths.
    // The UI pass draws through one batcher for the whole run: it keeps the UI atlas
    // (fonts + images) and its vertex buffers between frames.
    ui2d::BatchPainter uiBatch(*renderer, [&baseDir](const std::string& path, Image& out) {
        { const std::string c = okaycontent::Overlay::Global().Find(path); if (!c.empty() && out.Load(c)) return true; }   // downloaded content first
        return out.Load(path) || out.Load(baseDir + path);
    });
    // Z-buffered 3D: meshes are rasterized into this texture each frame so
    // overlapping faces occlude correctly, then blitted under the 2D/UI layers.
    Raster mesh3D;
    ui2d::Tex mesh3DTex = nullptr;
    int mesh3DW = 0, mesh3DH = 0;

    // Load the audio files (WAV, OGG, MP3) AudioSources name, resampled to the mix rate.
    LoadSceneAudio(scene, baseDir, AudioMixer::sampleRate);

    // Load any .OBJ models referenced by MeshRenderers (resolve next to the exe).
    for (const auto& up : scene.Objects()) {
        auto* mr = up->GetComponent<MeshRenderer>();
        if (!mr || mr->meshPath.empty()) continue;
        bool ok = false;
        Mesh m;
        { const std::string c = okaycontent::Overlay::Global().Find(mr->meshPath); if (!c.empty()) m = Mesh::LoadOBJ(c, &ok); }   // downloaded content first
        if (!ok || m.vertices.empty()) m = Mesh::LoadOBJ(mr->meshPath, &ok);
        if (!ok || m.vertices.empty()) m = Mesh::LoadOBJ(baseDir + mr->meshPath, &ok);
        if (ok && !m.vertices.empty()) mr->mesh = m;
    }

    // One frame driver for the run (okay/Core/GameLoop.hpp). It does what this loop used to do by hand,
    // in the same order: clamp the frame time to 0.1 s (a window drag or an alt-tab is not a giant
    // step), even it out when smoothDt (and snap to the display's refresh periods with vsync),
    // Time::Step, the scene's Update, and the quit check. docs/engine/loop_and_time.md ("Adopting GameLoop in
    // the player and the editor") and test_loop_player_style pin that the Time values are identical.
    // On top of that it ticks the Clock channels ("ui", "game", "cinematic"), keeps frame statistics
    // (loop.Stats()) and runs OnFixedUpdate steps for anything that registers one.
    bool loopTick = true;   // false while the window is unfocused and Run In Background is off: no scene update
    float loopRefreshHz = 0.0f;
    okay::GameLoop::Options loopOpt;
    loopOpt.maxDelta = 0.1f;
    loopOpt.smoothDelta = cfg.smoothDt;
    if (cfg.extra.maxFixedSteps > 0) loopOpt.maxFixedSteps = cfg.extra.maxFixedSteps;   // Build Settings > Game > Most physics steps per frame
    okay::GameLoop loop(loopOpt);
    loop.OnUpdate = [&](float dt) { if (loopTick) scene.Update(dt); };
    // A new session: no stale pause or quit from a prior scene, and the time scale back to 1 (Game::Reset
    // kept a scale a script had left, so a scene loaded after one that froze the game started frozen).
    loop.BeginSession();
    if (cfg.extra.timeScale != 1.0f) okay::Time::SetTimeScale(cfg.extra.timeScale);   // Build Settings > Game > Game speed
    // The console (okay/Core/ConsoleHost.hpp): the standard cvars start at this run's settings, then `--cvar NAME=VALUE`.
    // The ` key opens it in development builds, with --console or OKAY_CONSOLE=1; shipped games keep it closed.
    okay::consolehost::RegisterStandard();
    okay::Cvar& showFpsVar = okay::Cvars::Bool("debug.show_fps", false);
    if (cfg.showFps) showFpsVar.SetBool(true);
    okay::LoopConsole loopCmds(loop);
    const bool consoleAllowed = okay::consolehost::PlayerConsoleAllowed(devPanels, pcl.GetBool("console"), std::getenv("OKAY_CONSOLE"));
    for (const std::string& w : okay::consolehost::ApplyCvarArgs(pcl, consoleAllowed)) std::fprintf(stderr, "warning: %s\n", w.c_str());   // shipped games: ignored
    live.ApplyConfigNow(unixNow());   // the live config again, now that the standard cvars exist (`--cvar` above still wins until a value changes)
    runState.consoleAllowed = consoleAllowed;   // ToggleConsole() (a touch button) opens it only where ` would
    bool& consoleOpen = runState.consoleOpen;   // the ` key and okay::player::ToggleConsole() share it
    consoleOpen = false;
    okay::ConsoleInput consoleLine;
    scene.Start();

    // Open every connected game controller (up to Input::kMaxGamepads, one per player).
    okay::PadSet pads;
    if (!padStream.Replaying()) pads.OpenAll();   // a replay plays only the captured controllers
    std::uint64_t padStreamLastMs = okay::platform::TicksMs(), padStreamFlushMs = padStreamLastMs;

    bool running = true;
#ifdef OKAY_HAVE_OKAYUI
    bool g_testUI = false;            // F1 toggles the OkayUI "Test UI" overlay (development builds only)
    if (std::getenv("OKAY_TESTUI")) g_testUI = true;   // dev screenshot hook
    // Safe-area insets (fractions of the screen: "left,top,right,bottom") for UI Safe
    // Area containers, from the platform / a launcher, or to test a phone layout.
    if (const char* si = std::getenv("OKAY_SAFE_INSETS")) {
        auto& f = okay::UISafeInsets();
        std::sscanf(si, "%f,%f,%f,%f", &f.left, &f.top, &f.right, &f.bottom);
    }
    // F3 (or okay::player::CycleOverlay from a touch button): the OkayUI performance HUD, then its second page, the
    // milliseconds per system (physics, scripts, animation, ...), then off.
    okay::player::SetOverlay(okay::player::Overlay::Off);
    char g_uiText[32] = {0}; bool g_uiBack = false;
    float g_uiWheel = 0.0f;           // mouse-wheel delta routed to OkayUI this frame
    // Let game scripts draw OkayUI via the ui_* builtins.
    static okay::OkayUIScriptBridge g_uiBridge;
    g_uiBridge.painter = renderer;    // dialogue portraits as textures
    // OkayUI's frame through the painter.
    std::unique_ptr<OkayUI::soft::FrameDrawer> uiFrame(new OkayUI::soft::FrameDrawer(*renderer));
    okay::SetScriptUI(&g_uiBridge);
#endif
    // Rich presence + the launcher link (okay/Platform/GameIpc.hpp): once a second,
    // tell the launcher what we're doing and how friends can join; pick up joins
    // it asks for (an invite accepted while we run). Shift+Tab asks it to open the
    // invite-friends window, like the Steam overlay.
#if !defined(__EMSCRIPTEN__)
    const std::string lanAddr = okay::LocalNetworkAddress();
    const std::string gameTitle = !cfg.title.empty() && cfg.title != "OkaySpace Game" ? cfg.title : scene.Name();
    okay::ServerBrowser::Shared().SetGame(gameTitle);   // the server browser lists this game's servers
    if (std::getenv("OKAY_BROWSER_DEMO")) okay::ServerBrowser::Shared().windowOpen = true;   // dev screenshot hook
    if (std::getenv("OKAY_MM_DEMO")) {   // dev screenshot hook: a queue that keeps searching
        struct DemoQueue : okay::Matchmaker::Backend {
            bool Join(const okay::MatchRequest&, std::string& t, std::string&) override { t = "demo"; return true; }
            bool Poll(const std::string&, okay::Matchmaker::PollResult& o, std::string&) override { o.status = "searching"; o.searching = 7; return true; }
            void Leave(const std::string&) override {}
            bool HostReady(const std::string&, const std::string&) override { return true; }
        };
        okay::Matchmaker::Shared().SetBackend(std::make_shared<DemoQueue>());
        okay::MatchRequest r; r.mode = "ranked"; r.players = 4;
        okay::Matchmaker::Shared().Start(r);
    }
    std::uint32_t presenceAt = 0, presenceWritten = 0;
    std::string presenceLast;
    const std::string presenceGameVersion = okay::buildpipe::ManifestVersionNear(baseDir, scenePath);   // the game's version (build.json), for the join link
    std::map<std::string, std::uint32_t> playedWith;   // who we've logged this run (key -> when)
    auto pumpPresence = [&]() {
        const std::uint32_t now = okay::platform::TicksMs32();
        if (now - presenceAt < 1000) return;
        presenceAt = now;
        okay::NetworkManager* nm = scene.FindObjectOfType<okay::NetworkManager>();
        if (nm) {
            if (nm->gameId.empty()) nm->gameId = gameTitle;
            if (nm->mapName.empty()) nm->mapName = scene.Name();
        }
        std::string link;
        if (okay::GameIpc::TakeJoin(link)) {   // the launcher: "join this now" (or "find me a match")
            okay::MatchRequest mr;
            if (ParseMatchLink(link, mr)) { pb->Log("Launcher asked to find a match (" + std::to_string(mr.players) + " players)"); okay::Matchmaker::Shared().Start(mr); }
            else {
                pb->Log("Launcher asked to join " + link);
                if (nm) nm->JoinByLink(link); else okay::NetworkManager::SetLaunchJoin(link);
            }
        }
        if (!launchFindMatch.empty() && now > 1500) {   // --find-match: start once the game is up
            okay::MatchRequest mr;
            if (ParseMatchLink(launchFindMatch, mr)) okay::Matchmaker::Shared().Start(mr);
            launchFindMatch.clear();
        }
        // A launch join no NetworkManager picked up on Start (one a script made later).
        if (nm && now > 1500) {
            const std::string pending = okay::NetworkManager::TakeLaunchJoin();
            if (!pending.empty()) nm->JoinByLink(pending);
        }
        // "Recently played with": everyone who's been in my session for 30s+.
        if (nm && (nm->IsServer() || nm->Joined())) {
            const std::uint32_t me = nm->IsServer() ? 0u : nm->LocalId();
            std::vector<okay::PlayedWith> met;
            for (const auto& e : nm->Roster()) {
                if (e.id == me || e.seconds < 30.0f || (e.userId.empty() && e.name.empty())) continue;
                okay::PlayedWith p; p.userId = e.userId; p.name = e.name; p.game = gameTitle;
                const std::string k = p.Key();
                if (playedWith.count(k) && now - playedWith[k] < 300000) continue;   // refresh every 5 min
                playedWith[k] = now;
                met.push_back(p);
            }
            if (!met.empty()) okay::GameIpc::RecordPlayedWith(met);
        }
        // The join link says what this is (an exported game on this engine version) so a friend's launcher picks the right program.
        okay::SessionTags tags; tags.gameVersion = presenceGameVersion; tags.engineVersion = okay::BuildInfo::Version(); tags.target = "exported";
        okay::GamePresence g = okay::DescribeSession(nm, gameTitle, lanAddr, nullptr, tags);
        const std::string key = g.status + "|" + g.join + "|" + std::to_string(g.players);
        if (key != presenceLast || now - presenceWritten > 10000) {
            okay::GameIpc::WritePresence(g);
            presenceLast = key; presenceWritten = now;
        }
    };
#endif
    std::uint64_t last = okay::platform::PerfCounter();
    bool windowFocused = true;   // Run In Background / mute-on-focus-loss
    bool cursorReleased = false; // Esc / focus loss freed a game-locked cursor; a click re-locks it
    // Debugger / injected-module / speedhack checks (Windows; idle elsewhere and when off).
    okayac::RuntimeGuard acGuard(acMode, okayac::SystemGuardProbes(acRoot, acHaveManifest ? &acManifest : nullptr), acLog);
    // OkayAntiCheat (docs/online/okay_anticheat.md section 12): the rules database and the client detectors. The rule pack
    // is the last good one cached in the save folder, the one shipped in Data/anticheat_rules.okayacrules, or a newer one
    // from OkayBackend storage (releases/anticheat/rules/<game>.okayacrules, 3 s at most; OKAY_AC_NO_RULES_FETCH=1 skips
    // it); each is taken only if it is signed by a built-in rule key and newer. Findings are evidence only: logged in
    // anticheat.log and sent to the server of a multiplayer match, which decides what to do.
    std::unique_ptr<okayac::RulePackStore> acRules;
    std::unique_ptr<okayac::ClientScanner> acScanner;
    int acWarningsShown = 0;
    if (acMode != okayac::Mode::Off && !dedicatedServer) {
        // The game's title, worked out here too: gameTitle above only exists outside the web build.
        const std::string acTitle = !cfg.title.empty() && cfg.title != "OkaySpace Game" ? cfg.title : scene.Name();
        std::string slug;
        for (char c : acTitle) {
            const char l = (char)std::tolower((unsigned char)c);
            if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9')) slug += l;
            else if (!slug.empty() && slug.back() != '-') slug += '-';
        }
        if (slug.size() > 64) slug.resize(64);
        acRules = std::make_unique<okayac::RulePackStore>(saveDir + "anticheat", slug.empty() ? std::string("default") : slug, okayac::RuleKeys());
        acRules->Load();
        std::string shipped;
        if (okayofficial::ReadText(std::filesystem::u8path(acRoot) / "Data" / "anticheat_rules.okayacrules", shipped, okayac::RulePack::kMaxBytes))
            acRules->Take(shipped, "the game's Data folder");
        const char* noFetch = std::getenv("OKAY_AC_NO_RULES_FETCH");
        if (!(noFetch && *noFetch == '1')) {
            const auto r = okay::Account::ApiTimed(std::string("/storage/v1/object/public/") + okayac::kRulePackBucket + "/" +
                                                       okayac::RulePackObjectPath(slug), "GET", std::string(), std::string(), 3);
            if (r.reached && r.status == 200 && !r.body.empty()) acRules->Take(r.body, "OkayBackend storage");
        }
        for (const std::string& l : acRules->LogLines()) acLog("[anti-cheat] rules: " + l);
        acScanner = std::make_unique<okayac::ClientScanner>(okayac::SystemClientProbes(acRoot, acHaveManifest ? &acManifest : nullptr));
        if (acHaveManifest) acScanner->SetFiles(okayac::FileRecheck(std::filesystem::u8path(acRoot), acManifest));
        acLog("[anti-cheat] detectors: " + acScanner->Available() + "; rule pack version " + std::to_string(acRules->Version()) +
              (acRules->Version() ? "" : " (built-in rules only)"));
    }
    // The app lifecycle (okay/Platform/Lifecycle.hpp): a phone's or the Xbox app's backend sends AppWillSuspend / AppSuspended /
    // AppResumed / AppLowMemory; the desktop backends never do, so a desktop game is unchanged.
    okay::platform::AppRunState appRun;
    double lastInputAt = 0.0;          // the battery rule's idle clock (seconds, PerfCounter time)
    int mobileQuality = -1;            // the quality level the battery rule set for this run (-1 = none yet)
    auto frame = [&]() {
        std::uint64_t fStart = okay::platform::PerfCounter();
        Input::ClearTypedText();                 // collect this frame's typed chars
#ifdef OKAY_HAVE_OKAYUI
        g_uiText[0] = '\0'; g_uiBack = false; g_uiWheel = 0.0f;
#endif
        okay::platform::Event e;
        using ET = okay::platform::EventType;
        using PK = okay::platform::Key;
        while (pb->PollEvent(e)) {
            const bool keyDown = e.type == ET::KeyDown;
            // The wheel as the OS user set it up (natural scrolling flips it), as SDL reported it.
            const float osWheelY = e.wheelFlipped ? -e.wheelY : e.wheelY;
            if (e.type == ET::Quit) running = false;
            okay::mobile::OnPlatformEvent(e);   // lifecycle and screen events into DeviceStatus and the scripts' events
            {
                const okay::platform::AppRunState::Actions act = appRun.OnEvent(e.type);
                if (act.pauseChanged && audioDev) audioDev->Pause(appRun.Paused());   // no sound while covered or in the background
                if (act.saveNow) { Prefs::Save(prefsPath); pb->Log("App suspended: settings saved"); }
                if (act.resetFrameClock) okay::platform::Log("App resumed");
            }
            if (e.type == ET::KeyDown || e.type == ET::MouseButtonDown || e.type == ET::FingerDown || e.type == ET::MouseWheel)
                lastInputAt = (double)okay::platform::PerfCounter() / (double)okay::platform::PerfFrequency();
            if (consoleAllowed && keyDown && !e.repeat && e.key == PK::Grave) { consoleOpen = !consoleOpen; continue; }
            if (consoleOpen) {   // the console owns the keyboard while open
                if (e.type == ET::TextInput) consoleLine.Type(e.text);
                else if (keyDown && (e.key == PK::Return || e.key == PK::KpEnter)) consoleLine.Submit();
                else if (keyDown && e.key == PK::Backspace) consoleLine.Backspace();
                else if (keyDown && e.key == PK::Up) consoleLine.HistoryPrev();
                else if (keyDown && e.key == PK::Down) consoleLine.HistoryNext();
                else if (keyDown && e.key == PK::Tab) consoleLine.Complete();
                else if (keyDown && e.key == PK::Escape) consoleOpen = false;
                if (e.type == ET::KeyDown || e.type == ET::KeyUp || e.type == ET::TextInput) continue;
            }
#ifdef OKAY_HAVE_OKAYUI
            if (keyDown && e.key == PK::F1 && devPanels) g_testUI = !g_testUI;
            if (keyDown && e.key == PK::F3) okay::player::CycleOverlay();   // off -> frame page -> systems page -> off
            if (e.type == ET::MouseWheel) g_uiWheel += osWheelY;   // for OkayUI scrolling
            if (g_testUI || okay::ServerBrowser::Shared().windowOpen) {   // OkayUI text fields need the typing
                if (e.type == ET::TextInput) {   // append, truncated to the buffer like SDL_strlcat did
                    const size_t used = std::strlen(g_uiText);
                    const size_t room = sizeof(g_uiText) - 1 - used;
                    std::strncat(g_uiText, e.text.c_str(), room);
                }
                if (keyDown && e.key == PK::Backspace) g_uiBack = true;
            }
#endif
#if !defined(__EMSCRIPTEN__)
            if (keyDown && !e.repeat && e.key == PK::Tab && (e.mods & okay::platform::ModShift)) {
                okay::GameIpc::RequestInvite();   // the launcher pops its invite-friends window
                pb->Log("Asked the OkaySpace launcher to open Invite friends");
            }
#endif
            if (e.type == ET::WindowFocusGained) windowFocused = true;
            else if (e.type == ET::WindowFocusLost) { windowFocused = false; cursorReleased = true; }
            // A click in the window gives a released cursor back to the game.
            if (e.type == ET::MouseButtonDown && cursorReleased) cursorReleased = false;
            if (e.type == ET::GamepadAdded && !padStream.Replaying()) pads.Add(e.deviceId);
            if (e.type == ET::GamepadRemoved && !padStream.Replaying()) pads.Remove(e.deviceId);
            if (keyDown && !e.repeat) {   // a tap shorter than one frame is still a press (the held-key poll below would miss it)
                std::vector<char> tapped;
                okay::TapCharsForKey(e.key, [&](char c) { return okay::KeyForLetter(*pb, c); }, tapped);
                for (char c : tapped) Input::FeedKeyTap(c);
            }
            if (e.type == ET::MouseButtonDown) Input::FeedMouseTap(okay::InputMouseButton(e.button));   // left, right, middle and the two side buttons
            if (e.type == ET::TextInput) Input::FeedText(e.text.c_str());   // real characters
            if (e.type == ET::MouseWheel) { Input::FeedMouseWheel(osWheelY); Input::FeedMouseWheelX(e.wheelFlipped ? -e.wheelX : e.wheelX); }
            if (e.type == ET::FingerDown || e.type == ET::FingerMotion || e.type == ET::FingerUp) {
                // Finger coordinates are 0..1 of the window; the UI works in renderer pixels.
                int ow = 0, oh = 0;
                renderer->OutputSize(&ow, &oh);
                const int state = e.type == ET::FingerDown ? 0 : e.type == ET::FingerMotion ? 1 : 2;
                Input::FeedTouch(e.fingerId, state, Vec2{e.fx * ow, e.fy * oh});
            }
            // Alt+Enter / F11: switch between fullscreen and windowed (when enabled in Build Settings).
            if (cfg.fullscreenToggle && keyDown && !e.repeat &&
                (e.key == PK::F11 ||
                 ((e.key == PK::Return || e.key == PK::KpEnter) && (e.mods & okay::platform::ModAlt)))) {
                okay::DisplaySettings::SetFullscreen(!window->IsFullscreen());
                continue;
            }
            // Esc quits only when no input field is focused (otherwise it cancels it).
            if (keyDown && e.key == PK::Escape) {
                bool typing = false;
                for (const auto& up : scene.Objects())
                    if (auto* f = up->GetComponent<UIInputField>()) if (f->focused) typing = true;
                // Shift+Esc is a GUARANTEED quit: it always closes the game regardless of
                // pause menus, fullscreen or a hidden cursor — so a player can never get
                // trapped in a game with no visible way out.
                bool shift = (pb->ModState() & okay::platform::ModShift) != 0;
                if (shift && !typing) { running = false; }
                else {
                    // A PauseMenu owns a plain Escape (it pauses instead of quitting); only
                    // hard-quit on Escape when the scene has no pause menu.
                    bool hasPause = scene.FindObjectOfType<okay::PauseMenu>() != nullptr;
                    if (!typing && cfg.quitOnEscape && !hasPause) running = false;
                    // No pause menu to free it: Esc shows a locked cursor again (FPS/TPS
                    // controllers re-lock it every frame); a click captures it again.
                    else if (!hasPause && Cursor::IsLocked()) cursorReleased = true;
                }
            }
        }
        // In the background (AppSuspended) there may be no surface to draw on: draw nothing and sleep until the app is back.
        if (!appRun.ShouldRender()) { okay::platform::DelayMs(50); return; }

#if !defined(__EMSCRIPTEN__)
        pumpPresence();
        okay::Matchmaker::Shared().Pump(scene.FindObjectOfType<okay::NetworkManager>());   // a found match: join / host it
#endif
        // Feed keyboard into the engine Input.
        // Letters by the layout's letter (AZERTY WASD works; layouts without Latin letters fall back to the US place),
        // digits, Space, modifiers, editing keys, Escape, and the arrows as themselves and as WASD.
        std::vector<char> down;
        okay::AppendHeldMainKeys(*pb, down);
        okay::AppendExtendedKeys(*pb, down);
        if (padStream.Capturing() || padStream.Replaying()) {   // --pad-capture / --pad-replay: before the feed, so a replayed pad goes the live way
            const std::uint64_t nowMs = okay::platform::TicksMs();
            const bool wasDone = padStream.ReplayFinished();
            padStream.Frame(pads, (float)(nowMs - padStreamLastMs) / 1000.0f);
            padStreamLastMs = nowMs;
            if (!wasDone && padStream.ReplayFinished()) okay::Log::Info("[input] controller replay finished at frame ", padStream.FrameIndex());
            if (padStream.Capturing() && nowMs - padStreamFlushMs > 5000) {   // every few seconds, so a crash still leaves a capture
                padStreamFlushMs = nowMs;
                std::string ferr;
                if (!padStream.Flush(&ferr)) okay::Log::Error("[input] controller capture: ", ferr);
            }
        }
        pads.Feed(down);   // every controller (sticks, triggers, buttons, rumble); the first also types WASD / Space
        if (consoleOpen) down.clear();   // typing in the console does not move the player
        Input::FeedKeys(down);

        // An open inventory is modal: free the cursor (even in FPS/locked mode) so you
        // can point at and drag items, and show it — just like Minecraft/DayZ.
        bool invModal = false, itemDragging = false;
        for (const auto& up : scene.Objects()) {
            if (!up) continue;
            if (auto* iu = up->GetComponent<InventoryUI>()) {
                if (iu->open && iu->dragItems) invModal = true;
                if (iu->dragIndex >= 0) itemDragging = true;
            }
            if (auto* gi = up->GetComponent<GridInventory>()) { if (gi->open) invModal = true; }
            if (auto* gu = up->GetComponent<GridInventoryUI>()) { if (gu->dragIndex >= 0) itemDragging = true; }
            if (auto* cs = up->GetComponent<CraftingStation>()) { if (cs->open) invModal = true; }
            if (auto* ce = up->GetComponent<ChestInventory>()) { if (ce->open) invModal = true; }
            // The fullscreen pause-map is modal too: free + show the cursor so it can be
            // clicked to drop a waypoint (GTA-style), and pause look/move.
            if (auto* mm = up->GetComponent<Minimap>()) { if (mm->fullscreen) invModal = true; }
            if (StoryUIModal(up.get())) invModal = true;   // a running dialogue or an open quest journal
        }
        // Pause, a focused field, a modal, dialogue and a click on UI count here
        // too, before any component Update. PauseMenu used to set the flag itself,
        // which components that ran first that frame never saw.
        okay::SettingsScreen::Ensure(scene);
        okay::CaptionOverlay::Ensure(scene);
        const bool gameModal = invModal || okay::Game::Paused() || okay::SettingsScreen::AnyOpen(&scene);
        Input::SetUICaptured(gameModal || okay::GameInputBlocked(&scene, (unsigned)okay::GameInputMask::World));
        Input::SetTextFocused(okay::GameInputBlocked(&scene, (unsigned)okay::GameInputMask::Text));   // typing in a field does not also move the player
        static okay::UIKeyboardFollower s_keyboard;   // a phone's on-screen keyboard opens for the focused field (UIInputField.hpp)
        s_keyboard.Step(Input::TextFocused());

        // Apply the game's requested cursor state.
        static Vec2 s_virtualMouse{0, 0};
        bool locked = Cursor::IsLocked() && !gameModal && !cursorReleased;
        const bool confined = Cursor::IsConfined() && !gameModal && !cursorReleased;
        // hand-off: when a bag opens (mouselook was locked) free the pointer
        // AT SCREEN CENTRE, and when it closes warp back to centre before re-locking, so
        // the cursor always appears in the middle and the look anchor resets cleanly.
        static bool s_prevInvModal = false;
        if (gameModal != s_prevInvModal && Cursor::IsLocked()) {
            int ww = 0, wh = 0; window->GetSize(ww, wh);
            pb->WarpMouse(window, ww / 2, wh / 2);
        }
        s_prevInvModal = gameModal;
        // Relative mode only on the transition. Calling it every frame re-warps,
        // and that warp was added on top of the real delta.
        static bool s_relLocked = false;
        if (locked != s_relLocked) {
            pb->SetRelativeMouse(locked);
            okay::NoteMouseSpaceChanged();
            s_relLocked = locked;
        }
        // While actively dragging a stack, hide the OS arrow: the dragged icon (drawn
        // centred on the mouse) becomes the pointer. The arrow's hotspot sits at its
        // tip — ~half a slot above where it looks like it's pointing — which biased the
        // nearest-slot drop to the slot above. Hiding it makes the icon centre the only
        // reference, so "drop where the item is" lines up with the slot under it.
        bool showCursor = (Cursor::visible || gameModal || cursorReleased) && !itemDragging;
        pb->ShowCursor(showCursor);

        // Feed the mouse (position in pixels + button state, side buttons included). When
        // locked we accumulate relative motion into a virtual position so the
        // controllers' look deltas keep working with a hidden, centred cursor.
        int mx, my; std::uint32_t mb;
        // A remapping profile can move the game's mouse with a stick and press its buttons with pad buttons
        // (okay/Input/PadRemap.hpp, stage 5): inside this program only, added to what the real mouse gives.
        const Vec2 padMove = okay::PadOutputs::TakeMouseMove();
        static okay::PadPointer s_padPointer;
        if (locked) {
            int rx, ry; mb = pb->RelativeMouseState(&rx, &ry);
            s_virtualMouse.x += (float)rx + padMove.x; s_virtualMouse.y += (float)ry + padMove.y;
        } else {
            int ax, ay; mb = pb->MouseState(&ax, &ay);
            // SDL_GetMouseState is in window POINTS, but the UI is drawn in renderer
            // PIXELS (the window is High-DPI). Scale so UI hit-testing — inventory
            // slots, buttons — lines up with what's on screen.
            int ww = 0, wh = 0, ow = 0, oh = 0;
            window->GetSize(ww, wh);
            renderer->OutputSize(&ow, &oh);
            float sx = ww > 0 ? (float)ow / ww : 1.0f, sy = wh > 0 ? (float)oh / wh : 1.0f;
            if (confined && ww > 1 && wh > 1) {
                if (ax < 0) ax = 0;
                if (ay < 0) ay = 0;
                if (ax > ww - 1) ax = ww - 1;
                if (ay > wh - 1) ay = wh - 1;
                pb->WarpMouse(window, ax, ay);
            }
            s_virtualMouse = s_padPointer.Apply(Vec2{ax * sx, ay * sy}, padMove, (float)ow, (float)oh);
        }
        Input::FeedMouse(s_virtualMouse, okay::InputMouseMask(mb) | okay::PadOutputs::MouseButtons());   // left, right, middle and the two side buttons
        // On-screen controls and gestures read the finger events already fed above (the web build and the Xbox app;
        // the desktop backends send none yet).
        {
            int ow = 0, oh = 0;
            renderer->OutputSize(&ow, &oh);
            if (ow > 0 && oh > 0) UICanvas::Set((float)ow, (float)oh);
            if (pb->TouchDeviceCount() > 0) Input::SetTouchScreen(true);   // desktop: none yet; web: a touch screen the browser reports
            TouchControls::Sample(scene);
            Gestures::Tick((double)okay::platform::TicksMs() / 1000.0);
        }
        InputActions::Tick();   // after every device is fed, including the on-screen controls

        // The Settings screen (or a script) asked for a window or quality change.
        // The confirm clock is ticked with this frame's time, just before the scene,
        // so a revert is on the window before the Settings screen draws.

        std::uint64_t now = okay::platform::PerfCounter();
        const float measuredDt = (float)((now - last) / (double)okay::platform::PerfFrequency());
        last = now;
        if (okay::devlog::Active()) hitchWatch.Frame(measuredDt);
        // The game steps by an evened-out frame time (vsync: whole refresh
        // periods; the loop does it). The refresh rate is re-read now and then
        // (the window can move to another display).
        static float s_refreshHz = 0.0f;
        static int s_refreshAge = 0;
        if (s_refreshAge-- <= 0) {
            s_refreshHz = window ? (float)window->RefreshRateHz() : 0.0f;
            s_refreshAge = 120;
        }
        {   // the loop snaps to refresh periods only with vsync on (Settings can switch it while playing)
            const float hz = cfg.vsync ? s_refreshHz : 0.0f;
            if (hz != loopRefreshHz) {
                loopRefreshHz = hz;
                okay::GameLoop::Options o = loop.options();
                o.refreshHz = hz;
                loop.SetOptions(o);
            }
        }

        // Publish the render-target size so anchored UI widgets and their
        // hit-tests (run inside scene.Update) agree on where things sit.
        { int cw, ch; renderer->OutputSize(&cw, &ch);
          UICanvas::Set((float)cw, (float)ch);
          // Make the world-space UI projector live during scene.Update too, so a
          // world-space button's Contains() hit-tests where it actually appears
          // on screen (the draw pass re-installs the same projector each frame).
          UIWorld().active = false;
          // Widgets hit-test against where they're really drawn (inside their UI
          // parent, at the Canvas scale): always, camera or not.
          UIWorld().rectOf = [cw, ch](GameObject* go, Vec2& o, Vec2& sz) {
              if (UIHidden(go)) return false;   // hidden canvas / inactive parent: not clickable
              return GetUIScreenRect(go, (float)cw, (float)ch, o, sz);
          };
          UIWorld().clipContains = [cw, ch](GameObject* go, const Vec2& p) { return UIClipHitTest(go, p, (float)cw, (float)ch); };
          if (Camera* wcam = scene.mainCamera) {
              UIWorld().active = true;
              UIWorld().screenW = (float)cw; UIWorld().screenH = (float)ch;
              if (wcam->gameObject && wcam->gameObject->transform)
                  UIWorld().right = wcam->gameObject->transform->Right();
              UIWorld().project = [wcam, cw, ch](const Vec3& p, Vec2& out, float& depth) {
                  return wcam->WorldToScreen(p, (float)cw, (float)ch, out, &depth);
              };
          } }

        // Lay out the UI before updating (scroll extents from their children, flex
        // boxes, list rows), so the wheel and scrollbars use the real content extent.
        UpdateUILayouts(scene);

#ifdef OKAY_HAVE_OKAYUI
        // Start the OkayUI frame BEFORE the scene updates, so scripts' ui_* builtins
        // (via the installed ScriptUIBridge) draw into this frame. Flushed after the
        // game is rendered (see EndFrame near the present), so UI sits on top.
        {
            int mx, my; std::uint32_t mb = pb->MouseState(&mx, &my);
            OkayUI::Input ui;
            ui.mouseX = (float)mx; ui.mouseY = (float)my;
            ui.mouseDown = (mb & okay::platform::MouseMask(okay::platform::MouseLeft)) != 0;
            ui.rightDown = (mb & okay::platform::MouseMask(okay::platform::MouseRight)) != 0;
            ui.text = g_uiText[0] ? g_uiText : nullptr;
            ui.backspace = g_uiBack;
            ui.wheel = g_uiWheel;
            static bool lookChosen = false;   // game UI looks like the OkaySpace launcher (OKAY_CLASSIC_UI=1: the old look)
            if (!lookChosen) { lookChosen = true; if (!std::getenv("OKAY_CLASSIC_UI")) OkayUI::UseLauncherLook(true); }
            OkayUI::BeginFrame(ui);
        }
#endif
        // Focus behaviour: optionally pause the sim and/or mute audio
        // when the window isn't focused.
        AudioMixer::focusMuted = cfg.muteOnFocusLoss && !windowFocused;
        const bool tick = (windowFocused || cfg.runInBackground) && !appRun.Paused();   // a suspended app's game time stops
        {   // the device's events (pause, low memory, a permission's answer) to the scripts
            std::vector<okay::device::Event> devEvents = okay::device::TakeEvents();
            if (!devEvents.empty()) okay::DispatchDeviceEvents(scene, devEvents);
        }

        // --- Built-in Builder Mode (an engine feature, not a component to add): F2
        // toggles in-game modeling on the main camera's player. Left-click places the
        // current brush, right-click removes, R rotates, +/- scales, G grabs, P saves
        // the model as a prefab, O saves the whole map — so any game lets players
        // build and save with zero setup. ---
        {
            static bool s_bmPrev = false, s_bmOn = false;
            static BuilderMode* s_bm = nullptr;
            bool f2 = pb->IsKeyDown(PK::F2);
            if (f2 && !s_bmPrev) {
                s_bmOn = !s_bmOn;
                if (s_bmOn && !s_bm && scene.mainCamera && scene.mainCamera->gameObject) {
                    Transform* t = scene.mainCamera->gameObject->transform;
                    while (t->Parent()) t = t->Parent();          // attach to the player root
                    GameObject* host = t->gameObject ? t->gameObject : scene.mainCamera->gameObject;
                    s_bm = host->AddComponent<BuilderMode>();
                }
                if (s_bm) s_bm->enabled = s_bmOn;
            }
            s_bmPrev = f2;
        }

        // Characters skin in the vertex shader when Direct3D 11 or OpenGL draws the
        // frame: bone matrices per frame instead of every vertex on the CPU plus a
        // full mesh re-upload. (D3D12 and the software fallback skin on the CPU.)
        {
            bool gpuSkin = false; int maxJoints = okay::SkinnedMesh::kMaxGpuJoints;
            if (okRenderer && okRenderer->Draws()) {
                // OkayRenderer draws the frame: it skins in the vertex stage when its device built the programs
                gpuSkin = okRenderer->SupportsGpuSkinning();
                maxJoints = okRenderer->GpuSkinJoints();
            } else if (cfg.gpu && gpuFails < 3) {
#if defined(_WIN32)
                if (d3d12Ready) gpuSkin = false;
                else if (d3dReady && d3dRenderer) gpuSkin = d3dRenderer->SupportsGpuSkinning();
                else
#endif
                if (glReady && glRenderer && glRenderer->SupportsGpuSkinning()) {
                    gpuSkin = true; maxJoints = glRenderer->GpuSkinJoints();
                }
            }
            okay::SkinnedMesh::GpuSkinning() = gpuSkin;
            okay::SkinnedMesh::GpuMaxJoints() = maxJoints;
        }
        // Drive global Time so ElapsedTime()/DeltaTime()/timeScale work, then advance the scene by the
        // scaled delta (timeScale 0 = paused): the loop's OnUpdate does that unless the window is
        // unfocused and the game does not run in the background (that frame is a 0 s step, as before).
        loopTick = tick;
        okay::DisplaySettings::TickTrial(measuredDt);
        {
            static int s_dispGen = -1;
            const int gen = okay::DisplaySettings::Generation();
            if (gen != s_dispGen) {
                s_dispGen = gen;
                applyDisplay();
                cfg.vsync = okay::DisplaySettings::VSync();
                if (renderer) renderer->SetVSync((cfg.vsync ? 1 : 0) != 0);
                okay::DisplaySettings::ApplyQuality();
            }
        }
#ifdef OKAY_HAVE_OKAYUI
        okay::Prof().enabled = okay::consolehost::ProfilerWanted(runState.overlay == okay::player::Overlay::Systems || (opts && opts->onFrame));   // the systems page is open, an app reads the numbers, or debug.profile
#else
        okay::Prof().enabled = okay::consolehost::ProfilerWanted(false);   // no F3 page without OkayUI (web): only debug.profile measures
#endif
        okay::consolehost::SyncFromEngine();   // the Settings screen's vsync and a script's time scale show in the console
        okay::Prof().BeginFrame();
        onLiveApplied(live.Tick(tick ? measuredDt : 0.0f, unixNow()));   // Live Updates between frames: a finished check, an apply, the live config
        if (!loop.BeginFrame(tick ? (double)measuredDt : 0.0)) running = false;   // false: a PauseMenu / script asked to quit
        if (acScanner) {   // OkayAntiCheat client detectors: one detector at most per frame; new findings are logged and sent to the server
            const auto fresh = acScanner->Tick((double)okay::platform::PerfCounter() / (double)okay::platform::PerfFrequency(), acRules->Rules());
            if (!fresh.empty()) {
                okay::NetworkManager* nm = scene.FindObjectOfType<okay::NetworkManager>();
                for (const okayac::Signal& sg : fresh) {
                    acLog("[anti-cheat] finding: " + sg.rule + " " + sg.evidence);
                    if (nm) nm->ReportAntiCheatSignal(sg.rule, sg.evidence);
                }
            }
        }
        if (acGuard.Tick()) {   // only ever true in enforce mode
            running = false;
            pb->ShowErrorBox(cfg.title,
                "The game was closed by its anti-cheat: " + acGuard.Findings().back().detail + ".", window);
        }

        // Keyboard / gamepad menu navigation (arrows/WASD + Enter/Space/A).
        NavigateUI(scene);

        if (audioDev) {
            // Keep the queue topped up to a lead that follows the frame time (AudioFeed: ~71 ms at normal frame rates,
            // more when frames are slow, at most 0.5 s), so slow frames no longer leave the sound card empty.
            if (scene.mainCamera) {   // listener for 3D/spatial audio sources
                Transform* lt = scene.mainCamera->gameObject->transform;
                AudioMixer::SetListener(lt->Position(), lt->Right());
            }
            OKAY_PROFILE("Audio.Mix");
            audioFeed.Pump(scene, *audioDev);
        }

        okay::textures::Pump();   // shared texture library: hot reload (OKAY_TEXTURE_HOT_RELOAD=1), memory budget, F3 numbers
        okay::Prof().Begin("Render.Submit");
        int w, h; renderer->OutputSize(&w, &h);
        Camera* cam = scene.mainCamera;
        Color bg = cam ? cam->backgroundColor : Color::Black;
        renderer->SetDrawColor((std::uint8_t)(bg.r * 255), (std::uint8_t)(bg.g * 255), (std::uint8_t)(bg.b * 255), 255);
        renderer->Clear();

        bool perspective = cam && cam->projection == Camera::Projection::Perspective;
        // A camera set to "Solid Color" clear flags suppresses the skybox (the
        // background color from the clear above shows through) — matches the editor.
        bool solidClear = cam && cam->clearFlags == Camera::ClearFlags::SolidColor;

        // Skybox: the same vertical sky gradient the editor previews, baked into
        // the scene's render settings so a built game looks identical. Drawn first
        // (behind everything) for 3D/perspective scenes. Painted as solid-color
        // horizontal strips (SDL_RenderFillRect) rather than SDL_RenderGeometry so
        // it renders on every driver — RenderGeometry can silently no-op on some
        // GPUs/backends, which left the game showing a black sky.
        // The GPU renderers draw the Procedural sky themselves under the same conditions.
        okay::SkyPassEnabled() = perspective && scene.renderSettings.skybox && !solidClear;
        if (perspective && scene.renderSettings.skybox && !solidClear && w > 0 && h > 0) {
            const auto& rs = scene.renderSettings;
            auto lerp = [](const Color& a, const Color& b, float t) {
                return Color{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                             a.b + (b.b - a.b) * t, 1.0f};
            };
            // The gradient colours: the authored ones, or the sun's palette in
            // Procedural mode (what shows behind the scene on the software renderer).
            Vec3 topV, horV, botV;
            okay::EffectiveSkyColors(rs, topV, horV, botV);
            const Color skyTop{topV.x, topV.y, topV.z, 1.0f}, skyHorizon{horV.x, horV.y, horV.z, 1.0f},
                        skyBottom{botV.x, botV.y, botV.z, 1.0f};
            const bool procedural = rs.skyMode == Scene::RenderSettings::SkyProcedural;
            renderer->SetBlendMode(okay::platform::BlendMode::None);
            float hp = rs.skyHorizonPos < 0.05f ? 0.05f : (rs.skyHorizonPos > 0.95f ? 0.95f : rs.skyHorizonPos);
            const int strips = h < 128 ? h : 128;     // smooth enough, cheap
            for (int s = 0; s < strips; ++s) {
                float t = (float)s / (float)(strips - 1);   // 0 (top) .. 1 (bottom)
                // Two-stop gradient with the horizon band at `hp` (top->horizon above
                // it, horizon->bottom below it).
                Color c = (t < hp) ? lerp(skyTop, skyHorizon, t / hp)
                                   : lerp(skyHorizon, skyBottom, (t - hp) / (1.0f - hp));
                // Atmospheric horizon haze: pale/warm brightening centered on the
                // horizon line (matches the editor preview).
                float hz = 1.0f - std::fabs(t - hp) / 0.10f;
                if (hz > 0.0f) {
                    Color haze{std::fmin(skyHorizon.r * 1.15f + 0.12f, 1.0f),
                               std::fmin(skyHorizon.g * 1.15f + 0.12f, 1.0f),
                               std::fmin(skyHorizon.b * 1.10f + 0.10f, 1.0f), 1.0f};
                    c = lerp(c, haze, hz * 0.5f);
                }
                renderer->SetDrawColor((std::uint8_t)(c.r * 255), (std::uint8_t)(c.g * 255), (std::uint8_t)(c.b * 255), 255);
                int y0 = (int)((float)s / strips * h);
                int y1 = (int)((float)(s + 1) / strips * h);
                ui2d::Rect rrect{0, y0, w, (y1 > y0 ? y1 - y0 : 1)};
                renderer->FillRect((const ui2d::Rect*)&rrect);
            }
            // Optional star field in the upper sky (above the horizon band). The
            // procedural sky draws its own stars and sun.
            if (rs.skyStars && !procedural) {
                int horizonPx = (int)(hp * h);
                renderer->SetBlendMode(okay::platform::BlendMode::Blend);
                for (const auto& st : okay::SkyStars((float)w, (float)h, (float)horizonPx,
                                                     rs.skyStarDensity, rs.skyStarBright)) {
                    renderer->SetDrawColor(255, 255, 255, st.a);
                    int r = (int)(st.r + 0.5f); if (r < 1) r = 1;
                    ui2d::Rect sq{(int)st.x - r / 2, (int)st.y - r / 2, r, r};
                    renderer->FillRect((const ui2d::Rect*)&sq);
                }
                renderer->SetBlendMode(okay::platform::BlendMode::None);
            }
            // Optional sun disc: a filled circle + soft glow at a screen-space position.
            if (rs.skySun && !procedural) {
                int cx = (int)(rs.skySunX * w), cy = (int)(rs.skySunY * h);
                int rad = (int)((rs.skySunSize < 0.005f ? 0.005f : rs.skySunSize) * h);
                const Color& sk = rs.skySunColor;
                std::uint8_t sr = (std::uint8_t)(sk.r * 255), sg = (std::uint8_t)(sk.g * 255), sb = (std::uint8_t)(sk.b * 255);
                renderer->SetBlendMode(okay::platform::BlendMode::Blend);
                auto fillDisc = [&](int r, std::uint8_t a) {
                    renderer->SetDrawColor(sr, sg, sb, a);
                    for (int dy = -r; dy <= r; ++dy) {
                        int dx = (int)std::sqrt((double)(r * r - dy * dy));
                        ui2d::Rect row{cx - dx, cy + dy, 2 * dx + 1, 1};
                        renderer->FillRect((const ui2d::Rect*)&row);
                    }
                };
                // Broad sun-scattering glow: faint warm discs brightening the sky
                // around the sun (largest first so the centre accumulates).
                int glowR = (int)(h * 0.45f);
                for (int i = 12; i >= 1; --i) {
                    float fr = (float)i / 12.0f;
                    int a = (int)(34.0f * (1.0f - fr) * (1.0f - fr));
                    if (a > 0) fillDisc((int)(glowR * fr), (std::uint8_t)a);
                }
                for (int g = 4; g >= 1; --g) fillDisc((int)(rad * (1.0f + g * 0.7f)), (std::uint8_t)(40 - g * 6));
                fillDisc(rad, 255);
                renderer->SetBlendMode(okay::platform::BlendMode::None);
            }
        }

        if (perspective) {
            // Z-buffered software render so overlapping faces occlude correctly,
            // then blit it under the 2D/UI layers (transparent where no geometry).
            Vec3 camPos = (cam && cam->transform) ? cam->RenderPosition() : Vec3::Zero;
            // The camera's Viewport Rect (X/Y/W/H, 0..1, origin bottom-left): split
            // screen, picture-in-picture. The 3D image is drawn into that part of
            // the window (it used to always fill the window in built games).
            int vx = 0, vy = 0, vw = w, vh = h;
            if (cam) {
                const float rw = Mathf::Clamp(cam->rectW, 0.01f, 1.0f), rh = Mathf::Clamp(cam->rectH, 0.01f, 1.0f);
                const float rx = Mathf::Clamp(cam->rectX, 0.0f, 1.0f - rw), ry = Mathf::Clamp(cam->rectY, 0.0f, 1.0f - rh);
                vw = std::max(1, (int)(rw * w + 0.5f)); vh = std::max(1, (int)(rh * h + 0.5f));
                vx = (int)(rx * w + 0.5f); vy = std::max(0, h - vh - (int)(ry * h + 0.5f));
            }
            bool fullView = vx == 0 && vy == 0 && vw == w && vh == h;
            Mat4 vp = cam->ProjectionMatrix(vh > 0 ? (float)vw / vh : 1.0f) * cam->ViewMatrix();
            if (w > 0 && h > 0) {
                ApplySceneLight(scene);                 // a Light object aims the shading
                const GameObject* ignore = cam ? cam->ignoreObject : nullptr;
                okay::RenderCullingMask() = cam ? cam->cullingMask : ~0;   // honor the camera's layer mask (software + GPU)
                if (cam && cam->projection == Camera::Projection::Perspective)
                    okay::visibility::RenderViewFovY() = cam->VerticalFovDegrees(vh > 0 ? (float)vw / (float)vh : 1.0f);
                const std::uint32_t* px = nullptr;
                std::vector<std::uint32_t> stackHold;
                const okay::CameraStackPlan stackPlan = okay::PlanCameraStack(scene, w, h, ignore);
                // Particles: drawn inside the 3D frame by the OpenGL and Direct3D 11 renderers (one instanced draw per system, depth
                // tested on the GPU; docs/rendering/rhi.md) for a single full camera. Camera stacks, Direct3D 12 and the software
                // renderer keep the CPU billboards below (gpuParticles stays false).
                if (glRenderer) glRenderer->SetDrawParticles(stackPlan.singleFullFrame);
#if defined(_WIN32)
                if (d3dRenderer) d3dRenderer->SetDrawParticles(stackPlan.singleFullFrame);
#endif
                bool gpuParticles = false;
                if (!stackPlan.singleFullFrame) {
                    auto onePass = [&](const okay::CameraPass& p) -> const std::uint32_t* {
                        const bool prevSky = okay::SkyPassEnabled();
                        const int prevMask = okay::RenderCullingMask();
                        const float prevFov = okay::visibility::RenderViewFovY();
                        okay::SkyPassEnabled() = p.sky && scene.renderSettings.skybox;
                        okay::RenderCullingMask() = p.cullingMask;
                        okay::visibility::RenderViewFovY() = p.fovY;
                        const std::uint32_t* got = nullptr;
                        if (okRenderer) {
                            const float clearP[4] = {p.clearR, p.clearG, p.clearB, p.clearA};
                            const okay::platform::GLCurrent prevGL = pb->CurrentGL();
                            pb->ReleaseCurrent();
                            got = okRenderer->RenderScene(scene, p.vp, p.eye, p.w, p.h, clearP, p.ignore);
                            pb->RestoreGL(prevGL);
                        }
                        if (!got && cfg.gpu && (d3d12Ready || d3dReady || glReady) && gpuFails < 3) {
#if defined(_WIN32)
                            if (!got && d3d12Ready && d3d12Renderer) {
                                d3d12Renderer->SetReadbackStream(-1);   // stacked cameras are composited now: this frame's pixels
                                got = d3d12Renderer->RenderToPixels(scene, p.vp, p.eye, p.w, p.h, 4,
                                                                    p.clearR, p.clearG, p.clearB, p.clearA, p.ignore);
                            }
                            if (!got && d3dReady && d3dRenderer)
                                got = d3dRenderer->RenderToPixels(scene, p.vp, p.eye, p.w, p.h, 4,
                                                                  p.clearR, p.clearG, p.clearB, p.clearA, p.ignore);
#endif
                            if (!got && glReady && glRenderer && glWindow && glCtx) {
                                if (glWindow->MakeCurrent()) {
                                    got = glRenderer->RenderToPixels(scene, p.vp, p.eye, p.w, p.h, 4,
                                                                     p.clearR, p.clearG, p.clearB, p.clearA, p.ignore);
                                    okay::platform::Default()->ReleaseCurrent();
                                }
                            }
                        }
                        if (!got) {
                            static Raster stackR[4];
                            static std::vector<std::uint32_t> stackD[4];
                            static int stackN = 0;
                            const int s = stackN++ & 3;
                            got = RenderMeshesSS(stackR[s], stackD[s], scene, p.vp, p.eye, p.w, p.h, 1, p.ignore);
                        }
                        okay::SkyPassEnabled() = prevSky;
                        okay::RenderCullingMask() = prevMask;
                        okay::visibility::RenderViewFovY() = prevFov;
                        return got;
                    };
                    if (okay::CompositeCameraStack(stackPlan, onePass, stackHold)) {
                        px = stackHold.data();
                        vx = 0; vy = 0; vw = w; vh = h; fullView = true;
                    }
                }
                // GPU path first: D3D11 (Windows) then OpenGL, each rendering to an
                // offscreen target and reading back RGBA8. A self-heal counter disables
                // the GPU path after repeated failures so the game is never stuck.
                const char* rendererUsed = nullptr;   // which renderer drew this frame (shown in the F3 overlay)
                // The painter texture that shows the 3D frame, at the frame's size.
                auto ensureMesh3DTex = [&]() {
                    if (mesh3DTex && mesh3DW == vw && mesh3DH == vh) return;
                    if (mesh3DTex) renderer->DestroyTexture(mesh3DTex);
                    okay::platform::TextureDesc td;
                    td.width = vw; td.height = vh; td.streaming = true;
                    td.target = d3dShared || okDirect;   // Direct3D 11: a render-target view lets the renderer write it directly
                    mesh3DTex = renderer->CreateTexture(td, nullptr);
                    mesh3DW = vw; mesh3DH = vh;
                };
                // OpenGL with no read-back: the renderer's context shares textures with the OpenGL painter's, so the frame is
                // drawn straight into mesh3DTex (docs/rendering/rhi.md, "Presentation"). Not when the CPU needs the pixels: a
                // camera stack composited on the CPU, the colour vision filter, a camera that also writes a render texture.
                bool direct = false;
                const bool cpuNeedsPixels = px || okay::Accessibility::Get().colorblind != okay::ColorblindMode::None ||
                                            (cam && !cam->renderTarget.empty());
#if defined(_WIN32)
                // Direct3D 11 with no read-back: the renderer shares the Direct3D 11 painter's device and draws (resolves) the frame
                // into mesh3DTex on the same immediate context; the painter shows it and presents through its swap chain.
                if (cfg.gpu && d3dShared && !cpuNeedsPixels && d3dReady && d3dRenderer && !d3d12Ready && gpuFails < 3) {
                    ensureMesh3DTex();
                    if (void* dst = mesh3DTex ? renderer->D3D11Texture(mesh3DTex) : nullptr) {   // the painter's queued draws go first
                        direct = d3dRenderer->RenderToTexture(scene, vp, camPos, vw, vh, 4, 0.0f, 0.0f, 0.0f, 0.0f, dst, ignore);
                        if (direct) renderer->D3D11TextureWritten(mesh3DTex);
                    }
                    if (direct) { rendererUsed = "Direct3D 11 (GPU, no read-back)"; gpuFails = 0; gpuParticles = true; }
                    else {   // the read-back path from now on (the renderer stays on the shared device)
                        d3dShared = false;
                        pb->Log("Direct3D 11: drawing the 3D frame straight into the painter's texture failed; reading it back instead.");
                    }
                }
#endif
                if (!direct && cfg.gpu && glShared && !cpuNeedsPixels && glReady && glRenderer && glWindow && glCtx && gpuFails < 3
#if defined(_WIN32)
                    && !d3d12Ready && !d3dReady
#endif
                ) {
                    ensureMesh3DTex();
                    if (const unsigned name = mesh3DTex ? renderer->GLTextureName(mesh3DTex) : 0u) {
                        void* painterDone = renderer->GLFence();   // the painter's queued draws (last frame's read of mesh3DTex) first
                        void* frameDone = nullptr;
                        if (glWindow->MakeCurrent()) {
                            direct = glRenderer->RenderToGLTexture(scene, vp, camPos, vw, vh, 4, 0.0f, 0.0f, 0.0f, 0.0f, name,
                                                                   painterDone, painterDone ? &frameDone : nullptr, ignore);
                            okay::platform::Default()->ReleaseCurrent();
                        } else frameDone = painterDone;   // not drawn: the painter waits on (and deletes) its own fence
                        renderer->GLTextureWritten(mesh3DTex, frameDone);
                    }
                    if (direct) { rendererUsed = "OpenGL (GPU, no read-back)"; gpuFails = 0; gpuParticles = true; }
                    else {   // the read-back path from now on
                        glShared = false;
                        pb->Log("OpenGL: drawing the 3D frame straight into the painter's texture failed; reading it back instead.");
                    }
                }
#if defined(_WIN32)
                // OKAY_RENDERER_DIRECT=1: OkayRenderer on the painter's Direct3D 11 device, straight into mesh3DTex (no read-back).
                if (!direct && !px && okRenderer && okDirect && !cpuNeedsPixels && okRenderer->GetDevice()) {
                    ensureMesh3DTex();
                    if (void* dst = mesh3DTex ? renderer->D3D11Texture(mesh3DTex) : nullptr) {   // the painter's queued draws go first
                        const float clear0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                        okay::okr::PresentTarget to;
                        to.kind = okay::okr::PresentTarget::Kind::HostTexture;
                        to.texture = (std::uint64_t)(std::uintptr_t)dst;
                        okRenderer->SetDrawParticles(stackPlan.singleFullFrame);
                        direct = okRenderer->PresentScene(scene, vp, camPos, vw, vh, clear0, to, ignore, 4);
                        if (direct) renderer->D3D11TextureWritten(mesh3DTex);
                    }
                    if (direct) {
                        static std::string okDirectLabel;
                        okDirectLabel = okRenderer->FrameLabel() + ", no read-back";
                        rendererUsed = okDirectLabel.c_str();
                        gpuParticles = stackPlan.singleFullFrame;
                    } else {   // read back from now on
                        okDirect = false;
                        pb->Log("OkayRenderer: drawing the 3D frame straight into the painter's texture failed; reading it back instead.");
                    }
                }
#endif
                if (!direct && !px && okRenderer) {   // OkayRenderer first when it is on (OKAY_RENDERER)
                    const float clear0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    const okay::platform::GLCurrent prevGL = pb->CurrentGL();
                    pb->ReleaseCurrent();
                    // As the GL and Direct3D 11 renderers: 4x MSAA, particles inside the frame for a single full camera
                    // (on the device; the software fallback leaves them to the CPU billboards below).
                    okRenderer->SetDrawParticles(stackPlan.singleFullFrame);
                    px = okRenderer->RenderScene(scene, vp, camPos, vw, vh, clear0, ignore, 4);
                    pb->RestoreGL(prevGL);
                    static std::string okLabel;
                    okLabel = okRenderer->FrameLabel();
                    if (px) {
                        rendererUsed = okLabel.c_str();
                        gpuParticles = stackPlan.singleFullFrame && okRenderer->GetDevice() != nullptr;
                    }
                }
                if (!direct && !px && cfg.gpu && (d3d12Ready || d3dReady || glReady) && gpuFails < 3) {
#if defined(_WIN32)
                    if (!px && d3d12Ready && d3d12Renderer) {
                        // The single camera's frame streams: the newest frame the GPU has finished, no wait for this one.
                        d3d12Renderer->SetReadbackStream(0);
                        px = d3d12Renderer->RenderToPixels(scene, vp, camPos, vw, vh, 4,
                                                           0.0f, 0.0f, 0.0f, 0.0f, ignore);
                        if (px) rendererUsed = "Direct3D 12 (GPU)";
                    }
                    if (!px && d3dReady && d3dRenderer) {
                        px = d3dRenderer->RenderToPixels(scene, vp, camPos, vw, vh, 4,
                                                         0.0f, 0.0f, 0.0f, 0.0f, ignore);
                        if (px) { rendererUsed = "Direct3D 11 (GPU)"; gpuParticles = true; }
                    }
#endif
                    if (!px && glReady && glRenderer && glWindow && glCtx) {
                        if (glWindow->MakeCurrent()) {
                            px = glRenderer->RenderToPixels(scene, vp, camPos, vw, vh, 4,
                                                            0.0f, 0.0f, 0.0f, 0.0f, ignore);
                            okay::platform::Default()->ReleaseCurrent();
                            if (px) { rendererUsed = "OpenGL (GPU)"; gpuParticles = true; }
                        }
                    }
                    if (!px) ++gpuFails; else gpuFails = 0;
                    (void)mesh3DGpu;
                }
                // Software fallback: native-resolution z-buffered raster (FXAA handles
                // edge AA). 2x supersampling is 4x the pixels — off by default.
                static std::vector<std::uint32_t> mesh3DDown;
                // GPU renderers don't read back depth, so particle occlusion is off for
                // them; the software path (next line) fills + validates the depth buffer.
                SceneOcclusionDepth().valid = false;
                if (!px && !direct) {
                    px = RenderMeshesSS(mesh3D, mesh3DDown, scene, vp, camPos, vw, vh,
                                        cfg.antialias < 1 ? 1 : cfg.antialias, ignore);
                    rendererUsed = !cfg.gpu ? "SOFTWARE (CPU; GPU switched off in the config)"
                                 : gpuFails >= 3 ? "SOFTWARE (CPU; the GPU renderer failed 3 times and is not retried)" : "SOFTWARE (CPU; no GPU renderer started)";
                }
                if (rendererUsed) okay::FrameOverlay::RendererName() = rendererUsed;
                if (px && cam && !cam->renderTarget.empty() && stackPlan.singleFullFrame)
                    okay::StoreCameraTarget(cam->renderTarget, px, vw, vh);
                if (px || direct) {
                    ensureMesh3DTex();
                    if (px && okay::Accessibility::Get().colorblind != okay::ColorblindMode::None) {   // colour vision filter over the 3D frame
                        static std::vector<std::uint32_t> a11yFrame;
                        a11yFrame.assign(px, px + (std::size_t)vw * (std::size_t)vh);
                        okay::Accessibility::FilterFrame((std::uint8_t*)a11yFrame.data(), a11yFrame.size());
                        px = a11yFrame.data();
                    }
                    if (px) renderer->UpdateTexture(mesh3DTex, nullptr, px, vw * 4);   // the read-back / software frame (direct: already there)
                    if (fullView) renderer->Copy(mesh3DTex, nullptr, nullptr);
                    else {   // outside the camera's rect stays black, like an empty screen area
                        renderer->SetDrawColor(0, 0, 0, 255);
                        const ui2d::Rect bars[4] = {{0, 0, w, vy}, {0, vy + vh, w, h - vy - vh},
                                                  {0, vy, vx, vh}, {vx + vw, vy, w - vx - vw, vh}};
                        for (const ui2d::Rect& b : bars) if (b.w > 0 && b.h > 0) renderer->FillRect((const ui2d::Rect*)&b);
                        const ui2d::Rect dst{vx, vy, vw, vh};
                        renderer->Copy(mesh3DTex, nullptr, (const ui2d::Rect*)&dst);
                    }
                }
                // Depth occlusion on the GPU color path: the GPU renderers don't read
                // their depth back, so when one of them drew the frame, run a cheap
                // HALF-resolution software depth pre-pass to fill the occlusion buffer so
                // particles still hide behind geometry. Only pay it when particles exist.
                if (!SceneOcclusionDepth().valid) {
                    // (or lines / trails: they hide behind geometry the same way). A particle system with no live particle does
                    // not count: the Voxel Digger's dust object exists from the first dig on and made every later frame pay for this pass.
                    const bool anyParticles = okay::SceneHasOverlayNeedingDepth(scene, gpuParticles);   // GPU particles: lines and trails only
                    if (anyParticles) {
                        static Raster occWork; static std::vector<std::uint32_t> occDown;
                        int hw = w > 1 ? std::min(w / 2, 427) : 1, hh = h > 1 ? std::max(1, hw * h / std::max(1, w)) : 1;   // half resolution, but never above 427 wide: a coarse depth test is enough for particles
                        FillOcclusionDepth(occWork, occDown, scene, vp, camPos, hw, hh, ignore);
                    }
                }
                // Particles in 3D: camera-facing billboards projected with the camera
                // (the 2D quad path below only runs for orthographic scenes, so 3D games
                // showed no particles at all). Collected, depth-sorted back-to-front, and
                // drawn as soft volumetric puffs so the 3D particle motion reads as depth. Not when the GPU renderer drew them.
                if (!gpuParticles) {
                    // len/wid = half-extents along/across the billboard; ang = long-axis angle (deg).
                    struct PP { float depth, sx, sy, len, wid, ang; ui2d::RGBA col; ui2d::Tex tex; bool stretch; };
                    std::vector<PP> pp;
                    for (const auto& up : scene.Objects()) {
                        auto* ps = up->GetComponent<ParticleSystem>();
                        if (!ps || !up->active || UIHidden(up.get())) continue;
                        ui2d::Tex ptex = ps->texture.empty() ? nullptr
                                            : GetTexture(renderer, ps->texture);
                        const bool stretchMode = ps->renderMode == ParticleSystem::RenderMode::Stretch;
                        for (const auto& p : ps->Particles()) {
                            if (!p.alive) continue;
                            Vec4 c = vp * Vec4{p.position, 1.0f};
                            if (c.w <= 0.05f) continue;
                            float sx = w * 0.5f + (c.x / c.w) * w * 0.5f;
                            float sy = h * 0.5f - (c.y / c.w) * h * 0.5f;
                            if (ParticleOccluded(sx / w, sy / h, c.w)) continue;  // hidden behind geometry
                            float rad = p.size * 0.5f / c.w * w * 0.5f;
                            if (rad < 1.0f) rad = 1.0f; if (rad > 400.0f) rad = 400.0f;
                            ui2d::RGBA col{(std::uint8_t)(p.color.r*255), (std::uint8_t)(p.color.g*255),
                                          (std::uint8_t)(p.color.b*255), (std::uint8_t)(p.color.a*255)};
                            float len = rad, ang = p.rotation; bool stretched = false;
                            float speed = std::sqrt(p.velocity.x*p.velocity.x + p.velocity.y*p.velocity.y + p.velocity.z*p.velocity.z);
                            if (stretchMode && speed > 1e-3f) {
                                Vec3 vn = p.velocity * (1.0f / speed);
                                Vec4 c2 = vp * Vec4{p.position + vn, 1.0f};
                                if (c2.w > 0.05f) {
                                    float s2x = w * 0.5f + (c2.x / c2.w) * w * 0.5f;
                                    float s2y = h * 0.5f - (c2.y / c2.w) * h * 0.5f;
                                    float dx = s2x - sx, dy = s2y - sy, dl2 = std::sqrt(dx*dx + dy*dy);
                                    if (dl2 > 1e-3f) {
                                        ang = std::atan2(dy, dx) * 57.29578f;
                                        len = rad * (1.0f + ps->stretchScale * speed);
                                        stretched = true;
                                    }
                                }
                            }
                            pp.push_back({c.w, sx, sy, len, rad, ang, col, ptex, stretched});
                        }
                    }
                    std::sort(pp.begin(), pp.end(), [](const PP& a, const PP& b){ return a.depth > b.depth; });
                    for (const PP& q : pp) {
                        if (q.tex) {
                            // Rotated, tinted sprite — elongated along velocity in stretch mode.
                            renderer->SetTextureColorMod(q.tex, q.col.r, q.col.g, q.col.b);
                            renderer->SetTextureAlphaMod(q.tex, q.col.a);
                            renderer->SetTextureBlendMode(q.tex, okay::platform::BlendMode::Blend);
                            ui2d::FRect dst{q.sx - q.len, q.sy - q.wid, q.len * 2.0f, q.wid * 2.0f};
                            renderer->CopyExF(q.tex, nullptr, (const ui2d::FRect*)&dst, q.ang, nullptr, ui2d::FlipNone);
                        } else if (q.stretch) {
                            // Untextured streak: a thick line along the velocity.
                            float a = q.ang * 0.01745329f, cx = std::cos(a) * q.len, cy = std::sin(a) * q.len;
                            MMThickLine(renderer, q.sx - cx, q.sy - cy, q.sx + cx, q.sy + cy, q.wid * 2.0f, q.col);
                        } else {
                            ui2d::RGBA halo = q.col; halo.a = (std::uint8_t)(q.col.a / 3);   // soft outer glow
                            MMFillCircle(renderer, (int)q.sx, (int)q.sy, (int)(q.wid * 1.6f), halo);
                            MMFillCircle(renderer, (int)q.sx, (int)q.sy, (int)q.wid, q.col);  // bright core
                        }
                    }
                }
                // Line and Trail Renderers: ribbons built on the CPU, blended over the image like the particles.
                DrawLineDraws(renderer, scene, vp, camPos, (float)vx, (float)vy, (float)vw, (float)vh, ignore,
                              RenderCullingMask(), SceneOcclusionDepth().valid ? &ParticleOccluded : nullptr);
            }
        } else {
            float ortho = cam ? cam->EffectiveOrthoSize() : 5.0f;
            Vec3 camPos = (cam && cam->transform) ? cam->RenderPosition() : Vec3::Zero;
            float scale = h / (2.0f * ortho);
            // Tilemaps first, behind every sprite (the touch editor's picture draws them the same way): each non-empty
            // cell is its tile set picture's cell (Tilemap::TileUv), or a coloured quad when there is no picture.
            renderer->SetBlendMode(okay::platform::BlendMode::Blend);
            for (const auto& up : scene.Objects()) {
                auto* tm = up->GetComponent<Tilemap>();
                if (!tm || !up->active || UIHidden(up.get())) continue;
                ui2d::Tex tiles = tm->tileset.empty() ? nullptr : GetTexture(renderer, tm->tileset);
                if (tiles) renderer->SetTextureScaleMode(tiles, okay::platform::ScaleMode::Nearest);   // crisp pixel tiles
                for (int y = 0; y < tm->Height(); ++y)
                    for (int x = 0; x < tm->Width(); ++x) {
                        int id = tm->GetTile(x, y);
                        if (id == 0) continue;
                        float u0, v0, u1, v1;
                        if (tiles && tm->TileUv(id, u0, v0, u1, v1)) {
                            const Vec3 c = tm->CellToWorld(x, y);
                            const float hs = tm->tileSize * 0.5f;
                            const Vec3 corners[4] = {{c.x - hs, c.y - hs, c.z}, {c.x + hs, c.y - hs, c.z}, {c.x + hs, c.y + hs, c.z}, {c.x - hs, c.y + hs, c.z}};
                            float tuv[4][2];   // the tile's own turn (flips and quarter turns) decides which picture corner each corner reads
                            Tilemap::TileCornerUv(tm->GetTileFlags(x, y), u0, v0, u1, v1, tuv);
                            const ui2d::FPoint uv[4] = {{tuv[0][0], tuv[0][1]}, {tuv[1][0], tuv[1][1]}, {tuv[2][0], tuv[2][1]}, {tuv[3][0], tuv[3][1]}};
                            ui2d::Vertex vtx[4];
                            for (int k = 0; k < 4; ++k) {
                                const ui2d::Point sp = W2S(corners[k], camPos, scale, w, h);
                                vtx[k] = ui2d::Vertex{{(float)sp.x, (float)sp.y}, ui2d::RGBA{255, 255, 255, 255}, uv[k]};
                            }
                            const int idx[6] = {0, 1, 2, 0, 2, 3};
                            renderer->Geometry(tiles, (const ui2d::Vertex*)vtx, 4, idx, 6);
                            continue;
                        }
                        FillWorldQuad(renderer, tm->CellToWorld(x, y), tm->tileSize,
                                      tm->tileSize, camPos, scale, w, h, TileColor(id));
                    }
            }

            // Gather active sprites and draw back-to-front by sort key — sorting
            // layer first, then order-in-layer (stable, so same-key sprites keep
            // scene order). Enables layered 2D scenes.
            std::vector<GameObject*> sprites;
            for (const auto& up : scene.Objects())
                if (up->active && up->GetComponent<SpriteRenderer>()) sprites.push_back(up.get());
            std::stable_sort(sprites.begin(), sprites.end(), [](GameObject* a, GameObject* b) {
                return a->GetComponent<SpriteRenderer>()->SortKey() <
                       b->GetComponent<SpriteRenderer>()->SortKey();
            });
            for (GameObject* obj : sprites) {
                auto* sr = obj->GetComponent<SpriteRenderer>();
                // Rotate/scale the sprite quad through the full transform so 2D
                // games can spin and skew sprites, not just place axis-aligned ones.
                Mat4 model = obj->transform->LocalToWorldMatrix();
                float hx = sr->size.x * 0.5f, hy = sr->size.y * 0.5f;
                Vec3 corners[4] = {{-hx, -hy, 0}, {hx, -hy, 0}, {hx, hy, 0}, {-hx, hy, 0}};
                ui2d::RGBA col{(std::uint8_t)(sr->color.r * 255), (std::uint8_t)(sr->color.g * 255),
                              (std::uint8_t)(sr->color.b * 255), (std::uint8_t)(sr->color.a * 255)};
                // Texture coords map the image upright onto the quad corners
                // (corner 3 = top-left in world = texture uvMin). Honors the
                // sprite's uv sub-region so sprite sheets / atlases work.
                ui2d::Tex tex = GetTexture(renderer, sr->texture);
                if (tex) renderer->SetTextureScaleMode(tex, sr->texFilter == SpriteRenderer::TexFilter::Pixel ? okay::platform::ScaleMode::Nearest : okay::platform::ScaleMode::Linear);
                float u0 = sr->uvMin.x, v0 = sr->uvMin.y, u1 = sr->uvMax.x, v1 = sr->uvMax.y;
                if (sr->flipX) std::swap(u0, u1);
                if (sr->flipY) std::swap(v0, v1);
                const ui2d::FPoint uv[4] = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
                ui2d::Vertex vtx[4];
                for (int k = 0; k < 4; ++k) {
                    Vec3 wpos = model.MultiplyPoint(corners[k]);
                    ui2d::Point s = W2S(wpos, camPos, scale, w, h);
                    vtx[k] = ui2d::Vertex{{(float)s.x, (float)s.y}, col, uv[k]};
                }
                const int idx[6] = {0, 1, 2, 0, 2, 3};
                renderer->Geometry(tex, (const ui2d::Vertex*)vtx, 4, idx, 6);
            }

            // Drop-zone highlight: tint a zone while a valid item hovers it.
            renderer->SetBlendMode(okay::platform::BlendMode::Blend);
            for (const auto& up : scene.Objects()) {
                auto* dz = up->GetComponent<DropZone>();
                auto* sr = up->GetComponent<SpriteRenderer>();
                if (!dz || !sr || !up->active || !dz->IsHovered()) continue;
                Vec3 ls = up->transform->LossyScale();
                FillWorldQuad(renderer, up->transform->Position(),
                              sr->size.x * ls.x, sr->size.y * ls.y,
                              camPos, scale, w, h, ui2d::RGBA{255, 255, 255, 70});
            }

            // Particle systems: draw each live particle as a small fading quad.
            for (const auto& up : scene.Objects()) {
                auto* ps = up->GetComponent<ParticleSystem>();
                if (!ps || !up->active || UIHidden(up.get())) continue;
                for (const auto& p : ps->Particles()) {
                    if (!p.alive) continue;
                    ui2d::RGBA col{(std::uint8_t)(p.color.r * 255), (std::uint8_t)(p.color.g * 255),
                                  (std::uint8_t)(p.color.b * 255), (std::uint8_t)(p.color.a * 255)};
                    FillWorldQuad(renderer, p.position, p.size, p.size,
                                  camPos, scale, w, h, col);
                }
            }
            // Lines and trails in 2D, on the same mapping as the sprites.
            DrawLineDraws(renderer, scene, LineView2D(camPos, scale, (float)w, (float)h), camPos - Vec3{0, 0, 1000.0f},
                          0.0f, 0.0f, (float)w, (float)h, nullptr, cam ? cam->cullingMask : ~0, nullptr);
        }

        // World-space text only (sits with the 2D scene). Screen-space HUD text is
        // drawn LATER (after the UI widgets) so labels sit ON TOP of panels instead
        // of being hidden behind them — see the screen-space text pass below.
        {
            float ortho = cam ? cam->EffectiveOrthoSize() : 5.0f;
            Vec3 camPos = (cam && cam->transform) ? cam->RenderPosition() : Vec3::Zero;
            float scale = h / (2.0f * ortho);
            for (const auto& up : scene.Objects()) {
                auto* tr = up->GetComponent<TextRenderer>();
                if (!tr || !up->active || tr->screenSpace || UIHidden(up.get())) continue;
                // Shadow, outline, bold, italic and (with Rich Text on) the colour / bold / italic / size tags: the
                // engine's shared world-text drawing (okay/UI/UIRenderer.hpp).
                const float op = UIOpacity(up.get());   // canvas master fade
                const ui2d::Point o = W2S(up->transform->Position(), camPos, scale, w, h);
                ui2d::DrawWorldText(*renderer, *tr, (float)o.x, (float)o.y, tr->EffectivePixelSize() * scale, op);
            }
        }

        // In-game UI (screen space), drawn on top of everything: one sorted pass over
        // every widget (Canvas sortOrder, uiDrawOrder / type layer, hierarchy order),
        // done by the engine's UI renderer (okay::ui2d::RenderSceneUI) on this
        // SDL_Renderer.
        renderer->SetBlendMode(okay::platform::BlendMode::Blend);
        // World-space Canvas projection: hand the shared UI layout helpers a camera
        // projector for this frame so any widget under a world-space Canvas renders
        // (and hit-tests) in 3D. Cleared after the pass; screen-space UI is untouched.
        UIWorld().active = false;
        if (Camera* wcam = scene.mainCamera) {
            int ww = w, hh = h;
            UIWorld().active = true;
            UIWorld().screenW = (float)ww; UIWorld().screenH = (float)hh;
            if (wcam->gameObject && wcam->gameObject->transform)
                UIWorld().right = wcam->gameObject->transform->Right();
            UIWorld().project = [wcam, ww, hh](const Vec3& p, Vec2& out, float& depth) {
                return wcam->WorldToScreen(p, (float)ww, (float)hh, out, &depth);
            };
            UIWorld().rectOf = [ww, hh](GameObject* go, Vec2& o, Vec2& sz) {
                if (UIHidden(go)) return false;   // hidden canvas / inactive parent: not clickable
                return GetUIScreenRect(go, (float)ww, (float)hh, o, sz);
            };
            UIWorld().clipContains = [ww, hh](GameObject* go, const Vec2& p) { return UIClipHitTest(go, p, (float)ww, (float)hh); };
        }
        okay::Prof().End();   // Render.Submit
        okay::Prof().Begin("UI.Draw");
        ui2d::RenderSceneUI(scene, uiBatch, w, h);
        uiBatch.Flush();   // leaves no clip, scale 1

        // Optional FPS overlay (top-left) when enabled in build settings.
        if (showFpsVar.AsBool()) {   // Build Settings show_fps, or the debug.show_fps cvar
            // The loop's own REAL frame times over the last 30 frames (okay/Core/FrameOverlay.hpp), the numbers
            // the F3 panel shows. This used to read `dt`, the frame time cut to 0.1 s, so it never showed
            // under 10 FPS and a stall barely moved it.
            const std::string fpsText = okay::FrameOverlay::FpsLabel(loop);
            const char* buf = fpsText.c_str();
            float px = 2.0f;
            float tw = UITextW(buf, px);
            ui2d::Rect bg{4, 4, (int)(tw + 8), (int)(Font8x8::Height * px + 8)};
            renderer->SetDrawColor(0, 0, 0, 160);
            renderer->FillRect((const ui2d::Rect*)&bg);
            DrawText(renderer, buf, 8, 8, px, ui2d::RGBA{80, 255, 120, 255});
        }
        if (devPanels) {   // a development build says so on screen, with which build it is (release builds draw nothing)
            const std::string badge = "DEV  " + cfg.title + (cfg.version.empty() ? std::string() : "  v" + cfg.version + " build " + std::to_string(cfg.buildNumber));
            const float px = 2.0f;
            const float tw = UITextW(badge.c_str(), px);
            ui2d::Rect bg{4, h - (int)(Font8x8::Height * px + 8) - 4, (int)(tw + 8), (int)(Font8x8::Height * px + 8)};
            renderer->SetDrawColor(0, 0, 0, 160);
            renderer->FillRect((const ui2d::Rect*)&bg);
            DrawText(renderer, badge.c_str(), 8, bg.y + 4, px, ui2d::RGBA{255, 200, 80, 255});
        }
        if (Cursor::IsLocked() || Cursor::IsConfined() || cursorReleased) {
            const char* hint = cursorReleased ? "Click to capture the cursor" : "Esc to release the cursor";
            float px = 2.0f;
            float tw = UITextW(hint, px);
            int x = (int)(w * 0.5f - tw * 0.5f);
            int y = h - (int)(Font8x8::Height * px) - 12;
            if (x < 8) x = 8;
            ui2d::Rect bg{x - 4, y - 4, (int)(tw + 8), (int)(Font8x8::Height * px + 8)};
            renderer->SetDrawColor(0, 0, 0, 140);
            renderer->FillRect((const ui2d::Rect*)&bg);
            DrawText(renderer, hint, (float)x, (float)y, px, ui2d::RGBA{230, 245, 230, 230});
        }
        UIWorld().active = false;   // end of the frame's world-space UI projection
#ifdef OKAY_HAVE_OKAYUI
        // Scripts drew their UI during scene.Update (via the bridge); add the optional
        // F1 "Test UI" panel on top, then flush the whole OkayUI frame here so it
        // composites above the game.
        if (g_testUI) { okay_testui::Panel(24.0f, 24.0f); okay_testui::Showcase(390.0f, 24.0f); }
        static bool toastDemo = false;   // dev screenshot hook
        if (!toastDemo && std::getenv("OKAY_TESTUI")) { toastDemo = true; OkayUI::Toast("Match found - joining EU 1", 1, 30.0f); OkayUI::Toast("Maya invited you to play", 0, 30.0f); }
        static int acWarnPoll = 0;   // the server's anti-cheat warned this player: a toast (checked twice a second or so)
        if (++acWarnPoll % 30 == 0)
            if (okay::NetworkManager* acNm = scene.FindObjectOfType<okay::NetworkManager>())
                if (acNm->AntiCheatWarnings() > acWarningsShown) { acWarningsShown = acNm->AntiCheatWarnings(); OkayUI::Toast(acNm->AntiCheatWarning().c_str(), 1, 8.0f); }
        DrawServerBrowserWindow(scene, window);   // net_browser_open(): the in-game "Find a server" window
        DrawMatchmakingBanner(window);            // net_queue_join() / Find match: progress + Cancel
        // F3 performance HUD — a real in-engine use of OkayUI (stat lines, FPS graph, and a scrollable
        // list of scene objects). The numbers are the loop's own (okay/Core/FrameOverlay.hpp, from
        // GameLoop::Stats()): REAL frame times over the last 240 frames (a stall reads as the stall it was,
        // not the 0.1 s the game stepped), plus the time scale, hit stop, debug scale and pause reasons. The
        // editor's Game view shows the same lines.
        if (runState.overlay != okay::player::Overlay::Off) {
            const int g_statsPage = runState.overlay == okay::player::Overlay::Systems ? 1 : 0;
            std::vector<std::string> overlayLines = okay::FrameOverlay::Lines(loop);
            for (const std::string& pl : okay::PlayerDebug::Lines(scene)) overlayLines.push_back(pl);   // the local player's ground, slope and speed
            std::vector<float> plot = okay::FrameOverlay::RecentFps(loop.Stats(), 90);   // chronological
            if (g_statsPage == 1) {   // page 2: which system eats the frame (ms each) + the last 120 frame times
                overlayLines = okay::SystemCost::Lines(okay::Prof());
                plot = okay::SystemCost::Plot(okay::Prof());
            }

            OkayUI::Begin(g_statsPage == 1 ? "Systems  (F3: next page)" : "Performance  (F3: systems page)", 24.0f, 24.0f, 340.0f, 556.0f);   // tall enough for the overlay lines, the graph and a short object list
            for (const std::string& ol : overlayLines) OkayUI::Text(ol.c_str());
            char line[64];
            std::snprintf(line, sizeof(line), "%d", (int)scene.Objects().size());
            OkayUI::LabelText("Objects", line);
            OkayUI::SeparatorText(g_statsPage == 1 ? "Frame ms (last 120 frames)" : "FPS (last 90 frames)");
            OkayUI::PlotLines("", plot.data(), (int)plot.size(), 0.0f, 0.0f, 56.0f);   // no label: OkayUI draws "##" ids as text
            OkayUI::SeparatorText("Scene objects");
            if (OkayUI::BeginChild("##objs", 0.0f, 64.0f, true)) {
                for (const auto& up : scene.Objects())
                    if (up) OkayUI::BulletText(up->name.c_str());
            }
            OkayUI::EndChild();
            OkayUI::End();
        }
        // The on-screen error list (okay::player::SetErrorListOpen, a touch button in the app): script errors with their line and
        // column, scenes that did not load and missing files, from the log, repeats counted once.
        if (runState.errorListOpen) {
            int ew = 0, eh = 0; renderer->OutputSize(&ew, &eh);
            const float lw = std::min(640.0f, (float)ew - 48.0f), lh = std::min(280.0f, (float)eh * 0.45f);
            OkayUI::Begin("Errors", 24.0f, (float)eh - lh - 24.0f, lw, lh);
            const std::vector<okay::player::ErrorItem> errs = okay::player::Errors(40);
            if (errs.empty()) OkayUI::Text("No errors.");
            for (const okay::player::ErrorItem& it : errs) {
                std::string row = std::string(okay::player::KindName(it.kind)) + (it.warning ? " warning" : "");
                if (it.line > 0) row += " (line " + std::to_string(it.line) + (it.column > 0 ? ", column " + std::to_string(it.column) : std::string()) + ")";
                row += ": " + it.message;
                if (it.repeat > 1) row += "  x" + std::to_string(it.repeat);
                if (it.warning) OkayUI::TextColored(240, 200, 120, row.c_str());
                else OkayUI::TextColored(255, 130, 120, row.c_str());
            }
            if (!errs.empty() && OkayUI::Button("Clear")) okay::player::ClearErrors();
            OkayUI::End();
        }
        // The network stats overlay (NetworkManager::showStatsOverlay, net.show_stats, Show Network Stats): top right.
        if (okay::NetworkManager* netOverlay = okay::NetworkManager::OverlayManager()) {
            const std::vector<std::string> netLines = netOverlay->StatsLines();
            if (!netLines.empty()) {
                int ow = 0, oh = 0; renderer->OutputSize(&ow, &oh);
                OkayUI::Begin("Network", (float)ow - 344.0f, 24.0f, 320.0f, 44.0f + 18.0f * (float)netLines.size());
                for (const std::string& nl : netLines) OkayUI::Text(nl.c_str());
                OkayUI::End();
            }
        }
        {
            int uw = 0, uh = 0; renderer->OutputSize(&uw, &uh);
            OkayUI::EndFrameData(uw, uh);
            uiFrame->Draw(OkayUI::GetDrawData());
        }
        pb->StartTextInput();   // keep text flowing for OkayUI text fields
#endif
        okay::Prof().End();   // UI.Draw
        // Minecraft-style inventory hotbar / backpack (under the loading screen).
        for (const auto& up : scene.Objects()) {
            auto* ui = up ? up->GetComponent<InventoryUI>() : nullptr;
            if (!ui) continue;
            DrawInventoryUI(renderer, *ui);
            break;
        }
        for (const auto& up : scene.Objects()) {
            auto* gui = up ? up->GetComponent<GridInventoryUI>() : nullptr;
            if (!gui) continue;
            DrawGridInventory(renderer, *gui);
            break;
        }
        for (const auto& up : scene.Objects()) {
            auto* cs = up ? up->GetComponent<CraftingStation>() : nullptr;
            if (!cs || !cs->open) continue;   // the open one (only the nearest opens), not just the first
            DrawCrafting(renderer, *cs);
            break;
        }
        for (const auto& up : scene.Objects()) {
            auto* ce = up ? up->GetComponent<ChestInventory>() : nullptr;
            if (!ce || !ce->open) continue;
            DrawChest(renderer, *ce);
            break;
        }
        // Loading-screen overlay: drawn on top of everything (and the UI) when active.
        for (const auto& up : scene.Objects()) {
            auto* ls = up ? up->GetComponent<LoadingScreen>() : nullptr;
            if (!ls || !ls->Active()) continue;
            ui2d::SetUIDefaultFont(okay::SceneUIFont(scene.uiFont));   // same text as the game's UI
            DrawLoadingScreen(renderer, *ls);
            ui2d::SetUIDefaultFont(nullptr);
            break;
        }
        // Cutscene overlay (letterbox bars, coloured fade, fade to black, subtitle).
        // Drawn here, after whichever renderer produced the frame, so it matches everywhere.
        if (SequencePlayer* sp = SequencePlayer::Playing(scene)) {
            int W = 0, H = 0; renderer->OutputSize(&W, &H);
            ui2d::SetUIDefaultFont(okay::SceneUIFont(scene.uiFont));
            DrawOverlayCmds(renderer, SequencePlayer::BuildOverlay(sp->Overlay(), (float)W, (float)H,
                                                                    !CaptionOverlay::Any(&scene)));
            ui2d::SetUIDefaultFont(nullptr);
        }
        // Post: screen-space vignette (on top of the scene + UI, under nothing),
        // unless the GPU post chain already drew it into the frame.
        if (!okay::PostVignetteHandled()) DrawVignette(renderer, scene.renderSettings.vignette);
        if (consoleOpen) {   // the ` console: the newest output lines and the typed line, over the top of the frame
            int cw = 0, chh = 0; renderer->OutputSize(&cw, &chh);
            const float px = 2.0f, lineH = Font8x8::Height * px + 4.0f;
            const int rows = std::max(2, (int)(chh * 0.4f / lineH));
            const std::size_t maxChars = (std::size_t)std::max(8.0f, (cw - 16) / (8.0f * px));
            ui2d::Rect bg{0, 0, cw, (int)(rows * lineH + 12)};
            renderer->SetDrawColor(8, 10, 14, 255);   // opaque: nothing underneath shows through the console text
            renderer->FillRect((const ui2d::Rect*)&bg);
            std::vector<std::string> lines = okay::consolehost::TailLines((std::size_t)rows - 1);
            lines.push_back("] " + consoleLine.text + "_");
            float y = bg.h - lines.size() * lineH - 4.0f;
            for (const std::string& l : lines) {
                const std::string shown = l.size() > maxChars ? l.substr(l.size() - maxChars) : l;
                const bool err = l.compare(0, 6, "error:") == 0;
                DrawText(renderer, shown, 8, y, px, err ? ui2d::RGBA{255, 120, 110, 255} : ui2d::RGBA{220, 230, 220, 255});
                y += lineH;
            }
        }
        { OKAY_PROFILE("Render.Present"); renderer->Present(); }
        okay::Prof().EndFrame((okay::platform::PerfCounter() - fStart) * 1000.0 / (double)okay::platform::PerfFrequency());
        runState.errors.NextFrame();
        if (opts) {   // Run(): this frame's numbers, the frame callback, the frame count
            okay::player::FrameStats& st = runState.last;
            ++st.frame;
            st.dt = measuredDt;
            st.overlayLines = okay::FrameOverlay::Lines(loop);
            st.systems.clear();
            for (const okay::SystemCost::Row& r : okay::SystemCost::Rows(okay::Prof())) st.systems.push_back({r.name, r.avgMs, r.peakMs});
            if (opts->onFrame && !opts->onFrame(st)) running = false;
            if (opts->frames > 0 && st.frame >= (std::uint64_t)opts->frames) running = false;
        }
#ifdef __EMSCRIPTEN__
        {   // The page hides its loading screen on the first frame; the prefs are written once they are quiet.
            static bool s_shown = false;
            if (!s_shown) { s_shown = true; EM_ASM({ if (Module['okayFirstFrame']) Module['okayFirstFrame'](); }); }
            if (s_webPrefs.Due(okay::platform::TicksMs() / 1000.0)) { Prefs::Save(prefsPath); s_webPrefs.Done(); }
        }
#endif

        // Optional frame-rate cap: sleep the remainder of the frame budget. Not in the browser: there a wait would
        // spin the page's only thread, so the cap is given to the browser's own frame loop below.
#ifndef __EMSCRIPTEN__
        int fpsCap = cfg.fpsCap;
        if (okay::hw::IsMobile(okay::hw::Current().device.form)) {
            // A phone or tablet: the battery rule (okay/Platform/MobilePower.hpp) picks the cap and the quality.
            okay::mobile::PowerInputs pin;
            pin.batteryLevel = okay::mobile::BatteryLevel();
            pin.charging = okay::mobile::Charging();
            pin.lowPowerMode = okay::mobile::LowPowerMode();
            pin.thermal = okay::mobile::Thermal();
            pin.secondsSinceInput = (float)((double)okay::platform::PerfCounter() / (double)okay::platform::PerfFrequency() - lastInputAt);
            pin.baseQuality = cfg.mobile.tierQuality[std::clamp((int)okay::mobile::Tier().profile, 0, 2)];
            const okay::mobile::PowerDecision pd = okay::mobile::DecidePower(pin, cfg.mobile.power);
            if (pd.fpsCap > 0 && (fpsCap <= 0 || pd.fpsCap < fpsCap)) fpsCap = pd.fpsCap;
            if (pd.quality != mobileQuality) { okay::DisplaySettings::SetQualityForThisRun(pd.quality); mobileQuality = pd.quality; pb->Log("Battery rule: " + pd.reason); }
        }
        if (fpsCap > 0) {
            double budget = 1.0 / fpsCap;
            double freq = (double)okay::platform::PerfFrequency();
            double elapsed = (okay::platform::PerfCounter() - fStart) / freq;
            double remain = budget - elapsed;
            if (remain > 0.0015) okay::platform::DelayMs((std::uint32_t)((remain - 0.0005) * 1000.0));
        }
#endif
    };

    // Drive the frame loop: the browser owns the loop on web (a blocking while
    // would freeze the tab), so register the frame with Emscripten there.
#ifdef __EMSCRIPTEN__
    (void)running;
    static auto* s_frame = &frame;
    // 0 = the browser's display rate (requestAnimationFrame); a frame-rate cap is the browser's timer at that rate.
    emscripten_set_main_loop([]() { (*s_frame)(); }, cfg.fpsCap > 0 ? cfg.fpsCap : 0, 1);
#else
    // Startup splash: show a logo over a solid colour, fading in and
    // out, before the game proper. Skippable with a key/click; closing quits.
    if (running && !cfg.splash.empty()) {
        if (ui2d::Tex stex = GetTexture(renderer, cfg.splash)) {
            std::uint64_t t0 = okay::platform::PerfCounter();
            const double dur = cfg.splashTime > 0.1f ? cfg.splashTime : 2.0;
            const double fade = std::min(0.5, dur * 0.3);
            bool done = false;
            while (running && !done) {
                double el = (double)(okay::platform::PerfCounter() - t0) / (double)okay::platform::PerfFrequency();
                if (el >= dur) break;
                okay::platform::Event e;
                while (pb->PollEvent(e)) {
                    if (e.type == okay::platform::EventType::Quit) { running = false; }
                    else if (e.type == okay::platform::EventType::KeyDown ||
                             e.type == okay::platform::EventType::MouseButtonDown) done = true;  // skip
                }
                double a = 1.0;
                if (el < fade) a = el / fade;
                else if (el > dur - fade) a = (dur - el) / fade;
                if (a < 0) a = 0; if (a > 1) a = 1;
                int w = 0, h = 0; renderer->OutputSize(&w, &h);
                renderer->SetDrawColor((std::uint8_t)cfg.splashBg[0], (std::uint8_t)cfg.splashBg[1], (std::uint8_t)cfg.splashBg[2], 255);
                renderer->Clear();
                int iw = 0, ih = 0; renderer->QueryTexture(stex, &iw, &ih);
                if (iw > 0 && ih > 0) {
                    double fit = std::min((double)w / iw, (double)h / ih) * 0.55;  // 55% of the window
                    int dw = (int)(iw * fit), dh = (int)(ih * fit);
                    ui2d::Rect dst{(w - dw) / 2, (h - dh) / 2, dw, dh};
                    renderer->SetTextureBlendMode(stex, okay::platform::BlendMode::Blend);
                    renderer->SetTextureAlphaMod(stex, (std::uint8_t)(a * 255));
                    renderer->Copy(stex, nullptr, (const ui2d::Rect*)&dst);
                }
                renderer->Present();
                okay::platform::DelayMs(8);
            }
        }
    }

    while (running) frame();
#endif
#if !defined(__EMSCRIPTEN__)
    okay::GameIpc::ClearPresence();   // friends stop seeing a game that has closed
#endif
    if (!acGuard.Findings().empty()) {   // the runtime checks' findings, sent once at the end
        std::string all;
        for (const okayac::Finding& f : acGuard.Findings()) all += f.check + ": " + f.detail + "\n";
        acFileReport(acGuard.Findings().front().check, all);
    }

    if (padStream.Capturing()) {
        std::string ferr;
        if (padStream.Flush(&ferr)) okay::Log::Info("[input] controller capture written (", padStream.Recorder().Capture().events.size(), " records)");
        else okay::Log::Error("[input] controller capture: ", ferr);
    }
    AudioMixer::SaveSettings();
    okay::devlog::Stop();
    Prefs::Save(prefsPath); // persist any prefs the game set this session
    okay::Scene::BeforeFileLoad() = nullptr;
    okay::liveupdates::Current() = okay::liveupdates::Hooks();
    live.Stop();   // a background check that is still running ends here (its partial download stays for next time)

    // OkayRenderer (bgfx) goes first, while the painter's textures and device it may draw into still exist; at the end of the
    // program bgfx::shutdown would run from a static destructor after bx's own statics are gone (the editor crashed so).
    runJobs.Stop();   // background work ends before the renderers, the audio device and the window go
    okRenderer = nullptr;
    okay::okr::ShutdownShared();

    if (mesh3DTex) renderer->DestroyTexture(mesh3DTex);
    if (bootTex) renderer->DestroyTexture(bootTex);   // the painter frees the textures it cached itself
    audioDev.reset();
#if defined(_WIN32)
    if (d3d12Renderer) { d3d12Renderer->Destroy(); delete d3d12Renderer; }
    if (d3dRenderer) { d3dRenderer->Destroy(); delete d3dRenderer; }
#endif
    if (glRenderer) {
        if (glWindow && glCtx) glWindow->MakeCurrent();
        glRenderer->Destroy(); delete glRenderer;
        okay::platform::Default()->ReleaseCurrent();
    }
    glWindow.reset();   // destroys its GL context, then the hidden window
#ifdef OKAY_HAVE_OKAYUI
    uiFrame.reset();      // it holds a texture of the painter
#endif
    painterOwner.reset();
    windowOwner.reset();
    pb->Shutdown();
    return 0;
}

namespace okay::player {

int RunCommandLine(int argc, char** argv) { return RunPlayer(argc, argv, nullptr); }

int Run(const RunOptions& options) {
    // The options as the command line the player reads (one parser for both), plus what has no flag (headless, frames, the callback).
    std::vector<std::string> words;
    words.push_back(options.programName.empty() ? std::string("okay-player") : options.programName);
    if (!options.gameDir.empty()) { words.push_back("--game-dir"); words.push_back(options.gameDir); }
    if (!options.scene.empty()) { words.push_back("--scene"); words.push_back(options.scene); }
    if (options.console) words.push_back("--console");
    for (const std::string& a : options.args) words.push_back(a);
    std::vector<char*> argv;
    for (std::string& w : words) argv.push_back(&w[0]);
    argv.push_back(nullptr);
    return RunPlayer((int)words.size(), argv.data(), &options);
}

}  // namespace okay::player
