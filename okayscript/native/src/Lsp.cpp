// `okayscript lsp` (Lsp.hpp, design note 31). Written from the Language Server Protocol specification 3.17 (base
// protocol: headers and JSON-RPC 2.0 content; the lifecycle, document synchronization and language feature requests
// named in Lsp.hpp). JSON is read and written with the language's own JSON code (okayscript/CoreBuiltins.hpp,
// detail::JsonReader and detail::JsonEscape), not a second JSON library. Our own code.
#include "Lsp.hpp"

#include "Check.hpp"
#include "DeclText.hpp"
#include "Format.hpp"
#include "Frontend.hpp"
#include "ModuleParser.hpp"
#include "StdFiles.hpp"
#include "Target.hpp"

#include "okayscript/Complete.hpp"
#include "okayscript/CoreBuiltins.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/Value.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace okayscript {
namespace native {
namespace {

using Json = okayscript::Value;

// ---- JSON helpers

const Json* Get(const Json& v, const char* key) {
    auto m = v.AsMap();
    if (!m) return nullptr;
    auto it = m->find(key);
    return it == m->end() ? nullptr : &it->second;
}
std::string GetStr(const Json& v, const char* key) {
    const Json* x = Get(v, key);
    return x && x->IsString() ? x->AsString() : std::string();
}
int GetInt(const Json& v, const char* key) {
    const Json* x = Get(v, key);
    return x && x->IsNumber() ? static_cast<int>(x->AsFloat()) : 0;
}
std::string Q(const std::string& s) {
    std::string out;
    detail::JsonEscape(s, out);
    return out;
}

// ---- Base protocol: "Content-Length: N\r\n" headers, an empty line, N bytes of JSON.

bool ReadMessage(std::string& body) {
    long long length = -1;
    for (;;) {
        std::string line;
        int c;
        while ((c = std::getchar()) != EOF && c != '\n') line += static_cast<char>(c);
        if (c == EOF) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) {
            if (length >= 0) break;
            continue;  // stray blank line before the headers
        }
        const char* name = "content-length:";
        if (line.size() > std::strlen(name)) {
            bool match = true;
            for (std::size_t i = 0; i < std::strlen(name); ++i)
                if (std::tolower(static_cast<unsigned char>(line[i])) != name[i]) match = false;
            if (match) length = std::atoll(line.c_str() + std::strlen(name));
        }
    }
    if (length > (256LL << 20)) return false;
    body.assign(static_cast<std::size_t>(length), '\0');
    return length == 0 || std::fread(&body[0], 1, body.size(), stdin) == body.size();
}

void WriteMessage(const std::string& json) {
    std::string header = "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n";
    std::fwrite(header.data(), 1, header.size(), stdout);
    std::fwrite(json.data(), 1, json.size(), stdout);
    std::fflush(stdout);
}

// ---- Text: lines, words, and the UTF-16 columns the protocol counts in (positionEncoding utf-16, its default).

int LineCount(const std::string& text) {
    int n = 1;
    for (char c : text) n += c == '\n';
    return n;
}
// Line `line` (1-based) of `text` without its line break; "" past the end.
std::string LineAt(const std::string& text, int line) {
    std::size_t at = 0;
    for (int k = 1; k < line; ++k) {
        at = text.find('\n', at);
        if (at == std::string::npos) return std::string();
        ++at;
    }
    if (line < 1) return std::string();
    std::size_t end = text.find('\n', at);
    std::string out = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
    if (!out.empty() && out.back() == '\r') out.pop_back();
    return out;
}

// UTF-16 units of the first `bytes` bytes of `line`.
int Utf16Col(const std::string& line, int bytes) {
    int units = 0;
    for (int i = 0; i < bytes && i < static_cast<int>(line.size()); ++i) {
        unsigned char c = static_cast<unsigned char>(line[static_cast<std::size_t>(i)]);
        if ((c & 0xC0) == 0x80) continue;  // continuation byte
        units += c >= 0xF0 ? 2 : 1;        // a 4-byte sequence is a surrogate pair
    }
    return units;
}
// The byte offset in `line` of UTF-16 column `units`.
int ByteCol(const std::string& line, int units) {
    int u = 0;
    std::size_t i = 0;
    while (i < line.size() && u < units) {
        unsigned char c = static_cast<unsigned char>(line[i]);
        int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        u += n == 4 ? 2 : 1;
        i += static_cast<std::size_t>(n);
    }
    return static_cast<int>(std::min(i, line.size()));
}

bool IsWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The identifier at byte `at` of `line` (or just before it): [start, end). False when there is none.
bool WordAt(const std::string& line, int at, int& start, int& end) {
    int n = static_cast<int>(line.size());
    if (at > n) at = n;
    if ((at >= n || !IsWordChar(line[static_cast<std::size_t>(at)])) && at > 0 && IsWordChar(line[static_cast<std::size_t>(at - 1)]))
        --at;
    if (at >= n || !IsWordChar(line[static_cast<std::size_t>(at)])) return false;
    start = end = at;
    while (start > 0 && IsWordChar(line[static_cast<std::size_t>(start - 1)])) --start;
    while (end < n && IsWordChar(line[static_cast<std::size_t>(end)])) ++end;
    return true;
}

// A range in protocol form for 1-based `line` and byte column `col` of `text`, covering the word there (or one
// character when there is no word).
std::string RangeJson(int line0, int startUnits, int endUnits) {
    return "{\"start\":{\"line\":" + std::to_string(line0) + ",\"character\":" + std::to_string(startUnits) +
           "},\"end\":{\"line\":" + std::to_string(line0) + ",\"character\":" + std::to_string(endUnits) + "}}";
}
std::string WordRange(const std::string& text, int line, int col) {
    int l = std::max(1, std::min(line, LineCount(text)));
    const std::string s = LineAt(text, l);
    int b = std::max(0, std::min(col - 1, static_cast<int>(s.size())));
    int ws, we;
    int endByte = b < static_cast<int>(s.size()) ? b + 1 : b;
    if (WordAt(s, b, ws, we) && ws <= b) {
        b = ws;
        endByte = we;
    }
    while (endByte < static_cast<int>(s.size()) && (static_cast<unsigned char>(s[static_cast<std::size_t>(endByte)]) & 0xC0) == 0x80)
        ++endByte;
    return RangeJson(l - 1, Utf16Col(s, b), Utf16Col(s, endByte));
}

// ---- Paths and URIs (RFC 8089 file URIs; the percent-encoding of RFC 3986).

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
std::string UriToPath(const std::string& uri) {
    std::string p = uri.compare(0, 7, "file://") == 0 ? uri.substr(7) : uri;
    std::string out;
    for (std::size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '%' && i + 2 < p.size() && HexValue(p[i + 1]) >= 0 && HexValue(p[i + 2]) >= 0) {
            out += static_cast<char>(HexValue(p[i + 1]) * 16 + HexValue(p[i + 2]));
            i += 2;
        } else {
            out += p[i];
        }
    }
    // file:///c:/dir/a.okay is the Windows path c:/dir/a.okay
    if (out.size() >= 3 && out[0] == '/' && std::isalpha(static_cast<unsigned char>(out[1])) && out[2] == ':') out.erase(0, 1);
    return out;
}
std::string PathToUri(std::string path) {
    for (char& c : path)
        if (c == '\\') c = '/';
    std::string out = "file://";
    if (path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':') out += '/';
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : path) {
        if (std::isalnum(c) || std::strchr("/-._~:", c)) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

bool FileExists(const std::string& path) {
    std::string text;
    return ReadFileFromDisk(path, text);
}

// The folder of this program (okayscript.exe on Windows), with a trailing slash.
std::string ExeDir() {
#ifdef _WIN32
    char buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf);
    if (n == 0 || n >= sizeof buf) return std::string();
    return DirectoryOf(std::string(buf, n));
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return std::string();
    return DirectoryOf(std::string(buf, static_cast<std::size_t>(n)));
#endif
}

// Where the standard library's files are on disk, for go to definition (compiling does not need them: they are
// inside the compiler, StdFiles.hpp): $OKAYSCRIPT_LIBRARY, else okay/ beside the program (the test build's
// Tools/okay/), else the source tree's okayscript/okay when the program is okayscript/native/build/okayscript.
std::string StdDir() {
    std::vector<std::string> tries;
    if (const char* env = std::getenv("OKAYSCRIPT_LIBRARY"))
        if (*env) {
            std::string d = env;
            if (d.back() != '/' && d.back() != '\\') d += '/';
            tries.push_back(d);
        }
    std::string exe = ExeDir();
    if (!exe.empty()) {
        tries.push_back(exe + "okay/");
        tries.push_back(exe + "../../okay/");
        tries.push_back(exe + "../../../okay/");
    }
    for (const std::string& d : tries)
        if (FileExists(d + "core.okay")) return d;
    return std::string();
}

// ---- What the compiler knows about one open document

struct Document {
    std::string uri;
    std::string path;
    std::string text;
    // Checked by the native compiler: a module file, or a program file (no `module` line, design note 65) that is not
    // an engine script; else the script VM's checks.
    bool native = false;
    // The last version that parsed (for symbols and names) and the last one that checked (types, hover, definition).
    // `good` is the last check that gave a Program: a clean one (`clean`), or one whose only mistakes are inside
    // function bodies (design note 117: the checker goes on, so hover, definition and completion work in a file that
    // has a mistake elsewhere).
    std::unique_ptr<ModuleFile> parsed;
    std::unique_ptr<FrontendResult> good;
    bool clean = false;
    std::set<std::string> published;  // URIs this document's diagnostics went to
    // The quick fixes of the last check (design note 117, "did you mean"): the word `from` on 1-based `line` nearest
    // byte column `col` becomes `to`.
    struct Fix {
        int line = 0, col = 0;
        std::string from, to, code;
    };
    std::vector<Fix> fixes;
};

// The standard library's files, parsed once (completion after `alias.` and of the prelude's names).
const ModuleFile* StdTree(const std::string& module) {
    static std::map<std::string, std::unique_ptr<ModuleFile>> cache;
    auto it = cache.find(module);
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<ModuleFile> tree;
    if (IsLibraryModule(module)) {
        std::string rel = module.substr(5);
        for (char& c : rel)
            if (c == '.') c = '/';
        rel += ".okay";
        for (const StdFile& f : StdFiles())
            if (rel == f.name) {
                try {
                    tree = std::make_unique<ModuleFile>(ParseModule(f.text, "okay/" + rel));
                } catch (...) {
                }
            }
    }
    const ModuleFile* out = tree.get();
    cache[module] = std::move(tree);
    return out;
}

// The text of a declaration (TypeRefText, Signature, StructText, EnumText...) is DeclText.hpp's, shared with `okayscript doc`.

// ---- Finding what a word of the program file is: walks the checked syntax tree (the checker's annotations).

struct Hit {
    enum Kind { None, Var, Func, Global, Const, Struct, Enum, Field, Variant, Module, TypeOnly, LoopName, Alias } kind = None;
    int func = -1;   // Var: the function
    int index = -1;  // Var: the variable; Func, Global, Const, Struct, Enum: the program's index; Module: the file
    int sub = -1;    // Field: the field (in the struct's fields); Variant: the case
                     // Alias: index is the alias in the file's `aliases` (design note 116.3)
    const Type* type = nullptr;
    int line = 0, col = 0;  // LoopName: where the loop is named (`rows: for ..`), 0 when no loop around has the name
};

int FileOfModule(const Program& p, const std::string& module) {
    for (std::size_t i = 0; i < p.files.size(); ++i)
        if (p.files[i]->name == module) return static_cast<int>(i);
    return -1;
}

class Finder {
public:
    Finder(const Program& p, int line, int col) : P(p), line_(line), col_(col) {}

    Hit Run() {
        const ModuleFile& file = *P.files[0];
        for (std::size_t i = 0; i < P.funcs.size() && hit.kind == Hit::None; ++i) {
            const FuncInfo& f = P.funcs[i];
            if (f.file != 0 || !f.decl || f.isGeneric || (!f.checked && !f.isExtern)) continue;
            fn_ = static_cast<int>(i);
            Func(f);
        }
        if (hit.kind != Hit::None) return hit;
        // declarations of the file that no checked function covers
        for (const FuncDecl& d : file.funcs) {
            if (At(d.line, d.col, d.name)) return FuncNamed(d.name, "");
            for (const Param& p : d.params) TypeAt(p.type.get());
            TypeAt(d.result.get());
            TypeAt(d.errorType.get());
        }
        for (const StructDecl& s : file.structs) {
            if (At(s.line, s.col, s.name)) return StructNamed(s.name, file.name);
            int sid = StructIndex(s.name, file.name);
            for (std::size_t k = 0; k < s.fields.size(); ++k) {
                if (At(s.fields[k].line, s.fields[k].col, s.fields[k].name) && sid >= 0) {
                    hit.kind = Hit::Field;
                    hit.index = sid;
                    hit.sub = FieldIndex(sid, s.fields[k].name);
                    return hit;
                }
                TypeAt(s.fields[k].type.get());
            }
            for (const FuncDecl& m : s.methods)
                if (At(m.line, m.col, m.name)) return FuncNamed(m.name, s.name);
            if (hit.kind != Hit::None) return hit;
        }
        fn_ = -1;
        for (const AssertDecl& a : file.asserts) {  // `const assert(..)` at module level: the names in its condition
            if (a.cond) Expression(*a.cond);
            if (hit.kind != Hit::None) return hit;
        }
        for (std::size_t a = 0; a < file.aliases.size(); ++a) {
            if (At(file.aliases[a].line, file.aliases[a].col, file.aliases[a].name)) {
                hit.kind = Hit::Alias;
                hit.index = static_cast<int>(a);
                return hit;
            }
            TypeAt(file.aliases[a].target.get());
            if (hit.kind != Hit::None) return hit;
        }
        for (const EnumDecl& e : file.enums) {
            if (At(e.line, e.col, e.name)) return EnumNamed(e.name, file.name);
            for (std::size_t k = 0; k < e.variants.size(); ++k)
                if (At(e.variants[k].line, e.variants[k].col, e.variants[k].name)) {
                    hit.kind = Hit::Variant;
                    hit.index = EnumIndex(e.name, file.name);
                    hit.sub = static_cast<int>(k);
                    return hit;
                }
        }
        for (std::size_t g = 0; g < file.globals.size(); ++g) {
            const GlobalDecl& d = file.globals[g];
            if (At(d.line, d.col, d.name)) return GlobalNamed(d.name, file.name, d.isConst);
            TypeAt(d.type.get());
            if (d.init) Expression(*d.init);
        }
        for (const ImportDecl& im : file.imports) {
            if (line_ == im.line && col_ > im.col + 6) {  // the path after `import `
                hit.kind = Hit::Module;
                hit.index = FileOfModule(P, im.path);
                return hit;
            }
        }
        return hit;
    }

private:
    const Program& P;
    int line_, col_;
    int fn_ = -1;
    Hit hit;

    // The cursor's word starts at (line, col) of this name.
    bool At(int l, int c, const std::string& name) const {
        return l == line_ && col_ >= c && col_ < c + static_cast<int>(std::max<std::size_t>(1, name.size()));
    }

    int StructIndex(const std::string& name, const std::string& module) const {
        int any = -1;
        for (std::size_t i = 0; i < P.structs.size(); ++i) {
            const StructInfo& s = P.structs[i];
            if (s.name != name || s.templ >= 0) continue;
            if (s.module == module) return static_cast<int>(i);
            if (any < 0) any = static_cast<int>(i);
        }
        return any;
    }
    int EnumIndex(const std::string& name, const std::string& module) const {
        int any = -1;
        for (std::size_t i = 0; i < P.enums.size(); ++i) {
            const EnumInfo& e = P.enums[i];
            if (e.name != name || e.templ >= 0) continue;
            if (e.module == module) return static_cast<int>(i);
            if (any < 0) any = static_cast<int>(i);
        }
        return any;
    }
    int FieldIndex(int sid, const std::string& name) const {
        const StructInfo& s = P.structs[static_cast<std::size_t>(sid)];
        for (std::size_t k = 0; k < s.fields.size(); ++k)
            if (s.fields[k].name == name) return static_cast<int>(k);
        return -1;
    }
    // A qualified name `alias.Name` of file 0: the module the alias names.
    std::string ModuleOf(const std::string& qualified, std::string& plain) const {
        std::size_t dot = qualified.rfind('.');
        plain = dot == std::string::npos ? qualified : qualified.substr(dot + 1);
        if (dot == std::string::npos) return P.files[0]->name;
        std::string alias = qualified.substr(0, dot);
        for (const ImportDecl& im : P.files[0]->imports) {
            std::string a = im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias;
            if (a == alias) return im.path;
        }
        return P.files[0]->name;
    }
    std::string ModuleOfAlias(const std::string& alias) const {
        std::string plain;
        return ModuleOf(alias + ".x", plain);
    }
    Hit StructNamed(const std::string& name, const std::string& module) {
        hit.kind = Hit::Struct;
        hit.index = StructIndex(name, module);
        if (hit.index < 0) hit.kind = Hit::None;
        return hit;
    }
    Hit EnumNamed(const std::string& name, const std::string& module) {
        hit.kind = Hit::Enum;
        hit.index = EnumIndex(name, module);
        if (hit.index < 0) hit.kind = Hit::None;
        return hit;
    }
    Hit FuncNamed(const std::string& name, const std::string& owner) {
        for (std::size_t i = 0; i < P.funcs.size(); ++i) {
            const FuncInfo& f = P.funcs[i];
            if (f.file != 0 || f.name != name) continue;
            if (!owner.empty() && (f.methodOf < 0 || P.structs[static_cast<std::size_t>(f.methodOf)].name != owner)) continue;
            if (owner.empty() && f.methodOf >= 0) continue;
            hit.kind = Hit::Func;
            hit.index = static_cast<int>(i);
            return hit;
        }
        return hit;
    }
    Hit GlobalNamed(const std::string& name, const std::string& module, bool isConst) {
        if (isConst) {
            for (std::size_t i = 0; i < P.consts.size(); ++i)
                if (P.consts[i].name == name && P.consts[i].module == module) {
                    hit.kind = Hit::Const;
                    hit.index = static_cast<int>(i);
                    return hit;
                }
        } else {
            for (std::size_t i = 0; i < P.globals.size(); ++i)
                if (P.globals[i].name == name && P.globals[i].module == module) {
                    hit.kind = Hit::Global;
                    hit.index = static_cast<int>(i);
                    return hit;
                }
        }
        return hit;
    }
    void TypeHit(const Type* t) {
        if (!t) return;
        if (t->kind == Type::Kind::Struct && t->structId >= 0) {
            hit.kind = Hit::Struct;
            hit.index = t->structId;
        } else if (t->kind == Type::Kind::Enum && t->enumId >= 0) {
            hit.kind = Hit::Enum;
            hit.index = t->enumId;
        } else {
            hit.kind = Hit::TypeOnly;
            hit.type = t;
        }
    }

    // `resolved` (when known) is the type the checker gave the declaration: a generic's name written with its type
    // arguments then hits the copy they make (`Ring<long, 4>`), whose hover shows its laid-out fields (design note 123).
    void TypeAt(const TypeRef* t, const Type* resolved = nullptr) {
        if (!t || hit.kind != Hit::None) return;
        if (t->kind == TypeRef::Kind::Named && At(t->line, t->col, t->name)) {
            for (std::size_t a = 0; a < P.files[0]->aliases.size(); ++a)  // the file's own `type Name = ..`
                if (P.files[0]->aliases[a].name == t->name) {
                    hit.kind = Hit::Alias;
                    hit.index = static_cast<int>(a);
                    return;
                }
            std::string plain;
            std::string module = ModuleOf(t->name, plain);
            if (StructIndex(plain, module) >= 0) StructNamed(plain, module);
            else if (EnumIndex(plain, module) >= 0) EnumNamed(plain, module);
            if (hit.kind == Hit::Struct && !t->args.empty() && resolved && resolved->kind == Type::Kind::Struct &&
                resolved->structId >= 0 && P.structs[static_cast<std::size_t>(resolved->structId)].templ == hit.index)
                hit.index = resolved->structId;
            return;
        }
        TypeAt(t->elem.get());
        for (const auto& a : t->args) TypeAt(a.get());
        if (t->size) Expression(*t->size);
    }

    void Func(const FuncInfo& f) {
        const FuncDecl& d = *f.decl;
        if (At(d.line, d.col, d.name)) {
            hit.kind = Hit::Func;
            hit.index = fn_;
            return;
        }
        std::size_t shift = f.params.size() >= d.params.size() ? f.params.size() - d.params.size() : 0;
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            if (At(d.params[i].line, d.params[i].col, d.params[i].name)) {
                hit.kind = Hit::Var;
                hit.func = fn_;
                hit.index = static_cast<int>(i + shift);
                return;
            }
            TypeAt(d.params[i].type.get(), i + shift < f.params.size() ? f.vars[i + shift].type : nullptr);
        }
        TypeAt(d.result.get(), f.result);
        TypeAt(d.errorType.get());
        if (d.body) Statement(*d.body);
    }

    void VarAt(int l, int c, const std::string& name, int var) {
        if (hit.kind == Hit::None && var >= 0 && At(l, c, name)) {
            hit.kind = Hit::Var;
            hit.func = fn_;
            hit.index = var;
        }
    }

    void Pat(const Pattern& p, const Type* t) {
        if (hit.kind != Hit::None) return;
        if (p.kind == Pattern::Kind::Bind) VarAt(p.line, p.col, p.name, p.var);
        if (p.kind == Pattern::Kind::Literal && p.literal) Expression(*p.literal);
        if (p.kind == Pattern::Kind::Variant && t && t->kind == Type::Kind::Enum && t->enumId >= 0 && p.variant >= 0) {
            std::size_t dot = p.name.rfind('.');
            int at = dot == std::string::npos ? p.col : p.col + static_cast<int>(dot) + 1;
            std::string plain = dot == std::string::npos ? p.name : p.name.substr(dot + 1);
            if (At(p.line, at, plain)) {
                hit.kind = Hit::Variant;
                hit.index = t->enumId;
                hit.sub = p.variant;
                return;
            }
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            if (static_cast<std::size_t>(p.variant) < en.variants.size()) {
                const VariantInfo& v = en.variants[static_cast<std::size_t>(p.variant)];
                for (std::size_t k = 0; k < p.subs.size() && k < v.fields.size(); ++k) Pat(p.subs[k], v.fields[k].type);
            }
        }
    }

    // The named loops around the statement being walked (design note 116.2), innermost last.
    std::vector<const Stmt*> loopNames_;
    void Statement(const Stmt& s) {
        if (hit.kind != Hit::None) return;
        const bool leaves = s.kind == StmtKind::Break || s.kind == StmtKind::Continue;
        if (!s.label.empty() && At(s.labelLine, s.labelCol, s.label)) {
            // a loop's name, or the name in `break rows` / `continue rows`: the loop it means
            hit.kind = Hit::LoopName;
            const Stmt* loop = leaves ? nullptr : &s;
            for (std::size_t i = loopNames_.size(); leaves && !loop && i-- > 0;)
                if (loopNames_[i]->label == s.label) loop = loopNames_[i];
            if (loop) {
                hit.line = loop->labelLine;
                hit.col = loop->labelCol;
            }
            return;
        }
        if (!s.label.empty() && !leaves) loopNames_.push_back(&s);
        Inside(s);
        if (!s.label.empty() && !leaves) loopNames_.pop_back();
    }
    void Inside(const Stmt& s) {
        if (s.kind == StmtKind::VarDecl || s.kind == StmtKind::Const || s.kind == StmtKind::TryCatch)
            VarAt(s.nameLine, s.nameCol, s.name, s.var);
        if (s.kind == StmtKind::ForEach) {
            VarAt(s.nameLine, s.nameCol, s.name, s.var);
            if (!s.idxName.empty()) VarAt(s.idxLine, s.idxCol, s.idxName, s.idxVar);
        }
        TypeAt(s.declType.get(), s.kind == StmtKind::VarDecl && s.var >= 0 && fn_ >= 0 &&
                                         static_cast<std::size_t>(s.var) < P.funcs[static_cast<std::size_t>(fn_)].vars.size()
                                     ? P.funcs[static_cast<std::size_t>(fn_)].vars[static_cast<std::size_t>(s.var)].type
                                     : nullptr);
        for (const auto& b : s.body)
            if (b) Statement(*b);
        if (s.init) Statement(*s.init);
        if (s.expr) Expression(*s.expr);
        if (s.target) Expression(*s.target);
        if (s.step) Statement(*s.step);
        if (s.thenS) Statement(*s.thenS);
        if (s.elseS) Statement(*s.elseS);
        if (s.loop) Statement(*s.loop);
        for (const auto& cv : s.caseValues)
            for (const auto& v : cv)
                if (v) Expression(*v);
        for (const MatchArm& a : s.arms) {
            Pat(a.pattern, s.expr ? s.expr->ty : nullptr);
            if (a.guard) Expression(*a.guard);
            if (a.body) Statement(*a.body);
        }
    }

    void Expression(const Expr& e) {
        if (hit.kind != Hit::None) return;
        switch (e.kind) {
        case ExprKind::Name:
            if (At(e.line, e.col, e.text)) {
                if (e.var >= 0 && fn_ >= 0) {
                    hit.kind = Hit::Var;
                    hit.func = fn_;
                    hit.index = e.var;
                } else if (e.global >= 0) {
                    hit.kind = Hit::Global;
                    hit.index = e.global;
                } else {
                    GlobalNamed(e.text, e.qual.empty() ? P.files[0]->name : e.qual, true);
                    if (hit.kind == Hit::None && e.ty) {
                        hit.kind = Hit::TypeOnly;
                        hit.type = e.ty;
                    }
                }
                return;
            }
            break;
        case ExprKind::Field:
            if (At(e.line, e.col, e.text)) {
                const Type* bt = e.kids.empty() ? nullptr : e.kids[0]->ty;
                if (e.variant >= 0 && e.ty && e.ty->kind == Type::Kind::Enum) {
                    hit.kind = Hit::Variant;
                    hit.index = e.ty->enumId;
                    hit.sub = e.variant;
                } else if (bt && bt->kind == Type::Kind::Struct && bt->structId >= 0 && FieldIndex(bt->structId, e.text) >= 0) {
                    hit.kind = Hit::Field;
                    hit.index = bt->structId;
                    hit.sub = FieldIndex(bt->structId, e.text);
                } else if (!e.kids.empty() && e.kids[0]->kind == ExprKind::Name && e.kids[0]->var < 0 &&
                           (GlobalNamed(e.text, ModuleOfAlias(e.kids[0]->text), true).kind != Hit::None)) {
                    // `math.PI`: a constant without a type is used like a literal, so it stays `alias.Name` (round E2)
                } else if (e.ty) {
                    hit.kind = Hit::TypeOnly;
                    hit.type = e.ty;
                }
                if (hit.kind != Hit::None) return;
            }
            break;
        case ExprKind::Call: {
            const Expr& callee = *e.kids[0];
            if ((callee.kind == ExprKind::Name || callee.kind == ExprKind::Field) && At(callee.line, callee.col, callee.text)) {
                if (e.callee >= 0) {
                    hit.kind = Hit::Func;
                    hit.index = e.callee;
                    return;
                }
                if (e.builtin == kEnumMake && e.ty && e.ty->kind == Type::Kind::Enum && e.variant >= 0) {
                    hit.kind = Hit::Variant;
                    hit.index = e.ty->enumId;
                    hit.sub = e.variant;
                    return;
                }
                if (e.made) {
                    TypeHit(e.made);
                    return;
                }
            }
            for (const auto& t : callee.typeArgs) TypeAt(t.get());
            break;
        }
        case ExprKind::StructLit:
            if (At(e.line, e.col, e.text) && e.ty) {
                TypeHit(e.ty);
                return;
            }
            for (std::size_t k = 0; k < e.fieldNames.size() && k < e.fieldLines.size() && k < e.fieldCols.size(); ++k)
                if (At(e.fieldLines[k], e.fieldCols[k], e.fieldNames[k]) && e.ty && e.ty->kind == Type::Kind::Struct) {
                    hit.kind = Hit::Field;
                    hit.index = e.ty->structId;
                    hit.sub = FieldIndex(e.ty->structId, e.fieldNames[k]);
                    if (hit.sub < 0) hit.kind = Hit::None;
                    return;
                }
            break;
        case ExprKind::Cast: TypeAt(e.type.get()); break;
        default: break;
        }
        for (const auto& k : e.kids)
            if (k) Expression(*k);
        if (e.orElse) Expression(*e.orElse);  // `F(..) catch value` (design note 35)
        if (e.stmt) {  // round E1: a `match` value's guards, the statement of `throw`/`catch return`
            if (e.stmt->expr) Expression(*e.stmt->expr);
            for (const MatchArm& a : e.stmt->arms)
                if (a.guard) Expression(*a.guard);
        }
    }
};

// Where a variable of function `fi` is declared: (line, col), from the declaring statement.
class VarDeclFinder {
public:
    VarDeclFinder(int var) : var_(var) {}
    bool Run(const FuncDecl& d, int& line, int& col) {
        if (d.body) Statement(*d.body);
        line = line_;
        col = col_;
        return line_ > 0;
    }

private:
    int var_;
    int line_ = 0, col_ = 0;
    void Found(int l, int c) {
        if (line_ == 0) {
            line_ = l;
            col_ = c;
        }
    }
    void Pat(const Pattern& p) {
        if (p.kind == Pattern::Kind::Bind && p.var == var_) Found(p.line, p.col);
        for (const Pattern& s : p.subs) Pat(s);
    }
    void Statement(const Stmt& s) {
        if ((s.kind == StmtKind::VarDecl || s.kind == StmtKind::Const || s.kind == StmtKind::ForEach ||
             s.kind == StmtKind::TryCatch) && s.var == var_)
            Found(s.nameLine, s.nameCol);
        if (s.kind == StmtKind::ForEach && s.idxVar == var_) Found(s.idxLine, s.idxCol);
        for (const auto& b : s.body)
            if (b) Statement(*b);
        for (const Stmt* k : {s.init.get(), s.step.get(), s.thenS.get(), s.elseS.get(), s.loop.get()})
            if (k) Statement(*k);
        for (const MatchArm& a : s.arms) {
            Pat(a.pattern);
            if (a.body) Statement(*a.body);
        }
    }
};

// ---- The server

class Server {
public:
    int Run() {
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::string body;
        while (ReadMessage(body)) {
            Json msg;
            try {
                detail::JsonReader<Json> reader(body);
                msg = reader.Parse();
            } catch (...) {
                msg = Json();
            }
            if (!msg.AsMap()) {
                WriteMessage("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"parse error\"}}");
                continue;
            }
            const std::string method = GetStr(msg, "method");
            const Json* id = Get(msg, "id");
            const Json* params = Get(msg, "params");
            static const Json empty = Json::MakeMap();
            const Json& p = params ? *params : empty;
            if (method == "exit") return shutdown_ ? 0 : 1;
            if (!id) {
                try {
                    Notification(method, p);
                } catch (...) {
                }
                continue;
            }
            const std::string idText = id->IsString() ? Q(id->AsString()) : id->AsString();
            std::string result, error;
            int code = 0;
            try {
                if (method.empty()) {
                    continue;  // a response to a request of ours: none are sent
                } else if (!initialized_ && method != "initialize") {
                    code = -32002;
                    error = "the server is not initialized";
                } else if (shutdown_) {
                    code = -32600;
                    error = "the server is shutting down";
                } else {
                    result = Request(method, p, code, error);
                }
            } catch (const std::exception& e) {
                code = -32603;
                error = std::string("internal error: ") + e.what();
            } catch (...) {
                code = -32603;
                error = "internal error";
            }
            if (code != 0)
                WriteMessage("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"error\":{\"code\":" + std::to_string(code) +
                             ",\"message\":" + Q(error) + "}}");
            else
                WriteMessage("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"result\":" + result + "}");
        }
        return 1;
    }

private:
    bool initialized_ = false;
    bool shutdown_ = false;
    std::map<std::string, std::unique_ptr<Document>> docs_;  // by URI
    std::string stdDir_;
    // A file without a `module` line (design note 65): "auto" (a program, unless a project.okayproj in its folder or a
    // folder above makes it an engine script), "program" or "script"; the client's initializationOptions.fileKind.
    std::string fileKind_ = "auto";

    bool NativeProgram(const std::string& path) const {
        if (fileKind_ != "auto") return fileKind_ == "program";
        std::string dir = DirectoryOf(path);
        while (!dir.empty()) {
            if (FileExists(dir + "project.okayproj")) return false;  // an engine project: its scripts run on the VM
            std::string up = dir.substr(0, dir.size() - 1);  // without the last '/'
            std::size_t slash = up.find_last_of("/\\");
            if (slash == std::string::npos) break;
            dir = up.substr(0, slash + 1);
        }
        return true;
    }

    std::string Request(const std::string& method, const Json& p, int& code, std::string& error) {
        if (method == "initialize") {
            initialized_ = true;
            stdDir_ = StdDir();
            if (const Json* o = Get(p, "initializationOptions")) {
                const std::string kind = GetStr(*o, "fileKind");
                if (kind == "program" || kind == "script" || kind == "auto") fileKind_ = kind;
            }
            // change 2: TextDocumentSyncKind.Incremental (each change is a range and its new text, or the whole text)
            return "{\"capabilities\":{\"positionEncoding\":\"utf-16\",\"textDocumentSync\":{\"openClose\":true,"
                   "\"change\":2,\"save\":{\"includeText\":false}},\"hoverProvider\":true,\"definitionProvider\":true,"
                   "\"completionProvider\":{\"triggerCharacters\":[\".\"]},\"documentSymbolProvider\":true,"
                   "\"documentFormattingProvider\":true,\"renameProvider\":{\"prepareProvider\":true},"
                   "\"referencesProvider\":true,\"documentHighlightProvider\":true,"
                   "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
                   "\"workspaceSymbolProvider\":true,\"codeActionProvider\":{\"codeActionKinds\":[\"quickfix\"]},"
                   "\"semanticTokensProvider\":{\"legend\":{\"tokenTypes\":" + std::string(kSemanticTypes) +
                   ",\"tokenModifiers\":" + kSemanticModifiers + "},\"full\":true},\"inlayHintProvider\":true,"
                   "\"foldingRangeProvider\":true,\"codeLensProvider\":{\"resolveProvider\":true}},"
                   "\"serverInfo\":{\"name\":\"okayscript\"}}";
        }
        if (method == "shutdown") {
            shutdown_ = true;
            return "null";
        }
        const Json* td = Get(p, "textDocument");
        Document* doc = td ? Find(GetStr(*td, "uri")) : nullptr;
        const Json* pos = Get(p, "position");
        if (method == "textDocument/hover") return doc && pos ? Hover(*doc, GetInt(*pos, "line"), GetInt(*pos, "character")) : "null";
        if (method == "textDocument/definition")
            return doc && pos ? Definition(*doc, GetInt(*pos, "line"), GetInt(*pos, "character")) : "null";
        if (method == "textDocument/completion")
            return doc && pos ? Completion(*doc, GetInt(*pos, "line"), GetInt(*pos, "character")) : "[]";
        if (method == "textDocument/documentSymbol") return doc ? Symbols(*doc) : "[]";
        if (method == "textDocument/references") {
            const Json* ctx = Get(p, "context");
            const Json* incl = ctx ? Get(*ctx, "includeDeclaration") : nullptr;
            const bool withDecl = !incl || !incl->IsBool() || incl->AsBool();
            return doc && pos ? References(*doc, GetInt(*pos, "line"), GetInt(*pos, "character"), withDecl) : "[]";
        }
        if (method == "textDocument/documentHighlight")
            return doc && pos ? Highlights(*doc, GetInt(*pos, "line"), GetInt(*pos, "character")) : "[]";
        if (method == "textDocument/signatureHelp")
            return doc && pos ? SignatureHelp(*doc, GetInt(*pos, "line"), GetInt(*pos, "character")) : "null";
        if (method == "workspace/symbol") return WorkspaceSymbols(GetStr(p, "query"));
        if (method == "textDocument/semanticTokens/full") return doc ? SemanticTokens(*doc) : "{\"data\":[]}";
        if (method == "textDocument/inlayHint") {
            const Json* range = Get(p, "range");
            const Json* a = range ? Get(*range, "start") : nullptr;
            const Json* b = range ? Get(*range, "end") : nullptr;
            return doc && a && b ? InlayHints(*doc, GetInt(*a, "line"), GetInt(*b, "line")) : "[]";
        }
        if (method == "textDocument/foldingRange") return doc ? FoldingRanges(*doc) : "[]";
        if (method == "textDocument/codeLens") return doc ? CodeLenses(*doc) : "[]";
        if (method == "codeLens/resolve") return ResolveCodeLens(p);
        if (method == "textDocument/codeAction") {
            const Json* range = Get(p, "range");
            const Json* a = range ? Get(*range, "start") : nullptr;
            const Json* b = range ? Get(*range, "end") : nullptr;
            return doc && a && b ? CodeActions(*doc, GetInt(*a, "line"), GetInt(*b, "line")) : "[]";
        }
        if (method == "textDocument/formatting") {
            if (doc) return Formatting(*doc, code, error);
            code = -32803;
            error = "the document is not open";
            return "";
        }
        if (method == "textDocument/prepareRename" || method == "textDocument/rename") {
            if (!doc || !pos) {
                code = -32602;
                error = "a rename needs an open document and a position";
                return "";
            }
            if (method == "textDocument/prepareRename") return PrepareRename(*doc, GetInt(*pos, "line"), GetInt(*pos, "character"), code, error);
            return Rename(*doc, GetInt(*pos, "line"), GetInt(*pos, "character"), GetStr(p, "newName"), code, error);
        }
        code = -32601;
        error = "unknown method " + method;
        return "";
    }

    void Notification(const std::string& method, const Json& p) {
        const Json* td = Get(p, "textDocument");
        if (!td || !initialized_) return;
        const std::string uri = GetStr(*td, "uri");
        if (method == "textDocument/didOpen") {
            auto d = std::make_unique<Document>();
            d->uri = uri;
            d->path = UriToPath(uri);
            d->text = GetStr(*td, "text");
            Document& ref = *d;
            docs_[uri] = std::move(d);
            Analyse(ref);
        } else if (method == "textDocument/didChange") {
            Document* d = Find(uri);
            const Json* changes = Get(p, "contentChanges");
            if (!d || !changes || !changes->AsArray()) return;
            // each change in order: a range and the text that replaces it (TextDocumentSyncKind.Incremental), or, with
            // no range, the whole new text
            for (const Json& c : *changes->AsArray()) {
                const Json* range = Get(c, "range");
                const Json* a = range ? Get(*range, "start") : nullptr;
                const Json* b = range ? Get(*range, "end") : nullptr;
                if (!a || !b) {
                    d->text = GetStr(c, "text");
                    continue;
                }
                const std::size_t from = OffsetOf(d->text, GetInt(*a, "line"), GetInt(*a, "character"));
                const std::size_t to = OffsetOf(d->text, GetInt(*b, "line"), GetInt(*b, "character"));
                if (from <= to) d->text.replace(from, to - from, GetStr(c, "text"));
            }
            Analyse(*d);
        } else if (method == "textDocument/didClose") {
            Document* d = Find(uri);
            if (!d) return;
            for (const std::string& u : d->published) Publish(u, "[]");
            docs_.erase(uri);
        }
    }

    Document* Find(const std::string& uri) {
        auto it = docs_.find(uri);
        return it == docs_.end() ? nullptr : it->second.get();
    }

    void Publish(const std::string& uri, const std::string& diagnostics) {
        WriteMessage("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":" + Q(uri) +
                     ",\"diagnostics\":" + diagnostics + "}}");
    }

    // The byte offset in `text` of a protocol position (0-based line, UTF-16 column); past the end of a line is its
    // end, past the last line is the end of the text.
    static std::size_t OffsetOf(const std::string& text, int line0, int ch) {
        std::size_t off = 0;
        for (int l = 0; l < line0; ++l) {
            const std::size_t nl = text.find('\n', off);
            if (nl == std::string::npos) return text.size();
            off = nl + 1;
        }
        std::size_t end = text.find('\n', off);
        if (end == std::string::npos) end = text.size();
        std::string lt = text.substr(off, end - off);
        if (!lt.empty() && lt.back() == '\r') lt.pop_back();
        return off + static_cast<std::size_t>(ByteCol(lt, ch));
    }
    static bool HasMain(const ModuleFile& m) {
        for (const FuncDecl& f : m.funcs)
            if (f.name == "main") return true;
        return false;
    }

    static std::string Diagnostic(const std::string& range, int severity, const std::string& code, const std::string& message) {
        std::string d = "{\"range\":" + range + ",\"severity\":" + std::to_string(severity) + ",\"source\":\"okayscript\"";
        if (!code.empty()) d += ",\"code\":" + Q(code);
        return d + ",\"message\":" + Q(message) + "}";
    }

    // Check the document again and publish what was found.
    void Analyse(Document& d) {
        std::map<std::string, std::vector<std::string>> out;  // URI -> diagnostics
        out[d.uri];
        d.native = IsModuleSource(d.text) || NativeProgram(d.path);
        if (!d.native) {
            // a script: the script language's own checks
            for (const okayscript::Diagnostic& v : ValidateSource(d.text))
                out[d.uri].push_back(Diagnostic(WordRange(d.text, std::max(1, v.line), std::max(1, v.column)),
                                                v.severity == 0 ? 1 : 2, "", v.message));
        } else {
            try {
                d.parsed = std::make_unique<ModuleFile>(ParseModule(d.text, d.path, BuildConstants(), FileRole::Program));
            } catch (...) {
            }
            ReadSource read = [this](const std::string& path, std::string& text) {
                for (const auto& kv : docs_)
                    if (kv.second->path == path) {
                        text = kv.second->text;
                        return true;
                    }
                return ReadFileFromDisk(path, text);
            };
            // A module file (`module name`) without `main` is checked as a module, as `okayscript check --emit obj`
            // does: it has nothing to run, and that is not a mistake (a program file is checked as a program).
            const bool object = IsModuleSource(d.text) && d.parsed && !HasMain(*d.parsed);
            auto r = std::make_unique<FrontendResult>();
            try {
                *r = CheckSource(d.path, d.text, HostTarget(), object, read);
            } catch (const std::exception& e) {
                r->status = 70;
                r->message = std::string("the checker stopped: ") + e.what();
            }
            d.fixes.clear();
            if (r->status == 70) {
                out[d.uri].push_back(Diagnostic(RangeJson(0, 0, 0), 1, "", r->message));
            } else {
                // every mistake of the run (design note 117), then the warnings (severity 2)
                auto text = [](const okayscript::native::Diagnostic& g) {
                    return g.note.empty() ? g.message : g.message + "\n" + g.note;
                };
                for (const okayscript::native::Diagnostic& g : r->errors) {
                    if (g.file < 0 || static_cast<std::size_t>(g.file) >= r->files.size()) continue;
                    const SourceFile& sf = r->files[static_cast<std::size_t>(g.file)];
                    if (g.file == 0) {
                        out[d.uri].push_back(Diagnostic(WordRange(d.text, g.line, g.col), 1, g.code, text(g)));
                        if (!g.fix.empty()) d.fixes.push_back(Document::Fix{g.line, g.col, g.fixOf, g.fix, g.code});
                        continue;
                    }
                    std::string where = sf.path + ":" + std::to_string(g.line) + ":" + std::to_string(g.col);
                    if (!IsLibraryPath(sf.path))
                        out[PathToUri(sf.path)].push_back(Diagnostic(WordRange(sf.source, g.line, g.col), 1, g.code, text(g)));
                    // and at the import that brought the file in (or the `module` line)
                    int line = 1, col = 1;
                    if (d.parsed) {
                        line = d.parsed->line;
                        col = d.parsed->col;
                        for (const ImportDecl& im : d.parsed->imports) {
                            std::string rel = im.path;
                            for (char& c : rel)
                                if (c == '.') c = '/';
                            rel += ".okay";
                            if (sf.path.size() >= rel.size() &&
                                sf.path.compare(sf.path.size() - rel.size(), rel.size(), rel) == 0) {
                                line = im.line;
                                col = im.col;
                            }
                        }
                    }
                    out[d.uri].push_back(Diagnostic(WordRange(d.text, line, col), 1, g.code, "in " + where + ": " + g.message));
                }
                if (r->moreErrors > 0)
                    out[d.uri].push_back(Diagnostic(RangeJson(0, 0, 0), 3, "",
                                                    "and " + std::to_string(r->moreErrors) + " more mistakes (the first " +
                                                        std::to_string(r->errors.size()) + " are shown)"));
                for (const okayscript::native::Diagnostic& g : r->warnings)
                    if (g.file == 0) out[d.uri].push_back(Diagnostic(WordRange(d.text, g.line, g.col), 2, g.code, text(g)));
            }
            if (r->program || r->partial) {
                d.clean = r->status == 0;
                if (!r->program) r->program = std::move(r->partial);
                d.good = std::move(r);
            } else {
                d.clean = false;
            }
        }
        for (const std::string& u : d.published)
            if (!out.count(u)) out[u];
        d.published.clear();
        for (const auto& kv : out) {
            std::string list = "[";
            for (std::size_t i = 0; i < kv.second.size(); ++i) list += (i ? "," : "") + kv.second[i];
            Publish(kv.first, list + "]");
            if (!kv.second.empty()) d.published.insert(kv.first);
        }
    }

    // The 1-based line and byte column of a protocol position in `text`, and that line.
    static void ToSource(const std::string& text, int line0, int ch, int& line, int& col, std::string& lineText) {
        line = line0 + 1;
        lineText = LineAt(text, line);
        col = ByteCol(lineText, ch) + 1;
    }

    // A location in protocol form for 1-based (line, col) of file `file` of the checked program.
    std::string Location(const FrontendResult& r, int file, int line, int col, const std::string& name) {
        if (file < 0 || file >= static_cast<int>(r.files.size()) || line <= 0) return "null";
        const SourceFile& sf = r.files[static_cast<std::size_t>(file)];
        std::string uri;
        std::string text = sf.source;
        if (file == 0) {
            uri = PathToUri(sf.path);
            for (const auto& kv : docs_)
                if (kv.second->path == sf.path) uri = kv.first;
        } else if (IsLibraryPath(sf.path)) {
            if (stdDir_.empty()) return "null";
            uri = PathToUri(stdDir_ + sf.path.substr(5));
        } else {
            uri = PathToUri(sf.path);
        }
        const std::string lt = LineAt(text, line);
        int start = Utf16Col(lt, col - 1);
        int end = Utf16Col(lt, col - 1 + static_cast<int>(name.size()));
        return "{\"uri\":" + Q(uri) + ",\"range\":" + RangeJson(line - 1, start, end) + "}";
    }

    // What the word at a position is, in the last checked version of the document.
    bool Lookup(Document& d, int line0, int ch, Hit& hit, std::string& word) {
        if (!d.native || !d.good || !d.good->program) return false;
        int line, col;
        std::string lt;
        ToSource(d.text, line0, ch, line, col, lt);
        int ws, we;
        if (!WordAt(lt, col - 1, ws, we)) return false;
        word = lt.substr(static_cast<std::size_t>(ws), static_cast<std::size_t>(we - ws));
        hit = Finder(*d.good->program, line, ws + 1).Run();
        if (hit.kind == Hit::None) {
            // an import alias anywhere in the file
            for (const ImportDecl& im : d.good->program->files[0]->imports) {
                std::string a = im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias;
                if (a == word) {
                    hit.kind = Hit::Module;
                    hit.index = FileOfModule(*d.good->program, im.path);
                }
            }
        }
        return hit.kind != Hit::None;
    }

    // A primitive type's meaning and size (the same on every target), for hover over its name.
    static std::string PrimitiveText(const std::string& n) {
        static const std::map<std::string, std::string> info = {
            {"signed char", "8-bit signed integer (1 byte, two's complement; a number, not a character)"},
            {"unsigned char", "8-bit unsigned integer (1 byte; a number, not a character)"},
            {"short", "16-bit signed integer (2 bytes, two's complement)"},
            {"unsigned short", "16-bit unsigned integer (2 bytes)"},
            {"int", "32-bit signed integer (4 bytes, two's complement)"},
            {"unsigned int", "32-bit unsigned integer (4 bytes)"},
            {"long", "64-bit signed integer (8 bytes on every target, also Windows; two's complement)"},
            {"unsigned long", "64-bit unsigned integer (8 bytes on every target)"},
            {"float", "32-bit IEEE 754 floating point (4 bytes)"},
            {"double", "64-bit IEEE 754 floating point (8 bytes)"},
            {"char", "one Unicode scalar value, U+0000..U+10FFFF without surrogates (4 bytes, unsigned)"},
            {"bool", "true or false (1 byte)"},
            {"string_view", "borrowed UTF-8 text: a pointer and a length (16 bytes)"},
            {"string", "owned UTF-8 text that can grow (okay.text)"}};
        auto it = info.find(n);
        return it == info.end() ? std::string() : it->second;
    }
    // Hover over a primitive type's name: one word, or either word of `unsigned int`, `signed char`, ...
    std::string PrimitiveHover(Document& d, int line0, int ch) {
        if (!d.native) return "null";
        int line, col;
        std::string lt;
        ToSource(d.text, line0, ch, line, col, lt);
        int ws, we;
        if (!WordAt(lt, col - 1, ws, we)) return "null";
        auto wordFrom = [&](int a, int& b) {
            b = a;
            while (b < static_cast<int>(lt.size()) && IsWordChar(lt[static_cast<std::size_t>(b)])) ++b;
            return lt.substr(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a));
        };
        int e = we;
        std::string w = wordFrom(ws, e);
        std::string name = w;
        if (w == "signed" || w == "unsigned") {  // the word after it
            int a = we;
            while (a < static_cast<int>(lt.size()) && lt[static_cast<std::size_t>(a)] == ' ') ++a;
            int b;
            name = w + " " + wordFrom(a, b);
        } else if (ws > 0) {  // the word before it
            int a = ws;
            while (a > 0 && lt[static_cast<std::size_t>(a - 1)] == ' ') --a;
            int b = a;
            while (b > 0 && IsWordChar(lt[static_cast<std::size_t>(b - 1)])) --b;
            std::string prev = lt.substr(static_cast<std::size_t>(b), static_cast<std::size_t>(a - b));
            if ((prev == "signed" || prev == "unsigned") && a < ws) name = prev + " " + w;
        }
        std::string text = PrimitiveText(name);
        if (text.empty()) return "null";
        return "{\"contents\":{\"kind\":\"markdown\",\"value\":" + Q("```okayscript\n" + name + "\n```\n" + text) + "}}";
    }

    // `type Many<T> = List<T>`, as hover and the outline show an alias.
    static std::string AliasText(const AliasDecl& a) {
        std::string params;
        for (const TypeParam& tp : a.typeParams) params += (params.empty() ? "<" : ", ") + tp.name;
        if (!params.empty()) params += ">";
        return "type " + a.name + params + " = " + TypeRefText(a.target.get());
    }
    // `alias.Name` at a position, read from the text and the imported module's own file: what hover says when the
    // checker has nothing for the word (the statement it is in has a mistake, or the name is one of okay.math's calls
    // the compiler makes itself, which have no declaration: Sqrt and Floor). "" when it is not that.
    std::string ModuleMemberText(Document& d, int line0, int ch) {
        if (!d.native) return "";
        int line, col;
        std::string lt;
        ToSource(d.text, line0, ch, line, col, lt);
        int ws, we;
        if (!WordAt(lt, col - 1, ws, we) || ws < 2 || lt[static_cast<std::size_t>(ws - 1)] != '.') return "";
        int qb = ws - 1;
        while (qb > 0 && IsWordChar(lt[static_cast<std::size_t>(qb - 1)])) --qb;
        const std::string alias = lt.substr(static_cast<std::size_t>(qb), static_cast<std::size_t>(ws - 1 - qb));
        const std::string name = lt.substr(static_cast<std::size_t>(ws), static_cast<std::size_t>(we - ws));
        const ModuleFile* self = d.parsed ? d.parsed.get() : d.good && d.good->program ? d.good->program->files[0].get() : nullptr;
        if (!self) return "";
        for (const ImportDecl& im : self->imports) {
            const std::string a = im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias;
            if (a != alias) continue;
            if (im.path == "okay.math" && (name == "Sqrt" || name == "Floor"))
                return "function " + name + "(double x) -> double   // okay.math; also float (the compiler's own call)";
            std::unique_ptr<ModuleFile> keep;
            const ModuleFile* m = ModuleTree(d, im.path, keep);
            if (!m) return "";
            for (const FuncDecl& f : m->funcs)
                if (f.name == name && f.isPublic) return Signature(f) + "   // " + im.path;
            for (const StructDecl& st : m->structs)
                if (st.name == name && st.isPublic) return StructText(st) + "   // " + im.path;
            for (const GlobalDecl& g : m->globals)
                if (g.name == name && g.isPublic)
                    return std::string(g.isConst ? "const " : "") + (g.type ? TypeRefText(g.type.get()) + " " : std::string()) + g.name + "   // " + im.path;
        }
        return "";
    }

    std::string Hover(Document& d, int line0, int ch) {
        Hit h;
        std::string word;
        if (!Lookup(d, line0, ch, h, word)) {
            const std::string member = ModuleMemberText(d, line0, ch);
            if (!member.empty()) return "{\"contents\":{\"kind\":\"markdown\",\"value\":" + Q("```okayscript\n" + member + "\n```") + "}}";
            return PrimitiveHover(d, line0, ch);
        }
        const Program& P = *d.good->program;
        std::string text;
        switch (h.kind) {
        case Hit::Var: {
            const FuncInfo& f = P.funcs[static_cast<std::size_t>(h.func)];
            const VarInfo& v = f.vars[static_cast<std::size_t>(h.index)];
            bool param = static_cast<std::size_t>(h.index) < f.params.size();
            text = (param ? ModeWord(v.mode) : std::string()) + (v.type ? v.type->name : "?") + " " + v.name +
                   (param ? "   // parameter of " : f.decl && f.decl->generated ? "   // top-level variable (local of the program's main)"
                                                    : "   // local of ") + (f.decl && f.decl->generated && !param ? "" : f.display);
            break;
        }
        case Hit::Func: {
            const FuncInfo& f = P.funcs[static_cast<std::size_t>(h.index)];
            std::string owner = f.methodOf >= 0 ? P.structs[static_cast<std::size_t>(f.methodOf)].name : "";
            text = f.decl ? Signature(*f.decl, owner) : f.display;
            if (f.module != P.files[0]->name) text += "   // " + f.module;
            break;
        }
        case Hit::Global: {
            const GlobalInfo& g = P.globals[static_cast<std::size_t>(h.index)];
            text = (g.type ? g.type->name : "?") + " " + g.name + "   // module variable of " + g.module;
            break;
        }
        case Hit::Const: {
            const ConstInfo& c = P.consts[static_cast<std::size_t>(h.index)];
            // a constant of a type of at most 64 bits: its value fits a long long, or an unsigned one above it
            std::string value = c.isFloat                                   ? std::to_string(c.fvalue)
                                : c.value >= 0 && c.value > (__int128)INT64_MAX ? std::to_string(static_cast<unsigned long long>(c.value))
                                                                                : std::to_string(static_cast<long long>(c.value));
            text = "const " + (c.type && !c.untyped ? c.type->name + " " : std::string()) + c.name + " = " + value +
                   (c.untyped ? "   // no type: like a literal, it takes the type where it is used" : "");
            break;
        }
        case Hit::Struct: {
            const StructInfo& s = P.structs[static_cast<std::size_t>(h.index)];
            if (s.templ >= 0 && s.state == 2) {  // a copy of a generic (design note 123): its fields as laid out
                text = CopyText(P, s);
                break;
            }
            text = s.decl ? StructText(*s.decl) : "struct " + s.name;
            if (s.type && s.state == 2 && s.isClass)  // a reference to an object on the heap (design note 38)
                text += "   // a reference (8 bytes) to an object of " + std::to_string(s.objSize) + " bytes";
            else if (s.type && s.state == 2)
                text += "   // " + std::to_string(s.type->size) + " bytes";
            break;
        }
        case Hit::Enum: {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(h.index)];
            text = e.decl ? EnumText(*e.decl) : "enum " + e.name;
            break;
        }
        case Hit::Field: {
            const StructInfo& s = P.structs[static_cast<std::size_t>(h.index)];
            // a generic struct's own declaration has no laid-out fields (each instance has): the field as written
            if (h.sub < 0 || static_cast<std::size_t>(h.sub) >= s.fields.size()) {
                if (s.decl)
                    for (const FieldDecl& fd : s.decl->fields)
                        if (fd.name == word) text = TypeRefText(fd.type.get()) + " " + s.name + "." + fd.name;
                if (text.empty()) return "null";
                break;
            }
            const FieldInfo& f = s.fields[static_cast<std::size_t>(h.sub)];
            text = (f.type ? f.type->name : "?") + " " + s.name + "." + f.name + "   // offset " + std::to_string(f.offset);
            break;
        }
        case Hit::Variant: {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(h.index)];
            if (e.decl && h.sub >= 0 && static_cast<std::size_t>(h.sub) < e.decl->variants.size())
                text = VariantText(*e.decl, e.decl->variants[static_cast<std::size_t>(h.sub)]);
            else
                text = e.name + "." + word;
            break;
        }
        case Hit::Module:
            text = "module " + (h.index >= 0 ? P.files[static_cast<std::size_t>(h.index)]->name : word);
            break;
        case Hit::TypeOnly: text = (h.type ? h.type->name : "?") + " " + word; break;
        case Hit::Alias: text = AliasText(P.files[0]->aliases[static_cast<std::size_t>(h.index)]); break;
        case Hit::LoopName:
            text = word + ": loop   // `break " + word + "` leaves this loop, `continue " + word + "` starts its next turn";
            break;
        default: return "null";
        }
        return "{\"contents\":{\"kind\":\"markdown\",\"value\":" + Q("```okayscript\n" + text + "\n```") + "}}";
    }

    // A copy of a generic struct as the compiler laid it out: its name with the type arguments, each field's type and
    // offset (from the object's start for a class: its 16-byte header comes first), and the size.
    static std::string CopyText(const Program& P, const StructInfo& s) {
        const StructInfo& t = P.structs[static_cast<std::size_t>(s.templ)];
        std::string out = std::string(s.isClass ? "class " : "struct ") + s.name + " {   // a copy of " +
                          (t.decl ? t.decl->name + TypeParams(t.decl->typeParams) : t.name) + "\n";
        for (const FieldInfo& f : s.fields)
            out += "    " + (f.type ? f.type->name : std::string("?")) + " " + f.name + "   // offset " +
                   std::to_string(f.offset) + ", " + std::to_string(f.type ? f.type->size : 0) + " bytes\n";
        out += "}   // ";
        if (s.isClass) out += "a reference (8 bytes) to an object of " + std::to_string(s.objSize) + " bytes";
        else out += std::to_string(s.type ? s.type->size : 0) + " bytes";
        return out;
    }

    int FileOfStruct(const Program& P, int sid) {
        const StructInfo& s = P.structs[static_cast<std::size_t>(sid)];
        return FileOfModule(P, s.module);
    }

    std::string Definition(Document& d, int line0, int ch) {
        Hit h;
        std::string word;
        if (!Lookup(d, line0, ch, h, word)) return "null";
        const FrontendResult& r = *d.good;
        const Program& P = *r.program;
        switch (h.kind) {
        case Hit::Var: {
            const FuncInfo& f = P.funcs[static_cast<std::size_t>(h.func)];
            const FuncDecl& fd = *f.decl;
            const VarInfo& v = f.vars[static_cast<std::size_t>(h.index)];
            std::size_t shift = f.params.size() >= fd.params.size() ? f.params.size() - fd.params.size() : 0;
            if (static_cast<std::size_t>(h.index) < f.params.size()) {
                if (static_cast<std::size_t>(h.index) < shift) return Location(r, f.file, fd.line, fd.col, fd.name);  // `this`
                const Param& p = fd.params[static_cast<std::size_t>(h.index) - shift];
                return Location(r, f.file, p.line, p.col, p.name);
            }
            int line, col;
            if (VarDeclFinder(h.index).Run(fd, line, col)) return Location(r, f.file, line, col, v.name);
            return Location(r, f.file, v.line, 1, v.name);
        }
        case Hit::Func: {
            const FuncInfo& f = P.funcs[static_cast<std::size_t>(h.index)];
            if (!f.decl) return "null";
            return Location(r, f.file, f.decl->line, f.decl->col, f.decl->name);
        }
        case Hit::Global: {
            const GlobalInfo& g = P.globals[static_cast<std::size_t>(h.index)];
            return g.decl ? Location(r, g.file, g.decl->line, g.decl->col, g.name) : "null";
        }
        case Hit::Const: {
            const ConstInfo& c = P.consts[static_cast<std::size_t>(h.index)];
            return c.decl ? Location(r, c.file, c.decl->line, c.decl->col, c.name) : "null";
        }
        case Hit::Struct: {
            const StructInfo& s = P.structs[static_cast<std::size_t>(h.index)];
            return s.decl ? Location(r, FileOfStruct(P, h.index), s.decl->line, s.decl->col, s.decl->name) : "null";
        }
        case Hit::Enum: {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(h.index)];
            return e.decl ? Location(r, FileOfModule(P, e.module), e.decl->line, e.decl->col, e.decl->name) : "null";
        }
        case Hit::Field: {
            const StructInfo& s = P.structs[static_cast<std::size_t>(h.index)];
            const std::string name = h.sub >= 0 && static_cast<std::size_t>(h.sub) < s.fields.size()
                                         ? s.fields[static_cast<std::size_t>(h.sub)].name
                                         : word;  // a generic struct's own declaration: the field as written
            if (s.decl)
                for (const FieldDecl& f : s.decl->fields)
                    if (f.name == name) return Location(r, FileOfStruct(P, h.index), f.line, f.col, f.name);
            return "null";
        }
        case Hit::Variant: {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(h.index)];
            if (e.decl && h.sub >= 0 && static_cast<std::size_t>(h.sub) < e.decl->variants.size()) {
                const VariantDecl& v = e.decl->variants[static_cast<std::size_t>(h.sub)];
                return Location(r, FileOfModule(P, e.module), v.line, v.col, v.name);
            }
            return "null";
        }
        case Hit::Module:
            if (h.index < 0) return "null";
            return Location(r, h.index, P.files[static_cast<std::size_t>(h.index)]->line,
                            P.files[static_cast<std::size_t>(h.index)]->col, "module");
        case Hit::LoopName: return h.line > 0 ? Location(r, 0, h.line, h.col, word) : "null";
        case Hit::Alias: {
            const AliasDecl& a = P.files[0]->aliases[static_cast<std::size_t>(h.index)];
            return Location(r, 0, a.line, a.col, a.name);
        }
        default: return "null";
        }
    }

    // ---- completion

    struct Item {
        std::string label;
        int kind;
        std::string detail;
    };

    static void AddTree(const ModuleFile& m, bool onlyPublic, std::vector<Item>& out) {
        for (const FuncDecl& f : m.funcs)
            if (!onlyPublic || f.isPublic) out.push_back({f.name, 3, Signature(f)});
        for (const StructDecl& s : m.structs)
            if (!onlyPublic || s.isPublic) out.push_back({s.name, s.isClass ? 7 : 22, StructWord(s) + " " + s.name + TypeParams(s.typeParams)});
        for (const EnumDecl& e : m.enums)
            if (!onlyPublic || e.isPublic) out.push_back({e.name, 13, "enum " + e.name + TypeParams(e.typeParams)});
        for (const GlobalDecl& g : m.globals)
            if (!onlyPublic || g.isPublic)
                out.push_back({g.name, g.isConst ? 21 : 6,
                               std::string(g.isConst ? "const " : "") + (g.type ? TypeRefText(g.type.get()) + " " : "") + g.name});
    }

    // The parsed tree of a module the document imports: from the last check, the standard library, or the disk.
    const ModuleFile* ModuleTree(Document& d, const std::string& module, std::unique_ptr<ModuleFile>& keep) {
        if (d.good && d.good->program)
            for (const auto& f : d.good->program->files)
                if (f->name == module) return f.get();
        if (const ModuleFile* s = StdTree(module)) return s;
        std::string rel = module;
        for (char& c : rel)
            if (c == '.') c = '/';
        std::string text;
        if (ReadFileFromDisk(DirectoryOf(d.path) + rel + ".okay", text)) {
            try {
                keep = std::make_unique<ModuleFile>(ParseModule(text, rel));
                return keep.get();
            } catch (...) {
            }
        }
        return nullptr;
    }

    // The members of a value of type `t` that code in function `at` may use (design note 75: what is private to
    // another type, or internal to another module, is not offered).
    static void TypeMembers(const Program& P, const Type* t, std::vector<Item>& out, const FuncInfo* at) {
        if (!t) return;
        if (t->kind == Type::Kind::Struct && t->structId >= 0) {
            const StructInfo& s = P.structs[static_cast<std::size_t>(t->structId)];
            const std::string useModule = at ? at->module : P.files[0]->name;
            const int useMethodOf = at ? at->methodOf : -1;
            for (std::size_t k = 0; k < s.fields.size(); ++k) {
                const FieldInfo& f = s.fields[k];
                if (s.decl && k < s.decl->fields.size() &&
                    !MemberSeen(P, t->structId, s.decl->fields[k].vis, s.module, useModule, useMethodOf))
                    continue;
                out.push_back({f.name, 5, (f.type ? f.type->name : "?") + " " + f.name});
            }
            if (s.decl)
                for (const PropertyDecl& p : s.decl->props) {
                    bool seen = false;  // offered when one of its accessors may be used here
                    for (const char* acc : {"get_", "set_"}) {
                        auto m = s.methods.find(acc + p.name);
                        if (m != s.methods.end() && MemberSeen(P, t->structId, P.funcs[static_cast<std::size_t>(m->second)].decl->vis,
                                                               P.funcs[static_cast<std::size_t>(m->second)].module, useModule,
                                                               useMethodOf))
                            seen = true;
                    }
                    if (seen) out.push_back({p.name, 10, PropertyText(p)});  // 10: Property
                }
            for (const auto& m : s.methods) {
                if (m.first == "Init" || m.first == "Cleanup") continue;  // they run by themselves, never called by name
                const FuncInfo& f = P.funcs[static_cast<std::size_t>(m.second)];
                if (f.decl && !f.decl->propertyOf.empty()) continue;  // a property's accessor: offered as the property
                if (f.decl && f.defaultOf < 0 && !MemberSeen(P, t->structId, f.decl->vis, f.module, useModule, useMethodOf))
                    continue;
                out.push_back({m.first, 2, f.decl ? Signature(*f.decl, s.name) : m.first});
            }
        } else if (t->kind == Type::Kind::Str) {
            out.push_back({"length", 10, "unsigned long length   // bytes"});
            out.push_back({"find", 2, "function find(string_view t) -> long"});
            out.push_back({"startsWith", 2, "function startsWith(string_view t) -> bool"});
            out.push_back({"endsWith", 2, "function endsWith(string_view t) -> bool"});
        } else if (t->kind == Type::Kind::Array || t->kind == Type::Kind::Slice) {
            out.push_back({"length", 10, "unsigned long length"});
        }
    }

    // The function of the last checked program whose declaration is the nearest above `line`.
    static const FuncInfo* EnclosingFunc(const Program& P, int line) {
        const FuncInfo* best = nullptr;
        for (const FuncInfo& f : P.funcs)
            if (f.file == 0 && f.decl && f.checked && !f.isGeneric && f.decl->line <= line &&
                (!best || f.decl->line > best->decl->line))
                best = &f;
        return best;
    }
    static const VarInfo* FindVar(const FuncInfo* f, const std::string& name, int line) {
        if (!f) return nullptr;
        const VarInfo* best = nullptr;
        for (std::size_t i = 0; i < f->vars.size(); ++i) {
            const VarInfo& v = f->vars[i];
            if (v.name == name && (i < f->params.size() || v.line <= line)) best = &v;
        }
        return best;
    }

    std::string Completion(Document& d, int line0, int ch) {
        int line, col;
        std::string lt;
        ToSource(d.text, line0, ch, line, col, lt);
        std::vector<Item> items;
        if (!d.native) {
            // a script: the script language's own completion (Complete.cpp)
            for (const CompletionItem& c : CompleteAt(d.text, line, col)) {
                int kind = 6;
                switch (c.kind) {
                case CompletionItem::Kind::Keyword: kind = 14; break;
                case CompletionItem::Kind::Function: kind = 3; break;
                case CompletionItem::Kind::Class: kind = 7; break;
                case CompletionItem::Kind::Field: kind = 5; break;
                case CompletionItem::Kind::Method: kind = 2; break;
                case CompletionItem::Kind::Event: kind = 23; break;
                case CompletionItem::Kind::Module: kind = 9; break;
                default: break;
                }
                items.push_back({c.label, kind, c.detail});
            }
            return ItemsJson(items, "");
        }
        // the word being typed, and what is before a '.' in front of it
        int b = std::min(col - 1, static_cast<int>(lt.size()));
        int start = b;
        while (start > 0 && IsWordChar(lt[static_cast<std::size_t>(start - 1)])) --start;
        std::string prefix = lt.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(b - start));
        std::vector<std::string> chain;  // `a.b.` -> a, b
        int k = start;
        while (k > 0 && lt[static_cast<std::size_t>(k - 1)] == '.') {
            int e = k - 1, s = e;
            while (s > 0 && IsWordChar(lt[static_cast<std::size_t>(s - 1)])) --s;
            if (s == e) break;
            chain.insert(chain.begin(), lt.substr(static_cast<std::size_t>(s), static_cast<std::size_t>(e - s)));
            k = s;
        }
        const Program* P = d.good && d.good->program ? d.good->program.get() : nullptr;
        const ModuleFile* self = d.parsed ? d.parsed.get() : P ? P->files[0].get() : nullptr;
        std::string head = lt.substr(0, static_cast<std::size_t>(start));
        std::size_t firstWord = head.find_first_not_of(" \t");
        if (firstWord != std::string::npos && head.compare(firstWord, 7, "import ") == 0) {
            // import: the standard library's modules
            for (const StdFile& f : StdFiles()) {
                std::string m = std::string("okay.") + f.name;
                m.resize(m.size() - 5);
                for (char& c : m)
                    if (c == '/') c = '.';
                std::string typed;
                for (const std::string& c : chain) typed += c + ".";
                if (m.compare(0, typed.size(), typed) == 0 && m.size() > typed.size()) {
                    std::string rest = m.substr(typed.size());
                    items.push_back({rest, 9, "module " + m});
                }
            }
            return ItemsJson(items, prefix);
        }
        if (!chain.empty()) {
            // after `alias.`: a module's public names
            if (self && chain.size() == 1)
                for (const ImportDecl& im : self->imports) {
                    std::string a = im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias;
                    if (a != chain[0]) continue;
                    std::unique_ptr<ModuleFile> keep;
                    if (const ModuleFile* m = ModuleTree(d, im.path, keep)) AddTree(*m, true, items);
                    if (im.path == "okay.math") {  // the compiler's own okay.math calls (Check.cpp, kMathSqrt, kMathFloor)
                        items.push_back({"Sqrt", 3, "function Sqrt(double x) -> double   // also float"});
                        items.push_back({"Floor", 3, "function Floor(double x) -> double   // also float"});
                        // design note 116.5: the whole-number intrinsics
                        items.push_back({"AddOverflows", 3, "function AddOverflows<T: Integer>(T a, T b) -> bool   // also Sub, Mul, Div"});
                        items.push_back({"SubOverflows", 3, "function SubOverflows<T: Integer>(T a, T b) -> bool"});
                        items.push_back({"MulOverflows", 3, "function MulOverflows<T: Integer>(T a, T b) -> bool"});
                        items.push_back({"DivOverflows", 3, "function DivOverflows<T: Integer>(T a, T b) -> bool"});
                        // design note 116.7: the bit functions
                        items.push_back({"CountOnes", 3, "function CountOnes<T: Integer>(T x) -> int   // how many bits are 1"});
                        items.push_back({"LeadingZeros", 3, "function LeadingZeros<T: Integer>(T x) -> int   // the width for 0"});
                        items.push_back({"TrailingZeros", 3, "function TrailingZeros<T: Integer>(T x) -> int   // the width for 0"});
                        items.push_back({"RotateLeft", 3, "function RotateLeft<T: Integer>(T x, int n) -> T   // n modulo the width"});
                        items.push_back({"RotateRight", 3, "function RotateRight<T: Integer>(T x, int n) -> T"});
                        items.push_back({"SwapBytes", 3, "function SwapBytes<T: Integer>(T x) -> T   // the bytes in the opposite order"});
                        items.push_back({"MinValue", 3, "function MinValue<T: Integer>() -> T"});
                        items.push_back({"MaxValue", 3, "function MaxValue<T: Integer>() -> T"});
                        items.push_back({"Narrow", 3, "function Narrow<To: Integer>(x) -> To?   // None when x is not a value of To"});
                    }
                    return ItemsJson(items, prefix);
                }
            // after `Enum.`: its cases
            if (self && chain.size() == 1)
                for (const EnumDecl& e : self->enums)
                    if (e.name == chain[0]) {
                        for (const VariantDecl& v : e.variants) items.push_back({v.name, 20, VariantText(e, v)});
                        return ItemsJson(items, prefix);
                    }
            // after `value.`: the members of its type (from the last check)
            if (P) {
                const FuncInfo* f = EnclosingFunc(*P, line);
                const VarInfo* v = FindVar(f, chain[0], line);
                const Type* t = v ? v->type : nullptr;
                if (!t)
                    for (const GlobalInfo& g : P->globals)
                        if (g.name == chain[0] && g.module == P->files[0]->name) t = g.type;
                for (std::size_t i = 1; i < chain.size() && t; ++i) {
                    const Type* next = nullptr;
                    if (t->kind == Type::Kind::Struct && t->structId >= 0)
                        for (const FieldInfo& fi : P->structs[static_cast<std::size_t>(t->structId)].fields)
                            if (fi.name == chain[i]) next = fi.type;
                    t = next;
                }
                TypeMembers(*P, t, items, f);
            }
            return ItemsJson(items, prefix);
        }
        // names in scope: locals and parameters, the file's names, imports, the prelude, keywords and types
        if (P) {
            const FuncInfo* f = EnclosingFunc(*P, line);
            if (f)
                for (std::size_t i = 0; i < f->vars.size(); ++i) {
                    const VarInfo& v = f->vars[i];
                    bool param = i < f->params.size();
                    if (v.ctorField) continue;  // hidden (design note 22.1, "Fields a constructor sets")
                    if (param || v.line <= line)
                        items.push_back({v.name, 6, (v.type ? v.type->name : "?") + " " + v.name + (param ? "   // parameter" : "")});
                }
        }
        if (self) {
            AddTree(*self, false, items);
            for (const ImportDecl& im : self->imports)
                items.push_back({im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias, 9, "module " + im.path});
        }
        if (const ModuleFile* core = StdTree("okay.core")) {
            AddTree(*core, true, items);
            for (const ImportDecl& im : core->imports)
                if (const ModuleFile* m = StdTree(im.path)) AddTree(*m, true, items);
        }
        items.push_back({"print", 3, "function print(value)   // a number, bool, char or string_view"});
        static const char* const words[] = {"module", "import", "as", "public", "private", "internal", "struct", "enum", "unsafe", "const", "var",
                                            "if", "else", "while", "for", "foreach", "in", "switch", "case", "default",
                                            "match", "return", "break", "continue", "extern", "export", "ref", "own",
                                            "try", "catch", "throw", "throws", "do", "repeat", "until", "interface", "extend",
                                            "function", "constructor", "destructor", "get", "set",
                                            "this", "true", "false"};
        for (const char* w : words) items.push_back({w, 14, "keyword"});
        static const char* const types[] = {"signed char", "short", "int", "long", "unsigned char", "unsigned short",
                                            "unsigned int", "unsigned long", "float", "double", "bool", "char",
                                            "string", "string_view", "void", "ptr"};
        for (const char* t : types) items.push_back({t, 25, "type"});
        return ItemsJson(items, prefix);
    }

    // Matching items (the typed prefix, case ignored), each label once, as a CompletionItem array.
    static std::string ItemsJson(const std::vector<Item>& items, const std::string& prefix) {
        std::set<std::string> seen;
        std::string out = "[";
        for (const Item& it : items) {
            if (it.label.size() < prefix.size()) continue;
            bool match = true;
            for (std::size_t i = 0; i < prefix.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(it.label[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
                    match = false;
            if (!match || !seen.insert(it.label).second) continue;
            if (out.size() > 1) out += ",";
            out += "{\"label\":" + Q(it.label) + ",\"kind\":" + std::to_string(it.kind) + ",\"detail\":" + Q(it.detail) + "}";
        }
        return out + "]";
    }

    // ---- document symbols

    static std::string Symbol(const std::string& text, const std::string& name, const std::string& detail, int kind, int line,
                              int col, const std::string& children) {
        const std::string lt = LineAt(text, line);
        std::string range = RangeJson(line - 1, Utf16Col(lt, col - 1), Utf16Col(lt, col - 1 + static_cast<int>(name.size())));
        std::string s = "{\"name\":" + Q(name) + ",\"detail\":" + Q(detail) + ",\"kind\":" + std::to_string(kind) +
                        ",\"range\":" + range + ",\"selectionRange\":" + range;
        if (!children.empty()) s += ",\"children\":[" + children + "]";
        return s + "}";
    }

    // ---- formatting (textDocument/formatting, Format.hpp): the whole text replaced by `okayscript fmt`'s layout

    std::string Formatting(Document& d, int& code, std::string& error) {
        FormatResult f = FormatSource(d.text);
        if (!f.ok) {
            code = -32803;  // RequestFailed
            error = "not formatted: " + f.why;
            return "";
        }
        if (f.text == d.text) return "[]";
        // from the start to past the last line (a range may end after the document's end: the specification allows it)
        return "[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":" +
               std::to_string(LineCount(d.text)) + ",\"character\":0}},\"newText\":" + Q(f.text) + "}]";
    }

    // ---- rename (textDocument/prepareRename, textDocument/rename)
    //
    // What is renamed is found the way go-to-definition finds it: every whole-word place of the old name in a file is
    // looked up in that file's checked program (Finder), and the places that mean the same declaration change. Comments,
    // strings and other names that are only spelled the same stay. A variable or parameter changes in its own file; a
    // function, method, struct, class, enum, case, field, constant or module variable in every OkayScript file of the
    // project (the document's folder and the folders under it, open documents as the editor has them). A name of the
    // standard library is not renamed. The new name must be a name (not a keyword) that nothing in the same place
    // already has; and after the change every file of the project must still check cleanly, else nothing changes.

    struct SymbolId {
        Hit::Kind kind = Hit::None;
        std::string module, owner, name;
        int func = -1, var = -1;  // Var: in the document's own program
        bool operator==(const SymbolId& o) const {
            return kind == o.kind && module == o.module && owner == o.owner && name == o.name && func == o.func &&
                   var == o.var;
        }
    };

    static std::string BaseName(const std::string& n) { return n.substr(0, n.find('<')); }

    // The declaration a hit names, the same in every program that has it; kind None when it can't be renamed.
    static SymbolId IdOf(const Program& P, const Hit& h) {
        SymbolId id;
        auto structOf = [&](int sid) -> const StructInfo& {
            const StructInfo& s = P.structs[static_cast<std::size_t>(sid)];
            return s.templ >= 0 ? P.structs[static_cast<std::size_t>(s.templ)] : s;
        };
        auto enumOf = [&](int eid) -> const EnumInfo& {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(eid)];
            return e.templ >= 0 ? P.enums[static_cast<std::size_t>(e.templ)] : e;
        };
        switch (h.kind) {
        case Hit::Var:
            id.func = h.func;
            id.var = h.index;
            id.name = P.funcs[static_cast<std::size_t>(h.func)].vars[static_cast<std::size_t>(h.index)].name;
            if (id.name == "this") return SymbolId();
            break;
        case Hit::Func: {
            const FuncInfo& f = P.funcs[static_cast<std::size_t>(h.index)];
            if (!f.decl || f.decl->generated || f.name == "main" || f.decl->name == "Init" || f.decl->name == "Cleanup")
                return SymbolId();
            id.module = f.module;
            id.name = BaseName(f.decl->name);
            if (f.methodOf >= 0) id.owner = BaseName(structOf(f.methodOf).name);
            break;
        }
        case Hit::Global:
            id.module = P.globals[static_cast<std::size_t>(h.index)].module;
            id.name = P.globals[static_cast<std::size_t>(h.index)].name;
            break;
        case Hit::Const:
            id.module = P.consts[static_cast<std::size_t>(h.index)].module;
            id.name = P.consts[static_cast<std::size_t>(h.index)].name;
            break;
        case Hit::Struct:
            id.module = structOf(h.index).module;
            id.name = BaseName(structOf(h.index).name);
            break;
        case Hit::Enum:
            id.module = enumOf(h.index).module;
            id.name = BaseName(enumOf(h.index).name);
            break;
        case Hit::Field: {
            const StructInfo& s = P.structs[static_cast<std::size_t>(h.index)];
            if (h.sub < 0 || static_cast<std::size_t>(h.sub) >= s.fields.size()) return SymbolId();
            id.module = structOf(h.index).module;
            id.owner = BaseName(structOf(h.index).name);
            id.name = s.fields[static_cast<std::size_t>(h.sub)].name;
            break;
        }
        case Hit::Variant: {
            const EnumInfo& e = P.enums[static_cast<std::size_t>(h.index)];
            if (h.sub < 0 || static_cast<std::size_t>(h.sub) >= e.variants.size()) return SymbolId();
            id.module = enumOf(h.index).module;
            id.owner = BaseName(enumOf(h.index).name);
            id.name = e.variants[static_cast<std::size_t>(h.sub)].name;
            break;
        }
        default: return SymbolId();
        }
        id.kind = h.kind;
        return id;
    }

    // The places (1-based line, byte column) of `id` in the program's first file, whose text is `text`.
    static std::vector<std::pair<int, int>> PlacesOf(const Program& P, const std::string& text, const SymbolId& id) {
        std::vector<std::pair<int, int>> out;
        const std::string& w = id.name;
        int line = 1;
        std::size_t lineStart = 0;
        for (std::size_t i = 0; i + w.size() <= text.size(); ++i) {
            if (text[i] == '\n') {
                ++line;
                lineStart = i + 1;
                continue;
            }
            if (text.compare(i, w.size(), w) != 0) continue;
            if (i > 0 && IsWordChar(text[i - 1])) continue;
            if (i + w.size() < text.size() && IsWordChar(text[i + w.size()])) continue;
            const int col = static_cast<int>(i - lineStart) + 1;
            Hit h = Finder(P, line, col).Run();
            if (h.kind != Hit::None && IdOf(P, h) == id) out.push_back({line, col});
        }
        return out;
    }

    static bool IsKeyword(const std::string& w) {
        static const std::set<std::string> words = {
            "module", "import", "function", "return", "if", "else", "while", "for", "foreach", "in", "match", "switch",
            "case", "default", "break", "continue", "var", "const", "struct", "class", "shareable", "enum", "interface",
            "public", "unsafe", "extern", "export", "true", "false", "null", "None", "this", "ref", "own", "weak",
            "throw", "throws", "try", "catch", "new", "when", "is", "as", "with", "from", "defer", "spawn", "async",
            "await", "yield", "and", "or", "not", "extend", "attribute", "constructor", "destructor", "Self", "repeat",
            "until", "int", "long", "short", "char", "bool", "float", "double", "string", "string_view", "void",
            "signed", "unsigned", "ptr", "List", "Map", "Box", "operator", "type", "let", "static"};
        return words.count(w) > 0;
    }
    static bool IsName(const std::string& w) {
        if (w.empty() || !(std::isalpha(static_cast<unsigned char>(w[0])) || w[0] == '_')) return false;
        for (char c : w)
            if (!IsWordChar(c)) return false;
        return true;
    }

    // One OkayScript file of the project, checked as `okayscript check` would (a module file without `main` as an
    // object), with the editor's text of open documents.
    struct ProjectFile {
        std::string path, uri, text;
        std::unique_ptr<FrontendResult> r;
        bool ok() const { return r && r->status == 0 && r->program; }
    };

    ReadSource EditorRead(const std::map<std::string, std::string>* over = nullptr) {
        return [this, over](const std::string& path, std::string& text) {
            if (over) {
                auto it = over->find(path);
                if (it != over->end()) {
                    text = it->second;
                    return true;
                }
            }
            for (const auto& kv : docs_)
                if (kv.second->path == path) {
                    text = kv.second->text;
                    return true;
                }
            return ReadFileFromDisk(path, text);
        };
    }

    static std::unique_ptr<FrontendResult> CheckFile(const std::string& path, const std::string& text, const ReadSource& read) {
        auto r = std::make_unique<FrontendResult>();
        try {
            *r = CheckSource(path, text, HostTarget(), false, read);
            if (r->status != 0 && r->code == "OS2014") *r = CheckSource(path, text, HostTarget(), true, read);
        } catch (const std::exception& e) {
            r->status = 70;
            r->message = e.what();
        }
        return r;
    }

    static void ListOkayFiles(const std::string& dir, int depth, std::vector<std::string>& out) {
        if (depth > 8) return;
#ifdef _WIN32
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((dir + "*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        std::vector<std::pair<std::string, bool>> names;
        do names.push_back({fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
        while (FindNextFileA(h, &fd));
        FindClose(h);
        const std::string sep = "\\";
#else
        std::vector<std::pair<std::string, bool>> names;
        if (DIR* d = opendir(dir.c_str())) {
            while (dirent* e = readdir(d)) {
                struct stat st;
                std::string p = dir + e->d_name;
                names.push_back({e->d_name, stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)});
            }
            closedir(d);
        }
        const std::string sep = "/";
#endif
        std::sort(names.begin(), names.end());
        for (const auto& n : names) {
            if (n.first.empty() || n.first[0] == '.') continue;
            if (n.second) ListOkayFiles(dir + n.first + sep, depth + 1, out);
            else if (n.first.size() > 5 && n.first.compare(n.first.size() - 5, 5, ".okay") == 0) out.push_back(dir + n.first);
        }
    }

    // The document first, then the other native OkayScript files of its folder and the folders under it.
    std::vector<ProjectFile> ProjectFiles(Document& d) {
        std::vector<ProjectFile> out;
        std::set<std::string> seen;
        auto add = [&](const std::string& path) {
            if (!seen.insert(path).second) return;
            ProjectFile pf;
            pf.path = path;
            pf.uri = PathToUri(path);
            bool open = false;
            for (const auto& kv : docs_)
                if (kv.second->path == path) {
                    pf.uri = kv.first;
                    pf.text = kv.second->text;
                    open = true;
                }
            if (!open && !ReadFileFromDisk(path, pf.text)) return;
            if (!IsModuleSource(pf.text) && !NativeProgram(path)) return;  // an engine script: the VM's language
            out.push_back(std::move(pf));
        };
        add(d.path);
        std::vector<std::string> files;
        const std::string dir = DirectoryOf(d.path);
        ListOkayFiles(dir.empty() ? "./" : dir, 0, files);
        for (const std::string& f : files) add(f);
        for (const auto& kv : docs_)
            if (kv.second->native) add(kv.second->path);
        const ReadSource read = EditorRead();
        for (ProjectFile& pf : out) pf.r = CheckFile(pf.path, pf.text, read);
        return out;
    }

    // What can be renamed at a position: the declaration and the word's range; false (and why) when nothing can.
    bool RenameTarget(Document& d, int line0, int ch, SymbolId& id, std::string& range, std::string& why) {
        Hit h;
        std::string word;
        if (d.native && d.good && !d.clean) {
            why = "the file has a mistake; fix it first";
            return false;
        }
        if (!Lookup(d, line0, ch, h, word)) {
            why = d.native && !d.good ? "the file has a mistake; fix it first" : "there is no name here that can be renamed";
            return false;
        }
        const Program& P = *d.good->program;
        id = IdOf(P, h);
        if (id.kind == Hit::None || id.name != word) {
            why = "`" + word + "` can't be renamed (only variables, parameters, functions, methods, structs, classes, "
                  "enums, cases, fields, constants and module variables can)";
            return false;
        }
        if (id.kind != Hit::Var && IsLibraryModule(id.module)) {
            why = "`" + word + "` belongs to the standard library (" + id.module + ") and can't be renamed";
            return false;
        }
        int line, col;
        std::string lt;
        ToSource(d.text, line0, ch, line, col, lt);
        int ws, we;
        WordAt(lt, col - 1, ws, we);
        range = RangeJson(line0, Utf16Col(lt, ws), Utf16Col(lt, we));
        return true;
    }

    std::string PrepareRename(Document& d, int line0, int ch, int& code, std::string& error) {
        SymbolId id;
        std::string range, why;
        if (!RenameTarget(d, line0, ch, id, range, why)) {
            code = -32803;
            error = why;
            return "";
        }
        return "{\"range\":" + range + ",\"placeholder\":" + Q(id.name) + "}";
    }

    // Names a module declares at the top level, and the members of one struct or enum of it.
    static bool ModuleHas(const ModuleFile& m, const std::string& n) {
        for (const FuncDecl& f : m.funcs)
            if (f.name == n) return true;
        for (const StructDecl& s : m.structs)
            if (s.name == n) return true;
        for (const EnumDecl& e : m.enums)
            if (e.name == n) return true;
        for (const GlobalDecl& g : m.globals)
            if (g.name == n) return true;
        for (const ImportDecl& im : m.imports)
            if ((im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias) == n) return true;
        return false;
    }
    static bool OwnerHas(const ModuleFile& m, const std::string& owner, const std::string& n) {
        for (const StructDecl& s : m.structs) {
            if (s.name != owner) continue;
            for (const FieldDecl& f : s.fields)
                if (f.name == n) return true;
            for (const FuncDecl& f : s.methods)
                if (f.name == n) return true;
        }
        for (const EnumDecl& e : m.enums) {
            if (e.name != owner) continue;
            for (const VariantDecl& v : e.variants)
                if (v.name == n) return true;
        }
        return false;
    }

    std::string Rename(Document& d, int line0, int ch, const std::string& newName, int& code, std::string& error) {
        code = -32803;
        SymbolId id;
        std::string range;
        if (!RenameTarget(d, line0, ch, id, range, error)) return "";
        if (!IsName(newName) || IsKeyword(newName)) {
            error = "`" + newName + "` is not a name that can be used (a letter or `_`, then letters, digits or `_`; not a "
                    "keyword or a type's name)";
            return "";
        }
        if (newName == id.name) {
            code = 0;
            return "{\"changes\":{}}";
        }
        const Program& P0 = *d.good->program;
        // the same place already has the new name
        if (id.kind == Hit::Var) {
            const FuncInfo& f = P0.funcs[static_cast<std::size_t>(id.func)];
            for (const VarInfo& v : f.vars)
                if (v.name == newName) {
                    error = "`" + newName + "` is already a variable or parameter of " + f.display;
                    return "";
                }
            if (ModuleHas(*P0.files[0], newName)) {
                error = "`" + newName + "` is already declared in this file";
                return "";
            }
        }
        std::vector<ProjectFile> files =
            id.kind == Hit::Var ? std::vector<ProjectFile>() : ProjectFiles(d);
        if (id.kind != Hit::Var) {
            for (const ProjectFile& pf : files) {
                if (!pf.ok()) continue;
                for (const auto& mf : pf.r->program->files) {
                    if (mf->name != id.module) continue;
                    const bool clash = id.owner.empty() ? ModuleHas(*mf, newName) : OwnerHas(*mf, id.owner, newName);
                    if (clash) {
                        error = "`" + newName + "` is already declared in " +
                                (id.owner.empty() ? "module " + id.module : id.owner);
                        return "";
                    }
                }
            }
        }
        // the places, file by file
        std::map<std::string, std::string> newText;  // path -> text after the change
        std::string changes;
        auto edit = [&](const std::string& uri, const std::string& path, const std::string& text,
                        const std::vector<std::pair<int, int>>& places) {
            if (places.empty()) return;
            std::string edits;
            std::string out = text;
            // byte offsets of the places, last first so earlier offsets stay right
            std::vector<std::size_t> offs;
            for (const auto& p : places) {
                const std::string lt = LineAt(text, p.first);
                edits += std::string(edits.empty() ? "" : ",") + "{\"range\":" +
                         RangeJson(p.first - 1, Utf16Col(lt, p.second - 1),
                                   Utf16Col(lt, p.second - 1 + static_cast<int>(id.name.size()))) +
                         ",\"newText\":" + Q(newName) + "}";
                std::size_t off = 0;
                for (int l = 1; l < p.first; ++l) off = out.find('\n', off) + 1;
                offs.push_back(off + static_cast<std::size_t>(p.second - 1));
            }
            std::sort(offs.rbegin(), offs.rend());
            for (std::size_t o : offs) out.replace(o, id.name.size(), newName);
            newText[path] = out;
            changes += std::string(changes.empty() ? "" : ",") + Q(uri) + ":[" + edits + "]";
        };
        if (id.kind == Hit::Var) {
            edit(d.uri, d.path, d.text, PlacesOf(P0, d.text, id));
        } else {
            for (const ProjectFile& pf : files) {
                if (!pf.ok()) {
                    // a file with a mistake can't be searched: refuse when the name appears in it at all
                    if (pf.text.find(id.name) != std::string::npos) {
                        error = "can't rename: " + pf.path + " has a mistake (" + pf.r->message + "); fix it first";
                        return "";
                    }
                    continue;
                }
                const Program& P = *pf.r->program;
                if (FileOfModule(P, id.module) < 0) continue;  // it does not see the declaration
                // a local or parameter of the new name would take over the renamed name
                if (pf.text.find(id.name) != std::string::npos)
                    for (const FuncInfo& f : P.funcs)
                        if (f.file == 0)
                            for (const VarInfo& v : f.vars)
                                if (v.name == newName && id.owner.empty()) {
                                    error = "`" + newName + "` is already a variable or parameter of " + f.display +
                                            " in " + pf.path;
                                    return "";
                                }
                edit(pf.uri, pf.path, pf.text, PlacesOf(P, pf.text, id));
            }
        }
        // every file must still check cleanly with the change
        const ReadSource read = EditorRead(&newText);
        std::vector<std::pair<std::string, std::string>> recheck;
        if (id.kind == Hit::Var) recheck.push_back({d.path, newText.count(d.path) ? newText[d.path] : d.text});
        for (const ProjectFile& pf : files)
            if (pf.ok()) recheck.push_back({pf.path, newText.count(pf.path) ? newText[pf.path] : pf.text});
        for (const auto& rc : recheck) {
            std::unique_ptr<FrontendResult> r = CheckFile(rc.first, rc.second, read);
            if (r->status != 0) {
                const std::string where = r->errorFile >= 0 && static_cast<std::size_t>(r->errorFile) < r->files.size()
                                              ? r->files[static_cast<std::size_t>(r->errorFile)].path
                                              : rc.first;
                error = "renaming to `" + newName + "` would break " + where + ":" + std::to_string(r->line) + ": " +
                        r->message;
                return "";
            }
        }
        code = 0;
        return "{\"changes\":{" + changes + "}}";
    }

    // ---- references and highlights (textDocument/references, textDocument/documentHighlight): the places rename
    // would change (PlacesOf), listed instead of changed.

    // The places of the name at a position: in this document only (`project` false), or in every native file of
    // its folder tree that checks cleanly and sees the declaration. Each is (uri, text, line, byte column).
    struct Place {
        std::string uri;
        int line0 = 0, start = 0, end = 0;  // protocol units
    };
    std::vector<Place> PlacesAt(Document& d, int line0, int ch, bool project) {
        std::vector<Place> out;
        Hit h;
        std::string word;
        if (!Lookup(d, line0, ch, h, word)) return out;
        const Program& P0 = *d.good->program;
        const SymbolId id = IdOf(P0, h);
        if (id.kind == Hit::None || id.name != word) return out;
        auto add = [&](const std::string& uri, const std::string& text, const std::vector<std::pair<int, int>>& places) {
            for (const auto& pl : places) {
                const std::string lt = LineAt(text, pl.first);
                out.push_back(Place{uri, pl.first - 1, Utf16Col(lt, pl.second - 1),
                                    Utf16Col(lt, pl.second - 1 + static_cast<int>(id.name.size()))});
            }
        };
        add(d.uri, d.text, PlacesOf(P0, d.text, id));
        if (!project || id.kind == Hit::Var) return out;
        for (const ProjectFile& pf : ProjectFiles(d)) {
            if (pf.path == d.path || !pf.ok()) continue;
            if (pf.text.find(id.name) == std::string::npos) continue;
            const Program& P = *pf.r->program;
            if (FileOfModule(P, id.module) < 0) continue;  // it does not see the declaration
            add(pf.uri, pf.text, PlacesOf(P, pf.text, id));
        }
        return out;
    }
    std::string References(Document& d, int line0, int ch, bool withDeclaration) {
        const std::string decl = withDeclaration ? std::string() : Definition(d, line0, ch);
        std::string out = "[";
        bool first = true;
        for (const Place& pl : PlacesAt(d, line0, ch, true)) {
            const std::string loc = "{\"uri\":" + Q(pl.uri) + ",\"range\":" + RangeJson(pl.line0, pl.start, pl.end) + "}";
            if (loc == decl) continue;
            out += (first ? "" : ",") + loc;
            first = false;
        }
        return out + "]";
    }
    std::string Highlights(Document& d, int line0, int ch) {
        std::string out = "[";
        bool first = true;
        for (const Place& pl : PlacesAt(d, line0, ch, false)) {
            out += std::string(first ? "" : ",") + "{\"range\":" + RangeJson(pl.line0, pl.start, pl.end) + ",\"kind\":1}";  // 1: Text
            first = false;
        }
        return out + "]";
    }

    // ---- signature help (textDocument/signatureHelp): the function whose call the cursor is inside, and which of its
    // parameters the cursor is at. Found from the text (the open parenthesis before the cursor, the name before it),
    // because a call that is still being typed does not check.
    static const FuncDecl* FuncIn(const ModuleFile& m, const std::string& name, bool onlyPublic, std::string& owner) {
        for (const FuncDecl& f : m.funcs)
            if (f.name == name && !f.generated && (!onlyPublic || f.isPublic)) return &f;
        for (const StructDecl& st : m.structs)  // `Name(..)`: the constructor
            if (st.name == name && (!onlyPublic || st.isPublic))
                for (const FuncDecl& f : st.methods)
                    if (f.name == "Init") {
                        owner = st.name;
                        return &f;
                    }
        return nullptr;
    }
    std::string SignatureHelp(Document& d, int line0, int ch) {
        if (!d.native) return "null";
        const std::string& t = d.text;
        const std::size_t cursor = OffsetOf(t, line0, ch);
        // back to the parenthesis that is open at the cursor, counting the commas on the way
        int depth = 0, commas = 0;
        std::size_t i = cursor;
        bool found = false;
        for (int steps = 0; i > 0 && steps < 4000; --i, ++steps) {
            const char c = t[i - 1];
            if (c == ')' || c == ']' || c == '}') {
                ++depth;
            } else if (c == '(' || c == '[' || c == '{') {
                if (depth == 0) {
                    found = c == '(';
                    break;
                }
                --depth;
            } else if (c == ',' && depth == 0) {
                ++commas;
            } else if (c == ';' && depth == 0) {
                break;
            }
        }
        if (!found) return "null";
        std::size_t e = i - 1;  // the '('
        while (e > 0 && t[e - 1] == ' ') --e;
        std::size_t b = e;
        while (b > 0 && IsWordChar(t[b - 1])) --b;
        if (b == e) return "null";
        const std::string name = t.substr(b, e - b);
        std::string base;
        if (b > 0 && t[b - 1] == '.') {
            std::size_t qb = b - 1;
            while (qb > 0 && IsWordChar(t[qb - 1])) --qb;
            base = t.substr(qb, b - 1 - qb);
        }
        const FuncDecl* f = nullptr;
        std::string owner;
        // 1. what the checker says the name is (a method call on a value needs its type)
        if (d.good && d.good->program) {
            int line = 1;
            std::size_t ls = 0;
            for (std::size_t k = 0; k < b; ++k)
                if (t[k] == '\n') {
                    ++line;
                    ls = k + 1;
                }
            Hit h = Finder(*d.good->program, line, static_cast<int>(b - ls) + 1).Run();
            if (h.kind == Hit::Func) {
                const FuncInfo& fi = d.good->program->funcs[static_cast<std::size_t>(h.index)];
                if (fi.decl && fi.decl->name == name) {
                    f = fi.decl;
                    if (fi.methodOf >= 0) owner = d.good->program->structs[static_cast<std::size_t>(fi.methodOf)].name;
                }
            }
        }
        // 2. by name: this file's function or type, `alias.Name` of an imported module, the prelude; a method name
        // that only one type of this file has
        const ModuleFile* self = d.parsed ? d.parsed.get() : d.good && d.good->program ? d.good->program->files[0].get() : nullptr;
        std::unique_ptr<ModuleFile> keep;
        if (!f && self && base.empty()) f = FuncIn(*self, name, false, owner);
        if (!f && base.empty())
            if (const ModuleFile* core = StdTree("okay.core")) f = FuncIn(*core, name, true, owner);
        if (!f && self && !base.empty()) {
            for (const ImportDecl& im : self->imports) {
                const std::string a = im.alias.empty() ? im.path.substr(im.path.rfind('.') + 1) : im.alias;
                if (a != base) continue;
                if (const ModuleFile* m = ModuleTree(d, im.path, keep)) f = FuncIn(*m, name, true, owner);
            }
            if (!f) {
                int count = 0;
                for (const StructDecl& st : self->structs)
                    for (const FuncDecl& m : st.methods)
                        if (m.name == name) {
                            ++count;
                            f = &m;
                            owner = st.name;
                        }
                if (count != 1) f = nullptr;
            }
        }
        if (!f) return "null";
        std::string params;
        for (std::size_t k = 0; k < f->params.size(); ++k) {
            const Param& pr = f->params[k];
            params += std::string(k ? "," : "") + "{\"label\":" + Q(ModeWord(pr.mode) + TypeRefText(pr.type.get()) + " " + pr.name) + "}";
        }
        int active = commas;
        if (!f->params.empty() && active >= static_cast<int>(f->params.size()) && !f->variadic)
            active = static_cast<int>(f->params.size()) - 1;
        return "{\"signatures\":[{\"label\":" + Q(Signature(*f, owner)) + ",\"parameters\":[" + params +
               "]}],\"activeSignature\":0,\"activeParameter\":" + std::to_string(active) + "}";
    }

    // ---- workspace symbols (workspace/symbol): the top-level names of every native OkayScript file in the folders
    // of the open documents (and the folders under them) that contain the query, whatever the capitals.
    std::string WorkspaceSymbols(const std::string& query) {
        std::string low = query;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::vector<std::string> paths;
        std::set<std::string> seen;
        for (const auto& kv : docs_) {
            if (!kv.second->native) continue;
            if (seen.insert(kv.second->path).second) paths.push_back(kv.second->path);
            std::vector<std::string> files;
            const std::string dir = DirectoryOf(kv.second->path);
            ListOkayFiles(dir.empty() ? "./" : dir, 0, files);
            for (const std::string& f : files)
                if (seen.insert(f).second) paths.push_back(f);
        }
        std::string out = "[";
        int count = 0;
        for (const std::string& path : paths) {
            std::string text, uri = PathToUri(path);
            bool open = false;
            for (const auto& kv : docs_)
                if (kv.second->path == path) {
                    text = kv.second->text;
                    uri = kv.first;
                    open = true;
                }
            if (!open && !ReadFileFromDisk(path, text)) continue;
            if (!IsModuleSource(text) && !NativeProgram(path)) continue;
            std::unique_ptr<ModuleFile> tree;
            try {
                tree = std::make_unique<ModuleFile>(ParseModule(text, path, BuildConstants(), FileRole::Program));
            } catch (...) {
                continue;
            }
            auto add = [&](const std::string& name, int kind, int line, int col, const std::string& container) {
                std::string n = name;
                for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (n.find(low) == std::string::npos || count >= 500) return;
                const std::string lt = LineAt(text, line);
                out += std::string(count ? "," : "") + "{\"name\":" + Q(name) + ",\"kind\":" + std::to_string(kind) +
                       ",\"location\":{\"uri\":" + Q(uri) + ",\"range\":" +
                       RangeJson(line - 1, Utf16Col(lt, col - 1), Utf16Col(lt, col - 1 + static_cast<int>(name.size()))) +
                       "},\"containerName\":" + Q(container) + "}";
                ++count;
            };
            for (const StructDecl& st : tree->structs) {
                add(st.name, st.isClass ? 5 : 23, st.line, st.col, tree->name);
                for (const FuncDecl& m : st.methods)
                    if (m.propertyOf.empty() && m.name != "Init" && m.name != "Cleanup") add(m.name, 6, m.line, m.col, st.name);
            }
            for (const EnumDecl& en : tree->enums) add(en.name, 10, en.line, en.col, tree->name);
            for (const InterfaceDecl& in : tree->interfaces) add(in.name, 11, in.line, in.col, tree->name);
            for (const FuncDecl& fn : tree->funcs)
                if (!fn.generated) add(fn.name, 12, fn.line, fn.col, tree->name);
            for (const GlobalDecl& g : tree->globals) add(g.name, g.isConst ? 14 : 13, g.line, g.col, tree->name);
        }
        return out + "]";
    }

    // ---- code actions (textDocument/codeAction): the quick fix of a "did you mean" (design note 117) on the lines
    // asked about: the misspelt word becomes the name the compiler suggests.
    std::string CodeActions(Document& d, int fromLine0, int toLine0) {
        std::string out = "[";
        bool first = true;
        for (const Document::Fix& fx : d.fixes) {
            if (fx.line - 1 < fromLine0 || fx.line - 1 > toLine0 || fx.from.empty()) continue;
            const std::string lt = LineAt(d.text, fx.line);
            // the word nearest the column the mistake points at
            int best = -1;
            for (std::size_t at = lt.find(fx.from); at != std::string::npos; at = lt.find(fx.from, at + 1)) {
                if (at > 0 && IsWordChar(lt[at - 1])) continue;
                if (at + fx.from.size() < lt.size() && IsWordChar(lt[at + fx.from.size()])) continue;
                const int a = static_cast<int>(at);
                if (best < 0 || std::abs(a - (fx.col - 1)) < std::abs(best - (fx.col - 1))) best = a;
            }
            if (best < 0) continue;
            const std::string range = RangeJson(fx.line - 1, Utf16Col(lt, best), Utf16Col(lt, best + static_cast<int>(fx.from.size())));
            out += std::string(first ? "" : ",") + "{\"title\":" + Q("Change `" + fx.from + "` to `" + fx.to + "`") +
                   ",\"kind\":\"quickfix\",\"isPreferred\":true,\"edit\":{\"changes\":{" + Q(d.uri) + ":[{\"range\":" + range +
                   ",\"newText\":" + Q(fx.to) + "}]}}}";
            first = false;
        }
        return out + "]";
    }

    // ---- semantic tokens (textDocument/semanticTokens/full; step 13, 2026-12-12): every word of the document with
    // what it is, so an editor colours a parameter, a local, a field, a function, a type and a module apart. Found from
    // the lexer's tokens and the parsed syntax tree (the last version that parsed): a declaration by its exact place, a
    // use by its name in the function around it, then in the module. The legend is kSemanticTypes / kSemanticModifiers.
    // Written from the Language Server Protocol 3.17 specification (semantic tokens, the relative five-number encoding).
    static constexpr const char* kSemanticTypes =
        "[\"namespace\",\"type\",\"struct\",\"enum\",\"interface\",\"typeParameter\",\"parameter\",\"variable\","
        "\"property\",\"enumMember\",\"function\",\"method\",\"keyword\",\"string\",\"number\"]";
    static constexpr const char* kSemanticModifiers = "[\"declaration\",\"readonly\",\"defaultLibrary\"]";
    enum SemType { kNamespace, kType, kStruct, kEnum, kInterface, kTypeParam, kParameter, kVariable, kProperty,
                   kEnumMember, kFunction, kMethod, kKeyword, kString, kNumber };
    enum SemMod { kDeclaration = 1, kReadonly = 2, kDefaultLibrary = 4 };
    struct SemInfo {
        int type = -1;
        int mods = 0;
    };
    // The names one function declares (parameters and locals), and where it starts.
    struct SemScope {
        int line = 0;
        std::set<std::string> params, locals, typeParams, fields;  // fields: a method's struct's (used without `this.`)
    };
    static void SemStmt(const Stmt& s, SemScope& sc, std::map<std::pair<int, int>, SemInfo>& at) {
        auto local = [&](const std::string& n, int line, int col) {
            if (n.empty() || n == "_") return;
            sc.locals.insert(n);
            if (line > 0) at[{line, col}] = SemInfo{kVariable, kDeclaration};
        };
        if (s.kind == StmtKind::VarDecl || s.kind == StmtKind::ForEach || s.kind == StmtKind::For) {
            if (s.kind != StmtKind::For) {
                if (s.names.empty()) local(s.name, s.nameLine, s.nameCol);
                for (const std::string& n : s.names) local(n, 0, 0);
            }
            if (!s.idxName.empty()) local(s.idxName, s.idxLine, s.idxCol);
        }
        if (s.kind == StmtKind::TryCatch && !s.name.empty()) local(s.name, s.nameLine, s.nameCol);
        for (const auto& b : s.body)
            if (b) SemStmt(*b, sc, at);
        for (const Stmt* k : {s.thenS.get(), s.elseS.get(), s.loop.get(), s.init.get(), s.step.get()})
            if (k) SemStmt(*k, sc, at);
        for (const MatchArm& a : s.arms) {
            SemPattern(a.pattern, sc, at);
            if (a.body) SemStmt(*a.body, sc, at);
        }
        for (const Expr* e : {s.expr.get(), s.target.get()})
            if (e) SemExpr(*e, sc, at);
    }
    static void SemPattern(const Pattern& p, SemScope& sc, std::map<std::pair<int, int>, SemInfo>& at) {
        if (p.kind == Pattern::Kind::Bind && !p.name.empty() && p.name != "_") {
            sc.locals.insert(p.name);
            if (p.line > 0) at[{p.line, p.col}] = SemInfo{kVariable, kDeclaration};
        }
        for (const Pattern& q : p.subs) SemPattern(q, sc, at);
    }
    static void SemExpr(const Expr& e, SemScope& sc, std::map<std::pair<int, int>, SemInfo>& at) {
        if (e.lambda) {
            for (const Param& p : e.lambda->params) {
                sc.params.insert(p.name);
                if (p.line > 0) at[{p.line, p.col}] = SemInfo{kParameter, kDeclaration};
            }
            if (e.lambda->body) SemStmt(*e.lambda->body, sc, at);
        }
        if (e.pattern) SemPattern(*e.pattern, sc, at);
        if (e.stmt) SemStmt(*e.stmt, sc, at);
        for (const auto& k : e.kids)
            if (k) SemExpr(*k, sc, at);
        if (e.orElse) SemExpr(*e.orElse, sc, at);
    }
    // The source length in bytes of the token that starts at byte column `col0` (0-based) of `line`: for a string, up to
    // its closing quote (or the line's end: one that goes on to the next line is shown on its first line only).
    static int TokenBytes(const Token& t, const std::string& line, int col0) {
        const int n = static_cast<int>(line.size());
        if (t.type == Tok::Ident) return static_cast<int>(t.text.size());
        int i = col0;
        if (t.type == Tok::String || t.type == Tok::InterpString || t.type == Tok::Char) {
            bool raw = false;
            while (i < n && line[static_cast<std::size_t>(i)] != '"' && line[static_cast<std::size_t>(i)] != '\'') {
                if (line[static_cast<std::size_t>(i)] == 'r') raw = true;
                ++i;
            }
            if (i >= n) return n - col0;
            const char q = line[static_cast<std::size_t>(i)];
            for (++i; i < n; ++i) {
                if (!raw && line[static_cast<std::size_t>(i)] == '\\') {
                    ++i;
                    continue;
                }
                if (line[static_cast<std::size_t>(i)] == q) return i + 1 - col0;
            }
            return n - col0;
        }
        while (i < n && (IsWordChar(line[static_cast<std::size_t>(i)]) || line[static_cast<std::size_t>(i)] == '.')) ++i;
        return std::max(1, i - col0);
    }
    std::string SemanticTokens(Document& d) {
        const std::string none = "{\"data\":[]}";
        if (!d.native) return none;
        const ModuleFile* m = d.parsed ? d.parsed.get() : d.good && d.good->program ? d.good->program->files[0].get() : nullptr;
        std::vector<Token> toks;
        try {
            toks = LexModule(d.text);
        } catch (...) {
            return none;
        }
        // what the module declares, and what each function does
        std::map<std::pair<int, int>, SemInfo> at;
        std::map<std::string, int> moduleNames;  // name -> SemType
        std::set<std::string> constants, namespaces;
        std::vector<SemScope> scopes;
        SemScope top;
        auto function = [&](const FuncDecl& f, bool method, const StructDecl* owner = nullptr) {
            if (f.line > 0 && !f.generated) at[{f.line, f.col}] = SemInfo{method ? kMethod : kFunction, kDeclaration};
            if (!f.body) return;
            SemScope sc;
            sc.line = f.generated && f.body && !f.body->body.empty() && f.body->body[0] ? f.body->body[0]->line : f.line;
            for (const TypeParam& tp : f.typeParams) sc.typeParams.insert(tp.name);
            if (owner) {
                for (const FieldDecl& fd : owner->fields) sc.fields.insert(fd.name);
                for (const TypeParam& tp : owner->typeParams) sc.typeParams.insert(tp.name);
            }
            for (const Param& p : f.params) {
                sc.params.insert(p.name);
                if (p.line > 0) at[{p.line, p.col}] = SemInfo{kParameter, kDeclaration};
            }
            SemStmt(*f.body, sc, at);
            if (f.generated) top = sc;  // a program file's top-level code: its names are seen between the functions too
            scopes.push_back(std::move(sc));
        };
        if (m) {
            for (const ImportDecl& im : m->imports) {
                const std::size_t dot = im.path.rfind('.');
                namespaces.insert(!im.alias.empty() ? im.alias : dot == std::string::npos ? im.path : im.path.substr(dot + 1));
            }
            for (const StructDecl& s : m->structs) {
                moduleNames[s.name] = kStruct;
                if (s.line > 0) at[{s.line, s.col}] = SemInfo{kStruct, kDeclaration};
                for (const FieldDecl& f : s.fields)
                    if (f.line > 0) at[{f.line, f.col}] = SemInfo{kProperty, kDeclaration};
                for (const FuncDecl& f : s.methods) function(f, true, &s);
            }
            for (const EnumDecl& e : m->enums) {
                moduleNames[e.name] = kEnum;
                if (e.line > 0) at[{e.line, e.col}] = SemInfo{kEnum, kDeclaration};
                for (const VariantDecl& v : e.variants)
                    if (v.line > 0) at[{v.line, v.col}] = SemInfo{kEnumMember, kDeclaration | kReadonly};
            }
            for (const InterfaceDecl& i : m->interfaces) {
                moduleNames[i.name] = kInterface;
                if (i.line > 0) at[{i.line, i.col}] = SemInfo{kInterface, kDeclaration};
                for (const FuncDecl& f : i.methods) function(f, true);
            }
            for (const AliasDecl& a : m->aliases) {
                moduleNames[a.name] = kType;
                if (a.line > 0) at[{a.line, a.col}] = SemInfo{kType, kDeclaration};
            }
            for (const ExtendDecl& x : m->extends)
                for (const FuncDecl& f : x.methods) function(f, true);
            for (const GlobalDecl& g : m->globals) {
                moduleNames[g.name] = kVariable;
                if (g.isConst || g.constArray) constants.insert(g.name);
                if (g.line > 0) at[{g.line, g.col}] = SemInfo{kVariable, kDeclaration | (g.isConst ? kReadonly : 0)};
            }
            for (const FuncDecl& f : m->funcs) {
                if (!f.generated) moduleNames[f.name] = kFunction;
                function(f, false);
            }
        }
        std::sort(scopes.begin(), scopes.end(), [](const SemScope& a, const SemScope& b) { return a.line < b.line; });
        static const std::set<std::string> primitives = {"int", "long", "short", "char", "bool", "float", "double",
                                                         "string", "string_view", "void", "ptr", "signed char",
                                                         "unsigned char", "unsigned short", "unsigned int", "unsigned long",
                                                         "List", "Map", "Box", "Self"};
        static const std::set<std::string> keywords = {
            "module", "import", "foreach", "match", "switch", "case", "default", "const", "struct", "class",
            "shareable", "enum", "interface", "public", "private", "internal", "unsafe", "extern", "export", "None",
            "this", "ref", "own", "weak", "throw", "throws", "try", "catch", "finally", "when", "as", "with", "from",
            "defer", "spawn", "async", "await", "extend", "attribute", "constructor", "destructor", "repeat", "until",
            "operator", "type", "threadlocal", "get", "set", "do", "emit", "event"};
        struct Out {
            int line0, start, len, type, mods;
        };
        std::vector<Out> out;
        std::string lineText;
        int lineNo = -1;
        std::size_t scope = 0;
        for (std::size_t k = 0; k < toks.size(); ++k) {
            const Token& t = toks[k];
            if (t.type == Tok::End || t.line <= 0) continue;
            if (t.line != lineNo) {
                lineNo = t.line;
                lineText = LineAt(d.text, lineNo);
            }
            while (scope + 1 < scopes.size() && scopes[scope + 1].line <= t.line) ++scope;
            const SemScope* sc = !scopes.empty() && scopes[scope].line <= t.line ? &scopes[scope] : nullptr;
            const int col0 = t.column - 1;
            auto emit = [&](int byteStart, int bytes, int type, int mods) {
                if (byteStart < 0 || bytes <= 0 || byteStart >= static_cast<int>(lineText.size())) return;
                const int s = Utf16Col(lineText, byteStart);
                const int e = Utf16Col(lineText, std::min(static_cast<int>(lineText.size()), byteStart + bytes));
                if (e > s) out.push_back(Out{t.line - 1, s, e - s, type, mods});
            };
            switch (t.type) {
            case Tok::Number: emit(col0, TokenBytes(t, lineText, col0), kNumber, 0); continue;
            case Tok::String: case Tok::InterpString: case Tok::Char:
                emit(col0, TokenBytes(t, lineText, col0), kString, 0);
                continue;
            case Tok::Var: case Tok::If: case Tok::Else: case Tok::While: case Tok::For: case Tok::In:
            case Tok::Function: case Tok::Return: case Tok::True: case Tok::False: case Tok::Break: case Tok::Continue:
            case Tok::Is:
                emit(col0, TokenBytes(t, lineText, col0), kKeyword, 0);
                continue;
            case Tok::Ident: break;
            default: continue;
            }
            // a name, maybe dotted (`lib.Point`, `p.x.Length`): each part on its own
            const bool call = k + 1 < toks.size() && toks[k + 1].type == Tok::LParen && toks[k + 1].line == t.line;
            const bool afterDot = k > 0 && toks[k - 1].type == Tok::Dot;
            const bool importPath = k > 0 && toks[k - 1].type == Tok::Ident && toks[k - 1].text == "import" &&
                                    toks[k - 1].line == t.line;
            if (primitives.count(t.text) || t.text.find(' ') != std::string::npos) {
                emit(col0, static_cast<int>(t.text.size()), kType, kDefaultLibrary);
                continue;
            }
            std::size_t from = 0;
            int part = 0;
            bool qualified = false;  // the parts before were a module's name
            while (from <= t.text.size()) {
                std::size_t dot = t.text.find('.', from);
                if (dot == std::string::npos) dot = t.text.size();
                const std::string w = t.text.substr(from, dot - from);
                const bool last = dot == t.text.size();
                SemInfo info;
                auto it = at.find({t.line, t.column + static_cast<int>(from)});
                if (it != at.end()) {
                    info = it->second;
                } else if (importPath) {
                    info.type = kNamespace;
                } else if (part == 0 && !afterDot && (w == "print" || w == "panic") && last && call) {
                    info = SemInfo{kFunction, kDefaultLibrary};
                } else if (part == 0 && !afterDot) {
                    auto mn = moduleNames.find(w);
                    if (sc && sc->params.count(w)) info.type = kParameter;
                    else if (sc && sc->locals.count(w)) info.type = kVariable;
                    else if (sc && sc->typeParams.count(w)) info.type = kTypeParam;
                    else if (sc && sc->fields.count(w)) info.type = kProperty;
                    else if (top.locals.count(w)) info.type = kVariable;
                    else if (!last && namespaces.count(w)) info.type = kNamespace, qualified = true;
                    else if (mn != moduleNames.end()) info = SemInfo{mn->second, constants.count(w) ? kReadonly : 0};
                    else if (keywords.count(w)) info.type = kKeyword;
                    else if (last && call) info.type = kFunction;
                    else if (w == "okay" && !last) info.type = kNamespace, qualified = true;
                } else if (qualified) {
                    // after a module's name: a submodule, then a function, a type or a value of that module
                    if (!last && std::islower(static_cast<unsigned char>(w[0])) && w != "this") info.type = kNamespace;
                    else if (last && call) info.type = kFunction;
                    else if (std::isupper(static_cast<unsigned char>(w[0]))) info.type = last ? kType : kType;
                    else info.type = kVariable;
                    if (info.type != kNamespace) qualified = false;
                } else {
                    info.type = last && call ? kMethod : kProperty;
                }
                if (info.type >= 0) emit(col0 + static_cast<int>(from), static_cast<int>(w.size()), info.type, info.mods);
                if (dot == t.text.size()) break;
                from = dot + 1;
                ++part;
            }
        }
        std::string data;
        int prevLine = 0, prevStart = 0;
        for (const Out& o : out) {
            const int dl = o.line0 - prevLine;
            const int ds = dl == 0 ? o.start - prevStart : o.start;
            if (dl < 0 || ds < 0) continue;  // out of order: never sent
            data += (data.empty() ? "" : ",") + std::to_string(dl) + "," + std::to_string(ds) + "," + std::to_string(o.len) +
                    "," + std::to_string(o.type) + "," + std::to_string(o.mods);
            prevLine = o.line0;
            prevStart = o.start;
        }
        return "{\"data\":[" + data + "]}";
    }

    // ---- inlay hints (textDocument/inlayHint): the type the checker gave each `var` (and each `foreach` item and
    // `var (a, b)` name) whose type is not written, shown after its name, in the last version that checked.
    static void VarSpots(const Stmt& s, std::vector<std::pair<std::pair<int, int>, std::string>>& out) {
        if ((s.kind == StmtKind::VarDecl && !s.declType && s.names.empty()) || s.kind == StmtKind::ForEach)
            if (s.nameLine > 0 && !s.name.empty()) out.push_back({{s.nameLine, s.nameCol}, s.name});
        if (s.kind == StmtKind::ForEach && s.idxLine > 0 && !s.idxName.empty()) out.push_back({{s.idxLine, s.idxCol}, s.idxName});
        for (const auto& b : s.body)
            if (b) VarSpots(*b, out);
        for (const Stmt* k : {s.thenS.get(), s.elseS.get(), s.loop.get(), s.init.get(), s.step.get()})
            if (k) VarSpots(*k, out);
        for (const MatchArm& a : s.arms)
            if (a.body) VarSpots(*a.body, out);
    }
    std::string InlayHints(Document& d, int fromLine0, int toLine0) {
        if (!d.native || !d.good || !d.good->program) return "[]";
        const Program& P = *d.good->program;
        std::string out = "[";
        bool first = true;
        std::set<std::pair<int, int>> told;
        for (const FuncInfo& f : P.funcs) {
            if (f.file != 0 || !f.decl || !f.decl->body || f.isGeneric || !f.checked || !f.tbind.empty()) continue;
            std::vector<std::pair<std::pair<int, int>, std::string>> spots;
            VarSpots(*f.decl->body, spots);
            for (const auto& sp : spots) {
                const int line = sp.first.first, col = sp.first.second;
                if (line - 1 < fromLine0 || line - 1 > toLine0 || told.count(sp.first)) continue;
                // the variable of that name declared on that line
                const VarInfo* v = nullptr;
                for (const VarInfo& vi : f.vars)
                    if (!vi.isParam && vi.name == sp.second && vi.line == line && vi.type) v = &vi;
                if (!v || v->type->name.empty()) continue;
                told.insert(sp.first);
                const std::string lt = LineAt(d.text, line);
                const int ch = Utf16Col(lt, col - 1 + static_cast<int>(sp.second.size()));
                out += std::string(first ? "" : ",") + "{\"position\":{\"line\":" + std::to_string(line - 1) +
                       ",\"character\":" + std::to_string(ch) + "},\"label\":" + Q(": " + v->type->name) + ",\"kind\":1}";
                first = false;
            }
        }
        return out + "]";
    }

    // ---- folding ranges (textDocument/foldingRange): each `{ .. }` over several lines, the import lines together, and
    // runs of `//` comment lines. From the lexer's tokens and the text, so it works while the file has mistakes.
    std::string FoldingRanges(Document& d) {
        if (!d.native) return "[]";
        std::vector<std::string> list;
        auto add = [&](int a, int b, const char* kind) {
            if (b <= a) return;
            list.push_back("{\"startLine\":" + std::to_string(a) + ",\"endLine\":" + std::to_string(b) +
                           (kind ? std::string(",\"kind\":\"") + kind + "\"" : std::string()) + "}");
        };
        try {
            std::vector<Token> toks = LexModule(d.text);
            std::vector<int> open;
            int importFirst = -1, importLast = -1;
            for (std::size_t k = 0; k < toks.size(); ++k) {
                const Token& t = toks[k];
                if (t.type == Tok::LBrace) open.push_back(t.line);
                if (t.type == Tok::RBrace && !open.empty()) {
                    add(open.back() - 1, t.line - 2, nullptr);  // the closing line stays visible
                    open.pop_back();
                }
                if (t.type == Tok::Ident && t.text == "import" && (k == 0 || toks[k - 1].line < t.line)) {
                    if (importFirst < 0) importFirst = t.line;
                    importLast = t.line;
                }
            }
            if (importFirst > 0) add(importFirst - 1, importLast - 1, "imports");
        } catch (...) {
        }
        int run = -1, line = 0;
        std::size_t at = 0;
        while (at <= d.text.size()) {
            std::size_t nl = d.text.find('\n', at);
            if (nl == std::string::npos) nl = d.text.size();
            const std::size_t first = d.text.find_first_not_of(" \t", at);
            const bool comment = first != std::string::npos && first + 1 < nl && d.text.compare(first, 2, "//") == 0;
            if (comment && run < 0) run = line;
            if (!comment && run >= 0) {
                add(run, line - 1, "comment");
                run = -1;
            }
            ++line;
            at = nl + 1;
        }
        std::string out = "[";
        for (std::size_t i = 0; i < list.size(); ++i) out += (i ? "," : "") + list[i];
        return out + "]";
    }

    // ---- code lenses (textDocument/codeLens, codeLens/resolve): "N references" over each function, method and type of
    // the document. The list is cheap (the parsed tree); the count is worked out only when the editor shows one
    // (resolve), with the same search as references (PlacesAt, every native file of the folder tree).
    std::string CodeLenses(Document& d) {
        if (!d.native || !d.parsed) return "[]";
        std::vector<std::string> list;
        auto lens = [&](int line, int col, const std::string& name) {
            if (line <= 0) return;
            const std::string lt = LineAt(d.text, line);
            const int s = Utf16Col(lt, col - 1), e = Utf16Col(lt, col - 1 + static_cast<int>(name.size()));
            list.push_back("{\"range\":" + RangeJson(line - 1, s, e) + ",\"data\":{\"uri\":" + Q(d.uri) +
                           ",\"line\":" + std::to_string(line - 1) + ",\"character\":" + std::to_string(s) + "}}");
        };
        const ModuleFile& m = *d.parsed;
        for (const FuncDecl& f : m.funcs)
            if (!f.generated && f.name != "main") lens(f.line, f.col, f.name);
        for (const StructDecl& s : m.structs) {
            lens(s.line, s.col, s.name);
            for (const FuncDecl& f : s.methods)
                if (f.propertyOf.empty() && f.name != "Init" && f.name != "Cleanup") lens(f.line, f.col, f.name);
        }
        for (const EnumDecl& e : m.enums) lens(e.line, e.col, e.name);
        std::string out = "[";
        for (std::size_t i = 0; i < list.size(); ++i) out += (i ? "," : "") + list[i];
        return out + "]";
    }
    std::string ResolveCodeLens(const Json& lens) {
        const Json* range = Get(lens, "range");
        const Json* data = Get(lens, "data");
        std::string title = "references: not known (the file has a mistake)";
        if (data) {
            Document* d = Find(GetStr(*data, "uri"));
            if (d && d->good && d->good->program) {
                const int n = static_cast<int>(PlacesAt(*d, GetInt(*data, "line"), GetInt(*data, "character"), true).size());
                // the declaration itself is one of the places
                const int uses = n > 0 ? n - 1 : 0;
                title = std::to_string(uses) + (uses == 1 ? " reference" : " references");
            }
        }
        std::string r = range ? "{\"range\":" + RangeJson(GetInt(*Get(*range, "start"), "line"),
                                                          GetInt(*Get(*range, "start"), "character"),
                                                          GetInt(*Get(*range, "end"), "character"))
                              : std::string("{\"range\":") + RangeJson(0, 0, 0);
        return r + ",\"command\":{\"title\":" + Q(title) + ",\"command\":\"\"}}";
    }

    std::string Symbols(Document& d) {
        if (!d.native) return "[]";
        const ModuleFile* m = d.parsed ? d.parsed.get() : d.good && d.good->program ? d.good->program->files[0].get() : nullptr;
        if (!m) return "[]";
        std::vector<std::string> list;
        for (const StructDecl& s : m->structs) {
            std::string kids;
            for (const FieldDecl& f : s.fields)
                kids += (kids.empty() ? "" : ",") +
                        Symbol(d.text, f.name, std::string(f.isWeak ? "weak " : "") + TypeRefText(f.type.get()), 8, f.line, f.col, "");
            for (const FuncDecl& f : s.methods)
                if (f.propertyOf.empty())
                    kids += (kids.empty() ? "" : ",") + Symbol(d.text, MemberWord(f.name), Signature(f, s.name),
                                                               f.name == "Init" ? 9 : 6, f.line, f.col, "");  // 9: Constructor
            for (const PropertyDecl& p : s.props)  // design note 75; 7: Property
                kids += (kids.empty() ? "" : ",") + Symbol(d.text, p.name, PropertyText(p), 7, p.line, p.col, "");
            list.push_back(Symbol(d.text, s.name, StructWord(s), s.isClass ? 5 : 23, s.line, s.col, kids));  // 5: Class
        }
        for (const EnumDecl& e : m->enums) {
            std::string kids;
            for (const VariantDecl& v : e.variants)
                kids += (kids.empty() ? "" : ",") + Symbol(d.text, v.name, VariantText(e, v), 22, v.line, v.col, "");
            list.push_back(Symbol(d.text, e.name, "enum", 10, e.line, e.col, kids));
        }
        for (const AliasDecl& a : m->aliases)  // 26: TypeParameter, the nearest kind the protocol has for an alias
            list.push_back(Symbol(d.text, a.name, AliasText(a), 26, a.line, a.col, ""));
        for (const FuncDecl& f : m->funcs)
            if (!f.generated) list.push_back(Symbol(d.text, f.name, Signature(f), 12, f.line, f.col, ""));
        for (const GlobalDecl& g : m->globals)
            list.push_back(Symbol(d.text, g.name, g.type ? TypeRefText(g.type.get()) : "", g.isConst ? 14 : 13, g.line, g.col, ""));
        std::string out = "[";
        for (std::size_t i = 0; i < list.size(); ++i) out += (i ? "," : "") + list[i];
        return out + "]";
    }
};

}  // namespace

int RunLanguageServer() {
    Server s;
    return s.Run();
}

}  // namespace native
}  // namespace okayscript
