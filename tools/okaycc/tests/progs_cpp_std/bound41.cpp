// An array length that names a static constant of another class of the same namespace
// (PlayerState players[Input::kMaxGamepads]; in okay::InputActions::Action): Input is looked up from
// the enclosing namespaces ([basic.lookup.qual] p1). Round 40 took the length as 0 inside a class of
// a namespace, so the class was 128 bytes shorter than in g++ and than in a file that read it
// right; the elements written past its end overwrote the next object (a crash in
// std::string::operator= in InputActions.cpp's ViewList).
#include <cstdio>
#include <string>
#include <vector>

namespace ns {
class Input {
public:
    static constexpr int kMax = 8;
    static const int kSmall = 3;
};
struct A1 {
    int raw[Input::kMax];
    std::string tail;
};
class Acts {
public:
    struct Action {
        std::string name;
        struct PS { float a = 0, b = 0; };
        PS players[Input::kMax];
        char tag[Input::kSmall + 1];
        std::string context;
    };
};
}  // namespace ns

int main() {
    // (less the strings, whose size is the library's own)
    std::printf("%d %d\n", (int)(sizeof(ns::A1) - sizeof(std::string)), (int)(sizeof(ns::Acts::Action) - 2 * sizeof(std::string)));
    std::vector<ns::Acts::Action> list(3);
    for (int i = 0; i < 3; ++i) {
        auto& a = list[i];
        a.name = "action " + std::to_string(i) + ", a name long enough for the heap";
        for (int p = 0; p < ns::Input::kMax; ++p) a.players[p].b = (float)(i * 10 + p);
        a.tag[0] = 'x';
        a.tag[3] = 0;
        a.context = "ctx";
    }
    ns::A1 one;
    for (int k = 0; k < ns::Input::kMax; ++k) one.raw[k] = k;
    one.tail = "tail";
    std::printf("%s %.0f %s | %d %s\n", list[2].name.c_str(), list[2].players[7].b, list[1].context.c_str(), one.raw[7], one.tail.c_str());
    return 0;
}
