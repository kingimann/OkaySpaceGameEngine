// Round 40: std::nullptr_t is a type of its own ([basic.fundamental] p16, [conv.ptr] p1,
// [over.ics.rank]): f(std::nullptr_t) is chosen for nullptr over f(int *) and f(long), a
// deduced T from nullptr is std::nullptr_t, decltype(nullptr) names it, and its value converts
// to any pointer. alignof and a class declared alignas(..) ([expr.alignof], [dcl.align]).
#include <cstddef>
#include <cstdio>
#include <functional>
#include <memory>
#include <type_traits>

static const char* f(int*) { return "int*"; }
static const char* f(std::nullptr_t) { return "nullptr_t"; }
static const char* g(long) { return "long"; }
static const char* g(std::nullptr_t) { return "nullptr_t"; }
static const char* h(const char*) { return "const char*"; }
template <class T> static int isNull(T) { return std::is_same<T, std::nullptr_t>::value ? 1 : 0; }
template <class T> static T* keep(T* p) { return p; }

static std::shared_ptr<int> none(bool give) {
    if (give) return std::make_shared<int>(7);
    return nullptr;  // through shared_ptr(nullptr_t)
}

struct alignas(16) Wide {
    char c;
};
struct alignas(std::max_align_t) Chunk {
    Chunk* next;
    std::size_t size;
    std::size_t used;
};
struct Holder {
    char tag;
    Wide w;
};
struct alignas(8) Small {
    char a, b;
};

int main() {
    int x = 3;
    std::printf("%s %s %s\n", f(nullptr), f(&x), g(nullptr));
    std::printf("%s %s\n", g(5L), h(nullptr));
    std::nullptr_t n = nullptr;
    int* p = n;
    char* q = n;
    decltype(nullptr) m{};
    std::printf("%d %d %d %d\n", p == nullptr, q == nullptr, m == nullptr, (int)sizeof(std::nullptr_t));
    std::printf("%d %d %d\n", isNull(nullptr), isNull(&x), isNull(0));
    std::printf("%d\n", keep<int>(nullptr) == nullptr);
    std::printf("%zu %zu %zu %zu\n", alignof(int), alignof(double), alignof(char), alignof(int*));
    std::printf("%zu %zu %zu %zu\n", alignof(Wide), sizeof(Wide), alignof(Holder), sizeof(Holder));
    std::printf("%zu %zu %zu %zu\n", alignof(Chunk), sizeof(Chunk), alignof(Small), sizeof(Small));
    std::shared_ptr<int> s1 = none(true), s2 = none(false);
    std::unique_ptr<int> u = nullptr;
    std::function<int()> fn = nullptr;
    std::shared_ptr<int> s3 = x > 2 ? s1 : nullptr;
    std::printf("%d %d %d %d %d\n", *s1, s2 == nullptr, u == nullptr, fn == nullptr, *s3);
    std::printf("%zu %zu\n", alignof(std::max_align_t), (size_t)offsetof(Holder, w));
    return 0;
}
