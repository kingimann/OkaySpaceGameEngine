#pragma once
// iOS permissions: each framework's authorization status as one engine status, the Info.plist usage key each one needs,
// and the script-facing names. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// Each framework has its own status type. The enums below mirror them BY MEANING (app/IosServices.mm converts the named
// Apple constants, never raw numbers):
//   camera, microphone   AVCaptureDevice authorizationStatusForMediaType: -> AVAuthorizationStatus
//                        (notDetermined, restricted, denied, authorized)
//   location             CLLocationManager.authorizationStatus -> CLAuthorizationStatus
//                        (notDetermined, restricted, denied, authorizedAlways, authorizedWhenInUse)
//   notifications        UNUserNotificationCenter getNotificationSettings -> UNAuthorizationStatus
//                        (notDetermined, denied, authorized, provisional, ephemeral)
//   photos               PHPhotoLibrary authorizationStatusForAccessLevel: -> PHAuthorizationStatus
//                        (notDetermined, restricted, denied, authorized, limited)
//   motion               CMMotionActivityManager.authorizationStatus -> CMAuthorizationStatus
//                        (notDetermined, restricted, denied, authorized)
// Asking without the matching usage-description key in Info.plist ends the app (Apple: "the app will crash"), so
// CanRequest() refuses when the key is missing; IosInfoPlist.hpp writes the keys from the game's settings.
//
// The engine side: PermissionStatus (granted, denied, restricted, limited, not asked yet, unavailable). The Mobile API
// interface (another helper's branch, not on main yet) gets these through one switch when it lands.
//
// Written from Apple's documentation of the types above and "Requesting authorization for media capture on iOS",
// "Requesting authorization to use location services", "Asking permission to use notifications", "Delivering an enhanced
// privacy experience in your photos app", and the Information Property List key reference (NS*UsageDescription).
#include <cstdint>
#include <string>

namespace okay::ios {

enum class Permission : std::uint8_t { Camera, Microphone, Location, LocationAlways, Notifications, Photos, Motion, Count };
enum class PermissionStatus : std::uint8_t { NotAsked, Granted, Denied, Restricted, Limited, Unavailable };

// The frameworks' statuses, by meaning.
enum class AvStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized };
enum class ClStatus : std::uint8_t { NotDetermined, Restricted, Denied, AuthorizedAlways, AuthorizedWhenInUse };
enum class UnStatus : std::uint8_t { NotDetermined, Denied, Authorized, Provisional, Ephemeral };
enum class PhStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized, Limited };
enum class CmStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized };

inline PermissionStatus FromAv(AvStatus s) {
    switch (s) {
        case AvStatus::NotDetermined: return PermissionStatus::NotAsked;
        case AvStatus::Restricted: return PermissionStatus::Restricted;
        case AvStatus::Denied: return PermissionStatus::Denied;
        case AvStatus::Authorized: return PermissionStatus::Granted;
    }
    return PermissionStatus::Unavailable;
}
/// `always` = the game asked for Location Always: when-in-use is then only a partial grant (Limited).
inline PermissionStatus FromCl(ClStatus s, bool always) {
    switch (s) {
        case ClStatus::NotDetermined: return PermissionStatus::NotAsked;
        case ClStatus::Restricted: return PermissionStatus::Restricted;
        case ClStatus::Denied: return PermissionStatus::Denied;
        case ClStatus::AuthorizedAlways: return PermissionStatus::Granted;
        case ClStatus::AuthorizedWhenInUse: return always ? PermissionStatus::Limited : PermissionStatus::Granted;
    }
    return PermissionStatus::Unavailable;
}
/// Provisional (quiet notifications) and ephemeral (App Clips) can post, so both count as granted.
inline PermissionStatus FromUn(UnStatus s) {
    switch (s) {
        case UnStatus::NotDetermined: return PermissionStatus::NotAsked;
        case UnStatus::Denied: return PermissionStatus::Denied;
        case UnStatus::Authorized: case UnStatus::Provisional: case UnStatus::Ephemeral: return PermissionStatus::Granted;
    }
    return PermissionStatus::Unavailable;
}
inline PermissionStatus FromPh(PhStatus s) {
    switch (s) {
        case PhStatus::NotDetermined: return PermissionStatus::NotAsked;
        case PhStatus::Restricted: return PermissionStatus::Restricted;
        case PhStatus::Denied: return PermissionStatus::Denied;
        case PhStatus::Authorized: return PermissionStatus::Granted;
        case PhStatus::Limited: return PermissionStatus::Limited;
    }
    return PermissionStatus::Unavailable;
}
inline PermissionStatus FromCm(CmStatus s) {
    switch (s) {
        case CmStatus::NotDetermined: return PermissionStatus::NotAsked;
        case CmStatus::Restricted: return PermissionStatus::Restricted;
        case CmStatus::Denied: return PermissionStatus::Denied;
        case CmStatus::Authorized: return PermissionStatus::Granted;
    }
    return PermissionStatus::Unavailable;
}

/// "granted", "denied", "restricted", "limited", "not_asked", "unavailable" (what scripts read).
inline const char* StatusName(PermissionStatus s) {
    switch (s) {
        case PermissionStatus::NotAsked: return "not_asked";
        case PermissionStatus::Granted: return "granted";
        case PermissionStatus::Denied: return "denied";
        case PermissionStatus::Restricted: return "restricted";
        case PermissionStatus::Limited: return "limited";
        case PermissionStatus::Unavailable: return "unavailable";
    }
    return "unavailable";
}
/// "camera", "microphone", "location", "location_always", "notifications", "photos", "motion".
inline const char* PermissionName(Permission p) {
    switch (p) {
        case Permission::Camera: return "camera";
        case Permission::Microphone: return "microphone";
        case Permission::Location: return "location";
        case Permission::LocationAlways: return "location_always";
        case Permission::Notifications: return "notifications";
        case Permission::Photos: return "photos";
        case Permission::Motion: return "motion";
        case Permission::Count: break;
    }
    return "";
}
inline bool ParsePermission(const std::string& s, Permission& out) {
    for (int i = 0; i < (int)Permission::Count; ++i)
        if (s == PermissionName((Permission)i)) { out = (Permission)i; return true; }
    return false;
}

/// The Info.plist usage-description key a permission needs ("" = none: notifications need no key).
inline const char* UsageKey(Permission p) {
    switch (p) {
        case Permission::Camera: return "NSCameraUsageDescription";
        case Permission::Microphone: return "NSMicrophoneUsageDescription";
        case Permission::Location: return "NSLocationWhenInUseUsageDescription";
        case Permission::LocationAlways: return "NSLocationAlwaysAndWhenInUseUsageDescription";
        case Permission::Notifications: return "";
        case Permission::Photos: return "NSPhotoLibraryUsageDescription";
        case Permission::Motion: return "NSMotionUsageDescription";
        case Permission::Count: break;
    }
    return "";
}

/// Can the system prompt be shown? Only when nothing was decided yet AND the usage key is present (a request without it
/// ends the app). `hasUsageKey` is what the bundle's Info.plist says (NSBundle objectForInfoDictionaryKey:).
inline bool CanRequest(Permission p, PermissionStatus now, bool hasUsageKey) {
    if (now != PermissionStatus::NotAsked) return false;   // iOS shows the prompt once; after that only Settings can change it
    return UsageKey(p)[0] == '\0' || hasUsageKey;
}
/// When a request cannot be shown, what the game should offer: open Settings (denied / limited) or nothing.
inline bool ShouldOfferSettings(PermissionStatus s) { return s == PermissionStatus::Denied || s == PermissionStatus::Limited; }

} // namespace okay::ios
