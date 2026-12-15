// okay mcp / okay automation: the engine's automation commands (okay/Automation/Automation.hpp) from outside.
//   okay [--project P] mcp [--scene S] [--editor | --headless]
//       An MCP server on stdin / stdout (one JSON-RPC message per line), for an AI agent that starts it. It finds the
//       running editor whose View > Automation Link is on by itself (the link file names it and its project) and passes
//       every message to it (the agent works on what the person sees), so one `okay mcp` entry serves every project.
//       With no editor open it says so plainly and ends; with --project (and no editor on that project), or with
//       --headless, it loads the project with no window and serves it itself.
//   okay agent "<task>" [--scene S] [--model M] [--max-steps N] [--max-cost USD] [--ask] [--allow-scripts] [--save]
//       The AI agent (okay/Automation/Agent.hpp) on a windowless host: Claude plans the task and does it with the same
//       commands; the step log goes to stderr, the outcome (JSON with --json) to stdout. For CI-style runs.
//   okay automation list [prefix] [--json] | describe <command> | call <command> [JSON] [--scene S] |
//                   run <file.jsonl | -> [--scene S] | link [--seconds N]
//       The same commands for scripts and tests: list them, describe one, run one, run a list of them in order, or keep
//       a windowless host with the automation link on (okay mcp then talks to it as to a running editor).
// The headless host is the editor's own EditorState with no window (editor/AutomationEditor.hpp: EditorHost), so a
// command does here exactly what it does in the editor. This file is built into the okay program only (it needs the
// editor's state, which the editor itself links once); okay_cli_lib reaches it through AutomationEntry(). Our own code.
#include "Cli.hpp"
#include "CliInternal.hpp"

#include "AutomationEditor.hpp"   // editor/: EditorHost and the editor's commands
#include "okay/Automation/Agent.hpp"
#include "okay/Automation/Link.hpp"
#include "okay/Automation/Mcp.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::NapMs: a short sleep without <thread> (rule 21a)

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <sys/select.h>
#  include <unistd.h>
#endif

#include <cctype>
#include <chrono>
#include <set>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>

namespace okaycli {

void AddAutomationCommands(okay::automation::Registry& r);   // AutomationCli.cpp

namespace {

using okay::json::Value;

/// The project and scene loaded into a windowless EditorState.
struct Headless {
    okay::editor::EditorState ed;
    std::unique_ptr<oked::automation::EditorHost> host;
    std::string note;
};

bool OpenHeadless(Headless& h, const std::string& project, const std::string& scene, const Io& io, bool loadScene = true) {
    okay::automation::InstallLogRing();
    oked::automation::RegisterEditorCommands();
    okay::automation::AddProvider("cli", &AddAutomationCommands);
    const std::string root = FindProjectRoot(project.empty() ? "." : project);
    if (!root.empty()) h.ed.setProjectDir(root);
    std::string start = loadScene ? scene : std::string();
    if (loadScene && start.empty() && !root.empty()) start = MainScene(root);
    if (!start.empty()) {
        std::string path = start;
        std::error_code ec;
        if (!std::filesystem::exists(std::filesystem::u8path(path), ec) && !root.empty()) {
            for (const char* sub : {"/", "/Assets/"})
                if (std::filesystem::exists(std::filesystem::u8path(root + sub + start), ec)) { path = root + sub + start; break; }
        }
        std::string err;
        if (!h.ed.Load(path, &err)) { io.Warn("The scene " + start + " could not be opened: " + err); return false; }
    }
    h.host = std::make_unique<oked::automation::EditorHost>(h.ed, "headless");
    h.note = root.empty() ? std::string("no project") : "project " + root;
    if (!h.ed.path().empty()) h.note += ", scene " + h.ed.path();
    return true;
}

/// While it lives the engine log goes to the log ring only: stdout carries the protocol or the JSON answer.
struct LogOffConsole {
    bool was;
    LogOffConsole() : was(okay::Log::console) { okay::Log::console = false; }
    ~LogOffConsole() { okay::Log::console = was; }
};

/// True when `line` is a JSON-RPC message the other side answers (a request, or a batch with one; text that is not JSON
/// is answered with a parse error).
bool ExpectsAnswer(const std::string& line) {
    Value v;
    if (!okay::json::Parse(line, v)) return true;
    auto one = [](const Value& m) { return m.IsObject() && m.Get("method") && m.Get("id"); };
    if (v.IsArray()) { for (const Value& m : v.array) if (one(m)) return true; return v.array.empty(); }
    if (v.IsObject() && !v.Get("method")) return !(v.Get("result") || v.Get("error"));   // an invalid request is answered
    return one(v);
}

/// The ids a message asked about, for the errors a lost link answers with.
std::vector<Value> RequestIds(const std::string& line) {
    std::vector<Value> ids;
    Value v;
    if (!okay::json::Parse(line, v)) return ids;
    auto one = [&](const Value& m) { if (m.IsObject() && m.Get("method") && m.Get("id")) ids.push_back(*m.Get("id")); };
    if (v.IsArray()) for (const Value& m : v.array) one(m); else one(v);
    return ids;
}

/// Standard input read by us, a line at a time, without waiting when nothing has come (std::cin cannot say that: its
/// stdio buffer may hold lines that select() no longer sees). POSIX: select + read on descriptor 0; Windows: a pipe's
/// waiting bytes (PeekNamedPipe) + ReadFile, a console's handle state; a file is read at once.
struct StdinLines {
    std::string buf;
    bool eof = false;
    /// 1 = a line, 0 = none within `waitMs` (-1 = wait as long as it takes), -1 = the input ended.
    int Next(std::string& line, int waitMs) {
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            const std::size_t nl = buf.find('\n');
            if (nl != std::string::npos) { line = buf.substr(0, nl); buf.erase(0, nl + 1); return 1; }
            if (eof) {
                if (buf.empty()) return -1;
                line.swap(buf);
                buf.clear();
                return 1;
            }
            const int left = waitMs < 0 ? 200 : waitMs - (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            if (waitMs >= 0 && left < 0) return 0;
            Fill(left < 0 ? 0 : left);
            if (waitMs >= 0 && buf.find('\n') == std::string::npos && !eof &&
                std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(waitMs)) return 0;
        }
    }

private:
    void Fill(int ms) {
        char chunk[65536];
#if defined(_WIN32)
        HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        const DWORD type = GetFileType(h);
        DWORD n = 0;
        if (type == FILE_TYPE_PIPE) {
            const auto start = std::chrono::steady_clock::now();
            for (;;) {
                DWORD avail = 0;
                if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) { eof = true; return; }   // closed
                if (avail > 0) break;
                if (std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(ms)) return;
                okay::account::detail::NapMs(1);
            }
        } else if (type == FILE_TYPE_CHAR && WaitForSingleObject(h, (DWORD)ms) != WAIT_OBJECT_0) {
            return;
        }
        if (!ReadFile(h, chunk, (DWORD)sizeof chunk, &n, nullptr) || n == 0) { eof = true; return; }
        buf.append(chunk, n);
#else
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(0, &rd);
        timeval tv{ms / 1000, (ms % 1000) * 1000};
        if (::select(1, &rd, nullptr, nullptr, &tv) <= 0) return;
        const ssize_t n = ::read(0, chunk, sizeof chunk);
        if (n <= 0) { eof = true; return; }
        buf.append(chunk, (std::size_t)n);
#endif
    }
};

/// okay mcp in front of a running editor: lines go both ways at once. What the agent sends goes to the editor; what the
/// editor sends (answers, and progress notifications and late answers of long commands) goes to the agent, so a
/// cancellation reaches the editor while a job runs.
int Bridge(okay::automation::LinkClient& link) {
    std::set<std::string> waiting;   // ids of requests not answered yet (to answer them if the editor goes away)
    bool inputOpen = true;
    StdinLines input;
    std::string line;
    for (;;) {
        const int got = inputOpen ? input.Next(line, waiting.empty() ? 50 : 0) : 0;
        if (got != 0) {
            if (got < 0) inputOpen = false;
            else {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.find_first_not_of(" \t") != std::string::npos) {
                    for (const Value& id : RequestIds(line)) waiting.insert(okay::json::Write(id));
                    {   // a cancelled request is never answered (MCP): stop waiting for it
                        Value n;
                        if (okay::json::Parse(line, n) && n.IsObject() && n.Get("method") && n.Get("method")->IsString() &&
                            n.Get("method")->string == "notifications/cancelled")
                            if (const Value* prm = n.Get("params")) if (const Value* rid = prm->Get("requestId")) waiting.erase(okay::json::Write(*rid));
                    }
                    if (ExpectsAnswer(line) && RequestIds(line).empty()) waiting.insert("null");   // a malformed request is answered with id null
                    if (!link.Send(line)) {
                        for (const Value& id : RequestIds(line)) waiting.insert(okay::json::Write(id));
                        break;
                    }
                }
            }
        }
        if (!inputOpen && waiting.empty()) return 0;
        std::string reply;
        bool closed = false;
        while (link.Receive(reply, 0, {}, &closed)) {
            std::cout << reply << '\n';
            Value v;
            if (okay::json::Parse(reply, v)) {
                auto done = [&](const Value& m) { if (m.IsObject() && !m.Get("method")) if (const Value* id = m.Get("id")) waiting.erase(okay::json::Write(*id)); };
                if (v.IsArray()) for (const Value& m : v.array) done(m); else done(v);
            }
        }
        std::cout.flush();
        if (closed || !link.Connected()) break;
    }
    // The editor went away: answer what was asked, say so, and end (the agent starts okay mcp again).
    for (const std::string& idText : waiting) {
        Value id;
        okay::json::Parse(idText, id);
        Value e = Value::Obj().Set("code", Value::Num(-32603)).Set("message", Value::Str("The editor closed its automation link."));
        std::cout << okay::json::Write(Value::Obj().Set("jsonrpc", Value::Str("2.0")).Set("id", id).Set("error", std::move(e))) << '\n';
    }
    std::cout.flush();
    std::cerr << "okay mcp: the editor closed its automation link.\n";
    return 1;
}

/// The same folder (both made absolute and normal; case is ignored on Windows).
bool SameFolder(const std::string& a, const std::string& b) {
    std::error_code ec;
    auto norm = [&](const std::string& p) {
        std::string s = std::filesystem::weakly_canonical(std::filesystem::absolute(std::filesystem::u8path(p), ec), ec).lexically_normal().generic_u8string();
        while (s.size() > 1 && s.back() == '/') s.pop_back();
#if defined(_WIN32)
        for (char& c : s) c = (char)std::tolower((unsigned char)c);
#endif
        return s;
    };
    return norm(a) == norm(b);
}

int CmdMcp(const std::vector<std::string>& args, const std::string& project, const Io& io) {
    okay::CommandLine cl;
    cl.Value("scene", "S", "The scene to open (default: the project's start scene).");
    cl.Flag("editor", "Only talk to a running editor (fail when none has its automation link on).");
    cl.Flag("headless", "Never talk to a running editor: load the project with no window.");
    cl.Value("session-tag", "T", "Tell the editor this connection belongs to the AI agent's run T (its approval gate asks for it).");
    if (!detail::ParseArgs(cl, args, "mcp", io)) return 2;
    if (cl.Has("help")) { io.Say(HelpText("mcp")); return 0; }
    if (cl.Has("editor") && cl.Has("headless")) { io.Warn("Choose --editor or --headless, not both."); return 2; }
    // With no --project, the open editor is found by itself (its link file names it and its project), so one entry in an
    // agent's settings (okay mcp) serves every project.
    std::string why;
    if (!cl.Has("headless")) {
        okay::automation::LinkInfo info;
        if (okay::automation::ReadLinkInfo(okay::automation::LinkInfoPath(), info, &why)) {
            const bool other = !project.empty() && !info.project.empty() && !SameFolder(project, info.project) && !cl.Has("editor");
            if (other) {
                std::cerr << "okay mcp: the open editor has another project (" << info.project << "); working on " << project << " without it.\n";
            } else {
                okay::automation::LinkClient link;
                if (link.Connect(info.port, info.token, &why)) {
                    if (cl.Has("session-tag"))   // the AI agent's Claude Code run: the editor asks the person before this run's changes
                        link.Send(okay::json::Write(Value::Obj().Set("jsonrpc", Value::Str("2.0")).Set("method", Value::Str("notifications/okay/session"))
                                                        .Set("params", Value::Obj().Set("tag", Value::Str(cl.Get("session-tag"))))));
                    std::cerr << "okay mcp: talking to the running editor" << (info.project.empty() ? std::string() : " (project " + info.project + ")") << ".\n";
                    return Bridge(link);
                }
                why = "The editor that wrote " + okay::automation::LinkInfoPath() + " does not answer (it may have closed): " + why;
            }
        } else {
            why = "No OkaySpace editor is open with its Automation Link on.";
        }
        if (cl.Has("editor")) { io.Warn("okay mcp --editor: " + why + " Open the editor and turn on View > Automation Link."); return 1; }
        if (project.empty()) {
            // Nothing to work on: say so plainly (an agent shows this to the person).
            io.Warn("okay mcp: " + why + " Open your project in the OkaySpace editor and turn on View > Automation Link "
                    "(View > Automation Link > Connect to Claude sets this up), or run okay --project <folder> mcp to work on a project without the editor.");
            return 1;
        }
    }
    LogOffConsole quiet;
    Headless h;
    if (!OpenHeadless(h, project, cl.Get("scene"), io)) return 1;
    okay::automation::McpOptions o;
    o.serverVersion = EngineVersion();
    okay::automation::McpServer server(okay::automation::Commands(), *h.host, o);
    std::cerr << "okay mcp: headless, " << h.note << ", " << okay::automation::Commands().Size() << " commands.\n";
    StdinLines input;
    return okay::automation::ServeLines(server, [&input](std::string& line, int waitMs) { return input.Next(line, waitMs); }, std::cout);
}

/// okay agent: the AI agent on a windowless host, for scripts and CI.
int CmdAgent(const std::vector<std::string>& args, const std::string& project, const Io& io) {
    okay::CommandLine cl;
    cl.Value("scene", "S", "The scene to open (default: the project's start scene).");
    cl.Value("model", "M", "The Claude model (default: the newest).");
    cl.Value("max-steps", "N", "Stop after this many commands (default 40).");
    cl.Value("max-tokens", "N", "Stop after this many tokens (default 600000).");
    cl.Value("max-cost", "USD", "Stop at this estimated cost in US dollars (default 3).");
    cl.Value("endpoint", "URL", "Send the requests to this address instead of the Anthropic API (a test server).");
    cl.Flag("ask", "Ask y/n on the terminal before each step that changes something.");
    cl.Flag("allow-scripts", "Let script.run go without asking.");
    cl.Flag("save", "Save the scene at the end.");
    cl.Flag("json", "Print the outcome as JSON.");
    if (!detail::ParseArgs(cl, args, "agent", io)) return 2;
    if (cl.Has("help")) { io.Say(HelpText("agent")); return 0; }
    std::string task;
    for (const std::string& w : cl.Positionals()) task += (task.empty() ? "" : " ") + w;
    if (task.empty()) { io.Warn("Say what to do: okay --project <folder> agent \"add a red cube on the ground\""); return 2; }
    std::string source;
    const std::string key = okay::automation::AgentApiKey(&source);
    if (key.empty()) {
        io.Warn("okay agent needs an Anthropic API key: set ANTHROPIC_API_KEY, or save one in the editor (View > Automation Link > AI Agent). "
                "Claude Desktop and Claude Code can also work in the editor without a key here, through okay mcp.");
        return 1;
    }
    LogOffConsole quiet;
    Headless h;
    if (!OpenHeadless(h, project, cl.Get("scene"), io)) return 1;
    okay::automation::AgentSettings st;
    if (cl.Has("model")) st.model = cl.Get("model");
    if (cl.Has("endpoint")) st.endpoint = cl.Get("endpoint");
    st.maxSteps = cl.GetInt("max-steps", st.maxSteps);
    if (cl.Has("max-tokens")) st.maxTokens = std::stoll(cl.Get("max-tokens"));
    st.maxCostUsd = cl.GetFloat("max-cost", (float)st.maxCostUsd);
    st.askFirst = cl.Has("ask");
    st.allowScripts = cl.Has("allow-scripts");
    okay::automation::Agent agent(okay::automation::Commands(), *h.host, st, okay::automation::MakeHttpAgentTransport(), key);
    std::cerr << "okay agent: " << h.note << ", model " << st.model << ", key from " << source << ".\n";
    if (!agent.Start(task)) { io.Warn("okay agent: " + agent.error()); return 1; }
    std::size_t shown = 0;
    while (agent.Running()) {
        agent.Tick();
        for (; shown < agent.log().size(); ++shown) std::cerr << agent.log()[shown] << "\n";
        if (const okay::automation::AgentStep* w = agent.WaitingStep()) {
            std::cerr << "Allow step " << w->index << " (" << w->command << ")? [y/n/a(lways)] " << std::flush;
            std::string answer;
            if (!std::getline(std::cin, answer)) { agent.Stop(); break; }
            const char c = answer.empty() ? 'n' : (char)std::tolower((unsigned char)answer[0]);
            agent.Approve(c == 'y' || c == 'a', c == 'a');
            continue;
        }
        okay::account::detail::NapMs(5);
    }
    for (; shown < agent.log().size(); ++shown) std::cerr << agent.log()[shown] << "\n";
    if (!agent.TokenReport().empty()) std::cerr << agent.TokenReport() << "\n";   // where the tokens went
    bool saved = false;
    if (cl.Has("save") && agent.state() == okay::automation::Agent::State::Done) {
        const okay::automation::Result r = okay::automation::Commands().Run(*h.host, "scene.save", Value::Obj());
        saved = r.ok;
        if (!r.ok) io.Warn("okay agent: the scene was not saved: " + r.error.message);
    }
    const bool ok = agent.state() == okay::automation::Agent::State::Done;
    if (cl.Has("json")) {
        Value steps = Value::Arr();
        for (const auto& s : agent.steps()) steps.Push(Value::Obj().Set("command", Value::Str(s.command)).Set("params", s.params).Set("result", s.result.ToJson()));
        io.Say(okay::json::Write(Value::Obj().Set("state", Value::Str(okay::automation::Agent::StateName(agent.state())))
                                     .Set("plan", Value::Str(agent.plan())).Set("summary", Value::Str(agent.finalText()))
                                     .Set("error", Value::Str(agent.error())).Set("steps", std::move(steps))
                                     .Set("tokens", Value::Num((double)agent.tokensUsed())).Set("costUsd", Value::Num(agent.costUsd()))
                                     .Set("saved", Value::Boolean(saved))));
    } else {
        io.Say(ok ? agent.finalText() : "The agent " + std::string(okay::automation::Agent::StateName(agent.state())) + ": " + agent.error());
    }
    return ok ? 0 : 1;
}

int CmdAutomation(const std::vector<std::string>& args, const std::string& project, const Io& io) {
    const std::string sub = args.empty() ? std::string() : args[0];
    const std::vector<std::string> rest(args.begin() + (args.empty() ? 0 : 1), args.end());
    okay::CommandLine cl;
    cl.Flag("json", "Print JSON.");
    cl.Value("scene", "S", "The scene to open first (default: the project's start scene).");
    cl.Value("seconds", "N", "link: stop after this many seconds (default: run until stopped).");
    if (sub.empty() || sub == "--help" || sub == "-h") { io.Say(HelpText("automation")); return sub.empty() ? 2 : 0; }
    if (!detail::ParseArgs(cl, rest, "automation " + sub, io)) return 2;
    if (cl.Has("help")) { io.Say(HelpText("automation " + sub)); return 0; }
    const std::vector<std::string>& words = cl.Positionals();
    LogOffConsole quiet;
    Headless h;
    // list and describe need no scene; call and run open the project's.
    const bool runs = sub == "call" || sub == "run" || sub == "link";
    if (!OpenHeadless(h, project, cl.Get("scene"), io, runs)) return 1;
    const okay::automation::Registry& reg = okay::automation::Commands();
    if (sub == "list") {
        const std::string prefix = words.empty() ? std::string() : words[0];
        if (cl.Has("json")) {
            Value all = Value::Arr();
            for (const auto* c : reg.List(prefix)) all.Push(okay::automation::Registry::Describe(*c));
            io.Say(okay::json::Write(Value::Obj().Set("count", Value::Num((double)all.array.size())).Set("commands", std::move(all))));
        } else {
            for (const auto* c : reg.List(prefix)) io.Say(detail::Pad(c->name, 26) + " " + c->summary);
            io.Say(std::to_string(reg.List(prefix).size()) + " commands. okay automation describe <command> gives its parameters.");
        }
        return 0;
    }
    if (sub == "describe") {
        if (words.empty()) { io.Warn("Name the command: okay automation describe scene.hierarchy"); return 2; }
        const auto* c = reg.Find(words[0]);
        if (!c) { io.Warn("There is no command called " + words[0] + " (okay automation list)."); return 1; }
        io.Say(okay::json::Write(okay::automation::Registry::Describe(*c)));
        return 0;
    }
    auto runOne = [&](const std::string& name, const Value& params) {
        okay::automation::RunOptions ro;
        ro.caller = "cli";
        const okay::automation::Result r = reg.Run(*h.host, name, params, ro);
        io.Say(okay::json::Write(r.ToJson()));
        return r.ok;
    };
    if (sub == "call") {
        if (words.empty()) { io.Warn("Name the command: okay automation call scene.hierarchy '{\"depth\":1}'"); return 2; }
        Value params;
        if (words.size() > 1) {
            std::string why;
            if (!okay::json::Parse(words[1], params, &why)) { io.Warn("The parameters are not JSON: " + why); return 2; }
        }
        return runOne(words[0], params) ? 0 : 1;
    }
    if (sub == "run") {
        // One command per line: {"command": "...", "params": {...}}. Every answer is printed; the exit code is 1 when any failed.
        if (words.empty()) { io.Warn("Name a file of commands (one JSON object per line), or - for standard input."); return 2; }
        std::unique_ptr<std::istream> file;
        std::istream* in = &std::cin;
        if (words[0] != "-") {
            file = std::make_unique<std::ifstream>(std::filesystem::u8path(words[0]));
            if (!*file) { io.Warn("The file " + words[0] + " cannot be read."); return 1; }
            in = file.get();
        }
        bool all = true;
        std::string line;
        while (std::getline(*in, line)) {
            if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
            Value v;
            std::string why;
            const Value* name = nullptr;
            if (!okay::json::Parse(line, v, &why) || !(name = v.Get("command")) || !name->IsString()) {
                io.Say(okay::json::Write(okay::automation::Result::Fail(okay::automation::code::InvalidParams, "A line must be {\"command\": ..., \"params\": {...}}" + (why.empty() ? std::string() : ": " + why)).ToJson()));
                all = false;
                continue;
            }
            const Value* p = v.Get("params");
            if (!runOne(name->string, p ? *p : Value())) all = false;
        }
        return all ? 0 : 1;
    }
    if (sub == "link") {
        // A windowless host with the automation link on, as the editor's View > Automation Link: several okay mcp
        // processes (or agents) then share one scene. Runs until stopped, or for --seconds.
        const double seconds = cl.GetFloat("seconds", 0.0f);
        if (!oked::automation::LinkPoll(h.ed, true, "headless")) { io.Warn(oked::automation::LinkStatus()); return 1; }
        io.Say(okay::json::Write(Value::Obj().Set("link", Value::Str(okay::automation::LinkInfoPath())).Set("status", Value::Str(oked::automation::LinkStatus()))));
        const auto start = std::chrono::steady_clock::now();
        while (seconds <= 0.0 || std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds) {
            oked::automation::LinkPoll(h.ed, true, "headless");
            okay::account::detail::NapMs(2);
        }
        oked::automation::LinkShutdown();
        return 0;
    }
    io.Warn("okay automation has no " + sub + " (list, describe, call, run, link).");
    return 2;
}

} // namespace

int AutomationMain(const std::vector<std::string>& args, const std::string& project, const Io& io) {
    if (args.empty()) return 2;
    if (detail::RunningInsideHost()) {
        io.Warn("okay " + args[0] + " runs from a terminal. Inside the editor, turn on View > Automation Link instead.");
        return 1;
    }
    const std::vector<std::string> rest(args.begin() + 1, args.end());
    if (args[0] == "mcp") return CmdMcp(rest, project, io);
    if (args[0] == "agent") return CmdAgent(rest, project, io);
    return CmdAutomation(rest, project, io);
}

} // namespace okaycli
