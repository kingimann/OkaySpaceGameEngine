// The game library (GameLibrary.hpp). Moved out of launcher/main.cpp (FindScenes, FindWebGames, ExportInfoOf, ExportBytes,
// GameTitleFromPath, CommunityItemRoot, the history's launcher.cfg keys, LoadPlaytime and the Play page's list) so the launcher
// and OkayConsole share one copy. Our own code.
#include <cstdint>
#include "GameLibrary.hpp"
#include "okay/Core/BuildPipeline.hpp"   // okay::buildpipe::ManifestVersionNear: an export's version
#include "okay/AntiCheat/AntiCheatIntegrity.hpp"   // okayac::CheckLaunch, ParseMode: the anti-cheat check before a game starts
#include "FileLock.hpp"                   // shared/: launcher.cfg and playtime.txt are written under the lock both programs take

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace okaygames {

std::string GameTitleFromPath(const std::string& path) {
    fs::path p(path);
    std::string stem = p.stem().string(), low = stem;
    for (auto& c : low) c = (char)std::tolower((unsigned char)c);
    if ((low == "main" || low == "scene" || low == "game" || low == "index" || low == "start") && p.has_parent_path()) {
        stem = p.parent_path().filename().string();
        // An exported game keeps its scene in Data/ or <Game>_Data/ (editor/BuildGame.cpp): the game is the folder above.
        if (stem == "Data" && p.parent_path().has_parent_path()) stem = p.parent_path().parent_path().filename().string();
        else if (stem.size() > 5 && stem.compare(stem.size() - 5, 5, "_Data") == 0) stem.resize(stem.size() - 5);
    }
    return stem.empty() ? std::string("Game") : stem;
}

// The folders overlap (the program's folder holds the other three), so each file is listed once (LibraryScan.hpp).
std::vector<fs::path> FindScenes(const fs::path& base, const std::vector<std::string>& libraryDirs,
                                 const std::function<bool(const fs::directory_entry&)>& skipDir) {
    std::vector<fs::path> roots = {base, base / "games", base / "Projects", base / "community"};   // installed / shared community content
    for (const auto& d : libraryDirs) roots.push_back(fs::path(d));   // the person's own library folders
    return okaylib::FindScenesUnder(roots, skipDir);
}

std::vector<fs::path> FindWebGames(const fs::path& base, const std::vector<std::string>& libraryDirs,
                                   const std::function<bool(const fs::directory_entry&)>& skipDir) {
    std::vector<fs::path> out;
    std::error_code ec;
    auto scan = [&](const fs::path& dir) {
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;
        for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (skipDir && skipDir(*it)) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec)) continue;
            std::string ext;
            for (char c : it->path().extension().string()) ext += (char)std::tolower((unsigned char)c);
            if (ext != ".html" && ext != ".htm") continue;
            std::string stem;
            for (char c : it->path().stem().string()) stem += (char)std::tolower((unsigned char)c);
            // Prefer index.html per folder; a loose single .html also counts.
            if (stem == "index") out.push_back(it->path());
            else {
                // Only include a non-index .html if its folder has no index.html.
                std::error_code iec;
                if (!fs::exists(it->path().parent_path() / "index.html", iec) &&
                    !fs::exists(it->path().parent_path() / "index.htm", iec))
                    out.push_back(it->path());
            }
        }
    };
    scan(base / "games");
    scan(base / "community");
    scan(base / "Projects");
    scan(base / "webgames");
    for (const auto& d : libraryDirs) scan(fs::path(d));
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

fs::path CommunityItemRoot(const fs::path& communityDir, const fs::path& scenePath) {
    std::error_code ec;
    fs::path comm = fs::weakly_canonical(communityDir, ec);
    fs::path p = fs::weakly_canonical(scenePath, ec);
    fs::path acc;
    for (auto it = p.begin(); it != p.end(); ++it) {
        acc /= *it;
        if (fs::weakly_canonical(acc, ec) == comm) {
            ++it;
            if (it != p.end()) return acc / *it;   // community/<item>
            break;
        }
    }
    return {};
}

ExportInfo& ExportCache::Of(const fs::path& scene, std::uint32_t nowMs) {
    ExportInfo& e = m_[scene.string()];
    if (e.checkedAt != 0 && nowMs - e.checkedAt < 10000) return e;
    e.checkedAt = nowMs ? nowMs : 1;
    e.root = okaylib::ExportedGameRoot(scene);
    e.exported = !e.root.empty();
    e.title.clear();
    if (e.exported) {
        std::ifstream cf(scene.parent_path() / "game.okayconfig", std::ios::binary);   // a packed (encrypted) config just has no title= line
        std::string line;
        for (int n = 0; n < 200 && std::getline(cf, line); ++n)
            if (line.rfind("title=", 0) == 0) { e.title = line.substr(6); while (!e.title.empty() && (e.title.back() == '\r' || e.title.back() == ' ')) e.title.pop_back(); break; }
        if (e.title.empty()) e.title = e.root.filename().string();
        if (e.version.empty()) e.version = okay::buildpipe::ManifestVersionNear("", scene.string());
    }
    return e;
}

unsigned long long ExportCache::Bytes(const fs::path& scene, std::uint32_t nowMs) {
    ExportInfo& e = Of(scene, nowMs);
    if (e.sized || !e.exported) return e.bytes;
    std::error_code ec;
    int n = 0;
    for (auto f = fs::recursive_directory_iterator(e.root, ec); !ec && f != fs::recursive_directory_iterator() && n < 20000; f.increment(ec), ++n) {
        std::error_code fe;
        if (f->is_regular_file(fe)) e.bytes += f->file_size(fe);
    }
    e.sized = true;
    return e.bytes;
}

bool ApplyHistoryPref(const std::string& k, const std::string& v, History& h) {
    if (k == "fav") { if (!v.empty()) h.favorites.push_back(v); return true; }
    if (k == "recent") { if (!v.empty()) h.recent.push_back(v); return true; }
    if (k == "libdir") { if (!v.empty()) h.libraryDirs.push_back(v); return true; }
    if (k == "stat") {
        // stat=<count>|<lastunix>|<path>  (path may itself contain '|')
        auto a = v.find('|'), b = (a == std::string::npos) ? a : v.find('|', a + 1);
        if (a != std::string::npos && b != std::string::npos) {
            PlayStat st; std::string path = v.substr(b + 1);
            try { st.count = std::stoi(v.substr(0, a)); } catch (...) {}
            try { st.last = std::stoll(v.substr(a + 1, b - a - 1)); } catch (...) {}
            if (!path.empty()) h.stats[path] = st;
        }
        return true;
    }
    return false;
}

History ReadHistory(const fs::path& launcherCfg) { return HistoryFromText(okayfile::ReadAll(launcherCfg)); }
History HistoryFromText(const std::string& text) {
    History h;
    std::istringstream f(text);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        ApplyHistoryPref(line.substr(0, eq), line.substr(eq + 1), h);
    }
    return h;
}

bool IsFavorite(const History& h, const std::string& p) { return std::find(h.favorites.begin(), h.favorites.end(), p) != h.favorites.end(); }
std::size_t RecentRank(const History& h, const std::string& p) {
    auto it = std::find(h.recent.begin(), h.recent.end(), p);
    return it == h.recent.end() ? (std::size_t)1e9 : (std::size_t)(it - h.recent.begin());
}

std::string PlaytimeLabel(std::string s) {
    for (char& c : s) if (c == '|' || c == '\n' || c == '\r') c = '/';
    return s.substr(0, 120);
}

std::vector<okay::PlaytimeEntry> ReadPlaytime(const fs::path& file) { return PlaytimeFromText(okayfile::ReadAll(file)); }
std::vector<okay::PlaytimeEntry> PlaytimeFromText(const std::string& text) {
    std::vector<okay::PlaytimeEntry> out;
    std::istringstream f(text);
    std::string line;
    while (std::getline(f, line)) {
        std::vector<std::string> parts; std::stringstream ss(line); std::string t;
        while (std::getline(ss, t, '|')) parts.push_back(t);
        if (parts.size() < 3 || parts[0].empty()) continue;
        okay::PlaytimeEntry e; e.key = parts[0]; e.title = parts[1];
        e.seconds = std::atoll(parts[2].c_str()); e.lastPlayed = parts.size() > 3 ? std::atoll(parts[3].c_str()) : 0;
        out.push_back(e);
    }
    return out;
}

void RecordPlay(History& h, const std::string& path, std::int64_t now) {
    auto it = std::find(h.recent.begin(), h.recent.end(), path);
    if (it != h.recent.end()) h.recent.erase(it);
    h.recent.insert(h.recent.begin(), path);
    if (h.recent.size() > 16) h.recent.resize(16);
    PlayStat& st = h.stats[path];   // the lifetime play count and the last-played time
    st.count += 1;
    st.last = now;
}

bool MergeHistory(History& mine, const History& disk) {
    bool changed = false;
    for (const auto& [path, d] : disk.stats) {
        PlayStat& m = mine.stats[path];
        if (d.count > m.count) { m.count = d.count; changed = true; }
        if (d.last > m.last) { m.last = d.last; changed = true; }
    }
    // The recent list: both lists' games, the one played last first (a game with no time keeps its place after them).
    std::vector<std::string> all = mine.recent;
    for (const std::string& p : disk.recent) if (std::find(all.begin(), all.end(), p) == all.end()) { all.push_back(p); changed = true; }
    auto lastOf = [&](const std::string& p) { auto f = mine.stats.find(p); return f == mine.stats.end() ? std::int64_t{0} : f->second.last; };
    std::stable_sort(all.begin(), all.end(), [&](const std::string& a, const std::string& b) { return lastOf(a) > lastOf(b); });
    if (all.size() > 16) all.resize(16);
    if (all != mine.recent) { mine.recent = all; changed = true; }
    return changed;
}

bool RecordPlayInFile(const fs::path& launcherCfg, const std::string& path, std::int64_t now) {
    // Under launcher.cfg's lock (shared/FileLock.hpp): the launcher's SavePrefs takes the same one, so neither loses the other's write.
    return okayfile::RewriteLocked(launcherCfg, [&](std::string& text) {
        History h = HistoryFromText(text);
        RecordPlay(h, path, now);
        std::ostringstream out;   // every line that is not the play history, then the history
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("recent=", 0) == 0 || line.rfind("stat=", 0) == 0) continue;
            out << line << "\n";
        }
        for (const std::string& p : h.recent) out << "recent=" << p << "\n";
        for (const auto& kv : h.stats) out << "stat=" << kv.second.count << "|" << kv.second.last << "|" << kv.first << "\n";
        text = out.str();
        return true;
    });
}

std::string PlaytimeKeyFor(const std::string& gamePath) { return PlaytimeLabel("game:" + GameTitleFromPath(gamePath)); }

std::string PlaytimeText(const std::vector<okay::PlaytimeEntry>& entries) {
    std::ostringstream f;
    for (const auto& e : entries) f << e.key << '|' << e.title << '|' << e.seconds << '|' << e.lastPlayed << '\n';
    return f.str();
}

bool WritePlaytime(const fs::path& file, const std::vector<okay::PlaytimeEntry>& entries) {
    return okayfile::RewriteLocked(file, [&](std::string& text) { text = PlaytimeText(entries); return true; });
}

bool CreditPlaytime(const fs::path& file, const std::string& key, const std::string& title, std::int64_t secs, std::int64_t now,
                    std::vector<okay::PlaytimeEntry>* out) {
    // Read, add, write under playtime.txt's lock: the launcher and OkayConsole credit the same file.
    std::vector<okay::PlaytimeEntry> all;
    bool ok = true;
    if (secs <= 0) all = ReadPlaytime(file);
    else ok = okayfile::RewriteLocked(file, [&](std::string& text) {
        all = PlaytimeFromText(text);
        auto it = std::find_if(all.begin(), all.end(), [&](const okay::PlaytimeEntry& e) { return e.key == key; });
        if (it == all.end()) { okay::PlaytimeEntry e; e.key = key; e.title = title; all.push_back(e); it = all.end() - 1; }
        it->seconds += secs; it->lastPlayed = now;
        if (!title.empty()) it->title = title;
        std::sort(all.begin(), all.end(), [](const okay::PlaytimeEntry& a, const okay::PlaytimeEntry& b) { return a.seconds > b.seconds; });
        text = PlaytimeText(all);
        return true;
    });
    if (out) *out = std::move(all);
    return ok;
}

fs::path BuiltGameRoot(const std::string& scene) {
    if (scene.empty()) return {};
    std::error_code ec;
    const fs::path dir = fs::u8path(scene).parent_path();
    if (dir.filename() == "Data" && fs::exists(dir / "game.okayconfig", ec)) return dir.parent_path();
    if (fs::exists(dir / "Data" / "game.okayconfig", ec) || fs::exists(dir / "game.okayconfig", ec)) return dir;
    return {};
}

int AntiCheatModeOf(const fs::path& launcherCfg) {
    int mode = 0;
    std::istringstream in(okayfile::ReadAll(launcherCfg));
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("anticheat=", 0) == 0) mode = (int)okayac::ParseMode(line.substr(10));
    }
    return mode;
}

LaunchCheck CheckGameLaunch(const std::string& scene, bool exported, int antiCheatMode) {
    LaunchCheck c;
    if (!exported) { c.allow = false; c.message = okaylib::NotExportedMessage(); return c; }   // only exported games play (owner, 2026-11-28)
    const okayac::Mode mode = okayac::Mode(std::clamp(antiCheatMode, 0, 2));
    if (mode == okayac::Mode::Off) return c;
    const fs::path root = BuiltGameRoot(scene);
    if (root.empty()) return c;   // a project scene, not a built game
    const okayac::LaunchDecision d = okayac::CheckLaunch(root, mode, okayac::TrustedKeySet{});
    if (d.result.ok) return c;
    c.allow = d.allow;
    c.message = root.filename().u8string() + ": " + (d.allow ? d.result.Summary() : d.message);
    return c;
}

std::map<std::string, std::int64_t> ReadPlaytimeSeconds(const fs::path& file) {
    std::map<std::string, std::int64_t> out;
    for (const okay::PlaytimeEntry& e : ReadPlaytime(file)) out[e.key] = e.seconds;
    return out;
}

std::vector<okay::launcherlayout::PlayGame> CollectLibrary(const std::vector<fs::path>& scenes, const std::vector<fs::path>& webGames,   // dup-allow: the definition of GameLibrary.hpp's declaration
                                                            ExportCache& exports, std::uint32_t nowMs, const History& history,
                                                            const std::map<std::string, std::int64_t>& playtimeSeconds,
                                                            const std::function<bool(const std::string&)>& installed,
                                                            const std::function<bool(const std::string&)>& inCollection) {
    namespace PL = okay::launcherlayout;
    std::vector<PL::PlayGame> games;
    auto fillStats = [&](PL::PlayGame& g) {
        g.favorite = IsFavorite(history, g.path);
        const std::size_t rr = RecentRank(history, g.path);
        g.recentRank = rr < history.recent.size() ? rr : PL::kPlayNotRecent;
        auto st = history.stats.find(g.path);
        g.plays = st == history.stats.end() ? 0 : st->second.count;
        g.lastPlayed = st == history.stats.end() ? 0 : st->second.last;
        auto it = playtimeSeconds.find(PlaytimeLabel("game:" + GameTitleFromPath(g.path)));   // the launcher's SpawnTracked key
        g.seconds = it == playtimeSeconds.end() ? 0 : it->second;
        g.inCollection = !inCollection || inCollection(g.path);
    };
    for (const fs::path& sc : scenes) {
        const ExportInfo& ei = exports.Of(sc, nowMs);
        if (!ei.exported) continue;   // a project or a loose scene: not playable here
        PL::PlayGame g;
        g.path = sc.string();
        g.name = ei.title.empty() ? GameTitleFromPath(g.path) : ei.title;
        g.installed = installed && installed(g.path);
        g.bytes = ei.sized ? ei.bytes : 0;
        fillStats(g);
        games.push_back(g);
    }
    for (const fs::path& wg : webGames) {
        PL::PlayGame g;
        g.path = wg.string(); g.web = true;
        g.name = wg.parent_path().filename().string();
        if (g.name.empty() || g.name == "community" || g.name == "games" || g.name == "webgames") g.name = wg.stem().string();
        fillStats(g);
        games.push_back(g);
    }
    return games;
}

}  // namespace okaygames
