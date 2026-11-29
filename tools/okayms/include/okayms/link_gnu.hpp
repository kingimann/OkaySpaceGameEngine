#pragma once

// OkayLink's GNU-ld-style command line (round 2). MinGW's g++ driver runs "collect2" (and that runs GNU ld) with a
// command line of ld's options; okay-link takes the same command line when it runs as `ld`, `collect2` or
// `x86_64-w64-mingw32-ld` (by its program name), or with `-flavor gnu` first. Written from the GNU ld manual
// ("Command Line Options", "Options Specific to i386 PE Targets", and "ld and WIN32 (cygwin/mingw)" for the library
// search order) and from the command lines `x86_64-w64-mingw32-g++ -v` shows; our own code. Options that change
// nothing in what OkayLink writes are accepted; every other option is a clear error.

#include "okayms/link.hpp"
#include "okayms/result.hpp"

#include <string>
#include <vector>

namespace okayms {

// One input of the command line, in order: an object, an archive (found by -l or named), or a .def file.
struct GnuInput {
    std::string path;
    bool whole_archive = false;  // inside --whole-archive ... --no-whole-archive: every member is linked
};

struct GnuLinkPlan {
    LinkOptions options;  // defaults as GNU ld's for PE+ (subsystem 5.2, OS 4.0, 2 MiB stack, ...)
    std::vector<GnuInput> inputs;
    std::string out_path = "a.exe";
    std::string map_path;
    std::string def_path;
    std::string implib_path;  // --out-implib
    bool verbose = false;
    bool print_version = false;  // -v / --version
    bool print_help = false;
    std::vector<std::string> notes;  // what was accepted and ignored, for --verbose
};

// GNU's response files (@file): the words of the file replace the argument. Blanks separate words; single or double
// quotes group a word; a backslash takes the next character as it is. A file that cannot be read leaves "@file" as an
// ordinary argument, as GNU's tools do. Nested response files are read too (up to a depth, so a loop ends).
std::vector<std::string> expand_gnu_response_files(const std::vector<std::string>& args);

// Parses ld's command line (without the program name). Libraries named by -l are looked for in the -L folders in
// GNU ld's order for Windows targets: with -Bdynamic libNAME.dll.a, NAME.dll.a, libNAME.a, NAME.lib; with -Bstatic
// libNAME.a, NAME.lib. -l:FILE looks for FILE itself. A library or option that cannot be used is an error.
Result<GnuLinkPlan> parse_gnu_link_args(const std::vector<std::string>& args);

// True when okay-link was started under a name that means "GNU ld's command line": ld, collect2, *-ld, ld.okay
// (with or without .exe).
bool gnu_program_name(const std::string& argv0);

}  // namespace okayms
