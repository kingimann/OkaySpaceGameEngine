// Build Settings > Android: the page's drawing. The decisions are AndroidBuildModel.hpp (tested by
// tests/test_build_settings.cpp), the work is AndroidBuild.cpp; this file only draws them and passes the clicks on.
#include "AndroidBuildPage.hpp"
#include "AndroidBuild.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace oked {
namespace {
namespace oa = okay::android;

void Tip(const char* t) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t); }
void Header(const char* t) { ImGui::Spacing(); ImGui::TextDisabled("%s", t); ImGui::Separator(); }
template <std::size_t N> bool Text(const char* label, char (&buf)[N], const char* hint, float w = 300) {
    ImGui::SetNextItemWidth(w);
    return ImGui::InputTextWithHint(label, hint, buf, N);
}
const ImVec4 kGood(0.45f, 0.85f, 0.5f, 1), kBad(1.0f, 0.5f, 0.45f, 1), kWarn(0.95f, 0.80f, 0.35f, 1);

struct ApiLevel { int api; const char* name; };
const ApiLevel kLevels[] = {{26, "Android 8.0"}, {27, "Android 8.1"}, {28, "Android 9"}, {29, "Android 10"}, {30, "Android 11"},
                            {31, "Android 12"}, {32, "Android 12L"}, {33, "Android 13"}, {34, "Android 14"}, {35, "Android 15"}};
bool ApiCombo(const char* label, int& v) {
    char preview[48];
    std::snprintf(preview, sizeof preview, "API %d", v);
    for (const ApiLevel& l : kLevels) if (l.api == v) std::snprintf(preview, sizeof preview, "API %d (%s)", l.api, l.name);
    bool changed = false;
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo(label, preview)) {
        for (const ApiLevel& l : kLevels) {
            char row[48];
            std::snprintf(row, sizeof row, "API %d (%s)", l.api, l.name);
            if (ImGui::Selectable(row, l.api == v)) { v = l.api; changed = true; }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// A tick box that adds or removes one permission in the ';' list.
void PermissionBox(BuildSettings& b, const char* name, const char* tip) {
    std::vector<std::string> list = andr::PermissionList(b.androidPermissions);
    bool on = std::find(list.begin(), list.end(), name) != list.end();
    if (ImGui::Checkbox(name, &on)) {
        if (on) list.push_back(name); else list.erase(std::remove(list.begin(), list.end(), name), list.end());
        std::string t;
        for (const std::string& p : list) t += (t.empty() ? "" : ";") + p;
        std::snprintf(b.androidPermissions, sizeof b.androidPermissions, "%s", t.c_str());
    }
    Tip(tip);
}

void EnvLine(const char* var) {
    if (!var[0]) return;
    const char* v = std::getenv(var);
    if (v && *v) ImGui::TextColored(kGood, "%s is set on this computer.", var);
    else ImGui::TextColored(kWarn, "%s is not set: set it before you build (the password is never saved in the project).", var);
}

std::vector<oa::Device> s_devices;
bool s_devicesListed = false;
std::string s_startError;
}  // namespace

void DrawAndroidPage(BuildWindowCtx& c) {
    BuildSettings& b = *c.settings;
    const std::string product = c.name ? c.name : "";
    andr::Tick();   // the job moves on while the page is shown (main.cpp also ticks it while the window is open)
    const andr::State& st = andr::Current();
    const std::string home = andr::Home();
    const andr::ToolsStatus tools = andr::Tools(b, home);

    Header("The app");
    Text("Package id##and", b.bundleId, "com.studio.game");
    Tip("The app's unique name on the phone and in Google Play (the Player page's Identifier). Letters, digits and underscores, in two or more parts.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Make one from the name")) std::snprintf(b.bundleId, sizeof b.bundleId, "%s", andr::SuggestPackageId(b.company, product).c_str());
    const std::string pidProblem = oa::CheckPackageId(b.bundleId);
    if (!pidProblem.empty()) ImGui::TextColored(kBad, "%s", pidProblem.c_str());
    const oa::AppSettings app = andr::AppSettingsFrom(b, product);
    ImGui::Text("Version %s (from the Player page)", app.versionName.c_str());
    ImGui::SetNextItemWidth(160);
    ImGui::InputInt("Version code", &b.androidVersionCode);
    b.androidVersionCode = std::max(0, std::min(oa::kMaxVersionCode, b.androidVersionCode));
    Tip("A whole number that must grow with every release you upload. 0 works it out from the version: 1.2.3 becomes 10203.");
    ImGui::SameLine();
    ImGui::TextDisabled("(the APK gets %d)", oa::EffectiveVersionCode(app));
    ApiCombo("Lowest Android version", b.androidMinSdk);
    Tip("Phones older than this cannot install the game. API 26 (Android 8.0) is the lowest the engine supports.");
    ApiCombo("Target Android version", b.androidTargetSdk);
    Tip("The Android version the game is made for. Google Play asks for a recent one.");
    {
        static const char* names[] = {"Any (follows the phone)", "Landscape", "Portrait", "Landscape, either way up", "Portrait, either way up"};
        ImGui::SetNextItemWidth(220);
        ImGui::Combo("Screen orientation", &b.androidOrientation, names, 5);
        b.androidOrientation = std::max(0, std::min(4, b.androidOrientation));
    }
    ImGui::Text("Icon: %s", b.icon[0] ? b.icon : "none (the Player page's Icon is used when set)");

    Header("Permissions");
    PermissionBox(b, "VIBRATE", "Lets the game vibrate the phone.");
    ImGui::SameLine(); PermissionBox(b, "INTERNET", "Needed for online play, leaderboards and downloads.");
    ImGui::SameLine(); PermissionBox(b, "ACCESS_NETWORK_STATE", "Lets the game see whether it is on Wi-Fi or mobile data.");
    Text("All permissions##andperm", b.androidPermissions, "VIBRATE;INTERNET", 420);
    Tip("Every permission the app asks for, separated by ';'. Short names (CAMERA) or full ones (android.permission.CAMERA).");

    Header("Devices");
    ImGui::Checkbox("Phones and tablets (arm64-v8a)", &b.androidArm64);
    Tip("Nearly every Android phone and tablet made since 2017.");
    ImGui::SameLine();
    ImGui::Checkbox("Emulator (x86_64)", &b.androidX86_64);
    Tip("The Android emulator on a PC. Adds a second copy of the game's library to the APK.");

    Header("Signing");
    {
        int mode = b.androidRelease ? 1 : 0;
        ImGui::RadioButton("Debug key (for testing)", &mode, 0);
        ImGui::SameLine();
        ImGui::RadioButton("My release key", &mode, 1);
        b.androidRelease = mode == 1;
    }
    if (b.androidRelease) {
        Text("Keystore file##and", b.androidKeystore, "C:/keys/upload.jks", 360);
        Text("Key alias##and", b.androidKeyAlias, "upload", 200);
        Text("Keystore password variable##and", b.androidStorePassEnv, "OKAY_ANDROID_KEYSTORE_PASS", 260);
        EnvLine(b.androidStorePassEnv);
        Text("Key password variable##and", b.androidKeyPassEnv, "empty = the keystore password", 260);
        EnvLine(b.androidKeyPassEnv);
    } else {
        ImGui::TextDisabled("The debug keystore is made once in %s.", oa::DefaultDebugKeystore(home.empty() ? "~" : home).c_str());
    }

    Header("Android tools");
    if (tools.Ready()) ImGui::TextColored(kGood, "Ready: %s (%s).", tools.root.c_str(), tools.from.c_str());
    else for (const std::string& m : tools.missing) { ImGui::PushTextWrapPos(0); ImGui::TextColored(kWarn, "%s", m.c_str()); ImGui::PopTextWrapPos(); }
    if (!tools.Ready()) {
        ImGui::BeginDisabled(st.running);
        if (ImGui::Button("Get the Android tools")) ImGui::OpenPopup("##andlicence");
        ImGui::EndDisabled();
        Tip("Downloads Google's Android SDK and NDK (about 2.5 GB unpacked) into your home folder, outside every project.\n"
            "Google's licence comes first; nothing is downloaded until you accept it.");
        if (ImGui::BeginPopup("##andlicence")) {
            ImGui::TextUnformatted("The Android SDK and NDK are Google's, under the Android Software Development Kit License Agreement:");
            ImGui::TextUnformatted("https://developer.android.com/studio/terms");
            ImGui::TextUnformatted("They are downloaded from dl.google.com into your home folder (android-sdk-cache), checked against Google's checksums.");
            if (ImGui::Button("I accept the licence: download")) {
                std::string err;
                if (!andr::StartGetTools(true, err)) s_startError = err; else s_startError.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    Text("Android SDK folder##and", b.androidSdk, "empty = found automatically", 360);
    Tip("Leave empty to use ANDROID_SDK_ROOT, ANDROID_HOME, or the folder Get the Android tools fills.");

    Header("Build and Run");
    if (tools.Ready()) {
        if (ImGui::SmallButton("Find devices")) { s_devices = andr::ListDevices(b); s_devicesListed = true; }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(260);
        const char* cur = b.androidDevice[0] ? b.androidDevice : "the only one connected";
        if (ImGui::BeginCombo("Device", cur)) {
            if (ImGui::Selectable("the only one connected", !b.androidDevice[0])) b.androidDevice[0] = 0;
            for (const oa::Device& d : s_devices) {
                const std::string row = d.serial + "  " + (d.model.empty() ? d.state : d.model) + (d.emulator ? " (emulator)" : "");
                if (ImGui::Selectable(row.c_str(), d.serial == b.androidDevice)) std::snprintf(b.androidDevice, sizeof b.androidDevice, "%s", d.serial.c_str());
            }
            ImGui::EndCombo();
        }
        if (s_devicesListed && s_devices.empty()) ImGui::TextColored(kWarn, "No device found. Plug a phone in with USB debugging on, or start an emulator.");
    }
    const std::vector<std::string> problems = andr::SettingsProblems(b, product, home, [](const char* n) { return std::getenv(n); },
                                                                     [](const std::string& p) { FILE* f = std::fopen(p.c_str(), "rb"); if (f) std::fclose(f); return f != nullptr; });
    bool haveLib = !andr::EngineSource().empty();
    if (!haveLib) {
        haveLib = !andr::AbisFrom(b).empty();
        for (const auto& l : andr::PrebuiltLibs(andr::EditorDir(), andr::AbisFrom(b))) { FILE* f = std::fopen(l.second.c_str(), "rb"); if (f) std::fclose(f); else haveLib = false; }
    }
    const andr::Buttons btn = andr::DecideButtons(tools, problems, st.running, haveLib);
    ImGui::BeginDisabled(!btn.build);
    if (ImGui::Button("Build APK") && c.androidBuild) c.androidBuild(0);
    ImGui::SameLine();
    if (ImGui::Button("Build and Run") && c.androidBuild) c.androidBuild(1);
    ImGui::SameLine();
    if (ImGui::Button("Debug") && c.androidBuild) c.androidBuild(2);
    ImGui::EndDisabled();
    if (!btn.build && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", btn.why.c_str());
    if (!btn.build && !btn.why.empty()) { ImGui::PushTextWrapPos(0); ImGui::TextDisabled("%s", btn.why.c_str()); ImGui::PopTextWrapPos(); }
    if (!s_startError.empty()) ImGui::TextColored(kBad, "%s", s_startError.c_str());

    if (st.running || st.logcat || !st.log.empty()) {
        Header("Progress");
        if (st.running) {
            ImGui::ProgressBar(st.progress, ImVec2(360, 0));
            ImGui::SameLine();
            if (ImGui::SmallButton("Stop")) andr::Stop();
            ImGui::TextUnformatted(st.step.c_str());
        } else if (!st.lastError.empty()) {
            ImGui::PushTextWrapPos(0); ImGui::TextColored(kBad, "The last Android job did not finish: %s", st.lastError.c_str()); ImGui::PopTextWrapPos();
        } else if (st.lastOk) {
            ImGui::TextColored(kGood, "Done.%s%s", st.apk.empty() ? "" : " APK: ", st.apk.c_str());
        }
        if (st.logcat) { ImGui::SameLine(); if (ImGui::SmallButton("Stop the log")) andr::Stop(); }
        ImGui::BeginChild("##andlog", ImVec2(0, 180), ImGuiChildFlags_Borders);
        const size_t from = st.log.size() > 300 ? st.log.size() - 300 : 0;
        for (size_t i = from; i < st.log.size(); ++i) {
            const std::string& l = st.log[i];
            const bool bad = l.rfind("FAILED", 0) == 0 || l.rfind("cannot", 0) == 0;
            if (bad) ImGui::TextColored(kBad, "%s", l.c_str()); else ImGui::TextUnformatted(l.c_str());
        }
        if (st.running || st.logcat) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }
}

}  // namespace oked
