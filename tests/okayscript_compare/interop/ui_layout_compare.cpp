// The pure part of the per-frame UI layout (engine/src/UI/UILayoutUpdate.cpp: UIKeyboardLift, how far a focused text
// field moves up above an on-screen keyboard) against its OkayScript port (okayscript/engine/ui/layout.okay through
// layout_c.okay, compiled with `okayscript build --emit obj` and linked here). The engine's .cpp is compiled here
// unchanged; its scene functions are not called, and the linker drops them (ui_layout_compare.cxxflags: one section per
// function, --gc-sections), so nothing else of the engine is linked. That works with the GNU linker on ELF only, so
// this program is not in the windows-x64 run (ui_layout_compare.only); the windows-x64 code runs through the stand-ins.
// Random fields, screens, keyboards and margins (also NaN, infinities, -0, zero and negative ones) must give the same
// bits. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/UI/UILayoutUpdate.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>

extern "C" {
OKAY_C float okay_ui_layout_keyboard_lift(float top, float bottom, float screenH, float keyboardH, float margin);
}

int main() {
    InputRandom rnd(0x6B3D10F7A99C4E21ULL);
    int bad = 0, lifted = 0, capped = 0;
    const int n = 200000;
    for (int i = 0; i < n; ++i) {
        const float screenH = RandomOdd(rnd, 0.0f, 2400.0f, 1.0e30f, true);
        const float keyboardH = rnd.Below(5) == 0 ? RandomOdd(rnd, 0.0f, 1200.0f, 1.0e30f, true)
                                                  : RandomRange(rnd, 0.0f, 1200.0f);
        const float top = RandomOdd(rnd, -200.0f, 2400.0f, 1.0e30f, true);
        const float height = RandomRange(rnd, 0.0f, 3000.0f);
        const float bottom = rnd.Below(20) == 0 ? RandomOdd(rnd, -200.0f, 2400.0f, 1.0e30f, true) : top + height;
        const float margin = rnd.Below(4) == 0 ? RandomOdd(rnd, -20.0f, 60.0f, 1.0e30f, true) : 8.0f;
        const float a = okay::UIKeyboardLift(top, bottom, screenH, keyboardH, margin);
        const float b = okay_ui_layout_keyboard_lift(top, bottom, screenH, keyboardH, margin);
        if (a > 0.0f) ++lifted;
        if (a > 0.0f && a == top - margin) ++capped;
        if (!SameFloat(a, b, "keyboard lift", i, true)) ++bad;
    }
    std::printf("fields: %d (lifted: %d, kept at the top: %d)\n", n, lifted, capped);
    ReportCount("keyboard lift", n, bad);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
