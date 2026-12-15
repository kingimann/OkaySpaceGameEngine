#include "test_framework.hpp"
#include "okay/AntiCheat/AntiBot.hpp"
#include "okay/AntiCheat/AntiCheatAdminTools.hpp"
#include "okay/AntiCheat/CheatSim.hpp"
#include "okay/Core/Random.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

// OkayAntiCheat's anti-bot protection (docs/status/anti_bot.md): the server-side core (action rules, cooldowns, adaptive
// rate limits, signed requests with replay prevention, idempotent transactions, ledgers with conservation, impossible
// progression), the behavioural signals and the risk score, the enforcement ladder and its protections, the review queue
// and appeals, the JSON contract, and the bot simulator's confusion table (no legitimate account warned).
// Engine-independent: links only okay::crypto.
namespace {
using namespace okayac;

void Setup(AntiBot& ab, const std::string& extra = std::string()) {
    AntiBotConfig c;
    std::string err;
    const bool ok = c.ParseText("bot.enabled true\n"
                                "bot.action gather rate=2 burst=4\n"
                                "bot.action fight stimulus=true rate=4 burst=6\n"
                                "bot.action open_shop rate=1 burst=3 restrict=false challenge=false\n"
                                "bot.action buy after=open_shop within=300 market=true rate=2 burst=3\n"
                                "bot.action dig cooldown=5\n"
                                "bot.asset gold value=1\n"
                                "bot.asset sword unique=true value=50\n"
                                "bot.progress xp rate=3 step=60 passive=0.5 offlineCap=43200\n" + extra, &err);
    if (!ok) std::fprintf(stderr, "config: %s\n", err.c_str());
    CHECK(ok);
    ab.Configure(c);
    ab.Policy().config.enabled = true;
}

void TestConfigParse() {
    AntiBotConfig c;
    std::string err;
    CHECK(c.ParseText("bot.enabled true\nbot.action gather cooldown=1 rate=2 burst=3\nbot.weight.timing 0.4\nbot.banAt 95\n", &err));
    CHECK(c.enabled);
    CHECK(c.actions.size() == 1 && c.actions[0].cooldown == 1.0 && c.actions[0].burst == 3.0);
    CHECK_NEAR(c.weights.w[(int)Family::Timing], 0.4, 1e-9);
    // Refused lines say why, and nothing is half applied.
    AntiBotConfig d;
    CHECK(!d.ParseText("bot.action gather rate=-1\n", &err));
    CHECK(!err.empty());
    CHECK(!d.ParseText("bot.nonsense 1\n", &err));
    CHECK(!d.ParseText("bot.action bad id! rate=1\n", &err));
    CHECK(!d.ParseText("bot.weight.timing 7\n", &err));
    // The lines round-trip.
    AntiBotConfig e;
    std::string text;
    for (const std::string& l : c.Lines()) text += "bot." + l + "\n";
    CHECK(e.ParseText(text, &err));
    CHECK(e.Lines() == c.Lines());
}

void TestGate() {
    AntiBot ab; Setup(ab);
    const double t = 1000.0;
    // Unknown actions are refused when the game registered its actions.
    CHECK(ab.Act("p1", "teleport", 1.0, t).refusal == Refusal::UnknownAction);
    // Cooldown.
    CHECK(ab.Act("p1", "dig", 1.0, t).Allowed());
    CHECK(ab.Act("p1", "dig", 1.0, t + 1.0).refusal == Refusal::Cooldown);
    CHECK(ab.Act("p1", "dig", 1.0, t + 5.5).Allowed());
    // Burst then rate limit.
    int ok = 0;
    for (int i = 0; i < 10; ++i) ok += ab.Act("p2", "gather", 1.0, t + i * 0.01).Allowed();
    CHECK(ok == 4);
    // Flow: buying without opening the shop.
    CHECK(ab.Act("p3", "buy", 1.0, t).refusal == Refusal::FlowSkipped);
    CHECK(ab.Act("p3", "open_shop", 1.0, t + 1.0).Allowed());
    CHECK(ab.Act("p3", "buy", 1.0, t + 2.0).Allowed());
    CHECK(ab.Act("p3", "buy", 1.0, t + 400.0).refusal == Refusal::FlowSkipped);
    // Adaptive: a subject that keeps hammering the limit gets a smaller bucket (refills slower).
    ActionGate g;
    ActionRule r;
    std::string err;
    CHECK(ActionRule::Parse("tap rate=10 burst=10", r, &err));
    g.SetRule(r);
    int calm = 0, flood = 0;
    for (int i = 0; i < 100; ++i) calm += g.Check("calm", "tap", 1.0, 2000.0 + i * 0.1) == Refusal::Ok;
    for (int i = 0; i < 2000; ++i) g.Check("flood", "tap", 1.0, 2000.0 + i * 0.001);   // 1000 a second for 2 s
    for (int i = 0; i < 100; ++i) flood += g.Check("flood", "tap", 1.0, 2002.0 + i * 0.1) == Refusal::Ok;
    CHECK(calm == 100);
    CHECK(flood < 60);
    CHECK(g.RecentRefusals("flood", 2002.0) > 100);
}

void TestSignedRequests() {
    RequestGuard g;
    const std::string key = g.OpenSession("p1", "s1", 100.0);
    CHECK(key.size() == 64);
    SignedRequest r;
    r.subject = "p1"; r.session = "s1"; r.seq = 1; r.ts = "100.5"; r.op = "act"; r.body = "{\"op\":\"act\",\"action\":\"gather\"}";
    r.mac = SignRequest(r, key);
    CHECK(g.Check(r, 101.0) == Refusal::Ok);
    CHECK(g.Check(r, 101.0) == Refusal::Replay);                  // the same request again
    SignedRequest b = r; b.seq = 2; b.body = "{\"op\":\"act\",\"action\":\"buy\"}";   // changed body, old MAC
    CHECK(g.Check(b, 101.0) == Refusal::BadMac);
    b.mac = SignRequest(b, key);
    CHECK(g.Check(b, 101.0) == Refusal::Ok);
    SignedRequest old = r; old.seq = 3; old.ts = "10"; old.mac = SignRequest(old, key);
    CHECK(g.Check(old, 101.0) == Refusal::Stale);
    // A refused request does not use up its sequence number.
    SignedRequest late = r; late.seq = 3; late.mac = SignRequest(late, key);
    CHECK(g.Check(late, 101.0) == Refusal::Ok);
    // Out-of-order inside the window is fine once; far behind is a replay.
    SignedRequest a5 = r; a5.seq = 5; a5.mac = SignRequest(a5, key);
    SignedRequest a4 = r; a4.seq = 4; a4.mac = SignRequest(a4, key);
    CHECK(g.Check(a5, 101.0) == Refusal::Ok);
    CHECK(g.Check(a4, 101.0) == Refusal::Ok);
    CHECK(g.Check(a4, 101.0) == Refusal::Replay);
    SignedRequest far = r; far.seq = 500; far.mac = SignRequest(far, key);
    CHECK(g.Check(far, 101.0) == Refusal::Ok);
    SignedRequest behind = r; behind.seq = 6; behind.mac = SignRequest(behind, key);
    CHECK(g.Check(behind, 101.0) == Refusal::Replay);
    // Another subject's key does not sign for p1; no session = refused.
    const std::string key2 = g.OpenSession("p2", "s1", 100.0);
    SignedRequest x = r; x.seq = 600; x.mac = SignRequest(x, key2);
    CHECK(g.Check(x, 101.0) == Refusal::BadMac);
    SignedRequest y = r; y.session = "nope"; y.seq = 601; y.mac = SignRequest(y, key);
    CHECK(g.Check(y, 101.0) == Refusal::NoSession);
    // Two guards with the same server secret give the same session keys (several server processes).
    RequestGuard g1, g2;
    const std::string secret(64, 'b');
    CHECK(g1.SetSecretHex(secret) && g2.SetSecretHex(secret));
    CHECK(g1.OpenSession("p1", "s9", 1.0) == g2.OpenSession("p1", "s9", 1.0));
    CHECK(!g1.SetSecretHex("abcd"));   // too short
}

void TestTransactionsAndLedger() {
    AntiBot ab; Setup(ab);
    TxLedger::Begin b = ab.StartTx("tx1", "p1", "buy\nsword\n50", 10.0);
    CHECK(b.refusal == Refusal::Ok);
    ab.FinishTx("tx1", "{\"ok\":true,\"n\":1}");
    b = ab.StartTx("tx1", "p1", "buy\nsword\n50", 11.0);
    CHECK(b.refusal == Refusal::DuplicateTx && b.answer == "{\"ok\":true,\"n\":1}");
    b = ab.StartTx("tx1", "p1", "buy\nsword\n5000", 12.0);
    CHECK(b.refusal == Refusal::TxConflict);

    AssetLedger& L = ab.Ledger();
    CHECK(ab.Grant("p1", "gold", 100.0, "quest", 1.0) == Refusal::Ok);
    CHECK(ab.Spend("p1", "gold", 150.0, 2.0) == Refusal::Overdraw);
    CHECK(L.Balance("p1", "gold") == 100.0);
    CHECK(ab.Transfer("p1", "p2", "gold", 40.0, 0.0, "t1", 3.0) == Refusal::Ok);
    CHECK(L.Balance("p1", "gold") == 60.0 && L.Balance("p2", "gold") == 40.0);
    CHECK(ab.Transfer("p2", "p1", "gold", 41.0, 0.0, "t2", 3.0) == Refusal::Overdraw);
    CHECK(ab.Grant("p1", "diamonds", 1.0, "x", 1.0) == Refusal::UnknownAsset);
    CHECK(ab.Grant("p1", "gold", -5.0, "x", 1.0) == Refusal::BadAmount);
    // Unique items: one holder; a duplicate id is refused; moving an item one does not hold is refused.
    CHECK(ab.CreateItem("p1", "sword", "sw-1", 4.0) == Refusal::Ok);
    CHECK(ab.CreateItem("p2", "sword", "sw-1", 4.0) == Refusal::ItemHeld);
    CHECK(ab.MoveItem("p2", "p3", "sword", "sw-1", 0.0, "m1", 5.0) == Refusal::ItemMissing);
    CHECK(ab.MoveItem("p1", "p2", "sword", "sw-1", 50.0, "m2", 5.0) == Refusal::Ok);
    CHECK(L.HolderOf("sword", "sw-1") == "p2");
    // A game server that says the player holds more than the ledger is a mismatch, counted.
    CHECK(ab.Reconcile("p2", "gold", 40.0, 6.0));
    CHECK(!ab.Reconcile("p2", "gold", 4000.0, 6.0));
    CHECK(L.Mismatches("p2") == 1);
    CHECK(L.Audit().empty());   // value is conserved
}

void TestProgression() {
    AntiBot ab; Setup(ab);
    ab.SessionStart("p1", 0.0);
    // 3 xp a second online (plus a few seconds' worth to start), at most 60 in one gain.
    CHECK(ab.Progress("p1", "xp", 50.0, 20.0).refusal == Refusal::Ok);                    // 15 + 20 s x 3
    CHECK(ab.Progress("p1", "xp", 70.0, 200.0).refusal == Refusal::ImpossibleProgress);   // more than one step (60 + 10%)
    // 60 xp every second is 20 times the rule: refused within seconds (the unused minute carries over, no more).
    int refused = 0;
    for (int i = 0; i < 30; ++i) refused += ab.Progress("p1", "xp", 60.0, 201.0 + i).refusal == Refusal::ImpossibleProgress;
    CHECK(refused >= 20);
    const std::uint64_t imp = ab.Progression().Impossible("p1");
    CHECK(imp == (std::uint64_t)refused + 1);
    ab.SessionEnd("p1", 300.0);
    // Offline income: 0.5 xp a second while away (capped at 12 h) is claimable at once when the player comes back:
    // 8 h away = 14400 xp. Intended offline progress is never refused or counted.
    ab.SessionStart("p1", 300.0 + 8 * 3600.0);
    CHECK(ab.Progress("p1", "xp", 14000.0, 300.0 + 8 * 3600.0 + 1.0).refusal == Refusal::Ok);
    CHECK(ab.Progression().Impossible("p1") == imp);
    ab.SessionEnd("p1", 300.0 + 8 * 3600.0 + 2.0);
    // Not more than the cap: 80 h away still gives at most 12 h of offline income (21600).
    ab.SessionStart("p1", 300.0 + 88 * 3600.0);
    CHECK(ab.Progress("p1", "xp", 30000.0, 300.0 + 88 * 3600.0 + 1.0).refusal == Refusal::ImpossibleProgress);
    CHECK(ab.Progress("p1", "xp", 21000.0, 300.0 + 88 * 3600.0 + 2.0).refusal == Refusal::Ok);
}

// A player acting with exactly the same gap for a long time is flagged on timing; with a declared accessibility tool
// that does not count; a human-like spread does not count.
void TestSignalsAndAssist() {
    auto run = [](bool assist, double spread, std::uint64_t seed) {
        AntiBot ab; Setup(ab);
        okay::Random r(seed);
        ab.SessionStart("p", 0.0);
        ab.DeclareAssist("p", assist);
        double t = 0.0;
        for (int i = 0; i < 2400; ++i) {
            t += 2.0 * (1.0 + spread * (2.0 * r.Value() - 1.0));
            ab.Act("p", "gather", 1.0, t, "c" + std::to_string(i % 4));
        }
        return ab.EvaluateNow("p", t);
    };
    const RiskResult bot = run(false, 0.002, 1);
    const RiskResult tool = run(true, 0.002, 1);
    const RiskResult human = run(false, 0.6, 1);
    CHECK(bot.best[(int)Family::Timing].score >= 0.9);
    CHECK(bot.best[(int)Family::Repeat].score >= 0.5);
    CHECK(tool.risk < bot.risk);
    CHECK(tool.activeFamilies == 0);
    CHECK(human.best[(int)Family::Timing].score < 0.2);
    // Reaction times: a bot answering in 60 ms every time is a strong reaction signal; 250 ms is not.
    AntiBot ab; Setup(ab);
    okay::Random r(5);
    double t = 0.0;
    for (int i = 0; i < 60; ++i) {
        t += 3.0 + r.Value();
        ab.Act("fast", "fight", 1.0, t, std::string(), t - 0.06);
        ab.Act("slow", "fight", 1.0, t, std::string(), t - 0.25 - 0.1 * r.Value());
    }
    const RiskResult f = ab.EvaluateNow("fast", t), s = ab.EvaluateNow("slow", t);
    CHECK(f.best[(int)Family::Reaction].strong);
    CHECK(s.best[(int)Family::Reaction].score == 0.0);
}

// The ladder: one family alone never bans; a ban needs several families with a strong signal; a passed challenge
// holds escalation; developer mode only watches.
void TestLadderProtections() {
    // Only the client family (an untrusted client's own report): never above watch.
    {
        AntiBot ab; Setup(ab);
        for (int i = 0; i < 200; ++i) ab.ClientReport("c", "macro_pattern", 10.0 + i);
        ab.Tick(400.0);
        CHECK(ab.PeakStepOf("c") <= BotStep::Watch);
    }
    // One strong family (game-reported, score 1): restricted at most, never banned.
    {
        AntiBot ab; Setup(ab);
        bool banned = false;
        ab.onDecision = [&](const BotDecision& d) { banned = banned || d.level == Level::Ban; };
        for (int i = 0; i < 20; ++i) ab.Report("x", Family::Economy, 1.0, true, "duplicated items", 100.0 + i * 40.0);
        ab.Tick(2000.0);
        CHECK(!banned);
        CHECK(ab.PeakStepOf("x") <= BotStep::Restrict);
        CHECK(ab.PeakStepOf("x") >= BotStep::Warn);
    }
    // Three strong families: a (temporary) ban, with a review case and the evidence.
    {
        AntiBot ab; Setup(ab);
        int bans = 0;
        ab.onDecision = [&](const BotDecision& d) { bans += d.level == Level::Ban; CHECK(!d.evidence.empty()); };
        for (int i = 0; i < 20; ++i) {
            ab.Report("y", Family::Economy, 1.0, true, "duplicated items", 100.0 + i * 40.0);
            ab.Report("y", Family::Reaction, 1.0, true, "60 ms", 100.0 + i * 40.0);
            ab.Report("y", Family::Api, 1.0, true, "replays", 100.0 + i * 40.0);
        }
        ab.Tick(2000.0);
        CHECK(bans >= 1);
        CHECK(ab.PeakStepOf("y") == BotStep::Ban);
        CHECK(!ab.Reviews().CasesOf("y").empty());
        CHECK(ab.Reviews().CasesOf("y")[0]->evidence.find("\"signals\"") != std::string::npos);
        CHECK(!ab.Reviews().CasesOf("y")[0]->permanent);   // only a person makes a ban permanent
    }
    // Developer mode: watch only.
    {
        AntiBot ab; Setup(ab);
        ab.Policy().config.devMode = true;
        for (int i = 0; i < 20; ++i) {
            ab.Report("z", Family::Economy, 1.0, true, "x", 100.0 + i * 40.0);
            ab.Report("z", Family::Api, 1.0, true, "x", 100.0 + i * 40.0);
            ab.Report("z", Family::Reaction, 1.0, true, "x", 100.0 + i * 40.0);
        }
        ab.Tick(2000.0);
        CHECK(ab.PeakStepOf("z") <= BotStep::Watch);
    }
    // A challenge is issued at the challenge step; a right answer clears it, wrong answers do not.
    {
        AntiBot ab; Setup(ab);
        std::string text;
        ab.onChallenge = [&](const std::string&, const std::string& t) { text = t; };
        for (int i = 0; i < 20; ++i) {
            ab.Report("w", Family::Market, 0.8, false, "fast buys", 100.0 + i * 40.0);
            ab.Report("w", Family::Repeat, 0.8, false, "loop", 100.0 + i * 40.0);
        }
        ab.Tick(2000.0);
        if (ab.PeakStepOf("w") >= BotStep::Challenge) {
            CHECK(!text.empty());
            CHECK(ab.Act("w", "gather", 1.0, 2001.0).refusal == Refusal::ChallengePending);
            CHECK(!ab.AnswerChallenge("w", "nope", 2002.0));
            const std::size_t p = text.find_first_of("0123456789");
            CHECK(p != std::string::npos);
            CHECK(ab.AnswerChallenge("w", text.substr(p, 4), 2003.0));
            CHECK(ab.Act("w", "gather", 1.0, 2004.0).refusal != Refusal::ChallengePending);
        } else {
            CHECK(ab.PeakStepOf("w") >= BotStep::Challenge);   // report the step it reached
        }
    }
}

void TestReviewsAndAppeals() {
    ReviewQueue q;
    int lifted = 0;
    q.onLifted = [&](const ReviewCase&) { ++lifted; };
    const std::uint64_t id = q.Add("p1", "bot.timing", "restrict", 81.0, "{\"v\":1}", 10.0);
    CHECK(q.Add("p1", "bot.repeat", "ban", 93.0, "{\"v\":2}", 20.0) == id);   // merged into the open case
    const ReviewCase* c = q.Get(id);
    CHECK(c && c->findings == 2 && c->level == "ban" && c->risk == 93.0);
    std::string err;
    CHECK(!q.FileAppeal(id, "p2", "not me", 30.0, &err));        // only the player
    CHECK(q.FileAppeal(id, "p1", "I use a switch device", 30.0, &err));
    CHECK(!q.FileAppeal(id, "p1", "again", 31.0, &err));          // once per case
    CHECK(!q.Decide(id, "actioned", "", "", 40.0, false, &err));  // a reviewer is named
    CHECK(!q.Decide(id, "dismissed", "mod", "", 40.0, true, &err));   // permanent only with actioned
    CHECK(q.DecideAppeal(id, true, "mod", "confirmed assistive device", 50.0, &err));
    CHECK(q.Get(id)->status == "dismissed" && q.Get(id)->appealStatus == "accepted");
    CHECK(lifted == 1);
    CHECK(q.OpenCount() == 0);
    // AntiBot lifts its measures when a case is dismissed.
    AntiBot ab; Setup(ab);
    for (int i = 0; i < 20; ++i) {
        ab.Report("v", Family::Economy, 1.0, true, "x", 100.0 + i * 40.0);
        ab.Report("v", Family::Api, 1.0, true, "x", 100.0 + i * 40.0);
        ab.Report("v", Family::Reaction, 1.0, true, "x", 100.0 + i * 40.0);
    }
    ab.Tick(2000.0);
    CHECK(ab.IsRestricted("v", 2001.0));
    const auto cs = ab.Reviews().CasesOf("v");
    CHECK(!cs.empty());
    CHECK(ab.Reviews().Decide(cs[0]->id, "dismissed", "mod", "false positive", 2100.0));
    CHECK(!ab.IsRestricted("v", 2101.0));
}

void TestJson() {
    AntiBot ab; Setup(ab);
    auto has = [](const std::string& s, const char* w) { return s.find(w) != std::string::npos; };
    CHECK(has(ab.HandleJson("{\"op\":\"session_start\",\"subject\":\"p1\",\"device\":\"d1\"}", 1.0), "\"ok\":true"));
    CHECK(has(ab.HandleJson("{\"op\":\"act\",\"subject\":\"p1\",\"action\":\"gather\"}", 2.0), "\"ok\":true"));
    CHECK(has(ab.HandleJson("{\"op\":\"act\",\"subject\":\"p1\",\"action\":\"buy\"}", 3.0), "flow_skipped"));
    CHECK(has(ab.HandleJson("{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":10,\"tx\":\"g1\"}", 4.0), "\"ok\":true"));
    const std::string dup = ab.HandleJson("{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":10,\"tx\":\"g1\"}", 5.0);
    CHECK(has(dup, "\"duplicate\":true"));
    CHECK(ab.Ledger().Balance("p1", "gold") == 10.0);   // granted once
    CHECK(has(ab.HandleJson("{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":99,\"tx\":\"g1\"}", 5.0), "tx_conflict"));
    CHECK(has(ab.HandleJson("{\"op\":\"balance\",\"who\":\"p1\",\"asset\":\"gold\"}", 6.0), "\"balance\":10"));
    CHECK(has(ab.HandleJson("not json", 6.0), "\"ok\":false"));
    CHECK(has(ab.HandleJson("{\"op\":\"what\"}", 6.0), "\"ok\":false"));
    CHECK(has(ab.HandleJson(std::string(70000, ' '), 6.0), "\"ok\":false"));
    // Signed requests: a player may act and move its own things, never grant to itself.
    const std::string key = ab.OpenSession("p1", "s1", 10.0);
    auto sig = [&](std::uint64_t seq, const std::string& op, const std::string& body) {
        SignedRequest r;
        r.subject = "p1"; r.session = "s1"; r.seq = seq; r.ts = "10"; r.op = op; r.body = body;
        r.mac = SignRequest(r, key);
        return "{\"op\":\"signed\",\"subject\":\"p1\",\"session\":\"s1\",\"seq\":" + std::to_string(seq) + ",\"ts\":\"10\",\"inner_op\":\"" + op +
               "\",\"body\":\"" + og::json::Escape(body) + "\",\"mac\":\"" + r.mac + "\"}";
    };
    const std::string a = sig(1, "act", "{\"op\":\"act\",\"action\":\"gather\"}");
    CHECK(has(ab.HandleJson(a, 11.0), "\"ok\":true"));
    CHECK(has(ab.HandleJson(a, 11.0), "replay"));
    CHECK(has(ab.HandleJson(sig(2, "grant", "{\"op\":\"grant\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":1000}"), 11.0), "bad_request"));
    CHECK(has(ab.HandleJson(sig(3, "transfer", "{\"op\":\"transfer\",\"from\":\"p2\",\"to\":\"p1\",\"asset\":\"gold\",\"amount\":1}"), 11.0), "bad_request"));
    CHECK(has(ab.HandleJson(sig(4, "transfer", "{\"op\":\"transfer\",\"from\":\"p1\",\"to\":\"p2\",\"asset\":\"gold\",\"amount\":3}"), 11.0), "\"ok\":true"));
    CHECK(ab.Ledger().Balance("p2", "gold") == 3.0);
    CHECK(has(ab.HandleJson("{\"op\":\"risk\",\"subject\":\"p1\"}", 12.0), "\"risk\""));
    CHECK(has(ab.HandleJson("{\"op\":\"audit\"}", 12.0), "\"ok\":true"));
    // Hostile input: damaged copies of valid requests never crash, always answer a JSON object, and never break the books.
    const std::string seeds[] = {a, "{\"op\":\"transfer\",\"from\":\"p1\",\"to\":\"p2\",\"asset\":\"gold\",\"amount\":1,\"tx\":\"z\"}",
                                 "{\"op\":\"item_move\",\"from\":\"p1\",\"to\":\"p2\",\"asset\":\"sword\",\"item\":\"s1\",\"paid\":5}",
                                 "{\"op\":\"decide\",\"id\":1,\"status\":\"dismissed\",\"reviewer\":\"m\"}",
                                 "{\"op\":\"progress\",\"subject\":\"p1\",\"key\":\"xp\",\"amount\":1e308}"};
    okay::Random r(77);
    int objects = 0, runs = 0;
    for (int i = 0; i < 20000; ++i) {
        std::string m = seeds[i % 5];
        const int edits = 1 + (int)(r.Value() * 4);
        for (int e = 0; e < edits && !m.empty(); ++e) {
            const std::size_t at = (std::size_t)(r.Value() * (float)m.size()) % m.size();
            const float k = r.Value();
            if (k < 0.4f) m[at] = (char)(r.Value() * 256.0f);
            else if (k < 0.7f) m.erase(at, 1 + (std::size_t)(r.Value() * 8));
            else m.insert(at, std::string(1 + (std::size_t)(r.Value() * 3), "{}[]\":,-e9\\"[(int)(r.Value() * 12) % 12]));
        }
        const std::string ans = ab.HandleJson(m, 20.0 + i * 0.01);
        ++runs;
        objects += !ans.empty() && ans.front() == '{' && ans.back() == '}';
    }
    CHECK(objects == runs);
    CHECK(ab.Ledger().Audit().empty());
}

// The admin side: a case filed to the backend carries salted tags only; the evidence reads back for the admin view.
void TestAdminTools() {
    namespace acb = okayac::backend;
    AntiBot ab; Setup(ab);
    ab.SessionStart("alice@example", 1.0, "dev-1", "10.1.2");
    ab.SessionStart("bob", 1.0, "dev-1", "10.1.2");
    ab.Grant("alice@example", "gold", 50.0, "quest", 2.0);
    ab.Transfer("alice@example", "bob", "gold", 40.0, 0.0, "alice@example-t1", 3.0);
    for (int i = 0; i < 20; ++i) {
        ab.Report("alice@example", Family::Economy, 1.0, true, "duplicated items", 100.0 + i * 40.0);
        ab.Report("alice@example", Family::Api, 1.0, true, "replayed requests", 100.0 + i * 40.0);
    }
    ab.Tick(2000.0);
    const auto cs = ab.Reviews().CasesOf("alice@example");
    CHECK(!cs.empty());
    if (cs.empty()) return;
    const okayac::ReviewCase& c = *cs[0];
    auto tag = [](const std::string& s) { return okayac::Sha256Hex("salt\n" + s).substr(0, 16); };
    acb::Request q;
    std::string err;
    CHECK(acb::FileBotCase(c, "mygame", "eu-1", tag, q, &err));
    CHECK(q.body.find("alice") == std::string::npos);    // no account name, in the case or its evidence
    CHECK(q.body.find("bob") == std::string::npos);
    CHECK(q.body.find(tag("alice@example")) != std::string::npos);
    CHECK(q.path.find("on_conflict") != std::string::npos);
    CHECK(!acb::FileBotCase(c, "g", "s", [](const std::string&) { return std::string("Not Hex"); }, q, &err));
    // The evidence reads back: risk, signals with their numbers, linked accounts, transactions, the timeline.
    acb::BotEvidence e;
    CHECK(acb::ParseBotEvidence(c.evidence, e));
    CHECK(e.risk > 50.0 && e.families >= 2 && e.strong);
    CHECK(!e.signals.empty() && !e.signals[0].detail.empty());
    CHECK(e.sameDevice.size() == 1 && e.sameDevice[0] == "bob");
    CHECK(!e.transactions.empty() && e.transactions[0].to == "bob" && e.transactions[0].amount == 40.0);
    CHECK(!e.timeline.empty());
    CHECK(!acb::ParseBotEvidence("not json", e));
    // Decisions: permanent only when confirmed.
    CHECK(acb::DecideBotCase(5, "actioned", "confirmed", true, q, &err));
    CHECK(q.body.find("\"p_permanent\":true") != std::string::npos);
    CHECK(!acb::DecideBotCase(5, "dismissed", "", true, q, &err));
    CHECK(!acb::DecideBotCase(5, "deleted", "", false, q, &err));
    // A list answer parses; an error object does not.
    std::vector<acb::BotCase> list;
    CHECK(acb::ParseBotCases("[{\"id\":3,\"case_id\":7,\"subject\":\"3fa9\",\"rule\":\"bot.reaction\",\"step\":\"restrict\",\"risk\":83.5,"
                             "\"findings\":2,\"status\":\"open\",\"appeal_status\":\"open\",\"appeal_text\":\"switch\"}]", list));
    CHECK(list.size() == 1 && list[0].risk == 83.5 && list[0].step == "restrict" && list[0].appealStatus == "open");
    CHECK(!acb::ParseBotCases("{\"message\":\"denied\"}", list));
    CHECK(acb::ParseBotCaseEvidence("[{\"evidence\":\"{\\\"v\\\":1}\"}]") == "{\"v\":1}");
}

void TestSimulator() {
    okay::BotSimOptions o;
    o.out = stdout;
    if (const char* h = std::getenv("OKAY_BOTSIM_HOURS")) o.hours = std::atof(h);
    if (const char* k = std::getenv("OKAY_BOTSIM_PER_KIND")) o.perKind = std::atoi(k);
    if (const char* s = std::getenv("OKAY_BOTSIM_SEED")) o.seed = std::strtoull(s, nullptr, 10);
    const okay::BotSimReport rep = okay::RunBotSim(o);
    CHECK(!rep.rows.empty());
    CHECK(rep.booksBalanced);
    CHECK(rep.legitFlagged == 0);                         // no legitimate account warned, restricted or banned
    CHECK(rep.botsDetected * 10 >= rep.botAccounts * 9); // at least 90% of bot accounts warned or more
    for (const okay::BotSimRow& r : rep.rows) {
        if (r.bot) {
            if (r.warned * 2 < r.accounts) std::printf("  weak detection: %s %d/%d\n", r.kind.c_str(), r.warned, r.accounts);
        } else {
            CHECK(r.warned == 0);
            CHECK(r.banned == 0);
            if (r.warned) std::printf("  false positive %s: %s\n", r.kind.c_str(), r.example.substr(0, 3000).c_str());
        }
    }
    // The same seed gives the same table.
    okay::BotSimOptions q = o;
    q.out = nullptr;
    CHECK(okay::RunBotSim(q).Table() == rep.Table());
}

} // namespace

int main() {
    TestConfigParse();
    TestGate();
    TestSignedRequests();
    TestTransactionsAndLedger();
    TestProgression();
    TestSignalsAndAssist();
    TestLadderProtections();
    TestReviewsAndAppeals();
    TestJson();
    TestAdminTools();
    TestSimulator();
    TEST_MAIN_RESULT();
}
