/* POSIX and Linux system interfaces for okay-cc programs: statvfs and fstatvfs (<sys/statvfs.h>),
 * getrandom (<sys/random.h>), mmap, munmap, mprotect, msync and madvise (<sys/mman.h>), ioctl
 * (<sys/ioctl.h>), uname (<sys/utsname.h>), wait and waitpid (<sys/wait.h>), and fork, _exit,
 * getppid, pause and sysconf (<unistd.h>). Written from the POSIX text and the Linux man pages statfs(2),
 * getrandom(2), mmap(2), mprotect(2), msync(2), madvise(2), ioctl(2), uname(2), wait4(2), fork(2),
 * _exit(2), pause(2), sched_getaffinity(2), sysinfo(2) and sysconf(3), on the x86-64 system call numbers.
 * A failed call returns -1 (MAP_FAILED for mmap) and sets errno to the number the kernel gave.
 * Our own code. */
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
long syscall(long n, long a, long b, long c, long d, long e, long f);
int *__okay_errno(void);

static long sysResult(long r) {
    if (r < 0 && r > -4096) {
        *__okay_errno() = (int)-r;
        return -1;
    }
    return r;
}

/* statfs(2) on x86-64 fills eleven 8-byte words (type, block size, blocks, free blocks, available
 * blocks, files, free files, file system id, longest name, fragment size, mount flags) and four
 * spare ones. statvfs takes the fragment size as the unit, or the block size when it is 0. */
static void fromStatfs(const unsigned long *w, struct statvfs *buf) {
    buf->f_bsize = w[1];
    buf->f_frsize = w[9] ? w[9] : w[1];
    buf->f_blocks = w[2];
    buf->f_bfree = w[3];
    buf->f_bavail = w[4];
    buf->f_files = w[5];
    buf->f_ffree = w[6];
    buf->f_favail = w[6];
    buf->f_fsid = w[7];
    buf->f_flag = w[10] & ~(unsigned long)0x20; /* (0x20: the kernel's "these flags are valid" bit) */
    buf->f_namemax = w[8];
}
int statvfs(const char *path, struct statvfs *buf) {
    unsigned long w[16];
    if (sysResult(syscall(137, (long)path, (long)w, 0, 0, 0, 0)) < 0) return -1;
    fromStatfs(w, buf);
    return 0;
}
int fstatvfs(int fd, struct statvfs *buf) {
    unsigned long w[16];
    if (sysResult(syscall(138, (long)fd, (long)w, 0, 0, 0, 0)) < 0) return -1;
    fromStatfs(w, buf);
    return 0;
}

long getrandom(void *buf, unsigned long n, unsigned int flags) {
    return sysResult(syscall(318, (long)buf, (long)n, (long)flags, 0, 0, 0));
}

void *mmap(void *addr, unsigned long len, int prot, int flags, int fd, long off) {
    return (void *)(sysResult(syscall(9, (long)addr, (long)len, (long)prot, (long)flags, (long)fd, off)));
}
int munmap(void *addr, unsigned long len) { return (int)sysResult(syscall(11, (long)addr, (long)len, 0, 0, 0, 0)); }
int mprotect(void *addr, unsigned long len, int prot) {
    return (int)sysResult(syscall(10, (long)addr, (long)len, (long)prot, 0, 0, 0));
}
int msync(void *addr, unsigned long len, int flags) {
    return (int)sysResult(syscall(26, (long)addr, (long)len, (long)flags, 0, 0, 0));
}
int madvise(void *addr, unsigned long len, int advice) {
    return (int)sysResult(syscall(28, (long)addr, (long)len, (long)advice, 0, 0, 0));
}

int ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    long arg;
    va_start(ap, request);
    arg = va_arg(ap, long);
    va_end(ap);
    return (int)sysResult(syscall(16, (long)fd, (long)request, arg, 0, 0, 0));
}

int uname(struct utsname *u) { return (int)sysResult(syscall(63, (long)u, 0, 0, 0, 0, 0)); }

int waitpid(int pid, int *status, int options) {
    return (int)sysResult(syscall(61, (long)pid, (long)status, (long)options, 0, 0, 0));
}
int wait(int *status) { return waitpid(-1, status, 0); }
int fork(void) { return (int)sysResult(syscall(57, 0, 0, 0, 0, 0, 0)); }
void _exit(int status) {
    for (;;) syscall(231, (long)status, 0, 0, 0, 0, 0); /* exit_group: every thread of the process */
}
int getppid(void) { return (int)syscall(110, 0, 0, 0, 0, 0, 0); }

/* sysconf(3): the page size is 4096 on x86-64 Linux; the processors are the bits of this
 * process's affinity mask (sched_getaffinity 204); the memory pages come from sysinfo 99, whose
 * x86-64 layout has uptime, three load numbers, then total and free memory in mem_unit units, with
 * mem_unit at byte 104. */
static long countCpus(void) {
    unsigned long mask[16];
    long n = syscall(204, 0, (long)sizeof(mask), (long)mask, 0, 0, 0);
    long count = 0;
    long i;
    if (n <= 0) return -1;
    for (i = 0; i < n / 8; ++i) {
        unsigned long m = mask[i];
        while (m) {
            count += (long)(m & 1);
            m >>= 1;
        }
    }
    return count;
}
long sysconf(int name) {
    if (name == _SC_PAGESIZE) return 4096;
    if (name == _SC_NPROCESSORS_CONF || name == _SC_NPROCESSORS_ONLN) return countCpus();
    if (name == _SC_CLK_TCK) return 100;
    if (name == _SC_PHYS_PAGES || name == _SC_AVPHYS_PAGES) {
        unsigned long info[16];
        unsigned long unit;
        if (sysResult(syscall(99, (long)info, 0, 0, 0, 0, 0)) < 0) return -1;
        unit = *(unsigned int *)((char *)info + 104);
        if (unit == 0) unit = 1;
        return (long)((name == _SC_PHYS_PAGES ? info[4] : info[5]) * unit / 4096);
    }
    *__okay_errno() = 22; /* EINVAL */
    return -1;
}
int pause(void) { return (int)sysResult(syscall(34, 0, 0, 0, 0, 0, 0)); }

/* realpath (POSIX <stdlib.h>): the absolute path of an existing file with no ".", ".." or symbolic
 * link in it. The kernel resolves it: open(2) with O_PATH (010000000) finds the file without
 * reading it, and the link /proc/self/fd/N names the path it found (proc(5)), read with
 * readlink(2). resolved may be null: the result is then allocated with malloc. A path that does
 * not exist fails (-1 from open, errno set) and gives a null pointer. */
int open(char *path, int flags, ...);
int close(int fd);
long readlink(char *path, char *buf, unsigned long n);
void *malloc(unsigned long n);
char *realpath(char *path, char *resolved) {
    int fd = open(path, 010000000 | 02000000, 0);
    if (fd < 0) return 0;
    char link[40] = "/proc/self/fd/";
    char digits[12];
    int nd = 0;
    int v = fd;
    do {
        digits[nd++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0);
    int at = 14;
    while (nd > 0) link[at++] = digits[--nd];
    link[at] = 0;
    char buf[4096];
    long n = readlink(link, buf, sizeof buf - 1);
    close(fd);
    if (n < 0) return 0;
    buf[n] = 0;
    if (!resolved) {
        resolved = (char *)malloc((unsigned long)n + 1);
        if (!resolved) return 0;
    }
    for (long k = 0; k <= n; ++k) resolved[k] = buf[k];
    return resolved;
}
