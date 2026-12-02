// okay-winrun's own gdi32.dll: what OpenGL programs need from it, and bitmaps. One pixel format (number 1: RGBA 8-8-8-8,
// depth 24, stencil 8, double-buffered, for a window, with OpenGL), SwapBuffers on the window's platform context, the
// device capabilities programs ask for, memory bitmaps (CreateBitmap, CreateDIBSection, DeleteObject) and StretchDIBits
// into a window (shown with the platform window's PresentPixels). Written from Microsoft's documentation of each
// function and of PIXELFORMATDESCRIPTOR (its x64 layout and PFD_* flags), GetDeviceCaps' indexes, BITMAPINFOHEADER
// (biSize 0, biWidth 4, biHeight 8 with a negative height for top-down rows, biPlanes 12, biBitCount 14,
// biCompression 16; BI_RGB 0, BI_BITFIELDS 3; rows padded to 4 bytes) and CreateBitmap's rows padded to 2 bytes; our
// own code.
#include "gui.hpp"
#include "handles.hpp"
#include "winrun.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>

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

// ---- bitmaps ----
std::mutex gBitmapLock;
std::set<GdiBitmap*>& Bitmaps() {
    static std::set<GdiBitmap*> s;
    return s;
}
void* Keep(GdiBitmap* b) {
    std::lock_guard<std::mutex> lock(gBitmapLock);
    Bitmaps().insert(b);
    return b;
}

// CreateBitmap: a device-dependent bitmap, top-down, rows padded to 16 bits; `bits` (may be null) is copied.
void* WINAPI CreateBitmap(int width, int height, uint32_t planes, uint32_t bitsPerPixel, const void* bits) {
    if (width < 0 || height < 0 || planes != 1 || !(bitsPerPixel == 1 || bitsPerPixel == 4 || bitsPerPixel == 8 ||
                                                     bitsPerPixel == 16 || bitsPerPixel == 24 || bitsPerPixel == 32)) {
        SetLastErrorValue(kErrorInvalidParameter);
        return nullptr;
    }
    auto* b = new GdiBitmap;
    b->width = width;
    b->height = height;
    b->bitsPerPixel = static_cast<int>(bitsPerPixel);
    b->stride = ((width * b->bitsPerPixel + 15) / 16) * 2;
    b->topDown = true;
    b->bits.assign(static_cast<size_t>(b->stride) * height, 0);
    if (bits) std::memcpy(b->bits.data(), bits, b->bits.size());
    return Keep(b);
}

// CreateDIBSection: a device-independent bitmap whose pixels the program writes through *bits. Only memory sections
// (no file mapping); BI_RGB or BI_BITFIELDS.
void* WINAPI CreateDIBSection(void* /*hdc*/, const uint8_t* info, uint32_t /*usage*/, void** bits, void* section,
                              uint32_t /*offset*/) {
    if (bits) *bits = nullptr;
    if (!info || section) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    int32_t width, height;
    uint16_t bpp;
    uint32_t compression;
    std::memcpy(&width, info + 4, 4);
    std::memcpy(&height, info + 8, 4);
    std::memcpy(&bpp, info + 14, 2);
    std::memcpy(&compression, info + 16, 4);
    if (width <= 0 || height == 0 || (compression != 0 && compression != 3) ||
        !(bpp == 1 || bpp == 4 || bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32)) {
        SetLastErrorValue(kErrorInvalidParameter);
        return nullptr;
    }
    auto* b = new GdiBitmap;
    b->width = width;
    b->height = height < 0 ? -height : height;
    b->topDown = height < 0;
    b->bitsPerPixel = bpp;
    b->stride = ((width * bpp + 31) / 32) * 4;
    b->bits.assign(static_cast<size_t>(b->stride) * b->height, 0);
    if (bits) *bits = b->bits.data();
    return Keep(b);
}

BOOL WINAPI DeleteObject(void* h) {
    std::lock_guard<std::mutex> lock(gBitmapLock);
    auto it = Bitmaps().find(static_cast<GdiBitmap*>(h));
    if (it == Bitmaps().end()) return 0;
    delete *it;
    Bitmaps().erase(it);
    return 1;
}

// StretchDIBits into a window's DC: the source rectangle, scaled (nearest pixel) to the destination rectangle of the
// window's picture, which is then shown. 24- and 32-bit BI_RGB / BI_BITFIELDS sources with SRCCOPY; returns the
// number of scan lines copied, 0 on failure.
int WINAPI StretchDIBits(void* hdc, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs, const void* bits,
                         const uint8_t* info, uint32_t /*usage*/, uint32_t rop) {
    constexpr uint32_t kSrcCopy = 0x00CC0020;
    GuiWindow* w = WindowOfDC(hdc);
    if (!w || !w->platform || !bits || !info || rop != kSrcCopy || ws <= 0 || hs <= 0 || wd == 0 || hd == 0) return 0;
    int32_t bw, bh;
    uint16_t bpp;
    std::memcpy(&bw, info + 4, 4);
    std::memcpy(&bh, info + 8, 4);
    std::memcpy(&bpp, info + 14, 2);
    if (bw <= 0 || bh == 0 || (bpp != 24 && bpp != 32)) return 0;
    const bool topDown = bh < 0;
    const int rows = topDown ? -bh : bh;
    const int stride = ((bw * bpp + 31) / 32) * 4;
    const int bytes = bpp / 8;
    int cw = 0, ch = 0;
    w->platform->GetSize(cw, ch);
    if (cw <= 0 || ch <= 0) return 0;
    if (w->canvas.size() != static_cast<size_t>(cw) * ch * 4) w->canvas.assign(static_cast<size_t>(cw) * ch * 4, 0);
    const auto* src = static_cast<const uint8_t*>(bits);
    const int dw = wd < 0 ? -wd : wd, dh = hd < 0 ? -hd : hd;
    for (int y = 0; y < dh; ++y) {
        const int ty = yd + (hd < 0 ? -y : y);
        if (ty < 0 || ty >= ch) continue;
        const int sy = ys + static_cast<int>(static_cast<int64_t>(y) * hs / dh);
        if (sy < 0 || sy >= rows) continue;
        const uint8_t* row = src + static_cast<size_t>(topDown ? sy : rows - 1 - sy) * stride;
        for (int x = 0; x < dw; ++x) {
            const int tx = xd + (wd < 0 ? -x : x);
            if (tx < 0 || tx >= cw) continue;
            const int sx = xs + static_cast<int>(static_cast<int64_t>(x) * ws / dw);
            if (sx < 0 || sx >= bw) continue;
            const uint8_t* p = row + static_cast<size_t>(sx) * bytes;
            uint8_t* o = &w->canvas[(static_cast<size_t>(ty) * cw + tx) * 4];
            o[0] = p[2]; o[1] = p[1]; o[2] = p[0]; o[3] = 255;
        }
    }
    w->platform->PresentPixels(w->canvas.data(), cw, ch);
    return std::min(hs, rows);
}

const Export kGdiExports[] = {
    {"gdi32.dll", "ChoosePixelFormat", reinterpret_cast<void*>(&ChoosePixelFormat)},
    {"gdi32.dll", "SetPixelFormat", reinterpret_cast<void*>(&SetPixelFormat)},
    {"gdi32.dll", "GetPixelFormat", reinterpret_cast<void*>(&GetPixelFormat)},
    {"gdi32.dll", "DescribePixelFormat", reinterpret_cast<void*>(&DescribePixelFormat)},
    {"gdi32.dll", "SwapBuffers", reinterpret_cast<void*>(&SwapBuffers)},
    {"gdi32.dll", "GetDeviceCaps", reinterpret_cast<void*>(&GetDeviceCaps)},
    {"gdi32.dll", "CreateBitmap", reinterpret_cast<void*>(&CreateBitmap)},
    {"gdi32.dll", "CreateDIBSection", reinterpret_cast<void*>(&CreateDIBSection)},
    {"gdi32.dll", "DeleteObject", reinterpret_cast<void*>(&DeleteObject)},
    {"gdi32.dll", "StretchDIBits", reinterpret_cast<void*>(&StretchDIBits)},
};
const RegisterExports<sizeof(kGdiExports) / sizeof(kGdiExports[0])> gGdiExports(kGdiExports);

}  // namespace

GdiBitmap* BitmapOf(void* h) {
    std::lock_guard<std::mutex> lock(gBitmapLock);
    auto it = Bitmaps().find(static_cast<GdiBitmap*>(h));
    return it == Bitmaps().end() ? nullptr : *it;
}

}  // namespace okaywinrun
