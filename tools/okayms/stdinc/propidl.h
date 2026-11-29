// okay-ms own header <propidl.h>: PROPVARIANT, the tagged value a property store hands out, with PropVariantInit and
// PropVariantClear, and the VARENUM tags the engine reads. Written in our own words from Microsoft's public pages
// "PROPVARIANT structure (propidlbase.h)", "PropVariantInit function", "PropVariantClear function (combaseapi.h)" and
// "VARENUM enumeration" (the vt values). On x64 the structure is 24 bytes: the 2-byte tag, three reserved words, then an
// 8-byte-aligned 16-byte union (its largest members, such as BLOB, are a count and a pointer). Only some of the union's
// members are written. No text from the Windows SDK, MinGW or Wine headers.
#pragma once
#include <windows.h>
#include "okay_win32/com.h"

enum VARENUM {
    VT_EMPTY = 0,
    VT_NULL = 1,
    VT_I2 = 2,
    VT_I4 = 3,
    VT_R4 = 4,
    VT_R8 = 5,
    VT_BSTR = 8,
    VT_BOOL = 11,
    VT_UNKNOWN = 13,
    VT_I1 = 16,
    VT_UI1 = 17,
    VT_UI2 = 18,
    VT_UI4 = 19,
    VT_I8 = 20,
    VT_UI8 = 21,
    VT_INT = 22,
    VT_UINT = 23,
    VT_LPSTR = 30,
    VT_LPWSTR = 31,
    VT_FILETIME = 64,
    VT_BLOB = 65,
    VT_CLSID = 72,
    VT_VECTOR = 0x1000
};

typedef struct tagBLOB {
    ULONG cbSize;
    BYTE* pBlobData;
} BLOB, *LPBLOB;

typedef struct tagPROPVARIANT {
    VARTYPE vt;
    WORD wReserved1;
    WORD wReserved2;
    WORD wReserved3;
    union {
        CHAR cVal;
        UCHAR bVal;
        SHORT iVal;
        USHORT uiVal;
        LONG lVal;
        ULONG ulVal;
        INT intVal;
        UINT uintVal;
        LARGE_INTEGER hVal;
        ULARGE_INTEGER uhVal;
        FLOAT fltVal;
        DOUBLE dblVal;
        VARIANT_BOOL boolVal;
        FILETIME filetime;
        CLSID* puuid;
        BLOB blob;
        LPSTR pszVal;
        LPWSTR pwszVal;
        IUnknown* punkVal;
    };
} PROPVARIANT, *LPPROPVARIANT;
typedef const PROPVARIANT& REFPROPVARIANT;

// The documented PropVariantInit is a macro that zeroes the structure (VT_EMPTY).
inline void PropVariantInit(PROPVARIANT* value) { okay_win32_fill(value, sizeof(PROPVARIANT), 0); }
// ole32.dll: frees what the value owns (a string, a blob, an interface) and sets it to VT_EMPTY.
OKAY_WIN32_IMPORT HRESULT PropVariantClear(PROPVARIANT* value);
