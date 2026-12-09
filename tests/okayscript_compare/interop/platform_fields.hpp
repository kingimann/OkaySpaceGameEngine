#pragma once
// The C++ side of okayscript/engine/platform/c_fields.okay's framing (design note 110), shared by the Platform port's
// call-by-number compares (platform_social_compare.cpp, platform_chat_compare.cpp): each field "<length>:<bytes>", a
// list a field of framed items, numbers in decimal, truths "1" or "0". Also the random account ids both feed in, and the
// "compared, differ" counter they report with. Our own code.
#include "compare_util.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace platform_fields {

inline std::string P(const std::string& s) { return std::to_string(s.size()) + ":" + s; }
inline std::string PI(long long v) { return P(std::to_string(v)); }
inline std::string PU(unsigned long long v) { return P(std::to_string(v)); }
inline std::string PB(bool b) { return P(b ? "1" : "0"); }
inline std::string PL(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += P(x);
    return P(s);
}

// An account id: 8-4-4-4-12 hex digits, now and then upper case, now and then damaged.
inline std::string Uuid(InputRandom& r) {
    static const char* hex = "0123456789abcdefABCDEF";
    std::string s;
    for (int i = 0; i < 36; ++i) s += (i == 8 || i == 13 || i == 18 || i == 23) ? '-' : hex[r.Below(r.Below(5) == 0 ? 22 : 16)];
    if (r.Below(7) == 0) s = DamagedText(r, s, "-gx0", 4, false);
    return s;
}

// Counts answers per section: Check each, Report at the section's end.
struct Counter {
    int n = 0, bad = 0;
    bool Check(const std::string& want, const std::string& got, const char* what) {
        ++n;
        if (SameTextShown(want, got, what, n)) return true;
        ++bad;
        return false;
    }
    void Report(const char* name) {
        ReportCount(name, n, bad);
        n = bad = 0;
    }
};

}  // namespace platform_fields
