// Project cloud sync's scene merge hook (okay::projectsync::SceneMergeHook, okay/Platform/ProjectSync.hpp) on the engine's
// real SceneMerge: changes to different objects merge and the result is taken; the same field changed differently on both
// sides is refused, so the sync keeps both copies instead. The sync itself is tested in tests/test_mobile_backend.cpp.
#include "test_framework.hpp"
#include "okay/Platform/ProjectSync.hpp"

#include <string>

/// Two objects; `player` and `enemy` are their x positions.
static std::string Scene(const std::string& player, const std::string& enemy) {
    return "okayscene 3\nname \"Level\"\n"
           "gameobject 0 \"Player\"\n  guid \"a1\"\n  active 1\n  parent -1\n  transform " + player + " 0 0 0 0 0 1 1 1 1\nend\n"
           "gameobject 1 \"Enemy\"\n  guid \"a2\"\n  active 1\n  parent -1\n  transform " + enemy + " 0 0 0 0 0 1 1 1 1\nend\n";
}

int main() {
    RUN_SUITE("scene merge hook");
    const okay::projectsync::MergeFn merge = okay::projectsync::SceneMergeHook();
    std::string out;
    CHECK(merge(Scene("0", "0"), Scene("5", "0"), Scene("0", "7"), out));
    CHECK(out.find("transform 5 0 0") != std::string::npos && out.find("transform 7 0 0") != std::string::npos);
    out = "untouched";
    CHECK(!merge(Scene("0", "0"), Scene("5", "0"), Scene("6", "0"), out));
    CHECK(out == "untouched");
    CHECK(!merge("", "not a scene", "also not", out));
    TEST_MAIN_RESULT();
}
