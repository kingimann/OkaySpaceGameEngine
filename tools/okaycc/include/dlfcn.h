/* <dlfcn.h> for okay-cc (POSIX <dlfcn.h>). Our own header, written from the POSIX text. okay-cc
 * makes static programs with no dynamic loader, so lib/stdio.c's dlopen always fails (it returns a
 * null handle and dlerror says why); a caller that checks the result, as POSIX requires, goes on
 * without the library. The RTLD_ values are the Linux ones. */
#pragma once
#define RTLD_LAZY 0x001
#define RTLD_NOW 0x002
#define RTLD_NOLOAD 0x004
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0
#define RTLD_NODELETE 0x1000
#define RTLD_DEFAULT ((void *)0)
#ifdef __cplusplus
extern "C" {
#endif
void *dlopen(const char *file, int mode);
void *dlsym(void *handle, const char *name);
int dlclose(void *handle);
char *dlerror(void);
#ifdef __cplusplus
}
#endif
