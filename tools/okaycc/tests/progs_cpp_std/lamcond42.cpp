// Round 42: c ? "text" : std::string(..) (one branch converted to the class by its constructor,
// [expr.cond] p4) inside a lambda given as a call's argument. The lambda's body is checked once,
// in the probe of the call, and round 41 skipped the conversion there: the string object got the
// characters' bytes and the program crashed (test_browser_script's JoinImpl).
#include <cstdio>
#include <string>
using Fn = int (*)(int);
static int Use(Fn f, int x) { return f(x); }
static int Size(const std::string &sep) { return (int)sep.size(); }
struct P { std::string name; };
static P MakeP(int n) { return P{std::string(n, 'p')}; }
int main() {
    int r1 = Use([](int k) { std::string sep = k == 0 ? "," : std::string(3, 'z'); return Size(sep); }, 0);
    int r2 = Use([](int k) { std::string sep = k == 0 ? "," : std::string(3, 'z'); return Size(sep); }, 1);
    int r3 = Use([](int k) { return Size(k == 0 ? ";;" : std::string(3, 'z')); }, 0);
    int r4 = Use([](int k) { return (int)MakeP(k + 2).name.size(); }, 1);
    std::u16string w = u"";
    int r5 = Use([](int k) { std::u16string s = k ? u"ab" : std::u16string(5, u'q'); return (int)s.size(); }, 1);
    std::printf("%d %d %d %d %d %d\n", r1, r2, r3, r4, r5, (int)w.size());
    return 0;
}
