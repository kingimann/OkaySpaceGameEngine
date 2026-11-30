#pragma once
// The iOS platform backend: okay::platform::Backend for an iPhone / iPad app, in platform/ios. Pure C++ over a small
// `IosHost` interface, so the whole thing is compiled and tested on Linux with a fake host; the real host (UIKit,
// CAMetalLayer, CADisplayLink, GameController, AudioUnit, UIPasteboard, Foundation paths) is the Objective-C++ in app/,
// WRITTEN, NOT COMPILED (no Mac here), never run on a device.
//
// It follows the Xbox UWP backend's shape (platform/xbox_uwp/XboxUwpBackend.hpp: a backend over a host interface, the glue
// pushes events) and reuses what is shared: the pull audio device (okay/Platform/PullAudio.hpp, the same one the Xbox
// WASAPI thread reads), BackendWait.cpp's WaitEvents. What is iOS's own is in the headers next to it: IosLifecycle (UIKit
// states), IosTouch (UITouch ids), IosDisplay (points, scale, safe area, orientation), IosGamepad (GameController pads),
// IosBundle (the bundle as read-only assets, Application Support as PrefPath), IosDevice (battery, thermal, haptics),
// IosPermissions.
//
// Reports Kind() == Own (our own code). Windows have no OpenGL (iOS draws with Metal: rhi::CreateMetalDevice on the
// layer NativeHandle() returns). No <thread>, no <mutex>: every Push* call comes from the main thread, the audio render
// callback only touches the PullAudioDevice.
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
#include "IosTouch.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/PullAudio.hpp"

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay::ios {

/// What the backend needs from UIKit / Foundation (app/IosHost.mm implements it).
struct IosHost {
    virtual ~IosHost() = default;
    virtual void* MetalLayer() = 0;                       // the view's CAMetalLayer (as void*), for rhi::CreateMetalDevice
    virtual platform::PullAudioHost* Audio() = 0;         // the RemoteIO unit; null = no audio output
    virtual platform::AudioOutputFormat AudioFormat() { return platform::AudioOutputFormat{48000, 2}; }
    virtual ContainerRoots Roots() = 0;
    virtual std::string ResourceRoot() = 0;               // NSBundle.mainBundle.resourcePath
    virtual std::vector<std::string> Locales() { return {"en-US"}; }   // NSLocale.preferredLanguages
    virtual bool SetClipboard(const std::string&) { return false; }    // UIPasteboard.generalPasteboard.string
    virtual std::string GetClipboard() { return std::string(); }
    virtual void ShowMessage(const std::string&, const std::string&) {} // UIAlertController
    virtual void ShowKeyboard(bool) {}                    // becomeFirstResponder / resignFirstResponder (UIKeyInput)
    virtual bool PresentPixels(const std::uint8_t*, int, int) { return false; }   // a software frame through Metal
    virtual void SetFrameRate(int) {}                     // CADisplayLink preferredFrameRateRange (0 = the display's)
    virtual int MaxFrameRate() { return 60; }             // UIScreen.maximumFramesPerSecond
    // Services (the Mobile API on another helper's branch maps onto these).
    virtual void PlayHaptic(const HapticPlan&) {}
    virtual PermissionStatus Permission(okay::ios::Permission) { return PermissionStatus::Unavailable; }
    virtual bool HasUsageKey(okay::ios::Permission) { return false; }
    /// Shows the system prompt; `done` runs on the main thread with the answer.
    virtual void RequestPermission(okay::ios::Permission, std::function<void(PermissionStatus)> done) { if (done) done(PermissionStatus::Unavailable); }
    virtual DeviceReport Device() { return DeviceReport(); }
    virtual void SetKeepAwake(bool) {}                    // UIApplication.idleTimerDisabled
    virtual void SetOrientations(std::uint8_t) {}         // supportedInterfaceOrientations + setNeedsUpdateOfSupportedInterfaceOrientations
    virtual bool OpenSettings() { return false; }         // UIApplicationOpenSettingsURLString
    virtual bool ShareText(const std::string&) { return false; }       // UIActivityViewController
};

class IosBackend;

class IosWindow : public platform::Window {
public:
    explicit IosWindow(IosBackend* b) : b_(b) {}
    std::uint32_t Id() const override { return 1; }
    void* NativeHandle() const override;                 // the CAMetalLayer
    void GetSize(int& w, int& h) const override;
    void GetPosition(int& x, int& y) const override { x = y = 0; }
    void SetTitle(const std::string&) override {}        // an iOS app has no title bar
    void SetSize(int, int) override {}                   // sized by the system
    void SetPosition(int, int) override {}
    void SetMinimumSize(int, int) override {}
    void Show() override {} void Hide() override {} void Raise() override {} void Minimize() override {} void Restore() override {}
    void SetFullscreen(bool) override {}
    bool IsFocused() const override;
    bool IsMinimized() const override;                   // in the background
    bool IsFullscreen() const override { return true; }
    int Dpi() const override;                            // 96 x scale: the engine's "100 percent" is one point
    int RefreshRateHz() const override;
    bool PresentPixels(const std::uint8_t* rgba, int w, int h) override;
    bool CreateGLContext(const platform::GLAttributes&) override { return false; }   // no OpenGL: Metal
    void DestroyGLContext() override {}
    bool MakeCurrent() override { return false; }
    void SwapBuffers() override {}
    bool SetSwapInterval(int) override { return false; }
    void GetDrawableSize(int& w, int& h) const override { GetSize(w, h); }
private:
    IosBackend* b_;
};

class IosBackend : public platform::Backend {
public:
    explicit IosBackend(IosHost* host) : host_(host), t0_(std::chrono::steady_clock::now()) {}

    // ---- pushed by app/ from UIKit callbacks (main thread) ----------------------------------------------------------
    /// One lifecycle callback; returns the actions (the host also posts the device events for them: Paused / Resumed
    /// -> on_application_pause, LowMemory -> on_low_memory; see app/IosHost.mm).
    std::vector<LifeAction> PushLifecycle(UiEvent e) {
        const std::vector<LifeAction> acts = life_.Feed(e);
        for (LifeAction a : acts) {
            switch (a) {
                case LifeAction::FocusGained: Push(platform::EventType::WindowFocusGained); break;
                case LifeAction::FocusLost: {
                    std::vector<platform::Event> ev; touch_.CancelAll(Ms(), ev); Route(ev);
                    Push(platform::EventType::WindowFocusLost);
                    break;
                }
                case LifeAction::Quit: Push(platform::EventType::Quit); break;
                case LifeAction::SaveNow: if (onSave) onSave(); break;
                case LifeAction::Paused: case LifeAction::Resumed: if (onPause) onPause(a == LifeAction::Paused); break;
                case LifeAction::LowMemory: if (onLowMemory) onLowMemory(); break;
                case LifeAction::StartFrames: case LifeAction::StopFrames: break;   // the host's display link reads FramesRunning()
            }
        }
        return acts;
    }
    Lifecycle& Life() { return life_; }

    /// viewDidLayoutSubviews / viewSafeAreaInsetsDidChange / a rotation: the view in points, its scale and insets.
    MetricsChange PushLayout(float widthPt, float heightPt, float scale, const InsetsPt& insets, Orientation o) {
        const ViewMetrics m = ComputeMetrics(widthPt, heightPt, scale, insets, o);
        const MetricsChange c = Compare(metrics_, m);
        metrics_ = m;
        touch_.SetView(m.widthPx, m.heightPx, m.scale);
        if (c.size) { platform::Event e = Base(platform::EventType::WindowResized); e.width = m.widthPx; e.height = m.heightPx; q_.push_back(e); }
        if ((c.safeArea || c.orientation) && onSafeArea) onSafeArea(m);
        return c;
    }
    const ViewMetrics& Metrics() const { return metrics_; }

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

    // Hooks the host sets (it posts okay::device events from them; see the file comment).
    std::function<void()> onSave;
    std::function<void(bool paused)> onPause;
    std::function<void()> onLowMemory;
    std::function<void(const ViewMetrics&)> onSafeArea;

    // ---- services: the Mobile API's iOS side ------------------------------------------------------------------------
    void Vibrate(int ms, float strength) { const HapticPlan p = PlanHaptic(ms, strength); if (p.intensity > 0.0f) host_->PlayHaptic(p); }
    PermissionStatus PermissionOf(Permission p) { return host_->Permission(p); }
    /// Ask for a permission. Refused (no prompt, `done` gets the current status) when it was decided before or the
    /// Info.plist lacks the usage string (asking then would end the app).
    void RequestPermission(Permission p, std::function<void(PermissionStatus)> done) {
        const PermissionStatus now = host_->Permission(p);
        if (!CanRequest(p, now, host_->HasUsageKey(p))) { if (done) done(now); return; }
        host_->RequestPermission(p, std::move(done));
    }
    DeviceReport DeviceInfo() { DeviceReport r = host_->Device(); r.paused = life_.Paused(); return r; }
    /// The frame-rate cap the thermal state asks for (IosDevice.hpp), applied to the display link.
    int ApplyThermal(Thermal t) { const int cap = FrameCapForThermal(t); host_->SetFrameRate(cap); return cap; }
    void KeepScreenOn(bool on) { host_->SetKeepAwake(on); }
    void LockOrientation(std::uint8_t bits) { orientations_ = (bits & kAllowAll) ? bits : (std::uint8_t)kAllowAll; host_->SetOrientations(orientations_); }
    std::uint8_t Orientations() const { return orientations_; }
    bool OpenSettings() { return host_->OpenSettings(); }
    bool ShareText(const std::string& t) { return !t.empty() && host_->ShareText(t); }
    BundleReader Assets(const std::string& gameFolder = std::string()) { return BundleReader(host_->ResourceRoot(), gameFolder); }

    // ---- Backend ----------------------------------------------------------------------------------------------------
    platform::BackendKind Kind() const override { return platform::BackendKind::Own; }
    bool Init(const platform::InitFlags&) override { inited_ = true; err_.clear(); return true; }
    void Shutdown() override { inited_ = false; }
    std::string LastError() const override { return err_; }
    std::uint64_t TicksMs() override { return (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0_).count(); }
    std::uint64_t PerfCounter() override { return (std::uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0_).count(); }
    std::uint64_t PerfFrequency() override { return 1000000000ull; }
    void DelayMs(std::uint32_t) override {}   // the display link paces the frame; sleeping the main thread would freeze UIKit
    std::unique_ptr<platform::Window> MakeWindow(const platform::WindowDesc&) override { return std::unique_ptr<platform::Window>(new IosWindow(this)); }
    bool PollEvent(platform::Event& out) override { if (q_.empty()) return false; out = q_.front(); q_.pop_front(); return true; }
    bool HasPendingEvents() override { return !q_.empty(); }
    bool PushEvent(const platform::Event& e) override { q_.push_back(e); return true; }
    void* GLProcAddress(const char*) override { return nullptr; }
    void ReleaseCurrent() override {}
    int TouchDeviceCount() override { return 1; }
    void StartTextInput() override { textInput_ = true; host_->ShowKeyboard(true); }
    void StopTextInput() override { textInput_ = false; host_->ShowKeyboard(false); }
    bool IsKeyDown(platform::Key k) override { const int i = (int)k; return i > 0 && i < platform::kKeyCount && keys_[(std::size_t)i]; }
    std::uint32_t MouseState(int* x, int* y) override { if (x) *x = mx_; if (y) *y = my_; return mouse_; }
    bool SetRelativeMouse(bool) override { return false; }
    void ShowCursor(bool) override {}
    void WarpMouse(platform::Window*, int, int) override {}
    bool IsCursorShown() override { return false; }
    bool ShowErrorBox(const std::string& title, const std::string& text, platform::Window*) override { Log(title + ": " + text); host_->ShowMessage(title, text); return true; }
    std::string BasePath() override { std::string p = host_->ResourceRoot(); if (!p.empty() && p.back() != '/') p += '/'; return p; }
    std::string PrefPath(const std::string& org, const std::string& app) override { return okay::ios::PrefPath(host_->Roots(), org, app); }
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
        virtual int Bus() const { return p_->Bus(); }
        virtual const char* Serial() const { return p_->Serial(); }
    private:
        std::shared_ptr<IosGamepad> p_;
    };

    platform::Event Base(platform::EventType t) { platform::Event e; e.type = t; e.timestampMs = (std::uint32_t)TicksMs(); e.windowId = 1; return e; }
    void Push(platform::EventType t) { q_.push_back(Base(t)); }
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
    std::chrono::steady_clock::time_point t0_;
    bool inited_ = false, textInput_ = false;
    std::string err_;
    std::deque<platform::Event> q_;
    Lifecycle life_;
    ViewMetrics metrics_;
    TouchIds touch_;
    std::vector<std::shared_ptr<IosGamepad>> pads_;
    int nextPadId_ = 1;
    std::vector<bool> keys_ = std::vector<bool>((std::size_t)platform::kKeyCount, false);
    int mx_ = 0, my_ = 0, mouseFinger_ = -1;
    std::uint32_t mouse_ = 0;
    std::uint8_t orientations_ = kAllowPortrait | kAllowLandscape;
};

inline void* IosWindow::NativeHandle() const { return b_->host_->MetalLayer(); }
inline void IosWindow::GetSize(int& w, int& h) const { w = b_->metrics_.widthPx; h = b_->metrics_.heightPx; }
inline bool IosWindow::IsFocused() const { return b_->life_.State() == LifeState::Active; }
inline bool IosWindow::IsMinimized() const { return b_->life_.State() == LifeState::Background; }
inline int IosWindow::Dpi() const { return (int)(96.0f * b_->metrics_.scale + 0.5f); }
inline int IosWindow::RefreshRateHz() const { return b_->host_->MaxFrameRate(); }
inline bool IosWindow::PresentPixels(const std::uint8_t* rgba, int w, int h) { return b_->life_.FramesRunning() && b_->host_->PresentPixels(rgba, w, h); }

} // namespace okay::ios
