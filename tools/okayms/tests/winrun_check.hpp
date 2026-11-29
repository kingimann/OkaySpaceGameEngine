#pragma once
// Shared by the okay-winrun tests that build MinGW programs and run them (test_winrun_crt, test_winrun_gui,
// test_winrun_com): a shell command's exit status, a whole file's bytes, where the real Wine is and where okay-winrun is.
#include <climits>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>

namespace okayms_test {

// The command's exit status, or -1 when it could not run or ended by a signal.
inline int Shell(const std::string& cmd) {
    const int rc = std::system(cmd.c_str());
    if (rc == -1 || !WIFEXITED(rc)) return -1;
    return WEXITSTATUS(rc);
}

inline std::string Slurp(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The real Wine, never okay-winrun itself (OKAYMS_RUNNER=own puts okay-winrun first on PATH under the name "wine").
// Empty when Wine is not installed.
inline std::string FindWine() {
    for (const char* c : {"/usr/lib/wine/wine64", "/usr/lib/x86_64-linux-gnu/wine/wine64", "/usr/bin/wine64"}) {
        if (Shell(std::string("test -x ") + c) == 0) return c;
    }
    return "";
}

// The absolute path of the okay-winrun this suite built (build/okay-winrun), or empty when it is missing.
inline std::string OwnRunnerPath() {
    char real[PATH_MAX];
    return realpath("build/okay-winrun", real) ? std::string(real) : std::string();
}

}  // namespace okayms_test
