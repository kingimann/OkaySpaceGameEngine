#pragma once
// The game library that the launcher's Play page and OkayConsole both show: which games are on this computer (exported games
// and web games under the program's folder and the person's library folders), what each export says about itself, the
// play history kept in launcher.cfg (favourites, recently played, play counts), the playtime file, and the list of games
// with all of that put together. Moved out of launcher/main.cpp (2026-11-30) so OkayConsole uses the same code; no UI here.
// The rule for "is this an exported game" stays shared/LibraryScan.hpp. Tests: tests/test_game_library.cpp.
#include "LibraryScan.hpp"   // okaylib::FindScenesUnder, ExportedGameRoot
#include "okay/Platform/Profiles.hpp"   // okay::PlaytimeEntry
#include "../launcher/PageLayout.hpp"   // launcher/: okay::launcherlayout::PlayGame (the library's row), pure maths

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace okaygames {
namespace fs = std::filesystem;

/// A readable game title from its scene path ("…/Asteroids/main.okayscene" -> "Asteroids"; an export's Data/ is skipped).
std::string GameTitleFromPath(const std::string& path);

/// Built games (*.okayscene) under `base`, its games/, Projects/ and community/ folders and the person's library folders.
/// `skipDir` leaves a folder out (the official game's, listed on its own).
std::vector<fs::path> FindScenes(const fs::path& base, const std::vector<std::string>& libraryDirs,
                                 const std::function<bool(const fs::directory_entry&)>& skipDir = {});
/// Web games (a folder's index.html, or a loose .html in a folder without one) under the same folders and webgames/.
std::vector<fs::path> FindWebGames(const fs::path& base, const std::vector<std::string>& libraryDirs,
                                   const std::function<bool(const fs::directory_entry&)>& skipDir = {});

/// The community sub-folder a scene belongs to (community/<item>), "" when it is not under `communityDir`.
fs::path CommunityItemRoot(const fs::path& communityDir, const fs::path& scenePath);

/// What an exported game says about itself, kept per scene for ten seconds (the rule looks in folders).
struct ExportInfo {
    bool exported = false;
    fs::path root;                    ///< the export's folder (the program's)
    std::string title, version;       ///< "" = not known
    unsigned long long bytes = 0; bool sized = false;
    std::uint32_t checkedAt = 0;
};
class ExportCache {
public:
    /// The scene's export info; `nowMs` is a millisecond clock (re-checked after 10 s).
    ExportInfo& Of(const fs::path& scene, std::uint32_t nowMs);
    /// The export folder's size, walked once (at most 20000 files) and kept until Forget.
    unsigned long long Bytes(const fs::path& scene, std::uint32_t nowMs);
    void Forget() { m_.clear(); }
private:
    std::map<std::string, ExportInfo> m_;
};

/// The play history kept in launcher.cfg.
struct PlayStat { int count = 0; long last = 0; };
struct History {
    std::vector<std::string> favorites;            ///< fav=<path>
    std::vector<std::string> recent;               ///< recent=<path>, most recent first
    std::map<std::string, PlayStat> stats;         ///< stat=<count>|<lastunix>|<path>
    std::vector<std::string> libraryDirs;          ///< libdir=<folder>
};
/// One launcher.cfg line `k=v` into `h`: true when the key was one of the history's.
bool ApplyHistoryPref(const std::string& k, const std::string& v, History& h);
/// Only the history's keys from a launcher.cfg file (OkayConsole reads the launcher's file; the launcher writes it).
History ReadHistory(const fs::path& launcherCfg);
bool IsFavorite(const History& h, const std::string& path);
std::size_t RecentRank(const History& h, const std::string& path);   ///< 0 = most recent; a large number when not there

/// playtime.txt (key|title|seconds|last): every entry, and as key -> seconds; and the key a title is kept under.
std::vector<okay::PlaytimeEntry> ReadPlaytime(const fs::path& file);
std::map<std::string, long> ReadPlaytimeSeconds(const fs::path& file);
std::string PlaytimeLabel(std::string s);   ///< safe for the '|' file and the server (at most 120 bytes)

/// The library: every exported game in `scenes` and every web game, with what the history and the playtime say.
/// `installed(path)` says whether a game came from the community folder; `inCollection(path)` filters (null = all in).
std::vector<okay::launcherlayout::PlayGame> CollectLibrary(const std::vector<fs::path>& scenes, const std::vector<fs::path>& webGames,
                                                            ExportCache& exports, std::uint32_t nowMs, const History& history,
                                                            const std::map<std::string, long>& playtimeSeconds,
                                                            const std::function<bool(const std::string&)>& installed,
                                                            const std::function<bool(const std::string&)>& inCollection = {});

}  // namespace okaygames
