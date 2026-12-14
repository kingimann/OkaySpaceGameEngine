#pragma once
// The device simulator (feature map 12.9.4 and 12.9.5), the UI part: the Game view's Device controls, the Simulator window's
// toolbar and its sensors and environment panel, the on-screen keyboard, touch points, the rotate animation, the app
// screens (home, lock, call), screenshots and screen recording, and what the frame loop feeds the game (touches, keys,
// the motion sensors, the Screen API, the device status, app events, the conditions). Drawn with OkayUI through the
// editor's Dear-ImGui-named API (okayui/probe/imgui.h); the device pictures are in DeviceFrameDraw.hpp, the maths and the
// device table in DeviceEmulatorModel.hpp (tested without a UI). editor/main.cpp only calls these.
#include "imgui.h"
#include "DeviceEmulatorModel.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay { class Scene; }

namespace oked {

// ---- the device and its settings (kept per project: <project>/ProjectSettings/device_emulator.cfg) ----
bool DevEmuActive();                                   // a device is picked
const okay::devemu::DeviceSpec* DevEmuDevice();        // the picked device (null: off)
okay::devemu::Orientation DevEmuOrientation();
void DevEmuScreenPixels(int& w, int& h);              // the picked device's screen as it is turned (0 x 0: off)
/// A number that grows whenever the picked device, its orientation or the safe-area insets the game sees change (the UI editor
/// and the game UI tools re-lay-out when it moves). Starts at 0.
int DevEmuGeneration();
/// The old editor-wide keys of okay_settings.txt (gamedevice, gamedevice2, gamedeviceland, gamesafearea): true when `key`
/// was one. A project's own file, once loaded, wins over them.
bool DevEmuLoadLegacySetting(const std::string& key, int value);
/// The lines SaveSettings writes for those keys (so an older editor still finds the device).
std::string DevEmuLegacySettingLines();
/// Read the project's settings file (none yet: keep what okay_settings.txt said). "" = no project.
void DevEmuLoadProject(const std::string& projectDir);
void DevEmuSave();

// ---- the Game view ----
/// The Device dropdown, then the device's own controls (rotate, zoom, Back, the "..." menu with everything else).
/// Returns true while a device is picked (the Screen dropdown is not shown then).
bool DevEmuToolbar(bool playing, float deviceW = 0.0f);   // deviceW: the Device dropdown's width (0: its usual 170 px times the UI scale)
/// Where the device screen goes in a region of the view: its top-left, its size, and the HUD preview scale (view units
/// per device pixel). `fitOnly`: always Fit (the UI editor). With no device: false, nothing set.
bool DevEmuPlace(ImVec2 origin, ImVec2 avail, bool fitOnly, ImVec2& pos, ImVec2& size, float& resScale);
/// How many more devices are shown beside it (0..3), and the region of each: cell 0 is the main device.
int DevEmuExtraCount();
ImVec2 DevEmuCell(ImVec2 origin, ImVec2 avail, int cell, ImVec2& cellSize);
/// Draw an extra device: Begin sets the engine's screen state (UICanvas, safe area, HUD scale) for it and gives its
/// screen; the caller draws the scene there; End puts the main device's back.
bool DevEmuBeginExtra(int i, ImVec2 origin, ImVec2 avail, ImVec2& pos, ImVec2& size, float& resScale);
void DevEmuEndExtra(ImDrawList* dl);
/// The frame behind the screen (before the game) and what lies on it (after the game): corners, cut-out, status bar,
/// home bar or navigation buttons, the safe-area tint, the keyboard, touch points. The overlay also takes the clicks on
/// the keyboard and the navigation buttons.
void DevEmuDrawBody(ImDrawList* dl, ImVec2 sp, ImVec2 se);
void DevEmuDrawOverlay(ImDrawList* dl, ImVec2 sp, ImVec2 se, bool playing, bool hovered);
/// Turn everything drawn between Begin and End by the rotate animation (no-op when it is not running).
void DevEmuRotateBegin(ImDrawList* dl);
void DevEmuRotateEnd(ImDrawList* dl, ImVec2 regionPos, ImVec2 regionSize);
/// Where the Game view's labels go so the notch, status bar and rounded corner do not hide them.
void DevEmuLabelOffsets(float& drop, float& in);
/// The pixel size the game's 3D picture is rendered at for the device being drawn (its own resolution). False: no device.
bool DevEmuRenderSize(float canvasW, float canvasH, float framebufferScale, int& w, int& h);
/// Which of the editor's 3D view textures the device being drawn uses (1 = the Game view's; extra devices 4, 5, 6).
int DevEmuRenderSlot();

// ---- the UI editor (the Scene window's UI view and the UI tab) ----
/// The UI view draws the game screen at `sp`..`se` (after its zoom). With a device picked, Begin makes the engine's screen facts
/// the device's for the drawing and the editing (UICanvas size, DPI, orientation and theme, UISafeInsets, no keyboard), so
/// anchors, Safe Area containers and Constant Physical Size canvases lay out as on the phone; End puts back what was there.
/// False (nothing changed) with no device.
bool DevEmuUIEditBegin(ImVec2 sp, ImVec2 se);
void DevEmuUIEditEnd();
/// Between Begin and End: the device's body behind the screen, and over the UI its rounded corners, cut-out, status bar, home
/// bar and the safe-area tint.
void DevEmuUIEditBody(ImDrawList* dl);
void DevEmuUIEditOverlay(ImDrawList* dl);
/// The UI view's toolbar part: the device dropdown and the rotate button. True while a device is picked.
bool DevEmuUIEditToolbar();

// ---- the frame loop ----
/// The mouse as a finger: turn this frame's pointer (game pixels, the buttons pressed on the Game view) into touch
/// events, and rewrite the mouse the game sees as a phone's (no hover, the left button while a finger is down).
/// False (nothing changed) when no device or touch input is off.
bool DevEmuFeedPointer(float& x, float& y, unsigned& mask, bool twoFinger, bool pan);
/// What the on-screen keyboard and the Back button typed since the last call.
std::string DevEmuTakeTyped();
int DevEmuTakeBackspaces();
bool DevEmuTakeEnter();
bool DevEmuTakeBack();
/// Once a frame, after the Game view: the Screen API (size, dpi, orientation, safe area, keyboard, theme), the motion
/// sensors, auto-rotate, the device status (battery, connection, location, language, volume), the app's pause, the
/// network condition, "this is a touch screen"; and their desktop values back when it is off. While playing, the app
/// events (pause / resume, low memory, buttons) go to `scene`'s scripts.
void DevEmuPublish(bool playing, okay::Scene* scene);
/// The frame cap to sleep to: the device's cap while playing on it (its own setting, or its screen's refresh rate),
/// when lower than the editor's.
int DevEmuFpsCap(int editorCap, bool playing);
/// The low-end throttle: extra seconds to sleep after a frame whose work took `workSeconds` (0 when off). An
/// approximation of a slower device, not its real speed.
double DevEmuThrottleSleep(double workSeconds, bool playing);
/// True while the device turns the desktop mouse into a finger: the wheel and the right / middle buttons stay out of the game.
bool DevEmuTouchOnly();
/// Screen recording: true when a frame is due now, with the device screen's rectangle in the main window's pixels;
/// then hand the cut-out picture to DevEmuRecordFrame.
bool DevEmuRecordDue(int& x, int& y, int& w, int& h);
void DevEmuRecordFrame(const std::vector<std::uint8_t>& rgba, int w, int h);

// ---- the Simulator window (View > Simulator) ----
/// The window is open (saved with the editor settings: "devsimwindow").
bool& DevEmuSimulatorShown();
/// Open it (a device is picked when none is).
void DevEmuOpenSimulator();
/// True while the Simulator window was drawn last frame with a device: it shows the game, the Game view a note.
bool DevEmuSimulatorHostsGame();
/// The window's toolbar: device, rotate left / right, Home, Lock, volume, screenshot, record, zoom, the side panel.
void DevEmuSimulatorToolbar(bool playing);
/// Width of the sensors and environment panel on the window's right (0 when hidden), and the panel itself.
float DevEmuSidePanelWidth(float windowWidth);
void DevEmuSimulatorSidePanel(bool playing);
/// Call once a frame from the window's body, so DevEmuSimulatorHostsGame knows it is shown.
void DevEmuMarkSimulatorDrawn();
/// The app screens over the game (home, lock, call) and the volume pop-up, with their clicks. After DevEmuDrawOverlay.
void DevEmuDrawAppLayer(ImDrawList* dl, bool hovered);
/// Dev screenshot hook (call once a frame): OKAY_UI_SIM="device=iphone-17-pro;turn=landscape_left;prompt=camera;usage=To scan
/// cards" opens View > Simulator with that device, turns it, and shows the permission dialog a game's request would show.
void DevEmuDevHook();
/// A screenshot asked for: its file and the device screen's rectangle in the main window's pixels. False: none due.
bool DevEmuTakeShot(std::string& path, int& x, int& y, int& w, int& h);

} // namespace oked
