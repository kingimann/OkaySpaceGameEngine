#pragma once
// Publishing Manager: the two secrets it keeps, each in its own OS-protected file through the engine's one secret store
// (shared/SavedSecret.hpp: DPAPI current-user protection on Windows, owner-only 0600 files elsewhere). Their files live in
// <config>/publishing/secrets/, apart from the player's sign-in and other launcher secrets, and only the Publishing Manager
// reads them. They never go into products.json, a log, the audit detail or chat (CLAUDE.md rules 15 and 24f).
// Header-only; our own code. No <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"
#include "SavedSecret.hpp"

#include <string>

namespace okaypub {

enum class SecretKind {
    SteamWebApiKey,       ///< the Steamworks publisher Web API key
    SteamBuildPassword,   ///< the Steam build account's password (only when the admin chooses to keep it)
};

inline const char* SecretFileName(SecretKind k) {
    return k == SecretKind::SteamWebApiKey ? "steam_publisher_key.secret" : "steam_build_password.secret";
}
inline fs::path SecretFile(const fs::path& configDir, SecretKind k) { return PublishingDir(configDir) / "secrets" / SecretFileName(k); }

/// Save (an empty value removes it). False when it could not be saved.
inline bool SaveSecret(const fs::path& configDir, SecretKind k, const std::string& value,
                       okaysecret::ProtectFn protect = &okay::account::detail::OsProtect) {
    return okaysecret::SaveSecret(SecretFile(configDir, k), value, protect);
}
/// "" when none is saved or it cannot be opened (another Windows user's).
inline std::string LoadSecret(const fs::path& configDir, SecretKind k, okaysecret::ProtectFn unprotect = &okay::account::detail::OsUnprotect) {
    return okaysecret::LoadSecret(SecretFile(configDir, k), unprotect);
}
inline bool HasSecret(const fs::path& configDir, SecretKind k) {
    std::error_code ec;
    return fs::is_regular_file(SecretFile(configDir, k), ec);
}
inline bool ForgetSecret(const fs::path& configDir, SecretKind k) { return SaveSecret(configDir, k, std::string()); }

}  // namespace okaypub
