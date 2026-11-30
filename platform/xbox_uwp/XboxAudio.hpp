#pragma once
// Audio output for the Xbox UWP build. The device itself (lock-free ring, format / channel / rate conversion, the pull device the
// WASAPI render thread reads) moved to okay/Platform/PullAudio.hpp on 2026-11-30, so the iOS port shares it; these are its
// Xbox names, kept so XboxWasapi.hpp, the backend and the tests read as before. XboxWasapi.hpp is the Windows-only part.
// UNVERIFIED on Windows; the conversion is tested on Linux.
#include "okay/Platform/PullAudio.hpp"

namespace okay::xbox {

using ByteRing = platform::ByteRing;
using platform::S16ToF32;
using platform::F32ToS16;
using platform::MapChannels;
using AudioOutputFormat = platform::AudioOutputFormat;
using AudioHost = platform::PullAudioHost;
using UwpAudioDevice = platform::PullAudioDevice;

} // namespace okay::xbox
