// Round 42: a temporary made with several arguments at the start of an expression statement
// (std::ofstream(path, mode) << text;) is an expression, not a declaration ([stmt.ambig] p1,
// [dcl.ambig.res] p1). Round 41 read it as a declaration and stopped with "expected ')'".
#include <fstream>
#include <string>
#include <cstdio>
#include <vector>
struct P { int a; P(int x, int y) : a(x + y) {} int get() const { return a; } };
int main() {
    std::string name = "tmpstmt42.txt";
    std::ofstream(name, std::ios::binary) << "hello " << 42;
    { std::ofstream(name, std::ios::app) << "!"; }
    std::ifstream in(name);
    std::string s;
    std::getline(in, s);
    std::printf("%s\n", s.c_str());
    int v = P(1, 2).get();
    P(3, 4).get();
    std::printf("%d\n", v);
    std::remove(name.c_str());
    return 0;
}
