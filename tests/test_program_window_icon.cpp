// The OkaySpace programs built on shared/OkayUIFrameLoop.hpp (Script Editor, Visual Script, Browser) show the OkaySpace icon on
// their window, as the editor and the launcher do (shared/AppIcon.hpp). The owner, 2026-11-29: "the visual script and script editor
// dont have icons". The window is opened the way those programs open it (okayuihost::platform::OpenWindow, the software painter),
// on the own X11 backend under Xvfb (tests/run_under_xvfb.sh); a second X connection reads the window's _NET_WM_ICON property
// (the window-manager icon from the EWMH text: CARDINAL width, height, then width x height ARGB pixels).
// Exit 77 = skipped (no display, no own backend, or built without the X11 headers).
#define OKAYUI_HOST_PLATFORM 1
#include "test_framework.hpp"
#include "OkayUIFrameLoop.hpp"
#include "okay/Platform/Painter.hpp"
#include "okay/Platform/Platform.hpp"
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#ifdef OKAY_TEST_HAVE_X11
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

int main() {
    RUN_SUITE("program window icon");
#ifndef OKAY_TEST_HAVE_X11
    std::printf("SKIP: built without the X11 headers\n");
    return 77;
#else
    namespace plat = okay::platform;
    if (!plat::IsCompiledIn(plat::BackendKind::Own) || !std::getenv("DISPLAY")) { std::printf("SKIP: no display (run under Xvfb)\n"); return 77; }
    plat::Backend* b = plat::Get(plat::BackendKind::Own);
    if (!b || !b->Init(plat::InitFlags())) { std::printf("SKIP: the own backend did not start\n"); return 77; }
    setenv("OKAY_OWN_PAINTER", "software", 1);   // no GL needed for the window
    plat::WindowDesc d;
    d.title = "Script Editor"; d.width = 320; d.height = 200;
    std::unique_ptr<plat::Window> win;
    std::unique_ptr<plat::Painter> painter;
    std::string err;
    const bool opened = okayuihost::platform::OpenWindow(*b, d, win, painter, err);
    CHECK(opened);
    if (!opened) std::fprintf(stderr, "  %s\n", err.c_str());
    long w = 0, h = 0, opaque = 0;
    if (win) {
        Display* dpy = XOpenDisplay(nullptr);
        CHECK(dpy != nullptr);
        if (dpy) {
            const ::Window xw = (::Window)(uintptr_t)win->NativeHandle();
            const Atom icon = XInternAtom(dpy, "_NET_WM_ICON", False);
            Atom type = 0; int format = 0; unsigned long n = 0, after = 0; unsigned char* data = nullptr;
            if (XGetWindowProperty(dpy, xw, icon, 0, 1L << 20, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data) {
                const long* v = (const long*)data;   // format 32 is handed out as long
                if (n >= 2) { w = v[0]; h = v[1]; }
                for (unsigned long i = 2; i < n; ++i) if ((((unsigned long)v[i] >> 24) & 0xFF) == 0xFF) ++opaque;   // (Xlib may sign-extend the 32-bit value)
                XFree(data);
            }
            XCloseDisplay(dpy);
        }
    }
    CHECK(w >= 16 && h >= 16);                 // the window carries an icon
    CHECK(opaque > w * h / 4);                 // and it is a picture, not an empty square
    if (w <= 0) std::fprintf(stderr, "  the window has no _NET_WM_ICON\n");
    painter.reset();
    win.reset();
    b->Shutdown();
    TEST_MAIN_RESULT();
#endif
}
