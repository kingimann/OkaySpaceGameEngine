// Round 40: x[i++] = v, p->m[f()] = v and *q++ = v on objects of a class with its own operator=:
// the operator is called on that element, and the subscript is read once ([expr.ass] p1,
// [over.match.oper] p2). Round 39 copied the bytes of a temporary std::string into the element
// (the elements shared one buffer) and refused the user class.
#include <cstdio>
#include <string>

struct S {
    int v = 0;
    S& operator=(const char* p) { v = p[0]; return *this; }
    S& operator=(int x) { v = x; return *this; }
};
struct Box {
    std::string it[4];
    S s[3];
    int n = 0;
    void add(const std::string& t) { it[n++] = t; }
    void addc(const char* t) { it[n++] = t; }
};
static int calls = 0;
static int next() { return calls++; }

int main() {
    Box b;
    b.add("two");
    b.add(std::string("x"));
    b.addc("y");
    std::string z = "z";
    b.add(z);
    std::printf("%d [%s] [%s] [%s] [%s]\n", b.n, b.it[0].c_str(), b.it[1].c_str(), b.it[2].c_str(), b.it[3].c_str());
    Box* p = &b;
    p->s[next()] = "a";
    p->s[next()] = 66;
    std::printf("%d %d %d %d\n", calls, b.s[0].v, b.s[1].v, b.s[2].v);
    std::string arr[3];
    std::string* q = arr;
    *q++ = "first";
    *q++ = "second";
    std::printf("%s %s [%s] %d\n", arr[0].c_str(), arr[1].c_str(), arr[2].c_str(), (int)(q - arr));
    int i = 0;
    S e[3];
    e[i++] = 5;
    e[i++] = "Q";
    std::printf("%d %d %d %d\n", i, e[0].v, e[1].v, e[2].v);
    return 0;
}
