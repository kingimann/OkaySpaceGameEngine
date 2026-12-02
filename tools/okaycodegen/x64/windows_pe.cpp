// A whole module as a Windows x64 console program. The module's functions become a COFF object with the
// Microsoft x64 calling convention (x64/windows_coff.cpp); the start function and the two small runtime
// functions are written here in IR; okay-link's linker (obj/pe.hpp) writes the PE file and imports
// GetStdHandle, WriteFile and ExitProcess from kernel32.dll. The function signatures are from Microsoft's
// documentation of those three functions (Win32 API reference, Console and File APIs, Processes and Threads).
#include "x64/windows_pe.hpp"

#include "ir/build.hpp"
#include "obj/pe.hpp"
#include "x64/windows_coff.hpp"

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

}  // namespace x64
}  // namespace okaycodegen
