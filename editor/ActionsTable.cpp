// The Actions op table's helpers (ActionsTable.hpp) and the Inspector helpers moved with them: re-anchoring a UI
// widget without moving it, the anchor combo and the Position / Size / corner fields, the Inspector's deferred
// "add" queue and collider fitting, the plain-English summaries of Actions, OkayScript to Actions (best-effort
// import) and what each op needs. Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B,
// move 6): only the includes, the namespace lines and the linkage of the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "ActionsTable.hpp"
#include "MainShared.hpp"          // the Inspector's pending adds, SetupHumanoidIK, EditorApplyMakePlayable, g_lastUICanvas (main.cpp)
#include "ConsolePanel.hpp"        // ConsoleLog

namespace oked {

// Re-anchor a widget WITHOUT moving it: solve the new anchor's position/size so
// the widget keeps its on-screen rect.
// The anchor maps (position, size) to (origin, extent) affinely, so the four
// unknowns come from a small linear solve; works for fixed and stretch anchors.
static bool ReanchorKeepRect(GameObject* go, okay::UIAnchor newAnchor, bool snapToAnchor) {
    okay::UIRect r = okay::GetUIRect(go);
    if (!r.valid || !r.position || !r.anchorPtr) return false;
    float W = g_lastUICanvas.x > 1.0f ? g_lastUICanvas.x : okay::UICanvas::Width();
    float H = g_lastUICanvas.y > 1.0f ? g_lastUICanvas.y : okay::UICanvas::Height();
    okay::Vec2 o, sz;
    if (!okay::GetUIScreenRect(go, W, H, o, sz)) { *r.anchorPtr = newAnchor; return true; }
    okay::Vec2 fo{0, 0}, fs{W, H};   // the frame the widget anchors to: its UI parent, else the canvas
    if (GameObject* par = okay::OwningUIParent(go)) {
        okay::Vec2 po, ps;
        if (okay::GetUIScreenRect(par, W, H, po, ps)) { fo = po; fs = ps; }
    }
    float s = okay::UIScaleFor(go, W, H); if (s < 1e-3f) s = 1.0f;
    *r.anchorPtr = newAnchor;
    if (snapToAnchor) {   // Shift: sit right at the anchor (zero offset / zero margins)
        *r.position = {0.0f, 0.0f};
        if (r.sizePtr && okay::AnchorIsStretch(newAnchor)) {
            okay::Vec2 keep = *r.sizePtr;
            if (newAnchor == okay::UIAnchor::StretchFull) *r.sizePtr = {0.0f, 0.0f};
            else if (newAnchor == okay::UIAnchor::StretchHorizontal) *r.sizePtr = {0.0f, keep.y};
            else *r.sizePtr = {keep.x, 0.0f};
        }
        return true;
    }
    // f(v) = (origin.x, origin.y, extent.x, extent.y) for v = (pos.x, pos.y, size.x, size.y), in screen px.
    const bool hasSize = r.sizePtr != nullptr;
    okay::Vec2 baseSize = hasSize ? *r.sizePtr * s : sz;
    auto f = [&](const float v[4], float out[4]) {
        okay::Vec2 oo, ss;
        okay::ResolveAnchorRect(newAnchor, okay::Vec2{v[0], v[1]}, hasSize ? okay::Vec2{v[2], v[3]} : baseSize, fs.x, fs.y, oo, ss);
        out[0] = oo.x; out[1] = oo.y; out[2] = ss.x; out[3] = ss.y;
    };
    const float zero[4] = {0, 0, hasSize ? baseSize.x : 0.0f, hasSize ? baseSize.y : 0.0f};
    float f0[4]; f(zero, f0);
    const int n = hasSize ? 4 : 2;
    float J[4][5] = {};
    for (int c = 0; c < n; ++c) {
        float v[4] = {zero[0], zero[1], zero[2], zero[3]}; v[c] += 1.0f;
        float fv[4]; f(v, fv);
        for (int rr = 0; rr < n; ++rr) J[rr][c] = fv[rr] - f0[rr];
    }
    const float want[4] = {o.x - fo.x, o.y - fo.y, sz.x, sz.y};
    for (int rr = 0; rr < n; ++rr) J[rr][n] = want[rr] - f0[rr];
    for (int c = 0; c < n; ++c) {   // Gaussian elimination with partial pivoting
        int piv = c;
        for (int rr = c + 1; rr < n; ++rr) if (std::fabs(J[rr][c]) > std::fabs(J[piv][c])) piv = rr;
        if (std::fabs(J[piv][c]) < 1e-6f) return true;   // degenerate: keep the anchor change only
        if (piv != c) for (int k = 0; k <= n; ++k) std::swap(J[c][k], J[piv][k]);
        for (int rr = 0; rr < n; ++rr) {
            if (rr == c) continue;
            float m = J[rr][c] / J[c][c];
            for (int k = c; k <= n; ++k) J[rr][k] -= m * J[c][k];
        }
    }
    float d[4] = {0, 0, 0, 0};
    for (int c = 0; c < n; ++c) d[c] = J[c][n] / J[c][c];
    *r.position = okay::Vec2{(zero[0] + d[0]) / s, (zero[1] + d[1]) / s};
    if (hasSize) *r.sizePtr = okay::Vec2{(zero[2] + d[2]) / s, (zero[3] + d[3]) / s};
    return true;
}

// The anchor picker shared by every UI widget inspector: a button showing the
// current anchor that opens a visual 3x3 grid + stretch options. Picking one keeps
// the widget where it is on screen; Shift+pick moves it onto the anchor instead.
void AnchorCombo(const char* id, okay::UIAnchor& anchor, EditorState& ed) {
    static const char* kAnchors[] = {
        "Top-Left", "Top", "Top-Right", "Left", "Center", "Right",
        "Bottom-Left", "Bottom", "Bottom-Right",
        "Stretch Horizontal", "Stretch Vertical", "Stretch (Fill)"};
    int ai = (int)anchor; if (ai < 0 || ai > 11) ai = 0;
    std::string label(id), name = label.substr(0, label.find("##")), suffix = label.find("##") != std::string::npos ? label.substr(label.find("##")) : "";
    // The widget whose anchor this is (so a change can keep its on-screen rect).
    GameObject* owner = nullptr;
    if (GameObject* sel = ed.selected()) { okay::UIRect r = okay::GetUIRect(sel); if (r.valid && r.anchorPtr == &anchor) owner = sel; }
    // Draw a tiny diagram of anchor `a` into [p0, p1].
    auto diagram = [&](ImDrawList* dl, ImVec2 p0, ImVec2 p1, int a, bool active) {
        const ImU32 frame = active ? IM_COL32(150, 190, 255, 255) : IM_COL32(150, 154, 166, 255);
        const ImU32 fill  = active ? IM_COL32(110, 160, 255, 255) : IM_COL32(205, 208, 216, 255);
        dl->AddRect(p0, p1, frame, 2.0f, 0, 1.2f);
        float w = p1.x - p0.x, h = p1.y - p0.y;
        if (a <= 8) {
            float cx = p0.x + w * (0.18f + 0.32f * (a % 3)), cy = p0.y + h * (0.18f + 0.32f * (a / 3));
            dl->AddRectFilled(ImVec2(cx - w * 0.13f, cy - h * 0.13f), ImVec2(cx + w * 0.13f, cy + h * 0.13f), fill, 1.5f);
        } else if (a == 9)  dl->AddRectFilled(ImVec2(p0.x + 3, p0.y + h * 0.36f), ImVec2(p1.x - 3, p1.y - h * 0.36f), fill, 1.5f);
        else if (a == 10)   dl->AddRectFilled(ImVec2(p0.x + w * 0.36f, p0.y + 3), ImVec2(p1.x - w * 0.36f, p1.y - 3), fill, 1.5f);
        else                dl->AddRectFilled(ImVec2(p0.x + 3, p0.y + 3), ImVec2(p1.x - 3, p1.y - 3), fill, 1.5f);
    };
    ImGui::AlignTextToFramePadding();
    const float sz = ImGui::GetFrameHeight();
    std::string btnId = "##anchorbtn" + suffix, popId = "##anchorpop" + suffix;
    ImVec2 bp = ImGui::GetCursorScreenPos();
    if (ImGui::Button((std::string(kAnchors[ai]) + btnId).c_str(), ImVec2(ImGui::CalcItemWidth(), 0))) ImGui::OpenPopup(popId.c_str());
    diagram(ImGui::GetWindowDrawList(), ImVec2(bp.x + 4, bp.y + 3), ImVec2(bp.x + sz - 2, bp.y + sz - 3), ai, false);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(okay::AnchorIsStretch(anchor)
            ? "Stretch: the widget fills its parent / the canvas on the stretched axis;\nPosition and Size become margins. Click to change."
            : "Which point of its parent / the screen this widget sticks to when the\nwindow resizes. Click to change.");
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x); ImGui::TextUnformatted(name.c_str());
    if (ImGui::BeginPopup(popId.c_str())) {
        ImGui::TextDisabled("ANCHOR");
        ImGui::SameLine(); ImGui::TextDisabled("(Shift+click: also move it there)");
        const float cell = 40.0f;
        auto cellButton = [&](int a, ImVec2 size) {
            ImGui::PushID(a);
            ImVec2 p = ImGui::GetCursorScreenPos();
            bool clicked = ImGui::InvisibleButton("##a", size);
            bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), hov ? IM_COL32(70, 76, 92, 255) : IM_COL32(44, 46, 54, 255), 4.0f);
            diagram(dl, ImVec2(p.x + 6, p.y + 6), ImVec2(p.x + size.x - 6, p.y + size.y - 6), a, a == ai);
            if (hov) ImGui::SetTooltip("%s", kAnchors[a]);
            ImGui::PopID();
            if (clicked) {
                ed.PushUndo();
                bool shift = ImGui::GetIO().KeyShift;
                if (!owner || !ReanchorKeepRect(owner, (okay::UIAnchor)a, shift)) anchor = (okay::UIAnchor)a;
                ed.dirty = true;
                ImGui::CloseCurrentPopup();
            }
        };
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) { if (col) ImGui::SameLine(0, 4); cellButton(row * 3 + col, ImVec2(cell, cell)); }
            ImGui::SameLine(0, 10);
            if (row == 1) cellButton(9, ImVec2(cell * 1.4f, cell)); else ImGui::Dummy(ImVec2(cell * 1.4f, cell));
        }
        cellButton(10, ImVec2(cell, cell * 1.4f)); ImGui::SameLine(0, 4);
        cellButton(11, ImVec2(cell * 1.4f, cell * 1.4f));
        ImGui::SameLine(); ImGui::TextDisabled("Stretch vertical / Fill");
        ImGui::EndPopup();
    }
}

/// Labels for the Position/Size drag fields that adapt to a stretch anchor, so the
/// inspector reads as margins instead of an offset+extent. Returns the two
/// component labels for Position (px,py) and Size (sx,sy) respectively.
static void AnchorFieldLabels(okay::UIAnchor a,
                              const char*& posX, const char*& posY,
                              const char*& sizeX, const char*& sizeY) {
    switch (a) {
        case okay::UIAnchor::StretchFull:
            posX = "Left"; posY = "Top"; sizeX = "Right"; sizeY = "Bottom"; break;
        case okay::UIAnchor::StretchHorizontal:
            posX = "Left"; posY = "Top"; sizeX = "Right"; sizeY = "Height"; break;
        case okay::UIAnchor::StretchVertical:
            posX = "Left"; posY = "Top"; sizeX = "Width"; sizeY = "Bottom"; break;
        default:
            posX = "X"; posY = "Y"; sizeX = "W"; sizeY = "H"; break;
    }
}

/// Draw a widget's Position + Size drag fields, adapting to its anchor. Fixed
/// anchors get the classic "Pos (px)" / "Size (px)" DragFloat2s; stretch anchors get
/// four separately-labelled margin fields (Left/Top/Right/Bottom-style) so the
/// inspector reads like stretched RectTransform. Sets ed.dirty on any edit.
void UIRectFields(const char* idSuffix, okay::UIAnchor anchor,
                         okay::Vec2& position, okay::Vec2& size, EditorState& ed) {
    char lbl[80];
    if (okay::AnchorIsStretch(anchor)) {
        const char *px, *py, *sx, *sy; AnchorFieldLabels(anchor, px, py, sx, sy);
        std::snprintf(lbl, sizeof(lbl), "%s##%s_px", px, idSuffix);
        if (ImGui::DragFloat(lbl, &position.x, 1.0f)) ed.dirty = true;
        std::snprintf(lbl, sizeof(lbl), "%s##%s_py", py, idSuffix);
        if (ImGui::DragFloat(lbl, &position.y, 1.0f)) ed.dirty = true;
        std::snprintf(lbl, sizeof(lbl), "%s##%s_sx", sx, idSuffix);
        if (ImGui::DragFloat(lbl, &size.x, 1.0f)) ed.dirty = true;
        std::snprintf(lbl, sizeof(lbl), "%s##%s_sy", sy, idSuffix);
        if (ImGui::DragFloat(lbl, &size.y, 1.0f)) ed.dirty = true;
        ImGui::TextDisabled("Margins from the canvas edges (px)");
    } else {
        float pos[2] = {position.x, position.y};
        std::snprintf(lbl, sizeof(lbl), "Pos (px)##%s", idSuffix);
        if (ImGui::DragFloat2(lbl, pos, 1.0f)) { position = {pos[0], pos[1]}; ed.dirty = true; }
        float sz[2] = {size.x, size.y};
        std::snprintf(lbl, sizeof(lbl), "Size (px)##%s", idSuffix);
        if (ImGui::DragFloat2(lbl, sz, 1.0f, 0.0f, 8000.0f)) { size = {sz[0], sz[1]}; ed.dirty = true; }
    }
}

/// Four checkboxes (laid out like the corners) for a Rounded/Pill shape's per-corner
/// rounding bitmask (okay::UICorner bits). Sets ed.dirty on any change.
void CornerMaskEditor(const char* idSuffix, int& mask, EditorState& ed) {
    char lbl[64];
    auto bit = [&](const char* nm, int b) {
        bool on = (mask & b) != 0;
        std::snprintf(lbl, sizeof(lbl), "%s##%s_c%d", nm, idSuffix, b);
        if (ImGui::Checkbox(lbl, &on)) { if (on) mask |= b; else mask &= ~b; ed.dirty = true; }
    };
    ImGui::TextDisabled("Rounded corners");
    bit("TL", okay::UICornerTL); ImGui::SameLine(); bit("TR", okay::UICornerTR);
    bit("BL", okay::UICornerBL); ImGui::SameLine(); bit("BR", okay::UICornerBR);
    ImGui::SameLine();
    std::snprintf(lbl, sizeof(lbl), "All##%s_call", idSuffix);
    if (ImGui::SmallButton(lbl)) { mask = okay::UICornerAll; ed.dirty = true; }
}

// Size a 3D collider to wrap the object's MeshRenderer bounds ("fit").
// Collider size/offset are in local units (scaled by the Transform), matching
// how the mesh is drawn, so the wireframe lands right on the mesh.
static bool MeshBounds(GameObject* go, Vec3& lo, Vec3& hi) {
    auto* mr = go->GetComponent<MeshRenderer>();
    if (!mr) return false;
    mr->DisplayMesh().Bounds(lo, hi);
    return true;
}
void FitBox(GameObject* go, BoxCollider3D* bc) {
    Vec3 lo, hi; if (!MeshBounds(go, lo, hi)) return;
    bc->size = {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    bc->offset = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
}

// Run the component adds the inspector (and the panels drawn around it) queued.
// Safe to call more than once a frame: each queue is cleared as it is applied.
void ApplyPendingInspectorAdds(EditorState& ed) {
    if (sPendingHumanoidIK) {
        GameObject* root = sPendingHumanoidIK;
        sPendingHumanoidIK = nullptr;
        if (root && !root->IsDestroyed()) SetupHumanoidIK(ed, root);
    }
    if (sPendingMeshPhysics) {
        GameObject* go = sPendingMeshPhysics;
        sPendingMeshPhysics = nullptr;
        if (go && !go->IsDestroyed()) {
            if (!go->GetComponent<Rigidbody3D>()) go->AddComponent<Rigidbody3D>();
            BoxCollider3D* bc = go->GetComponent<BoxCollider3D>();
            if (!bc) bc = go->AddComponent<BoxCollider3D>();
            FitBox(go, bc);
            ed.dirty = true;
            ConsoleLog("Added Rigidbody3D + fitted BoxCollider3D");
        }
    }
    if (sPendingFitCollider) {
        GameObject* go = sPendingFitCollider;
        sPendingFitCollider = nullptr;
        if (go && !go->IsDestroyed()) {
            ed.PushUndo();
            GameObject* model = okay::FindCharacterModelRoot(ed.scene(), go);
            ConsoleLog(go->name + ": " + okay::FitCharacterCollider(ed.scene(), go, model));
            ed.dirty = true;
        }
    }
    std::vector<PendingCharacterModel> models;
    models.swap(sPendingCharacterModels);
    for (const PendingCharacterModel& m : models)
        if (m.go && !m.go->IsDestroyed()) EditorAttachCharacterModel(ed, m.go, m.path);
    if (sPendingPlayable) {
        std::string path = std::move(sPendingPlayablePath);
        GameObject* onto = sPendingPlayableOnto;
        sPendingPlayable = false;
        sPendingPlayablePath.clear();
        sPendingPlayableOnto = nullptr;
        EditorApplyMakePlayable(ed, path, onto);
    }
}
void FitSphere(GameObject* go, SphereCollider3D* sc) {
    Vec3 lo, hi; if (!MeshBounds(go, lo, hi)) return;
    sc->radius = Mathf::Max(hi.x - lo.x, Mathf::Max(hi.y - lo.y, hi.z - lo.z)) * 0.5f;
    sc->offset = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
}
void FitCapsule(GameObject* go, CapsuleCollider3D* cap) {
    Vec3 lo, hi; if (!MeshBounds(go, lo, hi)) return;
    cap->axis = 1; // Y-up
    cap->radius = Mathf::Max(hi.x - lo.x, hi.z - lo.z) * 0.5f;
    cap->height = hi.y - lo.y;
    cap->offset = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
}

// One row of the Game-Creator-style action editor: an op dropdown + a free-text
// args field + reorder/remove buttons. Returns 0 = none, 1 = remove, 2 = up,
// 3 = down (the caller applies the index change).
// The friendly label for an op string (falls back to the raw op if unknown).
const char* ActionOpLabel(const ActionOpInfo* ops, int n, const std::string& op) {
    for (int i = 0; i < n; ++i) if (op == ops[i].op) return ops[i].label;
    return op.c_str();
}

// A plain-English one-line summary of an action/condition and its arguments, so a
// node reads like a sentence ("score += 1", "toward Player @ 3") instead of raw
// tokens ("score 1", "Player 3"). Falls back to space-joined args for ops not
// specially handled, so it's always safe to call.
std::string ActionOpSummary(const ActionList::Item& it) {
    const std::string& op = it.op;
    auto a = [&](std::size_t i) -> std::string { return i < it.args.size() ? it.args[i] : std::string(); };
    auto joinFrom = [&](std::size_t i) { std::string s; for (; i < it.args.size(); ++i) { if (!s.empty()) s += ' '; s += it.args[i]; } return s; };
    auto vec = [&](std::size_t i) { return "(" + a(i) + ", " + a(i + 1) + ", " + a(i + 2) + ")"; };
    auto vec2 = [&](std::size_t i) { return "(" + a(i) + ", " + a(i + 1) + ")"; };
    // ---- Variables ----
    if (op == "set_var" || op == "copy_var") return a(0) + " = " + a(1);
    if (op == "add_var" || op == "add_var_var") return a(0) + " += " + a(1);
    if (op == "mul_var") return a(0) + " *= " + a(1);
    if (op == "div_var") return a(0) + " /= " + a(1);
    if (op == "toggle_var") return "flip " + a(0);
    if (op == "rand_var") return a(0) + " = random " + a(1) + ".." + a(2);
    if (op == "clamp_var") return a(0) + " in " + a(1) + ".." + a(2);
    if (op == "lerp_var") return a(0) + " -> " + a(1);
    // ---- Movement ----
    if (op == "move") return "by " + vec(0);
    if (op == "move_to") return "to " + vec(0) + " @ " + a(3);
    if (op == "move_toward") return "toward " + a(0) + " @ " + a(1);
    if (op == "set_pos") return "to " + vec(0);
    if (op == "rotate") return "spin " + vec(0);
    if (op == "rotate_to") return "to " + vec(0) + " @ " + a(3);
    if (op == "look_at") return "face " + a(0);
    if (op == "set_scale") return "size " + a(0);
    if (op == "scale_to") return "to " + vec(0) + " @ " + a(3);
    if (op == "velocity" || op == "impulse") return vec2(0);
    if (op == "velocity3" || op == "impulse3" || op == "force3") return vec(0);
    // ---- Objects ----
    if (op == "set_active") return (a(0) == "1" ? "show " : "hide ") + (a(1).empty() ? std::string("self") : a(1));
    if (op == "set_visible") return a(0) == "1" ? "show graphics" : "hide graphics";
    if (op == "destroy") return "this object";
    if (op == "destroy_obj") return a(0);
    if (op == "spawn") return a(0) + " @ " + vec2(1);
    if (op == "spawn3") return a(0) + " @ " + vec(1);
    if (op == "spawn_at") return a(0) + " @ " + a(1);
    if (op == "set_parent") return "under " + a(0);
    if (op == "set_tag") return "tag = " + a(0);
    // ---- Look / feedback ----
    if (op == "set_text" || op == "log") return "\"" + joinFrom(0) + "\"";
    if (op == "set_text_on") return a(0) + ": \"" + joinFrom(1) + "\"";
    if (op == "set_color") return "rgba " + a(0) + " " + a(1) + " " + a(2);
    if (op == "set_color_var") return "from " + a(0);
    if (op == "set_bar") return a(0) + " from " + a(1);
    if (op == "play_sound") return a(0);
    if (op == "emit") return a(0) + " particles";
    // ---- Survival ----
    if (op == "hurt") return "-" + a(0) + " health";
    if (op == "heal") return "+" + a(0) + " health";
    // ---- Flow / messaging ----
    if (op == "wait") return a(0) + "s";
    if (op == "send" || op == "send_value" || op == "send_text") return "\"" + a(0) + "\"";
    if (op == "send_to") return a(0) + " <- \"" + a(1) + "\"";
    if (op == "fire_output") return "output \"" + a(0) + "\"";
    if (op == "load_scene") return a(0);
    if (op == "goto") return "line " + a(0);
    if (op == "if_goto") return a(0) + " " + a(1) + " " + a(2) + " -> " + a(3);
    if (op == "repeat") return a(0) + "x";
    if (op == "while") return a(0) + " " + a(1) + " " + a(2);
    // ---- Conditions ----
    if (op == "always") return "always";
    if (op == "key" || op == "key_down" || op == "key_up") return "[" + a(0) + "]";
    if (op == "chance") return a(0);
    if (op == "var_eq") return a(0) + " == " + a(1);
    if (op == "var_neq") return a(0) + " != " + a(1);
    if (op == "var_gt") return a(0) + " > " + a(1);
    if (op == "var_lt") return a(0) + " < " + a(1);
    if (op == "var_ge") return a(0) + " >= " + a(1);
    if (op == "var_le") return a(0) + " <= " + a(1);
    if (op == "var_between") return a(1) + " <= " + a(0) + " <= " + a(2);
    if (op == "vars_cmp") return a(0) + " " + a(1) + " " + a(2);
    if (op == "dist_lt") return a(0) + " closer than " + a(1);
    if (op == "dist_gt") return a(0) + " farther than " + a(1);
    if (op == "obj_has_tag") return a(0) + " is #" + a(1);
    if (op == "has_tag") return "#" + a(0);
    if (op == "exists") return a(0) + " exists";
    // Fallback: raw args joined.
    return joinFrom(0);
}

// A friendly phrase for a trigger ("When Space is pressed", "Every 2s", ...).
static std::string TriggerPhrase(ActionList::Trigger t, const std::string& key) {
    using T = ActionList::Trigger;
    switch (t) {
        case T::OnStart:         return "When the game starts";
        case T::OnUpdate:        return "Every frame";
        case T::OnKey:           return "When [" + key + "] is pressed";
        case T::OnKeyUp:         return "When [" + key + "] is released";
        case T::OnCollision:     return "On collision";
        case T::OnCollisionExit: return "When contact ends";
        case T::OnCollisionStay: return "While touching";
        case T::OnClick:         return "When clicked";
        case T::OnMessage:       return "On message \"" + key + "\"";
        case T::OnTriggerEnter:  return "When something enters";
        case T::OnTriggerExit:   return "When something exits";
        case T::OnMouseEnter:    return "When the mouse enters";
        case T::OnMouseExit:     return "When the mouse leaves";
        case T::OnMouseDown:     return "When pressed";
        case T::OnMouseUp:       return "When released";
        case T::OnMouseOver:     return "While hovered";
        case T::OnInterval:      return "Every " + (key.empty() ? std::string("0") : key) + "s";
        case T::OnLateUpdate:    return "Every frame (late)";
        case T::OnTriggerStay:   return "While something is inside";
    }
    return "When triggered";
}
// A one-line plain-English description of a whole handler:
// "When Space is pressed, if health > 0  ->  Push (2D), Wait".
std::string HandlerSentence(ActionList::Trigger t, const std::string& key,
                                   const std::vector<ActionList::Item>& conds,
                                   const std::vector<ActionList::Item>& ins) {
    std::string s = TriggerPhrase(t, key);
    if (!conds.empty()) {
        s += ", if ";
        for (std::size_t i = 0; i < conds.size(); ++i) { if (i) s += " and "; s += ActionOpSummary(conds[i]); }
    }
    s += "  ->  ";
    if (ins.empty()) { s += "(no actions yet)"; return s; }
    std::size_t show = ins.size() < 4 ? ins.size() : 4;
    for (std::size_t i = 0; i < show; ++i) { if (i) s += ", "; s += ActionOpLabel(kInstrOps, IM_ARRAYSIZE(kInstrOps), ins[i].op); }
    if (ins.size() > show) s += ", ...";
    return s;
}

// Actions -> OkayScript lives in ActionExport.hpp (ActionListToCode). Every step is
// passed to actions_load, which runs the same list the Actions component runs.

// ---- OkayScript -> visual script (best-effort import) --------------------------
// Parse a simple call "func(a, b, \"c d\")" -> name + args (quotes stripped, trimmed).
// Returns false if the string isn't a call.
static bool VsParseCall(const std::string& in, std::string& name, std::vector<std::string>& args) {
    auto trim = [](std::string s) {
        std::size_t a = s.find_first_not_of(" \t\r\n"); if (a == std::string::npos) return std::string();
        std::size_t b = s.find_last_not_of(" \t\r\n"); return s.substr(a, b - a + 1);
    };
    std::string s = trim(in);
    std::size_t lp = s.find('(');
    if (lp == std::string::npos || s.empty() || s.back() != ')') return false;
    name = trim(s.substr(0, lp));
    if (name.empty()) return false;
    for (char c : name) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    std::string inside = s.substr(lp + 1, s.size() - lp - 2);
    args.clear();
    std::string cur; bool inStr = false;
    for (std::size_t i = 0; i < inside.size(); ++i) {
        char c = inside[i];
        if (c == '"') { inStr = !inStr; continue; }
        if (c == ',' && !inStr) { args.push_back(trim(cur)); cur.clear(); }
        else cur += c;
    }
    if (!trim(cur).empty() || !args.empty()) args.push_back(trim(cur));
    return true;
}
// Map one code statement to a visual Item. Returns false if unrecognized.
static bool VsCodeLineToItem(const std::string& lineIn, ActionList::Item& out) {
    auto trim = [](std::string s) {
        std::size_t a = s.find_first_not_of(" \t\r\n"); if (a == std::string::npos) return std::string();
        std::size_t b = s.find_last_not_of(" \t\r\n"); return s.substr(a, b - a + 1);
    };
    std::string line = trim(lineIn);
    if (line.empty() || line.rfind("//", 0) == 0) return false;
    if (!line.empty() && line.back() == ';') line.pop_back();
    // Assignment: name = expr  (but not ==, <=, >=, !=)
    std::size_t eq = line.find('=');
    if (eq != std::string::npos && eq > 0 &&
        line[eq - 1] != '=' && line[eq - 1] != '<' && line[eq - 1] != '>' && line[eq - 1] != '!' &&
        (eq + 1 >= line.size() || line[eq + 1] != '=')) {
        std::string lhs = trim(line.substr(0, eq)), rhs = trim(line.substr(eq + 1));
        bool ident = !lhs.empty();
        for (char c : lhs) if (!(std::isalnum((unsigned char)c) || c == '_')) ident = false;
        if (ident) {
            // name = name +/- /* X  -> add_var / mul_var ; name = 1 - name -> toggle
            if (rhs == "1 - " + lhs || rhs == "1-" + lhs) { out = {"toggle_var", {lhs}}; return true; }
            std::size_t p = rhs.find(lhs + " + ");
            if (p == 0) { out = {"add_var", {lhs, trim(rhs.substr(lhs.size() + 3))}}; return true; }
            p = rhs.find(lhs + " * ");
            if (p == 0) { out = {"mul_var", {lhs, trim(rhs.substr(lhs.size() + 3))}}; return true; }
            out = {"set_var", {lhs, rhs}}; return true;
        }
    }
    std::string fn; std::vector<std::string> a;
    if (!VsParseCall(line, fn, a)) return false;
    auto arg = [&](std::size_t i) { return i < a.size() ? a[i] : std::string("0"); };
    if (fn == "move")         { out = {"move", {arg(0), arg(1), "0"}}; return true; }
    if (fn == "set_pos")      { out = {"set_pos", {arg(0), arg(1), "0"}}; return true; }
    if (fn == "rotate")       { out = {"rotate", {"0", "0", arg(0)}}; return true; }
    if (fn == "set_scale")    { out = {"set_scale", {arg(0)}}; return true; }
    if (fn == "set_velocity") { out = {"velocity", {arg(0), arg(1)}}; return true; }
    if (fn == "add_impulse")  { out = {"impulse", {arg(0), arg(1)}}; return true; }
    if (fn == "jump")         { out = {"impulse", {"0", arg(0)}}; return true; }
    if (fn == "follow")       { out = {"move_toward", {arg(0), arg(1)}}; return true; }
    if (fn == "spin")         { out = {"rotate", {"0", "0", arg(0)}}; return true; }
    if (fn == "look_at")      { out = {"look_at", {arg(0)}}; return true; }
    if (fn == "destroy")      { out = {"destroy", {}}; return true; }
    if (fn == "destroy_obj")  { out = {"destroy_obj", {arg(0)}}; return true; }
    if (fn == "spawn")        { out = {"spawn", {arg(0), arg(1), arg(2)}}; return true; }
    if (fn == "spawn3")       { out = {"spawn3", {arg(0), arg(1), arg(2), arg(3)}}; return true; }
    if (fn == "activate")     { out = {"activate", {arg(0)}}; return true; }
    if (fn == "deactivate")   { out = {"deactivate", {arg(0)}}; return true; }
    if (fn == "set_color")    { out = {"set_color", {arg(0), arg(1), arg(2)}}; return true; }
    if (fn == "set_text")     { out = {"set_text", {arg(0)}}; return true; }
    if (fn == "play_sound")   { out = {"play_sound", {arg(0)}}; return true; }
    if (fn == "emit")         { out = {"emit", {arg(0)}}; return true; }
    if (fn == "print" || fn == "log") { out = {"log", {arg(0)}}; return true; }
    if (fn == "load_scene")   { out = {"load_scene", {arg(0)}}; return true; }
    if (fn == "load_next_scene") { out = {"load_next_scene", {}}; return true; }
    if (fn == "set_cam")      { out = {"set_cam", {arg(0), arg(1)}}; return true; }
    if (fn == "camera_shake")   { out = {"camera_shake", {arg(0)}}; return true; }
    if (fn == "camera_zoom_to") { out = {"camera_zoom_to", {arg(0), arg(1)}}; return true; }
    if (fn == "set_bg")       { out = {"set_bg", {arg(0), arg(1), arg(2)}}; return true; }
    if (fn == "heal")         { out = {"heal", {arg(0)}}; return true; }
    if (fn == "hurt")         { out = {"hurt", {arg(0)}}; return true; }
    if (fn == "reload_scene") { out = {"load_scene", {""}}; return true; }
    // Juice / tweens (same names as the script builtins).
    if (fn == "tween_move")   { out = {"tween_move", {arg(0), arg(1), arg(2)}};
                                if (a.size() > 3) out.args.push_back(a[3]); return true; }
    if (fn == "tween_scale")  { out = {"tween_scale", {arg(0), arg(1)}};
                                if (a.size() > 2) out.args.push_back(a[2]); return true; }
    if (fn == "shake" || fn == "tween_shake") { out = {"shake", {arg(0), arg(1)}}; return true; }
    if (fn == "tween_punch_scale") { out = {"punch_scale", {arg(0), arg(1)}}; return true; }
    if (fn == "tween_rotate")      { out = {"tween_rotate", {arg(0), arg(1)}};
                                     if (a.size() > 2) out.args.push_back(a[2]); return true; }
    if (fn == "tween_color")  { out = {"tween_color", {arg(0), arg(1), arg(2), arg(3)}};
                                if (a.size() > 4) out.args.push_back(a[4]); return true; }
    if (fn == "tween_fade" || fn == "fade") { out = {"fade", {arg(0), arg(1)}};
                                if (a.size() > 2) out.args.push_back(a[2]); return true; }
    if (fn == "flash")        { out = {"flash", {a.size() > 3 ? arg(3) : "0.2"}};   // flash(r,g,b[,dur]) -> flash dur r g b
                                if (a.size() >= 3) { out.args.push_back(arg(0)); out.args.push_back(arg(1)); out.args.push_back(arg(2)); }
                                return true; }
    if (fn == "tween_var")    { out = {"tween_var", {arg(0), arg(1), arg(2)}};
                                if (a.size() > 3) out.args.push_back(a[3]); return true; }
    if (fn == "orbit")        { out = {"orbit", {arg(0), arg(1), arg(2)}}; return true; }
    if (fn == "move_dir")     { out = {"move_dir", {arg(0), arg(1)}}; return true; }
    return false;
}
// Import OkayScript into visual handlers (best-effort). `skipped` counts unmapped lines.
static std::vector<ActionList::Handler> VsCodeToHandlers(const std::string& src, int& skipped) {
    auto trim = [](std::string s) {
        std::size_t a = s.find_first_not_of(" \t\r\n"); if (a == std::string::npos) return std::string();
        std::size_t b = s.find_last_not_of(" \t\r\n"); return s.substr(a, b - a + 1);
    };
    std::vector<ActionList::Handler> hs;
    skipped = 0;
    ActionList::Handler cur; cur.trigger = ActionList::Trigger::OnStart; bool have = false;
    auto flush = [&]() { if (have && !(cur.instructions.empty() && cur.conditions.empty())) hs.push_back(cur); cur = ActionList::Handler{}; have = false; };
    // Split on lines.
    std::size_t pos = 0;
    while (pos < src.size()) {
        std::size_t nl = src.find('\n', pos);
        std::string line = trim(src.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = (nl == std::string::npos) ? src.size() : nl + 1;
        if (line.empty() || line.rfind("//", 0) == 0) continue;
        // Lifecycle functions start a new handler.
        if (line.rfind("function ", 0) == 0 || line.rfind("void ", 0) == 0) {
            flush(); have = true;
            if (line.find("start") != std::string::npos || line.find("Start") != std::string::npos) cur.trigger = ActionList::Trigger::OnStart;
            else if (line.find("on_collision") != std::string::npos || line.find("OnCollision") != std::string::npos) cur.trigger = ActionList::Trigger::OnCollision;
            else cur.trigger = ActionList::Trigger::OnUpdate;
            continue;
        }
        if (line == "{" || line == "}") continue;
        // if (key_down("k")) { ...  -> turn this handler into an On Key trigger.
        if (line.rfind("if (", 0) == 0) {
            std::size_t k1 = line.find("key_down(\"");
            std::size_t k2 = line.find("key(\"");
            std::size_t kd = line.find("key_up(\"");
            std::size_t mc = line.find("mouse_down(");
            if (k1 != std::string::npos || k2 != std::string::npos || kd != std::string::npos) {
                std::size_t s = line.find('"'); std::size_t e = s == std::string::npos ? s : line.find('"', s + 1);
                if (!have) { have = true; }
                cur.trigger = (kd != std::string::npos) ? ActionList::Trigger::OnKeyUp : ActionList::Trigger::OnKey;
                if (s != std::string::npos && e != std::string::npos) cur.triggerKey = line.substr(s + 1, e - s - 1);
                continue;
            }
            if (mc != std::string::npos) { if (!have) have = true; cur.trigger = ActionList::Trigger::OnClick; continue; }
            // Other if(...) -> can't gate cleanly; keep the inner statements, skip the if.
            skipped++; continue;
        }
        if (line == "} else {" || line.rfind("else", 0) == 0) { skipped++; continue; }
        ActionList::Item it;
        if (VsCodeLineToItem(line, it)) { if (!have) have = true; cur.instructions.push_back(it); }
        else skipped++;
    }
    flush();
    return hs;
}


// What must exist for an action to actually do something — shown next to each op so
// a beginner knows what to add first (e.g. a Rigidbody, an Audio Source, a prefab).
// Derived from the op name; returns nullptr when nothing special is needed.
const char* ActionOpRequires(const std::string& op) {
    if (op=="velocity"||op=="impulse"||op=="add_force"||op=="jump"||op=="set_gravity"||op=="set_vx"||op=="set_vy")
        return "a Rigidbody 2D on this object";
    if (op=="velocity3"||op=="impulse3"||op=="force3"||op=="set_vz")
        return "a Rigidbody 3D on this object";
    if (op=="is_moving") return "a Rigidbody on this object";
    if (op=="heal"||op=="hurt"||op=="eat"||op=="drink"||op=="survival"||op=="survival_on")
        return "a Health / Survival component on the object";
    if (op=="use_item") return "a Consumables component on this object";
    if (op=="craft") return "a Crafting component on this object";
    if (op=="give" || op=="take" || op=="has_item") return "an Inventory on this object (or the named object)";
    if (op=="play_sound"||op=="set_volume") return "an Audio Source on this object";
    if (op=="play_anim"||op=="stop_anim"||op=="set_anim"||op=="play_clip"||op=="stop_clip"||
        op=="play_layer"||op=="stop_layer"||op=="clip_speed"||op=="anim_event"||
        op=="play_action"||op=="die"||op=="revive"||op=="is_in_action"||op=="is_dead"||
        op=="dive"||op=="can_dive"||
        op=="sit"||op=="stand_up"||op=="is_sitting"||op=="interact"||
        op=="play_action"||op=="die"||op=="revive"||op=="is_in_action"||op=="is_dead"||op=="hit_react"||
        op=="play_action"||op=="die"||op=="revive"||op=="is_in_action"||op=="is_dead"||op=="roll"||op=="dodge"||
        op=="vault"||op=="mantle"||op=="ledge_grab"||op=="climb_up"||op=="let_go"||op=="shimmy"||op=="is_hanging")
        return "a Character / Animator on this object";
    if (op=="emit"||op=="particles_on") return "a Particle System on this object";
    if (op=="set_text") return "a Text Renderer on this object";
    if (op=="set_sprite"||op=="set_color"||op=="set_texture"||op=="set_mesh"||op=="set_unlit"||op=="set_emissive")
        return "a Sprite / Mesh Renderer on this object";
    if (op=="set_bar") return "a Progress Bar object to target";
    if (op=="spawn"||op=="spawn3"||op=="spawn_at"||op=="spawn_wave"||op=="shoot_at")
        return "an Object Template (.okayprefab) file to spawn";
    if (op=="look_at"||op=="follow"||op=="flee"||op=="orbit"||op=="set_parent"||op=="dist_lt"||
        op=="dist_gt"||op=="exists"||op=="destroy_obj"||op=="set_text_on"||op=="raycast_name"||op=="angle_to")
        return "the named target object to exist in the scene";
    if (op=="net_host_relay"||op=="net_join_relay") return "a reachable relay server (run okayspace-relay)";
    if (op.rfind("net_",0)==0) return "an active network session (Host / Join)";
    if (op.rfind("steam_",0)==0) return "Steam running (built with Steamworks)";
    if (op.rfind("raycast",0)==0) return "a Collider (2D or 3D) in the ray's path";
    if (op=="load_scene"||op=="load_scene_index") return "the target scene file in the project";
    return nullptr;
}
} // namespace oked
