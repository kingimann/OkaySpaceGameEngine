// A namespace-scope variable initialized by a lambda called at once (tests/test_framework.hpp since
// #1558: `inline const bool g_stdoutUnbuffered = [] { return std::setvbuf(stdout, nullptr, _IOLBF,
// BUFSIZ) == 0; }();`): dynamic initialization before main ([basic.start.dynamic]). okay-cc made the
// closure object a hidden local of no function ("not lowered"); setvbuf and _IOLBF were missing.
// Round 44.
#include <cstdio>
#include <functional>
#include <string>
static int calls = 0;
namespace reg {
static int total = 0;
bool Register(const std::string &name, std::function<int(int)> f) {
    total += f((int)name.size());
    return true;
}
}  // namespace reg
namespace app {
int twice(int x) { return 2 * x; }
namespace {
// (JavaScriptVM.cpp's kJsCarrier: a std::function and a std::string made for the call, names looked
// up from this namespace)
const bool kLambda = (reg::Register("javascript", [](int x) { return x + 100; }), true);
[[maybe_unused]] const bool kFunction = (reg::Register("cs", twice), true);
}  // namespace
}  // namespace app
int bump(int v) {
    ++calls;
    return v;
}
inline const bool g_unbuffered = [] { return std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ) == 0; }();
const int g_twice = [] { return bump(21) * 2; }();
static long g_sum = [] {
    long s = 0;
    for (int i = 1; i <= 10; ++i) s += i;
    return s;
}();
int main() {
    std::printf("%d %d %ld %d\n", g_unbuffered, g_twice, g_sum, calls);
    std::printf("%d %d %d\n", app::kLambda, app::kFunction, reg::total);
    std::printf("%d %d\n", std::setvbuf(stdout, nullptr, _IONBF, 0), std::setvbuf(stdout, nullptr, _IOFBF, 0));
    return 0;
}
