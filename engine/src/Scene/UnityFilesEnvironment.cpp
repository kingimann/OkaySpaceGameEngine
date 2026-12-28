// Unity project import, environment: the Camera part (how the scene is looked at) and the scene's own settings, its
// fog and its light from the sky.
//
// Written from: the observable layout of Unity's text files (a Camera document's `field of view`, `near clip plane`,
// `orthographic` and `m_NormalizedViewPortRect`; the RenderSettings document's `m_Fog`, `m_FogMode`, `m_FogColor`,
// `m_AmbientMode` and `m_SkyboxMaterial`, and the numbers the two modes take). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/Camera.hpp"
#include "okay/Render/LightingPresets.hpp"
#include "okay/Scene/Scene.hpp"

namespace okay::unityfiles::detail {

bool ConvertCamera(Ctx&, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* cam = AddFrom<Camera>(go, b);
    cam->projection = On(b["orthographic"], false) ? Camera::Projection::Orthographic : Camera::Projection::Perspective;
    cam->orthographicSize = (float)b["orthographic size"].Num(5);
    cam->fieldOfView = (float)b["field of view"].Num(60);
    cam->nearClip = (float)b["near clip plane"].Num(0.3);
    cam->farClip = (float)b["far clip plane"].Num(1000);
    const Node& r = b["m_NormalizedViewPortRect"];
    cam->rectX = (float)r["x"].Num(0);
    cam->rectY = (float)r["y"].Num(0);
    cam->rectW = (float)r["width"].Num(1);
    cam->rectH = (float)r["height"].Num(1);
    return true;
}

// The scene's own fog and light from the sky (the RenderSettings document, which belongs to no object).
void ConvertSceneSettings(Ctx& c, const Node& b) {
    Scene::RenderSettings& rs = c.scene->renderSettings;
    if (On(b["m_Fog"], false)) {
        rs.fog = true;
        rs.fogMatchSky = false;
        rs.fogColor = Col(b["m_FogColor"]);
        const int mode = (int)b["m_FogMode"].Num(3);   // 1 linear, 2 exponential, 3 exponential squared
        rs.fogMode = mode == 1 ? Scene::RenderSettings::FogLinear : Scene::RenderSettings::FogExponential;
        rs.fogStart = (float)b["m_LinearFogStart"].Num(0);
        rs.fogEnd = (float)b["m_LinearFogEnd"].Num(300);
        rs.fogDensity = (float)b["m_FogDensity"].Num(0.01);
        if (mode == 3) c.report.Note("exponential squared fog (plain exponential fog is used: check how thick it looks)");
    }
    if (b.Has("m_AmbientMode")) {   // 0 the sky, 1 three colours, 3 one colour
        if ((int)b["m_AmbientMode"].Num(0) == 0) ApplyDefaultSky(rs);   // drawn from the sun, as Unity's default sky is
        else c.report.Note("ambient light set by colour (our default ambient light is used)");
    }
    if (!IsZero(Id(b["m_SkyboxMaterial"])) && b["m_SkyboxMaterial"]["guid"].Str() != kBuiltinExtraGuid)
        c.report.Note("the sky's material (our default sky is used)");
}

}  // namespace okay::unityfiles::detail
