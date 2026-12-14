// A whole module as a Windows x64 console program. The module's functions become a COFF object with the
// Microsoft x64 calling convention (x64/windows_coff.cpp); the start function and the two small runtime
// functions are written here in IR; okay-link's linker (obj/pe.hpp) writes the PE file and imports
// GetStdHandle, WriteFile and ExitProcess from kernel32.dll. The function signatures are from Microsoft's
// documentation of those three functions (Win32 API reference, Console and File APIs, Processes and Threads).
// With PeOptions::systemVInside the functions are System V code and each import gets an adapter (windows_pe.hpp); the
// adapters' register moves follow the two conventions' documents (System V AMD64 ABI 3.2.3, Microsoft Learn "x64
// calling convention"), the encodings the Intel SDM vol. 2.
#include "x64/windows_pe.hpp"

#include "ir/build.hpp"
#include "obj/coff.hpp"
#include "obj/elf.hpp"  // resolveLocal: the jumps between labels of one Image
#include "obj/pdb.hpp"
#include "obj/pe.hpp"
#include "x64/abi_win64.hpp"
#include "x64/encode.hpp"
#include "x64/select.hpp"
#include "x64/windows_coff.hpp"

#include "okayms/unwind.hpp"

#include <algorithm>
#include <map>

namespace okaycodegen {
namespace x64 {
namespace {

using namespace build;

bool defines(const Module& m, const std::string& name) {
    for (const Function& f : m.funcs)
        if (f.name == name) return true;
    return false;
}

// entry() { ExitProcess(main()); }  The image starts here with the stack at 8 mod 16, as after a call.
Function startFunction() {
    return func("entry", 0, {block("start", {call("main", 0, {}), call("ExitProcess", -1, {v(0)}), ret(n(0))})});
}

// __okay_write(pointer, length): WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), pointer, length, &written, 0).
// STD_OUTPUT_HANDLE is -11. The fifth argument of WriteFile travels on the stack (above the shadow space).
Function writeFunction() {
    return func("__okay_write", 2,
                {block("entry", {call("GetStdHandle", 2, {n(-11)}), op(Inst::Op::Local, 3, n(8)),
                                 call("WriteFile", 4, {v(2), v(0), v(1), v(3), n(0)}), ret(n(0))})});
}

// __okay_print_i64(value): the decimal digits and a newline, written backwards into a 32-byte buffer on the
// stack (long enough for -9223372036854775807 and the newline), then one __okay_write.
Function printFunction() {
    // v0 value, v1 buffer, v2 write position, v3 negative, v4 magnitude, v5 digit, v6 more digits, v7 length
    return func(
        "__okay_print_i64", 1,
        {block("entry", {op(Inst::Op::Local, 1, n(32)), op(Inst::Op::Add, 2, v(1), n(31)), store(v(2), n(10), 1),
                         op(Inst::Op::Clt, 3, v(0), n(0)), op(Inst::Op::Mov, 4, v(0)), br(v(3), "negate", "digits")}),
         block("negate", {op(Inst::Op::Neg, 4, v(0)), jmp("digits")}),
         block("digits", {op(Inst::Op::Mod, 5, v(4), n(10)), op(Inst::Op::Div, 4, v(4), n(10)),
                          op(Inst::Op::Add, 5, v(5), n(48)), op(Inst::Op::Sub, 2, v(2), n(1)), store(v(2), v(5), 1),
                          op(Inst::Op::Cne, 6, v(4), n(0)), br(v(6), "digits", "sign")}),
         block("sign", {br(v(3), "minus", "done")}),
         block("minus", {op(Inst::Op::Sub, 2, v(2), n(1)), store(v(2), n(45), 1), jmp("done")}),
         block("done", {op(Inst::Op::Add, 7, v(1), n(32)), op(Inst::Op::Sub, 7, v(7), v(2)),
                        call("__okay_write", -1, {v(2), v(7)}), ret(n(0))})});
}

}  // namespace

Module windowsRuntime() {
    Module m;
    m.funcs.push_back(writeFunction());
    m.funcs.push_back(printFunction());
    return m;
}

std::vector<unsigned char> peExecutable(const Module& m, std::string& error) {
    if (!defines(m, "main")) {
        error = "missing main";
        return {};
    }
    Module full = m;
    if (!defines(full, "entry")) full.funcs.push_back(startFunction());
    for (const Function& f : windowsRuntime().funcs)
        if (!defines(full, f.name)) full.funcs.push_back(f);
    std::vector<unsigned char> object = coffObject(full, error);
    if (object.empty()) return {};
    const std::vector<PeImport> imports = {
        {"kernel32.dll", "GetStdHandle"},
        {"kernel32.dll", "WriteFile"},
        {"kernel32.dll", "ExitProcess"},
    };
    return linkPe({object}, imports, "entry", error);
}

const char* const kWin64AdapterPrefix = "__okay_win_";
const char* const kImportPointerPrefix = "__imp_";
const char* const kExportBodyPrefix = "__okay_cbody.";
const char* const kStandInPrefix = "__okay_standin_";
const char* const kStandInStart = "__okay_standin_start";

namespace {

// A label of the code that is not a function: the COFF object still needs a symbol for it.
void codeSymbol(Image& im, const std::string& name, std::size_t at, std::size_t end, bool func) {
    Image::Pub p;
    p.name = name;
    p.off = at;
    p.sec = 1;
    p.size = static_cast<int>(end - at);
    p.func = func;
    p.global = false;
    im.pubs.push_back(p);
}

// __okay_win_<name>: System V arguments in, a Microsoft x64 call of <name> (see windows_pe.hpp). On entry rsp is 8 mod
// 16; 56 bytes (32 of shadow space, two stack argument slots, 8 of padding) make it 16-aligned at the call. An import
// with more than 6 arguments (`args`) gets one more slot for each, rounded so rsp stays 16-aligned, and its 7th and later
// arguments are copied from the caller's stack (System V: just above the return address) to the slots above the 6th.
// With `viaImport` (an object for a C or C++ program, windows_pe.hpp WindowsObjectOptions) the call goes through the
// import address table: call [rip + __imp_<name>], the pointer the linker's import library for kernel32.dll defines.
void adapter(Image& im, const std::string& name, int args, bool viaImport = false) {
    std::size_t at = im.bytes.size();
    im.labels[kWin64AdapterPrefix + name] = at;
    const int extra = args > 6 ? args - 6 : 0;
    int frame = 32 + 16 + 8 * extra;
    if (frame % 16 == 0) frame += 8;  // rsp is 8 mod 16 on entry
    aluImm(im, Rsp, frame, 5);  // sub rsp, frame
    Image::Frame unwind;
    unwind.start = at;
    unwind.prolog.push_back({Image::FrameStep::Alloc, im.bytes.size(), 0, frame});
    unwind.prologEnd = im.bytes.size();
    note(im, [] { return std::string("mov [rsp+32], r8; mov [rsp+40], r9"); });
    for (unsigned char b : {0x4C, 0x89, 0x44, 0x24, 0x20, 0x4C, 0x89, 0x4C, 0x24, 0x28}) u8(im, b);
    for (int k = 0; k < extra; ++k) {
        // mov rax, [rsp + frame + 8 + 8k]; mov [rsp + 48 + 8k], rax (rax is free: it carries no argument)
        const std::uint32_t from = static_cast<std::uint32_t>(frame + 8 + 8 * k), to = static_cast<std::uint32_t>(48 + 8 * k);
        note(im, [=] { return "mov rax, [rsp+" + std::to_string(from) + "]; mov [rsp+" + std::to_string(to) + "], rax"; });
        for (unsigned char b : {0x48, 0x8B, 0x84, 0x24}) u8(im, b);
        for (int i = 0; i < 4; ++i) u8(im, static_cast<unsigned char>(from >> (8 * i)));
        for (unsigned char b : {0x48, 0x89, 0x84, 0x24}) u8(im, b);
        for (int i = 0; i < 4; ++i) u8(im, static_cast<unsigned char>(to >> (8 * i)));
    }
    movReg(im, R9, Rcx);  // the fourth argument first: rcx is overwritten last
    movReg(im, R8, Rdx);
    movReg(im, Rdx, Rsi);
    movReg(im, Rcx, Rdi);
    if (viaImport) {
        note(im, [&] { return "call [rip+" + std::string(kImportPointerPrefix) + name + "]"; });
        u8(im, 0xFF);  // CALL r/m64 is FF /2; ModRM 15: [rip + disp32] (Intel SDM vol. 2, table 2-7)
        u8(im, 0x15);
        rel32(im, kImportPointerPrefix + name, FixKind::Pc32);
    } else {
        callRel(im, name);
    }
    aluImm(im, Rsp, frame, 0);  // add rsp, frame
    note(im, [] { return std::string("ret"); });
    u8(im, 0xC3);
    codeSymbol(im, kWin64AdapterPrefix + name, at, im.bytes.size(), true);
    unwind.end = im.bytes.size();
    im.frames.push_back(unwind);
}

// The Microsoft x64 entry of an `export "C"` function whose body is System V code (windows_pe.hpp, WindowsObjectOptions):
// it keeps what the Microsoft x64 convention asks a callee to keep and System V does not (rsi, rdi, xmm6-xmm15), copies
// the caller's stack arguments down so the body finds them where the caller put them relative to its own return address
// (the shadow space, then argument slot 4 on), and calls the body with rcx, rdx, r8, r9 and xmm0-xmm3 as they came. The
// result comes back in rax or xmm0 untouched. Layout below the two pushes (rsp is 16-aligned after `sub rsp, F`):
// [rsp, rsp + 8S) the body's argument area (S slots, even), then xmm6-xmm15 at 16-byte steps, then 8 bytes of padding.
void exportEntry(Image& im, const std::string& name, const std::string& body, int slots) {
    int s = slots < kWin64ShadowBytes / 8 ? kWin64ShadowBytes / 8 : slots;
    if (s % 2) ++s;
    const int xmmAt = 8 * s;
    const int frame = xmmAt + 16 * 10 + 8;  // 8 mod 16: the two pushes left rsp at 8 mod 16
    std::size_t at = im.bytes.size();
    im.labels[name] = at;
    Image::Frame unwind;
    unwind.start = at;
    pushReg(im, Rsi);
    unwind.prolog.push_back({Image::FrameStep::Push, im.bytes.size(), Rsi, 0});
    pushReg(im, Rdi);
    unwind.prolog.push_back({Image::FrameStep::Push, im.bytes.size(), Rdi, 0});
    aluImm(im, Rsp, frame, 5);
    unwind.prolog.push_back({Image::FrameStep::Alloc, im.bytes.size(), 0, frame});
    // movups [rsp + disp32], xmmN (0F 11 /r) or movups xmmN, [rsp + disp32] (0F 10 /r): REX.R (44) for xmm8-xmm15,
    // ModRM mod 10 with rm 100 and SIB 24 (rsp, no index), Intel SDM vol. 2.
    auto movupsRsp = [&](int xmm, int disp, bool store) {
        note(im, [&] {
            return store ? "movups [rsp+" + std::to_string(disp) + "], xmm" + std::to_string(xmm)
                         : "movups xmm" + std::to_string(xmm) + ", [rsp+" + std::to_string(disp) + "]";
        });
        if (xmm >= 8) u8(im, 0x44);
        u8(im, 0x0F);
        u8(im, store ? 0x11 : 0x10);
        u8(im, static_cast<unsigned>(0x84 | ((xmm & 7) << 3)));
        u8(im, 0x24);
        i32(im, disp);
    };
    for (int j = 0; j < 10; ++j) {
        movupsRsp(kWin64FirstSavedXmm + j, xmmAt + 16 * j, true);
        unwind.prolog.push_back({Image::FrameStep::SaveXmm, im.bytes.size(), kWin64FirstSavedXmm + j, xmmAt + 16 * j});
    }
    unwind.prologEnd = im.bytes.size();
    // The caller's slot k is at [entry rsp + 8 + 8k] = [rsp + frame + 16 + 8 + 8k]; the body wants it at [rsp + 8k].
    for (int k = kWin64ShadowBytes / 8; k < slots; ++k) {
        const std::int32_t from = frame + 24 + 8 * k, to = 8 * k;
        note(im, [=] { return "mov rax, [rsp+" + std::to_string(from) + "]; mov [rsp+" + std::to_string(to) + "], rax"; });
        for (unsigned char b : {0x48, 0x8B, 0x84, 0x24}) u8(im, b);
        i32(im, from);
        for (unsigned char b : {0x48, 0x89, 0x84, 0x24}) u8(im, b);
        i32(im, to);
    }
    callRel(im, body);
    for (int j = 0; j < 10; ++j) movupsRsp(kWin64FirstSavedXmm + j, xmmAt + 16 * j, false);
    aluImm(im, Rsp, frame, 0);
    popReg(im, Rdi);
    popReg(im, Rsi);
    note(im, [] { return std::string("ret"); });
    u8(im, 0xC3);
    Image::Pub p;
    p.name = name;
    p.off = at;
    p.sec = 1;
    p.size = static_cast<int>(im.bytes.size() - at);
    p.func = true;
    p.global = true;
    im.pubs.push_back(p);
    unwind.end = im.bytes.size();
    im.frames.push_back(unwind);
}

// The start of every stand-in (standIn, standInThreadForObject): the promises of the Microsoft x64 convention checked.
const std::vector<unsigned char> kCheck = {
    0x48, 0x89, 0xE0, 0x48, 0x83, 0xE0, 0x0F, 0x48, 0x83, 0xF8, 0x08, 0x74, 0x02, 0x0F, 0x0B,  // rsp % 16 == 8, or ud2
    0x48, 0x89, 0x4C, 0x24, 0x08, 0x48, 0x89, 0x54, 0x24, 0x10,                                // rcx, rdx to the shadow
    0x4C, 0x89, 0x44, 0x24, 0x18, 0x4C, 0x89, 0x4C, 0x24, 0x20};                               // r8, r9 to the shadow

// Stand-ins for the kernel32 functions, for standInElf: each takes the Microsoft x64 arguments, checks what the
// convention promises the callee (rsp is 8 mod 16 on entry, 32 bytes of shadow space above the return address, which it
// fills with its register arguments as it may; WriteFile's fifth argument, lpOverlapped, is 0 on the stack) and does
// the job with a Linux system call. A broken promise ends the program with ud2 (SIGILL). Handles are file descriptors:
// GetStdHandle(-10, -11, -12) gives 0, 1, 2. Encodings from the Intel SDM vol. 2; Linux x86-64 system call numbers
// read 0, write 1, mmap 9, munmap 11, getpid 39, exit_group 231.
// With `own` (the module defines __okay_standin_<name>), the body calls it instead (windows_pe.hpp): push rsi; push rdi;
// lea rdi, [rsp+24] (the first argument's shadow slot); sub rsp, 8 (16-aligned for the System V call); call; add rsp, 8;
// pop rdi; pop rsi; ret.
bool standIn(Image& im, const std::string& name, bool own) {
    // ReadFile and WriteFile: lpOverlapped == 0 or ud2; the system call (eax set before) on fd rcx, buffer rdx, count
    // r8 with rsi and rdi kept; the count done to [r9]; TRUE, or FALSE when the call failed.
    auto readWrite = [](unsigned char nr) {
        return std::vector<unsigned char>{0x48, 0x83, 0x7C, 0x24, 0x28, 0x00, 0x74, 0x02, 0x0F, 0x0B, 0x56, 0x57,
                                          0xB8, nr,   0x00, 0x00, 0x00, 0x48, 0x89, 0xCF, 0x48, 0x89, 0xD6, 0x4C,
                                          0x89, 0xC2, 0x0F, 0x05, 0x5F, 0x5E, 0x41, 0x89, 0x01, 0x48, 0x85, 0xC0,
                                          0x78, 0x06, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x31, 0xC0, 0xC3};
    };
    std::vector<unsigned char> body;
    if (own) {
        std::size_t at = im.bytes.size();
        im.labels[name] = at;
        note(im, [&] { return "stand-in for " + name + ", calling " + kStandInPrefix + name; });
        for (unsigned char c : kCheck) u8(im, c);
        for (unsigned char c : {0x56, 0x57, 0x48, 0x8D, 0x7C, 0x24, 0x18, 0x48, 0x83, 0xEC, 0x08}) u8(im, c);
        callRel(im, kStandInPrefix + name);
        for (unsigned char c : {0x48, 0x83, 0xC4, 0x08, 0x5F, 0x5E, 0xC3}) u8(im, c);
        codeSymbol(im, name, at, im.bytes.size(), false);
        return true;
    }
    if (name == "GetStdHandle") body = {0x48, 0xC7, 0xC0, 0xF6, 0xFF, 0xFF, 0xFF, 0x48, 0x29, 0xC8, 0xC3};
    else if (name == "WriteFile") body = readWrite(1);
    else if (name == "ReadFile") body = readWrite(0);
    else if (name == "GetLastError") body = {0x31, 0xC0, 0xC3};
    else if (name == "GetCurrentProcessId") body = {0xB8, 0x27, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xC3};
    else if (name == "ExitProcess") body = {0x89, 0xCF, 0xB8, 0xE7, 0x00, 0x00, 0x00, 0x0F, 0x05};
    // VirtualAlloc(NULL, size, ...): mmap(0, size + 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0) (9);
    // the length is kept in the first page and the page after it is returned, so VirtualFree(p, 0, MEM_RELEASE) can
    // give munmap (11) the length; NULL when mmap fails. rsi and rdi are kept (callee-saved in the Microsoft x64 call).
    else if (name == "VirtualAlloc")
        body = {0x56, 0x57, 0x48, 0x8D, 0xB2, 0x00, 0x10, 0x00, 0x00, 0x31, 0xFF, 0xBA, 0x03, 0x00, 0x00, 0x00,
                0x41, 0xBA, 0x22, 0x00, 0x00, 0x00, 0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x45, 0x31, 0xC9,
                0xB8, 0x09, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x85, 0xC0, 0x78, 0x0C, 0x48, 0x89, 0x30, 0x48,
                0x05, 0x00, 0x10, 0x00, 0x00, 0x5F, 0x5E, 0xC3, 0x31, 0xC0, 0x5F, 0x5E, 0xC3};
    else if (name == "VirtualFree")
        body = {0x56, 0x57, 0x48, 0x8D, 0xB9, 0x00, 0xF0, 0xFF, 0xFF, 0x48, 0x8B, 0x37, 0xB8, 0x0B, 0x00, 0x00,
                0x00, 0x0F, 0x05, 0x5F, 0x5E, 0x48, 0x85, 0xC0, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x79, 0x02, 0x31,
                0xC0, 0xC3};
    // The thread functions (design note 30), for programs that start threads. Linux numbers: sched_yield 24, clone 56,
    // exit 60, mprotect 10, arch_prctl 158, futex 202. SwitchToThread: sched_yield, TRUE. CloseHandle: TRUE (a thread
    // "handle" here is its Linux thread id and needs no closing). ExitThread: exit (this thread only).
    else if (name == "SwitchToThread") body = {0xB8, 0x18, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    else if (name == "CloseHandle") body = {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    else if (name == "ExitThread") body = {0x89, 0xCF, 0xB8, 0x3C, 0x00, 0x00, 0x00, 0x0F, 0x05};
    // TlsAlloc: slot 5 (one slot is all a program asks for). TlsSetValue: the value becomes the fs base
    // (arch_prctl(ARCH_SET_FS 0x1002)); TlsGetValue: arch_prctl(ARCH_GET_FS 0x1003) into the shadow space. The Windows
    // code of the program never reads fs itself, so the stand-ins may use it.
    else if (name == "TlsAlloc") body = {0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3};
    else if (name == "TlsSetValue")
        body = {0x56, 0x57, 0xBF, 0x02, 0x10, 0x00, 0x00, 0x48, 0x89, 0xD6, 0xB8, 0x9E, 0x00, 0x00, 0x00, 0x0F,
                0x05, 0x5F, 0x5E, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    else if (name == "TlsGetValue")
        body = {0x56, 0x57, 0xBF, 0x03, 0x10, 0x00, 0x00, 0x48, 0x8D, 0x74, 0x24, 0x18, 0xB8, 0x9E, 0x00, 0x00,
                0x00, 0x0F, 0x05, 0x5F, 0x5E, 0x48, 0x8B, 0x44, 0x24, 0x08, 0xC3};
    // The lock word (the SRWLOCK's low 32 bits) is a three-state futex lock: 0 free, 1 held, 2 held with waiters.
    // AcquireSRWLockExclusive: lock cmpxchg 0 to 1; else xchg 2 in and, while the old value was not 0,
    // futex(lock, FUTEX_WAIT_PRIVATE 128, 2) (rcx back from its shadow slot, as syscall changes it).
    // ReleaseSRWLockExclusive: xchg 0 in; when the old value was 2, futex(lock, FUTEX_WAKE_PRIVATE 129, 1).
    else if (name == "AcquireSRWLockExclusive")
        body = {0x56, 0x57, 0x31, 0xC0, 0xBA, 0x01, 0x00, 0x00, 0x00, 0xF0, 0x0F, 0xB1, 0x11, 0x74, 0x29, 0xBA,
                0x02, 0x00, 0x00, 0x00, 0x87, 0x11, 0x85, 0xD2, 0x74, 0x1E, 0x48, 0x89, 0xCF, 0xBE, 0x80, 0x00,
                0x00, 0x00, 0xBA, 0x02, 0x00, 0x00, 0x00, 0x45, 0x31, 0xD2, 0xB8, 0xCA, 0x00, 0x00, 0x00, 0x0F,
                0x05, 0x48, 0x8B, 0x4C, 0x24, 0x18, 0xEB, 0xD7, 0x5F, 0x5E, 0xC3};
    else if (name == "ReleaseSRWLockExclusive")
        body = {0x56, 0x57, 0x31, 0xC0, 0x87, 0x01, 0x83, 0xF8, 0x02, 0x75, 0x14, 0x48, 0x89, 0xCF, 0xBE, 0x81,
                0x00, 0x00, 0x00, 0xBA, 0x01, 0x00, 0x00, 0x00, 0xB8, 0xCA, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x5F,
                0x5E, 0xC3};
    // SleepConditionVariableSRW(cv, lock, INFINITE, 0): the cv's 32-bit sequence read while the lock is held, the lock
    // let go as in ReleaseSRWLockExclusive, futex(cv, FUTEX_WAIT_PRIVATE 128, sequence), the lock taken again as in
    // AcquireSRWLockExclusive; TRUE. WakeAllConditionVariable: lock inc of the sequence, futex(cv, FUTEX_WAKE_PRIVATE
    // 129, INT_MAX). A waker holds the same lock while it wakes, so no wake falls between the read and the wait.
    else if (name == "SleepConditionVariableSRW")
        body = {0x56, 0x57, 0x8B, 0x01, 0x41, 0x89, 0xC0, 0x31, 0xC0, 0x87, 0x02, 0x83, 0xF8, 0x02, 0x75, 0x19,
                0x48, 0x89, 0xD7, 0xBE, 0x81, 0x00, 0x00, 0x00, 0xBA, 0x01, 0x00, 0x00, 0x00, 0xB8, 0xCA, 0x00,
                0x00, 0x00, 0x0F, 0x05, 0x48, 0x8B, 0x4C, 0x24, 0x18, 0x48, 0x89, 0xCF, 0xBE, 0x80, 0x00, 0x00,
                0x00, 0x44, 0x89, 0xC2, 0x45, 0x31, 0xD2, 0xB8, 0xCA, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x8B,
                0x4C, 0x24, 0x20, 0x31, 0xC0, 0xBA, 0x01, 0x00, 0x00, 0x00, 0xF0, 0x0F, 0xB1, 0x11, 0x74, 0x29,
                0xBA, 0x02, 0x00, 0x00, 0x00, 0x87, 0x11, 0x85, 0xD2, 0x74, 0x1E, 0x48, 0x89, 0xCF, 0xBE, 0x80,
                0x00, 0x00, 0x00, 0xBA, 0x02, 0x00, 0x00, 0x00, 0x45, 0x31, 0xD2, 0xB8, 0xCA, 0x00, 0x00, 0x00,
                0x0F, 0x05, 0x48, 0x8B, 0x4C, 0x24, 0x20, 0xEB, 0xD7, 0x5F, 0x5E, 0xB8, 0x01, 0x00, 0x00, 0x00,
                0xC3};
    else if (name == "WakeAllConditionVariable")
        body = {0x56, 0x57, 0xF0, 0xFF, 0x01, 0x48, 0x89, 0xCF, 0xBE, 0x81, 0x00, 0x00, 0x00, 0xBA, 0xFF, 0xFF,
                0xFF, 0x7F, 0xB8, 0xCA, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x5F, 0x5E, 0xC3};
    // VirtualProtect(addr, size, prot, &old): mprotect with PROT_NONE for PAGE_NOACCESS (1), else PROT_READ|PROT_WRITE;
    // PAGE_READWRITE (4) into *old; TRUE, or FALSE when mprotect failed.
    else if (name == "VirtualProtect")
        body = {0x56, 0x57, 0x48, 0x89, 0xCF, 0x48, 0x89, 0xD6, 0x31, 0xD2, 0x41, 0x83, 0xF8, 0x01, 0x74, 0x05,
                0xBA, 0x03, 0x00, 0x00, 0x00, 0xB8, 0x0A, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x5F, 0x5E, 0x4D, 0x85,
                0xC9, 0x74, 0x07, 0x41, 0xC7, 0x01, 0x04, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0xB8, 0x01, 0x00,
                0x00, 0x00, 0x79, 0x02, 0x31, 0xC0, 0xC3};
    // CreateThread(NULL, size, start, param, flags, &id): a 1 MiB stack from mmap with start and param at its top, then
    // clone(CLONE_VM|FS|FILES|SIGHAND|THREAD|SYSVSEM 0x50F00, top - 16). The new thread sets fs to 0 (a new Windows
    // thread's TLS slots are empty), pops start and param, calls start(param) the Microsoft way (rcx, 32 bytes of shadow
    // space, rsp 8 mod 16 at the entry) and exits with its result. The caller gets 2^41 + the thread id as the handle
    // (the thread handles of the OkayScript stand-ins, kernel32_standins.okay, so its CloseHandle leaves it alone) and
    // the thread id in *id when given, or NULL when mmap or clone failed. The stack is not given back (a stand-in only).
    else if (name == "CreateThread")
        body = {0x56, 0x57, 0x31, 0xFF, 0xBE, 0x00, 0x00, 0x10, 0x00, 0xBA, 0x03, 0x00, 0x00, 0x00, 0x41, 0xBA,
                0x22, 0x00, 0x00, 0x00, 0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x45, 0x31, 0xC9, 0xB8, 0x09,
                0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x85, 0xC0, 0x78, 0x47, 0x48, 0x8D, 0xB0, 0xF0, 0xFF, 0x0F,
                0x00, 0x48, 0x8B, 0x44, 0x24, 0x28, 0x48, 0x89, 0x06, 0x48, 0x8B, 0x44, 0x24, 0x30, 0x48, 0x89,
                0x46, 0x08, 0xBF, 0x00, 0x0F, 0x05, 0x00, 0x31, 0xD2, 0x45, 0x31, 0xD2, 0x45, 0x31, 0xC0, 0xB8,
                0x38, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x85, 0xC0, 0x74, 0x1B, 0x78, 0x14, 0x48, 0x8B, 0x4C,
                0x24, 0x38, 0x48, 0x85, 0xC9, 0x74, 0x02, 0x89, 0x01, 0x48, 0x0F, 0xBA, 0xE8, 0x29, 0x5F, 0x5E,
                0xC3, 0x31, 0xC0, 0x5F, 0x5E, 0xC3, 0xBF, 0x02, 0x10, 0x00, 0x00, 0x31, 0xF6, 0xB8, 0x9E, 0x00,
                0x00, 0x00, 0x0F, 0x05, 0x31, 0xED, 0x58, 0x59, 0x48, 0x83, 0xEC, 0x20, 0xFF, 0xD0, 0x89, 0xC7,
                0xB8, 0x3C, 0x00, 0x00, 0x00, 0x0F, 0x05};
    // The clock of okay.sync's timed waits (__okay_os_clock_gettime) in a stand-in object, which has no OkayScript
    // stand-ins (2026-12-09; a threaded object did not link without them). QueryPerformanceCounter(&count): the count
    // is nanoseconds, clock_gettime(CLOCK_MONOTONIC 1, &ts) (228) with the timespec in the first two shadow slots and rcx
    // kept in the third (syscall changes rcx), count = ts.tv_sec * 10^9 + ts.tv_nsec; TRUE. rsi and rdi are kept.
    // QueryPerformanceFrequency(&frequency): 10^9; TRUE. Microsoft's pages of both functions; clock_gettime(2).
    else if (name == "QueryPerformanceCounter")
        body = {0x56, 0x57, 0x48, 0x89, 0x4C, 0x24, 0x28, 0xBF, 0x01, 0x00, 0x00, 0x00, 0x48, 0x8D, 0x74, 0x24,
                0x18, 0xB8, 0xE4, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x8B, 0x4C, 0x24, 0x28, 0x48, 0x8B, 0x44,
                0x24, 0x18, 0x48, 0x69, 0xC0, 0x00, 0xCA, 0x9A, 0x3B, 0x48, 0x03, 0x44, 0x24, 0x20, 0x48, 0x89,
                0x01, 0x5F, 0x5E, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    else if (name == "QueryPerformanceFrequency")
        body = {0x48, 0xC7, 0x01, 0x00, 0xCA, 0x9A, 0x3B, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    else return false;
    std::size_t at = im.bytes.size();
    im.labels[name] = at;
    note(im, [&] { return "stand-in for " + name; });
    for (unsigned char c : kCheck) u8(im, c);
    for (unsigned char c : body) u8(im, c);
    codeSymbol(im, name, at, im.bytes.size(), false);
    return true;
}

// Threads in a stand-in object (standInObject: Windows code linked into a C or C++ program on Linux, design note 96).
// The C library of that program owns the thread pointer (fs) and each thread's thread-local copies, so CreateThread and
// ExitThread cannot be the clone and exit of standIn above: a thread the C library did not make has none, and the
// code's thread-local data (Inst::tls) would be another thread's. Here CreateThread asks the C library for the thread
// (pthread_create, then pthread_detach: nobody joins it; the program's own code waits on its done word) and ExitThread
// ends it by returning from the thread's first function, which the C library's thread start called, so the C library
// frees the thread. The thread's first function, __okay_standin_thread_main(record), keeps its stack pointer in the
// thread-local word kStandInExitRsp, frees the record (start and param, 16 bytes of a page from mmap), calls
// start(param) the Microsoft way and returns 0; ExitThread loads that stack pointer back and jumps to its end. A
// thread "handle" is 2^41 + 1 (CloseHandle's stand-in gives TRUE for anything). Encodings from the Intel SDM vol. 2;
// pthread_create and pthread_detach as POSIX describes them; Linux mmap 9, munmap 11.
const char* const kStandInExitRsp = "__okay_standin_exit_rsp";
const char* const kStandInThreadMain = "__okay_standin_thread_main";

bool standInThreadForObject(Image& im, const std::string& name) {
    auto bytes = [&](std::initializer_list<unsigned> b) {
        for (unsigned c : b) u8(im, c);
    };
    const std::string done = std::string(kStandInThreadMain) + ".done";
    if (name == "CreateThread") {
        const std::string fail = "CreateThread.fail";
        std::size_t at = im.bytes.size();
        im.labels[name] = at;
        note(im, [] { return std::string("stand-in for CreateThread (pthread_create)"); });
        for (unsigned char c : kCheck) u8(im, c);
        // push rsi; push rdi; push rbx; sub rsp, 16 (16-aligned; [rsp] the pthread_t). The shadow slots of the entry
        // rsp E are at E + 8 .. E + 48, here rsp + 48 .. rsp + 88: start at rsp + 64, param at + 72, lpThreadId at + 88.
        bytes({0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x10});
        // mmap(0, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0)
        bytes({0x31, 0xFF, 0xBE, 0x00, 0x10, 0x00, 0x00, 0xBA, 0x03, 0x00, 0x00, 0x00, 0x41, 0xBA, 0x22, 0x00, 0x00, 0x00,
               0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x45, 0x31, 0xC9, 0xB8, 0x09, 0x00, 0x00, 0x00, 0x0F, 0x05});
        bytes({0x48, 0x85, 0xC0});  // test rax, rax
        jccRel(im, 0x8, fail);      // js fail
        // mov rbx, rax; mov rax, [rsp+64]; mov [rbx], rax; mov rax, [rsp+72]; mov [rbx+8], rax
        bytes({0x48, 0x89, 0xC3, 0x48, 0x8B, 0x44, 0x24, 0x40, 0x48, 0x89, 0x03, 0x48, 0x8B, 0x44, 0x24, 0x48, 0x48, 0x89,
               0x43, 0x08});
        // pthread_create(&t (rsp), NULL, __okay_standin_thread_main, record)
        bytes({0x48, 0x89, 0xE7, 0x31, 0xF6, 0x48, 0x8D, 0x15});
        rel32(im, kStandInThreadMain, FixKind::Pc32);
        bytes({0x48, 0x89, 0xD9, 0xE8});
        rel32(im, "pthread_create", FixKind::Plt32);
        bytes({0x85, 0xC0});  // test eax, eax
        jneRel(im, fail);
        bytes({0x48, 0x8B, 0x3C, 0x24, 0xE8});  // mov rdi, [rsp]; call pthread_detach
        rel32(im, "pthread_detach", FixKind::Plt32);
        // lpThreadId: 1 when given; the handle 2^41 + 1
        bytes({0x48, 0x8B, 0x4C, 0x24, 0x58, 0x48, 0x85, 0xC9, 0x74, 0x06, 0xC7, 0x01, 0x01, 0x00, 0x00, 0x00,
               0x48, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00});
        bytes({0x48, 0x83, 0xC4, 0x10, 0x5B, 0x5F, 0x5E, 0xC3});
        im.labels[fail] = im.bytes.size();
        bytes({0x31, 0xC0, 0x48, 0x83, 0xC4, 0x10, 0x5B, 0x5F, 0x5E, 0xC3});
        codeSymbol(im, name, at, im.bytes.size(), false);
        // The thread's first function (System V, the record in rdi), called by the C library's thread start.
        at = im.bytes.size();
        im.labels[kStandInThreadMain] = at;
        note(im, [] { return std::string("the first function of a stand-in thread"); });
        // push rbp, rbx, r12-r15; sub rsp, 8 (16-aligned); mov rbx, rdi
        bytes({0x55, 0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x08, 0x48, 0x89, 0xFB});
        leaTls(im, Rax, kStandInExitRsp);
        bytes({0x48, 0x89, 0x20});  // mov [rax], rsp
        // mov r12, [rbx]; mov r13, [rbx+8]; munmap(record, 4096)
        bytes({0x4C, 0x8B, 0x23, 0x4C, 0x8B, 0x6B, 0x08, 0x48, 0x89, 0xDF, 0xBE, 0x00, 0x10, 0x00, 0x00, 0xB8, 0x0B, 0x00,
               0x00, 0x00, 0x0F, 0x05});
        // mov rcx, r13; sub rsp, 32 (the shadow space); call r12; add rsp, 32
        bytes({0x4C, 0x89, 0xE9, 0x48, 0x83, 0xEC, 0x20, 0x41, 0xFF, 0xD4, 0x48, 0x83, 0xC4, 0x20});
        im.labels[done] = im.bytes.size();
        // add rsp, 8; pop r15, r14, r13, r12, rbx, rbp; xor eax, eax; ret
        bytes({0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5B, 0x5D, 0x31, 0xC0, 0xC3});
        codeSymbol(im, kStandInThreadMain, at, im.bytes.size(), true);
        return true;
    }
    if (name == "ExitThread") {
        std::size_t at = im.bytes.size();
        im.labels[name] = at;
        note(im, [] { return std::string("stand-in for ExitThread (back to the thread's first function)"); });
        for (unsigned char c : kCheck) u8(im, c);
        leaTls(im, Rax, kStandInExitRsp);
        bytes({0x48, 0x8B, 0x20});  // mov rsp, [rax]
        jmpRel(im, done);
        codeSymbol(im, name, at, im.bytes.size(), false);
        return true;
    }
    return false;
}

// The code and data of a systemVInside program in `im`: the functions, the adapters, (for standInElf) the stand-ins and
// the pre-start, then _start, the trace table and the data. `entry` is where execution starts.
bool systemVImage(const Module& m, const PeOptions& options, bool standIns, Image& im, std::size_t& entry,
                  std::string& error) {
    bool exitImported = false;
    for (const std::string& n : options.imports) exitImported = exitImported || n == "ExitProcess";
    if (!exitImported) {
        error = "a System V program for Windows needs ExitProcess among its imports";
        return false;
    }
    for (const Function& f : m.funcs) selectFunction(im, f, Target::SysVOnWindows);
    if (im.bad) {
        error = im.why;
        return false;
    }
    for (const std::string& n : options.imports) {
        auto a = options.importArgs.find(n);
        adapter(im, n, a == options.importArgs.end() ? 0 : a->second);
    }
    if (standIns) {
        for (const std::string& n : options.imports)
            if (!standIn(im, n, defines(m, kStandInPrefix + n))) {
                error = "no Linux stand-in for " + n;
                return false;
            }
    }
    // Linux starts a program with rsp 16-aligned, Windows with rsp 8 mod 16 (as after a call): the pre-start of the
    // stand-in program makes the second out of the first.
    std::size_t preStart = im.bytes.size();
    if (standIns) {
        if (defines(m, kStandInStart)) {
            movReg(im, Rdi, Rsp);  // the stack Linux started the program with: argc, argv, 0, the environment, 0
            callRel(im, kStandInStart);
        }
        aluImm(im, Rsp, 8, 5);
        jmpRel(im, "_start");
    }
    std::size_t start = 0;
    std::vector<std::string> inits, finis;
    if (!beginStart(im, error, start, inits, finis)) return false;
    entry = standIns ? preStart : start;
    note(im, [] { return std::string("xor ebp, ebp"); });
    u8(im, 0x31);
    u8(im, 0xED);
    aluImm(im, Rsp, 8, 5);
    for (const std::string& n : inits) callRel(im, n);
    callRel(im, "main");
    movReg(im, Rbx, Rax);  // main's result, kept across the fini calls (rbx is callee-saved)
    for (const std::string& n : finis) callRel(im, n);
    movReg(im, Rdi, Rbx);
    callRel(im, std::string(kWin64AdapterPrefix) + "ExitProcess");
    note(im, [] { return std::string("int3"); });
    u8(im, 0xCC);  // ExitProcess does not come back
    std::size_t codeEnd = im.bytes.size();
    Image::Pub p;  // a symbol, not a function: the trace stops at main
    p.name = "_start";
    p.off = start;
    p.sec = 1;
    p.size = static_cast<int>(codeEnd - start);
    im.pubs.push_back(p);
    while (im.bytes.size() % 16) u8(im, 0xCC);
    im.textEnd = im.bytes.size();
    Module data = withTraceTable(im, m, start, codeEnd);
    layoutData(im, data);
    return true;
}

}  // namespace

std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options) {
    std::vector<unsigned char> pdb;
    PeOptions o = options;
    o.pdbPath.clear();
    return peExecutable(m, error, o, pdb);
}

std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options,
                                        std::vector<unsigned char>& pdb) {
    pdb.clear();
    if (!defines(m, "main")) {
        error = "missing main";
        return {};
    }
    if (!options.systemVInside) return peExecutable(m, error);
    Image im;
    im.debugTypes = m.debugTypes;  // for the PDB (obj/pdb.hpp); the selector records the functions and variables
    std::size_t entry = 0;
    if (!systemVImage(m, options, false, im, entry, error)) return {};
    if (!resolveLocal(im)) {
        error = im.why;
        return {};
    }
    // The unwind tables (.pdata, .xdata), as an object for a C++ program has them: a debugger walks the stack with them
    // (without them it takes every function for a leaf and stops at the first frame), and so does the system's unwinder.
    CoffUnwind unwind;
    if (!unwindTables(im, unwind, error)) return {};
    std::vector<unsigned char> object = writeCoffObject(im, unwind);
    std::vector<PeImport> imports;
    for (const std::string& n : options.imports) {
        auto dll = options.importDlls.find(n);
        imports.push_back({dll == options.importDlls.end() ? "kernel32.dll" : dll->second, n});
    }
    if (options.pdbPath.empty()) return linkPe({object}, imports, "_start", error, options.stackReserve);
    // The PDB's GUID comes from the object and the PDB's name, so the same build gives the same files.
    PeDebugRecord rec;
    rec.pdbPath = options.pdbPath;
    std::vector<unsigned char> seed = object;
    seed.insert(seed.end(), options.pdbPath.begin(), options.pdbPath.end());
    pdbGuidOf(seed, rec.guid);
    std::string map;
    std::vector<unsigned char> exe = linkPe({object}, imports, "_start", error, options.stackReserve, &rec, &map);
    if (exe.empty()) return exe;
    // Where the object's code landed: okay-link's map has a "piece .text <rva> <size> <object> .text" line for it.
    PdbInput in;
    bool found = false;
    std::size_t at = 0;
    while (!found && at < map.size()) {
        std::size_t end = map.find('\n', at);
        if (end == std::string::npos) end = map.size();
        const std::string line = map.substr(at, end - at);
        at = end + 1;
        if (line.compare(0, 12, "piece .text ") != 0 || line.size() < 6 || line.compare(line.size() - 6, 6, " .text") != 0)
            continue;
        in.codeRva = static_cast<std::uint32_t>(std::stoul(line.substr(12, 8), nullptr, 16));
        found = true;
    }
    // The PE's section table ("PE Format": e_lfanew at 0x3C, the 20-byte COFF header after "PE\0\0", its section count
    // at +2 and optional header size at +16, then 40 bytes per section).
    auto rd = [&](std::size_t p, int n) {
        std::uint32_t v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<std::uint32_t>(exe[p + static_cast<std::size_t>(i)]) << (8 * i);
        return v;
    };
    if (!found || exe.size() < 0x40) {
        error = "okay-link's map does not say where the code is";
        return {};
    }
    const std::size_t pe = rd(0x3C, 4);
    const std::size_t count = rd(pe + 6, 2);
    const std::size_t table = pe + 24 + rd(pe + 20, 2);
    if (table + 40 * count > exe.size()) {
        error = "the PE file's section table is cut short";
        return {};
    }
    in.sectionHeaders.assign(exe.begin() + static_cast<std::ptrdiff_t>(table),
                             exe.begin() + static_cast<std::ptrdiff_t>(table + 40 * count));
    in.image = &im;
    in.codeEnd = im.textEnd;
    for (std::string f : m.files) {
        if (!options.pdbSourceDir.empty() && !f.empty() && f[0] != '/' && f[0] != '\\' &&
            !(f.size() > 1 && f[1] == ':')) {
            while (f.compare(0, 2, "./") == 0 || f.compare(0, 2, ".\\") == 0) f = f.substr(2);
            const char sep = options.pdbSourceDir.find('\\') != std::string::npos ? '\\' : '/';
            std::string dir = options.pdbSourceDir;
            if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += sep;
            if (sep == '\\')
                for (char& c : f)
                    if (c == '/') c = '\\';
            f = dir + f;
        }
        in.files.push_back(f);
    }
    in.moduleName = in.files.empty() ? std::string("program") : in.files[0];
    for (int i = 0; i < 16; ++i) in.guid[i] = rec.guid[i];
    in.age = rec.age;
    in.signature = static_cast<std::uint32_t>(rec.guid[0]) | static_cast<std::uint32_t>(rec.guid[1]) << 8 |
                   static_cast<std::uint32_t>(rec.guid[2]) << 16 | static_cast<std::uint32_t>(rec.guid[3]) << 24;
    pdb = writePdb(in, error);
    if (pdb.empty()) return {};
    return exe;
}

std::vector<unsigned char> standInElf(const Module& m, std::string& error, const PeOptions& options) {
    if (!defines(m, "main")) {
        error = "missing main";
        return {};
    }
    Image im;
    std::size_t entry = 0;
    if (!systemVImage(m, options, true, im, entry, error)) return {};
    if (!resolveAll(im)) {
        error = im.why;
        return {};
    }
    return writeElfExecutable(im.bytes, entry);
}

namespace {

// One UNWIND_INFO of frame `f` (unwindTables): as a prologue (codes at their offsets) or not (prologue size 0), with
// `extra` more bytes allocated (a call's pushed stack arguments).
bool unwindInfo(const Image::Frame& f, bool asPrologue, int extra, std::vector<unsigned char>& out, std::string& error) {
    const bool fits = asPrologue && f.prologEnd - f.start <= 255;
    auto at = [&](std::size_t end) { return static_cast<std::uint8_t>(fits ? end - f.start : 0); };
    okayms::UnwindPrologue p;
    p.size = at(f.prologEnd);
    int stage = 0;  // the order okay-ms's encoder describes: pushes, then one allocation, then saves
    for (const Image::FrameStep& s : f.prolog) {
        if (s.kind == Image::FrameStep::Push && stage == 0) {
            p.pushes.push_back({static_cast<std::uint8_t>(s.reg), at(s.end)});
        } else if (s.kind == Image::FrameStep::Alloc && stage == 0) {
            p.alloc = static_cast<std::uint32_t>(s.bytes);
            p.alloc_at = at(s.end);
            stage = 1;
        } else if (s.kind == Image::FrameStep::SaveGp || s.kind == Image::FrameStep::SaveXmm) {
            stage = 1;
            p.saves.push_back({static_cast<std::uint8_t>(s.reg), at(s.end), static_cast<std::uint32_t>(s.bytes + extra),
                               s.kind == Image::FrameStep::SaveXmm});
        } else {
            error = "a prologue the unwind codes do not describe";
            return false;
        }
    }
    if (extra > 0) {
        // No code before the saves moves the stack pointer, so they are found from the same one whichever way an
        // unwinder measures them; the allocation is that much bigger.
        if (p.alloc == 0) p.alloc_at = p.pushes.empty() ? 0 : p.pushes.back().at;
        p.alloc += static_cast<std::uint32_t>(extra);
    }
    auto r = okayms::encode_unwind(p);
    if (!r.ok()) {
        error = r.error;
        return false;
    }
    out = r.value;
    return true;
}

// The code and data of a System V object for Windows (WindowsObjectOptions): the functions, an adapter per import
// (through its __imp_ pointer), the Microsoft x64 entry of each export and, for the stand-in object, the stand-ins and
// their pointers. No start code: the C or C++ program owns main.
bool systemVObjectImage(const Module& m, const WindowsObjectOptions& options, bool standIns, Image& im, std::string& error) {
    im.coffTls = !standIns;  // thread-local data: COFF's .tls$ and _tls_index, or (stand-ins) ELF's initial exec
    for (const Function& f : m.funcs) selectFunction(im, f, Target::SysVOnWindows);
    if (im.bad) {
        error = im.why;
        return false;
    }
    Module data = m;
    for (const std::string& n : options.imports) {
        // no stand-in: a call of it fails to link (undefined name)
        if (standIns && !standInThreadForObject(im, n) && !standIn(im, n, false)) continue;
        if (standIns && n == "CreateThread") {
            Global g;  // the stack pointer ExitThread's stand-in goes back to, one per thread
            g.name = kStandInExitRsp;
            g.localSym = true;
            g.tls = true;
            g.size = 8;
            g.bytes.assign(8, 0);
            data.globals.push_back(g);
        }
        auto a = options.importArgs.find(n);
        adapter(im, n, a == options.importArgs.end() ? 0 : a->second, true);
        if (standIns) {
            Global g;  // what kernel32's import address table holds in the real program: the function's address
            g.name = kImportPointerPrefix + n;
            g.localSym = true;
            g.size = 8;
            g.bytes.assign(8, 0);
            g.relocs.push_back({0, n});
            data.globals.push_back(g);
        }
    }
    for (const WindowsObjectOptions::Export& e : options.exports) exportEntry(im, e.name, e.body, e.slots);
    while (im.bytes.size() % 16) u8(im, 0xCC);
    im.textEnd = im.bytes.size();
    layoutData(im, data);
    if (!resolveLocal(im)) {
        error = im.why;
        return false;
    }
    return true;
}

}  // namespace

bool unwindTables(const Image& im, CoffUnwind& u, std::string& error) {
    auto add = [&](const std::vector<unsigned char>& info) {
        auto at = static_cast<std::uint32_t>(u.xdata.size());
        u.xdata.insert(u.xdata.end(), info.begin(), info.end());
        while (u.xdata.size() % 4) u.xdata.push_back(0);
        return at;
    };
    std::vector<Image::Frame> frames = im.frames;
    std::sort(frames.begin(), frames.end(), [](const Image::Frame& a, const Image::Frame& b) { return a.start < b.start; });
    for (const Image::Frame& f : frames) {
        if (f.end <= f.start) continue;
        std::vector<Image::FrameAdjust> adjusts = f.adjusts;
        std::sort(adjusts.begin(), adjusts.end(),
                  [](const Image::FrameAdjust& a, const Image::FrameAdjust& b) { return a.from < b.from; });
        std::vector<unsigned char> info;
        if (!unwindInfo(f, true, 0, info, error)) return false;
        const std::uint32_t prologue = add(info);
        std::uint32_t body = 0;
        bool haveBody = false;
        std::map<int, std::uint32_t> withExtra;
        bool first = true;
        auto stretch = [&](std::size_t from, std::size_t to, int extra) {
            if (to <= from) return true;
            std::uint32_t id = 0;
            if (extra > 0) {
                auto it = withExtra.find(extra);
                if (it == withExtra.end()) {
                    if (!unwindInfo(f, false, extra, info, error)) return false;
                    it = withExtra.emplace(extra, add(info)).first;
                }
                id = it->second;
            } else if (first) {
                id = prologue;
            } else {
                if (!haveBody) {
                    if (!unwindInfo(f, false, 0, info, error)) return false;
                    body = add(info);
                    haveBody = true;
                }
                id = body;
            }
            first = false;
            u.pdata.push_back({static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(to), id});
            return true;
        };
        std::size_t at = f.start;
        for (const Image::FrameAdjust& a : adjusts) {
            if (a.from < at || a.to > f.end || a.to <= a.from) continue;  // not inside the rest of this function
            if (!stretch(at, a.from, 0) || !stretch(a.from, a.to, a.bytes)) return false;
            at = a.to;
        }
        if (!stretch(at, f.end, 0)) return false;
    }
    return true;
}

std::vector<unsigned char> coffObject(const Module& m, std::string& error, const WindowsObjectOptions& options) {
    Image im;
    if (!systemVObjectImage(m, options, false, im, error)) return {};
    CoffUnwind unwind;
    if (!unwindTables(im, unwind, error)) return {};
    std::vector<unsigned char> out = writeCoffObject(im, unwind);
    if (out.empty()) error = "an object with unwind tables needs code";
    return out;
}

std::vector<unsigned char> standInObject(const Module& m, std::string& error, const WindowsObjectOptions& options) {
    Image im;
    im.noteGnuStack = true;
    if (!systemVObjectImage(m, options, true, im, error)) return {};
    return writeElfObject(im);
}

}  // namespace x64
}  // namespace okaycodegen
