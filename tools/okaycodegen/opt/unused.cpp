// Removal of the functions and data a whole program never reaches (design note P). OkayScript's compiler sees the whole
// program at once: every module and the parts of okayscript/okay it imports are lowered into one Module, so a
// function nothing reaches from the program's roots can go. The roots are main, every function and global whose name
// starts with "__okay_" (the names a back end or the start code calls by itself: the global objects' init and fini
// functions, the Windows stand-ins' entry points, the bodies of a Windows object's `export "C"` entries,
// `__okay_cbody.<name>`, which only the entry the back end writes calls), and in an object file every function and
// global other code can link to (not localSym: the `export "C"` functions).
// Reached is what a reached function calls, takes the address of or reads (Call, LeaSym, GLoad, GStore) and what a
// reached global's relocations point at. A plain mark-and-sweep over that graph (the textbook reachability walk; the
// same idea as a linker's removal of unreferenced sections). Our own code.
#include "opt/opt.hpp"

#include <set>
#include <string>
#include <vector>

namespace okaycodegen {
namespace opt {

namespace {
bool startsWith(const std::string& s, const char* prefix) {
    return s.compare(0, std::char_traits<char>::length(prefix), prefix) == 0;
}
}  // namespace

int removeUnused(Module& m, bool objectFile) {
    std::map<std::string, const Function*> funcs;
    std::map<std::string, const Global*> globals;
    for (const Function& f : m.funcs) funcs[f.name] = &f;
    for (const Global& g : m.globals) globals[g.name] = &g;
    std::set<std::string> seen;
    std::vector<std::string> work;
    auto reach = [&](const std::string& name) {
        if (!name.empty() && seen.insert(name).second) work.push_back(name);
    };
    reach("main");
    for (const Function& f : m.funcs)
        if (startsWith(f.name, "__okay_") || (objectFile && !f.localSym))
            reach(f.name);
    for (const Global& g : m.globals)
        if (startsWith(g.name, "__okay_") || (objectFile && !g.localSym)) reach(g.name);
    while (!work.empty()) {
        const std::string name = work.back();
        work.pop_back();
        auto f = funcs.find(name);
        if (f != funcs.end())
            for (const Block& b : f->second->blocks)
                for (const Inst& in : b.code)
                    if (in.op == Inst::Op::Call || in.op == Inst::Op::LeaSym || in.op == Inst::Op::GLoad ||
                        in.op == Inst::Op::GStore)
                        reach(in.func);
        auto g = globals.find(name);
        if (g != globals.end()) {
            reach(g->second->reloc);
            for (const auto& r : g->second->relocs) reach(r.second);
        }
    }
    const std::size_t before = m.funcs.size();
    std::vector<Function> keptFuncs;
    for (Function& f : m.funcs)
        if (seen.count(f.name)) keptFuncs.push_back(std::move(f));
    m.funcs = std::move(keptFuncs);
    std::vector<Global> keptGlobals;
    for (Global& g : m.globals)
        if (seen.count(g.name)) keptGlobals.push_back(std::move(g));
    m.globals = std::move(keptGlobals);
    return static_cast<int>(before - m.funcs.size());
}

}  // namespace opt
}  // namespace okaycodegen
