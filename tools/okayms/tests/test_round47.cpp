// Round 47: the engine file Round 46 left (Scripting/ScriptApiCore.cpp) and the engine unit tests Round 46 found linking
// but differing from g++. Each program returns 0 when all of its checks hold, or the number of the first check that
// failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine, and MinGW g++ builds and runs the same text
// (program_check.hpp). Written from ISO/IEC 14882 (the sections named at each test). No code from other compilers or
// libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r47", {}, false, true};  // own heap and exception runtime, compared with g++
}  // namespace

// A static member function without parameters whose body is `return <expression>;` is tried as a constant where it is
// called ([expr.const]). That probe read `return V{s_a[0], s_a[1]};` in the caller and left the temporary's
// initialization among the caller's statements: "unknown name s_a" in the caller (okayinput's Input::AccelerationXY,
// called from Scripting/ScriptApiCore.cpp), and for a class with a constructor the constructor ran once more in the
// caller, silently. A class result is never such a constant now, and what a probe makes is dropped with it.
static void r47_const_probe(Tally& tally) {
    std::printf("r47_const_probe\n");
    okayms_test::run_both(kRunEh, tally, "const_probe", R"OKMS(
struct V { float x, y; };
static int made = 0;
struct C { int k; C(int v) : k(v) { ++made; } };
struct In {
  static V XY() { return V{s_a[0], s_a[1]}; }
  static float Z() { return s_a[2]; }
  static C Make() { return C{7}; }
  static C Make2() { return C(8); }
  static int Seven() { return 7; }
  static float s_a[3];
};
float In::s_a[3] = {1.5f, 2.5f, 3.5f};
int entry(void) {
  V v = In::XY();
  CK(1, v.x == 1.5f && v.y == 2.5f && In::Z() == 3.5f);
  auto f = []() { V w = In::XY(); return (int)(w.x + w.y + In::Z()); };
  CK(2, f() == 7);
  C c = In::Make();
  CK(3, c.k == 7 && made == 1);
  C d = In::Make2();
  CK(4, d.k == 8 && made == 2);
  CK(5, In::Seven() == 7);
  return 0;
}
)OKMS", 0);
    // The silent half alone (Round 46's okay-cl compiles it): the constructor ran twice, made was 2.
    okayms_test::run_both(kRunEh, tally, "const_probe_ctor", R"OKMS(
static int made = 0;
struct C { int k; C(int v) : k(v) { ++made; } };
struct In { static C Make() { return C{7}; } };
int entry(void) {
  C c = In::Make();
  CK(1, made == 1 && c.k == 7);
  return 0;
}
)OKMS", 0);
}

// Of two functions that both bind a reference to a non-const lvalue, the one whose reference is less cv-qualified is
// better ([over.ics.rank] 3.2.6), also when one is found through a using-directive in a block ([namespace.udir] 2) and
// the other is a namespace-scope function of the file; after the block, the directive no longer applies. tests/test_project_context_model.cpp's `Tidy(v)` with
// `using namespace okaypb::ctx::detail;` took the file's `bool Tidy(const std::vector<Item>&)` instead of the header's
// `void Tidy(std::vector<Item>&)`.
static void r47_less_cv_ref(Tally& tally) {
    std::printf("r47_less_cv_ref\n");
    okayms_test::run_both(kRunEh, tally, "less_cv_ref", R"OKMS(
#include <vector>
namespace ns {
struct Item { int v; };
namespace detail {
inline void Tidy(std::vector<Item>& v) { v.push_back(Item{9}); }
inline int Pick(int& x) { x = 5; return 1; }
} }
using ns::Item;
static bool Tidy(const std::vector<Item>& v) { return v.empty(); }
static int Pick(const int& x) { return x + 100; }
static int TidyInBlock() {
  std::vector<Item> v;
  { using namespace ns::detail; Tidy(v); }
  return (int)v.size();
}
static int PickInBlock() {
  int x = 0;
  int r;
  { using namespace ns::detail; r = Pick(x); }
  const int y = 3;
  int s;
  { using namespace ns::detail; s = Pick(y); }
  return r == 1 && x == 5 && s == 103 ? 1 : 0;
}
int entry(void) {
  CK(1, TidyInBlock() == 1);
  CK(2, PickInBlock() == 1);
  std::vector<Item> w;
  CK(3, ::Tidy(w));
  // After the block the directive is gone: the file's function is the only one found (Item is in ns, not in
  // ns::detail, so argument-dependent lookup adds nothing).
  CK(4, Tidy(w) && w.empty());
  return 0;
}
)OKMS", 0);
}

// A member function template whose result is a member type named by its bare name (`Step Update(...)`, [class.mem] 7,
// [basic.scope.class]): its declaration is read with the class's member types bound when an instance is made, also from a
// function of another class or at namespace scope. okay/Components/UITouchScroll.hpp's `const UITouchPress::Step st =
// touch.Update(owner, exact, nearHit);` stopped 15 engine files with "expected a type" (main's Mobile change, after
// Round 46's survey).
static void r47_member_tmpl_result(Tally& tally) {
    std::printf("r47_member_tmpl_result\n");
    okayms_test::run_both(kRunEh, tally, "member_tmpl_result", R"OKMS(
struct V { float x; };
struct P {
  enum class Step { None, Down, Tap };
  struct Info { int n; };
  template <class E, class N> Step Update(const void* owner, E exact, N near) {
    V v{2.0f};
    if (owner == nullptr) return Step::None;
    return exact(v) ? Step::Tap : (near(v) ? Step::Down : Step::None);
  }
  template <class T> Info Count(T t) { Info i{(int)t * 2}; return i; }
};
struct B {
  P m;
  int f(float edge) {
    const P::Step st = m.Update(this, [edge](const V& p) { return p.x > edge; }, [](const V&) { return true; });
    using S = P::Step;
    return st == S::Tap ? 1 : (st == S::Down ? 2 : 3);
  }
};
static int g() { P m; P::Info i = m.Count(21); return i.n; }
int entry(void) {
  B b;
  CK(1, b.f(1.0f) == 1);
  CK(2, b.f(5.0f) == 2);
  CK(3, g() == 42);
  P m;
  CK(4, m.Update(nullptr, [](const V&) { return true; }, [](const V&) { return true; }) == P::Step::None);
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r47_const_probe(tally);
    r47_less_cv_ref(tally);
    r47_member_tmpl_result(tally);
    return tally.finish(3);
}
