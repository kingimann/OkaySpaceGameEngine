// `okayscript debug` (Debug.hpp). Our own code.
#include "Debug.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>   // _getcwd
#include <process.h>  // _spawnv
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace okayscript {
namespace native {

const char* GdbPrinters() {
    return R"PY(# OkayScript pretty printers for gdb, written by `okayscript debug` (okayscript/native/src/Debug.cpp).
# Written from the gdb manual ("Writing a Pretty-Printer", "Values From Inferior", "Lazy Strings"). Our own code.
# string and string_view print as text, List<T> as its items, Map<K, V> as its keys and values.
import gdb

LIMIT = 200  # at most this many items of a List or a Map (gdb's `set print elements` also limits them)


def _text(ptr, length):
    n = int(length)
    if n <= 0 or int(ptr) == 0:
        return '""'
    return ptr.lazy_string(encoding="utf-8", length=min(n, 4096))


class OkayText:
    """string_view {data, length} and string {bytes, count, room}"""

    def __init__(self, val, data, length):
        self.val = val
        self.data = data
        self.length = length

    def to_string(self):
        return _text(self.val[self.data], self.val[self.length])

    def display_hint(self):
        return "string"


class OkayList:
    """List<T> {items, count, room}"""

    def __init__(self, val):
        self.val = val

    def to_string(self):
        return "%s, %d items" % (self.val.type.strip_typedefs().tag, int(self.val["count"]))

    def children(self):
        items = self.val["items"]
        for i in range(min(int(self.val["count"]), LIMIT)):
            yield ("[%d]" % i, (items + i).dereference())

    def display_hint(self):
        return "array"


class OkayMap:
    """Map<K, V> {state, keys, vals, count, used, room}: slot i is in use when state[i] is 1"""

    def __init__(self, val):
        self.val = val

    def to_string(self):
        return "%s, %d items" % (self.val.type.strip_typedefs().tag, int(self.val["count"]))

    def children(self):
        state, keys, vals = self.val["state"], self.val["keys"], self.val["vals"]
        shown = 0
        for i in range(int(self.val["room"])):
            if shown >= LIMIT:
                break
            if int(state[i]) != 1:
                continue
            yield ("key%d" % shown, (keys + i).dereference())
            yield ("value%d" % shown, (vals + i).dereference())
            shown += 1

    def display_hint(self):
        return "map"


def okayscript_lookup(val):
    t = val.type.strip_typedefs()
    if t.code != gdb.TYPE_CODE_STRUCT:
        return None
    name = t.tag or t.name or ""
    if name == "string_view":
        return OkayText(val, "data", "length")
    if name == "string":
        return OkayText(val, "bytes", "count")
    if name.startswith("List<"):
        return OkayList(val)
    if name.startswith("Map<"):
        return OkayMap(val)
    return None


gdb.pretty_printers.append(okayscript_lookup)
gdb.execute("set print pretty off")
gdb.write("okayscript debug: OkayScript printers loaded (string, string_view, List, Map).\n"
          "  break <file.okay>:<line>   run   next   step   continue   info args   info locals   print <name>   bt   quit\n")
)PY";
}

std::string QuoteWindowsArgument(const std::string& q) {
    std::string out = "\"";  // dup-allow: the native compiler is built alone, without the engine's shared/
    std::size_t slashes = 0;
    for (char c : q) {
        if (c == '\\') {
            ++slashes;
            continue;
        }
        if (c == '"') out.append(slashes * 2 + 1, '\\');
        else out.append(slashes, '\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, '\\');
    out += '"';
    return out;
}

std::string AbsolutePath(const std::string& path) {
    if (path.empty()) return path;
#ifdef _WIN32
    if (path[0] == '\\' || path[0] == '/' || (path.size() > 1 && path[1] == ':')) return path;
    char buf[4096];
    if (!_getcwd(buf, sizeof buf)) return path;
    std::string dir = buf;
    if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') dir += '\\';
    std::string p = path;
    while (p.compare(0, 2, ".\\") == 0 || p.compare(0, 2, "./") == 0) p = p.substr(2);
    return dir + p;
#else
    if (path[0] == '/') return path;
    char buf[4096];
    if (!getcwd(buf, sizeof buf)) return path;
    std::string dir = buf;
    if (dir.back() != '/') dir += '/';
    std::string p = path;
    while (p.compare(0, 2, "./") == 0) p = p.substr(2);
    return dir + p;
#endif
}

std::string DebugOutputFor(const std::string& input) {
    std::string out = input;
    if (out.size() > 5 && out.compare(out.size() - 5, 5, ".okay") == 0) out.resize(out.size() - 5);
    out += "-debug";
#ifdef _WIN32
    out += ".exe";
#endif
    return out;
}

namespace {

[[maybe_unused]] bool IsFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return static_cast<bool>(f);
}

// A program on PATH (with `.exe` on Windows), or empty.
std::string OnPath(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return "";
#ifdef _WIN32
    const char sep = ';';
    const std::string slash = "\\";
    const std::string file = name + ".exe";
#else
    const char sep = ':';
    const std::string slash = "/";
    const std::string& file = name;
#endif
    std::string all = path;
    std::size_t at = 0;
    while (at <= all.size()) {
        std::size_t end = all.find(sep, at);
        if (end == std::string::npos) end = all.size();
        std::string dir = all.substr(at, end - at);
        at = end + 1;
        if (dir.empty()) continue;
        std::string candidate = dir + slash + file;
#ifdef _WIN32
        if (IsFile(candidate)) return candidate;
#else
        if (access(candidate.c_str(), X_OK) == 0) return candidate;
#endif
    }
    return "";
}

// A command line for printing: each part quoted when it has a space.
std::string Shown(const std::vector<std::string>& argv) {
    std::string s;
    for (const std::string& a : argv) {
        if (!s.empty()) s += ' ';
        if (a.find(' ') != std::string::npos || a.empty()) s += '"' + a + '"';
        else s += a;
    }
    return s;
}

// The base name of a path without its extension, lower case ("WinDbgX.exe" -> "windbgx").
[[maybe_unused]] std::string Kind(const std::string& path) {
    std::size_t slash = path.find_last_of("/\\");
    std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
    std::size_t dot = base.rfind('.');
    if (dot != std::string::npos) base.resize(dot);
    for (char& c : base)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return base;
}

void PrintPlan(const DebugPlan& plan, const std::string& debugger, const std::vector<std::string>& argv) {
    std::cout << "exe " << plan.exe << "\n";
    if (!plan.pdb.empty()) std::cout << "pdb " << plan.pdb << "\n";
    if (!plan.printers.empty()) std::cout << "printers " << plan.printers << "\n";
    std::cout << "debugger " << (debugger.empty() ? std::string("none") : debugger) << "\n";
    if (!argv.empty()) std::cout << "command " << Shown(argv) << "\n";
}

#ifdef _WIN32

std::string Env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

// Visual Studio's devenv.exe, through vswhere (installed with every Visual Studio since 2017).
std::string FindDevenv() {
    std::string pf = Env("ProgramFiles(x86)");
    if (pf.empty()) pf = "C:\\Program Files (x86)";
    const std::string vswhere = pf + "\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    if (!IsFile(vswhere)) return "";
    std::string cmd = "\"\"" + vswhere + "\" -latest -property productPath\"";
    FILE* p = _popen(cmd.c_str(), "r");
    if (!p) return "";
    char line[1024];
    std::string out;
    if (std::fgets(line, sizeof line, p)) out = line;
    _pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return !out.empty() && IsFile(out) ? out : "";
}

std::string FindWindowsDebugger() {
    const std::string local = Env("LOCALAPPDATA");
    if (!local.empty() && IsFile(local + "\\Microsoft\\WindowsApps\\WinDbgX.exe"))
        return local + "\\Microsoft\\WindowsApps\\WinDbgX.exe";
    std::string found = OnPath("WinDbgX");
    if (!found.empty()) return found;
    found = FindDevenv();
    if (!found.empty()) return found;
    std::string pf = Env("ProgramFiles(x86)");
    if (pf.empty()) pf = "C:\\Program Files (x86)";
    for (const char* name : {"windbg.exe", "cdb.exe"}) {
        const std::string p = pf + "\\Windows Kits\\10\\Debuggers\\x64\\" + name;
        if (IsFile(p)) return p;
    }
    found = OnPath("windbg");
    if (!found.empty()) return found;
    return OnPath("cdb");
}

std::string Folder(const std::string& path) {
    std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

// The command line for a debugger: WinDbg and cdb get the symbol and source folders and stop at main; Visual Studio
// gets /DebugExe (it opens the program ready to start: F5, F10, F11).
std::vector<std::string> WindowsCommand(const std::string& debugger, const DebugPlan& plan) {
    std::vector<std::string> argv{debugger};
    const std::string kind = Kind(debugger);
    if (kind == "devenv") {
        argv.push_back("/DebugExe");
    } else if (kind == "windbgx" || kind == "windbg" || kind == "cdb") {
        argv.push_back("-y");
        argv.push_back(Folder(plan.exe));
        argv.push_back("-srcpath");
        argv.push_back(plan.sourceDir);
        argv.push_back("-c");
        argv.push_back("bu main; g");
    }
    argv.push_back(plan.exe);
    for (const std::string& a : plan.args) argv.push_back(a);
    return argv;
}

void WindowsInstructions(const DebugPlan& plan) {
    std::cerr << "okayscript debug: no debugger found. The program and its debug information are ready:\n"
              << "  " << plan.exe << "\n  " << plan.pdb << "\n"
              << "To debug it, install one of these and run `okayscript debug` again:\n"
              << "  - WinDbg: `winget install Microsoft.WinDbg` (or WinDbg from the Microsoft Store)\n"
              << "  - Visual Studio Community, with \"Desktop development with C++\"\n"
              << "Or open it yourself:\n"
              << "  - WinDbg: File > Start debugging > Launch executable, pick " << plan.exe << "\n"
              << "    then type `bu main` and `g`; the .pdb beside the .exe is found by itself.\n"
              << "  - Visual Studio: File > Open > Project/Solution, pick " << plan.exe << ", then F10 or F11 to step\n"
              << "    (or a breakpoint in the .okay file and F5).\n"
              << "Set OKAYSCRIPT_DEBUGGER to a debugger's full path to choose one.\n";
}

int Launch(DebugPlan& plan) {
    std::string debugger = plan.debugger;
    if (debugger.empty()) debugger = Env("OKAYSCRIPT_DEBUGGER");
    if (debugger.empty()) debugger = FindWindowsDebugger();
    std::vector<std::string> argv;
    if (!debugger.empty()) argv = WindowsCommand(debugger, plan);
    if (plan.noLaunch) {
        PrintPlan(plan, debugger, argv);
        return 0;
    }
    if (debugger.empty()) {
        WindowsInstructions(plan);
        return 69;
    }
    std::cerr << "okayscript debug: " << Shown(argv) << "\n";
    // _spawnv joins the arguments into one command line: each is quoted (QuoteWindowsArgument).
    std::vector<std::string> quoted;
    for (const std::string& q : argv) quoted.push_back(QuoteWindowsArgument(q));
    std::vector<const char*> args;
    for (const std::string& q : quoted) args.push_back(q.c_str());
    args.push_back(nullptr);
    std::cout.flush();
    // cdb works in this console and is waited for; the window debuggers are left running
    const bool console = Kind(debugger) == "cdb";
    intptr_t rc = _spawnv(console ? _P_WAIT : _P_NOWAIT, debugger.c_str(), args.data());
    if (rc == -1) {
        std::cerr << "okayscript debug: can't start " << debugger << "\n";
        return 70;
    }
    return console ? static_cast<int>(rc) : 0;
}

#else

int Launch(DebugPlan& plan) {
    std::string debugger = plan.debugger;
    if (debugger.empty())
        if (const char* e = std::getenv("OKAYSCRIPT_DEBUGGER")) debugger = e;
    if (debugger.empty()) debugger = OnPath("gdb");
    std::vector<std::string> argv;
    if (!debugger.empty()) {
        argv = {debugger, "-q"};
        if (plan.mi) argv.push_back("--interpreter=mi3");
        argv.push_back("-x");
        argv.push_back(plan.printers);
        argv.push_back("--directory=" + plan.sourceDir);
        argv.push_back("--args");
        argv.push_back(plan.exe);
        for (const std::string& a : plan.args) argv.push_back(a);
    }
    if (plan.noLaunch) {
        PrintPlan(plan, debugger, argv);
        return 0;
    }
    if (debugger.empty()) {
        std::cerr << "okayscript debug: gdb is not installed. The program, with its debug information, is ready:\n"
                  << "  " << plan.exe << "\n"
                  << "Install gdb (Debian, Ubuntu: `sudo apt install gdb`; Fedora: `sudo dnf install gdb`) and run\n"
                  << "`okayscript debug` again, or start it yourself: gdb -x " << plan.printers << " --args " << plan.exe
                  << "\nSet OKAYSCRIPT_DEBUGGER to a gdb's full path to choose one.\n";
        return 69;
    }
    std::vector<char*> args;
    for (std::string& a : argv) args.push_back(&a[0]);
    args.push_back(nullptr);
    std::cout.flush();
    pid_t pid = fork();
    if (pid == 0) {
        execv(debugger.c_str(), args.data());
        _exit(127);
    }
    if (pid < 0) {
        std::cerr << "okayscript debug: can't start " << debugger << "\n";
        return 70;
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        if (WEXITSTATUS(status) == 127) std::cerr << "okayscript debug: can't start " << debugger << "\n";
        return WEXITSTATUS(status);
    }
    return 70;
}

#endif

}  // namespace

int LaunchDebugger(DebugPlan& plan) {
#ifndef _WIN32
    // the printers beside the program: `<exe>.printers.py` (not `<exe>-gdb.py`, which gdb would also try to load by
    // itself and refuse, with a warning, outside its safe path)
    plan.printers = plan.exe + ".printers.py";
    std::ofstream out(plan.printers);
    out << GdbPrinters();
    out.close();
    if (!out) {
        std::cerr << "okayscript debug: can't write " << plan.printers << "\n";
        return 73;
    }
#endif
    return Launch(plan);
}

}  // namespace native
}  // namespace okayscript
