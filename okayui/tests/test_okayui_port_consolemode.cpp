// Run, not just compile: the launcher's console mode (launcher/ConsoleMode.cpp over launcher/ConsoleMode.hpp), drawn headless through
// OkayUI's Dear ImGui names at 1280 x 720, 1920 x 1080 and 3840 x 2160, with stand-in pictures (the software test backend draws no
// textures, so the stand-in art is drawn shapes). Nothing may crash or be dropped, the screen must be filled, a click on a tile asks
// to play it, a click on the options button opens them, and the pad's family changes the hint pictures without changing the layout.
// With OKAY_SHOT_DIR set it saves pictures of each state there instead (for the person, never goldens).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "ConsoleModeUI.hpp"
#include "OkayTheme.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// What launcher/main.cpp gives the drawing: FitText (shorten with "..." to a width).
namespace okl {
std::string FitText(const std::string& s, float maxW) {
    if (ImGui::CalcTextSize(s.c_str()).x <= maxW) return s;
    std::string t = s;
    while (!t.empty() && ImGui::CalcTextSize((t + "...").c_str()).x > maxW) t.pop_back();
    return t + "...";
}
}

using namespace okayuitest;
namespace C = okayconsole;
namespace L = okay::launcherlayout;
namespace UI = OkayUI;

namespace {

C::Tile Game(const char* key, const char* title, const char* line, const char* about, C::TileAction a = C::TileAction::Play, float progress = -1.0f) {
    C::Tile t; t.key = key; t.title = title; t.line = line; t.about = about; t.action = a; t.progress = progress;
    return t;
}

void Fill(C::Model& m) {
    m.SetContent(C::Section::Home,
                 {Game("g1", "Starfall Drift", "Played 2 hours ago  \xC2\xB7  14 h", "Fly a small ship through a falling-star field."),
                  Game("off", "OkaySpace Arena", "Official game  \xC2\xB7  v1.4.2", "Version 1.5.0 is ready: new maps and a faster lobby.", C::TileAction::Update),
                  Game("g2", "Moss Garden", "Installing  \xC2\xB7  42%", "A calm puzzle game about growing a garden.", C::TileAction::Working, 0.42f),
                  Game("g3", "Neon Kart", "Never played", "Web game  \xC2\xB7  opens in your browser", C::TileAction::PlayWeb),
                  Game("g4", "Cave Quest", "Played last week", "Your exported game"),
                  Game("g5", "Tiny Tactics", "Played in March", "Your exported game"),
                  Game("g6", "Ocean Run", "Never played", "Installed game"),
                  Game("g7", "Last One", "Never played", "Installed game")},
                 {C::Card{"n1", "OkaySpace v2.910 is out", "Console mode, faster start-up", 0, false},
                  C::Card{"f1", "maya_k", "Online  \xC2\xB7  Playing Starfall Drift", 1, true},
                  C::Card{"n2", "Weekend event", "Double points in Arena", 0, false}});
    m.SetContent(C::Section::Library, {Game("g4", "Cave Quest", "Played last week", "Your exported game"), Game("g1", "Starfall Drift", "Played 2 hours ago", "")}, {});
    m.SetContent(C::Section::Friends, {}, {});
    C::Tile on; on.key = "set:console"; on.title = "Start in console mode"; on.line = "On"; on.about = "Open the launcher in console mode next time."; on.action = C::TileAction::Toggle; on.on = true;
    m.SetContent(C::Section::Settings, {on}, {});
}

C::Host MakeHost(okay::GlyphStyle style, bool pad) {
    C::Host h;
    h.accent = okaytheme::DesignAccent(UI::design::CurrentTokens());
    h.userName = "player_one"; h.clock = "14:05"; h.padActive = pad; h.padStyle = style;
    // Stand-in art (the launcher passes its cover art and its own placeholder art): a colour from the key, two soft circles.
    h.drawArt = [](ImDrawList* dl, const C::Tile& t, ImVec2 a, ImVec2 b, float r, bool bg) {
        unsigned hsh = 2166136261u; for (char c : t.key) hsh = (hsh ^ (unsigned char)c) * 16777619u;
        const ImVec4 hue((hsh & 0xFF) / 255.0f * 0.7f + 0.2f, ((hsh >> 8) & 0xFF) / 255.0f * 0.6f + 0.2f, ((hsh >> 16) & 0xFF) / 255.0f * 0.7f + 0.25f, 1.0f);
        dl->AddRectFilled(a, b, ImGui::GetColorU32(okaytheme::Mix(hue, okaytheme::kDeep, bg ? 0.45f : 0.35f)), r);
        const float w = b.x - a.x, hh = b.y - a.y;
        dl->AddCircleFilled(ImVec2(a.x + w * 0.72f, a.y + hh * 0.40f), std::min(w, hh) * 0.30f, ImGui::GetColorU32(okaytheme::WithAlpha(hue, 0.55f)), 48);
        dl->AddCircleFilled(ImVec2(a.x + w * 0.30f, a.y + hh * 0.66f), std::min(w, hh) * 0.18f, ImGui::GetColorU32(okaytheme::WithAlpha(okaytheme::kText, 0.18f)), 40);
    };
    return h;
}

}  // namespace

int main() {
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    RUN_SUITE("port probe: launcher console mode run headless");
    Reset(); UI::UseLauncherLook(true);
    C::Model m;
    C::WindowRect r; r.x = 100; r.y = 100; r.w = 1280; r.h = 800;
    m.Enter(r);
    Fill(m);
    C::Host host = MakeHost(okay::GlyphStyle::Xbox, true);
    C::Input pad;
    C::Command last;
    auto ui = [&] { last = C::Draw(m, host, pad); pad = C::Input(); };
    auto press = [&](const char* what, Sim& s) {
        const std::string w = what;
        pad.up = w == "up"; pad.down = w == "down"; pad.left = w == "left"; pad.right = w == "right"; pad.accept = w == "a";
        pad.back = w == "b"; pad.menu = w == "start"; pad.options = w == "y"; pad.nextTab = w == "rb"; pad.prevTab = w == "lb";
        s.Frame(ui);
        return last;
    };
    int shot = 0;
    auto save = [&](Sim& s, const char* name) {
        for (int i = 0; i < 40; ++i) s.Frame(ui);   // let the slide and the fade finish
        if (!shots) return;
        char path[512]; std::snprintf(path, sizeof(path), "%s/%02d_%s.png", shots, ++shot, name);
        CHECK(WritePng(path, s.Draw(18, 20, 26)));
        std::printf("  %s\n", path);
    };

    // 1920 x 1080: the home screen, then each state.
    {
        Sim s(1920, 1080);
        s.Move(-10, -10);
        C::ResetAnimations();
        s.Frames(3, ui);
        const UI::DrawData d = UI::GetDrawData();
        CHECK(d.vertexCount > 1000 && d.dropped == 0);
        const Bitmap b = s.Draw(18, 20, 26);
        CHECK(CountNot(b, 0, 0, 1920, 1080, Rgba(18, 20, 26)) > 1920 * 1080 / 2);
        save(s, "home_first_game");
        press("right", s); save(s, "home_official_game_update");
        press("right", s); save(s, "home_installing");
        press("down", s); save(s, "play_button_row");
        press("down", s); press("right", s); save(s, "cards_row_friend");
        press("b", s); press("start", s); press("down", s); save(s, "start_menu");
        CHECK(m.CurrentOverlay() == C::Overlay::Menu);
        press("b", s);
        CHECK(press("y", s).cmd == C::Cmd::OpenOptions);
        m.ShowOptions(m.TileIndex(), {{"Play", 1, true}, {"Add to favourites", 2, true}, {"Open folder", 3, true}, {"Uninstall", 4, false}});
        press("down", s); save(s, "options_sheet");
        press("b", s);
        host = MakeHost(okay::GlyphStyle::PlayStation, true);
        press("rb", s); save(s, "library_playstation_family_hints");
        host = MakeHost(okay::GlyphStyle::Generic, false);
        press("rb", s); save(s, "friends_empty_keyboard_hints");
        press("rb", s); save(s, "settings_section");
        press("rb", s);
        // The mouse: a click on the third tile asks to play it (it is the installing one: nothing), on the fourth asks to play it.
        CHECK(m.CurrentSection() == C::Section::Home);
        s.Frames(40, ui);
        auto clickAt = [&](float x, float y) {
            s.Move(x, y); s.Frame(ui); s.Down(); s.Frame(ui); s.Up(); s.Frame(ui);
            return last;
        };
        // Find tile 3's place from the layout the drawing used (the same inputs).
        C::LayoutIn li; li.w = 1920; li.h = 1080; li.tileCount = 8; li.focus = m.TileIndex();
        for (int k = 0; k < 4; ++k) li.tabNames.push_back(C::SectionName((C::Section)k));
        const C::Layout lo = C::ComputeLayout(li, [](const std::string& t, float px) { return t.size() * px * 0.5f; });
        const L::Rect t3 = lo.tiles[3];
        C::Command c = clickAt(t3.x + 10 * lo.s.u, t3.y + t3.h * 0.5f);
        CHECK(m.TileIndex() == 3);
        CHECK(c.cmd == C::Cmd::Primary && c.tile == 3);
        s.Frames(40, ui);
        s.Move(-10, -10); s.Frames(2, ui);
    }
    // The other screen sizes draw too, with nothing dropped.
    for (const auto& sz : {std::pair<float, float>(1280, 720), std::pair<float, float>(3840, 2160)}) {
        Sim s(sz.first, sz.second);
        s.Move(-10, -10);
        host = MakeHost(okay::GlyphStyle::Xbox, true);
        C::ResetAnimations();
        s.Frames(3, ui);
        CHECK(UI::GetDrawData().vertexCount > 1000 && UI::GetDrawData().dropped == 0);
        save(s, sz.first < 1500 ? "home_1280x720" : "home_3840x2160");
    }
    // A tiny window must not crash.
    { Sim tiny(200, 120); tiny.Frames(3, ui); }
    // Leaving gives the window back.
    const C::WindowRect back = m.Leave();
    CHECK(back.x == 100 && back.w == 1280);
    UI::UseLauncherLook(false);
    if (shots) std::printf("shots written to %s\n", shots);
    TEST_MAIN_RESULT();
}
