// Project Settings > Mobile (feature map 37.10): the project's Mobile settings (okay/Platform/MobileSettings.hpp), edited in place
// and checked as they change. Drawn with OkayUI through the editor's Dear-ImGui-named API, like the rest of Project Settings.
// The model, the file lines and the checks are in the engine (tested by tests/test_mobile.cpp); this file only draws them.
// Written for this engine; no outside code.
#include "MobileSettingsPanel.hpp"
#include "imgui.h"
#include "EditorWidgets.hpp"   // FitCombo: combos as wide as their longest choice
#include <cstdio>
#include <cstring>
#include <string>

namespace oked {

namespace {
namespace mo = okay::mobile;

// A slider or number field: a 160-pixel frame (times the UI scale in the label column) and its label (OkayUI's item width covers the
// label too when it comes after the box; in the label column the width is the box's alone).
void FieldWidth(const char* label) {
    if (OkayUI::LabelColumnWidth() > 0.0f) { ImGui::SetNextItemWidth(oked::UiPx(160.0f)); return; }   // UI round 18 (audit item 70)
    const char* hh = std::strstr(label, "##");
    const std::string vis = hh ? std::string(label, hh) : std::string(label);
    ImGui::SetNextItemWidth(160.0f + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(vis.c_str()).x);
}

bool Text(const char* label, std::string& v, int cap = 256) {
    char buf[1024];
    std::snprintf(buf, sizeof buf, "%s", v.c_str());
    if (cap > (int)sizeof buf) cap = (int)sizeof buf;
    if (!ImGui::InputText(label, buf, cap, 0, nullptr)) return false;
    v = buf;
    return true;
}
} // namespace

bool DrawMobileProjectSettings(okay::mobile::Settings& s) {
    bool ch = false;
    ImGui::TextWrapped("For Android and iOS builds and the device simulator. Passwords are never saved here: the build reads them from the environment variables named below.");
    // UI round 18 (audit item 70): the Inspector's look, as the rest of the editor's forms (labels in a column on the left, every box
    // starting at the same place; before, each label came after its field). The check list at the end stays full width.
    oked::PushInspectorForm();
    ImGui::SeparatorText("Screen");
    static const char* kOrient[] = {"Portrait", "Landscape left", "Upside down", "Landscape right"};
    for (int i = 0; i < 4; ++i) {
        bool on = (s.orientations >> i) & 1u;
        if (i) SameLineIfFits(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(kOrient[i]).x);   // wraps on a narrow panel
        if (ImGui::Checkbox(kOrient[i], &on)) { if (on) s.orientations |= 1u << i; else s.orientations &= ~(1u << i); ch = true; }
    }
    int start = (int)s.startOrientation;
    if (FitCombo("Starts in", &start, kOrient, 4)) { s.startOrientation = (mo::Orientation)start; ch = true; }
    int safe = (int)s.safeArea;
    if (FitCombo("Safe area", &safe, "Keep UI clear of notches and bars\0Ignore (the game handles its edges)\0")) { s.safeArea = (mo::SafeAreaMode)safe; ch = true; }
    int touch = (int)s.touchControls;
    if (FitCombo("On-screen controls", &touch, "None\0Joystick\0Joystick and buttons\0D-pad\0")) { s.touchControls = (mo::TouchControlsDefault)touch; ch = true; }

    ImGui::SeparatorText("Battery");
    int cap = s.power.fpsCap == 30 ? 0 : s.power.fpsCap == 60 ? 1 : 2;
    if (FitCombo("Frame cap", &cap, "30 fps\00060 fps\0Uncapped (the screen's rate)\0")) { s.power.fpsCap = cap == 0 ? 30 : cap == 1 ? 60 : 0; ch = true; }
    ch |= ImGui::Checkbox("Lower quality on a low battery", &s.power.lowerQualityOnBattery);
    FieldWidth("Low battery level");
    ch |= ImGui::SliderFloat("Low battery level", &s.power.lowBatteryLevel, 0.05f, 0.5f, "%.2f");
    ch |= ImGui::Checkbox("Lower quality when the phone is hot", &s.power.lowerQualityWhenHot);
    ch |= ImGui::Checkbox("Pause drawing when nobody touches the screen", &s.power.pauseRenderingWhenIdle);
    FieldWidth("Idle after (seconds)");
    ch |= ImGui::SliderFloat("Idle after (seconds)", &s.power.idleSeconds, 5.0f, 600.0f, "%.0f");

    ImGui::SeparatorText("Quality per device tier");
    static const char* kQ[] = {"Low", "Medium", "High"};
    static const char* kTier[] = {"Low-end phones", "Mid-range phones", "Fast phones"};
    for (int t = 0; t < 3; ++t) ch |= FitCombo(kTier[t], &s.tierQuality[t], kQ, 3);

    ImGui::SeparatorText("Permissions the game asks for");
    for (int i = 0; i < (int)mo::Permission::Count; ++i) {
        const mo::Permission p = (mo::Permission)i;
        bool on = s.Requests(p);
        if (ImGui::Checkbox(mo::PermissionName(p), &on)) { s.SetRequest(p, on); ch = true; }
        if (on && mo::IosUsageKey(p)[0]) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(oked::UiPx(260));
            ImGui::PushID(i);
            ch |= Text("Why (shown when asking)", s.ios.usage[i], 512);
            ImGui::PopID();
        }
    }

    ImGui::SeparatorText("Android");
    ch |= Text("Package id##and", s.android.packageId);
    FieldWidth("Version code##and");
    ch |= ImGui::InputInt("Version code##and", &s.android.versionCode, 1, 10);
    ch |= Text("Version name##and", s.android.versionName, 64);
    FieldWidth("Lowest Android (API)##and");
    ch |= ImGui::InputInt("Lowest Android (API)##and", &s.android.minSdk, 1, 1);
    FieldWidth("Target Android (API)##and");
    ch |= ImGui::InputInt("Target Android (API)##and", &s.android.targetSdk, 1, 1);
    ch |= Text("Icon (PNG)##and", s.android.icon);
    ch |= Text("Release keystore##and", s.android.keystorePath);
    ch |= Text("Key alias##and", s.android.keyAlias, 128);
    ch |= Text("Keystore password variable##and", s.android.keystorePasswordEnv, 64);
    ch |= Text("Key password variable##and", s.android.keyPasswordEnv, 64);

    ImGui::SeparatorText("iOS");
    ch |= Text("Bundle id##ios", s.ios.bundleId);
    ch |= Text("Team ID##ios", s.ios.teamId, 16);
    ch |= Text("Version##ios", s.ios.version, 32);
    ch |= Text("Build##ios", s.ios.build, 32);
    ch |= Text("Lowest iOS##ios", s.ios.deploymentTarget, 16);
    ch |= Text("Icon (PNG)##ios", s.ios.icon);
    ch |= Text("Launch screen colour##ios", s.ios.launchColor, 16);
    int sign = (int)s.ios.signing;
    if (FitCombo("Signing##ios", &sign, "Automatic\0Manual\0")) { s.ios.signing = (mo::IosSigning)sign; ch = true; }
    if (s.ios.signing == mo::IosSigning::Manual) ch |= Text("Provisioning profile##ios", s.ios.profileName);

    oked::PopInspectorForm();
    const std::vector<mo::Issue> issues = mo::Validate(s, mo::Target::Any);
    ImGui::SeparatorText(issues.empty() ? "Checks: all fine" : "Checks");
    for (const mo::Issue& i : issues) {
        ImGui::PushStyleColor(ImGuiCol_Text, i.error ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f) : ImVec4(1.0f, 0.8f, 0.35f, 1.0f));
        ImGui::TextWrapped("%s %s", i.error ? "Error:" : "Note:", i.text.c_str());
        ImGui::PopStyleColor();
    }
    return ch;
}

} // namespace oked
