// okay-winrun test program (tools/okaywinrun/crt_tests.sh), round 7: file sharing (CreateFileW's share modes against
// each other, DeleteFileW, MoveFileExW, msvcrt's _wsopen and fopen / remove), ReplaceFileW with a backup name,
// byte-range locks against each other (LockFileEx / UnlockFileEx), ReadFile / WriteFile at an OVERLAPPED offset,
// GetFinalPathNameByHandleW, RmStartSession, WinVerifyTrust on an unsigned program, and ShellExecuteExW starting a
// program. Compared with Wine. What Wine does differently on purpose (ReplaceFileW without a backup name, locks keeping
// ReadFile / WriteFile out, what the Restart Manager lists) is checked against Microsoft's documentation in documented.c.
// Our own test.
#include <windows.h>
#include <restartmanager.h>
#include <shellapi.h>
#include <softpub.h>
#include <wintrust.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

// One call: its result, and the last error when it failed (a successful call may leave any value there).
#define SHOW(label, call)                                                                     \
  do {                                                                                        \
    SetLastError(0);                                                                          \
    long r_ = (long)(call);                                                                   \
    DWORD e_ = GetLastError();                                                                \
    printf("%s: %ld err=%lu\n", label, r_, r_ ? 0ul : (unsigned long)e_);                     \
  } while (0)

static HANDLE Open(const wchar_t* name, DWORD access, DWORD share, DWORD disp) {
  return CreateFileW(name, access, share, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
}
static void Put(const wchar_t* name, const char* text) {
  HANDLE h = Open(name, GENERIC_WRITE, 0, CREATE_ALWAYS);
  DWORD n = 0;
  WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
  CloseHandle(h);
}
static void Show(const wchar_t* name) {
  char buf[64] = {0};
  DWORD n = 0;
  HANDLE h = Open(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
  if (h == INVALID_HANDLE_VALUE) { printf("  %ls: missing (%lu)\n", name, GetLastError()); return; }
  ReadFile(h, buf, sizeof buf - 1, &n, NULL);
  CloseHandle(h);
  printf("  %ls: [%s]\n", name, buf);
}
static void Second(const char* what, DWORD access1, DWORD share1, DWORD access2, DWORD share2) {
  HANDLE a = Open(L"okwr7_a.txt", access1, share1, OPEN_ALWAYS);
  SetLastError(0);
  HANDLE b = Open(L"okwr7_a.txt", access2, share2, OPEN_EXISTING);
  printf("%s: first=%d second=%d err=%lu\n", what, a != INVALID_HANDLE_VALUE, b != INVALID_HANDLE_VALUE,
         b == INVALID_HANDLE_VALUE ? GetLastError() : 0);
  if (b != INVALID_HANDLE_VALUE) CloseHandle(b);
  CloseHandle(a);
}

int main(int argc, char** argv) {
  if (argc > 1 && strcmp(argv[1], "child") == 0) {
    return argc > 2 && strcmp(argv[2], "word") == 0 ? 7 : 8;
  }
  setvbuf(stdout, NULL, _IONBF, 0);
  // ---- share modes ----
  Second("read/read shared", GENERIC_READ, FILE_SHARE_READ, GENERIC_READ, FILE_SHARE_READ);
  Second("read/write, first shares read only", GENERIC_READ, FILE_SHARE_READ, GENERIC_WRITE, FILE_SHARE_READ);
  Second("write/read, second shares read only", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, GENERIC_READ, FILE_SHARE_READ);
  Second("exclusive then read", GENERIC_READ | GENERIC_WRITE, 0, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE);
  Second("exclusive then attributes only", GENERIC_READ | GENERIC_WRITE, 0, 0, 0);
  Second("attributes only then exclusive", 0, 0, GENERIC_READ | GENERIC_WRITE, 0);
  Second("delete access, no share delete", GENERIC_READ, FILE_SHARE_READ, DELETE, FILE_SHARE_READ);
  Second("delete access, share delete", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, DELETE, FILE_SHARE_READ);
  {  // CREATE_ALWAYS on a file another handle holds without write sharing: refused, and nothing truncated
    Put(L"okwr7_a.txt", "keep me");
    HANDLE a = Open(L"okwr7_a.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    SetLastError(0);
    HANDLE b = Open(L"okwr7_a.txt", GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS);
    DWORD e = GetLastError();
    printf("create always while held: %d err=%lu\n", b != INVALID_HANDLE_VALUE, e);
    CloseHandle(a);
    Show(L"okwr7_a.txt");
  }
  {  // DeleteFile and MoveFileEx against an open file
    HANDLE a = Open(L"okwr7_a.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    SHOW("delete while open", DeleteFileW(L"okwr7_a.txt"));
    SHOW("move while open", MoveFileExW(L"okwr7_a.txt", L"okwr7_b.txt", 0));
    Put(L"okwr7_c.txt", "c");
    SHOW("replace an open target", MoveFileExW(L"okwr7_c.txt", L"okwr7_a.txt", MOVEFILE_REPLACE_EXISTING));
    CloseHandle(a);
    a = Open(L"okwr7_a.txt", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, OPEN_EXISTING);
    SHOW("move, share delete", MoveFileExW(L"okwr7_a.txt", L"okwr7_b.txt", 0));
    CloseHandle(a);
    SHOW("move onto existing", MoveFileExW(L"okwr7_b.txt", L"okwr7_c.txt", 0));
    SHOW("move replace, write through", MoveFileExW(L"okwr7_b.txt", L"okwr7_c.txt", MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    Show(L"okwr7_b.txt"); Show(L"okwr7_c.txt");
  }
  {  // msvcrt: _wsopen's share flag, fopen and remove
    int fd = _wsopen(L"okwr7_c.txt", _O_RDONLY, _SH_DENYRW);
    int fd2 = _wsopen(L"okwr7_c.txt", _O_RDONLY, _SH_DENYNO);
    printf("sopen denyrw=%d then denyno=%d errno=%d\n", fd >= 0, fd2 >= 0, fd2 < 0 ? errno : 0);
    SetLastError(0);
    HANDLE h = Open(L"okwr7_c.txt", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    DWORD e = GetLastError();
    printf("CreateFile while denyrw: %d err=%lu\n", h != INVALID_HANDLE_VALUE, e);
    if (fd2 >= 0) _close(fd2);
    _close(fd);
    FILE* f = fopen("okwr7_c.txt", "rb");
    int rr = remove("okwr7_c.txt");
    printf("remove while fopen'd: %d errno=%d\n", rr, rr ? errno : 0);
    fclose(f);
    printf("remove after fclose: %d\n", remove("okwr7_c.txt"));
  }
  // ---- ReplaceFileW with a backup name ----
  Put(L"okwr7_old.txt", "old"); Put(L"okwr7_new.txt", "new");
  SHOW("replace with backup", ReplaceFileW(L"okwr7_old.txt", L"okwr7_new.txt", L"okwr7_bak.txt", REPLACEFILE_WRITE_THROUGH, NULL, NULL));
  Show(L"okwr7_old.txt"); Show(L"okwr7_new.txt"); Show(L"okwr7_bak.txt");
  SHOW("replace a missing file", ReplaceFileW(L"okwr7_none.txt", L"okwr7_bak.txt", NULL, 0, NULL, NULL));
  // ---- locks against each other, and positioned transfers ----
  {
    Put(L"okwr7_l.txt", "0123456789abcdef");
    HANDLE a = Open(L"okwr7_l.txt", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    HANDLE b = Open(L"okwr7_l.txt", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    OVERLAPPED ov = {0}, o6 = {0};
    ov.Offset = 4;
    o6.Offset = 6;
    SHOW("lock a 4..8 exclusive", LockFileEx(a, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 4, 0, &ov));
    SHOW("lock b 6 shared", LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &o6));
    SHOW("lock a again 5", LockFile(a, 5, 0, 1, 0));
    SHOW("lock b 8..12", LockFile(b, 8, 0, 4, 0));
    SHOW("lock b 8..12 again", LockFile(b, 8, 0, 4, 0));
    printf("unlock a wrong range: %d\n", UnlockFile(a, 4, 0, 2, 0));  // its error: documented.c (Wine says ERROR_LOCK_VIOLATION)
    SHOW("unlock a", UnlockFileEx(a, 0, 4, 0, &ov));
    printf("unlock b 6: %d\n", UnlockFile(b, 6, 0, 1, 0));  // its error: documented.c (Wine says ERROR_LOCK_VIOLATION)
    SHOW("unlock b 8..12", UnlockFile(b, 8, 0, 4, 0));
    printf("unlock b again: %d\n", UnlockFile(b, 8, 0, 4, 0));  // its error: documented.c (Wine says ERROR_LOCK_VIOLATION)
    SHOW("lock b 6 shared now", LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &o6));
    SHOW("lock a 6 shared too", LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &o6));
    SHOW("lock a 0..10 exclusive", LockFileEx(a, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 10, 0, &(OVERLAPPED){0}));
    SHOW("unlock both", UnlockFileEx(a, 0, 1, 0, &o6) && UnlockFileEx(b, 0, 1, 0, &o6));
    CloseHandle(b);
    // OVERLAPPED offsets on a synchronous handle: the transfer is at the offset, the file pointer moves past it.
    char buf[8] = {0};
    DWORD n = 0;
    OVERLAPPED o2 = {0};
    o2.Offset = 10;
    BOOL r = WriteFile(a, "WXYZ", 4, &n, &o2);
    printf("write at 10: %d n=%lu pointer=%lu internalHigh=%lu\n", r, n, SetFilePointer(a, 0, NULL, FILE_CURRENT), (DWORD)o2.InternalHigh);
    o2.Offset = 12;
    r = ReadFile(a, buf, 6, &n, &o2);
    printf("read at 12: %d n=%lu [%s] pointer=%lu\n", r, n, buf, SetFilePointer(a, 0, NULL, FILE_CURRENT));
    o2.Offset = 100;
    SetLastError(0);
    r = ReadFile(a, buf, 4, &n, &o2);
    DWORD e = GetLastError();
    printf("read past the end: %d n=%lu err=%lu internal=%lx\n", r, n, e, (unsigned long)o2.Internal);
    SetFilePointer(a, 100, NULL, FILE_BEGIN);
    r = ReadFile(a, buf, 4, &n, NULL);
    printf("read past the end, no overlapped: %d n=%lu\n", r, n);
    CloseHandle(a);
    Show(L"okwr7_l.txt");
  }
  // ---- GetFinalPathNameByHandleW ----
  {
    wchar_t cwd[MAX_PATH], name[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    HANDLE h = Open(L"okwr7_l.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    DWORD n = GetFinalPathNameByHandleW(h, name, MAX_PATH, 0);
    const size_t c = wcslen(cwd);
    printf("final name: n=%lu prefix=%.6ls same folder=%d tail=%ls\n", n, name, n > c + 4 && _wcsnicmp(name + 4, cwd, c) == 0,
           n > c + 4 ? name + 4 + c : L"?");
    printf("too small: %lu (needed %lu)\n", GetFinalPathNameByHandleW(h, name, 5, 0), n + 1);
    n = GetFinalPathNameByHandleW(h, name, MAX_PATH, VOLUME_NAME_NONE);
    printf("no volume: n=%lu ends=%d\n", n, n > 12 && wcscmp(name + n - 12, L"\\okwr7_l.txt") == 0);
    CloseHandle(h);
  }
  // ---- Restart Manager: a session ----
  {
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {0};
    DWORD rc = RmStartSession(&session, 0, key);
    printf("rm start: %lu\n", rc);  // the key: documented.c (Wine's is empty)
    wchar_t full[MAX_PATH];
    GetFullPathNameW(L"okwr7_old.txt", MAX_PATH, full, NULL);
    LPCWSTR files[1] = {full};
    rc = RmRegisterResources(session, 1, files, 0, NULL, 0, NULL);
    printf("rm register: %lu\n", rc);
    printf("rm end: %lu\n", RmEndSession(session));
  }
  // ---- WinVerifyTrust on this (unsigned) program ----
  {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    WINTRUST_FILE_INFO fi = {sizeof fi};
    fi.pcwszFilePath = self;
    WINTRUST_DATA wd = {sizeof wd};
    wd.dwUIChoice = WTD_UI_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG st = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    LONG cl = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    printf("verify unsigned: %lx close: %ld\n", (unsigned long)st, cl);
  }
  // ---- ShellExecuteExW starts a program ----
  {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    SHELLEXECUTEINFOW sei = {sizeof sei};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = self;
    sei.lpParameters = L"child word";
    sei.nShow = SW_HIDE;
    BOOL ok = ShellExecuteExW(&sei);
    DWORD code = 0;
    if (ok && sei.hProcess) { WaitForSingleObject(sei.hProcess, INFINITE); GetExitCodeProcess(sei.hProcess, &code); CloseHandle(sei.hProcess); }
    printf("shell execute: %d inst>32=%d exit=%lu\n", ok, (INT_PTR)sei.hInstApp > 32, code);
    SHELLEXECUTEINFOW none = {sizeof none};
    none.fMask = SEE_MASK_FLAG_NO_UI;
    none.lpFile = L"okwr7-no-such-program.exe";
    SetLastError(0);
    ok = ShellExecuteExW(&none);
    DWORD e = GetLastError();
    printf("shell execute missing: %d err=%lu inst=%d\n", ok, e, (int)(INT_PTR)none.hInstApp);
  }
  const wchar_t* left[] = {L"okwr7_a.txt", L"okwr7_b.txt", L"okwr7_c.txt", L"okwr7_old.txt", L"okwr7_new.txt", L"okwr7_bak.txt", L"okwr7_l.txt"};
  for (int i = 0; i < 7; ++i) DeleteFileW(left[i]);
  {  // strftime's long date (%#c / %#x): the "C" locale's day keeps its leading zero
    struct tm t = {0};
    t.tm_year = 123; t.tm_mon = 10; t.tm_mday = 4; t.tm_wday = 6; t.tm_hour = 22; t.tm_min = 3; t.tm_sec = 9;
    char b[100];
    strftime(b, sizeof b, "%#c|%#x|%#d", &t);
    printf("strftime %s\n", b);
  }
  printf("done\n");
  return 0;
}
