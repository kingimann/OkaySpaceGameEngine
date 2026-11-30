#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Net/Packet.hpp"
#include "okay/Net/PlayerInput.hpp"
#include "okay/Net/SecureChannel.hpp"
#include "okay/Net/UdpSocket.hpp"
#include "okay/Components/CharacterController3D.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace okay;

// The session cookie on a plaintext session (docs/online/anticheat.md "Session cookie").
// Without encryption the server knows a player only by its address and port, and anyone
// can forge those on a UDP packet. The cookie the Welcome gave the player proves a packet
// is its own. These tests forge packets from a joined player's address (the server hands
// them over as if they came from there: FeedDatagramAsPeerForTest) with no cookie and with
// a wrong one, and check none of them is applied: inputs (InputCmd), reliable messages,
// direct messages, ready; inputs also against an idle player, whose own inputs cannot crowd
// forged ones out. The real player's own packets still work, with and without encryption,
// and an older client (no cookie on its inputs) still plays.
namespace {
void Nap() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

// Wire numbers (NetworkManagerInternal.hpp).
constexpr std::uint8_t kJoin = 1, kWelcome = 2, kDirectMessage = 7, kReady = 11, kReliableMsg = 14, kInputCmd = 28;
constexpr std::uint64_t kWrongCookie = 0x5A5A1234DEADBEEFull;

void Cookie(net::Packet& p, std::uint64_t c) {
    if (!c) return;
    p.Write(static_cast<std::uint32_t>(c));
    p.Write(static_cast<std::uint32_t>(c >> 32));
}
std::vector<std::uint8_t> Bytes(const net::Packet& p) { return std::vector<std::uint8_t>(p.Data(), p.Data() + p.Size()); }

// One command: forward (+z) at full stick.
std::vector<std::uint8_t> InputCmd(const std::string& pawn, std::uint32_t tick, std::uint32_t seq, std::uint64_t cookie) {
    net::Packet p(kInputCmd);
    p.Write(pawn); p.Write(std::uint8_t(1));
    p.Write(tick); p.Write(seq);
    p.Write(0.0f); p.Write(1.0f); p.Write(0.0f); p.Write(0.0f);
    p.Write(std::uint32_t(0)); p.Write(std::uint32_t(0));
    Cookie(p, cookie);
    return Bytes(p);
}

struct Game {
    Scene hs{"Host"}, as{"A"};
    NetworkManager *host = nullptr, *a = nullptr;
    GameObject* pawnA = nullptr;
    std::string idA;
    PlayerInput inA;
    int chats = 0;

    bool Open(bool encrypt, const std::string& prefab) {
        host = hs.CreateGameObject("Net")->AddComponent<NetworkManager>();
        host->netTickRate = 30.0f;
        host->authoritativeMovement = true;
        host->spawnablePrefabs = {prefab};
        host->maxMessagesPerSecond = 0;
        host->interpolationRate = 0.0f;
        host->encryption = encrypt;
        host->SetMessageHandler([this](const NetworkManager::NetMessage& m) { if (m.channel == "chat") ++chats; });
        if (!host->StartServer(0)) return false;
        a = as.CreateGameObject("Net")->AddComponent<NetworkManager>();
        a->interpolationRate = 0.0f;
        a->encryption = encrypt;
        if (!a->StartClient("127.0.0.1", host->ServerPort())) return false;
        hs.Start(); as.Start();
        for (int i = 0; i < 300 && !a->Joined(); ++i) Pump(1);
        if (!a->Joined()) return false;
        pawnA = a->SpawnOwned(prefab, Vec3(0.0f, 0.0f, 0.0f));
        if (!pawnA) return false;
        idA = pawnA->GetComponent<NetworkSync>()->netId;
        a->SetPawn(pawnA);
        a->SetInputSource([this] { return inA; });
        Pump(30);
        return true;
    }
    void Pump(int frames) {
        for (int i = 0; i < frames; ++i) { hs.Update(1.0f / 30.0f); as.Update(1.0f / 30.0f); Nap(); }
    }
    Vec3 HostPos() const {
        for (const auto& g : hs.Objects())
            if (auto* ns = g->GetComponent<NetworkSync>(); ns && ns->netId == idA && g->transform) return g->transform->localPosition;
        return Vec3(-999.0f, -999.0f, -999.0f);
    }
    // Forged packets from A's address, one a frame, for `frames` frames.
    int ForgeInputs(int frames, std::uint64_t cookie, std::uint32_t& seq) {
        int sent = 0;
        for (int i = 0; i < frames; ++i) {
            const auto b = InputCmd(idA, host->NetTick(), ++seq, cookie);
            if (host->FeedDatagramAsPeerForTest(a->LocalId(), b.data(), b.size())) ++sent;
            Pump(1);
        }
        return sent;
    }
    void Forge(const net::Packet& p) {
        const auto b = Bytes(p);
        CHECK(host->FeedDatagramAsPeerForTest(a->LocalId(), b.data(), b.size()));
        Pump(2);
    }
};

void SpoofedInputsDoNotMove(bool encrypt, const std::string& prefab) {
    Game g;
    CHECK(g.Open(encrypt, prefab));
    CHECK(g.host->AuthoritativeMovement() && g.a->AuthoritativeMovement());
    CHECK(g.a->Encrypted() == encrypt);
    const Vec3 start = g.HostPos();
    CHECK(start.x > -900.0f);
    const std::uint32_t dropsBefore = g.host->CookieDrops();

    // Forged inputs from A's address: no cookie, then a wrong one. Two seconds of full
    // forward each would move the pawn ~10 units if the server took them.
    std::uint32_t seq = 100000;
    const int noCookie = g.ForgeInputs(60, 0, seq);
    const int wrong = g.ForgeInputs(60, kWrongCookie, seq);
    CHECK(noCookie == 60 && wrong == 60);
    g.Pump(10);
    const Vec3 after = g.HostPos();
    const float spoofMoved = std::fabs(after.z - start.z) + std::fabs(after.x - start.x);
    CHECK(spoofMoved < 0.05f);
    if (spoofMoved >= 0.05f) std::cerr << "  (forged inputs moved the pawn " << spoofMoved << " units, encrypt=" << encrypt << ")\n";
    if (!encrypt) {
        // Plaintext: each forged packet was refused for its cookie, and counted.
        CHECK(g.host->CookieDrops() - dropsBefore == 120u);
    } else {
        // Encrypted: plaintext from a keyed player's address is dropped before any cookie check.
        CHECK(g.host->CookieDrops() == dropsBefore);
    }

    // The real player's own inputs still move it, by the server's simulation.
    g.inA.move = Vec2(0.0f, 1.0f);
    g.Pump(60);
    g.inA.move = Vec2(0.0f, 0.0f);
    g.Pump(20);
    const float realMoved = g.HostPos().z - after.z;
    CHECK(realMoved > 8.0f && realMoved < 10.6f);
    if (!(realMoved > 8.0f && realMoved < 10.6f)) std::cerr << "  (real inputs moved the pawn " << realMoved << ", encrypt=" << encrypt << ")\n";
    CHECK(g.a->Joined() && !g.a->WasKicked());

    // Reliable messages, direct messages and ready, forged the same way: none applied.
    const std::uint32_t d0 = g.host->CookieDrops();
    for (std::uint64_t c : {std::uint64_t(0), kWrongCookie}) {
        net::Packet rel(kReliableMsg); rel.Write(std::uint32_t(900000 + (c ? 1 : 0))); rel.Write(std::string("chat")); rel.Write(std::string("forged")); Cookie(rel, c);
        g.Forge(rel);
        net::Packet dm(kDirectMessage); dm.Write(std::uint32_t(0)); dm.Write(g.host->LocalId()); dm.Write(std::string("chat")); dm.Write(std::string("forged")); Cookie(dm, c);
        g.Forge(dm);
        net::Packet rd(kReady); rd.Write(std::uint8_t(1)); Cookie(rd, c);
        g.Forge(rd);
    }
    g.Pump(10);
    CHECK(g.chats == 0);
    CHECK(g.host->ReadyCount() == 0);
    if (!encrypt) CHECK(g.host->CookieDrops() - d0 == 6u);
    // ...and A's own do arrive.
    g.a->SendReliable("chat", "real reliable");
    g.a->SendTo(g.host->LocalId(), "chat", "real direct");
    g.a->SetReady(true);
    g.Pump(20);
    CHECK(g.chats == 2);
    CHECK(g.host->ReadyCount() == 1);
    if (!encrypt) CHECK(g.host->CookieDrops() - d0 == 6u);   // nothing of A's own was refused
}

// The same forged inputs against a player that sends no inputs of its own (it is idle, or
// has not taken its character yet). Above, the real player's own inputs fill the server's
// input queue and push forged ones out, so the pawn would barely move even if the server
// took them; here nothing competes, and only the cookie check keeps the pawn still.
void SpoofedInputsIdlePlayer() {
    Scene hs{"Host"}, as{"A"};
    auto* host = hs.CreateGameObject("Net")->AddComponent<NetworkManager>();
    host->netTickRate = 30.0f;
    host->authoritativeMovement = true;
    host->maxMessagesPerSecond = 0;
    host->interpolationRate = 0.0f;
    host->encryption = false;
    CHECK(host->StartServer(0));
    auto* a = as.CreateGameObject("Net")->AddComponent<NetworkManager>();
    a->interpolationRate = 0.0f;
    a->encryption = false;
    CHECK(a->StartClient("127.0.0.1", host->ServerPort()));
    hs.Start(); as.Start();
    auto pump = [&](int frames) { for (int i = 0; i < frames; ++i) { hs.Update(1.0f / 30.0f); as.Update(1.0f / 30.0f); Nap(); } };
    for (int i = 0; i < 300 && !a->Joined(); ++i) pump(1);
    CHECK(a->Joined());
    pump(30);
    // A's character on the server, as its spawn would make it: "sp/<A's id>/1".
    const std::string pawn = "sp/" + std::to_string(a->LocalId()) + "/1";
    GameObject* body = hs.CreateGameObject("IdlePawn");
    auto* cc = body->AddComponent<CharacterController3D>();
    cc->speed = 5.0f; cc->canJump = false; cc->fallResetY = 0.0f; cc->driveAnimation = false;
    host->RegisterSync(pawn, body->transform, false);
    const Vec3 start = body->transform->localPosition;
    const std::uint32_t dropsBefore = host->CookieDrops();
    std::uint32_t seq = 0;
    int sent = 0;
    for (int i = 0; i < 120; ++i) {   // 60 without a cookie, 60 with a wrong one: 4 s of full forward (~20 units if taken)
        const auto b = InputCmd(pawn, host->NetTick(), ++seq, i < 60 ? 0 : kWrongCookie);
        if (host->FeedDatagramAsPeerForTest(a->LocalId(), b.data(), b.size())) ++sent;
        pump(1);
    }
    pump(10);
    const Vec3 end = body->transform->localPosition;
    const float moved = std::fabs(end.z - start.z) + std::fabs(end.x - start.x);
    CHECK(sent == 120);
    CHECK(moved < 0.05f);
    if (moved >= 0.05f) std::cerr << "  (forged inputs moved an idle player's pawn " << moved << " units)\n";
    CHECK(host->CookieDrops() - dropsBefore == 120u);
    CHECK(a->Joined() && !a->WasKicked());
    a->Stop();
    host->Stop();
}

// An older client: its Join has no capability byte and its inputs no cookie. The server
// still takes its inputs (it cannot do better for it) and still gives it a cookie.
void OlderClientStillPlays() {
    Scene hs{"Host"};
    auto* host = hs.CreateGameObject("Net")->AddComponent<NetworkManager>();
    host->netTickRate = 30.0f;
    host->authoritativeMovement = true;
    host->maxMessagesPerSecond = 0;
    host->interpolationRate = 0.0f;
    host->encryption = false;
    CHECK(host->StartServer(0));
    hs.Start();
    net::UdpSocket sock;
    CHECK(sock.Open() && sock.Bind(0));
    const net::Endpoint to{0x7F000001u, host->ServerPort()};
    {
        net::Packet j(kJoin);
        j.Write(std::string("Old")); j.Write(std::string()); j.Write(std::string()); j.Write(std::string()); j.Write(std::string());
        sock.SendTo(to, j.Data(), j.Size());
    }
    std::uint32_t id = 0;
    bool gotCookie = false;
    for (int i = 0; i < 300 && id == 0; ++i) {
        hs.Update(1.0f / 30.0f); Nap();
        std::uint8_t buf[2048]; net::Endpoint from; int n;
        while ((n = sock.RecvFrom(buf, sizeof buf, from)) > 0) {
            net::Packet p(buf, (std::size_t)n);
            if (p.ReadU8() != kWelcome) continue;
            id = p.ReadU32();
            p.ReadString(); p.ReadString(); p.ReadString();
            const std::uint8_t flags = p.ReadU8();
            gotCookie = p.Ok() && (flags & 16);
        }
    }
    CHECK(id != 0);
    CHECK(gotCookie);
    const std::string pawn = "sp/" + std::to_string(id) + "/1";
    GameObject* body = hs.CreateGameObject("OldPawn");
    auto* cc = body->AddComponent<CharacterController3D>();
    cc->speed = 5.0f; cc->canJump = false; cc->fallResetY = 0.0f; cc->driveAnimation = false;
    host->RegisterSync(pawn, body->transform, false);
    const Vec3 start = body->transform->localPosition;
    std::uint32_t seq = 0;
    for (int i = 0; i < 45; ++i) {
        const auto b = InputCmd(pawn, host->NetTick(), ++seq, 0);
        sock.SendTo(to, b.data(), b.size());
        hs.Update(1.0f / 30.0f); Nap();
    }
    for (int i = 0; i < 10; ++i) { hs.Update(1.0f / 30.0f); Nap(); }
    const float moved = body->transform->localPosition.z - start.z;
    CHECK(moved > 4.0f);
    if (!(moved > 4.0f)) std::cerr << "  (an older client's inputs moved its pawn " << moved << ")\n";
    CHECK(host->CookieDrops() == 0u);
    host->Stop();
}
} // namespace

int main() {
    RUN_SUITE("net_cookie_spoof");
    auto sink = Log::sink;
    Log::sink = [](Log::Level, const std::string&) {};

    const std::string prefab = "okay_cookie_pawn.okayprefab";
    {
        Scene t("T");
        GameObject* p = t.CreateGameObject("Pawn");
        auto* cc = p->AddComponent<CharacterController3D>();
        cc->speed = 5.0f; cc->canJump = false; cc->fallResetY = 0.0f; cc->driveAnimation = false;
        CHECK(SceneSerializer::SaveObjectToFile(*p, prefab));
    }

    SpoofedInputsDoNotMove(/*encrypt=*/false, prefab);
    if (net::SecureChannel::Available()) SpoofedInputsDoNotMove(/*encrypt=*/true, prefab);
    else std::cout << "  (built without encryption: the encrypted case was not run)\n";
    SpoofedInputsIdlePlayer();
    OlderClientStillPlays();

    std::remove(prefab.c_str());
    Log::sink = sink;
    TEST_MAIN_RESULT();
}
