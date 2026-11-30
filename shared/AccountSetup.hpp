#pragma once
// Which account server a program talks to, read the same way by the launcher and OkayConsole so both see the same sign-in
// (the session file under okay::account::DefaultConfigDir is one for both): an environment variable, else a one-line file
// beside the program, else the value built in. Moved out of launcher/main.cpp (2026-11-30). Std only.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace okayaccountsetup {

/// The value of `env`, else the first line of `file` in `dir`, without a trailing newline or spaces; "" when neither.
inline std::string FromEnvOrFile(const std::filesystem::path& dir, const char* env, const char* file) {
    std::string v;
    if (const char* e = std::getenv(env)) v = e;
    if (v.empty()) {
        std::ifstream f(dir / file);
        if (f) std::getline(f, v);
    }
    while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' ')) v.pop_back();
    return v;
}

}  // namespace okayaccountsetup
