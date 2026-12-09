// The Problems list's checks (editor/ProjectDiagRunner.*): the project-wide check reads every text asset of the project, and the
// owner's okay_editor_perf.log (2026-11-25) shows UI.Diagnostics at 1.0-1.3 s in many frames: it ran in the frame on every scene
// change. Here a project of 300 scene files is checked while the scene changes 40 times: no text asset may be read on the
// calling thread, the project-wide check runs once (not 40 times), and its result (a missing file named by a scene on disk)
// still reaches the list, merged with the scene's own problems without doubles.
#include "test_framework.hpp"
#include "ProjectDiagRunner.hpp"
#include "island_scene.hpp"
#include <Okay.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
using namespace okay;

namespace {
int CountCode(const std::vector<Diagnostic>& v, const char* code) { int n = 0; for (const auto& d : v) if (d.code == code) ++n; return n; }
double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("okay_diagrun_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "Assets" / "Levels");
    for (int i = 0; i < 300; ++i)
        std::ofstream(root / "Assets" / "Levels" / ("level" + std::to_string(i) + ".okayscene")) << "# scene " << i << "\n";
    std::ofstream(root / "Assets" / "broken.okaymat") << "texture \"Textures/gone.png\"\n";   // names a file that is not there

    RUN_SUITE("the project-wide check runs off the editor's thread, once, while the scene changes");
    {
        Scene scene;
        scene.CreateGameObject("A");
        oked::ProjectDiagRunner run;
        run.refreshSeconds = 1000.0;
        const std::uint64_t before = ProjectAssetFilesReadOnThisThread();
        const double t0 = Now();
        for (int i = 0; i < 40; ++i) {
            scene.CreateGameObject("B" + std::to_string(i));            // the scene changes every frame
            run.Tick(scene, (std::uint64_t)i + 1, root.generic_string(), t0 + i * 0.5);
        }
        CHECK(ProjectAssetFilesReadOnThisThread() == before);   // before the fix: 301 files read per scene change, here
        CHECK(run.AssetPassesStarted() == 1);
        const auto w0 = std::chrono::steady_clock::now();
        while (run.AssetPassRunning() && std::chrono::steady_clock::now() - w0 < std::chrono::seconds(20)) {
            run.Tick(scene, 41, root.generic_string(), t0 + 30.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        run.Tick(scene, 41, root.generic_string(), t0 + 30.0);
        CHECK(!run.AssetPassRunning());
        CHECK(CountCode(run.Items(), "asset.db.missing") == 1);   // the project-wide result is in the list
        CHECK(CountCode(run.Items(), "scene.no_camera") == 1);    // and the scene's own
        CHECK(run.AssetPassesStarted() == 1);
        // Files changed: one more pass.
        run.InvalidateFiles();
        run.Tick(scene, 41, root.generic_string(), t0 + 31.0);
        CHECK(run.AssetPassesStarted() == 2);
    }

    RUN_SUITE("another project while a pass runs: the old result is dropped; the runner can go away mid-pass");
    {
        Scene scene;
        oked::ProjectDiagRunner run;
        run.Tick(scene, 1, root.generic_string(), 0.0);
        run.Tick(scene, 1, "", 0.1);                              // project closed
        const auto w0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - w0 < std::chrono::milliseconds(800)) { run.Tick(scene, 1, "", 0.2); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
        CHECK(CountCode(run.Items(), "asset.db.missing") == 0);
        { oked::ProjectDiagRunner gone; gone.Tick(scene, 1, root.generic_string(), 0.0); }   // destroyed with its pass running
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }

    RUN_SUITE("the scene hash notices every kind of change the scene's checks read");
    {
        Scene scene;
        GameObject* a = scene.CreateGameObject("A");
        GameObject* b = scene.CreateGameObject("B");
        auto* mr = a->AddComponent<MeshRenderer>();
        auto* sr = b->AddComponent<SpriteRenderer>();
        auto* sc = a->AddComponent<ScriptComponent>();
        auto* vs = b->AddComponent<VisualScriptComponent>();
        auto* ft = b->AddComponent<FollowTarget2D>();
        auto* cam = a->AddComponent<Camera>();
        auto* sm = b->AddComponent<AnimStateMachine>();
        auto* nav = a->AddComponent<NavMeshSurface>();
        std::uint64_t last = oked::ProjectDiagRunner::SceneHash(scene);
        CHECK(last == oked::ProjectDiagRunner::SceneHash(scene));   // the same scene, the same hash
        auto changed = [&](const char* what, const std::function<void()>& edit) {
            edit();
            const std::uint64_t h = oked::ProjectDiagRunner::SceneHash(scene);
            if (h == last) std::printf("  not noticed: %s\n", what);
            CHECK(h != last);
            last = h;
        };
        changed("rename", [&] { a->name = "A2"; });
        changed("deactivate", [&] { b->active = false; });
        changed("mesh path", [&] { mr->meshPath = "Models/rock.obj"; });
        changed("sprite texture", [&] { sr->texture = "Textures/a.png"; });
        changed("script path", [&] { sc->SetPath("Scripts/a.okay"); });
        changed("script text", [&] { sc->SetSource("fn start() {}"); });
        changed("visual script path", [&] { vs->SetPath("Scripts/b.okayvs"); });
        changed("follow target", [&] { ft->target = "A2"; });
        changed("main camera", [&] { cam->main = !cam->main; });
        changed("state count", [&] { sm->states.emplace_back(); });
        changed("nav mesh path", [&] { nav->navPath = "Nav/a.nav"; });
        changed("added object", [&] { scene.CreateGameObject("C"); });
        changed("added component", [&] { b->AddComponent<MeshRenderer>(); });
        changed("removed component", [&] { a->RemoveComponent(nav); });
        changed("removed object", [&] { scene.DestroyImmediate(b); });
    }

    RUN_SUITE("the scene hash is worked out at most every 0.25 s, and a change is still picked up within that time");
    {
        Scene scene;
        GameObject* a = scene.CreateGameObject("A");
        oked::ProjectDiagRunner run;
        run.refreshSeconds = 1000.0;
        int calls = 0;
        auto hash = [&] { ++calls; return oked::ProjectDiagRunner::SceneHash(scene); };
        double t = 100.0;
        run.Tick(scene, hash, "", t);                              // the first tick always checks
        CHECK(calls == 1);
        for (int f = 1; f <= 60; ++f) run.Tick(scene, hash, "", t + f / 60.0);   // one second at 60 frames a second
        CHECK(calls <= 5);                                         // before: 61
        CHECK(run.SceneHashesWorkedOut() == calls);
        t += 1.0;
        a->name = "Missing camera?";                               // an edit nobody announced
        bool seen = false;
        for (int f = 1; f <= 16 && !seen; ++f) { run.Tick(scene, hash, "", t + f / 60.0); seen = calls > 5; }
        CHECK(seen);                                                // within 16 frames (0.27 s)
        const int passCalls = calls;
        run.Tick(scene, hash, "", t + 0.3);
        CHECK(calls == passCalls);                                  // not again straight away
    }

    RUN_SUITE("cost of the scene hash on the island (446 objects): what the Problems list did every frame");
    {
        Scene scene;
        islandscene::Build(scene);
        const int n = 200;
        std::uint64_t sink = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) sink ^= oked::ProjectDiagRunner::SceneHash(scene);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / n;
        std::printf("  SceneHash: %.1f us per call on %zu objects (sink %llu); at 60 frames a second %.2f ms per second before, "
                    "at most %.2f ms now\n", us, scene.Objects().size(), (unsigned long long)(sink & 1), us * 60 / 1000.0,
                    us * 4 / 1000.0);
        CHECK(us > 0.0);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
