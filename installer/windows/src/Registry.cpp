// OkayInstaller Windows backend: the parts of Registry.hpp that are the same everywhere (value helpers, snapshots as
// JSON, Restore, and the in-memory FakeRegistry used by the Linux tests). Our own code.
#include "okayinstall/win/Registry.hpp"

#include <algorithm>
#include <cstdlib>

#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"

namespace okayinstall::win {

namespace json = okay::json;

const char* HiveName(Hive h) { return h == Hive::LocalMachine ? "HKLM" : "HKCU"; }

bool ParseHive(const std::string& text, Hive& out) {
    if (text == "HKCU") { out = Hive::CurrentUser; return true; }
    if (text == "HKLM") { out = Hive::LocalMachine; return true; }
    return false;
}

const char* RegTypeName(RegType t) {
    switch (t) {
    case RegType::String: return "sz";
    case RegType::ExpandString: return "expand_sz";
    case RegType::Dword: return "dword";
    case RegType::Qword: return "qword";
    case RegType::Binary: return "binary";
    }
    return "sz";
}

static bool ParseRegType(const std::string& s, RegType& out) {
    for (RegType t : {RegType::String, RegType::ExpandString, RegType::Dword, RegType::Qword, RegType::Binary})
        if (s == RegTypeName(t)) { out = t; return true; }
    return false;
}

std::string RegValue::LowerName() const { return okay::str::LowerAscii(name); }

RegValue Sz(std::string name, std::string text) {
    RegValue v;
    v.name = std::move(name);
    v.type = RegType::String;
    v.text = std::move(text);
    return v;
}

RegValue Dword(std::string name, std::uint32_t n) {
    RegValue v;
    v.name = std::move(name);
    v.type = RegType::Dword;
    v.number = n;
    return v;
}

const RegValue* FindValue(const RegValues& values, const std::string& name) {
    const std::string want = okay::str::LowerAscii(name);
    for (const RegValue& v : values)
        if (v.LowerName() == want) return &v;
    return nullptr;
}

bool SameValues(const RegValues& a, const RegValues& b) {
    if (a.size() != b.size()) return false;
    for (const RegValue& v : a) {
        const RegValue* o = FindValue(b, v.name);
        if (!o || !(*o == v)) return false;
    }
    return true;
}

static std::string Hex(const std::string& bytes) {
    static const char* d = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes) { out += d[c >> 4]; out += d[c & 15]; }
    return out;
}

static bool Unhex(const std::string& h, std::string& out) {
    if (h.size() % 2) return false;
    out.clear();
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < h.size(); i += 2) {
        const int a = nib(h[i]), b = nib(h[i + 1]);
        if (a < 0 || b < 0) return false;
        out += char((a << 4) | b);
    }
    return true;
}

std::string SnapshotToJson(const KeySnapshot& s) {
    json::Value o = json::Value::Obj();
    o.Set("exists", json::Value::Boolean(s.exists));
    o.Set("exact", json::Value::Boolean(s.exact));
    json::Value vals = json::Value::Arr();
    for (const RegValue& v : s.values) {
        json::Value e = json::Value::Obj();
        e.Set("name", json::Value::Str(v.name));
        e.Set("type", json::Value::Str(RegTypeName(v.type)));
        if (v.type == RegType::Binary) e.Set("hex", json::Value::Str(Hex(v.text)));
        else if (v.type == RegType::Dword || v.type == RegType::Qword) e.Set("number", json::Value::Str(std::to_string(v.number)));
        else e.Set("text", json::Value::Str(v.text));
        vals.Push(std::move(e));
    }
    o.Set("values", std::move(vals));
    return json::Write(o);
}

bool SnapshotFromJson(const std::string& text, KeySnapshot& out, std::string& err) {
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why) || !root.IsObject()) { err = "a saved registry key is damaged: " + why; return false; }
    out = KeySnapshot();
    const json::Value* ex = root.Get("exists");
    const json::Value* exact = root.Get("exact");
    const json::Value* vals = root.Get("values");
    if (!ex || !ex->IsBool() || !exact || !exact->IsBool() || !vals || !vals->IsArray()) {
        err = "a saved registry key is incomplete";
        return false;
    }
    out.exists = ex->boolean;
    out.exact = exact->boolean;
    for (const json::Value& e : vals->array) {
        const json::Value* n = e.Get("name");
        const json::Value* t = e.Get("type");
        RegValue v;
        if (!n || !n->IsString() || !t || !t->IsString() || !ParseRegType(t->string, v.type)) {
            err = "a saved registry value is damaged";
            return false;
        }
        v.name = n->string;
        if (v.type == RegType::Binary) {
            const json::Value* h = e.Get("hex");
            if (!h || !h->IsString() || !Unhex(h->string, v.text)) { err = "a saved binary value is damaged"; return false; }
        } else if (v.type == RegType::Dword || v.type == RegType::Qword) {
            const json::Value* num = e.Get("number");
            if (!num || !num->IsString() || num->string.empty() || num->string.size() > 20 ||
                num->string.find_first_not_of("0123456789") != std::string::npos) {
                err = "a saved number value is damaged";
                return false;
            }
            v.number = std::strtoull(num->string.c_str(), nullptr, 10);
            if (v.type == RegType::Dword && v.number > 0xFFFFFFFFull) { err = "a saved DWORD is too large"; return false; }
        } else {
            const json::Value* tx = e.Get("text");
            if (!tx || !tx->IsString()) { err = "a saved text value is damaged"; return false; }
            v.text = tx->string;
        }
        out.values.push_back(std::move(v));
    }
    return true;
}

bool Restore(Registry& reg, Hive hive, const std::string& path, const KeySnapshot& before, std::string& err) {
    if (!before.exact) {
        err = "the registry key " + std::string(HiveName(hive)) + "\\" + path + " cannot be put back exactly";
        return false;
    }
    if (!before.exists) return reg.Delete(hive, path, err);
    return reg.Write(hive, path, before.values, err);
}

// ---- FakeRegistry -----------------------------------------------------------------------------------------------------

static std::string FakeId(Hive h, const std::string& path) { return std::string(HiveName(h)) + "\\" + okay::str::LowerAscii(path); }

bool FakeRegistry::Read(Hive hive, const std::string& path, KeySnapshot& out, std::string&) {
    out = KeySnapshot();
    auto it = keys_.find(FakeId(hive, path));
    if (it == keys_.end()) return true;
    out.exists = true;
    out.values = it->second.values;
    out.exact = !it->second.inexact;
    std::vector<std::string> subs;
    std::string e;
    SubKeys(hive, path, subs, e);
    if (!subs.empty()) out.exact = false;
    return true;
}

bool FakeRegistry::Write(Hive hive, const std::string& path, const RegValues& values, std::string& err) {
    if (failWrites) { err = "the registry refused the change (test)"; return false; }
    Key& k = keys_[FakeId(hive, path)];
    k.name = path;
    k.values = values;
    return true;
}

bool FakeRegistry::Delete(Hive hive, const std::string& path, std::string& err) {
    if (!keys_.count(FakeId(hive, path))) {   // a key that is not there is success (as with the real registry)
        std::vector<std::string> none;
        SubKeys(hive, path, none, err);
        if (none.empty()) return true;
    }
    if (failWrites) { err = "the registry refused the change (test)"; return false; }
    std::vector<std::string> subs;
    SubKeys(hive, path, subs, err);
    if (!subs.empty()) { err = "the key has subkeys"; return false; }
    keys_.erase(FakeId(hive, path));
    return true;
}

bool FakeRegistry::SubKeys(Hive hive, const std::string& path, std::vector<std::string>& out, std::string&) {
    out.clear();
    const std::string prefix = FakeId(hive, path) + "\\";
    for (const auto& kv : keys_) {
        if (kv.first.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string rest = kv.first.substr(prefix.size());
        const std::string first = rest.substr(0, rest.find('\\'));
        // Report the stored spelling of the child's name.
        const std::string& full = kv.second.name;
        const std::size_t at = full.size() - rest.size();
        const std::string shown = full.substr(at, first.size());
        if (std::find(out.begin(), out.end(), shown) == out.end()) out.push_back(shown);
    }
    return true;
}

void FakeRegistry::MarkInexact(Hive hive, const std::string& path) {
    Key& k = keys_[FakeId(hive, path)];
    k.name = path;
    k.inexact = true;
}

#if !defined(_WIN32)
std::unique_ptr<Registry> MakeHostRegistry() { return nullptr; }
#endif

}  // namespace okayinstall::win
