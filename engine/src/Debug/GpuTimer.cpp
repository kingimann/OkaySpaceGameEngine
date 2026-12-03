#include "okay/Debug/GpuTimer.hpp"

#include <atomic>
#include <chrono>

namespace okay {

namespace {
std::atomic<GpuTimer*>& ActiveSlot() {
    static std::atomic<GpuTimer*> p{nullptr};
    return p;
}
}

GpuTimer* ActiveGpuTimer() { return ActiveSlot().load(std::memory_order_acquire); }
void SetActiveGpuTimer(GpuTimer* timer) { ActiveSlot().store(timer, std::memory_order_release); }

CpuFenceGpuTimer::CpuFenceGpuTimer(Fence fence, Clock clock)
    : m_fence(std::move(fence)), m_clock(std::move(clock)) {}

double CpuFenceGpuTimer::Now() const {
    if (m_clock) return m_clock();
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void CpuFenceGpuTimer::BeginFrame() {
    if (!m_enabled) return;
    if (m_fence) m_fence();          // start from an idle GPU so the frame is not charged for the last one
    ++m_frame;
    m_cur = GpuFrameTiming();
    m_cur.frame = m_frame;
    m_open.clear();
    m_frameStart = Now();
    m_inFrame = true;
}

void CpuFenceGpuTimer::BeginScope(const char* name) {
    if (!m_enabled || !m_inFrame) return;
    if (m_fence) m_fence();
    GpuScopeTime s;
    s.name = name ? name : "";
    s.depth = (int)m_open.size();
    m_cur.scopes.push_back(std::move(s));
    Open o;
    o.index = m_cur.scopes.size() - 1;
    o.start = Now();
    m_open.push_back(o);
}

void CpuFenceGpuTimer::EndScope() {
    if (!m_enabled || !m_inFrame || m_open.empty()) return;
    if (m_fence) m_fence();
    Open o = m_open.back();
    m_open.pop_back();
    double ms = Now() - o.start;
    m_cur.scopes[o.index].ms = ms > 0.0 ? ms : 0.0;
}

void CpuFenceGpuTimer::EndFrame() {
    if (!m_enabled || !m_inFrame) return;
    while (!m_open.empty()) EndScope();   // a scope left open still reports
    if (m_fence) m_fence();
    double ms = Now() - m_frameStart;
    m_cur.totalMs = ms > 0.0 ? ms : 0.0;
    m_cur.fromHardware = false;
    m_ready.push_back(std::move(m_cur));
    m_cur = GpuFrameTiming();
    if (m_ready.size() > 8) m_ready.erase(m_ready.begin());
    m_inFrame = false;
}

bool CpuFenceGpuTimer::Poll(GpuFrameTiming& out) {
    if (m_ready.empty()) return false;
    out = std::move(m_ready.front());
    m_ready.erase(m_ready.begin());
    return true;
}

// ---- TimestampGpuTimer: the ring of frames shared by the hardware timers -------------------------------------------
void TimestampGpuTimer::SetEnabled(bool on) {
    m_enabled = on;
    if (!on) { m_inFrame = false; m_open.clear(); }
}

int TimestampGpuTimer::Next(int slot) {
    Slot& s = m_slots[slot];
    if (s.used >= kMaxStamps || !Stamp(slot, s.used)) return -1;
    return s.used++;
}

void TimestampGpuTimer::BeginFrame() {
    if (!m_enabled) return;
    ++m_frame;
    const int slot = (int)(m_frame % kSlots);
    Slot& s = m_slots[slot];
    if (s.pending && !Resolve(slot)) { s.pending = false; ++m_dropped; }   // never wait: that frame is lost
    s.used = 0;
    s.scopes.clear();
    s.frame = m_frame;
    m_cur = slot;
    m_open.clear();
    m_inFrame = true;
    FrameBegun(slot);
    s.begin = Next(slot);
}

void TimestampGpuTimer::BeginScope(const char* name) {
    if (!m_enabled || !m_inFrame) return;
    Slot& s = m_slots[m_cur];
    Scope sc;
    sc.name = name ? name : "";
    sc.depth = (int)m_open.size();
    sc.begin = Next(m_cur);
    s.scopes.push_back(std::move(sc));
    m_open.push_back(s.scopes.size() - 1);
}

void TimestampGpuTimer::EndScope() {
    if (!m_enabled || !m_inFrame || m_open.empty()) return;
    m_slots[m_cur].scopes[m_open.back()].end = Next(m_cur);
    m_open.pop_back();
}

void TimestampGpuTimer::EndFrame() {
    if (!m_enabled || !m_inFrame) return;
    while (!m_open.empty()) EndScope();
    Slot& s = m_slots[m_cur];
    s.end = Next(m_cur);
    FrameEnded(m_cur);
    s.pending = s.begin >= 0 && s.end >= 0;
    m_inFrame = false;
}

bool TimestampGpuTimer::Resolve(int slot) {
    Slot& s = m_slots[slot];
    std::vector<std::uint64_t> t;
    double perSecond = 0.0;
    bool invalid = false;
    if (!Read(slot, s.used, t, perSecond, invalid)) return false;
    s.pending = false;
    if (invalid || !(perSecond > 0.0) || (int)t.size() < s.used) { ++m_dropped; return true; }
    auto ms = [&](int a, int b) {
        if (a < 0 || b < 0 || t[(std::size_t)b] < t[(std::size_t)a]) return 0.0;
        return (double)(t[(std::size_t)b] - t[(std::size_t)a]) * 1000.0 / perSecond;
    };
    GpuFrameTiming f;
    f.frame = s.frame;
    f.fromHardware = true;
    f.totalMs = ms(s.begin, s.end);
    for (const Scope& sc : s.scopes) f.scopes.push_back(GpuScopeTime{sc.name, ms(sc.begin, sc.end), sc.depth});
    if (m_ready.size() >= 8) m_ready.erase(m_ready.begin());
    m_ready.push_back(std::move(f));
    return true;
}

bool TimestampGpuTimer::Poll(GpuFrameTiming& out) {
    for (;;) {   // oldest finished frames first; stop at the first one the GPU has not finished
        int oldest = -1;
        for (int i = 0; i < kSlots; ++i)
            if (m_slots[i].pending && (oldest < 0 || m_slots[i].frame < m_slots[oldest].frame)) oldest = i;
        if (oldest < 0 || !Resolve(oldest)) break;
    }
    if (m_ready.empty()) return false;
    out = std::move(m_ready.front());
    m_ready.erase(m_ready.begin());
    return true;
}

} // namespace okay
