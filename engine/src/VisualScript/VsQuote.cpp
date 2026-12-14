// The .okayvs text quoting shared by the runtime, the checker and the editor (declared in NodeGraph.hpp). In its own
// file, apart from NodeGraph.cpp's node factory, so it can be compiled on its own: the OkayScript port
// (okayscript/engine/visualscript/okayvs_text.okay) is compared with this file by
// tests/okayscript_compare/interop/visualscript_text_compare.cpp (design note 100). Our own code.
#include "okay/VisualScript/NodeGraph.hpp"

#include <cctype>

namespace okay::vs {

namespace {
// One pass over a line. `escapes` reads \" and \\ inside quotes; `unterminated`
// is set when a quote never closes (an old, escape-free file).
std::vector<std::string> TokenizePass(const std::string& line, bool escapes, bool& unterminated) {
    std::vector<std::string> out;
    std::string cur;
    bool have = false;   // cur holds a token (an empty "" counts)
    const std::size_t n = line.size();
    std::size_t i = 0;
    while (i < n) {
        const char c = line[i];
        if (c == '"') {
            cur += '"'; have = true; ++i;
            bool closed = false;
            while (i < n) {
                const char q = line[i];
                if (escapes && q == '\\' && i + 1 < n && (line[i + 1] == '"' || line[i + 1] == '\\')) { cur += line[i + 1]; i += 2; continue; }
                if (q == '"') { closed = true; ++i; break; }
                cur += q; ++i;
            }
            // A quote that never closes is old content (the old editor wrote
            // x"y bare): keep it as written, no closing quote invented.
            if (closed) cur += '"';
            else unterminated = true;
        } else if (c == '#') {
            break;   // a comment
        } else if (std::isspace((unsigned char)c)) {
            if (have) { out.push_back(cur); cur.clear(); have = false; }
            ++i;
        } else {
            cur += c; have = true; ++i;
        }
    }
    if (have) out.push_back(cur);
    return out;
}
} // namespace

std::vector<std::string> TokenizeLine(const std::string& line) {
    bool bad = false;
    std::vector<std::string> t = TokenizePass(line, true, bad);
    if (!bad) return t;
    bad = false;
    return TokenizePass(line, false, bad);   // an old file: no escapes
}

std::string QuoteText(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o + '"';
}

std::string QuoteIfNeeded(const std::string& s) {
    if (s.empty()) return "\"\"";
    for (char c : s)
        if (c == ' ' || c == '\t' || c == '#' || c == '"') return QuoteText(s);
    return s;
}

bool ParseQuoted(const std::string& field, std::string& out) {
    if (field.size() < 2 || field.front() != '"') return false;
    const std::vector<std::string> t = TokenizeLine(field);
    if (t.size() != 1 || t[0].size() < 2 || t[0].front() != '"' || t[0].back() != '"') return false;
    out = t[0].substr(1, t[0].size() - 2);
    return true;
}

} // namespace okay::vs
