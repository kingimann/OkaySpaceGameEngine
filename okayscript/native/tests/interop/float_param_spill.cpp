// The C side of float_param_spill.okay: every operation, in a fixed order, on one state, printing what the OkayScript
// side gives back. The SET_PULSE steps crashed before the fix (x64/select.cpp slotCount). Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

struct State {
    int32_t source;
    bool manualPulse;
    float pulseTime;
};

extern "C" {
OKAY_C bool okay_fps_step(State* s, int32_t op, float t);
}

int main() {
    State s{0, false, 0.0f};
    const int32_t ops[10] = {0, 4, 1, 4, 5, 2, 3, 4, 9, -1};
    for (int i = 0; i < 10; ++i) {
        const bool vis = okay_fps_step(&s, ops[i], 1.5f * (float)(i + 1));
        std::printf("op %d: visible %d source %d pulse %d %.2f\n", (int)ops[i], vis ? 1 : 0, (int)s.source,
                    s.manualPulse ? 1 : 0, (double)s.pulseTime);
    }
    return 0;
}
