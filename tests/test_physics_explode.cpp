#include "test_framework.hpp"
#include <Okay.hpp>
#include <cmath>

using namespace okay;

// Rigidbody3D::AddExplosionForce shoves a body away from a blast centre with linear
// falloff, and leaves bodies outside the radius untouched.
int main() {
    RUN_SUITE("physics_explode");

    Scene s("X");
    auto* go = s.CreateGameObject("Box");
    go->transform->localPosition = {2.0f, 0.0f, 0.0f};
    auto* rb = go->AddComponent<Rigidbody3D>();
    rb->mass = 1.0f;

    rb->AddExplosionForce(10.0f, {0, 0, 0}, 5.0f);   // dist 2, falloff 0.6 -> impulse 6 along +X
    CHECK(rb->velocity.x > 0.0f);                    // pushed away from the centre
    CHECK(std::fabs(rb->velocity.x - 6.0f) < 1e-3f);
    CHECK(std::fabs(rb->velocity.z) < 1e-5f);

    // A body beyond the radius feels nothing.
    auto* far = s.CreateGameObject("Far");
    far->transform->localPosition = {100.0f, 0.0f, 0.0f};
    auto* rbf = far->AddComponent<Rigidbody3D>();
    rbf->AddExplosionForce(10.0f, {0, 0, 0}, 5.0f);
    CHECK(rbf->velocity.x == 0.0f);

    // upModifier biases the blast upward.
    auto* up = s.CreateGameObject("Up");
    up->transform->localPosition = {1.0f, 0.0f, 0.0f};
    auto* rbu = up->AddComponent<Rigidbody3D>();
    rbu->AddExplosionForce(10.0f, {0, 0, 0}, 5.0f, /*upModifier=*/1.0f);
    CHECK(rbu->velocity.y > 0.0f);                   // popped up

    // Issue #888 finding 105: the up bias tilts the push, it does not make it stronger. A 1 kg box 2 m to the side,
    // force 10, radius 5 (falloff 0.6) leaves at 6 m/s whatever the bias (it was 8.49 m/s with 1 and 18.97 with 3).
    for (float bias : {1.0f, 3.0f}) {
        auto* b = s.CreateGameObject("Bias3D");
        b->transform->localPosition = {2.0f, 0.0f, 0.0f};
        auto* r = b->AddComponent<Rigidbody3D>();
        r->mass = 1.0f;
        r->AddExplosionForce(10.0f, {0, 0, 0}, 5.0f, bias);
        const Vec3 v = r->velocity;
        CHECK(std::fabs(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) - 6.0f) < 1e-3f);
        CHECK(v.y > v.x * (bias - 0.01f));            // tilted up by the bias: (1, bias) before scaling
        auto* b2 = s.CreateGameObject("Bias2D");
        b2->transform->localPosition = {2.0f, 0.0f, 0.0f};
        auto* r2 = b2->AddComponent<Rigidbody2D>();
        r2->mass = 1.0f;
        r2->AddExplosionForce(10.0f, Vec2{0, 0}, 5.0f, bias);
        const Vec2 v2 = r2->velocity;
        CHECK(std::fabs(std::sqrt(v2.x * v2.x + v2.y * v2.y) - 6.0f) < 1e-3f);
        CHECK(v2.y > 0.0f);
    }

    // Terminal fall speed: a freely-falling body's downward velocity clamps to it.
    {
        Scene f("F");
        auto* g = f.CreateGameObject("Faller");
        auto* rb = g->AddComponent<Rigidbody3D>();
        rb->maxFallSpeed = 10.0f;
        for (int i = 0; i < 60; ++i) f.Update(0.1f);   // ~6s of gravity
        CHECK(rb->velocity.y >= -10.0001f);            // never faster than terminal
        CHECK(rb->velocity.y <= -9.0f);                // and it did reach terminal

        // Round-trips through the scene file.
        std::string text = SceneSerializer::Serialize(f);
        Scene b("B");
        CHECK(SceneSerializer::Deserialize(b, text));
        auto* lrb = b.Find("Faller") ? b.Find("Faller")->GetComponent<Rigidbody3D>() : nullptr;
        CHECK(lrb && std::fabs(lrb->maxFallSpeed - 10.0f) < 1e-3f);
    }

    TEST_MAIN_RESULT();
}
