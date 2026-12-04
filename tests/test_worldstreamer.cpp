#include "test_framework.hpp"
#include <Okay.hpp>
#include <chrono>
#include <filesystem>
#include <string>

using namespace okay;

// World Partition / streaming: keep only the cells near the target resident,
// load/unload as it moves, with hysteresis so border-pacing doesn't thrash.
int main() {
    RUN_SUITE("worldstreamer");

    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "okay_ws_cells").generic_string();
    fs::remove_all(dir);
    fs::create_directories(dir);

    // Bake a 6x6 grid of cell prefab files, each one object named "cell_x_z".
    // Deliberately leave cell (1,1) missing to prove sparse worlds are fine.
    const float kCell = 50.0f;
    {
        Scene bake("bake");
        for (int z = 0; z < 6; ++z)
            for (int x = 0; x < 6; ++x) {
                if (x == 1 && z == 1) continue;   // hole in the world
                GameObject* go = bake.CreateGameObject("cell_" + std::to_string(x) + "_" + std::to_string(z));
                go->transform->localPosition = Vec3{x * kCell + 1.0f, 0.0f, z * kCell + 1.0f};
                std::string path = dir + "/cell_" + std::to_string(x) + "_" + std::to_string(z) + ".okayprefab";
                CHECK(SceneSerializer::SaveObjectToFile(*go, path));
            }
    }

    Scene scene("world");
    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = Vec3{kCell * 2 + 5.0f, 0.0f, kCell * 2 + 5.0f};  // cell (2,2)

    GameObject* streamObj = scene.CreateGameObject("Streamer");
    auto* ws = streamObj->AddComponent<WorldStreamer>();
    ws->cellSize     = kCell;
    ws->loadRadius   = 1;     // 3x3 block around the target
    ws->unloadRadius = 2;     // hysteresis ring
    ws->folder       = dir;
    ws->prefix       = "cell";
    ws->ext          = ".okayprefab";
    ws->target       = "Player";

    // Cells stream in over frames (read on a job thread, made under the frame budget): run frames until the
    // streamer has nothing in flight.
    // Until nothing is in flight or 10 s of wall time: a frame here does almost no work, so a fixed 2000 frames passed
    // before the job thread had read the cell files on the Windows test machine.
    auto settle = [&] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while ((ws->LoadingCount() > 0 || scene.AnyLoading()) && std::chrono::steady_clock::now() < until) scene.Update(0.016f);
        for (int i = 0; i < 20; ++i) scene.Update(0.016f);   // spread unloads finish
    };

    // --- Initial sync (a teleport: SyncNow finishes the cells now): the 3x3 block around (2,2) loads; the (1,1)
    //     hole has no file, so it is not a cell at all.
    {
        ws->SyncNow();
        int cx = -99, cz = -99;
        CHECK(ws->CurrentCell(cx, cz));
        CHECK(cx == 2 && cz == 2);
        for (int z = 1; z <= 3; ++z)
            for (int x = 1; x <= 3; ++x)
                CHECK(ws->IsCellLoaded(x, z) == !(x == 1 && z == 1));
        CHECK(ws->KnownCellCount() == 35);
        // The actual prefab instantiated for present cells; (1,1) spawned nothing.
        CHECK(scene.Find("cell_2_2") != nullptr);
        CHECK(scene.Find("cell_1_1") == nullptr);
        // Far cell never touched.
        CHECK(!ws->IsCellLoaded(5, 5));
        CHECK(scene.Find("cell_5_5") == nullptr);
    }

    // --- Move two cells over to (4,2): (1,*) cells fall outside the unload ring
    //     and are dropped; the new column (5,*) streams in.
    {
        player->transform->localPosition = Vec3{kCell * 4 + 5.0f, 0.0f, kCell * 2 + 5.0f};  // cell (4,2)
        ws->Update(0.016f);
        int cx = 0, cz = 0; ws->CurrentCell(cx, cz);
        CHECK(cx == 4 && cz == 2);

        CHECK(ws->IsCellWanted(5, 2));     // newly in range: asked for (it arrives over the next frames)
        CHECK(ws->IsCellLoaded(3, 2));     // still in the 3x3 around (4,2)
        // Cells at x=1 are now |4-1|=3 > unloadRadius(2): unloaded.
        CHECK(!ws->IsCellLoaded(1, 2));
        CHECK(!ws->IsCellLoaded(1, 3));

        settle();
        CHECK(ws->IsCellLoaded(5, 2));
        CHECK(scene.Find("cell_5_2") != nullptr);   // streamed in
        CHECK(scene.Find("cell_1_2") == nullptr);   // unloaded
        CHECK(scene.Find("cell_4_2") != nullptr);   // center present
    }

    // --- Hysteresis: nudge within the same cell -> no re-evaluation, set stable.
    {
        std::size_t before = ws->LoadedCount();
        player->transform->localPosition = Vec3{kCell * 4 + 8.0f, 0.0f, kCell * 2 + 8.0f};  // still cell (4,2)
        ws->Update(0.016f);
        CHECK(ws->LoadedCount() == before);
    }

    // --- Serialization round-trip of the component config -------------------
    {
        std::string text = SceneSerializer::SerializeObject(*streamObj);
        Scene re("re");
        std::string err;
        GameObject* root = SceneSerializer::InstantiateFromText(re, text, &err);
        CHECK(root != nullptr);
        auto* ws2 = root ? root->GetComponent<WorldStreamer>() : nullptr;
        CHECK(ws2 != nullptr);
        if (ws2) {
            CHECK_NEAR(ws2->cellSize, kCell, 0.01f);
            CHECK(ws2->loadRadius == 1);
            CHECK(ws2->unloadRadius == 2);
            CHECK(ws2->folder == dir);
            CHECK(ws2->prefix == "cell");
            CHECK(ws2->ext == ".okayprefab");
            CHECK(ws2->target == "Player");
        }
    }

    // --- A streamed cell freed by someone else (a script, a network cleanup) ------
    // The streamer must not call Destroy on the dangling pointer, on an unload or on its own teardown.
    {
        GameObject* gone = scene.Find("cell_4_2");
        CHECK(gone != nullptr);
        scene.DestroyImmediate(gone);                    // freed behind the streamer's back
        scene.Update(0.016f);                            // (the frame flush retires it ...)
        for (int i = 0; i < 20100; ++i) scene.Destroy(scene.CreateGameObject("junk"));
        scene.Update(0.016f);                            // ... and enough more retirements free the oldest shells
        CHECK(scene.Find("cell_4_2") == nullptr);
        player->transform->localPosition = Vec3{kCell * 5 + 5.0f, 0.0f, kCell * 5 + 5.0f};  // cell (5,5): (4,2) is now out of range
        ws->Update(0.016f);                              // unload pass reaches the freed cell
        CHECK(!ws->IsCellLoaded(4, 2));
        settle();
        CHECK(ws->IsCellLoaded(5, 5));

        GameObject* alsoGone = scene.Find("cell_5_5");
        CHECK(alsoGone != nullptr);
        scene.DestroyImmediate(alsoGone);
        scene.Update(0.016f);
        for (int i = 0; i < 20100; ++i) scene.Destroy(scene.CreateGameObject("junk"));
        scene.Update(0.016f);
        scene.DestroyImmediate(streamObj);               // OnDestroy walks the loaded cells, one of them freed
        scene.Update(0.016f);
        CHECK(scene.Find("cell_4_4") == nullptr);        // the live ones went with it
        CHECK(scene.Find("Streamer") == nullptr);
    }

    fs::remove_all(dir);
    TEST_MAIN_RESULT();
}
