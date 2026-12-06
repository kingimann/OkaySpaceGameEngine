// Third part of test_publishing (see test_publishing.cpp): store page and artwork checks, the wizard, the Steam features
// helpers, credentials, the audit sinks and permission check, the export helper, and a whole upload whose log, saved products
// and audit entries must never hold the password or the key.
#include "test_framework.hpp"

#include "Publishing.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace okaypub;

namespace {

fs::path TempDir(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("okay_publishing_test_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}
std::string Get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A PNG with only its signature and IHDR chunk (CRC-32 from RFC 1952's description), enough for a header read.
std::uint32_t Crc32(const std::string& s) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : s) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}
void Be32(std::string& o, std::uint32_t v) { for (int i = 3; i >= 0; --i) o.push_back((char)((v >> (8 * i)) & 0xFF)); }
fs::path Png(const fs::path& dir, const std::string& name, int w, int h) {
    std::string body = "IHDR";
    Be32(body, (std::uint32_t)w);
    Be32(body, (std::uint32_t)h);
    body += std::string("\x08\x06\x00\x00\x00", 5);   // 8-bit RGBA
    std::string f = "\x89PNG\r\n\x1a\n";
    Be32(f, 13);
    f += body;
    Be32(f, Crc32(body));
    const fs::path p = dir / name;
    std::ofstream(p, std::ios::binary) << f;
    return p;
}
// A JPEG with SOI and a baseline SOF0 header (ITU T.81 B.2.2).
fs::path Jpg(const fs::path& dir, const std::string& name, int w, int h) {
    std::string f = "\xFF\xD8\xFF\xC0";
    f += std::string("\x00\x11\x08", 3);
    f.push_back((char)(h >> 8)); f.push_back((char)(h & 0xFF));
    f.push_back((char)(w >> 8)); f.push_back((char)(w & 0xFF));
    f += std::string("\x03\x01\x22\x00\x02\x11\x01\x03\x11\x01", 10);
    f += "\xFF\xD9";
    const fs::path p = dir / name;
    std::ofstream(p, std::ios::binary) << f;
    return p;
}

void TestStorePage() {
    TEST_STEP("store page and artwork checks");
    const fs::path dir = TempDir("art");
    const ArtSlot* header = FindArtSlot("header_capsule");
    CHECK(header && header->width == 920 && header->height == 430 && header->required);
    CHECK(CheckArtFile(*header, Png(dir, "h.png", 920, 430).string()).severity == Severity::Ok);
    FileCheck c = CheckArtFile(*header, Png(dir, "old.png", 460, 215).string());
    CHECK(c.severity == Severity::Error && Contains(c.message, "920 x 430") && c.width == 460);
    CHECK(CheckArtFile(*header, Jpg(dir, "h.jpg", 920, 430).string()).severity == Severity::Ok);
    CHECK(CheckArtFile(*header, (dir / "missing.png").string()).severity == Severity::Error);
    std::ofstream(dir / "junk.png") << "not a picture";
    CHECK(CheckArtFile(*header, (dir / "junk.png").string()).severity == Severity::Error);
    // Community icon: JPG only.
    const ArtSlot* icon = FindArtSlot("community_icon");
    CHECK(CheckArtFile(*icon, Jpg(dir, "i.jpg", 184, 184).string()).severity == Severity::Ok);
    c = CheckArtFile(*icon, Png(dir, "i.png", 184, 184).string());
    CHECK(c.severity == Severity::Error && Contains(c.message, "use jpg"));
    // Library logo: 1280 wide or 720 tall, PNG.
    const ArtSlot* logo = FindArtSlot("library_logo");
    CHECK(CheckArtFile(*logo, Png(dir, "l1.png", 1280, 400).string()).severity == Severity::Ok);
    CHECK(CheckArtFile(*logo, Png(dir, "l2.png", 600, 720).string()).severity == Severity::Ok);
    CHECK(CheckArtFile(*logo, Png(dir, "l3.png", 600, 400).string()).severity == Severity::Error);
    CHECK(CheckArtFile(*logo, Png(dir, "l4.png", 1300, 720).string()).severity == Severity::Error);
    // Screenshots: at least 1920 x 1080, 16:9.
    const ArtSlot* shot = FindArtSlot("screenshot");
    CHECK(CheckArtFile(*shot, Png(dir, "s1.png", 3840, 2160).string()).severity == Severity::Ok);
    CHECK(CheckArtFile(*shot, Png(dir, "s2.png", 1280, 720).string()).severity == Severity::Error);
    CHECK(CheckArtFile(*shot, Png(dir, "s3.png", 1920, 1200).string()).severity == Severity::Error);
    // Achievement icons: square 64..256 (bigger is advice).
    const ArtSlot* ach = FindArtSlot("achievement_icon");
    CHECK(CheckArtFile(*ach, Png(dir, "a1.png", 64, 64).string()).severity == Severity::Ok);
    CHECK(CheckArtFile(*ach, Png(dir, "a2.png", 32, 32).string()).severity == Severity::Error);
    CHECK(CheckArtFile(*ach, Png(dir, "a3.png", 512, 512).string()).severity == Severity::Guidance);
    // Shortcut icon: 512 x 512 also fine; an .ico is advice only.
    const ArtSlot* client = FindArtSlot("client_icon");
    CHECK(CheckArtFile(*client, Png(dir, "c.png", 512, 512).string()).severity == Severity::Ok);
    std::ofstream(dir / "c.ico") << "ico";
    CHECK(CheckArtFile(*client, (dir / "c.ico").string()).severity == Severity::Guidance);
    CHECK(CheckArtFile(*header, (dir / "c.ico").string()).severity == Severity::Error);

    // The whole page: required slots missing are listed.
    StorePageDraft page;
    page.artwork = {{"header_capsule", (dir / "h.png").string()}, {"bogus", "x"}};
    page.screenshots = {(dir / "s1.png").string()};
    const auto all = CheckArtwork(page);
    int missingRequired = 0, unknown = 0, fewShots = 0;
    for (const FileCheck& f : all) {
        if (f.path.empty() && f.severity == Severity::Error) ++missingRequired;
        if (f.slot == "bogus") ++unknown;
        if (f.slot == "screenshot" && f.severity == Severity::Guidance) ++fewShots;
    }
    CHECK(missingRequired == 4 && unknown == 1 && fewShots == 1);   // small, main, vertical capsules and the community icon

    // Text.
    Product p;
    p.name = "G";
    auto text = CheckText(p);
    int errors = 0;
    for (const TextCheck& t : text) if (t.severity == Severity::Error) ++errors;
    CHECK(errors == 3);   // short description, about, requirements
    p.page.shortDescription = std::string(400, 'x');
    p.page.about = "a";
    p.page.requirements = {{"windows", "", ""}};
    p.page.priceUsd = "abc";
    text = CheckText(p);
    bool longAdvice = false, reqErr = false, priceErr = false;
    for (const TextCheck& t : text) {
        if (t.field == "short_description" && t.severity == Severity::Guidance) longAdvice = true;
        if (t.field == "requirements" && t.severity == Severity::Error) reqErr = true;
        if (t.field == "price" && t.severity == Severity::Error) priceErr = true;
    }
    CHECK(longAdvice && reqErr && priceErr);

    // Preview.
    p.page.priceUsd = "0";
    p.page.artwork = {{"header_capsule", "h.png"}};
    const auto blocks = Preview(p);
    CHECK(blocks.front().kind == "title" && blocks.front().text == "G" && blocks[1].kind == "header_image" && blocks[1].items[0] == "h.png");
    bool free = false;
    for (const PreviewBlock& b : blocks) if (b.kind == "price" && b.text == "Free") free = true;
    CHECK(free);
}

void TestWizard() {
    TEST_STEP("wizard");
    const fs::path dir = TempDir("wizard");
    Catalog c;
    Product p;
    p.id = "g";
    p.name = "G";
    c.products.push_back(p);
    auto steps = SteamWizard(c, p);
    CHECK(steps.size() == 10 && steps[0].id == "register" && steps[9].id == "publication");
    CHECK(steps[0].state == StepState::Incomplete && Contains(steps[0].next, "USD 100") && Contains(steps[0].officialUrl, "appfee"));
    CHECK(steps[1].state == StepState::Blocked && steps[4].state == StepState::Blocked && steps[9].state == StepState::Blocked);
    for (const WizardStep& s : steps) CHECK(!s.title.empty() && !s.sources.empty());

    // Fill it in step by step.
    fs::create_directories(dir / "content");
    std::ofstream(dir / "content" / "Game.exe") << "MZ";
    p.steam.appId = 480;
    p.steam.buildAccount = "builder";
    p.steam.depots = {DefaultDepot(480, (dir / "content").string())};
    p.page.shortDescription = "s";
    p.page.about = "a";
    p.page.requirements = {{"windows", "Windows 10", ""}};
    p.page.priceUsd = "4.99";
    for (const char* slot : {"header_capsule", "small_capsule", "main_capsule", "vertical_capsule"}) {
        const ArtSlot* s = FindArtSlot(slot);
        p.page.artwork.push_back({slot, Png(dir, std::string(slot) + ".png", s->width, s->height).string()});
    }
    p.page.artwork.push_back({"community_icon", Jpg(dir, "icon.jpg", 184, 184).string()});
    steps = SteamWizard(c, p);
    CHECK(steps[0].state == StepState::Complete && steps[1].state == StepState::Complete);
    CHECK(steps[2].state == StepState::Incomplete && Contains(steps[2].next, "Steamworks site"));
    CHECK(steps[3].state == StepState::Incomplete && Contains(steps[3].next, "right sizes"));
    CHECK(steps[4].state == StepState::Incomplete);
    CHECK(steps[7].state == StepState::Blocked);
    CHECK(!SetManualStep(p, "made_up", true));
    for (const char* t : {"store_page_entered", "artwork_uploaded", "depots_published", "pricing_submitted", "store_review_submitted"})
        CHECK(SetManualStep(p, t, true));
    BuildRecord b;
    b.appId = 480;
    b.buildId = 77;
    b.result = "ok";
    p.history.push_back(b);
    steps = SteamWizard(c, p);
    CHECK(steps[2].state == StepState::Complete && steps[3].state == StepState::Complete && steps[4].state == StepState::Complete);
    CHECK(steps[5].state == StepState::Complete && steps[6].state == StepState::Complete);
    CHECK(steps[7].state == StepState::PendingReview && Contains(steps[7].reason, "store page"));
    CHECK(Contains(steps[7].next, "3 to 5 business days") && Contains(steps[7].next, "two weeks"));
    CHECK(steps[8].state == StepState::Blocked && Contains(steps[8].reason, "Valve's review"));
    for (const char* t : {"store_review_approved", "build_review_submitted", "build_review_approved"}) SetManualStep(p, t, true);
    steps = SteamWizard(c, p);
    CHECK(steps[7].state == StepState::Complete && steps[8].state == StepState::Incomplete && steps[9].state == StepState::Blocked);
    SetManualStep(p, "coming_soon_two_weeks", true);
    steps = SteamWizard(c, p);
    CHECK(steps[8].state == StepState::Complete && steps[9].state == StepState::Incomplete && Contains(steps[9].next, "Release App"));
    p.status = ReleaseStatus::Released;
    CHECK(SteamWizard(c, p)[9].state == StepState::Complete);
    // Untick.
    CHECK(SetManualStep(p, "artwork_uploaded", false) && !HasManualStep(p, "artwork_uploaded"));
    CHECK(SteamWizard(c, p)[3].state == StepState::Incomplete);
    // DLC without a base game.
    Product dlc;
    dlc.kind = ProductKind::Dlc;
    dlc.parentId = "none";
    CHECK(SteamWizard(c, dlc)[0].state == StepState::Blocked);
    dlc.parentId = "g";
    CHECK(Contains(SteamWizard(c, dlc)[0].officialUrl, "dlc"));
}

void TestFeatures() {
    TEST_STEP("Steam features helpers");
    const auto& f = steam::Features();
    CHECK(f.size() == 8);
    for (const auto& x : f) CHECK(!x.managedHere.empty() && !x.onWebsite.empty() && Contains(x.officialUrl, "partner.steamgames.com"));
    steam::AutoCloudRoot r{"WinAppDataRoaming", "MyGame/{64BitSteamID}", "*.sav", "Windows", true};
    CHECK(steam::CheckAutoCloudRoot(r).empty());
    steam::AutoCloudRoot bad{"Nowhere", "../x", "", "All OSes", false};
    CHECK(steam::CheckAutoCloudRoot(bad).size() == 3);
    const std::string cloud = steam::AutoCloudText({r, bad});
    CHECK(Contains(cloud, "Root: WinAppDataRoaming | Subdirectory: MyGame/{64BitSteamID} | Pattern: *.sav | OS: Windows | Recursive: yes"));
    CHECK(Contains(cloud, "Problem:") && Contains(cloud, "200 MiB"));
    CHECK(steam::InputActionsFileName(480) == "game_actions_480.vdf");
    const std::string vdf = steam::InputActionsVdf({{"InGameControls", "In-Game \"Controls\"",
                                                     {{"move", "Move", "joystick_move"}, {"jump", "Jump", "button"}, {"throttle", "Throttle", "analog_trigger"}}}});
    CHECK(Contains(vdf, "\"In Game Actions\"") && Contains(vdf, "\"jump\" \"#Action_jump\"") && Contains(vdf, "\"input_mode\" \"joystick_move\""));
    CHECK(Contains(vdf, "\"Set_InGameControls\" \"In-Game 'Controls'\"") && Contains(vdf, "\"AnalogTrigger\""));
    int open = 0, close = 0;
    for (char ch : vdf) { open += ch == '{'; close += ch == '}'; }
    CHECK(open == close);
    std::vector<steam::AchievementDef> schema = {{"ACH_WIN", "Win \"big\"", "d", "", "", true}};
    CHECK(steam::AchievementsCsv(schema) == "api_name,display_name,description,hidden\n\"ACH_WIN\",\"Win \"\"big\"\"\",\"d\",1\n");
    const auto missing = steam::MissingAchievements(schema, {"ACH_WIN", "ACH_WINS"});
    CHECK(missing.size() == 1 && Contains(missing[0], "ACH_WINS"));
    Product p;
    CHECK(steam::DeckChecklist().size() == 7 && steam::DeckTicked(p) == 0);
    CHECK(SetManualStep(p, steam::DeckTickId("display_text"), true) && steam::DeckTicked(p) == 1);
}

// Keyed transform so the test does not depend on the OS store (the real one is DPAPI or a 0600 file).
bool FakeProtect(const std::string& in, std::string& out) { out = "P:" + in; return true; }
bool FakeUnprotect(const std::string& in, std::string& out) { if (in.rfind("P:", 0) != 0) return false; out = in.substr(2); return true; }

void TestSecrets() {
    TEST_STEP("credentials");
    const fs::path dir = TempDir("secrets");
    CHECK(SecretFile(dir, SecretKind::SteamWebApiKey) == dir / "publishing" / "secrets" / "steam_publisher_key.secret");
    CHECK(!HasSecret(dir, SecretKind::SteamWebApiKey));
    CHECK(SaveSecret(dir, SecretKind::SteamWebApiKey, "KEY123", &FakeProtect));
    CHECK(HasSecret(dir, SecretKind::SteamWebApiKey));
    CHECK(LoadSecret(dir, SecretKind::SteamWebApiKey, &FakeUnprotect) == "KEY123");
    CHECK(LoadSecret(dir, SecretKind::SteamBuildPassword, &FakeUnprotect).empty());
    // The OS store itself (0600 file here).
    CHECK(SaveSecret(dir, SecretKind::SteamBuildPassword, "pw-os"));
    CHECK(LoadSecret(dir, SecretKind::SteamBuildPassword) == "pw-os");
    CHECK(ForgetSecret(dir, SecretKind::SteamBuildPassword) && !HasSecret(dir, SecretKind::SteamBuildPassword));
}

void TestAudit() {
    TEST_STEP("audit sinks and permission check");
    const fs::path dir = TempDir("audit");
    CHECK(PermissionForAction(kActUploadDone) == Permission::Upload && PermissionForAction(kActGoLiveRollback) == Permission::GoLive);
    CHECK(PermissionForAction(kActSecretsSave) == Permission::Secrets && PermissionForAction(kActConnect) == Permission::View);
    CHECK(PermissionForAction(kActConfigChange) == Permission::View);
    CHECK(CheckEvent({kActUploadDone, "steam:1", {{"branch", "beta"}, {"build", "1"}}, "ok", 0}).empty());
    CHECK(!CheckEvent({"Upload", "t", {}, "ok", 0}).empty());
    CHECK(!CheckEvent({"publishing_upload", "t", {}, "ok", 0}).empty());
    CHECK(!CheckEvent({std::string(49, 'a'), "t", {}, "ok", 0}).empty());
    CHECK(!CheckEvent({kActConnect, std::string(201, 't'), {}, "ok", 0}).empty());
    CHECK(!CheckEvent({kActConnect, "t", {}, "maybe", 0}).empty());
    CHECK(DetailKeyRefused("api_key") && DetailKeyRefused("Keywords") && DetailKeyRefused("PassWord") && !DetailKeyRefused("branch"));
    CHECK(ValueLooksSecret("Bearer abc") && ValueLooksSecret("eyJhbGciOi.eyJzdWIi.c2ln") && !ValueLooksSecret("beta"));
    CHECK(!CheckEvent({kActConnect, "t", {{"note", "Bearer x"}}, "ok", 0}).empty());
    CHECK(SteamTarget(480, 12) == "steam:480 build 12" && SteamTarget(480) == "steam:480");

    // The RPC body, with a long value cut to fit.
    const std::string body = RpcBody({kActGoLiveBeta, "steam:480 build 12", {{"branch", "beta"}, {"note", std::string(5000, 'n')}}, "ok", 0});
    CHECK(body.rfind("{\"p_action\":\"golive_beta\",\"p_target\":\"steam:480 build 12\",\"p_detail\":{\"branch\":\"beta\",\"note\":\"nnn", 0) == 0);
    CHECK(Contains(body, "...\"},\"p_outcome\":\"ok\"}") && body.size() < 4200);

    // File sink: append only, one JSON line each; a bad event is not written.
    FileAuditSink file(AuditLogFile(dir));
    CHECK(file.Record({kActConnect, "steam", {{"apps", "2"}}, "ok", 1700000000}));
    CHECK(file.Record({kActConfigChange, "product:g", {}, "ok", 1700000001}));
    CHECK(!file.Record({kActConnect, "t", {{"secret", "x"}}, "ok", 0}) && !file.LastError().empty());
    const std::string log = Get(AuditLogFile(dir));
    CHECK(log == "{\"at\":1700000000,\"action\":\"connect\",\"target\":\"steam\",\"detail\":{\"apps\":\"2\"},\"outcome\":\"ok\"}\n"
                 "{\"at\":1700000001,\"action\":\"config_change\",\"target\":\"product:g\",\"detail\":{},\"outcome\":\"ok\"}\n");

    // RPC sink: the path and body; refusals in plain words and kept locally.
    std::vector<std::pair<std::string, std::string>> sent;
    okay::backend::Response answer;
    answer.reached = answer.ok = true;
    answer.status = 204;
    RpcPoster post = [&](const std::string& path, const std::string& b) { sent.emplace_back(path, b); return answer; };
    FileAuditSink fallback(dir / "fallback.log");
    RpcAuditSink rpc(post, &fallback);
    CHECK(rpc.Record({kActUploadStart, "steam:480", {{"branch", ""}}, "ok", 0}));
    CHECK(sent.size() == 1 && sent[0].first == "/rest/v1/rpc/log_publishing_action" &&
          sent[0].second == "{\"p_action\":\"upload_start\",\"p_target\":\"steam:480\",\"p_detail\":{\"branch\":\"\"},\"p_outcome\":\"ok\"}");
    answer.ok = false;
    answer.status = 403;
    answer.body = R"({"code":"42501","details":null,"hint":null,"message":"permission denied"})";
    CHECK(!rpc.Record({kActGoLiveDefault, "steam:480", {}, "refused", 0}) && Contains(rpc.LastError(), "role does not allow"));
    CHECK(Contains(Get(dir / "fallback.log"), "golive_default"));
    answer.status = 400;
    answer.body = R"({"code":"22023","message":"detail too large"})";
    CHECK(!rpc.Record({kActConnect, "t", {}, "ok", 0}) && Contains(rpc.LastError(), "detail too large"));
    answer.reached = false;
    CHECK(!rpc.Record({kActConnect, "t", {}, "ok", 0}) && Contains(rpc.LastError(), "local audit log"));
    const std::size_t n = sent.size();
    CHECK(!rpc.Record({kActConnect, "t", {{"token", "x"}}, "ok", 0}) && sent.size() == n);   // never sent

    // publishing_can.
    answer.reached = answer.ok = true;
    answer.status = 200;
    answer.body = "true";
    std::string why;
    CHECK(CanDo(post, Permission::Upload, &why) && sent.back().second == "{\"p_permission\":\"upload\"}" &&
          sent.back().first == "/rest/v1/rpc/publishing_can");
    answer.body = "false";
    CHECK(!CanDo(post, Permission::GoLive, &why) && Contains(why, "golive"));
    answer.body = "{}";
    CHECK(!CanDo(post, Permission::View, &why));
    CHECK(!CanDo(nullptr, Permission::View, &why));

    // AccountPoster works with anything that has Api(path, method, body).
    struct FakeAccount {
        mutable std::string seen;
        okay::backend::Response Api(const std::string& path, const std::string& method, const std::string& b) const {
            seen = method + " " + path + " " + b;
            okay::backend::Response r;
            r.reached = r.ok = true;
            r.status = 200;
            r.body = "true";
            return r;
        }
    } acct;
    CHECK(CanDo(AccountPoster(acct), Permission::Secrets) && acct.seen == "POST /rest/v1/rpc/publishing_can {\"p_permission\":\"secrets\"}");
}

void TestExport() {
    TEST_STEP("export helper");
    const fs::path dir = TempDir("export");
    ExportSpec s;
    CHECK(ExportArgv(s).empty());
    s.editor = FAKE_STEAMCMD;
    s.scene = "game.okayscene";
    s.outDir = (dir / "out").string();
    s.version = "1.2.0";
    s.buildNumber = 7;
    s.reportFile = (dir / "report.txt").string();
    const auto argv = ExportArgv(s);
    CHECK(argv.size() == 12 && argv[1] == "--build-game" && argv[4] == "--layout" && argv[5] == "folder" && argv[9] == "7" && argv[10] == "--report");
    ExportJob j;
    std::string err;
    CHECK(j.Start(s, err));
    for (int w = 0; j.Poll() && w < 10000; w += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(j.Succeeded() && j.OutputFolder() == s.outDir && fs::exists(dir / "out" / "Game.exe"));
    bool sawDone = false;
    for (const std::string& l : j.TakeLines()) if (l == "build-game: done") sawDone = true;
    CHECK(sawDone);
    ExportSpec broken = s;
    broken.scene = "broken.okayscene";
    broken.outDir = (dir / "out2").string();
    ExportJob j2;
    CHECK(j2.Start(broken, err));
    for (int w = 0; j2.Poll() && w < 10000; w += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(j2.Done() && !j2.Succeeded() && Contains(j2.Error(), "exit code 1"));
    std::string why, warn;
    CHECK(CheckContentFolder((dir / "out").string(), {}, why, &warn) && warn.empty());
    CHECK(!CheckContentFolder((dir / "nope").string(), {}, why) && Contains(why, "does not exist"));
    fs::create_directories(dir / "empty");
    CHECK(!CheckContentFolder((dir / "empty").string(), {}, why) && Contains(why, "no files"));
    fs::create_directories(dir / "linux2");
    std::ofstream(dir / "linux2" / "game") << "x";
    CHECK(CheckContentFolder((dir / "linux2").string(), {}, why, &warn) && Contains(warn, ".exe"));
}

void TestWholeUpload() {
    TEST_STEP("a whole upload: history, audit, no secret anywhere");
    const fs::path config = TempDir("whole");
    const std::string password = "Pw-very-secret-77";
    const std::string key = "KEYKEYKEY0123456789";
    CHECK(SaveSecret(config, SecretKind::SteamWebApiKey, key, &FakeProtect));
    fs::create_directories(config / "content");
    std::ofstream(config / "content" / "Game.exe") << "MZ";
    Catalog c;
    Product p;
    p.id = "g";
    p.name = "G";
    p.version = "1.0";
    p.steam.appId = 1172560;
    p.steam.buildAccount = "leak";   // the fake echoes the password back
    p.steam.depots = {DefaultDepot(1172560, (config / "content").string())};
    c.products.push_back(p);

    FileAuditSink audit(AuditLogFile(config));
    SteamUpload up;
    UploadRequest req;
    req.options.setLiveBranch = "beta";
    req.login.password = password;
    req.by = "admin";
    std::string err;
    // Refusals first.
    CHECK(!up.Start(config, p, req, {}, &audit, err) && Contains(err, "SteamCMD"));
    UploadRequest toDefault = req;
    toDefault.options.setLiveBranch = "default";
    CHECK(!up.Start(config, p, toDefault, {FAKE_STEAMCMD, "test"}, &audit, err) && Contains(err, "default branch"));
    CHECK(up.Start(config, p, req, {FAKE_STEAMCMD, "test"}, &audit, err));
    BuildRecord rec;
    CHECK(!up.Finished(rec));
    for (int w = 0; up.Poll() && w < 20000; w += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(up.Finished(rec));
    CHECK(rec.result == "ok" && rec.buildId == 9876543 && rec.branchSetLive == "beta" && rec.by == "admin" && rec.appId == 1172560);
    CHECK(fs::exists(up.LogFile()) && up.LogFile().parent_path() == ProductLogDir(config, "g"));
    FindProduct(c, "g")->history.push_back(rec);
    CHECK(SaveCatalog(CatalogFile(config), c, &err));
    CHECK(fs::exists(ProductScriptDir(config, "g") / "app_build_1172560.vdf"));

    // No secret in any file the Publishing Manager wrote, apart from the protected secret file itself.
    int files = 0;
    for (const auto& e : fs::recursive_directory_iterator(config)) {
        if (!e.is_regular_file() || e.path().parent_path().filename() == "secrets") continue;
        ++files;
        const std::string text = Get(e.path());
        CHECK(!Contains(text, password));
        CHECK(!Contains(text, key));
    }
    CHECK(files >= 5);   // products.json, audit.log, the log, two scripts, Game.exe
    const std::string auditLog = Get(AuditLogFile(config));
    CHECK(Contains(auditLog, "\"action\":\"upload_start\"") && Contains(auditLog, "\"action\":\"upload_done\"") &&
          Contains(auditLog, "steam:1172560 build 9876543"));
    CHECK(Contains(Get(up.LogFile()), "debug: signed in with ********"));

    // A failed upload is recorded as such, without a branch set live.
    p.steam.buildAccount = "status6";
    SteamUpload bad;
    CHECK(bad.Start(config, p, req, {FAKE_STEAMCMD, "test"}, &audit, err));
    for (int w = 0; bad.Poll() && w < 20000; w += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(bad.Finished(rec) && rec.result == "failed" && rec.branchSetLive.empty());
    CHECK(Contains(Get(AuditLogFile(config)), "\"action\":\"upload_failed\""));
}

}  // namespace

void TestPublishingPart3() {
    TestStorePage();
    TestWizard();
    TestFeatures();
    TestSecrets();
    TestAudit();
    TestExport();
    TestWholeUpload();
}
