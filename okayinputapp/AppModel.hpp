#pragma once
// OkayInput.exe (stage 7, docs/engine/input_plan.md sections 8, 11 and 13.6): the app's model, with no window and no OS
// calls, so all of it is tested on Linux with fake devices and the fake sink (okayinput_app_model).
//
//   Devices        the controllers plugged in, through PadSet and the device model (okay/Input/DeviceModel.hpp): maker,
//                  model, bus, battery, and the live state of each control (the window draws them with the launcher's
//                  Controllers page, shared/ControllersPageUI.hpp).
//   Profiles       .okayremap files in the app's "profiles" folder. One is chosen; the window edits it with the remapping
//                  editor (okay/Input/PadRemapEditor.hpp, the same editor as the launcher's), and after a save the app
//                  loads it again. A new profile starts empty; "Default" is made when the folder has none.
//   Virtual output OFF at every start (never saved as on). Turned on only by the person (the switch in the window or the
//                  tray menu) or by --virtual-output / OKAY_INPUT_VIRTUAL_OUTPUT=1. Ctrl+Alt+Pause turns it off at once
//                  (stage 6's hook); so do sleep, lock and sign-out (OnSystemEvent). Off always releases everything.
//   Safety net     while it is on, the keys and buttons sent down are written to the held file, and a watchdog process
//                  releases them if the app is killed (Watchdog.hpp). The OS parts sit behind OutputHost.
//   Start with Windows   opt-in only: the person ticks it; it writes the Run value (AutostartStore), unticking removes it.
//
// Settings file (okayinput.cfg in the app's folder, our own "key=value" lines): profile=<name>. Nothing else is kept;
// virtual output's state is deliberately never saved.
//
// Our own code, written from the plan and our own headers.
#include "Watchdog.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/Input/VirtualOutput.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay::inputapp {

/// What turning virtual output on needs from the operating system. Windows: the SendInput sink, the low-level hooks and
/// the watchdog process (AppWin32.cpp). Elsewhere, and in tests: the fake sink, no hooks, no watchdog.
class OutputHost {
public:
    virtual ~OutputHost() = default;
    virtual vout::OutputSink& Sink() = 0;
    /// True when the sink reaches other programs (Windows SendInput); false for the fake sink.
    virtual bool System() const = 0;
    /// Start the keyboard and mouse hooks (they read the panic hotkey). False, with `error`, when they cannot start: the
    /// app then refuses to turn output on, because the panic hotkey would not work.
    virtual bool StartHooks(vout::VirtualOutput& vo, std::string* error) = 0;
    virtual void StopHooks() = 0;
    /// Start the watchdog for `heldFile` (once; it lives until the app ends). False when it could not start (output still
    /// turns on; the window says the safety net is missing).
    virtual bool StartWatchdog(const std::string& heldFile, std::string* error) = 0;
    /// Release `vo`'s keys if the app crashes (an unhandled-exception filter; null: stop).
    virtual void InstallCrashRelease(vout::VirtualOutput* vo) { (void)vo; }
};

/// The "Start with Windows" value (HKCU\Software\Microsoft\Windows\CurrentVersion\Run, value "OkayInput").
class AutostartStore {
public:
    virtual ~AutostartStore() = default;
    virtual bool Supported() const = 0;
    /// The value's text; false when there is none.
    virtual bool Read(std::string& command) = 0;
    virtual bool Write(const std::string& command) = 0;
    virtual bool Remove() = 0;
};
/// The Run value's command: the program in quotes and --tray (start hidden in the tray).
std::string AutostartCommand(const std::string& exePath);
constexpr const char* kTrayFlag = "--tray";

/// One profile file.
struct ProfileEntry {
    std::string name;   ///< the file name without ".okayremap"
    std::string path;
};
/// A profile name a person may type: letters, digits, space, '-', '_' and '.', 1 to 60 characters, not starting with '.'.
bool ValidProfileName(const std::string& name);

class AppModel {
public:
    struct Config {
        std::string dataDir;                   ///< the app's folder (ends with '/'); "" = keep nothing (profiles need it)
        OutputHost* output = nullptr;          ///< required for virtual output
        AutostartStore* autostart = nullptr;   ///< null: "Start with Windows" is not offered
        std::string exePath;                   ///< for the Run value
        unsigned long pid = 0;                 ///< for the held file's name
    };
    explicit AppModel(Config cfg);
    /// Turns virtual output off (everything released), deletes the held file, closes the controllers.
    ~AppModel();
    AppModel(const AppModel&) = delete;
    AppModel& operator=(const AppModel&) = delete;

    /// Read the settings, list the profiles (making "Default" when there are none), load the chosen one and open the
    /// controllers already plugged in.
    void Start();

    // ---- Devices ----
    void OnGamepadAdded(int deviceIndex);
    void OnGamepadRemoved(int instanceId);
    /// Every connected controller (maker, model, bus, battery ...), from the device model.
    std::vector<ControllerRow> Devices() const;
    /// The live state of the controller in `slot`.
    const LivePad& Live(int slot) const;
    PadSet& Pads() { return m_pads; }

    // ---- Profiles ----
    void RescanProfiles();
    const std::vector<ProfileEntry>& Profiles() const { return m_profiles; }
    int ProfileIndex() const { return m_profile; }
    std::string ProfileName() const;
    /// The chosen profile's file ("" when none): what the remapping editor edits.
    std::string ProfilePath() const;
    /// Choose a profile by index: everything held is released, then its rules apply. False (with `error`) when it cannot be read.
    bool SelectProfile(int index, std::string* error = nullptr);
    bool SelectProfileByName(const std::string& name, std::string* error = nullptr);
    /// A new, empty profile, chosen at once. False when the name is not allowed or the file exists.
    bool NewProfile(const std::string& name, std::string* error = nullptr);
    /// Read the chosen profile's file again (after the editor saved it). Held keys are released first.
    bool ReloadProfile(std::string* error = nullptr);
    /// The chosen profile as loaded.
    const PadRemapProfile& Profile() const { return m_loaded; }

    // ---- Virtual output ----
    /// Turn it on or off. On needs a chosen profile and working hooks; false (with the reason in LastMessage) when not.
    bool SetVirtualOutput(bool on, const std::string& reason);
    bool VirtualOutputOn() const;
    /// True when the sink reaches other programs (Windows); false for the fake sink (Linux, tests).
    bool OutputIsSystem() const { return m_cfg.output && m_cfg.output->System(); }
    /// The last thing worth telling the person ("Virtual output turned off: Ctrl+Alt+Pause"), "" when nothing yet.
    const std::string& LastMessage() const { return m_message; }
    bool WatchdogRunning() const { return m_watchdog; }
    const std::string& HeldFile() const { return m_heldPath; }
    vout::VirtualOutput* Output() { return m_vo.get(); }

    // ---- The frame ----
    /// Read the controllers, apply the profile, send what changed, notice the panic hotkey (output off from the hook),
    /// and keep the held file current. `dt` in seconds.
    void Frame(float dt);
    /// A system message classified (sleep, lock, sign-out ...). On those, output turns off and everything is released.
    void OnSystemEvent(SystemEvent e);

    // ---- Start with Windows ----
    bool AutostartSupported() const { return m_cfg.autostart && m_cfg.autostart->Supported(); }
    /// True when the Run value is there and starts this program.
    bool Autostart() const;
    bool SetAutostart(bool on, std::string* error = nullptr);

    // ---- The log (also printed by the program) ----
    void SetLog(std::function<void(const std::string&)> log) { m_log = std::move(log); }
    const std::vector<std::string>& LogLines() const { return m_lines; }

private:
    void Say(const std::string& line);
    void LoadSettings();
    void SaveSettings();
    bool LoadProfileFile(const std::string& path, std::string* error);
    void WriteHeld(bool force);

    Config m_cfg;
    PadSet m_pads;
    vout::FakeSink m_noSink;                     ///< the sink when there is no OutputHost (nothing leaves the process)
    std::unique_ptr<vout::VirtualOutput> m_vo;
    std::vector<ProfileEntry> m_profiles;
    int m_profile = -1;
    PadRemapProfile m_loaded;
    std::string m_message;
    std::string m_heldPath;
    HeldSnapshot m_lastHeld;
    bool m_heldWritten = false;
    bool m_watchdog = false;
    bool m_hooks = false;
    bool m_wasOn = false;
    std::vector<char> m_gameKeys;
    std::function<void(const std::string&)> m_log;
    std::vector<std::string> m_lines;
};

} // namespace okay::inputapp
