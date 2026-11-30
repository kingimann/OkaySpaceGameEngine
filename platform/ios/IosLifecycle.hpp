#pragma once
// UIKit's lifecycle callbacks into the engine's shared app lifecycle (okay/Platform/Lifecycle.hpp: one state machine for
// Android, iOS and the Xbox app). Pure C++ (no Apple headers), compiled and tested on Linux.
//
// app/IosAppDelegate.mm calls Feed() with one UiEvent per callback. The mapping is the shared one for iOS:
//   sceneWillResignActive      -> Lifecycle::WillSuspend   (AppWillSuspend; focus lost)
//   sceneDidEnterBackground    -> Lifecycle::Suspending     (AppSuspended: save now, stop drawing)
//   sceneWillEnterForeground   -> AppWillResume              (the shared machine has no step for it: the game stays paused)
//   sceneDidBecomeActive       -> Lifecycle::Resuming       (AppResumed; focus gained)
//   didReceiveMemoryWarning    -> Lifecycle::LowMemory      (AppLowMemory)
//   applicationWillTerminate   -> AppTerminating, then Lifecycle::WindowClosed (Quit)
//   sceneDidDisconnect         -> like entering the background (the system may connect a new scene later)
// The game loop turns these events into pause, save and on_application_pause with platform::AppRunState and
// mobile::OnPlatformEvent, as on every platform. Frames: ShouldRender() (Active or Inactive), never in the background (an app
// in the background must not encode GPU work: Apple's "Preparing your Metal app to run in the background"). iOS promises no
// suspend deadline and has no deferral to complete, so SaveDone() follows the AppSuspended event at once.
//
// Written from Apple's UIKit documentation ("Managing your app's life cycle", UISceneDelegate, UIApplicationDelegate).
#include "okay/Platform/Lifecycle.hpp"
#include "okay/Platform/Platform.hpp"

#include <cstdint>
#include <vector>

namespace okay::ios {

/// One UIKit lifecycle callback.
enum class UiEvent : std::uint8_t {
    SceneWillConnect,        // scene:willConnectToSession:options: (the window is made here)
    SceneWillEnterForeground,
    SceneDidBecomeActive,
    SceneWillResignActive,   // a call, Control Centre, the app switcher: still visible, not getting input
    SceneDidEnterBackground,
    SceneDidDisconnect,
    MemoryWarning,           // applicationDidReceiveMemoryWarning:
    WillTerminate,           // applicationWillTerminate:
};

class IosLifecycle {
public:
    platform::Lifecycle& Shared() { return life_; }
    const platform::Lifecycle& Shared() const { return life_; }
    bool Started() const { return started_; }
    bool ShouldRender() const { return started_ && life_.ShouldRender(); }
    bool Focused() const { return focused_; }
    bool InBackground() const { return life_.Phase() == platform::AppPhase::Suspended; }

    /// One callback; the engine events it makes, in order (focus, the shared machine's events, then terminate and quit).
    std::vector<platform::EventType> Feed(UiEvent e, std::uint64_t nowMs) {
        std::vector<platform::EventType> out;
        switch (e) {
            case UiEvent::SceneWillConnect:
                if (!started_) { started_ = true; life_.Launched(); }
                break;
            case UiEvent::SceneWillEnterForeground:
                if (InBackground()) out.push_back(platform::EventType::AppWillResume);
                break;
            case UiEvent::SceneDidBecomeActive:
                life_.Resuming();
                Focus(true, out);
                break;
            case UiEvent::SceneWillResignActive:
                Focus(false, out);
                life_.WillSuspend();
                break;
            case UiEvent::SceneDidEnterBackground:
            case UiEvent::SceneDidDisconnect:
                Focus(false, out);
                life_.Suspending(nowMs);
                break;
            case UiEvent::MemoryWarning:
                life_.LowMemory();
                break;
            case UiEvent::WillTerminate:
                break;   // after the shared events below
        }
        const platform::LifecyclePending p = life_.Take();
        platform::LifecycleEvents(p, out);
        if (p.saveState) life_.SaveDone();
        if (e == UiEvent::WillTerminate && started_ && !terminated_) {
            terminated_ = true;
            Focus(false, out);
            out.push_back(platform::EventType::AppTerminating);
            life_.WindowClosed();
            life_.Take();
            out.push_back(platform::EventType::Quit);
        }
        return out;
    }

private:
    void Focus(bool on, std::vector<platform::EventType>& out) {
        if (!started_ || focused_ == on || terminated_) return;
        focused_ = on;
        out.push_back(on ? platform::EventType::WindowFocusGained : platform::EventType::WindowFocusLost);
    }
    platform::Lifecycle life_;
    bool started_ = false, terminated_ = false, focused_ = false;
};

} // namespace okay::ios
