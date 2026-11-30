// The game library the launcher and OkayConsole share (shared/GameLibrary.cpp), on a temporary folder: which games are found
// (an export, an export with a title, a project that is not one, a web game, a game in a library folder), the history's
// launcher.cfg keys read back (and other keys left alone), playtime, and the list put together.
#include "test_framework.hpp"
#include "GameLibrary.hpp"

#include <algorithm>
#include <fstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
namespace G = okaygames;

namespace {

void Write(const fs::path& p, const std::string& text) {
    std::error_code ec; fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << text;
}
void MakeExport(const fs::path& dir, const std::string& exe, const std::string& config) {
    Write(dir / exe, "MZ");
    fs::permissions(dir / exe, fs::perms::owner_exec, fs::perm_options::add);
    Write(dir / "Data" / "game.okayconfig", config);
    Write(dir / "Data" / "Main.okayscene", "{}");
}
const okay::launcherlayout::PlayGame* Find(const std::vector<okay::launcherlayout::PlayGame>& v, const std::string& name) {
    for (const auto& g : v) if (g.name == name) return &g;
    return nullptr;
}

}  // namespace

int main() {
    RUN_SUITE("game library shared by the launcher and OkayConsole");
    const fs::path root = fs::temp_directory_path() / ("okay_game_library_" + std::to_string((long long)getpid()));
    std::error_code ec; fs::remove_all(root, ec);
    const fs::path base = root / "OkaySpace", extra = root / "MyGames";
    MakeExport(base / "games" / "Starfall", "Starfall.exe", "title=Starfall Drift\n");
    MakeExport(base / "community" / "Moss", "Moss.exe", "");
    MakeExport(extra / "Cave", "Cave.exe", "");
    Write(base / "Projects" / "Proj" / "Proj.okayproj", "{}");           // a project: never listed
    Write(base / "Projects" / "Proj" / "Main.okayscene", "{}");
    Write(base / "webgames" / "Kart" / "index.html", "<html></html>");
    Write(base / "webgames" / "Kart" / "other.html", "<html></html>");  // its folder has an index.html: not listed on its own
    Write(base / "Games" / "Official" / "Data" / "Main.okayscene", "{}");

    // The history's keys in launcher.cfg, among others it leaves alone.
    const std::string star = (base / "games" / "Starfall" / "Data" / "Main.okayscene").string();
    const std::string moss = (base / "community" / "Moss" / "Data" / "Main.okayscene").string();
    Write(base / "launcher.cfg", "win_w=1200\nfav=" + star + "\nrecent=" + moss + "\nrecent=" + star + "\nstat=3|1700000000|" + star +
                                 "\nstat=bad\nlibdir=" + extra.string() + "\ngamepad_nav=1\n");
    const G::History h = G::ReadHistory(base / "launcher.cfg");
    CHECK(h.favorites.size() == 1 && h.recent.size() == 2 && h.libraryDirs.size() == 1 && h.stats.size() == 1);
    CHECK(h.stats.at(star).count == 3 && h.stats.at(star).last == 1700000000);
    CHECK(G::IsFavorite(h, star) && !G::IsFavorite(h, moss));
    CHECK(G::RecentRank(h, moss) == 0 && G::RecentRank(h, star) == 1 && G::RecentRank(h, "nope") > 100);
    G::History other; CHECK(!G::ApplyHistoryPref("win_w", "5", other) && G::ApplyHistoryPref("fav", "", other) && other.favorites.empty());

    // Scanning: the official game's folder is skipped when asked.
    auto skip = [&](const fs::directory_entry& e) { return e.path().filename() == "Official"; };
    const std::vector<fs::path> scenes = G::FindScenes(base, h.libraryDirs, skip);
    const std::vector<fs::path> web = G::FindWebGames(base, h.libraryDirs, skip);
    CHECK(web.size() == 1 && web[0].filename() == "index.html");
    for (const fs::path& s : scenes) CHECK(s.string().find("Official") == std::string::npos);

    // Playtime and the list.
    Write(root / "playtime.txt", "game:Starfall|Starfall|5400|1700000000\nbroken\n");
    const std::map<std::string, long> secs = G::ReadPlaytimeSeconds(root / "playtime.txt");
    CHECK(secs.size() == 1 && secs.at("game:Starfall") == 5400);
    G::ExportCache exports;
    const fs::path community = base / "community";
    const auto games = G::CollectLibrary(scenes, web, exports, 1000, h, secs,
                                         [&](const std::string& p) { return !G::CommunityItemRoot(community, p).empty(); });
    CHECK(games.size() == 4);   // Starfall Drift, Moss, Cave (the library folder), Kart (web); not the project
    const auto* s = Find(games, "Starfall Drift");
    CHECK(s && s->favorite && s->plays == 3 && s->recentRank == 1 && s->seconds == 5400 && !s->installed && !s->web);
    const auto* m = Find(games, "Moss");
    CHECK(m && m->installed && m->recentRank == 0);
    CHECK(Find(games, "Cave") != nullptr);
    const auto* k = Find(games, "Kart");
    CHECK(k && k->web);
    CHECK(Find(games, "Proj") == nullptr);
    // The export's info is kept, and its size is walked once.
    CHECK(exports.Of(fs::path(star), 1500).exported && exports.Of(fs::path(star), 1500).title == "Starfall Drift");
    CHECK(exports.Bytes(fs::path(star), 1500) > 0);
    CHECK(G::GameTitleFromPath(star) == "Starfall" && G::GameTitleFromPath("/x/Moss_Data/main.okayscene") == "Moss");
    CHECK(G::PlaytimeLabel("a|b\nc") == "a/b/c");
    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
