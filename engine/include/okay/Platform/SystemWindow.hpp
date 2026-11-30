#pragma once
// Shared pieces of the backends whose one window belongs to the system (the Xbox UWP app's CoreWindow, an iOS app's
// view, an Android NativeActivity's window): the window is always full screen, sized and placed by the system, and has no OpenGL context (those apps draw with
// Direct3D or Metal). SystemWindow answers every such call once; a backend only implements what it really has (id, handle,
// size, focus, pixels). MonotonicClock is the steady clock those backends count TicksMs / PerfCounter from, and SystemBackend the backend
// calls they answer alike.
// Pure C++ (no OS headers, no <thread> / <mutex>). Written from Platform.hpp. Used by platform/xbox_uwp, platform/ios and platform/android (its window only).
#include "okay/Platform/Platform.hpp"

#include <chrono>
#include <cstdint>
#include <string>

namespace okay::platform {

class SystemWindow : public Window {
public:
    void GetPosition(int& x, int& y) const override { x = y = 0; }
    void SetTitle(const std::string&) override {}
    void SetSize(int, int) override {}             // sized by the system
    void SetPosition(int, int) override {}
    void SetMinimumSize(int, int) override {}
    void Show() override {}
    void Hide() override {}
    void Raise() override {}
    void Minimize() override {}
    void Restore() override {}
    void SetFullscreen(bool) override {}
    bool IsFullscreen() const override { return true; }
    bool CreateGLContext(const GLAttributes&) override { return false; }   // no OpenGL: Direct3D or Metal
    void DestroyGLContext() override {}
    bool MakeCurrent() override { return false; }
    void SwapBuffers() override {}
    bool SetSwapInterval(int) override { return false; }
    void GetDrawableSize(int& w, int& h) const override { GetSize(w, h); }
};

/// Milliseconds and nanoseconds since the clock was made (std::chrono::steady_clock).
class MonotonicClock {
public:
    std::uint64_t Ms() const { return (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0_).count(); }
    std::uint64_t Ns() const { return (std::uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0_).count(); }
    static constexpr std::uint64_t kNsPerSecond = 1000000000ull;
private:
    std::chrono::steady_clock::time_point t0_ = std::chrono::steady_clock::now();
};

/// The calls such backends answer the same way: our own backend kind, time from a MonotonicClock, no sleeping (the system's
/// frame callback paces the loop; sleeping its thread would stall the app), no OpenGL.
class SystemBackend : public Backend {
public:
    BackendKind Kind() const override { return BackendKind::Own; }
    std::uint64_t TicksMs() override { return clock_.Ms(); }
    std::uint64_t PerfCounter() override { return clock_.Ns(); }
    std::uint64_t PerfFrequency() override { return MonotonicClock::kNsPerSecond; }
    void DelayMs(std::uint32_t) override {}
    void* GLProcAddress(const char*) override { return nullptr; }
    void ReleaseCurrent() override {}
private:
    MonotonicClock clock_;
};

} // namespace okay::platform
