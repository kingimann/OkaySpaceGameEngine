// The AI agent's Claude Code backend on this computer (AutomationEditor.hpp): finding the person's `claude` program,
// asking it whether it is signed in (`claude auth status`, which exits 0 when it is), and running it as the agent's
// AgentProcess through okay's one process starter (tools/okay-cli/Process.hpp: okaycli::Child, no shell, Stop ends it
// and what it started). Written from Claude Code's public CLI reference and setup pages (where the native installer and
// npm put the program); nothing of Claude Code is copied or shipped. The person's API key is never handed to it: the
// variables that carry one are taken out of the environment while the program starts. Our own code.
#include "AutomationEditor.hpp"

#include "Process.hpp"   // tools/okay-cli: okaycli::Child, Run, FindOnPath, ResolveProgram

#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace oked::automation {

namespace {

std::string Env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

bool IsFile(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

/// While it lives, the variables that would hand the person's API key (or another account's token) to a child program
/// are not set; they come back afterwards. The child is started inside it (Child::Start copies the environment then).
struct NoKeyInEnvironment {
    static constexpr int kCount = 3;
    static constexpr const char* kNames[kCount] = {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN", "OKAY_AI_API_KEY"};
    std::string saved[kCount];
    bool had[kCount] = {false, false, false};
    NoKeyInEnvironment() {
        for (int i = 0; i < kCount; ++i) {
            const char* v = std::getenv(kNames[i]);
            had[i] = v != nullptr;
            if (v) saved[i] = v;
#if defined(_WIN32)
            _putenv_s(kNames[i], "");
#else
            unsetenv(kNames[i]);
#endif
        }
    }
    ~NoKeyInEnvironment() {
        for (int i = 0; i < kCount; ++i) {
            if (!had[i]) continue;
#if defined(_WIN32)
            _putenv_s(kNames[i], saved[i].c_str());
#else
            setenv(kNames[i], saved[i].c_str(), 1);
#endif
        }
    }
};

class ChildProcess : public okay::automation::AgentProcess {
public:
    bool Start(const std::vector<std::string>& argv, std::string& error) override {
        NoKeyInEnvironment noKey;
        return m_child.Start(argv, std::string(), error);
    }
    bool Poll(std::string& out, std::string& err) override { return m_child.Poll(out, err); }
    void Stop() override { m_child.Stop(); }
    int ExitCode() const override { return m_child.ExitCode(); }

private:
    okaycli::Child m_child;
};

} // namespace

std::vector<std::string> FindClaudeCode() {
    // A test or a person can name the program (or an interpreter and a script) in OKAY_CLAUDE_CODE.
    if (const std::string named = Env("OKAY_CLAUDE_CODE"); !named.empty()) {
        std::vector<std::string> argv;
        std::string word;
        for (char c : named) { if (c == '|') { if (!word.empty()) argv.push_back(word); word.clear(); } else word += c; }
        if (!word.empty()) argv.push_back(word);
        return argv;
    }
    if (const std::string onPath = okaycli::FindOnPath("claude"); !onPath.empty() && !okaycli::ResolveProgram(onPath).empty()) return {onPath};
    namespace fs = std::filesystem;
#if defined(_WIN32)
    const std::string home = Env("USERPROFILE"), appData = Env("APPDATA");
    if (!home.empty() && IsFile(fs::u8path(home) / ".local" / "bin" / "claude.exe")) return {(fs::u8path(home) / ".local" / "bin" / "claude.exe").u8string()};
    // An npm install puts a claude.cmd on PATH, which is started through cmd.exe; okay starts no shell, so its script is
    // run with node instead (the same thing claude.cmd does).
    if (!appData.empty()) {
        const fs::path cli = fs::u8path(appData) / "npm" / "node_modules" / "@anthropic-ai" / "claude-code" / "cli.js";
        const std::string node = okaycli::FindOnPath("node");
        if (IsFile(cli) && !node.empty()) return {node, cli.u8string()};
    }
#else
    const std::string home = Env("HOME");
    for (const char* rel : {".local/bin/claude", ".claude/local/claude"})
        if (!home.empty() && IsFile(fs::u8path(home) / rel)) return {(fs::u8path(home) / rel).u8string()};
#endif
    return {};
}

ClaudeCodeStatus CheckClaudeCode() {
    ClaudeCodeStatus s;
    s.program = FindClaudeCode();
    if (s.program.empty()) {
        s.message = "Claude Code is not installed on this computer. Install it from Anthropic's Claude Code page (claude.com/claude-code), "
                    "sign in once by running `claude` in a terminal, then come back here.";
        return s;
    }
    s.found = true;
    std::vector<std::string> argv = s.program;
    argv.insert(argv.end(), {"auth", "status"});
    okaycli::RunResult r;
    {
        NoKeyInEnvironment noKey;
        r = okaycli::Run(argv, std::string(), true);
    }
    if (!r.started) { s.found = false; s.message = "Claude Code was found but could not be started."; return s; }
    s.signedIn = r.exitCode == 0;
    okay::json::Value v;
    if (okay::json::Parse(r.out, v) && v.IsObject())
        if (const okay::json::Value* m = v.Get("authMethod")) if (m->IsString()) s.method = m->string;
    s.message = s.signedIn ? "Claude Code is signed in" + (s.method.empty() ? std::string() : " (" + s.method + ")") + "."
                           : "Claude Code is not signed in: run `claude` once in a terminal to sign in, then come back here.";
    return s;
}

std::unique_ptr<okay::automation::AgentProcess> MakeClaudeCodeProcess() { return std::make_unique<ChildProcess>(); }

// A program that links this file can start Claude Code: the editor model's agents use it from then on
// (DefaultClaudeCodeBackend, AutomationEditor.hpp). This file is compiled into each such program, never into a library,
// so the registration always runs before main().
namespace {
[[maybe_unused]] const bool kClaudeCodeBackendRegistered = [] {
    DefaultClaudeCodeBackend().check = &CheckClaudeCode;
    DefaultClaudeCodeBackend().make = &MakeClaudeCodeProcess;
    return true;
}();
}  // namespace

} // namespace oked::automation
