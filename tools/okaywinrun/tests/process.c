// okay-winrun test program (tools/okaywinrun/crt_tests.sh): starting other programs (CreateProcessW with its command
// line rules, standard handles on a pipe, exit codes, TerminateProcess, job objects, _spawnv, _cwait, system,
// the standard environment variables; round 7: CREATE_SUSPENDED and ResumeThread, PeekNamedPipe copying the bytes it
// reports, a named mutex seen from another process), compared with Wine. The program starts copies of itself with "child"
// arguments. Our own test.
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <string.h>
static int child(int argc, char** argv) {
  if (!strcmp(argv[2], "args")) { for (int i = 3; i < argc; ++i) printf("[%s]", argv[i]); printf("\n"); return argc; }
  if (!strcmp(argv[2], "exit")) return atoi(argv[3]);
  if (!strcmp(argv[2], "env")) { const char* v = getenv("OKWR_TEST"); printf("env=%s\n", v ? v : "(none)"); return 0; }
  if (!strcmp(argv[2], "sleep")) { Sleep(20000); return 9; }
  if (!strcmp(argv[2], "mutex")) {
    SetLastError(0); HANDLE m = CreateMutexW(NULL, TRUE, L"Local\\okwr-cross"); DWORD e = GetLastError();
    HANDLE o = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\okwr-cross");
    HANDLE n = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\okwr-cross-none"); DWORD e2 = GetLastError();
    printf("child mutex=%d err=%lu open=%d none=%d err=%lu", m != NULL, e, o != NULL, n != NULL, e2);
    return 0;
  }
  if (!strcmp(argv[2], "say")) { printf("said"); fflush(stdout); return 4; }
  if (!strcmp(argv[2], "cwd")) { char b[MAX_PATH]; GetCurrentDirectoryA(MAX_PATH, b); const char* l = strrchr(b, '\\'); printf("cwd ends %s\n", l ? l + 1 : b); return 0; }
  return 100;
}
static DWORD run(const wchar_t* cmd, char* out, int outSize, const void* env, const wchar_t* cwd) {
  SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE}; HANDLE r, w;
  CreatePipe(&r, &w, &sa, 0); SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si = {0}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = w; si.hStdError = w; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi; wchar_t line[512]; wcscpy(line, cmd);
  if (!CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | (env ? CREATE_UNICODE_ENVIRONMENT : 0), (void*)env, cwd, &si, &pi)) { CloseHandle(r); CloseHandle(w); return 0xFFFFFFFF; }
  CloseHandle(w);
  int got = 0; DWORD n;
  while (got < outSize - 1 && ReadFile(r, out + got, outSize - 1 - got, &n, NULL) && n > 0) got += n;
  out[got] = 0; for (char* p = out; *p; ++p) if (*p == '\r' || *p == '\n') *p = ' ';
  DWORD err = GetLastError();
  WaitForSingleObject(pi.hProcess, INFINITE); DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code);
  printf("  read end err=%lu\n", err);
  CloseHandle(r); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); return code;
}
int main(int argc, char** argv) {
  if (argc > 2 && !strcmp(argv[1], "child")) return child(argc, argv);
  wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
  wchar_t cmd[512]; char out[512];
  swprintf(cmd, 512, L"\"%ls\" child args plain \"two words\" a\\\\b \"q\\\"uote\" \"\" back\\\\\\\"x end\"\"q", self);
  DWORD code = run(cmd, out, sizeof out, NULL, NULL); printf("args code=%lu out=%s\n", code, out);
  swprintf(cmd, 512, L"\"%ls\" child exit 42", self); code = run(cmd, out, sizeof out, NULL, NULL); printf("exit code=%lu\n", code);
  const wchar_t env[] = L"OKWR_TEST=hello\0PATH=C:\\windows\0SYSTEMROOT=C:\\windows\0";
  swprintf(cmd, 512, L"\"%ls\" child env", self); code = run(cmd, out, sizeof out, env, NULL); printf("env code=%lu out=%s\n", code, out);
  CreateDirectoryW(L"okwr-proc-dir", NULL);
  swprintf(cmd, 512, L"\"%ls\" child cwd", self); code = run(cmd, out, sizeof out, NULL, L"okwr-proc-dir"); printf("cwd code=%lu out=%s\n", code, out);
  RemoveDirectoryW(L"okwr-proc-dir");
  wcscpy(cmd, L"okwr-no-such-program.exe x"); STARTUPINFOW si = {0}; si.cb = sizeof si; PROCESS_INFORMATION pi;
  BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi); printf("missing ok=%d err=%lu\n", ok, GetLastError());

  swprintf(cmd, 512, L"\"%ls\" child sleep", self);
  ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
  DWORD st = 0; GetExitCodeProcess(pi.hProcess, &st); printf("sleeping ok=%d active=%d wait=%lu id=%d\n", ok, st == STILL_ACTIVE, WaitForSingleObject(pi.hProcess, 200), GetProcessId(pi.hProcess) == pi.dwProcessId);
  printf("terminate=%d ", TerminateProcess(pi.hProcess, 77)); WaitForSingleObject(pi.hProcess, 5000); GetExitCodeProcess(pi.hProcess, &st); printf("code=%lu\n", st);
  CloseHandle(pi.hProcess); CloseHandle(pi.hThread);

  HANDLE job = CreateJobObjectW(NULL, NULL);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION li; memset(&li, 0, sizeof li); li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  printf("job set=%d ", SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li));
  ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
  printf("assign=%d ", AssignProcessToJobObject(job, pi.hProcess));
  printf("terminate job=%d ", TerminateJobObject(job, 5)); WaitForSingleObject(pi.hProcess, 5000); GetExitCodeProcess(pi.hProcess, &st); printf("code=%lu\n", st);
  CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(job);

  char selfA[MAX_PATH]; GetModuleFileNameA(NULL, selfA, MAX_PATH); fflush(stdout);
  const char* av[] = {"child", "child", "exit", "3", NULL};
  intptr_t r = _spawnv(_P_WAIT, selfA, av); printf("spawn wait=%d\n", (int)r);
  r = _spawnv(_P_NOWAIT, selfA, av); int status = -1; intptr_t w = _cwait(&status, r, 0); printf("spawn nowait same=%d status=%d\n", w == r, status);
  r = _spawnv(_P_WAIT, "okwr-no-such.exe", av); printf("spawn missing=%d errno=%d\n", (int)r, errno);
  printf("system null=%d exit3=%d exit0=%d\n", system(NULL) != 0, system("exit 3"), system("exit 0"));
  const char* names[] = {"USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP", "SystemRoot", "windir", "USERNAME", "COMPUTERNAME", "OS"};
  for (int i = 0; i < 10; ++i) printf("%s=%d ", names[i], getenv(names[i]) != NULL); printf("\n");
  {  // round 7: a suspended child writes nothing until ResumeThread; PeekNamedPipe then shows its bytes and leaves them
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE}; HANDLE pr, pw;
    CreatePipe(&pr, &pw, &sa, 0); SetHandleInformation(pr, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW s2 = {0}; s2.cb = sizeof s2; s2.dwFlags = STARTF_USESTDHANDLES; s2.hStdOutput = pw; s2.hStdError = pw; s2.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    swprintf(cmd, 512, L"\"%ls\" child say", self);
    ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &s2, &pi);
    CloseHandle(pw);
    DWORD avail = 99, got = 99; char peek[16] = {0};
    DWORD waited = WaitForSingleObject(pi.hProcess, 500);
    BOOL pk = PeekNamedPipe(pr, peek, sizeof peek, &got, &avail, NULL);
    printf("suspended ok=%d wait=%lu peek=%d avail=%lu\n", ok, waited, pk, avail);
    DWORD before = ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, 10000);
    DWORD again = ResumeThread(pi.hThread);
    pk = PeekNamedPipe(pr, peek, 3, &got, &avail, NULL);
    printf("resumed before=%lu again=%lu peek=%d got=%lu avail=%lu [%.*s]\n", before, again, pk, got, avail, (int)got, peek);
    DWORD n = 0; char all[16] = {0}; ReadFile(pr, all, sizeof all - 1, &n, NULL);
    GetExitCodeProcess(pi.hProcess, &st);
    printf("then read n=%lu [%s] code=%lu\n", n, all, st);
    CloseHandle(pr); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
  }
  {  // round 7: another process sees that a named mutex exists
    HANDLE m = CreateMutexW(NULL, TRUE, L"Local\\okwr-cross");
    swprintf(cmd, 512, L"\"%ls\" child mutex", self); code = run(cmd, out, sizeof out, NULL, NULL); printf("mutex code=%lu out=%s\n", code, out);
    CloseHandle(m);
    swprintf(cmd, 512, L"\"%ls\" child mutex", self); code = run(cmd, out, sizeof out, NULL, NULL); printf("mutex gone code=%lu out=%s\n", code, out);
  }
  SIZE_T size = 0; ok = InitializeProcThreadAttributeList(NULL, 1, 0, &size); printf("attr size ok=%d err=%lu big=%d\n", ok, GetLastError(), size > 0);
  return 0;
}
