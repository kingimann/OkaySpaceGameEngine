/* <unistd.h> for okay-cc (POSIX <unistd.h>): the file-descriptor calls in lib/write.c and
 * lib/stdio.c, on the Linux system calls, and fork, _exit, getppid and sysconf in lib/sys.c (fork 57, pause 34,
 * exit 60, getppid 110; sysconf(3) answers from sched_getaffinity 204 and sysinfo 99). Our own
 * header; the _SC_ names have our own numbers. */
#pragma once
#include <sys/types.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#define _SC_PAGESIZE 1
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_NPROCESSORS_CONF 2
#define _SC_NPROCESSORS_ONLN 3
#define _SC_PHYS_PAGES 4
#define _SC_AVPHYS_PAGES 5
#define _SC_CLK_TCK 6
#ifdef __cplusplus
extern "C" {
#endif
ssize_t read(int fd, void *buf, size_t n);
ssize_t write(int fd, const void *buf, size_t n);
int close(int fd);
int pipe(int fds[2]); /* POSIX pipe: fds[0] reads, fds[1] writes (the Linux x86-64 system call 22) */
off_t lseek(int fd, off_t off, int whence);
int fsync(int fd);
int ftruncate(int fd, off_t len);
int unlink(const char *path);
int symlink(const char *target, const char *linkpath);  // (lib/sys.c)
int rmdir(const char *path);
ssize_t readlink(const char *path, char *buf, size_t n);
int access(const char *path, int mode);
pid_t getpid(void);
int usleep(unsigned int us);
unsigned int sleep(unsigned int s);
pid_t fork(void);
void _exit(int status);
pid_t getppid(void);
int pause(void);
long sysconf(int name);
#ifdef __cplusplus
}
#endif
