#pragma once
// Script live sync: the editor and the Script Editor and Visual Script programs (shared/ScriptIdeApp, shared/VisualScriptApp)
// work on the same script and graph files, each in a process of its own. This is the decision model that keeps them in step.
// No ImGui and no scene here, so tests/test_script_live_sync.cpp covers it; the editor's side is editor/ScriptLiveSyncHost.cpp.
//
//   Watcher        which of the project's script and graph files changed on disk: the file stamps (okay::StampOf) of a short list
//                  are read at a low rate (about once a second), and a change is reported once, after the stamp has stayed the
//                  same for a moment (a save that writes in two steps, or through a temporary file, is one change).
//   Decide         what to do with a change: apply it now, apply it after Play, ask first, or only say so.
//   Message        the plain sentence for the Console.
//   Notice         the other direction: the editor renamed, moved or deleted a file, so a program that has it open must not save to
//                  the old path. The editor appends a line to <project>/.okay/live_sync.txt, a program reads it (NoticePoller).
// Written for this project (our own code); the file formats are the ones above. No <thread> or <mutex> (CLAUDE.md rule 21a).
#include "okay/Core/FileStamp.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace okay::livesync {

enum class FileKind { Other, Script, Graph };   // .okay .lua .js .cs | .okayvs

inline std::string NormalizePath(std::string p) {
    for (char& c : p) if (c == '\\') c = '/';
    while (p.size() > 1 && p.back() == '/') p.pop_back();
#ifdef _WIN32
    for (char& c : p) c = (char)std::tolower((unsigned char)c);
#endif
    return p;
}
inline bool SamePath(const std::string& a, const std::string& b) { return !a.empty() && !b.empty() && NormalizePath(a) == NormalizePath(b); }
/// `p` is `dir` or inside it.
inline bool IsUnder(const std::string& p, const std::string& dir) {
    const std::string np = NormalizePath(p), nd = NormalizePath(dir);
    return !nd.empty() && (np == nd || (np.size() > nd.size() && np.compare(0, nd.size(), nd) == 0 && np[nd.size()] == '/'));
}
inline std::string FileName(const std::string& p) {
    const std::size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}
inline FileKind KindOf(const std::string& path) {
    std::string ext;
    const std::size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && path.find_first_of("/\\", dot) == std::string::npos)
        for (std::size_t i = dot; i < path.size(); ++i) ext.push_back((char)std::tolower((unsigned char)path[i]));
    if (ext == ".okayvs") return FileKind::Graph;
    if (ext == ".okay" || ext == ".lua" || ext == ".js" || ext == ".cs") return FileKind::Script;
    return FileKind::Other;
}

// ---- which files changed ------------------------------------------------------------------------------------------------------

struct Stamp {
    bool exists = false;
    std::uintmax_t size = 0;
    std::int64_t time = 0;
    bool operator==(const Stamp& o) const { return exists == o.exists && size == o.size && time == o.time; }
    bool operator!=(const Stamp& o) const { return !(*this == o); }
};
inline Stamp DiskStamp(const std::string& path) {
    const FileStat s = StampOf(path);
    Stamp r;
    r.exists = s.sizeOk && s.timeOk;
    r.size = s.size;
    r.time = s.time;
    return r;
}

enum class ChangeKind { Changed, Removed, Appeared };
struct Change {
    std::string path;
    ChangeKind kind = ChangeKind::Changed;
};

class Watcher {
public:
    using StampFn = std::function<Stamp(const std::string&)>;
    double pollSeconds = 1.0;       ///< how often the stamps are read
    double debounceSeconds = 0.4;   ///< a changed stamp must stay the same this long before the change is reported

    explicit Watcher(StampFn fn = DiskStamp) : m_stamp(std::move(fn)) {}

    /// The files to watch. A new one starts from the stamp it has now (nothing is reported for it); one that is no longer listed
    /// is forgotten; one that stays keeps what it knows.
    void SetFiles(const std::vector<std::string>& paths) {
        std::vector<Item> next;
        for (const std::string& p : paths) {
            if (p.empty()) continue;
            const std::string n = NormalizePath(p);
            bool dup = false;
            for (const Item& i : next) if (NormalizePath(i.path) == n) { dup = true; break; }
            if (dup) continue;
            auto it = std::find_if(m_items.begin(), m_items.end(), [&](const Item& i) { return NormalizePath(i.path) == n; });
            if (it != m_items.end()) { Item k = *it; k.path = p; next.push_back(std::move(k)); }
            else { Item k; k.path = p; k.known = m_stamp(p); next.push_back(std::move(k)); }
        }
        m_items = std::move(next);
    }
    /// The editor wrote this file itself, or the person chose to keep their own version: what is on disk now is not a change.
    void Acknowledge(const std::string& path) {
        for (Item& i : m_items)
            if (SamePath(i.path, path)) { i.known = m_stamp(i.path); i.pending = false; }
    }
    /// A file or folder was renamed, moved or deleted by the editor: it and what is inside it are no longer watched.
    void ForgetUnder(const std::string& dir) {
        m_items.erase(std::remove_if(m_items.begin(), m_items.end(), [&](const Item& i) { return IsUnder(i.path, dir); }), m_items.end());
    }
    std::size_t Count() const { return m_items.size(); }
    bool Pending() const { for (const Item& i : m_items) if (i.pending) return true; return false; }

    /// Call every frame with a steady clock in seconds. Cheap between polls (one comparison). Each change comes out once.
    std::vector<Change> Tick(double now) {
        std::vector<Change> out;
        const double every = Pending() ? std::max(0.05, debounceSeconds * 0.5) : pollSeconds;   // a change in flight is watched closer
        if (m_haveClock && now - m_last < every) return out;
        m_haveClock = true;
        m_last = now;
        for (Item& i : m_items) {
            const Stamp s = m_stamp(i.path);
            if (i.pending) {
                if (s != i.seen) { i.seen = s; i.since = now; continue; }   // still being written
                if (now - i.since < debounceSeconds) continue;
                i.pending = false;
                Change c;
                c.path = i.path;
                c.kind = !s.exists ? ChangeKind::Removed : !i.known.exists ? ChangeKind::Appeared : ChangeKind::Changed;
                i.known = s;
                out.push_back(c);
            } else if (s != i.known) {
                i.pending = true;
                i.seen = s;
                i.since = now;
            }
        }
        return out;
    }

private:
    struct Item { std::string path; Stamp known, seen; bool pending = false; double since = 0; };
    StampFn m_stamp;
    std::vector<Item> m_items;
    double m_last = 0;
    bool m_haveClock = false;
};

// ---- what to do with a change -------------------------------------------------------------------------------------------------

enum class Action {
    ApplyNow,         ///< load it again now
    ApplyAfterPlay,   ///< the game is running: it applies on the next Play
    Ask,              ///< the editor has unsaved changes to the same file: Keep Mine / Use Theirs / Compare
    Notify,           ///< only say so (the file is gone)
};
struct Situation {
    FileKind kind = FileKind::Other;
    ChangeKind change = ChangeKind::Changed;
    bool playing = false;
    bool unsavedInEditor = false;   ///< an editor window has unsaved changes to this file
    bool tabAsksItself = false;     ///< ... and that window asks the person itself (the Script Editor's "changed on disk" bar)
};
inline Action Decide(const Situation& s) {
    if (s.change == ChangeKind::Removed) return Action::Notify;
    if (s.unsavedInEditor && !s.tabAsksItself) return Action::Ask;
    // A graph can be swapped in while the game runs (its flows and variables are kept); a script's VM would start over.
    if (s.playing && s.kind != FileKind::Graph) return Action::ApplyAfterPlay;
    return Action::ApplyNow;
}
enum class Resolution { KeepMine, UseTheirs };
/// The answer to Ask: Use Theirs goes on as an ordinary change; Keep Mine leaves everything as it is (the next save writes over).
inline Action Resolve(Resolution r, const Situation& s) {
    if (r == Resolution::KeepMine) return Action::Notify;
    Situation t = s;
    t.unsavedInEditor = false;
    return Decide(t);
}

/// Changes that wait (for the end of Play): one per file, the newest wins.
class Waiting {
public:
    void Add(const Change& c) {
        for (Change& w : m_list)
            if (SamePath(w.path, c.path)) { w = c; return; }
        m_list.push_back(c);
    }
    std::vector<Change> Take() { std::vector<Change> r; r.swap(m_list); return r; }
    bool Empty() const { return m_list.empty(); }
    std::size_t Size() const { return m_list.size(); }
private:
    std::vector<Change> m_list;
};

// ---- the Console's sentences --------------------------------------------------------------------------------------------------

inline std::string Plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

/// `kind`: what happened; `objects`: how many objects use the file; `error` is "" when it loaded.
inline std::string AppliedMessage(const std::string& path, int objects, const std::string& error) {
    const std::string name = FileName(path);
    if (!error.empty())
        return name + " was saved outside the editor and has an error: " + error + ". The last working version keeps running.";
    if (objects <= 0) return name + " was saved outside the editor. No object here uses it.";
    return name + " was saved outside the editor and loaded again. " + Plural(objects, "object uses", "objects use") + " it.";
}
inline std::string AfterPlayMessage(const std::string& path) {
    return FileName(path) + " was saved outside the editor while the game runs. The change applies on the next Play.";
}
inline std::string RemovedMessage(const std::string& path) {
    return FileName(path) + " was deleted or moved outside the editor. Objects keep the last version they loaded.";
}
inline std::string KeptMineMessage(const std::string& path) {
    return "Kept your version of " + FileName(path) + ". Saving it will write over the change made outside the editor.";
}

// ---- the other direction: the editor tells the programs ----------------------------------------------------------------------

struct Notice {
    long seq = 0;
    bool removed = false;     ///< deleted (to is empty); else renamed or moved from -> to
    std::string from, to;     ///< a file or a folder
};
inline std::string NoticeFile(const std::string& projectRoot) {
    std::string r = projectRoot;
    while (!r.empty() && (r.back() == '/' || r.back() == '\\')) r.pop_back();
    return r + "/.okay/live_sync.txt";
}
inline std::vector<Notice> ParseNotices(const std::string& text) {
    std::vector<Notice> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        std::size_t s = 0;
        for (;;) {
            const std::size_t t = line.find('\t', s);
            f.push_back(line.substr(s, t == std::string::npos ? std::string::npos : t - s));
            if (t == std::string::npos) break;
            s = t + 1;
        }
        if (f.size() < 3 || f[0].empty() || !std::isdigit((unsigned char)f[0][0])) continue;
        Notice n;
        n.seq = std::atol(f[0].c_str());
        if (f[1] == "removed") { n.removed = true; n.from = f[2]; }
        else if (f[1] == "moved" && f.size() >= 4) { n.from = f[2]; n.to = f[3]; }
        else continue;
        out.push_back(std::move(n));
    }
    return out;
}
inline long LastSeq(const std::vector<Notice>& v) { long m = 0; for (const Notice& n : v) m = std::max(m, n.seq); return m; }
/// The file's new text with one more notice (its number is the next one). Only the newest `keep` lines stay.
inline std::string AppendNotice(const std::string& existing, bool removed, const std::string& from, const std::string& to, std::size_t keep = 64) {
    std::vector<Notice> v = ParseNotices(existing);
    const long seq = LastSeq(v) + 1;
    Notice n;
    n.seq = seq; n.removed = removed; n.from = from; n.to = to;
    v.push_back(n);
    if (v.size() > keep) v.erase(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() - keep));
    std::string out;
    for (const Notice& x : v)
        out += std::to_string(x.seq) + (x.removed ? "\tremoved\t" + x.from : "\tmoved\t" + x.from + "\t" + x.to) + "\n";
    return out;
}
/// Where a path a program has open is now: the moved path, "" when it was deleted, or itself when the notice does not touch it.
inline std::string Follow(const Notice& n, const std::string& path) {
    if (!IsUnder(path, n.from)) return path;
    if (n.removed) return std::string();
    const std::string np = NormalizePath(path), nf = NormalizePath(n.from);
    return n.to + path.substr(std::min(path.size(), nf.size()));   // same length: only the slashes and the case differ
}
inline bool Touches(const Notice& n, const std::string& path) { return IsUnder(path, n.from); }

/// What a program calls every frame: the notices written since it started (the ones already there are old news). Reads the file
/// only when its stamp changed, and looks at it about once a second.
class NoticePoller {
public:
    double pollSeconds = 1.0;
    std::vector<Notice> Tick(double now, const std::string& projectRoot) {
        std::vector<Notice> out;
        if (projectRoot.empty()) return out;
        if (projectRoot != m_root) { m_root = projectRoot; m_primed = false; m_stamp = Stamp(); m_have = false; }
        if (m_have && now - m_last < pollSeconds) return out;
        m_have = true;
        m_last = now;
        const std::string file = NoticeFile(projectRoot);
        const Stamp s = DiskStamp(file);
        if (m_primed && s == m_stamp) return out;
        m_stamp = s;
        std::vector<Notice> all;
        if (s.exists) {
            std::ifstream f(file, std::ios::binary);
            std::stringstream ss;
            ss << f.rdbuf();
            all = ParseNotices(ss.str());
        }
        if (!m_primed) { m_primed = true; m_seq = LastSeq(all); return out; }
        for (const Notice& n : all) if (n.seq > m_seq) out.push_back(n);
        m_seq = std::max(m_seq, LastSeq(all));
        return out;
    }
private:
    std::string m_root;
    Stamp m_stamp;
    double m_last = 0;
    long m_seq = 0;
    bool m_primed = false, m_have = false;
};

} // namespace okay::livesync
