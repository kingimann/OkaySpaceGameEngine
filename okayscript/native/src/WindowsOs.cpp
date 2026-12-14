// The operating system layer of a windows-x64 program (WindowsOs.hpp), in OkayCodegen IR. Each function does the job of
// one Linux system call of okay.arch.linux_x64 (Target.hpp) with kernel32 functions, reached through OkayCodegen's
// System V adapters `__okay_win_<Name>` (x64/windows_pe.hpp). The kernel32 functions and their arguments are from
// Microsoft's Win32 API documentation (GetStdHandle, WriteFile, ReadFile, GetLastError, GetCurrentProcessId,
// ExitProcess, VirtualAlloc, VirtualFree); the results follow the Linux calls' meaning (a byte count, or a negative error number: EIO 5, EBADF 9).
// Our own code.
#include "WindowsOs.hpp"

#include "ir/build.hpp"
#include "x64/windows_pe.hpp"

#include <set>

namespace okayscript {
namespace native {
namespace {

using namespace okaycodegen::build;
using okaycodegen::Function;
using okaycodegen::Inst;
using Op = Inst::Op;

const std::string kWin = okaycodegen::x64::kWin64AdapterPrefix;

Inst Load(int dst, int address, int width) {
    Inst i = op(Op::Load, dst, v(address));
    i.extra = width;
    i.uns = true;
    return i;
}

// dst = the low 32 bits of src, zero-extended (a BOOL or a DWORD result: the upper half of rax is not defined).
Inst Low32(int dst, int src) {
    Inst i = op(Op::Mov, dst, v(src));
    i.extra = 4;
    i.uns = true;
    return i;
}

Inst Unsigned(Inst i) {
    i.uns = true;
    return i;
}

// __okay_os_write(fd, buffer, count) and __okay_os_read(fd, buffer, count): WriteFile or ReadFile of at most 1 GiB (a
// DWORD count; the callers go on with the rest), the count done, or -EIO. A read that fails with ERROR_BROKEN_PIPE
// (109: the writer of a pipe is gone) is the end of the input, 0, as read(2) says.
Function ReadOrWrite(bool write) {
    // v0 fd, v1 buffer, v2 count, v3 out of range, v4 handle, v5 scratch, v6 count asked, v7 done (DWORD), v8 ok,
    // v9 result, v10 last error
    const std::string api = write ? "WriteFile" : "ReadFile";
    std::vector<okaycodegen::Block> blocks = {
        block("entry", {op(Op::Local, 7, n(8)), store(v(7), n(0), 8), op(Op::Clt, 3, v(0), n(0)),
                        br(v(3), "bad", "high")}),
        block("high", {op(Op::Cgt, 3, v(0), n(2)), br(v(3), "bad", "go")}),
        // the handle of descriptor fd: GetStdHandle(-10 - fd), STD_INPUT_HANDLE -10, STD_OUTPUT_HANDLE -11,
        // STD_ERROR_HANDLE -12 (other descriptors went to "bad": -EBADF)
        block("go", {op(Op::Sub, 5, n(-10), v(0)), call(kWin + "GetStdHandle", 4, {v(5)}), op(Op::Mov, 6, v(2)),
                     Unsigned(op(Op::Cgt, 3, v(2), n(0x40000000))), br(v(3), "clamp", "call")}),
        block("clamp", {op(Op::Mov, 6, n(0x40000000)), jmp("call")}),
        block("call", {call(kWin + api, 8, {v(4), v(1), v(6), v(7), n(0)}), Low32(8, 8), br(v(8), "ok", "failed")}),
        block("ok", {Load(9, 7, 4), ret(v(9))}),
    };
    if (write) {
        blocks.push_back(block("failed", {ret(n(-5))}));
    } else {
        blocks.push_back(block("failed", {call(kWin + "GetLastError", 10, {}), Low32(10, 10),
                                          op(Op::Ceq, 3, v(10), n(109)), br(v(3), "eof", "error")}));
        blocks.push_back(block("eof", {ret(n(0))}));
        blocks.push_back(block("error", {ret(n(-5))}));
    }
    blocks.push_back(block("bad", {ret(n(-9))}));
    return func(write ? "__okay_os_write" : "__okay_os_read", 3, std::move(blocks));
}

// __okay_os_writev(fd, iov, count): each { base, length } in turn through __okay_os_write, as writev(2): the total, or
// the error of the first piece; it stops early when a piece was not written whole.
Function WriteV() {
    // v0 fd, v1 iov, v2 count, v3 total, v4 index, v5 test, v6 piece address, v7 base, v8 length, v9 written
    return func("__okay_os_writev", 3,
                {block("entry", {op(Op::Mov, 3, n(0)), op(Op::Mov, 4, n(0)), jmp("loop")}),
                 block("loop", {op(Op::Clt, 5, v(4), v(2)), br(v(5), "body", "done")}),
                 block("body", {op(Op::Mul, 6, v(4), n(16)), op(Op::Add, 6, v(1), v(6)), Load(7, 6, 8),
                                op(Op::Add, 6, v(6), n(8)), Load(8, 6, 8),
                                call("__okay_os_write", 9, {v(0), v(7), v(8)}), op(Op::Clt, 5, v(9), n(0)),
                                br(v(5), "error", "good")}),
                 block("error", {op(Op::Cgt, 5, v(3), n(0)), br(v(5), "done", "fail")}),
                 block("fail", {ret(v(9))}),
                 block("good", {op(Op::Add, 3, v(3), v(9)), op(Op::Clt, 5, v(9), v(8)), br(v(5), "done", "next")}),
                 block("next", {op(Op::Add, 4, v(4), n(1)), jmp("loop")}),
                 block("done", {ret(v(3))})});
}

// ---- threads (design note 30), from Microsoft's Win32 reference pages of CreateThread, ExitThread, CloseHandle,
// TlsAlloc, TlsGetValue, TlsSetValue, SwitchToThread, VirtualProtect, AcquireSRWLockExclusive, ReleaseSRWLockExclusive,
// SleepConditionVariableSRW and WakeAllConditionVariable, QueryPerformanceCounter and QueryPerformanceFrequency (all
// kernel32.dll).
const char* const kFutexTable = "__okay_os_futex_table";  // 64 buckets of { SRWLOCK, CONDITION_VARIABLE }, zeros to start
const char* const kTlsSlot = "__okay_os_tls_slot";        // TlsAlloc's index + 1, or 0 before the first set

Inst Sym(int dst, const std::string& name) {
    Inst i = op(Op::LeaSym, dst, n(0));
    i.func = name;
    return i;
}

// __okay_os_futex(addr, op, value, timeout, -, -): Linux futex(2)'s FUTEX_WAIT and FUTEX_WAKE (private or not) done with
// a slim reader/writer lock and a condition variable per bucket of addresses. A waiter takes its bucket's lock, sleeps
// only if the 32-bit word at addr still holds `value` (SleepConditionVariableSRW lets the lock go and sleeps in one step),
// so a waker, which changes the word first and then takes the same lock to wake the bucket, cannot be missed. A wake
// wakes the whole bucket: a woken waiter whose word did not change waits again, as futex callers must anyway. A wait
// with a timeout (a relative timespec at v3, as FUTEX_WAIT takes it; 2026-12-05, okay.sync's timed waits) sleeps at most
// that many milliseconds, rounded up (SleepConditionVariableSRW's dwMilliseconds, below INFINITE); when it comes back
// FALSE (the time ran out) the result is -ETIMEDOUT (-110), as futex(2) gives. 0, or -ENOSYS (-38) for another operation.
Function Futex() {
    // v0 addr, v1 op, v2 value, v3 timeout (0: none), v4, v5 unused, v6 kind, v7 test, v8 bucket, v9 cv, v10 word,
    // v11 value's low 32 bits, v12 milliseconds, v13 seconds, v14 nanoseconds, v15 slept (BOOL)
    return func("__okay_os_futex", 6,
                {block("entry", {op(Op::And, 6, v(1), n(127)), Sym(8, kFutexTable), op(Op::Shr, 7, v(0), n(2)),
                                 op(Op::And, 7, v(7), n(63)), op(Op::Mul, 7, v(7), n(16)), op(Op::Add, 8, v(8), v(7)),
                                 op(Op::Add, 9, v(8), n(8)), op(Op::Ceq, 7, v(6), n(0)), br(v(7), "wait", "other")}),
                 block("wait", {call(kWin + "AcquireSRWLockExclusive", -1, {v(8)}), Load(10, 0, 4),
                                op(Op::And, 11, v(2), n(0xFFFFFFFFLL)), op(Op::Ceq, 7, v(10), v(11)),
                                br(v(7), "sleep", "done")}),
                 block("sleep", {op(Op::Mov, 12, n(0xFFFFFFFFLL)), br(v(3), "timed", "call")}),
                 block("timed", {Load(13, 3, 8), op(Op::Add, 14, v(3), n(8)), Load(14, 14, 8), op(Op::Mul, 13, v(13), n(1000)),
                                 op(Op::Add, 14, v(14), n(999999)), op(Op::Div, 14, v(14), n(1000000)),
                                 op(Op::Add, 12, v(13), v(14)), Unsigned(op(Op::Cgt, 7, v(12), n(0xFFFFFFFELL))),
                                 br(v(7), "clamp", "call")}),
                 block("clamp", {op(Op::Mov, 12, n(0xFFFFFFFELL)), jmp("call")}),
                 block("call", {call(kWin + "SleepConditionVariableSRW", 15, {v(9), v(8), v(12), n(0)}), Low32(15, 15),
                                br(v(15), "done", "late")}),
                 block("late", {call(kWin + "ReleaseSRWLockExclusive", -1, {v(8)}), ret(n(-110))}),
                 block("done", {call(kWin + "ReleaseSRWLockExclusive", -1, {v(8)}), ret(n(0))}),
                 block("other", {op(Op::Ceq, 7, v(6), n(1)), br(v(7), "wake", "bad")}),
                 block("wake", {call(kWin + "AcquireSRWLockExclusive", -1, {v(8)}),
                                call(kWin + "WakeAllConditionVariable", -1, {v(9)}), jmp("done")}),
                 block("bad", {ret(n(-38))})});
}

std::vector<Function> ThreadFunctions() {
    std::vector<Function> fs;
    fs.push_back(Futex());
    // __okay_os_yield(): SwitchToThread(); 0, as sched_yield(2).
    fs.push_back(func("__okay_os_yield", 0, {block("entry", {call(kWin + "SwitchToThread", -1, {}), ret(n(0))})}));
    // __okay_os_mprotect(addr, length, prot): VirtualProtect with PAGE_NOACCESS (1) for PROT_NONE, else
    // PAGE_READWRITE (4); 0, or -EINVAL (-22).
    fs.push_back(func("__okay_os_mprotect", 3,
                      {block("entry", {op(Op::Local, 3, n(8)), op(Op::Ceq, 4, v(2), n(0)), op(Op::Mov, 5, n(4)),
                                       br(v(4), "none", "call")}),
                       block("none", {op(Op::Mov, 5, n(1)), jmp("call")}),
                       block("call", {call(kWin + "VirtualProtect", 6, {v(0), v(1), v(5), v(3)}), Low32(6, 6),
                                      br(v(6), "ok", "bad")}),
                       block("ok", {ret(n(0))}), block("bad", {ret(n(-22))})}));
    // __okay_os_tp_get(): the thread pointer, kept in one TLS slot; 0 before the first __okay_os_tp_set.
    fs.push_back(func("__okay_os_tp_get", 0,
                      {block("entry", {Sym(0, kTlsSlot), Load(1, 0, 8), br(v(1), "get", "none")}),
                       block("get", {op(Op::Sub, 2, v(1), n(1)), call(kWin + "TlsGetValue", 3, {v(2)}), ret(v(3))}),
                       block("none", {ret(n(0))})}));
    // __okay_os_tp_set(block): the slot is made on the first call (the main thread's, before any other thread runs).
    fs.push_back(func("__okay_os_tp_set", 1,
                      {block("entry", {Sym(1, kTlsSlot), Load(2, 1, 8), br(v(2), "set", "make")}),
                       block("make", {call(kWin + "TlsAlloc", 3, {}), Low32(3, 3), op(Op::Add, 2, v(3), n(1)),
                                      store(v(1), v(2), 8), jmp("set")}),
                       block("set", {op(Op::Sub, 4, v(2), n(1)), call(kWin + "TlsSetValue", -1, {v(4), v(0)}),
                                     ret(n(0))})}));
    // __okay_os_thread_start(entry, block): CreateThread(NULL, 0 (the program's stack size), entry, block, 0, NULL)
    // runs entry(block) on a new thread; the handle is closed at once (the thread runs on; it is joined through its
    // block, okay.thread). 1, or -EAGAIN (-11).
    fs.push_back(func("__okay_os_thread_start", 2,
                      {block("entry", {call(kWin + "CreateThread", 2, {n(0), n(0), v(0), v(1), n(0), n(0)}),
                                       br(v(2), "ok", "bad")}),
                       block("ok", {call(kWin + "CloseHandle", -1, {v(2)}), ret(n(1))}), block("bad", {ret(n(-11))})}));
    // __okay_os_clock_gettime(clock, ts): CLOCK_MONOTONIC (1) from QueryPerformanceCounter and QueryPerformanceFrequency
    // (ticks split into whole seconds and the rest, so ticks * 10^9 cannot overflow), as clock_gettime(2) fills a
    // timespec; 0, or -EINVAL (-22) for another clock. For okay.sync's timed waits (2026-12-05).
    // v0 clock, v1 ts, v2 count's slot, v3 frequency's slot, v4 test, v5 count, v6 frequency, v7 seconds, v8 rest
    fs.push_back(func("__okay_os_clock_gettime", 2,
                      {block("entry", {op(Op::Ceq, 4, v(0), n(1)), br(v(4), "go", "bad")}),
                       block("go", {op(Op::Local, 2, n(8)), op(Op::Local, 3, n(8)), store(v(2), n(0), 8),
                                    store(v(3), n(1), 8), call(kWin + "QueryPerformanceCounter", -1, {v(2)}),
                                    call(kWin + "QueryPerformanceFrequency", -1, {v(3)}), Load(5, 2, 8), Load(6, 3, 8),
                                    op(Op::Div, 7, v(5), v(6)), op(Op::Mod, 8, v(5), v(6)),
                                    op(Op::Mul, 8, v(8), n(1000000000)), op(Op::Div, 8, v(8), v(6)), store(v(1), v(7), 8),
                                    op(Op::Add, 4, v(1), n(8)), store(v(4), v(8), 8), ret(n(0))}),
                       block("bad", {ret(n(-22))})}));
    // __okay_os_thread_exit(code): ExitThread(code); it does not come back.
    fs.push_back(func("__okay_os_thread_exit", 1,
                      {block("entry", {call(kWin + "ExitThread", -1, {v(0)}), ret(n(0))})}));
    return fs;
}

}  // namespace

std::vector<okaycodegen::Global> WindowsOsGlobals(bool threads) {
    std::vector<okaycodegen::Global> gs;
    if (!threads) return gs;
    okaycodegen::Global t;
    t.name = kFutexTable;
    t.localSym = true;
    t.size = 64 * 16;
    t.bytes.assign(static_cast<std::size_t>(t.size), 0);
    gs.push_back(t);
    okaycodegen::Global slot;
    slot.name = kTlsSlot;
    slot.localSym = true;
    slot.size = 8;
    slot.bytes.assign(8, 0);
    gs.push_back(slot);
    return gs;
}

std::vector<okaycodegen::Function> WindowsOsFunctions(bool threads) {
    std::vector<Function> fs;
    fs.push_back(ReadOrWrite(true));
    fs.push_back(ReadOrWrite(false));
    fs.push_back(WriteV());
    // __okay_os_exit(code): ExitProcess(code); it does not come back.
    fs.push_back(func("__okay_os_exit", 1, {block("entry", {call(kWin + "ExitProcess", -1, {v(0)}), ret(n(0))})}));
    // __okay_os_getpid(): GetCurrentProcessId(), a DWORD.
    fs.push_back(func("__okay_os_getpid", 0,
                      {block("entry", {call(kWin + "GetCurrentProcessId", 0, {}), Low32(0, 0), ret(v(0))})}));
    // __okay_os_mmap(addr, length, prot, flags, fd, offset), for okay.mem's pages only (an anonymous read-write
    // mapping): VirtualAlloc(NULL, length, MEM_COMMIT | MEM_RESERVE 0x3000, PAGE_READWRITE 4); the address, or -ENOMEM
    // (-12) as mmap(2) gives when there is no memory. The pages start as zeros, as an anonymous mapping's do.
    fs.push_back(func("__okay_os_mmap", 6,
                      {block("entry", {call(kWin + "VirtualAlloc", 6, {n(0), v(1), n(0x3000), n(4)}),
                                       op(Op::Ceq, 7, v(6), n(0)), br(v(7), "none", "ok")}),
                       block("ok", {ret(v(6))}), block("none", {ret(n(-12))})}));
    // __okay_os_munmap(addr, length): VirtualFree(addr, 0, MEM_RELEASE 0x8000) frees the whole allocation VirtualAlloc
    // made (okay.mem releases only whole mappings); 0, or -EINVAL (-22).
    fs.push_back(func("__okay_os_munmap", 2,
                      {block("entry", {call(kWin + "VirtualFree", 2, {v(0), n(0), n(0x8000)}), Low32(2, 2),
                                       br(v(2), "ok", "bad")}),
                       block("ok", {ret(n(0))}), block("bad", {ret(n(-22))})}));
    if (threads)
        for (Function& f : ThreadFunctions()) fs.push_back(std::move(f));
    return fs;
}

const std::vector<std::string>& WindowsImports(bool threads) {
    static const std::vector<std::string> names = {"GetStdHandle", "WriteFile",           "ReadFile",
                                                   "GetLastError", "GetCurrentProcessId", "ExitProcess",
                                                   "VirtualAlloc", "VirtualFree"};
    static const std::vector<std::string> withThreads = [] {
        std::vector<std::string> all = names;
        for (const char* n : {"AcquireSRWLockExclusive", "ReleaseSRWLockExclusive", "SleepConditionVariableSRW",
                              "WakeAllConditionVariable", "SwitchToThread", "VirtualProtect", "TlsAlloc", "TlsGetValue",
                              "TlsSetValue", "CreateThread", "CloseHandle", "ExitThread", "QueryPerformanceCounter",
                              "QueryPerformanceFrequency"})
            all.push_back(n);
        return all;
    }();
    return threads ? withThreads : names;
}

const char* WindowsImportDll(const std::string& name) {
    // Winsock 2 (Microsoft's Winsock reference: each of these is exported by ws2_32.dll), what okay.net.layer's Windows
    // file (okayscript/okay/net/windows.okay) declares.
    static const std::set<std::string> winsock = {
        "WSAStartup", "WSAGetLastError", "WSASocketW", "connect",     "bind",        "listen",
        "accept",     "send",            "recv",       "sendto",      "recvfrom",    "closesocket",
        "shutdown",   "setsockopt",      "getsockopt", "getsockname", "getpeername", "ioctlsocket",
        "WSAIoctl",   "WSAPoll",    "select",          "GetAddrInfoW", "FreeAddrInfoW"};
    return winsock.count(name) ? "ws2_32.dll" : "kernel32.dll";
}

}  // namespace native
}  // namespace okayscript
