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
// NSBundle (resourcePath, objectForInfoDictionaryKey:). The phone services at the end were written from Apple's documentation
// of NSURLSession (sessionWithConfiguration:delegate:delegateQueue:, dataTaskWithRequest:, NSURLSessionTask.delegate (iOS 15),
// NSURLSessionDataDelegate URLSession:dataTask:didReceiveResponse:completionHandler: and URLSession:dataTask:didReceiveData:,
// NSURLSessionTaskDelegate URLSession:task:willPerformHTTPRedirection:newRequest:completionHandler: and
// URLSession:task:didCompleteWithError:), NSMutableURLRequest, NSHTTPURLResponse (allHeaderFields, valueForHTTPHeaderField:),
// the NSURLError codes, dispatch_semaphore, Keychain Services (SecItemAdd, SecItemCopyMatching, SecItemUpdate, SecItemDelete,
// kSecClassGenericPassword, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly, SecRandomCopyBytes), UNUserNotificationCenter
// (addNotificationRequest:withCompletionHandler:, removePendingNotificationRequestsWithIdentifiers:,
// removeDeliveredNotificationsWithIdentifiers:, UNUserNotificationCenterDelegate), UNMutableNotificationContent,
// UNTimeIntervalNotificationTrigger and UIApplication openURL:options:completionHandler:, and RFC 9110 / RFC 7232 for the
// ranges and conditional headers. The photo picker (PickPhoto) was written from Apple's documentation of PHPickerViewController,
// PHPickerConfiguration (filter, selectionLimit), PHPickerFilter imagesFilter, PHPickerViewControllerDelegate
// picker:didFinishPicking:, PHPickerResult itemProvider, NSItemProvider canLoadObjectOfClass: / loadObjectOfClass:completionHandler:,
// UIGraphicsImageRenderer and UIImageJPEGRepresentation. The platform's certificate checks are never changed (no authentication-challenge
// handler). No cipher of our own (CLAUDE.md rule 18): the Keychain keeps the secret. No other project's code.
#import <AVFoundation/AVFoundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <CoreHaptics/CoreHaptics.h>
#import <CoreLocation/CoreLocation.h>
#import <CoreMotion/CoreMotion.h>
#import <Metal/Metal.h>
#import <Network/Network.h>
#import <Photos/Photos.h>
#import <PhotosUI/PhotosUI.h>
#import <Security/Security.h>
#import <UIKit/UIKit.h>
#import <UserNotifications/UserNotifications.h>

#include "IosAppleGlue.h"
#include "okay/Platform/Account/AccountDetail.hpp"   // PlatformSecretStore
#include "okay/Platform/NativeHttp.hpp"              // PlatformClient, RequestOptions, ExResult
#include "okay/Platform/OwnHttp.hpp"                 // ParseHeaderLine (the pure part of our own client)

#include <sys/utsname.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <string>

// ---- HTTPS on NSURLSession: one request's state, shared by the waiting thread and the task's delegate ----
namespace okay::ios::apple::net {
struct HttpState {
    // Set before the task starts.
    const okay::http::RequestOptions* ro = nullptr;
    std::string outFile;
    bool toFile = false, head = false;
    std::uint64_t cap = 0;
    int maxRedirects = 10;
    // Written by the delegate (the session's queue; one callback at a time); read by the waiting thread after `done`.
    okay::http::ExResult r;
    std::ofstream file;
    bool writeFile = false;
    std::atomic<std::uint64_t> base{0};      // where the body starts in the file (a resume); the waiting thread reads it too
    int redirects = 0;
    long errCode = 0;
    std::string errText;
    std::atomic<std::uint64_t> got{0};       // body bytes so far (the waiting thread reports progress from it)
    std::atomic<std::uint64_t> total{0};
    std::atomic<bool> tooBig{false}, writeFailed{false};
    dispatch_semaphore_t done = nullptr;
};
} // namespace okay::ios::apple::net

@interface OkayHttpTaskDelegate : NSObject <NSURLSessionDataDelegate>
@property(nonatomic) okay::ios::apple::net::HttpState* state;
@end

@implementation OkayHttpTaskDelegate
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session; (void)task;
    okay::ios::apple::net::HttpState& st = *self.state;
    NSHTTPURLResponse* h = [response isKindOfClass:[NSHTTPURLResponse class]] ? (NSHTTPURLResponse*)response : nil;
    if (!h) { completionHandler(NSURLSessionResponseCancel); return; }
    const long status = (long)h.statusCode;
    st.r.status = status;
    st.r.answerStatus = status;
    std::string head = "HTTP/1.1 " + std::to_string(status) + " " +
                       std::string([[NSHTTPURLResponse localizedStringForStatusCode:h.statusCode] UTF8String] ?: "") + "\r\n";
    for (id k in h.allHeaderFields) {
        id v = h.allHeaderFields[k];
        if (![k isKindOfClass:[NSString class]] || ![v isKindOfClass:[NSString class]]) continue;
        head += std::string([(NSString*)k UTF8String] ?: "") + ": " + std::string([(NSString*)v UTF8String] ?: "") + "\r\n";
    }
    st.r.rawHead = head + "\r\n";
    if (NSString* e = [h valueForHTTPHeaderField:@"ETag"]) st.r.etag = [e UTF8String] ?: "";
    if (NSString* m = [h valueForHTTPHeaderField:@"Last-Modified"]) st.r.lastModified = [m UTF8String] ?: "";
    if (h.URL.absoluteString) st.r.finalUrl = [h.URL.absoluteString UTF8String] ?: "";
    if (status == 206) {   // "bytes A-B/N": the complete size
        NSString* cr = [h valueForHTTPHeaderField:@"Content-Range"];
        NSRange slash = cr ? [cr rangeOfString:@"/" options:NSBackwardsSearch] : NSMakeRange(NSNotFound, 0);
        if (slash.location != NSNotFound) st.total = (std::uint64_t)[[cr substringFromIndex:slash.location + 1] longLongValue];
    } else if (h.expectedContentLength > 0) {
        st.total = (std::uint64_t)h.expectedContentLength;
    }
    st.r.notModified = status == 304;
    if (st.toFile && !st.head && status != 304) {
        const bool ok = status == 200 || status == 206;
        if (ok || !st.ro->fileOnSuccessOnly) {
            const bool append = status == 206 && st.ro->resumeFrom > 0;
            st.file.open(st.outFile, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
            if (!st.file) { st.writeFailed = true; completionHandler(NSURLSessionResponseCancel); return; }
            st.writeFile = true;
            st.base = append ? st.ro->resumeFrom : 0;
            st.r.resumed = append;
        }
    }
    completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data {
    (void)session;
    okay::ios::apple::net::HttpState* sp = self.state;   // (a plain pointer into the block: the state is not copyable)
    okay::ios::apple::net::HttpState& st = *sp;
    if (st.got + (std::uint64_t)data.length > st.cap) { st.tooBig = true; [task cancel]; return; }
    __block bool failed = false;
    [data enumerateByteRangesUsingBlock:^(const void* bytes, NSRange range, BOOL* stop) {
        if (sp->writeFile) {
            sp->file.write(static_cast<const char*>(bytes), (std::streamsize)range.length);
            if (!sp->file) { failed = true; *stop = YES; }
        } else if (!sp->toFile) {
            sp->r.body.append(static_cast<const char*>(bytes), range.length);
        }   // (a failed download's error page is read and dropped)
    }];
    if (failed) { st.writeFailed = true; [task cancel]; return; }
    st.got += (std::uint64_t)data.length;
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task willPerformHTTPRedirection:(NSHTTPURLResponse*)response
        newRequest:(NSURLRequest*)request completionHandler:(void (^)(NSURLRequest*))completionHandler {
    (void)session; (void)task; (void)response;
    okay::ios::apple::net::HttpState& st = *self.state;
    if (!st.ro->followRedirects || st.redirects >= st.maxRedirects) { completionHandler(nil); return; }   // the 3xx is the answer
    ++st.redirects;
    completionHandler(request);
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    (void)session; (void)task;
    okay::ios::apple::net::HttpState& st = *self.state;
    if (st.writeFile) { st.file.flush(); if (!st.file) st.writeFailed = true; st.file.close(); }
    if (error) {
        st.errCode = [error.domain isEqualToString:NSURLErrorDomain] ? (long)error.code : -1;
        st.errText = std::string([error.localizedDescription UTF8String] ?: "");
    }
    dispatch_semaphore_signal(st.done);
}
@end

// ---- Notification taps: the center's delegate ----
@interface OkayNotificationDelegate : NSObject <UNUserNotificationCenterDelegate>
@end

@implementation OkayNotificationDelegate
// While the game is in front, show the banner anyway (iOS hides notifications of the app in front by default).
- (void)userNotificationCenter:(UNUserNotificationCenter*)center willPresentNotification:(UNNotification*)notification
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions))completionHandler {
    (void)center; (void)notification;
    completionHandler(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList | UNNotificationPresentationOptionSound);
}
// The player tapped one of ours: its id and payload go to the game on the main thread (the game thread on iOS).
- (void)userNotificationCenter:(UNUserNotificationCenter*)center didReceiveNotificationResponse:(UNNotificationResponse*)response
         withCompletionHandler:(void (^)(void))completionHandler {
    (void)center;
    if ([response.actionIdentifier isEqualToString:UNNotificationDefaultActionIdentifier]) {
        UNNotificationRequest* req = response.notification.request;
        id p = req.content.userInfo[@"okay.payload"];
        const std::string ident = req.identifier ? std::string([req.identifier UTF8String] ?: "") : std::string();
        const std::string payload = [p isKindOfClass:[NSString class]] ? std::string([(NSString*)p UTF8String] ?: "") : std::string();
        dispatch_async(dispatch_get_main_queue(), ^{ okay::mobile::PostNotificationOpened(ident, payload); });
    }
    completionHandler();
}
@end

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
__strong id<CHHapticPatternPlayer>& CurrentPlayer() { static __strong id<CHHapticPatternPlayer> p = nil; return p; }   // ARC: a non-const reference to an object pointer must name its ownership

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
        case Permission::Notifications: {   // braces: a block literal in an unbraced case makes ARC refuse the next case label
            [[UNUserNotificationCenter currentNotificationCenter]
                requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge)
                              completionHandler:^(BOOL granted, NSError* error) {
                                  (void)error;
                                  const PermissionStatus s = granted ? PermissionStatus::Granted : PermissionStatus::DeniedAlways;
                                  g_notify.store((int)s);
                                  OnMain(done, s);
                              }];
            return;
        }
        case Permission::Photos: {
            [PHPhotoLibrary requestAuthorizationForAccessLevel:PHAccessLevelReadWrite handler:^(PHAuthorizationStatus s) {
                OnMain(done, FromPh(Ph(s)));
            }];
            return;
        }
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

// ---- The phone services ----------------------------------------------------------------------------------------------------------
namespace {

NSString* NS(const std::string& s) { NSString* v = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding]; return v ?: @""; }

// One session for every request: no cookies kept, no HTTP cache (okay/Platform/HttpCache.hpp caches what we choose), connections
// reused. Its delegate queue is its own, so a request made on the main thread never waits on itself.
NSURLSession* Session() {
    static NSURLSession* session = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSURLSessionConfiguration* c = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        c.HTTPShouldSetCookies = NO;
        c.HTTPCookieAcceptPolicy = NSHTTPCookieAcceptPolicyNever;
        c.URLCache = nil;
        c.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        NSOperationQueue* q = [NSOperationQueue new];
        q.name = @"okay.http";
        session = [NSURLSession sessionWithConfiguration:c delegate:nil delegateQueue:q];
    });
    return session;
}

// Our words for the NSURLError codes, and whether the request may have reached the server.
const char* ErrKind(long code, bool& maybeSent) {
    maybeSent = false;
    switch (code) {
        case NSURLErrorCannotFindHost: case NSURLErrorDNSLookupFailed: return "dns";
        case NSURLErrorCannotConnectToHost: case NSURLErrorNotConnectedToInternet: case NSURLErrorInternationalRoamingOff:
        case NSURLErrorDataNotAllowed: case NSURLErrorCallIsActive: return "connect";
        case NSURLErrorSecureConnectionFailed: case NSURLErrorServerCertificateHasBadDate: case NSURLErrorServerCertificateUntrusted:
        case NSURLErrorServerCertificateHasUnknownRoot: case NSURLErrorServerCertificateNotYetValid:
        case NSURLErrorClientCertificateRejected: case NSURLErrorClientCertificateRequired:
        case NSURLErrorAppTransportSecurityRequiresSecureConnection: return "tls";
        case NSURLErrorBadURL: case NSURLErrorUnsupportedURL: return "bad-url";
        case NSURLErrorTimedOut: maybeSent = true; return "timeout";
        default: maybeSent = true; return "io";
    }
}

okay::http::ExResult HttpRequestEx(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                                   const std::string& body, const std::string& bodyFile, const std::string& outFile,
                                   const okay::http::RequestOptions& ro) {
    using Clock = std::chrono::steady_clock;
    okay::http::ExResult fail;
    NSURL* u = [NSURL URLWithString:NS(url)];
    NSString* scheme = u.scheme.lowercaseString;
    if (!u || !([scheme isEqualToString:@"https"] || [scheme isEqualToString:@"http"])) { fail.error = "bad-url: only http and https"; return fail; }
    const int ioMs = ro.ioMs > 0 ? ro.ioMs : 30000;
    const int totalMs = ro.totalMs > 0 ? ro.totalMs : 15 * 60 * 1000;
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:u];
    req.HTTPMethod = NS(method);
    req.timeoutInterval = (ioMs < totalMs ? ioMs : totalMs) / 1000.0;   // the idle limit (NSURLSession has no separate connect limit)
    req.HTTPShouldHandleCookies = NO;
    bool hasEncoding = false;
    for (const std::string& raw : headers) {
        okay::ownhttp::Header h;   // the own client's strict split: a token name, a value with no control characters
        if (!okay::ownhttp::ParseHeaderLine(okay::http::CleanHeaderLine(raw), h)) continue;
        if ([NS(h.name) caseInsensitiveCompare:@"Accept-Encoding"] == NSOrderedSame) hasEncoding = true;
        [req addValue:NS(h.value) forHTTPHeaderField:NS(h.name)];
    }
    const bool toFile = !outFile.empty() && method != "HEAD";
    if (toFile && !hasEncoding) [req setValue:@"identity" forHTTPHeaderField:@"Accept-Encoding"];   // byte ranges of the file itself
    if (toFile && ro.resumeFrom > 0) {
        [req setValue:NS("bytes=" + std::to_string(ro.resumeFrom) + "-") forHTTPHeaderField:@"Range"];
        if (!ro.ifRange.empty()) [req setValue:NS(okay::http::CleanHeaderLine(ro.ifRange)) forHTTPHeaderField:@"If-Range"];
    }
    if (!ro.ifNoneMatch.empty()) [req setValue:NS(okay::http::CleanHeaderLine(ro.ifNoneMatch)) forHTTPHeaderField:@"If-None-Match"];
    if (!ro.ifModifiedSince.empty()) [req setValue:NS(okay::http::CleanHeaderLine(ro.ifModifiedSince)) forHTTPHeaderField:@"If-Modified-Since"];
    if (!bodyFile.empty()) {
        NSData* d = [NSData dataWithContentsOfFile:NS(bodyFile)];
        if (!d) { fail.error = "io: cannot read the body file"; return fail; }
        req.HTTPBody = d;
    } else if (!body.empty()) {
        req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
    }

    net::HttpState st;
    st.ro = &ro;
    st.outFile = outFile;
    st.toFile = toFile;
    st.head = method == "HEAD";
    st.cap = ro.maxBytes ? ro.maxBytes : (toFile ? (8ull << 30) : (64ull << 20));
    st.maxRedirects = ro.maxRedirects > 0 ? ro.maxRedirects : 10;
    st.done = dispatch_semaphore_create(0);
    OkayHttpTaskDelegate* d = [OkayHttpTaskDelegate new];
    d.state = &st;
    NSURLSessionDataTask* task = [Session() dataTaskWithRequest:req];
    if (@available(iOS 15.0, *)) task.delegate = d;   // a delegate per task (the session has none)
    else { fail.error = "no-client: iOS 15 or newer is needed"; return fail; }
    [task resume];

    // Wait here; the cancel check, the progress callback and the whole-call limit run on this thread only.
    const auto t0 = Clock::now();
    bool cancelled = false, timedOut = false;
    std::uint64_t reported = ~0ull;
    while (dispatch_semaphore_wait(st.done, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) != 0) {
        if (!cancelled && !timedOut) {
            if (ro.cancel && ro.cancel()) { cancelled = true; [task cancel]; }
            else if (std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count() > totalMs) { timedOut = true; [task cancel]; }
            else if (ro.progress && st.got.load() != reported) {
                reported = st.got.load();
                const std::uint64_t base = st.base, total = st.total.load();
                if (!ro.progress(base + reported, total ? base + total : 0)) { cancelled = true; [task cancel]; }
            }
        }
    }
    d.state = nullptr;   // (the task keeps its delegate until it is released; nothing reads `st` after this)
    okay::http::ExResult r = std::move(st.r);
    r.writeFailed = st.writeFailed.load();
    r.totalSize = st.total.load();
    if (st.tooBig) { r.error = "too-large: the answer is larger than " + std::to_string(st.cap) + " bytes"; r.maybeSent = true; return r; }
    if (r.writeFailed) { r.error = "write-failed: the output file could not be written"; r.maybeSent = true; return r; }
    if (cancelled) { r.error = "cancelled: the caller stopped the request"; r.maybeSent = true; return r; }
    if (timedOut) { r.error = "timeout: the whole call took longer than " + std::to_string(totalMs) + " ms"; r.maybeSent = true; return r; }
    if (st.errCode != 0) {
        bool maybeSent = false;
        const char* kind = ErrKind(st.errCode, maybeSent);
        r.error = std::string(kind) + ": " + st.errText;
        r.maybeSent = maybeSent || r.answerStatus != 0;
        return r;
    }
    if (ro.progress && st.got.load() != reported) ro.progress(st.base.load() + st.got.load(), r.totalSize ? st.base.load() + r.totalSize : 0);
    r.reached = r.status > 0;
    if (!r.reached) r.error = "bad-response: no HTTP answer";
    return r;
}

// Saved secrets in the Keychain: one generic-password item per save, named by a random id; the file keeps only "kc1:<id>".
NSString* const kKeychainService = @"OkaySpace saved secrets";
NSMutableDictionary* ItemQuery(const std::string& account) {
    return [@{(__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword, (__bridge id)kSecAttrService: kKeychainService,
              (__bridge id)kSecAttrAccount: NS(account)} mutableCopy];
}
bool AccountOf(const std::string& blob, std::string& account) {
    if (blob.compare(0, 4, "kc1:") != 0 || blob.size() <= 4 || blob.size() > 128) return false;
    account = blob.substr(4);
    return true;
}
bool KeychainProtect(const std::string& plain, std::string& blob) {
    std::uint8_t rnd[16];
    if (SecRandomCopyBytes(kSecRandomDefault, sizeof rnd, rnd) != errSecSuccess) return false;
    static const char* kHex = "0123456789abcdef";
    std::string account = "item-";
    for (std::uint8_t c : rnd) { account.push_back(kHex[c >> 4]); account.push_back(kHex[c & 15]); }
    NSData* data = [NSData dataWithBytes:plain.data() length:plain.size()];
    NSMutableDictionary* add = ItemQuery(account);
    add[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
    add[(__bridge id)kSecValueData] = data;
    OSStatus st = SecItemAdd((__bridge CFDictionaryRef)add, nullptr);
    if (st == errSecDuplicateItem) {   // (a random 128-bit name: only if it was somehow left behind) replace its value
        NSDictionary* change = @{(__bridge id)kSecValueData: data,
                                 (__bridge id)kSecAttrAccessible: (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly};
        st = SecItemUpdate((__bridge CFDictionaryRef)ItemQuery(account), (__bridge CFDictionaryRef)change);
    }
    if (st != errSecSuccess) return false;
    blob = "kc1:" + account;
    return true;
}
bool KeychainUnprotect(const std::string& blob, std::string& plain) {
    std::string account;
    if (!AccountOf(blob, account)) return false;
    NSMutableDictionary* q = ItemQuery(account);
    q[(__bridge id)kSecReturnData] = @YES;
    q[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    CFTypeRef out = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)q, &out) != errSecSuccess || !out) return false;
    NSData* data = (__bridge_transfer NSData*)out;
    if (![data isKindOfClass:[NSData class]]) return false;
    plain.assign(static_cast<const char*>(data.bytes), data.length);
    return true;
}
void KeychainForget(const std::string& blob) {
    std::string account;
    if (AccountOf(blob, account)) SecItemDelete((__bridge CFDictionaryRef)ItemQuery(account));
}

OkayNotificationDelegate* NotificationDelegate() { static OkayNotificationDelegate* d = [OkayNotificationDelegate new]; return d; }

} // namespace

void InstallNetAndSecrets() {
    static const okay::http::PlatformClient client{"ios-nsurlsession", &HttpRequestEx};
    okay::http::SetPlatformClient(&client);
    static const okay::account::detail::PlatformSecretStore store{&KeychainProtect, &KeychainUnprotect, &KeychainForget, "ios-keychain"};
    okay::account::detail::SetPlatformSecretStore(&store);
}

void InstallNotificationDelegate() {
    UNUserNotificationCenter* c = [UNUserNotificationCenter currentNotificationCenter];
    if (c.delegate != NotificationDelegate()) c.delegate = NotificationDelegate();   // the center keeps it weakly: ours is static
}

bool PostNotification(const mobile::Notification& n, int delaySeconds) {
    UNMutableNotificationContent* c = [UNMutableNotificationContent new];
    if (!n.title.empty()) c.title = NS(n.title);
    if (!n.body.empty()) c.body = NS(n.body);
    c.threadIdentifier = NS(n.channel);
    c.sound = [UNNotificationSound defaultSound];
    c.userInfo = @{@"okay.payload": NS(n.payload)};
    UNNotificationTrigger* trigger = nil;   // nil: deliver now
    if (delaySeconds > 0) trigger = [UNTimeIntervalNotificationTrigger triggerWithTimeInterval:(NSTimeInterval)delaySeconds repeats:NO];
    UNNotificationRequest* r = [UNNotificationRequest requestWithIdentifier:NS(n.id) content:c trigger:trigger];
    [[UNUserNotificationCenter currentNotificationCenter] addNotificationRequest:r withCompletionHandler:^(NSError* error) {
        if (error) NSLog(@"OkaySpace: the notification was not added: %@", error.localizedDescription);
    }];
    return true;   // the center adds it asynchronously; a failure is logged above
}

bool CancelNotification(const std::string& id) {
    UNUserNotificationCenter* c = [UNUserNotificationCenter currentNotificationCenter];
    [c removePendingNotificationRequestsWithIdentifiers:@[NS(id)]];
    [c removeDeliveredNotificationsWithIdentifiers:@[NS(id)]];
    return true;
}

bool OpenUrl(const std::string& url) {
    NSURL* u = [NSURL URLWithString:NS(url)];
    if (!u) return false;
    void (^open)(void) = ^{ [[UIApplication sharedApplication] openURL:u options:@{} completionHandler:nil]; };
    if ([NSThread isMainThread]) open(); else dispatch_async(dispatch_get_main_queue(), open);
    return true;
}

// ---- the photo picker ----
namespace {
/// A picture at most `side` points on its long side (smaller ones as they are): a phone photo is 12 MP or more, the chat
/// sends at most 2048.
UIImage* Fitted(UIImage* img, CGFloat side) {
    const CGSize s = img.size;
    const CGFloat longest = MAX(s.width, s.height);
    if (longest <= side || longest <= 0) return img;
    const CGFloat k = side / longest;
    const CGSize to = CGSizeMake(floor(s.width * k), floor(s.height * k));
    UIGraphicsImageRendererFormat* f = [UIGraphicsImageRendererFormat defaultFormat];
    f.scale = 1;
    UIGraphicsImageRenderer* r = [[UIGraphicsImageRenderer alloc] initWithSize:to format:f];
    return [r imageWithActions:^(UIGraphicsImageRendererContext*) { [img drawInRect:CGRectMake(0, 0, to.width, to.height)]; }];
}
void PostPicked(const std::string& path) {
    dispatch_async(dispatch_get_main_queue(), ^{ okay::mobile::PostPickedPhoto(path); });
}
} // namespace
} // namespace okay::ios::apple

@interface OkayPhotoPickerDelegate : NSObject <PHPickerViewControllerDelegate>
@end
static OkayPhotoPickerDelegate* g_photoDelegate = nil;   // kept alive while the picker is up (the picker holds it weakly)

@implementation OkayPhotoPickerDelegate
- (void)picker:(PHPickerViewController*)picker didFinishPicking:(NSArray<PHPickerResult*>*)results {
    [picker dismissViewControllerAnimated:YES completion:nil];
    g_photoDelegate = nil;
    NSItemProvider* item = results.firstObject.itemProvider;
    if (!item || ![item canLoadObjectOfClass:[UIImage class]]) { okay::ios::apple::PostPicked(""); return; }
    [item loadObjectOfClass:[UIImage class] completionHandler:^(id<NSItemProviderReading> object, NSError* error) {
        UIImage* img = [object isKindOfClass:[UIImage class]] ? (UIImage*)object : nil;
        if (!img || error) { okay::ios::apple::PostPicked(""); return; }
        NSData* jpeg = UIImageJPEGRepresentation(okay::ios::apple::Fitted(img, 2048), 0.8);   // HEIC and others become JPEG
        NSString* name = [NSString stringWithFormat:@"okay_photo_%@.jpg", [NSUUID UUID].UUIDString];
        NSString* path = [NSTemporaryDirectory() stringByAppendingPathComponent:name];
        if (!jpeg || ![jpeg writeToFile:path atomically:YES]) { okay::ios::apple::PostPicked(""); return; }
        okay::ios::apple::PostPicked(std::string([path UTF8String]));
    }];
}
@end

namespace okay::ios::apple {
bool PickPhoto(UIViewController* from) {
    if (!from) return false;
    if (@available(iOS 14.0, *)) {
        PHPickerConfiguration* c = [[PHPickerConfiguration alloc] init];
        c.filter = [PHPickerFilter imagesFilter];
        c.selectionLimit = 1;
        PHPickerViewController* p = [[PHPickerViewController alloc] initWithConfiguration:c];
        g_photoDelegate = [OkayPhotoPickerDelegate new];
        p.delegate = g_photoDelegate;
        [Top(from) presentViewController:p animated:YES completion:nil];
        return true;
    }
    return false;
}
} // namespace okay::ios::apple
