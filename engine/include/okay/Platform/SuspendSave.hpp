#pragma once
// okay::platform saving inside a suspend deadline (pure, no OS headers; tested on Linux by tests/test_mobile.cpp and
// platform/xbox_uwp/tests). Shared by every platform that suspends an app: Android (onStop), iOS (applicationDidEnterBackground,
// about 5 seconds) and the Xbox UWP app (CoreApplication.Suspending). Moved here from platform/xbox_uwp/XboxSuspend.hpp and
// XboxPendingSave.hpp (2026-11-30); the Xbox app uses it from here.
//
// What it decides:
//   * SaveLayoutFor: where the game's own saves, its settings (Prefs) and the suspend snapshot live under the app's private folder
//     (UWP ApplicationData.LocalFolder, Android Context.getFilesDir, iOS Library/Application Support). The suspend snapshot has its
//     own folder so it never shows up in the game's load menu.
//   * SuspendRemainingMs / FlushBudgetMs: how long the save may take. The UWP deadline and "now" are Windows DateTime values (100 ns
//     ticks); Android and iOS pass 0 (unknown), which gives the documented 5 seconds. 1 second is kept back for the GPU trim and the
//     OS's deferral.
//   * SuspendFlush: the steps run in order (settings first, they are small and matter most; then the game state; then the log), each
//     timed; once the budget is used up the rest are skipped and the report says so. A throwing step is caught. The first always runs.
//   * PendingSaves: "save next frame" requests that must not be lost when the app is suspended. Request(name, write) marks a write
//     pending (the same name again replaces the writer); RunFrame() runs them on a normal frame (a failed one stays pending);
//     FlushForSuspend(now, budget) runs them inside the budget and does not START a write whose last measured time is longer than
//     what is left ("would miss the deadline": a write killed half way could corrupt the file).
// The clock and the storage are injected, so the tests use a fake clock and a fake disk.
// Written from Microsoft's documentation of CoreApplication.Suspending, SuspendingOperation.Deadline / GetDeferral, DateTime (100 ns
// units) and ApplicationData.LocalFolder, Android's Activity.onStop and Apple's applicationDidEnterBackground (about 5 seconds).
// Our own code. UNVERIFIED on Windows, a console or a phone.
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace okay::platform {

struct SaveLayout {
    std::string saveBase;     // Save::SetBaseDir: relative save files and the default slot store (saveBase + "saves/") land here
    std::string prefsFile;    // Prefs::Load / Prefs::Save: the game's settings (volume, language, accessibility, key bindings ...)
    std::string suspendDir;   // the suspend snapshot and its marker (XboxGameRuntime)
    bool Valid() const { return !saveBase.empty(); }
};

/// `localDir` = ApplicationData.LocalFolder (any separators, trailing slash or not). Empty in, empty out.
inline SaveLayout SaveLayoutFor(const std::string& localDir) {
    SaveLayout l;
    std::string d = localDir;
    for (char& c : d) if (c == '\\') c = '/';
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    if (d.empty()) return l;
    l.saveBase = d + "/saves/";
    l.prefsFile = l.saveBase + "game.okayprefs";
    l.suspendDir = d + "/suspend";
    return l;
}

constexpr std::uint64_t kSuspendFallbackMs = 5000;   // Microsoft: an app has about 5 seconds; used when the deadline is unknown
constexpr std::uint64_t kSuspendMaxMs = 10000;       // never plan on more than this, whatever the deadline says

/// Milliseconds from `nowTicks` to `deadlineTicks` (both 100 ns DateTime ticks). 0 when past; the fallback when the deadline is 0 (unknown).
inline std::uint64_t SuspendRemainingMs(long long deadlineTicks, long long nowTicks) {
    if (deadlineTicks <= 0) return kSuspendFallbackMs;
    if (deadlineTicks <= nowTicks) return 0;
    const unsigned long long ms = (unsigned long long)(deadlineTicks - nowTicks) / 10000ull;
    return ms > kSuspendMaxMs ? kSuspendMaxMs : (std::uint64_t)ms;
}

/// The part of the remaining time the save steps may use: 1 s is kept for the trim and the deferral; with less than 2 s, half.
inline std::uint64_t FlushBudgetMs(std::uint64_t remainingMs) {
    return remainingMs >= 2000 ? remainingMs - 1000 : (remainingMs >= 1000 ? remainingMs - 1000 : remainingMs / 2);
}

struct SuspendStepResult {
    std::string name;
    bool ran = false, ok = false;
    std::string error;
    std::uint64_t ms = 0;
};

struct SuspendReport {
    std::vector<SuspendStepResult> steps;
    std::uint64_t totalMs = 0;
    int Skipped() const { int n = 0; for (const auto& s : steps) if (!s.ran) ++n; return n; }
    bool AllOk() const { for (const auto& s : steps) if (!s.ran || !s.ok) return false; return true; }
    /// One line for the log: "settings ok (3 ms), game state FAILED: disk full, log skipped (deadline)".
    std::string Summary() const {
        std::string out;
        for (const auto& s : steps) {
            if (!out.empty()) out += ", ";
            if (!s.ran) out += s.name + " skipped (deadline)";
            else if (s.ok) out += s.name + " ok (" + std::to_string(s.ms) + " ms)";
            else out += s.name + " FAILED: " + (s.error.empty() ? std::string("no reason given") : s.error);
        }
        return out.empty() ? std::string("nothing to save") : out;
    }
};

class SuspendFlush {
public:
    /// A step returns false (and may set the reason) when it failed.
    using Step = std::function<bool(std::string& error)>;
    void Add(std::string name, Step fn) { steps_.emplace_back(std::move(name), std::move(fn)); }
    std::size_t Count() const { return steps_.size(); }

    /// Run the steps in order while the time used is under `budgetMs` (the first step always runs). `nowMs` may be null (no timing).
    SuspendReport Run(const std::function<std::uint64_t()>& nowMs, std::uint64_t budgetMs) const {
        SuspendReport r;
        auto now = [&]() -> std::uint64_t { return nowMs ? nowMs() : 0; };
        const std::uint64_t t0 = now();
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            SuspendStepResult s; s.name = steps_[i].first;
            const std::uint64_t start = now();
            if (i > 0 && start - t0 >= budgetMs) { s.error = "the suspend deadline"; r.steps.push_back(s); continue; }
            s.ran = true;
            try { s.ok = steps_[i].second ? steps_[i].second(s.error) : true; }
            catch (const std::exception& e) { s.ok = false; s.error = std::string("threw: ") + e.what(); }
            catch (...) { s.ok = false; s.error = "threw an unknown exception"; }
            s.ms = now() - start;
            r.steps.push_back(s);
        }
        r.totalMs = now() - t0;
        return r;
    }

private:
    std::vector<std::pair<std::string, Step>> steps_;
};

enum class PendingOutcome { Saved, Failed, WouldMissDeadline, OutOfTime };

struct PendingResult {
    std::string name;
    PendingOutcome outcome = PendingOutcome::Saved;
    std::string error;
    std::uint64_t ms = 0;
};

struct PendingReport {
    std::vector<PendingResult> results;
    int Count(PendingOutcome o) const { int n = 0; for (const auto& r : results) if (r.outcome == o) ++n; return n; }
    bool AllSaved() const { return Count(PendingOutcome::Saved) == (int)results.size(); }
    /// "settings saved (3 ms), slot1 FAILED: disk full, slot2 would miss the deadline (last write 900 ms, 400 left)".
    std::string Summary() const {
        if (results.empty()) return "nothing pending";
        std::string out;
        for (const auto& r : results) {
            if (!out.empty()) out += ", ";
            switch (r.outcome) {
                case PendingOutcome::Saved: out += r.name + " saved (" + std::to_string(r.ms) + " ms)"; break;
                case PendingOutcome::Failed: out += r.name + " FAILED: " + (r.error.empty() ? std::string("no reason given") : r.error); break;
                case PendingOutcome::WouldMissDeadline: out += r.name + " would miss the deadline (" + r.error + ")"; break;
                case PendingOutcome::OutOfTime: out += r.name + " skipped (out of time)"; break;
            }
        }
        return out;
    }
};

class PendingSaves {
public:
    using Writer = std::function<bool(std::string& error)>;

    /// Ask for a save. The same name again replaces the earlier writer and keeps its place in the order.
    void Request(const std::string& name, Writer write) {
        for (auto& p : pending_) if (p.name == name) { p.write = std::move(write); return; }
        pending_.push_back({name, std::move(write)});
    }
    bool HasPending() const { return !pending_.empty(); }
    std::size_t PendingCount() const { return pending_.size(); }
    bool IsPending(const std::string& name) const { for (const auto& p : pending_) if (p.name == name) return true; return false; }
    /// How long the last successful write of `name` took (0 when it never ran). Used to refuse a write that cannot finish in time.
    std::uint64_t LastWriteMs(const std::string& name) const { auto it = lastMs_.find(name); return it == lastMs_.end() ? 0 : it->second; }

    /// Normal frame: run everything pending. No timing is needed (`nowMs` may be null, then durations are 0).
    PendingReport RunFrame(const std::function<std::uint64_t()>& nowMs = nullptr) {
        return Run(nowMs, ~0ull, false);
    }

    /// Suspending: run pending writes inside `budgetMs` (see FlushBudgetMs above).
    PendingReport FlushForSuspend(const std::function<std::uint64_t()>& nowMs, std::uint64_t budgetMs) {
        return Run(nowMs, budgetMs, true);
    }

private:
    struct Item { std::string name; Writer write; };

    PendingReport Run(const std::function<std::uint64_t()>& nowMs, std::uint64_t budgetMs, bool guard) {
        PendingReport rep;
        auto now = [&]() -> std::uint64_t { return nowMs ? nowMs() : 0; };
        const std::uint64_t t0 = now();
        std::vector<Item> list;
        list.swap(pending_);          // a writer that requests another save during the run adds to the fresh queue (next frame)
        std::vector<Item> keep;
        bool timeUp = false;
        for (auto& it : list) {
            PendingResult r; r.name = it.name;
            const std::uint64_t used = now() - t0;
            const std::uint64_t left = used >= budgetMs ? 0 : budgetMs - used;
            if (guard && (timeUp || left == 0)) {
                timeUp = true; r.outcome = PendingOutcome::OutOfTime; rep.results.push_back(r); keep.push_back(std::move(it)); continue;
            }
            const std::uint64_t last = LastWriteMs(it.name);
            if (guard && last > left) {
                r.outcome = PendingOutcome::WouldMissDeadline;
                r.error = "last write " + std::to_string(last) + " ms, " + std::to_string(left) + " left";
                rep.results.push_back(r); keep.push_back(std::move(it)); continue;
            }
            const std::uint64_t start = now();
            bool ok = false;
            try { ok = it.write ? it.write(r.error) : true; }
            catch (const std::exception& e) { ok = false; r.error = std::string("threw: ") + e.what(); }
            catch (...) { ok = false; r.error = "threw an unknown exception"; }
            r.ms = now() - start;
            if (ok) { r.outcome = PendingOutcome::Saved; r.error.clear(); lastMs_[it.name] = r.ms; }
            else { r.outcome = PendingOutcome::Failed; keep.push_back(std::move(it)); }
            rep.results.push_back(r);
        }
        // Kept items go in front of anything requested while the writers ran (older requests first); a newer writer for the same name wins.
        for (auto k = keep.rbegin(); k != keep.rend(); ++k) {
            bool replaced = false;
            for (const auto& p : pending_) if (p.name == k->name) { replaced = true; break; }
            if (!replaced) pending_.insert(pending_.begin(), std::move(*k));
        }
        return rep;
    }

    std::vector<Item> pending_;
    std::map<std::string, std::uint64_t> lastMs_;
};

} // namespace okay::platform
