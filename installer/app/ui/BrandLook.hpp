#pragma once
// How a game's branding looks (stage 4), drawn with OkayUI's draw list only, so the same code draws the installer window's
// header and the editor's live preview of the Welcome page (editor/InstallerBuilderPanel.cpp): what the developer sees is
// what the person installing sees. Without a branding the header is the plain OkaySpace one of stage 3. Our own code.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okay/UI/OkayUI.hpp"
#include "okayinstall/app/Branding.hpp"

namespace okayinstall::app {

/// A picture made into a texture by the host (the window's painter, the editor's renderer).
struct BrandPicture {
    OkayUI::Tex tex = nullptr;
    int w = 0, h = 0;
};
/// Make a texture from RGBA8 rows (null when the host cannot).
using MakeTextureFn = std::function<OkayUI::Tex(int w, int h, const std::uint8_t* rgba)>;
/// Decode a PNG with the engine's own decoder (okay::DecodeImage) and make it a texture. Empty when either fails.
BrandPicture LoadBrandPicture(const std::vector<std::uint8_t>& png, const MakeTextureFn& make, std::string* err = nullptr);

struct BrandLook {
    bool branded = false;
    OkayUI::Color32 accent = 0, header = 0, headerText = 0, headerDim = 0, accentText = 0;
    BrandPicture logo, background;
};
/// The plain look (the person's design colours, as stage 3) for b == null; the game's colours otherwise.
BrandLook LookFor(const Branding* b);
/// 0xRRGGBB -> OkayUI's packed colour (opaque).
OkayUI::Color32 PackRgb(std::uint32_t rgb);
/// White or a near-black, whichever reads better on `rgb` (WCAG relative luminance, sRGB).
OkayUI::Color32 ReadableOn(std::uint32_t rgb);

/// Where the last draw put the pictures (screen pixels). OkayUI's software test renderer draws no textures, so the
/// headless pictures paste the decoded images at these rectangles; a real painter draws them itself.
struct BrandRects {
    bool logo = false, background = false;
    float lx = 0, ly = 0, lw = 0, lh = 0;
    float bx = 0, by = 0, bw = 0, bh = 0;
    // the part of the picture shown (texture coordinates), for "cover" fitting
    float bu0 = 0, bv0 = 0, bu1 = 1, bv1 = 1;
};

inline constexpr float kBrandHeaderHeight = 70.0f;

/// The page header: a band in the header colour with an accent line under it, the logo at the left (scaled to fit the
/// band's height), then the title and a smaller line.
void DrawBrandHeader(const OkayUI::DrawList& dl, float x, float y, float w, const std::string& title, const std::string& sub,
                     const BrandLook& look, BrandRects* rects);
/// The background picture over (x, y, w, h), cropped to cover it, under a veil of `veil` so text stays readable.
void DrawBrandBackground(const OkayUI::DrawList& dl, float x, float y, float w, float h, const BrandLook& look, OkayUI::Color32 veil,
                         BrandRects* rects);

/// The Welcome page as the installer shows it, as text for the preview.
struct WelcomePreview {
    std::string title;                 ///< "Install Star Miner 1.2.0"
    std::string productLine;           ///< "Star Miner 1.2.0"
    std::vector<std::string> lines;    ///< description, "By <publisher>", website
    std::string folder;                ///< where it goes by default
    std::string space;                 ///< "Space needed: 120 MB."
    bool forEveryone = false;
};
/// The whole Welcome page (header, background, text, the Install and Close buttons as shapes) inside (x, y, w, h).
void DrawWelcomePreview(const OkayUI::DrawList& dl, float x, float y, float w, float h, const WelcomePreview& page, const BrandLook& look,
                        BrandRects* rects);

}  // namespace okayinstall::app
