// The default non-throwing global allocation functions of okay-ms's runtime (Round 43), called by
// `new (std::nothrow) T`: they call the throwing form and give back null instead of letting std::bad_alloc out
// ([new.delete.single] 7-8, [new.delete.array] 8-9). Written from ISO/IEC 14882; no code from any other project.
#include <exception>
#include <new>

void* operator new(unsigned long long n, const std::nothrow_t&) noexcept {
    try {
        return ::operator new(n);
    } catch (...) {
        return nullptr;
    }
}
void* operator new[](unsigned long long n, const std::nothrow_t&) noexcept {
    try {
        return ::operator new[](n);
    } catch (...) {
        return nullptr;
    }
}
