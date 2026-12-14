// The Actions editors and the Inspector widgets around them (ActionsEditor.hpp): object / variable / asset pickers,
// the per-Action editor (DrawActionItem), texture and IK fields, custom shader fields, wrapping rows, ease and tween
// previews, particle gradient and curve editors, component headers, controller part headers and script fields. Moved
// out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 9): only the includes, the namespace
// lines and the linkage of the names main.cpp still uses differ. The rule cards (DrawSimpleRules) and the flow
// graph's op palette (FlowOpPalettePopup) stay in main.cpp for now (an open pull request edits them).
#include "EditorCommon.hpp"
#include "ActionsEditor.hpp"
#include "MainShared.hpp"          // pickers, the managed-component note, ToColor, PeekCodeBuffer (main.cpp)
#include "ConsolePanel.hpp"        // ConsoleLog
#include "EditorWidgets.hpp"       // UiPx, UiEdgeLess, AccentCol, CategoryColor, CategoryGlyph
#include "InspectorPanel.hpp"      // AssetPathPicker, part headers, prefab changes, field tips
#include "ProblemsPanel.hpp"       // ComponentHasDiag, DrawComponentDiagMarker
#include "EditorPanelModels.hpp"   // okaypanels::InspFitText, CompHeaderTitle
#include <cstdarg>

namespace oked {


// A dropdown that picks a scene object by name into arg `idx`, optionally filtered
// to objects that carry a given component kind. "(this object)" stores "".
static void ActionObjectPicker(ActionList::Item& it, std::size_t idx, const char* label,
                               Scene* scene, bool& dirty, int kind /*0 any,1 text,2 bar*/) {
    std::string cur = idx < it.args.size() ? it.args[idx] : std::string{};
    const char* preview = cur.empty() ? "(this object)" : cur.c_str();
    ImGui::SetNextItemWidth(UiPx(120));
    if (ImGui::BeginCombo(label, preview)) {
        if (ImGui::Selectable("(this object)", cur.empty())) {
            while (it.args.size() <= idx) it.args.push_back("");
            it.args[idx] = ""; dirty = true;
        }
        if (scene) for (const auto& up : scene->Objects()) {
            GameObject* g = up.get(); if (!g) continue;
            bool ok = kind == 0
                || (kind == 1 && g->GetComponent<TextRenderer>())
                || (kind == 2 && (g->GetComponent<UIProgressBar>() || g->GetComponent<UIRadialProgress>()));
            if (!ok) continue;
            if (ImGui::Selectable(g->name.c_str(), g->name == cur)) {
                while (it.args.size() <= idx) it.args.push_back("");
                it.args[idx] = g->name; dirty = true;
            }
        }
        // GameObject variables: choosing one stores "$var" so the engine resolves the
        // object by the name held in that variable at runtime (dynamic targets).
        if (scene && kind == 0) {
            bool header = false;
            for (ActionList* al : scene->FindObjectsOfType<ActionList>())
                for (const auto& vd : al->variables) {
                    if (vd.type != 8 || vd.name.empty()) continue;
                    if (!header) { ImGui::Separator(); ImGui::TextDisabled("From a GameObject variable:"); header = true; }
                    std::string ref = "$" + vd.name;
                    if (ImGui::Selectable(ref.c_str(), ref == cur)) {
                        while (it.args.size() <= idx) it.args.push_back("");
                        it.args[idx] = ref; dirty = true;
                    }
                }
        }
        ImGui::EndCombo();
    }
}

// Does this op name a variable in an argument (so we can offer a picker)?
bool ActionOpUsesVar(const std::string& o) {
    return o.rfind("var_", 0) == 0 || o == "set_var" || o == "add_var" || o == "mul_var" ||
           o == "div_var" || o == "rand_var" || o == "clamp_var" || o == "lerp_var" ||
           o == "toggle_var" || o == "copy_var" || o == "add_var_var" || o == "add_score";
}

// Gather every variable name the game is likely to use, so the editor can offer them
// instead of making the user retype names. Pulls from FOUR sources so the list is
// useful even before you've added a single Set Variable action:
//   1. Actions (Set Variable / conditions) already in the scene.
//   2. Names published by stat/health components present on any object.
//   3. Variables referenced by scripts (set/get/set_var/save/prefs...) and UI binds.
//   4. A curated set of common gameplay names (score, health, coins, ...).
static void CollectSceneVarNames(Scene* scene, std::vector<std::string>& out,
                                 bool includeCommon = true) {
    out.clear();
    auto add = [&](const std::string& v) {
        if (!v.empty() && std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    };
    // (4) Common names, suggested only when asked. Pickers pass includeCommon=false so
    // they show ONLY variables that actually exist in the scene, not a curated list.
    if (includeCommon)
        for (const char* v : {"score", "health", "hp", "coins", "lives", "level", "xp",
                              "mana", "ammo", "kills", "time", "highscore", "won", "lost"})
            add(v);
    // Live variables during Play (whatever scripts/actions have actually created).
    for (const auto& kv : ActionList::Vars()) add(kv.first);
    if (!scene) { std::sort(out.begin(), out.end()); return; }

    // (2) Names published by stat/health/survival components anywhere in the scene.
    for (const auto& up : scene->Objects()) {
        GameObject* g = up.get(); if (!g) continue;
        if (g->GetComponent<HealthStat>())   add("health");
        if (g->GetComponent<HungerStat>())   add("hunger");
        if (g->GetComponent<ThirstStat>())   add("thirst");
        if (g->GetComponent<StaminaStat>())  add("stamina");
        if (g->GetComponent<OxygenStat>())   add("oxygen");
        if (g->GetComponent<TemperatureStat>()) add("warmth");
        if (g->GetComponent<SanityStat>())   add("sanity");
        if (g->GetComponent<RadiationStat>())add("radiation");
        if (g->GetComponent<PoisonStat>())   add("poison");
        // (3) UI binds name variables directly.
        if (auto* bb = g->GetComponent<UIBarBind>()) add(bb->var);
        if (auto* tb = g->GetComponent<UITextBind>()) {
            // pull every {token} out of the format string
            const std::string& f = tb->format;
            for (std::size_t i = 0; i + 1 < f.size(); ++i) {
                if (f[i] != '{') continue;
                std::size_t e = f.find('}', i + 1);
                if (e == std::string::npos) break;
                add(f.substr(i + 1, e - i - 1)); i = e;
            }
        }
        // (3) Script sources: pull the first string literal after a var-ish call.
        for (ScriptComponent* sc : g->GetComponents<ScriptComponent>()) {
            const std::string& s = sc->Source();
            static const char* calls[] = {"set_var(", "get_var(", "add_var(", "set(", "get(",
                                          "save(", "load(", "save_prefs(", "load_prefs("};
            for (const char* call : calls) {
                std::size_t p = 0;
                while ((p = s.find(call, p)) != std::string::npos) {
                    std::size_t q = s.find('"', p);
                    std::size_t nl = s.find('\n', p);
                    if (q != std::string::npos && (nl == std::string::npos || q < nl)) {
                        std::size_t r = s.find('"', q + 1);
                        if (r != std::string::npos) add(s.substr(q + 1, r - q - 1));
                    }
                    p += std::strlen(call);
                }
            }
        }
    }
    // (1) Actions already using variables.
    auto scan = [&](const std::vector<ActionList::Item>& items) {
        for (const auto& it : items) {
            if (!ActionOpUsesVar(it.op) || it.args.empty()) continue;
            add(it.args[0]);
            if ((it.op == "copy_var" || it.op == "add_var_var") && it.args.size() > 1) add(it.args[1]);
        }
    };
    for (ActionList* al : scene->FindObjectsOfType<ActionList>()) {
        scan(al->conditions); scan(al->instructions);
        for (const auto& h : al->extraHandlers) { scan(h.conditions); scan(h.instructions); }
        for (const auto& vd : al->variables) {               // (5) explicitly declared variables
            if (vd.type == 3 || vd.type == 4) {              // vectors expose numeric components
                add(vd.name + ".x"); add(vd.name + ".y");
                if (vd.type == 4) add(vd.name + ".z");
            } else if (vd.type == 9) {                       // color exposes r/g/b/a components
                add(vd.name + ".r"); add(vd.name + ".g"); add(vd.name + ".b"); add(vd.name + ".a");
            } else add(vd.name);                             // number/text/bool/int/float/double/gameobject
        }
    }
    std::sort(out.begin(), out.end());
}

// Editable variable-name field with a dropdown of auto-detected variables. Type a new
// name or click ▼ to pick an existing one. Returns true if `value` changed.
static bool VarNamePicker(const char* id, std::string& value, const std::vector<std::string>& vars) {
    bool changed = false;
    ImGui::PushID(id);
    char buf[64]; std::strncpy(buf, value.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    ImGui::SetNextItemWidth(UiPx(96));
    if (ImGui::InputTextWithHint("##vn", "variable", buf, sizeof(buf))) { value = buf; changed = true; }
    ImGui::SameLine(0.0f, 2.0f);
    if (ImGui::ArrowButton("##vnpick", ImGuiDir_Down)) ImGui::OpenPopup("##vnlist");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a detected variable");
    if (ImGui::BeginPopup("##vnlist")) {
        if (vars.empty()) ImGui::TextDisabled("(no variables yet — type a name)");
        for (const auto& v : vars)
            if (ImGui::Selectable(v.c_str(), v == value)) { value = v; changed = true; }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

// Every object name currently in the scene hierarchy (for object-argument pickers).
static void CollectSceneObjectNames(Scene* scene, std::vector<std::string>& out) {
    out.clear();
    if (scene) for (const auto& up : scene->Objects()) {
        GameObject* g = up.get();
        if (g && !g->name.empty() && std::find(out.begin(), out.end(), g->name) == out.end())
            out.push_back(g->name);
    }
    std::sort(out.begin(), out.end());
}

// Every .okayprefab under the project's Assets folder (relative paths, so they can be
// dropped straight into a spawn instruction). Cached per project dir — a directory
// walk every frame would be wasteful.
const std::vector<std::string>& CollectProjectPrefabs() {
    static std::string cachedFor = "\x01";   // sentinel so first call always rescans
    static std::vector<std::string> cache;
    if (cachedFor == g_pickerProjectDir) return cache;
    cachedFor = g_pickerProjectDir;
    cache.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    // Scan the SAME root the Project panel shows, so any prefab visible there is offered
    // here: <project>/Assets when a project is open, else the working directory (which is
    // where the shipped build keeps its Assets next to the exe).
    fs::path root = g_pickerProjectDir.empty() ? fs::absolute(".", ec)
                                               : fs::path(g_pickerProjectDir) / "Assets";
    if (fs::is_directory(root, ec)) {
        for (auto it = fs::recursive_directory_iterator(root, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            if (it->path().extension() == ".okayprefab") {
                fs::path rel = fs::relative(it->path(), root, ec);
                cache.push_back((ec ? it->path() : rel).generic_string());
            }
        }
    }
    std::sort(cache.begin(), cache.end());
    return cache;
}

// Object / prefab name field with a dropdown of everything in the scene (or every
// prefab in the project). Type a literal name, pick from the list, or use "$var" to
// mean "whatever object the variable names" (e.g. the For-Each-Tagged current object).
// Returns true when `value` changed.
bool ObjNamePicker(const char* id, std::string& value, Scene* scene, bool prefab) {
    bool changed = false;
    ImGui::PushID(id);
    // A real dropdown (not a text box): the preview shows the current pick, the list
    // shows every scene object / project prefab, and a "type a name..." field at the top
    // still allows a literal name or "$var" (the For-Each current object).
    const char* preview = value.empty() ? (prefab ? "(pick a prefab)" : "(pick an object)")
                                        : value.c_str();
    ImGui::SetNextItemWidth(prefab ? 170 : 150);
    if (ImGui::BeginCombo("##on", preview)) {
        char cbuf[128];
        std::strncpy(cbuf, value.c_str(), sizeof(cbuf) - 1); cbuf[sizeof(cbuf) - 1] = '\0';
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##oncustom",
                prefab ? "type a prefab path" : "type a name or $var", cbuf, sizeof(cbuf))) {
            value = cbuf; changed = true;
        }
        ImGui::Separator();
        if (prefab) {
            const auto& pf = CollectProjectPrefabs();
            if (pf.empty()) ImGui::TextDisabled("(no .okayprefab files found)");
            for (const auto& p : pf)
                if (ImGui::Selectable(p.c_str(), p == value)) { value = p; changed = true; ImGui::CloseCurrentPopup(); }
        } else {
            std::vector<std::string> names; CollectSceneObjectNames(scene, names);
            if (names.empty()) ImGui::TextDisabled("(no objects in scene)");
            for (const auto& n : names)
                if (ImGui::Selectable(n.c_str(), n == value)) { value = n; changed = true; ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(prefab ? "Pick a prefab from the project (or type a path)"
                                 : "Pick an object from the scene (or type a name / $var)");
    ImGui::PopID();
    return changed;
}

// Project files matching any of `exts` (scanned on demand — only while a popup is open).
static std::vector<std::string> ScanProjectFiles(std::initializer_list<const char*> exts) {
    std::vector<std::string> out;
    namespace fs = std::filesystem; std::error_code ec;
    fs::path root = g_pickerProjectDir.empty() ? fs::absolute(".", ec)
                                               : fs::path(g_pickerProjectDir) / "Assets";
    if (fs::is_directory(root, ec))
        for (auto it = fs::recursive_directory_iterator(root, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            std::string e = it->path().extension().string();
            for (const char* x : exts) if (e == x) {
                fs::path rel = fs::relative(it->path(), root, ec);
                out.push_back((ec ? it->path() : rel).generic_string()); break;
            }
        }
    std::sort(out.begin(), out.end());
    return out;
}

// Asset-path field with a ▼ dropdown of matching project files. Type a path or pick one.
static bool AssetPicker(const char* id, std::string& value, std::initializer_list<const char*> exts, const char* hint) {
    bool changed = false;
    ImGui::PushID(id);
    char buf[128]; std::strncpy(buf, value.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    ImGui::SetNextItemWidth(UiPx(150));
    if (ImGui::InputTextWithHint("##ap", hint, buf, sizeof(buf))) { value = buf; changed = true; }
    ImGui::SameLine(0.0f, 2.0f);
    if (ImGui::ArrowButton("##app", ImGuiDir_Down)) ImGui::OpenPopup("##aplist");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a file from the project");
    if (ImGui::BeginPopup("##aplist")) {
        auto files = ScanProjectFiles(exts);
        if (files.empty()) ImGui::TextDisabled("(none in Assets)");
        for (const auto& f : files) if (ImGui::Selectable(f.c_str(), f == value)) { value = f; changed = true; }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

// Which argument index (if any) names a scene object or a prefab file, so the editor
// can offer a picker instead of a bare text box. Sets `prefab` for spawn-style ops.
static int ActionOpObjArg(const std::string& op, bool& prefab) {
    prefab = false;
    if (op=="spawn"||op=="spawn3"||op=="spawn_at"||op=="spawn_wave"||op=="shoot_at") { prefab = true; return 0; }
    if (op=="look_at"||op=="follow"||op=="flee"||op=="orbit"||op=="set_parent"||
        op=="dist_lt"||op=="dist_gt"||op=="exists"||op=="destroy_obj"||op=="angle_to"||
        op=="obj_has_tag"||op=="obj_active")
        return 0;
    return -1;
}

// If this op takes a Vector2/Vector3 argument, return the component count (2 or 3) and
// set `start` to the arg index it begins at (0, or 1 for spawn's prefab-then-position).
// 0 = not a vector op.
static int ActionOpVecComps(const std::string& op, int& start) {
    start = 0;
    if (op=="move"||op=="set_pos"||op=="set_scale3"||op=="velocity3"||op=="impulse3"||
        op=="force3"||op=="set_light"||op=="rotate"||op=="set_rotation3") return 3;
    if (op=="velocity"||op=="impulse"||op=="set_cam") return 2;
    if (op=="spawn") { start = 1; return 2; }
    if (op=="spawn3"||op=="net_spawn"||op=="net_spawn_owned") { start = 1; return 3; }
    return 0;
}

// If this op takes a single numeric argument, return a label for it (else nullptr) so
// the editor can show one DragFloat instead of a bare text box.
static const char* ActionOpScalarLabel(const std::string& op) {
    if (op == "wait") return "seconds";
    if (op == "heal" || op == "hurt" || op == "eat" || op == "drink") return "amount";
    if (op == "jump") return "force";
    if (op == "set_gravity") return "gravity";
    if (op == "set_x" || op == "set_y" || op == "set_z") return "value";
    if (op == "set_vx" || op == "set_vy" || op == "set_vz") return "velocity";
    if (op == "set_volume") return "volume";
    if (op == "clip_speed") return "speed";
    if (op == "set_time_scale" || op == "time_scale") return "scale";
    return nullptr;
}

// Draw N split X/Y/Z drag fields editing it.args[start .. start+N-1]. Color-coded like
// the Transform inspector. Returns true if any component changed.
static bool VectorFields(ActionList::Item& it, int start, int n, bool& dirty) {
    static const char* labels[3] = {"X", "Y", "Z"};
    static const ImU32 cols[3] = {IM_COL32(224,84,84,255), IM_COL32(122,196,122,255), IM_COL32(88,148,232,255)};
    bool changed = false;
    for (int k = 0; k < n; ++k) {
        int ai = start + k;
        float v = (ai < (int)it.args.size()) ? (float)std::atof(it.args[ai].c_str()) : 0.0f;
        if (k) ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(cols[k]), "%s", labels[k]);
        ImGui::SameLine(0.0f, 3.0f);
        ImGui::SetNextItemWidth(UiPx(58));
        char cid[16]; std::snprintf(cid, sizeof(cid), "##vec%d", k);
        if (ImGui::DragFloat(cid, &v, 0.1f, 0.0f, 0.0f, "%.3g")) {
            while ((int)it.args.size() <= ai) it.args.push_back("0");
            char b[32]; std::snprintf(b, sizeof(b), "%g", v); it.args[ai] = b;
            dirty = true; changed = true;
        }
    }
    return changed;
}

int DrawActionItem(ActionList::Item& it, const ActionOpInfo* ops, int nops,
                          int id, bool& dirty, Scene* scene) {
    int action = 0;
    ImGui::PushID(id);
    if (it.op.empty()) it.op = ops[0].op;
    int cur = 0;
    for (int i = 0; i < nops; ++i) if (it.op == ops[i].op) cur = i;
    // Friendly, grouped dropdown with a search box at the top (type to filter across
    // labels / ids / descriptions) and a hover description per choice.
    ImGui::SetNextItemWidth(UiPx(168));
    if (ImGui::BeginCombo("##op", ops[cur].label)) {
        static char opq[48] = "";
        if (ImGui::IsWindowAppearing()) { opq[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##opq", "Search actions...", opq, sizeof(opq));
        ImGui::Separator();
        std::string ql = opq;
        for (auto& c : ql) c = (char)std::tolower((unsigned char)c);
        auto lc = [](std::string s){ for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; };
        const char* lastGroup = nullptr;
        int shown = 0;
        for (int i = 0; i < nops; ++i) {
            if (!ql.empty()) {
                bool hitm = lc(ops[i].label).find(ql) != std::string::npos ||
                            lc(ops[i].op).find(ql) != std::string::npos ||
                            (ops[i].desc && lc(ops[i].desc).find(ql) != std::string::npos);
                if (!hitm) continue;
            } else if (ops[i].group && (!lastGroup || std::strcmp(ops[i].group, lastGroup) != 0)) {
                SectionHeader(ops[i].group); lastGroup = ops[i].group;
            }
            if (ImGui::Selectable(ops[i].label, i == cur)) { it.op = ops[i].op; dirty = true; }
            if (ImGui::IsItemHovered() && ops[i].desc[0]) ImGui::SetTooltip("%s", ops[i].desc);
            ++shown;
        }
        if (shown == 0) ImGui::TextDisabled("No actions match \"%s\".", opq);
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered() && ops[cur].desc[0]) ImGui::SetTooltip("%s", ops[cur].desc);
    ImGui::SameLine();
    // Friendly editor for the raycast family: a Direction dropdown + Distance, plus
    // a Tag/Object field (raycast_tag / raycast_name) and a Prefix (the store-hit
    // instruction). Falls through to the generic text field for every other op.
    bool isRay = it.op.rfind("raycast", 0) == 0;
    if (isRay) {
        bool isTag  = (it.op == "raycast_tag");
        bool isName = (it.op == "raycast_name");
        bool isInstr = (ops == kInstrOps);          // the store-hit instruction
        std::size_t dirIdx = (isTag || isName) ? 1 : 0;
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back("");
            it.args[i] = v; dirty = true;
        };
        // Tag / target-object field comes first for the filtered variants.
        if (isTag || isName) {
            char tb[96]; std::strncpy(tb, getArg(0).c_str(), sizeof(tb)-1); tb[sizeof(tb)-1]='\0';
            ImGui::SetNextItemWidth(UiPx(96));
            if (ImGui::InputTextWithHint("##rtgt", isTag ? "tag" : "object", tb, sizeof(tb))) setArg(0, tb);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(isTag ? "Only count hits on objects with this tag." : "Only count a hit on this exact object (by name).");
            ImGui::SameLine();
        }
        // Direction dropdown. "Toward Object" stores the token "toward:<name>".
        static const char* dlabel[] = {"Forward","Back","Up","Down","Left","Right","Toward Object"};
        static const char* dtok[]   = {"forward","back","up","down","left","right","toward"};
        std::string curTok = getArg(dirIdx);
        int di = 0; for (int k=0;k<6;k++) if (curTok==dtok[k]) di=k;
        bool toward = curTok.rfind("toward:",0)==0 || curTok=="toward";
        if (toward) di = 6;
        ImGui::SetNextItemWidth(UiPx(110));
        if (ImGui::Combo("##rdir", &di, dlabel, IM_ARRAYSIZE(dlabel))) {
            if (di < 6) setArg(dirIdx, dtok[di]);
            else setArg(dirIdx, "toward:" + (curTok.rfind("toward:",0)==0 ? curTok.substr(7) : std::string()));
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Which way the ray points (relative to this object's facing),\nor 'Toward Object' to aim at a named object.");
        // When aiming toward an object, show the object-name field.
        if (di == 6) {
            ImGui::SameLine();
            std::string nm = curTok.rfind("toward:",0)==0 ? curTok.substr(7) : std::string();
            char nb[96]; std::strncpy(nb, nm.c_str(), sizeof(nb)-1); nb[sizeof(nb)-1]='\0';
            ImGui::SetNextItemWidth(UiPx(96));
            if (ImGui::InputTextWithHint("##rtoward", "object", nb, sizeof(nb))) setArg(dirIdx, "toward:" + std::string(nb));
        }
        // Distance.
        ImGui::SameLine();
        float dist = getArg(dirIdx+1).empty() ? 100.0f : (float)std::atof(getArg(dirIdx+1).c_str());
        ImGui::SetNextItemWidth(UiPx(70));
        if (ImGui::DragFloat("##rdist", &dist, 0.25f, 0.0f, 100000.0f, "%.1f")) setArg(dirIdx+1, std::to_string(dist));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How far the ray reaches.");
        // Store-hit instruction: a variable prefix (defaults to 'ray').
        if (isInstr) {
            ImGui::SameLine();
            char pb[64]; std::strncpy(pb, getArg(dirIdx+2).c_str(), sizeof(pb)-1); pb[sizeof(pb)-1]='\0';
            ImGui::SetNextItemWidth(UiPx(70));
            if (ImGui::InputTextWithHint("##rpre", "prefix", pb, sizeof(pb))) setArg(dirIdx+2, pb);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stores <prefix>_hit/_dist/_x/_y/_z, _nx/_ny/_nz (normal),\nand text _name/_tag (what it hit — compare with str_eq).");
        }
        // Optional filters, stored as trailing tokens (h: / ig: / only:)
        // that always sit AFTER the positional args so setting the prefix never clobbers
        // them (and vice-versa).
        std::size_t baseCount = dirIdx + (isInstr ? 3 : 2);   // direction, distance[, prefix]
        auto getMod = [&](const char* p) -> std::string {
            std::size_t pl = std::strlen(p);
            for (auto& a : it.args) if (a.rfind(p, 0) == 0) return a.substr(pl);
            return std::string();
        };
        auto setMod = [&](const char* p, const std::string& v) {
            it.args.erase(std::remove_if(it.args.begin(), it.args.end(),
                          [&](const std::string& a){ return a.rfind(p, 0) == 0; }), it.args.end());
            while (it.args.size() < baseCount) it.args.push_back("");   // keep positional slots intact
            if (!v.empty()) it.args.push_back(std::string(p) + v);
            dirty = true;
        };
        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        float startH = getMod("h:").empty() ? 0.0f : (float)std::atof(getMod("h:").c_str());
        ImGui::SetNextItemWidth(UiPx(64));
        if (ImGui::DragFloat("start Y", &startH, 0.05f, -100.0f, 100.0f, "%.2f"))
            setMod("h:", startH == 0.0f ? std::string() : std::to_string(startH));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Raise/lower where the ray starts (off the feet).");
        ImGui::SameLine();
        char igb[48]; std::strncpy(igb, getMod("ig:").c_str(), sizeof(igb)-1); igb[sizeof(igb)-1]='\0';
        ImGui::SetNextItemWidth(UiPx(80));
        if (ImGui::InputTextWithHint("ignore", "tag", igb, sizeof(igb))) setMod("ig:", igb);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ignore objects with this tag (pass through them).");
        ImGui::SameLine();
        char onb[48]; std::strncpy(onb, getMod("only:").c_str(), sizeof(onb)-1); onb[sizeof(onb)-1]='\0';
        ImGui::SetNextItemWidth(UiPx(80));
        if (ImGui::InputTextWithHint("only", "tag", onb, sizeof(onb))) setMod("only:", onb);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Only hit objects with this tag (like a layer mask).");
        // Thick ray, collider layers and triggers (r: / lm: / nt: tokens).
        ImGui::SameLine();
        float rad = getMod("r:").empty() ? 0.0f : (float)std::atof(getMod("r:").c_str());
        ImGui::SetNextItemWidth(UiPx(56));
        if (ImGui::DragFloat("radius", &rad, 0.02f, 0.0f, 50.0f, "%.2f"))
            setMod("r:", rad <= 0.0f ? std::string() : std::to_string(rad));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 = a thin ray. Above 0 casts a ball of this radius instead\n(a sphere cast), so it can't slip through small gaps.");
        ImGui::SameLine();
        char lmb[64]; std::strncpy(lmb, getMod("lm:").c_str(), sizeof(lmb)-1); lmb[sizeof(lmb)-1]='\0';
        ImGui::SetNextItemWidth(UiPx(80));
        if (ImGui::InputTextWithHint("layers", "all", lmb, sizeof(lmb))) setMod("lm:", lmb);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Only hit colliders on these layers: numbers or names,\nseparated by commas (e.g. 0,3 or Default,Enemy).\nStart with ! to hit everything EXCEPT them. Blank = all.");
        ImGui::SameLine();
        bool skipTrig = getMod("nt:") == "1";
        if (ImGui::Checkbox("skip triggers", &skipTrig)) setMod("nt:", skipTrig ? "1" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pass through trigger colliders (pickups, zones)\nand only hit solid ones.");
    } else if (it.op == "set_text" || it.op == "set_text_on" || it.op == "set_bar" ||
               it.op == "get_prefs") {
        // Friendly, fields so it's clear WHAT you're setting and WHAT
        // you're reading — instead of one cryptic space-separated box.
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        auto setRest = [&](std::size_t start, const std::string& v) {  // text may contain spaces
            it.args.resize(start);
            std::stringstream ss(v); std::string t; while (ss >> t) it.args.push_back(t);
            dirty = true;
        };
        auto restOf = [&](std::size_t start) {
            std::string s; for (std::size_t k = start; k < it.args.size(); ++k) { if (!s.empty()) s += ' '; s += it.args[k]; } return s;
        };
        auto textField = [&](const char* lbl, std::size_t start, const char* hint) {
            char tb[256]; std::strncpy(tb, restOf(start).c_str(), sizeof(tb) - 1); tb[sizeof(tb) - 1] = '\0';
            ImGui::SetNextItemWidth(UiPx(150));
            if (ImGui::InputTextWithHint(lbl, hint, tb, sizeof(tb))) setRest(start, tb);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Type words. {name} inserts a variable's live value, e.g. Health: {health}");
        };
        auto varField = [&](const char* lbl, std::size_t i, const char* hint) {
            char vb[96]; std::strncpy(vb, getArg(i).c_str(), sizeof(vb) - 1); vb[sizeof(vb) - 1] = '\0';
            ImGui::SetNextItemWidth(UiPx(96));
            if (ImGui::InputTextWithHint(lbl, hint, vb, sizeof(vb))) setArg(i, vb);
        };
        if (it.op == "set_text") {
            textField("Text", 0, "Health: {health}");
        } else if (it.op == "set_text_on") {
            ActionObjectPicker(it, 0, "On", scene, dirty, /*text*/1);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Which Text object to set.");
            ImGui::SameLine(); textField("=", 1, "Health: {health}");
        } else if (it.op == "set_bar") {
            ActionObjectPicker(it, 0, "Bar", scene, dirty, /*bar*/2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Which Progress Bar / Radial to fill.");
            // The source variable is a real picker (auto-detected: health/stat scripts,
            // UI binds, script vars, ...) so you don't have to know/retype the name.
            ImGui::SameLine(); ImGui::TextUnformatted("from"); ImGui::SameLine();
            std::vector<std::string> barVars; CollectSceneVarNames(scene, barVars, /*includeCommon*/false);
            std::string bv = getArg(1);
            if (VarNamePicker("barfrom", bv, barVars)) setArg(1, bv);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The variable to read (its value / Max = the fill).");
            // Max is optional: blank = auto (use the stat's own cap, e.g. healthMax).
            char mb[32]; std::strncpy(mb, getArg(2).c_str(), sizeof(mb) - 1); mb[sizeof(mb) - 1] = '\0';
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
            if (ImGui::InputTextWithHint("max", "auto", mb, sizeof(mb),
                                         ImGuiInputTextFlags_CharsDecimal)) {
                if (mb[0] == '\0') { if (it.args.size() > 2) it.args.resize(2); dirty = true; }
                else setArg(2, mb);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Leave blank to auto-fill from the stat's own max\n(e.g. health uses healthMax). Or type a fixed max.");
        } else { // get_prefs: read a saved value into a variable
            varField("Into Var", 0, "hp");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The variable to store the value in.");
            ImGui::SameLine(); varField("= Saved", 1, "health");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The saved-value/stat name to read (e.g. health, published by the Health component).");
        }
    } else if (it.op == "key" || it.op == "key_down" || it.op == "key_up") {
        // Key conditions pick from a dropdown of all keys (no free text).
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        std::string k = it.args.empty() ? std::string() : it.args[0];
        ImGui::TextUnformatted("Key"); ImGui::SameLine();
        if (KeyPicker("condkey", k, dirty)) setArg(0, k);
    } else if (it.op == "has_tag" || it.op == "any_with_tag" || it.op == "tag_count_gt" ||
               it.op == "tag_count_lt" || it.op == "for_each_tag") {
        // Tag argument comes from a picker (scene tags + presets); second field varies.
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        std::string t0 = getArg(0);
        ImGui::TextUnformatted("Tag"); ImGui::SameLine();
        if (TagPicker("tagp", t0, scene)) setArg(0, t0);
        if (it.op == "tag_count_gt" || it.op == "tag_count_lt") {
            ImGui::SameLine(); ImGui::TextUnformatted(it.op == "tag_count_gt" ? ">" : "<"); ImGui::SameLine();
            int cnt = (int)std::atof(getArg(1).c_str()); ImGui::SetNextItemWidth(UiPx(70));
            if (ImGui::DragInt("##tcnt", &cnt, 0.1f, 0, 100000)) setArg(1, std::to_string(cnt));
        } else if (it.op == "for_each_tag") {
            ImGui::SameLine(); ImGui::TextUnformatted("into"); ImGui::SameLine();
            char nb[64]; std::strncpy(nb, getArg(1).c_str(), sizeof(nb) - 1); nb[sizeof(nb) - 1] = '\0';
            ImGui::SetNextItemWidth(UiPx(100));
            if (ImGui::InputTextWithHint("##fetn", "name-var", nb, sizeof(nb))) setArg(1, nb);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The current object's name goes in this variable — use it as $name in object fields.");
        }
    } else if (it.op == "set_color_var") {
        // Pick a Color-typed variable by its base name (engine reads .r/.g/.b/.a).
        std::string cur0 = it.args.empty() ? std::string() : it.args[0];
        const char* prev = cur0.empty() ? "(pick color var)" : cur0.c_str();
        ImGui::SetNextItemWidth(UiPx(160));
        if (ImGui::BeginCombo("##colvar", prev)) {
            bool any = false;
            if (scene) for (ActionList* al : scene->FindObjectsOfType<ActionList>())
                for (const auto& vd : al->variables) {
                    if (vd.type != 9 || vd.name.empty()) continue;
                    any = true;
                    if (ImGui::Selectable(vd.name.c_str(), vd.name == cur0)) {
                        if (it.args.empty()) it.args.push_back(""); it.args[0] = vd.name; dirty = true;
                    }
                }
            if (!any) ImGui::TextDisabled("No Color variables yet — add one in Variables.");
            ImGui::EndCombo();
        }
    } else if (it.op == "set_color") {
        // A real color swatch/picker instead of typing r g b [a].
        auto argF = [&](std::size_t i, float d) { return i < it.args.size() && !it.args[i].empty() ? (float)std::atof(it.args[i].c_str()) : d; };
        float col[4] = { argF(0, 1.0f), argF(1, 1.0f), argF(2, 1.0f), argF(3, 1.0f) };
        ImGui::SetNextItemWidth(UiPx(220));
        if (ImGui::ColorEdit4("##setcol", col, ImGuiColorEditFlags_AlphaBar)) {
            it.args.clear();
            for (int k = 0; k < 4; ++k) { char b[16]; std::snprintf(b, sizeof(b), "%g", col[k]); it.args.push_back(b); }
            dirty = true;
        }
    } else if (it.op == "load_scene") {
        std::string s0 = it.args.empty() ? std::string() : it.args[0];
        ImGui::TextUnformatted("Scene"); ImGui::SameLine();
        if (AssetPicker("scn", s0, {".okayscene"}, "scene file")) {
            if (it.args.empty()) it.args.push_back(""); it.args[0] = s0; dirty = true;
        }
    } else if (it.op == "set_sprite" || it.op == "set_texture") {
        std::string s0 = it.args.empty() ? std::string() : it.args[0];
        ImGui::TextUnformatted("Image"); ImGui::SameLine();
        if (AssetPicker("img", s0, {".png", ".jpg", ".jpeg", ".bmp", ".tga"}, "image file")) {
            if (it.args.empty()) it.args.push_back(""); it.args[0] = s0; dirty = true;
        }
    } else if (it.op == "play_clip") {
        std::string s0 = it.args.empty() ? std::string() : it.args[0];
        ImGui::TextUnformatted("Clip"); ImGui::SameLine();
        if (ClipPicker("pclip", s0, scene)) { if (it.args.empty()) it.args.push_back(""); it.args[0] = s0; dirty = true; }
    } else if (it.op == "while" || it.op == "if_goto" || it.op == "vars_cmp") {
        // Friendly comparison editor: variable picker + operator dropdown + value
        // (+ a jump target for if_goto), so nobody has to remember the "lt"/"gt" tokens.
        // For vars_cmp the right-hand side is ANOTHER variable picker, not a value.
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        std::vector<std::string> vars; CollectSceneVarNames(scene, vars, /*includeCommon*/false);
        std::string v0 = getArg(0);
        if (VarNamePicker("wv", v0, vars)) setArg(0, v0);
        static const char* opLabels[] = {"<", "<=", "==", "!=", ">=", ">"};
        static const char* opTokens[] = {"lt", "le", "eq", "neq", "ge", "gt"};
        std::string curOp = getArg(1); int oi = 0;
        for (int k = 0; k < 6; ++k) if (curOp == opTokens[k] || curOp == opLabels[k]) oi = k;
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(52));
        if (ImGui::Combo("##wop", &oi, opLabels, 6)) setArg(1, opTokens[oi]);
        else if (curOp.empty()) setArg(1, opTokens[oi]);
        ImGui::SameLine();
        if (it.op == "vars_cmp") {          // right side is a second variable
            std::string v2 = getArg(2);
            if (VarNamePicker("wv2", v2, vars)) setArg(2, v2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The second variable to compare against.");
        } else {
        char vb[64]; std::strncpy(vb, getArg(2).c_str(), sizeof(vb) - 1); vb[sizeof(vb) - 1] = '\0';
        ImGui::SetNextItemWidth(UiPx(70));
        if (ImGui::InputTextWithHint("##wval", "value", vb, sizeof(vb))) setArg(2, vb);
        }
        if (it.op == "if_goto") {
            ImGui::SameLine(); ImGui::TextUnformatted("goto"); ImGui::SameLine();
            char tb[64]; std::strncpy(tb, getArg(3).c_str(), sizeof(tb) - 1); tb[sizeof(tb) - 1] = '\0';
            ImGui::SetNextItemWidth(UiPx(90));
            if (ImGui::InputTextWithHint("##wtgt", "label / line", tb, sizeof(tb))) setArg(3, tb);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("A label name or an instruction line number to jump to.");
        }
    } else if (bool _pf = false; ActionOpObjArg(it.op, _pf) == 0) {
        // The first argument names a scene object (or a prefab file). Offer a dropdown
        // of everything in the hierarchy / project so the user never has to type/guess
        // a name; extra args (distance, speed, tag, ...) stay a plain value box.
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        std::string o0 = getArg(0);
        if (ObjNamePicker("o0", o0, scene, _pf)) setArg(0, o0);
        int vstart = 0, vn = ActionOpVecComps(it.op, vstart);
        if (vn && vstart == 1) {          // spawn-style: prefab, then a position vector
            ImGui::SameLine(); ImGui::TextDisabled("at"); ImGui::SameLine();
            VectorFields(it, vstart, vn, dirty);
        } else if (it.op == "obj_has_tag") {   // object + a tag picker
            ImGui::SameLine(); ImGui::TextUnformatted("has tag"); ImGui::SameLine();
            std::string t1 = getArg(1);
            if (TagPicker("ohttag", t1, scene)) setArg(1, t1);
        } else if (ops[cur].hint[0]) {    // remaining value(s) after the object/prefab name
            ImGui::SameLine();
            std::string joined;
            for (std::size_t k = 1; k < it.args.size(); ++k) { if (!joined.empty()) joined += ' '; joined += it.args[k]; }
            char buf[128]; std::strncpy(buf, joined.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
            ImGui::SetNextItemWidth(UiEdgeLess(78));
            if (ImGui::InputTextWithHint("##oval", ops[cur].hint, buf, sizeof(buf))) {
                std::string name = getArg(0);
                it.args.clear(); it.args.push_back(name);
                std::stringstream ss(buf); std::string tok;
                while (ss >> tok) it.args.push_back(tok);
                dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Values: %s", ops[cur].hint);
        }
    } else if (it.op == "move_to" || it.op == "rotate_to" || it.op == "scale_to") {
        // X/Y/Z target + a speed field.
        VectorFields(it, 0, 3, dirty);
        ImGui::SameLine(); ImGui::TextUnformatted("speed"); ImGui::SameLine();
        float sp = it.args.size() > 3 ? (float)std::atof(it.args[3].c_str()) : 1.0f;
        ImGui::SetNextItemWidth(UiPx(70));
        if (ImGui::DragFloat("##mtsp", &sp, 0.1f, 0.0f, 100000.0f, "%.3g")) {
            while (it.args.size() <= 3) it.args.push_back("0");
            char b[16]; std::snprintf(b, sizeof(b), "%g", sp); it.args[3] = b; dirty = true;
        }
    } else if (int _vs = 0, _vn = ActionOpVecComps(it.op, _vs); _vn && _vs == 0) {
        // Pure vector op (move, velocity, set_pos, rotate, ...): split X/Y/Z fields.
        VectorFields(it, 0, _vn, dirty);
    } else if (ActionOpUsesVar(it.op)) {
        // Variable name(s) come from a picker (auto-detected from the scene), so you
        // don't retype names; any remaining args stay a plain value box.
        std::vector<std::string> vars; CollectSceneVarNames(scene, vars, /*includeCommon*/false);
        auto getArg = [&](std::size_t i) { return i < it.args.size() ? it.args[i] : std::string{}; };
        auto setArg = [&](std::size_t i, const std::string& v) {
            while (it.args.size() <= i) it.args.push_back(""); it.args[i] = v; dirty = true;
        };
        bool twoVar = (it.op == "copy_var" || it.op == "add_var_var");
        std::string v0 = getArg(0);
        if (VarNamePicker("v0", v0, vars)) setArg(0, v0);
        if (twoVar) {
            ImGui::SameLine();
            std::string v1 = getArg(1);
            if (VarNamePicker("v1", v1, vars)) setArg(1, v1);
        } else if (ops[cur].hint[0]) {   // value(s) after the variable name
            ImGui::SameLine();
            std::string joined;
            for (std::size_t k = 1; k < it.args.size(); ++k) { if (!joined.empty()) joined += ' '; joined += it.args[k]; }
            char buf[128]; std::strncpy(buf, joined.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
            ImGui::SetNextItemWidth(UiEdgeLess(78));
            if (ImGui::InputTextWithHint("##vval", "value", buf, sizeof(buf))) {
                std::string name = getArg(0);
                it.args.clear(); it.args.push_back(name);
                std::stringstream ss(buf); std::string tok;
                while (ss >> tok) it.args.push_back(tok);
                dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Values: %s", ops[cur].hint);
        }
    } else if (const char* slabel = ActionOpScalarLabel(it.op)) {
        // Single number → one labelled DragFloat instead of a text box.
        float v = it.args.empty() ? 0.0f : (float)std::atof(it.args[0].c_str());
        ImGui::TextUnformatted(slabel); ImGui::SameLine();
        ImGui::SetNextItemWidth(UiPx(90));
        if (ImGui::DragFloat("##scal", &v, 0.05f, 0.0f, 0.0f, "%.3g")) {
            char b[32]; std::snprintf(b, sizeof(b), "%g", v);
            it.args.clear(); it.args.push_back(b); dirty = true;
        }
    } else {
    std::string joined;
    for (auto& a : it.args) { if (!joined.empty()) joined += ' '; joined += a; }
    char buf[256];
    std::strncpy(buf, joined.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    ImGui::SetNextItemWidth(UiEdgeLess(78));
    const char* hint = ops[cur].hint[0] ? ops[cur].hint : "(no values needed)";
    if (ImGui::InputTextWithHint("##args", hint, buf, sizeof(buf))) {
        it.args.clear();
        std::stringstream ss(buf); std::string tok;
        while (ss >> tok) it.args.push_back(tok);
        dirty = true;
    }
    if (ImGui::IsItemHovered() && ops[cur].hint[0]) ImGui::SetTooltip("Values: %s", ops[cur].hint);
    }
    ImGui::SameLine(); if (ImGui::SmallButton("^")) action = 2;
    ImGui::SameLine(); if (ImGui::SmallButton("v")) action = 3;
    ImGui::SameLine(); if (ImGui::SmallButton("X")) { action = 1; dirty = true; }
    // Spell out what this action needs to work, so it's obvious what to add first.
    if (const char* rq = ActionOpRequires(it.op))
        ImGui::TextColored(ImVec4(0.60f, 0.64f, 0.72f, 1.0f), "   needs %s", rq);
    ImGui::PopID();
    return action;
}

// Apply a DrawActionItem reorder/remove result to a list at index i; returns
// the next index to visit.
static std::size_t ApplyItemAction(std::vector<ActionList::Item>& list, std::size_t i,
                                   int action, bool& dirty) {
    if (action == 1) { list.erase(list.begin() + i); return i; }
    if (action == 2 && i > 0) { std::swap(list[i], list[i - 1]); dirty = true; }
    if (action == 3 && i + 1 < list.size()) { std::swap(list[i], list[i + 1]); dirty = true; }
    return i + 1;
}

// A small inline preview under an image-path field; hovering zooms it in a
// tooltip; right-click offers "Show in Project".
void TexFieldThumb(const std::string& path) {
    if (path.empty()) return;
    okay::ui2d::Tex t = GetThumb(path);
    if (!t) return;
    ImGui::PushID(path.c_str());
    ImGui::Image((ImTextureID)t, ImVec2(40, 40));
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::Image((ImTextureID)t, ImVec2(180, 180));
        ImGui::TextDisabled("%s  (right-click to find in Project)", path.c_str());
        ImGui::EndTooltip();
    }
    if (ImGui::BeginPopupContextItem("##thumbctx")) {
        if (ImGui::MenuItem("Show in Project")) {
            g_pingAsset = path;
            g_showProject = true;
            ImGui::SetWindowFocus("Project");
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

// Find a descendant bone of `root` whose lowercase name contains one of `keys`,
// on the requested side (-1 left, +1 right, 0 = side-less), skipping names that
// contain an `exclude` substring. Used by the IK inspectors' Auto-Detect buttons.
GameObject* FindBone(EditorState& ed, GameObject* root,
                            std::initializer_list<const char*> keys, int side,
                            std::initializer_list<const char*> exclude) {
    for (const auto& up : ed.scene().Objects()) {
        GameObject* g = up.get();
        if (!g || !g->IsSelfOrDescendantOf(root)) continue;
        std::string nm = g->name;
        for (auto& c : nm) c = (char)std::tolower((unsigned char)c);
        auto endsW = [&](const char* k) {
            std::size_t kl = std::strlen(k);
            return nm.size() >= kl && nm.compare(nm.size() - kl, kl, k) == 0;
        };
        bool isLeft  = nm.find("left")  != std::string::npos || nm.rfind("l_", 0) == 0 || endsW("_l") || endsW(".l");
        bool isRight = nm.find("right") != std::string::npos || nm.rfind("r_", 0) == 0 || endsW("_r") || endsW(".r");
        if (side < 0 && !isLeft) continue;
        if (side > 0 && !isRight) continue;
        if (side == 0 && (isLeft || isRight)) continue;
        bool skip = false;
        for (const char* e : exclude) if (nm.find(e) != std::string::npos) { skip = true; break; }
        if (skip) continue;
        for (const char* k : keys) if (nm.find(k) != std::string::npos) return g;
    }
    return nullptr;
}

// World position of a named bone under `root`, else `fallback`. Used to seed an
// IK target/pole helper at a sensible spot (the current hand/foot/head).
Vec3 IKBonePos(EditorState& ed, GameObject* root, const std::string& name, const Vec3& fallback) {
    if (!name.empty() && root) {
        for (const auto& up : ed.scene().Objects()) {
            GameObject* g = up.get();
            if (g && g->transform && g->name == name && g->IsSelfOrDescendantOf(root))
                return g->transform->Position();
        }
    }
    return fallback;
}

// Spawn a world-space IK target/pole helper object at `pos`, select it so it can
// be dragged with the normal move gizmo, and return its (possibly uniquified)
// name to store in the IK component's *Name field. This turns numeric-only IK
// targets into draggable scene handles without a bespoke 3D drag tool.
std::string MakeIKHelper(EditorState& ed, GameObject* owner,
                                const std::string& suffix, const Vec3& pos) {
    std::string base = (owner ? owner->name + " " : std::string()) + suffix;
    ed.PushUndo();
    GameObject* g = ed.CreateEmpty(base);
    if (!g) return {};
    if (g->transform) g->transform->SetPosition(pos);
    ed.Select(g);
    ed.dirty = true;
    ConsoleLog("Created IK helper '" + g->name + "' — drag it in the Scene view to move the target.");
    return g->name;
}

// Inspector widget for one IK joint limit, shared by every IK inspector that
// grows limits: type, the angle ranges the type uses, auto axes and a humanoid
// preset menu. Returns true when anything changed.
bool IKJointLimitUI(const char* label, IKJointLimit& l) {
    bool ch = false;
    ImGui::PushID(label);
    int ty = (int)l.type;
    ImGui::SetNextItemWidth(UiPx(150));
    if (ImGui::Combo(label, &ty, "None\0Hinge (elbow / knee)\0Ball (shoulder / hip)\0")) { l.type = (IKJointLimit::Type)ty; ch = true; }
    ImGui::SameLine();
    if (ImGui::SmallButton("Preset")) ImGui::OpenPopup("ikjlpreset");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Humanoid presets: sensible angles for each joint.");
    if (ImGui::BeginPopup("ikjlpreset")) {
        struct { const char* n; IKJointLimit v; } ps[] = {
            {"Elbow", IKJointLimit::Elbow()}, {"Knee", IKJointLimit::Knee()},
            {"Shoulder", IKJointLimit::Shoulder()}, {"Hip", IKJointLimit::Hip()},
            {"Spine", IKJointLimit::Spine()}, {"Neck", IKJointLimit::Neck()}};
        for (auto& p : ps) if (ImGui::MenuItem(p.n)) { l = p.v; ch = true; }
        ImGui::EndPopup();
    }
    if (l.type != IKJointLimit::Type::None) {
        ImGui::Indent();
        if (l.type == IKJointLimit::Type::Ball)
            ch |= ImGui::DragFloat("Swing (deg)", &l.swingMax, 1.0f, 0.0f, 180.0f);
        if (l.type == IKJointLimit::Type::Hinge) {
            float b[2] = {l.hingeMin, l.hingeMax};
            if (ImGui::DragFloat2("Bend min/max", b, 1.0f, -180.0f, 180.0f)) { l.hingeMin = b[0]; l.hingeMax = b[1]; ch = true; }
        }
        float t[2] = {l.twistMin, l.twistMax};
        if (ImGui::DragFloat2("Twist min/max", t, 1.0f, -180.0f, 180.0f)) { l.twistMin = t[0]; l.twistMax = t[1]; ch = true; }
        ch |= ImGui::Checkbox("Auto axes (from the rig)", &l.autoAxes);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Twist axis = toward the child bone; hinge axis = the rest bend plane.\nPer bone, so the same numbers work on both sides of a mirrored rig.");
        if (!l.autoAxes) {
            float tw[3] = {l.twistAxis.x, l.twistAxis.y, l.twistAxis.z};
            float hg[3] = {l.hingeAxis.x, l.hingeAxis.y, l.hingeAxis.z};
            if (ImGui::DragFloat3("Twist axis", tw, 0.05f)) { l.twistAxis = {tw[0], tw[1], tw[2]}; ch = true; }
            if (ImGui::DragFloat3("Hinge axis", hg, 0.05f)) { l.hingeAxis = {hg[0], hg[1], hg[2]}; ch = true; }
        }
        ImGui::Unindent();
    }
    ImGui::PopID();
    return ch;
}

bool AcceptAssetPathField(std::string& field);

// The Mesh Renderer's Custom shader fields: the .okayshader file, whether it compiled (the first
// error with its line and column when not), and one control per declared property and texture.
// The values live in MeshRenderer::shaderParams as text, so a property the file no longer has is
// kept (and ignored) instead of lost. The renderers reload the file by themselves when it changes.
bool DrawCustomShaderFields(MeshRenderer& mr) {
    bool ch = false;
    char path[260];
    std::strncpy(path, mr.customShader.c_str(), sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    if (ImGui::InputText("Shader File##mesh", path, sizeof(path))) { mr.customShader = path; ch = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("An .okayshader file: a surface block that sets albedo, emission, alpha,\nnormal, metallic, specular and shininess. Edits reload by themselves.\nExamples: examples/shaders/lava.okayshader, dissolve.okayshader, rim_glow.okayshader");
    if (AcceptAssetPathField(mr.customShader)) ch = true;
    if (mr.customShader.empty()) { ImGui::TextDisabled("Pick an .okayshader file (drawn magenta until then)."); return ch; }
    const oshader::ShaderFile sf = oshader::LoadShaderFile(mr.customShader);
    const oshader::Compiled* c = sf.compiled.get();
    if (!c || !c->ok) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.7f, 1.0f));
        ImGui::TextWrapped("%s", c ? c->FirstError(mr.customShader).c_str() : "cannot read the shader file");
        ImGui::PopStyleColor();
        ImGui::TextDisabled("Drawn magenta until the file compiles; save it and it reloads.");
        return ch;
    }
    ImGui::TextDisabled("%s%s", c->name.empty() ? "Compiled" : c->name.c_str(), c->unlit ? "  (unlit)" : "");
    const std::vector<float> vals = oshader::ResolveProperties(*c, mr.shaderParams);
    for (std::size_t i = 0; i < c->props.size(); ++i) {
        const oshader::Property& p = c->props[i];
        float v[4] = {vals[i * 4], vals[i * 4 + 1], vals[i * 4 + 2], vals[i * 4 + 3]};
        const std::string label = p.name + "##okp";
        const int w = oshader::Width(p.type);
        bool edited = false;
        if (p.isColor) edited = ImGui::ColorEdit3(label.c_str(), v, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
        else if (w == 1 && p.hasRange) edited = ImGui::SliderFloat(label.c_str(), v, p.minV, p.maxV);
        else if (w == 1) edited = ImGui::DragFloat(label.c_str(), v, 0.01f);
        else if (w == 2) edited = ImGui::DragFloat2(label.c_str(), v, 0.01f);
        else if (w == 3) edited = ImGui::DragFloat3(label.c_str(), v, 0.01f);
        else edited = ImGui::DragFloat4(label.c_str(), v, 0.01f);
        if (edited) { mr.shaderParams = oshader::SetParam(mr.shaderParams, p.name, v, w); ch = true; }
    }
    for (std::size_t t = 0; t < c->textures.size(); ++t) {
        const std::string key = "tex:" + c->textures[t].name;
        std::string pic = oshader::GetTextParam(mr.shaderParams, key);
        char buf[260];
        std::strncpy(buf, pic.c_str(), sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        const std::string label = c->textures[t].name + "##okt";
        if (ImGui::InputText(label.c_str(), buf, sizeof(buf))) { pic = buf; mr.shaderParams = oshader::SetTextParam(mr.shaderParams, key, pic); ch = true; }
        if (ImGui::IsItemHovered() && !c->textures[t].defaultPath.empty()) ImGui::SetTooltip("Empty: %s", c->textures[t].defaultPath.c_str());
        if (AcceptAssetPathField(pic)) { mr.shaderParams = oshader::SetTextParam(mr.shaderParams, key, pic); ch = true; }
    }
    if (!mr.shaderParams.empty() && ImGui::SmallButton("Reset Properties##okp")) { mr.shaderParams.clear(); ch = true; }
    return ch;
}

// If an asset is dropped on the previous widget, set `field` to its path.
bool AcceptAssetPathField(std::string& field) {
    bool changed = oked::AssetPathPicker(field);   // "..." handle + right-click: choose from project, clear
    oked::HighlightAssetDrop();                    // outline while a file from the Project panel is dragged over
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("ASSET_PATH")) {
            field = std::string((const char*)p->Data);
            changed = true;
        }
        ImGui::EndDragDropTarget();
    }
    return changed;
}

// component header: an enable/disable checkbox, the collapsing
// header title, and a right-click context menu offering "Remove Component"
// (which sets *toRemove, removed safely after the inspector finishes drawing).
// Returns whether the component body should be drawn.
// Remembered collapse state per component type (keyed by header label). Persisting
// it ourselves — rather than relying on ImGui's per-ID storage — keeps a section
// collapsed across Play/Stop, Undo/Redo and reselection, all of which rebuild the
// components (new pointers), which would otherwise reset the headers to open.
static std::unordered_map<std::string, bool> sCompOpen;

// "Set every component open/closed" request (from the header context menu):
// -1 = none, 0 = collapse all, 1 = expand all. The request is latched and applied
// across the NEXT inspector frame so every header gets it exactly once (a menu
// click lands mid-loop, after some headers have already drawn).
int sCompForceRequest = -1;
int sCompForceOpen    = -1;

// Deferred component reorder request, applied after the inspector finishes drawing
// so the component vector isn't mutated mid-iteration.
okay::Component* sMoveComp = nullptr;
int sMoveDelta = 0;

// Put the next item on the same line if `nextW` px still fit there, else on a new
// line — rows of buttons / small fields flow instead of clipping in a narrow panel.
bool SameLineOrWrap(float nextW) {
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    const float used = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
    if (right - used < nextW) return false;   // wraps onto a new line
    ImGui::SameLine();
    return true;
}
float ButtonW(const char* label) {
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}
// A field `w` wide with its label after it (the inner spacing and the label's visible text), for SameLineOrWrap.
static float FieldW(float w, const char* label) {
    const float tw = ImGui::CalcTextSize(label, nullptr, true).x;
    return w + (tw > 0.0f ? ImGui::GetStyle().ItemInnerSpacing.x + tw : 0.0f);
}
// A combo's closed text for a box `boxW` wide: cut before the arrow with "..." (stage 6: long names ran under the arrow).
static std::string FitPreview(const char* text, float boxW) {
    return okaypanels::InspFitText(text, boxW - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x,
                                   [](const char* t) { return ImGui::CalcTextSize(t).x; });
}
// A grey note wrapped at the Inspector's edge (stage 6: notes of the Item Pickup, Hold Prompt and others ran past it).
static void WrappedNote(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", buf);
    ImGui::PopTextWrapPos();
}
// A check box with its label, for SameLineOrWrap.
static float CheckW(const char* label) { return FieldW(ImGui::GetFrameHeight(), label); }

// One header bar per component: fold arrow, enable box and a type
// glyph inside the bar, the name, and a "..." menu on the right (move up / down,
// expand / collapse all, remove). The name gets the whole bar instead of being
// squeezed out by separate arrow buttons in a narrow Inspector.
// Ease picker: every ease by name, each with a drawing of its curve.
// Any ease as a curve (a preset, a cubic bezier or steps) inside the box (p0, sz); a bezier that overshoots
// stays inside the box, and a staircase gets more points so its jumps read as steps.
static void DrawEaseCurve(ImDrawList* dl, ImVec2 p0, ImVec2 sz, const okay::EaseCurve& c, ImU32 col) {
    const float pad = sz.y * 0.22f;
    const int n = c.kind == okay::EaseCurve::Kind::Steps ? 96 : 24;
    ImVec2 prev;
    for (int i = 0; i <= n; ++i) {
        const float t = (float)i / (float)n, k = c.Evaluate(t);
        ImVec2 pt(p0.x + t * sz.x, std::clamp(p0.y + sz.y - pad - k * (sz.y - pad * 2.0f), p0.y, p0.y + sz.y));
        if (i > 0) dl->AddLine(prev, pt, col, 1.5f);
        prev = pt;
    }
}
static void DrawEaseCurve(ImDrawList* dl, ImVec2 p0, ImVec2 sz, okay::Ease e, ImU32 col) {
    DrawEaseCurve(dl, p0, sz, okay::EaseCurve::OfPreset(e), col);
}
// `curveText` (optional): the ease as text from the component (TweenAnimation::easeCurve). While it parses it
// replaces the preset, so the combo reads "Custom curve" and the small drawing at the end of the row is that curve.
bool EaseCombo(const char* label, int& ease, const std::string* curveText) {
    bool changed = false;
    const int cur = std::clamp(ease, 0, (int)okay::Ease::Count - 1);
    okay::EaseCurve effective = okay::EaseCurve::OfPreset((okay::Ease)cur);
    bool custom = false;
    if (curveText && !curveText->empty()) {
        okay::EaseCurve parsed;
        if (okay::EaseCurve::Parse(*curveText, parsed)) { effective = parsed; custom = true; }
    }
    if (ImGui::BeginCombo(label, custom ? "Custom curve" : okay::Easing::Name((okay::Ease)cur), ImGuiComboFlags_HeightLarge)) {
        const float h = ImGui::GetTextLineHeight();
        for (int i = 0; i < (int)okay::Ease::Count; ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(okay::Easing::Name((okay::Ease)i), i == cur)) { ease = i; changed = true; }
            const ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
            DrawEaseCurve(ImGui::GetWindowDrawList(), ImVec2(mx.x - h * 2.6f, mn.y), ImVec2(h * 2.2f, mx.y - mn.y),
                          (okay::Ease)i, ImGui::GetColorU32(AccentCol(i == cur ? 1.0f : 0.7f)));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    {   // the chosen curve, small, at the end of the row
        const ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
        const float h = mx.y - mn.y;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(mx.x + 4, mn.y), ImVec2(mx.x + 4 + h * 1.8f, mx.y), IM_COL32(0, 0, 0, 60), 3.0f);
        DrawEaseCurve(ImGui::GetWindowDrawList(), ImVec2(mx.x + 6, mn.y), ImVec2(h * 1.8f - 4, h), effective, ImGui::GetColorU32(AccentCol(1.0f)));
    }
    return changed;
}
// The ease as text: a preset name ("OutBack"), cubic-bezier(x1,y1,x2,y2), steps(n[,start]) or one of ease, ease-in,
// ease-out, ease-in-out (okay::EaseCurve::Parse). While the text parses it is stored and replaces the preset; text
// that does not parse is shown in red and the stored value stays. Empty = use the preset. Returns true when the
// stored text changed.
bool EaseCurveField(const char* label, std::string& stored) {
    struct Edit { std::string text, err; };
    static std::unordered_map<ImGuiID, Edit> s_edits;   // the text being typed, per field (a few components at most)
    const ImGuiID id = ImGui::GetID(label);
    if (s_edits.size() > 64) s_edits.clear();
    Edit& e = s_edits[id];
    // Not typing here: show the stored value (it may have changed elsewhere, and a mistake is dropped when the
    // field loses focus, so the old value reads again).
    if (e.text != stored && ImGui::GetActiveID() != id) { e.text = stored; e.err.clear(); }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s", e.text.c_str());
    bool changed = false;
    if (ImGui::InputTextWithHint(label, "preset, cubic-bezier(0.4,0,0.2,1) or steps(4)", buf, sizeof(buf))) {
        e.text = buf;
        okay::EaseCurve parsed;
        if (e.text.empty()) { changed = !stored.empty(); stored.clear(); e.err.clear(); }
        else if (okay::EaseCurve::Parse(e.text, parsed)) { changed = stored != e.text; stored = e.text; e.err.clear(); }
        else e.err = "Not an ease: use a preset name, cubic-bezier(x1,y1,x2,y2) or steps(n)";
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("An ease as text; while it parses it replaces the Ease above.\n"
                          "  cubic-bezier(0.4, 0, 0.2, 1)   steps(4)   steps(4, start)\n"
                          "  ease  ease-in  ease-out  ease-in-out   or a preset name (OutBack).\n"
                          "Empty = the Ease above. A text with a mistake is not applied (the old one stays).");
    if (!e.err.empty()) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f), "%s", e.err.c_str());
    else if (okay::EaseCurve unused; !stored.empty() && !okay::EaseCurve::Parse(stored, unused))
        ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f), "Not an ease: the Ease above is used");
    return changed;
}
// Tween Animation preview in edit mode: play its tween on the real object, then put
// the object back exactly as it was.
static struct {
    okay::TweenAnimation* comp = nullptr;
    GameObject* go = nullptr;
    std::weak_ptr<okay::Tweener> tween;
    Vec3 pos, scale; Quat rot;
    bool hasColor = false; okay::Color color;
    bool hasUI = false; Vec2 uiPos, uiSize;
    std::string text;
    float holdAfter = 0.0f;
} g_tweenPreview;
bool TweenPreviewActive(const okay::TweenAnimation* ta) { return ta && g_tweenPreview.comp == ta; }
void StopTweenPreview() {
    auto& p = g_tweenPreview;
    if (!p.comp) return;
    if (auto t = p.tween.lock()) t->Kill();
    if (GameObject* go = p.go) {
        go->transform->localPosition = p.pos; go->transform->localScale = p.scale; go->transform->localRotation = p.rot;
        if (p.hasColor) if (okay::Color* c = okay::DOTween::ColorOf(go)) *c = p.color;
        if (p.hasUI) { UIRect r = GetUIRect(go); if (r.position) *r.position = p.uiPos; if (r.sizePtr) *r.sizePtr = p.uiSize; }
        if (auto* tr = go->GetComponent<TextRenderer>()) tr->text = p.text;
    }
    p = {};
}
void StartTweenPreview(EditorState& ed, okay::TweenAnimation* ta) {
    StopTweenPreview();
    auto& p = g_tweenPreview;
    GameObject* go = ta ? ta->gameObject : nullptr;
    if (!go || ed.isPlaying()) return;
    p.comp = ta; p.go = go;
    p.pos = go->transform->localPosition; p.scale = go->transform->localScale; p.rot = go->transform->localRotation;
    if (okay::Color* c = okay::DOTween::ColorOf(go)) { p.hasColor = true; p.color = *c; }
    if (UIRect r = GetUIRect(go); r.valid) { p.hasUI = true; if (r.position) p.uiPos = *r.position; if (r.sizePtr) p.uiSize = *r.sizePtr; }
    if (auto* tr = go->GetComponent<TextRenderer>()) p.text = tr->text;
    auto t = ta->CreateTween();
    if (t) { t->SetAutoKill(false); t->SetClock(std::string{}); }   // editing has no running clocks: preview on real time
    p.tween = t;
}
// Each editor frame: advance the preview; put the object back shortly after a
// one-shot preview ends (and at once if Play starts or the object goes away).
void TickTweenPreview(EditorState& ed, float dt) {
    auto& p = g_tweenPreview;
    if (!p.comp) return;
    bool alive = false;
    for (const auto& up : ed.scene().Objects()) if (up.get() == p.go) { alive = true; break; }
    if (!alive) { p = {}; return; }
    if (ed.isPlaying()) { StopTweenPreview(); return; }
    ed.scene().tweens().Update(dt, dt);
    auto t = p.tween.lock();
    if (!t || t->IsComplete()) {
        p.holdAfter += dt;
        if (p.holdAfter > 0.6f) StopTweenPreview();
    }
}
// Inline colour-gradient editor (Particle System colour over life): a preview bar
// with a marker per stop. Click a marker to select it (drag to move it in time),
// click the bar to add a stop there, right-click a marker to delete it. The
// selected stop's colour/time get regular fields underneath.
bool ParticleGradientEditor(EditorState& ed, const char* id, okay::ParticleGradient& g) {
    bool changed = false;
    ImGui::PushID(id);
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID selKey = ImGui::GetID("sel");
    int sel = st->GetInt(selKey, 0);
    if (sel >= g.count) sel = g.count - 1;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = std::max(60.0f, ImGui::GetContentRegionAvail().x), barH = 18.0f, mkH = 9.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + barH);
    // Checkerboard under the bar so alpha reads.
    for (int cx = 0; cx * 6.0f < w; ++cx)
        for (int cy = 0; cy < 3; ++cy)
            dl->AddRectFilled(ImVec2(p0.x + cx * 6.0f, p0.y + cy * 6.0f),
                              ImVec2(std::min(p1.x, p0.x + cx * 6.0f + 6.0f), p0.y + cy * 6.0f + 6.0f),
                              ((cx + cy) & 1) ? IM_COL32(150, 150, 150, 255) : IM_COL32(95, 95, 95, 255));
    // Sample the gradient in short horizontal strips (handles any stop order).
    const int kStrips = 32;
    for (int i = 0; i < kStrips; ++i) {
        float ta = (float)i / kStrips, tb = (float)(i + 1) / kStrips;
        ImU32 ca = ToColor(g.Evaluate(ta)), cb = ToColor(g.Evaluate(tb));
        dl->AddRectFilledMultiColor(ImVec2(p0.x + ta * w, p0.y), ImVec2(p0.x + tb * w, p1.y), ca, cb, cb, ca);
    }
    dl->AddRect(p0, p1, IM_COL32(20, 20, 24, 255));
    for (int i = 0; i < g.count; ++i) {
        float x = p0.x + Mathf::Clamp01(g.stops[i].time) * w;
        ImVec2 a(x, p1.y), b(x - 5.0f, p1.y + mkH), c(x + 5.0f, p1.y + mkH);
        dl->AddTriangleFilled(a, b, c, ToColor(Color{g.stops[i].color.r, g.stops[i].color.g, g.stops[i].color.b, 1.0f}));
        dl->AddTriangle(a, b, c, i == sel ? ImGui::GetColorU32(AccentCol(1.0f)) : IM_COL32(220, 220, 225, 255),
                        i == sel ? 2.0f : 1.0f);
    }
    ImGui::InvisibleButton("##gradbar", ImVec2(w, barH + mkH + 2.0f),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const float mx = ImGui::GetIO().MousePos.x;
    const float mt = Mathf::Clamp01((mx - p0.x) / w);
    auto nearest = [&]() {
        int best = -1; float bd = 7.0f;
        for (int i = 0; i < g.count; ++i) {
            float d = std::fabs(p0.x + g.stops[i].time * w - mx);
            if (d < bd) { bd = d; best = i; }
        }
        return best;
    };
    const ImGuiID dragKey = ImGui::GetID("drag");
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        ed.PushUndo();
        int hit = nearest();
        if (hit < 0) {   // add a stop with the colour already showing there
            hit = g.Add(mt, g.Evaluate(mt));
            if (hit >= 0) changed = true;
        }
        if (hit >= 0) sel = hit;
        st->SetInt(dragKey, hit >= 0 ? 1 : 0);
    }
    if (ImGui::IsItemActive() && st->GetInt(dragKey, 0) && sel >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        if (g.stops[sel].time != mt) { g.stops[sel].time = mt; changed = true; }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) st->SetInt(dragKey, 0);
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        int hit = nearest();
        if (hit >= 0 && g.count > 1) { ed.PushUndo(); g.Remove(hit); changed = true; if (sel >= g.count) sel = g.count - 1; }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click the bar to add a stop, drag a marker to move it, right-click a marker to delete it.");

    if (sel >= 0 && sel < g.count) {
        okay::ParticleGradient::Stop& s = g.stops[sel];
        float col[4] = {s.color.r, s.color.g, s.color.b, s.color.a};
        if (ImGui::ColorEdit4("Stop Color", col)) { s.color = {col[0], col[1], col[2], col[3]}; changed = true; }
        if (ImGui::IsItemActivated()) ed.PushUndo();
        if (ImGui::SliderFloat("Stop Time", &s.time, 0.0f, 1.0f)) changed = true;
        if (ImGui::IsItemActivated()) ed.PushUndo();
    }
    ImGui::TextDisabled("%d / %d stops", g.count, okay::ParticleGradient::kMaxStops);
    st->SetInt(selKey, sel);
    ImGui::PopID();
    return changed;
}
// Inline curve editor (Particle System size/speed over life): a small plot of the
// multiplier across the particle's life with a dot per key. Click empty space to
// add a key, drag a key to move it, right-click a key to delete it. The y range
// is 0..max(1, highest key) and is frozen while dragging so keys don't jump.
bool ParticleCurveEditor(EditorState& ed, const char* id, okay::ParticleCurve& c) {
    bool changed = false;
    ImGui::PushID(id);
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID selKey = ImGui::GetID("sel"), dragKey = ImGui::GetID("drag"), yKey = ImGui::GetID("ymax");
    int sel = st->GetInt(selKey, 0);
    if (sel >= c.count) sel = c.count - 1;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = std::max(60.0f, ImGui::GetContentRegionAvail().x), h = 64.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + h);
    const bool dragging = st->GetInt(dragKey, 0) != 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    float yMax = dragging ? st->GetFloat(yKey, 1.0f) : c.MaxValue() * 1.15f;
    if (yMax < 1.0f) yMax = 1.0f;
    st->SetFloat(yKey, yMax);
    auto toScreen = [&](float t, float v) { return ImVec2(p0.x + t * w, p1.y - (v / yMax) * h); };

    dl->AddRectFilled(p0, p1, IM_COL32(28, 30, 36, 255), 3.0f);
    const float y1 = toScreen(0.0f, 1.0f).y;   // the "x1" line (no change)
    dl->AddLine(ImVec2(p0.x, y1), ImVec2(p1.x, y1), IM_COL32(70, 74, 86, 255));
    for (int gx = 1; gx < 4; ++gx)
        dl->AddLine(ImVec2(p0.x + w * gx * 0.25f, p0.y), ImVec2(p0.x + w * gx * 0.25f, p1.y), IM_COL32(48, 50, 60, 255));
    const ImU32 lineCol = ImGui::GetColorU32(AccentCol(1.0f));
    ImVec2 prev = toScreen(0.0f, c.Evaluate(0.0f));
    for (int i = 1; i <= 48; ++i) {
        float t = i / 48.0f;
        ImVec2 cur = toScreen(t, c.Evaluate(t));
        dl->AddLine(prev, cur, lineCol, 2.0f);
        prev = cur;
    }
    for (int i = 0; i < c.count; ++i) {
        ImVec2 kp = toScreen(c.keys[i].time, c.keys[i].value);
        dl->AddCircleFilled(kp, i == sel ? 5.0f : 4.0f, i == sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 205, 215, 255));
        if (i == sel) dl->AddCircle(kp, 6.5f, lineCol, 12, 1.5f);
    }
    dl->AddRect(p0, p1, IM_COL32(20, 20, 24, 255), 3.0f);
    char ylab[16]; std::snprintf(ylab, sizeof(ylab), "x%.2g", yMax);
    dl->AddText(ImVec2(p0.x + 3.0f, p0.y + 1.0f), IM_COL32(140, 145, 160, 255), ylab);

    ImGui::InvisibleButton("##curveplot", ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float mt = Mathf::Clamp01((m.x - p0.x) / w);
    const float mv = std::max(0.0f, (p1.y - m.y) / h * yMax);
    auto nearest = [&]() {
        int best = -1; float bd = 8.0f * 8.0f;
        for (int i = 0; i < c.count; ++i) {
            ImVec2 kp = toScreen(c.keys[i].time, c.keys[i].value);
            float d = (kp.x - m.x) * (kp.x - m.x) + (kp.y - m.y) * (kp.y - m.y);
            if (d < bd) { bd = d; best = i; }
        }
        return best;
    };
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        ed.PushUndo();
        int hit = nearest();
        if (hit < 0) { hit = c.Add(mt, mv); if (hit >= 0) changed = true; }
        if (hit >= 0) sel = hit;
        st->SetInt(dragKey, hit >= 0 ? 1 : 0);
    }
    if (ImGui::IsItemActive() && st->GetInt(dragKey, 0) && sel >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        c.keys[sel].time = mt; c.keys[sel].value = std::min(mv, yMax); changed = true;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) st->SetInt(dragKey, 0);
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        int hit = nearest();
        if (hit >= 0 && c.count > 1) { ed.PushUndo(); c.Remove(hit); changed = true; if (sel >= c.count) sel = c.count - 1; }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to add a key, drag a key to move it, right-click a key to delete it.");

    if (sel >= 0 && sel < c.count) {
        float kv[2] = {c.keys[sel].time, c.keys[sel].value};
        if (ImGui::DragFloat2("Key (time, x)", kv, 0.01f, 0.0f, 100.0f)) {
            c.keys[sel].time = Mathf::Clamp01(kv[0]); c.keys[sel].value = std::max(0.0f, kv[1]); changed = true;
        }
        if (ImGui::IsItemActivated()) ed.PushUndo();
    }
    if (ImGui::Checkbox("Smooth", &c.smooth)) changed = true;
    ImGui::SameLine();
    ImGui::TextDisabled("%d / %d keys", c.count, okay::ParticleCurve::kMaxKeys);
    st->SetInt(selKey, sel);
    ImGui::PopID();
    return changed;
}
// Text the next CompHeader shows when its bar is hovered (a function pointer
// takes CompHeader elsewhere, so this is not a parameter).
const char* sCompHeaderTip = nullptr;
float g_inspSectionGap = 0.0f;   // space above a component header inside the Inspector (density; 0 elsewhere)

// A section header with no fill (UI round 5, owner: "no filled bars behind component headers"): only a faint lift under the pointer.
void PushCalmHeaderColors() {
    const ImVec4 ink = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImGui::PushStyleColor(ImGuiCol_Header,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(ink.x, ink.y, ink.z, 0.05f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(ink.x, ink.y, ink.z, 0.09f));
}
void PopCalmHeaderColors() { ImGui::PopStyleColor(3); }

bool CompHeader(const char* label, okay::Component* comp, okay::Component** toRemove,
                       bool removable) {
    const char* managed = sManagedFor == comp ? sManagedNote : nullptr;   // set by the Inspector loop for components the Character Model manages
    oked::SetTipComponent(comp);   // FieldTip() after each hand-written field looks its tooltip up for this component
    ImGui::PushID(comp);
    bool en = comp->enabled;
    const float fh = ImGui::GetFrameHeight();
    const float startX = ImGui::GetCursorPosX();
    const float barW = ImGui::GetContentRegionAvail().x;
    // Room after the fold arrow for the enable box + glyph, and before the "..." menu.
    const float arrowW = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 2.0f;
    // UI round 8 (audit item 28): the header draws no label of its own; the name is drawn below, a fixed gap after the family glyph.
    // It used to be the header's label pushed right with spaces worked out from fh, but the header puts its label a fixed 28 px in
    // (OkayUI CollapsingHeader) while the enable box starts at arrowW, which grows with the UI scale: at 150% the name ran into the glyph.
    // Its place is taken from where the glyph is really drawn, so it follows the enable box and the glyph at every scale.
    const std::string title = "###hdr";
    // Default to open the first time we see this component, then honor what the user
    // toggled it to (per INSTANCE, so several Actions don't fold together).
    char okey[32]; std::snprintf(okey, sizeof(okey), "%p", (void*)comp);
    auto it = sCompOpen.find(okey);
    bool want = it == sCompOpen.end() ? managed == nullptr : it->second;   // managed ones start folded
    if (sCompForceOpen != -1) want = sCompForceOpen == 1;   // Expand/Collapse All
    if (g_inspSectionGap > 0.0f) ImGui::Dummy(ImVec2(0, g_inspSectionGap));   // air between components
    {   // UI round 5: one faint hairline between two parts, half the gap above the header
        const ImVec2 lp = ImGui::GetCursorScreenPos();
        const float ly = std::round(lp.y - g_inspSectionGap * 0.5f) + 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(lp.x, ly), ImVec2(lp.x + barW, ly), ImGui::GetColorU32(ImGuiCol_Separator));
    }
    ImGui::SetNextItemOpen(want, ImGuiCond_Always);
    if (!en) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.60f, 0.62f, 0.66f, 1.0f));
    PushCalmHeaderColors();   // a quiet row, no filled bar (UI round 5)
    bool open = ImGui::CollapsingHeader(title.c_str(), ImGuiTreeNodeFlags_AllowOverlap);
    PopCalmHeaderColors();
    if (sCompHeaderTip) {
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", sCompHeaderTip);
        sCompHeaderTip = nullptr;
    } else if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {   // what the part does, an example and its technical name
        const std::string tip = oked::PartHeaderTip(comp, label);
        if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    }
    if (ImGui::BeginDragDropSource()) {
        const std::string payload = std::string("component\n") + label;
        ImGui::SetDragDropPayload("VS_INSPECTOR", payload.c_str(), payload.size() + 1);
        ImGui::TextUnformatted(label);
        ImGui::TextDisabled("Drop on the visual script");
        ImGui::EndDragDropSource();
    }
    if (!en) ImGui::PopStyleColor();
    sCompOpen[okey] = open;
    if (managed && ImGui::IsItemHovered())
        ImGui::SetTooltip("Managed by Character Model: you normally don't edit this.\n%s", managed);
    const ImVec2 hmn = ImGui::GetItemRectMin(), hmx = ImGui::GetItemRectMax();
    if (oked::PrefabChangedFor(comp)) {   // changed from its prefab: a short blue mark at the row's left end (the one bar left; UI round 5)
        const float inset = std::round((hmx.y - hmn.y) * 0.25f);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(hmn.x, hmn.y + inset), ImVec2(hmn.x + 2.0f, hmx.y - inset),
            ImGui::GetColorU32(ImVec4(0.30f, 0.62f, 1.0f, 1.0f)), 1.0f);
    }
    const bool hdrRightClick = ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
    // Enable box, inside the bar after the fold arrow.
    ImGui::SameLine(startX + arrowW);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
    {
        const float cb = ImGui::GetFrameHeight();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (fh - cb) * 0.5f);
        if (ImGui::Checkbox("##enabled", &en)) comp->enabled = en;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(en ? "Enabled (click to turn this component off)" : "Disabled (click to turn it on)");
    }
    ImGui::PopStyleVar();
    ImGui::SameLine(0, 6.0f);
    {   // Category glyph chip: a tiny drawn icon in the component family's color
        // (square = rendering, circle = physics, triangle = animation, diamond =
        // scripts, speaker = audio, ring = UI) so headers scan by shape too.
        ImVec4 c = CategoryColor(label);
        float h = fh, s = h * 0.66f, off = (h - s) * 0.5f;
        ImVec2 p = ImVec2(ImGui::GetCursorScreenPos().x, hmn.y);
        ImVec2 a(p.x, p.y + off), b2(p.x + s, p.y + off + s);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, b2, ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, 0.18f)), 3.0f);
        ImU32 ic = ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, en ? 1.0f : 0.55f));
        ImVec2 ctr((a.x + b2.x) * 0.5f, (a.y + b2.y) * 0.5f);
        float r = s * 0.27f;
        switch (CategoryGlyph(label)) {
            case 1: dl->AddRect(ImVec2(ctr.x - r, ctr.y - r), ImVec2(ctr.x + r, ctr.y + r), ic, 1.5f, 0, 2.0f); break;
            case 2: dl->AddCircle(ctr, r, ic, 16, 2.0f); break;
            case 3: dl->AddTriangleFilled(ImVec2(ctr.x - r, ctr.y + r), ImVec2(ctr.x + r, ctr.y + r),
                                          ImVec2(ctr.x, ctr.y - r), ic); break;
            case 4: {
                ImVec2 q[4] = {ImVec2(ctr.x, ctr.y - r * 1.2f), ImVec2(ctr.x + r * 1.2f, ctr.y),
                               ImVec2(ctr.x, ctr.y + r * 1.2f), ImVec2(ctr.x - r * 1.2f, ctr.y)};
                dl->AddQuadFilled(q[0], q[1], q[2], q[3], ic); break;
            }
            case 5: // speaker: small filled box + sound wedge
                dl->AddRectFilled(ImVec2(ctr.x - r, ctr.y - r * 0.5f), ImVec2(ctr.x - r * 0.2f, ctr.y + r * 0.5f), ic, 1.0f);
                dl->AddTriangleFilled(ImVec2(ctr.x - r * 0.3f, ctr.y), ImVec2(ctr.x + r, ctr.y - r),
                                      ImVec2(ctr.x + r, ctr.y + r), ic);
                break;
            case 6: dl->AddCircle(ctr, r, ic, 16, 2.0f); dl->AddCircleFilled(ctr, r * 0.35f, ic, 10); break;
            default: dl->AddCircleFilled(ctr, r * 0.75f, ic, 12); break;
        }
        // The part's name: 8 px (times the UI scale) after the glyph (where it was at 100%), centred in the row like a header's own label, grey when the part
        // is off; cut with an ellipsis to the room before the "..." button (and the problem badge), whole characters only (shared with
        // the OkayUI bar: shared/InspectorPanelModel.hpp).
        const float nameX = std::round(b2.x + 8.0f * g_uiScaleAll);
        const float badgeW = ComponentHasDiag(comp->gameObject, label) ? 22.0f : 0.0f;
        const float room = hmn.x + barW - nameX - fh - 10.0f - badgeW;
        const std::string nm = okaypanels::CompHeaderTitle(oked::PartHeaderTitle(comp, label), room,   // the plain name (okay/Scene/DisplayNames.hpp)
                                                           [](const char* t) { return ImGui::CalcTextSize(t).x; });
        if (!nm.empty()) {
            const float ty = std::round(hmn.y + (hmx.y - hmn.y - ImGui::GetTextLineHeight()) * 0.5f);
            const ImVec4 tc = en ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : ImVec4(0.60f, 0.62f, 0.66f, 1.0f);
            dl->AddText(ImVec2(nameX, ty), ImGui::GetColorU32(tc), nm.c_str());
        }
    }
    // "..." menu button at the right end of the bar.
    ImGui::SameLine(startX + barW - fh);
    {
        const ImVec2 bp(ImGui::GetCursorScreenPos().x, hmn.y);
        ImGui::SetCursorScreenPos(bp);
        if (ImGui::InvisibleButton("##compmenu", ImVec2(fh, fh))) ImGui::OpenPopup("##compctx");
        const bool hov = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (hov) dl->AddRectFilled(bp, ImVec2(bp.x + fh, bp.y + fh), IM_COL32(255, 255, 255, 24), 4.0f);
        for (int d = -1; d <= 1; ++d)
            dl->AddCircleFilled(ImVec2(bp.x + fh * 0.5f + d * 4.5f, bp.y + fh * 0.5f), 1.6f,
                                ImGui::GetColorU32(hov ? ImGuiCol_Text : ImGuiCol_TextDisabled), 8);
        if (hov) ImGui::SetTooltip("Component options (or right-click the header)");
    }
    if (oked::PrefabChangedFor(comp) && ImGui::IsMouseHoveringRect(hmn, hmx) && ImGui::IsWindowHovered()) ImGui::SetTooltip("Changed from the prefab");
    if (hdrRightClick) ImGui::OpenPopup("##compctx");
    if (ImGui::BeginPopup("##compctx")) {
        if (ImGui::MenuItem("Move Up"))   { sMoveComp = comp; sMoveDelta = -1; }
        if (ImGui::MenuItem("Move Down")) { sMoveComp = comp; sMoveDelta = +1; }
        ImGui::Separator();
        if (ImGui::MenuItem("Expand All Components"))   sCompForceRequest = 1;
        if (ImGui::MenuItem("Collapse All Components")) sCompForceRequest = 0;
        oked::ComponentValueMenu(comp);   // Copy Values / Paste Values / Reset
        ImGui::Separator();
        if (removable && ImGui::MenuItem("Remove Component")) *toRemove = comp;
        if (!removable) ImGui::TextDisabled("(required component)");
        ImGui::EndPopup();
    }
    DrawComponentDiagMarker(comp->gameObject, label, hmn, hmx);
    ImGui::PopID();
    if (open && managed) {
        ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1.0f), "Managed by Character Model - you normally don't edit this.");
        ImGui::TextDisabled("%s", managed);
    }
    if (open) oked::DrawMixedNote(comp);   // several objects selected: which values differ
    return open && oked::PartBodyGate(comp);   // Basic settings first; the rest of the panel under Advanced (InspectorPanel.cpp)
}

// A Player Controller's first-person, third-person and toggle sections: parts
// of the one panel. They draw only while that panel is open, and have no
// Remove of their own. A bare controller (no Player Controller) keeps its header.
// The old every-field panels of the First / Third Person parts. Off: the Player Controller (or a bare controller) shows
// the one plain Inspector from ControllerInspectorUi.hpp instead. The old code below stays until it is deleted.
bool sPlayerControllerOpen = false;
okay::PlayerController* sPendingViewModeCtrl = nullptr;
int sPendingViewMode = 0;
bool PlayerPartHeader(GameObject* go, const char* label, okay::Component* part, okay::Component** toRemove,
                             bool* owned) {
    *owned = okay::PlayerController::Of(go) != nullptr;
    if (!*owned) return CompHeader(label, part, toRemove);
    if (!sPlayerControllerOpen || !kOldControllerPanels) return false;   // the parts sit behind the one Player Controller entry
    ImGui::PushID(part);
    ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    const bool open = ImGui::CollapsingHeader(label);
    ImGui::PopID();
    return open;
}

// The hint under Walk Speed (shown when the walk is really a jog) and the "Use natural walk and run speeds" button
// (docs/gameplay/walk_vs_run.md). Older projects keep the speeds they saved; this is how a person opts in, with Ctrl+Z to undo.
void WalkSpeedHintLine(float walkSpeed) {
    const std::string hint = okay::NaturalGait::WalkSpeedHint(walkSpeed);
    if (hint.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.75f, 0.35f, 1.0f));
    ImGui::TextWrapped("%s", hint.c_str());
    ImGui::PopStyleColor();
}
bool NaturalSpeedsButton(const char* id) {
    char label[96];
    std::snprintf(label, sizeof(label), "Use natural walk and run speeds##%s", id);
    const bool hit = ImGui::SmallButton(label);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", okay::NaturalGait::ButtonTooltip());
    if (okay::NaturalGait::Old()) {   // OKAY_OLD_GAIT is set: say so where the speeds are, so it cannot be missed
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.75f, 0.35f, 1.0f));
        ImGui::TextWrapped("The OLD walk and run is on (OKAY_OLD_GAIT is set), so new players start at 4.5 and 8. Close the editor and start it without that variable for the natural walk and run.");
        ImGui::PopStyleColor();
    }
    return hit;
}

// A public field discovered in a script: its name, declared type, default value,
// and any attributes (Header/Tooltip/Range). Used to show
// serialized fields in the Script inspector.

// Pull the text inside an attribute, e.g. attrArg("[Header(\"Stats\")]", "Header").
static bool ScriptAttrArg(const std::string& line, const char* attr, std::string& out) {
    std::string key = std::string("[") + attr;
    auto p = line.find(key);
    if (p == std::string::npos) return false;
    auto lp = line.find('(', p); auto rp = line.find(')', lp);
    if (lp == std::string::npos || rp == std::string::npos) { out.clear(); return true; }
    out = line.substr(lp + 1, rp - lp - 1);
    // strip surrounding quotes/space
    auto a = out.find_first_not_of(" \t\"'"); auto b = out.find_last_not_of(" \t\"'");
    out = (a == std::string::npos) ? "" : out.substr(a, b - a + 1);
    return true;
}

// Scan script source for public/top-level field declarations: lines with `=` at
// brace depth 0 (classic top-level) or 1,
// where the left side is an identifier (optionally typed / public / attributed)
// and not a function call. Locals inside function bodies (deeper) are ignored.
std::vector<ScriptField> ParseScriptFields(const std::string& src) {
    std::vector<ScriptField> out;
    std::unordered_set<std::string> seen;
    static const std::unordered_set<std::string> kw = {
        "return","if","else","while","for","switch","case","do","break","continue"};
    int depth = 0;
    // Attributes attach to the NEXT field.
    std::string pendH, pendT; bool pendR = false; float pendRmin = 0, pendRmax = 1;
    std::istringstream in(src);
    std::string line;
    while (std::getline(in, line)) {
        int startDepth = depth;
        std::string code = line;
        if (auto cm = code.find("//"); cm != std::string::npos) code = code.substr(0, cm);
        if (startDepth <= 1) {
            // Capture [Header("..")] / [Tooltip("..")] / [Range(a,b)] (standalone or inline).
            std::string av;
            if (ScriptAttrArg(code, "Header", av))  pendH = av;
            if (ScriptAttrArg(code, "Tooltip", av)) pendT = av;
            if (ScriptAttrArg(code, "Range", av)) {
                for (char& c : av) if (c == ',') c = ' ';
                std::istringstream is(av); pendR = true; is >> pendRmin >> pendRmax;
            }
            std::size_t eq = code.find('=');
            if (eq != std::string::npos) {
                char before = eq > 0 ? code[eq - 1] : ' ';
                char after  = eq + 1 < code.size() ? code[eq + 1] : ' ';
                bool assign = after != '=' && before != '=' && before != '!' &&
                              before != '<' && before != '>' && before != '+' &&
                              before != '-' && before != '*' && before != '/';
                std::string lhs = code.substr(0, eq);
                if (assign && lhs.find('(') == std::string::npos) {
                    std::string rhs = code.substr(eq + 1);
                    if (auto sc2 = rhs.find(';'); sc2 != std::string::npos) rhs = rhs.substr(0, sc2);
                    // Only PUBLIC vars (or [SerializeField]) show in the inspector;
                    // an undecorated or `private` var is private, so it's hidden.
                    bool hasSerialize = lhs.find("[SerializeField]") != std::string::npos ||
                                        lhs.find("[Serialize") != std::string::npos;
                    // Strip [Attribute] markers from the left side.
                    std::string l2; bool inb = false;
                    for (char c : lhs) { if (c == '[') inb = true; else if (c == ']') inb = false; else if (!inb) l2 += c; }
                    std::vector<std::string> toks; { std::istringstream ls(l2); std::string t; while (ls >> t) toks.push_back(t); }
                    bool hasPublic = false, hasPrivate = false;
                    for (auto& t : toks) { if (t == "public") hasPublic = true; if (t == "private" || t == "static") hasPrivate = true; }   // a static is shared, not this object's setting
                    if (!toks.empty() && (hasPublic || hasSerialize) && !hasPrivate) {
                        std::string name = toks.back();
                        bool valid = !name.empty() && (std::isalpha((unsigned char)name[0]) || name[0] == '_');
                        for (char c : name) if (!(std::isalnum((unsigned char)c) || c == '_')) valid = false;
                        if (valid && !kw.count(name) && !seen.count(name)) {
                            std::string type;
                            for (auto& t : toks) {
                                if (t == name) break;
                                if (t == "public" || t == "private" || t == "static" ||
                                    t == "const" || t == "readonly" || t == "var") continue;
                                type = t;
                            }
                            auto a = rhs.find_first_not_of(" \t");
                            auto b = rhs.find_last_not_of(" \t");
                            ScriptField f;
                            f.name = name; f.type = type;
                            f.def = a == std::string::npos ? "" : rhs.substr(a, b - a + 1);
                            f.header = pendH; f.tooltip = pendT;
                            f.hasRange = pendR; f.rmin = pendRmin; f.rmax = pendRmax;
                            out.push_back(f);
                            seen.insert(name);
                            pendH.clear(); pendT.clear(); pendR = false;   // consumed
                        }
                    }
                }
            } else {
                // Declaration-only public field with no initializer, e.g.
                // `public GameObject target;`. Show it with an empty default so it
                // appears in the inspector (this is why object refs didn't show).
                std::string c2 = code;
                if (auto sp = c2.find(';'); sp != std::string::npos) c2 = c2.substr(0, sp);
                bool blockish = c2.find('(') != std::string::npos || c2.find('{') != std::string::npos ||
                                c2.find('}') != std::string::npos || c2.find(':') != std::string::npos ||
                                c2.find("class") != std::string::npos || c2.find("struct") != std::string::npos ||
                                c2.find("enum") != std::string::npos;
                if (!blockish) {
                    bool hasSerialize = c2.find("[Serialize") != std::string::npos;
                    std::string l2; bool inb = false;
                    for (char c : c2) { if (c == '[') inb = true; else if (c == ']') inb = false; else if (!inb) l2 += c; }
                    std::vector<std::string> toks; { std::istringstream ls(l2); std::string t; while (ls >> t) toks.push_back(t); }
                    bool hasPublic = false, hasPrivate = false;
                    for (auto& t : toks) { if (t == "public") hasPublic = true; if (t == "private" || t == "static") hasPrivate = true; }   // a static is shared, not this object's setting
                    if (toks.size() >= 2 && (hasPublic || hasSerialize) && !hasPrivate) {
                        std::string name = toks.back();
                        bool valid = !name.empty() && (std::isalpha((unsigned char)name[0]) || name[0] == '_');
                        for (char c : name) if (!(std::isalnum((unsigned char)c) || c == '_')) valid = false;
                        std::string type;
                        for (auto& t : toks) {
                            if (t == name) break;
                            if (t == "public" || t == "private" || t == "static" ||
                                t == "const" || t == "readonly" || t == "var") continue;
                            type = t;
                        }
                        if (valid && !type.empty() && !kw.count(name) && !kw.count(type) && !seen.count(name)) {
                            ScriptField f;
                            f.name = name; f.type = type; f.def = "";
                            f.header = pendH; f.tooltip = pendT;
                            f.hasRange = pendR; f.rmin = pendRmin; f.rmax = pendRmax;
                            out.push_back(f); seen.insert(name);
                            pendH.clear(); pendT.clear(); pendR = false;
                        }
                    }
                }
            }
        }
        for (char c : code) { if (c == '{') ++depth; else if (c == '}') --depth; }
        if (depth < 0) depth = 0;
    }
    return out;
}

// Small picker for a run/crouch/prone key binding: the common choices plus
// whatever single character is currently bound. Returns true when changed.
bool KeyBindCombo(const char* label, char& key) {
    struct Opt { const char* name; char code; };
    static const Opt opts[] = {
        {"(none)", 0}, {"Shift", Input::KeyShift}, {"Ctrl", Input::KeyCtrl},
        {"C", 'c'}, {"Z", 'z'}, {"X", 'x'}, {"V", 'v'}, {"F", 'f'}, {"B", 'b'},
    };
    const int n = (int)(sizeof(opts) / sizeof(opts[0]));
    int cur = 0;
    for (int i = 0; i < n; ++i) if (opts[i].code == key) { cur = i; break; }
    bool changed = false;
    ImGui::SetNextItemWidth(UiPx(96));
    if (ImGui::BeginCombo(label, opts[cur].name)) {
        for (int i = 0; i < n; ++i)
            if (ImGui::Selectable(opts[i].name, cur == i)) { key = opts[i].code; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

// A movement controller's crouch / prone options (StanceControl), in a fold.
bool StanceControlFields(StanceControl& sc, const char* id) {
    char lbl[64];
    std::snprintf(lbl, sizeof(lbl), "Crouch / prone##%s", id);
    if (!ImGui::TreeNode(lbl)) return false;
    bool ch = false;
    auto L = [&](const char* name) { std::snprintf(lbl, sizeof(lbl), "%s##st%s", name, id); return lbl; };
    ch |= KeyBindCombo(L("Crouch Key"), sc.crouchKey);
    ch |= KeyBindCombo(L("Prone Key"), sc.proneKey);
    ch |= ImGui::Checkbox(L("Toggle (vs hold)"), &sc.toggle);
    ch |= ImGui::Checkbox(L("Allow Prone"), &sc.allowProne);
    ch |= ImGui::Checkbox(L("Resize Body"), &sc.resizeBody);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Crouching / prone shrink the collider (fit under low things);\nstanding up waits for headroom.");
    ch |= ImGui::DragFloat(L("Crouch Speed"), &sc.crouchSpeed, 0.05f, 0.0f, 20.0f);
    ch |= ImGui::DragFloat(L("Prone Speed"), &sc.proneSpeed, 0.05f, 0.0f, 20.0f);
    ch |= ImGui::SliderFloat(L("Crouch Height"), &sc.crouchHeight, 0.2f, 1.0f, "%.2f");
    ch |= ImGui::SliderFloat(L("Prone Height"), &sc.proneHeight, 0.1f, 1.0f, "%.2f");
    ImGui::TextDisabled("Scripts: SetStance(0 stand / 1 crouch / 2 prone).\nHow long changes take: the Animator's Stance changes.");
    ImGui::TreePop();
    return ch;
}

// Shared shape dropdown: lists every UIShape by its canonical name (UIShapeName)
// so all the widget pickers stay in sync as shapes are added — no more per-widget
// hardcoded name arrays to fall out of date. Returns true when the value changed.
bool ShapeCombo(const char* label, UIShape& shape, EditorState& ed,
                       float* radius, float defRadius) {
    static std::vector<const char*> names;
    if ((int)names.size() != kUIShapeCount) {
        names.clear();
        for (int i = 0; i < kUIShapeCount; ++i) names.push_back(UIShapeName(i));
    }
    int idx = (int)shape;
    if (ImGui::Combo(label, &idx, names.data(), (int)names.size())) {
        shape = (UIShape)idx; ed.dirty = true;
        // Picking a radius-driven shape (e.g. Rounded) with the radius still at 0
        // would render as a plain rectangle and read as "rounded doesn't work".
        // Seed a sensible default so the corners actually round the moment it's chosen.
        if (radius && *radius <= 0.0f && UIShapeUsesRadius(shape)) *radius = defRadius;
        return true;
    }
    return false;
}

// The "public" (user-defined, assignable) function names on a GameObject's script —
// what a Button's OnClick dropdown lists. Scans the retained source for top-level
// `function NAME(`, skipping the engine lifecycle/event callbacks (start/update/
// awake/on_*) which aren't meant to be wired by hand.
std::vector<std::string> ScriptPublicFunctions(GameObject* go) {
    std::vector<std::string> out;
    if (!go) return out;
    auto* sc = go->GetComponent<ScriptComponent>();
    if (!sc) return out;
    // Prefer the LIVE editor buffer (functions you just typed, before recompiling);
    // fall back to the last-compiled source. This is why the dropdown was empty —
    // Source() only updates on Run, so freshly-typed functions weren't seen.
    const char* live = PeekCodeBuffer(sc);
    std::string src = live ? std::string(live) : sc->Source();
    auto isIdent = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    auto consider = [&](const std::string& name) {
        if (name.empty()) return;
        std::string lower = name; for (auto& ch : lower) ch = (char)std::tolower((unsigned char)ch);
        if (lower == "start" || lower == "update" || lower == "awake") return;
        if (lower.rfind("on_", 0) == 0) return;     // engine event callbacks (on_click, ...)
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    };
    auto wordAt = [&](std::size_t i, const char* kw) {
        std::size_t n = std::strlen(kw);
        if (src.compare(i, n, kw) != 0) return false;
        bool before = (i == 0) || !isIdent((unsigned char)src[i-1]);
        bool after  = (i + n >= src.size()) || !isIdent((unsigned char)src[i+n]);
        return before && after;
    };
    // OkayScript style: `function name(...)`.
    for (std::size_t i = 0; (i = src.find("function", i)) != std::string::npos; ) {
        bool boundary = (i == 0) || !isIdent((unsigned char)src[i-1]);
        std::size_t j = i + 8;
        i = j;
        if (!boundary || j >= src.size() || !(src[j] == ' ' || src[j] == '\t')) continue;
        while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
        std::size_t s = j;
        while (j < src.size() && isIdent((unsigned char)src[j])) ++j;
        consider(src.substr(s, j - s));
        i = j;
    }
    // C# / OkaySource style: `public [static|virtual|override|async] <type> name(...)`.
    // The method name is the identifier immediately before the '(' on the
    // declaration; skip `public class/struct/enum/interface`.
    for (std::size_t i = 0; (i = src.find("public", i)) != std::string::npos; ) {
        std::size_t start = i; i += 6;
        if (start != 0 && isIdent((unsigned char)src[start-1])) continue;
        if (i >= src.size() || isIdent((unsigned char)src[i])) continue;   // "publicX"
        auto skipWs = [&] { while (i < src.size() && std::isspace((unsigned char)src[i])) ++i; };
        auto readWord = [&]() -> std::string {
            std::size_t s = i; while (i < src.size() && isIdent((unsigned char)src[i])) ++i;
            return src.substr(s, i - s);
        };
        skipWs();
        // Not a method: a type/field declaration we should ignore.
        if (wordAt(i, "class") || wordAt(i, "struct") || wordAt(i, "enum") || wordAt(i, "interface"))
            continue;
        // Skip modifiers, then the return type, keeping the LAST word before '(' as the name.
        std::string prev, word;
        bool sawParen = false;
        for (int guard = 0; guard < 8 && i < src.size(); ++guard) {
            word = readWord();
            // allow generic/array return types like List<int> or float[]
            while (i < src.size() && (src[i] == '<' || src[i] == '>' || src[i] == '[' ||
                                      src[i] == ']' || src[i] == ',' || src[i] == '.')) ++i;
            skipWs();
            if (i < src.size() && src[i] == '(') { sawParen = true; break; }
            if (word.empty()) break;
            prev = word;   // `word` is the type so far; `prev`..`word` shifts as we go
        }
        if (sawParen && !word.empty()) consider(word);   // identifier right before '('
    }
    return out;
}

} // namespace oked
