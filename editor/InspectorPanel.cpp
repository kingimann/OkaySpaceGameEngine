#include "InspectorPanel.hpp"
#include "EditUndo.hpp"
#include "EditorWidgets.hpp"
#include "ConsolePanel.hpp"
#include "InspectorModel.hpp"
#include "PrefabEdit.hpp"
#include "MainShared.hpp"   // SaveSettings: the Advanced sections' open state is kept in the settings file
#include "okay/Scene/DisplayNames.hpp"
#include <deque>
#include "imgui_internal.h"
#include "InspectorPanelModel.hpp"   // InspFitText: a label cut to the label column
#include "EditorLayoutMath.hpp"       // TextFitsBox: the axis tag in a narrow number box
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_set>

using namespace okay;

namespace oked {

namespace {

okay::editor::EditorState* s_ed = nullptr;
const okay::Component* s_markComp = nullptr;   // the component whose fields are being drawn (SetTipComponent)

std::string LowerS(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool StartsWith(const char* s, const char* prefix) { return std::strncmp(s, prefix, std::strlen(prefix)) == 0; }

// Is this window one whose widgets edit the scene (or a popup / child opened from one)? The Inspector and
// Hierarchy, and the panels that write into the scene too: Lighting (scene settings), Material, the Animation
// tab and Custom Actions. Panels with an undo of their own (Modeling, Timeline, the script editors, the Project
// panel ...) stay out, so one edit never lands on two stacks.
bool InEditorWindow(const ImGuiWindow* w) {
    for (; w; w = w->ParentWindow)
        if (StartsWith(w->Name, "Inspector") || StartsWith(w->Name, "Hierarchy") || StartsWith(w->Name, "Lighting") ||
            StartsWith(w->Name, "Material") || StartsWith(w->Name, "Animation") || StartsWith(w->Name, "Custom Actions"))
            return true;
    return false;
}

const char* LabelEnd(const char* label) { return ImGui::FindRenderedTextEnd(label); }

bool g_ledLabel = false;   // PropertyField drew the label in the label column: FieldLabel draws none

// The label to the right of a widget, in the Inspector's usual style.
void FieldLabel(const char* label, const char* tooltip) {
    if (g_ledLabel) return;
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(label, LabelEnd(label));
    if (tooltip && *tooltip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
}

} // namespace

bool LeadLabel(const char* label, const char* tooltip) {
    const float col = OkayUI::LabelColumnWidth();
    if (col <= 0.0f || !label) return false;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float rowW = ImGui::GetContentRegionAvail().x;
    const std::string vis(label, LabelEnd(label));
    const std::string shown = okaypanels::InspFitText(vis.c_str(), col - ImGui::GetStyle().ItemInnerSpacing.x,
                                                      [](const char* t) { return ImGui::CalcTextSize(t).x; });
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(shown.c_str());
    if (ImGui::IsItemHovered()) {
        if (tooltip && *tooltip) ImGui::SetTooltip("%s", tooltip);
        else if (shown != vis) ImGui::SetTooltip("%s", vis.c_str());   // the whole label when it was cut
    }
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(start.x + col, ImGui::GetCursorScreenPos().y));
    ImGui::PushItemWidth(std::max(30.0f, rowW - col));
    return true;
}

namespace {

void DropOutline(bool compatible, bool over) {
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const ImU32 col = compatible ? ImGui::GetColorU32(AccentCol(over ? 1.0f : 0.7f)) : IM_COL32(220, 90, 80, over ? 255 : 150);
    ImGui::GetWindowDrawList()->AddRect(mn, mx, col, 3.0f, 0, over ? 2.5f : 1.5f);
}

// Draws a small "x" inside the right end of a field frame; true when clicked.
bool ClearButton(const char* id) {
    const float fh = ImGui::GetFrameHeight();
    ImGui::SameLine(0, 2.0f);
    const bool hit = ImGui::Button(id, ImVec2(fh, fh));
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
    const float r = fh * 0.17f;
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, 1.5f);
    dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col, 1.5f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear");
    return hit;
}

} // namespace

// ---- Undo for every field ---------------------------------------------------------------------------------

void WatchEditUndo(okay::editor::EditorState& ed) {
    static EditUndo u;
    static ImGuiID lastActive = 0;   // the widget being edited: the same widget edited again joins the step
    s_ed = &ed;
    if (ed.isPlaying()) { if (u.IsOpen()) u.Cancel(); return; }   // Play changes are thrown away anyway
    ImGuiContext& g = *GImGui;
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right);
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    const bool activeMine = g.ActiveId != 0 && InEditorWindow(g.ActiveIdWindow);
    if (!u.IsOpen()) {
        // The picture is taken on the press, before the widget changes anything.
        // (In a huge scene the extra picture on every click would be felt: then only a pressed widget starts one.)
        const bool bigScene = ed.scene().Objects().size() > 8000;
        if ((clicked && !bigScene && InEditorWindow(g.HoveredWindow)) || activeMine) { u.Begin(ed); lastActive = 0; }
    } else if (!down && !activeMine) {
        u.End(ed, lastActive);
    }
    if (u.IsOpen() && activeMine) lastActive = g.ActiveId;
}

// ---- Reference fields -----------------------------------------------------------------------------------

void HighlightAssetDrop(const char* kind) {
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    if (!pl || !pl->IsDataType("ASSET_PATH") || !pl->Data) return;
    const bool ok = AssetKindAccepts(kind ? kind : "", (const char*)pl->Data);
    DropOutline(ok, ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
}

namespace {

// The picker popup shared by file fields. `value` is changed on a pick. True when it was.
bool AssetPickerPopup(const char* popupId, std::string& value, const char* kind, const std::string& projectDir) {
    bool changed = false;
    static std::vector<std::string> files;
    static std::string root;
    static char filter[96] = "";
    ImGui::SetNextWindowSizeConstraints(ImVec2(320, 120), ImVec2(520, 420));
    if (ImGui::BeginPopup(popupId)) {
        if (ImGui::IsWindowAppearing()) {
            filter[0] = '\0';
            std::error_code ec;
            root = projectDir;
            const std::filesystem::path assets = std::filesystem::path(projectDir) / "Assets";
            files = ListAssetsOfKind(std::filesystem::is_directory(assets, ec) ? assets.string() : projectDir, kind);
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##find", "Search files...", filter, sizeof(filter));
        const std::string needle = LowerS(filter);
        if (ImGui::Selectable("None", value.empty())) { value.clear(); changed = true; ImGui::CloseCurrentPopup(); }
        ImGui::Separator();
        ImGui::BeginChild("##files", ImVec2(0, oked::UiPx(260.0f)));
        int shown = 0;
        for (const std::string& f : files) {
            std::string rel = f;
            if (!root.empty() && f.rfind(root, 0) == 0) rel = f.substr(root.size() + (f.size() > root.size() && (f[root.size()] == '/' || f[root.size()] == '\\') ? 1 : 0));
            if (!needle.empty() && LowerS(rel).find(needle) == std::string::npos) continue;
            if (++shown > 400) { ImGui::TextDisabled("...type to narrow the list"); break; }
            if (ImGui::Selectable(rel.c_str(), f == value)) { value = f; changed = true; ImGui::CloseCurrentPopup(); }
        }
        if (shown == 0) ImGui::TextDisabled(projectDir.empty() ? "Open a project to pick files." : "No matching files in this project.");
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    return changed;
}

} // namespace

bool AssetField(const char* label, std::string& value, const char* kind, const std::string& projectDir,
                bool mixed, const char* tooltip) {
    bool changed = false;
    ImGui::PushID(label);
    const float fh = ImGui::GetFrameHeight();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    float w = ImGui::CalcItemWidth();
    const bool hasValue = !mixed && !value.empty();
    if (hasValue) w -= fh + 2.0f;
    std::string shown = mixed ? "Mixed" : value.empty() ? std::string("None") : std::filesystem::path(value).filename().string();
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    if (value.empty() || mixed) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (ImGui::Button((shown + "###asset").c_str(), ImVec2(std::max(40.0f, w), fh))) ImGui::OpenPopup("##pick");
    if (value.empty() || mixed) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nDrop a file from the Project panel here, or click to pick one.",
                                                  hasValue ? value.c_str() : (tooltip && *tooltip ? tooltip : "No file"));
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    if (pl && pl->IsDataType("ASSET_PATH") && pl->Data)
        DropOutline(AssetKindAccepts(kind, (const char*)pl->Data), ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("ASSET_PATH", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
            const std::string path((const char*)p->Data);
            if (AssetKindAccepts(kind, path) && p->IsDelivery()) { value = path; changed = true; }
        }
        ImGui::EndDragDropTarget();
    }
    if (hasValue && ClearButton("##clear")) { value.clear(); changed = true; }
    if (AssetPickerPopup("##pick", value, kind, projectDir)) changed = true;
    (void)spacing;
    FieldLabel(label, tooltip);
    ImGui::PopID();
    return changed;
}

bool ObjectField(const char* label, std::string& guid, okay::Scene& scene, bool mixed, const char* tooltip) {
    bool changed = false;
    ImGui::PushID(label);
    const float fh = ImGui::GetFrameHeight();
    GameObject* cur = (mixed || guid.empty()) ? nullptr : scene.FindByGuid(guid);
    const bool hasValue = !mixed && !guid.empty();
    float w = ImGui::CalcItemWidth();
    if (hasValue) w -= fh + 2.0f;
    std::string shown = mixed ? "Mixed" : guid.empty() ? std::string("None") : cur ? cur->name : std::string("(missing object)");
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    const bool dim = guid.empty() || mixed || !cur;
    if (dim) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (ImGui::Button((shown + "###obj").c_str(), ImVec2(std::max(40.0f, w), fh))) ImGui::OpenPopup("##pickobj");
    if (dim) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\nDrag an object from the Hierarchy here, or click to pick one.", cur ? cur->Path().c_str() : "No object");
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    if (pl && pl->IsDataType("GO_PTR")) DropOutline(true, ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("GO_PTR")) {
            GameObject* g = *(GameObject**)p->Data;
            if (g && g->Guid() != guid) { guid = g->Guid(); changed = true; }
        }
        ImGui::EndDragDropTarget();
    }
    if (hasValue && ClearButton("##clear")) { guid.clear(); changed = true; }
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 120), ImVec2(480, 420));
    if (ImGui::BeginPopup("##pickobj")) {
        static char filter[96] = "";
        if (ImGui::IsWindowAppearing()) { filter[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##find", "Search objects...", filter, sizeof(filter));
        const std::string needle = LowerS(filter);
        if (ImGui::Selectable("None", guid.empty())) { guid.clear(); changed = true; ImGui::CloseCurrentPopup(); }
        ImGui::Separator();
        ImGui::BeginChild("##objs", ImVec2(0, oked::UiPx(260.0f)));
        int shown2 = 0;
        for (const auto& up : scene.Objects()) {
            GameObject* g = up.get();
            if (!g || g->transient) continue;
            if (!needle.empty() && LowerS(g->name).find(needle) == std::string::npos) continue;
            if (++shown2 > 400) { ImGui::TextDisabled("...type to narrow the list"); break; }
            ImGui::PushID(g);
            if (ImGui::Selectable(g->name.c_str(), g->Guid() == guid)) { guid = g->Guid(); changed = true; ImGui::CloseCurrentPopup(); }
            if (g->transform && g->transform->Parent()) {
                ImGui::SameLine();
                ImGui::TextDisabled("in %s", g->transform->Parent()->gameObject->name.c_str());
            }
            ImGui::PopID();
        }
        if (shown2 == 0) ImGui::TextDisabled("No matching objects.");
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    FieldLabel(label, tooltip);
    ImGui::PopID();
    return changed;
}

// A drop-down arrow on the right of the last item (a text box holding a path): click it, or right-click the box, for the file picker.
bool AssetPathPicker(std::string& value, const char* kind) {
    bool changed = false;
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const bool boxHot = ImGui::IsItemHovered();
    const bool over = boxHot && ImGui::IsMouseHoveringRect(ImVec2(mx.x - 22.0f, mn.y), mx, false);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(over ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    {   // a small drop-down arrow: "choose from a list"
        const float cx = mx.x - 12.0f, cy = (mn.y + mx.y) * 0.5f;
        dl->AddLine(ImVec2(cx - 4.0f, cy - 2.0f), ImVec2(cx, cy + 2.0f), col, 1.6f);   // a chevron (the design's arrow)
        dl->AddLine(ImVec2(cx, cy + 2.0f), ImVec2(cx + 4.0f, cy - 2.0f), col, 1.6f);
    }
    if (over) ImGui::SetTooltip("Choose a file from the project (or right-click)");
    static bool wantPicker = false;
    // Each field its own menu and picker: they all used one id ("##pathpick"), so opening one opened every path field's menu at once
    // (the Mesh Renderer's six showed "Choose from project... / Clear" six times, and as many search boxes in the picker; seen while
    // porting the Mesh Renderer to OkayUI, docs/own_ui_toolkit.md section 15).
    ImGui::PushID(&value);
    ImGui::PushID("##pathpick");
    if (boxHot && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) {
        ImGui::ClearActiveID();
        ImGui::OpenPopup("##menu");
    }
    if (ImGui::BeginPopup("##menu")) {
        if (ImGui::MenuItem("Choose from project...")) wantPicker = true;
        if (ImGui::MenuItem("Clear", nullptr, false, !value.empty())) { value.clear(); changed = true; }
        ImGui::EndPopup();
    }
    if (wantPicker) { wantPicker = false; ImGui::OpenPopup("##pickfile"); }
    if (AssetPickerPopup("##pickfile", value, kind ? kind : "", s_ed ? s_ed->projectDir() : std::string())) changed = true;
    ImGui::PopID();
    ImGui::PopID();
    return changed;
}

// ---- One property, any number of objects -----------------------------------------------------------------------

namespace {

float DragSpeed(const PropertyDesc& d, float cur) {
    if (d.step > 0.0) return (float)d.step;
    if (d.hasRange && d.rangeMax > d.rangeMin) return (float)((d.rangeMax - d.rangeMin) / 300.0);
    return std::max(0.01f, std::fabs(cur) * 0.01f);
}

// n floats in one row, each scrubbable and each able to say "mixed" on its own. Returns the mask of the parts edited.
unsigned FloatRow(const char* id, float* v, int n, const std::vector<bool>& mixedAxis, const PropertyDesc& d, const char* const* tags) {
    unsigned edited = 0;
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const float total = ImGui::CalcItemWidth();
    const float each = std::max(24.0f, (total - spacing * (n - 1)) / (float)n);
    ImGui::PushID(id);
    for (int i = 0; i < n; ++i) {
        if (i) ImGui::SameLine(0, spacing);
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(each);
        const bool mx = i < (int)mixedAxis.size() && mixedAxis[(std::size_t)i];
        // UI round 8: at 150% in a narrow Inspector "X 1.000" did not fit its box and showed as "X 1.00(". When the tag and the number
        // do not fit (EditorLayoutMath.hpp TextFitsBox), the box shows the number alone and a thin bar in the axis colour on its left
        // says which axis it is (as the Transform rows do). Rows that fit, every one at 100% in the usual Inspector, are unchanged.
        char shown[48];
        if (mx) std::snprintf(shown, sizeof(shown), "%s -", tags[i]);
        else std::snprintf(shown, sizeof(shown), "%s %.3f", tags[i], v[i]);
        const bool tagFits = okay::edlayout::TextFitsBox(ImGui::CalcTextSize(shown).x, each, ImGui::GetStyle().FramePadding.x, oked::UiPx(3.0f));
        char fmt[24];
        if (tagFits) std::snprintf(fmt, sizeof(fmt), mx ? "%s -" : "%s %%.3f", tags[i]);
        else std::snprintf(fmt, sizeof(fmt), "%s", mx ? "-" : "%.3f");
        const float mn = d.hasRange ? (float)d.rangeMin : 0.0f, mxv = d.hasRange ? (float)d.rangeMax : 0.0f;
        if (ImGui::DragFloat("##f", &v[i], DragSpeed(d, v[i]), mn, mxv, fmt, d.hasRange ? ImGuiSliderFlags_AlwaysClamp : 0)) edited |= 1u << i;
        if (!tagFits) {
            static const ImU32 kAxisCols[4] = {IM_COL32(224, 84, 84, 255), IM_COL32(122, 196, 122, 255), IM_COL32(88, 148, 232, 255),
                                               IM_COL32(170, 170, 178, 255)};
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            const float bw = std::max(2.0f, std::round(oked::UiPx(2.0f)));
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x, a.y), ImVec2(a.x + bw, b.y), kAxisCols[i & 3]);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tags[i]);
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    return edited;
}

} // namespace

// Draws one property of the component `typeName` (index `idx`) on all `targets`. True when something was written.
static bool PropertyField(okay::editor::EditorState& ed, const std::vector<GameObject*>& targets,
                          const std::string& typeName, int idx, const PropertyDesc& d) {
    const FieldState st = ReadField(targets, typeName, idx, d);
    if (st.have == 0) return false;
    const std::string label = PlainFieldLabel(d, InspectorTechnicalNames());   // the plain label from the display names table
    const std::string tipText = PlainFieldTooltip(typeName, d);
    const char* tip = tipText.c_str();
    const bool mixed = st.mixed;
    bool wrote = false;
    ImGui::PushID(d.name.c_str());
    const bool ro = d.IsReadOnly();
    if (ro) ImGui::BeginDisabled();
    // the label in the Inspector's label column (a check box puts its own there): the field after it, no label after the field
    const bool led = d.type != PropertyType::Bool && LeadLabel(label.c_str(), tip);
    g_ledLabel = led;
    switch (d.type) {
        case PropertyType::Bool: {
            bool b = st.value.AsBool();
            if (mixed) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
            if (ImGui::Checkbox(label.c_str(), &b)) wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeBool(b)) > 0;
            if (mixed) ImGui::PopItemFlag();
            if (*tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
            break;
        }
        case PropertyType::Int: {
            int v = (int)st.value.AsInt();
            const int mn = d.hasRange ? (int)d.rangeMin : 0, mxv = d.hasRange ? (int)d.rangeMax : 0;
            if (ImGui::DragInt("##v", &v, d.step > 0.0 ? (float)d.step : 0.2f, mn, mxv, mixed ? "-" : "%d", d.hasRange ? ImGuiSliderFlags_AlwaysClamp : 0))
                wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeInt(v)) > 0;
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::Float: {
            float v = st.value.AsFloat();
            const float mn = d.hasRange ? (float)d.rangeMin : 0.0f, mxv = d.hasRange ? (float)d.rangeMax : 0.0f;
            if (!d.autoText.empty()) {
                // A number where below 0 means "worked out for you" (a Mesh Renderer's Roughness: -1 is from the shininess). It shows the
                // word ("Auto"), not "-1.000"; a drag or a typed number (Ctrl+click) sets a real value, and the Auto button goes back.
                const okaypanels::AutoNumberView av = okaypanels::AutoNumberFor(v, mixed, mn, mxv);
                const char* word = d.autoText.c_str();
                const float gap = ImGui::GetStyle().ItemInnerSpacing.x, btnW = oked::ButtonWidth(word, true);
                const bool withButton = !av.isAuto && !mixed;
                const float fieldW = ImGui::CalcItemWidth();
                ImGui::SetNextItemWidth(withButton ? std::max(oked::UiPx(40.0f), fieldW - btnW - gap) : fieldW);
                float shown = av.shown;
                if (ImGui::DragFloat("##v", &shown, DragSpeed(d, shown), av.min, av.max, mixed ? "-" : (av.isAuto ? word : "%.3f"),
                                     d.hasRange ? ImGuiSliderFlags_AlwaysClamp : 0))
                    wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeFloat(okaypanels::AutoNumberWrite(shown, av))) > 0;
                if (av.isAuto && ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s: worked out for you.%s%s\nDrag, or Ctrl+click and type a number, to set it yourself.", word, *tip ? "\n" : "", tip);
                if (withButton) {
                    ImGui::SameLine(0, gap);
                    if (ImGui::SmallButton((std::string(word) + "##auto").c_str()))
                        wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeFloat((float)d.autoValue)) > 0 || wrote;
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to %s: let the editor work it out again.%s%s", word, *tip ? "\n" : "", tip);
                }
                FieldLabel(label.c_str(), tip);
                break;
            }
            if (ImGui::DragFloat("##v", &v, DragSpeed(d, v), mn, mxv, mixed ? "-" : "%.3f", d.hasRange ? ImGuiSliderFlags_AlwaysClamp : 0))
                wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeFloat(v)) > 0;
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::String: {
            char buf[512];
            std::snprintf(buf, sizeof(buf), "%s", mixed ? "" : st.value.AsString().c_str());
            bool edited;
            if (d.multiline) edited = ImGui::InputTextMultiline("##v", buf, sizeof(buf), ImVec2(ImGui::CalcItemWidth(), ImGui::GetTextLineHeight() * 4.0f));
            else { ImGui::SetNextItemWidth(ImGui::CalcItemWidth()); edited = ImGui::InputTextWithHint("##v", mixed ? "Mixed" : "", buf, sizeof(buf)); }
            if (edited) wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeString(buf)) > 0;
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::Vec2:
        case PropertyType::Vec3:
        case PropertyType::Vec4: {
            static const char* tags[4] = {"X", "Y", "Z", "W"};
            float v[4] = {0, 0, 0, 0};
            const int n = PropertyTypeComponentCount(d.type);
            if (d.type == PropertyType::Vec2) { Vec2 a = st.value.AsVec2(); v[0] = a.x; v[1] = a.y; }
            else if (d.type == PropertyType::Vec3) { Vec3 a = st.value.AsVec3(); v[0] = a.x; v[1] = a.y; v[2] = a.z; }
            else { Vec4 a = st.value.AsVec4(); v[0] = a.x; v[1] = a.y; v[2] = a.z; v[3] = a.w; }
            const unsigned m = FloatRow("v", v, n, st.axisMixed, d, tags);
            if (m) {
                PropertyValue nv = d.type == PropertyType::Vec2 ? PropertyValue::MakeVec2({v[0], v[1]})
                                 : d.type == PropertyType::Vec3 ? PropertyValue::MakeVec3({v[0], v[1], v[2]})
                                 : PropertyValue::MakeVec4({v[0], v[1], v[2], v[3]});
                wrote = WriteFieldAxes(targets, typeName, idx, d, nv, m) > 0;
            }
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::Quat: {   // shown as angles in degrees, like the Transform's Rotation
            static const char* tags[3] = {"X", "Y", "Z"};
            const Vec3 e0 = st.value.AsQuat().ToEuler();
            float v[3] = {e0.x, e0.y, e0.z};
            PropertyDesc dd = d; dd.hasRange = false; dd.step = 1.0;
            std::vector<bool> none(3, mixed);
            const unsigned m = FloatRow("q", v, 3, none, dd, tags);
            if (m) wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeQuat(Quat::Euler(Vec3{v[0], v[1], v[2]}))) > 0;
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::Color: {
            Color c = st.value.AsColor();
            float f[4] = {c.r, c.g, c.b, c.a};
            ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
            if (ImGui::ColorEdit4("##v", f, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf)) {
                unsigned m = 0;
                const float old[4] = {c.r, c.g, c.b, c.a};
                for (int i = 0; i < 4; ++i) if (f[i] != old[i]) m |= 1u << i;
                wrote = WriteFieldAxes(targets, typeName, idx, d, PropertyValue::MakeColor(Color{f[0], f[1], f[2], f[3]}), m) > 0;
            }
            if (mixed && ImGui::IsItemHovered()) ImGui::SetTooltip("The selected objects differ. Changing one part sets it on all of them.");
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::Enum: {
            const int cur = st.value.AsEnum();
            const char* preview = mixed ? "Mixed" : (cur >= 0 && cur < (int)d.enumOptions.size()) ? d.enumOptions[(std::size_t)cur].c_str() : "?";
            ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
            if (ImGui::BeginCombo("##v", preview)) {
                for (int i = 0; i < (int)d.enumOptions.size(); ++i)
                    if (ImGui::Selectable(d.enumOptions[(std::size_t)i].c_str(), !mixed && i == cur))
                        wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeEnum(i, d.enumOptions[(std::size_t)i])) > 0;
                ImGui::EndCombo();
            }
            FieldLabel(label.c_str(), tip);
            break;
        }
        case PropertyType::AssetPath: {
            std::string p = st.value.AsString();
            if (AssetField(label.c_str(), p, d.assetKind.c_str(), ed.projectDir(), mixed, tip))
                wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeAssetPath(p)) > 0;
            break;
        }
        case PropertyType::ObjectRef: {
            std::string g = st.value.AsString();
            if (ObjectField(label.c_str(), g, ed.scene(), mixed, tip))
                wrote = WriteField(targets, typeName, idx, d, PropertyValue::MakeObjectRef(g)) > 0;
            break;
        }
        default: break;
    }
    if (led) ImGui::PopItemWidth();
    g_ledLabel = false;
    PrefabFieldMark(PrettyName(d.name).c_str());   // a prefab instance's overridden property (matched by the property's own name)
    if (ro) ImGui::EndDisabled();
    ImGui::PopID();
    if (wrote) ed.dirty = true;
    return wrote;
}

// ---- The card for components without their own Inspector ------------------------------------------------------------

static bool s_headerDrawn = false;
static bool s_registryHeader = false;   // DrawFallbackInspector is drawing the header: it splits its own fields
void BeginInspectorFrame() { s_headerDrawn = false; }

void DrawFallbackInspector(okay::editor::EditorState& ed, okay::GameObject* go, okay::Component* comp,
                           okay::Component*& toRemove, float cursorYBefore, CompHeaderFn header) {
    if (!go || !comp || comp == go->transform) return;
    if (ImGui::GetCursorPosY() != cursorYBefore) return;           // a hand-written Inspector drew it
    auto info = PropertyRegistry::FindFor(*comp);
    if (!info || info->properties.empty()) return;
    const bool playing = ed.isPlaying();
    const FieldSplit split = SplitFields(*info, playing);   // Basic settings, then the closed Advanced section
    if (split.basic.empty()) return;
    const std::vector<const PropertyDesc*>& shown = split.basic;
    if (std::getenv("OKAY_DBG_FALLBACK")) { static std::unordered_set<std::string> seen; if (seen.insert(info->name).second) std::fprintf(stderr, "FALLBACK %s\n", info->name.c_str()); }
    s_registryHeader = true;   // this card splits its own fields: CompHeader must not add the hand-written split
    const bool headerOpen = header(PrettyName(info->name).c_str(), comp, &toRemove, true);
    s_registryHeader = false;
    if (!headerOpen) return;
    if (!info->description.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.7f, 0.75f, 1.0f)); ImGui::TextWrapped("%s", info->description.c_str()); ImGui::PopStyleColor(); }
    std::vector<GameObject*> targets;
    const int idx = ComponentIndexOf(*go, *comp);
    for (GameObject* g : ed.MultiSelection()) if (g) targets.push_back(g);
    if (std::find(targets.begin(), targets.end(), go) == targets.end()) targets = {go};
    int have = 0;
    for (GameObject* g : targets) if (PropertyRegistry::GetProperty(*g, ComponentPath(info->name, idx) + "." + shown[0]->name).IsValid()) ++have;
    SetTipComponent(comp);   // which component the per-property prefab marks belong to
    if (have > 1) ImGui::TextDisabled("Editing %d selected objects", have);
    auto drawList = [&](const std::vector<const PropertyDesc*>& list) {
        std::string group;
        for (const PropertyDesc* d : list) {
            if (d->group != group) {
                group = d->group;
                if (!group.empty()) ImGui::SeparatorText(group.c_str());
            }
            PropertyField(ed, targets, info->name, idx, *d);
        }
    };
    drawList(shown);
    if (split.HasAdvanced() && AdvancedToggle(info->name, (int)split.advanced.size())) drawList(split.advanced);
    ImGui::Spacing();
}

// ---- Plain names, Basic settings and the Advanced section (words: okay/Scene/DisplayNames.hpp) -------------------------

bool& InspectorTechnicalNames() { static bool on = false; return on; }

bool AdvancedToggle(const std::string& typeName, int count) {
    AdvancedOpenState& st = AdvancedOpen();
    const bool was = st.IsOpen(typeName);
    char text[96];
    if (count > 0) std::snprintf(text, sizeof text, "Advanced (%d more)###adv_%s", count, typeName.c_str());
    else std::snprintf(text, sizeof text, "Advanced (all settings)###adv_%s", typeName.c_str());
    ImGui::SetNextItemOpen(was, ImGuiCond_Always);
    // UI round 5: a quiet row (the secondary text colour, no fill) so it does not compete with the fields above it
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool open = ImGui::TreeNodeEx(text, ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) {
        const okay::displaynames::EditorWord* w = okay::displaynames::FindWord("Advanced");
        ImGui::SetTooltip("%s", w ? w->tooltip.c_str() : "Settings most games never change.");
    }
    if (open != was) { st.Set(typeName, open); SaveSettings(); }   // remembered per part type, also after a restart
    return open;
}

std::string PartHeaderTitle(const okay::Component* comp, const char* label) {
    if (!comp) return label ? label : "";
    auto info = PropertyRegistry::FindFor(*comp);
    const std::string type = info ? info->name : std::string();
    // the plain name, keeping what the drawer's label says about this object ("Script (Door)", "Hit reaction (upper body)")
    return okay::displaynames::HeaderTitle(type, label ? label : "", InspectorTechnicalNames());
}

std::string PartHeaderTip(const okay::Component* comp, const char* label) {
    if (!comp) return {};
    auto info = PropertyRegistry::FindFor(*comp);
    const okay::displaynames::ComponentWords* w = info ? okay::displaynames::ForType(info->name) : nullptr;
    if (!w && label) w = okay::displaynames::ForAnyName(label);
    return okay::displaynames::HeaderTooltip(w ? w->type : (info ? info->name : std::string()));
}

bool PartBodyGate(okay::Component* comp) {
    if (s_registryHeader || !comp || !s_ed || !comp->gameObject) return true;   // the registry card splits its own fields
    auto info = PropertyRegistry::FindFor(*comp);
    if (!info || !SplitsHandWrittenPanel(*info)) return true;                  // drawn as before
    const FieldSplit split = SplitFields(*info, s_ed->isPlaying());
    if (AdvancedOpen().IsOpen(info->name)) { AdvancedToggle(info->name, 0); return true; }   // open: the whole panel
    std::vector<GameObject*> targets;
    for (GameObject* g : s_ed->MultiSelection()) if (g) targets.push_back(g);
    if (std::find(targets.begin(), targets.end(), comp->gameObject) == targets.end()) targets = {comp->gameObject};
    const int idx = ComponentIndexOf(*comp->gameObject, *comp);
    ImGui::PushID("basic");
    for (const PropertyDesc* d : split.basic) PropertyField(*s_ed, targets, info->name, idx, *d);
    ImGui::PopID();
    SetTipComponent(comp);
    return AdvancedToggle(info->name, 0);   // closed: the hand-written panel stays folded away
}

// ---- Tooltips and mixed values for hand-written Inspectors ------------------------------------------------------------------

namespace { std::string s_tipType; }

void SetTipComponent(const okay::Component* comp) {
    s_tipType.clear();
    s_markComp = comp;
    if (!comp) return;
    if (auto info = PropertyRegistry::FindFor(*comp)) s_tipType = info->name;
}

void FieldTip(const char* label) {
    PrefabFieldMark(label);   // a prefab instance's overridden field: blue bar and the Revert / Apply menu
    if (s_tipType.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    const std::string tip = FieldTooltip(s_tipType, label);
    if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
}

void DrawMixedNote(const okay::Component* comp) {
    std::string text;
    if (!comp || !s_ed || !comp->gameObject) return;
    const std::vector<GameObject*>& sel = s_ed->MultiSelection();
    if (sel.size() < 2 || std::find(sel.begin(), sel.end(), comp->gameObject) == sel.end()) return;
    auto info = PropertyRegistry::FindFor(*comp);
    if (!info) return;
    const std::vector<std::string> names = MixedPropertyNames(sel, info->name, ComponentIndexOf(*comp->gameObject, *comp));
    if (names.empty()) return;
    text = "Different on the selected objects: ";
    for (std::size_t i = 0; i < names.size(); ++i) text += (i ? ", " : "") + names[i];
    if (text.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.78f, 0.40f, 1.0f));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("What you change here is set on every selected object.");
}

// ---- Component menu: copy / paste / reset values --------------------------------------------------------------------------

namespace {
ComponentClip s_clip;
Component* s_reqComp = nullptr;
int s_reqKind = 0;   // 1 copy, 2 paste, 3 reset
}

void ComponentValueMenu(okay::Component* comp) {
    if (!comp || !HasRegisteredProperties(*comp)) return;
    auto info = PropertyRegistry::FindFor(*comp);
    ImGui::Separator();
    if (ImGui::MenuItem("Copy Values")) { s_reqComp = comp; s_reqKind = 1; }
    const bool canPaste = s_clip.Valid() && info && info->name == s_clip.type;
    if (ImGui::MenuItem("Paste Values", nullptr, false, canPaste)) { s_reqComp = comp; s_reqKind = 2; }
    if (ImGui::IsItemHovered() && !canPaste) ImGui::SetTooltip(s_clip.Valid() ? "The copied values belong to a different component." : "Copy the values of another component of this kind first.");
    if (ImGui::MenuItem("Reset")) { s_reqComp = comp; s_reqKind = 3; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put every value back to what a new component has.");
    PrefabComponentMenu(comp);   // Revert / Apply Component for a prefab instance's changed component
}

void ApplyComponentValueRequests(okay::editor::EditorState& ed, okay::GameObject* go) {
    Component* c = s_reqComp;
    const int kind = s_reqKind;
    s_reqComp = nullptr; s_reqKind = 0;
    if (!c || !go || c->gameObject != go) return;
    auto info = PropertyRegistry::FindFor(*c);
    if (!info) return;
    if (kind == 1) { s_clip = CopyComponentValues(*c); ConsoleLog("Copied the values of " + PrettyName(info->name)); return; }
    // Paste and Reset go to the same component on every selected object that has one.
    const int idx = ComponentIndexOf(*go, *c);
    std::vector<Component*> targets;
    std::vector<GameObject*> objs;
    for (GameObject* g : ed.MultiSelection()) if (g) objs.push_back(g);
    if (std::find(objs.begin(), objs.end(), go) == objs.end()) objs = {go};
    for (GameObject* g : objs) {
        int n = 0;
        for (const auto& up : g->Components())
            if (up && PropertyRegistry::FindFor(*up) == info) { if (n++ == idx) { targets.push_back(up.get()); break; } }
    }
    ed.PushUndo();
    int written = 0;
    for (Component* t : targets) written += kind == 2 ? PasteComponentValues(s_clip, *t) : ResetComponentValues(*t);
    if (written > 0) ed.dirty = true;
    ConsoleLog(std::string(kind == 2 ? "Pasted values onto " : "Reset ") + PrettyName(info->name) +
               (written == 0 ? " (nothing changed)" : ""));
}

// ---- Prefab instances: header, per-property marks, changes list --------------------------------------------------------------
//
// The logic (reading differences, Revert / Apply, undo, updating the other instances) is oked::PrefabEdit / PrefabTools; this is
// only the drawing. Buttons never rebuild the instance in the middle of a frame (the object the Inspector draws would vanish
// under it): they queue a request that RunPrefabRequests carries out once the drawing is done.

namespace {
std::vector<PrefabChange> s_changes;
std::vector<PrefabObjectChange> s_objChanges;
GameObject* s_changesRoot = nullptr;
std::unordered_set<const Component*> s_changedComps;
std::unordered_map<const Component*, std::size_t> s_changeOf;   // component -> index in s_changes
int s_changesFrame = -1000;
PrefabUiHooks s_hooks;

struct PrefabReq {
    enum Kind { None, Revert, Apply, RevertAll, ApplyAll, RevertObject, ApplyObject, Variant, Unpack, UnpackAll, UpdateAll } kind = None;
    GameObject* root = nullptr;
    std::vector<PrefabTarget> targets;
    PrefabObjectChange object;
    std::string path;   // Variant: where to write
} s_req;

bool s_openVariant = false;
bool s_variantSeed = false;   // fill the name box with the default on the next Create Variant button / dialog open
char s_variantName[160] = "";

ImVec4 PrefabBlue() { return ImVec4(0.45f, 0.70f, 1.0f, 1.0f); }

void Queue(PrefabReq::Kind k, GameObject* root, std::vector<PrefabTarget> t = {}) {
    s_req = PrefabReq(); s_req.kind = k; s_req.root = root; s_req.targets = std::move(t);
}
}   // namespace

void SetPrefabUiHooks(PrefabUiHooks hooks) { s_hooks = std::move(hooks); }

void InvalidatePrefabChanges() { s_changesFrame = -1000; ClearPrefabInfoCache(); }

void RefreshPrefabChanges(GameObject* go) {
    GameObject* root = go ? PrefabTools::NearestPrefabRoot(*go) : nullptr;
    if (root && root->prefabSource.empty()) root = nullptr;
    const int frame = ImGui::GetFrameCount();
    const bool stale = root != s_changesRoot || frame - s_changesFrame > 30 || ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if (!stale) return;
    s_changesRoot = root;
    s_changesFrame = frame;
    s_changes.clear();
    s_objChanges.clear();
    s_changedComps.clear();
    s_changeOf.clear();
    if (!root) return;
    s_changes = PrefabChangesOf(*root);
    s_objChanges = PrefabObjectChangesOf(*root);
    for (std::size_t i = 0; i < s_changes.size(); ++i) {
        const PrefabChange& ch = s_changes[i];
        if (!ch.object || ch.removed) continue;
        int n = 0;
        for (const auto& up : ch.object->Components())
            if (up && RecordNameOf(*up) == ch.record) {
                if (n++ == ch.occurrence) { s_changedComps.insert(up.get()); s_changeOf[up.get()] = i; break; }
            }
    }
}

bool PrefabChangedFor(const okay::Component* comp) { return comp && s_changedComps.count(comp) != 0; }

namespace {
// The diff fields of the labelled property of the current component that differ from the prefab. Empty when none.
std::vector<std::string> OverriddenFieldsFor(const char* label, const PrefabChange** change) {
    if (!s_markComp) return {};
    auto it = s_changeOf.find(s_markComp);
    if (it == s_changeOf.end() || it->second >= s_changes.size()) return {};
    const PrefabChange& ch = s_changes[it->second];
    if (change) *change = &ch;
    return ChangedFieldsForLabel(ch, *s_markComp, label);
}
}   // namespace

void PrefabFieldMark(const char* label) {
    if (!s_markComp || s_changeOf.empty() || !s_changesRoot) return;
    const PrefabChange* ch = nullptr;
    const std::vector<std::string> fields = OverriddenFieldsFor(label, &ch);
    if (fields.empty() || !ch) return;
    // A blue bar at the left edge of the row, so overridden fields stand out in a long card.
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const float x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMin().x - 5.0f;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, mn.y), ImVec2(x + 3.0f, mx.y), IM_COL32(90, 165, 255, 255), 1.5f);
    const ImGuiID id = ImGui::GetItemID();
    char pid[40];
    std::snprintf(pid, sizeof(pid), "##prefabprop%08x", (unsigned)id);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup(pid);
    if (ImGui::BeginPopup(pid)) {
        const std::string pname = std::filesystem::path(s_changesRoot->prefabSource).filename().string();
        ImGui::TextColored(PrefabBlue(), "Overridden from %s", pname.c_str());
        for (const std::string& f : fields)
            for (const PrefabFieldDiff& d : ch->fields)
                if (d.name == f) ImGui::TextDisabled("%s: %s -> %s", f.c_str(), d.prefabValue.c_str(), d.instanceValue.c_str());
        ImGui::Separator();
        std::vector<PrefabTarget> targets;
        for (const std::string& f : fields) targets.push_back(TargetOf(*ch, f));
        if (ch->wholeRecordOnly || ch->added || ch->removed) targets = {TargetOf(*ch)};
        if (ImGui::MenuItem("Revert Property")) Queue(PrefabReq::Revert, s_changesRoot, targets);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put this property back to the Object Template's value.");
        if (ImGui::MenuItem("Apply Property to Object Template")) Queue(PrefabReq::Apply, s_changesRoot, targets);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write this value into %s. Other copies that did not change it take it too.", pname.c_str());
        ImGui::EndPopup();
    }
}

// ---- Stage 2: the OkayUI rows' tooltips, prefab marks and pickers --------------------------------------------------------------------

namespace {
// The fields of a labelled property that differ, the change they are in, and what Revert / Apply act on (PrefabFieldMark's rules).
bool PrefabFieldTargets(const okay::Component* comp, const std::string& label, const PrefabChange*& ch, std::vector<std::string>& fields,
                        std::vector<PrefabTarget>& targets) {
    if (!comp || !s_changesRoot) return false;
    auto it = s_changeOf.find(comp);
    if (it == s_changeOf.end() || it->second >= s_changes.size()) return false;
    ch = &s_changes[it->second];
    fields = ChangedFieldsForLabel(*ch, *comp, label);
    if (fields.empty()) return false;
    for (const std::string& f : fields) targets.push_back(TargetOf(*ch, f));
    if (ch->wholeRecordOnly || ch->added || ch->removed) targets = {TargetOf(*ch)};
    return true;
}
} // namespace

void PrefabComponentMenu(okay::Component* comp) {
    auto it = comp ? s_changeOf.find(comp) : s_changeOf.end();
    if (it == s_changeOf.end() || it->second >= s_changes.size() || !s_changesRoot) return;
    const PrefabChange& ch = s_changes[it->second];
    ImGui::Separator();
    if (ImGui::MenuItem(ch.added ? "Revert Added Component" : "Revert Component to Object Template")) Queue(PrefabReq::Revert, s_changesRoot, {TargetOf(ch)});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(ch.added ? "Remove this component: the Object Template does not have it." : "Put every value of this component back to the Object Template's.");
    if (ImGui::MenuItem(ch.added ? "Apply Added Component to Object Template" : "Apply Component to Object Template")) Queue(PrefabReq::Apply, s_changesRoot, {TargetOf(ch)});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write this component into the Object Template. Other copies that did not change it take it too.");
}

// Next button of the header row: on the same line when it fits, else on a new one (a narrow Inspector must not clip the buttons).
static void HdrSameLine(const char* label) {
    const float need = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + need < right) ImGui::SameLine();
}

// Header of the Inspector for an object that is (or is part of) a prefab instance.
void DrawPrefabHeader(okay::editor::EditorState& ed, okay::GameObject* go) {
    PrefabInstanceInfo info;
    if (!go || !DescribePrefabInstance(*go, info)) return;
    GameObject* root = info.root;
    const int nChanges = s_changesRoot == root ? (int)(s_changes.size() + s_objChanges.size()) : 0;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.17f, 0.27f, 1.0f));
    ImGui::BeginChild("##prefabbanner", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    if (info.exists) ImGui::TextColored(PrefabBlue(), "Object Template: %s", info.name.c_str());
    else ImGui::TextColored(ImVec4(0.95f, 0.5f, 0.4f, 1.0f), "Object Template: %s (missing)", info.name.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", info.source.c_str());
    if (info.kind != PrefabKind::Plain || info.isNestedInstance) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", PrefabKindLabel(info).c_str());
        ImGui::PopTextWrapPos();
    }
    if (!info.isRoot) {
        ImGui::TextDisabled("This object is inside %s, a copy of an Object Template.", root->name.c_str());
        if (ImGui::SmallButton("Select Instance Root")) ed.Select(root);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Revert All, Apply All and Create Variant work on the copy's top object.");
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("Open")) { if (s_hooks.open) s_hooks.open(root); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Edit this Object Template: shows the copy on its own in the Scene view (Esc leaves).\nApply All writes your changes into the Object Template file.");
    HdrSameLine("Select Asset");
    if (ImGui::SmallButton("Select Asset")) { if (s_hooks.selectAsset) s_hooks.selectAsset(info.source); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Find %s in the Project panel.", info.name.c_str());
    if (info.kind == PrefabKind::Variant) {
        const std::string base = ResolveVariantBase(info);
        HdrSameLine("Select Base");
        ImGui::BeginDisabled(base.empty());
        if (ImGui::SmallButton("Select Base")) { if (s_hooks.selectAsset) s_hooks.selectAsset(base); }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(base.empty() ? "The base Object Template %s was not found." : "Find the base Object Template %s in the Project panel.", info.baseName.c_str());
    }
    if (info.isRoot) {
        HdrSameLine("Revert All");
        ImGui::BeginDisabled(nChanges == 0);
        if (ImGui::SmallButton("Revert All")) Queue(PrefabReq::RevertAll, root);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(nChanges ? "Put everything back to what the Object Template says." : "Nothing differs from the Object Template.");
        HdrSameLine("Apply All");
        ImGui::BeginDisabled(nChanges == 0 || !info.exists);
        if (ImGui::SmallButton("Apply All")) Queue(PrefabReq::ApplyAll, root);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(nChanges ? "Write every change into the Object Template file. Other copies that did not change the same thing take it too." : "Nothing differs from the Object Template.");
        HdrSameLine("Create Variant");
        ImGui::BeginDisabled(!info.exists);
        if (ImGui::SmallButton("Create Variant")) {
            s_openVariant = true; s_variantSeed = true;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Save what this copy changed as a new Object Template that is based on %s, and make this object a copy of it.", info.name.c_str());
        HdrSameLine("Update All");
        if (ImGui::SmallButton("Update All")) Queue(PrefabReq::UpdateAll, root);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rebuild every copy of this Object Template in the scene from the file (each keeps what it changed).\nUse it after the file was edited outside the editor.");
        HdrSameLine("Unpack");
        if (ImGui::SmallButton("Unpack")) ImGui::OpenPopup("##unpackmenu");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut the link to the Object Template; this becomes plain objects.");
        if (ImGui::BeginPopup("##unpackmenu")) {
            if (ImGui::MenuItem("Unpack")) Queue(PrefabReq::Unpack, root);
            if (ImGui::MenuItem("Unpack Completely", nullptr, false, info.nestedCount > 0)) Queue(PrefabReq::UnpackAll, root);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Also cut the links of the Object Templates inside this one.");
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Spacing();

    if (s_openVariant) {
        if (s_variantSeed || !s_variantName[0]) {
            const std::string d = std::filesystem::path(DefaultVariantPath(info.source)).stem().string();
            std::snprintf(s_variantName, sizeof(s_variantName), "%s", d.c_str());
            s_variantSeed = false;
        }
        ImGui::OpenPopup("Create Variant");
        s_openVariant = false;
    }
    if (ImGui::BeginPopupModal("Create Variant", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("A variant is an Object Template based on %s. It stores only what is different from it, so changes to the base reach it.", info.name.c_str());
        ImGui::SetNextItemWidth(oked::UiPx(260.0f));
        const bool enter = ImGui::InputText("Name", s_variantName, sizeof(s_variantName), ImGuiInputTextFlags_EnterReturnsTrue);
        const std::string file = std::string(s_variantName) + ".okayprefab";
        const std::string full = (std::filesystem::path(info.source).parent_path() / file).string();
        std::error_code ec;
        const bool taken = std::filesystem::exists(full, ec);
        const bool ok = s_variantName[0] && !taken;
        if (taken) ImGui::TextColored(ImVec4(0.95f, 0.5f, 0.4f, 1.0f), "%s already exists.", file.c_str());
        else ImGui::TextDisabled("Saved next to the base: %s", file.c_str());
        ImGui::BeginDisabled(!ok);
        if (ImGui::Button("Create", ImVec2(oked::UiPx(110), 0)) || (enter && ok)) {
            Queue(PrefabReq::Variant, root);
            s_req.path = full;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(oked::UiPx(110), 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void QueuePrefabAction(PrefabAction a, GameObject* root) {
    switch (a) {
        case PrefabAction::RevertAll:        Queue(PrefabReq::RevertAll, root); break;
        case PrefabAction::ApplyAll:         Queue(PrefabReq::ApplyAll, root); break;
        case PrefabAction::Unpack:           Queue(PrefabReq::Unpack, root); break;
        case PrefabAction::UnpackCompletely: Queue(PrefabReq::UnpackAll, root); break;
        case PrefabAction::UpdateAll:        Queue(PrefabReq::UpdateAll, root); break;
    }
}

void OpenCreateVariantDialog() { s_openVariant = true; s_variantSeed = true; }

bool RunPrefabRequests(okay::editor::EditorState& ed) {
    PrefabReq r = std::move(s_req);
    s_req = PrefabReq();
    if (r.kind == PrefabReq::None || !r.root) return false;
    // The object may be gone (the scene changed since the click).
    bool alive = false;
    for (const auto& up : ed.scene().Objects()) if (up.get() == r.root && !up->IsDestroyed()) { alive = true; break; }
    if (!alive) return false;
    PrefabOpResult res;
    switch (r.kind) {
        case PrefabReq::Revert:       res = PrefabRevert(ed, *r.root, r.targets); break;
        case PrefabReq::Apply:        res = PrefabApply(ed, *r.root, r.targets); break;
        case PrefabReq::RevertAll:    res = PrefabRevertAll(ed, *r.root); break;
        case PrefabReq::ApplyAll:     res = PrefabApplyAll(ed, *r.root); break;
        case PrefabReq::RevertObject: res = PrefabRevertObject(ed, *r.root, r.object); break;
        case PrefabReq::ApplyObject:  res = PrefabApplyObject(ed, *r.root, r.object); break;
        case PrefabReq::Variant:      res = PrefabCreateVariant(ed, *r.root, r.path); break;
        case PrefabReq::Unpack:       res = PrefabUnpack(ed, *r.root, false); break;
        case PrefabReq::UnpackAll:    res = PrefabUnpack(ed, *r.root, true); break;
        case PrefabReq::UpdateAll:    res = PrefabUpdateInstances(ed, r.root->prefabSource); break;
        default: break;
    }
    ConsoleLog(res.message, res.ok ? 0 : 2);
    InvalidatePrefabChanges();
    s_changesRoot = nullptr; s_changes.clear(); s_objChanges.clear(); s_changedComps.clear(); s_changeOf.clear();
    // Reverts and Update All rebuild the instance: the object the Inspector is showing is gone, so the caller stops drawing this frame.
    return res.ok && (r.kind == PrefabReq::Revert || r.kind == PrefabReq::RevertAll || r.kind == PrefabReq::RevertObject || r.kind == PrefabReq::UpdateAll);
}

// The "Changed from the prefab" box for the selected object, and (on the instance root) the objects it gained or lost.
void DrawPrefabChanges(okay::editor::EditorState& ed, okay::GameObject* go) {
    GameObject* root = s_changesRoot;
    if (!root || !go) return;
    const bool isRoot = (go == root);
    std::vector<const PrefabChange*> mine;
    for (const PrefabChange& c : s_changes) if (c.object == go) mine.push_back(&c);
    const std::size_t objCount = isRoot ? s_objChanges.size() : 0;
    if (mine.empty() && objCount == 0) {
        if (isRoot && !s_changes.empty()) ImGui::TextDisabled("%d change%s in objects below. Select them to see them.", (int)s_changes.size(), s_changes.size() == 1 ? "" : "s");
        return;
    }
    const std::string pname = std::filesystem::path(root->prefabSource).filename().string();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.17f, 0.25f, 1.0f));
    ImGui::BeginChild("##prefabchanges", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    ImGui::TextColored(PrefabBlue(), "Changed from the Object Template");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", pname.c_str());
    int id = 0;
    for (const PrefabChange* c : mine) {
        ImGui::PushID(id++);
        const char* what = c->added ? "Added component" : c->removed ? "Removed component" : "Component";
        ImGui::TextColored(ImVec4(0.82f, 0.88f, 1.0f, 1.0f), "%s: %s", what, PrettyName(c->record).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Revert")) Queue(PrefabReq::Revert, root, {TargetOf(*c)});
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(c->added ? "Remove the component: the Object Template does not have it." : c->removed ? "Bring the component back from the Object Template." : "Put every value of this component back to the Object Template's.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Apply")) Queue(PrefabReq::Apply, root, {TargetOf(*c)});
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write this component into the Object Template. Other copies that did not change it take it too.");
        if (!c->wholeRecordOnly && !c->added && !c->removed) {
            int fi = 0;
            for (const PrefabFieldDiff& f : c->fields) {
                ImGui::PushID(fi++);
                ImGui::Bullet();
                ImGui::TextWrapped("%s: %s -> %s", f.name.c_str(), f.inPrefab ? f.prefabValue.c_str() : "(none)", f.inInstance ? f.instanceValue.c_str() : "(none)");
                ImGui::SameLine();
                if (ImGui::SmallButton("Revert")) Queue(PrefabReq::Revert, root, {TargetOf(*c, f.name)});
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put just this value back to the Object Template's.");
                ImGui::SameLine();
                if (ImGui::SmallButton("Apply")) Queue(PrefabReq::Apply, root, {TargetOf(*c, f.name)});
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write just this value into the Object Template.");
                ImGui::PopID();
            }
        }
        ImGui::PopID();
    }
    if (objCount) {
        PrefabInstanceInfo info;
        DescribePrefabInstance(*root, info);
        const std::string blocked = ApplyObjectBlockedReason(info);
        for (const PrefabObjectChange& o : s_objChanges) {
            ImGui::PushID(id++);
            ImGui::TextColored(ImVec4(0.82f, 0.88f, 1.0f, 1.0f), "%s", o.description.c_str());
            if (!o.path.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", o.path.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Revert")) { Queue(PrefabReq::RevertObject, root); s_req.object = o; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(o.added ? "Delete this object: the Object Template does not have it." : "Bring this object back from the Object Template.");
            ImGui::SameLine();
            ImGui::BeginDisabled(!blocked.empty());
            if (ImGui::SmallButton("Apply")) { Queue(PrefabReq::ApplyObject, root); s_req.object = o; }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", blocked.empty() ? (o.added ? "Add this object to the Object Template." : "Remove this object from the Object Template.") : blocked.c_str());
            ImGui::PopID();
        }
    }
    const int others = (int)s_changes.size() - (int)mine.size();
    if (isRoot && others > 0) ImGui::TextDisabled("%d more change%s in objects below", others, others == 1 ? "" : "s");
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

// ---- Play mode ---------------------------------------------------------------------------------------------------------------------

void DrawPlayModeNote(okay::editor::EditorState& ed) {
    if (!ed.isPlaying()) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.32f, 0.22f, 0.06f, 1.0f));
    ImGui::BeginChild("##playnote", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f), "Playing");
    ImGui::SameLine();
    ImGui::TextWrapped("Changes made here are not saved. They go away when you press Stop.");
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

} // namespace oked
