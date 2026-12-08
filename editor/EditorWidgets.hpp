#pragma once
// Shared editor widgets (EditorWidgets.cpp): the theme accent, component category
// tints, drawn toolbar icons, and the icon / search / toggle buttons.
#include "imgui.h"
#include "EditorLayoutMath.hpp"   // okay::edlayout::EditorSpacing: the editor's one spacing scale
#include <cstddef>

namespace oked {


// The current accent colour (the design's, or the person's from Edit > Appearance), for panels that tint their own widgets to
// match the theme (the highlight used on selections, buttons, checks, tabs, etc.).
ImVec4 AccentCol(float alpha = 1.0f);
// A category tint for a component header, from its label (physics, render, audio, UI, ...).
ImVec4 CategoryColor(const char* label);
// The icon family for a component header (0 dot, 1 square, 2 circle, 3 triangle, 4 diamond, 5 speaker, 6 ring).
int CategoryGlyph(const char* label);
// A button with an accent "pressed" look while `active` (toolbar toggles).
bool AccentToggleButton(const char* label, bool active, const ImVec2& size = ImVec2(0, 0));
// The editor's spacing for this frame (UI round 5: one 4 px scale times the UI scale; main.cpp sets it after NewFrame). Before the
// first frame (and in tests that draw editor panels without main.cpp) it is the 100% spacing for an 18 px font.
const okay::edlayout::EditorSpacing& EditorSpacingNow();
void SetEditorSpacing(const okay::edlayout::EditorSpacing& sp);
// A flat toolbar button (UI round 5): no box at rest, a soft lift under the pointer, a soft accent tint while `active` (the selected tool
// in a segment). The Scene toolbar and every IconButton use it.
bool FlatToggleButton(const char* label, bool active, const ImVec2& size = ImVec2(0, 0));
// A toolbar segment's backdrop: one soft rounded band behind the buttons of a group, `w` wide from the cursor, frame height. Draw it
// before the group's buttons.
void ToolbarSegment(float w);

// Drawn vector glyphs for compact toolbar buttons (the UI font has no icons).
enum class TbIcon { More, Plus, Move, Rotate, Scale, Global, Local, Snap, Frame, Search, Clear, Expand, Collapse, Sort, Folder, Grid, List,
                    // the Modeling window's page list (one per page) and its fold button
                    Star, Shapes, Steps, Spin, Bend, Brush, Sparkle, Import, PanelLeft };
void DrawTbIcon(ImDrawList* dl, TbIcon ic, ImVec2 c, float s, ImU32 col);
// Square icon button (frame height); accent-tinted while `active`. `tip` shows on hover.
bool IconButton(const char* id, TbIcon ic, const char* tip = nullptr, bool active = false);
// Icon button with the tool's name beside the icon (the Scene toolbar's "Toolbar labels" mode); same look and tooltip as IconButton.
bool IconLabelButton(const char* id, TbIcon ic, const char* label, const char* tip = nullptr, bool active = false);
// Plain buttons that always show a tooltip on hover: for the small remove (x), browse (...), step and arrow buttons.
bool TipButton(const char* tip, const char* label, const ImVec2& size = ImVec2(0, 0));
bool TipSmallButton(const char* tip, const char* label);
bool TipArrowButton(const char* tip, const char* id, ImGuiDir dir);
// A search field with a magnifier and a clear (x) button. `width` <= 0 fills the rest minus |width|.
bool SearchField(const char* id, char* buf, std::size_t bufSize, const char* hint, float width);
// Right-align the next `w` pixels of items on the current line.
void SameLineRight(float w);
// Combos sized from their longest choice (okaypanels::ComboFieldWidth, the editor's one rule), so a choice is never cut short
// ("Keep UI clea"). The returned width is for SetNextItemWidth (in OkayUI it covers the label too).
float FitComboWidth(const char* label, const char* const* items, int count);
bool FitCombo(const char* label, int* current, const char* const* items, int count);
bool FitCombo(const char* label, int* current, const char* zeroSeparatedItems);
// SameLine() when an item `w` wide still fits on this line (okaypanels::FitsOnLine); otherwise the next item starts a new row.
void SameLineIfFits(float w);
// The same with its own gap: SameLine(0, spacing) when an item `w` wide fits after that gap, else a new row.
void SameLineIfFits(float w, float spacing);
// A button's width for SameLineIfFits.
float ButtonWidth(const char* label, bool small = false);

// A size written for 100% at the editor's UI scale (the display's times Edit > Appearance > UI scale), in whole pixels
// (okay::edlayout::ScalePx). 0 and negative sizes ("automatic", "to the edge less this") pass through. For fixed widths and
// heights that must grow with the text (editor UI audit item 6).
float UiPx(float px);
// A negative item width "to the right edge less `roomPx`", with the room written for 100% and grown with the UI scale
// (okay::edlayout::EdgeLessPx; audit item 6a). At 100% it is -roomPx; the label or small button kept in that room no longer gets cut.
float UiEdgeLess(float roomPx);
// The first-use size of a big tool window (Animator, Behavior Tree, Dialogue), written for 100%: times the UI scale, inside the editor's
// window, never under the 100% size (okay::edlayout::FirstUseWindowSize; UI round 14, audit item 57). At 100% exactly w100 x h100.
void SetFirstUseToolWindowSize(float w100, float h100);
// A dialog's width written for 100% (one set every frame, as the Project Upgrade dialogs do): times the UI scale, inside the editor's
// window less 48 px, never under the 100% width (FirstUseWindowSize's rule; UI round 18, audit item 69). At 100% exactly w100.
float UiDialogWidth(float w100);

// ---- Forms: the Inspector's one look ---------------------------------------------------------------------------
// A plain form in another window (Items, Loot & Recipes; Weapons; Navigation's bake settings) laid out as the Inspector lays out its
// fields (editor UI round 17, audit item 66): the same row spacing, field padding and label column, all from
// okay::edlayout::ComputeInspectorMetrics for the room left on this row. Each labelled field that starts a row puts its label in a
// column on the left (cut with "..." when longer, the whole label in its tooltip) and its box after it, so the boxes line up; a form
// too narrow for both side by side puts each label on its own line above its box, which takes the whole row (UI round 21; before, it
// kept the plain layout with labels after the boxes). Pushes four style values: always pair it with
// PopInspectorForm(). Returns the label column's width (0 when the form is too narrow for one); `metrics`, when given, gets the
// numbers it used (the Inspector itself calls this and reads its value width and section gap from them). UI round 20: a window whose
// labels are long gets a wider column (okay::edlayout::GrowLabelColumn: at most half the width), so they show whole where they can.
float PushInspectorForm(okay::edlayout::InspectorMetrics* metrics = nullptr);
void PopInspectorForm();
// A hand-made row's label (a field drawn by a helper that takes no label, such as an asset slot): in a form's label column it is
// drawn in the column and the field starts where the other boxes start; in a narrow form (labels above, UI round 21) it is on its own
// line and the field goes under it; without either it is followed by the field on the same line, as before (UI round 18). Call it,
// then draw the field.
void FormLabel(const char* text);

// A check box in a form (UI round 19): one whose words fit the label column is OkayUI's column check box (words in the column, the box
// after them, as in the Inspector); one whose words are a sentence too long for the column ("Also create a .zip next to the folder")
// puts its box where the other boxes start and its words after it, whole, instead of cutting them with "...". Outside a form, after
// SameLine or with no column: a plain check box.
bool FormCheckbox(const char* label, bool* value);

// A file or folder path in the dim text colour on one line, then `suffix` (UI round 20, audit item 74): a path too long for the
// room left on the line is shortened in the middle ("C:/Users/.../Content/items.okayitems", okay::edlayout::ShortenMiddle) and shows
// whole in a tooltip on hover. `suffix` (such as "    unsaved") is never cut.
void PathTextDisabled(const std::string& path, const char* suffix = "");

// ---- Empty panels and lists ------------------------------------------------------------------------------------
// One look for a panel or a list with nothing in it (editor UI audit item 10; before, three looks were mixed: this centred one,
// grey text in the top-left corner, and grey text with hand-made line breaks). The title in a soft text colour, an optional
// hint under it (dimmer, wrapped to the width, each line centred) and an optional button under that. Returns true when the
// button was clicked. Flags:
//   EmptyState_Fill: the block sits a third of the way down the rest of the area (a panel, or a list in a child of its own);
//                    without it the block starts where the cursor is (a list with more under it).
//   EmptyState_Mark: a small drawn diamond above the title (the Hierarchy's and the Inspector's).
// The line breaks and the place are okay::edlayout::WrapWords / EmptyStateTop (editor/EditorLayoutMath.hpp, unit tested).
enum EmptyStateFlags { EmptyState_None = 0, EmptyState_Fill = 1, EmptyState_Mark = 2 };
bool EmptyState(const char* title, const char* hint = nullptr, const char* action = nullptr, int flags = EmptyState_Fill);

// ---- Controls with a state you can see -------------------------------------------------------------------------
// An on / off switch drawn as a button with a check box inside it: the box is empty and outlined when off, filled with
// the accent colour and a tick when on, so the state reads at a glance (a plain checkbox in this theme looked like an
// empty square). Click anywhere on it to flip `*v`. Returns true when it changed. `tip` shows on hover.
bool ToggleChip(const char* label, bool* v, const char* tip = nullptr);
float ToggleChipWidth(const char* label);   // the width ToggleChip takes (for toolbar planning)
// A button that clearly looks off when it cannot be used: when `enabled` it is a normal filled button with bright text;
// when not, it has no fill, a faint outline and dimmed text, and cannot be clicked. `tip` (enabled) / `whyNot`
// (disabled) show on hover.
bool StateButton(const char* label, bool enabled, const ImVec2& size, const char* tip = nullptr, const char* whyNot = nullptr);
// The editor's dropdown: the chevron inside the box, the same look as the launcher's (shared/ImGuiDropdown.hpp).
// Same arguments as ImGui::BeginCombo; close with ImGui::EndCombo.
bool BeginDropdown(const char* label, const char* preview, int flags = 0);
// Tabs that show which one is open: the open tab is filled with the accent colour and white text, the others are
// plain buttons. Wrap ImGui::BeginTabBar ... EndTabBar in these.
void PushClearTabColors();
void PopClearTabColors();

} // namespace oked
