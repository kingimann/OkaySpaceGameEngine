// okay-ms own Win32 header: the base of COM (the Component Object Model) for our own DirectX and Windows audio headers.
// Written in our own words from Microsoft's public documentation: "IUnknown interface (unknwn.h)", "CoInitializeEx",
// "CoUninitialize", "CoCreateInstance", "CoTaskMemAlloc", "CoTaskMemFree", "COINIT enumeration", "CLSCTX enumeration",
// "STGM Constants", "DEFINE_GUID macro", "uuid (C++)", "novtable" and "__uuidof Operator", and the "COM Coding
// Practices" page (an interface is a table of function pointers whose first entry the object's first eight bytes point
// at; the methods are in the order the interface defines them, the base interface's first). No text from the Windows
// SDK, MinGW or Wine headers (CLAUDE.md rule 24e). Only what the engine uses, plus what that needs.
//
// How these headers declare an interface: a struct with only pure virtual functions, in the documented order, and the
// interface's identifier given by __declspec(uuid("...")) so that __uuidof(IFoo) works. okay-ms lays out a class with
// virtual functions as Microsoft's compiler does (the table pointer first, one 8-byte slot per virtual function in the
// order declared, a derived interface's functions after its base's), so a call through such a struct reaches the right
// slot of an object made by a Windows DLL. tests/test_com.cpp checks the slot numbers.
//
// Differences from the SDK's headers, on purpose:
//   - The identifiers our headers declare (IID_..., CLSID_..., PKEY_...) are constants of each file (static const), so a
//     program needs no uuid.lib or dxguid.lib. DEFINE_GUID in a program's own code keeps the documented behaviour: a
//     declaration, or a definition after <initguid.h> (one object for the program, an inline variable here).
//   - No `interface` macro (the SDK defines `interface` as `struct`); our headers write `struct`.
//   - x64 only: the calling-convention words (STDMETHODCALLTYPE, WINAPI) are empty (base.h).
#pragma once
#include "base.h"
#include "errors.h"

#ifdef __cplusplus
#define EXTERN_C extern "C"
#else
#define EXTERN_C extern
#endif

// An interface of our headers: `OKAY_COM_INTERFACE(IFoo, "8-4-4-4-12 hex digits") : public IBase { ... };`.
#define OKAY_COM_INTERFACE(name, iid) struct __declspec(uuid(iid)) __declspec(novtable) name
// An identifier of our headers, as the GUID structure's four fields.
#define OKAY_COM_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    static const GUID name = {l, w1, w2, {b1, b2, b3, b4, b5, b6, b7, b8}}

// The documented helper macros for writing an interface or an implementation of one.
#define STDMETHOD(method) virtual HRESULT STDMETHODCALLTYPE method
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#define PURE = 0
#define STDMETHODIMP HRESULT STDMETHODCALLTYPE
#define STDMETHODIMP_(type) type STDMETHODCALLTYPE
#define STDAPI EXTERN_C HRESULT
#define DECLSPEC_UUID(x) __declspec(uuid(x))
#define DECLSPEC_NOVTABLE __declspec(novtable)
#define MIDL_INTERFACE(x) struct __declspec(uuid(x)) __declspec(novtable)

// DEFINE_GUID(name, ...): declares the identifier `name`; after <initguid.h> (which defines INITGUID) it also defines it,
// as one object for the whole program.
#undef DEFINE_GUID
#ifdef INITGUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    EXTERN_C inline const GUID name = {l, w1, w2, {b1, b2, b3, b4, b5, b6, b7, b8}}
#else
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) EXTERN_C const GUID name
#endif

typedef GUID* LPGUID;
typedef const GUID* LPCGUID;
typedef IID* LPIID;
typedef CLSID* LPCLSID;
typedef unsigned short VARTYPE;
typedef double DOUBLE;
typedef short VARIANT_BOOL;
#define VARIANT_TRUE ((VARIANT_BOOL)-1)
#define VARIANT_FALSE ((VARIANT_BOOL)0)
#define IsEqualIID(a, b) IsEqualGUID(a, b)
#define IsEqualCLSID(a, b) IsEqualGUID(a, b)

// IUnknown: every interface starts with these three functions (slots 0, 1 and 2).
OKAY_COM_INTERFACE(IUnknown, "00000000-0000-0000-C000-000000000046") {
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) = 0;
    virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
    virtual ULONG STDMETHODCALLTYPE Release() = 0;
};
typedef IUnknown* LPUNKNOWN;
OKAY_COM_GUID(IID_IUnknown, 0x00000000, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

// CoInitializeEx's threading model (COINIT).
typedef enum tagCOINIT {
    COINIT_MULTITHREADED = 0x0,
    COINIT_APARTMENTTHREADED = 0x2,
    COINIT_DISABLE_OLE1DDE = 0x4,
    COINIT_SPEED_OVER_MEMORY = 0x8
} COINIT;

// Where a class object may run (CLSCTX); CLSCTX_ALL is the in-process server and handler, the local server and the
// remote server.
typedef enum tagCLSCTX {
    CLSCTX_INPROC_SERVER = 0x1,
    CLSCTX_INPROC_HANDLER = 0x2,
    CLSCTX_LOCAL_SERVER = 0x4,
    CLSCTX_REMOTE_SERVER = 0x10
} CLSCTX;
#define CLSCTX_INPROC (CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER)
#define CLSCTX_SERVER (CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER | CLSCTX_REMOTE_SERVER)
#define CLSCTX_ALL (CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER | CLSCTX_REMOTE_SERVER)

// Storage access modes (STGM), as IMMDevice::OpenPropertyStore takes them.
#define STGM_READ 0x00000000L
#define STGM_WRITE 0x00000001L
#define STGM_READWRITE 0x00000002L

// COM's own HRESULT values that callers test for.
#define RPC_E_CHANGED_MODE ((HRESULT)0x80010106L)
#define CO_E_NOTINITIALIZED ((HRESULT)0x800401F0L)
#define REGDB_E_CLASSNOTREG ((HRESULT)0x80040154L)
#define CLASS_E_NOAGGREGATION ((HRESULT)0x80040110L)
#define MAKE_HRESULT(sev, fac, code) ((HRESULT)(((unsigned long)(sev) << 31) | ((unsigned long)(fac) << 16) | ((unsigned long)(code))))

// ole32.dll.
OKAY_WIN32_IMPORT HRESULT CoInitializeEx(LPVOID reserved, DWORD co_init);
OKAY_WIN32_IMPORT HRESULT CoInitialize(LPVOID reserved);
OKAY_WIN32_IMPORT void CoUninitialize(void);
OKAY_WIN32_IMPORT HRESULT CoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD cls_context, REFIID riid, LPVOID* object);
OKAY_WIN32_IMPORT LPVOID CoTaskMemAlloc(SIZE_T size);
OKAY_WIN32_IMPORT void CoTaskMemFree(LPVOID block);
