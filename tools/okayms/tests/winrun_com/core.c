#include <windows.h>
#include <objbase.h>
#include <propidl.h>
#include <stdio.h>
static const GUID kNoSuchClass = {0x12345678, 0x1234, 0x5678, {0x9a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56, 0x78}};
int main(void) {
    void* p = 0;
    printf("before init: %08lx\n", (unsigned long)CoCreateInstance(&kNoSuchClass, 0, CLSCTX_ALL, &IID_IUnknown, &p));
    printf("init: %08lx again: %08lx other model: %08lx\n", (unsigned long)CoInitializeEx(0, COINIT_MULTITHREADED),
           (unsigned long)CoInitializeEx(0, COINIT_MULTITHREADED), (unsigned long)CoInitializeEx(0, COINIT_APARTMENTTHREADED));
    HRESULT hr = CoCreateInstance(&kNoSuchClass, 0, CLSCTX_ALL, &IID_IUnknown, &p);
    printf("unknown class: %08lx out %p\n", (unsigned long)hr, p);
    WCHAR text[40];
    int n = StringFromGUID2(&kNoSuchClass, text, 40);
    char narrow[40]; for (int i = 0; i < 39; ++i) narrow[i] = (char)text[i]; narrow[39] = 0;
    printf("string %d %s\n", n, narrow);
    GUID back; hr = CLSIDFromString(text, &back);
    printf("parse %08lx same %d\n", (unsigned long)hr, memcmp(&back, &kNoSuchClass, sizeof back) == 0);
    printf("short buffer %d\n", StringFromGUID2(&kNoSuchClass, text, 38));
    PROPVARIANT v; PropVariantInit(&v); v.vt = VT_LPWSTR; v.pwszVal = (LPWSTR)CoTaskMemAlloc(8); v.pwszVal[0] = 'a'; v.pwszVal[1] = 0;
    printf("clear %08lx vt %d\n", (unsigned long)PropVariantClear(&v), v.vt);
    GUID g; CoCreateGuid(&g); printf("version %x variant %x\n", g.Data3 >> 12, g.Data4[0] >> 6);
    CoUninitialize(); CoUninitialize();
    return 0;
}
