#pragma once
// The iOS platform backend: okay::platform::Backend for an iPhone / iPad app, in platform/ios. Pure C++ over a small
// `IosHost` interface, so the whole thing is compiled and tested on Linux with a fake host; the real host (UIKit,
// CAMetalLayer, CADisplayLink, GameController, AudioUnit, UIPasteboard, Foundation paths) is the Objective-C++ in app/,
// WRITTEN, NOT COMPILED (no Mac here), never run on a device.
//
// It follows the Xbox UWP backend's shape (platform/xbox_uwp/XboxUwpBackend.hpp: a backend over a host interface, the glue
// pushes events) and is wired into the engine's shared mobile layer: the app lifecycle (okay/Platform/Lifecycle.hpp, through
// IosLifecycle), its events (AppWillSuspend ... AppTerminating, SafeAreaChanged, OrientationChanged), the safe-area fact
// (okay::UISafeInsets), the device status and power facts (okay::device::Status, hw::SetPower), the services seam
// (okay::mobile::Services: IosServices.hpp), Paths' iOS folders and asset reader (IosBundle.hpp), and the pull audio device
// (okay/Platform/PullAudio.hpp, the same one the Xbox WASAPI thread reads). What is iOS's own is in the headers next to it:
// IosTouch (UITouch ids), IosDisplay (points, scale, insets), IosGamepad (GameController pads), IosDevice, IosPermissions.
//
// Reports Kind() == Own (our own code). Windows have no OpenGL (iOS draws with Metal: rhi::CreateMetalDevice on the
// layer NativeHandle() returns). No <thread>, no <mutex>: every Push* call comes from the main thread, the audio render
// callback only touches the PullAudioDevice. The player owns its loop on the main thread and runs UIKit's run loop from
// PollEvent / DelayMs through SetPump (app/IosMain.mm), so the Push* calls happen inside its PollEvent, never beside it.
//
// Written from Platform.hpp, docs/platform/platform_layer.md and Apple's UIKit documentation (UIResponder touch handling,
// UIView safe area, UIPasteboard, UIApplication openURL: with UIApplicationOpenSettingsURLString,
// UIActivityViewController). No other project's code.
#include "IosBundle.hpp"
#include "IosDevice.hpp"
#include "IosDisplay.hpp"
#include "IosGamepad.hpp"
#include "IosLifecycle.hpp"
#include "IosPermissions.hpp"
#include "IosServices.hpp"
#include "IosTouch.hpp"
#include "okay/Components/UIAnchor.hpp"     // UICanvas::KeyboardHeight
#include "okay/Components/UISafeArea.hpp"
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/PullAudio.hpp"
#include "okay/Platform/SystemWindow.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay::ios {

/// What the backend needs from UIKit / Foundation (app/IosHost.mm implements it). The services part is IosServiceHost.
struct IosHost : IosServiceHost {
    virtual ~IosHost() = default;
    virtual void* MetalLayer() = 0;                       // the view's CAMetalLayer (as void*), for rhi::CreateMetalDevice
    virtual platform::PullAudioHost* Audio() = 0;         // the RemoteIO unit; null = no audio output
    virtual platform::AudioOutputFormat AudioFormat() { return platform::AudioOutputFormat{48000, 2}; }
    virtual std::string Home() = 0;                       // NSHomeDirectory(): the sandbox Paths' iOS folders are under
    virtual std::string ResourceRoot() = 0;               // NSBundle.mainBundle.resourcePath
    virtual std::vector<std::string> Locales() { return {"en-US"}; }   // NSLocale.preferredLanguages
    virtual bool SetClipboard(const std::string&) { return false; }    // UIPasteboard.generalPasteboard.string
    virtual std::string GetClipboard() { return std::string(); }
    virtual void ShowMessage(const std::string&, const std::string&) {} // UIAlertController
    virtual bool PresentPixels(const std::uint8_t*, int, int) { return false; }   // a software frame through Metal
    virtual void SetFrameRate(int) {}                     // CADisplayLink preferredFrameRateRange (0 = the display's)
    virtual int MaxFrameRate() { return 60; }             // UIScreen.maximumFramesPerSecond
    virtual DeviceReport Device() { return DeviceReport(); }   // battery, thermal, network, languages
};

class IosBackend;

/// The app's one view: sized by the system, full screen, no title bar and no OpenGL (SystemWindow answers those calls).
class IosWindow : public platform::SystemWindow {
public:
    explicit IosWindow(IosBackend* b) : b_(b) {}
    std::uint32_t Id() const override { return 1; }
    void* NativeHandle() const override;                 // the CAMetalLayer
    void GetSize(int& w, int& h) const override;
    void GetDrawableSize(int& w, int& h) const override;   // pixels: the size of the frame the window shows
    bool IsFocused() const override;
    bool IsMinimized() const override;                   // in the background
    int Dpi() const override;                            // 96 x scale: the engine's "100 percent" is one point
    int RefreshRateHz() const override;
    bool PresentPixels(const std::uint8_t* rgba, int w, int h) override;
private:
    IosBackend* b_;
};

class IosBackend : public platform::SystemBackend {
public:
    explicit IosBackend(IosHost* host) : host_(host), services_(host) {}

    /// The services seam for this backend; app/IosHost.mm installs it with mobile::SetServices.
    IosServices& Services() { return services_; }

    // ---- pushed by app/ from UIKit callbacks (main thread) ----------------------------------------------------------
    /// One lifecycle callback: its events go to the queue (live touches are cancelled when focus is lost). Returns them too.
    std::vector<platform::EventType> PushLifecycle(UiEvent e) {
        const std::vector<platform::EventType> ev = life_.Feed(e, TicksMs());
        for (platform::EventType t : ev) {
            if (t == platform::EventType::WindowFocusLost) { std::vector<platform::Event> f; touch_.CancelAll(Ms(), f); Route(f); }
            Push(t);
        }
        return ev;
    }
    IosLifecycle& Life() { return life_; }

    /// viewDidLayoutSubviews / viewSafeAreaInsetsDidChange / a rotation: the view in points, its scale, insets and orientation.
    /// Size -> WindowResized (and the shared lifecycle's size); safe area -> UISafeInsets() and SafeAreaChanged; orientation ->
    /// OrientationChanged (x = mobile::Orientation).
    MetricsChange PushLayout(float widthPt, float heightPt, float scale, const InsetsPt& insets, mobile::Orientation o) {
        const ViewMetrics m = ComputeMetrics(widthPt, heightPt, pointsWindow_ ? 1.0f : scale, insets, o);
        MetricsChange c = haveMetrics_ ? Compare(metrics_, m) : MetricsChange{true, true, true};
        // The frame's pixels: the drawable (CAMetalLayer.drawableSize, rounded as it is), whatever the window is measured in. A new
        // scale with the same points (a display zoom) is a resize too: the frame has a new size.
        const ViewMetrics px = pointsWindow_ ? ComputeMetrics(widthPt, heightPt, scale, insets, o) : m;
        if (px.widthPx != drawW_ || px.heightPx != drawH_) c.size = true;
        drawW_ = px.widthPx; drawH_ = px.heightPx;
        haveMetrics_ = true;
        metrics_ = m;
        touch_.SetView(m.widthPx, m.heightPx, m.scale);
        life_.Shared().Resized((float)m.widthPx, (float)m.heightPx, 96.0f);   // pixels already
        life_.Shared().Take();
        if (c.size) { platform::Event e = Base(platform::EventType::WindowResized); e.width = m.widthPx; e.height = m.heightPx; q_.push_back(e); }
        if (c.safeArea) {
            UISafeInsetFractions& f = UISafeInsets();
            f.left = m.fracLeft; f.top = m.fracTop; f.right = m.fracRight; f.bottom = m.fracBottom;
            Push(platform::EventType::SafeAreaChanged);
        }
        if (c.orientation) { platform::Event e = Base(platform::EventType::OrientationChanged); e.x = (int)m.orientation; q_.push_back(e); }
        return c;
    }
    const ViewMetrics& Metrics() const { return metrics_; }
    /// A window measured in points instead of pixels (call before the first PushLayout): its size, the safe area, touches and the
    /// mouse are in points (Dpi 96), so a UI laid out at that size (the OkaySpace app, app/IosAppMain.mm) has the sizes it has in a
    /// phone-sized browser window. Its drawable (GetDrawableSize) stays in pixels, points x the view's scale: the app's OkayUI host
    /// draws its frame at that size (text baked and shapes drawn at the screen's own pixels, shared/OkayUIHost.hpp Host::SetWindow),
    /// so the Metal blit copies it one to one and nothing is stretched. Off (the default, the player): pixels, and the drawable is
    /// the window's size.
    void SetWindowInPoints(bool on) { pointsWindow_ = on; }
    bool WindowInPoints() const { return pointsWindow_; }

    /// One UITouch from touchesBegan / Moved / Ended / Cancelled (address, phase, location in points).
    void PushTouch(std::uintptr_t touch, TouchPhase ph, float xPt, float yPt) {
        std::vector<platform::Event> ev;
        touch_.Feed(touch, ph, xPt, yPt, Ms(), ev);
        Route(ev);
    }
    TouchIds& Touch() { return touch_; }

    /// GameController: a pad connected (GCControllerDidConnectNotification) / disconnected. The backend owns the
    /// IosGamepad state; OpenGamepad hands out a view of it. Returns the device index.
    int PadConnected(const PadInfo& info) {
        const int id = nextPadId_++;
        pads_.push_back(std::make_shared<IosGamepad>(id, info));
        platform::Event e = Base(platform::EventType::GamepadAdded); e.deviceId = (int)pads_.size() - 1; q_.push_back(e);
        return (int)pads_.size() - 1;
    }
    void PadState(int index, const PadSnapshot& s) { if (index >= 0 && index < (int)pads_.size() && pads_[(std::size_t)index]) pads_[(std::size_t)index]->SetState(s); }
    void PadInfoChanged(int index, const PadInfo& i) { if (index >= 0 && index < (int)pads_.size() && pads_[(std::size_t)index]) pads_[(std::size_t)index]->SetInfo(i); }
    void PadDisconnected(int index) {
        if (index < 0 || index >= (int)pads_.size() || !pads_[(std::size_t)index]) return;
        platform::Event e = Base(platform::EventType::GamepadRemoved); e.deviceId = pads_[(std::size_t)index]->InstanceId(); q_.push_back(e);
        pads_[(std::size_t)index].reset();   // the slot stays empty so other indices keep their meaning
    }
    IosGamepad* PadAt(int index) { return index >= 0 && index < (int)pads_.size() ? pads_[(std::size_t)index].get() : nullptr; }

    /// Hardware keyboard (UIPress with a UIKey: keyCode is the USB HID usage, the same numbers as platform::Key) and the
    /// on-screen keyboard's text (UIKeyInput insertText: / deleteBackward).
    void PushKey(int hidUsage, bool down) {
        if (hidUsage <= 0 || hidUsage >= platform::kKeyCount) return;
        const bool was = keys_[(std::size_t)hidUsage];
        keys_[(std::size_t)hidUsage] = down;
        if (was == down) return;
        platform::Event e = Base(down ? platform::EventType::KeyDown : platform::EventType::KeyUp);
        e.key = (platform::Key)hidUsage; e.mods = ModState(); q_.push_back(e);
    }
    void PushText(const std::string& utf8) { if (!textInput_ || utf8.empty()) return; platform::Event e = Base(platform::EventType::TextInput); e.text = utf8; q_.push_back(e); }
    void PushBackspace() { PushKey((int)platform::Key::Backspace, true); PushKey((int)platform::Key::Backspace, false); }
    /// The on-screen keyboard's height (UIKeyboardWillChangeFrame / UIKeyboardWillHide: KeyboardCoverPt of its end frame), in
    /// points -> the engine's one keyboard fact, UICanvas::KeyboardHeight(), in the window's units (pixels, or points for a
    /// window in points), at most the view's height. OkayUI's frame loop hands it to OkayUI::SetKeyboardInset, so the focused
    /// field scrolls above the keyboard; a game's UI reads the same fact (UIKeyboardAvoid).
    void PushKeyboard(float coveredPt) {
        const float s = pointsWindow_ ? 1.0f : metrics_.scale;
        float px = coveredPt == coveredPt && coveredPt > 0.0f ? coveredPt * s : 0.0f;
        if (haveMetrics_ && px > (float)metrics_.heightPx) px = (float)metrics_.heightPx;
        UICanvas::KeyboardHeight() = px;
    }

    /// Battery, network and language into okay::device::Status, thermal state and Low Power Mode into hw::SetPower (the host
    /// calls it at start and on UIDeviceBatteryStateDidChange / thermal / power-state / path notifications).
    void RefreshDevice() {
        const DeviceReport r = host_->Device();
        FillStatus(device::Current(), r);
        hw::SetPower(ToPower(r));
    }

    // ---- Backend ----------------------------------------------------------------------------------------------------
    bool Init(const platform::InitFlags&) override { inited_ = true; err_.clear(); return true; }
    void Shutdown() override { inited_ = false; }
    std::string LastError() const override { return err_; }
    std::unique_ptr<platform::Window> MakeWindow(const platform::WindowDesc&) override { return std::unique_ptr<platform::Window>(new IosWindow(this)); }
    bool PollEvent(platform::Event& out) override {
        if (q_.empty()) RunPump(0.0);   // a game that owns its loop (the player): UIKit's callbacks run here and push their events
        if (q_.empty()) return false;
        out = q_.front(); q_.pop_front(); return true;
    }
    void PumpEvents() override { RunPump(0.0); }
    /// The player's frame cap waits here: the run loop runs for that long (touches, the display link), so the wait is not a spin.
    void DelayMs(std::uint32_t ms) override { RunPump(ms / 1000.0); }

    /// The run loop pump (app/IosMain.mm sets it): the player runs its own `while (running) frame();` on the main thread, inside
    /// a run loop timer, and gives UIKit its turn from PollEvent / PumpEvents / DelayMs, as the Xbox backend pumps CoreDispatcher.
    /// `seconds` 0 = run what is ready and return. Without a pump (the display-link games, the tests) nothing runs.
    using PumpFn = void (*)(double seconds);
    void SetPump(PumpFn f) { pump_ = f; }
    int PumpCalls() const { return pumpCalls_; }
    bool HasPendingEvents() override { return !q_.empty(); }
    bool PushEvent(const platform::Event& e) override { q_.push_back(e); return true; }
    int TouchDeviceCount() override { return 1; }
    // Typed characters arrive as TextInput while this is on; the on-screen keyboard is the services' SetKeyboardVisible
    // (mobile::ShowKeyboard), as on Android: the player turns text input on at start, and a keyboard must not cover the game then.
    // OkayUI programs (the OkaySpace app) get it from their frame loop (shared/OkayUIFrameLoop.hpp), which calls ShowKeyboard /
    // HideKeyboard when a text field takes or loses the keyboard.
    void StartTextInput() override { textInput_ = true; }
    void StopTextInput() override { textInput_ = false; }
    bool IsKeyDown(platform::Key k) override { const int i = (int)k; return i > 0 && i < platform::kKeyCount && keys_[(std::size_t)i]; }
    std::uint32_t MouseState(int* x, int* y) override { if (x) *x = mx_; if (y) *y = my_; return mouse_; }
    bool SetRelativeMouse(bool) override { return false; }
    void ShowCursor(bool) override {}
    void WarpMouse(platform::Window*, int, int) override {}
    bool IsCursorShown() override { return false; }
    bool ShowErrorBox(const std::string& title, const std::string& text, platform::Window*) override { Log(title + ": " + text); host_->ShowMessage(title, text); return true; }
    std::string BasePath() override { std::string p = host_->ResourceRoot(); if (!p.empty() && p.back() != '/') p += '/'; return p; }
    std::string PrefPath(const std::string&, const std::string&) override { return okay::ios::PrefPath(host_->Home()); }
    std::vector<std::string> PreferredLocales() override { return host_->Locales(); }
    int DisplayCount() override { return 1; }
    bool DisplayAt(int index, platform::DisplayInfo& out) override {
        if (index != 0) return false;
        out = platform::DisplayInfo();
        out.name = "Built-in display"; out.w = metrics_.widthPx; out.h = metrics_.heightPx;
        out.ux = metrics_.safeX; out.uy = metrics_.safeY; out.uw = metrics_.safeW; out.uh = metrics_.safeH;
        out.dpi = 96.0f * metrics_.scale; out.refreshHz = host_->MaxFrameRate(); out.primary = true;
        return true;
    }
    bool SetClipboardText(const std::string& t) override { return host_->SetClipboard(t); }
    std::string GetClipboardText() override { return host_->GetClipboard(); }

    std::unique_ptr<platform::AudioDevice> OpenAudio(const platform::AudioSpec& want, bool capture, const char*, platform::AudioSpec* got) override {
        if (capture) { err_ = "audio capture is not written for iOS yet"; return nullptr; }
        platform::PullAudioHost* ah = host_->Audio();
        if (!ah) { err_ = "no audio output"; return nullptr; }
        platform::AudioOutputFormat fmt = host_->AudioFormat();
        if (!ah->Format(fmt)) fmt = host_->AudioFormat();
        std::unique_ptr<platform::PullAudioDevice> d(new platform::PullAudioDevice(want, fmt, ah));
        std::string e;
        if (!d->Begin(e)) { err_ = e.empty() ? std::string("the audio unit did not start") : e; return nullptr; }
        if (got) *got = d->Spec();
        return d;
    }
    int AudioDeviceCount(bool capture) override { return capture ? 0 : (host_->Audio() ? 1 : 0); }
    std::string AudioDeviceName(int index, bool capture) override { return (!capture && index == 0 && host_->Audio()) ? "iOS audio output" : std::string(); }

    int GamepadDeviceCount() override { return (int)pads_.size(); }
    bool IsGamepad(int i) override { return i >= 0 && i < (int)pads_.size() && pads_[(std::size_t)i] != nullptr; }
    std::unique_ptr<platform::Gamepad> OpenGamepad(int i) override {
        if (!IsGamepad(i)) return nullptr;
        return std::unique_ptr<platform::Gamepad>(new PadView(pads_[(std::size_t)i]));
    }

    IosHost* Host() { return host_; }
    std::uint32_t Ms() { return (std::uint32_t)TicksMs(); }

private:
    /// What OpenGamepad returns: shares the backend's pad state (the glue updates it each frame), outlives a disconnect.
    class PadView : public platform::Gamepad {
    public:
        explicit PadView(std::shared_ptr<IosGamepad> p) : p_(std::move(p)) {}
        int InstanceId() const override { return p_->InstanceId(); }
        const char* Name() const override { return p_->Name(); }
        std::int16_t Axis(platform::GamepadAxis a) const override { return p_->Axis(a); }
        bool Button(platform::GamepadButton b) const override { return p_->Button(b); }
        bool Rumble(std::uint16_t lo, std::uint16_t hi, std::uint32_t ms) override { return p_->Rumble(lo, hi, ms); }
        std::uint16_t VendorId() const override { return p_->VendorId(); }
        std::uint16_t ProductId() const override { return p_->ProductId(); }
        int PowerLevel() const override { return p_->PowerLevel(); }
        bool HasSensor(int k) const override { return p_->HasSensor(k); }
        int Bus() const override { return p_->Bus(); }
        const char* Serial() const override { return p_->Serial(); }
    private:
        std::shared_ptr<IosGamepad> p_;
    };

    platform::Event Base(platform::EventType t) { platform::Event e; e.type = t; e.timestampMs = (std::uint32_t)TicksMs(); e.windowId = 1; return e; }
    void Push(platform::EventType t) { q_.push_back(Base(t)); }
    void RunPump(double seconds) {
        if (!pump_ || pumping_) return;   // never inside itself (a UIKit callback that polls)
        pumping_ = true; ++pumpCalls_;
        pump_(seconds);
        pumping_ = false;
    }
    /// Finger events go to the queue; the first finger down (while no other is) also drives the mouse and its left
    /// button, so UI written for a mouse works with one finger (the Xbox backend's rule).
    void Route(const std::vector<platform::Event>& ev) {
        for (const platform::Event& f : ev) {
            q_.push_back(f);
            if (f.type == platform::EventType::FingerDown && mouseFinger_ < 0 && touch_.Active() <= 1) {
                mouseFinger_ = f.fingerId;
                MouseMove(f.x, f.y);
                mouse_ |= platform::MouseMask(platform::MouseLeft);
                platform::Event m = Base(platform::EventType::MouseButtonDown); m.button = platform::MouseLeft; m.x = f.x; m.y = f.y; m.clicks = 1; q_.push_back(m);
            } else if (f.fingerId == mouseFinger_ && f.type == platform::EventType::FingerMotion) {
                MouseMove(f.x, f.y);
            } else if (f.fingerId == mouseFinger_ && f.type == platform::EventType::FingerUp) {
                MouseMove(f.x, f.y);
                mouse_ &= ~platform::MouseMask(platform::MouseLeft);
                platform::Event m = Base(platform::EventType::MouseButtonUp); m.button = platform::MouseLeft; m.x = f.x; m.y = f.y; m.clicks = 1; q_.push_back(m);
                mouseFinger_ = -1;
            }
        }
    }
    void MouseMove(int x, int y) {
        if (x == mx_ && y == my_) return;
        platform::Event m = Base(platform::EventType::MouseMove); m.dx = x - mx_; m.dy = y - my_; m.x = x; m.y = y; mx_ = x; my_ = y; q_.push_back(m);
    }

    friend class IosWindow;
    IosHost* host_;
    IosServices services_;
    bool haveMetrics_ = false;
    bool pointsWindow_ = false;
    int drawW_ = 0, drawH_ = 0;   // the drawable in pixels (the window's size unless it is in points)
    bool inited_ = false, textInput_ = false;
    std::string err_;
    std::deque<platform::Event> q_;
    IosLifecycle life_;
    ViewMetrics metrics_;
    TouchIds touch_;
    std::vector<std::shared_ptr<IosGamepad>> pads_;
    int nextPadId_ = 1;
    std::vector<bool> keys_ = std::vector<bool>((std::size_t)platform::kKeyCount, false);
    int mx_ = 0, my_ = 0, mouseFinger_ = -1;
    std::uint32_t mouse_ = 0;
    PumpFn pump_ = nullptr;
    bool pumping_ = false;
    int pumpCalls_ = 0;
};

inline void* IosWindow::NativeHandle() const { return b_->host_->MetalLayer(); }
inline void IosWindow::GetSize(int& w, int& h) const { w = b_->metrics_.widthPx; h = b_->metrics_.heightPx; }
inline void IosWindow::GetDrawableSize(int& w, int& h) const {
    w = b_->drawW_ > 0 ? b_->drawW_ : b_->metrics_.widthPx; h = b_->drawH_ > 0 ? b_->drawH_ : b_->metrics_.heightPx;
}
inline bool IosWindow::IsFocused() const { return b_->life_.Focused(); }
inline bool IosWindow::IsMinimized() const { return b_->life_.InBackground(); }
inline int IosWindow::Dpi() const { return (int)(96.0f * b_->metrics_.scale + 0.5f); }
inline int IosWindow::RefreshRateHz() const { return b_->host_->MaxFrameRate(); }
inline bool IosWindow::PresentPixels(const std::uint8_t* rgba, int w, int h) { return b_->life_.ShouldRender() && b_->host_->PresentPixels(rgba, w, h); }

} // namespace okay::ios
