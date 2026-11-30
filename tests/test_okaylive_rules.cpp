// OkayLive round 1: cooldowns (fake clock), roles and permissions, rate limits, the ignore list and banned words
// (okay/Stream/StreamCommands.hpp, StreamModeration.hpp). Written for this engine.
#include "test_framework.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Stream/StreamCommands.hpp"
#include "okay/Stream/StreamModeration.hpp"
#include <string>

using namespace okay::stream;

namespace {
std::string U8(char32_t cp) { std::string s; okay::utf8::Append(s, cp); return s; }
CommandVerdict Run(CommandBook& b, const std::string& text, Roles roles, ViewerCommandState& v, double now,
                   std::string* canon = nullptr) {
    return b.Check(ParseCommand(text), roles, v, now, canon);
}
} // namespace

int main() {
    RUN_SUITE("okaylive rules: registry and aliases");
    {
        CommandBook b;
        CHECK(!b.Add(CommandSpec{}));                      // no name
        CommandSpec sp; sp.name = "has space";
        CHECK(!b.Add(sp));
        CommandSpec jump; jump.name = "Jump"; jump.aliases = {"J", "hop", "jump"};
        CHECK(b.Add(jump));
        CHECK(b.Size() == 1);
        CHECK(b.Find("jump") && b.Find("JUMP") && b.Find("j") && b.Find("Hop"));
        CHECK(b.Find("jump")->name == "jump");
        CHECK(b.Find("jump")->aliases.size() == 2);       // the alias equal to the name is dropped
        CHECK(!b.Find("fly"));
        ViewerCommandState v;
        std::string canon;
        CHECK(Run(b, "!HOP", RoleNone, v, 0.0, &canon) == CommandVerdict::Accepted && canon == "jump");
        CHECK(Run(b, "!fly", RoleNone, v, 0.0) == CommandVerdict::Unknown);
        CHECK(b.Check(ParseCommand("hello"), RoleNone, v, 0.0) == CommandVerdict::Unknown);
        jump.cooldown = 5.0;
        CHECK(b.Add(jump) && b.Size() == 1 && b.Find("j")->cooldown == 5.0);   // re-adding replaces
        CHECK(b.Remove("JUMP") && b.Size() == 0 && !b.Find("j"));
        CHECK(!b.Remove("jump"));
    }

    RUN_SUITE("okaylive rules: roles and permissions");
    {
        CHECK(Allowed(Permission::Everyone, RoleNone));
        CHECK(!Allowed(Permission::Subscriber, RoleNone) && Allowed(Permission::Subscriber, RoleSubscriber));
        CHECK(Allowed(Permission::Subscriber, RoleModerator));   // higher roles include lower ones
        CHECK(!Allowed(Permission::Vip, RoleSubscriber) && Allowed(Permission::Vip, RoleVip));
        CHECK(!Allowed(Permission::Moderator, RoleVip | RoleSubscriber) && Allowed(Permission::Moderator, RoleModerator));
        CHECK(Allowed(Permission::Moderator, RoleBroadcaster));
        CHECK(!Allowed(Permission::Broadcaster, RoleModerator) && Allowed(Permission::Broadcaster, RoleBroadcaster));

        CommandBook b;
        CommandSpec reset; reset.name = "reset"; reset.permission = Permission::Moderator;
        CommandSpec end; end.name = "end"; end.permission = Permission::Broadcaster;
        b.Add(reset); b.Add(end);
        ViewerCommandState v;
        CHECK(Run(b, "!reset", RoleNone, v, 0) == CommandVerdict::NotPermitted);
        CHECK(Run(b, "!reset", RoleVip, v, 0) == CommandVerdict::NotPermitted);
        CHECK(Run(b, "!reset", RoleModerator, v, 0) == CommandVerdict::Accepted);
        CHECK(Run(b, "!end", RoleModerator, v, 0) == CommandVerdict::NotPermitted);
        CHECK(Run(b, "!end", RoleBroadcaster, v, 0) == CommandVerdict::Accepted);
    }

    RUN_SUITE("okaylive rules: cooldowns on a fake clock");
    {
        CommandBook b;
        b.limits.viewerMaxInWindow = 0;   // only cooldowns here
        b.limits.globalPerSecond = 0;
        CommandSpec boss; boss.name = "boss"; boss.cooldown = 10.0;
        CommandSpec jump; jump.name = "jump"; jump.viewerCooldown = 2.0;
        b.Add(boss); b.Add(jump);
        ViewerCommandState alice, bob;
        double t = 100.0;
        CHECK(Run(b, "!boss", RoleNone, alice, t) == CommandVerdict::Accepted);
        CHECK(Run(b, "!boss", RoleNone, bob, t + 1) == CommandVerdict::Cooldown);    // for everyone
        CHECK(Run(b, "!boss", RoleNone, alice, t + 9.99) == CommandVerdict::Cooldown);
        CHECK(Run(b, "!boss", RoleNone, bob, t + 10.0) == CommandVerdict::Accepted);  // exactly 10 s later
        CHECK(Run(b, "!boss", RoleNone, alice, t + 15) == CommandVerdict::Cooldown);  // the blocked try did not restart it
        CHECK(Run(b, "!boss", RoleNone, alice, t + 20) == CommandVerdict::Accepted);

        CHECK(Run(b, "!jump", RoleNone, alice, t) == CommandVerdict::Accepted);
        CHECK(Run(b, "!jump", RoleNone, bob, t) == CommandVerdict::Accepted);           // per viewer: bob is free
        CHECK(Run(b, "!jump", RoleNone, alice, t + 1.5) == CommandVerdict::ViewerCooldown);
        CHECK(Run(b, "!jump", RoleNone, alice, t + 2.0) == CommandVerdict::Accepted);

        // Mods are held by cooldowns unless the command lets them skip.
        ViewerCommandState mod;
        CHECK(Run(b, "!boss", RoleModerator, mod, t + 21) == CommandVerdict::Cooldown);
        boss.modsSkipCooldowns = true;
        b.Add(boss);
        CHECK(Run(b, "!boss", RoleModerator, mod, t + 21) == CommandVerdict::Accepted);
        CHECK(Run(b, "!boss", RoleNone, alice, t + 22) == CommandVerdict::Cooldown);   // the mod's use counts for everyone
        b.ResetCooldowns();
        CHECK(Run(b, "!boss", RoleNone, alice, t + 22) == CommandVerdict::Accepted);
        // A clock that steps back does not unlock or crash anything.
        CHECK(Run(b, "!boss", RoleNone, bob, t) == CommandVerdict::Cooldown);
    }

    RUN_SUITE("okaylive rules: per-viewer rate limit and global cap");
    {
        CommandBook b;
        b.limits.globalPerSecond = 0;
        b.limits.viewerMaxInWindow = 3;
        b.limits.viewerWindow = 10.0;
        CommandSpec any; any.name = "go";
        b.Add(any);
        ViewerCommandState v, w, m;
        CHECK(Run(b, "!go", RoleNone, v, 0) == CommandVerdict::Accepted);
        CHECK(Run(b, "!go", RoleNone, v, 1) == CommandVerdict::Accepted);
        CHECK(Run(b, "!go", RoleNone, v, 2) == CommandVerdict::Accepted);
        CHECK(Run(b, "!go", RoleNone, v, 3) == CommandVerdict::ViewerRateLimit);
        CHECK(Run(b, "!go", RoleNone, w, 3) == CommandVerdict::Accepted);   // another viewer is not held
        CHECK(Run(b, "!go", RoleNone, v, 10.0) == CommandVerdict::Accepted);   // the use at 0 has left the window
        CHECK(v.recent.size() == 3);
        for (int i = 0; i < 10; ++i) CHECK(Run(b, "!go", RoleModerator, m, 5) == CommandVerdict::Accepted);   // staff not limited

        CommandBook g;
        g.limits.viewerMaxInWindow = 0;
        g.limits.globalPerSecond = 5;
        g.limits.globalBurst = 5;
        g.Add(any);
        int ok = 0;
        for (int i = 0; i < 20; ++i) {
            ViewerCommandState fresh;
            if (Run(g, "!go", RoleNone, fresh, 50.0) == CommandVerdict::Accepted) ++ok;
        }
        CHECK(ok == 5);   // a raid of 20 commands in one instant: only the burst goes through
        ViewerCommandState x;
        CHECK(Run(g, "!go", RoleNone, x, 50.1) == CommandVerdict::GlobalCap);
        CHECK(Run(g, "!go", RoleNone, x, 50.25) == CommandVerdict::Accepted);   // 0.25 s at 5/s refilled one
        CHECK(Run(g, "!go", RoleBroadcaster, x, 50.25) == CommandVerdict::Accepted);   // staff skip the cap
        CHECK(std::string(VerdictName(CommandVerdict::GlobalCap)) == "global cap");
    }

    RUN_SUITE("okaylive rules: token bucket");
    {
        TokenBucket tb; tb.burst = 2; tb.perSecond = 1;
        CHECK(tb.CanTake(0)); tb.Take(0);
        CHECK(tb.CanTake(0)); tb.Take(0);
        CHECK(!tb.CanTake(0));
        CHECK(!tb.CanTake(0.5));
        CHECK(tb.CanTake(1.0)); tb.Take(1.0);
        CHECK(!tb.CanTake(-100));   // the clock stepping back gives nothing
        CHECK(tb.CanTake(100) && tb.tokens == 2.0);   // never more than the burst
    }

    RUN_SUITE("okaylive rules: ignore list");
    {
        ModerationFilter m;
        m.Ignore("  NightBot ");
        m.Ignore("id-777");
        m.Ignore("   ");
        CHECK(m.IgnoredCount() == 2);
        CHECK(m.IsIgnored(Viewer{"x", "nightbot", 0, ""}));
        CHECK(m.IsIgnored(Viewer{"x", "NIGHTBOT", 0, ""}));
        CHECK(m.IsIgnored(Viewer{"ID-777", "anyone", 0, ""}));
        CHECK(!m.IsIgnored(Viewer{"y", "nightbot2", 0, ""}));
        m.Unignore("nightbot");
        CHECK(!m.IsIgnored(Viewer{"x", "NightBot", 0, ""}));
    }

    RUN_SUITE("okaylive rules: banned words");
    {
        ModerationFilter m;
        CHECK(!m.HasBannedWord("anything"));
        m.AddBannedWord("Badword");
        m.AddBannedWord("badword");   // the same word twice is kept once
        m.AddBannedWord("evil phrase");
        m.AddBannedWord("zz", false);  // anywhere
        m.AddBannedWord("  ");
        CHECK(m.BannedWordCount() == 3);
        CHECK(m.HasBannedWord("you badword"));
        CHECK(m.HasBannedWord("BADWORD!"));
        CHECK(m.HasBannedWord("(badword)"));
        CHECK(!m.HasBannedWord("badwords"));          // whole word: not inside a longer word
        CHECK(!m.HasBannedWord("notbadword"));
        CHECK(m.HasBannedWord("this is an Evil Phrase ok"));
        CHECK(!m.HasBannedWord("evil phrases"));
        CHECK(m.HasBannedWord("pizzazz"));             // the substring entry matches inside words
        // Full-width letters fold to ASCII, so they do not get round the list.
        std::string fw;
        for (char c : std::string("BADWORD")) fw += U8(0xFF21 + (c - 'A'));
        CHECK(m.HasBannedWord("hey " + fw));
        // Greek and Cyrillic words fold too.
        ModerationFilter g;
        g.AddBannedWord(U8(0x03B1) + U8(0x03B2));      // αβ
        CHECK(g.HasBannedWord("x " + U8(0x0391) + U8(0x0392) + " y"));   // ΑΒ
        // A word next to a letter of another script is inside a word (no boundary).
        CHECK(!g.HasBannedWord(U8(0x0391) + U8(0x0392) + U8(0x0393)));
        m.ClearBannedWords();
        CHECK(!m.HasBannedWord("badword"));
    }
    TEST_MAIN_RESULT();
}
