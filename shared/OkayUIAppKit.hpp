#pragma once
// The pieces the OkayUI apps in a rectangle share (the Script Editor app, shared/ScriptIdeApp; the Visual Script app,
// shared/VisualScriptApp): their dark colour scheme, a dialog box over the app, a bare window filled with a colour, a strip of
// document tabs with close buttons, and a window program's command line ([PATH ...] [--frames N]). One copy for every app
// (rule 19c). Written for this project from the OkayUI interface.
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUIDesign.hpp"   // Packed / PackedMix: the design's colours
#include "ScriptIdeRows.hpp"            // FitDialogBox: a dialog box's place and padding at a UI scale

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace okayuiapp {

namespace UI = OkayUI;

inline UI::Color32 Rgb(int r, int g, int b, int a = 255) { return UI::RGBA((unsigned)r, (unsigned)g, (unsigned)b, (unsigned)a); }
// The apps' chrome colours: the design in force (okay/UI/OkayUIDesign.hpp), taken from OkayUI's theme at the start of every frame
// (FollowDesignColours), so the apps match the launcher and the editor in every design and scheme. The values below are the
// dark scheme they start with.
inline UI::Color32 kBack = Rgb(30, 32, 37), kPanel = Rgb(37, 40, 46), kStrip = Rgb(26, 28, 32), kLine = Rgb(56, 60, 69),
                   kText = Rgb(214, 218, 226), kDim = Rgb(140, 146, 158), kAccent = Rgb(86, 156, 214), kTabOn = Rgb(44, 48, 56),
                   kHover = Rgb(52, 57, 66), kError = Rgb(232, 102, 92), kWarn = Rgb(226, 182, 76), kAdd = Rgb(98, 180, 110);
inline void FollowDesignColours() {
    const UI::Theme& t = UI::Style();
    auto c = [](const unsigned char* v) { return OkayUI::design::Packed(v); };
    auto mix = [](const unsigned char* a, const unsigned char* b, float k) { return OkayUI::design::PackedMix(a, b, k); };
    kBack = c(t.panel); kPanel = c(t.raised); kStrip = c(t.track); kLine = mix(t.panel, t.text, 0.14f);
    kText = c(t.text); kDim = c(t.textDim); kAccent = c(t.accent); kTabOn = c(t.bg); kHover = c(t.bgHover);
    kError = c(t.danger); kWarn = c(t.warning); kAdd = c(t.success);
}

/// A bare OkayUI window over (X, Y, W, H) filled with `fill`, with a line along its top edge when `topLine`. Call UI::End() after,
/// whatever it returns.
inline bool BeginFilled(const std::string& id, float X, float Y, float W, float H, UI::Color32 fill, bool topLine = false) {
    UI::BareNextWindow();
    if (!UI::Begin(id.c_str(), X, Y, W, H)) return false;
    const auto& dl = UI::GetWindowDrawList();
    dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), fill);
    if (topLine) dl->AddLine(UI::Vec2(X, Y), UI::Vec2(X + W, Y), kLine);
    return true;
}

/// A dialog box of about bw x bh over the app's rectangle (X, Y, W, H), which is dimmed; (bx, by) is where its content starts.
/// `scale` is the host's UI scale (the Script Editor in the editor; 1 everywhere else): the box's margins, its padding and its
/// corners follow it (FitDialogBox, shared/ScriptIdeRows.hpp); `bw` and `bh` are already in pixels. Call UI::End() after,
/// whatever it returns.
inline bool BeginDialog(const std::string& id, float X, float Y, float W, float H, float bw, float bh, float& bx, float& by,
                        float scale = 1.0f) {
    if (!BeginFilled(id, X, Y, W, H, Rgb(0, 0, 0, 90))) return false;
    const auto& dl = UI::GetWindowDrawList();
    const okayscriptide::DialogBox b = okayscriptide::FitDialogBox(X, Y, W, H, bw, bh, scale);
    dl->AddRectFilled(UI::Vec2(b.x0, b.y0), UI::Vec2(b.x0 + b.w, b.y0 + b.h), kPanel, b.round);
    dl->AddRect(UI::Vec2(b.x0, b.y0), UI::Vec2(b.x0 + b.w, b.y0 + b.h), kLine, b.round, 1.0f);
    bx = b.x0 + b.padX;
    by = b.y0 + b.padY;
    return true;
}

/// What a click on a tab strip did: the tab clicked (-1 none; also a tab picked in the "N more" list), the tab to close (its x or
/// a middle click; -1 none), the tab right-clicked (its menu; -1 none), and where the strip's tabs end (a host draws a "+" there).
struct TabStripResult { int clicked = -1, close = -1, menu = -1; float endX = 0; };
/// What a host may add to its tab strip: `tips` (one line per tab, shown under the pointer: the file's whole path; an empty one
/// shows nothing), `firstShown` (the host's own number, kept between frames: where the run of drawn tabs starts when they do not
/// all fit), and the host's UI `scale` (1: the standalone programs).
struct TabStripMore { const std::vector<std::string>* tips = nullptr; int* firstShown = nullptr; float scale = 1.0f; };
/// A strip of document tabs in (X, Y, W, h), drawn in the current window: each label (already with its "* " when changed) with
/// a close "x", the `active` one marked. `fit(text, maxW)` cuts a label to a width. Clicks count unless `modal`. `roomRight` is
/// kept free at the right (a host's "+"). Tabs that do not fit whole get narrower (the open one last); when they do not fit even
/// then, the open tab stays in view and an "N more" button at the right lists every tab (okayscriptide::FitTabStrip,
/// shared/ScriptIdeRows.hpp, has the rule; it is the one strip of both apps, rule 19c). No tab is drawn past the strip.
template <class Fit>
TabStripResult DrawTabStrip(float X, float Y, float W, float h, const std::vector<std::string>& labels, int active, bool modal, Fit fit,
                            float roomRight = 4.0f, const TabStripMore& more = TabStripMore()) {
    TabStripResult r;
    const auto& dl = UI::GetWindowDrawList();
    dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + h), kStrip);
    const UI::Vec2 m = UI::GetMousePos();
    const float lh = UI::GetTextLineHeight();
    auto sp = [&](float v) { return okayscriptide::IdePx(v, more.scale); };
    std::vector<float> full;
    for (const std::string& label : labels) full.push_back(std::min(sp(220.0f), UI::CalcTextWidth(label.c_str()) + 40.0f));
    const std::string moreWorst = std::to_string(labels.size()) + " more";
    const float moreW = UI::CalcTextWidth(moreWorst.c_str()) + sp(16.0f);
    const okayscriptide::TabStripFit f = okayscriptide::FitTabStrip(full, sp(96.0f), 2.0f, W - 4.0f - roomRight, moreW, active,
                                                                    more.firstShown ? *more.firstShown : 0);
    if (more.firstShown) *more.firstShown = f.first;
    float x = X + 4;
    for (int n = 0; n < f.count; ++n) {
        const std::size_t i = (std::size_t)(f.first + n);
        const std::string& label = labels[i];
        const float tw = f.width[i];
        const bool on = (int)i == active;
        const bool hover = m.x >= x && m.x < x + tw && m.y >= Y && m.y < Y + h;
        dl->AddRectFilled(UI::Vec2(x, Y + 3), UI::Vec2(x + tw, Y + h), on ? kTabOn : (hover ? kHover : kStrip), 4.0f);
        if (on) dl->AddRectFilled(UI::Vec2(x, Y + h - 2), UI::Vec2(x + tw, Y + h), kAccent);
        dl->AddText(UI::Vec2(x + 10, Y + (h - lh) * 0.5f + 1), on ? kText : kDim, fit(label, tw - 34).c_str());
        const float cx = x + tw - 18;
        const bool overClose = m.x >= cx && m.x < cx + 14 && m.y >= Y + 6 && m.y < Y + h - 4;
        dl->AddText(UI::Vec2(cx + 3, Y + (h - lh) * 0.5f + 1), overClose ? kText : kDim, "x");
        if (hover && !modal && UI::IsMouseClicked(0)) { if (overClose) r.close = (int)i; else r.clicked = (int)i; }
        if (hover && !modal && UI::IsMouseClicked(2)) r.close = (int)i;
        if (hover && !modal && UI::IsMouseClicked(1)) r.menu = (int)i;
        if (hover && !modal) {
            if (overClose) UI::SetTooltip("Close");
            else if (more.tips && i < more.tips->size() && !(*more.tips)[i].empty()) UI::SetTooltip("%s", (*more.tips)[i].c_str());
        }
        x += tw + 2;
    }
    if (f.more) {   // the tabs that are not drawn: a button that lists every tab
        const std::string text = std::to_string(f.hidden) + " more";
        const float bw = UI::CalcTextWidth(text.c_str()) + sp(16.0f);
        const bool hover = m.x >= x && m.x < x + bw && m.y >= Y && m.y < Y + h;
        dl->AddRectFilled(UI::Vec2(x, Y + 3), UI::Vec2(x + bw, Y + h), hover ? kHover : kStrip, 4.0f);
        dl->AddText(UI::Vec2(x + sp(8.0f), Y + (h - lh) * 0.5f + 1), hover ? kText : kDim, text.c_str());
        if (hover && !modal) {
            UI::SetTooltip("%d open tabs do not fit here. Click to list them all.", f.hidden);
            if (UI::IsMouseClicked(0)) UI::OpenPopup("##tabstrip_more");
        }
        x += bw + 2;
    }
    if (UI::BeginPopup("##tabstrip_more")) {
        for (std::size_t i = 0; i < labels.size(); ++i)
            if (UI::Selectable((labels[i] + "##tabstrip_more" + std::to_string(i)).c_str(), (int)i == active) && !modal) r.clicked = (int)i;
        UI::EndPopup();
    }
    r.endX = x;
    return r;
}

/// A window program's command line: words that do not start with '-' are paths, "--frames N" ends the program after N frames
/// (1 .. 1000000; a start-and-quit check). "--help" prints `usage` (with the program's name for %s) and gives false: the
/// program then ends with 0.
inline bool ParseProgramArgs(int argc, char** argv, const char* usage, std::vector<std::string>& paths, int& frames) {
    frames = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { std::printf(usage, argv[0]); return false; }
        if (a == "--frames" && i + 1 < argc) {
            const long n = std::strtol(argv[++i], nullptr, 10);
            frames = n < 1 ? 1 : (n > 1000000 ? 1000000 : (int)n);
        } else if (!a.empty() && a[0] != '-') paths.push_back(a);
    }
    return true;
}

}  // namespace okayuiapp
