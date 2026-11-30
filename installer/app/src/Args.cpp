// OkayInstaller's command line (Args.hpp). Our own code.
#include "okayinstall/app/Args.hpp"

#include <set>

#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Common.hpp"
#include "okayinstall/sdk/Sdk.hpp"   // ParseTargets (--targets)

namespace okayinstall::app {

namespace {
// The elevated relaunch's marker (installer/windows Elevation.hpp kElevatedMarker; repeated as text so this file builds without
// the Windows backend's headers on the include path of a test).
constexpr const char* kMarker = "--okayinstall-elevated";

}  // namespace

const char* ActionName(Action a) {
    switch (a) {
        case Action::Install: return "install";
        case Action::Modify: return "modify";
        case Action::Repair: return "repair";
        case Action::Verify: return "verify";
        case Action::Update: return "update";
        case Action::Uninstall: return "uninstall";
        case Action::Recover: return "recover";
        case Action::List: return "list";
        case Action::Sdks: return "sdks";
        case Action::None: break;
    }
    return "";
}

const char* ExitCodeText(int code) {
    switch (code) {
        case kExitOk: return "Done.";
        case kExitInternal: return "An unexpected error stopped the installer.";
        case kExitUsage: return "The command line is not right.";
        case kExitLicence: return "The licence was not accepted (add --accept-licence).";
        case kExitSource: return "There are no files to install from, or they were refused.";
        case kExitFolder: return "That folder cannot be used, or nothing is installed there.";
        case kExitPreflight: return "The checks before installing failed (space or system).";
        case kExitRolledBack: return "It failed, and everything was put back as it was.";
        case kExitRollbackFailed: return "It failed, and putting things back failed too; run the installer again to finish putting them back.";
        case kExitBusy: return "Another installer is working on this install.";
        case kExitCancelled: return "Cancelled; everything was put back as it was.";
        case kExitElevation: return "Administrator rights were needed and not given.";
        case kExitDamaged: return "Some installed files are missing or changed.";
        case kExitJournalDamaged: return "The journal of an earlier change is damaged and cannot be read; nothing was changed (--repair --set-aside-damaged-journal sets it aside and checks every file).";
        default: return "Unknown exit code.";
    }
}

bool ParseChannelArg(const std::string& text, Channel& channel, bool& lts) {
    const std::string t = okay::str::LowerAscii(text);
    lts = false;
    if (t == "stable" || t == "latest") { channel = Channel::Stable; return true; }
    if (t == "lts") { channel = Channel::Stable; lts = true; return true; }
    if (t == "beta") { channel = Channel::Beta; return true; }
    if (t == "experimental" || t == "dev" || t == "test") { channel = Channel::Experimental; return true; }
    return false;
}

ServerChannel ServerChannelFor(Channel c, bool lts) {
    ServerChannel s;
    switch (c) {
        case Channel::Stable: s.name = lts ? "lts" : "latest"; break;
        case Channel::Beta:
            s.name = "latest";
            s.note = "There is no beta channel on the release server yet, so Beta gets the latest release.";
            break;
        case Channel::Experimental: s.name = "dev"; break;
    }
    return s;
}

bool ParseArgs(const std::vector<std::string>& args, Options& o, std::string& err) {
    o = Options();
    std::set<std::string> seen;
    auto setAction = [&](Action a, const std::string& flag) {
        if (o.action != Action::None) { err = "only one of --install, --modify, --repair, --verify, --update, --uninstall, --recover, --list and --sdks may be given (" + flag + ")"; return false; }
        o.action = a;
        return true;
    };
    for (std::size_t i = 0; i < args.size(); ++i) {
        std::string a = args[i];
        if (a == "--root") a = "--dir";
        if (a == "--accept-license") a = "--accept-licence";
        if (a == kMarker) { o.elevatedCopy = true; continue; }
        if (a.size() < 2 || a[0] != '-') { err = "unexpected word \"" + a + "\" (options start with --)"; return false; }
        if (a == "-h" || a == "/?") a = "--help";
        if (!seen.insert(a).second) { err = a + " was given twice"; return false; }
        auto value = [&](std::string& out) {
            if (i + 1 >= args.size() || args[i + 1].empty() || (args[i + 1].size() > 1 && args[i + 1][0] == '-' && args[i + 1][1] == '-')) {
                err = a + " needs a value";
                return false;
            }
            out = args[++i];
            return true;
        };
        std::string v;
        if (a == "--install") { if (!setAction(Action::Install, a)) return false; }
        else if (a == "--modify") { if (!setAction(Action::Modify, a)) return false; }
        else if (a == "--repair") { if (!setAction(Action::Repair, a)) return false; }
        else if (a == "--verify") { if (!setAction(Action::Verify, a)) return false; }
        else if (a == "--update") { if (!setAction(Action::Update, a)) return false; }
        else if (a == "--uninstall") { if (!setAction(Action::Uninstall, a)) return false; }
        else if (a == "--list") { if (!setAction(Action::List, a)) return false; }
        else if (a == "--sdks") { if (!setAction(Action::Sdks, a)) return false; }
        else if (a == "--json") o.json = true;
        else if (a == "--details") o.details = true;
        else if (a == "--targets") {
            if (!value(v)) return false;
            std::string terr;
            if (!sdk::ParseTargets(v, o.sdkTargets, terr)) { err = "--targets: " + terr; return false; }
        }
        else if (a == "--recover") {
            if (!setAction(Action::Recover, a) || !value(v)) return false;
            const std::string l = okay::str::LowerAscii(v);
            if (l == "finish") o.recover = RecoverChoice::Finish;
            else if (l == "undo") o.recover = RecoverChoice::Undo;
            else { err = "--recover takes finish or undo, not \"" + v + "\""; return false; }
        }
        else if (a == "--dir") { if (!value(o.dir)) return false; }
        else if (a == "--scope") {
            if (!value(v)) return false;
            const std::string l = okay::str::LowerAscii(v);
            if (l == "user") o.scope = Scope::PerUser;
            else if (l == "machine" || l == "system" || l == "everyone") o.scope = Scope::AllUsers;
            else { err = "--scope takes user or machine, not \"" + v + "\""; return false; }
            o.scopeGiven = true;
        }
        else if (a == "--components") {
            if (!value(v)) return false;
            o.componentsGiven = true;
            std::size_t s = 0;
            while (s <= v.size()) {
                std::size_t e = v.find(',', s);
                if (e == std::string::npos) e = v.size();
                std::string item = v.substr(s, e - s);
                while (!item.empty() && item.front() == ' ') item.erase(item.begin());
                while (!item.empty() && item.back() == ' ') item.pop_back();
                if (!item.empty() && okay::str::LowerAscii(item) != "none") o.components.push_back(item);
                s = e + 1;
            }
        }
        else if (a == "--channel") {
            if (!value(v)) return false;
            if (!ParseChannelArg(v, o.channel, o.lts)) { err = "--channel takes stable, beta, experimental (or lts, latest, dev), not \"" + v + "\""; return false; }
            o.channelGiven = true;
        }
        else if (a == "--quiet" || a == "-q") o.quiet = true;
        else if (a == "--log") { if (!value(o.log)) return false; }
        else if (a == "--accept-licence") o.acceptLicence = true;
        else if (a == "--payload") { if (!value(o.payload)) return false; }
        else if (a == "--source-url") { if (!value(o.sourceUrl)) return false; }
        else if (a == "--manifest-sha256") {
            if (!value(v)) return false;
            if (!IsHex64(v)) { err = "--manifest-sha256 needs 64 hex digits"; return false; }
            o.manifestSha256 = okay::str::LowerAscii(v);
        }
        else if (a == "--side-by-side") o.sideBySide = true;
        else if (a == "--set-aside-damaged-journal") o.setAsideJournal = true;
        else if (a == "--no-start-menu") o.startMenu = false;
        else if (a == "--desktop-shortcut") o.desktop = true;
        else if (a == "--help") o.help = true;
        else if (a == "--version") o.version = true;
        else { err = "unknown option " + a + " (see --help)"; return false; }
    }
    if (!o.payload.empty() && !o.sourceUrl.empty()) { err = "give --payload or --source-url, not both"; return false; }
    if (o.action == Action::Recover && o.quiet && o.recover == RecoverChoice::Ask) { err = "--recover needs finish or undo"; return false; }
    const bool needsDir = o.action == Action::Modify || o.action == Action::Repair || o.action == Action::Verify ||
                          o.action == Action::Update || o.action == Action::Uninstall;
    if (o.quiet && needsDir && o.dir.empty()) { err = std::string("--") + ActionName(o.action) + " --quiet needs --dir <the install's folder>"; return false; }
    if (o.quiet && o.action == Action::None && !o.help && !o.version) { err = "--quiet needs an action (--install, --modify, --repair, --verify, --update, --uninstall, --recover, --list or --sdks)"; return false; }
    if (o.setAsideJournal && o.action != Action::Repair) { err = "--set-aside-damaged-journal is only for --repair"; return false; }
    if ((o.json || o.details || o.sdkTargets) && o.action != Action::Sdks) { err = "--json, --details and --targets are only for --sdks"; return false; }
    if (o.componentsGiven && o.action != Action::Install && o.action != Action::Modify && o.action != Action::None) {
        err = "--components is only for --install and --modify";
        return false;
    }
    return true;
}

std::vector<std::string> ToArgs(const Options& o) {
    std::vector<std::string> a;
    if (o.action != Action::None) a.push_back(std::string("--") + ActionName(o.action));
    if (o.action == Action::Recover) a.push_back(o.recover == RecoverChoice::Finish ? "finish" : "undo");
    if (!o.dir.empty()) { a.push_back("--dir"); a.push_back(o.dir); }
    if (o.scopeGiven || o.scope == Scope::AllUsers) { a.push_back("--scope"); a.push_back(o.scope == Scope::AllUsers ? "machine" : "user"); }
    if (o.componentsGiven) {
        std::string c;
        for (const std::string& s : o.components) c += (c.empty() ? "" : ",") + s;
        a.push_back("--components");
        a.push_back(c.empty() ? "none" : c);
    }
    if (o.channelGiven) { a.push_back("--channel"); a.push_back(o.lts ? "lts" : ChannelName(o.channel)); }
    if (o.quiet) a.push_back("--quiet");
    if (!o.log.empty()) { a.push_back("--log"); a.push_back(o.log); }
    if (o.acceptLicence) a.push_back("--accept-licence");
    if (!o.payload.empty()) { a.push_back("--payload"); a.push_back(o.payload); }
    if (!o.sourceUrl.empty()) { a.push_back("--source-url"); a.push_back(o.sourceUrl); }
    if (!o.manifestSha256.empty()) { a.push_back("--manifest-sha256"); a.push_back(o.manifestSha256); }
    if (o.sideBySide) a.push_back("--side-by-side");
    if (o.setAsideJournal) a.push_back("--set-aside-damaged-journal");
    if (!o.startMenu) a.push_back("--no-start-menu");
    if (o.desktop) a.push_back("--desktop-shortcut");
    if (o.json) a.push_back("--json");
    if (o.details) a.push_back("--details");
    if (o.sdkTargets) { a.push_back("--targets"); a.push_back(sdk::TargetsText(o.sdkTargets)); }
    return a;
}

std::string UsageText() {
    return
        "OkayInstaller: installs, changes, repairs and removes OkaySpace.\n"
        "\n"
        "With no option the installer's window opens. With --quiet nothing is shown and the exit code says what happened.\n"
        "\n"
        "Actions (one at most):\n"
        "  --install               install (the default folder unless --dir is given)\n"
        "  --modify                add or remove optional components (--components)\n"
        "  --repair                put back every installed file that is missing or changed\n"
        "  --verify                only check the installed files (exit 12 when some are missing or changed)\n"
        "  --update                move the install in --dir to the version this installer carries\n"
        "  --uninstall             remove the install; projects, settings and your own files are kept\n"
        "  --recover finish|undo   finish or undo a change that was interrupted (a crash, a power cut)\n"
        "  --list                  list the installs on this computer\n"
        "  --sdks                  check the development tools (SDKs) for the platforms you make games for; only looks,\n"
        "                          never downloads or installs (with --json, --details, --targets windows,web,xbox,android|all)\n"
        "\n"
        "Options:\n"
        "  --dir <folder>          the install's folder (--root is the same)\n"
        "  --scope user|machine    for you only (the default; no administrator rights) or for everyone\n"
        "  --components a,b        the optional components to install (the required ones always are; none = no optional ones)\n"
        "  --channel <name>        stable (default), beta or experimental; lts for the LTS line of stable\n"
        "  --quiet                 no window; no questions\n"
        "  --log <file>            where the log goes (default: the installer's log folder)\n"
        "  --accept-licence        accept the licence (needed with --quiet --install)\n"
        "  --payload <file|folder> install from this payload container or folder (offline)\n"
        "  --source-url <url>      install from this address (online): <url>/install-manifest.json and the files below it;\n"
        "                          {channel} in the address becomes latest, lts or dev\n"
        "  --manifest-sha256 <hex> refuse an online manifest whose SHA-256 differs\n"
        "  --side-by-side          install next to other versions: the default folder gets the version number\n"
        "  --no-start-menu         no Start menu shortcut\n"
        "  --desktop-shortcut      also a desktop shortcut\n"
        "  --set-aside-damaged-journal\n"
        "                          with --repair: when the journal of an interrupted change is damaged and cannot be read,\n"
        "                          rename it to .okayinstall/txn-<date>.damaged (it is kept), then check every file and\n"
        "                          repair what is wrong. Nothing is ever undone from a damaged journal.\n"
        "  --help, --version\n"
        "\n"
        "Exit codes: 0 done, 1 unexpected error, 2 bad command line, 3 licence not accepted, 4 no files or refused files,\n"
        "5 folder cannot be used or nothing installed there, 6 checks before installing failed, 7 failed and put back,\n"
        "8 failed and could not be put back (run again), 9 another installer is busy, 10 cancelled and put back,\n"
        "11 administrator rights not given, 12 verify found missing or changed files, 13 the journal of an earlier change\n"
        "is damaged (see --set-aside-damaged-journal).\n";
}

}  // namespace okayinstall::app
