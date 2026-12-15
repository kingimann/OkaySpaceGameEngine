/* OkayAntiCheat's C interface (okay/AntiCheat/okay_anticheat.h): compiled as C, linked against okay_anticheat_sdk only,
 * as a game server outside OkayEngine would. Checks the version, a settings error, the hot path (allowed, rate limited,
 * skipped step), the JSON contract (idempotent grant, balance, a too-small buffer) and decisions reaching the callback. */
#include "okay/AntiCheat/okay_anticheat.h"

#include <stdio.h>
#include <string.h>

static int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("  FAIL: %s (line %d)\n", #c, __LINE__); } } while (0)

static int decisions = 0, warnedOrMore = 0;
static void OnDecision(void* user, const char* subject, int level, double hours, const char* evidence) {
    (void)user; (void)subject; (void)hours;
    ++decisions;
    if (level >= 1) ++warnedOrMore;
    if (!evidence || evidence[0] != '{') ++failures;
}

int main(void) {
    char err[256] = {0}, buf[4096];
    size_t n = 0;
    okayac_bot* b = NULL;
    okayac_bot_config cfg;
    int i, ok = 0;
    CHECK(okayac_version() == ((OKAYAC_API_VERSION_MAJOR << 16) | OKAYAC_API_VERSION_MINOR));

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg;
    cfg.settings_text = "bot.enabled true\nbot.action gather rate=nope\n";
    CHECK(okayac_bot_create(&cfg, &b, err, sizeof err) == OKAYAC_E_CONFIG);
    CHECK(b == NULL && strlen(err) > 0);

    cfg.settings_text = "bot.enabled true\n"
                        "bot.action gather rate=2 burst=4\n"
                        "bot.action open_shop rate=1 burst=3\n"
                        "bot.action buy after=open_shop within=300\n"
                        "bot.asset gold value=1\n";
    cfg.on_decision = OnDecision;
    CHECK(okayac_bot_create(&cfg, &b, err, sizeof err) == OKAYAC_OK);
    CHECK(b != NULL);
    CHECK(okayac_bot_create(NULL, &b, err, sizeof err) == OKAYAC_E_ARGS);

    for (i = 0; i < 10; ++i) ok += okayac_bot_act(b, "p1", "gather", 1.0, 100.0 + i * 0.01, NULL, -1.0) == OKAYAC_ACT_OK;
    CHECK(ok == 4);
    CHECK(okayac_bot_act(b, "p1", "buy", 1.0, 101.0, NULL, -1.0) == OKAYAC_ACT_REFUSED);
    CHECK(okayac_bot_act(b, "p1", "open_shop", 1.0, 102.0, NULL, -1.0) == OKAYAC_ACT_OK);
    CHECK(okayac_bot_act(b, "p1", "buy", 1.0, 103.0, NULL, -1.0) == OKAYAC_ACT_OK);
    CHECK(okayac_bot_act(b, "bad name!", "buy", 1.0, 103.0, NULL, -1.0) == OKAYAC_E_ARGS);

    CHECK(okayac_bot_call(b, "{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":5,\"tx\":\"q1\"}", 104.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(strstr(buf, "\"ok\":true") != NULL);
    CHECK(okayac_bot_call(b, "{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":5,\"tx\":\"q1\"}", 105.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(strstr(buf, "\"duplicate\":true") != NULL);
    CHECK(okayac_bot_call(b, "{\"op\":\"balance\",\"who\":\"p1\",\"asset\":\"gold\"}", 106.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(strstr(buf, "\"balance\":5") != NULL);
    CHECK(okayac_bot_call(b, "{\"op\":\"balance\",\"who\":\"p1\",\"asset\":\"gold\"}", 106.0, buf, 4, &n) == OKAYAC_E_SPACE);
    CHECK(n > 4);

    /* Three strong kinds of evidence reported by the game: decisions reach the callback, with evidence. */
    for (i = 0; i < 20; ++i) {
        char req[256];
        const char* fam[3] = {"economy", "api", "reaction"};
        int k;
        for (k = 0; k < 3; ++k) {
            snprintf(req, sizeof req, "{\"op\":\"event\",\"subject\":\"p9\",\"family\":\"%s\",\"score\":1,\"strong\":true,\"detail\":\"test\"}", fam[k]);
            okayac_bot_call(b, req, 200.0 + i * 40.0, buf, sizeof buf, &n);
        }
    }
    CHECK(okayac_bot_tick(b, 2000.0) == OKAYAC_OK);
    CHECK(decisions > 0 && warnedOrMore > 0);
    CHECK(okayac_bot_risk(b, "p9") > 50.0);
    CHECK(okayac_bot_risk(b, "nobody") == 0.0);

    okayac_bot_destroy(b);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
