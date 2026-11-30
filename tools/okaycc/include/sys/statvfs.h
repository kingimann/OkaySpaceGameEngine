/* <sys/statvfs.h> for okay-cc (POSIX <sys/statvfs.h>, statvfs(3)). Our own header, written from the
 * POSIX text: the members POSIX names, each an unsigned long here. statvfs and fstatvfs are in
 * lib/sys.c, on the Linux x86-64 system calls statfs 137 and fstatfs 138 (statfs(2)). */
#pragma once
#include <sys/types.h>
typedef unsigned long fsblkcnt_t;
typedef unsigned long fsfilcnt_t;
struct statvfs {
    unsigned long f_bsize;   /* the file system's block size */
    unsigned long f_frsize;  /* the fundamental block size: the unit of f_blocks, f_bfree, f_bavail */
    fsblkcnt_t f_blocks;     /* all blocks */
    fsblkcnt_t f_bfree;      /* free blocks */
    fsblkcnt_t f_bavail;     /* free blocks a process without privilege may use */
    fsfilcnt_t f_files;      /* all file serial numbers */
    fsfilcnt_t f_ffree;      /* free ones */
    fsfilcnt_t f_favail;     /* free ones a process without privilege may use */
    unsigned long f_fsid;
    unsigned long f_flag;    /* ST_RDONLY, ST_NOSUID */
    unsigned long f_namemax; /* the longest file name */
};
#define ST_RDONLY 1
#define ST_NOSUID 2
#ifdef __cplusplus
extern "C" {
#endif
int statvfs(const char *path, struct statvfs *buf);
int fstatvfs(int fd, struct statvfs *buf);
#ifdef __cplusplus
}
#endif
