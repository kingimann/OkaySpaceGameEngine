// `okayscript migrate` (Migrate.hpp): the older OkayScript syntax to today's, for a person's own project.
//
// Written from scripts/okayscript_migrate_types.py's description of each step (its docstring and comments), with the
// renamings read from MigrateRules.inc, the file both tools read. scripts/test_okayscript_migrate_cmd.py runs both on
// the same inputs and compares the results, so the two stay the same tool. Our own code; standard library only.
#include "okayscript/Migrate.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Ast.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <tuple>

namespace okayscript {
namespace migrate {

namespace {

const char kRulesText[] =
#include "MigrateRules.inc"
    ;

// ---- characters (bytes; a byte of a UTF-8 sequence counts as a word character, as a letter does in the script's \w)
bool IsWord(char c) {
    unsigned char u = (unsigned char)c;
    return u >= 0x80 || std::isalnum(u) || c == '_';
}
bool IsAsciiAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsAlnumAscii(char c) { return IsAsciiAlpha(c) || IsDigit(c); }
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool StartsWith(const std::string& s, std::size_t at, const char* p) {
    std::size_t n = std::strlen(p);
    return at <= s.size() && s.compare(at, n, p) == 0 && s.size() - at >= n;
}
bool Contains(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
std::string Strip(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && IsSpace(s[a])) ++a;
    while (b > a && IsSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
std::string RStrip(const std::string& s) {
    std::size_t b = s.size();
    while (b > 0 && IsSpace(s[b - 1])) --b;
    return s.substr(0, b);
}
std::string LStrip(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && IsSpace(s[a])) ++a;
    return s.substr(a);
}
std::vector<std::string> SplitLines(const std::string& s) {   // dup-allow: okayscript_lang has no engine headers (okay::str is in the engine); keeps a last empty line
    std::vector<std::string> out;
    std::size_t at = 0;
    while (true) {
        std::size_t nl = s.find('\n', at);
        if (nl == std::string::npos) { out.push_back(s.substr(at)); break; }
        out.push_back(s.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}
std::string JoinLines(const std::vector<std::string>& v, std::size_t from = 0, std::size_t to = std::string::npos) {
    std::string out;
    if (to > v.size()) to = v.size();
    for (std::size_t i = from; i < to; ++i) {
        if (i > from) out += '\n';
        out += v[i];
    }
    return out;
}
std::string Replace(std::string s, const std::string& a, const std::string& b) {
    std::size_t at = 0;
    while ((at = s.find(a, at)) != std::string::npos) { s.replace(at, a.size(), b); at += b.size(); }
    return s;
}
// A literal for std::regex.
std::string Esc(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (std::strchr("^$\\.*+?()[]{}|/", c)) out += '\\';
        out += c;
    }
    return out;
}
bool Search(const std::string& s, const std::string& pattern) { return std::regex_search(s, std::regex(pattern)); }
bool Full(const std::string& s, const std::string& pattern) { return std::regex_match(s, std::regex(pattern)); }
// The run of word characters at `at`.
std::size_t WordEnd(const std::string& s, std::size_t at) {
    while (at < s.size() && IsWord(s[at])) ++at;
    return at;
}
// `name` at `at`, not after a word character or '.' (the script's (?<![\w.])name), and, when `wholeEnd`, not followed
// by a word character.
bool NameAt(const std::string& s, std::size_t at, const std::string& name, bool wholeEnd) {
    if (s.compare(at, name.size(), name) != 0 || s.size() - at < name.size()) return false;
    if (at > 0 && (IsWord(s[at - 1]) || s[at - 1] == '.')) return false;
    if (wholeEnd && at + name.size() < s.size() && IsWord(s[at + name.size()])) return false;
    return true;
}
// The first `name` from `from` that NameAt accepts.
std::size_t FindName(const std::string& s, const std::string& name, std::size_t from, bool wholeEnd) {
    while ((from = s.find(name, from)) != std::string::npos) {
        if (NameAt(s, from, name, wholeEnd)) return from;
        ++from;
    }
    return std::string::npos;
}

// ---- the rules
struct Tables {
    std::map<std::string, std::string> types;
    std::set<std::string> proseTypes, notAType, notResult, bareNot, modifiers;
    std::vector<std::string> libModules, mathFunctions, mathBits, mathConstants;
    std::map<std::string, std::string> wrapping, textRenames;
    std::vector<std::string> textNames;
    std::vector<std::string> declRefused, visRefused;
    std::vector<std::string> visWords;   // narrowest first
    std::string modulesRefused, wrapRefused, mathsRefused, textRefused, keep;
};
const Tables& T() {
    static const Tables t = [] {
        Tables x;
        const Rules& r = BuiltInRules();
        for (auto& p : r.Get("types").pairs) x.types[p.first] = p.second;
        for (auto& w : r.Get("prose_types").words) x.proseTypes.insert(w);
        for (auto& w : r.Get("not_a_type").words) x.notAType.insert(w);
        for (auto& w : r.Get("not_result").words) x.notResult.insert(w);
        for (auto& w : r.Get("bare_not").words) x.bareNot.insert(w);
        for (auto& w : r.Get("modifiers").words) x.modifiers.insert(w);
        x.libModules = r.Get("library_modules").words;
        x.mathFunctions = r.Get("math_functions").words;
        x.mathBits = r.Get("math_bits").words;
        x.mathConstants = r.Get("math_constants").words;
        for (auto& p : r.Get("wrapping").pairs) x.wrapping[p.first] = p.second;
        for (auto& p : r.Get("text_renames").pairs) { x.textRenames[p.first] = p.second; x.textNames.push_back(p.first); }
        std::istringstream d(r.Pair("refused", "declarations"));
        for (std::string w; d >> w;) x.declRefused.push_back(w);
        x.modulesRefused = r.Pair("refused", "modules");
        x.wrapRefused = r.Pair("refused", "wrapping");
        x.mathsRefused = r.Pair("refused", "maths");
        x.textRefused = r.Pair("refused", "text");
        std::istringstream v(r.Pair("refused", "visibility"));
        for (std::string w; v >> w;) x.visRefused.push_back(w);
        x.visWords = r.Get("visibility").words;
        const auto& keep = r.Get("keep").lines;
        x.keep = keep.empty() ? "okayscript-migrate: keep" : keep[0];
        return x;
    }();
    return t;
}

}  // namespace

// ---- rules file
const RuleSection& Rules::Get(const std::string& name) const {
    static const RuleSection none;
    for (auto& s : sections)
        if (s.first == name) return s.second;
    return none;
}
std::string Rules::Pair(const std::string& section, const std::string& key) const {
    for (auto& p : Get(section).pairs)
        if (p.first == key) return p.second;
    return "";
}
bool ParseRules(const std::string& text, Rules& out, std::string& error) {
    out = Rules();
    RuleSection* cur = nullptr;
    int lineNo = 0;
    for (const std::string& raw : SplitLines(text)) {
        ++lineNo;
        std::string line = raw;
        std::size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = Strip(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            out.sections.push_back({line.substr(1, line.size() - 2), RuleSection()});
            cur = &out.sections.back().second;
            continue;
        }
        if (!cur) { error = "line " + std::to_string(lineNo) + ": a rule before the first [section]"; return false; }
        cur->lines.push_back(line);
        std::size_t eq = line.find(" = ");
        if (eq != std::string::npos) {
            cur->pairs.push_back({Strip(line.substr(0, eq)), Strip(line.substr(eq + 3))});
        } else {
            std::istringstream ws(line);
            for (std::string w; ws >> w;) cur->words.push_back(w);
        }
    }
    return true;
}
const char* BuiltInRulesText() { return kRulesText; }
const Rules& BuiltInRules() {
    static const Rules r = [] {
        Rules x;
        std::string err;
        ParseRules(kRulesText, x, err);
        return x;
    }();
    return r;
}

std::vector<std::string> StepNames(unsigned mask) {
    static const std::pair<unsigned, const char*> names[] = {
        {kModules, "library modules (std. to okay.)"}, {kWrapping, "wrapping operators"}, {kMaths, "okay.math names"},
        {kTypes, "type names"}, {kDeclarations, "declarations"}, {kAppends, "appends joined"}, {kLoops, "loops"},
        {kVisibility, "visibility words"}};
    std::vector<std::string> out;
    for (auto& n : names)
        if (mask & n.first) out.push_back(n.second);
    return out;
}

// ======== step 1: type names ========
namespace {
std::string InterpHoles(const std::string& src, std::size_t q, std::size_t& end);
}

std::string Prose(const std::string& text) {
    // `code` in backticks first, then the whole-word names that can only be types
    std::string a;
    std::size_t i = 0, n = text.size();
    while (i < n) {
        if (text[i] == '`') {
            std::size_t j = i + 1;
            while (j < n && text[j] != '`' && text[j] != '\n') ++j;
            if (j < n && text[j] == '`') {
                a += '`' + Types(text.substr(i + 1, j - i - 1)) + '`';
                i = j + 1;
                continue;
            }
        }
        a += text[i++];
    }
    std::string out;
    i = 0, n = a.size();
    while (i < n) {
        if (IsWord(a[i]) && (i == 0 || !IsWord(a[i - 1]))) {
            std::size_t e = WordEnd(a, i);
            std::string w = a.substr(i, e - i);
            auto it = T().proseTypes.count(w) ? T().types.find(w) : T().types.end();
            out += it != T().types.end() ? it->second : w;
            i = e;
            continue;
        }
        out += a[i++];
    }
    return out;
}

std::string Types(const std::string& src) {
    std::string out;
    std::size_t i = 0, n = src.size();
    while (i < n) {
        char c = src[i];
        if (c == '/' && i + 1 < n && src[i + 1] == '/') {
            std::size_t j = src.find('\n', i);
            if (j == std::string::npos) j = n;
            out += Prose(src.substr(i, j - i));
            i = j;
        } else if (c == '/' && i + 1 < n && src[i + 1] == '*') {
            std::size_t j = src.find("*/", i + 2);
            j = j == std::string::npos ? n : j + 2;
            out += Prose(src.substr(i, j - i));
            i = j;
        } else if (c == '$' && i + 1 < n && src[i + 1] == '"') {
            std::size_t end = 0;
            std::string piece = InterpHoles(src, i + 1, end);
            out += "$" + piece;
            i = end;
        } else if (c == '"' || c == '\'') {
            std::size_t j = i + 1;
            while (j < n && src[j] != c && src[j] != '\n') j += src[j] == '\\' ? 2 : 1;
            j = std::min(j + 1, n);
            out += src.substr(i, j - i);
            i = j;
        } else if (IsAsciiAlpha(c) || c == '_') {
            std::size_t j = i + 1;
            while (j < n && (IsAlnumAscii(src[j]) || src[j] == '_')) ++j;
            std::string w = src.substr(i, j - i);
            auto it = T().types.find(w);
            out += it != T().types.end() ? it->second : w;
            i = j;
        } else if (IsDigit(c)) {
            std::size_t j = i;
            while (j < n && (IsWord(src[j]) || src[j] == '.')) ++j;
            out += src.substr(i, j - i);
            i = j;
        } else {
            out += c;
            ++i;
        }
    }
    return out;
}

namespace {
// $"..." from the quote at q: the text kept, the {...} holes rewritten as code.
std::string InterpHoles(const std::string& src, std::size_t q, std::size_t& end) {
    std::string out = "\"";
    std::size_t i = q + 1, n = src.size();
    while (i < n && src[i] != '"' && src[i] != '\n') {
        if (src[i] == '\\') {
            out += src.substr(i, 2);
            i += 2;
        } else if (StartsWith(src, i, "{{")) {   // a brace as text, not a hole
            out += "{{";
            i += 2;
        } else if (src[i] == '{') {
            int depth = 1;
            std::size_t j = i + 1;
            while (j < n && depth && src[j] != '\n') {
                if (src[j] == '"') {
                    std::size_t k = j + 1;
                    while (k < n && src[k] != '"' && src[k] != '\n') k += src[k] == '\\' ? 2 : 1;
                    j = k + 1;
                    continue;
                }
                if (src[j] == '{') ++depth;
                else if (src[j] == '}') --depth;
                ++j;
            }
            std::size_t innerEnd = j >= 1 ? j - 1 : j;
            if (innerEnd < i + 1) innerEnd = i + 1;
            out += "{" + Types(src.substr(i + 1, std::min(innerEnd, n) - (i + 1))) + "}";
            i = j;
        } else {
            out += src[i++];
        }
    }
    if (i < n && src[i] == '"') { out += '"'; ++i; }
    end = std::min(i, n);
    return out;
}

// ======== step 2: declarations ========
enum class Tk { Id, Num, Str, P, End };
struct Token {
    Tk kind;
    std::string text;
    std::size_t start, end;
    int line;
};

std::vector<Token> Tokens(const std::string& src) {
    static const char* punct[] = {"...", "<<=", ">>=", "?\?=", "=>", "->", "==", "!=", "<=", ">=", "&&", "||", "++", "--",
                                  "+=", "-=", "*=", "/=", "%=", "??", "?.", "::"};
    std::vector<Token> out;
    std::size_t i = 0, n = src.size();
    int line = 1;
    auto skipString = [&](std::size_t j, char quote) {
        ++j;
        while (j < n && src[j] != quote && src[j] != '\n') j += src[j] == '\\' ? 2 : 1;
        return std::min(j + 1, n);
    };
    auto countNl = [&](std::size_t a, std::size_t b) { return (int)std::count(src.begin() + (std::ptrdiff_t)a, src.begin() + (std::ptrdiff_t)std::min(b, n), '\n'); };
    while (i < n) {
        char c = src[i];
        if (c == '\n') { ++line; ++i; }
        else if (IsSpace(c)) ++i;
        else if (StartsWith(src, i, "//")) {
            std::size_t j = src.find('\n', i);
            i = j == std::string::npos ? n : j;
        } else if (StartsWith(src, i, "/*")) {
            std::size_t j = src.find("*/", i + 2);
            j = j == std::string::npos ? n : j + 2;
            line += countNl(i, j);
            i = j;
        } else if (StartsWith(src, i, "\"\"\"") || StartsWith(src, i, "$\"\"\"")) {
            std::size_t k = i + (c == '$' ? 4 : 3);
            std::size_t j = src.find("\"\"\"", k);
            j = j == std::string::npos ? n : j + 3;
            out.push_back({Tk::Str, src.substr(i, j - i), i, j, line});
            line += countNl(i, j);
            i = j;
        } else if (StartsWith(src, i, "@\"")) {
            std::size_t j = i + 2;
            while (j < n) {
                if (src[j] == '"') {
                    if (j + 1 < n && src[j + 1] == '"') { j += 2; continue; }
                    ++j;
                    break;
                }
                ++j;
            }
            out.push_back({Tk::Str, src.substr(i, j - i), i, j, line});
            line += countNl(i, j);
            i = j;
        } else if (StartsWith(src, i, "$\"")) {
            std::size_t j = i + 2;
            int depth = 0;
            while (j < n && src[j] != '\n') {
                char ch = src[j];
                if (ch == '\\') { j += 2; continue; }
                if (depth && ch == '"') { j = skipString(j, '"'); continue; }
                if (!depth && (StartsWith(src, j, "{{") || StartsWith(src, j, "}}"))) { j += 2; continue; }   // a brace as text
                if (ch == '{') ++depth;
                else if (ch == '}' && depth) --depth;
                else if (ch == '"' && !depth) { ++j; break; }
                ++j;
            }
            j = std::min(j, n);
            out.push_back({Tk::Str, src.substr(i, j - i), i, j, line});
            i = j;
        } else if (c == '"' || c == '\'') {
            std::size_t j = skipString(i, c);
            out.push_back({Tk::Str, src.substr(i, j - i), i, j, line});
            i = j;
        } else if (IsAsciiAlpha(c) || c == '_') {
            std::size_t j = i + 1;
            while (j < n && (IsAlnumAscii(src[j]) || src[j] == '_')) ++j;
            out.push_back({Tk::Id, src.substr(i, j - i), i, j, line});
            i = j;
        } else if (IsDigit(c)) {
            std::size_t j = i;
            while (j < n && (IsWord(src[j]) || src[j] == '.')) ++j;
            out.push_back({Tk::Num, src.substr(i, j - i), i, j, line});
            i = j;
        } else {
            bool done = false;
            for (const char* p : punct) {
                if (StartsWith(src, i, p)) {
                    std::size_t len = std::strlen(p);
                    out.push_back({Tk::P, p, i, i + len, line});
                    i += len;
                    done = true;
                    break;
                }
            }
            if (!done) { out.push_back({Tk::P, std::string(1, c), i, i + 1, line}); ++i; }
        }
    }
    out.push_back({Tk::End, "", n, n, line + 1});
    return out;
}

struct Edit {
    std::size_t start, end;
    std::string text;
};

class Decls {
public:
    Decls(const std::string& src, bool script, bool strict) : m_src(src), m_t(Tokens(src)), m_script(script), m_strict(strict) {}

    std::vector<Edit> Run() {
        struct Ctx { std::string ctx; std::optional<std::string> cls; };
        std::vector<Ctx> stack{{"top", std::nullopt}};
        std::size_t i = 0;
        int prevLine = 0, depth = 0;
        bool haveLast = false;
        std::string last;
        std::optional<Ctx> pending;
        auto step = [&](std::size_t next, const std::string& l, int line) { i = next; last = l; haveLast = true; prevLine = line; };
        while (m_t[i].kind != Tk::End) {
            const Token& tk = m_t[i];
            const std::string& x = tk.text;
            Ctx top = stack.back();
            if (tk.kind == Tk::P && x == "{") {
                stack.push_back(pending && depth == 0 ? *pending : Ctx{"block", std::nullopt});
                pending.reset();
                step(i + 1, "{", tk.line);
                continue;
            }
            if (tk.kind == Tk::P && x == "}") {
                if (stack.size() > 1) stack.pop_back();
                step(i + 1, "}", tk.line);
                continue;
            }
            if (top.ctx == "block") { step(i + 1, x, tk.line); continue; }
            bool starts = depth == 0 && (!haveLast || last == "{" || last == "}" || last == ";" || tk.line > prevLine);
            if (tk.kind == Tk::P && (x == "(" || x == "[")) ++depth;
            else if (tk.kind == Tk::P && (x == ")" || x == "]")) depth = std::max(0, depth - 1);
            if (depth == 0 && tk.kind == Tk::Id && (x == "struct" || x == "class" || x == "interface" || x == "extend") && Is(i + 1, Tk::Id)) {
                pending = Ctx{"body", At(i + 1).text};
                step(i + 1, x, tk.line);
                continue;
            }
            if (starts && tk.kind == Tk::Id && (x == "when" || x == "namespace" || x == "else")) {
                pending = top;
                step(i + 1, x, tk.line);
                continue;
            }
            if (starts && tk.kind == Tk::Id && (x == "extern" || x == "export") && Is(i + 1, Tk::Str) && Is(i + 2, Tk::P, "{")) {
                pending = top;
                step(i + 2, "str", tk.line);
                continue;
            }
            std::optional<std::size_t> j;
            if (starts) j = Decl(i, top.ctx, top.cls);
            if (j && tk.kind == Tk::P && x == "(") --depth;
            if (!j) { step(i + 1, x, tk.line); continue; }
            step(*j, ")", m_t[*j - 1].line);
        }
        return m_edits;
    }

private:
    const std::string& m_src;
    std::vector<Token> m_t;
    bool m_script, m_strict;
    std::vector<Edit> m_edits;

    const Token& At(std::size_t i) const { return m_t[std::min(i, m_t.size() - 1)]; }
    bool Is(std::size_t i, Tk kind, const char* text = nullptr) const {
        const Token& tk = At(i);
        return tk.kind == kind && (!text || tk.text == text);
    }
    bool IsId(std::size_t i, const std::string& text) const { return At(i).kind == Tk::Id && At(i).text == text; }
    std::size_t Match(std::size_t i, const char* open, const char* close) const {
        int depth = 0;
        while (m_t[i].kind != Tk::End) {
            if (Is(i, Tk::P, open)) ++depth;
            else if (Is(i, Tk::P, close)) {
                if (--depth == 0) return i;
            }
            ++i;
        }
        return i;
    }
    std::optional<std::size_t> Angle(std::size_t i) const {
        int depth = 0;
        std::size_t j = i;
        while (true) {
            const Token& t = m_t[j];
            const std::string& x = t.text;
            if (t.kind == Tk::End || t.line != m_t[i].line) return std::nullopt;
            if (x == "<") ++depth;
            else if (x == ">") --depth;
            else if (x == ">>") depth -= 2;
            else if (!(t.kind == Tk::Id || t.kind == Tk::Num || x == "," || x == "[" || x == "]" || x == "." || x == "?" ||
                       x == ":" || x == "+" || x == "(" || x == ")" || x == "=>"))
                return std::nullopt;
            ++j;
            if (depth <= 0) {
                if (depth == 0) return j;
                return std::nullopt;
            }
        }
    }
    std::optional<std::size_t> TypeEnd(std::size_t i) const {
        const Token* tk = &At(i);
        if (tk->kind == Tk::Id && tk->text == "extern" && Is(i + 1, Tk::Str) && Is(i + 2, Tk::P, "(")) {
            i += 2;
            tk = &At(i);
        }
        if (tk->kind == Tk::P && tk->text == "(") {
            std::size_t j = Match(i, "(", ")");
            if (!Is(j + 1, Tk::P, "=>")) return std::nullopt;
            return TypeEnd(j + 2);
        }
        if (tk->kind != Tk::Id || T().notAType.count(tk->text) || T().modifiers.count(tk->text)) return std::nullopt;
        std::size_t j = i + 1;
        if ((tk->text == "unsigned" || tk->text == "signed") && Is(j, Tk::Id) && At(j).line == tk->line &&
            (At(j).text == "char" || At(j).text == "short" || At(j).text == "int" || At(j).text == "long"))
            ++j;
        while (Is(j, Tk::P, ".") && Is(j + 1, Tk::Id)) j += 2;
        if (Is(j, Tk::P, "<") && At(j).line == tk->line) {
            auto k = Angle(j);
            if (!k) return std::nullopt;
            j = *k;
        }
        if (Is(j, Tk::P, "?") && At(j).line == tk->line) ++j;
        while (Is(j, Tk::P, "[") && At(j).line == tk->line) j = Match(j, "[", "]") + 1;
        return j;
    }
    std::string Text(std::size_t a, std::size_t b) const { return m_src.substr(m_t[a].start, m_t[b - 1].end - m_t[a].start); }

    std::optional<std::size_t> Decl(std::size_t i, const std::string& ctx, const std::optional<std::string>& cls) {
        std::size_t j = i;
        while (Is(j, Tk::Id) && (T().modifiers.count(At(j).text) || At(j).text == "export")) {
            if ((At(j).text == "extern" || At(j).text == "export") && Is(j + 1, Tk::Str)) {
                if (Is(j + 2, Tk::P, "(")) break;
                j += 2;
            } else {
                ++j;
            }
        }
        if (At(j).kind == Tk::Id && (At(j).text == "function" || At(j).text == "constructor" || At(j).text == "destructor")) return std::nullopt;
        if (At(j).kind == Tk::P && At(j).text == "{") return std::nullopt;
        if (m_script && cls && IsId(j, *cls) && Is(j + 1, Tk::P, "(") && At(j + 1).line == At(j).line) {
            std::size_t close = Match(j + 1, "(", ")");
            if (At(close).kind != Tk::End && Is(close + 1, Tk::P, "{")) {
                m_edits.push_back({m_t[j].start, m_t[j].end, "constructor"});
                return close + 1;
            }
            return std::nullopt;
        }
        if (m_script && Is(j, Tk::Id) && !T().notAType.count(At(j).text) && !T().bareNot.count(At(j).text) &&
            Is(j + 1, Tk::P, "(") && At(j + 1).line == At(j).line) {
            std::size_t close = Match(j + 1, "(", ")");
            if (At(close).kind != Tk::End && Is(close + 1, Tk::P, "{")) {
                m_edits.push_back({m_t[j].start, m_t[j].start, "function "});
                return close + 1;
            }
            return std::nullopt;
        }
        std::size_t start = j;
        bool isRef = IsId(j, "ref") && Is(j + 1, Tk::Id);
        if (isRef) ++j;
        std::size_t tstart = j, tend;
        if (IsId(j, "void")) tend = j + 1;
        else {
            auto e = TypeEnd(j);
            if (!e) return std::nullopt;
            tend = *e;
        }
        std::size_t name = tend;
        if (!Is(name, Tk::Id) || At(name).line != At(tstart).line || T().notAType.count(At(name).text)) return std::nullopt;
        std::size_t k = name + 1;
        if (Is(k, Tk::P, "<") && At(k).line == At(name).line) {
            auto k2 = Angle(k);
            if (!k2) return std::nullopt;
            k = *k2;
        }
        if (!Is(k, Tk::P, "(") || At(k).line != At(name).line) return std::nullopt;
        std::size_t close = Match(k, "(", ")");
        if (At(close).kind == Tk::End) return std::nullopt;
        std::size_t after = close + 1;
        const Token& nxt = At(after);
        if (m_strict && !Is(after, Tk::P, "{")) return std::nullopt;
        if (!(Is(after, Tk::P, "{") || Is(after, Tk::P, ";") || IsId(after, "throws") || nxt.line != At(close).line ||
              nxt.kind == Tk::End || (m_script && Is(after, Tk::P, "=>"))))
            return std::nullopt;
        const std::string tname = At(name).text;
        const std::string rtype = Text(tstart, tend);
        bool isVoid = rtype == "void" || (m_script && T().notResult.count(rtype));
        if (!m_script && ctx == "body" && isVoid && !isRef && (tname == "Init" || tname == "Cleanup") && IsId(k + 1, "ref") && IsId(k + 2, "this")) {
            std::size_t first = k + 3;
            std::size_t endThis = Is(first, Tk::P, ",") ? m_t[first + 1].start : m_t[first].start;
            m_edits.push_back({m_t[start].start, m_t[name].end, tname == "Init" ? "constructor" : "destructor"});
            m_edits.push_back({m_t[k + 1].start, endThis, ""});
            return after;
        }
        m_edits.push_back({m_t[start].start, m_t[name].start, "function "});
        if (!isVoid) m_edits.push_back({m_t[close].end, m_t[close].end, std::string(" -> ") + (isRef ? "ref " : "") + rtype});
        return after;
    }
};
}  // namespace

bool IsModuleFile(const std::string& src) {
    // \s*(//[^\n]*\n\s*)*module\s+\w
    std::size_t i = 0, n = src.size();
    while (i < n && IsSpace(src[i])) ++i;
    while (StartsWith(src, i, "//")) {
        std::size_t nl = src.find('\n', i);
        if (nl == std::string::npos) return false;
        i = nl + 1;
        while (i < n && IsSpace(src[i])) ++i;
    }
    if (!StartsWith(src, i, "module")) return false;
    i += 6;
    if (i >= n || !IsSpace(src[i])) return false;
    while (i < n && IsSpace(src[i])) ++i;
    return i < n && IsWord(src[i]);
}

std::string Declarations(const std::string& srcIn, int script, bool strict, bool native) {
    if (script < 0 && native) script = 0;
    if (script < 0) script = IsModuleFile(srcIn) ? 0 : 1;
    std::vector<Edit> edits = Decls(srcIn, script != 0, strict).Run();
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) {
        return std::tie(a.start, a.end, a.text) > std::tie(b.start, b.end, b.text);
    });
    std::string src = srcIn;
    for (const Edit& e : edits) src = src.substr(0, e.start) + e.text + src.substr(e.end);
    return src;
}

// ======== step 3: modules ========
namespace {
// (?<![\w./-])std/(?=(?:[a-z_]+/)*(?:[a-z_]+\.okay|\*|[`'\s)\]]|$))
bool LibFileTail(const std::string& s, std::size_t pos) {
    auto lowerRun = [&](std::size_t p) {
        std::size_t e = p;
        while (e < s.size() && ((s[e] >= 'a' && s[e] <= 'z') || s[e] == '_')) ++e;
        return e;
    };
    while (true) {
        if (pos == s.size()) return true;
        char c = s[pos];
        if (c == '*' || c == '`' || c == '\'' || IsSpace(c) || c == ')' || c == ']') return true;
        std::size_t e = lowerRun(pos);
        if (e > pos && StartsWith(s, e, ".okay")) return true;
        if (e > pos && e < s.size() && s[e] == '/') { pos = e + 1; continue; }
        return false;
    }
}
std::string ModuleLine(const std::string& line) {
    if (Contains(line, T().modulesRefused)) return line;
    std::string a;
    // std.<module> (not after a word, '.' or ':'; not before "::")
    for (std::size_t i = 0; i < line.size();) {
        if (StartsWith(line, i, "std.") && !(i > 0 && (IsWord(line[i - 1]) || line[i - 1] == '.' || line[i - 1] == ':'))) {
            std::size_t e = WordEnd(line, i + 4);
            std::string w = line.substr(i + 4, e - i - 4);
            if (std::find(T().libModules.begin(), T().libModules.end(), w) != T().libModules.end() && !StartsWith(line, e, "::")) {
                a += "okay." + w;
                i = e;
                continue;
            }
        }
        a += line[i++];
    }
    // \b(okayscript|Tools)/std\b(?![:.\w-])
    std::string b;
    for (std::size_t i = 0; i < a.size();) {
        bool done = false;
        for (const char* folder : {"okayscript", "Tools"}) {
            std::string f = std::string(folder) + "/std";
            if (StartsWith(a, i, f.c_str()) && !(i > 0 && IsWord(a[i - 1]))) {
                std::size_t e = i + f.size();
                if (e < a.size() && (IsWord(a[e]) || a[e] == ':' || a[e] == '.' || a[e] == '-')) continue;
                b += std::string(folder) + "/okay";
                i = e;
                done = true;
                break;
            }
        }
        if (!done) b += a[i++];
    }
    std::string c;
    for (std::size_t i = 0; i < b.size();) {
        if (StartsWith(b, i, "std/") && !(i > 0 && (IsWord(b[i - 1]) || b[i - 1] == '.' || b[i - 1] == '/' || b[i - 1] == '-')) &&
            LibFileTail(b, i + 4)) {
            c += "okay/";
            i += 4;
            continue;
        }
        c += b[i++];
    }
    return c;
}
}  // namespace

std::string Modules(const std::string& text, FileKind) {
    if (Contains(text, T().modulesRefused)) return text;
    std::vector<std::string> lines = SplitLines(text);
    for (auto& l : lines) l = ModuleLine(l);
    return JoinLines(lines);
}

// ======== step 4: wrapping operators ========
namespace {
// text[i] is just after an opening '(': the arguments and the index after the closing ')'.
bool ArgsOfCall(const std::string& text, std::size_t i, std::vector<std::string>& args, std::size_t& end) {
    int depth = 0;
    std::size_t start = i, j = i, n = text.size();
    args.clear();
    while (j < n) {
        char c = text[j];
        if (c == '"' || c == '\'') {
            ++j;
            while (j < n && text[j] != c && text[j] != '\n') j += text[j] == '\\' ? 2 : 1;
        } else if (c == '(' || c == '[' || c == '{') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}') {
            if (depth == 0) {
                args.push_back(text.substr(start, j - start));
                end = j + 1;
                return true;
            }
            --depth;
        } else if (c == ',' && depth == 0) {
            args.push_back(text.substr(start, j - start));
            start = j + 1;
        }
        ++j;
    }
    return false;
}
bool SimpleOperand(const std::string& arg) {
    std::string flat;
    int depth = 0;
    for (char c : arg) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth == 0) flat += c;
    }
    // \s*-?[\w.\s]*
    std::size_t i = 0;
    while (i < flat.size() && IsSpace(flat[i])) ++i;
    if (i < flat.size() && flat[i] == '-') ++i;
    for (; i < flat.size(); ++i)
        if (!(IsWord(flat[i]) || flat[i] == '.' || IsSpace(flat[i]))) return false;
    if (Contains(" " + flat + " ", " as ")) return true;
    std::string s = Strip(flat);
    // \w\s+\w
    for (std::size_t k = 0; k + 1 < s.size(); ++k) {
        if (!IsWord(s[k]) || !IsSpace(s[k + 1])) continue;
        std::size_t e = k + 1;
        while (e < s.size() && IsSpace(s[e])) ++e;
        if (e < s.size() && IsWord(s[e])) return false;
    }
    return true;
}
// (?<![\w.])math\.Wrapping(Add|Sub|Mul)\(
bool FindWrapCall(const std::string& s, std::size_t from, std::size_t& start, std::size_t& end, std::string& which) {
    for (std::size_t at = from; (at = FindName(s, "math.Wrapping", at, false)) != std::string::npos; ++at) {
        std::size_t e = WordEnd(s, at + 13);
        std::string w = s.substr(at + 13, e - at - 13);
        if (T().wrapping.count(w) && e < s.size() && s[e] == '(') {
            start = at;
            end = e + 1;
            which = w;
            return true;
        }
    }
    return false;
}
}  // namespace

std::string Wrapping(const std::string& src) {
    std::string out;
    std::size_t pos = 0;
    while (true) {
        std::size_t ms, me;
        std::string which;
        if (!FindWrapCall(src, pos, ms, me, which)) { out += src.substr(pos); return out; }
        std::vector<std::string> args;
        std::size_t end = 0;
        if (!ArgsOfCall(src, me, args, end) || args.size() != 2) {
            out += src.substr(pos, me - pos);
            pos = me;
            continue;
        }
        std::string a = Wrapping(Strip(args[0])), b = Wrapping(Strip(args[1]));
        const std::string op = T().wrapping.at(which);
        std::string pa = SimpleOperand(a) ? a : "(" + a + ")";
        std::string pb = SimpleOperand(b) ? b : "(" + b + ")";
        std::string before = src.substr(pos, ms - pos);
        std::size_t lineStart = before.rfind('\n');
        lineStart = lineStart == std::string::npos ? 0 : lineStart + 1;
        std::string head = before.substr(lineStart);
        std::string after = src.substr(end);
        std::string rest = after.substr(0, after.find('\n'));
        // \s*(//.*)?
        std::string restL = LStrip(rest);
        bool tailOk = restL.empty() || StartsWith(restL, 0, "//");
        // (\s*)([\w.\[\]]+)\s*=\s*
        std::size_t h = 0;
        while (h < head.size() && IsSpace(head[h])) ++h;
        std::string indent = head.substr(0, h);
        std::size_t g2 = h;
        while (g2 < head.size() && (IsWord(head[g2]) || head[g2] == '.' || head[g2] == '[' || head[g2] == ']')) ++g2;
        bool assign = false;
        std::string target = head.substr(h, g2 - h);
        if (g2 > h) {
            std::size_t k = g2;
            while (k < head.size() && IsSpace(head[k])) ++k;
            if (k < head.size() && head[k] == '=') {
                ++k;
                while (k < head.size() && IsSpace(head[k])) ++k;
                assign = k == head.size();
            }
        }
        if (assign && tailOk && target == a && !Contains(a, "[")) {
            out += before.substr(0, lineStart) + indent + a + " " + op + "= " + b;
            pos = end;
            continue;
        }
        std::string prev = RStrip(head);
        bool safeBefore = prev.empty() || std::strchr("=(,[{", prev.back()) != nullptr ||
                          (prev.size() >= 6 && prev.compare(prev.size() - 6, 6, "return") == 0 &&
                           (prev.size() == 6 || !IsWord(prev[prev.size() - 7])));
        std::size_t k = 0;
        while (k < after.size() && (after[k] == ' ' || after[k] == '\t')) ++k;
        bool safeAfter = k == after.size() || std::strchr("),]};\n", after[k]) != nullptr || StartsWith(after, k, "//");
        std::string expr = pa + " " + op + " " + pb;
        out += before + (safeBefore && safeAfter ? expr : "(" + expr + ")");
        pos = end;
    }
}

// ======== step 5: okay.math ========
namespace {
const char* kNumberLiteral = R"(\s*-?\s*(\d[\d_]*(\.[\d_]+)?([eE][-+]?\d+)?|0x[0-9a-fA-F_]+)\s*)";
const char* kWholeTypes[] = {"signed char", "short", "int", "long", "unsigned char", "unsigned short", "unsigned int", "unsigned long"};
bool IsWholeType(const std::string& t) {
    for (const char* w : kWholeTypes)
        if (t == w) return true;
    return false;
}
bool IsFloatType(const std::string& t) { return t == "float" || t == "double"; }

std::string Join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? sep : "") + v[i];
    return out;
}

// (?<![\w.])math\.(NAME)F32\(  -> the name and the index after '('
bool FindOldMathCall(const std::string& s, std::size_t from, std::size_t& start, std::size_t& end, std::string& name) {
    for (std::size_t at = from; (at = FindName(s, "math.", at, false)) != std::string::npos; ++at) {
        std::size_t e = WordEnd(s, at + 5);
        std::string w = s.substr(at + 5, e - at - 5);
        if (w.size() > 3 && w.compare(w.size() - 3, 3, "F32") == 0 && e < s.size() && s[e] == '(') {
            std::string base = w.substr(0, w.size() - 3);
            bool known = std::find(T().mathFunctions.begin(), T().mathFunctions.end(), base) != T().mathFunctions.end() ||
                         std::find(T().mathBits.begin(), T().mathBits.end(), base) != T().mathBits.end();
            if (known) { start = at; end = e + 1; name = base; return true; }
        }
    }
    return false;
}

std::string MathsNames(const std::string& srcIn) {
    std::string out;
    std::size_t pos = 0;
    while (true) {
        std::size_t ms, me;
        std::string name;
        if (!FindOldMathCall(srcIn, pos, ms, me, name)) break;
        std::vector<std::string> args;
        std::size_t end;
        if (!ArgsOfCall(srcIn, me, args, end)) {
            out += srcIn.substr(pos, me - pos);
            pos = me;
            continue;
        }
        for (auto& a : args) a = MathsNames(Strip(a));
        bool literal = true;
        for (auto& a : args)
            if (!Full(a, kNumberLiteral)) literal = false;
        bool bits = std::find(T().mathBits.begin(), T().mathBits.end(), name) != T().mathBits.end();
        if (bits && literal) {
            std::string a0 = args.empty() ? "" : args[0];
            out += srcIn.substr(pos, ms - pos) + "math." + name + "(" + a0 + " as " + (name == "Bits" ? "float" : "unsigned int") + ")";
        } else if (literal) {
            out += srcIn.substr(pos, ms - pos) + "math." + name + "<float>(" + Join(args, ", ") + ")";
        } else {
            out += srcIn.substr(pos, ms - pos) + "math." + name + "(" + Join(args, ", ") + ")";
        }
        pos = end;
    }
    out += srcIn.substr(pos);
    const std::string src = out;
    // the constants: (?<![\w.])math\.(PI|..)_F32\b
    std::string res;
    std::size_t i = 0;
    while (i < src.size()) {
        std::size_t at = FindName(src, "math.", i, false);
        if (at == std::string::npos) break;
        std::size_t e = WordEnd(src, at + 5);
        std::string w = src.substr(at + 5, e - at - 5);
        std::string base = w.size() > 4 && w.compare(w.size() - 4, 4, "_F32") == 0 ? w.substr(0, w.size() - 4) : "";
        if (base.empty() || std::find(T().mathConstants.begin(), T().mathConstants.end(), base) == T().mathConstants.end()) {
            res += src.substr(i, at + 5 - i);
            i = at + 5;
            continue;
        }
        std::size_t nl = at == 0 ? std::string::npos : src.rfind('\n', at - 1);
        std::size_t lineStart = nl == std::string::npos ? 0 : nl + 1;
        std::size_t lineEnd = src.find('\n', e);
        std::string head = src.substr(lineStart, at - lineStart);
        std::string tail = src.substr(e, (lineEnd == std::string::npos ? src.size() : lineEnd) - e);
        bool plain = Full(head, R"((\s*(const\s+)?|.*[(,]\s*)float \w+\s*=\s*)") && Full(tail, R"(\s*([),].*|//.*)?)");
        res += src.substr(i, at - i) + (plain ? "math." + base : "(math." + base + " as float)");
        i = e;
    }
    res += src.substr(i);
    return res;
}

std::size_t FunctionEnd(const std::string& src, std::size_t brace) {
    int depth = 0;
    std::size_t j = brace, n = src.size();
    while (j < n) {
        char c = src[j];
        if (c == '/' && StartsWith(src, j, "//")) {
            std::size_t nl = src.find('\n', j);
            j = nl == std::string::npos ? n : nl;
            continue;
        }
        if (c == '"' || c == '\'') {
            ++j;
            while (j < n && src[j] != c && src[j] != '\n') j += src[j] == '\\' ? 2 : 1;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            if (--depth == 0) return j + 1;
        }
        ++j;
    }
    return n;
}
std::string Flat(const std::string& body) {
    std::string a;
    for (std::size_t i = 0; i < body.size();) {
        if (StartsWith(body, i, "//")) {
            std::size_t nl = body.find('\n', i);
            i = nl == std::string::npos ? body.size() : nl;
            continue;
        }
        a += body[i++];
    }
    std::string b;
    for (char c : a)
        if (!IsSpace(c)) b += c;
    return b;
}
struct Copy {
    std::string kind;   // clamp, min, max, abs, keep
    std::string lo, hi, why;
    bool bounds = false;
};
std::optional<Copy> PrivateCopy(const std::string& params, const std::string& result, const std::string& body) {
    std::vector<std::pair<std::string, std::string>> ps;
    if (!Strip(params).empty()) {
        std::string p;
        std::istringstream ss(params);
        while (std::getline(ss, p, ',')) {
            std::string s = Strip(p);
            std::size_t sp = s.rfind(' ');
            if (sp == std::string::npos) return std::nullopt;
            ps.push_back({s.substr(0, sp), s.substr(sp + 1)});
        }
        if (!params.empty() && params.back() == ',') return std::nullopt;
    }
    for (auto& p : ps)
        if (p.first != result) return std::nullopt;
    std::vector<std::string> names;
    for (auto& p : ps) names.push_back(p.second);
    const std::string b = Flat(body);
    const std::string num = R"((-?[\d.]+))";
    if (names.size() == 3) {
        const std::string &v = names[0], &lo = names[1], &hi = names[2];
        const std::string shapes[] = {"if(" + v + "<" + lo + "){return" + lo + "}if(" + v + ">" + hi + "){return" + hi + "}return" + v,
                                      "if(" + v + "<" + lo + "){return" + lo + "}returnif(" + v + ">" + hi + ")" + hi + "else" + v,
                                      "returnif(" + v + "<" + lo + ")" + lo + "elseif(" + v + ">" + hi + ")" + hi + "else" + v};
        for (auto& s : shapes)
            if (b == s) return Copy{"clamp", "", "", "", false};
        return std::nullopt;
    }
    if (names.size() == 1) {
        const std::string v = Esc(names[0]);
        for (const std::string& shape : {R"(if\()" + v + "<" + num + R"(\)\{return\1\}if\()" + v + ">" + num + R"(\)\{return\2\}return)" + v,
                                         R"(returnif\()" + v + "<" + num + R"(\)\1elseif\()" + v + ">" + num + R"(\)\2else)" + v}) {
            std::smatch m;
            if (std::regex_match(b, m, std::regex(shape)) && std::strtod(m[1].str().c_str(), nullptr) <= std::strtod(m[2].str().c_str(), nullptr))
                return Copy{"clamp", m[1].str(), m[2].str(), "", true};
        }
        if (Full(b, R"((if\()" + v + R"(<0(\.0)?\)\{return-)" + v + R"(\}return)" + v + R"(|returnif\()" + v + R"(<0(\.0)?\)-)" + v + "else" + v + ")")) {
            if (IsWholeType(result)) return Copy{"abs", "", "", "", false};
            if (IsFloatType(result)) return Copy{"keep", "", "", "`n < 0 ? -n : n` keeps -0 and a NaN's sign; math.Abs clears them", false};
        }
        return std::nullopt;
    }
    if (names.size() == 2) {
        const std::string a = Esc(names[0]), c = Esc(names[1]);
        const std::pair<const char*, std::vector<std::string>> kinds[] = {
            {"min", {R"(returnif\()" + a + "<" + c + R"(\))" + a + "else" + c, R"(if\()" + a + "<" + c + R"(\)\{return)" + a + R"(\}return)" + c,
                     R"(returnif\()" + c + "<" + a + R"(\))" + c + "else" + a, R"(if\()" + c + "<" + a + R"(\)\{return)" + c + R"(\}return)" + a}},
            {"max", {R"(returnif\()" + a + ">" + c + R"(\))" + a + "else" + c, R"(if\()" + a + ">" + c + R"(\)\{return)" + a + R"(\}return)" + c,
                     R"(returnif\()" + a + "<" + c + R"(\))" + c + "else" + a, R"(if\()" + a + "<" + c + R"(\)\{return)" + c + R"(\}return)" + a}}};
        for (auto& k : kinds) {
            bool any = false;
            for (auto& sh : k.second)
                if (Full(b, sh)) any = true;
            if (!any) continue;
            std::string kind = k.first;
            if (IsWholeType(result)) return Copy{kind, "", "", "", false};
            if (IsFloatType(result)) {
                std::string cap = kind;
                cap[0] = (char)std::toupper((unsigned char)cap[0]);
                return Copy{"keep", "", "",
                            "a comparison and a choice give a NaN argument, or the sign of two zeros, differently from math." + cap +
                                ", which follows IEEE 754 " + kind + "imumNumber",
                            false};
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}
// Every call `name(args)` of a module's own function becomes make(args).
std::string ReplaceCalls(const std::string& src, const std::string& name, const std::function<std::string(const std::vector<std::string>&)>& make) {
    std::string out;
    std::size_t pos = 0;
    const std::string call = name + "(";
    while (true) {
        std::size_t at = FindName(src, call, pos, false);
        if (at == std::string::npos) { out += src.substr(pos); return out; }
        std::size_t me = at + call.size();
        std::vector<std::string> args;
        std::size_t end;
        if (!ArgsOfCall(src, me, args, end)) {
            out += src.substr(pos, me - pos);
            pos = me;
            continue;
        }
        for (auto& a : args) a = MathsNames(Strip(a));
        out += src.substr(pos, at - pos) + make(args);
        pos = end;
    }
}
// ^function (\w+)\(([^()]*)\) -> ([\w ]+?) \{   (at a line start)
bool PrivateFnAt(const std::string& src, std::size_t at, std::size_t& end, std::string& name, std::string& params, std::string& result) {
    if (!StartsWith(src, at, "function ")) return false;
    std::size_t i = at + 9;
    std::size_t e = i;
    while (e < src.size() && IsWord(src[e])) ++e;
    if (e == i || e >= src.size() || src[e] != '(') return false;
    name = src.substr(i, e - i);
    std::size_t p = e + 1, q = p;
    while (q < src.size() && src[q] != '(' && src[q] != ')') ++q;
    if (q >= src.size() || src[q] != ')') return false;
    params = src.substr(p, q - p);
    if (!StartsWith(src, q + 1, " -> ")) return false;
    std::size_t r = q + 5, s = r;
    // the shortest run of [\w ]+ followed by " {"
    while (s < src.size() && (IsWord(src[s]) || src[s] == ' ')) {
        ++s;
        if (StartsWith(src, s, " {")) {
            result = src.substr(r, s - r);
            end = s + 2;
            return true;
        }
    }
    return false;
}
}  // namespace

std::string Maths(const std::string& srcIn, std::vector<std::string>* notes) {
    if (Contains(srcIn, T().mathsRefused)) return srcIn;
    std::string src = MathsNames(srcIn);
    bool changed = !Contains(src, T().keep);
    std::set<std::string> noted;
    while (changed) {
        changed = false;
        std::size_t pos = 0;
        while (pos <= src.size()) {
            // the next line start at or after pos where the pattern matches
            std::size_t at = pos, fnEnd = 0;
            std::string name, params, result;
            bool found = false;
            while (at <= src.size()) {
                if ((at == 0 || src[at - 1] == '\n') && PrivateFnAt(src, at, fnEnd, name, params, result)) { found = true; break; }
                std::size_t nl = src.find('\n', at);
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
            if (!found) break;
            std::size_t end = FunctionEnd(src, fnEnd - 1);
            std::string body = src.substr(fnEnd, end - 1 - fnEnd);
            auto what = PrivateCopy(params, result, body);
            if (!what) { pos = fnEnd; continue; }
            if (what->kind == "keep") {
                if (notes && noted.insert(name).second) notes->push_back("kept the private `" + name + "`: " + what->why);
                pos = fnEnd;
                continue;
            }
            std::size_t start = at;
            while (true) {
                std::size_t prev = 0;
                if (start > 0) {
                    std::size_t nl = start >= 2 ? src.rfind('\n', start - 2) : std::string::npos;
                    prev = nl == std::string::npos ? 0 : nl + 1;
                }
                if (start > 0 && StartsWith(LStrip(src.substr(prev, start - prev)), 0, "//")) start = prev;
                else break;
            }
            std::size_t stop = end < src.size() && src[end] == '\n' ? end + 1 : end;
            src = src.substr(0, start) + src.substr(stop);
            if (what->kind == "clamp" && what->bounds) {
                std::string lo = what->lo, hi = what->hi;
                src = ReplaceCalls(src, name, [&](const std::vector<std::string>& a) { return "math.Clamp(" + (a.empty() ? "" : a[0]) + ", " + lo + ", " + hi + ")"; });
            } else {
                std::string fn = what->kind == "clamp" ? "Clamp" : what->kind == "min" ? "Min" : what->kind == "max" ? "Max" : "Abs";
                src = ReplaceCalls(src, name, [&](const std::vector<std::string>& a) { return "math." + fn + "(" + Join(a, ", ") + ")"; });
            }
            // import okay.math, when missing: after the last import (or the module line)
            bool hasImport = false;
            for (const std::string& l : SplitLines(src))
                if (StartsWith(l, 0, "import okay.math") && (l.size() == 16 || !IsWord(l[16]))) hasImport = true;
            if (!hasImport) {
                std::size_t insertAt = 0, ls = 0;
                bool sawModule = false;
                while (ls < src.size()) {
                    std::size_t nl = src.find('\n', ls);
                    if (nl == std::string::npos) break;
                    std::string l = src.substr(ls, nl - ls);
                    if (!sawModule && StartsWith(l, 0, "module ") && l.size() > 7 && (IsWord(l[7]) || l[7] == '.')) { insertAt = nl + 1; sawModule = true; }
                    ls = nl + 1;
                }
                std::size_t lastImport = std::string::npos;
                ls = 0;
                while (ls < src.size()) {
                    std::size_t nl = src.find('\n', ls);
                    if (nl == std::string::npos) break;
                    if (StartsWith(src, ls, "import ")) lastImport = nl + 1;
                    ls = nl + 1;
                }
                if (lastImport != std::string::npos) insertAt = lastImport;
                src = src.substr(0, insertAt) + "import okay.math\n" + src.substr(insertAt);
            }
            changed = true;
            break;
        }
    }
    return src;
}

// ======== step 7: appends and okay.text names ========
namespace {
std::optional<std::string> BalancedArgs(const std::string& arg) {
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < arg.size(); ++i) {
        char c = arg[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') {
            if (--depth < 0) return std::nullopt;
        } else if (c == ',' && depth == 0) return std::nullopt;
    }
    std::string s = Strip(arg);
    if (depth == 0 && !quote && !s.empty()) return s;
    return std::nullopt;
}
bool HasTopColon(const std::string& e) {
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < e.size(); ++i) {
        char c = e[i];
        if (quote) {
            if (c == quote && (i == 0 || e[i - 1] != '\\')) quote = 0;
        } else if (c == '"' || c == '\'') quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (c == ':' && depth == 0) return true;
    }
    return false;
}
// "((?:[^"\\]|\\.)*)" as the whole text: the inside, or nothing.
std::optional<std::string> StringLiteral(const std::string& a) {
    if (a.size() < 2 || a.front() != '"') return std::nullopt;
    std::size_t i = 1;
    while (i < a.size() && a[i] != '"') {
        if (a[i] == '\\') {
            if (i + 1 >= a.size() || a[i + 1] == '\n') return std::nullopt;
            i += 2;
            continue;
        }
        ++i;
    }
    if (i != a.size() - 1) return std::nullopt;
    return a.substr(1, a.size() - 2);
}
std::size_t Utf8Len(unsigned char c) { return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1; }
std::optional<std::string> Piece(const std::string& method, const std::string& arg) {
    if (method == "Append") {
        if (auto inside = StringLiteral(arg)) {
            // braces doubled, but not those of a \u{..} escape
            const std::string& s = *inside;
            std::string out;
            std::size_t i = 0;
            while (i < s.size()) {
                if (StartsWith(s, i, "\\u{")) {
                    std::size_t j = i + 3;
                    while (j < s.size() && std::isxdigit((unsigned char)s[j])) ++j;
                    if (j > i + 3 && j < s.size() && s[j] == '}') {
                        out += s.substr(i, j + 1 - i);
                        i = j + 1;
                        continue;
                    }
                }
                if (s[i] == '{') out += "{{";
                else if (s[i] == '}') out += "}}";
                else out += s[i];
                ++i;
            }
            return out;
        }
    }
    if (method == "PushByte") {
        if (arg.empty() || !std::all_of(arg.begin(), arg.end(), IsDigit)) return std::nullopt;
        std::size_t nz = arg.find_first_not_of('0');
        if (nz != std::string::npos && arg.size() - nz > 6) return std::nullopt;
        int n = nz == std::string::npos ? 0 : std::atoi(arg.c_str() + nz);
        if (n == 10) return std::string("\\n");
        if (n == 9) return std::string("\\t");
        if (n < 32 || n > 126) return std::nullopt;
        char c = (char)n;
        if (c == '\\') return std::string("\\\\");
        if (c == '"') return std::string("\\\"");
        if (c == '{') return std::string("{{");
        if (c == '}') return std::string("}}");
        return std::string(1, c);
    }
    if (method == "Push") {
        if (arg.size() >= 3 && arg.front() == '\'' && arg.back() == '\'') {
            std::string ch = arg.substr(1, arg.size() - 2);
            if (!ch.empty() && Utf8Len((unsigned char)ch[0]) == ch.size() && ch != "\n" && ch != "\\" && ch != "'") {
                if (ch == "\"") return std::string("\\\"");
                if (ch == "{") return std::string("{{");
                if (ch == "}") return std::string("}}");
                return ch;
            }
        }
    }
    if (Contains(arg, "\n") || Contains(arg, "\"\"\"") || Contains(arg, "$\"") || HasTopColon(arg)) return std::nullopt;
    return "{" + arg + "}";
}
struct AppendLine {
    std::string indent, recv, method, arg;
};
std::optional<AppendLine> MatchAppend(const std::string& line) {
    static const std::regex re(R"(^([ \t]*)([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*)\.(Append|AppendU64|AppendI64|Push|PushByte)\((.*)\)[ \t]*$)");
    std::smatch m;
    if (!std::regex_match(line, m, re)) return std::nullopt;
    return AppendLine{m[1].str(), m[2].str(), m[3].str(), m[4].str()};
}
}  // namespace

std::string TextTools(const std::string& srcIn) {
    if (Contains(srcIn, T().keep) || Contains(srcIn, T().textRefused)) return srcIn;
    std::string src;
    for (std::size_t i = 0; i < srcIn.size();) {
        bool done = false;
        if (srcIn[i] == '.') {
            for (const std::string& name : T().textNames) {
                if (StartsWith(srcIn, i + 1, (name + "(").c_str())) {
                    src += "." + T().textRenames.at(name) + "(";
                    i += 1 + name.size() + 1;
                    done = true;
                    break;
                }
            }
        }
        if (!done) src += srcIn[i++];
    }
    std::vector<std::string> lines = SplitLines(src), out;
    std::size_t i = 0;
    while (i < lines.size()) {
        auto m = MatchAppend(lines[i]);
        std::vector<std::string> run;
        std::size_t j = i;
        while (j < lines.size()) {
            auto mj = MatchAppend(lines[j]);
            if (!mj || (!run.empty() && (mj->indent != m->indent || mj->recv != m->recv))) break;
            auto arg = BalancedArgs(mj->arg);
            std::optional<std::string> piece;
            if (arg) piece = Piece(mj->method, *arg);
            if (!piece) break;
            run.push_back(*piece);
            ++j;
        }
        bool surely = false;
        for (std::size_t k = i; k < j; ++k) {
            auto mk = MatchAppend(lines[k]);
            if (mk->method == "AppendU64" || mk->method == "AppendI64" || mk->method == "PushByte") surely = true;
            if (mk->method == "Append") {
                auto a = BalancedArgs(mk->arg);
                if (StringLiteral(a ? *a : "")) surely = true;
            }
        }
        if (run.size() >= 2 && surely) {
            std::string joined;
            for (auto& p : run) joined += p;
            out.push_back(m->indent + m->recv + ".Append($\"" + joined + "\")");
            i = j;
        } else {
            out.push_back(lines[i]);
            ++i;
        }
    }
    return JoinLines(out);
}

// ======== step 8: loops ========
namespace {
int ClosingBrace(const std::vector<std::string>& lines, std::size_t i, const std::string& indent) {
    for (std::size_t j = i + 1; j < lines.size(); ++j) {
        if (!Strip(lines[j]).empty() && !StartsWith(lines[j], 0, (indent + " ").c_str()) && lines[j] != indent + "}") return -1;
        if (lines[j] == indent + "}") return (int)j;
    }
    return -1;
}
bool Changes(const std::string& name, const std::string& body) {
    // (?<![\w.])name\s*(?:=(?!=)|+=|..) | (?:\+\+|--)\s*name\b | ref\s+name\b
    static const char* ops[] = {"+%=", "-%=", "*%=", "+=", "-=", "*=", "/=", "%=", "++", "--"};
    for (std::size_t at = 0; (at = FindName(body, name, at, false)) != std::string::npos; ++at) {
        std::size_t k = at + name.size();
        while (k < body.size() && IsSpace(body[k])) ++k;
        if (k < body.size() && body[k] == '=' && !(k + 1 < body.size() && body[k + 1] == '=')) return true;
        for (const char* op : ops)
            if (StartsWith(body, k, op)) return true;
    }
    const std::string e = Esc(name);
    return Search(body, R"((?:\+\+|--)\s*)" + e + R"(\b|ref\s+)" + e + R"(\b)");
}
// The words of the file: [A-Za-z_][A-Za-z0-9_]* found left to right.
std::set<std::string> Words(const std::string& s) {
    std::set<std::string> out;
    for (std::size_t i = 0; i < s.size();) {
        if (IsAsciiAlpha(s[i]) || s[i] == '_') {
            std::size_t j = i + 1;
            while (j < s.size() && (IsAlnumAscii(s[j]) || s[j] == '_')) ++j;
            out.insert(s.substr(i, j - i));
            i = j;
        } else {
            ++i;
        }
    }
    return out;
}
bool BoundRange(std::vector<std::string>& lines, std::size_t i, const std::smatch& b, const std::string& src) {
    const std::string indent = b[1].str(), ty = b[2].str(), idx = b[3].str(), bound = b[4].str();
    int end = ClosingBrace(lines, i, indent);
    if (end < 0) return false;
    const std::string body = JoinLines(lines, i + 1, (std::size_t)end);
    if (Changes(idx, body)) return false;
    if (!Contains(bound, ".")) {
        bool decl = Search(src, R"((?:^|[(,]\s*|\n\s*))" + Esc(ty) + R"(\s+)" + Esc(bound) + R"(\s*(?:=(?!=)|[,)]))");
        if (!decl || Changes(bound, body) || Search(src, R"(=>[^\n]*\b)" + Esc(bound) + R"(\b)")) return false;
    } else {
        if (ty != "unsigned long") return false;
        std::string coll = bound.substr(0, bound.rfind('.'));
        std::string last = coll.substr(coll.rfind('.') == std::string::npos ? 0 : coll.rfind('.') + 1);
        bool listBound = bound.size() >= 8 && bound.compare(bound.size() - 8, 8, "Length()") == 0;
        if (listBound) {
            if (!Search(src, R"(List<[^\n=]*>\s+)" + Esc(last) + R"(\b)")) return false;
            for (std::size_t at = 0; (at = FindName(body, coll, at, true)) != std::string::npos;) {
                std::size_t k = at + coll.size();
                std::string nxt = k < body.size() && body[k] != '\n' ? std::string(1, body[k]) : "";
                std::size_t w = k + nxt.size(), we = WordEnd(body, w);
                std::string word = body.substr(w, we - w);
                if (!(nxt == "[" || (nxt == "." && (word == "Get" || word == "At" || word == "Length")))) return false;
                at = std::max(we, at + 1);   // the next match after this one (as a regular expression's search goes on)
            }
            for (std::size_t at = 0; (at = FindName(body, coll, at, true)) != std::string::npos; ++at) {
                std::size_t k = at + coll.size();
                while (k < body.size() && IsSpace(body[k])) ++k;
                if (k < body.size() && body[k] == '=' && !(k + 1 < body.size() && body[k + 1] == '=')) return false;
            }
        } else if (!Search(src, R"(\w+\[\w*\]\s+)" + Esc(last) + R"(\b)")) {
            return false;
        }
    }
    lines[i] = indent + "for " + idx + " in 0.." + bound + " {";
    return true;
}
}  // namespace

std::string Loops(const std::string& src) {
    if (Contains(src, T().keep)) return src;
    static const std::regex loopHead(R"(^(\s*)for \((?:unsigned long|long|int|unsigned int) (\w+) = 0; \2 < ((?:this\.)?\w+(?:\.\w+)*)\.(Length\(\)|length); \2\+\+\) \{\s*$)");
    static const std::regex countHead(R"(^(\s*)for \(int (\w+) = 0; \2 < (\d+); \2\+\+\) \{\s*$)");
    static const std::regex boundHead(R"(^(\s*)for \(((?:unsigned )?(?:long|int)) (\w+) = 0; \3 < (\w+|(?:this\.)?\w+(?:\.\w+)*\.(?:Length\(\)|length)); \3\+\+\) \{\s*$)");
    static const std::regex assignAfter(R"(^(?:\.\w+|\[[^\]]*\])*\s*(?:=(?!=)|\+=|-=|\*=|/=|%=|&=|\|=|\^=|<<=|>>=|\+\+|--|\+%=|-%=|\*%=))");
    static const std::regex callAfter(R"(^(?:\.\w+)*\.\w+\s*\()");
    std::vector<std::string> lines = SplitLines(src);
    std::set<std::string> words = Words(src);
    std::size_t i = 0;
    while (i < lines.size()) {
        std::smatch m, c, b;
        bool isLoop = std::regex_match(lines[i], m, loopHead);
        bool isCount = !isLoop && std::regex_match(lines[i], c, countHead);
        if (!isLoop && !isCount) {
            if (std::regex_match(lines[i], b, boundHead)) BoundRange(lines, i, b, src);
            ++i;
            continue;
        }
        const std::smatch& h = isLoop ? m : c;
        const std::string indent = h[1].str();
        int end = ClosingBrace(lines, i, indent);
        if (end < 0) { ++i; continue; }
        const std::string body = JoinLines(lines, i + 1, (std::size_t)end);
        const std::string idx = h[2].str();
        if (isCount) {
            const std::string digits = c[3].str();
            std::size_t nz = digits.find_first_not_of('0');
            std::string n = nz == std::string::npos ? "0" : digits.substr(nz);
            bool small = n.size() < 10 || (n.size() == 10 && n < "2147483648");
            bool changed = Search(body, R"(\b)" + idx + R"(\s*(?:=(?!=)|\+=|-=|\*=|/=|%=|\+\+|--)|(?:\+\+|--)\s*)" + idx + R"(\b|ref\s+)" + idx + R"(\b)");
            if (small && !changed) lines[i] = indent + "for " + idx + " in 0.." + n + " {";
            ++i;
            continue;
        }
        const std::string coll = m[3].str();
        const std::regex use("(?:" + Esc(coll) + R"(\[)" + idx + R"(\]|)" + Esc(coll) + R"(\.Get\()" + idx + R"(\)))");
        bool ok = true, anyUse = false;
        for (auto it = std::sregex_iterator(body.begin(), body.end(), use); it != std::sregex_iterator(); ++it) {
            anyUse = true;
            std::size_t ue = (std::size_t)(it->position() + it->length());
            const std::string rest = body.substr(ue);
            std::string beforeU = RStrip(body.substr(0, (std::size_t)it->position()));
            if (std::regex_search(rest, assignAfter, std::regex_constants::match_continuous) ||
                std::regex_search(rest, callAfter, std::regex_constants::match_continuous) ||
                (beforeU.size() >= 3 && beforeU.compare(beforeU.size() - 3, 3, "ref") == 0))
                ok = false;
        }
        const std::string stripped = std::regex_replace(body, use, "");
        if (Search(stripped, R"(\b)" + idx + R"(\b)")) ok = false;
        std::string root = coll.substr(coll.rfind('.') == std::string::npos ? 0 : coll.rfind('.') + 1);
        if (FindName(stripped, coll, 0, true) != std::string::npos || Search(stripped, R"(\b)" + Esc(root) + R"(\b)")) ok = false;
        if (!anyUse) ok = false;
        if (!Search(src, R"((?:List<[^\n=]*>|\w+\[\w*\])\s+)" + Esc(root) + R"(\b)")) ok = false;
        if (Contains(body, "\"") && Search(body, R"(\$"[^"]*\{[^}]*)" + Esc(coll))) ok = false;
        if (!ok) {
            std::smatch bb;
            if (std::regex_match(lines[i], bb, boundHead)) BoundRange(lines, i, bb, src);
            ++i;
            continue;
        }
        std::string single = root.size() > 3 && root.back() == 's' ? root.substr(0, root.size() - 1) : "";
        std::string name = !single.empty() && !words.count(single) && single != idx ? single : "item";
        if (words.count(name)) { ++i; continue; }
        words.insert(name);
        lines[i] = indent + "foreach (" + name + " in " + coll + ") {";
        for (int k = (int)i + 1; k < end; ++k) lines[(std::size_t)k] = std::regex_replace(lines[(std::size_t)k], use, name);
        i = (std::size_t)end + 1;
    }
    return JoinLines(lines);
}

// ======== scenes ========
std::string Scene(const std::string& text, bool types, bool declarations) {
    static const std::string mark = "script \"okayscript\" \"";
    std::string out;
    std::size_t i = 0, from = 0;
    while (true) {
        std::size_t ms = text.find(mark, from);
        if (ms == std::string::npos) break;
        if (ms < i) { from = ms + 1; continue; }
        std::size_t me = ms + mark.size(), j = me;
        while (j < text.size() && text[j] != '"') j += text[j] == '\\' ? 2 : 1;
        j = std::min(j, text.size());
        std::string raw = text.substr(me, j - me);
        std::string src = Replace(Replace(raw, "\\\\", std::string(1, '\0')), "\\\"", "\"");
        std::string neu = types ? Types(src) : src;
        if (declarations) neu = Declarations(neu, 1);
        if (neu != src) neu = Replace(Replace(Replace(neu, "\\", "\\\\"), std::string(1, '\0'), "\\\\"), "\"", "\\\"");
        else neu = raw;
        out += text.substr(i, me - i) + neu;
        i = j;
        from = j;
    }
    out += text.substr(i);
    return out;
}

// ======== a whole file ========
namespace {
void OnePass(std::string& cur, FileKind kind, const Options& opt, Converted& c);
}
Converted Convert(const std::string& text, FileKind kind, const Options& opt) {
    // The steps run in the script's order; a later step can make work for an earlier one (a `f32 Clamp1(f32 v)` only
    // becomes a private copy step 5 knows once step 2 wrote it as a function), so the passes repeat until nothing
    // changes (the script's upgrade(), the same loop). Three passes are enough for every input seen; four is the limit.
    Converted c;
    std::string cur = text;
    for (int pass = 0; pass < 4; ++pass) {
        const std::string start = cur;
        OnePass(cur, kind, opt, c);
        if (cur == start) break;
    }
    std::vector<std::string> unique;
    for (const std::string& n : c.notes)
        if (std::find(unique.begin(), unique.end(), n) == unique.end()) unique.push_back(n);
    c.notes = unique;
    c.text = cur;
    return c;
}

namespace {
void OnePass(std::string& cur, FileKind kind, const Options& opt, Converted& c) {
    auto stage = [&](unsigned step, const std::string& next) {
        if (next != cur) c.steps |= step;
        cur = next;
    };
    stage(kModules, Modules(cur, kind));
    if (kind == FileKind::Code) {
        stage(kWrapping, Contains(cur, T().wrapRefused) ? cur : Wrapping(cur));
        stage(kMaths, Maths(cur, &c.notes));
    }
    if (!Contains(cur, T().keep)) {
        if (kind == FileKind::Scene) {
            std::string next = Scene(cur, true, true);
            if (next != cur) {
                if (Scene(cur, true, false) != cur) c.steps |= kTypes;
                if (Scene(cur, false, true) != cur) c.steps |= kDeclarations;
            }
            cur = next;
        } else {
            stage(kTypes, Types(cur));
            stage(kDeclarations, Declarations(cur, -1, false, opt.native));
        }
    }
    if (kind == FileKind::Code && (opt.native || IsModuleFile(cur))) {
        if (opt.appends) stage(kAppends, TextTools(cur));
        if (opt.loops) stage(kLoops, Loops(cur));
    }
}
}  // namespace

// ======== a project ========
namespace {
namespace fs = std::filesystem;

bool ValidUtf8(const std::string& s, std::string& why) {
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0) { why = "it holds a NUL byte (not a text file)"; return false; }
        std::size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!len || i + len > s.size()) { why = "it is not UTF-8 text"; return false; }
        for (std::size_t k = 1; k < len; ++k)
            if (((unsigned char)s[i + k] >> 6) != 2) { why = "it is not UTF-8 text"; return false; }
        i += len;
    }
    return true;
}
int LineOf(const std::string& s, std::size_t at) { return 1 + (int)std::count(s.begin(), s.begin() + (std::ptrdiff_t)std::min(at, s.size()), '\n'); }

// The structure every step relies on: comments and strings closed, brackets balanced. "" when the source is fine.
std::string Structure(const std::string& src) {
    std::size_t i = 0, n = src.size();
    std::vector<std::pair<char, std::size_t>> open;
    while (i < n) {
        char c = src[i];
        if (StartsWith(src, i, "//")) {
            std::size_t nl = src.find('\n', i);
            i = nl == std::string::npos ? n : nl;
        } else if (StartsWith(src, i, "/*")) {
            std::size_t e = src.find("*/", i + 2);
            if (e == std::string::npos) return "a /* comment that is never closed (line " + std::to_string(LineOf(src, i)) + ")";
            i = e + 2;
        } else if (StartsWith(src, i, "\"\"\"") || StartsWith(src, i, "$\"\"\"")) {
            std::size_t k = i + (c == '$' ? 4 : 3);
            std::size_t e = src.find("\"\"\"", k);
            if (e == std::string::npos) return "a \"\"\" string that is never closed (line " + std::to_string(LineOf(src, i)) + ")";
            i = e + 3;
        } else if (StartsWith(src, i, "@\"")) {
            std::size_t j = i + 2;
            bool closed = false;
            while (j < n) {
                if (src[j] == '"') {
                    if (j + 1 < n && src[j + 1] == '"') { j += 2; continue; }
                    closed = true;
                    ++j;
                    break;
                }
                ++j;
            }
            if (!closed) return "an @\" string that is never closed (line " + std::to_string(LineOf(src, i)) + ")";
            i = j;
        } else if (c == '"' || c == '\'' || (c == '$' && i + 1 < n && src[i + 1] == '"')) {
            std::size_t q = c == '$' ? i + 1 : i;
            char quote = src[q];
            std::size_t j = q + 1;
            int depth = 0;
            bool closed = false;
            while (j < n && src[j] != '\n') {
                if (src[j] == '\\') { j += 2; continue; }
                if (c == '$' && !depth && (StartsWith(src, j, "{{") || StartsWith(src, j, "}}"))) { j += 2; continue; }   // a brace as text
                if (c == '$' && src[j] == '{') ++depth;
                else if (c == '$' && src[j] == '}' && depth) --depth;
                else if (c == '$' && depth && src[j] == '"') {
                    ++j;
                    while (j < n && src[j] != '"' && src[j] != '\n') j += src[j] == '\\' ? 2 : 1;
                } else if (src[j] == quote && !depth) { closed = true; ++j; break; }
                ++j;
            }
            if (!closed) {
                if (quote == '\'') return "a ' that is never closed on its line (line " + std::to_string(LineOf(src, i)) + ")";
                return "a string that is never closed on its line (line " + std::to_string(LineOf(src, i)) + ")";
            }
            i = j;
        } else if (c == '(' || c == '[' || c == '{') {
            open.push_back({c, i});
            ++i;
        } else if (c == ')' || c == ']' || c == '}') {
            char want = c == ')' ? '(' : c == ']' ? '[' : '{';
            if (open.empty() || open.back().first != want)
                return std::string("a '") + c + "' with nothing to close (line " + std::to_string(LineOf(src, i)) + ")";
            open.pop_back();
            ++i;
        } else {
            ++i;
        }
    }
    if (!open.empty()) return std::string("a '") + open.back().first + "' that is never closed (line " + std::to_string(LineOf(src, open.back().second)) + ")";
    return "";
}

// The script VM's parser on a script file: "" when it reads it, else its message.
std::string VmParse(const std::string& src) {
    try {
        Program p;
        ParseSource(src, p);
        return "";
    } catch (const ScriptError& e) {
        return "line " + std::to_string(e.line) + ": " + e.what();
    } catch (const std::exception& e) {
        return e.what();
    }
}
bool OldFormError(const std::string& msg) {
    for (const std::string& c : T().declRefused)
        if (Contains(msg, c)) return true;
    for (const std::string& c : {T().modulesRefused, T().wrapRefused, T().mathsRefused, T().textRefused})
        if (!c.empty() && Contains(msg, c)) return true;
    return false;
}
// The scripts of a scene file (their source, escapes undone).
std::vector<std::string> SceneScripts(const std::string& text, std::string& problem) {
    static const std::string mark = "script \"okayscript\" \"";
    std::vector<std::string> out;
    std::size_t from = 0;
    while ((from = text.find(mark, from)) != std::string::npos) {
        std::size_t j = from + mark.size();
        while (j < text.size() && text[j] != '"') j += text[j] == '\\' ? 2 : 1;
        if (j >= text.size()) { problem = "a script whose quotes are never closed (line " + std::to_string(LineOf(text, from)) + ")"; return out; }
        std::string raw = text.substr(from + mark.size(), j - from - mark.size());
        out.push_back(Replace(Replace(raw, "\\\\", std::string(1, '\0')), "\\\"", "\""));
        for (char& ch : out.back()) if (ch == '\0') ch = '\\';
        from = j + 1;
    }
    return out;
}

// The changed lines of two texts: the longest common run of lines kept (the usual table method, on the part between
// the equal first and last lines; a part too big for the table is all "changed"). Each entry: '-' (a line of a, with
// its number) or '+' (a line of b).
struct DiffLine { char op; std::size_t line; std::string text; };
std::vector<DiffLine> DiffLines(const std::string& before, const std::string& after) {
    std::vector<std::string> a = SplitLines(before), b = SplitLines(after);
    std::size_t p = 0;
    while (p < a.size() && p < b.size() && a[p] == b[p]) ++p;
    std::size_t s = 0;
    while (s < a.size() - p && s < b.size() - p && a[a.size() - 1 - s] == b[b.size() - 1 - s]) ++s;
    const std::size_t n = a.size() - p - s, m = b.size() - p - s;
    std::vector<DiffLine> out;
    if (n * m > 4000000) {
        for (std::size_t k = 0; k < n; ++k) out.push_back({'-', p + k + 1, a[p + k]});
        for (std::size_t k = 0; k < m; ++k) out.push_back({'+', p + k + 1, b[p + k]});
        return out;
    }
    std::vector<std::vector<unsigned>> t(n + 1, std::vector<unsigned>(m + 1, 0));
    for (std::size_t x = n; x-- > 0;)
        for (std::size_t y = m; y-- > 0;)
            t[x][y] = a[p + x] == b[p + y] ? t[x + 1][y + 1] + 1 : std::max(t[x + 1][y], t[x][y + 1]);
    std::size_t x = 0, y = 0;
    while (x < n || y < m) {
        if (x < n && y < m && a[p + x] == b[p + y]) { ++x; ++y; }
        else if (x < n && (y == m || t[x + 1][y] >= t[x][y + 1])) { out.push_back({'-', p + x + 1, a[p + x]}); ++x; }
        else { out.push_back({'+', p + y + 1, b[p + y]}); ++y; }
    }
    return out;
}
std::size_t LinesChanged(const std::string& a, const std::string& b) {
    std::size_t minus = 0, plus = 0;
    for (const DiffLine& d : DiffLines(a, b)) (d.op == '-' ? minus : plus)++;
    return std::max(minus, plus);
}

// One file: the conversion and every check. `text` as read from disk.
FileResult Look(const std::string& rel, FileKind kind, const std::string& textIn, const Options& opt) {
    FileResult r;
    r.path = rel;
    r.kind = kind;
    std::string why;
    if (!ValidUtf8(textIn, why)) { r.state = FileResult::State::Refused; r.reason = why; return r; }
    std::string text = textIn;
    bool bom = StartsWith(text, 0, "\xEF\xBB\xBF");
    if (bom) text = text.substr(3);
    // "\r\n" files are converted as "\n" and written back with "\r\n"; a file with both kinds is refused.
    std::size_t crlf = 0, lf = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n') { if (i > 0 && text[i - 1] == '\r') ++crlf; else ++lf; }
    if (crlf && lf) { r.state = FileResult::State::Refused; r.reason = "it mixes \\r\\n and \\n line ends: save it with one kind first"; return r; }
    if (crlf) text = Replace(text, "\r\n", "\n");

    if (kind == FileKind::Scene) {
        std::string problem;
        std::vector<std::string> scripts = SceneScripts(text, problem);
        if (!problem.empty()) { r.state = FileResult::State::Refused; r.reason = problem; return r; }
        if (scripts.empty()) return r;   // no OkayScript in it: nothing to do
        if (!StartsWith(text, 0, "okayscene") && !StartsWith(text, 0, "okayprefab")) {
            r.state = FileResult::State::Refused;
            r.reason = "it holds OkayScript scripts but does not start with an `okayscene` line: not a scene file this tool knows";
            return r;
        }
        for (const std::string& s : scripts) {
            std::string p = Structure(s);
            if (!p.empty()) { r.state = FileResult::State::Refused; r.reason = "a script in it has " + p; return r; }
        }
    } else {
        std::string p = Structure(text);
        if (!p.empty()) { r.state = FileResult::State::Refused; r.reason = "the tool does not understand it: " + p; return r; }
    }

    Converted c = Convert(text, kind, opt);
    r.notes = c.notes;
    if (c.text == text) return r;
    // the same rules again change nothing (the upgrade settles in one run)
    Converted again = Convert(c.text, kind, opt);
    if (again.text != c.text) {
        r.state = FileResult::State::Refused;
        r.reason = "a second run of the rules would change it again (a bug of the tool: please report this file)";
        return r;
    }
    // check the result: its structure, and the script parser on script files
    std::vector<std::pair<std::string, std::string>> pairs;   // before, after (script sources)
    if (kind == FileKind::Scene) {
        std::string p1, p2;
        std::vector<std::string> a = SceneScripts(text, p1), b = SceneScripts(c.text, p2);
        if (a.size() != b.size() || !p2.empty()) {
            r.state = FileResult::State::Refused;
            r.reason = "the upgraded scene would not hold the same scripts (a bug of the tool: please report this file)";
            return r;
        }
        for (std::size_t k = 0; k < a.size(); ++k) pairs.push_back({a[k], b[k]});
    } else {
        std::string p = Structure(c.text);
        if (!p.empty()) {
            r.state = FileResult::State::Refused;
            r.reason = "the upgraded text would have " + p + " (a bug of the tool: please report this file)";
            return r;
        }
        if (!opt.native && !IsModuleFile(c.text)) pairs.push_back({text, c.text});
    }
    std::string checked = kind == FileKind::Code && pairs.empty() ? "a module file: brackets, strings and comments checked (the native compiler's `okayscript check` reads the rest)"
                                                                  : "the script parser reads the result";
    for (auto& pr : pairs) {
        if (pr.first == pr.second) continue;
        std::string e0 = VmParse(pr.first), e1 = VmParse(pr.second);
        if (e1.empty()) continue;
        if (e0.empty() || OldFormError(e1)) {
            r.state = FileResult::State::Refused;
            r.reason = "after the upgrade the script parser would not read it: " + e1;
            return r;
        }
        checked = "not read by the script parser before or after the upgrade (" + e1 + "): brackets, strings and comments checked";
    }
    r.state = FileResult::State::Changes;
    r.steps = c.steps;
    r.linesChanged = LinesChanged(text, c.text);
    r.reason = checked;
    std::string after = c.text;
    if (crlf) after = Replace(after, "\n", "\r\n");
    if (bom) after = "\xEF\xBB\xBF" + after;
    r.before = textIn;
    r.after = after;
    return r;
}

ModuleChecker& Checker() {
    static ModuleChecker c;
    return c;
}
std::string CanonKey(const fs::path& p) {
    std::error_code ec;
    fs::path c = fs::weakly_canonical(p, ec);
    return (ec ? fs::absolute(p, ec) : c).lexically_normal().generic_u8string();
}

bool ReadAll(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return (bool)f || f.eof();
}
bool WriteAll(const fs::path& p, const std::string& text) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(text.data(), (std::streamsize)text.size());
    f.close();
    return !f.fail();
}
std::string Stamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}
}  // namespace

void SetModuleChecker(ModuleChecker check) { Checker() = std::move(check); }

// ======== step 9: visibility (design note 73) ========
// The compiler finds the places (it notes each declaration a use needs made visible, instead of refusing it); this step
// only writes the word there. Written from the step's description in scripts/okayscript_migrate_types.py and checked
// against it on the same inputs (tests/scripts/test_okayscript_migrate_cmd.py).
namespace {
VisibilityLister& Lister() {
    static VisibilityLister l;
    return l;
}
int VisRank(const std::string& w) {
    const std::vector<std::string>& v = T().visWords;
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i] == w) return static_cast<int>(i);
    return -1;
}
}  // namespace

void SetVisibilityLister(VisibilityLister list) { Lister() = std::move(list); }

bool ParseVisibilityMark(const std::string& lineIn, VisibilityMark& out) {
    // file:line:col: word, read from the end (a Windows path has a ':' of its own)
    const std::string line = RStrip(lineIn);
    std::size_t sp = line.rfind(": ");
    if (sp == std::string::npos) return false;
    const std::string word = line.substr(sp + 2);
    if (word != "public" && word != "internal") return false;
    std::size_t c2 = line.rfind(':', sp - 1);
    if (c2 == std::string::npos || c2 == 0) return false;
    std::size_t c1 = line.rfind(':', c2 - 1);
    if (c1 == std::string::npos || c1 == 0) return false;
    auto number = [](const std::string& t, int& n) {
        if (t.empty() || t.size() > 9) return false;
        n = 0;
        for (char ch : t) {
            if (ch < '0' || ch > '9') return false;
            n = n * 10 + (ch - '0');
        }
        return n > 0;
    };
    VisibilityMark m;
    if (!number(line.substr(c1 + 1, c2 - c1 - 1), m.line) || !number(line.substr(c2 + 1, sp - c2 - 1), m.col)) return false;
    m.file = line.substr(0, c1);
    m.word = word;
    out = m;
    return true;
}

bool PutVisibility(std::string& text, int line, int col, const std::string& word) {
    if (line < 1 || col < 1 || VisRank(word) < 0) return false;
    std::size_t start = 0;
    for (int l = 1; l < line; ++l) {
        start = text.find('\n', start);
        if (start == std::string::npos) return false;
        ++start;
    }
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::size_t at = start + static_cast<std::size_t>(col - 1);
    if (at > end) return false;
    for (const std::string& w : T().visWords) {
        if (!NameAt(text, at, w, true)) continue;
        if (VisRank(w) >= VisRank(word)) return false;   // never narrower, and the same word is already there
        std::size_t after = at + w.size();
        while (after < end && (text[after] == ' ' || text[after] == '\t')) ++after;
        text.replace(at, after - at, word + " ");
        return true;
    }
    text.insert(at, word + " ");
    return true;
}

namespace {
// A file's text as the steps see it: no byte order mark, "\n" line ends; and back.
struct Plain {
    bool bom = false, crlf = false;
    std::string text;
};
Plain ToPlain(const std::string& in) {
    Plain p;
    p.text = in;
    if (StartsWith(p.text, 0, "\xEF\xBB\xBF")) { p.bom = true; p.text = p.text.substr(3); }
    if (Contains(p.text, "\r\n")) { p.crlf = true; p.text = Replace(p.text, "\r\n", "\n"); }
    return p;
}
std::string FromPlain(const Plain& p, const std::string& text) {
    std::string out = p.crlf ? Replace(text, "\n", "\r\n") : text;
    return p.bom ? "\xEF\xBB\xBF" + out : out;
}

// Step 9 on a project: each native file (a module file, or every .okay file with --native) is checked by the compiler
// with its list on, every file read as it will be after steps 1 to 8; the words go into the project's own files (the
// library's are inside the compiler and never edited here). One pass is enough: the compiler notes every place and goes
// on checking. The native compiler's check that follows reads the result.
void Visibility(ProjectResult& pr, const fs::path& root, const Options& opt) {
    std::map<std::string, FileResult*> byKey;   // the project's code files that are not refused
    std::map<FileResult*, std::string> now;     // their text after steps 1 to 8
    for (FileResult& f : pr.files) {
        if (f.kind != FileKind::Code || f.state == FileResult::State::Refused) continue;
        std::string text;
        if (f.state == FileResult::State::Changes) text = f.after;
        else if (!ReadAll(root / fs::u8path(f.path), text)) continue;
        byKey[CanonKey(root / fs::u8path(f.path))] = &f;
        now[&f] = text;
    }
    if (!Lister()) {   // said only when the project has a file for the native compiler
        for (auto& [f, text] : now)
            if (opt.native || IsModuleFile(ToPlain(text).text)) {
                pr.visibility = "this program has no native compiler, so members used outside their type were not made "
                                "`public` (run `okayscript migrate` from the okayscript that okayscript/native/build.sh builds)";
                break;
            }
        return;
    }
    const ReadText read = [&](const std::string& path, std::string& text) {
        auto it = byKey.find(CanonKey(fs::u8path(path)));
        if (it != byKey.end()) { text = ToPlain(now[it->second]).text; return true; }
        return ReadAll(fs::u8path(path), text);
    };
    std::map<FileResult*, std::map<std::pair<int, int>, std::string>> marks;
    for (auto& [f, text] : now) {
        const std::string plain = ToPlain(text).text;
        if (Contains(plain, T().keep) || !(opt.native || IsModuleFile(plain))) continue;
        const std::string abs = (root / fs::u8path(f->path)).u8string();
        for (const VisibilityMark& m : Lister()(abs, plain, read)) {
            if (StartsWith(m.file, 0, "okay/")) continue;   // the library's: not this project's to edit
            fs::path where = fs::u8path(m.file);
            if (where.is_relative()) where = fs::u8path(abs).parent_path() / where;
            auto it = byKey.find(CanonKey(where));
            if (it == byKey.end()) continue;   // a file outside the project
            if (Contains(ToPlain(now[it->second]).text, T().keep)) continue;
            // a project's file gets `public` (what a program shares; `internal` is the library's own word, as in the script)
            marks[it->second][{m.line, m.col}] = "public";
        }
    }
    for (auto& [f, at] : marks) {
        Plain p = ToPlain(now[f]);
        std::string text = p.text;
        bool changed = false;
        // right to left on a line, so an earlier column stays where it was
        for (auto it = at.rbegin(); it != at.rend(); ++it) changed = PutVisibility(text, it->first.first, it->first.second, it->second) || changed;
        if (!changed) continue;
        if (f->state == FileResult::State::Current) {
            if (!ReadAll(root / fs::u8path(f->path), f->before)) continue;
            f->state = FileResult::State::Changes;
            f->reason = "a module file: brackets, strings and comments checked (the native compiler's `okayscript check` reads the rest)";
        }
        f->after = FromPlain(p, text);
        f->steps |= kVisibility;
        f->linesChanged = LinesChanged(ToPlain(f->before).text, text);
    }
}
}  // namespace

ProjectResult ScanProject(const std::string& rootIn, const Options& opt) {
    ProjectResult pr;
    std::error_code ec;
    fs::path root = fs::absolute(fs::u8path(rootIn), ec);
    pr.root = root.u8string();
    if (ec || !fs::is_directory(root, ec)) { pr.error = "'" + rootIn + "' is not a folder this program can read"; return pr; }
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), endIt;
    if (ec) { pr.error = "can't read '" + rootIn + "': " + ec.message(); return pr; }
    for (; it != endIt; it.increment(ec)) {
        if (ec) { pr.error = "can't read a folder under '" + rootIn + "': " + ec.message(); return pr; }
        const fs::path& p = it->path();
        const std::string name = p.filename().u8string();
        if (it->is_directory(ec)) {
            if (!name.empty() && name[0] == '.') it.disable_recursion_pending();   // hidden folders, and this tool's backups
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = p.extension().u8string();
        FileKind kind;
        if (ext == ".okay") kind = FileKind::Code;
        else if (ext == ".okayscene" || ext == ".okayprefab") kind = FileKind::Scene;
        else continue;
        std::string rel = fs::relative(p, root, ec).generic_u8string();
        std::string text;
        if (!ReadAll(p, text)) {
            FileResult r;
            r.path = rel;
            r.kind = kind;
            r.state = FileResult::State::Refused;
            r.reason = "it can't be read";
            pr.files.push_back(r);
            continue;
        }
        pr.files.push_back(Look(rel, kind, text, opt));
    }
    std::sort(pr.files.begin(), pr.files.end(), [](const FileResult& a, const FileResult& b) { return a.path < b.path; });
    if (opt.visibility) Visibility(pr, root, opt);
    // The native compiler's check of the upgraded module files, when this program has the compiler: imports of the
    // project's own files read their upgraded text.
    if (Checker()) {
        std::map<std::string, const FileResult*> upgraded;
        for (const FileResult& f : pr.files)
            if (f.state == FileResult::State::Changes) upgraded[CanonKey(root / fs::u8path(f.path))] = &f;
        const ReadText readDisk = [](const std::string& path, std::string& text) { return ReadAll(fs::u8path(path), text); };
        const ReadText readAfter = [&](const std::string& path, std::string& text) {
            auto it = upgraded.find(CanonKey(fs::u8path(path)));
            if (it != upgraded.end()) { text = it->second->after; return true; }
            return ReadAll(fs::u8path(path), text);
        };
        for (FileResult& f : pr.files) {
            if (f.state != FileResult::State::Changes || f.kind != FileKind::Code) continue;
            if (!opt.native && !IsModuleFile(f.after.compare(0, 3, "\xEF\xBB\xBF") == 0 ? f.after.substr(3) : f.after)) continue;
            const std::string abs = (root / fs::u8path(f.path)).u8string();
            const ModuleCheck b = Checker()(abs, f.before, readDisk), a = Checker()(abs, f.after, readAfter);
            if (a.ok) { f.reason = "the native compiler checks the result"; continue; }
            const std::string where = a.code + " line " + std::to_string(a.line) + ": " + a.message;
            bool oldForm = false;
            for (const std::string& c : T().declRefused) oldForm = oldForm || a.code == c;
            for (const std::string& c : T().visRefused) oldForm = oldForm || a.code == c;
            for (const std::string& c : {T().modulesRefused, T().wrapRefused, T().mathsRefused, T().textRefused}) oldForm = oldForm || a.code == c;
            if (a.inThisFile && (b.ok || oldForm)) {
                f.state = FileResult::State::Refused;
                f.reason = "after the upgrade the native compiler would not accept it: " + where;
                f.before.clear();
                f.after.clear();
            } else {
                f.reason = "the native compiler does not accept it before or after the upgrade (" + where + "): brackets, strings and comments checked";
            }
        }
    }
    for (auto& f : pr.files) {
        ++pr.scanned;
        if (f.state == FileResult::State::Changes) ++pr.changes;
        if (f.state == FileResult::State::Refused) ++pr.refused;
    }
    return pr;
}

ApplyResult ApplyProject(const ProjectResult& scan, const std::string& backupIn, bool skipRefused) {
    ApplyResult ar;
    if (!scan.error.empty()) { ar.error = scan.error; return ar; }
    if (scan.refused && !skipRefused) {
        ar.error = std::to_string(scan.refused) + " file(s) were refused, so nothing was written (fix them, or run with --skip-refused to upgrade the others)";
        return ar;
    }
    if (!scan.changes) { ar.ok = true; return ar; }
    std::error_code ec;
    const fs::path root = fs::u8path(scan.root);
    fs::path backup = backupIn.empty() ? root / ".okayscript-backup" / Stamp() : fs::absolute(fs::u8path(backupIn), ec);
    for (int n = 2; backupIn.empty() && fs::exists(backup, ec); ++n) backup = root / ".okayscript-backup" / (Stamp() + "-" + std::to_string(n));
    ar.backupDir = backup.u8string();
    // 1. the backup: every file that will change, read again from disk and checked against the scan
    std::string manifest = "okayscript migrate backup\nproject " + scan.root + "\n"
                           "These are the files as they were before `okayscript migrate --apply`. To undo the upgrade, copy them back\n"
                           "over the project's files (the same relative paths).\n\n";
    for (const FileResult& f : scan.files) {
        if (f.state != FileResult::State::Changes) continue;
        const fs::path src = root / fs::u8path(f.path), dst = backup / fs::u8path(f.path);
        std::string now;
        if (!ReadAll(src, now) || now != f.before) {
            ar.error = f.path + " changed since it was looked at: nothing was written (run the command again)";
            return ar;
        }
        fs::create_directories(dst.parent_path(), ec);
        if (ec || !WriteAll(dst, now)) { ar.error = "can't write the backup copy " + dst.u8string() + ": nothing was written"; return ar; }
        std::string back;
        if (!ReadAll(dst, back) || back != now) { ar.error = "the backup copy " + dst.u8string() + " reads back different: nothing was written"; return ar; }
        manifest += f.path + "\n";
    }
    if (!WriteAll(backup / "MIGRATE.txt", manifest)) { ar.error = "can't write " + (backup / "MIGRATE.txt").u8string() + ": nothing was written"; return ar; }
    // 2. the files: each through a temporary file beside it; on a failure the ones already written are put back
    std::vector<const FileResult*> done;
    for (const FileResult& f : scan.files) {
        if (f.state != FileResult::State::Changes) continue;
        const fs::path dst = root / fs::u8path(f.path);
        fs::path tmp = dst;
        tmp += ".okaymigrate.tmp";
        bool ok = WriteAll(tmp, f.after);
        if (ok) {
            fs::rename(tmp, dst, ec);
            if (ec) {   // some systems do not replace an existing file by a rename
                fs::remove(dst, ec);
                fs::rename(tmp, dst, ec);
            }
            ok = !ec;
        }
        if (!ok) {
            fs::remove(tmp, ec);
            for (const FileResult* d : done) WriteAll(root / fs::u8path(d->path), d->before);
            WriteAll(dst, f.before);
            ar.error = "can't write " + f.path + ": every file written so far was put back (the backup is in " + ar.backupDir + ")";
            return ar;
        }
        done.push_back(&f);
        ++ar.written;
    }
    ar.ok = true;
    return ar;
}

std::string Report(const ProjectResult& scan, bool diff) {
    std::ostringstream o;
    if (!scan.error.empty()) { o << "okayscript migrate: " << scan.error << "\n"; return o.str(); }
    o << "OkayScript upgrade of " << scan.root << "\n";
    o << scan.scanned << " file(s) looked at (.okay, .okayscene, .okayprefab): " << scan.changes << " to upgrade, " << scan.refused
      << " refused, " << (scan.scanned - scan.changes - scan.refused) << " already current.\n";
    if (!scan.visibility.empty()) o << "note: " << scan.visibility << ".\n";
    for (const FileResult& f : scan.files) {
        if (f.state == FileResult::State::Current && f.notes.empty()) continue;
        if (f.state == FileResult::State::Changes) {
            o << "  upgrade  " << f.path << "  (" << f.linesChanged << " line(s): ";
            std::vector<std::string> names = StepNames(f.steps);
            for (std::size_t k = 0; k < names.size(); ++k) o << (k ? ", " : "") << names[k];
            o << ")\n           checked: " << f.reason << "\n";
        } else if (f.state == FileResult::State::Refused) {
            o << "  REFUSED  " << f.path << ": " << f.reason << "\n";
        } else {
            o << "  current  " << f.path << "\n";
        }
        for (const std::string& n : f.notes) o << "           note: " << n << "\n";
        if (diff && f.state == FileResult::State::Changes)
            for (const DiffLine& d : DiffLines(f.before, f.after)) o << "    " << d.line << " " << d.op << " " << d.text << "\n";
    }
    return o.str();
}

int RunCommand(const std::vector<std::string>& args, std::string& out, std::string& err) {
    static const char* usage =
        "usage: okayscript migrate <project folder> [--apply] [--check] [--diff] [--native] [--no-loops] [--no-appends]\n"
        "                          [--no-visibility] [--skip-refused] [--backup <folder>]\n"
        "       okayscript migrate --rules   print the rules (old name = new name)\n"
        "       okayscript migrate --convert <file> [--native]   print one file after the rules (no checks, nothing written)\n"
        "Upgrades the OkayScript in a project to today's syntax: .okay files and the scripts of .okayscene/.okayprefab\n"
        "files (type names, declarations, std. modules to okay., wrapping calls, okay.math's F32 names; in module files\n"
        "also runs of appends and index loops; in native files `public` before members used outside their type). Without\n"
        "--apply it only reports what it would change.\n"
        "  --apply         write the changes; first every file to change is copied to <folder>/.okayscript-backup/<time>/\n"
        "  --check         exit 1 when a file would change (for scripts and CI)\n"
        "  --diff          show the changed lines\n"
        "  --native        every .okay file is for the native compiler (also program files with no `module` line)\n"
        "  --no-loops, --no-appends   leave index loops / runs of appends as they are\n"
        "  --no-visibility leave members without a visibility word as they are (the word needs the native compiler)\n"
        "  --skip-refused  with --apply: upgrade the other files when some are refused (else nothing is written)\n"
        "  --backup <dir>  put the backup there instead\n"
        "A file the tool does not understand (not UTF-8, an unclosed string or bracket, a result the script parser would\n"
        "not read) is refused and left as it is. Running it again after --apply changes nothing.\n"
        "Exit codes: 0 done, 1 --check found files to upgrade, 3 files refused, 64 usage, 66 the folder can't be read,\n"
        "73 a file could not be written.\n";
    Options opt;
    bool apply = false, check = false, diff = false, skip = false;
    std::string folder, backup;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--help" || a == "-h") { out = usage; return 0; }
        if (a == "--rules") { out = BuiltInRulesText(); return 0; }
        if (a == "--convert") {   // one file's text after the rules, with no checks (for the tests against the script)
            if (i + 1 >= args.size()) { err = "okayscript migrate: --convert needs a file\n"; return 64; }
            const std::string file = args[i + 1];
            for (std::size_t k = i + 2; k < args.size(); ++k) {
                if (args[k] == "--native") opt.native = true;
                else if (args[k] == "--no-loops") opt.loops = false;
                else if (args[k] == "--no-appends") opt.appends = false;
            }
            std::string text;
            if (!ReadAll(fs::u8path(file), text)) { err = "okayscript migrate: can't read '" + file + "'\n"; return 66; }
            const std::string ext = fs::u8path(file).extension().u8string();
            out = Convert(text, ext == ".okayscene" || ext == ".okayprefab" ? FileKind::Scene : FileKind::Code, opt).text;
            return 0;
        }
        if (a == "--apply") apply = true;
        else if (a == "--check") check = true;
        else if (a == "--diff") diff = true;
        else if (a == "--native") opt.native = true;
        else if (a == "--no-loops") opt.loops = false;
        else if (a == "--no-appends") opt.appends = false;
        else if (a == "--no-visibility") opt.visibility = false;
        else if (a == "--skip-refused") skip = true;
        else if (a == "--backup") {
            if (i + 1 >= args.size()) { err = "okayscript migrate: --backup needs a folder\n" + std::string(usage); return 64; }
            backup = args[++i];
        } else if (!a.empty() && a[0] == '-') {
            err = "okayscript migrate: unknown option " + a + "\n" + usage;
            return 64;
        } else if (folder.empty()) folder = a;
        else { err = "okayscript migrate: one project folder only\n" + std::string(usage); return 64; }
    }
    if (folder.empty()) { err = std::string("okayscript migrate: which project folder?\n") + usage; return 64; }
    ProjectResult scan = ScanProject(folder, opt);
    if (!scan.error.empty()) { err = "okayscript migrate: " + scan.error + "\n"; return 66; }
    out = Report(scan, diff);
    if (!apply) {
        if (scan.changes) out += "Nothing was written (a dry run). Run again with --apply to upgrade these files; a backup is made first.\n";
        else if (scan.refused) out += "Nothing to upgrade in the other files. The refused files were left as they are.\n";
        else out += "Nothing to upgrade.\n";
        if (scan.refused) return 3;
        return check && scan.changes ? 1 : 0;
    }
    ApplyResult ar = ApplyProject(scan, backup, skip);
    if (!ar.ok) {
        err = "okayscript migrate: " + ar.error + "\n";
        return scan.refused && !skip ? 3 : 73;
    }
    if (ar.written) out += "Upgraded " + std::to_string(ar.written) + " file(s). The old files are in " + ar.backupDir + "\n";
    else out += "Nothing to upgrade: nothing was written.\n";
    return scan.refused ? 3 : 0;
}

}  // namespace migrate
}  // namespace okayscript
