// Engine C interface, the OkayUI part (okay/CApi/okay.h): a window that OkayUI owns, opened and run frame by frame the way the
// Script Editor and browser programs run theirs (shared/OkayUIFrameLoop.hpp: OpenWindow, FrameLoop), and the handful of
// OkayUI calls a page needs (okay/UI/OkayUI.hpp), with the apps' filled panel (shared/OkayUIAppKit.hpp BeginFilled). Nothing
// is drawn here that OkayUI does not draw itself. Our own code, written from those headers.
#define OKAYUI_HOST_PLATFORM 1
#include "CApiInternal.hpp"

#include "imgui.h"          // OkayUI's Dear ImGui names (okayui/probe), which shared/CoverArt is written in
#include "AppIcon.hpp"       // AppIconRgba / AppLaunchRgba: the app icon (the ringed planet) and the launch screen
#include "ChatEmoji.hpp"     // the launcher's emoji drawings (okay_ui_emoji)
#include "CoverArt.hpp"      // the launcher's game covers and its no-cover art
#include "HierarchyPanelModel.hpp"   // the shared drawn icons (HierDrawIcon)
#include "OkayUIAppKit.hpp"
#include "OkayUIFrameLoop.hpp"
#include "OkayUIPen.hpp"
#include "OkayUI_SoftPainter.hpp"   // SoftPainterLastDrawnRows (OKAY_PERF_DUMP)
#include "okay/Components/UISafeArea.hpp"   // the platform's safe-area insets (fractions of the screen)
#include "okay/Core/ImageWrite.hpp"
#include "okay/Platform/Mobile.hpp"   // okay::mobile::Vibrate (a phone's haptics)
#include "okay/Platform/Painter.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUICompat.hpp"   // BeginChild's flags form (the slim scroll bar)
#include "okay/UI/OkayUIDesign.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;

struct okay_ui {
    okay::platform::Backend* backend = nullptr;
    std::unique_ptr<okay::platform::Window> window;
    std::unique_ptr<okay::platform::Painter> painter;
    std::unique_ptr<okayuihost::platform::FrameLoop> loop;
    struct Cover { okay::ui2d::Tex tex = nullptr; int w = 0, h = 0; };
    std::map<std::string, Cover> covers;   // a game's cover as a texture of this window's painter, loaded once
    struct Picture { okay::ui2d::Tex tex = nullptr; int w = 0, h = 0; unsigned version = 0; };
    std::map<std::string, Picture> pictures;   // okay_ui_image: a caller's pixels as a texture, uploaded when its version changes

    /// The cover of the game whose scene is `scene` (okaycover::LoadCoverTexture, as OkayConsole loads it); an empty Cover when
    /// it has none.
    const Cover& CoverOf(const std::string& scene) {
        auto it = covers.find(scene);
        if (it != covers.end()) return it->second;
        Cover c;
        c.tex = okaycover::LoadCoverTexture(*painter, scene, &c.w, &c.h);
        return covers.emplace(scene, c).first->second;
    }
    std::map<std::string, Cover> images;   // a picture file (a chat photo) as a texture, loaded once
    /// A picture file as a texture (okaycover::LoadImageTexture, at most 1024 pixels on its long side); an empty Cover when it
    /// does not decode.
    const Cover& ImageOf(const std::string& file) {
        auto it = images.find(file);
        if (it != images.end()) return it->second;
        Cover c;
        c.tex = okaycover::LoadImageTexture(*painter, file, &c.w, &c.h, 1024);
        return images.emplace(file, c).first->second;
    }
};

namespace {
okay_ui* g_drawing = nullptr;   // the window whose frame is being drawn (okay_ui_frame), for the calls that need its painter
float g_nextWidth = 0.0f;         // okay_ui_next_width: the next text field's width (0 = the column's)
bool g_safeOverride = false;      // okay_ui_set_safe_area was called: its insets win over the platform's
float g_safe[4] = {0, 0, 0, 0};   // left, top, right, bottom (points)
int g_scrollBars = OKAY_UI_SCROLL_BARS_SLIM;   // okay_ui_set_scroll_bars
bool g_barHidden[16] = {};        // okay_ui_child_begin pushed see-through bar colours for the area at this depth (child_end pops them)
int g_childDepth = 0;
int g_submitFrame = -1;           // the frame a field last reported Return in (okay_ui_input with OKAY_UI_INPUT_SUBMIT)
OkayUI::Color32 Pack(const unsigned char* v) { return OkayUI::RGBA(v[0], v[1], v[2], v[3]); }
ImVec4 AccentV4() {
    const unsigned char* a = OkayUI::Style().accent;
    return ImVec4(a[0] / 255.0f, a[1] / 255.0f, a[2] / 255.0f, 1.0f);
}
}  // namespace

extern "C" {

okay_ui* okay_ui_open(const char* title, int width, int height) {
    return okay::capi::GuardPtr<okay_ui>([&]() -> okay_ui* {
        std::unique_ptr<okay_ui> ui(new okay_ui());
        ui->backend = okay::platform::Default();
        if (!ui->backend || !ui->backend->Init(okay::platform::InitFlags())) {
            Fail(OKAY_ERR, "no window system: " + (ui->backend ? ui->backend->LastError() : std::string("no platform backend")));
            return nullptr;
        }
        // OKAY_UI_SCALE=<pixels per point> (0.25 to 16): a window of `width` x `height` POINTS at that many pixels per point, drawn as
        // a phone at that scale draws it (a preview of the iOS app's 3x frame on a desktop, its screenshots and timings).
        float force = 0.0f;
        if (const char* v = std::getenv("OKAY_UI_SCALE")) { const float f = (float)std::atof(v); if (f >= 0.25f && f <= 16.0f) force = f; }
        okay::platform::WindowDesc wd;
        wd.title = title && *title ? title : "OkaySpace";
        wd.width = width > 0 ? width : 1100;
        wd.height = height > 0 ? height : 700;
        if (force > 0.0f) { wd.width = (int)std::lround(wd.width * force); wd.height = (int)std::lround(wd.height * force); }
        wd.resizable = true;
        std::string err;
        if (!okayuihost::platform::OpenWindow(*ui->backend, wd, ui->window, ui->painter, err)) {
            Fail(OKAY_ERR, err);
            ui->backend->Shutdown();
            return nullptr;
        }
        OkayUI::design::FollowUserFile();   // the person's design (appearance.json), shared with the launcher and the editor
        OkayUI::UseLauncherLook(true);
        ui->loop.reset(new okayuihost::platform::FrameLoop(*ui->backend, *ui->painter));
#ifndef __EMSCRIPTEN__
        // The display scale from the window: a phone's window is in points (iOS) or dp (Android) and its frame in the screen's pixels,
        // so OkayUI lays out in points and draws at the pixels (sharp text and edges, not a stretched picture). 1 on a desktop window.
        // (The browser's page has its own sizes, CSS pixels and devicePixelRatio: not done here yet.)
        ui->loop->GetHost().SetWindow(ui->window.get(), force);
#endif
#if defined(__ANDROID__) || defined(OKAY_PLATFORM_IOS)
        // A phone draws a frame only when something changed (a touch, an animation, a new picture): a screen that sits still costs no
        // drawing and no present, which a full-resolution software frame would otherwise cost the battery 60 times a second.
        ui->loop->GetHost().SetRedrawOnChange(true);
#else
        if (const char* v = std::getenv("OKAY_UI_REDRAW_ON_CHANGE")) ui->loop->GetHost().SetRedrawOnChange(*v == '1');   // to try it on a desktop
#endif
        return ui.release();
    });
}

void okay_ui_close(okay_ui* ui) {
    if (!ui) return;
    try {
        ui->loop.reset();      // the frame loop's OkayUI host uses the painter: it goes first
        for (auto& c : ui->covers) if (c.second.tex && ui->painter) ui->painter->DestroyTexture(c.second.tex);
        for (auto& p : ui->pictures) if (p.second.tex && ui->painter) ui->painter->DestroyTexture(p.second.tex);
        ui->painter.reset();
        ui->window.reset();
        if (ui->backend) ui->backend->Shutdown();
    } catch (...) {}
    delete ui;
}

int okay_ui_frame(okay_ui* ui, okay_ui_draw_fn draw, void* user) {
    return Guard([&] {
        if (!ui || !ui->loop) return Fail(OKAY_ERR_ARGUMENT, "null window");
        okayuihost::platform::FrameLoop& loop = *ui->loop;
        g_drawing = ui;
        // OKAY_UI_DRAG=x,y,dx,dy (a timing aid, with OKAY_PERF_DUMP): a finger put down at (x, y) and moved by (dx, dy) every frame,
        // all in fractions of the window, so a list keeps scrolling or a side menu keeps opening with nobody at the machine (the frame
        // times of a moving screen).
        static const char* drag = std::getenv("OKAY_UI_DRAG");
        static float dragAt[4] = {0, 0, 0, 0};
        static int dragState = drag && std::sscanf(drag, "%f,%f,%f,%f", &dragAt[0], &dragAt[1], &dragAt[2], &dragAt[3]) == 4 ? 1 : 0;
        if (dragState) {
            okay::platform::Event e; e.fingerId = 1; e.fx = dragAt[0]; e.fy = dragAt[1];
            e.type = dragState == 1 ? okay::platform::EventType::FingerDown : okay::platform::EventType::FingerMotion;
            loop.GetHost().Feed(e);
            dragState = 2;
            dragAt[0] = std::min(1.0f, std::max(0.0f, dragAt[0] + dragAt[2])); dragAt[1] = std::min(1.0f, std::max(0.0f, dragAt[1] + dragAt[3]));
        }
        const std::uint64_t t0 = okay::platform::PerfCounter();
        const bool open = loop.Frame([&] {
            okayuiapp::FollowDesignColours();
            if (draw) draw(ui, (float)loop.GetHost().DisplayWidth(), (float)loop.GetHost().DisplayHeight(), user);
        });
        g_drawing = nullptr;
        const double total = (double)(okay::platform::PerfCounter() - t0) * 1000.0 / (double)okay::platform::PerfFrequency();
        okayuihost::platform::Host& host = loop.GetHost();
        if (open && host.LastFrameSkipped()) {
            // Nothing was drawn or presented, so nothing paced this frame: wait one refresh as the present would have (a display link
            // that drives the frames, as on iOS, has a backend whose DelayMs does not sleep).
            const int hz = ui->window ? ui->window->RefreshRateHz() : 0;
            ui->backend->DelayMs((std::uint32_t)(1000 / (hz >= 20 && hz <= 360 ? hz : 60)));
        }
        // OKAY_PERF_DUMP (as the launcher's): every 120 frames (OKAY_PERF_DUMP=<n>: every n), the average milliseconds of a frame's
        // parts and how many were skipped.
        static const char* dumpEnv = std::getenv("OKAY_PERF_DUMP");
        static const bool dump = dumpEnv != nullptr;
        static const int period = dumpEnv && std::atoi(dumpEnv) > 0 ? std::atoi(dumpEnv) : 120;
        if (dump) {
            static double acc[3] = {0, 0, 0}; static int n = 0, drawn = 0; static long rows = 0;
            ++n;
            if (!host.LastFrameSkipped()) { ++drawn; rows += OkayUI::soft::SoftPainterLastDrawnRows(*ui->painter); acc[1] += host.PaintMs(); acc[2] += host.PresentMs(); acc[0] += total - host.PaintMs() - host.PresentMs(); }
            else acc[0] += total;
            if (n == period) {
                std::fprintf(stderr, "[perf] okay_ui %dx%d points at %.2fx: ui %.2f ms/frame, paint %.2f ms and present %.2f ms per drawn frame, %d of %d drawn, %ld pixel rows painted a frame\n",
                             host.DisplayWidth(), host.DisplayHeight(), host.Scale(), acc[0] / n, drawn ? acc[1] / drawn : 0.0, drawn ? acc[2] / drawn : 0.0, drawn, n,
                             drawn ? rows / drawn : 0L);
                acc[0] = acc[1] = acc[2] = 0; n = drawn = 0; rows = 0;
            }
        }
        return open ? 1 : 0;
    });
}

int okay_ui_save_png(okay_ui* ui, const char* path) {
    return Guard([&] {
        if (!ui || !ui->painter || !path) return Fail(OKAY_ERR_ARGUMENT, "null window or path");
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        if (!ui->painter->ReadPixels(rgba, w, h) || w <= 0 || h <= 0) return Fail(OKAY_ERR, "the painter could not read the frame back");
        if (!okay::ImageWrite::WritePNG(path, w, h, 4, rgba.data())) return Fail(OKAY_ERR, std::string("could not write ") + path);
        return (int)OKAY_OK;
    });
}

void okay_ui_set_title(okay_ui* ui, const char* title) {
    if (ui && ui->window && title) ui->window->SetTitle(title);
}

int okay_ui_panel_begin(const char* id, float x, float y, float w, float h, int raised) {
    return okayuiapp::BeginFilled(id ? id : "panel", x, y, w, h, raised ? okayuiapp::kPanel : okayuiapp::kBack, raised != 0) ? 1 : 0;
}
int okay_ui_layer_begin(const char* id, float x, float y, float w, float h, unsigned color) {
    return okayuiapp::BeginFilled(id ? id : "layer", x, y, w, h, color) ? 1 : 0;
}
void okay_ui_panel_end(void) { OkayUI::End(); }
void okay_ui_text(const char* text) { OkayUI::Text(text ? text : ""); }
void okay_ui_text_dim(const char* text) { OkayUI::TextDisabled(text ? text : ""); }
void okay_ui_text_wrapped(const char* text) { OkayUI::TextWrapped(text ? text : ""); }
void okay_ui_heading(const char* text) {
    OkayUI::SetWindowFontScale(1.45f);
    OkayUI::Text(text ? text : "");
    OkayUI::SetWindowFontScale(1.0f);
}
int okay_ui_button(const char* label) { return OkayUI::Button(label ? label : "") ? 1 : 0; }
int okay_ui_selectable(const char* label, int selected) { return OkayUI::Selectable(label ? label : "", selected != 0) ? 1 : 0; }
void okay_ui_same_line(void) { OkayUI::SameLine(); }
void okay_ui_separator(void) { OkayUI::Separator(); }
void okay_ui_spacing(float h) { OkayUI::Spacing(h); }
void okay_ui_push_id(int id) { OkayUI::PushID(id); }
void okay_ui_pop_id(void) { OkayUI::PopID(); }
int okay_ui_child_begin(const char* id, float w, float h) {
    if (!(h > 0.0f)) {   // 0 = the rest of the panel (OkayUI's own 0 is a small default height)
        const float rest = OkayUI::GetContentRegionAvail().y;
        h = rest > 40.0f ? rest : 40.0f;
    }
    // A slim scroll bar (8 points, a 4-point thumb), as phones draw theirs, instead of the desktop's wide one. The phone style
    // draws no bar at rest and a faint thin one only while a finger scrolls or the content glides (the colours are read when the
    // area ends, so they stay pushed until okay_ui_child_end).
    OkayUI::PushStyleVar(OkayUI::StyleVar_ScrollbarSize, 8.0f);
    const bool hide = g_scrollBars == OKAY_UI_SCROLL_BARS_PHONE;
    if (hide) {
        const unsigned char* ink = OkayUI::Style().text;
        const unsigned char a = OkayUI::IsTouchScrolling() ? 90 : 0;
        for (OkayUI::Col c : {OkayUI::Col_ScrollbarGrab, OkayUI::Col_ScrollbarGrabHovered, OkayUI::Col_ScrollbarGrabActive})
            OkayUI::PushStyleColor(c, ink[0], ink[1], ink[2], a);
    }
    if (g_childDepth < 16) g_barHidden[g_childDepth] = hide;
    ++g_childDepth;
    const bool open = OkayUI::BeginChild(id ? id : "child", OkayUI::Vec2(w, h), OkayUI::Child_None, 0);
    OkayUI::PopStyleVar();
    return open ? 1 : 0;
}
void okay_ui_child_end(void) {
    OkayUI::EndChild();
    if (g_childDepth > 0) --g_childDepth;
    if (g_childDepth < 16 && g_barHidden[g_childDepth]) { OkayUI::PopStyleColor(3); g_barHidden[g_childDepth] = false; }
}
void okay_ui_set_scroll_bars(int style) { g_scrollBars = style == OKAY_UI_SCROLL_BARS_PHONE ? OKAY_UI_SCROLL_BARS_PHONE : OKAY_UI_SCROLL_BARS_SLIM; }
int okay_ui_scroll_bars(void) { return g_scrollBars; }

void okay_ui_indent(float w) { OkayUI::Indent(w); }
void okay_ui_unindent(float w) { OkayUI::Unindent(w); }

int okay_ui_button_sized(const char* label, float w, float h) {
    if (w < 0.0f) w = OkayUI::GetContentRegionAvail().x;   // the whole width
    return OkayUI::Button(label ? label : "", OkayUI::Vec2(w, h)) ? 1 : 0;
}

int okay_ui_card(const char* id, const char* title, const char* line, const char* art, float art_h, const char* button) {
    const float pad = 14.0f, gap = 8.0f, buttonH = 48.0f;
    const float W = OkayUI::GetContentRegionAvail().x;
    const OkayUI::Vec2 p = OkayUI::GetCursorScreenPos();
    const float innerW = W - 2.0f * pad;
    const auto& dl = OkayUI::GetWindowDrawList();
    // The card is drawn first, behind its content, at the height its content took last frame (kept per card id); the first
    // frame guesses from what it holds. One frame late at most, and only when a card's content changes height.
    static std::map<std::string, float> heights;
    const std::string key = id ? id : "card";
    auto known = heights.find(key);
    const float guess = 2.0f * pad + ((art && art_h > 0.0f) ? art_h + gap : 0.0f) + 2.0f * OkayUI::GetTextLineHeightWithSpacing() +
                        ((button && *button) ? buttonH + 8.0f : 0.0f);
    const float cardH = known != heights.end() ? known->second : guess;
    dl->AddRectFilled(p, OkayUI::Vec2(p.x + W, p.y + cardH), okayuiapp::kPanel, 12.0f);
    OkayUI::PushID(id ? id : "card");
    float y = p.y + pad;
    if (art && art_h > 0.0f) {
        const ImVec2 a(p.x + pad, y), b(p.x + pad + innerW, y + art_h);
        const okay_ui::Cover* c = g_drawing ? &g_drawing->CoverOf(art) : nullptr;
        if (c && c->tex) okaycover::DrawCoverFill(dl, (ImTextureID)c->tex, c->w, c->h, a, b, 10.0f);
        else okaycover::DrawCoverPlaceholder(dl, title ? title : "", AccentV4(), a, b, 10.0f);
        y += art_h + gap;
    }
    OkayUI::SetCursorScreenPos(OkayUI::Vec2(p.x, y));
    OkayUI::Indent(pad);   // every line of the card's text starts inside it, wrapped lines too
    OkayUI::SetCursorScreenPos(OkayUI::Vec2(p.x + pad, y));   // and the first one (the indent counts from the next line)
    OkayUI::PushTextWrapPos(innerW);
    OkayUI::Text(title ? title : "");
    if (line && *line) OkayUI::TextDisabled(line);
    OkayUI::PopTextWrapPos();
    int clicked = 0;
    if (button && *button) {
        OkayUI::Spacing(4.0f);
        clicked = OkayUI::Button(button, OkayUI::Vec2(innerW, buttonH)) ? 1 : 0;   // a touch target well over 44 px
    }
    OkayUI::Unindent(pad);
    OkayUI::PopID();
    const float bottom = OkayUI::GetCursorScreenPos().y + pad - 4.0f;
    heights[key] = bottom - p.y;
    OkayUI::SetCursorScreenPos(OkayUI::Vec2(p.x, std::max(bottom, p.y + cardH) + 10.0f));   // the next card below, with a gap
    OkayUI::Dummy(0.0f, 0.0f);
    return clicked;
}

int okay_ui_tab_bar(const char* const* labels, int count, int selected) {
    if (!labels || count <= 0) return -1;
    const float W = OkayUI::GetContentRegionAvail().x, H = 56.0f;   // a tab is a large touch target
    const OkayUI::Vec2 p = OkayUI::GetCursorScreenPos();
    const float tw = W / (float)count;
    const auto& dl = OkayUI::GetWindowDrawList();
    int clicked = -1;
    for (int i = 0; i < count; ++i) {
        const char* label = labels[i] ? labels[i] : "";
        const OkayUI::Vec2 a(p.x + tw * i, p.y), b(p.x + tw * (i + 1), p.y + H);
        OkayUI::SetCursorScreenPos(a);
        OkayUI::PushID(i);
        if (OkayUI::InvisibleButton("##tab", tw, H)) clicked = i;
        const bool hot = OkayUI::IsItemHovered();
        OkayUI::PopID();
        if (i == selected) dl->AddRectFilled(OkayUI::Vec2(a.x + 6, a.y + 6), OkayUI::Vec2(b.x - 6, b.y - 6), okayuiapp::kTabOn, 10.0f);
        else if (hot) dl->AddRectFilled(OkayUI::Vec2(a.x + 6, a.y + 6), OkayUI::Vec2(b.x - 6, b.y - 6), okayuiapp::kHover, 10.0f);
        if (i == selected) dl->AddRectFilled(OkayUI::Vec2(a.x + tw * 0.3f, a.y + 2), OkayUI::Vec2(b.x - tw * 0.3f, a.y + 5), okayuiapp::kAccent, 1.5f);
        const OkayUI::Vec2 ts = OkayUI::CalcTextSize(label);
        dl->AddText(OkayUI::Vec2(a.x + (tw - ts.x) * 0.5f, a.y + (H - ts.y) * 0.5f), i == selected ? okayuiapp::kText : okayuiapp::kDim, label);
    }
    OkayUI::SetCursorScreenPos(OkayUI::Vec2(p.x, p.y + H));
    OkayUI::Dummy(0.0f, 0.0f);
    return clicked;
}

void okay_ui_next_width(float w) { g_nextWidth = w > 0.0f ? w : 0.0f; }

int okay_ui_input(const char* label, const char* hint, char* buf, int cap, int flags) {
    if (!buf || cap <= 0) return 0;
    buf[cap - 1] = '\0';
    OkayUI::SetNextItemWidth(g_nextWidth > 0.0f ? g_nextWidth : OkayUI::GetContentRegionAvail().x);
    g_nextWidth = 0.0f;
    unsigned f = (flags & OKAY_UI_INPUT_PASSWORD) ? (unsigned)OkayUI::InputText_Password : 0u;
    if (flags & OKAY_UI_INPUT_EMAIL) f |= (unsigned)OkayUI::InputText_Email;   // the phone's email keyboard (mobile::KeyboardKind::Email)
    // A touch-sized field: 12 points inside on the left and right, about 46 points tall, rounder corners.
    OkayUI::PushStyleVar(OkayUI::StyleVar_FramePadding, OkayUI::Vec2(12.0f, 13.0f));
    OkayUI::PushStyleVar(OkayUI::StyleVar_FrameRounding, 10.0f);
    int result = 0;
    if (flags & OKAY_UI_INPUT_SUBMIT) {   // Return returns true (InputText_EnterReturnsTrue); a change is seen by comparing the text
        const std::string before(buf);
        const bool entered = OkayUI::InputTextWithHint(label ? label : "##input", hint ? hint : "", buf, cap, f | (unsigned)OkayUI::InputText_EnterReturnsTrue);
        // One Return is one submit: when it moved the keyboard on to the next field in the same frame (okay_ui_focus_next_input),
        // that field sees the same key and must not send the form too.
        const int frame = OkayUI::GetFrameCount();
        const bool again = entered && g_submitFrame == frame;
        if (entered) g_submitFrame = frame;
        result = entered && !again ? 2 : (before != buf ? 1 : 0);
    } else {
        result = OkayUI::InputTextWithHint(label ? label : "##input", hint ? hint : "", buf, cap, f) ? 1 : 0;
    }
    OkayUI::PopStyleVar(2);
    return result;
}
void okay_ui_focus_next_input(void) { OkayUI::SetKeyboardFocusHere(); }

int okay_ui_row(const char* label, int selected, float indent, float h) {
    if (indent > 0.0f) OkayUI::Indent(indent);
    const bool pressed = OkayUI::Selectable(label ? label : "", selected != 0, 0u, OkayUI::Vec2(0.0f, h > 0.0f ? h : 0.0f));
    if (indent > 0.0f) OkayUI::Unindent(indent);
    return pressed ? 1 : 0;
}

int okay_ui_checkbox(const char* label, int* value) {
    if (!value) return 0;
    bool v = *value != 0;
    const bool changed = OkayUI::Checkbox(label ? label : "", &v);
    *value = v ? 1 : 0;
    return changed ? 1 : 0;
}

// ---- drawing your own widgets ------------------------------------------------------------------------------------------------

unsigned okay_ui_color(int which) {
    const OkayUI::Theme& t = OkayUI::Style();
    switch (which) {
    case OKAY_UI_COLOR_PAGE: return Pack(t.panel);
    case OKAY_UI_COLOR_SURFACE: return Pack(t.raised);
    case OKAY_UI_COLOR_ELEVATED: return Pack(t.overlay);
    case OKAY_UI_COLOR_SUNKEN: return Pack(t.track);
    case OKAY_UI_COLOR_CONTROL: return Pack(t.bg);
    case OKAY_UI_COLOR_CONTROL_HOVER: return Pack(t.bgHover);
    case OKAY_UI_COLOR_CONTROL_PRESSED: return Pack(t.bgDown);
    case OKAY_UI_COLOR_FIELD: return Pack(t.field);
    case OKAY_UI_COLOR_LINE: return Pack(t.border);
    case OKAY_UI_COLOR_TEXT: return Pack(t.text);
    case OKAY_UI_COLOR_TEXT_DIM: return Pack(t.textDim);
    case OKAY_UI_COLOR_TEXT_FAINT: return Pack(t.textFaint);
    case OKAY_UI_COLOR_ACCENT: return Pack(t.accent);
    case OKAY_UI_COLOR_ACCENT_HOVER: return Pack(t.accentHover);
    case OKAY_UI_COLOR_ON_ACCENT: return Pack(t.onAccent);
    case OKAY_UI_COLOR_SUCCESS: return Pack(t.success);
    case OKAY_UI_COLOR_WARNING: return Pack(t.warning);
    case OKAY_UI_COLOR_DANGER: return Pack(t.danger);
    case OKAY_UI_COLOR_SELECTION: return Pack(t.selection);
    case OKAY_UI_COLOR_INK: return Pack(t.ink);
    default: return 0u;
    }
}

void okay_ui_cursor(float* x, float* y) {
    const OkayUI::Vec2 p = OkayUI::GetCursorScreenPos();
    if (x) *x = p.x;
    if (y) *y = p.y;
}
void okay_ui_set_cursor(float x, float y) { OkayUI::SetCursorScreenPos(OkayUI::Vec2(x, y)); }
void okay_ui_avail(float* w, float* h) {
    const OkayUI::Vec2 a = OkayUI::GetContentRegionAvail();
    if (w) *w = a.x;
    if (h) *h = a.y;
}
void okay_ui_reserve(float w, float h) { OkayUI::Dummy(w > 0.0f ? w : 0.0f, h > 0.0f ? h : 0.0f); }

int okay_ui_hit(const char* id, float x, float y, float w, float h) {
    if (!(w > 0.0f) || !(h > 0.0f)) return 0;
    const OkayUI::Vec2 back = OkayUI::GetCursorScreenPos();
    OkayUI::SetCursorScreenPos(OkayUI::Vec2(x, y));
    int r = OkayUI::InvisibleButton(id && *id ? id : "##hit", w, h) ? OKAY_UI_HIT_PRESSED : 0;
    if (OkayUI::IsItemHovered()) r |= OKAY_UI_HIT_HOVERED;
    if (OkayUI::IsItemActive()) r |= OKAY_UI_HIT_HELD;
    OkayUI::SetCursorScreenPos(back);   // the hit area does not move the layout
    return r;
}

void okay_ui_rect(float x, float y, float w, float h, unsigned color, float radius, float thickness) {
    const auto& dl = OkayUI::GetWindowDrawList();
    if (thickness > 0.0f) dl->AddRect(OkayUI::Vec2(x, y), OkayUI::Vec2(x + w, y + h), color, radius, thickness);
    else dl->AddRectFilled(OkayUI::Vec2(x, y), OkayUI::Vec2(x + w, y + h), color, radius);
}
void okay_ui_gradient(float x, float y, float w, float h, unsigned top, unsigned bottom) {
    OkayUI::GetWindowDrawList()->AddRectFilledMultiColor(OkayUI::Vec2(x, y), OkayUI::Vec2(x + w, y + h), top, top, bottom, bottom);
}
void okay_ui_circle(float cx, float cy, float r, unsigned color, float thickness) {
    const auto& dl = OkayUI::GetWindowDrawList();
    if (thickness > 0.0f) dl->AddCircle(OkayUI::Vec2(cx, cy), r, color, 0, thickness);
    else dl->AddCircleFilled(OkayUI::Vec2(cx, cy), r, color, 0);
}
void okay_ui_line(float x0, float y0, float x1, float y1, unsigned color, float thickness) {
    OkayUI::GetWindowDrawList()->AddLine(OkayUI::Vec2(x0, y0), OkayUI::Vec2(x1, y1), color, thickness > 0.0f ? thickness : 1.0f);
}

void okay_ui_draw_text(float x, float y, const char* text, unsigned color, float size) {
    if (!text || !*text) return;
    const float px = size > 0.0f ? size : OkayUI::GetFontSize();
    OkayUI::GetWindowDrawList()->AddText(OkayUI::GetFont(), px, OkayUI::Vec2(x, y), color, text);
}
void okay_ui_measure(const char* text, float size, float* w, float* h) {
    const float px = size > 0.0f ? size : OkayUI::GetFontSize();
    OkayUI::Vec2 s(0.0f, px);
    if (text && *text) {
        const OkayUI::Font* f = OkayUI::GetFont();
        s = f ? f->CalcTextSizeA(px, 1.0e9f, 0.0f, text) : OkayUI::CalcTextSize(text);
    }
    if (w) *w = s.x;
    if (h) *h = s.y;
}
float okay_ui_font_size(void) { return OkayUI::GetFontSize(); }

void okay_ui_icon(int icon, float cx, float cy, float size, unsigned color) {
    using namespace okaypanels;
    static const int kMap[] = {HierIconHome, HierIconGamepad, HierIconFolder, HierIconPencil, HierIconPerson, HierIconFriends,
        HierIconPlus, HierIconPlay, HierIconGear, HierIconBell, HierIconSearch, HierIconChevronLeft, HierIconChevronRight, HierIconUndo,
        HierIconRedo, HierIconTrash, HierIconSave, HierIconInfo, HierIconSignOut, HierIconDevice, HierIconCheck, HierIconClose,
        HierIconSparkle, HierIconArrowUp, HierIconMesh, HierIconSphere, HierIconCamera, HierIconEmpty, HierIconSprite, HierIconLight,
        HierIconAudio, HierIconText, HierIconRefresh, HierIconMore, HierIconExternal, HierIconChat, HierIconServer, HierIconForum,
        HierIconFlag, HierIconBlock, HierIconMenu, HierIconEye, HierIconEyeOff, HierIconArrowDown, HierIconStar, HierIconPin,
        HierIconLock, HierIconLink, HierIconShare};
    if (icon < 0 || icon >= (int)(sizeof(kMap) / sizeof(kMap[0])) || !(size > 0.0f)) return;
    OkayUIPen pen{OkayUI::GetWindowDrawList()};
    HierDrawIcon(pen, kMap[icon], cx - size * 0.5f, cy - size * 0.5f, size, color);
}

void okay_ui_mark(float cx, float cy, float size) {
    // The app icon (shared/AppIcon.hpp AppIconRgba: the navy tile, the sky-blue planet lit from the top-left, the thin white tilted
    // ring, four faint stars) with the draw list's shapes, so it is sharp at any size: the same 64-unit layout, `size` across.
    const auto& dl = OkayUI::GetWindowDrawList();
    const float s = size / 64.0f, x0 = cx - size * 0.5f, y0 = cy - size * 0.5f;
    auto P = [&](float gx, float gy) { return OkayUI::Vec2(x0 + gx * s, y0 + gy * s); };
    // the tile: two rounded halves and a gradient band between them, navy getting lighter downwards
    const OkayUI::Color32 top = OkayUI::RGBA(20, 28, 48), mid = OkayUI::RGBA(24, 34, 58), bottom = OkayUI::RGBA(29, 41, 69);
    dl->AddRectFilled(P(0, 0), P(64, 32), top, 13.0f * s);
    dl->AddRectFilled(P(0, 32), P(64, 64), bottom, 13.0f * s);
    dl->AddRectFilledMultiColor(P(0, 13), P(64, 51), top, top, bottom, bottom);
    (void)mid;
    static const float stars[][2] = {{19.0f, 12.75f}, {46.0f, 15.25f}, {51.0f, 39.5f}, {14.0f, 44.75f}};
    for (const auto& st : stars) dl->AddCircleFilled(P(st[0], st[1]), std::max(0.6f, 0.35f * s), OkayUI::RGBA(232, 233, 235, 220));
    // the planet: its rim, then discs from the deep blue at its edge to the bright blue at the light, each a little smaller and
    // nearer the light (a radial light in steps)
    const float pcx = 28.6f, pcy = 33.3f, pr = 15.2f, hx = 24.0f, hy = 28.0f;
    dl->AddCircleFilled(P(pcx, pcy), pr * s, OkayUI::RGBA(57, 117, 147), 0);
    const int steps = 14;
    for (int k = 0; k < steps; ++k) {
        const float f = (float)k / (float)(steps - 1);   // 0 = the edge, 1 = the light
        const float r = (pr - 0.45f) * (1.0f - 0.92f * f);
        const float x = pcx + (hx - pcx) * f, y = pcy + (hy - pcy) * f;
        dl->AddCircleFilled(P(x, y), r * s, OkayUI::RGBA((unsigned)(83 + 101 * f), (unsigned)(187 + 50 * f), (unsigned)(228 + 25 * f)), 0);
    }
    // the ring over everything
    const float ca = std::cos(-0.4992f), sa = std::sin(-0.4992f);
    OkayUI::Vec2 pts[65];
    for (int i = 0; i <= 64; ++i) {
        const float a = 3.14159265f * 2.0f * i / 64.0f, u = 24.6f * std::cos(a), v = 8.2f * std::sin(a);
        pts[i] = P(pcx + u * ca - v * sa, pcy + u * sa + v * ca);
    }
    dl->AddPolyline(pts, 65, OkayUI::RGBA(219, 231, 254), false, std::max(1.0f, 0.55f * s));
}

void okay_ui_cover(const char* art, const char* title, float x, float y, float w, float h, float radius) {
    const auto& dl = OkayUI::GetWindowDrawList();
    const ImVec2 a(x, y), b(x + w, y + h);
    const okay_ui::Cover* c = (g_drawing && art && *art) ? &g_drawing->CoverOf(art) : nullptr;
    if (c && c->tex) okaycover::DrawCoverFill(dl, (ImTextureID)c->tex, c->w, c->h, a, b, radius);
    else okaycover::DrawCoverPlaceholder(dl, title ? title : "", AccentV4(), a, b, radius);
}

int okay_ui_image(const char* key, const void* rgba, int width, int height, unsigned version, float x, float y, float w, float h,
                  float radius) {
    if (!g_drawing || !g_drawing->painter || !key || !*key) return 0;
    if (width < 1 || height < 1) {   // a picture file: decoded once, cropped to fill the box
        if (rgba) return 0;
        const okay_ui::Cover& c = g_drawing->ImageOf(key);
        if (!c.tex) return 0;
        okaycover::DrawCoverFill(OkayUI::GetWindowDrawList(), (ImTextureID)c.tex, c.w, c.h, ImVec2(x, y), ImVec2(x + w, y + h), radius);
        return 1;
    }
    okay::platform::Painter& painter = *g_drawing->painter;
    okay_ui::Picture& p = g_drawing->pictures[key];
    if (p.tex && (p.w != width || p.h != height)) { painter.DestroyTexture(p.tex); p.tex = nullptr; }
    if (!rgba && (!p.tex || p.version != version)) return 0;   // no pixels: only a picture already uploaded at this version shows
    if (!p.tex) {
        okay::platform::TextureDesc d;
        d.width = width;
        d.height = height;
        d.scale = okay::platform::ScaleMode::Linear;
        d.streaming = true;   // the Scene view: a new picture whenever the scene or the camera changes
        p.tex = painter.CreateTexture(d, static_cast<const std::uint8_t*>(rgba));
        p.w = width;
        p.h = height;
        p.version = version;
    } else if (p.version != version) {
        painter.UpdateTexture(p.tex, nullptr, rgba, width * 4);
        p.version = version;
    }
    if (!p.tex) return 0;
    if (radius > 0.0f) okaycover::DrawCoverFill(OkayUI::GetWindowDrawList(), (ImTextureID)p.tex, p.w, p.h, ImVec2(x, y), ImVec2(x + w, y + h), radius);
    else OkayUI::GetWindowDrawList()->AddImage((ImTextureID)p.tex, OkayUI::Vec2(x, y), OkayUI::Vec2(x + w, y + h));
    return 1;
}

void okay_ui_gesture_read(okay_ui_gesture* out) {
    if (!out) return;
    const OkayUI::Input& in = OkayUI::GetFrameInput();
    const OkayUI::Pinch p = OkayUI::GetPinch();
    out->fingers = in.touchCount;
    out->pinch = p.active ? 1 : 0;
    out->pinch_delta = p.active ? p.delta : 1.0f;
    out->center_x = p.centerX;
    out->center_y = p.centerY;
    out->double_tap = OkayUI::IsMouseDoubleClicked(0) ? 1 : 0;
    out->wheel = in.wheel;
    out->alt_held = (in.rightDown || in.middleDown) && in.touchCount == 0 ? 1 : 0;
}

void okay_ui_clip_push(float x, float y, float w, float h) {
    OkayUI::GetWindowDrawList()->PushClipRect(OkayUI::Vec2(x, y), OkayUI::Vec2(x + w, y + h), true);
}
void okay_ui_clip_pop(void) { OkayUI::GetWindowDrawList()->PopClipRect(); }

double okay_ui_time(void) { return OkayUI::GetTime(); }

float okay_ui_pixel_scale(void) {
    if (!g_drawing || !g_drawing->loop) return 1.0f;
    const float k = g_drawing->loop->GetHost().Scale();
    return k > 0.0f ? k : 1.0f;
}

int okay_ui_pointer(float* x, float* y) {
    const OkayUI::Vec2 p = OkayUI::GetMousePos();
    if (x) *x = p.x;
    if (y) *y = p.y;
    return OkayUI::IsMouseDown(0) ? 1 : 0;
}

float okay_ui_scroll_y(void) { return OkayUI::GetScrollY(); }
void okay_ui_set_scroll_y(float y) { OkayUI::SetScrollY(y); }
int okay_ui_back_pressed(void) { return OkayUI::IsKeyPressed(OkayUI::KeyId_Escape, false) && !OkayUI::WantsTextInput() ? 1 : 0; }

void okay_ui_set_safe_area(float left, float top, float right, float bottom) {
    g_safe[0] = left > 0.0f ? left : 0.0f; g_safe[1] = top > 0.0f ? top : 0.0f;
    g_safe[2] = right > 0.0f ? right : 0.0f; g_safe[3] = bottom > 0.0f ? bottom : 0.0f;
    g_safeOverride = true;
}
float okay_ui_keyboard_inset(void) { return OkayUI::GetKeyboardInset(); }
void okay_ui_set_keyboard_inset(float bottom) { OkayUI::SetKeyboardInset(bottom > 0.0f ? bottom : 0.0f); }
void okay_ui_touch_pull(float* distance, int* held, int* released) {
    const OkayUI::TouchPull p = OkayUI::GetTouchPull();
    if (distance) *distance = p.distance;
    if (held) *held = p.held ? 1 : 0;
    if (released) *released = p.released ? 1 : 0;
}

void okay_ui_safe_area(float* left, float* top, float* right, float* bottom) {
    float v[4] = {0, 0, 0, 0};
    if (g_safeOverride) {
        for (int i = 0; i < 4; ++i) v[i] = g_safe[i];
    } else {   // OkayUI's own (SetSafeArea), else the platform's fractions (iOS and Android set them) times the display
        const OkayUI::Rect r = OkayUI::GetSafeRect();
        const OkayUI::Vec2 d = OkayUI::GetIO().DisplaySize;
        v[0] = r.x; v[1] = r.y; v[2] = d.x - r.x - r.w; v[3] = d.y - r.y - r.h;
        const okay::UISafeInsetFractions& f = okay::UISafeInsets();
        const float pf[4] = {f.left * d.x, f.top * d.y, f.right * d.x, f.bottom * d.y};
        for (int i = 0; i < 4; ++i) if (!(v[i] > 0.0f)) v[i] = pf[i] > 0.0f ? pf[i] : 0.0f;
    }
    if (left) *left = v[0];
    if (top) *top = v[1];
    if (right) *right = v[2];
    if (bottom) *bottom = v[3];
}

int okay_ui_haptic(int kind) {
    okay::mobile::Vibration v;
    v.pattern = {kind == OKAY_UI_HAPTIC_SUCCESS ? 18 : kind == OKAY_UI_HAPTIC_WARNING ? 30 : 10};
    v.strength = kind == OKAY_UI_HAPTIC_LIGHT ? 0.35f : 0.6f;
    return okay::mobile::Vibrate(v) ? 1 : 0;
}

int okay_ui_image_size(const char* path, int* w, int* h) {
    if (w) *w = 0;
    if (h) *h = 0;
    if (!g_drawing || !path || !*path) return 0;
    const okay_ui::Cover& c = g_drawing->ImageOf(path);
    if (!c.tex) return 0;
    if (w) *w = c.w;
    if (h) *h = c.h;
    return 1;
}

void okay_ui_emoji(const char* key, float cx, float cy, float size) {
    const std::string k = key ? key : "";
    int id = okaychat::kEmojiUnknown;
    static const char* const kNames[] = {"smile", "grin", "sad", "heart", "fire", "star", "laugh", "wow", "cool", "thumbsup"};
    for (int i = 0; i < 10; ++i)
        if (k == kNames[i]) id = i;
    okaychat::DrawEmoji(OkayUI::GetWindowDrawList(), ImVec2(cx, cy), size, id);
}

void okay_ui_copy_text(const char* text) { OkayUI::SetClipboardText(text ? text : ""); }

int okay_ui_open_url(const char* url) { return url && okay::mobile::OpenUrl(url) ? 1 : 0; }

int okay_ui_share_text(const char* text, const char* subject) {
    return okay::mobile::ShareText(text ? text : "", subject ? subject : "") ? 1 : 0;
}

int okay_ui_pick_photo(void) { return okay::mobile::PickPhoto() ? 1 : 0; }

const char* okay_ui_picked_photo(int* ready) {
    static std::string picked;
    std::string p;
    const bool got = okay::mobile::TakePickedPhoto(p);
    if (ready) *ready = got ? 1 : 0;
    picked = got ? p : std::string();
    return picked.c_str();
}

int okay_ui_write_app_icon_png(const char* path, int width, int height, int icon) {
    return Guard([&] {
        if (!path || !*path) return Fail(OKAY_ERR_ARGUMENT, "no path");
        if (icon && width != height) return Fail(OKAY_ERR_ARGUMENT, "an icon is square");
        const std::vector<std::uint8_t> px = icon ? okay::AppIconRgba(width, true) : okay::AppLaunchRgba(width, height);
        if (px.empty()) return Fail(OKAY_ERR_ARGUMENT, "the size must be 1 to 4096 pixels (an icon) or 8192 (a launch screen)");
        if (!okay::ImageWrite::WritePNG(path, width, height, 4, px.data())) return Fail(OKAY_ERR, std::string("could not write ") + path);
        return (int)OKAY_OK;
    });
}

}  // extern "C"
