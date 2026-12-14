// The Publishing Manager core (launcher/Publishing/): the product model and its JSON, the storefront adapters, the SteamPipe
// scripts and the steamcmd output reader, steamcmd runs through a fake steamcmd (tests/fake_steamcmd.cpp), the Steamworks Web
// API client against a recording transport (golden requests), rollback and go-live confirmations, store page and art checks,
// the guided wizard, the Steam features helpers, credentials, the audit sinks and the export helper.
#include "test_framework.hpp"

#include "PublishingModel.hpp"
#include "Storefronts.hpp"
#include "SteamPipe.hpp"
#include "SteamCmd.hpp"
#include "publishing_test_util.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace okaypub;
using pubtest::Contains;
using pubtest::Get;
using pubtest::TempDir;

#ifndef FAKE_STEAMCMD
#error "FAKE_STEAMCMD must be the path of the fake steamcmd test program"
#endif

namespace {

void Put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

Product SampleGame(const fs::path& content) {
    Product p;
    p.id = "okay-sandbox";
    p.name = "Okay Sandbox";
    p.kind = ProductKind::Game;
    p.version = "1.2.0";
    p.platforms = {"windows", "linux"};
    p.status = ReleaseStatus::ComingSoon;
    p.steam.appId = 1172560;
    p.steam.buildAccount = "builder";
    p.steam.steamId = "76561197960287930";
    p.steam.depots.push_back(DefaultDepot(1172560, content.string()));
    SteamDepot lin;
    lin.depotId = 1172562;
    lin.label = "Linux \"64\"";
    lin.os = "linux";
    lin.arch = "64";
    lin.contentRoot = (content / "linux").string();
    lin.exclusions = {"*.pdb"};
    p.steam.depots.push_back(lin);
    p.steam.branches = {{"default", "Everyone", false}, {"beta", "Testers", true}};
    p.steam.setLiveBranch = "beta";
    p.page.shortDescription = "A sandbox.";
    p.page.about = "Build things.\nLine two \"quoted\".";
    p.page.tags = {"Sandbox", "Indie"};
    p.page.requirements = {{"windows", "Windows 10", "Windows 11"}};
    p.page.artwork = {{"header_capsule", "art/header.png"}};
    p.page.priceUsd = "9.99";
    BuildRecord b;
    b.appId = 1172560;
    b.buildId = 18446744073709551615ull;   // the largest 64-bit id must survive JSON (kept as text)
    b.version = "1.1.0";
    b.description = "first";
    b.branchSetLive = "beta";
    b.by = "admin";
    b.at = 1765000000;
    b.result = "ok";
    p.history.push_back(b);
    p.manualSteps = {"pricing"};
    p.notes = "n";
    return p;
}

void TestModel() {
    TEST_STEP("model and JSON");
    const fs::path dir = TempDir("model");
    Catalog c;
    c.products.push_back(SampleGame(dir / "content"));
    Product dlc;
    dlc.id = MakeProductId(c, "Okay Sandbox!!");
    CHECK(dlc.id == "okay-sandbox-2");
    dlc.name = "Okay Sandbox: Extra";
    dlc.kind = ProductKind::Dlc;
    dlc.parentId = "okay-sandbox";
    c.products.push_back(dlc);
    CHECK(MakeProductId(c, "   ") == "product");

    const std::string text = ToJson(c);
    Catalog back;
    std::string err;
    CHECK(FromJson(text, back, &err));
    CHECK(ToJson(back) == text);   // a full round trip writes the same bytes
    const Product* g = FindProduct(back, "okay-sandbox");
    CHECK(g && g->history.size() == 1 && g->history[0].buildId == 18446744073709551615ull);
    CHECK(g && g->steam.depots.size() == 2 && g->steam.depots[1].label == "Linux \"64\"");
    CHECK(g && g->page.about == "Build things.\nLine two \"quoted\".");
    CHECK(g && g->status == ReleaseStatus::ComingSoon && g->steam.branches[1].passwordProtected);
    const Product* d = FindProduct(back, "okay-sandbox-2");
    CHECK(d && d->kind == ProductKind::Dlc && d->parentId == "okay-sandbox");

    // Save / load through the file, atomically.
    const fs::path file = CatalogFile(dir);
    CHECK(file == dir / "publishing" / "products.json");
    CHECK(SaveCatalog(file, c, &err));
    Catalog loaded;
    CHECK(LoadCatalog(file, loaded, &err));
    CHECK(ToJson(loaded) == text);
    Catalog none;
    CHECK(LoadCatalog(dir / "missing.json", none, &err) && none.products.empty());

    // Bad input.
    Catalog bad;
    CHECK(!FromJson("{not json", bad, &err) && Contains(err, "not valid JSON"));
    CHECK(!FromJson("[1,2]", bad, &err));
    CHECK(!FromJson("{\"format\":9,\"products\":[]}", bad, &err) && Contains(err, "newer launcher"));
    CHECK(FromJson("{\"products\":[{\"id\":\"x\",\"kind\":\"spaceship\",\"steam\":{\"app_id\":-4}}]}", bad, &err));
    CHECK(bad.products.size() == 1 && bad.products[0].kind == ProductKind::Game && bad.products[0].steam.appId == 0);

    // Checks.
    CHECK(CheckProduct(c, c.products[0]).empty());
    Product orphan = dlc;
    orphan.parentId = "nope";
    CHECK(!CheckProduct(c, orphan).empty());
    Product dlcOfDlc = dlc;
    dlcOfDlc.parentId = dlc.id;
    CHECK(!CheckProduct(c, dlcOfDlc).empty());
    Product liveDefault = c.products[0];
    liveDefault.steam.setLiveBranch = "default";
    bool sawDefault = false;
    for (const Issue& i : CheckProduct(c, liveDefault)) if (i.field == "steam.setLiveBranch") sawDefault = true;
    CHECK(sawDefault);
    Product dupDepot = c.products[0];
    dupDepot.steam.depots[1].depotId = dupDepot.steam.depots[0].depotId;
    CHECK(!CheckProduct(c, dupDepot).empty());
    Product badSteamId = c.products[0];
    badSteamId.steam.steamId = "7656x";
    CHECK(!CheckProduct(c, badSteamId).empty());
    CHECK(SteamBranchNameOk("beta-2.x") && !SteamBranchNameOk("") && !SteamBranchNameOk("a b"));
    CHECK(IsDefaultBranch("default") && IsDefaultBranch("public") && !IsDefaultBranch("beta"));
    CHECK(DigitsToU64("18446744073709551615") == 18446744073709551615ull && DigitsToU64("18446744073709551616") == 0);
    CHECK(DigitsToU64("12a") == 0 && DigitsToU64("") == 0 && DigitsToU64("076561197960287930") == 76561197960287930ull);

    // No secret-shaped field in the saved model.
    CHECK(!Contains(text, "password\"") && !Contains(text, "\"key\"") && !Contains(text, "secret"));
}

void TestStorefronts() {
    TEST_STEP("storefront adapters");
    const auto& all = AllStores();
    CHECK(all.size() == 8);
    CHECK(all[0]->Info().id == "steam" && all[0]->Info().status == AdapterStatus::Built);
    for (const char* id : {"epic", "gog", "itch", "microsoft", "apple", "google", "okaystore"}) {
        const StoreAdapter* s = FindStore(id);
        CHECK(s != nullptr);
        if (!s) continue;
        CHECK(s->Info().status == AdapterStatus::NotBuiltYet);
        CHECK(!s->Info().officialTool.empty());
        // Nothing is Direct on a store that is not built.
        for (const Capability& cap : s->Capabilities()) CHECK(cap.support != Support::Direct);
    }
    CHECK(FindStore("nope") == nullptr);
    const StoreAdapter* steam = FindStore("steam");
    CHECK(steam->For(Operation::UploadBuild).support == Support::Direct);
    CHECK(steam->For(Operation::Pricing).support == Support::Guided);
    CHECK(steam->For(Operation::Release).support == Support::Guided && !steam->For(Operation::Release).steps.empty());
    CHECK(steam->For(Operation::CreateApp).support == Support::Guided);
    for (const Capability& cap : steam->Capabilities())
        if (cap.support == Support::Guided) CHECK(Contains(cap.officialUrl, "partner.steamgames.com"));
    CHECK(FindStore("okaystore")->For(Operation::UploadBuild).support == Support::Guided);
    CHECK(std::string(OperationName(Operation::Rollback)) == "Go back to an earlier build");
}

void TestScripts() {
    TEST_STEP("SteamPipe scripts");
    const fs::path dir = TempDir("scripts");
    const Product p = SampleGame(dir / "content");
    steam::ScriptOptions o;
    o.description = "Release \"1.2\"\nnext";
    o.setLiveBranch = "beta";
    steam::Scripts s;
    std::vector<std::string> errors;
    const fs::path scriptDir = dir / "scripts";
    CHECK(steam::MakeScripts(p, o, scriptDir, s, errors));
    CHECK(s.app.name == "app_build_1172560.vdf");
    CHECK(Contains(s.app.text, "\"AppID\" \"1172560\""));
    CHECK(Contains(s.app.text, "\"Desc\" \"Release '1.2' next\""));   // quotes and line breaks cannot break the VDF
    CHECK(Contains(s.app.text, "\"SetLive\" \"beta\""));
    CHECK(Contains(s.app.text, "\"Preview\" \"0\""));
    CHECK(Contains(s.app.text, "\"1172561\" \"depot_build_1172561.vdf\"") && Contains(s.app.text, "\"1172562\" \"depot_build_1172562.vdf\""));
    const std::string sep(1, (char)fs::path::preferred_separator);
    CHECK(Contains(s.app.text, "\"ContentRoot\" \".." + sep + "content" + sep + "\""));   // relative to the script folder
    CHECK(s.depots.size() == 2);
    CHECK(Contains(s.depots[0].text, "\"FileExclusion\" \"*.pdb\"") && Contains(s.depots[0].text, "\"FileExclusion\" \"*.log\""));
    CHECK(Contains(s.depots[1].text, "(Linux '64')"));
    CHECK(Contains(s.depots[1].text, "\"Recursive\" \"1\""));
    fs::path appFile;
    std::string err;
    CHECK(steam::WriteScripts(s, scriptDir, appFile, err));
    CHECK(Get(appFile) == s.app.text && fs::exists(scriptDir / "depot_build_1172562.vdf"));

    // Preview, upload only.
    o.preview = true;
    o.setLiveBranch.clear();
    CHECK(steam::MakeScripts(p, o, scriptDir, s, errors));
    CHECK(Contains(s.app.text, "\"Preview\" \"1\"") && Contains(s.app.text, "\"SetLive\" \"\""));
    // The default branch is refused, with the reason.
    o.setLiveBranch = "default";
    CHECK(!steam::MakeScripts(p, o, scriptDir, s, errors));
    CHECK(errors.size() == 1 && Contains(errors[0], "cannot be set live automatically"));
    CHECK(!steam::SetLiveRefusal("public").empty() && !steam::SetLiveRefusal("a b").empty() && steam::SetLiveRefusal("").empty());
    // Missing pieces.
    Product empty;
    o.setLiveBranch.clear();
    CHECK(!steam::MakeScripts(empty, o, scriptDir, s, errors) && errors.size() >= 2);

    // The command line: the password only in argv, masked in the log line.
    steam::LoginInfo login{"builder", "hunter2 pw", "QW3RT"};
    auto argv = steam::UploadArgv("/x/steamcmd", login, "/s/app_build_1.vdf");
    // The default: the password is not in the argument list (it goes to steamcmd's prompt).
    CHECK(argv.size() == 8 && argv[1] == "+set_steam_guard_code" && argv[3] == "+login" && argv[4] == "builder" && argv[5] == "+run_app_build");
    login.passwordInArguments = true;   // the fallback switch: Valve's documented form
    argv = steam::UploadArgv("/x/steamcmd", login, "/s/app_build_1.vdf");
    CHECK(argv.size() == 9 && argv[5] == "hunter2 pw" && argv[8] == "+quit");
    const std::string shown = steam::MaskedCommandLine(argv, {login.password});
    CHECK(!Contains(shown, "hunter2") && !Contains(shown, "QW3RT") && Contains(shown, "+login builder ********"));
    steam::LoginInfo cached{"builder", "", ""};
    CHECK(steam::UploadArgv("s", cached, "f").size() == 6);
    CHECK(steam::MaskSecrets("a hunter2 b hunter2", {"hunter2", ""}) == "a ******** b ********");
}

void TestReader() {
    TEST_STEP("steamcmd output reader");
    steam::OutputReader r({"pw123"});
    r.Feed("Logging in user 'b' to Steam Public...OK\nWaiting for user info...OK\n");
    CHECK(r.State().phase == steam::Phase::LoggingIn);
    r.Feed("Building depot 1172561...\nScanning content     12.5 MB (5");   // split mid-line
    CHECK(r.State().phase == steam::Phase::Building);
    r.Feed("0%)\rUploading content 25.0 MB at 1.5 MB/s (75.5%)\n");
    CHECK(r.State().phase == steam::Phase::Uploading);
    CHECK_NEAR(r.State().percent, 75.5, 1e-9);
    CHECK(r.State().bytesDone == (std::uint64_t)(25.0 * 1024 * 1024));
    CHECK_NEAR(r.State().bytesPerSecond, 1.5 * 1024 * 1024, 1);
    r.Feed("debug pw123\n");
    const auto lines = r.TakeLines();
    CHECK(lines.size() == 6 && lines[3] == "Scanning content     12.5 MB (50%)" && lines.back() == "debug ********");
    r.Feed("Successfully finished AppID 1172560 build (BuildID 9876543).\n");
    r.Finish(0, false);
    CHECK(r.State().phase == steam::Phase::Succeeded && r.State().buildId == 9876543);

    steam::OutputReader s6;
    s6.Feed("ERROR! Failed 'DepotBuild for scriptname.vdf' - status = 6.\n");
    s6.Finish(6, false);
    CHECK(s6.State().phase == steam::Phase::Failed && s6.State().errorId == "status6" && Contains(s6.State().fixText, "permission"));

    steam::OutputReader noapp;
    noapp.Feed("ERROR! Failed to get application info for app 1.\n");
    noapp.Finish(6, false);
    CHECK(noapp.State().errorId == "no_app_info");

    steam::OutputReader denied;
    denied.Feed("FAILED (Account Login Denied)\nFAILED something later\n");
    denied.Finish(5, false);
    CHECK(denied.State().errorId == "login_denied");   // a later generic line does not replace it

    steam::OutputReader guard;
    guard.Feed("Logging in user 'g' to Steam Public...\nSteam Guard code:");
    CHECK(guard.State().phase == steam::Phase::WaitingForGuardCode);
    guard.CodeSent();
    CHECK(guard.State().phase == steam::Phase::LoggingIn);

    steam::OutputReader rate;
    rate.Feed("FAILED (Rate Limit Exceeded)\n");
    rate.Finish(5, false);
    CHECK(rate.State().errorId == "rate_limit");
    steam::OutputReader bad;
    bad.Feed("FAILED (Invalid Password)\n");
    bad.Finish(5, false);
    CHECK(bad.State().errorId == "bad_password");

    steam::OutputReader silent;
    silent.Feed("Loading Steam API...OK\n");
    silent.Finish(0, false);
    CHECK(silent.State().phase == steam::Phase::Failed && silent.State().errorId == "no_success_line");
    steam::OutputReader crashed;
    crashed.Finish(3, false);
    CHECK(crashed.State().errorId == "exit_code");
    steam::OutputReader stopped;
    stopped.Finish(-1, true);
    CHECK(stopped.State().phase == steam::Phase::Cancelled);

    std::uint64_t b = 0;
    double sp = 0;
    CHECK(steam::ParseByteAmount("Uploading 3 KB", b) && b == 3072);
    CHECK(!steam::ParseByteAmount("speed 3 KB/s", b));
    CHECK(steam::ParseSpeed("x 2 MB/s", sp) && sp == 2.0 * 1024 * 1024);
    CHECK(!steam::ParseSpeed("2 MB", sp));
    for (const auto& e : steam::KnownErrors()) CHECK(e.message && *e.message && e.fix && *e.fix);
}

void RunToEnd(steam::Job& j, int maxMs = 20000) {
    for (int w = 0; j.Poll() && w < maxMs; w += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void TestSteamCmdRuns() {
    TEST_STEP("steamcmd runs (fake steamcmd)");
    const fs::path dir = TempDir("runs");
    const std::string fake = FAKE_STEAMCMD;
    const std::string password = "s3cret-Pa55";

    // Success, with a log, the password masked everywhere.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"leak", password, "", true}, (dir / "app_build_1172560.vdf").string());
        spec.secrets = {password};
        spec.logFile = dir / "logs" / "run1.log";
        std::string err;
        CHECK(j.Start(spec, err));
        RunToEnd(j);
        CHECK(!j.Running());
        CHECK(j.State().phase == steam::Phase::Succeeded);
        CHECK(j.State().buildId == 9876543);
        CHECK(j.ExitCode() == 0);
        const std::string log = Get(spec.logFile);
        CHECK(Contains(log, "+login leak ********"));
        CHECK(Contains(log, "debug: signed in with ********"));
        CHECK(!Contains(log, password));
        CHECK(!Contains(j.CommandLine(), password));
        bool any = false;
        for (const std::string& l : j.TakeLines()) { any = true; CHECK(!Contains(l, password)); }
        CHECK(any);
    }
    // The default: the password typed into steamcmd's prompt through standard input, never in the argument list.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"pw-leak", password, ""}, "x.vdf");
        spec.secrets = {password};
        spec.promptPassword = password;
        spec.logFile = dir / "logs" / "prompt.log";
        std::string err;
        CHECK(j.Start(spec, err));
        for (const std::string& a : spec.argv) CHECK(a != password);
        RunToEnd(j);
        CHECK(j.State().phase == steam::Phase::Succeeded);
        const std::string log = Get(spec.logFile);
        CHECK(Contains(log, "(password typed into steamcmd's prompt)") && Contains(log, "debug: signed in with ********") && !Contains(log, password));
    }
    // No password to give: steamcmd's prompt gets end of input when it ends, and the run fails in plain words.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"pw-ok", "", ""}, "x.vdf");
        std::string err;
        CHECK(j.Start(spec, err));
        for (int w = 0; j.Poll() && w < 3000; w += 10) {
            if (w == 500) j.Cancel();   // a real steamcmd would wait at its prompt: the admin cancels
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(!j.Running());
    }
    // status = 6.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"status6", "", ""}, "x.vdf");
        std::string err;
        CHECK(j.Start(spec, err));
        RunToEnd(j);
        CHECK(j.State().phase == steam::Phase::Failed && j.State().errorId == "status6" && j.ExitCode() == 6);
    }
    // Steam Guard through standard input.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"guard", password, "", true}, "x.vdf");
        spec.secrets = {password};
        spec.logFile = dir / "logs" / "guard.log";
        std::string err;
        CHECK(j.Start(spec, err));
        bool asked = false;
        for (int w = 0; j.Poll() && w < 20000; w += 10) {
            if (j.State().phase == steam::Phase::WaitingForGuardCode && !asked) { asked = true; CHECK(j.SupplyGuardCode("ABCDE")); }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(asked);
        CHECK(j.State().phase == steam::Phase::Succeeded);
        const std::string log = Get(spec.logFile);
        CHECK(Contains(log, "accepted code ********") && !Contains(log, "ABCDE") && !Contains(log, password));
    }
    // Steam Guard, wrong code.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"guard", "", ""}, "x.vdf");
        std::string err;
        CHECK(j.Start(spec, err));
        for (int w = 0; j.Poll() && w < 20000; w += 10) {
            if (j.State().phase == steam::Phase::WaitingForGuardCode) j.SupplyGuardCode("WRONG");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(j.State().phase == steam::Phase::Failed && j.State().errorId == "guard_mismatch");
    }
    // Steam Guard given up front (+set_steam_guard_code).
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"guard", "", "ZZZZZ"}, "x.vdf");
        spec.secrets = {"ZZZZZ"};
        std::string err;
        CHECK(j.Start(spec, err));
        RunToEnd(j);
        CHECK(j.State().phase == steam::Phase::Succeeded);
        CHECK(Contains(j.CommandLine(), "+set_steam_guard_code ********"));
    }
    // Cancel.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = steam::UploadArgv(fake, {"slow", "", ""}, "x.vdf");
        std::string err;
        CHECK(j.Start(spec, err));
        for (int w = 0; w < 5000 && j.State().phase != steam::Phase::Uploading; w += 10) {
            j.Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(j.State().phase == steam::Phase::Uploading);
        j.Cancel();
        RunToEnd(j, 5000);
        CHECK(!j.Running() && j.State().phase == steam::Phase::Cancelled);
    }
    // A program that does not exist.
    {
        steam::Job j;
        steam::RunSpec spec;
        spec.argv = {(dir / "no-steamcmd").string(), "+quit"};
        std::string err;
        CHECK(!j.Start(spec, err) && !err.empty());
    }
    // The check run.
    const steam::CheckResult cr = steam::RunCheck(fake, 10000);
    CHECK(cr.started && cr.finished && cr.exitCode == 0 && cr.updated && Contains(cr.version, "version 1700000000"));
    const steam::CheckResult missing = steam::RunCheck((dir / "none").string(), 1000);
    CHECK(!missing.started);
}

void TestToolAndDiagnostics() {
    TEST_STEP("steamcmd finding, install, diagnostics");
    const fs::path dir = TempDir("tool");
    const fs::path tools = ToolsDir(dir);
    // Finding: the configured path wins; then the launcher's tools folder.
    auto cands = steam::CandidateLocations("/opt/mine/steamcmd", tools);
    CHECK(cands.size() >= 3 && cands[0].path == "/opt/mine/steamcmd" && cands[0].source == "your setting");
    CHECK(cands[1].path == (tools / "steamcmd" / steam::SteamCmdFileName()).string());
    auto found = steam::FindSteamCmd("", tools, [&](const std::string& p) { return p == cands[1].path; });
    CHECK(found.path == cands[1].path && found.source == "downloaded by the launcher");
    found = steam::FindSteamCmd("", tools, [](const std::string&) { return false; });
    CHECK(found.path.empty());

    // Install with a fake fetch and unpack: the official URL, the archive removed, the program in place.
    std::string fetchedUrl;
    auto fetch = [&](const std::string& url, const fs::path& dest, const std::function<void(long long, long long)>& progress,
                     const std::function<bool()>&) {
        fetchedUrl = url;
        Put(dest, "archive");
        progress(7, 7);
        return 0;
    };
    auto extract = [](const std::string& archive, const std::string& d) {
        if (Get(archive) != "archive") return false;
        Put(fs::path(d) / steam::SteamCmdFileName(), "#!/bin/sh\n");
        return true;
    };
    const steam::InstallResult ir = steam::InstallSteamCmd(tools, fetch, extract);
    CHECK(ir.ok && fs::exists(ir.path));
    CHECK(fetchedUrl.rfind("https://steamcdn-a.akamaihd.net/client/installer/steamcmd", 0) == 0);
    CHECK(fs::directory_iterator(tools / "steamcmd") != fs::directory_iterator());
    CHECK(steam::FindSteamCmd("", tools).path == ir.path);
    // Failures.
    auto failFetch = [](const std::string&, const fs::path&, const std::function<void(long long, long long)>&, const std::function<bool()>&) { return 1; };
    auto stopFetch = [](const std::string&, const fs::path&, const std::function<void(long long, long long)>&, const std::function<bool()>&) { return 2; };
    CHECK(!steam::InstallSteamCmd(dir / "t2", failFetch, extract).ok);
    CHECK(Contains(steam::InstallSteamCmd(dir / "t3", stopFetch, extract).error, "stopped"));
    CHECK(!steam::InstallSteamCmd(dir / "t4", fetch, [](const std::string&, const std::string&) { return false; }).ok);

    // Wildcards and content size.
    const fs::path content = dir / "content";
    Put(content / "Game.exe", "12345");
    Put(content / "Game.pdb", "123");
    Put(content / "data" / "a.pak", "1234567890");
    const steam::FolderSize fsz = steam::MeasureContent(content.string(), DefaultExclusions());
    CHECK(fsz.exists && fsz.files == 2 && fsz.bytes == 15);

    // Diagnostics.
    Product p = SampleGame(content);
    p.steam.depots.resize(1);
    steam::CheckResult run;
    run.started = run.finished = true;
    run.exitCode = 0;
    steam::DiagnosticsInput in;
    in.product = &p;
    in.tool = {ir.path, "downloaded by the launcher"};
    in.run = &run;
    in.appReachableHttpStatus = 200;
    in.buildOutputDir = dir / "scripts" / "output";
    in.freeBytes = [](const fs::path&) { return (std::uint64_t)1 << 30; };
    auto diag = steam::RunDiagnostics(in);
    CHECK(diag.size() == 6);
    CHECK(diag[0].state == steam::CheckState::Pass && diag[1].state == steam::CheckState::Pass);
    CHECK(diag[2].state == steam::CheckState::Warn);   // no config.vdf yet
    CHECK(diag[3].state == steam::CheckState::Pass && diag[4].state == steam::CheckState::Pass && diag[5].state == steam::CheckState::Pass);
    Put(fs::path(ir.path).parent_path() / "config" / "config.vdf", "x");
    CHECK(steam::RunDiagnostics(in)[2].state == steam::CheckState::Pass);
    // Each failure with a fix.
    Product emptyContent = p;
    emptyContent.steam.depots[0].contentRoot = (dir / "nothing").string();
    in.product = &emptyContent;
    in.tool = {};
    in.appReachableHttpStatus = 403;
    in.appReachableError = "The key was refused.";
    in.freeBytes = [](const fs::path&) { return (std::uint64_t)0; };
    in.needFreeBytes = 100;
    diag = steam::RunDiagnostics(in);
    CHECK(diag[0].state == steam::CheckState::Fail && !diag[0].fix.empty());
    CHECK(diag[3].state == steam::CheckState::Fail && diag[3].result == "The key was refused.");
    CHECK(diag[4].state == steam::CheckState::Fail && !diag[4].fix.empty());
    CHECK(diag[5].state == steam::CheckState::Warn && !diag[5].fix.empty());
    steam::CheckResult badRun;
    badRun.started = true;
    badRun.finished = true;
    badRun.exitCode = 9;
    in.tool = {ir.path, "x"};
    in.run = &badRun;
    CHECK(steam::RunDiagnostics(in)[1].state == steam::CheckState::Fail);
}

}  // namespace

void TestPublishingPart2();   // test_publishing_web.cpp
void TestPublishingPart3();   // test_publishing_flow.cpp

int main() {
    RUN_SUITE("publishing");
    TestModel();
    TestStorefronts();
    TestScripts();
    TestReader();
    TestSteamCmdRuns();
    TestToolAndDiagnostics();
    TestPublishingPart2();
    TestPublishingPart3();
    TEST_MAIN_RESULT();
}
