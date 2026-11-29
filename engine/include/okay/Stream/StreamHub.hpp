#pragma once
// OkayLive hub: owns the providers, merges their events, runs de-dup, moderation, the viewer table and the command
// parser, and hands plain engine events to listeners. Plan: docs/engine/okaylive_plan.md 4.1 to 4.6.
// Written for this engine from that plan (no outside source).
//
// The dispatch follows the same shape as NetworkManager's named events (engine/src/Net/NetworkManagerEvents.cpp):
// listeners are copied before a call (a handler may add or remove listeners), and every event has one hook name
// ("chat", "command:jump", "follow" ...). Round 3 adds one listener that forwards each event to the scene's scripts:
// visual scripts get the entry VisualEntryName(hook) ("OnStreamEvent:command_jump"), OkayScript gets the function
// ScriptFunctionName(hook) ("live_event:command:jump", what live.on("command:jump", fn) registers). Nothing here knows
// about scenes, scripts, the renderer or the editor.
//
// Order of events from one Poll: providers in the order they were added; each provider's events in its order; for one
// chat message: "leave" (a viewer pushed out by a full table), "join" (a new viewer), "chat", then "command:<name>".
// After every provider: "leave" for viewers idle longer than idleTimeout.
//
// Privacy (plan 4.6, defaults): game code gets display names and session handles only (userId is empty unless
// exposeUserIds); nothing is saved (this round has no save at all; persistViewers is the creator's opt-in for a later
// round); nothing is logged: the hub writes no log lines, and the drop log holds display names in memory only.
#include "okay/Stream/StreamCommands.hpp"
#include "okay/Stream/StreamEvents.hpp"
#include "okay/Stream/StreamModeration.hpp"
#include "okay/Stream/StreamProvider.hpp"
#include "okay/Stream/ViewerTable.hpp"
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace okay::stream {

/// One event for game code. Plain values only.
struct EngineEvent {
    std::string name;            // chat, command, follow, sub, cheer, redeem, raid, join, leave, status, paused, resumed
    std::string command;         // for "command": the command's own name (an alias is turned into it)
    std::string viewer;          // display name, safe for drawing as plain text
    std::uint32_t viewerHandle = 0;
    std::string userId;          // empty unless HubOptions::exposeUserIds
    Platform platform = Platform::Simulator;
    Roles roles = RoleNone;
    std::string text;            // chat text (hiddenText when hidden), sub or cheer message, redemption input, status reason
    std::vector<std::string> args;   // command arguments
    std::int64_t amount = 0;     // bits (or cents), sub months, raid viewers, reward cost, gift count
    int tier = 0;                // sub tier
    std::string extra;           // reward title, cheer currency, status state name, provider name for status
    bool hidden = false;         // the text held a banned word and is shown as hiddenText
    double when = 0.0;

    /// "command:<command>" for commands, else name. The one name listeners and scripts use.
    std::string Hook() const { return name == "command" ? "command:" + command : name; }
};

/// Visual-script entry for a hook: "OnStreamEvent:" + the hook with spaces, ':' and '/' made '_' (the OnNetworkEvent rule).
std::string VisualEntryName(const std::string& hook);
/// OkayScript function for a hook: "live_event:" + hook (live.on("<hook>", fn), as net.on uses "net_event:").
std::string ScriptFunctionName(const std::string& hook);

enum class DropReason : std::uint8_t {
    Duplicate, Ignored, BannedWord, NotPermitted, GlobalCap, ViewerRateLimit, Cooldown, ViewerCooldown, Paused, Count
};
const char* DropReasonName(DropReason r);

/// What the hub dropped, for the editor's test panel (memory only, the last kMaxDropLog).
struct DropRecord {
    double when = 0.0;
    std::string viewer;   // display name
    std::string what;     // the command name, or the event kind
    DropReason reason = DropReason::Duplicate;
};

struct HubOptions {
    ParseOptions parse;
    std::size_t maxMessageBytes = 500;   // chat text is cut to this (Twitch's own limit is 500 characters)
    std::size_t maxNameCodePoints = 25;
    double idleTimeout = 300.0;          // seconds without a message before a viewer "leaves" (0 = never)
    std::size_t maxViewers = 5000;       // a full table pushes out the viewer idle the longest
    std::size_t dedupWindow = 4096;      // remembered event ids
    bool exposeUserIds = false;          // privacy: off = game code never sees platform user ids
    bool persistViewers = false;         // privacy: saving viewers is the creator's opt-in; nothing saves in this round
    bool repliesEnabled = false;         // chat replies are off by default (plan 3.5)
    double replyInterval = 5.0;          // at most one reply per this many seconds
    // Built-in commands for moderators and the broadcaster (empty name = off).
    std::string pauseCommand = "okaypause";      // other viewers' commands are dropped until resumed
    std::string resumeCommand = "okayresume";
    std::string clearCommand = "okayclear";      // every viewer leaves
};

class StreamHub {
public:
    using Handler = std::function<void(const EngineEvent&)>;
    static constexpr std::size_t kMaxDropLog = 200;

    explicit StreamHub(HubOptions opt = {});

    // ---- providers ----
    StreamProvider& AddProvider(std::unique_ptr<StreamProvider> p);
    std::size_t ProviderCount() const { return m_providers.size(); }
    StreamProvider* Provider(std::size_t i) { return i < m_providers.size() ? m_providers[i].get() : nullptr; }
    void ConnectAll(const ProviderSettings& s, double now);
    void DisconnectAll(double now);

    // ---- once a frame ----
    /// Reads every provider, handles their events and returns how many engine events went out.
    std::size_t Poll(double now);
    /// Handles one event as if a provider had delivered it (live.fake_chat, tests). Returns engine events sent.
    std::size_t Feed(const StreamEvent& ev, double now);

    // ---- listeners (the dispatcher seam) ----
    /// Calls `fn` for every event whose Hook() is `hook`; "*" listens to everything. Returns an id for Off.
    int On(const std::string& hook, Handler fn);
    void Off(int id);
    std::size_t ListenerCount() const { return m_listeners.size(); }

    // ---- chat replies (off by default, rate capped) ----
    bool Reply(const std::string& text, double now);

    // ---- parts ----
    HubOptions& Options() { return m_opt; }
    CommandBook& Commands() { return m_commands; }
    ModerationFilter& Moderation() { return m_moderation; }
    ViewerTable& Viewers() { return m_viewers; }
    bool Paused() const { return m_paused; }
    void SetPaused(bool paused, double now);
    void ClearViewers(double now);

    // ---- looking at it ----
    const std::deque<DropRecord>& DropLog() const { return m_dropLog; }
    std::uint64_t DropCount(DropReason r) const { return m_dropCounts[(int)r]; }
    std::uint64_t EventsIn() const { return m_eventsIn; }
    std::uint64_t EventsOut() const { return m_eventsOut; }
    /// The last status each provider reported, by provider name (empty when none yet).
    const Status* LastStatus(const std::string& provider) const;

private:
    struct Listener { int id; std::string hook; Handler fn; };
    std::size_t Handle(const StreamEvent& ev, double now, const std::string& source);
    void Emit(EngineEvent&& e);
    void EmitLeave(const ViewerEntry& v, double now);
    void Drop(DropReason r, const std::string& viewer, const std::string& what, double now);
    bool SeenBefore(const std::string& eventId);
    bool BuiltIn(const ParsedCommand& cmd, Roles roles, double now);
    EngineEvent Base(const char* name, const ViewerEntry* v, const StreamEvent& ev) const;

    HubOptions m_opt;
    std::vector<std::unique_ptr<StreamProvider>> m_providers;
    std::vector<StreamEvent> m_scratch;
    std::vector<Listener> m_listeners;
    int m_nextListener = 1;
    CommandBook m_commands;
    ModerationFilter m_moderation;
    ViewerTable m_viewers;
    std::unordered_set<std::string> m_seen;
    std::deque<std::string> m_seenOrder;
    std::deque<DropRecord> m_dropLog;
    std::uint64_t m_dropCounts[(int)DropReason::Count] = {};
    std::vector<Status> m_status;
    std::uint64_t m_eventsIn = 0, m_eventsOut = 0;
    bool m_paused = false;
    double m_lastReply = -1e300;
};

} // namespace okay::stream
