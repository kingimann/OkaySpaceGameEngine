// Round 42: the implicit move constructor ([class.copy.ctor] p8) of a class with class members and
// no copy or move operation or destructor of its own: T(std::move(x)) moves each member. Round 41
// made only the copy constructor, so the source kept its vector (and std::deque<Node> of a Node
// holding a vector of std::unique_ptr could not grow).
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <vector>
struct Node {
    std::string name;
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> children;
};
struct Plain { std::string s; std::vector<int> v; };
int main() {
    std::deque<Node> synth;
    for (int i = 0; i < 20; ++i) {
        synth.emplace_back();
        synth.back().name = "n" + std::to_string(i);
        synth.back().children.push_back(std::make_unique<Node>());
    }
    Plain a{"hello", {1, 2, 3}};
    Plain b = std::move(a);
    Plain c = b;
    std::printf("%d %s %d %s %d %d %d\n", (int)synth.size(), synth[19].name.c_str(), (int)synth[5].children.size(),
                b.s.c_str(), (int)b.v.size(), (int)c.v.size(), (int)a.v.size());
    return 0;
}
