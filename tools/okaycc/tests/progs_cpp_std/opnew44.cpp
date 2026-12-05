// A program that replaces the global operator new and delete ([replacement.functions], [new.delete]):
// new- and delete-expressions, std::vector, std::map, std::unique_ptr and explicit calls go to its
// functions. okay-cc's new called malloc directly and could not read "operator new" as a name.
// Round 44.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <new>
#include <vector>
static long g_live = 0, g_count = 0, g_frees = 0;
static void *take(std::size_t n) {
    ++g_count;
    g_live += (long)n;
    void *p = std::malloc(n + 16);
    if (!p) throw std::bad_alloc();
    *static_cast<std::size_t *>(p) = n;
    return static_cast<char *>(p) + 16;
}
static void give(void *q) noexcept {
    if (!q) return;
    ++g_frees;
    char *raw = static_cast<char *>(q) - 16;
    g_live -= (long)*reinterpret_cast<std::size_t *>(raw);
    std::free(raw);
}
void *operator new(std::size_t n) { return take(n); }
void *operator new[](std::size_t n) { return take(n); }
void *operator new(std::size_t n, const std::nothrow_t &) noexcept { return take(n); }
void operator delete(void *p) noexcept { give(p); }
void operator delete[](void *p) noexcept { give(p); }
void operator delete(void *p, std::size_t) noexcept { give(p); }
void operator delete[](void *p, std::size_t) noexcept { give(p); }
struct A {
    int x[10];
};
struct D {
    int v;
    explicit D(int a) : v(a) {}
    ~D() { std::printf("~D %d\n", v); }
};
int main() {
    A *a = new A;
    std::printf("new A: %ld %ld\n", g_count, g_live);
    int *arr = new int[7];
    std::printf("new int[7]: %ld %ld\n", g_count, g_live);
    delete a;
    delete[] arr;
    std::printf("deleted: %ld %ld\n", g_live, g_frees);
    D *d = new D(5);
    delete d;
    std::printf("D: %ld %ld\n", g_live, g_frees);
    {
        std::vector<int> v(100);
        std::printf("vector: %d\n", g_live >= 400);
        auto u = std::make_unique<A>();
        std::printf("unique_ptr: %d\n", g_live >= 440);
        std::map<int, int> m;
        long before = g_count;
        for (int i = 0; i < 10; ++i) m[i] = i;
        std::printf("map: %ld\n", g_count - before);
    }
    std::printf("after: %ld\n", g_live);
    void *raw = ::operator new(24);
    std::printf("operator new: %ld\n", g_live);
    ::operator delete(raw);
    A *b = new (std::nothrow) A;
    std::printf("nothrow: %ld\n", g_live);
    delete b;
    std::printf("end: %ld\n", g_live);
    return 0;
}
