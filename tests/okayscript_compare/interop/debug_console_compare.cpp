// The error console's data model (engine/src/Debug/ConsoleModel.cpp: okay::ConsoleModel, ParseConsoleSource) against
// the OkayScript port (okayscript/engine/debug/console_model.okay through console_model_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Messages made of source tags ([Object: ..], [Asset: file:line], file
// texts with lines and columns, OkayScript errors), category prefixes and plain words, damaged now and then, read by both
// ParseConsoleSource; then random sessions on both models: Add with and without an explicit source and with an active
// ConsoleSourceScope (the port gets it as an argument), lines from the Log with their [tag] prefix, frames, pause,
// pause on error, clear, capacity changes, filters and collapse; after each step a random check: the rows (current view
// and any filter), every entry, Find forward and back, FindAll, CopyAll, the counts. The C++'s clock is a function the
// test sets; the port is given the same time. Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Debug/ConsoleModel.hpp"
#include "../../../engine/src/Debug/ConsoleModel.cpp"

#include "compare_util.hpp"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_console_new(uint64_t capacity);
OKAY_C void okay_debug_console_free(uint64_t h);
OKAY_C void okay_debug_console_source(uint64_t h, int32_t which, int32_t kind, const uint8_t* p, uint64_t np, const uint8_t* g,
                                      uint64_t ng, const uint8_t* c, uint64_t nc, const uint8_t* n, uint64_t nn, int32_t line,
                                      int32_t column);
OKAY_C void okay_debug_console_add(uint64_t h, int32_t level, const uint8_t* m, uint64_t nm, const uint8_t* c, uint64_t nc,
                                   bool useExplicit, double now);
OKAY_C void okay_debug_console_add_log(uint64_t h, int32_t level, const uint8_t* m, uint64_t nm, double now);
OKAY_C void okay_debug_console_parse_prefix(uint64_t h, bool on);
OKAY_C void okay_debug_console_set_frame(uint64_t h, uint64_t f);
OKAY_C void okay_debug_console_next_frame(uint64_t h);
OKAY_C uint64_t okay_debug_console_frame(uint64_t h);
OKAY_C void okay_debug_console_paused(uint64_t h, bool on);
OKAY_C uint64_t okay_debug_console_dropped(uint64_t h);
OKAY_C void okay_debug_console_pause_on_error(uint64_t h, bool on);
OKAY_C bool okay_debug_console_pause_requested(uint64_t h);
OKAY_C bool okay_debug_console_consume_pause(uint64_t h);
OKAY_C void okay_debug_console_clear(uint64_t h);
OKAY_C void okay_debug_console_capacity(uint64_t h, uint64_t n);
OKAY_C uint64_t okay_debug_console_size(uint64_t h);
OKAY_C uint64_t okay_debug_console_total(uint64_t h);
OKAY_C uint64_t okay_debug_console_counts(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_debug_console_filter(uint64_t h, uint32_t mask, const uint8_t* c, uint64_t nc, const uint8_t* t, uint64_t nt,
                                      bool cs);
OKAY_C void okay_debug_console_collapse(uint64_t h, bool on);
OKAY_C uint64_t okay_debug_console_rows(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_console_rows_with(uint64_t h, uint32_t mask, const uint8_t* c, uint64_t nc, const uint8_t* t,
                                             uint64_t nt, bool cs, bool collapse, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_console_entries(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_debug_console_find(uint64_t h, const uint8_t* q, uint64_t nq, uint64_t start, bool forward, bool cs);
OKAY_C uint64_t okay_debug_console_find_all(uint64_t h, const uint8_t* q, uint64_t nq, bool cs, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_console_copy_all(uint64_t h, bool visibleOnly, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_console_parse_source(const uint8_t* m, uint64_t nm, uint8_t* out, uint64_t room);
}

namespace {

using okay::ConsoleSource;
using Level = okay::Log::Level;

// ---- the C++'s answers written as the port's C interface writes its own

void Sep(std::string& s) { s += '\x1f'; }
std::string HexOf(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    char t[20];
    std::snprintf(t, sizeof t, "%016" PRIx64, b);
    return t;
}
void SourceText(std::string& s, const ConsoleSource& src) {
    s += std::to_string((int)src.kind); Sep(s);
    s += src.path; Sep(s);
    s += src.guid; Sep(s);
    s += src.component; Sep(s);
    s += src.nodeId; Sep(s);
    s += std::to_string(src.line); Sep(s);
    s += std::to_string(src.column); Sep(s);
    s += src.Valid() ? "valid" : "-";
}
void EntryText(std::string& s, const okay::ConsoleEntry& e) {
    s += std::to_string(e.seq); Sep(s);
    s += std::to_string((int)e.level); Sep(s);
    s += e.category; Sep(s);
    s += e.message; Sep(s);
    SourceText(s, e.source); Sep(s);
    s += HexOf(e.timeSec); Sep(s);
    s += std::to_string(e.frame);
}
std::string RowsText(const std::vector<okay::ConsoleRow>& rows) {
    std::string s;
    for (const okay::ConsoleRow& r : rows) {
        EntryText(s, r.entry); Sep(s);
        s += std::to_string(r.repeat); Sep(s);
        s += std::to_string(r.lastSeq); Sep(s);
        s += std::to_string(r.lastFrame); Sep(s);
        s += HexOf(r.lastTimeSec);
        s += '\x1e';
    }
    return s;
}

// ---- inputs

const char* kWords[] = {"hp", "10", "net", "Player", "World/Props/Crate", "error", "line", "x", "OkayScript", "column",
                        "Assets/Level1.okayscene", "a.b", "file.png:", ":12", "script.okayscript:12:5", "crate.PNG:7"};
std::string Word(InputRandom& r) { return kWords[r.Below(sizeof kWords / sizeof kWords[0])]; }
std::string Digits(InputRandom& r) {
    const uint32_t n = 1 + (r.Below(8) == 0 ? r.Below(11) : r.Below(4));
    std::string s;
    for (uint32_t i = 0; i < n; ++i) s += char('0' + r.Below(10));
    return s;
}
std::string PathText(InputRandom& r) {
    static const char* names[] = {"Assets/crate", "a", "x/y/z", ".hidden", "dir.v2/file", "noext", "w"};
    static const char* exts[] = {"png", "okayscene", "okayscript", "123", "a1", "TXT", "", "abcdefghijk", "x-y", "okayvs"};
    std::string s = names[r.Below(7)];
    if (r.Below(6) != 0) {
        s += '.';
        s += exts[r.Below(10)];
    }
    const uint32_t k = r.Below(5);
    if (k >= 1) s += ":" + Digits(r);
    if (k >= 3) s += ":" + Digits(r);
    if (r.Below(5) == 0) s += ".,;:)]}"[r.Below(7)];
    return s;
}
std::string MessageText(InputRandom& r) {
    std::string s;
    const uint32_t kind = r.Below(12);
    if (kind == 0) {
        static const char* tags[] = {"[Object:", "[object: ", "[GameObject:", "[ASSET:", "[asset: ", "[File:", "[file:", "[Obj:"};
        s += tags[r.Below(8)];
        const uint32_t b = r.Below(4);
        if (b == 0) s += "  ";
        else if (b == 1) s += " World/Props/Crate ";
        else s += PathText(r);
        if (r.Below(6) != 0) s += "]";
        s += " ";
    } else if (kind == 1) {
        static const char* cats[] = {"[net] ", "[a.b-c_D9]", "[x]", "[]", "[ab cd] ", "[Object: A/B] ", "[toolongtagtoolongtagtoolongtag12] ",
                                     "[toolongtagtoolongtagtoolongtag1234] ", "[a] ", "[ok]  "};
        s += cats[r.Below(10)];
    } else if (kind == 2) {
        s += "OkayScript";
        s += r.Below(2) ? ": line " : " update(): line ";
        s += Digits(r);
        if (r.Below(2)) s += ", column " + Digits(r);
        if (r.Below(4) != 0) s += ":";
        s += " bad";
    }
    const uint32_t words = r.Below(6);
    for (uint32_t i = 0; i < words; ++i) {
        if (!s.empty()) s += r.Below(5) == 0 ? "\t" : " ";
        const uint32_t w = r.Below(4);
        if (w == 0) s += PathText(r);
        else if (w == 1) s += "\"" + PathText(r) + "\"";
        else s += Word(r);
        if (r.Below(10) == 0) s += "[Asset: " + PathText(r) + "]";
    }
    if (r.Below(8) == 0) s = DamagedText(r, s, "[]:./ \tOo0123", 13, true);
    return s;
}

std::vector<std::string> g_pool;   // a small set of messages, so rows repeat and collapse
std::string PoolOrNew(InputRandom& r) {
    if (!g_pool.empty() && r.Below(3) != 0) return PickFrom(r, g_pool);
    std::string m = MessageText(r);
    if (g_pool.size() < 24) g_pool.push_back(m);
    else g_pool[r.Below(24)] = m;
    return m;
}
std::string CategoryText(InputRandom& r) {
    static const char* cats[] = {"", "", "net", "Net", "physics", "a b", "render"};
    return cats[r.Below(7)];
}
std::string QueryText(InputRandom& r) {
    static const char* qs[] = {"", "hp", "HP", "net", "crate", "Crate", "line", "x", "okayscene", "zz", "1", "World"};
    return qs[r.Below(12)];
}
ConsoleSource RandomSource(InputRandom& r) {
    ConsoleSource s;
    s.kind = (ConsoleSource::Kind)r.Below(5);
    static const char* paths[] = {"", "", "World/Enemy", "Assets/a.okayscript", "graphs/g.okayvs"};
    s.path = paths[r.Below(5)];
    s.guid = r.Below(3) == 0 ? "guid-" + std::to_string(r.Below(5)) : "";
    s.component = r.Below(4) == 0 ? "Rigidbody" : "";
    s.nodeId = r.Below(4) == 0 ? "n" + std::to_string(r.Below(9)) : "";
    s.line = r.Below(3) == 0 ? (int)r.Below(200) : 0;
    s.column = r.Below(4) == 0 ? (int)r.Below(80) : 0;
    return s;
}
void SendSource(uint64_t h, int which, const ConsoleSource& s) {
    okay_debug_console_source(h, which, (int)s.kind, CBytes(s.path), s.path.size(), CBytes(s.guid), s.guid.size(),
                              CBytes(s.component), s.component.size(), CBytes(s.nodeId), s.nodeId.size(), s.line, s.column);
}
double TimeValue(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k == 0) return 1.0005;
    if (k == 1) return 2.0625;
    if (k == 2) return -0.0004;
    if (k == 3) return 1e20;
    if (k == 4) return std::numeric_limits<double>::infinity();
    if (k == 5) return 0.0;
    return (double)r.Below(1u << 30) / 4096.0;
}
okay::ConsoleFilter RandomFilter(InputRandom& r) {
    okay::ConsoleFilter f;
    f.levelMask = r.Below(3) == 0 ? 0xFu : r.Below(32);
    f.category = r.Below(3) == 0 ? CategoryText(r) : "";
    f.text = r.Below(2) == 0 ? QueryText(r) : "";
    f.caseSensitive = r.Below(2) == 0;
    return f;
}

double g_now = 0.0;

}  // namespace

int main() {
    okay::Log::console = false;

    // ---- ParseConsoleSource on its own
    InputRandom rnd(0x5eed0c0e5011ULL);
    int compared = 0, bad = 0, found = 0;
    for (int i = 0; i < 120000; ++i) {
        const std::string m = MessageText(rnd);
        std::string a;
        const ConsoleSource src = okay::ParseConsoleSource(m);
        SourceText(a, src);
        found += src.kind != ConsoleSource::Kind::None;
        const std::string b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_parse_source(CBytes(m), m.size(), o, n); });
        ++compared;
        if (!SameTextShown(a, b, "source", i)) ++bad;
    }
    ReportCount("message sources", compared, bad);
    std::printf("sources found: %d\n", found);

    // ---- sessions
    compared = bad = 0;
    long long added = 0, collapsedRows = 0, checks = 0, finds = 0;
    for (int session = 0; session < 1500; ++session) {
        const size_t cap = rnd.Below(6) == 0 ? rnd.Below(3) : 1 + rnd.Below(40);
        okay::ConsoleModel cpp(cap);
        cpp.SetClock([] { return g_now; });
        const uint64_t h = okay_debug_console_new(cap);
        g_pool.clear();
        const int steps = 20 + (int)rnd.Below(120);
        for (int step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(40);
            if (op < 18) {   // Add
                const Level level = (Level)rnd.Below(4);
                const std::string m = PoolOrNew(rnd);
                const std::string c = CategoryText(rnd);
                const bool useExplicit = rnd.Below(3) == 0;
                const bool useAmbient = rnd.Below(4) == 0;
                const ConsoleSource ex = useExplicit ? RandomSource(rnd) : ConsoleSource{};
                const ConsoleSource am = useAmbient ? RandomSource(rnd) : ConsoleSource{};
                g_now = TimeValue(rnd);
                SendSource(h, 0, ex);
                SendSource(h, 1, am);
                if (useAmbient) {
                    okay::ConsoleSourceScope scope(am);
                    if (useExplicit) cpp.Add(level, m, c, ex);
                    else cpp.Add(level, m, c);
                } else if (useExplicit) {
                    cpp.Add(level, m, c, ex);
                } else {
                    cpp.Add(level, m, c);
                }
                okay_debug_console_add(h, (int)level, CBytes(m), m.size(), CBytes(c), c.size(), useExplicit, g_now);
                ++added;
            } else if (op < 24) {   // a Log line through the sink's path
                const Level level = (Level)rnd.Below(4);
                const std::string m = PoolOrNew(rnd);
                const bool useAmbient = rnd.Below(4) == 0;
                const ConsoleSource am = useAmbient ? RandomSource(rnd) : ConsoleSource{};
                g_now = TimeValue(rnd);
                SendSource(h, 1, am);
                cpp.Attach();
                if (useAmbient) {
                    okay::ConsoleSourceScope scope(am);
                    okay::Log::sink(level, m);
                } else {
                    okay::Log::sink(level, m);
                }
                cpp.Detach();
                okay_debug_console_add_log(h, (int)level, CBytes(m), m.size(), g_now);
                ++added;
            } else if (op == 24) {
                const bool on = rnd.Below(2) == 0;
                cpp.SetParseCategoryPrefix(on);
                okay_debug_console_parse_prefix(h, on);
            } else if (op == 25) {
                cpp.NextFrame();
                okay_debug_console_next_frame(h);
            } else if (op == 26) {
                const uint64_t f = rnd.Below(1000);
                cpp.SetFrame(f);
                okay_debug_console_set_frame(h, f);
            } else if (op == 27) {
                const bool on = rnd.Below(3) == 0;
                cpp.SetPaused(on);
                okay_debug_console_paused(h, on);
            } else if (op == 28) {
                const bool on = rnd.Below(2) == 0;
                cpp.SetPauseOnError(on);
                okay_debug_console_pause_on_error(h, on);
            } else if (op == 29) {
                ++compared;
                if (!SameIntShown(cpp.ConsumePauseRequest(), okay_debug_console_consume_pause(h), "consume", session)) ++bad;
            } else if (op == 30) {
                if (rnd.Below(4) == 0) {
                    cpp.Clear();
                    okay_debug_console_clear(h);
                }
            } else if (op == 31) {
                const size_t n = rnd.Below(5) == 0 ? 0 : rnd.Below(50);
                cpp.SetCapacity(n);
                okay_debug_console_capacity(h, n);
            } else if (op == 32) {
                const okay::ConsoleFilter f = RandomFilter(rnd);
                cpp.SetFilter(f);
                okay_debug_console_filter(h, f.levelMask, CBytes(f.category), f.category.size(), CBytes(f.text), f.text.size(),
                                          f.caseSensitive);
            } else if (op == 33) {
                const bool on = rnd.Below(3) != 0;
                cpp.SetCollapse(on);
                okay_debug_console_collapse(h, on);
            } else {   // a check
                ++checks;
                const uint32_t c = rnd.Below(9);
                std::string a, b;
                if (c == 0) {
                    const auto rows = cpp.Rows();
                    for (const auto& row : rows) collapsedRows += row.repeat > 1;
                    a = RowsText(rows);
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_rows(h, o, n); });
                } else if (c == 1) {
                    const okay::ConsoleFilter f = RandomFilter(rnd);
                    const bool collapse = rnd.Below(2) == 0;
                    a = RowsText(cpp.Rows(f, collapse));
                    b = CBufferText([&](uint8_t* o, uint64_t n) {
                        return okay_debug_console_rows_with(h, f.levelMask, CBytes(f.category), f.category.size(), CBytes(f.text),
                                                            f.text.size(), f.caseSensitive, collapse, o, n);
                    });
                } else if (c == 2) {
                    for (const auto& e : cpp.Entries()) { EntryText(a, e); a += '\x1e'; }
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_entries(h, o, n); });
                } else if (c == 3) {
                    const std::string q = QueryText(rnd);
                    const size_t start = rnd.Below(30);
                    const bool fwd = rnd.Below(2) == 0;
                    const bool cs = rnd.Below(2) == 0;
                    const long long x = cpp.Find(q, start, fwd, cs);
                    finds += x >= 0;
                    a = std::to_string(x);
                    b = std::to_string(okay_debug_console_find(h, CBytes(q), q.size(), start, fwd, cs));
                } else if (c == 4) {
                    const std::string q = QueryText(rnd);
                    const bool cs = rnd.Below(2) == 0;
                    for (size_t i : cpp.FindAll(q, cs)) a += std::to_string(i) + " ";
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_find_all(h, CBytes(q), q.size(), cs, o, n); });
                } else if (c == 5) {
                    const bool vis = rnd.Below(2) == 0;
                    a = cpp.CopyAll(vis);
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_copy_all(h, vis, o, n); });
                } else if (c == 6) {
                    const okay::ConsoleCounts k = cpp.Counts();
                    a = std::to_string(k.trace) + " " + std::to_string(k.info) + " " + std::to_string(k.warning) + " " +
                        std::to_string(k.error);
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_counts(h, o, n); });
                } else {
                    a = std::to_string(cpp.Size()) + " " + std::to_string(cpp.TotalReceived()) + " " +
                        std::to_string(cpp.DroppedWhilePaused()) + " " + std::to_string(cpp.Frame()) + " " +
                        std::to_string(cpp.PauseRequested());
                    b = std::to_string(okay_debug_console_size(h)) + " " + std::to_string(okay_debug_console_total(h)) + " " +
                        std::to_string(okay_debug_console_dropped(h)) + " " + std::to_string(okay_debug_console_frame(h)) + " " +
                        std::to_string(okay_debug_console_pause_requested(h));
                }
                ++compared;
                if (!SameTextShown(a, b, "check", (int)c)) ++bad;
            }
        }
        // the end of a session: everything once more
        std::string a = RowsText(cpp.Rows()) + cpp.CopyAll(false);
        std::string b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_rows(h, o, n); }) +
                        CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_console_copy_all(h, false, o, n); });
        ++compared;
        if (!SameTextShown(a, b, "session end", session)) ++bad;
        okay_debug_console_free(h);
    }
    ReportCount("console sessions", compared, bad);
    std::printf("entries added: %lld, checks: %lld, collapsed rows seen: %lld, finds that matched: %lld\n", added, checks,
                collapsedRows, finds);

    if (TimingWanted()) {
        std::vector<std::string> ms;
        InputRandom tr(7);
        for (int i = 0; i < 4000; ++i) ms.push_back(MessageText(tr));
        const double c = BestSeconds([&] {
            okay::ConsoleModel m(2000);
            m.SetClock([] { return 1.0; });
            for (const std::string& s : ms) m.Add(Level::Info, s, "");
            if (m.Rows().size() == 99999) std::printf("x");
        });
        const double o = BestSeconds([&] {
            const uint64_t h = okay_debug_console_new(2000);
            for (const std::string& s : ms) okay_debug_console_add(h, 1, CBytes(s), s.size(), nullptr, 0, false, 1.0);
            uint8_t one[1];
            okay_debug_console_rows(h, one, 0);
            okay_debug_console_free(h);
        });
        TimingLine("console add", c, o, (double)ms.size(), "line");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
