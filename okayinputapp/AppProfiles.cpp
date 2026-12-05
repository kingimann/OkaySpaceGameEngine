// OkayInput stage 8: per-app profiles (AppProfiles.hpp). Our own code.
#include "AppProfiles.hpp"
#include "AppModel.hpp"   // ValidProfileName
#include "okay/Core/StringUtil.hpp"
#include "okay/Core/Utf8.hpp"

namespace okay::inputapp {

std::string ExeNameOf(const std::string& path) {
    const std::size_t cut = path.find_last_of("\\/");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

std::string Describe(const ForegroundApp& a) {
    std::string s = a.exe.empty() ? std::string("(unknown program)") : a.exe;
    if (!a.path.empty() && a.path != a.exe) s += " (" + a.path + ")";
    if (!a.title.empty()) s += " - \"" + a.title + "\"";
    if (a.higherRights) s += " [runs with higher rights]";
    else if (a.unreadable) s += " [cannot be read]";
    return s;
}

// ---- Matching ----

namespace {

char Fold(char c, bool path) {
    if (path && c == '\\') return '/';
    return str::LowerAsciiChar(c);
}

std::size_t Literals(const std::string& p) {
    std::size_t n = 0;
    for (char c : p) if (c != '*' && c != '?') ++n;
    return n;
}

} // namespace

bool HasWildcard(const std::string& p) { return p.find_first_of("*?") != std::string::npos; }

bool PatternMatch(const std::string& pattern, const std::string& text, bool path) {
    // Walk both; on '*' remember where it was and how much text it has taken, and on a mismatch let it take one more.
    std::size_t p = 0, t = 0, star = std::string::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') { star = p++; mark = t; continue; }
        if (p < pattern.size() && (pattern[p] == '?' || Fold(pattern[p], path) == Fold(text[t], path))) { ++p; ++t; continue; }
        if (star == std::string::npos) return false;
        p = star + 1;
        t = ++mark;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

long RuleScore(const AppRule& r, const ForegroundApp& a) {
    int tier = 0;
    std::size_t lit = 0;
    switch (r.kind) {
        case AppRule::Kind::Default: return -1;
        case AppRule::Kind::Title:
            if (a.title.empty() || !PatternMatch(r.value, a.title, false)) return -1;
            tier = 1;
            lit = Literals(r.value);
            break;
        case AppRule::Kind::Exe:
            if (a.exe.empty() || !PatternMatch(r.value, a.exe, false)) return -1;
            tier = HasWildcard(r.value) ? 2 : 4;
            lit = Literals(r.value);
            break;
        case AppRule::Kind::Path:
            if (a.path.empty() || !PatternMatch(r.value, a.path, true)) return -1;
            tier = HasWildcard(r.value) ? 3 : 5;
            lit = Literals(r.value);
            break;
    }
    bool titled = false;
    if (!r.title.empty()) {
        if (a.title.empty() || !PatternMatch(r.title, a.title, false)) return -1;
        titled = true;
        lit += Literals(r.title);
    }
    if (lit > 99999) lit = 99999;
    return (long)tier * 1000000L + (titled ? 100000L : 0L) + (long)lit;
}

int DefaultProfile(const std::vector<ProfileApps>& list, int chosen) {
    for (std::size_t i = 0; i < list.size(); ++i)
        for (const AppRule& r : list[i].apps)
            if (r.kind == AppRule::Kind::Default) return (int)i;
    for (std::size_t i = 0; i < list.size(); ++i)
        if (str::LowerAscii(list[i].name) == "default") return (int)i;
    return chosen >= 0 && chosen < (int)list.size() ? chosen : -1;
}

AppMatch MatchApp(const std::vector<ProfileApps>& list, const ForegroundApp& app, int chosen) {
    AppMatch m;
    long best = -1;
    for (std::size_t i = 0; i < list.size(); ++i)
        for (std::size_t j = 0; j < list[i].apps.size(); ++j) {
            const long s = RuleScore(list[i].apps[j], app);
            if (s > best) { best = s; m.profile = (int)i; m.rule = (int)j; }   // '>': a tie keeps the earlier profile
        }
    if (m.profile >= 0) {
        m.why = (app.exe.empty() ? std::string("the app") : app.exe) + " matches \"" +
                AppRuleLine(list[(std::size_t)m.profile].apps[(std::size_t)m.rule]) + "\" in " + list[(std::size_t)m.profile].name;
        return m;
    }
    m.profile = DefaultProfile(list, chosen);
    m.byDefault = true;
    m.why = m.profile >= 0 ? "no profile names " + (app.exe.empty() ? std::string("this app") : app.exe) + ": the default, " +
                                 list[(std::size_t)m.profile].name
                           : std::string("no profile names this app and there is no default");
    return m;
}

// ---- Compatibility list ----

const std::vector<CompatRule>& BuiltInCompat() {
    static const char* kScreen = "a Windows sign-in, lock or permission screen";
    static const char* kGame = "a game whose anti-cheat may block or flag injected input";
    static const std::vector<CompatRule> list = {
        {"consent.exe", kScreen, true},              // the "allow this app to make changes" prompt
        {"logonui.exe", kScreen, true},
        {"lockapp.exe", kScreen, true},
        {"credentialuibroker.exe", kScreen, true},
        {"valorant-win64-shipping.exe", kGame, true},
        {"fortniteclient-win64-shipping*.exe", kGame, true},
        {"r5apex*.exe", kGame, true},                // Apex Legends
        {"rainbowsix*.exe", kGame, true},
        {"tslgame*.exe", kGame, true},               // PUBG
        {"escapefromtarkov*.exe", kGame, true},
        {"cod.exe", kGame, true},                    // Call of Duty
        {"*_be.exe", kGame, true},                   // games started through a BattlEye launcher name
        {"*_eac.exe", kGame, true},                  // and through an Easy Anti-Cheat launcher name
        {"*easyanticheat*", kGame, true},
        {"*battleye*", kGame, true},
        {"start_protected_game.exe", kGame, true},
    };
    return list;
}

bool ValidCompatPattern(const std::string& pattern, std::string* error) {
    AppRule r;
    r.kind = AppRule::Kind::Exe;
    r.value = pattern;
    return ValidAppRule(r, error);
}

CompatVerdict CheckCompat(const ForegroundApp& a, const std::vector<CompatRule>& user) {
    CompatVerdict v;
    const std::string who = a.exe.empty() ? std::string("this program") : a.exe;
    if (a.higherRights) {
        v.off = true;
        v.reason = who + " runs with higher rights (as administrator): Windows does not let our input reach it, and "
                         "OkayInput never asks for those rights";
        return v;
    }
    if (a.unreadable) {
        v.off = true;
        v.reason = who + " could not be checked (it probably runs as administrator), so virtual output stays off for it";
        return v;
    }
    if (a.exe.empty()) return v;
    for (const std::vector<CompatRule>* list : {&BuiltInCompat(), &user})
        for (const CompatRule& r : *list)
            if (PatternMatch(r.pattern, a.exe, false)) {
                v.off = true;
                v.reason = a.exe + ": " + (r.reason.empty() ? std::string("on your list of apps where virtual output stays off") : r.reason);
                return v;
            }
    return v;
}

// ---- Import ----

bool ValidateImport(const std::string& fileName, const std::string& text, PadRemapProfile& out, std::string& name,
                    std::string* reason) {
    auto no = [&](const std::string& why) { if (reason) *reason = why; return false; };
    const std::string file = ExeNameOf(fileName);
    const std::string ext = ".okayremap";
    if (file.size() <= ext.size() || str::LowerAscii(file.substr(file.size() - ext.size())) != ext)
        return no("not a profile file (the name must end in .okayremap)");
    if (text.empty()) return no("the file is empty");
    if (text.size() > kMaxImportBytes) return no("the file is too big for a profile (at most 256 KB)");
    if (!utf8::IsValid(text)) return no("the file is not UTF-8 text");
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = (unsigned char)text[i];
        if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c == 0x7f)
            return no("the file has a control character (byte " + std::to_string(i) + ")");
    }
    PadRemapProfile p;
    std::string err;
    std::vector<std::string> warnings;
    if (!ParsePadRemap(text, p, &err, &warnings)) return no("not a profile this version reads: " + err);
    if (!warnings.empty()) return no("it has lines this version does not know (" + warnings.front() + "); refused so nothing is lost or misread");
    std::string n = file.substr(0, file.size() - ext.size());
    if (!ValidProfileName(n)) n = str::Trim(p.name);
    if (!ValidProfileName(n))
        return no("no usable profile name: rename the file with letters, digits, spaces, '-', '_' or '.' (up to 60)");
    out = std::move(p);
    name = n;
    return true;
}

} // namespace okay::inputapp
