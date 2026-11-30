// A call in a function with a using-directive: the nominated namespace's functions join the
// overload set of the enclosing namespace ([namespace.udir] p2, [over.match.funcs]): with `using
// namespace detail;`, Parse(s, c) is detail::Parse(const std::string&, St&) beside an
// okay::Parse(const std::string&) (UI/RichText.hpp's ParseColor in Components/UIDocument.cpp). A
// constant of the nominated namespace is a constant there too (Lump lump[kLumpCount] after
// `using namespace q3bsp;`, Render/Q3BspReader.cpp), as is a static const local
// (static Vec3 kern[K], Render/SoftwareRendererPost.cpp).
#include <cstdio>
#include <string>
namespace okay {
struct St {
    int r = 0;
};
namespace detail {
inline bool Parse(const std::string& v, St& st) {
    st.r = (int)v.size();
    return true;
}
inline int Hex(char c) { return c - '0'; }
constexpr int kCount = 3;
}  // namespace detail
struct Obj {
    std::string s = "o";
    Obj() { s += "k"; }
};
inline int Rich(const std::string& s) {
    using namespace detail;
    St c;
    Obj objs[kCount];
    static const int K = 2;
    static Obj more[K];
    return (Parse(s, c) ? c.r + Hex('7') : -1) + (int)objs[2].s.size() * 100 + (int)more[1].s.size() * 1000;
}
namespace {
int Parse(const std::string& v) { return (int)v.size() * 10; }
}  // namespace
int Use() { return Parse("abc") + Rich("hello"); }
}  // namespace okay
int main() {
    std::printf("%d\n", okay::Use());
    return 0;
}
