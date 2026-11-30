#pragma once
// How an APK is signed, as pure data and checks (tested on Linux).
//
// Debug builds: a debug keystore made once with the JDK's keytool (alias "androiddebugkey", the store and key password
// "android", the values Google documents for the debug certificate). Release builds: the person's own keystore file and
// alias from the project settings; the passwords are NEVER stored in the project or passed on a command line: they come
// from environment variables (OKAY_ANDROID_KEYSTORE_PASSWORD, OKAY_ANDROID_KEY_PASSWORD by default) and apksigner reads them with
// its "env:" password form (apksigner documentation, --ks-pass / --key-pass).
#include <cstdlib>
#include <string>
#include <vector>

namespace okay::android {

struct SigningConfig {
    bool release = false;
    std::string keystorePath;                               // release: the .jks / .keystore file; debug: where the debug keystore lives
    std::string keyAlias;                                   // release: the key's alias
    std::string storePassEnv = "OKAY_ANDROID_KEYSTORE_PASSWORD";   // the NAME of the environment variable, never the password
    std::string keyPassEnv = "OKAY_ANDROID_KEY_PASSWORD";          // empty = the key password is the store password
};

constexpr const char* kDebugAlias = "androiddebugkey";
constexpr const char* kDebugPassword = "android";   // the documented debug keystore password (not a secret)

/// The default debug keystore place: <home>/.okayspace/android/debug.keystore (outside every project).
inline std::string DefaultDebugKeystore(const std::string& home) {
    std::string h = home;
    while (!h.empty() && (h.back() == '/' || h.back() == '\\')) h.pop_back();
    return h + "/.okayspace/android/debug.keystore";
}

inline bool ValidEnvName(const std::string& n) {
    if (n.empty()) return false;
    for (size_t i = 0; i < n.size(); ++i) {
        const char c = n[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (i > 0 && c >= '0' && c <= '9');
        if (!ok) return false;
    }
    return true;
}

/// `getenv` stands in for std::getenv (tests pass their own). Problems in plain words; empty = ready to sign.
template <class GetEnv, class FileExists>
std::vector<std::string> CheckSigning(const SigningConfig& c, GetEnv getenv, FileExists exists) {
    std::vector<std::string> out;
    if (!c.release) return out;   // the debug keystore is made when it is missing
    if (c.keystorePath.empty()) out.push_back("release signing needs a keystore file (Build Settings > Android > Signing)");
    else if (!exists(c.keystorePath)) out.push_back("the keystore file " + c.keystorePath + " does not exist");
    if (c.keyAlias.empty()) out.push_back("release signing needs the key's alias");
    if (!ValidEnvName(c.storePassEnv)) out.push_back("the keystore password variable name \"" + c.storePassEnv + "\" is not a valid environment variable name");
    else {
        const char* v = getenv(c.storePassEnv.c_str());
        if (!v || !*v) out.push_back("set the keystore password in the environment variable " + c.storePassEnv + " (it is never saved in the project)");
    }
    if (!c.keyPassEnv.empty()) {
        if (!ValidEnvName(c.keyPassEnv)) out.push_back("the key password variable name \"" + c.keyPassEnv + "\" is not a valid environment variable name");
        else {
            const char* v = getenv(c.keyPassEnv.c_str());
            if (!v || !*v) out.push_back("set the key password in the environment variable " + c.keyPassEnv + " (or leave its name empty to use the keystore password)");
        }
    }
    return out;
}

inline std::vector<std::string> CheckSigning(const SigningConfig& c) {
    return CheckSigning(c, [](const char* n) { return std::getenv(n); }, [](const std::string& p) {
        if (FILE* f = std::fopen(p.c_str(), "rb")) { std::fclose(f); return true; }
        return false;
    });
}

} // namespace okay::android
