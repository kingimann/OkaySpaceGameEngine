/* Linux system call numbers: AArch64 (generic table) or x86-64; no header, so the file builds with no include folder. */
#ifdef __aarch64__
#define NR_WRITE 64
#else
#define NR_WRITE 1
#endif
long syscall(long n, long a, long b, long c);
/* write (POSIX): the Linux write system call (1). It returns a long, as <unistd.h> declares it
 * (ssize_t); the C library's own callers declare it returning int, which reads the same low half. */
long write(int fd, char *buf, long n) {
    long r;
    r = syscall(NR_WRITE, (long)fd, (long)buf, n);
    return r;
}
