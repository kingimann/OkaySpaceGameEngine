/* <time.h> for okay-cc (ISO C 7.27, POSIX <time.h>): the same as <ctime>, and POSIX nanosleep
 * (lib/stdio.c, the Linux x86-64 system call 35). Our own header. */
#pragma once
#include <ctime>
extern "C" int nanosleep(struct timespec *req, struct timespec *rem);
/* POSIX clock_gettime (lib/time.c, the Linux x86-64 system call 228); the Linux clock numbers. */
typedef int clockid_t;
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
extern "C" int clock_gettime(clockid_t clk, struct timespec *ts);
