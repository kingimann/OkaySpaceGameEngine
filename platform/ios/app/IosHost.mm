// The iOS app shell's middle: AppleHost (the IosHost the pure backend calls, IosBackend.hpp), the Metal RHI device on the
// view's layer, the game's start / frame / stop, the lifecycle actions, and the platform layer's CreateOwnBackend so
// okay::platform::Default() is the iOS backend. Objective-C++ with ARC. WRITTEN, NOT COMPILED (no Mac here); never run.
//
// It plugs the backend into the engine's shared mobile layer: Paths (the sandbox home, the bundle as the asset reader), the
// hardware probe (hw::SetPlatformProbe), the services seam (mobile::SetServices; notifications and links included), the HTTP
// seam's client (NSURLSession) and the saved-secret store (the Keychain), and the device status and power facts
// (IosBackend::RefreshDevice, again on every battery / thermal / power / network notification). The lifecycle events go to the
// game loop, which pauses, saves and posts on_application_pause / on_low_memory through platform::AppRunState and
// mobile::OnPlatformEvent like every platform. Touch and pads reach the device model (okay/Input/DeviceModel) through the
// engine's normal finger and pad paths.
//
// Written from Apple's UIKit and Foundation documentation (UIViewController presentation, NSBundle, NSFileManager) and
// the engine's own headers. No other project's code.
#import <UIKit/UIKit.h>

#include "IosAppleGlue.h"
#include "okay/Render/RHI/MetalDevice.hpp"
#include "okay/Render/RHI/PixelBlit.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Mobile.hpp"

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
    std::string Home() override { return apple::Home(); }
    std::string ResourceRoot() override { return apple::ResourceRoot(); }
    std::vector<std::string> Locales() override { return apple::Locales(); }
    bool SetClipboard(const std::string& t) override { return apple::SetClipboard(t); }
    std::string GetClipboard() override { return apple::GetClipboard(); }
    void ShowMessage(const std::string& title, const std::string& text) override { apple::ShowMessage(title, text, vc); }
    bool PresentPixels(const std::uint8_t* rgba, int w, int h) override;
    void SetFrameRate(int fps) override { [vc setPreferredFps:fps]; }
    int MaxFrameRate() override { return (int)[UIScreen mainScreen].maximumFramesPerSecond; }
    DeviceReport Device() override { return apple::ReadDevice(); }
    // The mobile services seam (IosServiceHost; IosServices.hpp decides, these do).
    bool HasHaptics() override { return apple::HasHaptics(); }
    void PlayHaptics(const std::vector<HapticPlan>& p) override { apple::PlayHaptics(p); }
    void StopHaptics() override { apple::StopHaptics(); }
    PermissionStatus Permission(okay::ios::Permission p) override { return apple::PermissionNow(p); }
    bool HasUsageKey(okay::ios::Permission p) override { return apple::HasUsageKey(p); }
    void RequestPermission(okay::ios::Permission p, std::function<void(PermissionStatus)> done) override { apple::RequestPermission(p, std::move(done)); }
    bool SetOrientations(std::uint32_t bits) override { if (!vc) return false; vc.allowedOrientations = bits; return true; }
    bool SetKeepAwake(bool on) override { return apple::SetKeepAwake(on); }
    bool OpenSettings() override { return apple::OpenSettings(); }
    bool ShareText(const std::string& t, const std::string& subject) override { return apple::ShareText(t, subject, vc); }
    bool ShowKeyboard(bool on) override { return vc && [vc showKeyboard:on ? YES : NO]; }
    bool SetKeyboardKind(mobile::KeyboardKind k) override { if (!vc) return false; [vc setKeyboardKind:(int)k]; return true; }
    bool PostNotification(const mobile::Notification& n, int delaySeconds) override { return apple::PostNotification(n, delaySeconds); }
    bool CancelNotification(const std::string& id) override { return apple::CancelNotification(id); }
    bool OpenUrl(const std::string& url) override { return apple::OpenUrl(url); }
    bool PickPhoto() override { return apple::PickPhoto(vc); }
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
    bool presented = false;   // PresentPixels drew a frame during this display-link tick
    BundleAssetReader* assets = nullptr;   // the bundle as the engine's asset reader (kept for the whole process)
    Paths::Env env;                        // the sandbox home for Paths' iOS folders
};
App& TheApp() { static App a; return a; }

void DeviceChanged() { if (TheApp().backend) TheApp().backend->RefreshDevice(); }

} // namespace

void SetGame(std::unique_ptr<IosGame> game) { TheApp().game = std::move(game); }

IosBackend* AppBackend() { return TheApp().backend; }

bool AppStart(void* layer, void* viewController) {
    App& a = TheApp();
    if (a.started) return true;
    a.host.layer = layer;
    a.host.vc = (__bridge OkayViewController*)viewController;
    // The phone's own HTTPS (NSURLSession) and Keychain for saved sign-ins, before anything can sign in; the notification
    // delegate, so a tap reaches the game (apple::InstallNotificationDelegate says why the app delegate should call it first).
    apple::InstallNetAndSecrets();
    apple::InstallNotificationDelegate();
    IosBackend& b = a.Backend();
    if (a.game) b.SetWindowInPoints(a.game->WindowInPoints());   // before the first layout reaches the backend
    b.Init(platform::InitFlags());
    // The engine's shared mobile layer: folders, shipped files, the hardware probe, the services seam, the device status.
    a.env = SandboxEnv(apple::Home());
    Paths::SetEnvOverride(&a.env);
    if (!a.assets) a.assets = new BundleAssetReader(apple::ResourceRoot());
    Paths::SetAssetReader(a.assets);
    hw::SetPlatformProbe(&apple::Probe);   // before the first hw::Current()
    mobile::SetServices(&b.Services());
    b.RefreshDevice();
    apple::WatchDevice(&DeviceChanged);
    apple::StartGamepads(&b);
    a.window = b.MakeWindow(platform::WindowDesc());
    a.device = rhi::CreateMetalDevice(nullptr, layer);
    if (!a.device) { b.ShowErrorBox("OkaySpace", "This device has no Metal GPU.", nullptr); return false; }
    int w = 0, h = 0; a.window->GetDrawableSize(w, h);   // pixels (a window in points has its frame at the screen's pixels)
    a.swap = a.device->CreateSwapChain(w > 0 ? w : 1, h > 0 ? h : 1);
    if (!a.game) { b.ShowErrorBox("OkaySpace", "No game was given to the iOS shell (okay::ios::SetGame).", nullptr); return false; }
    if (!a.game->Start(b, *a.window, *a.device)) return false;
    a.started = true;
    if (b.Life().ShouldRender()) [a.host.vc startFrames];
    return true;
}

void AppFrame(double dt) {
    App& a = TheApp();
    if (!a.started || !a.backend || !a.backend->Life().ShouldRender()) return;
    int w = 0, h = 0; a.window->GetDrawableSize(w, h);
    int sw = 0, sh = 0;
    rhi::TextureHandle bb = a.device->BackBuffer(a.swap);
    if (a.device->TextureSize(bb, sw, sh) && (sw != w || sh != h) && w > 0 && h > 0) a.device->ResizeSwapChain(a.swap, w, h);
    a.device->BeginFrame();
    a.presented = false;
    a.game->Frame(dt);
    // A game whose frames come only through PresentPixels (the OkaySpace app) and that sent none (nothing changed on its screen):
    // the screen keeps the last frame, and no GPU work is done for it.
    if (a.presented || !a.game->PresentsOnlyChangedFrames()) a.device->Present(a.swap);
    a.device->EndFrame();
}

void AppLifecycle(UiEvent e) {
    App& a = TheApp();
    IosBackend& b = a.Backend();
    const std::vector<platform::EventType> ev = b.PushLifecycle(e);   // the game loop reads them (AppRunState, mobile::OnPlatformEvent)
    if (a.started) {
        if (b.Life().ShouldRender()) [a.host.vc startFrames];
        else [a.host.vc stopFrames];   // no GPU work in the background
    }
    for (platform::EventType t : ev)
        if (t == platform::EventType::AppTerminating && a.game) {
            a.game->Frame(0.0);   // one last frame: the game sees AppTerminating and Quit and saves (no frame follows)
            a.game->Stop();
            a.started = false;
        }
}

bool AppleHost::PresentPixels(const std::uint8_t* rgba, int w, int h) {
    App& a = TheApp();
    if (!a.device || !a.swap) return false;
    if (!a.blit.Ready() && !a.blit.Init(*a.device)) return false;
    const bool ok = a.blit.Draw(a.device->BackBuffer(a.swap), rgba, w, h);   // AppFrame presents it after the game's frame
    if (ok) a.presented = true;
    return ok;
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
