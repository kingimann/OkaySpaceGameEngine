// One OkayScript runtime for every OkayScript object of a program (SharedRuntime.hpp, design note 78). Our own code.
#include "SharedRuntime.hpp"

#include "WindowsOs.hpp"

#include "arm64/c_edge.hpp"
#include "x64/windows_pe.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <tuple>
#include <map>
#include <set>
#include <vector>

namespace okayscript {
namespace native {

namespace {

// The compiler's own operating system layer of windows-x64 (WindowsOs.hpp): part of the runtime.
const char* const kOsLayerOwner = "okayscript-os";

struct Owner {
    std::string module;  // the module whose object defines it (kOsLayerOwner: the runtime)
    bool hidden = true;  // false for a C function the program's C or C++ code calls (an `export "C"` of a system)
    bool local = false;  // the System V body of an `export "C"` function whose C entry OkayCodegen writes: stays local
};

// A function every object that uses it compiles for itself: one made for this program's own types or lambdas (so
// another object may not have it, or may have a different one under the same name).
bool PrivateCopy(const Program& p, const FuncInfo& fi) {
    if (fi.isGeneric || !fi.tbind.empty() || fi.lazy || fi.isLambda || fi.closureOf >= 0 || fi.boxDropOf >= 0 ||
        fi.classDropOf >= 0 || fi.specialOf >= 0 || fi.defaultOf >= 0 || fi.probe || fi.templateCheck)
        return true;
    if (fi.methodOf >= 0) {
        const StructInfo& si = p.structs[static_cast<std::size_t>(fi.methodOf)];
        if (si.isGeneric || si.templ >= 0) return true;
    }
    return false;
}

// Every symbol of `m` (lowered from `p`) that exactly one object of the program defines, with that object's module.
std::map<std::string, Owner> SharedSymbols(const Program& p, const okaycodegen::Module& m) {
    std::map<std::string, Owner> out;
    for (const FuncInfo& fi : p.funcs) {
        if (fi.isExtern || PrivateCopy(p, fi)) continue;
        Owner o;
        o.module = fi.module;
        o.hidden = !(fi.cAbi && !IsLibraryModule(fi.module));
        out[fi.symbol] = o;
        if (fi.cAbi) out[okaycodegen::x64::kExportBodyPrefix + fi.symbol] = Owner{fi.module, true, true};
    }
    // (a threadlocal variable too: in an object it is a thread-local item of its own, design note 96)
    for (const GlobalInfo& gi : p.globals) out[gi.symbol] = Owner{gi.module, true};
    out["__okay_thread_self"] = Owner{"okay.core", true};  // OkayScript's thread pointer in objects (Lower.cpp kThreadSelf)
    std::set<std::string> os;
    for (const okaycodegen::Function& f : WindowsOsFunctions(p.usesThreads)) os.insert(f.name);
    for (const okaycodegen::Global& g : WindowsOsGlobals(p.usesThreads)) os.insert(g.name);
    for (const okaycodegen::Function& f : m.funcs)
        if (os.count(f.name)) out[f.name] = Owner{kOsLayerOwner, true};
    for (const okaycodegen::Global& g : m.globals)
        if (os.count(g.name)) out[g.name] = Owner{kOsLayerOwner, true};
    return out;
}

bool StartsWith(const std::string& s, const char* prefix) { return s.compare(0, std::strlen(prefix), prefix) == 0; }

// Calls `use` with every symbol the function or data item names.
template <class F>
void ForEachUse(const okaycodegen::Function& f, F&& use) {
    for (const okaycodegen::Block& b : f.blocks)
        for (const okaycodegen::Inst& in : b.code)
            if (!in.func.empty()) use(in.func);
}
template <class F>
void ForEachUse(const okaycodegen::Global& g, F&& use) {
    if (!g.reloc.empty()) use(g.reloc);
    for (const auto& r : g.relocs) use(r.second);
}

// Keep only the functions and data reachable from the roots: every global symbol, the names `root` says yes to, and
// the bodies of `export "C"` functions (OkayCodegen's C entries call them from outside the module). For an executable
// (`executable`), whose functions are all global symbols but which nothing outside calls, only the functions `root`
// names are roots, and every data item is kept (the code generator fills some by name, such as the trace table).
template <class Root>
void KeepReachable(okaycodegen::Module& m, Root root, bool executable = false) {
    std::map<std::string, const okaycodegen::Function*> funcs;
    std::map<std::string, const okaycodegen::Global*> globals;
    for (const okaycodegen::Function& f : m.funcs) funcs[f.name] = &f;
    for (const okaycodegen::Global& g : m.globals) globals[g.name] = &g;
    std::set<std::string> seen;
    std::vector<std::string> work;
    auto reach = [&](const std::string& n) {
        if (seen.insert(n).second) work.push_back(n);
    };
    for (const okaycodegen::Function& f : m.funcs)
        if ((!f.localSym && !executable) || root(f.name) || StartsWith(f.name, okaycodegen::x64::kExportBodyPrefix))
            reach(f.name);
    for (const okaycodegen::Global& g : m.globals)
        if (executable || (!g.localSym && (g.name.empty() || g.name[0] != '.'))) reach(g.name);
        else if (root(g.name)) reach(g.name);
    while (!work.empty()) {
        std::string n = work.back();
        work.pop_back();
        auto f = funcs.find(n);
        if (f != funcs.end()) ForEachUse(*f->second, reach);
        auto g = globals.find(n);
        if (g != globals.end()) ForEachUse(*g->second, reach);
    }
    m.funcs.erase(std::remove_if(m.funcs.begin(), m.funcs.end(),
                                 [&](const okaycodegen::Function& f) { return !seen.count(f.name); }),
                  m.funcs.end());
    m.globals.erase(std::remove_if(m.globals.begin(), m.globals.end(),
                                   [&](const okaycodegen::Global& g) { return !seen.count(g.name); }),
                    m.globals.end());
}

// The names the module uses and does not define that another object defines hidden (Module::hiddenRefs).
void ListHiddenRefs(okaycodegen::Module& m, const std::map<std::string, Owner>& shared) {
    std::set<std::string> defined, refs;
    for (const okaycodegen::Function& f : m.funcs) defined.insert(f.name);
    for (const okaycodegen::Global& g : m.globals) defined.insert(g.name);
    auto use = [&](const std::string& n) {
        auto it = shared.find(n);
        if (it != shared.end() && it->second.hidden && !it->second.local && !defined.count(n)) refs.insert(n);
    };
    for (const okaycodegen::Function& f : m.funcs) ForEachUse(f, use);
    for (const okaycodegen::Global& g : m.globals) ForEachUse(g, use);
    m.hiddenRefs.assign(refs.begin(), refs.end());
}

// Give the shared symbols that `defines(owner module)` says this object defines a global, hidden binding (an
// `export "C"` function of a system stays a plain global: the C or C++ program calls it), and take out the others.
template <class Defines>
void PartitionShared(okaycodegen::Module& m, const std::map<std::string, Owner>& shared, Defines defines) {
    auto keep = [&](const std::string& name, bool& localSym, bool& hiddenSym) {
        auto it = shared.find(name);
        if (it == shared.end()) return true;  // a private copy: stays local
        if (!defines(it->second.module)) return false;
        if (localSym && !it->second.local) {
            localSym = false;
            hiddenSym = it->second.hidden;
        }
        return true;
    };
    m.funcs.erase(std::remove_if(m.funcs.begin(), m.funcs.end(),
                                 [&](okaycodegen::Function& f) { return !keep(f.name, f.localSym, f.hiddenSym); }),
                  m.funcs.end());
    m.globals.erase(std::remove_if(m.globals.begin(), m.globals.end(),
                                   [&](okaycodegen::Global& g) { return !keep(g.name, g.localSym, g.hiddenSym); }),
                    m.globals.end());
}

}  // namespace

std::string SharedRuntimeMark(Target target, bool release, bool panicHook) {
    std::string mark = "okayscript.runtime.";
    mark += TargetName(target);
    mark += release ? ".release" : ".debug";
    if (panicHook) mark += ".panic_hook";
    for (char& c : mark)
        if (c == '-') c = '_';
    return mark;
}

void PartitionSystemObject(const Program& p, okaycodegen::Module& m, const std::string& mark) {
    const std::map<std::string, Owner> shared = SharedSymbols(p, m);
    const std::string own = p.files[0]->name;
    PartitionShared(m, shared, [&](const std::string& module) { return module == own; });
    KeepReachable(m, [](const std::string&) { return false; });
    // The reference to the runtime's mark: a private word that holds its address.
    okaycodegen::Global ref;
    ref.name = ".okayscript.runtime.ref";
    ref.localSym = true;
    ref.size = 8;
    ref.bytes.assign(8, 0);
    ref.relocs.push_back({0, mark});
    m.globals.push_back(std::move(ref));
    ListHiddenRefs(m, shared);
    m.hiddenRefs.push_back(mark);
}

void PruneRuntime(const Program& p, okaycodegen::Module& m, const std::set<std::string>& systems) {
    std::set<std::string> roots;  // the systems' functions and data: what the runtime must serve
    for (const FuncInfo& fi : p.funcs)
        if (systems.count(fi.module)) {
            roots.insert(fi.symbol);
            roots.insert(okaycodegen::x64::kExportBodyPrefix + fi.symbol);
        }
    for (const GlobalInfo& gi : p.globals)
        if (systems.count(gi.module)) roots.insert(gi.symbol);
    KeepReachable(m, [&](const std::string& name) { return roots.count(name) != 0; });
}

void PruneExecutable(okaycodegen::Module& m, const std::set<std::string>& roots) {
    // main, and the compiler's own functions (__okay_*: global initializers and finalizers the start code calls, the
    // operating system layer and stand-ins of windows-x64 that the program writer calls by name)
    KeepReachable(m, [&](const std::string& name) {
        return name == "main" || StartsWith(name, "__okay") || roots.count(name) > 0;
    }, true);
}

void PruneFreestanding(okaycodegen::Module& m, const std::string& entry) {
    // not as an executable: the program's `export "C"` functions (global symbols) are roots too, and only the data that
    // is reached is kept (an object's thread pointer item, kThreadSelf, only when something uses it)
    KeepReachable(m, [&](const std::string& name) {
        return (!entry.empty() && name == entry) || StartsWith(name, "__okay_init_") || StartsWith(name, "__okay_fini_");
    });
}

namespace {

// What a call that the selectors turn into machine code asks of the operating system ("" for a plain CPU instruction
// such as an atomic or the thread pointer's read): the system call its number names, a thread started (clone), or a
// signal handler's return.
std::string OsIntrinsic(const okaycodegen::Inst& in, Target target) {
    if (in.func == "syscall") {
        if (!in.args.empty() && in.args[0].kind == okaycodegen::Operand::Kind::Imm)
            for (const OsCall& c : OsCalls())
                if ((target == Target::LinuxArm64 ? c.arm64 : c.x64) == in.args[0].imm) {
                    std::string name = c.name;
                    for (char& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    return "makes the `" + name + "` system call";
                }
        return "makes a system call";
    }
    if (in.func == "__okay_thread_start") return "starts a thread (the `clone` system call)";
    if (in.func == "__okay_sigreturn") return "makes the `rt_sigreturn` system call";
    return "";
}

}  // namespace

std::vector<Diagnostic> FreestandingOsUses(const Program& p, const okaycodegen::Module& m, Target target) {
    std::map<std::string, const okaycodegen::Function*> funcs;
    for (const okaycodegen::Function& f : m.funcs) funcs[f.name] = &f;
    std::map<std::string, const FuncInfo*> info;
    for (const FuncInfo& fi : p.funcs) info[fi.symbol] = &fi;
    auto own = [&](const std::string& name) {  // the program's own code (its files and the modules it brings)
        auto it = info.find(name);
        return it != info.end() && !IsLibraryModule(it->second->module);
    };
    // what each function asks of the operating system itself, then through what it calls (`via`: the next step)
    std::map<std::string, std::string> why, via;
    std::map<std::string, std::vector<std::string>> callers;
    for (const okaycodegen::Function& f : m.funcs)
        for (const okaycodegen::Block& b : f.blocks)
            for (const okaycodegen::Inst& in : b.code) {
                if (in.func.empty()) continue;
                if (in.op == okaycodegen::Inst::Op::Call) {
                    std::string os = OsIntrinsic(in, target);
                    // a C function no part of the program defines, which a library function expects from a C library
                    if (os.empty() && !funcs.count(in.func) && !StartsWith(in.func, "__okay_") && !own(f.name))
                        os = "calls `" + in.func + "`, a C library function";
                    if (!os.empty() && !why.count(f.name)) why[f.name] = os;
                }
                if (funcs.count(in.func)) callers[in.func].push_back(f.name);
            }
    std::vector<std::string> work;
    for (const auto& w : why) work.push_back(w.first);
    for (std::size_t i = 0; i < work.size(); ++i)
        for (const std::string& c : callers[work[i]])
            if (!why.count(c)) {
                why[c] = why[work[i]];
                via[c] = work[i];
                work.push_back(c);
            }
    std::vector<Diagnostic> out;
    std::set<std::tuple<int, int, int>> seen;
    for (const okaycodegen::Function& f : m.funcs) {
        if (!own(f.name)) continue;
        for (const okaycodegen::Block& b : f.blocks)
            for (const okaycodegen::Inst& in : b.code) {
                if (in.func.empty() || in.pos.file < 0) continue;
                std::string os = in.op == okaycodegen::Inst::Op::Call ? OsIntrinsic(in, target) : "";
                std::string path;
                if (os.empty()) {
                    // a library function (or a copy the compiler made) on the way to the OS; the program's own
                    // functions report their own calls
                    if (!funcs.count(in.func) || own(in.func) || !why.count(in.func)) continue;
                    os = why[in.func];
                    for (std::string at = in.func;; at = via[at]) {
                        path += (path.empty() ? "" : ", then ") + std::string("`") + at + "`";
                        if (!via.count(at)) break;
                    }
                }
                if (!seen.insert(std::make_tuple(in.pos.file, in.pos.line, in.pos.col)).second) continue;
                Diagnostic d;
                d.code = "OS2241";
                d.file = in.pos.file;
                d.line = in.pos.line;
                d.col = in.pos.col;
                d.message = "a --freestanding program has no operating system layer: " +
                            (path.empty() ? "this " + os : "this reaches " + path + ", which " + os) +
                            " (writing, files, the heap, threads and time need the operating system)";
                out.push_back(std::move(d));
            }
    }
    std::stable_sort(out.begin(), out.end(), [](const Diagnostic& a, const Diagnostic& b) {
        return std::make_tuple(a.file, a.line, a.col) < std::make_tuple(b.file, b.line, b.col);
    });
    return out;
}

void FinishRuntime(const Program& p, okaycodegen::Module& m, const std::set<std::string>& systems,
                   const std::string& mark) {
    std::map<std::string, Owner> shared = SharedSymbols(p, m);
    for (auto& s : shared) s.second.hidden = true;  // nothing here is the C or C++ program's to call
    const std::string root = p.files[0]->name;
    PartitionShared(m, shared, [&](const std::string& module) { return !systems.count(module) && module != root; });
    // The systems' private copies (their generic instances, lambdas, strings) go too: nothing left uses them.
    KeepReachable(m, [](const std::string&) { return false; });
    okaycodegen::Global g;
    g.name = mark;
    g.rodata = true;
    g.hiddenSym = true;
    g.size = 8;
    g.bytes.assign(8, 0);
    m.globals.push_back(std::move(g));
}

}  // namespace native
}  // namespace okayscript
