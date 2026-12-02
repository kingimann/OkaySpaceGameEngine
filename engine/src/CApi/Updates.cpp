// Engine C interface, the app's own updates over the internet (okay/CApi/okay.h okay_updates_*), for the OkaySpace app (rust/).
// Two parts, both from our own server only (the Supabase project the account uses; never GitHub, CLAUDE.md rule 19b):
//
//   The app versions list  releases/app/versions.json (+ versions.json.sig): the launcher's list format (schema 1) with an "app"
//                          section, one entry per platform ("ios-test", "android", "web"): the newest build, its notes, its file on
//                          our server with size and SHA-256, and the oldest build still supported. The signature is checked exactly
//                          as the launcher checks its own list (okayupdate::Check, the update key built in with
//                          OKAY_UPDATE_TRUSTED_KEYS; with no key built in an unsigned list is accepted, the launcher's transition
//                          rule). A download link is used only when it is a public file in our own "releases" bucket
//                          (IsServerPublicObjectUrl). Android: the package is downloaded, its size and SHA-256 checked, and only
//                          then handed to the system installer (okay::mobile::InstallPackage), which asks the person. iOS: an app
//                          may not download and run new program code (Apple's App Review guideline 2.5.2, and iOS code signing),
//                          so the program is only replaced by installing a new .ipa; the app opens its link.
//   The app's content      Live Updates (shared/GameContent.hpp okaycontent::LiveUpdates, unchanged) for the game id
//                          "okayspace-app" in the "game-content" bucket: text, pictures, templates and a live config (switches,
//                          a message). Signed manifest, every file's SHA-256, downloaded in the background, shown at the next start
//                          or a safe moment, rolled back when the app does not start twice with it (BeginLaunch / MarkLaunchGood).
//
// The list check and the package download run on one background thread of okay::thr (rule 21a: no <thread>/<mutex>); with
// `wait` they run on the caller's thread (tests, a pull to refresh). Written for this project from the launcher's own updater rules
// (launcher/UpdaterCore.hpp: no checksum, no install) and the Live Updates design note (docs/design/live_updates.md). Our own code.
#include "CApiInternal.hpp"

#include "AccountSetup.hpp"            // shared/: which server, the launcher's rule
#include "ContentHttpTransport.hpp"    // shared/: MakeTransport (file://, http(s)://)
#include "GameContent.hpp"             // shared/: okaycontent::LiveUpdates
#include "GameContentValidators.hpp"   // shared/: .okaylive / scripts checked before they are visible
#include "OkayThreads.hpp"             // shared/: okay::thr
#include "ProjectVersion.hpp"          // shared/: okayver::CompareVersions
#include "UpdateSignature.hpp"         // shared/: okayupdate::Check, BuiltInTrustedKeys
#include "okay/Backend/SupabaseRoutes.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // ChooseServerUrl
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/NativeHttp.hpp"

#include <ctime>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifndef OKAY_DEFAULT_ACCOUNT_URL
#define OKAY_DEFAULT_ACCOUNT_URL ""
#endif

namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;

namespace {

constexpr const char* kReleasesBucket = "releases";
constexpr const char* kContentBucket = "game-content";
constexpr const char* kListName = "app/versions.json";
constexpr const char* kAppGame = "okayspace-app";
constexpr std::uint64_t kMaxListBytes = 256 * 1024;
constexpr std::uint64_t kMaxPackageBytes = 1024ull * 1024 * 1024;

/// One platform's entry of the app versions list.
struct AppBuild {
    std::string version, date, notes, url, page, sha256, minimum;
    long long build = 0, minimumBuild = 0;
    std::uint64_t size = 0;
};

/// (version, build) against (version, build): <0, 0, >0. An empty version compares by build only.
int CompareBuild(const std::string& av, long long ab, const std::string& bv, long long bb) {
    if (!av.empty() && !bv.empty()) {
        const int c = okayver::CompareVersions(av, bv);
        if (c != 0) return c;
    }
    return ab < bb ? -1 : (ab > bb ? 1 : 0);
}

bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

std::string Str(const okay::json::Value& o, const char* k) {
    const okay::json::Value* v = o.Get(k);
    return v && v->IsString() ? v->string : std::string();
}
long long Int(const okay::json::Value& o, const char* k) {
    std::uint64_t n = 0;
    const okay::json::Value* v = o.Get(k);
    return v && v->AsIndex(n) ? static_cast<long long>(n) : 0;
}

/// Read the list and pick `platform`'s entry. False with `why` for a list that cannot be used at all; true with `found` false
/// when it simply has no build for this platform.
bool ParseList(const std::string& text, const std::string& platform, AppBuild& out, bool& found, std::string& why) {
    found = false;
    okay::json::Value v;
    std::string perr;
    if (!okay::json::Parse(text, v, &perr) || !v.IsObject()) { why = "the app versions list is not JSON" + (perr.empty() ? "" : " (" + perr + ")"); return false; }
    if (Int(v, "schema") != 1) { why = "the app versions list has an unknown format (schema is not 1)"; return false; }
    const okay::json::Value* app = v.Get("app");
    if (!app || !app->IsObject()) return true;
    const okay::json::Value* e = app->Get(platform);
    if (!e || !e->IsObject()) return true;
    out.version = Str(*e, "version");
    out.build = Int(*e, "build");
    out.date = Str(*e, "date");
    out.notes = Str(*e, "notes");
    out.url = Str(*e, "url");
    out.page = Str(*e, "page");
    out.sha256 = Str(*e, "sha256");
    out.minimum = Str(*e, "minimum");
    out.minimumBuild = Int(*e, "minimumBuild");
    std::uint64_t sz = 0;
    if (const okay::json::Value* s = e->Get("size")) s->AsIndex(sz);
    out.size = sz;
    if (out.version.empty() && out.build <= 0) { why = "the app versions list's entry for " + platform + " has no version or build"; return false; }
    found = true;
    return true;
}

/// Answers GETs of our server through the caller's function (okay_updates_set_http) or the engine's HTTP client, or from a local
/// folder for a "file://" server (tests, screenshots).
struct Fetcher {
    okay_http_fn fn = nullptr;
    void* user = nullptr;
    /// GET `url`; with `outFile` the body goes to that file. Returns the status (0 = not reached, `err` says why).
    int Get(const std::string& url, std::string& body, const std::string& outFile, std::string& err) const {
        body.clear();
        const std::string folder = okaycontent::FileUrlFolder(url);
        if (!folder.empty()) {
            std::error_code ec;
            const fs::path p = fs::u8path(folder);
            if (!fs::is_regular_file(p, ec)) return 404;
            if (!outFile.empty()) { if (!okay::CopyFileOver(p, fs::u8path(outFile), ec)) { err = ec.message(); return 0; } return 200; }
            body = okaycontent::SlurpFile(folder);
            return 200;
        }
        if (fn) {
            const okay::http::Result r = okay::capi::CallHttpFn(fn, user, "GET", url, std::string(), std::string());
            if (!r.reached) { err = r.error; return 0; }
            if (!outFile.empty()) {
                std::ofstream o(fs::u8path(outFile), std::ios::binary | std::ios::trunc);
                o.write(r.body.data(), static_cast<std::streamsize>(r.body.size()));
                if (!o) { err = "could not write the download"; return 0; }
            } else body = r.body;
            return static_cast<int>(r.status);
        }
        const okay::http::Result r = okay::http::Request("GET", url, {"Cache-Control: no-cache"}, std::string(), std::string(), outFile, 60000);
        if (!r.reached) { err = r.error.empty() ? "could not reach the server" : r.error; return 0; }
        body = r.body;
        return static_cast<int>(r.status);
    }
};

/// A Live Updates storage provider over the caller's function (okay_updates_set_http): the tests' fake server.
class FnTransport : public okaycontent::Transport {
public:
    FnTransport(Fetcher f, std::string base) : m_f(f), m_base(std::move(base)) {}
    okaycontent::GetResult Get(const std::string& name, std::uint64_t, std::uint64_t maxBytes, const okaycontent::GetHandlers& h) override {
        okaycontent::GetResult r;
        std::string body, err;
        const int status = m_f.Get(okaycontent::JoinUrl(m_base, name), body, std::string(), err);
        if (status == 0) { r.error = err; return r; }
        okaycontent::GetHead head;
        head.status = status;
        head.totalSize = body.size();
        if (h.onHead && !h.onHead(head)) { r.aborted = true; return r; }
        if (status == 200) {
            if (maxBytes && body.size() > maxBytes) { r.error = "the body is larger than allowed"; return r; }
            if (h.onData && !body.empty() && !h.onData(reinterpret_cast<const std::uint8_t*>(body.data()), body.size())) { r.aborted = true; return r; }
        }
        r.reached = true;
        return r;
    }
    const char* Describe() const override { return "app-http"; }

private:
    Fetcher m_f;
    std::string m_base;
};

}  // namespace

struct okay_updates {
    fs::path data;
    std::string platform, version;
    long long build = 0;
    std::string server;        // "https://<project>.supabase.co" or "file:///folder" ("" = none: everything is off)
    std::string keys;          // the update key(s): the list's signature and the content's
    Fetcher fetch;

    // the versions list and the package (written by the worker before `done`, read after it on the caller's thread)
    int state = OKAY_UPDATE_NONE;
    AppBuild latest;
    bool listed = false;
    std::string message, file;
    okay::thr::Thread* thread = nullptr;
    okay::thr::AtomicInt done, progress;   // progress in thousandths while downloading
    enum class Job { None, Check, Download } job = Job::None;
    int jobState = OKAY_UPDATE_NONE;
    AppBuild jobLatest;
    bool jobListed = false;
    std::string jobMessage, jobFile;

    // the app's content (Live Updates)
    std::unique_ptr<okaycontent::LiveUpdates> live;
    okaycontent::Overlay overlay;
    okaycontent::LiveConfig config;
    okaycontent::StartOutcome started;
    bool rolledBack = false;
    std::string contentMessage;
    std::vector<std::string> contentLog;   // the newest Live Updates lines (game thread only)

    // strings okay_updates_info / okay_updates_content_info hand out (valid until the next call of the same family)
    std::string sVersion, sDate, sNotes, sUrl, sSha, sMinimum, sMessage, sFile, sContentMessage;

    bool Off() const { return platform == "web" || server.empty(); }
    std::string ListUrl() const {
        if (server.rfind("file://", 0) == 0) return okaycontent::JoinUrl(server, std::string(kReleasesBucket) + "/" + kListName);
        return server + okay::backend::supabase::routes::StoragePublic(kReleasesBucket, kListName);
    }
    std::string ContentUrl() const {
        if (server.rfind("file://", 0) == 0) return okaycontent::JoinUrl(server, std::string(kContentBucket) + "/" + kAppGame) + "/";
        return server + okay::backend::supabase::routes::StoragePublic(kContentBucket, std::string(kAppGame) + "/");
    }
    /// A download link we may use: a public file of our own releases bucket (or, for a file:// server, a file under it).
    bool OwnLink(const std::string& url) const {
        if (server.rfind("file://", 0) == 0) return url.rfind(server + "/", 0) == 0 && url.find("..") == std::string::npos;
        return okay::backend::supabase::routes::IsServerPublicObjectUrl(server, kReleasesBucket, url);
    }
    fs::path PackageDir() const { return data / "app-updates"; }

    void Wait() {
        if (thread) { okay::thr::WaitThread(thread, nullptr); thread = nullptr; }
    }
    /// The worker finished: take its result (caller's thread).
    bool Take() {
        if (!thread || !okay::thr::AtomicGet(&done)) return false;
        Wait();
        if (job == Job::Check) { latest = jobLatest; listed = jobListed; }
        state = jobState;
        message = jobMessage;
        if (job == Job::Download) file = jobFile;
        job = Job::None;
        return true;
    }

    // ---- the work (the worker thread, or the caller's with `wait`) ----
    void DoCheck() {
        AppBuild b;
        bool found = false;
        std::string body, sig, err, why;
        const int st = fetch.Get(ListUrl(), body, std::string(), err);
        if (st == 0) { Result(OKAY_UPDATE_FAILED, "Could not check for app updates (" + err + "). Check your connection and pull to try again."); return; }
        if (st == 404) { Result(OKAY_UPDATE_UP_TO_DATE, "No app builds are published yet."); return; }
        if (st != 200) { Result(OKAY_UPDATE_FAILED, "The update server answered " + std::to_string(st) + ". Pull to try again later."); return; }
        if (body.size() > kMaxListBytes) { Result(OKAY_UPDATE_FAILED, "The app versions list is too large; it was not read."); return; }
        if (!keys.empty()) {
            const int ss = fetch.Get(ListUrl() + ".sig", sig, std::string(), err);
            if (ss != 200) sig.clear();
        }
        const okayupdate::Verdict v = okayupdate::Check(keys, body, sig);
        if (!v.Accepts()) {
            Result(OKAY_UPDATE_FAILED, "App update refused: the app versions list is not signed by our update key. Nothing was downloaded.");
            return;
        }
        if (!ParseList(body, platform, b, found, why)) { Result(OKAY_UPDATE_FAILED, "Could not read the app versions list: " + why + "."); return; }
        jobListed = found;
        jobLatest = b;
        if (!found) { Result(OKAY_UPDATE_UP_TO_DATE, "No app build for this device is listed yet."); return; }
        const bool required = (!b.minimum.empty() || b.minimumBuild > 0) && CompareBuild(version, build, b.minimum, b.minimumBuild) < 0;
        const bool newer = CompareBuild(b.version, b.build, version, build) > 0;
        if (required) { Result(OKAY_UPDATE_REQUIRED, "This version of the app is no longer supported. Install the new version to keep using it."); return; }
        if (newer) { Result(OKAY_UPDATE_AVAILABLE, "Version " + b.version + " (build " + std::to_string(b.build) + ") is available."); return; }
        Result(OKAY_UPDATE_UP_TO_DATE, "You have the newest version.");
    }

    void DoDownload() {
        const AppBuild& b = latest;
        jobFile.clear();
        if (!IsHex64(b.sha256)) { Result(OKAY_UPDATE_FAILED, "The new version has no checksum in the app versions list, so it was not downloaded."); return; }
        if (!OwnLink(b.url)) { Result(OKAY_UPDATE_FAILED, "The new version's link is not on our own update server, so it was not downloaded."); return; }
        if (b.size == 0 || b.size > kMaxPackageBytes) { Result(OKAY_UPDATE_FAILED, "The new version's size in the app versions list is not usable."); return; }
        std::error_code ec;
        fs::create_directories(PackageDir(), ec);
        const std::string name = "OkaySpace-" + std::to_string(b.build > 0 ? b.build : 0) + ".apk";
        const fs::path dest = PackageDir() / name;
        fs::path part = dest;
        part += ".part";
        // already downloaded and still matching: use it
        if (fs::is_regular_file(dest, ec) && fs::file_size(dest, ec) == b.size && okaycontent::detail::FileSha256Hex(dest) == b.sha256) {
            jobFile = dest.u8string();
            Result(OKAY_UPDATE_READY, "The new version is downloaded and checked.");
            return;
        }
        fs::remove(part, ec);
        std::string body, err;
        const int st = fetch.Get(b.url, body, part.u8string(), err);
        if (st != 200) {
            fs::remove(part, ec);
            Result(OKAY_UPDATE_FAILED, st == 0 ? "The download did not finish (" + err + "). Nothing was installed." : "The update server answered " + std::to_string(st) + ". Nothing was installed.");
            return;
        }
        okay::thr::AtomicSet(&progress, 900);
        const std::uint64_t got = fs::is_regular_file(part, ec) ? fs::file_size(part, ec) : 0;
        if (got != b.size || okaycontent::detail::FileSha256Hex(part) != b.sha256) {
            fs::remove(part, ec);
            Result(OKAY_UPDATE_FAILED, "The downloaded file is not the published one (its size or SHA-256 does not match), so it was thrown away. Nothing was installed.");
            return;
        }
        fs::remove(dest, ec);
        fs::rename(part, dest, ec);
        if (ec) { fs::remove(part, ec); Result(OKAY_UPDATE_FAILED, "Could not keep the downloaded file: " + ec.message()); return; }
        // older downloads go
        for (fs::directory_iterator it(PackageDir(), ec), end; !ec && it != end; it.increment(ec))
            if (it->path() != dest) { std::error_code e2; fs::remove(it->path(), e2); }
        jobFile = dest.u8string();
        okay::thr::AtomicSet(&progress, 1000);
        Result(OKAY_UPDATE_READY, "The new version is downloaded and checked.");
    }

    void Result(int st, const std::string& msg) { jobState = st; jobMessage = msg; }

    static int Main(void* p) {
        okay_updates* u = static_cast<okay_updates*>(p);
        if (u->job == Job::Check) u->DoCheck(); else u->DoDownload();
        okay::thr::AtomicSet(&u->done, 1);
        return 0;
    }
    int Start(Job j, bool wait) {
        if (thread) return Fail(OKAY_ERR_REFUSED, "an update check or download is already running");
        job = j;
        jobState = OKAY_UPDATE_NONE;
        jobMessage.clear();
        jobListed = listed;
        jobLatest = latest;
        okay::thr::AtomicSet(&done, 0);
        okay::thr::AtomicSet(&progress, 0);
        state = j == Job::Check ? OKAY_UPDATE_CHECKING : OKAY_UPDATE_DOWNLOADING;
        if (wait) {
            if (j == Job::Check) DoCheck(); else DoDownload();
            if (j == Job::Check) { latest = jobLatest; listed = jobListed; } else file = jobFile;
            state = jobState;
            message = jobMessage;
            job = Job::None;
            return OKAY_OK;
        }
        thread = okay::thr::CreateThread(&okay_updates::Main, "app-updates", this);
        if (!thread) { state = OKAY_UPDATE_FAILED; message = "Could not start the update check."; return Fail(OKAY_ERR, message); }
        return OKAY_OK;
    }

    // ---- content ----
    okaycontent::GameContentConfig ContentConfig() const {
        okaycontent::GameContentConfig c;
        c.url = ContentUrl();
        c.game = kAppGame;
        c.keys = keys;
        c.apply = okaycontent::ApplyWhen::AtLoadingScreen;   // a safe moment (okay_updates_content_apply) or the next start
        c.checkMinutes = 30;
        return c;
    }
};

extern "C" {

okay_updates* okay_updates_open(const char* dataDir, const char* platform, const char* version, int build) {
    return okay::capi::GuardPtr<okay_updates>([&]() -> okay_updates* {
        if (!platform || !*platform) { Fail(OKAY_ERR_ARGUMENT, "no platform (ios-test, android, web or desktop)"); return nullptr; }
        std::unique_ptr<okay_updates> u(new okay_updates());
        u->data = okay::capi::DataFolder(dataDir);
        u->platform = platform;
        u->version = version ? version : "";
        u->build = build;
        // the app's update server: an override for tests and screenshots, else the account's server (the launcher's rule)
        std::string server = okayaccountsetup::FromEnvOrFile(u->data, "OKAY_APP_UPDATE_SERVER", "app_update_server.txt");
        if (server.rfind("file://", 0) != 0)
            server = okay::account::detail::ChooseServerUrl(okayaccountsetup::FromEnvOrFile(u->data, "OKAY_ACCOUNT_SERVER", "account_server.txt"),
                                                            OKAY_DEFAULT_ACCOUNT_URL);
        while (!server.empty() && server.back() == '/') server.pop_back();
        u->server = server;
        u->keys = okayupdate::BuiltInTrustedKeys();
        if (u->Off()) { u->state = OKAY_UPDATE_OFF; u->message = u->platform == "web" ? "The browser version updates by itself." : "This build has no update server."; }
        return u.release();
    });
}

void okay_updates_close(okay_updates* u) {
    if (!u) return;
    u->Wait();
    if (u->live) u->live->Stop();
    delete u;
}

int okay_updates_set_http(okay_updates* u, okay_http_fn fn, void* user) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (u->thread) return Fail(OKAY_ERR_REFUSED, "a check or download is running");
        u->fetch.fn = fn;
        u->fetch.user = user;
        return (int)OKAY_OK;
    });
}

int okay_updates_set_server(okay_updates* u, const char* serverUrl, const char* trustedKeys) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (u->thread || u->live) return Fail(OKAY_ERR_REFUSED, "set the server before the first check");
        if (serverUrl) {
            std::string s = serverUrl;
            while (!s.empty() && s.back() == '/') s.pop_back();
            if (!s.empty() && s.rfind("https://", 0) != 0 && s.rfind("http://", 0) != 0 && s.rfind("file://", 0) != 0)
                return Fail(OKAY_ERR_ARGUMENT, "the server must be an http(s):// or file:// address");
            u->server = s;
        }
        if (trustedKeys) u->keys = trustedKeys;
        u->state = u->Off() ? OKAY_UPDATE_OFF : OKAY_UPDATE_NONE;
        u->message = u->Off() ? "This build has no update server." : "";
        return (int)OKAY_OK;
    });
}

int okay_updates_check(okay_updates* u, int wait) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (u->Off()) return (int)OKAY_OK;   // the state says OFF and why
        return u->Start(okay_updates::Job::Check, wait != 0);
    });
}

int okay_updates_poll(okay_updates* u) {
    return Guard([&] {
        if (!u) return 0;
        return u->Take() ? 1 : 0;
    });
}

int okay_updates_info(okay_updates* u, okay_app_update_info* out) {
    return Guard([&] {
        if (!u || !out) return Fail(OKAY_ERR_ARGUMENT, "null updater or info");
        u->sVersion = u->latest.version;
        u->sDate = u->latest.date;
        u->sNotes = u->latest.notes;
        u->sUrl = u->latest.page.empty() ? u->latest.url : u->latest.page;
        u->sSha = u->latest.sha256;
        u->sMinimum = u->latest.minimum;
        u->sMessage = u->message;
        u->sFile = u->file;
        out->state = u->state;
        out->listed = u->listed ? 1 : 0;
        out->version = u->sVersion.c_str();
        out->build = static_cast<int>(u->latest.build);
        out->date = u->sDate.c_str();
        out->notes = u->sNotes.c_str();
        out->url = u->sUrl.c_str();
        out->sha256 = u->sSha.c_str();
        out->size = static_cast<int64_t>(u->latest.size);
        out->minimum = u->sMinimum.c_str();
        out->minimum_build = static_cast<int>(u->latest.minimumBuild);
        out->progress = u->state == OKAY_UPDATE_DOWNLOADING ? static_cast<float>(okay::thr::AtomicGet(&u->progress)) / 1000.0f : 0.0f;
        out->message = u->sMessage.c_str();
        out->file = u->sFile.c_str();
        out->can_install = u->platform == "android" ? 1 : 0;
        return (int)OKAY_OK;
    });
}

int okay_updates_download(okay_updates* u, int wait) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (u->platform != "android") return Fail(OKAY_ERR_REFUSED, "only the Android app downloads its new version itself; open the link instead");
        if (!u->listed || (u->state != OKAY_UPDATE_AVAILABLE && u->state != OKAY_UPDATE_REQUIRED && u->state != OKAY_UPDATE_FAILED && u->state != OKAY_UPDATE_READY))
            return Fail(OKAY_ERR_REFUSED, "there is no new version to download (check first)");
        return u->Start(okay_updates::Job::Download, wait != 0);
    });
}

int okay_updates_install(okay_updates* u) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (!u->listed) return Fail(OKAY_ERR_REFUSED, "there is no new version (check first)");
        const std::string link = u->latest.page.empty() ? u->latest.url : u->latest.page;
        if (u->platform == "android") {
            if (u->state != OKAY_UPDATE_READY || u->file.empty()) return Fail(OKAY_ERR_REFUSED, "download and check the new version first");
            // the file is checked again right before it is handed over (it sits in the app's own folder, but cheaply sure)
            std::error_code ec;
            const fs::path f = fs::u8path(u->file);
            if (!fs::is_regular_file(f, ec) || fs::file_size(f, ec) != u->latest.size || okaycontent::detail::FileSha256Hex(f) != u->latest.sha256) {
                u->state = OKAY_UPDATE_FAILED;
                u->message = "The downloaded file changed since it was checked, so it was not installed. Download it again.";
                return Fail(OKAY_ERR_REFUSED, u->message);
            }
            if (okay::mobile::InstallPackage(u->file)) {
                u->message = "Android's installer is open: confirm there to install the new version.";
                return (int)OKAY_OK;
            }
            u->message = "Android's installer could not be opened. Allow OkaySpace to install apps (Settings > Apps > Special app access > Install unknown apps), then try again.";
            return Fail(OKAY_ERR_REFUSED, u->message);
        }
        if (!u->OwnLink(link)) return Fail(OKAY_ERR_REFUSED, "the new version's link is not on our own update server");
        if (okay::mobile::OpenUrl(link)) {
            u->message = u->platform.rfind("ios", 0) == 0
                             ? "Safari is downloading the new version. Install it with Sideloadly from your computer, as before (until the app is on TestFlight)."
                             : "The download link is open.";
            return (int)OKAY_OK;
        }
        u->message = "Could not open the download link here. Its address is " + link;
        return Fail(OKAY_ERR_REFUSED, u->message);
    });
}

// ---- the app's content ----------------------------------------------------------------------------------------------------------

int okay_updates_content_start(okay_updates* u) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (u->live) return (int)OKAY_OK;
        if (u->Off()) { u->contentMessage = "Content updates are off here."; return (int)OKAY_OK; }
        u->live.reset(new okaycontent::LiveUpdates());
        okaycontent::LiveUpdates::Options o;
        o.contentRoot = (u->data / "app-content").u8string();
        o.installRoot = std::string();
        o.appVersion = u->version;
        o.validate = okaycontent::ValidateContentFile;
        o.log = [u](const std::string& s) {
            u->contentMessage = s;
            u->contentLog.push_back(s);
            if (u->contentLog.size() > 32) u->contentLog.erase(u->contentLog.begin());
        };
        o.sleepMs = [](int ms) { okay::thr::SleepMs(ms); };
        o.overlay = &u->overlay;
        o.liveConfig = &u->config;
        o.goodAfterSeconds = 5.0f;
        o.maxFailedStarts = 2;
        if (u->fetch.fn) o.transport.reset(new FnTransport(u->fetch, u->ContentUrl()));
        const okaycontent::GameContentConfig cfg = u->ContentConfig();
        std::error_code ec;
        fs::create_directories(fs::u8path(o.contentRoot), ec);
        // Start runs the start-up guard (BeginLaunch): a version the app did not start with twice is rolled back, and it says so
        u->contentLog.clear();
        u->started = u->live->Start(cfg, std::move(o), static_cast<std::uint64_t>(std::time(nullptr)));
        for (const std::string& l : u->contentLog) if (l.find("rolled back to version") != std::string::npos) u->rolledBack = true;
        if (!u->started.line.empty()) u->contentMessage = u->started.line;
        return (int)OKAY_OK;
    });
}

int okay_updates_content_tick(okay_updates* u, float dt) {
    return Guard([&] {
        if (!u || !u->live) return 0;
        const okaycontent::LiveApplied a = u->live->Tick(dt, static_cast<std::uint64_t>(std::time(nullptr)));
        if (a.message.size()) u->contentMessage = a.message;
        return a.applied ? 1 : 0;
    });
}

int okay_updates_content_check(okay_updates* u, int wait) {
    return Guard([&] {
        if (!u) return Fail(OKAY_ERR_ARGUMENT, "null updater");
        if (!u->live) return Fail(OKAY_ERR_REFUSED, "content updates are not started (okay_updates_content_start)");
        if (!u->live->Enabled()) return (int)OKAY_OK;
        u->live->CheckNow();
        u->live->Tick(0.0f, static_cast<std::uint64_t>(std::time(nullptr)));   // starts the check
        if (wait) u->live->WaitForCheck();
        return (int)OKAY_OK;
    });
}

int okay_updates_content_apply(okay_updates* u) {
    return Guard([&] {
        if (!u || !u->live) return 0;
        const okaycontent::LiveApplied a = u->live->AtLoad(static_cast<std::uint64_t>(std::time(nullptr)));
        if (a.message.size()) u->contentMessage = a.message;
        return a.applied ? 1 : 0;
    });
}

int okay_updates_content_mark_good(okay_updates* u) {
    return Guard([&] {
        if (!u || !u->live) return 0;
        u->live->MarkGood();
        return 1;
    });
}

int okay_updates_content_info(okay_updates* u, okay_content_info* out) {
    return Guard([&] {
        if (!u || !out) return Fail(OKAY_ERR_ARGUMENT, "null updater or info");
        u->sContentMessage = u->live && !u->live->Message().empty() ? u->live->Message() : u->contentMessage;
        out->state = u->live ? static_cast<int>(u->live->State()) : 0;
        out->version = u->live ? static_cast<int64_t>(u->live->Version()) : 0;
        out->pending = u->live ? static_cast<int64_t>(u->live->PendingVersion()) : 0;
        out->progress = u->live ? u->live->Progress() : 1.0f;
        out->rolled_back = u->rolledBack ? 1 : 0;
        out->message = u->sContentMessage.c_str();
        return (int)OKAY_OK;
    });
}

char* okay_updates_content_file(okay_updates* u, const char* name) {
    if (!u || !name || !u->live) return nullptr;
    try {
        const std::string p = u->overlay.Find(name);
        return p.empty() ? nullptr : okay::capi::Dup(p);
    } catch (...) {
        return nullptr;
    }
}

char* okay_updates_config(okay_updates* u, const char* key) {
    if (!u || !key) return nullptr;
    try {
        const std::string none = "\x01";
        const std::string v = u->config.Get(key, static_cast<std::uint64_t>(std::time(nullptr)), none);
        return v == none ? nullptr : okay::capi::Dup(v);
    } catch (...) {
        return nullptr;
    }
}

}  // extern "C"
