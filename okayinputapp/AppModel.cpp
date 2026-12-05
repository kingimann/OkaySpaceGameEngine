// OkayInput.exe's model (AppModel.hpp). Our own code.
#include "AppModel.hpp"
#include "okay/Core/StringUtil.hpp"   // LowerAscii
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace okay::inputapp {

namespace fs = std::filesystem;

namespace {
const char kExt[] = ".okayremap";
const char kSettings[] = "okayinput.cfg";

bool ReadText(const std::string& path, std::string& out) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    std::ostringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}
bool WriteText(const std::string& path, const std::string& text) {
    std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << text;
    return (bool)f.flush();
}
std::string Lower(const std::string& s) { return okay::str::LowerAscii(s); }
} // namespace

std::string AutostartCommand(const std::string& exePath) {
    return "\"" + exePath + "\" " + kTrayFlag;
}

bool ValidProfileName(const std::string& name) {
    if (name.empty() || name.size() > 60 || name[0] == '.' || name.back() == ' ' || name.back() == '.') return false;
    for (char c : name) {
        const unsigned char u = (unsigned char)c;
        if (std::isalnum(u) || c == ' ' || c == '-' || c == '_' || c == '.') continue;
        return false;
    }
    return true;
}

AppModel::AppModel(Config cfg) : m_cfg(std::move(cfg)) {
    m_vo = std::make_unique<vout::VirtualOutput>(m_cfg.output ? &m_cfg.output->Sink() : &m_noSink);
    m_vo->SetLog([this](const std::string& l) { Say(l); });
    if (!m_cfg.dataDir.empty() && m_cfg.dataDir.back() != '/' && m_cfg.dataDir.back() != '\\') m_cfg.dataDir += '/';
    if (!m_cfg.dataDir.empty()) m_heldPath = m_cfg.dataDir + "held-" + std::to_string(m_cfg.pid) + ".txt";
}

AppModel::~AppModel() {
    if (m_vo->Enabled()) SetVirtualOutput(false, "OkayInput closed");
    if (m_cfg.output) {
        m_cfg.output->StopHooks();
        m_cfg.output->InstallCrashRelease(nullptr);
    }
    m_vo->ReleaseAll("OkayInput closed");
    if (!m_heldPath.empty()) {   // a clean exit: the watchdog finds no file and ends without sending anything
        std::error_code ec;
        fs::remove(fs::u8path(m_heldPath), ec);
    }
    m_pads.CloseAll();
    PadRemaps::Clear(PadRemaps::User);
}

void AppModel::Say(const std::string& line) {
    m_lines.push_back(line);
    if (m_lines.size() > 200) m_lines.erase(m_lines.begin());
    if (m_log) m_log(line);
}

void AppModel::LoadSettings() {
    if (m_cfg.dataDir.empty()) return;
    std::string text;
    if (!ReadText(m_cfg.dataDir + kSettings, text)) return;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "profile" && ValidProfileName(v)) {
            m_profile = -1;
            for (size_t i = 0; i < m_profiles.size(); ++i)
                if (m_profiles[i].name == v) m_profile = (int)i;
        }
    }
}

void AppModel::SaveSettings() {
    if (m_cfg.dataDir.empty()) return;
    std::string text = "# OkayInput settings (written by OkayInput.exe)\n";
    if (m_profile >= 0) text += "profile=" + m_profiles[(size_t)m_profile].name + "\n";
    WriteText(m_cfg.dataDir + kSettings, text);
}

void AppModel::Start() {
    if (!m_cfg.dataDir.empty()) {
        std::error_code ec;
        fs::create_directories(fs::u8path(m_cfg.dataDir + "profiles"), ec);
        // A held file of ours from an earlier run of this pid cannot be live; the watchdog of that run removed or used it.
    }
    RescanProfiles();
    if (m_profiles.empty() && !m_cfg.dataDir.empty()) {
        PadRemapProfile p;
        p.name = "Default";
        WriteText(m_cfg.dataDir + "profiles/Default" + kExt, WritePadRemap(p));
        RescanProfiles();
    }
    LoadSettings();
    const int want = m_profile >= 0 ? m_profile : (m_profiles.empty() ? -1 : 0);
    m_profile = -1;
    std::string err;
    if (want >= 0 && !SelectProfile(want, &err)) Say("[okayinput] profile not loaded: " + err);
    m_pads.OpenAll();
    Say("[okayinput] started: " + std::to_string(m_profiles.size()) + " profile(s), profile " +
        (m_profile >= 0 ? m_profiles[(size_t)m_profile].name : std::string("(none)")) + ", " +
        std::to_string(DeviceRegistry::Count()) + " controller(s), virtual output off");
}

// ---- Devices ----

void AppModel::OnGamepadAdded(int deviceIndex) {
    const int p = m_pads.Add(deviceIndex);
    if (p >= 0 && m_pads.Pad(p)) Say("[okayinput] controller " + std::to_string(p + 1) + " connected: " + m_pads.Pad(p)->Name());
}

void AppModel::OnGamepadRemoved(int instanceId) {
    const int p = m_pads.Remove(instanceId);
    if (p < 0) return;
    Say("[okayinput] controller " + std::to_string(p + 1) + " disconnected");
    m_vo->ReleaseAll("a controller was unplugged");
}

std::vector<ControllerRow> AppModel::Devices() const { return BuildControllerPage(0).rows; }

const LivePad& AppModel::Live(int slot) const { return DeviceRegistry::Live(slot); }

// ---- Profiles ----

void AppModel::RescanProfiles() {
    const std::string keep = ProfileName();
    m_profiles.clear();
    if (m_cfg.dataDir.empty()) { m_profile = -1; return; }
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(m_cfg.dataDir + "profiles"), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path& p = it->path();
        if (Lower(p.extension().u8string()) != kExt) continue;
        const std::string name = p.stem().u8string();
        if (!ValidProfileName(name)) continue;
        m_profiles.push_back({name, p.u8string()});
    }
    std::sort(m_profiles.begin(), m_profiles.end(),
              [](const ProfileEntry& a, const ProfileEntry& b) { return Lower(a.name) < Lower(b.name); });
    m_profile = -1;
    for (size_t i = 0; i < m_profiles.size(); ++i)
        if (m_profiles[i].name == keep) m_profile = (int)i;
}

std::string AppModel::ProfileName() const {
    return m_profile >= 0 && m_profile < (int)m_profiles.size() ? m_profiles[(size_t)m_profile].name : std::string();
}

std::string AppModel::ProfilePath() const {
    return m_profile >= 0 && m_profile < (int)m_profiles.size() ? m_profiles[(size_t)m_profile].path : std::string();
}

bool AppModel::LoadProfileFile(const std::string& path, std::string* error) {
    std::string text, err;
    if (!ReadText(path, text)) { if (error) *error = "cannot read " + path; return false; }
    PadRemapProfile p;
    std::vector<std::string> warnings;
    if (!ParsePadRemap(text, p, &err, &warnings)) { if (error) *error = err; return false; }
    for (const std::string& w : warnings) Say("[okayinput] " + w);
    m_loaded = p;
    PadRemaps::Set(PadRemaps::User, m_loaded);
    return true;
}

bool AppModel::SelectProfile(int index, std::string* error) {
    if (index < 0 || index >= (int)m_profiles.size()) { if (error) *error = "no such profile"; return false; }
    std::string err;
    // Release first (a key held by the old profile never stays down), then load.
    m_vo->ReleaseAll("profile change");
    if (!LoadProfileFile(m_profiles[(size_t)index].path, &err)) {
        if (error) *error = m_profiles[(size_t)index].name + ": " + err;
        return false;
    }
    m_profile = index;
    m_vo->SetRules(vout::KeyboardRules::From(m_loaded), m_profiles[(size_t)index].name);
    SaveSettings();
    Say("[okayinput] profile " + m_profiles[(size_t)index].name + ": " + std::to_string(m_loaded.entries.size()) +
        " controller block(s), " + std::to_string(m_loaded.keyboard.size()) + " keyboard line(s)");
    return true;
}

bool AppModel::SelectProfileByName(const std::string& name, std::string* error) {
    for (size_t i = 0; i < m_profiles.size(); ++i)
        if (m_profiles[i].name == name) return SelectProfile((int)i, error);
    if (error) *error = "no profile called " + name;
    return false;
}

bool AppModel::NewProfile(const std::string& name, std::string* error) {
    if (m_cfg.dataDir.empty()) { if (error) *error = "no settings folder"; return false; }
    if (!ValidProfileName(name)) {
        if (error) *error = "use letters, digits, spaces, '-', '_' or '.' (up to 60)";
        return false;
    }
    for (const ProfileEntry& e : m_profiles)
        if (Lower(e.name) == Lower(name)) { if (error) *error = "a profile called " + e.name + " is already there"; return false; }
    PadRemapProfile p;
    p.name = name;
    if (!WriteText(m_cfg.dataDir + "profiles/" + name + kExt, WritePadRemap(p))) {
        if (error) *error = "cannot write the file";
        return false;
    }
    RescanProfiles();
    return SelectProfileByName(name, error);
}

bool AppModel::ReloadProfile(std::string* error) {
    if (m_profile < 0) { if (error) *error = "no profile chosen"; return false; }
    return SelectProfile(m_profile, error);
}

// ---- Virtual output ----

bool AppModel::VirtualOutputOn() const { return m_vo->Enabled(); }

bool AppModel::SetVirtualOutput(bool on, const std::string& reason) {
    if (!on) {
        const bool was = m_vo->Enabled();
        m_vo->Disable(reason);   // releases everything
        if (m_cfg.output && m_hooks) { m_cfg.output->StopHooks(); m_hooks = false; }
        m_wasOn = false;
        WriteHeld(true);
        if (was) m_message = "Virtual output turned off: " + reason + ". Every key and button was released.";
        return true;
    }
    if (m_vo->Enabled()) return true;
    if (!m_cfg.output) { m_message = "Virtual output is not available in this build."; return false; }
    if (m_profile < 0) { m_message = "Choose a profile first."; return false; }
    m_vo->Enable(reason);
    std::string err;
    if (!m_cfg.output->StartHooks(*m_vo, &err)) {
        m_vo->Disable("the keyboard hook could not start, so the panic hotkey would not work");
        m_message = "Virtual output stayed off: the keyboard hook could not start (" + err + "), so Ctrl+Alt+Pause would not work.";
        return false;
    }
    m_hooks = true;
    m_cfg.output->InstallCrashRelease(m_vo.get());
    WriteHeld(true);
    if (!m_watchdog && !m_heldPath.empty()) {
        std::string werr;
        m_watchdog = m_cfg.output->StartWatchdog(m_heldPath, &werr);
        if (!m_watchdog) Say("[okayinput] the watchdog did not start (" + werr + "): keys are still released on exit and crash");
    }
    m_wasOn = true;
    m_message = std::string("Virtual output is ON (") + reason + "). " + vout::kPanicName + " turns it off at once.";
    return true;
}

void AppModel::WriteHeld(bool force) {
    if (m_heldPath.empty()) return;
    const HeldSnapshot s = SnapshotOf(*m_vo);
    if (!force && m_heldWritten && s == m_lastHeld) return;
    if (!force && !m_heldWritten && s.Empty() && !m_watchdog) return;   // nothing to protect yet
    if (WriteHeldFile(m_heldPath, s)) { m_lastHeld = s; m_heldWritten = true; }
}

void AppModel::Frame(float dt) {
    m_gameKeys.clear();
    m_pads.Feed(m_gameKeys, dt);   // the device model's live view, and PadOutputs from the profile
    m_vo->ApplyPadFrame(PadOutputs::Keys(), PadOutputs::MouseButtons(), PadOutputs::TakeMouseMove());
    m_vo->Pump();
    if (m_wasOn && !m_vo->Enabled()) {   // turned off from the hook: the panic hotkey
        if (m_cfg.output && m_hooks) { m_cfg.output->StopHooks(); m_hooks = false; }
        m_message = std::string("Virtual output turned off by ") + vout::kPanicName + ". Every key and button was released.";
        Say("[okayinput] " + m_message);
    }
    m_wasOn = m_vo->Enabled();
    WriteHeld(false);
}

void AppModel::OnSystemEvent(SystemEvent e) {
    if (e == SystemEvent::None) return;
    const std::string text = SystemEventText(e);
    if (!ReleasesOn(e)) { Say("[okayinput] " + text); return; }
    if (m_vo->Enabled()) {
        SetVirtualOutput(false, text);
        m_message = "Virtual output turned off because " + text + ". Every key and button was released; turn it on again "
                    "when you want it.";
    } else {
        m_vo->ReleaseAll(text);
        WriteHeld(true);
    }
    Say("[okayinput] " + text + ": released everything, virtual output off");
}

// ---- Start with Windows ----

bool AppModel::Autostart() const {
    if (!AutostartSupported()) return false;
    std::string cmd;
    if (!m_cfg.autostart->Read(cmd)) return false;
    return Lower(cmd) == Lower(AutostartCommand(m_cfg.exePath));
}

bool AppModel::SetAutostart(bool on, std::string* error) {
    if (!AutostartSupported()) { if (error) *error = "Start with Windows is only on Windows"; return false; }
    const bool ok = on ? m_cfg.autostart->Write(AutostartCommand(m_cfg.exePath)) : m_cfg.autostart->Remove();
    if (!ok && error) *error = on ? "could not write the Run value" : "could not remove the Run value";
    if (ok) Say(std::string("[okayinput] start with Windows ") + (on ? "on" : "off"));
    return ok;
}

} // namespace okay::inputapp
