#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Render/Culling.hpp"
#include <cmath>
#include <cstring>

using namespace okay;

int main() {
    RUN_SUITE("frustum_culling");

    // A camera at z=5 looking at the origin, 60 degree FOV.
    Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(Vec3{0, 0, 5}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    Frustum f = Frustum::FromVP(vp);
    CHECK(f.SphereVisible({0, 0, 0}, 0.5f));          // in front
    CHECK(!f.SphereVisible({0, 0, 10}, 0.5f));        // behind the camera
    CHECK(!f.SphereVisible({20, 0, 0}, 0.5f));        // far off to the side
    CHECK(!f.SphereVisible({0, 0, -60}, 0.5f));       // beyond the far plane
    CHECK(f.SphereVisible({3.2f, 0, 0}, 0.5f));       // straddling the right edge (half-width at z=0 is ~2.9)
    CHECK(f.SphereVisible({20, 0, 0}, 18.0f));        // big enough to reach in

    Scene s("cull");
    GameObject* a = s.CreateGameObject("Seen");
    auto* ma = a->AddComponent<MeshRenderer>(); ma->mesh = Mesh::Cube();
    GameObject* b = s.CreateGameObject("Off");
    auto* mb = b->AddComponent<MeshRenderer>(); mb->mesh = Mesh::Cube();
    b->transform->localPosition = {30, 0, 0};
    CHECK(!CulledByFrustum(f, a, ma));
    CHECK(CulledByFrustum(f, b, mb));
    // A huge scale makes the far cube reach the view.
    b->transform->localScale = {50, 50, 50};
    CHECK(!CulledByFrustum(f, b, mb));
    // Bounds follow edits to the mesh (moved vertices, same array).
    b->transform->localScale = {1, 1, 1};
    for (auto& v : mb->mesh.vertices) v.x -= 30.0f;   // the geometry now sits at the origin
    CHECK(!CulledByFrustum(f, b, mb));
    // Off switch.
    for (auto& v : mb->mesh.vertices) v.x += 60.0f;
    CHECK(CulledByFrustum(f, b, mb));
    FrustumCullingEnabled() = false;
    CHECK(!CulledByFrustum(f, b, mb));
    FrustumCullingEnabled() = true;

    // Skinned: the sphere follows the bones, not the bind pose.
    GameObject* body = s.CreateGameObject("Body");
    GameObject* bone = s.CreateGameObject("Bone");
    auto* mr = body->AddComponent<MeshRenderer>(); mr->mesh = Mesh::Cube();
    auto* sm = body->AddComponent<SkinnedMesh>();
    sm->bind = mr->mesh; sm->joints = {bone->transform};
    sm->jointIdx.assign(mr->mesh.vertices.size(), {0, 0, 0, 0});
    sm->jointWt.assign(mr->mesh.vertices.size(), {1, 0, 0, 0});
    bone->transform->localPosition = {0, 0, 0};
    CHECK(!CulledByFrustum(f, body, mr));
    bone->transform->localPosition = {40, 0, 0};       // the animation carried it away
    CHECK(CulledByFrustum(f, body, mr));

    // The cached local box (MeshLocalBox): Mesh::Bounds' values without reading every vertex each time it is asked.
    {
        Mesh m = Mesh::Sphere(1.5f);
        Vec3 lo, hi, clo, chi;
        m.Bounds(lo, hi);
        MeshLocalBox(m, clo, chi);
        CHECK(std::memcmp(&lo, &clo, sizeof lo) == 0 && std::memcmp(&hi, &chi, sizeof hi) == 0);
        Vec3 c; float r;
        MeshLocalSphere(m, c, r);                       // the same cache entry gives the sphere
        CHECK(std::fabs(r - 1.5f) < 0.05f);
        // A probed vertex moved in place: seen at once.
        m.vertices[0].y += 10.0f;
        m.Bounds(lo, hi);
        MeshLocalBox(m, clo, chi);
        CHECK(std::memcmp(&hi, &chi, sizeof hi) == 0);
        // A vertex no probe looks at moved in place: stale at first (the documented limit), right within 64 lookups.
        const std::size_t odd = m.vertices.size() / 3;
        CHECK(odd != 0 && odd != m.vertices.size() / 2 && odd != m.vertices.size() - 1);
        m.vertices[odd].x -= 25.0f;
        m.Bounds(lo, hi);
        bool right = false;
        int lookups = 0;
        for (; lookups < 70 && !right; ++lookups) {
            MeshLocalBox(m, clo, chi);
            right = std::memcmp(&lo, &clo, sizeof lo) == 0;
        }
        CHECK(right && lookups <= 64);
        // A new vertex array (the usual edit: the mesh is rebuilt): seen at once.
        m = Mesh::Cube(3.0f);
        m.Bounds(lo, hi);
        MeshLocalBox(m, clo, chi);
        CHECK(std::memcmp(&lo, &clo, sizeof lo) == 0 && std::memcmp(&hi, &chi, sizeof hi) == 0);
        Mesh none;
        MeshLocalBox(none, clo, chi);
        CHECK(clo.x == 0.0f && chi.x == 0.0f);
    }

    TEST_MAIN_RESULT();
}
