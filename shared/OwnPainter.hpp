#pragma once
// Which painter draws a window of the own platform backend (OKAY_PLATFORM_BACKEND=own, off by default).
//
//   OKAY_OWN_PAINTER unset, "opengl" or "gl"   the OpenGL painter (okay::platform::CreateGLPainter: GLX on Linux, WGL on Windows),
//                                              and the software painter when GL cannot start on that window (the reason is logged).
//   OKAY_OWN_PAINTER "software" or "soft"      the software painter (OkayUI::soft::CreateWindowPainter: CPU, XPutImage / StretchDIBits).
//   OKAY_OWN_PAINTER "direct3d11" or "d3d11"   the Direct3D 11 painter (okay::platform::CreateD3D11Painter, Windows; on a window made
//                                              without a GL pixel format), the software painter when it cannot start.
//
// The player and the editor on Windows take the Direct3D 11 painter first when Direct3D 11 draws their 3D (D3D11PainterAllowed:
// unless OKAY_OWN_PAINTER names another painter), and fall back to these.
//
// The app registers MakeOwnPainter with okay::pb::SetOwnPainterFactory and asks for GL-capable windows with OwnWindowsWantGL, so
// okay::pb::CreateRenderer on an own-backend window gets the painter chosen here. Each choice is printed once per window on stderr.
#include "PainterBridge.hpp"
#if __has_include("OkayUI_SoftPainter.hpp")   // the software painter is there when the app links okay_ui_soft
#include "OkayUI_SoftPainter.hpp"
#define OKAY_OWN_PAINTER_HAVE_SOFT 1
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace okay::pb {

enum class OwnPainterPick { OpenGL, Software, Direct3D11 };

/// The value of OKAY_OWN_PAINTER as a choice: "software" / "soft" (any letter case) = Software, "direct3d11" / "d3d11" = Direct3D11;
/// anything else, or null, = OpenGL.
inline OwnPainterPick ParseOwnPainter(const char* v) {
    if (!v) return OwnPainterPick::OpenGL;
    std::string s(v);
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (s == "direct3d11" || s == "d3d11") return OwnPainterPick::Direct3D11;
    return s == "software" || s == "soft" ? OwnPainterPick::Software : OwnPainterPick::OpenGL;
}
inline OwnPainterPick OwnPainterChoice() { return ParseOwnPainter(std::getenv("OKAY_OWN_PAINTER")); }
/// A host whose 3D is drawn by Direct3D 11 may take the Direct3D 11 painter: OKAY_OWN_PAINTER is unset or names it (Windows only).
inline bool D3D11PainterAllowedBy(const char* v) {
#if defined(_WIN32)
    return !v || !*v || ParseOwnPainter(v) == OwnPainterPick::Direct3D11;
#else
    (void)v;
    return false;
#endif
}
inline bool D3D11PainterAllowed() { return D3D11PainterAllowedBy(std::getenv("OKAY_OWN_PAINTER")); }
/// True when a window made on `b` should be tried with the Direct3D 11 painter first (made WITHOUT WindowDesc::opengl): `b` is the
/// own backend, this is Windows, and OKAY_OWN_PAINTER does not name another painter.
inline bool WindowsWantD3D11Painter(const okay::platform::Backend* b) {
    return b && b->Kind() == okay::platform::BackendKind::Own && D3D11PainterAllowed();
}
/// The Direct3D 11 painter as a painter factory (okay::pb::SetOwnPainterFactory); null (the reason printed) when it cannot start.
inline std::unique_ptr<okay::platform::Painter> MakeD3D11Painter(okay::platform::Window& w, const okay::platform::PainterDesc& d) {
    std::string err;
    std::unique_ptr<okay::platform::Painter> p = okay::platform::CreateD3D11Painter(w, d, &err);
    std::fprintf(stderr, p ? "own painter: direct3d11\n" : "own painter: Direct3D 11 could not start (%s)\n", err.c_str());
    return p;
}

/// True when windows made on `b` should carry a GL pixel format (WindowDesc::opengl): `b` is the own backend and OpenGL will be tried.
inline bool OwnWindowsWantGL(const okay::platform::Backend* b) {
    return b && b->Kind() == okay::platform::BackendKind::Own && OwnPainterChoice() == OwnPainterPick::OpenGL;
}

/// The painter for an own-backend window: OpenGL first unless OKAY_OWN_PAINTER says software or direct3d11, the software painter as
/// the fallback.
inline std::unique_ptr<okay::platform::Painter> MakeOwnPainter(okay::platform::Window& w, const okay::platform::PainterDesc& d) {
    if (OwnPainterChoice() == OwnPainterPick::OpenGL) {
        if (okay::platform::Backend* b = okay::platform::Get(okay::platform::BackendKind::Own)) {
            std::string err;
            if (std::unique_ptr<okay::platform::Painter> p = okay::platform::CreateGLPainter(w, *b, d, &err)) {
                std::fprintf(stderr, "own painter: opengl (OKAY_OWN_PAINTER=software for the CPU painter)\n");
                return p;
            }
            std::fprintf(stderr, "own painter: OpenGL could not start (%s); using the software painter\n", err.c_str());
        }
    } else if (OwnPainterChoice() == OwnPainterPick::Direct3D11) {
        std::string err;
        if (std::unique_ptr<okay::platform::Painter> p = okay::platform::CreateD3D11Painter(w, d, &err)) {
            std::fprintf(stderr, "own painter: direct3d11 (OKAY_OWN_PAINTER=direct3d11)\n");
            return p;
        }
        std::fprintf(stderr, "own painter: Direct3D 11 could not start (%s); using the software painter\n", err.c_str());
    } else std::fprintf(stderr, "own painter: software (OKAY_OWN_PAINTER=software)\n");
#ifdef OKAY_OWN_PAINTER_HAVE_SOFT
    return OkayUI::soft::CreateWindowPainter(w, d);
#else
    std::fprintf(stderr, "own painter: this build has no software painter (okay_ui_soft not linked)\n");
    return nullptr;
#endif
}

} // namespace okay::pb
