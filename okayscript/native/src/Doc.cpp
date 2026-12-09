// `okayscript doc` (Doc.hpp, design note 114). Our own code.
#include "Doc.hpp"

#include "DeclText.hpp"
#include "Format.hpp"
#include "Frontend.hpp"
#include "ModuleParser.hpp"
#include "Target.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>  // _mkdir
#else
#include <sys/stat.h>  // mkdir
#endif

namespace okayscript {
namespace native {
namespace {

// The line without the spaces and tabs around it (and without a '\r' at its end).
std::string Trimmed(const std::string& s) {
    const std::size_t first = s.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

// The doc comment of the declaration on line `line` (1-based): the `///` lines right above it, skipping attribute
// lines (`@name ...`) between; each without its `///` and the one space after it.
std::string DocAbove(const std::vector<std::string>& lines, int line) {
    std::vector<std::string> got;
    for (int i = line - 2; i >= 0 && i < static_cast<int>(lines.size()); --i) {
        const std::string t = Trimmed(lines[static_cast<std::size_t>(i)]);
        if (t.compare(0, 3, "///") == 0) {
            std::string text = t.substr(3);
            if (!text.empty() && text[0] == ' ') text.erase(0, 1);
            got.push_back(text);
        } else if (!t.empty() && t[0] == '@' && got.empty()) {
            continue;  // an attribute line between the comment and the declaration
        } else {
            break;
        }
    }
    std::string out;
    for (std::size_t k = got.size(); k-- > 0;) out += got[k] + (k ? "\n" : "");
    return out;
}

// `public struct Name<T> : A, B` (the members are listed below it on the page)
std::string Implements(const std::vector<std::shared_ptr<TypeRef>>& list) {
    std::string s;
    for (std::size_t i = 0; i < list.size(); ++i) s += (i ? ", " : " : ") + TypeRefText(list[i].get());
    return s;
}

// A double as its shortest text that reads back as the same value.
std::string ShortDouble(double v) {
    char buf[40];
    for (int digits = 1; digits <= 17; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    return buf;
}

std::string WholeText(__int128 v) {
    if (v >= 0 && v > static_cast<__int128>(INT64_MAX)) return std::to_string(static_cast<unsigned long long>(v));
    return std::to_string(static_cast<long long>(v));
}

struct Page {
    const std::vector<std::string>& lines;
    std::string out;

    void Item(const std::string& heading, const std::string& decl, int line, const char* level = "###") {
        out += std::string(level) + " " + heading + "\n\n```okayscript\n" + decl + "\n```\n\n";
        std::string doc = DocAbove(lines, line);
        if (!doc.empty()) out += doc + "\n\n";
    }
    // `- `decl`: the doc comment` (its further lines indented under it)
    void Member(const std::string& decl, int line) {
        std::string doc = DocAbove(lines, line);
        out += "- `" + decl + "`";
        if (!doc.empty()) {
            std::string indented;
            for (char c : doc) indented += c == '\n' ? std::string("\n  ") : std::string(1, c);
            out += ": " + indented;
        }
        out += "\n";
    }
};

std::string MakePage(const std::string& path, const std::string& source, const Program& p) {
    const ModuleFile& m = *p.files[0];
    std::vector<std::string> lines;
    {
        std::istringstream in(source);
        std::string l;
        while (std::getline(in, l)) lines.push_back(l);
    }
    Page pg{lines, std::string()};
    pg.out = "# Module `" + m.name + "`\n\n`" + path + "`, made by `okayscript doc` from its `///` comments.\n\n";
    const std::string moduleDoc = DocAbove(lines, m.line);
    if (!moduleDoc.empty()) pg.out += moduleDoc + "\n\n";
    const std::size_t start = pg.out.size();

    // Types, in written order: structs and classes, enums, interfaces.
    struct Decl {
        int line;
        int kind;  // 0 struct, 1 enum, 2 interface
        std::size_t index;
    };
    std::vector<Decl> types;
    for (std::size_t i = 0; i < m.structs.size(); ++i)
        if (m.structs[i].isPublic) types.push_back({m.structs[i].line, 0, i});
    for (std::size_t i = 0; i < m.enums.size(); ++i)
        if (m.enums[i].isPublic) types.push_back({m.enums[i].line, 1, i});
    for (std::size_t i = 0; i < m.interfaces.size(); ++i)
        if (m.interfaces[i].isPublic) types.push_back({m.interfaces[i].line, 2, i});
    std::sort(types.begin(), types.end(), [](const Decl& a, const Decl& b) { return a.line < b.line; });
    if (!types.empty()) pg.out += "## Types\n\n";
    for (const Decl& d : types) {
        if (d.kind == 0) {
            const StructDecl& s = m.structs[d.index];
            pg.Item("`" + s.name + "`", "public " + StructWord(s) + " " + s.name + TypeParams(s.typeParams) + Implements(s.implements),
                    s.line);
            bool any = false;
            for (const FieldDecl& f : s.fields) {
                if (f.vis != Visibility::Public) continue;
                if (!any) pg.out += "Fields:\n\n";
                any = true;
                pg.Member(std::string("public ") + (f.isWeak ? "weak " : "") + TypeRefText(f.type.get()) + " " + f.name, f.line);
            }
            for (const PropertyDecl& pr : s.props) {
                if (pr.vis != Visibility::Public) continue;
                if (!any) pg.out += "Fields:\n\n";
                any = true;
                pg.Member(PropertyText(pr), pr.line);
            }
            if (any) pg.out += "\n";
            for (const FuncDecl& f : s.methods)
                if (f.vis == Visibility::Public && f.propertyOf.empty())
                    pg.Item("`" + s.name + "." + MemberWord(f.name) + "`", Signature(f, s.name), f.line, "####");
        } else if (d.kind == 1) {
            const EnumDecl& e = m.enums[d.index];
            pg.Item("`" + e.name + "`",
                    "public enum " + e.name + TypeParams(e.typeParams) + (e.base ? " : " + TypeRefText(e.base.get()) : ""), e.line);
            if (!e.variants.empty()) {
                pg.out += "Cases:\n\n";
                for (const VariantDecl& v : e.variants) pg.Member(VariantText(e, v), v.line);
                pg.out += "\n";
            }
        } else {
            const InterfaceDecl& in = m.interfaces[d.index];
            std::vector<std::shared_ptr<TypeRef>> bases;
            if (in.base) bases.push_back(in.base);
            for (const auto& b : in.moreBases) bases.push_back(b);
            pg.Item("`" + in.name + "`", "public interface " + in.name + TypeParams(in.typeParams) + Implements(bases), in.line);
            for (const FuncDecl& f : in.methods) pg.Item("`" + in.name + "." + f.name + "`", Signature(f, in.name), f.line, "####");
        }
    }

    // Constants and module variables, with what the checker worked out (a constant's value, a variable's type).
    bool anyGlobal = false;
    for (const GlobalDecl& g : m.globals) {
        if (!g.isPublic) continue;
        if (!anyGlobal) pg.out += "## Constants and module variables\n\n";
        anyGlobal = true;
        std::string text;
        if (g.isConst) {
            text = "public const ";
            for (const ConstInfo& c : p.consts) {
                if (c.module != m.name || c.name != g.name) continue;
                text += (c.type && !c.untyped ? c.type->name + " " : std::string()) + g.name + " = " +
                        (c.isFloat ? ShortDouble(c.fvalue) : WholeText(c.value));
                break;
            }
            if (text == "public const ") text += TypeRefText(g.type.get()) + " " + g.name;
        } else {
            std::string type = g.type ? TypeRefText(g.type.get()) : std::string("?");
            for (const GlobalInfo& gi : p.globals)
                if (gi.module == m.name && gi.name == g.name && gi.type) type = gi.type->name;
            text = std::string("public ") + (g.constArray ? "const " : g.isThreadLocal ? "threadlocal " : "") + type + " " + g.name;
        }
        pg.Item("`" + g.name + "`", text, g.line);
    }

    bool anyFunc = false;
    for (const FuncDecl& f : m.funcs) {
        if (!f.isPublic || f.generated) continue;
        if (!anyFunc) pg.out += "## Functions\n\n";
        anyFunc = true;
        pg.Item("`" + f.name + "`", Signature(f), f.line);
    }
    if (pg.out.size() == start) pg.out += "No public declarations.\n\n";
    while (pg.out.size() >= 2 && pg.out[pg.out.size() - 1] == '\n' && pg.out[pg.out.size() - 2] == '\n') pg.out.pop_back();
    return pg.out;
}

bool MakeFolder(const std::string& dir) {
#ifdef _WIN32
    _mkdir(dir.c_str());
#else
    mkdir(dir.c_str(), 0755);
#endif
    std::ofstream probe(dir + "/.okayscript-doc-probe");
    const bool ok = static_cast<bool>(probe);
    probe.close();
    std::remove((dir + "/.okayscript-doc-probe").c_str());
    return ok;
}

}  // namespace

int DocCommand(int argc, char** argv) {
    std::vector<std::string> inputs;
    std::string outDir;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-o") {
            if (i + 1 >= argc) {
                std::cerr << "okayscript: -o needs a folder (okayscript doc --help)\n";
                return 64;
            }
            outDir = argv[++i];
        } else if (a == "--help" || a == "-h") {
            std::cout << "usage: okayscript doc <file.okay | folder>... [-o <folder>]\n"
                         "  internal reference pages (Markdown) of module files, from the `///` comments on their public\n"
                         "  declarations; one page per module, <module>.md in the folder (-o), else on standard output\n";
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            std::cerr << "okayscript: unknown option " << a << " (okayscript doc --help)\n";
            return 64;
        } else {
            inputs.push_back(a);
        }
    }
    if (inputs.empty()) {
        std::cerr << "okayscript: doc needs a file or a folder (okayscript doc --help)\n";
        return 64;
    }
    if (!outDir.empty() && !MakeFolder(outDir)) {
        std::cerr << "okayscript: can't write in " << outDir << "\n";
        return 73;
    }
    int rc = 0, broken = 0;
    bool first = true;
    for (const std::string& path : OkayFilesOf(inputs)) {
        std::string source;
        if (!ReadFileFromDisk(path, source)) {
            std::cerr << "okayscript: can't read " << path << "\n";
            rc = 66;
            continue;
        }
        if (!IsModuleSource(source)) continue;  // a program file: nothing public
        // checked as `okayscript check --emit obj` checks a module (a `main` there is an ordinary function)
        FrontendResult r = CheckSource(path, source, HostTarget(), true);
        if (r.status != 0 || !r.program) {
            if (r.errorFile >= 0) {
                const SourceFile& sf = r.files[static_cast<std::size_t>(r.errorFile)];
                std::cerr << sf.path << ":" << r.line << ":" << r.col << ": error " << r.code << ": " << r.message << "\n";
            } else {
                std::cerr << "okayscript: " << path << ": " << r.message << "\n";
            }
            ++broken;
            continue;
        }
        const std::string page = MakePage(path, source, *r.program);
        if (outDir.empty()) {
            std::cout << (first ? "" : "\n") << page;
            first = false;
            continue;
        }
        const std::string file = outDir + "/" + r.program->files[0]->name + ".md";
        std::ofstream o(file, std::ios::binary);
        o << page;
        o.close();
        if (!o) {
            std::cerr << "okayscript: can't write " << file << "\n";
            rc = 73;
            continue;
        }
        std::cout << "wrote " << file << "\n";
    }
    if (rc != 0) return rc;
    return broken > 0 ? 2 : 0;
}

}  // namespace native
}  // namespace okayscript
