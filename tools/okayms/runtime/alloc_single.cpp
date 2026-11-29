// The default global `operator new(size_t)` of okay-ms's runtime (Round 43). Written from ISO/IEC 14882
// [new.delete.single] 3-4: it asks for storage in a loop; when there is none it calls the current new handler
// ([new.handler]) and tries again, and with no handler it throws std::bad_alloc ([bad.alloc]). Before, the default was
// malloc itself (a weak external's alternate, Round 42), which returns null instead of throwing.
// One function per file: the library's members are taken one at a time, so a program that replaces only this function
// ([replacement.functions]) does not get a second definition from a member it needs for another one. A program built
// without okayrt.lib still reaches malloc through the weak external. No code from any other project.
#include <exception>
#include <new>

void* operator new(unsigned long long n) {
    for (;;) {
        void* p = malloc(n == 0 ? 1 : n);
        if (p != nullptr) return p;
        std::new_handler h = std::get_new_handler();
        if (h == nullptr) throw std::bad_alloc();
        h();
    }
}
