// The editor's preview framing (editor/PreviewFraming.hpp): the centre and radius its model and prefab thumbnails and the
// Animation preview aim at, and the near clip. Moved out of editor/main.cpp in round 8 so it can be tested; the values are worked
// out by hand below (a box's half diagonal, a frustum's half width).
#include "test_framework.hpp"
#include "PreviewFraming.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Render/Mesh.hpp"
#include <cmath>

using namespace okay;

static bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

int main() {
    RUN_SUITE("preview framing: a box as a sphere");
    {
        const oked::Framing f = oked::FrameBox(Bounds::FromMinMax({0, 0, 0}, {2, 2, 2}));
        CHECK(Near(f.center.x, 1) && Near(f.center.y, 1) && Near(f.center.z, 1));
        CHECK(Near(f.radius, std::sqrt(3.0f)));                       // half the diagonal of a 2 m cube
        const oked::Framing flat = oked::FrameBox(Bounds::FromMinMax({1, 1, 1}, {1, 1, 1}));
        CHECK(Near(flat.radius, 0.001f));                             // a point is still framed by its own (tiny) size
    }

    RUN_SUITE("preview framing: a 2 cm model under a 100x parent is framed by its world size");
    {
        Scene sc("framing");
        GameObject* root = sc.CreateGameObject("Root");
        root->transform->localScale = {0.01f, 0.01f, 0.01f};           // an import's centimetre fix on the parent
        GameObject* cube = sc.CreateGameObject("Cube");
        cube->transform->SetParent(root->transform, false);
        cube->transform->localPosition = {300, 0, 0};                  // 3 m to the right in the parent's centimetres
        cube->transform->localScale = {2, 2, 2};
        cube->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);   // 2 cm across after the parent's scale
        GameObject* light = sc.CreateGameObject("Lamp");                // nothing to draw: it must not pull the frame off the cube
        light->transform->SetParent(root->transform, false);
        light->transform->localPosition = {-5000, 0, 0};
        light->AddComponent<Light>();
        const oked::Framing f = oked::FrameObject(root);
        CHECK(Near(f.center.x, 3.0f, 1e-3f) && Near(f.center.y, 0.0f, 1e-3f));
        CHECK(Near(f.radius, std::sqrt(3.0f) * 0.01f, 1e-4f));          // half the diagonal of a 2 cm cube
    }

    RUN_SUITE("preview framing: nothing drawn, framed by the pivots");
    {
        Scene sc("pivots");
        GameObject* root = sc.CreateGameObject("Empty");
        GameObject* a = sc.CreateGameObject("A"); a->transform->SetParent(root->transform, false); a->transform->localPosition = {2, 0, 0};
        const oked::Framing f = oked::FrameObject(root);
        CHECK(Near(f.center.x, 1.0f) && Near(f.center.y, 0.0f));      // the mean of (0,0,0) and (2,0,0)
        CHECK(Near(f.radius, 1.3f));                                    // 1 to each pivot, plus 0.3
        const oked::Framing lone = oked::FramePivots({}, {4, 5, 6});
        CHECK(Near(lone.center.y, 5.0f) && Near(lone.radius, 1.0f));
        CHECK(Near(oked::FramePivots({{0, 0, 0}}, {}).radius, 0.5f));   // one pivot: the smallest reach
        CHECK(Near(oked::FrameObject(nullptr).radius, 1.0f));
    }

    RUN_SUITE("preview framing: the thumbnail camera sees the whole sphere; the near clip");
    {
        const float halfView = oked::kThumbDistanceRadii * std::tan(oked::kThumbFovDegrees * 0.5f * 3.14159265f / 180.0f);
        CHECK(halfView > 1.0f && halfView < 1.2f);                      // 1.09 radii either side: the sphere fits with a small margin
        CHECK(Near(oked::FramedNearClip(0.01f, 0.03f), 0.0005f));      // a 2 cm model: as close as the clip goes
        CHECK(Near(oked::FramedNearClip(10.0f, 30.0f), 0.05f));        // a large one: capped for depth precision
        CHECK(Near(oked::FramedNearClip(0.2f, 0.6f), 0.01f));          // in between: 5% of the radius
    }
    TEST_MAIN_RESULT();
}
