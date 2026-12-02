#include <__okay_sysnum.h>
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
    if (sysResult(syscall(__NR_statfs, (long)path, (long)w, 0, 0, 0, 0)) < 0) return -1;
    fromStatfs(w, buf);
    return 0;
}
int fstatvfs(int fd, struct statvfs *buf) {
    unsigned long w[16];
    if (sysResult(syscall(__NR_fstatfs, (long)fd, (long)w, 0, 0, 0, 0)) < 0) return -1;
    fromStatfs(w, buf);
    return 0;
}

long getrandom(void *buf, unsigned long n, unsigned int flags) {
    return sysResult(syscall(__NR_getrandom, (long)buf, (long)n, (long)flags, 0, 0, 0));
}

void *mmap(void *addr, unsigned long len, int prot, int flags, int fd, long off) {
    return (void *)(sysResult(syscall(__NR_mmap, (long)addr, (long)len, (long)prot, (long)flags, (long)fd, off)));
}
int munmap(void *addr, unsigned long len) { return (int)sysResult(syscall(__NR_munmap, (long)addr, (long)len, 0, 0, 0, 0)); }
int mprotect(void *addr, unsigned long len, int prot) {
    return (int)sysResult(syscall(__NR_mprotect, (long)addr, (long)len, (long)prot, 0, 0, 0));
}
int msync(void *addr, unsigned long len, int flags) {
    return (int)sysResult(syscall(__NR_msync, (long)addr, (long)len, (long)flags, 0, 0, 0));
}
int madvise(void *addr, unsigned long len, int advice) {
    return (int)sysResult(syscall(__NR_madvise, (long)addr, (long)len, (long)advice, 0, 0, 0));
}

int ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    long arg;
    va_start(ap, request);
    arg = va_arg(ap, long);
    va_end(ap);
    return (int)sysResult(syscall(__NR_ioctl, (long)fd, (long)request, arg, 0, 0, 0));
}

int uname(struct utsname *u) { return (int)sysResult(syscall(__NR_uname, (long)u, 0, 0, 0, 0, 0)); }

int waitpid(int pid, int *status, int options) {
    return (int)sysResult(syscall(__NR_wait4, (long)pid, (long)status, (long)options, 0, 0, 0));
}
int wait(int *status) { return waitpid(-1, status, 0); }
int fork(void) { return (int)sysResult(syscall(__NR_fork, 0, 0, 0, 0, 0, 0)); }
void _exit(int status) {
    for (;;) syscall(__NR_exit_group, (long)status, 0, 0, 0, 0, 0); /* exit_group: every thread of the process */
}
int getppid(void) { return (int)syscall(__NR_getppid, 0, 0, 0, 0, 0, 0); }

/* sysconf(3): the page size is 4096 on x86-64 Linux; the processors are the bits of this
 * process's affinity mask (sched_getaffinity 204); the memory pages come from sysinfo 99, whose
 * x86-64 layout has uptime, three load numbers, then total and free memory in mem_unit units, with
 * mem_unit at byte 104. */
static long countCpus(void) {
    unsigned long mask[16];
    long n = syscall(__NR_sched_getaffinity, 0, (long)sizeof(mask), (long)mask, 0, 0, 0);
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
        if (sysResult(syscall(__NR_sysinfo, (long)info, 0, 0, 0, 0, 0)) < 0) return -1;
        unit = *(unsigned int *)((char *)info + 104);
        if (unit == 0) unit = 1;
        return (long)((name == _SC_PHYS_PAGES ? info[4] : info[5]) * unit / 4096);
    }
    *__okay_errno() = 22; /* EINVAL */
    return -1;
}
int pause(void) { return (int)sysResult(syscall(__NR_pause, 0, 0, 0, 0, 0, 0)); }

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

// Thread-local objects (round 42). okay-cc's threads take turns on one thread of execution
// (include/thread); each thread-local variable is one object per thread that uses it, made on its
// first use there (std::__okay_tls_get, which the compiler writes for every thread_local
// declaration) and destroyed, newest first, when the thread ends ([basic.stc.thread] p1-p2,
// [basic.start.term] p1). The thread running now is __okay_thread_current (1: the program's own).
unsigned long __okay_thread_current = 1;
struct __okay_tls_rec {
    void *key;
    unsigned long thread;
    void *obj;
    void (*dtor)(void *);
    struct __okay_tls_rec *next;  // newest first
};
static struct __okay_tls_rec *__okay_tls_list = 0;
void free(void *p);
void *__okay_tls_lookup(void *key, unsigned long thread) {
    for (struct __okay_tls_rec *r = __okay_tls_list; r; r = r->next)
        if (r->key == key && r->thread == thread) return r->obj;
    return 0;
}
// A zeroed object of size bytes for the current thread (thread storage is zero-initialized before
// the initializer runs, [basic.start.static] p2).
void *__okay_tls_new(void *key, unsigned long size, void (*dtor)(void *)) {
    struct __okay_tls_rec *r = (struct __okay_tls_rec *)malloc(sizeof(struct __okay_tls_rec));
    char *obj = (char *)malloc(size ? size : 1);
    for (unsigned long k = 0; k < size; ++k) obj[k] = 0;
    r->key = key;
    r->thread = __okay_thread_current;
    r->obj = obj;
    r->dtor = dtor;
    r->next = __okay_tls_list;
    __okay_tls_list = r;
    return obj;
}
// The thread has ended: its objects are destroyed, the newest first.
void __okay_tls_thread_exit(unsigned long thread) {
    struct __okay_tls_rec **pp = &__okay_tls_list;
    while (*pp) {
        struct __okay_tls_rec *r = *pp;
        if (r->thread != thread) {
            pp = &r->next;
            continue;
        }
        *pp = r->next;
        if (r->dtor) r->dtor(r->obj);
        free(r->obj);
        free(r);
        pp = &__okay_tls_list;  // (a destructor may have made another)
    }
}
// After main returns, the program's own thread ends too: its thread-local objects are destroyed
// before the static ones ([basic.start.term] p1). (The linker calls every __okay_fini_* after main,
// the C library's first.)
void __okay_fini_tls(void) { __okay_tls_thread_exit(1); }

/* system (ISO C 7.22.4.8, POSIX system): the command runs in "/bin/sh -c command" in a child process
 * (fork 57, execve 59 with this process's environment, read from /proc/self/environ as getenv does,
 * proc(5)), and the parent waits for it (wait4 61); the result is the child's wait status, 127 << 8
 * when the shell cannot be run. system(0) says a shell is there (1). Output this program has
 * buffered stays in its buffer (as with glibc, whose system does not flush stdio either). */
int system(const char *command) {
    int status = 0;
    long pid;
    if (!command) return 1;
    pid = syscall(__NR_fork, 0, 0, 0, 0, 0, 0);
    if (pid < 0) {
        *__okay_errno() = (int)-pid;
        return -1;
    }
    if (pid == 0) {
        static char env[65536];
        static char *envp[1024];
        long fd = syscall(__NR_open, (long)"/proc/self/environ", 0, 0, 0, 0, 0);
        long len = 0;
        int n = 0;
        if (fd >= 0) {
            for (;;) {
                long r;
                if (len >= 65535) break;
                r = syscall(__NR_read, fd, (long)(env + len), 65535 - len, 0, 0, 0);
                if (r <= 0) break;
                len += r;
            }
            syscall(__NR_close, fd, 0, 0, 0, 0, 0);
        }
        env[len] = 0;
        for (long i = 0; i < len && n < 1023;) {
            envp[n++] = env + i;
            while (i < len && env[i]) ++i;
            ++i;
        }
        envp[n] = 0;
        char *argv[4];
        argv[0] = (char *)"sh";
        argv[1] = (char *)"-c";
        argv[2] = (char *)command;
        argv[3] = 0;
        syscall(__NR_execve, (long)"/bin/sh", (long)argv, (long)envp, 0, 0, 0);
        for (;;) syscall(__NR_exit_group, 127, 0, 0, 0, 0, 0);
    }
    for (;;) {
        long r = syscall(__NR_wait4, pid, (long)&status, 0, 0, 0, 0);
        if (r == pid) break;
        if (r != -4) { /* not EINTR */
            *__okay_errno() = (int)-r;
            return -1;
        }
    }
    return status;
}

/* mkdtemp (POSIX): the last six characters of tmpl, which must be "XXXXXX", become letters and
 * digits drawn from getrandom (318), and the folder is made with mode 0700 (mkdir 83); another draw
 * when the name is taken (EEXIST 17). tmpl itself is returned, or 0 with errno set. */
char *mkdtemp(char *tmpl) {
    static const char kChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    long n = 0;
    while (tmpl[n]) ++n;
    if (n < 6) {
        *__okay_errno() = 22;
        return 0;
    }
    for (long k = n - 6; k < n; ++k)
        if (tmpl[k] != 'X') {
            *__okay_errno() = 22;
            return 0;
        }
    for (int attempt = 0; attempt < 100; ++attempt) {
        unsigned char rnd[6];
        if (syscall(__NR_getrandom, (long)rnd, 6, 0, 0, 0, 0) != 6) {
            for (int k = 0; k < 6; ++k) rnd[k] = (unsigned char)(attempt * 7 + k * 13);
        }
        for (int k = 0; k < 6; ++k) tmpl[n - 6 + k] = kChars[rnd[k] % 62];
        long r = syscall(__NR_mkdir, (long)tmpl, 0700, 0, 0, 0, 0);
        if (r == 0) return tmpl;
        if (r != -17) {
            *__okay_errno() = (int)-r;
            return 0;
        }
    }
    *__okay_errno() = 17;
    return 0;
}

/* symlink (POSIX <unistd.h>): system call 88. */
int symlink(const char *target, const char *linkpath) {
    return (int)sysResult(syscall(__NR_symlink, (long)target, (long)linkpath, 0, 0, 0, 0));
}

/* tzset (POSIX <time.h>): okay-cc's localtime is UTC, so there is no time zone to read. */
void tzset(void) {}

/* The modification time of a file, to the nanosecond, its access time left as it is: utimensat(2)
 * (system call 280) from the current folder (AT_FDCWD -100), the access time UTIME_OMIT
 * ((1 << 30) - 2). Returns the negated errno or 0 (std::filesystem::last_write_time). */
long __okay_set_mtime(const char *path, long sec, long nsec) {
    long ts[4];
    ts[0] = 0;
    ts[1] = (1L << 30) - 2;
    ts[2] = sec;
    ts[3] = nsec;
    return syscall(__NR_utimensat, -100, (long)path, (long)ts, 0, 0, 0);
}
