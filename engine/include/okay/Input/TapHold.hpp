#pragma once
// One button, two meanings: let go before `holdTime` = a tap; still down at `holdTime` = a hold. Each result is given
// once per press. Part of the Input system. Pure (no window, no Input calls, no clock: the caller passes the frame time),
// header only, free of <mutex>/<thread> (rule 21a). Moved here from the vehicle control scheme's enter key
// (VehicleControlScheme.hpp EnterHold, which is now this) so OkayConsole's escape holds (console/system/Escape.hpp) use
// the same code. The decision can run in OkayScript in an engine built with it (OKAY_OKAYSCRIPT_INPUT,
// okayscript/engine/input/input.okay; chosen at start, InputLogic.hpp); InputLogic.hpp has the C++ version (a program without the engine, such as
// OkayConsole, always uses that). Our own code.
#include "okay/Input/InputLogic.hpp"

namespace okay {

struct TapHold {
    enum Result { Nothing, Tap, Hold };
    float held = 0.0f;
    bool down = false, fired = false;
    /// Feed the button state once a frame. `dt` in seconds.
    Result Update(bool isDown, float dt, float holdTime) {
        inputlogic::TapHoldState s{held, down, fired};
        const int r = inputlogic::TapHoldUpdate(s, isDown, dt, holdTime);
        held = s.held;
        down = s.down;
        fired = s.fired;
        return r == 2 ? Hold : r == 1 ? Tap : Nothing;
    }
    /// How far into the hold (0..1) the button is; 0 when up or once the hold fired. For a "keep holding" ring.
    float Progress(float holdTime) const {
        const inputlogic::TapHoldState s{held, down, fired};
        return inputlogic::TapHoldProgress(s, holdTime);
    }
    void Reset() { held = 0.0f; down = false; fired = false; }
};

}  // namespace okay
