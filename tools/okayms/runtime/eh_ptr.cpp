// std::current_exception and std::rethrow_exception of okay-ms's runtime (Round 42), on the exception records of
// runtime/eh.c (__okay_eh_capture and __okay_eh_rethrow_box there). C++ compiled by okay-cl with okay-ms's own headers, so
// an exception_ptr is passed and returned the way okay-ms's callers expect. Written from ISO/IEC 14882 [propagation]
// (an exception_ptr refers to the exception being handled, null outside a handler; rethrow_exception throws the
// exception it refers to). No code from any other project. Own simplifications: see eh.c (a kept exception lives to
// the end of the program).
#include <exception>

extern "C" void* __okay_eh_capture(void);
extern "C" void __okay_eh_rethrow_box(void* box);

namespace std {

exception_ptr current_exception() noexcept {
    exception_ptr p;
    p.object__ = __okay_eh_capture();
    return p;
}

void rethrow_exception(exception_ptr p) { __okay_eh_rethrow_box(p.object__); }

}  // namespace std
