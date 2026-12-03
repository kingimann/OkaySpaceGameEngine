// The operating system layer of a windows-x64 program (WindowsOs.hpp), in OkayCodegen IR. Each function does the job of
// one Linux system call of std.arch.linux_x64 (Target.hpp) with kernel32 functions, reached through OkayCodegen's
// System V adapters `__okay_win_<Name>` (x64/windows_pe.hpp). The kernel32 functions and their arguments are from
// Microsoft's Win32 API documentation (GetStdHandle, WriteFile, ReadFile, GetLastError, GetCurrentProcessId,
// ExitProcess, VirtualAlloc, VirtualFree); the results follow the Linux calls' meaning (a byte count, or a negative error number: EIO 5, EBADF 9).
// Our own code.
#include "WindowsOs.hpp"

#include "ir/build.hpp"
#include "x64/windows_pe.hpp"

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

}  // namespace

std::vector<okaycodegen::Function> WindowsOsFunctions() {
    std::vector<Function> fs;
    fs.push_back(ReadOrWrite(true));
    fs.push_back(ReadOrWrite(false));
    fs.push_back(WriteV());
    // __okay_os_exit(code): ExitProcess(code); it does not come back.
    fs.push_back(func("__okay_os_exit", 1, {block("entry", {call(kWin + "ExitProcess", -1, {v(0)}), ret(n(0))})}));
    // __okay_os_getpid(): GetCurrentProcessId(), a DWORD.
    fs.push_back(func("__okay_os_getpid", 0,
                      {block("entry", {call(kWin + "GetCurrentProcessId", 0, {}), Low32(0, 0), ret(v(0))})}));
    // __okay_os_mmap(addr, length, prot, flags, fd, offset), for std.mem's pages only (an anonymous read-write
    // mapping): VirtualAlloc(NULL, length, MEM_COMMIT | MEM_RESERVE 0x3000, PAGE_READWRITE 4); the address, or -ENOMEM
    // (-12) as mmap(2) gives when there is no memory. The pages start as zeros, as an anonymous mapping's do.
    fs.push_back(func("__okay_os_mmap", 6,
                      {block("entry", {call(kWin + "VirtualAlloc", 6, {n(0), v(1), n(0x3000), n(4)}),
                                       op(Op::Ceq, 7, v(6), n(0)), br(v(7), "none", "ok")}),
                       block("ok", {ret(v(6))}), block("none", {ret(n(-12))})}));
    // __okay_os_munmap(addr, length): VirtualFree(addr, 0, MEM_RELEASE 0x8000) frees the whole allocation VirtualAlloc
    // made (std.mem releases only whole mappings); 0, or -EINVAL (-22).
    fs.push_back(func("__okay_os_munmap", 2,
                      {block("entry", {call(kWin + "VirtualFree", 2, {v(0), n(0), n(0x8000)}), Low32(2, 2),
                                       br(v(2), "ok", "bad")}),
                       block("ok", {ret(n(0))}), block("bad", {ret(n(-22))})}));
    return fs;
}

const std::vector<std::string>& WindowsImports() {
    static const std::vector<std::string> names = {"GetStdHandle", "WriteFile",           "ReadFile",
                                                   "GetLastError", "GetCurrentProcessId", "ExitProcess",
                                                   "VirtualAlloc", "VirtualFree"};
    return names;
}

}  // namespace native
}  // namespace okayscript
