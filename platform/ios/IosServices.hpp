#pragma once
// iOS's answer to the engine's mobile services seam (okay::mobile::Services, Platform/Mobile.hpp): vibrate, permissions,
// orientations, keep the screen on, open Settings, share text, the on-screen keyboard, local notifications, opening a link. Pure C++ over IosHost (IosBackend.hpp),
// so the decisions are tested on Linux with a fake host; the UIKit calls are app/IosServices.mm (written, not compiled).
// app/IosHost.mm installs it with mobile::SetServices.
//
//   Vibrate             IosDevice.hpp PlanVibration: one UIImpactFeedbackGenerator tap or Core Haptics event per "on" step
//   RequestPermission   only when CanRequest (asked never, and the Info.plist has the usage text: asking without it ends the
//                       app); the answer goes to mobile::PostPermissionResult on the main thread, which is the game thread here.
//                       Already decided: the known status is posted at once (iOS shows the prompt only once).
//   ShouldShowRationale always false on iOS (Android's idea; the usage text is the explanation iOS shows).
//
// Written from Apple's UIKit / Core Haptics / authorization API documentation (see the .mm) and Platform/Mobile.hpp.
#include "IosDevice.hpp"
#include "IosPermissions.hpp"
#include "okay/Platform/Mobile.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okay::ios {

/// What the services need from UIKit (a part of IosHost).
struct IosServiceHost {
    virtual ~IosServiceHost() = default;
    virtual bool HasHaptics() { return true; }   // CHHapticEngine.capabilitiesForHardware.supportsHaptics (taps work anyway)
    virtual void PlayHaptics(const std::vector<HapticPlan>&) {}
    virtual void StopHaptics() {}
    virtual PermissionStatus Permission(okay::ios::Permission) { return PermissionStatus::NotDetermined; }
    virtual bool HasUsageKey(okay::ios::Permission) { return false; }
    /// Shows the system prompt; `done` runs on the main thread with the answer.
    virtual void RequestPermission(okay::ios::Permission, std::function<void(PermissionStatus)> done) { if (done) done(PermissionStatus::DeniedAlways); }
    virtual bool SetOrientations(std::uint32_t) { return false; }   // supportedInterfaceOrientations + setNeedsUpdateOfSupportedInterfaceOrientations
    virtual bool SetKeepAwake(bool) { return false; }               // UIApplication.idleTimerDisabled
    virtual bool OpenSettings() { return false; }                   // UIApplicationOpenSettingsURLString
    virtual bool ShareText(const std::string&, const std::string&) { return false; }   // UIActivityViewController
    virtual bool ShowKeyboard(bool) { return false; }               // becomeFirstResponder / resignFirstResponder (UIKeyInput)
    virtual bool SetKeyboardKind(mobile::KeyboardKind) { return false; }   // UITextInputTraits (keyboardType, secureTextEntry)
    /// UNUserNotificationCenter addNotificationRequest: now (delaySeconds 0: no trigger) or after a UNTimeIntervalNotificationTrigger.
    virtual bool PostNotification(const mobile::Notification&, int delaySeconds) { (void)delaySeconds; return false; }
    virtual bool CancelNotification(const std::string&) { return false; }   // remove the pending and the delivered request
    virtual bool OpenUrl(const std::string&) { return false; }              // UIApplication openURL:options:completionHandler:
    /// PHPickerViewController (one photo); the answer comes later through mobile::PostPickedPhoto, on the main thread.
    virtual bool PickPhoto() { return false; }
};

class IosServices : public mobile::Services {
public:
    explicit IosServices(IosServiceHost* host) : host_(host) {}
    const char* Name() const override { return "ios"; }
    bool Vibrate(const mobile::Vibration& v) override {
        const std::vector<HapticPlan> plan = PlanVibration(v);
        if (plan.empty() || !host_->HasHaptics()) return false;
        host_->PlayHaptics(plan);
        return true;
    }
    void CancelVibration() override { host_->StopHaptics(); }
    PermissionStatus GetPermission(Permission p) override { return host_->Permission(p); }
    bool RequestPermission(Permission p) override {
        const PermissionStatus now = host_->Permission(p);
        if (now != PermissionStatus::NotDetermined) { mobile::PostPermissionResult(p, now); return true; }
        if (!CanRequest(p, now, host_->HasUsageKey(p))) return false;   // no usage text: asking would end the app
        host_->RequestPermission(p, [p](PermissionStatus s) { mobile::PostPermissionResult(p, s); });
        return true;
    }
    bool ShouldShowRationale(Permission) override { return false; }
    bool SetAllowedOrientations(std::uint32_t mask) override {
        mask &= mobile::kOrientAll;
        return mask != 0 && host_->SetOrientations(mask);
    }
    bool SetKeepScreenOn(bool on) override { return host_->SetKeepAwake(on); }
    bool OpenAppSettings() override { return host_->OpenSettings(); }
    bool ShareText(const std::string& text, const std::string& subject) override { return !text.empty() && host_->ShareText(text, subject); }
    bool SetKeyboardVisible(bool visible) override { return host_->ShowKeyboard(visible); }
    bool SetKeyboardKind(mobile::KeyboardKind kind) override { return host_->SetKeyboardKind(kind); }
    bool PostNotification(const mobile::Notification& n) override { return Notify(n, 0); }
    bool ScheduleNotification(const mobile::Notification& n, int delaySeconds) override { return delaySeconds > 0 && Notify(n, delaySeconds); }
    bool CancelNotification(const std::string& id) override { return host_->CancelNotification(id); }
    bool OpenUrl(const std::string& url) override { return host_->OpenUrl(url); }
    bool PickPhoto() override { return host_->PickPhoto(); }

private:
    /// iOS shows nothing for an app the player has not allowed: never asked -> ask (the answer comes as
    /// on_permission_result("notifications:...")) and false; refused -> false; allowed (also provisionally) -> add the request.
    bool Notify(const mobile::Notification& n, int delaySeconds) {
        const PermissionStatus s = host_->Permission(Permission::Notifications);
        if (s == PermissionStatus::NotDetermined) { RequestPermission(Permission::Notifications); return false; }
        if (s != PermissionStatus::Granted) return false;
        return host_->PostNotification(n, delaySeconds);
    }

    IosServiceHost* host_;
};

} // namespace okay::ios
