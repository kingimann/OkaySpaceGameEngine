#include "test_framework.hpp"
#include <Okay.hpp>
#include <cstdio>
#include <fstream>
#include "okay/VisualScript/VsApi.hpp"
#include "okay/VisualScript/NodeGraph.hpp"

using namespace okay;

namespace {

void ResetMixer() {
    AudioMixer::sampleRate = 44100;
    AudioMixer::masterVolume = 1.0f;
    AudioMixer::muted = false;
    AudioMixer::focusMuted = false;
    for (int i = 0; i < (int)AudioGroup::Count; ++i) {
        AudioMixer::groupVolume[i] = 1.0f;
        AudioMixer::groupMuted[i] = false;
    }
    AudioMixer::SetListener(Vec3::Zero);
}

AudioSource* MakeSource(Scene& s, const char* name, float value, int count) {
    auto* a = s.CreateGameObject(name)->AddComponent<AudioSource>();
    a->clip = AudioClip::Const(value, count);
    return a;
}

} // namespace

int main() {
    RUN_SUITE("audio_mixer");

    // Pan: centre is unchanged on both sides; hard left silences the right.
    {
        ResetMixer();
        Scene s("Pan"); s.physicsEnabled = false;
        auto* a = MakeSource(s, "A", 0.5f, 64);
        s.Start();
        float st[8] = {0};
        a->Play();
        AudioMixer::RenderStereo(s, st, 4);
        CHECK_NEAR(st[0], 0.5f, 1e-4); CHECK_NEAR(st[1], 0.5f, 1e-4);

        a->pan = -1.0f; a->Play();
        AudioMixer::RenderStereo(s, st, 4);
        CHECK_NEAR(st[0], 0.5f, 1e-4); CHECK_NEAR(st[1], 0.0f, 1e-4);

        a->pan = 0.5f; a->Play();
        AudioMixer::RenderStereo(s, st, 4);
        CHECK_NEAR(st[0], 0.25f, 1e-4); CHECK_NEAR(st[1], 0.5f, 1e-4);
    }

    // Pitch: 2x steps two samples a frame; 0.5x interpolates between samples.
    {
        ResetMixer();
        Scene s("Pitch"); s.physicsEnabled = false;
        auto* a = s.CreateGameObject("A")->AddComponent<AudioSource>();
        a->clip.samples = {0.0f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
        s.Start();
        a->pitch = 2.0f; a->Play();
        float m[3] = {0};
        AudioMixer::Render(s, m, 3);
        CHECK_NEAR(m[0], 0.0f, 1e-4); CHECK_NEAR(m[1], 0.4f, 1e-4); CHECK_NEAR(m[2], 0.8f, 1e-4);
        CHECK(a->Playhead() == 6);

        a->pitch = 0.5f; a->Play();
        AudioMixer::Render(s, m, 3);
        CHECK_NEAR(m[1], 0.1f, 1e-4); CHECK_NEAR(m[2], 0.2f, 1e-4);
    }

    // A clip at half the output rate plays at its own speed (two frames a sample).
    {
        ResetMixer();
        Scene s("Rate"); s.physicsEnabled = false;
        auto* a = s.CreateGameObject("A")->AddComponent<AudioSource>();
        a->clip.samples = {0.0f, 1.0f};
        a->clip.sampleRate = 22050;
        s.Start();
        a->Play();
        float m[3] = {0};
        AudioMixer::Render(s, m, 3);
        CHECK_NEAR(m[1], 0.5f, 1e-4); CHECK_NEAR(m[2], 1.0f, 1e-4);
    }

    // Groups: a group's volume and mute sit under the master.
    {
        ResetMixer();
        Scene s("Groups"); s.physicsEnabled = false;
        auto* music = MakeSource(s, "Music", 0.4f, 64);
        music->group = AudioGroup::Music;
        auto* sfx = MakeSource(s, "Sfx", 0.2f, 64);
        s.Start();
        AudioMixer::groupVolume[(int)AudioGroup::Music] = 0.5f;
        music->Play(); sfx->Play();
        float m[2] = {0};
        AudioMixer::Render(s, m, 2);
        CHECK_NEAR(m[0], 0.4f, 1e-4);   // 0.4*0.5 + 0.2

        AudioMixer::groupMuted[(int)AudioGroup::SFX] = true;
        music->Play(); sfx->Play();
        AudioMixer::Render(s, m, 2);
        CHECK_NEAR(m[0], 0.2f, 1e-4);

        AudioGroup g;
        CHECK(AudioMixer::GroupFromName("MUSIC", g) && g == AudioGroup::Music);
        CHECK(AudioMixer::GroupFromName("voice", g) && g == AudioGroup::Voice);
        CHECK(!AudioMixer::GroupFromName("drums", g));
    }

    // One-shots overlap on one source, run out on their own, and leave the
    // main clip alone.
    {
        ResetMixer();
        Scene s("Shots"); s.physicsEnabled = false;
        auto* a = MakeSource(s, "A", 0.1f, 4);
        s.Start();
        a->PlayOneShot(AudioClip::Const(0.2f, 3));
        a->PlayOneShot(AudioClip::Const(0.3f, 3), 0.5f);
        CHECK(a->ActiveOneShots() == 2);
        CHECK(!a->IsPlaying());
        float m[4] = {0};
        int n = AudioMixer::Render(s, m, 4);
        CHECK(n == 1);
        CHECK_NEAR(m[0], 0.35f, 1e-4);  // 0.2 + 0.3*0.5
        CHECK_NEAR(m[3], 0.0f, 1e-4);
        CHECK(a->ActiveOneShots() == 0);

        for (int i = 0; i < 40; ++i) a->PlayOneShot();
        CHECK(a->ActiveOneShots() == AudioSource::kMaxOneShots);
        a->Stop();
        CHECK(a->ActiveOneShots() == 0);
    }

    // #888 finding 148: Pause freezes the clip and its one-shots; Resume continues only what was paused, and never
    // restarts a clip that was stopped or ran out.
    {
        ResetMixer();
        Scene s("PauseShots"); s.physicsEnabled = false;
        auto* a = MakeSource(s, "A", 0.1f, 8);
        s.Start();
        a->PlayOneShot(AudioClip::Const(0.2f, 8));
        a->Pause();
        CHECK(a->IsPaused());
        float m[4] = {0};
        AudioMixer::Render(s, m, 4);
        CHECK_NEAR(m[0], 0.0f, 1e-6);           // the one-shot is silent while paused
        CHECK(a->ActiveOneShots() == 1);        // and kept, not played out
        a->Resume();
        CHECK(!a->IsPaused());
        CHECK(!a->IsPlaying());                 // the clip was not playing before Pause: Resume does not start it
        AudioMixer::Render(s, m, 4);
        CHECK_NEAR(m[0], 0.2f, 1e-4);           // the one-shot carries on
        AudioMixer::Render(s, m, 4);            // its last 4 of 8 samples
        CHECK_NEAR(m[0], 0.2f, 1e-4);
        AudioMixer::Render(s, m, 4);            // nothing left: it is dropped
        CHECK(a->ActiveOneShots() == 0);

        a->Play();
        AudioMixer::Render(s, m, 4);            // half the 8-sample clip
        a->Pause();
        CHECK(!a->IsPlaying());
        AudioMixer::Render(s, m, 4);
        CHECK_NEAR(m[0], 0.0f, 1e-6);
        a->Resume();
        CHECK(a->IsPlaying());
        AudioMixer::Render(s, m, 4);            // the other half, not the start again
        CHECK_NEAR(m[0], 0.1f, 1e-4);
        AudioMixer::Render(s, m, 4);            // ran out
        CHECK(!a->IsPlaying());
        a->Resume();                            // not paused: nothing to continue
        CHECK(!a->IsPlaying());
        a->Pause(); a->Stop();                  // Stop clears the pause
        CHECK(!a->IsPaused());
    }

    // Rolloff curves: all full at min and silent at max; inverse is half at 2x min.
    {
        AudioSource a;
        a.minDistance = 2.0f; a.maxDistance = 40.0f;
        for (int r = 0; r <= (int)AudioRolloff::Logarithmic; ++r) {
            a.rolloff = (AudioRolloff)r;
            CHECK_NEAR(AudioMixer::Attenuation(a, 1.0f), 1.0f, 1e-5);
            CHECK_NEAR(AudioMixer::Attenuation(a, 40.0f), 0.0f, 1e-5);
            const float mid = AudioMixer::Attenuation(a, 10.0f);
            CHECK(mid > 0.0f && mid < 1.0f);
        }
        a.rolloff = AudioRolloff::Inverse;
        CHECK_NEAR(AudioMixer::Attenuation(a, 4.0f), 0.5f, 1e-4);
        a.rolloff = AudioRolloff::Logarithmic;
        const float lg = AudioMixer::Attenuation(a, 10.0f);
        a.rolloff = AudioRolloff::Linear;
        CHECK(lg < AudioMixer::Attenuation(a, 10.0f));   // log drops faster up close
    }

    // 3D pan: a source to the listener's right is louder on the right.
    {
        ResetMixer();
        Scene s("Spatial"); s.physicsEnabled = false;
        auto* a = MakeSource(s, "A", 1.0f, 64);
        a->spatial = true; a->minDistance = 10.0f; a->maxDistance = 20.0f;
        s.Start();
        a->transform->localPosition = {3, 0, 0};
        AudioMixer::SetListener({0, 0, 0}, {1, 0, 0});
        float st[4] = {0};
        a->Play();
        AudioMixer::RenderStereo(s, st, 2);
        CHECK_NEAR(st[1], 1.0f, 1e-4);
        CHECK_NEAR(st[0], 1.0f - AudioMixer::kSpatialPan, 1e-4);   // far ear still hears it

        a->transform->localPosition = {0, 0, 3};   // straight ahead -> centred
        a->Play();
        AudioMixer::RenderStereo(s, st, 2);
        CHECK_NEAR(st[0], 1.0f, 1e-4); CHECK_NEAR(st[1], 1.0f, 1e-4);

        AudioMixer::SetListener({0, 0, 0});      // no facing -> no 3D pan
        a->transform->localPosition = {3, 0, 0};
        a->Play();
        AudioMixer::RenderStereo(s, st, 2);
        CHECK_NEAR(st[0], 1.0f, 1e-4);
    }

    // The new fields survive a save and load; an old line without them loads
    // with the defaults.
    {
        ResetMixer();
        Scene s("Save"); s.physicsEnabled = false;
        auto* a = s.CreateGameObject("Speaker")->AddComponent<AudioSource>();
        a->pitch = 1.5f; a->pan = -0.25f; a->group = AudioGroup::Voice;
        a->spatial = true; a->rolloff = AudioRolloff::Logarithmic;
        const std::string path = "test_audio_mixer.okayscene";
        CHECK(SceneSerializer::SaveToFile(s, path));
        Scene back("Back");
        CHECK(SceneSerializer::LoadFromFile(back, path));
        GameObject* sp = back.Find("Speaker");
        auto* b = sp ? sp->GetComponent<AudioSource>() : nullptr;
        CHECK(b != nullptr);
        if (b) {
            CHECK_NEAR(b->pitch, 1.5f, 1e-4);
            CHECK_NEAR(b->pan, -0.25f, 1e-4);
            CHECK(b->group == AudioGroup::Voice);
            CHECK(b->rolloff == AudioRolloff::Logarithmic);
        }
        std::remove(path.c_str());
    }

    // ---- Player settings: saved to Prefs and read back ----
    {
        ResetMixer();
        Prefs::Clear();
        AudioMixer::masterVolume = 0.6f;
        AudioMixer::groupVolume[(int)AudioGroup::Music] = 0.25f;
        AudioMixer::groupMuted[(int)AudioGroup::Voice] = true;
        AudioMixer::SaveSettings();
        CHECK_NEAR(Prefs::GetFloat("audio.music", -1.0f), 0.25f, 1e-4);
        const std::string path = "test_audio_settings.okayprefs";
        CHECK(Prefs::Save(path));
        ResetMixer();
        Prefs::Clear();
        CHECK(Prefs::Load(path));
        AudioMixer::LoadSettings();
        CHECK_NEAR(AudioMixer::masterVolume, 0.6f, 1e-4);
        CHECK_NEAR(AudioMixer::groupVolume[(int)AudioGroup::Music], 0.25f, 1e-4);
        CHECK(AudioMixer::groupMuted[(int)AudioGroup::Voice]);
        CHECK(!AudioMixer::groupMuted[(int)AudioGroup::SFX]);
        // Keys that aren't saved leave the current value alone.
        Prefs::Clear();
        AudioMixer::masterVolume = 0.8f;
        AudioMixer::LoadSettings();
        CHECK_NEAR(AudioMixer::masterVolume, 0.8f, 1e-4);
        std::remove(path.c_str());
        Prefs::Clear();
    }

    // ---- Focus mute silences without touching the saved master; peaks meter the output ----
    {
        ResetMixer();
        Scene s;
        auto* a = MakeSource(s, "Tone", 0.5f, 64);
        a->Play();
        float out[64];
        AudioMixer::Render(s, out, 32);
        CHECK_NEAR(AudioMixer::peak[0], 0.5f, 1e-4);
        CHECK_NEAR(AudioMixer::peak[1], 0.5f, 1e-4);
        AudioMixer::focusMuted = true;
        AudioMixer::Render(s, out, 32);
        CHECK_NEAR(out[0], 0.0f, 1e-6);
        CHECK_NEAR(AudioMixer::masterVolume, 1.0f, 1e-6);
        AudioMixer::focusMuted = false;
    }

    // ---- Pause menu: Volume, Music and Effects sliders drive the mixer ----
    {
        ResetMixer();
        AudioMixer::groupVolume[(int)AudioGroup::Music] = 0.4f;
        Scene s;
        auto* pm = s.CreateGameObject("Menu")->AddComponent<PauseMenu>();
        CHECK(pm->EnsureBuilt() != nullptr);
        auto slider = [&](const char* n) { GameObject* o = s.Find(n); return o ? o->GetComponent<UISlider>() : nullptr; };
        UISlider* music = slider("Pause_Music"); UISlider* fx = slider("Pause_Effects"); UISlider* vol = slider("Pause_Volume");
        CHECK(music && fx && vol);
        if (music && fx && vol) {
            CHECK_NEAR(music->value, 0.4f, 1e-4);   // starts at the mixer's level
            pm->Pause();
            music->value = 0.1f; fx->value = 0.3f; vol->value = 0.7f;
            pm->Update(0.016f);
            CHECK_NEAR(AudioMixer::groupVolume[(int)AudioGroup::Music], 0.1f, 1e-4);
            CHECK_NEAR(AudioMixer::groupVolume[(int)AudioGroup::SFX], 0.3f, 1e-4);
            CHECK_NEAR(AudioMixer::groupVolume[(int)AudioGroup::UI], 0.3f, 1e-4);
            CHECK_NEAR(AudioMixer::masterVolume, 0.7f, 1e-4);
            pm->Resume();
        }
    }

    // ---- Scripts and visual scripts share the Audio bindings ----
    {
        CHECK(vs::VsApiFind("Audio.SetGroupVolume/2") != nullptr);
        CHECK(vs::VsApiFind("Audio.GetGroupVolume/1") != nullptr);
        CHECK(vs::VsApiFind("Audio.MuteGroup/2") != nullptr);
        CHECK(vs::VsApiFind("Audio.masterVolume=") != nullptr);
        CHECK(vs::MakeApiNode("Audio.SetGroupVolume/2") != nullptr);
    }

    ResetMixer();
    TEST_MAIN_RESULT();
}
