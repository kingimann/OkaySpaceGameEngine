/* Linux system call numbers: AArch64 (generic table) or x86-64; no header, so the file builds with no include folder. */
#ifdef __aarch64__
#define NR_EXIT 93
#define NR_GETPID 172
#define NR_KILL 129
#else
#define NR_EXIT 60
#define NR_GETPID 39
#define NR_KILL 62
#endif
long syscall(long n, long a, long b, long c);
void exit(int status) { syscall(NR_EXIT, (long)status, 0, 0); }
/* abort (ISO C 7.22.4.1): raise SIGABRT (6) on this process (getpid 39, kill 62), then exit 134 if
 * it was caught or ignored. */
void abort(void) {
    long pid;
    pid = syscall(NR_GETPID, 0, 0, 0);
    syscall(NR_KILL, pid, 6, 0);
    syscall(NR_EXIT, 134, 0, 0);
}
