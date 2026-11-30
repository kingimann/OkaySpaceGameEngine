// The device simulator's engine side, end to end with a real scene and OkayScript: the device status
// (okay/Core/DeviceStatus.hpp) read through the shared script table (battery_level, network_reachability, location_*,
// system_language, device_volume, device_gyro), the accelerometer fed through Input::FeedAcceleration read as
// device_acceleration(), and the app events (on_application_pause, on_low_memory, on_device_button) delivered to scripts
// and visual scripts by DispatchDeviceEvents (okay/Scene/SceneDeviceEvents.hpp).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Scene/SceneDeviceEvents.hpp"

using namespace okay;

int main() {
    RUN_SUITE("device_events");
    device::Reset();
    CHECK(DeviceEventPascalName("on_application_pause") == "OnApplicationPause");
    CHECK(DeviceEventPascalName("on_low_memory") == "OnLowMemory");

    Scene s("Device"); s.physicsEnabled = false;
    GameObject* go = s.CreateGameObject("Logic");
    auto* sc = go->AddComponent<ScriptComponent>("okayscript");
    sc->LoadSource(
        "var paused = 0\n"
        "var resumes = 0\n"
        "var low = 0\n"
        "var button = \"\"\n"
        "var battery = 0\n"
        "var net = \"\"\n"
        "var lat = 0\n"
        "var lon = 0\n"
        "var lang = \"\"\n"
        "var vol = 0\n"
        "var locOn = 0\n"
        "function on_application_pause(p) { if (p) { paused = paused + 1 } else { resumes = resumes + 1 } }\n"
        "function on_low_memory() { low = low + 1 }\n"
        "function on_device_button(name) { button = name }\n"
        "function on_update() {\n"
        "  battery = battery_level()\n"
        "  net = network_reachability()\n"
        "  lat = location_latitude()\n"
        "  lon = location_longitude()\n"
        "  lang = system_language()\n"
        "  vol = device_volume()\n"
        "  if (location_enabled()) { locOn = 1 } else { locOn = 0 }\n"
        "}\n");
    auto* vsc = go->AddComponent<VisualScriptComponent>();
    std::string err;
    auto graph = vs::NodeGraph::Parse(
        "node 1 OnLanguageChanged\n"   // any event node: the entry's name is what DispatchDeviceEvents raises
        "node 2 AddVar pauses\n"
        "node 3 Const 1\n"
        "exec 1 0 2\n"
        "data 2 0 3 0\n"
        "entry OnApplicationPause 1\n", &err);
    CHECK(graph != nullptr);
    if (graph) vsc->SetGraph(std::move(graph));
    s.Start();
    s.Update(1.0f / 60.0f);
    auto* vm = sc->VM();
    CHECK(vm != nullptr);
    if (!vm) TEST_MAIN_RESULT();

    // A desktop: nothing feeds the status, the script reads "unknown".
    CHECK_NEAR(vm->GetGlobal("battery").AsFloat(), -1.0f, 1e-5f);
    CHECK(vm->GetGlobal("net").AsString() == "unknown");
    CHECK_NEAR(vm->GetGlobal("locOn").AsFloat(), 0.0f, 1e-5f);

    // The simulator feeds it (what DevEmuPublish writes each frame).
    device::Status& st = device::Current();
    st.fed = true; st.batteryLevel = 0.42f; st.connection = "cellular"; st.locationOn = true;
    st.latitude = 35.6762; st.longitude = 139.6503; st.systemLanguage = "fr"; st.volume = 0.625f;
    s.Update(1.0f / 60.0f);
    CHECK_NEAR(vm->GetGlobal("battery").AsFloat(), 0.42f, 1e-5f);
    CHECK(vm->GetGlobal("net").AsString() == "cellular");
    CHECK_NEAR(vm->GetGlobal("lat").AsFloat(), 35.6762f, 1e-3f);
    CHECK_NEAR(vm->GetGlobal("lon").AsFloat(), 139.6503f, 1e-3f);
    CHECK(vm->GetGlobal("lang").AsString() == "fr");
    CHECK_NEAR(vm->GetGlobal("vol").AsFloat(), 0.625f, 1e-5f);
    CHECK_NEAR(vm->GetGlobal("locOn").AsFloat(), 1.0f, 1e-5f);

    // The motion sensor through the Input API, read by a script.
    Input::FeedAcceleration(0.0f, 0.0f, -1.0f);   // flat on a table
    CHECK(Input::HasAccelerometer());
    sc->LoadSource("var az = 0\nvar gx = 0\nfunction on_update() { var a = device_acceleration()\n az = a.z\n var g = device_gyro()\n gx = g.x }\n");
    st.gyro[0] = 1.5f;
    s.Start();
    s.Update(1.0f / 60.0f);
    vm = sc->VM();
    if (vm) {
        CHECK_NEAR(vm->GetGlobal("az").AsFloat(), -1.0f, 1e-5f);
        CHECK_NEAR(vm->GetGlobal("gx").AsFloat(), 1.5f, 1e-5f);
    }
    Input::FeedAcceleration(0.0f, 0.0f, 0.0f);

    // The app's events reach the scripts.
    sc->LoadSource(
        "var paused = 0\nvar resumes = 0\nvar low = 0\nvar button = \"\"\n"
        "function on_application_pause(p) { if (p) { paused = paused + 1 } else { resumes = resumes + 1 } }\n"
        "function on_low_memory() { low = low + 1 }\n"
        "function on_device_button(name) { button = name }\n");
    s.Start();
    s.Update(1.0f / 60.0f);
    vm = sc->VM();
    device::Post("on_application_pause", "true");
    device::Post("on_device_button", "volume_up");
    device::Post("on_low_memory");
    int calls = DispatchDeviceEvents(s, device::TakeEvents());
    CHECK(calls == 6);   // three events x (one script + one visual script)
    if (vm) {
        CHECK_NEAR(vm->GetGlobal("paused").AsFloat(), 1.0f, 1e-5f);
        CHECK_NEAR(vm->GetGlobal("resumes").AsFloat(), 0.0f, 1e-5f);
        CHECK_NEAR(vm->GetGlobal("low").AsFloat(), 1.0f, 1e-5f);
        CHECK(vm->GetGlobal("button").AsString() == "volume_up");
    }
    device::Post("on_application_pause", "false");
    DispatchDeviceEvents(s, device::TakeEvents());
    if (vm) CHECK_NEAR(vm->GetGlobal("resumes").AsFloat(), 1.0f, 1e-5f);
    CHECK_NEAR(vsc->GetVariable("pauses").AsFloat(), 2.0f, 1e-5f);   // the visual script's On Application Pause ran for both

    // A scene whose scripts do not run gets nothing.
    s.runScripts = false;
    device::Post("on_low_memory");
    CHECK(DispatchDeviceEvents(s, device::TakeEvents()) == 0);
    device::Reset();
    TEST_MAIN_RESULT();
}
