// Second half of test_publishing (see test_publishing.cpp): the Steamworks Web API client against a recording transport
// (golden request text; the answers are hand-written in the shapes described in launcher/Publishing/SteamWebApi.cpp, which are
// unverified), go-live and rollback confirmations, and the parts added after it.
#include "test_framework.hpp"

#include "PublishingModel.hpp"
#include "SteamWebApi.hpp"

#include <string>

using namespace okaypub;
using namespace okaypub::steam;
using okay::backend::RecordingTransport;
using okay::backend::Request;
using okay::backend::Response;

namespace {

bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

Response Answer(long status, const std::string& body) {
    Response r;
    r.reached = true;
    r.status = status;
    r.ok = status >= 200 && status < 300;
    r.body = body;
    return r;
}

const char* kKey = "ABCDEF0123456789ABCDEF0123456789";

void TestWebApiRequests() {
    TEST_STEP("Web API: golden requests and answers");
    RecordingTransport t;
    WebApi api(t, kKey);

    // Apps.
    t.answer = [](const Request&) {
        return Answer(200, R"({"applist":{"apps":{"app":[{"appid":480,"app_type":"Game","app_name":"Spacewar"},{"appid":1172560,"app_type":"Application","app_name":"OkaySpace"}]}}})");
    };
    std::vector<AppEntry> apps;
    ApiResult r = api.ListApps(apps, "game,application");
    CHECK(r.ok && r.unverified && apps.size() == 2 && apps[1].appId == 1172560 && apps[1].name == "OkaySpace" && apps[0].type == "Game");
    CHECK(t.sent.back().method == "GET");
    CHECK(t.sent.back().url == std::string("https://partner.steam-api.com/ISteamApps/GetPartnerAppListForWebAPIKey/v2/?key=") + kKey +
                                   "&type_filter=game%2Capplication");
    CHECK(api.LastRequest() == "GET https://partner.steam-api.com/ISteamApps/GetPartnerAppListForWebAPIKey/v2/?key=********&type_filter=game%2Capplication");

    // Builds (an object keyed by build id, newest first after reading).
    t.answer = [](const Request&) {
        return Answer(200, R"({"response":{"success":1,"builds":{"100":{"BuildID":100,"Description":"old","CreationTime":1700000000,"AccountIDCreator":"5"},"200":{"BuildID":"200","Description":"new"}}}})");
    };
    std::vector<BuildInfo> builds;
    r = api.GetBuilds(1172560, 5, builds);
    CHECK(r.ok && builds.size() == 2 && builds[0].buildId == 200 && builds[1].description == "old" && builds[1].createdAt == 1700000000);
    CHECK(t.sent.back().url == std::string("https://partner.steam-api.com/ISteamApps/GetAppBuilds/v1/?key=") + kKey + "&appid=1172560&count=5");

    // Betas.
    t.answer = [](const Request&) {
        return Answer(200, R"({"response":{"result":1,"betas":{"public":{"BuildID":200,"Description":""},"beta":{"BuildID":150,"ReqPassword":true}}}})");
    };
    std::vector<BetaInfo> betas;
    r = api.GetBetas(1172560, betas);
    CHECK(r.ok && betas.size() == 2 && betas[0].name == "public" && betas[0].buildId == 200 && betas[1].passwordRequired);

    // Depot versions.
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"depots":{"1172561":{"ManifestID":"123456789012345678"}}}})"); };
    std::vector<DepotVersion> depots;
    r = api.GetDepotVersions(1172560, depots);
    CHECK(r.ok && depots.size() == 1 && depots[0].depotId == 1172561 && depots[0].manifestId == "123456789012345678");

    // Achievements and stats.
    t.answer = [](const Request&) {
        return Answer(200, R"({"game":{"gameName":"X","availableGameStats":{"achievements":[{"name":"ACH_WIN","displayName":"Winner","hidden":1,"icon":"a","icongray":"b"}],"stats":[{"name":"wins","defaultvalue":0,"displayName":"Wins"}]}}})");
    };
    std::vector<AchievementDef> ach;
    std::vector<StatDef> stats;
    r = api.GetSchema(1172560, ach, stats, "english");
    CHECK(r.ok && ach.size() == 1 && ach[0].apiName == "ACH_WIN" && ach[0].hidden && ach[0].iconGray == "b" && stats.size() == 1);
    CHECK(Contains(t.sent.back().url, "/ISteamUserStats/GetSchemaForGame/v2/?key=") && Contains(t.sent.back().url, "&appid=1172560&l=english"));
    t.answer = [](const Request&) { return Answer(200, R"({"game":{}})"); };
    r = api.GetSchema(1, ach, stats);
    CHECK(r.ok && ach.empty());

    // Workshop: input_json.
    t.answer = [](const Request&) {
        return Answer(200, R"({"response":{"total":1,"publishedfiledetails":[{"publishedfileid":"42","title":"Map","creator":"7","time_updated":5,"subscriptions":3}],"next_cursor":"AoJ"}})");
    };
    std::vector<WorkshopItem> items;
    std::string next;
    r = api.QueryWorkshop(1172560, "", 10, items, next);
    CHECK(r.ok && items.size() == 1 && items[0].id == 42 && items[0].subscriptions == 3 && next == "AoJ");
    CHECK(Contains(t.sent.back().url, "/IPublishedFileService/QueryFiles/v1/?key=") &&
          Contains(t.sent.back().url, "&input_json=%7B%22appid%22%3A1172560%2C%22cursor%22%3A%22%2A%22%2C%22numperpage%22%3A10%2C%22return_tags%22%3Atrue%7D"));

    // Sales.
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"dates":["2026/12/01","2026/12/02"],"result_highwatermark":"77"}})"); };
    std::vector<std::string> dates;
    std::string hw;
    r = api.GetChangedDates("", dates, hw);
    CHECK(r.ok && dates.size() == 2 && hw == "77" && Contains(t.sent.back().url, "&highwatermark=0"));
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"results":[{},{},{}],"max_id":"9"}})"); };
    std::size_t rows = 0;
    std::string maxId;
    r = api.GetDetailedSales("2026/12/01", "0", rows, maxId);
    CHECK(r.ok && rows == 3 && maxId == "9" && Contains(t.sent.back().url, "&date=2026%2F12%2F01&highwatermark_id=0"));

    // Beta go-live: POST, form body.
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"result":1}})"); };
    r = api.SetBuildLiveBeta(1172560, 200, "beta", "try this");
    CHECK(r.ok);
    CHECK(t.sent.back().method == "POST" && t.sent.back().url == "https://partner.steam-api.com/ISteamApps/SetAppBuildLive/v2/");
    CHECK(t.sent.back().body == std::string("key=") + kKey + "&appid=1172560&buildid=200&betakey=beta&description=try%20this");
    CHECK(Contains(api.LastRequest(), "key=********") && !Contains(api.LastRequest(), kKey));
    // Never the default branch here: nothing is sent.
    const std::size_t before = t.sent.size();
    r = api.SetBuildLiveBeta(1172560, 200, "default", "");
    CHECK(!r.ok && Contains(r.error, "confirmation") && t.sent.size() == before);
    CHECK(!api.SetBuildLiveBeta(1172560, 200, "public", "").ok && !api.SetBuildLiveBeta(1172560, 200, "bad name", "").ok && t.sent.size() == before);
    // Steam saying no inside a 200.
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"result":0,"message":"bad build"}})"); };
    r = api.SetBuildLiveBeta(1172560, 999, "beta", "");
    CHECK(!r.ok && Contains(r.error, "bad build"));
}

void TestWebApiErrors() {
    TEST_STEP("Web API: errors in plain words");
    RecordingTransport t;
    WebApi api(t, kKey);
    std::vector<BuildInfo> builds;
    struct Case { long status; const char* word; };
    for (const Case& c : {Case{403, "key"}, Case{401, "permission"}, Case{429, "Wait"}, Case{500, "servers"}, Case{503, "servers"},
                          Case{404, "update"}, Case{400, "missing"}}) {
        t.answer = [&](const Request&) { return Answer(c.status, "<html>nope</html>"); };
        const ApiResult r = api.GetBuilds(1, 0, builds);
        CHECK(!r.ok && r.status == c.status && Contains(r.error, c.word) && !Contains(r.error, kKey));
    }
    t.answer = nullptr;   // no answer: offline
    ApiResult r = api.GetBuilds(1, 0, builds);
    CHECK(!r.ok && !r.reached && Contains(r.error, "Could not reach Steam"));
    t.answer = [](const Request&) { return Answer(200, "not json"); };
    r = api.GetBuilds(1, 0, builds);
    CHECK(!r.ok && Contains(r.error, "could not be read"));
    CHECK(RedactKey(std::string("x?key=") + kKey, kKey) == "x?key=********");
    CHECK(UrlEncode("a b/&=") == "a%20b%2F%26%3D");
}

void TestConfirmations() {
    TEST_STEP("go-live and rollback confirmations");
    RecordingTransport t;
    WebApi api(t, kKey);
    t.answer = [](const Request&) { return Answer(201, ""); };

    GoLivePlan plan = PlanGoLive(1172560, "public", 200, 150);
    CHECK(plan.production && plan.branch == "default" && plan.phrase == "set build 200 live on default for app 1172560");
    CHECK(Contains(plan.summary, "Every player") && Contains(plan.summary, "replacing build 150"));
    Confirmation c{1172560, "default", 200, "Set build 200 live on default for app 1172560 "};
    std::string why;
    CHECK(ConfirmationMatches(plan, c, why));

    // Mismatches send nothing.
    const std::size_t before = t.sent.size();
    Confirmation wrongBuild = c;
    wrongBuild.buildId = 201;
    CHECK(!api.SetBuildLiveConfirmed(plan, wrongBuild, "76561197960287930", "").ok);
    Confirmation wrongPhrase = c;
    wrongPhrase.typedPhrase = "yes";
    ApiResult r = api.SetBuildLiveConfirmed(plan, wrongPhrase, "76561197960287930", "");
    CHECK(!r.ok && Contains(r.error, plan.phrase));
    CHECK(!api.SetBuildLiveConfirmed(plan, c, "", "").ok);          // production needs the SteamID
    CHECK(!api.SetBuildLiveConfirmed(GoLivePlan(), Confirmation(), "1", "").ok);
    CHECK(t.sent.size() == before);

    // Confirmed: sent with betakey public and the steamid; 201 means waiting for the phone.
    r = api.SetBuildLiveConfirmed(plan, c, "76561197960287930", "1.2.0");
    CHECK(r.ok && r.pendingMobileConfirmation);
    CHECK(t.sent.back().body == std::string("key=") + kKey + "&appid=1172560&buildid=200&betakey=public&description=1.2.0&steamid=76561197960287930");

    // Rollback.
    Product p;
    p.steam.appId = 1172560;
    BuildRecord old;
    old.appId = 1172560;
    old.buildId = 120;
    p.history.push_back(old);
    std::vector<BuildInfo> builds = {{200, "new", 0, ""}, {150, "mid", 0, ""}};
    std::vector<BetaInfo> betas = {{"public", 200, "", false}, {"beta", 150, "", false}};
    GoLivePlan rb;
    CHECK(!PlanRollback(p, builds, betas, "default", 999, rb, why) && Contains(why, "not in this app's build history"));
    CHECK(!PlanRollback(p, builds, betas, "default", 200, rb, why) && Contains(why, "already live"));
    CHECK(!PlanRollback(p, builds, betas, "bad name", 150, rb, why));
    CHECK(PlanRollback(p, builds, betas, "default", 120, rb, why));   // from the local history only
    CHECK(rb.rollback && rb.production && rb.replacesBuildId == 200 && rb.phrase == "roll back default to build 120 for app 1172560");
    CHECK(PlanRollback(p, builds, betas, "beta", 200, rb, why) && !rb.production && rb.replacesBuildId == 150);
    t.answer = [](const Request&) { return Answer(200, R"({"response":{"result":1}})"); };
    r = api.SetBuildLiveConfirmed(rb, {1172560, "beta", 200, "roll back beta to build 200 for app 1172560"}, "", "rollback");
    CHECK(r.ok && !r.pendingMobileConfirmation && Contains(t.sent.back().body, "&betakey=beta&description=rollback") &&
          !Contains(t.sent.back().body, "steamid"));
}

}  // namespace

void TestPublishingPart2() {
    TestWebApiRequests();
    TestWebApiErrors();
    TestConfirmations();
}
