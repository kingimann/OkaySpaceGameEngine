// The Mobile system's pure rules (engine/include/okay/Platform/MobilePower.hpp: the frame cap and quality from the
// battery, heat and idle time; Lifecycle.hpp: the app's suspend and resume state machine, its events and AppRunState)
// against the OkayScript port (okayscript/engine/platform/mobile.okay through mobile_c.okay, compiled with `okayscript
// build --emit obj` and linked here). Inputs: batteries known and unknown around the low level, every thermal state and
// settings combination, idle times around the limit; random sessions of OS callbacks (launch, focus, visibility, sizes
// with odd DPIs, covered, suspended with deadlines, saves, resumes, low memory, back, close) with Take after any of them,
// and the run state fed every event number. Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Platform/Lifecycle.hpp"
#include "okay/Platform/MobilePower.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_platform_mobile_decide_power(float level, bool charging, bool lowPower, int32_t thermal, float since, bool keep,
                                                  int32_t baseQ, int32_t fpsCap, bool onBattery, float lowLevel, bool hot, bool idle,
                                                  float idleSeconds, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_mobile_lifecycle_new();
OKAY_C void okay_platform_mobile_lifecycle_free(uint64_t h);
OKAY_C uint64_t okay_platform_mobile_lifecycle_step(uint64_t h, int32_t op, uint64_t a, uint64_t b, uint64_t c, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_mobile_run_new();
OKAY_C void okay_platform_mobile_run_free(uint64_t h);
OKAY_C uint64_t okay_platform_mobile_run_event(uint64_t h, int32_t type, uint8_t* out, uint64_t room);
}

namespace {

namespace pf = okay::platform;
namespace mo = okay::mobile;

static_assert(int(pf::EventType::AppWillSuspend) == 24 && int(pf::EventType::AppSuspended) == 25 &&
                  int(pf::EventType::AppWillResume) == 26 && int(pf::EventType::AppResumed) == 27 &&
                  int(pf::EventType::AppLowMemory) == 28 && int(pf::EventType::AppTerminating) == 29,
              "mobile.okay's event numbers");

std::string B(bool v) { return v ? "1 " : "0 "; }
std::string I(long long v) { return std::to_string(v) + " "; }
uint32_t FBits(float f) {
    uint32_t b = 0;
    std::memcpy(&b, &f, 4);
    return b;
}
float Odd(InputRandom& r) {
    switch (r.Below(10)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return -1.0f;
    case 2: return 0.0f;
    case 3: return 0.2f;
    case 4: return 0.19999999f;
    case 5: return 1.0f;
    default: return RandIn(r, -0.2f, 1.2f);
    }
}

std::string LifeText(pf::Lifecycle& l, uint64_t c) {
    return I(int(l.Phase())) + B(l.Visible()) + B(l.Focused()) + B(l.ShouldRender()) + B(l.ShouldRunLogic()) + I(l.Size().w) +
           I(l.Size().h) + I(FBits(l.Dpi())) + B(l.SuspendReady()) + B(l.SuspendOverdue(c)) + B(l.Peek());
}

}  // namespace

int main() {
    InputRandom r(0x0b17e5a7e11eULL);

    // ---- battery saving
    {
        int bad = 0, n = 0;
        for (int i = 0; i < 200000; ++i, ++n) {
            mo::PowerInputs in;
            in.batteryLevel = Odd(r);
            in.charging = r.Below(2) == 0;
            in.lowPowerMode = r.Below(4) == 0;
            in.thermal = okay::hw::ThermalState(r.Below(4));
            in.secondsSinceInput = r.Below(3) == 0 ? 30.0f : RandIn(r, 0.0f, 700.0f);
            in.keepDrawing = r.Below(4) == 0;
            in.baseQuality = int(r.Below(6)) - 2;
            mo::PowerSettings s;
            static const int kCaps[] = {30, 60, 0, 45, -1, 120};
            s.fpsCap = kCaps[r.Below(6)];
            s.lowerQualityOnBattery = r.Below(3) != 0;
            s.lowBatteryLevel = r.Below(2) ? 0.2f : RandIn(r, 0.0f, 1.0f);
            s.lowerQualityWhenHot = r.Below(3) != 0;
            s.pauseRenderingWhenIdle = r.Below(3) != 0;
            s.idleSeconds = r.Below(2) ? 30.0f : RandIn(r, 5.0f, 600.0f);
            const mo::PowerDecision d = mo::DecidePower(in, s);
            const std::string want = I(d.fpsCap) + I(d.quality) + B(d.idle) + d.reason;
            const std::string got = RoomText([&](uint8_t* o, uint64_t room) {
                return okay_platform_mobile_decide_power(in.batteryLevel, in.charging, in.lowPowerMode, int(in.thermal), in.secondsSinceInput,
                                                         in.keepDrawing, in.baseQuality, s.fpsCap, s.lowerQualityOnBattery, s.lowBatteryLevel,
                                                         s.lowerQualityWhenHot, s.pauseRenderingWhenIdle, s.idleSeconds, o, room);
            });
            if (!SameTextShown(want, got, "DecidePower", i)) ++bad;
        }
        ReportCount("power decisions", n, bad);
    }
    // ---- the lifecycle
    {
        int bad = 0, n = 0, suspends = 0;
        for (int sess = 0; sess < 4000; ++sess) {
            pf::Lifecycle l;
            const uint64_t h = okay_platform_mobile_lifecycle_new();
            uint64_t now = r.Below(4) == 0 ? ~uint64_t(0) - r.Below(20000) : r.Below(100000);
            for (int step = 0; step < 40; ++step, ++n) {
                const int op = int(r.Below(13));
                bool closeNow = false;
                uint64_t a = r.Below(2), b = 0, c = 0;
                now += r.Below(3000);
                c = now;
                switch (op) {
                case 0: l.Launched(); break;
                case 1: l.Activated(a != 0); break;
                case 2: l.VisibilityChanged(a != 0); break;
                case 3: {
                    float w = RandIn(r, -10.0f, 3000.0f), hh = RandIn(r, -10.0f, 3000.0f);
                    float dpi = r.Below(3) == 0 ? 96.0f : (r.Below(5) == 0 ? -1.0f : RandIn(r, 48.0f, 400.0f));
                    if (r.Below(8) == 0) w = std::numeric_limits<float>::quiet_NaN();
                    l.Resized(w, hh, dpi);
                    a = FBits(w);
                    b = FBits(hh);
                    c = FBits(dpi);
                    break;
                }
                case 4: l.WillSuspend(); break;
                case 5: {
                    a = now;
                    b = r.Below(4) == 0 ? r.Below(600) : 5000;
                    l.Suspending(a, b);
                    ++suspends;
                    break;
                }
                case 6: l.SaveDone(); break;
                case 7: l.Resuming(); break;
                case 8: l.LowMemory(); break;
                case 9: l.BackRequested(); break;
                case 10:
                    closeNow = r.Below(4) == 0;   // a close now and then; else the step does nothing
                    if (closeNow) l.WindowClosed();
                    break;
                default: break;
                }
                std::string want;
                if (op == 11) {
                    const pf::LifecyclePending p = l.Take();
                    std::vector<pf::EventType> evs;
                    pf::LifecycleEvents(p, evs);
                    want = LifeText(l, c) + "| " + B(p.willSuspend) + B(p.saveState) + B(p.trimGpu) + B(p.resumed) + B(p.lowMemory) +
                           B(p.exitRequested) + B(p.back) + B(p.resized) + "| ";
                    for (pf::EventType e : evs) want += I(int(e));
                } else {
                    want = LifeText(l, c);
                }
                const int sendOp = op == 10 && !closeNow ? 12 : op;
                const std::string got = RoomText([&](uint8_t* o, uint64_t room) {
                    return okay_platform_mobile_lifecycle_step(h, sendOp, a, b, c, o, room);
                });
                if (!SameTextShown(want, got, "lifecycle", n)) ++bad;
            }
            okay_platform_mobile_lifecycle_free(h);
        }
        ReportCount("lifecycle steps", n, bad);
        std::printf("suspends: %d\n", suspends);
    }
    // ---- the run state
    {
        int bad = 0, n = 0;
        for (int sess = 0; sess < 3000; ++sess) {
            pf::AppRunState s;
            const uint64_t h = okay_platform_mobile_run_new();
            for (int step = 0; step < 30; ++step, ++n) {
                const int t = r.Below(3) == 0 ? int(r.Below(40)) : 24 + int(r.Below(6));
                const pf::AppRunState::Actions a = s.OnEvent(pf::EventType(t));
                const std::string want = B(a.saveNow) + B(a.freeMemory) + B(a.pauseChanged) + B(a.resetFrameClock) + B(s.Paused()) +
                                         B(s.ShouldRender()) + B(s.InBackground());
                const std::string got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_mobile_run_event(h, t, o, room); });
                if (!SameTextShown(want, got, "run state", n)) ++bad;
            }
            okay_platform_mobile_run_free(h);
        }
        ReportCount("run state events", n, bad);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
