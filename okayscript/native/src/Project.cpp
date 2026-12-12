// OkayScript projects and packages (Project.hpp). Our own design and code, written from:
//   - the TOML 1.0.0 specification (the project and lock files are TOML, read by okay.toml's reader);
//   - Semantic Versioning 2.0.0 (semver.org) for MAJOR.MINOR.PATCH, pre-release identifiers, build metadata and their order;
//   - IEEE Std 1003.1 (POSIX), the pax/ustar interchange format, for the package archive (header fields, octal numbers,
//     the checksum of the header with its own field as spaces, the 512-byte blocks and the two zero blocks at the end);
//   - CRC-32 is okayscript's own (BytecodeFile.hpp); SHA-256 is libsodium's crypto_hash_sha256, loaded while the command
//     runs (libsodium's documentation, "Hashing" / "SHA-2"; the dlopen(3) and LoadLibraryA manual pages), the way okay.crypto
//     loads it: no cryptography of our own (CLAUDE.md rule 18).
#include "Project.hpp"

#include "Format.hpp"
#include "Frontend.hpp"
#include "Target.hpp"

#include "okayscript/BytecodeFile.hpp"
#include "okayscript/Stdlib.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace okayscript {
namespace native {
namespace {

namespace fs = std::filesystem;

const char* const kProjectFile = "okayscript.toml";
const char* const kLockFile = "okayscript.lock";
#ifdef _WIN32
const char kPathSeparator = ';';
#else
const char kPathSeparator = ':';
#endif

// ---- SHA-256 from libsodium -----------------------------------------------------------------------------------------

// The SHA-256 of `data` as 64 lower-case hex digits, from libsodium loaded on first use (Linux libsodium.so.26, .so.23,
// libsodium.so; Windows libsodium.dll), as okay.crypto finds it. False with `why` when libsodium cannot be loaded.
bool Sha256Hex(const std::string& data, std::string& hex, std::string& why) {
    using InitFn = int (*)();
    using HashFn = int (*)(unsigned char*, const unsigned char*, unsigned long long);
    static HashFn hash = nullptr;
    static std::string failure;
    static bool tried = false;
    if (!tried) {
        tried = true;
        void* init = nullptr;
        void* fn = nullptr;
#ifdef _WIN32
        if (HMODULE lib = LoadLibraryA("libsodium.dll")) {
            init = reinterpret_cast<void*>(GetProcAddress(lib, "sodium_init"));
            fn = reinterpret_cast<void*>(GetProcAddress(lib, "crypto_hash_sha256"));
        }
        const char* names = "libsodium.dll";
#else
        for (const char* name : {"libsodium.so.26", "libsodium.so.23", "libsodium.so"})
            if (void* lib = dlopen(name, RTLD_NOW | RTLD_LOCAL)) {
                init = dlsym(lib, "sodium_init");
                fn = dlsym(lib, "crypto_hash_sha256");
                break;
            }
        const char* names = "libsodium.so.26, libsodium.so.23 or libsodium.so";
#endif
        if (!init || !fn) {
            failure = std::string("libsodium is not installed (looked for ") + names + ")";
        } else if (reinterpret_cast<InitFn>(init)() < 0) {
            failure = "libsodium did not start (sodium_init)";
        } else {
            hash = reinterpret_cast<HashFn>(fn);
        }
    }
    if (!hash) {
        why = failure;
        return false;
    }
    unsigned char out[32];
    hash(out, reinterpret_cast<const unsigned char*>(data.data()), data.size());
    static const char* digits = "0123456789abcdef";
    hex.clear();
    for (unsigned char b : out) {
        hex += digits[b >> 4];
        hex += digits[b & 15];
    }
    return true;
}

// ---- small helpers --------------------------------------------------------------------------------------------------

bool ReadBytes(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool WriteBytes(const fs::path& p, const std::string& data) {
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

// A folder as the import search wants it: with '/' at its end.
std::string Folder(const fs::path& p) {
    std::string s = p.lexically_normal().generic_string();
    if (s.empty() || s.back() != '/') s += '/';
    return s;
}

std::string Hex32(std::uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(v));
    return buf;
}

// A TOML basic string: quotes, backslashes and control characters escaped.
std::string Quoted(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20 || c == 0x7f) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + "\"";
}

int Fail(const std::string& why, int code = 2) {
    std::cerr << "okayscript: " << why << "\n";
    return code;
}

// A package or project name: a lower-case letter, then lower-case letters, digits and '_' (it is a module name).
bool ValidName(const std::string& n) {
    if (n.empty() || n.size() > 64 || !(n[0] >= 'a' && n[0] <= 'z')) return false;
    for (char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return n != "okay" && n != "engine";  // the standard library's and the engine's module roots
}

// ---- versions (Semantic Versioning 2.0.0: MAJOR.MINOR.PATCH, numbers compared in that order) ------------------------

struct Version {
    long long major = 0, minor = 0, patch = 0;
    std::vector<std::string> pre;  // the pre-release identifiers ("beta", "1" of 1.0.0-beta.1); none for a release
    std::string build;             // build metadata after '+' (kept in the text, ignored in the order)

    // Semantic Versioning 2.0.0, section 11: the numbers in order; then a pre-release is below the release; then the
    // identifiers one by one (numbers by value, below words; words by their ASCII order); then fewer identifiers first.
    static int ComparePre(const std::vector<std::string>& a, const std::vector<std::string>& b) {
        if (a.empty() || b.empty()) return a.empty() == b.empty() ? 0 : (a.empty() ? 1 : -1);
        for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
            const bool an = a[i].find_first_not_of("0123456789") == std::string::npos;
            const bool bn = b[i].find_first_not_of("0123456789") == std::string::npos;
            if (an && bn) {
                if (a[i].size() != b[i].size()) return a[i].size() < b[i].size() ? -1 : 1;  // no leading zeros
                if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
            } else if (an != bn) {
                return an ? -1 : 1;
            } else if (a[i] != b[i]) {
                return a[i] < b[i] ? -1 : 1;
            }
        }
        return a.size() == b.size() ? 0 : (a.size() < b.size() ? -1 : 1);
    }
    bool operator<(const Version& o) const {
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        if (patch != o.patch) return patch < o.patch;
        return ComparePre(pre, o.pre) < 0;
    }
    bool operator==(const Version& o) const {
        return major == o.major && minor == o.minor && patch == o.patch && pre == o.pre;
    }
    bool operator<=(const Version& o) const { return *this < o || *this == o; }
    bool SameNumbers(const Version& o) const { return major == o.major && minor == o.minor && patch == o.patch; }
    std::string Text() const {
        std::string t = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
        for (std::size_t i = 0; i < pre.size(); ++i) t += (i ? "." : "-") + pre[i];
        if (!build.empty()) t += "+" + build;
        return t;
    }
};

// Dot-separated identifiers of ASCII letters, digits and '-', none empty; `numbersPlain`: a numeric one has no leading
// zero (pre-release identifiers, Semantic Versioning 2.0.0 section 9; build metadata, section 10, allows them).
bool SplitIdentifiers(const std::string& s, bool numbersPlain, std::vector<std::string>& out) {
    out.clear();
    std::size_t at = 0;
    while (true) {
        const std::size_t dot = s.find('.', at);
        const std::string id = s.substr(at, dot == std::string::npos ? std::string::npos : dot - at);
        if (id.empty()) return false;
        for (char c : id)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) return false;
        if (numbersPlain && id.size() > 1 && id[0] == '0' && id.find_first_not_of("0123456789") == std::string::npos)
            return false;
        out.push_back(id);
        if (dot == std::string::npos) return true;
        at = dot + 1;
    }
}

// "1.2.3", "1.2.3-beta.1", "1.2.3+build.5" (or, with `partsSeen`, "1" or "1.2" too, without a pre-release). A number has
// no leading zero and no sign.
bool ParseVersion(const std::string& text, Version& v, int* partsSeen = nullptr) {
    std::string s = text, pre, build;
    const std::size_t plus = s.find('+');
    if (plus != std::string::npos) {
        build = s.substr(plus + 1);
        s.resize(plus);
    }
    const std::size_t dash = s.find('-');
    if (dash != std::string::npos) {
        pre = s.substr(dash + 1);
        s.resize(dash);
    }
    long long parts[3] = {0, 0, 0};
    int n = 0;
    std::size_t i = 0;
    while (n < 3) {
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        if (s[i] == '0' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') return false;
        long long x = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            x = x * 10 + (s[i] - '0');
            if (x > 999999999) return false;
            ++i;
        }
        parts[n++] = x;
        if (i == s.size()) break;
        if (s[i] != '.') return false;
        ++i;
    }
    if (i != s.size()) return false;
    if (n < 3 && (!partsSeen || dash != std::string::npos || plus != std::string::npos)) return false;
    Version out;
    if (dash != std::string::npos && !SplitIdentifiers(pre, true, out.pre)) return false;
    std::vector<std::string> buildIds;
    if (plus != std::string::npos && !SplitIdentifiers(build, false, buildIds)) return false;
    out.build = build;
    if (partsSeen) *partsSeen = n;
    out.major = parts[0];
    out.minor = parts[1];
    out.patch = parts[2];
    v = out;
    return true;
}

// A version requirement: comparisons that must all hold, from "^1.2", "~1.2.3", "=1.0.0", ">=1.0, <2.0", "*", or a bare
// version (the same as ^).
struct Requirement {
    struct Cmp {
        std::string op;  // ">=", ">", "<=", "<", "="
        Version v;
    };
    std::vector<Cmp> all;
    std::string text;
    bool Allows(const Version& v) const {
        // A pre-release is allowed only by a requirement that names a pre-release of the same MAJOR.MINOR.PATCH
        // (">=1.0.0-beta.1" allows 1.0.0-beta.2, never 1.1.0-alpha): a release requirement never picks a pre-release.
        if (!v.pre.empty()) {
            bool named = false;
            for (const Cmp& c : all) named = named || (!c.v.pre.empty() && c.v.SameNumbers(v));
            if (!named) return false;
        }
        for (const Cmp& c : all) {
            if (c.op == "=" && !(v == c.v)) return false;
            if (c.op == ">=" && v < c.v) return false;
            if (c.op == ">" && v <= c.v) return false;
            if (c.op == "<=" && c.v < v) return false;
            if (c.op == "<" && !(v < c.v)) return false;
        }
        return true;
    }
};

bool ParseRequirement(const std::string& text, Requirement& r, std::string& error) {  // dup-allow: the okayscript command links no engine code (okay::str); it splits at commas only here
    r = Requirement();
    r.text = text;
    std::stringstream parts(text);
    std::string part;
    bool any = false;
    while (std::getline(parts, part, ',')) {
        part = Trimmed(part);
        any = true;
        if (part == "*") continue;
        std::string op;
        for (const char* o : {">=", "<=", ">", "<", "=", "^", "~"})
            if (part.compare(0, std::strlen(o), o) == 0) {
                op = o;
                break;
            }
        const std::string rest = Trimmed(part.substr(op.size()));
        Version v;
        int seen = 0;
        if (!ParseVersion(rest, v, &seen)) {
            error = "`" + part + "` is not a version requirement (examples: ^1.2, ~1.2.3, =1.0.0, >=1.0, <2.0, >=1.0.0-beta.1, *)";
            return false;
        }
        if (op.empty() || op == "^") {
            // ^1.2.3: >=1.2.3, <2.0.0; ^0.2.3: <0.3.0; ^0.0.3: <0.0.4 (the first number that is not 0 stays)
            Version upper;
            if (v.major > 0 || seen == 1) upper.major = v.major + 1;
            else if (v.minor > 0 || seen == 2) upper.minor = v.minor + 1;
            else upper.patch = v.patch + 1;
            r.all.push_back({">=", v});
            r.all.push_back({"<", upper});
        } else if (op == "~") {
            // ~1.2.3: >=1.2.3, <1.3.0; ~1: <2.0.0
            Version upper;
            upper.major = v.major;
            if (seen == 1) upper.major = v.major + 1;
            else upper.minor = v.minor + 1;
            r.all.push_back({">=", v});
            r.all.push_back({"<", upper});
        } else if (op == "=") {
            if (seen != 3) {
                error = "`" + part + "`: an exact version has three numbers";
                return false;
            }
            r.all.push_back({"=", v});
        } else {
            r.all.push_back({op, v});
        }
    }
    if (!any) {
        error = "an empty version requirement (use \"*\" for any version)";
        return false;
    }
    return true;
}

// ---- the project file -----------------------------------------------------------------------------------------------

struct Dependency {
    std::string name;
    std::string path;     // a folder with its own okayscript.toml
    std::string archive;  // a package archive (.tar)
    std::string version;  // a requirement, from the registry
    fs::path base;        // the folder the paths above are relative to
};

struct Project {
    fs::path root;
    std::string name, version, kind, main, description;
    bool release = false, freestanding = false;
    std::string target, output, entry, registry;
    std::vector<std::string> libraryPaths;  // [build] library_paths: folders searched for imports, absolute
    bool workspace = false;                 // a [workspace] file: no project of its own, only members
    std::vector<fs::path> members;          // [workspace] members, absolute and normal
    std::vector<Dependency> deps;
};

const Value* Field(const Value& table, const std::string& key) {
    if (!table.IsMap()) return nullptr;
    auto m = table.AsMap();
    auto it = m->find(key);
    return it == m->end() ? nullptr : &it->second;
}

bool TakeString(const Value& table, const std::string& key, std::string& out, std::string& error, const std::string& where) {
    const Value* v = Field(table, key);
    if (!v) return true;
    if (!v->IsString()) {
        error = where + "." + key + " must be a string";
        return false;
    }
    out = v->AsString();
    return true;
}

bool TakeBool(const Value& table, const std::string& key, bool& out, std::string& error, const std::string& where) {
    const Value* v = Field(table, key);
    if (!v) return true;
    if (!v->IsBool()) {
        error = where + "." + key + " must be true or false";
        return false;
    }
    out = v->AsBool();
    return true;
}

// Reads <root>/okayscript.toml. `error` says what is wrong ("okayscript.toml: ...").
bool LoadProject(const fs::path& root, Project& p, std::string& error) {
    p = Project();
    p.root = root;
    std::string text;
    const fs::path file = root / kProjectFile;
    if (!ReadBytes(file, text)) {
        error = "can't read " + file.generic_string();
        return false;
    }
    Value doc;
    std::string why;
    if (!ReadTomlDocument(text, doc, why)) {
        error = file.generic_string() + ": " + why;
        return false;
    }
    const std::string at = file.generic_string() + ": ";
    for (const auto& kv : *doc.AsMap())
        if (kv.first != "project" && kv.first != "build" && kv.first != "registry" && kv.first != "dependencies" &&
            kv.first != "workspace") {
            error = at + "unknown table [" + kv.first + "] (known: project, build, registry, dependencies, workspace)";
            return false;
        }
    if (const Value* ws = Field(doc, "workspace")) {
        // a workspace: the projects it holds, and a registry they share; nothing of its own to build
        for (const auto& kv : *doc.AsMap())
            if (kv.first != "workspace" && kv.first != "registry") {
                error = at + "a [workspace] file has only [workspace] and [registry] (found [" + kv.first + "])";
                return false;
            }
        const Value* members = Field(*ws, "members");
        if (!members || !members->IsArray() || members->AsArray()->empty()) {
            error = at + "workspace.members must list the member project folders";
            return false;
        }
        for (const auto& kv : *ws->AsMap())
            if (kv.first != "members") {
                error = at + "unknown key workspace." + kv.first + " (known: members)";
                return false;
            }
        for (const Value& m : *members->AsArray()) {
            std::error_code ec;
            if (!m.IsString() || !fs::is_regular_file(root / m.AsString() / kProjectFile, ec)) {
                error = at + "workspace member " + (m.IsString() ? m.AsString() : std::string("?")) +
                        " is not a folder with an okayscript.toml";
                return false;
            }
            p.members.push_back(fs::weakly_canonical(root / m.AsString(), ec));
        }
        p.workspace = true;
        if (const Value* r = Field(doc, "registry")) {
            if (!TakeString(*r, "folder", p.registry, why, "registry")) {
                error = at + why;
                return false;
            }
            if (!p.registry.empty() && fs::path(p.registry).is_relative()) p.registry = (root / p.registry).generic_string();
        }
        return true;
    }
    const Value* proj = Field(doc, "project");
    if (!proj || !proj->IsMap()) {
        error = at + "no [project] table";
        return false;
    }
    for (const auto& kv : *proj->AsMap())
        if (kv.first != "name" && kv.first != "version" && kv.first != "kind" && kv.first != "main" &&
            kv.first != "description") {
            error = at + "unknown key project." + kv.first + " (known: name, version, kind, main, description)";
            return false;
        }
    if (!TakeString(*proj, "name", p.name, why, "project") || !TakeString(*proj, "version", p.version, why, "project") ||
        !TakeString(*proj, "kind", p.kind, why, "project") || !TakeString(*proj, "main", p.main, why, "project") ||
        !TakeString(*proj, "description", p.description, why, "project")) {
        error = at + why;
        return false;
    }
    if (!ValidName(p.name)) {
        error = at + "project.name `" + p.name + "` must be a lower-case letter, then lower-case letters, digits and _ "
                "(not `okay` or `engine`)";
        return false;
    }
    Version v;
    if (p.version.empty()) p.version = "0.1.0";
    if (!ParseVersion(p.version, v)) {
        error = at + "project.version `" + p.version + "` is not MAJOR.MINOR.PATCH (for example 0.1.0 or 1.0.0-beta.1)";
        return false;
    }
    if (const Value* b = Field(doc, "build")) {
        for (const auto& kv : *b->AsMap())
            if (kv.first != "release" && kv.first != "target" && kv.first != "output" && kv.first != "freestanding" &&
                kv.first != "entry" && kv.first != "library_paths") {
                error = at + "unknown key build." + kv.first +
                        " (known: release, target, output, freestanding, entry, library_paths)";
                return false;
            }
        if (!TakeBool(*b, "release", p.release, why, "build") || !TakeString(*b, "target", p.target, why, "build") ||
            !TakeString(*b, "output", p.output, why, "build") ||
            !TakeBool(*b, "freestanding", p.freestanding, why, "build") || !TakeString(*b, "entry", p.entry, why, "build")) {
            error = at + why;
            return false;
        }
        if (const Value* lp = Field(*b, "library_paths")) {
            if (!lp->IsArray()) {
                error = at + "build.library_paths must be a list of folders";
                return false;
            }
            for (const Value& f : *lp->AsArray()) {
                if (!f.IsString()) {
                    error = at + "build.library_paths must be a list of folders";
                    return false;
                }
                fs::path d = f.AsString();
                if (d.is_relative()) d = root / d;
                std::error_code ec;
                if (!fs::is_directory(d, ec)) {
                    error = at + "build.library_paths: " + f.AsString() + " is not a folder";
                    return false;
                }
                p.libraryPaths.push_back(Folder(d));
            }
        }
        Target t;
        if (!p.target.empty() && !ParseTarget(p.target, t)) {
            error = at + "build.target `" + p.target + "` is not one of " + TargetNames();
            return false;
        }
    }
    if (const Value* r = Field(doc, "registry")) {
        if (!TakeString(*r, "folder", p.registry, why, "registry")) {
            error = at + why;
            return false;
        }
        if (!p.registry.empty() && fs::path(p.registry).is_relative()) p.registry = (root / p.registry).generic_string();
    }
    if (const Value* d = Field(doc, "dependencies")) {
        for (const auto& kv : *d->AsMap()) {
            Dependency dep;
            dep.name = kv.first;
            dep.base = root;
            if (!ValidName(dep.name)) {
                error = at + "dependency `" + dep.name + "`: a package name is a lower-case letter, then lower-case "
                        "letters, digits and _";
                return false;
            }
            if (kv.second.IsString()) {
                dep.version = kv.second.AsString();
            } else if (kv.second.IsMap()) {
                for (const auto& f : *kv.second.AsMap())
                    if (f.first != "path" && f.first != "archive" && f.first != "version") {
                        error = at + "dependency `" + dep.name + "`: unknown key " + f.first + " (known: path, archive, version)";
                        return false;
                    }
                const std::string where = "dependencies." + dep.name;
                if (!TakeString(kv.second, "path", dep.path, why, where) ||
                    !TakeString(kv.second, "archive", dep.archive, why, where) ||
                    !TakeString(kv.second, "version", dep.version, why, where)) {
                    error = at + why;
                    return false;
                }
            } else {
                error = at + "dependency `" + dep.name + "` must be a version requirement or a table";
                return false;
            }
            const int sources = !dep.path.empty() + !dep.archive.empty() + (!dep.version.empty() && dep.path.empty() &&
                                                                              dep.archive.empty());
            if (sources != 1 || (!dep.path.empty() && !dep.archive.empty())) {
                error = at + "dependency `" + dep.name + "` needs exactly one of path, archive or version";
                return false;
            }
            Requirement req;
            if (!dep.version.empty() && !ParseRequirement(dep.version, req, why)) {
                error = at + "dependency `" + dep.name + "`: " + why;
                return false;
            }
            p.deps.push_back(dep);
        }
    }
    return true;
}

// The nearest folder from `start` upward that has an okayscript.toml; false when there is none.
bool FindProjectRoot(fs::path start, fs::path& root) {
    std::error_code ec;
    start = fs::absolute(start, ec);
    if (ec) return false;
    for (fs::path d = start;; d = d.parent_path()) {
        if (fs::is_regular_file(d / kProjectFile, ec)) {
            root = d;
            return true;
        }
        if (d == d.parent_path() || d.empty()) return false;
    }
}

// ---- the package archive: POSIX ustar ------------------------------------------------------------------------------

struct ArchiveEntry {
    std::string path;  // relative, '/' separated
    std::string data;
};

void PutOctal(char* field, std::size_t width, unsigned long long v) {
    // width-1 octal digits, then NUL
    std::string digits(width - 1, '0');
    for (std::size_t i = width - 1; i-- > 0;) {
        digits[i] = static_cast<char>('0' + (v & 7));
        v >>= 3;
    }
    std::memcpy(field, digits.data(), width - 1);
    field[width - 1] = '\0';
}

// The archive of the entries, in the order given; the same files always give the same bytes (no times, no owners).
bool WriteUstar(const std::vector<ArchiveEntry>& entries, std::string& out, std::string& error) {
    out.clear();
    for (const ArchiveEntry& e : entries) {
        char h[512];
        std::memset(h, 0, sizeof h);
        std::string name = e.path, prefix;
        if (name.size() > 100) {
            // split at a '/' so the name part fits 100 bytes and the prefix 155
            std::size_t cut = name.rfind('/', name.size() - 1);
            while (cut != std::string::npos && name.size() - cut - 1 > 100) cut = std::string::npos;
            if (cut == std::string::npos || cut > 155) {
                error = "the path " + e.path + " is too long for the package archive (at most 255 bytes, a name of 100)";
                return false;
            }
            prefix = name.substr(0, cut);
            name = name.substr(cut + 1);
        }
        std::memcpy(h, name.data(), name.size());
        PutOctal(h + 100, 8, 0644);
        PutOctal(h + 108, 8, 0);
        PutOctal(h + 116, 8, 0);
        PutOctal(h + 124, 12, e.data.size());
        PutOctal(h + 136, 12, 0);
        h[156] = '0';
        std::memcpy(h + 257, "ustar", 6);  // with its NUL
        std::memcpy(h + 263, "00", 2);
        std::memcpy(h + 345, prefix.data(), prefix.size());
        std::memset(h + 148, ' ', 8);
        unsigned sum = 0;
        for (unsigned char c : h) sum += c;
        char ck[16];
        std::snprintf(ck, sizeof ck, "%06o", sum);
        std::memcpy(h + 148, ck, 6);
        h[154] = '\0';
        h[155] = ' ';
        out.append(h, sizeof h);
        out += e.data;
        out.append((512 - e.data.size() % 512) % 512, '\0');
    }
    out.append(1024, '\0');
    return true;
}

bool ReadOctal(const char* field, std::size_t width, unsigned long long& v) {
    v = 0;
    std::size_t i = 0;
    while (i < width && field[i] == ' ') ++i;
    bool any = false;
    for (; i < width && field[i] >= '0' && field[i] <= '7'; ++i) {
        v = v * 8 + static_cast<unsigned>(field[i] - '0');
        any = true;
        if (v > (1ULL << 40)) return false;
    }
    for (; i < width; ++i)
        if (field[i] != ' ' && field[i] != '\0') return false;
    return any;
}

// A path inside an archive that stays inside the folder it is unpacked into: relative, no "..", no "." parts, no
// backslashes or drive letters.
bool SafeArchivePath(const std::string& p) {
    if (p.empty() || p[0] == '/' || p.find('\\') != std::string::npos || p.find(':') != std::string::npos) return false;
    std::stringstream parts(p);
    std::string part;
    while (std::getline(parts, part, '/'))
        if (part.empty() || part == "." || part == "..") return false;
    return p.back() != '/';
}

bool ReadUstar(const std::string& bytes, std::vector<ArchiveEntry>& entries, std::string& error) {
    entries.clear();
    std::size_t at = 0;
    while (at + 512 <= bytes.size()) {
        const char* h = bytes.data() + at;
        bool zero = true;
        for (int i = 0; i < 512 && zero; ++i) zero = h[i] == '\0';
        if (zero) return true;  // the end
        unsigned long long want = 0, size = 0;
        if (!ReadOctal(h + 148, 8, want) || !ReadOctal(h + 124, 12, size)) {
            error = "a damaged archive header at byte " + std::to_string(at);
            return false;
        }
        unsigned sum = 0;
        for (int i = 0; i < 512; ++i) sum += (i >= 148 && i < 156) ? ' ' : static_cast<unsigned char>(h[i]);
        if (sum != want) {
            error = "an archive header's checksum is wrong at byte " + std::to_string(at);
            return false;
        }
        std::string name(h, strnlen(h, 100)), prefix(h + 345, strnlen(h + 345, 155));
        if (!prefix.empty()) name = prefix + "/" + name;
        const char type = h[156];
        at += 512;
        if (size > bytes.size() - at) {
            error = "the archive ends inside " + name;
            return false;
        }
        if (type == '5') {  // a folder: made as its files are written
        } else if (type == '0' || type == '\0') {
            if (!SafeArchivePath(name)) {
                error = "the archive names a file outside its folder: " + name;
                return false;
            }
            entries.push_back({name, bytes.substr(at, static_cast<std::size_t>(size))});
        } else {
            error = "the archive has an entry that is not a file or a folder: " + name;
            return false;
        }
        at += static_cast<std::size_t>((size + 511) / 512 * 512);
    }
    error = "the archive has no end (two zero blocks)";
    return false;
}

// The files of a package: okayscript.toml, src/**, and README*/LICENSE* at the top, sorted.
bool PackageFiles(const Project& p, std::vector<ArchiveEntry>& entries, std::string& error) {
    entries.clear();
    std::vector<fs::path> files{p.root / kProjectFile};
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(p.root, ec)) {
        const std::string n = e.path().filename().string();
        if (e.is_regular_file() && (n.compare(0, 6, "README") == 0 || n.compare(0, 7, "LICENSE") == 0)) files.push_back(e.path());
    }
    if (fs::is_directory(p.root / "src"))
        for (const auto& e : fs::recursive_directory_iterator(p.root / "src", ec))
            if (e.is_regular_file()) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        ArchiveEntry a;
        a.path = f.lexically_relative(p.root).generic_string();
        if (!ReadBytes(f, a.data)) {
            error = "can't read " + f.generic_string();
            return false;
        }
        entries.push_back(a);
    }
    return true;
}

bool Unpack(const std::string& bytes, const fs::path& into, std::string& error) {
    std::vector<ArchiveEntry> entries;
    if (!ReadUstar(bytes, entries, error)) return false;
    std::error_code ec;
    fs::remove_all(into, ec);
    for (const ArchiveEntry& e : entries)
        if (!WriteBytes(into / fs::path(e.path), e.data)) {
            error = "can't write " + (into / e.path).generic_string();
            return false;
        }
    return true;
}

// The project file inside an archive's bytes.
bool ManifestInArchive(const std::string& bytes, const fs::path& tempDir, Project& p, std::string& error) {
    std::vector<ArchiveEntry> entries;
    if (!ReadUstar(bytes, entries, error)) return false;
    for (const ArchiveEntry& e : entries)
        if (e.path == kProjectFile) {
            std::error_code ec;
            fs::create_directories(tempDir, ec);
            if (!WriteBytes(tempDir / kProjectFile, e.data)) {
                error = "can't write " + (tempDir / kProjectFile).generic_string();
                return false;
            }
            const bool ok = LoadProject(tempDir, p, error);
            fs::remove_all(tempDir, ec);
            return ok;
        }
    error = "the archive has no okayscript.toml";
    return false;
}

// ---- resolving the dependencies ------------------------------------------------------------------------------------

struct Locked {
    std::string name, version, source;
    unsigned long long size = 0;
    std::string crc32;
    std::string sha256;
};

struct Resolved {
    std::string name, version, source;  // source: "path:<folder>", "archive:<file>", "registry:<folder>"
    fs::path root;                      // the package's folder (its okayscript.toml and src/)
    std::string archiveBytes;           // for an archive or registry package
    std::vector<std::string> needs;     // its own dependencies' names
};

bool LoadLock(const fs::path& root, std::map<std::string, Locked>& lock, std::string& error) {
    lock.clear();
    std::string text;
    if (!ReadBytes(root / kLockFile, text)) return true;  // none yet
    Value doc;
    std::string why;
    if (!ReadTomlDocument(text, doc, why)) {
        error = std::string(kLockFile) + ": " + why;
        return false;
    }
    const Value* pk = Field(doc, "package");
    if (!pk) return true;
    if (!pk->IsArray()) {
        error = std::string(kLockFile) + ": package must be an array of tables";
        return false;
    }
    for (const Value& t : *pk->AsArray()) {
        Locked l;
        std::string size;
        if (!TakeString(t, "name", l.name, why, "package") || !TakeString(t, "version", l.version, why, "package") ||
            !TakeString(t, "source", l.source, why, "package") || !TakeString(t, "crc32", l.crc32, why, "package") ||
            !TakeString(t, "sha256", l.sha256, why, "package")) {
            error = std::string(kLockFile) + ": " + why;
            return false;
        }
        if (const Value* s = Field(t, "size"))
            if (const std::int64_t* n = s->IntPtr()) l.size = static_cast<unsigned long long>(*n);
        lock[l.name] = l;
    }
    return true;
}

std::string LockText(const std::map<std::string, Resolved>& packages) {
    std::string s = "# Written by `okayscript fetch`; keep it with the project so every build gets the same packages.\n"
                    "# sha256 (libsodium) is each archive's checksum; crc32, written only where libsodium was missing,\n"
                    "# catches an archive that changed by accident and is not a security check.\nversion = 1\n";
    for (const auto& kv : packages) {
        const Resolved& r = kv.second;
        s += "\n[[package]]\nname = " + Quoted(r.name) + "\nversion = " + Quoted(r.version) + "\nsource = " +
             Quoted(r.source) + "\n";
        if (!r.archiveBytes.empty()) {
            s += "size = " + std::to_string(r.archiveBytes.size()) + "\n";
            std::string hex, why;
            if (Sha256Hex(r.archiveBytes, hex, why))
                s += "sha256 = " + Quoted(hex) + "\n";
            else
                s += "crc32 = " + Quoted(Hex32(Crc32(reinterpret_cast<const unsigned char*>(r.archiveBytes.data()),
                                                     r.archiveBytes.size()))) + "\n";
        }
        if (!r.needs.empty()) {
            s += "dependencies = [";
            for (std::size_t i = 0; i < r.needs.size(); ++i) s += (i ? ", " : "") + Quoted(r.needs[i]);
            s += "]\n";
        }
    }
    return s;
}

// The versions a folder registry has of `name`: <registry>/<name>/<name>-<version>.tar.
std::vector<Version> RegistryVersions(const std::string& registry, const std::string& name) {
    std::vector<Version> out;
    std::error_code ec;
    const fs::path dir = fs::path(registry) / name;
    if (!fs::is_directory(dir, ec)) return out;
    const std::string prefix = name + "-";
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const std::string f = e.path().filename().string();
        if (f.size() <= prefix.size() + 4 || f.compare(0, prefix.size(), prefix) != 0 || f.compare(f.size() - 4, 4, ".tar") != 0)
            continue;
        Version v;
        if (ParseVersion(f.substr(prefix.size(), f.size() - prefix.size() - 4), v)) out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}

fs::path RegistryFile(const std::string& registry, const std::string& name, const std::string& version) {
    return fs::path(registry) / name / (name + "-" + version + ".tar");
}

class Resolver {
public:
    Resolver(const Project& top, bool update) : top_(top), update_(update) {}

    // Every package the project needs, by name; false with `error` on a conflict or a missing package.
    bool Run(std::map<std::string, Resolved>& out, std::string& error) {
        if (!LoadLock(top_.root, lock_, error)) return false;
        // Requirements found in one pass are kept for the next, until a pass picks versions that meet them all.
        for (int pass = 0; pass < 32; ++pass) {
            packages_.clear();
            bool again = false;
            std::vector<std::pair<Dependency, std::string>> work;  // the dependency and who asked for it
            for (const Dependency& d : top_.deps) work.push_back({d, top_.name});
            for (std::size_t i = 0; i < work.size(); ++i) {
                const Dependency d = work[i].first;
                const std::string from = work[i].second;
                if (d.name == top_.name) {
                    error = from + " depends on " + d.name + ", the project itself";
                    return false;
                }
                if (!d.version.empty() && d.path.empty() && d.archive.empty()) {
                    Requirement req;
                    ParseRequirement(d.version, req, error);
                    auto& list = requirements_[d.name];
                    bool known = false;
                    for (const auto& r : list) known = known || (r.first.text == req.text && r.second == from);
                    if (!known) list.push_back({req, from});
                }
                auto got = packages_.find(d.name);
                if (got != packages_.end()) {
                    if (!Agrees(got->second, d, from, error, again)) return false;
                    continue;
                }
                Resolved r;
                Project dp;
                if (!Pick(d, from, r, dp, error)) return false;
                for (const Dependency& sub : dp.deps) {
                    if (!r.source.empty() && r.source.compare(0, 5, "path:") != 0 && (!sub.path.empty() || !sub.archive.empty())) {
                        error = "package " + d.name + " " + r.version + " depends on " + sub.name +
                                " by path or archive; a published package takes its dependencies from the registry";
                        return false;
                    }
                    r.needs.push_back(sub.name);
                    work.push_back({sub, d.name});
                }
                packages_[d.name] = r;
            }
            // every registry package must meet every requirement found
            for (auto& kv : packages_) {
                if (kv.second.source.compare(0, 9, "registry:") != 0) continue;
                Version v;
                ParseVersion(kv.second.version, v);
                for (const auto& r : requirements_[kv.first])
                    if (!r.first.Allows(v)) again = true;
            }
            if (!again) {
                out = packages_;
                return true;
            }
        }
        error = "the dependencies did not settle on one version each";
        return false;
    }

private:
    // A package met again: the same source, and (for the registry) a version every requirement allows.
    bool Agrees(const Resolved& r, const Dependency& d, const std::string& from, std::string& error, bool& again) {
        const bool registry = d.path.empty() && d.archive.empty();
        if (registry != (r.source.compare(0, 9, "registry:") == 0)) {
            error = "package " + d.name + " is asked for by path or archive and from the registry (" + from + ")";
            return false;
        }
        if (!registry) {
            const std::string src = d.path.empty() ? Source("archive", Canonical(d.base / d.archive))
                                                   : Source("path", Canonical(d.base / d.path));
            if (src != r.source) {
                error = "package " + d.name + " comes from two places: " + r.source.substr(r.source.find(':') + 1) + " and " +
                        src.substr(src.find(':') + 1) + " (" + from + ")";
                return false;
            }
            return true;
        }
        Requirement req;
        ParseRequirement(d.version, req, error);
        Version v;
        ParseVersion(r.version, v);
        if (!req.Allows(v)) again = true;  // the next pass picks again with this requirement too
        return true;
    }

    static std::string Canonical(const fs::path& p) {
        std::error_code ec;
        fs::path c = fs::weakly_canonical(p, ec);
        return (ec ? p.lexically_normal() : c).generic_string();
    }

    // A source as the lock file writes it: "<kind>:<folder or file>", relative to the project when it can be, so the
    // lock file means the same on another machine.
    std::string Source(const char* kind, const std::string& canonical) const {
        std::error_code ec;
        fs::path rel = fs::path(canonical).lexically_relative(fs::weakly_canonical(top_.root, ec));
        const std::string r = rel.empty() ? canonical : rel.generic_string();
        return std::string(kind) + ":" + r;
    }

    bool Pick(const Dependency& d, const std::string& from, Resolved& r, Project& dp, std::string& error) {
        r.name = d.name;
        if (!d.path.empty()) {
            const std::string root = Canonical(d.base / d.path);
            if (!LoadProject(root, dp, error)) {
                error = "dependency " + d.name + " (" + from + "): " + error;
                return false;
            }
            r.source = Source("path", root);
            r.root = root;
        } else {
            std::string file;
            if (!d.archive.empty()) {
                file = Canonical(d.base / d.archive);
                r.source = Source("archive", file);
            } else {
                const std::string reg = top_.registry.empty() ? EnvRegistry() : top_.registry;
                if (reg.empty()) {
                    error = "dependency " + d.name + " (" + from + ") comes from a registry, and none is set: add "
                            "[registry] folder = \"...\" to okayscript.toml or set OKAYSCRIPT_REGISTRY (the hosted "
                            "registry waits on the owner's go-ahead)";
                    return false;
                }
                Version chosen;
                if (!Choose(d.name, reg, chosen, error)) return false;
                file = RegistryFile(reg, d.name, chosen.Text()).generic_string();
                r.source = Source("registry", Canonical(reg));
            }
            if (!ReadBytes(file, r.archiveBytes)) {
                error = "dependency " + d.name + " (" + from + "): can't read " + file;
                return false;
            }
            if (!ManifestInArchive(r.archiveBytes, top_.root / ".okayscript" / "tmp", dp, error)) {
                error = "dependency " + d.name + " (" + file + "): " + error;
                return false;
            }
            // the lock: the same version from the same place must have the same bytes
            auto l = lock_.find(d.name);
            if (l != lock_.end() && l->second.source == r.source && l->second.version == dp.version) {
                // a recorded SHA-256 is checked with SHA-256 only (never with something weaker); an older CRC-32 lock with
                // CRC-32 until the lock is written again
                std::string got, want, kind;
                if (!l->second.sha256.empty()) {
                    kind = "sha256";
                    want = l->second.sha256;
                    std::string why;
                    if (!Sha256Hex(r.archiveBytes, got, why)) {
                        error = "package " + d.name + ": okayscript.lock records its SHA-256, and " + why +
                                ", so it cannot be checked (install libsodium)";
                        return false;
                    }
                } else if (!l->second.crc32.empty()) {
                    kind = "crc32";
                    want = l->second.crc32;
                    got = Hex32(Crc32(reinterpret_cast<const unsigned char*>(r.archiveBytes.data()), r.archiveBytes.size()));
                }
                if (!kind.empty() && (got != want || l->second.size != r.archiveBytes.size())) {
                    error = "package " + d.name + " " + dp.version + " is not the archive okayscript.lock recorded (" + file +
                            " changed: size " + std::to_string(r.archiveBytes.size()) + ", " + kind + " " + got +
                            "; locked size " + std::to_string(l->second.size) + ", " + kind + " " + want + ")";
                    return false;
                }
            }
            r.root = top_.root / ".okayscript" / "packages" / (d.name + "-" + dp.version);
        }
        if (dp.name != d.name) {
            error = "dependency " + d.name + " (" + from + ") is the package `" + dp.name + "`; name it " + dp.name;
            return false;
        }
        if (dp.kind != "library") {
            error = "dependency " + d.name + " is a " + (dp.kind.empty() ? std::string("project with no kind") : dp.kind) +
                    "; only a library (kind = \"library\") can be a dependency";
            return false;
        }
        r.version = dp.version;
        for (Dependency& sub : dp.deps) sub.base = r.root;
        return true;
    }

    static std::string EnvRegistry() {
        const char* e = std::getenv("OKAYSCRIPT_REGISTRY");
        return e ? std::string(e) : std::string();
    }

    // The highest version in the registry that every requirement so far allows; the locked one when it still does
    // (unless --update).
    bool Choose(const std::string& name, const std::string& reg, Version& chosen, std::string& error) {
        const std::vector<Version> have = RegistryVersions(reg, name);
        const auto& reqs = requirements_[name];
        auto allowed = [&](const Version& v) {
            for (const auto& r : reqs)
                if (!r.first.Allows(v)) return false;
            return true;
        };
        auto l = lock_.find(name);
        Version lockedV;
        if (!update_ && l != lock_.end() && ParseVersion(l->second.version, lockedV) && allowed(lockedV) &&
            std::find(have.begin(), have.end(), lockedV) != have.end()) {
            chosen = lockedV;
            return true;
        }
        for (auto it = have.rbegin(); it != have.rend(); ++it)
            if (allowed(*it)) {
                chosen = *it;
                return true;
            }
        error = "no version of package " + name + " in the registry " + reg + " meets ";
        for (std::size_t i = 0; i < reqs.size(); ++i)
            error += (i ? ", " : "") + reqs[i].first.text + " (" + reqs[i].second + ")";
        error += have.empty() ? "; it has none" : "; it has ";
        for (std::size_t i = 0; i < have.size(); ++i) error += (i ? ", " : "") + have[i].Text();
        return false;
    }

    const Project& top_;
    bool update_;
    std::map<std::string, Locked> lock_;
    std::map<std::string, Resolved> packages_;
    std::map<std::string, std::vector<std::pair<Requirement, std::string>>> requirements_;
};

// The library search path, OKAYSCRIPT_PATH (the script VM reads the same, okayscript/cli/main.cpp): folders separated
// by ':' (';' on Windows); `name=folder` is the package `name`'s source folder, a plain folder is searched for any import.
// Added after the project's own folders.
void AddEnvironmentPaths(PackagePaths& paths) {
    const char* env = std::getenv("OKAYSCRIPT_PATH");
    if (!env) return;
    std::stringstream ss(env);
    std::string item;
    while (std::getline(ss, item, kPathSeparator)) {
        if (item.empty()) continue;
        const std::size_t eq = item.find('=');
        if (eq != std::string::npos && eq > 0 && item.find_first_of("/\\") > eq) {
            const std::string name = item.substr(0, eq), dir = Folder(item.substr(eq + 1));
            if (!paths.packages.count(name)) paths.packages[name] = dir;
        } else if (std::find(paths.dirs.begin(), paths.dirs.end(), Folder(item)) == paths.dirs.end()) {
            paths.dirs.push_back(Folder(item));
        }
    }
}

// The workspace that lists `root` as a member: the nearest folder above it whose okayscript.toml has [workspace] with
// it among the members. False when there is none.
bool FindWorkspace(const fs::path& root, Project& ws) {
    std::error_code ec;
    const fs::path self = fs::weakly_canonical(root, ec);
    for (fs::path d = self.parent_path(); !d.empty(); d = d.parent_path()) {
        if (fs::is_regular_file(d / kProjectFile, ec)) {
            std::string error;
            Project w;
            if (LoadProject(d, w, error) && w.workspace &&
                std::find(w.members.begin(), w.members.end(), self) != w.members.end()) {
                ws = w;
                return true;
            }
        }
        if (d == d.parent_path()) break;
    }
    return false;
}

// Resolves the project's packages, unpacks the archives that are not unpacked yet (or changed), writes the lock file
// when it changed, and sets the import search to the project and its packages.
bool PrepareProject(const Project& given, bool update, bool verbose, std::string& error) {
    Project p = given;
    // a member of a workspace: the workspace's registry, unless its own names one
    Project ws;
    const bool inWorkspace = FindWorkspace(p.root, ws);
    if (inWorkspace && p.registry.empty()) p.registry = ws.registry;
    std::map<std::string, Resolved> packages;
    if (!p.deps.empty()) {
        Resolver r(p, update);
        if (!r.Run(packages, error)) return false;
        for (const auto& kv : packages) {
            const Resolved& pk = kv.second;
            if (pk.archiveBytes.empty()) continue;
            const fs::path stamp = pk.root / ".okayscript-archive-crc32";
            const std::string crc = Hex32(Crc32(reinterpret_cast<const unsigned char*>(pk.archiveBytes.data()), pk.archiveBytes.size()));
            std::string had;
            if (ReadBytes(stamp, had) && had == crc && fs::is_regular_file(pk.root / kProjectFile)) continue;
            if (!Unpack(pk.archiveBytes, pk.root, error)) {
                error = "package " + pk.name + ": " + error;
                return false;
            }
            WriteBytes(stamp, crc);
            if (verbose) std::cout << "unpacked " << pk.name << " " << pk.version << "\n";
        }
    }
    // the lock file: written when it changed; with no dependencies, only when there is one already (to empty it)
    {
        const std::string text = LockText(packages);
        std::string old;
        const bool had = ReadBytes(p.root / kLockFile, old);
        if ((had || !p.deps.empty()) && old != text) {
            if (!WriteBytes(p.root / kLockFile, text)) {
                error = "can't write " + (p.root / kLockFile).generic_string();
                return false;
            }
            std::string hex, why;
            if (text.find("\ncrc32 = ") != std::string::npos && !Sha256Hex(std::string(), hex, why))
                std::cerr << "okayscript: warning: " << why << ", so okayscript.lock records CRC-32 (an accident check, not a "
                             "security check) instead of SHA-256\n";
        }
    }
    if (verbose) {
        std::cout << p.name << " " << p.version << "\n";
        for (const auto& kv : packages) {
            const Resolved& r = kv.second;
            std::cout << "  " << r.name << " " << r.version << "  " << r.source << "\n";
        }
        if (packages.empty()) std::cout << "  (no dependencies)\n";
    }
    PackagePaths paths;
    if (fs::is_directory(p.root / "src")) paths.dirs.push_back(Folder(p.root / "src"));
    for (const std::string& d : p.libraryPaths) paths.dirs.push_back(d);
    paths.packages[p.name] = Folder(p.root / "src");
    for (const auto& kv : packages) paths.packages[kv.first] = Folder(kv.second.root / "src");
    if (inWorkspace)  // the workspace's libraries, by name, without a dependency line (a dependency of that name wins)
        for (const fs::path& m : ws.members) {
            Project mp;
            std::string why;
            if (LoadProject(m, mp, why) && mp.kind == "library" && !paths.packages.count(mp.name))
                paths.packages[mp.name] = Folder(m / "src");
        }
    AddEnvironmentPaths(paths);
    SetPackagePaths(paths);
    // the script VM (`okayscript script`, okayscript/cli/main.cpp) finds imports through OKAYSCRIPT_PATH: the same folders
    std::string env;
    for (const std::string& d : paths.dirs) env += (env.empty() ? "" : std::string(1, kPathSeparator)) + d;
    for (const auto& kv : paths.packages)
        env += (env.empty() ? "" : std::string(1, kPathSeparator)) + kv.first + "=" + kv.second;
#ifdef _WIN32
    _putenv_s("OKAYSCRIPT_PATH", env.c_str());
#else
    setenv("OKAYSCRIPT_PATH", env.c_str(), 1);
#endif
    return true;
}

// ---- the commands ---------------------------------------------------------------------------------------------------

// The templates that build and run today, and the application types that wait on a capability.
struct TemplateInfo {
    const char* name;
    const char* what;
};
const TemplateInfo kTemplates[] = {
    {"cli", "a command-line tool (a program with arguments, a module, a test)"},
    {"library", "a library others add as a package (modules, tests, a benchmark)"},
    {"server", "a TCP server: one request line in, one reply line out (okay.net)"},
    {"game-server", "a dedicated game server: a fixed-rate tick loop over UDP (okay.net)"},
    {"website", "a static website: the program writes its HTML pages into public/"},
    {"embedded", "code for a device with no operating system (--freestanding), its logic tested on this machine"},
};
const TemplateInfo kWaiting[] = {
    {"webapp", "an HTTP server library and a development server"},
    {"desktop", "a desktop UI library for OkayScript programs"},
    {"mobile", "Android and iOS packaging of OkayScript programs"},
    {"game", "2D/3D rendering, audio and input for standalone OkayScript programs (games in OkayEngine are made in the editor)"},
    {"system", "boot code and linker scripts for kernels; device code works today with `embedded`"},
};

int ScaffoldCommand(int argc, char** argv) {
    std::vector<std::string> pos;
    std::string into;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--list" || a == "--help" || a == "-h") {
            std::cout << "usage: okayscript new <template> <name> [--path <folder>]\n"
                         "  makes the folder <name> (or --path) with an okayscript.toml and the template's files\ntemplates:\n";
            for (const TemplateInfo& t : kTemplates) std::printf("  %-12s %s\n", t.name, t.what);
            std::cout << "not yet (each waits on what is named):\n";
            for (const TemplateInfo& t : kWaiting) std::printf("  %-12s %s\n", t.name, t.what);
            return 0;
        }
        if (a == "--path") {
            if (i + 1 >= argc) return Fail("--path needs a folder", 64);
            into = argv[++i];
        } else if (!a.empty() && a[0] == '-') {
            return Fail("unknown option " + a + " (okayscript new --help)", 64);
        } else {
            pos.push_back(a);
        }
    }
    if (pos.size() != 2) return Fail("usage: okayscript new <template> <name> [--path <folder>] (okayscript new --list)", 64);
    const std::string& templ = pos[0];
    const std::string& name = pos[1];
    for (const TemplateInfo& t : kWaiting)
        if (templ == t.name) return Fail("no `" + templ + "` template yet: it waits on " + t.what, 64);
    bool known = false;
    for (const TemplateInfo& t : kTemplates) known = known || templ == t.name;
    if (!known) return Fail("no template `" + templ + "` (okayscript new --list)", 64);
    if (!ValidName(name))
        return Fail("a project name is a lower-case letter, then lower-case letters, digits and _ (not `okay` or `engine`): " +
                    name, 64);
    const fs::path dir = into.empty() ? fs::path(name) : fs::path(into);
    std::error_code ec;
    if (fs::exists(dir, ec) && !fs::is_empty(dir, ec)) return Fail(dir.generic_string() + " already exists and is not empty", 73);
    int written = 0;
    for (const TemplateFile& f : TemplateFiles()) {
        if (templ != f.templ) continue;
        std::string text = f.text, path = f.path;
        for (std::string* s : {&text, &path})
            for (std::size_t at = 0; (at = s->find("template_project", at)) != std::string::npos; at += name.size())
                s->replace(at, 16, name);
        if (!WriteBytes(dir / path, text)) return Fail("can't write " + (dir / path).generic_string(), 73);
        ++written;
    }
    if (written == 0) return Fail("the template `" + templ + "` has no files in this build", 70);
    std::cout << "made " << dir.generic_string() << " (" << templ << ", " << written << " files)\n";
    return 0;
}

std::string Rel(const fs::path& p) {
    std::error_code ec;
    fs::path r = fs::relative(p, fs::current_path(ec), ec);
    return (ec || r.empty() ? p : r).generic_string();
}

// Finds and prepares the project for a command; prints why not and gives the exit code when it fails.
int OpenProject(const fs::path& from, Project& p, bool update, bool verbose, bool required) {
    fs::path root;
    if (!FindProjectRoot(from, root)) {
        if (required)
            return Fail("no okayscript.toml in this folder or above it (okayscript new <template> <name> makes a project)", 64);
        return -1;
    }
    std::string error;
    if (!LoadProject(root, p, error)) return Fail(error, 2);
    if (p.workspace) {
        if (!required) return -1;
        return Fail(Rel(root / kProjectFile) + " is a workspace: run this inside one of its members", 64);
    }
    if (!PrepareProject(p, update, verbose, error)) return Fail(error, 2);
    return 0;
}


// `okayscript build|run|check` with no file: the project's main program (a library: its main module, as an object).
int BuildProject(int argc, char** argv, const ProjectTools& tools) {
    const std::string cmd = argv[1];
    Project p;
    int rc = OpenProject(".", p, false, false, true);
    if (rc != 0) return rc;
    std::vector<std::string> pass, runArgs;
    bool release = p.release, haveTarget = false, haveOut = false, haveEmit = false, dashdash = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (cmd == "run" && (dashdash || a.empty() || a[0] != '-')) {
            runArgs.push_back(a);
            continue;
        }
        if (cmd == "run" && a == "--") {
            dashdash = true;
            continue;
        }
        if (a == "--release") {
            release = true;
            continue;
        }
        if (a == "--target") haveTarget = true;
        if (a == "-o") haveOut = true;
        if (a == "--emit") haveEmit = true;
        pass.push_back(a);
    }
    const bool library = p.main.empty();
    if (library && cmd == "run") return Fail("project " + p.name + " is a library (no project.main): nothing to run; "
                                             "`okayscript test` runs its tests", 64);
    if (p.freestanding && cmd == "run")
        return Fail("project " + p.name + " is freestanding (no operating system under it): build it with `okayscript "
                    "build` and start it on the device; `okayscript test` runs its logic's tests here", 64);
    const fs::path input = library ? p.root / "src" / (p.name + ".okay") : p.root / p.main;
    std::error_code ec;
    if (!fs::is_regular_file(input, ec))
        return Fail(library ? "library " + p.name + " has no src/" + p.name + ".okay (its main module)"
                            : "project.main " + p.main + " does not exist", 66);
    std::vector<std::string> args{"okayscript", cmd, Rel(input)};
    if (release && cmd != "check") args.push_back("--release");
    if (!p.target.empty() && !haveTarget && cmd != "run") {
        args.push_back("--target");
        args.push_back(p.target);
    }
    if (p.freestanding) {
        args.push_back("--freestanding");
        if (!p.entry.empty() && !library) {
            args.push_back("--entry");
            args.push_back(p.entry);
        }
    }
    if (library && !haveEmit) {
        args.push_back("--emit");
        args.push_back("obj");
    }
    std::string shown;  // the output, for the "built" line
    for (std::size_t i = 0; i + 1 < pass.size(); ++i)
        if (pass[i] == "-o") shown = pass[i + 1];
    if (cmd == "build" && !haveOut) {
        std::string out = p.output;
        if (out.empty()) {
            Target t = HostTarget();
            std::string tn = p.target;
            for (std::size_t i = 0; i + 1 < pass.size(); ++i)
                if (pass[i] == "--target") tn = pass[i + 1];
            if (!tn.empty()) ParseTarget(tn, t);
            out = "build/" + p.name + (library ? ".o" : t == Target::WindowsX64 ? ".exe" : "");
        }
        const fs::path outPath = fs::path(out).is_relative() ? p.root / out : fs::path(out);
        fs::create_directories(outPath.parent_path(), ec);
        shown = Rel(outPath);
        args.push_back("-o");
        args.push_back(shown);
    }
    for (const std::string& a : pass) args.push_back(a);
    for (const std::string& a : runArgs) args.push_back(a);
    rc = tools.native(args);
    if (rc == 0 && cmd == "build") std::cout << "built " << shown << "\n";
    return rc;
}

// `okayscript test|bench|doc` with no file or folder named, in a project: its folders.
int ProjectFolders(int argc, char** argv, const ProjectTools& tools) {
    const std::string cmd = argv[1];
    Project p;
    int rc = OpenProject(".", p, false, false, true);
    if (rc != 0) return rc;
    std::vector<std::string> args{"okayscript", cmd};
    std::error_code ec;
    if (cmd == "doc") {
        args.push_back(Rel(p.root / "src"));
    } else {
        for (const char* d : {"src", cmd == "test" ? "tests" : "bench"})
            if (fs::is_directory(p.root / d, ec)) args.push_back(Rel(p.root / d));
    }
    bool haveOut = false;
    for (int i = 2; i < argc; ++i) {
        args.push_back(argv[i]);
        haveOut = haveOut || std::strcmp(argv[i], "-o") == 0;
    }
    if (cmd == "doc" && !haveOut) {
        args.push_back("-o");
        args.push_back(Rel(p.root / "build" / "doc"));
        fs::create_directories(p.root / "build" / "doc", ec);
    }
    if (args.size() == 2) return Fail("project " + p.name + " has no src folder", 66);
    return cmd == "doc" ? tools.doc(args) : tools.test(args);
}

// Puts `line` (name = ...) into [dependencies], replacing the dependency's line when it has one.
bool AddDependencyLine(const fs::path& file, const std::string& name, const std::string& line, std::string& error) {
    std::string text;
    if (!ReadBytes(file, text)) {
        error = "can't read " + file.generic_string();
        return false;
    }
    std::vector<std::string> lines;
    std::stringstream ss(text);
    std::string l;
    while (std::getline(ss, l)) lines.push_back(l);
    int section = -1, end = static_cast<int>(lines.size());
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        const std::string t = Trimmed(lines[static_cast<std::size_t>(i)]);
        if (t.empty() || t[0] != '[') continue;
        if (section >= 0) {
            end = i;
            break;
        }
        if (t == "[dependencies]") section = i;
    }
    if (section < 0) {
        lines.push_back("");
        lines.push_back("[dependencies]");
        lines.push_back(line);
    } else {
        bool replaced = false;
        for (int i = section + 1; i < end && !replaced; ++i) {
            const std::string t = Trimmed(lines[static_cast<std::size_t>(i)]);
            const std::size_t eq = t.find('=');
            if (eq != std::string::npos && Trimmed(t.substr(0, eq)) == name) {
                lines[static_cast<std::size_t>(i)] = line;
                replaced = true;
            }
        }
        if (!replaced) {
            int at = end;
            while (at > section + 1 && Trimmed(lines[static_cast<std::size_t>(at - 1)]).empty()) --at;
            lines.insert(lines.begin() + at, line);
        }
    }
    std::string out;
    for (const std::string& s : lines) out += s + "\n";
    if (!WriteBytes(file, out)) {
        error = "can't write " + file.generic_string();
        return false;
    }
    return true;
}

// Takes the dependency's line out of [dependencies]; false when it has none.
bool RemoveDependencyLine(const fs::path& file, const std::string& name, std::string& error) {
    std::string text;
    if (!ReadBytes(file, text)) {
        error = "can't read " + file.generic_string();
        return false;
    }
    std::stringstream ss(text);
    std::string l, out;
    bool inDeps = false, found = false;
    while (std::getline(ss, l)) {
        const std::string t = Trimmed(l);
        if (!t.empty() && t[0] == '[') inDeps = t == "[dependencies]";
        const std::size_t eq = t.find('=');
        if (inDeps && !found && eq != std::string::npos && Trimmed(t.substr(0, eq)) == name) {
            found = true;
            continue;
        }
        out += l + "\n";
    }
    if (!found) {
        error = "okayscript.toml has no dependency " + name;
        return false;
    }
    if (!WriteBytes(file, out)) {
        error = "can't write " + file.generic_string();
        return false;
    }
    return true;
}

int RemoveCommand(int argc, char** argv) {
    if (argc == 3 && (std::strcmp(argv[2], "--help") == 0 || std::strcmp(argv[2], "-h") == 0)) {
        std::cout << "usage: okayscript remove <name>\n  takes the dependency out of okayscript.toml and okayscript.lock\n";
        return 0;
    }
    if (argc != 3 || argv[2][0] == '-') return Fail("usage: okayscript remove <name>", 64);
    const std::string name = argv[2];
    fs::path root;
    if (!FindProjectRoot(".", root)) return Fail("no okayscript.toml in this folder or above it", 64);
    std::string error, backup;
    Project before;
    if (LoadProject(root, before, error) && before.workspace)
        return Fail("this is a workspace: remove a dependency inside the member that has it", 64);
    ReadBytes(root / kProjectFile, backup);
    if (!RemoveDependencyLine(root / kProjectFile, name, error)) return Fail(error, 64);
    Project p;
    if (!LoadProject(root, p, error) || !PrepareProject(p, false, false, error)) {
        WriteBytes(root / kProjectFile, backup);
        return Fail(error + " (okayscript.toml is unchanged)");
    }
    std::cout << "removed " << name << "\n";
    return 0;
}

int AddCommand(int argc, char** argv) {
    std::string name, path, archive, version;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--path" || a == "--archive" || a == "--version") {
            if (i + 1 >= argc) return Fail(a + " needs a value", 64);
            (a == "--path" ? path : a == "--archive" ? archive : version) = argv[++i];
        } else if (a == "--help" || a == "-h") {
            std::cout << "usage: okayscript add <name> (--path <folder> | --archive <file.tar> | --version <requirement>)\n"
                         "  adds the dependency to okayscript.toml, then fetches it (okayscript fetch)\n";
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            return Fail("unknown option " + a + " (okayscript add --help)", 64);
        } else if (name.empty()) {
            name = a;
        } else {
            return Fail("one dependency at a time", 64);
        }
    }
    if (name.empty() || (path.empty() + archive.empty() + version.empty()) != 2)
        return Fail("usage: okayscript add <name> (--path <folder> | --archive <file.tar> | --version <requirement>)", 64);
    if (!ValidName(name)) return Fail("`" + name + "` is not a package name", 64);
    fs::path root;
    if (!FindProjectRoot(".", root)) return Fail("no okayscript.toml in this folder or above it", 64);
    std::string error;
    Requirement req;
    if (!version.empty() && !ParseRequirement(version, req, error)) return Fail(error, 64);
    // paths are written relative to the project, as typed from the current folder
    auto relToRoot = [&](const std::string& s) {
        std::error_code ec;
        fs::path abs = fs::absolute(s, ec);
        fs::path r = fs::relative(abs, root, ec);
        return (ec || r.empty() ? abs : r).generic_string();
    };
    const std::string line = name + " = " + (!path.empty() ? "{ path = " + Quoted(relToRoot(path)) + " }"
                                             : !archive.empty() ? "{ archive = " + Quoted(relToRoot(archive)) + " }"
                                                                : Quoted(version));
    Project before;
    if (!LoadProject(root, before, error)) return Fail(error);
    if (before.workspace) return Fail("this is a workspace: add a dependency inside the member that needs it", 64);
    std::string backup;
    ReadBytes(root / kProjectFile, backup);
    if (!AddDependencyLine(root / kProjectFile, name, line, error)) return Fail(error, 73);
    Project p;
    if (!LoadProject(root, p, error) || !PrepareProject(p, false, false, error)) {
        WriteBytes(root / kProjectFile, backup);  // leave the project as it was
        return Fail(error + " (okayscript.toml is unchanged)");
    }
    std::cout << "added " << line << "\n";
    return 0;
}

// A command at a workspace's root: run in each member's folder in the listed order; every member runs, and the result is
// the first failure's exit code (0 when all passed). `run` has no meaning there.
int EachMember(const Project& ws, int argc, char** argv, const std::function<int(int, char**)>& command) {
    if (std::strcmp(argv[1], "run") == 0) return Fail("this is a workspace: run a program inside its member's folder", 64);
    std::error_code ec;
    const fs::path back = fs::current_path(ec);
    int rc = 0, failed = 0;
    for (const fs::path& m : ws.members) {
        std::cout << "== " << Rel(m) << "\n" << std::flush;
        fs::current_path(m, ec);
        const int r = command(argc, argv);
        fs::current_path(back, ec);
        if (r != 0) {
            ++failed;
            if (rc == 0) rc = r;
        }
    }
    std::cout << "workspace: " << ws.members.size() << (ws.members.size() == 1 ? " member, " : " members, ") << failed
              << " failed\n";
    return rc;
}

int FetchCommand(int argc, char** argv) {
    bool update = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--update") update = true;
        else if (a == "--help" || a == "-h") {
            std::cout << "usage: okayscript fetch [--update]\n"
                         "  resolves the dependencies, unpacks archives into .okayscript/packages and writes okayscript.lock;\n"
                         "  a locked registry version is kept while it still meets the requirement, unless --update\n";
            return 0;
        } else
            return Fail("unknown option " + a + " (okayscript fetch --help)", 64);
    }
    fs::path root;
    Project top;
    std::string why;
    if (FindProjectRoot(".", root) && LoadProject(root, top, why) && top.workspace)
        return EachMember(top, argc, argv, [update](int, char**) {
            Project p;
            return OpenProject(".", p, update, true, true);
        });
    Project p;
    return OpenProject(".", p, update, true, true);
}

// `okayscript pack` and `okayscript publish`.
int PackCommand(int argc, char** argv) {
    const bool publish = std::strcmp(argv[1], "publish") == 0;
    std::string out, registry;
    bool dry = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if ((a == "-o" && !publish) || (a == "--registry" && publish)) {
            if (i + 1 >= argc) return Fail(a + " needs a value", 64);
            (publish ? registry : out) = argv[++i];
        } else if (a == "--dry-run" && publish) {
            dry = true;
        } else if (a == "--help" || a == "-h") {
            std::cout << (publish ? "usage: okayscript publish [--registry <folder>] [--dry-run]\n"
                                    "  checks the library, packs it and puts it in the registry folder as\n"
                                    "  <name>/<name>-<version>.tar (a version already there is never replaced)\n"
                                  : "usage: okayscript pack [-o <file.tar>]\n"
                                    "  checks the library and writes its package archive (default build/<name>-<version>.tar)\n");
            return 0;
        } else {
            return Fail("unknown option " + a, 64);
        }
    }
    Project p;
    int rc = OpenProject(".", p, false, false, true);
    if (rc != 0) return rc;
    if (p.kind != "library") return Fail("only a library is a package (project.kind = \"library\"); " + p.name + " is " +
                                         (p.kind.empty() ? std::string("no kind") : p.kind), 64);
    for (const Dependency& d : p.deps)
        if (!d.path.empty() || !d.archive.empty())
            return Fail("dependency " + d.name + " is a path or an archive; a package takes its dependencies from the "
                        "registry (a version requirement)", 64);
    std::vector<ArchiveEntry> entries;
    std::string error, bytes;
    if (!PackageFiles(p, entries, error) || !WriteUstar(entries, bytes, error)) return Fail(error);
    const std::string file = p.name + "-" + p.version + ".tar";
    if (!publish) {
        const fs::path dest = out.empty() ? p.root / "build" / file : fs::path(out);
        if (!WriteBytes(dest, bytes)) return Fail("can't write " + dest.generic_string(), 73);
        std::cout << "packed " << Rel(dest) << " (" << entries.size() << " files, " << bytes.size() << " bytes)\n";
        return 0;
    }
    if (registry.empty()) registry = p.registry;
    if (registry.empty())
        if (const char* e = std::getenv("OKAYSCRIPT_REGISTRY")) registry = e;
    if (registry.empty())
        return Fail("no registry folder: --registry <folder>, [registry] folder in okayscript.toml, or OKAYSCRIPT_REGISTRY. "
                    "The hosted registry (our own storage) waits on the owner's go-ahead", 64);
    const fs::path dest = RegistryFile(registry, p.name, p.version);
    std::error_code ec;
    if (fs::exists(dest, ec))
        return Fail(p.name + " " + p.version + " is already in " + registry + "; a published version never changes: raise "
                    "project.version", 73);
    if (dry) {
        std::cout << "would publish " << p.name << " " << p.version << " to " << dest.generic_string() << " ("
                  << entries.size() << " files, " << bytes.size() << " bytes)\n";
        return 0;
    }
    if (!WriteBytes(dest, bytes)) return Fail("can't write " + dest.generic_string(), 73);
    std::cout << "published " << p.name << " " << p.version << " to " << dest.generic_string() << "\n";
    return 0;
}

bool IsOkayFile(const std::string& a) { return a.size() > 5 && a.compare(a.size() - 5, 5, ".okay") == 0; }

}  // namespace

const char* ProjectHelp() {
    return "projects (a folder with okayscript.toml; build, run, check, test, bench and doc with no file work on it):\n"
           "  new    <template> <name>  a new project (okayscript new --list shows the templates)\n"
           "  bench  [files|folder]  run the @bench functions of module files that import okay.bench ([--time ms] [--runs n])\n"
           "  add    <name> --path <folder> | --archive <file.tar> | --version <requirement>   add a dependency\n"
           "  remove <name>          take a dependency out\n"
           "  fetch  [--update]      resolve the dependencies and write okayscript.lock\n"
           "  pack   [-o <file>]     a library's package archive\n"
           "  publish [--registry <folder>]   put the library's package in a registry folder\n";
}

int ProjectCommand(int argc, char** argv, const ProjectTools& tools) {
    if (argc < 2) return -1;
    const std::string cmd = argv[1];
    if (cmd == "new") return ScaffoldCommand(argc, argv);
    if (cmd == "add") return AddCommand(argc, argv);
    if (cmd == "remove") return RemoveCommand(argc, argv);
    if (cmd == "fetch") return FetchCommand(argc, argv);
    if (cmd == "pack" || cmd == "publish") return PackCommand(argc, argv);
    if (cmd == "script") {
        // a script inside a project: its imports also find the project's folders and packages (OKAYSCRIPT_PATH)
        for (int i = 2; i < argc; ++i)
            if (IsOkayFile(argv[i])) {
                fs::path start = fs::path(argv[i]).parent_path();
                Project p;
                const int rc = OpenProject(start.empty() ? fs::path(".") : start, p, false, false, false);
                return rc > 0 ? rc : -1;
            }
        return -1;
    }
    const bool fileCommand = cmd == "build" || cmd == "run" || cmd == "check" || cmd == "profile" || cmd == "debug";
    const bool folderCommand = cmd == "test" || cmd == "bench" || cmd == "doc";
    if (!fileCommand && !folderCommand) return -1;
    // the file or folders named (for run, only the first word; the rest are the program's)
    std::vector<std::string> named;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") return -1;
        if (!a.empty() && a[0] == '-') {
            if (a == "-o" || a == "--target" || a == "--filter" || a == "--map" || a == "--emit" || a == "--entry" ||
                a == "--debugger" || a == "--time" || a == "--runs" || a == "-D")
                ++i;
            continue;
        }
        named.push_back(a);
        if (fileCommand) break;
    }
    const bool hasFile = fileCommand ? (!named.empty() && IsOkayFile(named[0])) : !named.empty();
    {  // the library search path, for every file command; a project below adds its own folders first
        PackagePaths paths;
        AddEnvironmentPaths(paths);
        SetPackagePaths(paths);
    }
    if (!hasFile) {
        if (cmd == "profile" || cmd == "debug") return -1;
        fs::path root;
        if (!FindProjectRoot(".", root)) {
            if (cmd != "bench") return -1;  // as before: test the current folder, or the usage message
            std::vector<std::string> args(argv, argv + argc);
            return tools.test(args);
        }
        Project top;
        std::string why;
        if (LoadProject(root, top, why) && top.workspace) return EachMember(top, argc, argv, [&](int c, char** v) {
            return fileCommand ? BuildProject(c, v, tools) : ProjectFolders(c, v, tools);
        });
        return fileCommand ? BuildProject(argc, argv, tools) : ProjectFolders(argc, argv, tools);
    }
    // A file inside a project: its imports see the project and its packages.
    std::error_code ec;
    fs::path start = fs::path(named[0]);
    start = fs::is_directory(start, ec) ? start : start.parent_path();
    if (start.empty()) start = ".";
    Project p;
    const int rc = OpenProject(start, p, false, false, false);
    if (rc > 0) return rc;
    if (cmd == "bench") {
        std::vector<std::string> args(argv, argv + argc);
        return tools.test(args);
    }
    return -1;
}

}  // namespace native
}  // namespace okayscript
