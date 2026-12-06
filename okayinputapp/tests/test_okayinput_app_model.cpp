// OkayInput.exe's model (okayinputapp/AppModel.hpp, stage 7) with a fake controller and the fake sink: no window, no OS.
//  1. devices: maker, model, bus and battery of a plugged-in pad; the live view follows its buttons, sticks and triggers;
//     unplugging removes it;
//  2. profiles: "Default" made on the first start, new profiles (names checked), choosing, editing with the remapping
//     editor and saving, loading again, the chosen one remembered in okayinput.cfg;
//  3. virtual output: OFF at start, refused without hooks, on, a pad button mapped to a key goes to the sink as a press and
//     a release, off releases everything, a profile change releases first, the panic hotkey from the hook;
//  4. sleep, lock, disconnect and sign-out turn it off and release; resume and unlock do not turn it on;
//  5. the held file follows what is held, the watchdog starts once, a clean end deletes the file;
//  6. Start with Windows through a fake Run value: off until set, the command, removal.
// Expected values worked out by hand from the headers; our own test.
#include "test_framework.hpp"
#include "AppModel.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/PadRemapEditor.hpp"
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::inputapp;
namespace pf = okay::platform;
namespace fs = std::filesystem;

namespace {

std::string g_root;

struct Controls {
    bool buttons[15] = {};
    int16_t axes[6] = {};
    int power = 2;
};

class FakePad final : public pf::Gamepad {
public:
    FakePad(int id, std::shared_ptr<Controls> s) : m_id(id), m_s(std::move(s)) {}
    int InstanceId() const override { return m_id; }
    const char* Name() const override { return "Wireless Controller"; }
    int16_t Axis(pf::GamepadAxis a) const override { return m_s->axes[(int)a]; }
    bool Button(pf::GamepadButton b) const override { return m_s->buttons[(int)b]; }
    bool Rumble(uint16_t, uint16_t, uint32_t) override { return true; }
    uint16_t VendorId() const override { return 0x054C; }    // Sony
    uint16_t ProductId() const override { return 0x0CE6; }   // DualSense
    int Bus() const override { return 2; }                   // Bluetooth
    int PowerLevel() const override { return m_s->power; }
private:
    int m_id;
    std::shared_ptr<Controls> m_s;
};

class FakeDevices final : public okayinput::DeviceBackend {
public:
    std::shared_ptr<Controls> state = std::make_shared<Controls>();
    bool plugged = true;
    std::uint64_t now = 1000;
    int GamepadDeviceCount() override { return plugged ? 1 : 0; }
    bool IsGamepad(int i) override { return plugged && i == 0; }
    std::unique_ptr<pf::Gamepad> OpenGamepad(int i) override {
        if (!plugged || i != 0) return nullptr;
        return std::make_unique<FakePad>(77, state);
    }
    std::uint64_t TicksMs() override { return now; }
};

class FakeOutput final : public OutputHost {
public:
    vout::FakeSink sink;
    bool hooksWork = true;
    int hookStarts = 0, hookStops = 0, watchdogStarts = 0;
    std::string watchdogFile;
    vout::VirtualOutput* crash = nullptr;
    vout::OutputSink& Sink() override { return sink; }
    bool System() const override { return false; }
    bool StartHooks(vout::VirtualOutput&, std::string* error) override {
        ++hookStarts;
        if (!hooksWork && error) *error = "refused";
        return hooksWork;
    }
    void StopHooks() override { ++hookStops; }
    bool StartWatchdog(const std::string& heldFile, std::string*) override { ++watchdogStarts; watchdogFile = heldFile; return true; }
    void InstallCrashRelease(vout::VirtualOutput* vo) override { crash = vo; }
};

class FakeRun final : public AutostartStore {
public:
    bool has = false;
    std::string value;
    bool Supported() const override { return true; }
    bool Read(std::string& c) override { if (!has) return false; c = value; return true; }
    bool Write(const std::string& c) override { has = true; value = c; return true; }
    bool Remove() override { has = false; value.clear(); return true; }
};

std::string ReadAll(const std::string& p) {
    std::ifstream f(fs::u8path(p), std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
int Count(const vout::FakeSink& s, vout::OutKind k, char key) {
    int n = 0;
    for (const vout::OutEvent& e : s.events) if (e.kind == k && e.key == key) ++n;
    return n;
}
vout::HookKey Real(char key) {
    vout::WinKey wk;
    vout::WinKeyFor(key, wk);
    vout::HookKey h;
    h.vkCode = wk.vk; h.scan = wk.scan; h.extended = wk.extended;
    return h;
}

AppModel::Config MakeConfig(const std::string& dir, FakeOutput* out, AutostartStore* run) {
    AppModel::Config c;
    c.dataDir = dir;
    c.output = out;
    c.autostart = run;
    c.exePath = "C:\\Games\\OkaySpace\\Tools\\OkayInput.exe";
    c.pid = 4242;
    return c;
}

void Devices() {
    RUN_SUITE("devices: the list and the live view");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    FakeOutput out;
    const std::string dir = g_root + "/devices/";
    {
        AppModel m(MakeConfig(dir, &out, nullptr));
        m.Start();
        const std::vector<ControllerRow> rows = m.Devices();
        CHECK(rows.size() == 1);
        if (!rows.empty()) {
            CHECK(rows[0].maker == "Sony");
            CHECK(rows[0].name.find("DualSense") != std::string::npos);
            CHECK(rows[0].connection == "Bluetooth");
            CHECK(rows[0].battery == "Medium");
            CHECK(rows[0].usbId.find("054C") != std::string::npos || rows[0].usbId.find("054c") != std::string::npos);
            CHECK(rows[0].slot == 0);
        }
        m.Frame(1.0f / 60);
        CHECK(!m.Live(0).Down(Input::PadA));
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        dev.state->axes[(int)pf::GamepadAxis::LeftX] = 32767;
        dev.state->axes[(int)pf::GamepadAxis::TriggerRight] = 32767;
        m.Frame(1.0f / 60);
        CHECK(m.Live(0).present);
        CHECK(m.Live(0).Down(Input::PadA));
        CHECK(!m.Live(0).Down(Input::PadB));
        CHECK(m.Live(0).lx > 0.9f);
        CHECK(m.Live(0).rt > 0.9f);
        dev.state->buttons[(int)pf::GamepadButton::A] = false;
        m.Frame(1.0f / 60);
        CHECK(!m.Live(0).Down(Input::PadA));
        // The battery runs down: the list says so.
        dev.state->power = 1;
        m.Frame(1.0f / 60);
        CHECK(!m.Devices().empty() && m.Devices()[0].battery == "Low");
        // Unplugged.
        dev.plugged = false;
        m.OnGamepadRemoved(77);
        CHECK(m.Devices().empty());
        // Plugged back in.
        dev.plugged = true;
        m.OnGamepadAdded(0);
        CHECK(m.Devices().size() == 1);
        CHECK(!out.sink.events.size());   // virtual output was never on: nothing was sent
    }
    okayinput::SetDeviceBackend(nullptr);
}

void Profiles() {
    RUN_SUITE("profiles: default, new, choose, edit, save, load");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    FakeOutput out;
    const std::string dir = g_root + "/profiles/";
    {
        AppModel m(MakeConfig(dir, &out, nullptr));
        m.Start();
        CHECK(m.Profiles().size() == 1 && m.ProfileName() == "Default");
        CHECK(fs::exists(fs::u8path(dir + "profiles/Default.okayremap")));
        CHECK(ReadAll(dir + "okayinput.cfg").find("profile=Default") != std::string::npos);
        // Names.
        std::string err;
        CHECK(!m.NewProfile("../evil", &err) && !err.empty());
        CHECK(!m.NewProfile("", &err));
        CHECK(!m.NewProfile(".hidden", &err));
        CHECK(!m.NewProfile("a/b", &err));
        CHECK(!m.NewProfile("default", &err));   // the same name in another case
        CHECK(m.NewProfile("Racing game", &err));
        CHECK(m.Profiles().size() == 2 && m.ProfileName() == "Racing game");
        // Compared as paths, not strings: on Windows the model builds it with \ and the expected text has /.
        CHECK(fs::u8path(m.ProfilePath()) == fs::u8path(dir + "profiles/Racing game.okayremap"));
        CHECK(ReadAll(dir + "okayinput.cfg").find("profile=Racing game") != std::string::npos);
        CHECK(ValidProfileName("Game_1.v2") && !ValidProfileName("trail.") && !ValidProfileName(std::string(61, 'a')));
        // Edit with the remapping editor (what the window's Controllers tab does) and save.
        m.Frame(1.0f / 60);
        PadRemapEditor ed;
        CHECK(ed.Open(m.ProfilePath()));
        const DeviceIdentity* d = DeviceRegistry::Gamepad(0);
        CHECK(d != nullptr);
        if (d) ed.Select(*d);
        ed.SetKey(Input::PadA, ' ');
        CHECK(ed.Dirty() && ed.Save());
        CHECK(m.Profile().entries.empty());   // not loaded yet
        CHECK(m.ReloadProfile(&err));
        CHECK(m.Profile().entries.size() == 1);
        // A damaged file is refused and the loaded profile stays.
        {
            std::ofstream f(fs::u8path(m.ProfilePath()), std::ios::trunc);
            f << "not a profile\n";
        }
        CHECK(!m.ReloadProfile(&err) && !err.empty());
        CHECK(m.Profile().entries.size() == 1);
        CHECK(ed.Save() || true);
        {   // put the saved profile back
            std::ofstream f(fs::u8path(m.ProfilePath()), std::ios::trunc);
            f << WritePadRemap(ed.Profile());
        }
        CHECK(m.ReloadProfile(&err));
        // Choose the other one.
        CHECK(m.SelectProfileByName("Default", &err) && m.ProfileName() == "Default");
        CHECK(m.Profile().entries.empty());
        CHECK(!m.SelectProfileByName("Nope", &err));
        CHECK(!m.SelectProfile(9, &err));
    }
    {   // A second start remembers the choice, and lists both.
        AppModel m(MakeConfig(dir, &out, nullptr));
        m.Start();
        CHECK(m.Profiles().size() == 2 && m.ProfileName() == "Default");
        CHECK(m.Profiles()[0].name == "Default" && m.Profiles()[1].name == "Racing game");   // sorted by name
    }
    {   // Without a settings folder there are no profiles, and output cannot turn on.
        AppModel m(MakeConfig("", &out, nullptr));
        m.Start();
        CHECK(m.Profiles().empty() && m.ProfileIndex() < 0);
        CHECK(!m.SetVirtualOutput(true, "test") && !m.VirtualOutputOn());
        CHECK(m.LastMessage().find("profile") != std::string::npos);
    }
    okayinput::SetDeviceBackend(nullptr);
}

/// A profile that sends Space for the pad's A and blocks the real Caps Lock.
void WriteProfile(const std::string& dir, const std::string& name, const std::string& body) {
    fs::create_directories(fs::u8path(dir + "profiles"));
    std::ofstream f(fs::u8path(dir + "profiles/" + name + ".okayremap"), std::ios::trunc);
    f << "okayremap 1\nname " << name << "\n" << body;
}

void Output() {
    RUN_SUITE("virtual output: off by default, on, off, panic");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    FakeOutput out;
    const std::string dir = g_root + "/output/";
    WriteProfile(dir, "Keys", "keyboard-block capslock\ndevice any\nkey a space\n");
    WriteProfile(dir, "Other", "device any\nkey a enter\n");
    {
        AppModel m(MakeConfig(dir, &out, nullptr));
        m.Start();
        CHECK(m.ProfileName() == "Keys");
        CHECK(!m.VirtualOutputOn());   // OFF at every start
        CHECK(out.hookStarts == 0 && out.watchdogStarts == 0);
        // A press while off: nothing is sent.
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        m.Frame(1.0f / 60);
        CHECK(out.sink.events.empty());
        dev.state->buttons[(int)pf::GamepadButton::A] = false;
        m.Frame(1.0f / 60);
        // Hooks refused: output stays off (the panic hotkey would not work).
        out.hooksWork = false;
        CHECK(!m.SetVirtualOutput(true, "test"));
        CHECK(!m.VirtualOutputOn() && m.LastMessage().find("Ctrl+Alt+Pause") != std::string::npos);
        out.hooksWork = true;
        // On.
        CHECK(m.SetVirtualOutput(true, "test"));
        CHECK(m.VirtualOutputOn() && out.crash == m.Output());
        CHECK(out.watchdogStarts == 1 && out.watchdogFile == m.HeldFile() && m.WatchdogRunning());
        CHECK(m.HeldFile() == dir + "held-4242.txt");
        CHECK(m.Output()->WouldSwallow(Input::KeyCapsLock));
        // The pad's A: Space down, held in the file; let go: Space up.
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyDown, ' ') == 1);
        HeldSnapshot held;
        CHECK(ReadHeldFile(m.HeldFile(), held) && held.keys.size() == 1 && held.keys[0] == ' ');
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyDown, ' ') == 1);   // held, not pressed again
        dev.state->buttons[(int)pf::GamepadButton::A] = false;
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyUp, ' ') == 1);
        CHECK(ReadHeldFile(m.HeldFile(), held) && held.Empty());
        // Off while holding: released at once.
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        m.Frame(1.0f / 60);
        CHECK(m.SetVirtualOutput(false, "test off"));
        CHECK(!m.VirtualOutputOn() && Count(out.sink, vout::OutKind::KeyUp, ' ') == 2);
        CHECK(!m.Output()->AnyHeld() && out.hookStops >= 1);
        CHECK(ReadHeldFile(m.HeldFile(), held) && held.Empty());
        CHECK(!m.Output()->WouldSwallow(Input::KeyCapsLock));   // nothing is swallowed while off
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyDown, ' ') == 2);   // still held on the pad, but off: no new press
        // A profile change releases first.
        CHECK(m.SetVirtualOutput(true, "again"));
        CHECK(out.watchdogStarts == 1);   // one watchdog for the app's life
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyDown, ' ') == 3);
        std::string err;
        CHECK(m.SelectProfileByName("Other", &err));
        CHECK(Count(out.sink, vout::OutKind::KeyUp, ' ') == 3);
        m.Frame(1.0f / 60);
        CHECK(Count(out.sink, vout::OutKind::KeyDown, '\r') == 1 || Count(out.sink, vout::OutKind::KeyDown, '\n') == 1);
        // The panic hotkey, from the hook: off at once; the next frame releases and says so.
        const size_t before = out.sink.events.size();
        m.Output()->OnHookKey(Real(Input::KeyLCtrl));
        m.Output()->OnHookKey(Real(Input::KeyLAlt));
        vout::HookKey pause; pause.vkCode = vout::vk::Cancel;
        m.Output()->OnHookKey(pause);
        CHECK(!m.VirtualOutputOn());
        m.Frame(1.0f / 60);
        CHECK(out.sink.events.size() > before);
        CHECK(!m.Output()->AnyHeld());
        CHECK(m.LastMessage().find("Ctrl+Alt+Pause") != std::string::npos);
        CHECK(ReadHeldFile(m.HeldFile(), held) && held.Empty());
        dev.state->buttons[(int)pf::GamepadButton::A] = false;
        // On again, holding, then the app ends: released, and the held file is gone (the watchdog sees a clean exit).
        CHECK(m.SetVirtualOutput(true, "end test"));
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        m.Frame(1.0f / 60);
        CHECK(ReadHeldFile(m.HeldFile(), held) && !held.Empty());
    }
    CHECK(!fs::exists(fs::u8path(dir + "held-4242.txt")));
    CHECK(out.crash == nullptr);
    CHECK(Count(out.sink, vout::OutKind::KeyUp, '\r') + Count(out.sink, vout::OutKind::KeyUp, '\n') ==
          Count(out.sink, vout::OutKind::KeyDown, '\r') + Count(out.sink, vout::OutKind::KeyDown, '\n'));
    dev.state->buttons[(int)pf::GamepadButton::A] = false;
    okayinput::SetDeviceBackend(nullptr);
}

void SleepAndLock() {
    RUN_SUITE("sleep, lock, disconnect and sign-out release everything");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    FakeOutput out;
    const std::string dir = g_root + "/sleep/";
    WriteProfile(dir, "Keys", "device any\nkey a space\nmouse x left\n");
    {
        AppModel m(MakeConfig(dir, &out, nullptr));
        m.Start();
        const SystemEvent kinds[] = {SystemEvent::Sleep, SystemEvent::Lock, SystemEvent::Disconnect, SystemEvent::SignOut};
        for (SystemEvent e : kinds) {
            CHECK(m.SetVirtualOutput(true, "test"));
            dev.state->buttons[(int)pf::GamepadButton::A] = true;
            dev.state->buttons[(int)pf::GamepadButton::X] = true;
            m.Frame(1.0f / 60);
            CHECK(m.Output()->KeyDown(' ') && m.Output()->MouseDown() == 1u);
            const size_t ups = (size_t)Count(out.sink, vout::OutKind::KeyUp, ' ');
            m.OnSystemEvent(e);
            CHECK(!m.VirtualOutputOn());
            CHECK(!m.Output()->AnyHeld());
            CHECK((size_t)Count(out.sink, vout::OutKind::KeyUp, ' ') == ups + 1);
            CHECK(!out.sink.events.empty() && out.sink.events.back() == vout::OutEvent::Button(0, false));
            CHECK(m.LastMessage().find(SystemEventText(e)) != std::string::npos);
            HeldSnapshot held;
            CHECK(ReadHeldFile(m.HeldFile(), held) && held.Empty());
            // The pad is still held: nothing more goes out while off.
            const size_t n = out.sink.events.size();
            m.Frame(1.0f / 60);
            CHECK(out.sink.events.size() == n);
            dev.state->buttons[(int)pf::GamepadButton::A] = false;
            dev.state->buttons[(int)pf::GamepadButton::X] = false;
            m.Frame(1.0f / 60);
        }
        // Waking up and unlocking do not turn it back on.
        m.OnSystemEvent(SystemEvent::Resume);
        m.OnSystemEvent(SystemEvent::Unlock);
        CHECK(!m.VirtualOutputOn());
        // A lock while off is harmless.
        const size_t n = out.sink.events.size();
        m.OnSystemEvent(SystemEvent::Lock);
        CHECK(out.sink.events.size() == n && !m.VirtualOutputOn());
        // Classified from the real message values.
        m.SetVirtualOutput(true, "test");
        m.OnSystemEvent(ClassifySystemMessage(sysmsg::WmPowerBroadcast, sysmsg::PbtApmSuspend));
        CHECK(!m.VirtualOutputOn());
        m.SetVirtualOutput(true, "test");
        m.OnSystemEvent(ClassifySystemMessage(sysmsg::WmWtsSessionChange, sysmsg::WtsSessionLock));
        CHECK(!m.VirtualOutputOn());
        // Unplugging a controller releases what it held (and keeps output on).
        m.SetVirtualOutput(true, "test");
        dev.state->buttons[(int)pf::GamepadButton::A] = true;
        m.Frame(1.0f / 60);
        CHECK(m.Output()->KeyDown(' '));
        dev.plugged = false;
        m.OnGamepadRemoved(77);
        CHECK(!m.Output()->KeyDown(' ') && m.VirtualOutputOn());
        dev.state->buttons[(int)pf::GamepadButton::A] = false;
    }
    okayinput::SetDeviceBackend(nullptr);
}

void Autostart() {
    RUN_SUITE("start with Windows: opt-in, the Run value");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    FakeOutput out;
    FakeRun run;
    const std::string dir = g_root + "/autostart/";
    {
        AppModel m(MakeConfig(dir, &out, &run));
        m.Start();
        CHECK(m.AutostartSupported());
        CHECK(!m.Autostart() && !run.has);   // nothing written on start
        CHECK(m.SetAutostart(true));
        CHECK(run.has && run.value == "\"C:\\Games\\OkaySpace\\Tools\\OkayInput.exe\" --tray");
        CHECK(m.Autostart());
        CHECK(AutostartCommand("C:\\x y\\OkayInput.exe") == "\"C:\\x y\\OkayInput.exe\" --tray");
        // Another program's value (the app moved): not ours, shown unticked.
        run.value = "\"D:\\Old\\OkayInput.exe\" --tray";
        CHECK(!m.Autostart());
        CHECK(m.SetAutostart(false) && !run.has && !m.Autostart());
    }
    {   // Without a store (Linux): not offered.
        AppModel m(MakeConfig(dir, &out, nullptr));
        std::string err;
        CHECK(!m.AutostartSupported() && !m.Autostart() && !m.SetAutostart(true, &err) && !err.empty());
    }
    {   // No output host at all: output cannot turn on, the model still works.
        AppModel::Config c = MakeConfig(dir, nullptr, nullptr);
        AppModel m(c);
        m.Start();
        CHECK(!m.SetVirtualOutput(true, "test") && !m.OutputIsSystem());
    }
    okayinput::SetDeviceBackend(nullptr);
}

} // namespace

int main(int argc, char** argv) {
    g_root = argc > 1 ? argv[1] : (fs::temp_directory_path() / "okayinput_app_model").u8string();
    std::error_code ec;
    fs::remove_all(fs::u8path(g_root), ec);
    fs::create_directories(fs::u8path(g_root), ec);
    Devices();
    Profiles();
    Output();
    SleepAndLock();
    Autostart();
    fs::remove_all(fs::u8path(g_root), ec);
    TEST_MAIN_RESULT();
}
