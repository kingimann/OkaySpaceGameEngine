/* The C file streams of okay-ms's runtime (Round 42): fopen, _wfopen, fclose, fread, fgetc, fgets, ungetc, fseek, ftell,
 * _fseeki64, _ftelli64, rewind, feof, ferror, clearerr, setvbuf, remove, rename, _wremove, _wrename, _fileno and _commit
 * on Windows file handles. The writing functions (fwrite, fputs, fputc, fprintf, fflush) stay in printf.c and reach a
 * file through the stream's head (struct okay_stream_head there). A file of its own, so only a program that opens a file
 * imports these kernel32 functions.
 * Written from ISO/IEC 9899 7.21 (7.21.2 text and binary streams, 7.21.5.3 the fopen modes, 7.21.7 and 7.21.8 the
 * character and direct input functions, 7.21.9 file positioning, 7.21.10 the error and end-of-file indicators, 7.21.4
 * remove and rename) and Microsoft's documentation of fopen and _wfopen (the "t" and "b" mode characters, text mode
 * translating CR-LF to LF on input and LF to CR-LF on output), _fileno, _commit and of CreateFileW, ReadFile, WriteFile,
 * SetFilePointerEx, FlushFileBuffers, CloseHandle, DeleteFileW and MoveFileExW. No code from any other project.
 * Round 43: output is buffered too (7.21.3 3, 7.21.5.6 setvbuf): a stream holds what is written in a buffer of 4096
 * bytes (Microsoft's default size) and writes it to the file when the buffer is full, on fflush, fclose, a seek, a read,
 * _commit and at the end of the program (exit or a return from main, 7.22.4.4: every open stream is flushed);
 * setvbuf chooses no buffer (_IONBF), or a buffer of the given size (_IOFBF; _IOLBF is the same, as Microsoft documents
 * for Win32), the caller's or one made here. In text mode a CTRL+Z byte (26) read from the file is an end of file, as
 * Microsoft's documentation of fopen says (it stays in the file: the next read sees it again). Before, every write went
 * straight to the file and CTRL+Z was an ordinary byte.
 * Own simplifications: reading goes through a buffer of 4096 bytes; a path given to fopen is UTF-8 (turned into UTF-16 for
 * CreateFileW); _fileno gives a number of this runtime that only _fileno's own callers (_commit) understand; at most 256
 * streams are open at once for _fileno (fopen itself has no limit). */

#include "okayrt_files.h"
__declspec(dllimport) int FlushFileBuffers(void *file);
__declspec(dllimport) int DeleteFileW(unsigned short *name);
__declspec(dllimport) int MoveFileExW(unsigned short *from, unsigned short *to, unsigned int flags);

#define OKAY_BUF 4096
#define OKAY_MAX_FILENO 256
/* The setvbuf modes of Microsoft's <stdio.h>. */
#define OKAY_IOFBF 0x0000
#define OKAY_IOLBF 0x0040
#define OKAY_IONBF 0x0004

/* runtime/startup.c: what the end of the program calls to flush every stream (set by the first fopen, Round 43). */
extern void (*__okay_stream_flush_all)(void);

/* The head (which, write, flush) is the same as printf.c's struct okay_stream_head. */
struct okay_cfile {
    int which; /* 3: a file stream */
    long long (*write)(void *stream, char *data, unsigned long long n);
    int (*flush)(void *stream);
    void *handle;
    int text;     /* text mode: CR-LF read as LF, LF written as CR-LF */
    int readable;
    int writable;
    int eof;
    int err;
    int pushed;   /* a character given back by ungetc, or -1 */
    int fileno;   /* its number for _fileno, or -1 */
    int append;   /* opened with "a": every write goes to the end */
    unsigned int buf_at;  /* the next unread byte of buf */
    unsigned int buf_len; /* the bytes in buf */
    unsigned char buf[OKAY_BUF];
    /* Output held back (Round 43): wbuf of wsize bytes holds wlen not yet written; nobuf for _IONBF; own_wbuf when
     * wbuf was made here (freed by fclose). wbuf is made at the first write. */
    char *wbuf;
    unsigned int wsize;
    unsigned int wlen;
    int nobuf;
    int own_wbuf;
    struct okay_cfile *next_open; /* every open stream, for fflush(NULL) and the end of the program */
};

static struct okay_cfile *okay_open_list;

static struct okay_cfile *okay_filenos[OKAY_MAX_FILENO];

/* UTF-8 to a new zero-terminated UTF-16 string (RFC 3629; a code point above U+FFFF becomes a surrogate pair, a byte
 * that does not start a valid sequence becomes U+FFFD). */
static unsigned short *okay_wide(char *s) {
    unsigned long long n;
    unsigned long long i;
    unsigned long long o;
    unsigned short *w;
    n = 0;
    while (s[n]) n = n + 1;
    w = (unsigned short *)malloc((n * 2 + 1) * 2);
    if (!w) return 0;
    i = 0;
    o = 0;
    while (i < n) {
        unsigned int b;
        unsigned int cp;
        unsigned int more;
        unsigned int k;
        b = (unsigned char)s[i];
        cp = 0xFFFD;
        more = 0;
        if (b < 0x80) cp = b;
        else if (b >= 0xC2 && b < 0xE0) { more = 1; cp = b & 0x1F; }
        else if (b >= 0xE0 && b < 0xF0) { more = 2; cp = b & 0x0F; }
        else if (b >= 0xF0 && b < 0xF5) { more = 3; cp = b & 0x07; }
        if (more > 0) {
            int good;
            good = i + more < n + 1;
            for (k = 1; good && k <= more; k = k + 1) {
                unsigned int c;
                if (i + k >= n) { good = 0; break; }
                c = (unsigned char)s[i + k];
                if ((c & 0xC0) != 0x80) good = 0;
                else cp = (cp << 6) | (c & 0x3F);
            }
            if (good && ((more == 1 && cp >= 0x80) || (more == 2 && cp >= 0x800) || (more == 3 && cp >= 0x10000)) &&
                cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                i = i + more;
            } else {
                cp = 0xFFFD;
            }
        }
        i = i + 1;
        if (cp >= 0x10000) {
            cp = cp - 0x10000;
            w[o] = (unsigned short)(0xD800 + (cp >> 10));
            w[o + 1] = (unsigned short)(0xDC00 + (cp & 0x3FF));
            o = o + 2;
        } else {
            w[o] = (unsigned short)cp;
            o = o + 1;
        }
    }
    w[o] = 0;
    return w;
}

/* Puts back the bytes read ahead into buf, so the file position is the stream's position again. */
static void okay_drop_buffer(struct okay_cfile *f) {
    long long back;
    back = (long long)(f->buf_len - f->buf_at);
    if (back > 0) SetFilePointerEx(f->handle, -back, 0, 1);
    f->buf_at = 0;
    f->buf_len = 0;
}

/* Writes n bytes to the file itself; 0 when all were written. */
static int okay_write_all(struct okay_cfile *f, char *data, unsigned long long n) {
    unsigned long long done;
    unsigned int wrote;
    done = 0;
    while (done < n) {
        unsigned long long part;
        part = n - done;
        if (part > 0x40000000ull) part = 0x40000000ull;
        wrote = 0;
        if (!WriteFile(f->handle, data + done, (unsigned int)part, &wrote, 0) || wrote == 0) {
            f->err = 1;
            return -1;
        }
        done = done + wrote;
    }
    return 0;
}

/* The output held back goes to the file (Round 43). */
static int okay_wflush(struct okay_cfile *f) {
    unsigned int n;
    n = f->wlen;
    f->wlen = 0;
    if (n == 0) return 0;
    return okay_write_all(f, f->wbuf, n);
}

/* n bytes of output (already translated for text mode) into the buffer, or to the file when there is no buffer or they
 * do not fit. 0 when all went. */
static int okay_put(struct okay_cfile *f, char *data, unsigned long long n) {
    unsigned long long i;
    if (!f->nobuf && f->wbuf == 0) {
        f->wbuf = (char *)malloc(OKAY_BUF);
        if (f->wbuf) {
            f->wsize = OKAY_BUF;
            f->own_wbuf = 1;
        }
    }
    if (f->nobuf || f->wbuf == 0) return okay_write_all(f, data, n);
    if (f->wlen + n > f->wsize && okay_wflush(f) != 0) return -1;
    if (n >= f->wsize) return okay_write_all(f, data, n);
    for (i = 0; i < n; i = i + 1) f->wbuf[f->wlen + i] = data[i];
    f->wlen = f->wlen + (unsigned int)n;
    return 0;
}

static long long okay_file_write(void *stream, char *data, unsigned long long n) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    if (!f->writable) {
        f->err = 1;
        return 0;
    }
    if (f->buf_len != 0) okay_drop_buffer(f);
    f->pushed = -1;
    if (!f->text) return okay_put(f, data, n) == 0 ? (long long)n : 0;
    /* Text mode: each LF goes out as CR-LF; the count returned is of the bytes given. */
    {
        char out[512];
        unsigned int used;
        unsigned long long i;
        used = 0;
        for (i = 0; i < n; i = i + 1) {
            if (used + 2 > 512) {
                if (okay_put(f, out, used) != 0) return (long long)i;
                used = 0;
            }
            if (data[i] == '\n') {
                out[used] = '\r';
                used = used + 1;
            }
            out[used] = data[i];
            used = used + 1;
        }
        if (used > 0 && okay_put(f, out, used) != 0) return 0;
        return (long long)n;
    }
}

static int okay_file_flush(void *stream) {
    struct okay_cfile *f;
    int r;
    f = (struct okay_cfile *)stream;
    /* The output held back is written; after reading, the read-ahead is given back (7.21.5.2 leaves that undefined for
     * an input stream; Microsoft's runtime drops the buffer). */
    r = okay_wflush(f);
    if (f->buf_len != 0) okay_drop_buffer(f);
    return r;
}

/* fflush(NULL) and the end of the program: every open stream (Round 43). */
static void okay_flush_all(void) {
    struct okay_cfile *f;
    for (f = okay_open_list; f; f = f->next_open) okay_file_flush((void *)f);
}

/* The next raw byte of the file, or -1 at the end (eof set) or on an error (err set). */
static int okay_raw_byte(struct okay_cfile *f) {
    unsigned int got;
    if (f->wlen != 0) okay_wflush(f); /* output held back goes first (Round 43) */
    if (f->buf_at >= f->buf_len) {
        got = 0;
        f->buf_at = 0;
        f->buf_len = 0;
        if (!ReadFile(f->handle, f->buf, OKAY_BUF, &got, 0)) {
            f->err = 1;
            return -1;
        }
        if (got == 0) {
            f->eof = 1;
            return -1;
        }
        f->buf_len = got;
    }
    f->buf_at = f->buf_at + 1;
    return f->buf[f->buf_at - 1];
}

int fgetc(void *stream) {
    struct okay_cfile *f;
    int c;
    f = (struct okay_cfile *)stream;
    if (!f || f->which != 3 || !f->readable) return -1;
    if (f->pushed >= 0) {
        c = f->pushed;
        f->pushed = -1;
        return c;
    }
    c = okay_raw_byte(f);
    if (c == 26 && f->text) {
        /* CTRL+Z ends a text stream (Microsoft's fopen documentation; Round 43): the byte stays unread. */
        f->buf_at = f->buf_at - 1;
        f->eof = 1;
        return -1;
    }
    if (c == '\r' && f->text) {
        int d;
        d = okay_raw_byte(f);
        if (d == '\n') return '\n';
        if (d >= 0) f->buf_at = f->buf_at - 1; /* the byte after a lone CR is read again next time */
        else f->eof = 0;                        /* the CR is a character of its own; the end comes next time */
    }
    return c;
}

int getc(void *stream) { return fgetc(stream); }

int ungetc(int c, void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    if (c < 0 || !f || f->which != 3 || f->pushed >= 0) return -1;
    f->pushed = c & 255;
    f->eof = 0;
    return c & 255;
}

unsigned long long fread(void *data, unsigned long long size, unsigned long long count, void *stream) {
    struct okay_cfile *f;
    unsigned char *out;
    unsigned long long want;
    unsigned long long have;
    f = (struct okay_cfile *)stream;
    if (size == 0 || count == 0 || !f || f->which != 3) return 0;
    if (!f->readable) {
        f->err = 1;
        return 0;
    }
    out = (unsigned char *)data;
    want = size * count;
    have = 0;
    if (f->wlen != 0) okay_wflush(f);
    if (f->text) {
        while (have < want) {
            int c;
            c = fgetc(stream);
            if (c < 0) break;
            out[have] = (unsigned char)c;
            have = have + 1;
        }
        return have / size;
    }
    if (f->pushed >= 0 && have < want) {
        out[have] = (unsigned char)f->pushed;
        f->pushed = -1;
        have = have + 1;
    }
    while (have < want && f->buf_at < f->buf_len) {
        out[have] = f->buf[f->buf_at];
        f->buf_at = f->buf_at + 1;
        have = have + 1;
    }
    while (have < want) {
        unsigned int got;
        unsigned long long part;
        part = want - have;
        if (part > 0x40000000ull) part = 0x40000000ull;
        got = 0;
        if (!ReadFile(f->handle, out + have, (unsigned int)part, &got, 0)) {
            f->err = 1;
            break;
        }
        if (got == 0) {
            f->eof = 1;
            break;
        }
        have = have + got;
    }
    return have / size;
}

char *fgets(char *buf, int count, void *stream) {
    int n;
    int c;
    if (count <= 0) return 0;
    n = 0;
    while (n + 1 < count) {
        c = fgetc(stream);
        if (c < 0) break;
        buf[n] = (char)c;
        n = n + 1;
        if (c == '\n') break;
    }
    if (n == 0) return 0;
    buf[n] = 0;
    return buf;
}

int _fseeki64(void *stream, long long offset, int origin) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    if (!f || f->which != 3 || origin < 0 || origin > 2) return -1;
    if (okay_wflush(f) != 0) return -1;
    if (origin == 1) offset = offset - (long long)(f->buf_len - f->buf_at) - (f->pushed >= 0 ? 1 : 0);
    f->buf_at = 0;
    f->buf_len = 0;
    f->pushed = -1;
    if (!SetFilePointerEx(f->handle, offset, 0, (unsigned int)origin)) {
        f->err = 1;
        return -1;
    }
    f->eof = 0;
    return 0;
}

int fseek(void *stream, long offset, int origin) { return _fseeki64(stream, (long long)offset, origin); }

long long _ftelli64(void *stream) {
    struct okay_cfile *f;
    long long at;
    f = (struct okay_cfile *)stream;
    if (!f || f->which != 3) return -1;
    at = 0;
    if (!SetFilePointerEx(f->handle, 0, &at, 1)) return -1;
    /* Output held back counts in an ordinary stream; an append stream writes at the end, so it is flushed first. */
    if (f->wlen != 0 && !f->append) return at + (long long)f->wlen;
    if (f->wlen != 0) {
        okay_wflush(f);
        if (!SetFilePointerEx(f->handle, 0, &at, 1)) return -1;
    }
    return at - (long long)(f->buf_len - f->buf_at) - (f->pushed >= 0 ? 1 : 0);
}

long ftell(void *stream) { return (long)_ftelli64(stream); }

void rewind(void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    _fseeki64(stream, 0, 0);
    if (f && f->which == 3) f->err = 0;
}

int feof(void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    return f && f->which == 3 ? f->eof : 0;
}

int ferror(void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    return f && f->which == 3 ? f->err : 0;
}

void clearerr(void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    if (f && f->which == 3) {
        f->err = 0;
        f->eof = 0;
    }
}

/* 7.21.5.6 and Microsoft's setvbuf: _IONBF, or _IOFBF / _IOLBF with a size from 2 to INT_MAX (the caller's buffer, or
 * one made here). The standard streams 0, 1 and 2 of printf.c are not buffered and keep that. */
int setvbuf(void *stream, char *buf, int mode, unsigned long long size) {
    struct okay_cfile *f;
    if (!stream) return -1;
    if (mode != OKAY_IONBF && mode != OKAY_IOFBF && mode != OKAY_IOLBF) return -1;
    if (mode != OKAY_IONBF && (size < 2 || size > 0x7FFFFFFFull)) return -1;
    if (*(int *)stream != 3) return 0;
    f = (struct okay_cfile *)stream;
    okay_wflush(f);
    if (f->own_wbuf) free(f->wbuf);
    f->wbuf = 0;
    f->own_wbuf = 0;
    f->wsize = 0;
    f->nobuf = mode == OKAY_IONBF;
    if (f->nobuf) return 0;
    if (buf) {
        f->wbuf = buf;
        f->wsize = (unsigned int)size;
        return 0;
    }
    f->wbuf = (char *)malloc(size);
    if (!f->wbuf) return -1;
    f->wsize = (unsigned int)size;
    f->own_wbuf = 1;
    return 0;
}

/* The mode string (7.21.5.3): "r", "w" or "a", then any of "+", "b", "t" (and Microsoft's other letters, passed over). */
static void *okay_open(unsigned short *wpath, char *mode) {
    struct okay_cfile *f;
    unsigned int access;
    unsigned int disposition;
    int plus;
    int text;
    int k;
    char kind;
    void *h;
    if (!wpath || !mode) return 0;
    kind = mode[0];
    if (kind != 'r' && kind != 'w' && kind != 'a') return 0;
    plus = 0;
    text = 1;
    for (k = 1; mode[k]; k = k + 1) {
        if (mode[k] == '+') plus = 1;
        else if (mode[k] == 'b') text = 0;
        else if (mode[k] == 't') text = 1;
        else if (mode[k] == ',') break; /* ",ccs=UTF-8" and the like are not read */
    }
    /* GENERIC_READ 0x80000000, GENERIC_WRITE 0x40000000, FILE_APPEND_DATA 4 (every write goes to the end), plus
     * SYNCHRONIZE and FILE_READ_ATTRIBUTES for an append stream that is not readable; CREATE_ALWAYS 2, OPEN_EXISTING 3,
     * OPEN_ALWAYS 4. */
    if (kind == 'r') {
        access = plus ? 0xC0000000u : 0x80000000u;
        disposition = 3;
    } else if (kind == 'w') {
        access = plus ? 0xC0000000u : 0x40000000u;
        disposition = 2;
    } else {
        access = plus ? (0x80000000u | 4u | 0x100000u) : (4u | 0x100000u | 0x80u);
        disposition = 4;
    }
    /* FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE; FILE_ATTRIBUTE_NORMAL 0x80. */
    h = CreateFileW(wpath, access, 7u, 0, disposition, 0x80u, 0);
    if (h == (void *)~0ull) return 0;
    f = (struct okay_cfile *)malloc(sizeof(struct okay_cfile));
    if (!f) {
        CloseHandle(h);
        return 0;
    }
    f->which = 3;
    f->write = okay_file_write;
    f->flush = okay_file_flush;
    f->handle = h;
    f->text = text;
    f->readable = kind == 'r' || plus;
    f->writable = kind != 'r' || plus;
    f->eof = 0;
    f->err = 0;
    f->pushed = -1;
    f->fileno = -1;
    f->buf_at = 0;
    f->buf_len = 0;
    f->append = kind == 'a';
    f->wbuf = 0;
    f->wsize = 0;
    f->wlen = 0;
    f->nobuf = 0;
    f->own_wbuf = 0;
    f->next_open = okay_open_list;
    okay_open_list = f;
    __okay_stream_flush_all = okay_flush_all;
    return f;
}

void *_wfopen(unsigned short *path, unsigned short *mode) {
    char narrow[16];
    int k;
    if (!path || !mode) return 0;
    for (k = 0; k < 15 && mode[k]; k = k + 1) narrow[k] = mode[k] < 128 ? (char)mode[k] : '?';
    narrow[k] = 0;
    return okay_open(path, narrow);
}

void *fopen(char *path, char *mode) {
    unsigned short *w;
    void *f;
    w = okay_wide(path);
    f = okay_open(w, mode);
    free(w);
    return f;
}

int fclose(void *stream) {
    struct okay_cfile *f;
    int ok;
    f = (struct okay_cfile *)stream;
    if (!f || f->which != 3) return -1;
    okay_wflush(f);
    if (f->own_wbuf) free(f->wbuf);
    {
        struct okay_cfile **at;
        for (at = &okay_open_list; *at; at = &(*at)->next_open)
            if (*at == f) {
                *at = f->next_open;
                break;
            }
    }
    ok = CloseHandle(f->handle);
    if (f->fileno >= 0) okay_filenos[f->fileno] = 0;
    f->which = -1;
    free(f);
    return ok ? 0 : -1;
}

/* Microsoft's _fileno: the stream's number (0, 1 and 2 for the standard streams; a file gets 3 and up the first time it
 * is asked), and _commit, which writes a file's data to the disk (FlushFileBuffers). */
int _fileno(void *stream) {
    struct okay_cfile *f;
    int k;
    if (!stream) return -1;
    if (*(int *)stream != 3) return *(int *)stream;
    f = (struct okay_cfile *)stream;
    if (f->fileno >= 0) return f->fileno + 3;
    for (k = 0; k < OKAY_MAX_FILENO; k = k + 1)
        if (!okay_filenos[k]) {
            okay_filenos[k] = f;
            f->fileno = k;
            return k + 3;
        }
    return -1;
}

int _commit(int fd) {
    if (fd < 3 || fd >= OKAY_MAX_FILENO + 3 || !okay_filenos[fd - 3]) return fd >= 0 && fd < 3 ? 0 : -1;
    okay_wflush(okay_filenos[fd - 3]);
    return FlushFileBuffers(okay_filenos[fd - 3]->handle) ? 0 : -1;
}

int _wremove(unsigned short *path) { return DeleteFileW(path) ? 0 : -1; }

/* MOVEFILE_COPY_ALLOWED 2: like Microsoft's rename, an existing target is not replaced. */
int _wrename(unsigned short *from, unsigned short *to) { return MoveFileExW(from, to, 2u) ? 0 : -1; }

int remove(char *path) {
    unsigned short *w;
    int r;
    w = okay_wide(path);
    r = w ? _wremove(w) : -1;
    free(w);
    return r;
}

int rename(char *from, char *to) {
    unsigned short *a;
    unsigned short *b;
    int r;
    a = okay_wide(from);
    b = okay_wide(to);
    r = a && b ? _wrename(a, b) : -1;
    free(a);
    free(b);
    return r;
}
