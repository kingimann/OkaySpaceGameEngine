#pragma once
// The iOS app lifecycle as the engine sees it. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// UIKit tells a scene-based app what happens through UIWindowSceneDelegate / UISceneDelegate (sceneWillEnterForeground,
// sceneDidBecomeActive, sceneWillResignActive, sceneDidEnterBackground, sceneDidDisconnect) and the app delegate
// (applicationDidReceiveMemoryWarning, applicationWillTerminate). app/IosAppDelegate.mm calls Feed() with one UiEvent per
// callback; Feed() returns what the engine must do, in order:
//   * focus lost / gained (platform WindowFocusLost / WindowFocusGained),
//   * pause / resume: okay::device::Status::appPaused and the script event on_application_pause(true/false)
//     (okay/Core/DeviceStatus.hpp, delivered by okay/Scene/SceneDeviceEvents.hpp; PR #1465),
//   * stop / start the frame loop (an app in the background must not encode GPU work: Apple's "Preparing your Metal app
//     to run in the background"),
//   * save now (the app may be killed in the background without another call),
//   * low memory (on_low_memory), quit.
// The state machine drops repeats (UIKit can call resign-active twice: a call banner, then the home gesture) and fills
// missing steps (going straight from active to background still pauses first).
//
// Written from Apple's UIKit documentation ("Managing your app's life cycle", UISceneDelegate, UIApplicationDelegate,
// UIApplication.State). No other project's code.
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
    SceneDidDisconnect,      // the system dropped the scene (it may come back with a new one)
    MemoryWarning,           // applicationDidReceiveMemoryWarning:
    WillTerminate,           // applicationWillTerminate:
};

/// What the engine does for it.
enum class LifeAction : std::uint8_t {
    FocusGained, FocusLost,   // platform window focus events
    Paused, Resumed,          // device::Status::appPaused + on_application_pause(true / false)
    StopFrames, StartFrames,  // CADisplayLink paused / running; no Metal work while stopped
    SaveNow,                  // write the game's state: the app may be killed without another call
    LowMemory,                // on_low_memory(); drop caches
    Quit,                     // platform Quit event
};

/// UIApplication.State and the scene's activation state, as the engine tracks them.
enum class LifeState : std::uint8_t { NotRunning, Inactive, Active, Background };

class Lifecycle {
public:
    LifeState State() const { return state_; }
    bool Paused() const { return paused_; }
    bool FramesRunning() const { return frames_; }

    std::vector<LifeAction> Feed(UiEvent e) {
        std::vector<LifeAction> out;
        switch (e) {
            case UiEvent::SceneWillConnect:
            case UiEvent::SceneWillEnterForeground:
                if (state_ == LifeState::NotRunning || state_ == LifeState::Background) {
                    state_ = LifeState::Inactive;
                    Frames(true, out);   // visible again: draw (still paused until it is active)
                }
                break;
            case UiEvent::SceneDidBecomeActive:
                if (state_ == LifeState::NotRunning || state_ == LifeState::Background) Frames(true, out);
                if (state_ != LifeState::Active) {
                    state_ = LifeState::Active;
                    out.push_back(LifeAction::FocusGained);
                    Pause(false, out);
                }
                break;
            case UiEvent::SceneWillResignActive:
                if (state_ == LifeState::Active) {
                    state_ = LifeState::Inactive;
                    out.push_back(LifeAction::FocusLost);
                    Pause(true, out);
                }
                break;
            case UiEvent::SceneDidEnterBackground:
                if (state_ == LifeState::Active) { out.push_back(LifeAction::FocusLost); Pause(true, out); }
                if (state_ != LifeState::Background && state_ != LifeState::NotRunning) {
                    state_ = LifeState::Background;
                    Frames(false, out);
                    out.push_back(LifeAction::SaveNow);
                }
                break;
            case UiEvent::SceneDidDisconnect:
                if (state_ == LifeState::Active) { out.push_back(LifeAction::FocusLost); Pause(true, out); }
                if (state_ != LifeState::Background && state_ != LifeState::NotRunning) {
                    Frames(false, out);
                    out.push_back(LifeAction::SaveNow);
                }
                state_ = LifeState::Background;   // a new scene may connect later (SceneWillConnect)
                break;
            case UiEvent::MemoryWarning:
                out.push_back(LifeAction::LowMemory);
                break;
            case UiEvent::WillTerminate:
                if (state_ == LifeState::NotRunning) break;
                if (state_ == LifeState::Active) { out.push_back(LifeAction::FocusLost); Pause(true, out); }
                if (frames_) Frames(false, out);
                if (state_ != LifeState::Background) out.push_back(LifeAction::SaveNow);   // background already saved
                out.push_back(LifeAction::Quit);
                state_ = LifeState::NotRunning;
                break;
        }
        return out;
    }

private:
    void Pause(bool p, std::vector<LifeAction>& out) {
        if (paused_ == p) return;
        paused_ = p;
        out.push_back(p ? LifeAction::Paused : LifeAction::Resumed);
    }
    void Frames(bool on, std::vector<LifeAction>& out) {
        if (frames_ == on) return;
        frames_ = on;
        out.push_back(on ? LifeAction::StartFrames : LifeAction::StopFrames);
    }
    LifeState state_ = LifeState::NotRunning;
    bool paused_ = true;    // nothing runs until the scene is active
    bool frames_ = false;
};

} // namespace okay::ios
