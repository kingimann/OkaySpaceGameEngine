// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): what okay-winrun round 3 added for the engine's player
// that runs without a display (kernel32 threads, semaphores, handles, debugger, console, system; advapi32; msvcrt
// _putenv_s / ungetwc; ws2_32 WSAIoctl), compared with Wine. Only results Windows documents are printed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <windows.h>

static volatile LONG counter = 0;
static volatile LONG stop = 0;
static DWORD WINAPI Spin(void* arg) {
  (void)arg;
  while (!stop) InterlockedIncrement(&counter);
  return 7;
}
static DWORD WINAPI Quick(void* arg) { return (DWORD)(INT_PTR)arg; }
BOOLEAN WINAPI SystemFunction036(PVOID, ULONG);

int main(void) {
  // threads: the pseudo handle, a real handle for it, priorities, times
  printf("current=%p\n", GetCurrentThread());
  HANDLE self = NULL;
  BOOL ok = DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
  printf("dup=%d same-id=%d\n", ok, GetThreadId(self) == GetCurrentThreadId());
  BOOL p1 = SetThreadPriority(self, THREAD_PRIORITY_ABOVE_NORMAL);
  int p2 = GetThreadPriority(GetCurrentThread());
  BOOL p3 = SetThreadPriority(self, 7);
  printf("prio set=%d get=%d bad=%d err=%lu\n", p1, p2, p3, GetLastError());
  SetThreadPriority(self, THREAD_PRIORITY_NORMAL);
  FILETIME c, e, k, u;
  ok = GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u);
  printf("times=%d created=%d exit=%lu\n", ok, c.dwHighDateTime != 0, e.dwHighDateTime);
  CloseHandle(self);

  // suspend a running thread: it stops counting; its registers can be read; resumed, it counts again
  HANDLE t = CreateThread(NULL, 0, Spin, NULL, 0, NULL);
  while (counter < 1000) Sleep(1);
  DWORD before = SuspendThread(t);
  LONG a = counter; Sleep(50); LONG b = counter;
  CONTEXT ctx; memset(&ctx, 0, sizeof ctx); ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
  ok = GetThreadContext(t, &ctx);
  printf("suspend=%lu stopped=%d context=%d rip=%d rsp=%d\n", before, a == b, ok, ctx.Rip != 0, ctx.Rsp != 0);
  DWORD s1 = SuspendThread(t), r1 = ResumeThread(t), r2 = ResumeThread(t);  // one call at a time (argument order is not fixed)
  printf("suspend again=%lu resume=%lu resume=%lu\n", s1, r1, r2);
  LONG d = counter; Sleep(50);
  printf("running again=%d\n", counter != d);
  stop = 1;
  WaitForSingleObject(t, INFINITE);
  DWORD code = 0; GetExitCodeThread(t, &code);
  ok = GetThreadTimes(t, &c, &e, &k, &u);
  printf("exit=%lu times=%d exited=%d\n", code, ok, e.dwHighDateTime != 0);
  CloseHandle(t);
  t = CreateThread(NULL, 0, Quick, (void*)5, CREATE_SUSPENDED, NULL);
  DWORD w1 = WaitForSingleObject(t, 20), r3 = ResumeThread(t), r4 = ResumeThread(t);
  printf("created suspended: wait=%lu resume=%lu resume=%lu\n", w1, r3, r4);
  WaitForSingleObject(t, INFINITE); GetExitCodeThread(t, &code); printf("quick exit=%lu\n", code); CloseHandle(t);

  // semaphores
  HANDLE s = CreateSemaphoreA(NULL, 1, 2, NULL);
  DWORD sw1 = WaitForSingleObject(s, 0), sw2 = WaitForSingleObject(s, 0);
  printf("sem wait=%lu again=%lu\n", sw1, sw2);
  LONG prev = -1;
  ok = ReleaseSemaphore(s, 2, &prev); printf("release=%d prev=%ld ", ok, prev);
  ok = ReleaseSemaphore(s, 1, &prev); printf("over=%d err=%lu\n", ok, GetLastError());
  DWORD flags = 9;
  ok = GetHandleInformation(s, &flags); printf("info=%d flags=%lu ", ok, flags);
  CloseHandle(s);
  ok = GetHandleInformation(s, &flags); printf("closed=%d err=%lu\n", ok, GetLastError());
  HANDLE bad = CreateSemaphoreA(NULL, 3, 2, NULL);
  printf("bad sem=%p err=%lu\n", bad, GetLastError());

  // the debugger, processes, affinity, the clock, locked pages
  BOOL remote = 5;
  BOOL rd = CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote);
  printf("debugger=%d remote=%d %d\n", IsDebuggerPresent(), rd, remote);
  OutputDebugStringA("nobody sees this\n");
  HANDLE p = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, GetCurrentProcessId());
  printf("openprocess=%d\n", p != NULL);
  CloseHandle(p);
  DWORD_PTR pm = 0, sm = 0;
  ok = GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
  BOOL as = SetProcessAffinityMask(GetCurrentProcess(), pm);
  printf("affinity=%d nonzero=%d inside=%d set=%d\n", ok, pm != 0, (pm & ~sm) == 0, as);
  DWORD adj, inc; BOOL dis;
  printf("adjustment=%d\n", GetSystemTimeAdjustment(&adj, &inc, &dis));
  void* page = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  BOOL vl = VirtualLock(page, 4096), vu = VirtualUnlock(page, 4096);
  printf("lock=%d unlock=%d\n", vl, vu);
  VirtualFree(page, 0, MEM_RELEASE);

  // the console: redirected output is not a console
  DWORD mode = 0;
  ok = GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
  printf("console=%d err=%lu\n", ok, GetLastError());

  // folders and the locale name
  WCHAR w[MAX_PATH];
  UINT n = GetWindowsDirectoryW(w, MAX_PATH);
  UINT small = GetWindowsDirectoryW(w, 3);
  printf("windir=%u small=%u\n", n, small);
  n = GetSystemWindowsDirectoryW(w, MAX_PATH);
  printf("syswindir=%u %c%c\n", n, (char)w[1], (char)w[2]);
  printf("locale>0=%d\n", GetUserDefaultLocaleName(w, LOCALE_NAME_MAX_LENGTH) > 0);
  ok = CreateDirectoryA("sysdir", NULL); printf("mkdir=%d ", ok);
  ok = CreateDirectoryA("sysdir", NULL); printf("again=%d err=%lu ", ok, GetLastError());
  printf("rmdir=%d\n", RemoveDirectoryW(L"sysdir"));

  // (CancelIoEx with nothing pending: refused.c, where Wine differs from Microsoft's documentation)

  // advapi32
  unsigned char rnd[32] = {0};
  printf("rtlgenrandom=%d\n", SystemFunction036(rnd, sizeof rnd) ? 1 : 0);
  DWORD size = 0;
  printf("regget=%ld\n", (long)RegGetValueW(HKEY_CURRENT_USER, L"Software\\OkaySpaceNoSuchKey", L"x", RRF_RT_ANY, NULL, NULL, &size));

  // msvcrt
  int e1 = _putenv_s("OKAYW_SYS", "value");
  printf("putenv_s=%d [%s] ", e1, getenv("OKAYW_SYS"));
  int e2 = _putenv_s("OKAYW_SYS", "");
  printf("remove=%d %d\n", e2, getenv("OKAYW_SYS") == NULL);
  FILE* fp = fopen("sysw.txt", "w"); fputs("ab", fp); fclose(fp);
  fp = fopen("sysw.txt", "r");
  wint_t c1 = fgetwc(fp); wint_t back = ungetwc(L'z', fp); wint_t c2 = fgetwc(fp); wint_t c3 = fgetwc(fp);
  printf("ungetwc %c %c %c %c\n", (char)c1, (char)back, (char)c2, (char)c3);
  fclose(fp); remove("sysw.txt");

  // ws2_32
  WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET so = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  BOOL report = FALSE; DWORD got = 0;
  int rc = WSAIoctl(so, 0x9800000C /* SIO_UDP_CONNRESET */, &report, sizeof report, NULL, 0, &got, NULL, NULL);
  u_long on = 1;
  int rc2 = WSAIoctl(so, FIONBIO, &on, sizeof on, NULL, 0, &got, NULL, NULL);
  printf("wsaioctl=%d fionbio=%d\n", rc, rc2);
  closesocket(so); WSACleanup();
  return 0;
}
