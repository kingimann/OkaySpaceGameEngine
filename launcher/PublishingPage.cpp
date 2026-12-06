// Admin > Publishing (PublishingPage.hpp): the Publishing Manager's page. Everything it does is the Publishing Manager core
// (launcher/Publishing/, okaypub); this file draws it, keeps the catalog in <config>/publishing/products.json, and runs network
// and file work on one worker thread at a time, like Admin > Official game (no <mutex>/<thread>: okay::thr, CLAUDE.md rule 21a).
// Labels follow rule 19f: everyday words, with Steam's own term in the tooltip.
//
// Dev screenshot hooks (OKAY_UI_DEMO_USER only; demo data is never shown or saved in normal use):
//   OKAY_UI_DEMO_ADSUB=9 opens this page; OKAY_UI_DEMO_PUBVIEW picks a view: overview, setup, builds, upload, golive, store,
//   wizard, features, connection, activity; OKAY_UI_DEMO_PUBSCROLL=<pixels> scrolls the page down.
#include "PublishingPage.hpp"

#include "NavIcons.hpp"      // FitButtonW, UiPx, SlateCombo
#include "OkayTheme.hpp"
#include "PageLayout.hpp"    // okay::launcherlayout::Flow
#include "FileDialog.hpp"
#include "FileLock.hpp"     // okayfile::ReadAll (the activity log)
#include "Publishing/Publishing.hpp"
#include "okay/Backend/Transport.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"   // okay::str::SplitTrimmed, LowerAscii
#include "okay/Platform/Account/AccountService.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <sstream>

namespace okl {

namespace {

namespace pub = okaypub;
namespace ps = okaypub::steam;

// ---------------------------------------------------------------------------------------------------------------------
// Shared state: the worker's results, handed to the page under a mutex.
// ---------------------------------------------------------------------------------------------------------------------
enum JobKind { J_None, J_Perms, J_ListApps, J_History, J_SetLiveBeta, J_SetLiveConfirmed, J_Schema, J_Diagnose, J_Install, J_Check };

struct JobArgs {
    int kind = J_None;
    pub::Product product;              // a copy: the worker never touches the page's catalog
    ps::GoLivePlan plan;
    ps::Confirmation confirm;
    std::string branch, description;
    std::uint64_t buildId = 0;
    std::string configDir;
};

struct Results {
    // Permissions (publishing_can).
    bool permsKnown = false, canView = false, canUpload = false, canGoLive = false, canSecrets = false;
    std::string permsWhy;
    // Per product id.
    std::map<std::string, std::vector<ps::BuildInfo>> builds;
    std::map<std::string, std::vector<ps::BetaInfo>> betas;
    std::map<std::string, std::string> historyError;
    std::map<std::string, std::string> waitingMobile;   // product id -> plan summary while Steam waits for the phone
    std::vector<ps::AppEntry> apps; bool appsLoaded = false;
    std::vector<ps::AchievementDef> achievements; std::vector<ps::StatDef> stats; bool schemaLoaded = false;
    std::vector<ps::Diagnostic> diagnostics;
    ps::CheckResult check; bool checkDone = false;
    std::string installedPath;
    // A job ended: the page shows this.
    std::string toast; int toastKind = 0;
    bool saveHistory = false; pub::BuildRecord historyLine; std::string historyFor;
};

okay::thr::Mutex* g_pubMutex = nullptr;
okay::thr::Thread* g_pubThread = nullptr;
Results g_pubRes;                        // (guarded)
volatile bool g_pubBusy = false;
std::string g_pubBusyWhat;               // (main thread only)

template <class F> void Locked(F fn) { okay::thr::LockMutex(g_pubMutex); fn(); okay::thr::UnlockMutex(g_pubMutex); }

fs::path ConfigDir() { return okay::account::DefaultConfigDir(fs::path(g_exeDir)); }

// The audit hook: every event goes into the local log at once (the Activity view reads it), and to the server's
// log_publishing_action on a short-lived thread, so the page never waits on the network.
struct AuditSend { pub::AuditEvent e; };
int AuditWorker(void* p) {
    std::unique_ptr<AuditSend> a(static_cast<AuditSend*>(p));
    try {
        okay::account::AccountService acct(fs::path(g_pollCfgDir), g_pollUrl, g_pollKey);
        pub::RpcAuditSink rpc(pub::AccountPoster(acct), nullptr);
        if (!rpc.Record(a->e)) Locked([&] { g_pubRes.toast = "Not in the server's audit log yet: " + rpc.LastError(); g_pubRes.toastKind = 2; });
    } catch (...) {}
    return 0;
}
class PageAuditSink final : public pub::AuditSink {
public:
    bool demo = false;
    bool Record(const pub::AuditEvent& e) override {
        if (demo) return true;   // demo screenshots never write a log
        bool ok = false;
        Locked([&] {   // the page and the worker both record: one writer at a time
            pub::FileAuditSink file(pub::AuditLogFile(ConfigDir()));
            ok = file.Record(e);
            if (!ok) lastError_ = file.LastError();
        });
        if (okay::thr::Thread* t = okay::thr::CreateThread(AuditWorker, "okay-pub-audit", new AuditSend{e})) okay::thr::DetachThread(t);
        return ok;
    }
};
PageAuditSink g_audit;
std::string g_signedInAs;   // the admin's account name, for the build history (main thread)

// ---------------------------------------------------------------------------------------------------------------------
// The worker: one job at a time.
// ---------------------------------------------------------------------------------------------------------------------
int PubWorker(void* p) {
    std::unique_ptr<JobArgs> j(static_cast<JobArgs*>(p));
    Results r;   // only the parts this job fills are copied back
    std::string toast; int kind = 1;
    const fs::path cfg = fs::u8path(j->configDir);
    try {
        okay::account::AccountService acct(fs::path(g_pollCfgDir), g_pollUrl, g_pollKey);
        okay::backend::HttpTransport http;
        ps::WebApi api(http, pub::LoadSecret(cfg, pub::SecretKind::SteamWebApiKey));
        const bool haveKey = pub::HasSecret(cfg, pub::SecretKind::SteamWebApiKey);
        const std::string noKey = "Save the Steamworks publisher key on the Connection page first.";
        switch (j->kind) {
        case J_Perms: {
            const pub::RpcPoster post = pub::AccountPoster(acct);
            std::string why;
            r.canView = pub::CanDo(post, pub::Permission::View, &why);
            if (!r.canView) r.permsWhy = why;
            r.canUpload = r.canView && pub::CanDo(post, pub::Permission::Upload);
            r.canGoLive = r.canView && pub::CanDo(post, pub::Permission::GoLive);
            r.canSecrets = r.canView && pub::CanDo(post, pub::Permission::Secrets);
            r.permsKnown = true;
            Locked([&] { g_pubRes.permsKnown = true; g_pubRes.canView = r.canView; g_pubRes.canUpload = r.canUpload;
                         g_pubRes.canGoLive = r.canGoLive; g_pubRes.canSecrets = r.canSecrets; g_pubRes.permsWhy = r.permsWhy; });
            break;
        }
        case J_ListApps: {
            if (!haveKey) { toast = noKey; kind = 2; break; }
            const ps::ApiResult a = api.ListApps(r.apps);
            if (!a.ok) { toast = a.error; kind = 2; }
            else toast = "Steam lists " + std::to_string(r.apps.size()) + " app(s) for this key.";
            g_audit.Record({pub::kActConnect, "steam", {{"apps", std::to_string(r.apps.size())}}, a.ok ? "ok" : "failed", 0});
            Locked([&] { g_pubRes.apps = r.apps; g_pubRes.appsLoaded = a.ok; });
            break;
        }
        case J_History: {
            if (!haveKey) { toast = noKey; kind = 2; break; }
            std::vector<ps::BuildInfo> b; std::vector<ps::BetaInfo> be;
            const ps::ApiResult a = api.GetBuilds(j->product.steam.appId, 20, b);
            const ps::ApiResult c = a.ok ? api.GetBetas(j->product.steam.appId, be) : a;
            const std::string err = !a.ok ? a.error : !c.ok ? c.error : std::string();
            if (!err.empty()) { toast = err; kind = 2; } else toast = "Build history updated from Steam.";
            Locked([&] { g_pubRes.builds[j->product.id] = b; g_pubRes.betas[j->product.id] = be; g_pubRes.historyError[j->product.id] = err; });
            break;
        }
        case J_SetLiveBeta: {
            if (!haveKey) { toast = noKey; kind = 2; break; }
            const ps::ApiResult a = api.SetBuildLiveBeta(j->product.steam.appId, j->buildId, j->branch, j->description);
            g_audit.Record({pub::kActGoLiveBeta, pub::SteamTarget(j->product.steam.appId, j->buildId), {{"branch", j->branch}}, a.ok ? "ok" : "failed", 0});
            if (!a.ok) { toast = a.error; kind = 2; break; }
            toast = "Build " + std::to_string(j->buildId) + " is live on the test branch \"" + j->branch + "\".";
            r.saveHistory = true;
            r.historyLine.appId = j->product.steam.appId; r.historyLine.buildId = j->buildId; r.historyLine.branchSetLive = j->branch;
            r.historyLine.result = "set_live"; r.historyLine.at = (std::int64_t)std::time(nullptr); r.historyLine.description = j->description;
            break;
        }
        case J_SetLiveConfirmed: {
            if (!haveKey) { toast = noKey; kind = 2; break; }
            const ps::ApiResult a = api.SetBuildLiveConfirmed(j->plan, j->confirm, j->product.steam.steamId, j->description);
            g_audit.Record({j->plan.rollback ? pub::kActGoLiveRollback : pub::kActGoLiveDefault, pub::SteamTarget(j->plan.appId, j->plan.buildId),
                            {{"branch", j->plan.branch}, {"replaces", std::to_string(j->plan.replacesBuildId)},
                             {"result", a.pendingMobileConfirmation ? "waiting_for_phone" : a.ok ? "live" : "failed"}},
                            a.ok ? "ok" : "failed", 0});
            if (!a.ok) { toast = a.error; kind = 2; break; }
            if (a.pendingMobileConfirmation) {
                toast = "Steam is waiting for you to approve this in the Steam Mobile app.";
                Locked([&] { g_pubRes.waitingMobile[j->product.id] = j->plan.summary; });
            } else {
                toast = j->plan.rollback ? "Rolled back: build " + std::to_string(j->plan.buildId) + " is live on " + j->plan.branch + "."
                                         : "Build " + std::to_string(j->plan.buildId) + " is live on " + j->plan.branch + ".";
            }
            r.saveHistory = true;
            r.historyLine.appId = j->plan.appId; r.historyLine.buildId = j->plan.buildId; r.historyLine.branchSetLive = j->plan.branch;
            r.historyLine.result = j->plan.rollback ? "rollback" : "set_live"; r.historyLine.at = (std::int64_t)std::time(nullptr);
            r.historyLine.description = a.pendingMobileConfirmation ? "waiting for mobile confirmation" : j->description;
            break;
        }
        case J_Schema: {
            if (!haveKey) { toast = noKey; kind = 2; break; }
            const ps::ApiResult a = api.GetSchema(j->product.steam.appId, r.achievements, r.stats);
            if (!a.ok) { toast = a.error; kind = 2; }
            else toast = "Steam has " + std::to_string(r.achievements.size()) + " achievement(s) and " + std::to_string(r.stats.size()) + " stat(s) published.";
            Locked([&] { g_pubRes.achievements = r.achievements; g_pubRes.stats = r.stats; g_pubRes.schemaLoaded = a.ok; });
            break;
        }
        case J_Check:
        case J_Diagnose: {
            const ps::ToolLocation tool = ps::FindSteamCmd(j->product.steam.steamcmdPath, pub::ToolsDir(cfg));
            ps::CheckResult run;
            if (!tool.path.empty()) run = ps::RunCheck(tool.path, 180000);   // the first start updates itself: allow minutes
            if (j->kind == J_Check) {
                toast = tool.path.empty() ? "SteamCMD was not found." : run.finished && (run.exitCode == 0 || run.exitCode == 7) ? "SteamCMD starts and quits normally."
                                                                                                                                 : "SteamCMD did not start properly: see the diagnostics.";
                kind = tool.path.empty() || !run.finished ? 2 : 1;
                Locked([&] { g_pubRes.check = run; g_pubRes.checkDone = true; });
                break;
            }
            ps::DiagnosticsInput in;
            in.product = &j->product;
            in.tool = tool;
            in.run = tool.path.empty() ? nullptr : &run;
            if (haveKey && j->product.steam.appId) {
                std::vector<ps::BuildInfo> b;
                const ps::ApiResult a = api.GetBuilds(j->product.steam.appId, 1, b);
                in.appReachableHttpStatus = a.ok ? 200 : (a.status ? (int)a.status : 599);
                in.appReachableError = a.error;
            }
            in.buildOutputDir = pub::ProductScriptDir(cfg, j->product.id) / "output";
            r.diagnostics = ps::RunDiagnostics(in);
            g_audit.Record({pub::kActDiagnostics, pub::SteamTarget(j->product.steam.appId), {{"product", j->product.id}}, "ok", 0});
            toast = "Diagnostics finished.";
            Locked([&] { g_pubRes.diagnostics = r.diagnostics; g_pubRes.check = run; g_pubRes.checkDone = !tool.path.empty(); });
            break;
        }
        case J_Install: {
            const ps::InstallResult ir = ps::InstallSteamCmd(pub::ToolsDir(cfg), nullptr, nullptr);
            g_audit.Record({pub::kActToolInstall, "steamcmd", {{"from", "valve"}}, ir.ok ? "ok" : "failed", 0});
            if (!ir.ok) { toast = ir.error; kind = 2; break; }
            toast = "SteamCMD downloaded from Valve. Click Check: its first start updates itself.";
            Locked([&] { g_pubRes.installedPath = ir.path; });
            break;
        }
        default: break;
        }
    } catch (...) { toast = "Something went wrong."; kind = 2; }
    Locked([&] {
        if (!toast.empty()) { g_pubRes.toast = toast; g_pubRes.toastKind = kind; }
        if (r.saveHistory) { g_pubRes.saveHistory = true; g_pubRes.historyLine = r.historyLine; g_pubRes.historyFor = j->product.id; }
    });
    g_pubBusy = false;
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// The page's own state (main thread only).
// ---------------------------------------------------------------------------------------------------------------------
struct Page {
    bool demo = false, loaded = false;
    pub::Catalog cat;
    std::string loadError;
    int screen = 0;          // 0 products, 1 a product, 2 connection, 3 activity
    int productTab = 0;      // 0 setup, 1 builds, 2 store page, 3 steps, 4 Steam features
    int forceTab = 0;        // frames left to tell the tab bar which tab is open (it keeps its own choice otherwise)
    std::string open;        // the open product's id
    bool dirty = false;
    // Add product.
    char newName[96] = ""; int newKind = 0; int newParent = 0;
    // Builds.
    std::unique_ptr<pub::SteamUpload> upload;
    std::deque<std::string> log;
    std::string uploadFor;
    char uploadDesc[200] = ""; int uploadBranch = 0; bool preview = false;
    char typedPassword[128] = ""; bool passwordInArgs = false;
    char guardCode[16] = "";
    std::unique_ptr<pub::ExportJob> exportJob;
    std::deque<std::string> exportLog;
    char exportScene[1024] = "";
    // Confirmations.
    bool confirmUpload = false;
    bool goLiveOpen = false; ps::GoLivePlan plan; char typed[200] = ""; std::string goLiveFor;
    bool betaOpen = false; std::uint64_t betaBuild = 0; int betaBranch = 0;
    std::string removeDepot, removeBranch, removeProduct;
    // Store page.
    std::map<std::string, pub::FileCheck> artChecks;   // path|slot -> result
    // Features.
    std::vector<ps::AutoCloudRoot> cloudRoots = {{"WinAppDataRoaming", "", "*.sav", "Windows", false}};
    std::vector<ps::InputActionSet> inputSets = {{"InGameControls", "In-game controls", {{"move", "Move", "joystick_move"}, {"jump", "Jump", "button"}}}};
    char usedAchievements[1000] = "";
    // Connection.
    char keyBox[128] = "", passBox[128] = "";
    int diagProduct = 0;
    // Demo: a fixed upload in progress (OKAY_UI_DEMO_PUBVIEW=upload).
    bool demoUpload = false; ps::Progress demoProgress;
};
Page P;

pub::Product* Open() { return P.open.empty() ? nullptr : pub::FindProduct(P.cat, P.open); }

void Save() {
    if (P.demo) { P.dirty = false; return; }
    std::string err;
    if (!pub::SaveCatalog(pub::CatalogFile(ConfigDir()), P.cat, &err)) Toast(err, 2);
    else P.dirty = false;
}

bool StartJob(JobArgs* a, const char* what) {
    if (P.demo) { delete a; Toast("Demo: nothing is sent", 0); return false; }
    if (g_pubBusy) { delete a; Toast("Still working on the last action\xE2\x80\xA6", 0); return false; }
    a->configDir = ConfigDir().u8string();
    if (g_pubThread) { okay::thr::WaitThread(g_pubThread, nullptr); g_pubThread = nullptr; }
    g_pubBusy = true;
    g_pubBusyWhat = what;
    g_pubThread = okay::thr::CreateThread(PubWorker, "okay-publishing", a);
    if (!g_pubThread) { g_pubBusy = false; delete a; return false; }
    return true;
}
JobArgs* NewJob(int kind, const pub::Product* p = nullptr) {
    JobArgs* a = new JobArgs;
    a->kind = kind;
    if (p) a->product = *p;
    return a;
}

// ---------------------------------------------------------------------------------------------------------------------
// Demo data (OKAY_UI_DEMO_USER only).
// ---------------------------------------------------------------------------------------------------------------------
void SeedDemo() {
    const std::int64_t now = (std::int64_t)std::time(nullptr), day = 86400;
    pub::Product g;
    g.id = "okay-sandbox"; g.name = "Okay Sandbox"; g.kind = pub::ProductKind::Game; g.version = "1.4.0";
    g.platforms = {"windows", "linux"}; g.status = pub::ReleaseStatus::ComingSoon;
    g.steam.appId = 2201450; g.steam.buildAccount = "okay_builder"; g.steam.steamId = "76561198000000000";
    g.steam.depots = {pub::DefaultDepot(2201450, "C:\\Builds\\OkaySandbox\\win64")};
    pub::SteamDepot lin; lin.depotId = 2201452; lin.label = "Linux 64-bit"; lin.os = "linux"; lin.arch = "64";
    lin.contentRoot = "C:\\Builds\\OkaySandbox\\linux"; lin.exclusions = {"*.log"};
    g.steam.depots.push_back(lin);
    g.steam.branches = {{"default", "Everyone", false}, {"beta", "Testers", false}, {"qa", "Internal checks", true}};
    g.page.shortDescription = "Build, break and share worlds made of blocks, wires and physics.";
    g.page.about = "Okay Sandbox is a physics playground made with OkaySpace.";
    g.page.tags = {"Sandbox", "Physics", "Building", "Indie"};
    g.page.languages = {"English", "French"};
    g.page.requirements = {{"windows", "Windows 10, 4 GB RAM, GTX 960", "Windows 11, 8 GB RAM, RTX 2060"}};
    g.page.priceUsd = "14.99";
    g.page.artwork = {{"header_capsule", "C:\\Art\\header_920x430.png"}, {"small_capsule", "C:\\Art\\small_462x174.png"}};
    auto rec = [&](std::uint64_t id, const char* d, const char* br, const char* res, std::int64_t ago) {
        pub::BuildRecord b; b.appId = 2201450; b.buildId = id; b.version = "1.4.0"; b.description = d; b.branchSetLive = br;
        b.by = "nova"; b.at = now - ago; b.result = res; g.history.push_back(b); };
    rec(16012345, "1.3.0", "", "ok", 9 * day);
    rec(16055120, "1.3.2 hotfix", "beta", "ok", 4 * day);
    rec(16055120, "1.3.2 hotfix", "default", "set_live", 3 * day);
    rec(16101977, "1.4.0 release candidate", "beta", "ok", 6 * 3600);
    g.manualSteps = {"fee_paid", "store_page_entered", "depots_published", "store_review_submitted", "store_review_approved", "deck:input_controller"};
    pub::Product e;
    e.id = "okayspace"; e.name = "OkaySpace"; e.kind = pub::ProductKind::Engine; e.version = "2.910.0";
    e.platforms = {"windows"}; e.status = pub::ReleaseStatus::Released;
    e.steam.appId = 1172560; e.steam.buildAccount = "okay_builder";
    e.steam.depots = {pub::DefaultDepot(1172560, "C:\\OkaySpace\\build-win-dist")};
    e.steam.branches = {{"default", "Everyone", false}, {"beta", "Test builds", false}};
    pub::BuildRecord eb; eb.appId = 1172560; eb.buildId = 15990001; eb.description = "2.910.0"; eb.result = "ok"; eb.by = "nova"; eb.at = now - 2 * day;
    e.history.push_back(eb);
    pub::Product d;
    d.id = "okay-sandbox-space-pack"; d.name = "Okay Sandbox: Space Pack"; d.kind = pub::ProductKind::Dlc; d.parentId = "okay-sandbox";
    d.version = "1.0.0"; d.status = pub::ReleaseStatus::InDevelopment;
    P.cat.products = {g, e, d};
    Locked([&] {
        g_pubRes.permsKnown = true; g_pubRes.canView = g_pubRes.canUpload = g_pubRes.canGoLive = g_pubRes.canSecrets = true;
        g_pubRes.builds["okay-sandbox"] = {{16101977, "1.4.0 release candidate", now - 6 * 3600, "18273645"},
                                           {16055120, "1.3.2 hotfix", now - 4 * day, "18273645"}, {16012345, "1.3.0", now - 9 * day, "18273645"}};
        g_pubRes.betas["okay-sandbox"] = {{"public", 16055120, "", false}, {"beta", 16101977, "", false}, {"qa", 16101977, "", true}};
        g_pubRes.betas["okayspace"] = {{"public", 15990001, "", false}};
        g_pubRes.apps = {{2201450, "Okay Sandbox", "Game"}, {1172560, "OkaySpace", "Application"}, {2201460, "Okay Sandbox Playtest", "Game"}};
        g_pubRes.appsLoaded = true;
        g_pubRes.achievements = {{"ACH_FIRST_BUILD", "First build", "Place your first block.", "", "", false},
                                 {"ACH_WIRED", "Wired", "Power a machine with a wire.", "", "", false}};
        g_pubRes.schemaLoaded = true;
        g_pubRes.diagnostics = {
            {"tool", "SteamCMD found", ps::CheckState::Pass, "C:\\Users\\nova\\AppData\\Roaming\\OkaySpace\\publishing\\tools\\steamcmd\\steamcmd.exe (downloaded by the launcher)", ""},
            {"runs", "SteamCMD starts", ps::CheckState::Pass, "It updated itself and quit normally.", ""},
            {"login_cache", "Saved Steam sign-in", ps::CheckState::Warn, "No saved sign-in yet.",
             "The first upload needs the build account's password and a Steam Guard code; after that steamcmd remembers this PC."},
            {"app_reachable", "App reachable on Steam", ps::CheckState::Pass, "Steam answered for app 2201450.", ""},
            {"content", "Content folders", ps::CheckState::Fail, "Depot 2201451: 214 files, 812 MB. Depot 2201452: the folder is empty (after the exclusions).",
             "Export the game into it first; an empty depot fails with status 6."},
            {"disk", "Free disk space", ps::CheckState::Pass, "48211 MB free at C:\\Users\\nova\\AppData\\Roaming\\OkaySpace.", ""}};
        g_pubRes.waitingMobile["okayspace"] = "Build 15990001 becomes live on the default branch of app 1172560. Every player gets it.";
    });
    P.demoProgress.phase = ps::Phase::Uploading;
    P.demoProgress.percent = 62.5;
    P.demoProgress.bytesDone = (std::uint64_t)507 * 1024 * 1024;
    P.demoProgress.bytesPerSecond = 9.4 * 1024 * 1024;
    P.log = {"$ steamcmd +login okay_builder +run_app_build C:\\...\\app_build_2201450.vdf +quit",
             "Logging in user 'okay_builder' to Steam Public...OK", "Waiting for user info...OK",
             "Building depot 2201451...", "Scanning content         812.4 MB (100%)", "Uploading content        507.0 MB at 9.4 MB/s (62.5%)"};
    P.uploadFor = "okay-sandbox";
}

// ---------------------------------------------------------------------------------------------------------------------
// Small drawing helpers.
// ---------------------------------------------------------------------------------------------------------------------
void BeginCard(const char* id) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, okaytheme::kRaised);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
}
void EndCard() { ImGui::EndChild(); ImGui::PopStyleVar(2); ImGui::PopStyleColor(); ImGui::Dummy(ImVec2(0, 8)); }
void Caps(const char* t) { ImGui::SetWindowFontScale(0.80f); ImGui::TextDisabled("%s", t); ImGui::SetWindowFontScale(1.0f); }
void Tip(const char* t) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t); }
// A coloured status label on one line (NavIcons.hpp StatusPill).
void Pill(const char* t, ImU32 bg) { StatusPill(t, bg, okaytheme::OnColorU32()); }
bool Btn(const char* label, float minW = 100.0f) { return ImGui::Button(label, ImVec2(FitButtonW(label, UiPx(minW)), UiPx(30.0f))); }
bool MainBtn(const char* label, float minW = 120.0f) { return PrimaryButton(label, ImVec2(FitButtonW(label, UiPx(minW)), UiPx(30.0f))); }
// A text box over a std::string.
bool Field(const char* id, const char* hint, std::string& s, float w = 0.0f, int flags = 0) {
    char buf[2048];
    std::snprintf(buf, sizeof buf, "%s", s.c_str());
    ImGui::SetNextItemWidth(w > 0 ? w : -1.0f);
    if (ImGui::InputTextWithHint(id, hint, buf, sizeof buf, flags)) { s = buf; P.dirty = true; return true; }
    return false;
}
bool Area(const char* id, std::string& s, float h) {
    static char buf[8192];
    std::snprintf(buf, sizeof buf, "%s", s.c_str());
    if (ImGui::InputTextMultiline(id, buf, sizeof buf, ImVec2(-1.0f, h))) { s = buf; P.dirty = true; return true; }
    return false;
}
std::string Join(const std::vector<std::string>& v) {
    std::string o;
    for (const std::string& s : v) o += (o.empty() ? "" : ", ") + s;
    return o;
}
// A comma list edited as one line.
void ListField(const char* id, const char* hint, std::vector<std::string>& v, float w = 0.0f) {
    std::string s = Join(v);
    if (Field(id, hint, s, w)) v = okay::str::SplitTrimmed(s, ',');
}
std::string Mb(std::uint64_t b) { char t[32]; std::snprintf(t, sizeof t, "%.1f MB", (double)b / (1024.0 * 1024.0)); return t; }
std::string When(std::int64_t t) { return t > 0 ? RelTime((long)t) : std::string("-"); }
ImU32 StateColour(ps::CheckState s) {
    return s == ps::CheckState::Pass ? okaytheme::SuccessFillU32() : s == ps::CheckState::Fail ? okaytheme::DangerFillU32()
         : s == ps::CheckState::Warn ? okaytheme::WarningFillU32() : okaytheme::TextDimU32();
}
void PermNote(bool allowed, const char* what) {
    if (!allowed) { ImGui::SameLine(0, 8); ImGui::TextDisabled("(you need the %s permission)", what); }
}
const char* kOsIds[] = {"windows", "linux", "macos", ""};
const char* kOsNames[] = {"Windows", "Linux", "macOS", "Every OS"};
const char* kArchIds[] = {"64", "32", "arm64", ""};
const char* kArchNames[] = {"64-bit", "32-bit", "ARM 64-bit", "Any"};
int IndexOf(const char* const* ids, int n, const std::string& v) { for (int i = 0; i < n; ++i) if (v == ids[i]) return i; return n - 1; }

// The builds Steam knows plus the ones recorded here, newest first, with the branches each is live on.
struct BuildRow { std::uint64_t id = 0; std::string description; std::int64_t at = 0; std::vector<std::string> liveOn; bool onSteam = false, here = false; };
std::vector<BuildRow> BuildRows(const pub::Product& p, const std::vector<ps::BuildInfo>& steamBuilds, const std::vector<ps::BetaInfo>& betas) {
    std::map<std::uint64_t, BuildRow> m;
    for (const ps::BuildInfo& b : steamBuilds) { BuildRow& r = m[b.buildId]; r.id = b.buildId; r.description = b.description; r.at = b.createdAt; r.onSteam = true; }
    for (const pub::BuildRecord& h : p.history) {
        if (h.store != "steam" || !h.buildId) continue;
        BuildRow& r = m[h.buildId];
        r.id = h.buildId; r.here = true;
        if (r.description.empty()) r.description = h.description;
        if (!r.at || (h.result == "ok" && h.at < r.at)) r.at = h.at;
    }
    for (const ps::BetaInfo& b : betas) if (m.count(b.buildId)) m[b.buildId].liveOn.push_back(pub::IsDefaultBranch(b.name) ? "everyone" : b.name);
    std::vector<BuildRow> out;
    for (auto& kv : m) out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const BuildRow& a, const BuildRow& b) { return a.id > b.id; });
    return out;
}
std::uint64_t LiveOn(const std::vector<ps::BetaInfo>& betas, const std::string& branch) {
    for (const ps::BetaInfo& b : betas) if (b.name == branch || (pub::IsDefaultBranch(branch) && pub::IsDefaultBranch(b.name))) return b.buildId;
    return 0;
}
int StepsDone(const pub::Product& p) {
    int n = 0;
    for (const pub::WizardStep& s : pub::SteamWizard(P.cat, p)) if (s.state == pub::StepState::Complete) ++n;
    return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// Screen: products.
// ---------------------------------------------------------------------------------------------------------------------
void DrawProducts(const Results& R) {
    const float aw = ImGui::GetContentRegionAvail().x;
    const int cols = aw > 1100 ? 3 : aw > 700 ? 2 : 1;
    const float g = 10.0f, cw = (aw - g * (cols - 1)) / cols;
    if (P.cat.products.empty()) {
        BeginCard("##pub_none");
        ImGui::TextUnformatted("No products yet.");
        ImGui::TextDisabled("Add the game, the engine or any other software you publish. Its store settings come next.");
        EndCard();
    }
    // Each card is as tall as the tallest in its row: the lines it shows, the pills, the bar and the button.
    auto linesOf = [&](const pub::Product& q) {
        int n = 3;   // Steam, last upload, (title counted below)
        if (q.kind == pub::ProductKind::Dlc) ++n;
        if (auto b = R.betas.find(q.id); b != R.betas.end() && !b->second.empty()) ++n;
        if (R.waitingMobile.count(q.id)) ++n;
        return n;
    };
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    auto heightOf = [&](size_t first) {
        int most = 0;
        for (size_t k = first; k < P.cat.products.size() && k < first + (size_t)cols; ++k) most = std::max(most, linesOf(P.cat.products[k]));
        return 28.0f + lineH * 1.3f + ImGui::GetFrameHeight() + lineH * (float)most + UiPx(16.0f) + 10.0f + UiPx(30.0f) + 14.0f;
    };
    for (size_t i = 0; i < P.cat.products.size(); ++i) {
        const pub::Product& p = P.cat.products[i];
        const float cardH = heightOf(i - i % (size_t)cols);
        if (i % (size_t)cols) ImGui::SameLine(0, g);
        else if (i) ImGui::Dummy(ImVec2(0, 2));
        ImGui::PushID((int)i);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, okaytheme::kRaised);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
        ImGui::BeginChild("##card", ImVec2(cw, cardH), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::SetWindowFontScale(1.2f);
        ImGui::TextUnformatted(FitText(p.name, cw - 40).c_str());
        ImGui::SetWindowFontScale(1.0f);
        Pill(pub::ProductKindName(p.kind), okaytheme::U32(kAccent));
        ImGui::SameLine(0, 6);
        Pill(pub::ReleaseStatusName(p.status), p.status == pub::ReleaseStatus::Released ? okaytheme::SuccessFillU32() : okaytheme::TextDimU32());
        if (p.kind == pub::ProductKind::Dlc) {
            const pub::Product* parent = pub::FindProduct(P.cat, p.parentId);
            ImGui::TextDisabled("Extra content for %s", parent ? parent->name.c_str() : "(no base game)");
        }
        ImGui::TextDisabled("Steam: %s", p.steam.appId ? ("app " + std::to_string(p.steam.appId)).c_str() : "no app id yet");
        const pub::BuildRecord* last = nullptr;
        for (const pub::BuildRecord& b : p.history) if (b.result == "ok" && (!last || b.at > last->at)) last = &b;
        if (last) ImGui::TextDisabled("Last upload: build %llu, %s", (unsigned long long)last->buildId, When(last->at).c_str());
        else ImGui::TextDisabled("No upload yet");
        auto be = R.betas.find(p.id);
        if (be != R.betas.end() && !be->second.empty()) {
            std::string live;
            for (const ps::BetaInfo& b : be->second)
                live += (live.empty() ? "" : "   ") + std::string(pub::IsDefaultBranch(b.name) ? "Everyone" : b.name) + ": " + std::to_string(b.buildId);
            ImGui::TextDisabled("Live: %s", FitText(live, cw - 60).c_str());
            Tip("The build each Steam branch has now (from Steam). \"Everyone\" is the default branch.");
        }
        if (R.waitingMobile.count(p.id)) ImGui::TextColored(okaytheme::Current().warning, "Waiting for approval in the Steam Mobile app");
        const int done = StepsDone(p);
        ImGui::Dummy(ImVec2(0, 2));
        char prog[48]; std::snprintf(prog, sizeof prog, "%d of 10 steps to release", done);
        ImGui::ProgressBar(done / 10.0f, ImVec2(-1.0f, UiPx(16.0f)), prog);
        ImGui::Dummy(ImVec2(0, 4));
        if (MainBtn("Open")) { P.open = p.id; P.screen = 1; P.productTab = 0; P.forceTab = 2; }
        ImGui::EndChild();
        ImGui::PopStyleVar(2); ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, 10));

    BeginCard("##pub_add");
    Caps("ADD A PRODUCT");
    static const char* kKinds[] = {"Game", "Engine", "Software", "Demo", "DLC (extra content)"};
    ImGui::SetNextItemWidth(UiPx(280.0f));
    ImGui::InputTextWithHint("##pub_newname", "Name, as players will see it", P.newName, sizeof P.newName);
    ImGui::SameLine(0, 8);
    ImGui::SetNextItemWidth(UiPx(200.0f));
    SlateCombo("##pub_newkind", &P.newKind, kKinds, 5);
    std::vector<const pub::Product*> games;
    for (const pub::Product& p : P.cat.products) if (p.kind == pub::ProductKind::Game || p.kind == pub::ProductKind::Software) games.push_back(&p);
    if (P.newKind == 4) {
        ImGui::SameLine(0, 8);
        std::vector<const char*> names;
        for (const pub::Product* g2 : games) names.push_back(g2->name.c_str());
        if (names.empty()) ImGui::TextDisabled("Add the base game first.");
        else {
            if (P.newParent >= (int)names.size()) P.newParent = 0;
            ImGui::SetNextItemWidth(UiPx(220.0f));
            SlateCombo("##pub_newparent", &P.newParent, names.data(), (int)names.size());
            Tip("The game this extra content belongs to (Steam: the base app of the DLC).");
        }
    }
    ImGui::SameLine(0, 8);
    ImGui::BeginDisabled(!P.newName[0] || (P.newKind == 4 && games.empty()));
    if (MainBtn("Add")) {
        pub::Product np;
        np.name = P.newName;
        np.id = pub::MakeProductId(P.cat, np.name);
        np.kind = (pub::ProductKind)P.newKind;
        if (np.kind == pub::ProductKind::Dlc && !games.empty()) np.parentId = games[(size_t)P.newParent]->id;
        P.cat.products.push_back(np);
        Save();
        g_audit.Record({pub::kActConfigChange, "product:" + np.id, {{"change", "added"}, {"kind", pub::ProductKindId(np.kind)}}, "ok", 0});
        P.newName[0] = '\0';
        P.open = np.id; P.screen = 1; P.productTab = 0; P.forceTab = 2;
    }
    ImGui::EndDisabled();
    EndCard();

    BeginCard("##pub_stores");
    Caps("STORES");
    for (const pub::StoreAdapter* s : pub::AllStores()) {
        const pub::StoreInfo in = s->Info();
        ImGui::PushID(in.id.c_str());
        Pill(in.status == pub::AdapterStatus::Built ? "Built" : "Not built yet",
             in.status == pub::AdapterStatus::Built ? okaytheme::SuccessFillU32() : okaytheme::TextDimU32());
        ImGui::SameLine(0, 8);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s", in.name.c_str());
        if (!in.docsUrl.empty()) {
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Official page")) OpenExternal(in.docsUrl);
            Tip(in.officialTool.c_str());
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", in.statusText.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 2));
        ImGui::PopID();
    }
    EndCard();
}

// ---------------------------------------------------------------------------------------------------------------------
// Product: Setup.
// ---------------------------------------------------------------------------------------------------------------------
void DrawSetup(pub::Product& p) {
    BeginCard("##pub_basic");
    Caps("THE PRODUCT");
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Name"); ImGui::SameLine(UiPx(170.0f));
    Field("##name", "Name", p.name, UiPx(320.0f));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Type"); ImGui::SameLine(UiPx(170.0f));
    static const char* kKinds[] = {"Game", "Engine", "Software", "Demo", "DLC (extra content)"};
    int k = (int)p.kind;
    ImGui::SetNextItemWidth(UiPx(220.0f));
    if (SlateCombo("##kind", &k, kKinds, 5)) { p.kind = (pub::ProductKind)k; P.dirty = true; }
    if (p.kind == pub::ProductKind::Dlc) {
        std::vector<const pub::Product*> games;
        std::vector<const char*> names;
        int cur = -1;
        for (const pub::Product& g : P.cat.products)
            if ((g.kind == pub::ProductKind::Game || g.kind == pub::ProductKind::Software) && g.id != p.id) {
                if (g.id == p.parentId) cur = (int)games.size();
                games.push_back(&g); names.push_back(g.name.c_str());
            }
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Base game"); ImGui::SameLine(UiPx(170.0f));
        ImGui::SetNextItemWidth(UiPx(260.0f));
        if (!names.empty() && SlateCombo("##parent", &cur, names.data(), (int)names.size())) { p.parentId = games[(size_t)cur]->id; P.dirty = true; }
        Tip("The game this extra content belongs to (Steam calls it the base app of the DLC).");
    }
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Version"); ImGui::SameLine(UiPx(170.0f));
    Field("##version", "1.0.0", p.version, UiPx(160.0f));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Release status"); ImGui::SameLine(UiPx(170.0f));
    static const char* kStatus[] = {"In development", "Coming soon", "Early Access", "Released", "Unlisted"};
    int st = (int)p.status;
    ImGui::SetNextItemWidth(UiPx(220.0f));
    if (SlateCombo("##status", &st, kStatus, 5)) { p.status = (pub::ReleaseStatus)st; P.dirty = true; }
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Runs on"); ImGui::SameLine(UiPx(170.0f));
    static const char* kPlat[] = {"windows", "linux", "macos", "android", "ios", "web"};
    static const char* kPlatName[] = {"Windows", "Linux", "macOS", "Android", "iOS", "Web"};
    for (int i = 0; i < 6; ++i) {
        bool on = std::find(p.platforms.begin(), p.platforms.end(), kPlat[i]) != p.platforms.end();
        if (i) ImGui::SameLine(0, 10);
        if (ImGui::Checkbox(kPlatName[i], &on)) {
            if (on) p.platforms.push_back(kPlat[i]);
            else p.platforms.erase(std::remove(p.platforms.begin(), p.platforms.end(), std::string(kPlat[i])), p.platforms.end());
            P.dirty = true;
        }
    }
    EndCard();

    BeginCard("##pub_steam");
    Caps("STEAM");
    std::string app = p.steam.appId ? std::to_string(p.steam.appId) : std::string();
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Steam app number"); ImGui::SameLine(UiPx(170.0f));
    if (Field("##appid", "From Steamworks", app, UiPx(160.0f), ImGuiInputTextFlags_CharsDecimal)) p.steam.appId = (std::uint32_t)std::min<std::uint64_t>(pub::DigitsToU64(app), 0xFFFFFFFFull);
    Tip("Steam calls this the App ID. You get it on the Steamworks site after paying the Steam Direct fee.");
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Upload account"); ImGui::SameLine(UiPx(170.0f));
    Field("##acct", "Steam account name", p.steam.buildAccount, UiPx(240.0f));
    Tip("The Steam account SteamCMD signs in with to upload (Valve suggests a separate build account with only the permissions uploads need). Its password is saved on the Connection page, never here.");
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Approver's Steam ID"); ImGui::SameLine(UiPx(170.0f));
    Field("##steamid", "17 digits", p.steam.steamId, UiPx(240.0f), ImGuiInputTextFlags_CharsDecimal);
    Tip("The 64-bit SteamID of the account that approves \"Make live for everyone\" in its Steam Mobile app (Steam requires it for released apps).");
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("SteamCMD program"); ImGui::SameLine(UiPx(170.0f));
    Field("##scmd", "Found automatically (Connection page)", p.steam.steamcmdPath, UiPx(420.0f));
    EndCard();

    BeginCard("##pub_depots");
    Caps("FILE SETS");
    ImGui::SameLine(0, 8);
    ImGui::TextDisabled("(Steam calls these depots: one set of files per system)");
    for (size_t i = 0; i < p.steam.depots.size(); ++i) {
        pub::SteamDepot& d = p.steam.depots[i];
        ImGui::PushID((int)i);
        std::string id = d.depotId ? std::to_string(d.depotId) : std::string();
        if (Field("##did", "Depot number", id, UiPx(130.0f), ImGuiInputTextFlags_CharsDecimal)) d.depotId = (std::uint32_t)std::min<std::uint64_t>(pub::DigitsToU64(id), 0xFFFFFFFFull);
        Tip("Steam calls this the Depot ID (Steamworks > SteamPipe > Depots). The first is usually the app number + 1.");
        ImGui::SameLine(0, 6);
        int os = IndexOf(kOsIds, 4, d.os);
        ImGui::SetNextItemWidth(UiPx(120.0f));
        if (SlateCombo("##os", &os, kOsNames, 4)) { d.os = kOsIds[os]; P.dirty = true; }
        ImGui::SameLine(0, 6);
        int ar = IndexOf(kArchIds, 4, d.arch);
        ImGui::SetNextItemWidth(UiPx(120.0f));
        if (SlateCombo("##arch", &ar, kArchNames, 4)) { d.arch = kArchIds[ar]; P.dirty = true; }
        ImGui::SameLine(0, 6);
        Field("##root", "Folder with the files", d.contentRoot, std::max(UiPx(200.0f), ImGui::GetContentRegionAvail().x - UiPx(190.0f)));
        Tip("Steam calls this the content root: every file in it (minus the left-out ones) is uploaded.");
        ImGui::SameLine(0, 6);
        if (ImGui::Button("Browse\xE2\x80\xA6", ImVec2(UiPx(84.0f), 0))) {
            const std::string pid = p.id; const size_t di = i;
            okay::filedialog::FolderOne("Folder with the files to upload", d.contentRoot, [pid, di](const std::string& picked) {
                if (pub::Product* q = pub::FindProduct(P.cat, pid)) if (di < q->steam.depots.size()) { q->steam.depots[di].contentRoot = picked; P.dirty = true; }
            });
        }
        ImGui::SameLine(0, 6);
        if (ImGui::Button("Remove", ImVec2(UiPx(80.0f), 0))) P.removeDepot = std::to_string(i);
        ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Leave out:"); ImGui::SameLine(0, 6);
        ListField("##excl", "*.pdb, *.log", d.exclusions, UiPx(300.0f));
        Tip("File patterns that are never uploaded (Steam: FileExclusion). Debug files and logs by default.");
        ImGui::SameLine(0, 10);
        ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Name:"); ImGui::SameLine(0, 6);
        Field("##label", "Windows 64-bit", d.label, UiPx(200.0f));
        ImGui::Separator();
        ImGui::PopID();
    }
    if (Btn("Add a file set")) { p.steam.depots.push_back(pub::DefaultDepot(p.steam.appId, "")); if (p.steam.depots.size() > 1) p.steam.depots.back().depotId = 0; P.dirty = true; }
    EndCard();

    BeginCard("##pub_branches");
    Caps("BRANCHES");
    ImGui::SameLine(0, 8);
    ImGui::TextDisabled("(\"default\" is what every player gets; the others are test branches, which Steam calls beta branches)");
    for (size_t i = 0; i < p.steam.branches.size(); ++i) {
        pub::SteamBranch& b = p.steam.branches[i];
        ImGui::PushID((int)i);
        Field("##bn", "branch name", b.name, UiPx(160.0f));
        ImGui::SameLine(0, 6);
        Field("##bd", "what it is for", b.description, UiPx(260.0f));
        ImGui::SameLine(0, 10);
        if (ImGui::Checkbox("Has a password", &b.passwordProtected)) P.dirty = true;
        Tip("The password itself is set on the Steamworks site.");
        ImGui::SameLine(0, 10);
        if (ImGui::Button("Remove", ImVec2(UiPx(80.0f), 0))) P.removeBranch = std::to_string(i);
        ImGui::PopID();
    }
    if (Btn("Add a branch")) { p.steam.branches.push_back({"", "", false}); P.dirty = true; }
    ImGui::TextDisabled("New branches are made on the Steamworks site; list the ones you use here.");
    EndCard();

    const std::vector<pub::Issue> issues = pub::CheckProduct(P.cat, p);
    BeginCard("##pub_issues");
    Caps("CHECK");
    if (issues.empty()) ImGui::TextColored(okaytheme::Current().success, "Everything needed for an upload is filled in.");
    for (const pub::Issue& i : issues) { ImGui::TextColored(okaytheme::Current().danger, "\xE2\x80\xA2"); ImGui::SameLine(0, 6); ImGui::TextWrapped("%s", i.message.c_str()); }
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::BeginDisabled(!P.dirty);
    if (MainBtn("Save changes")) {
        Save();
        g_audit.Record({pub::kActConfigChange, "product:" + p.id, {{"change", "settings"}, {"app", std::to_string(p.steam.appId)}}, "ok", 0});
        Toast("Saved", 1);
    }
    ImGui::EndDisabled();
    if (P.dirty) { ImGui::SameLine(0, 10); ImGui::TextDisabled("Unsaved changes"); }
    ImGui::SameLine(0, 20);
    if (Btn("Remove this product")) P.removeProduct = p.id;
    EndCard();
}

// ---------------------------------------------------------------------------------------------------------------------
// Product: Builds.
// ---------------------------------------------------------------------------------------------------------------------
void DrawProgress(const ps::Progress& s, bool running) {
    ImGui::Text("%s", ps::PhaseName(s.phase));
    if (running || s.phase == ps::Phase::Succeeded) {
        const float f = s.phase == ps::Phase::Succeeded ? 1.0f : s.percent >= 0 ? (float)(s.percent / 100.0) : 0.0f;
        char ov[64];
        if (s.percent >= 0 && s.phase != ps::Phase::Succeeded) std::snprintf(ov, sizeof ov, "%.1f%%", s.percent); else ov[0] = '\0';
        ImGui::ProgressBar(f, ImVec2(-1.0f, UiPx(18.0f)), ov[0] ? ov : nullptr);
    }
    std::string facts;
    if (s.bytesDone) facts += Mb(s.bytesDone) + " done";
    if (s.bytesPerSecond > 0) facts += (facts.empty() ? "" : "   ") + Mb((std::uint64_t)s.bytesPerSecond) + "/s";
    if (s.buildId) facts += (facts.empty() ? "" : "   ") + std::string("Steam build ") + std::to_string(s.buildId);
    if (!facts.empty()) ImGui::TextDisabled("%s", facts.c_str());
    if (!s.errorText.empty()) {
        ImGui::TextColored(okaytheme::Current().danger, "%s", s.errorText.c_str());
        if (!s.fixText.empty()) { ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("What to do: %s", s.fixText.c_str()); ImGui::PopTextWrapPos(); }
    }
}

void DrawLog(const char* id, const std::deque<std::string>& lines, float h) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, okaytheme::kSunken);
    ImGui::BeginChild(id, ImVec2(-1.0f, h), ImGuiChildFlags_None);
    for (const std::string& l : lines) ImGui::TextUnformatted(l.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);   // follow the end
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void DrawBuilds(pub::Product& p, const Results& R) {
    const fs::path cfg = ConfigDir();
    // ---- What gets uploaded ----
    BeginCard("##pub_content");
    Caps("WHAT GETS UPLOADED");
    for (const pub::SteamDepot& d : p.steam.depots) {
        std::string why, warn;
        const bool ok = !d.contentRoot.empty() && pub::CheckContentFolder(d.contentRoot, d.exclusions, why, &warn);
        ImGui::PushID((int)d.depotId);
        Pill(ok ? "Ready" : "Not ready", ok ? okaytheme::SuccessFillU32() : okaytheme::DangerFillU32());
        ImGui::SameLine(0, 8);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s %u: %s", d.label.empty() ? "Depot" : d.label.c_str(), d.depotId, d.contentRoot.empty() ? "(no folder)" : d.contentRoot.c_str());
        if (!ok && !why.empty()) { std::string w = why; w[0] = (char)std::toupper((unsigned char)w[0]); ImGui::TextDisabled("%s", w.c_str()); }
        if (!warn.empty()) ImGui::TextDisabled("%s", warn.c_str());
        ImGui::PopID();
    }
    if (p.steam.depots.empty()) ImGui::TextDisabled("No file sets yet: add one under Setup.");
    ImGui::Dummy(ImVec2(0, 6));
    // Export from a project.
    const std::string editor = pub::FindEditorBeside(fs::path(g_exeDir));
    ImGui::TextUnformatted("Make the files from a project");
    Tip("Runs the editor's Export Game without a window (OkayEngine --build-game) into the first file set's folder.");
    ImGui::SetNextItemWidth(std::max(UiPx(200.0f), ImGui::GetContentRegionAvail().x - UiPx(230.0f)));
    ImGui::InputTextWithHint("##scene", "The game's start scene (.okayscene)", P.exportScene, sizeof P.exportScene);
    ImGui::SameLine(0, 6);
    if (ImGui::Button("Browse\xE2\x80\xA6##scene", ImVec2(UiPx(84.0f), 0)))
        okay::filedialog::OpenOne("The game's start scene", P.exportScene, {{"Scenes", {"*.okayscene"}}}, [](const std::string& picked) {
            std::snprintf(P.exportScene, sizeof P.exportScene, "%s", picked.c_str()); });
    ImGui::SameLine(0, 6);
    const bool exporting = P.exportJob && P.exportJob->Running();
    ImGui::BeginDisabled(exporting || !P.exportScene[0] || editor.empty() || p.steam.depots.empty() || p.steam.depots[0].contentRoot.empty());
    if (Btn("Export")) {
        pub::ExportSpec s;
        s.editor = editor; s.scene = P.exportScene; s.outDir = p.steam.depots[0].contentRoot; s.version = p.version;
        P.exportJob.reset(new pub::ExportJob());
        P.exportLog.clear();
        std::string err;
        if (P.demo) { Toast("Demo: nothing is run", 0); P.exportJob.reset(); }
        else if (!P.exportJob->Start(s, err)) { Toast(err, 2); P.exportJob.reset(); }
    }
    ImGui::EndDisabled();
    if (editor.empty()) ImGui::TextDisabled("The editor (OkayEngine) was not found beside the launcher, so exporting is off; pick a ready folder instead.");
    if (P.exportJob) {
        P.exportJob->Poll();
        for (std::string& l : P.exportJob->TakeLines()) { P.exportLog.push_back(l); if (P.exportLog.size() > 500) P.exportLog.pop_front(); }
        if (exporting) { ImGui::TextDisabled("Exporting\xE2\x80\xA6"); ImGui::SameLine(0, 8); if (ImGui::SmallButton("Stop")) P.exportJob->Cancel(); }
        else if (P.exportJob->Done()) {
            if (P.exportJob->Succeeded()) ImGui::TextColored(okaytheme::Current().success, "Exported into %s", P.exportJob->OutputFolder().c_str());
            else ImGui::TextColored(okaytheme::Current().danger, "%s", P.exportJob->Error().c_str());
        }
        if (!P.exportLog.empty()) DrawLog("##exportlog", P.exportLog, UiPx(90.0f));
    }
    EndCard();

    // ---- Upload ----
    BeginCard("##pub_upload");
    Caps("UPLOAD TO STEAM");
    const bool mine = P.uploadFor == p.id;
    const bool running = P.demoUpload ? true : (P.upload && P.upload->Running());
    ps::ToolLocation tool = ps::FindSteamCmd(p.steam.steamcmdPath, pub::ToolsDir(cfg));
    if (P.demo) tool = {"steamcmd.exe", "demo"};
    ImGui::BeginDisabled(running);
    ImGui::SetNextItemWidth(UiPx(380.0f));
    ImGui::InputTextWithHint("##desc", (p.name + " " + p.version).c_str(), P.uploadDesc, sizeof P.uploadDesc);
    Tip("A note shown on the Steamworks Builds page (Steam: Desc). Empty = the name and version.");
    ImGui::SameLine(0, 8);
    std::vector<std::string> branchNames = {"Don't make it live"};
    for (const pub::SteamBranch& b : p.steam.branches) if (!pub::IsDefaultBranch(b.name) && !b.name.empty()) branchNames.push_back("Make live on " + b.name);
    std::vector<const char*> bn;
    for (const std::string& s : branchNames) bn.push_back(s.c_str());
    if (P.uploadBranch >= (int)bn.size()) P.uploadBranch = 0;
    ImGui::SetNextItemWidth(UiPx(220.0f));
    SlateCombo("##afterbranch", &P.uploadBranch, bn.data(), (int)bn.size());
    Tip("After the upload, make it live on a test branch (Steam: SetLive on a beta branch). Steam never lets an upload make a build live for everyone by itself: use \"Make live for everyone\" below.");
    ImGui::Checkbox("Check only, upload nothing", &P.preview);
    Tip("Steam's Preview mode: SteamCMD reads the scripts and the files but uploads nothing. Good for a first try.");
    const bool havePass = pub::HasSecret(cfg, pub::SecretKind::SteamBuildPassword);
    ImGui::SameLine(0, 16);
    if (havePass) ImGui::TextDisabled("Uses the saved password");
    else {
        ImGui::SetNextItemWidth(UiPx(220.0f));
        ImGui::InputTextWithHint("##typedpw", "Password (this upload only)", P.typedPassword, sizeof P.typedPassword, ImGuiInputTextFlags_Password);
        Tip("Not saved. Leave it empty when SteamCMD on this PC is already signed in (it remembers a sign-in).");
    }
    ImGui::SameLine(0, 16);
    ImGui::Checkbox("Password on the command line", &P.passwordInArgs);
    Tip("Off (the usual): the password is typed into SteamCMD's own prompt, so other programs cannot read it from the process list. "
        "Turn on only if SteamCMD does not take it that way (Valve's documented form: +login <account> <password>). Which form works on Windows is not yet confirmed.");
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, 4));
    const bool canUpload = R.canUpload;
    ImGui::BeginDisabled(running || !canUpload || tool.path.empty() || (!p.steam.depots.empty() && p.steam.appId == 0));
    if (MainBtn(P.preview ? "Check the upload" : "Upload")) P.confirmUpload = true;
    ImGui::EndDisabled();
    PermNote(canUpload, "upload");
    if (tool.path.empty()) { ImGui::SameLine(0, 8); ImGui::TextDisabled("SteamCMD is not installed: see the Connection page."); }
    if (running && mine) {
        ImGui::SameLine(0, 8);
        if (Btn("Cancel")) { if (P.demo) P.demoUpload = false; else P.upload->Cancel(); }
    }
    if (P.confirmUpload) { ImGui::OpenPopup("Upload to Steam?"); P.confirmUpload = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Upload to Steam?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::Text("%s %s to app %u, %d file set(s).", P.preview ? "Check" : "Upload", p.name.c_str(), p.steam.appId, (int)p.steam.depots.size());
        ImGui::TextDisabled(P.uploadBranch > 0 ? "It becomes live on the chosen test branch when it finishes." : "Nobody gets it until you make it live.");
        if (MainBtn(P.preview ? "Check" : "Upload")) {
            ImGui::CloseCurrentPopup();
            if (P.demo) Toast("Demo: nothing is run", 0);
            else {
                pub::UploadRequest req;
                req.options.description = P.uploadDesc;
                req.options.preview = P.preview;
                if (P.uploadBranch > 0) req.options.setLiveBranch = branchNames[(size_t)P.uploadBranch].substr(std::string("Make live on ").size());
                req.login.account = p.steam.buildAccount;
                req.login.password = havePass ? pub::LoadSecret(cfg, pub::SecretKind::SteamBuildPassword) : std::string(P.typedPassword);
                req.login.passwordInArguments = P.passwordInArgs;
                req.by = g_signedInAs;
                P.upload.reset(new pub::SteamUpload());
                P.log.clear();
                std::string err;
                if (!P.upload->Start(cfg, p, req, tool, &g_audit, err)) { Toast(err, 2); P.upload.reset(); }
                else { P.uploadFor = p.id; P.log.push_back("Log file: " + P.upload->LogFile().u8string()); }
                std::fill(std::begin(P.typedPassword), std::end(P.typedPassword), '\0');
            }
        }
        ImGui::SameLine();
        if (Btn("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (mine && (P.upload || P.demoUpload)) {
        ImGui::Dummy(ImVec2(0, 6));
        const ps::Progress& s = P.demoUpload ? P.demoProgress : P.upload->State();
        DrawProgress(s, running);
        if (s.phase == ps::Phase::WaitingForGuardCode) {
            ImGui::TextColored(okaytheme::Current().warning, "Steam asks for a Steam Guard code (from the account's email or its Steam Mobile app).");
            ImGui::SetNextItemWidth(UiPx(140.0f));
            ImGui::InputTextWithHint("##guard", "Code", P.guardCode, sizeof P.guardCode, ImGuiInputTextFlags_CharsNoBlank);
            ImGui::SameLine(0, 6);
            ImGui::BeginDisabled(!P.guardCode[0]);
            if (MainBtn("Send code")) {
                if (!P.demo && !P.upload->SupplyGuardCode(P.guardCode))
                    Toast("SteamCMD no longer reads it. Start the upload again: the code is then given up front.", 2);
                P.guardCode[0] = '\0';
            }
            ImGui::EndDisabled();
        }
        DrawLog("##uplog", P.log, UiPx(150.0f));
    }
    EndCard();

    // ---- Builds and going live ----
    BeginCard("##pub_history");
    Caps("BUILDS");
    ImGui::SameLine(0, 10);
    if (ImGui::SmallButton("Refresh from Steam")) StartJob(NewJob(J_History, &p), "Reading the build history");
    auto bit = R.builds.find(p.id);
    auto beit = R.betas.find(p.id);
    static const std::vector<ps::BuildInfo> kNoBuilds;
    static const std::vector<ps::BetaInfo> kNoBetas;
    const std::vector<ps::BuildInfo>& sb = bit != R.builds.end() ? bit->second : kNoBuilds;
    const std::vector<ps::BetaInfo>& be = beit != R.betas.end() ? beit->second : kNoBetas;
    if (auto he = R.historyError.find(p.id); he != R.historyError.end() && !he->second.empty()) ImGui::TextColored(okaytheme::Current().danger, "%s", he->second.c_str());
    if (auto wm = R.waitingMobile.find(p.id); wm != R.waitingMobile.end()) {
        ImGui::TextColored(okaytheme::Current().warning, "Waiting for approval in the Steam Mobile app: %s", wm->second.c_str());
        Tip("Steam answered \"201 Created\": the account named by the approver's Steam ID must confirm on its phone. Refresh to see when it is live.");
    }
    const std::vector<BuildRow> rows = BuildRows(p, sb, be);
    if (rows.empty()) ImGui::TextDisabled("No builds yet. Upload one, or refresh from Steam.");
    if (!rows.empty() && ImGui::BeginTable("##builds", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Build", ImGuiTableColumnFlags_WidthFixed, UiPx(110.0f));
        ImGui::TableSetupColumn("Note");
        ImGui::TableSetupColumn("When", ImGuiTableColumnFlags_WidthFixed, UiPx(90.0f));
        ImGui::TableSetupColumn("Live for", ImGuiTableColumnFlags_WidthFixed, UiPx(120.0f));
        ImGui::TableSetupColumn("Make it live", ImGuiTableColumnFlags_WidthFixed, UiPx(250.0f));
        ImGui::TableHeadersRow();
        const std::uint64_t liveDefault = LiveOn(be, "default");
        for (const BuildRow& r : rows) {
            ImGui::PushID((int)(r.id & 0x7fffffff));
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::AlignTextToFramePadding(); ImGui::Text("%llu", (unsigned long long)r.id);
            ImGui::TableSetColumnIndex(1); ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(r.description.empty() ? "-" : FitText(r.description, ImGui::GetContentRegionAvail().x - 6).c_str());
            ImGui::TableSetColumnIndex(2); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", When(r.at).c_str());
            ImGui::TableSetColumnIndex(3); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(r.liveOn.empty() ? "-" : Join(r.liveOn).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::BeginDisabled(!R.canGoLive);
            if (ImGui::SmallButton("Test branch")) { P.betaOpen = true; P.betaBuild = r.id; P.betaBranch = 0; }
            Tip("Make this build live on a test branch (Steam: a beta branch).");
            ImGui::SameLine(0, 6);
            const bool older = liveDefault && r.id < liveDefault;
            if (ImGui::SmallButton(older ? "Roll back to this" : "Everyone")) {
                if (older) {
                    std::string why;
                    if (ps::PlanRollback(p, sb, be, "default", r.id, P.plan, why)) { P.goLiveOpen = true; P.typed[0] = '\0'; P.goLiveFor = p.id; }
                    else Toast(why, 2);
                } else if (r.id == liveDefault) Toast("This build is already live for everyone.", 0);
                else { P.plan = ps::PlanGoLive(p.steam.appId, "default", r.id, liveDefault); P.goLiveOpen = true; P.typed[0] = '\0'; P.goLiveFor = p.id; }
            }
            Tip(older ? "Make this earlier build live for every player again (Steam: the default branch). Needs a typed confirmation."
                      : "Make this build live for every player (Steam: the default branch). Needs a typed confirmation, and Steam asks the approver to confirm in the Steam Mobile app.");
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    PermNote(R.canGoLive, "go-live");
    EndCard();

    // Test branch dialog.
    if (P.betaOpen) { ImGui::OpenPopup("Make live on a test branch"); P.betaOpen = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Make live on a test branch", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        std::vector<const char*> names;
        for (const pub::SteamBranch& b : p.steam.branches) if (!pub::IsDefaultBranch(b.name) && !b.name.empty()) names.push_back(b.name.c_str());
        ImGui::Text("Build %llu", (unsigned long long)P.betaBuild);
        if (names.empty()) ImGui::TextDisabled("No test branches are listed under Setup > Branches.");
        else {
            if (P.betaBranch >= (int)names.size()) P.betaBranch = 0;
            ImGui::SetNextItemWidth(UiPx(240.0f));
            SlateCombo("##betabranch", &P.betaBranch, names.data(), (int)names.size());
            ImGui::TextDisabled("Players who chose this branch in Steam get this build.");
        }
        ImGui::BeginDisabled(names.empty());
        if (MainBtn("Make live")) {
            JobArgs* a = NewJob(J_SetLiveBeta, &p);
            a->buildId = P.betaBuild; a->branch = names[(size_t)P.betaBranch]; a->description = P.uploadDesc;
            StartJob(a, "Making the build live");
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (Btn("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// The typed-phrase dialog for "make live for everyone" and roll back (drawn from the page, so it works from any tab).
void DrawGoLiveDialog() {
    if (P.goLiveOpen) { ImGui::OpenPopup("Confirm: every player gets this"); P.goLiveOpen = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(UiPx(560.0f), 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Confirm: every player gets this", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushTextWrapPos(UiPx(540.0f));
        ImGui::TextUnformatted(P.plan.summary.c_str());
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::TextDisabled("Type this to confirm:");
        ImGui::TextColored(okaytheme::Current().warning, "%s", P.plan.phrase.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetNextItemWidth(UiPx(540.0f));
        ImGui::InputTextWithHint("##phrase", "Type the line above", P.typed, sizeof P.typed);
        ps::Confirmation c{P.plan.appId, P.plan.branch, P.plan.buildId, P.typed};
        std::string why;
        const bool match = ps::ConfirmationMatches(P.plan, c, why);
        ImGui::BeginDisabled(!match);
        if (MainBtn(P.plan.rollback ? "Roll back" : "Make live for everyone", 200.0f)) {
            if (pub::Product* p = pub::FindProduct(P.cat, P.goLiveFor)) {
                JobArgs* a = NewJob(J_SetLiveConfirmed, p);
                a->plan = P.plan; a->confirm = c; a->description = P.plan.rollback ? "rollback" : "";
                StartJob(a, P.plan.rollback ? "Rolling back" : "Making the build live for everyone");
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (Btn("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Product: Store page.
// ---------------------------------------------------------------------------------------------------------------------
const pub::FileCheck& ArtCheck(const pub::ArtSlot& slot, const std::string& path) {
    const std::string key = std::string(slot.id) + "|" + path;
    auto it = P.artChecks.find(key);
    if (it == P.artChecks.end()) it = P.artChecks.emplace(key, pub::CheckArtFile(slot, path)).first;
    return it->second;
}
ImU32 SeverityColour(pub::Severity s) {
    return s == pub::Severity::Ok ? okaytheme::SuccessFillU32() : s == pub::Severity::Error ? okaytheme::DangerFillU32() : okaytheme::WarningFillU32();
}

void DrawStorePage(pub::Product& p) {
    const pub::Capability edit = pub::FindStore("steam")->For(pub::Operation::StorePageEdit);
    BeginCard("##pub_text");
    Caps("STORE PAGE TEXT (A DRAFT KEPT ON THIS PC)");
    ImGui::SameLine(0, 10);
    if (ImGui::SmallButton("Open in Steamworks")) OpenExternal(edit.officialUrl);
    Tip("Steam has no way to change store pages from outside its website: copy each field there when it is ready.");
    ImGui::TextUnformatted("Short description"); Tip("Shown beside the main picture on the store page.");
    Area("##short", p.page.shortDescription, UiPx(52.0f));
    ImGui::TextUnformatted("About the game"); Tip("Steam: \"About This Game\".");
    Area("##about", p.page.about, UiPx(120.0f));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Tags"); ImGui::SameLine(UiPx(150.0f)); ListField("##tags", "Sandbox, Physics", p.page.tags, UiPx(420.0f));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Languages"); ImGui::SameLine(UiPx(150.0f)); ListField("##langs", "English, French", p.page.languages, UiPx(420.0f));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Price (US dollars)"); ImGui::SameLine(UiPx(150.0f)); Field("##price", "9.99 (0 = free)", p.page.priceUsd, UiPx(140.0f));
    Tip("Prices are proposed on the Steamworks site; this is your plan.");
    ImGui::TextUnformatted("System requirements");
    for (size_t i = 0; i < p.page.requirements.size(); ++i) {
        pub::SystemRequirements& r = p.page.requirements[i];
        ImGui::PushID((int)i);
        int os = IndexOf(kOsIds, 3, r.os);
        ImGui::SetNextItemWidth(UiPx(110.0f));
        if (SlateCombo("##ros", &os, kOsNames, 3)) { r.os = kOsIds[os]; P.dirty = true; }
        ImGui::SameLine(0, 6); Field("##rmin", "Minimum", r.minimum, UiPx(300.0f));
        ImGui::SameLine(0, 6); Field("##rrec", "Recommended", r.recommended, UiPx(300.0f));
        ImGui::PopID();
    }
    if (ImGui::SmallButton("Add a system")) { p.page.requirements.push_back({"windows", "", ""}); P.dirty = true; }
    ImGui::Dummy(ImVec2(0, 4));
    for (const pub::TextCheck& t : pub::CheckText(p)) {
        Pill(pub::SeverityName(t.severity), SeverityColour(t.severity));
        ImGui::SameLine(0, 6); ImGui::AlignTextToFramePadding(); ImGui::TextWrapped("%s", t.message.c_str());
    }
    ImGui::BeginDisabled(!P.dirty);
    if (MainBtn("Save draft")) { Save(); Toast("Draft saved on this PC", 1); }
    ImGui::EndDisabled();
    EndCard();

    BeginCard("##pub_art");
    Caps("PICTURES");
    ImGui::SameLine(0, 10);
    if (ImGui::SmallButton("Steam's picture rules")) OpenExternal("https://partner.steamgames.com/doc/store/assets");
    ImGui::TextDisabled("Sizes are checked here; you upload the files on the Steamworks site.");
    for (const pub::ArtSlot& slot : pub::ArtSlots()) {
        if (std::string(slot.id) == "screenshot" || std::string(slot.id) == "achievement_icon") continue;
        ImGui::PushID(slot.id);
        pub::ArtworkFile* af = nullptr;
        for (pub::ArtworkFile& a : p.page.artwork) if (a.slot == slot.id) af = &a;
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s%s", slot.name, slot.required ? " *" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s (%d x %d, %s)%s", slot.note, slot.width, slot.height, slot.formats, slot.required ? ". Required." : "");
        ImGui::SameLine(UiPx(240.0f));
        std::string path = af ? af->path : std::string();
        if (Field("##path", "Picture file", path, std::max(UiPx(200.0f), ImGui::GetContentRegionAvail().x - UiPx(190.0f)))) {
            if (!af) { p.page.artwork.push_back({slot.id, path}); }
            else af->path = path;
        }
        ImGui::SameLine(0, 6);
        if (ImGui::Button("Browse\xE2\x80\xA6", ImVec2(UiPx(84.0f), 0))) {
            const std::string pid = p.id, sid = slot.id;
            okay::filedialog::OpenOne(std::string("Picture for the ") + slot.name, path, {{"Pictures", {"*.png", "*.jpg", "*.jpeg", "*.ico"}}},
                [pid, sid](const std::string& picked) {
                    pub::Product* q = pub::FindProduct(P.cat, pid);
                    if (!q) return;
                    for (pub::ArtworkFile& a : q->page.artwork) if (a.slot == sid) { a.path = picked; P.dirty = true; return; }
                    q->page.artwork.push_back({sid, picked});
                    P.dirty = true;
                });
        }
        if (!path.empty()) {
            const pub::FileCheck& c = ArtCheck(slot, path);
            ImGui::SameLine(0, 8);
            Pill(pub::SeverityName(c.severity), SeverityColour(c.severity));
            if (c.severity != pub::Severity::Ok) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + UiPx(240.0f) - ImGui::GetStyle().WindowPadding.x);
                ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("%s", c.message.c_str()); ImGui::PopTextWrapPos();
            }
        }
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::Text("Screenshots (%d)", (int)p.page.screenshots.size());
    Tip("At least 1920 x 1080, 16:9, real game footage only.");
    for (size_t i = 0; i < p.page.screenshots.size(); ++i) {
        ImGui::PushID((int)i + 1000);
        const pub::FileCheck& c = ArtCheck(*pub::FindArtSlot("screenshot"), p.page.screenshots[i]);
        Pill(pub::SeverityName(c.severity), SeverityColour(c.severity));
        ImGui::SameLine(0, 6); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(FitText(p.page.screenshots[i], UiPx(420.0f)).c_str());
        ImGui::SameLine(0, 6);
        if (ImGui::SmallButton("Remove")) { p.page.screenshots.erase(p.page.screenshots.begin() + (long)i); P.dirty = true; ImGui::PopID(); break; }
        if (c.severity != pub::Severity::Ok) { ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("%s", c.message.c_str()); ImGui::PopTextWrapPos(); }
        ImGui::PopID();
    }
    if (Btn("Add screenshots")) {
        const std::string pid = p.id;
        okay::filedialog::Open("Screenshots", "", {{"Pictures", {"*.png", "*.jpg", "*.jpeg"}}}, true, [pid](const std::vector<std::string>& picked) {
            if (pub::Product* q = pub::FindProduct(P.cat, pid)) { for (const std::string& s : picked) q->page.screenshots.push_back(s); P.dirty = true; }
        });
    }
    EndCard();

    BeginCard("##pub_preview");
    Caps("PREVIEW");
    ImGui::TextDisabled("A rough layout of the page from your draft (Steam's own preview is on the Steamworks site).");
    for (const pub::PreviewBlock& b : pub::Preview(p)) {
        if (b.kind == "title") { ImGui::SetWindowFontScale(1.35f); ImGui::TextUnformatted(b.text.c_str()); ImGui::SetWindowFontScale(1.0f); }
        else if (b.kind == "header_image") {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float w = UiPx(368.0f), h = UiPx(172.0f);   // 920 x 430 at 40%
            ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + w, at.y + h), okaytheme::U32(kAccent, 0.25f), 6.0f);
            ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + 10, at.y + 10), okaytheme::TextDimU32(), FitText(b.items.empty() ? "" : b.items[0], w - 20).c_str());
            ImGui::Dummy(ImVec2(w, h));
        } else if (b.kind == "tags") { if (!b.items.empty()) { for (size_t i = 0; i < b.items.size(); ++i) { if (i) ImGui::SameLine(0, 6); Pill(b.items[i].c_str(), okaytheme::Ink(40)); } } }
        else if (b.kind == "screenshots" || b.kind == "trailers") { if (!b.items.empty()) ImGui::TextDisabled("%d %s", (int)b.items.size(), b.kind.c_str()); }
        else if (b.kind == "requirements" || b.kind == "languages") {
            if (b.items.empty()) continue;
            Caps(b.kind == "requirements" ? "SYSTEM REQUIREMENTS" : "LANGUAGES");
            for (const std::string& s : b.items) ImGui::BulletText("%s", s.c_str());
        } else if (b.kind == "price" || b.kind == "status") ImGui::TextDisabled("%s: %s", b.kind == "price" ? "Price" : "Status", b.text.c_str());
        else { ImGui::PushTextWrapPos(0.0f); ImGui::TextUnformatted(b.text.c_str()); ImGui::PopTextWrapPos(); }
    }
    EndCard();
}

// ---------------------------------------------------------------------------------------------------------------------
// Product: the steps to release.
// ---------------------------------------------------------------------------------------------------------------------
void DrawSteps(pub::Product& p) {
    const std::vector<pub::WizardStep> steps = pub::SteamWizard(P.cat, p);
    int n = 0;
    for (const pub::WizardStep& s : steps) {
        ++n;
        ImGui::PushID(n);
        BeginCard("##step");
        const ImU32 col = s.state == pub::StepState::Complete ? okaytheme::SuccessFillU32() : s.state == pub::StepState::Blocked ? okaytheme::DangerFillU32()
                        : s.state == pub::StepState::PendingReview ? okaytheme::WarningFillU32() : okaytheme::TextDimU32();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%d.", n);
        ImGui::SameLine(0, 8);
        ImGui::SetWindowFontScale(1.1f); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(s.title.c_str()); ImGui::SetWindowFontScale(1.0f);
        ImGui::SameLine(0, 10);
        Pill(pub::StepStateName(s.state), col);
        ImGui::PushTextWrapPos(0.0f);
        if (!s.reason.empty()) ImGui::TextColored(okaytheme::Current().warning, "%s", s.reason.c_str());
        if (!s.next.empty()) ImGui::TextUnformatted(s.next.c_str());
        ImGui::PopTextWrapPos();
        for (const pub::ManualTick& t : s.ticks) {
            bool on = pub::HasManualStep(p, t.id);
            if (ImGui::Checkbox(t.text, &on)) {
                pub::SetManualStep(p, t.id, on);
                Save();
                g_audit.Record({pub::kActConfigChange, "product:" + p.id, {{"step", t.id}, {"done", on ? "yes" : "no"}}, "ok", 0});
            }
        }
        if (!s.officialUrl.empty()) { if (ImGui::SmallButton("Open Valve's page")) OpenExternal(s.officialUrl); }
        if (!s.sources.empty()) { ImGui::SameLine(0, 10); ImGui::TextDisabled("Source: %s", s.sources.front().c_str()); }
        EndCard();
        ImGui::PopID();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Product: Steam features.
// ---------------------------------------------------------------------------------------------------------------------
void DrawFeatures(pub::Product& p, const Results& R) {
    for (const ps::Feature& f : ps::Features()) {
        ImGui::PushID(f.id.c_str());
        BeginCard("##feat");
        ImGui::SetWindowFontScale(1.1f); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(f.name.c_str()); ImGui::SetWindowFontScale(1.0f);
        ImGui::SameLine(0, 10);
        Pill(f.here == pub::Support::Direct ? "Manage here" : "On the Steamworks website",
             f.here == pub::Support::Direct ? okaytheme::SuccessFillU32() : okaytheme::U32(kAccent));
        ImGui::SameLine(0, 10);
        if (ImGui::SmallButton("Valve's page")) OpenExternal(f.officialUrl);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(("Here: " + f.managedHere).c_str());
        ImGui::TextDisabled("%s", ("On the website: " + f.onWebsite).c_str());
        ImGui::PopTextWrapPos();
        for (size_t i = 0; i < f.steps.size(); ++i) ImGui::TextDisabled("%d. %s", (int)i + 1, f.steps[i].c_str());

        if (f.id == "achievements") {
            if (Btn("Get the list from Steam")) StartJob(NewJob(J_Schema, &p), "Reading the achievements");
            if (R.schemaLoaded) {
                ImGui::SameLine(0, 8);
                if (Btn("Copy as CSV")) { ImGui::SetClipboardText(ps::AchievementsCsv(R.achievements).c_str()); Toast("Copied", 1); }
                for (const ps::AchievementDef& a : R.achievements) ImGui::BulletText("%s  (%s)%s", a.displayName.c_str(), a.apiName.c_str(), a.hidden ? "  hidden" : "");
                ImGui::SetNextItemWidth(UiPx(520.0f));
                ImGui::InputTextWithHint("##used", "Ids the game unlocks, comma separated (ACH_WIN, ...)", P.usedAchievements, sizeof P.usedAchievements);
                for (const std::string& m : ps::MissingAchievements(R.achievements, okay::str::SplitTrimmed(P.usedAchievements, ',')))
                    ImGui::TextColored(okaytheme::Current().danger, "%s", m.c_str());
            }
        } else if (f.id == "cloud") {
            static const std::vector<std::string> roots = ps::AutoCloudRootNames();
            std::vector<const char*> rn;
            for (const std::string& s : roots) rn.push_back(s.c_str());
            for (size_t i = 0; i < P.cloudRoots.size(); ++i) {
                ps::AutoCloudRoot& r = P.cloudRoots[i];
                ImGui::PushID((int)i);
                int cur = (int)(std::find(roots.begin(), roots.end(), r.root) - roots.begin());
                ImGui::SetNextItemWidth(UiPx(200.0f));
                if (SlateCombo("##root", &cur, rn.data(), (int)rn.size())) r.root = roots[(size_t)cur];
                Tip("Where the saves are, as the Steamworks site names it (names unverified).");
                ImGui::SameLine(0, 6); Field("##sub", "Folder inside it", r.subdirectory, UiPx(220.0f));
                ImGui::SameLine(0, 6); Field("##pat", "*.sav", r.pattern, UiPx(100.0f));
                ImGui::SameLine(0, 6); ImGui::Checkbox("Subfolders too", &r.recursive);
                ImGui::PopID();
            }
            if (ImGui::SmallButton("Add a save folder")) P.cloudRoots.push_back({"WinAppDataRoaming", "", "*.sav", "Windows", false});
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Copy the lines for Steamworks")) { ImGui::SetClipboardText(ps::AutoCloudText(P.cloudRoots).c_str()); Toast("Copied", 1); }
        } else if (f.id == "input") {
            if (ImGui::SmallButton("Copy the actions file")) { ImGui::SetClipboardText(ps::InputActionsVdf(P.inputSets).c_str()); Toast("Copied", 1); }
            Tip("A starting point for game_actions_<app>.vdf (Steam Input's in-game actions file; layout unverified: check it in the configurator).");
            ImGui::SameLine(0, 8);
            ImGui::TextDisabled("Save it as %s in controller_config.", ps::InputActionsFileName(p.steam.appId).c_str());
        } else if (f.id == "deck") {
            ImGui::Text("Steam Deck checklist: %d of %d", ps::DeckTicked(p), (int)ps::DeckChecklist().size());
            for (const ps::DeckItem& d : ps::DeckChecklist()) {
                bool on = pub::HasManualStep(p, ps::DeckTickId(d.id));
                std::string label = d.category + ": " + d.text + (d.unverified ? " (unverified)" : "");
                if (ImGui::Checkbox(label.c_str(), &on)) { pub::SetManualStep(p, ps::DeckTickId(d.id), on); Save(); }
            }
        }
        EndCard();
        ImGui::PopID();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Screen: connection.
// ---------------------------------------------------------------------------------------------------------------------
void DrawConnection(const Results& R) {
    const fs::path cfg = ConfigDir();
    BeginCard("##pub_secrets");
    Caps("SAVED ON THIS PC, PROTECTED BY WINDOWS");
    ImGui::TextDisabled("Typed into a hidden box, then never shown again, never logged and never sent to our server.");
    auto secretRow = [&](const char* label, const char* tip, pub::SecretKind kind, char* buf, size_t cap, bool allowed, const char* perm) {
        ImGui::PushID(label);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label); Tip(tip);
        ImGui::SameLine(UiPx(260.0f));
        const bool have = P.demo || pub::HasSecret(cfg, kind);
        Pill(have ? "Saved" : "Not saved", have ? okaytheme::SuccessFillU32() : okaytheme::TextDimU32());
        ImGui::SameLine(0, 8);
        ImGui::BeginDisabled(!allowed);
        ImGui::SetNextItemWidth(UiPx(260.0f));
        ImGui::InputTextWithHint("##v", have ? "Type a new one to replace it" : "Paste it here", buf, cap, ImGuiInputTextFlags_Password);
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!buf[0]);
        if (Btn("Save", 80.0f)) {
            if (P.demo) Toast("Demo: nothing is saved", 0);
            else if (pub::SaveSecret(cfg, kind, buf)) {
                Toast("Saved", 1);
                g_audit.Record({pub::kActSecretsSave, "steam", {{"which", kind == pub::SecretKind::SteamWebApiKey ? "web_api" : "build_account"}}, "ok", 0});
            } else Toast("Could not save it.", 2);
            std::fill(buf, buf + cap, '\0');
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!have);
        if (Btn("Forget", 80.0f)) {
            if (!P.demo && pub::ForgetSecret(cfg, kind))
                g_audit.Record({pub::kActSecretsForget, "steam", {{"which", kind == pub::SecretKind::SteamWebApiKey ? "web_api" : "build_account"}}, "ok", 0});
            Toast(P.demo ? "Demo: nothing is changed" : "Forgotten", 1);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        PermNote(allowed, perm);
        ImGui::PopID();
    };
    secretRow("Upload account password", "The password of the Steam account in each product's \"Upload account\". Optional: SteamCMD remembers a sign-in on this PC.",
              pub::SecretKind::SteamBuildPassword, P.passBox, sizeof P.passBox, R.canUpload, "upload");
    secretRow("Steamworks publisher key", "Steam calls this the publisher Web API key (Users & Permissions > Manage Groups). It reads build history and makes builds live.",
              pub::SecretKind::SteamWebApiKey, P.keyBox, sizeof P.keyBox, R.canSecrets, "secrets");
    EndCard();

    BeginCard("##pub_tool");
    Caps("STEAMCMD (VALVE'S UPLOAD PROGRAM)");
    std::string configured;
    if (const pub::Product* o = Open()) configured = o->steam.steamcmdPath;
    ps::ToolLocation tool = ps::FindSteamCmd(configured, pub::ToolsDir(cfg));
    if (P.demo) tool = {"C:\\Users\\nova\\AppData\\Roaming\\OkaySpace\\publishing\\tools\\steamcmd\\steamcmd.exe", "downloaded by the launcher"};
    if (!tool.path.empty()) { Pill("Found", okaytheme::SuccessFillU32()); ImGui::SameLine(0, 8); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s (%s)", tool.path.c_str(), tool.source.c_str()); }
    else { Pill("Not found", okaytheme::DangerFillU32()); ImGui::SameLine(0, 8); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Not in the launcher's tools folder, on PATH or in the usual folders."); }
    if (Btn("Download from Valve")) StartJob(NewJob(J_Install), "Downloading SteamCMD from Valve");
    Tip(ps::kSteamCmdWindowsUrl);
    ImGui::SameLine(0, 8);
    ImGui::BeginDisabled(tool.path.empty());
    if (Btn("Check")) StartJob(NewJob(J_Check), "Starting SteamCMD (its first start updates itself)");
    ImGui::EndDisabled();
    if (R.checkDone) {
        ImGui::SameLine(0, 8);
        ImGui::TextDisabled("Last check: %s, exit code %d%s", R.check.finished ? "finished" : "did not finish", R.check.exitCode,
                            R.check.updated ? ", updated itself" : "");
    }
    EndCard();

    BeginCard("##pub_diag");
    Caps("DIAGNOSTICS");
    std::vector<const char*> names;
    for (const pub::Product& p : P.cat.products) names.push_back(p.name.c_str());
    if (names.empty()) ImGui::TextDisabled("Add a product first.");
    else {
        if (P.diagProduct >= (int)names.size()) P.diagProduct = 0;
        ImGui::SetNextItemWidth(UiPx(260.0f));
        SlateCombo("##diagp", &P.diagProduct, names.data(), (int)names.size());
        ImGui::SameLine(0, 8);
        if (MainBtn("Run diagnostics")) StartJob(NewJob(J_Diagnose, &P.cat.products[(size_t)P.diagProduct]), "Running the diagnostics");
    }
    for (const ps::Diagnostic& d : R.diagnostics) {
        ImGui::PushID(d.id.c_str());
        Pill(ps::CheckStateName(d.state), StateColour(d.state));
        ImGui::SameLine(0, 8);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(d.title.c_str());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", d.result.c_str());
        if (!d.fix.empty()) ImGui::Text("What to do: %s", d.fix.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopID();
    }
    EndCard();

    BeginCard("##pub_apps");
    Caps("MY STEAM APPS");
    if (Btn("List my apps")) StartJob(NewJob(J_ListApps), "Asking Steam for your apps");
    Tip("The apps the publisher key can manage (Steam: GetPartnerAppListForWebAPIKey).");
    for (const ps::AppEntry& a : R.apps) {
        ImGui::PushID((int)a.appId);
        bool known = false;
        for (const pub::Product& p : P.cat.products) if (p.steam.appId == a.appId) known = true;
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%u  %s", a.appId, a.name.c_str());
        ImGui::SameLine(0, 8); ImGui::TextDisabled("%s", a.type.c_str());
        ImGui::SameLine(0, 8);
        if (known) ImGui::TextDisabled("(already a product)");
        else if (ImGui::SmallButton("Add as a product")) {
            pub::Product np;
            np.name = a.name.empty() ? "App " + std::to_string(a.appId) : a.name;
            np.id = pub::MakeProductId(P.cat, np.name);
            const std::string t = okay::str::LowerAscii(a.type);
            np.kind = t == "dlc" ? pub::ProductKind::Dlc : t == "demo" ? pub::ProductKind::Demo : t == "application" || t == "tool" ? pub::ProductKind::Software : pub::ProductKind::Game;
            np.steam.appId = a.appId;
            np.steam.depots = {pub::DefaultDepot(a.appId, "")};
            np.steam.branches = {{"default", "Everyone", false}};
            P.cat.products.push_back(np);
            Save();
            g_audit.Record({pub::kActConfigChange, "product:" + np.id, {{"change", "imported"}, {"app", std::to_string(a.appId)}}, "ok", 0});
            Toast("Added " + np.name, 1);
        }
        ImGui::PopID();
    }
    EndCard();
}

// ---------------------------------------------------------------------------------------------------------------------
// Screen: activity.
// ---------------------------------------------------------------------------------------------------------------------
// An audit action in plain words (the stored names are the server's: PublishingAudit.hpp).
std::string ActionWords(const std::string& a) {
    static const std::pair<const char*, const char*> kWords[] = {
        {pub::kActUploadStart, "Upload started"}, {pub::kActUploadDone, "Uploaded"}, {pub::kActUploadFailed, "Upload failed"},
        {pub::kActGoLiveBeta, "Made live on a test branch"}, {pub::kActGoLiveDefault, "Made live for everyone"},
        {pub::kActGoLiveRollback, "Rolled back"}, {pub::kActSecretsSave, "Saved a password or key"}, {pub::kActSecretsForget, "Forgot a password or key"},
        {pub::kActConnect, "Checked the Steam connection"}, {pub::kActConfigChange, "Changed settings"}, {pub::kActDiagnostics, "Ran diagnostics"},
        {pub::kActToolInstall, "Downloaded SteamCMD"}};
    for (const auto& w : kWords) if (a == w.first) return w.second;
    return a;
}

void DrawActivity() {
    BeginCard("##pub_activity");
    Caps("ACTIVITY ON THIS PC");
    ImGui::TextDisabled("Every publishing action from this PC, newest first. The server's copy, for every admin, is in Admin > Audit log.");
    std::vector<okay::json::Value> rows;
    if (P.demo) {
        const long now = (long)std::time(nullptr);
        auto add = [&](const char* a, const char* t, const char* d, const char* o, long ago) {
            okay::json::Value v = okay::json::Value::Obj();
            v.Set("at", okay::json::Value::Num((double)(now - ago))); v.Set("action", okay::json::Value::Str(a)); v.Set("target", okay::json::Value::Str(t));
            okay::json::Value dv = okay::json::Value::Obj(); dv.Set("branch", okay::json::Value::Str(d)); v.Set("detail", dv);
            v.Set("outcome", okay::json::Value::Str(o)); rows.push_back(v); };
        add("upload_done", "steam:2201450 build 16101977", "beta", "ok", 6 * 3600);
        add("upload_start", "steam:2201450", "beta", "ok", 6 * 3600 + 900);
        add("golive_default", "steam:2201450 build 16055120", "default", "ok", 3 * 86400);
        add("upload_failed", "steam:2201450", "", "failed", 4 * 86400 + 600);
        add("secrets_save", "steam", "", "ok", 10 * 86400);
    } else {
        std::istringstream in(okayfile::ReadAll(pub::AuditLogFile(ConfigDir())));
        std::string line;
        while (std::getline(in, line)) { okay::json::Value v; if (okay::json::Parse(line, v) && v.IsObject()) rows.push_back(v); }
        std::reverse(rows.begin(), rows.end());
        if (rows.size() > 300) rows.resize(300);
    }
    if (rows.empty()) ImGui::TextDisabled("Nothing yet.");
    if (!rows.empty() && ImGui::BeginTable("##act", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("When", ImGuiTableColumnFlags_WidthFixed, UiPx(120.0f));
        ImGui::TableSetupColumn("What", ImGuiTableColumnFlags_WidthFixed, UiPx(220.0f));
        ImGui::TableSetupColumn("On");
        ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthFixed, UiPx(90.0f));
        ImGui::TableHeadersRow();
        for (const okay::json::Value& v : rows) {
            auto str = [&](const char* k) { const okay::json::Value* x = v.Get(k); return x && x->IsString() ? x->string : std::string(); };
            const okay::json::Value* at = v.Get("at");
            const std::string act = ActionWords(str("action"));
            std::string detail;
            if (const okay::json::Value* d = v.Get("detail"); d && d->IsObject())
                for (const auto& kv : d->object) if (kv.second.IsString() && !kv.second.string.empty()) detail += "  " + kv.first + ": " + kv.second.string;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextDisabled("%s", at && at->IsNumber() ? RelTime((long)at->number).c_str() : "-");
            ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(act.c_str());
            ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted((str("target") + detail).c_str());
            ImGui::TableSetColumnIndex(3);
            const std::string o = str("outcome");
            if (o == "ok") ImGui::TextColored(okaytheme::Current().success, "done"); else ImGui::TextColored(okaytheme::Current().danger, "%s", o.c_str());
        }
        ImGui::EndTable();
    }
    EndCard();
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The page.
// ---------------------------------------------------------------------------------------------------------------------
void DrawPublishingAdmin(okay::account::AccountService& account) {
    g_signedInAs = account.IsLoggedIn() ? account.CurrentSession().username : std::string("admin");
    if (!g_pubMutex) g_pubMutex = okay::thr::CreateMutex();
    if (!P.loaded) {
        P.loaded = true;
        P.demo = std::getenv("OKAY_UI_DEMO_USER") != nullptr;
        g_audit.demo = P.demo;
        if (P.demo) {
            SeedDemo();
            const std::string v = std::getenv("OKAY_UI_DEMO_PUBVIEW") ? std::getenv("OKAY_UI_DEMO_PUBVIEW") : "";   // (env: dev screenshot hook)
            if (v == "connection") P.screen = 2;
            else if (v == "activity") P.screen = 3;
            else if (!v.empty() && v != "overview") {
                P.screen = 1; P.open = "okay-sandbox";
                P.productTab = v == "setup" ? 0 : v == "store" ? 2 : v == "wizard" ? 3 : v == "features" ? 4 : 1;
                P.forceTab = 2;
                if (v == "upload") P.demoUpload = true;
                if (v == "golive") { P.plan = ps::PlanGoLive(2201450, "default", 16101977, 16055120); P.goLiveOpen = true; P.goLiveFor = "okay-sandbox"; }
            }
        } else {
            std::string err;
            if (!pub::LoadCatalog(pub::CatalogFile(ConfigDir()), P.cat, &err)) P.loadError = err;
            StartJob(NewJob(J_Perms), "Checking your publishing permission");
        }
    }
    // Pick up what the worker finished.
    Results R;
    Locked([&] {
        if (!g_pubRes.toast.empty()) { Toast(g_pubRes.toast, g_pubRes.toastKind); g_pubRes.toast.clear(); }
        if (g_pubRes.saveHistory) {
            g_pubRes.saveHistory = false;
            if (pub::Product* p = pub::FindProduct(P.cat, g_pubRes.historyFor)) { p->history.push_back(g_pubRes.historyLine); Save(); }
        }
        R = g_pubRes;
    });
    // A finished upload goes into the product's history.
    if (P.upload) {
        P.upload->Poll();
        for (std::string& l : P.upload->TakeLines()) { P.log.push_back(l); if (P.log.size() > 2000) P.log.pop_front(); }
        pub::BuildRecord rec;
        if (!P.upload->Running() && P.upload->Finished(rec)) {
            if (pub::Product* p = pub::FindProduct(P.cat, P.uploadFor)) { p->history.push_back(rec); Save(); }
            Toast(rec.result == "ok" ? "Uploaded: Steam build " + std::to_string(rec.buildId) : rec.result == "preview" ? "Check finished: nothing was uploaded"
                  : rec.result == "cancelled" ? "Upload cancelled" : "The upload failed: see the log", rec.result == "failed" ? 2 : 1);
            P.upload.reset();
            P.uploadFor.clear();
        }
    }

    // ---- Permission ----
    if (!R.permsKnown) { ImGui::TextDisabled("Checking your publishing permission\xE2\x80\xA6"); return; }
    if (!R.canView) {
        BeginCard("##pub_noperm");
        ImGui::TextUnformatted("You need the publishing permission to use this page.");
        ImGui::TextDisabled("%s", R.permsWhy.empty() ? "The owner gives it in the server's admin permissions (docs/sql/admin.sql)." : R.permsWhy.c_str());
        EndCard();
        return;
    }
    if (!P.loadError.empty()) ImGui::TextColored(okaytheme::Current().danger, "%s", P.loadError.c_str());

    // ---- Header: where we are ----
    {
        static const char* kScreens[] = {"Products", "Connection", "Activity"};
        const int mapScreen[] = {0, 2, 3};
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 6);
            const bool on = P.screen == mapScreen[i] || (i == 0 && P.screen == 1);
            if (on) { if (MainBtn(kScreens[i], 110.0f)) { P.screen = mapScreen[i]; } }
            else if (Btn(kScreens[i], 110.0f)) P.screen = mapScreen[i];
        }
        if (g_pubBusy) { ImGui::SameLine(0, 16); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s\xE2\x80\xA6", g_pubBusyWhat.c_str()); }
        if (P.demo) { ImGui::SameLine(0, 16); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("(demo data)"); }
        ImGui::Dummy(ImVec2(0, 6));
    }

    ImGui::BeginChild("##pub_scroll", ImVec2(0, 0), ImGuiChildFlags_None);
    if (P.demo) {   // (env: dev screenshot hook) scroll down to the part being looked at, for a few frames while it lays out
        static int frames = 0;
        if (const char* sy = std::getenv("OKAY_UI_DEMO_PUBSCROLL"); sy && frames < 30) { ++frames; ImGui::SetScrollY((float)std::atof(sy)); }
    }
    pub::Product* p = Open();
    if (P.screen == 1 && !p) P.screen = 0;
    if (P.screen == 0) DrawProducts(R);
    else if (P.screen == 2) DrawConnection(R);
    else if (P.screen == 3) DrawActivity();
    else if (p) {
        if (Btn("\xE2\x80\xB9 All products")) { P.screen = 0; }
        ImGui::SameLine(0, 12);
        ImGui::SetWindowFontScale(1.3f); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(p->name.c_str()); ImGui::SetWindowFontScale(1.0f);
        ImGui::SameLine(0, 10);
        Pill(pub::ProductKindName(p->kind), okaytheme::U32(kAccent));
        ImGui::Dummy(ImVec2(0, 4));
        static const char* kTabs[] = {"Setup", "Builds", "Store page", "Steps to release", "Steam features"};
        if (ImGui::BeginTabBar("##pub_tabs", 0)) {
            for (int i = 0; i < 5; ++i) {
                const int flags = (P.forceTab > 0 && P.productTab == i) ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(kTabs[i], nullptr, flags)) { if (P.forceTab <= 0) P.productTab = i; ImGui::EndTabItem(); }
            }
            ImGui::EndTabBar();
            if (P.forceTab > 0) --P.forceTab;
        }
        ImGui::Dummy(ImVec2(0, 4));
        switch (P.productTab) {
            case 0: DrawSetup(*p); break;
            case 1: DrawBuilds(*p, R); break;
            case 2: DrawStorePage(*p); break;
            case 3: DrawSteps(*p); break;
            default: DrawFeatures(*p, R); break;
        }
    }
    DrawGoLiveDialog();

    // Removals need a yes.
    auto confirmRemove = [&](std::string& what, const char* title, const char* text, const std::function<void()>& doIt) {
        if (!what.empty() && !ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextUnformatted(text);
            if (MainBtn("Remove")) { doIt(); what.clear(); ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (Btn("Cancel")) { what.clear(); ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }
    };
    if (p) {
        confirmRemove(P.removeDepot, "Remove this file set?", "It is only removed from this product here; Steam keeps the depot.", [&] {
            const size_t i = (size_t)std::atoi(P.removeDepot.c_str());
            if (i < p->steam.depots.size()) { p->steam.depots.erase(p->steam.depots.begin() + (long)i); P.dirty = true; }
        });
        confirmRemove(P.removeBranch, "Remove this branch?", "It is only removed from this list; the branch on Steam stays.", [&] {
            const size_t i = (size_t)std::atoi(P.removeBranch.c_str());
            if (i < p->steam.branches.size()) { p->steam.branches.erase(p->steam.branches.begin() + (long)i); P.dirty = true; }
        });
    }
    confirmRemove(P.removeProduct, "Remove this product?", "Its settings and build history on this PC are deleted. Nothing changes on Steam.", [&] {
        const std::string id = P.removeProduct;
        P.cat.products.erase(std::remove_if(P.cat.products.begin(), P.cat.products.end(), [&](const pub::Product& q) { return q.id == id; }), P.cat.products.end());
        Save();
        g_audit.Record({pub::kActConfigChange, "product:" + id, {{"change", "removed"}}, "ok", 0});
        P.open.clear(); P.screen = 0;
    });
    ImGui::EndChild();
}

} // namespace okl
