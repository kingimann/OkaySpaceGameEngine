#include "diag.hpp"
#include "lower.hpp"
#include "harness.hpp"

#include <string>

static int gOk = 0;

static void checkIr(const char* name, const std::string& src, const std::string& want) {
    okaycc::Diagnostics d;
    std::string got = okaycc::irText(src, d);
    bool ok = true;
    if (!d.ok()) {
        std::fprintf(stderr, "FAIL %s error\n%s", name, d.format().c_str());
        ok = false;
    }
    if (got != want) {
        std::fprintf(stderr, "FAIL %s\n--- got ---\n%s--- want ---\n%s", name, got.c_str(), want.c_str());
        ok = false;
    }
    if (ok) ++gOk;
    else ++okaycc_test::gFail;
}

int main() {
    checkIr("fold", "int main(){return 40+2;}\n",
            "func main\n"
            "entry:\n"
            "  ret 42\n");

    checkIr("fact",
            "int fact(int n) {\n"
            "  int r;\n"
            "  r = 1;\n"
            "  while (n > 1) {\n"
            "    r = r * n;\n"
            "    n = n - 1;\n"
            "  }\n"
            "  return r;\n"
            "}\n"
            "int main() {\n"
            "  return fact(5);\n"
            "}\n",
            // The optimizer (OkayCodegen opt/, design note sections 25 and 32) rotates the loop (its test copied to the
            // bottom, so a turn runs one branch), writes the product straight into r ("t = r * n; r = t" coalesced:
            // the narrowing copy to int is gone, the return reads only the low 4 bytes), and inlines the small fact
            // into main, where the first test (5 > 1) is decided. n's narrowing copy stays: the compare reads all of n.
            "func fact\n"
            "entry:\n"
            "  mov v1, 1\n"
            "  cgt v2, v0, 1\n"
            "  br v2, while0_body, while0_end\n"
            "while0_body:\n"
            "  mul v1, v1, v0\n"
            "  sub v4, v0, 1\n"
            "  mov v0, v4\n"
            "  cgt v5, v0, 1\n"
            "  br v5, while0_body, while0_end\n"
            "while0_end:\n"
            "  ret v1\n"
            // main: fact is small enough to inline (opt/inline.cpp), its blocks renamed inl0.*
            "func main\n"
            "entry:\n"
            "  mov v1, 5\n"
            "  mov v2, 1\n"
            "inl0.while0_body:\n"
            "  mul v2, v2, v1\n"
            "  sub v5, v1, 1\n"
            "  mov v1, v5\n"
            "  cgt v6, v1, 1\n"
            "  br v6, inl0.while0_body, inl0.while0_end\n"
            "inl0.while0_end:\n"
            "  ret v2\n");

    checkIr("dead",
            "int main(){int x; int y; x=1; y=2; return y;}\n",
            "func main\n"
            "entry:\n"
            "  ret 2\n");
    checkIr("propagate",
            "int main(){int x; x=20+3; x=x+19; return x;}\n",
            "func main\n"
            "entry:\n"
            "  ret 42\n");
    checkIr("copy",
            "int id(int x){int a; a=x; return a;}\n",
            "func id\n"
            "entry:\n"
            "  ret v0\n");
    checkIr("join",
            "int both(int x){int a; if (x) a=7; else a=7; return a;}\n",
            // both arms set the same constant, so the branch is gone (opt/cfg.cpp joins the empty arms)
            "func both\n"
            "entry:\n"
            "  ret 7\n");

    checkIr("pointer", "int main(){int x; int *p; x=7; p=&x; *p=9; return x;}\n",
            "func main\n"
            "entry:\n"
            "  lea v2, v0\n"
            "  store v2, 7, 4\n"
            "  lea v3, v0\n"
            "  store v3, 9, 4\n"
            "  lea v4, v0\n"
            "  load v5, v4, 4\n"
            "  ret v5\n");

    okaycc_test::gPass += gOk;
    std::printf("ir: %d passed, %d failed\n", okaycc_test::gPass, okaycc_test::gFail);
    return okaycc_test::gFail == 0 ? 0 : 1;
}
