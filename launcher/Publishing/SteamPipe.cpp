// Publishing Manager, Steam: build scripts, the steamcmd command line and its output (SteamPipe.hpp). Our own code.
// VdfText and the shape of the two VDF files come from the Store Kit (origin/claude2/archive c691622b2,
// engine/src/Platform/StoreExport.cpp), written there from the same Valve SteamPipe page.
#include "SteamPipe.hpp"

#include "okay/Core/StringUtil.hpp"   // okay::str::LowerAscii

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace okaypub::steam {

std::string SetLiveRefusal(const std::string& branch) {
    if (branch.empty()) return {};
    if (IsDefaultBranch(branch))
        return "Steam does not let an upload set the default branch live by itself (Valve: \"the default branch cannot be set live "
               "automatically\"). Upload with no branch or a test branch, then set the build live on default with the confirmation step.";
    if (!SteamBranchNameOk(branch)) return "The branch name may only have letters, digits, '-', '_' and '.'.";
    return {};
}

std::string VdfText(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"') o.push_back('\'');
        else if (c == '\r' || c == '\n' || c == '\t') o.push_back(' ');
        else o.push_back(c);
    }
    return o;
}

std::string ScriptPath(const fs::path& scriptDir, const std::string& contentRoot) {
    fs::path root = fs::u8path(contentRoot);
    std::error_code ec;
    if (root.is_absolute()) {
        const fs::path rel = fs::relative(root, scriptDir, ec);
        if (!ec && !rel.empty() && rel.root_name().empty()) root = rel;   // same drive: relative, as Valve's samples are
    }
    std::string out = root.make_preferred().string();
    const char sep = (char)fs::path::preferred_separator;
    if (out.empty()) out = ".";
    if (out.back() != sep) out.push_back(sep);
    return out;
}

bool MakeScripts(const Product& p, const ScriptOptions& o, const fs::path& scriptDir, Scripts& out, std::vector<std::string>& errors) {
    errors.clear();
    const SteamConfig& s = p.steam;
    if (s.appId == 0) errors.push_back("Type the Steam app id first (Steamworks > App Admin).");
    if (s.depots.empty()) errors.push_back("Add at least one depot.");
    for (const SteamDepot& d : s.depots) {
        if (d.depotId == 0) errors.push_back("A depot has no depot id.");
        if (d.contentRoot.empty()) errors.push_back("Depot " + std::to_string(d.depotId) + " has no content folder.");
    }
    const std::string refusal = SetLiveRefusal(o.setLiveBranch);
    if (!refusal.empty()) errors.push_back(refusal);
    if (!errors.empty()) return false;

    const std::string desc = o.description.empty() ? p.name + (p.version.empty() ? std::string() : " " + p.version) : o.description;
    const char sep = (char)fs::path::preferred_separator;
    Scripts sc;
    sc.app.name = "app_build_" + std::to_string(s.appId) + ".vdf";
    std::string a;
    a += "// SteamPipe app build for " + VdfText(p.name) + ", written by the OkaySpace Publishing Manager.\n";
    a += "\"AppBuild\"\n{\n";
    a += "\t\"AppID\" \"" + std::to_string(s.appId) + "\"\n";
    a += "\t\"Desc\" \"" + VdfText(desc) + "\"\n";
    a += "\t\"ContentRoot\" \"" + VdfText(ScriptPath(scriptDir, s.depots.front().contentRoot)) + "\"\n";
    a += std::string("\t\"BuildOutput\" \"output") + sep + "\"\n";
    a += std::string("\t\"Preview\" \"") + (o.preview ? "1" : "0") + "\"\n";
    a += "\t\"SetLive\" \"" + VdfText(o.setLiveBranch) + "\"\n";
    a += "\t\"Depots\"\n\t{\n";
    for (const SteamDepot& d : s.depots)
        a += "\t\t\"" + std::to_string(d.depotId) + "\" \"depot_build_" + std::to_string(d.depotId) + ".vdf\"\n";
    a += "\t}\n}\n";
    sc.app.text = a;

    for (const SteamDepot& d : s.depots) {
        ScriptFile f;
        f.name = "depot_build_" + std::to_string(d.depotId) + ".vdf";
        std::string t;
        t += "// SteamPipe depot build for depot " + std::to_string(d.depotId) + (d.label.empty() ? std::string() : " (" + VdfText(d.label) + ")") + ".\n";
        t += "\"DepotBuild\"\n{\n";
        t += "\t\"DepotID\" \"" + std::to_string(d.depotId) + "\"\n";
        // A depot's own ContentRoot overrides the app's (Valve: "each depot may override the top-level ContentRoot").
        t += "\t\"ContentRoot\" \"" + VdfText(ScriptPath(scriptDir, d.contentRoot)) + "\"\n";
        t += "\t\"FileMapping\"\n\t{\n\t\t\"LocalPath\" \"*\"\n\t\t\"DepotPath\" \".\"\n\t\t\"Recursive\" \"1\"\n\t}\n";
        for (const std::string& x : d.exclusions)
            if (!x.empty()) t += "\t\"FileExclusion\" \"" + VdfText(x) + "\"\n";
        t += "}\n";
        f.text = t;
        sc.depots.push_back(f);
    }
    out = std::move(sc);
    return true;
}

bool WriteScripts(const Scripts& s, const fs::path& scriptDir, fs::path& appFile, std::string& error) {
    std::error_code ec;
    fs::create_directories(scriptDir, ec);
    auto put = [&](const ScriptFile& f) {
        std::ofstream o(scriptDir / f.name, std::ios::binary | std::ios::trunc);
        o << f.text;
        o.close();
        if (!o) { error = "Could not write " + (scriptDir / f.name).string() + "."; return false; }
        return true;
    };
    if (!put(s.app)) return false;
    for (const ScriptFile& f : s.depots) if (!put(f)) return false;
    appFile = scriptDir / s.app.name;
    return true;
}

std::vector<std::string> UploadArgv(const std::string& steamcmd, const LoginInfo& login, const std::string& appBuildFile) {
    std::vector<std::string> a = {steamcmd};
    if (!login.guardCode.empty()) { a.push_back("+set_steam_guard_code"); a.push_back(login.guardCode); }
    a.push_back("+login");
    a.push_back(login.account);
    if (!login.password.empty() && login.passwordInArguments) a.push_back(login.password);
    a.push_back("+run_app_build");
    a.push_back(appBuildFile);
    a.push_back("+quit");
    return a;
}

std::vector<std::string> CheckArgv(const std::string& steamcmd) { return {steamcmd, "+quit"}; }

std::string MaskSecrets(std::string text, const std::vector<std::string>& secrets) {
    for (const std::string& s : secrets) {
        if (s.empty()) continue;
        for (std::size_t at = text.find(s); at != std::string::npos; at = text.find(s, at + 8)) text.replace(at, s.size(), "********");
    }
    return text;
}

std::string MaskedCommandLine(const std::vector<std::string>& argv, const std::vector<std::string>& secrets) {
    std::string out;
    bool nextIsCode = false;
    for (const std::string& w : argv) {
        std::string shown = w;
        if (nextIsCode) shown = "********";
        else for (const std::string& s : secrets) if (!s.empty() && w == s) { shown = "********"; break; }
        if (shown != "********") shown = MaskSecrets(shown, secrets);
        nextIsCode = w == "+set_steam_guard_code";
        if (!out.empty()) out.push_back(' ');
        if (shown.find(' ') != std::string::npos) out += "\"" + shown + "\"";
        else out += shown;
    }
    return out;
}

// ---- output reading -------------------------------------------------------------------------------------------------
const char* PhaseName(Phase p) {
    switch (p) {
        case Phase::Starting: return "Starting steamcmd";
        case Phase::Updating: return "Updating steamcmd";
        case Phase::LoggingIn: return "Signing in";
        case Phase::WaitingForGuardCode: return "Waiting for the Steam Guard code";
        case Phase::Building: return "Building";
        case Phase::Scanning: return "Scanning the files";
        case Phase::Uploading: return "Uploading";
        case Phase::Succeeded: return "Done";
        case Phase::Failed: return "Failed";
        case Phase::Cancelled: return "Cancelled";
    }
    return "";
}

const std::vector<KnownError>& KnownErrors() {
    static const std::vector<KnownError> list = {
        {"status6", "status = 6",
         "Steam refused the depot build (status 6).",
         "Check three things: the build account has permission for this app; the app id in the product is right; the content "
         "folder exists, is not empty, and is where the script says (ContentRoot is relative to the script).",
         false},
        {"no_app_info", "failed to get application info",
         "Steam could not find the app, or the build account cannot see it.",
         "Check the app id. For a new app, publish its configuration on the Steamworks site first, and make sure the build "
         "account has access to the app.",
         false},
        {"login_denied", "login denied",
         "Steam Guard blocked the sign-in.",
         "Enter the Steam Guard code from the account's email or Steam Mobile app when asked, then try again.",
         false},
        {"logon_denied", "logon denied",
         "Steam Guard blocked the sign-in.",
         "Enter the Steam Guard code from the account's email or Steam Mobile app when asked, then try again.",
         true},
        {"bad_password", "invalid password",
         "Steam says the password is wrong.",
         "Type the build account's password again (Publishing > Steam > Sign-in). After too many tries Steam blocks sign-ins for a while.",
         true},
        {"rate_limit", "rate limit exceeded",
         "Steam is refusing sign-ins for now because there were too many tries.",
         "Wait (often 30 minutes or more) before trying again. Do not retry in a loop.",
         true},
        {"guard_mismatch", "two-factor code mismatch",
         "The Steam Guard code was wrong or too old.",
         "Mobile codes change every 30 seconds: type the code that shows now and try again.",
         true},
        {"guard_bad_code", "invalid login auth code",
         "The Steam Guard code from the email was wrong.",
         "Use the newest code Steam sent; an older one stops working once a new one is sent.",
         true},
        {"no_connection", "no connection",
         "steamcmd could not reach Steam.",
         "Check the internet connection and any firewall, then try again.",
         true},
        {"error_generic", "error!",
         "steamcmd reported an error.",
         "Read the last lines of the log for the reason.",
         false},
        {"failed_generic", "failed",
         "steamcmd reported a failure.",
         "Read the last lines of the log for the reason.",
         true},
    };
    return list;
}

namespace {

bool Has(const std::string& lowerLine, const char* lowerText) { return lowerLine.find(lowerText) != std::string::npos; }

// A number at `at` in `s` ("12", "12.5"); `end` is set past it.
bool NumberAt(const std::string& s, std::size_t at, double& v, std::size_t& end) {
    std::size_t i = at;
    bool digits = false, dot = false;
    while (i < s.size() && (std::isdigit((unsigned char)s[i]) || (s[i] == '.' && !dot))) {
        if (s[i] == '.') dot = true; else digits = true;
        ++i;
    }
    if (!digits) return false;
    v = std::strtod(s.substr(at, i - at).c_str(), nullptr);
    end = i;
    return true;
}

double UnitScale(const std::string& lowerUnit) {
    if (lowerUnit == "b" || lowerUnit == "bytes") return 1;
    if (lowerUnit == "kb" || lowerUnit == "kib") return 1024.0;
    if (lowerUnit == "mb" || lowerUnit == "mib") return 1024.0 * 1024.0;
    if (lowerUnit == "gb" || lowerUnit == "gib") return 1024.0 * 1024.0 * 1024.0;
    return 0;
}

// The unit word right after a number (spaces allowed between), lower case.
std::string UnitAfter(const std::string& s, std::size_t at, std::size_t& end) {
    std::size_t i = at;
    while (i < s.size() && s[i] == ' ') ++i;
    std::size_t j = i;
    while (j < s.size() && std::isalpha((unsigned char)s[j])) ++j;
    end = j;
    return okay::str::LowerAscii(s.substr(i, j - i));
}

}  // namespace

bool ParseByteAmount(const std::string& text, std::uint64_t& bytes) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (!std::isdigit((unsigned char)text[i]) || (i > 0 && (std::isdigit((unsigned char)text[i - 1]) || text[i - 1] == '.'))) continue;
        double v = 0;
        std::size_t end = 0, uend = 0;
        if (!NumberAt(text, i, v, end)) continue;
        const std::string unit = UnitAfter(text, end, uend);
        const double scale = UnitScale(unit);
        if (scale == 0) continue;
        if (uend < text.size() && text[uend] == '/') continue;   // a speed, not an amount
        bytes = (std::uint64_t)(v * scale + 0.5);
        return true;
    }
    return false;
}

bool ParseSpeed(const std::string& text, double& bytesPerSecond) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (!std::isdigit((unsigned char)text[i]) || (i > 0 && (std::isdigit((unsigned char)text[i - 1]) || text[i - 1] == '.'))) continue;
        double v = 0;
        std::size_t end = 0, uend = 0;
        if (!NumberAt(text, i, v, end)) continue;
        const std::string unit = UnitAfter(text, end, uend);
        const double scale = UnitScale(unit);
        if (scale == 0 || uend + 1 >= text.size() || text[uend] != '/' || std::tolower((unsigned char)text[uend + 1]) != 's') continue;
        bytesPerSecond = v * scale;
        return true;
    }
    return false;
}

void OutputReader::Feed(const std::string& bytes) {
    for (char c : bytes) {
        if (c == '\n' || c == '\r') {
            if (!partial_.empty()) Line(partial_);
            partial_.clear();
        } else {
            partial_.push_back(c);
        }
    }
    // A prompt waits on the same line with no line end: look at the unfinished line too. The prompt texts are unverified.
    const std::string low = okay::str::LowerAscii(partial_);
    if (Has(low, "password:") && !Has(low, "invalid password")) {
        passwordPrompt_ = true;
        p_.phase = Phase::LoggingIn;
    }
    if (Has(low, "steam guard code") || Has(low, "two-factor code") || Has(low, "two factor code")) {
        p_.phase = Phase::WaitingForGuardCode;
        p_.lastLine = MaskSecrets(partial_, secrets_);
    }
}

void OutputReader::Line(const std::string& rawLine) {
    const std::string line = MaskSecrets(rawLine, secrets_);
    std::string trimmed = line;
    while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) trimmed.pop_back();
    if (trimmed.empty()) return;
    fresh_.push_back(trimmed);
    ++p_.lines;
    p_.lastLine = trimmed;
    const std::string low = okay::str::LowerAscii(trimmed);

    // Phases. These line texts are from memory of steamcmd's output (unverified); an unknown line changes nothing.
    if (Has(low, "steam guard code") || Has(low, "two-factor code:") || Has(low, "two factor code")) p_.phase = Phase::WaitingForGuardCode;
    else if (Has(low, "checking for available update") || Has(low, "downloading update") || Has(low, "verifying installation") ||
             Has(low, "update complete") || Has(low, "extracting package"))
        p_.phase = Phase::Updating;
    else if (Has(low, "logging in user") || Has(low, "waiting for user info") || Has(low, "waiting for client config"))
        p_.phase = Phase::LoggingIn;
    else if (Has(low, "building depot") || Has(low, "building app") || Has(low, "loading app build script") || Has(low, "loading depot build script"))
        p_.phase = Phase::Building;
    else if (Has(low, "scanning content") || Has(low, "scanning"))
        p_.phase = Phase::Scanning;
    else if (Has(low, "uploading content") || Has(low, "uploading"))
        p_.phase = Phase::Uploading;

    // Numbers on progress lines.
    if (p_.phase == Phase::Scanning || p_.phase == Phase::Uploading || p_.phase == Phase::Building || p_.phase == Phase::Updating) {
        const std::size_t pct = trimmed.find('%');
        if (pct != std::string::npos) {
            std::size_t b = pct;
            while (b > 0 && (std::isdigit((unsigned char)trimmed[b - 1]) || trimmed[b - 1] == '.')) --b;
            double v = 0;
            std::size_t end = 0;
            if (b < pct && NumberAt(trimmed, b, v, end) && v >= 0 && v <= 100) p_.percent = v;
        }
        std::uint64_t bytes = 0;
        if (ParseByteAmount(trimmed, bytes)) p_.bytesDone = bytes;
        double speed = 0;
        if (ParseSpeed(trimmed, speed)) p_.bytesPerSecond = speed;
    }

    // Success: "Successfully finished AppID 1000 build (BuildID 1234567)." (from memory: unverified).
    if (Has(low, "successfully finished appid")) {
        sawSuccess_ = true;
        const std::size_t at = low.find("buildid");
        if (at != std::string::npos) {
            std::size_t i = at + 7;
            while (i < trimmed.size() && !std::isdigit((unsigned char)trimmed[i])) ++i;
            std::uint64_t id = 0;
            while (i < trimmed.size() && std::isdigit((unsigned char)trimmed[i])) id = id * 10 + (std::uint64_t)(trimmed[i++] - '0');
            if (id) p_.buildId = id;
        }
    }

    // Errors: the most specific known text wins; a later generic line does not replace a specific one.
    for (const KnownError& e : KnownErrors()) {
        if (!Has(low, e.match)) continue;
        const bool generic = std::string(e.id) == "error_generic" || std::string(e.id) == "failed_generic";
        if (generic && !p_.errorId.empty()) break;
        // "FAILED" also appears inside ordinary words in some lines; only count it as a word in upper case.
        if (std::string(e.id) == "failed_generic" && trimmed.find("FAILED") == std::string::npos) break;
        p_.errorId = e.id;
        p_.errorText = e.message;
        p_.fixText = e.fix;
        sawFailure_ = true;
        break;
    }
}

void OutputReader::Finish(int exitCode, bool cancelled) {
    if (!partial_.empty()) { Line(partial_); partial_.clear(); }
    if (cancelled) { p_.phase = Phase::Cancelled; if (p_.errorText.empty()) p_.errorText = "Stopped by you."; return; }
    if (sawSuccess_ && !sawFailure_ && (exitCode == 0 || exitCode == -1)) { p_.phase = Phase::Succeeded; return; }
    p_.phase = Phase::Failed;
    if (p_.errorText.empty()) {
        if (exitCode == 0) {
            p_.errorId = "no_success_line";
            p_.errorText = "steamcmd ended without saying the build finished.";
            p_.fixText = "Read the log. If the build shows on the Steamworks Builds page, it worked; the Publishing Manager did not recognise the success line.";
        } else {
            p_.errorId = "exit_code";
            p_.errorText = "steamcmd stopped with exit code " + std::to_string(exitCode) + ".";
            p_.fixText = "Read the last lines of the log for the reason.";
        }
    }
}

std::vector<std::string> OutputReader::TakeLines() {
    std::vector<std::string> out;
    out.swap(fresh_);
    return out;
}

}  // namespace okaypub::steam
