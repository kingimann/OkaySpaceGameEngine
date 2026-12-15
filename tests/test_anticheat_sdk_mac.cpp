// The C SDK (okay_anticheat_sdk) takes its HMAC from the anti-cheat crypto wrapper (AntiCheatCrypto.hpp, okayac::mac),
// the same path that picks libsodium in release builds (CLAUDE.md rule 18). Linked against okay_anticheat_sdk alone.
//   * okayac_crypto_backend() names the wrapper's backend, and it is libsodium whenever the build has libsodium.
//   * The wrapper's HMAC-SHA256 gives RFC 4231's answers (test cases 1, 2 and 6: a short key, a short text key, and a
//     key longer than one block), and, with libsodium in, the same answer as okay::crypto on the same inputs.
//   * okayac_sign_request's MAC equals the wrapper's HMAC over the canonical request text with the same key, for several
//     keys and messages (empty body, long body, long key).
//   * End to end through the JSON contract: a request signed with okayac_sign_request is accepted once, its replay and a
//     damaged MAC are refused.
// Written for OkayAntiCheat from RFC 4231 (its published test vectors) and the design document; no outside code.
#include "okay/AntiCheat/okay_anticheat.h"
#include "okay/AntiCheat/AntiBot.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_checks = 0, g_fail = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("  FAIL: %s (line %d)\n", #c, __LINE__); } } while (0)

static std::string Hex(const std::array<std::uint8_t, 32>& d) { return okayac::ToHex(d.data(), d.size()); }

int main() {
    using namespace okayac;
    // Backend: the SDK and the wrapper agree, and a build with libsodium uses it.
    const std::string backend = okayac_crypto_backend();
    CHECK(backend == mac::Backend());
#if defined(OKAY_HAVE_SODIUM) && !defined(OKAY_OWN_CRYPTO)
    CHECK(backend == "libsodium");
#else
    CHECK(backend == "okay::crypto");
#endif
    std::printf("SDK crypto backend: %s\n", backend.c_str());

    // RFC 4231 test cases 1, 2 and 6.
    CHECK(Hex(mac::HmacSha256(std::string(20, '\x0b'), "Hi There")) ==
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    CHECK(Hex(mac::HmacSha256("Jefe", "what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(Hex(mac::HmacSha256(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

    const std::vector<std::string> keys = {std::string(32, '\x01'), "k", std::string(200, '\x5a'),
                                           std::string("\x00\xff\x10\x80", 4)};
    const std::vector<std::string> bodies = {"", "{\"op\":\"act\",\"action\":\"gather\"}", std::string(5000, 'b')};
    int pairs = 0;
    for (const auto& k : keys) {
        const std::string kh = ToHex(reinterpret_cast<const std::uint8_t*>(k.data()), k.size());
        for (const auto& b : bodies) {
            SignedRequest r;
            r.subject = "p1"; r.session = "s1"; r.seq = 7 + (std::uint64_t)pairs; r.ts = "12.5"; r.op = "act"; r.body = b;
            char sdk[65] = {0};
            CHECK(okayac_sign_request(kh.c_str(), r.subject.c_str(), r.session.c_str(), r.seq, r.ts.c_str(), r.op.c_str(),
                                      r.body.c_str(), sdk) == OKAYAC_OK);
            const auto want = mac::HmacSha256(k, RequestSignedText(r));
            CHECK(std::string(sdk) == Hex(want));
#ifdef OKAY_HAVE_SODIUM
            // Both backends give the same HMAC (RFC 2104): the libsodium answer equals okay::crypto's.
            std::uint8_t own[32];
            const std::string m = RequestSignedText(r);
            okay::crypto::HmacSha256Mac(own, reinterpret_cast<const std::uint8_t*>(k.data()), k.size(),
                                        reinterpret_cast<const std::uint8_t*>(m.data()), m.size());
            CHECK(std::memcmp(own, want.data(), 32) == 0);
#endif
            ++pairs;
        }
    }
    CHECK(pairs == 12);
    char out[65];
    CHECK(okayac_sign_request("zz", "p1", "s1", 1, "1", "act", "{}", out) == OKAYAC_E_ARGS);
    CHECK(okayac_sign_request(nullptr, "p1", "s1", 1, "1", "act", "{}", out) == OKAYAC_E_ARGS);

    // End to end: open a session, sign with the C call, send through okayac_bot_call.
    okayac_bot_config cfg{};
    cfg.struct_size = sizeof cfg;
    cfg.settings_text = "bot.enabled true\nbot.action gather rate=2 burst=4\n";
    okayac_bot* b = nullptr;
    char err[256] = {0};
    CHECK(okayac_bot_create(&cfg, &b, err, sizeof err) == OKAYAC_OK);
    char buf[4096];
    std::size_t n = 0;
    CHECK(okayac_bot_call(b, "{\"op\":\"open_session\",\"subject\":\"p1\",\"session\":\"s1\"}", 10.0, buf, sizeof buf, &n) == OKAYAC_OK);
    std::string ans = buf;
    const std::size_t at = ans.find("\"key\":\"");
    CHECK(at != std::string::npos);
    const std::string key = at == std::string::npos ? std::string() : ans.substr(at + 7, 64);
    const std::string body = "{\"op\":\"act\",\"action\":\"gather\"}";
    char m[65] = {0};
    CHECK(okayac_sign_request(key.c_str(), "p1", "s1", 1, "10", "act", body.c_str(), m) == OKAYAC_OK);
    auto req = [&](const std::string& macHex) {
        return "{\"op\":\"signed\",\"subject\":\"p1\",\"session\":\"s1\",\"seq\":1,\"ts\":\"10\",\"inner_op\":\"act\",\"body\":\"" +
               og::json::Escape(body) + "\",\"mac\":\"" + macHex + "\"}";
    };
    std::string bad = m;
    bad[0] = bad[0] == '0' ? '1' : '0';
    CHECK(okayac_bot_call(b, req(bad).c_str(), 11.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(std::strstr(buf, "bad_mac") != nullptr);
    CHECK(okayac_bot_call(b, req(m).c_str(), 11.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(std::strstr(buf, "\"ok\":true") != nullptr);
    CHECK(okayac_bot_call(b, req(m).c_str(), 11.0, buf, sizeof buf, &n) == OKAYAC_OK);
    CHECK(std::strstr(buf, "replay") != nullptr);
    okayac_bot_destroy(b);

    std::printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
