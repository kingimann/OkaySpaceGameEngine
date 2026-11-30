/* The kernel32 file functions shared by runtime/file.c (the <fstream> device) and runtime/stdio.c (the C file streams),
 * with the heap functions they use (Round 42: one copy of the declarations). Written from Microsoft's documentation of
 * CreateFileA, CreateFileW, ReadFile, WriteFile, SetFilePointerEx and CloseHandle (their parameters, as plain C types). */
__declspec(dllimport) void *CreateFileA(char *name, unsigned int access, unsigned int share, void *security,
                                        unsigned int disposition, unsigned int flags, void *template_file);
__declspec(dllimport) void *CreateFileW(unsigned short *name, unsigned int access, unsigned int share, void *security,
                                        unsigned int disposition, unsigned int flags, void *template_file);
__declspec(dllimport) int ReadFile(void *file, void *buffer, unsigned int n, unsigned int *got, void *overlapped);
__declspec(dllimport) int WriteFile(void *file, void *data, unsigned int n, unsigned int *wrote, void *overlapped);
__declspec(dllimport) int SetFilePointerEx(void *file, long long distance, long long *position, unsigned int method);
__declspec(dllimport) int CloseHandle(void *file);
void *malloc(unsigned long long n);
void free(void *p);
