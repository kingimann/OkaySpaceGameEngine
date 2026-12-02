#pragma once
// The iOS app shell's C++ face: what a game gives the shell and what the shell's Objective-C++ files share. No Apple
// header here (plain C++, syntax-checked on Linux by tests/check_ios_sources.py); the definitions are in the .mm files
// next to it, WRITTEN, NOT COMPILED (no Mac here).
//
//   main()  ->  okay::ios::SetGame(...)  ->  okay::ios::RunApp(argc, argv)  (UIApplicationMain with OkayAppDelegate)
//   UIKit makes the scene (OkaySceneDelegate) -> the window and OkayViewController (a CAMetalLayer view)
//   -> the backend (IosBackend over AppleHost) and the Metal RHI device -> IosGame::Start, then IosGame::Frame from the
//   CADisplayLink while the lifecycle says frames run.
#include "IosBackend.hpp"
#include "IosDisplay.hpp"
#include "okay/Render/RHI/RHI.hpp"

#include <memory>

namespace okay::ios {

/// What a game runs on iOS (the player's loop, a test scene...).
class IosGame {
public:
    virtual ~IosGame() = default;
    /// The window and the Metal device are ready. False stops the app with an error box.
    virtual bool Start(IosBackend& backend, platform::Window& window, rhi::Device& device) = 0;
    /// One frame: `dt` seconds since the last one (CADisplayLink targetTimestamp - timestamp of the last call).
    virtual void Frame(double dt) = 0;
    /// The app is going away (applicationWillTerminate) or the scene was dropped.
    virtual void Stop() {}
    /// True for a game whose window is measured in points (IosBackend::SetWindowInPoints; the OkaySpace app, app/IosAppMain.mm).
    /// Asked once, before the backend sees the first layout.
    virtual bool WindowInPoints() const { return false; }
    /// True for a game whose frames reach the screen only through the window's PresentPixels and that sends a frame only when its
    /// picture changed (the OkaySpace app: its OkayUI host redraws only on a change, Host::SetRedrawOnChange). A display-link tick
    /// in which it sent none presents nothing: the screen keeps the last frame and the GPU does no work for it.
    virtual bool PresentsOnlyChangedFrames() const { return false; }
};

/// Give the shell the game; call before RunApp.
void SetGame(std::unique_ptr<IosGame> game);
/// UIApplicationMain with OkayAppDelegate. Does not return.
int RunApp(int argc, char** argv);

/// The shell's backend once the first scene connected (null before). Also what platform::Default() returns
/// (IosHost.mm defines the platform layer's CreateOwnBackend).
IosBackend* AppBackend();

// ---- shared between the .mm files (defined in IosHost.mm) ------------------------------------------------------------
/// The first scene made its view: build the backend, the Metal device and start the game. `layer` is the view's
/// CAMetalLayer, `viewController` the OkayViewController (both bridged as void*).
bool AppStart(void* layer, void* viewController);
/// One display-link tick.
void AppFrame(double dt);
/// A lifecycle callback (also posts the device events: on_application_pause, on_low_memory).
void AppLifecycle(UiEvent e);

} // namespace okay::ios
