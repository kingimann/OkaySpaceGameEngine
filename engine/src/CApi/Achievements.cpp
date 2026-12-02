// Engine C interface, your achievements on this device (okay/CApi/okay.h okay_achievement*): okay::Achievements, the
// achievements.txt that games write when they unlock one and the launcher's Achievements page reads, with its points and level.
// This file only carries its answers across (newest first, marked when pinned to your profile, Profile.cpp). Our own code.
#include "AccountState.hpp"   // okay::capi::PinnedAchievements

#include "okay/Platform/Achievements.hpp"

#include <algorithm>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;

namespace {
std::vector<okay::Achievement>& Mine() {
    static std::vector<okay::Achievement> list;
    return list;
}
}  // namespace

extern "C" {

int okay_achievements_refresh(void) {
    return Guard([] {
        std::vector<okay::Achievement> all = okay::Achievements::All();
        std::stable_sort(all.begin(), all.end(), [](const okay::Achievement& x, const okay::Achievement& y) { return x.when > y.when; });
        Mine() = all;
        return (int)all.size();
    });
}
int okay_achievement_count(void) { return (int)Mine().size(); }
int okay_achievement(int index, okay_achievement_info* out) {
    if (!out || index < 0 || index >= (int)Mine().size()) return Fail(OKAY_ERR_ARGUMENT, "no such achievement");
    const okay::Achievement& a = Mine()[(std::size_t)index];
    const std::vector<std::string>& pins = okay::capi::PinnedAchievements();
    out->id = a.id.c_str(); out->label = a.label.c_str(); out->when = a.when; out->points = a.points;
    out->pinned = std::find(pins.begin(), pins.end(), a.id) != pins.end() ? 1 : 0;
    return OKAY_OK;
}
int okay_achievement_points(void) { return okay::Achievements::TotalPoints(Mine()); }
int okay_achievement_level(void) { return okay::Achievements::Level(okay_achievement_points()) + 1; }
float okay_achievement_level_progress(void) { return okay::Achievements::LevelProgress(okay_achievement_points()); }
int okay_achievement_unlock(const char* id, const char* label, int points) {
    return Guard([&] {
        if (!id || !*id) return Fail(OKAY_ERR_ARGUMENT, "an achievement needs an id");
        return okay::Achievements::Unlock(id, label ? label : "", points) ? 1 : 0;
    });
}

}  // extern "C"
