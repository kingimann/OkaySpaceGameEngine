#pragma once
// The device simulator's pictures (feature map 12.9.4 / 12.9.5): a generic device body around the screen (rounded
// corners, side buttons, a forehead and chin with a round home button on older models), and what lies on the screen
// (the safe-area tint, the status bar, the gesture bar or three navigation buttons, the rounded screen corners, the
// notch / pill / punch-hole camera), plus the screens the simulator shows instead of the game (the home screen, the lock
// screen, an incoming call) and the volume pop-up.
//
// Every shape is our own vector drawing from the numbers in DeviceEmulatorModel.hpp: no maker's frame artwork, picture
// or logo. Drawn into OkayUI's draw list through the editor's Dear-ImGui-named API (okayui/probe/imgui.h), so the same
// code runs in the editor and in the headless golden test (okayui/tests/test_okayui_port_devframe.cpp).
#include "imgui.h"
#include "DeviceEmulatorModel.hpp"

namespace oked::devframe {

namespace dm = okay::devemu;

/// What the status bar and the screen show.
struct Look {
    bool dark = false;          // the system's dark theme
    bool statusBar = true;
    bool safeArea = true;       // tint the parts the camera, corners and bars cover
    int battery = 80;           // 0..100
    bool charging = false;
    dm::Network network = dm::Network::Online;
    int hour = 9, minute = 41;  // the status bar's clock
    bool location = false;      // the location arrow in the status bar
};

/// The body's colour (the screen corners and the notch are painted in it).
ImU32 BodyColour(const dm::DeviceSpec& d);
/// The bezel widths around the screen (view units) for a screen whose short side is `shortSide`. `cornerRadius` (view
/// units): the bezel is at least wide enough that the screen's square corners stay inside the rounded body.
void Bezels(const dm::DeviceSpec& d, dm::Orientation o, float shortSide, float& left, float& top, float& right, float& bottom,
            float cornerRadius = 0.0f);
/// Text centred on a point, at a pixel size.
void CentredText(ImDrawList* dl, float size, ImVec2 centre, ImU32 colour, const char* text);

/// The body behind the screen (draw before the game): shadow, body, rim, side buttons, the home button and earpiece.
void DrawBody(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p);
/// What lies on the screen (draw after the game): safe-area tint, status bar, navigation, corners, camera.
void DrawOverlay(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look);
/// The safe-area tint alone (DrawOverlay calls it when look.safeArea): the parts the camera, corners and bars cover.
void DrawSafeAreaTint(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p);
/// The status bar alone (DrawOverlay calls it when look.statusBar).
void DrawStatusBar(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look);
/// The navigation bar alone; returns the Back button's centre (view units) on a three-button device, else (-1, -1).
ImVec2 DrawNavigation(ImDrawList* dl, const dm::DeviceSpec& d, dm::Orientation o, const dm::Placement& p, const Look& look);
/// The screen shown instead of the game while the app is not running: a home screen of plain rounded tiles (the game's
/// own tile marked), the lock screen (the time on black) or the incoming-call screen (a caller, Decline and Accept).
/// Nothing for AppState::Running.
void DrawAppScreen(ImDrawList* dl, const dm::DeviceSpec& d, const dm::Placement& p, dm::AppState s, const Look& look);
/// Where the call screen's Decline and Accept buttons are (view units) and their radius.
void CallButtons(const dm::Placement& p, ImVec2& decline, ImVec2& accept, float& radius);
/// The volume pop-up at the screen's side: `level` of `steps`, faded by `alpha` (0..1).
void DrawVolumePopup(ImDrawList* dl, const dm::Placement& p, int level, int steps, float alpha);

} // namespace oked::devframe
