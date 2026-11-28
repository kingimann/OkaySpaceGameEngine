// Round 34: temporaries made by a for loop's step live for one step ([class.temporary] p4,
// [stmt.for] p1): for (..; ..; ++i, d = d.parent_path()) in Core/BuildPipeline.cpp gave
// "undeclared identifier" for the hidden temporary. Each one is destroyed after its step, also
// when the body ends with continue.
#include <cstdio>
#include <string>
#include <vector>

static int drops = 0;
struct Path {
    std::string s;
    Path(std::string x) : s(std::move(x)) {}
    Path(const Path &o) : s(o.s) {}
    Path &operator=(const Path &o) {
        s = o.s;
        return *this;
    }
    ~Path() { ++drops; }
    Path parent() const { return Path(s.size() > 1 ? s.substr(0, s.size() - 1) : std::string()); }
    bool empty() const { return s.empty(); }
};

int main() {
    std::vector<std::string> dirs;
    {
        Path d("abcd");
        for (int i = 0; i < 3 && !d.empty(); ++i, d = d.parent()) dirs.push_back(d.s);
        std::printf("after first %d\n", drops);
        for (std::string t = "wxyz"; !t.empty(); t = t.substr(1)) {
            if (t.size() == 3) continue;
            dirs.push_back(t);
        }
        int n = 0;
        for (Path p("pqr"); !p.empty(); p = p.parent()) {
            if (++n == 2) continue;
            if (n == 3) break;
            dirs.push_back(p.s);
        }
    }
    for (auto &x : dirs) std::printf("%s ", x.c_str());
    std::printf("%d\n", drops);
    return 0;
}
