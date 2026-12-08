// Engine C interface, the launcher part (okay/CApi/okay.h): the launcher's data and actions for another front end (the Rust
// launcher in rust/launcher). It reads and changes the same files with the same code as the OkaySpace launcher and
// OkayConsole, in the order OkayConsole does it (console/main.cpp ScanFiles / Play): the library through
// shared/GameLibrary (FindScenes, FindWebGames, CollectLibrary, CheckGameLaunch, RecordPlayInFile), projects through
// shared/ProjectList (ScanProjects, ApplyPrefLine), installed versions and Verify files through launcher/VersionsManager and
// launcher/InstallVerify, news through shared/NewsFeed, the sign-in through the account service's own session file, settings
// through shared/FileLock (RewriteLocked) and shared/ProjectVersion's key=value line helpers, downloads through
// shared/DownloadQueue (the queue shared with the launcher), the single-instance lock and hand-off through shared/ProgramLink,
// and programs started through okay's one process starter (tools/okay-cli/Process). No rule of the launcher is written again
// here. Our own code.
#include "CApiInternal.hpp"

#include "DownloadQueue.hpp"
#include "FileLock.hpp"
#include "GameLibrary.hpp"
#if !defined(OKAY_CAPI_NO_INSTALLS)
#include "InstallVerify.hpp"
#include "VersionsManager.hpp"
#endif
#include "JoinPlan.hpp"        // which game a join link starts (the launcher's rule; phones refuse joining, but the link is still checked)
#include "NewsFeed.hpp"
#include "Process.hpp"
#include "ProgramLink.hpp"
#include "ProjectCreate.hpp"     // okayproj::CheckName and PlanProject: the names a renamed or copied project may take
#include "ProjectList.hpp"
#include "ProjectVersion.hpp"
#include "AppRestart.hpp"   // okay::restart::CurrentExecutable
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Achievements.hpp"
#include "okay/Platform/Platform.hpp"

#include <ctime>
#include <memory>
#include <sstream>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define OKAY_CAPI_PID() ((unsigned long)_getpid())
#else
#include <unistd.h>
#define OKAY_CAPI_PID() ((unsigned long)getpid())
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define OKAY_CAPI_IOS 1
#endif
#endif


namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;

namespace {
struct ProjectRow { std::string name, scene, version, dir; };
struct VersionRow { std::string version, source; long long lastUsed = 0; fs::path dir; };
struct NewsRow { std::string title, line; };
struct DownloadRow { int id = 0; std::string title, status; float fraction = 0.0f; long long received = 0, total = 0; };
}  // namespace

struct okay_launcher {
    fs::path dir;
    std::string dirText;
    std::string message;
    okaygames::ExportCache exports;
    std::vector<okay::launcherlayout::PlayGame> games;
    std::vector<ProjectRow> projects;
    std::vector<VersionRow> versions;
    std::vector<NewsRow> news;
    std::vector<DownloadRow> downloads;
    bool signedIn = false;
    std::string username;
    std::unique_ptr<okaydl::Queue> queue;
    std::unique_ptr<okaylink::Instance> instance;

    fs::path Cfg() const { return dir / "launcher.cfg"; }
    std::uint32_t Now() const { return (std::uint32_t)okay::platform::TicksMs(); }

    /// A program beside the launcher or in its Tools/ folder (the release layout), as OkayConsole finds the player.
    std::string Program(std::initializer_list<const char*> names) const {
        std::error_code ec;
        for (const fs::path& d : {dir, dir / okayver::ToolsDirName()})
            for (const char* n : names)
                if (fs::is_regular_file(d / n, ec)) return (d / n).string();
        return {};
    }

    void ReadDownloads() {
        downloads.clear();
        if (!queue) return;
        for (const okaydl::View& v : queue->Items())
            downloads.push_back({v.id, v.title, okaydl::StatusText(v.status), v.Fraction(), v.received, v.total});
    }

    /// Where projects are: launcher.cfg's projects_dir, else <data>/Projects (the launcher's rule).
    std::string ProjectsFolder() {
        std::string projectsDir;
        if (!okayver::FindKeyInText(okayfile::ReadAll(Cfg()), "projects_dir", &projectsDir) || projectsDir.empty()) projectsDir = (dir / "Projects").string();
        return projectsDir;
    }

    void Refresh() {
        // The library, as OkayConsole reads it (the official game is listed on its own by the launcher, not here).
        const okaygames::History history = okaygames::ReadHistory(Cfg());
        const auto skipOfficial = [this](const fs::directory_entry& e) {
            std::error_code ec;
            return e.is_directory(ec) && fs::equivalent(e.path(), dir / "Games" / "Official", ec);
        };
        const std::vector<fs::path> scenes = okaygames::FindScenes(dir, history.libraryDirs, skipOfficial);
        const std::vector<fs::path> web = okaygames::FindWebGames(dir, history.libraryDirs, skipOfficial);
        const std::map<std::string, std::int64_t> secs = okaygames::ReadPlaytimeSeconds(okay::Achievements::Dir() + "/playtime.txt");
        const fs::path community = dir / "community";
        games = okaygames::CollectLibrary(scenes, web, exports, Now(), history, secs,
                                          [&](const std::string& p) { return !okaygames::CommunityItemRoot(community, p).empty(); });

        // Projects: launcher.cfg's projects_dir (else <data>/Projects), its hidden and extra projects.
        const std::string cfgText = okayfile::ReadAll(Cfg());
        const std::string projectsDir = ProjectsFolder();
        std::vector<std::string> extras, hidden;
        std::istringstream lines(cfgText);
        for (std::string ln; std::getline(lines, ln);) {
            const std::size_t eq = ln.find('=');
            if (eq == std::string::npos) continue;
            std::string v = ln.substr(eq + 1);
            if (!v.empty() && v.back() == '\r') v.pop_back();
            okayproj::ApplyPrefLine(ln.substr(0, eq), v, extras, hidden);
        }
        projects.clear();
        for (const okayproj::ListedProject& p : okayproj::ScanProjects(fs::u8path(projectsDir), hidden, extras)) {
            const std::string root = okayproj::SceneRoot(p.scene).u8string();
            projects.push_back({p.name, p.scene, okayver::ReadProjectVersion(root), root});
        }

        // Installed editor versions under <data>/Versions.
        versions.clear();
#if !defined(OKAY_CAPI_NO_INSTALLS)   // (a browser has no installed versions)
        for (const okayversions::Installed& i : okayversions::ListInstalled(dir))
            versions.push_back({i.version, i.source, i.lastUsed, i.dir});
#endif

        // News cards from news.cfg (the launcher records the notes; this only reads them).
        news.clear();
        for (const okaynews::Card& c : okaynews::Cards(okaynews::ReadHistory(dir / "news.cfg"), 12)) news.push_back({c.title, c.line});

        // The shared sign-in (session.txt under the account folder), read as OkayConsole reads it.
        const std::unique_ptr<okay::account::AccountService> account = okay::capi::OpenAccountService(dir, fs::path());
        signedIn = account->IsLoggedIn();
        username = signedIn ? account->CurrentSession().username : std::string();

        ReadDownloads();
    }
};

fs::path okay::capi::DataFolder(const char* dataDir) {
    if (dataDir && *dataDir) return fs::u8path(dataDir);
    const fs::path self = okay::restart::CurrentExecutable();
    return okaylink::SharedDataFolder(self.empty() ? fs::current_path() : self.parent_path());
}

namespace {
/// Start a program on its own (the game keeps running when this program ends). The one place this file starts one. A phone
/// app cannot start another program this way (iOS allows none; Android starts activities instead), so there it says so.
bool StartProgram(const std::vector<std::string>& argv, const std::string& cwd, std::string& err) {
#if defined(__ANDROID__) || defined(OKAY_CAPI_IOS) || defined(__EMSCRIPTEN__)
    (void)argv; (void)cwd;
    err = "starting another program is not available on this device yet";
    return false;
#else
    okaycli::Child child;   // destroying it leaves the program running (Child::StartDetached)
    return child.StartDetached(argv, cwd, err);
#endif
}
bool Bad(okay_launcher* l, int index, std::size_t size) { return !l || index < 0 || (std::size_t)index >= size; }
int BadIndex() { return Fail(OKAY_ERR_ARGUMENT, "null launcher or index out of range"); }
/// Start a game from the library (a web game in the browser): the launcher's checks first (okaygames::CheckGameLaunch), then
/// the player, with `--join <link>` when `join` is not empty; the play is recorded. okay_launcher_play and okay_launcher_join.
int PlayGame(okay_launcher* l, const okay::launcherlayout::PlayGame& g, const std::string& join) {
    l->message.clear();
    std::vector<std::string> argv;
    if (g.web) {
#if defined(_WIN32)
        argv = {"explorer.exe", g.path};
#else
        argv = {"xdg-open", g.path};
#endif
    } else {
        const bool exported = l->exports.Of(fs::u8path(g.path), l->Now()).exported;
        const okaygames::LaunchCheck chk = okaygames::CheckGameLaunch(g.path, exported, okaygames::AntiCheatModeOf(l->Cfg()));
        l->message = chk.message;
        if (!chk.allow) return Fail(OKAY_ERR_REFUSED, chk.message);
        const std::string player = l->Program({"OkaySpacePlayer.exe", "okay-player.exe", "okay-player"});
        if (player.empty()) { l->message = "The game player (OkaySpacePlayer) is not installed beside the launcher."; return Fail(OKAY_ERR_NOT_FOUND, l->message); }
        argv = {player, g.path};
        if (!join.empty()) { argv.push_back("--join"); argv.push_back(join); }
    }
    std::string err;
    if (!StartProgram(argv, fs::u8path(g.path).parent_path().u8string(), err)) {
        l->message = "Could not start " + g.name + ": " + err;
        return Fail(OKAY_ERR, l->message);
    }
    okaygames::RecordPlayInFile(l->Cfg(), g.path, (std::int64_t)std::time(nullptr));
    if (l->message.empty()) l->message = join.empty() ? "Playing " + g.name : "Starting " + g.name + " and joining the server";
    l->Refresh();
    return (int)OKAY_OK;
}
}  // namespace

extern "C" {

okay_launcher* okay_launcher_open(const char* data_dir) {
    return okay::capi::GuardPtr<okay_launcher>([&]() -> okay_launcher* {
        std::unique_ptr<okay_launcher> l(new okay_launcher());
        l->dir = okay::capi::DataFolder(data_dir);
        std::error_code ec;
        if (!fs::is_directory(l->dir, ec)) { Fail(OKAY_ERR_NOT_FOUND, "no such folder: " + l->dir.u8string()); return nullptr; }
        l->dirText = l->dir.u8string();
#if !defined(OKAY_CAPI_NO_INSTALLS)   // (a browser page downloads nothing into folders: no queue there)
        l->queue.reset(new okaydl::Queue(l->dir / "downloads", okaydl::DefaultFetch(), 2));
        l->queue->Share();   // one queue with the launcher and OkayConsole: the program that runs first runs the downloads
#endif
        l->Refresh();
        return l.release();
    });
}

void okay_launcher_close(okay_launcher* l) {
    if (!l) return;
    try { if (l->queue) l->queue->Shutdown(); } catch (...) {}
    delete l;
}

const char* okay_launcher_data_dir(okay_launcher* l) { return l ? l->dirText.c_str() : ""; }
const char* okay_launcher_message(okay_launcher* l) { return l ? l->message.c_str() : ""; }

int okay_launcher_refresh(okay_launcher* l) {
    return Guard([&] {
        if (!l) return Fail(OKAY_ERR_ARGUMENT, "null launcher");
        l->Refresh();
        return (int)OKAY_OK;
    });
}

// ---- library ----

int okay_launcher_game_count(okay_launcher* l) { return l ? (int)l->games.size() : 0; }

int okay_launcher_game(okay_launcher* l, int i, okay_game_info* out) {
    if (Bad(l, i, l ? l->games.size() : 0) || !out) return BadIndex();
    const okay::launcherlayout::PlayGame& g = l->games[(std::size_t)i];
    out->title = g.name.c_str();
    out->path = g.path.c_str();
    out->web = g.web;
    out->installed = g.installed;
    out->favorite = g.favorite;
    out->plays = g.plays;
    out->last_played = g.lastPlayed;
    out->seconds = g.seconds;
    return OKAY_OK;
}

int okay_launcher_play(okay_launcher* l, int i) {
    return Guard([&] {
        if (Bad(l, i, l ? l->games.size() : 0)) return BadIndex();
        return PlayGame(l, l->games[(std::size_t)i], std::string());
    });
}

int okay_launcher_join(okay_launcher* l, const char* link) {
    return Guard([&] {
        if (!l || !link) return Fail(OKAY_ERR_ARGUMENT, "null launcher or link");
        okay::JoinLink jl;
        if (!okay::JoinLink::Parse(link, jl) || !jl.Valid()) { l->message = "That isn't a join link."; return Fail(OKAY_ERR_ARGUMENT, l->message); }
        // Which game (shared/JoinPlan.hpp, the launcher's MpLaunch rules): the library's exported game with the link's title.
        std::vector<okay::joinplan::Candidate> cands;
        std::vector<std::size_t> index;
        for (std::size_t k = 0; k < l->games.size(); ++k) {
            if (l->games[k].web) continue;
            okay::joinplan::Candidate c;
            c.kind = okay::joinplan::Candidate::Kind::Exported; c.title = l->games[k].name; c.path = l->games[k].path;
            cands.push_back(c);
            index.push_back(k);
        }
        const okay::joinplan::Plan plan = okay::joinplan::PlanJoin(jl, cands, {});
        using JA = okay::joinplan::Action;
        if (plan.action == JA::RunPlayer && plan.index >= 0 && plan.index < (int)index.size())
            return PlayGame(l, l->games[index[(std::size_t)plan.index]], jl.Format());
        if (plan.action == JA::AskWhichGame || plan.action == JA::Missing) {
            l->message = "You don't have " + jl.game + " in your library. Get the game first, then join.";
            return Fail(OKAY_ERR_NOT_FOUND, l->message);
        }
        l->message = plan.text.empty() ? std::string("This server can't be joined from here.") : plan.text;
        return Fail(plan.action == JA::Invalid ? OKAY_ERR_ARGUMENT : OKAY_ERR_REFUSED, l->message);
    });
}

// ---- projects ----

int okay_launcher_project_count(okay_launcher* l) { return l ? (int)l->projects.size() : 0; }

int okay_launcher_project(okay_launcher* l, int i, okay_project_info* out) {
    if (Bad(l, i, l ? l->projects.size() : 0) || !out) return BadIndex();
    const ProjectRow& p = l->projects[(std::size_t)i];
    out->name = p.name.c_str();
    out->scene = p.scene.c_str();
    out->version = p.version.c_str();
    out->dir = p.dir.c_str();
    return OKAY_OK;
}

int okay_launcher_open_project(okay_launcher* l, int i) {
    return Guard([&] {
        if (Bad(l, i, l ? l->projects.size() : 0)) return BadIndex();
        const ProjectRow p = l->projects[(std::size_t)i];
        const std::string editor = l->Program({okayver::EditorExeName(), "OkayEngine.exe", "okay-editor.exe", "okay-editor"});
        if (editor.empty()) { l->message = "The editor (OkayEngine) is not installed beside the launcher."; return Fail(OKAY_ERR_NOT_FOUND, l->message); }
        // What the launcher passes for a plain Open (launcher/main.cpp LaunchEditor): who started it, and the scene.
        const std::vector<std::string> argv = {editor, "--launcher", std::to_string(OKAY_CAPI_PID()), "--open", p.scene};
        std::string err;
        if (!StartProgram(argv, okayproj::SceneRoot(p.scene).u8string(), err)) {
            l->message = "Could not start the editor: " + err;
            return Fail(OKAY_ERR, l->message);
        }
        l->message = "Opening " + p.name + " in the editor";
        return (int)OKAY_OK;
    });
}

char* okay_launcher_create_project(okay_launcher* l, const char* name, const char* template_title) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!l || !name) { Fail(OKAY_ERR_ARGUMENT, "null launcher or name"); return nullptr; }
        std::string err;
        const std::string root = okay::capi::CreateProjectIn(l->ProjectsFolder(), name, template_title ? template_title : "", err);
        if (root.empty()) { l->message = err; Fail(OKAY_ERR_REFUSED, err); return nullptr; }
        l->Refresh();
        l->message = "Made " + fs::u8path(root).filename().u8string();
        return okay::capi::Dup(root);
    });
}

namespace {
/// What a project action may never delete: the launcher's data folder, the projects folder, the home folder.
std::vector<okayproj::Kept> KeptFolders(okay_launcher* l) {
    std::vector<okayproj::Kept> keep = {{l->dir, "the OkaySpace data folder"}, {fs::u8path(l->ProjectsFolder()), "your projects folder"}};
#if defined(_WIN32)
    const char* home = std::getenv("USERPROFILE");
#else
    const char* home = std::getenv("HOME");
#endif
    if (home && *home) keep.push_back({fs::u8path(home), "your home folder"});
    return keep;
}
}  // namespace

char* okay_launcher_rename_project(okay_launcher* l, int i, const char* name) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (Bad(l, i, l ? l->projects.size() : 0) || !name) { BadIndex(); return nullptr; }
        const fs::path from = fs::u8path(l->projects[(std::size_t)i].dir);
        const okayproj::NameCheck nc = okayproj::CheckName(name);
        if (!nc.ok()) { l->message = nc.problem; Fail(OKAY_ERR_REFUSED, nc.problem); return nullptr; }
        const fs::path to = from.parent_path() / fs::u8path(nc.folder);
        if (to == from) return okay::capi::Dup(from.u8string());
        std::error_code ec;
        if (fs::exists(to, ec)) {
            l->message = "A project called " + nc.folder + " is already there. Pick another name.";
            Fail(OKAY_ERR_REFUSED, l->message);
            return nullptr;
        }
        fs::rename(from, to, ec);
        if (ec) { l->message = "Could not rename it: " + ec.message(); Fail(OKAY_ERR, l->message); return nullptr; }
        l->Refresh();
        l->message = "Renamed to " + nc.folder;
        return okay::capi::Dup(to.u8string());
    });
}

char* okay_launcher_duplicate_project(okay_launcher* l, int i) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (Bad(l, i, l ? l->projects.size() : 0)) { BadIndex(); return nullptr; }
        const ProjectRow p = l->projects[(std::size_t)i];
        const fs::path from = fs::u8path(p.dir);
        const okayproj::Plan plan = okayproj::PlanProject(from.parent_path().u8string(), from.filename().u8string() + " copy");
        if (!plan.ok()) { l->message = plan.Problem(); Fail(OKAY_ERR_REFUSED, l->message); return nullptr; }
        std::error_code ec;
        fs::copy(from, plan.root, fs::copy_options::recursive, ec);
        if (ec) {
            std::error_code e2;
            fs::remove_all(plan.root, e2);   // nothing half copied is left
            l->message = "Could not copy it: " + ec.message();
            Fail(OKAY_ERR, l->message);
            return nullptr;
        }
        l->Refresh();
        l->message = "Made a copy: " + plan.folder;
        return okay::capi::Dup(plan.root.u8string());
    });
}

int okay_launcher_delete_project(okay_launcher* l, int i) {
    return Guard([&] {
        if (Bad(l, i, l ? l->projects.size() : 0)) return BadIndex();
        const ProjectRow p = l->projects[(std::size_t)i];
        const fs::path root = fs::u8path(p.dir);
        const std::string why = okayproj::DeleteRefusal(root, KeptFolders(l));
        if (!why.empty()) { l->message = "Can't delete it: " + why; return Fail(OKAY_ERR_REFUSED, l->message); }
        std::error_code ec;
        fs::remove_all(root, ec);
        l->Refresh();
        if (ec) { l->message = "Couldn't delete every file: " + ec.message(); return Fail(OKAY_ERR, l->message); }
        l->message = "Deleted " + p.name;
        return (int)OKAY_OK;
    });
}

// ---- versions ----

int okay_launcher_version_count(okay_launcher* l) { return l ? (int)l->versions.size() : 0; }

int okay_launcher_version(okay_launcher* l, int i, okay_version_info* out) {
    if (Bad(l, i, l ? l->versions.size() : 0) || !out) return BadIndex();
    const VersionRow& v = l->versions[(std::size_t)i];
    out->version = v.version.c_str();
    out->source = v.source.c_str();
    out->last_used = v.lastUsed;
    return OKAY_OK;
}

int okay_launcher_verify_version(okay_launcher* l, int i) {
    return Guard([&] {
        if (Bad(l, i, l ? l->versions.size() : 0)) return BadIndex();
        const VersionRow v = l->versions[(std::size_t)i];
#if defined(OKAY_CAPI_NO_INSTALLS)
        return Fail(OKAY_ERR_REFUSED, v.version + ": Verify files is not available on this device");
#else
        okayverify::Expected expected;
        std::string err;
        if (!okayverify::FromRecord(v.dir, expected, err)) {
            l->message = v.version + ": no install record to check against (" + err + "). The launcher's Versions page can check it against the release list.";
            return Fail(OKAY_ERR_NOT_FOUND, l->message);
        }
        const okayverify::Report report = okayverify::Scan(v.dir, expected);
        l->message = v.version + ": " + okayverify::ScanSummary(report);
        return report.bad.empty() ? (int)OKAY_OK : Fail(OKAY_ERR, l->message);
#endif
    });
}

// ---- news, sign-in, settings ----

int okay_launcher_news_count(okay_launcher* l) { return l ? (int)l->news.size() : 0; }

int okay_launcher_news(okay_launcher* l, int i, okay_news_info* out) {
    if (Bad(l, i, l ? l->news.size() : 0) || !out) return BadIndex();
    out->title = l->news[(std::size_t)i].title.c_str();
    out->line = l->news[(std::size_t)i].line.c_str();
    return OKAY_OK;
}

int okay_launcher_signed_in(okay_launcher* l) { return l && l->signedIn ? 1 : 0; }
const char* okay_launcher_username(okay_launcher* l) { return l ? l->username.c_str() : ""; }

char* okay_launcher_setting_get(okay_launcher* l, const char* key) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!l || !key) { Fail(OKAY_ERR_ARGUMENT, "null launcher or key"); return nullptr; }
        std::string value;
        if (!okayver::FindKeyInText(okayfile::ReadAll(l->Cfg()), key, &value)) { Fail(OKAY_ERR_NOT_FOUND, std::string(key) + " is not set"); return nullptr; }
        return okay::capi::Dup(value);
    });
}

int okay_launcher_setting_set(okay_launcher* l, const char* key, const char* value) {
    return Guard([&] {
        if (!l || !key || !*key || !value) return Fail(OKAY_ERR_ARGUMENT, "null launcher, key or value");
        const std::string k = key, v = value;
        if (k.find_first_of("=\r\n") != std::string::npos || v.find_first_of("\r\n") != std::string::npos)
            return Fail(OKAY_ERR_ARGUMENT, "a setting's key may not hold '=' or a line break, nor its value a line break");
        std::string err;
        const bool ok = okayfile::RewriteLocked(l->Cfg(), [&](std::string& text) { text = okayver::SetKeyInText(text, k, v); return true; }, &err);
        return ok ? (int)OKAY_OK : Fail(OKAY_ERR, "could not write launcher.cfg: " + err);
    });
}

// ---- downloads ----

int okay_launcher_download_add(okay_launcher* l, const char* url, const char* title) {
    try {
        if (!l || !l->queue || !url) { Fail(OKAY_ERR_ARGUMENT, "null launcher or url"); return -1; }
        const int id = l->queue->Add(url, title ? title : okaydl::FileNameFromUrl(url, "download"));
        l->ReadDownloads();
        return id;
    } catch (...) { Fail(OKAY_ERR, "internal error"); return -1; }
}

int okay_launcher_download_count(okay_launcher* l) { return l ? (int)l->downloads.size() : 0; }

int okay_launcher_download(okay_launcher* l, int i, okay_download_info* out) {
    if (Bad(l, i, l ? l->downloads.size() : 0) || !out) return BadIndex();
    const DownloadRow& d = l->downloads[(std::size_t)i];
    out->id = d.id;
    out->title = d.title.c_str();
    out->status = d.status.c_str();
    out->fraction = d.fraction;
    return OKAY_OK;
}

int okay_launcher_download_size(okay_launcher* l, int i, int64_t* received, int64_t* total) {
    if (Bad(l, i, l ? l->downloads.size() : 0)) return BadIndex();
    const DownloadRow& d = l->downloads[(std::size_t)i];
    if (received) *received = d.received;
    if (total) *total = d.total;
    return OKAY_OK;
}

int okay_launcher_download_cancel(okay_launcher* l, int id) {
    return Guard([&] {
        if (!l || !l->queue) return Fail(OKAY_ERR_ARGUMENT, "null launcher");
        const bool ok = l->queue->Cancel(id);
        l->ReadDownloads();
        return ok ? (int)OKAY_OK : Fail(OKAY_ERR_NOT_FOUND, "no download to cancel with that id");
    });
}

void okay_launcher_download_pump(okay_launcher* l) {
    try {
        if (!l || !l->queue) return;
        l->queue->Pump((double)okay::platform::TicksMs() / 1000.0);
        l->ReadDownloads();
    } catch (...) {}
}

// ---- one launcher at a time ----

int okay_launcher_hold_instance(okay_launcher* l) {
    return Guard([&] {
        if (!l) return Fail(OKAY_ERR_ARGUMENT, "null launcher");
        if (!l->instance) l->instance.reset(new okaylink::Instance());
        return l->instance->Hold(okaylink::Program::Launcher) ? 1 : 0;
    });
}

int okay_launcher_ask_show(okay_launcher* l) {
    return Guard([&] {
        if (!l) return Fail(OKAY_ERR_ARGUMENT, "null launcher");
        return okaylink::Ask(okaylink::Program::Launcher, "show", "", (long long)std::time(nullptr)) ? (int)OKAY_OK
                                                                                                  : Fail(OKAY_ERR, "could not leave a note for the running launcher");
    });
}

}  // extern "C"
