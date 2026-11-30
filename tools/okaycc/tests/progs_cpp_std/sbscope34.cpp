// Round 34: a structured binding's names go out of scope with the loop or block that declares
// them ([dcl.struct.bind] p1, [basic.scope.block]). A later local of the same name declared at
// the same depth read the old binding ("not lowered", Platform/Steam/NullSteamService.cpp and
// five Net files).
#include <cstdio>
#include <map>
#include <string>

struct S {
    std::map<int, std::string> m{{1, "a"}, {4, "bcd"}};
    int A() {
        int n = 0;
        for (const auto &[id, it] : m) n += id * (int)it.size();
        return n;
    }
    int B() {
        int t = 0;
        for (const auto &[id, rec] : m) t += id;
        int id = 10;
        std::string rec = "xy";
        {
            for (auto &[k, v] : m) t += k + (int)v.size();
        }
        int k = 100;
        return t + id + (int)rec.size() + k;
    }
};

int main() {
    S s;
    int a = s.A();
    int b = s.B();
    auto [x, y] = std::pair<int, int>(3, 4);
    {
        auto [y2, x2] = std::pair<int, int>(x + 1, y + 1);
        x = x2 + y2;
    }
    int x2 = 50;
    std::printf("%d %d %d %d %d\n", a, b, x, y, x2);
    return 0;
}
