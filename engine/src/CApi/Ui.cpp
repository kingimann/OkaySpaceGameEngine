// Engine C interface, the OkayUI part (okay/CApi/okay.h): a window that OkayUI owns, opened and run frame by frame the way the
// Script Editor and browser programs run theirs (shared/OkayUIFrameLoop.hpp: OpenWindow, FrameLoop), and the handful of
// OkayUI calls a page needs (okay/UI/OkayUI.hpp), with the apps' filled panel (shared/OkayUIAppKit.hpp BeginFilled). Nothing
// is drawn here that OkayUI does not draw itself. Our own code, written from those headers.
#define OKAYUI_HOST_PLATFORM 1
#include "CApiInternal.hpp"

#include "imgui.h"          // OkayUI's Dear ImGui names (okayui/probe), which shared/CoverArt is written in
#include "CoverArt.hpp"      // the launcher's game covers and its no-cover art
#include "OkayUIAppKit.hpp"
#include "OkayUIFrameLoop.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Platform/Painter.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUIDesign.hpp"

#include <algorithm>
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

    /// The cover of the game whose scene is `scene` (okaycover::LoadCoverTexture, as OkayConsole loads it); an empty Cover when
    /// it has none.
    const Cover& CoverOf(const std::string& scene) {
        auto it = covers.find(scene);
        if (it != covers.end()) return it->second;
        Cover c;
        c.tex = okaycover::LoadCoverTexture(*painter, scene, &c.w, &c.h);
        return covers.emplace(scene, c).first->second;
    }
};

namespace {
okay_ui* g_drawing = nullptr;   // the window whose frame is being drawn (okay_ui_frame), for the calls that need its painter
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
        okay::platform::WindowDesc wd;
        wd.title = title && *title ? title : "OkaySpace";
        wd.width = width > 0 ? width : 1100;
        wd.height = height > 0 ? height : 700;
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
        return ui.release();
    });
}

void okay_ui_close(okay_ui* ui) {
    if (!ui) return;
    try {
        ui->loop.reset();      // the frame loop's OkayUI host uses the painter: it goes first
        for (auto& c : ui->covers) if (c.second.tex && ui->painter) ui->painter->DestroyTexture(c.second.tex);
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
        const bool open = loop.Frame([&] {
            okayuiapp::FollowDesignColours();
            if (draw) draw(ui, (float)loop.GetHost().DisplayWidth(), (float)loop.GetHost().DisplayHeight(), user);
        });
        g_drawing = nullptr;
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
    return OkayUI::BeginChild(id ? id : "child", w, h, false) ? 1 : 0;
}
void okay_ui_child_end(void) { OkayUI::EndChild(); }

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

int okay_ui_input(const char* label, const char* hint, char* buf, int cap, int flags) {
    if (!buf || cap <= 0) return 0;
    buf[cap - 1] = '\0';
    OkayUI::SetNextItemWidth(OkayUI::GetContentRegionAvail().x);
    const unsigned f = (flags & OKAY_UI_INPUT_PASSWORD) ? (unsigned)OkayUI::InputText_Password : 0u;
    return OkayUI::InputTextWithHint(label ? label : "##input", hint ? hint : "", buf, cap, f) ? 1 : 0;
}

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

}  // extern "C"
