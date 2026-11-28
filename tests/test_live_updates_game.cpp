// Live Updates where the engine meets it (feature map 18.11, docs/design/live_updates.md): the shared script table's LiveUpdate.* /
// live_update_* entries over okay/Core/LiveUpdates.hpp, the scene-load hook the exported game uses to apply a version at a loading
// moment, SceneManager::SetScenePath, and the multiplayer join refusing peers whose game or content versions do not fit
// (NetworkManager::LiveVersions over shared/ContentPolicy.hpp CheckCompat), on real loopback sockets. The download / apply logic itself
// is tested in test_content_delivery ("live game" suites). Not built for Windows (uses <thread> for the loopback waits).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Core/LiveUpdates.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scene/SceneManager.hpp"
#include "ContentPolicy.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace okay;
namespace fs = std::filesystem;

namespace {
vs::VsValue Call(const char* name, std::vector<vs::VsValue> args = {}) {
    const ScriptApiEntry* e = FindScriptApi(name);
    if (!e) return vs::VsValue();
    bool warned = false;
    return CallScriptApiDynamic(*e, nullptr, args, &warned);
}

struct Peer {
    Scene scene;
    NetworkManager* nm = nullptr;
    explicit Peer(const char* n) : scene(n) {
        nm = scene.CreateGameObject("Net")->AddComponent<NetworkManager>();
        nm->SetLocalAvatar(scene.CreateGameObject("Me")->transform, 'P');
        Scene* sc = &scene;
        nm->SetRemoteFactory([sc](std::uint32_t id, char) { return sc->CreateGameObject("R" + std::to_string(id)); });
    }
};

NetworkManager::LiveVersions V(const char* game, std::uint64_t content, std::uint64_t behind = 0) {
    NetworkManager::LiveVersions v; v.enabled = true; v.game = game; v.content = content; v.contentBehind = behind;
    return v;
}

// One server, one client; returns "" when the client joined, else the refusal it got.
std::string Join(const NetworkManager::LiveVersions& server, const NetworkManager::LiveVersions& client) {
    Peer s("S");
    s.nm->liveVersions = server;
    if (!s.nm->StartServer(0)) return "server did not start";
    s.scene.Start();
    Peer c("C");
    c.nm->liveVersions = client;
    c.nm->StartClient("127.0.0.1", s.nm->ServerPort());
    c.scene.Start();
    for (int i = 0; i < 200; ++i) {
        s.scene.Update(0.02f); c.scene.Update(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (c.nm->Joined() || c.nm->JoinRejected()) break;
    }
    if (c.nm->Joined()) return std::string();
    return c.nm->JoinRejected() ? c.nm->JoinRejectReason() : std::string("no answer");
}
}  // namespace

int main() {
    {
        RUN_SUITE("live updates: the shared script table");
        liveupdates::Current() = liveupdates::Hooks();
        // no hooks (the editor, a game without a content source): everything says "off" and gives the fallback
        CHECK(Call("live_update_status").AsString() == "off");
        CHECK(Call("live_update_version").AsFloat() == 0.0f && Call("live_update_progress").AsFloat() == 1.0f);
        CHECK(Call("live_config", {vs::VsValue("game.speed"), vs::VsValue("7")}).AsString() == "7");
        CHECK(Call("live_config_number", {vs::VsValue("game.speed"), vs::VsValue(2.5f)}).AsFloat() == 2.5f);
        CHECK(!Call("live_feature", {vs::VsValue("event.x"), vs::VsValue(false)}).AsBool());
        CHECK(!Call("live_update_apply_now").AsBool());
        // the typed language and Visual Script see the same entries under LiveUpdate.*
        const ScriptApiEntry* e = FindScriptApi("live_update_apply_now");
        CHECK(e && e->typedType == "LiveUpdate" && e->typedName == "ApplyPending");
        e = FindScriptApi("live_feature");
        CHECK(e && e->typedType == "LiveUpdate" && e->typedName == "IsOn" && e->pure);
        e = FindScriptApi("live_update_status");
        CHECK(e && e->kind == ScriptApiKind::StaticProperty && e->typedName == "status");
        CHECK(ScriptApiDuplicateCount() == 0);
        // hooks set (what the exported game does): the calls reach them
        bool applied = false, checked = false, inMatch = false;
        liveupdates::Hooks& h = liveupdates::Current();
        h.state = [] { return std::string("ready"); };
        h.progress = [] { return 0.25f; };
        h.version = [] { return 4.0; };
        h.pending = [] { return 5.0; };
        h.applyNow = [&] { applied = true; return true; };
        h.checkNow = [&] { checked = true; };
        h.setInMatch = [&](bool m) { inMatch = m; };
        h.value = [](const std::string& k, const std::string& fb) { return k == "game.speed" ? std::string("12.5") : k == "bad" ? std::string("x1") : fb; };
        h.isOn = [](const std::string& k, bool fb) { return k == "event.x" ? true : fb; };
        CHECK(Call("live_update_status").AsString() == "ready" && Call("live_update_progress").AsFloat() == 0.25f);
        CHECK(Call("live_update_version").AsFloat() == 4.0f && Call("live_update_pending").AsFloat() == 5.0f);
        CHECK(Call("live_update_apply_now").AsFloat() == 1.0f && applied);   // OkayScript gets yes / no as 1 / 0
        Call("live_update_check"); CHECK(checked);
        Call("live_update_set_in_match", {vs::VsValue(true)}); CHECK(inMatch);
        CHECK(Call("live_config", {vs::VsValue("game.speed")}).AsString() == "12.5");
        CHECK(Call("live_config_number", {vs::VsValue("game.speed"), vs::VsValue(1.0f)}).AsFloat() == 12.5f);
        CHECK(Call("live_config_number", {vs::VsValue("bad"), vs::VsValue(3.0f)}).AsFloat() == 3.0f);   // not a number: the fallback
        CHECK(Call("live_feature", {vs::VsValue("event.x")}).AsFloat() == 1.0f);
        liveupdates::Current() = liveupdates::Hooks();
    }
    {
        RUN_SUITE("live updates: a scene load can be re-pointed at a newer content version");
        const fs::path dir = fs::temp_directory_path() / ("okay_live_scene_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(dir / "v1"); fs::create_directories(dir / "v2");
        Scene a("A"); a.CreateGameObject("OldThing");
        Scene b("B"); b.CreateGameObject("NewThing");
        CHECK(SceneSerializer::SaveToFile(a, (dir / "v1" / "level.okayscene").string()));
        CHECK(SceneSerializer::SaveToFile(b, (dir / "v2" / "level.okayscene").string()));
        SceneManager::ClearScenes();
        const int idx = SceneManager::AddScene((dir / "v1" / "level.okayscene").string());
        std::string seen;
        Scene::BeforeFileLoad() = [&](const std::string& p) { seen = p; return (dir / "v2" / "level.okayscene").string(); };
        Scene game("Game");
        CHECK(SceneManager::LoadScene(game, idx));
        game.Update(0.016f);
        CHECK(seen == (dir / "v1" / "level.okayscene").string());
        CHECK(game.Find("NewThing") && !game.Find("OldThing") && SceneManager::ActiveIndex() == idx);
        // the build list entry follows the new version, keeping its index and the active scene
        CHECK(SceneManager::SetScenePath(idx, (dir / "v2" / "level.okayscene").string()) && SceneManager::Scenes()[idx] == (dir / "v2" / "level.okayscene").string());
        CHECK(SceneManager::ActiveIndex() == idx && !SceneManager::SetScenePath(99, "x"));
        Scene::BeforeFileLoad() = nullptr;
        SceneManager::ClearScenes();
        std::error_code ec; fs::remove_all(dir, ec);
    }
    {
        RUN_SUITE("live updates: the version line peers send");
        okaycontent::PeerVersions p; p.game = "1.4.2"; p.content = 7; p.protocol = 3; p.minProtocol = 2;
        okaycontent::CompatRules r; r.game = okaycontent::CompatRules::Game::SameMajorMinor; r.contentBehind = 1; r.allowClientAhead = true;
        okaycontent::PeerVersions q; okaycontent::CompatRules rq;
        CHECK(okaycontent::DecodePeerVersions(okaycontent::EncodePeerVersions(p, r), q, rq));
        CHECK(q.game == "1.4.2" && q.content == 7 && q.protocol == 3 && q.minProtocol == 2 && rq.game == r.game && rq.contentBehind == 1 && rq.allowClientAhead);
        CHECK(!okaycontent::DecodePeerVersions("okay-live-versions 1 1.0 x 1 0 exact 0 0", q, rq));
        CHECK(!okaycontent::DecodePeerVersions("okay-live-versions 2 1.0 1 1 0 exact 0 0", q, rq));
        CHECK(!okaycontent::DecodePeerVersions("okay-live-versions 1 1.0 1 1 0 loose 0 0", q, rq));
        CHECK(!okaycontent::DecodePeerVersions("", q, rq));
    }
    {
        RUN_SUITE("live updates: multiplayer joins refuse incompatible versions");
        CHECK(Join(V("1.2.0", 5), V("1.2.0", 5)).empty());                         // same game, same content: in
        const std::string oldContent = Join(V("1.2.0", 6), V("1.2.0", 5));
        CHECK(oldContent.find("newer content") != std::string::npos && oldContent.find("Update the content") != std::string::npos);
        CHECK(Join(V("1.2.0", 6, 1), V("1.2.0", 5)).empty());                      // the server allows one version behind
        CHECK(Join(V("1.2.0", 5), V("1.2.0", 6)).find("This game has newer content") != std::string::npos);
        const std::string oldGame = Join(V("1.3.0", 5), V("1.2.0", 5));
        CHECK(oldGame.find("game version 1.3.0") != std::string::npos && oldGame.find("Update the game") != std::string::npos);
        NetworkManager::LiveVersions proto = V("1.2.0", 5); proto.protocol = 1;
        NetworkManager::LiveVersions srvProto = V("1.2.0", 5); srvProto.protocol = 3; srvProto.minProtocol = 2;
        CHECK(Join(srvProto, proto).find("network protocol") != std::string::npos);
        // a checking server refuses a client that says nothing; with both off, joins are as before
        CHECK(Join(V("1.2.0", 5), NetworkManager::LiveVersions()).find("does not say") != std::string::npos);
        CHECK(Join(NetworkManager::LiveVersions(), NetworkManager::LiveVersions()).empty());
        CHECK(Join(NetworkManager::LiveVersions(), V("1.2.0", 5)).empty());       // an older server: nothing to check against
        // the program-wide default is what a manager without its own versions reports (the exported game sets it)
        NetworkManager::SetDefaultLiveVersions(V("1.2.0", 4));
        CHECK(Join(V("1.2.0", 5), NetworkManager::LiveVersions()).find("newer content") != std::string::npos);
        NetworkManager::SetDefaultLiveVersions(NetworkManager::LiveVersions());
    }
    TEST_MAIN_RESULT();
}
