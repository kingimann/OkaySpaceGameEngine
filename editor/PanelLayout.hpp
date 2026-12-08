#pragma once
// Panel tabs and layouts, and the Audio Mixer, Crash Log and History panels (PanelLayout.cpp). Moved out of main.cpp
// unchanged (docs/engine/modularization_plan.md Part B, move 10).
#include "EditorState.hpp"
#include "EditorTabs.hpp"          // okay::edtabs::SavedLayout
#include "EditorLayoutMath.hpp"    // okay::edlayout::MaximizeState
#include "EditorWidgets.hpp"       // EditorSpacingNow (TabPaddingScope)
#include "imgui.h"
#include <string>
#include <vector>

namespace oked {

// Every dockable panel the tab system knows (menu label, window name, visibility flag, Add Tab group, icon).
struct DockPanelDef { const char* label; const char* window; bool* open; const char* group; int icon; };
const DockPanelDef* DockPanels(int& n);
// The left padding docked tabs get so a panel icon fits before the name, applied around the dock layout calls.
float TabPadX();
struct TabPaddingScope {   // the strip is 40 px tall at 100% (the tabs' vertical padding sets it: OkayUI's dock takes the frame height)
    TabPaddingScope() { ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(TabPadX(), oked::EditorSpacingNow().tabPadding.y)); }
    ~TabPaddingScope() { ImGui::PopStyleVar(); }
    TabPaddingScope(const TabPaddingScope&) = delete;
    TabPaddingScope& operator=(const TabPaddingScope&) = delete;
};
// Layouts: the user's saved ones, Maximize viewport (Shift+Space), the "Save Layout" dialog request, and the panels
// to focus once they exist.
extern std::vector<okay::edtabs::SavedLayout> g_userLayouts;
extern bool g_openSaveLayout;
extern okay::edlayout::MaximizeState g_max;
extern bool g_maxToggle;
extern std::vector<std::string> g_focusQueue;
void LoadUserLayouts();
void SaveCurrentLayoutAs(const std::string& name);
void LeaveMaximizeState();
void ApplyPendingLayoutIni();
// What is kept between runs: the dock layout and which panels are open.
void LoadDockLayout();
void SaveDockLayout(bool now);
void SavePanelStateIfChanged();
void BuildLayoutPreset(int preset, ImGuiID dockId, ImVec2 size);
void DrawLayoutMenuItems();
void InspectAllDevHook(okay::editor::EditorState& ed);
float SideStripWidth();
void DrawSideTabStrip(float height);
// The tab menus, overflow list, side tabs and switcher, drawn once per frame.
void DrawPanelTabsExtras();
// The Audio Mixer, Crash Log and History panels.
void DrawAudioMixer();
void DrawCrashLog();
void DrawHistory(okay::editor::EditorState& ed);

// Which panels are open and the side tabs' group, as okay_settings.txt lines (LoadSettings and SaveSettings in main.cpp).
bool ApplyPanelOpenSetting(const std::string& key, int value);   // "panel_<name> 0|1": which panels are open (after DockPanels)
std::string PanelOpenSettingLines();                           // those lines, for SaveSettings
bool ApplySideAnchorSetting(const std::string& key);            // "sideanchor_<name> 1": the group the side tabs show (after DockPanels)
std::string SideAnchorSettingLine();                            // that line, for SaveSettings
} // namespace oked
