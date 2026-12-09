// The Lighting window's rules (editor UI round 18, owner 2026-12-09: "lighting tabs UI needs to be fixed").
//  1. editor/LightingPanelModel.hpp: a renderer's caveat shows only while it applies to the renderer that draws the views.
//  2. The window's source (editor/main.cpp, OKAY_SOURCE_DIR): its rows are the Inspector's form (labels in a column on the left),
//     its sections the Inspector's quiet headers, the scene's UI font is no longer there (it is in the UI Theme window), the old
//     developer sentences are gone, and every setting it had is still drawn.
// Written from our own code (okay/Render/RendererFeatures.hpp and the window itself).
#include "LightingPanelModel.hpp"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
using namespace oked::lighting;
using okay::RenderFeature;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

static std::string ReadAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}
// The text of one function: from `head` to the next line that starts with '}'.
static std::string Body(const std::string& src, const std::string& head) {
    const std::size_t a = src.find(head);
    if (a == std::string::npos) return std::string();
    const std::size_t b = src.find("\n}\n", a);
    return src.substr(a, b == std::string::npos ? std::string::npos : b - a);
}
static int Count(const std::string& s, const std::string& what) {
    int n = 0;
    for (std::size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
    return n;
}

int main() {
    // ---- 1. which renderer draws the views ----
    CHECK(ViewsDrawnBy(true, false, false, true) == ViewsBy::GraphicsCard);    // OkayRenderer, not started yet: its first choice
    CHECK(ViewsDrawnBy(true, true, false, true) == ViewsBy::GraphicsCard);
    CHECK(ViewsDrawnBy(true, true, true, true) == ViewsBy::Software);          // it fell back to the software renderer
    CHECK(ViewsDrawnBy(true, false, true, true) == ViewsBy::GraphicsCard);     // "on software" means nothing before it started
    CHECK(ViewsDrawnBy(false, false, false, true) == ViewsBy::OldRenderers);   // OKAY_RENDERER=legacy, GPU view on
    CHECK(ViewsDrawnBy(false, true, true, false) == ViewsBy::Software);        // legacy with the GPU view switched off

    // ---- a caveat only while it applies ----
    for (int f = 0; f < static_cast<int>(RenderFeature::Count); ++f)           // OkayRenderer on a graphics card: never
        CHECK(NoteFor(ViewsBy::GraphicsCard, static_cast<RenderFeature>(f)) == Note::None);
    // the software renderer: only what it does not draw (the table's Software column)
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::ProceduralSkyDetail) == Note::Software);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::FilmicLighting) == Note::Software);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::SunShadowCascades) == Note::None);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::BuildSsao) == Note::None);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::BuildBloom) == Note::None);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::LightShapes) == Note::None);
    CHECK(NoteFor(ViewsBy::Software, RenderFeature::PerPixelLighting) == Note::None);
    for (int f = 0; f < static_cast<int>(RenderFeature::Count); ++f) {
        const RenderFeature rf = static_cast<RenderFeature>(f);
        const bool drawn = okay::RendererSupports(rf, okay::RenderBackend::Software) == okay::FeatureSupport::Yes;
        CHECK((NoteFor(ViewsBy::Software, rf) == Note::None) == drawn);
    }
    // the old renderers: their own note when they have one, nothing when every one of them draws it
    CHECK(NoteFor(ViewsBy::OldRenderers, RenderFeature::SunShadowCascades) == Note::OldRenderers);
    CHECK(NoteFor(ViewsBy::OldRenderers, RenderFeature::BuildSsao) == Note::OldRenderers);
    CHECK(NoteFor(ViewsBy::OldRenderers, RenderFeature::Fog) == Note::None);
    CHECK(NoteFor(ViewsBy::OldRenderers, RenderFeature::VignetteAmount) == Note::None);
    // out of range: nothing (FeatureGapNote's table must not be read past its end)
    CHECK(NoteFor(ViewsBy::OldRenderers, RenderFeature::Count) == Note::None);
    CHECK(NoteFor(ViewsBy::Software, static_cast<RenderFeature>(-1)) == Note::None);

#ifdef OKAY_SOURCE_DIR
    // ---- 2. the window's source ----
    const std::string src = ReadAll(std::string(OKAY_SOURCE_DIR) + "/editor/main.cpp");
    CHECK(!src.empty());
    const std::string win = Body(src, "void DrawSceneSettings(EditorState& ed) {");
    CHECK(!win.empty());
    // the Inspector's rows, and as many ends as starts
    CHECK(Count(win, "oked::PushInspectorForm()") >= 2 && Count(win, "oked::PushInspectorForm()") == Count(win, "oked::PopInspectorForm()"));
    // no filled header bar: every section goes through LightSection (the Inspector's quiet header); none is a bare CollapsingHeader
    CHECK(Count(win, "ImGui::CollapsingHeader(") == 0);
    CHECK(Count(Body(src, "static bool LightSection("), "PushCalmHeaderColors()") == 1);
    // what is saved with the scene and what is this editor's is said in plain words, once each
    CHECK(Count(win, "SectionHeader(\"This scene\")") == 1 && Count(win, "SectionHeader(\"This editor only\")") == 1);
    // the scene's UI font and UI quality left the Lighting window for the UI Theme window, and are drawn exactly once
    CHECK(src.find("CollapsingHeader(\"UI Font\")") == std::string::npos);
    CHECK(Count(src, "scene().uiFont") == 0 && Count(src, "scene().uiQuality") == 0);
    const std::string theme = ReadAll(std::string(OKAY_SOURCE_DIR) + "/editor/UIRuntimeTools.cpp");
    CHECK(Count(theme, "scene.uiFont") == 1 && Count(theme, "&scene.uiQuality") == 1);
    // the developer sentences the owner saw are gone
    for (const char* gone : {"Process-wide editor switches", "Per-pixel lighting (Phong)\"", "Rendering (Lighting & Post FX)", "Debug View (Scene only)",
                             "Environment (Sky & Light)", "\"%.1f tx\""})
        CHECK(Body(src, "static void LightingEditorQuality()").find(gone) == std::string::npos && win.find(gone) == std::string::npos);
    // every setting the window had is still drawn (the same variables; nothing was dropped on the way)
    const std::size_t from = src.find("// ---- The Lighting window ----"), to = src.find("void DrawSceneSettings(EditorState& ed) {");
    CHECK(from != std::string::npos && to != std::string::npos && from < to);
    const std::string all = from < to ? src.substr(from, to - from) + win : std::string();
    for (const char* v : {"prs.autoBrightness", "okay::ClassicLighting()", "probeSpacing", "pg.enabled", "pg.realtime", "&rs.skybox", "rs.skyTop", "rs.skyHorizon",
                          "rs.skyBottom", "&rs.skyHorizonPos", "&rs.skySun)", "&rs.skySunX", "&rs.skySunSize", "rs.skySunColor", "&rs.skyStars", "&rs.skyStarDensity",
                          "&rs.skyStarBright", "&rs.ambient,", "rs.ambientMode", "&rs.ambientSkyTint", "okay::SceneLightBake", "okay::ClearSceneLightBake",
                          "&rs.skyMode", "&rs.skySunDisc", "&rs.skySunHalo", "&rs.skyHaze", "&rs.skyAtmosphere", "&rs.skySunStrength", "rs.skyGroundAlbedo",
                          "&rs.cloudCover", "&rs.cloudDensity", "&rs.cloudSpeed", "&rs.cloudScale", "&rs.fog)", "&rs.fogMode", "&rs.fogMatchSky", "rs.fogColor",
                          "&rs.fogStart", "&rs.fogEnd", "&rs.fogDensity", "&rs.fogHeight", "&rs.fogFalloff", "&w.preset", "&w.intensity", "&w.fade", "&w.wind.x",
                          "w.thunderSound", "oked::DrawWindSettingsSection(ed)", "oked::DrawPostProcessOkayUI(pm, pin)", "&g_renderScale", "&PerPixelLighting()",
                          "&ShadowsEnabled()", "&ShadowSoftness()", "&ShadowDistance()", "&ShadowCascades()", "ShadowMapResolution() =", "&SSAOEnabled()",
                          "&SSAORadius()", "&SSAOStrength()", "&RimLightEnabled()", "&RimStrength()", "&RimPower()", "&BloomEnabled()", "&BloomThreshold()",
                          "&BloomIntensity()", "&ToneMapEnabled()", "&Exposure()", "&FXAAEnabled()", "&ColorGradeEnabled()", "&Brightness()", "&Contrast()",
                          "&Saturation()", "&Vignette()", "&Gamma()", "oked::DrawRendererSwitches()", "&g_showGrid", "&g_sceneSkybox", "&g_showColliders",
                          "&g_physDebug)", "&g_physDebugRays", "&g_showGizmos", "&g_wireframeAll", "&g_showWorldAxes", "&g_view.camHud", "&g_editorFov",
                          "&g_editorNear", "g_captureScene = true"}) {
        if (all.find(v) == std::string::npos) std::printf("  the Lighting window no longer draws %s\n", v);
        CHECK(all.find(v) != std::string::npos);
    }
#endif
    if (fails) { std::printf("%d check(s) failed\n", fails); return 1; }
    std::printf("lighting_panel_model: all checks passed\n");
    return 0;
}
