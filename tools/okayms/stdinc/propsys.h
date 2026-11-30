// okay-ms own header <propsys.h>: PROPERTYKEY and IPropertyStore, the store of an audio endpoint's properties (its
// friendly name). Written in our own words from Microsoft's public pages "PROPERTYKEY structure (wtypes.h)",
// "IPropertyStore interface (propsys.h)" (the methods in their order: GetCount, GetAt, GetValue, SetValue, Commit) and
// its identifier. No text from the Windows SDK, MinGW or Wine headers.
#pragma once
#include <propidl.h>

#ifndef OKAY_PROPERTYKEY_DEFINED
#define OKAY_PROPERTYKEY_DEFINED
typedef struct _tagpropertykey {
    GUID fmtid;
    DWORD pid;
} PROPERTYKEY;
typedef const PROPERTYKEY& REFPROPERTYKEY;
#endif

OKAY_COM_INTERFACE(IPropertyStore, "886d8eeb-8cf2-4446-8d02-cdba1dbdcf99") : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetCount(DWORD* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAt(DWORD index, PROPERTYKEY* key) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetValue(REFPROPERTYKEY key, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetValue(REFPROPERTYKEY key, REFPROPVARIANT value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Commit() = 0;
};
OKAY_COM_GUID(IID_IPropertyStore, 0x886d8eeb, 0x8cf2, 0x4446, 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99);
