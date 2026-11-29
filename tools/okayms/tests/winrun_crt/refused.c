// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): what okay-winrun does on purpose differently from
// Wine. msvcrt's printf refuses "%n" (nothing is stored), and the ANSI code page is UTF-8.
#include <stdio.h>
#include <windows.h>
int main(void) {
    int n = 5;
    printf("ab%ncd\n", &n);
    printf("n=%d acp=%u\n", n, GetACP());
    return n == 5 && GetACP() == 65001 ? 0 : 1;
}
