// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): what okay-winrun does on purpose differently from
// Wine. msvcrt's printf refuses "%n" (nothing is stored), the ANSI code page is UTF-8, and CancelIoEx with nothing
// pending fails with ERROR_NOT_FOUND as Microsoft documents (Wine returns TRUE).
#include <stdio.h>
#include <windows.h>
int main(void) {
    int n = 5;
    printf("ab%ncd\n", &n);
    printf("n=%d acp=%u\n", n, GetACP());
    HANDLE f = CreateFileW(L"refused.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    BOOL ok = CancelIoEx(f, NULL);
    DWORD err = GetLastError();
    CloseHandle(f);
    DeleteFileW(L"refused.txt");
    printf("cancel=%d err=%lu\n", ok, err);
    return n == 5 && GetACP() == 65001 && !ok && err == ERROR_NOT_FOUND ? 0 : 1;
}
