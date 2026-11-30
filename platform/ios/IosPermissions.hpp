#pragma once
// iOS permissions: each Apple framework's authorization status as the engine's one status (okay::mobile::PermissionStatus,
// Platform/Mobile.hpp), and when the system prompt may be shown. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// Each framework has its own status type. The enums below mirror them BY MEANING (app/IosServices.mm converts the named Apple
// constants, never raw numbers):
//   camera, microphone   AVCaptureDevice authorizationStatusForMediaType: (notDetermined, restricted, denied, authorized)
//   location             CLLocationManager.authorizationStatus (notDetermined, restricted, denied, authorizedAlways,
//                        authorizedWhenInUse); the engine asks for when-in-use
//   notifications        UNUserNotificationCenter settings (notDetermined, denied, authorized, provisional, ephemeral)
//   photos               PHPhotoLibrary authorizationStatusForAccessLevel: (notDetermined, restricted, denied, authorized, limited)
//   motion               CMMotionActivityManager.authorizationStatus (notDetermined, restricted, denied, authorized)
//   bluetooth            CBManager.authorization (notDetermined, restricted, denied, allowedAlways)
// iOS shows the prompt once: a refusal can then only be changed in Settings, so iOS "denied" is the engine's DeniedAlways.
// Partial grants that still work (photos "limited", provisional notifications) count as Granted.
// Asking without the usage-description key in Info.plist ends the app (Apple: "your app will crash"), so CanRequest() refuses
// when the key is missing; the keys come from the project's Mobile settings (mobile::IosUsageKey, IosInfoPlist.hpp).
//
// Written from Apple's documentation of the types above, "Requesting authorization for media capture on iOS", "Requesting
// authorization to use location services", "Asking permission to use notifications", "Delivering an enhanced privacy
// experience in your photos app", and the Information Property List key reference (NS*UsageDescription).
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/MobileSettings.hpp"

#include <cstdint>

namespace okay::ios {

using mobile::Permission;
using mobile::PermissionStatus;

enum class AvStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized };
enum class ClStatus : std::uint8_t { NotDetermined, Restricted, Denied, AuthorizedAlways, AuthorizedWhenInUse };
enum class UnStatus : std::uint8_t { NotDetermined, Denied, Authorized, Provisional, Ephemeral };
enum class PhStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized, Limited };
enum class CmStatus : std::uint8_t { NotDetermined, Restricted, Denied, Authorized };
enum class CbStatus : std::uint8_t { NotDetermined, Restricted, Denied, AllowedAlways };

inline PermissionStatus FromAv(AvStatus s) {
    switch (s) {
        case AvStatus::Restricted: return PermissionStatus::Restricted;
        case AvStatus::Denied: return PermissionStatus::DeniedAlways;
        case AvStatus::Authorized: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}
inline PermissionStatus FromCl(ClStatus s) {
    switch (s) {
        case ClStatus::Restricted: return PermissionStatus::Restricted;
        case ClStatus::Denied: return PermissionStatus::DeniedAlways;
        case ClStatus::AuthorizedAlways: case ClStatus::AuthorizedWhenInUse: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}
inline PermissionStatus FromUn(UnStatus s) {
    switch (s) {
        case UnStatus::Denied: return PermissionStatus::DeniedAlways;
        case UnStatus::Authorized: case UnStatus::Provisional: case UnStatus::Ephemeral: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}
inline PermissionStatus FromPh(PhStatus s) {
    switch (s) {
        case PhStatus::Restricted: return PermissionStatus::Restricted;
        case PhStatus::Denied: return PermissionStatus::DeniedAlways;
        case PhStatus::Authorized: case PhStatus::Limited: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}
inline PermissionStatus FromCm(CmStatus s) {
    switch (s) {
        case CmStatus::Restricted: return PermissionStatus::Restricted;
        case CmStatus::Denied: return PermissionStatus::DeniedAlways;
        case CmStatus::Authorized: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}
inline PermissionStatus FromCb(CbStatus s) {
    switch (s) {
        case CbStatus::Restricted: return PermissionStatus::Restricted;
        case CbStatus::Denied: return PermissionStatus::DeniedAlways;
        case CbStatus::AllowedAlways: return PermissionStatus::Granted;
        default: return PermissionStatus::NotDetermined;
    }
}

/// Can the system prompt be shown? Only when nothing was decided yet AND the usage key is in the bundle's Info.plist
/// (NSBundle objectForInfoDictionaryKey:), unless the permission needs none (notifications).
inline bool CanRequest(Permission p, PermissionStatus now, bool hasUsageKey) {
    if (now != PermissionStatus::NotDetermined) return false;
    const char* k = mobile::IosUsageKey(p);
    return (k == nullptr || k[0] == '\0') || hasUsageKey;
}

} // namespace okay::ios
