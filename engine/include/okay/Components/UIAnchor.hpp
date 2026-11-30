#pragma once
#include "okay/Math/Vec2.hpp"

namespace okay {

/// Where a UI element's position is measured from. `TopLeft` is the classic
/// pixels-from-the-top-left; the others anchor to a screen edge, corner, or the
/// center so layouts adapt to the window size. `position` is then an *offset*
/// from that anchor — e.g. `TopRight` with offset `(-20, 20)` keeps an element
/// 20px in from the top-right corner whatever the resolution.
/// The nine fixed points are followed by three *stretch* anchors
/// (stretch presets). A stretch widget fills a canvas axis and reinterprets its
/// `position`/`size` as MARGINS rather than an
/// offset + extent — see ResolveAnchorRect. New values are appended so the
/// serialized anchor index of existing scenes is unchanged.
enum class UIAnchor {
    TopLeft, TopCenter, TopRight,
    MiddleLeft, Center, MiddleRight,
    BottomLeft, BottomCenter, BottomRight,
    StretchHorizontal,   // fill width:  position=(left,top), size=(right margin, height)
    StretchVertical,     // fill height: position=(left,top), size=(width, bottom margin)
    StretchFull          // fill both:   position=(left,top) margins, size=(right,bottom) margins
};

/// Does this anchor stretch a widget across a canvas axis (rather than pin it at a
/// fixed point)? Stretch anchors size themselves from the canvas, so tools treat
/// their `position`/`size` fields as margins.
inline bool AnchorIsStretch(UIAnchor a) {
    return a == UIAnchor::StretchHorizontal ||
           a == UIAnchor::StretchVertical   ||
           a == UIAnchor::StretchFull;
}

/// Current UI canvas (render-target) size in pixels. The runtime sets this each
/// frame so anchored widgets and their hit-tests agree on where things sit.
/// This is also the state behind the scripts' Screen API (Screen.width, Screen.dpi, Screen.orientation...): the
/// host fills the extra facts below (the editor's device emulator from the emulated phone; a desktop leaves the
/// defaults).
struct UICanvas {
    static float& Width()  { static float w = 1280.0f; return w; }
    static float& Height() { static float h = 720.0f;  return h; }
    static void Set(float w, float h) { Width() = w; Height() = h; }
    /// Dots per inch of the canvas as drawn: a length of Dpi() canvas pixels is one inch on the screen. 96 on a desktop.
    static float& Dpi() { static float d = 96.0f; return d; }
    /// 0 portrait, 1 landscape left (the device's top edge on the left), 2 portrait upside down, 3 landscape right;
    /// -1 = no device says: landscape when the canvas is wider than tall (OrientationNow).
    static int& Orientation() { static int o = -1; return o; }
    static int OrientationNow() { return Orientation() >= 0 ? Orientation() : (Width() >= Height() ? 1 : 0); }
    /// The system's dark appearance (a phone's dark mode); false on a desktop.
    static bool& DarkTheme() { static bool d = false; return d; }
    /// Height in canvas pixels of the on-screen keyboard covering the bottom of the screen (0 = not shown).
    static float& KeyboardHeight() { static float k = 0.0f; return k; }
    /// How far the screen-space UI is moved up, as a fraction of the screen height, so the focused text field stays above
    /// the on-screen keyboard when no scroll view could bring it there (UIKeyboardAvoider, UIInputField.hpp; Android's
    /// "adjustPan"). 0 when no keyboard is shown. The layout (GetUIScreenRect, UIResolveOrigin) applies it to top-level widgets.
    static float& KeyboardPan() { static float p = 0.0f; return p; }
};

/// Extra scale applied to Constant-Pixel-Size UI so the editor's Game view can preview
/// the game at a chosen resolution (a fixed-px HUD looks smaller at 4K than at 720p,
///). 1.0 everywhere except the editor Game view when a fixed resolution
/// is selected, where it's (on-screen height / target height). ScaleWithScreenSize
/// canvases are unaffected — they already scale with the reference resolution.
inline float& UIResolutionScale() { static float s = 1.0f; return s; }

/// Screen (canvas) pixels per 1/referenceDpi inch, for UI that keeps the same physical size on every screen (Canvas's Constant
/// Physical Size, the touch-target size). On a phone or tablet, one that reports its orientation (the platform layer or the
/// editor's simulator sets UICanvas::Orientation), it is UICanvas::Dpi() / referenceDpi. A desktop window has no size we trust
/// (the reader sits further away), so it draws 1:1 like Constant Pixel Size, times the editor's preview scale.
inline float UIPhysicalScale(float referenceDpi) {
    if (UICanvas::Orientation() < 0 || !(UICanvas::Dpi() > 1.0f)) return UIResolutionScale();
    return UICanvas::Dpi() / (referenceDpi > 1.0f ? referenceDpi : 160.0f);
}

/// Resolve an anchored element to its absolute top-left pixel, given its offset
/// `position`, its `size`, and the canvas dimensions.
inline Vec2 ResolveAnchor(UIAnchor a, const Vec2& position, const Vec2& size,
                          float canvasW, float canvasH) {
    float x = position.x, y = position.y;
    switch (a) {
        case UIAnchor::TopLeft:                                                                  break;
        case UIAnchor::TopCenter:    x += (canvasW - size.x) * 0.5f;                             break;
        case UIAnchor::TopRight:     x += canvasW - size.x;                                      break;
        case UIAnchor::MiddleLeft:                                  y += (canvasH - size.y) * 0.5f; break;
        case UIAnchor::Center:       x += (canvasW - size.x) * 0.5f; y += (canvasH - size.y) * 0.5f; break;
        case UIAnchor::MiddleRight:  x += canvasW - size.x;          y += (canvasH - size.y) * 0.5f; break;
        case UIAnchor::BottomLeft:                                  y += canvasH - size.y;       break;
        case UIAnchor::BottomCenter: x += (canvasW - size.x) * 0.5f; y += canvasH - size.y;      break;
        case UIAnchor::BottomRight:  x += canvasW - size.x;          y += canvasH - size.y;      break;
        // Stretch origins are the top-left margin. The extent is not `size` (those
        // fields are the other margins) — callers that need the real rect use
        // ResolveAnchorRect.
        case UIAnchor::StretchHorizontal:
        case UIAnchor::StretchVertical:
        case UIAnchor::StretchFull:                                                             break;
    }
    return {x, y};
}

/// Convenience overload using the current UICanvas size (for hit-testing).
inline Vec2 ResolveAnchor(UIAnchor a, const Vec2& position, const Vec2& size) {
    return ResolveAnchor(a, position, size, UICanvas::Width(), UICanvas::Height());
}

/// Resolve a widget to BOTH its absolute top-left pixel and its effective size on a
/// canvas of `cw` x `ch`. For the nine fixed anchors this just forwards to
/// ResolveAnchor and passes `size` through. For the three stretch anchors it
/// reinterprets `position`/`size` as margins:
///   - StretchHorizontal: width = cw - left - right (position.x=left, size.x=right);
///                        height stays `size.y`, top stays `position.y`.
///   - StretchVertical:   height = ch - top - bottom (position.y=top, size.y=bottom);
///                        width stays `size.x`, left stays `position.x`.
///   - StretchFull:       fills both axes, all four values are margins.
/// This is the single source of truth for stretch layout, shared by rendering,
/// hit-testing and the editor.
inline void ResolveAnchorRect(UIAnchor a, const Vec2& position, const Vec2& size,
                              float cw, float ch, Vec2& origin, Vec2& outSize) {
    switch (a) {
        case UIAnchor::StretchHorizontal:
            origin  = { position.x, position.y };
            outSize = { cw - position.x - size.x, size.y };
            break;
        case UIAnchor::StretchVertical:
            origin  = { position.x, position.y };
            outSize = { size.x, ch - position.y - size.y };
            break;
        case UIAnchor::StretchFull:
            origin  = { position.x, position.y };
            outSize = { cw - position.x - size.x, ch - position.y - size.y };
            break;
        default:
            outSize = size;
            origin  = ResolveAnchor(a, position, size, cw, ch);
            break;
    }
    if (outSize.x < 0.0f) outSize.x = 0.0f;   // don't invert when margins overlap
    if (outSize.y < 0.0f) outSize.y = 0.0f;
}

} // namespace okay
