// Class and namespace gaps found by compiling engine headers: default member initializers
// (`float x = 0.25f;`), several members in one declaration (`float x, y;`), volatile, const after a
// '*', a call to a function of the enclosing namespace by its bare name, and an unsized array of
// constant pointers. Each program is also built by MinGW g++ and run under Wine; the exit codes must
// match. Written from ISO/IEC 14882 [class.mem], [dcl.init.aggr], [dcl.type.cv], [basic.lookup.unqual].

#include "check.hpp"
#include "plain_run.hpp"
#include "okayms/coff.hpp"
#include "okayms/compile.hpp"
#include "okayms/link.hpp"

#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using okayms_test::Tally;

// Builds `source` with okay-cl's compiler and runs it. Returns the exit code
// or -1. When MinGW g++ exists the same source (plus a main that calls entry)
// is built and run too; the two codes must match and equal `want`.
void run_both(Tally& tally, const std::string& name, const std::string& source, int want,
              okayms::ObjectFile* object_out = nullptr) {
    okayms_test::run_both_plain(tally, "members", "/tmp/okayms-members", name, source, want, object_out);
}

}  // namespace


int main() {
    Tally tally;
    std::printf("test_members\n");
    run_both(tally, "members",
             "namespace app {\n"
             "struct Box { float x = 1.5f, y = 2.0f; int n = 3; bool on = true; int plain; };\n"
             "inline int rank(int v) { return v * 2; }\n"
             "inline int twice(int v) { return rank(v) + rank(v); }\n"
             "struct Quad { float a, b, c, d; };\n"
             "const char* const kNames[] = {\"ab\", \"cde\"};\n"
             "}\n"
             "int entry(void) {\n"
             "  app::Box b;\n"
             "  app::Quad q; q.a = 1.0f; q.d = 4.0f;\n"
             "  volatile int v = 2;\n"
             "  int* const p = &b.n;\n"
             "  return (int)(b.x * 2.0f) + (int)b.y + b.n + b.on + app::twice(3) + (int)q.d + v + *p + app::kNames[1][1] - 100;\n"
             "}\n",
             30);
    // A user constructor runs the default initializers of the members it does not name.
    run_both(tally, "ctor_defaults",
             "struct P { int a = 5; int b = 6; int c; P() : b(7) { c = 1; } };\n"
             "struct Q { int k = 4; };\n"
             "int entry(void) { P p; Q q; Q arr[2]; return p.a + p.b * 10 + p.c * 100 + q.k * 1000 % 256 + arr[1].k; }\n",
             (5 + 70 + 100 + (4000 % 256) + 4) % 256);
    // Reading a float member goes to xmm0 (it used to load the bits into eax and leave xmm0 as it was).
    run_both(tally, "float_member",
             "struct V { float x; float y; };\n"
             "int entry(void) { V v; v.x = 1.5f; v.y = 7.0f; float u = v.x; V* pv = &v; return (int)(u * 4.0f) + (int)v.y + (int)(pv->x * 2.0f); }\n",
             16);
    // A cast of a constant is a constant: usable in a global initializer and an array length.
    run_both(tally, "constcast",
             "int arr[5];\n"
             "int count = (int)(sizeof(arr) / sizeof(arr[0]));\n"
             "int big[(unsigned char)258 + 1];\n"
             "namespace util { template <typename T> T pick(T a, T b) { return a < b ? b : a; } }\n"
             "int entry(void) { return count + (unsigned char)300 + (char)-1 + (int)sizeof(big) / 4 + (bool)7 + util::pick(3, 9); }\n",
             5 + 44 - 1 + 3 + 1 + 9);
    return tally.finish(1);
}
