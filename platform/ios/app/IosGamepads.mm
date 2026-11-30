// GameController framework pads on iOS: connect / disconnect notifications and a read of every pad's extended gamepad
// profile once a frame, into the pure IosGamepad (IosGamepad.hpp: the value mapping is tested on Linux). Rumble requests
// recorded by IosGamepad are played on GCController.haptics through Core Haptics. Objective-C++ with ARC. WRITTEN, NOT
// COMPILED (no Mac here); never run with a real controller.
//
// Written from Apple's GameController documentation: GCController (controllers, GCControllerDidConnectNotification,
// GCControllerDidDisconnectNotification, startWirelessControllerDiscoveryWithCompletionHandler:, vendorName,
// productCategory, extendedGamepad, battery, haptics, motion, attachedToDevice, playerIndex), GCExtendedGamepad
// (leftThumbstick, rightThumbstick, leftTrigger, rightTrigger, buttonA/B/X/Y, leftShoulder, rightShoulder, dpad,
// buttonMenu, buttonOptions, buttonHome, leftThumbstickButton, rightThumbstickButton), GCDeviceBattery,
// GCDeviceHaptics (createEngineWithLocality:), and Core Haptics (CHHapticEngine, CHHapticEvent, CHHapticPattern).
// No other project's code.
#import <CoreHaptics/CoreHaptics.h>
#import <GameController/GameController.h>

#include "IosAppleGlue.h"

#include <vector>

namespace okay::ios::apple {
namespace {

struct Pad {
    GCController* c = nil;
    int index = -1;
    std::uint32_t rumbleSeen = 0;
    CHHapticEngine* engine = nil;
};
std::vector<Pad>& Pads() { static std::vector<Pad> v; return v; }

PadInfo InfoOf(GCController* c) {
    PadInfo i;
    if (c.vendorName) i.vendorName = [c.vendorName UTF8String];
    if (c.productCategory) i.productCategory = [c.productCategory UTF8String];
    if (c.battery) {
        i.hasBattery = true;
        i.batteryLevel = c.battery.batteryLevel;
        switch (c.battery.batteryState) {
            case GCDeviceBatteryStateDischarging: i.batteryState = PadBatteryState::Discharging; break;
            case GCDeviceBatteryStateCharging: i.batteryState = PadBatteryState::Charging; break;
            case GCDeviceBatteryStateFull: i.batteryState = PadBatteryState::Full; break;
            default: i.batteryState = PadBatteryState::Unknown; break;
        }
    }
    i.hasHaptics = c.haptics != nil;
    i.hasMotion = c.motion != nil;
    i.attachedToDevice = c.attachedToDevice;
    return i;
}

void Connect(IosBackend* b, GCController* c) {
    for (const Pad& p : Pads()) if (p.c == c) return;
    if (!c.extendedGamepad) return;   // micro gamepads (the Siri Remote) are not game pads
    Pad p; p.c = c; p.index = b->PadConnected(InfoOf(c));
    c.playerIndex = (GCControllerPlayerIndex)(p.index < 4 ? p.index : GCControllerPlayerIndexUnset);
    Pads().push_back(p);
}

void Disconnect(IosBackend* b, GCController* c) {
    auto& v = Pads();
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i].c == c) { b->PadDisconnected(v[i].index); [v[i].engine stopWithCompletionHandler:nil]; v.erase(v.begin() + (std::ptrdiff_t)i); return; }
}

void PlayRumble(Pad& p, const IosGamepad& g) {
    if (!p.c.haptics) return;
    NSError* e = nil;
    if (!p.engine) {
        p.engine = [p.c.haptics createEngineWithLocality:GCHapticsLocalityDefault];
        [p.engine startAndReturnError:&e];
        if (!p.engine) return;
    }
    const float strength = (g.RumbleLo() > g.RumbleHi() ? g.RumbleLo() : g.RumbleHi()) / 65535.0f;
    const float sharp = g.RumbleHi() > g.RumbleLo() ? 0.8f : 0.3f;   // the high-frequency motor feels sharper
    if (strength <= 0.0f || g.RumbleMs() == 0) { [p.engine stopWithCompletionHandler:nil]; p.engine = nil; return; }
    CHHapticEventParameter* in = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:strength];
    CHHapticEventParameter* sh = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:sharp];
    CHHapticEvent* ev = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[in, sh]
                                                    relativeTime:0 duration:g.RumbleMs() / 1000.0];
    CHHapticPattern* pat = [[CHHapticPattern alloc] initWithEvents:@[ev] parameters:@[] error:&e];
    id<CHHapticPatternPlayer> player = pat ? [p.engine createPlayerWithPattern:pat error:&e] : nil;
    [player startAtTime:CHHapticTimeImmediate error:&e];
}

} // namespace

void StartGamepads(IosBackend* b) {
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    [nc addObserverForName:GCControllerDidConnectNotification object:nil queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* n) { Connect(b, (GCController*)n.object); }];
    [nc addObserverForName:GCControllerDidDisconnectNotification object:nil queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* n) { Disconnect(b, (GCController*)n.object); }];
    for (GCController* c in [GCController controllers]) Connect(b, c);
}

void PollGamepads(IosBackend* b) {
    for (Pad& p : Pads()) {
        GCExtendedGamepad* g = p.c.extendedGamepad;
        if (!g) continue;
        PadSnapshot s;
        s.lx = g.leftThumbstick.xAxis.value; s.ly = g.leftThumbstick.yAxis.value;
        s.rx = g.rightThumbstick.xAxis.value; s.ry = g.rightThumbstick.yAxis.value;
        s.lt = g.leftTrigger.value; s.rt = g.rightTrigger.value;
        s.a = g.buttonA.pressed; s.b = g.buttonB.pressed; s.x = g.buttonX.pressed; s.y = g.buttonY.pressed;
        s.l1 = g.leftShoulder.pressed; s.r1 = g.rightShoulder.pressed;
        s.l3 = g.leftThumbstickButton.pressed; s.r3 = g.rightThumbstickButton.pressed;
        s.up = g.dpad.up.pressed; s.down = g.dpad.down.pressed; s.left = g.dpad.left.pressed; s.right = g.dpad.right.pressed;
        s.menu = g.buttonMenu.pressed; s.options = g.buttonOptions.pressed; s.home = g.buttonHome.pressed;
        b->PadState(p.index, s);
        b->PadInfoChanged(p.index, InfoOf(p.c));   // battery changes while playing
        if (IosGamepad* pad = b->PadAt(p.index)) {
            if (pad->RumbleSerial() != p.rumbleSeen) { p.rumbleSeen = pad->RumbleSerial(); PlayRumble(p, *pad); }
        }
    }
}

} // namespace okay::ios::apple
