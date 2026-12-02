// A member array of a class type with a default member initializer (std::string names[3] = {..}):
// each element is built from its value, the rest default-constructed ([dcl.init.aggr] p4-p5,
// [class.base.init] p9). Round 40 assigned them with operator= before they were built (a crash on
// stack garbage: tests/pmxlws_fixtures.hpp's PmxOpts).
#include <cstdio>
#include <string>
struct Opts {
    int v = 2;
    std::string tex = "tex";
    std::string names[3] = {"root, long enough for the heap", "child", "extra"};
    std::string more[4] = {"one"};
    long long par[3] = {-1, 0, 1};
};
static void Dirty() { volatile char b[2048]; for (int i = 0; i < 2048; ++i) b[i] = (char)0x5a; }
static int Use() {
    Opts o;
    o = Opts();
    o.names[1] += "!";
    std::printf("%s %s %s %lld [%s|%s]\n", o.names[0].c_str(), o.names[1].c_str(), o.names[2].c_str(), o.par[0],
                o.more[0].c_str(), o.more[3].c_str());
    return 0;
}
int main() { Dirty(); return Use(); }
