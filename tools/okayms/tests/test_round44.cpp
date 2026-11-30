// Round 44: the gaps Round 43 left and the wrong code found while linking more engine unit tests. Each program returns
// 0 when all of its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0, /O1 and
// /O2 and run under Wine, and MinGW g++ builds and runs the same text (program_check.hpp). The runtime parts (argc and
// argv, _putenv_s, std::merge) are in linktests/link_round44.cpp, run by test_engine_link. Written from ISO/IEC 14882
// (the sections named at each test), Microsoft's public decoration rules and its documentation of __cpuid, __cpuidex and
// _xgetbv. No code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r44", {}, false, true};  // own heap and exception runtime, compared with g++
const okayms_test::ProgramRun kRunOwn{"r44", {}, false, true, true};  // okay-cl only (okay-ms's own <intrin.h>)
}  // namespace

// Two overloads that differ only in the type of a function pointer parameter ([over.load], [dcl.fct] 14: the
// parameter-type-list is part of the function's type). Before this round okay-ms decorated a pointer to a function as
// a pointer to int ("PEAH"), so the two had one signature: the second definition was "duplicate symbol apply" and a
// call of either reached one body. The decorated names are P6AHH@Z and P6AHHH@Z now (the public decoration rules).
static void r44_function_pointer_overloads(Tally& tally) {
    std::printf("r44_function_pointer_overloads\n");
    okayms::ObjectFile obj;
    okayms_test::run_both(kRunEh, tally, "function_pointer_overloads", R"OKMS(
static int one(int a) { return a + 1; }
static int two(int a, int b) { return a * b; }
int apply(int (*f)(int)) { return f(5); }
int apply(int (*f)(int, int)) { return f(5, 6); }
namespace ns { int call(int (*f)(int), int v) { return f(v); } int call(int (*f)(int, int), int v) { return f(v, v); } }
int entry(void) {
  CK(1, apply(one) == 6);
  CK(2, apply(two) == 30);
  CK(3, ns::call(one, 9) == 10 && ns::call(two, 4) == 16);
  int (*p1)(int) = one;
  int (*p2)(int, int) = two;
  CK(4, apply(p1) == 6 && apply(p2) == 30);
  return 0;
}
)OKMS", 0, &obj);
    bool one_arg = false;
    bool two_args = false;
    for (const okayms::Symbol& s : obj.symbols) {
        if (s.name == "?apply@@YAHP6AHH@Z@Z") one_arg = true;
        if (s.name == "?apply@@YAHP6AHHH@Z@Z") two_args = true;
    }
    CHECK(tally, one_arg && two_args);
    if (!(one_arg && two_args)) std::fprintf(stderr, "  apply's decorated names are not P6AHH@Z and P6AHHH@Z\n");
}

// std::is_invocable<F&, A...> for lambdas that decay to function pointers ([meta.rel], [expr.prim.lambda.closure] 7).
// Before this round `F&` of a function pointer type was the class template instance "is_invocable<int*&, ...>" for
// every lambda (the reference dropped the function's type), so the first lambda's answer was every lambda's answer:
// tests/test_jobs.cpp's ParallelReduce took the two-argument branch for a one-argument lambda ("wrong number of
// arguments to function pointer").
static void r44_invocable_lambdas(Tally& tally) {
    std::printf("r44_invocable_lambdas\n");
    okayms_test::run_both(kRunEh, tally, "invocable_lambdas", R"OKMS(
#include <type_traits>
#include <cstddef>
template <class M> int f(M&& m) { (void)m; return std::is_invocable_v<M&, std::size_t, std::size_t> ? 2 : 1; }
template <class M> int g(M&& m) {
  auto l = [&](std::size_t b, std::size_t e) {
    if constexpr (std::is_invocable_v<M&, std::size_t, std::size_t>) return (int)m(b, e);
    else return (int)m(b) + 100;
  };
  return l(1, 2);
}
int entry(void) {
  int k = 3;
  CK(1, f([](std::size_t i) { return i == 7; }) == 1);
  CK(2, f([](std::size_t i, std::size_t j) { return i == j; }) == 2);
  CK(3, f([&](std::size_t i) { return i == (std::size_t)k; }) == 1);
  CK(4, f([](std::size_t i) { return i == 8; }) == 1);
  CK(5, g([](std::size_t i) { return (int)i; }) == 101);
  CK(6, g([](std::size_t i, std::size_t j) { return (int)(i + j); }) == 3);
  return 0;
}
)OKMS", 0);
}

// A function at global scope that calls itself from a lambda in its own body, with a reference parameter captured by
// reference ([basic.scope.pdecl] 1: the function is declared before its body; [expr.prim.lambda.capture] 12). Before
// this round the call inside the lambda was a call of a not yet declared function, and the captured reference was
// passed as the object's bytes, not its address: a hang or an access violation (tests/test_jobs.cpp's FibJobs).
static void r44_recursive_lambda_call(Tally& tally) {
    std::printf("r44_recursive_lambda_call\n");
    okayms_test::run_both(kRunEh, tally, "recursive_lambda_call", R"OKMS(
#include <functional>
struct Sys { int z = 9; int calls = 0; void Submit(std::function<void()> f) { ++calls; f(); } };
template <class F> void runt(F f) { f(); }
long G(Sys& s, int n) { if (n < 1) return s.z; s.z += 1; return G(s, n - 1); }
long H(Sys& s, int n) { if (n < 1) return s.z; long a = 0; runt([&] { s.z += 1; a = H(s, n - 1); }); return a; }
namespace q { long J(Sys& s, int n) { if (n < 1) return s.z; long a = 0; runt([&] { s.z += 1; a = J(s, n - 1); }); return a; } }
long Fib(Sys& s, int n) {
  if (n < 2) return n;
  long a = 0, b = 0;
  s.Submit([&] { a = Fib(s, n - 1); });
  s.Submit([&] { b = Fib(s, n - 2); });
  return a + b;
}
int entry(void) {
  Sys s; Sys t; Sys u; Sys v;
  CK(1, G(s, 3) == 12);
  CK(2, H(t, 3) == 12);
  CK(3, q::J(u, 3) == 12);
  CK(4, Fib(v, 12) == 144 && v.calls == 464);
  return 0;
}
)OKMS", 0);
}

// A qualified name after a using-directive ([namespace.qual], [namespace.udir] 2): `backend::Request` at global scope
// after `using namespace okayac;` is okayac::backend::Request, not okay::backend::Request. Before this round both matched
// as suffixes and the first declared won; the returned object then "could not be converted" (tests/
// test_anticheat_rules.cpp, AntiCheatBackend.hpp beside Backend/Transport.hpp).
static void r44_using_directive_qualified(Tally& tally) {
    std::printf("r44_using_directive_qualified\n");
    okayms_test::run_both(kRunEh, tally, "using_directive_qualified", R"OKMS(
namespace okay { namespace backend { struct Request { int method; int url; int t; }; } }
namespace okayac { namespace backend { struct Request { int method = 1; int path = 0; }; }
struct Log { static backend::Request Make() { backend::Request r; r.method = 2; r.path = 7; return r; } };
}
using namespace okayac;
int entry(void) {
  const backend::Request r = Log::Make();
  CK(1, r.method == 2 && r.path == 7);
  CK(2, sizeof(backend::Request) == 2 * sizeof(int));
  okay::backend::Request o{1, 2, 3};
  CK(3, o.t == 3);
  return 0;
}
)OKMS", 0);
}

// new C() and new C{} of a class whose default constructor is not user-provided but not trivial (a std::string member)
// are value-initialization: the object is zeroed, then the constructor runs ([dcl.init] 8.2, [expr.new] 18.2). The heap
// is filled with a pattern first, so the program sees left-over bytes when the zeroing is missing (Round 43 zeroed only
// classes without constructors).
static void r44_value_init_new(Tally& tally) {
    std::printf("r44_value_init_new\n");
    okayms_test::run_both(kRunEh, tally, "value_init_new", R"OKMS(
#include <cstring>
#include <cstdlib>
#include <string>
#include <new>
struct S { int a; double b; std::string s; int c[3]; };
struct T { int x; S inner; virtual ~T() {} int y; };
struct U { U() = default; int k; std::string t; };
struct User { User() : s("x") {} int keep; std::string s; };
int entry(void) {
  for (int round = 0; round < 3; ++round) {
    void* junk[4];
    for (int i = 0; i < 4; ++i) { junk[i] = std::malloc(256); std::memset(junk[i], 0x5A, 256); }
    for (int i = 0; i < 4; ++i) std::free(junk[i]);
    S* p = new S();
    CK(1, p->a == 0 && p->b == 0.0 && p->c[0] == 0 && p->c[1] == 0 && p->c[2] == 0 && p->s.empty());
    T* q = new T{};
    CK(2, q->x == 0 && q->y == 0 && q->inner.a == 0 && q->inner.c[2] == 0);
    U* u = new U();
    CK(3, u->k == 0);
    S* r = new (std::nothrow) S();
    CK(4, r != nullptr && r->a == 0 && r->c[1] == 0);
    double store[sizeof(S) / 8 + 1];
    std::memset(store, 0x77, sizeof(S));
    S* pl = new (store) S();
    CK(5, pl->a == 0 && pl->b == 0.0);
    pl->~S();
    User* w = new User();
    CK(6, w->s == "x");
    delete p; delete q; delete u; delete r; delete w;
  }
  return 0;
}
)OKMS", 0);
}

// Try statements one after another, in loops and nested, with objects that have destructors, now that a try statement's
// records are taken again by a later try in the same function and the records of objects and handlers are 6 pointers,
// not 16 (runtime/eh.c reads slots 0 to 5 of those). Every throw must reach the right handler and destroy what it
// leaves, in order ([except.ctor] 1-3, [except.handle]).
static void r44_try_records(Tally& tally) {
    std::printf("r44_try_records\n");
    okayms_test::run_both(kRunEh, tally, "try_records", R"OKMS(
static int log_[64];
static int n_ = 0;
struct D { int id; D(int i) : id(i) {} ~D() { if (n_ < 64) log_[n_++] = id; } };
static void boom(int v) { if (v > 0) throw v; }
int entry(void) {
  int caught = 0;
  try { D a(1); boom(1); } catch (int e) { caught += e; }
  try { D b(2); boom(0); } catch (...) { caught += 100; }
  for (int i = 0; i < 3; ++i) {
    try { D c(10 + i); if (i == 1) boom(5); } catch (int e) { caught += e * 10; }
  }
  try {
    D outer(20);
    try { D inner(21); boom(2); } catch (int e) { D h(22); caught += e * 1000; boom(3); }
  } catch (int e) { caught += e * 10000; }
  try { boom(4); } catch (long) { caught = -1; } catch (int e) { D last(30); caught += e * 100000; }
  CK(1, caught == 1 + 50 + 2000 + 30000 + 400000);
  static const int want[] = {1, 2, 10, 11, 12, 21, 22, 20, 30};
  CK(2, n_ == 9);
  for (int i = 0; i < 9; ++i) CK(3 + i, log_[i] == want[i]);
  return 0;
}
)OKMS", 0);
}

// The processor-information intrinsics (Microsoft's documentation of __cpuid, __cpuidex and _xgetbv; okay-ms's own
// <intrin.h>, so only okay-cl builds this one): leaf 0 gives the highest leaf and the vendor's twelve letters, every x64
// processor has SSE and SSE2 (leaf 1, EDX bits 25 and 26), __cpuid is __cpuidex with subleaf 0, and when the system has
// turned on XSAVE (leaf 1, ECX bit 27) XCR0 has the x87 and SSE state bits. Before this round the names were unknown
// functions (engine/src/Platform/Hardware.cpp did not compile).
static void r44_cpuid(Tally& tally) {
    std::printf("r44_cpuid\n");
    okayms_test::run_both(kRunOwn, tally, "cpuid", R"OKMS(
#include <intrin.h>
int entry(void) {
  int r[4] = {0, 0, 0, 0};
  int s[4] = {0, 0, 0, 0};
  __cpuid(r, 0);
  __cpuidex(s, 0, 0);
  CK(1, r[0] >= 1);
  CK(2, r[0] == s[0] && r[1] == s[1] && r[2] == s[2] && r[3] == s[3]);
  const char* v = (const char*)&r[1];
  for (int i = 0; i < 4; ++i) CK(3, (v[i] >= 'A' && v[i] <= 'Z') || (v[i] >= 'a' && v[i] <= 'z'));
  int f[4] = {0, 0, 0, 0};
  __cpuid(f, 1);
  CK(4, ((unsigned)f[3] >> 25 & 3u) == 3u);
  if ((unsigned)f[2] >> 27 & 1u) {
    const unsigned long long xcr0 = _xgetbv(0);
    CK(5, (xcr0 & 3ull) == 3ull);
  }
  int a = 7, b = 9;  // locals around the instruction keep their values (rbx, rcx and rdx are saved)
  __cpuidex(s, 7, 0);
  CK(6, a + b == 16);
  return 0;
}
)OKMS", 0);
}

// new C[n] for two classes of one name in two namespaces, and new (std::nothrow) C[n] / T[n] ([expr.new] 12, 20). Before
// this round the helper that makes the array was named after the class's name alone, so new b::Item[3] used a::Item's
// helper (a block of a::Item's size, a::Item's constructor: silent wrong code), and new (std::nothrow) C[n] called the
// throwing operator new[] (the replaced non-throwing one below was never called).
static void r44_array_new(Tally& tally) {
    std::printf("r44_array_new\n");
    okayms_test::run_both(kRunEh, tally, "array_new", R"OKMS(
#include <new>
#include <cstdlib>
#include <cstddef>
namespace a { struct Item { int v; Item() : v(1) {} ~Item() {} }; }
namespace b { struct Item { long long w[4]; Item() { w[0] = 2; w[3] = 5; } ~Item() {} }; }
static int made = 0;
static int nothrow_calls = 0;
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { ++nothrow_calls; return std::malloc(n); }
struct C { int v; C() : v(4) { ++made; } ~C() { --made; } };
int entry(void) {
  a::Item* p = new a::Item[3];
  b::Item* q = new b::Item[3];
  CK(1, p[2].v == 1 && q[2].w[0] == 2 && q[2].w[3] == 5 && q[1].w[3] == 5);
  delete[] p;
  delete[] q;
  C* c = new (std::nothrow) C[5];
  CK(2, c != nullptr && c[4].v == 4 && made == 5);
  delete[] c;
  CK(3, made == 0);
  int* n = new (std::nothrow) int[10];
  CK(4, n != nullptr);
  delete[] n;
  CK(5, nothrow_calls == 2);
  return 0;
}
)OKMS", 0);
}

// std::multiset ([multiset], [associative.reqmts.general] 9): equal elements are kept, in the order they were inserted;
// count, find, erase of a value (every equal element), equal_range, lower_bound and upper_bound. Before this round
// <set> had no multiset (tests/test_guided*.cpp: "expected :: and a member name after a class template instance").
static void r44_multiset(Tally& tally) {
    std::printf("r44_multiset\n");
    okayms_test::run_both(kRunEh, tally, "multiset", R"OKMS(
#include <set>
#include <tuple>
#include <utility>
struct ByKey { bool operator()(const std::pair<int, int>& a, const std::pair<int, int>& b) const { return a.first < b.first; } };
int entry(void) {
  std::multiset<std::tuple<long long, long long, long long>> k;
  k.insert(std::make_tuple(1LL, 2LL, 3LL));
  k.insert(std::make_tuple(0LL, 2LL, 3LL));
  k.insert(std::make_tuple(1LL, 2LL, 3LL));
  CK(1, k.size() == 3 && k.count(std::make_tuple(1LL, 2LL, 3LL)) == 2);
  CK(2, std::get<0>(*k.begin()) == 0);
  std::multiset<int> m{5, 1, 5, 3, 5};
  CK(3, m.count(5) == 3 && *m.begin() == 1 && *m.rbegin() == 5);
  auto r = m.equal_range(5);
  int n = 0;
  for (auto it = r.first; it != r.second; ++it) ++n;
  CK(4, n == 3 && *m.lower_bound(4) == 5 && m.upper_bound(5) == m.end());
  CK(5, m.erase(5) == 3 && m.size() == 2 && *m.rbegin() == 3);
  std::multiset<std::pair<int, int>, ByKey> order;
  order.insert({2, 10});
  order.insert({1, 20});
  order.insert({2, 30});
  order.insert({2, 40});
  int seq[4];
  int i = 0;
  for (const auto& p : order) seq[i++] = p.second;
  CK(6, seq[0] == 20 && seq[1] == 10 && seq[2] == 30 && seq[3] == 40);
  auto f = order.find({2, 0});
  CK(7, f != order.end() && f->second == 10);
  order.erase(f);
  CK(8, order.count({2, 99}) == 2 && order.begin()->second == 20);
  std::multiset<int> copy = m;
  CK(9, copy == m && copy.size() == 2);
  return 0;
}
)OKMS", 0);
}

// A function template and an ordinary function of one name that take the same number of arguments ([over.match.best]
// 2: a better conversion wins; of two equally good candidates the non-template wins). Before this round the choice was
// by the number of arguments only: pick(5) called the template, pick(1.5, 2) the template pick(T, T) (with T deduced from
// the first argument), and in a namespace AppendKeys(lambda, down) went to the ordinary AppendKeys(Backend&, down)
// ("cannot convert from '__lam' to 'Backend'", engine/include/okay/Input/PlatformKeys.hpp).
static void r44_template_vs_plain(Tally& tally) {
    std::printf("r44_template_vs_plain\n");
    okayms_test::run_both(kRunEh, tally, "template_vs_plain", R"OKMS(
#include <vector>
#include <string>
template <class T> int pick(T) { return 1; }
int pick(int) { return 2; }
int pick(double, int) { return 3; }
template <class T> int pick(T, T) { return 4; }
namespace platform { struct Backend { int base = 3; bool IsKeyDown(int k) { return k == base; } }; }
namespace okay { namespace input {
template <class Held> inline void AppendKeys(Held held, std::vector<char>& down) {
  for (int n = 0; n < 6; ++n) if (held(n)) down.push_back((char)n);
}
inline void AppendKeys(platform::Backend& pb, std::vector<char>& down) {
  AppendKeys([&pb](int k) { return pb.IsKeyDown(k); }, down);
}
} }
int entry(void) {
  CK(1, pick(5) == 2);
  CK(2, pick('c') == 1);
  CK(3, pick(1.5, 2) == 3);
  CK(4, pick(1, 2) == 4);
  CK(5, pick(std::string("x")) == 1);
  platform::Backend b;
  std::vector<char> d;
  okay::input::AppendKeys(b, d);
  okay::input::AppendKeys([](int k) { return k == 5; }, d);
  CK(6, d.size() == 2 && d[0] == 3 && d[1] == 5);
  return 0;
}
)OKMS", 0);
}

// A pointer to a function declared in an if condition ([stmt.pre] 1, [stmt.select]; shared/OkayThreads.hpp's
// `if (void (*hook)() = ThreadFinishedHook().load()) hook();`, before "expected an expression"), and the predefined
// __DATE__ and __TIME__ ([cpp.predefined] 1: "Mmm dd yyyy" and "hh:mm:ss"; before "unknown name __TIME__",
// tests/test_browser_game.cpp).
static void r44_condition_and_date(Tally& tally) {
    std::printf("r44_condition_and_date\n");
    okayms_test::run_both(kRunEh, tally, "condition_and_date", R"OKMS(
#include <cstring>
static int n = 0;
static void bump() { ++n; }
static void (*g)() = bump;
static void (*none)() = 0;
int entry(void) {
  if (void (*hook)() = g) hook();
  if (void (*h2)() = none) h2(); else n += 10;
  CK(1, n == 11);
  const char* d = __DATE__;
  const char* t = __TIME__;
  CK(2, std::strlen(d) == 11 && d[3] == ' ' && d[6] == ' ' && d[7] >= '1' && d[7] <= '9');
  CK(3, std::strlen(t) == 8 && t[2] == ':' && t[5] == ':');
  static const char* const months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  bool month_ok = false;
  for (int i = 0; i < 12; ++i) if (std::strncmp(months + 3 * i, d, 3) == 0) month_ok = true;
  CK(4, month_ok);
  return 0;
}
)OKMS", 0);
}

// A comma expression as an lvalue ([expr.comma] 1: the result is the right operand, an lvalue when it is one):
// tests/test_browser_script.cpp's `const std::string t = (f(), g(), lines.back().text);` was "not an address: a binary
// operator", and at /O2 `(f(), x) = 7` put x's known constant in its place.
static void r44_comma_lvalue(Tally& tally) {
    std::printf("r44_comma_lvalue\n");
    okayms_test::run_both(kRunEh, tally, "comma_lvalue", R"OKMS(
#include <string>
#include <vector>
struct L { std::string text; };
static int calls = 0;
static void f() { ++calls; }
int entry(void) {
  std::vector<L> lines{{"a"}, {"bb"}};
  const std::string t = (f(), f(), lines.back().text);
  CK(1, t == "bb" && calls == 2);
  int x = 1;
  (f(), x) = 7;
  CK(2, x == 7 && calls == 3);
  (f(), x) += 2;
  CK(3, x == 9 && calls == 4);
  return 0;
}
)OKMS", 0);
}

// Hexadecimal floating literals ([lex.fcon] 1, C++17; tests/test_decimal_to_double.cpp's -0x1.fffffffffffffp-763) and
// the L suffix of a long double literal (0.5L; long double is double on Microsoft's x64). Before this round both stopped
// the lexer ("expected ';'"). Each value is checked bit for bit.
static void r44_hex_floats(Tally& tally) {
    std::printf("r44_hex_floats\n");
    okayms_test::run_both(kRunEh, tally, "hex_floats", R"OKMS(
#include <cstring>
static unsigned long long bits(double d) { unsigned long long b; std::memcpy(&b, &d, 8); return b; }
static unsigned bitsf(float f) { unsigned b; std::memcpy(&b, &f, 4); return b; }
int entry(void) {
  CK(1, bits(-0x1.fffffffffffffp-763) == 0x904fffffffffffffull);
  CK(2, bits(-0x1p-762) == 0x9050000000000000ull);
  CK(3, bits(0x1.fffffffffffffp-696) == 0x147fffffffffffffull && bits(0x1p-695) == 0x1480000000000000ull);
  CK(4, bits(0x1.8p3) == 0x4028000000000000ull && bits(0xA.Bp-2) == 0x4005600000000000ull);
  CK(5, bits(0x.8p1) == 0x3ff0000000000000ull && bits(0x0.0001p16) == 0x3ff0000000000000ull);
  CK(6, bits(0x1.123456789abcdef01p0) == 0x3ff123456789abceull);
  CK(7, bitsf(0x1.4p2f) == 0x40a00000u);
  long double ld = 0.5L;
  CK(8, (int)(ld * 4) == 2);
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r44_function_pointer_overloads(tally);
    r44_invocable_lambdas(tally);
    r44_recursive_lambda_call(tally);
    r44_using_directive_qualified(tally);
    r44_value_init_new(tally);
    r44_try_records(tally);
    r44_cpuid(tally);
    r44_array_new(tally);
    r44_multiset(tally);
    r44_template_vs_plain(tally);
    r44_condition_and_date(tally);
    r44_comma_lvalue(tally);
    r44_hex_floats(tally);
    return tally.finish(13);
}
