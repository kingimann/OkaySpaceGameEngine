#pragma once
// Favourite and recently played game servers: <config>/servers.cfg, the launcher's file (Multiplayer > Favorites and
// History), read and written here so the launcher and the app (engine/src/CApi/Servers.cpp) keep one list. One line per
// server: "fav" or "hist", the address ("host:port"), the game, the name and when (unix seconds), separated by tabs.
// Moved out of launcher/Multiplayer.cpp (MpLoadSaved / MpSaveSaved / MpToggleFav / MpRemember) unchanged in behaviour;
// our own code.
#include <algorithm>
#include <ctime>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace okay::savedservers {

struct Saved { std::string addr, game, name; long when = 0; };

/// What servers.cfg holds: favourites in the order they were added, history newest first (at most kHistoryMax).
struct Lists {
    std::vector<Saved> favs, hist;
};

inline constexpr std::size_t kHistoryMax = 50;

/// A value as the file can keep it (tabs and line breaks become spaces).
inline std::string Clean(std::string v) {
    for (char& c : v)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return v;
}

/// The lists in `text` (servers.cfg's contents); lines with no address are skipped.
inline Lists Parse(const std::string& text) {
    Lists out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> p;
        std::stringstream ss(line);
        std::string t;
        while (std::getline(ss, t, '\t')) p.push_back(t);
        if (p.size() < 2 || p[1].empty()) continue;
        Saved m;
        m.addr = p[1];
        m.game = p.size() > 2 ? p[2] : "";
        m.name = p.size() > 3 ? p[3] : "";
        m.when = p.size() > 4 ? std::atol(p[4].c_str()) : 0;
        (p[0] == "fav" ? out.favs : out.hist).push_back(m);
    }
    return out;
}

inline std::string Format(const Lists& l) {
    std::string out;
    auto put = [&](const char* kind, const Saved& m) {
        out += std::string(kind) + '\t' + Clean(m.addr) + '\t' + Clean(m.game) + '\t' + Clean(m.name) + '\t' +
               std::to_string(m.when) + '\n';
    };
    for (const auto& m : l.favs) put("fav", m);
    for (const auto& m : l.hist) put("hist", m);
    return out;
}

inline Lists Load(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return {};
    std::stringstream ss;
    ss << f.rdbuf();
    return Parse(ss.str());
}

inline bool Save(const std::filesystem::path& file, const Lists& l) {
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << Format(l);
    return (bool)f;
}

inline bool IsFavourite(const Lists& l, const std::string& addr) {
    return std::any_of(l.favs.begin(), l.favs.end(), [&](const Saved& m) { return m.addr == addr; });
}

/// Add the server to the favourites, or take it off when it is there; true when it is a favourite now.
inline bool ToggleFavourite(Lists& l, const std::string& addr, const std::string& game, const std::string& name,
                            long now = (long)std::time(nullptr)) {
    auto it = std::find_if(l.favs.begin(), l.favs.end(), [&](const Saved& m) { return m.addr == addr; });
    if (it != l.favs.end()) {
        l.favs.erase(it);
        return false;
    }
    l.favs.push_back({addr, game, name, now});
    return true;
}

/// Put the server at the top of the history (once; the oldest fall off after kHistoryMax).
inline void Remember(Lists& l, const std::string& addr, const std::string& game, const std::string& name,
                     long now = (long)std::time(nullptr)) {
    if (addr.empty()) return;
    l.hist.erase(std::remove_if(l.hist.begin(), l.hist.end(), [&](const Saved& m) { return m.addr == addr; }), l.hist.end());
    l.hist.insert(l.hist.begin(), {addr, game, name, now});
    if (l.hist.size() > kHistoryMax) l.hist.resize(kHistoryMax);
}

/// When the server was last played from the history (0 = never).
inline long LastPlayed(const Lists& l, const std::string& addr) {
    for (const auto& m : l.hist)
        if (m.addr == addr) return m.when;
    return 0;
}

}  // namespace okay::savedservers
