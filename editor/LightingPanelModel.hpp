#pragma once
// The Lighting window's rule for renderer caveats (editor/main.cpp DrawSceneSettings; UI round 18, owner 2026-12-09:
// "lighting tabs UI needs to be fixed"). Before, every switch that some renderer ignores showed a grey sentence naming
// Direct3D 11, Direct3D 12, OpenGL and the software renderer, whichever of them was drawing. Now a caveat shows only
// while it applies to the renderer that draws the views. Plain logic, no UI: unit tested (tests/test_lighting_panel_model.cpp).
// Written from our own renderer table (okay/Render/RendererFeatures.hpp) and docs/rendering/okay_renderer.md.
#include "okay/Render/RendererFeatures.hpp"

namespace oked::lighting {

/// What draws the editor's 3D views.
enum class ViewsBy {
    GraphicsCard,   // OkayRenderer on a graphics card: draws every switch the window's notes are about
    Software,       // the software renderer: OkayRenderer's fallback, or the old one with the GPU view switched off
    OldRenderers,   // one of the old GPU renderers (OKAY_RENDERER=legacy), which of them is not known here
};

/// `okayRendererWanted`: okay::okr::RendererWanted(). `started`: a view has asked for OkayRenderer already; until then it is
/// taken to be on a graphics card (its first choice). `onSoftware`: the started renderer fell back to the software one.
/// `oldGpuView`: with the old renderers, the editor's GPU view is on.
inline ViewsBy ViewsDrawnBy(bool okayRendererWanted, bool started, bool onSoftware, bool oldGpuView) {
    if (!okayRendererWanted) return oldGpuView ? ViewsBy::OldRenderers : ViewsBy::Software;
    return started && onSoftware ? ViewsBy::Software : ViewsBy::GraphicsCard;
}

/// Which caveat a row shows.
enum class Note {
    None,           // the renderer in use draws it: say nothing
    Software,       // the software renderer is drawing and does not draw this: one plain line
    OldRenderers,   // an old GPU renderer is drawing: its own note (okay::FeatureGapNote), when it has one
};

inline Note NoteFor(ViewsBy by, okay::RenderFeature feature) {
    const int f = static_cast<int>(feature);
    if (f < 0 || f >= static_cast<int>(okay::RenderFeature::Count)) return Note::None;
    switch (by) {
        case ViewsBy::GraphicsCard: return Note::None;
        case ViewsBy::Software:
            return okay::RendererSupports(feature, okay::RenderBackend::Software) == okay::FeatureSupport::Yes ? Note::None : Note::Software;
        case ViewsBy::OldRenderers: {
            const char* note = okay::FeatureGapNote(feature);
            return note && note[0] ? Note::OldRenderers : Note::None;
        }
    }
    return Note::None;
}

} // namespace oked::lighting
