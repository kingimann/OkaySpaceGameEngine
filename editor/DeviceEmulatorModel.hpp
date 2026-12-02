#pragma once
// The Game view's device emulator (feature map 12.9.4), the part with no UI library: the device table, the screen and
// safe-area geometry per orientation, placing the screen in the view (Fit / 100% / zoom), the mouse-as-finger touch
// emulation (a second finger for pinch, rotate and two-finger pan), the on-screen keyboard, the motion sensor, the
// rotate animation, the slow-device and network conditions, the multi-device layout, screenshot names and the
// per-project settings file, and the Simulator window's parts (feature map 12.9.5): performance profiles, sensors (tilt,
// gyro, shake), location presets, the app lifecycle (Home, Lock, a call, low memory), hardware buttons, network
// conditions with timing, physical-size zoom and the screen recording file. Drawn by editor/DeviceEmulator.cpp and
// editor/DeviceFrameDraw.cpp (OkayUI, through the editor's Dear-ImGui-named API); tested by tests/test_device_emulator.cpp.
//
// Written for this engine from public device spec sheets (screen pixels, pixel density) and the platforms' public
// layout documentation (iOS safe-area insets in points, Android status / navigation bar heights in dp); every number in
// the table is our own reading of those, rounded. No simulator or SDK code, frames or pictures: the frame is drawn by our
// own vector code from these numbers.
#include "okay/Platform/Hardware.hpp"   // the simulated device as okay::hw facts (tier)
#include "okay/Platform/Mobile.hpp"     // orientation allow-list, permissions, vibration
#include "okay/Platform/Platform.hpp"   // the lifecycle events a button raises
#include "../shared/OnScreenKeyboard.hpp"   // shared/: the keyboard's key rows and kinds
#include <cstdint>
#include <string>
#include <vector>

namespace okay::devemu {

struct Pt { float x = 0.0f, y = 0.0f; };
struct Box {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    bool Contains(Pt p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
};
/// Lengths in from each edge of a screen.
struct Insets { float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f; };

enum class Platform : unsigned char { Ios, Android };
enum class Form : unsigned char { Phone, Foldable, Tablet };
/// What the front camera takes out of the screen. HomeButton: an older phone with a forehead and a chin (no cut-out).
enum class Cutout : unsigned char { None, Notch, Island, PunchHole, HomeButton };
/// How the system is driven: a gesture bar, Android's three buttons (back, home, recents), or a round home button.
enum class Nav : unsigned char { Gesture, ThreeButton, HomeButton };
/// The device's turn. LandscapeLeft: turned a quarter counter-clockwise, its top edge (the camera) on the left.
enum class Orientation : unsigned char { Portrait, LandscapeLeft, PortraitUpsideDown, LandscapeRight };
/// How fast a device is, roughly: a recent flagship, a mid-range phone, a budget or old one.
enum class Tier : unsigned char { High, Mid, Low };

/// One device. Pixel sizes are the portrait screen. Lengths in `pt` are the platform's own units (iOS points, Android
/// dp): pixels = pt * scale.
struct DeviceSpec {
    std::string id, name;
    Platform platform = Platform::Android;
    Form form = Form::Phone;
    int width = 1080, height = 2400;   // portrait pixels
    float ppi = 400.0f;                // pixels per inch of the real screen
    float scale = 2.625f;              // pixels per point / dp
    float cornerPt = 0.0f;             // screen corner radius
    Cutout cutout = Cutout::None;
    float cutoutWPt = 0.0f, cutoutHPt = 0.0f;   // the camera shape (a punch hole: its diameter)
    float topPt = 24.0f;               // portrait: status bar and camera, from the top
    float bottomPt = 0.0f;             // portrait: home indicator / navigation bar, from the bottom
    float landSidePt = 0.0f;           // landscape: the camera side
    float landBottomPt = 0.0f;         // landscape: home indicator / navigation bar
    float landTopPt = 0.0f;            // landscape: status bar (0: hidden, as on an iPhone)
    bool bothSides = false;            // landscape: the camera side's inset on both sides (iOS keeps the layout symmetric)
    Nav nav = Nav::Gesture;
    bool upsideDown = false;           // the system turns to portrait upside down (tablets)
    int ramMB = 4096;                  // the device's memory (the makers' published figure, rounded)
    int refreshHz = 60;                // the screen's top refresh rate
    Tier tier = Tier::Mid;             // our own rough speed class (not a benchmark)
    // Who made it and when (the makers' announcements); 0 / "" for a custom device.
    std::string maker;                 // "Apple", "Google", "Samsung" ... ("Generic" for the stand-in rows)
    int year = 0, month = 0;           // release (first sale) year and month
    float inches = 0.0f;               // the screen's diagonal
    std::string osAtLaunch;            // "iOS 18", "Android 14"
    std::uint32_t estimated = 0;       // which values are our own estimate, not a published figure (kEst... bits)
};
/// The `estimated` bits: a value the maker does not publish, worked out from what it does publish (the screen resolution, the
/// cut-out's size in its pictures, the platform's bar heights). Shown as "estimated" in the simulator.
enum EstimatedBits : std::uint32_t {
    kEstCorner = 1u,     // the screen's corner radius
    kEstInsets = 2u,     // the safe-area insets (Android makers publish none; iOS documents them per model)
    kEstCutout = 4u,     // the camera cut-out's size
    kEstMemory = 8u,     // the memory (Apple publishes none)
    kEstDate = 16u,      // a stand-in device ("Generic"): a typical year, not one model's
};
/// "corner, insets" for the bits that are set ("" for none).
std::string EstimatedText(std::uint32_t bits);
/// The device picker's list: the table's devices grouped by maker (Apple, Google, Samsung, OnePlus, Xiaomi, Motorola, Nothing, Sony,
/// then other makers A-Z, the Generic stand-ins last), newest first in each group (by year and month, then name). `search`
/// keeps the devices whose name, maker, id or year contains every word of it (any case); "" keeps all.
std::vector<const DeviceSpec*> PickerOrder(const std::string& search);

/// The built-in devices. The first 24 are in the order of the old list (okay_settings.txt "gamedevice2" 1..24).
const std::vector<DeviceSpec>& Devices();
/// The device with this id: the table's, or `custom` for "custom". Null for "" (emulator off) or an unknown id.
const DeviceSpec* FindDevice(const std::string& id, const DeviceSpec* custom = nullptr);
/// The id for an old saved index ("gamedevice2": 0 off, 1..24 the old list). "" for 0 or a number out of range.
std::string LegacyDeviceId(int index);
/// The old list's index of a device (0 when it is not one of the old 24).
int LegacyDeviceIndex(const std::string& id);
/// The even older short list ("gamedevice": 0..10), mapped through it to an id.
std::string LegacyShortListId(int value);
/// A custom device to start editing from (a 1080 x 2400 punch-hole phone).
DeviceSpec DefaultCustomDevice();
/// Keep a custom device sane: pixel sizes 64..8192, density 50..1000, scale 0.5..5, insets 0..half the screen, memory
/// 256..65536 MB, refresh 24..240 Hz. Its id stays "custom" or "customN" (N 2..kMaxCustomDevices); anything else becomes "custom".
void ClampCustomDevice(DeviceSpec& d);
/// The id of the n-th custom device (0: "custom", 1: "custom2", ...).
std::string CustomDeviceId(int n);
constexpr int kMaxCustomDevices = 8;

const char* PlatformName(Platform p);
const char* FormName(Form f);
const char* CutoutName(Cutout c);
const char* OrientationName(Orientation o);   // "Portrait", "Landscape left", ...
inline bool IsLandscape(Orientation o) { return o == Orientation::LandscapeLeft || o == Orientation::LandscapeRight; }
/// Degrees the device is turned counter-clockwise: 0, 90, 180, 270.
int OrientationDegrees(Orientation o);
Orientation TurnLeft(Orientation o);    // a quarter counter-clockwise
Orientation TurnRight(Orientation o);   // a quarter clockwise

// ---- the screen in device pixels --------------------------------------------------------------------------------
void ScreenPixels(const DeviceSpec& d, Orientation o, int& w, int& h);
/// The parts a game's UI should keep clear of, in device pixels, for the screen as it is turned.
Insets SafeInsetsPx(const DeviceSpec& d, Orientation o);
/// The status bar's height at the top of the screen (0 when the system hides it in this orientation).
float StatusBarPx(const DeviceSpec& d, Orientation o);
/// The home indicator's / navigation bar's height at the bottom.
float HomeBarPx(const DeviceSpec& d, Orientation o);
float CornerPx(const DeviceSpec& d);
/// The camera cut-out on the screen as it is turned: an axis-aligned box (in device pixels) and its corner radius.
struct CutoutShape { Cutout kind = Cutout::None; Box box; float radius = 0.0f; };
CutoutShape CutoutPx(const DeviceSpec& d, Orientation o);

// ---- placing the screen in the view -------------------------------------------------------------------------------
/// Fit: as large as fits (with room for the frame). Actual: one device pixel per display pixel. Percent: that zoom of Actual.
/// Physical: the real phone's size on this monitor (the monitor's pixels per inch against the device's).
enum class Zoom : unsigned char { Fit, Actual, Percent, Physical };
struct Placement {
    Box screen;           // the device screen in view units (Dear ImGui's logical pixels)
    float scale = 1.0f;   // view units per device pixel
};
/// `framebufferScale`: display pixels per view unit (2 on a high-DPI display), so Actual is truly 1:1 on the display.
/// `pan` moves a zoomed screen that is larger than the view (view units). `frameRoom` is kept free around a Fit screen.
Placement PlaceScreen(Box view, int screenW, int screenH, Zoom zoom, float percent, float framebufferScale, Pt pan, float frameRoom);
/// The zoom (percent of Actual) that shows the device at its real size on a monitor of `monitorPpi` display pixels per
/// inch: 100 * monitorPpi / devicePpi. Pass the result as Zoom::Percent.
float PhysicalZoomPercent(float devicePpi, float monitorPpi);
/// A monitor's pixels per inch from a measured length: `pixels` display pixels cover `millimetres` of the real screen
/// (the calibration card: a bank card is 85.6 mm wide). 0 when either is not positive.
float MonitorPpiFromLength(float pixels, float millimetres);
constexpr float kCardWidthMm = 85.6f;   // ISO/IEC 7810 ID-1 card width
/// The room Fit keeps around the screen for the frame: 6% of the view's short side plus 10 units.
float FrameRoom(Box view);
/// A point in the view to the game's own pixels (Input::MousePosition, touches, UI): measured from the screen's corner.
Pt ViewToGame(const Placement& p, Pt view);
Pt GameToView(const Placement& p, Pt game);
/// A point in the view to device pixels and back.
Pt ViewToDevice(const Placement& p, Pt view);
Pt DeviceToView(const Placement& p, Pt device);
/// Screen pixels per inch as the game's pixels go: the device's density times the on-screen scale, so a length of dpi
/// game pixels is one inch of the real phone.
float GameDpi(const DeviceSpec& d, const Placement& p);
/// The size the game's 3D picture is rendered at: the device's own pixels (capped at `cap` per side, keeping the shape),
/// or the on-screen size when `deviceResolution` is off.
void RenderSize(int screenW, int screenH, const Placement& p, float framebufferScale, bool deviceResolution, int cap, int& w, int& h);

// ---- what the scripts' Screen API reports (okay::UICanvas, okay::UISafeInsets) --------------------------------------
struct ScreenReport {
    float width = 0.0f, height = 0.0f;   // game pixels
    float dpi = 96.0f;
    int orientation = -1;                // UICanvas::Orientation (0..3)
    Insets safe;                         // fractions of the width / height, the keyboard included
    float keyboardHeight = 0.0f;         // game pixels
    bool darkTheme = false;
};
/// `keyboardGamePx`: the on-screen keyboard's height in game pixels (0 = hidden); it is outside the safe area.
ScreenReport MakeScreenReport(const DeviceSpec& d, Orientation o, const Placement& p, float keyboardGamePx, bool darkTheme);
/// Write a report into the engine's Screen state, or put the desktop values back (96 dpi, no orientation, no insets).
void ApplyScreenReport(const ScreenReport& r);
void ResetScreenReport();

// ---- touch: the mouse is a finger -----------------------------------------------------------------------------------
struct TouchEvent { long long id = 0; int state = 0; Pt pos; };   // state: 0 down, 1 moved, 2 up (Input::FeedTouch)
/// The pointer this frame, in game pixels. `twoFinger`: the modifier for a second finger (pinch / rotate around the
/// screen centre); `pan` with it: the two fingers move together (two-finger pan).
struct PointerFrame { Pt pos; bool down = false; bool twoFinger = false; bool pan = false; };
class TouchEmulator {
public:
    static constexpr long long kFirstId = 0x5EED0001LL;   // ids no real finger device uses
    /// Turn this frame's pointer into touch events. A press outside `screen` (game pixels) or inside `exclude` (the
    /// on-screen keyboard) starts no finger; a finger that slides off the screen stays at its edge.
    void Update(const PointerFrame& in, Box screen, Box exclude, std::vector<TouchEvent>& out);
    /// Lift every finger (the emulator turned off, Play stopped).
    void Release(std::vector<TouchEvent>& out);
    int Fingers() const { return m_down ? (m_two ? 2 : 1) : 0; }
    Pt Finger(int i) const { return i == 0 ? m_p0 : m_p1; }
    /// Where the second finger is or would be (shown while the modifier is held, before pressing).
    static Pt Mirror(Pt p, Pt centre) { return Pt{2.0f * centre.x - p.x, 2.0f * centre.y - p.y}; }
private:
    bool m_down = false, m_two = false;
    Pt m_p0, m_p1, m_panOffset;
    long long m_id0 = kFirstId, m_id1 = kFirstId + 1, m_next = kFirstId;
};

// ---- the on-screen keyboard ----
using KeyKind = okaykb::KeyKind;   // the one set of key kinds (shared/OnScreenKeyboard.hpp; OkayConsole's pad keyboard too)
struct KeyCap { Box box; KeyKind kind = KeyKind::Char; char ch = 0; std::string label; };
struct KeyboardLayout { Box area; std::vector<KeyCap> keys; };
/// Its height on a screen of w x h game pixels: about 40% of a portrait phone, 55% of a landscape one, 33% of a tablet;
/// `bottomInset` (the home bar) is added below the keys.
float KeyboardHeight(float w, float h, bool tablet, float bottomInset);
/// The keys (letters, or digits and symbols with `symbols`; capitals with `shift`), at the bottom of the screen.
KeyboardLayout LayoutKeyboard(float w, float h, bool tablet, float bottomInset, bool shift, bool symbols);
const KeyCap* KeyAt(const KeyboardLayout& k, Pt p);

// ---- motion sensor ---------------------------------------------------------------------------------------------------
struct Vec3f { float x = 0.0f, y = 0.0f, z = 0.0f; };
/// Gravity in the device's axes (Input::FeedAcceleration) for a device tilted `pitchDeg` back from upright (90 = flat
/// face up) and rolled `rollDeg` about the screen's normal (+ = its right side down).
Vec3f TiltToGravity(float pitchDeg, float rollDeg);
/// Auto-rotate: the orientation gravity asks for, or `current` when it is not clearly one (flat, or between two).
Orientation OrientationForGravity(Vec3f g, Orientation current, bool allowUpsideDown);

// ---- the rotate animation ----------------------------------------------------------------------------------------------
/// The screen turning from one orientation to the next over `seconds`, eased. Angle() is how far the drawing is still
/// turned away from the new orientation (degrees, counter-clockwise; 0 when done).
class RotateAnimation {
public:
    void Start(Orientation from, Orientation to, double now, double seconds = 0.35);
    float Angle(double now) const;
    bool Running(double now) const { return m_running && now < m_t0 + m_len; }
private:
    float m_delta = 0.0f;
    double m_t0 = 0.0, m_len = 0.35;
    bool m_running = false;
};

// ---- conditions ---------------------------------------------------------------------------------------------------------
/// Online: the desktop's own network, unchanged. The numbers for the others are our own rough figures for a typical
/// connection of that kind (not a measurement of any carrier). Slow is the old name of Slow3G (saved as 1).
enum class Network : unsigned char { Online, Slow3G, Offline, Lte, Wifi, Slow = Slow3G };
constexpr int kNetworkCount = 5;
struct NetValues { bool enabled = false; float latencyMs = 0.0f, jitterMs = 0.0f, loss = 0.0f, bandwidthKBps = 0.0f; };
/// What the network simulator (okay::net::Simulator) gets for each condition (latency one way). Online: nothing changed.
NetValues NetworkValues(Network n);
const char* NetworkName(Network n);
/// What a script reads as the connection: "none" (Offline), "cellular" (Slow 3G, LTE) or "wifi" (WiFi, Online).
const char* NetworkReachability(Network n);
/// How long a request of `bytes` takes on the condition: one round trip (twice the one-way latency) plus the bytes at
/// its bandwidth. 0 for Online (not simulated); a negative number for Offline (it never arrives).
double TransferSeconds(Network n, double bytes);
/// The frame cap the editor sleeps to: the device's cap while it plays on an emulated device, when it is lower.
int EffectiveFpsCap(int editorCap, int deviceCap, bool playing, bool emulating);

// ---- performance profile (an approximation: the editor's PC is not the phone) -------------------------------------------
const char* TierName(Tier t);
/// How much longer a frame takes on the tier than on the PC, as a rough stand-in: High 1, Mid 1.6, Low 2.5.
float ThrottleFactor(Tier t);
/// The extra sleep that makes a frame whose own work took `workSeconds` look `factor` times as slow: work * (factor - 1),
/// never negative and at most `maxSleep`.
double ThrottleSleepSeconds(double workSeconds, float factor, double maxSleep = 0.1);
/// The frame cap for the device: `userCap` when set (> 0); else its screen's refresh rate when `matchRefresh`; else 0.
int DeviceFpsCap(const DeviceSpec& d, int userCap, bool matchRefresh);
/// Roughly how much memory one app may use before the system closes it: half of the device's memory (an
/// approximation; the real limit depends on the system and what else runs).
int MemoryBudgetMB(const DeviceSpec& d);

// ---- sensors -----------------------------------------------------------------------------------------------------------
enum class TiltPreset : unsigned char { Upright, FlatFaceUp, LandscapeLeft, LandscapeRight, UpsideDown, FaceDown };
constexpr int kTiltPresetCount = 6;
const char* TiltPresetName(TiltPreset p);
/// The tilt control's angles (TiltToGravity) for a preset.
void TiltPresetAngles(TiltPreset p, float& pitchDeg, float& rollDeg);
/// What the motion sensors read this frame: gravity (accelerometer, in g) and the turning rate (gyroscope, radians per
/// second about the device's x (across the screen), y (up the screen) and z (out of the screen) axes).
struct MotionFrame { Vec3f accel; Vec3f gyro; bool shaking = false; };
/// The tilt control turned into sensor readings: the gyroscope is how fast the tilt changed since the last update, and a
/// shake adds a fast side-to-side wobble (8 shakes a second, up to 2 g, fading out) for its length.
class MotionSim {
public:
    void Shake(double now, double seconds = 0.8);
    MotionFrame Update(double now, float pitchDeg, float rollDeg);
    bool Shaking(double now) const { return m_shake0 >= 0.0 && now < m_shake0 + m_shakeLen; }
private:
    double m_last = -1.0, m_shake0 = -1.0, m_shakeLen = 0.0;
    float m_pitch = 0.0f, m_roll = 0.0f;
};

// ---- location ----------------------------------------------------------------------------------------------------------
struct LocationPreset { const char* name; double latitude, longitude; };
/// A few well-known places (city centres, rounded to four decimals).
const std::vector<LocationPreset>& LocationPresets();
/// Latitude -90..90 and longitude -180..180, both finite.
bool ValidLocation(double latitude, double longitude);

// ---- the app's life on the phone: Home, Lock, a call, low memory, hardware buttons ---------------------------------------
enum class AppState : unsigned char { Running, Background, Locked, InCall };
const char* AppStateName(AppState s);
struct AppEvent {
    enum class Kind : unsigned char { Pause, Resume, LowMemory, Button };
    Kind kind = Kind::Pause;
    std::string detail;   // Pause: "background", "locked" or "call"; Button: "volume_up", "volume_down", "home", "lock"
};
/// The app's state as the phone's buttons change it. The game is paused in every state but Running: leaving Running sends
/// one Pause, coming back one Resume (moving between paused states sends nothing).
class Lifecycle {
public:
    AppState State() const { return m_state; }
    bool Paused() const { return m_state != AppState::Running; }
    /// Home: the app goes to the background; pressed again (or the app's icon), it comes back. From Locked or a call:
    /// back to the app.
    void Home(std::vector<AppEvent>& out);
    /// Lock / sleep: the screen goes off; pressed again it wakes to where it was (the app, or the home screen).
    void Lock(std::vector<AppEvent>& out);
    void IncomingCall(std::vector<AppEvent>& out);
    void EndCall(std::vector<AppEvent>& out);
    /// The system's low-memory warning (the state does not change).
    void LowMemory(std::vector<AppEvent>& out);
    /// A volume button: the level steps by one in 0..kVolumeSteps and a Button event goes to the game.
    void Volume(int direction, std::vector<AppEvent>& out);
    int VolumeLevel() const { return m_volume; }
    void SetVolumeLevel(int v);
    /// Back to Running with no events (Play stopped, the device changed).
    void Reset() { m_state = AppState::Running; m_beforeLock = AppState::Running; }
    static constexpr int kVolumeSteps = 16;
private:
    void Go(AppState to, std::vector<AppEvent>& out);
    AppState m_state = AppState::Running, m_beforeLock = AppState::Running;
    int m_volume = 10;
};

// ---- screen recording: an uncompressed AVI (RIFF) file -------------------------------------------------------------------
/// Writes 24-bit frames into an AVI file as they come (Microsoft's RIFF / AVI 1.0 layout: hdrl, movi with one '00db' chunk
/// a frame, idx1), the frame count and sizes patched in by Close. Plays in common players; large (no compression).
class AviWriter {
public:
    ~AviWriter();
    bool Open(const std::string& path, int width, int height, int fps);
    /// One frame, RGBA top row first, exactly width x height.
    bool AddFrame(const std::uint8_t* rgba);
    bool Close();
    bool IsOpen() const { return m_file != nullptr; }
    int Frames() const { return (int)m_offsets.size(); }
    int Width() const { return m_w; }
    int Height() const { return m_h; }
private:
    void* m_file = nullptr;   // std::FILE*
    int m_w = 0, m_h = 0, m_fps = 30;
    long m_moviStart = 0;
    std::vector<std::uint32_t> m_offsets;
};
/// The recording's size for a screen of w x h: scaled down (never up) so the longer side is at most `maxLong`, and both
/// sides even.
void RecordSize(int w, int h, int maxLong, int& outW, int& outH);
/// Nearest-pixel resize of an RGBA picture.
std::vector<std::uint8_t> ResizeRgbaNearest(const std::vector<std::uint8_t>& src, int sw, int sh, int dw, int dh);
/// "iPhone_16_Pro_20261130_101500.avi".
std::string RecordingName(const std::string& device, int y, int mo, int d, int h, int mi, int s);

// ---- several devices at once ----------------------------------------------------------------------------------------------
/// `n` cells (1..4) side by side in `view` (2 x 2 for four in a view taller than wide), `gap` apart.
std::vector<Box> SplitView(Box view, int n, float gap);

// ---- screenshots -------------------------------------------------------------------------------------------------------------
/// "iPhone_16_Pro_portrait_20261127_154502.png": letters and digits kept, the rest become one underscore.
std::string ScreenshotName(const std::string& device, Orientation o, int y, int mo, int d, int h, int mi, int s);
/// The w x h part at (x, y) of an RGBA picture sw x sh (clipped to it; empty when nothing is left).
std::vector<std::uint8_t> CropRgba(const std::vector<std::uint8_t>& src, int sw, int sh, int x, int y, int w, int h, int& outW, int& outH);

// ---- the status bar ------------------------------------------------------------------------------------------------------------
/// "9:41" (iOS) or "09:41" (Android, 24-hour).
std::string StatusClock(int hour, int minute, Platform p);

// ---- settings ---------------------------------------------------------------------------------------------------------------------
struct Settings {
    std::string device;                 // "" = off
    Orientation orientation = Orientation::Portrait;
    bool rotationLock = true;           // off: the tilt control turns the screen (auto-rotate)
    Zoom zoom = Zoom::Fit;
    float zoomPercent = 100.0f;
    bool safeArea = true, statusBar = true, touchInput = true, touchPoints = true, keyboard = true;
    bool darkTheme = false, deviceResolution = true;
    int fpsCap = 0;                      // 0 = the editor's own
    Network network = Network::Online;
    float tiltPitch = 0.0f, tiltRoll = 0.0f;
    int battery = 80;
    bool charging = false;
    std::vector<std::string> extra;      // more devices shown beside it (up to 3)
    DeviceSpec custom = DefaultCustomDevice();
    std::vector<DeviceSpec> moreCustom;  // more custom devices ("custom2" ...), up to kMaxCustomDevices - 1
    // The Simulator window (feature map 12.9.5).
    bool locationOn = false;
    double latitude = 51.5074, longitude = -0.1278;
    std::string language;                // the system language the game sees ("" = the editor's)
    bool matchRefresh = false;           // cap Play at the device screen's refresh rate
    bool throttle = false;               // pad each frame to the device tier's rough speed
    bool fingerIsMouse = true;           // the first finger also drives the mouse's left button, as the phone's system does
    float monitorPpi = 0.0f;             // this monitor's pixels per inch for the Physical zoom (0 = from the display's DPI)
    bool sidePanel = true;               // the Simulator window's sensors and environment panel is open
};
/// The device with this id among the table and the settings' custom devices.
const DeviceSpec* FindDevice(const std::string& id, const Settings& s);
constexpr int kMaxExtraDevices = 3;
/// The file's text (key=value lines) and back. Unknown keys are skipped; a bad number keeps the old value.
std::string WriteSettings(const Settings& s);
void ParseSettings(const std::string& text, Settings& s);
/// The old editor-wide keys in okay_settings.txt (frozen names): gamedevice, gamedevice2, gamedeviceland, gamesafearea.
/// True when `key` was one of them.
bool ApplyLegacySetting(Settings& s, const std::string& key, int value);
// ---- the shared Mobile layer (okay/Platform/Mobile.hpp, Lifecycle.hpp, Hardware.hpp): the simulator as a stand-in phone ------------
/// The simulator's orientation number as the engine's (the same order: portrait, landscape left, upside down, landscape right).
inline okay::mobile::Orientation ToMobile(Orientation o) { return (okay::mobile::Orientation)(int)o; }
/// May the screen turn to `o`? The device must allow it (upside down only where `upsideDown`) and the game's allow-list
/// (the project's Mobile setting, narrowed by a script's Device.LockOrientation) must have it.
bool RotateAllowed(const DeviceSpec& d, Orientation o, std::uint32_t allowedMask);
/// The platform lifecycle events a simulated app event raises, in order, as a phone's system would send them: Pause -> AppWillSuspend,
/// AppSuspended; Resume -> AppWillResume, AppResumed; LowMemory -> AppLowMemory; a button -> none (it stays on_device_button).
std::vector<okay::platform::EventType> PlatformEventsFor(const AppEvent& e);
/// The device as okay::hw facts, so Hardware's one quality pick gives its tier: form (phone / tablet), maker and model, memory,
/// cores and GPU class from the speed class (High: 8 cores, High GPU; Mid: 8 cores, Mid GPU; Low: 4 cores, Low GPU - our own rough
/// stand-ins, not the real chips), the portrait screen, its density and whether a camera cut-out takes part of it. The rest of `s`
/// (the PC's CPU name, drives) is left as it was.
void FillHardware(const DeviceSpec& d, okay::hw::Snapshot& s);
/// A permission dialog as the device's system would word it. iOS: "Allow "Game" to use your camera?" with the project's usage text
/// (NS...UsageDescription) as its body, buttons "Allow" / "Don't Allow". Android: "Allow Game to take pictures and record video?" and
/// "While using the app" / "Don't allow"; the usage text is not shown by Android (the game shows its own rationale first).
struct PermissionPrompt { std::string title, body, allow, deny; };
/// The game's name for a system dialog: the build's product name when the person set one (not the default "MyGame"), else the
/// project folder's name (trailing separators ignored), else "" (the dialog then says "the game").
std::string GameDisplayName(const std::string& buildName, const std::string& projectDir);
PermissionPrompt MakePermissionPrompt(Platform p, okay::mobile::Permission perm, const std::string& gameName, const std::string& usage);
/// How far the frame is pushed sideways `now` seconds into a vibration that started at `start` and lasts `seconds` (strength 0..1):
/// a 30 Hz wobble of up to 4 view units, fading out; 0 outside it.
float VibrationShake(double start, double seconds, float strength, double now);
/// The thermal states the panel offers, as hw::ThermalState names.
const char* ThermalLabel(okay::hw::ThermalState t);

/// The project file's name inside ProjectSettings/ and its place in an older project.
inline const char* kSettingsFile = "device_emulator.cfg";
inline const char* kLegacySettingsFile = ".okay/device_emulator.cfg";

} // namespace okay::devemu
