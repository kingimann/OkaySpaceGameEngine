#include "test_framework.hpp"
#include "okay/AntiCheat/RulePack.hpp"
#include "okay/AntiCheat/Enforcement.hpp"
#include "okay/AntiCheat/IncidentLog.hpp"
#include "okay/AntiCheat/AntiCheat.hpp"
#include "okay/AntiCheat/CheatDetect.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

// OkayAntiCheat rounds D1, D3, D4 and D5 (docs/online/okay_anticheat.md section 12): the signed rule pack (parser,
// signature, rollback, fail safe), the enforcement policy (a developer tool never bans, a client finding never bans,
// repeats, cooldowns, developer mode, 24 h cap), the evidence log (hash chain, MAC, caps, rotation), the .okayac keys and
// the server's automation and resource checks. Keys here are throwaway test keys made from fixed bytes.
namespace {
using namespace okayac;
namespace fs = std::filesystem;

ed25519::Seed TestSeed(std::uint8_t b) {
    ed25519::Seed s{};
    for (std::size_t i = 0; i < s.size(); ++i) s[i] = (std::uint8_t)(b + i);
    return s;
}
std::string Hex(const ed25519::PublicKey& k) { return ToHex(k.data(), k.size()); }
RuleKeySet KeysFor(const ed25519::Seed& s) {
    RuleKeySet r;
    r.keys.push_back(ed25519::PublicKeyFromSeed(s));
    r.source = "test";
    return r;
}
const std::string kRules =
    "rule inject.speedhack\ncategory injection\nseverity 4\naction disconnect\nrepeat 2\nwindow 60\ncooldown 30\n"
    "desc a test speed hack module\nmatch module_sha256 " + std::string(64, 'a') + "\nmatch module_name speedhack.dll\nend\n"
    "rule devtool.debugger\ncategory debugger\nseverity 2\naction ban\ndevtool true\ncooldown 0\nmatch holder_sha256 " + std::string(64, 'b') + "\nend\n";
std::string Pack(std::uint64_t v, const std::string& rules = kRules, const std::string& game = "*") {
    return "okayac-rules/1\nversion " + std::to_string(v) + "\ngame " + game + "\n" + rules;
}
fs::path TmpDir(const std::string& n) {
    std::random_device rd;
    fs::path p = fs::temp_directory_path() / ("okayac_rules_" + n + "_" + std::to_string(rd()));
    fs::create_directories(p);
    return p;
}
std::string Slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }

void TestParse() {
    RUN_SUITE("rule pack: parse");
    RulePack p;
    std::string err;
    CHECK(ParseRulePack(Pack(3), p, &err));
    CHECK(p.version == 3 && p.game == "*" && p.rules.size() == 2);
    const Rule* r = p.Find("inject.speedhack");
    CHECK(r && r->category == Category::Injection && r->severity == 4 && r->action == Level::Disconnect && r->repeat == 2 &&
          r->window == 60.0 && r->cooldown == 30.0 && !r->devtool && r->matches.size() == 2);
    CHECK(p.Find("devtool.debugger") && p.Find("devtool.debugger")->devtool);
    CHECK(p.Matching(MatchKind::ModuleSha256, std::string(64, 'a')).size() == 1);
    CHECK(p.Matching(MatchKind::ModuleName, "speedhack.dll").size() == 1);
    CHECK(p.signature.empty());
    // Upper-case hashes and names are lower-cased; CRLF line ends and comments are fine.
    CHECK(ParseRulePack("okayac-rules/1\r\n# a comment\r\nversion 1\r\nrule a\r\nmatch module_sha256 " + std::string(64, 'A') + "\r\nend\r\n", p, &err));
    CHECK(p.rules[0].matches[0].value == std::string(64, 'a'));
    // Every malformed pack is refused with a reason.
    const char* bad[] = {
        "",                                                     // empty
        "okayac-rules/2\nversion 1\n",                          // wrong format
        "okayac-rules/1\n",                                     // no version
        "okayac-rules/1\nversion 0\n",                          // version 0
        "okayac-rules/1\nversion -1\n",
        "okayac-rules/1\nversion 1\nversion 2\n",               // twice
        "okayac-rules/1\nversion 1\nrule a\n",                  // no end
        "okayac-rules/1\nversion 1\nrule A\nend\n",             // bad id
        "okayac-rules/1\nversion 1\nrule a\nend\nrule a\nend\n",// duplicate id
        "okayac-rules/1\nversion 1\nrule a\nseverity 6\nend\n",
        "okayac-rules/1\nversion 1\nrule a\naction nuke\nend\n",
        "okayac-rules/1\nversion 1\nrule a\ncategory weird\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch module_sha256 abc\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch module_name a/b.dll\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch threshold onlykey\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch threshold k nan\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch tracer 2\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nmatch exec_private_kib x\nend\n",
        "okayac-rules/1\nversion 1\nrule a\nwindow 0\nend\n",
        "okayac-rules/1\nversion 1\nbogus 1\n",
        "okayac-rules/1\nversion 1\nrule a\nbogus 1\nend\n",
        "okayac-rules/1\nversion 1\nsignature 00 11\n",
        "okayac-rules/1\nversion 1\ngame Bad\n",
    };
    int refused = 0;
    for (const char* b : bad) {
        std::string e;
        if (!ParseRulePack(b, p, &e) && !e.empty()) ++refused;
        else std::cerr << "  accepted a bad pack: " << b << "\n";
    }
    CHECK(refused == (int)(sizeof(bad) / sizeof(bad[0])));
    CHECK(!ParseRulePack(std::string("okayac-rules/1\nversion 1\n") + std::string(300 * 1024, '#'), p, &err));   // too big
    CHECK(!ParseRulePack(std::string("okayac-rules/1\nversion 1\0\n", 25), p, &err));                             // NUL
    // The canonical text reads back the same.
    CHECK(ParseRulePack(Pack(5), p, &err));
    RulePack again;
    CHECK(ParseRulePack(RulePackText(p), again, &err) && again.rules.size() == 2 && RulePackText(again) == RulePackText(p));
}

void TestSignature() {
    RUN_SUITE("rule pack: Ed25519 signature");
    const ed25519::Seed seed = TestSeed(1), other = TestSeed(50);
    const auto pk = ed25519::PublicKeyFromSeed(seed);
    const std::string signedPack = SignRulePack(Pack(2), seed);
    RulePack p;
    std::string why;
    CHECK(ParseRulePack(signedPack, p, &why));
    CHECK(p.keyId == KeyId(pk) && p.signature.size() == 128);
    CHECK(VerifyRulePack(p, {pk}, &why));
    CHECK(!VerifyRulePack(p, {ed25519::PublicKeyFromSeed(other)}, &why));   // another key
    CHECK(!VerifyRulePack(p, {}, &why) && why.find("OKAY_AC_RULES_KEYS") != std::string::npos);
    // One changed byte anywhere in the body breaks it.
    for (std::size_t at : {std::size_t(20), signedPack.find("disconnect"), signedPack.find("speedhack.dll")}) {
        std::string t = signedPack;
        t[at] = t[at] == 'x' ? 'y' : 'x';
        RulePack q;
        if (ParseRulePack(t, q, &why)) CHECK(!VerifyRulePack(q, {pk}, &why));
    }
    // A flipped signature bit.
    {
        std::string t = signedPack;
        const std::size_t s = t.rfind(' ') + 5;
        t[s] = t[s] == '0' ? '1' : '0';
        RulePack q;
        CHECK(ParseRulePack(t, q, &why) && !VerifyRulePack(q, {pk}, &why));
    }
    // Unsigned: refused.
    RulePack u;
    CHECK(ParseRulePack(Pack(2), u, &why) && !VerifyRulePack(u, {pk}, &why));
    // Text after the signature: refused by the parser.
    CHECK(!ParseRulePack(signedPack + "rule extra\nend\n", u, &why));
    // A signature made for another purpose (the same key signing the bare body, without the rule-pack prefix) fails.
    {
        RulePack q;
        CHECK(ParseRulePack(signedPack, q, &why));
        const auto bare = ed25519::Sign(q.body, seed);
        q.signature = ToHex(bare.data(), bare.size());
        CHECK(!VerifyRulePack(q, {pk}, &why));
    }
    // Keys: built-in wins over the environment; a malformed built-in list trusts nothing; env only without built-ins.
    const std::string pkHex = Hex(pk);
    auto env = [&](const char* k) -> const char* { return std::string(k) == "OKAY_AC_RULES_KEY" ? pkHex.c_str() : nullptr; };
    RuleKeySet k1 = RuleKeys(env, "");
    CHECK(k1.keys.size() == 1 && k1.source == "OKAY_AC_RULES_KEY");
    RuleKeySet k2 = RuleKeys(env, Hex(ed25519::PublicKeyFromSeed(other)));
    CHECK(k2.keys.size() == 1 && k2.source == "built in" && k2.keys[0] != pk);
    RuleKeySet k3 = RuleKeys(env, "zz");
    CHECK(k3.keys.empty() && !k3.error.empty());
    RuleKeySet k4 = RuleKeys([](const char*) -> const char* { return nullptr; }, "");
    CHECK(k4.keys.empty() && k4.error.empty());
    // The signing key from the environment (file or inline); errors never contain the key.
    const std::string seedHex = ToHex(seed.data(), seed.size());
    SigningKey sk = LoadRulesSigningKey([&](const char* k) -> const char* { return std::string(k) == "OKAY_AC_RULES_SIGNING_KEY" ? seedHex.c_str() : nullptr; });
    CHECK(sk.present && sk.seed == seed);
    sk.Clear();
    SigningKey bad = LoadRulesSigningKey([](const char* k) -> const char* { return std::string(k) == "OKAY_AC_RULES_SIGNING_KEY" ? "12345" : nullptr; });
    CHECK(!bad.present && !bad.error.empty() && bad.error.find("12345") == std::string::npos);
    std::cout << "  rule packs are signed with " << ed25519::Backend() << "\n";
}

void TestStore() {
    RUN_SUITE("rule pack: store, rollback guard, fail safe");
    const ed25519::Seed seed = TestSeed(7);
    const fs::path dir = TmpDir("store");
    RulePackStore st(dir.string(), "mygame", KeysFor(seed));
    st.Load();
    CHECK(st.Version() == 0 && st.Rules().Find("ac.memory.code_patched"));   // built-ins only
    auto o = st.Take(SignRulePack(Pack(2), seed), "test");
    CHECK(o.accepted && st.Version() == 2 && st.Rules().Find("inject.speedhack") && st.Rules().Find("ac.debugger.attached"));
    CHECK(fs::exists(st.PackPath()) && fs::exists(st.StatePath()));
    CHECK(!st.Take(SignRulePack(Pack(2), seed), "test").accepted);            // the same version again
    CHECK(!st.Take(SignRulePack(Pack(1), seed), "test").accepted);            // rollback
    CHECK(!st.Take(Pack(9), "test").accepted);                               // unsigned
    CHECK(!st.Take(SignRulePack(Pack(9), TestSeed(99)), "test").accepted);    // another key
    CHECK(!st.Take("garbage", "test").accepted);
    CHECK(!st.Take(SignRulePack(Pack(9, kRules, "othergame"), seed), "test").accepted);   // another game
    CHECK(st.Version() == 2 && st.Rules().Find("inject.speedhack"));          // the last good pack stays
    CHECK(st.Take(SignRulePack(Pack(3, kRules, "mygame"), seed), "test").accepted && st.Version() == 3);
    // A restart reads the cache; the floor holds.
    RulePackStore st2(dir.string(), "mygame", KeysFor(seed));
    st2.Load();
    CHECK(st2.Version() == 3 && st2.Floor() == 3 && !st2.Take(SignRulePack(Pack(3), seed), "x").accepted);
    // The state file deleted: the cached pack's own version is still the floor.
    fs::remove(st.StatePath());
    RulePackStore st3(dir.string(), "mygame", KeysFor(seed));
    st3.Load();
    CHECK(st3.Version() == 3 && !st3.Take(SignRulePack(Pack(2), seed), "x").accepted);
    // The cached pack edited by hand: ignored, built-ins used, the reason logged.
    { std::ofstream f(st.PackPath(), std::ios::app); f << "\n# edited\n"; }
    std::string cached = Slurp(st.PackPath());
    cached.replace(cached.find("disconnect"), 10, "log       ");
    { std::ofstream f(st.PackPath(), std::ios::binary | std::ios::trunc); f << cached; }
    RulePackStore st4(dir.string(), "mygame", KeysFor(seed));
    st4.Load();
    CHECK(st4.Version() == 0 && !st4.LogLines().empty());
    // No keys trusted at all: every pack is refused.
    RulePackStore none(std::string(), "mygame", RuleKeySet{});
    CHECK(!none.Take(SignRulePack(Pack(5), seed), "x").accepted && none.Version() == 0);
    // A pack overrides a built-in rule by id.
    RulePackStore ov(std::string(), "*", KeysFor(seed));
    CHECK(ov.Take(SignRulePack(Pack(4, "rule ac.inject.unknown_module\ncategory injection\nseverity 2\naction warn\nend\n"), seed), "x").accepted);
    CHECK(ov.Rules().Find("ac.inject.unknown_module")->action == Level::Warn && !ov.Rules().Find("ac.inject.unknown_module")->builtIn);
    CHECK(RulePackObjectPath("mygame") == "anticheat/rules/mygame.okayacrules" && RulePackObjectPath("../x") == "anticheat/rules/default.okayacrules");
    fs::remove_all(dir);
}

RuleFinding F(const std::string& who, const std::string& rule, Source src, double t, bool confirmed = false) {
    RuleFinding f;
    f.subject = who; f.rule = rule; f.source = src; f.t = t; f.serverConfirmed = confirmed;
    return f;
}

void TestEnforcement() {
    RUN_SUITE("enforcement: levels and false-positive protection");
    RulePack pack;
    ParseRulePack(Pack(2), pack, nullptr);
    auto policy = [&]() {
        EnforcementPolicy p;
        p.SetRules(WithBuiltIns(pack));
        p.config.enabled = true;
        return p;
    };
    // Off: everything is logged.
    {
        EnforcementPolicy p;
        p.SetRules(WithBuiltIns(pack));
        CHECK(p.Decide(F("u:a", "ac.memory.code_patched", Source::Client, 1)).level == Level::Log);
        CHECK(p.Decide(F("u:a", "ac.memory.code_patched", Source::Client, 2)).level == Level::Log);
    }
    // A developer tool NEVER bans, whatever the pack or the game asks for.
    {
        EnforcementPolicy p = policy();
        p.config.ruleLevel["devtool.debugger"] = Level::Ban;
        p.config.categoryCap[Category::Debugger] = Level::Ban;
        p.config.clientCap = Level::Disconnect;
        for (int i = 0; i < 20; ++i) {
            const Decision d = p.Decide(F("u:dev", "devtool.debugger", Source::Client, 10.0 + i));
            CHECK(d.level <= Level::Warn && d.wanted == Level::Ban && d.banHours == 0.0);
        }
        // Even reported as a server finding, and even with the server's own evidence: at most disconnect, never ban.
        for (int i = 0; i < 20; ++i) {
            const Decision d = p.Decide(F("u:dev", "devtool.debugger", Source::Server, 100.0 + i, true));
            CHECK(d.level != Level::Ban && d.level <= Level::Disconnect);
        }
        // Without server evidence, a server-reported dev tool is still only a warning.
        EnforcementPolicy q = policy();
        q.config.ruleLevel["devtool.debugger"] = Level::Ban;
        CHECK(q.Decide(F("u:x", "devtool.debugger", Source::Server, 1)).level == Level::Warn);
        // The built-in debugger rule is a dev tool too.
        CHECK(WithBuiltIns(pack).Find("ac.debugger.attached")->devtool);
        EnforcementPolicy b = policy();
        b.config.ruleLevel["ac.debugger.attached"] = Level::Ban;
        for (int i = 0; i < 5; ++i) CHECK(b.Decide(F("u:y", "ac.debugger.attached", Source::Client, i * 1000.0)).level <= Level::Warn);
    }
    // A client-only finding never bans; it stops at the client cap.
    {
        EnforcementPolicy p = policy();
        p.config.ruleLevel["ac.memory.code_patched"] = Level::Ban;
        Decision d1 = p.Decide(F("u:c", "ac.memory.code_patched", Source::Client, 1));
        CHECK(d1.level == Level::Log);   // repeat 2: the first is logged
        Decision d2 = p.Decide(F("u:c", "ac.memory.code_patched", Source::Client, 2));
        CHECK(d2.level == Level::Disconnect && d2.reviewQueued && !d2.permanent);
        p.config.clientCap = Level::Warn;
        CHECK(p.Decide(F("u:c2", "ac.memory.code_patched", Source::Client, 1)).level == Level::Log);
        CHECK(p.Decide(F("u:c2", "ac.memory.code_patched", Source::Client, 2)).level == Level::Warn);
        EnforcementConfig c;
        CHECK(c.ParseLine("clientCap", "ban", nullptr) && c.clientCap == Level::Disconnect);   // "ban" is lowered on reading
    }
    // Repeats within the window, then the cooldown.
    {
        EnforcementPolicy p = policy();
        CHECK(p.Decide(F("u:r", "inject.speedhack", Source::Client, 0)).level == Level::Log);
        CHECK(p.Decide(F("u:r", "inject.speedhack", Source::Client, 100)).level == Level::Log);   // outside the 60 s window
        CHECK(p.Decide(F("u:r", "inject.speedhack", Source::Client, 110)).level == Level::Disconnect);
        const Decision cool = p.Decide(F("u:r", "inject.speedhack", Source::Client, 120));
        CHECK(cool.level == Level::Log && cool.WhyText().find("cooldown") != std::string::npos);
        CHECK(p.Decide(F("u:r", "inject.speedhack", Source::Client, 145)).level == Level::Disconnect);   // past the 30 s cooldown
        CHECK(p.Decide(F("u:other", "inject.speedhack", Source::Client, 145)).level == Level::Log);      // per player
    }
    // Bans: server evidence from two rules (or one of severity 5), at most 24 hours, queued, never permanent.
    {
        EnforcementPolicy p = policy();
        p.config.ruleLevel["srv.teleport"] = Level::Ban;
        p.config.ruleLevel["srv.speed_window"] = Level::Ban;
        p.config.autoBanHours = 500;
        const Decision one = p.Decide(F("u:s", "srv.teleport", Source::Server, 1));
        CHECK(one.level == Level::Disconnect && one.WhyText().find("two different rules") != std::string::npos);
        const Decision two = p.Decide(F("u:s", "srv.speed_window", Source::Server, 2));
        CHECK(two.level == Level::Ban && two.banHours == 24.0 && two.reviewQueued && !two.permanent);
        p.config.ruleLevel["srv.damage_exceeds"] = Level::Ban;   // severity 5: one rule is enough
        CHECK(p.Decide(F("u:t", "srv.damage_exceeds", Source::Server, 1)).level == Level::Ban);
        EnforcementConfig c;
        CHECK(c.ParseLine("banHours", "72", nullptr) && c.autoBanHours == 24.0);
    }
    // Developer mode: developers are only logged.
    {
        EnforcementPolicy p = policy();
        p.config.devMode = true;
        p.config.devSubjects.insert("u:me");
        p.config.ruleLevel["srv.damage_exceeds"] = Level::Ban;
        CHECK(p.Decide(F("u:me", "srv.damage_exceeds", Source::Server, 1)).level == Level::Log);
        CHECK(p.Decide(F("u:player", "srv.damage_exceeds", Source::Server, 1)).level == Level::Ban);   // only the listed accounts
        EnforcementPolicy all = policy();
        all.config.devMode = true;   // no accounts listed: everyone (a developer build on a desk)
        all.config.ruleLevel["srv.damage_exceeds"] = Level::Ban;
        CHECK(all.Decide(F("u:anyone", "srv.damage_exceeds", Source::Server, 1)).level == Level::Log);
    }
    // Category caps, unknown rules, the subject cap.
    {
        EnforcementPolicy p = policy();
        p.config.categoryCap[Category::Injection] = Level::Warn;
        p.Decide(F("u:k", "inject.speedhack", Source::Client, 1));
        CHECK(p.Decide(F("u:k", "inject.speedhack", Source::Client, 2)).level == Level::Warn);
        const Decision u = p.Decide(F("u:k", "not.a.rule", Source::Server, 3));
        CHECK(u.level == Level::Log && u.WhyText().find("not in the rule pack") != std::string::npos);
        for (int i = 0; i < 5000; ++i) p.Decide(F("u:" + std::to_string(i), "ac.inject.unknown_module", Source::Client, 4000.0 + i));
        CHECK(p.Subjects() <= EnforcementPolicy::kMaxSubjects);
    }
    // The .okayac enforce.* keys.
    {
        EnforcementConfig c;
        std::string e;
        CHECK(c.ParseLine("enabled", "true", &e) && c.enabled);
        CHECK(c.ParseLine("srv.teleport", "disconnect", &e) && c.ruleLevel["srv.teleport"] == Level::Disconnect);
        CHECK(c.ParseLine("category.memory", "warn", &e) && c.categoryCap[Category::Memory] == Level::Warn);
        CHECK(c.ParseLine("devAccount", "u:1234", &e) && c.devSubjects.count("u:1234"));
        CHECK(!c.ParseLine("srv.teleport", "explode", &e) && !e.empty());
        CHECK(!c.ParseLine("category.nope", "warn", &e));
        CHECK(!c.ParseLine("Bad Key", "warn", &e));
        EnforcementConfig back;
        std::istringstream in(c.ToText());
        std::string line;
        while (std::getline(in, line)) {
            const std::string kv = line.substr(8);
            const std::size_t sp = kv.find(' ');
            CHECK(back.ParseLine(kv.substr(0, sp), kv.substr(sp + 1), &e));
        }
        CHECK(back.ToText() == c.ToText());
    }
}

void TestIncidentLog() {
    RUN_SUITE("evidence log: hash chain, MAC, caps, rotation, backend row");
    const fs::path dir = TmpDir("incidents");
    const std::string path = (dir / "inc.log").string();
    IncidentLog::Limits lim;
    lim.maxFileBytes = 6000;
    {
        IncidentLog log(path, lim, "server incident key (test)");
        for (int i = 0; i < 3; ++i) {
            Incident inc;
            inc.unixTime = 1764400000 + i;
            inc.game = "mygame"; inc.subject = "3fa9c21b07"; inc.rule = "srv.teleport"; inc.category = "gameplay";
            inc.source = "server"; inc.level = "disconnect"; inc.why = "test"; inc.evidence = "moved 91 units in 50 ms";
            CHECK(!log.Append(inc).empty());
        }
        CHECK(log.Written() == 3);
    }
    std::string text = Slurp(path);
    std::size_t bad = 0;
    CHECK(IncidentLog::VerifyChain(text, &bad));
    CHECK(IncidentLog::VerifyChain(text, &bad, "server incident key (test)"));
    CHECK(!IncidentLog::VerifyChain(text, &bad, "another key") && bad == 1);
    // A changed record breaks it at that line; a removed record breaks the chain after it.
    {
        std::string t = text;
        t.replace(t.find("moved 91"), 8, "moved 11");
        CHECK(!IncidentLog::VerifyChain(t, &bad) && bad == 1);
        const std::size_t l1 = t.find('\n');
        std::string removed = text.substr(0, l1 + 1) + text.substr(text.find('\n', l1 + 1) + 1);
        CHECK(!IncidentLog::VerifyChain(removed, &bad) && bad == 2);
    }
    // The chain continues after a restart.
    {
        IncidentLog log(path, lim, "server incident key (test)");
        Incident inc;
        inc.rule = "srv.speed_window"; inc.subject = "3fa9c21b07"; inc.evidence = "x";
        Incident out;
        log.Append(inc, &out);
        CHECK(out.seq == 4);
        CHECK(IncidentLog::VerifyChain(Slurp(path), &bad, "server incident key (test)"));
    }
    // Caps: a huge evidence string and a token-like run are cut; the record stays under the limit.
    {
        IncidentLog log((dir / "cap.log").string(), lim);
        Incident inc;
        inc.rule = "ac.inject.unknown_module";
        inc.evidence = std::string(20000, 'x') + " " + std::string(200, 'Z');
        inc.why = std::string(5000, 'w');
        const std::string line = log.Append(inc);
        CHECK(!line.empty() && line.size() <= lim.maxRecordBytes);
        CHECK(IncidentLog::VerifyChain(line + "\n", &bad));
        Incident tok;
        tok.evidence = "key=" + std::string(120, 'k');
        Incident o2;
        log.Append(tok, &o2);
        CHECK(o2.evidence.find("[cut]") != std::string::npos && o2.evidence.size() < 110);
        Incident ctl;
        ctl.evidence = std::string("a\nb\x01" "c");
        log.Append(ctl, &o2);
        CHECK(o2.evidence == "a?b?c");
    }
    // Rotation keeps one old file; Purge removes it only after the retention period.
    {
        const std::string rp = (dir / "rot.log").string();
        IncidentLog log(rp, lim);
        for (int i = 0; i < 40; ++i) { Incident inc; inc.rule = "r"; inc.evidence = std::string(300, 'e'); log.Append(inc); }
        CHECK(fs::exists(rp) && fs::exists(rp + ".1") && fs::file_size(rp) <= lim.maxFileBytes);
        CHECK(!log.Purge());   // fresh: kept
        fs::last_write_time(rp + ".1", fs::file_time_type::clock::now() - std::chrono::hours(24 * 31));
        CHECK(log.Purge() && !fs::exists(rp + ".1"));
    }
    // The backend row.
    {
        Incident inc;
        inc.game = "g"; inc.subject = "tag"; inc.rule = "srv.teleport"; inc.category = "gameplay"; inc.source = "server";
        inc.level = "warn"; inc.evidence = "e\"q"; inc.hash = std::string(64, 'c'); inc.prev = std::string(64, 'd');
        const backend::Request r = IncidentLog::InsertRequest(inc);
        CHECK(r.method == "POST" && r.path == "/rest/v1/ac_incidents");
        CHECK(r.body.find("\"record_hash\":\"" + std::string(64, 'c') + "\"") != std::string::npos);
        CHECK(r.body.find("e\\\"q") != std::string::npos);   // escaped
        CHECK(r.body.find("\"subject\":\"tag\"") != std::string::npos);
    }
    fs::remove_all(dir);
}

void TestSettings() {
    RUN_SUITE(".okayac: enforce.*, rulePack, incidentLog");
    okay::AntiCheatSettings s;
    std::string err;
    CHECK(okay::AntiCheatSettings::Parse("enabled true\nenforce.enabled true\nenforce.srv.teleport disconnect\nenforce.devMode true\n"
                                         "rulePack rules.okayacrules\nincidentLog inc.log\nincidentDays 14\n", s, &err));
    CHECK(s.enforceLines.size() == 3 && s.rulePack == "rules.okayacrules" && s.incidentLog == "inc.log" && s.incidentDays == 14);
    okay::AntiCheatSettings back;
    CHECK(okay::AntiCheatSettings::Parse(s.ToText(), back, &err) && back.enforceLines == s.enforceLines && back.rulePack == s.rulePack);
    CHECK(!okay::AntiCheatSettings::Parse("enforce.srv.teleport explode\n", s, &err) && err.find("enforce.") != std::string::npos);
    CHECK(!okay::AntiCheatSettings::Parse("enforce.clientCap sometimes\n", s, &err));
    CHECK(!okay::AntiCheatSettings::Parse("rulePack\n", s, &err));
}

void TestServerValidation() {
    RUN_SUITE("server validation: recorded macros, resource steps");
    using okay::CheatDetector;
    using okay::DetectKind;
    auto make = []() {
        CheatDetector d;
        d.settings.enabled = true;
        d.NoteJoin(1, 0.0);
        return d;
    };
    // A recorded two-button macro: the same four presses with identical timing, replayed.
    {
        CheatDetector d = make();
        const double at[4] = {0.0, 0.15, 0.35, 0.45};
        for (int cyc = 0; cyc < 12; ++cyc)
            for (int k = 0; k < 4; ++k) { const double t = 10.0 + cyc * 0.6 + at[k]; d.OnPress(1, k % 2 ? 7 : 6, t, t); }
        CHECK(d.Count(1, DetectKind::MacroPattern) >= 1);
        CHECK(d.Count(1, DetectKind::InputRegularity) == 0);   // each button alone is not regular
        CHECK(std::string(okay::DetectKindName(DetectKind::MacroPattern)) == "macro_pattern");
    }
    // The same combo by hand (20 to 60 ms of jitter, a 60 Hz input clock): left alone, over many runs.
    {
        int flagged = 0;
        for (int seed = 0; seed < 50; ++seed) {
            CheatDetector d = make();
            std::mt19937 g((unsigned)seed);
            std::uniform_real_distribution<double> j(-0.04, 0.04);
            const double at[4] = {0.0, 0.15, 0.35, 0.45};
            for (int cyc = 0; cyc < 60; ++cyc)
                for (int k = 0; k < 4; ++k) {
                    const double t = std::round((10.0 + cyc * 0.6 + at[k] + j(g)) * 60.0) / 60.0;
                    d.OnPress(1, k % 2 ? 7 : 6, t, t);
                }
            if (d.Count(1, DetectKind::MacroPattern) > 0) ++flagged;
        }
        CHECK(flagged == 0);
    }
    // One button at one fixed gap is the regularity check's (not counted twice).
    {
        CheatDetector d = make();
        for (int i = 0; i < 40; ++i) { const double t = 10.0 + i * 0.25; d.OnPress(1, 6, t, t); }
        CHECK(d.Count(1, DetectKind::MacroPattern) == 0 && d.Count(1, DetectKind::InputRegularity) >= 1);
    }
    // Off when macroPatternRepeats is 0; settings round trip.
    {
        CheatDetector d = make();
        std::string e;
        CHECK(d.settings.ParseLine("macroPatternRepeats", "0", &e));
        const double at[4] = {0.0, 0.15, 0.35, 0.45};
        for (int cyc = 0; cyc < 12; ++cyc)
            for (int k = 0; k < 4; ++k) { const double t = 10.0 + cyc * 0.6 + at[k]; d.OnPress(1, k % 2 ? 7 : 6, t, t); }
        CHECK(d.Count(1, DetectKind::MacroPattern) == 0);
        CHECK(d.settings.ToText().find("detect.macroPatternRepeats 0") != std::string::npos);
    }
    // Resources: one jump above maxStep is evidence however long since the last change.
    {
        CheatDetector d = make();
        std::string e;
        CHECK(d.settings.ParseLine("economy", "gold 10 500", &e));
        CHECK(d.settings.FindEconomy("gold") && d.settings.FindEconomy("gold")->maxStep == 500.0f);
        d.SetBalance(1, "gold", 0.0f, 5.0);
        d.OnClaimedValue(1, "gold", 400.0f, 3600.0);   // an hour later: 400 is within both limits
        CHECK(d.Count(1, DetectKind::EconomyDelta) == 0);
        d.OnClaimedValue(1, "gold", 9000.0f, 7200.0);   // another hour: 36000 "earned" by rate, but one step of 8600
        CHECK(d.Count(1, DetectKind::EconomyDelta) == 1);
        CHECK(d.settings.ToText().find("detect.economy gold 10 500") != std::string::npos);
        CHECK(!d.settings.ParseLine("economy", "gold 1 2 3", &e));
    }
}

} // namespace

int main() {
    TestParse();
    TestSignature();
    TestStore();
    TestEnforcement();
    TestIncidentLog();
    TestSettings();
    TestServerValidation();
    TEST_MAIN_RESULT();
}
