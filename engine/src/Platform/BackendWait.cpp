// The idle wait every backend shares: the wake flag (NoteWake / TakeWake, Internal.hpp) and the portable
// Backend::WaitEvents / WakeWait. Its own file so the Xbox UWP build, whose UwpPlatform.cpp stands in for Platform.cpp,
// gets the same code (and Backend's type information, which lives with WaitEvents, the class's first out-of-line virtual).
#include "okay/Platform/Platform.hpp"
#include "Internal.hpp"
#include <algorithm>
#include <atomic>

namespace okay::platform {

namespace {
std::atomic<bool> g_wakeWanted{false};
}
void NoteWake() { g_wakeWanted.store(true); }
bool TakeWake() { return g_wakeWanted.exchange(false); }

// The portable wait: short sleeps, each followed by a look at the system's queue and the wake flag, so an event is
// picked up within a slice (2 ms) and the loop never spins.
bool Backend::WaitEvents(uint32_t timeoutMs) {
    const uint64_t f = PerfFrequency(), t0 = PerfCounter();
    for (;;) {
        PumpEvents();
        if (TakeWake() || HasPendingEvents()) return true;
        const uint64_t spentMs = f ? (PerfCounter() - t0) * 1000ull / f : timeoutMs;
        if (spentMs >= timeoutMs) return false;
        DelayMs((uint32_t)std::min<uint64_t>(2, timeoutMs - spentMs));
    }
}
void Backend::WakeWait() { NoteWake(); }

} // namespace okay::platform
