// okay-winrun's own shell32: dropping files on a window. DragAcceptFiles marks a window; files the platform reports as
// dropped on it (user32.cpp's Pump) arrive as one WM_DROPFILES whose wParam is an HDROP; DragQueryFileW reads it and
// DragFinish frees it.
//
// Written from Microsoft's documentation of DragAcceptFiles, DragQueryFileW (index 0xFFFFFFFF gives the count; a null
// buffer gives a name's length without the terminating zero; otherwise up to size-1 characters are copied and their
// number returned), DragFinish, DragQueryPoint, and the DROPFILES structure an HDROP points at (pFiles 0: the offset of
// the name list, pt 4, fNC 12, fWide 16; 20 bytes, then the names, each ending in a zero, and one more zero at the end).
// Our own code.
#include "files.hpp"
#include "gui.hpp"
#include "handles.hpp"
#include "paths.hpp"
#include "winrun.hpp"

#include <cstring>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using UINT = uint32_t;
constexpr UINT kHeaderSize = 20;

void WINAPI DragAcceptFiles(void* hwnd, BOOL accept) {
    if (GuiWindow* w = WindowOf(hwnd)) w->acceptsFiles = accept != 0;
}

// The names of an HDROP, one after another (wide names; our own drops are always wide).
const char16_t* Names(void* drop) {
    UINT offset;
    std::memcpy(&offset, drop, 4);
    return reinterpret_cast<const char16_t*>(static_cast<const uint8_t*>(drop) + offset);
}

UINT WINAPI DragQueryFileW(void* drop, UINT index, char16_t* buffer, UINT size) {
    if (!drop) return 0;
    const char16_t* p = Names(drop);
    UINT count = 0;
    while (*p) {
        size_t len = 0;
        while (p[len]) ++len;
        if (count == index) {
            if (!buffer) return static_cast<UINT>(len);
            if (size == 0) return 0;
            const UINT copy = static_cast<UINT>(len < size - 1 ? len : size - 1);
            std::memcpy(buffer, p, copy * sizeof(char16_t));
            buffer[copy] = 0;
            return copy;
        }
        p += len + 1;
        ++count;
    }
    return index == 0xFFFFFFFFu ? count : 0;
}

BOOL WINAPI DragQueryPoint(void* drop, int32_t* point) {
    if (!drop || !point) return 0;
    std::memcpy(point, static_cast<const uint8_t*>(drop) + 4, 8);
    BOOL nonClient;
    std::memcpy(&nonClient, static_cast<const uint8_t*>(drop) + 12, 4);
    return nonClient ? 0 : 1;  // TRUE when the drop was in the client area
}

void WINAPI DragFinish(void* drop) { FreeBlock(drop); }

const Export kShellExports[] = {
    {"shell32.dll", "DragAcceptFiles", reinterpret_cast<void*>(&DragAcceptFiles)},
    {"shell32.dll", "DragQueryFileW", reinterpret_cast<void*>(&DragQueryFileW)},
    {"shell32.dll", "DragQueryPoint", reinterpret_cast<void*>(&DragQueryPoint)},
    {"shell32.dll", "DragFinish", reinterpret_cast<void*>(&DragFinish)},
};
const RegisterExports<sizeof(kShellExports) / sizeof(kShellExports[0])> gShellExports(kShellExports);

}  // namespace

void* NewDropHandle(const std::vector<std::string>& linuxPaths, int x, int y) {
    std::u16string list;
    for (const std::string& path : linuxPaths) {
        list += WidePathFromLinux(path);
        list += u'\0';
    }
    list += u'\0';
    auto* block = static_cast<uint8_t*>(AllocBlock(0x40, kHeaderSize + list.size() * sizeof(char16_t)));
    if (!block) return nullptr;
    const UINT offset = kHeaderSize;
    const int32_t pt[2] = {x, y};
    const BOOL nonClient = 0, wide = 1;
    std::memcpy(block, &offset, 4);
    std::memcpy(block + 4, pt, 8);
    std::memcpy(block + 12, &nonClient, 4);
    std::memcpy(block + 16, &wide, 4);
    std::memcpy(block + kHeaderSize, list.data(), list.size() * sizeof(char16_t));
    return block;
}

}  // namespace okaywinrun
