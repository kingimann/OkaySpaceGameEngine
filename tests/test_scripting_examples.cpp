// The scripting example scenes (examples/scripting/<language>/) run as an exported game runs them, and change the engine.
//
// Each language's folder is copied into a temporary "game folder" and its scene is opened with the engine's own loader
// (SceneSerializer::LoadFromFile, what the player does: no editor code anywhere), with the game folder as the working folder.
// Then 150 frames of 1/60 s run, with the Right arrow key held for the first 60, and the test checks what the scripts did to
// the engine, not what they say they did:
//   physics and hits  the Player's body fell onto the ground and its on_hit_begin counted at least one hit
//   input and motion  the Player moved right (only the Right key moves it) and turned
//   sound             its AudioSource started playing
//   animation         its state machine's "speed" parameter is 3
//   UI text           the Score text is "Score: <n>" with n > 0
//   camera            the main camera moved (it follows the Player)
//   timer             the 0.5 s timer's handler ran
//   message           Target's "ping" handler ran several times (its own count, in its own script)
//   crafting          the Player's inventory has a torch and one wood left
//   save and load     the save slot was written and read back
//   assets and scenes a crate came from crate.okayprefab and part.okayscene was added over a few frames (its handler ran)
// The mixed scene: five relays in OkayScript, Lua, JavaScript, C# and a visual script pass a number round the ring through
// Okay.Events.send; each one's count rises and the numbers they last saw are all in the scene's shared store.
//
// The text scripts are written in the OkayEngine script API (docs/scripting/okay_api.md); the visual-script scene uses the
// engine's own blocks. A scene file that is missing fails the test.
//
// `test_scripting_examples --write-scenes` builds the six scene files with the engine (objects, components and the script files
// of each folder) and saves them with SceneSerializer: the one place they are made, so they never drift from the scripts.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Crafting.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scripting/ScriptVM.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <filesystem>
#include <string>
#include <vector>

using namespace okay;
namespace fs = std::filesystem;

namespace {
constexpr float DT = 1.0f / 60.0f;

double Num(IScriptVM* vm, const char* name) { return vm ? vm->GetGlobal(name).AsFloat() : 0.0; }
bool Flag(IScriptVM* vm, const char* name) { return vm && vm->GetGlobal(name).AsBool(); }

struct ExportedGame {
    Scene scene{"game"};
    fs::path dir, prevCwd;
    bool loaded = false;
    std::string error;
    ExportedGame(const fs::path& src, const std::string& sceneFile, const std::string& tag) {
        if (!fs::is_regular_file(src / sceneFile)) { error = "no scene file " + (src / sceneFile).string() + " (make it with --write-scenes)"; return; }
        dir = fs::temp_directory_path() / ("okay_scripting_example_" + tag);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        fs::copy(src, dir, fs::copy_options::recursive, ec);
        fs::copy_file(dir / sceneFile, dir / "game.okayscene", fs::copy_options::overwrite_existing, ec);   // as an exported game names it
        prevCwd = fs::current_path(ec);
        fs::current_path(dir, ec);
        loaded = SceneSerializer::LoadFromFile(scene, (dir / "game.okayscene").string(), &error);
    }
    ~ExportedGame() {
        std::error_code ec;
        fs::current_path(prevCwd, ec);
        fs::remove_all(dir, ec);
    }
    void Run(int frames, int rightFrames, bool start = true) {
        if (start) scene.Start();
        for (int i = 0; i < frames; ++i) {
            if (i < rightFrames) Input::FeedKeys({Input::KeyRight}); else Input::FeedKeys({});
            scene.Update(DT);
        }
        Input::FeedKeys({});
    }
};

// What the Player of every language scene must have done. `vars` reads a variable of the Player's script.
void CheckPlayerScene(ExportedGame& g, const std::function<double(const char*)>& num, const std::function<bool(const char*)>& flag,
                      const std::function<double(const char*)>& targetNum, const std::string& lang) {
    GameObject* player = g.scene.Find("Player");
    CHECK(player != nullptr);
    if (!player) return;
    const Vec3 p = player->transform->Position();
    std::printf("  %-10s player at (%.2f, %.2f, %.2f), hits %.0f, score %.0f, pings %.0f\n", lang.c_str(), p.x, p.y, p.z,
                num("hits"), num("score"), targetNum("pings"));
    CHECK(num("hits") >= 1);                        // physics: it fell onto the ground
    CHECK(p.y < 1.5f);                             // ...from y = 2
    CHECK(p.x > 0.5f);                             // input: only the Right key moves it right
    CHECK(std::fabs(player->transform->localRotation.w) < 0.9999f);   // it turned
    auto* asm_ = player->GetComponent<AnimStateMachine>();
    CHECK(asm_ && asm_->GetFloat("speed") == 3.0f);   // animation parameter
    GameObject* score = g.scene.Find("Score");
    auto* text = score ? score->GetComponent<TextRenderer>() : nullptr;
    CHECK(text && text->text.rfind("Score: ", 0) == 0 && text->text != "Score: 0");   // UI text
    GameObject* cam = g.scene.Find("Main Camera");
    CHECK(cam && (cam->transform->Position() - Vec3{0, 4, 12}).Magnitude() > 0.05f);    // the camera follows
    CHECK(flag("timer_fired"));                      // timer
    CHECK(targetNum("pings") >= 5);                  // message to Target, handled by its own script
    auto* inv = player->GetComponent<Inventory>();
    CHECK(inv && inv->Count("torch") == 1 && inv->Count("wood") == 1 && inv->Count("cloth") == 0);   // crafting
    CHECK(g.scene.Find("Crate") != nullptr);         // an object from a prefab file
    CHECK(g.scene.Find("Part Floor") != nullptr);    // a scene part added over frames
}

// ---- --write-scenes: the scene files, built with the engine ----
std::string ReadText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
GameObject* Box(Scene& s, const char* name, Vec3 pos, Vec3 size, Color c) {
    GameObject* g = s.CreateGameObject(name);
    g->transform->SetPosition(pos);
    g->transform->localScale = size;
    auto* mr = g->AddComponent<MeshRenderer>();
    mr->mesh = Mesh::FromName("Cube");
    mr->color = c;
    mr->wireframe = false;
    return g;
}
// A script of the folder on an object: its text inside the scene (an exported game needs no script file) and its file name.
void AddScript(GameObject* g, const fs::path& dir, const std::string& lang, const std::string& file) {
    auto* sc = g->AddComponent<ScriptComponent>(lang);
    std::string err;
    if (!sc->LoadSource(ReadText(dir / file), &err)) std::fprintf(stderr, "  %s: %s\n", file.c_str(), err.c_str());
    sc->SetPath(file);
}
void AddGraph(GameObject* g, const fs::path& dir, const std::string& file) {
    auto* vc = g->AddComponent<VisualScriptComponent>();
    std::string err;
    if (!vc->LoadFromText(ReadText(dir / file), &err)) std::fprintf(stderr, "  %s: %s\n", file.c_str(), err.c_str());
    vc->SetPath(file);
}
void AddWorld(Scene& s) {
    GameObject* sun = s.CreateGameObject("Sun");
    sun->transform->localRotation = Quat::Euler({50, -30, 0});
    sun->AddComponent<Light>();
    GameObject* cam = s.CreateGameObject("Main Camera");
    cam->tag = "MainCamera";
    cam->transform->SetPosition({0, 4, 12});
    cam->transform->localRotation = Quat::Euler({-15, 0, 0});
    cam->AddComponent<Camera>();
    GameObject* ground = Box(s, "Ground", {0, -0.5f, 0}, {30, 1, 30}, {0.45f, 0.5f, 0.45f, 1});
    ground->AddComponent<BoxCollider3D>();
}
bool WritePlayerScene(const fs::path& dir, const std::string& lang, const std::string& player, const std::string& target,
                      const std::string& out) {
    Scene s("Scripting example (" + lang + ")");
    AddWorld(s);
    GameObject* p = Box(s, "Player", {0, 2, 0}, {1, 1, 1}, {0.3f, 0.6f, 0.9f, 1});
    p->AddComponent<Rigidbody3D>();
    p->AddComponent<BoxCollider3D>();
    p->AddComponent<AudioSource>()->clipPath = "beep.wav";
    p->AddComponent<AnimStateMachine>();
    p->AddComponent<Inventory>();
    p->AddComponent<Crafting>()->AddRecipe("torch", 1, {{"wood", 1}, {"cloth", 1}});
    GameObject* t = Box(s, "Target", {5, 0.5f, -2}, {1, 1, 1}, {0.9f, 0.4f, 0.3f, 1});
    GameObject* score = s.CreateGameObject("Score");
    score->transform->SetPosition({-4, 4, 0});
    score->AddComponent<TextRenderer>()->text = "Score: 0";
    if (lang == "visual") { AddGraph(p, dir, player); AddGraph(t, dir, target); }
    else { AddScript(p, dir, lang, player); AddScript(t, dir, lang, target); }
    std::string err;
    const bool ok = SceneSerializer::SaveToFile(s, (dir / out).string(), &err);
    std::printf("  wrote %s%s%s\n", (dir / out).string().c_str(), ok ? "" : ": ", err.c_str());
    return ok;
}
bool WriteMixedScene(const fs::path& dir) {
    Scene s("Scripting example (five languages)");
    AddWorld(s);
    struct R { const char* name; const char* lang; const char* file; };
    float x = -6;
    for (const R& r : {R{"Relay OkayScript", "okayscript", "relay.okay"}, R{"Relay Lua", "lua", "relay.lua"},
                       R{"Relay JavaScript", "javascript", "relay.js"}, R{"Relay CSharp", "csharp", "Relay.cs"},
                       R{"Relay Visual", "visual", "relay.okayvs"}}) {
        GameObject* g = Box(s, r.name, {x, 0.5f, 0}, {1, 1, 1}, {0.5f, 0.5f, 0.8f, 1});
        x += 3;
        if (std::strcmp(r.lang, "visual") == 0) AddGraph(g, dir, r.file);
        else AddScript(g, dir, r.lang, r.file);
    }
    std::string err;
    const bool ok = SceneSerializer::SaveToFile(s, (dir / "mixed.okayscene").string(), &err);
    std::printf("  wrote %s%s%s\n", (dir / "mixed.okayscene").string().c_str(), ok ? "" : ": ", err.c_str());
    return ok;
}
// examples/okayscript_async/hopper.okayscene: a cube whose async function hops it one unit a second (design note 74).
bool WriteAsyncScene(const fs::path& dir) {
    Scene s("OkayScript async example (a hopping cube)");
    AddWorld(s);
    GameObject* cube = Box(s, "Hopper", {-2, 0.5f, 0}, {1, 1, 1}, {0.9f, 0.6f, 0.2f, 1});
    AddScript(cube, dir, "okayscript", "hopper.okay");
    std::string err;
    const bool ok = SceneSerializer::SaveToFile(s, (dir / "hopper.okayscene").string(), &err);
    std::printf("  wrote %s%s%s\n", (dir / "hopper.okayscene").string().c_str(), ok ? "" : ": ", err.c_str());
    return ok;
}
int WriteScenes(const fs::path& root) {
    bool ok = true;
    ok &= WritePlayerScene(root / "okayscript", "okayscript", "player.okay", "target.okay", "okayscript.okayscene");
    ok &= WritePlayerScene(root / "lua", "lua", "player.lua", "target.lua", "lua.okayscene");
    ok &= WritePlayerScene(root / "javascript", "javascript", "player.js", "target.js", "javascript.okayscene");
    ok &= WritePlayerScene(root / "csharp", "csharp", "Player.cs", "Target.cs", "csharp.okayscene");
    ok &= WritePlayerScene(root / "visual", "visual", "player.okayvs", "target.okayvs", "visual.okayscene");
    ok &= WriteMixedScene(root / "mixed");
    ok &= WriteAsyncScene(root.parent_path() / "okayscript_async");
    return ok ? 0 : 1;
}
}

int main(int argc, char** argv) {
    const fs::path root = fs::path(OKAY_EXAMPLES_DIR) / "scripting";
    if (argc > 1 && std::strcmp(argv[1], "--write-scenes") == 0) return WriteScenes(root);
    RUN_SUITE("scripting example scenes, run as an exported game (no editor) in every language");
    struct Lang { const char* dir; const char* lang; };
    for (const Lang& l : {Lang{"okayscript", "okayscript"}, Lang{"lua", "lua"}, Lang{"javascript", "javascript"}, Lang{"csharp", "csharp"}}) {
        ExportedGame g(root / l.dir, std::string(l.dir) + ".okayscene", l.dir);
        CHECK(g.loaded);
        if (!g.loaded) { std::fprintf(stderr, "  %s: %s\n", l.dir, g.error.c_str()); continue; }
        GameObject* player = g.scene.Find("Player");
        GameObject* target = g.scene.Find("Target");
        ScriptComponent* ps = player ? player->GetComponent<ScriptComponent>() : nullptr;
        ScriptComponent* ts = target ? target->GetComponent<ScriptComponent>() : nullptr;
        CHECK(ps && ps->VM() && ts && ts->VM());
        if (!ps || !ps->VM() || !ts || !ts->VM()) continue;
        g.scene.Start();
        Input::FeedKeys({Input::KeyRight});
        g.scene.Update(DT);
        auto* au = player->GetComponent<AudioSource>();
        CHECK(au && au->IsPlaying());   // the sound started at on_start
        g.Run(149, 59, false);
        CheckPlayerScene(g, [&](const char* n) { return Num(ps->VM(), n); }, [&](const char* n) { return Flag(ps->VM(), n); },
                         [&](const char* n) { return Num(ts->VM(), n); }, l.dir);
        CHECK(Flag(ps->VM(), "saved") && Flag(ps->VM(), "loaded"));   // save and load
        CHECK(Flag(ps->VM(), "part_loaded"));                          // the asynchronous load's handler ran
    }

    {   // the visual-script scene: the engine's own blocks, always runs
        ExportedGame g(root / "visual", "visual.okayscene", "visual");
        CHECK(g.loaded);
        if (!g.loaded) std::fprintf(stderr, "  visual: %s\n", g.error.c_str());
        GameObject* player = g.scene.Find("Player");
        GameObject* target = g.scene.Find("Target");
        auto* pv = player ? player->GetComponent<VisualScriptComponent>() : nullptr;
        auto* tv = target ? target->GetComponent<VisualScriptComponent>() : nullptr;
        CHECK(pv && tv);
        if (pv && tv) {
            g.scene.Start();
            Input::FeedKeys({Input::KeyRight});
            g.scene.Update(DT);
            auto* au = player->GetComponent<AudioSource>();
            CHECK(au && au->IsPlaying());
            g.Run(149, 59, false);
            auto num = [&](const char* n) { return (double)pv->GetVariable(n).AsFloat(); };
            auto flag = [&](const char* n) { return pv->GetVariable(n).AsBool(); };
            auto tnum = [&](const char* n) { return (double)tv->GetVariable(n).AsFloat(); };
            CheckPlayerScene(g, num, flag, tnum, "visual");
            CHECK(num("restored") == 3.0);   // a value saved and read back
        }
    }

    {   // the five languages together
        ExportedGame g(root / "mixed", "mixed.okayscene", "mixed");
        CHECK(g.loaded);
        if (!g.loaded) std::fprintf(stderr, "  mixed: %s\n", g.error.c_str());
        g.Run(300, 0);   // 5 s: the number goes round the ring several times
        auto got = [&](const char* name) -> double {
            GameObject* o = g.scene.Find(name);
            if (!o) return 0;
            if (auto* sc = o->GetComponent<ScriptComponent>()) return Num(sc->VM(), "got");
            if (auto* vc = o->GetComponent<VisualScriptComponent>()) return vc->GetVariable("got").AsFloat();
            return 0;
        };
        for (const char* n : {"Relay OkayScript", "Relay Lua", "Relay JavaScript", "Relay CSharp", "Relay Visual"}) {
            std::printf("  mixed: %s got %.0f\n", n, got(n));
            CHECK(got(n) >= 3);
        }
    }
    {   // OkayScript async: the cube hops one unit per second of game time, and its Landed event fires each time
        ExportedGame g(root.parent_path() / "okayscript_async", "hopper.okayscene", "okayscript_async");
        CHECK(g.loaded);
        if (!g.loaded) std::fprintf(stderr, "  okayscript_async: %s\n", g.error.c_str());
        GameObject* cube = g.scene.Find("Hopper");
        ScriptComponent* sc = cube ? cube->GetComponent<ScriptComponent>() : nullptr;
        CHECK(sc && sc->VM());
        if (cube && sc && sc->VM()) {
            const float x0 = cube->transform->Position().x;
            g.Run(150, 0);   // 2.5 s: two hops
            std::printf("  okayscript_async: %.0f hops, %.0f landings, x %.2f -> %.2f\n", Num(sc->VM(), "hops"),
                        Num(sc->VM(), "landings"), x0, cube->transform->Position().x);
            CHECK(Num(sc->VM(), "hops") == 2.0);
            CHECK(Num(sc->VM(), "landings") == 2.0);   // the event's handler ran once per landing
            CHECK(std::fabs(cube->transform->Position().x - (x0 + 2.0f)) < 1e-3f);
        }
    }
    TEST_MAIN_RESULT();
}
