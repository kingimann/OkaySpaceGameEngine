// Round 40 (silent wrong code in round 39): it[n++] = t on a std::string array member copied the
// bytes of a temporary string into the element, so the elements shared one buffer and all read
// as the last value ([expr.ass] p1, [over.match.oper] p2: it[n++].operator=(t)).
#include <cstdio>
#include <string>

struct B {
    std::string it[4];
    int n = 0;
    void add(const std::string& t) { it[n++] = t; }
    void addc(const char* t) { it[n++] = t; }
};

int main() {
    B b;
    b.add("two");
    b.add(std::string("x"));
    b.addc("y");
    std::string s = "z";
    b.add(s);
    std::printf("%d [%s] [%s] [%s] [%s]\n", b.n, b.it[0].c_str(), b.it[1].c_str(), b.it[2].c_str(), b.it[3].c_str());
    int i = 0;
    std::string d[3];
    d[i++] = "a";
    d[i++] = "b";
    std::printf("%d [%s] [%s] [%s]\n", i, d[0].c_str(), d[1].c_str(), d[2].c_str());
    return 0;
}
