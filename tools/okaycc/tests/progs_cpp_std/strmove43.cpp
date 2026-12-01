// A moved-from std::string is empty, as libstdc++ leaves it ([string.cons] p2: valid, value unspecified), and the moved-to
// string has the characters; then the moved-from one is used again. Round 43 (okay-cc's string had no move members, so a
// move was a copy and the source kept its characters).
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

static std::string make(int n) { return std::string(n, 'x'); }

int main() {
    std::string a = "hello world, a string longer than fifteen characters";
    std::string b = std::move(a);
    std::printf("[%s] %zu [%s]\n", a.c_str(), a.size(), b.c_str());
    std::string c = "short";
    std::string d = std::move(c);
    std::printf("[%s] %zu [%s] %d\n", c.c_str(), c.size(), d.c_str(), (int)c.empty());
    c = "again";
    c += "!";
    std::printf("[%s]\n", c.c_str());
    std::string e;
    e = std::move(d);
    std::printf("[%s] [%s] %zu\n", e.c_str(), d.c_str(), d.size());
    std::vector<std::string> v;
    std::string f = "one";
    v.push_back(std::move(f));
    v.push_back(make(3));
    std::printf("%zu [%s] [%s] [%s]\n", v.size(), v[0].c_str(), v[1].c_str(), f.c_str());
    std::string g = make(20);
    std::printf("%zu\n", g.size());
    std::swap(e, g);
    std::printf("[%s] [%s]\n", e.c_str(), g.c_str());
    return 0;
}
