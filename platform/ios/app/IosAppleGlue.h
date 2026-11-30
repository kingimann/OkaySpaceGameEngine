// Private Objective-C++ declarations shared by the iOS app shell's .mm files. Apple headers allowed (this header is only
// included by .mm files). WRITTEN, NOT COMPILED (no Mac here).
#pragma once
#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include "IosApp.hpp"
#include "okay/Platform/PullAudio.hpp"

/// The view controller (IosViewController.mm): a CAMetalLayer-backed view, the display link, touches, keys, layout.
@interface OkayViewController : UIViewController <UIKeyInput>
@property(nonatomic) uint8_t allowedOrientations;   // IosDisplay.hpp bits
- (CAMetalLayer*)metalLayer;
- (void)startFrames;
- (void)stopFrames;
- (void)setPreferredFps:(int)fps;
- (void)showKeyboard:(BOOL)show;
@end

namespace okay::ios::apple {

// IosAudio.mm: the RemoteIO output unit as the pull audio device's host.
platform::PullAudioHost* AudioOutput();

// IosGamepads.mm: GameController notifications (connect / disconnect) and the per-frame read of every pad.
void StartGamepads(IosBackend* backend);
void PollGamepads(IosBackend* backend);

// IosServices.mm: the services behind IosHost (haptics, permissions, device status, settings, sharing, clipboard).
void PlayHaptic(const HapticPlan& plan);
PermissionStatus PermissionNow(Permission p);
bool HasUsageKey(Permission p);
void RequestPermission(Permission p, std::function<void(PermissionStatus)> done);
DeviceReport ReadDevice();
void SetKeepAwake(bool on);
bool OpenSettings();
bool ShareText(const std::string& text, UIViewController* from);
bool SetClipboard(const std::string& text);
std::string GetClipboard();
void ShowMessage(const std::string& title, const std::string& text, UIViewController* from);
ContainerRoots Roots();
std::string ResourceRoot();
std::vector<std::string> Locales();

} // namespace okay::ios::apple
