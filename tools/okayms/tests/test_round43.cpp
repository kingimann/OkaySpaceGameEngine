// Round 43: overload resolution and implicit conversions of class types ([over.match], [over.best.ics], [dcl.init]
// 17.6, [class.conv]), and the library gaps Round 42 left (map and set iterators, new (std::nothrow), a class's own
// operator new and delete, value-initialized new C()). Each program returns 0 when all of its checks hold, or the number
// of the first check that failed; it is built by okay-cl at /O0, /O1 and /O2 and run under Wine, and MinGW g++ builds and
// runs the same text (program_check.hpp). The ill-formed programs must be refused (g++ refuses each of them too). The
// runtime parts (operator new throwing std::bad_alloc, exception_ptr lifetime, buffered files, strftime, atexit) are in
// linktests/link_round43.cpp, run by test_engine_link. Written from ISO/IEC 14882 (the sections named at each test). No
// code from other compilers or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r43", {}, false, true};  // own heap and exception runtime, compared with g++
}  // namespace

// One user-defined conversion to a class parameter, a variable, a returned object or an assignment ([over.best.ics] 4,
// [over.match.copy], [class.conv.ctor], [class.conv.fct]): a converting constructor, a conversion function of the
// argument's class (also when the parameter is taken by value), a base class, and overload choice between a class
// parameter and a number parameter. Before this round `f(e)` with E's `operator B()` and a by-value B parameter read E's
// bytes as a B ("unknown field y" at /O2, a wrong value at /O0 and /O1), and a constructor that could not take the
// argument was called with it anyway.

static void r43_class_conversions(Tally& tally) {
    std::printf("r43_class_conversions\n");
    okayms_test::run_both(kRunEh, tally, "class_conversions", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} B(const A& a) : y(a.x * 10) {} };
struct E { int q; operator B() const { return B(q + 100); } };
struct Base { int b; };
struct Der : Base { int d; };
struct C { int z; explicit C(const A& a) : z(a.x + 1) {} };
struct G { int n; operator int() const { return n * 2; } };
static int f(B b) { return b.y; }
static int fr(const B& b) { return b.y; }
static int base_of(const Base& b) { return b.b; }
static int base_val(Base b) { return b.b; }
static int pick(B b) { return b.y; }
static int pick(int i) { return -i; }
static int cval(C c) { return c.z; }
struct S { int m(B b) { return b.y + 1; } int mr(const B& b) const { return b.y + 2; } };
static B ret_conv(A a) { return a; }
static B ret_conv2(E e) { return e; }
int entry(void) {
  A a; a.x = 3;
  E e; e.q = 4;
  Der d; d.b = 7; d.d = 8;
  G g; g.n = 21;
  CK(1, f(a) == 30);
  CK(2, fr(a) == 30);
  CK(3, f(e) == 104);
  CK(4, fr(e) == 104);
  CK(5, base_of(d) == 7 && base_val(d) == 7);
  CK(6, pick(g) == -42);
  CK(7, cval(C(a)) == 4);
  C c2(a);
  CK(8, c2.z == 4);
  B b1 = a;
  B b2(a);
  B b3 = e;
  CK(9, b1.y == 30 && b2.y == 30 && b3.y == 104);
  S s;
  CK(10, s.m(a) == 31 && s.mr(e) == 106);
  CK(11, ret_conv(a).y == 30 && ret_conv2(e).y == 104);
  B b4(1);
  b4 = a;
  CK(12, b4.y == 30);
  b4 = e;
  CK(13, b4.y == 104);
  CK(14, f(5) == 5);
  return 0;
}
)OKMS", 0);
}

// Ill-formed conversions ([dcl.init] 17.6.3, [over.match.viable], [class.conv.ctor] 1 for explicit, [over.best.ics] 4
// for two user-defined conversions). Before this round every one of these was accepted and the argument's bytes copied
// (the root of Round 42's silent wrong-code bug: `current_path(path)` called `current_path(error_code&)`), except where
// noted. Not refused, on purpose: an rvalue for a non-const reference of class type, which Microsoft's compiler accepts
// as an extension (warning C4239).
static void r43_conversion_errors(Tally& tally) {
    std::printf("r43_conversion_errors\n");
    const char* const want = "cannot convert from";

    okayms_test::expect_error(tally, "a class argument for an unrelated class parameter", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
int f(B b) { return b.y; }
int entry(void) { A a; a.x = 3; return f(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "the same through a const reference", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
int f(const B& b) { return b.y; }
int entry(void) { A a; a.x = 3; return f(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "an explicit constructor for copy-initialization", R"OKMS(
struct A { int x; };
struct C { int y; explicit C(const A& a) : y(a.x) {} };
int g(C c) { return c.y; }
int entry(void) { A a; a.x = 3; return g(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "B b = a;", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
int entry(void) { A a; a.x = 3; B b = a; return b.y; }
)OKMS", want);

    okayms_test::expect_error(tally, "B b(a); (no constructor takes an A)", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
int entry(void) { A a; a.x = 3; B b(a); return b.y; }
)OKMS", want);

    okayms_test::expect_error(tally, "two user-defined conversions in a row", R"OKMS(
struct A { int x; };
struct B { int y; B(const A& a) : y(a.x) {} };
struct C { int z; C(const B& b) : z(b.y) {} };
int h(C c) { return c.z; }
int entry(void) { A a; a.x = 3; return h(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "a member function argument", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
struct S { int m(B b) { return b.y; } };
int entry(void) { A a; a.x = 3; S s; return s.m(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "C c = a; with only an explicit constructor", R"OKMS(
struct A { int x; };
struct C { int y; explicit C(const A& a) : y(a.x) {} };
int entry(void) { A a; a.x = 3; C c = a; return c.y; }
)OKMS", want);

    okayms_test::expect_error(tally, "return a; from a function returning B", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
B make(A a) { return a; }
int entry(void) { A a; a.x = 3; return make(a).y; }
)OKMS", want);

    okayms_test::expect_error(tally, "b = a; (assignment)", R"OKMS(
struct A { int x; };
struct B { int y; B(int v) : y(v) {} };
int entry(void) { A a; a.x = 3; B b(1); b = a; return b.y; }
)OKMS", "cannot assign an object of class");

    okayms_test::expect_error(tally, "a class object for a pointer parameter", R"OKMS(
struct A { int x; };
int f(int* p) { return *p; }
int entry(void) { A a; a.x = 3; return f(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "a class object for an int parameter", R"OKMS(
struct A { int x; };
int f(int p) { return p; }
int entry(void) { A a; a.x = 3; return f(a); }
)OKMS", want);

    okayms_test::expect_error(tally, "a pointer for a class parameter", R"OKMS(
struct B { int y; B(int v) : y(v) {} };
int f(B b, int k) { return b.y + k; }
int entry(void) { int* p = 0; return f(p, 1); }
)OKMS", want);

}

// [associative.reqmts.general] 9 and [unord.req.general] 9: an insert does not invalidate iterators or references, and an
// erase invalidates only those to the erased element; set elements stay where they are. Before this round the iterators
// were positions in an array (map) or plain pointers into the array of elements (set, unordered_set), so `it10` pointed at
// another entry after the inserts and a pointer to a set element dangled.

static void r43_map_iterators(Tally& tally) {
    std::printf("r43_map_iterators\n");
    okayms_test::run_both(kRunEh, tally, "map_iterators", R"OKMS(
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <iterator>
struct KH { size_t operator()(int k) const { return (size_t)k * 2654435761u; } };
int entry(void) {
  std::map<int, std::string> m;
  for (int i = 0; i < 50; i += 2) m[i] = std::to_string(i);
  std::map<int, std::string>::iterator it10 = m.find(10);
  const std::string* p10 = &it10->second;
  for (int i = 1; i < 50; i += 2) m.insert(std::make_pair(i, std::to_string(i)));
  CK(1, it10->first == 10 && it10->second == "10" && &it10->second == p10);
  m.erase(9); m.erase(11);
  CK(2, it10->first == 10);
  ++it10;
  CK(3, it10->first == 12);
  --it10; --it10;
  CK(4, it10->first == 8);
  int n = 0, sum = 0;
  for (auto it = m.begin(); it != m.end();) { if (it->first % 3 == 0) it = m.erase(it); else { sum += it->first; ++it; ++n; } }
  CK(5, n == (int)m.size() && std::distance(m.begin(), m.end()) == n);
  CK(6, std::prev(m.end())->first == 49 && m.rbegin()->first == 49);
  std::map<int, std::string> c = m;
  CK(7, c == m && c.size() == m.size() && c.begin()->first == 1);
  std::map<int, std::string> mv(std::move(c));
  CK(8, mv.size() == m.size() && c.empty() && c.begin() == c.end());
  std::set<std::string> s;
  s.insert("b"); s.insert("d");
  std::set<std::string>::iterator sb = s.find("b");
  const std::string* pb = &*sb;
  for (int i = 0; i < 40; ++i) s.insert(std::string(1, (char)('a' + i % 26)) + std::to_string(i));
  CK(9, &*sb == pb && *sb == "b");
  s.erase("d");
  CK(10, *sb == "b" && s.count("d") == 0 && s.size() == 41);
  std::string joined;
  for (auto it = s.begin(); it != s.end() && joined.size() < 6; ++it) joined += *it;
  CK(11, joined == "a0a26b");
  std::unordered_map<int, int, KH> h;
  for (int i = 0; i < 20; ++i) h[i] = i * i;
  auto h7 = h.find(7);
  int* hp = &h7->second;
  for (int i = 20; i < 200; ++i) h[i] = i;
  h.erase(3); h.erase(150);
  CK(12, h7->first == 7 && &h7->second == hp && *hp == 49 && h.size() == 198);
  long long total = 0;
  for (auto& kv : h) total += kv.second;
  long long want = 0;
  for (int i = 0; i < 20; ++i) if (i != 3) want += i * i;
  for (int i = 20; i < 200; ++i) if (i != 150) want += i;
  CK(13, total == want);
  std::unordered_set<int, KH> us;
  for (int i = 0; i < 30; ++i) us.insert(i * 7);
  auto u14 = us.find(14);
  const int* up = &*u14;
  for (int i = 30; i < 300; ++i) us.insert(i * 7);
  us.erase(21);
  CK(14, *u14 == 14 && &*u14 == up && us.size() == 299 && us.count(21) == 0);
  std::unordered_set<std::string> os;
  os.insert("x"); auto ox = os.find("x"); os.insert("a"); os.insert("z");
  CK(15, *ox == "x" && os.size() == 3);
  std::multimap<int, int> mm;
  mm.insert(std::make_pair(1, 1)); mm.insert(std::make_pair(2, 2)); mm.insert(std::make_pair(1, 3));
  auto mi = mm.find(2);
  mm.insert(std::make_pair(0, 0)); mm.erase(mm.begin());
  CK(16, mi->second == 2 && mm.count(1) == 2 && mm.size() == 3);
  return 0;
}
)OKMS", 0);
}

// new (std::nothrow) T ([expr.new] 20, [new.delete.single] 5): the non-throwing allocation function, and the object is
// constructed in what it returns. new D() of a class without constructors is value-initialized, so zeroed ([dcl.init]
// 8.2). Before this round D() was left as the heap gave it (check 3).

static void r43_nothrow_new(Tally& tally) {
    std::printf("r43_nothrow_new\n");
    okayms_test::run_both(kRunEh, tally, "nothrow_new", R"OKMS(
#include <new>
#include <cstdlib>
struct C { int v; C(int x) : v(x) {} };
struct D { int a, b; };
int entry(void) {
  int* p = new (std::nothrow) int(5);
  CK(1, p != nullptr && *p == 5);
  C* c = new (std::nothrow) C(7);
  CK(2, c != nullptr && c->v == 7);
  D* d = new (std::nothrow) D();
  CK(3, d != nullptr && d->a == 0 && d->b == 0);
  int* arr = new (std::nothrow) int[4];
  CK(4, arr != nullptr);
  arr[3] = 9;
  CK(5, arr[3] == 9);
  delete p; delete c; delete d; delete[] arr;
  return 0;
}
)OKMS", 0);
}

// A class's own operator new and operator delete ([class.free], [expr.new] 12, [expr.delete] 10): taken for new C, new
// C[n], delete and delete[], inherited by a derived class, found from a virtual destructor, skipped by ::new and ::delete,
// and a placement form with an argument of class type. Before this round they were never called, `::new` stopped with
// "expected ';'" and `new (arena) C` took the arena's address as the storage.

static void r43_class_new(Tally& tally) {
    std::printf("r43_class_new\n");
    okayms_test::run_both(kRunEh, tally, "class_new", R"OKMS(
#include <new>
#include <cstdlib>
static int g_new = 0, g_del = 0, g_anew = 0, g_adel = 0, g_pnew = 0;
struct Arena { char buf[256]; unsigned used; };
struct C {
  int v;
  C() : v(2) {}
  C(int x) : v(x) {}
  ~C() { v = -1; }
  static void* operator new(size_t n) { ++g_new; return std::malloc(n); }
  static void operator delete(void* p) { ++g_del; std::free(p); }
  void* operator new[](size_t n) { ++g_anew; return std::malloc(n); }
  void operator delete[](void* p) { ++g_adel; std::free(p); }
  void* operator new(size_t n, Arena& a) { ++g_pnew; void* p = a.buf + a.used; a.used += (unsigned)n; return p; }
  void operator delete(void*, Arena&) {}
};
struct E : C { int w; E() : C(4), w(5) {} };
struct V { virtual ~V() {} static void* operator new(size_t n) { ++g_new; return std::malloc(n); } static void operator delete(void* p) { ++g_del; std::free(p); } };
struct W : V { int z; ~W() {} };
int entry(void) {
  C* c = new C(3);
  CK(1, g_new == 1 && c->v == 3);
  delete c;
  CK(2, g_del == 1);
  E* e = new E;
  CK(3, g_new == 2 && e->v == 4 && e->w == 5);
  delete e;
  CK(4, g_del == 2);
  C* g = ::new C(8);
  CK(5, g_new == 2 && g->v == 8);
  ::delete g;
  CK(6, g_del == 2);
  C* arr = new C[3];
  CK(7, g_anew == 1 && arr[2].v == 2);
  delete[] arr;
  CK(8, g_adel == 1);
  Arena a; a.used = 0;
  C* in = new (a) C(11);
  CK(9, g_pnew == 1 && in->v == 11 && (char*)in == a.buf && a.used == sizeof(C));
  V* v = new W;
  CK(10, g_new == 3);
  delete v;
  CK(11, g_del == 3);
  return 0;
}
)OKMS", 0);
}

// A comma expression has the type and value of its right operand ([expr.comma] 1). Before this round it had the left
// operand's type: `g((d = 2.5, 3))` chose g(double) and passed the int 3 as a double, `h((k = 4, std::string("abc")))`
// chose h(int), and `c ? (addr = f(), true) : g()` was taken to be a class object (AntiCheatLog.cpp). Also the
// u16string find and rfind of a string ([string.find]), which were missing: JsLibString.cpp's `s.find(pat, from)` called
// find(char16_t, pos) with the string.

static void r43_comma_type(Tally& tally) {
    std::printf("r43_comma_type\n");
    okayms_test::run_both(kRunEh, tally, "comma_type", R"OKMS(
#include <string>
static int g(int v) { return v; }
static int g(double v) { return -1; }
static int h(const std::string& s) { return (int)s.size(); }
static int h(int v) { return -v; }
int entry(void) {
  double d = 0;
  CK(1, g((d = 2.5, 3)) == 3 && d == 2.5);
  int k = 0;
  CK(2, h((k = 4, std::string("abc"))) == 3 && k == 4);
  const bool b = k > 3 ? (d = 1.0, true) : false;
  CK(3, b && d == 1.0);
  std::u16string s = u"abcabc";
  CK(4, s.find(std::u16string(u"ca")) == 2 && s.find(std::u16string(u"bc"), 2) == 4 && s.rfind(std::u16string(u"ab")) == 3);
  CK(5, s.find(std::u16string(u"x")) == std::u16string::npos && s.find(u"cab") == 2);
  return 0;
}
)OKMS", 0);
}

// `std::pair<const S*, int>` and `std::tuple<const S*, int>` written out are the same types that std::make_pair(&s, 1) and
// std::make_tuple(&s, 1) give for a const S& s ([pairs.spec], [tuple.creation]); a pair of other member types converts
// ([pairs.pair] 14). okay-ms drops that const in a type written as a template argument (but keeps it in a deduced one),
// so the conversion check of this round treats the two as one type (Browser/Layout.cpp's caches, Render/Mesh.hpp).

static void r43_const_twins(Tally& tally) {
    std::printf("r43_const_twins\n");
    okayms_test::run_both(kRunEh, tally, "const_twins", R"OKMS(
#include <tuple>
#include <map>
struct SN { int v; };
static std::map<std::tuple<const SN*, int>, int> cache;
static int look(const SN& k) {
  const auto key = std::make_tuple(&k, 3);
  auto it = cache.find(key);
  return it == cache.end() ? -1 : it->second;
}
int entry(void) {
  SN a; a.v = 1;
  cache[std::make_tuple((const SN*)&a, 3)] = 9;
  CK(1, look(a) == 9);
  return 0;
}

)OKMS", 0);
}


// The implicit copy constructor of a class derived from a plain struct ([class.copy.ctor] 14: each base subobject is
// copied from the source's). Before this round the base part was made as the aggregate P{source}: P's first member was
// assigned the whole object and the other members were not copied (check 2: f was empty; a silent wrong copy, found when
// the conversion check refused it in Render/BlendReaderBuild.cpp's make_shared<MeshData>(*base)).
static void r43_derived_copy(Tally& tally) {
    std::printf("r43_derived_copy\n");
    okayms_test::run_both(kRunEh, tally, "derived_copy", R"OKMS(
#include <vector>
#include <string>
struct P { std::vector<int> pos; std::vector<int> f; std::string name; int k; };
struct M : P { int layers = 0; std::vector<int> n; };
int entry(void) {
  M a; a.pos.push_back(3); a.f.push_back(4); a.f.push_back(5); a.name = "abc"; a.k = 7; a.layers = 2; a.n.push_back(9);
  M d(a);
  CK(1, d.pos.size() == 1 && d.pos[0] == 3);
  CK(2, d.f.size() == 2 && d.f[1] == 5);
  CK(3, d.name == "abc" && d.k == 7 && d.layers == 2 && d.n[0] == 9);
  d.f.push_back(6);
  CK(4, a.f.size() == 2);
  M* b = new M(a);
  CK(5, b->f.size() == 2 && b->name == "abc");
  delete b;
  return 0;
}
)OKMS", 0);
}

// exists, is_directory, is_regular_file and the other questions asked of a file_status ([fs.op.exists] 1 and the rest of
// [fs.op.funcs]). There were none, and okay-ms passed the file_status to the path forms (Render/ModelImportProblem.cpp's
// `fs::exists(st)`), which from this round is refused.
static void r43_fs_status_questions(Tally& tally) {
    std::printf("r43_fs_status_questions\n");
    okayms_test::run_both(kRunEh, tally, "fs_status_questions", R"OKMS(
#include <filesystem>
namespace fs = std::filesystem;
int entry(void) {
  const fs::file_status reg(fs::file_type::regular), dir(fs::file_type::directory), none(fs::file_type::not_found), unk;
  CK(1, fs::exists(reg) && fs::exists(dir) && !fs::exists(none) && !fs::exists(unk));
  CK(2, fs::is_regular_file(reg) && !fs::is_regular_file(dir) && fs::is_directory(dir) && !fs::is_directory(reg));
  CK(3, fs::status_known(reg) && !fs::status_known(unk) && !fs::is_symlink(reg) && !fs::is_other(reg));
  return 0;
}
)OKMS", 0);
}

// The two arithmetic operands of `?:` are converted to their common type ([expr.cond] 7.2). Before this round the result
// had the type of the operand after the ?: `time = ec ? 0 : (long long)t.since().count();` kept only the low 32 bits of
// the count, sign-extended (tests/test_file_stamp.cpp's OldAudio, found by linking that engine test; exit 101 before).
static void r43_ternary_common(Tally& tally) {
    std::printf("r43_ternary_common\n");
    okayms_test::run_both(kRunEh, tally, "ternary_common", R"OKMS(
struct D { long long c; long long count() const { return c; } };
struct T { long long v; D since() const { D d; d.c = v; return d; } };
struct E { int code; explicit operator bool() const { return code != 0; } };
static int entry2(void) {
  E ec; ec.code = 0;
  T t; t.v = 134404621984983776LL;
  long long time = 7;
  time = ec ? 0 : (long long)t.since().count();
  CK(1, time == 134404621984983776LL);
  long long x = ec ? 0 : t.since().count();
  CK(2, x == 134404621984983776LL);
  return 0;
}
static long long big() { return 134404621984983776LL; }
static unsigned u32(unsigned v) { return v; }
int entry(void) {
  if (entry2() != 0) return 100 + entry2();
  bool e = false;
  long long t = e ? 0 : big();
  CK(1, t == 134404621984983776LL);
  long long t2 = !e ? -1 : big();
  CK(2, t2 == -1);
  double d = e ? 1 : 2.5;
  CK(3, d == 2.5);
  int k = 3;
  double d2 = !e ? k : 0.5;
  CK(4, d2 == 3.0);
  unsigned long long w = !e ? -1 : 5ull;
  CK(5, w == 0xFFFFFFFFFFFFFFFFull);
  long long m = !e ? u32(0xFFFFFFFFu) : -1LL;
  CK(6, m == 4294967295LL);
  float f = e ? 2 : 0.25f;
  CK(7, f == 0.25f);
  return 0;
}
)OKMS", 0);
}

// A pair made from a pair of other member types ([pairs.pair] 14), and a braced pair for vector::insert, which must not
// take the initializer_list overload ([over.ics.list]; SceneTextDetail.cpp's `anchors.insert(anchors.begin(), {-1, -1})`,
// which the new converting constructor template first broke: a template that cannot be deduced is not a candidate).
static void r43_pair_convert(Tally& tally) {
    std::printf("r43_pair_convert\n");
    okayms_test::run_both(kRunEh, tally, "pair_convert", R"OKMS(
#include <vector>
#include <utility>
int entry(void) {
  std::vector<std::pair<int, int>> a;
  a.push_back({1, 2});
  a.insert(a.begin(), {-1, -1});
  CK(1, a.size() == 2 && a[0].first == -1 && a[1].second == 2);
  std::pair<int, int> p{3, 4};
  std::pair<long long, int> q = p;
  CK(2, q.first == 3);
  return 0;
}
)OKMS", 0);
}

// `Bone{3}` in a member function of a class with a nested `struct Bone`, beside an `enum Bone` of another namespace: the
// nested class ([basic.lookup.unqual] 8). Before this round the expression was the enumeration's value 3, which happened
// to give the right bytes; the conversion check of this round refused it (test_round29's library program).
static void r43_nested_class_name(Tally& tally) {
    std::printf("r43_nested_class_name\n");
    okayms_test::run_both(kRunEh, tally, "nested_class_name", R"OKMS(
#include <vector>
namespace motion { enum Bone { B_HIPS, B_TORSO }; }
namespace game {
class Character {
public:
  struct Bone { int parent; };
  std::vector<Bone> Skeleton() const { std::vector<Bone> b; b.push_back(Bone{3}); b.push_back(Bone{5}); return b; }
};
}
int entry(void) { game::Character c; return c.Skeleton()[1].parent == 5 ? 0 : 1; }
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r43_class_conversions(tally);
    r43_conversion_errors(tally);
    r43_map_iterators(tally);
    r43_nothrow_new(tally);
    r43_class_new(tally);
    r43_comma_type(tally);
    r43_const_twins(tally);
    r43_derived_copy(tally);
    r43_fs_status_questions(tally);
    r43_ternary_common(tally);
    r43_pair_convert(tally);
    r43_nested_class_name(tally);
    return tally.finish(12);
}
