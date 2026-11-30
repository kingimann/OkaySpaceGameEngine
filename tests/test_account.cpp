// Tests for the launcher's local account backend (register / login / hashing /
// session persistence). The remote backend isn't exercised here since it needs
// a live auth server.
#include "test_framework.hpp"
#include "okay/Platform/Account/AccountService.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

namespace fs = std::filesystem;
namespace acc = okay::account;   // (not "acct": POSIX declares acct() in <unistd.h>, which the HTTP seam reaches)

int main() {
    RUN_SUITE("account");

    // Use a throwaway config directory so we never touch the real one.
    fs::path dir = fs::temp_directory_path() /
                   ("okay_acct_test_" + acc::detail::RandomHex(8));
    fs::remove_all(dir);

    // ---- password hashing ----
    {
        std::string salt = "deadbeef";
        std::string h1 = acc::detail::HashPassword("hunter2", salt);
        std::string h2 = acc::detail::HashPassword("hunter2", salt);
        std::string h3 = acc::detail::HashPassword("hunter2", "feedface");
        CHECK(h1 == h2);                 // deterministic for the same salt
        CHECK(h1 != h3);                 // salt changes the result
        CHECK(h1.size() == 64);          // SHA-256 hex
        CHECK(h1.find("hunter2") == std::string::npos);  // never plaintext
        // Known SHA-256 vector ("abc").
        CHECK(acc::detail::Sha256Hex("abc") ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    // ---- PBKDF2-HMAC-SHA256 (the local password hash) ----
    {
        auto hex = [](const std::array<std::uint8_t, 32>& d) { return acc::detail::ToHex(d.data(), d.size()); };
        const std::vector<std::uint8_t> salt = {'s', 'a', 'l', 't'};
        // Vectors that match Python's hashlib.pbkdf2_hmac('sha256', ...) and RFC 7914 section 11's HMAC-SHA-256 PBKDF2 tests.
        CHECK(hex(acc::detail::Pbkdf2Sha256("password", salt, 1)) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
        CHECK(hex(acc::detail::Pbkdf2Sha256("password", salt, 2)) == "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
        CHECK(hex(acc::detail::Pbkdf2Sha256("password", salt, 4096)) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
        // A key longer than the block size (hashed first) and a binary salt.
        CHECK(hex(acc::detail::Pbkdf2Sha256(std::string(100, 'p'), {0x00, 0xff, 0x10}, 50)) == "ac61021deea2dc2110ec112f9315718f71d4d250066873eac4fc93f7a3dcffc5");
        // The stored form is versioned, salted, and never holds the password.
        const std::string saltHex = acc::detail::RandomHex(16);
        const std::string v2 = acc::detail::HashPasswordV2("hunter2", saltHex, 1000);
        CHECK(v2.rfind("$pbkdf2-sha256$1000$", 0) == 0 && v2.size() == 20 + 64 && v2.find("hunter2") == std::string::npos);
        CHECK(v2 == acc::detail::HashPasswordV2("hunter2", saltHex, 1000));
        CHECK(v2 != acc::detail::HashPasswordV2("hunter2", acc::detail::RandomHex(16), 1000));   // another salt
        CHECK(v2 != acc::detail::HashPasswordV2("hunter3", saltHex, 1000));
        std::uint32_t rounds = 0;
        CHECK(acc::detail::StoredRounds(v2, rounds) && rounds == 1000);
        CHECK(!acc::detail::StoredRounds("$pbkdf2-sha256$5$00", rounds));                      // too few rounds claimed
        CHECK(!acc::detail::StoredRounds("$pbkdf2-sha256$99999999999$00", rounds));            // absurd
        CHECK(!acc::detail::StoredRounds("$pbkdf2-sha256$12x$00", rounds));
        CHECK(!acc::detail::StoredRounds(std::string(64, 'a'), rounds));                       // the old chain is not v2
        // Salts and tokens come from the OS CSPRNG: distinct, right length, not a seeded sequence.
        std::set<std::string> seen;
        for (int i = 0; i < 64; ++i) seen.insert(acc::detail::RandomHex(16));
        CHECK(seen.size() == 64 && seen.begin()->size() == 32);
        std::uint8_t rb[32] = {0};
        CHECK(acc::detail::OsRandom(rb, sizeof(rb)));
        int nonzero = 0; for (std::uint8_t b : rb) nonzero += b != 0;
        CHECK(nonzero > 8);
    }
    // ---- an account made by an older version (SHA-256 chain) signs in and is upgraded on that sign-in ----
    {
        fs::path odir = fs::temp_directory_path() / ("okay_acct_legacy_" + acc::detail::RandomHex(8));
        fs::remove_all(odir);
        fs::create_directories(odir);
        const std::string salt = acc::detail::RandomHex(16), legacy = acc::detail::HashPassword("oldpass1", salt);
        { std::ofstream(odir / "accounts.db") << "olduser\t" << salt << "\t" << legacy << "\n"; }
        acc::AccountService svc(odir);
        CHECK(!svc.Login("olduser", "wrongpass").ok);
        { std::ifstream f(odir / "accounts.db"); std::string l; std::getline(f, l); CHECK(l.find(legacy) != std::string::npos); }   // a failed login changes nothing
        CHECK(svc.Login("olduser", "oldpass1").ok);
        std::string line;
        { std::ifstream f(odir / "accounts.db"); std::getline(f, line); }
        CHECK(line.find("$pbkdf2-sha256$600000$") != std::string::npos && line.find(legacy) == std::string::npos && line.find(salt) == std::string::npos);
        svc.Logout();
        CHECK(svc.Login("olduser", "oldpass1").ok && !svc.Login("olduser", "oldpass2").ok);   // the upgraded record works
        // A record made when the cost was lower is raised on the next sign-in.
        const std::string s2 = acc::detail::RandomHex(16);
        { std::ofstream(odir / "accounts.db") << "weak\t" << s2 << "\t" << acc::detail::HashPasswordV2("weakpass1", s2, 2000) << "\n"; }
        acc::AccountService svc2(odir);
        CHECK(svc2.Login("weak", "weakpass1").ok);
        { std::ifstream f(odir / "accounts.db"); std::getline(f, line); }
        CHECK(line.find("$pbkdf2-sha256$600000$") != std::string::npos);
        // A damaged v2 record never signs anyone in.
        { std::ofstream(odir / "accounts.db") << "bad\t" << s2 << "\t$pbkdf2-sha256$zz$00\n"; }
        acc::AccountService svc3(odir);
        CHECK(!svc3.Login("bad", "anything").ok);
        fs::remove_all(odir);
    }

    // ---- register + login (local backend) ----
    {
        acc::AccountService svc(dir);
        CHECK(!svc.IsOnline());
        CHECK(!svc.IsLoggedIn());

        // Validation rejects bad input.
        CHECK(!svc.Register("ab", "longenough").ok);     // username too short
        CHECK(!svc.Register("alice", "123").ok);          // password too short

        acc::Result reg = svc.Register("alice", "s3cret!");
        CHECK(reg.ok);
        CHECK(svc.IsLoggedIn());
        CHECK(svc.CurrentSession().username == "alice");
        CHECK(!svc.CurrentSession().token.empty());

        // Duplicate usernames (case-insensitive) are rejected.
        CHECK(!svc.Register("ALICE", "another").ok);

        svc.Logout();
        CHECK(!svc.IsLoggedIn());

        // Wrong password fails; correct password works.
        CHECK(!svc.Login("alice", "wrong").ok);
        CHECK(!svc.Login("nobody", "s3cret!").ok);
        acc::Result login = svc.Login("alice", "s3cret!");
        CHECK(login.ok);
        CHECK(svc.IsLoggedIn());

        // Local backend: a session is always "valid" (nothing to check), and
        // authenticated requests aren't reached (no server).
        CHECK(svc.VerifySession());
        acc::ApiResponse r = svc.Api("/profile");
        CHECK(!r.reached);
        CHECK(!r.ok);

        // Cloud saves need a server, so they no-op on the local backend.
        CHECK(!svc.CloudSave("slot1", "level=3"));
        CHECK(svc.CloudLoad("slot1").empty());
        CHECK(!svc.CloudHas("slot1"));
        CHECK(svc.CloudList().empty());
        // Bad keys are rejected outright.
        CHECK(!svc.CloudSave("../etc/passwd", "x"));

        // Leaderboards also need a server; no-op on the local backend.
        CHECK(!svc.LeaderboardSubmit("high", 100));
        CHECK(svc.LeaderboardTop("high").empty());
    }

    // ---- backend selection (no network) ----
    {
        // Nothing configured -> local.
        acc::AccountService local(dir);
        CHECK(!local.IsOnline());
        CHECK(std::string(local.ProviderName()) == "local");
        CHECK(!local.UsesEmail());

        // URL only -> our custom server.
        acc::AccountService custom(dir, "https://accounts.example.com");
        CHECK(custom.IsOnline());
        CHECK(std::string(custom.ProviderName()) == "custom");
        CHECK(!custom.UsesEmail());

        // URL + API key -> managed (Supabase), identified by email.
        acc::AccountService sb(dir, "https://proj.supabase.co", "anon-key");
        CHECK(sb.IsOnline());
        CHECK(std::string(sb.ProviderName()) == "supabase");
        CHECK(sb.UsesEmail());

        // Supabase validates the identifier as an email before any network call.
        acc::Result bad = sb.Register("notanemail", "longenough");
        CHECK(!bad.ok);
        CHECK(bad.error.find("email") != std::string::npos);
        // Short password is caught locally too (no network).
        CHECK(!sb.Login("user@example.com", "123").ok);

        // VerifyToken: an empty token is rejected with no network call; the local
        // backend never verifies. (A real token is checked against auth/v1/user.)
        std::string uid = "x";
        CHECK(!sb.VerifyToken("", uid));            // empty -> false, clears uid
        CHECK(uid.empty());
        acc::AccountService localSvc(dir, "", "");
        CHECK(!localSvc.VerifyToken("anything", uid));   // offline/local -> false
    }

    // ---- session persists across service instances ----
    {
        acc::AccountService svc(dir);
        CHECK(svc.IsLoggedIn());
        CHECK(svc.CurrentSession().username == "alice");

        svc.Logout();
        acc::AccountService fresh(dir);
        CHECK(!fresh.IsLoggedIn());      // logout cleared the saved session
    }

    // ---- change password (local) + reset gating ----
    {
        acc::AccountService svc(dir);
        CHECK(svc.Login("alice", "s3cret!").ok);
        CHECK(svc.ChangePassword("newpass1").ok);
        svc.Logout();
        CHECK(!svc.Login("alice", "s3cret!").ok);   // old password no longer works
        CHECK(svc.Login("alice", "newpass1").ok);   // new password works
        // Password reset is a Supabase-only feature.
        CHECK(!svc.RequestPasswordReset("a@b.com").ok);
        CHECK(!svc.ResetPasswordWithCode("a@b.com", "123456", "secret1").ok);   // not the online server: refused before any request
        CHECK(acc::AccountService::LooksLikeRecoveryCode("123456") && acc::AccountService::LooksLikeRecoveryCode("1234567890"));
        CHECK(!acc::AccountService::LooksLikeRecoveryCode("12345") && !acc::AccountService::LooksLikeRecoveryCode("12345a") &&
              !acc::AccountService::LooksLikeRecoveryCode("12345678901") && !acc::AccountService::LooksLikeRecoveryCode(""));
        CHECK(acc::AccountService::RecoveryVerifyBody("a\"b@c.d", "123456") == "{\"type\":\"recovery\",\"email\":\"a\\\"b@c.d\",\"token\":\"123456\"}");
        // Reset email: the recover URL carries the (percent-encoded) landing page.
        CHECK(acc::AccountService::RecoverUrl("https://x.supabase.co/", "") ==
              "https://x.supabase.co/auth/v1/recover");
        CHECK(acc::AccountService::RecoverUrl("https://x.supabase.co", "https://a.io/reset/?v=1") ==
              "https://x.supabase.co/auth/v1/recover?redirect_to=https%3A%2F%2Fa.io%2Freset%2F%3Fv%3D1");
        CHECK(acc::AccountService::RecoverUrl("https://x.supabase.co", "javascript:alert(1)") ==
              "https://x.supabase.co/auth/v1/recover");   // non-http(s) redirects are dropped
        {
            acc::AccountService r2(dir);
            CHECK(!r2.HasResetRedirect());
            r2.SetResetRedirect("https://a.io/reset/");
            CHECK(r2.HasResetRedirect());
        }
        // 3-arg register (username is ignored on the local backend).
        CHECK(svc.Register("bob", "passbob", "Bobby").ok);

        // Change username = rename the local account; email change is online-only.
        CHECK(svc.Login("alice", "newpass1").ok);
        CHECK(svc.ChangeUsername("alice2").ok);
        CHECK(svc.CurrentSession().username == "alice2");
        CHECK(!svc.ChangeUsername("bob").ok);        // taken
        CHECK(!svc.ChangeEmail("x@y.com").ok);       // Supabase only
        svc.Logout();
        CHECK(!svc.Login("alice", "newpass1").ok);   // old name gone
        CHECK(svc.Login("alice2", "newpass1").ok);   // new name works
    }


    // ---- why a request got no answer, in plain words (the sign-in windows show it under "Couldn't reach ...") ----
    {
        using acc::detail::PlainNetReason;
        CHECK(PlainNetReason("").empty());
        CHECK(PlainNetReason("connect: winhttp error 12007").find("could not be looked up") != std::string::npos);
        CHECK(PlainNetReason("connect: winhttp error 12029").find("Could not connect") != std::string::npos);
        CHECK(PlainNetReason("winhttp error 12030").find("cut off") != std::string::npos);
        CHECK(PlainNetReason("winhttp error 12175").find("secure connection failed") != std::string::npos);
        CHECK(PlainNetReason("timeout: winhttp error 12002").find("too long") != std::string::npos);
        // our own client (okay::ownhttp, Linux): "ErrName: message" (NativeHttp.hpp / NativeFetch.hpp)
        CHECK(PlainNetReason("connect: cannot resolve host: Name or service not known").find("could not be looked up") != std::string::npos);
        CHECK(PlainNetReason("connect: connect failed: Connection refused").find("Could not connect") != std::string::npos);
        CHECK(PlainNetReason("connect: connect timed out").find("too long") != std::string::npos);
        CHECK(PlainNetReason("tls: certificate not verified (20)").find("secure connection failed") != std::string::npos);
        CHECK(PlainNetReason("proxy: proxy refused CONNECT (HTTP 403)").find("A proxy on this network") != std::string::npos);
        CHECK(PlainNetReason("io: read failed").find("cut off") != std::string::npos);
        // the curl fallback is gone: its exit codes are no longer translated
        CHECK(PlainNetReason("curl exit code 6") == "[curl exit code 6]");
        CHECK(PlainNetReason("winhttp error 12030").find("[winhttp error 12030]") != std::string::npos);   // the code stays
        CHECK(PlainNetReason("weird: thing") == "[weird: thing]");                                         // unknown: as it is
        const std::string q = PlainNetReason("connect: https://x.io/a?apikey=SECRET failed");
        CHECK(q.find("SECRET") == std::string::npos && q.find("failed") != std::string::npos);            // no query strings
        CHECK(PlainNetReason("a\nb").find('\n') == std::string::npos);
        CHECK(acc::detail::NotReachedMessage("Couldn't reach.", "") == "Couldn't reach.");
        CHECK(acc::detail::NotReachedMessage("Couldn't reach.", "connect: connect failed: Connection refused").rfind("Couldn't reach.\nDetails: Could not connect", 0) == 0);
    }

    // ---- the account server address: only an http(s) value counts (the launcher and okay::Account::Get agree) ----
    {
        using acc::detail::ChooseServerUrl;
        CHECK(ChooseServerUrl("https://a.supabase.co", "https://b") == "https://a.supabase.co");
        CHECK(ChooseServerUrl(" https://a.supabase.co\r\n", "https://b") == "https://a.supabase.co");
        CHECK(ChooseServerUrl("", "https://b") == "https://b");
        CHECK(ChooseServerUrl("Use local (clear)", "https://b") == "https://b");   // an old leftover no longer knocks it offline
        CHECK(ChooseServerUrl("local", "") == "");
    }

    // ---- whole-file writes (session.txt is shared by the launcher and the editor) ----
    {
        const fs::path d = dir / "atomic";
        CHECK(acc::detail::WriteFileAtomic(d / "f.txt", "one\n"));   // makes the folder
        CHECK(acc::detail::WriteFileAtomic(d / "f.txt", "two\n"));   // replaces
        std::ifstream f(d / "f.txt"); std::string l; std::getline(f, l);
        CHECK(l == "two");
        int n = 0; for (const auto& e : fs::directory_iterator(d)) { (void)e; ++n; }
        CHECK(n == 1);   // no temp file left behind
    }

    // ---- session.txt is protected on disk (DPAPI on Windows, owner-only 0600 on Linux / macOS) ----
    // Made-up tokens only. The fake "OS protection" below stands in for DPAPI so the format is tested on every machine.
    {
        using namespace acc::detail;
        struct Fake {
            static bool Protect(const std::string& in, std::string& out) { out = "FK"; for (char c : in) out.push_back((char)(c ^ 0x5A)); return true; }
            static bool Unprotect(const std::string& in, std::string& out) {
                if (in.compare(0, 2, "FK") != 0) return false;
                out.clear(); for (std::size_t i = 2; i < in.size(); ++i) out.push_back((char)(in[i] ^ 0x5A)); return true;
            }
            static bool Fail(const std::string&, std::string&) { return false; }
        };
        const std::string plain = "tester\nfake.access.token\nfake-refresh\n";
        // hex
        std::string b;
        CHECK(FromHex("00ff7Fa0", b) && b == std::string("\x00\xff\x7f\xa0", 4));
        CHECK(!FromHex("abc", b) && !FromHex("zz", b));
        // the marker and the wrapped form
        const std::string wrapped = EncodeSecretText(plain, &Fake::Protect);
        CHECK(IsProtectedText(wrapped));
        CHECK(wrapped.rfind(std::string(kProtectedMarker) + "\n", 0) == 0);
        CHECK(wrapped.find("fake.access.token") == std::string::npos);   // the token is not in the file as text
        std::string back;
        CHECK(DecodeSecretText(wrapped, back, &Fake::Unprotect) && back == plain);   // protected round trip
        CHECK(!IsProtectedText(plain) && !IsProtectedText("okay-protected-session 10\nx"));
        CHECK(DecodeSecretText(plain, back, &Fake::Unprotect) && back == plain);     // an older plain file loads as it is
        // damaged or foreign protected files: false (= signed out), never a crash
        CHECK(!DecodeSecretText(wrapped, back, &Fake::Fail));                                       // another user's / DPAPI refuses
        CHECK(!DecodeSecretText(std::string(kProtectedMarker) + "\n", back, &Fake::Unprotect));      // no data
        CHECK(!DecodeSecretText(std::string(kProtectedMarker) + "\nxyz\n", back, &Fake::Unprotect)); // not hex
        CHECK(!DecodeSecretText(std::string(kProtectedMarker) + "\n46\nextra\n", back, &Fake::Unprotect));
        CHECK(!DecodeSecretText(std::string(kProtectedMarker) + "\n0011\n", back, &Fake::Unprotect)); // hex, but not ours
        CHECK(DecodeSecretText(std::string(kProtectedMarker) + "\r\n" + wrapped.substr(std::string(kProtectedMarker).size() + 1), back, &Fake::Unprotect) && back == plain);   // CRLF tolerated
        // no OS protection (Linux, macOS, Xbox): saved as the plain text, as before
        CHECK(EncodeSecretText(plain, &Fake::Fail) == plain);
        CHECK(EncodeSecretText(plain, nullptr) == plain);

        // on disk: an old plain file loads and is written protected on the next save
        const fs::path d = dir / "secret";
        { fs::create_directories(d); std::ofstream(d / "session.txt", std::ios::binary) << plain; }
        CHECK(ReadSecretFile(d / "session.txt", back, &Fake::Unprotect) && back == plain);
        CHECK(WriteSecretFile(d / "session.txt", back, &Fake::Protect));
        { std::ifstream f(d / "session.txt", std::ios::binary); std::string t((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); CHECK(IsProtectedText(t)); }
        CHECK(ReadSecretFile(d / "session.txt", back, &Fake::Unprotect) && back == plain);
        CHECK(!ReadSecretFile(d / "session.txt", back, &Fake::Fail));
        CHECK(!ReadSecretFile(d / "missing.txt", back, &Fake::Unprotect));
#if !defined(_WIN32)
        // Linux / macOS: the saved file is owner-only (0600) ...
        auto mode = [](const fs::path& p) { return fs::status(p).permissions() & fs::perms::all; };
        const fs::perms owner = fs::perms::owner_read | fs::perms::owner_write;
        CHECK(mode(d / "session.txt") == owner);
        CHECK(WriteFileAtomic(d / "ipc.presence", "x=1\n") && mode(d / "ipc.presence") == owner);   // GameIpc's files too
        // ... and an older world-readable file is made owner-only when it is read.
        { std::ofstream(d / "old.txt", std::ios::binary) << plain; }
        fs::permissions(d / "old.txt", owner | fs::perms::group_read | fs::perms::others_read, fs::perm_options::replace);
        CHECK(ReadSecretFile(d / "old.txt", back) && back == plain);
        CHECK(mode(d / "old.txt") == owner);
#endif
    }

    // ---- AccountService: the saved session with the real OS protection ----
    {
        const fs::path sd = dir / "svc_secret";
        fs::create_directories(sd);
        { std::ofstream(sd / "session.txt", std::ios::binary) << "tester\nfake.saved.token\nfake-refresh\n"; }   // an older plain file
        {
            acc::AccountService old(sd);
            CHECK(old.IsLoggedIn() && old.CurrentSession().token == "fake.saved.token" && old.CurrentSession().refreshToken == "fake-refresh");
        }
        acc::AccountService svc(sd);
        CHECK(svc.Register("secretuser", "longpass1").ok);
        CHECK(svc.Login("secretuser", "longpass1").ok);   // saves session.txt
        const std::string tok = svc.CurrentSession().token;
        std::string text;
        { std::ifstream f(sd / "session.txt", std::ios::binary); text.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
#if defined(_WIN32)
        CHECK(acc::detail::IsProtectedText(text));          // DPAPI: protected, the token is not readable in the file
        CHECK(text.find(tok) == std::string::npos);
#else
        CHECK(!acc::detail::IsProtectedText(text));         // no DPAPI: plain text, owner-only
        CHECK((fs::status(sd / "session.txt").permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
#endif
        acc::AccountService again(sd);                       // the saved session loads back
        CHECK(again.IsLoggedIn() && again.CurrentSession().username == "secretuser" && again.CurrentSession().token == tok);
        // A protected file that cannot be opened (another user's, damaged, or copied from Windows to Linux): signed out.
        { std::ofstream(sd / "session.txt", std::ios::binary | std::ios::trunc) << acc::detail::kProtectedMarker << "\n0011223344\n"; }
        acc::AccountService broken(sd);
        CHECK(!broken.IsLoggedIn());
        fs::remove_all(sd);
    }

    // ---- server JSON: escapes are decoded ----
    // Supabase's auth server writes '&', '<' and '>' as \u0026 / \u003c / \u003e,
    // so a username like "Tom&Jerry" must not come back as "Tomu0026Jerry".
    {
        const std::string tokenReply =
            "{\"access_token\":\"a.b.c\",\"user\":{\"user_metadata\":{\"username\":\"Tom\\u0026Jerry \\u003c3\"}}}";
        CHECK(acc::detail::JsonField(tokenReply, "username") == "Tom&Jerry <3");
        CHECK(acc::detail::JsonField(tokenReply, "access_token") == "a.b.c");
        CHECK(acc::detail::JsonField("{\"data\":\"line1\\nline2\\t\\\"q\\\" \\\\ \\/\"}", "data") ==
              "line1\nline2\t\"q\" \\ /");
        CHECK(acc::detail::JsonField("{\"n\":\"caf\\u00e9 \\ud83d\\ude00\"}", "n") == "caf\xC3\xA9 \xF0\x9F\x98\x80");
        auto keys = acc::detail::JsonStringArray("{\"keys\":[\"a\\u0026b\",\"c\\nd\"]}", "keys");
        CHECK(keys.size() == 2 && keys[0] == "a&b" && keys[1] == "c\nd");
        auto names = acc::detail::JsonFieldValues("[{\"name\":\"x\\u003ey\"},{\"name\":\"z\"}]", "name");
        CHECK(names.size() == 2 && names[0] == "x>y" && names[1] == "z");
    }

    fs::remove_all(dir);
    TEST_MAIN_RESULT();
}
