// The library modules that reach outside the program, for the command line's script VM only (InstallSystemLibrary;
// the engine never installs them): `import okay.fs`, `okay.os` and `okay.os.cmdline` in `okayscript script` give the
// native library's names and answers (okayscript/okay/fs.okay, os.okay, os/cmdline.okay; LANGUAGE_COMPLETENESS U-16,
// L-5, L-6, L-19..L-25; design note 182), and a Logger's ToFile (okay.log, design note 181). A failure throws the
// native os.IoError case, so `F(x) catch v` and `catch (os.IoError e)` work as natively.
//
// The file work is the C++ standard library's <filesystem>, which the VM's file_read and friends already use; the
// path helpers (Join, Parent, Normalize, Relative ...) are text only and follow the native rules exactly, Windows' forms
// on Windows. The command-line parser follows okay.os.cmdline's documented rules (the forms it accepts, its messages,
// Usage's table); the numbers it reads are C's strtoll and strtod on the whole text, as the native ParseIntStrict and
// ParseFloatStrict are written to match. Our own code, written from those modules' rules; no code of another project.
#include "StdlibShared.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <system_error>
#include <ctime>
#ifdef _WIN32
#include <windows.h>   // Sleep (no <thread>: the MinGW release compiler's win32 threads, CLAUDE.md rule 21a)
#else
extern char** environ;
#endif

namespace okayscript {
namespace libmod {
namespace {

namespace fs = std::filesystem;

// ---- os.IoError ---------------------------------------------------------------------------------------------------
const std::vector<std::string> kIoError = {
    "NotFound", "NotAllowed", "AlreadyExists", "NotAFolder", "IsAFolder", "FolderNotEmpty", "InUse", "InvalidArgument",
    "NameTooLong", "NotOpen", "NotAProgram", "OtherDrive", "NoSpace", "OutOfMemory", "TooManyOpen", "PipeClosed",
    "DeviceFailed", "Other"};
const char* const kIoText[] = {
    "no such file or folder", "permission denied", "already there", "not a folder", "a folder", "folder not empty",
    "in use", "invalid argument", "name too long", "not an open file", "not a program that can be run",
    "on another drive or file system", "no space left", "out of memory", "too many open files",
    "the other end of the pipe is closed", "input/output error", "error"};

// The case of a Linux error number (os.ErrorFromNumber); Windows' codes as okay.os.layer turns them into those.
std::size_t CaseOf(const std::error_code& ec) {
    const int n = ec.value();
#ifdef _WIN32
    if (ec.category() == std::system_category()) {
        switch (n) {
            case 2: case 3: case 15: return 0;
            case 5: return 1;
            case 80: case 183: return 2;
            case 267: return 3;
            case 145: return 5;
            case 32: case 33: return 6;
            case 87: case 123: return 7;
            case 206: return 8;
            case 6: return 9;
            case 193: return 10;
            case 17: return 11;
            case 112: return 12;
            case 8: case 14: return 13;
            case 4: return 14;
            case 109: return 15;
            default: return 16;
        }
    }
#endif
    switch (n) {
        case 2: return 0;
        case 1: case 13: return 1;
        case 17: return 2;
        case 20: return 3;
        case 21: return 4;
        case 39: return 5;
        case 16: return 6;
        case 22: return 7;
        case 36: return 8;
        case 9: return 9;
        case 8: return 10;
        case 18: return 11;
        case 28: return 12;
        case 12: return 13;
        case 23: case 24: return 14;
        case 32: return 15;
        case 5: return 16;
        default: return 17;
    }
}
[[noreturn]] void ThrowIo(std::size_t which) { ThrowCase("IoError", kIoError, which); }
[[noreturn]] void ThrowIo(const std::error_code& ec) { ThrowIo(CaseOf(ec)); }
// A path with a 0 byte in it is InvalidArgument, as natively.
std::string PathArg(Args& a, std::size_t i) {
    std::string p = a.String(i);
    if (p.find('\0') != std::string::npos) ThrowIo(7);
    return p;
}
fs::path P(const std::string& s) { return fs::u8path(s); }

// ---- okay.fs: whole files ------------------------------------------------------------------------------------------
std::string ReadAll(const std::string& path) {
    std::error_code ec;
    const fs::path p = P(path);
    if (fs::is_directory(p, ec)) ThrowIo(4);
    if (!fs::exists(p, ec)) ThrowIo(0);
    std::ifstream f(p, std::ios::binary);
    if (!f) ThrowIo(1);
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    detail::CheckTextLength(s.size());
    return s;
}
void Put(const std::string& path, const std::string& data, bool append) {
    std::error_code ec;
    const fs::path p = P(path);
    if (fs::is_directory(p, ec)) ThrowIo(4);
    const fs::path parent = p.parent_path();
    if (!parent.empty() && !fs::exists(parent, ec)) ThrowIo(0);
    if (!parent.empty() && !fs::is_directory(parent, ec)) ThrowIo(3);
    std::ofstream f(p, append ? std::ios::binary | std::ios::app : std::ios::binary | std::ios::trunc);
    if (!f) ThrowIo(1);
    f << data;
    if (!f) ThrowIo(16);
}

// ---- okay.fs: paths, text only (fs.okay's rules) ------------------------------------------------------------------
bool OnWindows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}
bool Sep(unsigned char c) { return c == '/' || (OnWindows() && c == '\\'); }
std::string Join(const std::string& a, const std::string& b) {
    std::string out = a;
    if (!a.empty() && !Sep((unsigned char)a.back())) out += '/';
    return out + b;
}
std::size_t LastNameAt(const std::string& path, std::size_t& end) {
    end = path.size();
    while (end > 1 && Sep((unsigned char)path[end - 1])) --end;
    std::size_t at = end;
    while (at > 0 && !Sep((unsigned char)path[at - 1])) --at;
    return at;
}
std::string FileName(const std::string& path) {
    std::size_t end = 0;
    const std::size_t at = LastNameAt(path, end);
    return path.substr(at, end - at);
}
std::string Parent(const std::string& path) {
    std::size_t end = 0;
    const std::size_t at = LastNameAt(path, end);
    std::size_t k = at;
    while (k > 0 && Sep((unsigned char)path[k - 1])) --k;
    if (k == 0 && at > 0) return path.substr(0, 1);
    return path.substr(0, k);
}
std::string Extension(const std::string& path) {
    const std::string name = FileName(path);
    for (std::size_t i = name.size(); i > 1;) {
        --i;
        if (name[i] == '.') return name.substr(i);
    }
    return "";
}
// The root's length: 1 for "/" (and "\" on Windows); on Windows 2 for "C:", 3 for "C:\", and "\\server\share\".
std::size_t RootLength(const std::string& path) {
    if (path.empty()) return 0;
    if (OnWindows()) {
        const unsigned char c = (unsigned char)path[0];
        if (path.size() >= 2 && path[1] == ':' && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
            return path.size() >= 3 && Sep((unsigned char)path[2]) ? 3 : 2;
        if (path.size() >= 2 && Sep(c) && Sep((unsigned char)path[1])) {
            std::size_t at = 2;
            for (int part = 0; part < 2; ++part) {
                while (at < path.size() && !Sep((unsigned char)path[at])) ++at;
                if (at < path.size()) ++at;
            }
            return at;
        }
    }
    return Sep((unsigned char)path[0]) ? 1 : 0;
}
bool IsAbsolute(const std::string& path) {
    const std::size_t root = RootLength(path);
    if (!OnWindows()) return root == 1;
    return root >= 3 || (root == 2 && Sep((unsigned char)path[0]));
}
std::string Normalize(const std::string& path) {
    const std::size_t root = RootLength(path);
    std::string out = path.substr(0, root);
    std::vector<std::string> names;
    for (std::size_t at = root; at < path.size();) {
        std::size_t end = at;
        while (end < path.size() && !Sep((unsigned char)path[end])) ++end;
        const std::string name = path.substr(at, end - at);
        if (name == "..") {
            if (!names.empty() && names.back() != "..") names.pop_back();
            else if (root == 0) names.push_back(name);
        } else if (!name.empty() && name != ".") {
            names.push_back(name);
        }
        at = end + 1;
    }
    for (std::size_t i = 0; i < names.size(); ++i) { if (i) out += '/'; out += names[i]; }
    return out.empty() ? "." : out;
}
bool SameName(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (OnWindows()) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; }
        if (x != y) return false;
    }
    return true;
}
std::vector<std::string> Names(const std::string& s, std::size_t root) {
    std::vector<std::string> out;
    if (s == ".") return out;
    std::size_t from = root;
    while (from <= s.size()) {
        std::size_t at = s.find('/', from);
        if (at == std::string::npos) at = s.size();
        if (at > from) out.push_back(s.substr(from, at - from));
        from = at + 1;
    }
    return out;
}
std::string Relative(const std::string& base, const std::string& target) {
    const std::string b = Normalize(base), t = Normalize(target);
    const std::size_t rb = RootLength(b), rt = RootLength(t);
    if (!SameName(b.substr(0, rb), t.substr(0, rt))) return t;
    const std::vector<std::string> bn = Names(b, rb), tn = Names(t, rt);
    std::size_t same = 0;
    while (same < bn.size() && same < tn.size() && SameName(bn[same], tn[same])) ++same;
    std::string out;
    for (std::size_t i = same; i < bn.size(); ++i) {
        if (!out.empty()) out += '/';
        if (bn[i] == "..") return t;
        out += "..";
    }
    for (std::size_t i = same; i < tn.size(); ++i) { if (!out.empty()) out += '/'; out += tn[i]; }
    return out.empty() ? "." : out;
}
std::string CurrentDir() {
    std::error_code ec;
    const fs::path p = fs::current_path(ec);
    if (ec) ThrowIo(ec);
    return p.u8string();
}

// The folder for temporary files (fs.TempDir): $TMPDIR, else /tmp; on Windows the system's (GetTempPath's order).
std::string TempDir() {
#ifdef _WIN32
    std::error_code ec;
    std::string t = fs::temp_directory_path(ec).u8string();
    while (t.size() > 1 && Sep((unsigned char)t.back()) && RootLength(t) < t.size()) t.pop_back();
    return t;
#else
    const char* t = std::getenv("TMPDIR");
    return t && *t ? std::string(t) : std::string("/tmp");
#endif
}

// ---- okay.fs: what is there ------------------------------------------------------------------------------------------
constexpr const char* kInfo = "okay.fs.Info";
constexpr const char* kWalkEntry = "okay.fs.WalkEntry";
V Stat(const std::string& path) {
    std::error_code ec;
    const fs::path p = P(path);
    const fs::file_status st = fs::status(p, ec);
    if (ec || !fs::exists(st)) ThrowIo(ec ? ec : std::make_error_code(std::errc::no_such_file_or_directory));
    V o = Object(kInfo, true);
    auto& m = *o.AsMap();
    const bool dir = fs::is_directory(st);
    std::int64_t size = 0;
    if (!dir) { const auto n = fs::file_size(p, ec); size = ec ? 0 : (std::int64_t)n; }
    std::int64_t when = 0;
    const auto ft = fs::last_write_time(p, ec);
    if (!ec) {   // the file clock to the system clock, through "now" on each (C++17 has no clock_cast)
        const auto sys = std::chrono::system_clock::now() +
                         std::chrono::duration_cast<std::chrono::system_clock::duration>(ft - fs::file_time_type::clock::now());
        when = (std::int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(sys.time_since_epoch()).count();
    }
    m["size"] = Long(size);
    m["isDir"] = V{dir};
    m["modifiedNs"] = Long(when);
    return o;
}
bool Exists(const std::string& path) { std::error_code ec; return fs::exists(P(path), ec); }
bool IsDir(const std::string& path) { std::error_code ec; return fs::is_directory(P(path), ec); }
std::vector<std::string> ListDir(const std::string& path) {
    std::error_code ec;
    const fs::path p = P(path);
    if (!fs::exists(p, ec)) ThrowIo(0);
    if (!fs::is_directory(p, ec)) ThrowIo(3);
    std::vector<std::string> names;
    for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
        names.push_back(it->path().filename().u8string());
    if (ec) ThrowIo(ec);
    std::sort(names.begin(), names.end());   // by bytes, as natively
    return names;
}
V TextList(const std::vector<std::string>& xs) {
    V out = V::MakeArray();
    for (const std::string& x : xs) out.AsArray()->push_back(V{x});
    return out;
}
void MakeDir(const std::string& path) {
    std::error_code ec;
    const fs::path p = P(path);
    if (fs::exists(p, ec)) ThrowIo(2);
    const std::string parent = Parent(path);
    if (!parent.empty() && !Exists(parent)) ThrowIo(0);
    if (!parent.empty() && !IsDir(parent)) ThrowIo(3);
    if (!fs::create_directory(p, ec) || ec) ThrowIo(ec ? ec : std::make_error_code(std::errc::file_exists));
}
void MakeDirs(const std::string& path) {
    if (IsDir(path)) return;
    const std::string parent = Parent(path);
    if (!parent.empty() && parent.size() < path.size() && !IsDir(parent)) MakeDirs(parent);
    std::error_code ec;
    if (fs::create_directory(P(path), ec) && !ec) return;
    if (IsDir(path)) return;
    ThrowIo(ec ? CaseOf(ec) : (Exists(path) ? 2 : 0));
}
void Remove(const std::string& path) {
    std::error_code ec;
    const fs::path p = P(path);
    if (!fs::exists(fs::symlink_status(p, ec))) ThrowIo(0);
    if (fs::is_directory(p, ec) && !fs::is_empty(p, ec)) ThrowIo(5);
    fs::remove(p, ec);
    if (ec) ThrowIo(ec);
}
void RemoveAll(const std::string& path) {
    V info = Stat(path);
    if ((*info.AsMap())["isDir"].AsBool())
        for (const std::string& name : ListDir(path)) RemoveAll(Join(path, name));
    Remove(path);
}
void WalkInto(const std::string& folder, std::int64_t depth, V& out) {
    if (depth > 64) ThrowIo(7);
    for (const std::string& name : ListDir(folder)) {
        const std::string path = Join(folder, name);
        const bool dir = (*Stat(path).AsMap())["isDir"].AsBool();
        V e = Object(kWalkEntry, true);
        (*e.AsMap())["path"] = V{path};
        (*e.AsMap())["isDir"] = V{dir};
        (*e.AsMap())["depth"] = ULong((U64)depth);
        out.AsArray()->push_back(e);
        if (dir) WalkInto(path, depth + 1, out);
    }
}

void InstallFs(Interpreter& in) {
    ModuleBuilder m{in, "fs"};
    m.Fn("ReadAll", [](Args& a) { return V{ReadAll(PathArg(a, 0))}; }, Arity::Exactly(1));
    m.Fn("WriteAll", [](Args& a) { Put(PathArg(a, 0), a.String(1), false); return V{}; }, Arity::Exactly(2));
    m.Fn("Append", [](Args& a) { Put(PathArg(a, 0), a.String(1), true); return V{}; }, Arity::Exactly(2));
    m.Fn("Stat", [](Args& a) { return Stat(PathArg(a, 0)); }, Arity::Exactly(1));
    m.Fn("Exists", [](Args& a) { return V{Exists(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("IsDir", [](Args& a) { return V{IsDir(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("MakeDir", [](Args& a) { MakeDir(PathArg(a, 0)); return V{}; }, Arity::Exactly(1));
    m.Fn("MakeDirs", [](Args& a) { MakeDirs(PathArg(a, 0)); return V{}; }, Arity::Exactly(1));
    m.Fn("Remove", [](Args& a) { Remove(PathArg(a, 0)); return V{}; }, Arity::Exactly(1));
    m.Fn("RemoveAll", [](Args& a) { RemoveAll(PathArg(a, 0)); return V{}; }, Arity::Exactly(1));
    m.Fn("Rename", [](Args& a) {
        const std::string from = PathArg(a, 0), to = PathArg(a, 1);
        if (!Exists(from)) ThrowIo(0);
        std::error_code ec;
        fs::rename(P(from), P(to), ec);
        if (ec) ThrowIo(ec);
        return V{};
    }, Arity::Exactly(2));
    m.Fn("ListDir", [](Args& a) { return TextList(ListDir(PathArg(a, 0))); }, Arity::Exactly(1));
    m.Fn("Copy", [](Args& a) {
        const std::string from = PathArg(a, 0), to = PathArg(a, 1);
        if (IsDir(from)) ThrowIo(4);
        Put(to, ReadAll(from), false);
        return V{};
    }, Arity::Exactly(2));
    m.Fn("TempDir", [](Args&) { return V{TempDir()}; }, Arity::Exactly(0));
    m.Fn("MakeTempDir", [](Args& a) {   // prefix + 12 letters and digits in folder (TempDir() when empty)
        const std::string prefix = a.String(0), folder = a.Size() > 1 ? a.String(1) : std::string();
        const std::string base = folder.empty() ? TempDir() : folder;
        static const char* digits = "abcdefghijklmnopqrstuvwxyz0123456789";
        U64 x = (U64)std::chrono::steady_clock::now().time_since_epoch().count() ^
                ((U64)std::chrono::system_clock::now().time_since_epoch().count() << 1) ^ (U64)(std::uintptr_t)&a;
        for (int attempt = 0; attempt < 100; ++attempt) {
            std::string name = prefix;
            for (int i = 0; i < 12; ++i) {
                x ^= x << 13; x ^= x >> 7; x ^= x << 17;   // xorshift64: a fresh name each try
                name += digits[x % 36];
            }
            const std::string path = Join(base, name);
            if (Exists(path)) continue;
            MakeDir(path);
            return V{path};
        }
        ThrowIo(2);
    }, Arity::Between(1, 2));
    m.Fn("Walk", [](Args& a) {
        const std::string root = PathArg(a, 0);
        if (!(*Stat(root).AsMap())["isDir"].AsBool()) ThrowIo(3);
        V out = V::MakeArray();
        WalkInto(root, 1, out);
        return out;
    }, Arity::Exactly(1));
    m.Fn("IsSeparator", [](Args& a) { return V{Sep((unsigned char)IntArg(a, 0))}; }, Arity::Exactly(1));
    m.Fn("Join", [](Args& a) { return V{Join(a.String(0), a.String(1))}; }, Arity::Exactly(2));
    m.Fn("FileName", [](Args& a) { return V{FileName(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("Parent", [](Args& a) { return V{Parent(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("Extension", [](Args& a) { return V{Extension(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("IsAbsolute", [](Args& a) { return V{IsAbsolute(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("Normalize", [](Args& a) { return V{Normalize(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("Relative", [](Args& a) { return V{Relative(a.String(0), a.String(1))}; }, Arity::Exactly(2));
    m.Fn("Absolute", [](Args& a) {
        const std::string path = a.String(0);
        if (IsAbsolute(path)) return V{Normalize(path)};
        const std::string here = CurrentDir();
        if (OnWindows() && !path.empty() && Sep((unsigned char)path[0]))
            return V{Normalize(here.substr(0, RootLength(here)) + path.substr(1))};
        return V{Normalize(Join(here, path))};
    }, Arity::Exactly(1));
}

// ---- okay.os ------------------------------------------------------------------------------------------------------------
void InstallOs(Interpreter& in) {
    ModuleBuilder m{in, "os"};
    m.Const("IoError", EnumConst("IoError", kIoError));
    Interpreter* self = &in;
    // Args(): [0] the program (the script file, as `okayscript script` was given it), then each argument
    m.Fn("Args", [self](Args&) {
        V out = V::MakeArray();
        out.AsArray()->push_back(self->HasGlobal("__program") ? self->GetGlobal("__program") : V{std::string()});
        if (self->HasGlobal("args")) if (auto xs = self->GetGlobal("args").AsArray()) for (const V& x : *xs) out.AsArray()->push_back(x);
        return out;
    }, Arity::Exactly(0));
    m.Fn("Env", [](Args& a) {
        V out = RefIn(a, 1);
        const std::string name = a.String(0);
        const char* v = name.find('\0') == std::string::npos ? std::getenv(name.c_str()) : nullptr;
        return RefReturn(a, V{v != nullptr}, {{1, v ? V{out.AsString() + v} : out}});
    }, Arity::Exactly(2));
    m.Fn("MonotonicNs", [](Args&) {
        return Long((std::int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }, Arity::Exactly(0));
    m.Fn("UnixTimeNs", [](Args&) {
        return Long((std::int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    }, Arity::Exactly(0));
    // the rest of the native okay.os's process functions (design note 219)
    m.Fn("SleepMs", [](Args& a) {
        const std::int64_t ms = IntArg(a, 0);
        if (ms <= 0) return V{};
#ifdef _WIN32
        Sleep((DWORD)(ms > 0x7FFFFFFF ? 0x7FFFFFFF : ms));
#else
        struct timespec t;
        t.tv_sec = (time_t)(ms / 1000);
        t.tv_nsec = (long)(ms % 1000) * 1000000L;
        while (nanosleep(&t, &t) != 0 && errno == EINTR) {}
#endif
        return V{};
    }, Arity::Exactly(1));
    m.Fn("SetEnv", [](Args& a) {
        const std::string name = a.String(0), value = a.String(1);
        if (name.empty() || name.find('=') != std::string::npos || name.find('\0') != std::string::npos ||
            value.find('\0') != std::string::npos)
            ThrowIo(7);   // InvalidInput, as natively
#ifdef _WIN32
        if (_putenv_s(name.c_str(), value.c_str()) != 0) ThrowIo(17);
#else
        if (setenv(name.c_str(), value.c_str(), 1) != 0) ThrowIo(std::error_code(errno, std::generic_category()));
#endif
        return V{};
    }, Arity::Exactly(2));
    m.Fn("UnsetEnv", [](Args& a) {
        const std::string name = a.String(0);
        if (name.empty() || name.find('=') != std::string::npos || name.find('\0') != std::string::npos) ThrowIo(7);
#ifdef _WIN32
        if (_putenv_s(name.c_str(), "") != 0) ThrowIo(17);
#else
        if (unsetenv(name.c_str()) != 0) ThrowIo(std::error_code(errno, std::generic_category()));
#endif
        return V{};
    }, Arity::Exactly(1));
    m.Fn("EnvList", [](Args&) {   // "NAME=value", in the system's order; Windows' hidden "=C:" entries left out
        std::vector<std::string> out;
#ifdef _WIN32
        for (char** e = _environ; e && *e; ++e) if (**e != '=') out.push_back(*e);
#else
        for (char** e = environ; e && *e; ++e) out.push_back(*e);
#endif
        return TextList(out);
    }, Arity::Exactly(0));
    m.Fn("Exit", [](Args& a) -> V {   // the process ends with the code's low eight bits, as natively
        throw ExitRequest{(int)(IntArg(a, 0) & 0xFF)};
    }, Arity::Exactly(1));
    m.Fn("CurrentDir", [](Args&) { return V{CurrentDir()}; }, Arity::Exactly(0));
    m.Fn("SetCurrentDir", [](Args& a) {
        const std::string p = PathArg(a, 0);
        if (!Exists(p)) ThrowIo(0);
        if (!IsDir(p)) ThrowIo(3);
        std::error_code ec;
        fs::current_path(P(p), ec);
        if (ec) ThrowIo(ec);
        return V{};
    }, Arity::Exactly(1));
    m.Fn("ErrorText", [](Args& a) {
        std::size_t which = 17;
        if (auto e = a[0].AsMap()) {
            auto n = e->find("name");
            if (n != e->end()) for (std::size_t i = 0; i < kIoError.size(); ++i) if (kIoError[i] == n->second.AsString()) which = i;
        } else if (a[0].IsNumber()) {
            const std::int64_t k = IntArg(a, 0);
            if (k >= 0 && k < (std::int64_t)kIoError.size()) which = (std::size_t)k;
        }
        return V{std::string(kIoText[which])};
    }, Arity::Exactly(1));
}

// ---- okay.os.cmdline ----------------------------------------------------------------------------------------------------
bool Blank(unsigned char c) { return c == ' ' || c == '\t'; }
V Split(const std::string& line) {
    V out = V::MakeArray();
    auto& xs = *out.AsArray();
    std::size_t i = 0;
    const std::size_t n = line.size();
    std::string first;
    if (n > 0 && line[0] == '"') {
        for (i = 1; i < n && line[i] != '"'; ++i) first += line[i];
        if (i < n) ++i;
    } else {
        for (; i < n && !Blank((unsigned char)line[i]); ++i) first += line[i];
    }
    xs.push_back(V{first});
    for (;;) {
        while (i < n && Blank((unsigned char)line[i])) ++i;
        if (i >= n) break;
        std::string arg;
        bool quoted = false;
        while (i < n) {
            const char c = line[i];
            if (c == '\\') {
                std::size_t slashes = 0;
                while (i < n && line[i] == '\\') { ++slashes; ++i; }
                if (i < n && line[i] == '"') {
                    arg.append(slashes / 2, '\\');
                    if (slashes % 2 == 1) { arg += '"'; ++i; }
                } else {
                    arg.append(slashes, '\\');
                }
                continue;
            }
            if (c == '"') {
                if (quoted && i + 1 < n && line[i + 1] == '"') { arg += '"'; i += 2; continue; }
                quoted = !quoted;
                ++i;
                continue;
            }
            if (!quoted && Blank((unsigned char)c)) break;
            arg += c;
            ++i;
        }
        xs.push_back(V{arg});
    }
    return out;
}
void AppendArgument(std::string& line, const std::string& arg) {
    bool plain = !arg.empty();
    for (char c : arg) if (c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '"') plain = false;
    if (plain) { line += arg; return; }
    line += '"';
    for (std::size_t i = 0; i < arg.size();) {
        std::size_t slashes = 0;
        while (i < arg.size() && arg[i] == '\\') { ++slashes; ++i; }
        if (i == arg.size()) { line.append(slashes * 2, '\\'); break; }
        if (arg[i] == '"') { line.append(slashes * 2 + 1, '\\'); line += '"'; }
        else { line.append(slashes, '\\'); line += arg[i]; }
        ++i;
    }
    line += '"';
}
std::string JoinLine(const std::string& program, const ValueList& args) {
    bool blank = program.empty();
    for (char c : program) if (Blank((unsigned char)c)) blank = true;
    std::string line = blank ? "\"" + program + "\"" : program;
    for (const V& a : args) { line += ' '; AppendArgument(line, a.AsString()); }
    return line;
}
// strtoll(s, &end, 10) over the whole text, within a long (ParseIntStrict)
bool IntStrict(const std::string& s, std::int64_t& v) {
    if (s.empty() || s.find('\0') != std::string::npos) return false;
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13))) ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    const std::size_t start = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    if (i == start || i != s.size()) return false;
    errno = 0;
    const long long r = std::strtoll(s.c_str(), nullptr, 10);
    if (errno == ERANGE) return false;
    v = (std::int64_t)r;
    return true;
}
// strtod over the whole text: decimal, hexadecimal with a 'p' exponent, "inf"/"infinity"; NaN refused; an overflow to
// an infinity, a nonzero text that rounded to zero and any subnormal result refused (ParseFloatStrict's InRange)
bool FloatStrict(const std::string& s, double& v) {
    if (s.empty() || s.find('\0') != std::string::npos) return false;
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13))) ++i;
    std::size_t j = i;
    if (j < s.size() && (s[j] == '+' || s[j] == '-')) ++j;
    std::string low;
    for (std::size_t k = j; k < s.size(); ++k) low += (char)(s[k] >= 'A' && s[k] <= 'Z' ? s[k] + 32 : s[k]);
    if (low == "inf" || low == "infinity") { v = s[i] == '-' ? -HUGE_VAL : HUGE_VAL; return true; }
    if (low.compare(0, 3, "nan") == 0) return false;
    char* end = nullptr;
    errno = 0;
    const double d = std::strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size()) return false;
    if (std::isinf(d)) return false;
    if (d != 0.0 && std::fabs(d) < 2.2250738585072014e-308) return false;
    if (d == 0.0) {   // zero: only from a text whose digits are all zero
        bool nonzero = false, hex = low.size() > 1 && low[0] == '0' && low[1] == 'x';
        for (std::size_t k = hex ? 2 : 0; k < low.size(); ++k) {
            const char c = low[k];
            if (c == 'e' && !hex) break;
            if (c == 'p' && hex) break;
            if ((c >= '1' && c <= '9') || (hex && c >= 'a' && c <= 'f')) nonzero = true;
        }
        if (nonzero) return false;
    }
    v = d;
    return true;
}

constexpr const char* kCommandLine = "okay.os.cmdline.CommandLine";
// The parser's state is in the object: options (a list of maps name, short, kind, valueName, help, def), seen (name,
// value), positionals, error, allowUnknown.
struct Cmd {
    Value::MapRef m;
    ValueList& Options() { return *(*m)["options"].AsArray(); }
    ValueList& Seen() { return *(*m)["seen"].AsArray(); }
    static std::string F(const V& o, const char* k) { return (*o.AsMap())[k].AsString(); }
    static std::int64_t N(const V& o, const char* k) { return FieldInt(o.AsMap(), k); }
    std::int64_t FindLong(const std::string& n) {
        for (std::size_t k = 0; k < Options().size(); ++k) if (F(Options()[k], "name") == n) return (std::int64_t)k;
        return -1;
    }
    std::int64_t FindShort(unsigned char c) {
        for (std::size_t k = 0; k < Options().size(); ++k) if (N(Options()[k], "short") == c) return (std::int64_t)k;
        return -1;
    }
    bool Fail(const std::string& why) { (*m)["error"] = V{why}; return false; }
    void Note(const std::string& name, const std::string& value) {
        V s = V::MakeMap();
        (*s.AsMap())["name"] = V{name};
        (*s.AsMap())["value"] = V{value};
        Seen().push_back(s);
    }
    bool Take(std::int64_t o, bool hasInline, const std::string& inl, const ValueList& args, std::size_t& i, std::string& out) {
        if (hasInline) { out = inl; return true; }
        const V& opt = Options()[(std::size_t)o];
        if (N(opt, "kind") == 1) {
            if (i + 1 >= args.size()) {
                std::string why = "--" + F(opt, "name") + " needs a value";
                if (!F(opt, "valueName").empty()) why += " (" + F(opt, "valueName") + ")";
                return Fail(why);
            }
            out = args[++i].AsString();
            return true;
        }
        if (i + 1 < args.size() && !(args[i + 1].AsString().size() > 1 && args[i + 1].AsString()[0] == '-')) out = args[++i].AsString();
        else out.clear();
        return true;
    }
    bool Parse(const ValueList& args) {
        (*m)["seen"] = V::MakeArray();
        (*m)["positionals"] = V::MakeArray();
        (*m)["error"] = V{std::string()};
        auto& pos = *(*m)["positionals"].AsArray();
        bool only = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const std::string a = args[i].AsString();
            if (only || a.size() < 2 || a[0] != '-') { pos.push_back(V{a}); continue; }
            if (a == "--") { only = true; continue; }
            if (a[1] == '-') {   // dup-allow: okay.os.cmdline's rules, as the engine's okay::CommandLine has them; okayscript_lang may not include the engine
                std::string name = a.substr(2), val;
                bool hasInline = false;
                const std::size_t eq = name.find('=');
                if (eq != std::string::npos) { val = name.substr(eq + 1); name = name.substr(0, eq); hasInline = true; }
                const std::int64_t opt = FindLong(name);
                if (opt < 0) {
                    if (!(*m)["allowUnknown"].AsBool()) return Fail("unknown option --" + name);
                    Note(name, hasInline ? val : "true");
                    continue;
                }
                if (N(Options()[(std::size_t)opt], "kind") == 0) {
                    if (hasInline && val.empty()) return Fail("--" + name + " does not take a value");
                    Note(name, hasInline ? val : "true");
                    continue;
                }
                std::string got;
                if (!Take(opt, hasInline, val, args, i, got)) return false;
                Note(name, got);
            } else {
                for (std::size_t k = 1; k < a.size(); ++k) {
                    const unsigned char c = (unsigned char)a[k];
                    const std::int64_t opt = FindShort(c);
                    if (opt < 0) return Fail(std::string("unknown option -") + (char)c);
                    const std::string optName = F(Options()[(std::size_t)opt], "name");
                    if (N(Options()[(std::size_t)opt], "kind") == 0) { Note(optName, "true"); continue; }
                    std::string val;
                    if (k + 1 < a.size()) {
                        std::size_t from = k + 1;
                        if (a[from] == '=') ++from;
                        val = a.substr(from);
                    } else if (!Take(opt, false, "", args, i, val)) {
                        return false;
                    }
                    Note(optName, val);
                    break;
                }
            }
        }
        return true;
    }
    bool Has(const std::string& name) {
        for (const V& s : Seen()) if (F(s, "name") == name) return true;
        return false;
    }
    std::string Default(const std::string& name) {
        const std::int64_t o = FindLong(name);
        return o >= 0 ? F(Options()[(std::size_t)o], "def") : std::string();
    }
    std::string Get(const std::string& name, const std::string& def) {
        for (std::size_t k = Seen().size(); k > 0; --k) if (F(Seen()[k - 1], "name") == name) return F(Seen()[k - 1], "value");
        const std::string d = Default(name);
        return d.empty() ? def : d;
    }
};
Cmd CmdOf(Args& a) { return Cmd{Self(a, kCommandLine)}; }
// "%f" of a float, as the native AppendFixed(x, 6) writes it
std::string Fixed6(double x) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", x);
    return buf;
}

void InstallCmdline(Interpreter& in) {
    ModuleBuilder m{in, "os.cmdline"};
    m.Const("FLAG", Int(0));
    m.Const("VALUE", Int(1));
    m.Const("OPTIONAL_VALUE", Int(2));
    m.Fn("Split", [](Args& a) { return Split(a.String(0)); }, Arity::Exactly(1));
    m.Fn("Join", [](Args& a) { return V{JoinLine(a.String(0), *a.List(1))}; }, Arity::Exactly(2));
    m.Fn("AppendArgument", [](Args& a) {
        std::string line = RefIn(a, 0).AsString();
        AppendArgument(line, a.String(1));
        return RefReturn(a, V{}, {{0, V{line}}});
    }, Arity::Exactly(2));
    m.Fn("ParseIntStrict", [](Args& a) {
        V out = RefIn(a, 1);
        std::int64_t v = 0;
        const bool ok = IntStrict(a.String(0), v);
        return RefReturn(a, V{ok}, {{1, ok ? Long(v) : out}});
    }, Arity::Exactly(2));
    m.Fn("ParseFloatStrict", [](Args& a) {
        V out = RefIn(a, 1);
        double v = 0;
        const bool ok = FloatStrict(a.String(0), v);
        return RefReturn(a, V{ok}, {{1, ok ? Real(v, false) : out}});
    }, Arity::Exactly(2));
    m.Fn("CommandLine", [](Args&) {
        V o = Object(kCommandLine);
        auto& mp = *o.AsMap();
        mp["options"] = V::MakeArray();
        mp["seen"] = V::MakeArray();
        mp["positionals"] = V::MakeArray();
        mp["error"] = V{std::string()};
        mp["allowUnknown"] = V{false};
        return o;
    }, Arity::Exactly(0));
    const std::string T = kCommandLine;
    auto add = [](Args& a, int kind, const std::string& valueName, const std::string& help, const std::string& def) {
        Cmd c = CmdOf(a);
        V o = V::MakeMap();
        auto& mp = *o.AsMap();
        mp["name"] = V{a.String(1)};
        mp["short"] = Int(0);
        mp["kind"] = Int(kind);
        mp["valueName"] = V{valueName};
        mp["help"] = V{help};
        mp["def"] = V{def};
        c.Options().push_back(o);
        return V{};
    };
    auto opt = [](Args& a, std::size_t i) { return i < a.Size() ? a.String(i) : std::string(); };
    m.Method(T, "Flag", [add, opt](Args& a) { return add(a, 0, "", opt(a, 2), ""); }, Arity::Between(2, 3));
    m.Method(T, "Value", [add, opt](Args& a) { return add(a, 1, a.String(2), opt(a, 3), opt(a, 4)); }, Arity::Between(3, 5));
    m.Method(T, "OptionalValue", [add, opt](Args& a) { return add(a, 2, a.String(2), opt(a, 3), ""); }, Arity::Between(3, 4));
    m.Method(T, "Short", [](Args& a) {
        Cmd c = CmdOf(a);
        if (!c.Options().empty()) (*c.Options().back().AsMap())["short"] = Int((unsigned char)IntArg(a, 1));
        return V{};
    }, Arity::Exactly(2));
    m.Method(T, "AllowUnknown", [](Args& a) { (*Self(a, kCommandLine))["allowUnknown"] = V{a.Size() < 2 || a.Bool(1)}; return V{}; }, Arity::Between(1, 2));
    m.Method(T, "Parse", [](Args& a) { Cmd c = CmdOf(a); ValueList args = *a.List(1); return V{c.Parse(args)}; }, Arity::Exactly(2));
    m.Method(T, "Error", [](Args& a) { return (*Self(a, kCommandLine))["error"]; }, Arity::Exactly(1));
    m.Method(T, "Positionals", [](Args& a) {
        V out = V::MakeArray();
        *out.AsArray() = *(*Self(a, kCommandLine))["positionals"].AsArray();
        return out;
    }, Arity::Exactly(1));
    m.Method(T, "Has", [](Args& a) { Cmd c = CmdOf(a); return V{c.Has(a.String(1))}; }, Arity::Exactly(2));
    m.Method(T, "Get", [opt](Args& a) { Cmd c = CmdOf(a); return V{c.Get(a.String(1), opt(a, 2))}; }, Arity::Between(2, 3));
    m.Method(T, "GetAll", [](Args& a) {
        Cmd c = CmdOf(a);
        V out = V::MakeArray();
        for (const V& s : c.Seen()) if (Cmd::F(s, "name") == a.String(1)) out.AsArray()->push_back(V{Cmd::F(s, "value")});
        return out;
    }, Arity::Exactly(2));
    m.Method(T, "GetInt", [](Args& a) {
        Cmd c = CmdOf(a);
        std::int64_t v = 0;
        if (IntStrict(c.Get(a.String(1), ""), v) && v >= INT32_MIN && v <= INT32_MAX) return Int(v);
        return Int(a.Size() > 2 ? IntArg(a, 2) : 0);
    }, Arity::Between(2, 3));
    m.Method(T, "GetLong", [](Args& a) {
        Cmd c = CmdOf(a);
        std::int64_t v = 0;
        if (IntStrict(c.Get(a.String(1), ""), v)) return Long(v);
        return Long(a.Size() > 2 ? IntArg(a, 2) : 0);
    }, Arity::Between(2, 3));
    m.Method(T, "GetFloat", [](Args& a) {
        Cmd c = CmdOf(a);
        double v = 0;
        bool f = false;
        if (FloatStrict(c.Get(a.String(1), ""), v)) return Real((float)v, true);
        return Real(a.Size() > 2 ? (float)FloatArg(a, 2, f) : 0.0f, true);
    }, Arity::Between(2, 3));
    m.Method(T, "GetDouble", [](Args& a) {
        Cmd c = CmdOf(a);
        double v = 0;
        bool f = false;
        if (FloatStrict(c.Get(a.String(1), ""), v)) return Real(v, false);
        return Real(a.Size() > 2 ? FloatArg(a, 2, f) : 0.0, false);
    }, Arity::Between(2, 3));
    m.Method(T, "GetBool", [](Args& a) {
        Cmd c = CmdOf(a);
        const std::string name = a.String(1);
        std::string v;
        if (c.Has(name)) v = c.Get(name, "");
        else if (!(v = c.Default(name)).empty()) {}
        else return V{a.Size() > 2 && a.Bool(2)};
        for (char& ch : v) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        return V{!(v == "0" || v == "false" || v == "off" || v == "no")};
    }, Arity::Between(2, 3));
    // TryGetInt(name, lo, hi, ref out) / TryGetFloat: true when absent or in range (out set); false and Error set
    m.Method(T, "TryGetInt", [](Args& a) {
        Cmd c = CmdOf(a);
        V out = RefIn(a, 4);
        const std::string name = a.String(1);
        const std::int64_t lo = IntArg(a, 2), hi = IntArg(a, 3);
        if (!c.Has(name)) return RefReturn(a, V{true}, {{4, out}});
        std::int64_t v = 0;
        if (!IntStrict(c.Get(name, ""), v) || v < lo || v > hi) {
            c.Fail("--" + name + " needs a whole number from " + std::to_string(lo) + " to " + std::to_string(hi));
            return RefReturn(a, V{false}, {{4, out}});
        }
        return RefReturn(a, V{true}, {{4, Int(v)}});
    }, Arity::Exactly(5));
    m.Method(T, "TryGetFloat", [](Args& a) {
        Cmd c = CmdOf(a);
        V out = RefIn(a, 4);
        const std::string name = a.String(1);
        bool f = false;
        const double lo = (float)FloatArg(a, 2, f), hi = (float)FloatArg(a, 3, f);
        if (!c.Has(name)) return RefReturn(a, V{true}, {{4, out}});
        double v = 0;
        if (!FloatStrict(c.Get(name, ""), v) || v < lo || v > hi) {
            c.Fail("--" + name + " needs a number from " + Fixed6(lo) + " to " + Fixed6(hi));
            return RefReturn(a, V{false}, {{4, out}});
        }
        return RefReturn(a, V{true}, {{4, Real((float)v, true)}});
    }, Arity::Exactly(5));
    m.Method(T, "Usage", [opt](Args& a) {
        Cmd c = CmdOf(a);
        std::string out = "Usage: " + a.String(1) + " [options]\n";
        const std::string summary = opt(a, 2);
        if (!summary.empty()) out += summary + "\n";
        std::vector<std::string> left;
        std::size_t width = 0;
        for (const V& o : c.Options()) {
            std::string l = "  ";
            const std::int64_t sn = Cmd::N(o, "short");
            if (sn != 0) { l += '-'; l += (char)sn; l += ", "; } else { l += "    "; }
            l += "--" + Cmd::F(o, "name");
            std::string vn = Cmd::F(o, "valueName");
            if (vn.empty()) vn = "VALUE";
            const std::int64_t kind = Cmd::N(o, "kind");
            if (kind == 1) l += " " + vn;
            else if (kind == 2) l += " [" + vn + "]";
            width = std::max(width, l.size());
            left.push_back(l);
        }
        if (!c.Options().empty()) out += "\nOptions:\n";
        for (std::size_t k = 0; k < c.Options().size(); ++k) {
            out += left[k];
            const std::string help = Cmd::F(c.Options()[k], "help"), def = Cmd::F(c.Options()[k], "def");
            if (!help.empty() || !def.empty()) {
                out.append(width - left[k].size() + 2, ' ');
                out += help;
                if (!def.empty()) out += (help.empty() ? "" : " ") + std::string("(default ") + def + ")";
            }
            out += "\n";
        }
        return V{out};
    }, Arity::Between(2, 3));
}

// ---- okay.log: Logger.ToFile (design note 181) --------------------------------------------------------------------------
// The next line goes to the end of the file; with rotateAt above 0, a line that would take it past that size first
// moves it to file.1 (file.1 to file.2 ..., the oldest past keepFiles removed). A file that cannot be written does not
// stop the program: a note and the line go to standard error.
void RotateLog(const std::string& file, std::int64_t keep) {
    const std::string oldest = file + "." + std::to_string(keep);
    if (Exists(oldest)) Remove(oldest);
    std::error_code ec;
    for (std::int64_t k = keep - 1; k >= 1; --k) {
        const std::string from = file + "." + std::to_string(k);
        if (Exists(from)) { fs::rename(P(from), P(file + "." + std::to_string(k + 1)), ec); if (ec) ThrowIo(ec); }
    }
    fs::rename(P(file), P(file + ".1"), ec);
    if (ec) ThrowIo(ec);
}
void InstallLogFiles(Interpreter& in) {
    const std::string T = "okay.log.Logger";
    in.Define(T + ".ToFile", [](Args& a) {
        auto me = Self(a, "okay.log.Logger");
        (*me)["path"] = V{a.String(1)};
        (*me)["rotateAt"] = Long(a.Size() > 2 ? IntArg(a, 2) : 0);
        const std::int64_t keep = a.Size() > 3 ? IntArg(a, 3) : 5;
        (*me)["keep"] = Long(keep < 1 ? 1 : keep);
        return V{};
    }, Arity::Between(2, 4));
    in.Define(T + ".__WriteFile", [](Args& a) {   // (logger, line): StdlibModules' Log calls it when a path is set
        auto me = Self(a, "okay.log.Logger");
        const std::string path = (*me)["path"].AsString(), line = a.String(1);
        try {
            const std::int64_t rotateAt = FieldInt(me, "rotateAt");
            if (rotateAt > 0 && Exists(path)) {
                const std::int64_t size = FieldInt((Stat(path)).AsMap(), "size");
                if (size > 0 && size + (std::int64_t)line.size() > rotateAt) RotateLog(path, FieldInt(me, "keep"));
            }
            Put(path, line, true);
        } catch (const ThrownError<V>& e) {
            std::size_t which = 17;
            if (auto m = e.value.AsMap())
                for (std::size_t i = 0; i < kIoError.size(); ++i) if (kIoError[i] == (*m)["name"].AsString()) which = i;
            std::cerr << "log file " << path << ": " << kIoText[which] << "\n" << line;
            std::cerr.flush();
        }
        return V{};
    }, Arity::Exactly(2));
}

} // namespace
} // namespace libmod

void InstallSystemModules(Interpreter& in) {
    libmod::InstallFs(in);
    libmod::InstallOs(in);
    libmod::InstallCmdline(in);
    libmod::InstallLogFiles(in);
}

} // namespace okayscript
