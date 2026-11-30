// OkayConsole system services: start at sign-in and the boot-loop guard (Startup.hpp). Our own code.
#include "okayconsole/system/Startup.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/win/CommandLine.hpp"
#include "okayinstall/win/Registry.hpp"
#include <cctype>
#include <filesystem>
#include <sstream>

namespace okayconsole::sys {

namespace fs = std::filesystem;
using okayinstall::win::Hive;
using okayinstall::win::KeySnapshot;
using okayinstall::win::RegType;
using okayinstall::win::RegValue;
using okayinstall::win::RegValues;

std::string StartupCommand(const std::string& exePath) {
    if (exePath.empty() || okayinstall::win::QuoteProgram(exePath).empty()) return std::string();
    return okayinstall::win::JoinCommandLine(exePath, {kFullScreenArg, kAtSignInArg});
}

bool LaunchedAtSignIn(const std::vector<std::string>& args) {
    for (const auto& a : args) if (a == kAtSignInArg) return true;
    return false;
}

const char* StartupStateName(StartupState s) {
    switch (s) {
        case StartupState::Off: return "off";
        case StartupState::On: return "on";
        case StartupState::OtherCommand: return "other-command";
        case StartupState::Unknown: return "unknown";
    }
    return "unknown";
}

namespace {
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// The same command: the program compared without case (Windows paths), the arguments exactly.
bool SameCommand(const std::string& a, const std::string& b) {
    const auto x = okayinstall::win::ParseCommandLine(a), y = okayinstall::win::ParseCommandLine(b);
    if (x.empty() || x.size() != y.size() || Lower(x[0]) != Lower(y[0])) return false;
    for (std::size_t i = 1; i < x.size(); ++i) if (x[i] != y[i]) return false;
    return true;
}
}  // namespace

StartupState QueryStartup(okayinstall::win::Registry& reg, const std::string& exePath, std::string* current, std::string& err) {
    KeySnapshot k;
    if (!reg.Read(Hive::CurrentUser, kRunKey, k, err)) return StartupState::Unknown;
    const RegValue* v = k.exists ? okayinstall::win::FindValue(k.values, kRunValue) : nullptr;
    if (!v) return StartupState::Off;
    if (current) *current = v->text;
    if (v->type != RegType::String && v->type != RegType::ExpandString) return StartupState::OtherCommand;
    const std::string want = StartupCommand(exePath);
    return !want.empty() && SameCommand(v->text, want) ? StartupState::On : StartupState::OtherCommand;
}

bool SetStartup(okayinstall::win::Registry& reg, bool on, const std::string& exePath, std::string& err) {
    std::string cmd;
    if (on) {
        cmd = StartupCommand(exePath);
        if (cmd.empty()) { err = "the path of OkayConsole.exe is empty or not usable"; return false; }
    }
    KeySnapshot k;
    if (!reg.Read(Hive::CurrentUser, kRunKey, k, err)) return false;
    const RegValue* have = k.exists ? okayinstall::win::FindValue(k.values, kRunValue) : nullptr;
    if (!on && !have) return true;                                                     // already off
    if (on && have && have->type == RegType::String && have->text == cmd) return true;  // already on, exactly
    if (k.exists && !k.exact) {
        err = "the Run key holds values or subkeys this tool cannot keep exactly; nothing was changed";
        return false;
    }
    RegValues next;
    for (const auto& v : k.values)
        if (Lower(v.name) != Lower(kRunValue)) next.push_back(v);   // every other program's value, unchanged
    if (on) next.push_back(okayinstall::win::Sz(kRunValue, cmd));
    return reg.Write(Hive::CurrentUser, kRunKey, next, err);
}

// ---- the boot-loop guard -----------------------------------------------------------------------------------------------
std::string GuardText(const GuardState& g) {
    return "failed " + std::to_string(g.failedStarts) + "\npaused " + (g.paused ? "1" : "0") + "\n";
}

bool ParseGuard(const std::string& text, GuardState& out) {
    out = GuardState{};
    std::istringstream in(text);
    std::string w1, w2;
    long n = -1;
    int p = -1;
    if (!(in >> w1 >> n >> w2 >> p) || w1 != "failed" || w2 != "paused" || n < 0 || n > 1000 || (p != 0 && p != 1)) return false;
    std::string rest;
    if (in >> rest) return false;
    out.failedStarts = static_cast<int>(n);
    out.paused = p == 1;
    return true;
}

SignInDecision DecideAtSignIn(const GuardState& now, int maxFailedStarts) {
    SignInDecision d;
    if (maxFailedStarts < 1) maxFailedStarts = 1;
    if (now.paused || now.failedStarts >= maxFailedStarts) {
        d.start = false;
        d.next.failedStarts = now.failedStarts;
        d.next.paused = true;
        d.message = "OkayConsole did not start properly " + std::to_string(now.failedStarts) +
                    " times in a row when you signed in, so it no longer starts at sign-in and the desktop stays. "
                    "Open OkayConsole yourself; once it starts properly, starting at sign-in comes back.";
        return d;
    }
    d.next.failedStarts = now.failedStarts + 1;   // counts as failed until MarkGood
    return d;
}

BootGuard::BootGuard(std::string dataDir)
    : file_(dataDir.empty() ? std::string() : (fs::u8path(dataDir) / kGuardFile).u8string()) {}

GuardState BootGuard::Read() const {
    GuardState g;
    if (file_.empty()) return g;
    std::string text, err;
    if (!okayinstall::ReadSmallFile(fs::u8path(file_), text, 256, err)) return GuardState{};
    ParseGuard(text, g);
    return g;
}

bool BootGuard::Write(const GuardState& g) {
    if (file_.empty()) return false;
    std::string err;
    return okayinstall::WriteDurable(fs::u8path(file_), GuardText(g), err);
}

SignInDecision BootGuard::BeginSignInStart(int maxFailedStarts) {
    SignInDecision d = DecideAtSignIn(Read(), maxFailedStarts);
    Write(d.next);
    return d;
}

bool BootGuard::MarkGood() {
    if (Read() == GuardState{}) {
        std::error_code ec;
        if (fs::exists(fs::u8path(file_), ec)) return true;
    }
    return Write(GuardState{});
}

}  // namespace okayconsole::sys
