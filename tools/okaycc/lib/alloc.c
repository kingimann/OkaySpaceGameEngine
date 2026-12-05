#include <__okay_sysnum.h>
long syscall(long n, long a, long b, long c, long d, long e, long f);
void *memset(void *dst, int c, int n);
void *memcpy(void *dst, void *src, int n);

struct Blk {
    long size;
    long used;
    struct Blk *prev;
    struct Blk *next;
};

struct Blk *freep;
struct Blk *heap_lo;
struct Blk *heap_tail; /* the block with the highest address (next == 0): growing appends after it */
char *heap_hi;
int heap_on;

char *blk_mem(struct Blk *b) { return (char *)b + 32; }
struct Blk **blk_flink(struct Blk *b) { return (struct Blk **)blk_mem(b); }
struct Blk **blk_blink(struct Blk *b) { return (struct Blk **)(blk_mem(b) + 8); }

void blk_unlink(struct Blk *b) {
    struct Blk *n;
    struct Blk *p;
    n = *blk_flink(b);
    p = *blk_blink(b);
    if (p) *blk_flink(p) = n;
    else freep = n;
    if (n) *blk_blink(n) = p;
}

void blk_insert(struct Blk *b) {
    *blk_flink(b) = freep;
    *blk_blink(b) = 0;
    if (freep) *blk_blink(freep) = b;
    freep = b;
}

int blk_round(int n) {
    if (n < 16) n = 16;
    if (n % 16) n = n + (16 - (n % 16));
    return n;
}

int blk_grow(int n) {
    long cur;
    long base;
    long need;
    long got;
    struct Blk *b;
    int span;
    if (!heap_on) {
        cur = syscall(__NR_brk, 0, 0, 0, 0, 0, 0);
        base = (cur + 15) & ~15L;
        need = base + 8192;
        if (need < base + 32 + n) need = base + 32 + n + 256;
        got = syscall(__NR_brk, need, 0, 0, 0, 0, 0);
        if (got < base + 32 + n) return 0;
        b = (struct Blk *)base;
        span = (int)(got - base - 32);
        span = span - (span % 16);
        b->size = span;
        b->used = 0;
        b->prev = 0;
        b->next = 0;
        heap_lo = b;
        heap_tail = b;
        heap_hi = (char *)got;
        heap_on = 1;
        blk_insert(b);
        return 1;
    }
    cur = (long)heap_hi;
    need = cur + 32 + n;
    got = syscall(__NR_brk, need, 0, 0, 0, 0, 0);
    if (got < need) return 0;
    b = (struct Blk *)cur;
    span = (int)(got - cur - 32);
    span = span - (span % 16);
    b->size = span;
    b->used = 0;
    b->next = 0;
    b->prev = 0;
    if (heap_lo) {
        /* (it walked the whole block list to find the last one each time: quadratic in the number of
         * blocks, minutes for a program with a few hundred thousand) */
        heap_tail->next = b;
        b->prev = heap_tail;
    } else {
        heap_lo = b;
    }
    heap_tail = b;
    heap_hi = (char *)got;
    blk_insert(b);
    return 1;
}

struct Blk *blk_take(int n) {
    struct Blk *b;
    struct Blk *rest;
    b = freep;
    while (b) {
        if (b->size >= n) break;
        b = *blk_flink(b);
    }
    if (!b) return 0;
    blk_unlink(b);
    if (b->size - n >= 48) {
        rest = (struct Blk *)(blk_mem(b) + n);
        rest->size = b->size - n - 32;
        rest->used = 0;
        rest->prev = b;
        rest->next = b->next;
        if (rest->next) rest->next->prev = rest;
        b->next = rest;
        b->size = n;
        if (rest->next == 0) heap_tail = rest;
        blk_insert(rest);
    }
    b->used = 1;
    return b;
}

/* OKAY_MALLOC_GUARD=1 in the environment (a debugging aid, read at the first allocation): every
 * block gets pages of its own from mmap (Linux mmap(2), system call 9), ending at a page made
 * inaccessible with mprotect (system call 10), so a write past the end of a block stops the program
 * at that write; free makes the block's pages inaccessible too, so a use after free stops it as well.
 * The pages are never reused. Words before the block hold its mapping, mapping size and length. */
char *getenv(char *name);
int guard_mode = -1;
int guard_on(void) {
    char *v;
    if (guard_mode < 0) {
        v = getenv("OKAY_MALLOC_GUARD");
        guard_mode = v != 0 && v[0] == '1';
    }
    return guard_mode;
}
char *guard_malloc(int n) {
    long body;
    long total;
    long base;
    char *p;
    if (n < 0) return 0;
    body = n;
    if (body % 16) body = body + (16 - body % 16);
    total = ((body + 32 + 4095) & ~4095L) + 4096;
    base = syscall(__NR_mmap, 0, total, 3, 0x22, -1, 0);  /* PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS */
    if (base < 0 && base > -4096) return 0;
    syscall(__NR_mprotect, base + total - 4096, 4096, 0, 0, 0, 0);
    p = (char *)(base + total - 4096 - body);
    ((long *)p)[-1] = base;
    ((long *)p)[-2] = total;
    ((long *)p)[-3] = n;
    return p;
}
void guard_free(char *p) {
    long base;
    long total;
    if (p == 0) return;
    base = ((long *)p)[-1];
    total = ((long *)p)[-2];
    syscall(__NR_mprotect, base, total, 0, 0, 0, 0);
}
char *guard_realloc(char *p, int n) {
    char *np;
    long old;
    if (p == 0) return guard_malloc(n);
    np = guard_malloc(n);
    if (np == 0) return 0;
    old = ((long *)p)[-3];
    memcpy(np, p, (int)(old < n ? old : n));
    guard_free(p);
    return np;
}

char *malloc(int n) {
    struct Blk *b;
    if (guard_on()) return guard_malloc(n);
    n = blk_round(n);
    b = blk_take(n);
    if (!b) {
        if (!blk_grow(n)) return 0;
        b = blk_take(n);
        if (!b) return 0;
    }
    return blk_mem(b);
}

void free(char *p) {
    struct Blk *b;
    struct Blk *n;
    struct Blk *prev;
    if (p == 0) return;
    if (guard_mode > 0) {
        guard_free(p);
        return;
    }
    b = (struct Blk *)(p - 32);
    if (!b->used) return;
    b->used = 0;
    n = b->next;
    if (n && !n->used) {
        blk_unlink(n);
        b->size = b->size + 32 + n->size;
        b->next = n->next;
        if (b->next) b->next->prev = b;
        else heap_tail = b;
    }
    prev = b->prev;
    if (prev && !prev->used) {
        blk_unlink(prev);
        prev->size = prev->size + 32 + b->size;
        prev->next = b->next;
        if (prev->next) prev->next->prev = prev;
        else heap_tail = prev;
        b = prev;
    }
    blk_insert(b);
}

char *realloc(char *p, int n) {
    struct Blk *b;
    char *np;
    int old;
    int need;
    if (guard_on()) return guard_realloc(p, n);
    if (p == 0) return malloc(n);
    if (n <= 0) {
        free(p);
        return 0;
    }
    b = (struct Blk *)(p - 32);
    need = blk_round(n);
    old = (int)b->size;
    if (need <= old) {
        if (old - need >= 48) {
            struct Blk *rest;
            rest = (struct Blk *)(blk_mem(b) + need);
            rest->size = old - need - 32;
            rest->used = 1;
            rest->prev = b;
            rest->next = b->next;
            if (rest->next) rest->next->prev = rest;
            b->next = rest;
            b->size = need;
            if (rest->next == 0) heap_tail = rest;
            free(blk_mem(rest));
        }
        return p;
    }
    np = malloc(n);
    if (np == 0) return 0;
    memcpy(np, p, old);
    free(p);
    return np;
}

char *calloc(int count, int size) {
    int n;
    char *p;
    if (count < 0 || size < 0) return 0;
    if (size != 0 && count > 2147483647 / size) return 0;
    n = count * size;
    p = malloc(n);
    if (p == 0) return 0;
    memset(p, 0, n);
    return p;
}

/* The global allocation and deallocation functions of C++ (ISO/IEC 14882 [new.delete.single],
   [new.delete.array]) under their Itanium C++ ABI names (5.1.5: nw new, na new[], dl delete, da delete[];
   m is std::size_t, Pv void *, RKSt9nothrow_t const std::nothrow_t &). new- and delete-expressions call
   them. They are weak symbols: a program may replace any of them ([replacement.functions]) with a
   definition of its own, which the linker takes instead. As the standard says for the default
   versions, new[] calls new, the nothrow forms call the plain ones, delete[] calls delete and the
   sized forms the unsized ones, so a program that replaces only operator new and operator delete
   sees every allocation. Those calls go through the two pointers below, which the linker fills with
   whichever definition wins: a direct call here would reach (or be inlined from) this file's weak
   copy. A failed allocation gives a null pointer (no std::bad_alloc here). */
__attribute__((weak)) char *_Znwm(unsigned long n) { return malloc((int)(n ? n : 1)); }
__attribute__((weak)) void _ZdlPv(char *p) { free(p); }
__attribute__((weak)) char *_Znam(unsigned long n);
__attribute__((weak)) void _ZdaPv(char *p);
char *(*__okay_new_fn)(unsigned long) = &_Znwm;
char *(*__okay_new_arr_fn)(unsigned long) = &_Znam;
void (*__okay_delete_fn)(char *) = &_ZdlPv;
void (*__okay_delete_arr_fn)(char *) = &_ZdaPv;
__attribute__((weak)) char *_Znam(unsigned long n) { return __okay_new_fn(n); }
__attribute__((weak)) void _ZdaPv(char *p) { __okay_delete_fn(p); }
__attribute__((weak)) char *_ZnwmRKSt9nothrow_t(unsigned long n, char *tag) { return __okay_new_fn(n); }
__attribute__((weak)) char *_ZnamRKSt9nothrow_t(unsigned long n, char *tag) { return __okay_new_arr_fn(n); }
__attribute__((weak)) void _ZdlPvm(char *p, unsigned long n) { __okay_delete_fn(p); }
__attribute__((weak)) void _ZdaPvm(char *p, unsigned long n) { __okay_delete_arr_fn(p); }
__attribute__((weak)) void _ZdlPvRKSt9nothrow_t(char *p, char *tag) { __okay_delete_fn(p); }
__attribute__((weak)) void _ZdaPvRKSt9nothrow_t(char *p, char *tag) { __okay_delete_arr_fn(p); }
