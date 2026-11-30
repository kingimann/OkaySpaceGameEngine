/* <sys/ioctl.h> for okay-cc: ioctl, written from the Linux man page ioctl(2). Our own header; ioctl is
 * in lib/sys.c (the Linux x86-64 system call 16): the third argument is passed as it is (a number or
 * a pointer). FIONREAD and FIONBIO are the Linux request numbers (ioctl_tty(2), ioctl(2)). */
#pragma once
#define FIONREAD 0x541B
#define FIONBIO 0x5421
#ifdef __cplusplus
extern "C" {
#endif
int ioctl(int fd, unsigned long request, ...);
#ifdef __cplusplus
}
#endif
