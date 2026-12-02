// The default global `operator delete[](void*)` of okay-ms's runtime (Round 43): it calls `operator delete(p)`
// ([new.delete.array] 13), so storage that alloc_array.cpp took from a program's own `operator new` goes back to the
// program's own `operator delete`. One function per file (see alloc_single.cpp). Written from ISO/IEC 14882; no code from
// any other project.
#include <new>

void operator delete[](void* p) noexcept { ::operator delete(p); }
