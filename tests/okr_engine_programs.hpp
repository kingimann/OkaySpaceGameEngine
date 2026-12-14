#pragma once
// The engine's vertex / fragment programs (assets/shaders/okr) every OkayRenderer shader test compiles: one list, so a new
// program is added once (the compute programs, cull, volfog and cluster, are checked on their own in test_okr_shaders).
#include <string>
#include <vector>

namespace okrtest {
inline const std::vector<std::string>& EnginePrograms() {
    static const std::vector<std::string> k = {"clear", "ui", "shadow", "shadow_cutout", "lit", "post", "sky", "particles",
                                               "lineardepth", "contactshadow", "envlight", "motion", "taa", "ssr", "volfog_atlas",
                                               "volfog_apply", "gtao", "ssrblur", "atmosphere", "clouds", "flare"};
    return k;
}
} // namespace okrtest
