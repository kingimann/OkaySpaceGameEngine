// okay-winrun test program (tools/okaywinrun/crt_tests.sh): round 6's kernel32 and user32 additions (fibers, mutexes,
// volumes and drive types, temporary file names, keyboard layout), compared with Wine. Our own test.
#include <windows.h>
#include <stdio.h>
#include <string.h>
static void* gMain; static void* gFib; static int gSteps;
static void WINAPI FiberProc(void* p) {
  printf("fiber start data=%d current=%d isfiber=%d\n", (int)(intptr_t)p, GetCurrentFiber() == gFib, IsThreadAFiber());
  for (int i = 0; i < 3; ++i) { double d = 1.5 * (i + 1); ++gSteps; printf("fiber step %d %.2f data=%d\n", i, d, (int)(intptr_t)GetFiberData()); SwitchToFiber(gMain); }
  printf("fiber last\n"); SwitchToFiber(gMain);
}
static DWORD WINAPI MutexThread(void* m) {
  DWORD w = WaitForSingleObject((HANDLE)m, 0); printf("other thread wait=%lu\n", w);
  SetLastError(0); BOOL r = ReleaseMutex((HANDLE)m); printf("other thread release=%d err=%lu\n", r, GetLastError());
  return 0;
}
int main(void) {
  printf("isfiber before=%d\n", IsThreadAFiber());
  gMain = ConvertThreadToFiber((void*)7);
  printf("converted=%d isfiber=%d data=%d\n", gMain != NULL, IsThreadAFiber(), (int)(intptr_t)GetFiberData());
  gFib = CreateFiber(256 * 1024, FiberProc, (void*)42);
  for (int i = 0; i < 4; ++i) { SwitchToFiber(gFib); printf("main back %d steps=%d current=%d\n", i, gSteps, GetCurrentFiber() == gMain); }
  DeleteFiber(gFib);
  printf("to thread=%d isfiber=%d\n", ConvertFiberToThread(), IsThreadAFiber());

  SetLastError(5); HANDLE m = CreateMutexA(NULL, TRUE, "Local\\okwr-test"); printf("mutex=%d err=%lu\n", m != NULL, GetLastError());
  HANDLE m2 = CreateMutexW(NULL, FALSE, L"Local\\okwr-test"); printf("second=%d err=%lu\n", m2 != NULL, GetLastError());
  printf("wait again=%lu\n", WaitForSingleObject(m, 0));
  HANDLE t = CreateThread(NULL, 0, MutexThread, m, 0, NULL); WaitForSingleObject(t, INFINITE); CloseHandle(t);
  printf("release=%d release=%d\n", ReleaseMutex(m), ReleaseMutex(m));
  SetLastError(0); printf("release more=%d err=%lu\n", ReleaseMutex(m), GetLastError());
  t = CreateThread(NULL, 0, MutexThread, m2, 0, NULL); WaitForSingleObject(t, INFINITE); CloseHandle(t);
  CloseHandle(m); CloseHandle(m2);
  HANDLE o = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\okwr-none"); printf("open none=%d err=%lu\n", o != NULL, GetLastError());

  wchar_t buf[MAX_PATH], vol[MAX_PATH];
  BOOL ok = GetVolumePathNameW(L"Z:\\tmp\\x.txt", buf, MAX_PATH); printf("volume path=%d %ls\n", ok, buf);
  printf("drive type=%u none=%u\n", GetDriveTypeW(L"Z:\\"), GetDriveTypeW(L"Z:\\no-such-folder-okwr\\"));
  ok = GetVolumeNameForVolumeMountPointW(L"Z:\\", vol, MAX_PATH); printf("volume name=%d %.10ls\n", ok, vol);
  SetLastError(0); ok = GetVolumeNameForVolumeMountPointW(L"Z:\\tmp", vol, MAX_PATH); printf("not a root=%d\n", ok);
  printf("system dir=%u\n", GetSystemDirectoryW(buf, MAX_PATH) > 0);
  // Microsoft documents the ending ".TMP"; Wine writes ".tmp": compared without case (okay_winrun.md, "On purpose different").
  UINT u = GetTempFileNameW(L".", L"okw", 0x1234, buf); for (wchar_t* c = buf; *c; ++c) *c = towlower(*c); printf("temp name=%u %ls\n", u, buf);
  u = GetTempFileNameW(L".", L"okw", 0, buf); DWORD a = GetFileAttributesW(buf); printf("temp made=%d exists=%d\n", u != 0, a != INVALID_FILE_ATTRIBUTES); DeleteFileW(buf);
  DWORD n = GetLongPathNameW(L".", buf, MAX_PATH); printf("long=%lu %ls\n", n, buf);
  SetLastError(0); n = GetLongPathNameW(L"no-such-okwr", buf, MAX_PATH); printf("long missing=%lu err=%lu\n", n, GetLastError());
  HANDLE me = OpenThread(THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId()); printf("open thread=%d id=%d\n", me != NULL, me && GetThreadId(me) == GetCurrentThreadId()); if (me) CloseHandle(me);
  SetLastError(0); me = OpenThread(THREAD_QUERY_INFORMATION, FALSE, 0x7FFFFFF0); printf("open bad=%d err=%lu\n", me != NULL, GetLastError());
  typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOEXW*);
  RtlGetVersionFn rgv = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
  OSVERSIONINFOEXW ov; memset(&ov, 0, sizeof ov); ov.dwOSVersionInfoSize = sizeof ov;
  LONG st = rgv ? rgv(&ov) : -1; printf("version st=%ld %lu.%lu build>=19041=%d platform=%lu type=%d\n", st, ov.dwMajorVersion, ov.dwMinorVersion, ov.dwBuildNumber >= 19041, ov.dwPlatformId, ov.wProductType);  // the build: 19045 here, 19043 under Wine
  HKL k = GetKeyboardLayout(0); printf("layout=%08llx\n", (unsigned long long)(uintptr_t)k);
  const wchar_t* chars = L"aZ5 ;?[~";
  for (const wchar_t* c = chars; *c; ++c) printf("scan '%lc'=%04x ", *c, (unsigned)(unsigned short)VkKeyScanExW(*c, k));
  printf("\nvsc A=%x up=%x enter=%x\n", MapVirtualKeyExW('A', MAPVK_VK_TO_VSC_EX, k), MapVirtualKeyExW(VK_UP, MAPVK_VK_TO_VSC_EX, k) & 0xFF /* the 0xE0 prefix: Microsoft documents it, Wine leaves it out */, MapVirtualKeyExW(VK_RETURN, MAPVK_VK_TO_VSC, k));
  return 0;
}
