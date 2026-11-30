#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Components/UIAnchor.hpp"   // UIResolutionScale()
#include <cmath>

namespace okay {

/// The root of a screen-space UI, mirroring Canvas + CanvasScaler. A
/// scene's UI widgets are laid out in pixels; a Canvas decides how those pixels
/// map to the actual window so a HUD designed at one resolution stays sensible
/// at another.
///
///  - ConstantPixelSize: widgets stay the size you authored (1:1 pixels).
///  - ScaleWithScreenSize: widgets scale relative to a `referenceResolution`,
///    blending the width- and height-based scale by `matchWidthOrHeight`
///    (0 = follow width, 1 = follow height) — a log2 blend.
///  - ConstantPhysicalSize: a design pixel is 1/`referenceDpi` inch (160 = Android's
///    dp, about an iOS point), so a button is the same size under the thumb on every
///    phone and tablet whatever its resolution (UIPhysicalScale). A desktop draws it 1:1.
///
/// `sortOrder` lets multiple canvases stack (higher draws on top). The runtime
/// and editor query ScaleFactor() to size the UI for the current view.
class Canvas final : public Behaviour {
public:
    enum class ScaleMode { ConstantPixelSize, ScaleWithScreenSize, ConstantPhysicalSize };   // appended: saved as its index

    // New canvases scale with the screen (a HUD that keeps its layout at any window
    // size); saved canvases keep the mode they were saved with.
    ScaleMode scaleMode = ScaleMode::ScaleWithScreenSize;
    Vec2  referenceResolution{1280.0f, 720.0f};
    /// How Scale With Screen Size fits the reference resolution on a screen of a
    /// different shape:
    ///  - MatchWidthOrHeight: blend width / height by `matchWidthOrHeight`.
    ///  - Expand: the whole reference layout always fits (a 1280x720 menu shows
    ///    fully on a portrait phone; the canvas grows the other way).
    ///  - Shrink: the reference layout always covers the screen (may crop).
    enum class ScreenMatch { MatchWidthOrHeight, Expand, Shrink };
    ScreenMatch screenMatch = ScreenMatch::MatchWidthOrHeight;   // the editor makes new canvases Expand
    float matchWidthOrHeight = 0.5f;   // 0 = width, 1 = height
    float scaleFactor = 1.0f;          // extra user multiplier (applied in every mode)
    float referenceDpi = 160.0f;       // Constant Physical Size: design pixels per inch (160 = dp)
    int   sortOrder = 0;
    bool  visible = true;              // hide/show every widget under this canvas
    float opacity = 1.0f;             // 0..1 master fade for this canvas's widgets

    // ---- World-space mode ("World Space" render mode) ----
    // When true, this canvas lives on a plane in the 3D world (at its GameObject's
    // position) instead of the screen. Its widgets are authored in `designResolution`
    // pixels and projected through the active camera each frame, so buttons, panels,
    // images, sliders — every regular UI widget — render in-world (signs, terminals,
    // nameplates). `worldPixelsPerUnit` sets the size (design px per world unit) and
    // `billboard` keeps it facing the camera.
    bool  worldSpace = false;
    Vec2  designResolution{1280.0f, 720.0f};   // the canvas's own pixel space
    float worldPixelsPerUnit = 100.0f;         // design px per world unit (bigger = smaller in-world)
    bool  billboard = true;                    // always face the camera

    /// The pixel-scale this canvas applies for an actual screen of w x h. The
    /// user `scaleFactor` multiplies the result in both modes, so it always works
    /// as an extra UI zoom.
    float ScaleFactor(float screenW, float screenH) const {
        if (scaleMode == ScaleMode::ConstantPixelSize)
            return scaleFactor * UIResolutionScale();   // preview a fixed-px HUD at any resolution
        if (scaleMode == ScaleMode::ConstantPhysicalSize)
            return scaleFactor * UIPhysicalScale(referenceDpi);
        float rw = referenceResolution.x > 1.0f ? referenceResolution.x : 1.0f;
        float rh = referenceResolution.y > 1.0f ? referenceResolution.y : 1.0f;
        const float sw = screenW > 1.0f ? screenW : 1.0f, sh = screenH > 1.0f ? screenH : 1.0f;
        if (screenMatch == ScreenMatch::Expand) return std::fmin(sw / rw, sh / rh) * scaleFactor;
        if (screenMatch == ScreenMatch::Shrink) return std::fmax(sw / rw, sh / rh) * scaleFactor;
        float logW = std::log2((screenW > 1.0f ? screenW : 1.0f) / rw);
        float logH = std::log2((screenH > 1.0f ? screenH : 1.0f) / rh);
        float m = matchWidthOrHeight < 0.0f ? 0.0f : (matchWidthOrHeight > 1.0f ? 1.0f : matchWidthOrHeight);
        float t = logW * (1.0f - m) + logH * m;
        return std::pow(2.0f, t) * scaleFactor;
    }
};

} // namespace okay
