/* <dirent.h> for okay-cc (POSIX <dirent.h>). Our own header, written from the POSIX text; the
 * functions are in lib/stdio.c, on the Linux x86-64 system calls open 2 and getdents64 217.
 * struct dirent is the record getdents64 writes (inode, offset, record length, type, name), so
 * readdir returns a record in the stream's buffer; it is valid until the next readdir or closedir.
 * d_type uses the Linux DT_ values. */
#pragma once
#include <sys/types.h>
struct dirent {
    ino_t d_ino;
    off_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
};
typedef struct __okay_dir DIR;
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#ifdef __cplusplus
extern "C" {
#endif
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
void rewinddir(DIR *d);
int dirfd(DIR *d);
#ifdef __cplusplus
}
#endif
