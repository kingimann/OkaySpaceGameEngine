#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Animation/AnimationCurve.hpp"
#include "okay/Animation/AnimationClip.hpp"
#include "okay/Components/ModelAnimator.hpp"
#include <cmath>

using namespace okay;

// Playback quality of imported animation:
//  * smooth curves pass THROUGH dense keys (mocap) instead of easing to a stop
//    at every key (the old smoothstep-per-segment made motion stutter);
//  * every bone track of a model clip spans the whole clip, so a bone whose
//    keys end early holds its last value instead of looping on its own.
int main() {
    RUN_SUITE("anim_playback");

    // A steady ramp sampled every frame: the smooth curve should move at a
    // steady speed right at a key (no stop), and match the linear value.
    AnimationCurve ramp;
    for (int i = 0; i <= 30; ++i) ramp.AddKey(i / 30.0f, (float)i);
    const float h = 0.002f, k = 10.0f / 30.0f;
    const float speedAtKey = (ramp.Evaluate(k + h) - ramp.Evaluate(k - h)) / (2.0f * h);
    CHECK(std::fabs(speedAtKey - 30.0f) < 1.0f);            // ~30 units/s, not ~0
    CHECK(std::fabs(ramp.Evaluate(0.5f + 1.0f / 60.0f) - 15.5f) < 0.05f);

    // Two keys still ease in and out exactly like before.
    AnimationCurve two; two.AddKey(0.0f, 0.0f); two.AddKey(1.0f, 1.0f);
    CHECK(std::fabs(two.Evaluate(0.5f) - 0.5f) < 1e-4f);
    CHECK(std::fabs(two.Evaluate(0.25f) - 0.15625f) < 1e-4f);   // smoothstep(0.25)

    // No overshoot past a peak.
    AnimationCurve peak; peak.AddKey(0, 0); peak.AddKey(1, 1); peak.AddKey(2, 0);
    for (float t = 0; t <= 2.0f; t += 0.05f) CHECK(peak.Evaluate(t) <= 1.0f + 1e-5f);

    // Linear tracks (imported/baked data) interpolate linearly.
    AnimationClip lin; lin.smoothKeys = false;
    lin.AddKey("position.x", 0.0f, 0.0f); lin.AddKey("position.x", 1.0f, 1.0f);
    bool f = false;
    CHECK(std::fabs(lin.Evaluate("position.x", 0.25f, f) - 0.25f) < 1e-5f);

    // Spanned clip: a short track holds its last value up to the clip's end.
    ModelAnimator::Clip c;
    ModelAnimator::NodeClip arm{"arm", AnimationClip{}}, leg{"leg", AnimationClip{}};
    arm.clip.AddKey("position.x", 0.0f, 0.0f); arm.clip.AddKey("position.x", 0.4f, 4.0f);
    leg.clip.AddKey("position.x", 0.0f, 0.0f); leg.clip.AddKey("position.x", 1.0f, 1.0f);
    c.nodes.push_back(arm); c.nodes.push_back(leg);
    ModelAnimator::NormalizeClip(c);
    CHECK(std::fabs(c.nodes[0].clip.Length() - 1.0f) < 1e-5f);
    CHECK(std::fabs(c.nodes[0].clip.Evaluate("position.x", 0.7f, f) - 4.0f) < 1e-4f);   // held, not looped
    c.nodes[0].clip.RemoveTrack("position.y");
    CHECK(std::fabs(c.nodes[0].clip.Length() - 1.0f) < 1e-5f);                          // span survives

    // A node named like the model's top object (a file "Box001.fbx" whose top node is "Box001": the import names the
    // top object after the file) is posed by the clip, not the top object: the top object keeps its own transform (where
    // it was placed, the import's size fix) and the node moves. Before, the name lookup found the top object first.
    {
        Scene scene; scene.physicsEnabled = false;
        GameObject* top = scene.CreateGameObject("Box001");
        GameObject* inner = scene.CreateGameObject("Box001");
        inner->transform->SetParent(top->transform, false);
        top->transform->localScale = Vec3{0.5f, 0.5f, 0.5f};
        auto* ma = top->AddComponent<ModelAnimator>();
        ModelAnimator::Clip mc; mc.name = "move";
        ModelAnimator::NodeClip nc{"Box001", AnimationClip{}};
        nc.clip.smoothKeys = false;
        nc.clip.AddKey("position.x", 0.0f, 0.0f); nc.clip.AddKey("position.x", 1.0f, 2.0f);
        mc.nodes.push_back(nc);
        ma->clips.push_back(mc);
        ma->ApplyPose(0, 0.5f);
        CHECK(std::fabs(inner->transform->localPosition.x - 1.0f) < 1e-4f);   // the node moved
        CHECK(std::fabs(top->transform->localPosition.x) < 1e-6f);            // the top object did not
        CHECK(std::fabs(top->transform->localScale.x - 0.5f) < 1e-6f);        // and kept its scale
        // A track naming only the top object still drives it (clips made on the object itself).
        ModelAnimator::Clip own; own.name = "own";
        ModelAnimator::NodeClip onc{"Box001", AnimationClip{}};
        inner->name = "Inner";
        ma->InvalidateBindings();
        onc.clip.smoothKeys = false;
        onc.clip.AddKey("position.y", 0.0f, 0.0f); onc.clip.AddKey("position.y", 1.0f, 4.0f);
        own.nodes.push_back(onc);
        ma->clips.push_back(own);
        ma->ApplyPose(1, 0.5f);
        CHECK(std::fabs(top->transform->localPosition.y - 2.0f) < 1e-4f);
    }

    TEST_MAIN_RESULT();
}
