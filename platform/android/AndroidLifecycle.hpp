#pragma once
// The Android activity lifecycle as a pure state machine (no NDK headers; tested on Linux). Our own NativeActivity glue
// (AndroidGlue.cpp) turns each ANativeActivityCallbacks call into an AppCommand and posts it to the game thread; the game
// thread feeds it to Lifecycle::Apply, which says what to do (make or drop the EGL surface, pause the audio, save) and which
// mobile lifecycle events the game should see.
//
// Written by us from Google's documentation of the activity lifecycle (Activity onStart / onResume / onPause / onStop /
// onDestroy, onWindowFocusChanged, onLowMemory, onConfigurationChanged, onSaveInstanceState) and of the NDK's
// <android/native_activity.h> (ANativeActivityCallbacks: onNativeWindowCreated / Destroyed / Resized / RedrawNeeded,
// onInputQueueCreated / Destroyed, onContentRectChanged). Not taken from android_native_app_glue.
#include <cstdint>
#include <vector>

namespace okay::android {

/// One call from the activity, in the order Android made it.
enum class AppCommand : uint8_t {
    Start, Resume, Pause, Stop, Destroy,
    WindowCreated, WindowDestroyed, WindowResized, WindowRedraw,
    FocusGained, FocusLost,
    InputQueueCreated, InputQueueDestroyed,
    ContentRectChanged, ConfigChanged, LowMemory, SaveState,
};

/// The mobile lifecycle events the game sees. The names match the platform events the shared mobile work adds to
/// okay::platform::EventType (AppWillSuspend, AppSuspended, AppResumed, LowMemory, SafeAreaChanged, OrientationChanged).
/// TODO(mobile-core): once those land in Platform.hpp, AndroidBackend.cpp pushes them as platform events; until then the
/// backend turns them into what the seam has today (WindowFocusLost / Gained, WindowResized, Quit) and calls the runtime's hooks.
enum class MobileEvent : uint8_t { AppWillSuspend, AppSuspended, AppResumed, LowMemory, SafeAreaChanged, OrientationChanged, Quit };

enum class Phase : uint8_t { Created, Started, Resumed, Paused, Stopped, Destroyed };

/// What the game thread must do after one command.
struct LifecycleActions {
    bool createSurface = false;    // a native window is there and we may draw: make the EGL window surface
    bool destroySurface = false;   // drop the EGL surface NOW (before the glue lets the window go)
    bool pauseAudio = false, resumeAudio = false;
    bool saveNow = false;          // write settings and pending saves (onPause / onSaveInstanceState / onLowMemory)
    bool resized = false;          // the window or content rect changed size: re-read it
    bool quit = false;             // leave the game loop
    std::vector<MobileEvent> events;
};

class Lifecycle {
public:
    Phase State() const { return phase_; }
    bool HasWindow() const { return window_; }
    bool Focused() const { return focused_; }
    /// Draw this frame: a window, and the activity resumed (Android may keep a window while paused, e.g. behind a dialog,
    /// but a paused app must not keep the GPU busy).
    bool ShouldRender() const { return window_ && phase_ == Phase::Resumed; }
    /// Run game logic: only while resumed. A paused game stays where it was (the scene is not stepped).
    bool ShouldRunLogic() const { return phase_ == Phase::Resumed; }
    bool Quitting() const { return phase_ == Phase::Destroyed; }

    LifecycleActions Apply(AppCommand c) {
        LifecycleActions a;
        switch (c) {
        case AppCommand::Start:
            if (phase_ == Phase::Created || phase_ == Phase::Stopped) phase_ = Phase::Started;
            break;
        case AppCommand::Resume:
            if (phase_ == Phase::Destroyed) break;
            if (phase_ != Phase::Resumed) {
                const bool wasSuspended = suspendedSent_;
                phase_ = Phase::Resumed;
                a.resumeAudio = true;
                if (wasSuspended || pausedOnce_) a.events.push_back(MobileEvent::AppResumed);
                suspendedSent_ = false;
                if (window_ && !surface_) { a.createSurface = true; surface_ = true; }
            }
            break;
        case AppCommand::Pause:
            if (phase_ != Phase::Resumed) break;
            phase_ = Phase::Paused; pausedOnce_ = true;
            a.pauseAudio = true; a.saveNow = true;
            a.events.push_back(MobileEvent::AppWillSuspend);
            break;
        case AppCommand::Stop:
            if (phase_ == Phase::Destroyed) break;
            phase_ = Phase::Stopped;
            if (!suspendedSent_) { a.events.push_back(MobileEvent::AppSuspended); suspendedSent_ = true; }
            break;
        case AppCommand::Destroy:
            if (phase_ == Phase::Destroyed) break;
            phase_ = Phase::Destroyed;
            if (surface_) { a.destroySurface = true; surface_ = false; }
            a.quit = true; a.pauseAudio = true;
            a.events.push_back(MobileEvent::Quit);
            break;
        case AppCommand::WindowCreated:
            window_ = true;
            if (phase_ == Phase::Resumed && !surface_) { a.createSurface = true; surface_ = true; }
            a.resized = true;
            break;
        case AppCommand::WindowDestroyed:
            window_ = false;
            if (surface_) { a.destroySurface = true; surface_ = false; }
            break;
        case AppCommand::WindowResized: case AppCommand::ContentRectChanged:
            a.resized = true;
            a.events.push_back(MobileEvent::SafeAreaChanged);
            break;
        case AppCommand::ConfigChanged:
            a.resized = true;
            a.events.push_back(MobileEvent::OrientationChanged);
            a.events.push_back(MobileEvent::SafeAreaChanged);
            break;
        case AppCommand::WindowRedraw: break;
        case AppCommand::FocusGained: focused_ = true; break;
        case AppCommand::FocusLost: focused_ = false; break;
        case AppCommand::LowMemory:
            a.saveNow = true;
            a.events.push_back(MobileEvent::LowMemory);
            break;
        case AppCommand::SaveState: a.saveNow = true; break;
        case AppCommand::InputQueueCreated: case AppCommand::InputQueueDestroyed: break;
        }
        return a;
    }

    /// Commands whose callback must wait until the game thread has handled them: the glue blocks the UI thread on these,
    /// because Android takes the window (or the input queue) away as soon as the callback returns.
    static bool MustWait(AppCommand c) {
        return c == AppCommand::WindowCreated || c == AppCommand::WindowDestroyed || c == AppCommand::InputQueueCreated ||
               c == AppCommand::InputQueueDestroyed || c == AppCommand::Pause || c == AppCommand::SaveState || c == AppCommand::Destroy;
    }

private:
    Phase phase_ = Phase::Created;
    bool window_ = false, surface_ = false, focused_ = false;
    bool suspendedSent_ = false, pausedOnce_ = false;
};

} // namespace okay::android
