// Assignment to a class: *out++ = c through an output iterator's operator* and operator=(char), and x = y of the
// same class beside that operator= (the implicit copy assignment, [class.copy.assign] p2, [over.match.oper]).
#include <cstdio>
template <typename C>
struct It {
    int n;
    It(int *p) : n(0) { (void)p; }
    It<C> &operator=(C c) { n += c; return *this; }
    It<C> &operator*() { return *this; }
    It<C> &operator++(int) { return *this; }
};
struct J {
    int n;
    J &operator=(char c) { n += c; return *this; }
};
It<char> f(It<char> o) { *o++ = 2; return o; }
int main() {
    It<char> a(nullptr);
    a = 'a';
    *a++ = 3;
    J j{0};
    j = 'b';
    It<char> b = f(a);
    a = f(a);
    std::printf("%d %d %d\n", a.n, j.n, b.n);
}
