// The iOS app shell's middle: AppleHost (the IosHost the pure backend calls, IosBackend.hpp), the Metal RHI device on the
// view's layer, the game's start / frame / stop, the lifecycle actions, and the platform layer's CreateOwnBackend so
// okay::platform::Default() is the iOS backend. Objective-C++ with ARC. WRITTEN, NOT COMPILED (no Mac here); never run.
//
// Device status and events go where the engine reads them (agreed on issue #422): okay::device::Current() is filled
// from IosDevice.hpp's report, and on_application_pause / on_low_memory are posted with okay::device::Post
// (okay/Core/DeviceStatus.hpp, PR #1465). Until #1465 is on main, the __has_include guard leaves those calls out. Touch and
// pads reach the device model (okay/Input/DeviceModel, PR #1462) through the engine's normal pad and finger paths.
//
// Written from Apple's UIKit and Foundation documentation (UIViewController presentation, NSBundle, NSFileManager) and
// the engine's own headers. No other project's code.
#import <UIKit/UIKit.h>

#include "IosAppleGlue.h"
#include "okay/Render/RHI/MetalDevice.hpp"
#include "okay/Render/RHI/PixelBlit.hpp"
#if __has_include("okay/Core/DeviceStatus.hpp")
#include "okay/Core/DeviceStatus.hpp"
#define OKAY_IOS_HAVE_DEVICE_STATUS 1
#endif

#include <memory>
#include <string>

namespace okay::ios {
namespace {

class AppleHost final : public IosHost {
public:
    void* layer = nullptr;
    __weak OkayViewController* vc = nil;

    void* MetalLayer() override { return layer; }
    platform::PullAudioHost* Audio() override { return apple::AudioOutput(); }
    ContainerRoots Roots() override { return apple::Roots(); }
    std::string ResourceRoot() override { return apple::ResourceRoot(); }
    std::vector<std::string> Locales() override { return apple::Locales(); }
    bool SetClipboard(const std::string& t) override { return apple::SetClipboard(t); }
    std::string GetClipboard() override { return apple::GetClipboard(); }
    void ShowMessage(const std::string& title, const std::string& text) override { apple::ShowMessage(title, text, vc); }
    void ShowKeyboard(bool on) override { [vc showKeyboard:on ? YES : NO]; }
    bool PresentPixels(const std::uint8_t* rgba, int w, int h) override;
    void SetFrameRate(int fps) override { [vc setPreferredFps:fps]; }
    int MaxFrameRate() override { return (int)[UIScreen mainScreen].maximumFramesPerSecond; }
    void PlayHaptic(const HapticPlan& p) override { apple::PlayHaptic(p); }
    PermissionStatus Permission(okay::ios::Permission p) override { return apple::PermissionNow(p); }
    bool HasUsageKey(okay::ios::Permission p) override { return apple::HasUsageKey(p); }
    void RequestPermission(okay::ios::Permission p, std::function<void(PermissionStatus)> done) override { apple::RequestPermission(p, std::move(done)); }
    DeviceReport Device() override { return apple::ReadDevice(); }
    void SetKeepAwake(bool on) override { apple::SetKeepAwake(on); }
    void SetOrientations(std::uint8_t bits) override { vc.allowedOrientations = bits; }
    bool OpenSettings() override { return apple::OpenSettings(); }
    bool ShareText(const std::string& t) override { return apple::ShareText(t, vc); }
};

struct App {
    AppleHost host;
    IosBackend* backend = nullptr;         // the shell's backend; owned by `owned` until CreateOwnBackend hands it over
    std::unique_ptr<IosBackend> owned;     // (then Platform.cpp's holder owns it for the rest of the process)
    IosBackend& Backend() { if (!backend) { owned.reset(new IosBackend(&host)); backend = owned.get(); } return *backend; }
    std::unique_ptr<platform::Window> window;
    std::unique_ptr<rhi::Device> device;
    rhi::SwapChainHandle swap;
    std::unique_ptr<IosGame> game;
    bool started = false;
    rhi::PixelBlit blit;   // PresentPixels: a software frame over the back buffer
};
App& TheApp() { static App a; return a; }

void PostDevice(const char* name, const char* arg) {
#if OKAY_IOS_HAVE_DEVICE_STATUS
    okay::device::Post(name, arg);
#else
    (void)name; (void)arg;
#endif
}
void FillDevice(IosBackend& b) {
#if OKAY_IOS_HAVE_DEVICE_STATUS
    FillStatus(okay::device::Current(), b.DeviceInfo());
#else
    (void)b;
#endif
}

} // namespace

void SetGame(std::unique_ptr<IosGame> game) { TheApp().game = std::move(game); }

IosBackend* AppBackend() { return TheApp().backend; }

bool AppStart(void* layer, void* viewController) {
    App& a = TheApp();
    if (a.started) return true;
    a.host.layer = layer;
    a.host.vc = (__bridge OkayViewController*)viewController;
    IosBackend& b = a.Backend();
    b.Init(platform::InitFlags());
    b.onPause = [](bool paused) { PostDevice("on_application_pause", paused ? "true" : "false"); FillDevice(*TheApp().backend); };
    b.onLowMemory = []() { PostDevice("on_low_memory", ""); };
    b.onSave = []() {};   // the game saves in its own on_application_pause handler; nothing engine-wide to write yet
    apple::StartGamepads(&b);
    a.window = b.MakeWindow(platform::WindowDesc());
    a.device = rhi::CreateMetalDevice(nullptr, layer);
    if (!a.device) { b.ShowErrorBox("OkaySpace", "This device has no Metal GPU.", nullptr); return false; }
    int w = 0, h = 0; a.window->GetSize(w, h);
    a.swap = a.device->CreateSwapChain(w > 0 ? w : 1, h > 0 ? h : 1);
    FillDevice(b);
    if (!a.game) { b.ShowErrorBox("OkaySpace", "No game was given to the iOS shell (okay::ios::SetGame).", nullptr); return false; }
    if (!a.game->Start(b, *a.window, *a.device)) return false;
    a.started = true;
    if (b.Life().FramesRunning()) [a.host.vc startFrames];
    return true;
}

void AppFrame(double dt) {
    App& a = TheApp();
    if (!a.started || !a.backend || !a.backend->Life().FramesRunning()) return;
    int w = 0, h = 0; a.window->GetSize(w, h);
    int sw = 0, sh = 0;
    rhi::TextureHandle bb = a.device->BackBuffer(a.swap);
    if (a.device->TextureSize(bb, sw, sh) && (sw != w || sh != h) && w > 0 && h > 0) a.device->ResizeSwapChain(a.swap, w, h);
    a.device->BeginFrame();
    a.game->Frame(dt);
    a.device->Present(a.swap);
    a.device->EndFrame();
}

void AppLifecycle(UiEvent e) {
    App& a = TheApp();
    const std::vector<LifeAction> acts = a.Backend().PushLifecycle(e);
    for (LifeAction act : acts) {
        if (act == LifeAction::StartFrames && a.started) [a.host.vc startFrames];
        if (act == LifeAction::StopFrames) [a.host.vc stopFrames];
        if (act == LifeAction::Quit && a.game) { a.game->Stop(); a.started = false; }
    }
}

bool AppleHost::PresentPixels(const std::uint8_t* rgba, int w, int h) {
    App& a = TheApp();
    if (!a.device || !a.swap) return false;
    if (!a.blit.Ready() && !a.blit.Init(*a.device)) return false;
    return a.blit.Draw(a.device->BackBuffer(a.swap), rgba, w, h);   // AppFrame presents it after the game's frame
}

} // namespace okay::ios

// The platform layer's factory (engine/src/Platform/Internal.hpp): Platform.cpp's Default() / Get(Own) return the shell's
// backend. Needs the engine's platform CMake to define OKAY_PLATFORM_HAVE_OWN for iOS (not done: nothing is compiled for iOS).
namespace okay::platform {
std::unique_ptr<Backend> CreateOwnBackend();
/// The holder in Platform.cpp owns what this returns, so the shell's backend is handed over to it (the shell keeps a raw
/// pointer through AppBackend()). Called once, on the first Default().
std::unique_ptr<Backend> CreateOwnBackend() {
    okay::ios::App& a = okay::ios::TheApp();
    a.Backend();
    return std::unique_ptr<Backend>(a.owned.release());
}
} // namespace okay::platform
