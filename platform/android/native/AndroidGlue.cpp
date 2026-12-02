// Our own NativeActivity glue: ANativeActivity_onCreate, the activity callbacks, the game thread, the command pipe, the copy
// of the game's files out of the APK, and the call into the player's main loop.
//
// Written by us from the NDK reference for <android/native_activity.h> (ANativeActivity, ANativeActivityCallbacks,
// ANativeActivity_finish), <android/looper.h> (ALooper_prepare, ALooper_addFd, ALooper_pollOnce), <android/input.h>
// (AInputQueue_attachLooper / detachLooper / getEvent / preDispatchEvent / finishEvent) and <android/asset_manager.h>
// (AAssetManager_open, AAsset_read). The NDK also ships android_native_app_glue.c (Apache 2.0); it is NOT used: CLAUDE.md
// rule 19a, our own code only. Android only.
#include "AndroidApp.hpp"
#include "../AndroidAssets.hpp"
#include "AndroidJni.hpp"
#include "okay/Platform/Platform.hpp"
#include <android/asset_manager.h>
#include <android/log.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// The player's main loop: player/main.cpp, compiled into libokayplayer.so with main renamed (platform/android/CMakeLists.txt).
// Weak here, so another program that links okay_platform on Android (none ships today) still links and only says so.
__attribute__((weak)) int okay_player_main(int, char**) {
    __android_log_print(ANDROID_LOG_ERROR, "OkaySpace", "this library has no player linked in");
    return 1;
}

namespace okay::android {

App& TheApp() { static App app; return app; }

void LogLine(int prio, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    __android_log_vprint(prio, "OkaySpace", fmt, ap);
    va_end(ap);
}

namespace {

void Post(App& app, AppCommand c, ANativeWindow* win = nullptr, AInputQueue* q = nullptr, bool setWin = false, bool setQueue = false) {
    const bool wait = AndroidLifecycle::MustWait(c);
    pthread_mutex_lock(&app.mu);
    if (setWin) app.pendingWindow = win;
    if (setQueue) app.pendingQueue = q;
    const unsigned ticket = wait ? ++app.posted : 0;
    pthread_mutex_unlock(&app.mu);
    const uint8_t b = (uint8_t)c;
    while (write(app.cmdWrite, &b, 1) < 0 && errno == EINTR) {}
    if (!wait) return;
    pthread_mutex_lock(&app.mu);
    while (app.handled < ticket && app.threadRunning) pthread_cond_wait(&app.cond, &app.mu);
    pthread_mutex_unlock(&app.mu);
}

// ---- Activity callbacks (UI thread) ---------------------------------------------------------------------------------------
void OnStart(ANativeActivity*) { Post(TheApp(), AppCommand::Start); }
void OnResume(ANativeActivity*) { Post(TheApp(), AppCommand::Resume); }
void OnPause(ANativeActivity*) { Post(TheApp(), AppCommand::Pause); }
void OnStop(ANativeActivity*) { Post(TheApp(), AppCommand::Stop); }
void* OnSaveInstanceState(ANativeActivity*, size_t* outLen) { *outLen = 0; Post(TheApp(), AppCommand::SaveState); return nullptr; }
void OnWindowFocusChanged(ANativeActivity*, int focused) { Post(TheApp(), focused ? AppCommand::FocusGained : AppCommand::FocusLost); }
void OnNativeWindowCreated(ANativeActivity*, ANativeWindow* w) { Post(TheApp(), AppCommand::WindowCreated, w, nullptr, true); }
void OnNativeWindowDestroyed(ANativeActivity*, ANativeWindow*) { Post(TheApp(), AppCommand::WindowDestroyed, nullptr, nullptr, true); }
void OnNativeWindowResized(ANativeActivity*, ANativeWindow*) { Post(TheApp(), AppCommand::WindowResized); }
void OnNativeWindowRedrawNeeded(ANativeActivity*, ANativeWindow*) { Post(TheApp(), AppCommand::WindowRedraw); }
void OnInputQueueCreated(ANativeActivity*, AInputQueue* q) { Post(TheApp(), AppCommand::InputQueueCreated, nullptr, q, false, true); }
void OnInputQueueDestroyed(ANativeActivity*, AInputQueue*) { Post(TheApp(), AppCommand::InputQueueDestroyed, nullptr, nullptr, false, true); }
void OnContentRectChanged(ANativeActivity*, const ARect* r) {
    App& a = TheApp();
    pthread_mutex_lock(&a.mu);
    a.contentLeft = r->left; a.contentTop = r->top; a.contentRight = r->right; a.contentBottom = r->bottom;
    pthread_mutex_unlock(&a.mu);
    Post(a, AppCommand::ContentRectChanged);
}
void OnConfigurationChanged(ANativeActivity*) { Post(TheApp(), AppCommand::ConfigChanged); }
void OnLowMemory(ANativeActivity*) { Post(TheApp(), AppCommand::LowMemory); }
void OnDestroy(ANativeActivity*) {
    App& a = TheApp();
    Post(a, AppCommand::Destroy);
    // The game thread leaves the player's loop on the Quit this causes; wait for it so nothing touches the activity after this.
    pthread_mutex_lock(&a.mu);
    while (!a.threadDone && a.threadRunning) pthread_cond_wait(&a.cond, &a.mu);
    pthread_mutex_unlock(&a.mu);
}

// ---- Game files: APK assets -> filesDir/game/ -------------------------------------------------------------------------------
bool ReadAsset(AAssetManager* am, const std::string& name, std::string& out) {
    AAsset* a = AAssetManager_open(am, name.c_str(), AASSET_MODE_STREAMING);
    if (!a) return false;
    out.clear();
    char buf[65536];
    int n;
    while ((n = AAsset_read(a, buf, sizeof buf)) > 0) out.append(buf, (size_t)n);
    AAsset_close(a);
    return n == 0;
}
bool MakeDirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/') {
            const std::string p = path.substr(0, i);
            if (mkdir(p.c_str(), 0700) != 0 && errno != EEXIST) return false;
        }
    return true;
}
bool WriteFile(const std::string& path, const std::string& data) {
    const size_t cut = path.find_last_of('/');
    if (cut != std::string::npos && !MakeDirs(path.substr(0, cut))) return false;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    return std::fclose(f) == 0 && ok;
}
std::string ReadSmallFile(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[256];
        size_t n = std::fread(buf, 1, sizeof buf, f);
        s.assign(buf, n);
        std::fclose(f);
    }
    return s;
}

/// Copy the packed game out of the APK once per stamp. Paths::Assets() reads straight from the APK (ApkAssetReader), but the engine's
// loaders (scenes, images, sounds, models, the config) still open plain files, so the player gets a copy in filesDir/game/ until they
// read through Paths::ReadAsset. False with a reason.
bool ExtractGame(App& app, std::string& err) {
    AAssetManager* am = app.activity->assetManager;
    std::string idxText;
    if (!ReadAsset(am, kAssetIndexName, idxText)) { err = std::string("the APK has no assets/") + kAssetIndexName + " (was it packed by okay-apk?)"; return false; }
    AssetIndex idx;
    if (!ParseAssetIndex(idxText, idx)) { err = "assets/okay_assets.txt is not an OkaySpace asset index"; return false; }
    DeviceDirs dirs; dirs.files = app.filesDir;
    if (!NeedsExtract(idx.stamp, ReadSmallFile(dirs.StampFile()))) return true;
    LogLine(ANDROID_LOG_INFO, "copying %zu game file(s) out of the APK", idx.files.size());
    unlink(dirs.StampFile().c_str());   // a copy cut short by a kill is redone next start
    std::string data;
    for (const std::string& f : idx.files) {
        PumpLooper(0);   // keep answering the activity while copying (the UI thread waits for some commands)
        if (!ReadAsset(am, f, data)) { err = "could not read " + f + " from the APK"; return false; }
        if (!WriteFile(dirs.Game() + f, data)) { err = "could not write " + dirs.Game() + f + " (is the storage full?)"; return false; }
    }
    if (!WriteFile(dirs.StampFile(), idx.stamp)) { err = "could not write the stamp file"; return false; }
    return true;
}

void* GameThread(void*) {
    App& app = TheApp();
    app.looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ALooper_addFd(app.looper, app.cmdRead, kLooperCommand, ALOOPER_EVENT_INPUT, nullptr, nullptr);
    pthread_mutex_lock(&app.mu);
    app.threadRunning = true;
    pthread_cond_broadcast(&app.cond);
    pthread_mutex_unlock(&app.mu);

    InstallPlatformServices(app.filesDir, jni::CacheDir());   // Paths, the APK asset reader, hw's probe, mobile::Services
    okay::platform::Default();   // the backend exists before the first command is handled
    DeviceDirs dirs; dirs.files = app.filesDir;
    app.gameDir = dirs.Game(); app.saveDir = dirs.Saves();
    MakeDirs(app.saveDir.substr(0, app.saveDir.size() - 1));
    std::string err;
    int code = 1;
    if (!ExtractGame(app, err)) {
        LogLine(ANDROID_LOG_ERROR, "cannot start the game: %s", err.c_str());
    } else {
        std::string a0 = "okay-player", a1 = "--game-dir", a2 = app.gameDir, a3 = "--save-dir", a4 = app.saveDir;
        char* argv[] = {&a0[0], &a1[0], &a2[0], &a3[0], &a4[0], nullptr};
        code = okay_player_main(5, argv);
        LogLine(ANDROID_LOG_INFO, "the player returned %d", code);
    }
    // The player is done: let the activity go (unless Android is already destroying it), and keep answering commands so the
    // UI thread never waits for a game thread that left.
    if (!app.lifecycle.Quitting()) ANativeActivity_finish(app.activity);
    while (!app.lifecycle.Quitting()) PumpLooper(-1);
    jni::Detach();
    pthread_mutex_lock(&app.mu);
    app.threadDone = true;
    app.threadRunning = false;
    pthread_cond_broadcast(&app.cond);
    pthread_mutex_unlock(&app.mu);
    return nullptr;
}

} // namespace

void HandleCommand(App& app, AppCommand c) {
    pthread_mutex_lock(&app.mu);
    ANativeWindow* newWindow = app.pendingWindow;
    AInputQueue* newQueue = app.pendingQueue;
    pthread_mutex_unlock(&app.mu);
    if (c == AppCommand::InputQueueCreated || c == AppCommand::InputQueueDestroyed) {
        if (app.inputQueue) AInputQueue_detachLooper(app.inputQueue);
        app.inputQueue = c == AppCommand::InputQueueCreated ? newQueue : nullptr;
        if (app.inputQueue) AInputQueue_attachLooper(app.inputQueue, app.looper, kLooperInput, nullptr, nullptr);
    }
    if (c == AppCommand::WindowCreated) app.window = newWindow;
    if (c == AppCommand::ConfigChanged && app.config) AConfiguration_fromAssetManager(app.config, app.activity->assetManager);
    const LifecycleActions a = app.lifecycle.Apply(c);
    BackendOnLifecycle(a);   // drops the EGL surface on WindowDestroyed before the window pointer goes
    if (c == AppCommand::WindowDestroyed) app.window = nullptr;
    if (AndroidLifecycle::MustWait(c)) {
        pthread_mutex_lock(&app.mu);
        ++app.handled;
        pthread_cond_broadcast(&app.cond);
        pthread_mutex_unlock(&app.mu);
    }
}

bool PumpLooper(int timeoutMs) {
    App& app = TheApp();
    for (;;) {
        int events = 0;
        void* data = nullptr;
        const int id = ALooper_pollOnce(timeoutMs, nullptr, &events, &data);
        if (id == kLooperCommand) {
            uint8_t b = 0;
            if (read(app.cmdRead, &b, 1) == 1) HandleCommand(app, (AppCommand)b);
        } else if (id == kLooperInput && app.inputQueue) {
            AInputEvent* ev = nullptr;
            while (AInputQueue_getEvent(app.inputQueue, &ev) >= 0) {
                if (AInputQueue_preDispatchEvent(app.inputQueue, ev)) continue;   // the input method took it
                const bool handled = BackendOnInput(ev);
                AInputQueue_finishEvent(app.inputQueue, ev, handled ? 1 : 0);
            }
        } else {
            break;   // timeout, wake or error: nothing more right now
        }
        timeoutMs = 0;   // after the first event, only take what is already there
        if (app.lifecycle.Quitting()) return false;
    }
    return !app.lifecycle.Quitting();
}

} // namespace okay::android

using namespace okay::android;

extern "C" __attribute__((visibility("default"))) void ANativeActivity_onCreate(ANativeActivity* activity, void*, size_t) {
    App& app = TheApp();
    if (app.threadDone) {   // Android made the activity again in the same process: start from a clean state
        if (app.cmdRead >= 0) close(app.cmdRead);
        if (app.cmdWrite >= 0) close(app.cmdWrite);
        if (app.config) AConfiguration_delete(app.config);
        app.~App();
        new (&app) App();
    }
    app.activity = activity;
    app.filesDir = activity->internalDataPath ? activity->internalDataPath : "";
    app.config = AConfiguration_new();
    AConfiguration_fromAssetManager(app.config, activity->assetManager);
    ANativeActivityCallbacks* cb = activity->callbacks;
    cb->onStart = OnStart; cb->onResume = OnResume; cb->onPause = OnPause; cb->onStop = OnStop; cb->onDestroy = OnDestroy;
    cb->onSaveInstanceState = OnSaveInstanceState;
    cb->onWindowFocusChanged = OnWindowFocusChanged;
    cb->onNativeWindowCreated = OnNativeWindowCreated; cb->onNativeWindowDestroyed = OnNativeWindowDestroyed;
    cb->onNativeWindowResized = OnNativeWindowResized; cb->onNativeWindowRedrawNeeded = OnNativeWindowRedrawNeeded;
    cb->onInputQueueCreated = OnInputQueueCreated; cb->onInputQueueDestroyed = OnInputQueueDestroyed;
    cb->onContentRectChanged = OnContentRectChanged;
    cb->onConfigurationChanged = OnConfigurationChanged;
    cb->onLowMemory = OnLowMemory;
    int fds[2];
    if (pipe(fds) != 0) { LogLine(ANDROID_LOG_ERROR, "pipe failed: %s", std::strerror(errno)); ANativeActivity_finish(activity); return; }
    app.cmdRead = fds[0]; app.cmdWrite = fds[1];
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 8u * 1024u * 1024u);   // 8 MB, like a desktop main thread (deep scene and script recursion)
    pthread_t t;
    if (pthread_create(&t, &attr, GameThread, nullptr) != 0) { LogLine(ANDROID_LOG_ERROR, "could not start the game thread"); ANativeActivity_finish(activity); return; }
    pthread_attr_destroy(&attr);
    pthread_mutex_lock(&app.mu);
    while (!app.threadRunning) pthread_cond_wait(&app.cond, &app.mu);
    pthread_mutex_unlock(&app.mu);
}
