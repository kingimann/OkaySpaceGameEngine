// okay::platform's backend on Android: one full-screen window drawn with EGL and OpenGL ES 3.0, touch / keys / back /
// gamepads from the activity's input queue, AAudio output, the lifecycle as platform events, the per-app folders, the safe
// area and the device status. The engine's Platform.cpp asks CreateOwnBackend() for it (cmake/OkayPlatform.cmake adds this
// file when the target is Android).
//
// Written by us from the NDK reference: <EGL/egl.h> (eglGetDisplay, eglInitialize, eglChooseConfig with EGL_OPENGL_ES3_BIT,
// eglCreateContext with EGL_CONTEXT_CLIENT_VERSION 3, eglCreateWindowSurface, eglSwapBuffers, eglSwapInterval),
// <GLES3/gl3.h> and the GLSL ES 3.00 specification (the present shader), <android/input.h> (AInputEvent_getType /
// getSource / getDeviceId, AKeyEvent_*, AMotionEvent_*), <aaudio/AAudio.h> (AAudioStreamBuilder, the data and error
// callbacks), <android/native_window.h> and <android/configuration.h>. Android only.
//
// What the window does: the player draws with the software painter (okayui/soft) into an RGBA frame and calls PresentPixels;
// this uploads it to a GLES texture and draws one full-screen quad. The frame is the screen size divided by a whole number
// so its long side is at most 1280 pixels (OKAY_ANDROID_MAX_SIDE changes that), because the 3D view is rendered on the CPU.
// A second (hidden) window for the desktop OpenGL 3D renderer is refused, so the player uses its software 3D renderer.
// The OkaySpace app (AndroidAppMain.cpp, TheApp().windowInDp) is different: its window is measured in dp (AndroidDevice.hpp
// DpWindowSize) and its frame is the screen's full pixels, so its OkayUI host lays out in dp and draws as sharp as the screen is.
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/SystemWindow.hpp"   // SystemWindow: the calls a system-owned full-screen window answers alike
#include "../../../engine/src/Platform/Internal.hpp"
#include "AndroidApp.hpp"
#include "AndroidJni.hpp"
#include "../AndroidDevice.hpp"
#include "../AndroidInput.hpp"
#include "okay/Components/UISafeArea.hpp"
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/MobileSettings.hpp"   // AndroidManifestPermissions
#include "okay/Platform/NativeHttp.hpp"       // SetPlatformClient
#include "okay/Platform/Account/AccountDetail.hpp"   // SetPlatformSecretStore
#include "../AndroidAssets.hpp"
#include <algorithm>
#include <android/asset_manager.h>
#include <android/window.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <aaudio/AAudio.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

// Our key, source and motion numbers (AndroidInput.hpp, written from the Java documentation) must be the NDK's.
static_assert(okay::android::keycode::Back == AKEYCODE_BACK && okay::android::keycode::A == AKEYCODE_A && okay::android::keycode::Z == AKEYCODE_Z, "keycodes");
static_assert(okay::android::keycode::N0 == AKEYCODE_0 && okay::android::keycode::N9 == AKEYCODE_9 && okay::android::keycode::Enter == AKEYCODE_ENTER, "keycodes");
static_assert(okay::android::keycode::Del == AKEYCODE_DEL && okay::android::keycode::ForwardDel == AKEYCODE_FORWARD_DEL && okay::android::keycode::Escape == AKEYCODE_ESCAPE, "keycodes");
static_assert(okay::android::keycode::DpadUp == AKEYCODE_DPAD_UP && okay::android::keycode::DpadCenter == AKEYCODE_DPAD_CENTER && okay::android::keycode::Menu == AKEYCODE_MENU, "keycodes");
static_assert(okay::android::keycode::ButtonA == AKEYCODE_BUTTON_A && okay::android::keycode::ButtonMode == AKEYCODE_BUTTON_MODE && okay::android::keycode::ButtonThumbR == AKEYCODE_BUTTON_THUMBR, "keycodes");
static_assert(okay::android::keycode::F1 == AKEYCODE_F1 && okay::android::keycode::F12 == AKEYCODE_F12 && okay::android::keycode::Numpad0 == AKEYCODE_NUMPAD_0, "keycodes");
static_assert(okay::android::keycode::NumpadEnter == AKEYCODE_NUMPAD_ENTER && okay::android::keycode::Insert == AKEYCODE_INSERT && okay::android::keycode::MoveEnd == AKEYCODE_MOVE_END, "keycodes");
static_assert(okay::android::keycode::Grave == AKEYCODE_GRAVE && okay::android::keycode::Apostrophe == AKEYCODE_APOSTROPHE && okay::android::keycode::PageDown == AKEYCODE_PAGE_DOWN, "keycodes");
static_assert(okay::android::keycode::CtrlRight == AKEYCODE_CTRL_RIGHT && okay::android::keycode::MetaLeft == AKEYCODE_META_LEFT && okay::android::keycode::Sysrq == AKEYCODE_SYSRQ, "keycodes");
static_assert(okay::android::source::Touchscreen == AINPUT_SOURCE_TOUCHSCREEN && okay::android::source::Gamepad == AINPUT_SOURCE_GAMEPAD, "sources");
static_assert(okay::android::source::Joystick == AINPUT_SOURCE_JOYSTICK && okay::android::source::Mouse == AINPUT_SOURCE_MOUSE && okay::android::source::Dpad == AINPUT_SOURCE_DPAD, "sources");
static_assert(okay::android::motion::PointerDown == AMOTION_EVENT_ACTION_POINTER_DOWN && okay::android::motion::PointerIndexShift == AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT, "motion");
static_assert(okay::android::motion::PointerIndexMask == AMOTION_EVENT_ACTION_POINTER_INDEX_MASK && okay::android::motion::Cancel == AMOTION_EVENT_ACTION_CANCEL, "motion");
static_assert(okay::android::motion::AxisRz == AMOTION_EVENT_AXIS_RZ && okay::android::motion::AxisHatY == AMOTION_EVENT_AXIS_HAT_Y && okay::android::motion::AxisBrake == AMOTION_EVENT_AXIS_BRAKE, "axes");
static_assert(okay::android::meta::Ctrl == AMETA_CTRL_ON && okay::android::meta::CapsLock == AMETA_CAPS_LOCK_ON && okay::android::meta::MetaKey == AMETA_META_ON, "meta");

namespace okay::platform {
namespace {

using namespace okay::android;

uint64_t NowNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

class AndroidBackend;
AndroidBackend* g_backend = nullptr;

// ---- Audio (AAudio) -------------------------------------------------------------------------------------------------------
class AAudioDevice : public AudioDevice {
public:
    ~AAudioDevice() override { Close(); }
    bool Open(const AudioSpec& want, std::string& err) {
        want_ = want;
        AAudioStreamBuilder* b = nullptr;
        if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) { err = "AAudio_createStreamBuilder failed"; return false; }
        AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(b, want.channels > 0 ? want.channels : 2);
        if (want.freq > 0) AAudioStreamBuilder_setSampleRate(b, want.freq);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setDataCallback(b, &AAudioDevice::OnData, this);
        AAudioStreamBuilder_setErrorCallback(b, &AAudioDevice::OnError, this);
        const aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream_);
        AAudioStreamBuilder_delete(b);
        if (r != AAUDIO_OK) { err = std::string("AAudio could not open an output stream: ") + AAudio_convertResultToText(r); stream_ = nullptr; return false; }
        spec_ = want;
        spec_.freq = AAudioStream_getSampleRate(stream_);
        spec_.channels = AAudioStream_getChannelCount(stream_);
        spec_.format = want.format;   // S16 queued data is turned into floats in Queue
        // Half a second of queue: the player tops it up every frame.
        ring_.assign((size_t)spec_.freq * (size_t)spec_.channels / 2 + 1, 0.0f);
        head_ = tail_ = 0;
        return true;
    }
    void Close() {
        if (stream_) { AAudioStream_requestStop(stream_); AAudioStream_close(stream_); stream_ = nullptr; }
    }
    const AudioSpec& Spec() const override { return spec_; }
    void Pause(bool paused) override {
        paused_ = paused;
        Reopen();
        if (!stream_) return;
        if (paused) AAudioStream_requestPause(stream_); else AAudioStream_requestStart(stream_);
    }
    bool Queue(const void* data, uint32_t bytes) override {
        Reopen();
        const size_t cap = ring_.size();
        if (cap < 2) return false;
        const size_t n = spec_.format == SampleFormat::F32 ? bytes / 4 : bytes / 2;
        size_t h = head_.load(std::memory_order_relaxed);
        const size_t t = tail_.load(std::memory_order_acquire);
        size_t free = (t + cap - h - 1) % cap;
        size_t todo = n < free ? n : free;   // a full queue drops the rest (the player queues ahead of time)
        for (size_t i = 0; i < todo; ++i) {
            const float v = spec_.format == SampleFormat::F32 ? ((const float*)data)[i] : ((const int16_t*)data)[i] / 32768.0f;
            ring_[h] = v;
            h = (h + 1) % cap;
        }
        head_.store(h, std::memory_order_release);
        return true;
    }
    uint32_t QueuedBytes() const override {
        const size_t cap = ring_.size();
        if (cap < 2) return 0;
        const size_t n = (head_.load(std::memory_order_acquire) + cap - tail_.load(std::memory_order_acquire)) % cap;
        return (uint32_t)(n * (size_t)BytesPerSample(spec_.format));
    }
    void ClearQueued() override { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); }
    uint32_t Dequeue(void*, uint32_t) override { return 0; }

private:
    static aaudio_data_callback_result_t OnData(AAudioStream*, void* user, void* audio, int32_t frames) {
        AAudioDevice& d = *static_cast<AAudioDevice*>(user);
        float* out = static_cast<float*>(audio);
        const size_t n = (size_t)frames * (size_t)d.spec_.channels;
        if (d.spec_.callback && d.spec_.format == SampleFormat::F32) {
            d.spec_.callback(d.spec_.user, (uint8_t*)out, (int)(n * 4));
            return AAUDIO_CALLBACK_RESULT_CONTINUE;
        }
        const size_t cap = d.ring_.size();
        size_t t = d.tail_.load(std::memory_order_relaxed);
        const size_t h = d.head_.load(std::memory_order_acquire);
        for (size_t i = 0; i < n; ++i) {
            if (t == h || cap < 2) { out[i] = 0.0f; continue; }   // nothing queued: silence
            out[i] = d.ring_[t];
            t = (t + 1) % cap;
        }
        d.tail_.store(t, std::memory_order_release);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    // A headset plugged in or out ends the stream; it is opened again from the game thread (never inside the callback).
    static void OnError(AAudioStream*, void* user, aaudio_result_t r) {
        if (r == AAUDIO_ERROR_DISCONNECTED) static_cast<AAudioDevice*>(user)->lost_.store(true);
    }
    void Reopen() {
        if (!lost_.exchange(false)) return;
        Close();
        std::string err;
        if (Open(want_, err)) { if (!paused_) AAudioStream_requestStart(stream_); }
        else LogLine(ANDROID_LOG_WARN, "audio: %s", err.c_str());
    }
    AudioSpec want_, spec_;
    AAudioStream* stream_ = nullptr;
    std::vector<float> ring_;
    std::atomic<size_t> head_{0}, tail_{0};
    std::atomic<bool> lost_{false};
    bool paused_ = true;
};

// ---- Gamepads -------------------------------------------------------------------------------------------------------------
struct PadSlot { int deviceId = 0; PadState state; std::string name = "Android gamepad"; int vendor = 0, product = 0; };

class AndroidPad : public Gamepad {
public:
    explicit AndroidPad(const PadSlot* s) : s_(s) {}
    int InstanceId() const override { return s_->deviceId; }
    const char* Name() const override { return s_->name.c_str(); }
    int16_t Axis(GamepadAxis a) const override { return s_->state.axes[(int)a]; }
    bool Button(GamepadButton b) const override { return s_->state.Button(b); }
    bool Rumble(uint16_t, uint16_t, uint32_t) override { return false; }   // pad rumble needs InputDevice.getVibrator (JNI): not done
    uint16_t VendorId() const override { return (uint16_t)s_->vendor; }     // OkayInput's device model names the pad from these
    uint16_t ProductId() const override { return (uint16_t)s_->product; }
private:
    const PadSlot* s_;
};

// ---- The window -----------------------------------------------------------------------------------------------------------
// The system owns the one full-screen window (okay/Platform/SystemWindow.hpp answers the calls a phone has no use for: title,
// size, position, show, full screen, no OpenGL context); this class adds the surface, the EGL present and the facts.
class AndroidWindow : public SystemWindow {
public:
    ~AndroidWindow() override { DropSurface(); DropContext(); }
    uint32_t Id() const override { return 1; }
    void* NativeHandle() const override { return TheApp().window; }
    void GetSize(int& w, int& h) const override { LogicalSize(w, h); }
    /// The frame's pixels: the screen's own for a window in dp (the app), else the window's size (the player's reduced frame).
    void GetDrawableSize(int& w, int& h) const override { if (TheApp().windowInDp) PhysicalSize(w, h); else LogicalSize(w, h); }
    bool IsFocused() const override { return TheApp().lifecycle.Focused(); }
    bool IsMinimized() const override { return !TheApp().lifecycle.ShouldRender(); }
    int Dpi() const override {
        if (TheApp().windowInDp) return 96;   // one dp is the engine's "100 percent"
        const int d = TheApp().config ? AConfiguration_getDensity(TheApp().config) : 160;
        return (d > 0 && d < 0xfffe ? d : 160) * 96 / 160 / Scale();
    }
    int RefreshRateHz() const override { return 60; }
    // CreateGLContext stays SystemWindow's "no": the desktop OpenGL 3D renderer is not ported to GLES. The EGL surface below
    // is only for presenting the software-drawn frame.
    bool MakeCurrent() override { return EnsureSurface(); }
    void SwapBuffers() override { if (surface_ != EGL_NO_SURFACE) eglSwapBuffers(display_, surface_); }
    bool SetSwapInterval(int i) override { interval_ = i; if (EnsureSurface()) eglSwapInterval(display_, i); return true; }

    bool PresentPixels(const uint8_t* rgba, int w, int h) override {
        if (!TheApp().lifecycle.ShouldRender()) return true;   // paused: the frame is dropped
        if (!EnsureSurface() || !EnsureProgram()) return false;
        glBindTexture(GL_TEXTURE_2D, tex_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (w != texW_ || h != texH_) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
            texW_ = w; texH_ = h;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        }
        EGLint sw = 0, sh = 0;
        eglQuerySurface(display_, surface_, EGL_WIDTH, &sw);
        eglQuerySurface(display_, surface_, EGL_HEIGHT, &sh);
        glViewport(0, 0, sw, sh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(prog_);
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (!eglSwapBuffers(display_, surface_)) {
            const EGLint e = eglGetError();
            if (e == EGL_CONTEXT_LOST) { DropSurface(); DropContext(); }   // remade on the next frame
            else if (e == EGL_BAD_SURFACE || e == EGL_BAD_NATIVE_WINDOW) DropSurface();
        }
        return true;
    }

    /// The lifecycle said the native window went (or came): EGL must let go of it before the glue returns.
    void DropSurface() {
        if (surface_ != EGL_NO_SURFACE) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroySurface(display_, surface_);
            surface_ = EGL_NO_SURFACE;
        }
    }
    /// The whole-number divisor from the screen to the frame (long side at most OKAY_ANDROID_MAX_SIDE, default 1280).
    int Scale() const {
        ANativeWindow* w = TheApp().window;
        const int pw = w ? ANativeWindow_getWidth(w) : lastW_, ph = w ? ANativeWindow_getHeight(w) : lastH_;
        int maxSide = 1280;
        if (const char* e = std::getenv("OKAY_ANDROID_MAX_SIDE")) { const int v = std::atoi(e); if (v >= 320) maxSide = v; }
        const int longSide = pw > ph ? pw : ph;
        const int s = (longSide + maxSide - 1) / maxSide;
        return s < 1 ? 1 : s;
    }
    void PhysicalSize(int& w, int& h) const {
        ANativeWindow* nw = TheApp().window;
        if (nw) { lastW_ = ANativeWindow_getWidth(nw); lastH_ = ANativeWindow_getHeight(nw); }
        w = lastW_; h = lastH_;
    }
    /// The window's size: in dp for the app (DpWindowSize), else the screen divided by Scale(). Touches and the mouse are in it.
    void LogicalSize(int& w, int& h) const {
        PhysicalSize(w, h);
        if (TheApp().windowInDp) { DpWindowSize(w, h, TheApp().config ? AConfiguration_getDensity(TheApp().config) : 0, w, h); return; }
        const int s = Scale();
        w = w / s; h = h / s;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
    }

private:
    bool EnsureContext() {
        if (context_ != EGL_NO_CONTEXT) return true;
        if (display_ == EGL_NO_DISPLAY) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) { display_ = EGL_NO_DISPLAY; return false; }
        }
        const EGLint attrs[] = {EGL_RENDERABLE_TYPE, 0x40 /* EGL_OPENGL_ES3_BIT */, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLint n = 0;
        if (!eglChooseConfig(display_, attrs, &config_, 1, &n) || n < 1) { LogLine(ANDROID_LOG_ERROR, "EGL: no OpenGL ES 3 window config"); return false; }
        const EGLint ctx[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctx);
        if (context_ == EGL_NO_CONTEXT) { LogLine(ANDROID_LOG_ERROR, "EGL: eglCreateContext failed (0x%x)", eglGetError()); return false; }
        prog_ = 0; vao_ = 0; tex_ = 0; texW_ = texH_ = 0;   // a new context has none of the old objects
        return true;
    }
    bool EnsureSurface() {
        ANativeWindow* w = TheApp().window;
        if (!w || !EnsureContext()) return false;
        if (surface_ == EGL_NO_SURFACE) {
            surface_ = eglCreateWindowSurface(display_, config_, w, nullptr);
            if (surface_ == EGL_NO_SURFACE) { LogLine(ANDROID_LOG_ERROR, "EGL: eglCreateWindowSurface failed (0x%x)", eglGetError()); return false; }
            if (!eglMakeCurrent(display_, surface_, surface_, context_)) { DropSurface(); return false; }
            eglSwapInterval(display_, interval_);
        }
        return true;
    }
    void DropContext() {
        if (context_ != EGL_NO_CONTEXT) { eglDestroyContext(display_, context_); context_ = EGL_NO_CONTEXT; }
        if (display_ != EGL_NO_DISPLAY) { eglTerminate(display_); display_ = EGL_NO_DISPLAY; }
    }
    static GLuint Compile(GLenum type, const char* src) {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[512] = {}; glGetShaderInfoLog(s, sizeof log, nullptr, log); LogLine(ANDROID_LOG_ERROR, "present shader: %s", log); glDeleteShader(s); return 0; }
        return s;
    }
    bool EnsureProgram() {
        if (prog_) return true;
        // GLSL ES 3.00: one full-screen quad that samples the frame (row 0 at the top).
        static const char* kVs = "#version 300 es\n"
                                 "layout(location = 0) in vec2 pos;\n"
                                 "out vec2 uv;\n"
                                 "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";
        static const char* kFs = "#version 300 es\n"
                                 "precision mediump float;\n"
                                 "in vec2 uv;\n"
                                 "uniform sampler2D frame;\n"
                                 "out vec4 color;\n"
                                 "void main() { color = vec4(texture(frame, uv).rgb, 1.0); }\n";
        const GLuint vs = Compile(GL_VERTEX_SHADER, kVs), fs = Compile(GL_FRAGMENT_SHADER, kFs);
        if (!vs || !fs) return false;
        prog_ = glCreateProgram();
        glAttachShader(prog_, vs); glAttachShader(prog_, fs);
        glLinkProgram(prog_);
        glDeleteShader(vs); glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
        if (!ok) { LogLine(ANDROID_LOG_ERROR, "present shader did not link"); glDeleteProgram(prog_); prog_ = 0; return false; }
        static const float kQuad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        GLuint vbo = 0;
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof kQuad, kQuad, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glUseProgram(prog_);
        glUniform1i(glGetUniformLocation(prog_, "frame"), 0);
        return true;
    }
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLConfig config_ = nullptr;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface surface_ = EGL_NO_SURFACE;
    GLuint prog_ = 0, vao_ = 0, tex_ = 0;
    int texW_ = 0, texH_ = 0, interval_ = 1;
    mutable int lastW_ = 1280, lastH_ = 720;
};

// ---- okay::mobile::Services on Android (Mobile.hpp): vibration, permissions, orientation, screen-on, settings page, share, keyboard ----
// NativeActivity does not pass Activity.onRequestPermissionsResult to native code, so the answer is read when the activity comes
// back to the front after the system dialog (the dialog pauses it): PostPermissionAnswers on AppResumed.
class AndroidServices : public mobile::Services {
public:
    const char* Name() const override { return "android"; }
    bool Vibrate(const mobile::Vibration& v) override { return !v.pattern.empty() && jni::VibratePattern(v.pattern); }
    void CancelVibration() override { jni::CancelVibration(); }
    mobile::PermissionStatus GetPermission(mobile::Permission p) override {
        const std::vector<std::string> names = mobile::AndroidManifestPermissions(p);
        if (names.empty()) return mobile::PermissionStatus::Granted;
        bool all = true;
        for (const std::string& n : names) if (!jni::HasPermission(n)) all = false;
        if (all) return mobile::PermissionStatus::Granted;
        if (!asked_[(int)p]) return mobile::PermissionStatus::NotDetermined;
        // Asked and refused: Android shows the rationale until the player ticked "Don't ask again" (then it is denied for good).
        return jni::ShouldShowRationale(names[0]) ? mobile::PermissionStatus::Denied : mobile::PermissionStatus::DeniedAlways;
    }
    bool RequestPermission(mobile::Permission p) override {
        const std::vector<std::string> names = mobile::AndroidManifestPermissions(p);
        if (names.empty()) { mobile::PostPermissionResult(p, mobile::PermissionStatus::Granted); return true; }
        asked_[(int)p] = true; waiting_[(int)p] = true;
        jni::RequestPermissions(names);
        return true;
    }
    bool ShouldShowRationale(mobile::Permission p) override {
        const std::vector<std::string> names = mobile::AndroidManifestPermissions(p);
        return !names.empty() && jni::ShouldShowRationale(names[0]);
    }
    bool SetAllowedOrientations(std::uint32_t mask) override { return jni::SetRequestedOrientation(ScreenOrientationFor(mask)); }
    bool SetKeepScreenOn(bool on) override {   // the window flag, through the NDK (ANativeActivity_setWindowFlags posts it to the UI thread)
        ANativeActivity* a = TheApp().activity;
        if (!a) return false;
        ANativeActivity_setWindowFlags(a, on ? AWINDOW_FLAG_KEEP_SCREEN_ON : 0, on ? 0 : AWINDOW_FLAG_KEEP_SCREEN_ON);
        return true;
    }
    bool OpenAppSettings() override { return jni::OpenAppSettings(); }
    bool ShareText(const std::string& text, const std::string& subject) override { return jni::ShareText(text, subject); }
    /// Android 13 (API 33) and newer show nothing without POST_NOTIFICATIONS: the first post asks for it and returns false; the
    /// answer comes back as on_permission_result("notifications:granted"), after which the game posts again.
    bool PostNotification(const mobile::Notification& n) override {
        if (jni::SdkLevel() >= 33 && !jni::HasPermission("android.permission.POST_NOTIFICATIONS")) {
            if (GetPermission(mobile::Permission::Notifications) == mobile::PermissionStatus::NotDetermined) RequestPermission(mobile::Permission::Notifications);
            return false;
        }
        return jni::PostNotification(n);
    }
    /// Not on Android yet, and never faked: a notification that appears while the game is closed needs AlarmManager to wake a
    /// BroadcastReceiver, which is Java code, and the app has none (android:hasCode="false"). A timer in the game would not fire
    /// once the game is closed, so it is not offered as one.
    bool ScheduleNotification(const mobile::Notification&, int) override { return false; }
    bool CancelNotification(const std::string& id) override { return jni::CancelNotification(id); }
    bool OpenUrl(const std::string& url) override { return jni::OpenUrl(url); }
    bool InstallPackage(const std::string& path) override { return jni::InstallApk(path); }
    /// The game was started from one of our notifications (a cold start: the launcher intent carries its extras): tell it once.
    /// (A tap while the game is still running in the background brings it to the front, but NativeActivity does not pass the new
    /// intent's extras to native code: that needs an onNewIntent override in Java, so the payload is not delivered then.)
    void PostLaunchNotification() {
        std::string id, payload;
        if (jni::TakeLaunchNotification(id, payload)) mobile::PostNotificationOpened(id, payload);
    }
    bool SetKeyboardVisible(bool visible) override {   // InputMethodManager, through the NDK's ANativeActivity_show/hideSoftInput
        ANativeActivity* a = TheApp().activity;
        if (!a) return false;
        if (visible) ANativeActivity_showSoftInput(a, ANATIVEACTIVITY_SHOW_SOFT_INPUT_FORCED);
        else ANativeActivity_hideSoftInput(a, 0);
        return true;
    }
    /// After the activity came back: the answers to the permission dialogs that were open.
    void PostAnswers() {
        for (int i = 0; i < (int)mobile::Permission::Count; ++i) {
            if (!waiting_[i]) continue;
            waiting_[i] = false;
            mobile::PostPermissionResult((mobile::Permission)i, GetPermission((mobile::Permission)i));
        }
    }
private:
    bool asked_[(int)mobile::Permission::Count] = {};
    bool waiting_[(int)mobile::Permission::Count] = {};
};
AndroidServices& Services() { static AndroidServices s; return s; }
void PostPermissionAnswers() { Services().PostAnswers(); }
void PostLaunchNotification() { Services().PostLaunchNotification(); }

// ---- The game's shipped files through AAssetManager (Paths::AssetReader) ----
// AAssetDir lists files only, never folders, so List() answers from the packed index (assets/okay_assets.txt, AndroidAssets.hpp).
class ApkAssetReader : public Paths::AssetReader {
public:
    const char* Name() const override { return "apk"; }
    bool Exists(const std::string& relative) override {
        if (IsAbsolute(relative)) return FileOk(relative);
        AAsset* a = Open(relative);
        if (!a) return false;
        AAsset_close(a);
        return true;
    }
    bool Read(const std::string& relative, std::string& bytes) override {
        bytes.clear();
        if (IsAbsolute(relative)) {
            FILE* f = std::fopen(relative.c_str(), "rb");
            if (!f) return false;
            char buf[65536]; size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.append(buf, n);
            std::fclose(f);
            return true;
        }
        AAsset* a = Open(relative);
        if (!a) return false;
        const off64_t len = AAsset_getLength64(a);
        bytes.resize(len > 0 ? (size_t)len : 0);
        const int got = len > 0 ? AAsset_read(a, &bytes[0], bytes.size()) : 0;
        AAsset_close(a);
        if (got < 0 || (size_t)got != bytes.size()) { bytes.clear(); return false; }
        return true;
    }
    bool List(const std::string& folder, std::vector<std::string>& names) override {
        names.clear();
        if (!LoadIndex()) return false;
        std::string pre = SafeAssetPath(folder);
        if (!folder.empty() && folder != "." && pre.empty()) return false;
        if (!pre.empty()) pre += '/';
        bool found = pre.empty();
        for (const std::string& f : index_.files) {
            if (f.compare(0, pre.size(), pre) != 0) continue;
            found = true;
            const std::string rest = f.substr(pre.size());
            const std::string name = rest.substr(0, rest.find('/'));
            if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        return found;
    }
private:
    static bool IsAbsolute(const std::string& p) { return !p.empty() && p[0] == '/'; }
    static bool FileOk(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }
    static AAsset* Open(const std::string& relative) {
        ANativeActivity* act = TheApp().activity;
        const std::string safe = SafeAssetPath(relative);
        if (!act || safe.empty()) return nullptr;
        return AAssetManager_open(act->assetManager, safe.c_str(), AASSET_MODE_STREAMING);
    }
    bool LoadIndex() {
        if (indexed_) return true;
        std::string text;
        AAsset* a = Open(kAssetIndexName);
        if (!a) return false;
        char buf[65536]; int n;
        while ((n = AAsset_read(a, buf, sizeof buf)) > 0) text.append(buf, (size_t)n);
        AAsset_close(a);
        indexed_ = ParseAssetIndex(text, index_);
        return indexed_;
    }
    AssetIndex index_;
    bool indexed_ = false;
};

// ---- hw::SetPlatformProbe: the phone's own facts for okay::hw (Hardware.hpp) ----
void AndroidProbe(hw::Snapshot& s) {
    App& app = TheApp();
    hw::DeviceInfo& d = s.device;
    AConfiguration* cfg = app.config;
    d.form = FormFactorFor(cfg ? AConfiguration_getSmallestScreenWidthDp(cfg) : 0);
    d.manufacturer = jni::Manufacturer();
    d.model = jni::DeviceModel();
    const int density = cfg ? AConfiguration_getDensity(cfg) : 0;
    if (cfg && density > 0 && density < 0xfffe) {
        const int wdp = AConfiguration_getScreenWidthDp(cfg), hdp = AConfiguration_getScreenHeightDp(cfg);
        const int a = wdp * density / 160, b = hdp * density / 160;
        d.screenW = std::min(a, b); d.screenH = std::max(a, b);   // natural orientation: portrait on a phone (the app's window size)
        d.screenDpi = (float)density;
    }
    d.osApiLevel = app.activity ? app.activity->sdkVersion : 0;
    d.gpuClass = hw::GpuClass::Unknown;   // the 3D view is the software renderer here; GL_RENDERER is not read
    s.os.family = "Android";
    s.os.version = "API " + std::to_string(d.osApiLevel);
    if (const uint64_t ram = jni::TotalMemoryBytes()) s.memory.totalBytes = ram;
    s.power.thermal = ThermalFromStatus(jni::ThermalStatus());
    s.power.lowPowerMode = jni::PowerSaveMode();
}

// ---- The backend ----------------------------------------------------------------------------------------------------------
class AndroidBackend : public Backend {
public:
    AndroidBackend() { g_backend = this; start_ = NowNs(); }
    ~AndroidBackend() override { if (g_backend == this) g_backend = nullptr; }
    BackendKind Kind() const override { return BackendKind::Own; }
    bool Init(const InitFlags&) override { return TheApp().activity != nullptr; }
    void Shutdown() override {}
    std::string LastError() const override { return error_; }
    uint64_t TicksMs() override { return (NowNs() - start_) / 1000000ull; }
    uint64_t PerfCounter() override { return NowNs(); }
    uint64_t PerfFrequency() override { return 1000000000ull; }
    void DelayMs(uint32_t ms) override { usleep((useconds_t)ms * 1000u); }

    std::unique_ptr<Window> MakeWindow(const WindowDesc& d) override {
        if (d.hidden || window_) { error_ = "Android has one full-screen window"; return nullptr; }
        // Wait for Android to give us the window (it comes shortly after onResume).
        while (!TheApp().window && PumpLooper(-1)) {}
        if (!TheApp().window) { error_ = "the activity is ending"; return nullptr; }
        auto w = std::make_unique<AndroidWindow>();
        window_ = w.get();
        UpdateSafeArea();
        return w;
    }
    void PumpEvents() override {
        if (!PumpLooper(0)) return;
        // Paused or without a window: wait here (the game does not run in the background) until Android brings it back.
        // Events still queued (AppSuspended: the player saves on it) are handed over first; the wait starts once they were taken.
        while (queue_.empty() && !TheApp().lifecycle.ShouldRender() && !TheApp().lifecycle.Quitting()) {
            if (!PumpLooper(-1)) break;
        }
        PollDevice();
    }
    bool PollEvent(Event& out) override {
        if (queue_.empty()) PumpEvents();
        if (queue_.empty()) return false;
        out = queue_.front();
        queue_.pop_front();
        return true;
    }
    bool HasPendingEvents() override { return !queue_.empty(); }
    bool PushEvent(const Event& e) override { queue_.push_back(e); return true; }
    void* GLProcAddress(const char* name) override { return (void*)eglGetProcAddress(name); }
    void ReleaseCurrent() override {}
    int TouchDeviceCount() override { return 1; }
    uint32_t KeyboardFocusWindowId() override { return window_ ? 1 : 0; }
    uint32_t MouseFocusWindowId() override { return window_ ? 1 : 0; }
    void StartTextInput() override { textInput_ = true; }   // typed characters arrive as TextInput; the on-screen keyboard is AndroidServices::SetKeyboardVisible
    void StopTextInput() override { textInput_ = false; }
    bool IsKeyDown(Key k) override { return (int)k > 0 && (int)k < kKeyCount && keys_[(int)k]; }
    uint32_t MouseState(int* x, int* y) override { if (x) *x = mx_; if (y) *y = my_; return buttons_; }
    bool SetRelativeMouse(bool) override { return false; }
    void ShowCursor(bool) override {}
    void WarpMouse(Window*, int, int) override {}
    int DisplayCount() override { return 1; }
    bool DisplayAt(int index, DisplayInfo& out) override {
        if (index != 0) return false;
        out = DisplayInfo();
        out.name = "Android screen";
        int w = 0, h = 0;
        if (window_) window_->LogicalSize(w, h);
        out.w = out.uw = w; out.h = out.uh = h;
        out.dpi = window_ ? (float)window_->Dpi() : 96.0f;
        out.refreshHz = 60; out.primary = true;
        return true;
    }
    bool ShowErrorBox(const std::string& title, const std::string& text, Window*) override {
        LogLine(ANDROID_LOG_ERROR, "%s: %s", title.c_str(), text.c_str());
        return false;
    }
    std::string BasePath() override { return TheApp().gameDir; }
    std::string PrefPath(const std::string& org, const std::string& app) override {
        if (org.empty() || app.empty() || TheApp().saveDir.empty()) return std::string();
        std::string p = TheApp().saveDir;
        for (const std::string& part : {org, app}) { p += part; mkdir(p.c_str(), 0700); p += "/"; }
        return p;
    }
    std::vector<std::string> PreferredLocales() override {
        char lang[3] = {}, country[3] = {};
        if (TheApp().config) { AConfiguration_getLanguage(TheApp().config, lang); AConfiguration_getCountry(TheApp().config, country); }
        if (!lang[0]) return {"en-US"};
        std::string s(lang, 2);
        if (country[0]) s += "-" + std::string(country, 2);
        return {s};
    }
    void Log(const std::string& line) override { LogLine(ANDROID_LOG_INFO, "%s", line.c_str()); }
    bool SetClipboardText(const std::string& t) override { clip_ = t; return true; }   // this app only (the system clipboard needs ClipboardManager through JNI)
    std::string GetClipboardText() override { return clip_; }
    std::unique_ptr<AudioDevice> OpenAudio(const AudioSpec& want, bool capture, const char*, AudioSpec* got) override {
        if (NullAudioRequested()) return OpenNullAudio(want, capture, got, error_);
        if (capture) { error_ = "recording is not done on Android yet"; return nullptr; }
        auto d = std::make_unique<AAudioDevice>();
        if (!d->Open(want, error_)) { LogLine(ANDROID_LOG_WARN, "audio: %s", error_.c_str()); return nullptr; }
        if (got) *got = d->Spec();
        audio_ = d.get();
        return d;
    }
    int AudioDeviceCount(bool capture) override { return capture ? 0 : 1; }
    std::string AudioDeviceName(int index, bool capture) override { return !capture && index == 0 ? "Android audio" : std::string(); }
    int GamepadDeviceCount() override { return (int)pads_.size(); }
    bool IsGamepad(int i) override { return i >= 0 && i < (int)pads_.size(); }
    std::unique_ptr<Gamepad> OpenGamepad(int i) override { return IsGamepad(i) ? std::make_unique<AndroidPad>(pads_[(size_t)i].get()) : nullptr; }

    // ---- From the glue (game thread) ----
    // The lifecycle as the platform's events: App* from platform::Lifecycle (AndroidLifecycle.hpp), then SafeAreaChanged and
    // OrientationChanged when they really changed. The player feeds them to platform::AppRunState (pause, save, free memory) and
    // to okay::mobile::OnPlatformEvent (DeviceStatus's paused flag and the scripts' on_application_pause / on_low_memory /
    // on_orientation_changed / on_safe_area_changed).
    void OnLifecycle(const LifecycleActions& a) {
        if (a.destroySurface && window_) window_->DropSurface();
        if (a.pauseAudio && audio_) audio_->Pause(true);
        if (a.resumeAudio && audio_) audio_->Pause(false);
        const uint32_t ms = (uint32_t)TicksMs();
        if (a.resized && window_) {
            int w = 0, h = 0;
            window_->LogicalSize(w, h);
            Event e; e.type = EventType::WindowResized; e.windowId = 1; e.width = w; e.height = h; e.timestampMs = ms; queue_.push_back(e);
        }
        for (EventType t : a.events) {
            if (t == EventType::AppWillSuspend) ReleaseHeld();   // keys and touches held now never send their release
            Event e; e.type = t; e.windowId = 1; e.timestampMs = ms;
            queue_.push_back(e);
            if (t == EventType::AppResumed) {
                PostPermissionAnswers();    // a permission dialog pauses the activity: its answer is read on the way back
                PostLaunchNotification();   // started from a notification: its payload, once
            }
        }
        if (a.insetsMayChange && UpdateSafeArea()) { Event e; e.type = EventType::SafeAreaChanged; e.windowId = 1; e.timestampMs = ms; queue_.push_back(e); }
        if (a.configChanged || a.resized) {
            const int o = (int)jni::CurrentOrientation();
            if (o != orientation_) { orientation_ = o; Event e; e.type = EventType::OrientationChanged; e.x = o; e.windowId = 1; e.timestampMs = ms; queue_.push_back(e); }
        }
    }
    bool OnInput(AInputEvent* ev) {
        const int32_t type = AInputEvent_getType(ev);
        const uint32_t src = (uint32_t)AInputEvent_getSource(ev);
        const int32_t dev = AInputEvent_getDeviceId(ev);
        if (type == AINPUT_EVENT_TYPE_KEY) return OnKey(ev, src, dev);
        if (type != AINPUT_EVENT_TYPE_MOTION) return false;
        if (IsGamepadSource(src) && (src & source::ClassJoystick)) {
            PadSlot& p = Pad(dev);
            auto ax = [ev](int a) { return AMotionEvent_getAxisValue(ev, a, 0); };
            p.state.SetAxes(ax(motion::AxisX), ax(motion::AxisY), ax(motion::AxisZ), ax(motion::AxisRz), ax(motion::AxisLTrigger),
                            ax(motion::AxisRTrigger), ax(motion::AxisBrake), ax(motion::AxisGas), ax(motion::AxisHatX), ax(motion::AxisHatY));
            return true;
        }
        if (IsTouchSource(src) || IsMouseSource(src)) return OnTouch(ev);
        return false;
    }

private:
    PadSlot& Pad(int deviceId) {
        for (auto& p : pads_) if (p->deviceId == deviceId) return *p;
        auto p = std::make_unique<PadSlot>();
        p->deviceId = deviceId;
        std::string name;
        if (jni::PadInfo(deviceId, name, p->vendor, p->product) && !name.empty()) p->name = name;
        pads_.push_back(std::move(p));
        Event e; e.type = EventType::GamepadAdded; e.deviceId = (int)pads_.size() - 1; e.timestampMs = (uint32_t)TicksMs();
        queue_.push_back(e);   // a pad is seen at its first event (removal is not reported: InputManager listener through JNI, not done)
        return *pads_.back();
    }
    bool OnKey(AInputEvent* ev, uint32_t src, int32_t dev) {
        const int32_t code = AKeyEvent_getKeyCode(ev);
        const int32_t action = AKeyEvent_getAction(ev);
        if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP) return false;
        const bool down = action == AKEY_EVENT_ACTION_DOWN;
        GamepadButton b;
        if (IsGamepadSource(src) && GamepadButtonFor(code, b)) {
            Pad(dev).state.buttons[(int)b] = down;
            return true;
        }
        if (code == AKEYCODE_VOLUME_UP || code == AKEYCODE_VOLUME_DOWN || code == AKEYCODE_VOLUME_MUTE) return false;   // the system's
        const Key k = KeyFor(code);
        if (k == Key::Unknown) return false;
        if (code == AKEYCODE_BACK && down) {   // the back button: platform::Lifecycle's BackRequested, the scripts' on_device_button("back"), and Escape below
            TheApp().lifecycle.Back();
            okay::device::Post("on_device_button", "back");
        }
        Event e;
        e.type = down ? EventType::KeyDown : EventType::KeyUp;
        e.key = k; e.windowId = 1; e.mods = ModsFor((uint32_t)AKeyEvent_getMetaState(ev));
        e.repeat = down && AKeyEvent_getRepeatCount(ev) > 0;
        e.timestampMs = (uint32_t)TicksMs();
        keys_[(int)k] = down;
        queue_.push_back(e);
        if (down && textInput_) {   // the character the key types (KeyEvent.getUnicodeChar with its meta state: the keyboard's layout, shift, caps)
            const std::string ch = jni::UnicodeChar(code, AKeyEvent_getMetaState(ev));
            if (!ch.empty()) { Event t; t.type = EventType::TextInput; t.windowId = 1; t.text = ch; t.timestampMs = e.timestampMs; queue_.push_back(t); }
        }
        return true;   // the Back key is ours: the player's Escape handling decides (a pause menu, or leaving the game)
    }
    bool OnTouch(AInputEvent* ev) {
        if (!window_) return true;
        int pw = 0, ph = 0, lw = 0, lh = 0;
        window_->PhysicalSize(pw, ph);
        window_->LogicalSize(lw, lh);
        const float sx = pw > 0 ? (float)lw / (float)pw : 1.0f, sy = ph > 0 ? (float)lh / (float)ph : 1.0f;
        const TouchAction t = DecodeTouch(AMotionEvent_getAction(ev));
        const size_t count = AMotionEvent_getPointerCount(ev);
        const uint32_t ms = (uint32_t)TicksMs();
        auto emit = [&](EventType type, size_t i) {
            const long long id = AMotionEvent_getPointerId(ev, i);
            const float x = AMotionEvent_getX(ev, i) * sx, y = AMotionEvent_getY(ev, i) * sy;
            queue_.push_back(FingerEvent(type, id, x, y, lw, lh, ms));
            // The first finger down also works the mouse's left button, so menus and buttons answer to touch.
            if (type == EventType::FingerDown && mouseFinger_ >= 0) return;
            if (type != EventType::FingerDown && id != mouseFinger_) return;
            Event m; m.windowId = 1; m.timestampMs = ms; m.x = (int)x; m.y = (int)y; m.dx = m.x - mx_; m.dy = m.y - my_;
            mx_ = m.x; my_ = m.y;
            if (type == EventType::FingerDown) {
                mouseFinger_ = id;
                Event mv = m; mv.type = EventType::MouseMove; queue_.push_back(mv);
                m.type = EventType::MouseButtonDown; m.button = MouseLeft; m.clicks = 1; buttons_ |= MouseMask(MouseLeft);
            } else if (type == EventType::FingerMotion) {
                m.type = EventType::MouseMove;
            } else {
                mouseFinger_ = -1;
                m.type = EventType::MouseButtonUp; m.button = MouseLeft; m.clicks = 1; buttons_ &= ~MouseMask(MouseLeft);
            }
            queue_.push_back(m);
        };
        switch (t.kind) {
        case TouchAction::Down: if ((size_t)t.pointerIndex < count) emit(EventType::FingerDown, (size_t)t.pointerIndex); break;
        case TouchAction::Up: if ((size_t)t.pointerIndex < count) emit(EventType::FingerUp, (size_t)t.pointerIndex); break;
        case TouchAction::Move: for (size_t i = 0; i < count; ++i) emit(EventType::FingerMotion, i); break;
        case TouchAction::CancelAll: for (size_t i = 0; i < count; ++i) emit(EventType::FingerUp, i); break;
        default: break;
        }
        return true;
    }
    void ReleaseHeld() {   // keys and the touch-mouse held when the app went away never send their release
        for (int k = 1; k < kKeyCount; ++k)
            if (keys_[k]) { keys_[k] = false; Event up; up.type = EventType::KeyUp; up.key = (Key)k; up.windowId = 1; queue_.push_back(up); }
        if (buttons_) { Event up; up.type = EventType::MouseButtonUp; up.button = MouseLeft; up.x = mx_; up.y = my_; up.windowId = 1; queue_.push_back(up); }
        buttons_ = 0; mouseFinger_ = -1;
        for (auto& p : pads_) p->state = PadState();
    }
    /// Read the insets into UISafeInsets(); true when they changed.
    bool UpdateSafeArea() {
        int l = 0, t = 0, r = 0, b = 0, pw = 0, ph = 0;
        if (!window_ || !jni::WindowInsetsPx(l, t, r, b)) return false;
        window_->PhysicalSize(pw, ph);
        const SafeArea s = SafeAreaFractions(pw, ph, l, t, r, b);
        UISafeInsetFractions& f = UISafeInsets();
        const bool changed = f.left != s.left || f.top != s.top || f.right != s.right || f.bottom != s.bottom;
        f.left = s.left; f.top = s.top; f.right = s.right; f.bottom = s.bottom;
        return changed;
    }
    // Battery and network every 10 seconds (JNI calls are not free), the language once.
    void PollDevice() {
        const uint64_t now = TicksMs();
        if (deviceAt_ != 0 && now - deviceAt_ < 10000) return;
        deviceAt_ = now ? now : 1;
        okay::device::Status& s = okay::device::Current();
        s.fed = true;
        bool charging = false;
        s.batteryLevel = jni::Battery(&charging);
        s.charging = charging;
        s.connection = ConnectionName(jni::Connection());
        const std::vector<std::string> loc = PreferredLocales();
        if (!loc.empty()) s.systemLanguage = loc[0];
        hw::PowerInfo p;   // Hardware.hpp: the heat and Battery Saver, for the mobile power rules (MobilePower.hpp)
        p.thermal = ThermalFromStatus(jni::ThermalStatus());
        p.lowPowerMode = jni::PowerSaveMode();
        hw::SetPower(p);
    }
    std::deque<Event> queue_;
    AndroidWindow* window_ = nullptr;
    AAudioDevice* audio_ = nullptr;
    std::vector<std::unique_ptr<PadSlot>> pads_;
    bool keys_[kKeyCount] = {};
    int mx_ = 0, my_ = 0;
    uint32_t buttons_ = 0;
    long long mouseFinger_ = -1;
    bool textInput_ = false;
    std::string error_, clip_;
    uint64_t start_ = 0;
    uint64_t deviceAt_ = 0;   // PollDevice: the last read
    int orientation_ = -1;    // the last OrientationChanged sent
};

} // namespace

std::unique_ptr<Backend> CreateOwnBackend() { return std::make_unique<AndroidBackend>(); }

namespace {
ApkAssetReader& AssetReaderInstance() { static ApkAssetReader r; return r; }
Paths::Env& EnvInstance() { static Paths::Env e; return e; }
}

} // namespace okay::platform

namespace okay::android {
void InstallPlatformServices(const std::string& filesDir, const std::string& cacheDir) {
    Paths::Env& e = platform::EnvInstance();
    e = Paths::Env::Current();
    e.home = filesDir; e.filesDir = filesDir; e.cacheDir = cacheDir;
    Paths::SetEnvOverride(&e);                                   // per-user folders: filesDir / cacheDir (Paths.hpp's Android rule)
    Paths::SetAssetReader(&platform::AssetReaderInstance());     // shipped files from the APK's assets
    hw::SetPlatformProbe(platform::AndroidProbe);                // before the first hw::Current()
    mobile::SetServices(&platform::Services());
    // The phone's own HTTPS and secure storage: every okay::http call (accounts, Supabase, downloads) goes through
    // HttpURLConnection, and saved sign-ins are sealed with an AndroidKeyStore key (AndroidJni.hpp).
    jni::RememberVm();
    static const okay::http::PlatformClient http{"android-httpurlconnection", &jni::HttpRequestEx};
    okay::http::SetPlatformClient(&http);
    static const okay::account::detail::PlatformSecretStore store{&jni::KeystoreProtect, &jni::KeystoreUnprotect, nullptr, "android-keystore"};
    okay::account::detail::SetPlatformSecretStore(&store);
}
void BackendOnLifecycle(const LifecycleActions& a) { if (platform::g_backend) platform::g_backend->OnLifecycle(a); }
bool BackendOnInput(AInputEvent* e) { return platform::g_backend ? platform::g_backend->OnInput(e) : false; }
} // namespace okay::android
