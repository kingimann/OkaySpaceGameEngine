#pragma once
// Game-side wiring of content delivery: read the optional configuration, run one sync at start-up, load the overlay. Docs:
// docs/release/content_delivery.md "In the game". OFF unless a content URL is configured: with no URL nothing here does anything (no folder is
// made, no request is sent, the overlay stays empty), so a game that does not use it behaves exactly as before.
//
// Configuration (all optional; the environment wins over the file, except keys: see below):
//   content.okayconfig  beside the game files, lines "key=value" ('#' starts a comment):
//       url=https://host/path/        where content.manifest lives (http, https, or file:///folder for a local test)
//       game=mygame                   the game id the manifest must carry
//       keys=<64 hex>[,<64 hex>]      ed25519 public keys the manifest must be signed by (rotation: two)
//       groups=hd,voice-fr            only these groups (empty = all)
//       budget-mb=512                 most megabytes of content this game keeps
//   environment: OKAY_CONTENT_URL, OKAY_CONTENT_GAME, OKAY_CONTENT_KEYS, OKAY_CONTENT_GROUPS, OKAY_CONTENT_BUDGET_MB,
//                OKAY_CONTENT_ALLOW_UNSIGNED=1 (developer switch: skips the signature; the log says so every time)
//   A key compiled in with -DOKAY_CONTENT_TRUSTED_KEYS=<hex> beats the file and the environment: a shipped game that has its key built in
//   cannot be pointed at another publisher by a text file.
// Header only, no engine code (validators live in GameContentValidators.hpp). StartGameContent runs on the caller's thread; LiveUpdates
// (the running game's part, at the end) runs its checks on one background thread of okay::thr and touches nothing the game reads.
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "ContentHttpTransport.hpp"
#include "ContentLiveConfig.hpp"
#include "ContentOverlay.hpp"
#include "ContentPolicy.hpp"
#include "ContentSync.hpp"
#include "OkayThreads.hpp"   // okay::thr: the background check (rule 21a: no <mutex> / <thread>)

#ifndef OKAY_CONTENT_TRUSTED_KEYS
#define OKAY_CONTENT_TRUSTED_KEYS ""
#endif

namespace okaycontent {

struct GameContentConfig {
    std::string url, game, keys;
    std::vector<std::string> groups;
    std::uint64_t budgetBytes = 0;
    bool allowUnsigned = false;
    // Live Updates in the running game (LiveUpdates below):
    ApplyWhen apply = ApplyWhen::NextLaunch;   ///< the game's own default when the publisher's manifest names none
    int checkMinutes = 10;                     ///< minutes between background checks while the game runs (0 = only once, at start)
    bool syncAtStart = false;                  ///< wait for one sync before the first scene (the old start-up behaviour)
    bool Enabled() const { return !url.empty(); }
};

/// The environment as a function, so tests can fake it. Returns "" for unset.
using EnvFn = std::function<std::string(const char*)>;
inline EnvFn RealEnv() { return [](const char* n) { const char* v = std::getenv(n); return v ? std::string(v) : std::string(); }; }

inline std::string Trim(const std::string& s) {
    const std::size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

inline std::vector<std::string> SplitGroups(const std::string& v) {
    std::vector<std::string> out;
    for (const std::string& g : detail::Split(v, ',')) if (!Trim(g).empty()) out.push_back(Trim(g));
    return out;
}

/// Read content.okayconfig text. Unknown keys and bad numbers are reported in `why` and make it return false (a typo should not quietly
/// turn the check off); `cfg` then holds what was understood so far.
inline bool ParseConfigText(const std::string& text, GameContentConfig& cfg, std::string* why = nullptr) {
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) { if (why) *why = "content.okayconfig line " + std::to_string(n) + ": expected key=value"; return false; }
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        if (k == "url") cfg.url = v;
        else if (k == "game") cfg.game = v;
        else if (k == "keys") cfg.keys = v;
        else if (k == "groups") cfg.groups = SplitGroups(v);
        else if (k == "apply") { ApplyWhen a; if (!ApplyWhenFromName(v, a)) { if (why) *why = "content.okayconfig: apply is not immediately, loading-screen, between-matches or next-launch"; return false; } cfg.apply = a; }
        else if (k == "check-minutes") { std::uint64_t m = 0; if (!detail::Digits(v, m, 100000)) { if (why) *why = "content.okayconfig: check-minutes is not a number"; return false; } cfg.checkMinutes = static_cast<int>(m); }
        else if (k == "sync-at-start") cfg.syncAtStart = (v == "1" || v == "true" || v == "yes" || v == "on");
        else if (k == "budget-mb") { std::uint64_t mb = 0; if (!detail::Digits(v, mb, 1u << 20)) { if (why) *why = "content.okayconfig: budget-mb is not a number"; return false; } cfg.budgetBytes = mb << 20; }
        else { if (why) *why = "content.okayconfig line " + std::to_string(n) + ": unknown key '" + k + "'"; return false; }
    }
    return true;
}

/// The content.okayconfig text for a configuration (Build Game writes it from the project's Live Updates settings; ParseConfigText
/// reads it back the same). Keys only, never a secret: the public key is public, the signing seed never leaves the publisher.
inline std::string WriteConfigText(const GameContentConfig& c) {
    std::string o = "# Live Updates (written by Build Game): where this game looks for signed content updates\n";
    if (!c.url.empty()) o += "url=" + c.url + "\n";
    if (!c.game.empty()) o += "game=" + c.game + "\n";
    if (!c.keys.empty()) o += "keys=" + c.keys + "\n";
    if (!c.groups.empty()) { o += "groups="; for (std::size_t i = 0; i < c.groups.size(); ++i) o += (i ? "," : "") + c.groups[i]; o += "\n"; }
    if (c.budgetBytes) o += "budget-mb=" + std::to_string(c.budgetBytes >> 20) + "\n";
    if (c.apply != ApplyWhen::GameDefault && c.apply != ApplyWhen::NextLaunch) o += std::string("apply=") + ApplyWhenName(c.apply) + "\n";
    if (c.checkMinutes != 10) o += "check-minutes=" + std::to_string(c.checkMinutes) + "\n";
    if (c.syncAtStart) o += "sync-at-start=1\n";
    return o;
}

/// Build the configuration: file text first, then the environment over it, then the compiled-in key over everything.
inline GameContentConfig ResolveConfig(const std::string& fileText, const EnvFn& env, std::string* why = nullptr) {
    GameContentConfig c;
    ParseConfigText(fileText, c, why);
    if (std::string v = env("OKAY_CONTENT_APPLY"); !v.empty()) { ApplyWhen a; if (ApplyWhenFromName(v, a)) c.apply = a; }
    if (std::string v = env("OKAY_CONTENT_CHECK_MINUTES"); !v.empty()) { std::uint64_t m = 0; if (detail::Digits(v, m, 100000)) c.checkMinutes = static_cast<int>(m); }
    if (std::string v = env("OKAY_CONTENT_URL"); !v.empty()) c.url = v;
    if (std::string v = env("OKAY_CONTENT_GAME"); !v.empty()) c.game = v;
    if (std::string v = env("OKAY_CONTENT_KEYS"); !v.empty()) c.keys = v;
    if (std::string v = env("OKAY_CONTENT_GROUPS"); !v.empty()) { c.groups = SplitGroups(v); }
    if (std::string v = env("OKAY_CONTENT_BUDGET_MB"); !v.empty()) { std::uint64_t mb = 0; if (detail::Digits(v, mb, 1u << 20)) c.budgetBytes = mb << 20; }
    c.allowUnsigned = env("OKAY_CONTENT_ALLOW_UNSIGNED") == "1";
    if (std::string(OKAY_CONTENT_TRUSTED_KEYS).size()) c.keys = OKAY_CONTENT_TRUSTED_KEYS;
    return c;
}

inline std::string SlurpFile(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct StartOutcome {
    bool enabled = false;          ///< a content URL was configured
    bool synced = false;           ///< the sync ran (it may have failed)
    SyncResult sync;
    bool overlayActive = false;    ///< downloaded files are now served ahead of the installed ones
    std::string line;              ///< one plain status line for the log / startup stack line
};

/// Start-up step. With no URL: returns at once, `enabled` false, nothing touched. With one: sync (blocking) into `contentRoot`, then load
/// the overlay from whatever is committed there (so a failed or offline sync still serves the last good content). `transport` may be
/// given (tests); otherwise one is made from the URL. `validate` is the script validator (GameContentValidators.hpp).
inline StartOutcome StartGameContent(const GameContentConfig& cfg, const std::string& contentRoot, const std::string& appVersion,
                                     std::function<std::string(const Entry&, const std::string&)> validate, std::function<void(int)> sleepMs,
                                     std::function<void(const std::string&)> log, Transport* transport = nullptr, Overlay* overlay = &Overlay::Global()) {
    StartOutcome o;
    if (!cfg.Enabled()) return o;
    o.enabled = true;
    auto say = [&](const std::string& s) { o.line = s; if (log) log(s); };
    if (cfg.game.empty()) { say("content: a content URL is set but no game id (game=...): skipped"); return o; }
    if (cfg.allowUnsigned) if (log) log("content: WARNING the signature check is OFF (OKAY_CONTENT_ALLOW_UNSIGNED=1)");
    std::unique_ptr<Transport> owned;
    if (!transport) {
        std::error_code ec;
        fs::create_directories(fs::u8path(contentRoot) / "scratch", ec);
        owned = MakeTransport(cfg.url, (fs::u8path(contentRoot) / "scratch").u8string());
        if (!owned) { say("content: the content URL is not a file://, http:// or https:// address: skipped"); return o; }
        transport = owned.get();
    }
    SyncConfig sc;
    sc.root = contentRoot; sc.game = cfg.game; sc.appVersion = appVersion; sc.trustedKeys = cfg.keys; sc.allowUnsigned = cfg.allowUnsigned;
    sc.groups = cfg.groups; sc.budgetBytes = cfg.budgetBytes; sc.validate = std::move(validate); sc.sleepMs = std::move(sleepMs); sc.log = log;
    o.sync = Sync(sc, *transport).Run();
    o.synced = true;
    std::string why;
    o.overlayActive = overlay && overlay->Load(contentRoot, cfg.game, cfg.keys, cfg.allowUnsigned, &why);
    std::string s = std::string("content: ") + (o.sync.status == Status::Updated ? "updated" : o.sync.status == Status::UpToDate ? "up to date" : "sync failed (" + std::string(ReasonName(o.sync.reason)) + ")");
    if (o.overlayActive) s += ", serving downloaded content version " + std::to_string(overlay->Version());
    else s += ", using the installed files only";
    if (o.sync.status == Status::Failed || o.sync.status == Status::Cancelled) s += ". " + o.sync.message;
    say(s);
    return o;
}

// ---- Live Updates in the running game ---------------------------------------------------------------------------------------------
// Design note: docs/design/live_updates.md "In the running game". The exported game owns one LiveUpdates (Global()):
//
//   Start      on the game thread, before content loads: the start-up guard (BeginLaunch: a version that keeps failing to start is
//              rolled back), a waiting version is applied (start-up is always a safe moment), optionally one blocking sync
//              (sync-at-start=1, the old behaviour), the overlay is loaded, the live config is read and handed to the game (Cvars),
//              and the first background check starts.
//   Tick       once per frame, between frames, on the game thread: picks up a finished background check, applies a waiting version
//              when its policy allows it now (Immediately; BetweenMatches once the game said a match ended), re-applies the live
//              config when a scheduled value starts or ends, marks the start good after a few seconds of play, starts the next check.
//   AtLoad     the game is loading a scene (the "loading screen" moment): AtLoadingScreen versions are applied here.
//   ApplyNow   the game says it is at a safe point (a script's live_update_apply_now between matches or on a menu).
//
// The background thread runs Sync with stageOnly and nothing else: it writes only trees/<n>.tmp, staging/ and staged.txt, which the
// game never reads, and it uses the Transport alone. The game thread never applies while a check runs (an apply asked for meanwhile
// waits for it), so the two never touch the same files. Scripts and graphs are validated at apply time on the game thread
// (Sync::ApplyStaged), because the engine's parsers are not made for other threads. Log lines from the thread are queued and written
// by Tick. Written for this project from the behaviour the owner asked for (2026-11-28); no outside code.

/// What an apply changed, for the game to reload what it can.
struct LiveApplied {
    bool applied = false;
    bool failed = false;          ///< an apply was tried and refused (the shown version did not change)
    std::uint64_t from = 0, to = 0;
    Delta delta;                  ///< files added / changed / removed between the two versions
    std::string message;
    bool Changed(Kind k) const {
        for (const Entry& e : delta.added) if (e.kind == k) return true;
        for (const Entry& e : delta.changed) if (e.kind == k) return true;
        return false;
    }
};

enum class LiveState { Off, UpToDate, Checking, Downloading, Ready, Offline, Failed };
inline const char* LiveStateName(LiveState s) {
    switch (s) {
        case LiveState::Off: return "off";
        case LiveState::UpToDate: return "up-to-date";
        case LiveState::Checking: return "checking";
        case LiveState::Downloading: return "downloading";
        case LiveState::Ready: return "ready";
        case LiveState::Offline: return "offline";
        case LiveState::Failed: return "failed";
    }
    return "off";
}

class LiveUpdates {
public:
    using ValidateFn = std::function<std::string(const Entry&, const std::string&)>;
    using LogFn = std::function<void(const std::string&)>;
    using SetFn = std::function<bool(const std::string& key, const std::string& value)>;

    struct Options {
        std::string contentRoot;          ///< the game's content folder (in its save folder)
        std::string installRoot;          ///< the installed game files (shipped live config fallback)
        std::string appVersion, gameVersion;
        ValidateFn validate;              ///< scripts and graphs, run on the game thread at apply time
        LogFn log;                        ///< game thread only
        SetFn applyConfig;                ///< hands each live config value to the game (the Cvar registry); may be empty
        std::function<void(int)> sleepMs; ///< the background thread's wait between retries (thread-safe); empty = no wait
        std::unique_ptr<Transport> transport;   ///< the storage provider; null = made from the configured address
        Overlay* overlay = &Overlay::Global();
        LiveConfig* liveConfig = &LiveConfig::Global();
        float goodAfterSeconds = 5.0f;    ///< play time after which this start counts as good (MarkLaunchGood)
        bool backgroundChecks = true;     ///< false: no checks while running (a dedicated server takes updates at start: syncAtStart)
        int maxFailedStarts = 2;
    };

    LiveUpdates() : m_mu(okay::thr::CreateMutex()) {}
    ~LiveUpdates() {   // at program exit: join a running check, but write nothing (the game's log may be gone already)
        if (m_thread) { okay::thr::AtomicSet(&m_cancel, 1); okay::thr::WaitThread(m_thread, nullptr); m_thread = nullptr; }
        okay::thr::DestroyMutex(m_mu);
    }
    LiveUpdates(const LiveUpdates&) = delete;
    LiveUpdates& operator=(const LiveUpdates&) = delete;

    bool Enabled() const { return m_enabled; }

    /// Start-up (game thread, before content is loaded). With no content address configured nothing happens and every other call is
    /// a no-op: the game behaves exactly as without Live Updates.
    StartOutcome Start(const GameContentConfig& cfg, Options opt, std::uint64_t nowUnix) {
        Stop();
        StartOutcome o;
        m_cfg = cfg;
        m_opt = std::move(opt);
        m_enabled = false;
        if (!cfg.Enabled()) return o;
        o.enabled = true;
        if (cfg.game.empty()) { o.line = "content: a content address is set but no game id (game=...): Live Updates off"; Log(o.line); return o; }
        if (cfg.allowUnsigned) Log("content: WARNING the signature check is OFF (OKAY_CONTENT_ALLOW_UNSIGNED=1)");
        if (!m_opt.transport) {
            std::error_code ec;
            fs::create_directories(fs::u8path(m_opt.contentRoot) / "scratch", ec);
            m_opt.transport = MakeTransport(cfg.url, (fs::u8path(m_opt.contentRoot) / "scratch").u8string());
            if (!m_opt.transport) { o.line = "content: the content address is not a file://, http:// or https:// address: Live Updates off"; Log(o.line); return o; }
        }
        m_enabled = true;
        const StorePaths sp{m_opt.contentRoot};
        // 1. the start-up guard on the version that is visible now
        const LaunchCheck lc = BeginLaunch(sp, m_opt.maxFailedStarts);
        if (!lc.message.empty()) Log(lc.message);
        std::uint64_t before = lc.version;
        // 2. a version downloaded last time: start-up is always a safe moment
        if (HasStaged()) {
            const SyncResult r = Sync(MakeSyncConfig(false), *m_opt.transport).ApplyStaged(/*checkHashes=*/true);
            if (r.status == Status::Updated) Log("content: applied the waiting version " + std::to_string(r.version) + " at start-up");
            else Log("content: the waiting version was not applied: " + r.message);
        }
        // 3. optional: wait for one sync now (the old start-up behaviour)
        if (cfg.syncAtStart) {
            o.sync = Sync(MakeSyncConfig(false), *m_opt.transport).Run();
            o.synced = true;
        }
        Commit c;
        const std::uint64_t now = ReadCommit(sp, c) ? c.version : 0;
        if (now != before) BeginLaunch(sp, m_opt.maxFailedStarts);   // count this start for the version it really runs
        // 4. show it
        LoadVisible(nowUnix, &o);
        std::string line = "content: ";
        line += o.overlayActive ? "showing downloaded content version " + std::to_string(m_opt.overlay->Version()) : std::string("using the installed files");
        if (o.synced) line += o.sync.status == Status::Failed ? " (start-up sync failed: " + o.sync.message + ")" : " (" + o.sync.message + ")";
        if (m_opt.backgroundChecks) line += "; checking for updates in the background";
        o.line = line;
        Log(line);
        // 5. the first background check, at once
        m_nextCheck = 0.0f;
        m_state = LiveState::UpToDate;
        return o;
    }

    /// Once per frame, between frames (game thread). `dt` = seconds since the last call, `now` = what the game is doing, `nowUnix` =
    /// the wall clock (live config schedules). Returns what an apply changed (applied false when nothing was applied).
    LiveApplied Tick(float dt, std::uint64_t nowUnix) {
        LiveApplied out;
        if (!m_enabled) return out;
        FlushLog();
        if (m_thread && okay::thr::AtomicGet(&m_done)) FinishCheck();
        if (!m_goodMarked) {
            m_playSeconds += dt;
            if (m_playSeconds >= m_opt.goodAfterSeconds) { MarkLaunchGood(StorePaths{m_opt.contentRoot}); m_goodMarked = true; }
        }
        if (!m_thread && m_staged) {
            GameMoment m; m.inMatch = m_inMatch;
            const bool want = m_applyRequested || (Policy() == ApplyWhen::Immediately) || (Policy() == ApplyWhen::BetweenMatches && m_matchKnown && !m_inMatch);
            if (want) {
                if (m_applyRequested) { m.inMatch = false; m.loadingScreen = true; }
                m_applyRequested = false;
                out = ApplyIfAllowed(m, nowUnix);
            }
        }
        if (nowUnix >= m_nextConfigChange) ApplyConfig(nowUnix);
        if (!m_thread && m_opt.backgroundChecks) {
            m_nextCheck -= dt;
            if (m_nextCheck <= 0.0f && (m_checks == 0 || m_cfg.checkMinutes > 0 || m_forceCheck)) StartCheck();
        }
        return out;
    }

    /// A scene is about to load: the "loading screen" moment (game thread).
    LiveApplied AtLoad(std::uint64_t nowUnix) {
        if (!m_enabled || m_thread || !m_staged) return LiveApplied();
        GameMoment m; m.loadingScreen = true; m.inMatch = m_inMatch;
        return ApplyIfAllowed(m, nowUnix);
    }

    /// The game is at a safe point (between matches, a menu). Applies a waiting version unless it was published for the next start.
    /// While a check is still running the apply is remembered and done by the Tick after it. True when applied now.
    bool ApplyNow(std::uint64_t nowUnix, LiveApplied* out = nullptr) {
        if (!m_enabled || !m_staged) return false;
        if (m_thread) { m_applyRequested = true; return false; }
        GameMoment m; m.loadingScreen = true;
        LiveApplied a = ApplyIfAllowed(m, nowUnix);
        if (out) *out = a;
        return a.applied;
    }

    /// This start went well (a program with no frame loop, such as a dedicated server, says so when it ends cleanly).
    void MarkGood() { if (m_enabled && !m_goodMarked) { MarkLaunchGood(StorePaths{m_opt.contentRoot}); m_goodMarked = true; } }

    void CheckNow() { if (m_enabled) { m_nextCheck = 0.0f; m_forceCheck = true; } }
    void SetInMatch(bool playing) { m_inMatch = playing; m_matchKnown = true; }

    LiveState State() const { return m_enabled ? m_state : LiveState::Off; }
    float Progress() const {
        const int p = okay::thr::AtomicGet(&m_progress);
        return m_thread ? static_cast<float>(p) / 1000.0f : 1.0f;
    }
    std::uint64_t Version() const { return m_opt.overlay && m_opt.overlay->Active() ? m_opt.overlay->Version() : 0; }
    std::uint64_t PendingVersion() const { return m_staged ? m_stagedVersion : 0; }
    ApplyWhen Policy() const { return DecideApply(m_stagedApply, m_cfg.apply, true, GameMoment()).policy; }
    const std::string& Message() const { return m_message; }
    bool Checking() const { return m_thread != nullptr; }
    /// The file to open for a game file name: the shown content version first, else the installed files.
    std::string Resolve(const std::string& rel) const {
        if (m_opt.overlay) { const std::string d = m_opt.overlay->Find(rel); if (!d.empty()) return d; }
        return m_opt.installRoot + rel;
    }

    /// The game file name ("levels/a.okayscene") of a path the game opened from the shown content version or the installed files, or
    /// "" when it is neither. The game maps paths back with it before an apply and resolves them again after.
    std::string NameOf(const std::string& path) const {
        auto gen = [](std::string x) { for (char& ch : x) if (ch == '\\') ch = '/'; return x; };
        const std::string p = gen(path);
        auto under = [&](std::string root) {
            root = gen(root);
            if (root.empty()) return std::string();
            if (root.back() != '/') root += '/';
            return p.compare(0, root.size(), root) == 0 ? p.substr(root.size()) : std::string();
        };
        if (m_opt.overlay && m_opt.overlay->Active()) { const std::string r = under(m_opt.overlay->TreeDir()); if (!r.empty()) return r; }
        return under(m_opt.installRoot);
    }
    /// Hand the live config to the game again now (the game calls it once its settings are registered).
    void ApplyConfigNow(std::uint64_t nowUnix) { if (m_enabled) ApplyConfig(nowUnix); }

    /// Stop a running check and wait for it (game exit, tests).
    void Stop() {
        if (m_thread) { okay::thr::AtomicSet(&m_cancel, 1); okay::thr::WaitThread(m_thread, nullptr); m_thread = nullptr; okay::thr::AtomicSet(&m_cancel, 0); }
        FlushLog();
    }
    /// Tests: wait until the running check is done, then take its result (as the next Tick would).
    void WaitForCheck() { if (m_thread) { okay::thr::WaitThread(m_thread, nullptr); m_thread = nullptr; TakeResult(); } FlushLog(); }

    static LiveUpdates& Global() { static LiveUpdates g; return g; }

private:
    GameContentConfig m_cfg;
    Options m_opt;
    bool m_enabled = false;
    LiveState m_state = LiveState::Off;
    std::string m_message;
    // the background check
    okay::thr::Thread* m_thread = nullptr;
    okay::thr::Mutex* m_mu = nullptr;
    okay::thr::AtomicInt m_done, m_cancel;
    mutable okay::thr::AtomicInt m_progress;
    SyncResult m_result;                 // written by the thread before m_done, read by the game thread after
    std::vector<std::string> m_logQueue; // under m_mu
    int m_checks = 0;
    float m_nextCheck = 0.0f;
    bool m_forceCheck = false;
    // a waiting version
    bool m_staged = false, m_stagedHere = false;
    std::uint64_t m_stagedVersion = 0;
    ApplyWhen m_stagedApply = ApplyWhen::GameDefault;
    bool m_applyRequested = false;
    bool m_inMatch = false, m_matchKnown = false;
    // start-up guard and live config
    float m_playSeconds = 0.0f;
    bool m_goodMarked = false;
    std::uint64_t m_nextConfigChange = kLiveOpen;

    void Log(const std::string& s) { m_message = s; if (m_opt.log) m_opt.log(s); }
    void QueueLog(const std::string& s) { okay::thr::LockMutex(m_mu); m_logQueue.push_back(s); okay::thr::UnlockMutex(m_mu); }
    void FlushLog() {
        std::vector<std::string> lines;
        okay::thr::LockMutex(m_mu); lines.swap(m_logQueue); okay::thr::UnlockMutex(m_mu);
        for (const std::string& l : lines) if (m_opt.log) m_opt.log(l);
    }

    SyncConfig MakeSyncConfig(bool background) {
        SyncConfig sc;
        sc.root = m_opt.contentRoot; sc.game = m_cfg.game; sc.appVersion = m_opt.appVersion; sc.gameVersion = m_opt.gameVersion;
        sc.trustedKeys = m_cfg.keys; sc.allowUnsigned = m_cfg.allowUnsigned; sc.groups = m_cfg.groups; sc.budgetBytes = m_cfg.budgetBytes;
        if (background) {
            sc.stageOnly = true;
            // no validator here: it runs at apply time on the game thread (see the note above)
            sc.progress = [this](const okaycontent::Progress& p) {
                if (p.phase == Phase::Downloading && p.bytesTotal) okay::thr::AtomicSet(&m_progress, static_cast<int>(p.bytesDone * 1000 / p.bytesTotal));
                return okay::thr::AtomicGet(&m_cancel) == 0;
            };
            auto sleep = m_opt.sleepMs;
            sc.sleepMs = [this, sleep](int ms) {   // waits in small steps so a game that quits does not wait for a retry
                for (int left = ms; left > 0 && sleep && okay::thr::AtomicGet(&m_cancel) == 0; left -= 50) sleep(left < 50 ? left : 50);
            };
            sc.log = [this](const std::string& l) { QueueLog(l); };
        } else {
            sc.validate = m_opt.validate;
            sc.sleepMs = m_opt.sleepMs;
            sc.log = m_opt.log;
        }
        return sc;
    }

    bool HasStaged() const {
        std::string g, sha; std::uint64_t v = 0;
        return Sync::ReadStaged(StorePaths{m_opt.contentRoot}, g, v, sha) && g == m_cfg.game;
    }

    static int ThreadMain(void* p) {
        LiveUpdates* self = static_cast<LiveUpdates*>(p);
        SyncConfig sc = self->MakeSyncConfig(true);
        SyncResult r = Sync(sc, *self->m_opt.transport).Run();
        self->m_result = r;
        okay::thr::AtomicSet(&self->m_done, 1);
        return 0;
    }

    void StartCheck() {
        ++m_checks;
        m_forceCheck = false;
        m_nextCheck = static_cast<float>(m_cfg.checkMinutes) * 60.0f;
        okay::thr::AtomicSet(&m_done, 0);
        okay::thr::AtomicSet(&m_progress, 0);
        m_thread = okay::thr::CreateThread(&LiveUpdates::ThreadMain, "live-updates", this);
        if (!m_thread) { Log("content: could not start the background check"); return; }
        m_state = LiveState::Checking;
    }

    void FinishCheck() { okay::thr::WaitThread(m_thread, nullptr); m_thread = nullptr; TakeResult(); }

    void TakeResult() {
        const SyncResult& r = m_result;
        FlushLog();
        if (r.status == Status::Staged) {
            std::string g, sha; std::uint64_t v = 0;
            const StorePaths sp{m_opt.contentRoot};
            if (Sync::ReadStaged(sp, g, v, sha)) {
                std::string text; Manifest m;
                m_stagedApply = (detail::ReadAll(sp.StagedManifest(v), text, 4u << 20) && Parse(text, m)) ? m.apply : ApplyWhen::GameDefault;
                m_staged = true; m_stagedHere = true; m_stagedVersion = v;
                m_state = LiveState::Ready;
                Log("content: version " + std::to_string(v) + " is downloaded and checked; it applies " + WhenWords(Policy()));
                return;
            }
            m_state = LiveState::Failed;
            Log("content: the downloaded version could not be read back");
            return;
        }
        if (r.status == Status::UpToDate) { m_state = m_staged ? LiveState::Ready : LiveState::UpToDate; m_message = r.message; return; }
        m_state = m_staged ? LiveState::Ready : (r.reason == Reason::Network ? LiveState::Offline : LiveState::Failed);
        Log("content: " + std::string(r.reason == Reason::Network ? "offline, keeping version " : "update not taken, keeping version ") +
            std::to_string(Version()) + ": " + r.message);
    }

    static std::string WhenWords(ApplyWhen a) {
        switch (a) {
            case ApplyWhen::Immediately: return "now";
            case ApplyWhen::AtLoadingScreen: return "at the next scene load";
            case ApplyWhen::BetweenMatches: return "between matches";
            default: return "at the next start of the game";
        }
    }

    LiveApplied ApplyIfAllowed(const GameMoment& m, std::uint64_t nowUnix) {
        LiveApplied a;
        const ApplyDecision d = DecideApply(m_stagedApply, m_cfg.apply, m_staged, m);
        if (!d.applyNow) { a.message = d.reason; return a; }
        const StorePaths sp{m_opt.contentRoot};
        Commit c;
        Manifest oldMan;
        const bool haveOld = ReadCommit(sp, c) && ReadCommittedManifest(sp, c, oldMan);
        const SyncResult r = Sync(MakeSyncConfig(false), *m_opt.transport).ApplyStaged(/*checkHashes=*/!m_stagedHere);
        m_staged = false; m_stagedHere = false;
        if (r.status != Status::Updated) {
            a.failed = true;
            a.message = "content: version " + std::to_string(m_stagedVersion) + " was not applied: " + r.message;
            m_state = LiveState::Failed;
            Log(a.message);
            return a;
        }
        a.from = haveOld ? c.version : 0;
        a.to = r.version;
        Commit nc; Manifest newMan;
        if (ReadCommit(sp, nc)) ReadCommittedManifest(sp, nc, newMan);
        a.delta = Diff(haveOld ? oldMan : Manifest(), newMan);
        a.applied = true;
        BeginLaunch(sp, m_opt.maxFailedStarts);   // a crash right after counts against the new version
        m_playSeconds = 0.0f; m_goodMarked = false;
        LoadVisible(nowUnix, nullptr);
        m_state = LiveState::UpToDate;
        a.message = "content: applied version " + std::to_string(a.to) + " (" + d.reason + "): " + std::to_string(a.delta.added.size()) + " added, " +
                    std::to_string(a.delta.changed.size()) + " changed, " + std::to_string(a.delta.removed.size()) + " removed";
        Log(a.message);
        return a;
    }

    // Load the overlay and the live config from the committed version (game thread).
    void LoadVisible(std::uint64_t nowUnix, StartOutcome* o) {
        std::string why;
        const bool ok = m_opt.overlay && m_opt.overlay->Load(m_opt.contentRoot, m_cfg.game, m_cfg.keys, m_cfg.allowUnsigned, &why);
        if (o) o->overlayActive = ok;
        if (m_opt.liveConfig) {
            // every config file of the shown version (path order), plus a live/game.okaylive shipped with the game
            std::vector<std::string> names;
            Commit c; Manifest m;
            const StorePaths sp{m_opt.contentRoot};
            if (ok && ReadCommit(sp, c) && ReadCommittedManifest(sp, c, m)) for (const Entry& e : m.entries) if (e.kind == Kind::Config) names.push_back(e.path);
            if (std::find(names.begin(), names.end(), "live/game.okaylive") == names.end()) names.push_back("live/game.okaylive");
            std::string all;
            for (const std::string& n : names) {
                const std::string path = m_opt.overlay ? m_opt.overlay->Resolve(n, m_opt.installRoot) : std::string();
                std::string text;
                if (path.empty() || !detail::ReadAll(detail::P(path), text, 1u << 20)) continue;
                if (all.empty()) all = text;
                else { const std::size_t nl = text.find('\n'); if (nl != std::string::npos) all += text.substr(nl + 1); }
            }
            std::string bad;
            if (all.empty()) m_opt.liveConfig->Clear();
            else if (!m_opt.liveConfig->Parse(all, &bad)) Log("content: the live config was not used: " + bad);
            ApplyConfig(nowUnix);
        }
    }

    void ApplyConfig(std::uint64_t nowUnix) {
        if (!m_opt.liveConfig) { m_nextConfigChange = kLiveOpen; return; }
        if (m_opt.applyConfig) m_opt.liveConfig->ApplyTo(nowUnix, m_opt.applyConfig);
        m_nextConfigChange = m_opt.liveConfig->NextChange(nowUnix);
    }
};

}  // namespace okaycontent
