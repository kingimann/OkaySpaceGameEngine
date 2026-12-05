#include <__okay_sysnum.h>
/* Files and sscanf for <cstdio> (ISO C 7.21: fopen, fclose, fread, fwrite, fgetc, fgets, fputc, fputs, fseek,
 * ftell, rewind, feof, ferror, clearerr, fflush, fprintf, remove, rename, putchar; puts is in extra.c), on the
 * Linux system calls read 0, write 1, open 2, close 3, lseek 8, rename 82 and unlink 87 (the x86-64
 * system call table). Our own code. Reads go through a 4096-byte buffer per file; writes are not
 * buffered (each fwrite is one write call), so there is nothing to lose if a program exits without
 * fclose. stdin, stdout and stderr are descriptors 0, 1 and 2. */
#if defined(__okaycc__)
#include "stdarg.h"
#else
#include <stdarg.h>
#endif
long syscall(long n, long a, long b, long c);
/* The calls that differ between x86-64 and AArch64 (lib/sys.c): the result, or the negated errno. */
long __okay_sys_open(const char *p, long flags, long mode);
long __okay_sys_unlink(const char *p);
long __okay_sys_rmdir(const char *p);
long __okay_sys_rename(const char *from, const char *to);
long __okay_sys_mkdir(const char *p, long mode);
long __okay_sys_chmod(const char *p, long mode);
long __okay_sys_readlink(const char *p, char *buf, long n);
long __okay_sys_access(const char *p, long mode);
long __okay_sys_pipe(int *fds);
long __okay_sys_poll(void *fds, long n, long timeoutMs);
long __okay_sys_stat(const char *p, int fd, int how, unsigned long *out);
char *malloc(int n);
void free(char *p);
int __okay_vdprintf(int fd, char *fmt, va_list ap);
void __okay_sink_flush(void);

struct __okay_file {
    int fd;
    int eof;
    int err;
    int pos;  /* next unread byte in buf */
    int len;  /* bytes in buf */
    char buf[4096];
};
typedef struct __okay_file FILE;

static FILE gIn = {0, 0, 0, 0, 0};
static FILE gOutF = {1, 0, 0, 0, 0};
static FILE gErr = {2, 0, 0, 0, 0};
FILE *stdin = &gIn;
FILE *stdout = &gOutF;
FILE *stderr = &gErr;

FILE *fopen(char *path, char *mode) {
    long flags;
    long fd;
    FILE *f;
    int plus;
    int k;
    plus = 0;
    for (k = 1; mode[k] != 0; k = k + 1)
        if (mode[k] == '+') plus = 1;
    /* O_RDONLY 0, O_WRONLY 1, O_RDWR 2, O_CREAT 64, O_TRUNC 512, O_APPEND 1024 */
    if (mode[0] == 'r') flags = plus ? 2 : 0;
    else if (mode[0] == 'w') flags = (plus ? 2 : 1) | 64 | 512;
    else if (mode[0] == 'a') flags = (plus ? 2 : 1) | 64 | 1024;
    else return 0;
    fd = __okay_sys_open(path, flags, 420); /* mode 0644 */
    if (fd < 0) return 0;
    f = (FILE *)malloc((int)sizeof(FILE));
    if (f == 0) {
        syscall(__NR_close, fd, 0, 0);
        return 0;
    }
    f->fd = (int)fd;
    f->eof = 0;
    f->err = 0;
    f->pos = 0;
    f->len = 0;
    return f;
}

int fclose(FILE *f) {
    long r;
    if (f == 0) return -1;
    r = syscall(__NR_close, (long)f->fd, 0, 0);
    if (f != stdin && f != stdout && f != stderr) free((char *)f);
    return r < 0 ? -1 : 0;
}

static int fill(FILE *f) {
    long r;
    f->pos = 0;
    f->len = 0;
    r = syscall(__NR_read, (long)f->fd, (long)f->buf, 4096);
    if (r < 0) {
        f->err = 1;
        return 0;
    }
    if (r == 0) {
        f->eof = 1;
        return 0;
    }
    f->len = (int)r;
    return 1;
}

int fgetc(FILE *f) {
    if (f->pos >= f->len && !fill(f)) return -1;
    f->pos = f->pos + 1;
    return (int)(unsigned char)f->buf[f->pos - 1];
}
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }

int ungetc(int c, FILE *f) {
    if (c < 0 || f->pos == 0) return -1;
    f->pos = f->pos - 1;
    f->buf[f->pos] = (char)c;
    f->eof = 0;
    return c;
}

char *fgets(char *s, int n, FILE *f) {
    int i;
    int c;
    i = 0;
    if (n <= 0) return 0;
    while (i < n - 1) {
        c = fgetc(f);
        if (c < 0) break;
        s[i] = (char)c;
        i = i + 1;
        if (c == '\n') break;
    }
    if (i == 0) return 0;
    s[i] = 0;
    return s;
}

unsigned long fread(char *p, unsigned long size, unsigned long count, FILE *f) {
    unsigned long want;
    unsigned long got;
    long r;
    if (size == 0 || count == 0) return 0;
    want = size * count;
    got = 0;
    while (got < want && f->pos < f->len) {
        p[got] = f->buf[f->pos];
        f->pos = f->pos + 1;
        got = got + 1;
    }
    while (got < want) {
        r = syscall(__NR_read, (long)f->fd, (long)(p + got), (long)(want - got));
        if (r < 0) {
            f->err = 1;
            break;
        }
        if (r == 0) {
            f->eof = 1;
            break;
        }
        got = got + (unsigned long)r;
    }
    return got / size;
}

/* A write discards what is buffered for reading: the descriptor is moved back to the logical position. */
static void dropReadBuffer(FILE *f) {
    if (f->pos < f->len) syscall(__NR_lseek, (long)f->fd, (long)(f->pos - f->len), 1);
    f->pos = 0;
    f->len = 0;
}

unsigned long fwrite(char *p, unsigned long size, unsigned long count, FILE *f) {
    unsigned long want;
    unsigned long done;
    long r;
    if (size == 0 || count == 0) return 0;
    if (f == stdout) __okay_sink_flush();
    dropReadBuffer(f);
    want = size * count;
    done = 0;
    while (done < want) {
        r = syscall(__NR_write, (long)f->fd, (long)(p + done), (long)(want - done));
        if (r <= 0) {
            f->err = 1;
            break;
        }
        done = done + (unsigned long)r;
    }
    return done / size;
}

int fputc(int c, FILE *f) {
    char b;
    b = (char)c;
    if (fwrite(&b, 1, 1, f) != 1) return -1;
    return (int)(unsigned char)b;
}
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }

int fputs(char *s, FILE *f) {
    unsigned long n;
    n = 0;
    while (s[n] != 0) n = n + 1;
    if (fwrite(s, 1, n, f) != n) return -1;
    return 1;
}

int fflush(FILE *f) {
    (void)f;
    __okay_sink_flush();
    return 0;
}

int fseek(FILE *f, long off, int whence) {
    long r;
    if (whence == 1) off = off - (long)(f->len - f->pos); /* SEEK_CUR from the logical position */
    f->pos = 0;
    f->len = 0;
    r = syscall(__NR_lseek, (long)f->fd, off, (long)whence);
    if (r < 0) return -1;
    f->eof = 0;
    return 0;
}

long ftell(FILE *f) {
    long r;
    r = syscall(__NR_lseek, (long)f->fd, 0, 1);
    if (r < 0) return -1;
    return r - (long)(f->len - f->pos);
}

void rewind(FILE *f) {
    fseek(f, 0, 0);
    f->err = 0;
}
/* setvbuf and setbuf (ISO C 7.21.5.6, 7.21.5.5): our writes are never held back (fwrite is one write call,
   printf writes at the end of each call), which every mode allows, so only the mode is checked: _IOFBF 0,
   _IOLBF 1, _IONBF 2 (<cstdio>). */
int setvbuf(FILE *f, char *buf, int mode, unsigned long size) {
    if (f == 0 || mode < 0 || mode > 2) return -1;
    return 0;
}
void setbuf(FILE *f, char *buf) {}
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->err; }
void clearerr(FILE *f) {
    f->eof = 0;
    f->err = 0;
}
int fileno(FILE *f) { return f->fd; }

int vfprintf(FILE *f, char *fmt, va_list ap) {
    dropReadBuffer(f);
    return __okay_vdprintf(f->fd, fmt, ap);
}
int fprintf(FILE *f, char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

int remove(char *path) { return __okay_sys_unlink(path) < 0 ? -1 : 0; }
int rename(char *from, char *to) { return __okay_sys_rename(from, to) < 0 ? -1 : 0; }

/* POSIX file descriptors (<fcntl.h>, <unistd.h>): open 2, close 3, read 0, lseek 8, fcntl 72,
 * fsync 74, ftruncate 77, unlink 87, getpid 39, nanosleep 35, access 21 (the x86-64 Linux system
 * call table). A failed call returns -1 and sets errno to the error number the kernel gave. */
int *__okay_errno(void);
static long sysResult(long r) {
    if (r < 0 && r > -4096) {
        *__okay_errno() = (int)-r;
        return -1;
    }
    return r;
}
int open(char *path, int flags, ...) {
    va_list ap;
    int mode = 0;
    if (flags & 64) { /* O_CREAT: the third argument is the mode */
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return (int)sysResult(__okay_sys_open(path, (long)flags, (long)mode));
}
int creat(char *path, int mode) { return open(path, 64 | 1 | 512, mode); }
int close(int fd) { return (int)sysResult(syscall(__NR_close, (long)fd, 0, 0)); }
/* POSIX pipe: the kernel writes the two descriptors as two ints (system call 22, pipe(2)). */
int pipe(int *fds) { return (int)sysResult(__okay_sys_pipe(fds)); }
long read(int fd, char *buf, long n) { return sysResult(syscall(__NR_read, (long)fd, (long)buf, n)); }
long lseek(int fd, long off, int whence) { return sysResult(syscall(__NR_lseek, (long)fd, off, (long)whence)); }
int fcntl(int fd, int cmd, ...) {
    va_list ap;
    long arg;
    va_start(ap, cmd);
    arg = va_arg(ap, long);
    va_end(ap);
    return (int)sysResult(syscall(__NR_fcntl, (long)fd, (long)cmd, arg));
}
int fsync(int fd) { return (int)sysResult(syscall(__NR_fsync, (long)fd, 0, 0)); }
int ftruncate(int fd, long len) { return (int)sysResult(syscall(__NR_ftruncate, (long)fd, len, 0)); }
int unlink(char *path) { return (int)sysResult(__okay_sys_unlink(path)); }
int rmdir(char *path) { return (int)sysResult(__okay_sys_rmdir(path)); }
long readlink(char *path, char *buf, unsigned long n) { return sysResult(__okay_sys_readlink(path, buf, (long)n)); }
int access(char *path, int mode) { return (int)sysResult(__okay_sys_access(path, (long)mode)); }
int getpid(void) { return (int)syscall(__NR_getpid, 0, 0, 0); }

/* POSIX <sys/stat.h>, <poll.h>, <dirent.h> and <dlfcn.h>: stat 4, fstat 5, lstat 6, poll 7, mkdir 83,
 * chmod 90, fchmod 91, umask 95 and getdents64 217 (the x86-64 Linux system call table). The stat
 * buffer is the kernel's struct stat, as include/sys/stat.h lays it out. */
int stat(char *path, char *buf) { return (int)sysResult(__okay_sys_stat(path, 0, 0, (unsigned long *)buf)); }
int fstat(int fd, char *buf) { return (int)sysResult(__okay_sys_stat(0, fd, 2, (unsigned long *)buf)); }
int lstat(char *path, char *buf) { return (int)sysResult(__okay_sys_stat(path, 0, 1, (unsigned long *)buf)); }
int poll(char *fds, unsigned long n, int timeout) { return (int)sysResult(__okay_sys_poll(fds, (long)n, (long)timeout)); }
int mkdir(char *path, unsigned int mode) { return (int)sysResult(__okay_sys_mkdir(path, (long)mode)); }
int chmod(char *path, unsigned int mode) { return (int)sysResult(__okay_sys_chmod(path, (long)mode)); }
int fchmod(int fd, unsigned int mode) { return (int)sysResult(syscall(__NR_fchmod, (long)fd, (long)mode, 0)); }
unsigned int umask(unsigned int mask) { return (unsigned int)syscall(__NR_umask, (long)mask, 0, 0); }
/* A directory stream: its descriptor and a buffer of getdents64 records (each: inode 8 bytes,
 * offset 8, record length 2, type 1, then the name and its zero), read from at pos up to len. */
struct __okay_dir {
    int fd;
    int pos;
    int len;
    char buf[4096];
};
struct __okay_dir *opendir(char *path) {
    struct __okay_dir *d;
    long fd;
    fd = sysResult(__okay_sys_open(path, 0200000 | 02000000, 0)); /* O_RDONLY | O_DIRECTORY | O_CLOEXEC */
    if (fd < 0) return 0;
    d = (struct __okay_dir *)malloc((int)sizeof(struct __okay_dir));
    if (!d) {
        syscall(__NR_close, fd, 0, 0);
        return 0;
    }
    d->fd = (int)fd;
    d->pos = 0;
    d->len = 0;
    return d;
}
char *readdir(struct __okay_dir *d) {
    char *ent;
    unsigned short reclen;
    if (d->pos >= d->len) {
        long n;
        n = sysResult(syscall(__NR_getdents64, (long)d->fd, (long)d->buf, (long)sizeof(d->buf)));
        if (n <= 0) return 0;
        d->pos = 0;
        d->len = (int)n;
    }
    ent = d->buf + d->pos;
    reclen = *(unsigned short *)(ent + 16);
    d->pos = d->pos + reclen;
    return ent;
}
int closedir(struct __okay_dir *d) {
    int r;
    r = (int)sysResult(syscall(__NR_close, (long)d->fd, 0, 0));
    free((char *)d);
    return r;
}
void rewinddir(struct __okay_dir *d) {
    syscall(__NR_lseek, (long)d->fd, 0, 0);
    d->pos = 0;
    d->len = 0;
}
int dirfd(struct __okay_dir *d) { return d->fd; }
/* Linux inotify (inotify(7)): inotify_init1 294, inotify_add_watch 254, inotify_rm_watch 255. */
int inotify_init1(int flags) { return (int)sysResult(syscall(__NR_inotify_init1, (long)flags, 0, 0)); }
int inotify_init(void) { return inotify_init1(0); }
int inotify_add_watch(int fd, char *path, unsigned int mask) {
    return (int)sysResult(syscall(__NR_inotify_add_watch, (long)fd, (long)path, (long)mask));
}
int inotify_rm_watch(int fd, int wd) { return (int)sysResult(syscall(__NR_inotify_rm_watch, (long)fd, (long)wd, 0)); }
/* Static programs have no dynamic loader: dlopen fails and dlerror says so once ([dlopen] in POSIX:
 * a null handle on failure, and dlerror returns null when there is no error to report). */
static int gDlErr = 0;
char *dlopen(char *file, int mode) {
    (void)file;
    (void)mode;
    gDlErr = 1;
    return 0;
}
char *dlsym(char *handle, char *name) {
    (void)handle;
    (void)name;
    gDlErr = 1;
    return 0;
}
int dlclose(char *handle) {
    (void)handle;
    return 0;
}
char *dlerror(void) {
    if (!gDlErr) return 0;
    gDlErr = 0;
    return "okay-cc programs are static: no shared libraries can be loaded";
}
struct __okay_timespec {
    long sec;
    long nsec;
};
int nanosleep(struct __okay_timespec *req, struct __okay_timespec *rem) {
    return (int)sysResult(syscall(__NR_nanosleep, (long)req, (long)rem, 0));
}
int usleep(unsigned int us) {
    struct __okay_timespec t;
    t.sec = us / 1000000;
    t.nsec = (long)(us % 1000000) * 1000;
    return nanosleep(&t, 0);
}
unsigned int sleep(unsigned int s) {
    struct __okay_timespec t;
    t.sec = s;
    t.nsec = 0;
    nanosleep(&t, 0);
    return 0;
}

/* sscanf and vsscanf (ISO C 7.21.6.2, 7.21.6.7, 7.21.6.14), our own code. A white-space directive
 * skips any white space; an ordinary character must match; a conversion is %, an optional '*' (read,
 * not stored), an optional width, an optional size (hh h l ll j z t L) and one of d i u o x X p (an
 * integer, strtol's rules, with the base the letter gives; i takes the base from the 0x or 0 prefix),
 * a e f g A E F G (a number, strtod's rules), s (characters up to white space), c (exactly width
 * characters, one by default, no white space skipped), [set] or [^set] (characters in the set) and n
 * (the characters read so far). The result is the number of objects stored, or EOF when the input
 * ends before the first conversion. */
double strtod(char *s, char **end);
static int scanSpace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int scanDigit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}
int vsscanf(char *s, char *fmt, va_list ap) {
    char *p;
    int stored;
    int done;
    p = s;
    stored = 0;
    done = 0;
    while (*fmt) {
        int skip;
        int width;
        int size;
        int conv;
        if (scanSpace((unsigned char)*fmt)) {
            while (scanSpace((unsigned char)*fmt)) ++fmt;
            while (scanSpace((unsigned char)*p)) ++p;
            continue;
        }
        if (*fmt != '%' || fmt[1] == '%') {
            if (*fmt == '%') {
                ++fmt;
                while (scanSpace((unsigned char)*p)) ++p;
            }
            if (*p == 0) return done ? stored : -1;
            if (*p != *fmt) return stored;
            ++p;
            ++fmt;
            continue;
        }
        ++fmt;
        skip = 0;
        if (*fmt == '*') {
            skip = 1;
            ++fmt;
        }
        width = 0;
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        size = 0; /* 1 char, 2 short, 3 long (also ll j z t), 4 long double */
        if (*fmt == 'h') {
            size = 2;
            if (*++fmt == 'h') {
                size = 1;
                ++fmt;
            }
        } else if (*fmt == 'l') {
            size = 3;
            if (*++fmt == 'l') ++fmt;
        } else if (*fmt == 'j' || *fmt == 'z' || *fmt == 't') {
            size = 3;
            ++fmt;
        } else if (*fmt == 'L') {
            size = 4;
            ++fmt;
        }
        conv = *fmt;
        if (conv == 0) return stored;
        ++fmt;
        if (conv == 'n') {
            if (!skip) {
                long n = (long)(p - s);
                if (size == 1) *va_arg(ap, char *) = (char)n;
                else if (size == 2) *va_arg(ap, short *) = (short)n;
                else if (size == 3) *va_arg(ap, long *) = n;
                else *va_arg(ap, int *) = (int)n;
            }
            continue;
        }
        if (conv != 'c' && conv != '[')
            while (scanSpace((unsigned char)*p)) ++p;
        if (*p == 0) return done ? stored : -1;
        if (width == 0) width = conv == 'c' ? 1 : 1 << 30;
        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X' || conv == 'p') {
            int base;
            int neg;
            int any;
            int left;
            unsigned long v;
            char *q;
            base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 : conv == 'i' ? 0 : 10;
            q = p;
            left = width;
            neg = 0;
            if (left > 0 && (*q == '-' || *q == '+')) {
                neg = *q == '-';
                ++q;
                --left;
            }
            if (left >= 2 && q[0] == '0' && (q[1] == 'x' || q[1] == 'X') && (base == 16 || base == 0) &&
                scanDigit((unsigned char)q[2]) < 16) {
                q += 2;
                left -= 2;
                base = 16;
            } else if (base == 0) {
                base = left > 0 && q[0] == '0' ? 8 : 10;
            }
            v = 0;
            any = 0;
            while (left > 0 && scanDigit((unsigned char)*q) < base) {
                v = v * (unsigned long)base + (unsigned long)scanDigit((unsigned char)*q);
                ++q;
                --left;
                any = 1;
            }
            if (!any) return stored;
            p = q;
            if (neg) v = (unsigned long)0 - v;
            if (!skip) {
                if (conv == 'p') *va_arg(ap, char **) = (char *)v;
                else if (size == 1) *va_arg(ap, char *) = (char)v;
                else if (size == 2) *va_arg(ap, short *) = (short)v;
                else if (size == 3) *va_arg(ap, long *) = (long)v;
                else *va_arg(ap, int *) = (int)v;
                ++stored;
            }
        } else if (conv == 'a' || conv == 'e' || conv == 'f' || conv == 'g' || conv == 'A' || conv == 'E' ||
                   conv == 'F' || conv == 'G') {
            char buf[128];
            char *end;
            int k;
            double d;
            for (k = 0; k < width && k < 127 && p[k] && !scanSpace((unsigned char)p[k]); ++k) buf[k] = p[k];
            buf[k] = 0;
            d = strtod(buf, &end);
            if (end == buf) return stored;
            p += end - buf;
            if (!skip) {
                if (size == 3 || size == 4) *va_arg(ap, double *) = d;
                else *va_arg(ap, float *) = (float)d;
                ++stored;
            }
        } else if (conv == 's') {
            char *out;
            out = skip ? 0 : va_arg(ap, char *);
            while (*p && !scanSpace((unsigned char)*p) && width > 0) {
                if (out) *out++ = *p;
                ++p;
                --width;
            }
            if (out) {
                *out = 0;
                ++stored;
            }
        } else if (conv == 'c') {
            char *out;
            int k;
            out = skip ? 0 : va_arg(ap, char *);
            for (k = 0; k < width; ++k)
                if (p[k] == 0) return stored;
            for (k = 0; k < width; ++k)
                if (out) out[k] = p[k];
            p += width;
            if (out) ++stored;
        } else if (conv == '[') {
            char *set;
            char *out;
            int negate;
            int any;
            negate = 0;
            if (*fmt == '^') {
                negate = 1;
                ++fmt;
            }
            set = fmt;
            if (*fmt == ']') ++fmt; /* a ']' first is in the set */
            while (*fmt && *fmt != ']') ++fmt;
            if (*fmt == 0) return stored;
            out = skip ? 0 : va_arg(ap, char *);
            any = 0;
            while (*p && width > 0) {
                char *c;
                int in;
                in = 0;
                for (c = set; c < fmt; ++c) {
                    if (c + 2 < fmt && c[1] == '-') { /* a range a-z (a '-' first or last is itself) */
                        if ((unsigned char)*p >= (unsigned char)c[0] && (unsigned char)*p <= (unsigned char)c[2]) in = 1;
                        c += 2;
                    } else if (*c == *p) {
                        in = 1;
                    }
                }
                if (in == negate) break;
                if (out) *out++ = *p;
                ++p;
                --width;
                any = 1;
            }
            ++fmt; /* the ']' */
            if (!any) return stored;
            if (out) {
                *out = 0;
                ++stored;
            }
        } else {
            return stored;
        }
        done = 1;
    }
    return stored;
}
int sscanf(char *s, char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsscanf(s, fmt, ap);
    va_end(ap);
    return n;
}
