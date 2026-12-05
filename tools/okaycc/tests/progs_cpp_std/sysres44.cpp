// <sys/resource.h> and <termios.h> (getrusage(2), getrlimit(2), termios(3)): the calls answer as the
// kernel does; a file that is not a terminal has no attributes (ENOTTY). Round 44 (neither header
// existed; test_okaylive_stress and test_core_audit_input include them).
#include <cerrno>
#include <cstdio>
#include <sys/resource.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
int main() {
    rusage ru{};
    int r = getrusage(RUSAGE_SELF, &ru);
    std::printf("getrusage %d %d\n", r, ru.ru_maxrss > 0);
    rlimit rl{};
    r = getrlimit(RLIMIT_NOFILE, &rl);
    std::printf("getrlimit %d %d\n", r, rl.rlim_cur > 0 && rl.rlim_cur <= rl.rlim_max);
    rlimit same = rl;
    std::printf("setrlimit %d\n", setrlimit(RLIMIT_NOFILE, &same));
    std::printf("bad %d %d\n", getrusage(7, &ru), errno == EINVAL);
    int fd = open("/dev/null", O_RDONLY);
    termios t{};
    errno = 0;
    std::printf("tcgetattr %d %d\n", tcgetattr(fd, &t), errno == ENOTTY);
    cfmakeraw(&t);
    std::printf("raw %d %d\n", (t.c_lflag & (ECHO | ICANON)) == 0, (t.c_cflag & CSIZE) == CS8);
    std::printf("tcsetattr %d\n", tcsetattr(fd, 9, &t));
    close(fd);
    return 0;
}
