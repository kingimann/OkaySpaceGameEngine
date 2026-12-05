// Replacing only operator new(size_t) and operator delete(void *): the default new[], delete[], the
// nothrow and the sized forms call them ([new.delete.array] p4, p11, [new.delete.single] p8), so every
// allocation is seen. Round 44.
#include <cstdio>
#include <cstdlib>
#include <new>
static int g_news = 0, g_deletes = 0;
void *operator new(std::size_t n) {
    ++g_news;
    return std::malloc(n);
}
void operator delete(void *p) noexcept {
    if (p) ++g_deletes;
    std::free(p);
}
struct K {
    int v = 3;
    ~K() { std::printf("~K\n"); }
};
int main() {
    int *a = new int[5];
    delete[] a;
    K *k = new K[2];
    delete[] k;
    int *b = new (std::nothrow) int(4);
    delete b;
    std::printf("%d %d\n", g_news, g_deletes);
    return 0;
}
