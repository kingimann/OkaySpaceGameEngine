// new and delete: malloc then the constructor, the destructor then free, a null pointer does
// nothing, and a virtual destructor reached through the scalar deleting destructor in the table.
// Each program is also built by MinGW g++ under Wine and the exit codes must match.
// Written from ISO/IEC 14882 [expr.new], [expr.delete] and the public MSVC decoration description.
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
    okayms_test::run_both_plain(tally, "new", "/tmp/okayms-new", name, source, want, object_out);
}

}  // namespace

static void test_newdel(Tally& tally) {
    std::printf("test_newdel\n");
    run_both(tally, "newdel",
             "#ifdef __GNUC__\n"
             "#include <stdlib.h>\n"
             "#else\n"
             "char pool[2048];\n"
             "int used;\n"
             "void *malloc(unsigned int n) { char *p; p = pool + used; used = used + ((n + 15) / 16) * 16; return (void *)p; }\n"
             "void free(void *p) { }\n"
             "#endif\n"
             "\n"
             "int g;\n"
             "struct N { int v; N(int a) : v(a) { g = g + a; } ~N() { g = g * 2; } };\n"
             "int entry(void) {\n"
             "  N *p = new N(5);\n"
             "  N *q = new N(7);\n"
             "  int r = p->v + q->v;\n"
             "  delete p;\n"
             "  delete q;\n"
             "  int *z = new int;\n"
             "  *z = 3;\n"
             "  r = r + *z;\n"
             "  delete z;\n"
             "  N *none = 0;\n"
             "  delete none;\n"
             "  return r + g;\n"
             "}\n",
             63);
}

static void test_vdel(Tally& tally) {
    std::printf("test_vdel\n");
    run_both(tally, "vdel",
             "#ifdef __GNUC__\n"
             "#include <stdlib.h>\n"
             "#else\n"
             "char pool[2048];\n"
             "int used;\n"
             "void *malloc(unsigned int n) { char *p; p = pool + used; used = used + ((n + 15) / 16) * 16; return (void *)p; }\n"
             "void free(void *p) { }\n"
             "#endif\n"
             "\n"
             "int g;\n"
             "struct B {\n"
             "  int b;\n"
             "  B(int x) : b(x) { g = g + 1; }\n"
             "  virtual ~B() { g = g + 10; }\n"
             "  virtual int f() { return 1; }\n"
             "};\n"
             "struct D : B {\n"
             "  D() : B(2) { g = g + 100; }\n"
             "  ~D() { g = g + 1000; }\n"
             "  int f() { return 5; }\n"
             "};\n"
             "int entry(void) {\n"
             "  B *p = new D();\n"
             "  int r = p->f();\n"
             "  delete p;\n"
             "  {\n"
             "    D local;\n"
             "    r = r + local.f();\n"
             "  }\n"
             "  return (g + r) % 256;\n"
             "}\n",
             184);
}

int main() {
    Tally tally;
    test_newdel(tally);
    test_vdel(tally);
    return tally.finish(2);
}
