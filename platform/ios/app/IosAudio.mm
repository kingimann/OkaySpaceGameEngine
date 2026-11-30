// iOS audio output: the RemoteIO audio unit, float32 stereo interleaved at the session's rate, as the host of the engine's
// pull audio device (okay/Platform/PullAudio.hpp, the same device the Xbox WASAPI thread reads; its conversion is tested on
// Linux). The mixer is not touched: it queues into platform::AudioDevice as on every platform, and the render callback
// pulls converted frames. Objective-C++ with ARC. WRITTEN, NOT COMPILED (no Mac here); never run on a device.
//
// Written from Apple's documentation: AVAudioSession (setCategory:error: with AVAudioSessionCategoryAmbient so the ring /
// silent switch and other apps' audio are respected, setActive:error:, sampleRate, AVAudioSessionInterruptionNotification),
// Audio Unit Hosting Guide for iOS (kAudioUnitSubType_RemoteIO, AudioComponentFindNext, AudioComponentInstanceNew,
// kAudioUnitProperty_StreamFormat on the input scope of bus 0, kAudioUnitProperty_SetRenderCallback, AudioUnitInitialize,
// AudioOutputUnitStart / Stop), AudioStreamBasicDescription (kAudioFormatLinearPCM, kAudioFormatFlagIsFloat |
// kAudioFormatFlagIsPacked). No other project's code.
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>

#include "IosAppleGlue.h"

#include <atomic>
#include <cstring>

namespace okay::ios::apple {
namespace {

class RemoteIoHost final : public platform::PullAudioHost {
public:
    bool Format(platform::AudioOutputFormat& out) override {
        AVAudioSession* s = [AVAudioSession sharedInstance];
        NSError* e = nil;
        [s setCategory:AVAudioSessionCategoryAmbient error:&e];
        [s setActive:YES error:&e];
        out.rate = s.sampleRate > 0 ? (int)s.sampleRate : 48000;
        out.channels = 2;
        rate_ = out.rate;
        return true;
    }

    bool Start(platform::PullAudioDevice* dev, std::string& err) override {
        if (!unit_ && !Make(err)) return false;
        dev_.store(dev, std::memory_order_release);
        const OSStatus st = AudioOutputUnitStart(unit_);
        if (st != noErr) { err = "AudioOutputUnitStart failed (" + std::to_string((int)st) + ")"; dev_.store(nullptr); return false; }
        Watch();
        return true;
    }

    void Stop(platform::PullAudioDevice* dev) override {
        if (dev_.load(std::memory_order_acquire) != dev) return;
        if (unit_) AudioOutputUnitStop(unit_);   // returns once the unit stopped calling Render
        dev_.store(nullptr, std::memory_order_release);
    }

private:
    bool Make(std::string& err) {
        AudioComponentDescription d;
        std::memset(&d, 0, sizeof d);
        d.componentType = kAudioUnitType_Output;
        d.componentSubType = kAudioUnitSubType_RemoteIO;
        d.componentManufacturer = kAudioUnitManufacturer_Apple;
        AudioComponent comp = AudioComponentFindNext(nullptr, &d);
        if (!comp || AudioComponentInstanceNew(comp, &unit_) != noErr) { err = "no RemoteIO audio unit"; unit_ = nullptr; return false; }
        AudioStreamBasicDescription f;
        std::memset(&f, 0, sizeof f);
        f.mSampleRate = rate_;
        f.mFormatID = kAudioFormatLinearPCM;
        f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        f.mFramesPerPacket = 1;
        f.mChannelsPerFrame = 2;
        f.mBitsPerChannel = 32;
        f.mBytesPerFrame = 8;
        f.mBytesPerPacket = 8;
        AURenderCallbackStruct cb; cb.inputProc = &RemoteIoHost::Render; cb.inputProcRefCon = this;
        if (AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f) != noErr ||
            AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb) != noErr ||
            AudioUnitInitialize(unit_) != noErr) {
            err = "the RemoteIO unit refused float32 stereo";
            AudioComponentInstanceDispose(unit_); unit_ = nullptr;
            return false;
        }
        return true;
    }

    // A phone call or an alarm interrupts the session: stop the unit, start it again when the interruption ends.
    void Watch() {
        if (observer_) return;
        AudioUnit unit = unit_;
        observer_ = [[NSNotificationCenter defaultCenter] addObserverForName:AVAudioSessionInterruptionNotification object:nil
            queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* n) {
                const NSUInteger type = [n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
                if (type == AVAudioSessionInterruptionTypeBegan) AudioOutputUnitStop(unit);
                else { [[AVAudioSession sharedInstance] setActive:YES error:nil]; AudioOutputUnitStart(unit); }
            }];
    }

    // The audio thread. Always fills the whole buffer (silence when there is no device).
    static OSStatus Render(void* ref, AudioUnitRenderActionFlags* flags, const AudioTimeStamp* ts, UInt32 bus, UInt32 frames, AudioBufferList* io) {
        (void)flags; (void)ts; (void)bus;
        RemoteIoHost* self = static_cast<RemoteIoHost*>(ref);
        if (!io || io->mNumberBuffers < 1 || !io->mBuffers[0].mData) return noErr;
        float* out = static_cast<float*>(io->mBuffers[0].mData);
        platform::PullAudioDevice* dev = self->dev_.load(std::memory_order_acquire);
        if (dev) dev->Render(out, (int)frames);
        else std::memset(out, 0, (std::size_t)frames * 2 * sizeof(float));
        return noErr;
    }

    AudioUnit unit_ = nullptr;
    int rate_ = 48000;
    std::atomic<platform::PullAudioDevice*> dev_{nullptr};
    id observer_ = nil;
};

} // namespace

platform::PullAudioHost* AudioOutput() {
    static RemoteIoHost host;
    return &host;
}

} // namespace okay::ios::apple
