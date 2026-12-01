#pragma once
// Engine C interface (okay/CApi/okay.h): what its source files share. The last error, a string the caller frees, and Guard,
// which runs a call's body and turns any C++ exception into an error code, so none crosses into C (a C or Rust caller cannot
// unwind through it). Our own code. No <mutex>/<thread> (rule 21a): the interface is used from one thread.
#include "okay/CApi/okay.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

namespace okay::capi {

/// The text okay_last_error returns.
std::string& LastError();
/// Set the last error and return `code` (for `return Fail(OKAY_ERR, "...")`).
int Fail(int code, const std::string& why);
/// A copy of `s` the caller frees with okay_string_free (malloc'd: okay_string_free is free()).
char* Dup(const std::string& s);
/// Copy `s` into a caller's buffer as okay_object_name describes; returns the full length.
int CopyOut(const std::string& s, char* buf, std::size_t cap);

/// Run `body` (returning int); an exception becomes OKAY_ERR with its message as the last error.
template <class F>
int Guard(F&& body) {
    try {
        return body();
    } catch (const std::exception& ex) {
        return Fail(OKAY_ERR, std::string("internal error: ") + ex.what());
    } catch (...) {
        return Fail(OKAY_ERR, "internal error");
    }
}
/// The same for a call that returns a pointer (null on an exception).
template <class T, class F>
T* GuardPtr(F&& body) {
    try {
        return body();
    } catch (const std::exception& ex) {
        Fail(OKAY_ERR, std::string("internal error: ") + ex.what());
    } catch (...) {
        Fail(OKAY_ERR, "internal error");
    }
    return nullptr;
}

}  // namespace okay::capi
