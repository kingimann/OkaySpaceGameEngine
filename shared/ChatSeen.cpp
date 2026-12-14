// Which chat messages were seen (ChatSeen.hpp): the launcher's chat_seen file, moved out of launcher/main.cpp. Our own code.
#include "ChatSeen.hpp"
#include "FileLock.hpp"   // shared/: the file is written under the lock both programs take

#include <sstream>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>

namespace okaychat {
namespace fs = std::filesystem;

std::string SafeUserFileName(const std::string& user) {
    std::string safe;
    for (char c : user) safe += (std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.') ? c : '_';
    return safe;
}

fs::path SeenFile(const fs::path& dir, const std::string& user) { return dir / ("chat_seen_" + SafeUserFileName(user) + ".cfg"); }

SeenMarks ReadSeen(const fs::path& file) { return SeenFromText(okayfile::ReadAll(file)); }
SeenMarks SeenFromText(const std::string& text) {
    SeenMarks m;
    std::istringstream f(text);
    std::string kind, key; std::int64_t id = 0;
    while (f >> kind >> key >> id) {
        if (kind == "d") m.dm[key] = id;
        else if (kind == "g") { try { m.group[std::stoll(key)] = id; } catch (...) {} }
        else if (kind == "f") { m.floor = id; m.haveFloor = true; }
    }
    return m;
}

bool WriteSeen(const fs::path& file, const SeenMarks& marks) {
    // Under the file's lock, what the other program wrote meanwhile is folded in first (the newer id wins), so neither
    // undoes the other's marks (docs/platform/okayconsole.md "One experience").
    return okayfile::RewriteLocked(file, [&](std::string& text) {
        SeenMarks m = marks;
        MergeSeen(m, SeenFromText(text));
        std::ostringstream f;
        for (const auto& [k, v] : m.dm) if (v > 0 && !k.empty() && k.find_first_of(" \t\n") == std::string::npos) f << "d " << k << ' ' << v << '\n';
        for (const auto& [k, v] : m.group) if (v > 0) f << "g " << k << ' ' << v << '\n';
        f << "f - " << m.floor << '\n';
        text = f.str();
        return true;
    });
}

std::int64_t SeenChecksum(const SeenMarks& m) {
    std::int64_t h = (std::int64_t)(m.dm.size() * 31 + m.group.size()) + m.floor * 7;
    for (const auto& [k, v] : m.dm) h = h * 131 + v + (std::int64_t)k.size();
    for (const auto& [k, v] : m.group) h = h * 131 + v + k;
    return h;
}

bool MergeSeen(SeenMarks& mine, const SeenMarks& other) {
    bool changed = false;
    for (const auto& [k, v] : other.dm) { std::int64_t& at = mine.dm[k]; if (v > at) { at = v; changed = true; } }
    for (const auto& [k, v] : other.group) { std::int64_t& at = mine.group[k]; if (v > at) { at = v; changed = true; } }
    if (other.floor > mine.floor) { mine.floor = other.floor; changed = true; }
    if (other.haveFloor && !mine.haveFloor) { mine.haveFloor = true; changed = true; }
    return changed;
}

}  // namespace okaychat
