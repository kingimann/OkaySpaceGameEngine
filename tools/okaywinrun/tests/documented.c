// okay-winrun test program (tools/okaywinrun/crt_tests.sh), round 7: what Wine 9 does differently from Microsoft's
// documentation, so it is checked against the documentation instead of compared with Wine (each check names what it
// expects and why). Symbolic links (CreateSymbolicLinkW; Wine 9 reports success and makes none), ReplaceFileW without a
// backup name (Wine 9 fails it), byte-range locks keeping ReadFile and WriteFile out ("Locking a region of a file gives
// the threads of the locking process exclusive access to the specified region"; Wine does not enforce them), the
// Restart Manager listing the process that holds a file (Wine's lists none), and MOVEFILE_DELAY_UNTIL_REBOOT (no
// restart here: refused). The exit code is the number of failed checks. Our own test.
#include <windows.h>
#include <restartmanager.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

static int gFailed, gPassed;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (cond) ++gPassed;                                                         \
    else { ++gFailed; printf("FAIL line %d: %s (last error %lu)\n", __LINE__, #cond, GetLastError()); } \
  } while (0)

static HANDLE Open(const wchar_t* name, DWORD access, DWORD share, DWORD disp, DWORD flags) {
  return CreateFileW(name, access, share, NULL, disp, flags ? flags : FILE_ATTRIBUTE_NORMAL, NULL);
}
static void Put(const wchar_t* name, const char* text) {
  HANDLE h = Open(name, GENERIC_WRITE, 0, CREATE_ALWAYS, 0);
  DWORD n = 0;
  WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
  CloseHandle(h);
}
static int Has(const wchar_t* name, const char* text) {
  char buf[64] = {0};
  DWORD n = 0;
  HANDLE h = Open(name, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  ReadFile(h, buf, sizeof buf - 1, &n, NULL);
  CloseHandle(h);
  return strcmp(buf, text) == 0;
}
static int EndsWith(const wchar_t* s, const wchar_t* tail) {
  size_t a = wcslen(s), b = wcslen(tail);
  return a >= b && wcscmp(s + a - b, tail) == 0;
}

int main(void) {
  // ---- ReplaceFileW without a backup: the replacement takes the replaced file's place ----
  Put(L"okwr7o_old.txt", "old");
  Put(L"okwr7o_new.txt", "new");
  CHECK(ReplaceFileW(L"okwr7o_old.txt", L"okwr7o_new.txt", NULL, 0, NULL, NULL));
  CHECK(Has(L"okwr7o_old.txt", "new"));
  CHECK(GetFileAttributesW(L"okwr7o_new.txt") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
  SetLastError(0);
  CHECK(!ReplaceFileW(L"okwr7o_old.txt", L"okwr7o_none.txt", NULL, 0, NULL, NULL) && GetLastError() == ERROR_FILE_NOT_FOUND);
  {  // a replaced file another handle holds without FILE_SHARE_DELETE is not replaced
    Put(L"okwr7o_new.txt", "newer");
    HANDLE h = Open(L"okwr7o_old.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, 0);
    CHECK(!ReplaceFileW(L"okwr7o_old.txt", L"okwr7o_new.txt", NULL, 0, NULL, NULL) && GetLastError() == ERROR_SHARING_VIOLATION);
    CloseHandle(h);
    CHECK(Has(L"okwr7o_old.txt", "new") && Has(L"okwr7o_new.txt", "newer"));
  }

  // ---- locks keep the other handle out ----
  {
    Put(L"okwr7o_l.txt", "0123456789abcdef");
    HANDLE a = Open(L"okwr7o_l.txt", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING, 0);
    HANDLE b = Open(L"okwr7o_l.txt", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING, 0);
    char buf[8] = {0};
    DWORD n = 0;
    CHECK(LockFile(a, 4, 0, 4, 0));         // exclusive 4..8
    CHECK(LockFile(b, 12, 0, 2, 0) == 1);   // exclusive 12..14
    SetFilePointer(b, 2, NULL, FILE_BEGIN);
    CHECK(!ReadFile(b, buf, 4, &n, NULL) && GetLastError() == ERROR_LOCK_VIOLATION);   // reaches into a's lock
    SetFilePointer(b, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(b, buf, 4, &n, NULL) && n == 4 && memcmp(buf, "0123", 4) == 0);     // outside it
    SetFilePointer(a, 4, NULL, FILE_BEGIN);
    CHECK(ReadFile(a, buf, 4, &n, NULL) && n == 4 && memcmp(buf, "4567", 4) == 0);     // the holder reads its own range
    SetFilePointer(a, 4, NULL, FILE_BEGIN);
    CHECK(WriteFile(a, "XY", 2, &n, NULL) && n == 2);                                   // and writes it
    SetFilePointer(a, 12, NULL, FILE_BEGIN);
    CHECK(!WriteFile(a, "Q", 1, &n, NULL) && GetLastError() == ERROR_LOCK_VIOLATION);   // b's lock keeps a out
    OVERLAPPED o = {0};
    o.Offset = 6;
    CHECK(!WriteFile(b, "Q", 1, &n, &o) && GetLastError() == ERROR_LOCK_VIOLATION);     // at an OVERLAPPED offset too
    // Unlocking a range that is not exactly one that was locked: ERROR_NOT_LOCKED ("The segment is already unlocked";
    // Wine says ERROR_LOCK_VIOLATION).
    CHECK(!UnlockFile(a, 4, 0, 2, 0) && GetLastError() == ERROR_NOT_LOCKED);
    CHECK(UnlockFile(a, 4, 0, 4, 0) && UnlockFile(b, 12, 0, 2, 0));
    CHECK(!UnlockFile(a, 4, 0, 4, 0) && GetLastError() == ERROR_NOT_LOCKED);
    o.Offset = 6;
    CHECK(WriteFile(b, "Q", 1, &n, &o) && n == 1);
    // A shared lock keeps everyone's writes out, the holder's too, and lets reads through.
    o.Offset = 0;
    CHECK(LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY, 0, 2, 0, &o));
    SetFilePointer(a, 0, NULL, FILE_BEGIN);
    CHECK(!WriteFile(a, "R", 1, &n, NULL) && GetLastError() == ERROR_LOCK_VIOLATION);
    SetFilePointer(b, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(b, buf, 2, &n, NULL) && n == 2);
    CHECK(UnlockFileEx(a, 0, 2, 0, &o));
    CloseHandle(a);
    CloseHandle(b);
    CHECK(Has(L"okwr7o_l.txt", "0123XYQ789abcdef"));
  }

  // ---- the Restart Manager lists the process that holds a file ----
  {
    wchar_t full[MAX_PATH];
    GetFullPathNameW(L"okwr7o_l.txt", MAX_PATH, full, NULL);
    LPCWSTR files[1] = {full};
    DWORD session = 0, reasons = 9;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {0};
    CHECK(RmStartSession(&session, 0, key) == ERROR_SUCCESS && wcslen(key) == 32);
    CHECK(RmRegisterResources(session, 1, files, 0, NULL, 0, NULL) == ERROR_SUCCESS);
    UINT needed = 9, count = 0;
    CHECK(RmGetList(session, &needed, &count, NULL, &reasons) == ERROR_SUCCESS && needed == 0 && count == 0);
    HANDLE h = Open(L"okwr7o_l.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, 0);
    CHECK(RmGetList(session, &needed, &count, NULL, &reasons) == ERROR_MORE_DATA && needed == 1);
    RM_PROCESS_INFO info[4];
    count = 4;
    CHECK(RmGetList(session, &needed, &count, info, &reasons) == ERROR_SUCCESS && count == 1 && reasons == 0);
    CHECK(count == 1 && info[0].Process.dwProcessId == GetCurrentProcessId() && info[0].AppStatus == RmStatusRunning);
    CHECK(count == 1 && EndsWith(info[0].strAppName, L".exe"));
    CloseHandle(h);
    CHECK(RmEndSession(session) == ERROR_SUCCESS);
    CHECK(RmEndSession(session) == ERROR_INVALID_HANDLE);
  }

  // ---- symbolic links ----
  {
    wchar_t name[MAX_PATH];
    WIN32_FIND_DATAW fd;
    Put(L"okwr7o_target.txt", "target");
    DeleteFileW(L"okwr7o_link.txt");
    CHECK(CreateSymbolicLinkW(L"okwr7o_link.txt", L"okwr7o_target.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    CHECK(!CreateSymbolicLinkW(L"okwr7o_link.txt", L"okwr7o_target.txt", 0) && GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(!CreateSymbolicLinkW(L"okwr7o_x.txt", L"okwr7o_target.txt", 0x100) && GetLastError() == ERROR_INVALID_PARAMETER);
    DWORD attrs = GetFileAttributesW(L"okwr7o_link.txt");
    CHECK(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) && !(attrs & FILE_ATTRIBUTE_DIRECTORY));
    HANDLE f = FindFirstFileW(L"okwr7o_link.txt", &fd);
    CHECK(f != INVALID_HANDLE_VALUE && fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK && (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT));
    if (f != INVALID_HANDLE_VALUE) FindClose(f);
    CHECK(Has(L"okwr7o_link.txt", "target"));  // opening a link opens what it points at
    HANDLE h = Open(L"okwr7o_link.txt", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, 0);
    DWORD n = GetFinalPathNameByHandleW(h, name, MAX_PATH, 0);
    CHECK(n > 0 && n < MAX_PATH && EndsWith(name, L"\\okwr7o_target.txt") && wcsncmp(name, L"\\\\?\\", 4) == 0);
    CloseHandle(h);
    h = Open(L"okwr7o_link.txt", 0, FILE_SHARE_READ, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS);
    CHECK(h != INVALID_HANDLE_VALUE);
    n = GetFinalPathNameByHandleW(h, name, MAX_PATH, 0);
    CHECK(n > 0 && EndsWith(name, L"\\okwr7o_link.txt"));  // the link itself
    BY_HANDLE_FILE_INFORMATION bi;
    CHECK(GetFileInformationByHandle(h, &bi) && (bi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT));
    CloseHandle(h);
    CHECK(DeleteFileW(L"okwr7o_link.txt"));
    CHECK(GetFileAttributesW(L"okwr7o_link.txt") == INVALID_FILE_ATTRIBUTES && Has(L"okwr7o_target.txt", "target"));
    // A link to a missing file: it is there itself, but opening it finds nothing.
    CHECK(CreateSymbolicLinkW(L"okwr7o_dangling.txt", L"okwr7o_nothing.txt", 0));
    attrs = GetFileAttributesW(L"okwr7o_dangling.txt");
    CHECK(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT));
    SetLastError(0);
    CHECK(Open(L"okwr7o_dangling.txt", GENERIC_READ, 0, OPEN_EXISTING, 0) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(DeleteFileW(L"okwr7o_dangling.txt"));
    // A folder link, with a relative target.
    CreateDirectoryW(L"okwr7o_dir", NULL);
    Put(L"okwr7o_dir\\inside.txt", "inside");
    CHECK(CreateSymbolicLinkW(L"okwr7o_dirlink", L"okwr7o_dir", SYMBOLIC_LINK_FLAG_DIRECTORY));
    attrs = GetFileAttributesW(L"okwr7o_dirlink");
    CHECK(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) && (attrs & FILE_ATTRIBUTE_DIRECTORY));
    CHECK(Has(L"okwr7o_dirlink\\inside.txt", "inside"));
    CHECK(!DeleteFileW(L"okwr7o_dirlink") && GetLastError() == ERROR_ACCESS_DENIED);
    CHECK(RemoveDirectoryW(L"okwr7o_dirlink"));
    CHECK(Has(L"okwr7o_dir\\inside.txt", "inside"));
    DeleteFileW(L"okwr7o_dir\\inside.txt");
    CHECK(RemoveDirectoryW(L"okwr7o_dir"));
  }

  // ---- no restart to wait for ----
  Put(L"okwr7o_a.txt", "a");
  CHECK(!MoveFileExW(L"okwr7o_a.txt", L"okwr7o_b.txt", MOVEFILE_DELAY_UNTIL_REBOOT) && GetLastError() == ERROR_NOT_SUPPORTED);
  CHECK(Has(L"okwr7o_a.txt", "a"));
  // ---- ShellExecuteExW: a document or another verb has no program here ----
  {
    SHELLEXECUTEINFOW sei = {sizeof sei};
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"properties";
    sei.lpFile = L"okwr7o_a.txt";
    CHECK(!ShellExecuteExW(&sei) && (INT_PTR)sei.hInstApp == SE_ERR_NOASSOC);
  }
  const wchar_t* left[] = {L"okwr7o_old.txt", L"okwr7o_new.txt", L"okwr7o_l.txt", L"okwr7o_target.txt", L"okwr7o_a.txt"};
  for (int i = 0; i < 5; ++i) DeleteFileW(left[i]);
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed;
}
