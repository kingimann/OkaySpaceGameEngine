// okayac-rules: build, sign and check OkayAntiCheat rule packs (docs/online/okay_anticheat.md section 12.2).
//
//   okayac-rules build <source.txt> <out.okayacrules> [--version N]   check the source, write it in the canonical layout and
//                                                                      sign it with the key in OKAY_AC_RULES_SIGNING_KEY
//                                                                      (hex seed; a GitHub secret) or OKAY_AC_RULES_SIGNING_KEY_FILE
//   okayac-rules verify <pack> [--key <64 hex public key>]            check the signature (default: the keys built into this
//                                                                      program, else OKAY_AC_RULES_KEY)
//   okayac-rules check <pack>                                         parse only and list the rules
//   okayac-rules pubkey                                               the PUBLIC key and key id of the signing key (to give
//                                                                      to -DOKAY_AC_RULES_KEYS); the private key is never printed
//   okayac-rules path <game id>                                       where the pack goes in OkayBackend storage
//
// It never makes a key and never prints private key material (CLAUDE.md rule 15). Exit code 0 = done, 1 = refused, 2 = usage.
// Written for OkayAntiCheat; no outside code.
#include "okay/AntiCheat/RulePack.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int Usage() {
    std::fprintf(stderr,
                 "usage:\n"
                 "  okayac-rules build <source.txt> <out.okayacrules> [--version N]\n"
                 "  okayac-rules verify <pack> [--key <public key hex>]\n"
                 "  okayac-rules check <pack>\n"
                 "  okayac-rules pubkey\n"
                 "  okayac-rules path <game id>\n"
                 "The signing key comes from OKAY_AC_RULES_SIGNING_KEY (hex) or OKAY_AC_RULES_SIGNING_KEY_FILE.\n");
    return 2;
}

bool Read(const std::string& path, std::string& out) {
    return okayofficial::ReadText(std::filesystem::u8path(path), out, okayac::RulePack::kMaxBytes);
}

void List(const okayac::RulePack& p) {
    std::printf("version %llu, game %s, %zu rule(s)%s\n", (unsigned long long)p.version, p.game.c_str(), p.rules.size(),
                p.signature.empty() ? ", NOT signed" : (", signed by key " + p.keyId).c_str());
    for (const okayac::Rule& r : p.rules)
        std::printf("  %-32s %-10s severity %d  %-10s%s  %zu match(es)\n", r.id.c_str(), okayac::CategoryName(r.category), r.severity,
                    okayac::LevelName(r.action), r.devtool ? "  devtool" : "", r.matches.size());
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return Usage();
    const std::string cmd = argv[1];
    std::vector<std::string> args(argv + 2, argv + argc);
    std::string err;

    if (cmd == "path") {
        if (args.size() != 1) return Usage();
        std::printf("bucket %s, object %s\n", okayac::kRulePackBucket, okayac::RulePackObjectPath(args[0]).c_str());
        return 0;
    }
    if (cmd == "pubkey") {
        okayac::SigningKey k = okayac::LoadRulesSigningKey();
        if (!k.present) {
            std::fprintf(stderr, "%s\n", k.error.empty() ? "no signing key: set OKAY_AC_RULES_SIGNING_KEY or OKAY_AC_RULES_SIGNING_KEY_FILE" : k.error.c_str());
            return 1;
        }
        const auto pk = okayac::ed25519::PublicKeyFromSeed(k.seed);
        k.Clear();
        std::printf("public key %s\nkey id     %s\n", okayac::ToHex(pk.data(), pk.size()).c_str(), okayac::KeyId(pk).c_str());
        return 0;
    }
    if (cmd == "check") {
        if (args.size() != 1) return Usage();
        std::string text;
        okayac::RulePack p;
        if (!Read(args[0], text)) { std::fprintf(stderr, "can't read %s\n", args[0].c_str()); return 1; }
        if (!okayac::ParseRulePack(text, p, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        List(p);
        return 0;
    }
    if (cmd == "verify") {
        if (args.empty()) return Usage();
        std::string text;
        okayac::RulePack p;
        if (!Read(args[0], text)) { std::fprintf(stderr, "can't read %s\n", args[0].c_str()); return 1; }
        if (!okayac::ParseRulePack(text, p, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        std::vector<okayac::ed25519::PublicKey> keys;
        if (args.size() == 3 && args[1] == "--key") {
            if (!okayac::ParseKeyList(args[2], keys) || keys.empty()) { std::fprintf(stderr, "--key needs a 64 hex public key\n"); return 1; }
        } else if (args.size() == 1) {
            const okayac::RuleKeySet ks = okayac::RuleKeys();
            if (!ks.error.empty()) { std::fprintf(stderr, "%s\n", ks.error.c_str()); return 1; }
            keys = ks.keys;
        } else {
            return Usage();
        }
        if (!okayac::VerifyRulePack(p, keys, &err)) { std::fprintf(stderr, "REFUSED: %s\n", err.c_str()); return 1; }
        std::printf("OK: signature verifies (key %s)\n", p.keyId.c_str());
        List(p);
        return 0;
    }
    if (cmd == "build") {
        if (args.size() != 2 && args.size() != 4) return Usage();
        std::string text;
        okayac::RulePack p;
        if (!Read(args[0], text)) { std::fprintf(stderr, "can't read %s\n", args[0].c_str()); return 1; }
        if (!okayac::ParseRulePack(text, p, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        if (args.size() == 4) {
            std::uint64_t v = 0;
            if (args[2] != "--version" || !okayac::rules_detail::ParseUint(args[3], v, 1ull << 53) || v == 0) return Usage();
            p.version = v;
        }
        const std::string body = okayac::RulePackText(p);
        okayac::RulePack again;   // what we write must read back the same
        if (!okayac::ParseRulePack(body, again, &err) || again.rules.size() != p.rules.size()) {
            std::fprintf(stderr, "internal: the canonical text does not read back: %s\n", err.c_str());
            return 1;
        }
        okayac::SigningKey k = okayac::LoadRulesSigningKey();
        if (!k.present) {
            std::fprintf(stderr, "%s\n", k.error.empty() ? "no signing key: set OKAY_AC_RULES_SIGNING_KEY or OKAY_AC_RULES_SIGNING_KEY_FILE" : k.error.c_str());
            return 1;
        }
        const std::string signedText = okayac::SignRulePack(body, k.seed);
        const auto pk = okayac::ed25519::PublicKeyFromSeed(k.seed);
        k.Clear();
        okayac::RulePack check;
        if (!okayac::ParseRulePack(signedText, check, &err) || !okayac::VerifyRulePack(check, {pk}, &err)) {
            std::fprintf(stderr, "internal: the signed pack does not verify: %s\n", err.c_str());
            return 1;
        }
        std::ofstream o(std::filesystem::u8path(args[1]), std::ios::binary | std::ios::trunc);
        o << signedText;
        if (!o) { std::fprintf(stderr, "can't write %s\n", args[1].c_str()); return 1; }
        std::printf("wrote %s: ", args[1].c_str());
        List(check);
        return 0;
    }
    return Usage();
}
