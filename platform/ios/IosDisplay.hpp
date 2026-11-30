#pragma once
// Screen size, safe area and orientation on iOS, in the engine's pixels. Pure C++ (no Apple headers), compiled and tested
// on Linux.
//
// UIKit gives sizes in points; the drawable (CAMetalLayer.drawableSize) is in pixels: points x contentScaleFactor (2 or 3
// on current iPhones; nativeScale may differ on some models, the view controller passes the scale it gave the layer).
// UIView.safeAreaInsets (points, already for the current orientation: the notch / Dynamic Island side, the home indicator
// at the bottom) becomes a pixel rectangle the game's UI should stay inside. The interface orientation comes from
// UIWindowScene.interfaceOrientation; the orientations a game allows become a UIInterfaceOrientationMask
// (supportedInterfaceOrientations / UISupportedInterfaceOrientations in Info.plist, IosInfoPlist.hpp).
//
// Written from Apple's UIKit documentation (UIView.safeAreaInsets, UIScreen.scale / nativeScale, UIInterfaceOrientation,
// UIInterfaceOrientationMask, UIWindowScene.interfaceOrientation). No other project's code.
#include <cstdint>
#include <string>

namespace okay::ios {

/// UIInterfaceOrientation, by meaning. Apple's UIInterfaceOrientationLandscapeLeft is "the home button on the left side"
/// (the opposite of UIDeviceOrientationLandscapeLeft); the .mm maps the named constants, never raw numbers.
enum class Orientation : std::uint8_t { Unknown, Portrait, PortraitUpsideDown, LandscapeLeft, LandscapeRight };

inline const char* OrientationName(Orientation o) {
    switch (o) {
        case Orientation::Portrait: return "portrait";
        case Orientation::PortraitUpsideDown: return "portrait_upside_down";
        case Orientation::LandscapeLeft: return "landscape_left";
        case Orientation::LandscapeRight: return "landscape_right";
        default: return "unknown";
    }
}
inline bool IsLandscape(Orientation o) { return o == Orientation::LandscapeLeft || o == Orientation::LandscapeRight; }

/// The orientations a game allows (bit per Orientation), the engine's side of UIInterfaceOrientationMask.
enum OrientationBits : std::uint8_t {
    kAllowPortrait = 1, kAllowPortraitUpsideDown = 2, kAllowLandscapeLeft = 4, kAllowLandscapeRight = 8,
    kAllowLandscape = kAllowLandscapeLeft | kAllowLandscapeRight,
    kAllowAll = kAllowPortrait | kAllowPortraitUpsideDown | kAllowLandscape,
};

/// A game's orientation setting ("portrait", "landscape", "any", "sensor_portrait"...) as allowed bits. Unknown words
/// allow every orientation but upside-down portrait (what iPhone apps get by default). iPhones without a home button do not
/// rotate apps upside down, so "any" there still behaves like all-but-upside-down; the mask just allows it.
inline std::uint8_t ParseOrientationSetting(const std::string& s) {
    if (s == "portrait") return kAllowPortrait;
    if (s == "portrait_upside_down") return kAllowPortraitUpsideDown;
    if (s == "portrait_both" || s == "sensor_portrait") return kAllowPortrait | kAllowPortraitUpsideDown;
    if (s == "landscape" || s == "sensor_landscape") return kAllowLandscape;
    if (s == "landscape_left") return kAllowLandscapeLeft;
    if (s == "landscape_right") return kAllowLandscapeRight;
    if (s == "any" || s == "all" || s == "sensor") return kAllowAll;
    return kAllowPortrait | kAllowLandscape;
}

/// Insets in points (UIEdgeInsets: top, left, bottom, right).
struct InsetsPt { float top = 0, left = 0, bottom = 0, right = 0; };

/// The view as the engine uses it.
struct ViewMetrics {
    int widthPx = 0, heightPx = 0;   // the drawable
    float scale = 1.0f;              // pixels per point
    // The safe area as a pixel rectangle inside the drawable (top-left origin, like the engine's window pixels).
    int safeX = 0, safeY = 0, safeW = 0, safeH = 0;
    Orientation orientation = Orientation::Unknown;
};

inline int RoundPx(float v) { return (int)(v < 0 ? v - 0.5f : v + 0.5f); }

/// The view's bounds in points, its scale and its safe-area insets -> pixels. A safe area that would be empty or negative
/// (bad insets) falls back to the whole view. The drawable size is rounded the way CAMetalLayer rounds drawableSize
/// (to the nearest pixel).
inline ViewMetrics ComputeMetrics(float widthPt, float heightPt, float scale, const InsetsPt& in, Orientation o) {
    ViewMetrics m;
    m.scale = scale > 0.0f ? scale : 1.0f;
    m.widthPx = RoundPx(widthPt * m.scale);
    m.heightPx = RoundPx(heightPt * m.scale);
    if (m.widthPx < 1) m.widthPx = 1;
    if (m.heightPx < 1) m.heightPx = 1;
    auto clampPx = [&](float pt) { const int v = RoundPx(pt * m.scale); return v < 0 ? 0 : v; };
    const int t = clampPx(in.top), l = clampPx(in.left), b = clampPx(in.bottom), r = clampPx(in.right);
    m.safeX = l; m.safeY = t; m.safeW = m.widthPx - l - r; m.safeH = m.heightPx - t - b;
    if (m.safeW <= 0 || m.safeH <= 0) { m.safeX = m.safeY = 0; m.safeW = m.widthPx; m.safeH = m.heightPx; }
    m.orientation = o;
    return m;
}

/// What changed between two metrics: the size (WindowResized), the safe area, the orientation.
struct MetricsChange { bool size = false, safeArea = false, orientation = false; bool Any() const { return size || safeArea || orientation; } };
inline MetricsChange Compare(const ViewMetrics& a, const ViewMetrics& b) {
    MetricsChange c;
    c.size = a.widthPx != b.widthPx || a.heightPx != b.heightPx;
    c.safeArea = a.safeX != b.safeX || a.safeY != b.safeY || a.safeW != b.safeW || a.safeH != b.safeH;
    c.orientation = a.orientation != b.orientation;
    return c;
}

/// Is orientation `o` allowed by `bits`? Unknown (face up / down) is always allowed: the system keeps the last one.
inline bool Allowed(std::uint8_t bits, Orientation o) {
    switch (o) {
        case Orientation::Portrait: return bits & kAllowPortrait;
        case Orientation::PortraitUpsideDown: return bits & kAllowPortraitUpsideDown;
        case Orientation::LandscapeLeft: return bits & kAllowLandscapeLeft;
        case Orientation::LandscapeRight: return bits & kAllowLandscapeRight;
        default: return true;
    }
}

} // namespace okay::ios
