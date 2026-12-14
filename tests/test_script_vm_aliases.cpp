// OkayScript built-ins that are now aliases of a shared Okay.* function (docs/scripting/vm_builtin_coverage.md).
// Each check runs a script that calls the old name and the Okay.* name in the same frame, and compares both with
// what the engine itself says. A row only becomes an alias once a test here shows the two give the same answers.
//
//   mouse / mouse_held -> Okay.Input.mouse_held     mouse_down -> Okay.Input.mouse_pressed
//   mouse_up -> Okay.Input.mouse_released           mouse_wheel -> Okay.Input.mouse_wheel
//   hit_stop -> Okay.Time.hit_stop (negative numbers now count as 0)
//   name / set_name / tag / set_tag / has_tag / tag_of -> Okay.Objects.*
//   set_text / set_image / ui_get_text / ui_clicked -> Okay.UI.set_text / set_image / text / was_clicked
//   anim_set_float / anim_set_bool / anim_trigger / anim_get_float / anim_state -> Okay.Animation.* (which now finds
//   the state machine on a child model too, as the VM always did)
//   move / set_pos / move3 / set_pos3 / rotate3 / set_rot3 / rotation_euler -> Okay.Transform.move_local_by / set_local_position /
//   turn_by / set_local_rotation / local_rotation
//   add_force3 / add_impulse3 / set_velocity3 -> Okay.Physics.push / kick / set_velocity
//   set_volume / volume / mute -> Okay.Audio.set_master_volume / master_volume / set_muted
//   music_play / music_next / music_previous / music_stop / music_pause / music_resume / set_ducking / mute_group
//   -> Okay.Audio.* (the scene's MusicPlayer and the mixer)
//   emit / particles_on / particles_alive -> Okay.Particles.emit / set_playing / alive
//   the widget built-ins (ui_set_slider(widget, v), ui_set_tab_badge(widget, tab, n), set_radial_thickness(widget, px),
//   toast_push, set_modal_title ...) -> Okay.UI.* (which takes the widget last; aliasTargetFirst moves it there)
//   start_dialogue / set_story / get_story / set_story_flag / story_flag / start_quest / complete_objective /
//   add_quest_progress / complete_quest / fail_quest / quest_state / quest_active / quest_completed ... -> Okay.Story.*
//   item_def / craft / can_craft / spawn_pickup / loot_roll -> Okay.Inventory.item_info / craft / can_craft / spawn_pickup /
//   roll_loot, and bt_set / bt_get / bt_run / bt_stop -> Okay.Behavior.set_value / value / run / stop
#include "test_framework.hpp"
#include "okayscript_test_object.hpp"
#include <Okay.hpp>
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Components/MusicPlayer.hpp"
#include "okay/Components/Equipment.hpp"
#include "okay/Components/GridCostLayer.hpp"
#include "okay/Components/GridInventory.hpp"
#include "okay/Components/GridObstacle2D.hpp"
#include "okay/Components/GridPathAgent2D.hpp"
#include "okay/Components/InventoryUI.hpp"
#include "okay/Components/LogicLinks.hpp"
#include "okay/Components/NavMeshAgent.hpp"
#include "okay/Components/QuestLog.hpp"
#include "okay/Components/Spawner.hpp"
#include "okay/Components/StoryState.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/Crosshair.hpp"
#include "okay/Components/BehaviorTreeRunner.hpp"
#include "okay/Components/Crafting.hpp"
#include "okay/Components/ItemPickup.hpp"
#include "okay/Components/UIBottomSheet.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIModal.hpp"
#include "okay/Components/UIPagination.hpp"
#include "okay/Components/UIRadialProgress.hpp"
#include "okay/Components/UISlider.hpp"
#include "okay/Components/UITabs.hpp"
#include "okay/Components/UIToggle.hpp"
#include "okay/Components/UITooltip.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include <cmath>
#include <cstdint>
#include <fstream>
#include <cstdio>
#include <string>

using namespace okay;

namespace {
struct Script : OkayScriptTestObject {
    using OkayScriptTestObject::OkayScriptTestObject;
    void Frame() { scene.Update(1.0f / 60.0f); }
};

const char* kMouse =
    "var h0 = false; var h0n = false; var m0 = false; var h1 = false; var h1n = false;\n"
    "var d0 = false; var d0n = false; var u0 = false; var u0n = false; var w = 0; var wn = 0;\n"
    "function on_update(dt) {\n"
    "  h0 = mouse_held(0); h0n = Okay.Input.mouse_held(0); m0 = mouse();\n"
    "  h1 = mouse_held(1); h1n = Okay.Input.mouse_held(1);\n"
    "  d0 = mouse_down(0); d0n = Okay.Input.mouse_pressed(0);\n"
    "  u0 = mouse_up(0); u0n = Okay.Input.mouse_released(0);\n"
    "  w = mouse_wheel(); wn = Okay.Input.mouse_wheel();\n"
    "}\n";
} // namespace

static void MouseNames() {
    RUN_SUITE("mouse names");
    Script s(kMouse);
    CHECK(s.ok);
    auto same = [&]() {
        CHECK(s.B("h0") == s.B("h0n"));
        CHECK(s.B("m0") == s.B("h0n"));
        CHECK(s.B("h1") == s.B("h1n"));
        CHECK(s.B("d0") == s.B("d0n"));
        CHECK(s.B("u0") == s.B("u0n"));
        CHECK(s.F("w") == s.F("wn"));
        CHECK(s.B("h0") == Input::GetMouseButton(0));
        CHECK(s.B("d0") == Input::GetMouseButtonDown(0));
        CHECK(s.B("u0") == Input::GetMouseButtonUp(0));
        CHECK(s.F("w") == Input::MouseWheel());
    };
    Input::FeedMouse({10, 10}, 0u);   s.Frame(); same();
    CHECK(!s.B("h0") && !s.B("d0") && !s.B("u0"));
    Input::FeedMouse({10, 10}, 1u);   s.Frame(); same();   // left goes down
    CHECK(s.B("h0") && s.B("d0") && s.B("m0") && !s.B("h1"));
    Input::FeedMouse({10, 10}, 3u);   s.Frame(); same();   // left held, right down
    CHECK(s.B("h0") && !s.B("d0") && s.B("h1"));
    Input::FeedMouse({10, 10}, 0u);   s.Frame(); same();   // both up
    CHECK(!s.B("h0") && s.B("u0"));
    const float before = Input::MouseWheel();
    Input::FeedMouseWheel(2.0f);      s.Frame(); same();
    CHECK(s.F("w") == before + 2.0f);
}

static void MouseOutOfRange() {
    RUN_SUITE("mouse button out of range");
    // The old built-in answered false for a button past 4; the shared one warns once and answers nothing (false).
    Script s("var a = true; var b = true;\nfunction on_update(dt) { a = mouse(7); b = Okay.Input.mouse_held(7); }\n");
    CHECK(s.ok);
    Input::FeedMouse({0, 0}, 0xffu);
    s.Frame();
    CHECK(!s.B("a"));
    CHECK(!s.B("b"));
    Input::FeedMouse({0, 0}, 0u);
}

static void HitStopNames() {
    RUN_SUITE("hit_stop");
    Time::ResetForTesting();
    {
        Script s("function on_start() { hit_stop(0.25); }\n");
        CHECK(s.ok);
        CHECK(Time::HitStopActive());
        CHECK(Time::HitStopRemaining() > 0.2f);
    }
    Time::CancelHitStop();
    {
        Script s("function on_start() { Okay.Time.hit_stop(0.25, 0.5); hit_stop(0.25, 0.5); }\n");
        CHECK(s.ok);
        CHECK(Time::HitStopActive());
    }
    Time::CancelHitStop();
    {
        // A negative length counts as 0: no hit stop at all, from either name.
        Script s("function on_start() { hit_stop(-1); Okay.Time.hit_stop(-1); }\n");
        CHECK(s.ok);
        CHECK(!Time::HitStopActive());
    }
    Time::ResetForTesting();
}

static void ObjectNames() {
    RUN_SUITE("object names and tags");
    Script s("var n1 = \"\"; var n2 = \"\"; var t1 = \"\"; var t2 = \"\"; var h1 = false; var h2 = false; var h3 = true;\n"
             "var d1 = \"\"; var d2 = \"\"; var d3 = \"\";\n"
             "function on_update(dt) {\n"
             "  set_tag(\"Player\"); t1 = tag(); t2 = Okay.Objects.tag();\n"
             "  h1 = has_tag(\"Player\"); h2 = Okay.Objects.has_tag(\"Player\"); h3 = has_tag(\"Enemy\");\n"
             "  set_name(\"Hero2\"); n1 = name(); n2 = Okay.Objects.name();\n"
             "  d1 = tag_of(\"Door\"); d2 = Okay.Objects.tag(\"Door\"); d3 = tag(\"Door\");\n"
             "}\n");
    GameObject* door = s.scene.CreateGameObject("Door");
    door->tag = "Exit";
    CHECK(s.ok);
    s.Frame();
    GameObject* hero = s.sc->gameObject;
    CHECK(hero->tag == "Player");
    CHECK(s.sc->VM()->GetGlobal("t1").AsString() == "Player" && s.sc->VM()->GetGlobal("t2").AsString() == "Player");
    CHECK(s.B("h1") && s.B("h2") && !s.B("h3"));
    CHECK(hero->name == "Hero2");
    CHECK(s.sc->VM()->GetGlobal("n1").AsString() == "Hero2" && s.sc->VM()->GetGlobal("n2").AsString() == "Hero2");
    CHECK(s.sc->VM()->GetGlobal("d1").AsString() == "Exit");
    CHECK(s.sc->VM()->GetGlobal("d2").AsString() == "Exit");
    CHECK(s.sc->VM()->GetGlobal("d3").AsString() == "Exit");
}

static void UiNames() {
    RUN_SUITE("ui text, image and clicks");
    Script s("var t1 = \"\"; var t2 = \"\"; var c1 = true; var c2 = true; var img = \"\";\n"
             "function on_update(dt) {\n"
             "  set_text(\"Score 3\"); t1 = ui_get_text(\"Hero\"); Okay.UI.set_text(\"Score 4\"); t2 = Okay.UI.text();\n"
             "  c1 = ui_clicked(\"Play\"); c2 = Okay.UI.was_clicked(\"Play\");\n"
             "  set_image(\"ui/heart.png\");\n"
             "}\n");
    GameObject* hero = s.sc->gameObject;
    auto* text = hero->AddComponent<TextRenderer>();
    auto* image = hero->AddComponent<UIImage>();
    s.scene.CreateGameObject("Play")->AddComponent<UIButton>();
    CHECK(s.ok);
    s.Frame();
    CHECK(s.sc->VM()->GetGlobal("t1").AsString() == "Score 3");
    CHECK(s.sc->VM()->GetGlobal("t2").AsString() == "Score 4");
    CHECK(text->text == "Score 4");
    CHECK(!s.B("c1") && !s.B("c2"));
    CHECK(image->texture == "ui/heart.png");
}

static void AnimNames() {
    RUN_SUITE("animation state machine on the model");
    Script s("var f1 = 0; var f2 = 0; var st1 = \"x\"; var st2 = \"x\";\n"
             "function on_update(dt) {\n"
             "  anim_set_float(\"speed\", 2.5); f1 = anim_get_float(\"speed\"); f2 = Okay.Animation.number(\"speed\");\n"
             "  anim_set_bool(\"grounded\", 1); Okay.Animation.set_flag(\"crouch\", true);\n"
             "  anim_trigger(\"jump\");\n"
             "  st1 = anim_state(); st2 = Okay.Animation.state();\n"
             "}\n");
    GameObject* model = s.scene.CreateGameObject("Model");
    model->transform->SetParent(s.sc->gameObject->transform, false);
    auto* sm = model->AddComponent<AnimStateMachine>();
    CHECK(s.ok);
    s.Frame();
    CHECK_NEAR(sm->GetFloat("speed"), 2.5f, 1e-6f);
    CHECK_NEAR(s.F("f1"), 2.5f, 1e-6f);
    CHECK_NEAR(s.F("f2"), 2.5f, 1e-6f);
    CHECK(sm->GetBool("grounded") && sm->GetBool("crouch"));
    CHECK(s.sc->VM()->GetGlobal("st1").AsString() == sm->Current());
    CHECK(s.sc->VM()->GetGlobal("st2").AsString() == sm->Current());
}

// The hero sits under a moved, turned parent, so "relative to the parent" and "in the world" give different numbers.
static void TransformNames() {
    RUN_SUITE("transform: local position and rotation");
    Script s("var r1 = vec3(0,0,0); var r2 = vec3(0,0,0); var step = 0;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { set_pos3(1, 2, 3); set_rot3(0, 90, 0); }\n"
             "  if (step == 2) { Okay.Transform.set_local_position(vec3(1, 2, 3)); Okay.Transform.set_local_rotation(vec3(0, 90, 0)); }\n"
             "  if (step == 3) { move3(1, 0, 0); rotate3(0, 0, 30); }\n"
             "  if (step == 4) { Okay.Transform.move_local_by(1, 0, 0); Okay.Transform.turn_by(vec3(0, 0, 30)); }\n"
             "  if (step == 5) move(2, -1);\n"
             "  if (step == 6) set_pos(4, 5);\n"
             "  r1 = rotation_euler(); r2 = Okay.Transform.local_rotation();\n"
             "}\n");
    GameObject* parent = s.scene.CreateGameObject("Base");
    parent->transform->localPosition = {10, 0, 0};
    parent->transform->localRotation = Quat::Euler({0, 45, 0});
    Transform* t = s.sc->gameObject->transform;
    t->SetParent(parent->transform, false);
    CHECK(s.ok);
    auto near = [](Vec3 a, Vec3 b) { return (a - b).Magnitude() < 1e-3f; };
    s.Frame();
    const Vec3 pos1 = t->localPosition; const Quat rot1 = t->localRotation;
    CHECK(near(pos1, {1, 2, 3}));
    CHECK(near(rot1 * Vec3::Forward, Quat::Euler({0, 90, 0}) * Vec3::Forward));
    t->localPosition = {0, 0, 0}; t->localRotation = Quat::Identity;
    s.Frame();   // the Okay.* names give the same place and turn
    CHECK(near(t->localPosition, pos1));
    CHECK(near(t->localRotation * Vec3::Forward, rot1 * Vec3::Forward));
    s.Frame();
    const Vec3 pos3 = t->localPosition; const Quat rot3 = t->localRotation;
    CHECK(near(pos3, {2, 2, 3}));
    CHECK(near(s.sc->VM()->GetGlobal("r1").AsVec3(), s.sc->VM()->GetGlobal("r2").AsVec3()));
    CHECK(near(s.sc->VM()->GetGlobal("r1").AsVec3(), t->LocalEulerAngles()));
    t->localPosition = pos1; t->localRotation = rot1;
    s.Frame();
    CHECK(near(t->localPosition, pos3));
    CHECK(near(t->localRotation * Vec3::Up, rot3 * Vec3::Up));
    CHECK(near(t->localRotation * Vec3::Forward, rot3 * Vec3::Forward));
    s.Frame();   // move(dx, dy) moves relative to the parent, Z unchanged
    CHECK(near(t->localPosition, pos3 + Vec3{2, -1, 0}));
    s.Frame();   // set_pos(x, y) places relative to the parent with Z 0
    CHECK(near(t->localPosition, {4, 5, 0}));
}

static void PhysicsNames() {
    RUN_SUITE("physics: impulse, force and velocity on a 3D body");
    Script s("var step = 0;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) add_impulse3(0, 0, 4);\n"
             "  if (step == 2) Okay.Physics.kick(vec3(0, 0, 4));\n"
             "  if (step == 3) set_velocity3(1, 2, 3);\n"
             "  if (step == 4) Okay.Physics.set_velocity(1, 2, 3);\n"
             "  if (step == 5) add_force3(0, 0, 60);\n"
             "  if (step == 6) Okay.Physics.push(vec3(0, 0, 60));\n"
             "}\n");
    auto* rb = s.sc->gameObject->AddComponent<Rigidbody3D>();
    rb->gravityScale = 0.0f;
    rb->drag = 0.0f;
    CHECK(s.ok);
    s.Frame(); const float k1 = rb->velocity.z; rb->velocity = Vec3::Zero;
    s.Frame(); const float k2 = rb->velocity.z; rb->velocity = Vec3::Zero;
    CHECK(k1 > 0.0f);
    CHECK(std::fabs(k1 - k2) < 1e-4f);
    rb->sleeping = true;
    s.Frame(); const Vec3 v1 = rb->velocity; const bool awake1 = !rb->sleeping; rb->sleeping = true;
    s.Frame(); const Vec3 v2 = rb->velocity; const bool awake2 = !rb->sleeping;
    CHECK((v1 - Vec3{1, 2, 3}).Magnitude() < 1e-4f && (v2 - v1).Magnitude() < 1e-4f);
    CHECK(awake1 && awake2);   // set_velocity3 now wakes the body, as the Okay.* one always did
    rb->velocity = Vec3::Zero;
    s.Frame(); const float f1 = rb->velocity.z; rb->velocity = Vec3::Zero;
    s.Frame(); const float f2 = rb->velocity.z;
    CHECK(f1 > 0.0f);
    CHECK(std::fabs(f1 - f2) < 1e-4f);
}

static void AudioNames() {
    RUN_SUITE("audio: master volume and mute");
    const float oldVolume = AudioMixer::masterVolume; const bool oldMuted = AudioMixer::muted;
    Script s("var v1 = 0; var v2 = 0; var step = 0;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { set_volume(0.25); mute(); }\n"
             "  if (step == 2) { Okay.Audio.set_master_volume(0.75); Okay.Audio.set_muted(false); }\n"
             "  if (step == 3) { set_volume(7); mute(false); }\n"
             "  if (step == 4) set_volume(0.5);\n"
             "  v1 = volume(); v2 = Okay.Audio.master_volume();\n"
             "}\n");
    CHECK(s.ok);
    s.Frame(); CHECK(std::fabs(AudioMixer::masterVolume - 0.25f) < 1e-6f && AudioMixer::muted);
    CHECK(s.F("v1") == AudioMixer::masterVolume && s.F("v2") == AudioMixer::masterVolume);
    s.Frame(); CHECK(std::fabs(AudioMixer::masterVolume - 0.75f) < 1e-6f && !AudioMixer::muted);
    s.Frame(); CHECK(AudioMixer::masterVolume == 1.0f && !AudioMixer::muted);   // clamped to 1
    s.Frame(); CHECK(AudioMixer::masterVolume == 0.5f);
    CHECK(s.F("v1") == 0.5f && s.F("v2") == 0.5f);
    // A NaN volume is ignored by the shared function (the old built-in did the same, #888 F48).
    const ScriptApiEntry* e = FindScriptApi("Okay.Audio.set_master_volume");
    CHECK(e != nullptr);
    if (e) CallScriptApiDynamic(*e, nullptr, {vs::VsValue(std::nanf(""))}, nullptr);
    CHECK(AudioMixer::masterVolume == 0.5f);
    AudioMixer::masterVolume = oldVolume; AudioMixer::muted = oldMuted;
}

// A short silent track: 16-bit mono PCM, laid out as the RIFF/WAVE format describes it.
static std::string SilentTrack(const char* file) {
    const std::uint32_t rate = 8000, samples = 8000;   // one second
    auto put = [](std::ofstream& o, std::uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) o.put(static_cast<char>((v >> (8 * i)) & 0xffu));
    };
    std::ofstream o(file, std::ios::binary);
    o.write("RIFF", 4); put(o, 36 + samples * 2, 4); o.write("WAVEfmt ", 8);
    put(o, 16, 4); put(o, 1, 2); put(o, 1, 2); put(o, rate, 4); put(o, rate * 2, 4); put(o, 2, 2); put(o, 16, 2);
    o.write("data", 4); put(o, samples * 2, 4);
    for (std::uint32_t i = 0; i < samples; ++i) put(o, 0, 2);
    return file;
}

static void MusicNames() {
    RUN_SUITE("music player, ducking and group mute");
    const std::string a = SilentTrack("vm_alias_music_a.wav"), b = SilentTrack("vm_alias_music_b.wav");
    Script s("var step = 0; var p1 = false; var p2 = false;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { p1 = music_play(1); }\n"
             "  if (step == 2) { p2 = Okay.Audio.music_play(0); }\n"
             "  if (step == 3) music_next();\n"
             "  if (step == 4) Okay.Audio.music_previous();\n"
             "  if (step == 5) music_pause();\n"
             "  if (step == 6) Okay.Audio.music_resume();\n"
             "  if (step == 7) { music_stop(0); set_ducking(true, 0.2); mute_group(\"SFX\"); }\n"
             "  if (step == 8) { Okay.Audio.set_ducking(false); Okay.Audio.mute_group(\"SFX\", false); }\n"
             "  if (step == 9) { p1 = music_play(\"vm_alias_music_new.wav\"); p2 = Okay.Audio.music_play(\"vm_alias_music_new.wav\"); }\n"
             "}\n");
    auto* mp = s.scene.CreateGameObject("Music")->AddComponent<MusicPlayer>();
    mp->tracks = {a, b};
    mp->playOnStart = false;
    mp->stream = false;
    mp->crossfade = 0.0f;
    CHECK(s.ok);
    const bool oldDuck = AudioMixer::duckMusicUnderVoice; const float oldLevel = AudioMixer::duckLevel;
    const bool oldSfx = AudioMixer::groupMuted[(int)AudioGroup::SFX];
    s.Frame(); CHECK(s.B("p1") && mp->CurrentIndex() == 1);
    s.Frame(); CHECK(s.B("p2") && mp->CurrentIndex() == 0);
    s.Frame(); CHECK(mp->CurrentIndex() == 1);
    s.Frame(); CHECK(mp->CurrentIndex() == 0);
    s.Frame(); CHECK(!mp->IsPlaying());
    s.Frame(); CHECK(mp->IsPlaying());
    s.Frame(); CHECK(!mp->IsPlaying());
    CHECK(AudioMixer::duckMusicUnderVoice && std::fabs(AudioMixer::duckLevel - 0.2f) < 1e-6f);
    CHECK(AudioMixer::groupMuted[(int)AudioGroup::SFX]);
    s.Frame(); CHECK(!AudioMixer::duckMusicUnderVoice && std::fabs(AudioMixer::duckLevel - 0.2f) < 1e-6f);
    CHECK(!AudioMixer::groupMuted[(int)AudioGroup::SFX]);
    s.Frame();   // a file that is not there: added to the list once, and both names answer false
    CHECK(!s.B("p1") && !s.B("p2") && mp->tracks.size() == 3);
    AudioMixer::duckMusicUnderVoice = oldDuck; AudioMixer::duckLevel = oldLevel;
    AudioMixer::groupMuted[(int)AudioGroup::SFX] = oldSfx;
    std::remove(a.c_str()); std::remove(b.c_str());

    // No MusicPlayer in the scene: both names answer false (and warn once).
    Script none("var p1 = true; var p2 = true;\nfunction on_update(dt) { p1 = music_play(0); p2 = Okay.Audio.music_play(0); music_next(); }\n");
    CHECK(none.ok);
    none.Frame();
    CHECK(!none.B("p1") && !none.B("p2"));
}

static void ParticleNames() {
    RUN_SUITE("particles");
    Script s("var step = 0; var n1 = -1; var n2 = -1;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) emit(5);\n"
             "  if (step == 2) Okay.Particles.emit(3);\n"
             "  if (step == 3) particles_on(false);\n"
             "  if (step == 4) Okay.Particles.set_playing(true);\n"
             "  n1 = particles_alive(); n2 = Okay.Particles.alive();\n"
             "}\n");
    auto* ps = s.sc->gameObject->AddComponent<ParticleSystem>();
    ps->playing = false;
    ps->startLifetime = 100.0f;
    CHECK(s.ok);
    s.Frame(); const int after1 = ps->AliveCount();
    CHECK(after1 == 5);
    CHECK(s.F("n1") == (float)after1 && s.F("n2") == (float)after1);
    s.Frame(); CHECK(ps->AliveCount() == 8);
    CHECK(s.F("n1") == 8.0f && s.F("n2") == 8.0f);
    ps->playing = true;
    s.Frame(); CHECK(!ps->playing);
    s.Frame(); CHECK(ps->playing);
}

// Each widget sits on its own object; the old names take it first, the Okay.UI names last. Odd steps use the old name,
// even steps the new one, with other numbers, so each check shows which call wrote the value.
static void WidgetNames() {
    RUN_SUITE("ui widgets: old names take the widget first, Okay.UI last");
    Script s("var step = 0; var v1 = -1; var v2 = -1; var p1 = -1; var p2 = -1;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { ui_set_slider(\"Slider\", 0.25); ui_set_toggle(\"Toggle\", true); ui_set_tab(\"Tabs\", 2);\n"
             "    ui_set_tab_badge(\"Tabs\", 1, 7); ui_set_page(\"Pager\", 3); set_radial_thickness(\"Ring\", 5);\n"
             "    set_spread(\"Cross\", 9); set_tooltip_delay(\"Tip\", 2); set_input_limit(\"Field\", 10);\n"
             "    ui_sheet_open(\"Sheet\"); set_modal_title(\"Are you sure?\");\n"
             "    v1 = ui_slider_value(\"Slider\"); v2 = Okay.UI.slider_value(\"Slider\"); p1 = ui_page(\"Pager\"); p2 = Okay.UI.page(\"Pager\"); }\n"
             "  if (step == 2) { Okay.UI.set_slider(0.75, \"Slider\"); Okay.UI.set_toggle(false, \"Toggle\"); Okay.UI.select_tab(1, \"Tabs\");\n"
             "    Okay.UI.set_tab_badge(1, 3, \"Tabs\"); Okay.UI.set_page(2, \"Pager\"); Okay.UI.set_radial_thickness(8, \"Ring\");\n"
             "    Okay.UI.set_spread(4, \"Cross\"); Okay.UI.set_tooltip_delay(1, \"Tip\"); Okay.UI.set_input_limit(20, \"Field\");\n"
             "    Okay.UI.close_sheet(\"Sheet\"); Okay.UI.set_modal_title(\"Really?\");\n"
             "    v1 = ui_slider_value(\"Slider\"); v2 = Okay.UI.slider_value(\"Slider\"); p1 = ui_page(\"Pager\"); p2 = Okay.UI.page(\"Pager\"); }\n"
             "  if (step == 3) { ui_set_tab_badge(\"Tabs\", 0); set_tab_badge(2, 5); set_tab(2); set_toggle(true);\n"
             "    v1 = tab_value(); v2 = toggle_on(); p1 = slider_value(); }\n"
             "}\n");
    auto add = [&](const char* name) { return s.scene.CreateGameObject(name); };
    auto* slider = add("Slider")->AddComponent<UISlider>();
    auto* toggle = add("Toggle")->AddComponent<UIToggle>();
    auto* tabs = add("Tabs")->AddComponent<UITabs>();
    auto* pager = add("Pager")->AddComponent<UIPagination>();
    pager->pageCount = 5;
    auto* ring = add("Ring")->AddComponent<UIRadialProgress>();
    auto* cross = add("Cross")->AddComponent<Crosshair>();
    auto* tip = add("Tip")->AddComponent<UITooltip>();
    auto* field = add("Field")->AddComponent<UIInputField>();
    auto* sheet = add("Sheet")->AddComponent<UIBottomSheet>();
    auto* modal = add("Modal")->AddComponent<UIModal>();
    auto* ownTabs = s.sc->gameObject->AddComponent<UITabs>();   // set_tab_badge(tab, n) works on the script's own object
    auto* ownToggle = s.sc->gameObject->AddComponent<UIToggle>();
    auto* ownSlider = s.sc->gameObject->AddComponent<UISlider>();
    ownSlider->value = 0.4f;
    CHECK(s.ok);
    s.Frame();
    CHECK(slider->value == 0.25f && s.F("v1") == 0.25f && s.F("v2") == 0.25f);
    CHECK(toggle->on);
    CHECK(tabs->value == 2 && tabs->BadgeOf(1) == 7);
    CHECK(pager->Page() == 3 && s.F("p1") == 3.0f && s.F("p2") == 3.0f);
    CHECK(ring->thickness == 5.0f && cross->spread == 9.0f && tip->delay == 2.0f && field->maxLength == 10);
    CHECK(sheet->IsOpen() && modal->titleText == "Are you sure?");
    s.Frame();
    CHECK(slider->value == 0.75f && s.F("v1") == 0.75f && s.F("v2") == 0.75f);
    CHECK(!toggle->on);
    CHECK(tabs->value == 1 && tabs->BadgeOf(1) == 3);
    CHECK(pager->Page() == 2 && s.F("p1") == 2.0f && s.F("p2") == 2.0f);
    CHECK(ring->thickness == 8.0f && cross->spread == 4.0f && tip->delay == 1.0f && field->maxLength == 20);
    CHECK(!sheet->IsOpen() && modal->titleText == "Really?");
    s.Frame();
    // A left-out argument before the widget: the old built-in did nothing; now it is reported (the badge stays).
    CHECK(tabs->BadgeOf(0) == 0);
    CHECK(ownTabs->BadgeOf(2) == 5);
    // The names without a widget argument work on the script's own object.
    CHECK(ownTabs->value == 2 && s.F("v1") == 2.0f);
    CHECK(ownToggle->on && s.B("v2"));
    CHECK(s.F("p1") == ownSlider->value);
}

static void StoryNames() {
    RUN_SUITE("story values, flags and quests");
    Script s("var step = 0; var a1 = false; var a2 = false; var st1 = \"\"; var st2 = \"\"; var g1 = 0; var g2 = 0;\n"
             "var f1 = false; var f2 = false; var none1 = true; var none2 = true;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { none1 = quest_active(\"coins\"); none2 = Okay.Story.quest_completed(\"coins\");\n"
             "    st1 = quest_state(\"coins\"); st2 = Okay.Story.quest_state(\"coins\"); }\n"
             "  if (step == 2) { a1 = start_quest(\"coins\"); a2 = Okay.Story.start_quest(\"door\");\n"
             "    set_story(\"gold\", 12); Okay.Story.set_value(\"name\", \"Mara\"); set_story_flag(\"met\"); Okay.Story.set_flag(\"angry\");\n"
             "    g1 = get_story(\"gold\"); g2 = Okay.Story.value(\"gold\"); f1 = story_flag(\"angry\"); f2 = Okay.Story.flag(\"met\"); }\n"
             "  if (step == 3) { add_quest_progress(\"coins\", 0, 2); Okay.Story.add_quest_progress(\"coins\", 0, 1);\n"
             "    complete_quest(\"coins\"); Okay.Story.fail_quest(\"door\");\n"
             "    st1 = quest_state(\"coins\"); st2 = Okay.Story.quest_state(\"door\"); a1 = quest_completed(\"coins\"); a2 = Okay.Story.quest_active(\"door\"); }\n"
             "}\n");
    CHECK(s.ok);
    s.Frame();   // no QuestLog yet: nothing is active, and no log is made just by asking
    CHECK(!s.B("none1") && !s.B("none2"));
    CHECK(s.sc->VM()->GetGlobal("st1").AsString() == "inactive" && s.sc->VM()->GetGlobal("st2").AsString() == "inactive");
    CHECK(QuestLog::Get(&s.scene, false) == nullptr);
    QuestLog* log = QuestLog::Get(&s.scene, true);
    for (const char* id : {"coins", "door"}) {
        QuestDef d; d.id = id; d.title = id;
        QuestObjective o; o.count = 3; d.objectives.push_back(o);
        log->quests.push_back(d);
    }
    s.Frame();
    CHECK(s.B("a1") && s.B("a2"));
    CHECK(log->IsActive("coins") && log->IsActive("door"));
    StoryState* st = StoryState::Get(&s.scene, false);
    CHECK(st && st->Get("gold").AsFloat() == 12.0f && st->Get("name").AsString() == "Mara");
    CHECK(st && st->HasFlag("met") && st->HasFlag("angry"));
    CHECK(s.F("g1") == 12.0f && s.F("g2") == 12.0f && s.B("f1") && s.B("f2"));
    s.Frame();
    CHECK(log->IsCompleted("coins") && !log->IsActive("door"));
    CHECK(s.sc->VM()->GetGlobal("st1").AsString() == "completed");
    CHECK(s.sc->VM()->GetGlobal("st2").AsString() == "failed");
    CHECK(s.B("a1") && !s.B("a2"));
}

static void SpawnerLogicNames() {
    RUN_SUITE("spawner and logic names");
    Script s("var step = 0; var p1 = false; var p2 = false; var s1 = false; var s2 = false; var n1 = true; var n2 = true;\n"
             "var a1 = -1; var a2 = -1; var f1 = -1; var f2 = -1;\n"
             "function on_update(dt) {\n"
             "  step = step + 1;\n"
             "  if (step == 1) { spawner_stop(); n1 = spawner_start(\"Gate\"); n2 = Okay.Spawners.start(\"Gate\");\n"
             "    a1 = spawner_alive(\"self\"); a2 = Okay.Spawners.alive(); p1 = logic_press(\"Gate\"); s1 = logic_state(\"Gate\");\n"
             "    f1 = fire_output(\"OnOpened\"); f2 = Okay.Logic.fire_output(\"OnOpened\", \"x\", \"Gate\");\n"
             "    run_action(\"move 1 0 0\"); Okay.Logic.run_action(\"move 0 2 0\"); }\n"
             "  if (step == 2) { Okay.Spawners.start(); p2 = Okay.Logic.press(\"Gate\"); s2 = Okay.Logic.state(\"Gate\"); }\n"
             "  if (step == 3) { spawner_stop(\"\"); }\n"
             "  if (step == 4) { spawner_start(\"Hero\"); var t1 = \"trigger 6 go 0\\ni move 0 0 1\\n\";\n"
             "    actions_load(t1); Okay.Logic.load_actions(t1); Okay.Logic.load_actions(\"trigger 6 go2 0\\ni move 0 0 1\\n\"); }\n"
             "  if (step == 5) { send_message(\"go\"); Okay.Logic.send_message(\"go2\"); }\n"
             "}\n");
    CHECK(s.ok);
    GameObject* hero = s.sc->gameObject;
    Spawner* sp = hero->AddComponent<Spawner>();
    sp->autoStart = false;   // the script starts it
    GameObject* gate = s.scene.CreateGameObject("Gate");
    LogicSource* ls = gate->AddComponent<LogicSource>();
    ls->kind = LogicSource::Kind::Relay;   // a relay keeps the output it is given (a plate reads what stands on it)
    const Vec3 before = hero->transform->Position();
    s.Frame();
    CHECK(!sp->Running());
    CHECK(!s.B("n1") && !s.B("n2"));                       // Gate has no Spawner: both answer false
    CHECK(s.F("a1") == 0.0f && s.F("a2") == 0.0f);
    CHECK(s.B("p1") && s.B("s1") && ls->Output());          // a source that is not a button flips its output
    CHECK(s.F("f1") == 0.0f && s.F("f2") == 0.0f);          // no I/O links yet
    const Vec3 moved = hero->transform->Position() - before;
    CHECK(std::fabs(moved.x - 1.0f) < 1e-4f && std::fabs(moved.y - 2.0f) < 1e-4f);
    s.Frame();
    CHECK(sp->Running());
    CHECK(s.B("p2") && !s.B("s2") && !ls->Output());
    s.Frame();
    CHECK(!sp->Running());                                  // "" is this object, as before
    s.Frame();
    CHECK(sp->Running());
    CHECK(hero->GetComponents<ActionList>().size() == 2);   // the same list text is added once
    const float z0 = hero->transform->Position().z;
    s.Frame(); s.Frame(); s.Frame();
    CHECK(std::fabs(hero->transform->Position().z - z0 - 2.0f) < 1e-4f);   // each message ran its own list once
}

static void InventoryNames() {
    RUN_SUITE("inventory and grid inventory names");
    Scene scene("S");
    GameObject* hero = scene.CreateGameObject("Hero");
    Inventory* inv = hero->AddComponent<Inventory>();
    inv->capacity = 1;
    inv->maxStack = 4;
    InventoryUI* ui = hero->AddComponent<InventoryUI>();
    ui->hotbarSlots = 1;
    scene.CreateGameObject("Rock");                                  // no Inventory: nothing fits
    GridInventory* bag = scene.CreateGameObject("Bag")->AddComponent<GridInventory>();
    bag->cols = 2; bag->rows = 1;
    ScriptComponent* sc = hero->AddComponent<ScriptComponent>();
    std::string err;
    CHECK(sc->LoadSource(
        "var l1 = -1; var l2 = -1; var l3 = -1; var l4 = -1; var sel1 = \"x\"; var sel2 = \"x\";\n"
        "var g1 = false; var g2 = false; var f1 = true; var f2 = true; var w1 = -1; var w2 = -1;\n"
        "function on_start() {\n"
        "  l1 = inv_add(\"pebble\", 3); l2 = Okay.Inventory.add_some(\"pebble\", 2);\n"
        "  l3 = inv_add(\"pebble\", 4, \"Rock\"); l4 = Okay.Inventory.add_some(\"pebble\", 5, \"Rock\");\n"
        "  sel1 = inv_selected(); sel2 = Okay.Inventory.selected_item();\n"
        "  g1 = grid_add(\"pebble\", 1, \"Bag\"); g2 = Okay.Inventory.grid_add(\"pebble\", 1, \"Bag\");\n"
        "  f1 = grid_fits(\"pebble\", \"Bag\"); f2 = Okay.Inventory.grid_fits(\"pebble\", \"Bag\");\n"
        "  w1 = grid_weight(\"Bag\"); w2 = Okay.Inventory.grid_weight(\"Bag\");\n"
        "}\n", &err));
    scene.Start();
    auto F = [&](const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); };
    auto B = [&](const char* n) { return sc->VM()->GetGlobal(n).AsBool(); };
    CHECK(F("l1") == 0.0f && F("l2") == 1.0f && inv->Count("pebble") == 4);   // one slot of 4: the fifth is left over
    CHECK(F("l3") == 4.0f && F("l4") == 5.0f);                               // no Inventory: all of it is left
    CHECK(sc->VM()->GetGlobal("sel1").AsString() == "pebble" && sc->VM()->GetGlobal("sel2").AsString() == "pebble");
    CHECK(B("g1") && B("g2") && bag->items.size() == 2);
    CHECK(!B("f1") && !B("f2"));                                             // both cells are used
    CHECK(F("w1") == F("w2") && F("w1") == bag->TotalWeight());
}

static void NavigationNames() {
    RUN_SUITE("navigation names: the object may come first, yes / no stays 1 / 0");
    Scene scene("S");
    GameObject* hero = scene.CreateGameObject("Hero");
    NavMeshAgent* mine = hero->AddComponent<NavMeshAgent>();
    GridPathAgent2D* walker = hero->AddComponent<GridPathAgent2D>();
    GameObject* guard = scene.CreateGameObject("Guard");
    NavMeshAgent* theirs = guard->AddComponent<NavMeshAgent>();
    GameObject* map = scene.CreateGameObject("Map");
    ScriptComponent* sc = hero->AddComponent<ScriptComponent>();
    std::string err;
    CHECK(sc->LoadSource(
        "var m1 = -1; var m2 = -1; var m3 = false; var s1 = -1; var a1 = -1; var a2 = true; var r1 = -1; var r2 = -1;\n"
        "var none1 = -1; var short1 = -1; var g1 = -1; var g2 = false; var c1 = -1; var c2 = false; var b1 = -1; var u1 = -1;\n"
        "function on_start() {\n"
        "  m1 = nav_move_to(1, 2, 3); m2 = nav_move_to(\"Guard\", 4, 5, 6); s1 = nav_stop(\"Guard\");\n"
        "  a1 = nav_arrived(); a2 = Okay.Navigation.arrived(\"Guard\"); r1 = nav_remaining(\"Guard\"); r2 = Okay.Navigation.remaining();\n"
        "  none1 = nav_arrived(\"Map\"); short1 = nav_move_to(\"Guard\", 7, 8);\n"
        "  g1 = grid_move_cell(2, 3); g2 = Okay.Navigation.grid_move_cell(2, 3);\n"
        "  c1 = grid_set_tile_cost(\"Map\", 3, 5); c2 = Okay.Navigation.set_cell_cost(1, 1, 9, \"Map\");\n"
        "  b1 = grid_block(\"Map\", 4, 4); u1 = grid_clear(\"Map\");\n"
        "  m3 = Okay.Navigation.move_to(Vector3(9, 9, 9), \"Map\");\n"
        "}\n", &err));
    scene.Start();
    auto F = [&](const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); };
    auto G = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK(F("m1") == 1.0f && F("m2") == 1.0f && F("s1") == 1.0f);   // the old names still answer the number 1
    CHECK(G("m1").IsNumber() && G("s1").IsNumber() && G("a1").IsNumber() && G("none1").IsNumber());
    CHECK(mine->Destination().x == 1.0f && mine->Destination().z == 3.0f);
    CHECK(theirs->Destination().x == 4.0f && theirs->Destination().z == 6.0f && theirs->IsStopped());
    CHECK(F("a1") == 0.0f && !G("a2").AsBool() && F("r1") == 0.0f && F("r2") == 0.0f);
    CHECK(F("none1") == 0.0f);                                      // no agent: 0, as before (now with a warning)
    CHECK(F("short1") == 0.0f && theirs->Destination().x == 4.0f);   // two numbers are not a point: nothing moves
    CHECK(F("g1") == 1.0f && G("g2").AsBool() && walker->HasGoal());
    GridCostLayer* layer = map->GetComponent<GridCostLayer>();
    CHECK(F("c1") == 1.0f && G("c2").AsBool() && layer != nullptr);
    if (layer) {
        std::vector<float> costs;
        layer->FillTileCosts(costs);
        float cell = 0.0f;
        CHECK(costs.size() > 3 && costs[3] == 5.0f && layer->CellOverride(1, 1, cell) && cell == 9.0f);
    }
    CHECK(F("b1") == 1.0f && F("u1") == 1.0f && map->GetComponent<GridObstacle2D>() != nullptr);
    CHECK(!G("m3").AsBool());                                       // Map has no Nav Mesh Agent
}

static void InventorySlotNames() {
    RUN_SUITE("inventory slots and equipment: old names keep 1 / 0, Okay.Inventory answers yes / no");
    ItemDatabase::Get().LoadText("okayitems 1\nitem \"helm\"\n  name \"Iron Helm\"\n  equip head\nend\n");
    Scene scene("S");
    GameObject* hero = scene.CreateGameObject("Hero");
    Inventory* inv = hero->AddComponent<Inventory>();
    inv->capacity = 4;
    InventoryUI* ui = hero->AddComponent<InventoryUI>();
    ui->hotbarSlots = 4;
    Equipment* eq = hero->AddComponent<Equipment>();
    GameObject* chest = scene.CreateGameObject("Chest");
    Inventory* box = chest->AddComponent<Inventory>();
    scene.CreateGameObject("Rock");                                  // no Inventory
    ScriptComponent* sc = hero->AddComponent<ScriptComponent>();
    std::string err;
    CHECK(sc->LoadSource(
        "var h1 = -1; var h2 = false; var t1 = -1; var t2 = false; var t3 = -1; var c1 = -1; var c2 = -1; var cap = -1;\n"
        "var s1 = 0; var s2 = 0; var none = 0; var ss1 = -1; var ss2 = true; var m1 = -1; var moved = 0; var g1 = -1; var g2 = -1;\n"
        "var e1 = -1; var w1 = \"\"; var w2 = \"\"; var u1 = -1; var e2 = false; var d1 = -1; var d2 = -1;\n"
        "function on_start() {\n"
        "  inv_add(\"stone\", 5); inv_add(\"Iron Helm\", 1);\n"
        "  h1 = inv_has(\"stone\", 5); h2 = Okay.Inventory.has(\"stone\", 6);\n"
        "  t1 = inv_remove(\"stone\", 9); t2 = Okay.Inventory.take(\"stone\", 1); t3 = inv_remove(\"stone\", 1);\n"
        "  c1 = inv_count(\"stone\"); c2 = Okay.Inventory.count(\"stone\"); cap = Okay.Inventory.capacity();\n"
        "  s1 = inv_slot(0); s2 = Okay.Inventory.slot(1); none = inv_slot(0, \"Rock\");\n"
        "  ss1 = inv_set_slot(3, \"stone\", 2); ss2 = Okay.Inventory.set_slot(9, \"stone\", 2);\n"
        "  m1 = inv_move(3, 2); moved = Okay.Inventory.slot(2); inv_select(2); Okay.Inventory.select_slot(1);\n"
        "  g1 = inv_transfer(\"Chest\", \"stone\", 2); g2 = Okay.Inventory.give(\"Rock\", \"stone\", 1);\n"
        "  e1 = equip(\"Head\", \"helm\"); w1 = equipped(\"Head\"); u1 = unequip(\"Head\");\n"
        "  e2 = Okay.Inventory.equip(\"Head\", \"Iron Helm\"); w2 = Okay.Inventory.equipped(\"Head\");\n"
        "  d1 = drop_item(\"stone\", 1); d2 = Okay.Inventory.drop(\"stone\", 5);\n"
        "}\n", &err));
    scene.Start();
    auto V = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK(V("h1").IsNumber() && V("h1").AsFloat() == 1.0f && V("h2").IsBool() && !V("h2").AsBool());
    CHECK(V("t1").AsFloat() == 0.0f && V("t1").IsNumber() && V("t2").AsBool() && V("t3").AsFloat() == 1.0f);
    CHECK(V("c1").AsFloat() == 3.0f && V("c2").AsFloat() == 3.0f && V("cap").AsFloat() == 4.0f);
    CHECK(V("s1").IsArray() && V("s1").AsArray()->size() == 2 && (*V("s1").AsArray())[0].AsString() == "stone");
    CHECK(V("s2").IsArray() && (*V("s2").AsArray())[0].AsString() == "helm");
    CHECK(V("none").IsArray() && (*V("none").AsArray())[0].AsString().empty() && (*V("none").AsArray())[1].AsFloat() == 0.0f);
    CHECK(V("ss1").AsFloat() == 1.0f && !V("ss2").AsBool());          // slot 9 is past the capacity of 4
    CHECK(V("m1").AsFloat() == 1.0f && V("moved").IsArray() && (*V("moved").AsArray())[0].AsString() == "stone");
    CHECK(ui->selected == 1);
    CHECK(V("g1").AsFloat() == 2.0f && box->Count("stone") == 2 && V("g2").AsFloat() == 0.0f);
    CHECK(V("e1").AsFloat() == 1.0f && V("w1").AsString() == "helm" && V("u1").AsFloat() == 1.0f);
    CHECK(V("e2").AsBool() && V("w2").AsString() == "helm" && eq->ItemIn(eq->Find("Head")) == "helm");
    CHECK(V("d1").AsFloat() == 1.0f && V("d2").AsFloat() == 2.0f && inv->Count("stone") == 0);
}

static void CraftingLootNames() {
    RUN_SUITE("item info, crafting, pickups and loot: old names keep 1 / 0, Okay.Inventory answers yes / no");
    ItemDatabase::Get().LoadText("okayitems 1\nitem \"wood\"\n  name \"Wood\"\n  weight 0.5\n  custom \"value\" \"3\"\nend\n"
                                 "item \"plank\"\n  name \"Plank\"\nend\nitem \"helm\"\n  name \"Iron Helm\"\n  equip head\nend\n");
    const std::string loot = "okay_alias_loot.okayloot";   // relative: the script names it as plain text
    { std::ofstream(loot) << "okayloot 1\nrolls 1 1\nentry \"wood\" 1 2 2 1\n"; }
    LootTable::Forget(loot);
    Scene scene("S");
    GameObject* hero = scene.CreateGameObject("Hero");
    Inventory* inv = hero->AddComponent<Inventory>();
    inv->capacity = 4;
    Crafting* cr = hero->AddComponent<Crafting>();
    cr->recipes.push_back(Recipe({{"wood", 2}}, "plank", 1));
    inv->Add("wood", 4);
    Inventory* box = scene.CreateGameObject("Chest")->AddComponent<Inventory>();
    scene.CreateGameObject("Rock");                                  // no Crafting
    ScriptComponent* sc = hero->AddComponent<ScriptComponent>();
    std::string err;
    CHECK(sc->LoadSource(
        "var i1 = \"\"; var i2 = \"\"; var i3 = -1; var i4 = -1; var i5 = \"\"; var i6 = \"x\"; var i7 = \"x\"; var i8 = \"\"; var i9 = \"x\";\n"
        "var k1 = -1; var k2 = -1; var k3 = false; var k4 = -1; var k5 = true;\n"
        "var p1 = \"\"; var p2 = \"\"; var l1 = -1; var l2 = -1; var path = \"okay_alias_loot.okayloot\";\n"
        "function on_start() {\n"
        "  i1 = item_def(\"wood\"); i2 = Okay.Inventory.item_info(\"Wood\");\n"
        "  i3 = item_def(\"wood\", \"weight\"); i4 = Okay.Inventory.item_info(\"wood\", \"weight\");\n"
        "  i5 = item_def(\"Iron Helm\", \"equip\"); i6 = Okay.Inventory.item_info(\"helm\", \"value\");\n"
        "  i7 = item_def(\"nothing\"); i9 = Okay.Inventory.item_info(\"nothing\"); i8 = Okay.Inventory.item_info(\"wood\", \"value\");\n"
        "  k1 = can_craft(\"plank\"); k2 = craft(\"Plank\", 0); k3 = Okay.Inventory.craft(\"plank\");\n"
        "  k4 = can_craft(\"plank\"); k5 = Okay.Inventory.can_craft(\"plank\", \"Rock\");\n"
        "  p1 = spawn_pickup(\"plank\", 2, 5, 0, 0); p2 = Okay.Inventory.spawn_pickup(\"wood\", 1, Vector3(1, 2, 3));\n"
        "  l1 = loot_roll(path, \"Chest\"); l2 = Okay.Inventory.roll_loot(path);\n"
        "}\n", &err));
    scene.Start();
    auto V = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK(V("i1").AsString() == "Wood" && V("i2").AsString() == "Wood");
    CHECK(V("i3").AsFloat() == 0.5f && V("i4").AsFloat() == 0.5f);
    CHECK(V("i5").AsString() == "head" && V("i6").AsString().empty() && V("i8").AsString() == "3");
    CHECK(V("i7").AsString() == V("i9").AsString());                 // an unknown item: both names give the same answer
    CHECK(V("k1").IsNumber() && V("k1").AsFloat() == 1.0f);
    CHECK(V("k2").IsNumber() && V("k2").AsFloat() == 1.0f);          // 0 times crafts once, as craft always did
    CHECK(V("k3").IsBool() && V("k3").AsBool() && inv->Count("plank") == 2);   // the wood left later comes from the loot roll
    CHECK(V("k4").IsNumber() && V("k4").AsFloat() == 0.0f);          // the wood is used up
    CHECK(V("k5").IsBool() && !V("k5").AsBool());                     // Rock has no Crafting
    GameObject* pk1 = scene.Find(V("p1").AsString());
    GameObject* pk2 = scene.Find(V("p2").AsString());
    CHECK(pk1 && pk1->GetComponent<ItemPickup>() && pk1->GetComponent<ItemPickup>()->count == 2 && pk1->transform->Position().x == 5.0f);
    CHECK(pk2 && pk2->GetComponent<ItemPickup>() && pk2->transform->Position().z == 3.0f);
    CHECK(V("l1").AsFloat() == 2.0f && box->Count("wood") == 2);
    CHECK(V("l2").AsFloat() == 2.0f && inv->Count("wood") == 2);
    LootTable::Forget(loot);
    std::remove(loot.c_str());
}

static void BehaviorNames() {
    RUN_SUITE("behavior tree names: the object may come first when an argument is extra, yes / no stays 1 / 0");
    const std::string tree = "okay_alias_guard.okaybt";
    std::string err;
    CHECK(BehaviorTree::GuardSample().SaveToFile(tree, &err));
    BehaviorTree::Forget(tree);
    Scene scene("S");
    GameObject* hero = scene.CreateGameObject("Hero");
    BehaviorTreeRunner* mine = hero->AddComponent<BehaviorTreeRunner>();
    GameObject* guard = scene.CreateGameObject("Guard");
    BehaviorTreeRunner* theirs = guard->AddComponent<BehaviorTreeRunner>();
    scene.CreateGameObject("Rock");                                  // no Behavior Tree Runner
    ScriptComponent* sc = hero->AddComponent<ScriptComponent>();
    CHECK(sc->LoadSource(
        "var s1 = -1; var s2 = -1; var s3 = false; var s4 = -1; var g1 = 0; var g2 = \"\"; var g3 = 0; var g4 = 0; var g5 = \"x\";\n"
        "var r0 = -1; var r1 = -1; var r2 = false; var t1 = -1; var t2 = false; var t3 = -1; var path = \"okay_alias_guard.okaybt\";\n"
        "function on_start() {\n"
        "  s1 = bt_set(\"hp\", 7); s2 = bt_set(\"Guard\", \"name\", \"Bob\"); s3 = Okay.Behavior.set_value(\"hp\", 8, \"Guard\");\n"
        "  s4 = bt_set(\"Rock\", \"hp\", 1);\n"
        "  g1 = bt_get(\"hp\"); g2 = bt_get(\"Guard\", \"name\"); g3 = Okay.Behavior.value(\"hp\", \"Guard\"); g4 = Okay.Behavior.value(\"hp\");\n"
        "  g5 = bt_get(\"Guard\");\n"
        "  r0 = bt_run(\"no_such_tree.okaybt\"); r1 = bt_run(path); r2 = Okay.Behavior.run(path, \"Guard\");\n"
        "  t1 = bt_stop(); t2 = Okay.Behavior.stop(\"Guard\"); t3 = bt_stop();\n"
        "}\n", &err));
    scene.Start();
    auto V = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK(V("s1").IsNumber() && V("s1").AsFloat() == 1.0f && V("s2").IsNumber() && V("s2").AsFloat() == 1.0f);
    CHECK(V("s3").IsBool() && V("s3").AsBool());
    CHECK(V("s4").IsNumber() && V("s4").AsFloat() == 0.0f);          // no runner: 0, as before (now with a warning)
    CHECK(V("g1").AsFloat() == 7.0f && V("g2").AsString() == "Bob" && V("g3").AsFloat() == 8.0f && V("g4").AsFloat() == 7.0f);
    CHECK(V("g5").IsNumber() && V("g5").AsFloat() == 0.0f);           // one argument is the key: "Guard" is not a key here
    CHECK(V("r0").IsNumber() && V("r0").AsFloat() == 0.0f);          // a missing tree does not start
    CHECK(V("r1").IsNumber() && V("r1").AsFloat() == 1.0f && V("r2").IsBool() && V("r2").AsBool());
    CHECK(V("t1").IsNumber() && V("t1").AsFloat() == 1.0f && V("t2").AsBool() && V("t3").AsFloat() == 1.0f);
    CHECK(!mine->IsRunning() && !theirs->IsRunning() && mine->Tree() && theirs->Tree());
    BehaviorTree::Forget(tree);
    std::remove(tree.c_str());
}

int main() {
    RUN_SUITE("script_vm_aliases");
    MouseNames();
    MouseOutOfRange();
    HitStopNames();
    ObjectNames();
    UiNames();
    AnimNames();
    TransformNames();
    PhysicsNames();
    AudioNames();
    MusicNames();
    ParticleNames();
    WidgetNames();
    StoryNames();
    SpawnerLogicNames();
    InventoryNames();
    NavigationNames();
    InventorySlotNames();
    CraftingLootNames();
    BehaviorNames();
    TEST_MAIN_RESULT();
}
