// OkayLive round 1: the per-viewer table (okay/Stream/ViewerTable.hpp): join, idle timeout, maximum count, the game's
// data. Written for this engine.
#include "test_framework.hpp"
#include "okay/Stream/ViewerTable.hpp"
#include <string>
#include <vector>

using namespace okay::stream;

namespace {
Viewer V(const std::string& id, const std::string& name, Roles r = RoleNone) { return Viewer{id, name, r, ""}; }
} // namespace

int main() {
    RUN_SUITE("okaylive viewers: join and touch");
    {
        ViewerTable t;
        bool joined = false;
        ViewerEntry* a = t.Touch(Platform::Twitch, V("1", "Ann"), "Ann", 10.0, joined);
        CHECK(a && joined && a->handle == 1 && a->firstSeen == 10.0 && a->lastSeen == 10.0);
        CHECK(a->key == "twitch:1" && a->platform == Platform::Twitch);
        a->data["score"] = "5";
        a->object = 42;
        ViewerEntry* again = t.Touch(Platform::Twitch, V("1", "Annie", RoleVip), "Annie", 12.0, joined);
        CHECK(!joined && again->handle == 1 && again->displayName == "Annie" && again->roles == RoleVip);
        CHECK(again->firstSeen == 10.0 && again->lastSeen == 12.0 && again->data["score"] == "5" && again->object == 42);
        // The same id on another platform is another viewer.
        ViewerEntry* other = t.Touch(Platform::YouTube, V("1", "Ann"), "Ann", 12.0, joined);
        CHECK(joined && other->handle == 2);
        CHECK(t.Size() == 2);
        CHECK(t.FindHandle(1) && t.FindHandle(1)->displayName == "Annie");
        CHECK(t.Find("youtube:1") && !t.FindHandle(99));
        // A clock stepping back does not make anyone older.
        t.Touch(Platform::Twitch, V("1", "Annie"), "Annie", 5.0, joined);
        CHECK(t.FindHandle(1)->lastSeen == 12.0);
        CHECK((t.Handles() == std::vector<std::uint32_t>{1, 2}));
    }

    RUN_SUITE("okaylive viewers: idle timeout");
    {
        ViewerTable t;
        bool j = false;
        t.Touch(Platform::Simulator, V("a", "a"), "a", 0.0, j);
        t.Touch(Platform::Simulator, V("b", "b"), "b", 10.0, j);
        t.Touch(Platform::Simulator, V("c", "c"), "c", 20.0, j);
        CHECK(t.ExpireIdle(1000.0, 0.0).empty());          // 0 = never
        CHECK(t.ExpireIdle(59.9, 60.0).empty());
        auto gone = t.ExpireIdle(60.0, 60.0);               // exactly 60 s idle: leaves
        CHECK(gone.size() == 1 && gone[0].displayName == "a");
        t.Touch(Platform::Simulator, V("b", "b"), "b", 65.0, j);   // b speaks again: stays
        gone = t.ExpireIdle(100.0, 60.0);
        CHECK(gone.size() == 1 && gone[0].displayName == "c");
        CHECK(t.Size() == 1 && t.FindHandle(2));
        gone = t.ExpireIdle(1000.0, 60.0);
        CHECK(gone.size() == 1 && gone[0].handle == 2 && t.Size() == 0);
        // A viewer who comes back after leaving gets a new handle (handles are never reused).
        ViewerEntry* back = t.Touch(Platform::Simulator, V("a", "a"), "a", 1001.0, j);
        CHECK(j && back->handle == 4 && back->data.empty());
    }

    RUN_SUITE("okaylive viewers: maximum count");
    {
        ViewerTable t;
        t.maxViewers = 3;
        bool j = false;
        std::vector<ViewerEntry> evicted;
        t.Touch(Platform::Simulator, V("a", "a"), "a", 1.0, j, &evicted);
        t.Touch(Platform::Simulator, V("b", "b"), "b", 2.0, j, &evicted);
        t.Touch(Platform::Simulator, V("c", "c"), "c", 3.0, j, &evicted);
        t.Touch(Platform::Simulator, V("a", "a"), "a", 4.0, j, &evicted);   // a is now the most recent
        CHECK(evicted.empty());
        t.Touch(Platform::Simulator, V("d", "d"), "d", 5.0, j, &evicted);
        CHECK(j && evicted.size() == 1 && evicted[0].displayName == "b");   // the one idle the longest leaves
        CHECK(t.Size() == 3 && !t.Find("simulator:b"));
        t.maxViewers = 0;
        CHECK(t.Touch(Platform::Simulator, V("e", "e"), "e", 6.0, j) == nullptr && !j);
    }

    RUN_SUITE("okaylive viewers: remove and clear");
    {
        ViewerTable t;
        bool j = false;
        for (int i = 0; i < 5; ++i) t.Touch(Platform::Simulator, V(std::to_string(i), "v"), "v", i, j);
        ViewerEntry removed;
        CHECK(t.Remove(3, &removed) && removed.handle == 3);
        CHECK(!t.Remove(3));
        auto all = t.Clear();
        CHECK(all.size() == 4 && all[0].handle == 1 && all[3].handle == 5);   // in join order
        CHECK(t.Size() == 0 && t.ExpireIdle(1e9, 1.0).empty());
        // A viewer with no id is told apart by name.
        t.Touch(Platform::Simulator, V("", "x"), "x", 0, j);
        CHECK(j && t.Find("simulator:name:x"));
    }

    RUN_SUITE("okaylive viewers: many viewers stay fast and bounded");
    {
        ViewerTable t;
        t.maxViewers = 1000;
        bool j = false;
        std::vector<ViewerEntry> ev;
        std::size_t evictedTotal = 0;
        for (int i = 0; i < 50000; ++i) {
            ev.clear();
            t.Touch(Platform::Simulator, V(std::to_string(i % 3000), "v"), "v", i * 0.01, j, &ev);
            evictedTotal += ev.size();
        }
        CHECK(t.Size() == 1000);
        CHECK(evictedTotal > 0);
        auto gone = t.ExpireIdle(500.0, 1.0);
        CHECK(t.Size() + gone.size() == 1000);
    }
    TEST_MAIN_RESULT();
}
