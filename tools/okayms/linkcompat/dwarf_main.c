/* OkayLink round 3: debug information in the image. Compiled with -gdwarf-4 (Wine 9's dbghelp reads DWARF 4, not GCC 13's
   default DWARF 5; the shipped editor is built with -g). The program asks dbghelp, as the engine's crash handler does
   (shared/CrashHandler.hpp), for the name and source line of two of its own functions. GNU ld keeps the .debug_* sections
   and writes a COFF symbol table; okay-link must too, or dbghelp finds no name and no line. Expected under Wine:
   "deep_function: deep_function at dwarf_main.c:12", "main: main at dwarf_main.c:38", exit 7. Linked with -s (strip all)
   by either linker: no names. */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <dbghelp.h>

__attribute__((noinline)) int deep_function(int x) {
    volatile int y = x * 3;
    return y + 1;
}

static void show(HANDLE proc, const char* what, DWORD64 address) {
    char buffer[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO* info = (SYMBOL_INFO*)buffer;
    memset(buffer, 0, sizeof buffer);
    info->SizeOfStruct = sizeof(SYMBOL_INFO);
    info->MaxNameLen = 255;
    DWORD64 displacement = 0;
    IMAGEHLP_LINE64 line;
    memset(&line, 0, sizeof line);
    line.SizeOfStruct = sizeof line;
    DWORD line_displacement = 0;
    const BOOL named = SymFromAddr(proc, address, &displacement, info);
    const BOOL lined = SymGetLineFromAddr64(proc, address, &line_displacement, &line);
    const char* file = lined && line.FileName ? line.FileName : "?";
    const char* slash = strrchr(file, '/');
    const char* back = strrchr(file, '\\');
    if (back && (!slash || back > slash)) slash = back;
    printf("%s: %s at %s:%lu\n", what, named ? info->Name : "(no name)", slash ? slash + 1 : file,
           lined ? (unsigned long)line.LineNumber : 0ul);
}

int main(void) {
    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    if (!SymInitialize(proc, NULL, TRUE)) {
        printf("SymInitialize failed\n");
        return 1;
    }
    show(proc, "deep_function", (DWORD64)(ULONG_PTR)&deep_function);
    show(proc, "main", (DWORD64)(ULONG_PTR)&main);
    SymCleanup(proc);
    return deep_function(2);
}
