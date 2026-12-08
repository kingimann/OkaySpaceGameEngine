// The MCP server (engine/src/Automation/Mcp.cpp: okay::automation::McpServer) against the OkayScript port
// (okayscript/engine/debug/mcp.okay through mcp_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Each side gets its own copy of one host: a command table (the same commands: answers that echo their call, failures,
// images, long commands that go on as jobs and report progress), a job table and, in some sessions, an approval gate
// (asking for changes, offering only some commands, for one session tag). The C++ server uses its copy directly; the
// port reaches its copy through the hook (mcp_c.okay's header). Random sessions of JSON-RPC text: initialize with every
// version, ping, tools/list, tools/call (unknown tools, wrong arguments, progress tokens, held for the person, in
// batches), resources, prompts with their arguments, notifications (the session tag, cancelled requests), responses,
// batches, broken JSON and every malformed message; after each, both answers, and now and then Pump's messages and the
// person's decision on a held call. Then the stdio transport over whole texts (ServeStdio against ServeText), the tool
// names and the command reference. Every answer: the same text. The scene-bound rest of Automation.cpp and the
// network half of Agent.cpp are left out by the linker (debug_mcp_compare.cxxflags). Our own code.
#include "c_abi.hpp"

#include "okay/Automation/Mcp.hpp"
#include "../../../engine/src/Automation/Automation.cpp"
#include "../../../engine/src/Automation/Chat.cpp"
#include "../../../engine/src/Automation/Agent.cpp"
#include "../../../engine/src/Automation/Mcp.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

typedef const uint8_t* (OKAY_C* HookFn)(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len);

extern "C" {
OKAY_C uint64_t okay_debug_mcp_new(const uint8_t* a, uint64_t na, const uint8_t* b, uint64_t nb, const uint8_t* c, uint64_t nc);
OKAY_C void okay_debug_mcp_free(uint64_t h);
OKAY_C bool okay_debug_mcp_add(uint64_t h, const uint8_t* c, uint64_t nc);
OKAY_C bool okay_debug_mcp_alias(uint64_t h, const uint8_t* a, uint64_t na, const uint8_t* t, uint64_t nt);
OKAY_C void okay_debug_mcp_handle(uint64_t h, HookFn fn, uint64_t user, const uint8_t* m, uint64_t nm);
OKAY_C void okay_debug_mcp_pump(uint64_t h, HookFn fn, uint64_t user, double budget);
OKAY_C void okay_debug_mcp_serve(uint64_t h, HookFn fn, uint64_t user, const uint8_t* m, uint64_t nm);
OKAY_C uint64_t okay_debug_mcp_take(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_mcp_state(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_mcp_tool_name(const uint8_t* c, uint64_t nc, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_mcp_reference(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay;
using namespace okay::automation;

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}

class TestHost : public Host {
public:
    Scene* scene() override { return reinterpret_cast<Scene*>(this); }   // never read here
    bool hasEditor() const override { return true; }
};

// A long command: `steps` slices, each reporting progress (and a note now and then); stops when cancelled.
class StepJob : public Job {
public:
    explicit StepJob(int steps, bool quiet) : m_steps(steps), m_quiet(quiet) {}
    bool Step(Host&, JobInfo& info) override {
        if (info.cancelRequested) { info.result = Result::Fail(code::Cancelled, "Stopped."); return true; }
        ++m_done;
        if (!m_quiet) {
            if (m_done % 3 == 0) info.Note("note " + std::to_string(m_done));
            else info.Report(m_done == 2 ? 1.0 : m_done * 1.0, m_steps * 1.0, m_done % 2 ? "working" : "");
        }
        if (m_done < m_steps) return false;
        info.result = Result::Ok(json::Value::Obj().Set("steps", json::Value::Num(m_steps)));
        return true;
    }

private:
    int m_steps, m_done = 0;
    bool m_quiet;
};

Result Handle(Call& c) {
    const std::string& n = c.command();
    if (n == "object.delete") return Result::Fail(code::Failed, "It broke: " + c.Str("name", "?"));
    if (n == "build.run" || n == "play.step") {
        const int steps = (int)c.Int("count", 2);
        return c.StartJob(std::make_unique<StepJob>(steps < 1 ? 1 : steps > 6 ? 6 : steps, n == "play.step"),
                          json::Value::Obj().Set("what", json::Value::Str(n)));
    }
    Result r = Result::Ok(json::Value::Obj().Set("command", json::Value::Str(n)).Set("params", c.params()).Set("n", json::Value::Num(1.5)));
    if (n == "view.shot") {
        Attachment a;
        a.mimeType = "image/png";
        a.base64 = "iVBORw0KGgo=";
        r.attachments.push_back(a);
        if (c.Has("name")) r.attachments.push_back(a);
    }
    return r;
}

const char* kNames[] = {"scene.hierarchy", "scene.validate", "asset.list", "log.read", "object.create", "object.delete", "build.run",
                        "play.step", "script.run", "view.shot", "x.tool", "op.thing"};

Command MakeCmd(InputRandom& r, const char* name) {
    Command c;
    c.name = name;
    c.summary = Pick(r, {"Make an object.", "Look at \"it\".", "", "Run.\nTwo lines."});
    c.result = Pick(r, {"{id, name}", ""});
    c.flags = (unsigned)r.Below(64) & ~(unsigned)flag::NeedsPlay;
    if (r.Below(3) == 0) c.flags |= flag::Mutates;
    c.handler = Handle;
    const uint32_t n = r.Below(4);
    const char* pn[] = {"name", "count", "mode", "position"};
    for (uint32_t i = 0; i < n; ++i) {
        Param p;
        p.name = pn[i];
        p.type = i == 0 ? ParamType::String : i == 1 ? ParamType::Integer : i == 2 ? ParamType::String : ParamType::Vec3;
        if (r.Below(2) == 0) p.description = Pick(r, {"What to make.", "How many \"steps\""});
        p.required = r.Below(5) == 0;
        if (i == 2 && r.Below(2) == 0) p.options = {"fast", "slow"};
        if (r.Below(4) == 0) p.defaultValue = json::Value::Num(2);
        c.params.push_back(p);
    }
    return c;
}

struct Side {
    Registry reg;
    TestHost host;
    ApprovalGate gate;
    bool hasGate = false;
    std::string text;   // the hook's answer
};

std::string AnswerText(const Result& r) {
    std::string s = std::string(r.ok ? "1" : "0") + "\x1f" + r.job + "\x1f" + json::Write(r.ToJson()) + "\x1f";
    for (const Attachment& a : r.attachments) s += a.base64 + "\x1c" + a.mimeType + "\x1d";
    return s;
}
std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> v;
    std::size_t a = 0;
    for (;;) {
        const std::size_t b = s.find(sep, a);
        v.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return v;
}
double FromBits(const std::string& hex) {
    const uint64_t u = std::stoull(hex, nullptr, 16);
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

const uint8_t* OKAY_C PortHook(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len) {
    Side& s = *reinterpret_cast<Side*>(user);
    const std::vector<std::string> f = Split(std::string(reinterpret_cast<const char*>(in), n), '\x1f');
    s.text.clear();
    switch (kind) {
    case 1: s.text = s.hasGate ? "1" : "0"; break;
    case 2: case 3: {
        const Command* c = s.reg.Find(f[0]);
        const bool b = c && (kind == 2 ? s.gate.Offers(*c, f[1]) : s.gate.Needs(*c, f[1]));
        s.text = b ? "1" : "0";
        break;
    }
    case 4: {
        json::Value args;
        json::Parse(f[1], args);
        s.text = s.host.jobs().Start(f[0], std::make_unique<ApprovalJob>(s.reg, s.gate, f[0], args));
        break;
    }
    case 5: {
        json::Value args;
        json::Parse(f[1], args);
        RunOptions ro;
        ro.background = f[2] == "1";
        s.text = AnswerText(s.reg.Run(s.host, f[0], args, ro));
        break;
    }
    case 6: {
        const JobInfo* j = s.host.jobs().Find(f[0]);
        if (!j) { s.text = "0"; break; }
        s.text = std::string("1\x1f") + (j->state == JobInfo::State::Running ? "1" : "0") + "\x1f" + std::to_string(j->changes) + "\x1f" +
                 HexBits(j->progress) + "\x1f" + HexBits(j->total) + "\x1f" + j->message + "\x1f" + AnswerText(j->result);
        break;
    }
    case 7: s.text = s.host.jobs().Running() > 0 ? "1" : "0"; break;
    case 8: s.host.jobs().Pump(s.host, FromBits(f[0])); break;
    case 9: s.host.jobs().Cancel(f[0]); break;
    default: break;
    }
    *len = s.text.size();
    return reinterpret_cast<const uint8_t*>(s.text.data());
}

json::Value RandomId(InputRandom& r, int& next) {
    switch (r.Below(6)) {
    case 0: return json::Value::Str("a" + std::to_string(next++));
    case 1: return json::Value();
    case 2: return json::Value::Num(next++ + 0.5);
    default: return json::Value::Num(next++);
    }
}
json::Value RandomArgs(InputRandom& r) {
    if (r.Below(6) == 0) return Pick(r, {"a", "b"}) == "a" ? json::Value::Str("x") : json::Value::Arr();
    json::Value o = json::Value::Obj();
    if (r.Below(2) == 0) o.Set("name", r.Below(6) == 0 ? json::Value::Num(3) : json::Value::Str(Pick(r, {"Box", "\xc3\xa9t\xc3\xa9", "a\"b"})));
    if (r.Below(2) == 0) o.Set("count", json::Value::Num(RandInt(r, 0, 7)));
    if (r.Below(4) == 0) o.Set("mode", json::Value::Str(Pick(r, {"fast", "slow", "odd"})));
    if (r.Below(5) == 0) o.Set("position", json::Value::Obj().Set("x", json::Value::Num(1)).Set("y", json::Value::Num(2)).Set("z", json::Value::Num(3)));
    if (r.Below(8) == 0) o.Set("extra", json::Value::Boolean(true));
    return o;
}

// One message: a request or notification object (or something malformed) as JSON text.
json::Value RandomObject(InputRandom& r, int& next, std::vector<json::Value>& ids, bool allowTokens, const std::vector<std::string>& tools) {
    json::Value m = json::Value::Obj();
    const uint32_t k = r.Below(22);
    std::string method;
    json::Value params = json::Value::Obj();
    bool notification = false;
    switch (k) {
    case 0: case 1: {
        method = "initialize";
        if (r.Below(5) != 0) params.Set("protocolVersion", json::Value::Str(Pick(r, {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05", "1999-01-01", ""})));
        else if (r.Below(2) == 0) params.Set("protocolVersion", json::Value::Num(5));
        break;
    }
    case 2: method = "ping"; break;
    case 3: case 4: method = "tools/list"; break;
    case 5: case 6: case 7: case 8: {
        method = "tools/call";
        const uint32_t w = r.Below(10);
        if (w == 0) {
        } else if (w == 1) {
            params.Set("name", json::Value::Num(4));
        } else {
            std::string tool = !tools.empty() && r.Below(3) != 0 ? tools[r.Below((uint32_t)tools.size())] : Pick(r, {"scene_hierarchy", "object_create", "object_delete", "build_run", "play_step", "script_run", "view_shot",
                                         "x_tool", "op_thing", "asset_list", "nothing_here", "scene.hierarchy"});
            params.Set("name", json::Value::Str(tool));
        }
        if (r.Below(4) != 0) params.Set("arguments", RandomArgs(r));
        if (allowTokens && r.Below(2) == 0) {
            json::Value meta = json::Value::Obj();
            const uint32_t t = r.Below(4);
            meta.Set("progressToken", t == 0 ? json::Value::Str("tok") : t == 1 ? json::Value::Num(next) : t == 2 ? json::Value::Boolean(true) : json::Value());
            params.Set("_meta", meta);
        }
        break;
    }
    case 9: method = "resources/list"; break;
    case 10: case 11: {
        method = "resources/read";
        if (r.Below(6) != 0)
            params.Set("uri", json::Value::Str(Pick(r, {"okay://scene/hierarchy", "okay://scene/problems", "okay://project/files", "okay://console/log",
                                                         "okay://commands", "okay://nothing"})));
        break;
    }
    case 12: method = "resources/templates/list"; break;
    case 13: method = "prompts/list"; break;
    case 14: case 15: {
        method = "prompts/get";
        if (r.Below(6) != 0) params.Set("name", json::Value::Str(Pick(r, {"build_level", "fix_validation", "playtest", "tidy_hierarchy", "other"})));
        if (r.Below(4) != 0) {
            json::Value a = json::Value::Obj();
            if (r.Below(2) == 0) a.Set("description", json::Value::Str(Pick(r, {"A castle {style} {description}", "", "four pillars"})));
            if (r.Below(2) == 0) a.Set("style", json::Value::Str(Pick(r, {"cartoon", "", "{goal}"})));
            if (r.Below(2) == 0) a.Set("goal", r.Below(4) == 0 ? json::Value::Num(1) : json::Value::Str(Pick(r, {"reach the door", ""})));
            params.Set("arguments", r.Below(8) == 0 ? json::Value::Str("x") : a);
        }
        break;
    }
    case 16: {
        method = "notifications/okay/session";
        notification = true;
        params.Set("tag", r.Below(5) == 0 ? json::Value::Num(1) : json::Value::Str(Pick(r, {"tag1", "tag2", ""})));
        break;
    }
    case 17: {
        method = "notifications/cancelled";
        notification = true;
        if (!ids.empty() && r.Below(5) != 0) params.Set("requestId", ids[r.Below((uint32_t)ids.size())]);
        else if (r.Below(2) == 0) params.Set("requestId", json::Value::Num(999));
        break;
    }
    case 18: method = "notifications/initialized"; notification = true; break;
    case 19: method = Pick(r, {"tools/other", "", "Ping"}); break;
    case 20: {   // a response from the client
        m.Set("jsonrpc", json::Value::Str("2.0"));
        m.Set("id", json::Value::Num(next++));
        m.Set(r.Below(2) ? "result" : "error", json::Value::Obj());
        return m;
    }
    default: {   // malformed in some way
        const uint32_t b = r.Below(6);
        if (b == 0) { m.Set("id", json::Value::Num(1)); m.Set("method", json::Value::Str("ping")); return m; }   // no jsonrpc
        if (b == 1) { m.Set("jsonrpc", json::Value::Str("1.0")); m.Set("id", json::Value::Num(1)); m.Set("method", json::Value::Str("ping")); return m; }
        if (b == 2) { m.Set("jsonrpc", json::Value::Str("2.0")); m.Set("id", json::Value::Arr()); m.Set("method", json::Value::Str("ping")); return m; }
        if (b == 3) { m.Set("jsonrpc", json::Value::Str("2.0")); m.Set("id", json::Value::Num(2)); m.Set("method", json::Value::Num(3)); return m; }
        if (b == 4) { m.Set("jsonrpc", json::Value::Str("2.0")); m.Set("id", json::Value::Num(2)); m.Set("method", json::Value::Str("ping")); m.Set("params", json::Value::Str("p")); return m; }
        m.Set("jsonrpc", json::Value::Str("2.0"));
        m.Set("id", json::Value::Num(3));
        return m;   // no method
    }
    }
    m.Set("jsonrpc", json::Value::Str("2.0"));
    if (!notification) {
        json::Value id = RandomId(r, next);
        ids.push_back(id);
        m.Set("id", id);
    }
    m.Set("method", json::Value::Str(method));
    if (r.Below(10) != 0) m.Set("params", r.Below(15) == 0 ? json::Value::Arr() : params);
    return m;
}

std::string RandomMessage(InputRandom& r, int& next, std::vector<json::Value>& ids, bool allowTokens, const std::vector<std::string>& tools) {
    const uint32_t k = r.Below(30);
    if (k == 0) return Pick(r, {"{", "", "[1,", "nul", "{\"a\":01}", "  "});
    if (k == 1) return Pick(r, {"[]", "5", "\"x\"", "null", "[5, \"a\"]"});
    if (k == 2 || k == 3) {
        json::Value b = json::Value::Arr();
        const uint32_t n = 1 + r.Below(4);
        for (uint32_t i = 0; i < n; ++i) b.Push(RandomObject(r, next, ids, allowTokens, tools));
        return json::Write(b);
    }
    return json::Write(RandomObject(r, next, ids, allowTokens, tools));
}

std::string Lines(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& l : v) s += l + "\n";
    return s;
}
std::string StateText(const McpServer& s) {
    return std::string(s.Initialized() ? "1" : "0") + "\x1f" + s.ProtocolVersion() + "\x1f" + s.SessionTag() + "\x1f" + (s.Busy() ? "1" : "0");
}

void SetUpGate(Side& s, InputRandom& r, bool active, bool askAll, bool scripts, bool offer, const std::string& tag) {
    (void)r;
    s.hasGate = true;
    s.gate.active = active;
    s.gate.askAll = askAll;
    s.gate.scriptsAllowed = scripts;
    s.gate.tag = tag;
    if (offer) s.gate.offer = [](const Command& c) { return c.name.rfind("x.", 0) != 0 && c.name != "view.shot"; };
}

// Two copies of one host (C++ and port) with the same commands; the port's server gets the commands as text.
struct Pair {
    Side cpp, port;
    uint64_t h = 0;
    std::unique_ptr<McpServer> server;
};
void Build(Pair& p, InputRandom& r) {
    McpOptions o;
    if (r.Below(3) == 0) o.serverName = "game-server";
    if (r.Below(2) == 0) o.serverVersion = "1.2.3";
    if (r.Below(4) == 0) o.instructions = "Say \"hi\".";
    p.h = okay_debug_mcp_new(CBytes(o.serverName), o.serverName.size(), CBytes(o.serverVersion), o.serverVersion.size(), CBytes(o.instructions),
                             o.instructions.size());
    const uint32_t count = 3 + r.Below(10);
    for (uint32_t i = 0; i < count; ++i) {
        const Command c = MakeCmd(r, kNames[r.Below(12)]);
        const bool a = p.cpp.reg.Add(c);
        p.port.reg.Add(c);
        const std::string t = AutomationCommandText(c, [](const json::Value& v) { return v.IsNull() ? std::string() : json::Write(v); });
        if (a != okay_debug_mcp_add(p.h, CBytes(t), t.size())) std::printf("add differs: %s\n", c.name.c_str());
    }
    if (r.Below(3) == 0) {
        const bool a = p.cpp.reg.AddAlias("scene.tree", "scene.hierarchy");
        p.port.reg.AddAlias("scene.tree", "scene.hierarchy");
        if (a != okay_debug_mcp_alias(p.h, CBytes(std::string("scene.tree")), 10, CBytes(std::string("scene.hierarchy")), 15)) std::printf("alias differs\n");
    }
    if (r.Below(2) == 0) {
        const bool active = r.Below(4) != 0, askAll = r.Below(3) != 0, scripts = r.Below(2) == 0, offer = r.Below(2) == 0;
        const std::string tag = Pick(r, {"tag1", "tag1", ""});
        SetUpGate(p.cpp, r, active, askAll, scripts, offer, tag);
        SetUpGate(p.port, r, active, askAll, scripts, offer, tag);
    }
    p.server = std::make_unique<McpServer>(p.cpp.reg, p.cpp.host, o);
    if (p.cpp.hasGate) p.server->SetApprovalGate(&p.cpp.gate);
}

std::string PortTake(uint64_t h) {
    return CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_mcp_take(h, o, room); });
}

}  // namespace

int main() {
    InputRandom rnd(0x3c9a11e5);
    int bad = 0, n = 0, calls = 0, held = 0, deferred = 0, notes = 0, errors = 0;
    for (int session = 0; session < 1200; ++session) {
        Pair p;
        Build(p, rnd);
        const uint64_t user = reinterpret_cast<uint64_t>(&p.port);
        int next = 1;
        std::vector<json::Value> ids;
        std::vector<std::string> tools;
        for (const Command* c : p.cpp.reg.List()) tools.push_back(McpServer::ToolName(c->name));
        const uint32_t steps = 5 + rnd.Below(30);
        for (uint32_t s = 0; s < steps; ++s) {
            std::string msg = RandomMessage(rnd, next, ids, true, tools);
            if (s == 0 && p.cpp.hasGate && rnd.Below(3) != 0) msg = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/okay/session\",\"params\":{\"tag\":\"tag1\"}}";
            if (msg.find("tools/call") != std::string::npos) ++calls;
            const std::string want = p.server->Handle(msg);
            if (want.find("\"error\":{\"code\":-") != std::string::npos) ++errors;
            okay_debug_mcp_handle(p.h, PortHook, user, CBytes(msg), msg.size());
            ++n;
            if (!SameTextShown(want, PortTake(p.h), "handle", session)) {
                ++bad;
                std::printf("  message: %s\n", ShownBytes(msg).c_str());
            }
            if (rnd.Below(2) == 0 || p.server->Busy()) {
                const std::string pw = Lines(p.server->Pump(0.0));
                if (pw.find("notifications/progress") != std::string::npos) ++notes;
                if (pw.find("\"result\"") != std::string::npos) ++deferred;
                okay_debug_mcp_pump(p.h, PortHook, user, 0.0);
                ++n;
                if (!SameTextShown(pw, PortTake(p.h), "pump", session)) ++bad;
            }
            if (p.cpp.hasGate && p.cpp.gate.Waiting() && rnd.Below(2) == 0) {
                const int id = p.cpp.gate.Waiting()->id;
                const bool allow = rnd.Below(3) != 0;
                p.cpp.gate.Decide(id, allow);
                p.port.gate.Decide(id, allow);
                ++held;
            }
            if (rnd.Below(4) == 0) {
                ++n;
                if (!SameTextShown(StateText(*p.server), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_mcp_state(p.h, o, room); }),
                                   "state", session)) ++bad;
            }
        }
        // the end: every held call decided, every job run out
        for (int k = 0; k < 100 && p.server->Busy(); ++k) {
            if (p.cpp.hasGate && p.cpp.gate.Waiting()) {
                const int id = p.cpp.gate.Waiting()->id;
                p.cpp.gate.Decide(id, true);
                p.port.gate.Decide(id, true);
            }
            const std::string pw = Lines(p.server->Pump(0.0));
            okay_debug_mcp_pump(p.h, PortHook, user, 0.0);
            ++n;
            if (!SameTextShown(pw, PortTake(p.h), "pump end", session)) ++bad;
        }
        ++n;
        if (!SameTextShown(StateText(*p.server), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_mcp_state(p.h, o, room); }),
                           "state end", session)) ++bad;
        okay_debug_mcp_free(p.h);
    }
    ReportCount("sessions", n, bad);
    std::printf("tools/call messages: %d, deferred answers: %d, progress notifications: %d, decisions: %d, error answers: %d\n", calls, deferred,
                notes, held, errors);

    // ---- the stdio transport over whole texts, the tool names, the command reference
    bad = 0;
    n = 0;
    for (int i = 0; i < 400; ++i) {
        Pair p;
        Build(p, rnd);
        int next = 1;
        std::vector<json::Value> ids;
        std::string input;
        const uint32_t lines = rnd.Below(12);
        for (uint32_t k = 0; k < lines; ++k) {
            input += RandomMessage(rnd, next, ids, false, std::vector<std::string>());
            if (rnd.Below(5) == 0) input += "\r";
            if (rnd.Below(6) == 0) input += "\n \t";
            if (k + 1 < lines || rnd.Below(2) == 0) input += "\n";
        }
        if (p.cpp.hasGate) {   // a held call would wait for ever on a stream
            p.cpp.gate.active = false;
            p.port.gate.active = false;
        }
        std::istringstream in(input);
        std::ostringstream out;
        ServeStdio(*p.server, in, out);
        okay_debug_mcp_serve(p.h, PortHook, reinterpret_cast<uint64_t>(&p.port), CBytes(input), input.size());
        ++n;
        if (!SameTextShown(out.str(), PortTake(p.h), "serve", i)) ++bad;
        std::string ref;
        {
            std::istringstream rin("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"resources/read\",\"params\":{\"uri\":\"okay://commands\"}}\n");
            std::ostringstream rout;
            ServeStdio(*p.server, rin, rout);
            json::Value v;
            json::Parse(rout.str(), v);
            if (const json::Value* res = v.Get("result")) ref = res->Get("contents")->array[0].Get("text")->string;
        }
        ++n;
        if (!SameTextShown(ref, CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_mcp_reference(p.h, o, room); }), "reference", i)) ++bad;
        okay_debug_mcp_free(p.h);
    }
    for (const std::string c : {"scene.create_object", "a.b.c", "", "..", "x_y", "\xc3\xa9.a"}) {
        ++n;
        if (!SameTextShown(McpServer::ToolName(c), CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_mcp_tool_name(CBytes(c), c.size(), o, room);
            }), "tool name", 0)) ++bad;
    }
    ReportCount("transport", n, bad);

    if (TimingWanted()) {
        Pair p;
        InputRandom tr(7);
        Build(p, tr);
        const uint64_t user = reinterpret_cast<uint64_t>(&p.port);
        const std::string list = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}";
        const std::string call = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"nothing_here\"}}";
        const double cs = BestSeconds([&] { for (int k = 0; k < 200; ++k) { (void)p.server->Handle(list); (void)p.server->Handle(call); } });
        const double os = BestSeconds([&] {
            for (int k = 0; k < 200; ++k) {
                okay_debug_mcp_handle(p.h, PortHook, user, CBytes(list), list.size());
                okay_debug_mcp_handle(p.h, PortHook, user, CBytes(call), call.size());
            }
        });
        TimingLine("tools/list and a call", cs, os, 400, "message");
        okay_debug_mcp_free(p.h);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
