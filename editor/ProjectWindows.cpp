// Project windows (ProjectWindows.hpp): Services (Steam, Multiplayer), the data asset editor, the Save Manager,
// the Material editor and Stats. Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 7):
// only the includes and the namespace lines differ. The Look and Scene settings windows of the same section stay
// in main.cpp for now (open pull requests edit them).
#include "EditorCommon.hpp"
#include "ProjectWindows.hpp"
#include "MainShared.hpp"
#include "ConsolePanel.hpp"        // ConsoleLog
#include "OkayPanels.hpp"          // DrawStatsOkayUI, DrawSaveManagerOkayUI, DrawDataAssetOkayUI, DrawMaterialOkayUI
#include "EditorWidgets.hpp"       // UiPx

namespace oked {

// The online services that ship inside the engine: Steam and Multiplayer.
void DrawServices(EditorState& ed) {
    if (!ImGui::Begin("Services", &g_showServices)) { ImGui::End(); return; }

    // Small drawn status dot + tinted text, used for live/simulated/offline states.
    auto statusLine = [](const char* text, ImVec4 col) {
        ImVec2 dp = ImGui::GetCursorScreenPos();
        float dr = ImGui::GetFontSize() * 0.26f;
        ImGui::GetWindowDrawList()->AddCircleFilled(
            ImVec2(dp.x + dr, dp.y + ImGui::GetTextLineHeight() * 0.55f), dr,
            ImGui::GetColorU32(col));
        ImGui::Dummy(ImVec2(dr * 2.0f + 5.0f, 0));
        ImGui::SameLine(0, 0);
        ImGui::TextColored(col, "%s", text);
    };
    const ImVec4 kLive(0.45f, 0.85f, 0.52f, 1.0f), kSim(0.70f, 0.72f, 0.78f, 1.0f),
                 kCli(0.55f, 0.72f, 0.98f, 1.0f);

    // ---- Steam ----
    if (ImGui::CollapsingHeader("Steam", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (auto* s = ed.steam()) {
            char bk[96];
            std::snprintf(bk, sizeof(bk), "%s %s", s->BackendName(),
                          s->IsAvailable() ? "(live)" : "(simulation)");
            ImGui::TextDisabled("Backend:");
            ImGui::SameLine();
            statusLine(bk, s->IsAvailable() ? kLive : kSim);
            ImGui::Text("User: %s    Friends: %d", s->UserName().c_str(), s->FriendCount());

            SectionHeader("Achievements");
            static char ach[64] = "MY_ACHIEVEMENT";
            ImGui::SetNextItemWidth(UiPx(180));
            ImGui::InputText("##ach", ach, sizeof(ach));
            ImGui::SameLine();
            if (ImGui::Button("Unlock")) { s->UnlockAchievement(ach); s->StoreStats(); }
            ImGui::SameLine();
            if (ImGui::Button("Clear")) s->ClearAchievement(ach);
            const char* known[] = {"FIRST_OBJECT", "FIRST_SAVE", "HIT_PLAY"};
            for (const char* a : known) {
                bool unlocked = s->IsAchievementUnlocked(a);
                ImGui::Bullet(); ImGui::SameLine();
                ImGui::TextUnformatted(a); ImGui::SameLine();
                ImGui::TextColored(unlocked ? kLive : kSim, unlocked ? "unlocked" : "locked");
            }

            SectionHeader("Stats");
            static char stat[64] = "kills";
            ImGui::SetNextItemWidth(UiPx(140));
            ImGui::InputText("##stat", stat, sizeof(stat));
            ImGui::SameLine();
            if (ImGui::Button("+1")) { s->IncrementStat(stat, 1.0f); s->StoreStats(); }
            ImGui::SameLine();
            ImGui::Text("= %.0f", s->GetStat(stat));

            SectionHeader("Leaderboard");
            static char board[64] = "high_score";
            static int  lbScore = 100;
            ImGui::SetNextItemWidth(UiPx(140));
            ImGui::InputText("##board", board, sizeof(board));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::InputInt("##lbscore", &lbScore);
            ImGui::SameLine();
            if (ImGui::Button("Submit##lb")) s->UploadLeaderboardScore(board, lbScore);
            for (const auto& e : s->DownloadLeaderboardTop(board, 5))
                ImGui::BulletText("#%d  %s  %d", e.rank, e.name.c_str(), e.score);

            SectionHeader("Steam Cloud");
            static char cloudFile[64] = "save.dat";
            static char cloudData[128] = "level=3";
            ImGui::SetNextItemWidth(UiPx(120));
            ImGui::InputText("File##cf", cloudFile, sizeof(cloudFile));
            ImGui::SetNextItemWidth(UiPx(200));
            ImGui::InputText("Data##cd", cloudData, sizeof(cloudData));
            if (ImGui::Button("Write##cloud")) s->CloudWrite(cloudFile, cloudData);
            ImGui::SameLine();
            if (ImGui::Button("Read##cloud")) {
                std::string d = s->CloudRead(cloudFile);
                std::strncpy(cloudData, d.c_str(), sizeof(cloudData) - 1);
                cloudData[sizeof(cloudData) - 1] = '\0';
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete##cloud")) s->CloudDelete(cloudFile);
            ImGui::SameLine();
            ImGui::TextDisabled(s->CloudHasFile(cloudFile) ? "(exists)" : "(none)");

            if (ImGui::Button("Open Overlay")) s->ActivateOverlay("friends");
        } else ImGui::TextDisabled("unavailable");
    }

    // ---- PlayFab (cloud login / leaderboards / saves) ----
    if (ImGui::CollapsingHeader("PlayFab")) {
        okay::PlayFab& pf = okay::PlayFab::Get();
        ImGui::TextDisabled("Azure PlayFab over its REST API. Games use the playfab_* actions;\n"
                            "this panel is for trying your Title ID before wiring them up.");
        static char pfTitle[32] = "";
        static char pfCustom[64] = "editor-test-user";
        ImGui::SetNextItemWidth(UiPx(120));
        ImGui::InputTextWithHint("Title ID##pf", "AB12CD", pfTitle, sizeof(pfTitle));
        ImGui::SetNextItemWidth(UiPx(220));
        ImGui::InputText("Custom ID##pf", pfCustom, sizeof(pfCustom));
        if (ImGui::Button("Login##pf")) {
            pf.Configure(pfTitle);
            if (pf.LoginWithCustomID(pfCustom)) ConsoleLog("PlayFab: logged in as " + pf.PlayFabId());
            else ConsoleLog(pf.LastError(), 2);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blocking network call (a moment's freeze is normal).");
        ImGui::SameLine();
        if (pf.IsLoggedIn()) statusLine(("logged in: " + pf.PlayFabId()).c_str(), kLive);
        else statusLine("not logged in", kSim);
        if (pf.IsLoggedIn()) {
            static char pfStat[48] = "highscore";
            static int  pfVal = 100;
            ImGui::SetNextItemWidth(UiPx(140));
            ImGui::InputText("##pfstat", pfStat, sizeof(pfStat));
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(90));
            ImGui::InputInt("##pfval", &pfVal, 0);
            ImGui::SameLine();
            if (ImGui::Button("Set Stat##pf")) {
                if (pf.SetStat(pfStat, pfVal)) ConsoleLog("PlayFab: stat published");
                else ConsoleLog(pf.LastError(), 2);
            }
            ImGui::SameLine();
            if (ImGui::Button("Top 10##pf")) {
                std::vector<okay::PlayFab::Entry> rows;
                if (pf.GetLeaderboard(pfStat, 10, rows)) {
                    ConsoleLog("PlayFab leaderboard '" + std::string(pfStat) + "': " +
                               std::to_string(rows.size()) + " entries");
                    for (const auto& e : rows)
                        ConsoleLog("  #" + std::to_string(e.position + 1) + "  " + e.name +
                                   "  " + std::to_string(e.value));
                } else ConsoleLog(pf.LastError(), 2);
            }
        }
    }

    // ---- Multiplayer ----
    if (ImGui::CollapsingHeader("Multiplayer", ImGuiTreeNodeFlags_DefaultOpen)) {
        static int port = 45000;
        static char host[64] = "127.0.0.1";
        static char pname[48] = "Player";
        static char srvName[64] = "My Server";
        static char srvPass[48] = "";
        static int  maxP = 8;
        static float tick = 20.0f;
        // Apply the host settings to the live NetworkManager (used on Host).
        auto applyHostSettings = [&]() {
            if (auto* n = ed.net()) {
                n->SetLocalName(pname);
                n->serverName = srvName; n->password = srvPass;
                n->maxPlayers = maxP; n->snapshotRate = tick;
            }
        };
        ImGui::SetNextItemWidth(UiPx(110));
        ImGui::InputInt("Port", &port);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(UiPx(120));
        ImGui::InputText("Name", pname, sizeof(pname));

        SectionHeader("Host a game");
        ImGui::SetNextItemWidth(UiPx(160)); ImGui::InputText("Server##srv", srvName, sizeof(srvName));
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(120));
        ImGui::InputText("Password##srv", srvPass, sizeof(srvPass), ImGuiInputTextFlags_Password);
        ImGui::SetNextItemWidth(UiPx(120)); ImGui::SliderInt("Max##srv", &maxP, 1, 64);
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(140)); ImGui::SliderFloat("Tick##srv", &tick, 5.0f, 60.0f, "%.0f/s");
        if (ImGui::Button("Host Game", ImVec2(-1, 0))) { ed.StartHost((std::uint16_t)port); applyHostSettings(); }

        SectionHeader("Join a game");
        ImGui::SetNextItemWidth(UiPx(180));
        ImGui::InputText("Address##host", host, sizeof(host));
        ImGui::SameLine();
        if (ImGui::Button("Join")) { ed.StartJoin(host, (std::uint16_t)port); if (ed.net()) { ed.net()->SetLocalName(pname); ed.net()->password = srvPass; } }
        ImGui::SameLine();
        if (ImGui::Button("Disconnect")) ed.StopNetwork();
        if (auto* n = ed.net()) {
            const char* mode = n->IsServer() ? "Server" : n->IsClient() ? "Client" : "Offline";
            ImGui::TextDisabled("Mode:");
            ImGui::SameLine();
            statusLine(mode, n->IsServer() ? kLive : n->IsClient() ? kCli : kSim);
            ImGui::SameLine();
            ImGui::Text("   Peers: %d   LocalId: %u", (int)n->PeerCount(), n->LocalId());
            if (n->IsClient()) ImGui::SameLine(), ImGui::Text("  Ping: %.0f ms", n->RttMs());
            // Chat: broadcast a line to every peer; show what arrives.
            static char chat[128] = "";
            static std::vector<std::string> log;
            n->SetMessageHandler([&](const NetworkManager::NetMessage& m) {
                if (m.channel == "chat")
                    log.push_back("#" + std::to_string(m.from) + ": " + m.data);
            });
            ImGui::SetNextItemWidth(UiPx(220));
            ImGui::InputText("##chat", chat, sizeof(chat));
            ImGui::SameLine();
            if (ImGui::Button("Send") && chat[0]) { n->Send("chat", chat); chat[0] = '\0'; }
            if (n->IsServer())
                for (const auto& pi : n->Peers())
                    ImGui::BulletText("peer %u  '%s'", pi.id, pi.name.c_str());
            for (std::size_t i = log.size() > 6 ? log.size() - 6 : 0; i < log.size(); ++i)
                ImGui::TextWrapped("%s", log[i].c_str());
        } else ImGui::TextDisabled("not connected");
    }

    ImGui::End();
}

// Scriptable Object editor: edit a .okaydata file's key/value fields. OkayUI draws the window (no Dear ImGui version); X, Add Field
// and Save come back as the intent.
void DrawDataAssetEditor() {
    if (!g_dataAssetOpen) return;
    static std::string loaded;
    static DataAsset asset;
    if (loaded != g_dataAssetPath) { asset = DataAsset{}; asset.Load(g_dataAssetPath); loaded = g_dataAssetPath; }
    okaypanels::DataAssetModel model;
    model.path = g_dataAssetPath;
    model.fields = &asset.Fields();
    okaypanels::DataAssetIntent intent;
    oked::DrawDataAssetOkayUI(&g_dataAssetOpen, model, intent);
    auto& fields = asset.Fields();
    if (intent.remove >= 0 && (std::size_t)intent.remove < fields.size()) fields.erase(fields.begin() + intent.remove);
    if (intent.add) fields.emplace_back("key", "value");
    if (intent.save) {
        if (asset.Save(g_dataAssetPath)) ConsoleLog("Saved " + g_dataAssetPath);
        else ConsoleLog("Save failed: " + g_dataAssetPath);
    }
}

// Save Manager: browse the .okaysave files in a project and view/edit their
// keys (the runtime side of the Easy-Save-style save system). Lets you inspect
// what a playtest wrote, tweak values, add/remove keys, or wipe a save. OkayUI draws the window (no Dear ImGui version; docs/ui/
// own_ui_toolkit.md section 29); the files are looked for only while it shows, and what the person asked for is done here.
void DrawSaveManager(EditorState& ed) {
    namespace fs = std::filesystem;
    if (!g_showSaveManager) return;
    static std::string sel;            // selected .okaysave path
    static okay::SaveFile file;        // working copy of the selected file
    static std::string loaded;         // path currently loaded into `file`
    static bool s_dirty = false;       // edits not yet saved to disk
    static okaypanels::SaveManagerState state;
    okaypanels::SaveManagerModel model;
    okaypanels::SaveManagerIntent in;
    oked::DrawSaveManagerOkayUI(&g_showSaveManager, model, [&](okaypanels::SaveManagerModel& m) {
        // the candidate save files: the default, plus any *.okaysave in the project
        m.files.push_back(okay::Save::DefaultFile());
        fs::path root = ed.projectDir().empty() ? fs::path(".") : fs::path(ed.projectDir());
        std::error_code ec;
        if (fs::exists(root, ec))
            for (auto& e : fs::recursive_directory_iterator(root, ec))
                if (e.is_regular_file() && e.path().extension() == ".okaysave") m.files.push_back(e.path().string());
        if (!sel.empty() && loaded != sel) { file = okay::SaveFile{}; file.Load(sel); loaded = sel; s_dirty = false; }
        m.selected = sel;
        if (!sel.empty()) m.rows = okaypanels::SaveKeyRows(file.Raw());
        m.dirty = s_dirty;
    }, state, in);
    if (in.choose >= 0 && (std::size_t)in.choose < model.files.size()) { sel = model.files[(std::size_t)in.choose]; loaded.clear(); return; }
    if (sel.empty() || loaded != sel) return;
    auto rowKey = [&](int i) { return i >= 0 && (std::size_t)i < model.rows.size() ? model.rows[(std::size_t)i].key : std::string(); };
    if (in.reload) { file = okay::SaveFile{}; file.Load(sel); s_dirty = false; }
    if (in.edit >= 0 && !rowKey(in.edit).empty()) { file.SetRaw(rowKey(in.edit), in.editRaw); s_dirty = true; }
    if (in.remove >= 0 && !rowKey(in.remove).empty()) { file.Delete(rowKey(in.remove)); s_dirty = true; }
    if (in.add && !in.addKey.empty()) { file.SetRaw(in.addKey, in.addRaw); s_dirty = true; }
    if (in.clearAll) { file.Clear(); s_dirty = true; }
    if (in.save) {
        if (file.Save(sel)) { ConsoleLog("Saved " + sel); s_dirty = false; }
        else ConsoleLog("Save failed: " + sel);
    }
}

// Edit a .okaymat asset: tweak the surface look and Save, or stamp it onto the selected mesh with Apply to Selection. OkayUI draws
// the window (no Dear ImGui version; docs/ui/own_ui_toolkit.md section 29): the values come back edited, the buttons as the intent.
void DrawMaterialEditor(EditorState& ed) {
    if (!g_matAssetOpen) return;
    static std::string loaded;
    static Material mat;
    if (loaded != g_matAssetPath) {
        mat = Material{}; Material::LoadFromFile(g_matAssetPath, mat); loaded = g_matAssetPath;
    }
    okaypanels::MaterialModel model;
    model.path = g_matAssetPath;
    const float col[4] = {mat.color.r, mat.color.g, mat.color.b, mat.color.a};
    std::copy(col, col + 4, model.color);
    model.emissive[0] = mat.emissive.r; model.emissive[1] = mat.emissive.g; model.emissive[2] = mat.emissive.b;
    model.specular = mat.specular; model.shininess = mat.shininess;
    model.unlit = mat.unlit; model.doubleSided = mat.doubleSided;
    model.texture = mat.texture;
    model.tiling[0] = mat.tiling.x; model.tiling[1] = mat.tiling.y;
    model.canApply = ed.selected() && ed.selected()->GetComponent<MeshRenderer>();
    okaypanels::MaterialIntent in;
    oked::DrawMaterialOkayUI(&g_matAssetOpen, model, in);
    if (in.changed) {
        mat.color = {model.color[0], model.color[1], model.color[2], model.color[3]};
        mat.emissive = {model.emissive[0], model.emissive[1], model.emissive[2], 1.0f};
        mat.specular = model.specular; mat.shininess = model.shininess;
        mat.unlit = model.unlit; mat.doubleSided = model.doubleSided;
        mat.texture = model.texture;
        mat.tiling = {model.tiling[0], model.tiling[1]};
    }
    if (in.browse) {
        Material* matp = &mat;
        okay::filedialog::OpenOne("Choose a texture image", "", okay::filedialog::Filters("Image", {"*.png", "*.jpg", "*.bmp"}),
                                  [matp](const std::string& p) { matp->texture = p; });
    }
    if (in.save) {
        if (mat.SaveToFile(g_matAssetPath)) ConsoleLog("Saved " + g_matAssetPath);
        else ConsoleLog("Save failed: " + g_matAssetPath);
    }
    if (in.apply && model.canApply) {
        mat.ApplyTo(*ed.selected()->GetComponent<MeshRenderer>());
        ed.dirty = true; ConsoleLog("Applied material to " + ed.selected()->name);
    }
}

// The scene counts the Stats window shows, in its order (shared by the Dear ImGui window and the OkayUI one so they cannot drift).
void DrawStats(EditorState& ed) {
    // Drawn by OkayUI only (editor/OkayPanels.cpp; docs/ui/own_ui_toolkit.md section 25). The model is filled only while the window
    // shows, as before (the frame-rate history too).
    static okaypanels::FpsHistory hist;
    DrawStatsOkayUI(&g_showStats, [&](okaypanels::StatsModel& m) {
        const float fps = ImGui::GetIO().Framerate;
        hist.Push(fps);
        m.framerate = fps;
        m.history = &hist;
        // the scene census; zero counts are dimmed by the panel
        int stTris = 0, stParts = 0;
        for (const auto& up : ed.scene().Objects()) {
            if (!up || !up->active) continue;
            if (auto* mr = up->GetComponent<MeshRenderer>()) if (mr->enabled) stTris += mr->DisplayMesh().TriangleCount();
            if (auto* ps = up->GetComponent<ParticleSystem>()) stParts += ps->AliveCount();
        }
        const auto& cc = okay::LastCullCounters();   // last frame, after culling and batching
        m.counters = {
            {"Objects",    (int)ed.scene().Objects().size()},
            {"Triangles",  stTris},
            {"Meshes",     (int)ed.scene().FindObjectsOfType<MeshRenderer>().size()},
            {"Sprites",    (int)ed.scene().FindObjectsOfType<SpriteRenderer>().size()},
            {"Lights",     (int)ed.scene().FindObjectsOfType<Light>().size()},
            {"Colliders",  (int)(ed.scene().FindObjectsOfType<Collider2D>().size() + ed.scene().FindObjectsOfType<Collider3D>().size())},
            {"Scripts",    (int)ed.scene().FindObjectsOfType<ScriptComponent>().size()},
            {"NPCs",       (int)ed.scene().FindObjectsOfType<NPCController>().size()},
            {"Particles",  stParts},
            {"Drawn",      cc.drawn},
            {"Culled",     cc.culled},
            {"Occluded",   cc.occluded},
            {"LOD culled", cc.lodCulled},
            {"LOD0",       cc.lod0},
            {"LOD1+",      cc.lod1 + cc.lod2 + cc.lod3},
            {"Batches",    cc.batches},
            {"Draws saved", cc.drawsSaved},
        };
        m.frustumCulling = &okay::FrustumCullingEnabled();
        m.occlusionCulling = &okay::visibility::OcclusionCullingEnabled();
        m.staticBatching = &okay::visibility::StaticBatchingEnabled();
        m.dynamicBatching = &okay::visibility::DynamicBatchingEnabled();
        m.gpuSkinning = okay::SkinnedMesh::GpuSkinning();
    });
}

} // namespace oked
