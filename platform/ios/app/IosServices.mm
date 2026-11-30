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
#import <CoreBluetooth/CoreBluetooth.h>
#import <CoreHaptics/CoreHaptics.h>
#import <CoreLocation/CoreLocation.h>
#import <CoreMotion/CoreMotion.h>
#import <Metal/Metal.h>
#import <Network/Network.h>
#import <Photos/Photos.h>
#import <UIKit/UIKit.h>
#import <UserNotifications/UserNotifications.h>

#include "IosAppleGlue.h"

#include <sys/utsname.h>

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

// The Bluetooth prompt answers through the central manager's state callback.
@interface OkayBluetoothAsker : NSObject <CBCentralManagerDelegate>
@property(strong, nonatomic) CBCentralManager* manager;
@property(copy, nonatomic) void (^done)(void);
@end
@implementation OkayBluetoothAsker
- (void)centralManagerDidUpdateState:(CBCentralManager*)central {
    (void)central;
    if (CBManager.authorization == CBManagerAuthorizationNotDetermined || !self.done) return;
    void (^d)(void) = self.done;
    self.done = nil;
    d();
}
@end

// The share sheet's item: the text for every target, the subject for those that use one.
@interface OkayShareItem : NSObject <UIActivityItemSource>
@property(copy, nonatomic) NSString* text;
@property(copy, nonatomic) NSString* subject;
@end
@implementation OkayShareItem
- (id)activityViewControllerPlaceholderItem:(UIActivityViewController*)c { (void)c; return self.text ?: @""; }
- (id)activityViewController:(UIActivityViewController*)c itemForActivityType:(UIActivityType)t { (void)c; (void)t; return self.text; }
- (NSString*)activityViewController:(UIActivityViewController*)c subjectForActivityType:(UIActivityType)t { (void)c; (void)t; return self.subject ?: @""; }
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
CbStatus Cb(CBManagerAuthorization s) {
    switch (s) {
        case CBManagerAuthorizationRestricted: return CbStatus::Restricted;
        case CBManagerAuthorizationDenied: return CbStatus::Denied;
        case CBManagerAuthorizationAllowedAlways: return CbStatus::AllowedAlways;
        default: return CbStatus::NotDetermined;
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
std::atomic<int> g_notify{(int)PermissionStatus::NotDetermined};
void RefreshNotify() {
    [[UNUserNotificationCenter currentNotificationCenter] getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* s) {
        g_notify.store((int)FromUn(Un(s.authorizationStatus)));
    }];
}

// The network path, kept current by a monitor on its own queue.
std::atomic<int> g_net{(int)NetPath::Unknown};
void (*g_netChanged)() = nullptr;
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
        if (g_net.exchange((int)p) != (int)p && g_netChanged) {
            void (*cb)() = g_netChanged;
            dispatch_async(dispatch_get_main_queue(), ^{ cb(); });
        }
    });
    nw_path_monitor_start(monitor);
}

OkayLocationAsker* Asker() { static OkayLocationAsker* a = [OkayLocationAsker new]; return a; }
OkayBluetoothAsker* BtAsker() { static OkayBluetoothAsker* a = [OkayBluetoothAsker new]; return a; }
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

CHHapticEngine* HapticEngine() {
    static CHHapticEngine* engine = nil;
    if (![CHHapticEngine capabilitiesForHardware].supportsHaptics) return nil;
    NSError* e = nil;
    if (!engine) { engine = [[CHHapticEngine alloc] initAndReturnError:&e]; engine.autoShutdownEnabled = YES; }
    if (!engine || ![engine startAndReturnError:&e]) return nil;
    return engine;
}
id<CHHapticPatternPlayer>& CurrentPlayer() { static id<CHHapticPatternPlayer> p = nil; return p; }

bool HasHaptics() { return true; }   // impact taps work on every iPhone with a Taptic Engine; Core Haptics is checked when used

void PlayHaptics(const std::vector<HapticPlan>& plan) {
    // Taps (UIImpactFeedbackGenerator) at their times; the continuous steps as one Core Haptics pattern, each at its relative time.
    NSMutableArray<CHHapticEvent*>* events = [NSMutableArray array];
    for (const HapticPlan& h : plan) {
        if (!h.continuous) {
            UIImpactFeedbackStyle st = h.style == ImpactStyle::Light ? UIImpactFeedbackStyleLight
                                     : h.style == ImpactStyle::Heavy ? UIImpactFeedbackStyleHeavy : UIImpactFeedbackStyleMedium;
            const CGFloat intensity = h.intensity;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)h.atMs * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
                UIImpactFeedbackGenerator* g = [[UIImpactFeedbackGenerator alloc] initWithStyle:st];
                [g prepare];
                [g impactOccurredWithIntensity:intensity];
            });
            continue;
        }
        CHHapticEventParameter* in = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:h.intensity];
        CHHapticEventParameter* sh = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:h.sharpness];
        [events addObject:[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[in, sh]
                                                      relativeTime:h.atMs / 1000.0 duration:h.seconds]];
    }
    if (events.count == 0) return;
    CHHapticEngine* engine = HapticEngine();
    if (!engine) return;
    NSError* e = nil;
    CHHapticPattern* pat = [[CHHapticPattern alloc] initWithEvents:events parameters:@[] error:&e];
    id<CHHapticPatternPlayer> player = pat ? [engine createPlayerWithPattern:pat error:&e] : nil;
    [player startAtTime:CHHapticTimeImmediate error:&e];
    CurrentPlayer() = player;
}

void StopHaptics() {
    NSError* e = nil;
    [CurrentPlayer() stopAtTime:CHHapticTimeImmediate error:&e];
    CurrentPlayer() = nil;
}

PermissionStatus PermissionNow(Permission p) {
    switch (p) {
        case Permission::Camera: return FromAv(Av([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]));
        case Permission::Microphone: return FromAv(Av([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]));
        case Permission::Location: return FromCl(Cl([CLLocationManager new].authorizationStatus));
        case Permission::Notifications: RefreshNotify(); return (PermissionStatus)g_notify.load();
        case Permission::Photos: return FromPh(Ph([PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelReadWrite]));
        case Permission::Motion:
            if (![CMMotionActivityManager isActivityAvailable]) return PermissionStatus::Restricted;   // no motion coprocessor
            return FromCm(Cm([CMMotionActivityManager authorizationStatus]));
        case Permission::Bluetooth: return FromCb(Cb(CBManager.authorization));
        case Permission::Count: break;
    }
    return PermissionStatus::Restricted;
}

bool HasUsageKey(Permission p) {
    const char* k = mobile::IosUsageKey(p);
    if (!k || !k[0]) return true;
    id v = [[NSBundle mainBundle] objectForInfoDictionaryKey:[NSString stringWithUTF8String:k]];
    return [v isKindOfClass:[NSString class]] && [(NSString*)v length] > 0;
}

void RequestPermission(Permission p, std::function<void(PermissionStatus)> done) {
    switch (p) {
        case Permission::Camera:
        case Permission::Microphone: {
            AVMediaType t = p == Permission::Camera ? AVMediaTypeVideo : AVMediaTypeAudio;
            [AVCaptureDevice requestAccessForMediaType:t completionHandler:^(BOOL granted) {
                OnMain(done, granted ? PermissionStatus::Granted : PermissionStatus::DeniedAlways);
            }];
            return;
        }
        case Permission::Location: {
            OkayLocationAsker* a = Asker();
            if (!a.manager) { a.manager = [CLLocationManager new]; a.manager.delegate = a; }
            a.done = ^(CLAuthorizationStatus s) { OnMain(done, FromCl(Cl(s))); };
            [a.manager requestWhenInUseAuthorization];
            return;
        }
        case Permission::Bluetooth: {
            // CoreBluetooth asks the first time a manager is made; its state callback comes after the answer.
            OkayBluetoothAsker* a = BtAsker();
            a.done = ^{ OnMain(done, FromCb(Cb(CBManager.authorization))); };
            a.manager = [[CBCentralManager alloc] initWithDelegate:a queue:dispatch_get_main_queue()];
            return;
        }
        case Permission::Notifications:
            [[UNUserNotificationCenter currentNotificationCenter]
                requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge)
                              completionHandler:^(BOOL granted, NSError* error) {
                                  (void)error;
                                  const PermissionStatus s = granted ? PermissionStatus::Granted : PermissionStatus::DeniedAlways;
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
    OnMain(done, PermissionStatus::Restricted);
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
        case NSProcessInfoThermalStateFair: r.thermal = hw::ThermalState::Fair; break;
        case NSProcessInfoThermalStateSerious: r.thermal = hw::ThermalState::Serious; break;
        case NSProcessInfoThermalStateCritical: r.thermal = hw::ThermalState::Critical; break;
        default: r.thermal = hw::ThermalState::Nominal; break;
    }
    r.lowPower = [NSProcessInfo processInfo].lowPowerModeEnabled;
    StartNetMonitor();
    r.net = (NetPath)g_net.load();
    r.languages = Locales();
    return r;
}

bool SetKeepAwake(bool on) { [UIApplication sharedApplication].idleTimerDisabled = on ? YES : NO; return true; }

bool OpenSettings() {
    NSURL* url = [NSURL URLWithString:UIApplicationOpenSettingsURLString];
    if (!url) return false;
    [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
    return true;
}

bool ShareText(const std::string& text, const std::string& subject, UIViewController* from) {
    if (!from) return false;
    OkayShareItem* item = [OkayShareItem new];   // gives the text, and the subject to targets that use one (Mail)
    item.text = [NSString stringWithUTF8String:text.c_str()];
    item.subject = [NSString stringWithUTF8String:subject.c_str()];
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[item] applicationActivities:nil];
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

std::string Home() { NSString* h = NSHomeDirectory(); return h ? std::string([h UTF8String]) : std::string(); }

void Probe(hw::Snapshot& snap) {
    DeviceFacts f;
    UIDevice* d = [UIDevice currentDevice];
    f.pad = d.userInterfaceIdiom == UIUserInterfaceIdiomPad;
    struct utsname u;
    if (uname(&u) == 0) f.machine = u.machine;
    const CGRect nb = [UIScreen mainScreen].nativeBounds;
    f.nativeW = (int)nb.size.width; f.nativeH = (int)nb.size.height;
    UIWindow* w = nil;
    for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
        if ([sc isKindOfClass:[UIWindowScene class]]) { w = ((UIWindowScene*)sc).windows.firstObject; break; }
    f.notch = w && w.safeAreaInsets.top > 24.0;
    id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
    if (gpu) f.gpuName = [gpu.name UTF8String];
    f.ramBytes = [NSProcessInfo processInfo].physicalMemory;
    f.cores = (int)[NSProcessInfo processInfo].activeProcessorCount;
    f.osVersion = [d.systemVersion UTF8String];
    FillSnapshot(snap, f);
    snap.power = ToPower(ReadDevice());
}

void WatchDevice(void (*changed)()) {
    static bool once = false;
    if (once || !changed) return;
    once = true;
    [UIDevice currentDevice].batteryMonitoringEnabled = YES;
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    for (NSNotificationName n in @[UIDeviceBatteryStateDidChangeNotification, UIDeviceBatteryLevelDidChangeNotification,
                                   NSProcessInfoThermalStateDidChangeNotification, NSProcessInfoPowerStateDidChangeNotification])
        [nc addObserverForName:n object:nil queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) { changed(); }];
    g_netChanged = changed;
    StartNetMonitor();
}

std::string ResourceRoot() { NSString* p = [NSBundle mainBundle].resourcePath; return p ? std::string([p UTF8String]) : std::string(); }

std::vector<std::string> Locales() {
    std::vector<std::string> v;
    for (NSString* l in [NSLocale preferredLanguages]) v.push_back([l UTF8String]);
    if (v.empty()) v.push_back("en-US");
    return v;
}

} // namespace okay::ios::apple
