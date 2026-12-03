// okay-cc's code generation, through OkayCodegen: programs compiled to our own executables and run
// (tests/run.hpp), and the listing (okay-cc --asm, OkayCodegen x64/listing.hpp) checked for what the
// instruction selection chose: registers from the allocator, symbol names, vtables. Until stage 1 of
// docs/scripting/okayscript_systems_design.md this test assembled okay-cc's second x86-64 generator
// (codegen.cpp, AT&T text) with gcc; that generator is gone. The programs that test_elf runs as well
// were dropped here, and so was the loop over tests/progs (test_elf and test_diff run every one).
#include "compile.hpp"
#include "diag.hpp"
#include "harness.hpp"
#include "ir/ir.hpp"
#include "run.hpp"

#include <string>

static int gOk = 0;

// The program's exit code (run as our own executable), and its listing in *listingOut.
static int runWithListing(const std::string& src, std::string* listingOut) {
    if (listingOut) {
        okaycc::Diagnostics d;
        *listingOut = okaycc::compileToListing(src, d);
        if (!d.ok()) std::fprintf(stderr, "no listing\n%s", d.format().c_str());
    }
    return okaycc_test::runExit(src);
}

static void expectExit(const char* name, const std::string& src, int want) {
    std::string listing;
    int got = runWithListing(src, &listing);
    if (got != want) {
        std::fprintf(stderr, "FAIL %s exit %d want %d\n%s\n", name, got, want, listing.c_str());
        ++okaycc_test::gFail;
    } else {
        ++gOk;
    }
}

int main() {
    expectExit("global inc",
               "int g; void inc(){g=g+1;} int main(){g=10; inc(); inc(); return g;}\n", 12);
    expectExit("string 1", "int main(){char *s; s=\"hi\"; return s[1];}\n", 105);
    expectExit("ptr arith",
               "int main(){int a[3]; int *p; a[0]=10; a[1]=20; p=&a[0]; p=p+1; return *p;}\n", 20);
    expectExit("arrow",
               "struct P { int x; int y; };\n"
               "int main(){struct P p; struct P *q; p.x=4; p.y=1; q=&p; return q->x+q->y;}\n",
               5);
    expectExit("nested",
               "struct P { int x; int y; };\n"
               "struct Q { struct P p; int z; };\n"
               "int main(){struct Q q; q.p.x=8; q.p.y=1; q.z=2; return q.p.x-q.p.y+q.z;}\n",
               9);
    expectExit("struct global",
               "struct P { int x; }; struct P g; int main(){g.x=6; return g.x;}\n", 6);
    expectExit("struct char",
               "struct C { char a; char b; };\n"
               "int main(){struct C c; c.a=65; c.b=66; return c.a+c.b;}\n",
               131);

    {
        std::string as;
        int got = runWithListing("int add(int a, int b){return a+b;} int main(){return add(20, 22);}\n", &as);
        // A value the allocator homed in a register is computed there (OkayCodegen x64/select.cpp works on homes).
        bool reg = false;
        for (const char* r : {"rbx", "r12", "r13", "r14", "r15", "rsi", "rdi", "r8", "r9", "r10", "r11"})
            if (as.find(std::string("add ") + r + ", ") != std::string::npos) reg = true;
        if (got != 42 || !reg) {
            std::fprintf(stderr, "FAIL regalloc exit %d\n%s\n", got, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "int hot(int n) {\n"
            "  int a; int b; int c; int d; int i;\n"
            "  a = 1; b = 2; c = 3; d = 4; i = 0;\n"
            "  while (i < n) {\n"
            "    a = a + b;\n"
            "    b = b + c;\n"
            "    c = c + d;\n"
            "    d = d + i;\n"
            "    i = i + 1;\n"
            "  }\n"
            "  return a + b + c + d;\n"
            "}\n"
            "int main() { return hot(4); }\n";
        auto stackIn = [](const std::string& as) {
            // the loop: its body to its end (the test is rotated to the bottom of the body, opt/cfg.cpp)
            std::string begin = "hot_while0_body:";
            std::string end = "hot_while0_end:";
            auto i = as.find(begin);
            auto j = i == std::string::npos ? std::string::npos : as.find(end, i);
            if (i == std::string::npos || j == std::string::npos) return -1;
            int n = 0;
            for (std::size_t p = i; p < j; ) {
                p = as.find("[rbp", p);  // a stack slot the loop touches
                if (p == std::string::npos || p >= j) break;
                ++n;
                p += 4;
            }
            return n;
        };
        okaycodegen::setAllocateRegisters(false);
        okaycc::Diagnostics offD;
        std::string off = okaycc::compileToListing(src, offD);
        okaycodegen::setAllocateRegisters(true);
        okaycc::Diagnostics onD;
        std::string on = okaycc::compileToListing(src, onD);
        int offN = stackIn(off);
        int onN = stackIn(on);
        int got = runWithListing(src, nullptr);
        if (!offD.ok() || !onD.ok() || offN < 0 || onN < 0 || !(onN < offN) || got != 115) {
            std::fprintf(stderr, "FAIL hot loop stack %d -> %d exit %d\n", offN, onN, got);
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "namespace N {\n"
            "  int x;\n"
            "  int add(int a) { return a + x; }\n"
            "}\n"
            "int main() { N::x = 3; return N::add(4); }\n";
        std::string as;
        int got = runWithListing(src, &as);
        if (got != 7 || as.find("_ZN1N3addEi") == std::string::npos || as.find("_ZN1N1xE") == std::string::npos) {
            std::fprintf(stderr, "FAIL namespace exit %d\n%s\n", got, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "int main() {\n"
            "  int x;\n"
            "  x = 1;\n"
            "  int &r = x;\n"
            "  r = 4;\n"
            "  return x;\n"
            "}\n";
        int got = runWithListing(src, nullptr);
        if (got != 4) {
            std::fprintf(stderr, "FAIL reference exit %d\n", got);
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "struct S {\n"
            "  int x;\n"
            "  int get() { return x; }\n"
            "  int add(int a) { return x + a; }\n"
            "};\n"
            "int main() {\n"
            "  struct S s;\n"
            "  s.x = 10;\n"
            "  if (s.get() != 10) return 1;\n"
            "  if (s.add(7) != 17) return 2;\n"
            "  return 0;\n"
            "}\n";
        std::string as;
        int got = runWithListing(src, &as);
        if (got != 0 || as.find("_ZN1S3getEv") == std::string::npos || as.find("_ZN1S3addEi") == std::string::npos) {
            std::fprintf(stderr, "FAIL method exit %d\n%s\n", got, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "int total;\n"
            "class Foo {\n"
            "public:\n"
            "  int v;\n"
            "  Foo(int a) : v(a) { total = total + a; }\n"
            "  ~Foo() { total = total * 2; }\n"
            "};\n"
            "int main() {\n"
            "  {\n"
            "    Foo f(3);\n"
            "    if (f.v != 3) return 1;\n"
            "  }\n"
            "  return total;\n"
            "}\n";
        std::string as;
        int got = runWithListing(src, &as);
        if (got != 6 || as.find("_ZN3FooC1Ei") == std::string::npos || as.find("_ZN3FooD1Ev") == std::string::npos) {
            std::fprintf(stderr, "FAIL class ctor/dtor exit %d\n%s\n", got, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "class Animal {\n"
            "public:\n"
            "  virtual int legs() { return 0; }\n"
            "  virtual int ears() { return 2; }\n"
            "};\n"
            "class Dog : public Animal {\n"
            "public:\n"
            "  int legs() { return 4; }\n"
            "};\n"
            "int ask(Animal *a) { return a->legs() * 10 + a->ears(); }\n"
            "int main() {\n"
            "  Dog d;\n"
            "  Animal a;\n"
            "  if (ask(&a) != 2) return 1;\n"
            "  return ask(&d);\n"
            "}\n";
        std::string as;
        int got = runWithListing(src, &as);
        // The vtable is _ZTV<class>: offset-to-top, type info (we write 0), then the slots in order.
        bool table = as.find("_ZTV3Dog:") != std::string::npos && as.find("_ZTV6Animal:") != std::string::npos &&
                     as.find(".quad _ZN3Dog4legsEv") != std::string::npos &&
                     as.find(".quad _ZN6Animal4earsEv") != std::string::npos;
        if (got != 42 || !table) {
            std::fprintf(stderr, "FAIL virtual call exit %d table %d\n%s\n", got, table ? 1 : 0, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "template <typename T> T twice(T a) { return a + a; }\n"
            "template <typename T, int N> struct Box {\n"
            "  T v;\n"
            "  Box(T x) : v(x) {}\n"
            "  T get() { return v + N; }\n"
            "};\n"
            "int main() {\n"
            "  Box<int, 3> b(4);\n"
            "  Box<long, 5> c(1);\n"
            "  return twice(b.get()) + twice<int>(1) + (int)c.get();\n"
            "}\n";
        std::string as;
        int got = runWithListing(src, &as);
        // Itanium names: Box<int, 3> is 3BoxIiLi3EE, a function template instance is _Z5twiceIiEi.
        bool names = as.find("_ZN3BoxIiLi3EE3getEv") != std::string::npos &&
                     as.find("_ZN3BoxIlLi5EEC1El") != std::string::npos &&
                     as.find("_Z5twiceIiEi") != std::string::npos;
        if (got != 22 || !names) {
            std::fprintf(stderr, "FAIL templates exit %d names %d\n%s\n", got, names ? 1 : 0, as.c_str());
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "int main() {\n"
            "  bool b;\n"
            "  int *p;\n"
            "  b = 1;\n"
            "  p = nullptr;\n"
            "  if (!b) return 1;\n"
            "  if (p) return 2;\n"
            "  return 0;\n"
            "}\n";
        int got = runWithListing(src, nullptr);
        if (got != 0) {
            std::fprintf(stderr, "FAIL bool exit %d\n", got);
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "bool id(bool x) { return x; }\n"
            "int main() {\n"
            "  bool a;\n"
            "  bool b;\n"
            "  bool c;\n"
            "  bool d;\n"
            "  int n;\n"
            "  int *p;\n"
            "  a = 2;\n"
            "  b = 0;\n"
            "  c = (bool)5;\n"
            "  d = id(7);\n"
            "  n = 3;\n"
            "  p = 0;\n"
            "  if (a != 1) return 1;\n"
            "  if (b != 0) return 2;\n"
            "  if (c != 1) return 3;\n"
            "  if (d != 1) return 4;\n"
            "  if ((bool)p != 0) return 5;\n"
            "  p = &n;\n"
            "  if ((bool)p != 1) return 6;\n"
            "  return 0;\n"
            "}\n";
        int got = runWithListing(src, nullptr);
        if (got != 0) {
            std::fprintf(stderr, "FAIL bool norm exit %d\n", got);
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }
    {
        const char* src =
            "char *malloc(int n);\n"
            "void free(char *p);\n"
            "int main() {\n"
            "  int *p;\n"
            "  int v;\n"
            "  p = new int;\n"
            "  *p = 5;\n"
            "  v = *p;\n"
            "  delete p;\n"
            "  return v;\n"
            "}\n";
        int got = runWithListing(src, nullptr);
        if (got != 5) {
            std::fprintf(stderr, "FAIL new exit %d\n", got);
            ++okaycc_test::gFail;
        } else {
            ++gOk;
        }
    }

    okaycc_test::gPass += gOk;
    std::printf("codegen: %d passed, %d failed\n", okaycc_test::gPass, okaycc_test::gFail);
    return okaycc_test::gFail == 0 ? 0 : 1;
}
