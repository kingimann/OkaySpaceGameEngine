#pragma once
// OkayInput stage 8 (docs/engine/input_plan.md sections 10, 11 and 13.7): per-app profiles. Pure code, no OS calls, so
// all of it is tested on Linux (app_profiles).
//
//   ForegroundApp     the app in front: its process id, its program's full path and file name, its window title, and
//                     whether OkayInput can reach it (a program running with higher rights, such as "as administrator",
//                     cannot be reached by SendInput: Windows' UIPI rule).
//   ForegroundSource  where those come from. Windows: ForegroundWin32.cpp (SetWinEventHook EVENT_SYSTEM_FOREGROUND, no
//                     polling for the app). Tests and Linux: FakeForeground, set by hand.
//   Matching          each .okayremap profile lists its apps with "app" lines (okay/Input/PadRemap.hpp, AppRule). The
//                     most specific matching rule wins (MatchApp, rules below); nothing matches: the default profile.
//   Compatibility     apps where virtual output stays off (CheckCompat): programs we cannot reach (higher rights), the
//                     Windows sign-in and permission screens, and games whose anti-cheat may block or flag injected input.
//                     Generic process-name rules only: we never look for, read or work around anti-cheat software, output
//                     simply turns off while such an app is in front. The person can add names.
//   Import            a shared profile file is checked strictly before it becomes a profile (ValidateImport).
//
// Matching rules (most specific first; the first that differs decides):
//   1. the kind of rule: an exact full path (no wildcard) > an exact file name > a path pattern > a file name pattern >
//      a window title alone ("exact before pattern");
//   2. a rule that also names a title beats the same kind of rule without one;
//   3. more literal characters (not '*' or '?') beat fewer;
//   4. a tie: the profile first in the list (names in alphabetical order, any case) wins.
// File names and paths compare without regard to case for A-Z (Windows file names are not case sensitive); '/' and '\'
// are the same in a path. Titles also ignore A-Z case.
// Default profile: the first profile with "app default"; else the one called "Default"; else the profile the person chose
// by hand.
//
// Written for this project from the plan and Microsoft's documentation of UIPI (User Interface Privilege Isolation) and
// mandatory integrity levels; the pattern matcher is our own ('*' and '?' only, an iterative match with one back-track
// point). No other project's code was read or used.
#include "okay/Input/PadRemap.hpp"
#include <string>
#include <vector>

namespace okay::inputapp {

struct ForegroundApp {
    unsigned long pid = 0;
    std::string path;           ///< the program's full path ("" when it could not be read)
    std::string exe;            ///< the file name part of `path` ("notepad.exe")
    std::string title;          ///< the window's title
    bool higherRights = false;  ///< runs with higher rights than OkayInput (UIPI: our input cannot reach it)
    bool unreadable = false;    ///< OkayInput was not allowed to look at the process (it probably runs as administrator)
    bool Known() const { return pid != 0 || !exe.empty() || !title.empty(); }
    bool operator==(const ForegroundApp& o) const {
        return pid == o.pid && path == o.path && exe == o.exe && title == o.title && higherRights == o.higherRights &&
               unreadable == o.unreadable;
    }
    bool operator!=(const ForegroundApp& o) const { return !(*this == o); }
};

/// The file name part of a path, after the last '\' or '/'.
std::string ExeNameOf(const std::string& path);
/// One line for people: "notepad.exe (C:\Windows\notepad.exe) - "Untitled - Notepad"".
std::string Describe(const ForegroundApp& a);

/// Where the app in front comes from.
class ForegroundSource {
public:
    virtual ~ForegroundSource() = default;
    /// Start watching. False (and `error`) when it cannot (then there is no per-app switching).
    virtual bool Start(std::string* error) = 0;
    virtual void Stop() = 0;
    /// The app in front now; true when it changed since the last call (the first call after Start: true when known).
    virtual bool Poll(ForegroundApp& out) = 0;
};

/// The test and Linux source: Set() what is in front.
class FakeForeground final : public ForegroundSource {
public:
    bool startWorks = true;
    bool started = false;
    bool Start(std::string* error) override {
        if (!startWorks && error) *error = "refused (test)";
        started = startWorks;
        return startWorks;
    }
    void Stop() override { started = false; }
    bool Poll(ForegroundApp& out) override {
        out = m_app;
        const bool changed = m_changed;
        m_changed = false;
        return changed && started;
    }
    void Set(const ForegroundApp& a) { m_app = a; m_changed = true; }
    static ForegroundApp App(unsigned long pid, const std::string& path, const std::string& title = std::string()) {
        ForegroundApp a;
        a.pid = pid;
        a.path = path;
        a.exe = ExeNameOf(path);
        a.title = title;
        return a;
    }
private:
    ForegroundApp m_app;
    bool m_changed = false;
};

// ---- Matching ----

/// '*' any run of characters (also none), '?' one character; A-Z in any case; with `path`, '/' and '\' are the same.
bool PatternMatch(const std::string& pattern, const std::string& text, bool path);
/// True when the pattern has '*' or '?'.
bool HasWildcard(const std::string& pattern);
/// How specific a rule's match is (higher wins; the order of the rules above), or -1 when it does not match. Default
/// rules never match here.
long RuleScore(const AppRule& r, const ForegroundApp& a);

/// One profile's app lines, in the profile list's order.
struct ProfileApps {
    std::string name;
    std::vector<AppRule> apps;
};
struct AppMatch {
    int profile = -1;      ///< index into the list, -1 none
    int rule = -1;         ///< the rule that matched (index into that profile's apps), -1 for the default
    bool byDefault = false;
    std::string why;       ///< one line for people ("notepad.exe matches \"app exe notepad.exe\" in Notepad")
};
/// The default profile: the first with "app default", else the one called "Default" (any case), else `chosen`.
int DefaultProfile(const std::vector<ProfileApps>& list, int chosen);
/// The profile for the app in front, by the rules above; nothing matches: the default (DefaultProfile).
AppMatch MatchApp(const std::vector<ProfileApps>& list, const ForegroundApp& app, int chosen);

// ---- Compatibility list ----

struct CompatRule {
    std::string pattern;   ///< a program file name pattern ("valorant-win64-shipping.exe", "*easyanticheat*")
    std::string reason;    ///< why output stays off for it
    bool builtIn = false;
};
/// The shipped list: the Windows sign-in, lock and permission screens, and games with anti-cheat that may block or flag
/// injected input. File names only.
const std::vector<CompatRule>& BuiltInCompat();
/// A name the person may add: a file name pattern, as an "app exe" value (no folder, no quote), at most 260 bytes.
bool ValidCompatPattern(const std::string& pattern, std::string* error = nullptr);
struct CompatVerdict {
    bool off = false;
    std::string reason;    ///< "VALORANT-Win64-Shipping.exe: a game whose anti-cheat may block or flag injected input"
};
/// Whether virtual output must stay off while `a` is in front: higher rights or unreadable first, then the built-in list,
/// then the person's own names.
CompatVerdict CheckCompat(const ForegroundApp& a, const std::vector<CompatRule>& user);

// ---- Import and export ----

constexpr std::size_t kMaxImportBytes = 256 * 1024;
/// Check a shared profile file strictly. `fileName` is the file's name (it must end in ".okayremap"); the profile's name
/// is the file's name without it (or the "name" line when the file name is not a valid profile name). Refused, with the
/// reason: too big, not UTF-8, a NUL or other control character, not a profile this build reads, any unknown statement
/// (no warnings allowed), or no usable name. `out` is the parsed profile; the app writes it back with WritePadRemap, so
/// only what we understood reaches the profiles folder.
bool ValidateImport(const std::string& fileName, const std::string& text, PadRemapProfile& out, std::string& name,
                    std::string* reason);

} // namespace okay::inputapp
