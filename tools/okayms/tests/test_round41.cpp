// Round 41: Microsoft's x64 rule for a class returned by a member function, and the silent wrong-code bugs found while
// linking the next engine slice. Each program returns 0 when all of its checks hold, or the number of the first check
// that failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine (program_check.hpp). No code from other
// compilers or libraries.

#include "program_check.hpp"

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using okayms_test::Tally;
// Only okay-ms builds the member-return program: it calls code of the Microsoft shape written by hand (a C function
// that takes `this`, then the place for the result), which MinGW g++ does not follow for member functions.
const okayms_test::ProgramRun kRunOkay{"r41", {}, false, false, true};
const okayms_test::ProgramRun kRunEh{"r41", {}, false, true};  // own heap and exception runtime, compared with g++
const okayms_test::ProgramRun kRunThreads{
    "r41",
    {"AcquireSRWLockExclusive", "ReleaseSRWLockExclusive", "TryAcquireSRWLockExclusive", "SleepConditionVariableSRW",
     "WakeConditionVariable", "WakeAllConditionVariable", "CreateThread", "WaitForSingleObject", "CloseHandle",
     "GetCurrentThreadId", "Sleep", "SwitchToThread", "GetSystemInfo", "QueryPerformanceCounter",
     "QueryPerformanceFrequency", "GetSystemTimeAsFileTime"},
    false,
    true};
}  // namespace

// Microsoft's "x64 calling convention" page (return values): a non-static member function returns every class through
// a hidden pointer that the caller passes after `this`, whatever the class's size, and gives that pointer back in RAX;
// only a function that is not a member (or a static member) returns a class of 1, 2, 4 or 8 bytes in RAX. Before this
// round okay-ms returned an 8-byte class from a member function in RAX, and put the hidden pointer of a bigger one
// before `this`: a call into a COM object (ID3D12DescriptorHeap::GetCPUDescriptorHandleForHeapStart) or from one read
// the wrong registers.
static void r41_member_return(Tally& tally) {
    std::printf("r41_member_return\n");
    okayms_test::run_both(kRunOkay, tally, "member_return", R"OKMS(
struct H { unsigned long long p; };
struct S4 { int a; };
struct S2 { short a; };
struct Big { int a, b, c, d, e; };
struct I {
  virtual H get(int k) = 0;
  virtual Big big(int k) = 0;
  virtual S4 small(char c) = 0;
};
/* An object built by hand in the Microsoft shape: this, the place for the result, the arguments; the place returned. */
struct CObj { void** vt; int base; };
static H* c_get(CObj* self, H* out, int k) { out->p = (unsigned long long)(self->base * 100 + k); return out; }
static Big* c_big(CObj* self, Big* out, int k) { out->a = k; out->b = self->base; out->c = 3; out->d = 4; out->e = 5; return out; }
static S4* c_small(CObj* self, S4* out, char c) { out->a = self->base + c; return out; }
static void* g_vt[3] = {(void*)c_get, (void*)c_big, (void*)c_small};
struct Impl : I {
  int base;
  H get(int k) { H h; h.p = (unsigned long long)(base * 1000 + k); return h; }
  Big big(int k) { Big b = {k, base, 30, 40, 50}; return b; }
  S4 small(char c) { S4 s; s.a = base - c; return s; }
  S2 two(int x) const { S2 s; s.a = (short)(x + base); return s; }
  static H make(int v) { H h; h.p = (unsigned long long)v * 3; return h; }
};
struct X { int x; virtual int xv() { return x; } };
struct J { virtual H j(int k) = 0; };
struct Two : X, J { int t; H j(int k) { H h; h.p = (unsigned long long)(t + k); return h; } };
static H plain(int v) { H h; h.p = (unsigned long long)v + 1; return h; }
typedef H* (*GetFn)(void*, H*, int);
typedef Big* (*BigFn)(void*, Big*, int);
typedef S4* (*SmallFn)(void*, S4*, char);
typedef S2* (*TwoFn)(const void*, S2*, int);
typedef unsigned long long (*RaxFn)(int);
int entry(void) {
  CObj o; o.vt = g_vt; o.base = 7;
  I* i = (I*)&o;
  H h = i->get(5); CK(1, h.p == 705);
  Big b = i->big(9); CK(2, b.a == 9 && b.b == 7 && b.c == 3 && b.e == 5);
  S4 s = i->small(2); CK(3, s.a == 9);
  CK(4, i->get(1).p == 701 && i->small(3).a == 10);
  Impl m; m.base = 3;
  void** vt = *(void***)&m;
  H h2; h2.p = 0; H* r = ((GetFn)vt[0])(&m, &h2, 4); CK(5, r == &h2 && h2.p == 3004);
  Big b2; Big* rb = ((BigFn)vt[1])(&m, &b2, 6); CK(6, rb == &b2 && b2.a == 6 && b2.b == 3 && b2.e == 50);
  S4 s2; s2.a = 0; S4* rs = ((SmallFn)vt[2])(&m, &s2, 1); CK(7, rs == &s2 && s2.a == 2);
  auto pm = &Impl::two;
  CK(8, m.two(4).a == 7 && (m.*pm)(5).a == 8);
  S2 s3; s3.a = 0; S2* r3 = ((TwoFn)(*(void**)&pm))(&m, &s3, 6); CK(9, r3 == &s3 && s3.a == 9);
  I* ii = &m; CK(10, ii->get(2).p == 3002 && ii->big(1).c == 30 && ii->small(1).a == 2);
  /* A static member and a plain function still return an 8-byte class in RAX. */
  RaxFn rf = (RaxFn)&Impl::make; CK(11, rf(5) == 15 && Impl::make(2).p == 6);
  RaxFn pf = (RaxFn)&plain; CK(12, pf(5) == 6);
  /* Through the second base: the adjustor thunk moves `this` (RCX), the place stays in RDX. */
  Two two; two.x = 1; two.t = 40;
  J* pj = &two; void** jt = *(void***)pj;
  H h4; h4.p = 0; H* r4 = ((GetFn)jt[0])(pj, &h4, 2); CK(13, r4 == &h4 && h4.p == 42);
  CK(14, pj->j(5).p == 45);
  return 0;
}
)OKMS", 0);
}

// Import libraries for the DLLs the COM headers name (Round 41): okay-lib makes ole32.lib, d3d11.lib, d3d12.lib and
// d3dcompiler_47.lib from the .def files in tools/okayms/implib, and a program that includes the COM headers is linked
// with only those libraries (no import list given to the linker) and run under Wine: real calls into Wine's ole32,
// mmdevapi (through CoCreateInstance), d3dcompiler_47 and d3d12 (D3D12SerializeRootSignature needs no GPU), and
// D3D11CreateDevice, D3D12CreateDevice and D3D12GetDebugInterface resolved through their import slots (not called:
// Wine without a display or GPU).
static void r41_com_import_libraries(Tally& tally) {
    std::printf("r41_com_import_libraries\n");
    const std::string dir = "/tmp/okayms-r41";
    okayms_test::run_shell("mkdir -p " + dir);
    std::vector<okayms::Archive> libs;
    for (const char* dll : {"ole32", "d3d11", "d3d12", "d3dcompiler_47"}) {
        const std::string lib = dir + "/" + dll + ".lib";
        CHECK(tally, okayms_test::run_shell(std::string("build/okay-lib /DEF:implib/") + dll + ".def /OUT:" + lib) == 0);
        okayms::Archive archive;
        CHECK(tally, okayms_test::load_archive(lib, &archive));
        libs.push_back(archive);
    }
    CHECK(tally, libs.size() == 4 && libs[0].members.size() == 7 && libs[2].members.size() == 3);
    const std::string program = std::string(okayms_test::check_macro()) + R"OKMS(
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11.h>
#include <d3d12.h>
#include <mmdeviceapi.h>
#include <propidl.h>
static const char kShader[] = "float4 main(float3 p : POSITION) : SV_POSITION { return float4(p, 1.0); }";
int entry(void) {
  CK(1, SUCCEEDED(CoInitializeEx(0, COINIT_MULTITHREADED)));
  void* block = CoTaskMemAlloc(64);
  CK(2, block != 0);
  CoTaskMemFree(block);
  PROPVARIANT pv;
  PropVariantInit(&pv);
  CK(3, PropVariantClear(&pv) == S_OK);
  IMMDeviceEnumerator* en = 0;
  CK(4, SUCCEEDED(CoCreateInstance(CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL, IID_IMMDeviceEnumerator, (void**)&en)) && en != 0);
  en->Release();
  ID3DBlob* code = 0;
  ID3DBlob* err = 0;
  CK(5, SUCCEEDED(D3DCompile(kShader, sizeof(kShader) - 1, "t", 0, 0, "main", "vs_4_0", 0, 0, &code, &err)) && code != 0);
  code->Release();
  D3D12_ROOT_SIGNATURE_DESC rs = {0, 0, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
  ID3DBlob* sig = 0;
  err = 0;
  CK(6, SUCCEEDED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) && sig != 0 && sig->GetBufferSize() > 0);
  sig->Release();
  CK(7, &D3D11CreateDevice != 0 && &D3D12CreateDevice != 0 && &D3D12GetDebugInterface != 0);
  CoUninitialize();
  return 0;
}
)OKMS";
    okayms_test::run_with_libraries(tally, program, libs, dir + "/comlibs");
}

// A scalar from braces ([dcl.init.list] 3.10 and 3.11, [dcl.init] 8): `T v{};` is zero, `T v{x};` is x. Round 40:
// "initializer does not match the type" for `int v{};` (RandomExtras.hpp's ShuffleBag::Draw, `T v{};` with T int).
static void r41_scalar_braces(Tally& tally) {
    std::printf("r41_scalar_braces\n");
    okayms_test::run_both(kRunEh, tally, "scalar_braces", R"OKMS(
template <class T> T made() { T v{}; return v; }
static int dirty() { volatile int junk[32]; for (int i = 0; i < 32; ++i) junk[i] = 0x5A5A5A5A; return junk[3]; }
static int use() {
  int a{}; long long b{}; double d{}; char c{}; int* p{}; int k{7}; unsigned char u{200};
  return (a == 0) + (b == 0) * 2 + (d == 0.0) * 4 + (c == 0) * 8 + (p == 0) * 16 + (k == 7) * 32 + (u == 200) * 64;
}
int entry(void) {
  dirty();
  CK(1, use() == 127);
  dirty();
  CK(2, made<int>() == 0 && made<unsigned char>() == 0 && made<float>() == 0.0f && made<long long>() == 0);
  return 0;
}
)OKMS", 0);
}

// A const (or rvalue) reference of an arithmetic type bound to an lvalue of another arithmetic type, or to a
// bit-field, refers to a temporary of its own type made from the value ([dcl.init.ref] 5.4.2), for a parameter and
// for a local reference. Round 40 bound it to the object itself: `std::vector<int>::push_back(b)` with a uint8_t b
// stored b and three bytes after it (tests/test_brotli.cpp's writer, found while linking it); `const int& r = b;`
// read four bytes of b.
static void r41_ref_conversion(Tally& tally) {
    std::printf("r41_ref_conversion\n");
    okayms_test::run_both(kRunEh, tally, "ref_conversion", R"OKMS(
#include <vector>
struct BF { unsigned a : 3; unsigned b : 5; };
static int take(const int& x) { return x; }
static double half(const double& d) { return d / 2; }
static long long wide(const long long& x) { return x; }
static int bits(const unsigned& x) { return (int)x; }
static void fill() { volatile unsigned char junk[64]; for (int i = 0; i < 64; ++i) junk[i] = 0xA5; }
int entry(void) {
  fill();
  unsigned char b = 200; short s = -3; int i = 7; BF f; f.a = 5; f.b = 17;
  CK(1, take(b) == 200 && take(s) == -3);
  CK(2, half(i) == 3.5);
  CK(3, wide(s) == -3 && wide(b) == 200);
  CK(4, bits(f.b) == 17 && bits(f.a) == 5);
  const int& r = b;
  const double& d = i;
  const long long& w = s;
  b = 1;
  CK(5, r == 200 && d == 7.0 && w == -3);
  std::vector<int> v;
  std::vector<unsigned char> lit;
  lit.push_back(97); lit.push_back(98); lit.push_back(99);
  for (unsigned char c : lit) v.push_back(c);
  CK(6, v.size() == 3 && v[0] == 97 && v[1] == 98 && v[2] == 99);
  int&& rr = s;
  CK(7, rr == -3);
  return 0;
}
)OKMS", 0);
}

// E1 = E2 and E1 op= E2: the right operand is sequenced before the left one ([expr.ass] 1, C++17). Round 40 evaluated
// the left operand's address first: `m[next() % n] ^= (unsigned char)(1u << (next() % 8))` (tests/test_brotli.cpp's
// mutated streams) drew the index and the bit in the other order than g++, a different stream.
static void r41_assign_order(Tally& tally) {
    std::printf("r41_assign_order\n");
    okayms_test::run_both(kRunEh, tally, "assign_order", R"OKMS(
static unsigned g = 1;
static unsigned next() { g = (g ^ (g << 7)) + 977u; return g >> 3; }
int entry(void) {
  unsigned char m[16] = {0};
  unsigned char want[16] = {0};
  for (int i = 0; i < 40; ++i) m[next() % 16] ^= (unsigned char)(1u << (next() % 8));
  g = 1;
  for (int i = 0; i < 40; ++i) { const unsigned bit = next(); const unsigned at = next(); want[at % 16] ^= (unsigned char)(1u << (bit % 8)); }
  for (int i = 0; i < 16; ++i) CK(1, m[i] == want[i]);
  int a[4] = {9, 9, 9, 9};
  int k = 0;
  a[k++] = k;
  CK(2, a[0] == 0 && k == 1);
  int* p = a;
  *p++ += next() % 2 + 1;
  CK(3, p == a + 1 && a[0] >= 1 && a[0] <= 2);
  return 0;
}
)OKMS", 0);
}

// A conditional lvalue assigned or incremented ([expr.cond] 4): `(two ? found2 : found3) += 1` (tests/test_brotli.cpp).
// Round 40 at /O2 put the known value of the locals in place of the names: "not an address: a constant".
static void r41_ternary_target(Tally& tally) {
    std::printf("r41_ternary_target\n");
    okayms_test::run_both(kRunEh, tally, "ternary_target", R"OKMS(
static int count(const char* s) {
  int two = 0, other = 0;
  for (; *s; ++s) (*s == 'b' ? two : other) += 1;
  return two * 100 + other;
}
int entry(void) {
  int x = 5, y = 9;
  int c = 1;
  (c ? x : y) += 3;
  (c ? x : y)++;
  --(c ? y : x);
  (c ? y : x) = (c ? y : x) * 2;
  CK(1, x == 9 && y == 16);
  CK(2, count("abba") == 202);
  return 0;
}
)OKMS", 0);
}

// Two threads that make by-value arguments of a class with a destructor at the same time: each thread has its own list
// of exception records (runtime/eh.c, thread_local). Round 40 kept one list for the process, and one thread unlinked
// or walked records on the other's stack (tests/test_random_extras.cpp crashed in a std::thread).
static void r41_eh_threads(Tally& tally) {
    std::printf("r41_eh_threads\n");
    okayms_test::run_both(kRunThreads, tally, "eh_threads", R"OKMS(
#include <string>
#include <thread>
static int g_bad[2];
static int len_of(std::string s) { return (int)s.size(); }
static void work(int id) {
  int bad = 0;
  for (int i = 0; i < 20000; ++i) {
    std::string t(1 + (i % 7), 'x');
    if (len_of(t) != 1 + (i % 7)) ++bad;
    if (i % 1000 == 0) { try { throw i; } catch (int v) { if (v != i) ++bad; } }
  }
  g_bad[id] = bad;
}
int entry(void) {
  g_bad[0] = g_bad[1] = -1;
  std::thread a([] { work(0); });
  std::thread b([] { work(1); });
  a.join();
  b.join();
  CK(1, g_bad[0] == 0 && g_bad[1] == 0);
  return 0;
}
)OKMS", 0);
}

// __FILE__ ([cpp.predefined] 1): the source file's name as a string literal. Round 40: "unknown name __FILE__" (the
// engine tests' CHECK macro, tests/test_framework.hpp).
static void r41_file_macro(Tally& tally) {
    std::printf("r41_file_macro\n");
    okayms_test::run_both(kRunEh, tally, "file_macro", R"OKMS(
#define WHERE __FILE__
static int length(const char* s) { int n = 0; while (s[n]) ++n; return n; }
int entry(void) {
  const char* f = __FILE__;
  CK(1, f != 0 && length(f) > 0 && length(WHERE) == length(f));
  CK(2, sizeof(__FILE__) == (unsigned)length(f) + 1);
  const int l1 = __LINE__;
  const int l2 = __LINE__;
  CK(3, l2 == l1 + 1);
  return 0;
}
)OKMS", 0);
}

// ++ and -- on a pointer to an object of 128 bytes or more ([expr.pre.incr] 1, [expr.add] 4: the pointer moves by one
// object). Round 40 encoded the step as a sign-extended imm8 of its low byte: 224 became -32 and 352 became 96 (a
// range-for over std::vector<BodyData> in engine/src/Physics/Core/World.cpp ran past the end of the vector).
static void r41_big_step(Tally& tally) {
    std::printf("r41_big_step\n");
    okayms_test::run_both(kRunEh, tally, "big_step", R"OKMS(
struct Big { int a[56]; };
struct Huge { char c[352]; };
struct Vast { double d[2000]; };
static Vast g_vast[3];
int entry(void) {
  Big arr[4];
  Huge h[3];
  Big* p = arr;
  ++p;
  CK(1, p == arr + 1);
  p++;
  CK(2, p == &arr[2]);
  --p;
  CK(3, p == &arr[1]);
  Huge* q = &h[2];
  q--;
  CK(4, q == &h[1]);
  int n = 0;
  for (Big* it = arr; it != arr + 4; ++it) ++n;
  CK(5, n == 4);
  Big* pp[1] = {arr};
  ++pp[0];
  CK(6, pp[0] == arr + 1);
  Vast* v = g_vast;
  v++;
  CK(7, v == &g_vast[1]);
  return 0;
}
)OKMS", 0);
}

// A std::chrono::duration made from a duration of another unit or count type ([time.duration.cons] 3). Round 40's
// <chrono> had no such constructor and okay-ms copied the other object's bytes: `duration<double, milli>(ns)` read the
// integer count's bits as a double (tests/test_physcore_world.cpp printed 6.2e-320 ms per step).
static void r41_chrono_convert(Tally& tally) {
    std::printf("r41_chrono_convert\n");
    okayms_test::run_both(kRunEh, tally, "chrono_convert", R"OKMS(
#include <chrono>
int entry(void) {
  std::chrono::nanoseconds ns(2500000);
  std::chrono::duration<double, std::milli> ms(ns);
  CK(1, ms.count() == 2.5);
  std::chrono::duration<double> s = std::chrono::milliseconds(7);
  CK(2, s.count() > 0.00699 && s.count() < 0.00701);
  std::chrono::microseconds us = std::chrono::milliseconds(3);
  CK(3, us.count() == 3000);
  std::chrono::nanoseconds same(ns);
  CK(4, same.count() == 2500000);
  return 0;
}
)OKMS", 0);
}

// new (p) T() and new T() for a number or pointer T value-initialize: zero ([expr.new] 18.2, [dcl.init] 8). Round 40
// stored nothing, so `std::variant<float, int> a;` (its default constructor is `new (store) T()`) held whatever was on
// the stack; Windows and Wine start with a zeroed stack, which hid it. Reported by the coordinator's own runner, which
// fills the stack with a pattern first (tests/test_round25.cpp "variant", check 1). This program dirties the stack.
static void r41_value_init_new(Tally& tally) {
    std::printf("r41_value_init_new\n");
    okayms_test::run_both(kRunEh, tally, "value_init_new", R"OKMS(
#include <new>
#include <variant>
template <class T> void place(void* p) { new (p) T(); }
static void dirty() { volatile unsigned char junk[1024]; for (int i = 0; i < 1024; ++i) junk[i] = 0xA5; }
static int variant_zero() {
  std::variant<float, int> a;
  return a.index() == 0 && std::holds_alternative<float>(a) && *std::get_if<float>(&a) == 0.0f;
}
int entry(void) {
  double store[1];
  unsigned char* buf = (unsigned char*)store;
  for (int i = 0; i < 8; ++i) buf[i] = 0xA5;
  new (buf) float();
  CK(1, *(float*)buf == 0.0f);
  for (int i = 0; i < 8; ++i) buf[i] = 0xA5;
  place<int>(buf);
  CK(2, *(int*)buf == 0);
  for (int i = 0; i < 8; ++i) buf[i] = 0xA5;
  place<void*>(buf);
  CK(3, *(void**)buf == 0);
  long long* q = new long long();
  CK(4, *q == 0);
  delete q;
  dirty();
  CK(5, variant_zero());
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r41_member_return(tally);
    r41_com_import_libraries(tally);
    r41_scalar_braces(tally);
    r41_ref_conversion(tally);
    r41_assign_order(tally);
    r41_ternary_target(tally);
    r41_eh_threads(tally);
    r41_file_macro(tally);
    r41_big_step(tally);
    r41_chrono_convert(tally);
    r41_value_init_new(tally);
    return tally.finish(11);
}
