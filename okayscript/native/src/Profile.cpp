// Profile-guided builds (Profile.hpp, design note P): the writer of an instrumented program, in OkayCodegen IR, and the
// reading of a profile. The Linux writer uses the system calls openat, write and close (numbers from Target.cpp's
// table); the Windows one CreateFileW, WriteFile and CloseHandle from kernel32.dll (Microsoft's Win32 API reference
// pages), through OkayCodegen's System V adapters as WindowsOs.cpp does. Our own code.
#include "Profile.hpp"

#include "ir/build.hpp"
#include "opt/profile.hpp"
#include "x64/windows_pe.hpp"

#include <fstream>
#include <iostream>
#include <iterator>

namespace okayscript {
namespace native {
namespace {

using namespace okaycodegen::build;
using okaycodegen::Inst;
using Op = Inst::Op;

const char* const kWriter = "__okay_fini_.profile";  // a fini function: called after main returns (link.hpp)
const char* const kPathGlobal = "__okay_profile_path";

Inst Sym(int dst, const std::string& name) {
    Inst i = op(Op::LeaSym, dst, n(0));
    i.func = name;
    return i;
}

// The UTF-16 form of a UTF-8 path, ending with a 0 unit, as little-endian bytes (CreateFileW's path). A byte that is
// not part of a well-formed sequence stands for itself.
std::vector<unsigned char> Utf16Path(const std::string& s) {
    std::vector<unsigned char> out;
    auto unit = [&](unsigned u) {
        out.push_back(static_cast<unsigned char>(u & 0xff));
        out.push_back(static_cast<unsigned char>(u >> 8));
    };
    for (std::size_t i = 0; i < s.size();) {
        const unsigned c = static_cast<unsigned char>(s[i]);
        const int more = c >= 0xf0 && c < 0xf8 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        unsigned cp = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
        bool ok = c < 0x80 || more > 0;
        for (int k = 1; ok && k <= more; ++k) {
            ok = i + static_cast<std::size_t>(k) < s.size() && (static_cast<unsigned char>(s[i + k]) & 0xc0) == 0x80;
            if (ok) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
        }
        if (!ok) {
            unit(c);
            ++i;
            continue;
        }
        i += static_cast<std::size_t>(more) + 1;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            unit(0xd800 + (cp >> 10));
            unit(0xdc00 + (cp & 0x3ff));
        } else {
            unit(cp);
        }
    }
    unit(0);
    return out;
}

// Linux: fd = openat(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC, 0644); write until every byte is out; close.
okaycodegen::Function LinuxWriter(Target target, std::size_t bytes) {
    auto nr = [&](int x64) { return n(target == Target::LinuxArm64 ? FindOsCall(x64)->arm64 : x64); };
    // v0 path, v1 fd, v2 test, v3 data, v4 left, v5 written
    return func(kWriter, 0,
                {block("entry", {Sym(0, kPathGlobal), call("syscall", 1, {nr(257), n(-100), v(0), n(0x241), n(0644)}),
                                 op(Op::Clt, 2, v(1), n(0)), br(v(2), "done", "start")}),
                 block("start", {Sym(3, okaycodegen::opt::kProfileGlobal), op(Op::Mov, 4, n(static_cast<long long>(bytes))),
                                 jmp("loop")}),
                 block("loop", {call("syscall", 5, {nr(1), v(1), v(3), v(4)}), op(Op::Cle, 2, v(5), n(0)),
                                br(v(2), "close", "more")}),
                 block("more", {op(Op::Add, 3, v(3), v(5)), op(Op::Sub, 4, v(4), v(5)), op(Op::Cgt, 2, v(4), n(0)),
                                br(v(2), "loop", "close")}),
                 block("close", {call("syscall", -1, {nr(3), v(1)}), jmp("done")}),
                 block("done", {ret(n(0))})});
}

// Windows: h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile until
// every byte is out (at most 1 GiB a call, a DWORD count); CloseHandle(h).
okaycodegen::Function WindowsWriter(std::size_t bytes) {
    const std::string w = okaycodegen::x64::kWin64AdapterPrefix;
    // v0 path, v1 handle, v2 test, v3 data, v4 left, v5 this call's count, v6 the DWORD written, v7 ok, v8 written
    Inst create = call(w + "CreateFileW", 1, {v(0), n(0x40000000), n(0), n(0), n(2), n(0x80)});
    create.memArgs = {n(0), n(0)};  // the 7th argument, then a word that keeps the stack 16-byte aligned at the call
    Inst done = op(Op::Load, 8, v(6));
    done.extra = 4;
    done.uns = true;
    Inst low = op(Op::Mov, 7, v(7));  // a BOOL: the upper half of rax is not defined
    low.extra = 4;
    low.uns = true;
    Inst clamp = op(Op::Cgt, 2, v(4), n(0x40000000));
    clamp.uns = true;
    return func(kWriter, 0,
                {block("entry", {op(Op::Local, 6, n(8)), store(v(6), n(0), 8), Sym(0, kPathGlobal), create,
                                 op(Op::Ceq, 2, v(1), n(-1)), br(v(2), "done", "start")}),
                 block("start", {Sym(3, okaycodegen::opt::kProfileGlobal), op(Op::Mov, 4, n(static_cast<long long>(bytes))),
                                 jmp("loop")}),
                 block("loop", {op(Op::Mov, 5, v(4)), clamp, br(v(2), "big", "call")}),
                 block("big", {op(Op::Mov, 5, n(0x40000000)), jmp("call")}),
                 block("call", {call(w + "WriteFile", 7, {v(1), v(3), v(5), v(6), n(0)}), low, br(v(7), "wrote", "close")}),
                 block("wrote", {done, op(Op::Ceq, 2, v(8), n(0)), br(v(2), "close", "more")}),
                 block("more", {op(Op::Add, 3, v(3), v(8)), op(Op::Sub, 4, v(4), v(8)), op(Op::Cgt, 2, v(4), n(0)),
                                br(v(2), "loop", "close")}),
                 block("close", {call(w + "CloseHandle", -1, {v(1)}), jmp("done")}),
                 block("done", {ret(n(0))})});
}

}  // namespace

int ProfileBeforeOptimize(okaycodegen::Module& m, const ProfileOptions& o, Target target) {
    if (!o.usePath.empty()) {
        std::ifstream in(o.usePath, std::ios::binary);
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        okaycodegen::opt::Profile p;
        std::string error;
        if (!in.good() && !in.eof()) error = "it can't be read";
        if (error.empty() && bytes.empty()) error = "it can't be read, or it is empty";
        if (error.empty()) okaycodegen::opt::parseProfile(bytes, p, error);  // sets error when it is not a profile
        if (!error.empty()) {
            std::cerr << "okayscript: warning: profile " << o.usePath << " is not used: " << error << "\n";
        } else {
            okaycodegen::opt::ProfileMatch r = okaycodegen::opt::applyProfile(m, p);
            if (r.stale > 0 || r.matched == 0) {
                std::cerr << "okayscript: warning: profile " << o.usePath << ": " << r.matched << " functions match, "
                          << r.stale << " changed since the training run and are built without it";
                for (std::size_t i = 0; i < r.staleNames.size() && i < 4; ++i)
                    std::cerr << (i ? ", " : " (") << r.staleNames[i] << (i + 1 == r.staleNames.size() ? ")" : "");
                if (r.staleNames.size() > 4) std::cerr << ", ...)";
                std::cerr << "\n";
            }
        }
    }
    if (o.generate) {
        okaycodegen::opt::Instrumented in = okaycodegen::opt::instrumentModule(m);
        okaycodegen::Global path;
        path.name = kPathGlobal;
        path.rodata = true;
        if (target == Target::WindowsX64) {
            path.bytes = Utf16Path(o.generatePath);
        } else {
            path.bytes.assign(o.generatePath.begin(), o.generatePath.end());
            path.bytes.push_back(0);
        }
        path.size = static_cast<int>(path.bytes.size());
        m.globals.push_back(std::move(path));
        m.funcs.push_back(target == Target::WindowsX64 ? WindowsWriter(in.bytes) : LinuxWriter(target, in.bytes));
    }
    return 0;
}

void ProfileAfterOptimize(okaycodegen::Module& m, const ProfileOptions& o, bool executable) {
    if (!o.usePath.empty()) okaycodegen::opt::layoutByProfile(m, executable);
}

void AddProfileImports(std::vector<std::string>& imports, std::map<std::string, int>& args) {
    for (const char* name : {"CreateFileW", "WriteFile", "CloseHandle"}) {
        bool have = false;
        for (const std::string& i : imports) have = have || i == name;
        if (!have) imports.push_back(name);
    }
    args["CreateFileW"] = 7;
}

}  // namespace native
}  // namespace okayscript
