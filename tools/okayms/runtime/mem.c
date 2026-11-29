__declspec(dllimport) void *GetProcessHeap(void);
/* HeapAlloc's size is a SIZE_T: 64 bits on x64 (Round 33: it was declared 32 bits, so a size of 4 GiB or more was cut). */
__declspec(dllimport) void *HeapAlloc(void *heap, unsigned int flags, unsigned long long bytes);
__declspec(dllimport) int HeapFree(void *heap, unsigned int flags, void *mem);

void *malloc(unsigned long long n) { return HeapAlloc(GetProcessHeap(), 0, n); }

/* What the end of the program (runtime/startup.c) and fflush(NULL) (printf.c) call to flush every open C file stream:
 * set by runtime/stdio.c when it opens its first stream (Round 43), so a program that never opens a file does not link
 * stdio.c. Here because every program links this file. */
void (*__okay_stream_flush_all)(void) = 0;

void free(void *p) {
    if (p != 0) HeapFree(GetProcessHeap(), 0, p);
}

void *calloc(unsigned long long count, unsigned long long size) {
    /* ISO/IEC 9899 7.22.3.2: null when count * size does not fit (Round 33: it wrapped). HEAP_ZERO_MEMORY is 8. */
    if (size != 0 && count > 0xFFFFFFFFFFFFFFFFull / size) return 0;
    return HeapAlloc(GetProcessHeap(), 8, count * size);
}

/* Blocks aligned to more than the heap's 16 bytes (Round 42): the default of the aligned `operator new(size_t,
 * align_val_t)` ([new.delete.single] 1, [expr.new] 19; the compiler writes its calls as weak externals with these as the
 * alternates) and Microsoft's _aligned_malloc and _aligned_free. The heap block is bigger by the alignment and one
 * pointer; the address handed out is the first aligned one after that pointer, and the pointer just below it is the heap
 * block's own, for freeing. Written from ISO/IEC 14882 [new.delete] and Microsoft's documentation of _aligned_malloc
 * (align a power of two; null when the size does not fit). */
void *__okay_aligned_alloc(unsigned long long n, unsigned long long align) {
    unsigned char *raw;
    unsigned long long at;
    if (align < 16) align = 16;
    if ((align & (align - 1)) != 0) return 0;
    if (n > 0xFFFFFFFFFFFFFFFFull - align - 8) return 0;
    raw = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, n + align + 8);
    if (raw == 0) return 0;
    at = ((unsigned long long)raw + 8 + align - 1) & ~(align - 1);
    ((void **)at)[-1] = (void *)raw;
    return (void *)at;
}

void __okay_aligned_free(void *p) {
    if (p != 0) HeapFree(GetProcessHeap(), 0, ((void **)p)[-1]);
}

void *_aligned_malloc(unsigned long long n, unsigned long long align) { return __okay_aligned_alloc(n, align); }

void _aligned_free(void *p) { __okay_aligned_free(p); }
