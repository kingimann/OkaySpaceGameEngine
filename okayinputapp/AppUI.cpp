// OkayInput.exe's window (AppUI.hpp), drawn with OkayUI through Dear ImGui's names (OkayUI's imgui.h, okayui/probe), as the
// launcher's Controllers page it reuses. Our own code.
#include "imgui.h"
#include "AppUI.hpp"
#include "ControllersPageUI.hpp"   // shared/: the device list, the live view and the remapping editor (the launcher's page)
#include "OkayUIAppKit.hpp"        // shared/: the design's colours, a filled bare window
#include <cstdio>
#include <string>

namespace okay::inputapp {

struct UiState {
    okaycontrollers::PageState page;
    int seenSaves = 0;
    char newName[64] = {};
    std::string note;   ///< the last profile action's result
};

UiState* MakeUiState() { return new UiState(); }
void FreeUiState(UiState* st) { delete st; }

namespace {

void Wrapped(const std::string& s, bool dim = false) {
    ImGui::PushTextWrapPos(0.0f);
    if (dim) ImGui::TextDisabled("%s", s.c_str());
    else ImGui::TextUnformatted(s.c_str());
    ImGui::PopTextWrapPos();
}

void DrawOutputHeader(AppModel& m) {
    bool on = m.VirtualOutputOn();
    if (ImGui::Checkbox("Virtual output", &on)) m.SetVirtualOutput(on, on ? "turned on in the window" : "turned off in the window");
    ImGui::SameLine(0, 16);
    if (m.VirtualOutputOn()) ImGui::Text("ON: the profile %s sends keys and mouse to other programs", m.ProfileName().c_str());
    else ImGui::TextDisabled("off: nothing is sent to other programs");
    Wrapped(std::string("Panic hotkey: ") + vout::kPanicName + " turns virtual output off at once and releases every key and "
            "button (it cannot be remapped). Sleep, locking the computer and signing out turn it off too.", true);
    if (!m.OutputIsSystem())
        Wrapped("This build only records what it would send: nothing reaches other programs (only the Windows build sends).", true);
    if (!m.LastMessage().empty()) Wrapped(m.LastMessage());
}

void DrawControllersTab(AppModel& m, UiState& st) {
    st.page.remapPath = m.ProfilePath();
    st.page.remapWhere = m.ProfilePath().empty() ? std::string()
                         : "The profile " + m.ProfileName() + " (" + m.ProfilePath() + "). Save writes it; OkayInput uses it at once.";
    okaycontrollers::DrawControllersPage(st.page, nullptr, nullptr);
    if (st.page.remapSaves != st.seenSaves) {
        st.seenSaves = st.page.remapSaves;
        std::string err;
        st.note = m.ReloadProfile(&err) ? "Saved and loaded." : "Saved, but not loaded: " + err;
    }
    if (m.Devices().empty())
        Wrapped("Plug in a controller (USB or Bluetooth). Its maker, model, connection and battery show here, and its buttons, "
                "sticks and triggers light up as you press them.", true);
}

void DrawProfilesTab(AppModel& m, UiState& st) {
    Wrapped("A profile says what each controller button, stick and trigger sends: keys, mouse buttons or mouse movement "
            "(edit it on the Controllers tab). Keyboard lines can also turn one real key into another.", true);
    ImGui::Dummy(ImVec2(0, 4));
    const std::vector<ProfileEntry>& list = m.Profiles();
    for (int i = 0; i < (int)list.size(); ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(list[(size_t)i].name.c_str(), i == m.ProfileIndex())) {
            std::string err;
            st.note = m.SelectProfile(i, &err) ? "Using " + list[(size_t)i].name + "." : err;
        }
        ImGui::PopID();
    }
    if (list.empty()) ImGui::TextDisabled("No profiles yet.");
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::InputText("##newprofile", st.newName, (int)sizeof st.newName);
    ImGui::SameLine(0, 8);
    if (ImGui::Button("New profile")) {
        std::string err;
        st.note = m.NewProfile(st.newName, &err) ? std::string("Made and chosen.") : err;
        if (st.note == "Made and chosen.") st.newName[0] = '\0';
    }
    ImGui::SameLine(0, 8);
    if (ImGui::Button("Load again")) {
        std::string err;
        m.RescanProfiles();
        st.note = m.ReloadProfile(&err) ? std::string("Loaded from the file again.") : err;
    }
    if (!st.note.empty()) Wrapped(st.note, true);
    if (!m.ProfilePath().empty()) Wrapped("File: " + m.ProfilePath(), true);
    ImGui::Dummy(ImVec2(0, 6));
    Wrapped("Honest limits: Windows marks what we send as injected and every program can see that; games with anti-cheat may "
            "ignore, block or flag it. It does not reach programs running as administrator (we never ask for administrator "
            "rights). Controllers become keys and mouse only: there is no virtual Xbox controller (it needs a signed driver).", true);
}

void DrawSettingsTab(AppModel& m) {
    bool autostart = m.Autostart();
    ImGui::BeginDisabled(!m.AutostartSupported());
    if (ImGui::Checkbox("Start with Windows (in the tray, virtual output off)", &autostart)) {
        std::string err;
        if (!m.SetAutostart(autostart, &err)) Wrapped(err);
    }
    ImGui::EndDisabled();
    Wrapped(m.AutostartSupported()
                ? "Off unless you tick it. It adds the value \"OkayInput\" to your own Run list in the registry (HKEY_CURRENT_USER); "
                  "unticking removes it. Nothing else is changed."
                : "Only on Windows.", true);
    ImGui::Dummy(ImVec2(0, 6));
    Wrapped("Closing the window keeps OkayInput in the notification area (its icon by the clock) when Windows shows the icon; "
            "Quit in the icon's menu ends it. Ending it turns virtual output off and releases everything.", true);
    if (m.VirtualOutputOn())
        Wrapped(m.WatchdogRunning() ? "Safety net: a small watchdog releases every key and button if OkayInput is killed."
                                    : "Safety net: the watchdog is not running (keys are still released on exit and on a crash).", true);
}

void DrawLogTab(AppModel& m) {
    const std::vector<std::string>& lines = m.LogLines();
    const size_t from = lines.size() > 60 ? lines.size() - 60 : 0;
    for (size_t i = from; i < lines.size(); ++i) ImGui::TextDisabled("%s", lines[i].c_str());
}

} // namespace

void DrawApp(AppModel& m, UiState& st, float W, float H) {
    okayuiapp::FollowDesignColours();
    if (okayuiapp::BeginFilled("##okayinput", 0, 0, W, H, okayuiapp::kBack)) {
        ImGui::SetCursorPos(ImVec2(16, 12));
        ImGui::BeginChild("##okayinput_body", W - 32, H - 24, false);
        ImGui::Text("OkayInput");
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled("Profile: %s", m.ProfileName().empty() ? "(none)" : m.ProfileName().c_str());
        ImGui::Dummy(ImVec2(0, 4));
        DrawOutputHeader(m);
        ImGui::Dummy(ImVec2(0, 6));
        if (ImGui::BeginTabBar("##okayinput_tabs")) {
            if (ImGui::BeginTabItem("Controllers")) { DrawControllersTab(m, st); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Profiles")) { DrawProfilesTab(m, st); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Settings")) { DrawSettingsTab(m); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Log")) { DrawLogTab(m); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
    }
    OkayUI::End();
}

} // namespace okay::inputapp
