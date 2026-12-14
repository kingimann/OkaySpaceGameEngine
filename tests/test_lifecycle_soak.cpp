// Lifecycle soak test (docs/status/lifecycle.md, "Soak test design", plan step 8). Headless: no window, no GPU.
// It runs OKAY_SOAK_CYCLES cycles (default 100) of what a developer does all day, through the code paths the
// editor and the player use:
//   1. scene switch   a game world (Scene with scripts running, as the player has it) loads scene A, B, A through
//                     SceneManager, a DontDestroyOnLoad object kept across the loads; the world then goes away;
//   2. additive       scene B loaded additively over frames and unloaded; one load in five is unloaded half way;
//   3. play/stop      EditorState::Play, 30 PlayFrame calls, Stop (the editor's one Play/Stop path);
//   4. script change  during Play the script file is rewritten and hot reloaded (hotreload::ReloadFile, what the
//                     editor's watch calls); one change in four does not compile and the old version must keep running;
//   5. asset change   a picture file is rewritten and the change path runs (InvalidateTextureCacheForFile,
//                     textures::Pump); the held handle sees the new pixels, no second texture appears;
//   6. project switch EditorState::Load of project 2's scene, then project 1's (the project folder follows).
// After every cycle, exact counts must be back where they were after cycle 10 (caches warm by then): live GameObjects,
// the editor scene's objects, cached assets, textures, the script services (program store, Events listeners,
// timers), EngineBus subscribers, Scheduler::Global tasks, pending jobs, the hot reload history. Destroyed objects must
// look up as gone. Heap (glibc mallinfo2) must not trend up over cycles 11..N. VmRSS is printed, not judged.
// Written for this engine from the audit's design; our own code.
#include "test_framework.hpp"
#include "EditorState.hpp"
#include <Okay.hpp>
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Core/AssetManager.hpp"
#include "okay/Core/EventBus.hpp"
#include "okay/Core/Jobs.hpp"
#include "okay/Core/Memory.hpp"
#include "okay/Core/Scheduler.hpp"
#include "okay/Graphics/Image.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Render/TextureAsset.hpp"
#include "okay/Render/TextureCacheFiles.hpp"
#include "okay/Scene/SceneManager.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "../engine/src/Scripting/OkayApiInternal.hpp"   // okayapi::CountServices

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

using namespace okay;
using okay::editor::EditorState;
namespace fs = std::filesystem;

namespace {

constexpr float kDt = 1.0f / 60.0f;
constexpr int kScripted = 20;   // objects in scene A with the script

// The script every scripted object runs: it uses each script service that outlives a call (program store, scene
// store, Events listener, a one-shot and a repeating timer).
std::string ScriptText(int version, bool broken = false) {
    if (broken) return "var ticks = 0;\nfunction on_start( {\n";   // does not compile
    return "var ticks = 0; var version = " + std::to_string(version) + "; var heard = 0;\n"
           "function on_start() {\n"
           "    Okay.Store.set_global(\"soak_best\", version);\n"
           "    Okay.Store.set(\"soak_local\", 1);\n"
           "    Okay.Events.listen(\"soak_ping\", \"on_ping\");\n"
           "    Okay.Timer.after(30, \"later\");\n"
           "    Okay.Timer.every(0.05, \"tick\");\n"
           "}\n"
           "function tick() { ticks = ticks + 1; }\n"
           "function later() { ticks = 0; }\n"
           "function on_ping(p) { heard = heard + 1; }\n";
}

bool WriteText(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
    return (bool)f;
}

// A 0.05 s 8-bit mono WAV (RIFF header from the WAVE format description).
bool WriteWav(const fs::path& p) {
    const int rate = 8000, n = 400;
    std::vector<unsigned char> b;
    auto u32 = [&](unsigned v) { for (int i = 0; i < 4; ++i) b.push_back((unsigned char)(v >> (8 * i))); };
    auto u16 = [&](unsigned v) { b.push_back((unsigned char)v); b.push_back((unsigned char)(v >> 8)); };
    auto tag = [&](const char* t) { b.insert(b.end(), t, t + 4); };
    tag("RIFF"); u32(36 + n); tag("WAVE");
    tag("fmt "); u32(16); u16(1); u16(1); u32(rate); u32(rate); u16(1); u16(8);
    tag("data"); u32(n);
    for (int i = 0; i < n; ++i) b.push_back((unsigned char)(128 + ((i / 10) % 2 ? 40 : -40)));
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write((const char*)b.data(), (std::streamsize)b.size());
    return (bool)f;
}

bool WritePicture(const fs::path& p, int shade) {
    Image img(8, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) img.SetPixel(x, y, Color{(float)shade / 255.0f, 0.5f, 0.25f, 1.0f});
    fs::create_directories(p.parent_path());
    return img.SavePNG(p.string());
}

struct Fixture {
    fs::path root, p1, p2;
    std::string sceneA, sceneB, scene2, script, picture;
};

// Scene A: 200 objects (20 scripted, 20 physics bodies, 10 texts, cubes with a texture, one audio source, a small
// hierarchy). Scene B: 50 objects for additive loads. Project 2: one small scene.
bool MakeFixture(Fixture& fx) {
    fx.root = fs::temp_directory_path() / ("okay_lifecycle_soak_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fx.p1 = fx.root / "Project1";
    fx.p2 = fx.root / "Project2";
    fx.script = (fx.p1 / "Assets/Scripts/soak.okay").string();
    fx.picture = (fx.p1 / "Assets/Art/soak.png").string();
    fx.sceneA = (fx.p1 / "Assets/Scenes/A.okayscene").string();
    fx.sceneB = (fx.p1 / "Assets/Scenes/B.okayscene").string();
    fx.scene2 = (fx.p2 / "Assets/Scenes/Other.okayscene").string();
    fs::create_directories(fx.p1 / "Assets/Scenes");
    fs::create_directories(fx.p2 / "Assets/Scenes");
    if (!WriteText(fx.script, ScriptText(0))) return false;
    if (!WritePicture(fx.picture, 10)) return false;
    if (!WriteWav(fx.p1 / "Assets/Audio/beep.wav")) return false;
    std::string err;
    {
        Scene a("A");
        GameObject* parent = nullptr;
        for (int i = 0; i < 200; ++i) {
            GameObject* go = a.CreateGameObject("A" + std::to_string(i));
            go->transform->SetPosition({(float)(i % 20), 0.0f, (float)(i / 20)});
            if (i % 10 == 0) parent = go;
            else if (parent && i % 10 < 4) go->transform->SetParent(parent->transform);
            if (i < kScripted) {
                auto* sc = go->AddComponent<ScriptComponent>("okayscript");
                if (!sc->LoadSource(ScriptText(0), &err)) { std::printf("  script: %s\n", err.c_str()); return false; }
                sc->SetPath(fx.script);
            } else if (i < 40) {
                go->AddComponent<BoxCollider3D>();
                go->AddComponent<Rigidbody3D>();
            } else if (i < 50) {
                go->AddComponent<TextRenderer>()->text = "soak " + std::to_string(i);
            } else if (i < 60) {
                auto* mr = go->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(1.0f);
                mr->texture = fx.picture;
            } else if (i == 60) {
                go->AddComponent<AudioSource>()->clipPath = "Audio/beep.wav";
            }
        }
        if (!SceneSerializer::SaveToFile(a, fx.sceneA, &err)) { std::printf("  save A: %s\n", err.c_str()); return false; }
    }
    {
        Scene b("B");
        for (int i = 0; i < 50; ++i) {
            GameObject* go = b.CreateGameObject("B" + std::to_string(i));
            if (i % 5 == 0) go->AddComponent<BoxCollider3D>();
        }
        if (!SceneSerializer::SaveToFile(b, fx.sceneB, &err)) { std::printf("  save B: %s\n", err.c_str()); return false; }
    }
    {
        Scene o("Other");
        for (int i = 0; i < 10; ++i) o.CreateGameObject("O" + std::to_string(i));
        if (!SceneSerializer::SaveToFile(o, fx.scene2, &err)) { std::printf("  save Other: %s\n", err.c_str()); return false; }
    }
    return true;
}

// The counts that must come back exactly after every cycle.
struct Counts {
    std::size_t liveObjects = 0, editorObjects = 0, assets = 0, textures = 0;
    std::size_t store = 0, listeners = 0, timers = 0, busSubscribers = 0, schedulerTasks = 0, pendingJobs = 0, reloadHistory = 0;
    std::vector<std::pair<const char*, std::size_t>> Rows() const {
        return {{"live objects", liveObjects}, {"editor scene objects", editorObjects}, {"cached assets", assets},
                {"textures", textures}, {"program store", store}, {"Events listeners", listeners}, {"script timers", timers},
                {"EngineBus subscribers", busSubscribers}, {"Scheduler::Global tasks", schedulerTasks},
                {"pending jobs", pendingJobs}, {"hot reload history", reloadHistory}};
    }
};

// Every GameObject alive in the program: ids are handed out from 1 and never reused, so a fresh object's id is the
// highest one so far, and every id below it is looked up (FromInstanceId is null for freed and destroyed objects).
std::size_t LiveObjects() {
    std::uint64_t top = 0;
    {
        Scene probe("probe");
        top = probe.CreateGameObject("probe")->InstanceId();
    }
    std::size_t n = 0;
    for (std::uint64_t id = 1; id < top; ++id) if (GameObject::FromInstanceId(id)) ++n;
    return n;
}

Counts Measure(EditorState& ed) {
    Counts c;
    c.liveObjects = LiveObjects();
    c.editorObjects = ed.scene().Objects().size();
    AssetManager::Instance().Purge();
    c.assets = AssetManager::Instance().CachedCount();
    c.textures = textures::GetStats().count;
    const okayapi::ServiceCounts s = okayapi::CountServices();
    c.store = s.programStore;
    c.listeners = s.listeners;
    c.timers = s.timers;
    c.busSubscribers = EngineBus().TotalSubscriberCount();
    c.schedulerTasks = Scheduler::Global().ActiveCount();
    const JobStats js = EngineJobs().Stats();
    c.pendingJobs = (std::size_t)js.queueDepth + js.mainQueueDepth + js.blocked + js.running;
    c.reloadHistory = hotreload::History().size();
    return c;
}

std::vector<std::uint64_t> IdsOf(const Scene& s) {
    std::vector<std::uint64_t> ids;
    for (const auto& go : s.Objects()) ids.push_back(go->InstanceId());
    return ids;
}

int StillAlive(const std::vector<std::uint64_t>& ids) {
    int n = 0;
    for (std::uint64_t id : ids) if (GameObject::FromInstanceId(id)) ++n;
    return n;
}

// Timing per kind of cycle.
struct KindStats {
    const char* name;
    double minMs = 1e30, maxMs = 0.0, sumMs = 0.0;
    int runs = 0;
    void Add(double ms) { minMs = std::min(minMs, ms); maxMs = std::max(maxMs, ms); sumMs += ms; ++runs; }
};

double NowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template <class F>
void Timed(KindStats& k, F&& fn) {
    const double t0 = NowMs();
    fn();
    k.Add(NowMs() - t0);
}

// Least-squares slope of y over x.
double Slope(const std::vector<double>& x, const std::vector<double>& y) {
    const double n = (double)x.size();
    if (n < 2) return 0.0;
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < x.size(); ++i) { sx += x[i]; sy += y[i]; sxx += x[i] * x[i]; sxy += x[i] * y[i]; }
    const double d = n * sxx - sx * sx;
    return d == 0.0 ? 0.0 : (n * sxy - sx * sy) / d;
}

int g_firstFailCycle = 0;
void Fail(int cycle, const char* kind, const std::string& what) {
    if (!g_firstFailCycle) g_firstFailCycle = cycle;
    static int printed = 0;
    if (++printed <= 40) std::printf("  FAIL cycle %d, %s: %s\n", cycle, kind, what.c_str());
}
#define SOAK_CHECK(cond, cycle, kind, what) do { const bool soakOk_ = (cond); CHECK(soakOk_); if (!soakOk_) Fail(cycle, kind, what); } while (0)

}  // namespace

int main() {
    RUN_SUITE("lifecycle_soak");
    Log::console = false;
    int cycles = 100;
    if (const char* e = std::getenv("OKAY_SOAK_CYCLES")) cycles = std::max(12, std::atoi(e));
    const int warm = 10;   // the baseline is taken after this many cycles

    Fixture fx;
    CHECK(MakeFixture(fx));
    if (okaytest::g_failures) { TEST_MAIN_RESULT(); }

    Game::SetPauseOnFocusLoss(false);
    Game::Reset();
    Time::ResetForTesting();
    SceneManager::ClearScenes();
    const int idxA = SceneManager::AddScene(fx.sceneA);
    const int idxB = SceneManager::AddScene(fx.sceneB);
    textures::SetHotReload(false);   // the change path below is the editor's explicit one
    TextureHandle held = textures::Load(fx.picture);   // what a renderer holds across the asset changes
    CHECK((bool)held);

    EditorState ed;
    std::string err;
    CHECK(ed.Load(fx.sceneA, &err));
    if (!err.empty()) std::printf("  load A: %s\n", err.c_str());
    CHECK(ed.scene().Objects().size() == 200);

    KindStats kSwitch{"scene switch"}, kAdd{"additive load/unload"}, kPlay{"play/stop"}, kScript{"script change in Play"},
              kAsset{"asset change"}, kProject{"project switch"};
    Counts base;
    std::vector<double> heapX, heapY;
    std::size_t heapBase = 0, rssBase = 0, rssEnd = 0;
    int version = 0;

    for (int cycle = 1; cycle <= cycles; ++cycle) {
        // ---- 1 and 2: a game world, as the player runs it --------------------------------------------------------
        std::vector<std::uint64_t> worldIds;
        {
            Scene game("Game");   // runScripts is on, as in the player
            Timed(kSwitch, [&] {
                GameObject* keeper = game.CreateGameObject("Keeper");
                const std::uint64_t keeperId = keeper->InstanceId();
                game.DontDestroyOnLoad(keeper);
                const int order[3] = {idxA, idxB, idxA};
                for (int step = 0; step < 3; ++step) {
                    const std::vector<std::uint64_t> before = IdsOf(game);
                    SceneManager::LoadScene(game, order[step]);
                    for (int f = 0; f < 6; ++f) game.Update(kDt);
                    SOAK_CHECK(game.LastLoadError().empty(), cycle, "scene switch", game.LastLoadError());
                    SOAK_CHECK(GameObject::FromInstanceId(keeperId) == keeper, cycle, "scene switch", "DontDestroyOnLoad object lost");
                    std::vector<std::uint64_t> replaced;
                    for (std::uint64_t id : before) if (id != keeperId) replaced.push_back(id);
                    SOAK_CHECK(StillAlive(replaced) == 0, cycle, "scene switch", "a replaced object still looks up as alive");
                    if (order[step] == idxB)   // Store.set is "for this scene": scene B (no scripts) starts with none
                        SOAK_CHECK(!okayapi::StoreHas(&game, "soak_local"), cycle, "scene switch", "scene A's Store.set value survived loading B");
                    const std::size_t want = (order[step] == idxA ? 200u : 50u) + 1u;
                    SOAK_CHECK(game.Objects().size() == want, cycle, "scene switch",
                               "objects " + std::to_string(game.Objects().size()) + ", want " + std::to_string(want));
                }
                // Every scripted object listens once: an announce is heard exactly 20 times.
                const int heard = okayapi::Announce("soak_ping", vs::VsValue(1.0f));
                SOAK_CHECK(heard == kScripted, cycle, "scene switch", "announce heard " + std::to_string(heard) + " times");
            });
            Timed(kAdd, [&] {
                Scene::AsyncLoadOptions o;
                o.additive = true;
                o.objectsPerFrame = 10;
                const std::size_t before = game.Objects().size();
                const int h = game.BeginAsyncLoad(fx.sceneB, o);
                SOAK_CHECK(h > 0, cycle, "additive", "BeginAsyncLoad failed");
                const bool cancel = cycle % 5 == 0;
                for (int f = 0; f < 20 && game.IsLoading(h); ++f) {
                    game.Update(kDt);
                    if (cancel && f == 2) break;   // unload while it is still coming in
                }
                if (cancel) SOAK_CHECK(game.IsLoading(h), cycle, "additive", "the cancelled load had already finished");
                else SOAK_CHECK(game.IsLoaded(h), cycle, "additive", "additive load did not finish");
                std::vector<std::uint64_t> added;
                for (const auto& go : game.Objects()) if (go->name.rfind("B", 0) == 0) added.push_back(go->InstanceId());
                SOAK_CHECK(game.UnloadAdditive(h), cycle, "additive", "UnloadAdditive refused");
                for (int f = 0; f < 3; ++f) game.Update(kDt);
                SOAK_CHECK(game.Objects().size() == before, cycle, "additive",
                           "objects " + std::to_string(game.Objects().size()) + " after unload, want " + std::to_string(before));
                SOAK_CHECK(StillAlive(added) == 0, cycle, "additive", "an unloaded object still looks up as alive");
            });
            worldIds = IdsOf(game);
        }   // the world ends here, as the player's scene does at exit
        SOAK_CHECK(StillAlive(worldIds) == 0, cycle, "scene switch", "an object of the ended world still looks up as alive");

        // ---- 3 and 4: Play / Stop in the editor, with a script change during Play ---------------------------------
        Timed(kPlay, [&] {
            const std::string editText = SceneSerializer::Serialize(ed.scene());
            ed.Play();
            for (int f = 0; f < 15; ++f) ed.PlayFrame(kDt, false);
            SOAK_CHECK(okayapi::StoreHas(nullptr, "soak_best"), cycle, "play/stop", "the script did not run in Play");
            Timed(kScript, [&] {
                const bool broken = cycle % 4 == 0;
                const std::string text = ScriptText(++version, broken);
                WriteText(fx.script, text);
                const std::vector<HotReloadResult> rs = hotreload::ReloadFile(ed.scene(), fx.script, text);
                SOAK_CHECK(rs.size() == (std::size_t)kScripted, cycle, "script change", "reloaded " + std::to_string(rs.size()) + " components");
                for (const HotReloadResult& r : rs) {
                    if (broken) SOAK_CHECK(!r.ok && !r.error.empty(), cycle, "script change", "a broken script was swapped in");
                    else SOAK_CHECK(r.ok, cycle, "script change", "reload failed: " + r.error);
                }
                for (int f = 0; f < 15; ++f) ed.PlayFrame(kDt, false);
                const int heard = okayapi::Announce("soak_ping", vs::VsValue(1.0f));
                SOAK_CHECK(heard == kScripted, cycle, "script change", "after reload an announce was heard " + std::to_string(heard) + " times");
                if (broken) WriteText(fx.script, ScriptText(version));   // put a working version back on disk
            });
            const std::vector<std::uint64_t> playIds = IdsOf(ed.scene());
            ed.Stop();
            SOAK_CHECK(StillAlive(playIds) == 0, cycle, "play/stop", "an object of the Play session still looks up as alive");
            SOAK_CHECK(!ed.selected(), cycle, "play/stop", "selection survived Stop");
            SOAK_CHECK(SceneSerializer::Serialize(ed.scene()) == editText, cycle, "play/stop", "the edit scene changed after Stop");
            // Nothing of the Play session survives into edit mode or the next Play (LC-49).
            const okayapi::ServiceCounts sc = okayapi::CountServices();
            SOAK_CHECK(!okayapi::StoreHas(nullptr, "soak_best"), cycle, "play/stop", "Store.set_global value survived Stop");
            SOAK_CHECK(!okayapi::StoreHas(&ed.scene(), "soak_local"), cycle, "play/stop", "Store.set value survived Stop");
            SOAK_CHECK(sc.listeners == 0, cycle, "play/stop", std::to_string(sc.listeners) + " Events listeners survived Stop");
            SOAK_CHECK(sc.timers == 0, cycle, "play/stop", std::to_string(sc.timers) + " timers survived Stop");
        });

        // ---- 5: an asset changes on disk -------------------------------------------------------------------------
        Timed(kAsset, [&] {
            const int shade = 20 + (cycle % 200);
            WritePicture(fx.picture, shade);
            InvalidateTextureCacheForFile(fx.picture);
            textures::Pump();
            const TextureHandle again = textures::Load(fx.picture);
            SOAK_CHECK(again.Get() == held.Get(), cycle, "asset change", "a second texture was made for the changed file");
            const Image* img = held ? &held->image : nullptr;
            const bool fresh = img && img->Width() == 8 && std::abs((int)(img->GetPixel(0, 0).r * 255.0f + 0.5f) - shade) <= 1;
            SOAK_CHECK(fresh, cycle, "asset change", "the held texture does not show the new pixels");
        });

        // ---- 6: switch projects in the editor and back --------------------------------------------------------------
        Timed(kProject, [&] {
            const std::vector<std::uint64_t> before = IdsOf(ed.scene());
            std::string e;
            SOAK_CHECK(ed.Load(fx.scene2, &e), cycle, "project switch", "load project 2: " + e);
            SOAK_CHECK(fs::equivalent(ed.projectDir(), fx.p2), cycle, "project switch", "project folder did not follow to project 2");
            SOAK_CHECK(ed.Load(fx.sceneA, &e), cycle, "project switch", "load project 1: " + e);
            SOAK_CHECK(fs::equivalent(ed.projectDir(), fx.p1), cycle, "project switch", "project folder did not come back");
            SOAK_CHECK(StillAlive(before) == 0, cycle, "project switch", "an object of the closed scene still looks up as alive");
            SOAK_CHECK(ed.scene().Objects().size() == 200, cycle, "project switch", "scene A came back with a different object count");
        });

        // ---- after the cycle ------------------------------------------------------------------------------------
        const Counts now = Measure(ed);
        const std::size_t heap = HeapInUseBytes();
        const ProcessMemory pm = QueryProcessMemory();
        if (cycle == warm) { base = now; heapBase = heap; rssBase = pm.residentBytes; }
        if (cycle > warm) {
            const auto a = now.Rows(), b = base.Rows();
            for (std::size_t i = 0; i < a.size(); ++i)
                SOAK_CHECK(a[i].second == b[i].second, cycle, "counts",
                           std::string(a[i].first) + " " + std::to_string(a[i].second) + ", baseline " + std::to_string(b[i].second));
            heapX.push_back((double)cycle);
            heapY.push_back((double)heap);
        }
        rssEnd = pm.residentBytes;
        if (okaytest::g_failures > 200) { std::printf("  stopping after cycle %d: too many failures\n", cycle); break; }
    }

    // ---- the table ------------------------------------------------------------------------------------------------
    std::printf("\n  %-24s %6s %10s %10s %10s\n", "kind", "cycles", "min ms", "avg ms", "max ms");
    for (const KindStats* k : {&kSwitch, &kAdd, &kPlay, &kScript, &kAsset, &kProject})
        std::printf("  %-24s %6d %10.2f %10.2f %10.2f\n", k->name, k->runs, k->minMs, k->runs ? k->sumMs / k->runs : 0.0, k->maxMs);
    const Counts end = Measure(ed);
    std::printf("\n  %-24s %10s %10s\n", "count", "baseline", "end");
    const auto er = end.Rows(), br = base.Rows();
    for (std::size_t i = 0; i < er.size(); ++i) std::printf("  %-24s %10zu %10zu\n", er[i].first, br[i].second, er[i].second);
    const double slope = Slope(heapX, heapY);
    const double growth = heapY.empty() ? 0.0 : heapY.back() - (double)heapBase;
    std::printf("\n  heap (mallinfo2) after cycle %d: %.1f KB; end: %.1f KB; slope over cycles %d..%d: %.2f KB/cycle; growth %.1f KB\n",
                warm, heapBase / 1024.0, heapY.empty() ? 0.0 : heapY.back() / 1024.0, warm + 1, (int)(warm + heapX.size()),
                slope / 1024.0, growth / 1024.0);
    std::printf("  VmRSS (reported only): after cycle %d %.1f MB, end %.1f MB\n", warm, rssBase / 1048576.0, rssEnd / 1048576.0);
    if (g_firstFailCycle) std::printf("  first failure in cycle %d\n", g_firstFailCycle);
    // The limits (lifecycle.md): a slope above 4 KB per cycle or a total above 2 MB is a leak.
    CHECK(slope <= 4.0 * 1024.0);
    CHECK(growth <= 2.0 * 1024.0 * 1024.0);

    held = TextureHandle();
    std::error_code ec;
    fs::remove_all(fx.root, ec);
    TEST_MAIN_RESULT();
}
