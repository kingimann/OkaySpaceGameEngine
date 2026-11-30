#pragma once
// okay-winrun's own COM: the pieces every COM object of ours shares (ole32.cpp has the runtime functions).
//
// Written from Microsoft's documentation of the Component Object Model: an interface pointer points at an object whose
// first field is a pointer to its table of functions (the "vtable"); the first three entries are IUnknown's
// QueryInterface, AddRef and Release; methods use the platform's calling convention (on x64 the Microsoft one) with
// the object as the first argument; results are HRESULTs; interfaces and classes are named by GUIDs. Our own design.
#include <atomic>
#include <cstdint>
#include <cstring>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {

struct Guid {
    uint32_t a;
    uint16_t b, c;
    uint8_t d[8];
};
inline bool operator==(const Guid& x, const Guid& y) { return std::memcmp(&x, &y, sizeof(Guid)) == 0; }

// HRESULTs (Microsoft's "COM Error Codes").
constexpr int32_t S_OK_ = 0, S_FALSE_ = 1;
constexpr int32_t E_NOTIMPL_ = static_cast<int32_t>(0x80004001), E_NOINTERFACE_ = static_cast<int32_t>(0x80004002),
                  E_POINTER_ = static_cast<int32_t>(0x80004003), E_FAIL_ = static_cast<int32_t>(0x80004005),
                  E_OUTOFMEMORY_ = static_cast<int32_t>(0x8007000E), E_INVALIDARG_ = static_cast<int32_t>(0x80070057),
                  E_NOTFOUND_ = static_cast<int32_t>(0x80070490),
                  CLASS_E_NOAGGREGATION_ = static_cast<int32_t>(0x80040110),
                  REGDB_E_CLASSNOTREG_ = static_cast<int32_t>(0x80040154),
                  CO_E_NOTINITIALIZED_ = static_cast<int32_t>(0x800401F0),
                  RPC_E_CHANGED_MODE_ = static_cast<int32_t>(0x80010106);

constexpr Guid kIID_IUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

// The common head of every COM object of ours. `vtbl` must stay the first field (that is what an interface pointer
// points at). One object answers IUnknown and the interfaces in `iids` (null-terminated), all through the same table.
struct ComObject {
    const void* const* vtbl;
    std::atomic<uint32_t> refs{1};
    const Guid* const* iids = nullptr;
    void (*destroy)(ComObject*) = nullptr;
};

int32_t WINAPI ComQueryInterface(ComObject* self, const Guid* iid, void** out);
uint32_t WINAPI ComAddRef(ComObject* self);
uint32_t WINAPI ComRelease(ComObject* self);

// Makes an object of type T (whose first base or member is ComObject) with one reference.
template <typename T>
T* NewComObject(const void* const* vtbl, const Guid* const* iids) {
    T* o = new T();
    o->vtbl = vtbl;
    o->iids = iids;
    o->destroy = [](ComObject* p) { delete static_cast<T*>(p); };
    return o;
}

// The class table CoCreateInstance reads: each file registers the classes it makes (RegisterComClass at start-up).
// `create` makes a new object and asks it for `iid`.
using ComCreate = int32_t (*)(const Guid& iid, void** out);
struct ComClass {
    const Guid* clsid;
    ComCreate create;
    ComClass* next;
    ComClass(const Guid* clsid, ComCreate create);
};

// The task allocator (CoTaskMemAlloc / CoTaskMemFree), for memory a COM method hands to its caller.
void* ComTaskAlloc(size_t bytes);
void ComTaskFree(void* p);

// PROPVARIANT (x64: vt at 0, the value at 8; 24 bytes) helpers.
constexpr uint16_t VT_EMPTY_ = 0, VT_LPWSTR_ = 31;
void PropVariantSetString(uint8_t* pv, const char16_t* text);

}  // namespace okaywinrun
