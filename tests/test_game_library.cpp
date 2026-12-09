// The game library the launcher and OkayConsole share (shared/GameLibrary.cpp), on a temporary folder: which games are found
// (an export, an export with a title, a project that is not one, a web game, a game in a library folder), the history's
// launcher.cfg keys read back (and other keys left alone), playtime, and the list put together.
#include "test_framework.hpp"
#include "GameLibrary.hpp"
#include "ChatSeen.hpp"   // shared/: the chat_seen file both programs read and write

#include <algorithm>
#include <fstream>
#include <iterator>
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

// Sync: what one program writes, the other reads (OkayConsole and the launcher share launcher.cfg, playtime.txt and chat_seen).
void TestSync() {
    RUN_SUITE("sync between the launcher and OkayConsole");
    const fs::path dir = fs::temp_directory_path() / ("okay_sync_" + std::to_string(::getpid()));
    std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir, ec);
    const fs::path cfg = dir / "launcher.cfg";
    // The launcher's file: other keys, a favourite, a play.
    Write(cfg, "accent=3\nfav=/g/a.okayscene\nrecent=/g/a.okayscene\nstat=2|1000|/g/a.okayscene\nui_scale=1.25\n");
    // The launcher has it in memory (as it does while it runs).
    G::History launcher = G::ReadHistory(cfg);
    CHECK(launcher.stats["/g/a.okayscene"].count == 2);
    // OkayConsole records a play of another game straight in the file: the other lines stay.
    CHECK(G::RecordPlayInFile(cfg, "/g/b.okayscene", 2000));
    {
        std::ifstream f(cfg); std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(all.find("accent=3") != std::string::npos && all.find("ui_scale=1.25") != std::string::npos && all.find("fav=/g/a.okayscene") != std::string::npos);
    }
    G::History disk = G::ReadHistory(cfg);
    CHECK(disk.recent.size() == 2 && disk.recent[0] == "/g/b.okayscene" && disk.stats["/g/b.okayscene"].count == 1 && disk.stats["/g/b.okayscene"].last == 2000);
    // The launcher folds it in before it writes: OkayConsole's play is kept, the launcher's own play too.
    G::RecordPlay(launcher, "/g/a.okayscene", 1500);
    CHECK(G::MergeHistory(launcher, disk));
    CHECK(launcher.stats["/g/a.okayscene"].count == 3 && launcher.stats["/g/b.okayscene"].count == 1);
    CHECK(launcher.recent.size() == 2 && launcher.recent[0] == "/g/b.okayscene" && launcher.recent[1] == "/g/a.okayscene");
    CHECK(!G::MergeHistory(launcher, disk));   // nothing new the second time
    // A play recorded by the launcher, then by OkayConsole: the count is both.
    CHECK(G::RecordPlayInFile(cfg, "/g/a.okayscene", 3000));
    CHECK(G::ReadHistory(cfg).stats["/g/a.okayscene"].count == 3 && G::ReadHistory(cfg).recent[0] == "/g/a.okayscene");
    // At most 16 recent.
    G::History many;
    for (int i = 0; i < 20; ++i) G::RecordPlay(many, "/g/" + std::to_string(i), i);
    CHECK(many.recent.size() == 16 && many.recent[0] == "/g/19");

    // Playtime: each program adds to what is in the file (neither overwrites the other's time).
    const fs::path pt = dir / "playtime.txt";
    CHECK(G::PlaytimeKeyFor("/x/Moss/main.okayscene") == "game:Moss");
    CHECK(G::CreditPlaytime(pt, "game:Moss", "Moss", 60, 100));
    std::vector<okay::PlaytimeEntry> launcherView;
    CHECK(G::CreditPlaytime(pt, "game:Moss", "Moss", 30, 200, &launcherView));   // the other program
    CHECK(launcherView.size() == 1 && launcherView[0].seconds == 90 && launcherView[0].lastPlayed == 200);
    CHECK(G::CreditPlaytime(pt, "game:Kart", "Kart", 500, 300));
    const auto all = G::ReadPlaytime(pt);
    CHECK(all.size() == 2 && all[0].key == "game:Kart" && all[1].seconds == 90);   // most played first
    CHECK(G::ReadPlaytimeSeconds(pt)["game:Moss"] == 90);

    // Read marks: the launcher's chat_seen file, written by one program and read by the other; merges keep the newer id.
    CHECK(okaychat::SafeUserFileName("a b/c") == "a_b_c");
    const fs::path seenFile = okaychat::SeenFile(dir, "maya");
    CHECK(seenFile.filename() == "chat_seen_maya.cfg");
    okaychat::SeenMarks a; a.dm["u1"] = 40; a.group[7] = 50; a.floor = 10; a.haveFloor = true;
    CHECK(okaychat::WriteSeen(seenFile, a));
    okaychat::SeenMarks b = okaychat::ReadSeen(seenFile);
    CHECK(b.dm["u1"] == 40 && b.group[7] == 50 && b.floor == 10 && b.haveFloor);
    CHECK(okaychat::SeenChecksum(a) == okaychat::SeenChecksum(b));
    b.dm["u1"] = 45; b.dm["u2"] = 3;   // OkayConsole read more
    okaychat::SeenMarks launcherSeen = a; launcherSeen.group[7] = 60;   // the launcher read the group meanwhile
    CHECK(okaychat::MergeSeen(launcherSeen, b));
    CHECK(launcherSeen.dm["u1"] == 45 && launcherSeen.dm["u2"] == 3 && launcherSeen.group[7] == 60);
    CHECK(!okaychat::MergeSeen(launcherSeen, b));
    okaychat::SeenMarks none = okaychat::ReadSeen(dir / "missing.cfg");
    CHECK(none.dm.empty() && !none.haveFloor);
    fs::remove_all(dir, ec);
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
    const std::map<std::string, std::int64_t> secs = G::ReadPlaytimeSeconds(root / "playtime.txt");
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
    TestSync();
    TEST_MAIN_RESULT();
}
