// OkayLive chat commands (okay/Stream/StreamCommands.hpp). Written for this engine from docs/engine/okaylive_plan.md 4.3
// and the textbook token bucket (a counter refilled at a fixed rate up to a cap). No outside source.
#include "okay/Stream/StreamCommands.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Stream/StreamText.hpp"
#include <algorithm>

namespace okay::stream {

// ---- parsing -------------------------------------------------------------------------------------------------------

ParsedCommand ParseCommand(std::string_view text, const ParseOptions& opt) {
    ParsedCommand out;
    if (opt.prefix.empty() || text.empty()) return out;
    const std::string s = SanitizeText(text, opt.maxInputBytes);   // control characters are spaces from here on
    std::size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    if (s.compare(i, opt.prefix.size(), opt.prefix) != 0) return out;
    i += opt.prefix.size();
    const std::size_t nameStart = i;
    while (i < s.size() && s[i] != ' ') ++i;
    const std::size_t nameLen = i - nameStart;
    if (nameLen == 0 || nameLen > opt.maxNameBytes) return out;
    out.isCommand = true;
    out.name = FoldCase(std::string_view(s).substr(nameStart, nameLen));

    while (i < s.size() && s[i] == ' ') ++i;
    std::size_t endText = s.size();
    while (endText > i && s[endText - 1] == ' ') --endText;
    out.argText = s.substr(i, endText - i);

    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        if (i >= s.size()) break;
        std::string arg;
        if (s[i] == '"') {
            const std::size_t close = s.find('"', i + 1);
            const std::size_t stop = close == std::string::npos ? s.size() : close;
            arg = s.substr(i + 1, stop - i - 1);
            i = close == std::string::npos ? s.size() : close + 1;
        } else {
            const std::size_t start = i;
            while (i < s.size() && s[i] != ' ') ++i;
            arg = s.substr(start, i - start);
        }
        if (out.args.size() < opt.maxArgs) out.args.push_back(utf8::TruncateBytes(arg, opt.maxArgBytes));
    }
    return out;
}

// ---- permissions ---------------------------------------------------------------------------------------------------

bool Allowed(Permission p, Roles roles) {
    switch (p) {
    case Permission::Everyone: return true;
    case Permission::Subscriber: return (roles & (RoleSubscriber | RoleVip | RoleModerator | RoleBroadcaster)) != 0;
    case Permission::Vip: return (roles & (RoleVip | RoleModerator | RoleBroadcaster)) != 0;
    case Permission::Moderator: return (roles & (RoleModerator | RoleBroadcaster)) != 0;
    case Permission::Broadcaster: return (roles & RoleBroadcaster) != 0;
    }
    return false;
}

const char* VerdictName(CommandVerdict v) {
    switch (v) {
    case CommandVerdict::Accepted: return "accepted";
    case CommandVerdict::Unknown: return "unknown";
    case CommandVerdict::NotPermitted: return "not permitted";
    case CommandVerdict::GlobalCap: return "global cap";
    case CommandVerdict::ViewerRateLimit: return "viewer rate limit";
    case CommandVerdict::Cooldown: return "cooldown";
    case CommandVerdict::ViewerCooldown: return "viewer cooldown";
    }
    return "unknown";
}

// ---- token bucket --------------------------------------------------------------------------------------------------

void TokenBucket::Refill(double now) {
    if (tokens < 0.0) { tokens = burst; last = now; return; }
    if (now > last) tokens = std::min(burst, tokens + (now - last) * perSecond);
    if (now > last) last = now;   // a clock that steps back gives no tokens and does not move `last` back
}
bool TokenBucket::CanTake(double now) { Refill(now); return tokens >= 1.0; }
void TokenBucket::Take(double now) { Refill(now); tokens -= 1.0; }

// ---- the command list ----------------------------------------------------------------------------------------------

void CommandBook::Reindex() {
    m_index.clear();
    for (std::size_t k = 0; k < m_specs.size(); ++k) {   // a later command wins a clash of names or aliases
        m_index[m_specs[k].name] = k;
        for (const auto& a : m_specs[k].aliases) m_index[a] = k;
    }
}

bool CommandBook::Add(const CommandSpec& spec) {
    CommandSpec s = spec;
    s.name = FoldCase(spec.name);
    if (s.name.empty() || s.name.size() > 64 || s.name.find(' ') != std::string::npos) return false;
    s.aliases.clear();
    for (const auto& a : spec.aliases) {
        std::string f = FoldCase(a);
        if (!f.empty() && f.size() <= 64 && f.find(' ') == std::string::npos && f != s.name) s.aliases.push_back(f);
    }
    auto same = std::find_if(m_specs.begin(), m_specs.end(), [&](const CommandSpec& c) { return c.name == s.name; });
    if (same != m_specs.end()) *same = std::move(s);
    else m_specs.push_back(std::move(s));
    Reindex();
    return true;
}

bool CommandBook::Remove(const std::string& name) {
    const std::string f = FoldCase(name);
    auto it = std::find_if(m_specs.begin(), m_specs.end(), [&](const CommandSpec& c) { return c.name == f; });
    if (it == m_specs.end()) return false;
    m_specs.erase(it);
    m_lastUse.erase(f);
    Reindex();
    return true;
}

void CommandBook::Clear() { m_specs.clear(); m_index.clear(); m_lastUse.clear(); }

const CommandSpec* CommandBook::Find(std::string_view nameOrAlias) const {
    auto it = m_index.find(FoldCase(nameOrAlias));
    return it == m_index.end() ? nullptr : &m_specs[it->second];
}

void CommandBook::ResetCooldowns() { m_lastUse.clear(); m_global = TokenBucket{}; }

CommandVerdict CommandBook::Check(const ParsedCommand& cmd, Roles roles, ViewerCommandState& viewer, double now,
                                  std::string* canonical) {
    if (!cmd.isCommand) return CommandVerdict::Unknown;
    const CommandSpec* spec = Find(cmd.name);
    if (!spec) return CommandVerdict::Unknown;
    if (canonical) *canonical = spec->name;
    if (!Allowed(spec->permission, roles)) return CommandVerdict::NotPermitted;

    // Moderators and the broadcaster are never held by the flood limits (a raid must not block "pause"); the cooldowns
    // hold them too unless the command says otherwise.
    const bool staff = (roles & (RoleModerator | RoleBroadcaster)) != 0;
    const bool skipCooldowns = staff && spec->modsSkipCooldowns;
    const bool capOn = !staff && limits.globalPerSecond > 0.0;
    if (capOn) {
        m_global.burst = std::max(1.0, limits.globalBurst);
        m_global.perSecond = limits.globalPerSecond;
        if (!m_global.CanTake(now)) return CommandVerdict::GlobalCap;
    }
    const bool rateOn = !staff && limits.viewerMaxInWindow > 0;
    if (rateOn) {
        auto& r = viewer.recent;
        r.erase(std::remove_if(r.begin(), r.end(), [&](double t) { return t <= now - limits.viewerWindow; }), r.end());
        if ((int)r.size() >= limits.viewerMaxInWindow) return CommandVerdict::ViewerRateLimit;
    }
    if (!skipCooldowns && spec->cooldown > 0.0) {
        auto it = m_lastUse.find(spec->name);
        if (it != m_lastUse.end() && now - it->second < spec->cooldown) return CommandVerdict::Cooldown;
    }
    if (!skipCooldowns && spec->viewerCooldown > 0.0) {
        auto it = viewer.lastUse.find(spec->name);
        if (it != viewer.lastUse.end() && now - it->second < spec->viewerCooldown) return CommandVerdict::ViewerCooldown;
    }
    if (capOn) m_global.Take(now);
    if (rateOn) viewer.recent.push_back(now);
    m_lastUse[spec->name] = now;
    viewer.lastUse[spec->name] = now;
    return CommandVerdict::Accepted;
}

} // namespace okay::stream
