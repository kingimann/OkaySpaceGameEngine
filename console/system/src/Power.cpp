// OkayConsole system services: power models (Power.hpp). Our own code.
#include "okayconsole/system/Power.hpp"
#include "okayconsole/system/SystemHost.hpp"

namespace okay::console::sys {

const char* PowerActionName(PowerAction a) {
    switch (a) {
        case PowerAction::Sleep: return "sleep";
        case PowerAction::Restart: return "restart";
        case PowerAction::ShutDown: return "shutdown";
        case PowerAction::SignOut: return "signout";
        case PowerAction::Lock: return "lock";
    }
    return "lock";
}
const char* PowerActionLabel(PowerAction a) {
    switch (a) {
        case PowerAction::Sleep: return "Sleep";
        case PowerAction::Restart: return "Restart";
        case PowerAction::ShutDown: return "Shut down";
        case PowerAction::SignOut: return "Sign out";
        case PowerAction::Lock: return "Lock";
    }
    return "Lock";
}
bool ParsePowerAction(const std::string& name, PowerAction& out) {
    for (PowerAction a : {PowerAction::Sleep, PowerAction::Restart, PowerAction::ShutDown, PowerAction::SignOut, PowerAction::Lock})
        if (name == PowerActionName(a)) { out = a; return true; }
    return false;
}

// ---- confirmation ------------------------------------------------------------------------------------------------------
bool PowerMenu::NeedsConfirm(PowerAction a, const Situation& s) {
    switch (a) {
        case PowerAction::Restart:
        case PowerAction::ShutDown:
        case PowerAction::SignOut: return true;
        case PowerAction::Sleep: return s.downloadsActive > 0;
        case PowerAction::Lock: return false;
    }
    return true;
}

Prompt PowerMenu::MakePrompt(PowerAction a, const Situation& s) {
    Prompt p;
    p.action = a;
    p.title = std::string(PowerActionLabel(a)) + "?";
    p.confirmLabel = PowerActionLabel(a);
    std::string body;
    const bool closes = a == PowerAction::Restart || a == PowerAction::ShutDown || a == PowerAction::SignOut;
    if (closes && s.gameRunning)
        body += (s.gameName.empty() ? std::string("The game that is running") : s.gameName) + " will close; unsaved progress is lost. ";
    if (s.downloadsActive > 0) {
        const std::string n = s.downloadsActive == 1 ? std::string("1 download") : std::to_string(s.downloadsActive) + " downloads";
        body += a == PowerAction::Sleep ? n + " will pause until the PC wakes. " : n + " will stop and carry on next time. ";
    }
    if (a == PowerAction::SignOut) body += "Other programs you have open will close too.";
    else if (a == PowerAction::Restart) body += "The PC restarts now.";
    else if (a == PowerAction::ShutDown) body += "The PC turns off now.";
    else if (a == PowerAction::Sleep) body += "The PC goes to sleep now.";
    while (!body.empty() && body.back() == ' ') body.pop_back();
    p.body = body;
    return p;
}

PowerMenu::Step PowerMenu::Request(PowerAction a, const Situation& s, double now, std::string* reason) {
    pending_ = false;
    if (a == PowerAction::Sleep && !s.canSleep) {
        if (reason) *reason = "This PC cannot sleep (sleep is turned off in Windows or not supported).";
        return Step::Refused;
    }
    if (!NeedsConfirm(a, s)) return Step::Go;
    prompt_ = MakePrompt(a, s);
    pending_ = true;
    askedAt_ = now;
    return Step::Ask;
}

bool PowerMenu::Confirm(double now, PowerAction& out) {
    if (!pending_) return false;
    pending_ = false;
    if (now - askedAt_ > kAnswerSeconds || now < askedAt_) return false;   // too late: ask again
    out = prompt_.action;
    return true;
}

bool PowerMenu::Tick(double now) {
    if (pending_ && (now - askedAt_ > kAnswerSeconds || now < askedAt_)) { pending_ = false; return true; }
    return false;
}

bool Perform(SystemHost* host, PowerAction a, std::string& err) {
    if (!host) { err = "power actions are only available on Windows"; return false; }
    return host->Perform(a, err);
}

// ---- battery -----------------------------------------------------------------------------------------------------------
PowerStatus FromWin32Fields(std::uint8_t ac, std::uint8_t flag, std::uint8_t pct, std::uint32_t lifeTime) {
    PowerStatus s;
    s.known = true;
    s.mainsKnown = ac == 0 || ac == 1;
    s.onMains = ac != 0;                       // 255 (unknown) counts as mains: no warnings on a guess
    if (flag == 255) { s.hasBattery = false; s.known = s.mainsKnown; }
    else s.hasBattery = (flag & 128) == 0;
    if (s.hasBattery) {
        s.charging = (flag & 8) != 0;
        s.percent = pct <= 100 ? pct : -1;
        s.secondsLeft = (!s.onMains && lifeTime != 0xFFFFFFFFu) ? static_cast<int>(lifeTime > 0x7FFFFFFFu ? 0x7FFFFFFFu : lifeTime) : -1;
    }
    return s;
}

BatteryIcon BatteryIconFor(const PowerStatus& s) {
    if (!s.known) return BatteryIcon::Unknown;
    if (!s.hasBattery) return BatteryIcon::None;
    if (s.charging) return BatteryIcon::Charging;
    if (s.percent < 0) return BatteryIcon::Unknown;
    if (s.percent >= 95) return BatteryIcon::Full;
    if (s.percent >= 60) return BatteryIcon::High;
    if (s.percent >= 25) return BatteryIcon::Medium;
    if (s.percent > 10) return BatteryIcon::Low;
    return BatteryIcon::Critical;
}

std::string BatteryText(const PowerStatus& s) {
    if (!s.known || !s.hasBattery || s.percent < 0) return std::string();
    std::string t = std::to_string(s.percent) + "%";
    if (s.charging) return t + ", charging";
    if (s.onMains && s.mainsKnown) return t + ", plugged in";
    if (s.secondsLeft > 0) {
        const int mins = s.secondsLeft / 60;
        if (mins >= 60) t += " - about " + std::to_string(mins / 60) + " h " + std::to_string(mins % 60) + " min left";
        else t += " - about " + std::to_string(mins < 1 ? 1 : mins) + " min left";
    }
    return t;
}

BatteryWarnings::Alert BatteryWarnings::Update(const PowerStatus& s) {
    if (!s.known || !s.hasBattery || s.percent < 0) return Alert::None;
    if (s.onMains || s.charging) { lowSaid_ = criticalSaid_ = false; return Alert::None; }
    if (s.percent <= criticalPercent && !criticalSaid_) { criticalSaid_ = lowSaid_ = true; return Alert::Critical; }
    if (s.percent <= lowPercent && !lowSaid_) { lowSaid_ = true; return Alert::Low; }
    return Alert::None;
}

// ---- idle --------------------------------------------------------------------------------------------------------------
const char* IdleStateName(IdleState s) {
    switch (s) {
        case IdleState::Active: return "active";
        case IdleState::Dimmed: return "dimmed";
        case IdleState::DisplayReleased: return "display-released";
    }
    return "active";
}

IdleTimer::Events IdleTimer::Update(float dt, bool consoleInFront, bool mediaPlaying) {
    Events e;
    inFront_ = consoleInFront;
    const bool counting = consoleInFront && !mediaPlaying;
    if (activity_ || !counting) {
        activity_ = false;
        if (state_ != IdleState::Active) e.woke = true;
        state_ = IdleState::Active;
        idle_ = 0.0f;
        controllersSaid_ = false;
        return e;
    }
    if (dt > 0.0f) idle_ += dt;
    const IdleSettings& c = settings;
    if (c.controllersOffAfter > 0.0f && idle_ >= c.controllersOffAfter && !controllersSaid_) { controllersSaid_ = true; e.controllersOff = true; }
    if (state_ == IdleState::Active && c.dimAfter > 0.0f && idle_ >= c.dimAfter) { state_ = IdleState::Dimmed; e.dimmed = true; }
    if (state_ != IdleState::DisplayReleased && c.displayOffAfter > 0.0f && idle_ >= c.displayOffAfter) {
        if (state_ == IdleState::Active) e.dimmed = true;   // (displayOffAfter shorter than dimAfter: dim on the way)
        state_ = IdleState::DisplayReleased;
        e.displayReleased = true;
    }
    return e;
}

bool KeepAwake::Apply(bool want, SystemHost* host) {
    if (applied_ && want == on_) return false;
    if (!host) { on_ = want; applied_ = true; return false; }
    if (!host->SetKeepAwake(want)) return false;   // try again next time
    on_ = want;
    applied_ = true;
    return true;
}

}  // namespace okay::console::sys
