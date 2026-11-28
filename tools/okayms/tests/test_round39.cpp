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

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    r39_pointer_to_array(tally);
    r39_lists_and_casts(tally);
    r39_names(tally);
    r39_overload_address(tally);
    r39_returned_closure(tally);
    return tally.finish(5);
}
