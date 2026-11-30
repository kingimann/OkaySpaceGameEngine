#pragma once
// The game server passwords of a project's Build Settings (BuildSettings::srvPassword, Build Settings > Server), kept
// per user and per project in the editor's config folder, never in the project folder: project folders are shared and
// committed, so a password must not live there.
//
//   <editor config folder>/project_secrets/<hash of the project path>.txt
//
// The file is saved with WriteSecretFile (shared/SavedSecret.hpp, AccountDetail.hpp): DPAPI current-user protection on
// Windows, owner-only mode 0600 on Linux and macOS. Inside (once unprotected) it is a few plain lines:
//     # OkaySpace build passwords
//     project=<the project folder, so a person can tell the files apart>
//     live=<the Build Settings dialog's password, escaped like the profile files>
//     profile <name>=<that profile's password>
// Only non-empty passwords are written; with none the file is removed.
//
// Older projects kept "srvPassword=" in build_profiles.cfg and build_live.cfg. ProjectState.hpp still reads that line,
// but no longer writes it; LoadBuildSecrets moves what it read into the secret file, and the editor then rewrites the
// project files without it. Written for this engine from its own profile line format; no other code followed.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include "ProjectState.hpp"
#include "../shared/SavedSecret.hpp"

namespace oked {

namespace bsfs = std::filesystem;

/// A stable key for a project folder: the first 32 hex digits of the SHA-256 of its absolute, normalised path ('/'
/// separators, no trailing separator; lower case on Windows, whose paths ignore case). The same folder always gives the
/// same key, however it is spelled ("C:\Games\A\", "c:/games/a"). A moved or renamed project gets a new key, so its
/// passwords have to be typed again.
inline std::string ProjectSecretKey(const std::string& projectDir) {
    std::error_code ec;
    bsfs::path p = bsfs::absolute(bsfs::path(projectDir), ec);
    if (ec) p = bsfs::path(projectDir);
    std::string s = p.lexically_normal().generic_string();
#if defined(_WIN32)
    std::replace(s.begin(), s.end(), '\\', '/');
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
#endif
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return okay::account::detail::Sha256Hex(s).substr(0, 32);
}

/// The secret file for `projectDir` inside the editor's per-user folder `configDir`. "" when either is unknown.
inline std::string BuildSecretsFile(const std::string& configDir, const std::string& projectDir) {
    if (configDir.empty() || projectDir.empty()) return std::string();
    return (bsfs::path(configDir) / "project_secrets" / (ProjectSecretKey(projectDir) + ".txt")).string();
}

/// The secret file's text for these profiles and the dialog's settings. "" when no password is set anywhere.
inline std::string BuildSecretsText(const std::string& projectDir, const std::vector<BuildProfile>& profiles, const BuildSettings& live) {
    std::ostringstream o;
    bool any = false;
    if (live.srvPassword[0]) { o << "live=" << EscapeProfileValue(live.srvPassword) << "\n"; any = true; }
    for (const BuildProfile& p : profiles) {
        if (!p.settings.srvPassword[0]) continue;
        o << "profile " << SanitizeProfileName(p.name) << "=" << EscapeProfileValue(p.settings.srvPassword) << "\n";
        any = true;
    }
    if (!any) return std::string();
    return "# OkaySpace build passwords\nproject=" + SanitizeProfileName(projectDir) + "\n" + o.str();
}

/// Put the passwords in `text` (a secret file's contents) into the profiles and the dialog's settings. A password in the
/// file replaces the one there; a profile or the dialog the file does not name keeps its own.
inline void ApplyBuildSecrets(const std::string& text, std::vector<BuildProfile>& profiles, BuildSettings& live) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = UnescapeProfileValue(line.substr(eq + 1));
        if (k == "live") std::snprintf(live.srvPassword, sizeof(live.srvPassword), "%s", v.c_str());
        else if (k.rfind("profile ", 0) == 0) {
            const std::string name = k.substr(8);
            for (BuildProfile& p : profiles)
                if (p.name == name) std::snprintf(p.settings.srvPassword, sizeof(p.settings.srvPassword), "%s", v.c_str());
        }
    }
}

/// Save the passwords to `file`, protected (an empty `text` removes the file). False when it could not be saved.
inline bool SaveBuildSecrets(const std::string& file, const std::string& text,
                             okaysecret::ProtectFn protect = &okay::account::detail::OsProtect) {
    if (file.empty()) return false;
    return okaysecret::SaveSecret(file, text, protect);
}

/// What LoadBuildSecrets found.
struct BuildSecretsLoad {
    bool profilesHadPlain = false;   // build_profiles.cfg still had a password: rewrite it (the line is not written any more)
    bool liveHadPlain = false;       // build_live.cfg still had one
    bool migrated = false;           // those passwords are now safe in the secret file, so the project files may be rewritten
};

/// After the project files are read: note any password they still held (an older editor wrote it), put in the ones from
/// the secret file, and, when the project files held some, save everything to the secret file. Only when that save
/// worked is `migrated` set, and only then should the caller rewrite the project files (which drops the old lines), so a
/// password is never lost.
inline BuildSecretsLoad LoadBuildSecrets(const std::string& file, const std::string& projectDir,
                                         std::vector<BuildProfile>& profiles, BuildSettings& live,
                                         okaysecret::ProtectFn protect = &okay::account::detail::OsProtect,
                                         okaysecret::ProtectFn unprotect = &okay::account::detail::OsUnprotect) {
    BuildSecretsLoad r;
    r.liveHadPlain = live.srvPassword[0] != 0;
    for (const BuildProfile& p : profiles) if (p.settings.srvPassword[0]) r.profilesHadPlain = true;
    if (file.empty()) return r;
    ApplyBuildSecrets(okaysecret::LoadSecret(file, unprotect), profiles, live);
    if (r.profilesHadPlain || r.liveHadPlain)
        r.migrated = SaveBuildSecrets(file, BuildSecretsText(projectDir, profiles, live), protect);
    return r;
}

} // namespace oked
