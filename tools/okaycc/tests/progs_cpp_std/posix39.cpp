// POSIX and Linux headers of our own: <sys/statvfs.h>, <sys/random.h>, <sys/mman.h>, <sys/ioctl.h>,
// <sys/utsname.h>, <sys/wait.h>, <sys/sysmacros.h>, <malloc.h>, sysconf, fork and _exit, and the
// structures and request numbers of <linux/input.h> (g++ uses the system's headers, so the sizes and
// numbers printed here are checked against the kernel's).
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstddef>
#include <linux/input.h>
#include <malloc.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
int main() {
    struct statvfs v;
    int r = statvfs("/", &v);
    std::printf("statvfs %d %d %d %d\n", r, v.f_frsize > 0, v.f_blocks > 0, v.f_bavail <= v.f_bfree);
    errno = 0;
    r = statvfs("/no/such/dir/okaycc39", &v);
    std::printf("missing %d %d\n", r, errno == ENOENT);
    unsigned char buf[16];
    std::memset(buf, 0, sizeof buf);
    long got = (long)getrandom(buf, sizeof buf, 0);
    int nonzero = 0;
    for (unsigned char b : buf) nonzero += b != 0;
    std::printf("random %ld %d\n", got, nonzero > 4);
    long ps = sysconf(_SC_PAGESIZE);
    char *p = (char *)mmap(nullptr, (size_t)ps * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    std::printf("mmap %d %ld\n", p != MAP_FAILED, ps);
    p[0] = 'a';
    p[ps] = 'b';
    char c0 = p[0], c1 = p[ps];
    int pr = mprotect(p, (size_t)ps, PROT_READ);
    int ad = madvise(p, (size_t)ps * 2, MADV_NORMAL);
    int un = munmap(p, (size_t)ps * 2);
    std::printf("%c%c %d %d %d\n", c0, c1, pr, ad, un);
    std::printf("cpus %d phys %d\n", sysconf(_SC_NPROCESSORS_ONLN) > 0, sysconf(_SC_PHYS_PAGES) > 0);
    struct utsname u;
    std::printf("uname %d %s %s\n", uname(&u), u.sysname, u.machine);
    int fds[2];
    if (pipe(fds) == 0) {
        write(fds[1], "hello", 5);
        int n = -1;
        int ir = ioctl(fds[0], FIONREAD, &n);
        std::printf("fionread %d %d\n", ir, n);
        close(fds[0]);
        close(fds[1]);
    }
    pid_t c = fork();
    if (c == 0) _exit(7);
    int st = 0;
    pid_t w = waitpid(c, &st, 0);
    std::printf("child %d %d %d %d\n", w == c, WIFEXITED(st), WEXITSTATUS(st), WIFSIGNALED(st));
    c = fork();
    if (c == 0) {
        for (;;) pause();
    }
    kill(c, SIGKILL);
    st = 0;
    w = waitpid(c, &st, 0);
    std::printf("killed %d %d %d %d\n", w == c, WIFEXITED(st), WIFSIGNALED(st), WTERMSIG(st));
    dev_t d = makedev(259, 70000);
    std::printf("dev %u %u %lu\n", major(d), minor(d), (unsigned long)d);
    void *m = malloc(32);
    std::printf("malloc %d\n", m != nullptr);
    free(m);
    std::printf("input %zu %zu %zu %zu %zu %zu\n", sizeof(struct input_event), sizeof(struct input_id),
                sizeof(struct input_absinfo), sizeof(struct ff_effect), offsetof(struct ff_effect, u),
                offsetof(struct ff_effect, replay));
    std::printf("eviocs %lx %lx %lx %lx %lx %lx %lx %lx\n", (unsigned long)EVIOCGID, (unsigned long)EVIOCGNAME(127),
                (unsigned long)EVIOCGUNIQ(63), (unsigned long)EVIOCGKEY(96), (unsigned long)EVIOCGBIT(EV_KEY, 96),
                (unsigned long)EVIOCGABS(ABS_RZ), (unsigned long)EVIOCSFF, (unsigned long)EVIOCRMFF);
    std::printf("codes %d %d %d %d %d %d %d %d %d %d\n", EV_KEY, EV_ABS, EV_FF, EV_MAX, KEY_MAX, BTN_MISC, BTN_GAMEPAD,
                BTN_SOUTH, BTN_TL2, BTN_THUMBR);
    std::printf("codes %d %d %d %d %d %d %d %d\n", BTN_DPAD_UP, BTN_DPAD_RIGHT, ABS_X, ABS_RZ, ABS_HAT0X, ABS_HAT0Y,
                ABS_MAX, FF_RUMBLE);
    std::printf("codes %d %d %d\n", FF_MAX, BTN_SELECT, BTN_MODE);
    struct ff_effect fx;
    std::memset(&fx, 0, sizeof fx);
    fx.type = FF_RUMBLE;
    fx.id = -1;
    fx.u.rumble.strong_magnitude = 0x1234;
    fx.u.rumble.weak_magnitude = 0x5678;
    fx.replay.length = 300;
    const unsigned char *b = (const unsigned char *)&fx;
    std::printf("ff %02x %02x %02x %02x %02x %02x\n", b[0], b[2], b[10], b[16], b[17], b[18]);
    return 0;
}
