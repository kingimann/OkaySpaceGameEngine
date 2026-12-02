// Round 46: the four engine tests Round 45 found failing (test_wind_field at /O2, test_lightmap, test_project_list,
// test_user_reports), the two engine files new on main (Input/PadRemap.cpp, Platform/OwnWin32.cpp), implicit
// pointer-to-number conversions refused, and what tests/test_jobs.cpp's out-of-memory sweep found. Each program returns 0
// when all of its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0, /O1 and /O2
// and run under Wine, and MinGW g++ builds and runs the same text (program_check.hpp). The runtime parts (directory
// iterators that close their search, string::insert(p, n, c)) are in linktests/link_round46.cpp, run by
// test_engine_link. Written from ISO/IEC 14882 (the sections named at each test) and Microsoft's documentation of
// XINPUT_CAPABILITIES, XINPUT_BATTERY_INFORMATION and module-definition files. No code from other compilers or libraries.

#include "program_check.hpp"

#include "okayms/implib.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r46", {}, false, true};  // own heap and exception runtime, compared with g++
const okayms_test::ProgramRun kOwnOnly{"r46own", {}, false, true, true};  // okay-ms's own Windows headers: not compared

bool refused(const std::string& text, const std::string& wanted) {
    okayms::CompileInput in;
    in.source = text;
    in.name = "r46.cpp";
    const auto compiled = okayms::compile_c(in);
    const bool ok = !compiled.ok() && compiled.error.find(wanted) != std::string::npos;
    if (!ok) std::fprintf(stderr, "  wanted \"%s\", got: %s\n", wanted.c_str(), compiled.ok() ? "accepted" : compiled.error.c_str());
    return ok;
}
}  // namespace

// E1 op= E2 is E1 = E1 op E2 ([expr.ass] 6). /O2's inliner copied `d += f(x);` as `d = <f's result>` and lost d's old
// value (the engine's tests/test_wind_field.cpp summed std::fabs of noise differences and got the last one only).
static void r46_compound_inline(Tally& tally) {
    std::printf("r46_compound_inline\n");
    okayms_test::run_both(kRunEh, tally, "compound_inline", R"OKMS(
static float g(int i) { return i * 0.5f - 3.0f; }
static float ab(float x) { return x < 0.0f ? -x : (x == 0.0f ? 0.0f : x); }
static int twice(int v) { return v * 2; }
int entry(void) {
  float d = 0;
  for (int i = 0; i < 10; ++i) d += ab(g(i));
  CK(1, d > 13.49f && d < 13.51f);
  int s = 100;
  s -= twice(3);
  s *= twice(2);
  s += twice(s);
  CK(2, s == 94 * 4 * 3);
  int t = 7;
  t = twice(t);
  CK(3, t == 14);
  return 0;
}
)OKMS", 0);
}

// auto at namespace scope takes the initializer's type ([dcl.spec.auto] 4, [dcl.type.auto.deduct] 2.2). It stayed int:
// `auto f = 2.5f;` was 2, and a namespace-scope lambda (tests/test_lightmap.cpp's `const auto kAlways = [](...) {
// return true; };`) was an int that std::function took as its null pointer, so the call through it crashed or was
// skipped.
static void r46_global_auto(Tally& tally) {
    std::printf("r46_global_auto\n");
    okayms_test::run_both(kRunEh, tally, "global_auto", R"OKMS(
#include <functional>
struct V { float x, y; };
auto half = 2.5f;
const auto big = 5000000000LL;
static auto text = "abc";
namespace {
const auto kAlways = [](const V&, float) { return true; };
auto kPlus = [](int a) { return a + 1; };
}
static int call(const std::function<bool(const V&, float)>& f) { V v{1, 2}; return f(v, 1.0f) ? 1 : 0; }
int entry(void) {
  CK(1, half * 2.0f == 5.0f);
  CK(2, big / 1000 == 5000000 && sizeof(big) == 8);
  CK(3, text[2] == 'c');
  CK(4, call(kAlways) == 1);
  CK(5, kPlus(41) == 42);
  return 0;
}
)OKMS", 0);
}

// The range of a range for and its iterators live until the loop ends ([stmt.ranged] 1, [class.temporary] 6.4), and a
// return or break in the body ends them too. A return left a temporary range (and iterator objects with a destructor)
// alive: the engine's directory_iterator loops kept a directory's search open, and test_project_list.cpp could not
// remove the folder afterwards.
static void r46_range_for_exit(Tally& tally) {
    std::printf("r46_range_for_exit\n");
    okayms_test::run_both(kRunEh, tally, "range_for_exit", R"OKMS(
static int live = 0;
struct It { int i; It(int k) : i(k) { ++live; } It(const It& o) : i(o.i) { ++live; } ~It() { --live; }
            bool operator!=(const It& o) const { return i != o.i; } void operator++() { ++i; } int operator*() const { return i; } };
struct R { R() { ++live; } R(const R&) { ++live; } ~R() { --live; } It begin() const { return It(0); } It end() const { return It(5); } };
struct P { int* b; int* e; P() { ++live; } ~P() { --live; } int* begin() const { return b; } int* end() const { return e; } };
static int arr[4] = {1, 2, 3, 4};
static P make() { P p; p.b = arr; p.e = arr + 4; return p; }
static int ret_in_body() { for (int x : R()) { if (x == 2) return x; } return -1; }
static int break_in_body() { int n = 0; for (int x : R()) { if (x == 3) break; ++n; } return n; }
static int throw_in_body() { for (int x : R()) { if (x == 1) throw 7; } return 0; }
static int named_range(const R& r) { for (int x : r) { if (x == 4) return x; } return 0; }
static int call_range() { for (int x : make()) { if (x == 3) return x; } return 0; }
// begin and end found as free functions that take the range by value (as begin(directory_iterator)): the range is an
// lvalue there, so each gets a copy; the temporary is not moved from (its move constructor empties it).
struct Q { int* b; int n; Q(int* p, int k) : b(p), n(k) { ++live; } Q(const Q& o) : b(o.b), n(o.n) { ++live; }
           Q(Q&& o) : b(o.b), n(o.n) { o.b = nullptr; o.n = 0; ++live; } ~Q() { --live; } };
static It begin(Q q) { return It(q.b != nullptr ? 0 : 99); }
static It end(Q q) { return It(q.n); }
static int by_value_range() { int s = 0; for (int x : Q(arr, 4)) { s += x; if (x == 3) return s; } return -1; }
int entry(void) {
  CK(1, ret_in_body() == 2 && live == 0);
  CK(2, break_in_body() == 3 && live == 0);
  int caught = 0;
  try { throw_in_body(); } catch (int e) { caught = e; }
  CK(3, caught == 7 && live == 0);
  { R r; CK(4, named_range(r) == 4 && live == 1); }
  CK(5, call_range() == 3 && live == 0);
  CK(6, by_value_range() == 6 && live == 0);
  return 0;
}
)OKMS", 0);
}

// Only objects whose initialization has completed are destroyed when an exception leaves their block ([except.ctor] 3).
// `H b = f();` was recorded for unwinding before f ran, so a throw from f destroyed b, which was never made (the
// out-of-memory sweep of tests/test_jobs.cpp lost a shared_ptr count that way and its job pool hung).
static void r46_unmade_local(Tally& tally) {
    std::printf("r46_unmade_local\n");
    okayms_test::run_both(kRunEh, tally, "unmade_local", R"OKMS(
#include <initializer_list>
static int live = 0, made = 0, gone = 0;
struct H { int k; H() : k(0) { ++live; ++made; } H(const H& o) : k(o.k) { ++live; ++made; } ~H() { --live; ++gone; } };
static H impl(const H* deps, unsigned n, bool f) { (void)deps; (void)n; if (f) throw 5; return H(); }
static H sub(std::initializer_list<H> deps, bool f) { return impl(deps.begin(), (unsigned)deps.size(), f); }
static H plain(bool f) { if (f) throw 6; return H(); }
int entry(void) {
  { H a; try { H b = sub({a}, true); } catch (int) {} CK(1, live == 1 && made == 2 && gone == 1); }
  live = made = gone = 0;
  { try { H b = plain(true); } catch (int) {} CK(2, live == 0 && made == 0 && gone == 0); }
  { try { H b = plain(false); H c = plain(true); } catch (int) {} CK(3, live == 0 && made == 1 && gone == 1); }
  return 0;
}
)OKMS", 0);
}

// A class nested in a class, named with its class, as the result and the parameter of a namespace-scope function
// ([dcl.ambig.res] 1: what can be a declaration is one). Input/PadRemap.cpp's `Input::StickSettings StickWith(
// Input::StickSettings s, ...)` in an anonymous namespace was read as an object made with arguments ("expected '('")
// once StickSettings had default member initializers. And std::string's default and move constructors do not allocate
// ([basic.string]: both are noexcept): counted with a replaced operator new.
static void r46_nested_result_and_string(Tally& tally) {
    std::printf("r46_nested_result_and_string\n");
    okayms_test::run_both(kRunEh, tally, "nested_result", R"OKMS(
#include <string>
#include <utility>
namespace ok {
class Input {
public:
  struct Stick { float dead = 0.1f; enum class Shape { Radial, Axial }; Shape shape = Shape::Radial; };
};
namespace {
Input::Stick With(Input::Stick s, float d) { s.dead = d; return s; }
Input::Stick& Pick(Input::Stick& s) { return s; }
}
float Use() { Input::Stick a; Input::Stick b = With(a, 0.5f); return Pick(b).dead + a.dead; }
}
int entry(void) {
  const float v = ok::Use();
  CK(1, v > 0.59f && v < 0.61f);
  std::string s;
  CK(2, s.empty() && s.size() == 0 && s.c_str()[0] == 0);
  std::string t = "abc";
  std::string u(std::move(t));
  CK(3, u == "abc" && t.empty() && t.c_str()[0] == 0);
  t = "again";
  t.clear();
  s += "x";
  CK(4, t.empty() && s == "x");
  std::string w;
  w = std::move(u);
  CK(5, w == "abc" && u.empty());
  return 0;
}
)OKMS", 0);
}

// No implicit conversion turns a pointer into a number ([conv.integral], [conv.fpint]; only [conv.bool] to bool): a
// pointer argument for a number parameter, a pointer initializing or assigned to a number, and a pointer returned as one
// are refused. Before, the address was taken as the number (Round 45: `s.erase(s.begin())` took erase(size_t)). A cast
// written out and a conversion to bool stay accepted.
static void r46_pointer_to_number(Tally& tally) {
    std::printf("r46_pointer_to_number\n");
    const char* const kWanted = "a pointer where a number is wanted";
    CHECK(tally, refused("void f(unsigned long long n);\nint g(const char* p) { f(p); return 0; }\n", kWanted));
    CHECK(tally, refused("int h(const char* p) { int x = p; return x; }\n", kWanted));
    CHECK(tally, refused("long long k(int* p) { long long v; v = p; return v; }\n", kWanted));
    CHECK(tally, refused("int m(int* p) { return p; }\n", kWanted));
    CHECK(tally, refused("int a[3];\nint n() { int v = a; return v; }\n", kWanted));
    okayms_test::run_both(kRunEh, tally, "pointer_to_number_ok", R"OKMS(
static int a[3] = {1, 2, 3};
static bool nonnull(int* p) { return p; }
int entry(void) {
  int* p = a;
  bool b = p;
  long long v = (long long)p;
  unsigned long long u = reinterpret_cast<unsigned long long>(p + 1);
  CK(1, b && nonnull(p) && !nonnull(nullptr));
  CK(2, u - (unsigned long long)v == sizeof(int));
  auto f = [](int* q) { return q; };
  CK(3, f(p) == p);
  return 0;
}
)OKMS", 0);
}

// okay-ms's <xinput.h> has XINPUT_CAPABILITIES and XINPUT_BATTERY_INFORMATION with the members, sizes and values
// Microsoft's reference pages give (Platform/OwnWin32.cpp reads a pad's subtype, its wireless flag and its battery).
// okay-ms's own headers only: nothing to compare with another project's.
static void r46_xinput(Tally& tally) {
    std::printf("r46_xinput\n");
    okayms_test::run_both(kOwnOnly, tally, "xinput", R"OKMS(
#include <xinput.h>
#include <cstddef>
int entry(void) {
  CK(1, sizeof(XINPUT_CAPABILITIES) == 20 && offsetof(XINPUT_CAPABILITIES, Flags) == 2 &&
        offsetof(XINPUT_CAPABILITIES, Gamepad) == 4 && offsetof(XINPUT_CAPABILITIES, Vibration) == 16);
  CK(2, sizeof(XINPUT_BATTERY_INFORMATION) == 2);
  XINPUT_CAPABILITIES c = {};
  c.Flags = XINPUT_CAPS_WIRELESS;
  c.SubType = XINPUT_DEVSUBTYPE_ARCADE_STICK;
  CK(3, (c.Flags & 0x0002) != 0 && c.SubType == 3 && XINPUT_DEVTYPE_GAMEPAD == 1 && XINPUT_DEVSUBTYPE_GUITAR_BASS == 0x0B);
  CK(4, BATTERY_DEVTYPE_GAMEPAD == 0 && BATTERY_TYPE_UNKNOWN == 0xFF && BATTERY_LEVEL_FULL == 3 && XINPUT_FLAG_GAMEPAD == 1);
  return 0;
}
)OKMS", 0);
}

// Module-definition statements are case sensitive (Microsoft's "Rules for Module-Definition Statements"): an export
// named HeapSize (kernel32's) is a name, not the HEAPSIZE statement, and the list goes on after it.
static void r46_def_names(Tally& tally) {
    std::printf("r46_def_names\n");
    const auto def = okayms::parse_def("LIBRARY kernel32.dll\nEXPORTS\n    HeapAlloc\n    HeapSize\n    Sections\n    Stub\n"
                                       "    InitializeConditionVariable\nHEAPSIZE 4096\n");
    CHECK(tally, def.ok() && def.value.exports.size() == 5);
    if (!def.ok()) std::fprintf(stderr, "  %s\n", def.error.c_str());
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r46_compound_inline(tally);
    r46_global_auto(tally);
    r46_range_for_exit(tally);
    r46_unmade_local(tally);
    r46_nested_result_and_string(tally);
    r46_pointer_to_number(tally);
    r46_xinput(tally);
    r46_def_names(tally);
    return tally.finish(8);
}
