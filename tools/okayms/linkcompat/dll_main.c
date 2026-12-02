/* OkayLink compatibility test: an EXE that imports functions and a variable from the test DLL. */
#include <stdio.h>
__declspec(dllimport) int dll_twice(int x);
__declspec(dllimport) int dll_plus(int x);
__declspec(dllimport) int dll_counter;
int main(void) {
    printf("dll %d %d %d\n", dll_twice(21), dll_plus(1), dll_counter);
    return dll_twice(3);
}
