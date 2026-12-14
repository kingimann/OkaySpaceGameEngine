#pragma once
// `okayscript debug <file.okay> [args...]` (stage 12 of the roadmap): build the program for this machine with debug
// information and without optimization (every variable keeps a place a debugger can read), then open it in a debugger.
//   - Linux: gdb, when it is installed (PATH, or OKAYSCRIPT_DEBUGGER / --debugger), with a small Python file of pretty
//     printers for OkayScript's string, string_view, List<T> and Map<K, V> (written beside the program); the program's
//     own DWARF (.debug_line, .debug_info) gives functions, lines, variables and types. We chose gdb over a debugger of
//     our own over ptrace: gdb already reads all of our DWARF (types, location lists), steps, stops on any line, follows
//     threads and signals; a debugger of ours that did as much is a project of its own (a roadmap row of its own).
//   - Windows: the program's PDB (OkayCodegen obj/pdb.hpp) is written beside the .exe and the .exe opened in the first
//     debugger found: OKAYSCRIPT_DEBUGGER / --debugger, WinDbg (the Microsoft Store one, WinDbgX.exe), Visual Studio
//     (found with vswhere), then the classic WinDbg and cdb of the Windows SDK. With none, exact instructions.
// For a front end (the Script Editor's Debugger panel) the command has a plain interface: `--no-launch` builds and prints
// one `key value` line per fact (exe, pdb, printers, debugger, command) and starts nothing; `--mi` starts gdb with its
// machine interface (--interpreter=mi3) instead of its console. Exit codes: as `build` for a mistake (2, 64, 66, 73),
// 69 when no debugger was found (the program is still built), else the debugger's own exit code (0 with --no-launch).
// Written from the gdb manual (command-line options, "Writing a Pretty-Printer", the Python API's gdb.Value and
// gdb.Inferior.read_memory), Microsoft Learn's pages on the WinDbg and cdb command lines, devenv's /DebugExe switch and
// vswhere's options. Our own code.

#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct DebugPlan {
    std::string exe;          // the built program
    std::string pdb;          // Windows: its PDB (empty elsewhere)
    std::string printers;     // Linux: the gdb pretty printers file (empty elsewhere)
    std::string sourceDir;    // the folder of the source file
    std::vector<std::string> args;  // the program's arguments
    std::string debugger;     // a debugger asked for (--debugger, else OKAYSCRIPT_DEBUGGER); empty: look for one
    bool noLaunch = false;
    bool mi = false;
};

// The file names a debug build uses for `input` (a source path) when no -o is given: <name>-debug (Linux) or
// <name>-debug.exe (Windows), beside the source.
std::string DebugOutputFor(const std::string& input);

// Write the gdb printers file (Linux) and start the debugger, or print the plan (noLaunch). Returns the exit code.
int LaunchDebugger(DebugPlan& plan);

// The gdb pretty printers for OkayScript's types, as Python source (also used by the tests).
const char* GdbPrinters();

// One argument quoted for a Windows command line (_spawnv joins its arguments into one), by CommandLineToArgvW's rules
// as Microsoft Learn documents them: the argument in quotes, backslashes before a quote doubled, a quote escaped.
std::string QuoteWindowsArgument(const std::string& argument);

// An absolute path for `path` (the current folder in front of a relative one).
std::string AbsolutePath(const std::string& path);

}  // namespace native
}  // namespace okayscript
