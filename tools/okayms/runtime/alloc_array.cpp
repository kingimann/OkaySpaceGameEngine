// The default global `operator new[](size_t)` of okay-ms's runtime (Round 43): it returns `operator new(size)`
// ([new.delete.array] 4), so a program that replaces only the single-object form gets its storage for arrays too, and a
// failure throws std::bad_alloc from there. One function per file (see alloc_single.cpp). Written from ISO/IEC 14882; no
// code from any other project.
#include <new>

void* operator new[](unsigned long long n) { return ::operator new(n); }
