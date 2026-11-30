// Run, not just compile: OkayConsole's home screen (console/src/HomeDraw.cpp over console/src/Home.hpp), drawn headless through
// OkayUI's Dear ImGui names at 1280 x 720, 1920 x 1080 and 3840 x 2160, with the launcher's own no-cover art (shared/CoverArt.cpp;
// the software test backend draws no textures). Nothing may crash or be dropped, the screen must be filled, a click on a tile asks
// to play it, the Settings page changes a value, words on the accent colour are readable (contrast 4.5:1 or more), and the pad's
// family changes the hint pictures. With OKAY_SHOT_DIR set it also saves numbered pictures of each state there (for the person,
// never goldens), starting at OKAY_SHOT_FIRST (default 1).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "HomeDraw.hpp"
#include "CoverArt.hpp"
#include "OkayTheme.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace okayuitest;
namespace C = okay::console;
namespace L = okay::launcherlayout;
namespace UI = OkayUI;

namespace {

C::Tile Game(const char* key, const char* title, const char* line, const char* about, C::TileAction a = C::TileAction::Play, float progress = -1.0f) {
    C::Tile t; t.key = key; t.title = title; t.line = line; t.about = about; t.action = a; t.progress = progress;
    return t;
}

void Fill(C::Model& m) {
    m.SetContent(C::Section::Home,
                 {Game("g1", "Starfall Drift", "Played 2 hours ago  \xC2\xB7  14 h", "Your exported game  \xC2\xB7  v1.0.3"),
                  Game("off", "OkaySpace Arena", "Update ready: v1.5.0", "New maps and a faster lobby.", C::TileAction::Update),
                  Game("g2", "Moss Garden", "Installing", "A calm puzzle game about growing a garden.", C::TileAction::Working, 0.42f),
                  Game("g3", "Neon Kart", "Web game", "Opens in your web browser", C::TileAction::PlayWeb),
                  Game("g4", "Cave Quest", "Played 6 days ago", "Your exported game"),
                  Game("g5", "Tiny Tactics", "Never played", "Your exported game"),
                  Game("g6", "Ocean Run", "Never played", "Installed game"),
                  Game("g7", "Last One", "Never played", "Installed game")},
                 {C::Card{"n1", "OkaySpace v2.910", "OkayConsole stage 1", 0, false},
                  C::Card{"n2", "8 games", "in your library", 0, false}});
    m.SetContent(C::Section::Library, {Game("g4", "Cave Quest", "Played 6 days ago", "Your exported game"), Game("g1", "Starfall Drift", "Played 2 hours ago", "")}, {});
    m.SetSettings({{"Display", {{"ui", "UI scale", "100%", true}, {"text", "Text size", "Normal", true}}},
                   {"Controllers", {{"pad0", "Player 1", "Xbox Wireless Controller", false}}},
                   {"Notifications", {}}, {"Power", {}}, {"Start-up", {}},
                   {"Account", {{"user", "Signed in as", "player_one", false}}},
                   {"About", {{"ver", "OkaySpace", "v2.910", false}}}});
}

C::Host MakeHost(okay::GlyphStyle style, bool pad) {
    C::Host h;
    h.accent = okaytheme::DesignAccent(UI::design::CurrentTokens());
    h.userName = "player_one"; h.clock = "14:05"; h.padActive = pad; h.padStyle = style; h.unread = 3;
    h.libraryNote = "Order: Recently played     Show: All games";
    const ImVec4 acc = h.accent;
    h.drawArt = [acc](ImDrawList* dl, const C::Tile& t, ImVec2 a, ImVec2 b, float r, bool bg) { okaycover::DrawCoverPlaceholder(dl, t.title, acc, a, b, r, 0, !bg); };
    return h;
}

}  // namespace

int main() {
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    int shot = std::getenv("OKAY_SHOT_FIRST") ? std::atoi(std::getenv("OKAY_SHOT_FIRST")) - 1 : 0;
    RUN_SUITE("port probe: OkayConsole home screen run headless");
    Reset(); UI::UseLauncherLook(true);
    C::Model m;
    C::WindowRect r; r.x = 100; r.y = 100; r.w = 1280; r.h = 800;
    m.Enter(r);
    Fill(m);
    C::Host host = MakeHost(okay::GlyphStyle::Xbox, true);
    // Words on the accent fill are white or the deep colour, whichever reads: at least 4.5:1 for the theme's accent.
    {
        const ImVec4 a = host.accent, white(1, 1, 1, 1);
        const float c = okaytheme::Luminance(a) > 0.55f ? okaytheme::Contrast(a, okaytheme::kDeep) : okaytheme::Contrast(a, white);
        std::printf("  contrast of the button words on the accent: %.2f:1\n", c);
        CHECK(c >= 4.5f);
    }
    C::Input pad;
    C::Command last;
    auto ui = [&] { last = C::Draw(m, host, pad); pad = C::Input(); };
    auto press = [&](const char* what, Sim& s) {
        const std::string w = what;
        pad.up = w == "up"; pad.down = w == "down"; pad.left = w == "left"; pad.right = w == "right"; pad.accept = w == "a";
        pad.back = w == "b"; pad.menu = w == "start"; pad.options = w == "y"; pad.nextTab = w == "rb"; pad.prevTab = w == "lb";
        pad.sort = w == "x"; pad.filter = w == "view";
        s.Frame(ui);
        return last;
    };
    auto save = [&](Sim& s, const char* name) {
        for (int i = 0; i < 40; ++i) s.Frame(ui);   // let the slide and the fade finish
        CHECK(UI::GetDrawData().dropped == 0);
        if (!shots) return;
        char path[512]; std::snprintf(path, sizeof(path), "%s/%02d_%s.png", shots, ++shot, name);
        CHECK(WritePng(path, s.Draw(18, 20, 26)));
        std::printf("  %s\n", path);
    };

    {
        Sim s(1920, 1080);
        s.Move(-10, -10);
        C::ResetAnimations();
        s.Frames(3, ui);
        const UI::DrawData d = UI::GetDrawData();
        CHECK(d.vertexCount > 1000 && d.dropped == 0);
        const Bitmap b = s.Draw(18, 20, 26);
        CHECK(CountNot(b, 0, 0, 1920, 1080, Rgba(18, 20, 26)) > 1920 * 1080 / 2);
        save(s, "okayconsole_home");
        press("down", s); save(s, "okayconsole_play_button_focused");
        press("up", s); press("right", s); press("right", s); save(s, "okayconsole_installing");
        press("start", s); save(s, "okayconsole_menu");
        CHECK(m.CurrentOverlay() == C::Overlay::Menu);
        press("down", s); press("down", s);
        CHECK(press("a", s).cmd == C::Cmd::Power);   // the program shows console/system's power list and its confirmation
        m.ShowOptions(-1, {{"Restart", 302, true}, {"Cancel", 399, true}}, "Restart the PC?", "Starfall Drift will close. 1 download will stop.", 1);
        CHECK(m.OverlayIndex() == 1);   // opens on Cancel
        save(s, "okayconsole_power_confirm");
        press("b", s);
        host.escapeProgress = 0.6f; save(s, "okayconsole_hold_to_return_ring"); host.escapeProgress = 0.0f;
        CHECK(press("y", s).cmd == C::Cmd::OpenOptions);
        press("b", s);
        host = MakeHost(okay::GlyphStyle::PlayStation, true);
        press("rb", s); save(s, "okayconsole_library_ps_family_hints");
        CHECK(press("x", s).cmd == C::Cmd::Sort);
        host = MakeHost(okay::GlyphStyle::Generic, false);
        press("rb", s); save(s, "okayconsole_store_stage2_placeholder");
        press("rb", s); press("rb", s); press("rb", s); save(s, "okayconsole_settings_keyboard_hints");
        press("a", s); press("down", s); save(s, "okayconsole_settings_text_size");
        const C::Command set = press("a", s);
        CHECK(set.cmd == C::Cmd::Setting && set.setting == "text");
        host.textScale = 1.3f;
        press("b", s); press("b", s);
        CHECK(m.CurrentSection() == C::Section::Home);
        save(s, "okayconsole_home_large_text");
        host.textScale = 1.0f;
        // The mouse: a click on the fourth tile asks to play it.
        s.Frames(40, ui);
        C::LayoutIn li; li.w = 1920; li.h = 1080; li.tileCount = 8; li.focus = m.TileIndex();
        for (int k = 0; k < (int)C::Section::Count; ++k) li.tabNames.push_back(C::SectionName((C::Section)k));
        const C::Layout lo = C::ComputeLayout(li, [](const std::string& t, float px) { return t.size() * px * 0.5f; });
        const L::Rect t3 = lo.tiles[3];
        s.Move(t3.x + 10 * lo.s.u, t3.y + t3.h * 0.5f); s.Frame(ui); s.Down(); s.Frame(ui); s.Up(); s.Frame(ui);
        CHECK(m.TileIndex() == 3);
        CHECK(last.cmd == C::Cmd::Primary && last.tile == 3);
        s.Move(-10, -10); s.Frames(2, ui);
    }
    for (const auto& sz : {std::pair<float, float>(1280, 720), std::pair<float, float>(3840, 2160)}) {
        Sim s(sz.first, sz.second);
        s.Move(-10, -10);
        host = MakeHost(okay::GlyphStyle::Xbox, true);
        C::ResetAnimations();
        s.Frames(3, ui);
        CHECK(UI::GetDrawData().vertexCount > 1000 && UI::GetDrawData().dropped == 0);
        save(s, sz.first < 1500 ? "okayconsole_home_1280x720" : "okayconsole_home_3840x2160");
    }
    { Sim tiny(200, 120); tiny.Frames(3, ui); }
    UI::UseLauncherLook(false);
    if (shots) std::printf("shots written to %s\n", shots);
    TEST_MAIN_RESULT();
}
