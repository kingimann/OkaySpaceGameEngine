// The OkaySpace app's main() on iOS (okay-ios-app, product "OkaySpace", bundle id com.okayspace.app): the shell (IosAppDelegate.mm,
// IosHost.mm) runs the Rust app (rust/src/launcher_app: Home, Games, Projects, Editor, Profile), linked in as a static library
// (platform/ios/CMakeLists.txt OKAY_IOS_RUST_LIB, built by tools/build_ios.sh app). Objective-C++ with ARC.
//
// Unlike the player (IosMain.mm), the app does not own a loop: the display link drives it. IosGame::Start starts it
// (okay_rust_app_start: its OkayUI window comes from okay::platform::Default(), which is the shell's backend, IosHost.mm
// CreateOwnBackend), and each display-link tick (IosHost.mm AppFrame) runs one frame (okay_rust_app_frame): OkayUI drains the
// backend's events (UIKit pushed them from its callbacks between two ticks, so no run loop pump is needed), draws, and its
// software painter hands the frame to the window's PresentPixels -> the Metal back buffer, which AppFrame then presents.
// The window is measured in points (IosBackend::SetWindowInPoints), so the app has the sizes it has in a phone-sized browser
// window, and its drawable is in pixels: OkayUI lays out in points and draws at the screen's own pixels (Host::SetWindow in the
// Engine C interface's okay_ui_open), so text and edges are as sharp as a native app's. Frames are drawn and presented only when
// something changed (no touch, no animation, nothing new: the last frame stays on the screen; PresentsOnlyChangedFrames).
//
// The app's data folder (the launcher's library, projects, settings and the account's sign-in) is inside the sandbox: the
// backend's PrefPath (Application Support, IosBundle.hpp PrefPath on the Paths::Env the shell set), in a folder "App".
//
// Written from the Engine C interface's Rust entry points (rust/src/launcher_app/mod.rs: okay_rust_app_start / _frame / _stop),
// IosApp.hpp and Apple's Foundation documentation (NSLog). No other project's code.
#import <Foundation/Foundation.h>

#include "IosAppleGlue.h"

#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

// rust/src/launcher_app/mod.rs (the Rust static library).
extern "C" {
void* okay_rust_app_start(int argc, const char* const* argv, int* code);
int okay_rust_app_frame(void* handle);
int okay_rust_app_stop(void* handle);
}

namespace {

class RustApp final : public okay::ios::IosGame {
public:
    bool WindowInPoints() const override { return true; }
    bool PresentsOnlyChangedFrames() const override { return true; }

    bool Start(okay::ios::IosBackend& backend, okay::platform::Window&, okay::rhi::Device&) override {
        const std::string pref = backend.PrefPath(std::string(), std::string());   // ".../Library/Application Support/<app>/"
        if (pref.empty()) {
            backend.ShowErrorBox("OkaySpace", "The app's folder could not be made.", nullptr);
            return false;
        }
        const std::string data = pref + "App";
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(data) / "Projects", ec);
        std::filesystem::create_directories(std::filesystem::u8path(data) / "account", ec);
        std::vector<std::string> args = {"OkaySpace", "--data", data, "--config", data + "/account"};
        std::vector<const char*> argv;
        for (const std::string& a : args) argv.push_back(a.c_str());
        argv.push_back(nullptr);
        int code = 0;
        NSLog(@"OkaySpace: starting the app (data in %s)", data.c_str());
        handle_ = okay_rust_app_start((int)args.size(), argv.data(), &code);
        if (!handle_) {
            NSLog(@"OkaySpace: the app did not start (code %d)", code);
            backend.ShowErrorBox("OkaySpace", "The app could not start (code " + std::to_string(code) + ").", nullptr);
            return false;
        }
        return true;
    }

    void Frame(double) override {
        if (!handle_ || ended_) return;
        if (!okay_rust_app_frame(handle_)) {
            ended_ = true;   // iOS apps do not quit themselves: the last frame stays on the screen
            NSLog(@"OkaySpace: the app ended its frames");
        }
    }

    void Stop() override {
        if (!handle_) return;
        const int code = okay_rust_app_stop(handle_);
        handle_ = nullptr;
        NSLog(@"OkaySpace: the app stopped (code %d)", code);
    }

private:
    void* handle_ = nullptr;
    bool ended_ = false;
};

} // namespace

int main(int argc, char** argv) {
    okay::ios::SetGame(std::unique_ptr<okay::ios::IosGame>(new RustApp()));
    return okay::ios::RunApp(argc, argv);
}
