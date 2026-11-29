// okay-winrun's own gdi32.dll: what OpenGL programs need from it. One pixel format (number 1: RGBA 8-8-8-8, depth 24,
// stencil 8, double-buffered, for a window, with OpenGL), SwapBuffers on the window's platform context, and the
// device capabilities programs ask for. Written from Microsoft's documentation of each function and of
// PIXELFORMATDESCRIPTOR (its x64 layout and PFD_* flags) and GetDeviceCaps' indexes; our own code.
#include "gui.hpp"
#include "handles.hpp"
#include "winrun.hpp"

#include <cstring>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;

constexpr uint32_t kPfdDoubleBuffer = 0x1, kPfdDrawToWindow = 0x4, kPfdSupportOpenGL = 0x20;
constexpr int kOurFormat = 1;

void FillDescriptor(uint8_t* p) {
    std::memset(p, 0, 40);
    const uint16_t size = 40, version = 1;
    const uint32_t flags = kPfdDrawToWindow | kPfdSupportOpenGL | kPfdDoubleBuffer;
    std::memcpy(p + 0, &size, 2);
    std::memcpy(p + 2, &version, 2);
    std::memcpy(p + 4, &flags, 4);
    p[8] = 0;    // PFD_TYPE_RGBA
    p[9] = 32;   // cColorBits
    p[10] = 8; p[11] = 16;  // red bits, shift
    p[12] = 8; p[13] = 8;   // green
    p[14] = 8; p[15] = 0;   // blue
    p[16] = 8; p[17] = 24;  // alpha
    p[23] = 24;  // cDepthBits
    p[24] = 8;   // cStencilBits
    p[26] = 0;   // PFD_MAIN_PLANE
}

int WINAPI ChoosePixelFormat(void* hdc, const uint8_t* /*wanted*/) {
    if (!WindowOfDC(hdc)) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    return kOurFormat;
}
BOOL WINAPI SetPixelFormat(void* hdc, int format, const uint8_t* /*descriptor*/) {
    GuiWindow* w = WindowOfDC(hdc);
    if (!w || format != kOurFormat) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    w->dc.pixelFormat = format;
    return 1;
}
int WINAPI GetPixelFormat(void* hdc) {
    GuiWindow* w = WindowOfDC(hdc);
    return w ? w->dc.pixelFormat : 0;
}
// Returns the highest format number; fills the descriptor of `format` when asked.
int WINAPI DescribePixelFormat(void* /*hdc*/, int format, uint32_t bytes, uint8_t* out) {
    if (out && bytes >= 40 && format == kOurFormat) FillDescriptor(out);
    return kOurFormat;
}
BOOL WINAPI SwapBuffers(void* hdc) {
    GuiWindow* w = WindowOfDC(hdc);
    if (!w || !w->platform) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    w->platform->SwapBuffers();
    return 1;
}

// GetDeviceCaps indexes (documented values).
constexpr int kHorzRes = 8, kVertRes = 10, kBitsPixel = 12, kLogPixelsX = 88, kLogPixelsY = 90, kVRefresh = 116;
int WINAPI GetDeviceCaps(void* hdc, int index) {
    GuiWindow* w = WindowOfDC(hdc);
    const int dpi = w && w->platform ? w->platform->Dpi() : 96;
    switch (index) {
        case kLogPixelsX: case kLogPixelsY: return dpi;
        case kBitsPixel: return 32;
        case kVRefresh: return w && w->platform && w->platform->RefreshRateHz() > 0 ? w->platform->RefreshRateHz() : 60;
        case kHorzRes: case kVertRes: {
            okay::platform::Backend* b = GuiBackend();
            okay::platform::DisplayInfo d;
            if (b && b->DisplayAt(0, d)) return index == kHorzRes ? d.w : d.h;
            return index == kHorzRes ? 1920 : 1080;
        }
        default: return 0;
    }
}

const Export kGdiExports[] = {
    {"gdi32.dll", "ChoosePixelFormat", reinterpret_cast<void*>(&ChoosePixelFormat)},
    {"gdi32.dll", "SetPixelFormat", reinterpret_cast<void*>(&SetPixelFormat)},
    {"gdi32.dll", "GetPixelFormat", reinterpret_cast<void*>(&GetPixelFormat)},
    {"gdi32.dll", "DescribePixelFormat", reinterpret_cast<void*>(&DescribePixelFormat)},
    {"gdi32.dll", "SwapBuffers", reinterpret_cast<void*>(&SwapBuffers)},
    {"gdi32.dll", "GetDeviceCaps", reinterpret_cast<void*>(&GetDeviceCaps)},
};
const RegisterExports<sizeof(kGdiExports) / sizeof(kGdiExports[0])> gGdiExports(kGdiExports);

}  // namespace
}  // namespace okaywinrun
