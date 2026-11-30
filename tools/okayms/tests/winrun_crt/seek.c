/* Negative file offsets through the C runtime's 32-bit long (fseek, _lseek, ftell, _tell) and kernel32's CopyFileW /
 * CopyFileA / CopyFileExW, GetFileTime / SetFileTime, SetFileAttributes, FileTimeToLocalFileTime and back,
 * GetFileAttributesExA and CompareFileTime (tools/okayms/tests/test_winrun_crt.cpp compares the output with Wine's).
 * Round 5: a negative fseek offset arrived in okay-winrun as a large positive one (Microsoft's long is 32 bits), and the
 * kernel32 functions were missing (okay-ms's own runtime calls them: test_engine_link's link_runtime_files).
 * Written for these tests from Microsoft's documentation of each function. */
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <string.h>

static void show(const char* what, long v) { printf("%s %ld\n", what, v); }

int main(void) {
    FILE* f = fopen("seek_a.txt", "wb");
    fputs("0123456789abcdef", f);
    fclose(f);
    f = fopen("seek_a.txt", "rb");
    int r = fseek(f, -3, SEEK_END);
    show("fseek(-3, END)", r);
    show("ftell", ftell(f));
    show("fgetc", fgetc(f));
    r = fseek(f, -10, SEEK_CUR);
    show("fseek(-10, CUR)", r);
    show("ftell", ftell(f));
    show("fgetc", fgetc(f));
    show("ungetc", ungetc('X', f));
    show("fgetc", fgetc(f));
    r = fseek(f, -2, SEEK_CUR);
    show("fseek(-2, CUR)", r);
    show("fgetc", fgetc(f));
    r = fseek(f, -100, SEEK_SET);
    show("fseek(-100, SET) fails", r != 0);
    fclose(f);

    int fd = _open("seek_a.txt", _O_RDONLY | _O_BINARY);
    show("_lseek(-4, END)", _lseek(fd, -4, SEEK_END));
    show("_lseek(-2, CUR)", _lseek(fd, -2, SEEK_CUR));
    show("_tell", _tell(fd));
    char c = 0;
    _read(fd, &c, 1);
    show("_read", c);
    _close(fd);

    DeleteFileA("seek_b.txt");
    BOOL ok = CopyFileW(L"seek_a.txt", L"seek_b.txt", TRUE);
    show("CopyFileW", ok);
    ok = CopyFileW(L"seek_a.txt", L"seek_b.txt", TRUE);
    show("CopyFileW onto an existing file with failIfExists", ok);
    show("  last error", (long)GetLastError());
    f = fopen("seek_a.txt", "ab");
    fputs("XY", f);
    fclose(f);
    ok = CopyFileA("seek_a.txt", "seek_b.txt", FALSE);
    show("CopyFileA replacing", ok);
    f = fopen("seek_b.txt", "rb");
    char buf[64] = {0};
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    printf("copy holds %u bytes: %s\n", (unsigned)n, buf);
    ok = CopyFileW(L"seek_missing.txt", L"seek_c.txt", FALSE);
    show("CopyFileW of a missing file", ok);
    show("  last error", (long)GetLastError());
    ok = CopyFileExW(L"seek_a.txt", L"seek_b.txt", NULL, NULL, NULL, COPY_FILE_FAIL_IF_EXISTS);
    show("CopyFileExW with COPY_FILE_FAIL_IF_EXISTS", ok);
    show("  last error", (long)GetLastError());
    WIN32_FILE_ATTRIBUTE_DATA a, b;
    GetFileAttributesExA("seek_a.txt", GetFileExInfoStandard, &a);
    GetFileAttributesExA("seek_b.txt", GetFileExInfoStandard, &b);
    show("same last-write time", CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0);

    /* Times of an open file: set the last-write time to 2020-02-29 12:34:56.5 UTC, read it back. */
    HANDLE h = CreateFileW(L"seek_b.txt", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    show("CreateFileW", h != INVALID_HANDLE_VALUE);
    SYSTEMTIME want = {2020, 2, 6, 29, 12, 34, 56, 500};
    FILETIME ft, got, none;
    SystemTimeToFileTime(&want, &ft);
    show("SetFileTime", SetFileTime(h, NULL, NULL, &ft));
    show("GetFileTime", GetFileTime(h, NULL, &none, &got));
    show("last-write time as set", CompareFileTime(&ft, &got) == 0);
    CloseHandle(h);
    GetFileAttributesExA("seek_b.txt", GetFileExInfoStandard, &b);
    show("seen by GetFileAttributesExA", CompareFileTime(&ft, &b.ftLastWriteTime) == 0);
    FILETIME later = ft;
    later.dwLowDateTime += 10000000;
    show("CompareFileTime earlier", CompareFileTime(&ft, &later));
    show("CompareFileTime later", CompareFileTime(&later, &ft));

    /* Local time and back gives the same FILETIME. */
    FILETIME local, back;
    show("FileTimeToLocalFileTime", FileTimeToLocalFileTime(&ft, &local));
    show("LocalFileTimeToFileTime", LocalFileTimeToFileTime(&local, &back));
    show("round trip", CompareFileTime(&ft, &back) == 0);

    /* Read-only and back. */
    show("SetFileAttributesW(READONLY)", SetFileAttributesW(L"seek_b.txt", FILE_ATTRIBUTE_READONLY));
    show("read-only now", (GetFileAttributesW(L"seek_b.txt") & FILE_ATTRIBUTE_READONLY) != 0);
    show("SetFileAttributesA(NORMAL)", SetFileAttributesA("seek_b.txt", FILE_ATTRIBUTE_NORMAL));
    show("read-only now", (GetFileAttributesW(L"seek_b.txt") & FILE_ATTRIBUTE_READONLY) != 0);
    show("SetFileAttributesW of a missing file", SetFileAttributesW(L"seek_missing.txt", FILE_ATTRIBUTE_NORMAL));
    show("  last error", (long)GetLastError());

    DeleteFileA("seek_a.txt");
    DeleteFileA("seek_b.txt");
    return 0;
}
