#pragma once
// OkayInput stage 3: controller capture and replay (docs/engine/input_plan.md, stage 3 and section 13.2).
//
// A capture is the stream of what each connected controller reported, with its frame number and time, in a small text
// file of our own (".okaypadcap"). A replay turns the file back into fake controllers (ReplayGamepad) that go into the
// same PadSet as real ones, so everything after it runs as it does live: the slot memory, the device model, a saved
// Controller Setup mapping, the remapping profile (PadRemap.hpp), Input and the actions. Uses: a bug report ("here is
// exactly what my pad did"), a test fixture made from the owner's real pad, and replaying a play session in the player
// with the same scene and random seed.
//
// It works one level above the operating system: on platform::Gamepad (the sticks, triggers and buttons the host gives,
// plus the numbered raw axes, buttons and hats), so it works with every backend (XInput, Raw Input HID, evdev, the web).
// It does not hold the HID report bytes themselves; that capture (OKAY_HID_CAPTURE) comes with the protocol drivers of
// stages 10 and 11, which are what would read them back.
//
// The file, version 1. One record per line, fields split by spaces, '#' starts a comment line:
//   okaypadcap 1                       first line
//   note <text>                        optional: free text, the player writes "scene=<path>"
//   seed <n>                           optional: the random seed the run used (decimal)
//   c <frame> <ms> <slot> v=<hex> p=<hex> bus=<n> type=<n> map=<0|1> na=<n> nb=<n> nh=<n> pw=<n> name=<rest of line>
//                                      a controller connected in capture slot <slot> (0..7)
//   s <frame> <ms> <slot> <a0> .. <a5> <buttons hex> pw=<n> [ra=<v,v,..>] [rb=<0101..>] [rh=<v,v,..>]
//                                      its full state, written only when it changed: the six axes in
//                                      platform::GamepadAxis order (-32768..32767), the 15 buttons as bits in
//                                      platform::GamepadButton order, the battery, then the raw axes, buttons, hats
//   d <frame> <ms> <slot>              it was unplugged
//   e <frame> <ms>                     where the capture ends
// Frames and times never go down. The serial number is never written (section 6.3: captures hold only controls).
// A reader refuses a newer version, unknown record letters, out-of-range numbers and more than the limits below, so a
// file from a bug report cannot make it allocate without bound.
//
// Written for this project from the plan's own description (sections 6.3 and 12) and the platform::Gamepad interface;
// no other project's capture format or code was used.
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/Platform/Platform.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okay {

namespace padcap {
constexpr int kVersion = 1;
constexpr int kSlots = Input::kMaxGamepads;
constexpr int kMaxRawAxes = 32, kMaxRawButtons = 128, kMaxRawHats = 8;
constexpr std::size_t kMaxNameLength = 128;
constexpr std::size_t kMaxEvents = 2000000;   // about 40 minutes of a pad changing every frame at 60 frames a second
} // namespace padcap

/// Who a captured controller said it was. No serial: a capture is meant to be sent to someone.
struct PadCaptureDevice {
    std::string name;
    std::uint16_t vendor = 0, product = 0;
    int bus = 0;                    ///< platform::Gamepad::Bus() of the real pad
    int controllerType = -1;
    bool builtinMapping = true;
    int rawAxes = 0, rawButtons = 0, rawHats = 0;
    bool operator==(const PadCaptureDevice& o) const;
};

/// A controller's controls at one moment.
struct PadSample {
    std::int16_t axis[6] = {};      ///< platform::GamepadAxis order
    std::uint16_t buttons = 0;      ///< bit per platform::GamepadButton
    int power = -1;
    std::vector<std::int16_t> rawAxes;
    std::vector<std::uint8_t> rawButtons;
    std::vector<std::uint8_t> rawHats;
    bool operator==(const PadSample& o) const;
    bool operator!=(const PadSample& o) const { return !(*this == o); }
};

enum class PadCaptureEventType { Connect, State, Disconnect };
struct PadCaptureEvent {
    PadCaptureEventType type = PadCaptureEventType::State;
    std::uint32_t frame = 0, ms = 0;
    int slot = 0;
    PadCaptureDevice device;        ///< Connect only
    PadSample sample;               ///< State only
};

/// A whole capture: header, events in order and where it ends.
struct PadCapture {
    std::string note;
    std::uint64_t seed = 0;
    bool hasSeed = false;
    std::vector<PadCaptureEvent> events;
    std::uint32_t endFrame = 0, endMs = 0;

    std::string Write() const;
    /// False (and `error` says which line and why) when the text is not a capture this build reads.
    static bool Parse(const std::string& text, PadCapture& out, std::string* error = nullptr);
    /// How many controllers connect over the whole capture (counts a replug again).
    int ConnectCount() const;
};

/// What a platform pad reports now, and who it says it is.
PadSample SamplePad(const platform::Gamepad& pad);
PadCaptureDevice DescribePad(const platform::Gamepad& pad);

/// Builds a capture frame by frame from up to padcap::kSlots controllers.
class PadRecorder {
public:
    void Begin(const std::string& note = std::string(), std::uint64_t seed = 0, bool hasSeed = false);
    /// Look at every slot once: a new pad (or a different one in the same slot) writes c and s, a changed one s, a gone
    /// one d. `pads` has padcap::kSlots entries; null means empty. Frames and times that go backwards are raised to the
    /// last ones written.
    void Frame(std::uint32_t frame, std::uint32_t ms, const platform::Gamepad* const* pads);
    void Frame(std::uint32_t frame, std::uint32_t ms, const PadSet& pads);
    /// Close the capture at this frame and time (pads still connected stay connected in the file).
    void End(std::uint32_t frame, std::uint32_t ms);
    const PadCapture& Capture() const { return m_cap; }
    bool Recording() const { return m_on; }
private:
    struct Seen { bool on = false; int instance = 0; PadSample last; };
    PadCapture m_cap;
    Seen m_seen[padcap::kSlots];
    std::uint32_t m_lastFrame = 0, m_lastMs = 0;
    bool m_on = false;
};

/// The state a ReplayGamepad shows; the PadReplay that made it changes it as the capture plays.
struct ReplayPadState {
    PadCaptureDevice device;
    PadSample now;
    int instance = 0;
    int rumbles = 0;                ///< rumble requests the game sent to this pad (nothing shakes; tests count them)
};

/// A controller that shows a captured one. Bus() is 4 (virtual): the Controllers page says "Virtual" for it.
class ReplayGamepad final : public platform::Gamepad {
public:
    explicit ReplayGamepad(std::shared_ptr<ReplayPadState> s) : m_s(std::move(s)) {}
    int InstanceId() const override { return m_s->instance; }
    const char* Name() const override { return m_s->device.name.c_str(); }
    std::int16_t Axis(platform::GamepadAxis a) const override;
    bool Button(platform::GamepadButton b) const override;
    bool Rumble(std::uint16_t, std::uint16_t, std::uint32_t) override { ++m_s->rumbles; return true; }
    std::uint16_t VendorId() const override { return m_s->device.vendor; }
    std::uint16_t ProductId() const override { return m_s->device.product; }
    int ControllerType() const override { return m_s->device.controllerType; }
    bool HasBuiltinMapping() const override { return m_s->device.builtinMapping; }
    int RawAxisCount() const override { return m_s->device.rawAxes; }
    int RawButtonCount() const override { return m_s->device.rawButtons; }
    int RawHatCount() const override { return m_s->device.rawHats; }
    std::int16_t RawAxis(int i) const override;
    bool RawButton(int i) const override;
    std::uint8_t RawHat(int i) const override;
    int PowerLevel() const override { return m_s->now.power; }
    int Bus() const override { return 4; }
private:
    std::shared_ptr<ReplayPadState> m_s;
};

/// Plays a capture into a PadSet: Connect attaches a ReplayGamepad, State changes what it shows, Disconnect removes it.
class PadReplay {
public:
    /// Follow the capture's frame numbers (the same input on the same frame every run: what tests and the player use)
    /// or its milliseconds (the same timing whatever the frame rate).
    enum class Clock { Frames, Milliseconds };
    void Load(const PadCapture& cap, Clock clock = Clock::Frames);
    /// Apply every event up to and including `now` (a frame number or milliseconds, as the clock says).
    void Advance(std::uint32_t now, PadSet& pads);
    /// Every event applied and `now` has reached the end of the capture.
    bool Finished() const { return m_finished; }
    /// Take its controllers out of `pads` (when the replay ends early or the game closes).
    void Stop(PadSet& pads);
    std::size_t EventsApplied() const { return m_next; }
    /// The live state behind capture slot `slot`, or null when no replayed pad is in it.
    const ReplayPadState* State(int slot) const;
    const PadCapture& Capture() const { return m_cap; }
private:
    PadCapture m_cap;
    Clock m_clock = Clock::Frames;
    std::size_t m_next = 0;
    bool m_finished = false;
    int m_generation = 0;
    std::shared_ptr<ReplayPadState> m_slot[padcap::kSlots];
};

/// The player's glue (and any host's): capture to a file, or replay one, once per frame before PadSet::Feed.
/// Not both at once: a replay does not capture itself.
class PadStreamSession {
public:
    /// Start capturing; the file is written by Flush (the player calls it every few seconds and on exit).
    void BeginCapture(const std::string& path, const std::string& note, std::uint64_t seed);
    /// Read a capture file and start replaying it. False (and `error` says why) when it cannot be read.
    bool BeginReplay(const std::string& path, std::string* error = nullptr);
    /// Replay from text already in memory (tests).
    bool BeginReplayText(const std::string& text, std::string* error = nullptr);
    bool Capturing() const { return m_rec.Recording(); }
    bool Replaying() const { return m_replaying; }
    /// Once per frame, after the window events and before PadSet::Feed.
    void Frame(PadSet& pads, float dtSeconds);
    /// The replay reached its end (it keeps its pads connected and still; Stop takes them out).
    bool ReplayFinished() const { return m_replaying && m_replay.Finished(); }
    void Stop(PadSet& pads);
    /// Write the capture so far to its file. False (and `error`) when the file cannot be written.
    bool Flush(std::string* error = nullptr);
    const PadReplay& Replay() const { return m_replay; }
    const PadRecorder& Recorder() const { return m_rec; }
    std::uint32_t FrameIndex() const { return m_frame; }
private:
    PadRecorder m_rec;
    PadReplay m_replay;
    std::string m_path;
    bool m_replaying = false;
    std::uint32_t m_frame = 0;
    double m_ms = 0.0;
};

} // namespace okay
