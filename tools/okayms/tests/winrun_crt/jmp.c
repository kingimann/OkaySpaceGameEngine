// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): setjmp / longjmp, compared with Wine.
#include <stdio.h>
#include <setjmp.h>
static jmp_buf env;
static int depth(int n, double x) { if (n == 0) longjmp(env, (int)(x * 2)); return depth(n - 1, x + 1.5) + 1; }
int main(void) {
    volatile int count = 0; double keep = 2.5; register long kept = 77;
    int r = setjmp(env);
    printf("setjmp=%d count=%d keep=%g kept=%ld\n", r, count, keep, kept);
    if (count++ < 2) depth(5, (double)count);
    jmp_buf e2; if (setjmp(e2) == 0) longjmp(e2, 0); else printf("zero becomes 1\n");
    return count;
}
