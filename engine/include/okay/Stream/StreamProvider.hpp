#pragma once
// OkayLive: the interface each stream platform implements. Plan: docs/engine/okaylive_plan.md, section 4.1.
// Written for this engine from that plan (no outside source).
//
// A provider is read once a frame on the main thread: Poll hands over every event that arrived since the last call.
// Real providers (Twitch, YouTube; later rounds) run their network on a worker and fill a queue that Poll empties; the
// simulator (SimProvider.hpp) has no network at all.
#include "okay/Stream/StreamEvents.hpp"
#include <map>
#include <string>
#include <vector>

namespace okay::stream {

/// What a provider can deliver. The hub and the editor use it to grey out what a platform cannot do.
struct ProviderCaps {
    bool chat = false, follows = false, subs = false, cheers = false, redemptions = false, raids = false;
    bool canSend = false;   // can post a chat reply (needs a token on real platforms)
};

/// Settings for Connect. No tokens in round 1; later rounds read tokens from the token store, never from here.
struct ProviderSettings {
    std::string channel;
    std::map<std::string, std::string> options;
};

class StreamProvider {
public:
    virtual ~StreamProvider() = default;
    /// A short fixed name for status lines ("simulator", "twitch-chat").
    virtual const char* Name() const = 0;
    virtual Platform GetPlatform() const = 0;
    virtual ProviderCaps Capabilities() const = 0;
    /// Starts the link. Returns false when it cannot start at all; otherwise progress comes as Status events.
    virtual bool Connect(const ProviderSettings& settings, double now) = 0;
    virtual void Disconnect(double now) = 0;
    virtual bool IsConnected() const = 0;
    /// Appends every event due by `now` to `out` (oldest first) and returns how many it added.
    virtual std::size_t Poll(double now, std::vector<StreamEvent>& out) = 0;
    /// Posts a chat reply. Optional: the default says no. The hub rate-caps calls and keeps replies off by default.
    virtual bool Send(const std::string& text, double now) { (void)text; (void)now; return false; }
};

} // namespace okay::stream
