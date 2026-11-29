// Round 42: the silent wrong-code bugs and the gaps found while linking and running more of the engine's own unit tests
// (tests/test_backup.cpp, tests/test_frame_pacing.cpp, tests/test_edit_transform.cpp, ...). Each program returns 0 when
// all of its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0, /O1 and /O2 and
// run under Wine, and MinGW g++ builds and runs the same text (program_check.hpp). Written from ISO/IEC 14882 (the
// sections named at each test). No code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r42", {}, false, true};  // own heap and exception runtime, compared with g++
}  // namespace

// [string.compare] 1 and [string.find] 1: a string is compared and searched by its size, not up to a zero byte. Before
// this round `a.compare(b)` (and so ==, <, ...) read b only up to its first zero byte, so "a\0b" == "a\0c" was true and a
// string with a zero byte in it never equalled the same bytes read back from a file (tests/test_backup.cpp's binary
// backup check failed), and `find(string)` looked for b only up to its zero byte.
static void r42_string_nul(Tally& tally) {
    std::printf("r42_string_nul\n");
    okayms_test::run_both(kRunEh, tally, "string_nul", R"OKMS(
#include <string>
int entry(void) {
  const std::string a("a\0b\r\n\xff", 6);
  std::string b("a\0b\r\n\xff", 6);
  const std::string c("a\0c", 3);
  const std::string d("a\0b", 3);
  CK(1, a == b);
  CK(2, !(c == d) && c != d);
  CK(3, d < c && c > d && d.compare(c) < 0);
  CK(4, a.compare(d) > 0 && d.compare(a) < 0);
  b[5] = 'x';
  CK(5, a != b);
  const std::string hay("xx\0yy\0zz", 8);
  const std::string zz("\0zz", 3);
  CK(6, hay.find(zz) == 5);
  CK(7, hay.rfind(std::string("\0", 1)) == 5 && hay.find(std::string("\0y", 2)) == 2);
  CK(8, hay.find(std::string("\0q", 2)) == std::string::npos);
  return 0;
}
)OKMS", 0);
}

// [time.duration.cons] 3: a duration is made from a duration of another count type or unit by converting the count.
// <chrono> had no such constructor and okay-ms copied the other duration's bytes, so `duration<double>(now - t0)` read an
// integer count of nanoseconds as a double (tests/test_frame_pacing.cpp's FrameLimiter then waited for ever). With the
// constructor, [over.ics.user] / [temp.deduct.call] 4: a constructor template whose parameter is a class template
// instance does not convert a number, so `d / 5` still takes the `operator/(duration, count)` template (Round 41 tried
// the constructor and `d / 5` became `d / duration(5)`). duration_cast of an integer count is exact (it went through
// double: a nanosecond count above 2^53 lost its last digits).
static void r42_duration_convert(Tally& tally) {
    std::printf("r42_duration_convert\n");
    okayms_test::run_both(kRunEh, tally, "duration_convert", R"OKMS(
#include <chrono>
static double seconds_of(std::chrono::duration<double> d) { return d.count(); }
int entry(void) {
  std::chrono::milliseconds ms(2500);
  std::chrono::duration<double> sec = ms;
  CK(1, sec.count() == 2.5);
  std::chrono::microseconds us = ms;
  CK(2, us.count() == 2500000);
  CK(3, seconds_of(std::chrono::milliseconds(750)) == 0.75);
  const double mid = std::chrono::duration<double, std::milli>(std::chrono::nanoseconds(1500000)).count();
  CK(4, mid == 1.5);
  const auto period = std::chrono::nanoseconds(250);
  CK(5, (period / 5).count() == 50 && (2 * period).count() == 500);
  CK(6, std::chrono::nanoseconds(1000) / period == 4);
  CK(7, std::chrono::duration_cast<std::chrono::seconds>(ms).count() == 2);
  const std::chrono::nanoseconds big(1234567890123456789LL);
  CK(8, std::chrono::duration_cast<std::chrono::microseconds>(big).count() == 1234567890123456LL);
  CK(9, std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::seconds(9000000000LL)).count() ==
            9000000000000000000LL);
  std::chrono::steady_clock::time_point t0{};
  const auto t1 = t0 + std::chrono::nanoseconds(3000000);
  const double gap = std::chrono::duration<double>(t1 - t0).count();
  CK(10, gap > 0.0029999 && gap < 0.0030001);
  CK(11, std::chrono::steady_clock::time_point::min() < t0 && t0 < std::chrono::steady_clock::time_point::max());
  return 0;
}
)OKMS", 0);
}

// Braced lists inside a braced list given to a constructor ([dcl.init.list] 3.7, [over.ics.list]) and as a member of an
// aggregate returned with `return {...}` ([stmt.return] 2, [dcl.init.aggr] 4.2). Before this round both stopped with
// "expected an expression": `Ray r{{0, 0, 10}, {0, 0, -1}};` for Ray(const Vec3&, const Vec3&)
// (tests/test_edit_transform.cpp) and `return {true, {}};` for a struct with a std::string member (AppRestart.hpp).
static void r42_brace_items(Tally& tally) {
    std::printf("r42_brace_items\n");
    okayms_test::run_both(kRunEh, tally, "brace_items", R"OKMS(
#include <string>
struct V { float x, y, z; V() : x(0), y(0), z(0) {} V(float a, float b, float c) : x(a), y(b), z(c) {} };
struct Ray { V o; V d{0, 0, 1}; Ray() = default; Ray(const V& a, const V& b) : o(a), d(b) {} };
struct Result { bool ok; std::string why; };
static Result check(int k) {
  if (k > 2) return {false, "too big"};
  if (k < 0) return {false, {}};
  return {true, {}};
}
int entry(void) {
  Ray r0{{0, 0, 10}, {0, 0, -1}}, r1{{2, 1, 10}, {0, 0, -1}};
  CK(1, r0.o.z == 10 && r0.d.z == -1 && r1.o.x == 2 && r1.o.y == 1 && r1.d.z == -1);
  Ray r2{V(1, 2, 3), {4, 5, 6}};
  CK(2, r2.o.y == 2 && r2.d.x == 4 && r2.d.z == 6);
  const Result a = check(1);
  const Result b = check(5);
  const Result c = check(-1);
  CK(3, a.ok && a.why.empty());
  CK(4, !b.ok && b.why == "too big");
  CK(5, !c.ok && c.why.empty());
  return 0;
}
)OKMS", 0);
}

// A member type of a class used as a functional cast ([class.qual] 2, [expr.type.conv] 1): `C::type(x)`. Before this
// round "no member function duration" for `file_time_type::duration(t)` (okay-ms's own runtime/fs.cpp), and a plain
// struct that only declares member types was not a scope at all ("unknown function Plain::num").
static void r42_member_type_cast(Tally& tally) {
    std::printf("r42_member_type_cast\n");
    okayms_test::run_both(kRunEh, tally, "member_type_cast", R"OKMS(
template <class D> struct TP { typedef D duration; D d; TP(D x) : d(x) {} };
struct Dur { long long c; explicit Dur(long long v) : c(v) {} };
typedef TP<Dur> T;
struct Plain { typedef Dur dd; typedef int num; typedef unsigned char byte; };
int entry(void) {
  T a = T(T::duration(40));
  CK(1, a.d.c == 40);
  Plain::dd q(3);
  Plain::dd r = Plain::dd(4);
  CK(2, q.c == 3 && r.c == 4);
  CK(3, Plain::num(2.75) == 2);
  CK(4, Plain::byte(300) == 44);
  return 0;
}
)OKMS", 0);
}

// A functional cast through a type name of an integer type with a floating literal ([expr.type.conv] 2, [conv.fpint] 1):
// `myint(2.75)` with `typedef int myint;` is 2. Before this round the literal's bits were folded as an integer: 0 for
// 2.75, -1058013184 for -7.5f (found with `Plain::num(2.75)` above). `int(2.75)`, a variable, and a cast to a narrower
// type were right.
static void r42_typedef_cast_float(Tally& tally) {
    std::printf("r42_typedef_cast_float\n");
    okayms_test::run_both(kRunEh, tally, "typedef_cast_float", R"OKMS(
typedef int myint;
typedef long long wide_t;
typedef unsigned int uint_t;
int entry(void) {
  CK(1, myint(2.75) == 2);
  CK(2, myint(-7.5f) == -7);
  CK(3, wide_t(1e9) == 1000000000LL && wide_t(-3.99) == -3);
  CK(4, uint_t(4000000000.0) == 4000000000u);
  CK(5, static_cast<myint>(9.5) == 9 && (myint)8.25 == 8);
  return 0;
}
)OKMS", 0);
}

// Library pieces the engine tests needed ([c.math] nan, [new.handler], [unord.map.cnstr] 3, [time.point.special]).
static void r42_library(Tally& tally) {
    std::printf("r42_library\n");
    okayms_test::run_both(kRunEh, tally, "library", R"OKMS(
#include <cmath>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
static int called = 0;
static void handler() { ++called; }
int entry(void) {
  const double n = std::nan("");
  CK(1, n != n && std::isnan(n));
  CK(2, std::get_new_handler() == nullptr);
  CK(3, std::set_new_handler(handler) == nullptr && std::get_new_handler() == handler);
  std::get_new_handler()();
  CK(4, called == 1 && std::set_new_handler(nullptr) == handler);
  std::vector<std::pair<std::string, std::string>> files;
  files.push_back(std::make_pair(std::string("a.js"), std::string("1")));
  files.push_back(std::make_pair(std::string("b.js"), std::string("22")));
  files.push_back(std::make_pair(std::string("a.js"), std::string("333")));
  std::unordered_map<std::string, std::string> srcs(files.begin(), files.end());
  CK(5, srcs.size() == 2 && srcs["a.js"] == "1" && srcs["b.js"] == "22");
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r42_string_nul(tally);
    r42_duration_convert(tally);
    r42_brace_items(tally);
    r42_member_type_cast(tally);
    r42_typedef_cast_float(tally);
    r42_library(tally);
    return tally.finish(6);
}
