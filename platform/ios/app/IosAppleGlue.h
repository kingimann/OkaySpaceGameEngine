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

} // namespace okay::ios::apple
