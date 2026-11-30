// Round 38: statement temporaries on unwinding, implicit special members for local classes and arrays of objects,
// inline variables with startup values (see linktests/link_inline_static.cpp), the ternary's branches, brace elision,
// and the next blockers of the Windows engine survey. Each program returns 0 when all of its checks hold, or the number
// of the first check that failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine with okay-ms's own heap
// and exception runtime, and MinGW g++ builds the same text and must agree (program_check.hpp). Written from
// ISO/IEC 14882 (the sections are named at each test). No code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r38", {}, false, true};  // own heap and exception runtime
}  // namespace

// Every statement temporary with a destructor is destroyed when an exception leaves its statement ([except.ctor] 1-2,
// [class.temporary] 4): `make(20).get()` with get throwing, a `const C&` argument's temporary when a later argument throws.
// Round 37 recorded only by-value arguments: the temporary stayed alive (exit 1).
static void r38_temps_unwind(Tally& tally) {
    std::printf("r38_temps_unwind\n");
    okayms_test::run_both(kRunEh, tally, "temps_unwind", R"OKMS(
static int g_live = 0;
struct C { int v; C(int x) : v(x) { ++g_live; } C(const C& o) : v(o.v) { ++g_live; } ~C() { --g_live; }
  int get() const { if (v > 10) throw v; return v; } };
static C make(int x) { return C(x); }
static int boom(int k) { if (k > 0) throw k; return k; }
static int byref(const C& c, int k) { return c.v + k; }
int entry(void) {
  int caught = 0;
  try { int r = make(20).get(); (void)r; } catch (int e) { caught = e; }
  if (!(caught == 20 && g_live == 0)) return 1;
  try { byref(C(4), boom(3)); } catch (int e) { caught = e; }
  if (!(caught == 3 && g_live == 0)) return 2;
  try { byref(make(4), boom(5)); } catch (int e) { caught = e; }
  if (!(caught == 5 && g_live == 0)) return 3;
  try { int r = byref(C(1), 0) + make(30).get(); (void)r; } catch (int e) { caught = e; }
  if (!(caught == 30 && g_live == 0)) return 4;
  int ok = byref(C(2), 1) + make(3).get();
  if (!(ok == 6 && g_live == 0)) return 5;
  return 0;
}
)OKMS", 0);
}

// More statement temporaries on unwinding: a returned temporary (it outlives its statement, only its record ends), a
// temporary in a loop condition and in the right operand of && and ||, nested calls, a throw expression made from a
// temporary, and the record list staying sound over loop iterations. Round 37: exit 4.
static void r38_temps_unwind_more(Tally& tally) {
    std::printf("r38_temps_unwind_more\n");
    okayms_test::run_both(kRunEh, tally, "temps_unwind_more", R"OKMS(
static int g_live = 0;
struct C { int v; C(int x) : v(x) { ++g_live; } C(const C& o) : v(o.v) { ++g_live; } ~C() { --g_live; }
  int get() const { if (v > 10) throw v; return v; } C plus(int k) const { return C(v + k); } };
static C make(int x) { return C(x); }
static C pass(C c) { return c; }
static C ret_temp(int x) { return make(x).plus(1); }
static int boom(int k) { if (k > 0) throw k; return k; }
static int byref(const C& c, int k) { return c.v + k; }
static bool truthy(const C& c) { return c.v != 0; }
int entry(void) {
  int caught = 0;
  C r = ret_temp(3);
  if (!(r.v == 4 && g_live == 1)) return 1;
  for (int i = 0; i < 3 && make(i).get() < 5; ++i) { }
  if (g_live != 1) return 2;
  int n = 0;
  while (truthy(make(n)) || n == 0) { if (++n > 3) break; }
  if (g_live != 1) return 3;
  try { if (n > 0 && byref(make(1), boom(7)) > 0) caught = 1; } catch (int e) { caught = e; }
  if (!(caught == 7 && g_live == 1)) return 4;
  try { int x = pass(make(2)).plus(20).get(); (void)x; } catch (int e) { caught = e; }
  if (!(caught == 22 && g_live == 1)) return 5;
  try { int x = byref(make(1).plus(1), byref(C(2), boom(9))); (void)x; } catch (int e) { caught = e; }
  if (!(caught == 9 && g_live == 1)) return 6;
  try { throw make(1).plus(40).get(); } catch (int e) { caught = e; }
  if (!(caught == 41 && g_live == 1)) return 7;
  int s = 0;
  for (int i = 0; i < 4; ++i) { try { s += byref(make(i), boom(i)); } catch (int e) { s += 10 * e; } }
  if (!(s == 60 && g_live == 1)) return 8;
  return 0;
}
)OKMS", 0);
}

// The implicit copy and move members of a local class ([class.copy.ctor], [class.copy.assign]; Round 37 made them only
// for classes at namespace or class scope), and a member array of two dimensions assigned element by element
// ([class.copy.assign] 12). Round 37: exit 2 (the local class's string was copied by its bytes).
static void r38_local_class_members(Tally& tally) {
    std::printf("r38_local_class_members\n");
    okayms_test::run_both(kRunEh, tally, "local_class_members", R"OKMS(
#include <string>
struct Grid { int cells[2][3]; std::string names[2][2]; };
int entry(void) {
  struct Local { std::string name; int n; };
  Local a{"alpha", 1};
  Local b = a;
  b.name += "!";
  if (!(a.name == "alpha" && b.name == "alpha!")) return 1;
  Local c{"x", 2};
  c = a;
  a.name[0] = 'A';
  if (!(c.name == "alpha" && a.name == "Alpha")) return 2;
  Local d = static_cast<Local&&>(c);
  if (!(d.name == "alpha" && c.name.empty())) return 3;
  Grid g;
  for (int i = 0; i < 2; ++i) for (int j = 0; j < 3; ++j) g.cells[i][j] = i * 3 + j;
  g.names[0][0] = "a"; g.names[0][1] = "b"; g.names[1][0] = "c"; g.names[1][1] = "d";
  Grid h;
  h = g;
  g.names[1][1][0] = 'D';
  if (!(h.names[1][1] == "d" && h.names[0][1] == "b" && h.cells[1][2] == 5 && g.names[1][1] == "D")) return 4;
  Grid k(h);
  h.names[0][0] = "zz";
  if (!(k.names[0][0] == "a" && k.cells[0][1] == 1)) return 5;
  return 0;
}
)OKMS", 0);
}

// An array member of a class with a copy constructor is copied element by element by the implicit copy constructor
// ([class.copy.ctor] 14). Round 37 copied the array's bytes: both objects then shared one text buffer (exit 1).
static void r38_array_member_copy(Tally& tally) {
    std::printf("r38_array_member_copy\n");
    okayms_test::run_both(kRunEh, tally, "array_member_copy", R"OKMS(
#include <string>
struct A1 { std::string s[2]; int n; };
int entry(void) {
  A1 a; a.s[0] = "first-long-enough-string"; a.s[1] = "b"; a.n = 3;
  A1 b(a);
  b.s[0][0] = 'X';
  if (!(a.s[0][0] == 'f' && b.s[0][0] == 'X' && b.s[1] == "b" && b.n == 3)) return 1;
  return 0;
}
)OKMS", 0);
}

// An array member of two dimensions of std::unique_ptr is moved element by element by the implicit move constructor
// and move assignment, and destroyed once ([class.copy.ctor] 14, [class.copy.assign] 12). Round 37: exit 1.
static void r38_array_member_move(Tally& tally) {
    std::printf("r38_array_member_move\n");
    okayms_test::run_both(kRunEh, tally, "array_member_move", R"OKMS(
#include <memory>
#include <string>
#include <utility>
static int g_dead = 0;
struct P { int v; ~P() { ++g_dead; } };
struct Owner { std::unique_ptr<P> slots[2][2]; int k; };
struct Plain { int xy[2]; };
struct HasPlain { Plain p[3]; std::string tag; };
int entry(void) {
  {
    Owner a;
    a.slots[1][0].reset(new P{7});
    a.k = 1;
    Owner b(std::move(a));
    if (!(a.slots[1][0] == nullptr && b.slots[1][0] && b.slots[1][0]->v == 7)) return 1;
    Owner c;
    c = std::move(b);
    if (!(b.slots[1][0] == nullptr && c.slots[1][0]->v == 7 && g_dead == 0)) return 2;
  }
  if (g_dead != 1) return 3;
  HasPlain h; h.p[2].xy[1] = 9; h.tag = "t";
  HasPlain i = h;
  h.p[2].xy[1] = 1;
  if (!(i.p[2].xy[1] == 9 && i.tag == "t")) return 4;
  return 0;
}
)OKMS", 0);
}

// static_cast<T&&>(x) is an xvalue ([expr.static.cast] 3, [basic.lval] 4.3): the move constructor takes it. Round 37
// chose the copy constructor (exit 2).
static void r38_xvalue_cast(Tally& tally) {
    std::printf("r38_xvalue_cast\n");
    okayms_test::run_both(kRunEh, tally, "xvalue_cast", R"OKMS(
#include <string>
#include <utility>
struct G { std::string name; int n; };
int entry(void) {
  std::string a = "alpha"; std::string b = std::move(a);
  if (!(b == "alpha" && a.empty())) return 1;
  std::string c = "alpha"; std::string d = static_cast<std::string&&>(c);
  if (!(d == "alpha" && c.empty())) return 2;
  G e{"alpha", 2};
  G f = std::move(e);
  if (!(f.name == "alpha" && e.name.empty())) return 3;
  G g{"alpha", 2};
  G h = static_cast<G&&>(g);
  if (!(h.name == "alpha" && g.name.empty())) return 4;
  return 0;
}
)OKMS", 0);
}

// Only the chosen operand of c ? a : b is evaluated ([expr.cond] 1): what a branch needs before it (the temporary of
// `mk(1).x`) runs only in that branch. Round 37 ran both branches' calls first (exit 3, silent wrong count).
static void r38_ternary_branches(Tally& tally) {
    std::printf("r38_ternary_branches\n");
    okayms_test::run_both(kRunEh, tally, "ternary_branches", R"OKMS(
#include <set>
#include <string>
struct V { float x, y, z; };
static int g_calls = 0;
static V mk(int i) { ++g_calls; return V{(float)i, 0, 0}; }
int entry(void) {
  std::set<std::string> s;
  std::string a = "a";
  bool t = false;
  if (t) s.insert(a); else s.erase(a);
  if (s.size() != 0) return 1;
  t = true;
  if (t) s.insert(a); else s.erase(a);
  if (s.size() != 1) return 2;
  mk(3);
  int n = t ? (int)mk(1).x : 7;
  int m = !t ? (int)mk(2).x : 9;
  if (!(n == 1 && m == 9 && g_calls == 2)) return 3;
  return 0;
}
)OKMS", 0);
}

// The ternary in loops, with class results, void branches (`t ? (void)s.insert(a) : (void)s.erase(a)`, a discarded
// class result that still is an object, [expr.static.cast] 6), nested ternaries and a pointer result.
static void r38_ternary_branches_more(Tally& tally) {
    std::printf("r38_ternary_branches_more\n");
    okayms_test::run_both(kRunEh, tally, "ternary_branches_more", R"OKMS(
#include <set>
#include <string>
static int g_calls = 0, g_live = 0;
struct C { int v; C(int x) : v(x) { ++g_live; } C(const C& o) : v(o.v) { ++g_live; } ~C() { --g_live; } int get() const { return v; } };
static C make(int x) { ++g_calls; return C(x); }
static std::string name(int k) { ++g_calls; return std::string("n") + (char)('0' + k); }
int entry(void) {
  std::set<std::string> s;
  std::string a = "a";
  for (int k = 0; k < 2; ++k) {
    const bool t = k == 1;
    t ? (void)s.insert(a) : (void)s.erase(a);
  }
  if (s.size() != 1) return 1;
  int sum = 0;
  for (int k = 0; k < 4; ++k) sum += (k & 1) ? make(k).get() : 100;
  if (!(sum == 204 && g_calls == 2 && g_live == 0)) return 2;
  std::string got = g_calls > 1 ? name(3) : name(4);
  if (!(got == "n3" && g_calls == 3)) return 3;
  std::string other = g_calls < 0 ? name(5) : a;
  if (!(other == "a" && g_calls == 3)) return 4;
  int n = g_calls == 3 ? (g_calls == 3 ? make(7).get() : make(8).get()) : make(9).get();
  if (!(n == 7 && g_calls == 4 && g_live == 0)) return 5;
  const char* p = g_calls == 4 ? name(1).c_str() == nullptr ? "x" : "y" : "z";
  if (!(p[0] == 'y' && g_calls == 5)) return 6;
  return 0;
}
)OKMS", 0);
}

// Brace elision stops at an initializer that is already an object of the element's class ([dcl.init.aggr] 4.2, 16):
// `std::array<W, 2> ws = {mw(6), w0}` initializes each W from one item. Round 37 put mw(6) into the first W's x and w0
// into its y (silent wrong values with a small W; "large struct return has no destination" with a large one).
static void r38_brace_elision(Tally& tally) {
    std::printf("r38_brace_elision\n");
    okayms_test::run_both(kRunEh, tally, "brace_elision", R"OKMS(
#include <array>
#include <vector>
struct V { float x, y, z; };
struct W { float x, y; };
static V mk(int i) { return V{(float)i, 1.0f, 2.0f}; }
static W mw(int i) { return W{(float)i, 3.0f}; }
int entry(void) {
  std::vector<std::array<V, 3>> out;
  auto P = [&](int i, int j) { return mk(i + 10 * j); };
  for (int j = 0; j < 2; ++j) out.push_back({P(1, j), P(2, j), P(3, j)});
  if (!(out.size() == 2 && out[1][0].x == 11.0f && out[1][2].x == 13.0f && out[0][1].z == 2.0f)) return 1;
  std::array<V, 2> two = {mk(4), mk(5)};
  if (!(two[1].x == 5.0f && two[0].y == 1.0f)) return 2;
  W w0 = mw(7);
  std::array<W, 2> ws = {mw(6), w0};
  if (!(ws[0].x == 6.0f && ws[0].y == 3.0f && ws[1].x == 7.0f)) return 3;
  struct Pair { W a; W b; };
  Pair pr = {w0, mw(8)};
  if (!(pr.a.x == 7.0f && pr.b.x == 8.0f && pr.b.y == 3.0f)) return 4;
  return 0;
}
)OKMS", 0);
}

// Brace elision for an array member of an aggregate with default member initializers and of a braced temporary
// (std::array<Vec3, 3>{a, b, c} as push_back's argument, ColliderShapes3D.cpp; a struct with a std::string n[3]).
// Round 37: "large struct return has no destination".
static void r38_brace_elision_members(Tally& tally) {
    std::printf("r38_brace_elision_members\n");
    okayms_test::run_both(kRunEh, tally, "brace_elision_members", R"OKMS(
#include <array>
#include <string>
#include <vector>
struct V { float x = 0.0f, y = 0.0f, z = 0.0f; V() = default; V(float a, float b, float c) : x(a), y(b), z(c) {} };
static V mk(int i) { return V((float)i, 1.0f, 2.0f); }
struct Names { std::string n[3]; int count = 0; };
int entry(void) {
  std::vector<std::array<V, 3>> out;
  auto P = [&](int i, int j) { return mk(i + 10 * j); };
  for (int j = 0; j < 2; ++j) out.push_back({P(1, j), P(2, j), P(3, j)});
  if (!(out.size() == 2 && out[1][0].x == 11.0f && out[1][2].x == 13.0f && out[0][1].z == 2.0f)) return 1;
  std::array<V, 2> two{mk(4), mk(5)};
  if (!(two[1].x == 5.0f && two[0].y == 1.0f)) return 2;
  std::string s = "second-long-enough-for-heap";
  Names nm{"a", s, "c", 3};
  s[0] = 'X';
  if (!(nm.n[1][0] == 's' && nm.n[2] == "c" && nm.count == 3)) return 3;
  std::array<std::string, 2> as{s, std::string("t")};
  if (!(as[0][0] == 'X' && as[1] == "t")) return 4;
  return 0;
}
)OKMS", 0);
}

// Lambdas: `this` in a lambda written in a lambda is the member function's object, a default capture takes a name the
// outer closure captured, a const local of a number type is read without a capture ([expr.prim.lambda.capture] 7,
// 10), std::sort beside a parameter named sort, and a range for over an array captured by reference. Round 37:
// compile errors ("unknown field Reach", "unknown name dir", "unknown name inf", "unknown function sort", "a range for
// needs an array of known length").
static void r38_lambdas(Tally& tally) {
    std::printf("r38_lambdas\n");
    okayms_test::run_both(kRunEh, tally, "lambdas", R"OKMS(
#include <algorithm>
#include <vector>
struct G {
  int base = 3;
  int Reach(int p, int c) const { return p + base + c; }
  int Run(int q) const {
    const int dir = 5;
    auto along = [&](auto&& fn) { return fn(q) + 1; };
    auto Reach = [&](int, int c) { return along([&](int p) { return this->Reach(p, c); }); };
    auto prio = [&](int c) { return along([&](int p) { return p * dir + c; }); };
    return Reach(0, 2) * 100 + prio(1);
  }
};
static float Scale(float l) {
  constexpr float inf = 1.0e30f;
  const int twice = 2;
  auto axis = [](float v) { if (!(v > 0.0f)) return inf; return v * twice; };
  return axis(l) + (axis(-1.0f) > 1.0e29f ? 1000.0f : 0.0f);
}
enum class SlotSort { Newest, Oldest };
static int Sorted(std::vector<int> v, SlotSort sort) {
  std::sort(v.begin(), v.end(), [&](int a, int b) { return sort == SlotSort::Oldest ? a < b : a > b; });
  return v[0] * 10 + v[2];
}
int entry(void) {
  G g;
  if (g.Run(1) != (1 + 3 + 2 + 1) * 100 + (1 * 5 + 1 + 1)) return 1;
  if (Scale(4.0f) != 1008.0f) return 2;
  if (Sorted({3, 1, 2}, SlotSort::Oldest) != 13 || Sorted({3, 1, 2}, SlotSort::Newest) != 31) return 3;
  short box[4] = {0, 0, 0, 0};
  auto fill = [&] { short n = 1; for (short& v : box) { v = n; n = (short)(n * 3); } };
  fill();
  int sum = 0;
  auto add = [&]() { for (short v : box) sum += v; };
  add();
  if (!(box[3] == 27 && sum == 40)) return 4;
  return 0;
}
)OKMS", 0);
}

// Names: an enumerator through an unscoped enumeration's alias in a class with a member of that name ([dcl.enum] 11),
// a call through a static function pointer member, the class's own nested type in an out-of-class member's parameter
// list ([basic.scope.class]), a block-scope type name that ends with its block and a local class's own name
// ([class.pre] 2), &(a = b) ([expr.ass] 1), and T{a}.f() at the start of a statement ([stmt.ambig]). Round 37: compile
// errors ("expected a name" first).
static void r38_names(Tally& tally) {
    std::printf("r38_names\n");
    okayms_test::run_both(kRunEh, tally, "names", R"OKMS(
#include <map>
#include <tuple>
namespace okay {
struct Def { enum Kind { Number, Key, File }; Kind kind; };
namespace {
using K = Def::Kind;
}
struct Tree {
  int calls = 0;
  int Key(int n) { calls += n; return n; }
  int Check(const Def& p) {
    switch (p.kind) {
      case K::Key: return Key(1) + 10;
      case K::File: return 3;
      default: return 0;
    }
  }
};
struct Scene;
using Filter = bool (*)(const Scene&);
struct Scene {
  int n = 0;
  static inline Filter filter = nullptr;
  int Run() const { return (filter && filter(*this)) ? 1 : 2; }
};
static bool Big(const Scene& s) { return s.n > 5; }
struct A { struct Options { int z = 50; }; int Tasks() const { return 1; } };
struct B { int Count() const { return 2; } };
struct D {
  struct Options { int k = 7; };
  static int Capture(const A& a, const Options& o);
  static int Capture(const B& b, const Options& o);
};
int D::Capture(const A& a, const Options& o) { return a.Tasks() * 100 + o.k; }
int D::Capture(const B& b, const Options& o) { return b.Count() * 1000 + o.k; }
static int First() {
  using Cell = std::tuple<long long, long long, long long>;
  Cell c(1, 2, 3);
  return (int)std::get<2>(c);
}
static int Second() {
  struct Cell { int x, y, z; bool operator==(const Cell& o) const { return x == o.x && y == o.y && z == o.z; } };
  Cell p{1, 2, 3}, q{1, 2, 3}, r{1, 2, 4};
  return (p == q ? 10 : 0) + (p == r ? 1 : 0);
}
struct Glyph { int w, h; };
static std::map<int, Glyph> g_extra;
static const Glyph* Put(int cp, const Glyph& g) { return &(g_extra[cp] = g); }
struct Out { int n = 0; };
struct KvOut { Out& out; KvOut& b(const char*, bool v) { out.n += v ? 1 : 0; return *this; } KvOut& operator()(const char*, int v) { out.n += v; return *this; } };
}  // namespace okay
int entry(void) {
  okay::Tree t;
  okay::Def d{okay::Def::Key};
  if (!(t.Check(d) == 11 && t.calls == 1)) return 1;
  okay::Scene s;
  s.n = 9;
  if (s.Run() != 2) return 2;
  okay::Scene::filter = &okay::Big;
  if (s.Run() != 1) return 3;
  if (okay::D::Capture(okay::A{}, okay::D::Options{}) != 107 || okay::D::Capture(okay::B{}, okay::D::Options{}) != 2007) return 4;
  if (okay::First() != 3 || okay::Second() != 10) return 5;
  okay::Glyph g{4, 5};
  const okay::Glyph* p = okay::Put(65, g);
  if (!(p == &okay::g_extra[65] && p->h == 5)) return 6;
  okay::Out o;
  okay::KvOut{o}.b("on", true)("count", 3);
  okay::KvOut{o}("more", 4);
  if (o.n != 8) return 7;
  return 0;
}
)OKMS", 0);
}

// A constructor destroys its by-value parameters when it returns ([expr.call] 7; the callee does it in the Microsoft x64
// convention, as for other functions since Round 36). Round 37 put their destructors after the constructor's own
// `return this`, so they never ran: `Keep(std::shared_ptr<int> p) : k(std::move(p))` left one count too many and
// `Holder(C x)` left x alive (exit 1). Found by linking the Visual Script value type (linktests/link_vs_values.cpp).
static void r38_ctor_by_value_params(Tally& tally) {
    std::printf("r38_ctor_by_value_params\n");
    okayms_test::run_both(kRunEh, tally, "ctor_by_value_params", R"OKMS(
#include <memory>
#include <utility>
static int g_live = 0;
struct C { int v; C(int x) : v(x) { ++g_live; } C(const C& o) : v(o.v) { ++g_live; } ~C() { --g_live; } };
struct Holder { C c; Holder(C x) : c(x) {} };
struct Plain { int n; explicit Plain(C x) : n(x.v) {} };
struct Init { C c; Init(C x) : c(std::move(x)) {} };
int entry(void) {
  {
    C a(1);
    Holder h(a);
    if (g_live != 2) return 1;
    Plain p(a);
    if (!(g_live == 2 && p.n == 1)) return 2;
    Init i(a);
    if (g_live != 3) return 3;
  }
  if (g_live != 0) return 4;
  std::shared_ptr<int> s = std::make_shared<int>(5);
  struct Keep { std::shared_ptr<int> k; Keep(std::shared_ptr<int> p) : k(std::move(p)) {} };
  Keep k(s);
  if (s.use_count() != 2) return 5;
  return 0;
}
)OKMS", 0);
}

// std::get_if in a member function returning a class, at /O2. The /O2 inliner copied a callee's `if (...) return 0;`
// into the caller, where it returned from the caller: "not an address: a constant" here, and silent wrong code in
// r38_inline_nested_return.
static void r38_variant_get_if_o2(Tally& tally) {
    std::printf("r38_variant_get_if_o2\n");
    okayms_test::run_both(kRunEh, tally, "variant_get_if_o2", R"OKMS(
#include <variant>
struct Col { float r = 0, g = 0, b = 0, a = 1; };
struct V3 { float x = 0, y = 0, z = 0; };
struct Val {
  std::variant<float, V3, Col> d;
  Val() : d(0.0f) {}
  Val(Col c) : d(c) {}
  Val(V3 v) : d(v) {}
  Col AsColor() const {
    if (auto* c = std::get_if<Col>(&d)) return *c;
    if (auto* v = std::get_if<V3>(&d)) return Col{v->x, v->y, v->z, 1.0f};
    return Col{};
  }
};
int entry(void) {
  Val a(Col{0.5f, 0.25f, 0, 1});
  Val b(V3{1, 2, 3});
  Val c;
  if (!(a.AsColor().g == 0.25f && b.AsColor().b == 3.0f && c.AsColor().a == 1.0f)) return 1;
  return 0;
}
)OKMS", 0);
}

// At /O2 a call `x = pick(-3);` of `int pick(int v) { if (v < 0) return 100; return v * 2; }` was inlined with its
// nested return copied as it was, so the caller itself returned 100 ([stmt.return] 1: a return leaves the function it
// is in). Round 37: exit 100 at /O2 (the /O0 and /O1 builds were right).
static void r38_inline_nested_return(Tally& tally) {
    std::printf("r38_inline_nested_return\n");
    okayms_test::run_both(kRunEh, tally, "inline_nested_return", R"OKMS(
static int pick(int v) { if (v < 0) return 100; return v * 2; }
static int* first(int* p) { if (p == 0) return 0; return p + 1; }
static int g_calls = 0;
static void bump(int v) { if (v > 5) return; ++g_calls; }
int entry(void) {
  int x = 0;
  x = pick(-3);
  int y = 0;
  y = pick(4);
  if (!(x == 100 && y == 8)) return 1;
  int arr[3] = {1, 2, 3};
  int* q = 0;
  q = first(arr);
  if (*q != 2) return 2;
  bump(9);
  bump(1);
  if (g_calls != 1) return 3;
  return 0;
}
)OKMS", 0);
}

// std::to_string of float and double ([string.conversions] 7, "%f": six digits after the point; before Round 38 the int
// overload took them: to_string(2.5f) was "2"), and a class template instance made while a class it holds was being
// defined (pair<std::string, Node> made inside Node by its std::map) laid out again once that class is complete
// (Round 37: sizeof the pair was the string's alone, exit 5, and the map wrote past its storage).
static void r38_to_string_and_layout(Tally& tally) {
    std::printf("r38_to_string_and_layout\n");
    okayms_test::run_both(kRunEh, tally, "to_string_and_layout", R"OKMS(
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
struct Node {
  using Map = std::map<std::string, Node>;
  using MapRef = std::shared_ptr<Map>;
  std::string text;
  long long n = 0;
  MapRef kids;
};
int entry(void) {
  if (std::to_string(2.5f) != "2.500000" || std::to_string(-0.125) != "-0.125000") return 1;
  if (std::to_string(1e20) != "100000000000000000000.000000" || std::to_string(123456.0000004) != "123456.000000") return 2;
  if (std::to_string(0.0000005) != "0.000000" && std::to_string(0.0000005) != "0.000001") return 3;
  long L = -7;
  unsigned long UL = 9;
  if (std::to_string(L) != "-7" || std::to_string(UL) != "9" || std::to_string(1.75) != "1.750000") return 4;
  if (sizeof(std::pair<std::string, Node>) < sizeof(std::string) + sizeof(Node)) return 5;
  Node root;
  root.kids = std::make_shared<Node::Map>();
  (*root.kids)["b"].text = "second, long enough to be on the heap";
  (*root.kids)["a"].n = 5;
  (*root.kids)["c"].text = "third, also long enough to be on the heap";
  std::string keys;
  for (auto& kv : *root.kids) keys += kv.first;
  if (!(keys == "abc" && (*root.kids)["b"].text[0] == 's' && (*root.kids)["c"].text[0] == 't' && (*root.kids)["a"].n == 5)) return 6;
  std::vector<std::pair<std::string, Node>> list;
  for (int i = 0; i < 9; ++i) list.push_back(std::make_pair(std::string(1, (char)('a' + i)), Node{}));
  list.insert(list.begin(), std::make_pair(std::string("z"), Node{}));
  if (!(list.size() == 10 && list[0].first == "z" && list[9].first == "i")) return 7;
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r38_temps_unwind(tally);
    r38_temps_unwind_more(tally);
    r38_local_class_members(tally);
    r38_array_member_copy(tally);
    r38_array_member_move(tally);
    r38_xvalue_cast(tally);
    r38_ternary_branches(tally);
    r38_ternary_branches_more(tally);
    r38_brace_elision(tally);
    r38_brace_elision_members(tally);
    r38_lambdas(tally);
    r38_names(tally);
    r38_ctor_by_value_params(tally);
    r38_variant_get_if_o2(tally);
    r38_inline_nested_return(tally);
    r38_to_string_and_layout(tally);
    return tally.finish(16);
}
