// okay-winrun's own ole32.dll: the COM runtime. Written from Microsoft's documentation of each function
// (CoInitializeEx and its COINIT_* flags and return values, CoUninitialize, CoCreateInstance and its CLSCTX / error
// codes, the task memory allocator, PropVariantInit / PropVariantClear and the VARENUM types they free, StringFromGUID2
// and CLSIDFromString's "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" form, CoCreateGuid) and of IUnknown's rules for
// reference counts. Our own code.
//
// Classes are ours only: CoCreateInstance looks in the table every file fills with ComClass (com.hpp); an unknown class
// gets REGDB_E_CLASSNOTREG, as on a Windows without that component, so programs take their fallback path. There is no
// registry, no out-of-process server and no marshalling between apartments (all our objects are free-threaded).
#include "com.hpp"
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/random.h>

namespace okaywinrun {
namespace {

ComClass*& ClassHead() {
    static ComClass* head = nullptr;
    return head;
}

// COINIT_APARTMENTTHREADED (2) or multithreaded (0) of the calling thread, and how often it was initialised.
thread_local int tInitCount = 0;
thread_local uint32_t tApartment = 0;
constexpr uint32_t kCoinitApartmentThreaded = 0x2;

int32_t WINAPI CoInitializeEx(void* /*reserved*/, uint32_t flags) {
    const uint32_t model = flags & kCoinitApartmentThreaded;
    if (tInitCount > 0) {
        if (model != tApartment) return RPC_E_CHANGED_MODE_;
        ++tInitCount;
        return S_FALSE_;  // already initialised on this thread (documented)
    }
    tApartment = model;
    tInitCount = 1;
    return S_OK_;
}
int32_t WINAPI CoInitialize(void* reserved) { return CoInitializeEx(reserved, kCoinitApartmentThreaded); }
void WINAPI CoUninitialize() {
    if (tInitCount > 0) --tInitCount;
}

int32_t WINAPI CoCreateInstance(const Guid* clsid, void* outer, uint32_t /*context*/, const Guid* iid, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (!clsid || !iid) return E_INVALIDARG_;
    if (tInitCount == 0) return CO_E_NOTINITIALIZED_;
    if (outer) return CLASS_E_NOAGGREGATION_;  // none of our classes can be aggregated
    for (ComClass* c = ClassHead(); c; c = c->next)
        if (*c->clsid == *clsid) return c->create(*iid, out);
    return REGDB_E_CLASSNOTREG_;
}

void* WINAPI CoTaskMemAlloc(uint64_t bytes) { return ComTaskAlloc(bytes); }
void* WINAPI CoTaskMemRealloc(void* p, uint64_t bytes) { return std::realloc(p, bytes ? bytes : 1); }
void WINAPI CoTaskMemFree(void* p) { ComTaskFree(p); }

// PropVariantClear frees what the PROPVARIANT owns, then makes it VT_EMPTY. The types here are the ones our objects and
// common programs put in one: strings (VT_LPSTR 30, VT_LPWSTR 31, VT_BSTR 8 treated as task memory), a CLSID pointer
// (VT_CLSID 72), a blob (VT_BLOB 65: size at 8, data at 16) and an interface (VT_UNKNOWN 13: Release).
int32_t WINAPI PropVariantClear(uint8_t* pv) {
    if (!pv) return S_OK_;
    uint16_t vt;
    std::memcpy(&vt, pv, 2);
    void* p8;
    void* p16;
    std::memcpy(&p8, pv + 8, 8);
    std::memcpy(&p16, pv + 16, 8);
    switch (vt) {
        case 30: case 31: case 72: case 8: ComTaskFree(p8); break;
        case 65: ComTaskFree(p16); break;
        case 13: if (p8) ComRelease(static_cast<ComObject*>(p8)); break;
        default: break;  // values held inside the PROPVARIANT own nothing
    }
    std::memset(pv, 0, 24);
    return S_OK_;
}

// "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}", upper-case hex: 39 characters with the terminating zero.
int WINAPI StringFromGUID2(const Guid* g, char16_t* out, int size) {
    if (!g || !out || size < 39) return 0;
    char text[40];
    std::snprintf(text, sizeof text, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g->a, g->b, g->c, g->d[0], g->d[1],
                  g->d[2], g->d[3], g->d[4], g->d[5], g->d[6], g->d[7]);
    for (int i = 0; i < 39; ++i) out[i] = static_cast<char16_t>(text[i]);
    return 39;
}

int32_t WINAPI CLSIDFromString(const char16_t* text, Guid* g) {
    if (!text || !g) return E_INVALIDARG_;
    const std::string s = Utf16ToUtf8(text);
    unsigned a, b, c, d[8];
    if (s.size() != 38 || std::sscanf(s.c_str(), "{%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", &a, &b, &c, &d[0], &d[1], &d[2], &d[3],
                                      &d[4], &d[5], &d[6], &d[7]) != 11)
        return static_cast<int32_t>(0x800401F3);  // CO_E_CLASSSTRING
    g->a = a;
    g->b = static_cast<uint16_t>(b);
    g->c = static_cast<uint16_t>(c);
    for (int i = 0; i < 8; ++i) g->d[i] = static_cast<uint8_t>(d[i]);
    return S_OK_;
}
int32_t WINAPI IIDFromString(const char16_t* text, Guid* g) { return CLSIDFromString(text, g); }

// CoCreateGuid: a random (version 4) GUID, RFC 4122's layout.
int32_t WINAPI CoCreateGuid(Guid* g) {
    if (!g) return E_INVALIDARG_;
    uint8_t r[16];
    if (getrandom(r, sizeof r, 0) != static_cast<ssize_t>(sizeof r)) return E_FAIL_;
    std::memcpy(g, r, 16);
    g->c = static_cast<uint16_t>((g->c & 0x0FFF) | 0x4000);
    g->d[0] = static_cast<uint8_t>((g->d[0] & 0x3F) | 0x80);
    return S_OK_;
}

const Export kOleExports[] = {
    {"ole32.dll", "CoInitializeEx", reinterpret_cast<void*>(&CoInitializeEx)},
    {"ole32.dll", "CoInitialize", reinterpret_cast<void*>(&CoInitialize)},
    {"ole32.dll", "CoUninitialize", reinterpret_cast<void*>(&CoUninitialize)},
    {"ole32.dll", "CoCreateInstance", reinterpret_cast<void*>(&CoCreateInstance)},
    {"ole32.dll", "CoTaskMemAlloc", reinterpret_cast<void*>(&CoTaskMemAlloc)},
    {"ole32.dll", "CoTaskMemRealloc", reinterpret_cast<void*>(&CoTaskMemRealloc)},
    {"ole32.dll", "CoTaskMemFree", reinterpret_cast<void*>(&CoTaskMemFree)},
    {"ole32.dll", "PropVariantClear", reinterpret_cast<void*>(&PropVariantClear)},
    {"ole32.dll", "StringFromGUID2", reinterpret_cast<void*>(&StringFromGUID2)},
    {"ole32.dll", "CLSIDFromString", reinterpret_cast<void*>(&CLSIDFromString)},
    {"ole32.dll", "IIDFromString", reinterpret_cast<void*>(&IIDFromString)},
    {"ole32.dll", "CoCreateGuid", reinterpret_cast<void*>(&CoCreateGuid)},
};
const RegisterExports<sizeof(kOleExports) / sizeof(kOleExports[0])> gOleExports(kOleExports);

}  // namespace

ComClass::ComClass(const Guid* clsid_, ComCreate create_) : clsid(clsid_), create(create_), next(ClassHead()) { ClassHead() = this; }

int32_t WINAPI ComQueryInterface(ComObject* self, const Guid* iid, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (!iid) return E_INVALIDARG_;
    bool ok = *iid == kIID_IUnknown;
    for (const Guid* const* i = self->iids; !ok && i && *i; ++i) ok = **i == *iid;
    if (!ok) return E_NOINTERFACE_;
    self->refs.fetch_add(1);
    *out = self;
    return S_OK_;
}
uint32_t WINAPI ComAddRef(ComObject* self) { return self->refs.fetch_add(1) + 1; }
uint32_t WINAPI ComRelease(ComObject* self) {
    const uint32_t left = self->refs.fetch_sub(1) - 1;
    if (left == 0 && self->destroy) self->destroy(self);
    return left;
}

void* ComTaskAlloc(size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void ComTaskFree(void* p) { std::free(p); }

void PropVariantSetString(uint8_t* pv, const char16_t* text) {
    std::memset(pv, 0, 24);
    size_t n = 0;
    while (text[n]) ++n;
    auto* copy = static_cast<char16_t*>(ComTaskAlloc((n + 1) * sizeof(char16_t)));
    std::memcpy(copy, text, (n + 1) * sizeof(char16_t));
    std::memcpy(pv, &VT_LPWSTR_, 2);
    std::memcpy(pv + 8, &copy, 8);
}

}  // namespace okaywinrun
