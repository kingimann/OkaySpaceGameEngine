// In an instance of a static member function template, a member of the class hides a class of
// the same name declared later in the namespace ([class.member.lookup], [basic.lookup.unqual]
// p8): Log::Emit's Stamp() calls Log::Stamp, not a temporary of okay::Stamp
// (Core/Log.hpp, Scene/SceneLocalization.cpp).
#include <cstdio>
#include <string>
namespace okay {
struct Log {
    static std::string Stamp() { return "[t]"; }
    template <typename T> static void Emit(T v) {
        std::string line;
        line += Stamp();
        std::printf("%s%d\n", line.c_str(), v);
    }
    static void Plain() {
        std::string s = Stamp();
        std::printf("%s\n", s.c_str());
    }
};
struct Stamp {
    int k = 3;
};
static void use() {
    Stamp s;
    Log::Emit(s.k);
    Log::Plain();
}
}  // namespace okay
int main() {
    okay::use();
    return 0;
}
