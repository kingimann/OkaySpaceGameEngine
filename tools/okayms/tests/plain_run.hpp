// Shared by the earlier okay-ms language tests (test_bits.cpp to test_round20.cpp; the later ones use
// program_check.hpp, which builds on this file): run a shell command, write a built program to disk, run it under
// Wine, and the two "build it with okay-ms, run it, then build the same text with MinGW g++ and compare" loops those
// tests used. Each test file had its own word-for-word copy of these until dedup round 2 (2026-12-05); only the
// printed label and the /tmp folder differed, which are now parameters. One copy for every test
// (docs/engine/shared_code.md).
#pragma once

#include "check.hpp"
#include "okayms/compile.hpp"
#include "okayms/file_io.hpp"
#include "okayms/link.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <vector>

namespace okayms_test {

// The exit code of a shell command (-1 when it did not exit normally).
inline int run_shell(const std::string& cmd) {
    const int rc = std::system(cmd.c_str());
    if (rc == -1 || !WIFEXITED(rc)) return -1;
    return WEXITSTATUS(rc);
}

inline bool write_bytes(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::string error;
    return okayms::write_file(path, bytes, &error);
}

// A Windows program's exit code under Wine, every output thrown away (the earlier tests' runner; program_check.hpp's
// wine_exit also leaves TMPDIR out and reports a failing program's stderr).
inline int wine_exit_quiet(const std::string& exe) {
    return run_shell("WINEDEBUG=-all WINEPREFIX=$HOME/.okayms-wine timeout 60 wine " + exe + " >/dev/null 2>&1");
}

// Build `source` once (no optimisation) with okay-ms, link it, run it under Wine: the exit code must be `want`. When
// MinGW g++ exists, the same text plus "int main() { return entry(); }" built by g++ must exit with the same code.
// `label` is printed ("<label> program <name>"); the files go to `dir`. `object_out` gets the compiled object.
inline void run_both_plain(Tally& tally, const char* label, const std::string& dir, const std::string& name,
                           const std::string& source, int want, okayms::ObjectFile* object_out = nullptr) {
    std::printf("%s program %s\n", label, name.c_str());
    okayms::CompileInput in;
    in.source = source;
    const auto compiled = okayms::compile_c(in);
    CHECK(tally, compiled.ok());
    if (!compiled.ok()) {
        std::fprintf(stderr, "  %s\n", compiled.error.c_str());
        return;
    }
    if (object_out != nullptr) *object_out = compiled.value.object;
    const auto linked = okayms::link_executable({compiled.value.object}, {});
    CHECK(tally, linked.ok());
    if (!linked.ok()) {
        std::fprintf(stderr, "  %s\n", linked.error.c_str());
        return;
    }
    run_shell("mkdir -p " + dir);
    const std::string ok_exe = dir + "/" + name + "-ok.exe";
    CHECK(tally, write_bytes(ok_exe, linked.value));
    const int code = wine_exit_quiet(ok_exe);
    CHECK(tally, code == want);
    if (code != want) std::fprintf(stderr, "  okay exit %d, wanted %d\n", code, want);
    if (run_shell("command -v x86_64-w64-mingw32-g++ >/dev/null") != 0) {
        std::printf("skipping g++ comparison: MinGW g++ is not installed\n");
        return;
    }
    const std::string src = dir + "/" + name + ".cpp";
    {
        std::ofstream out(src.c_str());
        out << source << "\nint main() { return entry(); }\n";
    }
    const std::string gpp_exe = dir + "/" + name + "-gpp.exe";
    const int built = run_shell("x86_64-w64-mingw32-g++ -static -fno-exceptions -fno-rtti -o " + gpp_exe + " " + src +
                                " 2>" + dir + "/" + name + ".log");
    CHECK(tally, built == 0);
    if (built != 0) return;
    const int ref = wine_exit_quiet(gpp_exe);
    CHECK(tally, ref == code);
    if (ref != code) std::fprintf(stderr, "  g++ exit %d, okay exit %d\n", ref, code);
}

// The same at /O0, /O1 and /O2 (okay-ms's stdinc on the include path), with `checks` (the CK macro) put in front of
// the text; g++ (-w) must exit with `want` too. `object_out` gets the /O0 object.
inline void run_both_levels(Tally& tally, const char* label, const std::string& dir, const char* checks,
                            const std::string& name, const std::string& source, int want,
                            okayms::ObjectFile* object_out = nullptr) {
    std::printf("%s program %s\n", label, name.c_str());
    run_shell("mkdir -p " + dir);
    for (int level = 0; level <= 2; ++level) {
        okayms::CompileInput in;
        in.source = std::string(checks) + source;
        in.opt_level = level;
        in.optimize = level > 0;
        in.include_paths.push_back("tools/okayms/stdinc");
        in.include_paths.push_back("stdinc");
        const auto compiled = okayms::compile_c(in);
        CHECK(tally, compiled.ok());
        if (!compiled.ok()) {
            std::fprintf(stderr, "  %s /O%d: %s\n", name.c_str(), level, compiled.error.c_str());
            continue;
        }
        if (object_out != nullptr && level == 0) *object_out = compiled.value.object;
        const auto linked = okayms::link_executable({compiled.value.object}, {});
        CHECK(tally, linked.ok());
        if (!linked.ok()) {
            std::fprintf(stderr, "  %s\n", linked.error.c_str());
            continue;
        }
        const std::string ok_exe = dir + "/" + name + "-ok" + std::to_string(level) + ".exe";
        CHECK(tally, write_bytes(ok_exe, linked.value));
        const int code = wine_exit_quiet(ok_exe);
        CHECK(tally, code == want);
        if (code != want) std::fprintf(stderr, "  %s /O%d: okay exit %d, wanted %d\n", name.c_str(), level, code, want);
    }
    if (run_shell("command -v x86_64-w64-mingw32-g++ >/dev/null") != 0) {
        std::printf("skipping g++ comparison: MinGW g++ is not installed\n");
        return;
    }
    const std::string src = dir + "/" + name + ".cpp";
    {
        std::ofstream out(src.c_str());
        out << checks << "#include <cstdint>\n#include <cstddef>\n" << source << "\nint main() { return entry(); }\n";
    }
    const std::string gpp_exe = dir + "/" + name + "-gpp.exe";
    const int built = run_shell("x86_64-w64-mingw32-g++ -static -fno-exceptions -fno-rtti -w -o " + gpp_exe + " " + src +
                                " 2>" + dir + "/" + name + ".log");
    CHECK(tally, built == 0);
    if (built != 0) return;
    const int ref = wine_exit_quiet(gpp_exe);
    CHECK(tally, ref == want);
    if (ref != want) std::fprintf(stderr, "  g++ exit %d, wanted %d (the test itself is wrong)\n", ref, want);
}

}  // namespace okayms_test
