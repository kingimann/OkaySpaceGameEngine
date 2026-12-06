// The installed-versions store: see VersionsManager.hpp. No SDL, ImGui or network code (downloads are injected).
#include "VersionsManager.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <ostream>
#include <set>
#include <sstream>

#include "OfficialGame.hpp"   // the strict JSON reader and the bundled SHA-256
#include "LongPathForm.hpp"   // SysPath / MakeDirs: install folders over 260 characters on Windows (stage 8)
#include "TestBuild.hpp"      // test builds (four-number versions): the real list ignores them, the dev list keeps only them
#include "okay/Backend/SupabaseRoutes.hpp"   // the releases bucket's public route (the updater's address; never follows a provider switch)
#include "okay/Core/FileCopy.hpp"   // CopyFileOver: copy_file with overwrite_existing fails over an existing file on Windows (MinGW)

namespace okayversions {
namespace {

using okayofficial::json::Reader;
using okayofficial::json::Value;

std::string Lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!std::isxdigit((unsigned char)c)) return false;
    return true;
}
/// Printable ASCII with none of the characters that could end a quote or start a path trick.
bool PlainText(const std::string& s, std::size_t maxLen) {
    if (s.empty() || s.size() > maxLen) return false;
    for (unsigned char c : s) {
        if (c < 0x21 || c > 0x7E) return false;
        if (std::strchr("\"'`\\<>|^", c)) return false;
    }
    return true;
}
bool Contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

std::string Num(std::uint64_t n) { return std::to_string((unsigned long long)n); }

}  // namespace

// ---- the files of a release ----------------------------------------------------------------------------------------------

const char* IndexName(Asset a) {
    switch (a) {
        case Asset::Editor: return "OkayEngine.exe";
        case Asset::Player: return "OkaySpacePlayer.exe";
        case Asset::Sdl: return "SDL2.dll";
        case Asset::Browser: return "OkaySpaceBrowser.exe";
        case Asset::ScriptEditor: return "OkaySpaceScriptEditor.exe";
        case Asset::VisualScript: return "OkaySpaceVisualScript.exe";
        case Asset::Console: return "OkayConsole.exe";
        case Asset::CommandLine: return "okay.exe";
    }
    return "";
}
std::string DiskName(Asset a) { return a == Asset::Editor ? std::string(okayver::EditorExeName()) : std::string(IndexName(a)); }

bool IsSafeFileName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    bool anyAlnum = false;
    for (unsigned char c : name) {
        if (std::isalnum(c)) anyAlnum = true;
        else if (c != '.' && c != '_' && c != '-') return false;
    }
    return anyAlnum;
}

// ---- versions.json -------------------------------------------------------------------------------------------------------

const Entry* Index::Find(const std::string& version) const {
    const std::string v = okayver::NormalizeVersion(version);
    if (v.empty()) return nullptr;
    for (const Entry& e : versions) if (e.version == v) return &e;
    return nullptr;
}

std::string ExpandTemplate(const std::string& tmpl, const std::string& version, const std::string& file) {
    std::string out;
    out.reserve(tmpl.size() + 32);
    for (std::size_t i = 0; i < tmpl.size();) {
        if (tmpl.compare(i, 9, "{version}") == 0) { out += version; i += 9; }
        else if (tmpl.compare(i, 6, "{file}") == 0) { out += file; i += 6; }
        else out += tmpl[i++];
    }
    return out;
}

bool IsAcceptableUrl(const std::string& url) {
    if (url.size() < 12 || url.size() > 2048) return false;
    const bool https = url.compare(0, 8, "https://") == 0;
    const bool local = url.compare(0, 17, "http://127.0.0.1:") == 0 || url.compare(0, 17, "http://127.0.0.1/") == 0 ||
                       url.compare(0, 17, "http://localhost:") == 0 || url.compare(0, 17, "http://localhost/") == 0;
    if (!https && !local) return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7F) return false;
        if (std::strchr("\"'`\\<>|^{}$()*", c)) return false;
    }
    return true;
}

std::string ParseVersionTxt(std::string_view text) {
    std::string line;
    std::size_t i = 0;
    while (i < text.size()) {                                   // the first line that has something on it
        std::size_t e = text.find('\n', i);
        if (e == std::string_view::npos) e = text.size();
        line = std::string(okayver::TrimSpace(text.substr(i, e - i)));
        i = e + 1;
        if (!line.empty()) break;
    }
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF && static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF) line.erase(0, 3);
    if (line.empty() || line.size() > 24 || line.find('.') == std::string::npos) return {};
    for (char c : line) if (!(c == '.' || (c >= '0' && c <= '9'))) return {};
    const std::string v = okayver::NormalizeVersion(line);
    return okay::testbuild::IsReleaseShaped(v) ? v : std::string();   // VERSION.txt and LTS.txt name releases: never a test build (four numbers)
}

std::string ReleasesBucketBase(std::string_view envOverride, std::string_view builtIn) {
    std::string s(!envOverride.empty() ? envOverride : builtIn);
    if (s.rfind("https://", 0) != 0 && s.rfind("http://127.0.0.1", 0) != 0) return {};
    while (!s.empty() && s.back() == '/') s.pop_back();
    if (IsGitHubUrl(s)) return {};                                  // never GitHub, even by mistake
    // The Supabase provider's public route for the releases bucket, always: installed launchers and editors have this address
    // built in, so it never follows the backend setting (OKAY_BACKEND / backend.json). docs/platform/okay_backend.md, section 17.
    const std::string base = s + okay::backend::supabase::routes::StoragePublic("releases", "");
    return IsAcceptableUrl(base + "x") ? base : std::string();
}

bool IsGitHubUrl(std::string_view url) {
    std::string u;
    for (char c : url) u += (char)std::tolower((unsigned char)c);
    std::size_t p = u.find("://");
    std::string host = u.substr(p == std::string::npos ? 0 : p + 3);
    const std::size_t hostEnd = host.find_first_of("/?#");
    std::string path = hostEnd == std::string::npos ? std::string() : host.substr(hostEnd);
    host = host.substr(0, hostEnd);
    if (const std::size_t at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    host = host.substr(0, host.find(':'));
    while (!host.empty() && host.back() == '.') host.pop_back();   // "github.com." is the same host
    auto endsWith = [&](const char* d) {
        const std::size_t n = std::strlen(d);
        return host == d + 1 || (host.size() >= n && host.compare(host.size() - n, n, d) == 0);
    };
    if (endsWith(".github.com") || endsWith(".githubusercontent.com") || endsWith(".github.io") ||   // github-ok: the detector that refuses GitHub addresses
        endsWith(".githubassets.com") || endsWith(".ghcr.io"))                                     // github-ok: (the same detector)
        return true;
    return endsWith(".jsdelivr.net") && path.rfind("/gh/", 0) == 0;   // github-ok: jsDelivr's /gh/ route serves files straight from GitHub
}

LatestRelease ResolveLatestRelease(const std::string& bucketBase, const FetchTextFn& fetch) {
    LatestRelease r;
    std::string base = bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';
    if (base.empty() || !IsAcceptableUrl(base + "x") || IsGitHubUrl(base)) { r.error = kNoUpdateServer; return r; }
    std::string body;
    if (!fetch || !fetch(base + "VERSION.txt", body)) { r.error = "Couldn't reach the update server (offline?)."; return r; }
    r.version = ParseVersionTxt(body);
    if (r.version.empty()) { r.error = "The update server did not say which version is the newest."; return r; }
    r.base = base + "v" + r.version + "/";
    return r;
}

Index ParseIndex(std::string_view text, IndexKind kind) {
    Index idx;
    auto bad = [&](const std::string& why) {
        idx.ok = false;
        idx.error = why;
        idx.versions.clear();
        return idx;
    };
    if (text.size() > kMaxIndexBytes) return bad("The version list is far bigger than it should be.");
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) text.remove_prefix(3);
    const std::string s(text);
    Value root;
    if (!Reader(s).Parse(root) || root.kind != Value::Object) return bad("The version list is not valid JSON.");

    const Value* sch = root.get("schema");
    std::uint64_t schema = 0;
    if (!sch || sch->kind != Value::Number) return bad("The version list does not say which format it is in.");
    if (!okayofficial::ParseSize(sch, schema)) return bad("The version list is in a format this launcher does not know.");
    idx.schema = schema > (std::uint64_t)INT_MAX ? INT_MAX : (int)schema;
    if (schema != 1)
        return bad("The version list is in format " + Num(schema) + ", which this launcher does not read. Update the launcher.");

    // Each kind of list names only its own kind of version (a real list never a test build, the test builds' list only test builds).
    auto ofThisList = [&](const std::string& version) {
        return kind == IndexKind::Stable ? okay::testbuild::IsReleaseShaped(version) : okay::testbuild::IsTestVersion(version);
    };
    auto head = [&](const char* key) -> std::string {
        const Value* v = root.get(key);
        if (!v || v->kind != Value::String) return {};
        const std::string n = okayver::NormalizeVersion(v->str);
        return n == v->str && ofThisList(n) ? n : std::string();
    };
    idx.latest = head("latest");
    idx.lts = head("lts");

    // An "archive" field (a GitHub download pattern written by older publish scripts) is ignored on purpose: the programs never
    // download from GitHub (owner decision 2026-11-20). Only the bucket is used.
    if (const Value* b = root.get("bucketPath"); b && b->kind == Value::String && PlainText(b->str, 128) && Contains(b->str, "{file}") &&
                                                 !Contains(b->str, "..") && !Contains(b->str, "://") && b->str[0] != '/')
        idx.bucketPath = b->str;

    const Value* vs = root.get("versions");
    std::set<std::string> seen;
    if (vs && vs->kind == Value::Array) {
        std::size_t scanned = 0;
        for (const Value& ev : vs->arr) {
            if (++scanned > kMaxIndexVersions * 4 || idx.versions.size() >= kMaxIndexVersions) break;
            if (ev.kind != Value::Object) continue;
            const Value* ver = ev.get("version");
            if (!ver || ver->kind != Value::String) continue;
            const std::string v = okayver::NormalizeVersion(ver->str);
            if (v.empty() || v != ver->str || !ofThisList(v) || !seen.insert(v).second) continue;
            Entry e;
            e.version = v;
            if (const Value* c = ev.get("channel"); c && c->kind == Value::String && (c->str == "latest" || c->str == "lts")) e.channel = c->str;
            if (const Value* d = ev.get("date"); d && d->kind == Value::String && d->str.size() <= 32 && PlainText(d->str, 32)) e.date = d->str;
            if (const Value* b = ev.get("inBucket"); b && b->kind == Value::Bool) e.inBucket = b->b;
            if (const Value* mc = ev.get("mainCount"); mc && mc->kind == Value::Number) {   // the build's place on main (0 / missing / junk = not known)
                std::uint64_t n = 0;
                if (okayofficial::ParseSize(mc, n) && n <= (1ull << 40)) e.mainCount = n;
            }
            if (const Value* ms = ev.get("mainSha"); ms && ms->kind == Value::String && ms->str.size() <= 64) e.mainSha = okay::testbuild::CleanSha(ms->str);
            if (kind == IndexKind::TestBuilds) {   // where the build came from: cleaned, display-only (anything unusable is simply left out)
                auto text = [&](const char* key) -> std::string_view {
                    const Value* t = ev.get(key);
                    return t && t->kind == Value::String && t->str.size() <= 512 ? std::string_view(t->str) : std::string_view();
                };
                e.branch = okay::testbuild::CleanBranch(text("branch"));
                e.sha = okay::testbuild::CleanSha(text("sha"));
                e.note = okay::testbuild::CleanLine(text("note"));
            }
            if (const Value* fs_ = ev.get("files"); fs_ && fs_->kind == Value::Object) {
                for (const auto& kv : fs_->obj) {
                    if (e.files.size() >= 16) break;
                    if (!IsSafeFileName(kv.first) || kv.second.kind != Value::Object) continue;
                    FileInfo fi;
                    std::uint64_t size = 0;
                    const bool haveSize = okayofficial::ParseSize(kv.second.get("size"), size) && size > 0 && size <= kMaxFileBytes;
                    if (const Value* h = kv.second.get("sha256"); h && h->kind == Value::String && IsHex64(h->str)) fi.sha256 = Lower(h->str);
                    if (!haveSize) continue;          // a file whose size is not believable is left out (it will be treated as unlisted)
                    fi.size = size;
                    e.files[kv.first] = fi;
                }
            }
            idx.versions.push_back(std::move(e));
        }
    }
    std::stable_sort(idx.versions.begin(), idx.versions.end(),
                     [](const Entry& a, const Entry& b) { return okayver::CompareVersions(a.version, b.version) > 0; });
    if (idx.latest.empty()) for (const Entry& e : idx.versions) if (e.channel == "latest") { idx.latest = e.version; break; }
    if (idx.lts.empty()) for (const Entry& e : idx.versions) if (e.channel == "lts") { idx.lts = e.version; break; }
    idx.ok = true;
    return idx;
}

Index FallbackIndex(const std::string& latestTxt, const std::string& ltsTxt, bool bucketAvailable) {
    Index idx;
    idx.fallback = true;
    idx.schema = 0;
    idx.latest = ParseVersionTxt(latestTxt);
    idx.lts = ParseVersionTxt(ltsTxt);
    auto add = [&](const std::string& v, const char* channel) {
        if (v.empty() || idx.Find(v)) return;
        Entry e;
        e.version = v;
        e.channel = channel;
        e.inBucket = bucketAvailable;
        idx.versions.push_back(std::move(e));
    };
    add(idx.latest, "latest");
    add(idx.lts, "lts");
    std::stable_sort(idx.versions.begin(), idx.versions.end(),
                     [](const Entry& a, const Entry& b) { return okayver::CompareVersions(a.version, b.version) > 0; });
    if (idx.versions.empty()) { idx.ok = false; idx.error = "No version information could be read."; return idx; }
    idx.ok = true;
    return idx;
}

namespace {
std::string Fetch(const FetchTextFn& fetch, const std::string& url) {
    std::string body;
    if (!fetch || !IsAcceptableUrl(url) || !fetch(url, body) || body.size() > kMaxIndexBytes) return {};
    return body;
}
void AddHead(Index& idx, const std::string& version, const char* channel, bool inBucket) {
    if (version.empty() || idx.Find(version)) return;
    Entry e;
    e.version = version;
    e.channel = channel;
    e.inBucket = inBucket;
    idx.versions.push_back(std::move(e));
    std::stable_sort(idx.versions.begin(), idx.versions.end(),
                     [](const Entry& a, const Entry& b) { return okayver::CompareVersions(a.version, b.version) > 0; });
}
}  // namespace

Index LoadIndex(const Sources& src, const FetchTextFn& fetch) {
    std::string base = src.bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';
    const bool haveBucket = IsAcceptableUrl(base + "x");
    if (!haveBucket) base.clear();
    std::string why = "The full version list is not available.";
    if (haveBucket) {
        const std::string body = Fetch(fetch, base + "versions.json");
        if (body.empty()) why = "The version list could not be downloaded.";
        else {
            // With a trusted key built in, the index counts only when its signature verifies. A refusal is final: it never falls back
            // to the unsigned VERSION.txt heads, so a forged index cannot be replaced by a "softer" one that still offers installs.
            okayupdate::Verdict sig;
            if (!src.trustedKeys.empty()) sig = okayupdate::Check(src.trustedKeys, body, Fetch(fetch, base + okayupdate::kSigName));
            if (!sig.Accepts()) {
                Index refused;
                refused.signatureRefused = true;
                refused.error = sig.message;
                return refused;
            }
            Index idx = ParseIndex(body);
            idx.signedByPublisher = sig.kind == okayupdate::Kind::Valid;
            if (idx.ok && idx.signedByPublisher && !src.floorFile.empty()) {   // a replayed old (but really signed) list is refused; a newer one raises the floor
                const std::string floor = okayupdate::ReadFloor(src.floorFile);
                if (const std::string replay = okayupdate::ReplayProblem(floor, idx.latest); !replay.empty()) {
                    Index refused;
                    refused.signatureRefused = true;
                    refused.error = replay;
                    return refused;
                }
                if (floor.empty() || okayver::CompareVersions(idx.latest, floor) > 0) okayupdate::WriteFloor(src.floorFile, idx.latest);
            }
            if (idx.ok) {
                const std::string v = ParseVersionTxt(Fetch(fetch, base + "VERSION.txt")), l = ParseVersionTxt(Fetch(fetch, base + "LTS.txt"));
                if (!v.empty() && okayver::CompareVersions(v, idx.latest) > 0) { idx.latest = v; AddHead(idx, v, "latest", true); }
                if (!l.empty() && (idx.lts.empty() || okayver::CompareVersions(l, idx.lts) > 0)) { idx.lts = l; AddHead(idx, l, "lts", true); }
                return idx;
            }
            why = idx.error;
        }
    }
    if (!haveBucket) {                                               // a build mistake: said plainly, never shown as "nothing to install"
        Index none;
        none.error = kNoUpdateServer;
        return none;
    }
    const std::string latestTxt = Fetch(fetch, base + "VERSION.txt"), ltsTxt = Fetch(fetch, base + "LTS.txt");
    Index idx = FallbackIndex(latestTxt, ltsTxt, haveBucket);
    if (!idx.ok) {
        idx.error = "Couldn't reach the version list. Check your internet connection and try again.";
        return idx;
    }
    idx.note = why + " Only the newest versions are shown, and their downloads can't be checked automatically.";
    return idx;
}

namespace {
/// A size and a 64-hex SHA-256 for every program the in-place updater replaces: the only test builds that are ever offered.
bool HasAllChecksums(const Entry& e) {
    for (const char* name : {"OkayEngine.exe", "OkaySpacePlayer.exe", "OkaySpace.exe"}) {
        const auto it = e.files.find(name);
        if (it == e.files.end() || it->second.size == 0 || it->second.sha256.size() != 64) return false;
    }
    return true;
}
}  // namespace

Index LoadDevIndex(const Sources& src, const FetchTextFn& fetch) {
    Index out;
    auto refuse = [&](const std::string& why) { out.ok = false; out.error = why; return out; };
    std::string base = src.bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';
    if (!IsAcceptableUrl(base + "x")) return refuse("No update server is configured, so there are no test builds.");
    base += std::string(okay::testbuild::kArea) + "/";                  // <bucket>/dev/ : the only place this function ever reads
    const std::string body = Fetch(fetch, base + okay::testbuild::kIndexName);
    if (body.empty()) return refuse("The list of test builds could not be downloaded (none may be published yet).");
    // The same signature rule as the real list, and a refusal is final: nothing softer to fall back to.
    okayupdate::Verdict sig;
    if (!src.trustedKeys.empty()) sig = okayupdate::Check(src.trustedKeys, body, Fetch(fetch, base + okayupdate::kSigName));
    if (!sig.Accepts()) {
        out.signatureRefused = true;
        out.error = sig.message;
        return out;
    }
    Index idx = ParseIndex(body, IndexKind::TestBuilds);
    idx.signedByPublisher = sig.kind == okayupdate::Kind::Valid;
    if (!idx.ok) return idx;
    idx.lts.clear();
    idx.latest = TestBuildHead(idx, "");                                 // the newest installable MAIN build; a branch build never is the head
    return idx;
}

std::string TestBuildHead(const Index& testBuilds, const std::string& running) {
    if (!testBuilds.ok) return {};
    const std::string cur = okayver::NormalizeVersion(running);
    for (const Entry& e : testBuilds.versions) {                        // newest first (ParseIndex sorts)
        if (!okay::testbuild::IsTestVersion(e.version) || !okay::testbuild::IsMainBranch(e.branch) || !e.inBucket || !HasAllChecksums(e)) continue;
        // The newest installable main build, and only when it is newer than what runs: never back down to a lower number by itself (a person on a
        // branch build that finished later waits for the next main build, which always gets a higher number).
        return (cur.empty() || okayver::CompareVersions(e.version, cur) > 0) ? e.version : std::string();
    }
    return {};
}

std::string PickHighlight(const Index& index, const std::string& requested) {
    const std::string v = okayver::NormalizeVersion(requested);
    if (v.empty()) return {};
    if (index.Find(v)) return v;
    if (!index.lts.empty() && okayver::SameLine(index.lts, v)) return index.lts;
    for (const Entry& e : index.versions)           // newest first
        if (okayver::SameLine(e.version, v)) return e.version;
    return {};
}

// ---- the Versions page's model ---------------------------------------------------------------------------------------------

RequestBanner DescribeRequest(const std::string& requestedIn, const std::string& running, const std::vector<std::string>& installed,
                              bool listReady, bool listOk, const std::string& highlight) {
    RequestBanner b;
    const std::string requested = okayver::NormalizeVersion(requestedIn);
    if (requested.empty()) return b;
    const std::string line = okayver::LineLabel(requested);
    auto shown = [](const std::string& v) { return okay::testbuild::DisplayVersion(v); };
    std::string match;
    for (const std::string& v : installed) if (okayver::SameLine(v, requested)) { match = okayver::NormalizeVersion(v); break; }
    const std::string cur = okayver::NormalizeVersion(running);
    // The running editor first: a request for its own line (v2.903.x while v2.903.8.114, a test build of that line, runs) needs nothing
    // installed. Without this the banner asked the person to install the release they were already on (owner, 2026-11-25).
    if (!cur.empty() && okayver::SameLine(cur, requested)) {
        b.kind = RequestBanner::Running;
        b.text = "You're running " + shown(cur) + ", which is " + line + ", so it opens projects of that version. Nothing else has to be installed.";
    } else if (!match.empty()) {
        b.kind = RequestBanner::Installed;
        b.text = line + " is already installed (" + shown(match) + "). Projects of that version can be opened with it from their Open with menu.";
    } else if (!listReady) {
        b.kind = RequestBanner::Looking;
        b.text = "Looking for " + line + " in the version list\xE2\x80\xA6";
    } else if (!highlight.empty()) {
        b.kind = RequestBanner::Install;
        b.text = "The editor needs " + line + " to open that project with its own version. Install " + shown(highlight) + " below.";
    } else if (!listOk) {
        b.kind = RequestBanner::Unreadable;
        b.text = line + " isn't installed, and the version list can't be read right now, so it can't be installed from here.";
    } else {
        b.kind = RequestBanner::NotListed;
        b.text = line + " isn't installed, and it isn't one of the newest " + std::to_string(kInstallableReleases) +
                 " releases that can be installed here, so it can't be installed from here.";
    }
    return b;
}

std::vector<const Entry*> InstallableWindow(const Index& list, bool testBuilds) {
    std::vector<const Entry*> out;
    if (!list.ok) return out;
    const std::size_t n = testBuilds ? (std::size_t)okay::testbuild::kKept : kInstallableReleases;
    for (const Entry& e : list.versions) {   // newest first (ParseIndex sorts); each list holds only its own kind, checked again here
        if (testBuilds ? !okay::testbuild::IsTestVersion(e.version) : !okay::testbuild::IsReleaseShaped(e.version)) continue;
        out.push_back(&e);
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry* a, const Entry* b) { return okayver::CompareVersions(a->version, b->version) > 0; });
    if (out.size() > n) out.resize(n);
    return out;
}

std::vector<AvailableRow> AvailableRows(const Index& releases, const Index& testBuilds, const std::string& running,
                                        const std::vector<std::string>& installed, std::uint64_t runningMainCount, const std::string& skipped) {
    const std::string cur = okayver::NormalizeVersion(running), skip = okayver::NormalizeVersion(skipped);
    const bool onTestBuild = okay::testbuild::IsTestVersion(cur);
    std::set<std::string> have;
    for (const std::string& v : installed) have.insert(okayver::NormalizeVersion(v));
    std::vector<AvailableRow> rows;
    auto add = [&](const Index& idx, bool test) {
        for (const Entry* ep : InstallableWindow(idx, test)) {
            const Entry& e = *ep;
            if (e.version == cur || have.count(e.version)) continue;
            AvailableRow r;
            r.entry = &e;
            r.testBuild = test;
            r.downloadable = e.inBucket;
            const auto ed = e.files.find(IndexName(Asset::Editor));
            r.checkable = ed != e.files.end() && ed->second.sha256.size() == 64;
            auto part = [&](const std::string& s) { if (!s.empty()) r.detail += (r.detail.empty() ? "" : "  \xC2\xB7  ") + s; };
            part(e.date);
            std::uint64_t bytes = 0;
            for (Asset a : kReleaseAssets) {
                const auto it = e.files.find(IndexName(a));
                if (it != e.files.end()) bytes += it->second.size;
            }
            r.bytes = bytes;
            if (bytes) part("about " + HumanSize(bytes));
            if (test) part(okay::testbuild::Title(e.branch, e.sha));
            if (!e.inBucket) part(test ? "no longer on the download server: can't be downloaded any more"
                                       : "older than the download server: can't be downloaded any more");
            else part("from the OkaySpace download server");
            if (!r.checkable) part("no checksum: can't be installed here");
            if (!test && !idx.lts.empty() && e.version == idx.lts) part("only gets fixes");
            if (!test && onTestBuild && okay::testbuild::ContentAhead(e.mainCount, runningMainCount) == okay::testbuild::Ahead::No)
                part("older than your test build");   // its place on main is not after the running test build's (both known)
            if (!test && !onTestBuild && !cur.empty() && okayver::CompareVersions(e.version, cur) < 0) {
                r.older = true;
                part("older than the version you're running");
            }
            if (!skip.empty() && e.version == skip) part("skipped");
            rows.push_back(std::move(r));
        }
    };
    add(releases, false);   // two groups, each newest first: the releases, then the test builds
    add(testBuilds, true);
    return rows;
}

// ---- the plan --------------------------------------------------------------------------------------------------------------

std::uint64_t InstallPlan::totalBytes() const {
    std::uint64_t n = 0;
    for (const PlanFile& f : files) n += f.size;
    return n;
}

InstallPlan PlanInstall(const Index& index, const std::string& versionIn, const std::string& bucketBase, const fs::path& localSdl,
                        bool requireSdl) {
    InstallPlan p;
    auto fail = [&](const std::string& why) { p.ok = false; p.error = why; p.files.clear(); return p; };
    p.version = okayver::NormalizeVersion(versionIn);
    if (p.version.empty()) return fail("\"" + versionIn + "\" is not a version number.");
    if (!index.ok) return fail(index.error.empty() ? "The version list is not available." : index.error);
    const Entry* e = index.Find(p.version);
    Entry synth;
    if (!e) {
        if (p.version != index.latest && p.version != index.lts) return fail("v" + p.version + " is not in the version list.");
        synth.version = p.version;
        synth.inBucket = true;
        e = &synth;
    }
    std::string base = bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';

    for (Asset a : kReleaseAssets) {
        PlanFile f;
        f.asset = a;
        f.indexName = IndexName(a);
        f.diskName = DiskName(a);
        const auto it = e->files.find(f.indexName);
        const bool listed = it != e->files.end();
        if (listed) { f.size = it->second.size; f.sha256 = it->second.sha256; }
        f.verified = listed && f.sha256.size() == 64;
        if (a == Asset::Sdl && !listed) {                       // not in the index: the launcher's own copy (same SDL 2.x)
            std::error_code ec;
            if (!localSdl.empty() && fs::is_regular_file(okaylongpath::SysPath(localSdl), ec)) {
                f.localCopy = localSdl;
                f.verified = true;
                const std::uintmax_t sz = fs::file_size(okaylongpath::SysPath(localSdl), ec);
                f.size = ec ? 0 : (std::uint64_t)sz;
                p.files.push_back(f);
            } else if (requireSdl) {
                return fail("SDL2.dll is not in the version list, and there is no SDL2.dll next to the launcher to copy.");
            }
            continue;
        }
        // The tool programs are optional: a list from before they were published (or one without a usable checksum for a tool) installs the
        // version without that tool; a tool is never downloaded unchecked.
        if (IsToolAsset(a) && !f.verified) continue;
        auto add = [&](const std::string& url) {
            if (IsAcceptableUrl(url) && std::find(f.urls.begin(), f.urls.end(), url) == f.urls.end()) f.urls.push_back(url);
        };
        if (e->inBucket && !base.empty()) add(base + ExpandTemplate(index.bucketPath, p.version, f.indexName));
        if (f.urls.empty())
            return fail(e->inBucket ? "There is nowhere to download v" + p.version + " from (no update server is built into this program)."
                                    : "v" + p.version + " is not on the OkaySpace download server (it is older than the server), so it can't be downloaded any more.");
        if (!f.verified)   // REQUIRED: a download with no SHA-256 in the index is refused here, before anything is fetched
            return fail(f.indexName + " has no checksum in the version list" + (index.fallback ? " (versions.json could not be read from the release server)" : e == &synth ? " (v" + p.version + " is not in versions.json yet)" : "") +
                        ", so v" + p.version + " cannot be checked and was not installed. Updates are never installed without a checksum.");
        p.files.push_back(f);
    }
    p.ok = true;
    return p;
}

InstallPlan PlanInstall(const Index& releases, const Index& testBuilds, const std::string& version, const std::string& bucketBase,
                        const fs::path& localSdl, bool requireSdl) {
    const bool test = okay::testbuild::IsTestVersion(version);
    const Index& list = test ? testBuilds : releases;
    // Listed but older than the newest 3 of its kind: not offered, not installed. (The long-term-support head is the exception: the Update channel
    // card installs it next to a newer launcher, whatever its age.)
    if (list.ok && list.Find(okayver::NormalizeVersion(version)) && !(!test && okayver::NormalizeVersion(version) == releases.lts)) {
        bool inWindow = false;
        for (const Entry* e : InstallableWindow(list, test)) if (e->version == okayver::NormalizeVersion(version)) inWindow = true;
        if (!inWindow) {
            InstallPlan p;
            p.version = okayver::NormalizeVersion(version);
            p.error = "Only the newest " + std::to_string(test ? (std::size_t)okay::testbuild::kKept : kInstallableReleases) + (test ? " test builds" : " releases") +
                      " can be installed here, and v" + p.version + " is older than those.";
            return p;
        }
    }
    if (!test) return PlanInstall(releases, version, bucketBase, localSdl, requireSdl);
    if (!testBuilds.ok) {
        InstallPlan p;
        p.version = okayver::NormalizeVersion(version);
        p.error = "v" + p.version + " is a test build, and the list of test builds is not available. Switch Get test builds on to install test builds.";
        return p;
    }
    std::string base = bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';
    if (!base.empty()) base += std::string(okay::testbuild::kArea) + "/";   // <bucket>/dev/ : the test builds' files (LoadDevIndex)
    return PlanInstall(testBuilds, version, base, localSdl, requireSdl);
}

// ---- installing ------------------------------------------------------------------------------------------------------------

const char* OutcomeName(Outcome o) {
    switch (o) {
        case Outcome::Installed: return "Installed";
        case Outcome::AlreadyInstalled: return "AlreadyInstalled";
        case Outcome::Removed: return "Removed";
        case Outcome::Cancelled: return "Cancelled";
        case Outcome::NotEnoughSpace: return "NotEnoughSpace";
        case Outcome::Failed: return "Failed";
        case Outcome::Refused: return "Refused";
        case Outcome::Skipped: return "Skipped";
    }
    return "?";
}

std::string VerifyFile(const fs::path& path, std::uint64_t size, const std::string& sha256) {
    std::error_code ec;
    if (!fs::is_regular_file(okaylongpath::SysPath(path), ec)) return "the file is missing";
    const std::uintmax_t got = fs::file_size(okaylongpath::SysPath(path), ec);
    if (ec) return "its size can't be read";
    if (size != 0 && got != size) return "it is " + Num(got) + " bytes, not the " + Num(size) + " it should be";
    if (!sha256.empty()) {
        const std::string h = okayofficial::FileSha256(okaylongpath::SysPath(path));
        if (h.empty()) return "it can't be read to check it";
        if (h != sha256) return "its checksum does not match";
    }
    return {};
}


// ---- each installed version, for the Versions page ------------------------------------------------------------------------------

bool MarkUsed(const fs::path& launcherDir, const std::string& versionIn, long long unixSeconds) {
    const std::string v = okayver::NormalizeVersion(versionIn);
    if (v.empty() || unixSeconds <= 0) return false;
    bool installed = false;
    for (const std::string& i : okayver::InstalledVersions(launcherDir)) if (i == v) installed = true;
    if (!installed) return false;
    const fs::path file = okayver::VersionsDir(launcherDir) / v / kLastUsedFile;
    std::ofstream out(okaylongpath::SysPath(file), std::ios::binary | std::ios::trunc);   // (a long path works on Windows too)
    out << unixSeconds << "\n";
    out.flush();
    return (bool)out;
}

long long ReadLastUsed(const fs::path& versionDir) {
    std::ifstream in(okaylongpath::SysPath(versionDir / kLastUsedFile), std::ios::binary);
    std::string line;
    if (!in || !std::getline(in, line) || line.empty() || line.size() > 18) return 0;
    long long n = 0;
    for (char c : line) {
        if (c == '\r') break;
        if (c < '0' || c > '9') return 0;
        n = n * 10 + (c - '0');
    }
    return n;
}

std::string LastUsedText(long long then, long long now) {
    if (then <= 0) return "Last used: not recorded yet";
    const long long days = now > then ? (now - then) / 86400 : 0;
    if (days == 0) return "Last used today";
    if (days == 1) return "Last used yesterday";
    return "Last used " + std::to_string(days) + " days ago";
}

std::vector<std::string> ProjectsMadeWith(const std::string& version, const std::vector<ProjectStamp>& projects) {
    std::vector<std::string> out;
    const std::string v = okayver::NormalizeVersion(version);
    if (v.empty()) return out;
    for (const ProjectStamp& p : projects) {
        const std::string pv = okayver::NormalizeVersion(p.version);
        if (!pv.empty() && okayver::SameLine(pv, v)) out.push_back(p.name);
    }
    return out;
}

std::string ProjectsLine(const std::string& version, const std::vector<std::string>& names, std::size_t max) {
    const std::string line = okayver::LineLabel(version);
    if (names.empty()) return "No projects saved with " + line + " in your project list";
    std::string s = "Projects saved with " + line + ": ";
    const std::size_t n = std::min(names.size(), std::max<std::size_t>(max, 1));
    for (std::size_t i = 0; i < n; ++i) s += (i ? ", " : "") + names[i];
    if (names.size() > n) s += " and " + std::to_string(names.size() - n) + " more";
    return s;
}

RemoveCheck CheckRemove(const std::string& versionIn, const RemoveGuards& g, const std::string& defaultEditor,
                        const std::vector<std::string>& installed) {
    RemoveCheck rc;
    const std::string v = okayver::NormalizeVersion(versionIn);
    const std::string shown = okay::testbuild::DisplayVersion(v);
    if (v == okayver::NormalizeVersion(g.running) || v == okayver::NormalizeVersion(g.launcher)) {
        rc.kind = RemoveCheck::Blocked;
        rc.reason = shown + " is the version you're running, so it can't be removed.";
        return rc;
    }
    if (g.inUse && g.inUse(v)) {
        rc.kind = RemoveCheck::Blocked;
        rc.reason = "An editor of " + shown + " is open. Close it, then remove this version.";
        return rc;
    }
    const std::string def = okayver::NormalizeVersion(defaultEditor);
    for (const auto& k : g.keep) {
        const std::string kv = okayver::NormalizeVersion(k.first);
        if (kv != v || kv == def) continue;
        rc.kind = RemoveCheck::Blocked;
        rc.reason = shown + " can't be removed: " + k.second;
        return rc;
    }
    if (!def.empty() && def == v) {
        rc.kind = RemoveCheck::NeedsNewDefault;
        rc.reason = shown + " is your default editor (it opens projects that have no version yet). Choose the new default editor first.";
        rc.newDefaults.push_back("");
        std::vector<std::string> others;
        for (const std::string& i : installed) {
            const std::string iv = okayver::NormalizeVersion(i);
            if (!iv.empty() && iv != v) others.push_back(iv);
        }
        std::stable_sort(others.begin(), others.end(), [](const std::string& a, const std::string& b) { return okayver::CompareVersions(a, b) > 0; });
        for (const std::string& o : others) rc.newDefaults.push_back(o);
    }
    return rc;
}

TopStatus DescribeTop(const std::string& currentIn, bool needsRepair, bool listReady, const Index& releases, Channel channel,
                      const std::string& testHead, const std::string& skippedIn) {
    TopStatus t;
    const std::string cur = okayver::NormalizeVersion(currentIn), skipped = okayver::NormalizeVersion(skippedIn);
    if (cur.empty()) {
        t.kind = TopStatus::DevBuild;
        t.label = "Development build";
        t.sentence = "This build was not published, so there is nothing to compare it with or check its files against.";
        return t;
    }
    if (needsRepair) {
        t.kind = TopStatus::NeedsRepair;
        t.label = "Needs a repair";
        t.sentence = "Some programs are missing or another version. Repair downloads them again.";
        return t;
    }
    if (!listReady) { t.kind = TopStatus::Checking; t.label = "Checking for updates\xE2\x80\xA6"; return t; }
    if (!releases.ok) {
        t.kind = TopStatus::Unknown;
        t.label = "Couldn't check for updates";
        t.sentence = releases.error.empty() ? std::string("The version list could not be read.") : releases.error;
        return t;
    }
    std::string next;
    const ChannelDecision d = DecideChannel(channel, cur, releases.latest, releases.lts, {});
    if (d.kind == ChannelDecision::UpdateInPlace) next = d.version;
    const std::string th = okayver::NormalizeVersion(testHead);
    if (!th.empty() && okayver::CompareVersions(th, cur) > 0 && (next.empty() || okayver::CompareVersions(th, next) > 0)) next = th;
    if (!next.empty() && next != skipped) {
        t.kind = TopStatus::UpdateAvailable;
        t.version = next;
        t.label = "Update available: " + okay::testbuild::DisplayVersion(next);
        t.sentence = "Update now replaces this version. Your projects and settings stay.";
        return t;
    }
    t.kind = TopStatus::UpToDate;
    t.label = "Up to date";
    t.sentence = channel == Channel::Lts ? "You're on the newest version of the long-term-support line you follow." : "You have the newest version.";
    return t;
}

std::string AvailableAction(const std::string& rowVersion, const TopStatus& top) {
    const std::string v = okayver::NormalizeVersion(rowVersion);
    if (top.kind == TopStatus::UpdateAvailable && v == top.version) return "Update to " + okay::testbuild::DisplayVersion(v);
    return "Install beside";
}

SpaceCheck CheckSpace(std::uint64_t need, std::uint64_t freeBytes, bool freeKnown) {
    SpaceCheck s;
    if (!freeKnown || need == 0) return s;
    if (freeBytes >= need + kInstallMargin) return s;
    s.fits = false;
    s.text = "Not enough free space: this needs " + HumanSize(need + kInstallMargin) + " and only " + HumanSize(freeBytes) +
             " is free on this drive. Free some space, or remove a version you don't use.";
    return s;
}

std::string DiskSummaryText(std::uint64_t versionsBytes, std::size_t count, std::uint64_t freeBytes, bool freeKnown) {
    std::string s = count == 0 ? std::string("No other versions are installed.")
                               : "Installed versions use " + HumanSize(versionsBytes) + " (" + std::to_string(count) + (count == 1 ? " version)." : " versions).");
    if (freeKnown) s += " " + HumanSize(freeBytes) + " is free on this drive.";
    return s;
}

std::vector<std::string> ReleaseNotesFor(const std::string& version, const std::vector<std::pair<std::string, std::vector<std::string>>>& history) {
    const std::string v = okayver::NormalizeVersion(version);
    if (v.empty()) return {};
    for (const auto& h : history)
        if (okayver::NormalizeVersion(h.first) == v) return h.second;
    return {};
}

// ---- the channel -----------------------------------------------------------------------------------------------------------

const char* ChannelName(Channel c) { return c == Channel::Lts ? "lts" : "latest"; }
Channel ParseChannel(std::string_view text) { return Lower(std::string(okayver::TrimSpace(text))) == "lts" ? Channel::Lts : Channel::Latest; }

ChannelDecision DecideChannel(Channel channel, const std::string& localIn, const std::string& latestHeadIn, const std::string& ltsHeadIn,
                              const std::vector<std::string>& installed) {
    ChannelDecision d;
    const std::string local = okayver::NormalizeVersion(localIn);
    const std::string latest = okayver::NormalizeVersion(latestHeadIn), lts = okayver::NormalizeVersion(ltsHeadIn);
    if (channel == Channel::Latest) {
        if (latest.empty()) { d.kind = ChannelDecision::NoInfo; d.note = "Couldn't find out which version is the newest."; return d; }
        if (okayver::CompareVersions(localIn, latest) < 0) { d.kind = ChannelDecision::UpdateInPlace; d.version = latest; d.note = "v" + latest + " is available."; }
        return d;
    }
    if (lts.empty()) {
        d.kind = ChannelDecision::NoInfo;
        d.note = "The long-term-support version could not be found (offline, or none has been published yet), so nothing was changed.";
        return d;
    }
    const bool localIsVersion = !local.empty();
    if (localIsVersion && okayver::SameLine(local, lts)) {                  // on the LTS line: its patches are normal updates
        if (okayver::CompareVersions(local, lts) < 0) { d.kind = ChannelDecision::UpdateInPlace; d.version = lts; d.note = "v" + lts + " fixes problems in " + okayver::LineLabel(lts) + "."; }
        else d.note = "You're on the newest " + okayver::LineLabel(lts) + " release.";
        return d;
    }
    if (localIsVersion && okayver::CompareVersions(local, lts) < 0) {       // older than the LTS line: moving up to it is an upgrade
        d.kind = ChannelDecision::UpdateInPlace;
        d.version = lts;
        d.note = "v" + lts + " is the long-term-support version.";
        return d;
    }
    const std::string have = okayver::ResolveKeepTarget(lts, installed);    // newer than the LTS line (or a development build): never changed in place
    if (have.empty()) { d.kind = ChannelDecision::InstallSideBySide; d.version = lts; d.note = "Install v" + lts + " next to this version."; }
    else if (okayver::CompareVersions(have, lts) < 0) { d.kind = ChannelDecision::UpdateSideBySide; d.version = lts; d.note = "v" + lts + " is out; v" + have + " is installed."; }
    else { d.version = have; d.note = "v" + have + " is installed next to this version."; }
    return d;
}

Settings& GlobalSettings() {
    static Settings s;
    return s;
}

bool ApplySettingLine(Settings& s, const std::string& key, const std::string& value) {
    if (key == "update_channel") { s.channel = ParseChannel(value); return true; }
    if (key == "keep_previous") {
        long n = kDefaultKeepPrevious;
        try { n = std::stol(value); } catch (...) {}
        s.keepPrevious = (int)std::clamp<long>(n, 0, kMaxKeepPrevious);
        return true;
    }
    if (key == "default_editor") { s.defaultEditor = okayver::NormalizeVersion(value); return true; }
    if (key == "lts_line") { s.ltsLine = okayver::LineOf(value); return true; }
    if (key == "test_builds") { s.testBuilds = value == "1"; return true; }   // only an exact 1 turns it on
    if (key == "skipped_version") { s.skippedVersion = okayver::NormalizeVersion(value); return true; }   // junk = nothing skipped
    return false;
}
void WriteSettings(const Settings& s, std::ostream& out) {
    out << "update_channel=" << ChannelName(s.channel) << "\n";
    out << "keep_previous=" << std::clamp(s.keepPrevious, 0, kMaxKeepPrevious) << "\n";
    if (!s.defaultEditor.empty()) out << "default_editor=" << s.defaultEditor << "\n";
    if (!s.ltsLine.empty()) out << "lts_line=" << s.ltsLine << "\n";
    if (s.testBuilds) out << "test_builds=1\n";   // written only when on: a launcher.cfg that never used test builds stays exactly as it was
    if (!s.skippedVersion.empty()) out << "skipped_version=" << s.skippedVersion << "\n";   // (only when one is skipped)
}

// ---- projects and "Open with" ----------------------------------------------------------------------------------------------

ProjectBadge BadgeFor(const std::string& projectVersion, const std::string& currentVersion) {
    ProjectBadge b;
    const std::string pv = okayver::NormalizeVersion(projectVersion);
    b.version = pv.empty() ? "unknown" : "v" + pv;
    switch (okayver::Decide(projectVersion, currentVersion)) {
        case okayver::Decision::Older:
            b.tone = ProjectBadge::Older;
            b.text = "older: " + okayver::LineLabel(pv);
            b.tip = "Made with v" + pv + ". Opening it here asks whether to upgrade it; you can also open it with an installed " + okayver::LineLabel(pv) + " editor.";
            break;
        case okayver::Decision::Newer:
            b.tone = ProjectBadge::Newer;
            b.text = "newer";
            b.tip = "Made with v" + pv + ", which is newer than this editor (v" + okayver::NormalizeVersion(currentVersion) + "). Update OkaySpace, or open it with a newer editor.";
            break;
        default: break;
    }
    return b;
}

std::vector<EditorChoice> OpenWithChoices(const std::string& projectVersion, const std::vector<std::string>& installed,
                                          const std::string& currentVersion) {
    std::vector<EditorChoice> out;
    const std::string cur = okayver::NormalizeVersion(currentVersion);
    std::set<std::string> seen;
    for (const std::string& v : installed) {
        const std::string n = okayver::NormalizeVersion(v);
        if (n.empty() || n == cur || !seen.insert(n).second) continue;
        out.push_back({n, okayver::SameLine(n, projectVersion)});
    }
    std::stable_sort(out.begin(), out.end(), [](const EditorChoice& a, const EditorChoice& b) {
        if (a.sameLine != b.sameLine) return a.sameLine;
        return okayver::CompareVersions(a.version, b.version) > 0;
    });
    return out;
}

std::vector<std::string> OpenWithArgs(unsigned long launcherPid, const std::string& scene) {
    std::vector<std::string> args{"--launcher", std::to_string(launcherPid)};
    for (std::string& a : okayver::KeepVersionArgs(scene)) args.push_back(std::move(a));
    return args;
}

std::string QuoteArgWindows(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) return arg;
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') { ++backslashes; continue; }
        if (c == '"') { out.append(backslashes * 2 + 1, '\\'); out += '"'; }
        else { out.append(backslashes, '\\'); out += c; }
        backslashes = 0;
    }
    out.append(backslashes * 2, '\\');
    out += '"';
    return out;
}
std::string QuoteArgPosix(const std::string& arg) {
    std::string out = "'";
    for (char c : arg) { if (c == '\'') out += "'\\''"; else out += c; }
    out += '\'';
    return out;
}
std::string QuoteArg(const std::string& arg) {
#if defined(_WIN32)
    return QuoteArgWindows(arg);
#else
    return QuoteArgPosix(arg);
#endif
}
std::string JoinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (const std::string& a : args) { if (!out.empty()) out += ' '; out += QuoteArg(a); }
    return out;
}

OpenTarget ChooseEditorForOpen(const std::string& projectVersion, const std::string& currentVersion,
                               const std::vector<std::string>& installed, const std::string& defaultEditor) {
    OpenTarget t;
    const std::string def = okayver::NormalizeVersion(defaultEditor);
    if (!okayver::NormalizeVersion(projectVersion).empty() || def.empty() || def == okayver::NormalizeVersion(currentVersion)) return t;
    for (const std::string& v : installed)
        if (okayver::NormalizeVersion(v) == def) { t.version = def; t.keepFlag = true; return t; }
    return t;
}

bool MustCloseEditorFirst(bool editorRunning, const std::string& runningVersion, const std::string& currentVersion,
                          const std::string& targetVersion) {
    if (!editorRunning) return false;
    const std::string target = okayver::NormalizeVersion(targetVersion.empty() ? currentVersion : targetVersion);
    std::string running = okayver::NormalizeVersion(runningVersion);
    if (running.empty()) running = okayver::NormalizeVersion(currentVersion);   // started outside the launcher: assumed to be this one
    return running != target;
}

// ---- command line and hand-off ---------------------------------------------------------------------------------------------

LauncherArgs ParseLauncherArgs(const std::vector<std::string>& args) {
    LauncherArgs out;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--versions") {
            out.versions = true;
            if (i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0) out.version = okayver::NormalizeVersion(args[i + 1]);
        } else if (a.rfind("--versions=", 0) == 0) {
            out.versions = true;
            out.version = okayver::NormalizeVersion(a.substr(11));
        } else if (a == "--console") {   // start in console mode (the fullscreen home screen for a controller)
            out.console = true;
        } else if (a == "--verify-files") {   // the editor's Help > Verify Files: the Versions page, checking that install's files
            out.versions = out.verify = true;
            if (i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0) out.version = okayver::NormalizeVersion(args[i + 1]);
        }
    }
    return out;
}

// The note file and its lines are the program link's (shared/ProgramLink.hpp), which OkayConsole uses too; a "versions" line
// reads as it always did ("versions <version or -> <time> [verify]").
fs::path HandoffFile() { return okaylink::NoteFile(okaylink::Program::Launcher); }

bool WriteHandoff(const fs::path& file, const LauncherArgs& args, long long nowSeconds) {
    okaylink::Note n; n.kind = "versions"; n.arg = args.version; n.when = nowSeconds; n.extra = args.verify ? "verify" : "";
    return okaylink::AppendNote(file, n);
}

bool HandoffFromNote(const okaylink::Note& n, LauncherArgs* out) {
    if (n.kind != "versions") return false;
    if (out) {
        out->versions = true;
        out->version = n.arg.empty() ? std::string() : okayver::NormalizeVersion(n.arg);
        out->verify = n.extra == "verify";
    }
    return true;
}

bool TakeHandoff(const fs::path& file, long long nowSeconds, LauncherArgs* out) {
    for (const okaylink::Note& n : okaylink::TakeNotes(file, nowSeconds))
        if (HandoffFromNote(n, out)) return true;
    return false;
}

// ---- words -----------------------------------------------------------------------------------------------------------------

std::string HumanSize(std::uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024ull * kMiB) std::snprintf(buf, sizeof(buf), "%.1f GB", (double)bytes / (1024.0 * (double)kMiB));
    else if (bytes >= kMiB) std::snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (double)kMiB);
    else if (bytes >= 1024) std::snprintf(buf, sizeof(buf), "%llu KB", (unsigned long long)(bytes / 1024));
    else std::snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
    return buf;
}

std::string LtsSentence(const std::string& version) {
    const std::string l = okayver::LineLabel(version);
    return (l.empty() ? std::string("This version") : l) + " is the long-term-support version: it only gets fixes.";
}

}  // namespace okayversions
