// okay-ms own header <initguid.h>: after it, DEFINE_GUID defines the identifier it names instead of only declaring it
// (Microsoft's "DEFINE_GUID macro" page: include initguid.h in one file to make the definitions). Here the definition is
// an inline variable, one object for the whole program even when several files include this header. Our own COM
// headers do not need it (their identifiers are constants of each file; okay_win32/com.h). No text from the Windows SDK,
// MinGW or Wine headers.
#pragma once
#define INITGUID
#include <windows.h>
#include "okay_win32/com.h"
#undef DEFINE_GUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    EXTERN_C inline const GUID name = {l, w1, w2, {b1, b2, b3, b4, b5, b6, b7, b8}}
