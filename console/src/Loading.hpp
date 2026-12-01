#pragma once
// OkayConsole's loading screen and its "Starting <game>" screen, as models with no drawing (owner, 2026-11-30: "adding a
// loading screen to console mode would be nice", then "i want the loading screen to actually do something"). The drawing
// is HomeDraw.cpp's DrawLoading; console/main.cpp runs the steps. tests/test_okayconsole_home.cpp checks it headless.
//
// The loading screen is where OkayConsole gets ready: every step is real work it needs (check the sign-in, scan the library,
// decode the Home row's covers, look for updates, read friends / messages / news, find the controllers, check the installed
// programs are there). Steps run side by side (the host starts each on a worker or a frame at a time); each has its own share
// of the bar, its own time limit and its own words. The bar moves only by finished work (a step's own fraction while it
// runs, all of its share once it finished, failed or ran out of time), so it reaches 100% only when every step has ended. A
// failed or timed-out step becomes a notice (a notification), never a stuck screen. At the end a short summary
// ("3 updates ready · 2 friends online · 1 new message") shows for a moment, then the screen fades into Home
// (okay::SplashFinish, the editor's and launcher's splash fade). Any press skips it at once (the steps carry on behind).
//
// Our own design and words; nothing taken from any console's start-up screen.
#include "SplashSteps.hpp"   // shared/: okay::SplashFinish (the hold and the fade)

#include <algorithm>
#include <string>
#include <vector>

namespace okay::console {

enum class StepState : int { Waiting, Running, Done, Failed, TimedOut };
inline bool StepEnded(StepState s) { return s == StepState::Done || s == StepState::Failed || s == StepState::TimedOut; }

struct LoadStep {
    std::string key;        ///< the host's name for it ("signin", "library", ...)
    std::string words;      ///< what the screen says while it runs ("Checking your sign-in...")
    float share = 1.0f;     ///< its part of the bar
    double limit = 10.0;    ///< seconds before it counts as timed out
    StepState state = StepState::Waiting;
    double startedAt = -1.0;
    float fraction = 0.0f;  ///< 0..1 while it runs (the host's own count: covers decoded so far)
    std::string notice;     ///< why it failed or what it found that needs the person (a notification)
};

class Loading {
public:
    double summaryHold = 1.2;   ///< seconds the summary line stays before the fade

    void Add(const std::string& key, const std::string& words, float share, double limitSec) {
        LoadStep s; s.key = key; s.words = words; s.share = std::max(0.0f, share); s.limit = limitSec;
        steps_.push_back(s);
    }
    void Start(const std::string& key, double now) {
        if (LoadStep* s = Find(key)) if (s->state == StepState::Waiting) { s->state = StepState::Running; s->startedAt = now; }
    }
    void SetFraction(const std::string& key, float f) {
        if (LoadStep* s = Find(key)) if (s->state == StepState::Running) s->fraction = std::clamp(f, 0.0f, 1.0f);
    }
    /// Finished. `notice` (optional): something the person should know although the step worked ("Your sign-in has expired").
    void Finish(const std::string& key, double now, const std::string& notice = {}) { End(key, StepState::Done, notice, now); }
    void Fail(const std::string& key, const std::string& why, double now) { End(key, StepState::Failed, why, now); }
    /// The time limits (call every frame).
    void Update(double now) {
        for (LoadStep& s : steps_)
            if (s.state == StepState::Running && now - s.startedAt >= s.limit) {
                s.state = StepState::TimedOut;
                s.notice = s.words.empty() ? std::string("A start-up step took too long") : Trimmed(s.words) + " took too long. OkayConsole carries on without it.";
                notices_.push_back(s.notice);
                if (endedAt_ < 0.0 && AllEnded()) endedAt_ = now;
            }
    }
    /// A press: the screen goes now (the steps carry on behind it).
    void Skip(double now) { if (!skipped_) { skipped_ = true; skippedAt_ = now; } }

    bool AllEnded() const {
        for (const LoadStep& s : steps_) if (!StepEnded(s.state)) return false;
        return true;
    }
    /// The bar, 0..1: finished work only. 1 only when every step has ended.
    float Progress() const {
        float total = 0.0f, done = 0.0f;
        for (const LoadStep& s : steps_) {
            total += s.share;
            done += s.share * (StepEnded(s.state) ? 1.0f : s.state == StepState::Running ? s.fraction * 0.95f : 0.0f);
        }
        if (total <= 0.0f) return AllEnded() ? 1.0f : 0.0f;
        return AllEnded() ? 1.0f : std::min(done / total, 0.99f);
    }
    /// The words now: the first step still running (else the first waiting), the summary once all have ended.
    std::string Status() const {
        if (AllEnded()) return summary_.empty() ? std::string("Ready") : summary_;
        for (const LoadStep& s : steps_) if (s.state == StepState::Running) return s.words;
        for (const LoadStep& s : steps_) if (s.state == StepState::Waiting) return s.words;
        return {};
    }
    void SetSummary(const std::string& s) { summary_ = s; }
    /// The notices not handed out yet (each once).
    std::vector<std::string> TakeNotices() { std::vector<std::string> n; n.swap(notices_); return n; }

    /// The screen's opacity this frame (1 up, 0 gone): up while steps run, the summary for `summaryHold`, then the fade.
    /// A skip fades it at once.
    float Opacity(double now) {
        if (gone_) return 0.0f;
        const bool holding = !skipped_ && (!AllEnded() || (endedAt_ >= 0.0 && now - endedAt_ < summaryHold));
        const float o = finish_.Update(now * 1000.0, holding, false);
        if (finish_.Done()) gone_ = true;
        return o;
    }
    bool Gone() const { return gone_; }
    bool Skipped() const { return skipped_; }
    const std::vector<LoadStep>& Steps() const { return steps_; }
    const LoadStep* Step(const std::string& key) const {
        for (const LoadStep& s : steps_) if (s.key == key) return &s;
        return nullptr;
    }

private:
    LoadStep* Find(const std::string& key) {
        for (LoadStep& s : steps_) if (s.key == key) return &s;
        return nullptr;
    }
    void End(const std::string& key, StepState st, const std::string& notice, double now) {
        LoadStep* s = Find(key);
        if (!s || StepEnded(s->state)) return;   // (a step that already ran out of time stays so)
        s->state = st; s->fraction = 1.0f; s->notice = notice;
        if (!notice.empty()) notices_.push_back(notice);
        if (AllEnded()) endedAt_ = now;
    }
    static std::string Trimmed(std::string w) {   // "Checking your sign-in..." -> "Checking your sign-in"
        while (!w.empty() && (w.back() == '.' || (unsigned char)w.back() >= 0x80)) w.pop_back();
        return w;
    }
    std::vector<LoadStep> steps_;
    std::vector<std::string> notices_;
    std::string summary_;
    bool skipped_ = false, gone_ = false;
    double skippedAt_ = -1.0, endedAt_ = -1.0;
    okay::SplashFinish finish_;
};

/// The line at the end of the loading screen: what is waiting for the person, in plain words ("Ready" when nothing is).
inline std::string LoadSummary(int updates, int downloads, int friendsOnline, int newMessages) {
    std::vector<std::string> parts;
    auto add = [&](int n, const char* one, const char* many) { if (n > 0) parts.push_back(std::to_string(n) + " " + (n == 1 ? one : many)); };
    add(updates, "update ready", "updates ready");
    add(downloads, "download going on", "downloads going on");
    add(friendsOnline, "friend online", "friends online");
    add(newMessages, "new message", "new messages");
    if (parts.empty()) return "Ready";
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? "  \xC2\xB7  " : "") + parts[i];
    return out;
}

// ---- "Starting <game>": from Play until the game's window is up, then OkayConsole steps aside; "Welcome back" after ----

class GameStartScreen {
public:
    enum class Phase : int { None, Starting, Away, WelcomeBack };
    double windowLimit = 15.0;   ///< seconds to wait for the game's window before stepping aside anyway
    double unknownLimit = 3.0;   ///< ...when this system cannot tell whether the game has a window (not Windows)
    double welcomeTime = 1.4;    ///< the "Welcome back" fade

    void Started(const std::string& title, const std::string& key, double now) {
        phase_ = Phase::Starting; title_ = title; key_ = key; at_ = now; stepAside_ = false;
    }
    /// Once a frame while Starting: `window` 1 the game's window is up, 0 not yet, -1 cannot tell here. True once when
    /// OkayConsole should step aside (minimise).
    bool Update(double now, int window) {
        if (phase_ == Phase::WelcomeBack && now - at_ >= welcomeTime) phase_ = Phase::None;
        if (phase_ != Phase::Starting) return false;
        const double limit = window < 0 ? unknownLimit : windowLimit;
        if (window > 0 || now - at_ >= limit) { phase_ = Phase::Away; at_ = now; return true; }
        return false;
    }
    /// The game ended (or did not start): back to OkayConsole with "Welcome back" (straight to Home when it never got going).
    void Ended(double now) {
        if (phase_ == Phase::Starting || phase_ == Phase::Away) { phase_ = Phase::WelcomeBack; at_ = now; }
    }
    Phase Current() const { return phase_; }
    bool Showing() const { return phase_ == Phase::Starting || phase_ == Phase::WelcomeBack; }
    const std::string& Title() const { return title_; }
    const std::string& Key() const { return key_; }
    /// The screen's opacity: full while starting; "Welcome back" fades out over welcomeTime.
    float Opacity(double now) const {
        if (phase_ == Phase::Starting) return 1.0f;
        if (phase_ != Phase::WelcomeBack) return 0.0f;
        const float t = (float)std::clamp((now - at_) / welcomeTime, 0.0, 1.0);
        return 1.0f - t * t;
    }
    std::string Words() const {
        if (phase_ == Phase::Starting) return "Starting " + title_ + "\xE2\x80\xA6";
        if (phase_ == Phase::WelcomeBack) return "Welcome back";
        return {};
    }

private:
    Phase phase_ = Phase::None;
    std::string title_, key_;
    double at_ = 0.0;
    bool stepAside_ = false;
};

}  // namespace okay::console
