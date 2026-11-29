// okay-winrun's own resource functions: kernel32's FindResource, SizeofResource, LoadResource, LockResource and
// FreeResource, and user32's LoadString. Written from Microsoft's public documentation of these functions and from the
// "PE Format" document, "The .rsrc Section" (a tree of directory tables: type, then name, then language; named entries
// first, then numbered ones; data entries with an RVA and a size) and the string table layout (RT_STRING blocks of 16
// strings, each a 16-bit length and UTF-16 units; block number = id / 16 + 1). Our own code. The image is already
// mapped, so the tree is read where it lies in memory.
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cstring>
#include <string>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;

constexpr uint32_t kErrorResourceTypeNotFound = 1813;
constexpr uint32_t kErrorResourceNameNotFound = 1814;
constexpr uint32_t kHigh = 0x80000000u;
constexpr uintptr_t kRtString = 6;

uint16_t U16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
uint32_t U32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }

// The resource directory of a mapped image (data directory 2), or null.
const uint8_t* ResourceRoot(const uint8_t* base) {
    if (!base || base[0] != 'M' || base[1] != 'Z') return nullptr;
    const uint8_t* pe = base + U32(base + 0x3C);
    const uint8_t* opt = pe + 24;
    if (U16(opt) != 0x20B || U32(opt + 108) <= 2) return nullptr;
    const uint32_t rva = U32(opt + 112 + 16);
    return rva ? base + rva : nullptr;
}

// A resource name or type as the program gave it: a number (MAKEINTRESOURCE, or a "#123" string) or a name.
struct Key {
    bool named = false;
    uint32_t id = 0;
    std::u16string name;  // upper case (names in the tree are upper case; the lookup ignores case)
};
char16_t Upper(char16_t c) { return (c >= u'a' && c <= u'z') ? static_cast<char16_t>(c - 32) : c; }
Key KeyOf(uintptr_t value, const std::u16string& text) {
    Key k;
    if (value < 0x10000) { k.id = static_cast<uint32_t>(value); return k; }
    if (!text.empty() && text[0] == u'#') {
        for (size_t i = 1; i < text.size() && text[i] >= u'0' && text[i] <= u'9'; ++i) k.id = k.id * 10 + (text[i] - u'0');
        return k;
    }
    k.named = true;
    for (char16_t c : text) k.name.push_back(Upper(c));
    return k;
}
std::u16string Text16(const char* s) { return s && reinterpret_cast<uintptr_t>(s) >= 0x10000 ? Utf8ToUtf16(s) : std::u16string(); }
std::u16string Text16(const char16_t* s) {
    std::u16string out;
    if (s && reinterpret_cast<uintptr_t>(s) >= 0x10000) for (; *s; ++s) out.push_back(*s);
    return out;
}

// The entry of `dir` that matches `key` (its offset field), or 0. With `any`, the first entry.
uint32_t Find(const uint8_t* root, uint32_t dir, const Key& key, bool any) {
    const uint8_t* table = root + dir;
    const unsigned count = static_cast<unsigned>(U16(table + 12)) + U16(table + 14);
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t* e = table + 16 + i * 8;
        const uint32_t name = U32(e);
        if (!any) {
            if (((name & kHigh) != 0) != key.named) continue;
            if (!key.named && name != key.id) continue;
            if (key.named) {
                const uint8_t* s = root + (name & ~kHigh);
                const uint16_t n = U16(s);
                if (n != key.name.size()) continue;
                bool same = true;
                for (uint16_t k = 0; k < n && same; ++k) same = Upper(static_cast<char16_t>(U16(s + 2 + k * 2))) == key.name[k];
                if (!same) continue;
            }
        }
        return U32(e + 4);
    }
    return 0;
}

// The data entry for (type, name), the first language; null when there is none.
const uint8_t* FindData(void* module, const Key& type, const Key& name) {
    const uint8_t* base = static_cast<const uint8_t*>(module ? module : MainImage());
    const uint8_t* root = ResourceRoot(base);
    if (!root) { SetLastErrorValue(kErrorResourceTypeNotFound); return nullptr; }
    const uint32_t t = Find(root, 0, type, false);
    if (!(t & kHigh)) { SetLastErrorValue(kErrorResourceTypeNotFound); return nullptr; }
    const uint32_t n = Find(root, t & ~kHigh, name, false);
    if (!(n & kHigh)) { SetLastErrorValue(kErrorResourceNameNotFound); return nullptr; }
    const uint32_t l = Find(root, n & ~kHigh, Key(), true);  // the language: the first one the tree has
    if (l == 0 || (l & kHigh)) { SetLastErrorValue(kErrorResourceNameNotFound); return nullptr; }
    return root + l;
}

void* WINAPI FindResourceA(void* module, const char* name, const char* type) {
    return const_cast<uint8_t*>(FindData(module, KeyOf(reinterpret_cast<uintptr_t>(type), Text16(type)),
                                         KeyOf(reinterpret_cast<uintptr_t>(name), Text16(name))));
}
void* WINAPI FindResourceW(void* module, const char16_t* name, const char16_t* type) {
    return const_cast<uint8_t*>(FindData(module, KeyOf(reinterpret_cast<uintptr_t>(type), Text16(type)),
                                         KeyOf(reinterpret_cast<uintptr_t>(name), Text16(name))));
}
// The ...Ex forms take a language; the first language of the resource is used (okay-winrun has one locale).
void* WINAPI FindResourceExA(void* module, const char* type, const char* name, uint16_t) { return FindResourceA(module, name, type); }
void* WINAPI FindResourceExW(void* module, const char16_t* type, const char16_t* name, uint16_t) { return FindResourceW(module, name, type); }
DWORD WINAPI SizeofResource(void*, void* found) { return found ? U32(static_cast<const uint8_t*>(found) + 4) : 0; }
void* WINAPI LoadResource(void* module, void* found) {
    if (!found) return nullptr;
    uint8_t* base = static_cast<uint8_t*>(module ? module : MainImage());
    return base + U32(static_cast<const uint8_t*>(found));
}
void* WINAPI LockResource(void* loaded) { return loaded; }
BOOL WINAPI FreeResource(void*) { return 0; }  // documented as obsolete: nothing to free

// The string `id` of the string table: its UTF-16 units and length, or false.
bool StringOf(void* module, unsigned id, const char16_t** text, unsigned* length) {
    Key type;
    type.id = static_cast<uint32_t>(kRtString);
    Key block;
    block.id = id / 16 + 1;
    const uint8_t* entry = FindData(module, type, block);
    if (!entry) return false;
    const uint8_t* p = static_cast<const uint8_t*>(LoadResource(module, const_cast<uint8_t*>(entry)));
    const uint8_t* end = p + U32(entry + 4);
    for (unsigned i = 0; i < id % 16; ++i) {
        if (p + 2 > end) return false;
        p += 2 + U16(p) * 2;
    }
    if (p + 2 > end) return false;
    *length = U16(p);
    *text = reinterpret_cast<const char16_t*>(p + 2);
    return *length != 0;
}

int WINAPI LoadStringW(void* module, unsigned id, char16_t* buffer, int max) {
    const char16_t* text = nullptr;
    unsigned length = 0;
    if (!StringOf(module, id, &text, &length)) {
        if (buffer && max > 0) buffer[0] = 0;
        return 0;
    }
    if (max == 0) {  // documented: the buffer receives a read-only pointer to the string itself
        if (buffer) std::memcpy(buffer, &text, sizeof text);
        return static_cast<int>(length);
    }
    if (!buffer || max < 0) return 0;
    const unsigned n = length < static_cast<unsigned>(max - 1) ? length : static_cast<unsigned>(max - 1);
    std::memcpy(buffer, text, n * 2);
    buffer[n] = 0;
    return static_cast<int>(n);
}
int WINAPI LoadStringA(void* module, unsigned id, char* buffer, int max) {
    const char16_t* text = nullptr;
    unsigned length = 0;
    if (!buffer || max <= 0) return 0;
    if (!StringOf(module, id, &text, &length)) {
        buffer[0] = 0;
        return 0;
    }
    const std::string bytes = Utf16ToUtf8(text, static_cast<long>(length));  // okay-winrun's ANSI code page is UTF-8
    const size_t n = bytes.size() < static_cast<size_t>(max - 1) ? bytes.size() : static_cast<size_t>(max - 1);
    std::memcpy(buffer, bytes.data(), n);
    buffer[n] = 0;
    return static_cast<int>(n);
}

const Export kResourceExports[] = {
    {"kernel32.dll", "FindResourceA", reinterpret_cast<void*>(&FindResourceA)},
    {"kernel32.dll", "FindResourceW", reinterpret_cast<void*>(&FindResourceW)},
    {"kernel32.dll", "FindResourceExA", reinterpret_cast<void*>(&FindResourceExA)},
    {"kernel32.dll", "FindResourceExW", reinterpret_cast<void*>(&FindResourceExW)},
    {"kernel32.dll", "SizeofResource", reinterpret_cast<void*>(&SizeofResource)},
    {"kernel32.dll", "LoadResource", reinterpret_cast<void*>(&LoadResource)},
    {"kernel32.dll", "LockResource", reinterpret_cast<void*>(&LockResource)},
    {"kernel32.dll", "FreeResource", reinterpret_cast<void*>(&FreeResource)},
    {"user32.dll", "LoadStringA", reinterpret_cast<void*>(&LoadStringA)},
    {"user32.dll", "LoadStringW", reinterpret_cast<void*>(&LoadStringW)},
};
const RegisterExports<sizeof(kResourceExports) / sizeof(kResourceExports[0])> gResourceExports(kResourceExports);

}  // namespace
}  // namespace okaywinrun
