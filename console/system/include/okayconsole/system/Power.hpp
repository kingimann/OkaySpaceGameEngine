#pragma once
// OkayConsole system services: power (docs/platform/okayconsole.md "System services"). The decisions are pure and tested
// on Linux (tests/test_okayconsole_system.cpp); the Windows calls are behind SystemHost (SystemHost.hpp).
//  - the power actions (sleep, restart, shut down, sign out, lock) and the confirmation step the UI shows before one;
//  - the battery and mains state, read from GetSystemPowerStatus's fields (Microsoft's SYSTEM_POWER_STATUS page:
//    ACLineStatus 0 / 1 / 255, BatteryFlag 8 = charging, 128 = no battery, 255 = unknown, BatteryLifePercent 255 =
//    unknown, BatteryLifeTime (DWORD)-1 = unknown);
//  - the idle timer: dim the screen after a while, let Windows turn the display off later, ask for the controllers to
//    be turned off, and keep the display awake while OkayConsole is in front and not idle (SetThreadExecutionState).
// No UI here: the UI calls these models and draws what they say. No threads (rule 21a). Our own code.
#include <cstdint>
#include <string>

namespace okay::console::sys {

class SystemHost;

// ---- power actions and the confirmation step -------------------------------------------------------------------------
enum class PowerAction { Sleep, Restart, ShutDown, SignOut, Lock };
const char* PowerActionName(PowerAction a);    ///< "sleep", "restart", "shutdown", "signout", "lock" (logs, settings)
const char* PowerActionLabel(PowerAction a);   ///< "Sleep", "Restart", "Shut down", "Sign out", "Lock"
bool ParsePowerAction(const std::string& name, PowerAction& out);

/// What is going on when the person picks an action (the UI fills it in).
struct Situation {
    bool gameRunning = false;   ///< a game OkayConsole started is still running
    std::string gameName;       ///< its name, for the prompt ("" = "a game")
    int downloadsActive = 0;    ///< downloads or updates in progress
    bool canSleep = true;       ///< SystemHost::CanSleep (some PCs have sleep turned off)
};

/// The question the UI shows before an action.
struct Prompt {
    PowerAction action = PowerAction::Lock;
    std::string title;          ///< "Shut down?"
    std::string body;           ///< what will happen ("Rocket Race will close. 2 downloads will stop.")
    std::string confirmLabel;   ///< "Shut down"
    std::string cancelLabel = "Cancel";
};

/// The confirmation step. Request() says whether the action can go at once, needs a yes first, or cannot be done;
/// Confirm() / Cancel() answer the open question; Tick() closes a question nobody answered (a pad left on the sofa must
/// not shut the PC down later by a stray press, and an old prompt must not linger on the TV).
class PowerMenu {
public:
    enum class Step { Go, Ask, Refused };
    static constexpr float kAnswerSeconds = 30.0f;   ///< an unanswered question is cancelled after this

    /// `now` in seconds (any clock that only goes forward). On Refused, `reason` says why in plain words.
    Step Request(PowerAction a, const Situation& s, double now, std::string* reason = nullptr);
    bool Pending() const { return pending_; }
    const Prompt& Current() const { return prompt_; }
    /// The person said yes: true and the action to carry out (with Perform). False when nothing was pending or it timed out.
    bool Confirm(double now, PowerAction& out);
    void Cancel() { pending_ = false; }
    /// Call every frame: cancels a question older than kAnswerSeconds. True when it just did.
    bool Tick(double now);

    /// Whether `a` asks first in `s` (Restart, Shut down and Sign out always; Sleep while downloads run; Lock never).
    static bool NeedsConfirm(PowerAction a, const Situation& s);
    static Prompt MakePrompt(PowerAction a, const Situation& s);

private:
    bool pending_ = false;
    double askedAt_ = 0.0;
    Prompt prompt_;
};

/// Carry out an action through the host. False with a plain reason when Windows refused (or there is no host).
bool Perform(SystemHost* host, PowerAction a, std::string& err);

// ---- battery and mains -----------------------------------------------------------------------------------------------
struct PowerStatus {
    bool known = false;         ///< false: Windows could not say (or not on Windows)
    bool onMains = true;        ///< plugged in (or unknown: treated as plugged in, so nothing warns)
    bool mainsKnown = false;
    bool hasBattery = false;
    bool charging = false;
    int percent = -1;           ///< 0..100, -1 unknown
    int secondsLeft = -1;       ///< on battery: Windows's estimate, -1 unknown
};
/// From SYSTEM_POWER_STATUS's fields (see the top of the file).
PowerStatus FromWin32Fields(std::uint8_t acLineStatus, std::uint8_t batteryFlag, std::uint8_t batteryLifePercent,
                            std::uint32_t batteryLifeTime);

/// Which battery picture the top bar shows.
enum class BatteryIcon { None, Charging, Full, High, Medium, Low, Critical, Unknown };
BatteryIcon BatteryIconFor(const PowerStatus& s);
/// Short text for the top bar: "78%", "78%, charging", "12% - about 25 min left", "" (no battery).
std::string BatteryText(const PowerStatus& s);

/// Warns once when the battery (on battery power) falls to `lowPercent`, once more at `criticalPercent`; plugging in
/// re-arms both. Feed it every status read.
class BatteryWarnings {
public:
    enum class Alert { None, Low, Critical };
    int lowPercent = 20, criticalPercent = 10;
    Alert Update(const PowerStatus& s);

private:
    bool lowSaid_ = false, criticalSaid_ = false;
};

// ---- idle: dim, display off, controllers off, keep the display awake -------------------------------------------------
struct IdleSettings {
    float dimAfter = 5 * 60.0f;              ///< seconds with no input before the screen dims (0 = never)
    float displayOffAfter = 30 * 60.0f;      ///< then OkayConsole stops holding the display on, so Windows' own display
                                             ///< timeout can turn it off (0 = hold it on while in front)
    float controllersOffAfter = 15 * 60.0f;  ///< ask once for wireless controllers to be turned off (0 = never)
};
enum class IdleState { Active, Dimmed, DisplayReleased };
const char* IdleStateName(IdleState s);

/// The idle timer. Only counts while OkayConsole is in front and nothing is playing (a game in front does its own
/// thing; a video or music must not dim). Any input makes it Active again.
class IdleTimer {
public:
    IdleSettings settings;
    struct Events {
        bool dimmed = false;          ///< just went dim: the UI darkens the screen
        bool woke = false;            ///< input after dim: the UI brightens again
        bool displayReleased = false; ///< just stopped holding the display on
        bool controllersOff = false;  ///< ask the controllers to turn off (once per idle stretch)
    };
    /// Input from any pad, key or mouse.
    void Activity() { activity_ = true; }
    Events Update(float dt, bool consoleInFront, bool mediaPlaying);
    IdleState State() const { return state_; }
    float IdleSeconds() const { return idle_; }
    /// Whether OkayConsole should hold the display (and the PC) awake now.
    bool KeepDisplayOn() const { return inFront_ && state_ != IdleState::DisplayReleased; }

private:
    IdleState state_ = IdleState::Active;
    float idle_ = 0.0f;
    bool activity_ = false, inFront_ = false, controllersSaid_ = false;
};

/// Calls SystemHost::SetKeepAwake only when the wanted value changes (SetThreadExecutionState is a setting, not a pulse).
class KeepAwake {
public:
    /// True when the host was called (and said yes).
    bool Apply(bool want, SystemHost* host);
    bool On() const { return on_; }

private:
    bool on_ = false, applied_ = false;
};

}  // namespace okay::console::sys
