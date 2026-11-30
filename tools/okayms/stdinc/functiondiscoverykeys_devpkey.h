// okay-ms own header <functiondiscoverykeys_devpkey.h>: the device property keys the engine reads. Written from
// Microsoft's public page "PKEY_Device_FriendlyName" (format identifier a45c254e-df1c-4efd-8020-67d146a850e0, property
// 14). A constant of each file, as the other identifiers of our headers (okay_win32/com.h). No text from the Windows SDK,
// MinGW or Wine headers.
#pragma once
#include <propsys.h>

static const PROPERTYKEY PKEY_Device_FriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
