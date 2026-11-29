// Round 41: Microsoft's x64 rule for a class returned by a member function, and the silent wrong-code bugs found while
// linking the next engine slice. Each program returns 0 when all of its checks hold, or the number of the first check
// that failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine (program_check.hpp). No code from other
// compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
// Only okay-ms builds the member-return program: it calls code of the Microsoft shape written by hand (a C function
// that takes `this`, then the place for the result), which MinGW g++ does not follow for member functions.
const okayms_test::ProgramRun kRunOkay{"r41", {}, false, false, true};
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

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r41_member_return(tally);
    return tally.finish(1);
}
