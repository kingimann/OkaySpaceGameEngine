// Round 40: POSIX realpath (lib/sys.c, through open(2) O_PATH and /proc/self/fd, proc(5)) and
// PATH_MAX in <climits> (Platform/Hardware.cpp).
#include <climits>
#include <cstdio>
#include <cstdlib>

int main() {
    char buf[PATH_MAX];
    const char* a = realpath("/usr/./bin/../lib/..", buf);
    std::printf("%s\n", a ? a : "(null)");
    const char* b = realpath("/no/such/okaycc/path", buf);
    std::printf("%s\n", b ? b : "(null)");
    char* c = realpath("/proc/self/..", nullptr);
    std::printf("%s %d\n", c ? c : "(null)", PATH_MAX);
    std::free(c);
    return 0;
}
