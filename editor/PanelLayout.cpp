// Panel tabs and layouts (PanelLayout.hpp): every dockable panel the tab system knows, tab icons, the built-in and
// saved layouts, what is kept between runs (dock layout, open panels), the Add Tab menu, the tab overflow list, the
// side tab strip and the Ctrl+Tab panel switcher; and three small panels (Audio Mixer, Crash Log, History). Moved
// out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 10): only the includes, the namespace
// lines and the linkage of the names main.cpp still uses differ. The "Save Layout" dialog (DrawLayoutPopups) stays
// in main.cpp for now (an open pull request edits it).
#include "EditorCommon.hpp"
#include "PanelLayout.hpp"
#include "MainShared.hpp"          // the panel visibility flags and layout requests (main.cpp)
#include "ConsolePanel.hpp"        // ConsoleLog
#include "EditorWidgets.hpp"       // AccentCol, EditorSpacingNow
#include "EditorTabs.hpp"          // okay::edtabs: presets, saved layouts, tab lists
#include "EditorLayoutMath.hpp"    // okay::edlayout::MaximizeState
#include "EditorPanelModels.hpp"   // okaypanels
#include "OkayPanels.hpp"          // the Audio Mixer, Crash Log and History panels drawn by OkayUI
#include "ProblemsPanel.hpp"       // RequestEditorShot
#include "AnimatorWindow.hpp"      // the panels' visibility flags (g_show...)
#include "BehaviorTreeWindow.hpp"
#include "DialogueWindow.hpp"
#include "ContentEditors.hpp"
#include "LocalizationWindow.hpp"
#include "NavigationWindow.hpp"
#include "NetSimPanel.hpp"
#include "SceneManagerPanel.hpp"
#include "ScriptEditorAppHost.hpp"
#include "TimelineWindow.hpp"
#include "VisualScriptAppHost.hpp"
#include "WeaponEditor.hpp"
#include "ProjectCreate.hpp"        // okayproj::WriteTextAtomic

namespace oked {

// ---- Panel tabs, layouts and the panel switcher ------------------------------
// Every dockable panel the tab system knows: its menu label, ImGui window name,
// visibility flag (nullptr = always open, like the Scene view), its Add Tab menu
// group and the icon drawn on its tab, in the side tabs and in the panel lists.
enum PanelIcon {
    PI_Generic, PI_Scene, PI_Game, PI_Hierarchy, PI_Inspector, PI_Project, PI_Console,
    PI_Services, PI_Scenes, PI_Save, PI_Variables, PI_History, PI_Stats, PI_Lighting,
    PI_Profiler, PI_Package, PI_Warning, PI_Script, PI_Nodes, PI_Bolt, PI_Animation,
    PI_Animator, PI_Modeling, PI_Sprite, PI_Palette, PI_UI,
};
const DockPanelDef* DockPanels(int& n) {
    static const DockPanelDef k[] = {
        {"Scene",         "Scene",                     nullptr,              "Panels", PI_Scene},
        {"Hierarchy",     "Hierarchy",                 &g_showHierarchy,     "Panels", PI_Hierarchy},
        {"Inspector",     "Inspector",                 &g_showInspector,     "Panels", PI_Inspector},
        {"Project",       "Project",                   &g_showProject,       "Panels", PI_Project},
        {"Console",       "Console###Console",         &g_showConsole,       "Panels", PI_Console},
        {"Problems",      "Problems###Problems",       &g_showProblems,      "Panels", PI_Warning},
        {"Game",          "Game",                      &g_showGame,          "Panels", PI_Game},
        {"Services",      "Services",                  &g_showServices,      "Panels", PI_Services},
        {"Scene Manager", "Scene Manager###Scenes",    &g_showScenes,        "Panels", PI_Scenes},
        {"Net",           "Net###Net",                 &g_showNet,           "Panels", PI_Stats},
        {"Save Manager",  "Save Manager",              &g_showSaveManager,   "Panels", PI_Save},
        {"History",       "History",                   &g_showHistory,       "Panels", PI_History},
        {"Stats",         "Stats",                     &g_showStats,         "Panels", PI_Stats},
        {"Lighting",      "Lighting",                  &g_showSceneSettings, "Panels", PI_Lighting},
        {"Profiler",      "Profiler",                  &g_showProfiler,      "Panels", PI_Profiler},
        {"Asset Manager", "Asset Manager",             &g_showAssetManager,  "Panels", PI_Package},
        {"Crash Log",     "Crash Log",                 &g_showCrashLog,      "Panels", PI_Warning},
        {"Audio Mixer",   "Audio Mixer",               &g_showAudioMixer,    "Panels", PI_Stats},
        {"Input",         "Input",                     &g_showInputDebug,    "Panels", PI_Stats},
        {"Command Line",  "Command Line",              &g_showCommandLine,   "Panels", PI_Console},
        {"Script Editor", "Script Editor",             &g_showScriptEditor,  "Editors & Tools", PI_Script},
        {"Visual Script", "Visual Script",             &g_showVisualScript,  "Editors & Tools", PI_Nodes},
        {"Animation",     "Animation###AnimationDock", &g_showAnimation,     "Editors & Tools", PI_Animation},
        {"Animator",      "Animator",                  &g_showAnimatorGraph, "Editors & Tools", PI_Animator},
        {"Timeline",      "Timeline",                  &g_showTimeline,      "Editors & Tools", PI_Animation},
        {"Navigation",    "Navigation",                &g_showNavigation,    "Editors & Tools", PI_Scene},
        {"Dialogue",      "Dialogue",                  &g_showDialogue,      "Editors & Tools", PI_Nodes},
        {"Behavior Tree", "Behavior Tree###BehaviorTree", &g_showBehaviorTree, "Editors & Tools", PI_Nodes},
        {"Modeling",      "Modeling",                  &g_showModeling,      "Editors & Tools", PI_Modeling},
        {"UV Editor",     "UV Editor",                 &g_showUVEditor,      "Editors & Tools", PI_Modeling},
        {"Sprite Editor", "Sprite Editor",             &g_showSpriteEditor,  "Editors & Tools", PI_Sprite},
        {"UI Theme",      "UI Theme",                  &g_showUIThemer,      "Editors & Tools", PI_Palette},
        {"Items, Loot & Recipes", "Items, Loot & Recipes", &g_showItemDatabase, "Editors & Tools", PI_Package},
        {"Weapons",       "Weapons",                   &g_showWeapons,       "Editors & Tools", PI_Package},
        {"Localization",  "Localization",              &g_showLocalization,  "Editors & Tools", PI_Generic},
        {"Input Actions", "Input Actions",             &g_showInputActions,  "Editors & Tools", PI_Generic},
        {"UI Editor",     "UI",                        &g_showUIEditor,      "Editors & Tools", PI_UI},
    };
    n = (int)(sizeof(k) / sizeof(k[0]));
    return k;
}
static bool PanelOpen(const DockPanelDef& d) { return !d.open || *d.open; }
static const DockPanelDef* PanelDefForWindow(const char* winName) {
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    for (int i = 0; i < n; ++i) if (std::strcmp(defs[i].window, winName) == 0) return &defs[i];
    return nullptr;
}
// What a window is called in tabs and lists: its panel label, else the visible
// part of its ImGui name (before any "###id").
static std::string WindowLabel(const ImGuiWindow* w) {
    if (const DockPanelDef* d = PanelDefForWindow(w->Name)) return d->label;
    const char* name = w->Name;
    return std::string(name, ImGui::FindRenderedTextEnd(name));
}
// An open panel's window, if it was drawn this frame or the last one.
static ImGuiWindow* LivePanelWindow(const DockPanelDef& d) {
    if (!PanelOpen(d)) return nullptr;
    ImGuiWindow* w = ImGui::FindWindowByName(d.window);
    return (w && (w->Active || w->WasActive)) ? w : nullptr;
}

// A small line-art icon for a panel, centred on `c` and `s` pixels across. Drawn
// with the draw list (the UI font has no icon glyphs), so it scales with the UI.
static void DrawPanelIcon(ImDrawList* dl, ImVec2 c, float s, int icon, ImU32 col) {
    const float r = s * 0.5f, t = std::max(1.0f, s * 0.11f);
    auto P = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };   // a -1..1 box
    auto text = [&](const char* txt) {
        ImFont* f = ImGui::GetFont();
        const float fs = s * 0.92f;
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, txt);
        dl->AddText(f, fs, ImVec2(std::floor(c.x - ts.x * 0.5f), std::floor(c.y - ts.y * 0.5f)), col, txt);
    };
    auto cube = [&](bool dots) {
        ImVec2 hex[6] = {P(0, -1), P(0.87f, -0.5f), P(0.87f, 0.5f), P(0, 1), P(-0.87f, 0.5f), P(-0.87f, -0.5f)};
        dl->AddPolyline(hex, 6, col, ImDrawFlags_Closed, t);
        dl->AddLine(P(0, 0), hex[5], col, t); dl->AddLine(P(0, 0), hex[1], col, t); dl->AddLine(P(0, 0), hex[3], col, t);
        if (dots) for (const ImVec2& v : hex) dl->AddCircleFilled(v, t * 1.2f, col);
    };
    switch (icon) {
    case PI_Scene:    cube(false); break;
    case PI_Modeling: cube(true); break;
    case PI_Game:     // a gamepad
        dl->AddRect(P(-1, -0.6f), P(1, 0.6f), col, r * 0.45f, 0, t);
        dl->AddLine(P(-0.68f, 0), P(-0.18f, 0), col, t);
        dl->AddLine(P(-0.43f, -0.25f), P(-0.43f, 0.25f), col, t);
        dl->AddCircleFilled(P(0.32f, -0.1f), t * 0.95f, col);
        dl->AddCircleFilled(P(0.6f, 0.15f), t * 0.95f, col);
        break;
    case PI_Hierarchy:   // a parent row with two indented children
        dl->AddRectFilled(P(-1, -1), P(-0.2f, -0.5f), col, 1.0f);
        dl->AddRectFilled(P(0.05f, -0.22f), P(1, 0.22f), col, 1.0f);
        dl->AddRectFilled(P(0.05f, 0.52f), P(1, 0.96f), col, 1.0f);
        dl->AddLine(P(-0.62f, -0.5f), P(-0.62f, 0.74f), col, t);
        dl->AddLine(P(-0.62f, 0), P(0.05f, 0), col, t);
        dl->AddLine(P(-0.62f, 0.74f), P(0.05f, 0.74f), col, t);
        break;
    case PI_Inspector:   // an "i" in a circle
        dl->AddCircle(c, r * 0.95f, col, 0, t);
        dl->AddCircleFilled(P(0, -0.42f), t * 1.05f, col);
        dl->AddLine(P(0, -0.1f), P(0, 0.52f), col, t * 1.25f);
        break;
    case PI_Project: {   // a folder
        ImVec2 f[6] = {P(-1, -0.72f), P(-0.25f, -0.72f), P(-0.05f, -0.45f), P(1, -0.45f), P(1, 0.8f), P(-1, 0.8f)};
        dl->AddPolyline(f, 6, col, ImDrawFlags_Closed, t);
        break;
    }
    case PI_Console:     // a prompt
        dl->AddRect(P(-1, -0.82f), P(1, 0.82f), col, r * 0.18f, 0, t);
        dl->AddLine(P(-0.6f, -0.35f), P(-0.2f, 0), col, t);
        dl->AddLine(P(-0.2f, 0), P(-0.6f, 0.35f), col, t);
        dl->AddLine(P(0.05f, 0.38f), P(0.6f, 0.38f), col, t);
        break;
    case PI_Services:    // a cloud
        dl->AddCircleFilled(P(-0.42f, 0.18f), r * 0.42f, col);
        dl->AddCircleFilled(P(0.12f, -0.12f), r * 0.55f, col);
        dl->AddCircleFilled(P(0.6f, 0.26f), r * 0.36f, col);
        dl->AddRectFilled(P(-0.42f, 0.2f), P(0.6f, 0.6f), col);
        break;
    case PI_Scenes: {    // stacked layers
        ImVec2 top[4] = {P(0, -0.95f), P(1, -0.42f), P(0, 0.1f), P(-1, -0.42f)};
        dl->AddPolyline(top, 4, col, ImDrawFlags_Closed, t);
        ImVec2 low[3] = {P(-1, 0.05f), P(0, 0.58f), P(1, 0.05f)};
        dl->AddPolyline(low, 3, col, 0, t);
        ImVec2 low2[3] = {P(-1, 0.45f), P(0, 0.98f), P(1, 0.45f)};
        dl->AddPolyline(low2, 3, col, 0, t);
        break;
    }
    case PI_Save:        // a floppy disk
        dl->AddRect(P(-0.9f, -0.9f), P(0.9f, 0.9f), col, r * 0.15f, 0, t);
        dl->AddRectFilled(P(-0.45f, -0.9f), P(0.35f, -0.3f), col);
        dl->AddRect(P(-0.5f, 0.2f), P(0.5f, 0.9f), col, 0.0f, 0, t);
        break;
    case PI_Variables:   text("{x}"); break;
    case PI_Script:      text("</>"); break;
    case PI_History:     // a clock
        dl->AddCircle(c, r * 0.95f, col, 0, t);
        dl->AddLine(c, P(0, -0.58f), col, t);
        dl->AddLine(c, P(0.42f, 0.2f), col, t);
        break;
    case PI_Stats:       // a bar chart
        dl->AddRectFilled(P(-0.9f, 0.15f), P(-0.4f, 0.9f), col, 1.0f);
        dl->AddRectFilled(P(-0.25f, -0.6f), P(0.25f, 0.9f), col, 1.0f);
        dl->AddRectFilled(P(0.4f, -0.15f), P(0.9f, 0.9f), col, 1.0f);
        break;
    case PI_Lighting:    // a sun
        dl->AddCircleFilled(c, r * 0.4f, col);
        for (int i = 0; i < 8; ++i) {
            const float a = i * 0.785398f;
            dl->AddLine(P(std::cos(a) * 0.62f, std::sin(a) * 0.62f), P(std::cos(a) * 0.98f, std::sin(a) * 0.98f), col, t);
        }
        break;
    case PI_Profiler: {  // a timing graph
        ImVec2 g[5] = {P(-1, 0.45f), P(-0.5f, -0.05f), P(-0.1f, 0.3f), P(0.35f, -0.65f), P(1, -0.2f)};
        dl->AddPolyline(g, 5, col, 0, t);
        dl->AddLine(P(-1, 0.9f), P(1, 0.9f), col, t);
        break;
    }
    case PI_Package: {   // a box
        dl->AddRect(P(-0.85f, -0.4f), P(0.85f, 0.9f), col, 1.0f, 0, t);
        ImVec2 lid[4] = {P(-0.85f, -0.4f), P(-0.5f, -0.95f), P(0.5f, -0.95f), P(0.85f, -0.4f)};
        dl->AddPolyline(lid, 4, col, 0, t);
        dl->AddLine(P(0, -0.4f), P(0, 0.2f), col, t);
        break;
    }
    case PI_Warning:     // a warning triangle
        dl->AddTriangle(P(0, -0.95f), P(1, 0.85f), P(-1, 0.85f), col, t);
        dl->AddLine(P(0, -0.3f), P(0, 0.25f), col, t);
        dl->AddCircleFilled(P(0, 0.55f), t * 0.9f, col);
        break;
    case PI_Nodes:       // two nodes and a wire
        dl->AddRectFilled(P(-1, -0.9f), P(-0.3f, -0.3f), col, 1.0f);
        dl->AddRectFilled(P(0.3f, 0.3f), P(1, 0.9f), col, 1.0f);
        dl->AddBezierCubic(P(-0.3f, -0.6f), P(0.4f, -0.6f), P(-0.4f, 0.6f), P(0.3f, 0.6f), col, t);
        break;
    case PI_Bolt: {      // a lightning bolt
        ImVec2 b[6] = {P(0.3f, -1), P(-0.6f, 0.15f), P(0, 0.15f), P(-0.3f, 1), P(0.6f, -0.2f), P(0, -0.2f)};
        dl->AddPolyline(b, 6, col, ImDrawFlags_Closed, t);
        break;
    }
    case PI_Animation: { // a timeline with keyframes
        dl->AddLine(P(-1, 0), P(1, 0), col, t);
        const float k = 0.42f;
        ImVec2 a[4] = {P(-0.45f, -k), P(-0.45f + k, 0), P(-0.45f, k), P(-0.45f - k, 0)};
        dl->AddConvexPolyFilled(a, 4, col);
        ImVec2 b[4] = {P(0.5f, -k), P(0.5f + k, 0), P(0.5f, k), P(0.5f - k, 0)};
        dl->AddPolyline(b, 4, col, ImDrawFlags_Closed, t);
        break;
    }
    case PI_Animator:    // two states and a transition
        dl->AddCircle(P(-0.55f, -0.42f), r * 0.38f, col, 0, t);
        dl->AddCircle(P(0.55f, 0.42f), r * 0.38f, col, 0, t);
        dl->AddLine(P(-0.27f, -0.2f), P(0.27f, 0.2f), col, t);
        break;
    case PI_Sprite:      // a pixel checker
        dl->AddRect(P(-0.9f, -0.9f), P(0.9f, 0.9f), col, 0.0f, 0, t);
        dl->AddRectFilled(P(-0.9f, -0.9f), P(0, 0), col);
        dl->AddRectFilled(P(0, 0), P(0.9f, 0.9f), col);
        break;
    case PI_Palette:     // a palette
        dl->AddCircle(c, r * 0.95f, col, 0, t);
        dl->AddCircleFilled(P(-0.42f, -0.2f), t * 1.15f, col);
        dl->AddCircleFilled(P(0.05f, -0.5f), t * 1.15f, col);
        dl->AddCircleFilled(P(0.48f, -0.12f), t * 1.15f, col);
        dl->AddCircleFilled(P(0.1f, 0.42f), t * 1.6f, col);
        break;
    case PI_UI:          // a screen with a button
        dl->AddRect(P(-1, -0.8f), P(1, 0.8f), col, r * 0.15f, 0, t);
        dl->AddLine(P(-0.55f, -0.32f), P(0.55f, -0.32f), col, t);
        dl->AddRectFilled(P(-0.5f, 0.08f), P(0.5f, 0.46f), col, 1.0f);
        break;
    default:
        dl->AddRect(P(-0.85f, -0.85f), P(0.85f, 0.85f), col, r * 0.25f, 0, t);
        break;
    }
}

// Docked tabs get extra left padding so a panel icon fits before the name. ImGui
// lays dock tab bars out inside NewFrame() (floating groups) and DockSpace() (the
// main window), so the wider FramePadding.x is applied around just those two calls:
// every other widget keeps the normal padding.
static float g_tabIconPx = 0.0f;     // icon size on panel tabs (from the font, updated each frame)
static float TabIconPx()    { return g_tabIconPx > 0.0f ? g_tabIconPx : std::round(12.0f * g_uiScaleAll); }
static float TabIconInset() { return oked::EditorSpacingNow().tabIconInset; }   // UI round 5: room before the icon and after it
float TabPadX()      { return TabIconInset() + TabIconPx() + oked::EditorSpacingNow().tabIconGap; }

// Work on a dock host's draw list after the frame's docking pass: the host keeps
// its background / foreground channels split until render, and tabs are drawn in
// the foreground one, so anything drawn over them must go there too.
struct HostFgChannel {
    ImDrawList* dl; int prev;
    explicit HostFgChannel(ImDrawList* d) : dl(d), prev(d->_Splitter._Current) { if (dl->_Splitter._Count >= 2) dl->ChannelsSetCurrent(1); }
    ~HostFgChannel() { if (dl->_Splitter._Count >= 2) dl->ChannelsSetCurrent(prev); }
    HostFgChannel(const HostFgChannel&) = delete;
    HostFgChannel& operator=(const HostFgChannel&) = delete;
};

// The dock group shown as vertical side tabs (0 = none). Its tab bar is hidden
// (ImGuiDockNodeFlags_NoTabBar via each window's class, which isn't written to
// imgui.ini) and ImGui then always shows the group's FIRST window - so switching
// panels there means moving the chosen window to the front.
static ImGuiID g_sideTabsNode = 0;
static std::string g_sideAnchor;     // window whose group is shown (kept in okay_settings.txt as "sideanchor_<panel> 1"; empty = Hierarchy / Inspector)
static void MoveWindowToFront(ImGuiDockNode* node, ImGuiWindow* w) {
    const int i = node->Windows.find_index(w);
    if (i > 0) { node->Windows.erase(node->Windows.Data + i); node->Windows.push_front(w); }
}
// Bring a panel forward: select its tab (or side tab) and give it focus.
static void FocusPanelWindow(ImGuiWindow* w) {
    if (!w) return;
    if (ImGuiDockNode* node = w->DockNode; node && node->IsNoTabBar()) MoveWindowToFront(node, w);
    ImGui::SetWindowFocus(w->Name);
}
// Panels to focus once they exist (a tab just added, a layout just built).
std::vector<std::string> g_focusQueue;
static int g_focusQueueFrame = 0;   // wait until this frame: tabs docked by a new layout keep
                                    // auto-selecting themselves for a frame or two as they appear
static void PumpFocusQueue() {
    if (ImGui::GetFrameCount() < g_focusQueueFrame) return;
    for (std::size_t i = 0; i < g_focusQueue.size();) {
        ImGuiWindow* fw = ImGui::FindWindowByName(g_focusQueue[i].c_str());
        const DockPanelDef* d = PanelDefForWindow(g_focusQueue[i].c_str());
        if (fw && fw->WasActive) FocusPanelWindow(fw);
        else if (!d || PanelOpen(*d)) { ++i; continue; }   // not drawn yet: wait (a closed panel is dropped)
        g_focusQueue.erase(g_focusQueue.begin() + (std::ptrdiff_t)i);
    }
}

// ---- Layouts: built-in presets + the user's saved ones -------------------------
std::vector<okay::edtabs::SavedLayout> g_userLayouts;
bool g_openSaveLayout = false;      // open the "Save Layout" dialog next frame
okay::edlayout::MaximizeState g_max;   // Shift+Space: the Scene fills the editor; this holds the layout to come back to
bool g_maxToggle = false;              // toggle it next frame (menu item, Restore button, Shift+Space)
void LoadUserLayouts() {
    std::ifstream f(EditorFile("okay_layouts.txt"), std::ios::binary);
    if (!f) return;
    std::stringstream ss; ss << f.rdbuf();
    g_userLayouts = okay::edtabs::ParseLayouts(ss.str());
}
static void SaveUserLayouts() {
    std::string why;
    if (!okayproj::WriteTextAtomic(EditorFile("okay_layouts.txt"), okay::edtabs::SerializeLayouts(g_userLayouts), &why))
        ConsoleLog("Couldn't write okay_layouts.txt: " + why, 2);
}
void SaveCurrentLayoutAs(const std::string& name) {
    okay::edtabs::SavedLayout l;
    l.name = okay::edtabs::CleanLayoutName(name);
    size_t sz = 0;
    const char* ini = ImGui::SaveIniSettingsToMemory(&sz);
    l.ini.assign(ini ? ini : "", ini ? sz : 0);
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    for (int i = 0; i < n; ++i) if (defs[i].open && *defs[i].open) l.open.push_back(defs[i].label);
    const bool replaced = okay::edtabs::UpsertLayout(g_userLayouts, l);
    SaveUserLayouts();
    g_layoutName = l.name;
    ConsoleLog((replaced ? "Updated layout \"" : "Saved layout \"") + l.name + "\"");
}
void LeaveMaximizeState() {   // another layout was picked: forget the maximized one without restoring it
    if (!g_max.on) return;
    g_max = okay::edlayout::MaximizeState{};
}
static void ApplyUserLayout(const okay::edtabs::SavedLayout& l) {
    LeaveMaximizeState();
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    for (int i = 0; i < n; ++i)
        if (defs[i].open) *defs[i].open = std::find(l.open.begin(), l.open.end(), defs[i].label) != l.open.end();
    if (l.ini.empty()) g_layoutRequest = (int)okay::edtabs::Preset::Default;   // nothing stored: rebuild instead
    else g_layoutPendingIni = l.ini;
    g_layoutName = l.name;
    ConsoleLog("Layout: " + l.name);
    SaveSettings();
}
// A saved layout is ImGui ini text. Docking rebuilds its nodes from it, so it's
// loaded between frames (just before NewFrame), never in the middle of one.
void ApplyPendingLayoutIni() {
    if (g_layoutPendingIni.empty()) return;
    ImGui::LoadIniSettingsFromMemory(g_layoutPendingIni.c_str(), g_layoutPendingIni.size());
    g_layoutPendingIni.clear();
}

// ---- What is kept between runs: the dock layout and which panels are open ------------------------
// The dock arrangement is the ImGui ini text, written by us (io.IniFilename is nullptr) to imgui.ini in the
// editor's per-user folder (EditorFile): every couple of seconds when it changed, and on exit. Written whole or
// not at all (WriteTextAtomic), so a crash or a forced close keeps the last good copy. Which panels are open is
// kept in okay_settings.txt ("panel_<name> 0|1", okay::edtabs::PanelSettingKey) and saved as soon as one opens
// or closes. While the Scene is maximized (Shift+Space) both are the arrangement from before it.
static const char* kDockIniFile = "imgui.ini";
static std::string g_dockIniSaved;      // the text last written (or read): nothing is written while it is the same
static std::string g_panelOpenSaved;    // PanelOpenSettingLines() as last written by SaveSettings
bool ApplyPanelOpenSetting(const std::string& key, int value) {
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    std::vector<std::string> labels;
    for (int i = 0; i < n; ++i) labels.push_back(defs[i].label);
    int idx = -1;
    if (!okay::edtabs::ReadPanelOpenLine(key, labels, idx)) return false;
    if (defs[idx].open) *defs[idx].open = value != 0;
    return true;
}
// The side tabs' group, kept across a restart by the panel that chose it (okay::edtabs::SideAnchorLine); it was session only.
bool ApplySideAnchorSetting(const std::string& key) {
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    std::vector<std::string> labels;
    for (int i = 0; i < n; ++i) labels.push_back(defs[i].label);
    int idx = -1;
    if (!okay::edtabs::ReadSideAnchorLine(key, labels, idx)) return false;
    if (idx >= 0) g_sideAnchor = defs[idx].window;
    return true;
}
std::string SideAnchorSettingLine() {
    const DockPanelDef* d = g_sideAnchor.empty() ? nullptr : PanelDefForWindow(g_sideAnchor.c_str());
    return d ? okay::edtabs::SideAnchorLine(d->label) : std::string();
}
std::string PanelOpenSettingLines() {
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    std::vector<std::pair<std::string, bool>> panels;
    for (int i = 0; i < n; ++i) {
        if (!defs[i].open) continue;   // always open (the Scene view)
        const bool open = g_max.on ? std::find(g_max.open.begin(), g_max.open.end(), defs[i].label) != g_max.open.end() : *defs[i].open;
        panels.push_back({defs[i].label, open});
    }
    std::string lines = okay::edtabs::WritePanelOpenLines(panels);
    g_panelOpenSaved = lines;
    return lines;
}
// Read the dock layout once, after the ImGui context exists and before the first NewFrame.
void LoadDockLayout() {
    std::ifstream f(EditorFile(kDockIniFile), std::ios::binary);
    if (!f) return;
    std::stringstream ss; ss << f.rdbuf();
    g_dockIniSaved = ss.str();
    if (!g_dockIniSaved.empty()) ImGui::LoadIniSettingsFromMemory(g_dockIniSaved.c_str(), g_dockIniSaved.size());
}
// `now`: write at once (exit); otherwise at most every 2 seconds. Call outside a frame (after Render).
void SaveDockLayout(bool now) {
    static std::uint64_t last = 0;
    const std::uint64_t t = okay::platform::TicksMs();
    if (!now && t - last < 2000) return;
    last = t;
    std::string text;
    if (g_max.on) text = g_max.layoutIni;
    else { size_t sz = 0; const char* ini = ImGui::SaveIniSettingsToMemory(&sz); text.assign(ini ? ini : "", ini ? sz : 0); }
    if (text.empty() || text == g_dockIniSaved) return;
    std::string why;
    if (okayproj::WriteTextAtomic(EditorFile(kDockIniFile), text, &why)) { g_dockIniSaved = text; return; }
    static bool told = false;   // once per session, not every 2 seconds
    if (!told) { told = true; ConsoleLog("Couldn't save the panel layout (" + EditorFile(kDockIniFile) + "): " + why, 2); }
}
// Once a frame: a panel opened or closed since the last save writes okay_settings.txt (checked every half second).
void SavePanelStateIfChanged() {
    static std::uint64_t last = 0;
    const std::uint64_t t = okay::platform::TicksMs();
    if (t - last < 500) return;
    last = t;
    const std::string before = g_panelOpenSaved;
    if (PanelOpenSettingLines() != before) SaveSettings();
}

// Build a built-in layout preset with DockBuilder. Each one opens the panels it
// arranges; any other panel that's open goes in as a tab of the preset's "spare"
// group, so nothing is left floating.
void BuildLayoutPreset(int preset, ImGuiID dockId, ImVec2 size) {
    using okay::edtabs::Preset;
    ImGui::DockBuilderRemoveNode(dockId);
    ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockId, size);
    ImGuiID center = dockId, spare = dockId;
    auto split = [](ImGuiID& from, ImGuiDir dir, float ratio) {
        return ImGui::DockBuilderSplitNode(from, dir, ratio, nullptr, &from);
    };
    std::vector<const char*> placed;
    auto dock = [&](const char* window, ImGuiID node) { ImGui::DockBuilderDockWindow(window, node); placed.push_back(window); };
    switch ((Preset)preset) {
    case Preset::Tall: {   // Scene over Game; tall Hierarchy / Project columns, Inspector at the edge
        ImGuiID right = split(center, ImGuiDir_Right, 0.44f);
        ImGuiID insp  = split(right, ImGuiDir_Right, 0.55f);
        ImGuiID proj  = split(right, ImGuiDir_Down, 0.50f);
        ImGuiID game  = split(center, ImGuiDir_Down, 0.45f);
        dock("Scene", center); dock("Game", game);
        dock("Hierarchy", right);
        dock("Project", proj); dock("Console###Console", proj); dock("Problems###Problems", proj);
        dock("Inspector", insp); dock("Lighting", insp);
        spare = proj;
        break;
    }
    case Preset::Wide: {   // a wide Scene; Hierarchy | Project | Console underneath
        ImGuiID right = split(center, ImGuiDir_Right, 0.22f);
        ImGuiID down  = split(center, ImGuiDir_Down, 0.32f);
        ImGuiID dProj = split(down, ImGuiDir_Right, 0.70f);
        ImGuiID dCon  = split(dProj, ImGuiDir_Right, 0.50f);
        dock("Scene", center); dock("Game", center);
        dock("Inspector", right); dock("Lighting", right);
        dock("Hierarchy", down); dock("Project", dProj); dock("Console###Console", dCon); dock("Problems###Problems", dCon);
        spare = dCon;
        break;
    }
    case Preset::TwoByThree: {   // [Scene / Game] [Hierarchy] [Project] [Inspector]
        ImGuiID insp = split(center, ImGuiDir_Right, 0.22f);
        ImGuiID proj = split(center, ImGuiDir_Right, 0.26f);
        ImGuiID hier = split(center, ImGuiDir_Right, 0.30f);
        ImGuiID game = split(center, ImGuiDir_Down, 0.50f);
        dock("Scene", center); dock("Game", game);
        dock("Hierarchy", hier);
        dock("Project", proj); dock("Console###Console", proj); dock("Problems###Problems", proj);
        dock("Inspector", insp);
        spare = proj;
        break;
    }
    case Preset::Scripting: {   // a big Script Editor in the middle
        ImGuiID left  = split(center, ImGuiDir_Left, 0.18f);
        ImGuiID right = split(center, ImGuiDir_Right, 0.24f);
        ImGuiID down  = split(center, ImGuiDir_Down, 0.24f);
        ImGuiID leftD = split(left, ImGuiDir_Down, 0.55f);
        dock("Hierarchy", left); dock("Project", leftD);
        dock("Scene", center); dock("Game", center); dock("Script Editor", center);
        dock("Console###Console", down); dock("Problems###Problems", down);
        dock("Inspector", right);
        spare = down;
        g_focusQueue.push_back("Script Editor");
        break;
    }
    case Preset::Animation: {   // Scene on top, a wide timeline + the Animator underneath
        ImGuiID left  = split(center, ImGuiDir_Left, 0.18f);
        ImGuiID right = split(center, ImGuiDir_Right, 0.24f);
        ImGuiID down  = split(center, ImGuiDir_Down, 0.40f);
        ImGuiID downR = split(down, ImGuiDir_Right, 0.36f);
        dock("Hierarchy", left); dock("Inspector", right);
        dock("Scene", center); dock("Game", center);
        dock("Animation###AnimationDock", down); dock("Project", down); dock("Console###Console", down); dock("Problems###Problems", down);
        dock("Animator", downR);
        spare = downR;   // extras go beside the Animator, keeping the timeline's group short
        g_focusQueue.push_back("Animation###AnimationDock");
        g_focusQueue.push_back("Animator");
        break;
    }
    default: {   // Default: the original layout
        ImGuiID left  = split(center, ImGuiDir_Left, 0.20f);
        ImGuiID right = split(center, ImGuiDir_Right, 0.42f);
        // the bottom row keeps room for a few Console lines at 125% and 150% (it had none at 1280 x 800)
        ImGuiID down  = split(center, ImGuiDir_Down, std::getenv("OKAY_UI_DIAG") ? 0.36f : okay::edlayout::DefaultBottomRatio(size.y, ImGui::GetFrameHeight()));
        g_sceneDockId = center;
        dock("Hierarchy", left);
        dock("Inspector", right);
        dock("Console###Console", down);
        dock("Problems###Problems", down);
        dock("Project", down);
        dock("Services", down);   // Services, Stats and Lighting start closed; opening one docks it here
        dock("Script Editor", down);
        dock("Animation###AnimationDock", down);
        dock("Asset Manager", down);
        dock("Stats", right);
        dock("Lighting", right);
        dock("Scene", center);
        dock("Game", center);   // tab alongside Scene
        spare = down;
        break;
    }
    }
    // Open the panels the preset arranges (Default leaves the optional extras as
    // they were - the old Reset Layout reopens the core ones itself), then tab any
    // other open panel into the spare group.
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    for (int i = 0; i < n; ++i) {
        const DockPanelDef& d = defs[i];
        const bool inPreset = std::find_if(placed.begin(), placed.end(),
                                           [&](const char* p) { return std::strcmp(p, d.window) == 0; }) != placed.end();
        if (inPreset) {
            if (d.open && preset != (int)Preset::Default) *d.open = true;
        } else if (d.open && *d.open) {
            ImGui::DockBuilderDockWindow(d.window, spare);
        }
    }
    ImGui::DockBuilderFinish(dockId);
    g_layoutName = okay::edtabs::PresetName(preset);
    g_focusQueueFrame = ImGui::GetFrameCount() + 3;
    if (g_layoutSettled) SaveSettings();   // the Layout dropdown's name survives a restart
}

// The Layout menu: presets, saved layouts, save / delete, side tabs. Shared by
// View > Layout, the Layout dropdown at the top right and the tab right-click menu.
void DrawLayoutMenuItems() {
    using namespace okay::edtabs;
    ImGui::TextDisabled("Built-in");
    for (int i = 0; i < kPresetCount; ++i) {
        if (ImGui::MenuItem(PresetName(i), nullptr, g_layoutName == PresetName(i))) g_layoutRequest = i;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", PresetHint(i));
    }
    if (!g_userLayouts.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Saved");
        for (std::size_t i = 0; i < g_userLayouts.size(); ++i) {
            ImGui::PushID((int)i);
            if (ImGui::MenuItem(g_userLayouts[i].name.c_str(), nullptr, g_layoutName == g_userLayouts[i].name))
                ApplyUserLayout(g_userLayouts[i]);
            ImGui::PopID();
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Save Layout...")) g_openSaveLayout = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Save how the panels are arranged now under a name, to switch back to it later.");
    if (ImGui::BeginMenu("Delete Layout", !g_userLayouts.empty())) {
        for (std::size_t i = 0; i < g_userLayouts.size(); ++i) {
            ImGui::PushID((int)i);
            if (ImGui::MenuItem(g_userLayouts[i].name.c_str())) {
                ConsoleLog("Deleted layout \"" + g_userLayouts[i].name + "\"");
                if (g_layoutName == g_userLayouts[i].name) g_layoutName.clear();
                g_userLayouts.erase(g_userLayouts.begin() + (std::ptrdiff_t)i);
                SaveUserLayouts();
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        ImGui::EndMenu();
    } else if (g_userLayouts.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("No saved layouts yet: use Save Layout... first.");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Maximize Viewport", "Shift+Space", g_max.on)) g_maxToggle = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Scene fills the editor; press again to bring the other panels back.");
    if (ImGui::BeginMenu("Side Tabs")) {
        static const char* kSide[3] = {"Off", "Left Edge", "Right Edge"};
        for (int i = 0; i < 3; ++i)
            if (ImGui::MenuItem(kSide[i], nullptr, g_sideTabs == i)) { g_sideTabs = i; g_sideAnchor.clear(); SaveSettings(); }
        ImGui::Separator();
        ImGui::TextDisabled("Lists one panel group's tabs down the edge of the");
        ImGui::TextDisabled("window (like VS Code's activity bar) instead of a tab");
        ImGui::TextDisabled("strip: the Hierarchy's group on the left, the");
        ImGui::TextDisabled("Inspector's on the right. Right-click any tab >");
        ImGui::TextDisabled("Show Group as Side Tabs to pick another group.");
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Reset Layout")) g_resetLayout = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to the Default layout with the core panels reopened.");
}

// One row of a panel list (the tab overflow list, the Ctrl+Tab switcher): icon,
// label and an optional right-aligned hint. Returns true when clicked.
static bool PanelListRow(const char* label, int icon, bool selected, const char* hint = nullptr) {
    ImGui::PushID(label);
    const float ic = TabIconPx();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = std::max(ImGui::GetContentRegionAvail().x, 250.0f * g_uiScaleAll);
    const bool hit = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_None, ImVec2(w, 0));
    const float h = ImGui::GetItemRectSize().y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawPanelIcon(dl, ImVec2(p.x + 2.0f + ic * 0.5f, p.y + h * 0.5f), ic, icon,
                  ImGui::GetColorU32(selected ? AccentCol(1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)));
    const float ty = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
    dl->AddText(ImVec2(p.x + ic + 10.0f * g_uiScaleAll, ty), ImGui::GetColorU32(ImGuiCol_Text), label);
    if (hint && *hint) {
        const float hw = ImGui::CalcTextSize(hint).x;
        dl->AddText(ImVec2(p.x + w - hw - 4.0f, ty), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
    }
    ImGui::PopID();
    return hit;
}

// Right-click a panel's tab: add another panel as a tab in the same
// spot, close this one or the others beside it, float it, or switch layouts. Runs once
// per frame after every panel has been drawn, so it covers all docked windows without
// each panel wiring its own menu.
static ImGuiID g_tabMenuRequest = 0;   // a window whose menu to open (right-click on a side tab)
static void DrawPanelTabMenu() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    static ImGuiID s_tabWin = 0;            // window whose tab was right-clicked
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    PumpFocusQueue();
    if (g_tabMenuRequest) {
        s_tabWin = g_tabMenuRequest; g_tabMenuRequest = 0;
        ImGui::OpenPopup("##paneltabmenu");
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && g.HoveredWindow && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        for (ImGuiWindow* w : g.Windows) {
            ImGuiDockNode* node = w->DockNode;
            if (!node || !node->IsVisible || !node->TabBar || node->IsHiddenTabBar() || node->IsNoTabBar()) continue;
            if (g.HoveredWindow != node->HostWindow) continue;
            if (!ImGui::IsMouseHoveringRect(w->DC.DockTabItemRect.Min, w->DC.DockTabItemRect.Max, false)) continue;
            s_tabWin = w->ID;
            ImGui::OpenPopup("##paneltabmenu");
            // Under the tab strip, at the pointer's x: the menu no longer covers the tab just clicked and its neighbours (owner's
            // report 2026-12-10: it opened at the pointer, its "Hierarchy" header on the tab strip). Kept inside the display by OkayUI.
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetMousePos().x, w->DC.DockTabItemRect.Max.y + 2.0f), ImGuiCond_Appearing);
            break;
        }
    }
    if (!ImGui::BeginPopup("##paneltabmenu")) return;
    ImGuiWindow* w = ImGui::FindWindowByID(s_tabWin);
    if (!w || !w->DockNode) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    const DockPanelDef* self = PanelDefForWindow(w->Name);
    ImGui::TextDisabled("%s", WindowLabel(w).c_str());
    ImGui::Separator();
    const ImGuiID nodeId = w->DockNode->ID;
    auto dockedHere = [&](const DockPanelDef& d) {
        ImGuiWindow* dw = ImGui::FindWindowByName(d.window);
        return PanelOpen(d) && dw && dw->DockNode && dw->DockNode->ID == nodeId;
    };
    auto addTab = [&](const DockPanelDef& d) {
        if (dockedHere(d)) {   // already a tab here: just bring it forward
            FocusPanelWindow(ImGui::FindWindowByName(d.window));
            return;
        }
        ImGui::DockBuilderDockWindow(d.window, nodeId);
        if (d.open) *d.open = true;
        g_focusQueue.push_back(d.window);
    };
    if (ImGui::BeginMenu("Add Tab")) {
        // One small submenu per group (Scene, Assets, Animation, ...) instead of one long flat list.
        auto drawItem = [&](const DockPanelDef& d) {
            const bool here = dockedHere(d);
            if (ImGui::MenuItem(d.label, here ? "here" : (PanelOpen(d) ? "open" : nullptr))) addTab(d);
            if (ImGui::IsItemHovered() && PanelOpen(d) && !here)
                ImGui::SetTooltip("Already open elsewhere: moves it into this tab group.");
        };
        // Small named categories (the two big groups were still ~18 items each).
        auto category = [](const DockPanelDef& d) -> const char* {
            static const struct { const char* cat; const char* labels; } k[] = {
                {"Main",              "|Scene|Hierarchy|Inspector|Project|Console|Game|"},
                {"Scripting",         "|Script Editor|Visual Script|Custom Actions|Variables|"},
                {"Animation",         "|Animation|Animator|Timeline|"},
                {"World & Gameplay",  "|Navigation|Dialogue|Behavior Tree|Items, Loot & Recipes|Weapons|Localization|Scene Manager|Lighting|Audio Mixer|"},
                {"Modeling & UI",     "|Modeling|UV Editor|Sprite Editor|UI Editor|UI Theme|"},
                {"Debug & Data",      "|Problems|History|Stats|Profiler|Crash Log|Net|Save Manager|Services|Asset Manager|"},
            };
            const std::string key = std::string("|") + d.label + "|";
            for (const auto& e : k) if (std::strstr(e.labels, key.c_str())) return e.cat;
            return "More";
        };
        std::vector<const char*> cats;
        for (int i = 0; i < n; ++i) {
            if (&defs[i] == self) continue;
            const char* c = category(defs[i]);
            bool seen = false;
            for (const char* c2 : cats) if (std::strcmp(c2, c) == 0) { seen = true; break; }
            if (!seen) cats.push_back(c);
        }
        for (const char* cat : cats) {
            if (ImGui::BeginMenu(cat)) {
                for (int i = 0; i < n; ++i)
                    if (&defs[i] != self && std::strcmp(category(defs[i]), cat) == 0) drawItem(defs[i]);
                ImGui::EndMenu();
            }
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Close Tab", "Middle-click", false, self != nullptr && self->open != nullptr)) *self->open = false;
    {
        int others = 0;
        for (int i = 0; i < n; ++i)
            if (&defs[i] != self && defs[i].open && dockedHere(defs[i])) ++others;
        if (ImGui::MenuItem("Close Other Tabs", nullptr, false, others > 0))
            for (int i = 0; i < n; ++i)
                if (&defs[i] != self && defs[i].open && dockedHere(defs[i])) *defs[i].open = false;
        if (ImGui::MenuItem("Close All Tabs in Group", nullptr, false, others > 0 || (self && self->open)))
            for (int i = 0; i < n; ++i)
                if (defs[i].open && (&defs[i] == self || dockedHere(defs[i]))) *defs[i].open = false;
    }
    if (ImGui::MenuItem("Float (undock)")) ImGui::DockContextQueueUndockWindow(&g, w);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Make this panel its own window. Drag it by its title bar to move it, to the edge of another\npanel to dock it again, or outside the editor to put it on another screen.");
    {   // Collapse: shrink a docked group to its tab strip so it stops taking room; Expand brings its size back.
        ImGuiDockNode* node = w->DockNode;
        ImGuiDockNode* par = node->ParentNode;
        if (par && !node->IsCentralNode()) {
            static std::map<ImGuiID, float> s_beforeCollapse;   // node -> its size along the split before it was collapsed
            const int ax = (int)par->SplitAxis;
            const float stripH = ImGui::GetFrameHeight() * 1.6f;
            const bool isCollapsed = node->Size[ax] <= stripH + 6.0f;
            if (ImGui::MenuItem(isCollapsed ? "Expand Group" : "Collapse Group")) {
                if (!isCollapsed) { s_beforeCollapse[node->ID] = node->Size[ax]; node->SizeRef[ax] = stripH; node->WantLockSizeOnce = false; }
                else {
                    auto it = s_beforeCollapse.find(node->ID);
                    node->SizeRef[ax] = it != s_beforeCollapse.end() ? it->second : 280.0f * g_uiScaleAll;
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shrink this tab group down to its tab strip (the other panels take the room).\nThe layout is saved like any resize.");
        }
    }
    ImGui::Separator();
    if (g_sideTabs != 0 && nodeId == g_sideTabsNode) {
        if (ImGui::MenuItem("Side Tabs Off")) { g_sideTabs = 0; g_sideAnchor.clear(); SaveSettings(); }
    } else if (ImGui::DockNodeGetRootNode(w->DockNode)->ID == g_dockspaceId) {
        if (ImGui::MenuItem("Show Group as Side Tabs")) {
            g_sideAnchor = w->Name;
            if (g_sideTabs == 0) g_sideTabs = 1;
            SaveSettings();   // the group is kept across a restart too
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("List this group's tabs down the edge of the window\n(saves the height of its tab strip).");
    }
    if (ImGui::BeginMenu("Layout")) { DrawLayoutMenuItems(); ImGui::EndMenu(); }
    ImGui::EndPopup();
}

// OKAY_UI_INSPECTALL=<folder> (a dev hook, round 6: every Inspector body checked in the running editor): once a project is open, one
// object per component type the property registry knows ("Inspect <Type>", the type added the way Add Component adds it); each is
// selected in turn and a picture of the editor is saved for it (<folder>/insp_NNN_<Type>.png), one every 8 frames
// (OKAY_UI_INSPECTALL_ONLY="EventSystem,Light": only those types). The console says
// "Inspect all: done" after the last one.
void InspectAllDevHook(EditorState& ed) {
    const char* dir = std::getenv("OKAY_UI_INSPECTALL");
    if (!dir || !*dir || ed.projectDir().empty()) return;
    static std::vector<std::pair<std::string, std::string>> s_objs;   // (object name, type name)
    static int s_frame = -1, s_next = 0;
    if (s_frame < 0) {
        s_frame = 0;
        const char* only = std::getenv("OKAY_UI_INSPECTALL_ONLY");   // optional: a comma-separated list of type names to show
        for (const auto& info : okay::PropertyRegistry::All()) {
            if (!info || !info->add) continue;
            if (only && *only && ("," + std::string(only) + ",").find("," + info->name + ",") == std::string::npos) continue;
            GameObject* g = ed.scene().CreateGameObject("Inspect " + info->name);
            if (!g || !info->add(*g)) continue;
            s_objs.push_back({g->name, info->name});
        }
        ConsoleLog("Inspect all: " + std::to_string(s_objs.size()) + " component types");
    }
    if (++s_frame < 20 || s_next >= (int)s_objs.size() || (s_frame - 20) % 8 != 0) return;
    const auto& o = s_objs[(size_t)s_next];
    for (const auto& up : ed.scene().Objects()) if (up->name == o.first) { ed.Select(up.get()); break; }
    char name[64]; std::snprintf(name, sizeof name, "insp_%03d_", s_next);
    oked::RequestEditorShot((std::filesystem::path(dir) / (std::string(name) + o.second + ".png")).string(), 6);
    if (++s_next == (int)s_objs.size()) ConsoleLog("Inspect all: done");
}

// Panel icons on docked tabs: drawn over each tab, in the room TabPaddingScope
// leaves before the name. The active tab's icon takes the accent colour.
static void DrawPanelTabIcons() {
    ImGuiContext& g = *GImGui;
    g_tabIconPx = std::round(ImGui::GetFontSize() * 0.80f);   // used by next frame's layout
    const float ic = TabIconPx(), inset = TabIconInset();
    const ImU32 accent = ImGui::GetColorU32(AccentCol(1.0f));
    const ImU32 normal = ImGui::GetColorU32(ImGuiCol_Text, 0.85f);
    const ImU32 dim    = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    // A tab dragged along its strip is drawn over its neighbours: its icon is drawn last, and a neighbour's icon only beside it (the
    // neighbour's icon used to show on top of the dragged tab).
    std::string heldName; ImRect held;
    for (const OkayUI::DockTabInfo& t : OkayUI::GetDockTabs())
        if (t.held) { heldName = t.window; held = ImRect(t.shown.x, t.shown.y, t.shown.x + t.shown.w, t.shown.y + t.shown.h); }
    for (int pass = 0; pass < 2; ++pass)
    for (ImGuiWindow* w : g.Windows) {
        ImGuiDockNode* node = w->DockNode;
        if (!node || !w->DockIsActive || !node->IsVisible || !node->TabBar || !node->HostWindow) continue;
        if (node->IsHiddenTabBar() || node->IsNoTabBar()) continue;   // every tab of a strip has its icon, chosen or not (the hidden ones had none)
        const bool isHeld = !heldName.empty() && heldName == w->Name;
        if (isHeld != (pass == 1)) continue;
        ImRect r = w->DC.DockTabItemRect;
        if (r.GetWidth() < ic + inset * 2.0f + 8.0f) continue;   // squeezed: the name needs the room
        ImRect clip = r;
        clip.ClipWith(node->TabBar->BarRect);
        if (!isHeld && !heldName.empty() && clip.Min.y < held.Max.y && held.Min.y < clip.Max.y) {   // under the held tab: only the part beside it
            const float lw = std::max(0.0f, std::min(clip.Max.x, held.Min.x) - clip.Min.x), rw = std::max(0.0f, clip.Max.x - std::max(clip.Min.x, held.Max.x));
            if (lw >= rw) clip.Max.x = clip.Min.x + lw; else clip.Min.x = clip.Max.x - rw;
        }
        if (clip.GetWidth() <= 0.0f) continue;   // scrolled out of view (or under the held tab)
        ImGuiTabBar* tb = node->TabBar;
        const bool sel = tb->VisibleTabId == w->TabId;
        const bool focused = (tb->Flags & ImGuiTabBarFlags_IsFocused) != 0;
        const DockPanelDef* d = PanelDefForWindow(w->Name);
        ImDrawList* dl = node->HostWindow->DrawList;
        HostFgChannel fg(dl);
        dl->PushClipRect(clip.Min, clip.Max, false);
        DrawPanelIcon(dl, ImVec2(std::floor(r.Min.x + inset + ic * 0.5f) + 0.5f, std::floor((r.Min.y + r.Max.y) * 0.5f + 1.0f) + 0.5f),
                      ic, d ? d->icon : PI_Generic, sel ? (focused ? accent : normal) : dim);
        dl->PopClipRect();
    }
}

// Tab overflow: when a group's tabs don't fit at full width, a list button joins
// the end of its tab strip; it opens a searchable list of that group's tabs and of
// every other open panel.
static void DrawTabOverflow() {
    ImGuiContext& g = *GImGui;
    static ImGuiStorage s_shown;             // node id -> 1 when its list button showed last frame
    static ImGuiID s_listNode = 0;           // the group whose list is open
    static ImVec2 s_listPos;                 // where the list drops down from
    const ImGuiID popupId = ImHashStr("##okaytaboverflow");
    const float btnW = std::round(ImGui::GetFrameHeight() * 0.95f);
    for (int i = 0; i < g.DockContext.Nodes.Data.Size; ++i) {
        ImGuiDockNode* node = (ImGuiDockNode*)g.DockContext.Nodes.Data[i].val_p;
        if (!node || !node->IsLeafNode() || !node->IsVisible || !node->TabBar || !node->HostWindow) continue;
        if (node->IsHiddenTabBar() || node->IsNoTabBar() || node->LastFrameActive != g.FrameCount) continue;
        ImGuiTabBar* tb = node->TabBar;
        int tabs = 0;
        for (const ImGuiTabItem& t : tb->Tabs) if (!(t.Flags & ImGuiTabItemFlags_Button)) ++tabs;
        const bool was = s_shown.GetInt(node->ID, 0) != 0;
        const float btn = was ? btnW + g.Style.ItemInnerSpacing.x : 0.0f;
        const float barW = node->Size.x - 2.0f * TabPadX() - 2.0f * node->HostWindow->WindowBorderSize;
        const bool show = okay::edtabs::TabsOverflow(tb->WidthAllTabsIdeal - btn, barW, tabs, was);
        s_shown.SetInt(node->ID, show ? 1 : 0);
        if (!show || !ImGui::DockNodeBeginAmendTabBar(node)) continue;
        {
            HostFgChannel fg(ImGui::GetWindowDrawList());
            ImGui::SetNextItemWidth(btnW);
            const bool hit = ImGui::TabItemButton("##tablist", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip);
            const ImRect br(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            if (br.GetWidth() > 2.0f) {   // a chevron (the button has no label)
                const ImVec2 c = br.GetCenter();
                const float s = ImGui::GetFontSize() * 0.22f;
                ImVec2 v[3] = {ImVec2(c.x - s, c.y - s * 0.45f), ImVec2(c.x, c.y + s * 0.55f), ImVec2(c.x + s, c.y - s * 0.45f)};
                ImGui::GetWindowDrawList()->AddPolyline(v, 3, ImGui::GetColorU32(ImGuiCol_Text), 0, std::max(1.0f, s * 0.45f));
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("All %d tabs in this group (and other open panels)", tabs);
            if (hit) { s_listNode = node->ID; s_listPos = ImVec2(br.Max.x, br.Max.y); ImGui::OpenPopup(popupId); }
        }
        ImGui::DockNodeEndAmendTabBar();
    }

    ImGui::SetNextWindowPos(s_listPos, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    if (!ImGui::BeginPopupEx(popupId, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings)) return;
    static char s_q[64] = "";
    if (ImGui::IsWindowAppearing()) { s_q[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##tabfind", "Search panels", s_q, sizeof(s_q));
    const bool enter = ImGui::IsItemFocused() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    ImGuiWindow* pick = nullptr;
    ImGuiWindow* first = nullptr;
    ImGuiDockNode* node = ImGui::DockBuilderGetNode(s_listNode);
    std::vector<ImGuiWindow*> here;
    if (node && node->TabBar) {
        ImGui::SeparatorText("In this group");
        for (const ImGuiTabItem& t : node->TabBar->Tabs) {
            if (!t.Window) continue;
            here.push_back(t.Window);
            const std::string lbl = WindowLabel(t.Window);
            if (!okay::edtabs::MatchesFilter(lbl, s_q)) continue;
            if (!first) first = t.Window;
            const DockPanelDef* d = PanelDefForWindow(t.Window->Name);
            if (PanelListRow(lbl.c_str(), d ? d->icon : PI_Generic, t.ID == node->TabBar->SelectedTabId)) pick = t.Window;
        }
    }
    int n = 0; const DockPanelDef* defs = DockPanels(n);
    bool header = false;
    for (int i = 0; i < n; ++i) {
        ImGuiWindow* w = LivePanelWindow(defs[i]);
        if (!w || std::find(here.begin(), here.end(), w) != here.end()) continue;
        if (!okay::edtabs::MatchesFilter(defs[i].label, s_q)) continue;
        if (!header) { ImGui::SeparatorText("Other open panels"); header = true; }
        if (!first) first = w;
        if (PanelListRow(defs[i].label, defs[i].icon, false)) pick = w;
    }
    if (!first) ImGui::TextDisabled("No open panel matches \"%s\".", s_q);
    if (enter && first) pick = first;
    if (pick) { FocusPanelWindow(pick); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

// Side tabs: keep the chosen group's tab bar hidden (and only that group's).
static void UpdateSideTabs() {
    ImGuiContext& g = *GImGui;
    ImGuiID want = 0;
    if (g_sideTabs != 0) {
        const char* anchor = !g_sideAnchor.empty() ? g_sideAnchor.c_str() : (g_sideTabs == 2 ? "Inspector" : "Hierarchy");
        ImGuiWindow* a = ImGui::FindWindowByName(anchor);
        if (a && a->DockNode && a->DockNode->IsLeafNode() && ImGui::DockNodeGetRootNode(a->DockNode)->ID == g_dockspaceId)
            want = a->DockNode->ID;
        else if (ImGuiDockNode* prev = g_sideTabsNode ? ImGui::DockBuilderGetNode(g_sideTabsNode) : nullptr; prev && prev->Windows.Size > 0)
            want = prev->ID;   // the anchor panel closed: keep showing the rest of its group
    }
    if (want && want != g_sideTabsNode)   // a newly chosen group: keep its current tab showing
        if (ImGuiDockNode* nn = ImGui::DockBuilderGetNode(want); nn && nn->TabBar)
            if (ImGuiTabItem* t = ImGui::TabBarFindTabByID(nn->TabBar, nn->TabBar->SelectedTabId); t && t->Window)
                MoveWindowToFront(nn, t->Window);
    g_sideTabsNode = want;
    for (ImGuiWindow* w : g.Windows) {
        if (want && w->DockNode && w->DockNode->ID == want) w->WindowClass.DockNodeFlagsOverrideSet |= ImGuiDockNodeFlags_NoTabBar;
        else                                                w->WindowClass.DockNodeFlagsOverrideSet &= ~ImGuiDockNodeFlags_NoTabBar;
    }
}
float SideStripWidth() { return std::round(64.0f * g_uiScaleAll); }
// The vertical strip itself: an icon + short name per panel of the side group.
// Click shows that panel; right-click opens its tab menu.
void DrawSideTabStrip(float height) {
    const float w = SideStripWidth();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 4.0f * g_uiScaleAll));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2.0f * g_uiScaleAll));
    ImGui::BeginChild("##sidetabs", ImVec2(w, height), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
    ImGuiDockNode* node = g_sideTabsNode ? ImGui::DockBuilderGetNode(g_sideTabsNode) : nullptr;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float itemH = std::round(w * 0.88f), ic = std::round(TabIconPx() * 1.3f);
    if (node && node->Windows.Size > 0) {
        // List in tab order (DockOrder), not node->Windows order, which switching changes.
        std::vector<ImGuiWindow*> wins(node->Windows.begin(), node->Windows.end());
        std::stable_sort(wins.begin(), wins.end(), [](const ImGuiWindow* a, const ImGuiWindow* b) {
            const int oa = a->DockOrder < 0 ? 0x7fff : a->DockOrder, ob = b->DockOrder < 0 ? 0x7fff : b->DockOrder;
            return oa != ob ? oa < ob : a->ID < b->ID;
        });
        for (ImGuiWindow* win : wins) {
            ImGui::PushID((void*)win);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::InvisibleButton("##side", ImVec2(w, itemH));
            const bool hov = ImGui::IsItemHovered();
            const bool active = win->DockTabIsVisible;   // the chosen tab (Windows[0] is the first in the list, not the one shown)
            const std::string lbl = WindowLabel(win);
            if (active || hov)
                dl->AddRectFilled(p, ImVec2(p.x + w, p.y + itemH), ImGui::GetColorU32(active ? ImGuiCol_TabSelected : ImGuiCol_TabHovered));
            if (active) {   // accent bar on the outer edge, like VS Code
                const float bw = std::max(2.0f, std::round(2.0f * g_uiScaleAll));
                const float x0 = g_sideTabs == 2 ? p.x + w - bw : p.x;
                dl->AddRectFilled(ImVec2(x0, p.y), ImVec2(x0 + bw, p.y + itemH), ImGui::GetColorU32(AccentCol(1.0f)));
            }
            DrawPanelIcon(dl, ImVec2(p.x + w * 0.5f, p.y + itemH * 0.36f), ic, [&] {
                              const DockPanelDef* d = PanelDefForWindow(win->Name); return d ? d->icon : (int)PI_Generic; }(),
                          ImGui::GetColorU32(active ? AccentCol(1.0f) : ImGui::GetStyleColorVec4(hov ? ImGuiCol_Text : ImGuiCol_TextDisabled)));
            {   // the name, small, under the icon (trimmed with ".." to fit)
                ImFont* f = ImGui::GetFont();
                const float fs = ImGui::GetFontSize() * 0.78f, maxW = w - 6.0f;
                std::string t = lbl;
                while (t.size() > 1 && f->CalcTextSizeA(fs, FLT_MAX, 0.0f, (t + "..").c_str()).x > maxW && f->CalcTextSizeA(fs, FLT_MAX, 0.0f, t.c_str()).x > maxW)
                    t.pop_back();
                if (t != lbl) t += "..";
                const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, t.c_str());
                dl->AddText(f, fs, ImVec2(std::floor(p.x + (w - ts.x) * 0.5f), std::floor(p.y + itemH * 0.66f)),
                            ImGui::GetColorU32(active || hov ? ImGuiCol_Text : ImGuiCol_TextDisabled), t.c_str());
            }
            if (hov) ImGui::SetTooltip("%s%s", lbl.c_str(), active ? "" : "  (click to show)");
            if (clicked) FocusPanelWindow(win);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) g_tabMenuRequest = win->ID;
            ImGui::PopID();
        }
    } else {
        ImGui::Dummy(ImVec2(w, itemH));
        const ImVec2 mn = ImGui::GetItemRectMin();
        DrawPanelIcon(dl, ImVec2(mn.x + w * 0.5f, mn.y + itemH * 0.4f), ic, PI_Generic, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Side tabs show the %s's tab group. Open it (View > Panels),\nor right-click any tab > Show Group as Side Tabs.",
                              g_sideTabs == 2 ? "Inspector" : "Hierarchy");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

// Ctrl+Tab / Ctrl+Shift+Tab: cycle through the open panels, most recently used
// first. A list shows while Ctrl is held; letting go of Ctrl switches, Esc cancels.
// (This replaces Dear ImGui's own Ctrl+Tab window switcher, turned off at start-up.
// The Script Editor's code box never takes Ctrl+Tab, so nothing clashes.)
static std::vector<std::string> g_panelMru;   // window names, most recently focused first
static void DrawPanelSwitcher() {
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    static bool s_active = false;
    static int s_sel = 0;
    static std::vector<ImGuiWindow*> s_list;
    if (g.NavWindow && !s_active)
        if (ImGuiWindow* root = g.NavWindow->RootWindow; root && PanelDefForWindow(root->Name))
            okay::edtabs::TouchMru(g_panelMru, root->Name);
    const bool tab = io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Tab, true);
    const int step = io.KeyShift ? -1 : 1;
    if (!s_active) {
        if (!tab || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
        int n = 0; const DockPanelDef* defs = DockPanels(n);
        std::vector<std::string> open;
        for (int i = 0; i < n; ++i) if (LivePanelWindow(defs[i])) open.push_back(defs[i].window);
        s_list.clear();
        for (const std::string& name : okay::edtabs::MruOrder(g_panelMru, open))
            if (ImGuiWindow* w = ImGui::FindWindowByName(name.c_str())) s_list.push_back(w);
        if (s_list.empty()) return;
        // Start on the previous panel (one Ctrl+Tab flips between the last two).
        s_sel = okay::edtabs::CycleIndex(0, (int)s_list.size(), s_list.size() > 1 ? step : 0);
        s_active = true;
    } else if (tab) {
        s_sel = okay::edtabs::CycleIndex(s_sel, (int)s_list.size(), step);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) s_sel = okay::edtabs::CycleIndex(s_sel, (int)s_list.size(), 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))   s_sel = okay::edtabs::CycleIndex(s_sel, (int)s_list.size(), -1);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) { s_active = false; return; }
    ImGuiWindow* pick = nullptr;
    if (!io.KeyCtrl) pick = s_list[(std::size_t)s_sel];

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowViewport(vp->ID);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * g_uiScaleAll, 10.0f * g_uiScaleAll));
    ImGui::Begin("##panelswitcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::TextDisabled("Open panels");
    ImGui::Separator();
    for (int i = 0; i < (int)s_list.size(); ++i) {
        ImGuiWindow* w = s_list[(std::size_t)i];
        const DockPanelDef* d = PanelDefForWindow(w->Name);
        const char* where = !w->DockNode ? "floating" : (w->DockTabIsVisible ? "showing" : "");
        if (PanelListRow(WindowLabel(w).c_str(), d ? d->icon : PI_Generic, i == s_sel, where)) pick = w;
        if (i == s_sel) ImGui::SetScrollHereY();
    }
    ImGui::Separator();
    ImGui::TextDisabled("Tab / Shift+Tab to move   release Ctrl to switch   Esc cancels");
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (pick) { s_active = false; FocusPanelWindow(pick); }
}

// Everything the tab system does after the panels have been drawn this frame.
void DrawPanelTabsExtras() {
    UpdateSideTabs();
    DrawPanelTabIcons();
    DrawTabOverflow();
    DrawPanelTabMenu();
    DrawPanelSwitcher();
    DrawLayoutPopups();
}


// Audio Mixer: the same levels a game's settings menu drives (master, each group,
// mutes), live output meters during Play, and music ducking under voice.
void DrawAudioMixer() {
    DrawAudioMixerOkayUI(&g_showAudioMixer);   // drawn by OkayUI only (editor/OkayPanels.cpp; docs/ui/own_ui_toolkit.md section 24)
}

// Crash Log viewer: shows the crash reports the exception handler writes next to the
// editor (okay_crashlog.txt = every past crash; okay_crash.txt = the latest), so a
// user can read them and copy/paste them to send to support — no file hunting.
void DrawCrashLog() {
    namespace fs = std::filesystem;
    static std::string text;
    static bool loaded = false;
    static std::uint64_t revision = 0;   // raised whenever `text` changes (the OkayUI port re-reads it then)
    fs::path dir      = OkayExeDir();
    if (const char* dev = std::getenv("OKAY_CRASH_DIR"); dev && *dev) { std::error_code de; if (fs::is_directory(dev, de)) dir = dev; }   // (dev/test: where the handler writes, see docs/online/crash_reports.md)
    fs::path histPath = dir / "okay_crashlog.txt";   // rolling history (all reports)
    fs::path lastPath = dir / "okay_crash.txt";       // most recent report
    auto readAll = [](const fs::path& p, std::string& out) -> bool {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        std::stringstream ss; ss << f.rdbuf(); out = ss.str(); return true;
    };
    auto load = [&] {
        text.clear();
        if (!readAll(histPath, text) || text.empty()) readAll(lastPath, text);
        loaded = true;
        ++revision;
    };
    if (!loaded) load();
    // Drawn by OkayUI only (editor/OkayPanels.cpp; docs/ui/own_ui_toolkit.md section 24): Refresh, Copy All, Open Folder, Clear with
    // its confirmation, and the reports newest last.
    CrashLogActions act;
    act.refresh = load;
    act.openFolder = [dir] { extide::RevealInFiles(dir.string()); };
    act.clear = [&] { std::error_code ec; fs::remove(histPath, ec); fs::remove(lastPath, ec); text.clear(); ++revision; };
    DrawCrashLogOkayUI(&g_showCrashLog, text, histPath.string(), revision, act);
}

// Console log + panel: ConsolePanel.cpp / .hpp.

// Undo/redo history (View > History): the snapshot stacks as a clickable list —
// click any step to jump straight there (applies that many undos/redos).
void DrawHistory(EditorState& ed) {
    if (!g_showHistory) return;
    // Drawn by OkayUI only (editor/OkayPanels.cpp; docs/ui/own_ui_toolkit.md section 24). The model is built only while the window
    // shows, after the pending undo step is committed, as before; Undo, Redo and a click on a row come back as counts.
    okaypanels::HistoryIntent in;
    DrawHistoryOkayUI(&g_showHistory, [&](okaypanels::HistoryModel& m) {
        ed.CommitUndo();
        m.undoNames = ed.UndoNames(200); m.redoNames = ed.RedoNames(200);
        m.undoDepth = ed.UndoDepth(); m.redoDepth = ed.RedoDepth();
    }, in);
    for (int k = 0; k < in.undo && ed.CanUndo(); ++k) ed.Undo();
    for (int k = 0; k < in.redo && ed.CanRedo(); ++k) ed.Redo();
}

} // namespace oked
