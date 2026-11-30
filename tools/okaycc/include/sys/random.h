/* <sys/random.h> for okay-cc: getrandom, written from the Linux man page getrandom(2). Our own
 * header; getrandom is in lib/sys.c (the Linux x86-64 system call 318). It fills buf with up to n
 * random bytes and returns how many, or -1 with errno set. */
#pragma once
#include <sys/types.h>
#define GRND_NONBLOCK 0x0001
#define GRND_RANDOM 0x0002
#define GRND_INSECURE 0x0004
#ifdef __cplusplus
extern "C" {
#endif
ssize_t getrandom(void *buf, size_t n, unsigned int flags);
#ifdef __cplusplus
}
#endif
