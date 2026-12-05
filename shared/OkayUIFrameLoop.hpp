#pragma once
// The frame loop of an OkayUI window that OkayUI owns outright (the browser, Script Editor and Visual Script programs): events come from an
// okay::platform::Backend, the frame goes out through an okay::platform::Painter. Own code, written from what a frame has to
// do (docs/ui/own_ui_toolkit.md 6.23, step 1). Needs OKAYUI_HOST_PLATFORM like the host it builds on. No <mutex>/<thread> (Windows build rule).
//
//     okayuihost::platform::FrameLoop loop(*backend, *painter);
//     while (loop.Frame([&] { ...OkayUI calls... })) {}
//
// One Frame(): drain the backend's events into the host (at most 4096 per frame, so a flood cannot starve the frame), stop when a quit was asked for,
// begin the frame with the backend clock as OkayUI's time, run the UI function, tell the backend whether a text field wants the keyboard (and where its
// caret is, for the input method) and open or close a phone's on-screen keyboard with it (okay::mobile::ShowKeyboard / HideKeyboard), give OkayUI
// the keyboard's height (UICanvas::KeyboardHeight) as its keyboard inset, then finish, draw and present.
// RunProgram (at the end) is a whole program around one such window: the browser program and the Script Editor program use it.
#ifdef OKAYUI_HOST_PLATFORM
#include "AppIcon.hpp"         // okay::SetAppIcon: the window icon of every OkaySpace program
#include "OkayUIHost.hpp"
#include "OwnPainter.hpp"
#include "okay/Components/UIAnchor.hpp"   // UICanvas::KeyboardHeight: the on-screen keyboard's height
#include "okay/Platform/Mobile.hpp"        // ShowKeyboard / HideKeyboard: a phone's on-screen keyboard
#include "okay/Platform/Platform.hpp"

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

namespace okayuihost {
namespace platform {

/// The window and painter of a window that OkayUI owns (the browser program and the other OkayUI programs). False with `error` (and
/// nothing kept) when the backend cannot make either.
inline bool OpenWindow(okay::platform::Backend& backend, const okay::platform::WindowDesc& desc, std::unique_ptr<okay::platform::Window>& window,
                       std::unique_ptr<okay::platform::Painter>& painter, std::string& error) {
    // A GL pixel format for the OpenGL painter (OwnPainter.hpp), and a plain window for the software painter when GL cannot be had.
    okay::platform::WindowDesc d = desc;
    d.opengl = okay::pb::OwnWindowsWantGL(&backend);
    window = backend.MakeWindow(d);
    if (!window && d.opengl) { d.opengl = false; window = backend.MakeWindow(d); }
    if (!window) { error = "no window: " + backend.LastError(); return false; }
    okay::SetAppIcon(*window);   // the OkaySpace icon, as the editor and the launcher have (the owner: "the visual script and script editor dont have icons")
    painter = okay::pb::MakeOwnPainter(*window, okay::platform::PainterDesc());
    if (!painter) { window.reset(); error = "no painter for the window"; return false; }
    return true;
}

class FrameLoop {
public:
    FrameLoop(okay::platform::Backend& backend, okay::platform::Painter& painter) : m_backend(backend), m_host(painter) {}
    /// A loop that ends while a field has the keyboard closes it (text input off, the on-screen keyboard hidden).
    ~FrameLoop() { if (m_textOn) { m_backend.StopTextInput(); okay::mobile::HideKeyboard(); } }
    FrameLoop(const FrameLoop&) = delete;
    FrameLoop& operator=(const FrameLoop&) = delete;
    /// True while the window should stay open; false (and no frame drawn) once a Quit / WindowClose event arrived.
    bool Frame(const std::function<void()>& ui) {
        okay::platform::Event e; int guard = 0;
        while (guard++ < 4096 && m_backend.PollEvent(e))
            if (!(m_observer && m_observer(e))) m_host.Feed(e);
        if (m_host.QuitRequested()) return false;
        m_host.BeginFrame(false, true, (double)m_backend.TicksMs() / 1000.0);
        if (m_host.TakeResized()) ++m_resizes;
        if (ui) ui();
        const bool want = m_host.WantsTextInput();
        const okay::mobile::KeyboardKind kind = KeyboardKindOf(OkayUI::FocusedTextFlags());
        if (want != m_textOn) {
            // The backend's text events, and a phone's on-screen keyboard of the field's kind (iOS's first responder, Android's
            // input method; the browser backend focuses its hidden text field in StartTextInput; a desktop's services do nothing).
            if (want) { m_backend.StartTextInput(); okay::mobile::ShowKeyboard(kind); }
            else { m_backend.StopTextInput(); okay::mobile::HideKeyboard(); }
            m_textOn = want;
            m_kind = kind;
        } else if (want && kind != m_kind) {   // straight from one field to one of another kind (email -> password)
            okay::mobile::ShowKeyboard(kind);
            m_kind = kind;
        }
        if (want) {
            const OkayUI::ImeRect r = OkayUI::GetImeRect();
            if (r.valid) m_backend.SetTextInputRect((int)r.caret.x, (int)r.caret.y, (int)(r.caret.w < 1.0f ? 1.0f : r.caret.w), (int)(r.caret.h < 1.0f ? 1.0f : r.caret.h));
        }
        // The keyboard's height (UICanvas::KeyboardHeight: the platform's one fact, in window units) as OkayUI's keyboard inset, so
        // the focused field scrolls above it; only when it changes, so an app's own SetKeyboardInset is left alone.
        const float kb = okay::UICanvas::KeyboardHeight();
        if (kb != m_kbHeight) { OkayUI::SetKeyboardInset(kb); m_kbHeight = kb; }
        const unsigned char* bg = OkayUI::Style().track;   // the window behind the panels: the design's sunken surface
        m_host.EndFrame(bg[0], bg[1], bg[2]);
        return true;
    }
    /// The phone keyboard for a field with these OkayUI::InputTextFlags.
    static okay::mobile::KeyboardKind KeyboardKindOf(unsigned flags) {
        if (flags & OkayUI::InputText_Password) return okay::mobile::KeyboardKind::Password;
        if (flags & OkayUI::InputText_Email) return okay::mobile::KeyboardKind::Email;
        if (flags & OkayUI::InputText_CharsDecimal) return okay::mobile::KeyboardKind::Number;
        return okay::mobile::KeyboardKind::Text;
    }
    /// Sees every event before the OkayUI host does; returning true keeps it from the host (OkayInput.exe takes the controller
    /// events, and the window's close when it hides to the tray instead).
    void SetEventObserver(std::function<bool(const okay::platform::Event&)> f) { m_observer = std::move(f); }
    Host& GetHost() { return m_host; }
    bool TextInputOn() const { return m_textOn; }
    int Resizes() const { return m_resizes; }
private:
    okay::platform::Backend& m_backend;
    Host m_host;
    std::function<bool(const okay::platform::Event&)> m_observer;
    bool m_textOn = false;
    okay::mobile::KeyboardKind m_kind = okay::mobile::KeyboardKind::Text;   // the kind the open keyboard was shown with
    float m_kbHeight = 0.0f;   // the UICanvas::KeyboardHeight last given to OkayUI
    int m_resizes = 0;
};

/// A program that is one OkayUI app drawn over its whole window (the browser program, the Script Editor program): the backend,
/// the window and painter, the frame loop, the window's title, and the order things end in (the app's own end runs while the
/// painter still exists, so it can free its textures). Every hook is optional.
struct ProgramHooks {
    std::function<bool(okay::platform::Backend&, okay::platform::Painter&)> start;   ///< after the window opened; false = quit with 1
    std::function<void(float w, float h)> frame;                                      ///< draw the app over (0, 0, w, h)
    std::function<bool()> wantsQuit;                                                  ///< the app asked to end (its Quit item)
    std::function<std::string()> title;                                               ///< the window's title, set when it changes
    std::function<void()> stop;                                                       ///< at the end, before the frame loop and the painter go
    std::function<void(okay::platform::Window&)> window;                              ///< the program's window, once it is open (OkayConsole brings it forward)
    std::function<bool(const okay::platform::Event&)> event;                          ///< every event first; true = not given to OkayUI
};
struct ProgramDesc {
    okay::platform::WindowDesc window;
    const char* tag = "program";   ///< the "[tag]" of its error lines
    int maxFrames = 0;             ///< > 0: end after this many frames (a headless start-and-quit check); 0 = until closed
};
/// The usual hooks for an app object with Frame(x, y, w, h), WantsQuit() and WindowTitle() (BrowserApp, ScriptIdeApp) that `start`
/// makes into `app`: drawn over the window, its Quit ends the program, its title is the window's, and it is destroyed at the end.
template <class App>
void AppHooks(ProgramHooks& hooks, std::unique_ptr<App>& app) {
    hooks.frame = [&app](float w, float h) { if (app) app->Frame(0, 0, w, h); };
    hooks.wantsQuit = [&app] { return app && app->WantsQuit(); };
    hooks.title = [&app] { return app ? app->WindowTitle() : std::string(); };
    hooks.stop = [&app] { app.reset(); };
}
/// Run the program; the exit code for main (0, or 1 when the backend or the window could not be made or `start` said no).
inline int RunProgram(const ProgramDesc& desc, const ProgramHooks& hooks) {
    okay::platform::Backend* be = okay::platform::Default();
    if (!be || !be->Init(okay::platform::InitFlags())) {
        std::fprintf(stderr, "[%s] no platform backend: %s\n", desc.tag, be ? be->LastError().c_str() : "none");
        return 1;
    }
    std::unique_ptr<okay::platform::Window> win;
    std::unique_ptr<okay::platform::Painter> painter;
    std::string err;
    if (!OpenWindow(*be, desc.window, win, painter, err)) { std::fprintf(stderr, "[%s] %s\n", desc.tag, err.c_str()); be->Shutdown(); return 1; }
    int code = 0;
    if (hooks.window) hooks.window(*win);
    if (hooks.start && !hooks.start(*be, *painter)) code = 1;
    if (code == 0) {   // the frame loop (and its OkayUI host, which uses the painter) ends before the painter does
        FrameLoop loop(*be, *painter);
        if (hooks.event) loop.SetEventObserver(hooks.event);
        std::string shownTitle;
        int frames = 0;
        while (!(hooks.wantsQuit && hooks.wantsQuit()) && (desc.maxFrames <= 0 || frames < desc.maxFrames) && loop.Frame([&] {
            if (hooks.frame) hooks.frame((float)loop.GetHost().DisplayWidth(), (float)loop.GetHost().DisplayHeight());
            if (hooks.title) {
                const std::string t = hooks.title();
                if (t != shownTitle) { win->SetTitle(t); shownTitle = t; }
            }
        })) ++frames;
        if (hooks.stop) hooks.stop();   // while the host and the painter still exist (the browser frees its textures here)
    } else if (hooks.stop) hooks.stop();
    painter.reset();
    win.reset();
    be->Shutdown();
    return code;
}

} // namespace platform
} // namespace okayuihost
#endif // OKAYUI_HOST_PLATFORM
