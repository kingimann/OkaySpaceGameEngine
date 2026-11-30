#pragma once
// Shared by the okay-winrun tests that build MinGW programs and run them (test_winrun_crt, test_winrun_gui,
// test_winrun_com): a shell command's exit status, a whole file's bytes, where the real Wine is and where okay-winrun is.
#include <climits>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

#include "check.hpp"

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

// The start every okay-winrun test shares: prints the title; without MinGW prints "skipping" and returns false;
// otherwise finds okay-winrun (a check), empties `dir` and returns true.
inline bool StartWinrunTest(Tally& tally, const char* title, const std::string& dir, std::string& runner) {
    std::printf("%s\n", title);
    if (Shell("command -v x86_64-w64-mingw32-gcc >/dev/null") != 0) {
        std::printf("skipping: MinGW is not installed\n");
        return false;
    }
    runner = OwnRunnerPath();
    tally.check(!runner.empty(), __FILE__, __LINE__, "okay-winrun was built");
    Shell("rm -rf " + dir + " && mkdir -p " + dir);
    return true;
}

// Starts Xvfb (with GLX) on a display number nobody uses (no X lock file), waits for its socket, and returns ":N".
// Its process id goes to dir/xvfb.pid for StopXvfb.
inline std::string StartXvfb(const std::string& dir, const std::string& geometry) {
    int display = 91;
    while (display < 120 && access(("/tmp/.X" + std::to_string(display) + "-lock").c_str(), F_OK) == 0) ++display;
    const std::string disp = ":" + std::to_string(display);
    Shell("Xvfb " + disp + " -screen 0 " + geometry + " +extension GLX +render >" + dir + "/xvfb.log 2>&1 & echo $! >" + dir + "/xvfb.pid");
    for (int i = 0; i < 50 && access(("/tmp/.X11-unix/X" + std::to_string(display)).c_str(), F_OK) != 0; ++i) usleep(100000);
    return disp;
}
inline void StopXvfb(const std::string& dir) { Shell("kill $(cat " + dir + "/xvfb.pid) 2>/dev/null"); }

}  // namespace okayms_test
