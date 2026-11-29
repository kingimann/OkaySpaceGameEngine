#pragma once
// okay-winrun's windows: the shared model behind user32.cpp, gdi32.cpp and opengl32.cpp.
//
// A Windows window (HWND) is one of our engine's own platform windows (okay::platform, the same layer the engine's Linux
// build draws with: X11 and GLX opened at run time), so okay-winrun writes no X11 code of its own. Its device context
// (HDC) and OpenGL context (HGLRC) are small objects of ours. Handles given to the program are the objects' addresses.
// Our own design.
#include "okay/Platform/Platform.hpp"

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace okaywinrun {

using WndProc = int64_t(__attribute__((ms_abi))*)(void* hwnd, uint32_t msg, uint64_t wParam, int64_t lParam);

struct GuiWindow;

struct GuiDC {
    GuiWindow* window = nullptr;
    int pixelFormat = 0;
};

struct GuiGLContext {
    GuiWindow* window = nullptr;
    okay::platform::GLAttributes attrs;
};

struct GuiWindow {
    std::unique_ptr<okay::platform::Window> platform;   // null for a window that has not been shown on screen (none yet)
    std::u16string className;
    WndProc proc = nullptr;
    GuiDC dc;
    uint32_t style = 0, exStyle = 0;
    int64_t userData = 0;
    void* instance = nullptr;
    void* parent = nullptr;
    int width = 0, height = 0;   // client size
    bool destroyed = false;
    bool sizeSent = false;   // the first WM_SIZE comes when the window is first shown (as on Windows)
    GuiGLContext* glCurrentOwner = nullptr;
    bool acceptsFiles = false;           // DragAcceptFiles (or WS_EX_ACCEPTFILES): dropped files come as WM_DROPFILES
    void* icons[2] = {nullptr, nullptr};  // WM_SETICON: ICON_SMALL (0) and ICON_BIG (1)
    bool flashing = false;               // FlashWindowEx's state
    std::vector<uint8_t> canvas;         // StretchDIBits' picture of the client area (RGBA), shown with PresentPixels
};

// A GDI bitmap (gdi32.cpp): CreateBitmap's device-dependent bitmap or CreateDIBSection's, with its pixels in memory.
struct GdiBitmap {
    int width = 0, height = 0, bitsPerPixel = 0;
    int stride = 0;          // bytes per row
    bool topDown = false;    // row 0 is the top row (a negative biHeight, or CreateBitmap)
    std::vector<uint8_t> bits;
};
// The bitmap behind an HBITMAP, or null.
GdiBitmap* BitmapOf(void* hbitmap);

// The windows that exist and have not been destroyed, in creation order (user32.cpp).
std::vector<GuiWindow*> LiveWindows();
// WM_SETICON as DefWindowProc does it: keeps the icon, shows the big one on the platform window, returns the previous
// icon of that size (user32_desktop.cpp).
int64_t SetWindowIcon(GuiWindow* w, uint64_t which, void* icon);
// A new HDROP (a DROPFILES block in GlobalAlloc memory) naming `linuxPaths` as the program sees them, dropped at client
// point (x, y) (shell32.cpp).
void* NewDropHandle(const std::vector<std::string>& linuxPaths, int x, int y);

// The engine's platform backend, brought up with video on first use; null when there is no display (then window
// functions fail with a plain message on stderr, once).
okay::platform::Backend* GuiBackend();

// The window behind a handle the program gave us (an HWND, or an HDC: both map to their window), or null.
GuiWindow* WindowOf(void* hwnd);
GuiWindow* WindowOfDC(void* hdc);

// Calls a window's procedure (WndProc, Microsoft x64 convention) synchronously, as SendMessage does.
int64_t SendTo(GuiWindow* w, uint32_t msg, uint64_t wParam, int64_t lParam);

// Makes the OpenGL functions of opengl32.cpp point at the current context's functions (after a MakeCurrent).
void ResolveGLFunctions();

}  // namespace okaywinrun
