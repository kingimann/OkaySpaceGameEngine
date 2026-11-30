#pragma once
// OkayLive per-viewer table: viewer -> the game's own data, with join, leave after an idle time, and a maximum count.
// Plan: docs/engine/okaylive_plan.md 4.4 and 4.6. Written for this engine from that plan (no outside source).
//
// Privacy: the table lives in memory for the session only; nothing here writes a file. Each viewer gets a session handle
// (1, 2, 3 ...) that game code uses instead of the platform's user id. The key (platform + user id) stays inside.
#include "okay/Stream/StreamCommands.hpp"
#include "okay/Stream/StreamEvents.hpp"
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay::stream {

struct ViewerEntry {
    std::uint32_t handle = 0;          // session handle: what game code holds
    std::string key;                   // "<platform>:<user id>" (internal)
    std::string displayName;           // already made safe (SafeDisplayName)
    Platform platform = Platform::Simulator;
    Roles roles = RoleNone;
    double firstSeen = 0.0, lastSeen = 0.0;
    std::uint64_t messages = 0;
    std::map<std::string, std::string> data;   // the game's own key/value data for this viewer
    std::int64_t object = 0;                   // the game object the game gave this viewer (0 = none)
    ViewerCommandState commands;               // cooldowns and rate counters (go when the viewer leaves)
};

class ViewerTable {
public:
    static std::string KeyOf(Platform p, const std::string& userId);

    /// Marks the viewer as seen at `now` (adds them if new; updates name and roles). Returns the entry and sets `joined`
    /// when they were new. When the table is full, the viewer idle the longest leaves first (their handle goes to
    /// `evicted`, if given). Returns nullptr only when maxViewers is 0.
    ViewerEntry* Touch(Platform p, const Viewer& v, const std::string& safeName, double now, bool& joined,
                       std::vector<ViewerEntry>* evicted = nullptr);
    ViewerEntry* Find(const std::string& key);
    ViewerEntry* FindHandle(std::uint32_t handle);
    const ViewerEntry* FindHandle(std::uint32_t handle) const;
    /// Removes every viewer not seen for idleTimeout seconds and returns them (oldest first). idleTimeout <= 0: none.
    std::vector<ViewerEntry> ExpireIdle(double now, double idleTimeout);
    bool Remove(std::uint32_t handle, ViewerEntry* removed = nullptr);
    /// Everyone leaves (a moderator's "clear all viewers"). Handles are not reused.
    std::vector<ViewerEntry> Clear();
    std::size_t Size() const { return m_byKey.size(); }
    /// Handles of everyone here, in join order.
    std::vector<std::uint32_t> Handles() const;

    std::size_t maxViewers = 5000;

private:
    std::unordered_map<std::string, ViewerEntry> m_byKey;
    std::unordered_map<std::uint32_t, std::string> m_keyOfHandle;
    std::set<std::pair<double, std::uint32_t>> m_byIdle;   // (lastSeen, handle): who has been idle longest, first
    std::uint32_t m_nextHandle = 1;
    ViewerEntry TakeOut(const std::string& key);
};

} // namespace okay::stream
