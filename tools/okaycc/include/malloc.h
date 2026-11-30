/* <malloc.h> for okay-cc: the C library's allocation functions (ISO C 7.22.3), as programs that
 * include this older header expect. Our own header; the functions are lib/alloc.c's. Not done: the
 * GNU additions (mallinfo, malloc_usable_size, malloc_trim, memalign). */
#pragma once
#ifndef __okay_size_t_defined
#define __okay_size_t_defined
typedef unsigned long size_t;
#endif
#ifdef __cplusplus
extern "C" {
#endif
void *malloc(size_t n);
void *calloc(size_t count, size_t size);
void *realloc(void *p, size_t n);
void free(void *p);
#ifdef __cplusplus
}
#endif
