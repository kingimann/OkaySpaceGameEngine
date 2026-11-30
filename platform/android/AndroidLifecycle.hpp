#pragma once
// The Android activity lifecycle on top of the engine's one lifecycle state machine (okay/Platform/Lifecycle.hpp,
// platform::Lifecycle, shared with the Xbox app and iOS). Pure (no NDK headers; tested on Linux). Our own NativeActivity glue
// (native/AndroidGlue.cpp) turns each ANativeActivityCallbacks call into an AppCommand and posts it to the game thread; the game
// thread feeds it to AndroidLifecycle::Apply, which drives platform::Lifecycle (onPause -> WillSuspend, onStop -> Suspending,
// onResume -> Resuming, onLowMemory -> LowMemory, the back key -> BackRequested), turns its pending flags into the platform's
// App* events (platform::LifecycleEvents), and adds what only Android has: the native window and its EGL surface.
//
// Written by us from Google's documentation of the activity lifecycle (Activity onStart / onResume / onPause / onStop /
// onDestroy, onWindowFocusChanged, onLowMemory, onConfigurationChanged, onSaveInstanceState) and of the NDK's
// <android/native_activity.h> (onNativeWindowCreated / Destroyed / Resized / RedrawNeeded, onInputQueueCreated / Destroyed,
// onContentRectChanged). Not taken from android_native_app_glue.
#include "okay/Platform/Lifecycle.hpp"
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

/// What the game thread must do after one command.
struct LifecycleActions {
    bool createSurface = false;    // a native window is there and we may draw: make the EGL window surface
    bool destroySurface = false;   // drop the EGL surface NOW (before the glue lets the window go)
    bool pauseAudio = false, resumeAudio = false;
    bool resized = false;          // the window changed size: re-read it
    bool insetsMayChange = false;  // re-read the safe area (the backend sends SafeAreaChanged when it really changed)
    bool configChanged = false;    // re-read the orientation (the backend sends OrientationChanged when it really changed)
    bool quit = false;             // leave the game loop
    std::vector<platform::EventType> events;   // App* events for the game, in order
};

class AndroidLifecycle {
public:
    const platform::Lifecycle& Engine() const { return life_; }
    bool HasWindow() const { return window_; }
    bool Focused() const { return focused_; }
    /// Draw this frame: a window, and the app in front (Active, or Inactive behind a dialog: still visible).
    bool ShouldRender() const { return window_ && life_.ShouldRender(); }
    bool Quitting() const { return destroyed_; }

    LifecycleActions Apply(AppCommand c) {
        LifecycleActions a;
        using P = platform::AppPhase;
        switch (c) {
        case AppCommand::Start:
            if (!launched_) { launched_ = true; life_.Launched(); }
            else if (life_.Phase() == P::Suspended) a.events.push_back(platform::EventType::AppWillResume);
            break;
        case AppCommand::Resume:
            if (destroyed_) break;
            life_.Resuming();
            a.resumeAudio = true;
            if (window_ && !surface_) { a.createSurface = true; surface_ = true; }
            break;
        case AppCommand::Pause:
            life_.WillSuspend();
            a.pauseAudio = true;
            break;
        case AppCommand::Stop:
            if (life_.Phase() == P::Active) life_.WillSuspend();   // Android sends onPause first; this keeps the order if it did not
            life_.Suspending(0);
            life_.SaveDone();   // no suspend deadline to hold on Android: the game saves on AppSuspended
            break;
        case AppCommand::Destroy:
            if (destroyed_) break;
            destroyed_ = true;
            life_.WindowClosed();
            if (surface_) { a.destroySurface = true; surface_ = false; }
            a.quit = true; a.pauseAudio = true;
            break;
        case AppCommand::WindowCreated:
            window_ = true;
            if (life_.ShouldRender() && !surface_) { a.createSurface = true; surface_ = true; }
            a.resized = true; a.insetsMayChange = true;
            break;
        case AppCommand::WindowDestroyed:
            window_ = false;
            if (surface_) { a.destroySurface = true; surface_ = false; }
            break;
        case AppCommand::WindowResized: case AppCommand::ContentRectChanged:
            a.resized = true; a.insetsMayChange = true;
            break;
        case AppCommand::ConfigChanged:
            a.resized = true; a.insetsMayChange = true; a.configChanged = true;
            break;
        case AppCommand::FocusGained: focused_ = true; life_.Activated(true); break;
        case AppCommand::FocusLost: focused_ = false; life_.Activated(false); break;
        case AppCommand::LowMemory: life_.LowMemory(); break;
        case AppCommand::WindowRedraw: case AppCommand::SaveState: case AppCommand::InputQueueCreated: case AppCommand::InputQueueDestroyed: break;
        }
        const platform::LifecyclePending p = life_.Take();
        platform::LifecycleEvents(p, a.events);
        if (p.exitRequested) a.events.push_back(platform::EventType::Quit);
        return a;
    }
    /// The back key went down: a back press for the game (never an exit by itself; the player's Escape handling decides).
    void Back() { life_.BackRequested(); life_.Take(); }

    /// Commands whose callback must wait until the game thread has handled them: the glue blocks the UI thread on these,
    /// because Android takes the window (or the input queue) away as soon as the callback returns.
    static bool MustWait(AppCommand c) {
        return c == AppCommand::WindowCreated || c == AppCommand::WindowDestroyed || c == AppCommand::InputQueueCreated ||
               c == AppCommand::InputQueueDestroyed || c == AppCommand::Pause || c == AppCommand::SaveState || c == AppCommand::Destroy;
    }

private:
    platform::Lifecycle life_;
    bool launched_ = false, window_ = false, surface_ = false, focused_ = false, destroyed_ = false;
};

} // namespace okay::android
