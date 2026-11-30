// The engine's side of the input core's seams (okay/Input/InputHost.hpp, OkayInput stage 4).
//
// The input core (okayinput/) used to call Prefs, Paths, Accessibility, the script UI's toast and okay::platform directly.
// After the split it calls the small interfaces in InputHost.hpp, and this file fills them in with exactly the calls it
// made before, so an engine program behaves as it did.
//
// It is compiled once as its own object (okay_input_host in engine/CMakeLists.txt) and handed to every program that
// links okay_engine (an INTERFACE source), so its installer below always runs before main(). In a static library it could
// be left out by the linker, because nothing refers to it by name.
#include "okay/Input/InputHost.hpp"
#include "okay/Core/AccessibilitySettings.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Scripting/ScriptUI.hpp"

namespace okay {
namespace {

class PrefsStorage final : public okayinput::Storage {
public:
    bool Has(const std::string& key) override { return Prefs::Has(key); }
    std::string GetString(const std::string& key) override { return Prefs::GetString(key); }
    void SetString(const std::string& key, const std::string& value) override { Prefs::SetString(key, value); }
    float GetFloat(const std::string& key) override { return Prefs::GetFloat(key); }
    void SetFloat(const std::string& key, float value) override { Prefs::SetFloat(key, value); }
    bool GetBool(const std::string& key) override { return Prefs::GetBool(key); }
    void SetBool(const std::string& key, bool value) override { Prefs::SetBool(key, value); }
    void Delete(const std::string& key) override { Prefs::Delete(key); }
    std::string UserConfigFile(const std::string& name) override {
        const std::string dir = Paths::ConfigDirFor(Paths::CurrentPlatform(), Paths::Env::Current(), "OkaySpace");
        return dir.empty() ? std::string() : Paths::Join(dir, name);
    }
    bool EnsureDir(const std::string& dir) override { return Paths::EnsureDir(dir); }
};

class EngineAccessibility final : public okayinput::Accessibility {
public:
    bool AnyToggle() override { return okay::Accessibility::AnyToggle(); }
    bool ToggleFor(const std::string& action) override { return okay::Accessibility::ToggleFor(action); }
};

/// Asks okay::platform::Default() on every call, as PadSet did, so a backend set later (or a test's fake) is used.
class PlatformDevices final : public okayinput::DeviceBackend {
public:
    int GamepadDeviceCount() override { platform::Backend* b = platform::Default(); return b ? b->GamepadDeviceCount() : 0; }
    bool IsGamepad(int deviceIndex) override { platform::Backend* b = platform::Default(); return b && b->IsGamepad(deviceIndex); }
    std::unique_ptr<platform::Gamepad> OpenGamepad(int deviceIndex) override {
        platform::Backend* b = platform::Default();
        return b ? b->OpenGamepad(deviceIndex) : nullptr;
    }
    std::uint64_t TicksMs() override { return platform::TicksMs(); }
};

struct Install {
    Install() {
        static PrefsStorage storage;
        static EngineAccessibility access;
        static PlatformDevices devices;
        okayinput::SetStorage(&storage);
        okayinput::SetAccessibility(&access);
        okayinput::SetDeviceBackend(&devices);
        okayinput::SetHostToast([](const std::string& text) {
            if (ScriptUIBridge* ui = GetScriptUI()) ui->Toast(text.c_str(), 0, 3.0f);
        });
    }
};
const Install g_install;

} // namespace
} // namespace okay
