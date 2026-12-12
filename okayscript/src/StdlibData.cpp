// The data-format modules of the script VM: `import okay.csv`, `okay.ini` and `okay.toml` in `okayscript script` give
// the native library's names and answers (okayscript/okay/csv.okay, ini.okay, toml.okay; LANGUAGE_COMPLETENESS U-16,
// L-92; design note 182). A document that breaks a rule throws the module's ReadError.Invalid case with the same line,
// column and reason as natively, so `F(x) catch v`, `catch (csv.ReadError e)` and `csv.Describe(e)` work as natively.
//
// Each reader follows its native module's rules step for step (those modules say what they were written from: RFC 4180
// for CSV, the module's own stated rules for INI, the TOML 1.0.0 specification and its ABNF grammar for TOML). A TOML
// document becomes the VM's own maps and lists: their keys come back sorted, where okay.dynamic keeps the order they
// were written in (the values are the same). Our own code; no code of another project.
#include "StdlibShared.hpp"
#include <cerrno>
#include <cstdlib>

namespace okayscript {
namespace libmod {
namespace {

// ---- ReadError.Invalid(line, [column,] reason) of csv, ini and toml --------------------------------------------------
V Invalid(const std::string& module, std::int64_t line, std::int64_t column, const std::string& reason) {
    V e = EnumCase("ReadError", "Invalid", 0);
    if (auto m = e.AsMap()) {
        (*m)["__module"] = V{module};
        (*m)["line"] = Long(line);
        if (column > 0) (*m)["column"] = Long(column);
        (*m)["reason"] = V{reason};
    }
    return e;
}
[[noreturn]] void ThrowInvalid(const std::string& module, std::int64_t line, std::int64_t column, const std::string& reason) {
    throw ThrownError<V>(Invalid(module, line, column, reason), 0);
}
// Describe(e): "line L, column C: reason" (ini: "line L: reason")
V Describe(Args& a) {
    auto m = a[0].AsMap();
    if (!m || !m->count("reason")) a.Fail("argument 1 must be a ReadError");
    std::string out = "line " + std::to_string(FieldInt(m, "line"));
    if (m->count("column")) out += ", column " + std::to_string(FieldInt(m, "column"));
    return V{out + ": " + (*m)["reason"].AsString()};
}
V TextList(const std::vector<std::string>& xs) {
    V out = V::MakeArray();
    for (const std::string& x : xs) out.AsArray()->push_back(V{x});
    return out;
}
bool Bom(const std::string& t) { return t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF; }

// ---- okay.csv --------------------------------------------------------------------------------------------------------
unsigned char Separator(Args& a, std::size_t i) {
    if (i >= a.Size()) return ',';
    const std::int64_t c = a[i].IsString() ? (a[i].AsString().empty() ? 0 : (unsigned char)a[i].AsString()[0]) : IntArg(a, i);
    if (c >= 128 || c == '"' || c == '\r' || c == '\n' || c < 0)
        throw PanicError("csv: the separator must be one ASCII character other than '\"', CR and LF", 0);
    return (unsigned char)c;
}
V CsvRead(const std::string& text, unsigned char sep) {
    V rows = V::MakeArray();
    const std::size_t n = text.size();
    std::size_t i = Bom(text) ? 3 : 0, lineStart = i;
    std::int64_t line = 1;
    auto col = [&](std::size_t at) { return (std::int64_t)(at - lineStart + 1); };
    while (i < n) {
        std::vector<std::string> row;
        for (;;) {
            std::string field;
            if (i < n && text[i] == '"') {
                const std::int64_t quoteLine = line, quoteColumn = col(i);
                ++i;
                bool closed = false;
                while (i < n) {
                    const char c = text[i];
                    if (c == '"') {
                        if (i + 1 < n && text[i + 1] == '"') { field += '"'; i += 2; continue; }
                        ++i;
                        closed = true;
                        break;
                    }
                    if (c == '\n') { ++line; lineStart = i + 1; }
                    field += c;
                    ++i;
                }
                if (!closed) ThrowInvalid("csv", quoteLine, quoteColumn, "a quoted field is not closed");
                if (i < n && (unsigned char)text[i] != sep && text[i] != '\r' && text[i] != '\n')
                    ThrowInvalid("csv", line, col(i), "text after a closing quote");
            } else {
                while (i < n && (unsigned char)text[i] != sep && text[i] != '\r' && text[i] != '\n') {
                    if (text[i] == '"') ThrowInvalid("csv", line, col(i), "a quote inside a field that does not start with one");
                    field += text[i++];
                }
            }
            row.push_back(field);
            if (i < n && (unsigned char)text[i] == sep) { ++i; continue; }
            break;
        }
        if (i < n && text[i] == '\r') ++i;
        if (i < n && text[i] == '\n') ++i;
        ++line;
        lineStart = i;
        rows.AsArray()->push_back(TextList(row));
    }
    return rows;
}
void CsvField(std::string& out, const std::string& field, unsigned char sep) {
    bool quote = false;
    for (char c : field) if ((unsigned char)c == sep || c == '"' || c == '\r' || c == '\n') quote = true;
    if (!quote) { out += field; return; }
    out += '"';
    for (char c : field) { if (c == '"') out += '"'; out += c; }
    out += '"';
}
void CsvRow(std::string& out, const ValueList& fields, unsigned char sep) {
    for (std::size_t k = 0; k < fields.size(); ++k) { if (k) out += (char)sep; CsvField(out, fields[k].AsString(), sep); }
    out += "\r\n";
}

void InstallCsv(Interpreter& in) {
    ModuleBuilder m{in, "csv"};
    m.Fn("Read", [](Args& a) { return CsvRead(a.String(0), Separator(a, 1)); }, Arity::Between(1, 2));
    m.Fn("Write", [](Args& a) {
        const unsigned char sep = Separator(a, 1);
        std::string out;
        for (const V& row : *a.List(0)) {
            auto fields = row.AsArray();
            if (!fields) a.Fail("argument 1 must be a list of lists of text");
            CsvRow(out, *fields, sep);
        }
        return V{out};
    }, Arity::Between(1, 2));
    m.Fn("AppendField", [](Args& a) {
        std::string out = RefIn(a, 0).AsString();
        CsvField(out, a.String(1), Separator(a, 2));
        return RefReturn(a, V{}, {{0, V{out}}});
    }, Arity::Between(2, 3));
    m.Fn("AppendRow", [](Args& a) {
        std::string out = RefIn(a, 0).AsString();
        CsvRow(out, *a.List(1), Separator(a, 2));
        return RefReturn(a, V{}, {{0, V{out}}});
    }, Arity::Between(2, 3));
    m.Fn("Describe", Describe, Arity::Exactly(1));
}

// ---- okay.ini --------------------------------------------------------------------------------------------------------
// An Ini object: "sections", a list of maps {name, keys: list of text, values: list of text}, in the order they came.
constexpr const char* kIni = "okay.ini.Ini";
V NewIni() {
    V o = Object(kIni);
    (*o.AsMap())["sections"] = V::MakeArray();
    return o;
}
ValueList& Sections(const Value::MapRef& ini) { return *(*ini)["sections"].AsArray(); }
std::int64_t FindSection(const Value::MapRef& ini, const std::string& name) {
    ValueList& xs = Sections(ini);
    for (std::size_t k = 0; k < xs.size(); ++k) if ((*xs[k].AsMap())["name"].AsString() == name) return (std::int64_t)k;
    return -1;
}
Value::MapRef SectionAt(const Value::MapRef& ini, const std::string& name) {
    const std::int64_t k = FindSection(ini, name);
    if (k >= 0) return Sections(ini)[(std::size_t)k].AsMap();
    V s = V::MakeMap();
    (*s.AsMap())["name"] = V{name};
    (*s.AsMap())["keys"] = V::MakeArray();
    (*s.AsMap())["values"] = V::MakeArray();
    Sections(ini).push_back(s);
    return s.AsMap();
}
std::int64_t FindKey(const Value::MapRef& section, const std::string& key) {
    ValueList& ks = *(*section)["keys"].AsArray();
    for (std::size_t k = 0; k < ks.size(); ++k) if (ks[k].AsString() == key) return (std::int64_t)k;
    return -1;
}
void IniSet(const Value::MapRef& ini, const std::string& section, const std::string& key, const std::string& value) {
    Value::MapRef s = SectionAt(ini, section);
    const std::int64_t k = FindKey(s, key);
    if (k >= 0) { (*(*s)["values"].AsArray())[(std::size_t)k] = V{value}; return; }
    (*s)["keys"].AsArray()->push_back(V{key});
    (*s)["values"].AsArray()->push_back(V{value});
}
bool Blank(char c) { return c == ' ' || c == '\t'; }
std::string Trim(const std::string& s) {   // dup-allow: okay.ini's own rule (spaces and tabs only); okayscript_lang may not use the engine's okay::str
    std::size_t a = 0, b = s.size();
    while (a < b && Blank(s[a])) ++a;
    while (b > a && Blank(s[b - 1])) --b;
    return s.substr(a, b - a);
}
V IniRead(const std::string& text) {
    V ini = NewIni();
    std::string section;
    const std::size_t n = text.size();
    std::size_t i = Bom(text) ? 3 : 0;
    std::int64_t line = 0;
    while (i < n) {
        ++line;
        std::size_t end = i;
        while (end < n && text[end] != '\n') ++end;
        std::size_t stop = end;
        if (stop > i && text[stop - 1] == '\r') --stop;
        const std::string l = Trim(text.substr(i, stop - i));
        i = end + 1;
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') {
            if (l.back() != ']') ThrowInvalid("ini", line, 0, "a section header without its closing ']'");
            section = Trim(l.substr(1, l.size() - 2));
            SectionAt(ini.AsMap(), section);
            continue;
        }
        const std::size_t eq = l.find('=');
        if (eq == std::string::npos) ThrowInvalid("ini", line, 0, "neither a section header, a comment nor key = value");
        const std::string key = Trim(l.substr(0, eq));
        if (key.empty()) ThrowInvalid("ini", line, 0, "a value without a key");
        const std::string raw = Trim(l.substr(eq + 1));
        std::string value;
        if (!raw.empty() && raw[0] == '"') {
            std::size_t k = 1;
            bool closed = false;
            while (k < raw.size()) {
                const char c = raw[k];
                if (c == '"') { closed = true; ++k; break; }
                if (c == '\\' && k + 1 < raw.size()) {
                    const char d = raw[k + 1];
                    if (d == 'n') value += '\n';
                    else if (d == 'r') value += '\r';
                    else if (d == '"' || d == '\\') value += d;
                    else ThrowInvalid("ini", line, 0, "an unknown escape in a quoted value (only \\\" \\\\ \\n \\r)");
                    k += 2;
                    continue;
                }
                value += c;
                ++k;
            }
            if (!closed) ThrowInvalid("ini", line, 0, "a quoted value is not closed");
            if (k != raw.size()) ThrowInvalid("ini", line, 0, "text after a quoted value");
        } else {
            value = raw;
        }
        IniSet(ini.AsMap(), section, key, value);
    }
    return ini;
}
bool IniNeedsQuotes(const std::string& v) {
    if (v.empty()) return false;
    if (Blank(v[0]) || Blank(v.back()) || v[0] == '"' || v[0] == ';' || v[0] == '#') return true;
    return v.find('\n') != std::string::npos || v.find('\r') != std::string::npos;
}
std::string IniWrite(const Value::MapRef& ini) {
    std::string out;
    ValueList& xs = Sections(ini);
    for (std::size_t k = 0; k < xs.size(); ++k) {
        auto s = xs[k].AsMap();
        const std::string name = (*s)["name"].AsString();
        if (!name.empty() || k > 0) {
            if (!out.empty()) out += "\n";
            out += "[" + name + "]\n";
        }
        ValueList& ks = *(*s)["keys"].AsArray();
        ValueList& vs = *(*s)["values"].AsArray();
        for (std::size_t e = 0; e < ks.size(); ++e) {
            const std::string v = vs[e].AsString();
            out += ks[e].AsString() + (v.empty() ? " =" : " = ");
            if (!IniNeedsQuotes(v)) out += v;
            else {
                out += '"';
                for (char c : v) {
                    if (c == '"' || c == '\\') { out += '\\'; out += c; }
                    else if (c == '\n') out += "\\n";
                    else if (c == '\r') out += "\\r";
                    else out += c;
                }
                out += '"';
            }
            out += "\n";
        }
    }
    return out;
}

void InstallIni(Interpreter& in) {
    ModuleBuilder m{in, "ini"};
    m.Fn("Read", [](Args& a) { return IniRead(a.String(0)); }, Arity::Exactly(1));
    m.Fn("Ini", [](Args&) { return NewIni(); }, Arity::Exactly(0));
    m.Fn("Describe", Describe, Arity::Exactly(1));
    const std::string T = kIni;
    m.Method(T, "Set", [](Args& a) { IniSet(Self(a, kIni), a.String(1), a.String(2), a.String(3)); return V{}; }, Arity::Exactly(4));
    m.Method(T, "Has", [](Args& a) {
        auto ini = Self(a, kIni);
        const std::int64_t s = FindSection(ini, a.String(1));
        return V{s >= 0 && FindKey(Sections(ini)[(std::size_t)s].AsMap(), a.String(2)) >= 0};
    }, Arity::Exactly(3));
    m.Method(T, "Get", [](Args& a) {
        auto ini = Self(a, kIni);
        const std::int64_t s = FindSection(ini, a.String(1));
        if (s >= 0) {
            auto sec = Sections(ini)[(std::size_t)s].AsMap();
            const std::int64_t k = FindKey(sec, a.String(2));
            if (k >= 0) return (*(*sec)["values"].AsArray())[(std::size_t)k];
        }
        return V{a.Size() > 3 ? a.String(3) : std::string()};
    }, Arity::Between(3, 4));
    m.Method(T, "Remove", [](Args& a) {
        auto ini = Self(a, kIni);
        const std::int64_t s = FindSection(ini, a.String(1));
        if (s < 0) return V{false};
        auto sec = Sections(ini)[(std::size_t)s].AsMap();
        const std::int64_t k = FindKey(sec, a.String(2));
        if (k < 0) return V{false};
        (*sec)["keys"].AsArray()->erase((*sec)["keys"].AsArray()->begin() + k);
        (*sec)["values"].AsArray()->erase((*sec)["values"].AsArray()->begin() + k);
        return V{true};
    }, Arity::Exactly(3));
    m.Method(T, "Sections", [](Args& a) {
        V out = V::MakeArray();
        for (const V& s : Sections(Self(a, kIni))) out.AsArray()->push_back((*s.AsMap())["name"]);
        return out;
    }, Arity::Exactly(1));
    m.Method(T, "Keys", [](Args& a) {
        auto ini = Self(a, kIni);
        V out = V::MakeArray();
        const std::int64_t s = FindSection(ini, a.String(1));
        if (s >= 0) *out.AsArray() = *(*Sections(ini)[(std::size_t)s].AsMap())["keys"].AsArray();
        return out;
    }, Arity::Exactly(2));
    m.Method(T, "Write", [](Args& a) { return V{IniWrite(Self(a, kIni))}; }, Arity::Exactly(1));
}

// ---- okay.toml (toml.okay's reader, rule for rule) -------------------------------------------------------------------
enum TomlKind { kNone = 0, kHeaderTable = 1, kImplicitTable, kDottedTable, kInlineTable, kTableArray, kStaticArray, kValue };
struct Toml {
    const std::string& s;
    std::size_t i = 0;
    std::int64_t line = 1;
    std::size_t lineStart = 0;
    std::map<std::string, int> kinds;            // encoded path -> what it holds
    std::map<std::string, std::int64_t> counts;  // encoded path of an array of tables -> its tables

    explicit Toml(const std::string& text) : s(text) {}
    [[noreturn]] void Fail(const std::string& reason) const {
        ThrowInvalid("toml", line, (std::int64_t)(i - lineStart + 1), reason);
    }
    int At(std::size_t k) const { return i + k < s.size() ? (unsigned char)s[i + k] : -1; }
    static bool Digit(int c) { return c >= '0' && c <= '9'; }
    static bool Hex(int c) { return Digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
    static bool Bare(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || Digit(c) || c == '_' || c == '-'; }
    static bool Control(int c) { return (c >= 0 && c <= 8) || (c >= 10 && c <= 31) || c == 127; }
    void SkipSpace() { while (At(0) == ' ' || At(0) == '\t') ++i; }
    bool TakeNewline() {
        int c = At(0);
        if (c == '\r') {
            if (At(1) != '\n') Fail("a CR must be followed by LF");
            ++i;
            c = '\n';
        }
        if (c != '\n') return false;
        ++i;
        ++line;
        lineStart = i;
        return true;
    }
    void SkipComment() {
        if (At(0) != '#') return;
        while (i < s.size()) {
            const int c = At(0);
            if (c == '\n' || c == '\r') return;
            if (Control(c)) Fail("a control character in a comment");
            ++i;
        }
    }
    void EndOfLine() {
        SkipSpace();
        SkipComment();
        if (i >= s.size()) return;
        if (!TakeNewline()) Fail("expected the end of the line");
    }
    void SkipBlank() { for (;;) { SkipSpace(); SkipComment(); if (!TakeNewline()) return; } }
    std::uint32_t HexValue(int n) {
        std::uint32_t v = 0;
        for (int k = 0; k < n; ++k) {
            const int c = At(0);
            if (!Hex(c)) Fail("a \\u escape needs 4 hex digits and \\U 8");
            v = (v << 4) | (std::uint32_t)detail::HexDigit((char)c);
            ++i;
        }
        return v;
    }
    void Escape(std::string& out) {
        const int c = At(0);
        ++i;
        if (c == 'b') out += '\b';
        else if (c == 't') out += '\t';
        else if (c == 'n') out += '\n';
        else if (c == 'f') out += '\f';
        else if (c == 'r') out += '\r';
        else if (c == '"' || c == '\\') out += (char)c;
        else if (c == 'u' || c == 'U') {
            const std::uint32_t cp = HexValue(c == 'u' ? 4 : 8);
            if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                Fail("an escape names no Unicode scalar value (a surrogate, or above U+10FFFF)");
            out += detail::Utf8Encode(cp);
        } else {
            --i;
            Fail("an unknown escape");
        }
    }
    std::string ReadString(bool inKey) {
        const int q = At(0);
        const bool basic = q == '"';
        std::string out;
        if (At(1) == q && At(2) == q) {
            if (inKey) Fail("a key cannot be a multi-line string");
            i += 3;
            TakeNewline();
            for (;;) {
                if (i >= s.size()) Fail("a multi-line string is not closed");
                const int c = At(0);
                if (c == q && At(1) == q && At(2) == q) {
                    std::size_t run = 3;
                    while (At(run) == q) ++run;
                    if (run > 5) Fail("too many quotes at the end of a multi-line string");
                    out.append(run - 3, (char)q);
                    i += run;
                    return out;
                }
                if (c == '\n' || c == '\r') { TakeNewline(); out += '\n'; continue; }
                if (basic && c == '\\') {
                    std::size_t k = 1;
                    while (At(k) == ' ' || At(k) == '\t') ++k;
                    const int after = At(k);
                    if (after == '\n' || after == '\r') {
                        i += k;
                        for (;;) { SkipSpace(); if (!TakeNewline()) break; }
                        continue;
                    }
                    ++i;
                    Escape(out);
                    continue;
                }
                if (Control(c)) Fail("a control character in a string");
                out += (char)c;
                ++i;
            }
        }
        ++i;
        for (;;) {
            const int c = At(0);
            if (c < 0 || c == '\n' || c == '\r') Fail("a string is not closed on its line");
            ++i;
            if (c == q) return out;
            if (basic && c == '\\') { Escape(out); continue; }
            if (Control(c)) { --i; Fail("a control character in a string"); }
            out += (char)c;
        }
    }
    std::vector<std::string> ReadKey() {
        std::vector<std::string> keys;
        for (;;) {
            SkipSpace();
            const int c = At(0);
            if (c == '"' || c == '\'') keys.push_back(ReadString(true));
            else {
                const std::size_t start = i;
                while (Bare(At(0))) ++i;
                if (i == start) Fail("expected a key");
                keys.push_back(s.substr(start, i - start));
            }
            SkipSpace();
            if (At(0) != '.') return keys;
            ++i;
        }
    }
    static void AddKey(std::string& enc, const std::string& key) { enc += std::to_string(key.size()) + ":" + key; }
    int KindOf(const std::string& enc) const { auto it = kinds.find(enc); return it == kinds.end() ? 0 : it->second; }
    // The table `path` names below `node` (a list on the way: its last table)
    static V Walk(V node, const std::vector<std::string>& path, std::size_t at) {
        for (; at < path.size(); ++at) {
            auto m = node.AsMap();
            V& next = (*m)[path[at]];
            if (!next.IsMap() && !next.IsArray()) next = V::MakeMap();
            node = next;
            if (auto xs = node.AsArray()) node = xs->back();
        }
        return node;
    }
    void Assign(V root, const std::vector<std::string>& base, const std::string& baseEnc, const std::vector<std::string>& keys,
                const V& value, int kind, std::int64_t ln, std::int64_t column) {
        std::string enc = baseEnc;
        std::vector<std::string> path = base;
        const std::size_t n = keys.size();
        for (std::size_t k = 0; k < n; ++k) {
            AddKey(enc, keys[k]);
            const int st = KindOf(enc);
            if (k + 1 < n) {
                if (st == 0) kinds[enc] = kDottedTable;
                else if (st == kInlineTable || st == kStaticArray)
                    ThrowInvalid("toml", ln, column, "an inline table or an array written as a value cannot be added to");
                else if (st == kHeaderTable || st == kImplicitTable || st == kTableArray)
                    ThrowInvalid("toml", ln, column, "dotted keys cannot add to a table that a [header] made");
                else if (st == kValue) ThrowInvalid("toml", ln, column, "a dotted key goes through a value that is not a table");
                path.push_back(keys[k]);
            } else {
                if (st != 0) ThrowInvalid("toml", ln, column, "the key is defined twice");
                kinds[enc] = kind;
            }
        }
        (*Walk(root, path, 0).AsMap())[keys[n - 1]] = value;
    }
    std::string Header(V root, const std::vector<std::string>& keys, bool array, std::int64_t ln, std::int64_t column) {
        std::string enc;
        const std::size_t n = keys.size();
        for (std::size_t k = 0; k < n; ++k) {
            AddKey(enc, keys[k]);
            const int st = KindOf(enc);
            if (st == kInlineTable || st == kStaticArray)
                ThrowInvalid("toml", ln, column, "an inline table or an array written as a value cannot be added to");
            if (st == kValue) ThrowInvalid("toml", ln, column, "a [header] names a key that holds a value, not a table");
            if (k + 1 < n) {
                if (st == 0) kinds[enc] = kImplicitTable;
                else if (st == kTableArray) enc += "#" + std::to_string(counts[enc] - 1);
                continue;
            }
            std::vector<std::string> parent(keys.begin(), keys.end() - 1);
            const std::string last = keys.back();
            if (array) {
                if (st != 0 && st != kTableArray) ThrowInvalid("toml", ln, column, "[[array]] names a table, not an array of tables");
                if (st == 0) {
                    kinds[enc] = kTableArray;
                    counts[enc] = 0;
                    (*Walk(root, parent, 0).AsMap())[last] = V::MakeArray();
                }
                const std::int64_t count = ++counts[enc];
                (*Walk(root, parent, 0).AsMap())[last].AsArray()->push_back(V::MakeMap());
                return enc + "#" + std::to_string(count - 1);
            }
            if (st == kHeaderTable) ThrowInvalid("toml", ln, column, "the table is defined twice");
            if (st == kDottedTable) ThrowInvalid("toml", ln, column, "the table was made by dotted keys; a [header] cannot define it again");
            if (st == kTableArray) ThrowInvalid("toml", ln, column, "[table] names an array of tables");
            kinds[enc] = kHeaderTable;
            if (st == 0) (*Walk(root, parent, 0).AsMap())[last] = V::MakeMap();
        }
        return enc;
    }
    static bool DigitOf(int c, int base) { return base == 16 ? Hex(c) : c >= '0' && c < '0' + base; }
    static bool Digits(const std::string& t, std::size_t from, std::size_t to, int base, std::string& out) {
        if (from >= to) return false;
        for (std::size_t k = from; k < to; ++k) {
            const int c = (unsigned char)t[k];
            if (c == '_') {
                if (k == from || k + 1 == to || !DigitOf((unsigned char)t[k - 1], base) || !DigitOf((unsigned char)t[k + 1], base)) return false;
                continue;
            }
            if (!DigitOf(c, base)) return false;
            out += (char)c;
        }
        return true;
    }
    static int Two(const std::string& t, std::size_t k) {
        if (k + 2 > t.size() || !Digit((unsigned char)t[k]) || !Digit((unsigned char)t[k + 1])) return -1;
        return (t[k] - '0') * 10 + (t[k + 1] - '0');
    }
    static bool IsDate(const std::string& t, std::size_t k) {
        if (k + 10 > t.size() || Two(t, k) < 0 || Two(t, k + 2) < 0 || t[k + 4] != '-' || t[k + 7] != '-') return false;
        const std::int64_t year = Two(t, k) * 100 + Two(t, k + 2);
        const int month = Two(t, k + 5), day = Two(t, k + 8);
        if (month < 1 || month > 12 || day < 1) return false;
        const int days = month == 2 ? (((year % 4 == 0 && year % 100 != 0) || year % 400 == 0) ? 29 : 28)
                                    : (month == 4 || month == 6 || month == 9 || month == 11) ? 30 : 31;
        return day <= days;
    }
    static std::size_t TimeLength(const std::string& t, std::size_t k) {
        if (k + 8 > t.size() || t[k + 2] != ':' || t[k + 5] != ':') return 0;
        const int h = Two(t, k), m = Two(t, k + 3), sec = Two(t, k + 6);
        if (h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60) return 0;
        std::size_t n = 8;
        if (k + n < t.size() && t[k + n] == '.') {
            std::size_t f = n + 1;
            while (k + f < t.size() && Digit((unsigned char)t[k + f])) ++f;
            if (f == n + 1) return 0;
            n = f;
        }
        return n;
    }
    static bool IsDateTime(const std::string& t) {
        if (IsDate(t, 0)) {
            if (t.size() == 10) return true;
            if (t.size() < 11 || !(t[10] == 'T' || t[10] == 't' || t[10] == ' ')) return false;
            const std::size_t n = TimeLength(t, 11);
            if (n == 0) return false;
            const std::size_t rest = 11 + n;
            if (rest == t.size()) return true;
            if (rest + 1 == t.size() && (t[rest] == 'Z' || t[rest] == 'z')) return true;
            if (rest + 6 != t.size() || !(t[rest] == '+' || t[rest] == '-') || t[rest + 3] != ':') return false;
            const int oh = Two(t, rest + 1), om = Two(t, rest + 4);
            return oh >= 0 && oh <= 23 && om >= 0 && om <= 59;
        }
        return !t.empty() && TimeLength(t, 0) == t.size();
    }
    std::int64_t ReadInteger(const std::string& t) {
        std::string digits;
        if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'o' || t[1] == 'b')) {
            const int base = t[1] == 'x' ? 16 : t[1] == 'o' ? 8 : 2;
            if (!Digits(t, 2, t.size(), base, digits))
                Fail("an integer has a digit its base does not have, or an underscore not between two digits");
            U64 v = 0;
            for (char d : digits) {
                const U64 digit = (U64)detail::HexDigit(d);
                if (v > (9223372036854775807ull - digit) / (U64)base) Fail("an integer is out of a long's range");
                v = v * (U64)base + digit;
            }
            return (std::int64_t)v;
        }
        const std::size_t start = !t.empty() && (t[0] == '+' || t[0] == '-') ? 1 : 0;
        std::string unsignedDigits;
        if (!Digits(t, start, t.size(), 10, unsignedDigits))
            Fail("not a number: an integer is digits, with underscores only between two of them");
        if (unsignedDigits.size() > 1 && unsignedDigits[0] == '0')
            Fail("an integer cannot start with 0 (write 0x, 0o or 0b for another base)");
        const bool negative = start == 1 && t[0] == '-';
        const U64 limit = negative ? 9223372036854775808ull : 9223372036854775807ull;
        U64 v = 0;
        for (char d : unsignedDigits) {
            const U64 x = (U64)(d - '0');
            if (v > (limit - x) / 10) Fail("an integer is out of a long's range");
            v = v * 10 + x;
        }
        return negative ? (std::int64_t)(0 - v) : (std::int64_t)v;
    }
    double ReadFloat(const std::string& t) {
        const std::size_t start = !t.empty() && (t[0] == '+' || t[0] == '-') ? 1 : 0;
        const std::string body = t.substr(start);
        if (body == "inf" || body == "nan") {
            const double v = body == "inf" ? HUGE_VAL : std::nan("");
            return start == 1 && t[0] == '-' ? -v : v;
        }
        const std::size_t n = t.size();
        std::size_t point = n, exp = n;
        for (std::size_t k = start; k < n; ++k) {
            if (t[k] == '.' && point == n && exp == n) point = k;
            else if ((t[k] == 'e' || t[k] == 'E') && exp == n) exp = k;
        }
        std::string clean = start == 1 ? std::string(1, t[0]) : std::string();
        std::string intPart;
        const std::size_t intEnd = point < exp ? point : exp;
        if (!Digits(t, start, intEnd, 10, intPart) || (intPart.size() > 1 && intPart[0] == '0'))
            Fail("not a number: a float needs digits before its point or exponent, and no leading zero");
        clean += intPart;
        if (point < exp) {
            clean += '.';
            if (!Digits(t, point + 1, exp, 10, clean)) Fail("not a number: a float's point needs digits after it");
        }
        if (exp < n) {
            clean += 'e';
            std::size_t e0 = exp + 1;
            if (e0 < n && (t[e0] == '+' || t[e0] == '-')) clean += t[e0++];
            if (!Digits(t, e0, n, 10, clean)) Fail("not a number: an exponent needs digits");
        }
        errno = 0;
        char* end = nullptr;
        const double v = std::strtod(clean.c_str(), &end);   // correctly rounded, as okay.text's ParseF64Status
        if (end != clean.c_str() + clean.size()) Fail("not a number");
        if (errno == ERANGE && std::isinf(v)) Fail("a float too large for a double");
        return v;
    }
    V ReadScalar(int& kind) {
        const std::size_t start = i;
        for (;;) {
            const int c = At(0);
            if (Bare(c) || c == '+' || c == '.' || c == ':') { ++i; continue; }
            if (c == ' ' && i - start == 10 && IsDate(s, start) && Two(s, i + 1) >= 0 && At(3) == ':') { ++i; continue; }
            break;
        }
        const std::string t = s.substr(start, i - start);
        kind = kValue;
        const std::size_t saved = i;
        i = start;
        if (t == "true" || t == "false") { i = saved; return V{t == "true"}; }
        if (t.size() >= 8 && (IsDate(t, 0) || (t.size() > 2 && t[2] == ':'))) {
            if (!IsDateTime(t)) Fail("not a date or time of TOML's forms (YYYY-MM-DD, HH:MM:SS, both, an offset)");
            i = saved;
            return V{t};
        }
        bool isFloat = false;
        const bool prefixed = t.size() > 1 && t[0] == '0' && (t[1] == 'x' || t[1] == 'o' || t[1] == 'b');
        if (!prefixed) for (char c : t) if (c == '.' || c == 'e' || c == 'E' || c == 'i' || c == 'n') isFloat = true;
        if (t.empty()) Fail("expected a value");
        if (isFloat) { const double f = ReadFloat(t); i = saved; return Real(f, false); }
        const std::int64_t v = ReadInteger(t);
        i = saved;
        return Long(v);
    }
    V ReadValue(int& kind, const std::string& enc) {
        const int c = At(0);
        if (c == '"' || c == '\'') { kind = kValue; return V{ReadString(false)}; }
        if (c == '[') {
            kind = kStaticArray;
            ++i;
            V list = V::MakeArray();
            std::int64_t index = 0;
            for (;;) {
                SkipBlank();
                if (At(0) == ']') { ++i; return list; }
                int itemKind = 0;
                list.AsArray()->push_back(ReadValue(itemKind, enc + "#a" + std::to_string(index)));
                ++index;
                SkipBlank();
                if (At(0) == ',') ++i;
                else if (At(0) != ']') Fail("expected ',' or ']' in an array");
            }
        }
        if (c == '{') {
            kind = kInlineTable;
            ++i;
            V table = V::MakeMap();
            SkipSpace();
            if (At(0) == '}') { ++i; return table; }
            for (;;) {
                SkipSpace();
                const std::int64_t keyLine = line, keyColumn = (std::int64_t)(i - lineStart + 1);
                const std::vector<std::string> keys = ReadKey();
                if (At(0) != '=') Fail("expected '=' after a key");
                ++i;
                SkipSpace();
                std::string valueEnc = enc;
                for (const std::string& k : keys) AddKey(valueEnc, k);
                int valueKind = 0;
                const V v = ReadValue(valueKind, valueEnc);
                Assign(table, {}, enc, keys, v, valueKind, keyLine, keyColumn);
                SkipSpace();
                if (At(0) == '}') { ++i; return table; }
                if (At(0) != ',') Fail("expected ',' or '}' in an inline table (it stays on one line)");
                ++i;
            }
        }
        return ReadScalar(kind);
    }
};
bool ValidUtf8(const std::string& s) {
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (n == 0 || i + n > s.size()) return false;
        std::uint32_t cp = n == 1 ? c : n == 2 ? (c & 31u) : n == 3 ? (c & 15u) : (c & 7u);
        for (std::size_t k = 1; k < n; ++k) {
            const unsigned char d = (unsigned char)s[i + k];
            if ((d >> 6) != 2) return false;
            cp = (cp << 6) | (d & 63u);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n;
    }
    return true;
}
V TomlRead(const std::string& text) {
    Toml p(text);
    if (!ValidUtf8(text)) {   // the first line that is not UTF-8
        std::size_t from = 0;
        for (;;) {
            std::size_t at = text.find('\n', from);
            const std::string ln = text.substr(from, at == std::string::npos ? std::string::npos : at - from);
            if (!ValidUtf8(ln) || at == std::string::npos) break;
            ++p.line;
            from = at + 1;
        }
        ThrowInvalid("toml", p.line, 1, "the line is not UTF-8");
    }
    if (Bom(text)) { p.i = 3; p.lineStart = 3; }
    V root = V::MakeMap();
    std::vector<std::string> current;
    std::string currentEnc;
    while (p.i < text.size()) {
        p.SkipSpace();
        const int c = p.At(0);
        if (c == '#' || c == '\n' || c == '\r' || c < 0) { p.EndOfLine(); continue; }
        const std::int64_t line = p.line, column = (std::int64_t)(p.i - p.lineStart + 1);
        if (c == '[') {
            const bool array = p.At(1) == '[';
            p.i += array ? 2 : 1;
            const std::vector<std::string> keys = p.ReadKey();
            if (p.At(0) != ']' || (array && p.At(1) != ']')) p.Fail(array ? "expected ']]' after the key" : "expected ']' after the key");
            p.i += array ? 2 : 1;
            currentEnc = p.Header(root, keys, array, line, column);
            current = keys;
            p.EndOfLine();
            continue;
        }
        const std::vector<std::string> keys = p.ReadKey();
        if (p.At(0) != '=') p.Fail("expected '=' after a key");
        ++p.i;
        p.SkipSpace();
        std::string valueEnc = currentEnc;
        for (const std::string& k : keys) Toml::AddKey(valueEnc, k);
        int kind = 0;
        const V v = p.ReadValue(kind, valueEnc);
        p.Assign(root, current, currentEnc, keys, v, kind, line, column);
        p.EndOfLine();
    }
    return root;
}

// toml.Write (design note 185, toml.okay's rules): plain keys first, then [tables] and [[arrays of tables]]; a
// script's map gives its keys sorted, so the text has them in that order.
const std::vector<std::string> kWriteError = {"NotATable", "HasNull"};
bool BareKey(const std::string& k) {
    if (k.empty()) return false;
    for (char c : k) if (!Toml::Bare((unsigned char)c)) return false;
    return true;
}
void Basic(std::string& out, const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    out += '"';
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == 8) out += "\\b";
        else if (c == 9) out += "\\t";
        else if (c == 10) out += "\\n";
        else if (c == 12) out += "\\f";
        else if (c == 13) out += "\\r";
        else if (c < 32 || c == 127) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += (char)c;
    }
    out += '"';
}
void Key(std::string& out, const std::string& k) { if (BareKey(k)) out += k; else Basic(out, k); }
bool TableArray(const V& v) {
    auto xs = v.AsArray();
    if (!xs || xs->empty()) return false;
    for (const V& x : *xs) if (!x.IsMap()) return false;
    return true;
}
void InlineValue(std::string& out, const V& v, Args& a) {
    if (v.IsBool()) { out += v.AsBool() ? "true" : "false"; return; }
    if (const okayscript::Real* r = v.RealPtr()) {
        if (r->v != r->v) out += "nan";
        else if (std::isinf(r->v)) out += r->v > 0 ? "inf" : "-inf";
        else out += a.Rt().Text(v);
        return;
    }
    if (v.IsNumber()) { out += a.Rt().Text(v); return; }
    if (v.IsString()) { Basic(out, v.AsString()); return; }
    if (auto xs = v.AsArray()) {
        out += '[';
        for (std::size_t i = 0; i < xs->size(); ++i) { if (i) out += ", "; InlineValue(out, (*xs)[i], a); }
        out += ']';
        return;
    }
    if (auto m = v.AsMap()) {
        if (m->empty()) { out += "{}"; return; }
        out += "{ ";
        bool first = true;
        for (auto& kv : *m) {
            if (!first) out += ", ";
            first = false;
            Key(out, kv.first);
            out += " = ";
            InlineValue(out, kv.second, a);
        }
        out += " }";
        return;
    }
    ThrowCase("WriteError", kWriteError, 1);
}
void Header(std::string& out, const std::vector<std::string>& path, bool array) {
    if (!out.empty()) out += "\n";
    out += array ? "[[" : "[";
    for (std::size_t k = 0; k < path.size(); ++k) { if (k) out += '.'; Key(out, path[k]); }
    out += array ? "]]\n" : "]\n";
}
void Table(std::string& out, const V& t, std::vector<std::string>& path, Args& a) {
    auto m = t.AsMap();
    for (auto& kv : *m) {
        if (kv.second.IsMap() || TableArray(kv.second)) continue;
        Key(out, kv.first);
        out += " = ";
        InlineValue(out, kv.second, a);
        out += "\n";
    }
    for (auto& kv : *m) {
        if (kv.second.IsMap()) {
            path.push_back(kv.first);
            Header(out, path, false);
            Table(out, kv.second, path, a);
            path.pop_back();
        } else if (TableArray(kv.second)) {
            path.push_back(kv.first);
            for (const V& x : *kv.second.AsArray()) { Header(out, path, true); Table(out, x, path, a); }
            path.pop_back();
        }
    }
}

void InstallToml(Interpreter& in) {
    ModuleBuilder m{in, "toml"};
    m.Const("WriteError", EnumConst("WriteError", kWriteError));
    m.Fn("Read", [](Args& a) { return TomlRead(a.String(0)); }, Arity::Exactly(1));
    m.Fn("Describe", Describe, Arity::Exactly(1));
    m.Fn("Write", [](Args& a) {
        if (!a[0].IsMap()) ThrowCase("WriteError", kWriteError, 0);
        std::string out;
        std::vector<std::string> path;
        Table(out, a[0], path, a);
        return V{out};
    }, Arity::Exactly(1));
    m.Fn("DescribeWriteError", [](Args& a) {
        auto e = a[0].AsMap();
        const bool notTable = e && (*e)["name"].AsString() == "NotATable";
        return V{std::string(notTable ? "a TOML document is a table: give Write a map" : "TOML has no null: a value in the map is null")};
    }, Arity::Exactly(1));
}

} // namespace
} // namespace libmod

void InstallDataModules(Interpreter& in) {
    libmod::InstallCsv(in);
    libmod::InstallIni(in);
    libmod::InstallToml(in);
}

bool ReadTomlDocument(const std::string& text, Value& out, std::string& error) {
    try {
        out = libmod::TomlRead(text);
        return true;
    } catch (const ThrownError<Value>& e) {
        auto m = e.value.AsMap();
        error.clear();
        if (m) {
            if (m->count("line")) error = "line " + (*m)["line"].AsString();
            if (m->count("column")) error += ", column " + (*m)["column"].AsString();
            error += ": " + (*m)["reason"].AsString();
        } else {
            error = e.what();
        }
        return false;
    }
}

} // namespace okayscript
