// Link-and-run test of the runtime gaps closed in Round 43, linked with okay-ms's own runtime (okayrt.lib): the default
// `operator new` throws std::bad_alloc and calls the new handler ([new.delete.single] 3-4, runtime/alloc_single.cpp), the
// array, non-throwing and array-delete defaults (alloc_array.cpp, alloc_nothrow.cpp, free_array.cpp), an exception kept by
// std::exception_ptr is destroyed when its last owner lets go ([propagation] 7, runtime/eh.c), buffered C file output and
// setvbuf (ISO/IEC 9899 7.21.3, 7.21.5.6, runtime/stdio.c), CTRL+Z as the end of a text stream (Microsoft's fopen
// documentation), strftime's %c, %x, %X, %#c, %#x and %Z as Microsoft's C locale prints them (runtime/time.c), printf's
// integer precision, '#' and %p (runtime/printf.c), and atexit and exit (7.22.4, runtime/startup.c). Built by okay-cl (/O0 /O1 /O2) and by MinGW g++ (whose library is Microsoft's
// msvcrt), run under Wine; the printed text must agree. Written for okay-ms from the standards named; no code from any
// other project.
#include "mini.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>

static int g_handler_calls = 0;
static void OneShotHandler() {
    ++g_handler_calls;
    std::set_new_handler(nullptr);
}

static int g_live = 0;
struct Boom {
    int v;
    Boom(int x) : v(x) { ++g_live; }
    Boom(const Boom& o) : v(o.v) { ++g_live; }
    ~Boom() { --g_live; }
};
static std::exception_ptr g_kept;
static void Keep() {
    try {
        throw Boom(7);
    } catch (...) {
        g_kept = std::current_exception();
    }
}

static long SizeOfFile(const char* path) {
    FILE* r = std::fopen(path, "rb");
    if (!r) return -1;
    std::fseek(r, 0, SEEK_END);
    const long n = std::ftell(r);
    std::fclose(r);
    return n;
}

static void AtExitLast() { std::printf("atexit: registered first, runs last\n"); }
static void AtExitFirst() { std::printf("atexit: registered last, runs first\n"); }

int main() {
    RUN_SUITE("round43");
    // operator new and std::bad_alloc.
    const unsigned long long huge = 1ull << 62;
    int caught = 0;
    try {
        char* p = new char[huge];
        p[0] = 1;
    } catch (const std::bad_alloc&) {
        caught = 1;
    }
    CHECK(caught == 1);
    caught = 0;
    try {
        void* p = ::operator new(huge);
        std::printf("not reached %p\n", p);
    } catch (const std::exception& e) {
        caught = 2;
    }
    CHECK(caught == 2);
    char* q = new (std::nothrow) char[huge];
    CHECK(q == nullptr);
    void* r = ::operator new(huge, std::nothrow);
    CHECK(r == nullptr);
    std::set_new_handler(OneShotHandler);
    caught = 0;
    try {
        void* p = ::operator new(huge);
        std::printf("not reached %p\n", p);
    } catch (std::bad_alloc&) {
        caught = 3;
    }
    CHECK(caught == 3 && g_handler_calls == 1);
    int* ok = new (std::nothrow) int(4);
    CHECK(ok != nullptr && *ok == 4);
    delete ok;
    std::printf("bad_alloc caught %d, handler called %d\n", caught, g_handler_calls);

    // exception_ptr keeps the exception alive, and only that long.
    Keep();
    CHECK(g_live == 1 && (bool)g_kept);
    {
        std::exception_ptr a = g_kept;
        std::exception_ptr b;
        b = a;
        CHECK(g_live == 1 && a == g_kept && b == g_kept);
    }
    int seen = 0;
    try {
        std::rethrow_exception(g_kept);
    } catch (const Boom& b) {
        seen = b.v;
    }
    CHECK(seen == 7 && g_live == 1);
    g_kept = std::exception_ptr();
    CHECK(g_live == 0);
    std::printf("exception_ptr: seen %d, live after reset %d\n", seen, g_live);

    // Buffered output, setvbuf and CTRL+Z.
    const char* path = "okms_r43_buf.txt";
    FILE* w = std::fopen(path, "wb");
    CHECK(w != nullptr);
    std::fputs("hello", w);
    std::fprintf(w, " %d", 42);
    CHECK(SizeOfFile(path) == 0);
    CHECK(std::ftell(w) == 8);
    std::fflush(w);
    CHECK(SizeOfFile(path) == 8);
    std::fputs("abc", w);
    std::fclose(w);
    CHECK(SizeOfFile(path) == 11);
    w = std::fopen(path, "wb");
    CHECK(std::setvbuf(w, nullptr, _IONBF, 0) == 0);
    std::fputs("xyz", w);
    CHECK(SizeOfFile(path) == 3);
    static char mine[16];
    CHECK(std::setvbuf(w, mine, _IOFBF, sizeof mine) == 0);
    std::fputs("0123456789", w);
    CHECK(SizeOfFile(path) == 3);
    std::fflush(nullptr);
    CHECK(SizeOfFile(path) == 13);
    std::fseek(w, 0, SEEK_SET);
    std::fputs("Q", w);
    std::fclose(w);
    char got[32] = {0};
    FILE* rd = std::fopen(path, "rb");
    std::fread(got, 1, 31, rd);
    std::fclose(rd);
    CHECK(std::strcmp(got, "Qyz0123456789") == 0);
    std::printf("buffered file: %s\n", got);
    w = std::fopen(path, "wb");
    std::fwrite("ab\x1a" "cd\r\nx", 1, 8, w);
    std::fclose(w);
    rd = std::fopen(path, "r");
    char t[16] = {0};
    size_t n = std::fread(t, 1, 15, rd);
    CHECK(n == 2 && t[0] == 'a' && t[1] == 'b' && std::feof(rd));
    CHECK(std::fgetc(rd) == EOF);
    std::fclose(rd);
    rd = std::fopen(path, "rb");
    n = std::fread(t, 1, 15, rd);
    std::fclose(rd);
    CHECK(n == 8 && t[2] == 26);
    std::printf("ctrl-z: binary read %d bytes\n", (int)n);
    std::remove(path);

    // strftime in the C locale.
    std::tm tm;
    std::memset(&tm, 0, sizeof tm);
    tm.tm_year = 123;
    tm.tm_mon = 10;
    tm.tm_mday = 4;
    tm.tm_hour = 22;
    tm.tm_min = 3;
    tm.tm_sec = 9;
    tm.tm_wday = 6;
    tm.tm_yday = 307;
    const char* fmts[] = {"%c", "%x", "%X", "%#c", "%#x", "%c|%x|%X"};
    char b[128];
    for (int i = 0; i < 6; ++i) {
        const size_t len = std::strftime(b, sizeof b, fmts[i], &tm);
        std::printf("strftime %s -> %s (%d)\n", fmts[i], b, (int)len);
    }
    CHECK(std::strftime(b, sizeof b, "%c", &tm) == 17 && std::strcmp(b, "11/04/23 22:03:09") == 0);
    CHECK(std::strftime(b, sizeof b, "%Z", &tm) > 0);

    // printf: the precision of an integer is its least number of digits, '#' gives 0x (7.21.6.1 6 and 8), and %p is 16
    // upper-case hexadecimal digits in Microsoft's runtime (MinGW's own printf, which g++ links here, writes lower case,
    // so that line is checked only in okay-ms's build).
    char pf[128];
    std::snprintf(pf, sizeof pf, "[%.4x][%.3d][%#x][%#X][%.0d][%5.3d][%-6.2u|]", 0x1f, 7, 255, 255, 0, 42, 5u);
    std::printf("printf %s\n", pf);
    CHECK(std::strcmp(pf, "[001f][007][0xff][0XFF][][  042][05    |]") == 0);
#ifndef __GNUC__
    std::snprintf(pf, sizeof pf, "%p", (void*)0x12ab);
    CHECK(std::strcmp(pf, "00000000000012AB") == 0);
#else
    CHECK(true);
#endif

    // atexit: the functions run after main returns, last registered first.
    CHECK(std::atexit(AtExitLast) == 0);
    CHECK(std::atexit(AtExitFirst) == 0);
    std::fflush(stdout);
    TEST_MAIN_RESULT();
}
