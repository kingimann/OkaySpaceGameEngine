// Round 45: Round 44's "found, not fixed" list. Each program returns 0 when all of its checks hold, or the number of the
// first check that failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine, and MinGW g++ builds and runs
// the same text (program_check.hpp). The runtime parts (sscanf and printf without std::, atol, weakly_canonical) are in
// linktests/link_round45.cpp, run by test_engine_link. Written from ISO/IEC 14882 (the sections named at each test) and
// ISO/IEC 9899 (atoi). No code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r45", {}, false, true};  // own heap and exception runtime, compared with g++

// The largest `sub rsp, imm32` (48 81 EC) in the object's code: the biggest frame of its functions.
uint32_t biggest_frame(const okayms::ObjectFile& obj) {
    uint32_t best = 0;
    for (const okayms::Section& s : obj.sections) {
        if (s.name.compare(0, 5, ".text") != 0) continue;
        for (size_t i = 0; i + 7 <= s.data.size(); ++i)
            if (s.data[i] == 0x48 && s.data[i + 1] == 0x81 && s.data[i + 2] == 0xEC) {
                const uint32_t v = s.data[i + 3] | (s.data[i + 4] << 8) | (s.data[i + 5] << 16) |
                                   (static_cast<uint32_t>(s.data[i + 6]) << 24);
                if (v > best) best = v;
            }
    }
    return best;
}
}  // namespace

// A reference bound to a local int ([dcl.init.ref] 5.1: r is y itself), also through a comma or a conditional
// ([expr.comma] 1, [expr.cond] 4). Before this round /O2 put y's known constant in the binding ("not an address: a
// constant"), and when y got its value after the binding, /O1 kept y in a register and /O2 kept its old value after
// `r = 9;` (the program returned 5: silent wrong code).
static void r45_reference_binding(Tally& tally) {
    std::printf("r45_reference_binding\n");
    okayms_test::run_both(kRunEh, tally, "reference_binding", R"OKMS(
static int calls = 0;
static int f() { return ++calls; }
static int later() {
  int y;
  int& r = y;
  y = 5;
  r = 9;
  return y;
}
int entry(void) {
  int y = 5;
  int& r = (f(), y);
  r = 7;
  CK(1, y == 7 && calls == 1);
  int z = 3;
  int& s = z;
  s += 4;
  CK(2, z == 7);
  CK(3, later() == 9);
  int a = 1, b = 2;
  int& c = calls > 0 ? a : b;
  c = 11;
  CK(4, a == 11 && b == 2);
  return 0;
}
)OKMS", 0);
}

// A call must name a function declared before it ([basic.lookup.unqual] 1, [expr.call] 1). Before this round a call of
// a function declared further down was accepted with the argument types of the call (C's old implicit declaration),
// and a reference parameter got the object's bytes (the Round 44 FibJobs bug). A dependent call in a template is looked
// up where the template is instantiated ([temp.dep.candidate]), and a member function's body and default arguments see
// the whole class ([class.mem] 7): both stay accepted.
static void r45_undeclared_call(Tally& tally) {
    std::printf("r45_undeclared_call\n");
    for (const char* text : {"int main() { return later(1); }\nint later(int x) { return x - 1; }\n",
                             "void use() { int v = 2; bump(v); }\nvoid bump(int& v) { ++v; }\n"}) {
        okayms::CompileInput in;
        in.source = text;
        const auto compiled = okayms::compile_c(in);
        CHECK(tally, !compiled.ok() && compiled.error.find("not declared") != std::string::npos);
        if (compiled.ok() || compiled.error.find("not declared") == std::string::npos)
            std::fprintf(stderr, "  accepted, or another error: %s\n", compiled.error.c_str());
    }
    okayms_test::run_both(kRunEh, tally, "declared_calls", R"OKMS(
struct S { int v; };
template <class T> int twice(T x) { return helper(x) * 2; }
int helper(S s) { return s.v + 1; }
struct C {
  int a(int x = start()) { return b(x); }
  int b(int x) { return x + 10; }
  static int start() { return 5; }
};
int entry(void) {
  S s{3};
  CK(1, twice(s) == 8);
  C c;
  CK(2, c.a() == 15 && c.a(1) == 11);
  return 0;
}
)OKMS", 0);
}

// Locals and temporaries whose lifetimes do not overlap share frame bytes ([basic.stc.auto] 1, [class.temporary] 4),
// and the exception records of objects whose blocks or statements ended are taken again. Before this round every local,
// temporary and record had its own bytes for the whole function (tests/test_jobs.cpp's jobs waiting inside jobs
// overflowed the 1 MB stack). Each value must survive while it lives; the frame of `blocks` must be far below the sum
// of its locals (8 x 2,000 bytes before, about 2,100 bytes now); an initializer list's elements stay one array even
// when bytes were given back before it (a bug of the first version of this change: the elements were placed apart).
static void r45_shared_slots(Tally& tally) {
    std::printf("r45_shared_slots\n");
    okayms::ObjectFile obj;
    okayms_test::run_both(kRunEh, tally, "shared_slots", R"OKMS(
#include <initializer_list>
static int log_[64];
static int n_ = 0;
struct D {
  int id; char pad[200];
  D(int i) : id(i) { pad[0] = (char)i; pad[199] = (char)(i + 1); }
  D(const D& o) : id(o.id) { pad[0] = o.pad[0]; pad[199] = o.pad[199]; }
  ~D() { if (n_ < 64) log_[n_++] = id; }
  int sum() const { return id + pad[0] + pad[199]; }
};
static int take(D d) { return d.sum(); }
static int sum_list(std::initializer_list<D> l) { int s = 0; for (const D& d : l) s += d.sum(); return s; }
static void boom(int v) { if (v > 0) throw v; }
static int blocks(int k) {
  int t = 0;
  { char a[2000]; a[0] = (char)k; a[1999] = 1; t += a[0] + a[1999]; }
  { char b[2000]; b[0] = 2; b[1999] = (char)k; t += b[0] + b[1999]; }
  { char c[2000]; c[5] = 3; t += c[5]; }
  { char d[2000]; d[7] = 4; t += d[7]; }
  { char e[2000]; e[0] = 5; t += e[0]; }
  { char f[2000]; f[0] = 6; t += f[0]; }
  { char g[2000]; g[0] = 7; t += g[0]; }
  { char h[2000]; h[0] = 8; t += h[0]; }
  return t;
}
int entry(void) {
  CK(1, blocks(9) == 9 + 1 + 2 + 9 + 3 + 4 + 5 + 6 + 7 + 8);
  int s = 0;
  { D a(1); s += take(D(2)); s += a.sum(); }
  { D b(3); s += take(b); s += sum_list({D(4), D(5), D(6)}); }
  CK(2, s == (2 + 2 + 3) + (1 + 1 + 2) + (3 + 3 + 4) + (4 + 4 + 5) + (5 + 5 + 6) + (6 + 6 + 7));
  int caught = 0;
  for (int i = 0; i < 3; ++i) {
    { D x(10 + i); try { D y(20 + i); boom(i); } catch (int e) { caught += e; } }
    { D z(30 + i); s += take(D(40 + i)); }
  }
  CK(3, caught == 3);
  try {
    D outer(50);
    try { D inner(51); boom(1); } catch (int e) { try { D h(52); boom(e + 1); } catch (int f) { caught += f * 10; } }
  } catch (...) { caught = -1; }
  CK(4, caught == 23);
  return 0;
}
)OKMS", 0, &obj);
    const uint32_t frame = biggest_frame(obj);
    CHECK(tally, frame > 0 && frame < 4000);
    if (!(frame > 0 && frame < 4000)) std::fprintf(stderr, "  biggest frame %u bytes, wanted under 4000\n", frame);
}

// <cstdio>, <cstdlib> and <cstring> declare their functions at global scope too ([support.c.headers.other] 1, as
// Microsoft's do), and atoi skips leading white space and takes a + sign (ISO/IEC 9899 7.22.1.2 and 7.22.1.4). Before
// this round an unqualified sscanf, printf, atoi or strlen after those headers was "unknown function", and atoi(" 77")
// was 0. The functions run here are the ones runtime/string.c has (sscanf and printf run in link_round45).
static void r45_global_c_names(Tally& tally) {
    std::printf("r45_global_c_names\n");
    okayms_test::run_both(kRunEh, tally, "global_c_names", R"OKMS(
#include <cstdio>
#include <cstdlib>
#include <cstring>
int entry(void) {
  CK(1, atoi(" 77") == 77 && atoi("+5") == 5 && atoi("\t-12x") == -12 && std::atoi("8") == 8);
  CK(2, strlen("abcd") == 4 && strcmp("a", "b") < 0 && std::strlen("xy") == 2);
  char buf[8];
  memcpy(buf, "hey", 4);
  CK(3, strcmp(buf, "hey") == 0);
  FILE* none = nullptr;
  std::FILE* same = none;
  CK(4, same == nullptr);
  return 0;
}
)OKMS", 0);
}

// Found while linking tests/test_chat_json.cpp and test_public_name.cpp (both fixed, each a silent wrong-code bug before):
// std::string(n, c) with c an int expression or a constant cast to char took the iterator-pair constructor template
// with It = int ([string.cons] 12 with [container.reqmts]: a type that is not an iterator does not take it), so
// `std::string(100, 'a' + i)` read memory at address 100; and a range for over a braced list of objects with a
// destructor ([stmt.ranged] 1) popped an exception record at the end of the loop that was never pushed, taking an
// enclosing object's record off the runtime's list: a later throw did not destroy that object (and in the chat test,
// unwinding through the wrong list hung); and okay-ms's std::string had no erase(iterator) or erase(first, last)
// ([string.erase] 4, 7), so `s.erase(s.begin())` took erase(size_t) with the pointer as the position, erased nothing,
// and Account/AccountDetail.hpp's trimming loop never ended (test_public_name.cpp hung); and sizeof of an array a
// lambda captured by reference was the size of the closure's pointer, 8 ([expr.prim.lambda.capture] 11; shared/
// CrashContext.hpp's `Out o(b, sizeof(b))` cut test_crash_context.cpp's dates to 7 characters).
static void r45_found_while_linking(Tally& tally) {
    std::printf("r45_found_while_linking\n");
    okayms_test::run_both(kRunEh, tally, "found_while_linking", R"OKMS(
#include <string>
static int log_[32];
static int n_ = 0;
struct D { int id; D(int i) : id(i) {} D(const D& o) : id(o.id) {} ~D() { if (n_ < 32) log_[n_++] = id; } };
static void boom(int v) { if (v > 0) throw v; }
static int captured_size() { char b[64]; b[0] = 1; auto f = [&]() { return (int)sizeof(b) + b[0]; }; return f(); }
static int count(int id) { int c = 0; for (int i = 0; i < n_; ++i) c += log_[i] == id; return c; }
int entry(void) {
  int i = 3;
  std::string a(5, 'a' + i);
  std::string b(4, (char)('x'));
  std::string c(3, (char)(65 + 1));
  CK(1, a == "ddddd" && b == "xxxx" && c == "BBB");
  int sum = 0, caught = 0;
  try {
    D outer(1);
    for (const D& d : {D(20), D(30)}) sum += d.id;
    D later(4);
    boom(1);
  } catch (int e) { caught = e; }
  CK(2, caught == 1 && sum == 50);
  CK(3, count(1) == 1 && count(4) == 1);
  for (const std::string& s : {std::string("one"), std::string("two")}) sum += (int)s.size();
  CK(4, sum == 56);
  std::string e = "  ab";
  for (int k = 0; k < 5 && !e.empty() && e.front() == ' '; ++k) e.erase(e.begin());
  std::string f = "abcdef";
  f.erase(0);
  std::string g = "abcdef";
  g.erase(g.begin() + 1, g.end() - 1);
  CK(5, e == "ab" && f.empty() && g == "af");
  CK(6, captured_size() == 65);
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r45_reference_binding(tally);
    r45_undeclared_call(tally);
    r45_shared_slots(tally);
    r45_global_c_names(tally);
    r45_found_while_linking(tally);
    return tally.finish(5);
}
