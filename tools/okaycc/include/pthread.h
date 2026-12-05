/* <pthread.h> for okay-cc (POSIX <pthread.h>). Our own header, and only a small part of it: std::thread
 * (<thread>) is okay-cc's thread interface (its threads take turns on one kernel thread), not POSIX threads.
 * Here are pthread_sigmask (declared by <signal.h>, lib/signal.c), pthread_t, pthread_self, which gives the
 * running std::thread's number (1 for the program's own: unique among the threads, as POSIX asks), and
 * pthread_equal. */
#pragma once
#include <signal.h>
extern "C" {
typedef unsigned long pthread_t;
pthread_t pthread_self(void);
int pthread_equal(pthread_t a, pthread_t b);
}
