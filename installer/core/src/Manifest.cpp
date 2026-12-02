// OkayInstaller core: the install manifest and record (Manifest.hpp). Our own design; schema 1 is the format
// scripts/install_manifest.py already writes. JSON through the engine's strict reader (okay/Core/Json.hpp, RFC 8259).
#include "okayinstall/Manifest.hpp"

#include <map>

#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Common.hpp"
#include "okayinstall/SafePath.hpp"

namespace okayinstall {

namespace json = okay::json;

const char* ChannelName(Channel c) {
    switch (c) {
    case Channel::Stable: return "stable";
    case Channel::Beta: return "beta";
    case Channel::Experimental: return "experimental";
    }
    return "stable";
}

bool ParseChannel(std::string_view text, Channel& out) {
    const std::string t = okay::str::LowerAscii(std::string(text));
    if (t == "stable" || t == "latest" || t == "lts") { out = Channel::Stable; return true; }
    if (t == "beta") { out = Channel::Beta; return true; }
    if (t == "experimental" || t == "dev" || t == "test") { out = Channel::Experimental; return true; }
    return false;
}

const char* ScopeName(Scope s) { return s == Scope::AllUsers ? "system" : "user"; }

bool ParseScope(std::string_view text, Scope& out) {
    if (text == "user") { out = Scope::PerUser; return true; }
    if (text == "system") { out = Scope::AllUsers; return true; }
    return false;
}

bool IsVersionText(std::string_view v) {
    if (v.empty() || v.size() > 64) return false;
    int numbers = 0, digits = 0;
    for (char c : v) {
        if (c >= '0' && c <= '9') {
            if (++digits > 9) return false;
        } else if (c == '.') {
            if (digits == 0) return false;
            ++numbers;
            digits = 0;
        } else {
            return false;
        }
    }
    if (digits == 0) return false;
    return numbers + 1 <= 4;
}

const Component* Manifest::FindComponent(std::string_view id) const {
    for (const Component& c : components)
        if (c.id == id) return &c;
    return nullptr;
}

std::vector<const FileEntry*> Manifest::FilesOf(const std::set<std::string>& comps) const {
    std::vector<const FileEntry*> out;
    for (const FileEntry& f : files)
        if (comps.count(f.component)) out.push_back(&f);
    return out;
}

std::uint64_t Manifest::BytesOf(const std::set<std::string>& comps) const {
    std::uint64_t n = 0;
    for (const FileEntry* f : FilesOf(comps)) n += f->size;
    return n;
}

namespace {

bool IsIdText(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// Plain text shown to people: no control characters, capped.
bool IsShownText(std::string_view s, std::size_t max) {
    if (s.size() > max) return false;
    for (unsigned char c : s)
        if (c < 0x20 && c != '\n') return false;
    return true;
}

const std::string* Str(const json::Value& o, const char* key) {
    const json::Value* v = o.Get(key);
    return v && v->IsString() ? &v->string : nullptr;
}

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

bool ReadComponents(const json::Value& root, Manifest& m, std::string& err) {
    const json::Value* arr = root.Get("components");
    if (!arr || !arr->IsArray()) return Fail(err, "no \"components\" list");
    for (const json::Value& cv : arr->array) {
        if (!cv.IsObject()) return Fail(err, "a component is not an object");
        Component c;
        if (const std::string* s = Str(cv, "id")) c.id = *s;
        if (const std::string* s = Str(cv, "name")) c.name = *s;
        if (const std::string* s = Str(cv, "description")) c.description = *s;
        if (const json::Value* b = cv.Get("required"); b && b->IsBool()) c.required = b->boolean;
        if (const json::Value* b = cv.Get("default"); b && b->IsBool()) c.selectedByDefault = b->boolean;
        m.components.push_back(std::move(c));
    }
    return true;
}

bool ReadFiles(const json::Value& root, Manifest& m, bool schema1, std::string& err) {
    const json::Value* arr = root.Get("files");
    if (!arr || !arr->IsArray()) return Fail(err, "no \"files\" list");
    if (arr->array.size() > kMaxFiles) return Fail(err, "too many files");
    m.files.reserve(arr->array.size());
    for (const json::Value& fv : arr->array) {
        if (!fv.IsObject()) return Fail(err, "a file entry is not an object");
        FileEntry f;
        const std::string* p = Str(fv, "path");
        const std::string* h = Str(fv, "sha256");
        const json::Value* sz = fv.Get("size");
        if (!p || !h || !sz || !sz->AsIndex(f.size)) return Fail(err, "a file entry needs path, size and sha256");
        f.path = *p;
        f.sha256 = okay::str::LowerAscii(*h);
        if (const std::string* c = Str(fv, schema1 ? "part" : "component")) f.component = *c;
        if (const std::string* s = Str(fv, "source")) f.source = *s;
        m.files.push_back(std::move(f));
    }
    return true;
}

json::Value ManifestValue(const Manifest& m, const char* kind) {
    json::Value o = json::Value::Obj();
    o.Set("schema", json::Value::Num(kManifestSchema));
    o.Set("kind", json::Value::Str(kind));
    o.Set("product", json::Value::Str(m.product));
    o.Set("name", json::Value::Str(m.displayName));
    o.Set("version", json::Value::Str(m.version));
    o.Set("channel", json::Value::Str(ChannelName(m.channel)));
    if (!m.package.empty()) o.Set("package", json::Value::Str(m.package));
    if (!m.packageRoot.empty()) o.Set("packageRoot", json::Value::Str(m.packageRoot));
    if (!m.installFolder.empty()) o.Set("installFolder", json::Value::Str(m.installFolder));
    json::Value comps = json::Value::Arr();
    for (const Component& c : m.components) {
        json::Value cv = json::Value::Obj();
        cv.Set("id", json::Value::Str(c.id));
        cv.Set("name", json::Value::Str(c.name));
        if (!c.description.empty()) cv.Set("description", json::Value::Str(c.description));
        cv.Set("required", json::Value::Boolean(c.required));
        cv.Set("default", json::Value::Boolean(c.selectedByDefault));
        comps.Push(std::move(cv));
    }
    o.Set("components", std::move(comps));
    json::Value files = json::Value::Arr();
    for (const FileEntry& f : m.files) {
        json::Value fv = json::Value::Obj();
        fv.Set("path", json::Value::Str(f.path));
        fv.Set("size", json::Value::Num(double(f.size)));
        fv.Set("sha256", json::Value::Str(f.sha256));
        fv.Set("component", json::Value::Str(f.component));
        if (!f.source.empty()) fv.Set("source", json::Value::Str(f.source));
        files.Push(std::move(fv));
    }
    o.Set("files", std::move(files));
    return o;
}

bool ParseManifestValue(const json::Value& root, Manifest& m, std::string& err) {
    m = Manifest();
    if (!root.IsObject()) return Fail(err, "the manifest is not a JSON object");
    std::uint64_t schema = 0;
    const json::Value* sv = root.Get("schema");
    if (!sv || !sv->AsIndex(schema) || (schema != 1 && schema != 2)) return Fail(err, "unknown manifest schema");
    m.schema = int(schema);
    const bool schema1 = schema == 1;
    if (const std::string* s = Str(root, "version")) m.version = *s;
    if (const std::string* s = Str(root, "package")) m.package = *s;
    if (const std::string* s = Str(root, "packageRoot")) m.packageRoot = *s;
    if (schema1) {
        // install-manifest.json from scripts/install_manifest.py: the OkaySpace release, parts "launcher" and "editor".
        const std::string* kind = Str(root, "kind");
        if (!kind || *kind != "okayspace-install") return Fail(err, "a schema 1 list must be kind \"okayspace-install\"");
        m.product = "okayspace";
        m.displayName = "OkaySpace";
        if (!ReadFiles(root, m, true, err)) return false;
        // The launcher's rule for the part, as install_manifest.py writes it: "editor" for Tools/, else "launcher"; an
        // explicit "part" counts only when it is one of the two (the launcher has always ignored anything else).
        std::set<std::string> parts;
        for (FileEntry& f : m.files) {
            if (f.component != "editor" && f.component != "launcher")
                f.component = okay::str::LowerAscii(f.path).rfind("tools/", 0) == 0 ? "editor" : "launcher";
            parts.insert(f.component);
        }
        for (const std::string& p : parts) {
            Component c;
            c.id = p;
            c.name = p == "editor" ? "Editor" : p == "launcher" ? "Launcher" : p;
            c.required = true;
            m.components.push_back(std::move(c));
        }
    } else {
        if (const std::string* s = Str(root, "product")) m.product = *s;
        if (const std::string* s = Str(root, "name")) m.displayName = *s;
        if (const std::string* s = Str(root, "installFolder")) m.installFolder = *s;
        if (const std::string* s = Str(root, "channel")) {
            if (!ParseChannel(*s, m.channel)) return Fail(err, "unknown channel \"" + s->substr(0, 40) + "\"");
        }
        if (!ReadComponents(root, m, err) || !ReadFiles(root, m, false, err)) return false;
    }
    return ValidateManifest(m, err);   // (m.schema stays the one read: Verify files reads schema 1 only)
}

}  // namespace

bool ValidateManifest(const Manifest& m, std::string& err) {
    if (!IsIdText(m.product)) return Fail(err, "the product name must be 1 to 64 of a-z, 0-9, '_' and '-'");
    if (!IsShownText(m.displayName, 200)) return Fail(err, "the display name is too long or has control characters");
    if (!IsVersionText(m.version)) return Fail(err, "the version is not 1 to 4 numbers separated by dots");
    if (!m.package.empty() && !IsSafeRelative(m.package)) return Fail(err, "unsafe package name");
    if (!m.installFolder.empty() && (m.installFolder.find('/') != std::string::npos || !IsSafeRelative(m.installFolder) ||
                                     m.installFolder.size() > 100))
        return Fail(err, "the install folder must be one plain folder name (no '/', ':' or other characters Windows refuses)");
    if (m.components.empty() || m.components.size() > kMaxComponents) return Fail(err, "1 to 256 components are needed");
    std::set<std::string> ids;
    for (const Component& c : m.components) {
        if (!IsIdText(c.id)) return Fail(err, "a component id must be 1 to 64 of a-z, 0-9, '_' and '-'");
        if (!ids.insert(c.id).second) return Fail(err, "component \"" + c.id + "\" is listed twice");
        if (!IsShownText(c.name, 200) || !IsShownText(c.description, 4000))
            return Fail(err, "component \"" + c.id + "\" has a name or description that is too long");
    }
    if (m.files.size() > kMaxFiles) return Fail(err, "too many files");
    std::set<std::string> seen;   // without case (FoldNameCase): two names Windows would store as one file are refused
    for (const FileEntry& f : m.files) {
        std::string why;
        if (!IsSafeRelative(f.path, &why)) return Fail(err, "unsafe path \"" + f.path.substr(0, 80) + "\": " + why);
        if (!IsHex64(f.sha256)) return Fail(err, "\"" + f.path + "\" has no valid SHA-256");
        if (f.size > kMaxFileBytes) return Fail(err, "\"" + f.path + "\" is larger than the limit");
        if (!ids.count(f.component)) return Fail(err, "\"" + f.path + "\" names an unknown component");
        if (!f.source.empty() && !IsSafeRelative(f.source)) return Fail(err, "\"" + f.path + "\" has an unsafe source");
        if (!seen.insert(FoldNameCase(f.path)).second) return Fail(err, "\"" + f.path + "\" is listed twice");
    }
    // A file may not also be a folder of another file ("a" and "a/b").
    for (const std::string& p : seen) {
        auto it = seen.lower_bound(p + "/");
        if (it != seen.end() && it->compare(0, p.size() + 1, p + "/") == 0)
            return Fail(err, "\"" + p + "\" is both a file and a folder");
    }
    return true;
}

bool ParseManifest(std::string_view text, Manifest& out, std::string& err) {
    if (text.size() > kMaxManifestBytes) return Fail(err, "the manifest is too large");
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why)) return Fail(err, "the manifest is not valid JSON: " + why);
    return ParseManifestValue(root, out, err);
}

std::string WriteManifest(const Manifest& m) { return json::Write(ManifestValue(m, "okay-install"), 2) + "\n"; }

bool ParseRecord(std::string_view text, Record& out, std::string& err) {
    out = Record();
    if (text.size() > kMaxManifestBytes) return Fail(err, "the install record is too large");
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why)) return Fail(err, "the install record is not valid JSON: " + why);
    const std::string* kind = Str(root, "kind");
    if (!kind || *kind != "okay-install-record") return Fail(err, "not an install record");
    if (!ParseManifestValue(root, out.manifest, err)) return false;
    const std::string* scope = Str(root, "scope");
    if (!scope || !ParseScope(*scope, out.scope)) return Fail(err, "the install record has no valid scope");
    if (const std::string* s = Str(root, "installedAt")) out.installedAt = *s;
    const json::Value* sel = root.Get("selected");
    if (!sel || !sel->IsArray()) return Fail(err, "the install record has no component list");
    for (const json::Value& v : sel->array) {
        if (!v.IsString() || !out.manifest.FindComponent(v.string)) return Fail(err, "the install record names an unknown component");
        out.selected.insert(v.string);
    }
    for (const FileEntry& f : out.manifest.files)
        if (!out.selected.count(f.component)) return Fail(err, "the install record lists a file of a component that is not installed");
    return true;
}

std::string WriteRecord(const Record& r) {
    json::Value o = ManifestValue(r.manifest, "okay-install-record");
    o.Set("scope", json::Value::Str(ScopeName(r.scope)));
    o.Set("installedAt", json::Value::Str(r.installedAt));
    json::Value sel = json::Value::Arr();
    for (const std::string& s : r.selected) sel.Push(json::Value::Str(s));
    o.Set("selected", std::move(sel));
    return json::Write(o, 2) + "\n";
}

bool ResolveSelection(const Manifest& m, const std::vector<std::string>& requested, bool useDefaults,
                      std::set<std::string>& out, std::string& err) {
    out.clear();
    for (const Component& c : m.components)
        if (c.required || (requested.empty() && useDefaults && c.selectedByDefault)) out.insert(c.id);
    for (const std::string& id : requested) {
        if (!m.FindComponent(id)) return Fail(err, "unknown component \"" + id.substr(0, 64) + "\"");
        out.insert(id);
    }
    return true;
}

}  // namespace okayinstall
