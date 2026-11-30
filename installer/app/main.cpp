// OkayInstaller (docs/engine/okayinstaller_plan.md stage 3; docs/engine/okayinstaller_app.md): installs, changes, repairs and
// removes OkaySpace, for one person or for everyone, with a window drawn by OkayUI on our own platform layer (okay::platform,
// the same frame loop as the browser and Script Editor programs: shared/OkayUIFrameLoop.hpp RunProgram) or, with --quiet,
// with no window and an exit code. See installer/app/include/okayinstall/app/Args.hpp for the command line.
//
//   OkayInstaller.exe                       the window (Welcome, Options, Licence, Maintenance, Progress, ...)
//   OkayInstaller.exe --install --quiet --accept-licence [--dir D] [--scope user|machine] [--components a,b] [--log F]
//   OkayInstaller.exe --frames N            the window for N frames, then exit (a start-and-quit check)
//
// OKAY_INSTALLER_NO_WINDOW (tools/build_cli_mingw.sh only): the same program without the window, for running the command line
// under Wine without building the engine and OkayUI for Windows. The shipped program always has the window.
#include "okayinstall/app/Program.hpp"
#ifndef OKAY_INSTALLER_NO_WINDOW
#define OKAYUI_HOST_PLATFORM 1
#include "OkayUIFrameLoop.hpp"
#include "ui/InstallerUI.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUIDesign.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <string>
#include <vector>

#ifndef OKAY_INSTALLER_NO_WINDOW
namespace okayinstall::app {

int RunInstallerWindow(ProgramState& state, int maxFrames) {
    std::unique_ptr<InstallerWindow> app;
    okayuihost::platform::ProgramDesc desc;
    desc.tag = "okayinstaller";
    desc.window.title = state.source.brand.has ? state.source.brand.branding.productName + " Setup" : std::string("OkayInstaller");
    desc.window.width = 820;
    desc.window.height = 600;
    desc.window.resizable = true;
    desc.window.highDpi = true;
    desc.maxFrames = maxFrames;
    int exitCode = kExitOk;
    okayuihost::platform::ProgramHooks hooks;
    hooks.start = [&](okay::platform::Backend&, okay::platform::Painter& painter) {
        OkayUI::design::FollowUserFile();   // the person's design (appearance.json), shared with the launcher and the editor
        OkayUI::UseLauncherLook(true);      // the launcher's and the editor's look (the proportional UI font)
        app.reset(new InstallerWindow(state));
        // A game's logo and background (stage 4) become textures of this window's painter.
        okay::platform::Painter* p = &painter;
        app->SetTextureMaker([p](int w, int h, const std::uint8_t* rgba) -> OkayUI::Tex {
            okay::platform::TextureDesc d;
            d.width = w;
            d.height = h;
            d.scale = okay::platform::ScaleMode::Linear;
            return p->CreateTexture(d, rgba);
        });
        if (state.source.brand.has) std::fprintf(stderr, "[okayinstaller] branding: %s\n", state.source.brand.branding.productName.c_str());
        std::fprintf(stderr, "[okayinstaller] page %s, source %s%s%s\n", PageName(app->model().page()), SourceKindName(state.source.kind),
                     state.source.Has() ? " " : "", state.source.where.c_str());
        return true;
    };
    hooks.frame = [&](float w, float h) { if (app) app->Frame(0, 0, w, h); };
    hooks.wantsQuit = [&] { return app && app->WantsQuit(); };
    hooks.title = [&] { return app ? app->WindowTitle() : std::string("OkayInstaller"); };
    hooks.stop = [&] {
        if (app) exitCode = app->ExitCode();
        app.reset();   // cancels a running job and waits: everything is put back
    };
    const int code = okayuihost::platform::RunProgram(desc, hooks);
    return code != 0 ? code : exitCode;
}

}  // namespace okayinstall::app
#endif

static int Main(int argc, char** argv) {
    using namespace okayinstall::app;
    std::vector<std::string> args;
    int frames = 0;
    const std::vector<std::string> all = ProgramArguments(argc, argv);
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i] == "--frames" && i + 1 < all.size()) { frames = std::max(1, std::atoi(all[++i].c_str())); continue; }
        args.push_back(all[i]);
    }
    ProgramState state;
    std::string err;
    if (!PrepareProgram(args, SelfExecutable(argc > 0 ? argv[0] : nullptr), state, err)) {
        std::fprintf(stderr, "OkayInstaller: %s (see --help)\n", err.c_str());
        return state.platform ? kExitUsage : kExitInternal;
    }
    const Options& o = state.options;
    if (o.quiet || o.help || o.version || o.action == Action::List || o.action == Action::Sdks) return RunUnattended(state);
#ifdef OKAY_INSTALLER_NO_WINDOW
    (void)frames;
    std::fprintf(stderr, "OkayInstaller: this build has no window; use --quiet (see --help)\n");
    return kExitUsage;
#else
    return RunInstallerWindow(state, frames);
#endif
}

int main(int argc, char** argv) {
    try {
        return Main(argc, argv);
    } catch (const std::exception& e) {   // never die without saying why (exit 1: an unexpected error)
        std::fprintf(stderr, "OkayInstaller: unexpected error: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "OkayInstaller: unexpected error\n");
    }
    return okayinstall::app::kExitInternal;
}
