// okay-winrun's own advapi32: a registry that lives in memory for the life of the program, and the process token's
// elevation. Enough for programs that write, read, list and delete their own keys (OkayInstaller's probe,
// installer/windows/probe): nothing is read from or written to a Windows registry file, and every run starts empty.
//
// Written from Microsoft's documentation of RegCreateKeyExW (REG_CREATED_NEW_KEY 1 / REG_OPENED_EXISTING_KEY 2, missing
// parent keys are created), RegOpenKeyExW, RegCloseKey, RegSetValueExW, RegQueryValueExW (a null buffer asks for the
// size; a short one gives ERROR_MORE_DATA and the size), RegEnumValueW and RegEnumKeyExW (lengths in characters, the
// terminating zero counted on the way in and not on the way out; ERROR_NO_MORE_ITEMS at the end), RegQueryInfoKeyW,
// RegDeleteValueW, RegDeleteKeyExW (a key with subkeys is refused with ERROR_ACCESS_DENIED), the predefined keys
// (HKEY_CLASSES_ROOT 0x80000000, HKEY_CURRENT_USER 0x80000001, HKEY_LOCAL_MACHINE 0x80000002, HKEY_USERS 0x80000003),
// the "System Error Codes", OpenProcessToken and GetTokenInformation(TokenElevation = 20, TOKEN_ELEVATION is one DWORD).
// Key names compare without case (ASCII letters), as the registry does. Our own code.
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using DWORD = uint32_t;
using LONG = int32_t;

constexpr LONG kSuccess = 0, kFileNotFound = 2, kAccessDenied = 5, kInvalidHandle = 6, kInvalidParameter = 87,
               kMoreData = 234, kNoMoreItems = 259;

struct Value {
    std::u16string name;
    DWORD type = 0;
    std::vector<uint8_t> data;
};
struct Key {
    std::u16string name;          // the last part, as first written
    std::vector<Value> values;    // in the order they were first set
};

std::mutex& StoreLock() {
    static std::mutex m;
    return m;
}
// Keys by their full path in lower case: "<root>\\a\\b" (root "hkcr", "hkcu", "hklm", "hku").
std::map<std::string, Key>& Store() {
    static std::map<std::string, Key> s;
    return s;
}

std::string Lower(const std::string& s) {
    std::string o = s;
    for (char& c : o) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return o;
}
bool SameName(const std::u16string& a, const std::u16string& b) { return Lower(Utf16ToUtf8(a.c_str(), long(a.size()))) == Lower(Utf16ToUtf8(b.c_str(), long(b.size()))); }

struct KeyObject : KernelObject {
    std::string path;   // lower case, as in Store()
};

// The full path of `sub` below the key `h`, or "" for a bad handle.
std::string PathOf(void* h, const char16_t* sub) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(h);
    std::string base;
    switch (v & 0xFFFFFFFFu) {
    case 0x80000000u: base = "hkcr"; break;
    case 0x80000001u: base = "hkcu"; break;
    case 0x80000002u: base = "hklm"; break;
    case 0x80000003u: base = "hku"; break;
    default:
        if (auto k = HandleAs<KeyObject>(h)) base = k->path;
        else return {};
    }
    if (!sub || !*sub) return base;
    std::string rest = Utf16ToUtf8(sub);
    while (!rest.empty() && rest.front() == '\\') rest.erase(rest.begin());
    while (!rest.empty() && rest.back() == '\\') rest.pop_back();
    return rest.empty() ? base : base + "\\" + Lower(rest);
}
// The original spelling of each part of `sub` (for the names RegEnumKeyExW gives back).
std::vector<std::u16string> PartsOf(const char16_t* sub) {
    std::vector<std::u16string> out;
    std::u16string cur;
    for (const char16_t* p = sub; p && *p; ++p) {
        if (*p == u'\\') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += *p;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
bool IsRoot(const std::string& path) { return path.find('\\') == std::string::npos; }
bool KeyExists(const std::string& path) { return IsRoot(path) || Store().count(path) != 0; }

// The direct subkeys of `path`, in name order.
std::vector<const Key*> Children(const std::string& path) {
    std::vector<const Key*> out;
    const std::string prefix = path + "\\";
    for (auto it = Store().lower_bound(prefix); it != Store().end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it)
        if (it->first.find('\\', prefix.size()) == std::string::npos) out.push_back(&it->second);
    return out;
}

void* NewKeyHandle(const std::string& path) {
    auto k = std::make_shared<KeyObject>();
    k->path = path;
    return NewHandle(k);
}

LONG WINAPI RegCreateKeyExW(void* key, const char16_t* sub, DWORD, char16_t*, DWORD, DWORD, void*, void** out, DWORD* disposition) {
    if (!out) return kInvalidParameter;
    *out = nullptr;
    std::lock_guard<std::mutex> lock(StoreLock());
    const std::string base = PathOf(key, nullptr);
    if (base.empty() || !KeyExists(base)) return kInvalidHandle;
    std::string path = base;
    bool created = false;
    for (const std::u16string& part : PartsOf(sub)) {
        path += "\\" + Lower(Utf16ToUtf8(part.c_str(), long(part.size())));
        if (!Store().count(path)) {
            Store()[path].name = part;
            created = true;
        }
    }
    if (disposition) *disposition = created ? 1 : 2;
    *out = NewKeyHandle(path);
    return *out ? kSuccess : kInvalidHandle;
}

LONG WINAPI RegOpenKeyExW(void* key, const char16_t* sub, DWORD, DWORD, void** out) {
    if (!out) return kInvalidParameter;
    *out = nullptr;
    std::lock_guard<std::mutex> lock(StoreLock());
    const std::string path = PathOf(key, sub);
    if (path.empty()) return kInvalidHandle;
    if (!KeyExists(path)) return kFileNotFound;
    *out = NewKeyHandle(path);
    return *out ? kSuccess : kInvalidHandle;
}

LONG WINAPI RegCloseKey(void* key) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(key) & 0xFFFFFFFFu;
    if (v >= 0x80000000u && v <= 0x80000003u) return kSuccess;   // the predefined keys need no closing
    return CloseHandleImpl(key) ? kSuccess : kInvalidHandle;
}

Key* KeyOf(void* key) {
    const std::string path = PathOf(key, nullptr);
    if (path.empty() || IsRoot(path)) return nullptr;
    auto it = Store().find(path);
    return it == Store().end() ? nullptr : &it->second;
}

LONG WINAPI RegSetValueExW(void* key, const char16_t* name, DWORD, DWORD type, const uint8_t* data, DWORD size) {
    std::lock_guard<std::mutex> lock(StoreLock());
    Key* k = KeyOf(key);
    if (!k) return kInvalidHandle;
    const std::u16string n = name ? std::u16string(name) : std::u16string();
    Value* v = nullptr;
    for (Value& x : k->values) if (SameName(x.name, n)) v = &x;
    if (!v) { k->values.push_back(Value{n, 0, {}}); v = &k->values.back(); }
    v->type = type;
    v->data.assign(data, data + (data ? size : 0));
    return kSuccess;
}

LONG WINAPI RegQueryValueExW(void* key, const char16_t* name, DWORD*, DWORD* type, uint8_t* data, DWORD* size) {
    std::lock_guard<std::mutex> lock(StoreLock());
    Key* k = KeyOf(key);
    if (!k) return kInvalidHandle;
    const std::u16string n = name ? std::u16string(name) : std::u16string();
    for (const Value& v : k->values) {
        if (!SameName(v.name, n)) continue;
        if (type) *type = v.type;
        if (!size) return data ? kInvalidParameter : kSuccess;
        const DWORD have = *size;
        *size = DWORD(v.data.size());
        if (!data) return kSuccess;
        if (have < v.data.size()) return kMoreData;
        if (!v.data.empty()) std::memcpy(data, v.data.data(), v.data.size());
        return kSuccess;
    }
    return kFileNotFound;
}

LONG WINAPI RegEnumValueW(void* key, DWORD index, char16_t* name, DWORD* nameLen, DWORD*, DWORD* type, uint8_t* data, DWORD* size) {
    std::lock_guard<std::mutex> lock(StoreLock());
    Key* k = KeyOf(key);
    if (!k) {
        const std::string path = PathOf(key, nullptr);
        if (!path.empty() && IsRoot(path)) return kNoMoreItems;
        return kInvalidHandle;
    }
    if (index >= k->values.size()) return kNoMoreItems;
    const Value& v = k->values[index];
    if (!name || !nameLen) return kInvalidParameter;
    if (*nameLen < v.name.size() + 1) return kMoreData;
    std::memcpy(name, v.name.c_str(), (v.name.size() + 1) * sizeof(char16_t));
    *nameLen = DWORD(v.name.size());
    if (type) *type = v.type;
    if (size) {
        const DWORD have = *size;
        *size = DWORD(v.data.size());
        if (data) {
            if (have < v.data.size()) return kMoreData;
            if (!v.data.empty()) std::memcpy(data, v.data.data(), v.data.size());
        }
    }
    return kSuccess;
}

LONG WINAPI RegEnumKeyExW(void* key, DWORD index, char16_t* name, DWORD* nameLen, DWORD*, char16_t* cls, DWORD* clsLen, void* time) {
    std::lock_guard<std::mutex> lock(StoreLock());
    const std::string path = PathOf(key, nullptr);
    if (path.empty() || !KeyExists(path)) return kInvalidHandle;
    const std::vector<const Key*> kids = Children(path);
    if (index >= kids.size()) return kNoMoreItems;
    const std::u16string& n = kids[index]->name;
    if (!name || !nameLen) return kInvalidParameter;
    if (*nameLen < n.size() + 1) return kMoreData;
    std::memcpy(name, n.c_str(), (n.size() + 1) * sizeof(char16_t));
    *nameLen = DWORD(n.size());
    if (cls && clsLen && *clsLen) cls[0] = 0;
    if (clsLen) *clsLen = 0;
    if (time) std::memset(time, 0, 8);
    return kSuccess;
}

LONG WINAPI RegQueryInfoKeyW(void* key, char16_t* cls, DWORD* clsLen, DWORD*, DWORD* subKeys, DWORD* maxSubKeyLen,
                             DWORD* maxClassLen, DWORD* values, DWORD* maxValueNameLen, DWORD* maxValueLen, DWORD* secLen,
                             void* time) {
    std::lock_guard<std::mutex> lock(StoreLock());
    const std::string path = PathOf(key, nullptr);
    if (path.empty() || !KeyExists(path)) return kInvalidHandle;
    const std::vector<const Key*> kids = Children(path);
    const Key* k = IsRoot(path) ? nullptr : &Store()[path];
    DWORD maxKid = 0, maxName = 0, maxData = 0;
    for (const Key* c : kids) maxKid = std::max(maxKid, DWORD(c->name.size()));
    if (k)
        for (const Value& v : k->values) {
            maxName = std::max(maxName, DWORD(v.name.size()));
            maxData = std::max(maxData, DWORD(v.data.size()));
        }
    if (cls && clsLen && *clsLen) cls[0] = 0;
    if (clsLen) *clsLen = 0;
    if (subKeys) *subKeys = DWORD(kids.size());
    if (maxSubKeyLen) *maxSubKeyLen = maxKid;
    if (maxClassLen) *maxClassLen = 0;
    if (values) *values = k ? DWORD(k->values.size()) : 0;
    if (maxValueNameLen) *maxValueNameLen = maxName;
    if (maxValueLen) *maxValueLen = maxData;
    if (secLen) *secLen = 0;
    if (time) std::memset(time, 0, 8);
    return kSuccess;
}

LONG WINAPI RegDeleteValueW(void* key, const char16_t* name) {
    std::lock_guard<std::mutex> lock(StoreLock());
    Key* k = KeyOf(key);
    if (!k) return kInvalidHandle;
    const std::u16string n = name ? std::u16string(name) : std::u16string();
    for (auto it = k->values.begin(); it != k->values.end(); ++it)
        if (SameName(it->name, n)) { k->values.erase(it); return kSuccess; }
    return kFileNotFound;
}

LONG WINAPI RegDeleteKeyExW(void* key, const char16_t* sub, DWORD, DWORD) {
    std::lock_guard<std::mutex> lock(StoreLock());
    const std::string path = PathOf(key, sub);
    if (path.empty()) return kInvalidHandle;
    if (IsRoot(path)) return kAccessDenied;
    if (!Store().count(path)) return kFileNotFound;
    if (!Children(path).empty()) return kAccessDenied;
    Store().erase(path);
    return kSuccess;
}
LONG WINAPI RegDeleteKeyW(void* key, const char16_t* sub) { return RegDeleteKeyExW(key, sub, 0, 0); }

// ---- the process token: only TokenElevation is answered ----

struct TokenObject : KernelObject {};

int WINAPI OpenProcessToken(void* process, DWORD, void** out) {
    if (!out) { SetLastErrorValue(kInvalidParameter); return 0; }
    *out = nullptr;
    if (!IsCurrentProcess(process)) { SetLastErrorValue(kAccessDenied); return 0; }
    *out = NewHandle(std::make_shared<TokenObject>());
    return *out ? 1 : 0;
}

int WINAPI GetTokenInformation(void* token, int infoClass, void* info, DWORD size, DWORD* returned) {
    if (!HandleAs<TokenObject>(token)) { SetLastErrorValue(kInvalidHandle); return 0; }
    constexpr int kTokenElevation = 20;
    if (infoClass != kTokenElevation) { SetLastErrorValue(kInvalidParameter); return 0; }
    if (returned) *returned = 4;
    if (!info || size < 4) { SetLastErrorValue(122); return 0; }   // ERROR_INSUFFICIENT_BUFFER
    const DWORD elevated = geteuid() == 0 ? 1 : 0;                 // root on Linux reads as an elevated token
    std::memcpy(info, &elevated, 4);
    return 1;
}

#define X(name) {"advapi32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kAdvapiExports[] = {
    X(RegCreateKeyExW), X(RegOpenKeyExW), X(RegCloseKey), X(RegSetValueExW), X(RegQueryValueExW), X(RegEnumValueW),
    X(RegEnumKeyExW), X(RegQueryInfoKeyW), X(RegDeleteValueW), X(RegDeleteKeyExW), X(RegDeleteKeyW),
    X(OpenProcessToken), X(GetTokenInformation),
};
#undef X
const RegisterExports<sizeof(kAdvapiExports) / sizeof(kAdvapiExports[0])> gAdvapi(kAdvapiExports);

}  // namespace
}  // namespace okaywinrun
