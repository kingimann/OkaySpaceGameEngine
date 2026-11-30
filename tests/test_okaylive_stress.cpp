// OkayLive round 1: a stress run. 100,000 chat messages from a simulated crowd go through the whole hub (de-dup,
// moderation, viewer table, parser, cooldowns, listeners); then 100,000 hostile random messages go through the parser.
// Checks that every bounded store stays inside its cap and that the run is fast. Written for this engine.
#include "test_framework.hpp"
#include "okay/Core/Rng.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Stream/SimProvider.hpp"
#include "okay/Stream/StreamHub.hpp"
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#if defined(__linux__)
#include <sys/resource.h>
#endif

using namespace okay::stream;

int main() {
    RUN_SUITE("okaylive stress: 100k messages through the hub");
    {
        HubOptions opt;
        opt.maxViewers = 2000;
        opt.idleTimeout = 30.0;
        opt.dedupWindow = 4096;
        StreamHub hub(opt);
        CommandSpec jump; jump.name = "jump"; jump.viewerCooldown = 2.0;
        CommandSpec join; join.name = "join";
        CommandSpec vote; vote.name = "vote"; vote.cooldown = 0.5;
        hub.Commands().Add(jump);
        hub.Commands().Add(join);
        hub.Commands().Add(vote);
        hub.Moderation().AddBannedWord("badword");
        hub.Moderation().Ignore("viewer7");
        auto& sim = static_cast<SimProvider&>(hub.AddProvider(std::make_unique<SimProvider>(2026)));
        CrowdSpec c;
        c.viewers = 5000;
        c.start = 0.0;
        c.duration = 200.0;
        c.messagesPerSecond = 500.0;   // 100,000 messages
        c.texts = {"!jump", "!join", "!vote 1", "!vote 2 now", "hello there", "badword lol", "!unknown", "\"!jump\"",
                   "!JUMP high", "gg"};
        CHECK(sim.AddCrowd(c) == 100000);

        std::uint64_t commands = 0, chats = 0, joins = 0, leaves = 0, maxTable = 0;
        hub.On("*", [&](const EngineEvent& e) {
            if (e.name == "command") ++commands;
            else if (e.name == "chat") ++chats;
            else if (e.name == "join") ++joins;
            else if (e.name == "leave") ++leaves;
        });
        hub.ConnectAll({}, 0.0);
        const auto t0 = std::chrono::steady_clock::now();
        for (int frame = 0; frame <= 210 * 60; ++frame) {
            hub.Poll(frame / 60.0);
            if (hub.Viewers().Size() > maxTable) maxTable = hub.Viewers().Size();
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  100k messages: %.3f s, %llu chat, %llu commands, %llu joins, %llu leaves, table peak %llu\n", secs,
                    (unsigned long long)chats, (unsigned long long)commands, (unsigned long long)joins,
                    (unsigned long long)leaves, (unsigned long long)maxTable);
        CHECK(sim.Queued() == 0);
        CHECK(hub.EventsIn() == 100000 + 2);   // every message plus the two connect statuses
        const std::uint64_t ignored = hub.DropCount(DropReason::Ignored);
        CHECK(ignored > 0 && chats + ignored == 100000);   // "Hide" mode: every message not ignored shows as chat
        // The global cap (20 a second, burst 40) holds the crowd's ~45,000 commands to about 20 x 200 s.
        CHECK(commands > 3000 && commands <= 20 * 210 + 40);
        CHECK(hub.DropCount(DropReason::GlobalCap) > 10000);
        CHECK(hub.DropCount(DropReason::ViewerCooldown) + hub.DropCount(DropReason::Cooldown) > 0);
        CHECK(maxTable <= opt.maxViewers);
        CHECK(joins >= leaves && joins - leaves == hub.Viewers().Size());
        CHECK(hub.DropLog().size() <= StreamHub::kMaxDropLog);
        CHECK(secs < 30.0);   // generous for slow CI machines; a Release build takes well under a second here

        // Duplicate floods are bounded too: 20,000 distinct ids remember only the window.
        for (int i = 0; i < 20000; ++i) {
            StreamEvent e = MakeChat(Viewer{"d", "D", 0, ""}, "x", 300.0);
            e.eventId = "id" + std::to_string(i);
            hub.Feed(e, 300.0);
        }
        StreamEvent old = MakeChat(Viewer{"d", "D", 0, ""}, "x", 300.0);
        old.eventId = "id0";   // long out of the window: accepted again
        CHECK(hub.Feed(old, 300.0) > 0);
        StreamEvent recent = old;
        recent.eventId = "id19999";
        CHECK(hub.Feed(recent, 300.0) == 0);
    }

    RUN_SUITE("okaylive stress: 100k hostile messages through the parser");
    {
        okay::Rng rng(77);
        ParseOptions o;
        std::size_t commands = 0;
        bool allValid = true, capsHeld = true;
        double secs = 0.0;
        for (int i = 0; i < 100000; ++i) {
            std::string s;
            const int len = rng.Range(0, 2000);
            if (rng.Range(0, 2) == 0) s = "!";
            for (int k = 0; k < len; ++k) {
                const int pick = rng.Range(0, 10);
                if (pick < 5) s += (char)rng.Range(32, 127);
                else if (pick < 7) s += ' ';
                else if (pick < 8) s += '"';
                else s += (char)rng.Range(0, 256);   // anything, bad UTF-8 and control bytes included
            }
            const auto t0 = std::chrono::steady_clock::now();
            ParsedCommand c = ParseCommand(s, o);
            secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!c.isCommand) continue;
            ++commands;
            if (!okay::utf8::IsValid(c.name) || !okay::utf8::IsValid(c.argText)) allValid = false;
            if (c.args.size() > o.maxArgs || c.argText.size() > o.maxInputBytes) capsHeld = false;
            for (auto& a : c.args) {
                if (a.size() > o.maxArgBytes) capsHeld = false;
                if (!okay::utf8::IsValid(a)) allValid = false;
            }
        }
        std::printf("  100k hostile parses: %.3f s, %zu were commands\n", secs, commands);
        CHECK(commands > 1000);
        CHECK(allValid && capsHeld);
        CHECK(secs < 30.0);
    }
#if defined(__linux__)
    RUN_SUITE("okaylive stress: memory");
    {
        rusage ru{};
        getrusage(RUSAGE_SELF, &ru);
        std::printf("  peak memory: %ld KB\n", (long)ru.ru_maxrss);
        CHECK(ru.ru_maxrss > 0 && ru.ru_maxrss < 256 * 1024);   // the whole run fits in 256 MB
    }
#endif
    TEST_MAIN_RESULT();
}
