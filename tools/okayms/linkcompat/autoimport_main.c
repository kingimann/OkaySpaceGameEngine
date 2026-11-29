/* OkayLink compatibility test (round 2): GNU auto-import. dll_counter is a variable of the test DLL used WITHOUT
   __declspec(dllimport): the linker reaches it through the import slot __imp_dll_counter and lists each place that uses
   it for MinGW's start-up code to patch (the runtime pseudo-relocation list). Read in code, written, and its address
   kept in initialised data (a 64-bit field patched at start-up). */
#include <stdio.h>
extern int dll_counter;
int dll_twice(int x);
static int* counter_address = &dll_counter;
int main(void) {
    int before = dll_counter;
    dll_counter += 2;
    printf("auto-import %d %d %d %d\n", before, dll_counter, *counter_address, dll_twice(4));
    return counter_address == &dll_counter ? before + 2 : 99;
}
