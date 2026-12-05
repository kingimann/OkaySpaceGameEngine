// OkayInput.exe (OkayInput stage 7, docs/engine/input_plan.md sections 8, 11 and 13.6): the controller app. A window on
// OkayUI (the same frame loop as the browser and Script Editor programs: shared/OkayUIFrameLoop.hpp RunProgram) with the
// controllers plugged in (maker, model, bus, battery), their live state, remapping profiles and the switch for keyboard and
// mouse virtual output; a tray icon (the launcher's tray code, shared/TrayWin32.cpp) with the same switches; and the
// watchdog that releases held keys if the app is killed.
//
//   OkayInput.exe [--tray] [--virtual-output] [--data DIR] [--frames N]
//   OkayInput.exe --watchdog <pid> <held file>     (started by the app itself; no window)
//
//   --tray            start hidden in the tray (what "Start with Windows" uses); ignored without a tray
//   --virtual-output  turn virtual output on at start (also OKAY_INPUT_VIRTUAL_OUTPUT=1); otherwise it starts OFF
//   --data DIR        the settings and profiles folder (default: the per-user OkaySpace/OkayInput folder)
//   --frames N        draw N frames and end (a start-and-quit check)
//
// Shipped in the Windows release's Tools folder; not started by anything, and "Start with Windows" is off until ticked.
// Our own program, written from the plan and our own headers.
#include "AppHost.hpp"
#include "AppModel.hpp"
#include "AppTray.hpp"
#include "AppUI.hpp"
#include "Watchdog.hpp"
#define OKAYUI_HOST_PLATFORM 1
#include "OkayUIFrameLoop.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUIDesign.hpp"
#ifdef _WIN32
#include "TrayWin32.hpp"
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace ia = okay::inputapp;
namespace pf = okay::platform;

namespace {

struct TrayMsg { unsigned msg; std::uint64_t wp; std::int64_t lp; };
std::vector<TrayMsg> g_trayMsgs;   // filled by the tray window's procedure (main thread), read by the frame
#ifdef _WIN32
void OnTrayMessage(unsigned msg, std::uint64_t wp, std::int64_t lp) { g_trayMsgs.push_back({msg, wp, lp}); }
#endif

void Usage() {
    std::printf("OkayInput: your controllers, their live state, remapping profiles and keyboard and mouse virtual output.\n\n"
                "  OkayInput [--tray] [--virtual-output] [--data DIR] [--frames N]\n\n"
                "Virtual output starts OFF; Ctrl+Alt+Pause turns it off at once and releases every key.\n");
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    {   // the watchdog: no window, nothing else
        unsigned long pid = 0;
        std::string held;
        if (ia::ParseWatchdogArgs(args, pid, held)) return ia::RunWatchdogProcess(pid, held);
        for (const std::string& a : args)
            if (a == ia::kWatchdogFlag) { std::fprintf(stderr, "usage: OkayInput --watchdog <pid> <held file>\n"); return 2; }
    }
    int frames = 0;
    bool startInTray = false;
    std::string dataDir;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--help" || a == "-h") { Usage(); return 0; }
        if (a == "--frames" && i + 1 < args.size()) { frames = std::max(1, std::atoi(args[++i].c_str())); continue; }
        if (a == "--data" && i + 1 < args.size()) { dataDir = args[++i]; continue; }
        if (a == ia::kTrayFlag) { startInTray = true; continue; }
    }
    std::string why;
    const bool outputAtStart = okay::vout::OutputRequested(args, std::getenv(okay::vout::kEnvVar), &why);

    auto say = [](const std::string& l) { std::fprintf(stderr, "%s\n", l.c_str()); };
    std::unique_ptr<ia::OutputHost> output = ia::MakeOutputHost(say);
    std::unique_ptr<ia::AutostartStore> autostart = ia::MakeAutostartStore();
    std::unique_ptr<ia::AppModel> model;
    std::unique_ptr<ia::UiState, void (*)(ia::UiState*)> ui(ia::MakeUiState(), ia::FreeUiState);
    std::unique_ptr<okaytray::TrayShell> shell;
    std::unique_ptr<ia::tray::Controller> tray;
    pf::Backend* backend = nullptr;
    pf::Window* window = nullptr;
    bool quit = false;
    std::uint64_t lastMs = 0, lastTrayCheck = 0;
    std::string shownTip;

    auto menuState = [&]() {
        ia::tray::MenuState st;
        for (const ia::ProfileEntry& p : model->Profiles()) st.profiles.push_back(p.name);
        st.profile = model->ProfileIndex();
        st.outputOn = model->VirtualOutputOn();
        st.outputAllowed = model->ProfileIndex() >= 0;
        st.autostart = model->Autostart();
        st.autostartSupported = model->AutostartSupported();
        return st;
    };
    auto apply = [&](const ia::tray::Effect& e) {
        if (e.selectProfile >= 0) { std::string err; if (!model->SelectProfile(e.selectProfile, &err)) say("[okayinput] " + err); }
        if (e.toggleOutput) model->SetVirtualOutput(!model->VirtualOutputOn(), model->VirtualOutputOn() ? "turned off in the tray menu" : "turned on in the tray menu");
        if (e.toggleAutostart) { std::string err; if (!model->SetAutostart(!model->Autostart(), &err)) say("[okayinput] " + err); }
        if (e.quit) quit = true;
    };

#ifndef _WIN32
    (void)menuState;   // only the tray (Windows) opens the menu
    (void)apply;
#endif
    okayuihost::platform::ProgramDesc desc;
    desc.tag = "okayinput";
    desc.window.title = "OkayInput";
    desc.window.width = 900;
    desc.window.height = 720;
    desc.window.resizable = true;
    desc.window.highDpi = true;
    desc.maxFrames = frames;
    okayuihost::platform::ProgramHooks hooks;
    hooks.window = [&](pf::Window& w) { window = &w; };
    hooks.start = [&](pf::Backend& be, pf::Painter&) {
        backend = &be;
        ia::AppModel::Config cfg;
        cfg.dataDir = dataDir.empty() ? be.PrefPath("OkaySpace", "OkayInput") : dataDir;
        cfg.output = output.get();
        cfg.autostart = autostart.get();
        cfg.exePath = ia::SelfExePath();
        cfg.pid = ia::SelfPid();
        model.reset(new ia::AppModel(cfg));
        model->SetLog(say);
        model->Start();
        if (outputAtStart) model->SetVirtualOutput(true, why);
        OkayUI::design::FollowUserFile();   // the person's design (appearance.json), shared with the launcher and the editor
        OkayUI::UseLauncherLook(true);
#ifdef _WIN32
        okaytray::ShellOptions opts;
        opts.className = L"OkayInputTray";
        opts.windowTitle = L"OkayInput tray";
        opts.fallbackMenuId = ia::tray::kIdOpen;
        opts.forwardPowerAndSession = true;   // sleep, lock and sign-out release everything
        if (window) shell = okaytray::MakeWin32Shell(window->Win32Handle(), OnTrayMessage, opts);
        if (shell) okaytray::InstallCrashCleanup();
#endif
        tray.reset(new ia::tray::Controller(shell.get(), shell != nullptr));
        shownTip = ia::tray::TipText(model->VirtualOutputOn(), model->ProfileName());
        const bool icon = tray->Show(shownTip);
        if (startInTray && !tray->HideToTray()) say("[okayinput] --tray: no tray icon here, so the window stays open");
        std::fprintf(stderr, "[okayinput] window ready: data %s, %zu profile(s), profile %s, virtual output %s, tray %s\n",
                     cfg.dataDir.c_str(), model->Profiles().size(), model->ProfileName().empty() ? "(none)" : model->ProfileName().c_str(),
                     model->VirtualOutputOn() ? "ON" : "off", icon ? "icon shown" : "not available");
        lastMs = be.TicksMs();
        return true;
    };
    hooks.event = [&](const pf::Event& e) {
        if (!model) return false;
        if (e.type == pf::EventType::GamepadAdded) { model->OnGamepadAdded(e.deviceId); return true; }
        if (e.type == pf::EventType::GamepadRemoved) { model->OnGamepadRemoved(e.deviceId); return true; }
        if (e.type == pf::EventType::WindowClose && tray && tray->OnClose() == ia::tray::CloseAction::HideToTray) return true;
        return false;
    };
    hooks.frame = [&](float w, float h) {
        if (!model) return;
        // The tray window's messages: clicks on the icon, Explorer restarting, sleep, lock and sign-out.
        std::vector<TrayMsg> msgs;
        msgs.swap(g_trayMsgs);
        for (const TrayMsg& m : msgs) {
#ifdef _WIN32
            if (m.msg == okaytray::CallbackMessage()) { apply(tray->OnIconMessage(okaytray::IconVersion(), m.wp, m.lp, menuState())); continue; }
            if (m.msg == okaytray::TaskbarCreatedMessage()) { tray->OnTaskbarCreated(); continue; }
#endif
            model->OnSystemEvent(ia::ClassifySystemMessage(m.msg, m.wp));
        }
        const std::uint64_t now = backend ? backend->TicksMs() : 0;
        const float dt = now > lastMs ? (float)(now - lastMs) / 1000.0f : 0.0f;
        lastMs = now;
        model->Frame(dt > 0.25f ? 0.25f : dt);
        if (now - lastTrayCheck >= 1000) { lastTrayCheck = now; tray->Watchdog(); }
        const std::string tip = ia::tray::TipText(model->VirtualOutputOn(), model->ProfileName());
        if (tip != shownTip) { shownTip = tip; tray->Show(tip); }
        if (tray->Hidden()) { if (backend) backend->DelayMs(8); return; }   // hidden: keep reading the pads, draw nothing
        ia::DrawApp(*model, *ui, w, h);
    };
    hooks.wantsQuit = [&] { return quit; };
    hooks.title = [&] {
        if (!model) return std::string("OkayInput");
        return std::string(model->VirtualOutputOn() ? "OkayInput - virtual output ON" : "OkayInput");
    };
    hooks.stop = [&] {
        if (tray) tray->Shutdown();
        model.reset();   // virtual output off, everything released, the held file deleted (the watchdog ends quietly)
        tray.reset();
        shell.reset();
    };
    return okayuihost::platform::RunProgram(desc, hooks);
}
