// Round 40: virtual base classes ([class.mi] 4-6, [class.base.init] 7 and 13, [class.dtor] 13, [class.copy.ctor] 14,
// [class.copy.assign] 12, [conv.ptr] 3, [expr.static.cast] 11), designed from the standard and Microsoft's public
// description of the virtual base table (vbtable). No engine file uses them yet, so these programs prove them: each
// returns 0 when all of its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0,
// /O1 and /O2 and run under Wine with okay-ms's own heap and exception runtime, and MinGW g++ builds the same text and
// must agree (program_check.hpp). The layouts differ from g++'s (Itanium), so no program compares sizes or offsets with
// it. No code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r40", {}, false, true};      // own heap and exception runtime
const okayms_test::ProgramRun kRunEhRtti{"r40", {}, true, true};   // and g++ with run-time type information
}  // namespace

// One subobject for a virtual base named by two bases (the diamond, [class.mi] 4): its members read and written through
// either path are the same, the most-derived class's initializer makes it ([class.base.init] 13.1), and a pointer to it
// is the same from every path ([conv.ptr] 3; null stays null). Round 39: "virtual base classes are not supported with
// several bases".
static void r40_shared_base(Tally& tally) {
    std::printf("r40_shared_base\n");
    okayms_test::run_both(kRunEh, tally, "shared_base", R"OKMS(
struct V { int v; V() : v(7) {} V(int x) : v(x) {} int get() const { return v; } };
struct A : virtual V { int a; A() : V(1), a(10) {} int av() const { return v + a; } };
struct B : virtual V { int b; B() : V(2), b(20) {} };
struct D : A, B { int d; D() : V(5), d(30) {} };
static int via_v(const V& r) { return r.v; }
static int via_a(const A* p) { return p->v * 100 + p->a; }
int entry(void) {
  V v0; CK(1, v0.v == 7);
  A a; CK(2, a.v == 1 && a.a == 10 && a.av() == 11);
  D d;
  CK(3, d.v == 5 && d.a == 10 && d.b == 20 && d.d == 30);
  CK(4, via_v(d) == 5 && via_a(&d) == 510);
  A* pa = &d; B* pb = &d;
  CK(5, pa->v == 5 && pb->v == 5);
  pa->v = 9;
  CK(6, pb->v == 9 && d.get() == 9 && pa->av() == 19);
  V* pv = &d; V* pv2 = pa; V* pv3 = pb;
  CK(7, pv == pv2 && pv2 == pv3 && pv->v == 9);
  CK(8, (char*)pv != (char*)&d);
  A* none = 0; V* nv = none; CK(9, nv == 0);
  CK(10, sizeof(D) >= sizeof(int) * 4);
  return 0;
}
)OKMS", 0);
}

// Construction and destruction order ([class.base.init] 13, [class.dtor] 13): virtual bases first, in a depth-first
// left-to-right walk of the base graph, each where the walk leaves it; then the direct bases; then the members; the
// destructors in exactly the reverse order. A virtual base is made and destroyed once, by the complete object only.
static void r40_order(Tally& tally) {
    std::printf("r40_order\n");
    okayms_test::run_both(kRunEh, tally, "order", R"OKMS(
#include <new>
static int g_log[64];
static int g_n = 0;
static void note(int x) { g_log[g_n++] = x; }
struct Z { int z; Z() : z(1) { note(1); } ~Z() { note(-1); } };
struct A : virtual Z { int a; A() : a(2) { note(2); } ~A() { note(-2); } };
struct Q { int q; Q() : q(3) { note(3); } ~Q() { note(-3); } };
struct P : virtual Q { int p; P() : p(4) { note(4); } ~P() { note(-4); } };
struct X : P, virtual A { int x; X() : x(5) { note(5); } ~X() { note(-5); } };
struct M { int m; M() : m(6) { note(6); } ~M() { note(-6); } };
struct Y : virtual Q, X { M mem; Y() { note(7); } ~Y() { note(-7); } };
static int sum() { int s = 0; for (int i = 0; i < g_n; ++i) s = s * 3 + g_log[i] + 10; return s; }
int entry(void) {
  { X x; CK(1, g_n == 5 && g_log[0] == 3 && g_log[1] == 1 && g_log[2] == 2 && g_log[3] == 4 && g_log[4] == 5);
    CK(2, x.z == 1 && x.q == 3 && x.a == 2 && x.p == 4 && x.x == 5); }
  CK(3, g_n == 10 && g_log[5] == -5 && g_log[6] == -4 && g_log[7] == -2 && g_log[8] == -1 && g_log[9] == -3);
  g_n = 0;
  { Y y; CK(4, y.q == 3 && y.z == 1 && y.mem.m == 6); }
  CK(5, g_n == 14);
  CK(6, g_log[0] == 3 && g_log[1] == 1 && g_log[2] == 2 && g_log[3] == 4 && g_log[4] == 5 && g_log[5] == 6 && g_log[6] == 7);
  CK(7, g_log[7] == -7 && g_log[8] == -6 && g_log[9] == -5 && g_log[10] == -4 && g_log[11] == -2 && g_log[12] == -1 && g_log[13] == -3);
  g_n = 0;
  { X* px = new X; A* pa = px; CK(8, pa->z == 1 && pa->a == 2); delete px; }
  CK(9, g_n == 10 && g_log[9] == -3);
  return 0;
}
)OKMS", 0);
}

// Virtual functions of a virtual base, overridden on one path or by the most-derived class, called through a pointer or
// reference to any base, and virtual destructors through each base (delete through the virtual base runs every
// destructor once). The slots of a virtual base's table get adjustor thunks made for each class's own layout.
static void r40_virtual_functions(Tally& tally) {
    std::printf("r40_virtual_functions\n");
    okayms_test::run_both(kRunEh, tally, "virtual_functions", R"OKMS(
#include <new>
static int g_dead = 0;
struct Animal { int legs; Animal() : legs(4) {} virtual ~Animal() { g_dead += 1; } virtual int sound() const { return 1; } virtual int kind() const { return 100; } int base_legs() const { return legs; } };
struct Mammal : virtual Animal { int fur; Mammal() : fur(2) {} int sound() const override { return 10 + fur; } ~Mammal() { g_dead += 10; } };
struct Winged : virtual Animal { int wings; Winged() : wings(2) {} virtual int fly() const { return wings * 3; } ~Winged() { g_dead += 100; } };
struct Bat : Mammal, Winged { int sonar; Bat() : sonar(7) { legs = 2; } int sound() const override { return 50 + sonar; } int fly() const override { return 99; } ~Bat() { g_dead += 1000; } };
struct Cat : Mammal { int kind() const override { return 200 + legs; } };
static int call_sound(const Animal& a) { return a.sound(); }
static int call_kind(const Animal* a) { return a->kind(); }
static int call_mammal(const Mammal* m) { return m->sound() * 1000 + m->kind(); }
static int fly_of(const Winged& w) { return w.fly(); }
int entry(void) {
  Bat b;
  CK(1, b.sound() == 57 && b.fly() == 99 && b.legs == 2);
  CK(2, call_sound(b) == 57 && call_kind(&b) == 100 && call_mammal(&b) == 57100 && fly_of(b) == 99);
  Mammal m;
  CK(3, call_sound(m) == 12 && call_mammal(&m) == 12100);
  Cat c;
  CK(4, call_kind(&c) == 204 && call_mammal(&c) == 12204 && c.base_legs() == 4);
  Winged w;
  CK(5, fly_of(w) == 6 && call_sound(w) == 1);
  Animal* pa = new Bat;
  CK(6, pa->sound() == 57 && pa->legs == 2);
  g_dead = 0;
  delete pa;
  CK(7, g_dead == 1111);
  Mammal* pm = new Cat;
  g_dead = 0;
  delete pm;
  CK(8, g_dead == 11);
  Winged* pw = new Bat;
  g_dead = 0;
  delete pw;
  CK(9, g_dead == 1111);
  return 0;
}
)OKMS", 0);
}

// The implicit copy constructor and copy assignment of a class with virtual bases (the source may be a base of a larger
// object, so its virtual base is found through its own table), a class template with a virtual base (Round 39 read a
// template's `virtual` base as a plain one: silent wrong layout), std::vector of such objects, and a virtual base
// destroyed when a later member's constructor throws ([except.ctor] 3).
static void r40_copies_templates_unwinding(Tally& tally) {
    std::printf("r40_copies_templates_unwinding\n");
    okayms_test::run_both(kRunEh, tally, "copies", R"OKMS(
#include <new>
#include <string>
#include <vector>
struct Named { std::string name; int id; Named() : name("none"), id(0) {} explicit Named(const char* n) : name(n), id(1) {} };
struct Left : virtual Named { std::string l; Left() : l("L") {} };
struct Right : virtual Named { std::vector<int> r; Right() { r.push_back(3); } };
struct Both : Left, Right { int k; Both() : Named("both"), k(5) {} };
template <class T> struct Holder : virtual T { int h = 8; };
struct Plain { int p = 4; };
static int g_built = 0;
struct Thrower { Thrower() { throw 7; } };
struct Counted { Counted() { ++g_built; } ~Counted() { --g_built; } };
struct L2 : virtual Counted { };
struct Bad : L2 { Thrower t; };
int entry(void) {
  Both b;
  CK(1, b.name == "both" && b.l == "L" && b.r.size() == 1 && b.k == 5);
  Both c = b;
  CK(2, c.name == "both" && c.r[0] == 3 && c.l == "L");
  c.name += "!";
  CK(3, b.name == "both" && c.name == "both!");
  Both d;
  d.name = "dd";
  d = c;
  CK(4, d.name == "both!" && d.r.size() == 1);
  Left& lref = b;
  Left lcopy = lref;  // copied from the Left part of a Both: the Named part found through b's table
  CK(5, lcopy.name == "both" && lcopy.l == "L");
  Left l2;
  CK(6, l2.name == "none" && l2.id == 0);
  l2 = lref;
  CK(7, l2.name == "both" && l2.id == 1);
  Holder<Plain> hp;
  CK(8, hp.p == 4 && hp.h == 8);
  Plain* pp = &hp;
  CK(9, pp->p == 4);
  int caught = 0;
  try { Bad bad; (void)bad; } catch (int e) { caught = e; }
  CK(10, caught == 7 && g_built == 0);
  std::vector<Both> many(3);
  many[1].name = "one";
  CK(11, many[0].name == "both" && many[1].name == "one" && many[2].k == 5);
  many.push_back(b);
  CK(12, many.size() == 4 && many[3].name == "both" && many[1].name == "one");
  return 0;
}
)OKMS", 0);
}

// Final overriders across virtual bases: one in an intermediate class and one in the most-derived class, a virtual base
// with two bases of its own whose second table is overridden from outside, Base::f() through a virtual base, an initializer for an
// indirect virtual base given by the most-derived class, arrays and delete[].
static void r40_overriders(Tally& tally) {
    std::printf("r40_overriders\n");
    okayms_test::run_both(kRunEh, tally, "overriders", R"OKMS(
#include <new>
struct W { int w; W() : w(1) {} W(int x) : w(x) {} virtual int f() const { return w; } virtual int g() const { return 2; } virtual ~W() {} };
struct X : virtual W { int x; X() : x(10) {} int f() const override { return 100 + x; } int callf() const { return f(); } int wf() const { return W::f(); } };
struct Y : X, virtual W { int y; Y() : W(3), y(20) {} int g() const override { return 300 + y + w; } };
struct Pp { int p = 5; virtual int pv() const { return p; } virtual ~Pp() {} };
struct Qq { int q = 6; virtual int qv() const { return q; } virtual ~Qq() {} };
struct V2 : Pp, Qq { int v2 = 7; };
struct D2 : virtual V2 { int d2 = 8; int qv() const override { return 1000 + d2 + q; } };
struct E2 : D2 { int pv() const override { return 2000 + p + d2; } };
static int qcall(const Qq& r) { return r.qv(); }
static int pcall(const Pp* r) { return r->pv(); }
struct Top { int t; Top(int v) : t(v) {} };
struct Mid : virtual Top { Mid() : Top(1) {} };
struct Low : Mid { Low() : Top(42) {} };
int entry(void) {
  Y y;
  const W& wr = y;
  CK(1, wr.f() == 110 && wr.g() == 323 && y.callf() == 110 && y.wf() == 3);
  X* px = &y;
  CK(2, px->g() == 323 && px->f() == 110);
  X x;
  const W& wx = x;
  CK(3, wx.f() == 110 && wx.g() == 2 && x.wf() == 1);
  E2 e;
  CK(4, qcall(e) == 1014 && pcall(&e) == 2013);
  D2 d;
  CK(5, qcall(d) == 1014 && pcall(&d) == 5);
  V2* pv = &e;
  CK(6, pv->qv() == 1014 && pv->pv() == 2013 && pv->v2 == 7);
  Low low;
  CK(7, low.t == 42);
  Mid mid;
  CK(8, mid.t == 1);
  Y* arr = new Y[3];
  arr[2].y = 5;
  CK(9, arr[2].g() == 308 && arr[0].g() == 323);
  delete[] arr;
  W* pw = new Y;
  CK(10, pw->f() == 110 && pw->g() == 323);
  delete pw;
  return 0;
}
)OKMS", 0);
}

// An overrider in a virtual base placed after the table's virtual base (its adjustor thunk adds instead of subtracting),
// typeid and dynamic_cast to the complete class from a virtual base (the whole object found through the table's offset
// slot), plain and virtual bases mixed in one list, and a copy of such a class. Found while writing this test: a
// virtual base table entry is negative for a virtual base placed before the subobject, and was added zero-extended
// (a hang through `const X&`); it is widened with its sign now.
static void r40_rtti_and_mixed(Tally& tally) {
    std::printf("r40_rtti_and_mixed\n");
    okayms_test::run_both(kRunEhRtti, tally, "rtti_mixed", R"OKMS(
#include <new>
#include <typeinfo>
struct W { int w = 1; virtual int f() const { return w; } virtual int h() const { return 7; } virtual ~W() {} };
struct X : virtual W { int x = 10; int f() const override { return 100 + x + w; } };
struct Z : virtual X { int z = 20; int h() const override { return 200 + z + x; } };
struct B1 { int b1 = 3; };
struct V1 { int v1 = 4; };
struct B2 { int b2 = 5; virtual int bv() const { return b2; } virtual ~B2() {} };
struct V2 { int v2 = 6; };
struct E : B1, virtual V1, B2, virtual V2 { int e = 9; int bv() const override { return 50 + v1 + v2 + b1; } };
static int fz(const W& r) { return r.f() * 1000 + r.h(); }
int entry(void) {
  Z z;
  CK(1, fz(z) == 111 * 1000 + 230);
  const X& xr = z;
  CK(2, xr.f() == 111 && xr.h() == 230 && xr.w == 1);
  W* pw = new Z;
  CK(3, pw->f() == 111 && pw->h() == 230);
  CK(4, typeid(*pw) == typeid(Z));
  Z* back = dynamic_cast<Z*>(pw);
  CK(5, back != 0 && back->z == 20 && back->x == 10);
  delete pw;
  E e;
  CK(6, e.b1 == 3 && e.v1 == 4 && e.b2 == 5 && e.v2 == 6 && e.e == 9);
  B2& b2 = e;
  CK(7, b2.bv() == 63);
  V2* pv2 = &e; V1* pv1 = &e;
  CK(8, pv2->v2 == 6 && pv1->v1 == 4);
  E e2 = e;
  e2.v2 = 60;
  CK(9, e2.v2 == 60 && e.v2 == 6 && e2.bv() == 117);
  return 0;
}
)OKMS", 0);
}

// Silent wrong code before Round 40: a diamond whose two sides each name the base `virtual` once (L : virtual V and
// R : virtual V) compiled, with two V subobjects (Round 39: exit 1, a store through L& not seen through R&), and a class
// template's `virtual` base was read as a plain base (Round 39: exit 3).
static void r40_diamond_silent(Tally& tally) {
    std::printf("r40_diamond_silent\n");
    okayms_test::run_both(kRunEh, tally, "diamond_silent", R"OKMS(
struct V { int v = 1; };
struct L : virtual V { int l = 2; };
struct R : virtual V { int r = 3; };
struct D : L, R { int d = 4; };
template <class T> struct TL : virtual T { int tl = 5; };
template <class T> struct TR : virtual T { int tr = 6; };
struct U { int u = 7; };
struct E : TL<U>, TR<U> { };
static int left_v(L& x) { return x.v; }
static int right_v(R& x) { return x.v; }
int entry(void) {
  D d;
  L& l = d;
  R& r = d;
  l.v = 50;
  CK(1, r.v == 50 && d.v == 50 && right_v(d) == 50);
  r.v = 60;
  CK(2, left_v(d) == 60 && d.l == 2 && d.r == 3 && d.d == 4);
  E e;
  TL<U>& tl = e;
  TR<U>& tr = e;
  tl.u = 70;
  CK(3, tr.u == 70 && e.u == 70 && e.tl == 5 && e.tr == 6);
  return 0;
}
)OKMS", 0);
}

// Floating literals are correctly rounded ([lex.fcon] 3, IEEE 754 binary64 and binary32, ties to even), subnormals
// included, every digit counted. Found by the linked printf suite (linktests/link_text_readers.cpp): the Round 39
// compiler read 4.9e-324 and 1e-310 as 0, cut the significand at 38 digits (the 55-digit halfway cases came out the same)
// and scaled it in 128 bits [exit 1].
static void r40_float_literals(Tally& tally) {
    std::printf("r40_float_literals\n");
    okayms_test::run_both(kRunEh, tally, "float_literals", R"OKMS(
#include <cstring>
static unsigned long long B(double d) { unsigned long long u; std::memcpy(&u, &d, 8); return u; }
static unsigned int F(float f) { unsigned int u; std::memcpy(&u, &f, 4); return u; }
int entry(void) {
  CK(1, B(4.9e-324) == 0x1ull && B(2.4703282292062328e-324) == 0x1ull && B(2.4703282292062327e-324) == 0ull);
  CK(2, B(2.2250738585072009e-308) == 0xfffffffffffffull && B(1e-310) == 0x12688b70e62bull);
  CK(3, B(1.00000000000000011102230246251565404236316680908203126) == 0x3ff0000000000001ull);
  CK(4, B(1.00000000000000011102230246251565404236316680908203125) == 0x3ff0000000000000ull);
  CK(5, B(1.7976931348623157e308) == 0x7fefffffffffffffull && B(1.7976931348623158e308) == 0x7fefffffffffffffull);
  CK(6, B(0.1) == 0x3fb999999999999aull && B(123456789012345678901234567890e-10) == 0x43e56a95319d63e1ull);
  CK(7, F(1.4e-45f) == 1u && F(7.0e-46f) == 0u && F(1.17549435e-38f) == 0x800000u && F(3.4028235e38f) == 0x7f7fffffu);
  CK(8, F(0.1f) == 0x3dcccccdu && B(-0.0) == 0x8000000000000000ull && B(1e-400) == 0ull);
  CK(9, B(9007199254740993.0) == 0x4340000000000000ull && B(9007199254740995.0) == 0x4340000000000002ull);
  CK(10, B(0.000000000000000000000000000000000000000000000000000000001) == 0x34191bc08eac9a41ull);
  return 0;
}
)OKMS", 0);
}

// A for loop's step that is a comma expression with a class temporary (`p = p.parent_path(), ++depth`; [expr.comma] 1,
// [class.temporary] 4): the new Windows-survey blocker shared/ProjectDelete.hpp gave NetworkManager.cpp after #1409.
// Round 39: "a temporary with a destructor in a loop condition is not supported here".
static void r40_comma_step(Tally& tally) {
    std::printf("r40_comma_step\n");
    okayms_test::run_both(kRunEh, tally, "comma_step", R"OKMS(
#include <string>
struct P { std::string s; P() {} P(const std::string& x) : s(x) {} P parent() const { return s.empty() ? P() : P(s.substr(1)); } bool empty() const { return s.empty(); } };
static int walk(const P& start) {
  int depth = 0;
  for (P p = start; !p.empty() && depth < 32; p = p.parent(), ++depth) { }
  return depth;
}
static int walk2(const P& start) {
  int depth = 0;
  for (P p = start; !p.empty(); p = p.parent()) ++depth;
  return depth;
}
// The class assignment as the right operand (`++i, d = d.parent_path()`, BuildPipeline.cpp): the value of the step is
// the assigned object; with Round 40's first form "a temporary with a destructor in a loop condition is not supported".
static int walk3(const P& start) {
  int n = 0;
  P p = start;
  for (int i = 0; i < 3 && !p.empty(); ++i, p = p.parent()) n += i + 1;
  return n * 10 + (int)p.s.size();
}
struct Q { std::string s; Q() {} Q(const std::string& x) : s(x) {} Q& operator=(const Q& o) { s = o.s + ""; return *this; }
           Q parent() const { return s.empty() ? Q() : Q(s.substr(1)); } };
static int walk4(const Q& start) {
  int n = 0;
  Q q = start;
  for (int i = 0; !q.s.empty(); ++i, q = q.parent(), ++n) { }
  return n;
}
int entry(void) {
  CK(1, walk(P("abcd")) == 4);
  CK(2, walk2(P("abc")) == 3);
  CK(3, walk3(P("abcdef")) == 63);
  CK(4, walk3(P("ab")) == 30);
  CK(5, walk4(Q("abcde")) == 5);
  return 0;
}
)OKMS", 0);
}

// What is refused, with a message rather than wrong code: a cast from a virtual base down to a class derived from it
// ([expr.static.cast] 11 makes it ill-formed), and a pointer to a member of a virtual base (own limit).
static void r40_refused(Tally& tally) {
    std::printf("r40_refused\n");
    const std::string classes = "struct V { int v; };\nstruct D : virtual V { int d; };\n";
    okayms_test::expect_error(tally, "static_cast down", classes + "int f(V* p) { return static_cast<D*>(p)->d; }\n",
                              "a cast from the virtual base V to D");
    okayms_test::expect_error(tally, "C-style cast down", classes + "int f(V* p) { return ((D*)p)->d; }\n",
                              "a cast from the virtual base V to D");
    okayms_test::expect_error(tally, "member pointer", classes + "int f() { int D::*pm = &D::v; return pm != 0; }\n",
                              "a pointer to a member of a virtual base");
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r40_shared_base(tally);
    r40_order(tally);
    r40_virtual_functions(tally);
    r40_copies_templates_unwinding(tally);
    r40_overriders(tally);
    r40_rtti_and_mixed(tally);
    r40_diamond_silent(tally);
    r40_float_literals(tally);
    r40_comma_step(tally);
    r40_refused(tally);
    return tally.finish(10);
}
