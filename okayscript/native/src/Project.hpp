#pragma once
// OkayScript projects and packages (docs/design/okayscript_workflow.md; wiki page Projects-and-Packages). Our own design
// and code.
//
// A project is a folder with an `okayscript.toml` (read with okay.toml's reader, StdlibData.cpp):
//   [project]  name, version (MAJOR.MINOR.PATCH), kind, main (a program file; none for a library), description
//   [build]    release, target, output, freestanding, entry   (the defaults of `okayscript build` and `run`)
//   [registry] folder                                          (where `version` dependencies come from, and `publish` goes)
//   [dependencies]  name = { path = "../lib" } | { archive = "vendor/lib-1.0.0.tar" } | { version = "^1.2" } | "^1.2"
//
// Its code is in src/; an import is found beside the importing file, then in src/, then (for `name.x`) in the package
// named `name`. Its tests are in tests/ (and src/), its benchmarks in bench/. The commands, in plain words:
//   okayscript new <template> <name>    a new project from a template (`okayscript new --list` lists them)
//   okayscript build | run | check      the project's main program (no file named), with [build]'s options
//   okayscript test | bench | doc       the project's tests, benchmarks, reference pages (build/doc)
//   okayscript add <name> --path p | --archive f | --version c   a dependency (then `fetch`)
//   okayscript remove <name>            the dependency taken out of okayscript.toml (and the lock)
//   okayscript fetch [--update]         resolve the dependencies, unpack archives, write okayscript.lock
//   okayscript pack [-o file]           the package archive (a POSIX ustar file) of a library
//   okayscript publish [--registry folder]   pack, then put it in a folder registry (a version is never replaced)
//
// The lock file `okayscript.lock` records each package's version, where it came from, and for an archive its size and
// SHA-256, from libsodium loaded while the command runs, as okay.crypto loads it (CLAUDE.md rule 18: no cryptography of
// our own). Where libsodium is not installed it records CRC-32 instead, with a warning: that catches an archive that
// changed by accident and is NOT a security check. A lock with a SHA-256 is only ever checked with SHA-256. The hosted
// registry (our own Supabase storage, rule 19b) waits on the owner's go-ahead; registries are folders today.
#include <functional>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// What the project commands need from the driver: the command line of `okayscript <command> ...` for a file, run as
// if typed (argv[0] is "okayscript").
struct ProjectTools {
    std::function<int(std::vector<std::string>&)> native;  // build, run, check
    std::function<int(std::vector<std::string>&)> test;    // test, bench
    std::function<int(std::vector<std::string>&)> doc;
};

// Handles `okayscript <command>` when it is a project command, or a file command inside a project (whose imports then
// see the project's packages). -1: not handled here (the caller goes on as before).
int ProjectCommand(int argc, char** argv, const ProjectTools& tools);

// The help lines of the project commands (Driver.cpp's Help).
const char* ProjectHelp();

// One file of a project template (okayscript/templates/<template>/<path>), inside the compiler; build.sh writes their
// definition (build/gen/Templates.cpp).
struct TemplateFile {
    const char* templ;  // "cli"
    const char* path;   // "src/main.okay"
    const char* text;
};
const std::vector<TemplateFile>& TemplateFiles();

}  // namespace native
}  // namespace okayscript
