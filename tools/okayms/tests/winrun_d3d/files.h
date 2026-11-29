/* A whole file read into memory, for the tests/winrun_d3d programs (draw.c, reflect.c). */
#include <stdio.h>
#include <stdlib.h>

static void* slurp(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void* p = malloc(n > 0 ? n : 1);
    *size = fread(p, 1, n, f);
    fclose(f);
    return p;
}
