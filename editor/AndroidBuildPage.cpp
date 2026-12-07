// Build Settings > Android: the page's drawing. The decisions are AndroidBuildModel.hpp (tested by
// tests/test_build_settings.cpp), the work is AndroidBuild.cpp; this file only draws them and passes the clicks on.
#include "AndroidBuildPage.hpp"
#include "AndroidBuild.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace oked {
namespace {
namespace oa = okay::android;

using bsw::Tip;   // BuildSettingsWindow.hpp
using bsw::Header;
const ImVec4 kGood(0.45f, 0.85f, 0.5f, 1), kBad(1.0f, 0.5f, 0.45f, 1), kWarn(0.95f, 0.80f, 0.35f, 1);

// ---- The layout: one label column down the page (OkayUI's StyleVar_LabelColumn, as the Inspector lays out its fields), every
// field filling the rest of the row, long paths shortened in the middle, everything else wrapped. AndroidPageLayoutCheck records
// what does not fit (tests/okayui_port_android). ----
std::vector<std::string>* s_layoutProblems = nullptr;
float s_right = 0.0f;   // the content's right edge on screen, this frame
float PadX() { return ImGui::GetStyle().FramePadding.x; }
void CheckRow(const char* what) {
    if (!s_layoutProblems) return;
    if (ImGui::GetItemRectMax().x > s_right + 1.0f) s_layoutProblems->push_back(std::string(what) + ": runs past the right edge");
}
// The layout mode this frame: a label column (labels left, fields right) when the longest label fits in 40% of the page, else
// stacked (each label on its own row above its field, as a narrow Inspector does), so no label is ever cut.
bool s_stacked = false;
float s_col = 0.0f;   // the label column's width (0 when stacked)
std::string VisibleLabel(const char* label) { const char* h = std::strstr(label, "##"); return h ? std::string(label, h) : std::string(label); }
// The label to pass to a field: as it is with the column; stacked, the label is drawn on its own row first and the field gets a hidden one.
const char* Labelled(const char* label) {
    static std::string ids[8];
    static int next = 0;
    if (!s_stacked) return label;
    const std::string vis = VisibleLabel(label);
    ImGui::TextUnformatted(vis.c_str());
    CheckRow(vis.c_str());
    std::string& id = ids[next++ & 7];
    id = "##" + std::string(label);
    return id.c_str();
}
void CheckLabel(const char* label) {
    if (!s_layoutProblems || s_stacked) return;
    const std::string vis = VisibleLabel(label);
    if (ImGui::CalcTextSize(vis.c_str()).x > s_col - 8.0f) s_layoutProblems->push_back("label \"" + vis + "\" is cut by the label column");
}
// A field's value (or its hint when empty) must fit inside its box (the item's rectangle covers its label in the column).
void CheckFits(const char* what, const char* shown) {
    if (!s_layoutProblems) return;
    CheckRow(what);
    CheckLabel(what);
    const float box = ImGui::GetItemRectMax().x - ImGui::GetItemRectMin().x - (s_stacked ? 0.0f : s_col);
    const float need = ImGui::CalcTextSize(shown).x + 2.0f * PadX();
    if (need > box + 0.5f) s_layoutProblems->push_back(std::string(what) + ": \"" + shown + "\" is cut off (" + std::to_string((int)need) + " > " + std::to_string((int)box) + " px)");
}
template <std::size_t N> bool Field(const char* label, char (&buf)[N], const char* hint, const char* tip) {
    ImGui::SetNextItemWidth(-1.0f);
    const bool ch = ImGui::InputTextWithHint(Labelled(label), hint, buf, N);
    Tip(tip);
    CheckFits(label, buf[0] ? buf : hint);
    return ch;
}
// A path or any one long word that cannot wrap: "C:/Users/.../android-sdk-cache/sdk" when it does not fit in `room` pixels.
std::string ShortenMiddle(const std::string& s, float room) {
    if (ImGui::CalcTextSize(s.c_str()).x <= room || s.size() < 8) return s;
    size_t keep = s.size();
    while (keep > 6) {
        --keep;
        const size_t head = keep / 3, tail = keep - head;
        const std::string t = s.substr(0, head) + "..." + s.substr(s.size() - tail);
        if (ImGui::CalcTextSize(t.c_str()).x <= room) return t;
    }
    return "..." + s.substr(s.size() - 3);
}
// "<prefix><path><suffix>" on one line when it fits; else the words on one line and the path, shortened in the middle, on the next.
void PathLine(const ImVec4& col, const std::string& prefix, const std::string& path, const std::string& suffix) {
    const float avail = s_right - ImGui::GetCursorScreenPos().x;
    std::string line = prefix + path + suffix;
    if (ImGui::CalcTextSize(line.c_str()).x > avail) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(col, "%s", (prefix + suffix).c_str());
        ImGui::PopTextWrapPos();
        line = ShortenMiddle(path, avail);
    }
    ImGui::TextColored(col, "%s", line.c_str());
    if (line.find("...") != std::string::npos) Tip(path.c_str());   // the whole path on hover
    CheckRow(prefix.c_str());
}
// A path (or any long one-word value: a variable name) field: while it is not being edited it shows the value shortened in the
// middle so it fits; a click edits the whole text.
std::string s_editingPath;   // the label of the path field being edited ("" = none)
template <std::size_t N> bool PathField(const char* label, char (&buf)[N], const char* hint, const char* tip) {
    if (s_editingPath == label) {
        ImGui::SetNextItemWidth(-1.0f);
        const bool ch = ImGui::InputTextWithHint(Labelled(label), hint, buf, N);
        Tip(tip);
        if (!ImGui::IsItemActive() && ImGui::IsMouseClicked(0) && !ImGui::IsItemHovered()) s_editingPath.clear();   // a click elsewhere ends the editing
        if (s_layoutProblems) CheckRow(label);
        return ch;
    }
    const char* id = Labelled(label);
    const float box = ImGui::GetContentRegionAvail().x - (s_stacked ? 0.0f : s_col) - 2.0f * PadX();
    char shown[N + 8];
    std::snprintf(shown, sizeof shown, "%s", buf[0] ? ShortenMiddle(buf, box - 2.0f).c_str() : "");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint(id, hint, shown, sizeof shown, OkayUI::InputText_ReadOnly);
    Tip(buf[0] ? (std::string(buf) + "\n\nClick to change it.").c_str() : tip);
    if (ImGui::IsItemClicked(0)) s_editingPath = label;
    CheckFits(label, shown[0] ? shown : hint);
    return false;
}
void Wrapped(const ImVec4& col, const std::string& text) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(col, "%s", text.c_str());
    ImGui::PopTextWrapPos();
    CheckRow(text.substr(0, 24).c_str());
}

// The same fields on a std::string (okay::mobile::Settings keeps strings).
bool Field(const char* label, std::string& v, const char* hint, const char* tip) {
    char buf[512];
    std::snprintf(buf, sizeof buf, "%s", v.c_str());
    if (!Field(label, buf, hint, tip)) return false;
    v = buf;
    return true;
}
bool PathField(const char* label, std::string& v, const char* hint, const char* tip) {
    char buf[512];
    std::snprintf(buf, sizeof buf, "%s", v.c_str());
    if (!PathField(label, buf, hint, tip)) return false;
    v = buf;
    return true;
}

struct ApiLevel { int api; const char* name; };
const ApiLevel kLevels[] = {{24, "Android 7.0"}, {25, "Android 7.1"}, {26, "Android 8.0"}, {27, "Android 8.1"}, {28, "Android 9"}, {29, "Android 10"}, {30, "Android 11"},
                            {31, "Android 12"}, {32, "Android 12L"}, {33, "Android 13"}, {34, "Android 14"}, {35, "Android 15"}};
bool ApiCombo(const char* label, int& v, const char* tip) {
    char preview[48];
    std::snprintf(preview, sizeof preview, "API %d", v);
    for (const ApiLevel& l : kLevels) if (l.api == v) std::snprintf(preview, sizeof preview, "API %d (%s)", l.api, l.name);
    bool changed = false;
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo(Labelled(label), preview);
    if (!open) { Tip(tip); CheckFits(label, preview); }
    if (open) {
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
// A tick box keeps its label on its right, outside the label column (its label is its whole meaning).
bool Tick(const char* label, bool* v) {
    OkayUI::PushStyleVar(OkayUI::StyleVar_LabelColumn, 0.0f);
    const bool ch = ImGui::Checkbox(label, v);
    OkayUI::PopStyleVar();
    return ch;
}
void PermissionBox(BuildSettings& b, const char* name, const char* tip) {
    std::vector<std::string> list = andr::PermissionList(b.androidPermissions);
    bool on = std::find(list.begin(), list.end(), name) != list.end();
    if (Tick(name, &on)) {
        if (on) list.push_back(name); else list.erase(std::remove(list.begin(), list.end(), name), list.end());
        std::string t;
        for (const std::string& p : list) t += (t.empty() ? "" : ";") + p;
        std::snprintf(b.androidPermissions, sizeof b.androidPermissions, "%s", t.c_str());
    }
    Tip(tip);
    CheckRow(name);
}

void EnvLine(const char* var) {
    if (!var[0]) return;
    const char* v = std::getenv(var);
    if (v && *v) Wrapped(kGood, std::string(var) + " is set on this computer.");
    else Wrapped(kWarn, std::string(var) + " is not set: set it before you build (the password is never saved in the project).");
}

std::vector<oa::Device> s_devices;
bool s_devicesListed = false;
std::string s_startError;
}  // namespace

void AndroidPageLayoutCheck(std::vector<std::string>* problems) { s_layoutProblems = problems; }

void DrawAndroidPage(BuildWindowCtx& c) {
    BuildSettings& b = *c.settings;
    const std::string product = c.name ? c.name : "";
    andr::Tick();   // the job moves on while the page is shown (main.cpp also ticks it while the window is open)
    const andr::State& st = andr::Current();
    const std::string home = andr::Home();
    const andr::ToolsStatus tools = andr::Tools(b, home);
    s_right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    // The label column: as wide as the longest label at this UI scale plus the column's gap; stacked when that is more than 40%
    // of the page (a large UI scale or a narrow window).
    {
        static const char* kLabels[] = {"Package id", "Version code", "Version name", "Lowest Android", "Target Android", "Orientation", "Icon (PNG)", "Extra permissions",
                                        "Keystore file", "Key alias", "Store password from", "Key password from", "Android SDK folder", "Device"};
        float longest = 0.0f;
        for (const char* l : kLabels) longest = std::max(longest, ImGui::CalcTextSize(l).x);
        s_col = std::ceil(longest + 8.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f);
        s_stacked = s_col > ImGui::GetContentRegionAvail().x * 0.4f;   // the fields keep at least 60% of the row
        if (s_stacked) s_col = 0.0f;
    }
    OkayUI::PushStyleVar(OkayUI::StyleVar_LabelColumn, s_col);

    // The app's values are the project's mobile settings (Project Settings > Mobile shows the same ones): one set, saved with the
    // project. Only the ABIs, the extra permissions, the SDK folder and the device are Build Settings of this page.
    static okay::mobile::Settings s_noProject;   // a window with no project (tests): edits go nowhere
    okay::mobile::Settings& m = c.mobile ? *c.mobile : s_noProject;
    bool mch = false;
    Header("The app");
    mch |= Field("Package id##and", m.android.packageId, andr::EffectivePackageId(b, okay::mobile::Settings(), product).c_str(),
                 "The app's unique name on the phone and in Google Play. Letters, digits and underscores, in two or more parts.\n"
                 "Empty: the Player page's Identifier, or one made from the company and the game's name.");
    const oa::AppSettings app = andr::AppSettingsFrom(b, m, product);
    {   // the package id the APK will really get, when it is not the one typed
        const std::string pidProblem = oa::CheckPackageId(app.packageId);
        if (!pidProblem.empty()) Wrapped(kBad, pidProblem);
        if (m.android.packageId.empty()) Wrapped(ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], "The APK gets " + app.packageId + ".");
    }
    // The number field draws its label after its steppers (Dear ImGui's look), so the column label is drawn here and the field is
    // given a hidden one (OkayUI's composite-row recipe: LabelColumnWidth, AlignTextToFramePadding, Text, SameLine).
    if (s_stacked) Labelled("Version code");
    else {
        const float col = OkayUI::LabelColumnWidth();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Version code");
        ImGui::SameLine(col);
    }
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputInt("##andvercode", &m.android.versionCode)) mch = true;
    m.android.versionCode = std::max(1, std::min(oa::kMaxVersionCode, m.android.versionCode));
    Tip("A whole number that must grow with every release you upload to a store.");
    CheckRow("Version code");
    mch |= Field("Version name##and", m.android.versionName, (std::string(b.version[0] ? b.version : "1.0.0") + " (the project version)").c_str(),
                 "What players see in the store and in the phone's settings. Empty: the Player page's version.");
    mch |= ApiCombo("Lowest Android", m.android.minSdk, "Phones older than this cannot install the game. The engine itself needs API 26 (Android 8.0): a lower value is raised to 26 in the APK.");
    mch |= ApiCombo("Target Android", m.android.targetSdk, "The Android version the game is made for. Google Play asks for a recent one.");
    {
        struct Choice { const char* name; std::uint32_t mask; };
        namespace mo = okay::mobile;
        static const Choice kChoices[] = {{"Follows the phone", mo::kOrientSensor}, {"Portrait", mo::kOrientPortrait}, {"Landscape", mo::kOrientLandscapeLeft},
                                          {"Landscape (both ways)", mo::kOrientLandscape}, {"Portrait (both ways)", mo::kOrientPortrait | mo::kOrientPortraitUpsideDown},
                                          {"Any way at all", mo::kOrientAll}};
        int cur = -1;
        for (int i = 0; i < 6; ++i) if (kChoices[i].mask == (m.orientations & mo::kOrientAll)) cur = i;
        const std::string preview = cur >= 0 ? kChoices[cur].name : mo::OrientationMaskText(m.orientations);
        ImGui::SetNextItemWidth(-1.0f);
        const bool open = ImGui::BeginCombo(Labelled("Orientation"), preview.c_str());
        if (!open) { Tip("How the screen may be held (the project's orientation list, Project Settings > Mobile)."); CheckFits("Orientation", preview.c_str()); }
        if (open) {
            for (int i = 0; i < 6; ++i) if (ImGui::Selectable(kChoices[i].name, i == cur)) { m.orientations = kChoices[i].mask; mch = true; }
            ImGui::EndCombo();
        }
    }
    mch |= PathField("Icon (PNG)##and", m.android.icon, b.icon[0] ? "the Player page's icon" : "none",
                     "A square PNG, at least 512 x 512. Empty: the Player page's icon.");

    Header("Permissions");
    for (int i = 0; i < (int)okay::mobile::Permission::Count; ++i) {   // the runtime permissions the game asks for (the project's list)
        const okay::mobile::Permission pm = (okay::mobile::Permission)i;
        bool on = m.Requests(pm);
        std::string label = okay::mobile::PermissionName(pm);
        if (!label.empty()) label[0] = (char)std::toupper((unsigned char)label[0]);
        if (Tick(label.c_str(), &on)) { m.SetRequest(pm, on); mch = true; }
        std::string tip = "The game asks the player for this while it runs. In the manifest:";
        for (const std::string& n : okay::mobile::AndroidManifestPermissions(pm)) tip += " " + n;
        Tip(tip.c_str());
        CheckRow(label.c_str());
    }
    PermissionBox(b, "VIBRATE", "Lets the game vibrate the phone (granted at install).");
    PermissionBox(b, "INTERNET", "Needed for online play, leaderboards and downloads (granted at install).");
    PermissionBox(b, "ACCESS_NETWORK_STATE", "Lets the game see whether it is on Wi-Fi or mobile data (granted at install).");
    Field("Extra permissions##andperm", b.androidPermissions, "VIBRATE;INTERNET",
          "Install-time permissions the manifest also lists, separated by ';'. Short names (WAKE_LOCK) or full ones (android.permission.WAKE_LOCK).");

    Header("Devices");
    Tick("Phones and tablets", &b.androidArm64);
    Tip("arm64-v8a: nearly every Android phone and tablet made since 2017.");
    CheckRow("arm64-v8a");
    Tick("Emulator on a PC", &b.androidX86_64);
    Tip("x86_64: the Android emulator on a PC. Adds a second copy of the game's library to the APK.");
    CheckRow("x86_64");

    Header("Signing");
    {
        static std::string s_lastKeystore;   // switching to the debug key and back keeps the path typed this session
        int mode = andr::ReleaseSigning(m) ? 1 : 0;
        const int was = mode;
        ImGui::RadioButton("Debug key (for testing)", &mode, 0);
        ImGui::RadioButton("My release key", &mode, 1);
        if (mode != was) {
            mch = true;
            if (mode == 0) { s_lastKeystore = m.android.keystorePath; m.android.keystorePath.clear(); }
            else m.android.keystorePath = s_lastKeystore.empty() ? std::string("upload.jks") : s_lastKeystore;
        }
    }
    if (andr::ReleaseSigning(m)) {
        mch |= PathField("Keystore file##and", m.android.keystorePath, "C:/keys/upload.jks", "Your release keystore (.jks). Keep it safe: Google Play needs the same key for every update.");
        mch |= Field("Key alias##and", m.android.keyAlias, "upload", "The key's name inside the keystore.");
        mch |= PathField("Store password from##and", m.android.keystorePasswordEnv, "OKAY_ANDROID_KEYSTORE_PASSWORD", "The NAME of the environment variable that holds the keystore password.");
        EnvLine(m.android.keystorePasswordEnv.c_str());
        mch |= PathField("Key password from##and", m.android.keyPasswordEnv, "empty: the store password", "The NAME of the environment variable that holds the key password.");
        EnvLine(m.android.keyPasswordEnv.c_str());
    } else {
        PathLine(ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], "Debug keystore: ", oa::DefaultDebugKeystore(home.empty() ? "~" : home), " (made once)");
    }
    if (mch && c.mobileChanged) c.mobileChanged();

    Header("Android tools");
    if (tools.Ready()) PathLine(kGood, "Ready: ", tools.root, "");
    else for (const std::string& m : tools.missing) Wrapped(kWarn, m);
    if (tools.Ready()) Wrapped(ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], "Found through " + tools.from + ".");
    if (!tools.Ready()) {
        ImGui::BeginDisabled(st.running);
        if (ImGui::Button("Get the Android tools")) ImGui::OpenPopup("##andlicence");
        ImGui::EndDisabled();
        Tip("Downloads Google's Android SDK and NDK (about 2.5 GB unpacked) into your home folder, outside every project.\n"
            "Google's licence comes first; nothing is downloaded until you accept it.");
        CheckRow("Get the Android tools");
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
    PathField("Android SDK folder##and", b.androidSdk, "found by itself", "Leave empty to use ANDROID_SDK_ROOT, ANDROID_HOME, or the folder Get the Android tools fills.");

    Header("Build and Run");
    if (tools.Ready()) {
        const char* cur = b.androidDevice[0] ? b.androidDevice : "the one connected";
        ImGui::SetNextItemWidth(-1.0f);
        const bool open = ImGui::BeginCombo(Labelled("Device"), cur);
        if (!open) CheckFits("Device", cur);
        if (open) {
            if (ImGui::Selectable("the one connected", !b.androidDevice[0])) b.androidDevice[0] = 0;
            for (const oa::Device& d : s_devices) {
                const std::string row = d.serial + "  " + (d.model.empty() ? d.state : d.model) + (d.emulator ? " (emulator)" : "");
                if (ImGui::Selectable(row.c_str(), d.serial == b.androidDevice)) std::snprintf(b.androidDevice, sizeof b.androidDevice, "%s", d.serial.c_str());
            }
            ImGui::EndCombo();
        }
        if (ImGui::SmallButton("Find devices")) { s_devices = andr::ListDevices(b); s_devicesListed = true; }
        Tip("Asks adb which phones and emulators are connected.");
        CheckRow("Find devices");
        if (s_devicesListed && s_devices.empty()) Wrapped(kWarn, "No device found. Plug a phone in with USB debugging on, or start an emulator.");
    }
    const std::vector<std::string> problems = andr::SettingsProblems(b, m, product, home, [](const char* n) { return std::getenv(n); },
                                                                     [](const std::string& p) { FILE* f = std::fopen(p.c_str(), "rb"); if (f) std::fclose(f); return f != nullptr; });
    bool haveLib = !andr::EngineSource().empty();
    if (!haveLib) {
        haveLib = !andr::AbisFrom(b).empty();
        for (const auto& l : andr::PrebuiltLibs(andr::EditorDir(), andr::AbisFrom(b))) { FILE* f = std::fopen(l.second.c_str(), "rb"); if (f) std::fclose(f); else haveLib = false; }
    }
    const andr::Buttons btn = andr::DecideButtons(tools, problems, st.running, haveLib);
    {   // the three buttons on one row when they fit, else one under the other (a large UI scale)
        const char* labels[3] = {"Build APK", "Build and Run", "Debug"};
        static float s_btnW[3] = {0, 0, 0};   // the buttons' real widths last frame (an estimate before the first)
        float rowW = 0.0f;
        for (int i = 0; i < 3; ++i)
            rowW += std::max(s_btnW[i], ImGui::CalcTextSize(labels[i]).x + 2.0f * PadX()) + ImGui::GetStyle().ItemSpacing.x;
        const bool oneRow = rowW <= ImGui::GetContentRegionAvail().x;
        ImGui::BeginDisabled(!btn.build);
        for (int i = 0; i < 3; ++i) {
            if (i > 0 && oneRow) ImGui::SameLine();
            const bool pressed = ImGui::Button(labels[i]);
            s_btnW[i] = ImGui::GetItemRectMax().x - ImGui::GetItemRectMin().x;
            if (pressed && c.androidBuild) c.androidBuild(i);
            if (!btn.build && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", btn.why.c_str());
            CheckRow(labels[i]);
        }
        ImGui::EndDisabled();
    }
    if (!btn.build && !btn.why.empty()) Wrapped(ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], btn.why);
    if (!s_startError.empty()) Wrapped(kBad, s_startError);

    if (st.running || st.logcat || !st.log.empty()) {
        Header("Progress");
        if (st.running) {
            ImGui::ProgressBar(st.progress, ImVec2(-1.0f, 0));
            Wrapped(ImGui::GetStyle().Colors[ImGuiCol_Text], st.step);
            if (ImGui::SmallButton("Stop")) andr::Stop();
        } else if (!st.lastError.empty()) {
            Wrapped(kBad, "The last Android job did not finish: " + st.lastError);
        } else if (st.lastOk) {
            if (st.apk.empty()) Wrapped(kGood, "Done.");
            else PathLine(kGood, "Done. APK: ", st.apk, "");
        }
        if (st.logcat && ImGui::SmallButton("Stop the log")) andr::Stop();
        ImGui::BeginChild("##andlog", ImVec2(0, UiPx(180)), ImGuiChildFlags_Borders);
        const size_t from = st.log.size() > 300 ? st.log.size() - 300 : 0;
        for (size_t i = from; i < st.log.size(); ++i) {
            const std::string& l = st.log[i];
            const bool bad = l.rfind("FAILED", 0) == 0 || l.rfind("cannot", 0) == 0;
            ImGui::PushTextWrapPos(0);
            if (bad) ImGui::TextColored(kBad, "%s", l.c_str()); else ImGui::TextUnformatted(l.c_str());
            ImGui::PopTextWrapPos();
        }
        if (st.running || st.logcat) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }
    OkayUI::PopStyleVar();
}

}  // namespace oked
