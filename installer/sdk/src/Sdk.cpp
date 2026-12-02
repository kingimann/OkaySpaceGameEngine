// The SDK manager's states, targets, minimum versions, the provider registry and its report (Sdk.hpp). Our own design.
#include "okayinstall/sdk/Sdk.hpp"

#include <algorithm>
#include <map>

#include "XboxSdkCheck.hpp"   // okay::xbox::ParseDottedVersionLoose, VersionLess (reused)
#include "okay/Core/Json.hpp"

namespace okayinstall::sdk {

namespace json = okay::json;

const char* StateName(State s) {
    switch (s) {
        case State::Found: return "found";
        case State::Missing: return "missing";
        case State::TooOld: return "too-old";
        case State::Incompatible: return "incompatible";
    }
    return "missing";
}

const char* StateWords(State s) {
    switch (s) {
        case State::Found: return "Found";
        case State::Missing: return "Missing";
        case State::TooOld: return "Too old";
        case State::Incompatible: return "Incompatible";
    }
    return "Missing";
}

bool ParseState(const std::string& t, State& out) {
    for (State s : {State::Found, State::Missing, State::TooOld, State::Incompatible})
        if (t == StateName(s)) { out = s; return true; }
    return false;
}

const std::vector<unsigned>& AllTargetList() {
    static const std::vector<unsigned> v = {kWindows, kWeb, kXbox, kAndroid};
    return v;
}

const char* TargetName(unsigned t) {
    switch (t) {
        case kWindows: return "windows";
        case kWeb: return "web";
        case kXbox: return "xbox";
        case kAndroid: return "android";
        default: return "";
    }
}

const char* TargetTitle(unsigned t) {
    switch (t) {
        case kWindows: return "Windows";
        case kWeb: return "Web";
        case kXbox: return "Xbox (Developer Mode)";
        case kAndroid: return "Android";
        default: return "";
    }
}

bool ParseTargets(const std::string& list, unsigned& out, std::string& err) {
    out = 0;
    std::size_t s = 0;
    while (s <= list.size()) {
        std::size_t e = list.find(',', s);
        if (e == std::string::npos) e = list.size();
        std::string item = list.substr(s, e - s);
        while (!item.empty() && item.front() == ' ') item.erase(item.begin());
        while (!item.empty() && item.back() == ' ') item.pop_back();
        for (char& c : item) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        s = e + 1;
        if (item.empty()) continue;
        if (item == "all") { out |= kAllTargets; continue; }
        bool known = false;
        for (unsigned t : AllTargetList())
            if (item == TargetName(t)) { out |= t; known = true; }
        if (!known) { err = "unknown target \"" + item + "\" (windows, web, xbox, android or all)"; return false; }
    }
    if (!out) { err = "no target given (windows, web, xbox, android or all)"; return false; }
    return true;
}

std::string TargetsText(unsigned targets) {
    std::string s;
    for (unsigned t : AllTargetList())
        if (targets & t) s += (s.empty() ? "" : ",") + std::string(TargetName(t));
    return s;
}

const std::vector<Minimum>& MinimumTable() {
    // The one table of minimum versions. The build states none for the developer tools (CMakeLists.txt asks only for C++17
    // and CMake 3.16), so these are taken from where the repository already decides, or are a choice that says so.
    static const std::vector<Minimum> t = {
        {"windows-sdk", "10.0.17763.0",
         "platform/xbox_uwp/XboxSdkCheck.hpp MinSdkVersion() (Windows 10 version 1809); the Xbox export's choice, used for Windows too"},
        {"msvc", "14.30",
         "Visual Studio 2022's first C++ toolset: XboxSdkCheck.hpp asks for \"Visual Studio 2022 or newer\" (v143 = 14.30 and up)"},
        {"mingw-w64", "13",
         "the release's own cross-compiler (scripts/ci-install-mingw.sh: MinGW-w64 GCC 13, win32 threads); a choice, not a proven need"},
        {"gdk", "", "none: detection only (CLAUDE.md rule 24d, the GDK needs the owner's approval)"},
        {"emscripten", "", "none stated by scripts/build-web.sh"},
        {"android-sdk", "", "the Android tools decide (sdks.json)"},
        {"android-ndk", "", "the Android tools decide (sdks.json)"},
    };
    return t;
}

std::string MinimumOf(const std::string& family) {
    for (const Minimum& m : MinimumTable())
        if (family == m.family) return m.version;
    return "";
}

std::string LeadingVersion(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '"' || text[i] == '\'' || text[i] == 'v' ||
                               text[i] == '\r' || text[i] == '\n'))
        ++i;
    std::size_t j = i;
    while (j < text.size() && ((text[j] >= '0' && text[j] <= '9') || text[j] == '.')) ++j;
    std::string v = text.substr(i, j - i);
    while (!v.empty() && v.back() == '.') v.pop_back();
    if (v.empty() || v[0] == '.') return "";
    if (okay::xbox::ParseDottedVersionLoose(v).empty()) return "";   // "1..2", a part of more than nine digits
    return v;
}

int CompareVersions(const std::string& a, const std::string& b) {
    std::vector<long> x = okay::xbox::ParseDottedVersionLoose(LeadingVersion(a));
    std::vector<long> y = okay::xbox::ParseDottedVersionLoose(LeadingVersion(b));
    const std::size_t n = std::max(x.size(), y.size());
    x.resize(n, 0);
    y.resize(n, 0);
    if (okay::xbox::VersionLess(x, y)) return -1;
    if (okay::xbox::VersionLess(y, x)) return 1;
    return 0;
}

namespace {

int Rank(State s) {
    switch (s) {
        case State::Found: return 0;
        case State::TooOld: return 1;
        case State::Incompatible: return 2;
        case State::Missing: return 3;
    }
    return 3;
}

std::string TodoOf(const Row& r) {
    const Sdk& b = r.best;
    if (!b.managedBy.empty()) return b.note;
    if (b.state == State::Found) return "";
    std::string t = b.note;
    if (!b.getUrl.empty()) t += std::string(t.empty() ? "" : " ") + "Get it from the official page and install it from there.";
    return t;
}

}  // namespace

Sdk BestOf(const std::vector<Sdk>& copies, const std::string& id, const std::string& name) {
    if (copies.empty()) {
        Sdk s;
        s.id = id;
        s.name = name;
        s.state = State::Missing;
        return s;
    }
    const Sdk* best = &copies[0];
    for (const Sdk& c : copies) {
        if (Rank(c.state) < Rank(best->state)) best = &c;
        else if (Rank(c.state) == Rank(best->state) && CompareVersions(c.version, best->version) > 0) best = &c;
    }
    return *best;
}

void ProviderRegistry::Add(const std::string& family, const std::string& name, std::unique_ptr<Provider> provider, std::vector<Use> uses) {
    Entry e;
    e.family = family;
    e.name = name;
    e.provider = std::move(provider);
    e.uses = std::move(uses);
    entries_.push_back(std::move(e));
}

Report ProviderRegistry::Check(unsigned targets) const {
    Report rep;
    rep.targets = targets & kAllTargets;
    std::map<std::size_t, std::vector<Sdk>> found;   // by entry: each provider runs once
    for (unsigned t : AllTargetList()) {
        if (!(rep.targets & t)) continue;
        TargetResult tr;
        tr.target = t;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const Entry& e = entries_[i];
            for (const Use& u : e.uses) {
                if (u.target != t) continue;
                if (!found.count(i)) found[i] = e.provider ? e.provider->Detect() : std::vector<Sdk>();
                const std::vector<Sdk>& all = found[i];
                std::vector<std::string> ids;   // in the order the provider gave them
                for (const Sdk& s : all)
                    if (std::find(ids.begin(), ids.end(), s.id) == ids.end()) ids.push_back(s.id);
                if (ids.empty()) ids.push_back(e.family);
                for (const std::string& id : ids) {
                    Row row;
                    row.id = id;
                    row.required = u.required;
                    row.why = u.why;
                    for (const Sdk& s : all)
                        if (s.id == id) row.copies.push_back(s);
                    row.name = row.copies.empty() || row.copies[0].name.empty() ? e.name : row.copies[0].name;
                    row.best = BestOf(row.copies, id, row.name);
                    row.todo = TodoOf(row);
                    if (!row.best.managedBy.empty()) tr.managed = true;
                    tr.rows.push_back(std::move(row));
                }
            }
        }
        int todo = 0;
        for (const Row& r : tr.rows)
            if (r.required && r.best.managedBy.empty() && r.best.state != State::Found) ++todo;
        tr.ready = todo == 0 && !tr.managed;
        if (tr.managed) tr.summary = t == kAndroid ? "Managed by the Android tools." : "Managed by another tool.";
        else if (todo == 0) tr.summary = "Ready.";
        else tr.summary = todo == 1 ? "1 thing to do." : std::to_string(todo) + " things to do.";
        rep.perTarget.push_back(std::move(tr));
    }
    return rep;
}

std::string ReportText(const Report& r, bool details) {
    std::string out = "Development tools for: ";
    std::string titles;
    for (const TargetResult& t : r.perTarget) titles += (titles.empty() ? "" : ", ") + std::string(TargetTitle(t.target));
    out += titles.empty() ? "nothing chosen" : titles;
    out += "\n";
    for (const TargetResult& t : r.perTarget) {
        out += "\n" + std::string(TargetTitle(t.target)) + ": " + t.summary + "\n";
        for (const Row& row : t.rows) {
            std::string line = "  " + row.name;
            if (line.size() < 44) line.append(44 - line.size(), ' ');
            line += row.required ? " needed     " : " optional   ";
            const bool gdk = row.id == "gdk";   // detected / not detected only (CLAUDE.md rule 24d)
            if (gdk) line += row.best.state == State::Found ? "Detected" : "Not detected";
            else line += row.best.managedBy.empty() ? StateWords(row.best.state) : "Managed by the Android tools";
            if (!row.best.version.empty()) line += " " + row.best.version;
            out += line + "\n";
            if (!row.why.empty()) out += "      For: " + row.why + "\n";
            if (gdk) {
                if (!row.best.note.empty()) out += "      " + row.best.note + "\n";
                if (!row.best.getUrl.empty()) out += "      Official page: " + row.best.getUrl + "\n";
            } else if (!row.todo.empty()) out += "      To do: " + row.todo + "\n";
            if (row.best.state == State::Found && !row.best.path.empty()) out += "      In: " + row.best.path + "\n";
            if (!gdk && (row.best.state != State::Found || !row.best.managedBy.empty())) {
                if (!row.best.getUrl.empty()) out += "      Get it: " + row.best.getUrl + "\n";
                if (!row.best.licenceUrl.empty()) out += "      Licence: " + row.best.licenceUrl + "\n";
            }
            if (details) {
                const std::string min = MinimumOf(row.id);
                if (!gdk) out += "      Oldest version accepted: " + (min.empty() ? std::string("any") : min) + "\n";
                for (const Sdk& c : row.copies) {
                    const std::string word = gdk ? (c.state == State::Found ? "Detected" : "Not detected") : StateWords(c.state);
                    out += "      - " + word + (c.version.empty() ? "" : " " + c.version) +
                           (c.path.empty() ? "" : "  " + c.path) + "\n";
                    if (!c.note.empty()) out += "        " + c.note + "\n";
                }
                if (row.copies.empty()) out += "      - nothing found\n";
            }
        }
    }
    out += "\nOkayInstaller only looks. It never downloads, installs or copies these tools: \"Get it\" opens the vendor's own page,\n"
           "and you install from there under the vendor's licence.\n";
    return out;
}

namespace {

json::Value SdkValue(const Sdk& s) {
    json::Value o = json::Value::Obj();
    o.Set("id", json::Value::Str(s.id));
    o.Set("name", json::Value::Str(s.name));
    o.Set("version", json::Value::Str(s.version));
    o.Set("path", json::Value::Str(s.path));
    o.Set("state", json::Value::Str(StateName(s.state)));
    o.Set("note", json::Value::Str(s.note));
    o.Set("licenceUrl", json::Value::Str(s.licenceUrl));
    o.Set("getUrl", json::Value::Str(s.getUrl));
    o.Set("managedBy", json::Value::Str(s.managedBy));
    return o;
}

}  // namespace

std::string ReportJson(const Report& r) {
    json::Value root = json::Value::Obj();
    root.Set("format", json::Value::Str("okayinstaller-sdks-report"));
    root.Set("version", json::Value::Num(1));
    json::Value ts = json::Value::Arr();
    for (const TargetResult& t : r.perTarget) {
        json::Value tv = json::Value::Obj();
        tv.Set("target", json::Value::Str(TargetName(t.target)));
        tv.Set("title", json::Value::Str(TargetTitle(t.target)));
        tv.Set("ready", json::Value::Boolean(t.ready));
        tv.Set("managed", json::Value::Boolean(t.managed));
        tv.Set("summary", json::Value::Str(t.summary));
        json::Value rows = json::Value::Arr();
        for (const Row& row : t.rows) {
            json::Value rv = SdkValue(row.best);
            rv.Set("name", json::Value::Str(row.name));
            rv.Set("required", json::Value::Boolean(row.required));
            rv.Set("why", json::Value::Str(row.why));
            rv.Set("todo", json::Value::Str(row.todo));
            rv.Set("minimum", json::Value::Str(MinimumOf(row.id)));
            json::Value copies = json::Value::Arr();
            for (const Sdk& c : row.copies) copies.array.push_back(SdkValue(c));
            rv.Set("copies", copies);
            rows.array.push_back(rv);
        }
        tv.Set("rows", rows);
        ts.array.push_back(tv);
    }
    root.Set("targets", ts);
    return json::Write(root, 2) + "\n";
}

bool ParseTargetsFile(const std::string& text, unsigned& out) {
    json::Value root;
    if (!json::Parse(text, root) || !root.IsObject()) return false;
    const json::Value* f = root.Get("format");
    const json::Value* v = root.Get("version");
    const json::Value* t = root.Get("targets");
    if (!f || !f->IsString() || f->string != "okayinstaller-dev-targets") return false;
    if (!v || !v->IsNumber() || v->number != 1) return false;
    if (!t || !t->IsArray()) return false;
    unsigned m = 0;
    for (const json::Value& e : t->array) {
        if (!e.IsString()) return false;
        bool known = false;
        for (unsigned x : AllTargetList())
            if (e.string == TargetName(x)) { m |= x; known = true; }
        if (!known) return false;
    }
    out = m;   // an empty list is a valid choice ("nothing"): the page then asks to pick one
    return true;
}

std::string WriteTargetsFile(unsigned targets) {
    json::Value root = json::Value::Obj();
    root.Set("format", json::Value::Str("okayinstaller-dev-targets"));
    root.Set("version", json::Value::Num(1));
    json::Value t = json::Value::Arr();
    for (unsigned x : AllTargetList())
        if (targets & x) t.array.push_back(json::Value::Str(TargetName(x)));
    root.Set("targets", t);
    return json::Write(root, 2) + "\n";
}

bool IsOpenableUrl(const std::string& url) {
    const std::string head = "https://";
    if (url.size() <= head.size() || url.size() > 2048 || url.compare(0, head.size(), head) != 0) return false;
    for (unsigned char c : url)
        if (c <= 0x20 || c == 0x7f || c == '"' || c == '<' || c == '>' || c == '\\' || c == '`') return false;
    const std::size_t hostEnd = url.find_first_of("/?#", head.size());
    const std::string host = url.substr(head.size(), hostEnd == std::string::npos ? std::string::npos : hostEnd - head.size());
    if (host.empty() || host.find('@') != std::string::npos || host.find('.') == std::string::npos) return false;
    return true;
}

}  // namespace okayinstall::sdk
