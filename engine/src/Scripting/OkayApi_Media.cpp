// OkayEngine script API bodies: Audio, Animation, UI, Camera (docs/scripting/okay_api.md).
// Each calls the engine's own classes; written for this engine, no other engine's code.
#include "OkayApiInternal.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Audio/AudioLoad.hpp"
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Components/AnimControl.hpp"
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/Animator.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/CameraFollow.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/MusicPlayer.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Core/SafeCast.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UIButton.hpp"
#include "okay/Components/UIImage.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIProgressBar.hpp"
#include "okay/Components/UISlider.hpp"
#include "okay/Components/UIToggle.hpp"
#include "okay/Core/ScriptPaths.hpp"
#include "okay/Math/Mathf.hpp"
#include <algorithm>
#include <cmath>

namespace okay::okayapi {

namespace {
GameObject* Me(GameObject* self, const V& v) { return NeedObject(self, v, self, "object"); }

// ---- Audio ----
AudioSource& SourceOf(GameObject* g, bool add) {
    if (AudioSource* s = g->GetComponent<AudioSource>()) return *s;
    if (add) return *g->AddComponent<AudioSource>();
    throw ScriptApiError("'" + g->name + "' has no AudioSource (add one in the Inspector)");
}
void LoadClip(AudioSource& src, const std::string& path) {
    if (!ScriptAssetPathOk(path, "Okay.Audio")) throw ScriptApiError("'" + path + "' is not a file inside the game");
    std::string err;
    const AudioAttach r = AttachAudioFile(src, SceneSerializer::GameFile(path), &err);
    if (!src.HasAudio()) throw ScriptApiError("couldn't load the sound '" + path + "'" + (err.empty() ? "" : ": " + err));
    (void)r;
    src.clipPath = path;
}
int GroupOf(const V& v) {
    AudioGroup g;
    if (!AudioMixer::GroupFromName(v.AsString().c_str(), g))
        throw ScriptApiError("There's no audio group called \"" + v.AsString() + "\" (use Music, SFX, UI or Voice)");
    return (int)g;
}
// A short-lived object that plays one sound and removes itself when it is done.
void OneShot(GameObject* self, const std::string& path, float volume, const Vec3* at) {
    Scene& s = NeedScene(self);
    GameObject* g = s.CreateGameObject("One-shot sound");
    AudioSource& src = *g->AddComponent<AudioSource>();
    try { LoadClip(src, path); } catch (...) { s.Destroy(g); throw; }
    src.volume = Mathf::Clamp(volume, 0.0f, 1.0f);
    if (at) { src.spatial = true; if (g->transform) g->transform->SetPosition(*at); }
    src.Play();
    s.Destroy(g, std::max(0.05f, src.Duration() + 0.1f));
}

// ---- Animation ----
// The object's state machine, else one on its model (a child) or above it: where a character keeps it, and what
// OkayScript's anim_* and the visual-script nodes have always looked at (AnimControl.hpp).
AnimStateMachine& MachineOf(GameObject* g) {
    if (AnimStateMachine* m = FindAnimComponent<AnimStateMachine>(g)) return *m;
    throw ScriptApiError("'" + g->name + "' has no AnimStateMachine (add one in the Inspector)");
}

// ---- Camera ----
Camera& CameraOf(GameObject* self, const V& v) {
    GameObject* g = ObjectArg(self, v, nullptr);
    if (IsDefaultTarget(v)) {
        Scene* s = SceneOf(self);
        if (!s || !s->mainCamera) throw ScriptApiError("the scene has no main camera");
        return *s->mainCamera;
    }
    if (!g) NeedObject(self, v, nullptr, "camera");
    return Need<Camera>(g, "Camera");
}
}

V AudioPlay(GameObject* self, Args& a) {
    const std::string clip = a[0].AsString();
    AudioSource& src = SourceOf(Me(self, a[1]), !clip.empty());
    if (!clip.empty() && (clip != src.clipPath || !src.HasAudio())) LoadClip(src, clip);   // a scene names the file but has not loaded it yet
    if (!src.HasAudio()) throw ScriptApiError("the AudioSource has no sound to play (give Okay.Audio.play a file)");
    src.Play();
    return V();
}
V AudioStop(GameObject* self, Args& a) { SourceOf(Me(self, a[0]), false).Stop(); return V(); }
V AudioPause(GameObject* self, Args& a) { SourceOf(Me(self, a[0]), false).Pause(); return V(); }
V AudioResume(GameObject* self, Args& a) { SourceOf(Me(self, a[0]), false).Resume(); return V(); }
V AudioIsPlaying(GameObject* self, Args& a) { return V(SourceOf(Me(self, a[0]), false).IsPlaying()); }
V AudioSetVolume(GameObject* self, Args& a) { SourceOf(Me(self, a[1]), false).volume = Mathf::Clamp(a[0].AsFloat(), 0.0f, 1.0f); return V(); }
V AudioSetPitch(GameObject* self, Args& a) {
    const float p = a[0].AsFloat();
    if (!std::isfinite(p) || p <= 0.0f) throw ScriptApiError("a pitch must be more than 0");
    SourceOf(Me(self, a[1]), false).pitch = p;
    return V();
}
V AudioSetLooping(GameObject* self, Args& a) { SourceOf(Me(self, a[1]), false).loop = a[0].AsBool(); return V(); }
V AudioSet3d(GameObject* self, Args& a) { SourceOf(Me(self, a[1]), false).spatial = a[0].AsBool(); return V(); }
V AudioOneShot(GameObject* self, Args& a) { OneShot(self, a[0].AsString(), a[1].AsFloat(), nullptr); return V(); }
V AudioOneShotAt(GameObject* self, Args& a) { const Vec3 p = a[1].AsVec3(); OneShot(self, a[0].AsString(), a[2].AsFloat(), &p); return V(); }
V AudioSetGroupVolume(GameObject*, Args& a) { AudioMixer::groupVolume[GroupOf(a[0])] = Mathf::Clamp(a[1].AsFloat(), 0.0f, 1.0f); return V(); }
V AudioGroupVolume(GameObject*, Args& a) { return V(AudioMixer::groupVolume[GroupOf(a[0])]); }
// The whole mix. A NaN volume is ignored: it passes a clamp and would turn every sound into NaN (#888 F48).
V AudioSetMasterVolume(GameObject*, Args& a) {
    const float v = a[0].AsFloat();
    if (!std::isnan(v)) AudioMixer::masterVolume = Mathf::Clamp(v, 0.0f, 1.0f);
    return V();
}
V AudioMasterVolume(GameObject*, Args&) { return V(AudioMixer::masterVolume); }
V AudioSetMuted(GameObject*, Args& a) { AudioMixer::muted = a[0].AsBool(); return V(); }
V AudioMuteGroup(GameObject*, Args& a) { AudioMixer::groupMuted[GroupOf(a[0])] = a[1].AsBool(); return V(); }
V AudioSetDucking(GameObject*, Args& a) {
    AudioMixer::duckMusicUnderVoice = a[0].AsBool();
    const float level = a[1].AsFloat();
    if (level >= 0.0f) AudioMixer::duckLevel = Mathf::Clamp(level, 0.0f, 1.0f);   // -1 (and NaN) keep the level
    return V();
}

// ---- Audio: the scene's MusicPlayer (the first one, wherever it sits) ----
MusicPlayer& MusicOf(GameObject* self) {
    std::vector<MusicPlayer*> all = NeedScene(self).FindObjectsOfType<MusicPlayer>();
    if (all.empty()) throw ScriptApiError("the scene has no MusicPlayer (add one in the Inspector)");
    return *all.front();
}
V AudioMusicPlay(GameObject* self, Args& a) {
    MusicPlayer& m = MusicOf(self);
    if (a[0].IsString() && !a[0].AsString().empty()) return V(m.Play(a[0].AsString()));
    if (a[0].IsNumber()) return V(m.Play(SafeInt(a[0].AsFloat())));
    return V(m.Play(m.CurrentIndex() < 0 ? 0 : m.CurrentIndex()));
}
V AudioMusicNext(GameObject* self, Args&) { MusicOf(self).Next(); return V(); }
V AudioMusicPrevious(GameObject* self, Args&) { MusicOf(self).Previous(); return V(); }
V AudioMusicStop(GameObject* self, Args& a) { MusicOf(self).Stop(a[0].AsFloat()); return V(); }
V AudioMusicPause(GameObject* self, Args&) { MusicOf(self).Pause(); return V(); }
V AudioMusicResume(GameObject* self, Args&) { MusicOf(self).Resume(); return V(); }

// ---- Particles ----
V ParticlesEmit(GameObject* self, Args& a) {
    Need<ParticleSystem>(Me(self, a[1]), "ParticleSystem").Emit(SafeInt(a[0].AsFloat()));
    return V();
}
V ParticlesSetPlaying(GameObject* self, Args& a) {
    // Play(), not the raw flag: it starts a new cycle on a stopped or finished one-shot.
    ParticleSystem& ps = Need<ParticleSystem>(Me(self, a[1]), "ParticleSystem");
    if (a[0].AsBool()) ps.Play(); else ps.Stop();
    return V();
}
V ParticlesAlive(GameObject* self, Args& a) { return V((float)Need<ParticleSystem>(Me(self, a[0]), "ParticleSystem").AliveCount()); }

V AnimationSetNumber(GameObject* self, Args& a) { MachineOf(Me(self, a[2])).SetFloat(a[0].AsString(), a[1].AsFloat()); return V(); }
V AnimationNumber(GameObject* self, Args& a) { return V(MachineOf(Me(self, a[1])).GetFloat(a[0].AsString())); }
V AnimationSetFlag(GameObject* self, Args& a) { MachineOf(Me(self, a[2])).SetBool(a[0].AsString(), a[1].AsBool()); return V(); }
V AnimationFlag(GameObject* self, Args& a) { return V(MachineOf(Me(self, a[1])).GetBool(a[0].AsString())); }
V AnimationFire(GameObject* self, Args& a) { MachineOf(Me(self, a[1])).SetTrigger(a[0].AsString()); return V(); }
V AnimationGoTo(GameObject* self, Args& a) {
    return V(MachineOf(Me(self, a[2])).GoTo(a[0].AsString(), std::max(0.0f, a[1].AsFloat())));
}
V AnimationState(GameObject* self, Args& a) { return V(MachineOf(Me(self, a[0])).Current()); }
V AnimationSetSpeed(GameObject* self, Args& a) { Need<Animator>(Me(self, a[1]), "Animator").speed = a[0].AsFloat(); return V(); }

// ---- UI ----
V UISetText(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const std::string t = a[0].AsString();
    bool any = false;
    if (auto* c = g->GetComponent<TextRenderer>()) { c->text = t; any = true; }
    if (auto* c = g->GetComponent<UIButton>()) { c->label = t; any = true; }
    if (auto* c = g->GetComponent<UIToggle>()) { c->label = t; any = true; }
    if (auto* c = g->GetComponent<UIInputField>()) { c->text = t; any = true; }
    if (!any) throw ScriptApiError("'" + g->name + "' has no TextRenderer, UIButton, UIToggle or UIInputField to show text");
    return V();
}
V UIText(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    if (auto* c = g->GetComponent<UIInputField>()) return V(c->text);
    if (auto* c = g->GetComponent<TextRenderer>()) return V(c->text);
    if (auto* c = g->GetComponent<UIButton>()) return V(c->label);
    if (auto* c = g->GetComponent<UIToggle>()) return V(c->label);
    throw ScriptApiError("'" + g->name + "' shows no text");
}
V UIWasClicked(GameObject* self, Args& a) { return V(Need<UIButton>(Me(self, a[0]), "UIButton").WasClicked()); }
V UISetImage(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const std::string path = a[0].AsString();
    if (!path.empty() && !ScriptAssetPathOk(path, "Okay.UI.set_image")) throw ScriptApiError("'" + path + "' is not a file inside the game");
    if (auto* c = g->GetComponent<UIImage>()) { c->texture = path; return V(); }
    if (auto* c = g->GetComponent<SpriteRenderer>()) { c->texture = path; return V(); }
    throw ScriptApiError("'" + g->name + "' has no UIImage or SpriteRenderer");
}
V UISetColor(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const Vec3 v = a[0].AsVec3();
    bool any = false;
    auto tint = [&](Color& c) { c = Color{v.x, v.y, v.z, c.a}; any = true; };
    if (auto* c = g->GetComponent<TextRenderer>()) tint(c->color);
    if (auto* c = g->GetComponent<UIImage>()) tint(c->color);
    if (auto* c = g->GetComponent<SpriteRenderer>()) tint(c->color);
    if (auto* c = g->GetComponent<MeshRenderer>()) tint(c->color);
    if (!any) throw ScriptApiError("'" + g->name + "' has nothing to tint (text, image, sprite or mesh)");
    return V();
}
V UIShow(GameObject* self, Args& a) { Me(self, a[0])->active = true; return V(); }
V UIHide(GameObject* self, Args& a) { Me(self, a[0])->active = false; return V(); }
V UISetProgress(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const float v = Mathf::Clamp(a[0].AsFloat(), 0.0f, 1.0f);
    if (auto* c = g->GetComponent<UIProgressBar>()) { c->value = v; return V(); }
    if (auto* c = g->GetComponent<UISlider>()) { c->value = c->minValue + (c->maxValue - c->minValue) * v; return V(); }
    throw ScriptApiError("'" + g->name + "' has no UIProgressBar or UISlider");
}
V UIProgress(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    if (auto* c = g->GetComponent<UIProgressBar>()) return V(c->value);
    if (auto* c = g->GetComponent<UISlider>()) {
        const float span = c->maxValue - c->minValue;
        return V(span != 0.0f ? (c->value - c->minValue) / span : 0.0f);
    }
    throw ScriptApiError("'" + g->name + "' has no UIProgressBar or UISlider");
}
V UISetClickable(GameObject* self, Args& a) { Need<UIButton>(Me(self, a[1]), "UIButton").interactable = a[0].AsBool(); return V(); }

// ---- Camera ----
V CameraMain(GameObject* self, Args&) {
    Scene* s = SceneOf(self);
    return Obj(s && s->mainCamera ? s->mainCamera->gameObject : nullptr);
}
V CameraSetMain(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    NeedScene(self).mainCamera = &Need<Camera>(g, "Camera");
    return V();
}
V CameraFollow(GameObject* self, Args& a) {
    Camera& cam = CameraOf(self, a[2]);
    GameObject* subject = ObjectArg(self, a[0], nullptr);
    auto* f = cam.gameObject->GetComponent<okay::CameraFollow>();
    if (!f) f = cam.gameObject->AddComponent<okay::CameraFollow>();
    f->targetName = subject ? subject->name : std::string();
    f->smoothing = std::max(0.0f, a[1].AsFloat());
    return V();
}
V CameraFov(GameObject* self, Args& a) { return V(CameraOf(self, a[0]).fieldOfView); }
V CameraSetFov(GameObject* self, Args& a) {
    const float d = a[0].AsFloat();
    if (!std::isfinite(d) || d <= 0.0f || d >= 180.0f) throw ScriptApiError("a field of view is between 0 and 180 degrees");
    CameraOf(self, a[1]).fieldOfView = d;
    return V();
}
V CameraSetZoom(GameObject* self, Args& a) {
    const float z = a[0].AsFloat();
    if (!std::isfinite(z) || z <= 0.0f) throw ScriptApiError("a zoom size must be more than 0");
    CameraOf(self, a[1]).orthographicSize = z;
    return V();
}
V CameraScreenToWorld(GameObject* self, Args& a) {
    const Vec3 sp = a[0].AsVec3();
    return V(CameraOf(self, a[2]).ScreenToWorldPoint(sp.x, sp.y, a[1].AsFloat(), UICanvas::Width(), UICanvas::Height()));
}
V CameraWorldToScreen(GameObject* self, Args& a) {
    Vec2 out;
    float depth = 0.0f;
    CameraOf(self, a[1]).WorldToScreen(a[0].AsVec3(), UICanvas::Width(), UICanvas::Height(), out, &depth);
    return V(Vec3{out.x, out.y, depth});
}
V CameraShake(GameObject* self, Args& a) {
    Camera& cam = CameraOf(self, a[2]);
    const float strength = Mathf::Clamp(a[0].AsFloat(), 0.0f, 1.0f), seconds = a[1].AsFloat();
    if (seconds > 0.0f && std::isfinite(seconds)) cam.shakeRecovery = std::max(0.01f, (cam.ShakeTrauma() + strength) / seconds);
    cam.Shake(strength);
    return V();
}

} // namespace okay::okayapi
