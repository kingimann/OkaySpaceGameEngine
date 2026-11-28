// Round 39: pointers to arrays, and the next blockers of the Windows engine survey. Each program returns 0 when all of
// its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0, /O1 and /O2 and run
// under Wine with okay-ms's own heap and exception runtime, and MinGW g++ builds the same text and must agree
// (program_check.hpp). Written from ISO/IEC 14882 (the sections are named at each test). No code from other compilers
// or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRunEh{"r39", {}, false, true};  // own heap and exception runtime
const okayms_test::ProgramRun kRunEhRtti{"r39", {}, true, true};  // and g++ with run-time type information (dynamic_cast)
}  // namespace

// A pointer to an array, `T (*p)[N]` ([dcl.ptr], [dcl.array] 6-7, [conv.array]): a two-dimensional array converts to a
// pointer to its first row; p[i] is the row i (an array of N), p + 1 steps over a whole row, sizeof(*p) is the row's
// size. ImageDecode.cpp, ImageDecodeJpeg.cpp and AseReader.cpp use it. Round 38: "expected '('".
static void r39_pointer_to_array(Tally& tally) {
    std::printf("r39_pointer_to_array\n");
    okayms_test::run_both(kRunEh, tally, "pointer_to_array", R"OKMS(
struct Mat { double m[3][3]; double t[3]; };
struct Tab { float c[8][8]; };
static Tab g_tab;
static const Tab& Tables() { return g_tab; }
static int sum_rows(const int (*rows)[3], int n) { int s = 0; for (int i = 0; i < n; ++i) for (int j = 0; j < 3; ++j) s += rows[i][j]; return s; }
static double det(const Mat& a) { const double (*m)[3] = a.m; return m[0][0] * m[1][1] * m[2][2] + m[0][1] + m[2][0]; }
static unsigned char g_pal[4][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12}};
// A parameter `T a[][N]` is `T (*a)[N]` ([dcl.fct] 5): a real pointer, sizeof 8, and it can be moved.
static int rows_param(int a[][3]) { int s = (int)sizeof(a); ++a; s += a[1][0]; a += 1; return s + (*a)[1] - 20; }
int entry(void) {
  int a[4][3];
  for (int i = 0; i < 4; ++i) for (int j = 0; j < 3; ++j) a[i][j] = i * 10 + j;
  int (*p)[3] = a;
  CK(1, p[2][1] == 21 && (*p)[2] == 2 && p[3][0] == 30);
  CK(2, sizeof(*p) == 12 && sizeof(p) == 8 && sizeof(p[1]) == 12);
  ++p;
  CK(3, (*p)[0] == 10 && p[1][2] == 22);
  int (*q)[3] = p + 2;
  CK(4, q - p == 2 && (*q)[1] == 31 && q[-1][0] == 20);
  p[0][1] = 99;
  CK(5, a[1][1] == 99);
  CK(6, sum_rows(a, 2) == 0 + 1 + 2 + 10 + 99 + 12);
  Mat mt;
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) mt.m[i][j] = i + j + 1;
  CK(7, det(mt) == 1.0 * 3.0 * 5.0 + 2.0 + 3.0);
  g_tab.c[7][5] = 2.5f;
  const float (*c)[8] = Tables().c;
  CK(8, c[7][5] == 2.5f && c[0][0] == 0.0f);
  unsigned char lpal[2][3] = {{100, 101, 102}, {103, 104, 105}};
  const unsigned char (*pal)[3];
  bool local = a[0][0] == 0;
  if (local) pal = lpal; else pal = g_pal;
  CK(9, pal[1][2] == 105 && pal[0][0] == 100);
  pal = g_pal;
  CK(10, pal[3][1] == 11 && *pal[2] == 7);
  int (*none)[3] = nullptr;
  CK(11, none == nullptr && !none);
  int total = 0;
  for (const int (*r)[3] = a; r != a + 4; ++r) total += (*r)[0];
  CK(12, total == 0 + 10 + 20 + 30);
  CK(13, rows_param(a) == 8 + 20 + 1);
  return 0;
}
)OKMS", 0);
}

// The next blockers of the Windows survey, each with a check of what the program then does ([over.ics.list] 5 and
// [dcl.init.list] 3 for `insert(pos, {-1, -1})`; [over.match.list] 1 for an array element and a range element made from
// a braced list; [util.smartptr.shared.cast] for dynamic_pointer_cast; [expr.ass] 1 for `return m[k] = v;`). Round 38:
// "no matching constructor in pair<H,H>" (SceneTextDetail.cpp), "no conversion to string_view"
// (ModelImportCharacter.cpp's array of vectors), "no conversion to TweenSequence" (OkayScriptVM_Tween.cpp), "not an
// address: an assignment".
static void r39_lists_and_casts(Tally& tally) {
    std::printf("r39_lists_and_casts\n");
    okayms_test::run_both(kRunEhRtti, tally, "lists_and_casts", R"OKMS(
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
struct Base { virtual ~Base() {} int kind = 1; };
struct Seq : Base { int steps = 4; };
struct Q { float w, x; };
static int g_lookups = 0;
static std::map<int, Q> g_m;
static Q& at(int k) { ++g_lookups; return g_m[k]; }
static Q store(int k, Q v) { return at(k) = v; }
int entry(void) {
  std::vector<std::pair<int, int>> anchors;
  anchors.push_back({3, 4});
  anchors.insert(anchors.begin(), {-1, -1});
  anchors.push_back({7, 8});
  CK(1, anchors.size() == 3 && anchors[0].first == -1 && anchors[0].second == -1 && anchors[1].first == 3 && anchors[2].second == 8);
  std::vector<int> nums{5};
  nums.insert(nums.begin(), {1, 2});
  CK(2, nums.size() == 3 && nums[0] == 1 && nums[1] == 2 && nums[2] == 5);
  static const std::vector<std::string> kWords[3] = {{"idle", "stand"}, {"walk"}, {"run", "sprint", "jog"}};
  CK(3, kWords[0].size() == 2 && kWords[1].size() == 1 && kWords[2].size() == 3 && kWords[2][1] == "sprint" && kWords[0][1] == "stand");
  std::vector<std::string> local2[2] = {{"a", "bb"}, {"ccc", "dddd"}};
  CK(4, local2[0][1] == "bb" && local2[1][0] == "ccc" && local2[1].size() == 2);
  std::string sa = "alpha", sb = "be";
  int n = 0;
  std::string labels;
  for (const auto& kv : {std::pair<const char*, const std::string*>{"x", &sa}, {"y", &sb}, {"z", &sa}}) {
    n += (int)kv.second->size();
    labels += kv.first;
  }
  CK(5, n == 5 + 2 + 5 && labels == "xyz");
  std::shared_ptr<Base> b = std::make_shared<Seq>();
  std::shared_ptr<Base> plain = std::make_shared<Base>();
  std::shared_ptr<Seq> s = std::dynamic_pointer_cast<Seq>(b);
  std::shared_ptr<Seq> none = std::dynamic_pointer_cast<Seq>(plain);
  CK(6, s && s->steps == 4 && !none && b.use_count() == 2 && plain.use_count() == 1);
  Q got = store(9, Q{1.5f, 2.5f});
  CK(7, got.w == 1.5f && got.x == 2.5f && g_lookups == 1 && g_m[9].x == 2.5f);
  return 0;
}
)OKMS", 0);
}

// Names: a scoped enumerator through a member typedef of a class template (`std::remove_pointer_t<decltype(fp)>::Stance::
// Stand`, SceneSerializerWrite.cpp), an enumerator through a block's alias of an enumeration of the same name as another
// (`using S = typename std::remove_pointer_t<decltype(c)>::Stance;` in a generic lambda called for two classes), and
// that alias hiding a parameter `S` of the function around ([basic.scope.hiding] 1; SceneSerializerParse.cpp).
// Round 38: "expected '('", "no operator() in the class". Also silent wrong code found here: with two enumerations
// named Stance, `FP::Stance::Prone` and `Stance::Prone` in FP's members read TP's value (the last one declared).
static void r39_names(Tally& tally) {
    std::printf("r39_names\n");
    okayms_test::run_both(kRunEh, tally, "names", R"OKMS(
#include <type_traits>
struct FP { enum class Stance { Stand, Crouch, Prone }; Stance s = Stance::Crouch; Stance stance() const { return s; }
  void Restore(Stance x) { s = x; } int k() const; };
struct TP { enum class Stance { Prone = 5, Crouch = 7, Stand = 9 }; Stance s = Stance::Stand; void Restore(Stance x) { s = x; }
  int k() const; };
int FP::k() const { return (int)Stance::Prone; }
int TP::k() const { return (int)Stance::Prone; }
static int write_one(FP* fp) { return fp->stance() != std::remove_pointer_t<decltype(fp)>::Stance::Stand ? 1 : 0; }
static int load_both(int S, FP* f, TP* t) {
  int seen = S;
  auto load = [&](auto* c, int st) {
    using S = typename std::remove_pointer_t<decltype(c)>::Stance;
    if (st == (int)S::Crouch || st == (int)S::Prone) c->Restore(static_cast<S>(st));
    seen += (int)S::Stand;
  };
  load(f, 2);
  load(t, 7);
  return seen;
}
int entry(void) {
  FP f;
  TP t;
  CK(1, write_one(&f) == 1);
  f.s = FP::Stance::Stand;
  CK(2, write_one(&f) == 0);
  CK(3, load_both(100, &f, &t) == 100 + 0 + 9);
  CK(4, f.s == FP::Stance::Prone && t.s == TP::Stance::Crouch && (int)t.s == 7);
  CK(5, (int)FP::Stance::Prone == 2 && (int)TP::Stance::Prone == 5 && (int)FP::Stance::Stand == 0);
  CK(6, f.k() == 2 && t.k() == 5);
  return 0;
}
)OKMS", 0);
}

// The address of an overloaded function without a call takes the overload of the target's type ([over.over] 1):
// `&InputActions::Get` of two static members for two parameters (ScriptApiCore.cpp), also as a lambda's argument, in an
// initializer and in an assignment, and the same for free functions. Round 38: "expected '('".
static void r39_overload_address(Tally& tally) {
    std::printf("r39_overload_address\n");
    okayms_test::run_both(kRunEh, tally, "overload_address", R"OKMS(
#include <string>
struct IA { static bool Get(const std::string& n); static bool Get(const std::string& n, int player); };
bool IA::Get(const std::string& n) { return n == "jump"; }
bool IA::Get(const std::string& n, int player) { return n == "fire" && player == 2; }
static int twice(int a) { return a * 2; }
static int twice(int a, int b) { return (a + b) * 2; }
static int use(bool (*any)(const std::string&), bool (*one)(const std::string&, int)) {
  return (any("jump") ? 1 : 0) + (one("fire", 2) ? 10 : 0) + (any("fire") ? 100 : 0);
}
static int calc(int (*f1)(int), int (*f2)(int, int)) { return f1(3) * 100 + f2(1, 2); }
int entry(void) {
  CK(1, use(&IA::Get, &IA::Get) == 11);
  CK(2, use(IA::Get, IA::Get) == 11);
  auto action = [&](bool (*any)(const std::string&), bool (*one)(const std::string&, int)) { return use(any, one); };
  CK(3, action(&IA::Get, &IA::Get) == 11);
  bool (*p)(const std::string&, int) = &IA::Get;
  bool (*q)(const std::string&) = IA::Get;
  CK(4, p("fire", 2) && !p("fire", 1) && q("jump"));
  p = IA::Get;
  CK(5, p("fire", 2));
  CK(6, calc(&twice, twice) == 600 + 6);
  int (*t2)(int, int) = twice;
  CK(7, t2(2, 2) == 8);
  return 0;
}
)OKMS", 0);
}

// A lambda whose result type is deduced returns another lambda that captured a lambda holding a shared_ptr
// (OkayScriptVM_Tween.cpp's `setting`): the body is read twice (once to learn the result type), and the two closure
// classes of the inner lambda are one type ([expr.prim.lambda.closure] 1): the result is copied member by member and
// the counts of the shared object stay right. Round 38: "cannot deduce template arguments of shared_ptr from argument 1".
static void r39_returned_closure(Tally& tally) {
    std::printf("r39_returned_closure\n");
    okayms_test::run_both(kRunEh, tally, "returned_closure", R"OKMS(
#include <functional>
#include <memory>
#include <vector>
struct Tw { int delay = 0; void SetDelay(int d) { delay = d; } };
int entry(void) {
  auto store = std::make_shared<Tw>();
  auto lookup = [store](std::vector<int>& a, int i = 0) -> std::shared_ptr<Tw> { return a.size() > (unsigned)i ? store : nullptr; };
  auto setting = [lookup](std::function<void(Tw&, std::vector<int>&)> fn) {
    return [lookup, fn](std::vector<int>& a) -> int {
      auto t = lookup(a, 0);
      if (t) fn(*t, a);
      return a.empty() ? -1 : a[0];
    };
  };
  CK(1, store.use_count() == 3);
  std::function<int(std::vector<int>&)> delay = setting([](Tw& t, std::vector<int>& a) { t.SetDelay(a.size() > 1 ? a[1] : 0); });
  CK(2, store.use_count() == 4);
  std::vector<int> args{3, 25};
  CK(3, delay(args) == 3 && store->delay == 25);
  std::vector<int> empty;
  CK(4, delay(empty) == -1 && store->delay == 25);
  delay = std::function<int(std::vector<int>&)>();
  CK(5, store.use_count() == 3);
  return 0;
}
)OKMS", 0);
}


// Classes and members ([temp.inst] 3: the members of vector<Sel> made while Sel was only declared wait until it is
// defined, Css.cpp; [dcl.init.aggr] 4 and [class.base.init] 9: an array member's default initializer with a list per
// element, Ac3dReader.cpp's `Vec2 uv[3] = {{0, 0}, ...}`, and the silent wrong code it showed: a member
// `std::vector<std::string> w[2] = {{"a", "b"}, {"c"}}` was read as one list of strings for the whole array and hung;
// [dcl.align] and [expr.alignof], Memory.hpp; [dcl.init.aggr] 16 brace elision counted for overload choice,
// GuidedHuman.cpp's `idx.assign(n, {0, 0, 0, 0})`). Round 38: "variable moved has the incomplete type Sel", "expected an
// expression", "expected a field name", "not an address" (and the hang).
static void r39_classes(Tally& tally) {
    std::printf("r39_classes\n");
    okayms_test::run_both(kRunEh, tally, "classes", R"OKMS(
#include <array>
#include <cstddef>
#include <string>
#include <vector>
struct Sel;
struct Pseudo { int kind = 0; std::vector<Sel> list; };
struct Comp { std::string tag; std::vector<Pseudo> pseudos; };
struct Sel { std::vector<Comp> parts; int spec = 0; };
static bool parse_one(const std::string& t, Sel& s) { Comp c; c.tag = t; s.parts.push_back(c); s.spec = (int)t.size(); return true; }
static bool parse_list(const std::string& text, std::vector<Sel>& out) {
  for (int i = 0; i < 3; ++i) { Sel sel; if (!parse_one(text + std::to_string(i), sel)) return false; out.push_back(std::move(sel)); }
  return !out.empty();
}
struct V2 { float x = 1, y = 2; };
struct Named { std::string n; int k; Named(const char* s, int kk) : n(s), k(kk) {} };
struct OTri { unsigned p[3] = {0, 0, 0}; V2 uv[3] = {{0, 0}, {5, 6}, {7, 8}}; int mat = 3; };
struct Holder { Named items[2] = {{"first-long-name-on-heap", 1}, {"b", 2}}; std::vector<std::string> w[2] = {{"a", "b"}, {"c"}};
  std::vector<int> nums[2] = {{1, 2}, {3}}; };
struct alignas(16) Chunk { Chunk* next; std::size_t size; };
struct M { char c; alignas(8) unsigned char data[3]; int k; };
template <typename T> struct Slot { char tag; alignas(T) unsigned char data[sizeof(T)]; };
struct alignas(32) Big { int x; };
struct HasBig { char c; Big b; };
int entry(void) {
  std::vector<Sel> v;
  CK(1, parse_list("div", v) && v.size() == 3 && v[2].parts[0].tag == "div2" && v[1].spec == 4);
  Pseudo ps;
  CK(2, parse_list("p", ps.list) && ps.list.size() == 3 && ps.list[0].parts[0].tag == "p0");
  OTri t;
  CK(3, t.uv[0].x == 0 && t.uv[1].y == 6 && t.uv[2].x == 7 && t.mat == 3 && t.p[2] == 0);
  Holder h;
  CK(4, h.items[0].n == "first-long-name-on-heap" && h.items[1].k == 2 && h.w[0].size() == 2 && h.w[0][1] == "b" &&
        h.w[1][0] == "c" && h.nums[0].size() == 2 && h.nums[1][0] == 3);
  CK(5, sizeof(Chunk) == 16 && alignof(Chunk) == 16 && sizeof(M) == 16 && alignof(M) == 8);
  M m;
  CK(6, (char*)&m.data[0] - (char*)&m == 8 && (char*)&m.k - (char*)&m == 12);
  CK(7, sizeof(Slot<double>) == 16 && alignof(Slot<double>) == 8 && sizeof(Slot<char>) == 2);
  CK(8, sizeof(Big) == 32 && alignof(Big) == 32 && sizeof(HasBig) == 64 && alignof(int) == 4 && alignof(char&) == 1);
  std::vector<std::array<int, 4>> idx;
  idx.assign(3, {1, 2, 3, 4});
  CK(9, idx.size() == 3 && idx[2][3] == 4 && idx[0][0] == 1);
  return 0;
}
)OKMS", 0);
}

// Functions and names: a reference to an array used as a value is the array's address ([conv.array]; silent wrong code
// found here: the first element was read and used as the address), a template value parameter deduced from an array's
// length ([temp.deduct.type] 8) with std::begin, std::end and std::size of arrays (FbxLegacy.hpp), the next function
// template of the name when the first does not deduce, a call through a namespace nested in one a block's `using
// namespace` names (OgreXmlReader.cpp), a pointer-to-class value in a loop condition with a temporary
// (VsCustomNodes.cpp), a call with 51 arguments (SoftwareRendererMeshes.cpp) and GNU __attribute__((...)) passed over.
// Round 38: exit 3 for the reference, "cannot deduce template argument N", "typename names no member type", "unknown
// function bm::ReadGeom", "a temporary with a destructor in a loop condition is not supported here", "expression is
// too deep", "expected a type".
static void r39_functions(Tally& tally) {
    std::printf("r39_functions\n");
    okayms_test::run_both(kRunEh, tally, "functions", R"OKMS(
#include <iterator>
#include <string>
#include <vector>
static int* first(int (&a)[5]) { return a; }
static int* mid(int (&a)[5]) { int* p = a; return p + 2; }
template <typename T, std::size_t N> std::size_t cnt(T (&a)[N]) { return N; }
struct Prop { std::string s; int n; };
namespace okay {
namespace {
namespace ogre {
struct Rd { int v = 3; };
namespace bm {
constexpr int kSub = 7;
bool ReadGeom(Rd& r, int& out) { out = r.v; return true; }
bool ReadSub(Rd& r, int& out) { out = r.v * 2; return true; }
}  // namespace bm
}  // namespace ogre
}  // namespace
static int Impl() {
  using namespace ogre;
  Rd r;
  int a = 0, b = 0;
  if (bm::kSub == 7 && bm::ReadGeom(r, a) && bm::ReadSub(r, b)) return a + b;
  return -1;
}
}  // namespace okay
struct Def { int id; };
static Def g_defs[3] = {{1}, {2}, {3}};
static const Def* Find(const std::string& name) { return name.size() < 6 ? &g_defs[name.size() % 3] : nullptr; }
static const char* Prefix() { return "ab"; }
static inline __attribute__((always_inline)) int twice(int x) { return 2 * x; }
static long long many(int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7, int a8, int a9, int b0, int b1, int b2,
    int b3, int b4, int b5, int b6, int b7, int b8, int b9, int c0, int c1, int c2, int c3, int c4, int c5, int c6, int c7,
    int c8, int c9, int d0, int d1, int d2, int d3, int d4, int d5, int d6, int d7, int d8, int d9, int e0, int e1, int e2,
    int e3, int e4, int e5, int e6, int e7, int e8, int e9, int f0) {
  return (long long)a0 + a9 * 2 + b5 * 3 + c9 * 5 + d4 * 7 + e8 * 11 + f0 * 13;
}
int entry(void) {
  int v[5] = {1, 2, 3, 4, 5};
  CK(1, first(v) == v && mid(v) == v + 2 && *mid(v) == 3);
  const double d[2] = {1.5, 2.5};
  CK(2, cnt(v) == 5 && cnt(d) == 2);
  const Prop sp[] = {{"LocalStart", 1}, {"KTime", 2}, {"Time-long-enough-for-the-heap", 3}};
  std::vector<Prop> span;
  span.assign(std::begin(sp), std::end(sp));
  CK(3, span.size() == 3 && span[2].s == "Time-long-enough-for-the-heap" && span[1].n == 2);
  int sum = 0;
  for (int* p = std::begin(v); p != std::end(v); ++p) sum += *p;
  std::vector<int> w{1, 2};
  CK(4, sum == 15 && std::size(v) == 5 && std::size(sp) == 3 && std::end(w) - std::begin(w) == 2);
  CK(5, okay::Impl() == 9);
  std::string n = "x", u = n;
  int k = 2;
  for (; Find(std::string(Prefix()) + u); ++k) u = n + "_" + std::to_string(k);
  CK(6, k == 11 && u == "x_10");
  CK(7, twice(21) == 42);
  CK(8, many(1, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 5, 0, 0, 0,
           0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 7) == 1 + 4 + 9 + 20 + 35 + 66 + 91);
  return 0;
}
)OKMS", 0);
}

// Our own Win32 declarations added this round (Microsoft's public reference pages): the heap walk (GetProcessHeaps,
// HeapLock, HeapWalk, PROCESS_HEAP_ENTRY; Memory.cpp), GetProcessTimes, and MsgWaitForMultipleObjectsEx with the QS_ and
// MWMO_ values (OwnWin32.cpp). The layout and values must also hold with MinGW's headers (the g++ half), and the calls
// are made for real under Wine. Round 38: "unknown function", "expected a field name".
static void r39_win32_heap(Tally& tally) {
    std::printf("r39_win32_heap\n");
    const okayms_test::ProgramRun run{"r39", {"GetProcessHeaps", "HeapLock", "HeapUnlock", "HeapWalk", "GetCurrentProcess",
                                              "GetProcessTimes", "GetSystemTimeAsFileTime", "GetProcessHeap",
                                              "user32.dll:MsgWaitForMultipleObjectsEx"}};
    okayms_test::run_both(run, tally, "win32_heap", R"OKMS(
#include <windows.h>
#define OFF(T, m) ((int)((char*)&((T*)0x1000)->m - (char*)0x1000))
int entry(void) {
  CK(1, sizeof(PROCESS_HEAP_ENTRY) == 40 && OFF(PROCESS_HEAP_ENTRY, cbData) == 8 && OFF(PROCESS_HEAP_ENTRY, wFlags) == 14 &&
        OFF(PROCESS_HEAP_ENTRY, Block.hMem) == 16 && OFF(PROCESS_HEAP_ENTRY, Region.lpLastBlock) == 32);
  CK(2, PROCESS_HEAP_ENTRY_BUSY == 4 && QS_ALLINPUT == 0x1CFF && QS_INPUT == 0x1C07 && MWMO_INPUTAVAILABLE == 4);
  HANDLE heaps[64];
  const DWORD n = GetProcessHeaps(64, heaps);
  CK(3, n >= 1);
  HANDLE h = GetProcessHeap();
  CK(4, HeapLock(h));
  PROCESS_HEAP_ENTRY e;
  e.lpData = 0;
  int busy = 0, regions = 0;
  while (HeapWalk(h, &e)) {
    if (e.wFlags & PROCESS_HEAP_ENTRY_BUSY) ++busy;
    if (e.wFlags & PROCESS_HEAP_REGION) ++regions;
  }
  HeapUnlock(h);
  CK(5, busy + regions > 0);
  FILETIME created, exited, kernel, user, now;
  CK(6, GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user));
  GetSystemTimeAsFileTime(&now);
  const unsigned long long c = ((unsigned long long)created.dwHighDateTime << 32) | created.dwLowDateTime;
  const unsigned long long t = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
  CK(7, c > 0 && t >= c);
  CK(8, MsgWaitForMultipleObjectsEx(0, 0, 0, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_TIMEOUT);
  return 0;
}
)OKMS", 0);
}

// Round 38's two known limits. A lambda that reads a constant local without a capture captures nothing, so it still
// converts to a function pointer ([expr.prim.lambda.capture] 7, [expr.prim.lambda.closure] 8): the constant is a static
// constant member of the closure (Round 38 copied it into the closure; with the Round 38 compiler the converted pointer
// was garbage: exit 5). And each member initializer is its own full-expression ([class.base.init] 7, [class.temporary]
// 4): its temporaries end right after its member is made, also when a later initializer throws (Round 38 ended them all
// after the last member: exit 2).
static void r39_lambda_consts_and_member_temps(Tally& tally) {
    std::printf("r39_lambda_consts_and_member_temps\n");
    okayms_test::run_both(kRunEh, tally, "lambda_consts_member_temps", R"OKMS(
#include <string>
static int g_live = 0;
static int g_order[16];
static int g_n = 0;
struct T { int v; T(int x) : v(x) { ++g_live; g_order[g_n++] = 100 + x; } T(const T& o) : v(o.v) { ++g_live; } ~T() { --g_live; g_order[g_n++] = 200 + v; } };
struct A { int got; A(const T& t) : got(t.v) { g_order[g_n++] = 300 + t.v + g_live * 10; } };
static T make(int x) { return T(x); }
struct Two { A a; A b; std::string s; Two() : a(make(1)), b(T(2)), s(std::string("x") + "y") {} };
struct Thrower { T keep; A bad; static int boom(int k) { if (k) throw k; return 0; } Thrower() : keep(5), bad(T(boom(7))) {} };
int entry(void) {
  const int k = 8;
  constexpr float half = 0.5f;
  constexpr double big = 1e10;
  int (*f)(int) = [](int x) { return x + k; };
  float (*g)(float) = [](float x) { return x * half; };
  double (*h)() = [] { return big / 2; };
  CK(1, f(2) == 10 && g(4.0f) == 2.0f && h() == 5e9);
  int j = 3;
  auto both = [j](int x) { return x + j + k; };
  auto nested = [](int x) { return [](int y) { return y * k; }(x) + 1; };
  CK(2, both(1) == 12 && nested(2) == 17);
  { Two t; CK(3, t.a.got == 1 && t.b.got == 2 && t.s == "xy" && g_live == 0); }
  CK(4, g_n == 6 && g_order[0] == 101 && g_order[1] == 311 && g_order[2] == 201 && g_order[3] == 102 &&
        g_order[4] == 312 && g_order[5] == 202);
  int caught = 0;
  try { Thrower th; (void)th; } catch (int e) { caught = e; }
  CK(5, caught == 7 && g_live == 0);
  return 0;
}
)OKMS", 0);
}

// okay-ms's own strtod (runtime/string.c) is correctly rounded (ISO/IEC 9899 7.22.1.3, IEEE 754 binary64 round to
// nearest even, subnormals). Found by linking the model readers' number helpers (linktests/link_text_readers.cpp): the
// Round 38 strtod summed the digits in double arithmetic, so 999999999999999.9 was one unit off and 4.9e-324 was zero
// (exit 1 with it).
static void r39_strtod(Tally& tally) {
    std::printf("r39_strtod\n");
    okayms_test::run_both(kRunEh, tally, "strtod", R"OKMS(
#include <cstdlib>
#include <cstring>
static unsigned long long B(const char* s) { double d = std::strtod(s, 0); unsigned long long u; std::memcpy(&u, &d, 8); return u; }
int entry(void) {
  CK(1, B("999999999999999.9") == 0x430c6bf52633ffffull);
  CK(2, B("4.9e-324") == 1ull && B("2.4703282292062328e-324") == 1ull && B("2.4703282292062327e-324") == 0ull);
  CK(3, B("2.2250738585072014e-308") == 0x0010000000000000ull && B("2.2250738585072011e-308") == 0x000fffffffffffffull);
  CK(4, B("1.7976931348623157e308") == 0x7fefffffffffffffull && B("1.8e308") == 0x7ff0000000000000ull);
  CK(5, B("0.1") == 0x3fb999999999999aull && B("-0.3") == 0xbfd3333333333333ull);
  CK(6, B("9007199254740993") == 0x4340000000000000ull && B("9007199254740995") == 0x4340000000000002ull);
  CK(7, B("1.00000000000000011102230246251565404236316680908203125") == 0x3ff0000000000000ull &&
        B("1.00000000000000011102230246251565404236316680908203126") == 0x3ff0000000000001ull);
  CK(8, B("0") == 0 && B("-0") == 0x8000000000000000ull && B("1e-400") == 0 && B("6.02214076e23") == 0x44dfe185ca57c517ull);
  char* end = 0;
  const char* text = "  12.5e2xyz";
  double v = std::strtod(text, &end);
  CK(9, v == 1250.0 && end == text + 8);
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r39_pointer_to_array(tally);
    r39_lists_and_casts(tally);
    r39_names(tally);
    r39_overload_address(tally);
    r39_returned_closure(tally);
    r39_classes(tally);
    r39_functions(tally);
    r39_win32_heap(tally);
    r39_lambda_consts_and_member_temps(tally);
    r39_strtod(tally);
    return tally.finish(10);
}
