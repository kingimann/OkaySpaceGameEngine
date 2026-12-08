// The project's list of problems (engine/src/Debug/Diagnostics.cpp: okay::Diagnostics, DiagSource, the node requirement
// table) against the OkayScript port (okayscript/engine/debug/diagnostics.okay through diagnostics_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Sources from small pools (so rows dedupe and clears match: guids, object
// paths, assets, scripts with lines, graphs with nodes, mixed), their Key, Empty and console source; random sessions of
// Report, ReplaceOwner (with repeated rows), ClearOwner, ClearSource, ClearAll and logging on and off, every step's log
// lines compared (the C++'s caught by a Log sink, with the ConsoleSourceScope's source), and random checks of the rows,
// the counts and ForObject. The node requirements: add, replace, remove a node, clear, and each node's sorted list.
// Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Debug/Diagnostics.hpp"
#include "../../../engine/src/Debug/Diagnostics.cpp"
#include "../../../engine/src/Debug/ConsoleModel.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_diag_new();
OKAY_C void okay_debug_diag_free(uint64_t h);
OKAY_C void okay_debug_diag_logging(uint64_t h, bool on);
OKAY_C void okay_debug_diag_source(uint64_t h, const uint8_t* g, uint64_t ng, const uint8_t* p, uint64_t np, const uint8_t* c,
                                   uint64_t nc, const uint8_t* f, uint64_t nf, const uint8_t* a, uint64_t na, const uint8_t* s,
                                   uint64_t ns, int32_t line, int32_t column, const uint8_t* gr, uint64_t ngr, const uint8_t* n,
                                   uint64_t nn);
OKAY_C void okay_debug_diag_report(uint64_t h, int32_t sev, const uint8_t* c, uint64_t nc, const uint8_t* m, uint64_t nm,
                                   const uint8_t* hi, uint64_t nh, const uint8_t* o, uint64_t no, int32_t fix, const uint8_t* fa,
                                   uint64_t nfa);
OKAY_C void okay_debug_diag_stage(uint64_t h, int32_t sev, const uint8_t* c, uint64_t nc, const uint8_t* m, uint64_t nm,
                                  const uint8_t* hi, uint64_t nh, int32_t fix, const uint8_t* fa, uint64_t nfa);
OKAY_C void okay_debug_diag_replace(uint64_t h, const uint8_t* o, uint64_t no);
OKAY_C void okay_debug_diag_clear_owner(uint64_t h, const uint8_t* o, uint64_t no);
OKAY_C void okay_debug_diag_clear_source(uint64_t h);
OKAY_C void okay_debug_diag_clear_all(uint64_t h);
OKAY_C uint64_t okay_debug_diag_items(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_debug_diag_count(uint64_t h, int32_t sev);
OKAY_C uint64_t okay_debug_diag_size(uint64_t h);
OKAY_C uint64_t okay_debug_diag_for_object(uint64_t h, const uint8_t* g, uint64_t ng, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_diag_log(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_diag_source_key(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_diag_source_empty(uint64_t h);
OKAY_C uint64_t okay_debug_diag_source_console(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_debug_diag_require(uint64_t h, const uint8_t* n, uint64_t nn, const uint8_t* c, uint64_t nc, const uint8_t* hi,
                                    uint64_t nh);
OKAY_C void okay_debug_diag_require_clear(uint64_t h);
OKAY_C uint64_t okay_debug_diag_required(uint64_t h, const uint8_t* n, uint64_t nn, uint8_t* out, uint64_t room);
}

namespace {

void Sep(std::string& s) { s += '\x1f'; }
void ConsoleText(std::string& s, const okay::ConsoleSource& src) {
    s += std::to_string((int)src.kind); Sep(s);
    s += src.path; Sep(s);
    s += src.guid; Sep(s);
    s += src.component; Sep(s);
    s += src.nodeId; Sep(s);
    s += std::to_string(src.line); Sep(s);
    s += std::to_string(src.column); Sep(s);
    s += src.Valid() ? "valid" : "-";
}
void SourceText(std::string& s, const okay::DiagSource& d) {
    s += d.objectGuid; Sep(s);
    s += d.objectPath; Sep(s);
    s += d.component; Sep(s);
    s += d.field; Sep(s);
    s += d.assetPath; Sep(s);
    s += d.scriptPath; Sep(s);
    s += std::to_string(d.scriptLine); Sep(s);
    s += std::to_string(d.scriptColumn); Sep(s);
    s += d.graphPath; Sep(s);
    s += d.nodeId;
}
std::string RowsText(const std::vector<okay::Diagnostic>& rows) {
    std::string s;
    for (const okay::Diagnostic& d : rows) {
        s += std::to_string(d.id); Sep(s);
        s += std::to_string((int)d.severity); Sep(s);
        s += d.code; Sep(s);
        s += d.message; Sep(s);
        s += d.hint; Sep(s);
        SourceText(s, d.source); Sep(s);
        s += d.owner; Sep(s);
        s += std::to_string((int)d.fix.kind); Sep(s);
        s += d.fix.arg;
        s += '\x1e';
    }
    return s;
}

std::string g_log;   // the C++'s log lines, as the port writes its own
void Sink(okay::Log::Level level, const std::string& msg) {
    g_log += std::to_string((int)level);
    Sep(g_log);
    g_log += msg;
    Sep(g_log);
    ConsoleText(g_log, okay::ActiveConsoleSource());
    g_log += '\x1e';
}

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}
okay::DiagSource RandomSource(InputRandom& r) {
    okay::DiagSource s;
    const uint32_t k = r.Below(8);
    if (k == 0) return s;
    if (r.Below(2) == 0) s.objectGuid = Pick(r, {"g1", "g2", "g3"});
    if (r.Below(2) == 0) s.objectPath = Pick(r, {"World/Player", "World/Door", "A"});
    if (r.Below(3) == 0) s.component = Pick(r, {"Rigidbody3D", "Camera"});
    if (r.Below(4) == 0) s.field = Pick(r, {"target", "clip"});
    if (k == 2 || r.Below(5) == 0) s.assetPath = Pick(r, {"Assets/a.png", "Assets/b.okayscene"});
    if (k == 3 || r.Below(5) == 0) {
        s.scriptPath = Pick(r, {"scripts/p.okayscript", "scripts/q.lua"});
        s.scriptLine = (int)r.Below(4) * 7;
        s.scriptColumn = (int)r.Below(3);
    }
    if (k == 4 || r.Below(6) == 0) s.graphPath = Pick(r, {"graphs/g.okayvs", "graphs/h.okayvs"});
    if (k == 5 || r.Below(5) == 0) s.nodeId = Pick(r, {"n1", "n2", "n3"});
    if (r.Below(12) == 0) s.scriptLine = (int)r.Below(3);
    return s;
}
void SendSource(uint64_t h, const okay::DiagSource& s) {
    okay_debug_diag_source(h, CBytes(s.objectGuid), s.objectGuid.size(), CBytes(s.objectPath), s.objectPath.size(),
                           CBytes(s.component), s.component.size(), CBytes(s.field), s.field.size(), CBytes(s.assetPath),
                           s.assetPath.size(), CBytes(s.scriptPath), s.scriptPath.size(), s.scriptLine, s.scriptColumn,
                           CBytes(s.graphPath), s.graphPath.size(), CBytes(s.nodeId), s.nodeId.size());
}
okay::Diagnostic RandomRow(InputRandom& r) {
    okay::Diagnostic d;
    d.severity = (okay::DiagSeverity)r.Below(3);
    d.code = Pick(r, {"asset.missing", "scene.no_camera", "", "graph.wire"});
    d.message = Pick(r, {"Missing file", "No camera", "Bad wire", "Missing file", "x\ty"});
    d.hint = Pick(r, {"", "Add one", "Fix it"});
    d.source = RandomSource(r);
    d.fix.kind = (okay::DiagFixKind)r.Below(6);
    d.fix.arg = Pick(r, {"", "*", "BoxCollider3D"});
    return d;
}
std::string OwnerText(InputRandom& r) { return Pick(r, {"project", "graph.editor", "", "scene"}); }

}  // namespace

int main() {
    okay::Log::console = false;
    okay::Log::sink = Sink;
    InputRandom rnd(0xd1a6005e5ULL);
    int compared = 0, bad = 0;
    auto Check = [&](const std::string& a, const std::string& b, const char* what, int i) {
        ++compared;
        if (!SameTextShown(a, b, what, i)) ++bad;
    };

    // ---- sources on their own
    {
        const uint64_t h = okay_debug_diag_new();
        for (int i = 0; i < 30000; ++i) {
            const okay::DiagSource s = RandomSource(rnd);
            SendSource(h, s);
            std::string a = s.Key() + "|" + std::to_string(s.Empty()) + "|";
            ConsoleText(a, s.ToConsole());
            const std::string b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_source_key(h, o, n); }) + "|" +
                                  std::to_string(okay_debug_diag_source_empty(h)) + "|" +
                                  CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_source_console(h, o, n); });
            Check(a, b, "source", i);
        }
        okay_debug_diag_free(h);
    }
    ReportCount("sources", compared, bad);

    // ---- sessions
    compared = bad = 0;
    long long reports = 0, logged = 0, replaced = 0;
    for (int session = 0; session < 1500; ++session) {
        okay::Diagnostics cpp;
        const uint64_t h = okay_debug_diag_new();
        g_log.clear();
        const int steps = 10 + (int)rnd.Below(60);
        for (int step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(30);
            if (op < 12) {
                okay::Diagnostic d = RandomRow(rnd);
                d.owner = OwnerText(rnd);
                SendSource(h, d.source);
                okay_debug_diag_report(h, (int)d.severity, CBytes(d.code), d.code.size(), CBytes(d.message), d.message.size(),
                                       CBytes(d.hint), d.hint.size(), CBytes(d.owner), d.owner.size(), (int)d.fix.kind,
                                       CBytes(d.fix.arg), d.fix.arg.size());
                cpp.Report(d);
                ++reports;
            } else if (op < 18) {
                const std::string owner = OwnerText(rnd);
                std::vector<okay::Diagnostic> items;
                const uint32_t n = rnd.Below(6);
                for (uint32_t i = 0; i < n; ++i) {
                    okay::Diagnostic d = (i > 0 && rnd.Below(5) == 0) ? items.back() : RandomRow(rnd);
                    if (rnd.Below(4) == 0) d.message = "changed";
                    d.owner = "ignored";
                    SendSource(h, d.source);
                    okay_debug_diag_stage(h, (int)d.severity, CBytes(d.code), d.code.size(), CBytes(d.message), d.message.size(),
                                          CBytes(d.hint), d.hint.size(), (int)d.fix.kind, CBytes(d.fix.arg), d.fix.arg.size());
                    items.push_back(d);
                }
                cpp.ReplaceOwner(owner, items);
                okay_debug_diag_replace(h, CBytes(owner), owner.size());
                replaced += n;
            } else if (op == 18) {
                const std::string owner = OwnerText(rnd);
                cpp.ClearOwner(owner);
                okay_debug_diag_clear_owner(h, CBytes(owner), owner.size());
            } else if (op < 22) {
                const okay::DiagSource s = RandomSource(rnd);
                SendSource(h, s);
                cpp.ClearSource(s);
                okay_debug_diag_clear_source(h);
            } else if (op == 22) {
                if (rnd.Below(4) == 0) {
                    cpp.ClearAll();
                    okay_debug_diag_clear_all(h);
                }
            } else if (op == 23) {
                const bool on = rnd.Below(3) != 0;
                cpp.SetLogging(on);
                okay_debug_diag_logging(h, on);
            } else {
                const uint32_t c = rnd.Below(3);
                std::string a, b;
                if (c == 0) {
                    a = RowsText(cpp.Items());
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_items(h, o, n); });
                } else if (c == 1) {
                    a = std::to_string(cpp.Count(okay::DiagSeverity::Info)) + " " + std::to_string(cpp.Count(okay::DiagSeverity::Warning)) +
                        " " + std::to_string(cpp.Count(okay::DiagSeverity::Error)) + " " + std::to_string(cpp.Size());
                    b = std::to_string(okay_debug_diag_count(h, 0)) + " " + std::to_string(okay_debug_diag_count(h, 1)) + " " +
                        std::to_string(okay_debug_diag_count(h, 2)) + " " + std::to_string(okay_debug_diag_size(h));
                } else {
                    const std::string g = Pick(rnd, {"g1", "g2", "g3", ""});
                    a = RowsText(cpp.ForObject(g));
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_for_object(h, CBytes(g), g.size(), o, n); });
                }
                Check(a, b, "check", (int)c);
            }
            // every step: the log lines written since the last step
            const std::string got = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_log(h, o, n); });
            for (char ch : g_log) logged += ch == '\x1e';
            Check(g_log, got, "log", step);
            g_log.clear();
        }
        Check(RowsText(cpp.Items()), CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_items(h, o, n); }), "end",
              session);
        okay_debug_diag_free(h);
    }
    ReportCount("diagnostics sessions", compared, bad);
    std::printf("reports: %lld, rows staged for ReplaceOwner: %lld, log lines: %lld\n", reports, replaced, logged);

    // ---- node requirements
    compared = bad = 0;
    for (int session = 0; session < 300; ++session) {
        okay::ClearNodeRequirements();
        const uint64_t h = okay_debug_diag_new();
        for (int step = 0; step < 60; ++step) {
            const std::string node = Pick(rnd, {"Jump", "AddForce", "PlaySound", ""});
            const uint32_t k = rnd.Below(10);
            if (k < 6) {
                const std::string comp = Pick(rnd, {"Rigidbody3D", "AudioSource", "", "Animator", "Collider"});
                const std::string hint = Pick(rnd, {"needs a body", "", "add it"});
                okay::AddNodeRequirement(node, comp, hint);
                okay_debug_diag_require(h, CBytes(node), node.size(), CBytes(comp), comp.size(), CBytes(hint), hint.size());
            } else if (k == 6) {
                if (rnd.Below(4) == 0) {
                    okay::ClearNodeRequirements();
                    okay_debug_diag_require_clear(h);
                }
            } else {
                std::string a;
                for (const okay::NodeRequirement& r : okay::NodeRequirementsFor(node)) a += r.component + "\x1f" + r.hint + "\x1e";
                Check(a, CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_diag_required(h, CBytes(node), node.size(), o, n); }),
                      "requirements", step);
            }
        }
        okay_debug_diag_free(h);
    }
    ReportCount("node requirements", compared, bad);

    if (TimingWanted()) {
        InputRandom tr(7);
        std::vector<okay::Diagnostic> rows;
        for (int i = 0; i < 200; ++i) rows.push_back(RandomRow(tr));
        okay::Log::sink = nullptr;
        const double c = BestSeconds([&] {
            okay::Diagnostics d;
            d.SetLogging(false);
            for (const auto& r : rows) d.Report(r);
        });
        const double o = BestSeconds([&] {
            const uint64_t h = okay_debug_diag_new();
            okay_debug_diag_logging(h, false);
            for (const auto& r : rows) {
                SendSource(h, r.source);
                okay_debug_diag_report(h, (int)r.severity, CBytes(r.code), r.code.size(), CBytes(r.message), r.message.size(),
                                       CBytes(r.hint), r.hint.size(), nullptr, 0, (int)r.fix.kind, CBytes(r.fix.arg), r.fix.arg.size());
            }
            okay_debug_diag_free(h);
        });
        TimingLine("report", c, o, 200, "row");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
