// The AI agent (engine/src/Automation/Agent.cpp: okay::automation::Agent) against the OkayScript port
// (okayscript/engine/debug/agent.okay through agent_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Each agent gets its own copy of one fake world: a host with a command table (commands that change things and count
// undo steps, read-only ones, failures, images, a long command that goes on as a job, undo.undo itself), a fake
// transport that answers each request with the next scripted reply (whole JSON answers, streamed answers fed in random
// chunks, answers cut off, broken, refused, API errors, no connection), and for the Claude Code backend a fake `claude`
// process whose stream-json output arrives in random chunks, with an approval gate the test asks as the editor's MCP
// server would. Random sessions: settings of every kind (models, limits, tool modes and groups, effort, streaming,
// temperature, history trimming, pictures kept, world notes of their own or the command table's, a tick with no time
// or no limit for commands), a start, then ticks, approvals (once and "always"), refusals, stops, follow-ups and
// undoing the run, in a random order; after each, everything the agent shows (state, texts, log, steps with their
// results, tokens, cost, history, the next request body, the waiting step, the gate) and at the end every request sent
// and every command line started. Then the pure helpers: Describe, ClaudeCodeArgs, ToolsJson, the effort and tool search
// rules, CutResult, EstimateTokens, TrimOldResults, StripThinking, DropOldImages, ResultText (compact answers: tables, cut lists,
// rounded numbers, repeated long texts), EstimateRequest (the token breakdown: pictures by their PNG size, the API's
// clearing), PlanItems, StepMarker, ContextEditingForModel, the event names, the prices, PlanError, the endpoint, the gate.
// Each check also compares the reply's progress, events, per-request token rows and token report (times left out). The key is a fake
// value. The network half of Agent.cpp and the scene-bound rest of Automation.cpp are left out by the linker
// (debug_agent_compare.cxxflags). Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Automation/Agent.hpp"
#include "../../../engine/src/Automation/Automation.cpp"
#include "../../../engine/src/Automation/Chat.cpp"
#include "../../../engine/src/Automation/Agent.cpp"
#include "../../../engine/src/Automation/Mcp.cpp"

#include "okay/Core/StringUtil.hpp"   // str::SplitExact
#include "compare_util.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <vector>

typedef const uint8_t* (OKAY_C* HookFn)(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len);
#define S_(name) const uint8_t* name, uint64_t n##name

extern "C" {
OKAY_C uint64_t okay_debug_agent_new(S_(settings), S_(key), int32_t backend, bool hasTransport, bool hasProcess, bool hasGate, S_(worldNotes));
OKAY_C void okay_debug_agent_free(uint64_t h);
OKAY_C bool okay_debug_agent_add(uint64_t h, S_(c));
OKAY_C bool okay_debug_agent_start(uint64_t h, HookFn fn, uint64_t user, S_(t));
OKAY_C bool okay_debug_agent_follow_up(uint64_t h, HookFn fn, uint64_t user, S_(t));
OKAY_C void okay_debug_agent_tick(uint64_t h, HookFn fn, uint64_t user);
OKAY_C void okay_debug_agent_stop(uint64_t h, HookFn fn, uint64_t user);
OKAY_C void okay_debug_agent_approve(uint64_t h, HookFn fn, uint64_t user, bool yes, bool always);
OKAY_C bool okay_debug_agent_undo_run(uint64_t h, HookFn fn, uint64_t user);
OKAY_C void okay_debug_agent_set_history(uint64_t h, S_(j));
OKAY_C void okay_debug_agent_set_resume(uint64_t h, S_(id), bool fork);
OKAY_C int32_t okay_debug_agent_gate_request(uint64_t h, S_(c), S_(p), S_(pl));
OKAY_C void okay_debug_agent_gate_decide(uint64_t h, int32_t id, bool allow);
OKAY_C uint64_t okay_debug_agent_view(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_describe(uint64_t h, S_(c), S_(p), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_claude_args(uint64_t h, S_(t), S_(g), S_(r), bool fork, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_tools_json(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_effort(S_(m), S_(e), uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_agent_tool_search(S_(m));
OKAY_C uint64_t okay_debug_agent_cut_result(S_(t), uint64_t n, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_debug_agent_estimate(S_(j));
OKAY_C uint64_t okay_debug_agent_trim(S_(j), int64_t over, int32_t keep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_prices(S_(m), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_state_name(int32_t s, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_plan_error(S_(t), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_endpoint(bool hasBase, S_(b), uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_agent_gate_needs(uint64_t h, S_(c), S_(t));
OKAY_C bool okay_debug_agent_gate_offers(uint64_t h, S_(c), S_(t));
OKAY_C uint64_t okay_debug_agent_drop_images(S_(j), int32_t keep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_progress(uint64_t h, HookFn fn, uint64_t user, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_result_text(S_(j), bool compact, uint64_t maxChars, int32_t maxItems, S_(seen), bool useSeen, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_strip_thinking(S_(j), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_estimate_request(S_(j), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_agent_plan_items(S_(t), uint8_t* out, uint64_t room);
OKAY_C int32_t okay_debug_agent_step_marker(S_(t));
OKAY_C bool okay_debug_agent_context_editing(S_(m));
OKAY_C uint64_t okay_debug_agent_event_name(int32_t k, uint8_t* out, uint64_t room);
}
#define A_(s) CBytes(s), (s).size()

namespace {

using namespace okay;
using namespace okay::automation;

const char* const kFakeKey = "test-key-not-a-real-one";
// The command table's world notes (Registry::WorldNotes): in the engine EngineRegistrySummary writes them; here a fixed
// text, handed to the port as text.
const char* const kTableNotes = "Table notes: +Y is up.\nUse world_place.";
std::string TableNotes(const Registry&) { return kTableNotes; }

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}
std::string W(const Result& r) { return json::Write(r.ToJson()); }

class TestHost : public Host {
public:
    int undo = 0;
    Scene* scene() override { return reinterpret_cast<Scene*>(this); }   // never read here
    bool hasEditor() const override { return true; }
    int UndoCount() const override { return undo; }
};

class OneStepJob : public Job {
public:
    bool Step(Host&, JobInfo& info) override {
        info.result = info.cancelRequested ? Result::Fail(code::Cancelled, "Stopped.") : Result::Ok(json::Value::Obj().Set("built", json::Value::Boolean(true)));
        return true;
    }
};

Result Handle(Call& c) {
    TestHost& h = static_cast<TestHost&>(c.host());
    const std::string& n = c.command();
    if (n == "undo.undo") {
        const int steps = (int)c.Int("steps", 1);
        if (h.undo < steps) return Result::Fail(code::Refused, "Nothing to undo.");
        h.undo -= steps;
        return Result::Ok(json::Value::Obj().Set("undone", json::Value::Num(steps)));
    }
    if (n == "build.run") return c.StartJob(std::make_unique<OneStepJob>());
    if (n == "op.list" && !c.Has("name")) {   // a listing: rows with the same keys (a table once compacted), more than are sent
        json::Value items = json::Value::Arr();
        const int count = 2 + (int)c.Int("steps", 1) * 29;
        for (int i = 0; i < count; ++i)
            items.Push(json::Value::Obj().Set("id", json::Value::Num(i)).Set("name", json::Value::Str("Item " + std::to_string(i)))
                           .Set("x", json::Value::Num(i * 0.123456789 - 3.0)).Set("children", json::Value::Arr()));
        return Result::Ok(json::Value::Obj().Set("items", items).Set("note", json::Value::Str(std::string(90, 'n'))));
    }
    if (n == "object.delete" && c.Str("name") == "Box") return Result::Fail(code::Failed, "It broke \"badly\".");
    if (n == "object.create" || n == "transform.set" || n == "material.create" || n == "object.delete") h.undo += 1;
    Result r = Result::Ok(json::Value::Obj().Set("command", json::Value::Str(n)).Set("params", c.params()).Set("long", json::Value::Str(std::string(300, 'x'))));
    if ((n == "scene.hierarchy" || n == "log.read" || n == "anim.play" || n == "op.list") && c.Has("name")) {   // a picture comes back
        Attachment a;
        a.mimeType = "image/png";
        a.base64 = "iVBORw0KGgo=";
        r.attachments.push_back(a);
    }
    return r;
}

std::vector<Command> MakeCommands(InputRandom& r) {
    std::vector<Command> v;
    struct D { const char* name; unsigned flags; };
    const D ds[] = {{"object.create", flag::Mutates | flag::Undoable}, {"object.delete", flag::Mutates | flag::Undoable},
                    {"scene.hierarchy", 0}, {"build.run", flag::Slow}, {"script.run", flag::Mutates}, {"undo.undo", flag::Mutates},
                    {"op.thing", flag::Mutates}, {"op.list", 0}, {"transform.set", flag::Mutates | flag::Undoable},
                    {"material.create", flag::Mutates}, {"log.read", 0}, {"anim.play", 0}};
    for (const D& d : ds) {
        if (r.Below(6) == 0) continue;
        Command c;
        c.name = d.name;
        c.summary = Pick(r, {"Do the thing. And more.", "Look at it.", "Make it", std::string(130, 'w').c_str()});
        c.result = Pick(r, {"{id}", ""});
        c.flags = d.flags;
        c.handler = Handle;
        Param p;
        p.name = "name";
        p.type = ParamType::String;
        c.params.push_back(p);
        if (r.Below(2) == 0) {
            Param q;
            q.name = "steps";
            q.type = ParamType::Integer;
            c.params.push_back(q);
        }
        v.push_back(c);
    }
    return v;
}

// One scripted HTTP answer.
struct Reply {
    bool reached = true;
    long status = 200;
    std::string body, error;
};

// The fake world of one agent: its host and command table, its transport and its `claude` process.
struct Side {
    Registry reg;
    TestHost host;
    ApprovalGate gate;
    InputRandom rnd{1};
    std::deque<Reply> replies;
    bool inFlight = false;
    Reply current;
    size_t chunkAt = 0;
    int wait = 0;
    std::vector<std::string> sent;   // every request: url, headers, stream, body
    // the process
    bool procOk = true;
    std::string procError;
    std::vector<std::string> chunks;
    size_t chunkIndex = 0;
    std::string errText;
    int exitCode = 0;
    bool stopped = false, ended = false;
    std::vector<std::string> argvs;
    std::string tag;   // the session tag the C++ agent made (the port's random tag hook gives it)
    std::string text;  // the hook's answer

    void Start(const AgentHttpRequest& q) {
        std::string s = q.url + "\x1f";
        for (const std::string& h : q.headers) s += h + "\x1d";
        s += std::string("\x1f") + (q.stream ? "1" : "0") + "\x1f" + q.body;
        sent.push_back(s);
        current = replies.empty() ? Reply{true, 200, "{\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"stop_reason\":\"end_turn\"}", ""} : replies.front();
        if (!replies.empty()) replies.pop_front();
        inFlight = true;
        chunkAt = 0;
        wait = (int)rnd.Below(3);
    }
    bool PollChunk(std::string& out) {
        if (!inFlight || current.body.empty() || current.body[0] == '{' || chunkAt >= current.body.size()) return false;
        if (rnd.Below(2) == 0) return false;
        const size_t n = 1 + rnd.Below(40);
        out += current.body.substr(chunkAt, n);
        chunkAt = std::min(current.body.size(), chunkAt + n);
        return true;
    }
    bool Poll(AgentHttpResponse& out) {
        if (!inFlight) return false;
        if (wait > 0) { --wait; return false; }
        inFlight = false;
        out.reached = current.reached;
        out.status = current.status;
        out.body = current.body;
        out.error = current.error;
        return true;
    }
    void Abort() { inFlight = false; }
    bool ProcStart(const std::vector<std::string>& argv, std::string& error) {
        std::string a;
        for (const std::string& x : argv) a += x + "\x1d";
        argvs.push_back(a);
        if (!procOk) { error = procError; return false; }
        return true;
    }
    bool ProcPoll(std::string& out, std::string& err) {
        if (stopped || ended) return false;
        if (chunkIndex < chunks.size()) {
            out += chunks[chunkIndex++];
            if (chunkIndex == chunks.size()) err += errText;
            return true;
        }
        ended = true;
        return false;
    }
};

class FakeTransport : public AgentTransport {
public:
    explicit FakeTransport(Side& s) : m_s(s) {}
    void Start(const AgentHttpRequest& q) override { m_s.Start(q); }
    bool Poll(AgentHttpResponse& out) override { return m_s.Poll(out); }
    bool PollChunk(std::string& out) override { return m_s.PollChunk(out); }
    void Abort() override { m_s.Abort(); }

private:
    Side& m_s;
};
class FakeProcess : public AgentProcess {
public:
    explicit FakeProcess(Side& s) : m_s(s) {}
    bool Start(const std::vector<std::string>& argv, std::string& error) override { return m_s.ProcStart(argv, error); }
    bool Poll(std::string& out, std::string& err) override { return m_s.ProcPoll(out, err); }
    void Stop() override { m_s.stopped = true; }
    int ExitCode() const override { return m_s.exitCode; }

private:
    Side& m_s;
};

std::string AnswerText(const Result& r) { return AutomationAnswerText(r, [](const Result& x) { return W(x); }); }

const uint8_t* OKAY_C PortHook(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len) {
    Side& s = *reinterpret_cast<Side*>(user);
    const std::string q(reinterpret_cast<const char*>(in), n);
    s.text.clear();
    switch (kind) {
    case 1: {
        const size_t a = q.find('\x1f'), b = q.find('\x1f', a + 1), c = q.find('\x1f', b + 1);
        AgentHttpRequest r;
        r.url = q.substr(0, a);
        for (const std::string& h : okay::str::SplitExact(q.substr(a + 1, b - a - 1), '\x1d')) if (!h.empty()) r.headers.push_back(h);
        r.stream = q.substr(b + 1, c - b - 1) == "1";
        r.body = q.substr(c + 1);
        s.Start(r);
        break;
    }
    case 2: {
        AgentHttpResponse r;
        if (s.Poll(r)) s.text = std::string("1") + (r.reached ? "1" : "0") + "\x1f" + std::to_string(r.status) + "\x1f" + r.error + "\x1f" + r.body;
        else s.text = "0";
        break;
    }
    case 3: {
        std::string o;
        s.text = s.PollChunk(o) ? "1" + o : "0";
        break;
    }
    case 4: s.Abort(); break;
    case 5: s.text = std::to_string(s.host.UndoCount()); break;
    case 6: {
        const std::vector<std::string> f = okay::str::SplitExact(q, '\x1f');
        json::Value p;
        json::Parse(f[1], p);
        RunOptions ro;
        ro.background = f[2] == "1";
        s.text = AnswerText(s.reg.Run(s.host, f[0], p, ro));
        break;
    }
    case 7: {
        const JobInfo* j = s.host.jobs().Find(q);
        s.text = AutomationJobText(j, j && j->state == JobInfo::State::Running, [](const Result& x) { return W(x); });
        break;
    }
    case 8: s.text = s.host.jobs().Running() > 0 ? "1" : "0"; break;
    case 9: s.host.jobs().Pump(s.host, DoubleFromHexBits(q)); break;
    case 10: s.host.jobs().Cancel(q); break;
    case 11: {
        std::vector<std::string> argv;
        for (const std::string& a : okay::str::SplitExact(q, '\x1d')) argv.push_back(a);
        if (!argv.empty()) argv.pop_back();   // after the last separator
        std::string err;
        s.text = s.ProcStart(argv, err) ? "1" : "0" + err;
        break;
    }
    case 12: {
        std::string o, e;
        const bool alive = s.ProcPoll(o, e);
        s.text = std::string(alive ? "1" : "0") + "\x1f" + o + "\x1f" + e;
        break;
    }
    case 13: s.stopped = true; break;
    case 14: s.text = std::to_string(s.exitCode); break;
    case 15: s.text = s.tag; break;
    case 16: s.text = HexBits(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count()); break;
    default: break;
    }
    *len = s.text.size();
    return reinterpret_cast<const uint8_t*>(s.text.data());
}

// ---- scripted answers

json::Value ToolUse(InputRandom& r, int& n, const std::vector<std::string>& tools, bool claudeCode) {
    json::Value b = json::Value::Obj();
    b.Set("type", json::Value::Str("tool_use"));
    b.Set("id", json::Value::Str("toolu_" + std::to_string(n++)));
    std::string tool = !tools.empty() && r.Below(6) != 0 ? tools[r.Below((uint32_t)tools.size())] : Pick(r, {"nothing_here", "op_other"});
    if (claudeCode && r.Below(5) != 0) tool = "mcp__okayspace__" + tool;
    b.Set("name", json::Value::Str(tool));
    if (r.Below(8) != 0) {
        json::Value in = json::Value::Obj();
        const uint32_t k = r.Below(4);
        if (k == 0) in.Set("name", json::Value::Str(Pick(r, {"Box", "Pillar NE", "\xc3\xa9t\xc3\xa9"})));
        if (k == 1) in.Set("name", json::Value::Num(r.Below(2) == 0 ? 3.5 : 1e-12));
        if (r.Below(3) == 0) in.Set("steps", json::Value::Num(RandInt(r, 1, 3)));
        if (r.Below(6) == 0) in.Set("position", json::Value::Obj().Set("x", json::Value::Num(1)).Set("y", json::Value::Num(2.5)));
        if (r.Below(8) == 0) in.Set("extra", json::Value());
        b.Set("input", in);
    }
    return b;
}
json::Value Message(InputRandom& r, int& n, const std::vector<std::string>& tools, std::string& stop) {
    json::Value content = json::Value::Arr();
    const uint32_t blocks = r.Below(5);
    for (uint32_t i = 0; i < blocks; ++i) {
        const uint32_t k = r.Below(7);
        if (k < 2) content.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(Pick(r, {"Plan:\n1. Look", "", "Done.", "\xc3\xa9"}))));
        else if (k < 5) content.Push(ToolUse(r, n, tools, false));
        else if (k == 5) content.Push(json::Value::Obj().Set("type", json::Value::Str("thinking")).Set("thinking", json::Value::Str("hmm")).Set("signature", json::Value::Str("s")));
        else content.Push(json::Value::Num(5));
    }
    stop = Pick(r, {"end_turn", "tool_use", "tool_use", "max_tokens", "pause_turn", "refusal", ""});
    json::Value m = json::Value::Obj();
    m.Set("id", json::Value::Str("msg_" + std::to_string(n)));
    if (r.Below(12) != 0) m.Set("content", r.Below(15) == 0 ? json::Value::Str("x") : content);
    if (!stop.empty()) m.Set("stop_reason", json::Value::Str(stop));
    if (r.Below(5) != 0) {
        json::Value u = json::Value::Obj();
        u.Set("input_tokens", json::Value::Num(RandInt(r, 0, 3000)));
        u.Set("output_tokens", json::Value::Num(RandInt(r, 0, 800)));
        if (r.Below(2) == 0) u.Set("cache_read_input_tokens", json::Value::Num(RandInt(r, 0, 20000)));
        if (r.Below(3) == 0) u.Set("cache_creation_input_tokens", json::Value::Num(RandInt(r, 0, 2000)));
        m.Set("usage", u);
    }
    return m;
}
// The same message as server-sent events (now and then cut short, broken or with an error).
std::string Streamed(InputRandom& r, const json::Value& m, const std::string& stop) {
    std::string s;
    auto ev = [&](const std::string& name, const json::Value& data) {
        s += "event: " + name + "\n" + "data: " + json::Write(data) + (r.Below(10) == 0 ? "\r\n\r\n" : "\n\n");
    };
    if (r.Below(15) != 0) {
        json::Value start = json::Value::Obj().Set("id", *m.Get("id")).Set("model", json::Value::Str("claude-opus-5-5"));
        if (const json::Value* u = m.Get("usage")) start.Set("usage", json::Value::Obj().Set("input_tokens", *u->Get("input_tokens")));
        ev("message_start", json::Value::Obj().Set("type", json::Value::Str("message_start")).Set("message", start));
    }
    if (r.Below(6) == 0) s += ": a comment\n\nevent: ping\ndata: {\"type\": \"ping\"}\n\n";
    const json::Value* content = m.Get("content");
    if (content && content->IsArray()) {
        for (size_t i = 0; i < content->array.size(); ++i) {
            const json::Value& b = content->array[i];
            if (!b.IsObject()) continue;
            const std::string type = b.Get("type")->string;
            json::Value cb = json::Value::Obj().Set("type", json::Value::Str(type));
            if (type == "tool_use") cb.Set("id", *b.Get("id")).Set("name", *b.Get("name")).Set("input", json::Value::Obj());
            if (type == "text") cb.Set("text", json::Value::Str(""));
            if (type == "thinking") cb.Set("thinking", json::Value::Str(""));
            ev("content_block_start", json::Value::Obj().Set("type", json::Value::Str("content_block_start")).Set("index", json::Value::Num((double)i)).Set("content_block", cb));
            json::Value d = json::Value::Obj();
            if (type == "text") d.Set("type", json::Value::Str("text_delta")).Set("text", *b.Get("text"));
            if (type == "thinking") d.Set("type", json::Value::Str("thinking_delta")).Set("thinking", *b.Get("thinking"));
            if (type == "tool_use") {
                std::string in = b.Get("input") ? json::Write(*b.Get("input")) : std::string();
                if (r.Below(8) == 0) in = in.substr(0, in.size() / 2);   // cut off: a bad input
                for (size_t at = 0; at < in.size();) {
                    const size_t k = 1 + r.Below(8);
                    ev("content_block_delta", json::Value::Obj().Set("type", json::Value::Str("content_block_delta")).Set("index", json::Value::Num((double)i))
                                                  .Set("delta", json::Value::Obj().Set("type", json::Value::Str("input_json_delta")).Set("partial_json", json::Value::Str(in.substr(at, k)))));
                    at += k;
                }
            } else {
                ev("content_block_delta", json::Value::Obj().Set("type", json::Value::Str("content_block_delta")).Set("index", json::Value::Num((double)i)).Set("delta", d));
            }
            ev("content_block_stop", json::Value::Obj().Set("type", json::Value::Str("content_block_stop")).Set("index", json::Value::Num((double)i)));
        }
    }
    if (r.Below(20) == 0) ev("error", json::Value::Obj().Set("type", json::Value::Str("error")).Set("error", json::Value::Obj().Set("type", json::Value::Str("overloaded_error")).Set("message", json::Value::Str("Overloaded"))));
    json::Value md = json::Value::Obj().Set("type", json::Value::Str("message_delta")).Set("delta", stop.empty() ? json::Value::Obj() : json::Value::Obj().Set("stop_reason", json::Value::Str(stop)));
    if (const json::Value* u = m.Get("usage")) md.Set("usage", json::Value::Obj().Set("output_tokens", *u->Get("output_tokens")));
    ev("message_delta", md);
    if (r.Below(12) != 0) ev("message_stop", json::Value::Obj().Set("type", json::Value::Str("message_stop")));
    if (r.Below(4) == 0 && !s.empty() && s.back() == '\n') s.pop_back();   // no blank line at the very end
    return s;
}
Reply MakeReply(InputRandom& r, int& n, const std::vector<std::string>& tools) {
    Reply y;
    const uint32_t k = r.Below(24);
    if (k == 0) { y.reached = false; y.error = Pick(r, {"", "timed out"}); return y; }
    if (k == 1) {
        y.status = Pick(r, {"a", "b"}) == "a" ? 401 : 529;
        y.body = r.Below(3) == 0 ? "not json" : "{\"error\":{\"type\":\"x\",\"message\":\"Nope \\\"no\\\".\"}}";
        return y;
    }
    if (k == 2) { y.status = Pick(r, {"a", "b", "c"}) == "a" ? 500 : 413; y.body = "{\"error\":5}"; return y; }
    if (k == 3) { y.status = 400; y.body = ""; return y; }
    if (k == 4) { y.body = "{oops"; return y; }
    std::string stop;
    const json::Value m = Message(r, n, tools, stop);
    y.body = r.Below(2) == 0 ? json::Write(m) : Streamed(r, m, stop);
    if (r.Below(10) == 0) y.body = " \r\n" + y.body;
    return y;
}

// Claude Code's stream-json output for one run.
std::string ClaudeCodeOutput(InputRandom& r, int& n, const std::vector<std::string>& tools, std::vector<std::string>& ids) {
    std::string out;
    auto line = [&](const json::Value& v) { out += json::Write(v) + (r.Below(8) == 0 ? "\r\n" : "\n"); };
    const uint32_t count = 1 + r.Below(10);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t k = r.Below(10);
        if (k == 0) {
            json::Value servers = json::Value::Arr().Push(json::Value::Obj().Set("name", json::Value::Str("okayspace")).Set("status", json::Value::Str(Pick(r, {"connected", "failed"}))));
            line(json::Value::Obj().Set("type", json::Value::Str("system")).Set("session_id", json::Value::Str("sess-" + std::to_string(n))).Set("mcp_servers", servers));
        } else if (k == 1) {
            json::Value e = json::Value::Obj().Set("type", json::Value::Str(Pick(r, {"message_start", "content_block_delta", "content_block_start"})));
            e.Set("index", json::Value::Num(0));
            e.Set("delta", json::Value::Obj().Set("type", json::Value::Str("text_delta")).Set("text", json::Value::Str("Hel")));
            e.Set("content_block", json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("")));
            line(json::Value::Obj().Set("type", json::Value::Str("stream_event")).Set("event", e));
        } else if (k < 5) {
            json::Value content = json::Value::Arr();
            if (r.Below(2) == 0) content.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(Pick(r, {"Working on it.", "", "Done"}))));
            if (r.Below(2) == 0) {
                json::Value tu = ToolUse(r, n, tools, true);
                ids.push_back(tu.Get("id")->string);
                content.Push(tu);
            }
            json::Value msg = json::Value::Obj().Set("id", json::Value::Str("msg_" + std::to_string(r.Below(3)))).Set("content", content);
            if (r.Below(3) != 0) {
                json::Value u = json::Value::Obj();
                u.Set("input_tokens", json::Value::Num(RandInt(r, 0, 900)));   // one draw per statement
                u.Set("output_tokens", json::Value::Num(RandInt(r, 0, 90)));
                msg.Set("usage", u);
            }
            line(json::Value::Obj().Set("type", json::Value::Str("assistant")).Set("message", msg));
        } else if (k < 8 && !ids.empty()) {
            json::Value tr = json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str(ids[r.Below((uint32_t)ids.size())]));
            const uint32_t c = r.Below(5);
            if (c == 0) tr.Set("content", json::Value::Str("{\"ok\":true,\"data\":{\"id\":\"1\"}}"));
            else if (c == 1) tr.Set("content", json::Value::Arr().Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("{\"ok\":false,\"error\":{\"message\":\"The person did not allow this step.\"}}"))));
            else if (c == 2) tr.Set("content", json::Value::Str("plain words"));
            else if (c == 3) tr.Set("content", json::Value::Str("{\"ok\":true}"));
            if (r.Below(4) == 0) tr.Set("is_error", json::Value::Boolean(true));
            line(json::Value::Obj().Set("type", json::Value::Str("user")).Set("message", json::Value::Obj().Set("content", json::Value::Arr().Push(tr))));
        } else if (k == 8) {
            out += Pick(r, {"not json\n", "\n", "[1]\n", "{\"type\":5}\n"});
        } else {
            json::Value res = json::Value::Obj().Set("type", json::Value::Str("result"));
            const std::string sub = Pick(r, {"success", "success", "error_max_turns", "error_during_execution", ""});
            if (!sub.empty()) res.Set("subtype", json::Value::Str(sub));
            if (r.Below(4) == 0) res.Set("is_error", json::Value::Boolean(true));
            res.Set("result", json::Value::Str(Pick(r, {"All done.", "", "Invalid API key: please run /login", "Usage limit reached"})));
            if (r.Below(2) == 0) {
                json::Value u = json::Value::Obj();
                u.Set("input_tokens", json::Value::Num(RandInt(r, 0, 5000)));
                u.Set("output_tokens", json::Value::Num(RandInt(r, 0, 500)));
                res.Set("usage", u);
            }
            res.Set("session_id", json::Value::Str("sess-final"));
            line(res);
        }
    }
    if (r.Below(5) == 0 && !out.empty()) out.pop_back();   // the last line without its end
    return out;
}

// ---- settings

std::string ChatSettingsText(InputRandom& r) {
    std::string s;
    s += "style=" + std::to_string(RandInt(r, 0, 2)) + "\n";
    if (r.Below(3) == 0) s += "instructions=Be brief.\\nUse metres.\n";
    s += "tool_mode=" + Pick(r, {"chat", "look", "change", "change"}) + "\n";
    s += "tool_groups=" + std::to_string(r.Below(2) == 0 ? 127 : RandInt(r, 0, 127)) + "\n";
    s += "effort=" + Pick(r, {"", "low", "medium", "high", "xhigh", "max"}) + "\n";
    s += std::string("stream=") + (r.Below(2) == 0 ? "1" : "0") + "\n";
    s += std::string("tool_search=") + (r.Below(3) == 0 ? "0" : "1") + "\n";
    if (r.Below(3) == 0) s += "use_temperature=1\ntemperature=0.70\n";
    return s;
}
AgentSettings MakeSettings(InputRandom& r, std::string& text) {
    AgentSettings s;
    s.model = Pick(r, {"claude-opus-5-5", "claude-sonnet-4-5", "claude-opus-4-1", "claude-haiku-5-5", "claude-opus-4-6", "my-model", "claude-fable-5-2"});
    s.endpoint = "https://example.invalid/v1/messages";
    s.maxSteps = RandInt(r, 1, 8);
    const uint32_t t = r.Below(4);
    s.maxTokens = t == 0 ? 0 : t == 1 ? 3000 : 200000;
    const uint32_t c = r.Below(4);
    s.maxCostUsd = c == 0 ? 0.0 : c == 1 ? 0.004 : 1.0;
    s.askFirst = r.Below(2) == 0;
    s.allowScripts = r.Below(3) == 0;
    s.maxOutputTokens = RandInt(r, 100, 16000);
    if (r.Below(2) == 0) s.claudeProgram = {"python3", "fake_claude.py"};
    if (r.Below(2) == 0) s.okayProgram = {"okay", "--project", "P"};
    const uint32_t rc = r.Below(3);
    s.resultChars = rc == 0 ? 100 : rc == 1 ? 300 : 8000;
    const uint32_t th = r.Below(3);
    s.trimHistoryTokens = th == 0 ? 0 : th == 1 ? 60 : 40000;
    s.keepResults = RandInt(r, 0, 3);
    // Old pictures are taken out sooner or later (or never: 0), and the settings may carry their own world notes.
    s.keepImages = RandInt(r, 0, 2);
    if (r.Below(3) == 0) s.worldNotes = "World facts: 1 unit = 1 metre.\nShapes: \"mesh:House\" 6.0x4.0x5.0";
    // The tick's time budget, at its two ends, so that the same commands run in each tick on both sides whatever the
    // machine is doing: no time (one command per tick) or no limit (the whole turn in one tick).
    s.tickBudgetMs = r.Below(2) == 0 ? 0.0 : 1e12;
    // Compact answers (or the whole Result JSON), lists cut sooner or never, and the API's clearing at its two ends.
    s.compactResults = r.Below(4) != 0;
    const uint32_t ri = r.Below(4);
    s.resultItems = ri == 0 ? 0 : ri == 1 ? 2 : ri == 2 ? 5 : 50;
    const uint32_t co = r.Below(3);
    s.clearOverTokens = co == 0 ? 0 : co == 1 ? 100 : 30000;
    const uint32_t cl = r.Below(3);
    s.clearAtLeast = cl == 0 ? 0 : cl == 1 ? 50 : 8000;
    const std::string chatText = ChatSettingsText(r);
    chat::LoadSettingsText(chatText, s.chat);
    auto list = [](const std::vector<std::string>& v) {
        std::string o;
        for (const std::string& x : v) o += x + "\x1d";
        return o;
    };
    text = s.model + "\x1f" + s.endpoint + "\x1f" + std::to_string(s.maxSteps) + "\x1f" + std::to_string(s.maxTokens) + "\x1f" + HexBits(s.maxCostUsd) + "\x1f" +
           (s.askFirst ? "1" : "0") + "\x1f" + (s.allowScripts ? "1" : "0") + "\x1f" + std::to_string(s.maxOutputTokens) + "\x1f" + list(s.claudeProgram) + "\x1f" +
           list(s.okayProgram) + "\x1f" + std::to_string(s.resultChars) + "\x1f" + std::to_string(s.trimHistoryTokens) + "\x1f" + std::to_string(s.keepResults) +
           "\x1f" + chatText + "\x1f" + std::to_string(s.keepImages) + "\x1f" + s.worldNotes + "\x1f" + HexBits(s.tickBudgetMs) + "\x1f" +
           (s.compactResults ? "1" : "0") + "\x1f" + std::to_string(s.resultItems) + "\x1f" + std::to_string(s.clearOverTokens) + "\x1f" +
           std::to_string(s.clearAtLeast);
    return s;
}

// One request's token row, as agent_c.okay's StatsText writes it (its time left out).
std::string StatsText(const AgentRequestStats& r) {
    std::string s = std::to_string(r.request);
    for (long long v : {r.systemTokens, r.toolsTokens, r.messagesTokens, r.imageTokens, r.clearedTokens, (long long)r.toolsSent, (long long)r.toolsDeferred,
                        (long long)r.images, r.usage.input, r.usage.cacheWrite, r.usage.cacheRead, r.usage.output, (long long)r.toolCalls})
        s += "," + std::to_string(v);
    return s + "\x1d";
}
// Everything the agent shows, as agent_c.okay's view writes it.
std::string ViewText(const Agent& a, const ApprovalGate* g) {
    std::string s = std::to_string((int)a.state()) + "\x1f" + a.task() + "\x1f" + a.plan() + "\x1f" + a.finalText() + "\x1f" + a.error() + "\x1f" +
                    std::to_string(a.inputTokens()) + "\x1f" + std::to_string(a.outputTokens()) + "\x1f" + HexBits(a.costUsd()) + "\x1f" +
                    std::to_string(a.requests()) + "\x1f" + std::to_string(a.undoSteps()) + "\x1f" + a.sessionId() + "\x1f" + a.replyText() + "\x1f";
    const chat::Usage u = a.usage();
    s += std::to_string(u.input) + "," + std::to_string(u.cacheWrite) + "," + std::to_string(u.cacheRead) + "," + std::to_string(u.output) + "\x1f";
    s += std::string(a.allowedAll() ? "1" : "0") + "\x1f" + json::Write(a.history()) + "\x1f" + json::Write(a.RequestBody()) + "\x1f";
    if (const AgentStep* w = a.WaitingStep()) s += std::to_string(w->index) + "," + w->command + "," + w->plain;
    else s += "-";
    s += "\x1f";
    const ApprovalGate def;
    const ApprovalGate& gate = g ? *g : def;
    s += std::string(gate.active ? "1" : "0") + (gate.askAll ? "1" : "0") + (gate.scriptsAllowed ? "1" : "0") + "," + gate.tag + ",";
    s += std::to_string(gate.Waiting() ? gate.Waiting()->id : -1);
    s += "\x1e";
    for (const std::string& l : a.log()) s += l + "\x1d";
    s += "\x1e";
    for (const AgentStep& st : a.steps())
        s += std::to_string(st.index) + "\x1c" + st.toolUseId + "\x1c" + st.command + "\x1c" + json::Write(st.params) + "\x1c" + std::to_string((int)st.state) +
             "\x1c" + st.summary + "\x1c" + st.plain + "\x1c" + W(st.result) + "\x1c" + (st.changes ? "1" : "0") + "\x1c" + std::to_string(st.undoSteps) +
             "\x1c" + st.job + "\x1c" + std::to_string(st.sentChars) + "\x1c" + std::to_string(st.sentImages) + "\x1d";
    // the reply's events and the requests' token rows (their times left out), the token report without its last line
    s += "\x1e";
    for (const AgentEvent& e : a.events()) s += std::to_string((int)e.kind) + "\x1c" + std::to_string(e.step) + "\x1c" + e.text + "\x1d";
    s += "\x1e";
    for (const AgentRequestStats& r : a.requestStats()) s += StatsText(r);
    s += "\x1e";
    const std::string report = a.TokenReport();
    s += report.substr(0, report.find("\nWaiting for Claude: "));
    return s;
}
// Where the reply is, as agent_c.okay's progress writes it (its time left out).
std::string ProgressText(const Agent& a) {
    const AgentProgress p = a.progress();
    std::string s;
    for (const std::string& x : p.plan) s += x + "\x1d";
    s += "\x1f" + std::to_string(p.planDone) + "\x1f" + std::to_string(p.planCurrent) + "\x1f" + p.current + "\x1f" + HexBits(p.fraction) + "\x1f" +
         std::to_string(p.stepsDone) + "\x1f" + std::to_string(p.stepsTotal) + "\x1f" + std::to_string(p.requests) + "\x1f" + std::to_string(p.tokens) +
         "\x1f" + HexBits(p.costUsd) + "\x1f" + (p.onPlan ? "1" : "0");
    return s;
}
// The view's gate part leaves out each request's decision: the port prints them after the waiting id.
std::string PortView(uint64_t h) {
    std::string v = CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_view(h, o, room); });
    // drop ",<decision>..." after the waiting id (the C++ gate keeps them private)
    const size_t gs = v.find('\x1e');
    if (gs != std::string::npos) {
        const size_t lastF = v.rfind('\x1f', gs);
        size_t c1 = v.find(',', lastF);
        size_t c2 = c1 == std::string::npos ? c1 : v.find(',', c1 + 1);
        size_t c3 = c2 == std::string::npos ? c2 : v.find(',', c2 + 1);
        if (c3 != std::string::npos && c3 < gs) v.erase(c3, gs - c3);
    }
    return v;
}

std::string TagOf(const Side& s, const ApprovalGate* g) {
    if (g && !g->tag.empty()) return g->tag;
    if (s.argvs.empty()) return std::string();
    const std::string& a = s.argvs.back();
    const std::string mark = "--session-tag\",\"";
    const size_t at = a.find(mark);
    if (at == std::string::npos) return std::string();
    const size_t b = at + mark.size();
    return a.substr(b, a.find('"', b) - b);
}

// ---- inputs of the answer helpers (ResultText, EstimateRequest, PlanItems)

// Random answer data: numbers with long fractions (and whole ones, huge ones, tiny ones), texts long enough to be noted
// as repeats (from a small pool, so they do repeat), lists longer than are sent, lists of objects with the same keys
// (tables), empty child lists.
json::Value RandomData(InputRandom& r, int depth) {
    const uint32_t k = r.Below(depth > 3 ? 4 : 9);
    if (k == 0) {
        const uint32_t w = r.Below(8);
        if (w == 0) return json::Value::Num(RandInt(r, -5, 5));
        if (w == 1) return json::Value::Num(0.30000001);
        if (w == 2) return json::Value::Num(-0.00001);
        if (w == 3) return json::Value::Num(1e10 + 0.5);
        if (w == 4) return json::Value::Num(1e-12);
        if (w == 5) return json::Value::Num(-2.71828182845);
        if (w == 6) return json::Value::Num(0.00005);
        return json::Value::Num(RandInt(r, -1000, 1000) / 7.0);
    }
    if (k == 1) {
        const uint32_t w = r.Below(5);
        if (w == 0) return json::Value::Str(std::string(80 + r.Below(3), 'a'));
        if (w == 1) return json::Value::Str(std::string(79, 'b'));
        if (w == 2) return json::Value::Str(std::string(40, 'c') + "\xc3\xa9" + std::string(40, 'c'));
        return json::Value::Str(Pick(r, {"", "Box", "\xc3\xa9t\xc3\xa9", "a \"quoted\" word"}));
    }
    if (k == 2) return json::Value::Boolean(r.Below(2) == 0);
    if (k == 3) return json::Value();
    if (k == 4 || k == 5) {   // a list of objects: often the same keys
        json::Value a = json::Value::Arr();
        const uint32_t count = r.Below(9);
        const bool same = r.Below(3) != 0;
        for (uint32_t i = 0; i < count; ++i) {
            json::Value o = json::Value::Obj();
            o.Set("id", json::Value::Num(i));
            if (!same && r.Below(3) == 0) o.Set("extra", json::Value::Num(1));
            o.Set("name", json::Value::Str("Item " + std::to_string(i)));
            if (r.Below(2) == 0 || same) o.Set("children", r.Below(3) == 0 ? RandomData(r, depth + 1) : json::Value::Arr());
            if (!same && r.Below(4) == 0) o.object.clear();
            a.Push(o);
        }
        if (r.Below(4) == 0) a.Push(json::Value::Num(3));
        return a;
    }
    if (k == 6) {
        json::Value a = json::Value::Arr();
        const uint32_t count = r.Below(12);
        for (uint32_t i = 0; i < count; ++i) a.Push(RandomData(r, depth + 1));
        return a;
    }
    json::Value o = json::Value::Obj();
    const uint32_t count = r.Below(6);
    for (uint32_t i = 0; i < count; ++i) {
        const std::string key = Pick(r, {"children", "x", "items", "note", "children", "pos"});
        json::Value v = r.Below(3) == 0 ? json::Value::Arr() : RandomData(r, depth + 1);
        o.object.emplace_back(key, std::move(v));   // a repeated key stays (both are walked)
    }
    return o;
}

// A screenshot's base64 with a PNG header of the given size, or something that only starts like one.
std::string PngBase64(InputRandom& r) {
    const uint32_t k = r.Below(6);
    if (k == 0) return "iVBORw0KGgo=";
    if (k == 1) return "not base64 at all, but long enough to be read";
    std::vector<uint8_t> b = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    const uint32_t w = k == 2 ? 0u : (uint32_t)RandInt(r, 1, 4000);
    const uint32_t h = (uint32_t)RandInt(r, 1, 3000);
    for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(w >> s));
    for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(h >> s));
    for (int q = 0; q < 9; ++q) b.push_back((uint8_t)q);
    if (k == 3) b[2] = 'X';
    return okay::base64::Encode(b);
}
json::Value ImageBlock(InputRandom& r) {
    json::Value im = json::Value::Obj().Set("type", json::Value::Str("image"));
    if (r.Below(10) != 0) im.Set("source", json::Value::Obj().Set("type", json::Value::Str("base64")).Set("media_type", json::Value::Str("image/png"))
                                              .Set("data", json::Value::Str(PngBase64(r))));
    return im;
}
// A Messages API request body: a system prompt as text or blocks, tools (some deferred), a conversation with command
// answers and pictures, and now and then context editing with its amounts.
json::Value RandomBody(InputRandom& r) {
    json::Value body = json::Value::Obj();
    body.Set("model", json::Value::Str("claude-opus-5-5"));
    const uint32_t sk = r.Below(3);
    if (sk == 0) body.Set("system", json::Value::Str(std::string(r.Below(400), 's')));
    if (sk == 1) body.Set("system", json::Value::Arr().Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(std::string(r.Below(400), 's')))));
    if (r.Below(4) != 0) {
        json::Value tools = json::Value::Arr();
        const uint32_t count = r.Below(7);
        for (uint32_t i = 0; i < count; ++i) {
            json::Value t = json::Value::Obj().Set("name", json::Value::Str("tool_" + std::to_string(i))).Set("description", json::Value::Str(std::string(r.Below(200), 'd')));
            const uint32_t d = r.Below(4);
            if (d == 0) t.Set("defer_loading", json::Value::Boolean(true));
            if (d == 1) t.Set("defer_loading", json::Value::Boolean(false));
            if (d == 2 && r.Below(2) == 0) t.Set("defer_loading", json::Value::Str("yes"));
            tools.Push(t);
        }
        body.Set("tools", tools);
    }
    json::Value msgs = json::Value::Arr();
    const uint32_t count = r.Below(9);
    for (uint32_t k = 0; k < count; ++k) {
        json::Value c = json::Value::Arr();
        const uint32_t blocks = r.Below(4);
        for (uint32_t b = 0; b < blocks; ++b) {
            const uint32_t t = r.Below(6);
            if (t == 0) c.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(std::string(r.Below(300), 't'))));
            else if (t == 1) c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_use")).Set("id", json::Value::Str("t" + std::to_string(k))));
            else if (t == 5) c.Push(ImageBlock(r));
            else {
                json::Value tr = json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str("t" + std::to_string(k)));
                const uint32_t ct = r.Below(4);
                if (ct == 0) tr.Set("content", json::Value::Str(std::string(r.Below(2000), 'r')));
                if (ct >= 2) {
                    json::Value inner = json::Value::Arr();
                    inner.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(std::string(r.Below(2000), 'r'))));
                    const uint32_t pics = r.Below(3);
                    for (uint32_t q = 0; q < pics; ++q) inner.Push(ImageBlock(r));
                    tr.Set("content", inner);
                }
                c.Push(tr);
            }
        }
        json::Value m = json::Value::Obj().Set("role", json::Value::Str(k % 2 ? "assistant" : "user"));
        m.Set("content", r.Below(8) == 0 ? json::Value::Str("text") : c);
        msgs.Push(r.Below(25) == 0 ? json::Value::Num(1) : m);
    }
    if (r.Below(12) != 0) body.Set("messages", msgs);
    if (r.Below(3) != 0) {
        auto amount = [&](const char* type, long long v) {
            json::Value a = json::Value::Obj().Set("type", json::Value::Str(type));
            if (r.Below(12) != 0) a.Set("value", json::Value::Num((double)v));
            return a;
        };
        json::Value e = json::Value::Obj().Set("type", json::Value::Str(Pick(r, {"clear_tool_uses_20250919", "clear_tool_uses_20250919", "clear_thinking_20251015"})));
        const long long trigger = RandInt(r, 0, 3000);
        e.Set("trigger", amount("input_tokens", trigger));
        const long long keep = RandInt(r, 0, 4);
        e.Set("keep", amount("tool_uses", keep));
        const long long least = RandInt(r, 0, 1500);
        e.Set("clear_at_least", amount("input_tokens", least));
        body.Set("context_management", json::Value::Obj().Set("edits", json::Value::Arr().Push(e)));
    }
    return body;
}
// Text that may hold a plan: numbered lines of every kind, "Step N" markers, long items, Markdown bold and headings.
std::string PlanText(InputRandom& r) {
    std::string t;
    const uint32_t lines = r.Below(7);
    for (uint32_t i = 0; i < lines; ++i) {
        if (i) t += "\n";
        t += Pick(r, {"Plan:", "1. Look at the scene", "2) Build the walls", "**3.** Paint **", "  10. Light it\r", "1234. no", "a. no", "Step 2: go",
                      "## Step 12 and on", "step 3", "Step x", "5.", "6)   ", "**Step 4:** next", "Step 1234", "Step ", "  * 7. nested",
                      "\xc3\xa9t\xc3\xa9", ""});
        if (r.Below(10) == 0) t += "8. " + std::string(150, 'w') + "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9";
    }
    if (r.Below(5) == 0) t += "\n";
    return t;
}

}  // namespace

int main() {
    InputRandom rnd(0xa6e7c0de);
    int bad = 0, n = 0, steps = 0, requests = 0, streamedFails = 0, approvals = 0, runsDone = 0, runsFailed = 0, runsStopped = 0, undone = 0, picturesOut = 0;
    for (int session = 0; session < 2400; ++session) {
        const bool plan = rnd.Below(3) == 0;
        std::string settingsText;
        const AgentSettings settings = MakeSettings(rnd, settingsText);
        const std::vector<Command> cmds = MakeCommands(rnd);
        Side cpp, port;
        const uint32_t seed = rnd.Below(1u << 30);
        cpp.rnd = InputRandom(seed);
        port.rnd = InputRandom(seed);
        std::vector<std::string> tools;
        for (const Command& c : cmds) {
            cpp.reg.Add(c);
            port.reg.Add(c);
            tools.push_back(McpServer::ToolName(c.name));
        }
        const std::string tableNotes = rnd.Below(2) == 0 ? std::string(kTableNotes) : std::string();
        if (!tableNotes.empty()) cpp.reg.SetWorldNotes(&TableNotes);
        const int undo0 = rnd.Below(5) == 0 ? -1 : RandInt(rnd, 0, 3);
        cpp.host.undo = port.host.undo = undo0;
        int ids = 1;
        const uint32_t replies = 1 + rnd.Below(8);
        for (uint32_t i = 0; i < replies; ++i) {
            const Reply y = MakeReply(rnd, ids, tools);
            cpp.replies.push_back(y);
            port.replies.push_back(y);
        }
        std::vector<std::string> toolIds;
        const std::string out = ClaudeCodeOutput(rnd, ids, tools, toolIds);
        for (size_t at = 0; at < out.size();) {
            const size_t k = 1 + rnd.Below(60);
            cpp.chunks.push_back(out.substr(at, k));
            at += k;
        }
        port.chunks = cpp.chunks;
        cpp.errText = port.errText = Pick(rnd, {"", "", "Error: not logged in\n", "something broke \n"});
        cpp.exitCode = port.exitCode = RandInt(rnd, 0, 2);
        cpp.procOk = port.procOk = rnd.Below(10) != 0;
        cpp.procError = port.procError = Pick(rnd, {"", "claude: not found"});
        const bool hasGate = plan && rnd.Below(4) != 0;
        const bool hasTransport = rnd.Below(15) != 0;
        const bool hasProcess = rnd.Below(15) != 0;
        const std::string key = rnd.Below(15) == 0 ? std::string() : std::string(kFakeKey);

        std::unique_ptr<Agent> agent;
        if (plan) agent = std::make_unique<Agent>(cpp.reg, cpp.host, settings, hasProcess ? std::unique_ptr<AgentProcess>(new FakeProcess(cpp)) : nullptr,
                                                  hasGate ? &cpp.gate : nullptr);
        else agent = std::make_unique<Agent>(cpp.reg, cpp.host, settings, hasTransport ? std::unique_ptr<AgentTransport>(new FakeTransport(cpp)) : nullptr, key);
        const uint64_t h = okay_debug_agent_new(A_(settingsText), A_(key), plan ? 1 : 0, !plan && hasTransport, plan && hasProcess, hasGate, A_(tableNotes));
        for (const Command& c : cmds) {
            const std::string t = AutomationCommandText(c, [](const json::Value& v) { return v.IsNull() ? std::string() : json::Write(v); });
            okay_debug_agent_add(h, A_(t));
        }
        const uint64_t user = reinterpret_cast<uint64_t>(&port);
        auto check = [&](const char* what) {
            ++n;
            if (!SameTextShown(ViewText(*agent, hasGate ? &cpp.gate : nullptr), PortView(h), what, session)) ++bad;
            ++n;
            if (!SameTextShown(ProgressText(*agent), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_progress(h, PortHook, user, o, room); }),
                               "progress", session)) ++bad;
        };
        const bool hasHistory = rnd.Below(3) == 0;
        if (hasHistory) {   // a chat that goes on from earlier turns
            json::Value hist = json::Value::Arr();
            hist.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", json::Value::Str("Earlier question")));
            if (rnd.Below(3) != 0) {
                json::Value c = json::Value::Arr();
                c.Push(json::Value::Obj().Set("type", json::Value::Str("thinking")).Set("thinking", json::Value::Str("t")));
                c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_use")).Set("id", json::Value::Str("toolu_old")).Set("name", json::Value::Str("log_read")));
                hist.Push(json::Value::Obj().Set("role", json::Value::Str("assistant")).Set("content", c));
                // The answer to that old tool call, as the next user turn.
                auto oldResult = [&](json::Value content) {
                    json::Value tr = json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str("toolu_old"));
                    tr.Set("content", std::move(content));
                    hist.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", json::Value::Arr().Push(tr)));
                };
                const uint32_t old = rnd.Below(4);   // 1 and 2: pictures
                if (old == 0) oldResult(json::Value::Str(std::string(400, 'r')));
                if (old == 1 || old == 2) {   // earlier screenshots: more than are kept, so a follow-up takes the oldest out
                    json::Value inner = json::Value::Arr();
                    inner.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("{\"ok\":true}")));
                    for (int q = 0; q < 5; ++q)
                        inner.Push(json::Value::Obj().Set("type", json::Value::Str("image")).Set("source", json::Value::Obj().Set("type", json::Value::Str("base64"))
                                       .Set("media_type", json::Value::Str("image/png")).Set("data", json::Value::Str("iVBORw0KGgo="))));
                    oldResult(inner);
                }
                if (rnd.Below(2) == 0) {   // Claude's answer after it: the pictures stay in the history, not in the next message
                    json::Value c2 = json::Value::Arr();
                    c2.Push(json::Value::Obj().Set("type", json::Value::Str("thinking")).Set("thinking", json::Value::Str("u")));
                    c2.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("Done.")));
                    hist.Push(json::Value::Obj().Set("role", json::Value::Str("assistant")).Set("content", c2));
                }
            }
            const std::string ht = json::Write(hist);
            agent->SetHistory(hist);
            okay_debug_agent_set_history(h, A_(ht));
        }
        if (plan && rnd.Below(3) == 0) {
            const bool fork = rnd.Below(2) == 0;
            agent->SetResume("sess-old", fork);
            okay_debug_agent_set_resume(h, A_(std::string("sess-old")), fork);
        }
        const std::string task = Pick(rnd, {"Make a small arena with four pillars", "  \n", "Fix the scene \xc3\xa9\n", "What is this?"});
        // With a history, often a follow-up in that chat (its old answers, pictures and thinking are trimmed here).
        const bool followUp = hasHistory && rnd.Below(2) == 0;
        const bool a1 = followUp ? agent->Continue(task) : agent->Start(task);
        port.tag = TagOf(cpp, hasGate ? &cpp.gate : nullptr);
        ++n;
        if (!SameIntShown(a1, followUp ? okay_debug_agent_follow_up(h, PortHook, user, A_(task)) : okay_debug_agent_start(h, PortHook, user, A_(task)), "start", session)) ++bad;
        check("after start");
        const uint32_t actions = 10 + rnd.Below(60);
        for (uint32_t k = 0; k < actions; ++k) {
            const uint32_t w = rnd.Below(40);
            if (w < 30) {
                agent->Tick();
                okay_debug_agent_tick(h, PortHook, user);
            } else if (w < 35) {
                const bool yes = rnd.Below(4) != 0, always = rnd.Below(3) == 0;
                if (agent->state() == Agent::State::WaitingApproval) ++approvals;
                agent->Approve(yes, always);
                okay_debug_agent_approve(h, PortHook, user, yes, always);
            } else if (w == 35) {
                agent->Stop();
                okay_debug_agent_stop(h, PortHook, user);
            } else if (w == 36) {
                const std::string more = Pick(rnd, {"And a light", ""});
                const bool b1 = agent->Continue(more);
                port.tag = TagOf(cpp, hasGate ? &cpp.gate : nullptr);
                ++n;
                if (!SameIntShown(b1, okay_debug_agent_follow_up(h, PortHook, user, A_(more)), "follow up", session)) ++bad;
            } else if (w == 37) {
                const bool b1 = agent->UndoRun();
                if (b1) ++undone;
                ++n;
                if (!SameIntShown(b1, okay_debug_agent_undo_run(h, PortHook, user), "undo run", session)) ++bad;
            } else if (hasGate) {   // the editor's MCP server holds a call of this run for the person
                const std::string cmd = cmds.empty() ? std::string("object.create") : cmds[rnd.Below((uint32_t)cmds.size())].name;
                const std::string plain = "Do " + cmd;
                const int id = cpp.gate.Request(cmd, json::Value::Obj(), plain);
                ++n;
                if (!SameIntShown(id, okay_debug_agent_gate_request(h, A_(cmd), A_(std::string("{}")), A_(plain)), "gate request", session)) ++bad;
                if (rnd.Below(3) == 0) {
                    const bool allow = rnd.Below(2) == 0;
                    cpp.gate.Decide(id, allow);
                    okay_debug_agent_gate_decide(h, id, allow);
                }
            }
            check("step");
        }
        ++n;
        if (!SameIntShown((long long)cpp.sent.size(), (long long)port.sent.size(), "requests sent", session)) ++bad;
        for (size_t i = 0; i < cpp.sent.size() && i < port.sent.size(); ++i) {
            ++n;
            if (!SameTextShown(cpp.sent[i], port.sent[i], "request", session)) ++bad;
        }
        ++n;
        if (!SameIntShown((long long)cpp.argvs.size(), (long long)port.argvs.size(), "processes started", session)) ++bad;
        for (size_t i = 0; i < cpp.argvs.size() && i < port.argvs.size(); ++i) {
            ++n;
            if (!SameTextShown(cpp.argvs[i], port.argvs[i], "command line", session)) ++bad;
        }
        requests += (int)cpp.sent.size();
        steps += (int)agent->steps().size();
        if (agent->state() == Agent::State::Done) ++runsDone;
        if (agent->state() == Agent::State::Failed) ++runsFailed;
        if (agent->state() == Agent::State::Stopped) ++runsStopped;
        if (agent->error().find("stopped the answer") != std::string::npos || agent->error().find("cut off") != std::string::npos) ++streamedFails;
        for (const std::string& l : agent->log()) if (l.find("Old pictures (") != std::string::npos) ++picturesOut;
        okay_debug_agent_free(h);
    }
    ReportCount("agent sessions", n, bad);
    std::printf("requests: %d, steps: %d, approvals: %d, done: %d, failed: %d, stopped: %d, streams cut or stopped: %d, runs undone: %d, turns that took old pictures out: %d\n", requests, steps,
                approvals, runsDone, runsFailed, runsStopped, streamedFails, undone, picturesOut);

    // ---- the pure helpers
    bad = 0;
    n = 0;
    for (int i = 0; i < 3000; ++i) {
        std::string settingsText;
        const AgentSettings settings = MakeSettings(rnd, settingsText);
        const std::vector<Command> cmds = MakeCommands(rnd);
        Registry reg;
        const uint64_t h = okay_debug_agent_new(A_(settingsText), A_(std::string()), 0, true, false, true, A_(std::string()));
        for (const Command& c : cmds) {
            reg.Add(c);
            const std::string t = AutomationCommandText(c, [](const json::Value& v) { return v.IsNull() ? std::string() : json::Write(v); });
            okay_debug_agent_add(h, A_(t));
        }
        // Describe
        const std::string command = Pick(rnd, {"object.create", "transform.set", "object.delete", "object.rename", "object.reparent", "object.duplicate",
                                               "component.add", "component.set", "material.assign", "material.create", "undo.undo", "scene.save", "play.step",
                                               "script.run", "op.thing", "scene.hierarchy", "nothing.here"});
        json::Value p = json::Value::Obj();
        for (const char* k : {"kind", "name", "parent", "position", "object", "objects", "rotation", "scale", "type", "path", "value", "steps", "frames", "language"}) {
            if (rnd.Below(3) != 0) continue;
            const uint32_t t = rnd.Below(9);
            if (t == 0) p.Set(k, json::Value::Str(Pick(rnd, {"cube", "empty", "", "emitter", std::string(100, 'n').c_str()})));
            else if (t == 1) p.Set(k, json::Value::Num(Pick(rnd, {"a", "b"}) == "a" ? 1e-10 : 12345678.5));
            else if (t == 2) p.Set(k, json::Value::Obj().Set("x", json::Value::Num(1)).Set("y", json::Value::Num(-2.25)).Set("z", json::Value::Num(3)));
            else if (t == 3) p.Set(k, json::Value::Obj().Set("x", json::Value::Num(1)).Set("y", json::Value::Num(2)));
            else if (t == 4) { json::Value a = json::Value::Arr(); for (int q = 0; q < RandInt(rnd, 0, 8); ++q) a.Push(json::Value::Num(q)); p.Set(k, a); }
            else if (t == 5) p.Set(k, json::Value::Boolean(rnd.Below(2) == 0));
            else if (t == 6) p.Set(k, json::Value());
            else if (t == 7) p.Set(k, json::Value::Obj().Set("q", json::Value::Str(std::string(90, 'q'))));
            else p.Set(k, json::Value::Str("Pillar \"NE\""));
        }
        const json::Value pv = rnd.Below(10) == 0 ? json::Value::Arr() : p;
        const std::string pj = json::Write(pv);
        ++n;
        if (!SameTextShown(Agent::Describe(reg, command, pv), CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_agent_describe(h, A_(command), A_(pj), o, room);
            }), "describe", i)) ++bad;
        // ClaudeCodeArgs and ToolsJson
        const std::string task = Pick(rnd, {"Make a level", "with\nlines", std::string("nul\0cut", 7).c_str()});
        const std::string tag = Pick(rnd, {"0123456789abcdef01234567", ""});
        const std::string resume = Pick(rnd, {"", "sess-1"});
        const bool fork = rnd.Below(2) == 0;
        std::string want;
        for (const std::string& a : Agent::ClaudeCodeArgs(settings, task, tag, resume, fork)) want += a + "\x1d";
        ++n;
        if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_agent_claude_args(h, A_(task), A_(tag), A_(resume), fork, o, room);
            }), "claude args", i)) ++bad;
        ++n;
        if (!SameTextShown(json::Write(Agent::ToolsJson(reg)), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_tools_json(h, o, room); }),
                           "tools json", i)) ++bad;
        // the gate's rules
        ApprovalGate g;   // a fresh gate on both sides (the sessions above compare a run's gate)
        for (const Command& c : cmds) {
            ++n;
            if (!SameIntShown(g.Needs(c, "t") ? 1 : 0, okay_debug_agent_gate_needs(h, A_(c.name), A_(std::string("t"))) ? 1 : 0, "gate needs", i)) ++bad;
            ++n;
            if (!SameIntShown(g.Offers(c, "t") ? 1 : 0, okay_debug_agent_gate_offers(h, A_(c.name), A_(std::string("t"))) ? 1 : 0, "gate offers", i)) ++bad;
        }
        okay_debug_agent_free(h);
    }
    for (const char* m : {"claude-opus-5-5", "claude-3-haiku", "claude-haiku-4-5-2025", "claude-sonnet-4-5", "claude-sonnet-4-0", "claude-sonnet-4-20250514",
                          "claude-opus-4-0", "claude-opus-4-1", "claude-opus-4-5", "claude-opus-4-6", "claude-sonnet-4-6", "claude-opus-4-7", "x", "",
                          "claude-fable-5-2", "claude-haiku-5-5", "claude-sonnet-5"}) {
        const std::string model = m;
        for (const char* e : {"", "low", "medium", "high", "xhigh", "max"}) {
            const std::string effort = e;
            ++n;
            if (!SameTextShown(Agent::EffortForModel(model, effort), CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_agent_effort(A_(model), A_(effort), o, room);
                }), "effort", 0)) ++bad;
        }
        ++n;
        if (!SameIntShown(Agent::ToolSearchForModel(model), okay_debug_agent_tool_search(A_(model)), "tool search", 0)) ++bad;
        double pi = 0, po = 0;
        AgentPrices(model, pi, po);
        ++n;
        if (!SameTextShown(HexBits(pi) + "\x1f" + HexBits(po), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_prices(A_(model), o, room); }),
                           "prices", 0)) ++bad;
    }
    for (int i = 0; i < 4000; ++i) {
        std::string t;
        const uint32_t len = rnd.Below(60);
        for (uint32_t k = 0; k < len; ++k) t += Pick(rnd, {"a", " ", "\xc3\xa9", "\xe2\x82\xac", "\n"});
        const uint64_t cut = rnd.Below(70);
        ++n;
        if (!SameTextShown(Agent::CutResult(t, cut), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_cut_result(A_(t), cut, o, room); }),
                           "cut result", i)) ++bad;
        const std::string err = Pick(rnd, {"Please LOGIN first", "rate limit hit", "boom", "Not Logged In", "invalid API key", "Authentication failed", ""}) + t;
        ++n;
        if (!SameTextShown(PlanError(err), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_plan_error(A_(err), o, room); }), "plan error", i)) ++bad;
    }
    for (int i = 0; i < 3000; ++i) {
        json::Value msgs = json::Value::Arr();
        const uint32_t count = rnd.Below(8);
        int id = 0;
        for (uint32_t k = 0; k < count; ++k) {
            json::Value c = json::Value::Arr();
            const uint32_t blocks = rnd.Below(4);
            for (uint32_t b = 0; b < blocks; ++b) {
                const uint32_t t = rnd.Below(6);
                if (t == 0) c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_use")).Set("id", json::Value::Str("t" + std::to_string(id++))));
                else if (t == 1 || t == 2)
                    c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str("t" + std::to_string(rnd.Below((uint32_t)id + 1))))
                               .Set("content", json::Value::Str(rnd.Below(5) == 0 ? std::string(Agent::kRemovedResult) : std::string(rnd.Below(200), 'c'))));
                else if (t == 3) c.Push(json::Value::Obj().Set("type", json::Value::Str(Pick(rnd, {"thinking", "redacted_thinking"}))));
                else if (t == 4) c.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("hi")));
                else c.Push(json::Value::Num(1));
            }
            json::Value m = json::Value::Obj().Set("role", json::Value::Str(k % 2 ? "assistant" : "user"));
            m.Set("content", rnd.Below(8) == 0 ? json::Value::Str("text") : c);
            if (rnd.Below(15) == 0) m.object.emplace_back("content", json::Value::Arr().Push(json::Value::Obj().Set("type", json::Value::Str("thinking"))));
            msgs.Push(m);
        }
        const std::string j = json::Write(msgs);
        const long long over = rnd.Below(3) == 0 ? 0 : RandInt(rnd, 1, 300);
        const int keep = RandInt(rnd, -1, 3);
        json::Value t = msgs;
        const bool changed = Agent::TrimOldResults(t, over, keep);
        ++n;
        if (!SameTextShown(std::string(changed ? "1" : "0") + "\x1f" + json::Write(t),
                           CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_trim(A_(j), over, keep, o, room); }), "trim", i)) ++bad;
        ++n;
        if (!SameIntShown(Agent::EstimateTokens(msgs), okay_debug_agent_estimate(A_(j)), "estimate", i)) ++bad;
        json::Value st = msgs;
        const int stripped = Agent::StripThinking(st);
        ++n;
        if (!SameTextShown(std::to_string(stripped) + "\x1f" + json::Write(st), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_strip_thinking(A_(j), o, room); }),
                           "strip thinking", i)) ++bad;
    }
    // DropOldImages: conversations with pictures inside tool results (and things that only look like them).
    int imagesDropped = 0;
    for (int i = 0; i < 3000; ++i) {
        json::Value msgs = rnd.Below(40) == 0 ? json::Value::Obj() : json::Value::Arr();
        const uint32_t count = msgs.IsArray() ? rnd.Below(7) : 0;
        for (uint32_t k = 0; k < count; ++k) {
            json::Value c = json::Value::Arr();
            const uint32_t blocks = rnd.Below(4);
            for (uint32_t b = 0; b < blocks; ++b) {
                json::Value inner = json::Value::Arr();
                const uint32_t parts = rnd.Below(4);
                for (uint32_t q = 0; q < parts; ++q) {
                    const uint32_t t = rnd.Below(8);
                    if (t < 4) inner.Push(json::Value::Obj().Set("type", json::Value::Str("image")).Set("source", json::Value::Obj().Set("data", json::Value::Str("p" + std::to_string(i)))));
                    else if (t == 4) inner.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("{\"ok\":true}")));
                    else if (t == 5) inner.Push(json::Value::Obj().Set("type", json::Value::Num(1)));
                    else if (t == 6) inner.Push(json::Value::Str("image"));
                    else inner.Push(json::Value::Obj().Set("type", json::Value::Str(Agent::kRemovedImage)));
                }
                const uint32_t t = rnd.Below(8);
                if (t < 5) c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("content", inner));
                else if (t == 5) c.Push(json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("content", json::Value::Str("image")));
                else if (t == 6) c.Push(json::Value::Obj().Set("type", json::Value::Str("image")));
                else c.Push(json::Value::Num(2));
            }
            json::Value m = json::Value::Obj().Set("role", json::Value::Str(k % 2 ? "assistant" : "user"));
            if (rnd.Below(10) != 0) m.Set("content", rnd.Below(10) == 0 ? json::Value::Str("image") : c);
            msgs.Push(rnd.Below(20) == 0 ? json::Value::Str("image") : m);
        }
        const std::string j = json::Write(msgs);
        const int keep = RandInt(rnd, -1, 3);
        json::Value t = msgs;
        const int dropped = Agent::DropOldImages(t, keep);
        imagesDropped += dropped;
        ++n;
        if (!SameTextShown(std::to_string(dropped) + "\x1f" + json::Write(t),
                           CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_drop_images(A_(j), keep, o, room); }), "drop images", i)) ++bad;
    }
    std::printf("pictures taken out of conversations: %d\n", imagesDropped);
    // ResultText: answers of every shape, compacted or not, cut, the long texts already sent carried from call to call.
    {
        std::vector<std::size_t> seenCpp;
        std::string seenPort;
        for (int i = 0; i < 6000; ++i) {
            if (rnd.Below(25) == 0) { seenCpp.clear(); seenPort.clear(); }
            Result r = Result::Ok(RandomData(rnd, 0));
            if (rnd.Below(5) == 0) {
                const std::string code = Pick(rnd, {"failed", "refused", "bad_params"});
                const std::string msg = Pick(rnd, {"No.", "It broke \"badly\"."});
                r = Result::Fail(code, msg, rnd.Below(3) == 0 ? RandomData(rnd, 2) : json::Value());
            }
            if (rnd.Below(15) == 0) r = Result::Ok(json::Value());
            const bool compact = rnd.Below(5) != 0, useSeen = rnd.Below(5) != 0;
            const uint32_t mc = rnd.Below(3);
            const uint64_t maxChars = mc == 0 ? 200 : mc == 1 ? 400 : 8000;
            const uint32_t mi = rnd.Below(4);
            const int maxItems = mi == 0 ? 0 : mi == 1 ? 2 : mi == 2 ? 5 : 50;
            const std::string j = W(r);
            const std::string want = Agent::ResultText(r, compact, (std::size_t)maxChars, maxItems, useSeen ? &seenCpp : nullptr);
            const std::string got = CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_agent_result_text(A_(j), compact, maxChars, maxItems, A_(seenPort), useSeen, o, room);
            });
            const size_t f = got.find('\x1f');
            if (f != std::string::npos) seenPort = got.substr(f + 1);
            ++n;
            if (!SameTextShown(want, got.substr(0, f), "result text", i)) ++bad;
        }
    }
    // EstimateRequest: what a request makes Claude read, with pictures by their size and the API's clearing.
    for (int i = 0; i < 4000; ++i) {
        const json::Value body = RandomBody(rnd);
        const std::string j = json::Write(body);
        ++n;
        if (!SameTextShown(StatsText(Agent::EstimateRequest(body)), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_estimate_request(A_(j), o, room); }),
                           "estimate request", i)) ++bad;
    }
    // PlanItems and StepMarker: the progress view's plan and where Claude is in it.
    for (int i = 0; i < 4000; ++i) {
        const std::string t = PlanText(rnd);
        std::string want;
        for (const std::string& x : Agent::PlanItems(t)) want += x + "\x1d";
        ++n;
        if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_plan_items(A_(t), o, room); }), "plan items", i)) ++bad;
        ++n;
        if (!SameIntShown(Agent::StepMarker(t), okay_debug_agent_step_marker(A_(t)), "step marker", i)) ++bad;
    }
    for (const char* m : {"claude-opus-5-5", "claude-3-haiku", "claude-3", "claude-", "", "claude-haiku-4-5", "x-claude-3"}) {
        const std::string model = m;
        ++n;
        if (!SameIntShown(Agent::ContextEditingForModel(model), okay_debug_agent_context_editing(A_(model)), "context editing", 0)) ++bad;
    }
    for (int k = 0; k < 10; ++k) {
        ++n;
        if (!SameTextShown(AgentEventName((AgentEvent::Kind)k), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_event_name(k, o, room); }),
                           "event name", k)) ++bad;
    }
    for (int s = 0; s < 8; ++s) {
        ++n;
        if (!SameTextShown(Agent::StateName((Agent::State)s), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_state_name(s, o, room); }),
                           "state name", s)) ++bad;
    }
    for (const char* b : {"https://gw.example/", "https://gw.example", "///", ""}) {
        const std::string base = b;
        std::string want = kAnthropicMessagesUrl;
        {
            std::string x = base;
            while (!x.empty() && x.back() == '/') x.pop_back();
            if (!x.empty()) want = x + "/v1/messages";
        }
        (void)want;
        // DefaultAgentEndpoint reads ANTHROPIC_BASE_URL: set it for the C++ side only while asking
#ifdef _WIN32
        _putenv_s("ANTHROPIC_BASE_URL", base.c_str());
#else
        setenv("ANTHROPIC_BASE_URL", base.c_str(), 1);
#endif
        const std::string got = DefaultAgentEndpoint();
#ifdef _WIN32
        _putenv_s("ANTHROPIC_BASE_URL", "");
#else
        unsetenv("ANTHROPIC_BASE_URL");
#endif
        ++n;
        if (!SameTextShown(got, CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_agent_endpoint(!base.empty(), A_(base), o, room); }), "endpoint", 0)) ++bad;
    }
    ReportCount("helpers", n, bad);

    if (TimingWanted()) {
        InputRandom tr(5);
        std::string settingsText;
        AgentSettings settings = MakeSettings(tr, settingsText);
        const std::vector<Command> cmds = MakeCommands(tr);
        Registry reg;
        const uint64_t h = okay_debug_agent_new(A_(settingsText), A_(std::string(kFakeKey)), 0, true, false, false, A_(std::string()));
        for (const Command& c : cmds) {
            reg.Add(c);
            const std::string t = AutomationCommandText(c, [](const json::Value& v) { return v.IsNull() ? std::string() : json::Write(v); });
            okay_debug_agent_add(h, A_(t));
        }
        const json::Value p = json::Value::Obj().Set("name", json::Value::Str("Box")).Set("position", json::Value::Obj().Set("x", json::Value::Num(1)).Set("y", json::Value::Num(2)));
        const std::string pj = json::Write(p);
        std::string room(4096, '\0');
        const double cs = BestSeconds([&] { for (int k = 0; k < 2000; ++k) (void)Agent::Describe(reg, "object.create", p); });
        const double os = BestSeconds([&] {
            for (int k = 0; k < 2000; ++k)
                okay_debug_agent_describe(h, A_(std::string("object.create")), A_(pj), reinterpret_cast<uint8_t*>(&room[0]), room.size());
        });
        TimingLine("describe", cs, os, 2000, "call");
        okay_debug_agent_free(h);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
