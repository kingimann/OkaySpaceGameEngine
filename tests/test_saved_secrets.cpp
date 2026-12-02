// Secrets that used to be saved as plain lines now live in protected per-user files (shared/SavedSecret.hpp,
// editor/BuildSecrets.hpp): the game server password of the Build Settings (was srvPassword= in the project folder) and
// the launcher's Tenor GIF key (was tenor_key= in launcher.cfg). Each: round trip, the move from the old plain line (the
// line is gone after a save), and the new file holds no plain secret. A fake protector stands in for DPAPI; every value
// here is made up.
#include "test_framework.hpp"
#include "../editor/BuildSecrets.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace fs = std::filesystem;
using namespace oked;

namespace {
// A stand-in for DPAPI: a prefix and every byte flipped, so the plain text never appears in what it makes.
bool FakeProtect(const std::string& in, std::string& out) { out = "FK"; for (char c : in) out.push_back((char)(c ^ 0x5A)); return true; }
bool FakeUnprotect(const std::string& in, std::string& out) {
    if (in.size() < 2 || in.compare(0, 2, "FK") != 0) return false;
    out.clear(); for (std::size_t i = 2; i < in.size(); ++i) out.push_back((char)(in[i] ^ 0x5A)); return true;
}
bool NoProtect(const std::string&, std::string&) { return false; }   // Linux / macOS: no DPAPI

// A stand-in for the iOS Keychain (PlatformSecretStore): the secret goes into a map under a fresh item name, the file gets
// only the name, and `forget` deletes the item. The Android KeyStore kind (the blob holds the ciphertext) is FakeProtect.
std::map<std::string, std::string>& FakeKeychain() { static std::map<std::string, std::string> m; return m; }
int g_nextItem = 0;
bool KeychainProtect(const std::string& in, std::string& out) {
    out = "kc1:item" + std::to_string(++g_nextItem);
    FakeKeychain()[out] = in;
    return true;
}
bool KeychainUnprotect(const std::string& in, std::string& out) {
    auto it = FakeKeychain().find(in);
    if (it == FakeKeychain().end()) return false;
    out = it->second;
    return true;
}
void KeychainForget(const std::string& blob) { FakeKeychain().erase(blob); }

std::string BytesOnDisk(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
template <std::size_t N> void Put(char (&dst)[N], const char* s) { std::snprintf(dst, N, "%s", s); }
} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / ("okay_saved_secrets_" + okay::account::detail::RandomHex(6));
    std::error_code ec;
    fs::create_directories(root, ec);
    const std::string kPass = "made-up-pass=1|x";        // '=' and '|' must survive the line format
    const std::string kPass2 = "another-made-up-pw";
    const std::string kTenor = "MADEUPTENORKEY0123456789";

    {
        RUN_SUITE("project key: stable, one per folder");
        const std::string a = ProjectSecretKey("/games/My Game");
        CHECK(a.size() == 32);
        CHECK(a == ProjectSecretKey("/games/My Game"));
        CHECK(a == ProjectSecretKey("/games/My Game/"));             // a trailing separator is the same folder
        CHECK(a == ProjectSecretKey("/games/./My Game"));            // so is a "." step
        CHECK(a == ProjectSecretKey("/games/x/../My Game"));
        CHECK(a != ProjectSecretKey("/games/Other Game"));
        // Recorded once: the key must not change between versions, or saved passwords would be lost.
#if !defined(_WIN32)
        CHECK(a == okay::account::detail::Sha256Hex("/games/My Game").substr(0, 32));
#endif
        CHECK(BuildSecretsFile("", "/games/My Game").empty() && BuildSecretsFile("/cfg", "").empty());
        CHECK(fs::path(BuildSecretsFile("/cfg", "/games/My Game")) == fs::path("/cfg") / "project_secrets" / (a + ".txt"));
    }

    {
        RUN_SUITE("project files no longer hold the server password");
        BuildProfile p; p.name = "Release"; Put(p.settings.srvPassword, kPass.c_str()); Put(p.settings.srvName, "Arena");
        const std::string prof = WriteBuildProfiles({p});
        CHECK(prof.find("srvPassword") == std::string::npos && prof.find(kPass) == std::string::npos);
        CHECK(prof.find("srvName=Arena") != std::string::npos);    // the other server settings are still there
        const std::string live = WriteBuildLive(p, "Release");
        CHECK(live.find("srvPassword") == std::string::npos && live.find(kPass) == std::string::npos);
        // An older file's line is still read (that is what gets moved).
        const auto old = ParseBuildProfiles("@profile Old\nsrvPassword=made-up-old\n");
        CHECK(old.size() == 1 && std::string(old[0].settings.srvPassword) == "made-up-old");
    }

    {
        RUN_SUITE("server passwords: round trip through the secret file");
        const fs::path cfg = root / "cfg1", proj = root / "projA";
        fs::create_directories(proj, ec);
        const std::string file = BuildSecretsFile(cfg.string(), proj.string());
        std::vector<BuildProfile> profiles(2);
        profiles[0].name = "Dev"; profiles[1].name = "Release";
        Put(profiles[1].settings.srvPassword, kPass.c_str());
        BuildSettings live; Put(live.srvPassword, kPass2.c_str());
        const std::string text = BuildSecretsText(proj.string(), profiles, live);
        CHECK(SaveBuildSecrets(file, text, &FakeProtect));
        const std::string onDisk = BytesOnDisk(file);
        CHECK(okay::account::detail::IsProtectedText(onDisk));
        CHECK(onDisk.find(kPass) == std::string::npos && onDisk.find(kPass2) == std::string::npos);   // no plain secret
        // Read back into fresh settings (as the project files give them now: no passwords).
        std::vector<BuildProfile> back(2); back[0].name = "Dev"; back[1].name = "Release";
        BuildSettings liveBack;
        const BuildSecretsLoad r = LoadBuildSecrets(file, proj.string(), back, liveBack, &FakeProtect, &FakeUnprotect);
        CHECK(!r.profilesHadPlain && !r.liveHadPlain && !r.migrated);
        CHECK(std::string(back[1].settings.srvPassword) == kPass && back[0].settings.srvPassword[0] == 0);
        CHECK(std::string(liveBack.srvPassword) == kPass2);
        // No password anywhere: the file is removed.
        CHECK(BuildSecretsText(proj.string(), std::vector<BuildProfile>(1), BuildSettings{}).empty());
        CHECK(SaveBuildSecrets(file, "", &FakeProtect) && !fs::exists(file));
        // Without DPAPI (Linux, macOS) the file is plain text but owner-only.
        CHECK(SaveBuildSecrets(file, text, &NoProtect));
#if !defined(_WIN32)
        const fs::perms pm = fs::status(file).permissions();
        CHECK((pm & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
    }

    {
        RUN_SUITE("server passwords: moved out of an older project's files");
        const fs::path cfg = root / "cfg2", proj = root / "projB";
        fs::create_directories(proj, ec);
        const std::string file = BuildSecretsFile(cfg.string(), proj.string());
        // What an older editor wrote.
        const std::string oldProfiles = "# OkaySpace build profiles\n@profile Release\nsrvName=Arena\nsrvPassword=" + EscapeProfileValue(kPass) + "\nsrvAuth=1\n";
        const std::string oldLive = "# OkaySpace build settings as last left in the dialog\n@profile live\nsrvPassword=" + EscapeProfileValue(kPass2) + "\nselected=Release\n";
        std::vector<BuildProfile> profiles = ParseBuildProfiles(oldProfiles);
        BuildProfile live; std::string sel;
        CHECK(ParseBuildLive(oldLive, live, sel));
        const BuildSecretsLoad r = LoadBuildSecrets(file, proj.string(), profiles, live.settings, &FakeProtect, &FakeUnprotect);
        CHECK(r.profilesHadPlain && r.liveHadPlain && r.migrated);
        CHECK(std::string(profiles[0].settings.srvPassword) == kPass && std::string(live.settings.srvPassword) == kPass2);   // still there for exports
        const std::string onDisk = BytesOnDisk(file);
        CHECK(okay::account::detail::IsProtectedText(onDisk) && onDisk.find(kPass) == std::string::npos && onDisk.find(kPass2) == std::string::npos);
        // The editor then rewrites the project files: the old lines are gone.
        const std::string newProfiles = WriteBuildProfiles(profiles), newLive = WriteBuildLive(live, sel);
        CHECK(newProfiles.find("srvPassword") == std::string::npos && newProfiles.find(kPass) == std::string::npos);
        CHECK(newLive.find("srvPassword") == std::string::npos && newLive.find(kPass2) == std::string::npos);
        CHECK(newProfiles.find("srvName=Arena") != std::string::npos && newProfiles.find("srvAuth=1") != std::string::npos);
        // Next start: the passwords come back from the secret file alone.
        std::vector<BuildProfile> again = ParseBuildProfiles(newProfiles);
        BuildProfile live2; CHECK(ParseBuildLive(newLive, live2, sel));
        const BuildSecretsLoad r2 = LoadBuildSecrets(file, proj.string(), again, live2.settings, &FakeProtect, &FakeUnprotect);
        CHECK(!r2.migrated && std::string(again[0].settings.srvPassword) == kPass && std::string(live2.settings.srvPassword) == kPass2);
        // A secret file that cannot be saved (no folder known): not migrated, so the caller keeps the project files as they are.
        std::vector<BuildProfile> p3 = ParseBuildProfiles(oldProfiles); BuildSettings l3;
        const BuildSecretsLoad r3 = LoadBuildSecrets("", proj.string(), p3, l3, &FakeProtect, &FakeUnprotect);
        CHECK(r3.profilesHadPlain && !r3.migrated && std::string(p3[0].settings.srvPassword) == kPass);
    }

    {
        RUN_SUITE("Tenor key: round trip and the move out of launcher.cfg");
        const fs::path cfg = root / "launchercfg";
        const fs::path file = okaysecret::TenorKeyFile(cfg);
        CHECK(file == cfg / "tenor_key.txt");
        CHECK(okaysecret::SaveSecret(file, kTenor, &FakeProtect));
        CHECK(okaysecret::LoadSecret(file, &FakeUnprotect) == kTenor);
        const std::string onDisk = BytesOnDisk(file);
        CHECK(okay::account::detail::IsProtectedText(onDisk) && onDisk.find(kTenor) == std::string::npos);
        CHECK(okaysecret::SaveSecret(file, "", &FakeProtect) && !fs::exists(file));   // "Remove key"
        // An older launcher.cfg with the key as a plain line.
        const std::string oldCfg = "accent=2\r\ntenor_key=" + kTenor + "\r\ntheme=1\ntenor_keyboard=1\n";
        std::string key;
        CHECK(okaysecret::LoadOrMigrateSecret(file, kTenor, key, &FakeProtect, &FakeUnprotect));   // the line may go
        CHECK(key == kTenor && okaysecret::LoadSecret(file, &FakeUnprotect) == kTenor);
        CHECK(BytesOnDisk(file).find(kTenor) == std::string::npos);
        const std::string newCfg = okaysecret::DropKeyLines(oldCfg, "tenor_key");
        CHECK(newCfg.find("tenor_key=") == std::string::npos && newCfg.find(kTenor) == std::string::npos);
        CHECK(newCfg.find("accent=2") != std::string::npos && newCfg.find("theme=1") != std::string::npos && newCfg.find("tenor_keyboard=1") != std::string::npos);
        // Next start: no line, the key comes from the file; nothing to drop.
        CHECK(!okaysecret::LoadOrMigrateSecret(file, "", key, &FakeProtect, &FakeUnprotect) && key == kTenor);
        // The file wins over a stale line (and the stale line may still go).
        CHECK(okaysecret::LoadOrMigrateSecret(file, "made-up-stale", key, &FakeProtect, &FakeUnprotect) && key == kTenor);
        // A file that cannot be written: the old line is kept, so the key is not lost.
        const fs::path blocked = root / "blocker";
        { std::ofstream(blocked) << "x"; }   // a file where the folder should be
        CHECK(!okaysecret::LoadOrMigrateSecret(blocked / "tenor_key.txt", kTenor, key, &FakeProtect, &FakeUnprotect) && key == kTenor);
        // A protected file of another user (cannot be opened) reads as no key.
        { std::ofstream(file, std::ios::binary | std::ios::trunc) << okay::account::detail::kProtectedMarker << "\n0011\n"; }
        CHECK(okaysecret::LoadSecret(file, &FakeUnprotect).empty());
    }

    {
        RUN_SUITE("a phone's secure store (PlatformSecretStore): the default protection while installed, desktop unchanged after");
        namespace ad = okay::account::detail;
        const fs::path file = root / "phone" / "session.txt";
        fs::create_directories(file.parent_path(), ec);
        const std::string kSession = "made-up-user\nmade-up-token\nmade-up-refresh\n";
        // Desktop (no store): Linux keeps owner-only plain text, as before.
        CHECK(ad::ActivePlatformSecretStore() == nullptr);
        CHECK(ad::WriteSecretFile(file, kSession));
#if !defined(_WIN32)
        CHECK(BytesOnDisk(file) == kSession);
#endif
        // The Android kind: the blob carries the ciphertext; nothing kept outside the file, so nothing to forget.
        static const ad::PlatformSecretStore androidLike{&FakeProtect, &FakeUnprotect, nullptr, "test-keystore"};
        ad::SetPlatformSecretStore(&androidLike);
        CHECK(ad::WriteSecretFile(file, kSession));
        std::string back;
        CHECK(ad::IsProtectedText(BytesOnDisk(file)) && BytesOnDisk(file).find("made-up-token") == std::string::npos);
        CHECK(ad::ReadSecretFile(file, back) && back == kSession);
        // The iOS kind: the secret lives in the store, the file names the item; a new save drops the old item.
        static const ad::PlatformSecretStore iosLike{&KeychainProtect, &KeychainUnprotect, &KeychainForget, "test-keychain"};
        ad::SetPlatformSecretStore(&iosLike);
        FakeKeychain().clear();
        CHECK(ad::WriteSecretFile(file, kSession));
        CHECK(FakeKeychain().size() == 1 && BytesOnDisk(file).find("made-up-token") == std::string::npos);
        CHECK(ad::ReadSecretFile(file, back) && back == kSession);
        CHECK(ad::WriteSecretFile(file, "made-up-user\nnewer-token\nr\n"));
        CHECK(FakeKeychain().size() == 1);   // the old item is gone
        CHECK(ad::ReadSecretFile(file, back) && back == "made-up-user\nnewer-token\nr\n");
        // A save that cannot be written drops the item it just made and keeps the old one.
        const fs::path blocked = root / "phone-blocker";
        { std::ofstream(blocked) << "x"; }
        CHECK(!ad::WriteSecretFile(blocked / "session.txt", "x"));
        CHECK(FakeKeychain().size() == 1);
        // Signing out removes the file and the item.
        CHECK(ad::RemoveSecretFile(file) && !fs::exists(file) && FakeKeychain().empty());
        // SaveSecret("") (Remove key) does the same; a fake protector passed in by hand never touches the store.
        CHECK(okaysecret::SaveSecret(file, "made-up-key") && FakeKeychain().size() == 1);
        CHECK(okaysecret::LoadSecret(file) == "made-up-key");
        CHECK(okaysecret::SaveSecret(file, "") && !fs::exists(file) && FakeKeychain().empty());
        CHECK(ad::WriteSecretFile(file, "by-hand", &FakeProtect) && FakeKeychain().empty());
        CHECK(ad::ReadSecretFile(file, back, &FakeUnprotect) && back == "by-hand");
        // A file whose item is gone (another phone, a wiped Keychain) reads as signed out.
        CHECK(ad::WriteSecretFile(file, kSession));
        FakeKeychain().clear();
        CHECK(!ad::ReadSecretFile(file, back));
        // Taken out again: the desktop behaviour is back.
        ad::SetPlatformSecretStore(nullptr);
        CHECK(ad::WriteSecretFile(file, kSession));
#if !defined(_WIN32)
        CHECK(BytesOnDisk(file) == kSession);
#endif
        // A store with a missing function is refused (never half installed).
        static const ad::PlatformSecretStore broken{&FakeProtect, nullptr, nullptr, "broken"};
        ad::SetPlatformSecretStore(&broken);
        CHECK(ad::ActivePlatformSecretStore() == nullptr);
    }

    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
