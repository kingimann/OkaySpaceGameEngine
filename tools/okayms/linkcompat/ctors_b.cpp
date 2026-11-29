// The second object of the static-constructor test.
#include <cstdio>

struct Counter {
    int v;
    Counter() : v(7) { std::printf("make b\n"); }
};
Counter b;
int from_b() { return b.v; }
