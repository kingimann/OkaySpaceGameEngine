// Round 40: a class template instance read at the file's top level looks names up from the
// template's namespace ([temp.res] p10, [basic.lookup.unqual]): lib::Limits, not app::json::Limits,
// which held the bare name there (okayscript::BasicRuntime<V>::limits in Scripting/OkayScriptVM.cpp).
#include <cstdio>
namespace app { namespace json {
struct Limits { long bytes = 9; };
} }
namespace lib {
struct Limits { int depth = 7; bool lines = true; };
template <class V> struct Rt {
    Limits limits;
    V v{};
    int Ln(int l) const { return limits.lines ? l : 0; }
    int depth() const;
};
template <class V> int Rt<V>::depth() const { return limits.depth; }
}  // namespace lib
namespace app { struct Val { int x = 0; }; }
template struct lib::Rt<app::Val>;
namespace app {
int use() { lib::Rt<Val> r; return r.Ln(3) + r.depth(); }
}
int main() { std::printf("%d\n", app::use()); return 0; }
