// Engine C interface, the OkayUI part (okay/CApi/okay.h): a window that OkayUI owns, opened and run frame by frame the way the
// Script Editor and browser programs run theirs (shared/OkayUIFrameLoop.hpp: OpenWindow, FrameLoop), and the handful of
// OkayUI calls a page needs (okay/UI/OkayUI.hpp), with the apps' filled panel (shared/OkayUIAppKit.hpp BeginFilled). Nothing
// is drawn here that OkayUI does not draw itself. Our own code, written from those headers.
#define OKAYUI_HOST_PLATFORM 1
#include "CApiInternal.hpp"

#include "OkayUIAppKit.hpp"
#include "OkayUIFrameLoop.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Platform/Painter.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUIDesign.hpp"

#include <memory>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;

struct okay_ui {
    okay::platform::Backend* backend = nullptr;
    std::unique_ptr<okay::platform::Window> window;
    std::unique_ptr<okay::platform::Painter> painter;
    std::unique_ptr<okayuihost::platform::FrameLoop> loop;
};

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
        const bool open = loop.Frame([&] {
            okayuiapp::FollowDesignColours();
            if (draw) draw(ui, (float)loop.GetHost().DisplayWidth(), (float)loop.GetHost().DisplayHeight(), user);
        });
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

}  // extern "C"
