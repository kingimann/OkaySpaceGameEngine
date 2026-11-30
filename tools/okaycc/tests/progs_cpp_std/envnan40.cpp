// Round 40: POSIX setenv and unsetenv (lib/extra.c, on the copy of the environment getenv reads)
// and nan, nanf, nanl (C 7.12.11.2), which 25 and 11 of the engine's unit tests use.
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

int main() {
    std::printf("%d\n", setenv("OKAYCC_T40", "one", 1));
    std::printf("%s\n", std::getenv("OKAYCC_T40"));
    setenv("OKAYCC_T40", "two", 0);
    std::printf("%s\n", std::getenv("OKAYCC_T40"));
    setenv("OKAYCC_T40", "three", 1);
    setenv("OKAYCC_T40B", "", 1);
    std::printf("%s [%s]\n", std::getenv("OKAYCC_T40"), std::getenv("OKAYCC_T40B"));
    const int u = unsetenv("OKAYCC_T40");
    std::printf("%d %d\n", u, std::getenv("OKAYCC_T40") == nullptr);
    const int bad = setenv("BAD=NAME", "x", 1);
    std::printf("%d %d\n", bad, errno == EINVAL);
    std::printf("%d\n", std::getenv("OKAYCC_T40B") != nullptr);
    const double d = std::nan("");
    const float f = std::nanf("1");
    std::printf("%d %d %d %d\n", std::isnan(d), std::isnan(f), d == d, std::isnan(std::nanl("")));
    return 0;
}
