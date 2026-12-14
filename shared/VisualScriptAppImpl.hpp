#pragma once
// Visual Script app (VisualScriptApp.hpp): what its .cpp files share. The app's own state (the dialogs, the Add Block list, what
// the canvas drew last frame, the drags in progress); the graphs themselves are the model's open tabs
// (okay::editor::vsed::Session(), editor/VisualScriptModel.hpp). Written for this project.
#include "VisualScriptApp.hpp"
#include "VisualScriptModel.hpp"
#include "VisualScriptCustomNodes.hpp"
#include "VisualScriptLoad.hpp"      // the loading bars' jobs: a graph built over frames, its checks, the block library   // Edit node, Make a custom version (feature map 24.3)
#include "OkayUIAppKit.hpp"         // the colours, the dialog box, the tab strip
#include "HierarchyPanelModel.hpp"   // okaypanels::HierEllipsize: text cut to a width with an ellipsis
#include "okay/UI/OkayUI.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"   // "Build it for me" (VisualScriptAppBuilder.cpp)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace vsapp {

namespace fs = std::filesystem;
namespace UI = OkayUI;
namespace vsed = okay::editor::vsed;

namespace detail {
// The OkayUI apps' colours (OkayUIAppKit.hpp), and the canvas's own: a darker canvas, its grid, a block's body, the selection.
using namespace okayuiapp;
inline UI::Color32 kCanvas = Rgb(24, 26, 31), kGrid = Rgb(34, 37, 44), kGridBold = Rgb(44, 48, 57), kBody = Rgb(46, 49, 57),
                   kSelect = Rgb(255, 196, 84), kCard = Rgb(26, 30, 40), kOverlay = Rgb(37, 40, 46);
/// Every chrome colour from the design in force, at the start of each frame (the apps' shared ones, then the canvas's own: the canvas
/// is the design's darkest surface, its grid a faint line of the text colour, a block's body a raised card, the selection its warning
/// colour, the cards and menus over the canvas its popover colour).
inline void FollowDesignColours() {
    okayuiapp::FollowDesignColours();
    const UI::Theme& t = UI::Style();
    kCanvas = OkayUI::design::Packed(t.track);
    kGrid = OkayUI::design::PackedMix(t.track, t.text, 0.06f);
    kGridBold = OkayUI::design::PackedMix(t.track, t.text, 0.12f);
    kBody = OkayUI::design::Packed(t.raised);
    kSelect = OkayUI::design::Packed(t.warning);
    kCard = OkayUI::design::Packed(t.overlay, 244);
    kOverlay = OkayUI::design::Packed(t.overlay);
}
/// `text` cut to `maxW` pixels of the UI font, with an ellipsis.
inline std::string Fit(const std::string& text, float maxW) {
    return okaypanels::HierEllipsize(text, maxW, [](const std::string& s) { return UI::CalcTextWidth(s.c_str()); });
}
/// `t`'s width drawn at `size` pixels: the UI font's own measure scaled (Font::CalcTextSizeA is a fixed-width estimate, too wide for
/// the proportional UI font, which made blocks wider than their text).
inline float TextW(float size, const char* t) { const float base = UI::GetFontSize(); return base > 0.0f ? UI::CalcTextWidth(t) * size / base : 0.0f; }
/// UI round 22 (audit item VS-02): `text` cut to `maxW` pixels of the UI font drawn at `size` pixels (the canvas draws its words at the
/// zoom's size). Fit measures at the UI font's own size, so on a zoomed-out canvas it cut titles that fitted, and on a zoomed-in one
/// it let them run under the badge.
inline std::string FitAt(const std::string& text, float maxW, float size) {
    return okaypanels::HierEllipsize(text, std::max(0.0f, maxW), [size](const std::string& s) { return TextW(size, s.c_str()); }, "\xE2\x80\xA6", 0.0f);
}
/// UI round 22 (audit item VS-04): the smallest zoom Frame All gives (the person's zoom, the one shown), so a block's words are drawn
/// at least 0.65 of the UI font's size on screen at any UI scale. A graph too big for the canvas at that size keeps its leftmost block
/// (where the flow starts) in view and the person pans to the rest. Before, the starter graph opened at 43%, too small to read.
inline float FrameAllZoomFloor(float uiScale) {
    if (!(uiScale > 0.0f) || !std::isfinite(uiScale)) uiScale = 1.0f;
    return std::clamp(0.65f / uiScale, 0.28f, 1.2f);
}
/// UI round 23 (audit item VS-06): the widths of the Outline (left), the canvas and the Details / Blocks pane (right) in a window `W` px
/// wide at UI scale `scale`. The panes keep their old sizes (the pane: 440 px at most, 320 px or a third of the window, or the width its
/// edge was dragged to, `sideWidth`; the Outline 170 to 260 px), and while the canvas keeps at least 240 px times the scale nothing
/// changes. When it would get less, the Outline gives way first (hidden when it would be under its 170 px), then the pane shrinks to
/// its least (260 px), then the pane is hidden, unless the Blocks list is open (`blocksOpen`): the list then keeps up to 60% of the
/// window. The three never add up to more than the window. Before, a 600 px window at 150% gave the canvas under 100 px.
struct VsPaneWidths { float outline = 0.0f, canvas = 0.0f, side = 0.0f; };
inline VsPaneWidths LayVsPanes(float W, float scale, bool showDetails, bool showOutline, bool blocksOpen, float sideWidth) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    if (!std::isfinite(W) || W < 0.0f) W = 0.0f;
    auto p = [scale](float v) { return v * scale; };
    VsPaneWidths r;
    const float sideDefault = std::min(p(440.0f), std::max(p(320.0f), W * 0.32f));
    const float sideWant = sideWidth > 0.0f && std::isfinite(sideWidth) ? sideWidth : sideDefault;
    const float sideMin = std::min(p(260.0f), W * 0.4f);
    float side = showDetails || blocksOpen ? std::clamp(sideWant, sideMin, std::max(p(260.0f), W * 0.5f)) : 0.0f;
    float outline = showOutline ? std::min(p(260.0f), std::max(p(170.0f), W * 0.2f)) : 0.0f;
    const float canvasMin = p(240.0f);
    if (outline > 0.0f && W - side - outline < canvasMin) {   // the Outline gives way first
        outline = W - side - canvasMin;
        if (outline < p(170.0f)) outline = 0.0f;
    }
    if (side > 0.0f && W - side - outline < canvasMin) {      // then the pane, down to its least, then hidden
        const float least = p(260.0f);
        const float room = W - outline - canvasMin;
        if (room >= least) side = std::min(side, room);
        else if (blocksOpen) side = std::min(side, std::max(std::min(least, W * 0.6f), room));
        else side = 0.0f;
    }
    r.outline = outline;
    r.side = side;
    r.canvas = std::max(0.0f, W - side - outline);
    return r;
}
/// The paused game's bar (audit item VS-08): its buttons on the right of the "Paused at ..." line, by their measured widths. When they
/// do not fit beside at least `textMin` of the line, the key names are left out of the labels (`shortW`); when that is still too
/// wide, the line has the bar's first row and the buttons wrap onto the rows under it, and the bar grows by those rows.
/// `x[i]` is button i's left from the bar's left, `row[i]` its row (0 the first).
struct PausedBarFit { bool shortLabels = false, ownRow = false; int rows = 1; std::vector<float> x; std::vector<int> row; float textRoom = 0.0f; };
inline PausedBarFit FitPausedBar(const std::vector<float>& longW, const std::vector<float>& shortW, float gap, float W, float pad, float textMin) {
    PausedBarFit f;
    auto total = [gap](const std::vector<float>& w) { float t = 0.0f; for (float v : w) t += v; return t + gap * (float)(w.empty() ? 0 : w.size() - 1); };
    auto oneRow = [&](const std::vector<float>& w) {
        const float t = total(w);
        float x = W - pad - t;
        f.x.clear(); f.row.assign(w.size(), 0);
        for (float v : w) { f.x.push_back(x); x += v + gap; }
        f.textRoom = std::max(0.0f, W - pad - t - gap - pad);
    };
    if (total(longW) <= W - 2.0f * pad - textMin - gap) { oneRow(longW); return f; }
    f.shortLabels = true;
    if (total(shortW) <= W - 2.0f * pad - textMin - gap) { oneRow(shortW); return f; }
    f.ownRow = true;
    const okayscriptide::FlowFit flow = okayscriptide::FitFlow(shortW, gap, 0.0f, std::max(1.0f, W - 2.0f * pad));
    f.x.clear(); f.row.clear();
    for (std::size_t i = 0; i < shortW.size(); ++i) { f.x.push_back(pad + flow.x[i]); f.row.push_back(1 + flow.line[i]); }
    f.rows = 1 + flow.lines;
    f.textRoom = std::max(0.0f, W - 2.0f * pad);
    return f;
}
/// UI round 24 (audit items VS-09, VS-16): a right-click menu's box. Its rows are `contentH` tall and it is `w` wide; asked for at
/// (px, py), it is kept inside the area (ax0, ay0)-(ax1, ay1) less `margin`: moved left or up, and when the rows are taller than the
/// area, cut to the area's height (`scrolls`: its rows then scroll).
struct MenuBoxFit { float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f; bool scrolls = false; };
inline MenuBoxFit FitMenuBox(float px, float py, float w, float contentH, float ax0, float ay0, float ax1, float ay1, float margin) {
    MenuBoxFit f;
    const float roomW = std::max(1.0f, ax1 - ax0 - 2.0f * margin), roomH = std::max(1.0f, ay1 - ay0 - 2.0f * margin);
    f.w = std::min(w, roomW);
    f.h = std::min(contentH, roomH);
    f.scrolls = contentH > f.h + 0.5f;
    f.x = std::clamp(px, ax0 + margin, ax0 + margin + roomW - f.w);
    f.y = std::clamp(py, ay0 + margin, ay0 + margin + roomH - f.h);
    return f;
}
/// A comment frame's colour (its `color` number, any value): the fill, or its edge.
inline UI::Color32 FrameTint(int color, bool edge) {
    static const UI::Color32 tints[] = {Rgb(90, 110, 140, 60), Rgb(90, 150, 100, 60), Rgb(170, 130, 70, 60),
                                        Rgb(160, 80, 90, 60), Rgb(120, 90, 160, 60), Rgb(110, 110, 110, 60)};
    static const UI::Color32 edges[] = {Rgb(90, 110, 140, 200), Rgb(80, 130, 90, 200), Rgb(150, 110, 60, 200),
                                        Rgb(140, 70, 80, 200), Rgb(110, 80, 150, 200), Rgb(100, 100, 106, 200)};
    const std::size_t col = (std::size_t)(((color % 6) + 6) % 6);
    return edge ? edges[col] : tints[col];
}
/// OkayUI's SmallButton width for `label`: its text and 6 px a side (okayui/src/OkayUI.cpp SmallButton).
inline float SmallButtonWidth(const char* label) { return UI::CalcTextWidth(label) + 12.0f; }
/// UI round 24 (audit item VS-22): what a row `width` wide leaves for a field after `buttons` (their widths), with `gap` before each.
inline float RestOfRow(float width, std::initializer_list<float> buttons, float gap) {
    float rest = width;
    for (float b : buttons) rest -= b + gap;
    return std::max(40.0f, rest);
}
/// A menu row that starts with this is a heading: drawn dim, never picked (menuBox).
constexpr const char* kMenuHeading = "\x02";
/// The file name of a path ("Untitled" for none).
inline std::string FileName(const std::string& path) {
    return path.empty() ? std::string("Untitled") : fs::u8path(path).filename().u8string();
}
}  // namespace detail

using namespace detail;

struct VisualScriptApp::Impl {
    Config cfg;
    AppSettings settings;
    std::string folder, notice;
    bool quit = false;

    // ---- dialogs ----
    bool openBox = false, openFocus = false;      // File > Open: a typed path and the folder's graphs
    char openBuf[1024] = "";
    std::vector<std::string> openFiles;            // the folder's graphs, listed once when the box opens (not every frame)
    std::string codeFor, codeText;                // the OkayScript panel's text and the graph text it was made from
    bool saveAsBox = false, saveAsFocus = false;  // File > Save As
    char saveAsBuf[1024] = "";
    int saveAsTab = -1;
    bool promptOpen = false, promptQuit = false;  // "Save changes?" (closing a changed tab, or quitting)
    int promptTab = -1;
    bool renameBox = false;                       // a comment frame's name
    char navBuf[160] = "";                        // the Navigator's search text

    // ---- the Add Block list ----
    bool palOpen = false, palFocus = false;   // palOpen: the pane on the right shows its Blocks tab (the Add Block list)
    bool palPlaced = false;   // the list was opened at a spot (Space, a dropped wire): the pick goes there; else in the middle of the view
    int palPicks = 0;
    bool sideDrag = false;    // the Details / Blocks pane's left edge is being dragged         // picks without a spot in a row: each one a little lower, so they do not cover each other
    char palBuf[96] = "";
    int palSel = 0;
    float palX = 0, palY = 0;                     // where it opens on screen
    struct PalRow {   // a block, or an Actions step (an Action / Check block set to `arg`)
        const vsed::VsDef* def = nullptr; int score = 0; int fit = 0; std::string title, help, place, key, keywords, arg;
        vsed::VsLevel level = vsed::VsLevel::Intermediate; int catIndex = 0; bool browse = true;
    };
    std::vector<PalRow> palAll;                   // every row the list can show, made once (again when the registry or the steps change)
    std::size_t palAllFor = (std::size_t)-1;
    // ---- loading bars (VisualScriptAppWork.cpp): each counts real items and can be cancelled ----
    std::unique_ptr<vsed::VsGraphLoadJob> loadJob;     // a large graph file built over frames ("n of N nodes")
    std::unique_ptr<vsed::VsValidateJob> checkJob;     // a large graph's checks, one node per step
    std::string checkJobKey;                           // VsCheckKey of the text it checks
    std::unique_ptr<vsed::VsLibraryJob> libJob;        // the block library from the node registry, one block per step
    std::size_t libJobFor = (std::size_t)-1;
    std::chrono::steady_clock::time_point libStarted{};   // its bar shows once it has run a quarter second (no flash at start)
    bool inFrame = false;                              // in Frame: work is sliced; else (the API) it is finished at once
    void pumpWork(double budgetMs);
    std::vector<okay::work::WorkProgress> work() const;
    void cancelWork(const std::string& title);
    void drawWork(float X, float Y, float W, float H);
    bool startLoad(const std::string& path);
    bool takeLoaded();
    void fillPaletteFromLibrary(std::size_t key);
    std::vector<PalRow> palRows;
    std::string palBuiltFor;                      // the query (and wire, side, level) the rows were made for
    int palSide = -3;                             // what the list shows with nothing typed: -4 Starter, -5 Quick blocks, -2 Recent,
                                                  // -1 Favourites, -3 everything, else a topic (kPaletteCategories)
    bool palShowAll = false;                      // a wire is dragged: also the blocks that do not fit it
    int palHidden = 0;                            // blocks the search found but the level and "everyday blocks" choice hide
    bool palSearchAll = false;                    // "Search all blocks" was clicked
    bool palSuggest = false;                      // the rows are the nearest names to what was typed, not matches

    // ---- what the canvas drew this frame (the next frame's clicks and the tests read it) ----
    struct Rect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool in(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; } };
    struct Plug { int node = -1; bool exec = false, output = false; int pin = 0; float x = 0, y = 0; };
    std::map<int, Rect> blockRects;
    std::vector<Plug> plugs;
    Rect canvas;                                  // the canvas's rectangle on screen
    float eventBannerH = 0.0f;                    // the "Nothing runs yet" banner's bottom below the canvas's top (0: not shown)
    Rect refuseBox, fixButton;                    // the refused-wire box and its Fix it button as drawn (empty: not shown)
    int palFirst = 0;                             // the Blocks list's first row shown (its scroll, in rows)
    std::string palFirstFor;                      // the rows palFirst was kept for (palBuiltFor)
    int palHover = -1;                            // the Blocks list's row under the pointer (its description shows), -1 none
    float drawnScale = 1.4f;                      // screen pixels per stored unit as drawn (kLayout x zoom x the UI scale)
    float uiScale = 1.0f;                         // the host's UI scale (SetUiScale; 1 in the standalone program)
    float px(float v) const { return okayscriptide::IdePx(v, uiScale); }   // a size written for 100%, at the UI scale
    // UI round 13 (audit item 49): a plain dialog's height (a line of text, `fields` fields, a row of buttons; at least `minH`, the
    // 100% size, times the scale) and how tall a dialog's list can be (`below`: the 100% room under it, times the scale; never past
    // the buttons' row). shared/ScriptIdeRows.hpp SimpleDialogHeight / DialogListHeight.
    float dialogHeight(int fields, float minH, float gapBeforeButtons = 6.0f) const;
    float dialogListHeight(float bh, float below, float by, float listY) const;

    // ---- drags in progress ----
    int nodeDrag = -1;                            // a block grabbed (the selection moves with it)
    float dragLastX = 0, dragLastY = 0;
    bool panning = false, boxing = false, leftOnEmpty = false;
    float pressX = 0, pressY = 0, rightPressX = 0, rightPressY = 0, rightMax = 0;
    int commentDrag = -1;
    int nodeMenu = -1;                            // the block whose right-click menu is open
    float menuX = 0, menuY = 0;
    bool canvasFocused = true;                    // the canvas has the keys (UI round 23: from the start, VS-19)
    int focusTab = -1;                            // the tab the focus rule saw last (a new or opened graph gives the canvas the keys)
    bool wasModal = false, menuOpenNow = false, menuOpenLast = false, menuClosed = false;   // a dialog or a menu closing does too
    float workRowH() const { return std::max(px(28.0f), std::ceil(UI::GetFrameHeight() + px(8.0f))); }   // one loading bar's row
    PausedBarFit pausedBarFit(float W) const;     // the paused bar's buttons in a bar W wide (drawDebugBar, frame)
    std::vector<Rect> debugButtons;               // the paused bar's buttons as drawn (tests)
    int refit = 0;                                // Frame All asked: fit again in this many next frames (negative: the selection)
    // Frame All's last fit: the tab, the stored-unit box it fitted, the canvas size it fitted to and the view it gave. While the tab's
    // view is still exactly that one, a canvas that changes size (a loading bar comes or goes, a panel or the window is resized) is
    // fitted again, so the graph stays centred; a pan or zoom by the person ends it.
    struct FrameFit { int tab = -1; std::vector<Rect> boxes; float w = 0, h = 0, zoom = 0, panX = 0, panY = 0; } lastFit;   // boxes: stored units
    // UI round 16 (audit item 62): how much wider the canvas would be with the Details / Blocks pane and the Outline at their 100% widths
    // (frame() sets it; 0 at 100%). Frame All never draws the graph smaller on screen than at 100% in that wider canvas (round 14's rule).
    float canvasMore100 = 0.0f;
    // the minimap's size, its margin, and the size the canvas needs to show it, at the UI scale (UI round 16; at 100% 160 x 100, 10 px,
    // 320 x 220); minimapShown: whether a canvas W x H draws it
    float minimapW() const { return px(160.0f); }
    float minimapH() const { return px(100.0f); }
    float minimapGap() const { return px(10.0f); }
    bool minimapShown(float W, float H) const;
    bool wantsKeys = false;
    double lastCheckAt = -1.0;

    // ---- the editor's parts, the beginner aids, the canvas's tools (VisualScriptAppAids.cpp, VisualScriptAppFields.cpp) ----
    int promptMode = 0;                           // what "Save changes?" is for: 0 closing promptTab, 1 quitting, 2 Close Others, 3 Close All
    bool recipeBox = false, templateBox = false;  // Pick a Recipe, Templates
    char tplBuf[64] = "";
    int tplLevel = 0;
    int tabMenu = -1, commentMenu = -1, connectNode = -1;   // a tab's / a comment frame's right-click menu, a block's Connect to...
    float popX = 0, popY = 0;                     // where that menu opens
    std::vector<Rect> startCards;                 // the start cards as drawn (empty: not shown)
    Rect startEmpty, startNever, helpCard, tryButton, helpToggle;
    std::vector<std::pair<Rect, std::size_t>> chips;   // the help card's Next steps chips
    std::string hintLine, helpTitle;
    std::map<int, std::string> sentences, badges, liveLines;   // what each block showed under its title, its badge, its live line
    std::vector<std::pair<int, UI::Vec2>> grips;  // each comment frame's resize grip (frame index, where)
    std::vector<UI::Vec2> knotsDrawn;             // each knot as drawn
    std::vector<Rect> commentRects;               // each comment frame as drawn
    int resizeComment = -1;
    bool nodeMoved = false;                       // the block being dragged has moved (let go: it may go onto a wire)
    const okay::vs::NodeGraph* live = nullptr;    // the running copy of the shown graph (this frame), and the object it runs on
    std::string liveName;
    std::string keyWait;                          // the key field waiting for the next key press ("" none)
    char declName[64] = "", newStruct[64] = "", newField[64] = "";   // the saved values panel
    int declScope = 0;
    std::string declType = "Number", declMsg;
    std::size_t valueSig = 0;                     // the typed values' fingerprint (a change: the person edited a number)
    bool wiredThisFrame = false;
    std::map<std::string, Rect> fieldRects;       // where the Details pane's fields were drawn (FieldOnScreen: the tests click them)
    void markField(const std::string& id) {
        const UI::Vec2 a = UI::GetItemRectMin(), b = UI::GetItemRectMax();
        fieldRects[id] = Rect{a.x, a.y, b.x, b.y};
    }

    okay::editor::EditorState* ed() const { return cfg.editor ? cfg.editor() : nullptr; }
    std::string project() const;                  // the editor's project folder, else the app's folder
    bool overCanvasCard(float x, float y) const;  // the help card or the start cards take the pointer there
    void refreshLive();
    void closeMany(int keep);                     // Close Others (keep >= 0) / Close All (-1), asking first when one is changed
    void drawStartCards(float X, float Y, float W, float H, bool overlay);
    void drawHelpCard(bool modal);
    void drawHintBar(float X, float Y, float W, float H);
    void drawRecipeBox(float X, float Y, float W, float H);
    void drawTemplateBox(float X, float Y, float W, float H);
    void drawTabMenu();
    void drawCommentMenu();
    void drawConnectMenu();
    void drawOutline(float X, float Y, float W, float H, bool modal);
    void drawPaused();
    void drawBlockFields(vsed::VsEditNode& n, const vsed::VsDef& d, float W, bool modal);
    void drawSavedValues(float W, bool modal);
    void drawSteps(vsed::VsEditNode& n, const vsed::VsDef& d, float W);
    bool keyField(const std::string& id, std::string& value, float width);
    bool refSlot(const std::string& id, std::string& value, okay::vs::VsRefKind kind, bool defaultSelf, float width);
    bool choiceField(const std::string& id, std::string& value, vsed::VsChoiceKind kind, float width);
    bool quickField(vsed::VsEditNode& n, const okay::vs::QuickBlock& qb, int i, std::string& value, float width);
    std::vector<std::string> recipeNames() const;
    bool pickRecipe(std::size_t index);
    bool attachSelected();
    void toggleBreakpointOn(int id);   // a breakpoint on a step (said in words when it cannot go there)
    int menuBox(const std::string& id, float px, float py, const std::vector<std::string>& rows, bool& close);
    Rect app;                                     // the app's rectangle this frame (menus are kept inside it)
    std::map<std::string, float> menuScroll;      // each menu's scroll (pixels)
    Rect lastMenu;                                // the last menu drawn (tests)
    bool lastMenuScrolls = false;
    char pickQ[64] = "";                          // the object / file picker's search (emptied each time a picker opens)
    bool pickFocus = false;                       // the picker's search field takes the keyboard once it opens
    std::vector<std::string> pickRows;            // the picker's rows as last drawn (tests)
    bool connectFrom(int node, std::size_t row);
    bool AddNextStepAt(std::size_t index);
    bool TryBlock();
    void restoreVersion(const std::string& text);
    std::vector<std::string> problemLines();      // the checker's problems as sentences ("Error: ...")

    // ---- "Build it for me": OkayBuilder's page (VisualScriptAppBuilder.cpp, docs/design/okaybuilder.md 7) ----
    // The logic is the engine's (okay::vs::builder::Session, Analyze, Regenerate ...); the page draws it and makes each Apply one undo
    // step, with the parts it adds to the object paired to that step.
    bool builderBox = false;
    int builderStep = 0;                          // 0 what it should do, 1 the questions, 2 look before you build, 3 in this script
    okay::vs::builder::Session builder;           // the picks and answers (new parts)
    std::string builderSection;                   // a section whose answers are being changed ("" = new parts)
    std::map<std::string, std::string> changeAnswers;   // its answers while they are changed
    okay::vs::builder::SessionPreview preview;    // the last preview, and what it was made for
    okay::vs::builder::RegenResult regenPreview;
    std::string previewFor;
    std::string builderMsg;                       // what the last action did, or why it did nothing
    int builderMsgLevel = 0;
    std::vector<std::string> builderRows;         // the rows of the last change made from the page (Rebuild, Remove ...)
    std::vector<std::string> builderChecks;       // the checker's problems after Check
    char setupName[64] = "";
    struct PartStep {                             // the parts an Apply added to an object, paired with the graph's undo step
        int tab = -1;
        std::size_t depth = 0;                    // the tab's undo list size right after the step
        std::uint64_t object = 0;                 // GameObject::InstanceId
        std::vector<std::string> parts;
        std::vector<okay::Component*> added;      // the components that step added (removed by its Undo, added again by Redo)
        bool undone = false;
    };
    std::vector<PartStep> partSteps;
    void drawBuilderBox(float X, float Y, float W, float H);
    void drawBuilderPick(float w, float h);
    void drawBuilderQuestions(float w, float h);
    void drawBuilderPreview(float w, float h);
    void drawBuilderScript(float w, float h);
    void drawGraphSketch(const std::string& text, const std::set<int>& lit, float x, float y, float w, float h);
    bool questionField(const std::string& id, const okay::vs::builder::Question& q, std::string& value, float width);
    std::set<std::string> objectParts() const;    // the parts the selected object has (the editor), else none
    void openBuilder(int step);
    void refreshPreview();
    bool builderApply();
    bool builderSectionAction(const std::string& section, const std::string& action);
    bool builderChange(const std::string& name, const std::function<bool(vsed::VsEditGraph&)>& change);
    void pairParts(const std::vector<std::string>& parts);
    bool builderPlay();
    void undo();
    void redo();

    explicit Impl(Config c);
    // tabs and files (VisualScriptApp.cpp)
    vsed::VsEditState& st();
    std::string root() const;
    bool openFile(const std::string& path);
    bool saveTab(int index);
    bool saveTabAs(int index, const std::string& path);
    void close(int index);
    void requestClose(int index);
    void answerPrompt(int answer);
    void requestQuit();
    bool modalOpen() const { return openBox || saveAsBox || promptOpen || renameBox || recipeBox || templateBox || builderBox; }
    void note(const std::string& line, int level = 0);
    void saveSettings();
    void frame(float X, float Y, float W, float H);
    void shortcuts(bool modal);
    void drawMenu(float X, float Y, float W, float h);
    void drawTabs(float X, float Y, float W, float h, bool modal);
    void drawDetails(float X, float Y, float W, float H, bool modal);
    void drawSidePane(float X, float Y, float W, float H, bool modal);   // the Details and Blocks tabs on the right
    void drawPanel(float X, float Y, float W, float H, bool modal);
    void drawStatus(float X, float Y, float W, float h);
    void drawOpenBox(float X, float Y, float W, float H);
    void drawSaveAsBox(float X, float Y, float W, float H);
    void drawPrompt(float X, float Y, float W, float H);
    void drawRenameBox(float X, float Y, float W, float H);
    void drawDebugBar(float X, float Y, float W, float h);
    bool beginDialog(const std::string& id, float X, float Y, float W, float H, float bw, float bh, float& bx, float& by);
    void checkNow();
    std::vector<std::string> compareRows();
    // the canvas and the Add Block list (VisualScriptAppCanvas.cpp)
    void drawCanvas(float X, float Y, float W, float H, bool modal);
    void drawPalette(float X, float Y, float W, float H);
    void drawNodeMenu();
    std::vector<std::pair<std::string, std::string>> nodeMenuItems(int id);   // the block menu's (title, command) rows
    void runNodeMenu(int id, const std::string& command);
    bool editCustomNode(int id);
    bool makeCustomVersion(int id, const std::string& language);
    void followCustomNodes(bool rescan);   // the project's custom-node scripts: found, and reloaded when saved
    std::string lastScriptOpened;          // "path:line" of the last Edit node / Make a custom version
    double customScanAt = -1.0;
    void openPalette(float sx, float sy, float wx, float wy);
    void buildPalette();
    bool pickPalette(std::size_t index);
    void buildPaletteAll();
    void toggleFavourite(std::size_t index);
    void frameAll(bool selectionOnly);
    void fitBox(const std::vector<Rect>& boxes);   // the view that shows these stored-unit boxes on the canvas (Frame All's rules)
    float scale() const;
    UI::Vec2 toScreen(float wx, float wy) const;
    UI::Vec2 toWorld(float sx, float sy) const;
};

}  // namespace vsapp
