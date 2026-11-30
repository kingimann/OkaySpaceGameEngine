#pragma once
// One button, two meanings: let go before `holdTime` = a tap; still down at `holdTime` = a hold. Each result is given
// once per press. Part of the Input system. Pure (no window, no Input calls, no clock: the caller passes the frame time),
// header only, free of <mutex>/<thread> (rule 21a). Moved here from the vehicle control scheme's enter key
// (VehicleControlScheme.hpp EnterHold, which is now this) so OkayConsole's escape holds (console/system/Escape.hpp) use
// the same code. Our own code.
namespace okay {

struct TapHold {
    enum Result { Nothing, Tap, Hold };
    float held = 0.0f;
    bool down = false, fired = false;
    /// Feed the button state once a frame. `dt` in seconds.
    Result Update(bool isDown, float dt, float holdTime) {
        Result r = Nothing;
        if (isDown) {
            if (!down) { held = 0.0f; fired = false; }
            held += dt;
            if (!fired && held >= holdTime) { fired = true; r = Hold; }
        } else if (down && !fired) r = Tap;
        down = isDown;
        return r;
    }
    /// How far into the hold (0..1) the button is; 0 when up or once the hold fired. For a "keep holding" ring.
    float Progress(float holdTime) const {
        if (!down || fired || holdTime <= 0.0f) return 0.0f;
        const float p = held / holdTime;
        return p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
    }
    void Reset() { held = 0.0f; down = false; fired = false; }
};

}  // namespace okay
