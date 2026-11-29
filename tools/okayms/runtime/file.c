/* The file device behind okay-ms's <fstream> (stdinc/okay_fstream; Round 41): __okay_file_open, _read, _write, _seek
 * and _close on Windows file handles. A file of its own, so only a program that opens a file stream imports these
 * kernel32 functions. Written from ISO/IEC 14882 [filebuf.members] (the open modes and what each means, given there as
 * the C fopen modes of ISO/IEC 9899 7.21.5.3) and Microsoft's documentation of CreateFileA, ReadFile, WriteFile,
 * SetFilePointerEx and CloseHandle (their parameters and constants).
 * Own simplifications: no text-mode translation (a '\n' is written as one byte, as with ios_base::binary; Microsoft's
 * C runtime writes "\r\n" in text mode), the path is given to CreateFileA as it is (the process's code page, not
 * UTF-8), and a file is shared for reading and writing while it is open. */
__declspec(dllimport) void *CreateFileA(char *name, unsigned int access, unsigned int share, void *security,
                                        unsigned int disposition, unsigned int flags, void *template_file);
__declspec(dllimport) int ReadFile(void *file, void *buffer, unsigned int n, unsigned int *got, void *overlapped);
__declspec(dllimport) int WriteFile(void *file, void *data, unsigned int n, unsigned int *wrote, void *overlapped);
__declspec(dllimport) int SetFilePointerEx(void *file, long long distance, long long *position, unsigned int method);
__declspec(dllimport) int CloseHandle(void *file);
void *malloc(unsigned long long n);
void free(void *p);

/* ios_base::openmode bits as okay_iostream defines them. */
#define OKAY_APP 1
#define OKAY_ATE 2
#define OKAY_BINARY 4
#define OKAY_IN 8
#define OKAY_OUT 16
#define OKAY_TRUNC 32

struct okay_file {
    void *handle;
    int append; /* every write goes to the end ("a" and "a+") */
};

void *__okay_file_open(char *path, unsigned int mode) {
    unsigned int access;
    unsigned int disposition;
    unsigned int m;
    int append;
    void *h;
    struct okay_file *f;
    m = mode & (OKAY_IN | OKAY_OUT | OKAY_TRUNC | OKAY_APP);
    append = 0;
    /* [filebuf.members] table: out or out|trunc "w"; out|app or app "a"; in "r"; in|out "r+"; in|out|trunc "w+";
       in|out|app or in|app "a+". Any other combination fails. GENERIC_READ 0x80000000, GENERIC_WRITE 0x40000000;
       CREATE_ALWAYS 2, OPEN_EXISTING 3, OPEN_ALWAYS 4. */
    if (m == OKAY_OUT || m == (OKAY_OUT | OKAY_TRUNC)) {
        access = 0x40000000u;
        disposition = 2;
    } else if (m == (OKAY_OUT | OKAY_APP) || m == OKAY_APP) {
        access = 0x40000000u;
        disposition = 4;
        append = 1;
    } else if (m == OKAY_IN) {
        access = 0x80000000u;
        disposition = 3;
    } else if (m == (OKAY_IN | OKAY_OUT)) {
        access = 0xC0000000u;
        disposition = 3;
    } else if (m == (OKAY_IN | OKAY_OUT | OKAY_TRUNC)) {
        access = 0xC0000000u;
        disposition = 2;
    } else if (m == (OKAY_IN | OKAY_OUT | OKAY_APP) || m == (OKAY_IN | OKAY_APP)) {
        access = 0xC0000000u;
        disposition = 4;
        append = 1;
    } else {
        return 0;
    }
    /* FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_ATTRIBUTE_NORMAL; INVALID_HANDLE_VALUE is -1. */
    h = CreateFileA(path, access, 7, 0, disposition, 0x80, 0);
    if (h == (void *)-1) return 0;
    f = (struct okay_file *)malloc(sizeof(struct okay_file));
    if (f == 0) {
        CloseHandle(h);
        return 0;
    }
    f->handle = h;
    f->append = append;
    if (mode & OKAY_ATE) SetFilePointerEx(h, 0, 0, 2);
    return f;
}

long long __okay_file_read(void *file, char *out, long long n) {
    struct okay_file *f;
    unsigned int got;
    f = (struct okay_file *)file;
    got = 0;
    if (f == 0 || n <= 0) return 0;
    if (n > 0x7FFFFFFF) n = 0x7FFFFFFF;
    if (!ReadFile(f->handle, out, (unsigned int)n, &got, 0)) return -1;
    return (long long)got;
}

long long __okay_file_write(void *file, char *data, long long n) {
    struct okay_file *f;
    unsigned int wrote;
    f = (struct okay_file *)file;
    wrote = 0;
    if (f == 0 || n <= 0) return 0;
    if (n > 0x7FFFFFFF) n = 0x7FFFFFFF;
    if (f->append) SetFilePointerEx(f->handle, 0, 0, 2);
    if (!WriteFile(f->handle, data, (unsigned int)n, &wrote, 0)) return -1;
    return (long long)wrote;
}

/* dir is ios_base::seekdir (beg 0, cur 1, end 2), the same numbers as FILE_BEGIN, FILE_CURRENT and FILE_END. Returns
   the new position, or -1. */
long long __okay_file_seek(void *file, long long off, int dir) {
    struct okay_file *f;
    long long at;
    f = (struct okay_file *)file;
    at = 0;
    if (f == 0 || dir < 0 || dir > 2) return -1;
    if (!SetFilePointerEx(f->handle, off, &at, (unsigned int)dir)) return -1;
    return at;
}

void __okay_file_close(void *file) {
    struct okay_file *f;
    f = (struct okay_file *)file;
    if (f == 0) return;
    CloseHandle(f->handle);
    free(f);
}
