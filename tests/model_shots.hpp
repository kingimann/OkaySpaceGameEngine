#pragma once
// Pictures of a model from a test, for people to look at (never compared): with OKAY_SHOT_DIR set, the corner and front
// views in model.views' picture look, as <dir>/<name>_corner.png and <name>_front.png. Shared by the modeling tests (the
// automation driver, the recipe, curve and constraint tests); engine only, so tests without the editor use it too.
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Render/Mesh.hpp"
#include <cstdlib>
#include <string>

namespace modeltest {
inline const char* ShotDir() { const char* d = std::getenv("OKAY_SHOT_DIR"); return d && *d ? d : nullptr; }
inline void SaveViews(const okay::Mesh& m, const std::string& name) {
    const char* dir = ShotDir();
    if (!dir) return;
    using namespace okay::modeling;
    ViewModel(m, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_corner.png");
    ViewModel(m, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(std::string(dir) + "/" + name + "_front.png");
}
} // namespace modeltest
