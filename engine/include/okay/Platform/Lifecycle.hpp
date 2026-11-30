#pragma once
// okay::platform app lifecycle: one pure state machine for every platform that suspends and resumes an app (Android, iOS, the Xbox
// UWP app). No OS headers: tested on Linux (tests/test_mobile.cpp, platform/xbox_uwp/tests/test_xbox_uwp_runtime.cpp).
//
// A backend calls the On-style functions from its OS callbacks; once a frame it calls Take() and turns what changed into engine
// events with LifecycleEvents() (AppWillSuspend, AppSuspended, AppResumed, AppLowMemory ... in okay/Platform/Platform.hpp). The game
// loop (the player) reacts to those events through AppRunState below: pause time and sound, save on suspend, draw nothing while
// in the background.
//
//   Android  onPause -> WillSuspend   onStop -> Suspending   onStart -> nothing   onResume -> Resuming   onTrimMemory -> LowMemory
//   iOS      willResignActive -> WillSuspend   didEnterBackground -> Suspending   didBecomeActive -> Resuming   memory warning -> LowMemory
//   UWP      Suspending -> Suspending (with SuspendingOperation.Deadline)   Resuming -> Resuming   VisibilityChanged / Activated / Closed
//
// Written from the platforms' public documentation of the app lifecycle: Android's Activity lifecycle (onPause / onStop / onResume,
// ComponentCallbacks2.onTrimMemory), Apple's UIApplicationDelegate (applicationWillResignActive, applicationDidEnterBackground,
// applicationDidBecomeActive, applicationDidReceiveMemoryWarning, applicationWillTerminate) and Microsoft's UWP CoreApplication
// Suspending / Resuming, SuspendingOperation.Deadline, CoreWindow VisibilityChanged / Activated / Closed and
// SystemNavigationManager.BackRequested. Moved here from platform/xbox_uwp/XboxLifecycle.hpp (2026-11-30) so every platform shares it.
// Our own code. UNVERIFIED on a phone, Windows or an Xbox: only the Linux tests have run it.
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/WindowLogic.hpp"
#include <cstdint>
#include <vector>

namespace okay::platform {

/// Created: not started yet. Active: in front, drawing. Inactive: still visible but covered (a system dialog, the app switcher):
/// draw, but the game is paused. Hidden: not visible but not suspended (UWP). Suspended: in the background. Closing: the window went.
enum class AppPhase { Created, Active, Inactive, Hidden, Suspended, Closing };

struct LifecyclePending {
    bool willSuspend = false;  // the app was covered (Inactive): pause the game
    bool saveState = false;    // suspend started: write the game's state NOW, then call SaveDone()
    bool trimGpu = false;      // release what the GPU can rebuild (UWP: IDXGIDevice3::Trim)
    bool resumed = false;      // coming back: re-check the device, reload what was released, unpause
    bool lowMemory = false;    // the system asked us to free memory
    bool exitRequested = false;   // window closed: leave the game loop (the backend turns this into a Quit event once)
    bool back = false;            // back request (B on a console pad, Android's back button): a back press for the game, never an exit
    bool resized = false;      // Size() changed
    bool Any() const { return willSuspend || saveState || trimGpu || resumed || lowMemory || exitRequested || resized || back; }
};

class Lifecycle {
public:
    AppPhase Phase() const { return phase_; }
    bool Visible() const { return visible_; }
    bool Focused() const { return focused_; }
    /// Draw this frame? While Active or Inactive (covered, still on screen); not while hidden, suspended or closing.
    bool ShouldRender() const { return phase_ == AppPhase::Active || phase_ == AppPhase::Inactive; }
    /// Run game logic? Not while covered, suspended or closing. (Hidden: the game pauses itself; a hidden UWP app may be suspended soon.)
    bool ShouldRunLogic() const { return phase_ == AppPhase::Active || phase_ == AppPhase::Hidden || phase_ == AppPhase::Created; }
    SizePx Size() const { return sizePx_; }
    float Dpi() const { return dpi_; }

    void Launched() { if (phase_ == AppPhase::Created) { phase_ = visible_ ? AppPhase::Active : AppPhase::Hidden; } }
    void Activated(bool windowActive) { if (phase_ == AppPhase::Suspended || phase_ == AppPhase::Closing) return; focused_ = windowActive; }
    void VisibilityChanged(bool visible) {
        visible_ = visible;
        if (phase_ == AppPhase::Suspended || phase_ == AppPhase::Closing) return;   // applied on resume
        phase_ = visible ? AppPhase::Active : AppPhase::Hidden;
    }
    /// The window's size. `dipsW/H` are DIPs at `dpi` (UWP: CoreWindow.SizeChanged / DisplayInformation.DpiChanged); a backend that has
    /// pixels already (Android, iOS in pixels) passes dpi 96.
    void Resized(float dipsW, float dipsH, float dpi) {
        dpi_ = dpi > 0 ? dpi : 96.0f;
        const SizePx n{DipsToPixels(dipsW, dpi_), DipsToPixels(dipsH, dpi_)};
        if (!(n == sizePx_)) { sizePx_ = n; p_.resized = true; }
    }
    /// Covered but still visible (Android onPause, iOS applicationWillResignActive). Only from Active.
    void WillSuspend() {
        if (phase_ != AppPhase::Active && phase_ != AppPhase::Created) return;
        phase_ = AppPhase::Inactive; p_.willSuspend = true;
    }
    /// Going to the background. `nowMs` and `deadlineMs` (UWP: SuspendingOperation.Deadline minus now; Android and iOS give about 5 s
    /// in practice, never promised) start the save timer.
    void Suspending(std::uint64_t nowMs, std::uint64_t deadlineMs = 5000) {
        if (phase_ == AppPhase::Suspended || phase_ == AppPhase::Closing) return;   // a second Suspending changes nothing
        phase_ = AppPhase::Suspended;
        p_.saveState = true; p_.trimGpu = true;
        saveDone_ = false; suspendAt_ = nowMs; deadline_ = deadlineMs;
    }
    void SaveDone() { saveDone_ = true; }
    /// True once the save finished (or there was no suspend): the glue may complete the OS's deferral.
    bool SuspendReady() const { return phase_ != AppPhase::Suspended || saveDone_; }
    /// True when the save is taking longer than the deadline allows (the app would be terminated): complete the deferral anyway.
    bool SuspendOverdue(std::uint64_t nowMs) const { return phase_ == AppPhase::Suspended && !saveDone_ && nowMs >= suspendAt_ + (deadline_ > 500 ? deadline_ - 500 : 0); }
    /// Back in front and active (from Suspended or Inactive). Anything else: ignored.
    void Resuming() {
        if (phase_ != AppPhase::Suspended && phase_ != AppPhase::Inactive) return;   // Resuming without Suspending: ignore
        phase_ = visible_ ? AppPhase::Active : AppPhase::Hidden;
        p_.resumed = true;
    }
    /// The system is short of memory. Any phase but Closing.
    void LowMemory() { if (phase_ != AppPhase::Closing) p_.lowMemory = true; }
    /// SystemNavigationManager.BackRequested (the B button on a console pad) or Android's back button. A back press the game may
    /// use (close a menu), not an exit: before 2026-11-22 every B press closed the Xbox game. Ignored while suspended or closing.
    void BackRequested() { if (phase_ != AppPhase::Closing && phase_ != AppPhase::Suspended) p_.back = true; }
    void WindowClosed() { phase_ = AppPhase::Closing; p_.exitRequested = true; }
    /// What changed since the last call (cleared).
    LifecyclePending Take() { LifecyclePending t = p_; p_ = LifecyclePending(); return t; }
    bool Peek() const { return p_.Any(); }

private:
    AppPhase phase_ = AppPhase::Created;
    bool visible_ = true, focused_ = true, saveDone_ = true;
    SizePx sizePx_{};
    float dpi_ = 96.0f;
    std::uint64_t suspendAt_ = 0, deadline_ = 5000;
    LifecyclePending p_;
};

/// The engine events for what changed, in the order a game should see them: AppWillSuspend (also before AppSuspended when the
/// platform skipped it), AppSuspended, AppResumed, AppLowMemory. Resize, back and exit stay the backend's (they have their own
/// event types or counters). Appended to `out`.
inline void LifecycleEvents(const LifecyclePending& p, std::vector<EventType>& out) {
    if (p.willSuspend || p.saveState) out.push_back(EventType::AppWillSuspend);
    if (p.saveState) out.push_back(EventType::AppSuspended);
    if (p.resumed) out.push_back(EventType::AppResumed);
    if (p.lowMemory) out.push_back(EventType::AppLowMemory);
}

/// What the game loop does with the lifecycle events (the player uses it; pure, tested). Feed every event; read the answers.
class AppRunState {
public:
    struct Actions {
        bool saveNow = false;        // write the player's settings (Prefs) and the game's pending saves now
        bool freeMemory = false;     // drop caches (textures not on screen, pooled objects)
        bool pauseChanged = false;   // Paused() flipped: tell the scripts (on_application_pause), pause or resume the sound
        bool resetFrameClock = false;// the gap since the last frame is not game time (FrameTimer::Reset)
    };
    /// Feed one event; returns what to do now.
    Actions OnEvent(EventType t) {
        Actions a;
        const bool wasPaused = Paused();
        switch (t) {
            case EventType::AppWillSuspend: covered_ = true; break;
            case EventType::AppSuspended: covered_ = true; background_ = true; a.saveNow = true; break;
            case EventType::AppTerminating: background_ = true; a.saveNow = true; break;
            case EventType::AppWillResume: break;   // the surface may not be back yet: stay paused until AppResumed
            case EventType::AppResumed: if (covered_ || background_) a.resetFrameClock = true; covered_ = false; background_ = false; break;
            case EventType::AppLowMemory: a.freeMemory = true; break;
            default: break;
        }
        a.pauseChanged = wasPaused != Paused();
        return a;
    }
    /// The game is paused: no game time passes and the sound device is paused.
    bool Paused() const { return covered_ || background_; }
    /// Draw frames? Not while in the background (there may be no surface).
    bool ShouldRender() const { return !background_; }
    bool InBackground() const { return background_; }

private:
    bool covered_ = false, background_ = false;
};

} // namespace okay::platform
