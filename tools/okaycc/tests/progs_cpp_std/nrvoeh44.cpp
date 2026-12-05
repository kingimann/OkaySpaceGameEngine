// return x; of a local object in a file with exceptions on: x itself is the result (copy elision,
// [class.copy.elision] p1.1, which g++ does), so its destructor runs once, in the caller. Round 43
// made a copy and destroyed x when the file had a try, a throw or <exception>: one destruction
// more than g++. Its unwinding record must still be popped (an exception after the return
// destroys the right objects). Round 44.
#include <cstdio>
#include <exception>
struct T {
    int k;
    explicit T(int v) : k(v) { std::printf("make %d\n", k); }
    ~T() { std::printf("drop %d\n", k); }
};
T f(bool fail) {
    T a(1);
    T b(2);
    if (fail) throw 5;
    return b;
}
T g() {
    T r(7);
    try {
        T inner(8);
        throw 1;
    } catch (int) {
        std::printf("inner caught\n");
    }
    return r;
}
int main() {
    {
        T x = f(false);
        std::printf("got %d\n", x.k);
    }
    try {
        T y = f(true);
        std::printf("not here %d\n", y.k);
    } catch (int e) {
        std::printf("caught %d\n", e);
    }
    {
        T z = g();
        std::printf("g %d\n", z.k);
    }
    try {
        T w = f(false);
        T v(3);
        throw 3;
    } catch (int e) {
        std::printf("c %d\n", e);
    }
    return 0;
}
