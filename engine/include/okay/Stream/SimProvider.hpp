#pragma once
// OkayLive simulator: every stream event with no account and no network. Plan: docs/engine/okaylive_plan.md 4.2.
// Written for this engine from that plan (no outside source). Random crowds use the engine's okay::Rng (PCG32), so a
// seed gives the same crowd on every computer.
//
// Three ways to feed it, all on the caller's clock:
//   sim.Chat("bob", "!jump");                      // now (delivered by the next Poll)
//   sim.Schedule(2.5, MakeFollow(...));            // at a time
//   sim.LoadScript("0 chat bob !join\n1 crowd 50 10 2 !jump|!join\n", startAt);
//
// Script lines (one event per line, '#' starts a comment, times in seconds from startAt):
//   <t> chat <viewer> <text...>          <t> follow <viewer>          <t> sub <viewer> [tier] [months]
//   <t> gift <viewer> <count> [tier]     <t> cheer <viewer> <bits> [text...]
//   <t> redeem <viewer> <reward> [cost] [input...]     (reward: one word; '_' shows as a space in the title)
//   <t> raid <viewer> <viewers>          <t> status <connecting|connected|reconnecting|disconnected|error> [reason...]
//   <t> crowd <viewers> <seconds> <messages per second> <text|text|...>
// A viewer is a name with optional roles: bob, carol[mod], dave[sub,vip], erin[broadcaster].
#include "okay/Core/Rng.hpp"
#include "okay/Stream/StreamProvider.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::stream {

/// A random burst of viewers (the editor's "crowd" slider, a script's crowd line).
struct CrowdSpec {
    int viewers = 10;                  // distinct viewers, named viewer1, viewer2, ... (numbering continues across crowds)
    double start = 0.0;                // seconds on the caller's clock
    double duration = 10.0;            // messages fall at random times in [start, start + duration)
    double messagesPerSecond = 2.0;    // in total, for the whole crowd
    std::vector<std::string> texts;    // each message is one of these, picked at random (empty: "hello")
    double subscriberShare = 0.2;      // share of crowd viewers with the subscriber badge
};

class SimProvider final : public StreamProvider {
public:
    /// Most events a simulator holds waiting; more are dropped and counted (DroppedOverCap).
    static constexpr std::size_t kMaxQueued = 1u << 20;
    /// Replies kept for Sent(); older ones are forgotten.
    static constexpr std::size_t kMaxSentKept = 256;

    explicit SimProvider(std::uint64_t seed = 1, std::string channel = "sim");

    const char* Name() const override { return "simulator"; }
    Platform GetPlatform() const override { return Platform::Simulator; }
    ProviderCaps Capabilities() const override;
    bool Connect(const ProviderSettings& settings, double now) override;
    void Disconnect(double now) override;
    bool IsConnected() const override { return m_connected; }
    std::size_t Poll(double now, std::vector<StreamEvent>& out) override;
    bool Send(const std::string& text, double now) override;

    // ---- feeding events ----
    /// Queues `ev` for time `at` (its `when` is set to `at`; its platform, channel and a de-dup id are filled in when
    /// empty). Events due at the same time come out in the order they were scheduled.
    void Schedule(double at, StreamEvent ev);
    /// Delivered by the next Poll, stamped with that Poll's time.
    void Push(StreamEvent ev) { Schedule(kNow, std::move(ev)); }
    void Chat(const std::string& viewer, const std::string& text, Roles roles = RoleNone);
    void Follow(const std::string& viewer);
    void Subscribe(const std::string& viewer, int tier = 1, int months = 1);
    void Cheer(const std::string& viewer, std::int64_t bits, const std::string& text = {});
    void Redeem(const std::string& viewer, const std::string& rewardTitle, std::int64_t cost, const std::string& input = {});
    void RaidFrom(const std::string& viewer, std::int64_t viewers);
    /// A link problem and recovery, for testing status displays: Error at `at`, Reconnecting, then Connected after `downFor`.
    void SimulateDrop(double at, double downFor, const std::string& reason = "simulated drop");
    /// Schedules a random crowd. Returns how many messages it queued.
    std::size_t AddCrowd(const CrowdSpec& spec);
    /// Parses a script (format above) and queues every line, or nothing: on an error returns false and sets `error`
    /// to "line N: what is wrong".
    bool LoadScript(const std::string& text, double startAt, std::string* error = nullptr);
    void ClearQueue();

    /// A simulator viewer for a name with roles ("carol" -> id "sim:carol"). The same name is always the same viewer.
    static Viewer MakeViewer(const std::string& name, Roles roles = RoleNone);

    // ---- looking at it ----
    std::uint64_t Seed() const { return m_seed; }
    std::size_t Queued() const { return m_queue.size(); }
    std::size_t DroppedOverCap() const { return m_droppedOverCap; }
    struct SentReply { double when; std::string text; };
    const std::vector<SentReply>& Sent() const { return m_sent; }

private:
    static constexpr double kNow = -1e300;   // "at the next Poll"
    struct Item { double at; std::uint64_t seq; StreamEvent ev; };
    void PushItem(double at, StreamEvent&& ev);

    std::uint64_t m_seed;
    okay::Rng m_rng;
    std::string m_channel;
    bool m_connected = false;
    std::vector<Item> m_queue;            // a min-heap on (at, seq)
    std::vector<StreamEvent> m_statusOut; // status changes from Connect/Disconnect, delivered first by the next Poll
    std::uint64_t m_seq = 0;
    std::uint64_t m_nextId = 1;
    int m_nextCrowdViewer = 1;
    std::size_t m_droppedOverCap = 0;
    std::vector<SentReply> m_sent;
};

} // namespace okay::stream
