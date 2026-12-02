// Private Objective-C++ declarations shared by the iOS app shell's .mm files. Apple headers allowed (this header is only
// included by .mm files). WRITTEN, NOT COMPILED (no Mac here).
#pragma once
#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include "IosApp.hpp"
#include "okay/Platform/PullAudio.hpp"

/// The view controller (IosViewController.mm): a CAMetalLayer-backed view, the display link, touches, keys, layout.
@interface OkayViewController : UIViewController <UIKeyInput>
@property(nonatomic) uint32_t allowedOrientations;   // okay::mobile::OrientationBits
- (CAMetalLayer*)metalLayer;
- (void)startFrames;
- (void)stopFrames;
- (void)setPreferredFps:(int)fps;
- (BOOL)showKeyboard:(BOOL)show;
- (void)setKeyboardKind:(int)kind;   // okay::mobile::KeyboardKind: the UITextInputTraits the keyboard is shown with
@end

namespace okay::ios::apple {

// IosAudio.mm: the RemoteIO output unit as the pull audio device's host.
platform::PullAudioHost* AudioOutput();

// IosGamepads.mm: GameController notifications (connect / disconnect) and the per-frame read of every pad.
void StartGamepads(IosBackend* backend);
void PollGamepads(IosBackend* backend);

// IosServices.mm: what IosHost and the mobile services seam call (haptics, permissions, device status and the hardware
// probe, settings, sharing, clipboard, alerts, folders).
bool HasHaptics();
void PlayHaptics(const std::vector<HapticPlan>& plan);
void StopHaptics();
PermissionStatus PermissionNow(Permission p);
bool HasUsageKey(Permission p);
void RequestPermission(Permission p, std::function<void(PermissionStatus)> done);
DeviceReport ReadDevice();
/// hw::SetPlatformProbe's function: the device, memory, core and OS facts (IosDevice.hpp FillSnapshot) plus the power facts.
void Probe(hw::Snapshot& s);
/// Call `changed` on the main thread when the battery, thermal, Low Power Mode or network state changes.
void WatchDevice(void (*changed)());
bool SetKeepAwake(bool on);
bool OpenSettings();
bool ShareText(const std::string& text, const std::string& subject, UIViewController* from);
bool SetClipboard(const std::string& text);
std::string GetClipboard();
void ShowMessage(const std::string& title, const std::string& text, UIViewController* from);
std::string Home();
std::string ResourceRoot();
std::vector<std::string> Locales();

// IosServices.mm, the phone services: HTTPS on NSURLSession (okay::http::PlatformClient), saved secrets in the Keychain
// (okay::account::detail::PlatformSecretStore), local notifications (UNUserNotificationCenter) and opening a link.
/// Install the HTTP client and the secret store (IosHost.mm AppStart; best before anything signs in).
void InstallNetAndSecrets();
/// Make our UNUserNotificationCenter delegate the center's delegate, so a tap reaches mobile::PostNotificationOpened. Apple asks
/// for this before application:didFinishLaunchingWithOptions: returns; AppStart calls it too (later), so a tap that launched
/// the app may be missed until the app delegate calls it first.
void InstallNotificationDelegate();
bool PostNotification(const mobile::Notification& n, int delaySeconds);
bool CancelNotification(const std::string& id);
bool OpenUrl(const std::string& url);
/// The system photo picker (PHPickerViewController, one image; no Photos permission is needed for it). The picked photo is
/// written as a JPEG (quality 0.8, its long side at most 2048 points) into the app's temporary folder and handed to
/// mobile::PostPickedPhoto on the main thread ("" when the person cancelled or it could not be read).
bool PickPhoto(UIViewController* from);

} // namespace okay::ios::apple
