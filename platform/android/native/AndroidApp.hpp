#pragma once
// Private to the Android build: the state our NativeActivity glue (AndroidGlue.cpp) shares with the platform backend
// (AndroidBackend.cpp) and the JNI calls (AndroidJni.cpp). Android only (NDK headers).
//
// Threads: Android calls the ANativeActivityCallbacks on its UI thread. The game (the player's main loop) runs on a thread of
// its own that the glue starts in ANativeActivity_onCreate. The UI thread only writes one command byte into a pipe (and for
// the commands Lifecycle::MustWait names, waits until the game thread has handled it); the game thread reads the pipe through
// its ALooper, inside Backend::PumpEvents. pthread mutex + condition variable (this file is never built for Windows, rule 21a).
#include "../AndroidLifecycle.hpp"
#include <android/configuration.h>
#include <android/input.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <pthread.h>
#include <string>

namespace okay::android {

enum LooperId { kLooperCommand = 1, kLooperInput = 2 };

struct App {
    ANativeActivity* activity = nullptr;
    AConfiguration* config = nullptr;
    ALooper* looper = nullptr;           // the game thread's
    int cmdRead = -1, cmdWrite = -1;

    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    // Written by the UI thread under `mu` before the command byte; taken by the game thread under `mu`.
    ANativeWindow* pendingWindow = nullptr;
    AInputQueue* pendingQueue = nullptr;
    unsigned posted = 0, handled = 0;    // MustWait commands: the UI thread waits for handled to catch up
    bool threadRunning = false, threadDone = false;

    // Game-thread only.
    ANativeWindow* window = nullptr;
    AInputQueue* inputQueue = nullptr;
    AndroidLifecycle lifecycle;   // platform::Lifecycle plus the window and its surface (AndroidLifecycle.hpp)
    std::string filesDir;                // internalDataPath
    std::string gameDir, saveDir;
    int contentLeft = 0, contentTop = 0, contentRight = 0, contentBottom = 0;   // onContentRectChanged
    // The window is measured in dp, its drawable in pixels (the OkaySpace app, AndroidAppMain.cpp; set before the backend starts).
    // Off (the player): the window is the frame, the screen divided by a whole number (AndroidBackend.cpp AndroidWindow::Scale).
    bool windowInDp = false;
};

App& TheApp();

/// Game thread: handle one command read from the pipe (AndroidGlue.cpp). The backend calls it from PumpEvents.
void HandleCommand(App& app, AppCommand c);
/// Game thread, before the backend starts: Paths' folders (filesDir, cacheDir) and asset reader (the APK), hw's platform probe and
/// okay::mobile's Services (AndroidBackend.cpp).
void InstallPlatformServices(const std::string& filesDir, const std::string& cacheDir);
/// Game thread: the backend's handler for a lifecycle result and for input (AndroidBackend.cpp).
void BackendOnLifecycle(const LifecycleActions& a);
/// Game thread: one input event; returns whether it was handled (AInputQueue_finishEvent).
bool BackendOnInput(AInputEvent* e);

/// Read every pending looper event; `timeoutMs` -1 waits for one. Returns false when the app is being destroyed.
bool PumpLooper(int timeoutMs);

void LogLine(int prio, const char* fmt, ...);

} // namespace okay::android
