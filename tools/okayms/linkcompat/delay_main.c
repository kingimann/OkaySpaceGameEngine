/* OkayLink round 3: delay-loaded imports (link.exe's /DELAYLOAD, "PE Format", "Delay-Load Import Tables"). okdll.dll
   (dll_lib.c) is not loaded when the program starts: the first call loads it through __delayLoadHelper2, later calls go
   straight to the function. dll_twice is called through its import slot (dllimport), dll_plus through the call stub
   (no dllimport). Expected output "before: not loaded, after: loaded, 42 2 4", exit 48. */
#include <stdio.h>
#include <windows.h>
__declspec(dllimport) int dll_twice(int x);
int dll_plus(int x);
int main(void) {
    HMODULE before = GetModuleHandleA("okdll.dll");
    int a = dll_twice(21);
    HMODULE after = GetModuleHandleA("okdll.dll");
    int b = dll_plus(1);
    int c = dll_twice(2);
    printf("before: %s, after: %s, %d %d %d\n", before ? "loaded" : "not loaded", after ? "loaded" : "not loaded", a, b, c);
    return before == NULL && after != NULL ? a + b + c : 1;
}
