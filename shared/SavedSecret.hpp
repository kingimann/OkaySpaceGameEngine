#pragma once
// One secret setting kept in its own protected file in the per-user config folder, instead of as a plain line in a
// settings file (launcher.cfg) or a project file. The file is written and read with the saved sign-in's helpers
// (okay::account::detail::WriteSecretFile / ReadSecretFile, AccountDetail.hpp): DPAPI current-user protection on
// Windows, owner-only mode 0600 on Linux and macOS. Nothing here is a cipher of our own.
//
// Used by the launcher for the Tenor GIF key (tenor_key.txt) and by the editor for the game server passwords
// (editor/BuildSecrets.hpp). Written for this engine from the settings files' own line format; no other code followed.
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>
#include "okay/Platform/Account/AccountDetail.hpp"

namespace okaysecret {

namespace fs = std::filesystem;
using okay::account::detail::ProtectFn;

/// `text` without its "key=..." lines (any value, either line ending). Every other line is kept as it was, each ending
/// in "\n". Used to take an old plain secret out of a settings file once it has moved to its own file.
inline std::string DropKeyLines(const std::string& text, const std::string& key) {
    std::istringstream in(text);
    std::string line, out;
    const std::string prefix = key + "=";
    while (std::getline(in, line)) {
        std::string bare = line;
        while (!bare.empty() && (bare.back() == '\r' || bare.back() == '\n')) bare.pop_back();
        if (bare.compare(0, prefix.size(), prefix) == 0) continue;
        out += line;
        out += "\n";
    }
    return out;
}

/// Save `value` to `file`, protected. An empty value removes the file (nothing to keep). False when it could not be saved.
inline bool SaveSecret(const fs::path& file, const std::string& value, ProtectFn protect = &okay::account::detail::OsProtect) {
    if (value.empty()) return okay::account::detail::RemoveSecretFile(file);   // (and the phone's Keychain item, on iOS)
    return okay::account::detail::WriteSecretFile(file, value, protect);
}

/// The secret saved in `file` ("" when there is none, or it cannot be opened: another Windows user's, a damaged one).
inline std::string LoadSecret(const fs::path& file, ProtectFn unprotect = &okay::account::detail::OsUnprotect) {
    std::string v;
    if (!okay::account::detail::ReadSecretFile(file, v, unprotect)) return std::string();
    return v;
}

/// Load a secret that older versions kept as a plain line (`oldPlain`, "" when the line was not there).
/// The secret file wins when it holds a value; otherwise the old plain value is used and saved to the file.
/// Returns true when the old line can now be dropped from its settings file: there was one, and the secret is safe in
/// the protected file (it was already there, or saving it worked). False keeps the old line, so nothing is lost.
inline bool LoadOrMigrateSecret(const fs::path& file, const std::string& oldPlain, std::string& value,
                                ProtectFn protect = &okay::account::detail::OsProtect,
                                ProtectFn unprotect = &okay::account::detail::OsUnprotect) {
    const std::string saved = LoadSecret(file, unprotect);
    if (!saved.empty()) { value = saved; return !oldPlain.empty(); }
    value = oldPlain;
    if (oldPlain.empty()) return false;
    return SaveSecret(file, oldPlain, protect);
}

// ---- the launcher's Tenor GIF key ----
/// Where the launcher keeps the Tenor key: tenor_key.txt in the per-user config folder (%APPDATA%\OkaySpace on Windows,
/// the folder session.txt is in). launcher.cfg sits beside the program, so it is shared by every user of the install.
inline fs::path TenorKeyFile(const fs::path& configDir) { return configDir / "tenor_key.txt"; }

} // namespace okaysecret
