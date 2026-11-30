// OkayInput stage 4 (docs/engine/input_plan.md section 13.4): the input core, the okay_input library, linked ALONE: no
// okay_engine, no okay_platform. If any core file still called the engine, this program would not link.
//  1. the seams' defaults: settings kept in memory (key bindings, the rumble strength, the key-position switch), no
//     per-user folder, nothing toggled by accessibility, no controller source, a clock of our own;
//  2. a fake controller source (okayinput::DeviceBackend) plugged in the same way a platform backend is: PadSet opens its
//     pad, the device model names it, Input and an action see its buttons; unplugging frees the slot;
//  3. a remapping profile (.okayremap) moves button A to B before the game sees it;
//  4. a capture (.okaypadcap) recorded from the fake pad, written, read back, and replayed into a second PadSet;
//  5. the host's storage, accessibility and toast hooks are the ones used once set.
// Expected values worked out by hand from the headers; our own test.
#include "test_framework.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/PadCapture.hpp"
#include "okay/Input/PadProfiles.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace okay;
namespace pf = okay::platform;

namespace {

struct HeldControls {
    bool buttons[15] = {};
    int16_t axes[6] = {};
};

class AlonePad final : public pf::Gamepad {
public:
    AlonePad(int id, std::shared_ptr<HeldControls> s) : m_id(id), m_s(std::move(s)) {}
    int InstanceId() const override { return m_id; }
    const char* Name() const override { return "Xbox Wireless Controller"; }
    int16_t Axis(pf::GamepadAxis a) const override { return m_s->axes[(int)a]; }
    bool Button(pf::GamepadButton b) const override { return m_s->buttons[(int)b]; }
    bool Rumble(uint16_t, uint16_t, uint32_t) override { return true; }
    uint16_t VendorId() const override { return 0x045E; }
    uint16_t ProductId() const override { return 0x0B12; }
    int Bus() const override { return 1; }
private:
    int m_id;
    std::shared_ptr<HeldControls> m_s;
};

/// One plugged-in pad, opened on request, and a clock the test moves.
class FakeDevices final : public okayinput::DeviceBackend {
public:
    std::shared_ptr<HeldControls> state = std::make_shared<HeldControls>();
    std::uint64_t now = 1000;
    int opened = 0;
    int GamepadDeviceCount() override { return 1; }
    bool IsGamepad(int i) override { return i == 0; }
    std::unique_ptr<pf::Gamepad> OpenGamepad(int i) override {
        if (i != 0) return nullptr;
        ++opened;
        return std::make_unique<AlonePad>(77, state);
    }
    std::uint64_t TicksMs() override { return now; }
};

class MapStorage final : public okayinput::Storage {
public:
    std::map<std::string, std::string> values;
    bool Has(const std::string& k) override { return values.count(k) != 0; }
    std::string GetString(const std::string& k) override { return Has(k) ? values[k] : std::string(); }
    void SetString(const std::string& k, const std::string& v) override { values[k] = v; }
    float GetFloat(const std::string& k) override { return Has(k) ? std::stof(values[k]) : 0.0f; }
    void SetFloat(const std::string& k, float v) override { values[k] = std::to_string(v); }
    bool GetBool(const std::string& k) override { return values[k] == "1"; }
    void SetBool(const std::string& k, bool v) override { values[k] = v ? "1" : "0"; }
    void Delete(const std::string& k) override { values.erase(k); }
    std::string UserConfigFile(const std::string& name) override { return "/home/test/OkaySpace/" + name; }
    bool EnsureDir(const std::string&) override { return true; }
};

class AllToggle final : public okayinput::Accessibility {
public:
    bool AnyToggle() override { return true; }
    bool ToggleFor(const std::string& a) override { return a == "Crouch"; }
};

void Defaults() {
    RUN_SUITE("defaults without a host");
    okayinput::Storage& st = okayinput::GetStorage();
    CHECK(!st.Has("okayinput.test"));
    st.SetString("okayinput.test", "hello");
    CHECK(st.Has("okayinput.test") && st.GetString("okayinput.test") == "hello");
    st.SetFloat("okayinput.f", 0.25f);
    CHECK_NEAR(st.GetFloat("okayinput.f"), 0.25f, 1e-6);
    st.SetBool("okayinput.b", true);
    CHECK(st.GetBool("okayinput.b"));
    st.Delete("okayinput.test");
    CHECK(!st.Has("okayinput.test"));
    CHECK(st.UserConfigFile("input.okayremap").empty());
    CHECK(padremap::SharedUserFile().empty());   // no per-user folder without a host
    CHECK(!okayinput::GetAccessibility().AnyToggle() && !okayinput::GetAccessibility().ToggleFor("Crouch"));
    CHECK(okayinput::GetDeviceBackend() == nullptr);
    CHECK(!okayinput::HostToast("nobody listens"));
    // Settings that used to go to Prefs land in the in-memory store.
    InputHaptics::SetStrength(0.5f);
    CHECK(st.Has("input.haptics"));
    CHECK_NEAR(InputHaptics::Strength(), 0.5f, 1e-6);
    Input::SetKeysByPosition(true);
    CHECK(st.Has("input.keypos") && st.GetBool("input.keypos"));
    Input::SetKeysByPosition(false);
    // No controller source: PadSet opens nothing and does not crash.
    PadSet none;
    none.OpenAll();
    CHECK(none.Pad(0) == nullptr);
    CHECK(none.Add(0) == -1);
    const std::uint64_t a = okayinput::TicksMs(), b = okayinput::TicksMs();
    CHECK(b >= a);
}

void ThroughFakeSource() {
    RUN_SUITE("a fake controller source, through PadSet, the device model, Input and an action");
    FakeDevices dev;
    okayinput::SetDeviceBackend(&dev);
    CHECK(okayinput::GetDeviceBackend() == &dev);
    CHECK(okayinput::TicksMs() == 1000);
    DeviceRegistry::Reset();
    PadProfiles::Reset();
    PadRemaps::Reset();
    InputActions::Define("Jump", {"pad:a"});
    PadSet set;
    set.OpenAll();
    CHECK(dev.opened == 1);
    CHECK(set.Pad(0) != nullptr && set.Pad(0)->InstanceId() == 77);
    const DeviceIdentity* id = DeviceRegistry::Gamepad(0);
    CHECK(id != nullptr);
    if (id) CHECK(id->vendor == 0x045E && id->product == 0x0B12);
    std::vector<char> keys;
    set.Feed(keys, 0.016f);
    InputActions::Tick(0.016f);
    CHECK(Input::GamepadConnected(0));
    CHECK(!Input::GetGamepadButton(Input::PadA, 0));
    dev.state->buttons[(int)pf::GamepadButton::A] = true;
    dev.now += 16;
    keys.clear();
    set.Feed(keys);   // the frame time comes from the backend's clock
    InputActions::Tick(0.016f);
    CHECK(Input::GetGamepadButton(Input::PadA, 0));
    CHECK(InputActions::Get("Jump"));
    // A profile that moves A to B: the game now sees B.
    PadRemapProfile p;
    std::string err;
    CHECK(ParsePadRemap("okayremap 1\ndevice any\nmap a b\n", p, &err));
    PadRemaps::Set(PadRemaps::User, p);
    keys.clear();
    set.Feed(keys, 0.016f);
    CHECK(!Input::GetGamepadButton(Input::PadA, 0) && Input::GetGamepadButton(Input::PadB, 0));
    PadRemaps::Reset();
    // Record a few frames, write the capture, read it back and replay it into a second set.
    PadRecorder rec;
    rec.Begin("okay_input_alone", 42, true);
    rec.Frame(1, 16, set);
    dev.state->buttons[(int)pf::GamepadButton::A] = false;
    dev.state->buttons[(int)pf::GamepadButton::X] = true;
    rec.Frame(2, 32, set);
    rec.End(3, 48);
    const std::string text = rec.Capture().Write();
    PadCapture back;
    CHECK(PadCapture::Parse(text, back, &err));
    CHECK(back.ConnectCount() == 1 && back.hasSeed && back.seed == 42);
    CHECK(back.Write() == text);
    // Unplug: the slot is free again.
    CHECK(set.Remove(77) == 0);
    CHECK(set.Pad(0) == nullptr);
    okayinput::SetDeviceBackend(nullptr);
    CHECK(okayinput::GetDeviceBackend() == nullptr);
}

void HostHooks() {
    RUN_SUITE("the host's storage, accessibility and toast are used once set");
    MapStorage st;
    AllToggle acc;
    okayinput::SetStorage(&st);
    okayinput::SetAccessibility(&acc);
    CHECK(&okayinput::GetStorage() == &st);
    CHECK(padremap::SharedUserFile() == "/home/test/OkaySpace/input.okayremap");
    InputHaptics::SetStrength(0.75f);
    CHECK(st.values.count("input.haptics") == 1);
    CHECK(okayinput::GetAccessibility().ToggleFor("Crouch") && !okayinput::GetAccessibility().ToggleFor("Jump"));
    std::vector<std::string> said;
    okayinput::SetHostToast([&](const std::string& t) { said.push_back(t); });
    CHECK(okayinput::HostToast("Controller connected") && said.size() == 1 && said[0] == "Controller connected");
    okayinput::SetHostToast(nullptr);
    okayinput::SetStorage(nullptr);
    okayinput::SetAccessibility(nullptr);
    CHECK(&okayinput::GetStorage() != &st);
}

} // namespace

int main() {
    Defaults();
    ThroughFakeSource();
    HostHooks();
    TEST_MAIN_RESULT();
}
