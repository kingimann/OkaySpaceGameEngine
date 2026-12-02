// OkayInstaller core: the index of installs and detection (Detect.hpp). Our own design; JSON through the engine's
// strict reader (okay/Core/Json.hpp); versions compared with okayver::CompareVersions (shared/ProjectVersion.hpp).
#include "okayinstall/Detect.hpp"
#include "okayinstall/LongPath.hpp"

#include <algorithm>
#include <system_error>

#include "ProjectDelete.hpp"
#include "ProjectVersion.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/Transaction.hpp"

namespace okayinstall {

namespace json = okay::json;

namespace {
bool SameFolder(const fs::path& a, const fs::path& b) {
    const fs::path x = okayproj::Normalized(a), y = okayproj::Normalized(b);
    return okayproj::IsSameOrInside(x, y) && okayproj::IsSameOrInside(y, x);
}
}  // namespace

const IndexEntry* Index::Find(const fs::path& root) const {
    for (const IndexEntry& e : entries)
        if (SameFolder(e.root, root)) return &e;
    return nullptr;
}

void Index::Upsert(const IndexEntry& e) {
    for (IndexEntry& x : entries)
        if (SameFolder(x.root, e.root)) { x = e; return; }
    entries.push_back(e);
}

bool Index::Remove(const fs::path& root) {
    const auto before = entries.size();
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const IndexEntry& e) { return SameFolder(e.root, root); }),
                  entries.end());
    return entries.size() != before;
}

fs::path IndexFile(const fs::path& indexFolder) { return indexFolder / "installs.json"; }

bool LoadIndex(const fs::path& indexFolder, Index& out, std::string& err) {
    out = Index();
    std::error_code ec;
    const fs::path file = IndexFile(indexFolder);
    if (!fs::exists(SysPath(file), ec)) return true;
    std::string text;
    if (!ReadSmallFile(file, text, 16u << 20, err)) return false;
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why) || !root.IsObject()) { err = "the list of installs is damaged: " + why; return false; }
    const json::Value* arr = root.Get("installs");
    if (!arr || !arr->IsArray()) { err = "the list of installs is damaged"; return false; }
    for (const json::Value& v : arr->array) {
        IndexEntry e;
        const json::Value* p = v.Get("product");
        const json::Value* r = v.Get("root");
        const json::Value* s = v.Get("scope");
        if (!p || !p->IsString() || !r || !r->IsString() || r->string.empty() || !s || !s->IsString() || !ParseScope(s->string, e.scope))
            continue;   // one bad entry does not hide the others
        e.product = p->string;
        e.root = fs::u8path(r->string);
        if (!e.root.is_absolute()) continue;
        if (const json::Value* n = v.Get("name"); n && n->IsString()) e.displayName = n->string;
        if (const json::Value* n = v.Get("version"); n && n->IsString()) e.version = n->string;
        if (const json::Value* n = v.Get("channel"); n && n->IsString()) ParseChannel(n->string, e.channel);
        if (const json::Value* n = v.Get("pending"); n && n->IsBool()) e.pending = n->boolean;
        out.entries.push_back(std::move(e));
    }
    return true;
}

bool SaveIndex(const fs::path& indexFolder, const Index& index, std::string& err) {
    json::Value root = json::Value::Obj();
    root.Set("schema", json::Value::Num(1));
    json::Value arr = json::Value::Arr();
    for (const IndexEntry& e : index.entries) {
        json::Value v = json::Value::Obj();
        v.Set("product", json::Value::Str(e.product));
        v.Set("name", json::Value::Str(e.displayName));
        v.Set("version", json::Value::Str(e.version));
        v.Set("channel", json::Value::Str(ChannelName(e.channel)));
        v.Set("scope", json::Value::Str(ScopeName(e.scope)));
        v.Set("root", json::Value::Str(PathText(e.root)));
        if (e.pending) v.Set("pending", json::Value::Boolean(true));
        arr.Push(std::move(v));
    }
    root.Set("installs", std::move(arr));
    return WriteDurable(IndexFile(indexFolder), json::Write(root, 2) + "\n", err);
}

const char* InstallStateName(InstallState s) {
    switch (s) {
    case InstallState::Installed: return "installed";
    case InstallState::Pending: return "unfinished";
    case InstallState::Missing: return "missing";
    case InstallState::Damaged: return "damaged";
    }
    return "?";
}

std::vector<Installation> Detect(const std::vector<fs::path>& indexFolders, std::string_view product) {
    std::vector<Installation> out;
    for (const fs::path& folder : indexFolders) {
        Index index;
        std::string err;
        if (folder.empty() || !LoadIndex(folder, index, err)) continue;
        for (const IndexEntry& e : index.entries) {
            if (!product.empty() && e.product != product) continue;
            Installation in;
            in.entry = e;
            std::error_code ec;
            const fs::path recordFile = MetaFolder(e.root) / "record.json";
            std::string text, why;
            const bool haveRecord = fs::exists(SysPath(recordFile), ec) && ReadSmallFile(recordFile, text, kMaxManifestBytes, why) &&
                                    ParseRecord(text, in.record, why);
            const JournalCheck jc = InspectJournal(e.root);
            if (jc.damaged) {
                in.state = InstallState::Pending;
                in.journalDamaged = true;
                in.journalFile = jc.file;
                in.problem = "the journal of an interrupted change is damaged and cannot be read (" + jc.why +
                             "); set it aside and check all files";
            } else if (jc.pending || (e.pending && !haveRecord)) {
                in.state = InstallState::Pending;
                in.problem = "a change was interrupted; it is put back (or finished) the next time the installer runs";
            } else if (!fs::is_directory(SysPath(e.root), ec)) {
                in.state = InstallState::Missing;
                in.problem = "the folder is gone";
            } else if (!fs::exists(SysPath(recordFile), ec)) {
                in.state = InstallState::Missing;
                in.problem = "the install's record is gone";
            } else if (!haveRecord) {
                in.state = InstallState::Damaged;
                in.problem = "the install's record cannot be read: " + why;
            } else if (in.record.manifest.product != e.product) {
                in.state = InstallState::Damaged;
                in.problem = "the folder holds another product";
            } else {
                in.state = InstallState::Installed;
                in.entry.version = in.record.manifest.version;   // the record is the truth
            }
            if (FullCheckOwed(e.root) && !jc.pending) {
                in.fullCheckOwed = true;
                if (in.problem.empty()) in.problem = "a damaged journal was set aside; Repair checks every file and puts back what is wrong";
            }
            out.push_back(std::move(in));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Installation& a, const Installation& b) {
        if (a.entry.product != b.entry.product) return a.entry.product < b.entry.product;
        return okayver::CompareVersions(a.entry.version, b.entry.version) > 0;
    });
    return out;
}

std::vector<Installation> DetectAll(const Platform& platform, std::string_view product) {
    return Detect({IndexFolder(platform, Scope::PerUser), IndexFolder(platform, Scope::AllUsers)}, product);
}

std::vector<LegacyInstall> DetectLegacy(const std::vector<fs::path>& candidates, const std::vector<std::string>& markers,
                                        const std::string& versionFile) {
    std::vector<LegacyInstall> out;
    for (const fs::path& c : candidates) {
        std::error_code ec;
        if (c.empty() || !fs::is_directory(SysPath(c), ec) || fs::exists(SysPath(MetaFolder(c) / "record.json"), ec)) continue;
        bool all = !markers.empty();
        for (const std::string& m : markers)
            if (!fs::is_regular_file(SysPath(c / RelPath(m)), ec)) { all = false; break; }
        if (!all) continue;
        bool dup = false;
        for (const LegacyInstall& l : out) dup = dup || okayproj::Normalized(l.root) == okayproj::Normalized(c);
        if (dup) continue;
        LegacyInstall l;
        l.root = c;
        std::string text, err;
        if (!versionFile.empty() && ReadSmallFile(c / RelPath(versionFile), text, 256, err)) {
            const std::string v = okay::str::Trim(text);
            if (IsVersionText(v)) l.version = v;
        }
        out.push_back(std::move(l));
    }
    return out;
}

}  // namespace okayinstall
