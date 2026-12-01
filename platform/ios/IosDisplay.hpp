#pragma once
// Screen size, safe area and orientation on iOS, in the engine's terms. Pure C++ (no Apple headers), compiled and tested on
// Linux.
//
// UIKit gives sizes in points; the drawable (CAMetalLayer.drawableSize) is in pixels: points x contentScaleFactor (2 or 3 on
// current iPhones; the view controller passes the scale it gave the layer). UIView.safeAreaInsets (points, already for the
// current orientation: the notch / Dynamic Island side, the home indicator) becomes the engine's one safe-area fact,
// okay::UISafeInsets() (fractions of the screen; Components/UISafeArea.hpp), and a SafeAreaChanged event. The interface
// orientation (UIWindowScene.interfaceOrientation) becomes okay::mobile::Orientation and an OrientationChanged event (e.x),
// and the game's allow-list (mobile::OrientationBits) becomes UIInterfaceOrientationMask in app/IosViewController.mm.
//
// Written from Apple's UIKit documentation (UIView.safeAreaInsets, UIKeyboardFrameEndUserInfoKey, UIScreen.scale / nativeScale, UIInterfaceOrientation,
// UIWindowScene.interfaceOrientation).
#include "okay/Platform/Mobile.hpp"

#include <cstdint>

namespace okay::ios {

/// Insets in points (UIEdgeInsets: top, left, bottom, right).
struct InsetsPt { float top = 0, left = 0, bottom = 0, right = 0; };

/// The view as the engine uses it.
struct ViewMetrics {
    int widthPx = 0, heightPx = 0;   // the drawable
    float scale = 1.0f;              // pixels per point
    // The safe area as a pixel rectangle inside the drawable (top-left origin, like the engine's window pixels).
    int safeX = 0, safeY = 0, safeW = 0, safeH = 0;
    // The same as fractions of the drawable (what UISafeInsets() holds).
    float fracLeft = 0, fracTop = 0, fracRight = 0, fracBottom = 0;
    mobile::Orientation orientation = mobile::Orientation::Portrait;
};

inline int RoundPx(float v) { return (int)(v < 0 ? v - 0.5f : v + 0.5f); }

/// The view's bounds in points, its scale and its safe-area insets -> pixels and fractions. A safe area that would be empty or
/// negative (bad insets) falls back to the whole view. The drawable size is rounded to the nearest pixel (as CAMetalLayer's
/// drawableSize is).
inline ViewMetrics ComputeMetrics(float widthPt, float heightPt, float scale, const InsetsPt& in, mobile::Orientation o) {
    ViewMetrics m;
    m.scale = scale > 0.0f ? scale : 1.0f;
    m.widthPx = RoundPx(widthPt * m.scale);
    m.heightPx = RoundPx(heightPt * m.scale);
    if (m.widthPx < 1) m.widthPx = 1;
    if (m.heightPx < 1) m.heightPx = 1;
    auto clampPx = [&](float pt) { const int v = RoundPx(pt * m.scale); return v < 0 ? 0 : v; };
    int t = clampPx(in.top), l = clampPx(in.left), b = clampPx(in.bottom), r = clampPx(in.right);
    if (m.widthPx - l - r <= 0 || m.heightPx - t - b <= 0) t = l = b = r = 0;
    m.safeX = l; m.safeY = t; m.safeW = m.widthPx - l - r; m.safeH = m.heightPx - t - b;
    m.fracLeft = (float)l / (float)m.widthPx; m.fracRight = (float)r / (float)m.widthPx;
    m.fracTop = (float)t / (float)m.heightPx; m.fracBottom = (float)b / (float)m.heightPx;
    m.orientation = o;
    return m;
}

/// What changed between two metrics: the size (WindowResized), the safe area (SafeAreaChanged), the orientation
/// (OrientationChanged).
struct MetricsChange { bool size = false, safeArea = false, orientation = false; bool Any() const { return size || safeArea || orientation; } };
inline MetricsChange Compare(const ViewMetrics& a, const ViewMetrics& b) {
    MetricsChange c;
    c.size = a.widthPx != b.widthPx || a.heightPx != b.heightPx;
    c.safeArea = a.safeX != b.safeX || a.safeY != b.safeY || a.safeW != b.safeW || a.safeH != b.safeH;
    c.orientation = a.orientation != b.orientation;
    return c;
}

/// How many points of the view the on-screen keyboard covers at the bottom, from the keyboard's end frame in the view's
/// coordinates (UIKeyboardFrameEndUserInfoKey converted with -[UIView convertRect:fromCoordinateSpace:]). Only a keyboard that
/// reaches the view's bottom edge (a docked keyboard) covers anything; a floating or split iPad keyboard, an empty frame and
/// bad numbers cover nothing. At most the whole view.
inline float KeyboardCoverPt(float viewHeightPt, float kbTopPt, float kbHeightPt) {
    if (!(viewHeightPt > 0.0f) || !(kbHeightPt > 0.0f) || !(kbTopPt == kbTopPt)) return 0.0f;   // NaN fails the last test
    if (kbTopPt + kbHeightPt < viewHeightPt - 1.0f) return 0.0f;   // does not reach the bottom edge: floating
    const float c = viewHeightPt - kbTopPt;
    return c <= 0.0f ? 0.0f : c > viewHeightPt ? viewHeightPt : c;
}

} // namespace okay::ios
