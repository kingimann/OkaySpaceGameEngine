// A function template parameter pack longer than eight: Log::Warning("..", a, "..", b, ..) with
// ten arguments, forwarded to Emit(tag, args...) ([temp.variadic] p5). The packs are copied up to
// the longest argument list of the file.
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
struct L {
    template <typename... Args> static void W(Args&&... args) { Emit("W", std::forward<Args>(args)...); }
    template <typename... Args> static void Emit(const char* t, Args&&... args) {
        std::ostringstream ss;
        ss << t << ":";
        (ss << ... << args);
        std::printf("%s %d\n", ss.str().c_str(), static_cast<int>(sizeof...(Args)));
    }
};
template <typename... T> static int count(T... v) { return static_cast<int>(sizeof...(v)); }
int main(int argc, char**) {
    bool m = argc > 5;
    std::string a = "A", b = "B", s = "slot";
    L::W("x \"", s, "\" held; the ", m ? "older-format" : "earlier", " one (\"", m ? a : b, "\") is \"", s, "\"");
    L::W(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12);
    std::printf("%d\n", count(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17));
    return 0;
}
