// A static local std::initializer_list ([dcl.init.list] p5-p6: the backing array has the lifetime
// of the initializer_list object, here static storage duration). Seen in
// JavaScript/JsLibNumber.cpp's SetupDateTimeFormat:
//   static const std::initializer_list<const char*> text = {"long", "short", "narrow"};
// Each call reads the same list; the array must not live in the first caller's stack frame.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

std::initializer_list<int> gList = {4, 5, 6};

// A static object of a class with an initializer-list constructor, from = {..} and {..}.
static int Grow() {
    static std::vector<int> v = {1, 2, 3};
    static const std::vector<std::string> w{"ab", "cd"};
    v.push_back(9);
    return (int)v.size() * 10 + (int)w.size() + (int)w[1].size() * 100;
}

static int Find(const char* w, std::initializer_list<const char*> allowed) {
    int i = 0;
    for (const char* a : allowed) {
        if (std::strcmp(a, w) == 0) return i;
        ++i;
    }
    return -1;
}

static int Depth(int n) {
    // Some stack use between calls, so a list on the stack would be overwritten.
    volatile char pad[256];
    for (int i = 0; i < 256; ++i) pad[i] = (char)(n + i);
    return n <= 0 ? pad[3] : Depth(n - 1) + 1;
}

static int Pick(const char* w) {
    static const std::initializer_list<const char*> text = {"long", "short", "narrow"};
    static const std::initializer_list<int> nums{7, 8, 9, 10};
    int s = 0;
    for (int v : nums) s += v;
    return Find(w, text) * 100 + s + (int)text.size() * 1000 + (int)nums.size() * 10000;
}

struct Holder {
    static int Count() {
        static std::initializer_list<double> ds = {1.5, 2.5};
        double t = 0;
        for (double d : ds) t += d;
        return (int)(t * 10);
    }
};

int main() {
    std::printf("%d\n", Pick("short"));
    Depth(8);
    std::printf("%d\n", Pick("narrow"));
    Depth(3);
    std::printf("%d\n", Pick("x"));
    std::printf("%d %d\n", Holder::Count(), Holder::Count());
    int a = Grow();
    Depth(4);
    int b = Grow();
    int s = 0;
    for (int x : gList) s += x;
    std::printf("%d %d %d %d\n", a, b, s, (int)gList.size());
    return 0;
}
