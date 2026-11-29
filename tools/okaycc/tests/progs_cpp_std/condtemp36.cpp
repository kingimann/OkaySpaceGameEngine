// A class temporary T(args) as a condition converts by its conversion function ([conv] p4, [stmt.pre]
// p4): if (std::ofstream(path, mode)) .. (Core/ThumbnailCache.cpp); it is built once and destroyed
// at the end of the condition.
#include <cstdio>
#include <fstream>
#include <string>
struct R {
    int id;
    static int live;
    explicit R(int i) : id(i) { ++live; std::printf("ctor %d\n", id); }
    R(const R& o) : id(o.id + 100) { ++live; std::printf("copy %d\n", id); }
    ~R() { --live; std::printf("dtor %d\n", id); }
    explicit operator bool() const { return id > 1; }
};
int R::live = 0;
int main() {
    if (R(1)) std::printf("yes1\n"); else std::printf("no1\n");
    if (R(2)) std::printf("yes2\n");
    while (R(3)) { std::printf("loop\n"); break; }
    bool b = !R(0);
    std::printf("%d %d\n", (int)b, R::live);
    const std::string p = "/tmp/okaycc_condtemp36.txt";
    if (std::ofstream(p, std::ios::binary | std::ios::trunc)) std::printf("made\n");
    if (std::ifstream("/nonexistent/okaycc36")) std::printf("bad\n");
    else std::printf("none\n");
    std::remove(p.c_str());
    return 0;
}
