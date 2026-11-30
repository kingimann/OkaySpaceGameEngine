// The device simulator's pictures (DeviceFrameDraw.hpp). Our own vector drawing from the model's numbers; written for
// this engine (moved here from DeviceEmulator.cpp so the headless golden test can draw it), no maker's artwork.
#include "DeviceFrameDraw.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace oked::devframe {

namespace {

ImU32 Col(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
ImVec2 V(dm::Pt p) { return ImVec2(p.x, p.y); }

// The device's own frame as a map from the portrait device (u right, v down, 0..1 across the body) to the view: the
// body turns with the device, so a button on its physical right side ends up on top in landscape left.
struct BodyMap {
    ImVec2 b0, b1;
    dm::Orientation o;
    ImVec2 At(float u, float v) const {
        float x = u, y = v;
        switch (o) {
            case dm::Orientation::LandscapeLeft: x = v; y = 1.0f - u; break;
            case dm::Orientation::LandscapeRight: x = 1.0f - v; y = u; break;
            case dm::Orientation::PortraitUpsideDown: x = 1.0f - u; y = 1.0f - v; break;
            default: break;
        }
        return ImVec2(b0.x + (b1.x - b0.x) * x, b0.y + (b1.y - b0.y) * y);
    }
    void Rect(ImDrawList* dl, float u0, float v0, float u1, float v1, ImU32 c, float r) const {
        const ImVec2 a = At(u0, v0), b = At(u1, v1);
        dl->AddRectFilled(ImVec2(std::min(a.x, b.x), std::min(a.y, b.y)), ImVec2(std::max(a.x, b.x), std::max(a.y, b.y)), c, r);
    }
};

void LeftText(ImDrawList* dl, float size, ImVec2 leftMid, ImU32 c, const char* text) {
    ImFont* f = ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(size, 1e9f, 0.0f, text);
    dl->AddText(f, size, ImVec2(leftMid.x, leftMid.y - ts.y * 0.5f), c, text);
}
float TextWidth(float size, const char* text) { return ImGui::GetFont()->CalcTextSizeA(size, 1e9f, 0.0f, text).x; }

}  // namespace

ImU32 BodyColour(const dm::DeviceSpec& d) { return d.platform == dm::Platform::Ios ? Col(52, 52, 56) : Col(26, 27, 31); }

void Bezels(const dm::DeviceSpec& d, dm::Orientation o, float shortSide, float& l, float& t, float& r, float& b, float cornerRadius) {
    // The body's corner shares the screen corner's centre with a radius one bezel larger; the screen's square corner is
    // cornerRadius * (sqrt 2 - 1) out from the arc, so a bezel at least that wide keeps it inside the body.
    const float bezel = std::max({6.0f, shortSide * (d.form == dm::Form::Tablet ? 0.045f : 0.035f), cornerRadius * 0.415f + 1.0f});
    l = t = r = b = bezel;
    if (d.cutout == dm::Cutout::HomeButton) {
        const float big = shortSide * (d.form == dm::Form::Tablet ? 0.09f : 0.20f);
        if (dm::IsLandscape(o)) l = r = big; else t = b = big;
    }
}

void CentredText(ImDrawList* dl, float size, ImVec2 centre, ImU32 c, const char* text) {
    ImFont* f = ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(size, 1e9f, 0.0f, text);
    dl->AddText(f, size, ImVec2(centre.x - ts.x * 0.5f, centre.y - ts.y * 0.5f), c, text);
}

namespace {
// Centred text made smaller to fit `maxWidth`; not drawn when it would be too small to read.
void FitText(ImDrawList* dl, float size, float maxWidth, ImVec2 centre, ImU32 c, const char* text) {
    const float w = TextWidth(size, text);
    if (w > maxWidth && w > 0.0f) size *= maxWidth / w;
    if (size < 7.0f || TextWidth(size, text) > maxWidth * 1.05f) return;
    CentredText(dl, size, centre, c, text);
}
}  // namespace

void DrawBody(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p) {
    const ImVec2 sp(p.screen.x, p.screen.y), se(p.screen.Right(), p.screen.Bottom());
    const float shortSide = std::min(se.x - sp.x, se.y - sp.y);
    float bl, bt, br, bb;
    Bezels(d, o, shortSide, bl, bt, br, bb, dm::CornerPx(d) * p.scale);
    const ImVec2 b0(sp.x - bl, sp.y - bt), b1(se.x + br, se.y + bb);
    const float bodyR = dm::CornerPx(d) * p.scale + std::min(bl, bt);
    const bool ios = d.platform == dm::Platform::Ios;
    const ImU32 body = BodyColour(d), rim = ios ? Col(150, 150, 158) : Col(84, 88, 100);
    dl->AddRectFilled(ImVec2(b0.x + 3, b0.y + 6), ImVec2(b1.x + 3, b1.y + 6), Col(0, 0, 0, 90), bodyR + 4);   // shadow
    dl->AddRectFilled(b0, b1, body, bodyR + 2);
    dl->AddRect(b0, b1, rim, bodyR + 2, 0, 2.0f);
    // The side buttons, on the device's own sides (they turn with it): volume on the left and power on the right for an
    // iOS-style phone; volume and power both on the right for an Android-style phone; tablets: on the top edge.
    const BodyMap m{ImVec2(b0.x - 3, b0.y - 3), ImVec2(b1.x + 3, b1.y + 3), o};
    const ImU32 btn = Col(70, 73, 82);
    const float eu = dm::IsLandscape(o) ? 3.0f / (b1.y - b0.y + 6.0f) : 3.0f / (b1.x - b0.x + 6.0f);
    const float ev = dm::IsLandscape(o) ? 3.0f / (b1.x - b0.x + 6.0f) : 3.0f / (b1.y - b0.y + 6.0f);
    if (d.form == dm::Form::Tablet) {
        m.Rect(dl, 0.70f, 0.0f, 0.82f, ev, btn, 1.5f);
        m.Rect(dl, 1.0f - eu, 0.10f, 1.0f, 0.16f, btn, 1.5f);
        m.Rect(dl, 1.0f - eu, 0.17f, 1.0f, 0.23f, btn, 1.5f);
    } else if (ios) {
        m.Rect(dl, 0.0f, 0.18f, eu, 0.22f, btn, 1.5f);
        m.Rect(dl, 0.0f, 0.26f, eu, 0.33f, btn, 1.5f);
        m.Rect(dl, 0.0f, 0.35f, eu, 0.42f, btn, 1.5f);
        m.Rect(dl, 1.0f - eu, 0.28f, 1.0f, 0.38f, btn, 1.5f);
    } else {
        m.Rect(dl, 1.0f - eu, 0.22f, 1.0f, 0.34f, btn, 1.5f);
        m.Rect(dl, 1.0f - eu, 0.38f, 1.0f, 0.44f, btn, 1.5f);
    }
    if (d.cutout == dm::Cutout::HomeButton) {   // the round home button in the chin, and the earpiece in the forehead
        const ImVec2 hb = dm::IsLandscape(o) ? (o == dm::Orientation::LandscapeLeft ? ImVec2(se.x + br * 0.5f, (sp.y + se.y) * 0.5f)
                                                                                       : ImVec2(sp.x - bl * 0.5f, (sp.y + se.y) * 0.5f))
                                             : (o == dm::Orientation::PortraitUpsideDown ? ImVec2((sp.x + se.x) * 0.5f, sp.y - bt * 0.5f)
                                                                                           : ImVec2((sp.x + se.x) * 0.5f, se.y + bb * 0.5f));
        const float r = shortSide * (d.form == dm::Form::Tablet ? 0.03f : 0.075f);
        dl->AddCircle(hb, r, Col(90, 94, 104), 40, 2.0f);
        const ImVec2 ear(2.0f * ((sp.x + se.x) * 0.5f) - hb.x, 2.0f * ((sp.y + se.y) * 0.5f) - hb.y);
        const bool land = dm::IsLandscape(o);
        const float L = shortSide * 0.16f, W = std::max(2.0f, shortSide * 0.012f);
        dl->AddRectFilled(land ? ImVec2(ear.x - W, ear.y - L * 0.5f) : ImVec2(ear.x - L * 0.5f, ear.y - W),
                          land ? ImVec2(ear.x + W, ear.y + L * 0.5f) : ImVec2(ear.x + L * 0.5f, ear.y + W), Col(60, 62, 70), W);
    }
}

void DrawStatusBar(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look) {
    const float hPx = dm::StatusBarPx(d, o);
    if (hPx <= 0.0f) return;
    const float hs = hPx * p.scale;
    if (hs < 6.0f) return;
    const dm::Box& s = p.screen;
    const ImU32 fg = look.dark ? Col(245, 246, 250) : Col(18, 18, 22);
    const bool ios = d.platform == dm::Platform::Ios;
    const float barH = std::min(hs, 44.0f * d.scale * p.scale);   // the content row (iOS puts it in the ears' middle)
    const float cy = s.y + (ios ? hs * 0.55f : hs * 0.5f);
    const float txt = std::max(8.0f, barH * (ios ? 0.36f : 0.42f));
    const std::string clock = dm::StatusClock(look.hour, look.minute, d.platform);
    // The ears: left of the camera and right of it (the whole width when there is none in this orientation).
    float earL0 = s.x, earL1 = s.x + s.w * 0.5f, earR0 = s.x + s.w * 0.5f, earR1 = s.Right();
    const dm::CutoutShape cut = dm::CutoutPx(d, o);
    if (o == dm::Orientation::Portrait && cut.box.w > 0) {
        earL1 = s.x + cut.box.x * p.scale;
        earR0 = s.x + cut.box.Right() * p.scale;
    }
    const float corner = dm::CornerPx(d) * p.scale * 0.6f;
    earL0 += std::max(corner, s.w * 0.04f); earR1 -= std::max(corner, s.w * 0.04f);
    if (ios) CentredText(dl, txt, ImVec2((earL0 + earL1) * 0.5f, cy), fg, clock.c_str());
    else LeftText(dl, txt, ImVec2(earL0, cy), fg, clock.c_str());
    if (look.location) {   // a small arrow after the clock
        const float ax = ios ? (earL0 + earL1) * 0.5f + TextWidth(txt, clock.c_str()) * 0.5f + txt * 0.45f
                             : earL0 + TextWidth(txt, clock.c_str()) + txt * 0.5f;
        const float a = txt * 0.32f;
        dl->AddTriangleFilled(ImVec2(ax - a, cy), ImVec2(ax + a, cy - a), ImVec2(ax, cy + a), fg);
    }
    // Right ear, right to left: battery, connection.
    const float bh = txt * 0.62f, bw = bh * 2.1f;
    float x = ios ? (earR0 + earR1) * 0.5f + bw * 1.2f : earR1;
    const int level = std::clamp(look.battery, 0, 100);
    if (!ios) {   // Android writes the percentage beside the battery
        char pct[8];
        std::snprintf(pct, sizeof pct, "%d", level);
        x -= TextWidth(txt * 0.85f, pct);
        LeftText(dl, txt * 0.85f, ImVec2(x, cy), fg, pct);
        x -= 4.0f;
    }
    const ImVec2 b0(x - bw, cy - bh * 0.5f), b1(x, cy + bh * 0.5f);
    dl->AddRect(b0, b1, fg, bh * 0.25f, 0, std::max(1.0f, bh * 0.09f));
    dl->AddRectFilled(ImVec2(b1.x + 1.0f, cy - bh * 0.2f), ImVec2(b1.x + 1.0f + bh * 0.12f, cy + bh * 0.2f), fg, 1.0f);
    const float in = std::max(1.5f, bh * 0.16f);
    const ImU32 fill = look.charging ? Col(60, 200, 90) : level <= 20 ? Col(235, 70, 60) : fg;
    dl->AddRectFilled(ImVec2(b0.x + in, b0.y + in), ImVec2(b0.x + in + (bw - 2 * in) * (float)level / 100.0f, b1.y - in), fill, bh * 0.12f);
    if (look.charging) {   // a bolt over the battery
        const ImVec2 c((b0.x + b1.x) * 0.5f, cy);
        const float k = bh * 0.42f;
        dl->AddTriangleFilled(ImVec2(c.x + k * 0.3f, c.y - k), ImVec2(c.x - k * 0.5f, c.y + k * 0.15f), ImVec2(c.x + k * 0.05f, c.y + k * 0.15f), look.dark ? Col(20, 20, 24) : Col(255, 255, 255));
        dl->AddTriangleFilled(ImVec2(c.x - k * 0.3f, c.y + k), ImVec2(c.x + k * 0.5f, c.y - k * 0.15f), ImVec2(c.x - k * 0.05f, c.y - k * 0.15f), look.dark ? Col(20, 20, 24) : Col(255, 255, 255));
    }
    float sx = b0.x - bh * 0.9f;
    const ImU32 dim = (fg & 0x00FFFFFFu) | 0x50000000u;
    if (look.network == dm::Network::Wifi || look.network == dm::Network::Online) {   // a fan of three arcs
        const ImVec2 c(sx - bh * 0.7f, cy + bh * 0.5f);
        for (int i = 1; i <= 3; ++i) {
            dl->PathClear();
            dl->PathArcTo(c, bh * 0.36f * (float)i, -3.14159265f * 0.75f, -3.14159265f * 0.25f, 10);
            dl->PathStroke(fg, false, std::max(1.0f, bh * 0.14f));
        }
        dl->AddCircleFilled(c, std::max(1.0f, bh * 0.1f), fg, 8);
        sx -= bh * 1.6f;
    }
    // Signal: four bars, rising (Slow 3G: two lit; LTE: four lit and the letters; offline: none, and a cross).
    const float barW = bh * 0.22f;
    for (int i = 3; i >= 0; --i) {
        const float bhI = bh * (0.35f + 0.22f * (float)i);
        const bool on = look.network != dm::Network::Offline && (look.network != dm::Network::Slow3G || i < 2);
        dl->AddRectFilled(ImVec2(sx - barW, cy + bh * 0.5f - bhI), ImVec2(sx, cy + bh * 0.5f), on ? fg : dim, 1.0f);
        sx -= barW * 1.6f;
    }
    if (look.network == dm::Network::Lte || look.network == dm::Network::Slow3G) {
        const char* tag = look.network == dm::Network::Lte ? "LTE" : "3G";
        const float tw = TextWidth(txt * 0.7f, tag);
        LeftText(dl, txt * 0.7f, ImVec2(sx - tw - 2.0f, cy), fg, tag);
    }
    if (look.network == dm::Network::Offline) CentredText(dl, txt * 0.7f, ImVec2(sx - txt * 0.5f, cy), fg, "x");
}

ImVec2 DrawNavigation(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look) {
    const float hPx = dm::HomeBarPx(d, o);
    if (hPx <= 0.0f || d.nav == dm::Nav::HomeButton) return ImVec2(-1.0f, -1.0f);
    const dm::Box& s = p.screen;
    const float h = hPx * p.scale, y0 = s.Bottom() - h, cy = y0 + h * 0.5f;
    if (d.nav == dm::Nav::Gesture) {
        const float L = std::min(s.w, s.h) * 0.36f * (dm::IsLandscape(o) ? 0.8f : 1.0f), W = std::max(3.0f, h * 0.16f);
        dl->AddRectFilled(ImVec2(s.x + s.w * 0.5f - L * 0.5f, cy - W * 0.5f), ImVec2(s.x + s.w * 0.5f + L * 0.5f, cy + W * 0.5f),
                          look.dark ? Col(240, 240, 245, 200) : Col(20, 20, 24, 200), W * 0.5f);
        return ImVec2(-1.0f, -1.0f);
    }
    dl->AddRectFilled(ImVec2(s.x, y0), ImVec2(s.Right(), s.Bottom()), look.dark ? Col(0, 0, 0, 255) : Col(244, 244, 248, 255));
    const ImU32 ic = look.dark ? Col(230, 230, 236) : Col(40, 40, 46);
    const float r = h * 0.2f;
    const ImVec2 back(s.x + s.w * 0.25f, cy), home(s.x + s.w * 0.5f, cy), rec(s.x + s.w * 0.75f, cy);
    dl->AddTriangle(ImVec2(back.x - r, back.y), ImVec2(back.x + r * 0.8f, back.y - r), ImVec2(back.x + r * 0.8f, back.y + r), ic, 1.6f);
    dl->AddCircle(home, r, ic, 24, 1.6f);
    dl->AddRect(ImVec2(rec.x - r * 0.85f, rec.y - r * 0.85f), ImVec2(rec.x + r * 0.85f, rec.y + r * 0.85f), ic, 2.0f, 0, 1.6f);
    return back;
}

void DrawSafeAreaTint(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p) {
    const ImVec2 sp(p.screen.x, p.screen.y), se(p.screen.Right(), p.screen.Bottom());
    const float sc = p.scale;
    const dm::Insets ins = dm::SafeInsetsPx(d, o);
    const ImU32 tint = Col(255, 80, 80, 40), line = Col(255, 110, 110, 150);
    const float l = ins.left * sc, t = ins.top * sc, r = ins.right * sc, b = ins.bottom * sc;
    if (t > 0) { dl->AddRectFilled(sp, ImVec2(se.x, sp.y + t), tint); dl->AddLine(ImVec2(sp.x, sp.y + t), ImVec2(se.x, sp.y + t), line); }
    if (b > 0) { dl->AddRectFilled(ImVec2(sp.x, se.y - b), se, tint); dl->AddLine(ImVec2(sp.x, se.y - b), ImVec2(se.x, se.y - b), line); }
    if (l > 0) { dl->AddRectFilled(ImVec2(sp.x, sp.y + t), ImVec2(sp.x + l, se.y - b), tint); dl->AddLine(ImVec2(sp.x + l, sp.y), ImVec2(sp.x + l, se.y), line); }
    if (r > 0) { dl->AddRectFilled(ImVec2(se.x - r, sp.y + t), ImVec2(se.x, se.y - b), tint); dl->AddLine(ImVec2(se.x - r, sp.y), ImVec2(se.x - r, se.y), line); }
}

void DrawOverlay(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look) {
    const ImVec2 sp(p.screen.x, p.screen.y), se(p.screen.Right(), p.screen.Bottom());
    const float sc = p.scale;
    if (look.safeArea) DrawSafeAreaTint(dl, d, o, p);
    if (look.statusBar) DrawStatusBar(dl, d, o, p, look);
    DrawNavigation(dl, d, o, p, look);
    // The rounded screen corners: a thick rounded outline in the body's colour over the square corners.
    const ImU32 body = BodyColour(d);
    const float rad = dm::CornerPx(d) * sc;
    if (rad > 1.0f) {   // each corner: the square corner and the quarter circle as one shape, so the straight edges stay uncovered
        const float r = std::min(rad, std::min(se.x - sp.x, se.y - sp.y) * 0.5f);
        const ImVec2 corners[4] = {sp, ImVec2(se.x, sp.y), se, ImVec2(sp.x, se.y)};
        const ImVec2 centres[4] = {ImVec2(sp.x + r, sp.y + r), ImVec2(se.x - r, sp.y + r), ImVec2(se.x - r, se.y - r), ImVec2(sp.x + r, se.y - r)};
        const float kPi = 3.14159265f;
        const float start[4] = {kPi, 1.5f * kPi, 0.0f, 0.5f * kPi};
        constexpr int n = 12;
        for (int k = 0; k < 4; ++k) {
            ImVec2 pts[n + 2];
            pts[0] = corners[k];
            for (int i = 0; i <= n; ++i) {
                const float a = start[k] + 0.5f * kPi * (float)i / (float)n;
                pts[i + 1] = ImVec2(centres[k].x + std::cos(a) * r, centres[k].y + std::sin(a) * r);
            }
            dl->AddConcavePolyFilled(pts, n + 2, body);
        }
    }
    // The camera cut-out.
    const dm::CutoutShape c = dm::CutoutPx(d, o);
    if (c.box.w > 0.0f) {
        const ImVec2 c0 = V(dm::DeviceToView(p, dm::Pt{c.box.x, c.box.y})), c1 = V(dm::DeviceToView(p, dm::Pt{c.box.Right(), c.box.Bottom()}));
        const float cr = c.radius * sc;
        if (c.kind == dm::Cutout::Notch) {   // hangs from the edge, its outer corners square
            const ImDrawFlags fl = o == dm::Orientation::Portrait ? ImDrawFlags_RoundCornersBottom
                                 : o == dm::Orientation::PortraitUpsideDown ? ImDrawFlags_RoundCornersTop
                                 : o == dm::Orientation::LandscapeLeft ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft;
            ImVec2 a = c0, b = c1;
            if (o == dm::Orientation::Portrait) a.y -= 1; else if (o == dm::Orientation::PortraitUpsideDown) b.y += 1;
            else if (o == dm::Orientation::LandscapeLeft) a.x -= 1; else b.x += 1;
            dl->AddRectFilled(a, b, body, cr, fl);
        } else if (c.kind == dm::Cutout::PunchHole) {
            dl->AddCircleFilled(ImVec2((c0.x + c1.x) * 0.5f, (c0.y + c1.y) * 0.5f), cr, Col(0, 0, 0), 24);
            dl->AddCircle(ImVec2((c0.x + c1.x) * 0.5f, (c0.y + c1.y) * 0.5f), cr * 0.45f, Col(30, 34, 52), 16, 1.0f);
        } else {
            dl->AddRectFilled(c0, c1, Col(0, 0, 0), cr);
        }
    }
}

void CallButtons(const dm::Placement& p, ImVec2& decline, ImVec2& accept, float& radius) {
    const dm::Box& s = p.screen;
    radius = std::max(10.0f, std::min(s.w, s.h) * 0.09f);
    const float y = s.y + s.h * 0.80f;
    decline = ImVec2(s.x + s.w * 0.27f, y);
    accept = ImVec2(s.x + s.w * 0.73f, y);
}

void DrawAppScreen(ImDrawList* dl, const dm::DeviceSpec& d, const dm::Placement& p, dm::AppState st, const Look& look) {
    if (st == dm::AppState::Running) return;
    const dm::Box& s = p.screen;
    dl->PushClipRect(ImVec2(std::floor(s.x), std::floor(s.y)), ImVec2(std::ceil(s.Right()) + 1.0f, std::ceil(s.Bottom()) + 1.0f), true);
    const ImVec2 s0(std::floor(s.x), std::floor(s.y)), s1(std::ceil(s.Right()) + 1.0f, std::ceil(s.Bottom()) + 1.0f);   // cover the game's edge pixels too
    struct PopClip { ImDrawList* d; ~PopClip() { d->PopClipRect(); } } popClip{dl};
    const float u = std::min(s.w, s.h);
    char clock[16];
    std::snprintf(clock, sizeof clock, "%d:%02d", look.hour, look.minute);
    if (st == dm::AppState::Locked) {   // the screen is off: black, with the time faintly (an always-on display)
        dl->AddRectFilled(s0, s1, Col(0, 0, 0));
        FitText(dl, std::max(10.0f, u * 0.16f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.22f), Col(120, 124, 136), clock);
        FitText(dl, std::max(8.0f, u * 0.045f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.90f), Col(90, 94, 104), "Press Lock to wake");
        return;
    }
    if (st == dm::AppState::Background) {   // a home screen of plain tiles: a gradient wallpaper and a grid
        dl->AddRectFilledMultiColor(s0, s1, look.dark ? Col(24, 30, 54) : Col(92, 132, 220), look.dark ? Col(40, 26, 60) : Col(150, 110, 210),
                                    look.dark ? Col(16, 18, 30) : Col(70, 90, 160), look.dark ? Col(12, 20, 40) : Col(60, 120, 190));
        const int cols = s.w > s.h ? 6 : 4;
        const float cell = s.w / (float)cols, tile = cell * 0.62f;
        const float top = s.y + std::max(dm::StatusBarPx(d, dm::Orientation::Portrait) * p.scale, s.h * 0.05f) + cell * 0.3f;
        static const ImU32 kTiles[] = {IM_COL32(240, 90, 80, 255), IM_COL32(250, 180, 60, 255), IM_COL32(90, 200, 120, 255), IM_COL32(70, 150, 240, 255),
                                       IM_COL32(170, 110, 230, 255), IM_COL32(60, 190, 200, 255), IM_COL32(230, 230, 236, 255), IM_COL32(120, 124, 136, 255)};
        int n = 0;
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < cols; ++col, ++n) {
                const float cx = s.x + cell * ((float)col + 0.5f), cy = top + cell * ((float)row + 0.5f);
                if (cy + tile * 0.5f > s.Bottom() - cell * 1.2f) continue;
                const ImVec2 t0(cx - tile * 0.5f, cy - tile * 0.5f), t1(cx + tile * 0.5f, cy + tile * 0.5f);
                dl->AddRectFilled(t0, t1, kTiles[n % 8], tile * 0.24f);
                if (n == 0) {   // the game: its tile ringed
                    dl->AddRect(ImVec2(t0.x - 2, t0.y - 2), ImVec2(t1.x + 2, t1.y + 2), Col(255, 255, 255), tile * 0.26f, 0, 2.0f);
                    FitText(dl, std::max(7.0f, tile * 0.22f), s.w * 0.9f, ImVec2(cx, t1.y + tile * 0.22f), Col(255, 255, 255), "Game");
                }
            }
        FitText(dl, std::max(8.0f, u * 0.045f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, s.Bottom() - cell * 0.6f), Col(255, 255, 255, 220),
                    "Press Home to return");
        return;
    }
    // An incoming call over a dark screen.
    dl->AddRectFilledMultiColor(s0, s1, Col(30, 34, 44), Col(30, 34, 44), Col(10, 12, 16), Col(10, 12, 16));
    FitText(dl, std::max(8.0f, u * 0.05f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.16f), Col(170, 176, 190), "Incoming call");
    FitText(dl, std::max(10.0f, u * 0.09f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.24f), Col(245, 246, 250), "Test Caller");
    dl->AddCircleFilled(ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.42f), u * 0.14f, Col(80, 86, 100), 40);   // a plain avatar
    dl->AddCircleFilled(ImVec2(s.x + s.w * 0.5f, s.y + s.h * 0.40f), u * 0.05f, Col(150, 156, 170), 24);
    dl->AddRectFilled(ImVec2(s.x + s.w * 0.5f - u * 0.08f, s.y + s.h * 0.44f), ImVec2(s.x + s.w * 0.5f + u * 0.08f, s.y + s.h * 0.48f), Col(150, 156, 170), u * 0.04f);
    ImVec2 dec, acc; float r = 0.0f;
    CallButtons(p, dec, acc, r);
    dl->AddCircleFilled(dec, r, Col(230, 60, 55), 32);
    dl->AddCircleFilled(acc, r, Col(60, 200, 90), 32);
    FitText(dl, std::max(8.0f, r * 0.45f), s.w * 0.4f, ImVec2(dec.x, dec.y + r * 1.4f), Col(255, 255, 255), "Decline");
    FitText(dl, std::max(8.0f, r * 0.45f), s.w * 0.4f, ImVec2(acc.x, acc.y + r * 1.4f), Col(255, 255, 255), "Accept");
    FitText(dl, std::max(7.0f, u * 0.04f), s.w * 0.9f, ImVec2(s.x + s.w * 0.5f, dec.y + r * 2.6f), Col(170, 176, 190), "The game is paused");
}

void DrawVolumePopup(ImDrawList* dl, const dm::Placement& p, int level, int steps, float alpha) {
    if (alpha <= 0.0f || steps <= 0) return;
    const dm::Box& s = p.screen;
    const float u = std::min(s.w, s.h);
    const float w = std::max(8.0f, u * 0.05f), h = std::max(40.0f, s.h * 0.28f);
    const ImVec2 b0(s.x + u * 0.05f, s.y + s.h * 0.5f - h * 0.5f), b1(b0.x + w, b0.y + h);
    const int a = (int)(std::clamp(alpha, 0.0f, 1.0f) * 230.0f);
    dl->AddRectFilled(b0, b1, IM_COL32(40, 40, 46, a), w * 0.5f);
    const float k = std::clamp((float)level / (float)steps, 0.0f, 1.0f);
    if (k > 0.0f) dl->AddRectFilled(ImVec2(b0.x, b1.y - h * k), b1, IM_COL32(245, 246, 250, a), w * 0.5f);
}

} // namespace oked::devframe
