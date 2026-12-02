// Automation commands that are okay command-line commands: the project, its files and assets, checks and builds
// (project.*, scene.list / scene.check, script.check, vs.list / vs.check, asset.*, build.*, cli.run). Each one runs the
// command line's own code in this process (okaycli::Main, the same as the editor's Command Line panel) with its --json
// output, and hands that back as the command's data, so the files are found, imported and checked exactly as `okay`
// and the editor do; nothing here reads a project file itself. Our own code.
#include "Cli.hpp"
#include "CliInternal.hpp"

#include "okay/Automation/Automation.hpp"
#include "okay/Core/Jobs.hpp"           // EngineJobs: build.run's worker
#include "okay/Debug/DebugUtil.hpp"     // SpinLock (rule 21a: no <mutex>)

#include <algorithm>
#include <atomic>
#include <memory>

namespace okaycli {

using okay::automation::Call;
using okay::automation::Command;
using okay::automation::Param;
using okay::automation::ParamType;
using okay::automation::Registry;
using okay::automation::Result;
using okay::json::Value;
namespace code = okay::automation::code;
namespace flag = okay::automation::flag;

namespace {

Value Lines(const std::string& text) {
    Value a = Value::Arr();
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t e = text.find('\n', at);
        if (e == std::string::npos) e = text.size();
        if (e > at) a.Push(Value::Str(text.substr(at, e - at)));
        at = e + 1;
    }
    return a;
}

/// What an okay command printed, as a command's answer: its JSON when it printed JSON, else its lines. `problemsOk`: exit
/// code 1 means "the check found problems", still an answer.
Result CliResult(const std::vector<std::string>& args, int exitCode, const std::string& out, const std::string& err, bool problemsOk) {
    Value data = Value::Obj();
    data.Set("exitCode", Value::Num(exitCode));
    Value parsed;
    const bool isJson = !out.empty() && (out[0] == '{' || out[0] == '[') && okay::json::Parse(out, parsed);
    data.Set("output", isJson ? parsed : Lines(out));
    if (!err.empty()) data.Set("messages", Lines(err));
    if (exitCode == 0 || (problemsOk && exitCode == 1)) return Result::Ok(std::move(data));
    std::string why = err.empty() ? out : err;
    while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
    const std::string word = args.size() > 2 ? args[2] : std::string("command");
    return Result::Fail(code::Failed, why.empty() ? "okay " + word + " did not work (exit code " + std::to_string(exitCode) + ")." : why, std::move(data));
}

/// Run `okay --project <dir> <args>` in this process and turn what it printed into the command's answer.
Result RunCli(Call& c, std::vector<std::string> args, bool problemsOk) {
    const std::string project = c.host().projectDir();
    if (project.empty()) return Result::Fail(code::Unavailable, "No project is open (start okay mcp inside a project, or pass --project).");
    std::string out, err;
    Io io;
    io.out = &out;
    io.err = &err;
    args.insert(args.begin(), {"--project", project});
    int exitCode = 2;
    try {
        exitCode = Main(args, io);
    } catch (const Cancelled&) {
        return Result::Fail(code::Failed, "The command was stopped.");
    }
    return CliResult(args, exitCode, out, err, problemsOk);
}

/// A long okay command (build.run) as a job: okaycli::Main runs on a worker of the engine's job system (EngineJobs), its
/// messages come back line by line as the job's progress, and job.cancel / MCP cancellation set Io::cancel, which stops
/// the command at its next message. The editor's frame never waits for it.
class CliJob : public okay::automation::Job {
public:
    CliJob(std::vector<std::string> args, bool problemsOk) : m_args(std::move(args)), m_problemsOk(problemsOk), m_s(std::make_shared<Shared>()) {}
    bool Step(okay::automation::Host&, okay::automation::JobInfo& info) override {
        if (!m_started) {
            m_started = true;
            std::shared_ptr<Shared> s = m_s;
            const std::vector<std::string> args = m_args;
            m_handle = okay::EngineJobs().Submit([s, args] {
                Io io;
                io.cancel = &s->cancel;
                io.sink = [s](const std::string& text, bool problem) {
                    okay::debugutil::SpinGuard hold(s->lock);
                    (problem ? s->err : s->out) += text;
                    s->fresh.push_back(text);
                };
                int code = 2;
                try {
                    code = Main(args, io);
                } catch (const Cancelled&) {
                    s->cancelled = true;
                } catch (const std::exception& ex) {
                    okay::debugutil::SpinGuard hold(s->lock);
                    s->err += std::string("okay stopped: ") + ex.what() + "\n";
                }
                s->exitCode = code;
                s->done.store(true);
            }, okay::JobOptions{okay::JobPriority::Low, "automation " + (args.size() > 2 ? args[2] : std::string("okay"))});
            info.Report(0, 0, "okay " + (m_args.size() > 2 ? m_args[2] : std::string()) + " started");
            return false;
        }
        std::vector<std::string> lines;
        {
            okay::debugutil::SpinGuard hold(m_s->lock);
            lines.swap(m_s->fresh);
        }
        for (std::string& l : lines) {
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            info.Note(l);
            info.Report(info.progress + 1.0);   // a line of output is a step forward (the total is not known)
        }
        if (info.cancelRequested) m_s->cancel.store(true);
        if (!m_s->done.load()) return false;
        if (m_s->cancelled) { info.result = Result::Fail(okay::automation::code::Cancelled, "okay " + m_args[2] + " was stopped."); return true; }
        std::string out, err;
        {
            okay::debugutil::SpinGuard hold(m_s->lock);
            out = m_s->out;
            err = m_s->err;
        }
        info.result = CliResult(m_args, m_s->exitCode, out, err, m_problemsOk);
        return true;
    }
    void Cancel() override { m_s->cancel.store(true); }
    ~CliJob() override {
        // A job dropped while its worker runs (the host closing): stop the command and wait for the worker, which holds
        // only the shared state, so nothing it touches goes away under it.
        if (m_started && !m_s->done.load()) { m_s->cancel.store(true); okay::EngineJobs().WaitFor(m_handle, 30.0); }
    }

private:
    struct Shared {
        okay::debugutil::SpinLock lock;
        std::string out, err;
        std::vector<std::string> fresh;
        std::atomic<bool> cancel{false};
        std::atomic<bool> done{false};
        bool cancelled = false;
        int exitCode = 2;
    };
    std::vector<std::string> m_args;
    bool m_problemsOk;
    std::shared_ptr<Shared> m_s;
    bool m_started = false;
    okay::JobHandle m_handle;
};

/// Run an okay command as a job (CliJob): in the background when the caller allows it, else to its end here.
Result RunCliJob(Call& c, std::vector<std::string> args, bool problemsOk) {
    const std::string project = c.host().projectDir();
    if (project.empty()) return Result::Fail(code::Unavailable, "No project is open (start okay mcp inside a project, or pass --project).");
    args.insert(args.begin(), {"--project", project});
    return c.StartJob(std::make_unique<CliJob>(std::move(args), problemsOk));
}

std::vector<std::string> Strings(Call& c, const char* name) {
    std::vector<std::string> v;
    if (const Value* a = c.Get(name)) for (const Value& x : a->array) if (x.IsString()) v.push_back(x.string);
    return v;
}

Command Cmd(const char* name, const char* summary, std::vector<Param> params, const char* result, unsigned flags,
            okay::automation::Handler h) {
    return okay::automation::MakeCommand(name, summary, std::move(params), result, flags, std::move(h), {code::Unavailable, code::Failed});
}

} // namespace

void AddAutomationCommands(Registry& r) {
    r.Add(Cmd("project.info", "The project's name, folder, engine version, game version and scenes (okay project info).",
              {}, "{exitCode, output: {name, folder, engineVersion, ...}}", 0, [](Call& c) { return RunCli(c, {"project", "info", "--json"}, false); }));
    r.Add(Cmd("project.settings", "List the project's settings (project.okayproj), read one, or change one (okay project settings).",
              {okay::automation::Arg("key", ParamType::String, "The setting to read or change."), okay::automation::Arg("value", ParamType::String, "Its new value (changes it).")},
              "{exitCode, output: [lines]}", flag::Mutates, [](Call& c) {
                  if (!c.Has("key")) return RunCli(c, {"project", "settings"}, false);
                  if (!c.Has("value")) return RunCli(c, {"project", "settings", "get", c.Str("key")}, false);
                  return RunCli(c, {"project", "settings", "set", c.Str("key"), c.Str("value")}, false);
              }));
    r.Add(Cmd("project.test", "Check that every scene and prefab of the project loads and has no merge clash marks (okay test).",
              {}, "{exitCode, output: [lines]}", 0, [](Call& c) { return RunCli(c, {"test"}, true); }));
    r.Add(Cmd("scene.list", "The project's scenes, the start scene marked (okay scene list).",
              {}, "{exitCode, output}", 0, [](Call& c) { return RunCli(c, {"scene", "list", "--json"}, false); }));
    r.Add(Cmd("scene.check", "Check scene files for problems: missing files, no camera, broken scripts (okay scene check; all scenes when none is named).",
              {okay::automation::Arg("scenes", ParamType::Array, "Scene files to check (default: every scene).")}, "{exitCode, output}", 0, [](Call& c) {
                  std::vector<std::string> a = {"scene", "check"};
                  for (const auto& s : Strings(c, "scenes")) a.push_back(s);
                  a.push_back("--json");
                  return RunCli(c, a, true);
              }));
    r.Add(Cmd("script.check", "Check OkayScript files for errors with line numbers (okay script check; all the project's when none is named).",
              {okay::automation::Arg("files", ParamType::Array, "Script files (default: every script).")}, "{exitCode, output: {files: [{file, problems}]}}", 0, [](Call& c) {
                  std::vector<std::string> a = {"script", "check"};
                  for (const auto& s : Strings(c, "files")) a.push_back(s);
                  a.push_back("--json");
                  return RunCli(c, a, true);
              }));
    r.Add(Cmd("vs.list", "The project's visual script graphs (okay vs list).", {}, "{exitCode, output}", 0,
              [](Call& c) { return RunCli(c, {"vs", "list", "--json"}, false); }));
    r.Add(Cmd("vs.check", "Check graph files as the editor's Problems button does (okay vs check; all graphs when none is named).",
              {okay::automation::Arg("graphs", ParamType::Array, "Graph files (default: every graph).")}, "{exitCode, output}", 0, [](Call& c) {
                  std::vector<std::string> a = {"vs", "check"};
                  for (const auto& s : Strings(c, "graphs")) a.push_back(s);
                  a.push_back("--json");
                  return RunCli(c, a, true);
              }));
    r.Add(Cmd("asset.list", "Every asset of the project, or one type: texture, model, audio, scene, prefab ... (okay asset list).",
              {okay::automation::Arg("type", ParamType::String, "Only this type.")}, "{exitCode, output}", 0, [](Call& c) {
                  std::vector<std::string> a = {"asset", "list"};
                  if (c.Has("type")) { a.push_back("--type"); a.push_back(c.Str("type")); }
                  a.push_back("--json");
                  return RunCli(c, a, false);
              }));
    r.Add(Cmd("asset.find", "Assets whose file name has these words in it (okay asset find).", {okay::automation::Arg("name", ParamType::String, "The words.", true)},
              "{exitCode, output}", 0, [](Call& c) { return RunCli(c, {"asset", "find", c.Str("name"), "--json"}, false); }));
    r.Add(Cmd("asset.used_by", "Which assets use a file (okay asset used-by).", {okay::automation::Arg("file", ParamType::String, "The file.", true)},
              "{exitCode, output}", 0, [](Call& c) { return RunCli(c, {"asset", "used-by", c.Str("file"), "--json"}, false); }));
    r.Add(Cmd("asset.uses", "Which files an asset uses (okay asset uses).", {okay::automation::Arg("file", ParamType::String, "The asset.", true)},
              "{exitCode, output}", 0, [](Call& c) { return RunCli(c, {"asset", "uses", c.Str("file"), "--json"}, false); }));
    r.Add(Cmd("asset.import", "Copy a file into the project's Assets under a free name with its .okaymeta, as the Project panel's import does (okay asset import).",
              {okay::automation::Arg("file", ParamType::String, "The file to bring in.", true), okay::automation::Arg("to", ParamType::String, "A folder inside Assets.")},
              "{exitCode, output}", flag::Mutates, [](Call& c) {
                  std::vector<std::string> a = {"asset", "import", c.Str("file")};
                  if (c.Has("to")) { a.push_back("--to"); a.push_back(c.Str("to")); }
                  return RunCli(c, a, false);
              }));
    r.Add(Cmd("build.targets", "The platforms Build Settings knows and which ones can be built on this computer (okay build --list-targets).",
              {}, "{exitCode, output}", 0, [](Call& c) { return RunCli(c, {"build", "--list-targets"}, false); }));
    r.Add(Cmd("build.run", "Build the game with the project's Build Settings (okay build: the editor's Build without a window). dryRun (the default) only says what would be built.",
              {okay::automation::Arg("target", ParamType::String, "The platform (default: this computer's)."), okay::automation::Arg("scene", ParamType::String, "Build only this start scene."),
               okay::automation::Arg("out", ParamType::String, "Where the game goes (default: <project>/build)."), okay::automation::Arg("name", ParamType::String, "The game's name."),
               okay::automation::Arg("zip", ParamType::Boolean, "Also make a .zip to hand out."), okay::automation::Arg("dev", ParamType::Boolean, "A development build."),
               okay::automation::Arg("dryRun", ParamType::Boolean, "Only say what would be built (default true).")},
              "{exitCode, output: [lines]} (a real build runs as a job with its messages as progress: {job, state} while it runs)", flag::Mutates | flag::Slow, [](Call& c) {
                  std::vector<std::string> a = {"build"};
                  for (const char* k : {"target", "scene", "out", "name"}) if (c.Has(k)) { a.push_back(std::string("--") + k); a.push_back(c.Str(k)); }
                  if (c.Bool("zip", false)) a.push_back("--zip");
                  if (c.Bool("dev", false)) a.push_back("--dev");
                  if (c.Bool("dryRun", true)) a.push_back("--dry-run");
                  return RunCliJob(c, a, false);
              }));
    r.Add(Cmd("cli.run", "Run any okay command line in this project and get what it printed (okay help lists them: vc status, scene diff, script run ...). Commands that open a window (open, play) are refused.",
              {okay::automation::Arg("args", ParamType::Array, "The words after okay, such as [\"vc\", \"status\", \"--json\"].", true)},
              "{exitCode, output, messages}", flag::Mutates | flag::Slow, [](Call& c) {
                  std::vector<std::string> a = Strings(c, "args");
                  if (a.empty()) return Result::Fail(code::InvalidParams, "Give the command's words, such as [\"vc\", \"status\"].");
                  static const char* kRefused[] = {"open", "play", "mcp", "automation", "--project", "-C"};
                  for (const char* k : kRefused)
                      if (a[0] == k) return Result::Fail(code::Refused, std::string("okay ") + a[0] + " cannot run here (it opens a window, waits for it, or would run this server inside itself).");
                  return RunCli(c, a, true);
              }));
}

} // namespace okaycli
