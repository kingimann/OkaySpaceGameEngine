/* <sys/wait.h> for okay-cc (POSIX <sys/wait.h>, wait(2)). Our own header; wait and waitpid are in
 * lib/sys.c (the Linux x86-64 system call wait4, 61). The status word is the Linux one: an exit
 * status in bits 8-15 with 0 in bits 0-6; the number of the signal that ended the process in bits
 * 0-6; 0x7f in bits 0-7 for a stopped process, with the signal in bits 8-15. */
#pragma once
#include <sys/types.h>
#define WNOHANG 1
#define WUNTRACED 2
#define WCONTINUED 8
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
#define WTERMSIG(s) ((s) & 0x7f)
#define WSTOPSIG(s) WEXITSTATUS(s)
#define WIFEXITED(s) (WTERMSIG(s) == 0)
#define WIFSTOPPED(s) (((s) & 0xff) == 0x7f)
#define WIFSIGNALED(s) (WTERMSIG(s) != 0 && WTERMSIG(s) != 0x7f)
#define WIFCONTINUED(s) ((s) == 0xffff)
#define WCOREDUMP(s) ((s) & 0x80)
#ifdef __cplusplus
extern "C" {
#endif
pid_t wait(int *status);
pid_t waitpid(pid_t pid, int *status, int options);
#ifdef __cplusplus
}
#endif
