// Engine C interface: errors, strings and the version (okay/CApi/okay.h). Our own code.
#include "CApiInternal.hpp"

namespace okay::capi {

std::string& LastError() {
    static std::string s;
    return s;
}

int Fail(int code, const std::string& why) {
    LastError() = why;
    return code;
}

char* Dup(const std::string& s) {
    char* p = static_cast<char*>(std::malloc(s.size() + 1));
    if (!p) return nullptr;
    std::memcpy(p, s.data(), s.size());
    p[s.size()] = '\0';
    return p;
}

int CopyOut(const std::string& s, char* buf, std::size_t cap) {
    if (buf && cap > 0) {
        const std::size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return static_cast<int>(s.size());
}

}  // namespace okay::capi

extern "C" {

int okay_capi_version(void) { return OKAY_CAPI_VERSION; }
const char* okay_last_error(void) { return okay::capi::LastError().c_str(); }
void okay_string_free(char* s) { std::free(s); }

}  // extern "C"
