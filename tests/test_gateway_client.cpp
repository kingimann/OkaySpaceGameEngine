// OkayGateway on the client (docs/online/okay_gateway.md): the launcher's admin writes (okay::Admin, and Forums' verify and
// badge buttons) go to the gateway's admin routes with the signed-in session, fall back to the old direct table write ONLY
// when Supabase says the gateway is not deployed, and never fall back after the gateway refused. The requests carry the
// player's own token and the publishable key, nothing else. A fake server (tests/okay_backend_golden.hpp) answers; no
// request leaves the process. The address, key, names and tokens are made up.
#include "test_framework.hpp"
#include "okay_backend_golden.hpp"
#include "okay/Backend/SupabaseRoutes.hpp"
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Admin.hpp"
#include "okay/Platform/Forums.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
namespace acc = okay::account;
namespace routes = okay::backend::supabase::routes;

static const std::string kUid = "00000000-0000-4000-8000-0000000000b2";
static const std::string kGw = "https://backend.example.test/functions/v1/okay-gateway/v1/";
static const std::string kNotDeployed = "{\"code\":\"NOT_FOUND\",\"message\":\"Requested function was not found\"}";

static int Count(const std::string& log, const std::string& what) {
    int n = 0;
    for (std::size_t p = log.find(what); p != std::string::npos; p = log.find(what, p + 1)) ++n;
    return n;
}

int main() {
    RUN_SUITE("gateway_client");
#if defined(_WIN32)
    _putenv_s("OKAY_BACKEND", "");
#else
    unsetenv("OKAY_BACKEND");
#endif
    const fs::path root = fs::temp_directory_path() / "okay_test_gateway_client";
    fs::remove_all(root);

    // ---- the route texts ------------------------------------------------------------------------------------------
    CHECK(routes::Gateway("admin/users/ban") == "/functions/v1/okay-gateway/v1/admin/users/ban");
    CHECK(routes::GatewayMissing(404, kNotDeployed));
    CHECK(!routes::GatewayMissing(404, "{\"error\":\"not_found\",\"api\":\"okay-gateway\"}"));   // the gateway's own 404
    CHECK(!routes::GatewayMissing(403, "{}"));

    // ---- a ban through the gateway: one request, the session's token, the body the gateway's schema takes -------------
    {
        golden::Fake f;
        auto a = golden::SignedInAccount<acc::AccountService>(root / "ban", f, "alice");
        f.queue = {golden::Http(200, "{\"ok\":true}")};
        okay::Admin ad(*a);
        CHECK(ad.Ban(kUid, "spam\nand more", 24));
        CHECK(Count(f.log, "POST ") == 1);
        CHECK(f.log.find("POST " + kGw + "admin/users/ban\n") == 0);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"reason\":\"spam and more\",\"hours\":24}") != std::string::npos);   // one line
        CHECK(f.log.find("Authorization: Bearer " + golden::Tok(1)) != std::string::npos);
        CHECK(f.log.find(std::string("apikey: ") + golden::kKey) != std::string::npos);
        CHECK(f.log.find("site_bans") == std::string::npos);
        CHECK(f.log.find("service") == std::string::npos);
        CHECK(ad.LastGatewayError().empty());
    }
    // ---- no gateway on this server yet: the old direct write, checked by row-level security --------------------------------
    {
        golden::Fake f;
        auto a = golden::SignedInAccount<acc::AccountService>(root / "fallback", f, "alice");
        f.queue = {golden::Http(404, kNotDeployed), golden::Http(201, "")};
        okay::Admin ad(*a);
        CHECK(ad.Ban(kUid, "spam", 0));
        CHECK(Count(f.log, "POST ") == 2);
        CHECK(f.log.find("POST https://backend.example.test/rest/v1/site_bans?on_conflict=user_id") != std::string::npos);
        CHECK(f.log.find("\"until\":null") != std::string::npos);
    }
    // ---- the gateway refused: final, no second try around it --------------------------------------------------------------
    {
        golden::Fake f;
        auto a = golden::SignedInAccount<acc::AccountService>(root / "refused", f, "alice");
        f.queue = {golden::Http(403, "{\"error\":\"forbidden\",\"message\":\"Your role cannot do this.\",\"api\":\"okay-gateway\"}"),
                   golden::Http(404, "{\"error\":\"not_found\",\"message\":\"Not found.\",\"api\":\"okay-gateway\"}"),
                   golden::NoAnswer("timed out")};
        okay::Admin ad(*a);
        CHECK(!ad.Ban(kUid, "x", 1));
        CHECK(ad.LastGatewayError() == "Your role cannot do this.");
        CHECK(!ad.Unban(kUid));   // the gateway's own 404 (no such ban) is not "no gateway"
        CHECK(!ad.SetVerified(kUid, true));   // not reached: no fallback either
        CHECK(Count(f.log, "POST ") + Count(f.log, "DELETE ") + Count(f.log, "PATCH ") == 3);
        CHECK(f.log.find("/rest/v1/") == std::string::npos);
    }
    // ---- every admin write, and Forums' verify and badge buttons, use the gateway's routes ----------------------------------
    {
        golden::Fake f;
        auto a = golden::SignedInAccount<acc::AccountService>(root / "all", f, "alice");
        for (int i = 0; i < 8; ++i) f.queue.push_back(golden::Http(200, "{\"ok\":true}"));
        okay::Admin ad(*a);
        CHECK(ad.Unban(kUid));
        CHECK(ad.SetBadge(kUid, "beta", true));
        CHECK(ad.SetBadge(kUid, "beta", false));
        CHECK(ad.SetVerified(kUid, false));
        CHECK(ad.SetConfig("voice_relay", "relay.example.test:7000"));
        CHECK(ad.Ban(kUid, std::string(400, 'r'), 999999));   // cut to the gateway's limits
        okay::Forums fo(*a);
        CHECK(fo.SetVerified(kUid, true));
        CHECK(fo.AwardBadge(kUid, "partner", true));
        CHECK(f.log.find("POST " + kGw + "admin/users/unban\n") != std::string::npos);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"badge\":\"beta\",\"on\":true}") != std::string::npos);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"badge\":\"beta\",\"on\":false}") != std::string::npos);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"on\":false}") != std::string::npos);
        CHECK(f.log.find("POST " + kGw + "admin/config\n") != std::string::npos);
        CHECK(f.log.find("{\"key\":\"voice_relay\",\"value\":\"relay.example.test:7000\"}") != std::string::npos);
        CHECK(f.log.find("\"reason\":\"" + std::string(300, 'r') + "\",\"hours\":87600}") != std::string::npos);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"on\":true}") != std::string::npos);
        CHECK(f.log.find("{\"user_id\":\"" + kUid + "\",\"badge\":\"partner\",\"on\":true}") != std::string::npos);
        CHECK(Count(f.log, "POST " + kGw) == 8);
        CHECK(f.log.find("/rest/v1/") == std::string::npos);
    }
    // ---- signed out: nothing is sent ------------------------------------------------------------------------------------------
    {
        golden::Fake f;
        auto a = golden::MakeAccount<acc::AccountService>(root / "out", f);
        okay::Admin ad(*a);
        CHECK(!ad.Ban(kUid, "x", 1));
        CHECK(f.log.empty());
    }
    fs::remove_all(root);
    TEST_MAIN_RESULT();
}
