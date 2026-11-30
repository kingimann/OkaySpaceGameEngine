// OkayConsole (OkayConsole.exe): OkaySpace's fullscreen, controller-first home for a TV, its own program beside the launcher (owner,
// 2026-11-30). Stage 1: Home (the games row, the focused game's art and Play, news), Library (every game, ordered and filtered with
// the pad), the menu on Start / Guide (Back to Home, Settings, Return to desktop) and Settings (Display: UI scale and text size).
// It shows the launcher's own data through the code both programs share: the game library and play history
// (shared/GameLibrary.hpp, read from the launcher's launcher.cfg and playtime file), the covers (shared/CoverArt.hpp) and the
// sign-in (the same account session as the launcher, shared/AccountSetup.hpp). The home screen is console/src/Home.hpp (model)
// and HomeDraw.cpp (drawing); this file is the program around them: the window (fullscreen, borderless, on our platform layer),
// the frame loop (shared/OkayUIFrameLoop.hpp RunProgram, as the browser and OkayInstaller), the controllers (OkayInput's PadSet and
// gamepad navigation), and what each command does.
//
//   OkayConsole              fullscreen
//   OkayConsole --windowed   in a 1280 x 720 window (development)
//   OkayConsole --frames N   N frames, then exit (a start-and-quit check)
#define OKAYUI_HOST_PLATFORM 1
#include "OkayUIFrameLoop.hpp"   // shared/: RunProgram, the window and painter, the frame loop
#include "imgui.h"               // OkayUI's (okayui/probe)
#include "HomeDraw.hpp"
#include "GameLibrary.hpp"       // shared/: the launcher's library code
#include "CoverArt.hpp"          // shared/: covers and the no-cover art
#include "AccountSetup.hpp"      // shared/: which account server (the launcher's)
#include "AppRestart.hpp"        // shared/: okay::restart::CurrentExecutable
#include "ControllersPageUI.hpp" // shared/: okaycontrollers::HeldFromPads (the launcher's and the editor's pad navigation)
#include "OkayTheme.hpp"
#include "Process.hpp"           // tools/okay-cli: the one place that starts a program
#include "okay/Input/PlatformGamepad.hpp"   // okay::PadSet
#include "okayconsole/system/Escape.hpp"     // console/system: the holds that always return to the desktop
#include "okayconsole/system/Power.hpp"      // console/system: the power list and its confirmation step
#include "okayconsole/system/Startup.hpp"    // console/system: start at sign-in
#include "okayconsole/system/SystemHost.hpp" // console/system: the Windows calls (none elsewhere)
#include "okayinstall/win/Registry.hpp"      // OkayInstaller's registry (start at sign-in's Run value)
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Achievements.hpp"   // okay::Achievements::Dir: where the launcher keeps playtime.txt
#include "okay/UI/OkayUIDesign.hpp"
#include "okay/UI/OkayUIGamepadNav.hpp"
#ifdef OKAY_ENABLE_TEST_HOOKS
#include "TestHooks.hpp"         // scripted input and pictures for headless runs (never in a release)
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#ifndef OKAY_ENGINE_VERSION
#define OKAY_ENGINE_VERSION "dev"
#endif
#ifndef OKAY_DEFAULT_ACCOUNT_URL
#define OKAY_DEFAULT_ACCOUNT_URL ""
#endif
#ifndef OKAY_DEFAULT_ACCOUNT_KEY
#define OKAY_DEFAULT_ACCOUNT_KEY ""
#endif

namespace fs = std::filesystem;
namespace C = okay::console;
namespace PL = okay::launcherlayout;

namespace {

// ---- OkayConsole's own settings (console.cfg beside the program): the TV's sizes, apart from the desktop launcher's ----
struct ConsoleSettings { int uiScalePct = 100; int textSize = 0; };   // textSize: 0 Normal, 1 Large, 2 Larger
const int kUiScales[] = {100, 125, 150, 175};
const char* const kTextSizes[] = {"Normal", "Large", "Larger"};
const float kTextScales[] = {1.0f, 1.15f, 1.3f};
ConsoleSettings LoadSettings(const fs::path& file) {
    ConsoleSettings s;
    std::ifstream f(file);
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "ui_scale") s.uiScalePct = std::clamp(std::atoi(v.c_str()), 50, 200);
        else if (k == "text_size") s.textSize = std::clamp(std::atoi(v.c_str()), 0, 2);
    }
    return s;
}
void SaveSettings(const fs::path& file, const ConsoleSettings& s) {
    std::ofstream f(file, std::ios::trunc);
    f << "ui_scale=" << s.uiScalePct << "\ntext_size=" << s.textSize << "\n";
}

// The order and the filter of the Library, cycled with X and View.
const int kSorts[] = {2, 1, 3, 0};   // PlayOrder's: Recently played, Name A-Z, Most played, Favourites first
const char* const kSortNames[] = {"Recently played", "Name A\xE2\x80\x93Z", "Most played", "Favourites first"};

class Console {
public:
    explicit Console(okay::platform::Painter& painter) : m_painter(painter) {
        const fs::path self = okay::restart::CurrentExecutable();
        m_dir = self.empty() ? fs::current_path() : self.parent_path();
        m_settings = LoadSettings(m_dir / "console.cfg");
        const std::string url = okayaccountsetup::FromEnvOrFile(m_dir, "OKAY_ACCOUNT_SERVER", "account_server.txt");
        std::string key = okayaccountsetup::FromEnvOrFile(m_dir, "OKAY_ACCOUNT_API_KEY", "account_apikey.txt");
        if (key.empty()) key = OKAY_DEFAULT_ACCOUNT_KEY;
        // The launcher's account session (one sign-in for both programs): read only here; signing in stays on the desktop for now.
        m_account.reset(new okay::account::AccountService(okay::account::DefaultConfigDir(m_dir),
                                                          okay::account::detail::ChooseServerUrl(url, OKAY_DEFAULT_ACCOUNT_URL), key));
        m_pads.OpenAll();
        m_sys = okay::console::sys::MakeHostSystem();
        m_reg = okayinstall::win::MakeHostRegistry();   // null off Windows: start at sign-in is shown as not available
        m_exe = self.string();
        Rescan();
        C::WindowRect r; r.w = 1; r.h = 1;   // OkayConsole is fullscreen from the start: nothing to give back
        m_model.Enter(r);
    }
    ~Console() {
        for (auto& kv : m_covers) if (kv.second.tex) m_painter.DestroyTexture(kv.second.tex);
    }
    bool WantsQuit() const { return m_quit; }

    void Frame(float w, float h) {
        (void)w; (void)h;
        const std::uint32_t now = (std::uint32_t)okay::platform::TicksMs();
        if (now - m_lastScan > 5000) Rescan();            // new games, a play the launcher recorded
        if (now - m_lastPadScan > 2000) { m_pads.OpenAll(); m_lastPadScan = now; }   // a controller plugged in
        for (auto it = m_games.begin(); it != m_games.end();) {   // games this program started: read what they write, forget the ended
            std::string o, e;
            if (!(*it)->Poll(o, e)) it = m_games.erase(it); else ++it;
        }
        Fill();
        C::Input pad = PadInput();
        // The holds that always get back to the desktop (console/system): Guide, Back + Start, or Esc for 3 s; a short Guide is the menu.
        {
            okay::console::sys::EscapeInput ei;
            for (const okay::DeviceIdentity& d : okay::DeviceRegistry::Gamepads()) ei.padButtons |= okay::DeviceRegistry::Live(d.slot).buttons;
            ei.keyEscape = ImGui::IsKeyDown(ImGuiKey_Escape);
            const float dt = ImGui::GetIO().DeltaTime;
            const okay::console::sys::EscapeEvent ev = m_escape.Update(ei, dt);
            if (ev == okay::console::sys::EscapeEvent::GuideTap) pad.menu = true;
            else if (ev == okay::console::sys::EscapeEvent::ReturnToDesktop) ReturnToDesktop();
        }
        m_power.Tick((double)okay::platform::TicksMs() / 1000.0);   // a question nobody answered closes
        C::Host host = MakeHost();
        host.escapeProgress = m_escape.Progress();
        const C::Command c = C::Draw(m_model, host, pad);
        Act(c);
    }

private:
    struct Cover { okay::ui2d::Tex tex = nullptr; int w = 0, h = 0; };

    void Rescan() {
        m_lastScan = (std::uint32_t)okay::platform::TicksMs();
        m_history = okaygames::ReadHistory(m_dir / "launcher.cfg");   // the launcher writes it; OkayConsole reads it
        const auto skipOfficial = [this](const fs::directory_entry& e) {
            std::error_code ec;
            return e.is_directory(ec) && fs::equivalent(e.path(), m_dir / "Games" / "Official", ec);
        };
        const std::vector<fs::path> scenes = okaygames::FindScenes(m_dir, m_history.libraryDirs, skipOfficial);
        const std::vector<fs::path> web = okaygames::FindWebGames(m_dir, m_history.libraryDirs, skipOfficial);
        const std::map<std::string, long> secs = okaygames::ReadPlaytimeSeconds(okay::Achievements::Dir() + "/playtime.txt");
        const fs::path community = m_dir / "community";
        m_library = okaygames::CollectLibrary(scenes, web, m_exports, m_lastScan, m_history, secs,
                                              [&](const std::string& p) { return !okaygames::CommunityItemRoot(community, p).empty(); });
    }

    C::Tile TileOf(const PL::PlayGame& g) {
        C::Tile t;
        t.key = g.path; t.title = g.name;
        if (g.web) { t.line = "Web game"; t.about = "Opens in your web browser"; t.action = C::TileAction::PlayWeb; return t; }
        t.line = g.lastPlayed > 0 ? "Played " + Ago(g.lastPlayed) : std::string("Never played");
        const std::string pt = PL::PlaytimeText(g.seconds);
        if (!pt.empty()) t.line += "  \xC2\xB7  " + pt;
        const okaygames::ExportInfo& ei = m_exports.Of(fs::path(g.path), (std::uint32_t)okay::platform::TicksMs());
        t.about = g.installed ? "Installed game" : "Your exported game";
        if (!ei.version.empty()) t.about += "  \xC2\xB7  v" + ei.version;
        if (Player().empty()) { t.action = C::TileAction::None; t.about = "The game player is missing: reinstall OkaySpace from the launcher."; }
        return t;
    }
    static std::string Ago(long when) {
        long s = (long)std::time(nullptr) - when; if (s < 0) s = 0;
        if (s < 3600) return s < 120 ? "just now" : std::to_string(s / 60) + " minutes ago";
        if (s < 86400) return std::to_string(s / 3600) + (s < 7200 ? " hour ago" : " hours ago");
        return std::to_string(s / 86400) + (s < 172800 ? " day ago" : " days ago");
    }

    void Fill() {
        std::vector<C::Tile> home, library;
        const std::vector<std::size_t> recent = PL::PlayOrder(m_library, 2, PL::PlayShelf::All, "");
        for (std::size_t k = 0; k < recent.size() && home.size() < 12; ++k) home.push_back(TileOf(m_library[recent[k]]));
        const PL::PlayShelf shelf = (PL::PlayShelf)(m_filter % (int)PL::PlayShelf::Count);
        for (std::size_t i : PL::PlayOrder(m_library, kSorts[m_sort % 4], shelf, "")) library.push_back(TileOf(m_library[i]));
        std::vector<C::Card> news;
        {   // What's new in this version: the version and where the notes are (the launcher's news feed comes in stage 2)
            C::Card c; c.key = "about"; c.title = "OkaySpace v" OKAY_ENGINE_VERSION; c.line = "OkayConsole stage 1"; news.push_back(c);
            C::Card g; g.key = "count"; g.title = std::to_string(m_library.size()) + (m_library.size() == 1 ? " game" : " games");
            g.line = "in your library"; news.push_back(g);
        }
        m_model.SetContent(C::Section::Home, home, news);
        m_model.SetContent(C::Section::Library, library, {});
        // Settings: Display works now; the other categories are where stage 2 and the system part (console/system) put theirs.
        std::vector<C::SettingCategory> cats;
        cats.push_back({"Display", {{"ui", "UI scale", std::to_string(m_settings.uiScalePct) + "%", true},
                                    {"text", "Text size", kTextSizes[m_settings.textSize], true}}});
        std::vector<C::SettingRow> pads;
        for (const okay::DeviceIdentity& d : okay::DeviceRegistry::Gamepads())
            pads.push_back({"pad" + std::to_string(d.slot), "Player " + std::to_string(d.slot + 1), d.name, false});
        if (pads.empty()) pads.push_back({"nopad", "No controller connected", "", false});
        cats.push_back({"Controllers", pads});
        cats.push_back({"Notifications", {}});
        {   // Power: the battery as Windows reports it (console/system); the actions are in the menu
            okay::console::sys::PowerStatus ps;
            std::vector<C::SettingRow> rows;
            if (m_sys && m_sys->ReadPower(ps) && ps.known)
                rows.push_back({"battery", "Power", ps.onMains ? std::string("Plugged in") : std::string("On battery"), false});
            else rows.push_back({"battery", "Power", "Not known here", false});
            rows.push_back({"sleep", "Sleep", m_sys && m_sys->CanSleep() ? "Available" : "Not available", false});
            cats.push_back({"Power", rows});
        }
        {   // Start-up: start OkayConsole at Windows sign-in (off by default; console/system writes the Run value)
            std::string err;
            const okay::console::sys::StartupState st = m_reg ? okay::console::sys::QueryStartup(*m_reg, m_exe, nullptr, err)
                                                              : okay::console::sys::StartupState::Unknown;
            const bool known = st != okay::console::sys::StartupState::Unknown;
            cats.push_back({"Start-up", {{"startup", "Start OkayConsole when I sign in",
                                          !known ? std::string("Windows only") : st == okay::console::sys::StartupState::On ? std::string("On") : std::string("Off"), known}}});
        }
        cats.push_back({"Account", {{"user", "Signed in as", m_account->IsLoggedIn() ? m_account->CurrentSession().username : std::string("Not signed in"), false}}});
        cats.push_back({"About", {{"ver", "OkaySpace", "v" OKAY_ENGINE_VERSION, false}}});
        m_model.SetSettings(cats);
    }

    // The controllers' presses: the launcher's pad navigation (D-pad / stick with repeat, A, B, LB, RB) plus Start, Guide, Y, X and View.
    C::Input PadInput() {
        m_pads.Watch();
        const OkayUI::GamepadNavHeld held = okaycontrollers::HeldFromPads();
        const OkayUI::GamepadNav nav = m_repeat.Step(held, (double)okay::platform::TicksMs() / 1000.0);
        bool now[5] = {false, false, false, false, false};   // Start, Guide, Y, X, View
        for (const okay::DeviceIdentity& d : okay::DeviceRegistry::Gamepads()) {
            const okay::LivePad& l = okay::DeviceRegistry::Live(d.slot);
            now[0] = now[0] || l.Down(okay::Input::PadStart); now[1] = now[1] || l.Down(okay::Input::PadGuide);
            now[2] = now[2] || l.Down(okay::Input::PadY); now[3] = now[3] || l.Down(okay::Input::PadX); now[4] = now[4] || l.Down(okay::Input::PadBack);
        }
        bool edge[5];
        for (int i = 0; i < 5; ++i) { edge[i] = now[i] && !m_held[i]; m_held[i] = now[i]; }
        C::Input in;
        in.up = nav.up; in.down = nav.down; in.left = nav.left; in.right = nav.right;
        in.accept = nav.accept; in.back = nav.back; in.prevTab = nav.prevTab; in.nextTab = nav.nextTab;
        in.menu = edge[0]; in.options = edge[2]; in.sort = edge[3]; in.filter = edge[4];   // Guide: console/system's tap (below)
        return in;
    }

    C::Host MakeHost() {
        C::Host host;
        host.accent = okaytheme::DesignAccent(OkayUI::design::CurrentTokens());
        host.uiScale = (float)m_settings.uiScalePct / 100.0f;
        host.textScale = kTextScales[m_settings.textSize];
        const okay::DeviceIdentity active = okay::DeviceRegistry::Active();
        host.padActive = active.kind == okay::DeviceKind::Gamepad;
        host.padStyle = active.style;
        if (const char* demo = std::getenv("OKAY_UI_DEMO_USER")) host.userName = demo;
        else if (m_account->IsLoggedIn()) host.userName = m_account->CurrentSession().username;
        const std::time_t t = std::time(nullptr);
        char hm[16] = "";
        if (const std::tm* lt = std::localtime(&t)) std::strftime(hm, sizeof(hm), "%H:%M", lt);
        host.clock = hm;
        host.libraryNote = std::string("Order: ") + kSortNames[m_sort % 4] + "     Show: " + PL::PlayShelfName((PL::PlayShelf)(m_filter % (int)PL::PlayShelf::Count));
        const ImVec4 accent = host.accent;
        host.drawArt = [this, accent](ImDrawList* dl, const C::Tile& tile, ImVec2 a, ImVec2 b, float rounding, bool background) {
            const Cover& c = CoverOf(tile.key);
            if (c.tex) okaycover::DrawCoverFill(dl, (ImTextureID)c.tex, c.w, c.h, a, b, rounding);
            else okaycover::DrawCoverPlaceholder(dl, tile.title, accent, a, b, rounding, 0, !background);   // no giant initials behind the screen
        };
        return host;
    }

    // A game's cover as a texture of this window's painter, loaded once (at most 1024 pixels on its long side).
    const Cover& CoverOf(const std::string& scene) {
        auto it = m_covers.find(scene);
        if (it != m_covers.end()) return it->second;
        Cover c;
        std::error_code ec;
        for (const fs::path& p : okaycover::CoverCandidates(scene)) {
            if (!fs::exists(p, ec)) continue;
            int w = 0, h = 0;
            unsigned char* px = okaycover::LoadRgbaFile(p.string(), &w, &h, 1024);
            if (!px) continue;
            okay::platform::TextureDesc d; d.width = w; d.height = h; d.scale = okay::platform::ScaleMode::Linear;
            c.tex = m_painter.CreateTexture(d, px); c.w = w; c.h = h;
            std::free(px);
            break;
        }
        return m_covers.emplace(scene, c).first->second;
    }

    std::string Player() const {
        std::error_code ec;
        for (const char* n : {"OkaySpacePlayer.exe", "okay-player.exe", "okay-player"})
            if (fs::is_regular_file(m_dir / n, ec)) return (m_dir / n).string();
        return {};
    }

    void Act(const C::Command& c) {
        const std::vector<C::Tile>& tiles = m_model.Tiles(m_model.CurrentSection());
        const C::Tile* t = c.tile >= 0 && c.tile < (int)tiles.size() ? &tiles[(std::size_t)c.tile] : nullptr;
        switch (c.cmd) {
            case C::Cmd::Primary: if (t) Play(*t); break;
            case C::Cmd::OpenOptions:
                if (t) m_model.ShowOptions(c.tile, {{t->action == C::TileAction::PlayWeb ? "Play in browser" : "Play", 1, C::ActionPressable(t->action)}});
                break;
            case C::Cmd::Option:
                if (c.option == 399 || c.option == 299) m_power.Cancel();   // Cancel / OK
                else if (c.option >= 200 && c.option < 210) PowerChosen((okay::console::sys::PowerAction)(c.option - 200));
                else if (c.option >= 300 && c.option < 310) PowerConfirmed();
                else if (t && c.option == 1) Play(*t);
                break;
            case C::Cmd::Power: ShowPowerList(); break;
            case C::Cmd::Sort: m_sort = (m_sort + 1) % 4; break;
            case C::Cmd::Filter: m_filter = (m_filter + 1) % (int)PL::PlayShelf::Count; break;
            case C::Cmd::Setting:
                if (c.setting == "ui") {
                    int i = 0; while (i < 4 && kUiScales[i] != m_settings.uiScalePct) ++i;
                    m_settings.uiScalePct = kUiScales[(i + 1) % 4];
                } else if (c.setting == "text") m_settings.textSize = (m_settings.textSize + 1) % 3;
                else if (c.setting == "startup" && m_reg) {
                    std::string err;
                    const bool on = okay::console::sys::QueryStartup(*m_reg, m_exe, nullptr, err) == okay::console::sys::StartupState::On;
                    if (!okay::console::sys::SetStartup(*m_reg, !on, m_exe, err)) std::fprintf(stderr, "[okayconsole] start at sign-in: %s\n", err.c_str());
                }
                SaveSettings(m_dir / "console.cfg", m_settings);
                break;
            case C::Cmd::Leave: ReturnToDesktop(); break;
            default: break;
        }
    }

    // Return to desktop: console/system minimises OkayConsole and brings the desktop forward (it keeps running, so it comes back
    // as it was); where that cannot be done (not on Windows) OkayConsole ends instead.
    void ReturnToDesktop() {
        std::string err;
        if (!m_sys || !m_sys->ShowDesktop(err)) m_quit = true;
        m_escape.Reset();
    }

    // ---- Power (console/system's PowerMenu): the list, then its confirmation step, then the Windows call ----
    okay::console::sys::Situation PowerSituation() const {
        okay::console::sys::Situation s;
        s.gameRunning = !m_games.empty();
        s.canSleep = m_sys && m_sys->CanSleep();
        return s;
    }
    void ShowPowerList() {
        using okay::console::sys::PowerAction;
        const bool sleep = m_sys && m_sys->CanSleep();
        m_model.ShowOptions(-1, {{"Sleep", 200 + (int)PowerAction::Sleep, sleep}, {"Restart", 200 + (int)PowerAction::Restart, true},
                                 {"Shut down", 200 + (int)PowerAction::ShutDown, true}, {"Sign out", 200 + (int)PowerAction::SignOut, true},
                                 {"Lock", 200 + (int)PowerAction::Lock, true}},
                            "Power", "What should the PC do?");
    }
    void PowerChosen(okay::console::sys::PowerAction a) {
        std::string reason;
        const double now = (double)okay::platform::TicksMs() / 1000.0;
        switch (m_power.Request(a, PowerSituation(), now, &reason)) {
            case okay::console::sys::PowerMenu::Step::Go: Perform(a); break;
            case okay::console::sys::PowerMenu::Step::Ask: {
                const okay::console::sys::Prompt& p = m_power.Current();
                m_model.ShowOptions(-1, {{p.confirmLabel, 300 + (int)a, true}, {p.cancelLabel, 399, true}}, p.title, p.body, 1);   // the focus on Cancel
                break;
            }
            case okay::console::sys::PowerMenu::Step::Refused:
                m_model.ShowOptions(-1, {{"OK", 299, true}}, "Not possible", reason);
                break;
        }
    }
    void PowerConfirmed() {
        okay::console::sys::PowerAction a;
        if (m_power.Confirm((double)okay::platform::TicksMs() / 1000.0, a)) Perform(a);
    }
    void Perform(okay::console::sys::PowerAction a) {
        std::string err;
        if (!m_sys || !m_sys->Perform(a, err))
            m_model.ShowOptions(-1, {{"OK", 299, true}}, "Couldn't do that", err.empty() ? std::string("Not available here.") : err);
    }

    void Play(const C::Tile& t) {
        std::vector<std::string> argv;
        if (t.action == C::TileAction::PlayWeb) {
#if defined(_WIN32)
            argv = {"explorer.exe", t.key};
#else
            argv = {"xdg-open", t.key};
#endif
        } else if (t.action == C::TileAction::Play) {
            if (Player().empty()) return;
            argv = {Player(), t.key};
        } else return;
        std::unique_ptr<okaycli::Child> child(new okaycli::Child());
        std::string err;
        if (child->Start(argv, fs::path(t.key).parent_path().string(), err)) m_games.push_back(std::move(child));
        else std::fprintf(stderr, "[okayconsole] could not start %s: %s\n", t.title.c_str(), err.c_str());
    }

    okay::platform::Painter& m_painter;
    fs::path m_dir;
    ConsoleSettings m_settings;
    std::unique_ptr<okay::account::AccountService> m_account;
    okay::PadSet m_pads;
    OkayUI::GamepadNavRepeat m_repeat;
    bool m_held[5] = {false, false, false, false, false};
    okaygames::History m_history;
    okaygames::ExportCache m_exports;
    std::vector<PL::PlayGame> m_library;
    std::map<std::string, Cover> m_covers;
    std::vector<std::unique_ptr<okaycli::Child>> m_games;
    C::Model m_model;
    int m_sort = 0, m_filter = 0;
    std::uint32_t m_lastScan = 0, m_lastPadScan = 0;
    bool m_quit = false;
    std::unique_ptr<okay::console::sys::SystemHost> m_sys;
    std::unique_ptr<okayinstall::win::Registry> m_reg;
    std::string m_exe;
    okay::console::sys::EscapeDetector m_escape;
    okay::console::sys::PowerMenu m_power;
};

}  // namespace

int main(int argc, char** argv) {
    bool windowed = false;
    int frames = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--windowed") windowed = true;
        else if (a == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
    }
    okayuihost::platform::ProgramDesc desc;
    desc.tag = "okayconsole";
    desc.window.title = "OkayConsole";
    desc.window.width = windowed ? 1280 : 1920;
    desc.window.height = windowed ? 720 : 1080;
    desc.window.fullscreen = !windowed;   // borderless, the whole monitor (no mode switch)
    desc.window.borderless = !windowed;
    desc.window.highDpi = true;
    desc.window.resizable = windowed;
    desc.maxFrames = frames;
    std::unique_ptr<Console> app;
#ifdef OKAY_ENABLE_TEST_HOOKS
    okay::testhooks::Runner hooksRun;
    okay::platform::Painter* painterPtr = nullptr;
#endif
    okayuihost::platform::ProgramHooks hooks;
    hooks.start = [&](okay::platform::Backend& be, okay::platform::Painter& painter) {
        OkayUI::design::FollowUserFile();   // the person's design (appearance.json), shared with the launcher
        OkayUI::UseLauncherLook(true);      // the launcher's look and its UI font
        app.reset(new Console(painter));
#ifdef OKAY_ENABLE_TEST_HOOKS
        hooksRun.Start(&be, 0); painterPtr = &painter;
#else
        (void)be;
#endif
        return true;
    };
    hooks.frame = [&](float w, float h) {
#ifdef OKAY_ENABLE_TEST_HOOKS
        // A `shot` saves the frame drawn before this one (the painter still holds it), then the due events go in.
        for (const std::string& shot : hooksRun.TakeShots())
            if (!painterPtr || !okay::testhooks::SavePicture(*painterPtr, shot)) std::fprintf(stderr, "[test-hook] could not save %s\n", shot.c_str());
        hooksRun.Frame();
#endif
        if (app) app->Frame(w, h);
    };
    hooks.wantsQuit = [&] {
#ifdef OKAY_ENABLE_TEST_HOOKS
        if (hooksRun.QuitNow()) return true;
#endif
        return app && app->WantsQuit();
    };
    hooks.title = [] { return std::string("OkayConsole"); };
    hooks.stop = [&] { app.reset(); };
    return okayuihost::platform::RunProgram(desc, hooks);
}
