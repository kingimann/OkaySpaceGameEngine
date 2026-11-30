#pragma once
// Baking a scene's lighting into its meshes (the Scene settings' "Bake Lighting" and "Clear Bake" buttons, and the
// automation commands light.bake / light.clear_bake). The per-face kernel is BakeFaceLighting (Lightmap.hpp); this is
// the scene pass around it, moved out of the editor's main.cpp so the button and the command run one copy of it.
//
// It works a few objects at a time (Step), so a long bake can run between editor frames; nothing in the scene changes
// until Apply, which writes every finished object's face colours at once (one undo step for the caller). Objects that
// were deleted in the meantime are skipped. Our own code.
#include <cstddef>
#include <string>
#include <vector>

namespace okay {

class Scene;

class SceneLightBake {
public:
    SceneLightBake();
    ~SceneLightBake();
    SceneLightBake(const SceneLightBake&) = delete;
    SceneLightBake& operator=(const SceneLightBake&) = delete;
    /// Gather the scene's lights and the shadow-casting triangles (every active, enabled, solid mesh renderer's display
    /// mesh in world space). Returns how many objects there are to bake.
    int Begin(Scene& scene);
    /// Bake up to `maxObjects` more objects (into copies; the scene is untouched). True when every object is done.
    bool Step(int maxObjects = 1);
    int Total() const;
    int Done() const;
    /// Write the baked face colours into the objects that still exist and mark their renderers unlit. Returns how many.
    int Apply(Scene& scene);

private:
    struct Impl;
    Impl* m;
};

/// Remove baked face colours from every mesh renderer and give them real-time lighting back. Returns how many.
int ClearSceneLightBake(Scene& scene);

} // namespace okay
