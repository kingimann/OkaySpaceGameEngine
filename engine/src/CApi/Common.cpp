// Engine C interface: errors, strings and the version (okay/CApi/okay.h). Our own code.
#include "CApiInternal.hpp"

#include "okay/Core/Json.hpp"

#include <cstdlib>

namespace okay::capi {

std::string& LastError() {
    // one per thread: the app's Messages worker calls the interface from a thread of its own, and each caller reads the words
    // of its own last call
    static thread_local std::string s;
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

namespace {
/// The value at `path` (keys and array indexes joined by '.') in `root`, or null.
const okay::json::Value* At(const okay::json::Value& root, const char* path) {
    const okay::json::Value* v = &root;
    std::string p = path ? path : "";
    std::size_t start = 0;
    while (v && start <= p.size() && !p.empty()) {
        const std::size_t dot = p.find('.', start);
        const std::string part = p.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (v->IsArray()) {
            char* end = nullptr;
            const unsigned long i = std::strtoul(part.c_str(), &end, 10);
            v = (!part.empty() && end && *end == '\0' && i < v->array.size()) ? &v->array[i] : nullptr;
        } else if (v->IsObject()) {
            v = v->Get(part);
        } else {
            v = nullptr;
        }
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return v;
}
}  // namespace

}  // namespace okay::capi

extern "C" {

int okay_capi_version(void) { return OKAY_CAPI_VERSION; }
const char* okay_last_error(void) { return okay::capi::LastError().c_str(); }
void okay_string_free(char* s) { std::free(s); }

int okay_json_number(const char* json, const char* path, double* out) {
    return okay::capi::Guard([&] {
        okay::json::Value root;
        std::string why;
        if (!json || !okay::json::Parse(json, root, &why)) return okay::capi::Fail(OKAY_ERR_ARGUMENT, "not JSON: " + why);
        const okay::json::Value* v = okay::capi::At(root, path);
        if (!v || !(v->IsNumber() || v->IsBool())) return okay::capi::Fail(OKAY_ERR_NOT_FOUND, std::string("no number at ") + (path ? path : ""));
        if (out) *out = v->IsBool() ? (v->boolean ? 1.0 : 0.0) : v->number;
        return (int)OKAY_OK;
    });
}

char* okay_json_text(const char* json, const char* path) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        okay::json::Value root;
        std::string why;
        if (!json || !okay::json::Parse(json, root, &why)) { okay::capi::Fail(OKAY_ERR_ARGUMENT, "not JSON: " + why); return nullptr; }
        const okay::json::Value* v = okay::capi::At(root, path);
        if (!v) { okay::capi::Fail(OKAY_ERR_NOT_FOUND, std::string("nothing at ") + (path ? path : "")); return nullptr; }
        return okay::capi::Dup(v->IsString() ? v->string : okay::json::Write(*v));
    });
}

}  // extern "C"
