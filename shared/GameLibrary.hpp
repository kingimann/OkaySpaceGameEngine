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
struct PlayStat { int count = 0; std::int64_t last = 0; };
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
History HistoryFromText(const std::string& launcherCfgText);
bool IsFavorite(const History& h, const std::string& path);
std::size_t RecentRank(const History& h, const std::string& path);   ///< 0 = most recent; a large number when not there

/// A play of `path` at `now` (unix seconds): first in the recently played list (at most 16 kept), its count one more and its
/// last time `now`. Both programs record a play with this (the launcher's RecordPlayed, OkayConsole through RecordPlayInFile).
void RecordPlay(History& h, const std::string& path, std::int64_t now);
/// Fold the play history another program wrote (`disk`, read from launcher.cfg) into `mine`: per game the higher count and the
/// later time, and the recently played list in order of the last play. Favourites and library folders are left as `mine`
/// has them (they change only in the launcher). True when `mine` changed.
bool MergeHistory(History& mine, const History& disk);
/// Record a play straight in launcher.cfg (OkayConsole, which does not own the file): under the file's lock
/// (shared/FileLock.hpp, which the launcher's SavePrefs takes too) read it, RecordPlay, write the history's recent= and stat=
/// lines back with every other line as it was (a temporary file, then renamed). The launcher
/// folds it in with MergeHistory before it next writes the file. False when the file could not be written.
bool RecordPlayInFile(const fs::path& launcherCfg, const std::string& path, std::int64_t now);

/// The key a game's playtime is kept under ("game:<title>", the launcher's SpawnTracked key).
std::string PlaytimeKeyFor(const std::string& gamePath);
/// Add `secs` to a playtime entry in playtime.txt and write it back, most played first: read, add, write, so the launcher and
/// OkayConsole never overwrite each other's time. `out` (optional) gets every entry after the change.
bool CreditPlaytime(const fs::path& file, const std::string& key, const std::string& title, std::int64_t secs, std::int64_t now,
                    std::vector<okay::PlaytimeEntry>* out = nullptr);
/// Write every entry (key|title|seconds|last per line; under the file's lock, a temporary file, then renamed).
bool WritePlaytime(const fs::path& file, const std::vector<okay::PlaytimeEntry>& entries);

/// playtime.txt (key|title|seconds|last): every entry, and as key -> seconds; and the key a title is kept under.
std::vector<okay::PlaytimeEntry> ReadPlaytime(const fs::path& file);
std::vector<okay::PlaytimeEntry> PlaytimeFromText(const std::string& text);
std::string PlaytimeText(const std::vector<okay::PlaytimeEntry>& entries);
std::map<std::string, std::int64_t> ReadPlaytimeSeconds(const fs::path& file);
std::string PlaytimeLabel(std::string s);   ///< safe for the '|' file and the server (at most 120 bytes)

// ---- Starting a game: the same checks in the launcher and OkayConsole --------------------------------------------------

/// The folder of the built game a scene belongs to (game.okayconfig beside it, or the scene is in the game's Data/ folder);
/// "" for a project scene. Moved out of the launcher's AntiCheatAllowsSceneLaunch.
fs::path BuiltGameRoot(const std::string& scene);
/// The anti-cheat setting the launcher saved in launcher.cfg (anticheat=off|report|enforce; Settings > Behavior): 0, 1 or 2.
int AntiCheatModeOf(const fs::path& launcherCfg);
struct LaunchCheck {
    bool allow = true;
    std::string message;   ///< why it was refused, or the anti-cheat warning of a game that starts anyway ("" = nothing)
};
/// Whether a scene may be played, as the launcher's Launch decides it (okaylib::IsExportedGame's rule and anti-cheat; the
/// launcher adds its own "an update is installing" check): only exported games (`exported`), and with anti-cheat on
/// (`antiCheatMode` 1 report / 2 enforce) a built game's files checked against its manifest (okayac::CheckLaunch, no trusted
/// keys: the official game is not started this way). OkayConsole calls it before every Play.
LaunchCheck CheckGameLaunch(const std::string& scene, bool exported, int antiCheatMode);

/// The library: every exported game in `scenes` and every web game, with what the history and the playtime say.
/// `installed(path)` says whether a game came from the community folder; `inCollection(path)` filters (null = all in).
std::vector<okay::launcherlayout::PlayGame> CollectLibrary(const std::vector<fs::path>& scenes, const std::vector<fs::path>& webGames,
                                                            ExportCache& exports, std::uint32_t nowMs, const History& history,
                                                            const std::map<std::string, std::int64_t>& playtimeSeconds,
                                                            const std::function<bool(const std::string&)>& installed,
                                                            const std::function<bool(const std::string&)>& inCollection = {});

}  // namespace okaygames
