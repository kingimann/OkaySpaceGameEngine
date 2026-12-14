// OkayInput's gameplay timing helpers (okayinput/include/okay/Input/InputBuffer.hpp: InputBuffer and CoyoteTime) against
// the OkayScript port (okayscript/engine/okayinput/timing.okay through timing_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Random runs of presses, frame updates (also zero, negative, huge,
// NaN and infinite times), Pending and Consume with random windows (also the default 0.15 s), Clear; landings, falls,
// jumps and CanUse with random windows (also the default 0.1 s): the same answer each call and the same time off the
// ground, bit for bit. Our own code.
#include "c_abi.hpp"
#include "okay/Input/InputBuffer.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>

using namespace okay;

namespace {
struct BufferC { float since; bool has; };
struct CoyoteC { float off; bool used, grounded; };
static_assert(sizeof(BufferC) == 8 && sizeof(CoyoteC) == 8, "timing.okay's Buffer and Coyote have these layouts");
}  // namespace

extern "C" {
OKAY_C void okay_input_buffer_press(BufferC* b);
OKAY_C void okay_input_buffer_update(BufferC* b, float dt);
OKAY_C bool okay_input_buffer_pending(BufferC b, float window);
OKAY_C bool okay_input_buffer_consume(BufferC* b, float window);
OKAY_C void okay_input_buffer_clear(BufferC* b);
OKAY_C void okay_input_coyote_update(CoyoteC* c, bool grounded, float dt);
OKAY_C bool okay_input_coyote_can_use(CoyoteC c, float window);
OKAY_C void okay_input_coyote_use(CoyoteC* c);
}

namespace {

float Dt(InputRandom& r) {
    if (r.Below(20) == 0) return RandomOdd(r, -0.1f, 0.5f, 1e30f, true);
    return RandIn(r, 0.0f, 0.06f);
}
float Window(InputRandom& r, float def) {
    if (r.Below(3) == 0) return def;
    return RandomOdd(r, -0.05f, 0.4f, 1e30f, true);
}

void CompareBuffer() {
    InputRandom r(0xB0F7u);
    int compared = 0, bad = 0, consumed = 0;
    for (int run = 0; run < 3000; ++run) {
        InputBuffer c;
        BufferC o{0.0f, false};
        for (int step = 0; step < 60; ++step) {
            const uint32_t op = r.Below(8);
            bool ok = true;
            if (op == 0) {
                c.Press();
                okay_input_buffer_press(&o);
            } else if (op == 1) {
                const float w = Window(r, 0.15f);
                const bool a = c.Consume(w);
                const bool b = okay_input_buffer_consume(&o, w);
                if (a) ++consumed;
                ok = SameIntShown(a, b, "buffer consume", compared);
            } else if (op == 2) {
                const float w = Window(r, 0.15f);
                ok = SameIntShown(c.Pending(w), okay_input_buffer_pending(o, w), "buffer pending", compared);
            } else if (op == 3 && r.Below(4) == 0) {
                c.Clear();
                okay_input_buffer_clear(&o);
            } else {
                const float dt = Dt(r);
                c.Update(dt);
                okay_input_buffer_update(&o, dt);
            }
            ok = SameIntShown(c.Pending(), okay_input_buffer_pending(o, 0.15f), "buffer pending", compared) && ok;
            ++compared;
            if (!ok) ++bad;
        }
    }
    ReportCount("buffer calls", compared, bad);
    std::printf("presses used: %d\n", consumed);
}

void CompareCoyote() {
    InputRandom r(0xC070u);
    int compared = 0, bad = 0, graces = 0;
    for (int run = 0; run < 3000; ++run) {
        CoyoteTime c;
        CoyoteC o{0.0f, false, true};
        for (int step = 0; step < 60; ++step) {
            const uint32_t op = r.Below(6);
            bool ok = true;
            if (op == 0) {
                c.Use();
                okay_input_coyote_use(&o);
            } else if (op == 1) {
                const float w = Window(r, 0.1f);
                const bool a = c.CanUse(w);
                if (a && c.TimeOffGround() > 0.0f) ++graces;
                ok = SameIntShown(a, okay_input_coyote_can_use(o, w), "coyote can use", compared);
            } else {
                const bool grounded = r.Below(3) == 0;
                const float dt = Dt(r);
                c.Update(grounded, dt);
                okay_input_coyote_update(&o, grounded, dt);
            }
            ok = SameBits(c.TimeOffGround(), o.off, "coyote time off", compared) && ok;
            ok = SameIntShown(c.CanUse(), okay_input_coyote_can_use(o, 0.1f), "coyote can use", compared) && ok;
            ++compared;
            if (!ok) ++bad;
        }
    }
    ReportCount("coyote calls", compared, bad);
    std::printf("jumps in the grace time: %d\n", graces);
}

}  // namespace

int main() {
    CompareBuffer();
    CompareCoyote();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
