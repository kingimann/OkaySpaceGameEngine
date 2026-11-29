#pragma once
// Shared by the okay-winrun tests that build MinGW programs and run them (test_winrun_crt, test_winrun_gui): a shell
// command's exit status and a whole file's bytes.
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

}  // namespace okayms_test
