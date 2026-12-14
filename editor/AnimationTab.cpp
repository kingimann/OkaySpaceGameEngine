// The Animation tab (AnimationTab.hpp): the window itself, imported-model clips (ModelAnimator: edit-mode play,
// scrub and "Preview in Scene view") and the Object Animator timeline (record, keys, curves). Moved out of
// main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 4, part 1): only the includes, the namespace
// lines and the linkage of the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "AnimationTab.hpp"
#include "MainShared.hpp"          // the Animation tab's previews and Character clip editor, OpenModelFileDialog (main.cpp)
#include "ConsolePanel.hpp"        // ConsoleLog
#include "EditorWidgets.hpp"       // UiPx, TipSmallButton
#include "AnimatorPreview.hpp"     // apreview: the Inspector / graph clip preview

namespace oked {

// ---- Imported-model clips (ModelAnimator) in the Animation tab -----------------
// Play/pause/scrub that works in EDIT mode: each frame the model's nodes are posed
// from the clip, the focused preview renders, then every touched transform is
// RESTORED — the scene itself is never left mid-pose (nothing to dirty, nothing to
// fight Play mode or saving). In Play mode the clips run live instead.
// ---- "Preview in Scene view": while on, the clip preview pose is
// LEFT applied to the scene each frame instead of being restored after the inset
// render — the model animates right in the Scene/Game view while you scrub. The
// pre-preview pose is captured at toggle-on and restored at toggle-off/close.
ModelAnimator* g_maScenePrev = nullptr;
struct MaSceneBase { GameObject* go; Vec3 p; Quat r; Vec3 s; };
static std::vector<MaSceneBase> g_maScenePrevBase;
void StopModelScenePreview(EditorState& ed) {
    if (!g_maScenePrev) return;
    std::set<GameObject*> alive;
    for (const auto& up : ed.scene().Objects()) alive.insert(up.get());
    for (const MaSceneBase& b : g_maScenePrevBase)
        if (alive.count(b.go) && b.go->transform) {
            b.go->transform->localPosition = b.p;
            b.go->transform->localRotation = b.r;
            b.go->transform->localScale    = b.s;
        }
    // Re-deform any skinned meshes back onto the restored skeleton.
    for (const auto& up : ed.scene().Objects())
        if (auto* sm = up->GetComponent<SkinnedMesh>()) { sm->ResolveJoints(); sm->Skin(); }
    g_maScenePrev = nullptr;
    g_maScenePrevBase.clear();
}

// "Add animations from file..." (Mixamo-style: one character + one file per
// animation). Opens a multi-select picker and adds every clip to `modelRoot`.
void AddAnimationsFromFilesUI(EditorState& ed, GameObject* modelRoot, std::function<void()> onDone) {
    EditorState* edp = &ed;
    OpenModelFileDialog("Add animations (Mixamo FBX, glTF, DAE, BVH...)", true, [edp, modelRoot, onDone](const std::vector<std::string>& picked) {
        if (picked.empty()) return;
        EditorState& ed = *edp;
        ed.PushUndo();
        int total = 0;
        for (const std::string& one : picked) {
            if (one.empty()) continue;
            std::string log;
            int n = okay::AddAnimationsFromFile(ed.scene(), modelRoot, one, &log);
            total += n;
            ConsoleLog(std::filesystem::path(one).filename().string() + ": " + log, n > 0 ? 0 : 1);
        }
        if (total > 0) { ed.dirty = true; ConsoleLog("Added " + std::to_string(total) + " animation" + (total == 1 ? "" : "s") + " — pick them in the Clip list."); }
        if (onDone) onDone();
    });
}

static void DrawModelAnim(EditorState& ed, GameObject* go, ModelAnimator* ma) {
    static std::unordered_map<void*, float> s_time;
    static std::unordered_map<void*, bool>  s_run;
    float& t   = s_time[(void*)ma];
    bool&  run = s_run[(void*)ma];

    std::vector<std::string> names = ma->ClipNames();
    if (ma->active < 0 || ma->active >= (int)names.size()) ma->active = 0;
    const ModelAnimator::Clip& clip = ma->clips[ma->active];
    float len = 0.0f;
    for (const auto& nc : clip.nodes) len = std::max(len, nc.clip.Length());

    if (ed.isPlaying()) {
        // The scene is live: drive the real component, no preview machinery.
        ImGui::SetNextItemWidth(UiPx(230));
        if (ImGui::BeginCombo("Clip##maed", names[ma->active].c_str())) {
            for (int i = 0; i < (int)names.size(); ++i)
                if (ImGui::Selectable(names[i].c_str(), i == ma->active)) ma->PlayIndex(i);
            ImGui::EndCombo();
        }
        if (ImGui::Button("Play##maedlive")) ma->PlayIndex(ma->active);
        ImGui::SameLine(); ImGui::TextDisabled("Play mode — clips run live on the scene.");
        return;
    }

    // Advance the preview clock.
    if (run) {
        t += ImGui::GetIO().DeltaTime * (ma->speed <= 0.0f ? 1.0f : ma->speed);
        if (len > 0.0f) {
            if (ma->loop) t = std::fmod(t, len);
            else if (t >= len) { t = len; run = false; }
        }
    }

    // Resolve the clip's nodes WITHIN this model only (names can repeat across the
    // scene), and find its skinned meshes so the deform follows the posed skeleton.
    std::unordered_map<std::string, GameObject*> byName;
    std::vector<SkinnedMesh*> skins;
    for (const auto& up : ed.scene().Objects()) {
        GameObject* g = up.get();
        if (!g || !g->IsSelfOrDescendantOf(go)) continue;
        byName.emplace(g->name, g);   // keeps the first on duplicates
        if (auto* sm = g->GetComponent<SkinnedMesh>()) skins.push_back(sm);
    }

    // Pose -> skin -> render the preview -> restore. A paused preview reuses its
    // last image, so an idle Animation tab doesn't re-skin the model twice a frame.
    struct SavedTRS { Transform* tr; Vec3 p, s; Quat r; };
    std::vector<SavedTRS> saved;
    struct SavedW { BlendShapes* bs; std::vector<float> w; };
    std::vector<SavedW> savedW;
    const bool inScenePrev = g_maScenePrev == ma;
    static const void* s_prevMa = nullptr; static int s_prevClip = -1; static float s_prevT = -1.0f;
    const bool poseUnchanged = !run && !inScenePrev && s_prevMa == ma && s_prevClip == ma->active && s_prevT == t;
    s_prevMa = ma; s_prevClip = ma->active; s_prevT = t;
    auto pose = [&]() {
        saved.reserve(clip.nodes.size());
        for (const auto& nc : clip.nodes) {
            auto it = byName.find(nc.node);
            if (it == byName.end() || !it->second->transform) continue;
            Transform* tr = it->second->transform;
            saved.push_back({tr, tr->localPosition, tr->localScale, tr->localRotation});
            ApplyClipToTransform(nc.clip, tr, t, ma->loop);
            // Blend shape weight tracks: on the node, or its per-material parts.
            const auto& ch = nc.clip.Chan();
            if (ch.weights.empty()) continue;
            std::vector<BlendShapes*> targets;
            if (auto* b0 = it->second->GetComponent<BlendShapes>()) targets.push_back(b0);
            else for (Transform* c : tr->Children()) if (c && c->gameObject) if (auto* b1 = c->gameObject->GetComponent<BlendShapes>()) targets.push_back(b1);
            for (BlendShapes* bs : targets) {
                SavedW sw{bs, {}};
                for (const auto& sh : bs->shapes) sw.w.push_back(sh.weight);
                savedW.push_back(std::move(sw));
                for (const auto& w : ch.weights) bs->SetWeight(w.first, w.second->Evaluate(t));
                bs->Apply();
            }
        }
        for (SkinnedMesh* sm : skins) { sm->ResolveJoints(); sm->Skin(); }
    };
    // "Preview in Scene view": leave the pose applied so the model animates in
    // the Scene/Game view too; otherwise restore the scene pose (inset only).
    auto restore = [&]() {
        if (inScenePrev) return;
        for (const SavedTRS& s2 : saved) {
            s2.tr->localPosition = s2.p;
            s2.tr->localScale    = s2.s;
            s2.tr->localRotation = s2.r;
        }
        for (const SavedW& sw : savedW) {
            for (std::size_t i = 0; i < sw.w.size() && i < sw.bs->shapes.size(); ++i) sw.bs->shapes[i].weight = sw.w[i];
            sw.bs->Apply();
        }
        for (SkinnedMesh* sm : skins) sm->Skin();   // deform back to the scene pose
    };
    DrawAnimPreview(ed, go, pose, restore, poseUnchanged);

    // Clip picker + transport.
    ImGui::SetNextItemWidth(UiPx(230));
    if (ImGui::BeginCombo("Clip##maed", names[ma->active].c_str())) {
        for (int i = 0; i < (int)names.size(); ++i)
            if (ImGui::Selectable(names[i].c_str(), i == ma->active)) { ma->active = i; t = 0.0f; ed.dirty = true; }
        ImGui::EndCombo();
    }
    ImGui::SameLine(); ImGui::TextDisabled("%d of %d", ma->active + 1, ma->ClipCount());

    {   // The transport the Character editor and the property timeline use too.
        auto keyTimes = [&] {   // every node's key times, for previous / next key
            std::vector<float> ts;
            for (const auto& nc : clip.nodes) for (const auto& kv : nc.clip.Tracks()) for (const auto& k : kv.second.Keys()) ts.push_back(k.time);
            std::sort(ts.begin(), ts.end());
            return ts;
        };
        const int tr = AnimTransport(run);
        if (tr == 0) { t = 0.0f; run = false; }
        else if (tr == 1) { float b = 0.0f; for (float k : keyTimes()) if (k < t - 1e-3f) b = k; t = b; run = false; }
        else if (tr == 2) run = !run;
        else if (tr == 3) { for (float k : keyTimes()) if (k > t + 1e-3f) { t = k; break; } run = false; }
        else if (tr == 4) { t = len; run = false; }
        ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 1.5f);
        ImGui::SetNextItemWidth(ImGui::GetFrameHeight() * 2.8f);
        if (ImGui::DragFloat("##maedtime", &t, 0.01f, 0.0f, len > 0.05f ? len : 1.0f, "%.2fs")) run = false;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Playhead (the dope sheet below scrubs too)");
        ImGui::SameLine(); ImGui::Text("len %.2fs", len);
        ImGui::SameLine(); ImGui::TextDisabled("%d animated node(s)", (int)clip.nodes.size());
    }

    bool ch = false;
    ch |= ImGui::Checkbox("Loop##maed", &ma->loop);
    ImGui::SameLine();
    ch |= ImGui::Checkbox("Auto-play on start##maed", &ma->autoPlay);
    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(90));
    ch |= ImGui::DragFloat("Speed##maed", &ma->speed, 0.02f, 0.05f, 5.0f);
    if (ch) ed.dirty = true;

    // scene preview: the playing/scrubbed pose shows on the model in
    // the Scene view itself, not just the inset above.
    bool scenePrev = (g_maScenePrev == ma);
    if (ImGui::Checkbox("Preview in Scene view##maed", &scenePrev)) {
        StopModelScenePreview(ed);              // restore whatever was previewing
        if (scenePrev) {
            okay::editor::apreview::Stop(ed.scene());   // one pose on this model
            // Capture the pre-preview pose of every node any clip animates.
            std::set<GameObject*> caught;
            for (const auto& cl : ma->clips)
                for (const auto& nc : cl.nodes) {
                    auto it = byName.find(nc.node);
                    if (it == byName.end() || !it->second->transform || caught.count(it->second)) continue;
                    caught.insert(it->second);
                    g_maScenePrevBase.push_back({it->second,
                                                 it->second->transform->localPosition,
                                                 it->second->transform->localRotation,
                                                 it->second->transform->localScale});
                }
            g_maScenePrev = ma;
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Animate the model in the Scene view while you play/scrub here.\nThe original pose is restored when\nyou untick this or close the window — turn it OFF before saving.");

    // ---- Manage the clip library: rename / duplicate / delete ----
    ImGui::Separator();
    if (ImGui::Button("+ Add animations from file\xE2\x80\xA6##maed")) AddAnimationsFromFilesUI(ed, go);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Add clips from other files to this model: Mixamo animations\n"
                          "(download them \"Without Skin\"), or any FBX / glTF with takes.\n"
                          "Bones are matched by name; other characters' clips are retargeted.");
    {
        char nb[64];
        std::snprintf(nb, sizeof(nb), "%s", ma->clips[ma->active].name.c_str());
        ImGui::SetNextItemWidth(UiPx(230));
        if (ImGui::InputText("Rename##maed", nb, sizeof(nb))) {
            std::string oldName = ma->clips[ma->active].name;
            ma->clips[ma->active].name = nb;
            // Keep locomotion (idle/walk/run) references pointing at the same clip.
            if (ma->idleClip == oldName) ma->idleClip = nb;
            if (ma->walkClip == oldName) ma->walkClip = nb;
            if (ma->runClip  == oldName) ma->runClip  = nb;
            for (std::string* c : {&ma->crouchClip, &ma->crouchWalkClip, &ma->proneClip, &ma->crawlClip, &ma->getUpClip})
                if (*c == oldName) *c = nb;
            ed.dirty = true;
        }
        if (ImGui::IsItemActivated()) ed.PushUndo();
        ImGui::SameLine();
        int dup = -1, del = -1;   // mutate AFTER the UI so no reference goes stale
        if (ImGui::SmallButton("Duplicate##maed")) dup = ma->active;
        ImGui::SameLine();
        ImGui::BeginDisabled(ma->ClipCount() <= 1);
        if (ImGui::SmallButton("Delete##maed")) del = ma->active;
        ImGui::EndDisabled();
        if (dup >= 0) {
            ed.PushUndo();
            ModelAnimator::Clip copy = ma->clips[dup];
            copy.name += " copy";
            ma->clips.insert(ma->clips.begin() + dup + 1, std::move(copy));
            ma->active = dup + 1; t = 0.0f; ed.dirty = true;
        } else if (del >= 0) {
            ed.PushUndo();
            ma->clips.erase(ma->clips.begin() + del);
            if (ma->active >= (int)ma->clips.size()) ma->active = (int)ma->clips.size() - 1;
            t = 0.0f; ed.dirty = true;
        }

        // Copy/Paste a clip BETWEEN models (same-skeleton retarget: node names must
        // match; unmatched nodes just stay still on the target).
        static ModelAnimator::Clip s_clipClipboard;
        static bool s_clipCopied = false;
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy##maed")) { s_clipClipboard = ma->clips[ma->active]; s_clipCopied = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy this clip — paste it on another model with the same bone names");
        ImGui::SameLine();
        ImGui::BeginDisabled(!s_clipCopied);
        if (ImGui::SmallButton("Paste##maed")) {
            ed.PushUndo();
            int matched = 0;
            for (const auto& nc : s_clipClipboard.nodes)
                if (ed.scene().Find(nc.node)) ++matched;
            ma->clips.push_back(s_clipClipboard);
            ma->active = (int)ma->clips.size() - 1; t = 0.0f; ed.dirty = true;
            ConsoleLog("Pasted clip '" + s_clipClipboard.name + "' (" + std::to_string(matched) + "/" +
                       std::to_string(s_clipClipboard.nodes.size()) + " bones matched in scene)");
        }
        ImGui::EndDisabled();

        // Reverse + time-stretch: play a clip backwards (stand-up from a fall,
        // rewind a door), or bake it slower/faster than 1x (events follow).
        ImGui::SameLine();
        if (ImGui::SmallButton("Reverse##maed")) {
            ed.PushUndo(); ma->ReverseClip(ma->active); t = 0.0f; ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Flip this clip in time so it plays backwards (events move with it).");
        {
            static float s_stretch = 1.0f;
            ImGui::SetNextItemWidth(UiPx(80));
            ImGui::DragFloat("##mastretch", &s_stretch, 0.05f, 0.1f, 10.0f, "x%.2f");
            ImGui::SameLine();
            if (ImGui::SmallButton("Scale Time##maed") && s_stretch > 0.01f) {
                ed.PushUndo(); ma->ScaleClipTime(ma->active, s_stretch); t = 0.0f; ed.dirty = true;
                ConsoleLog("Clip '" + ma->clips[ma->active].name + "' rescaled x" + std::to_string(s_stretch).substr(0, 4));
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bake the clip slower/faster: x2 = twice as long (slow motion),\nx0.5 = twice as fast. Keys and events are re-timed permanently\n(the Speed slider above changes playback only).");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Bake In-Place##maed")) {
            ed.PushUndo();
            if (ma->BakeClipInPlace(ma->active)) {
                ed.dirty = true;
                ConsoleLog("Stripped the travelling root translation out of '" + ma->clips[ma->active].name + "' — it now plays in place.");
            } else ConsoleLog("'" + ma->clips[ma->active].name + "' has no travelling root translation to strip.", 1);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("PERMANENTLY strip this clip's travelling root translation (a downloaded\nwalk that moves forward becomes an in-place walk). For controller-driven\ncharacters the 'Animate in place' toggle does this non-destructively.");

        // Split: carve a time range out of the active clip into a NEW named clip —
        // how a single-take file (Mixamo/Meshy "one long animation") becomes
        // separate idle/walk/attack clips. Keys are re-timed to start at 0, with
        // sampled boundary keys so the cut plays exactly like that range did.
        ImGui::SameLine();
        if (ImGui::SmallButton("Split...##maed")) ImGui::OpenPopup("SplitClip");
        if (ImGui::BeginPopupModal("SplitClip", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            static char  s_name[48] = "part";
            static float s_a = 0.0f, s_b = 0.0f;
            if (ImGui::IsWindowAppearing()) { s_a = 0.0f; s_b = len; }
            ImGui::TextDisabled("New clip from a range of '%s' (%.2fs long)",
                                ma->clips[ma->active].name.c_str(), len);
            ImGui::InputText("Name##split", s_name, sizeof(s_name));
            ImGui::DragFloatRange2("Range (s)##split", &s_a, &s_b, 0.01f, 0.0f, len > 0.0f ? len : 1.0f, "%.2f");
            ImGui::BeginDisabled(s_b - s_a < 0.01f || !s_name[0]);
            if (ImGui::Button("Create Clip##split", ImVec2(UiPx(130), 0))) {
                ed.PushUndo();
                const ModelAnimator::Clip& src = ma->clips[ma->active];
                ModelAnimator::Clip cut;
                cut.name = s_name;
                for (const auto& nc : src.nodes) {
                    ModelAnimator::NodeClip nn; nn.node = nc.node;
                    nn.clip.smoothKeys = nc.clip.smoothKeys;   // an imported clip stays linear
                    for (const auto& kv : nc.clip.Tracks()) {
                        bool f = false;
                        float va = nc.clip.Evaluate(kv.first, s_a, f);
                        if (f) nn.clip.AddKey(kv.first, 0.0f, va);
                        for (const auto& k : kv.second.Keys())
                            if (k.time > s_a && k.time < s_b)
                                nn.clip.AddKey(kv.first, k.time - s_a, k.value);
                        float vb = nc.clip.Evaluate(kv.first, s_b, f);
                        if (f) nn.clip.AddKey(kv.first, s_b - s_a, vb);
                    }
                    if (!nn.clip.Tracks().empty()) cut.nodes.push_back(std::move(nn));
                }
                if (!cut.nodes.empty()) {
                    ma->clips.insert(ma->clips.begin() + ma->active + 1, std::move(cut));
                    ma->active = ma->active + 1; t = 0.0f; ed.dirty = true;
                    ConsoleLog(std::string("Created clip '") + s_name + "'");
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel##split", ImVec2(UiPx(90), 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    // ---- Events: named markers fired as the clip plays (footsteps, hit windows).
    // Scripts read them with anim_event(); Blend in the Inspector crossfades switches.
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Events##maed")) {
        ModelAnimator::Clip& cur = ma->clips[ma->active];
        static char s_evName[48] = "";
        ImGui::SetNextItemWidth(UiPx(160));
        ImGui::InputTextWithHint("##maevname", "event name...", s_evName, sizeof(s_evName));
        ImGui::SameLine();
        ImGui::BeginDisabled(!s_evName[0]);
        if (ImGui::SmallButton("Add at Time##maev")) {
            ed.PushUndo();
            std::string nm = s_evName;
            for (char& c2 : nm) if (c2 == ' ') c2 = '_';
            cur.events.push_back({t, nm});
            std::sort(cur.events.begin(), cur.events.end(),
                      [](const ModelAnimator::ClipEvent& a, const ModelAnimator::ClipEvent& b) { return a.time < b.time; });
            ed.dirty = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("read them in a script with anim_event()");
        int evDel = -1;
        for (int i = 0; i < (int)cur.events.size(); ++i) {
            ImGui::PushID(2000 + i);
            char lbl[80];
            std::snprintf(lbl, sizeof(lbl), "%.2fs  %s", cur.events[i].time, cur.events[i].name.c_str());
            if (ImGui::Button(lbl)) { t = cur.events[i].time; run = false; }   // jump the playhead
            ImGui::SameLine();
            if (oked::TipSmallButton("Remove", "x")) evDel = i;
            ImGui::PopID();
        }
        if (evDel >= 0) { ed.PushUndo(); cur.events.erase(cur.events.begin() + evDel); ed.dirty = true; }
        if (cur.events.empty()) ImGui::TextDisabled("No events — scrub the Time, name one, press Add.");
    }

    // ---- Dope sheet: per-node key diamonds for the active clip + the shared
    // playhead. Click anywhere on a row to seek there. Read-only.
    if (ImGui::CollapsingHeader("Dope Sheet##maed")) {
        const ModelAnimator::Clip& cur = ma->clips[ma->active];
        float span = len > 0.05f ? len : 1.0f;
        ImDrawList* ddl = ImGui::GetWindowDrawList();
        // Shared geometry so the ruler and every row line up column-for-column.
        float dsW = ImGui::GetContentRegionAvail().x - 8.0f; if (dsW < 60.0f) dsW = 60.0f;
        float pxPerSec = dsW / span;
        float dsStep = pxPerSec > 400.0f ? 0.1f : pxPerSec > 160.0f ? 0.25f
                     : pxPerSec > 80.0f  ? 0.5f : 1.0f;
        // ---- Time ruler: ticks + second labels + playhead time; drag to seek.
        {
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            const float rh = ImGui::GetFrameHeight();
            AnimDrawRuler(ddl, r0, dsW, rh, r0.y + rh, AnimTimeView{0.0f, span}, 0.0f, len, 0);
            float phx = r0.x + (t / span) * dsW;
            AnimDrawPlayhead(ddl, phx, r0.y, r0.y + rh, false);
            char pb[24]; std::snprintf(pb, sizeof(pb), "%.2fs", t);
            ImVec2 pbs = ImGui::CalcTextSize(pb);
            float pbx = phx + 5.0f;
            if (pbx + pbs.x > r0.x + dsW) pbx = phx - pbs.x - 5.0f;   // keep the label inside
            ddl->AddText(ImVec2(pbx, r0.y + 2.0f), IM_COL32(255, 210, 0, 255), pb);
            ImGui::InvisibleButton("##dsruler", ImVec2(dsW, rh + 2.0f));
            if (ImGui::IsItemActive() || ImGui::IsItemClicked()) {
                t = Mathf::Clamp((ImGui::GetIO().MousePos.x - r0.x) / dsW, 0.0f, 1.0f) * span;
                run = false;
            }
        }
        int shown = 0;
        for (const auto& nc : cur.nodes) {
            if (++shown > 40) { ImGui::TextDisabled("... %d more node(s)", (int)cur.nodes.size() - 40); break; }
            ImGui::PushID(3000 + shown);
            ImGui::TextDisabled("%s", nc.node.c_str());
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            float w = dsW;
            const float h = 12.0f;
            ddl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(40, 44, 54, 255), 3.0f);
            // Faint grid lines aligned with the ruler's ticks.
            for (float ts2 = dsStep; ts2 < span; ts2 += dsStep) {
                float x = p0.x + (ts2 / span) * w;
                bool major = std::fabs(ts2 - std::round(ts2)) < 1e-3f;
                ddl->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + h),
                             IM_COL32(255, 255, 255, major ? 20 : 9), 1.0f);
            }
            // Diamonds: the union of this node's track keys (quantized so a TRS key
            // authored across 10 tracks draws once). Keys at the playhead light up.
            float lastQ = -1.0f;
            std::vector<float> times;
            for (const auto& kv : nc.clip.Tracks())
                for (const auto& k : kv.second.Keys()) times.push_back(k.time);
            std::sort(times.begin(), times.end());
            for (float kt : times) {
                float q = std::round(kt * 200.0f) / 200.0f;   // 5ms bucket
                if (q == lastQ) continue;
                lastQ = q;
                float kx = p0.x + (q / span) * w;
                float ky = p0.y + h * 0.5f, kr = 3.4f;
                bool atHead = std::fabs(q - t) < 0.02f;
                ImU32 kcol = atHead ? IM_COL32(255, 230, 120, 255) : IM_COL32(120, 200, 255, 255);
                ddl->AddQuadFilled(ImVec2(kx, ky - kr), ImVec2(kx + kr, ky),
                                   ImVec2(kx, ky + kr), ImVec2(kx - kr, ky), kcol);
            }
            // Event markers on every row (they're clip-wide).
            for (const auto& ev : cur.events) {
                float ex = p0.x + (ev.time / span) * w;
                ddl->AddTriangleFilled(ImVec2(ex - 3.5f, p0.y), ImVec2(ex + 3.5f, p0.y),
                                       ImVec2(ex, p0.y + 5.0f), IM_COL32(255, 210, 90, 230));
            }
            // Playhead + click-to-seek (Ctrl snaps the scrub to the nearest key).
            float px = p0.x + (t / span) * w;
            ddl->AddLine(ImVec2(px, p0.y), ImVec2(px, p0.y + h), IM_COL32(255, 210, 0, 255), 1.5f);
            ImGui::InvisibleButton("##dsrow", ImVec2(w, h + 3.0f));
            if (ImGui::IsItemActive() || ImGui::IsItemClicked()) {
                float mx2 = ImGui::GetIO().MousePos.x;
                t = Mathf::Clamp((mx2 - p0.x) / w, 0.0f, 1.0f) * span;
                if (ImGui::GetIO().KeyCtrl && !times.empty()) {
                    float best = times[0];
                    for (float kt : times) if (std::fabs(kt - t) < std::fabs(best - t)) best = kt;
                    t = best;
                }
                run = false;
            }
            // Hovering near a key: outline it and show its exact time (hold Ctrl
            // while scrubbing to snap to it).
            if (ImGui::IsItemHovered() && !times.empty()) {
                float mt = Mathf::Clamp((ImGui::GetIO().MousePos.x - p0.x) / w, 0.0f, 1.0f) * span;
                float best = times[0];
                for (float kt : times) if (std::fabs(kt - mt) < std::fabs(best - mt)) best = kt;
                if (std::fabs(best - mt) * pxPerSec < 6.0f) {
                    float kx = p0.x + (best / span) * w, ky = p0.y + h * 0.5f, kr = 5.0f;
                    ddl->AddQuad(ImVec2(kx, ky - kr), ImVec2(kx + kr, ky),
                                 ImVec2(kx, ky + kr), ImVec2(kx - kr, ky),
                                 IM_COL32(255, 255, 255, 220), 1.5f);
                    ImGui::SetTooltip("key @ %.3fs  (Ctrl+click to snap)", best);
                }
            }
            ImGui::PopID();
        }
        if (cur.nodes.empty()) ImGui::TextDisabled("This clip animates no nodes.");
    }
    if (g_maScenePrev == ma)
        ImGui::TextDisabled("Previewing IN the Scene view — untick 'Preview in Scene view' to restore the pose.");
    else
        ImGui::TextDisabled("Edit-mode preview — the scene pose isn't touched. Press Play (toolbar) to run it for real.");
}

static void DrawObjectAnimTimeline(EditorState& ed, GameObject* go, Animator* an);
void DrawAnimationEditor(EditorState& ed) {
    g_animSceneLines.clear();   // the onion skin: a shown Character editor refills it below
    // Hiding this window stops only the drafts it owns. The inspector / graph
    // preview (apreview) keeps playing, and so does a built-in grid preview
    // already running — selection, not the window, ends that one.
    if (!g_showAnimation) { StopAnimPreview(); StopModelScenePreview(ed); return; }
    // Docked with the bottom panels (Console / Project) on first open, never floating
    // over the Scene view. The ### id is new so older layouts that saved it floating
    // pick up the docked default once.
    if (ImGuiWindow* con = ImGui::FindWindowByName("###Console"))
        if (con->DockId) ImGui::SetNextWindowDockID(con->DockId, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Animation###AnimationDock", &g_showAnimation)) { ImGui::End(); return; }
    // The bottom dock is sized for a console; once per session, when the Animation
    // tab is first shown there, grow it so the timeline has room for its rows.
    {
        static bool s_grown = false;
        ImGuiDockNode* node = ImGui::GetWindowDockNode();
        if (!s_grown && node && node->ParentNode && ImGui::IsWindowAppearing() == false) {
            s_grown = true;
            float want = ImGui::GetMainViewport()->Size.y * 0.40f;
            if (node->Size.y < want) {
                ImGui::DockBuilderSetNodeSize(node->ID, ImVec2(node->Size.x, want));
                // The sibling (Scene view) gives up the height.
                ImGuiDockNode* par = node->ParentNode;
                ImGuiDockNode* sib = par->ChildNodes[0] == node ? par->ChildNodes[1] : par->ChildNodes[0];
                if (sib && par->SplitAxis == ImGuiAxis_Y)
                    ImGui::DockBuilderSetNodeSize(sib->ID, ImVec2(sib->Size.x, std::max(120.0f, par->Size.y - want)));
            }
        }
    }
    GameObject* go = ed.selected();
    if (!go || !go->transform) {
        StopAnimPreview();
        ImGui::TextDisabled("Select an object to animate it.");
        ImGui::End(); return;
    }
    // A Character on the selection — or on an ancestor, if a rig PART is selected. In
    // the latter case we animate the parent Character with that bone pre-focused, so
    // clicking "R Upper Arm" in the hierarchy keys that bone directly.
    Character* ch = go->GetComponent<Character>();
    GameObject* charObj = ch ? go : nullptr;
    int focusBone = -1;
    if (!ch) {
        for (Transform* t = go->transform->Parent(); t; t = t->Parent())
            if (t->gameObject) if (auto* c = t->gameObject->GetComponent<Character>()) {
                ch = c; charObj = t->gameObject;
                for (int i = 0; i < Character::BoneCount(); ++i)
                    if (go->name == Character::BoneName(i)) { focusBone = i; break; }
                break;
            }
    }
    if (ch) {
        if (g_animPreview && g_animPreview != ch) StopAnimPreview();
        if (g_livePrevCh && g_livePrevCh != ch) StopLivePreview(ed);
        // A swapped/rigged model's imported clips live on a ModelAnimator on (or
        // UNDER) this character — offer BOTH panels with tabs, instead of the
        // Character hiding the imported clips entirely.
        ModelAnimator* subMa = nullptr; GameObject* subMaObj = nullptr;
        GameObject* chGo = charObj ? charObj : go;
        for (const auto& up : ed.scene().Objects()) {
            GameObject* g2 = up.get();
            if (!g2 || !g2->IsSelfOrDescendantOf(chGo)) continue;
            if (auto* m = g2->GetComponent<ModelAnimator>())
                if (m->ClipCount() > 0) { subMa = m; subMaObj = g2; break; }
        }
        if (subMa) {
            if (ImGui::BeginTabBar("##animtabs")) {
                if (ImGui::BeginTabItem("Character")) {
                    StopModelScenePreview(ed);
                    DrawCharacterAnim(ed, chGo, ch, focusBone);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Imported Clips")) {
                    StopAnimPreview();
                    StopLivePreview(ed);
                    if (g_maScenePrev && g_maScenePrev != subMa) StopModelScenePreview(ed);
                    DrawModelAnim(ed, subMaObj, subMa);
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::End(); return;
        }
        StopModelScenePreview(ed);
        DrawCharacterAnim(ed, chGo, ch, focusBone);
        ImGui::End(); return;
    }
    StopAnimPreview();
    // An imported model (FBX/GLB): its clips live on a ModelAnimator on the import
    // root — resolve it from the selection or any ancestor, so clicking a bone or a
    // mesh part still lands on the model's animation panel.
    {
        ModelAnimator* ma = go->GetComponent<ModelAnimator>();
        GameObject* maObj = ma ? go : nullptr;
        if (!ma) {
            for (Transform* pt = go->transform->Parent(); pt; pt = pt->Parent())
                if (pt->gameObject)
                    if (auto* m = pt->gameObject->GetComponent<ModelAnimator>()) {
                        ma = m; maObj = pt->gameObject; break;
                    }
        }
        if (ma && ma->ClipCount() > 0) {
            if (g_maScenePrev && g_maScenePrev != ma) StopModelScenePreview(ed);
            DrawModelAnim(ed, maObj, ma);
            ImGui::End(); return;
        }
        // A rigged model with no clips yet: the import root is the topmost ancestor
        // that owns a SkinnedMesh somewhere below it.
        bool rigged = false; GameObject* modelRoot = go;
        for (Transform* pt = go->transform; pt; pt = pt->Parent())
            if (pt->gameObject) {
                for (const auto& up : ed.scene().Objects())
                    if (up->IsSelfOrDescendantOf(pt->gameObject) && up->GetComponent<SkinnedMesh>()) { rigged = true; modelRoot = pt->gameObject; break; }
            }
        if (rigged) {
            ImGui::TextWrapped("'%s' is a rigged model with no animations yet.", modelRoot->name.c_str());
            if (ImGui::Button("+ Add animations from file\xE2\x80\xA6", ImVec2(UiPx(260), 0))) AddAnimationsFromFilesUI(ed, modelRoot);
            ImGui::TextDisabled("Mixamo: download each animation as FBX \"Without Skin\" and add them here.");
            ImGui::Separator();
        }
    }
    StopModelScenePreview(ed);
    Animator* an = go->GetComponent<Animator>();
    if (!an) {
        ImGui::TextDisabled("'%s' has no Clip Player.", go->name.c_str());
        if (ImGui::Button("Add Clip Player")) { go->AddComponent<Animator>(); ed.dirty = true; }
        ImGui::TextDisabled("Tip: to animate a Character, select it (or any of its parts) - its pose and clip tools open here.");
        ImGui::End(); return;
    }
    DrawObjectAnimTimeline(ed, go, an);
    ImGui::End();
}

// ---- Object Animator timeline ---------------------
// Edit-mode authoring for a plain Animator: the editor owns the playhead and plays
// the clip itself (scene Update doesn't run outside Play), the pose is sampled only
// when the playhead moves (so gizmo edits in the Scene view stick), and Record mode
// keys whatever you change — move/rotate/scale with the Scene gizmos or the fields
// here and a key lands at the playhead. Layout: [preview] [controls + tracks] [timeline].
struct AnimEdState {
    float t = 0.0f;
    bool  playing = false;
    bool  record = false;
    bool  preview = true;
    float lastApplied = -1.0f;      // playhead time last sampled onto the transform
    std::size_t lastSig = 0;        // clip signature at that sample (keys edited -> resample)
    bool  haveSnap = false;
    Vec3  snapPos, snapScale; Quat snapRot;
    float viewLen = 0.0f;           // visible seconds on the timeline (0 = fit)
    float viewStart = 0.0f;         // first visible second (middle-drag pans)
    bool  expanded[3] = {false, false, false};
    bool  curves = false;           // Curves view instead of the key rows
    int   curveGroup = -1;          // which group the Curves view shows (-1 = all)
    int   fps = 30;                 // frame snap (0 = free)
    // Key selection: (track or group prefix, time).
    std::vector<std::pair<std::string, float>> sel;
    bool  dragKeys = false; float dragFrom = 0.0f, dragDelta = 0.0f;
    bool  boxing = false; ImVec2 boxFrom;
    int   evDrag = -1; float evDragT = 0.0f;
    int   evEdit = -1; char evName[48] = {0};
    std::string cvTrack; float cvTime = 0.0f; bool cvDrag = false;
    int   presetIdx = 0; float presetAmt = -1.0f, presetDur = 1.0f;
    std::string menuPrefix; float menuTime = 0.0f;
    float scrollY = 0.0f;           // rows scrolled up when they don't fit
};
static std::vector<AnimationClip::KeyCopy> g_animKeyClipboard;
static std::size_t AnimClipSig(const AnimationClip& c) {
    std::size_t h = c.Tracks().size() * 1315423911u;
    for (const auto& kv : c.Tracks())
        for (const auto& k : kv.second.Keys()) {
            std::uint32_t a, b; std::memcpy(&a, &k.time, 4); std::memcpy(&b, &k.value, 4);
            h ^= (std::size_t)a * 2654435761u + (std::size_t)b + (h << 6) + (h >> 2);
        }
    return h;
}
static void DrawObjectAnimTimeline(EditorState& ed, GameObject* go, Animator* an) {
    // Keyed by name: undo rebuilds the object, and the playhead should survive that.
    static std::unordered_map<std::string, AnimEdState> s_state;
    AnimEdState& st = s_state[go->name];
    Transform* tr = go->transform;
    AnimationClip& clip = an->clip;
    const ImGuiStyle& sty = ImGui::GetStyle();
    const bool playMode = ed.isPlaying();
    float len = clip.Length();

    // Track groups shown as timeline rows (prefix match on the track name).
    struct Grp { const char* label; const char* prefix; ImU32 col; };
    static const Grp kGroups[] = {
        {"Position", "position.", IM_COL32(110, 170, 255, 255)},
        {"Rotation", "rotation.", IM_COL32(120, 210, 140, 255)},
        {"Scale",    "scale.",    IM_COL32(235, 180,  90, 255)},
    };
    const int nG = 3;
    auto axisCol = [](const std::string& track) -> ImU32 {
        char a = track.empty() ? 0 : track.back();
        if (a == 'x') return IM_COL32(235, 95, 95, 255);
        if (a == 'y') return IM_COL32(120, 210, 110, 255);
        if (a == 'z') return IM_COL32(100, 150, 255, 255);
        return IM_COL32(190, 190, 200, 255);
    };
    auto keyTimes = [&](const std::string& prefix) {
        std::vector<float> ts;
        for (const auto& kv : clip.Tracks())
            if (kv.first.compare(0, prefix.size(), prefix) == 0)
                for (const auto& k : kv.second.Keys()) ts.push_back(k.time);
        std::sort(ts.begin(), ts.end());
        std::vector<float> out;
        for (float v : ts) if (out.empty() || v - out.back() > 1e-3f) out.push_back(v);
        return out;
    };
    auto hasEulerRot = [&] { return clip.HasTrack("rotation.x") || clip.HasTrack("rotation.y") || clip.HasTrack("rotation.z"); };
    auto hasQuatRot  = [&] { return clip.HasTrack("rotation.qw"); };
    // Every edit: one undo step, and the clip's tracks hold their ends (instead of
    // each looping on its own span) so a key at 2s doesn't make a 1s track repeat.
    auto beginEdit = [&] {
        ed.PushUndo();
        if (!clip.Spanned()) clip.SpanTracks(0.0f);
        ed.dirty = true;
    };
    // Keying helpers (at the playhead).
    auto keyPos = [&] { clip.AddKey("position.x", st.t, tr->localPosition.x); clip.AddKey("position.y", st.t, tr->localPosition.y); clip.AddKey("position.z", st.t, tr->localPosition.z); };
    auto keyScale = [&] { clip.AddKey("scale.x", st.t, tr->localScale.x); clip.AddKey("scale.y", st.t, tr->localScale.y); clip.AddKey("scale.z", st.t, tr->localScale.z); };
    auto keyRot = [&] {
        if (hasEulerRot() && !hasQuatRot()) {   // keep an existing euler clip euler
            Vec3 e = tr->localRotation.ToEuler();
            clip.AddKey("rotation.x", st.t, e.x); clip.AddKey("rotation.y", st.t, e.y); clip.AddKey("rotation.z", st.t, e.z);
            return;
        }
        Quat q = tr->localRotation;
        // Stay in the hemisphere of the existing curve so interpolation takes the short way.
        bool f; float pw = clip.Evaluate("rotation.qw", st.t, f);
        if (f) {
            bool f2; float px = clip.Evaluate("rotation.qx", st.t, f2), py = clip.Evaluate("rotation.qy", st.t, f2),
                           pz = clip.Evaluate("rotation.qz", st.t, f2);
            if (px * q.x + py * q.y + pz * q.z + pw * q.w < 0.0f) q = Quat{-q.x, -q.y, -q.z, -q.w};
        }
        clip.AddKey("rotation.qx", st.t, q.x); clip.AddKey("rotation.qy", st.t, q.y);
        clip.AddKey("rotation.qz", st.t, q.z); clip.AddKey("rotation.qw", st.t, q.w);
    };
    auto keyGroup = [&](int g) { if (g == 0) keyPos(); else if (g == 1) keyRot(); else keyScale(); };
    auto keyAll = [&] { beginEdit(); keyPos(); keyRot(); keyScale(); };
    auto snapshot = [&] { st.snapPos = tr->localPosition; st.snapRot = tr->localRotation; st.snapScale = tr->localScale; st.haveSnap = true; };

    // ---- Selected keys -> the concrete (track, time, value) keys they cover ------
    struct RealKey { std::string track; float time; float value; };
    auto expandSel = [&] {
        std::vector<RealKey> out;
        for (const auto& kv : clip.Tracks())
            for (const auto& k : kv.second.Keys()) {
                bool hit = false;
                for (const auto& s : st.sel)
                    if (kv.first.compare(0, s.first.size(), s.first) == 0 && std::fabs(k.time - s.second) < 1e-3f) { hit = true; break; }
                if (hit) out.push_back({kv.first, k.time, k.value});
            }
        return out;
    };
    auto removeReal = [&](const std::vector<RealKey>& ks) {
        for (const auto& rk : ks)
            if (AnimationCurve* c = clip.Track(rk.track))
                for (std::size_t i = 0; i < c->Keys().size(); ++i)
                    if (std::fabs(c->Keys()[i].time - rk.time) < 1e-3f) { c->RemoveKey(i); break; }
        std::vector<std::string> empty;
        for (const auto& kv : clip.Tracks()) if (kv.second.Empty()) empty.push_back(kv.first);
        for (const auto& n : empty) clip.RemoveTrack(n);
        clip.Recompute();
    };
    auto isSel = [&](const std::string& prefix, float t) {
        for (const auto& s : st.sel)
            if (std::fabs(s.second - t) < 1e-3f && (s.first == prefix || prefix.compare(0, s.first.size(), s.first) == 0)) return true;
        return false;
    };
    auto deleteSel = [&] {
        if (st.sel.empty()) return;
        beginEdit(); removeReal(expandSel()); st.sel.clear();
    };
    auto copySel = [&] {
        auto ks = expandSel();
        if (ks.empty()) return;
        float first = 1e30f; for (const auto& k : ks) first = std::min(first, k.time);
        g_animKeyClipboard.clear();
        for (const auto& k : ks) g_animKeyClipboard.push_back({k.track, k.time - first, k.value});
        ConsoleLog("Copied " + std::to_string(ks.size()) + " key value(s)");
    };
    auto paste = [&] {
        if (g_animKeyClipboard.empty()) return;
        beginEdit(); clip.PasteKeys(g_animKeyClipboard, st.t);
    };
    auto selectAll = [&] { st.sel.clear(); for (float k : keyTimes("")) st.sel.push_back({"", k}); };

    // ---- Edit-mode playback / sampling / record -------------------------------
    if (playMode) {
        st.playing = false;
        st.t = an->Time();
        if (len > 0.0f && clip.loop) st.t = std::fmod(st.t, len);
    } else {
        if (st.playing) {
            st.t += ImGui::GetIO().DeltaTime * an->speed;
            if (len <= 0.0f) st.t = 0.0f;
            else if (st.t > len) { if (clip.loop) st.t = std::fmod(st.t, len); else { st.t = len; st.playing = false; } }
        }
        // Record: anything the user changed since the last sample gets keyed here.
        if (st.record && st.haveSnap && !st.playing) {
            bool any = false;
            bool movedP = (tr->localPosition - st.snapPos).Magnitude() > 1e-5f;
            Quat a = tr->localRotation, b = st.snapRot;
            bool movedR = std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) + std::fabs(a.w - b.w) > 1e-5f;
            bool movedS = (tr->localScale - st.snapScale).Magnitude() > 1e-5f;
            if (movedP || movedR || movedS) { if (!clip.Spanned()) clip.SpanTracks(0.0f); }
            if (movedP) { keyPos(); any = true; }
            if (movedR) { keyRot(); any = true; }
            if (movedS) { keyScale(); any = true; }
            if (any) { ed.dirty = true; snapshot(); st.lastSig = AnimClipSig(clip); }
        }
        std::size_t sig = AnimClipSig(clip);
        if (!clip.Tracks().empty() && (st.playing || std::fabs(st.t - st.lastApplied) > 1e-6f || sig != st.lastSig)) {
            ApplyClipToTransform(clip, tr, st.t, clip.loop);
            st.lastApplied = st.t; st.lastSig = sig;
            snapshot();
        }
        if (!st.haveSnap) snapshot();
        len = clip.Length();
    }

    // ---- Toolbar ----------------------------------------------------------------
    const float fh = ImGui::GetFrameHeight();
    auto glyphBtn = [&](const char* id, int kind, const char* tip, bool active, ImU32 activeCol = 0) {
        return AnimGlyphButton(id, kind, tip, active, activeCol);   // the glyphs the Animation tab's editors share
    };
    std::vector<float> allKeys = keyTimes("");
    auto addEventAt = [&](float t) {
        beginEdit();
        char nm[32]; std::snprintf(nm, sizeof(nm), "event%d", (int)clip.events.size() + 1);
        clip.AddEvent(t, nm);
        for (int i = 0; i < (int)clip.events.size(); ++i)
            if (clip.events[i].name == nm) { st.evEdit = i; std::snprintf(st.evName, sizeof(st.evName), "%s", nm); }
    };
    ImGui::BeginDisabled(playMode);
    if (glyphBtn("##arec", 0, st.record ? "Recording: changes to the object are keyed at the playhead (click to stop)"
                                        : "Record: move / rotate / scale the object and keys are added automatically",
                 st.record, IM_COL32(200, 50, 50, 255))) { st.record = !st.record; snapshot(); }
    ImGui::SameLine(0, sty.ItemSpacing.x * 1.5f);
    {
        const int tr = AnimTransport(st.playing);
        if (tr == 0) { st.t = 0.0f; st.playing = false; }
        else if (tr == 1) { float best = 0.0f; for (float k : allKeys) if (k < st.t - 1e-3f) best = k; st.t = best; st.playing = false; }
        else if (tr == 2) st.playing = !st.playing;
        else if (tr == 3) { for (float k : allKeys) if (k > st.t + 1e-3f) { st.t = k; break; } st.playing = false; }
        else if (tr == 4) { st.t = len; st.playing = false; }
    }
    ImGui::SameLine(0, sty.ItemSpacing.x * 1.5f);
    ImGui::SetNextItemWidth(fh * 2.6f);
    if (ImGui::DragFloat("##atime", &st.t, 0.01f, 0.0f, 600.0f, "%.2fs")) st.playing = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Playhead: %.3fs (frame %d at %d fps)", st.t, (int)std::lround(st.t * (st.fps ? st.fps : 30)), st.fps ? st.fps : 30);
    ImGui::SameLine();
    if (glyphBtn("##akey", 6, "Add a key for position, rotation and scale at the playhead (K)", false)) keyAll();
    ImGui::SameLine();
    if (glyphBtn("##aevt", 8, "Add an animation event at the playhead (E)\nScripts get a call named after it", false)) addEventAt(st.t);
    ImGui::SameLine();
    if (glyphBtn("##apreset", 11, "Presets: one-click bob, spin, pulse, bounce and more", false)) ImGui::OpenPopup("##apresets");
    ImGui::EndDisabled();
    ImGui::SameLine(0, sty.ItemSpacing.x * 1.5f);
    if (glyphBtn("##acurves", 9, st.curves ? "Back to key rows" : "Curves: see and drag key values as graphs", st.curves)) st.curves = !st.curves;
    ImGui::SameLine();
    if (glyphBtn("##aprevw", 7, st.preview ? "Hide the preview pane" : "Show the preview pane", st.preview)) st.preview = !st.preview;
    ImGui::SameLine();
    ImGui::BeginDisabled(playMode);
    if (glyphBtn("##amore", 10, "More: speed, snapping, interpolation, clip tools", false)) ImGui::OpenPopup("##amoremenu");
    ImGui::EndDisabled();
    ImGui::SameLine(0, sty.ItemSpacing.x * 1.5f);
    {
        char nm[64]; std::snprintf(nm, sizeof(nm), "%s", clip.name.c_str());
        ImGui::SetNextItemWidth(fh * 4.5f);
        if (ImGui::InputTextWithHint("##aclip", "Clip name", nm, sizeof(nm))) { clip.name = nm; ed.dirty = true; }
        ImGui::SameLine();
        if (ImGui::Checkbox("Loop##aloop", &clip.loop)) ed.dirty = true;
        ImGui::SameLine();
        ImGui::BeginDisabled(playMode);
        float lenEdit = len;
        ImGui::SetNextItemWidth(fh * 2.6f);
        bool lenCh = ImGui::DragFloat("##alen", &lenEdit, 0.01f, 0.05f, 600.0f, "%.2fs");
        if (ImGui::IsItemActivated()) ed.PushUndo();
        if (lenCh) { clip.SetLength(lenEdit); ed.dirty = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clip length (keys past it still extend the clip)");
        ImGui::EndDisabled();
    }

    // Presets popup: pick one, tune amount/length, apply around the current pose.
    if (ImGui::BeginPopup("##apresets")) {
        ImGui::TextDisabled("Start from a preset (keys around the current pose)");
        ImGui::Separator();
        for (int i = 0; i < (int)ClipPreset::Count; ++i) {
            if (ImGui::Selectable(ClipPresetName((ClipPreset)i), st.presetIdx == i, ImGuiSelectableFlags_DontClosePopups, ImVec2(fh * 6.0f, 0))) {
                st.presetIdx = i; st.presetAmt = ClipPresetDefaultAmount((ClipPreset)i);
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ClipPresetHint((ClipPreset)i));
            if (i % 2 == 0 && i + 1 < (int)ClipPreset::Count) ImGui::SameLine();
        }
        ClipPreset pp = (ClipPreset)st.presetIdx;
        if (st.presetAmt < 0.0f) st.presetAmt = ClipPresetDefaultAmount(pp);
        ImGui::Separator();
        ImGui::TextDisabled("%s", ClipPresetHint(pp));
        bool deg = pp == ClipPreset::Sway, frac = pp == ClipPreset::Pulse || pp == ClipPreset::PopIn;
        bool noAmt = pp == ClipPreset::Spin || pp == ClipPreset::Spin2D;
        ImGui::SetNextItemWidth(fh * 6.0f);
        ImGui::BeginDisabled(noAmt);
        ImGui::DragFloat("Amount", &st.presetAmt, deg ? 0.5f : 0.01f, 0.0f, deg ? 180.0f : 50.0f,
                         deg ? "%.0f deg" : frac ? "%.2f x" : "%.2f units");
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(fh * 6.0f);
        ImGui::DragFloat("Length", &st.presetDur, 0.01f, 0.05f, 60.0f, "%.2fs");
        if (ImGui::Button("Apply preset", ImVec2(-1, 0))) {
            ed.PushUndo();
            // Presets build on the pose at the start of the clip when there is one.
            if (!clip.Tracks().empty()) { ApplyClipToTransform(clip, tr, 0.0f, clip.loop); }
            ApplyClipPreset(clip, pp, tr->localPosition, tr->localRotation, tr->localScale, st.presetAmt, st.presetDur);
            st.t = 0.0f; st.lastApplied = -1.0f; st.viewLen = 0.0f; st.viewStart = 0.0f;
            st.playing = true; ed.dirty = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    // More menu: snapping, interpolation per group, clip tools.
    if (ImGui::BeginPopup("##amoremenu")) {
        ImGui::SetNextItemWidth(fh * 5.0f);
        if (ImGui::DragFloat("Playback speed", &an->speed, 0.01f, 0.05f, 8.0f, "x%.2f")) ed.dirty = true;
        ImGui::Separator();
        ImGui::TextDisabled("Snap keys to");
        for (int f : {24, 30, 60, 0}) {
            char lb[24]; std::snprintf(lb, sizeof(lb), f ? "%d fps" : "Off (free)", f);
            if (ImGui::MenuItem(lb, nullptr, st.fps == f)) st.fps = f;
        }
        ImGui::Separator();
        ImGui::TextDisabled("Interpolation");
        for (int g = 0; g < nG; ++g) {
            bool any = false; for (const auto& kv : clip.Tracks()) if (kv.first.rfind(kGroups[g].prefix, 0) == 0) any = true;
            if (!any) continue;
            bool smooth = clip.IsSmooth(kGroups[g].prefix);
            char lb[48]; std::snprintf(lb, sizeof(lb), "%s: %s", kGroups[g].label, smooth ? "Smooth" : "Linear");
            if (ImGui::MenuItem(lb)) { beginEdit(); clip.SetSmooth(kGroups[g].prefix, !smooth); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to switch between smooth (eased) and linear (constant speed)");
        }
        ImGui::Separator();
        ImGui::TextDisabled("Clip");
        bool hasKeys = !clip.Tracks().empty();
        if (ImGui::MenuItem("Make loop seamless", nullptr, false, hasKeys && len > 0.0f)) {
            beginEdit();
            std::vector<std::pair<std::string, float>> firsts;
            for (const auto& kv : clip.Tracks()) if (!kv.second.Empty()) firsts.push_back({kv.first, kv.second.Keys().front().value});
            for (const auto& fv : firsts) if (AnimationCurve* c = clip.Track(fv.first)) c->AddOrReplaceKey(len, fv.second, 1e-3f);
            clip.Recompute(); clip.loop = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy each track's first key to the end so the loop has no pop");
        if (ImGui::MenuItem("Reverse", nullptr, false, hasKeys)) { beginEdit(); clip.Reverse(); }
        if (ImGui::MenuItem("Twice as fast", nullptr, false, hasKeys)) { beginEdit(); clip.ScaleTime(0.5f); st.t *= 0.5f; }
        if (ImGui::MenuItem("Half speed", nullptr, false, hasKeys)) { beginEdit(); clip.ScaleTime(2.0f); st.t *= 2.0f; st.viewLen = 0.0f; }
        if (ImGui::MenuItem("Trim end to playhead", nullptr, false, hasKeys && st.t > 0.05f && st.t < len)) { beginEdit(); clip.Trim(0.0f, st.t); clip.SpanTracks(0.0f); }
        if (ImGui::MenuItem("Trim start to playhead", nullptr, false, hasKeys && st.t > 0.0f && st.t < len - 0.05f)) { beginEdit(); clip.Trim(st.t, len); clip.SpanTracks(0.0f); st.t = 0.0f; }
        ImGui::Separator();
        if (ImGui::MenuItem("Select all keys", "Ctrl+A", false, hasKeys)) selectAll();
        if (ImGui::MenuItem("Copy selected keys", "Ctrl+C", false, !st.sel.empty())) copySel();
        if (ImGui::MenuItem("Paste at playhead", "Ctrl+V", false, !g_animKeyClipboard.empty())) paste();
        if (ImGui::MenuItem("Delete selected keys", "Del", false, !st.sel.empty())) deleteSel();
        ImGui::Separator();
        if (ImGui::MenuItem("Remove all events", nullptr, false, !clip.events.empty())) { beginEdit(); clip.events.clear(); }
        if (ImGui::MenuItem("Clear all keys", nullptr, false, hasKeys)) {
            beginEdit();
            std::vector<std::string> names; for (const auto& kv : clip.Tracks()) names.push_back(kv.first);
            for (const auto& n : names) clip.RemoveTrack(n);
            st.sel.clear();
        }
        ImGui::EndPopup();
    }
    // Keyboard: Space plays/pauses, K keys everything, E adds an event, [ ] jump keys,
    // Del / Ctrl+C / Ctrl+V / Ctrl+A work on selected keys, F fits the view.
    if (!playMode && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) st.playing = !st.playing;
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) { st.t = 0.0f; st.playing = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_End, false)) { st.t = len; st.playing = false; }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_K, false)) keyAll();
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_E, false)) addEventAt(st.t);
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) { st.viewStart = 0.0f; st.viewLen = 0.0f; }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, true)) { float b = 0.0f; for (float k : allKeys) if (k < st.t - 1e-3f) b = k; st.t = b; st.playing = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket, true)) { for (float k : allKeys) if (k > st.t + 1e-3f) { st.t = k; break; } st.playing = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) deleteSel();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) copySel();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) paste();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) selectAll();
    }
    if (playMode) ImGui::TextDisabled("Play mode: the Animator plays the clip live. Stop to edit keys.");
    else if (st.record) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.42f, 1.0f));
        ImGui::TextUnformatted("Recording - move, rotate or scale the object (Scene gizmos or fields below) to key it.");
        ImGui::PopStyleColor();
    }
    ImGui::Separator();

    // ---- Rows: groups, their axes when expanded, then any custom tracks ---------
    struct Row { std::string label, prefix; ImU32 col; int group; bool sub; };
    std::vector<Row> rows;
    for (int g = 0; g < nG; ++g) {
        rows.push_back({kGroups[g].label, kGroups[g].prefix, kGroups[g].col, g, false});
        if (st.expanded[g])
            for (const auto& kv : clip.Tracks())
                if (kv.first.rfind(kGroups[g].prefix, 0) == 0)
                    rows.push_back({kv.first.substr(std::strlen(kGroups[g].prefix)), kv.first, axisCol(kv.first), g, true});
    }
    // Sub-rows come out of an unordered map: sort each group's axes x, y, z, w.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        std::size_t j = i;
        while (j < rows.size() && rows[j].sub) ++j;
        if (j > i) std::sort(rows.begin() + i, rows.begin() + j, [](const Row& a, const Row& b) {
            auto rank = [](const std::string& s) { char c = s.back(); return c == 'w' ? 3 : c == 'x' ? 0 : c == 'y' ? 1 : 2; };
            return rank(a.label) < rank(b.label); });
        i = j;
    }
    for (const auto& kv : clip.Tracks())
        if (kv.first.rfind("position.", 0) && kv.first.rfind("rotation.", 0) && kv.first.rfind("scale.", 0))
            rows.push_back({kv.first, kv.first, IM_COL32(190, 190, 200, 255), -1, false});

    // ---- Body: [preview] [properties + track names] [timeline] -------------------
    float bodyH = ImGui::GetContentRegionAvail().y;
    if (bodyH < fh * 4.0f) bodyH = fh * 4.0f;
    if (st.preview) {
        float pw = std::min(ImGui::GetContentRegionAvail().x * 0.28f, bodyH * 1.4f);
        if (pw < 120.0f) pw = 120.0f;
        ImGui::BeginChild("##aprevpane", ImVec2(pw, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
        DrawAnimPreview(ed, go, {}, {}, !st.playing && !ImGui::IsMouseDown(ImGuiMouseButton_Left),
                        ImVec2(pw, bodyH - sty.ItemSpacing.y * 2.0f));
        ImGui::EndChild();
        ImGui::SameLine();
    }
    const float rowH = fh + 2.0f;
    const float rulerH = fh;
    const float evH = fh * 0.85f;   // events lane under the ruler
    float leftW = std::max(210.0f, fh * 10.0f);
    const float rowsVisH = bodyH - rulerH - evH - 4.0f;
    const float rowsContentH = rows.size() * rowH + fh * 2.5f;
    st.scrollY = Mathf::Clamp(st.scrollY, 0.0f, std::max(0.0f, rowsContentH - rowsVisH));
    // Left column: per-row labels/fields lined up with the timeline rows.
    ImGui::BeginChild("##aleft", ImVec2(leftW, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImVec2 top = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(top.x + 8.0f, top.y + rulerH + (evH - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextDisabled("Events");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Named moments in the clip. When playback passes one, scripts on this\n"
                              "object get a call with that name (and on_anim_event), visual scripts\n"
                              "run On Anim Event. Double-click the lane or press E to add one.");
        // Rows scroll (wheel here, Shift+wheel on the timeline) when they don't fit.
        ImGui::PushClipRect(ImVec2(top.x, top.y + rulerH + evH), ImVec2(top.x + leftW, top.y + bodyH), true);
        ImGui::SetCursorScreenPos(ImVec2(top.x, top.y + rulerH + evH - st.scrollY));
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::GetIO().MouseWheel != 0.0f)
            st.scrollY -= ImGui::GetIO().MouseWheel * rowH * 2.0f;
        Vec3 pos = tr->localPosition, scl = tr->localScale;
        Vec3 eul = tr->localRotation.ToEuler();
        for (std::size_t ri = 0; ri < rows.size(); ++ri) {
            const Row& row = rows[ri];
            ImGui::PushID((int)ri);
            ImVec2 rp = ImGui::GetCursorScreenPos();
            bool focusRow = st.curves && row.group >= 0 && !row.sub && st.curveGroup == row.group;
            if (focusRow) ImGui::GetWindowDrawList()->AddRectFilled(rp, ImVec2(rp.x + leftW, rp.y + rowH), ImGui::GetColorU32(ImGuiCol_Header));
            float indent = row.sub ? 22.0f : 0.0f;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(rp.x + indent, rp.y + rowH * 0.2f), ImVec2(rp.x + indent + 3.0f, rp.y + rowH * 0.8f), row.col, 1.0f);
            ImGui::BeginDisabled(playMode);
            if (row.group >= 0 && !row.sub) {
                // Expand arrow (shows the x / y / z tracks as their own rows).
                bool any = false; for (const auto& kv : clip.Tracks()) if (kv.first.rfind(row.prefix, 0) == 0) any = true;
                ImGui::SetCursorScreenPos(ImVec2(rp.x + 6.0f, rp.y + 1.0f));
                ImGui::BeginDisabled(!any);
                if (ImGui::ArrowButton("##exp", st.expanded[row.group] ? ImGuiDir_Down : ImGuiDir_Right)) st.expanded[row.group] = !st.expanded[row.group];
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show each axis as its own row");
                ImGui::EndDisabled();
                ImGui::SameLine(0, 4.0f);
                ImGui::AlignTextToFramePadding();
                if (st.curves) {
                    if (ImGui::Selectable(row.label.c_str(), focusRow, 0, ImVec2(fh * 2.4f, 0)))
                        st.curveGroup = st.curveGroup == row.group ? -1 : row.group;
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show only %s curves (click again for all)", row.label.c_str());
                } else ImGui::TextUnformatted(row.label.c_str());
                ImGui::SameLine(fh * 4.2f);
                float fieldW = leftW - fh * 4.2f - fh - sty.ItemSpacing.x * 2.0f;
                ImGui::SetNextItemWidth(fieldW);
                bool ch = false;
                if (row.group == 0) ch = ImGui::DragFloat3("##p", &pos.x, 0.01f, 0, 0, "%.2f");
                if (row.group == 1) ch = ImGui::DragFloat3("##r", &eul.x, 0.5f, 0, 0, "%.0f");
                if (row.group == 2) ch = ImGui::DragFloat3("##s", &scl.x, 0.01f, 0, 0, "%.2f");
                if (ImGui::IsItemActivated()) ed.PushUndo();
                if (ch) {
                    if (row.group == 0) tr->localPosition = pos;
                    if (row.group == 1) tr->localRotation = Quat::Euler(eul);
                    if (row.group == 2) tr->localScale = scl;
                    ed.dirty = true;
                }
                ImGui::SameLine();
                if (glyphBtn("##gk", 6, "Key this property at the playhead", false)) { beginEdit(); keyGroup(row.group); }
            } else {
                // An axis (or custom) track: its name and value at the playhead.
                ImGui::SetCursorScreenPos(ImVec2(rp.x + indent + 10.0f, rp.y + 1.0f));
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(row.label.c_str());
                bool f; float v = clip.Evaluate(row.prefix, st.t, f);
                ImGui::SameLine(fh * 4.2f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%.3f", v);
                ImGui::SameLine(leftW - fh - sty.ItemSpacing.x);
                if (glyphBtn("##tk", 6, "Key this track at the playhead (current value)", false)) {
                    beginEdit();
                    float cur = v;
                    const std::string& n = row.prefix;
                    if (n == "position.x") cur = tr->localPosition.x; else if (n == "position.y") cur = tr->localPosition.y;
                    else if (n == "position.z") cur = tr->localPosition.z; else if (n == "scale.x") cur = tr->localScale.x;
                    else if (n == "scale.y") cur = tr->localScale.y; else if (n == "scale.z") cur = tr->localScale.z;
                    clip.AddKey(n, st.t, cur);
                }
            }
            ImGui::EndDisabled();
            ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + rowH));
            ImGui::PopID();
        }
        ImGui::Spacing();
        if (clip.Tracks().empty())
            ImGui::TextWrapped("No keys yet. Pick a Preset (star), turn on Record and move the object, or press the diamond to key it.");
        else if (!st.sel.empty())
            ImGui::TextDisabled("%d selected  -  Del, Ctrl+C / Ctrl+V", (int)expandSel().size());
        ImGui::PopClipRect();
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // Timeline: ruler, events lane, then key rows or curves, and the playhead.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##atl", ImVec2(0, bodyH), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y;
        if (W < 40.0f) W = 40.0f;
        if (st.viewLen <= 0.0f) { st.viewLen = std::max(2.0f, len * 1.15f); st.viewStart = 0.0f; }
        if (len * 1.05f > st.viewStart + st.viewLen && !st.playing && st.viewStart <= 0.0f) st.viewLen = len * 1.15f;
        const float pad = 10.0f;
        auto tToX = [&](float t) { return o.x + pad + ((t - st.viewStart) / st.viewLen) * (W - pad * 2.0f); };
        auto xToT = [&](float x) { return std::max(0.0f, st.viewStart + (x - o.x - pad) / (W - pad * 2.0f) * st.viewLen); };
        // Snap to frames (hold Alt for free time).
        auto snapT = [&](float t) { return (ImGui::GetIO().KeyAlt || st.fps <= 0) ? t : std::round(t * st.fps) / (float)st.fps; };
        const float rowsTop = o.y + rulerH + evH;
        dl->PushClipRect(o, ImVec2(o.x + W, o.y + H), true);

        // Ruler (the one the Character editor draws), the stretch past the clip's end shaded.
        float pxPerSec = (W - pad * 2.0f) / st.viewLen;
        AnimDrawRuler(dl, o, W, rulerH, o.y + H, AnimTimeView{st.viewStart, st.viewLen}, pad, len, st.fps);
        ImGui::SetCursorScreenPos(o);
        ImGui::InvisibleButton("##aruler", ImVec2(W, rulerH));
        if (!playMode && ImGui::IsItemActive()) { st.t = snapT(xToT(ImGui::GetIO().MousePos.x)); st.playing = false; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click or drag to scrub (snaps to frames; hold Alt for free)\nWheel zooms, Shift+wheel scrolls rows, middle-drag pans, F fits");

        // Events lane
        dl->AddRectFilled(ImVec2(o.x, o.y + rulerH), ImVec2(o.x + W, rowsTop), ImGui::GetColorU32(ImGuiCol_FrameBg, 0.45f));
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + rulerH));
        ImGui::InvisibleButton("##aevlane", ImVec2(W, evH));
        if (!playMode && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            addEventAt(snapT(xToT(ImGui::GetIO().MousePos.x)));
        int evMenu = -1;
        for (int ei = 0; ei < (int)clip.events.size(); ++ei) {
            float et = (st.evDrag == ei) ? st.evDragT : clip.events[ei].time;
            float x = tToX(et), y0 = o.y + rulerH + 2.0f, y1 = rowsTop - 2.0f;
            ImGui::SetCursorScreenPos(ImVec2(x - 5.0f, y0));
            ImGui::PushID(5000 + ei);
            ImGui::InvisibleButton("##ev", ImVec2(10.0f, y1 - y0));
            bool hov = ImGui::IsItemHovered();
            if (!playMode && ImGui::IsItemActivated()) { st.evDrag = ei; st.evDragT = clip.events[ei].time; }
            if (!playMode && ImGui::IsItemActive() && st.evDrag == ei) st.evDragT = snapT(xToT(ImGui::GetIO().MousePos.x));
            if (ImGui::IsItemDeactivated() && st.evDrag == ei) {
                if (std::fabs(st.evDragT - clip.events[ei].time) > 1e-4f) {
                    beginEdit();
                    AnimationClip::Event e = clip.events[ei]; clip.events.erase(clip.events.begin() + ei);
                    clip.AddEvent(st.evDragT, e.name);
                } else { st.t = clip.events[ei].time; st.playing = false; }
                st.evDrag = -1;
            }
            if (!playMode && hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                st.evEdit = ei; std::snprintf(st.evName, sizeof(st.evName), "%s", clip.events[ei].name.c_str());
            }
            if (!playMode && ImGui::IsItemClicked(ImGuiMouseButton_Right)) evMenu = ei;
            if (hov && st.evDrag < 0) ImGui::SetTooltip("Event \"%s\" at %.2fs\nDrag to move, double-click to rename, right-click for options",
                                                        clip.events[ei].name.c_str(), clip.events[ei].time);
            ImGui::PopID();
            ImU32 ec = hov || st.evDrag == ei ? IM_COL32(255, 255, 255, 255) : IM_COL32(240, 200, 90, 255);
            dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), ec, 1.5f);
            dl->AddTriangleFilled(ImVec2(x, y0), ImVec2(x + 8.0f, y0 + 4.0f), ImVec2(x, y0 + 8.0f), ec);
            dl->AddText(ImVec2(x + 10.0f, y0 + (y1 - y0 - ImGui::GetTextLineHeight()) * 0.5f + 1.0f),
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), clip.events[ei].name.c_str());
        }
        if (evMenu >= 0) { st.evEdit = -1; st.menuTime = (float)evMenu; ImGui::OpenPopup("##aevmenu"); }
        if (ImGui::BeginPopup("##aevmenu")) {
            int ei = (int)st.menuTime;
            if (ei >= 0 && ei < (int)clip.events.size()) {
                ImGui::TextDisabled("Event \"%s\"  %.2fs", clip.events[ei].name.c_str(), clip.events[ei].time);
                if (ImGui::MenuItem("Rename...")) { st.evEdit = ei; std::snprintf(st.evName, sizeof(st.evName), "%s", clip.events[ei].name.c_str()); }
                if (ImGui::MenuItem("Move to playhead")) {
                    beginEdit(); std::string n = clip.events[ei].name;
                    clip.events.erase(clip.events.begin() + ei); clip.AddEvent(st.t, n);
                }
                if (ImGui::MenuItem("Delete")) { beginEdit(); clip.events.erase(clip.events.begin() + ei); }
            }
            ImGui::EndPopup();
        }
        if (st.evEdit >= 0) { ImGui::OpenPopup("##aevname"); }
        if (ImGui::BeginPopup("##aevname")) {
            if (st.evEdit < 0 || st.evEdit >= (int)clip.events.size()) { st.evEdit = -1; ImGui::CloseCurrentPopup(); }
            else {
                ImGui::TextDisabled("Event name (scripts get a call with this name)");
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(fh * 8.0f);
                bool enter = ImGui::InputText("##evn", st.evName, sizeof(st.evName), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsNoBlank);
                ImGui::SameLine();
                if ((ImGui::Button("OK") || enter) && st.evName[0]) {
                    if (clip.events[st.evEdit].name != st.evName) { beginEdit(); clip.events[st.evEdit].name = st.evName; }
                    st.evEdit = -1; ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        } else if (st.evEdit >= 0 && !ImGui::IsPopupOpen("##aevname")) st.evEdit = -1;

        if (!st.curves) {
            // ---- Key rows ----
            ImGui::PushClipRect(ImVec2(o.x, rowsTop), ImVec2(o.x + W, o.y + H), true);
            for (std::size_t ri = 0; ri < rows.size(); ++ri) {
                const Row& row = rows[ri];
                float y0 = rowsTop + ri * rowH - st.scrollY;
                if (ri % 2 == 0) dl->AddRectFilled(ImVec2(o.x, y0), ImVec2(o.x + W, y0 + rowH), ImGui::GetColorU32(ImGuiCol_TableRowBgAlt));
                ImGui::SetCursorScreenPos(ImVec2(o.x, y0));
                ImGui::PushID(100 + (int)ri);
                ImGui::InvisibleButton("##row", ImVec2(W, rowH));
                bool rowHover = ImGui::IsItemHovered();
                // Press: scrub (and drop the selection); drag: box-select keys.
                if (!playMode && ImGui::IsItemActivated()) {
                    st.t = snapT(xToT(ImGui::GetIO().MousePos.x)); st.playing = false;
                    if (!ImGui::GetIO().KeyShift) st.sel.clear();
                    st.boxFrom = ImGui::GetIO().MousePos; st.boxing = false;
                }
                if (!playMode && ImGui::IsItemActive() && !st.dragKeys) {
                    ImVec2 mp = ImGui::GetIO().MousePos;
                    if (std::fabs(mp.x - st.boxFrom.x) + std::fabs(mp.y - st.boxFrom.y) > 5.0f) st.boxing = true;
                }
                if (ImGui::IsItemDeactivated() && st.boxing) {
                    ImVec2 a = st.boxFrom, b = ImGui::GetIO().MousePos;
                    float t0 = xToT(std::min(a.x, b.x)), t1 = xToT(std::max(a.x, b.x));
                    float yA = std::min(a.y, b.y), yB = std::max(a.y, b.y);
                    for (std::size_t rj = 0; rj < rows.size(); ++rj) {
                        float ry = rowsTop + rj * rowH - st.scrollY + rowH * 0.5f;
                        if (ry < yA - rowH * 0.3f || ry > yB + rowH * 0.3f) continue;
                        for (float kt : keyTimes(rows[rj].prefix))
                            if (kt >= t0 && kt <= t1 && !isSel(rows[rj].prefix, kt)) st.sel.push_back({rows[rj].prefix, kt});
                    }
                    st.boxing = false;
                }
                // Double-click: key this row at that time.
                if (!playMode && rowHover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && row.group >= 0) {
                    st.t = snapT(xToT(ImGui::GetIO().MousePos.x));
                    ApplyClipToTransform(clip, tr, st.t, clip.loop); st.lastApplied = st.t;
                    beginEdit();
                    if (!row.sub) keyGroup(row.group);
                    else { bool f; float v = clip.Evaluate(row.prefix, st.t, f); clip.AddKey(row.prefix, st.t, v); }
                }
                ImGui::PopID();
                std::vector<float> keys = keyTimes(row.prefix);
                float cy = y0 + rowH * 0.5f, r = rowH * (row.sub ? 0.22f : 0.28f);
                for (std::size_t ki = 0; ki < keys.size(); ++ki) {
                    float kt = keys[ki];
                    bool selected = isSel(row.prefix, kt);
                    float x = tToX(kt + (st.dragKeys && selected ? st.dragDelta : 0.0f));
                    ImGui::SetCursorScreenPos(ImVec2(x - r - 2.0f, cy - r - 2.0f));
                    ImGui::PushID((int)(ri * 10000 + ki));
                    ImGui::InvisibleButton("##key", ImVec2(r * 2.0f + 4.0f, r * 2.0f + 4.0f));
                    bool hov = ImGui::IsItemHovered();
                    bool atHead = std::fabs(kt - st.t) < 1e-3f;
                    if (!playMode && ImGui::IsItemActivated()) {
                        if (ImGui::GetIO().KeyShift) {
                            if (selected) st.sel.erase(std::remove_if(st.sel.begin(), st.sel.end(), [&](const std::pair<std::string, float>& s) {
                                                           return s.first == row.prefix && std::fabs(s.second - kt) < 1e-3f; }), st.sel.end());
                            else st.sel.push_back({row.prefix, kt});
                        } else if (!selected) { st.sel.clear(); st.sel.push_back({row.prefix, kt}); }
                        st.dragKeys = true; st.dragFrom = kt; st.dragDelta = 0.0f;
                        st.t = kt; st.playing = false;
                    }
                    if (!playMode && ImGui::IsItemActive() && st.dragKeys) {
                        st.dragDelta = snapT(xToT(ImGui::GetIO().MousePos.x)) - st.dragFrom;
                        float minT = 1e30f; for (const auto& s : st.sel) minT = std::min(minT, s.second);
                        if (minT + st.dragDelta < 0.0f) st.dragDelta = -minT;
                        if (std::fabs(st.dragDelta) > 1e-4f) ImGui::SetTooltip("%+.2fs  ->  %.2fs", st.dragDelta, st.dragFrom + st.dragDelta);
                    }
                    if (ImGui::IsItemDeactivated() && st.dragKeys) {
                        if (std::fabs(st.dragDelta) > 1e-4f) {
                            beginEdit();
                            auto ks = expandSel();
                            removeReal(ks);
                            for (const auto& k : ks) clip.AddKey(k.track, k.time + st.dragDelta, k.value);
                            for (auto& s : st.sel) s.second += st.dragDelta;
                            st.t = st.dragFrom + st.dragDelta;
                        } else if (!ImGui::GetIO().KeyShift) { st.sel.clear(); st.sel.push_back({row.prefix, kt}); }
                        st.dragKeys = false; st.dragDelta = 0.0f;
                    }
                    if (!playMode && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                        if (!selected) { st.sel.clear(); st.sel.push_back({row.prefix, kt}); }
                        st.menuPrefix = row.prefix; st.menuTime = kt; ImGui::OpenPopup("##akeymenu");
                    }
                    if (hov && !st.dragKeys) ImGui::SetTooltip("%s key at %.2fs\nClick select, Shift+click add, drag to move\nRight-click for options",
                                                               row.label.c_str(), kt);
                    ImGui::PopID();
                    AnimDrawDiamond(dl, ImVec2(x, cy), r, row.col, true, hov || selected, selected, atHead);
                }
            }
            if (st.boxing && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                ImVec2 a = st.boxFrom, b = ImGui::GetIO().MousePos;
                ImVec2 mn(std::min(a.x, b.x), std::min(a.y, b.y)), mx(std::max(a.x, b.x), std::max(a.y, b.y));
                dl->AddRectFilled(mn, mx, IM_COL32(120, 160, 255, 40));
                dl->AddRect(mn, mx, IM_COL32(120, 160, 255, 200));
            }
            ImGui::PopClipRect();
            // Scroll hint: a thin bar on the right when rows overflow.
            if (rowsContentH > rowsVisH) {
                float frac = rowsVisH / rowsContentH, off = st.scrollY / rowsContentH;
                float bx = o.x + W - 4.0f, by0 = rowsTop + off * rowsVisH, by1 = by0 + frac * rowsVisH;
                dl->AddRectFilled(ImVec2(bx, by0), ImVec2(bx + 3.0f, by1), ImGui::GetColorU32(ImGuiCol_ScrollbarGrab), 2.0f);
            }
            // Key context menu (opened from a key's right-click).
            if (ImGui::BeginPopup("##akeymenu")) {
                int n = (int)expandSel().size();
                ImGui::TextDisabled("%d key value(s) at %.2fs", n, st.menuTime);
                if (ImGui::MenuItem("Delete", "Del")) deleteSel();
                if (ImGui::MenuItem("Copy", "Ctrl+C")) copySel();
                if (ImGui::MenuItem("Paste at playhead", "Ctrl+V", false, !g_animKeyClipboard.empty())) paste();
                if (ImGui::MenuItem("Move to playhead")) {
                    beginEdit();
                    float minT = 1e30f; for (const auto& s : st.sel) minT = std::min(minT, s.second);
                    float dlt = st.t - minT;
                    auto ks = expandSel(); removeReal(ks);
                    for (const auto& k : ks) clip.AddKey(k.track, k.time + dlt, k.value);
                    for (auto& s : st.sel) s.second += dlt;
                }
                if (ImGui::MenuItem("Re-key from current pose")) {
                    beginEdit();
                    float keep = st.t; st.t = st.menuTime;
                    for (int g = 0; g < nG; ++g)
                        if (st.menuPrefix.compare(0, std::strlen(kGroups[g].prefix), kGroups[g].prefix) == 0 ||
                            std::string(kGroups[g].prefix).compare(0, st.menuPrefix.size(), st.menuPrefix) == 0) keyGroup(g);
                    st.t = keep;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Select all keys", "Ctrl+A")) selectAll();
                ImGui::EndPopup();
            }
        } else {
            // ---- Curves: each visible track drawn as a graph; drag keys in time and value ----
            float cTop = rowsTop + 4.0f, cBot = o.y + H - 6.0f;
            if (cBot - cTop < 30.0f) cBot = cTop + 30.0f;
            std::vector<std::string> vis;
            for (const auto& kv : clip.Tracks()) {
                if (st.curveGroup >= 0 && kv.first.rfind(kGroups[st.curveGroup].prefix, 0) != 0) continue;
                vis.push_back(kv.first);
            }
            std::sort(vis.begin(), vis.end());
            float vmin = 1e30f, vmax = -1e30f;
            for (const auto& n : vis) {
                const AnimationCurve* c = clip.Track(n);
                for (const auto& k : c->Keys()) { vmin = std::min(vmin, k.value); vmax = std::max(vmax, k.value); }
                for (int i = 0; i <= 32; ++i) { bool f; float v = clip.Evaluate(n, len * i / 32.0f, f); vmin = std::min(vmin, v); vmax = std::max(vmax, v); }
            }
            if (vis.empty()) { vmin = -1.0f; vmax = 1.0f; }
            if (vmax - vmin < 1e-3f) { vmin -= 1.0f; vmax += 1.0f; }
            float padV = (vmax - vmin) * 0.12f; vmin -= padV; vmax += padV;
            // Freeze the range while dragging so the graph doesn't rescale under the cursor.
            static float s_cvMin = 0.0f, s_cvMax = 1.0f;
            if (st.cvDrag) { vmin = s_cvMin; vmax = s_cvMax; } else { s_cvMin = vmin; s_cvMax = vmax; }
            auto vToY = [&](float v) { return cBot - (v - vmin) / (vmax - vmin) * (cBot - cTop); };
            auto yToV = [&](float y) { return vmin + (cBot - y) / (cBot - cTop) * (vmax - vmin); };
            // Zero line + value labels.
            if (vmin < 0.0f && vmax > 0.0f) dl->AddLine(ImVec2(o.x, vToY(0.0f)), ImVec2(o.x + W, vToY(0.0f)), ImGui::GetColorU32(ImGuiCol_Separator, 0.8f));
            char vb[24];
            std::snprintf(vb, sizeof(vb), "%.2f", vmax - padV); dl->AddText(ImVec2(o.x + 4.0f, vToY(vmax - padV) - ImGui::GetTextLineHeight()), ImGui::GetColorU32(ImGuiCol_TextDisabled), vb);
            std::snprintf(vb, sizeof(vb), "%.2f", vmin + padV); dl->AddText(ImVec2(o.x + 4.0f, vToY(vmin + padV)), ImGui::GetColorU32(ImGuiCol_TextDisabled), vb);
            ImGui::SetCursorScreenPos(ImVec2(o.x, cTop));
            ImGui::InvisibleButton("##cvbg", ImVec2(W, cBot - cTop));
            if (!playMode && ImGui::IsItemActive() && !st.cvDrag) { st.t = snapT(xToT(ImGui::GetIO().MousePos.x)); st.playing = false; }
            float t0v = st.viewStart, t1v = st.viewStart + st.viewLen;
            int li = 0;
            for (const auto& n : vis) {
                ImU32 col = axisCol(n);
                std::vector<ImVec2> pts;
                float tEnd = std::min(t1v, std::max(len, 0.0f));
                int steps = std::max(8, (int)((tToX(tEnd) - tToX(t0v)) / 3.0f));
                for (int i = 0; i <= steps; ++i) {
                    float t = t0v + (tEnd - t0v) * i / steps;
                    bool f; pts.push_back(ImVec2(tToX(t), vToY(clip.Evaluate(n, t, f))));
                }
                if (pts.size() >= 2) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.8f);
                // Legend
                dl->AddText(ImVec2(o.x + W - 90.0f, cTop + li * ImGui::GetTextLineHeight()), col, n.c_str());
                ++li;
                const AnimationCurve* c = clip.Track(n);
                std::vector<Keyframe> ks = c->Keys();
                for (std::size_t ki = 0; ki < ks.size(); ++ki) {
                    bool dragging = st.cvDrag && st.cvTrack == n && std::fabs(st.cvTime - ks[ki].time) < 1e-4f;
                    ImVec2 p(tToX(ks[ki].time), vToY(ks[ki].value));
                    ImGui::SetCursorScreenPos(ImVec2(p.x - 6.0f, p.y - 6.0f));
                    ImGui::PushID((n + std::to_string(ki)).c_str());
                    ImGui::InvisibleButton("##cvk", ImVec2(12.0f, 12.0f));
                    bool hov = ImGui::IsItemHovered();
                    if (!playMode && ImGui::IsItemActivated()) {
                        beginEdit(); st.cvDrag = true; st.cvTrack = n; st.cvTime = ks[ki].time;
                        st.t = ks[ki].time; st.playing = false;
                    }
                    if (!playMode && ImGui::IsItemActive() && dragging) {
                        ImVec2 mp = ImGui::GetIO().MousePos;
                        float nt = snapT(xToT(mp.x));
                        float nv = yToV(mp.y);
                        if (ImGui::GetIO().KeyShift) nt = st.cvTime;   // Shift: value only
                        if (AnimationCurve* wc = clip.Track(n)) {
                            for (std::size_t j = 0; j < wc->Keys().size(); ++j)
                                if (std::fabs(wc->Keys()[j].time - st.cvTime) < 1e-4f) { wc->RemoveKey(j); break; }
                            wc->AddOrReplaceKey(nt, nv, 1e-4f);
                            clip.Recompute();
                        }
                        st.cvTime = nt; st.t = nt;
                        ImGui::SetTooltip("%s  %.2fs = %.3f\n(Shift: value only)", n.c_str(), nt, nv);
                    }
                    if (ImGui::IsItemDeactivated() && dragging) st.cvDrag = false;
                    if (!playMode && ImGui::IsItemClicked(ImGuiMouseButton_Right)) { st.menuPrefix = n; st.menuTime = ks[ki].time; ImGui::OpenPopup("##acvmenu"); }
                    if (hov && !st.cvDrag) ImGui::SetTooltip("%s  %.2fs = %.3f\nDrag to move, right-click to delete", n.c_str(), ks[ki].time, ks[ki].value);
                    ImGui::PopID();
                    dl->AddCircleFilled(p, hov || dragging ? 5.0f : 4.0f, hov || dragging ? IM_COL32(255, 255, 255, 255) : col);
                    dl->AddCircle(p, hov || dragging ? 5.0f : 4.0f, IM_COL32(0, 0, 0, 160));
                }
            }
            if (ImGui::BeginPopup("##acvmenu")) {
                ImGui::TextDisabled("%s  %.2fs", st.menuPrefix.c_str(), st.menuTime);
                if (ImGui::MenuItem("Delete key")) {
                    beginEdit();
                    if (AnimationCurve* c = clip.Track(st.menuPrefix))
                        for (std::size_t j = 0; j < c->Keys().size(); ++j)
                            if (std::fabs(c->Keys()[j].time - st.menuTime) < 1e-3f) { c->RemoveKey(j); break; }
                    if (AnimationCurve* c = clip.Track(st.menuPrefix)) if (c->Empty()) clip.RemoveTrack(st.menuPrefix);
                    clip.Recompute();
                }
                bool sm = clip.IsSmooth(st.menuPrefix);
                if (ImGui::MenuItem(sm ? "Make track linear" : "Make track smooth")) { beginEdit(); clip.SetSmooth(st.menuPrefix, !sm); }
                ImGui::EndPopup();
            }
            if (vis.empty()) {
                const char* hint = "No curves yet - add keys first";
                ImVec2 ts = ImGui::CalcTextSize(hint);
                dl->AddText(ImVec2(o.x + (W - ts.x) * 0.5f, (cTop + cBot) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
            }
        }
        // Playhead
        AnimDrawPlayhead(dl, tToX(st.t), o.y, o.y + H, st.record);
        // Wheel zooms around the cursor; middle-drag pans.
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            ImGuiIO& io = ImGui::GetIO();
            if (io.MouseWheel != 0.0f && io.KeyShift && !st.curves) st.scrollY -= io.MouseWheel * rowH * 2.0f;
            else if (io.MouseWheel != 0.0f) {
                float at = xToT(io.MousePos.x);
                float nl = Mathf::Clamp(st.viewLen * (io.MouseWheel > 0 ? 0.85f : 1.18f), 0.25f, 600.0f);
                st.viewStart = std::max(0.0f, at - (at - st.viewStart) * (nl / st.viewLen));
                st.viewLen = nl;
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))
                st.viewStart = std::max(0.0f, st.viewStart - io.MouseDelta.x / pxPerSec);
        }
        // Hint along the bottom when empty.
        if (clip.Tracks().empty() && !st.curves) {
            const char* hint = "Star = presets  -  double-click a row to key it  -  drag to box-select  -  wheel to zoom";
            ImVec2 ts = ImGui::CalcTextSize(hint);
            dl->AddText(ImVec2(o.x + std::max(4.0f, (W - ts.x) * 0.5f), rowsTop + rowH * (float)rows.size() + 10.0f - st.scrollY), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
        }
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + H - 1.0f));
        ImGui::Dummy(ImVec2(1, 1));
    }
    ImGui::EndChild();
}

} // namespace oked
