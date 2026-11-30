// How a game's branding looks (BrandLook.hpp). Our own code on OkayUI's draw list; the readable-text rule is the WCAG 2
// relative luminance of sRGB colours; pictures are decoded by the engine's own decoder (okay/Core/ImageDecode.hpp).
#include "BrandLook.hpp"

#include <algorithm>
#include <cmath>

#include "OkayUIAppKit.hpp"   // okayuiapp: the design's colours (the plain look)
#include "okay/Core/ImageDecode.hpp"

namespace okayinstall::app {

namespace UI = OkayUI;

namespace {

float Linear(unsigned c8) {
    const float c = float(c8) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
float Luminance(std::uint32_t rgb) {
    return 0.2126f * Linear((rgb >> 16) & 0xff) + 0.7152f * Linear((rgb >> 8) & 0xff) + 0.0722f * Linear(rgb & 0xff);
}
UI::Color32 WithAlpha(UI::Color32 c, unsigned a) { return (c & 0x00ffffffu) | ((a & 0xffu) << 24); }

// Word-wrap `text` to `width` pixels (and at '\n').
std::vector<std::string> Wrap(const std::string& text, float width) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) nl = text.size();
        const std::string para = text.substr(start, nl - start);
        std::string line;
        std::size_t i = 0;
        while (i < para.size()) {
            std::size_t sp = para.find(' ', i);
            if (sp == std::string::npos) sp = para.size();
            const std::string word = para.substr(i, sp - i);
            const std::string tryLine = line.empty() ? word : line + " " + word;
            if (!line.empty() && UI::CalcTextWidth(tryLine.c_str()) > width) {
                out.push_back(line);
                line = word;
            } else {
                line = tryLine;
            }
            i = sp + 1;
        }
        out.push_back(line);
        start = nl + 1;
    }
    return out;
}

}  // namespace

UI::Color32 PackRgb(std::uint32_t rgb) { return UI::RGBA((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, 255); }

UI::Color32 ReadableOn(std::uint32_t rgb) {
    // Contrast against white (1.05 / (L + 0.05)) and against near-black #141414 ((L + 0.05) / (Lb + 0.05)): the larger wins.
    const float L = Luminance(rgb);
    const float lb = Luminance(0x141414);
    const float onWhite = 1.05f / (L + 0.05f), onBlack = (L + 0.05f) / (lb + 0.05f);
    return onWhite >= onBlack ? UI::RGBA(255, 255, 255) : UI::RGBA(20, 20, 20);
}

BrandPicture LoadBrandPicture(const std::vector<std::uint8_t>& png, const MakeTextureFn& make, std::string* err) {
    BrandPicture p;
    if (png.empty() || !make) return p;
    okay::DecodedImage img;
    std::string why;
    if (okay::DetectImageFormat(png.data(), png.size()) != okay::ImageFormat::PNG) {
        if (err) *err = "not a PNG file";
        return p;
    }
    if (!okay::DecodeImage(png.data(), png.size(), img, &why)) {
        if (err) *err = why;
        return p;
    }
    p.tex = make(img.width, img.height, img.rgba.data());
    if (p.tex) { p.w = img.width; p.h = img.height; }
    return p;
}

BrandLook LookFor(const Branding* b) {
    BrandLook l;
    l.accent = okayuiapp::kAccent;
    l.header = okayuiapp::kPanel;
    l.headerText = okayuiapp::kText;
    l.headerDim = okayuiapp::kDim;
    l.accentText = UI::RGBA(255, 255, 255);
    if (!b) return l;
    l.branded = true;
    if (b->hasAccent) { l.accent = PackRgb(b->accent); l.accentText = ReadableOn(b->accent); }
    if (b->hasHeader) {
        l.header = PackRgb(b->header);
        l.headerText = ReadableOn(b->header);
        l.headerDim = WithAlpha(l.headerText, 170);
    }
    return l;
}

void DrawBrandHeader(const UI::DrawList& dl, float x, float y, float w, const std::string& title, const std::string& sub,
                     const BrandLook& look, BrandRects* rects) {
    const float h = kBrandHeaderHeight;
    dl.AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + h), look.header);
    dl.AddRectFilled(UI::Vec2(x, y + h - 3), UI::Vec2(x + w, y + h), look.accent);
    float tx = x + 24.0f;
    if (look.logo.tex && look.logo.w > 0 && look.logo.h > 0) {
        const float maxH = h - 18.0f, maxW = 160.0f;
        const float s = std::min(maxH / float(look.logo.h), maxW / float(look.logo.w));
        const float lw = float(look.logo.w) * s, lh = float(look.logo.h) * s;
        const float lx = x + 16.0f, ly = y + (h - 3.0f - lh) * 0.5f;
        dl.AddImage(look.logo.tex, UI::Vec2(lx, ly), UI::Vec2(lx + lw, ly + lh));
        if (rects) { rects->logo = true; rects->lx = lx; rects->ly = ly; rects->lw = lw; rects->lh = lh; }
        tx = lx + lw + 14.0f;
    }
    dl.AddText(UI::Vec2(tx, y + 16), look.headerText, title.c_str());
    dl.AddText(UI::Vec2(tx, y + 40), look.headerDim, sub.c_str());
}

void DrawBrandBackground(const UI::DrawList& dl, float x, float y, float w, float h, const BrandLook& look, UI::Color32 veil,
                         BrandRects* rects) {
    if (!look.background.tex || look.background.w <= 0 || look.background.h <= 0 || w <= 0 || h <= 0) return;
    // "Cover": scale so the picture fills the area, crop the overflow evenly.
    const float pa = float(look.background.w) / float(look.background.h), aa = w / h;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    if (pa > aa) { const float keep = aa / pa; u0 = (1 - keep) * 0.5f; u1 = u0 + keep; }
    else { const float keep = pa / aa; v0 = (1 - keep) * 0.5f; v1 = v0 + keep; }
    dl.AddImage(look.background.tex, UI::Vec2(x, y), UI::Vec2(x + w, y + h), UI::Vec2(u0, v0), UI::Vec2(u1, v1));
    dl.AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + h), veil);
    if (rects) {
        rects->background = true;
        rects->bx = x; rects->by = y; rects->bw = w; rects->bh = h;
        rects->bu0 = u0; rects->bv0 = v0; rects->bu1 = u1; rects->bv1 = v1;
    }
}

void DrawWelcomePreview(const UI::DrawList& dl, float x, float y, float w, float h, const WelcomePreview& page, const BrandLook& look,
                        BrandRects* rects) {
    const float footer = 58.0f, pad = 24.0f;
    dl.PushClipRect(UI::Vec2(x, y), UI::Vec2(x + w, y + h));
    dl.AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + h), okayuiapp::kBack);
    DrawBrandBackground(dl, x, y + kBrandHeaderHeight, w, h - kBrandHeaderHeight - footer, look, WithAlpha(okayuiapp::kBack, 150), rects);
    DrawBrandHeader(dl, x, y, w, page.title, page.productLine, look, rects);
    const float line = UI::GetTextLineHeight() + 4.0f;
    float ty = y + kBrandHeaderHeight + 16.0f;
    const float tw = w - 2 * pad;
    auto text = [&](const std::string& s, UI::Color32 c) {
        for (const std::string& l : Wrap(s, tw)) {
            if (ty > y + h - footer - line) return;
            dl.AddText(UI::Vec2(x + pad, ty), c, l.c_str());
            ty += line;
        }
    };
    text(page.productLine, okayuiapp::kText);
    ty += 6.0f;
    for (const std::string& l : page.lines) text(l, okayuiapp::kDim);
    ty += 8.0f;
    text(page.forEveryone ? "It will be installed for everyone on this computer, in:" : "It will be installed for you only, in:", okayuiapp::kText);
    text(page.folder, look.accent);
    text(page.space, okayuiapp::kDim);
    ty += 10.0f;
    text("By clicking Install you accept the licence.", okayuiapp::kText);
    text("Read the licence", look.accent);
    // The footer: a line, then Install (filled with the accent) and Close, on the right.
    const float fy = y + h - footer;
    dl.AddLine(UI::Vec2(x, fy), UI::Vec2(x + w, fy), okayuiapp::kLine);
    const float bh = 34.0f, by = fy + 12.0f;
    float bx = x + w - pad;
    auto button = [&](const char* label, bool primary) {
        const float bw = std::max(96.0f, UI::CalcTextWidth(label) + 32.0f);
        bx -= bw;
        dl.AddRectFilled(UI::Vec2(bx, by), UI::Vec2(bx + bw, by + bh), primary ? look.accent : okayuiapp::kPanel, 7.0f);
        const float lw = UI::CalcTextWidth(label);
        dl.AddText(UI::Vec2(bx + (bw - lw) * 0.5f, by + (bh - UI::GetTextLineHeight()) * 0.5f), primary ? look.accentText : okayuiapp::kText, label);
        bx -= 10.0f;
    };
    button("Install", true);
    button("Close", false);
    dl.PopClipRect();
}

}  // namespace okayinstall::app
