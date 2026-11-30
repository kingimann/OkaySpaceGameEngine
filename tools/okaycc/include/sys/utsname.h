/* <sys/utsname.h> for okay-cc (POSIX <sys/utsname.h>, uname(2)). Our own header: the five members POSIX
 * names and the Linux domain name, each 65 bytes, in the order the x86-64 Linux kernel fills them
 * (system call 63). uname is in lib/sys.c. */
#pragma once
struct utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};
#ifdef __cplusplus
extern "C" {
#endif
int uname(struct utsname *u);
#ifdef __cplusplus
}
#endif
