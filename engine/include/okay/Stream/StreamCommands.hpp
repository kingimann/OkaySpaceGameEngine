#pragma once
// OkayLive chat commands: the parser, the command list with aliases and permissions, cooldowns and rate limits.
// Plan: docs/engine/okaylive_plan.md 4.3. Written for this engine from that plan (no outside source). Pure logic: every
// time is passed in as "now" (seconds), so tests drive it with a fake clock.
#include "okay/Stream/StreamEvents.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace okay::stream {

// ---- parsing -------------------------------------------------------------------------------------------------------

struct ParseOptions {
    std::string prefix = "!";          // may be longer than one character ("!!", "?")
    std::size_t maxInputBytes = 500;   // longer text is cut (on a code point boundary) before parsing
    std::size_t maxNameBytes = 32;     // a longer command word is not a command
    std::size_t maxArgs = 16;          // later words are dropped (argText keeps them)
    std::size_t maxArgBytes = 100;     // a longer argument is cut
};

/// "!vote 2 now" -> name "vote", args {"2","now"}, argText "2 now". "!say \"hello world\" x" -> args {"hello world","x"}
/// (a double-quoted argument may hold spaces; an unclosed quote runs to the end). The name is folded (FoldCase), so
/// "!JUMP" and "!jump" are the same command; arguments keep their case.
struct ParsedCommand {
    bool isCommand = false;
    std::string name;
    std::vector<std::string> args;
    std::string argText;   // everything after the name, trimmed (quotes kept as typed)
    bool operator==(const ParsedCommand& o) const {
        return isCommand == o.isCommand && name == o.name && args == o.args && argText == o.argText;
    }
};

/// Not a command: empty text, no prefix, the prefix followed by a space or nothing ("! jump", "!"), or a command word
/// longer than maxNameBytes. Spaces before the prefix are allowed. The text is cleaned first (SanitizeText), so control
/// characters split words and bad UTF-8 cannot reach the game.
ParsedCommand ParseCommand(std::string_view text, const ParseOptions& opt = {});

// ---- the command list ----------------------------------------------------------------------------------------------

/// Who may use a command. Each level includes the ones above it (a moderator may use a VIP command; the broadcaster
/// may use everything).
enum class Permission : std::uint8_t { Everyone, Subscriber, Vip, Moderator, Broadcaster };
bool Allowed(Permission p, Roles roles);

struct CommandSpec {
    std::string name;                    // without the prefix; matched folded
    std::vector<std::string> aliases;    // other names for the same command ("j" for "jump")
    double cooldown = 0.0;               // seconds between uses by anyone
    double viewerCooldown = 0.0;         // seconds between uses by one viewer
    Permission permission = Permission::Everyone;
    bool modsSkipCooldowns = false;      // moderators and the broadcaster are not held by the cooldowns
};

/// Why a command did not go through (also used by the hub's drop log).
enum class CommandVerdict : std::uint8_t {
    Accepted,
    Unknown,          // not a registered command: it stays plain chat
    NotPermitted,     // the viewer lacks the role
    GlobalCap,        // too many commands this second from everyone (a raid flood)
    ViewerRateLimit,  // this viewer sent too many commands lately
    Cooldown,         // the command's cooldown for everyone is running
    ViewerCooldown,   // this viewer's cooldown for the command is running
};
const char* VerdictName(CommandVerdict v);

/// A token bucket: at most `burst` at once, refilled at `perSecond`. Written from the textbook token bucket.
struct TokenBucket {
    double burst = 1.0, perSecond = 1.0;
    double tokens = -1.0;   // < 0: full on first use
    double last = 0.0;
    void Refill(double now);
    bool CanTake(double now);
    void Take(double now);   // call after CanTake said yes
};

struct CommandLimits {
    double globalPerSecond = 20.0;    // handled commands per second from everyone (0 = no cap)
    double globalBurst = 40.0;
    int viewerMaxInWindow = 5;        // commands one viewer may send in viewerWindow seconds (0 = no limit)
    double viewerWindow = 10.0;
};

/// A viewer's own command state (kept in the viewer table, so it goes when the viewer leaves).
struct ViewerCommandState {
    std::unordered_map<std::string, double> lastUse;   // command name -> time
    std::vector<double> recent;                        // times of recent commands, for the rate limit (at most viewerMaxInWindow)
};

/// The registered commands and the cooldowns for everyone. Thread: main thread only.
class CommandBook {
public:
    /// Adds or replaces a command (an existing name or alias is replaced). Returns false for an empty or too long name.
    bool Add(const CommandSpec& spec);
    bool Remove(const std::string& name);
    void Clear();
    /// The spec a name or alias stands for (folded match), or nullptr.
    const CommandSpec* Find(std::string_view nameOrAlias) const;
    std::size_t Size() const { return m_specs.size(); }

    CommandLimits limits;

    /// Checks a parsed command for a viewer at `now` and, when it goes through, records the use (cooldowns, rate
    /// counters). `canonical` gets the command's own name (an alias is turned into it).
    CommandVerdict Check(const ParsedCommand& cmd, Roles roles, ViewerCommandState& viewer, double now,
                         std::string* canonical = nullptr);
    /// Forget every cooldown and rate counter for everyone (not the viewers' own state).
    void ResetCooldowns();

private:
    std::vector<CommandSpec> m_specs;
    std::unordered_map<std::string, std::size_t> m_index;   // folded name or alias -> m_specs index
    std::unordered_map<std::string, double> m_lastUse;      // canonical name -> time
    TokenBucket m_global;
    void Reindex();
};

} // namespace okay::stream
