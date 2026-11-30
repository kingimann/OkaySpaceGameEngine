// OkayConsole (OkayConsole.exe): OkaySpace's fullscreen, controller-first home for a TV, its own program beside the launcher (owner,
// 2026-11-30). Stage 2 adds Friends, Messages and the Store with its install queue (console/src/Pages.hpp, the launcher's account
// data read on a worker: SocialSync), the on-screen keyboard (shared/OnScreenKeyboard.hpp), the notifications and toasts
// (console/system), and writes plays and playtime back to the launcher's files (shared/GameLibrary.hpp). Stage 1: Home (the games row, the focused game's art and Play, news), Library (every game, ordered and filtered with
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
#include "PagesDraw.hpp"         // Friends, Messages, Store, the on-screen keyboard, the toasts (stage 2)
#include "SocialSync.hpp"        // the account server's lists, read on a worker thread
#include "DownloadQueue.hpp"     // shared/: the launcher's download queue (Store's Get, the install queue)
#include "ChatSeen.hpp"          // shared/: which messages were read (the launcher's chat_seen file)
#include "OnScreenKeyboard.hpp"  // shared/: the controller's keyboard
#include "ProgramLink.hpp"       // shared/: one OkayConsole, and the hand-off with the launcher (Return to desktop, Exit, Console mode)
#include "FileLock.hpp"          // shared/: console.cfg and the launcher's files are written under the lock both programs take
#include "NewsFeed.hpp"          // shared/: the launcher's news (news.cfg) for the News cards
#include "Loading.hpp"           // the loading screen's steps and the "Starting <game>" screen (models)
#include "okayconsole/system/Notifications.hpp"   // console/system: the notifications and the toasts
#include "okay/Platform/ChatDelivery.hpp"         // okay::chat::CountUnread, SeenWithFloor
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
#include <set>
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
struct ConsoleSettings { int uiScalePct = 100; int textSize = 0; bool autoUpdate = true; };   // textSize: 0 Normal, 1 Large, 2 Larger; autoUpdate: Store games update at start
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
        else if (k == "auto_update") s.autoUpdate = v != "0";
    }
    return s;
}
void SaveSettings(const fs::path& file, const ConsoleSettings& s) {
    okayfile::RewriteLocked(file, [&](std::string& text) {
        text = "ui_scale=" + std::to_string(s.uiScalePct) + "\ntext_size=" + std::to_string(s.textSize) + "\nauto_update=" + (s.autoUpdate ? "1" : "0") + "\n";
        return true;
    });
}

// The order and the filter of the Library, cycled with X and View.
const int kSorts[] = {2, 1, 3, 0};   // PlayOrder's: Recently played, Name A-Z, Most played, Favourites first
const char* const kSortNames[] = {"Recently played", "Name A\xE2\x80\x93Z", "Most played", "Favourites first"};

class Console {
public:
    explicit Console(okay::platform::Painter& painter) : m_painter(painter) {
        const fs::path self = okay::restart::CurrentExecutable();
        // The launcher's folder (OkayConsole is installed in its Tools/ folder): launcher.cfg, downloads/, notifications.cfg,
        // chat_seen_*.cfg, news.cfg, community/ and the account files are the launcher's, read and written there.
        m_dir = okaylink::SharedDataFolder(self.empty() ? fs::current_path() : self.parent_path());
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
        m_demo = std::getenv("OKAY_UI_DEMO_USER") != nullptr;   // the screenshot runs: sample friends, messages and store
        m_queue.reset(new okaydl::Queue(m_dir / "downloads", okaydl::DefaultFetch(), 2));
        if (!m_demo) m_queue->Share();   // one queue with the launcher: the program that runs first runs the downloads
        m_notes.reset(new okay::console::sys::Notifications(m_demo ? std::string() : m_dir.string()));
        m_notes->Load((std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
        if (m_demo) FillDemo();
        else {   // the launcher's session (one sign-in): the worker makes its own AccountService from the same saved session
            m_social.reset(new C::SocialSync(okay::account::DefaultConfigDir(m_dir),
                                             okay::account::detail::ChooseServerUrl(url, OKAY_DEFAULT_ACCOUNT_URL), key));
            m_social->Start();
        }
        StartBoot();   // the loading screen: OkayConsole gets ready while it shows (Loading.hpp)
        C::WindowRect r; r.w = 1; r.h = 1;   // OkayConsole is fullscreen from the start: nothing to give back
        m_model.Enter(r);
    }
    ~Console() {
        if (m_bootThread) { okay::thr::WaitThread(m_bootThread, nullptr); m_bootThread = nullptr; }
        for (auto& kv : m_covers) if (kv.second.tex) m_painter.DestroyTexture(kv.second.tex);
    }
    bool WantsQuit() const { return m_quit; }
    void SetWindow(okay::platform::Window* w) { m_win = w; }
    /// The program is ending and nothing asked for it (Alt+F4, the window's close message): the launcher comes back.
    void WindowClosed() { if (!m_quit) Leave(okaylink::Leave::WindowClosed); }

    void Frame(float w, float h) {
        const std::uint32_t now = (std::uint32_t)okay::platform::TicksMs();
        if (m_bootScanned && now - m_lastScan > 5000) Rescan();   // new games, a play the launcher recorded (after the loading screen's scan)
        if (now - m_lastPadScan > 2000) { m_pads.OpenAll(); m_lastPadScan = now; }   // a controller plugged in
        PumpGames();      // games this program started: their playtime, written to the launcher's file
        PumpSocial();     // friends, conversations, the store, from the worker
        PumpQueue();      // downloads: start, finish, install
        SyncSeen(false);  // what the launcher marked read meanwhile
        PumpLink();       // the launcher's requests (come forward), its sign-in / sign-out and notifications
        Fill();
        C::Input pad = PadInput();
        // The loading screen: its steps, and any press skips it (the steps carry on behind it).
        if (!m_loading.Gone()) {
            BootFrame();
            if (!m_loading.Skipped() && (pad.Any() || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                          ImGui::IsMouseClicked(0)))
                m_loading.Skip(NowSec());
            if (!m_loading.Skipped()) pad = C::Input();   // nothing reaches Home under it
        }
        GameScreenFrame();
        // The on-screen keyboard takes every press while it is open (the screen under it gets none).
        m_kbThisFrame = m_kb.IsOpen();   // the screen under it reads no keys this frame, even when Done closed it just now
        if (m_kbThisFrame) { KeyboardInput(pad); pad = C::Input(); }
        // The holds that always get back to the desktop (console/system): Guide, Back + Start, or Esc for 3 s; a short Guide is the menu.
        {
            okay::console::sys::EscapeInput ei;
            for (const okay::DeviceIdentity& d : okay::DeviceRegistry::Gamepads()) ei.padButtons |= okay::DeviceRegistry::Live(d.slot).buttons;
            ei.keyEscape = ImGui::IsKeyDown(ImGuiKey_Escape);
            const float dt = ImGui::GetIO().DeltaTime;
            const okay::console::sys::EscapeEvent ev = m_escape.Update(ei, dt);
            if (ev == okay::console::sys::EscapeEvent::GuideTap && !m_kb.IsOpen()) pad.menu = true;
            else if (ev == okay::console::sys::EscapeEvent::ReturnToDesktop) ReturnToDesktop();
        }
        m_power.Tick((double)okay::platform::TicksMs() / 1000.0);   // a question nobody answered closes
        C::Host host = MakeHost();
        host.escapeProgress = m_escape.Progress();
        m_click = C::PageResult();
        const C::Command c = C::Draw(m_model, host, pad);
        Act(c);
        if (m_click.cmd != C::PageCmd::None) HandlePage(m_click);
        const C::Layout lo = BaseLayout(w, h);
        if (m_kb.IsOpen()) { const okaykb::PadResult r = C::DrawKeyboard(m_kb, lo, Style()); if (r != okaykb::PadResult::None) KeyboardDone(r); }
        DrawToasts(lo);
        // Above everything: "Starting <game>" / "Welcome back", then the loading screen.
        if (m_gameScreen.Showing())
            C::DrawGameStart(lo, m_gameTile, m_gameScreen.Words(), m_gameScreen.Opacity(NowSec()), NowSec(), Style(), MakeHost().drawArt);
        const float lop = m_loading.Opacity(NowSec());
        if (lop > 0.0f) C::DrawLoading(lo, m_loading.Status(), m_loading.Progress(), lop, NowSec(), Style(),
                                       m_loading.AllEnded() ? std::string("OkaySpace v" OKAY_ENGINE_VERSION) : std::string("Any button skips this"));
    }

private:
    struct Cover { okay::ui2d::Tex tex = nullptr; int w = 0, h = 0; };

    // ---- The library: the files part (any thread: the loading screen runs it on a worker), then the screen's part ----
    struct FileScan {
        okaygames::History history;
        std::vector<fs::path> scenes, web;
        std::map<std::string, long> secs;
        std::vector<okaynews::Release> news;
    };
    static FileScan ScanFiles(const fs::path& dir) {
        FileScan r;
        r.history = okaygames::ReadHistory(dir / "launcher.cfg");   // the launcher writes it; OkayConsole reads it
        const auto skipOfficial = [&dir](const fs::directory_entry& e) {
            std::error_code ec;
            return e.is_directory(ec) && fs::equivalent(e.path(), dir / "Games" / "Official", ec);
        };
        r.scenes = okaygames::FindScenes(dir, r.history.libraryDirs, skipOfficial);
        r.web = okaygames::FindWebGames(dir, r.history.libraryDirs, skipOfficial);
        r.secs = okaygames::ReadPlaytimeSeconds(okay::Achievements::Dir() + "/playtime.txt");
        r.news = okaynews::ReadHistory(dir / "news.cfg");   // the launcher's What's New notes
        return r;
    }
    void ApplyScan(const FileScan& r) {
        m_lastScan = (std::uint32_t)okay::platform::TicksMs();
        m_history = r.history;
        m_news = r.news;
        const fs::path community = m_dir / "community";
        ScanInstalls();
        ReadBlocked();
        m_library = okaygames::CollectLibrary(r.scenes, r.web, m_exports, m_lastScan, m_history, r.secs,
                                              [&](const std::string& p) { return !okaygames::CommunityItemRoot(community, p).empty(); });
    }
    void Rescan() { ApplyScan(ScanFiles(m_dir)); }

    C::Tile TileOf(const PL::PlayGame& g) {
        C::Tile t;
        t.key = g.path; t.title = g.name;
        if (g.web) { t.line = "Web game"; t.about = "Opens in your web browser"; t.action = C::TileAction::PlayWeb; return t; }
        t.line = g.lastPlayed > 0 ? "Played " + C::AgoText(g.lastPlayed, (long)std::time(nullptr)) : std::string("Never played");
        const std::string pt = PL::PlaytimeText(g.seconds);
        if (!pt.empty()) t.line += "  \xC2\xB7  " + pt;
        const okaygames::ExportInfo& ei = m_exports.Of(fs::path(g.path), (std::uint32_t)okay::platform::TicksMs());
        t.about = g.installed ? "Installed game" : "Your exported game";
        if (!ei.version.empty()) t.about += "  \xC2\xB7  v" + ei.version;
        if (Player().empty()) { t.action = C::TileAction::None; t.about = "The game player is missing: reinstall OkaySpace from the launcher."; }
        // A game from the Store: an update when the Marketplace has a newer file; Installing while that update downloads.
        if (const Install* in = InstallOfGame(g.path)) {
            if (const C::StoreItem* it = StoreItemById(in->itemId)) {
                if (it->state == C::ItemState::Update) { t.action = C::TileAction::Update; t.about = "An update is ready"; }
                else if (it->state == C::ItemState::Downloading || it->state == C::ItemState::Queued) {
                    t.action = C::TileAction::Working; t.progress = std::max(0.0f, it->progress); t.about = "Updating";
                }
            }
        }
        return t;
    }

    void Fill() {
        std::vector<C::Tile> home, library;
        FillStore();   // the store's states first: the game tiles show Update / Installing from them
        for (const okaydl::View& d : m_queue->Items()) {   // games being installed come first on Home
            if (!okaydl::InFlight(d.status) && d.status != okaydl::Status::Paused) continue;
            C::Tile t; t.key = "dl:" + std::to_string(d.id); t.title = d.title; t.action = C::TileAction::Working;
            t.progress = d.Fraction();
            t.line = d.status == okaydl::Status::Paused ? std::string("Paused") : d.status == okaydl::Status::Queued ? std::string("Waiting to install")
                   : "Installing  \xC2\xB7  " + std::to_string((int)(d.Fraction() * 100.0f)) + "%";
            t.about = okaydl::TimeLeftText(okaydl::SecondsLeft(d.received, d.total, d.bytesPerSec));
            if (t.about.empty()) t.about = "From the Store";
            home.push_back(t);
        }
        const std::vector<std::size_t> recent = PL::PlayOrder(m_library, 2, PL::PlayShelf::All, "");
        for (std::size_t k = 0; k < recent.size() && home.size() < 12; ++k) home.push_back(TileOf(m_library[recent[k]]));
        const PL::PlayShelf shelf = (PL::PlayShelf)(m_filter % (int)PL::PlayShelf::Count);
        for (std::size_t i : PL::PlayOrder(m_library, kSorts[m_sort % 4], shelf, "")) library.push_back(TileOf(m_library[i]));
        std::vector<C::Card> news;
        {   // News: the launcher's release notes (news.cfg, shared/NewsFeed.hpp), then the friends online and the unread messages
            for (const okaynews::Card& n : okaynews::Cards(m_news, 3)) { C::Card c; c.key = n.key; c.title = n.title; c.line = n.line; news.push_back(c); }
            if (m_news.empty()) { C::Card c; c.key = "about"; c.title = "OkaySpace v" OKAY_ENGINE_VERSION; c.line = "News shows here once the launcher has it"; news.push_back(c); }
            int online = 0; for (const okayfriends::Person& p : m_friends.People()) if (p.kind == okayfriends::Kind::Friend && p.presence() != okayfriends::Presence::Offline) ++online;
            C::Card f; f.key = "friends"; f.kind = 1; f.online = online > 0; f.title = std::to_string(online) + (online == 1 ? " friend online" : " friends online");
            f.line = "Friends"; news.push_back(f);
            const int unread = C::TotalUnread(m_messages.Conversations());
            C::Card mg; mg.key = "messages"; mg.title = unread ? std::to_string(unread) + " unread" : std::string("No new messages"); mg.line = "Messages"; news.push_back(mg);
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
        {   // Notifications: the newest, and marking them read (console/system's feed)
            std::vector<C::SettingRow> rows;
            rows.push_back({"notes_read", "Mark all as read", std::to_string(m_notes->Unread()) + " new", m_notes->Unread() > 0});
            const long now = (long)std::time(nullptr);
            int n = 0;
            for (const okay::feed::Item& it : m_notes->Feed().items) {
                if (++n > 8) break;
                rows.push_back({"note:" + it.key, (it.read ? "" : "\xE2\x97\x8F ") + it.title, it.wall > 0 ? C::AgoText(it.wall, now) : std::string(), false});
            }
            if (m_notes->Feed().items.empty()) rows.push_back({"note_none", "No notifications", "", false});
            else rows.push_back({"notes_clear", "Clear all", "", true});
            cats.push_back({"Notifications", rows});
        }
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
        cats.push_back({"Store", {{"autoupdate", "Update games automatically", m_settings.autoUpdate ? std::string("On") : std::string("Off"), true}}});
        {   // Account: who is signed in; signed out (or the sign-in expired): signing in is the launcher's, one press away
            std::vector<C::SettingRow> rows{{"user", "Signed in as", m_account->IsLoggedIn() ? m_account->CurrentSession().username : std::string("Not signed in"), false}};
            if (!m_account->IsLoggedIn() && !m_demo) rows.push_back({"signin", "Sign in", "Opens the launcher", true});
            cats.push_back({"Account", rows});
        }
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
        host.unread = m_notes->Unread();
        host.modal = m_kb.IsOpen() || m_kbThisFrame;
        host.pageHints = PageHints();
        host.drawPage = [this](ImDrawList* dl, const C::Layout& lo, ImVec2 o, bool focused) {
            C::PageResult r;
            switch (m_model.CurrentSection()) {
                case C::Section::Friends: r = C::DrawFriends(dl, lo, o, m_friends, Style(), focused); break;
                case C::Section::Messages: r = C::DrawMessages(dl, lo, o, m_messages, Style(), focused); break;
                case C::Section::Store: r = C::DrawStore(dl, lo, o, m_store, Style(), focused); break;
                default: break;
            }
            if (r.cmd != C::PageCmd::None) { m_model.FocusPage(m_model.CurrentSection()); m_click = r; }   // a click: the page has the focus
        };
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
        for (const fs::path& d : {m_dir, m_dir / "Tools"})   // beside OkayConsole, or in Tools/ (the release layout: OkayConsole.exe is beside OkaySpace.exe)
            for (const char* n : {"OkaySpacePlayer.exe", "okay-player.exe", "okay-player"})
                if (fs::is_regular_file(d / n, ec)) return (d / n).string();
        return {};
    }

    void Act(const C::Command& c) {
        const std::vector<C::Tile>& tiles = m_model.Tiles(m_model.CurrentSection());
        const C::Tile* t = c.tile >= 0 && c.tile < (int)tiles.size() ? &tiles[(std::size_t)c.tile] : nullptr;
        switch (c.cmd) {
            case C::Cmd::Primary:
                if (!t) break;
                if (t->action == C::TileAction::Update) { if (const Install* in = InstallOfGame(t->key)) if (const C::StoreItem* it = StoreItemById(in->itemId)) Get(*it); }
                else Play(*t);
                break;
            case C::Cmd::OpenOptions:
                if (t) m_model.ShowOptions(c.tile, {{t->action == C::TileAction::PlayWeb ? "Play in browser" : "Play", 1, C::ActionPressable(t->action)}});
                break;
            case C::Cmd::Option:
                if (c.option == 399 || c.option == 299) m_power.Cancel();   // Cancel / OK
                else if (c.option >= 200 && c.option < 210) PowerChosen((okay::console::sys::PowerAction)(c.option - 200));
                else if (c.option >= 300 && c.option < 310) PowerConfirmed();
                else if (t && c.option == 1) Play(*t);
                else if (c.option == 500) FriendDo(okayfriends::Act::Remove, m_confirmId, true);   // Remove friend, confirmed
                break;
            case C::Cmd::Page: HandlePage(PageStep(c.input)); break;
            case C::Cmd::Power: ShowPowerList(); break;
            case C::Cmd::Sort: m_sort = (m_sort + 1) % 4; break;
            case C::Cmd::Filter: m_filter = (m_filter + 1) % (int)PL::PlayShelf::Count; break;
            case C::Cmd::Setting:
                if (c.setting == "ui") {
                    int i = 0; while (i < 4 && kUiScales[i] != m_settings.uiScalePct) ++i;
                    m_settings.uiScalePct = kUiScales[(i + 1) % 4];
                } else if (c.setting == "text") m_settings.textSize = (m_settings.textSize + 1) % 3;
                else if (c.setting == "autoupdate") m_settings.autoUpdate = !m_settings.autoUpdate;
                else if (c.setting == "signin") { ReturnToDesktop(); break; }   // the launcher's sign-in (OkayConsole stays in the background)
                else if (c.setting == "notes_read") m_notes->MarkAllRead();
                else if (c.setting == "notes_clear") m_notes->ClearAll();
                else if (c.setting == "startup" && m_reg) {
                    std::string err;
                    const bool on = okay::console::sys::QueryStartup(*m_reg, m_exe, nullptr, err) == okay::console::sys::StartupState::On;
                    if (!okay::console::sys::SetStartup(*m_reg, !on, m_exe, err)) std::fprintf(stderr, "[okayconsole] start at sign-in: %s\n", err.c_str());
                }
                SaveSettings(m_dir / "console.cfg", m_settings);
                break;
            case C::Cmd::Leave: ReturnToDesktop(); break;
            case C::Cmd::Exit: Leave(okaylink::Leave::Exit); break;
            default: break;
        }
    }

    // Return to desktop: OkayConsole steps aside (minimised, still running, so it comes back as it was) and the launcher comes
    // forward (started when it was not running); with no launcher, console/system brings the desktop forward.
    void ReturnToDesktop() { Leave(okaylink::Leave::ReturnToDesktop); }
    // Every way out goes through the program link's decision (shared/ProgramLink.hpp DecideLeave).
    void Leave(okaylink::Leave how) {
        m_escape.Reset();
        const fs::path launcher = okaylink::LauncherProgram(m_dir);
        const okaylink::LeaveStep st = okaylink::DecideLeave(how, okaylink::IsRunning(okaylink::Program::Launcher), !launcher.empty());
        const long long now = (long long)std::time(nullptr);
        if (st.showLauncher) okaylink::Ask(okaylink::Program::Launcher, "show", "", now);   // (it may take the foreground: we have it now)
        if (st.startLauncher && !okaycli::StartDetached({launcher.string()}, m_dir.string()))
            std::fprintf(stderr, "[okayconsole] could not start the launcher %s\n", launcher.string().c_str());
        if (st.minimiseConsole) {
            std::string err;
            if (st.showDesktop) { if (!m_sys || !m_sys->ShowDesktop(err)) { if (m_win) m_win->Minimize(); else m_quit = true; } }
            else if (m_win) m_win->Minimize();
            else m_quit = true;
        }
        if (st.quitConsole) m_quit = true;   // games this program started keep running (they were started on their own)
    }
    // ---- The program link: requests for us, and what the launcher changed in the files both programs use ----
    void PumpLink() {
        const std::uint32_t now = (std::uint32_t)okay::platform::TicksMs();
        if ((std::int32_t)(now - m_linkNext) < 0) return;
        m_linkNext = now + 300;
        for (const okaylink::Note& n : okaylink::TakeNotes(okaylink::NoteFile(okaylink::Program::Console), (long long)std::time(nullptr)))
            if (n.kind == "show") BringForward();   // the launcher's Console mode, or a second OkayConsole
        if ((std::int32_t)(now - m_slowNext) < 0) return;
        m_slowNext = now + 1500;
        // Sign-in / sign-out in the launcher: session.txt changed (one sign-in for both programs).
        const long long stamp = m_account->SessionFileStamp();
        if (stamp != m_sessionStamp) {
            m_sessionStamp = stamp;
            if (m_account->SyncSessionFromDisk()) {
                if (m_social) m_social->RefreshSoon();
                if (!m_account->IsLoggedIn()) { m_snap = C::SocialSnapshot(); FillSocial(); }   // signed out: nothing of the account stays on the screen
            }
        }
        if (!m_demo && m_notes->Refresh(now, (long)std::time(nullptr))) {}   // read / cleared in the launcher shows here
    }
    void BringForward() {
        if (!m_win) return;
        m_win->Show();
        if (m_win->IsMinimized()) m_win->Restore();
        m_win->Raise();
    }

    // ======== The loading screen: where OkayConsole gets ready (Loading.hpp; owner, 2026-11-30) ========
    // Every step is real work: the sign-in checked with the server (the social worker), the library and the installed
    // programs (a worker thread of its own), the Home row's covers decoded (a few per frame: textures belong to this thread),
    // friends, messages and the Store list (the social worker's first round), updates (from that list; Store games queued
    // when Settings > Store > Update games automatically is on), the controllers. A step that fails or runs out of time
    // becomes a notification.
    struct BootScan {
        fs::path dir;
        FileScan out;
        std::vector<std::string> missing;   // installed programs that are not there (or empty)
        okay::thr::AtomicInt done;
    };
    struct BootCheck { okay::thr::AtomicInt done; std::string notice; };
    static int BootScanMain(void* p) {
        BootScan* b = static_cast<BootScan*>(p);
        b->out = ScanFiles(b->dir);
        // The installed programs: there and not empty (a quick look; Versions > Verify files in the launcher checks every byte).
        const struct { const char* what; std::vector<const char*> names; } progs[] = {
            {"the launcher", {"OkaySpace.exe", "OkaySpace"}},
            {"the game player", {"OkaySpacePlayer.exe", "okay-player.exe", "okay-player"}},
            {"the editor", {"OkayEngine.exe", "OkaySpaceEngine.exe", "okay-editor.exe", "okay-editor", "OkayEngine"}},
        };
        for (const auto& pr : progs) {
            bool ok = false;
            std::error_code ec;
            for (const fs::path& d : {b->dir, b->dir / "Tools"})
                for (const char* n : pr.names)
                    if (fs::is_regular_file(d / n, ec) && fs::file_size(d / n, ec) > 0 && !ec) ok = true;
            if (!ok) b->missing.push_back(pr.what);
        }
        okay::thr::AtomicSet(&b->done, 1);
        return 0;
    }
    void StartBoot() {
        const double now = NowSec();
        m_lastScan = (std::uint32_t)okay::platform::TicksMs();
        m_loading.Add("signin", "Checking your sign-in\xE2\x80\xA6", 1.0f, 8.0);
        m_loading.Add("library", "Loading your games\xE2\x80\xA6", 2.0f, 10.0);
        m_loading.Add("covers", "Getting the covers ready\xE2\x80\xA6", 2.0f, 10.0);
        m_loading.Add("social", "Getting friends, messages and the Store\xE2\x80\xA6", 2.0f, 12.0);
        m_loading.Add("updates", "Looking for updates\xE2\x80\xA6", 1.0f, 14.0);
        m_loading.Add("controllers", "Finding your controllers\xE2\x80\xA6", 0.5f, 3.0);
        m_loading.Add("programs", "Checking OkaySpace's programs\xE2\x80\xA6", 0.5f, 6.0);
        for (const char* k : {"signin", "library", "social", "updates", "controllers", "programs"}) m_loading.Start(k, now);
        // Controllers: opened in the constructor (PadSet::OpenAll); the button pictures follow the pad used last.
        m_loading.Finish("controllers", now);
        // The library and the programs: on a worker thread (okay::thr; no std::thread, rule 21a).
        m_boot.reset(new BootScan());
        m_boot->dir = m_dir;
        m_bootThread = okay::thr::CreateThread(BootScanMain, "okay-console-scan", m_boot.get());
        if (!m_bootThread) BootScanMain(m_boot.get());   // no thread: here (the screen waits one frame)
        // The sign-in: asked of the server on the social worker (CheckSession: renews the token when it can).
        if (m_demo || !m_social || !m_account->IsLoggedIn()) m_loading.Finish("signin", now);
        else {
            m_signinCheck = std::make_shared<BootCheck>();
            std::shared_ptr<BootCheck> chk = m_signinCheck;
            m_social->Run([chk](okay::account::AccountService& a) {
                switch (a.CheckSession()) {
                    case okay::account::SessionCheck::Rejected:
                        chk->notice = "Your sign-in has expired. Sign in again: Settings > Account > Sign in."; break;
                    case okay::account::SessionCheck::Unreachable:
                        chk->notice = "Couldn't reach the account server. Friends and the Store may be out of date."; break;
                    default: break;
                }
                okay::thr::AtomicSet(&chk->done, 1);
                return std::string();
            });
        }
        if (m_demo || !m_social) m_loading.Finish("social", now);
    }
    void BootFrame() {
        const double now = NowSec();
        m_loading.Update(now);
        if (m_boot && !m_bootScanned && okay::thr::AtomicGet(&m_boot->done)) {
            if (m_bootThread) { okay::thr::WaitThread(m_bootThread, nullptr); m_bootThread = nullptr; }
            ApplyScan(m_boot->out);
            m_bootScanned = true;
            m_loading.Finish("library", now);
            std::string missing;
            for (std::size_t i = 0; i < m_boot->missing.size(); ++i) missing += (i ? ", " : "") + m_boot->missing[i];
            m_loading.Finish("programs", now, missing.empty() ? std::string() : "Missing or damaged: " + missing + ". Open the launcher's Versions > Verify files to repair.");
            // The covers of Home's first games, decoded now so the row never pops in (at most 96 MB of pixels).
            const std::vector<std::size_t> order = PL::PlayOrder(m_library, 2, PL::PlayShelf::All, "");
            for (std::size_t k = 0; k < order.size() && k < 16; ++k) m_coverQueue.push_back(m_library[order[k]].path);
            m_loading.Start("covers", now);
        }
        if (m_bootScanned && !C::StepEnded(m_loading.Step("covers")->state)) {
            for (int n = 0; n < 2 && m_coverAt < m_coverQueue.size(); ++n) {   // two a frame: the screen keeps moving
                const Cover& c = CoverOf(m_coverQueue[m_coverAt++]);
                m_coverBytes += (std::size_t)c.w * (std::size_t)c.h * 4u;
                if (m_coverBytes > (std::size_t)96 << 20) { m_coverAt = m_coverQueue.size(); break; }
            }
            m_loading.SetFraction("covers", m_coverQueue.empty() ? 1.0f : (float)m_coverAt / (float)m_coverQueue.size());
            if (m_coverAt >= m_coverQueue.size()) m_loading.Finish("covers", now);
        }
        if (m_signinCheck && okay::thr::AtomicGet(&m_signinCheck->done)) {
            m_loading.Finish("signin", now, m_signinCheck->notice);
            m_signinCheck.reset();
        }
        if (m_snap.revision > 0 || (m_demo && !m_snap.friends.empty())) m_loading.Finish("social", now);
        // Updates: from the Store's list once the games and the list are in; the shared queue carries on what was running.
        const C::LoadStep* up = m_loading.Step("updates");
        const C::LoadStep* so = m_loading.Step("social");
        if (up && up->state == C::StepState::Running && m_bootScanned && so && C::StepEnded(so->state)) {
            FillStore();
            int ready = 0;
            for (const C::StoreItem& it : m_store.Items()) {
                if (it.state != C::ItemState::Update) continue;
                ++ready;
                if (m_settings.autoUpdate && !m_demo) Get(it);   // Settings > Store > Update games automatically
            }
            m_bootUpdates = ready;
            m_loading.Finish("updates", now);
        }
        for (const std::string& n : m_loading.TakeNotices())
            Note(okay::feed::System, "boot:" + n, "While OkayConsole was getting ready", n, -1, (std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
        if (m_loading.AllEnded() && !m_bootSummary) {
            m_bootSummary = true;
            int online = 0;
            for (const okayfriends::Person& p : m_friends.People()) if (p.kind == okayfriends::Kind::Friend && p.presence() != okayfriends::Presence::Offline) ++online;
            m_loading.SetSummary(C::LoadSummary(m_bootUpdates, m_queue ? m_queue->Active() : 0, online, C::TotalUnread(m_messages.Conversations())));
        }
    }

    // ---- "Starting <game>": until its window is up (or 15 s), then OkayConsole steps aside; "Welcome back" after ----
    void GameScreenFrame() {
        const double now = NowSec();
        int window = -1;
        if (m_gameScreen.Current() == C::GameStartScreen::Phase::Starting) {
            for (const Running& r : m_games)
                if (r.path == m_gameScreen.Key() && m_sys) window = m_sys->ProgramHasWindow(r.child->ProcessId());
        }
        if (m_gameScreen.Update(now, window) && m_win) m_win->Minimize();
    }

    // ---- Power (console/system's PowerMenu): the list, then its confirmation step, then the Windows call ----
    okay::console::sys::Situation PowerSituation() const {
        okay::console::sys::Situation s;
        s.gameRunning = !m_games.empty();
        if (!m_games.empty()) s.gameName = m_games.front().title;
        s.downloadsActive = m_queue ? m_queue->Active() : 0;   // the confirmation names the downloads that will stop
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
            // The launcher's checks before a game starts (shared/GameLibrary.hpp CheckGameLaunch): only exported games, and
            // anti-cheat as Settings > Behavior in the launcher has it.
            const bool exported = m_exports.Of(fs::path(t.key), (std::uint32_t)okay::platform::TicksMs()).exported;
            const okaygames::LaunchCheck chk = okaygames::CheckGameLaunch(t.key, exported, okaygames::AntiCheatModeOf(m_dir / "launcher.cfg"));
            if (!chk.allow) { m_model.ShowOptions(-1, {{"OK", 299, true}}, "Can't play " + t.title, chk.message); return; }
            if (!chk.message.empty()) Note(okay::feed::System, "anticheat:" + t.key, "Anti-cheat", chk.message, -1, (std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
            argv = {Player(), t.key};
        } else return;
        std::unique_ptr<okaycli::Child> child(new okaycli::Child());
        std::string err;
        // On its own (okaycli::Child::StartDetached): the game keeps running when OkayConsole closes; it is still watched for playtime.
        if (child->StartDetached(argv, fs::path(t.key).parent_path().string(), err)) {
            Running r; r.child = std::move(child); r.path = t.key; r.title = t.title; r.lastCredit = NowSec();
            m_games.push_back(std::move(r));
            if (t.action == C::TileAction::Play) { m_gameTile = t; m_gameScreen.Started(t.title, t.key, NowSec()); }   // "Starting <game>..."
            // The play goes into the launcher's history (launcher.cfg: recently played, the count, the time), as a launcher play would.
            okaygames::RecordPlayInFile(m_dir / "launcher.cfg", t.key, (long)std::time(nullptr));
            Rescan();
        } else std::fprintf(stderr, "[okayconsole] could not start %s: %s\n", t.title.c_str(), err.c_str());
    }


    // ======== Stage 2: Friends, Messages, Store, the keyboard, notifications, play history ========

    // A notification, posted once per key in this run (Post saves the file; the lists are read again every few seconds).
    void Note(int kind, const std::string& id, const std::string& title, const std::string& body, int page, std::uint32_t ticks, long wall) {
        if (!m_posted.insert(std::to_string(kind) + ":" + id + "\n" + body).second) return;
        (void)page;   // one notifications.cfg for both programs: no page number (the launcher would read it as one of its tabs)
        m_notes->Post(kind, id, title, body, -1, ticks, wall);
    }
    static double NowSec() { return (double)okay::platform::TicksMs() / 1000.0; }
    C::PageStyle Style() const {
        C::PageStyle st;
        st.accent = okaytheme::DesignAccent(OkayUI::design::CurrentTokens());
        st.now = (long)std::time(nullptr);
        const okay::DeviceIdentity active = okay::DeviceRegistry::Active();
        st.padActive = active.kind == okay::DeviceKind::Gamepad; st.padStyle = active.style;
        return st;
    }
    // The screen's sizes (for the keyboard and the toasts, drawn above the page).
    C::Layout BaseLayout(float w, float h) const {
        C::LayoutIn li; li.w = w; li.h = h; li.uiScale = (float)m_settings.uiScalePct / 100.0f; li.textScale = kTextScales[m_settings.textSize];
        return C::ComputeLayout(li, [](const std::string& t, float px) { return (float)t.size() * px * 0.5f; });
    }

    // ---- Games this program started: their time goes into the launcher's playtime file (read, add, write) ----
    void PumpGames() {
        const double now = NowSec();
        for (auto it = m_games.begin(); it != m_games.end();) {
            std::string o, e;
            const bool running = it->child->Poll(o, e);
            if (!running || now - it->lastCredit >= 60.0) {   // a minute at a time, as the launcher does (a crash loses at most a minute)
                const long secs = (long)(now - it->lastCredit);
                okaygames::CreditPlaytime(fs::path(okay::Achievements::Dir()) / "playtime.txt", okaygames::PlaytimeKeyFor(it->path),
                                          okaygames::PlaytimeLabel(okaygames::GameTitleFromPath(it->path)), secs, (long)std::time(nullptr));
                it->lastCredit = now;
            }
            if (!running && it->path == m_gameScreen.Key()) { m_gameScreen.Ended(now); BringForward(); }   // "Welcome back"
            if (!running) it = m_games.erase(it); else ++it;
        }
    }

    // ---- Who is blocked (the launcher's block= lines): they never count as unread and show as blocked ----
    void ReadBlocked() {
        m_blocked.clear();
        std::ifstream f(m_dir / "launcher.cfg");
        std::string line;
        while (std::getline(f, line)) if (line.rfind("block=", 0) == 0 && line.size() > 6) m_blocked.insert(line.substr(6));
    }

    // ---- Which messages were read: the launcher's chat_seen file, merged both ways (shared/ChatSeen.hpp) ----
    void SyncSeen(bool write) {
        const std::string user = m_snap.signedIn ? m_account->CurrentSession().username : std::string();
        if (user.empty() || m_demo) return;
        const fs::path file = okaychat::SeenFile(m_dir, user);
        std::error_code ec;
        if (user != m_seenUser) { m_seenUser = user; m_seen = okaychat::ReadSeen(file); m_seenStamp = fs::last_write_time(file, ec); m_seenNext = 0; }
        const std::uint32_t now = (std::uint32_t)okay::platform::TicksMs();
        if (!write && now < m_seenNext) return;
        m_seenNext = now + 2000;
        const fs::file_time_type t = fs::last_write_time(file, ec);
        if (!ec && t != m_seenStamp) { m_seenStamp = t; if (okaychat::MergeSeen(m_seen, okaychat::ReadSeen(file))) FillSocial(); }
        if (write && okaychat::WriteSeen(file, m_seen)) m_seenStamp = fs::last_write_time(file, ec);
    }
    void MarkRead(const std::string& key) {
        for (const C::Conversation& c : m_messages.Conversations()) {
            if (c.key != key || c.lastId <= 0) continue;
            if (!c.group) { long& v = m_seen.dm[key.substr(2)]; if (c.lastId <= v) return; v = c.lastId; }
            else { long& v = m_seen.group[std::atol(key.c_str() + 2)]; if (c.lastId <= v) return; v = c.lastId; }
            SyncSeen(true);
            m_notes->MarkRead(okay::console::sys::NotificationKey(okay::feed::Message, key + ":" + std::to_string(c.lastId)));   // no toast for what is on the screen
            const long lastId = c.lastId;
            const bool group = c.group;
            const std::string peer = key.substr(2);
            if (m_social) m_social->Run([group, peer, lastId](okay::account::AccountService& a) {   // the read mark on the server too
                okay::Messages ms(a);
                if (group) ms.MarkGroupRead(std::atol(peer.c_str()), lastId); else ms.MarkRead(peer, lastId);
                return std::string();
            });
            FillSocial();
            return;
        }
    }

    // ---- The worker's lists into the pages, and the notifications they bring ----
    void PumpSocial() {
        if (!m_social) return;
        C::SocialSnapshot got;
        if (!m_social->Take(got, m_snap.revision)) return;
        for (const std::string& said : got.said) Note(okay::feed::System, "said:" + std::to_string(++m_saidCount), said, "", -1,
                                                             (std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
        got.said.clear();
        m_snap = std::move(got);
        SyncSeen(false);
        FillSocial();
    }
    std::string NameOf(const std::string& uid) const {
        for (const okay::Friend& f : m_snap.friends) if (f.id == uid) return !f.display.empty() ? f.display : f.username;
        return "Someone";
    }
    void FillSocial() {
        const std::uint32_t ticks = (std::uint32_t)okay::platform::TicksMs();
        const long wall = (long)std::time(nullptr);
        const okay::chat::UnreadSummary unread = okay::chat::CountUnread(m_snap.unread, m_snap.myId,
                                                                         okay::chat::SeenWithFloor(m_seen.dm, m_snap.unread, m_seen.floor), m_blocked);
        // Friends: the launcher's Person, grouped by its rules.
        std::vector<okayfriends::Person> people;
        std::map<std::string, C::FriendProfile> profiles;
        for (const okay::Friend& f : m_snap.friends) {
            okayfriends::Person p;
            p.id = f.id; p.name = !f.display.empty() ? f.display : f.username; p.username = f.username; p.playing = f.playing;
            p.sessionCode = f.sessionCode; p.customStatus = f.customStatus; p.avatar = f.avatar; p.rowId = f.rowId; p.lastSeen = f.lastSeen;
            p.online = f.online; p.blocked = m_blocked.count(f.id) != 0;
            p.kind = f.status == "accepted" ? okayfriends::Kind::Friend : f.incoming ? okayfriends::Kind::Incoming : okayfriends::Kind::Outgoing;
            auto u = unread.perPeer.find(f.id); p.unread = u == unread.perPeer.end() ? 0 : u->second;
            people.push_back(p);
            profiles[f.id] = C::FriendProfile{f.bio, f.favoriteGame, f.location};
            // Notifications: someone came online, a new friend request.
            const bool online = p.kind == okayfriends::Kind::Friend && p.presence() != okayfriends::Presence::Offline;
            auto was = m_wasOnline.find(f.id);
            if (!m_firstFriends && online && (was == m_wasOnline.end() || !was->second))
                Note(okay::feed::FriendOnline, f.id + ":" + std::to_string(wall / 600), p.name + " is online", f.playing.empty() ? "Say hello in Messages" : f.playing, (int)C::Section::Friends, ticks, wall);
            m_wasOnline[f.id] = online;
            if (p.kind == okayfriends::Kind::Incoming)
                Note(okay::feed::Friend, f.id, p.name + " wants to be your friend", "Accept or decline in Friends", (int)C::Section::Friends, ticks, wall);
        }
        if (!m_snap.friends.empty() || m_snap.signedIn) m_firstFriends = false;
        m_friends.SetPeople(people, profiles);
        // Conversations: direct ones and groups, newest first, with their unread numbers.
        std::vector<C::Conversation> convs;
        for (const okay::Messages::ConversationPreview& cp : m_snap.convs) {
            if (m_blocked.count(cp.uid)) continue;
            C::Conversation c; c.key = "d:" + cp.uid; c.title = NameOf(cp.uid); c.when = cp.when; c.lastId = cp.lastId;
            c.preview = (cp.lastMine ? "You: " : "") + OneLine(cp.lastBody);
            auto sd = m_seen.dm.find(cp.uid);
            const long seen = std::max(sd == m_seen.dm.end() ? 0L : sd->second, m_seen.floor);
            c.unread = okayfriends::UnreadFor(unread.perPeer, cp.uid, !cp.lastMine && cp.lastId > seen);
            for (const okay::Friend& f : m_snap.friends) if (f.id == cp.uid) c.online = f.online;
            convs.push_back(c);
        }
        for (const okay::Messages::GroupConvo& g : m_snap.groups) {
            C::Conversation c; c.key = "g:" + std::to_string(g.id); c.group = true; c.members = g.members;
            c.title = g.title.empty() ? std::string("Group chat") : g.title; c.when = g.when; c.lastId = g.lastId;
            c.preview = g.lastBody.empty() ? std::string("No messages yet") : (g.lastSender.empty() ? "" : g.lastSender + ": ") + OneLine(g.lastBody);
            auto sg = m_seen.group.find(g.id);
            const long seen = std::max(g.lastRead, sg == m_seen.group.end() ? 0L : sg->second);
            c.unread = g.lastId > seen ? 1 : 0;
            convs.push_back(c);
        }
        std::stable_sort(convs.begin(), convs.end(), [](const C::Conversation& a, const C::Conversation& b) { return a.when > b.when; });
        for (const C::Conversation& c : convs)   // a new message (not in the conversation being read)
            if (c.unread > 0 && !(c.key == m_messages.OpenKey() && m_model.CurrentSection() == C::Section::Messages))
                Note(okay::feed::Message, c.key + ":" + std::to_string(c.lastId), "New message from " + c.title, c.preview, (int)C::Section::Messages, ticks, wall);
        m_messages.SetConversations(convs);
        if (!m_snap.threadKey.empty() && m_snap.threadKey == m_messages.OpenKey()) {
            m_messages.SetThread(m_snap.threadKey, m_snap.thread);
            if (m_model.CurrentSection() == C::Section::Messages) MarkRead(m_snap.threadKey);
        }
    }
    static std::string OneLine(std::string s) {
        for (char& c : s) if (c == '\n' || c == '\r') c = ' ';
        if (s.size() > 140) { s.resize(140); while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back(); if (!s.empty()) s.pop_back(); s += "\xE2\x80\xA6"; }
        return s;
    }

    // ---- Installed Store items: the downloads' notes (<file>.okayasset: id, url) and the community folders they went into ----
    struct Install { long itemId = 0; std::string url; fs::path folder; };
    void ScanInstalls() {
        m_installs.clear();
        std::error_code ec;
        const fs::path dl = m_dir / "downloads", community = m_dir / "community";
        if (!fs::is_directory(dl, ec)) return;
        for (const fs::directory_entry& e : fs::directory_iterator(dl, ec)) {
            const fs::path p = e.path();
            if (p.extension() != ".okayasset") continue;
            std::ifstream f(p);
            std::string line; Install in;
            while (std::getline(f, line)) {
                if (line.rfind("id=", 0) == 0) in.itemId = std::atol(line.c_str() + 3);
                else if (line.rfind("url=", 0) == 0) in.url = line.substr(4);
            }
            const fs::path file = p.parent_path() / p.stem();   // "<file>.okayasset" -> "<file>"
            in.folder = community / file.stem();
            if (in.itemId <= 0 || !fs::exists(file, ec)) continue;
            auto& slot = m_installs[in.itemId];
            if (fs::is_directory(in.folder, ec) || slot.folder.empty()) slot = in;
        }
    }
    const Install* InstallOfGame(const std::string& path) const {
        const fs::path root = okaygames::CommunityItemRoot(m_dir / "community", path);
        if (root.empty()) return nullptr;
        std::error_code ec;
        for (const auto& kv : m_installs) if (fs::equivalent(kv.second.folder, root, ec)) return &kv.second;
        return nullptr;
    }
    const C::StoreItem* StoreItemById(long id) const {
        for (const C::StoreItem& it : m_store.Items()) if (it.id == id) return &it;
        return nullptr;
    }

    // ---- The Store's items with their states, and the install queue's rows ----
    void FillStore() {
        const std::vector<okaydl::View> q = m_queue->Items();
        std::vector<C::StoreItem> items;
        for (const okay::WorkshopItem& w : m_snap.store) {
            if (w.status != "approved") continue;
            C::StoreItem it; it.id = w.id; it.title = w.title; it.author = w.author; it.kind = w.kind; it.description = w.description;
            it.downloads = w.downloads; it.featured = w.featured;
            std::error_code ec;
            auto in = m_installs.find(w.id);
            const bool installed = in != m_installs.end() && fs::is_directory(in->second.folder, ec);
            it.state = w.url.empty() ? C::ItemState::NoFile : !installed ? C::ItemState::Get : in->second.url != w.url ? C::ItemState::Update : C::ItemState::Installed;
            for (const okaydl::View& d : q) {   // the newest download of this item decides while it is not finished
                if (d.itemId != std::to_string(w.id)) continue;
                if (d.status == okaydl::Status::Queued) { it.state = C::ItemState::Queued; it.progress = 0.0f; }
                else if (d.status == okaydl::Status::Downloading) { it.state = C::ItemState::Downloading; it.progress = d.Fraction(); }
                else if (d.status == okaydl::Status::Paused) { it.state = C::ItemState::Paused; it.progress = d.Fraction(); }
                else if (d.status == okaydl::Status::Failed && !installed) it.state = C::ItemState::Failed;
            }
            if (it.state == C::ItemState::Update && !m_demo)
                Note(okay::feed::Update, std::to_string(w.id) + ":" + okaydl::FileNameFromUrl(w.url, "file"), "Update ready", w.title,
                              (int)C::Section::Home, (std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
            items.push_back(it);
        }
        m_store.SetItems(items);
        std::vector<C::QueueRow> rows;
        for (const okaydl::View& d : q) {
            C::QueueRow r; r.id = d.id; r.title = d.title; r.status = (int)d.status; r.progress = d.Fraction();
            r.detail = d.total > 0 ? okaydl::HumanBytes(d.received) + " of " + okaydl::HumanBytes(d.total) : okaydl::HumanBytes(d.received);
            if (d.status == okaydl::Status::Downloading) { const std::string left = okaydl::TimeLeftText(okaydl::SecondsLeft(d.received, d.total, d.bytesPerSec)); if (!left.empty()) r.detail += "  \xC2\xB7  " + left; }
            if (d.status == okaydl::Status::Queued) { const int at = m_queue->PlaceInLine(d.id); r.detail = at == 1 ? "Waiting: next in line" : "Waiting: " + std::to_string(at) + " in line"; }
            if (d.status == okaydl::Status::Done) r.detail = "Ready to play from Home";
            if (d.status == okaydl::Status::Failed) r.detail = "The download stopped. Try again.";
            rows.push_back(r);
        }
        m_store.SetQueue(rows);
    }
    void Get(const C::StoreItem& it) {
        for (const okay::WorkshopItem& w : m_snap.store) {
            if (w.id != it.id || w.url.empty()) continue;
            // A .zip is installed when it has downloaded, by whichever program runs the downloads (the queue does it): an update
            // into the folder it is installed in, else community/<file name>.
            const std::string file = okaydl::FileNameFromUrl(w.url, w.title.empty() ? std::string("download") : w.title);
            std::string installTo;
            okaydl::View probe; probe.dest = file;
            if (probe.IsZip()) {
                auto in = m_installs.find(w.id);
                installTo = (in != m_installs.end() && !in->second.folder.empty() ? in->second.folder : m_dir / "community" / fs::path(file).stem()).string();
            }
            const int id = m_queue->Add(w.url, w.title, w.kind, w.author, std::to_string(w.id), installTo);
            if (m_social) m_social->Run([wid = w.id, dls = w.downloads](okay::account::AccountService& a) { okay::Workshop(a).NoteDownload(wid, dls); return std::string(); });
            Note(okay::feed::Download, "queued:" + std::to_string(id), "Added to your downloads", w.title, (int)C::Section::Store,
                          (std::uint32_t)okay::platform::TicksMs(), (long)std::time(nullptr));
            return;
        }
    }
    // Downloads: start what may start; a finished .zip is unpacked into the community folder (installed), then the library sees it.
    void PumpQueue() {
        m_queue->Pump(NowSec());
        const std::vector<okaydl::View> items = m_queue->Items();
        if (!m_queueSeeded) {   // what finished before this program started (the launcher's list) says nothing now
            m_queueSeeded = true;
            for (const okaydl::View& d : items) if (okaydl::Finished(d.status)) m_queueTold.insert(d.id);
        }
        for (const okaydl::View& d : items) {
            if (!okaydl::Finished(d.status) || !m_queueTold.insert(d.id).second) continue;
            const std::uint32_t ticks = (std::uint32_t)okay::platform::TicksMs();
            const long wall = (long)std::time(nullptr);
            if (d.status == okaydl::Status::Failed)
                Note(okay::feed::Download, std::to_string(d.id), "Download failed", d.title, (int)C::Section::Store, ticks, wall);
            if (d.status != okaydl::Status::Done) continue;
            if (d.install == 2) Note(okay::feed::Download, std::to_string(d.id), "Installed", d.title + " is ready to play", (int)C::Section::Home, ticks, wall);
            else if (d.install == 3) Note(okay::feed::Download, std::to_string(d.id), "Couldn't install", d.title, (int)C::Section::Store, ticks, wall);
            else Note(okay::feed::Download, std::to_string(d.id), "Download finished", d.title, (int)C::Section::Store, ticks, wall);
            m_lastScan = 0;   // look for the new game soon
        }
    }

    // ---- The pages' presses and what they ask for ----
    C::PageResult PageStep(const C::Input& in) {
        switch (m_model.CurrentSection()) {
            case C::Section::Friends: return m_friends.Step(in);
            case C::Section::Messages: return m_messages.Step(in);
            case C::Section::Store: return m_store.Step(in);
            default: return {};
        }
    }
    void HandlePage(const C::PageResult& r) {
        switch (r.cmd) {
            case C::PageCmd::LeaveUp: m_model.FocusTab(); break;
            case C::PageCmd::LeaveBack: m_model.GoHome(); break;
            case C::PageCmd::AddFriend: m_kb.Open("", 64, "Add a friend: type their user name"); m_kbFor = KbFor::AddFriend; break;
            case C::PageCmd::FriendAction: FriendDo((okayfriends::Act)r.act, r.key, false); break;
            case C::PageCmd::OpenConversation: OpenConversation(r.key); break;
            case C::PageCmd::Compose: {
                const C::Conversation* c = m_messages.Open();
                m_kb.Open("", 2000, "Message to " + (c ? c->title : std::string("them")));
                m_kbFor = KbFor::Message; m_kbKey = r.key;
                break;
            }
            case C::PageCmd::Get: if (r.index >= 0 && r.index < (int)m_store.Items().size()) Get(m_store.Items()[(std::size_t)r.index]); break;
            case C::PageCmd::QueueAction:
                switch ((C::QueueAct)r.act) {
                    case C::QueueAct::Pause: m_queue->Pause(r.id); break;
                    case C::QueueAct::Resume: case C::QueueAct::Retry: m_queue->Resume(r.id); m_queueTold.erase(r.id); break;
                    case C::QueueAct::Cancel: m_queue->Cancel(r.id); break;
                    case C::QueueAct::Remove: m_queue->Remove(r.id); break;
                    case C::QueueAct::MoveToFront: m_queue->MoveToFront(r.id); break;
                }
                break;
            default: break;
        }
    }
    void OpenConversation(const std::string& key) {
        m_messages.OpenFor(key);
        if (m_social) m_social->WantThread(key);
        else if (m_demo) m_messages.SetThread(key, m_demoThreads[key]);
        MarkRead(key);
    }
    // A friend button (the launcher's friend menu, the parts OkayConsole does). Remove asks first.
    void FriendDo(okayfriends::Act act, const std::string& id, bool confirmed) {
        const okayfriends::Person* p = nullptr;
        for (const okayfriends::Person& q : m_friends.People()) if (q.id == id) p = &q;
        if (!p) return;
        const std::string name = p->name;
        const long row = p->rowId;
        using A = okayfriends::Act;
        if (act == A::Message) {
            m_model.FocusPage(C::Section::Messages);
            const std::string key = "d:" + id;
            bool have = false;
            for (const C::Conversation& c : m_messages.Conversations()) have = have || c.key == key;
            if (!have) {   // a first message: the conversation exists from now on
                std::vector<C::Conversation> convs = m_messages.Conversations();
                C::Conversation c; c.key = key; c.title = name; c.preview = "New conversation"; c.when = (long)std::time(nullptr); c.online = p->online;
                convs.insert(convs.begin(), c);
                m_messages.SetConversations(convs);
            }
            OpenConversation(key);
            return;
        }
        if (act == A::Remove && !confirmed) {
            m_confirmId = id;
            m_model.ShowOptions(-1, {{"Remove friend", 500, true}, {"Cancel", 599, true}}, "Remove friend", okayfriends::ConfirmText(A::Remove, name), 1);
            return;
        }
        if (m_demo) {   // the screenshot runs: change the sample list in place
            std::vector<okayfriends::Person> people = m_friends.People();
            for (auto it = people.begin(); it != people.end(); ++it) {
                if (it->id != id) continue;
                if (act == A::Accept) it->kind = okayfriends::Kind::Friend; else people.erase(it);
                break;
            }
            m_friends.SetPeople(people);
            return;
        }
        if (!m_social) return;
        m_social->Run([act, row, name](okay::account::AccountService& a) {
            okay::Friends fr(a);
            if (act == A::Accept) return fr.Accept(row) ? "You're now friends with " + name : std::string("Couldn't accept the request. Try again in a moment.");
            const bool ok = fr.Remove(row);
            if (!ok) return std::string("Couldn't reach the server. Try again in a moment.");
            return act == A::Remove ? "Removed " + name + " from your friends" : act == A::Decline ? "Declined " + name : "Cancelled the request to " + name;
        });
    }

    // ---- The on-screen keyboard ----
    void KeyboardInput(const C::Input& pad) {
        okaykb::PadInput in;
        in.up = pad.up; in.down = pad.down; in.left = pad.left; in.right = pad.right;
        in.accept = pad.accept; in.back = pad.back; in.backspace = pad.sort; in.space = pad.options; in.shift = pad.prevTab; in.done = pad.menu;
        // The physical keyboard types too (a keyboard on the couch).
        ImGuiIO& io = ImGui::GetIO();
        for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
            const unsigned c = io.InputQueueCharacters[i];
            if (c < 0x20 || c == 0x7F || (c >= 0xD800 && c <= 0xDFFF)) continue;
            std::string u8;
            if (c < 0x80) u8 += (char)c;
            else if (c < 0x800) { u8 += (char)(0xC0 | (c >> 6)); u8 += (char)(0x80 | (c & 0x3F)); }
            else { u8 += (char)(0xE0 | (c >> 12)); u8 += (char)(0x80 | ((c >> 6) & 0x3F)); u8 += (char)(0x80 | (c & 0x3F)); }
            m_kb.Type(u8);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) in.backspace = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) in.done = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) in.back = true;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) in.up = true;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) in.down = true;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) in.left = true;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) in.right = true;
        const okaykb::PadResult r = m_kb.Step(in);
        if (r == okaykb::PadResult::Accepted || r == okaykb::PadResult::Cancelled) KeyboardDone(r);
    }
    void KeyboardDone(okaykb::PadResult r) {
        if (r != okaykb::PadResult::Accepted && r != okaykb::PadResult::Cancelled) return;
        const KbFor what = m_kbFor;
        m_kbFor = KbFor::None;
        m_kb.Close();
        std::string text = m_kb.Text();
        while (!text.empty() && text.back() == ' ') text.pop_back();
        while (!text.empty() && text.front() == ' ') text.erase(0, 1);
        if (r == okaykb::PadResult::Cancelled || text.empty()) return;
        if (what == KbFor::AddFriend) {
            if (m_demo) return;
            if (m_social) m_social->Run([text](okay::account::AccountService& a) {
                std::string err;
                return okay::Friends(a).Request(text, &err) ? "Friend request sent to " + text : (err.empty() ? std::string("Couldn't send the request.") : err);
            });
        } else if (what == KbFor::Message) {
            const std::string key = m_kbKey;
            if (m_demo) {   // the screenshot runs: the message shows at once
                C::ChatLine l; l.id = (long)m_demoThreads[key].size() + 100; l.mine = true; l.body = text; l.when = (long)std::time(nullptr);
                m_demoThreads[key].push_back(l);
                m_messages.SetThread(key, m_demoThreads[key]);
                return;
            }
            if (m_social) m_social->Run([key, text](okay::account::AccountService& a) {
                okay::Messages ms(a);
                const bool ok = key.rfind("g:", 0) == 0 ? ms.SendGroup(std::atol(key.c_str() + 2), text) : ms.Send(key.substr(2), text);
                return ok ? std::string() : std::string("Your message wasn't sent. Try again.");
            });
        }
    }

    // ---- The toasts: one at a time for 4 seconds, newest notifications first in line ----
    void DrawToasts(const C::Layout& lo) {
        const double now = NowSec();
        if (m_toastAt >= 0.0 && now - m_toastAt > 4.0) m_toastAt = -1.0;
        if (m_toastAt < 0.0 && m_notes->NextToast(m_toast)) m_toastAt = now;
        if (m_toastAt >= 0.0) C::DrawToast(lo, m_toast.title, m_toast.body, (float)((now - m_toastAt) / 4.0), Style());
    }

    // ---- The hints while a page has the focus ----
    std::vector<C::Host::PageHint> PageHints() const {
        using H = C::Host::PageHint;
        std::vector<H> h;
        switch (m_model.CurrentSection()) {
            case C::Section::Friends:
                if (m_friends.Column() == 1) { h.push_back(H{{okay::Input::PadA}, {"Enter"}, "Select"}); h.push_back(H{{okay::Input::PadB}, {"Backspace"}, "Back"}); }
                else { h.push_back(H{{okay::Input::PadA}, {"Enter"}, m_friends.Focused() ? "Choose" : "Add a friend"}); h.push_back(H{{okay::Input::PadB}, {"Backspace"}, "Home"}); }
                break;
            case C::Section::Messages:
                if (m_messages.Column() == 1) { h.push_back(H{{okay::Input::PadA}, {"Enter"}, "Write"}); h.push_back(H{{okay::Input::PadB}, {"Backspace"}, "Back"}); }
                else { h.push_back(H{{okay::Input::PadA}, {"Enter"}, "Open"}); h.push_back(H{{okay::Input::PadB}, {"Backspace"}, "Home"}); }
                break;
            case C::Section::Store:
                h.push_back(H{{okay::Input::PadA}, {"Enter"}, m_store.Details() ? "Get" : "Select"});
                h.push_back(H{{okay::Input::PadB}, {"Backspace"}, "Back"});
                h.push_back(H{{okay::Input::PadX}, {}, m_store.CurrentView() == C::StorePage::Browse ? "Downloads" : "Browse"});
                break;
            default: break;
        }
        return h;
    }

    // ---- Sample data for the screenshot runs (OKAY_UI_DEMO_USER): nothing is sent anywhere ----
    void FillDemo() {
        const long now = (long)std::time(nullptr);
        auto fr = [&](const char* id, const char* name, const char* user, bool online, const char* playing, const char* status, bool incoming = false) {
            okay::Friend f; f.id = id; f.display = name; f.username = user; f.online = online; f.playing = playing; f.status = status;
            f.incoming = incoming; f.lastSeen = online ? now : now - 7200; f.rowId = (long)m_snap.friends.size() + 1;
            f.bio = "Making small games on weekends. Ask me about level design."; f.favoriteGame = "Orbit Hopper"; f.location = "Lisbon";
            m_snap.friends.push_back(f);
        };
        fr("u1", "Maya Chen", "maya", true, "Playing Orbit Hopper", "accepted");
        fr("u2", "Leo Park", "leo_p", true, "In OkaySpace", "accepted");
        fr("u3", "Sam Rivera", "samr", false, "", "accepted");
        fr("u4", "Ana Souza", "ana", true, "Away", "accepted");
        fr("u5", "Kai Brooks", "kaib", false, "", "pending", true);
        m_snap.signedIn = true; m_snap.myId = "me";
        auto conv = [&](const char* uid, const char* body, long ago, long id, bool mine) {
            okay::Messages::ConversationPreview c; c.uid = uid; c.lastBody = body; c.when = now - ago; c.lastId = id; c.lastMine = mine; m_snap.convs.push_back(c);
            if (!mine) { okay::chat::UnreadRow r; r.id = id; r.sender = uid; r.recipient = "me"; m_snap.unread.push_back(r); }
        };
        conv("u1", "Want to try my new level tonight?", 300, 41, false);
        conv("u2", "gg, that last race was close", 5400, 30, true);
        conv("u3", "See you at the jam!", 90000, 12, false);
        okay::Messages::GroupConvo g; g.id = 7; g.title = "Game Jam Team"; g.members = 5; g.lastSender = "Leo"; g.lastBody = "I'll do the music";
        g.when = now - 1200; g.lastId = 55; g.lastRead = 50; m_snap.groups.push_back(g);
        auto line = [&](const std::string& key, long id, bool mine, const char* sender, const char* body) {
            C::ChatLine l; l.id = id; l.mine = mine; l.sender = sender; l.body = body; l.when = now - 600 + id; m_demoThreads[key].push_back(l);
        };
        line("d:u1", 38, false, "Maya", "Hey! I finished the cave section of the new level.");
        line("d:u1", 39, true, "", "Nice, does the lava rise yet?");
        line("d:u1", 40, false, "Maya", "It does, and the checkpoints save now. It took all evening but it plays really well.");
        line("d:u1", 41, false, "Maya", "Want to try my new level tonight?");
        auto item = [&](long id, const char* t, const char* a, const char* d, long dls) {
            okay::WorkshopItem w; w.id = id; w.title = t; w.author = a; w.kind = "game"; w.description = d; w.downloads = dls;
            w.url = "https://example.com/" + std::to_string(id) + ".zip"; m_snap.store.push_back(w);
        };
        item(1, "Orbit Hopper", "maya", "Hop between tiny planets, collect stars and dodge comets. Twenty levels and a time trial mode.", 1840);
        item(2, "Crystal Caverns", "leo_p", "A cave crawler with rising lava and hidden rooms.", 960);
        item(3, "Neon Drift", "samr", "Top-down racing on glowing tracks.", 2210);
        item(4, "Tiny Farm", "ana", "Plant, water and sell. A calm game for a slow evening.", 430);
        item(5, "Sky Courier", "kaib", "Deliver parcels across floating islands before the storm.", 120);
        item(6, "Block Party", "maya", "Puzzle blocks with friends on one screen.", 77);
        okaydl::View d1; d1.title = "Crystal Caverns"; d1.dest = "crystal_caverns.zip"; d1.itemId = "2"; d1.received = 13000000; d1.total = 36700000;
        d1.status = okaydl::Status::Downloading; d1.bytesPerSec = 1.6e6; m_queue->AddForDemo(d1);
        okaydl::View d2; d2.title = "Neon Drift"; d2.dest = "neon_drift.zip"; d2.itemId = "3"; d2.received = 0; d2.total = 52000000; d2.status = okaydl::Status::Queued;
        m_queue->AddForDemo(d2);
        okaydl::View d3; d3.title = "Tiny Farm"; d3.dest = "tiny_farm.zip"; d3.itemId = "4"; d3.received = 4200000; d3.total = 9800000; d3.status = okaydl::Status::Paused;
        m_queue->AddForDemo(d3);
        okaydl::View d4; d4.title = "Sky Courier"; d4.dest = "sky_courier.zip"; d4.itemId = "5"; d4.received = 1200000; d4.total = 9800000; d4.status = okaydl::Status::Failed;
        m_queue->AddForDemo(d4);
        m_queueTold = {1, 2, 3, 4};
        const std::uint32_t ticks = (std::uint32_t)okay::platform::TicksMs();
        Note(okay::feed::FriendOnline, "u1", "Maya Chen is online", "Playing Orbit Hopper", (int)C::Section::Friends, ticks, now);
        FillSocial();
        m_firstFriends = false;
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
    struct Running { std::unique_ptr<okaycli::Child> child; std::string path, title; double lastCredit = 0.0; };
    std::vector<Running> m_games;
    C::Model m_model;
    int m_sort = 0, m_filter = 0;
    std::uint32_t m_lastScan = 0, m_lastPadScan = 0;
    bool m_quit = false;
    std::unique_ptr<okay::console::sys::SystemHost> m_sys;
    std::unique_ptr<okayinstall::win::Registry> m_reg;
    std::string m_exe;
    okay::console::sys::EscapeDetector m_escape;
    okay::console::sys::PowerMenu m_power;
    // Stage 2
    bool m_demo = false;
    C::FriendsPage m_friends;
    C::MessagesPage m_messages;
    C::StorePage m_store;
    C::PageResult m_click;
    okaykb::PadKeyboard m_kb;
    bool m_kbThisFrame = false;
    enum class KbFor { None, AddFriend, Message } m_kbFor = KbFor::None;
    std::string m_kbKey, m_confirmId;
    std::unique_ptr<C::SocialSync> m_social;
    C::SocialSnapshot m_snap;
    int m_saidCount = 0;
    std::unique_ptr<okaydl::Queue> m_queue;
    std::set<int> m_queueTold;
    bool m_queueSeeded = false;
    std::vector<okaynews::Release> m_news;
    std::map<long, Install> m_installs;
    std::unique_ptr<okay::console::sys::Notifications> m_notes;
    okay::feed::Item m_toast;
    double m_toastAt = -1.0;
    okaychat::SeenMarks m_seen;
    fs::file_time_type m_seenStamp;
    std::string m_seenUser;
    std::uint32_t m_seenNext = 0;
    std::set<std::string> m_blocked;
    std::map<std::string, bool> m_wasOnline;
    std::set<std::string> m_posted;
    bool m_firstFriends = true;
    std::map<std::string, std::vector<C::ChatLine>> m_demoThreads;
    // The program link (shared/ProgramLink.hpp)
    okay::platform::Window* m_win = nullptr;
    std::uint32_t m_linkNext = 0, m_slowNext = 0;
    long long m_sessionStamp = -3;   // session.txt's stamp as last seen (-3: not looked yet)
    // The loading screen and the game start screen (Loading.hpp)
    C::Loading m_loading;
    std::unique_ptr<BootScan> m_boot;
    okay::thr::Thread* m_bootThread = nullptr;
    bool m_bootScanned = false, m_bootSummary = false;
    std::shared_ptr<BootCheck> m_signinCheck;
    std::vector<std::string> m_coverQueue;
    std::size_t m_coverAt = 0, m_coverBytes = 0;
    int m_bootUpdates = 0;
    C::GameStartScreen m_gameScreen;
    C::Tile m_gameTile;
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
    // One OkayConsole (shared/ProgramLink.hpp): a second start asks the running one to come forward and ends.
    okaylink::Instance single;
    if (okaylink::DecideStart(!single.Hold(okaylink::Program::Console)) == okaylink::StartStep::HandOverAndQuit) {
        okaylink::Ask(okaylink::Program::Console, "show", "", (long long)std::time(nullptr));
        return 0;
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
    okay::platform::Window* window = nullptr;
    bool hookQuit = false;
    hooks.window = [&](okay::platform::Window& w) { window = &w; };   // brought forward when the launcher asks (PumpLink)
    hooks.start = [&](okay::platform::Backend& be, okay::platform::Painter& painter) {
        OkayUI::design::FollowUserFile();   // the person's design (appearance.json), shared with the launcher
        OkayUI::UseLauncherLook(true);      // the launcher's look and its UI font
        app.reset(new Console(painter));
        app->SetWindow(window);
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
        if (hooksRun.QuitNow()) { hookQuit = true; return true; }
#endif
        return app && app->WantsQuit();
    };
    hooks.title = [] { return std::string("OkayConsole"); };
    // The window was closed (Alt+F4, the close message) rather than Exit / a test run's frame count: the launcher comes back too.
    int drawn = 0;
    const auto frameHook = hooks.frame;
    hooks.frame = [&, frameHook](float w, float h) { ++drawn; frameHook(w, h); };
    hooks.stop = [&] {
        if (app && !hookQuit && !(frames > 0 && drawn >= frames)) app->WindowClosed();
        app.reset();   // the downloads are handed to the launcher (okaydl::Queue::Shutdown), the games keep running
    };
    return okayuihost::platform::RunProgram(desc, hooks);
}
