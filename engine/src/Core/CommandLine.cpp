#include "okay/Core/CommandLine.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdlib>

namespace okay {

CommandLine& CommandLine::Flag(const std::string& name, const std::string& help) {
    Option o; o.name = name; o.kind = Kind::Flag; o.help = help;
    m_options.push_back(o); return *this;
}
CommandLine& CommandLine::Value(const std::string& name, const std::string& valueName,
                                const std::string& help, const std::string& defaultValue) {
    Option o; o.name = name; o.kind = Kind::Value; o.valueName = valueName; o.help = help; o.defaultValue = defaultValue;
    m_options.push_back(o); return *this;
}
CommandLine& CommandLine::OptionalValue(const std::string& name, const std::string& valueName,
                                        const std::string& help) {
    Option o; o.name = name; o.kind = Kind::OptionalValue; o.valueName = valueName; o.help = help;
    m_options.push_back(o); return *this;
}
CommandLine& CommandLine::Short(char letter) {
    if (!m_options.empty()) m_options.back().shortName = letter;
    return *this;
}

const CommandLine::Option* CommandLine::FindLong(const std::string& n) const {
    for (const Option& o : m_options) if (o.name == n) return &o;
    return nullptr;
}
const CommandLine::Option* CommandLine::FindShort(char c) const {
    for (const Option& o : m_options) if (o.shortName == c) return &o;
    return nullptr;
}

bool CommandLine::Parse(int argc, const char* const* argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(argv[i] ? argv[i] : "");
    return Parse(args);
}

bool CommandLine::Parse(const std::vector<std::string>& args) {
    m_seen.clear(); m_positionals.clear(); m_error.clear();
    bool onlyPositionals = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (onlyPositionals || a.size() < 2 || a[0] != '-') { m_positionals.push_back(a); continue; }
        if (a == "--") { onlyPositionals = true; continue; }

        // Takes the value for `opt` from "=value", or from the next argument.
        auto take = [&](const Option& opt, bool hasInline, const std::string& inlineVal, std::string& out) -> bool {
            if (hasInline) { out = inlineVal; return true; }
            if (opt.kind == Kind::Value) {
                if (i + 1 >= args.size()) return Fail("--" + opt.name + " needs a value" +
                                                      (opt.valueName.empty() ? "" : " (" + opt.valueName + ")"));
                out = args[++i]; return true;
            }
            // OptionalValue
            if (i + 1 < args.size() && !(args[i + 1].size() > 1 && args[i + 1][0] == '-')) out = args[++i];
            else out.clear();
            return true;
        };

        if (a[1] == '-') {
            std::string name = a.substr(2), val; bool hasInline = false;
            const std::size_t eq = name.find('=');
            if (eq != std::string::npos) { val = name.substr(eq + 1); name = name.substr(0, eq); hasInline = true; }
            const Option* opt = FindLong(name);
            if (!opt) {
                if (!m_allowUnknown) return Fail("unknown option --" + name);
                m_seen.push_back({name, hasInline ? val : "true"});
                continue;
            }
            if (opt->kind == Kind::Flag) {
                if (hasInline && val.empty()) return Fail("--" + name + " does not take a value");
                m_seen.push_back({name, hasInline ? val : "true"});
                continue;
            }
            if (!take(*opt, hasInline, val, val)) return false;
            m_seen.push_back({name, val});
        } else {
            // -x, -x value, or grouped flags -abc
            for (std::size_t k = 1; k < a.size(); ++k) {
                const Option* opt = FindShort(a[k]);
                if (!opt) return Fail(std::string("unknown option -") + a[k]);
                if (opt->kind == Kind::Flag) { m_seen.push_back({opt->name, "true"}); continue; }
                std::string val;
                if (k + 1 < a.size()) { val = a.substr(k + 1); if (!val.empty() && val[0] == '=') val.erase(0, 1); }
                else if (!take(*opt, false, "", val)) return false;
                m_seen.push_back({opt->name, val});
                break;
            }
        }
    }
    return true;
}

bool CommandLine::Has(const std::string& name) const {
    for (const Seen& s : m_seen) if (s.name == name) return true;
    return false;
}

std::string CommandLine::Get(const std::string& name, const std::string& def) const {
    for (auto it = m_seen.rbegin(); it != m_seen.rend(); ++it)
        if (it->name == name) return it->value;
    if (const Option* o = FindLong(name); o && !o->defaultValue.empty()) return o->defaultValue;
    return def;
}

std::vector<std::string> CommandLine::GetAll(const std::string& name) const {
    std::vector<std::string> out;
    for (const Seen& s : m_seen) if (s.name == name) out.push_back(s.value);
    return out;
}

namespace {
// The numbers are read the same way on every platform. The C library still does the reading (strtoll, strtod), but what
// the C standard leaves to each library is decided here: `long` is 64 bits on Linux and 32 on Windows, so the whole
// number is read as a 64-bit `long long`; and whether strtod sets ERANGE when a result is tiny (C11 7.22.1.3p10:
// implementation-defined) differs between glibc and MinGW's strtod (which accepted a hexadecimal subnormal such as
// "-0xb8b596ecbC733A0Fp-1098" that glibc refuses), so the range is judged from the value, not from errno. Written from
// the C standard (7.22.1.3, 7.22.1.4) and IEEE 754's number classes. test_command_line_strict pins the cases.
bool ParseIntStrict(const std::string& s, long long& v) {
    if (s.empty()) return false;
    char* end = nullptr; errno = 0;
    v = std::strtoll(s.c_str(), &end, 10);   // ERANGE on overflow is required of every C library (7.22.1.4p8)
    // the whole value: `*end == '\0'` alone would stop at a NUL byte inside it ("5\0x" read as 5; test_command_line_strict)
    return errno == 0 && end == s.c_str() + s.size();
}
// The significand of a number strtod read whole has a nonzero digit (it stops at the exponent: 'p' for hexadecimal,
// 'e' for decimal).
bool HasNonzeroDigit(const std::string& s) {
    std::size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    const bool hex = i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X');
    if (hex) i += 2;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (hex ? (c == 'p' || c == 'P') : (c == 'e' || c == 'E')) break;
        if ((c >= '1' && c <= '9') || (hex && std::isxdigit((unsigned char)c) && c != '0')) return true;
    }
    return false;
}
// The whole text is a number and in range: not a NaN; an infinity only when written as one ("inf", "infinity"), not a
// finite text that overflowed; not a subnormal (below DBL_MIN, exact or not: out of range on every platform); and not
// a nonzero text that rounded to zero.
bool ParseFloatStrict(const std::string& s, double& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size() || v != v) return false;   // the whole value (see ParseIntStrict); no NaN
    const double a = std::fabs(v);
    if (a > DBL_MAX) {   // an infinity: written as a word, or an overflow
        std::size_t i = 0;
        while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        return i < s.size() && (s[i] == 'i' || s[i] == 'I');
    }
    if (a == 0) return !HasNonzeroDigit(s);
    return a >= DBL_MIN;
}
}

int CommandLine::GetInt(const std::string& name, int def) const {
    long long v = 0;
    return ParseIntStrict(Get(name), v) && v >= -2147483647LL - 1 && v <= 2147483647LL ? (int)v : def;
}
float CommandLine::GetFloat(const std::string& name, float def) const {
    double v = 0;
    return ParseFloatStrict(Get(name), v) ? (float)v : def;
}
bool CommandLine::GetBool(const std::string& name, bool def) const {
    // Like the other getters: the command line first, then the default the option was declared with, then `def`.
    std::string v;
    if (Has(name)) v = Get(name);
    else if (const Option* o = FindLong(name); o && !o->defaultValue.empty()) v = o->defaultValue;
    else return def;
    for (char& c : v) c = (char)std::tolower((unsigned char)c);
    if (v == "0" || v == "false" || v == "off" || v == "no") return false;
    return true;
}

bool CommandLine::TryGetInt(const std::string& name, int lo, int hi, int& out) {
    if (!Has(name)) return true;
    long long v = 0;
    if (!ParseIntStrict(Get(name), v) || v < lo || v > hi)
        return Fail("--" + name + " needs a whole number from " + std::to_string(lo) + " to " + std::to_string(hi));
    out = (int)v; return true;
}
bool CommandLine::TryGetFloat(const std::string& name, float lo, float hi, float& out) {
    if (!Has(name)) return true;
    double v = 0;
    if (!ParseFloatStrict(Get(name), v) || v < lo || v > hi)
        return Fail("--" + name + " needs a number from " + std::to_string(lo) + " to " + std::to_string(hi));
    out = (float)v; return true;
}

std::string CommandLine::Usage(const std::string& program, const std::string& summary) const {
    std::string out = "Usage: " + program + " [options]";
    out += "\n";
    if (!summary.empty()) out += summary + "\n";
    // Left column: "  -w, --name VALUE"
    std::vector<std::string> left;
    std::size_t width = 0;
    for (const Option& o : m_options) {
        std::string l = "  ";
        if (o.shortName) { l += '-'; l += o.shortName; l += ", "; } else l += "    ";
        l += "--" + o.name;
        if (o.kind == Kind::Value) l += " " + (o.valueName.empty() ? std::string("VALUE") : o.valueName);
        else if (o.kind == Kind::OptionalValue) l += " [" + (o.valueName.empty() ? std::string("VALUE") : o.valueName) + "]";
        width = std::max(width, l.size());
        left.push_back(l);
    }
    if (!m_options.empty()) out += "\nOptions:\n";
    for (std::size_t i = 0; i < m_options.size(); ++i) {
        const Option& o = m_options[i];
        out += left[i];
        if (!o.help.empty() || !o.defaultValue.empty()) {
            out += std::string(width - left[i].size() + 2, ' ') + o.help;
            if (!o.defaultValue.empty()) out += (o.help.empty() ? "" : " ") + std::string("(default ") + o.defaultValue + ")";
        }
        out += "\n";
    }
    return out;
}

} // namespace okay
