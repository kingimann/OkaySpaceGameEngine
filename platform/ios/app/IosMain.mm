// The iOS app's main(): the shell (IosAppDelegate.mm, IosHost.mm) runs the OkaySpace player (player/main.cpp, compiled into the
// app with its main renamed okay_player_main, as on Android). Objective-C++ with ARC.
//
// The player owns its loop (`while (running) frame();`), and UIKit wants the main thread's run loop. So, once the first scene has
// its view and the Metal device (IosHost.mm AppStart -> PlayerGame::Start), a one-shot run loop timer calls the player on the
// main thread, and the player gives UIKit its turn from the backend: PollEvent and DelayMs run the main run loop (SetPump,
// IosBackend.hpp), where touches, keys, the lifecycle callbacks and main-queue blocks are delivered. A timer, not a main-queue
// block: a block would hold the main queue for the whole game and no other main-queue block (a permission answer, a download's
// completion) could run. The player's software frames go to the window's PresentPixels -> the Metal back buffer, and the
// display link (IosViewController.mm, also run from the pump) presents the newest one.
//
// Written from Apple's Core Foundation documentation (CFRunLoopRunInMode and its result codes, CFRunLoopTimerCreateWithHandler,
// CFRunLoopAddTimer, kCFRunLoopDefaultMode / kCFRunLoopCommonModes), NSBundle (resourcePath) and the engine's own headers.
// No other project's code.
#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "IosAppleGlue.h"

#include <memory>
#include <string>

// player/main.cpp's main (platform/ios/CMakeLists.txt renames it).
int okay_player_main(int argc, char** argv);

namespace {

/// Run the main run loop: `seconds` 0 = everything that is ready now; more = wait that long for input (the player's frame cap).
void PumpRunLoop(double seconds) {
    if (seconds <= 0.0) {
        for (int i = 0; i < 64; ++i)
            if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.0, true) != kCFRunLoopRunHandledSource) break;
        return;
    }
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
}

class PlayerGame final : public okay::ios::IosGame {
public:
    bool Start(okay::ios::IosBackend& backend, okay::platform::Window&, okay::rhi::Device&) override {
        backend.SetPump(&PumpRunLoop);
        NSString* res = [NSBundle mainBundle].resourcePath;
        gameDir_ = res ? std::string([[res stringByAppendingPathComponent:@"game"] UTF8String]) : std::string("game");
        PlayerGame* self = this;
        CFRunLoopTimerRef t = CFRunLoopTimerCreateWithHandler(kCFAllocatorDefault, CFAbsoluteTimeGetCurrent(), 0, 0, 0,
                                                              ^(CFRunLoopTimerRef) { self->Run(); });
        CFRunLoopAddTimer(CFRunLoopGetMain(), t, kCFRunLoopCommonModes);
        CFRelease(t);
        return true;
    }
    void Frame(double) override {}   // the player draws from its own loop; the display link presents its newest frame

private:
    void Run() {
        if (running_) return;
        running_ = true;
        std::string a0 = "OkaySpacePlayer", a1 = "--game-dir", a2 = gameDir_;
        char* argv[] = {&a0[0], &a1[0], &a2[0], nullptr};
        NSLog(@"OkaySpace: starting the player (game in %s)", gameDir_.c_str());
        const int code = okay_player_main(3, argv);
        NSLog(@"OkaySpace: the player returned %d", code);   // the app stays on its last frame; iOS apps do not quit themselves
    }

    std::string gameDir_;
    bool running_ = false;
};

} // namespace

int main(int argc, char** argv) {
    okay::ios::SetGame(std::unique_ptr<okay::ios::IosGame>(new PlayerGame()));
    return okay::ios::RunApp(argc, argv);
}
