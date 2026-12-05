/* Linux system call numbers for okay-cc's C library, by machine.
 *
 * x86-64: the numbers of the x86-64 system call table (arch/x86/entry/syscalls: read 0, write 1, ...).
 * AArch64: the numbers of the kernel's generic system call table (include/uapi/asm-generic/unistd.h: read 63,
 * write 64, ...), which has no open, stat, pipe, poll, unlink, mkdir, rename, fork, pause, select, readlink,
 * chmod, access, symlink and utime: the *at forms (openat 56, newfstatat 79, pipe2 59, ppoll 73, unlinkat 35,
 * mkdirat 34, renameat 38, clone 220, readlinkat 78, fchmodat 53, faccessat 48, symlinkat 36, pselect6 72) stand
 * in for them. Written from those two public interface tables. lib/sys.c's __okay_sys_* calls (open, stat,
 * unlink, rename, mkdir, pipe, poll, select, fork, ...) are the one place that turns the plain calls into the *at forms
 * on AArch64; the rest of the library and <filesystem> use them.
 */
#ifndef __OKAY_SYSNUM_H
#define __OKAY_SYSNUM_H

#ifdef __aarch64__
#define __NR_read 63
#define __NR_write 64
#define __NR_close 57
#define __NR_lseek 62
#define __NR_mmap 222
#define __NR_mprotect 226
#define __NR_munmap 215
#define __NR_brk 214
#define __NR_rt_sigaction 134
#define __NR_rt_sigprocmask 135
#define __NR_rt_sigtimedwait 137
#define __NR_ioctl 29
#define __NR_getrlimit 163
#define __NR_setrlimit 164
#define __NR_getrusage 165
#define __NR_msync 227
#define __NR_madvise 233
#define __NR_nanosleep 101
#define __NR_getpid 172
#define __NR_getppid 173
#define __NR_gettid 178
#define __NR_socket 198
#define __NR_connect 203
#define __NR_accept 202
#define __NR_sendmsg 211
#define __NR_recvmsg 212
#define __NR_shutdown 210
#define __NR_bind 200
#define __NR_listen 201
#define __NR_getsockname 204
#define __NR_getpeername 205
#define __NR_setsockopt 208
#define __NR_getsockopt 209
#define __NR_wait4 260
#define __NR_kill 129
#define __NR_tgkill 131
#define __NR_uname 160
#define __NR_fcntl 25
#define __NR_fsync 82
#define __NR_ftruncate 46
#define __NR_umask 166
#define __NR_sysinfo 179
#define __NR_statfs 43
#define __NR_fstatfs 44
#define __NR_sched_getaffinity 123
#define __NR_getdents64 61
#define __NR_clock_gettime 113
#define __NR_exit 93
#define __NR_exit_group 94
#define __NR_inotify_init1 26
#define __NR_inotify_add_watch 27
#define __NR_inotify_rm_watch 28
#define __NR_utimensat 88
#define __NR_getrandom 278
#define __NR_execve 221
#define __NR_openat 56
#define __NR_fstat -1  /* the kernel's generic struct stat is not the layout of include/sys/stat.h yet */
#define __NR_pipe2 59
#define __NR_ppoll 73
#define __NR_pselect6 72
#define __NR_unlinkat 35
#define __NR_mkdirat 34
#define __NR_renameat 38
#define __NR_readlinkat 78
#define __NR_fchmodat 53
#define __NR_fchmod 52
#define __NR_faccessat 48
#define __NR_symlinkat 36
#define __NR_clone 220
#define __NR_renameat2 276
#define __NR_statx 291
#define __NR_getcwd 17
#define __NR_chdir 49
/* Not yet ported: calls the generic table has no number for, or whose structure differs from the x86-64 one that
 * include/sys/stat.h and the like describe. -1 is no system call: the kernel answers -ENOSYS, so the library
 * function fails with errno ENOSYS instead of doing something else. */
#define __NR_open -1
#define __NR_stat -1
#define __NR_lstat -1
#define __NR_poll -1
#define __NR_select -1
#define __NR_pipe -1
#define __NR_access -1
#define __NR_pause -1
#define __NR_fork -1
#define __NR_rename -1
#define __NR_mkdir -1
#define __NR_rmdir -1
#define __NR_unlink -1
#define __NR_symlink -1
#define __NR_readlink -1
#define __NR_chmod -1
#else
#define __NR_read 0
#define __NR_write 1
#define __NR_close 3
#define __NR_lseek 8
#define __NR_mmap 9
#define __NR_mprotect 10
#define __NR_munmap 11
#define __NR_brk 12
#define __NR_rt_sigaction 13
#define __NR_rt_sigprocmask 14
#define __NR_rt_sigtimedwait 128
#define __NR_ioctl 16
#define __NR_getrlimit 97
#define __NR_getrusage 98
#define __NR_setrlimit 160
#define __NR_msync 26
#define __NR_madvise 28
#define __NR_nanosleep 35
#define __NR_getpid 39
#define __NR_getppid 110
#define __NR_gettid 186
#define __NR_socket 41
#define __NR_connect 42
#define __NR_accept 43
#define __NR_sendmsg 46
#define __NR_recvmsg 47
#define __NR_shutdown 48
#define __NR_bind 49
#define __NR_listen 50
#define __NR_getsockname 51
#define __NR_getpeername 52
#define __NR_setsockopt 54
#define __NR_getsockopt 55
#define __NR_wait4 61
#define __NR_kill 62
#define __NR_tgkill 234
#define __NR_uname 63
#define __NR_fcntl 72
#define __NR_fsync 74
#define __NR_ftruncate 77
#define __NR_umask 95
#define __NR_sysinfo 99
#define __NR_statfs 137
#define __NR_fstatfs 138
#define __NR_sched_getaffinity 204
#define __NR_getdents64 217
#define __NR_clock_gettime 228
#define __NR_exit 60
#define __NR_exit_group 231
#define __NR_inotify_init1 294
#define __NR_inotify_add_watch 254
#define __NR_inotify_rm_watch 255
#define __NR_utimensat 280
#define __NR_getrandom 318
#define __NR_execve 59
#define __NR_open 2
#define __NR_stat 4
#define __NR_fstat 5
#define __NR_lstat 6
#define __NR_poll 7
#define __NR_select 23
#define __NR_pipe 22
#define __NR_access 21
#define __NR_pause 34
#define __NR_fork 57
#define __NR_rename 82
#define __NR_mkdir 83
#define __NR_rmdir 84
#define __NR_unlink 87
#define __NR_symlink 88
#define __NR_readlink 89
#define __NR_chmod 90
#define __NR_fchmod 91
#define __NR_getcwd 79
#define __NR_chdir 80
#endif

#endif
