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
 * Own simplifications: reading goes through a buffer of 4096 bytes, writing goes straight to the file (setvbuf changes
 * nothing); in text mode a CTRL+Z byte is not an end of file; a path given to fopen is UTF-8 (turned into UTF-16 for
 * CreateFileW); _fileno gives a number of this runtime that only _fileno's own callers (_commit) understand; at most 256
 * streams are open at once for _fileno (fopen itself has no limit). */

__declspec(dllimport) void *CreateFileW(unsigned short *name, unsigned int access, unsigned int share, void *security,
                                        unsigned int disposition, unsigned int flags, void *template_file);
__declspec(dllimport) int ReadFile(void *file, void *buffer, unsigned int n, unsigned int *got, void *overlapped);
__declspec(dllimport) int WriteFile(void *file, void *data, unsigned int n, unsigned int *wrote, void *overlapped);
__declspec(dllimport) int SetFilePointerEx(void *file, long long distance, long long *position, unsigned int method);
__declspec(dllimport) int FlushFileBuffers(void *file);
__declspec(dllimport) int CloseHandle(void *file);
__declspec(dllimport) int DeleteFileW(unsigned short *name);
__declspec(dllimport) int MoveFileExW(unsigned short *from, unsigned short *to, unsigned int flags);
void *malloc(unsigned long long n);
void free(void *p);

#define OKAY_BUF 4096
#define OKAY_MAX_FILENO 256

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
    unsigned int buf_at;  /* the next unread byte of buf */
    unsigned int buf_len; /* the bytes in buf */
    unsigned char buf[OKAY_BUF];
};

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

static long long okay_file_write(void *stream, char *data, unsigned long long n) {
    struct okay_cfile *f;
    unsigned int wrote;
    unsigned long long done;
    f = (struct okay_cfile *)stream;
    if (!f->writable) {
        f->err = 1;
        return 0;
    }
    if (f->buf_len != 0) okay_drop_buffer(f);
    f->pushed = -1;
    if (!f->text) {
        done = 0;
        while (done < n) {
            unsigned long long part;
            part = n - done;
            if (part > 0x40000000ull) part = 0x40000000ull;
            wrote = 0;
            if (!WriteFile(f->handle, data + done, (unsigned int)part, &wrote, 0) || wrote == 0) {
                f->err = 1;
                return (long long)done;
            }
            done = done + wrote;
        }
        return (long long)n;
    }
    /* Text mode: each LF goes out as CR-LF; the count returned is of the bytes given. */
    {
        char out[512];
        unsigned int used;
        unsigned long long i;
        used = 0;
        for (i = 0; i < n; i = i + 1) {
            if (used + 2 > 512) {
                if (!WriteFile(f->handle, out, used, &wrote, 0) || wrote != used) {
                    f->err = 1;
                    return (long long)i;
                }
                used = 0;
            }
            if (data[i] == '\n') {
                out[used] = '\r';
                used = used + 1;
            }
            out[used] = data[i];
            used = used + 1;
        }
        if (used > 0 && (!WriteFile(f->handle, out, used, &wrote, 0) || wrote != used)) {
            f->err = 1;
            return 0;
        }
        return (long long)n;
    }
}

static int okay_file_flush(void *stream) {
    struct okay_cfile *f;
    f = (struct okay_cfile *)stream;
    /* Nothing is held back on output; after reading, the read-ahead is given back (7.21.5.2 leaves that undefined for an
     * input stream; Microsoft's runtime drops the buffer). */
    if (f->buf_len != 0) okay_drop_buffer(f);
    return 0;
}

/* The next raw byte of the file, or -1 at the end (eof set) or on an error (err set). */
static int okay_raw_byte(struct okay_cfile *f) {
    unsigned int got;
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

int setvbuf(void *stream, char *buf, int mode, unsigned long long size) { return 0; }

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
