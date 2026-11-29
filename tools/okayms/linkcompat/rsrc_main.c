/* OkayLink compatibility test (round 2): resources. Reads its own resources as Windows programs do: the version
   information (its fixed part's file version), the icon group, the manifest (from rsrc_version.rc), and an RCDATA and a
   string from a second resource object (rsrc_extra.rc), so the linker must merge two resource trees. */
#include <windows.h>
#include <stdio.h>
static unsigned long size_of(LPCSTR name, LPCSTR type) {
    HRSRC r = FindResourceA(NULL, name, type);
    return r ? (unsigned long)SizeofResource(NULL, r) : 0;
}
int main(void) {
    HRSRC v = FindResourceA(NULL, MAKEINTRESOURCEA(1), (LPCSTR)RT_VERSION);
    if (!v) {
        printf("no version\n");
        return 1;
    }
    const BYTE* p = (const BYTE*)LockResource(LoadResource(NULL, v));
    /* VS_VERSIONINFO: wLength, wValueLength, wType, L"VS_VERSION_INFO\0" (16 units), padding to 4, VS_FIXEDFILEINFO. */
    const DWORD* fixed = (const DWORD*)(p + 40);
    printf("version signature %08lx file %lu.%lu.%lu\n", (unsigned long)fixed[0], (unsigned long)(fixed[2] >> 16),
           (unsigned long)(fixed[2] & 0xFFFF), (unsigned long)(fixed[3] >> 16));
    printf("icon group %lu\n", size_of(MAKEINTRESOURCEA(2), (LPCSTR)RT_GROUP_ICON));
    printf("manifest %lu\n", size_of(MAKEINTRESOURCEA(1), (LPCSTR)RT_MANIFEST));
    HRSRC d = FindResourceA(NULL, "OKAYDATA", (LPCSTR)RT_RCDATA);
    if (d) printf("rcdata %lu: %s\n", (unsigned long)SizeofResource(NULL, d), (const char*)LockResource(LoadResource(NULL, d)));
    char text[64] = {0};
    int n = LoadStringA(GetModuleHandleA(NULL), 7, text, sizeof text);
    printf("string %d: %s\n", n, text);
    return 3;
}
