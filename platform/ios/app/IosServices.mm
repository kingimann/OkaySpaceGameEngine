// The iOS services behind IosHost: haptics, permissions, battery / thermal / network / language, keep the screen on, open
// Settings, share text, the clipboard, alerts and the app's folders. Each Apple status is converted by NAME into the
// pure mirrors (IosPermissions.hpp, IosDevice.hpp: the mapping to engine values is tested on Linux). Objective-C++ with ARC.
// WRITTEN, NOT COMPILED (no Mac here); never run on a device.
//
// Written from Apple's documentation: UIImpactFeedbackGenerator (initWithStyle:, prepare, impactOccurredWithIntensity:),
// CHHapticEngine / CHHapticEvent / CHHapticPattern (capabilitiesForHardware.supportsHaptics), AVCaptureDevice
// (authorizationStatusForMediaType:, requestAccessForMediaType:completionHandler:), CLLocationManager
// (authorizationStatus, requestWhenInUseAuthorization, requestAlwaysAuthorization, locationManagerDidChangeAuthorization:),
// UNUserNotificationCenter (getNotificationSettingsWithCompletionHandler:, requestAuthorizationWithOptions:completionHandler:),
// PHPhotoLibrary (authorizationStatusForAccessLevel:, requestAuthorizationForAccessLevel:handler:), CMMotionActivityManager
// (authorizationStatus; queryActivityStartingFromDate:... prompts), UIDevice (batteryMonitoringEnabled, batteryState,
// batteryLevel), NSProcessInfo (thermalState, lowPowerModeEnabled), Network framework (nw_path_monitor_create,
// nw_path_get_status, nw_path_uses_interface_type), NSLocale.preferredLanguages, UIApplication (idleTimerDisabled,
// openURL:options:completionHandler:, UIApplicationOpenSettingsURLString), UIActivityViewController (and its
// popoverPresentationController on iPad), UIPasteboard, UIAlertController, NSFileManager URLsForDirectory:inDomains:,
// NSBundle (resourcePath, objectForInfoDictionaryKey:). No other project's code.
#import <AVFoundation/AVFoundation.h>
#import <CoreHaptics/CoreHaptics.h>
#import <CoreLocation/CoreLocation.h>
#import <CoreMotion/CoreMotion.h>
#import <Network/Network.h>
#import <Photos/Photos.h>
#import <UIKit/UIKit.h>
#import <UserNotifications/UserNotifications.h>

#include "IosAppleGlue.h"

#include <atomic>

// The location prompt answers through a delegate.
@interface OkayLocationAsker : NSObject <CLLocationManagerDelegate>
@property(strong, nonatomic) CLLocationManager* manager;
@property(nonatomic) BOOL always;
@property(copy, nonatomic) void (^done)(CLAuthorizationStatus);
@end
@implementation OkayLocationAsker
- (void)locationManagerDidChangeAuthorization:(CLLocationManager*)m {
    if (m.authorizationStatus == kCLAuthorizationStatusNotDetermined || !self.done) return;
    void (^d)(CLAuthorizationStatus) = self.done;
    self.done = nil;
    d(m.authorizationStatus);
}
@end

namespace okay::ios::apple {
namespace {

ClStatus Cl(CLAuthorizationStatus s) {
    switch (s) {
        case kCLAuthorizationStatusRestricted: return ClStatus::Restricted;
        case kCLAuthorizationStatusDenied: return ClStatus::Denied;
        case kCLAuthorizationStatusAuthorizedAlways: return ClStatus::AuthorizedAlways;
        case kCLAuthorizationStatusAuthorizedWhenInUse: return ClStatus::AuthorizedWhenInUse;
        default: return ClStatus::NotDetermined;
    }
}
AvStatus Av(AVAuthorizationStatus s) {
    switch (s) {
        case AVAuthorizationStatusRestricted: return AvStatus::Restricted;
        case AVAuthorizationStatusDenied: return AvStatus::Denied;
        case AVAuthorizationStatusAuthorized: return AvStatus::Authorized;
        default: return AvStatus::NotDetermined;
    }
}
PhStatus Ph(PHAuthorizationStatus s) {
    switch (s) {
        case PHAuthorizationStatusRestricted: return PhStatus::Restricted;
        case PHAuthorizationStatusDenied: return PhStatus::Denied;
        case PHAuthorizationStatusAuthorized: return PhStatus::Authorized;
        case PHAuthorizationStatusLimited: return PhStatus::Limited;
        default: return PhStatus::NotDetermined;
    }
}
UnStatus Un(UNAuthorizationStatus s) {
    switch (s) {
        case UNAuthorizationStatusDenied: return UnStatus::Denied;
        case UNAuthorizationStatusAuthorized: return UnStatus::Authorized;
        case UNAuthorizationStatusProvisional: return UnStatus::Provisional;
        case UNAuthorizationStatusEphemeral: return UnStatus::Ephemeral;
        default: return UnStatus::NotDetermined;
    }
}
CmStatus Cm(CMAuthorizationStatus s) {
    switch (s) {
        case CMAuthorizationStatusRestricted: return CmStatus::Restricted;
        case CMAuthorizationStatusDenied: return CmStatus::Denied;
        case CMAuthorizationStatusAuthorized: return CmStatus::Authorized;
        default: return CmStatus::NotDetermined;
    }
}

// The notification status only comes back asynchronously; the last answer is kept (refreshed on every ask).
std::atomic<int> g_notify{(int)PermissionStatus::NotAsked};
void RefreshNotify() {
    [[UNUserNotificationCenter currentNotificationCenter] getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* s) {
        g_notify.store((int)FromUn(Un(s.authorizationStatus)));
    }];
}

// The network path, kept current by a monitor on its own queue.
std::atomic<int> g_net{(int)NetPath::Unknown};
void StartNetMonitor() {
    static nw_path_monitor_t monitor = nullptr;
    if (monitor) return;
    monitor = nw_path_monitor_create();
    nw_path_monitor_set_queue(monitor, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    nw_path_monitor_set_update_handler(monitor, ^(nw_path_t path) {
        NetPath p = NetPath::None;
        if (nw_path_get_status(path) == nw_path_status_satisfied) {
            if (nw_path_uses_interface_type(path, nw_interface_type_wifi)) p = NetPath::Wifi;
            else if (nw_path_uses_interface_type(path, nw_interface_type_cellular)) p = NetPath::Cellular;
            else if (nw_path_uses_interface_type(path, nw_interface_type_wired)) p = NetPath::Wired;
            else p = NetPath::Other;
        }
        g_net.store((int)p);
    });
    nw_path_monitor_start(monitor);
}

OkayLocationAsker* Asker() { static OkayLocationAsker* a = [OkayLocationAsker new]; return a; }
CMMotionActivityManager* Motion() { static CMMotionActivityManager* m = [CMMotionActivityManager new]; return m; }

void OnMain(std::function<void(PermissionStatus)> done, PermissionStatus s) {
    if (!done) return;
    dispatch_async(dispatch_get_main_queue(), ^{ done(s); });
}

UIViewController* Top(UIViewController* vc) {
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

} // namespace

void PlayHaptic(const HapticPlan& plan) {
    if (!plan.continuous) {
        UIImpactFeedbackStyle st = UIImpactFeedbackStyleMedium;
        switch (plan.style) {
            case ImpactStyle::Light: st = UIImpactFeedbackStyleLight; break;
            case ImpactStyle::Medium: st = UIImpactFeedbackStyleMedium; break;
            case ImpactStyle::Heavy: st = UIImpactFeedbackStyleHeavy; break;
            case ImpactStyle::Soft: st = UIImpactFeedbackStyleSoft; break;
            case ImpactStyle::Rigid: st = UIImpactFeedbackStyleRigid; break;
        }
        UIImpactFeedbackGenerator* g = [[UIImpactFeedbackGenerator alloc] initWithStyle:st];
        [g prepare];
        [g impactOccurredWithIntensity:plan.intensity];
        return;
    }
    if (![CHHapticEngine capabilitiesForHardware].supportsHaptics) return;
    static CHHapticEngine* engine = nil;
    NSError* e = nil;
    if (!engine) { engine = [[CHHapticEngine alloc] initAndReturnError:&e]; engine.autoShutdownEnabled = YES; }
    if (!engine || ![engine startAndReturnError:&e]) return;
    CHHapticEventParameter* in = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:plan.intensity];
    CHHapticEventParameter* sh = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:plan.sharpness];
    CHHapticEvent* ev = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[in, sh] relativeTime:0 duration:plan.seconds];
    CHHapticPattern* pat = [[CHHapticPattern alloc] initWithEvents:@[ev] parameters:@[] error:&e];
    id<CHHapticPatternPlayer> player = pat ? [engine createPlayerWithPattern:pat error:&e] : nil;
    [player startAtTime:CHHapticTimeImmediate error:&e];
}

PermissionStatus PermissionNow(Permission p) {
    switch (p) {
        case Permission::Camera: return FromAv(Av([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]));
        case Permission::Microphone: return FromAv(Av([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]));
        case Permission::Location: return FromCl(Cl([CLLocationManager new].authorizationStatus), false);
        case Permission::LocationAlways: return FromCl(Cl([CLLocationManager new].authorizationStatus), true);
        case Permission::Notifications: RefreshNotify(); return (PermissionStatus)g_notify.load();
        case Permission::Photos: return FromPh(Ph([PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelReadWrite]));
        case Permission::Motion:
            if (![CMMotionActivityManager isActivityAvailable]) return PermissionStatus::Unavailable;
            return FromCm(Cm([CMMotionActivityManager authorizationStatus]));
        case Permission::Count: break;
    }
    return PermissionStatus::Unavailable;
}

bool HasUsageKey(Permission p) {
    const char* k = UsageKey(p);
    if (!k[0]) return true;
    id v = [[NSBundle mainBundle] objectForInfoDictionaryKey:[NSString stringWithUTF8String:k]];
    return [v isKindOfClass:[NSString class]] && [(NSString*)v length] > 0;
}

void RequestPermission(Permission p, std::function<void(PermissionStatus)> done) {
    switch (p) {
        case Permission::Camera:
        case Permission::Microphone: {
            AVMediaType t = p == Permission::Camera ? AVMediaTypeVideo : AVMediaTypeAudio;
            [AVCaptureDevice requestAccessForMediaType:t completionHandler:^(BOOL granted) {
                OnMain(done, granted ? PermissionStatus::Granted : PermissionStatus::Denied);
            }];
            return;
        }
        case Permission::Location:
        case Permission::LocationAlways: {
            OkayLocationAsker* a = Asker();
            if (!a.manager) { a.manager = [CLLocationManager new]; a.manager.delegate = a; }
            const bool always = p == Permission::LocationAlways;
            a.done = ^(CLAuthorizationStatus s) { OnMain(done, FromCl(Cl(s), always)); };
            if (always) [a.manager requestAlwaysAuthorization];
            else [a.manager requestWhenInUseAuthorization];
            return;
        }
        case Permission::Notifications:
            [[UNUserNotificationCenter currentNotificationCenter]
                requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge)
                              completionHandler:^(BOOL granted, NSError* error) {
                                  (void)error;
                                  const PermissionStatus s = granted ? PermissionStatus::Granted : PermissionStatus::Denied;
                                  g_notify.store((int)s);
                                  OnMain(done, s);
                              }];
            return;
        case Permission::Photos:
            [PHPhotoLibrary requestAuthorizationForAccessLevel:PHAccessLevelReadWrite handler:^(PHAuthorizationStatus s) {
                OnMain(done, FromPh(Ph(s)));
            }];
            return;
        case Permission::Motion: {
            // Core Motion asks the first time activity data is read; a one-second query is enough to show the prompt.
            NSDate* now = [NSDate date];
            [Motion() queryActivityStartingFromDate:[now dateByAddingTimeInterval:-1] toDate:now toQueue:[NSOperationQueue mainQueue]
                                       withHandler:^(NSArray<CMMotionActivity*>* acts, NSError* error) {
                                           (void)acts; (void)error;
                                           OnMain(done, FromCm(Cm([CMMotionActivityManager authorizationStatus])));
                                       }];
            return;
        }
        case Permission::Count: break;
    }
    OnMain(done, PermissionStatus::Unavailable);
}

DeviceReport ReadDevice() {
    DeviceReport r;
    UIDevice* d = [UIDevice currentDevice];
    d.batteryMonitoringEnabled = YES;
    switch (d.batteryState) {
        case UIDeviceBatteryStateUnplugged: r.battery = BatteryState::Unplugged; break;
        case UIDeviceBatteryStateCharging: r.battery = BatteryState::Charging; break;
        case UIDeviceBatteryStateFull: r.battery = BatteryState::Full; break;
        default: r.battery = BatteryState::Unknown; break;
    }
    r.batteryLevel = d.batteryLevel;
    switch ([NSProcessInfo processInfo].thermalState) {
        case NSProcessInfoThermalStateFair: r.thermal = Thermal::Fair; break;
        case NSProcessInfoThermalStateSerious: r.thermal = Thermal::Serious; break;
        case NSProcessInfoThermalStateCritical: r.thermal = Thermal::Critical; break;
        default: r.thermal = Thermal::Nominal; break;
    }
    r.lowPower = [NSProcessInfo processInfo].lowPowerModeEnabled;
    StartNetMonitor();
    r.net = (NetPath)g_net.load();
    r.languages = Locales();
    return r;
}

void SetKeepAwake(bool on) { [UIApplication sharedApplication].idleTimerDisabled = on ? YES : NO; }

bool OpenSettings() {
    NSURL* url = [NSURL URLWithString:UIApplicationOpenSettingsURLString];
    if (!url) return false;
    [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
    return true;
}

bool ShareText(const std::string& text, UIViewController* from) {
    if (!from) return false;
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[[NSString stringWithUTF8String:text.c_str()]]
                                                                    applicationActivities:nil];
    UIViewController* top = Top(from);
    a.popoverPresentationController.sourceView = top.view;   // iPad shows it as a popover and needs an anchor
    a.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(top.view.bounds), CGRectGetMidY(top.view.bounds), 1, 1);
    [top presentViewController:a animated:YES completion:nil];
    return true;
}

bool SetClipboard(const std::string& text) { [UIPasteboard generalPasteboard].string = [NSString stringWithUTF8String:text.c_str()]; return true; }
std::string GetClipboard() {
    NSString* s = [UIPasteboard generalPasteboard].string;   // iOS shows its "pasted from" banner here
    return s ? std::string([s UTF8String]) : std::string();
}

void ShowMessage(const std::string& title, const std::string& text, UIViewController* from) {
    if (!from) return;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithUTF8String:title.c_str()]
                                                               message:[NSString stringWithUTF8String:text.c_str()]
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [Top(from) presentViewController:a animated:YES completion:nil];
}

ContainerRoots Roots() {
    ContainerRoots r;
    NSFileManager* fm = [NSFileManager defaultManager];
    NSURL* support = [[fm URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask] firstObject];
    NSURL* caches = [[fm URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask] firstObject];
    if (support) r.applicationSupport = [support.path UTF8String];
    if (caches) r.caches = [caches.path UTF8String];
    r.tmp = [NSTemporaryDirectory() UTF8String];
    return r;
}

std::string ResourceRoot() { NSString* p = [NSBundle mainBundle].resourcePath; return p ? std::string([p UTF8String]) : std::string(); }

std::vector<std::string> Locales() {
    std::vector<std::string> v;
    for (NSString* l in [NSLocale preferredLanguages]) v.push_back([l UTF8String]);
    if (v.empty()) v.push_back("en-US");
    return v;
}

} // namespace okay::ios::apple
