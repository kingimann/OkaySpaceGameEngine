// Run, not just compile: OkayConsole's home screen (console/src/HomeDraw.cpp over console/src/Home.hpp), drawn headless through
// OkayUI's Dear ImGui names at 1280 x 720, 1920 x 1080 and 3840 x 2160, with the launcher's own no-cover art (shared/CoverArt.cpp;
// the software test backend draws no textures). Nothing may crash or be dropped, the screen must be filled, a click on a tile asks
// to play it, the Settings page changes a value, words on the accent colour are readable (contrast 4.5:1 or more), and the pad's
// family changes the hint pictures. Stage 2: the Friends, Messages and Store pages (and the install queue), the on-screen
// keyboard and a toast are drawn too, with sample data, and a click on a page acts. With OKAY_SHOT_DIR set it also saves numbered pictures of each state there (for the person,
// never goldens), starting at OKAY_SHOT_FIRST (default 1).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "HomeDraw.hpp"
#include "PagesDraw.hpp"   // stage 2: Friends, Messages, Store, the keyboard, the toasts
#include "CoverArt.hpp"
#include "OkayTheme.hpp"

#include <cstdio>
#include <functional>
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
    auto setPad = [&](const char* what) {
        const std::string w = what;
        pad.up = w == "up"; pad.down = w == "down"; pad.left = w == "left"; pad.right = w == "right"; pad.accept = w == "a";
        pad.back = w == "b"; pad.menu = w == "start"; pad.options = w == "y"; pad.nextTab = w == "rb"; pad.prevTab = w == "lb";
        pad.sort = w == "x"; pad.filter = w == "view";
    };
    auto press = [&](const char* what, Sim& s) {
        setPad(what);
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
        // The way out (owner, 2026-11-30: "there is not option to exit the console mode"): the top bar's Exit button, reached
        // with the pad past the last tab and by a mouse click, and "Exit OkayConsole" as the menu's last entry.
        RUN_SUITE("OkayConsole: the Exit button and Exit OkayConsole");
        host = MakeHost(okay::GlyphStyle::Xbox, true);
        press("up", s); press("up", s);
        for (int k = 0; k < 6 && !m.ExitFocused(); ++k) press("left", s);
        CHECK(m.ExitFocused());
        save(s, "okayconsole_exit_button_focused");
        CHECK(press("a", s).cmd == C::Cmd::Exit);
        press("down", s);
        CHECK(!m.ExitFocused());
        const L::Rect ex = lo.exit;
        CHECK(ex.w > 0 && ex.x > 1500.0f);
        s.Move(ex.x + ex.w * 0.5f, ex.y + ex.h * 0.5f); s.Frame(ui); s.Down(); s.Frame(ui); s.Up(); s.Frame(ui);
        CHECK(m.ExitFocused() && last.cmd == C::Cmd::Exit);   // a click on it exits
        s.Move(-10, -10); s.Frames(2, ui);
        press("start", s);
        for (int k = 0; k < 8 && C::MenuItemAt(m.OverlayIndex()) != C::MenuItem::Exit; ++k) press("down", s);
        CHECK(C::MenuItemAt(m.OverlayIndex()) == C::MenuItem::Exit);
        save(s, "okayconsole_menu_exit");
        CHECK(press("a", s).cmd == C::Cmd::Exit);
        host = MakeHost(okay::GlyphStyle::Generic, false);   // the keyboard's hints: "Menu: exit and more" on Esc, first
        press("down", s);
        save(s, "okayconsole_hints_menu_first");
    }
    {   // ---- Stage 2: the pages (console/src/PagesDraw.cpp) with sample data, the keyboard and a toast ----
        RUN_SUITE("OkayConsole pages run headless");
        C::FriendsPage fp; C::MessagesPage mp; C::StorePage sp; okaykb::PadKeyboard kb;
        auto person = [](const char* id, const char* name, bool online, okayfriends::Kind k, const char* playing) {
            okayfriends::Person p; p.id = id; p.name = name; p.username = id; p.online = online; p.kind = k; p.playing = playing; p.lastSeen = 990000; return p;
        };
        fp.SetPeople({person("maya", "Maya Chen", true, okayfriends::Kind::Friend, "Playing Orbit Hopper"), person("leo", "Leo Park", true, okayfriends::Kind::Friend, "In OkaySpace"),
                      person("sam", "Sam Rivera", false, okayfriends::Kind::Friend, ""), person("kai", "Kai Brooks", false, okayfriends::Kind::Incoming, "")},
                     {{"maya", C::FriendProfile{"Making small games on weekends. Ask me about level design.", "Orbit Hopper", "Lisbon"}}});
        C::Conversation c1; c1.key = "d:maya"; c1.title = "Maya Chen"; c1.preview = "Want to try my new level tonight?"; c1.unread = 2; c1.online = true;
        C::Conversation c2; c2.key = "g:7"; c2.title = "Game Jam Team"; c2.preview = "Leo: I'll do the music"; c2.group = true; c2.members = 5; c2.unread = 1;
        C::Conversation c3; c3.key = "d:leo"; c3.title = "Leo Park"; c3.preview = "You: gg, that last race was close";
        mp.SetConversations({c1, c2, c3});
        std::vector<C::StoreItem> items;
        const char* names[] = {"Orbit Hopper", "Crystal Caverns", "Neon Drift", "Tiny Farm", "Sky Courier", "Block Party", "Moss Garden", "Ocean Run"};
        for (int i = 0; i < 8; ++i) { C::StoreItem it; it.id = i + 1; it.title = names[i]; it.author = "maya"; it.description = "A small game made with OkaySpace."; it.downloads = 100 * i; items.push_back(it); }
        items[1].state = C::ItemState::Downloading; items[1].progress = 0.35f; items[3].state = C::ItemState::Installed; items[4].state = C::ItemState::Update;
        sp.SetItems(items);
        C::QueueRow q1; q1.id = 1; q1.title = "Crystal Caverns"; q1.status = 1; q1.progress = 0.35f; q1.detail = "13.0 MB of 36.7 MB  \xC2\xB7  About 1 min left";
        C::QueueRow q2; q2.id = 2; q2.title = "Neon Drift"; q2.status = 0; q2.detail = "Waiting: next in line";
        C::QueueRow q3; q3.id = 3; q3.title = "Tiny Farm"; q3.status = 5; q3.progress = 0.4f; q3.detail = "4.2 MB of 9.8 MB";
        C::QueueRow q4; q4.id = 4; q4.title = "Sky Courier"; q4.status = 3; q4.progress = 0.1f; q4.detail = "The download stopped. Try again.";
        sp.SetQueue({q1, q2, q3, q4});
        C::PageStyle st; st.accent = host.accent; st.now = 1000000; st.padActive = true; st.padStyle = okay::GlyphStyle::Xbox;
        C::Layout pageLo;
        C::PageResult click;
        host = MakeHost(okay::GlyphStyle::Xbox, true);
        host.drawPage = [&](ImDrawList* dl, const C::Layout& lo, ImVec2 o, bool focused) {
            pageLo = lo;
            C::PageResult r;
            if (m.CurrentSection() == C::Section::Friends) r = C::DrawFriends(dl, lo, o, fp, st, focused);
            else if (m.CurrentSection() == C::Section::Messages) r = C::DrawMessages(dl, lo, o, mp, st, focused);
            else if (m.CurrentSection() == C::Section::Store) r = C::DrawStore(dl, lo, o, sp, st, focused);
            if (r.cmd != C::PageCmd::None) click = r;
        };
        host.pageHints = {C::Host::PageHint{{okay::Input::PadA}, {"Enter"}, "Choose"}, C::Host::PageHint{{okay::Input::PadB}, {"Backspace"}, "Home"}};
        C::PageResult got;
        auto ui2 = [&] {
            last = C::Draw(m, host, pad); pad = C::Input();
            if (last.cmd == C::Cmd::Page) {
                if (m.CurrentSection() == C::Section::Friends) got = fp.Step(last.input);
                else if (m.CurrentSection() == C::Section::Messages) got = mp.Step(last.input);
                else got = sp.Step(last.input);
            }
            if (kb.IsOpen()) C::DrawKeyboard(kb, pageLo, st);
        };
        auto press2 = [&](const char* what, Sim& s) {
            setPad(what);
            got = C::PageResult(); s.Frame(ui2);
            return got;
        };
        auto save2 = [&](Sim& s, const char* name) {
            for (int i = 0; i < 30; ++i) s.Frame(ui2);
            CHECK(UI::GetDrawData().dropped == 0);
            const Bitmap b = s.Draw(18, 20, 26);
            CHECK(CountNot(b, 0, 0, (int)b.w, (int)b.h, Rgba(18, 20, 26)) > (int)(b.w * b.h / 2));
            if (!shots) return;
            char path[512]; std::snprintf(path, sizeof(path), "%s/%02d_%s.png", shots, ++shot, name);
            CHECK(WritePng(path, b));
            std::printf("  %s\n", path);
        };
        for (const auto& sz : {std::pair<float, float>(1920, 1080), std::pair<float, float>(1280, 720)}) {
            const bool big = sz.first > 1500;
            Sim s(sz.first, sz.second);
            s.Move(-10, -10);
            C::ResetAnimations();
            fp.FocusLine(0); mp.FocusConversation(0);   // each size starts from the top of the lists
            m.FocusPage(C::Section::Friends);
            s.Frames(3, ui2);
            CHECK(press2("down", s).cmd == C::PageCmd::Moved);   // the request
            press2("down", s); CHECK(fp.FocusedId() == "maya");
            if (big) save2(s, "okayconsole_friends");
            CHECK(press2("right", s).cmd == C::PageCmd::Moved && fp.Column() == 1);
            if (big) save2(s, "okayconsole_friend_buttons");
            press2("b", s); press2("up", s); press2("up", s); press2("up", s);
            CHECK(fp.LineIndex() == 0);
            if (big) save2(s, "okayconsole_friends_add");
            m.FocusPage(C::Section::Messages);
            CHECK(press2("a", s).cmd == C::PageCmd::OpenConversation);
            mp.SetThread("d:maya", {{38, false, "Maya", "Hey! I finished the cave section of the new level.", 0}, {39, true, "", "Nice, does the lava rise yet?", 0},
                                    {40, false, "Maya", "It does, and the checkpoints save now. It took all evening but it plays really well, I think you will like the last room.", 0},
                                    {41, false, "Maya", "Want to try my new level tonight?", 0}});
            save2(s, big ? "okayconsole_messages" : "okayconsole_messages_1280x720");
            CHECK(press2("a", s).cmd == C::PageCmd::Compose);
            kb.Open("See you at 8", 2000, "Message to Maya Chen");
            host.modal = true;
            if (big) save2(s, "okayconsole_keyboard");
            kb.Close(); host.modal = false;
            press2("b", s); press2("down", s);
            CHECK(press2("a", s).cmd == C::PageCmd::OpenConversation && mp.OpenKey() == "g:7");
            mp.SetThread("g:7", {{50, false, "Leo", "I'll do the music", 0}, {51, false, "Ana", "I can draw the tiles", 0}, {52, true, "", "Great, I'll set up the project", 0}});
            if (big) save2(s, "okayconsole_group_chat");
            m.FocusPage(C::Section::Store); sp.ShowView(C::StorePage::Browse);
            s.Frames(3, ui2);
            press2("right", s); CHECK(sp.ItemIndex() == 1);
            save2(s, big ? "okayconsole_store" : "okayconsole_store_1280x720");
            CHECK(press2("a", s).cmd == C::PageCmd::OpenItem && sp.Details());
            if (big) save2(s, "okayconsole_store_item");
            press2("b", s);
            CHECK(press2("x", s).cmd == C::PageCmd::SwitchView && sp.CurrentView() == C::StorePage::Downloads);
            press2("down", s);
            save2(s, big ? "okayconsole_install_queue" : "okayconsole_install_queue_1280x720");
            sp.ShowView(C::StorePage::Browse);
            if (big) {   // the toast over Home
                m.GoHome();
                for (int i = 0; i < 20; ++i) s.Frame([&] { ui2(); C::DrawToast(pageLo, "Maya Chen is online", "Playing Orbit Hopper", 0.5f, st); });
                CHECK(UI::GetDrawData().dropped == 0);
                if (shots) {
                    char path[512]; std::snprintf(path, sizeof(path), "%s/%02d_%s.png", shots, ++shot, "okayconsole_toast");
                    CHECK(WritePng(path, s.Draw(18, 20, 26)));
                    std::printf("  %s\n", path);
                }
            }
            // The loading screen (Loading.hpp) and "Starting <game>" / "Welcome back" over the screen, drawn with no drop.
            {
                RUN_SUITE("OkayConsole: the loading screen and the game start screen");
                auto cover = [&](const char* name, const std::function<void()>& draw) {
                    for (int i = 0; i < 6; ++i) s.Frame([&] { ui2(); draw(); });
                    CHECK(UI::GetDrawData().dropped == 0);
                    const Bitmap b = s.Draw(18, 20, 26);
                    CHECK(CountNot(b, 0, 0, 1920, 1080, Rgba(18, 20, 26)) > 1000);   // something drawn over the deep colour
                    if (shots) {
                        char path[512]; std::snprintf(path, sizeof(path), "%s/%02d_%s.png", shots, ++shot, name);
                        CHECK(WritePng(path, b));
                        std::printf("  %s\n", path);
                    }
                };
                cover("okayconsole_loading", [&] { C::DrawLoading(pageLo, "Getting friends, messages and the Store\xE2\x80\xA6", 0.45f, 1.0f, 1.3, st, "Any button skips this"); });
                cover("okayconsole_loading_summary", [&] { C::DrawLoading(pageLo, "2 updates ready  \xC2\xB7  3 friends online  \xC2\xB7  1 new message", 1.0f, 1.0f, 2.0, st, "OkaySpace v2.910"); });
                const C::Tile game = Game("g1", "Starfall Drift", "", "");
                cover("okayconsole_starting_game", [&] { C::DrawGameStart(pageLo, game, "Starting Starfall Drift\xE2\x80\xA6", 1.0f, 0.7, st, host.drawArt); });
                cover("okayconsole_welcome_back", [&] { C::DrawGameStart(pageLo, game, "Welcome back", 0.6f, 0.2, st, host.drawArt); });
            }
            // A click on a store card opens it.
            m.FocusPage(C::Section::Store); sp.ShowView(C::StorePage::Browse);
            s.Frames(2, ui2);
            const C::StoreGrid g = C::ComputeStoreGrid(pageLo);
            click = C::PageResult();
            s.Move(g.area.x + g.cardW * 0.5f, g.area.y + g.cardH * 0.5f); s.Frame(ui2); s.Down(); s.Frame(ui2); s.Up(); s.Frame(ui2);
            CHECK(click.cmd == C::PageCmd::OpenItem && sp.ItemIndex() == 0 && sp.Details());
            sp.ShowView(C::StorePage::Browse);
            s.Move(-10, -10); s.Frames(2, ui2);
        }
        host = MakeHost(okay::GlyphStyle::Xbox, true);
        m.GoHome();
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
