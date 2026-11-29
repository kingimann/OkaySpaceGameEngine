// void N::f() { .. } written in namespace M for a namespace N of M: the member M::N::f defined
// outside its namespace ([namespace.memdef] p2); names in its body are looked up from M::N
// outwards (Input/TouchControls.cpp: namespace okay::TouchControls, defined as
// TouchControls::Sample inside namespace okay, calls InputActions::ClearContributions).
#include <cstdio>
#include <string>
#include <unordered_map>
namespace okay {
struct IA {
    static int n;
    static void Clear() { n = 0; }
    static void Add(int v) { n += v; }
};
int IA::n = 0;
namespace TC {
void Sample(int k);
int Count();
int Twice(int v);
}  // namespace TC
namespace TC {
int Count() { return IA::n; }
}  // namespace TC
}  // namespace okay
namespace okay {
void TC::Sample(int k) {
    IA::Add(5);
    IA::Clear();
    IA::Add(Twice(k));
    std::unordered_map<std::string, int> m{{"a", 1}};
    for (auto& kv : m) IA::Add(kv.second);
}
int TC::Twice(int v) { return v * 2; }
}  // namespace okay
int main() {
    okay::TC::Sample(4);
    std::printf("%d %d\n", okay::IA::n, okay::TC::Count());
    return 0;
}
