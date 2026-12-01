// okay backend status / okay backend migrate storage: the owner's tools for the move to AWS (docs/platform/okay_backend.md,
// section 20). They run on the owner's own computer; keys come from the environment only and are never printed (CLAUDE.md
// rule 15). Everything they send goes through OkayBackend's providers (okay/Backend/Supabase.hpp, okay/Backend/Aws.hpp); the
// copying itself is okay/Backend/Migrate.hpp.
#include "CliInternal.hpp"

#include "okay/Backend/Backend.hpp"
#include "okay/Backend/Migrate.hpp"
#include "okay/Platform/Account/AccountService.hpp"   // okay::account::DefaultConfigDir

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace okaycli::detail {
namespace {

namespace ob = okay::backend;

ob::Transport* g_testTransport = nullptr;

ob::Transport& Net() {
    static ob::HttpTransport http;
    return g_testTransport ? *g_testTransport : static_cast<ob::Transport&>(http);
}

std::string Env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

/// The Supabase project address: SUPABASE_URL, else the one built in (config/public-account.json).
std::string SupabaseUrl() {
    std::string u = Env("SUPABASE_URL");
#ifdef OKAY_DEFAULT_ACCOUNT_URL
    if (u.empty()) u = OKAY_DEFAULT_ACCOUNT_URL;
#endif
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

/// The switches: built in, this user's backend.json, the environment, then --config FILE on top.
bool LoadSwitches(const okay::CommandLine& cl, ob::Services& s, const Io& io) {
    s = ob::LoadServices(okay::account::DefaultConfigDir(std::filesystem::current_path()));
    if (!cl.Has("config")) return true;
    std::ifstream f(cl.Get("config"), std::ios::binary);
    std::stringstream ss;
    if (f) ss << f.rdbuf();
    if (!f || !ob::ApplyServicesJson(ss.str(), s)) {
        io.Warn("Cannot read " + cl.Get("config") + " as a backend.json (a JSON object).");
        return false;
    }
    s.sources.push_back(cl.Get("config"));
    return true;
}

const char* kServices[] = {"storage", "functions", "database", "auth"};

std::string Why(const ob::Response& r) {
    if (r.ok) return "answers (status " + std::to_string(r.status) + ")";
    if (r.reached) return "answers with status " + std::to_string(r.status);
    return "does not answer (" + (r.error.empty() ? std::string("no answer") : r.error) + ")";
}

int Status(const std::vector<std::string>& args, const Io& io) {
    okay::CommandLine cl;
    cl.Value("config", "FILE").Flag("json");
    if (!ParseArgs(cl, args, "backend status", io)) return 2;
    if (cl.Has("help")) { io.Say(HelpText("backend status")); return 0; }
    ob::Services s;
    if (!LoadSwitches(cl, s, io)) return 1;

    std::string sources;
    for (const std::string& x : s.sources) sources += (sources.empty() ? "" : ", ") + x;
    bool useSupabase = false, useAws = false;
    std::string lines, json = "{\"services\":{";
    for (int i = 0; i < 4; ++i) {
        const std::string name = kServices[i];
        const ob::ServiceMode wanted = s.Wanted(name), eff = s.Effective(name);
        if (eff != ob::ServiceMode::Aws) useSupabase = true;
        if (eff != ob::ServiceMode::Supabase) useAws = true;
        std::string note;
        if (wanted != eff)
            note = name == "storage" ? "  (set to " + std::string(ob::ServiceModeName(wanted)) + ", but config/backend.json has no AWS region and public bucket)"
                                     : "  (set to " + std::string(ob::ServiceModeName(wanted)) + ": its AWS side is not built yet, so it stays on Supabase)";
        lines += "  " + okaycli::detail::Pad(name, 10) + ob::ServiceModeName(eff) + note + "\n";
        json += std::string(i ? "," : "") + JsonText(name) + ":{\"wanted\":" + JsonText(ob::ServiceModeName(wanted)) +
                ",\"in_use\":" + JsonText(ob::ServiceModeName(eff)) + "}";
    }
    json += "}";
    bool allOk = true;

    const std::string sbUrl = SupabaseUrl();
    std::string sbLine = "Supabase: no project address (set SUPABASE_URL)";
    bool sbOk = false;
    if (!sbUrl.empty()) {
        ob::supabase::Storage sb(sbUrl, "", Net());
        const ob::Response r = sb.ReadPublic("releases", "VERSION.txt");
        sbOk = r.ok;
        sbLine = "Supabase: " + sbUrl + "  " + Why(r);
    }
    if (useSupabase && !sbOk) allOk = false;
    json += ",\"supabase\":{\"url\":" + JsonText(sbUrl) + ",\"in_use\":" + (useSupabase ? "true" : "false") + ",\"reachable\":" + (sbOk ? "true" : "false") + "}";

    const ob::aws::Credentials keys = ob::aws::Credentials::FromEnvironment();
    std::string awsLine;
    bool awsOk = false;
    if (!s.aws.Ready()) {
        awsLine = "AWS: not set up (config/backend.json \"aws\": region and publicBucket are empty)";
    } else {
        ob::aws::Storage st(s.aws, keys.Empty() ? ob::aws::Signer() : ob::aws::Signer::WithKeys(keys, s.aws.region), Net());
        // With a CDN: a public read through it. Without one: a signed read when keys are here, else S3's own public address.
        const ob::Response r = st.ReadPublic("releases", "VERSION.txt");
        awsOk = r.ok;
        awsLine = "AWS: region " + s.aws.region + ", public bucket " + s.aws.publicBucket +
                  (s.aws.cdn.empty() ? std::string(", no CDN") : ", CDN " + s.aws.cdn) + "  " + Why(r);
    }
    if (useAws && !awsOk) allOk = false;
    json += ",\"aws\":{\"configured\":" + std::string(s.aws.Ready() ? "true" : "false") + ",\"in_use\":" + (useAws ? "true" : "false") +
            ",\"reachable\":" + (awsOk ? "true" : "false") + ",\"keys_in_environment\":" + (keys.Empty() ? "false" : "true") +
            ",\"region\":" + JsonText(s.aws.region) + ",\"cdn\":" + JsonText(s.aws.cdn) + "}}";

    if (cl.Has("json")) { io.Say(json); return allOk ? 0 : 1; }
    io.Say("Online services (settings from: " + (sources.empty() ? std::string("defaults") : sources) + ")");
    io.Say(lines + sbLine);
    io.Say(awsLine);
    io.Say(std::string("AWS keys in this environment: ") + (keys.Empty() ? "no" : "yes (not shown)") + "; HMAC: " + ob::aws::sigv4::HmacName());
    if (!allOk) io.Warn("A provider that is in use does not answer (see above).");
    return allOk ? 0 : 1;
}

std::vector<std::string> SplitCommas(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s + ",") {
        if (c == ',') { if (!cur.empty()) v.push_back(cur); cur.clear(); }
        else if (c != ' ') cur += c;
    }
    return v;
}

int Migrate(const std::vector<std::string>& args, const Io& io) {
    if (args.empty() || args[0] == "--help" || args[0] == "-h") { io.Say(HelpText("backend migrate")); return args.empty() ? 2 : 0; }
    if (args[0] != "storage") {
        io.Warn("Only storage can be moved so far: okay backend migrate storage --from supabase --to aws");
        return 2;
    }
    okay::CommandLine cl;
    cl.Value("from", "PROVIDER").Value("to", "PROVIDER").Value("bucket", "NAMES").Value("prefix", "FOLDER").Value("journal", "FILE")
        .Value("config", "FILE").Flag("dry-run");
    if (!ParseArgs(cl, std::vector<std::string>(args.begin() + 1, args.end()), "backend migrate", io)) return 2;
    if (cl.Has("help")) { io.Say(HelpText("backend migrate")); return 0; }
    const std::string from = cl.Get("from"), to = cl.Get("to");
    if ((from != "supabase" && from != "aws") || (to != "supabase" && to != "aws") || from == to) {
        io.Warn("Say where from and where to: --from supabase --to aws (or --from aws --to supabase to go back).");
        return 2;
    }
    ob::Services s;
    if (!LoadSwitches(cl, s, io)) return 1;
    const bool dry = cl.Has("dry-run");

    // The Supabase side: the project address and the service key (lists and reads private buckets, writes when going back).
    const std::string sbUrl = SupabaseUrl(), sbKey = Env("SUPABASE_SERVICE_KEY");
    if (sbUrl.empty()) { io.Warn("No Supabase address: set SUPABASE_URL."); return 1; }
    if (sbKey.empty()) { io.Warn("Set SUPABASE_SERVICE_KEY in the environment (never in a file): listing every bucket needs it."); return 1; }
    auto supa = std::make_shared<ob::supabase::Storage>(sbUrl, sbKey, Net(), sbKey);

    // The AWS side: the public addresses from config/backend.json, the keys from the environment.
    const ob::aws::Credentials keys = ob::aws::Credentials::FromEnvironment();
    const bool awsNeeded = !(dry && from == "supabase");
    if (awsNeeded && !s.aws.Ready()) { io.Warn("AWS is not set up: fill in \"aws\" (region, publicBucket ...) in config/backend.json or pass --config."); return 1; }
    if (awsNeeded && keys.Empty()) { io.Warn("Set AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY in the environment (never in a file)."); return 1; }
    auto aws = std::make_shared<ob::aws::Storage>(s.aws, ob::aws::Signer::WithKeys(keys, s.aws.region), Net());

    ob::migrate::Options o;
    o.buckets = cl.Has("bucket") ? SplitCommas(cl.Get("bucket"))
                                 : std::vector<std::string>{"releases", "chat", "workshop", "avatars", "game-content", "projects"};
    o.prefix = cl.Get("prefix");
    if (!o.prefix.empty() && o.prefix.back() != '/') o.prefix += '/';
    o.dryRun = dry;
    o.journal = cl.Has("journal") ? cl.Get("journal") : "okay-migrate-" + from + "-to-" + to + ".journal";
    ob::Storage& src = from == "supabase" ? static_cast<ob::Storage&>(*supa) : static_cast<ob::Storage&>(*aws);
    ob::Storage& dst = to == "supabase" ? static_cast<ob::Storage&>(*supa) : static_cast<ob::Storage&>(*aws);

    io.Say(std::string(dry ? "Dry run: listing" : "Copying") + " storage from " + from + " to " + to + " (nothing is deleted on " + from + ")");
    const ob::migrate::Report rep = ob::migrate::CopyStorage(src, dst, o, [&io](const std::string& line) { io.Say("  " + line); });
    for (const std::string& p : rep.problems) io.Warn("  problem: " + p);
    io.Say("Found " + std::to_string(rep.listed) + " files; " + (dry ? "would copy " + std::to_string(rep.listed - rep.skipped)
                                                                      : "copied and checked " + std::to_string(rep.copied)) +
           ", already done " + std::to_string(rep.skipped) + ", failed " + std::to_string(rep.failed) + " (" +
           std::to_string(rep.bytes / 1024) + " KB).");
    if (!dry && rep.failed) io.Say("Run the same command again to retry what failed; what is in the journal (" + o.journal + ") is skipped.");
    return rep.failed ? 1 : 0;
}

} // namespace

void SetBackendTransportForTest(okay::backend::Transport* t) { g_testTransport = t; }

int BackendMain(const std::vector<std::string>& args, const Io& io) {
    if (args.empty() || args[0] == "--help" || args[0] == "-h" || args[0] == "help") { io.Say(HelpText("backend")); return 0; }
    const std::vector<std::string> more(args.begin() + 1, args.end());
    if (args[0] == "status") return Status(more, io);
    if (args[0] == "migrate") return Migrate(more, io);
    io.Warn("There is no okay backend command called \"" + args[0] + "\".\n" + HelpText("backend"));
    return 2;
}

} // namespace okaycli::detail
