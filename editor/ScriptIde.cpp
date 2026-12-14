// ScriptIde (ScriptIde.hpp): the Script Editor's workspace model. No GUI; tests/test_script_ide.cpp runs it headless.
// Written from general ideas (subsequence matching, identifier indexes, an LCS line diff), no code from other editors.
#include "ScriptIde.hpp"
#include "ScriptText.hpp"                        // scripttext::Outline, CodeMask, IsValidNewName (OkayScript's view of a script)
#include "VisualScriptSearchNav.hpp"             // okay::editor::vsed::searchnav::EditDistance
#include "okay/Scripting/StarterScripts.hpp"     // okay::StarterScriptSource: the first template of each language
#include "okay/Lua/Lua.hpp"                      // okay::lua::kKeywords: Lua's reserved words
#include "okay/Core/StringUtil.hpp"               // okay::str::LowerAscii
#include "../shared/OkayThreads.hpp"             // okay::thr: the symbol index builds on a worker (rule 21a: no <thread>)

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace scriptide {

namespace fs = std::filesystem;

static bool IsIdent(char c) { return std::isalnum((unsigned char)c) || c == '_'; }
static bool IsIdentStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }

// ---- fuzzy ----------------------------------------------------------------------------------------------------------------
int FuzzyScore(const std::string& pat, const std::string& cand) {
    if (pat.empty()) return 0;
    int score = 0, run = 0, firstAt = -1;
    std::size_t ci = 0;
    for (std::size_t pi = 0; pi < pat.size(); ++pi) {
        const char pc = (char)std::tolower((unsigned char)pat[pi]);
        if (pc == ' ') continue;                                   // spaces in a query only separate words
        bool found = false;
        for (; ci < cand.size(); ++ci) {
            if ((char)std::tolower((unsigned char)cand[ci]) != pc) { run = 0; continue; }
            if (firstAt < 0) firstAt = (int)ci;
            const char prev = ci ? cand[ci - 1] : ' ';
            const bool wordStart = ci == 0 || prev == '_' || prev == '.' || prev == '/' || prev == '\\' || prev == ' ' || prev == '-' ||
                                   (std::islower((unsigned char)prev) && std::isupper((unsigned char)cand[ci]));
            score += 1 + run * 2 + (wordStart ? 4 : 0);
            ++run; ++ci; found = true;
            break;
        }
        if (!found) return -1;
    }
    if (firstAt == 0) score += 6;
    score -= firstAt > 0 ? firstAt : 0;   // a match that starts late and scatters can fall below 0: not a match
    // The letters typed in one piece ("todo" in "Insert TODO Note") beat the same letters picked up one by one, which the
    // first-come walk above can find instead.
    std::string p;
    for (char c : pat) if (c != ' ') p += (char)std::tolower((unsigned char)c);
    const std::size_t at = p.empty() ? std::string::npos : okay::str::LowerAscii(cand).find(p);
    if (at != std::string::npos) {
        const char prev = at ? cand[at - 1] : ' ';
        const bool wordStart = at == 0 || prev == '_' || prev == '.' || prev == '/' || prev == '\\' || prev == ' ' || prev == '-' ||
                               (std::islower((unsigned char)prev) && std::isupper((unsigned char)cand[at]));
        const int whole = (int)p.size() * 4 + (wordStart ? 6 : 0) + (at == 0 ? 6 : 0);
        if (whole > score) score = whole;
        // The whole name typed ("Okay.log") beats a longer name that starts with it ("Okay.Logic.press").
        if (at == 0 && p.size() == cand.size()) score += 8;
    }
    return score;
}

// ---- languages ------------------------------------------------------------------------------------------------------------
std::string LanguageForPath(const std::string& path) {
    const std::string ext = okay::str::LowerAscii(fs::path(path).extension().string());
    if (ext == ".okay") return "okayscript";
    if (ext == ".lua") return "lua";
    if (ext == ".cs") return "csharp";
    if (ext == ".js" || ext == ".mjs") return "javascript";
    return "";
}
std::string LineCommentFor(const std::string& language) { return language == "lua" ? "--" : "//"; }

// Lua (the Lua 5.4 manual, section 3.1): "--" line comments, "--[[ ]]" / "--[==[ ]==]" block comments, '...' and "..."
// strings with escapes, [[ ]] / [==[ ]==] long strings.
static std::vector<char> LuaCodeMask(const std::string& s) {
    const std::size_t n = s.size();
    std::vector<char> m(n, 1);
    auto longBracket = [&](std::size_t i, int& level) {   // at '[': "[[" or "[==[" ? -> its level
        if (i >= n || s[i] != '[') return false;
        std::size_t j = i + 1; level = 0;
        while (j < n && s[j] == '=') { ++level; ++j; }
        return j < n && s[j] == '[';
    };
    auto closeLong = [&](std::size_t i, int level) {     // the index after "]==]" from i, or n
        for (std::size_t k = i; k < n; ++k) {
            if (s[k] != ']') continue;
            std::size_t j = k + 1; int l = 0;
            while (j < n && s[j] == '=') { ++l; ++j; }
            if (l == level && j < n && s[j] == ']') return j + 1;
        }
        return n;
    };
    for (std::size_t i = 0; i < n;) {
        int level = 0;
        if (s[i] == '-' && i + 1 < n && s[i + 1] == '-') {
            std::size_t e;
            if (longBracket(i + 2, level)) e = closeLong(i + 2, level);
            else { e = i; while (e < n && s[e] != '\n') ++e; }
            for (std::size_t k = i; k < e; ++k) if (s[k] != '\n') m[k] = 0;
            i = e; continue;
        }
        if (longBracket(i, level)) {
            const std::size_t e = closeLong(i, level);
            for (std::size_t k = i; k < e; ++k) if (s[k] != '\n') m[k] = 0;
            i = e; continue;
        }
        if (s[i] == '"' || s[i] == '\'') {
            const char q = s[i];
            std::size_t k = i + 1;
            while (k < n && s[k] != q && s[k] != '\n') {
                if (s[k] == '\\' && k + 1 < n) {
                    ++k;                                             // the escaped character (a newline too: "\<newline>")
                    if (s[k] == 'z') while (k + 1 < n && std::isspace((unsigned char)s[k + 1])) ++k;   // \z skips white space
                }
                ++k;
            }
            const std::size_t e = k < n && s[k] == q ? k + 1 : k;
            for (std::size_t j = i; j < e && j < n; ++j) m[j] = 0;
            i = e; continue;
        }
        ++i;
    }
    return m;
}

std::vector<char> CodeMaskFor(const std::string& language, const std::string& text) {
    if (language == "lua") return LuaCodeMask(text);
    return scripttext::CodeMask(text);
}

bool IsKeyword(const std::string& language, const std::string& w) {
    if (language != "lua") return scripttext::IsKeywordWord(w);
    if (w == "self") return true;                               // the method receiver: never a symbol of its own
    for (const char* k : okay::lua::kKeywords) if (w == k) return true;
    return false;
}

// ---- recent files ---------------------------------------------------------------------------------------------------------
void RecentFiles::Push(const std::string& path) {
    if (path.empty()) return;
    Remove(path);
    items_.insert(items_.begin(), path);
    if (items_.size() > cap_) items_.resize(cap_);
}
void RecentFiles::Remove(const std::string& path) { items_.erase(std::remove(items_.begin(), items_.end(), path), items_.end()); }
std::string RecentFiles::Serialize() const {
    std::string out;
    for (const auto& p : items_) out += p + "\n";
    return out;
}
void RecentFiles::Parse(const std::string& text) {
    items_.clear();
    std::istringstream ss(text);
    std::string l;
    while (std::getline(ss, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && std::find(items_.begin(), items_.end(), l) == items_.end() && items_.size() < cap_) items_.push_back(l);
    }
}

// ---- Quick Open -----------------------------------------------------------------------------------------------------------
QuickOpenQuery ParseQuickOpenQuery(const std::string& q) {
    QuickOpenQuery r{q, 0};
    const std::size_t c = q.rfind(':');
    if (c == std::string::npos || c + 1 >= q.size()) return r;
    for (std::size_t i = c + 1; i < q.size(); ++i) if (!std::isdigit((unsigned char)q[i])) return r;
    r.text = q.substr(0, c);
    r.line = std::atoi(q.c_str() + c + 1);
    return r;
}

static std::string Relative(const std::string& path, const std::string& root) {
    if (root.empty()) return path;
    std::error_code ec;
    const fs::path rel = fs::path(path).lexically_relative(fs::path(root));
    const std::string s = rel.generic_string();
    return s.empty() || s.rfind("..", 0) == 0 ? fs::path(path).generic_string() : s;
}

std::vector<QuickOpenItem> RankQuickOpen(const std::string& query, const std::vector<std::string>& files,
                                         const std::vector<std::string>& recent, const std::string& root, std::size_t maxItems) {
    std::vector<QuickOpenItem> out;
    std::unordered_map<std::string, int> recentRank;
    for (std::size_t i = 0; i < recent.size(); ++i) recentRank.emplace(recent[i], (int)i);
    const std::string q = ParseQuickOpenQuery(query).text;
    std::set<std::string> seen;
    auto consider = [&](const std::string& f) {
        if (!seen.insert(f).second) return;
        QuickOpenItem it;
        it.path = f;
        it.label = Relative(f, root);
        auto rr = recentRank.find(f);
        it.recent = rr != recentRank.end();
        if (q.empty()) {
            it.score = it.recent ? 100000 - rr->second : 0;
        } else {
            const int byName = FuzzyScore(q, fs::path(f).filename().string());
            const int byPath = FuzzyScore(q, it.label);
            if (byName < 0 && byPath < 0) return;
            it.score = byName >= 0 ? byName * 3 + 10 : byPath;
            if (it.recent) it.score += std::max(1, 8 - rr->second);
        }
        out.push_back(std::move(it));
    };
    for (const auto& f : files) consider(f);
    for (const auto& r : recent) {   // a recent file that is not in the list (outside the project folder) still shows
        std::error_code ec;
        if (!seen.count(r) && fs::exists(r, ec)) consider(r);
    }
    std::stable_sort(out.begin(), out.end(), [](const QuickOpenItem& a, const QuickOpenItem& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.label < b.label;
    });
    if (out.size() > maxItems) out.resize(maxItems);
    return out;
}

std::vector<std::string> ListProjectScripts(const std::string& root, std::size_t limit) {
    std::vector<std::string> out;
    std::error_code ec;
    if (root.empty() || !fs::is_directory(root, ec)) return out;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end && out.size() < limit; it.increment(ec)) {
        if (ec) break;
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (!name.empty() && name[0] == '.') it.disable_recursion_pending();
            continue;
        }
        if (!LanguageForPath(name).empty() && it->is_regular_file(ec)) out.push_back(it->path().generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<TreeRow> BuildFileTree(const std::vector<std::string>& files, const std::string& root, const std::string& filter) {
    struct Node { std::map<std::string, Node> folders; std::vector<std::pair<std::string, std::string>> files; };
    Node top;
    const std::string f = okay::str::LowerAscii(filter);
    for (const auto& path : files) {
        const std::string rel = Relative(path, root);
        if (!f.empty() && okay::str::LowerAscii(rel).find(f) == std::string::npos) continue;
        Node* n = &top;
        std::size_t start = 0;
        for (std::size_t slash; (slash = rel.find('/', start)) != std::string::npos; start = slash + 1)
            n = &n->folders[rel.substr(start, slash - start)];
        n->files.push_back({rel.substr(start), path});
    }
    std::vector<TreeRow> rows;
    std::function<void(const Node&, int, const std::string&)> walk = [&](const Node& n, int depth, const std::string& prefix) {
        for (const auto& kv : n.folders) {
            const std::string p = prefix.empty() ? kv.first : prefix + "/" + kv.first;
            rows.push_back({kv.first, root.empty() ? p : (fs::path(root) / p).generic_string(), depth, true});
            walk(kv.second, depth + 1, p);
        }
        std::vector<std::pair<std::string, std::string>> fl = n.files;
        std::sort(fl.begin(), fl.end());
        for (const auto& kv : fl) rows.push_back({kv.first, kv.second, depth, false});
    };
    walk(top, 0, "");
    return rows;
}

// ---- symbols --------------------------------------------------------------------------------------------------------------
namespace {
struct Tk { std::string text; int line = 1, col = 0; std::size_t off = 0; bool ident = false; };
// Code tokens of a script: identifiers (split at dots) and single punctuation characters, comments and strings left out.
std::vector<Tk> CodeTokens(const std::string& language, const std::string& s) {
    const std::vector<char> code = CodeMaskFor(language, s);
    std::vector<Tk> out;
    int line = 1; std::size_t lineStart = 0;
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\n') { ++line; lineStart = ++i; continue; }
        if (!code[i] || std::isspace((unsigned char)c)) { ++i; continue; }
        if (std::isdigit((unsigned char)c)) { while (i < s.size() && (IsIdent(s[i]) || s[i] == '.') && code[i]) ++i; continue; }
        if (IsIdentStart(c)) {
            std::size_t j = i;
            while (j < s.size() && IsIdent(s[j])) ++j;
            out.push_back({s.substr(i, j - i), line, (int)(i - lineStart), i, true});
            i = j; continue;
        }
        out.push_back({std::string(1, c), line, (int)(i - lineStart), i, false});
        ++i;
    }
    return out;
}
std::vector<Symbol> LuaOutline(const std::string& text, const std::string& file) {
    std::vector<Symbol> out;
    const std::vector<Tk> t = CodeTokens("lua", text);
    std::vector<std::size_t> lineStart{0};
    for (std::size_t i = 0; i < text.size(); ++i) if (text[i] == '\n') lineStart.push_back(i + 1);
    auto firstOnTopLine = [&](const Tk& k) {   // the token starts its line, at column 0
        return k.col == 0 && (std::size_t)k.line - 1 < lineStart.size();
    };
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i].text == "function" && t[i].ident && i + 1 < t.size() && t[i + 1].ident) {
            std::size_t k = i + 1;
            std::string display = t[k].text, name = t[k].text;
            while (k + 2 < t.size() && (t[k + 1].text == "." || t[k + 1].text == ":") && t[k + 2].ident) {
                display += t[k + 1].text + t[k + 2].text; name = t[k + 2].text; k += 2;
            }
            if (k + 1 < t.size() && t[k + 1].text == "(") out.push_back({name, display, 'f', file, t[i + 1].line});
            continue;
        }
        if (t[i].text == "local" && firstOnTopLine(t[i]) && i + 1 < t.size() && t[i + 1].ident && t[i + 1].text != "function") {
            const bool table = i + 3 < t.size() && t[i + 2].text == "=" && t[i + 3].text == "{";
            out.push_back({t[i + 1].text, t[i + 1].text, table ? 'C' : 'v', file, t[i + 1].line});
            continue;
        }
        if (t[i].ident && firstOnTopLine(t[i]) && !IsKeyword("lua", t[i].text) && i + 2 < t.size() && t[i + 1].text == "=" &&
            t[i + 2].text == "{" && (i == 0 || t[i - 1].line != t[i].line))
            out.push_back({t[i].text, t[i].text, 'C', file, t[i].line});
    }
    return out;
}
} // namespace

std::vector<Symbol> OutlineOf(const std::string& language, const std::string& text, const std::string& file) {
    if (language == "lua") return LuaOutline(text, file);
    std::vector<Symbol> out;
    for (const auto& e : scripttext::Outline(text)) {
        Symbol s;
        s.kind = e.second.empty() ? 'f' : e.second[0];
        s.display = e.second.size() > 3 ? e.second.substr(3) : e.second;
        const std::size_t dot = s.display.rfind('.');
        s.name = dot == std::string::npos ? s.display : s.display.substr(dot + 1);
        s.file = file; s.line = e.first;
        out.push_back(std::move(s));
    }
    return out;
}

void SymbolIndex::SetFile(const std::string& path, const std::string& text, const std::string& language) {
    FileData d;
    d.language = language.empty() ? LanguageForPath(path) : language;
    d.text = text;
    d.symbols = OutlineOf(d.language, text, path);
    for (const Tk& k : CodeTokens(d.language, text))
        if (k.ident) d.uses[k.text].push_back({path, k.line, k.col, k.off});
    files_[path] = std::move(d);
}
void SymbolIndex::RemoveFile(const std::string& path) { files_.erase(path); }
const std::string* SymbolIndex::Text(const std::string& path) const {
    auto it = files_.find(path);
    return it == files_.end() ? nullptr : &it->second.text;
}
std::vector<std::string> SymbolIndex::Files() const {
    std::vector<std::string> out;
    for (const auto& kv : files_) out.push_back(kv.first);
    return out;
}
std::vector<Symbol> SymbolIndex::Definitions(const std::string& name) const {
    std::vector<Symbol> out;
    for (const auto& kv : files_) for (const auto& s : kv.second.symbols) if (s.name == name || s.display == name) out.push_back(s);
    return out;
}
std::vector<Symbol> SymbolIndex::FileSymbols(const std::string& path) const {
    auto it = files_.find(path);
    return it == files_.end() ? std::vector<Symbol>{} : it->second.symbols;
}
std::vector<Symbol> SymbolIndex::AllSymbols() const {
    std::vector<Symbol> out;
    for (const auto& kv : files_) out.insert(out.end(), kv.second.symbols.begin(), kv.second.symbols.end());
    return out;
}
std::vector<Occurrence> SymbolIndex::References(const std::string& name) const {
    std::vector<Occurrence> out;
    for (const auto& kv : files_) {
        auto u = kv.second.uses.find(name);
        if (u != kv.second.uses.end()) out.insert(out.end(), u->second.begin(), u->second.end());
    }
    return out;
}
std::string SymbolIndex::WordAt(const std::string& path, int line, int col) const {
    const std::string* t = Text(path);
    if (!t) return "";
    std::size_t o = OffsetOf(*t, line, col);
    std::size_t a = o, b = o;
    while (a > 0 && IsIdent((*t)[a - 1])) --a;
    while (b < t->size() && IsIdent((*t)[b])) ++b;
    if (a == b || std::isdigit((unsigned char)(*t)[a])) return "";
    return t->substr(a, b - a);
}

static std::string LineText(const std::string& text, int line) {
    const std::size_t a = OffsetOf(text, line, 0);
    std::size_t b = text.find('\n', a);
    if (b == std::string::npos) b = text.size();
    return text.substr(a, b - a);
}

RenamePlan PlanRename(const SymbolIndex& index, const std::string& from, const std::string& to) {
    RenamePlan p;
    p.from = from; p.to = to;
    if (from == to) { p.error = "The new name is the same as the old one."; return p; }
    if (!scripttext::IsValidNewName(to) || IsKeyword("lua", to) || IsKeyword("okayscript", to)) {
        p.error = "'" + to + "' is not a valid name (letters, digits and _, not a keyword, not starting with a digit).";
        return p;
    }
    const std::vector<Occurrence> uses = index.References(from);
    if (uses.empty()) { p.error = "'" + from + "' is not used in any project script."; return p; }
    const std::vector<Occurrence> clash = index.References(to);
    if (!clash.empty()) {
        p.error = "'" + to + "' is already used in " + fs::path(clash[0].file).filename().string() + " line " +
                  std::to_string(clash[0].line) + ".";
        return p;
    }
    std::map<std::string, std::vector<TextEdit>> perFile;
    for (const auto& o : uses) perFile[o.file].push_back({o.line, o.col, (int)from.size(), to});
    for (auto& kv : perFile) {
        const std::string* text = index.Text(kv.first);
        if (!text) continue;
        const std::string after = ApplyEdits(*text, kv.second);
        p.newTexts[kv.first] = after;
        std::set<int> lines;
        for (const auto& e : kv.second) lines.insert(e.line);
        for (int ln : lines) p.changes.push_back({kv.first, ln, LineText(*text, ln), LineText(after, ln)});
        p.count += (int)kv.second.size();
    }
    return p;
}

// ---- the background index builder -----------------------------------------------------------------------------------------
struct SymbolIndexBuilder::Job {
    std::vector<std::string> files;
    SymbolIndex result;
    okay::thr::AtomicInt done;
    okay::thr::AtomicInt read;       // files read and parsed so far (the loading bar's count)
    okay::thr::AtomicInt cancel;
    okay::thr::Thread* thread = nullptr;
    bool taken = false;
};
static int BuildIndexThread(void* p) {
    auto* j = static_cast<SymbolIndexBuilder::Job*>(p);
    for (const auto& f : j->files) {
        if (okay::thr::AtomicGet(&j->cancel)) break;
        std::ifstream in(f, std::ios::binary);
        if (in) {
            std::stringstream ss; ss << in.rdbuf();
            j->result.SetFile(f, ss.str());
        }
        okay::thr::AtomicAdd(&j->read, 1);
    }
    okay::thr::AtomicSet(&j->done, 1);
    return 0;
}
SymbolIndexBuilder::SymbolIndexBuilder() = default;
SymbolIndexBuilder::~SymbolIndexBuilder() { Cancel(); Wait(); delete job_; }
bool SymbolIndexBuilder::Start(const std::vector<std::string>& files) {
    if (Busy()) return false;
    Wait();
    delete job_;
    job_ = new Job();
    job_->files = files;
    job_->thread = okay::thr::CreateThread(&BuildIndexThread, "symbol-index", job_);
    if (!job_->thread) BuildIndexThread(job_);   // no thread: build here (still correct, just on this thread)
    return true;
}
bool SymbolIndexBuilder::Busy() const { return job_ && okay::thr::AtomicGet(&job_->done) == 0; }
std::size_t SymbolIndexBuilder::Done() const { return job_ ? (std::size_t)okay::thr::AtomicGet(&job_->read) : 0; }
std::size_t SymbolIndexBuilder::Total() const { return job_ ? job_->files.size() : 0; }
void SymbolIndexBuilder::Cancel() { if (job_) okay::thr::AtomicSet(&job_->cancel, 1); }
bool SymbolIndexBuilder::Cancelled() const { return job_ && okay::thr::AtomicGet(&job_->cancel) != 0; }
void SymbolIndexBuilder::Wait() {
    if (job_ && job_->thread) { okay::thr::WaitThread(job_->thread, nullptr); job_->thread = nullptr; }
}
bool SymbolIndexBuilder::Poll(SymbolIndex& out) {
    if (!job_ || job_->taken || okay::thr::AtomicGet(&job_->done) == 0) return false;
    Wait();
    job_->taken = true;
    if (okay::thr::AtomicGet(&job_->cancel)) return false;   // a cancelled build hands nothing over
    out = std::move(job_->result);
    return true;
}

// ---- find and replace -----------------------------------------------------------------------------------------------------
namespace {
struct LineMap {
    std::vector<std::size_t> starts{0};
    explicit LineMap(const std::string& t) { for (std::size_t i = 0; i < t.size(); ++i) if (t[i] == '\n') starts.push_back(i + 1); }
    void Place(TextMatch& m) const {
        const auto it = std::upper_bound(starts.begin(), starts.end(), m.offset);
        const std::size_t li = (std::size_t)(it - starts.begin()) - 1;
        m.line = (int)li + 1; m.col = (int)(m.offset - starts[li]);
    }
};
bool WholeWordAt(const std::string& t, std::size_t a, std::size_t len) {
    return (a == 0 || !IsIdent(t[a - 1])) && (a + len >= t.size() || !IsIdent(t[a + len]));
}
// Every match as (offset, length, the regex match for $1 replacement).
bool Matches(const std::string& text, const std::string& needle, const FindOptions& opt, std::vector<TextMatch>& out,
             std::vector<std::smatch>* groups, std::string* error) {
    if (needle.empty()) return true;
    if (!opt.regex) {
        const std::string hay = opt.matchCase ? text : okay::str::LowerAscii(text), nd = opt.matchCase ? needle : okay::str::LowerAscii(needle);
        for (std::size_t p = hay.find(nd); p != std::string::npos; p = hay.find(nd, p + 1)) {
            if (opt.wholeWord && !WholeWordAt(text, p, nd.size())) continue;
            out.push_back({p, nd.size(), 0, 0});
            p += nd.size() - 1;
        }
        return true;
    }
    try {
        auto flags = std::regex::ECMAScript;
        if (!opt.matchCase) flags |= std::regex::icase;
        const std::regex re(opt.wholeWord ? "\\b(?:" + needle + ")\\b" : needle, flags);
        for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
            if (it->length(0) == 0) continue;   // an empty match finds nothing to show or replace
            out.push_back({(std::size_t)it->position(0), (std::size_t)it->length(0), 0, 0});
            if (groups) groups->push_back(*it);
        }
    } catch (const std::regex_error& e) {
        if (error) *error = std::string("Bad regular expression: ") + e.what();
        out.clear();
        return false;
    }
    return true;
}
} // namespace

std::vector<TextMatch> FindAll(const std::string& text, const std::string& needle, const FindOptions& opt, std::string* error) {
    std::vector<TextMatch> out;
    if (error) error->clear();
    if (!Matches(text, needle, opt, out, nullptr, error)) return {};
    const LineMap lm(text);
    for (auto& m : out) lm.Place(m);
    return out;
}

std::string ReplaceAll(const std::string& text, const std::string& needle, const std::string& replacement,
                       const FindOptions& opt, int* count, std::string* error) {
    if (count) *count = 0;
    if (error) error->clear();
    std::vector<TextMatch> ms;
    std::vector<std::smatch> groups;
    if (!Matches(text, needle, opt, ms, opt.regex ? &groups : nullptr, error) || ms.empty()) return text;
    std::string out;
    std::size_t at = 0;
    for (std::size_t i = 0; i < ms.size(); ++i) {
        out.append(text, at, ms[i].offset - at);
        out += opt.regex ? groups[i].format(replacement) : replacement;
        at = ms[i].offset + ms[i].length;
    }
    out.append(text, at, std::string::npos);
    if (count) *count = (int)ms.size();
    return out;
}

std::vector<FileMatch> FindInTexts(const std::map<std::string, std::string>& texts, const std::string& needle,
                                   const FindOptions& opt, std::size_t maxResults, std::string* error) {
    std::vector<FileMatch> out;
    for (const auto& kv : texts) {
        std::string err;
        for (const auto& m : FindAll(kv.second, needle, opt, &err)) {
            if (out.size() >= maxResults) return out;
            out.push_back({kv.first, m, LineText(kv.second, m.line)});
        }
        if (!err.empty()) { if (error) *error = err; return {}; }
    }
    return out;
}

// ---- edits and fixes ------------------------------------------------------------------------------------------------------
std::size_t OffsetOf(const std::string& text, int line, int col) {
    if (line < 1) return text.size();
    std::size_t o = 0;
    for (int l = 1; l < line; ++l) {
        const std::size_t nl = text.find('\n', o);
        if (nl == std::string::npos) return text.size();
        o = nl + 1;
    }
    std::size_t end = text.find('\n', o);
    if (end == std::string::npos) end = text.size();
    return std::min(o + (std::size_t)std::max(col, 0), end);
}

std::string ApplyEdits(const std::string& text, std::vector<TextEdit> edits) {
    struct E { std::size_t a, len; std::string t; };
    std::vector<E> es;
    for (const auto& e : edits) {
        const std::size_t a = OffsetOf(text, e.line, e.col);
        es.push_back({a, std::min((std::size_t)std::max(e.length, 0), text.size() - a), e.text});
    }
    std::stable_sort(es.begin(), es.end(), [](const E& x, const E& y) { return x.a > y.a; });
    std::string out = text;
    for (const auto& e : es) out.replace(e.a, e.len, e.t);
    return out;
}

std::string NearestName(const std::string& word, const std::vector<std::string>& known) {
    std::string best;
    int bestD = std::max(1, (int)word.size() / 3) + 1;
    const std::string lw = okay::str::LowerAscii(word);
    for (const auto& k : known) {
        if (k == word) return "";                                   // it is known: nothing to suggest
        const int d = okay::editor::vsed::searchnav::EditDistance(lw, okay::str::LowerAscii(k));   // a case slip counts as 0
        if (d < bestD) { bestD = d; best = k; }
    }
    return best;
}

QuickFix FixFromSuggestion(const Diagnostic& d, const std::string& text) {
    QuickFix f;
    const std::string key = "Did you mean ";
    const std::size_t at = d.message.find(key);
    if (at == std::string::npos || d.line < 1) return f;
    std::size_t e = at + key.size();
    std::string want;
    while (e < d.message.size() && (IsIdent(d.message[e]) || d.message[e] == '.' || d.message[e] == ':')) want += d.message[e++];
    if (want.empty()) return f;
    const std::string line = LineText(text, d.line);
    std::size_t c = d.col > 0 ? (std::size_t)d.col - 1 : line.find_first_not_of(" \t");
    if (c == std::string::npos || c >= line.size()) return f;
    while (c > 0 && IsIdent(line[c - 1])) --c;               // the whole word, wherever in it the column points
    std::size_t b = c;
    while (b < line.size() && IsIdent(line[b])) ++b;
    if (b == c) return f;
    // A suggestion with a dot replaces as much of the dotted name as it covers ("Input.GetKey" over "Input.GetKeyy").
    std::size_t a = c;
    if (want.find('.') != std::string::npos || want.find(':') != std::string::npos)
        while (a > 0 && (IsIdent(line[a - 1]) || line[a - 1] == '.' || line[a - 1] == ':')) --a;
    f.title = "Change to '" + want + "'";
    f.edits.push_back({d.line, (int)a, (int)(b - a), want});
    return f;
}

std::vector<Diagnostic> BasicLint(const std::string& language, const std::string& text, const std::vector<std::string>& known) {
    std::vector<Diagnostic> out;
    const bool lua = language == "lua";
    const std::vector<Tk> t = CodeTokens(language, text);
    std::unordered_set<std::string> knownSet(known.begin(), known.end());
    std::unordered_set<std::string> declared;
    std::unordered_map<std::string, int> useCount;
    for (const auto& s : OutlineOf(language, text)) declared.insert(s.name);
    auto isPunct = [&](std::size_t i, const char* p) { return i < t.size() && !t[i].ident && t[i].text == p; };
    auto member = [&](std::size_t i) { return i > 0 && (isPunct(i - 1, ".") || isPunct(i - 1, ":")); };
    auto assigned = [&](std::size_t i) { return isPunct(i + 1, "=") && !isPunct(i + 2, "=") && !isPunct(i + 2, ">"); };
    // A word that can stand before a declared name: a type (any non-keyword name, or a built-in type keyword) or a modifier.
    static const std::unordered_set<std::string> typeKw = {"var", "int", "float", "double", "bool", "string", "string_view", "char", "long",
        "short", "signed", "unsigned", "object", "const", "static", "public", "private", "protected", "readonly", "let", "out", "ref", "params", "void"};
    auto typeWord = [&](const std::string& w) { return !IsKeyword(language, w) || typeKw.count(w) != 0; };
    // Declarations: assignments, locals, parameters, loop variables, typed declarations.
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (!t[i].ident) continue;
        ++useCount[t[i].text];
        if (member(i)) continue;
        if (assigned(i)) declared.insert(t[i].text);
        if (lua && (t[i].text == "local" || t[i].text == "for")) {
            for (std::size_t k = i + 1; k < t.size() && (t[k].ident || isPunct(k, ",")); ++k)
                if (t[k].ident && t[k].text != "function" && t[k].text != "in") declared.insert(t[k].text); else if (!isPunct(k, ",")) break;
        }
        if (lua && (t[i].text == "goto" || (isPunct(i - 1, ":") && isPunct(i - 2, ":")))) {   // goto label / ::label::
            if (t[i].text == "goto" && i + 1 < t.size()) declared.insert(t[i + 1].text); else declared.insert(t[i].text);
        }
        if (lua && t[i].text == "function") {   // parameters
            std::size_t k = i + 1;
            while (k < t.size() && !isPunct(k, "(")) ++k;
            for (++k; k < t.size() && !isPunct(k, ")"); ++k) if (t[k].ident) declared.insert(t[k].text);
        }
        if (!lua) {
            // `import "file" as name`, `catch (e)`
            if (t[i].text == "as" && i + 1 < t.size() && t[i + 1].ident) declared.insert(t[i + 1].text);
            if (t[i].text == "catch" && isPunct(i + 1, "(") && i + 2 < t.size() && t[i + 2].ident && isPunct(i + 3, ")"))
                declared.insert(t[i + 2].text);
            // `Type name` (a declaration, a parameter, foreach (var x in), catch (E e)), and a lambda's `x =>`.
            if (i + 1 < t.size() && t[i + 1].ident && t[i + 1].line == t[i].line && !IsKeyword(language, t[i + 1].text) &&
                typeWord(t[i].text))
                declared.insert(t[i + 1].text);
            if (isPunct(i + 1, "=") && isPunct(i + 2, ">")) declared.insert(t[i].text);
            // after a generic or array type: `List<Enemy> enemies;`, `int[] xs = ...`
            if (i > 0 && (isPunct(i - 1, ">") || isPunct(i - 1, "]")) && t[i - 1].line == t[i].line &&
                (isPunct(i + 1, ";") || isPunct(i + 1, "=") || isPunct(i + 1, ",") || isPunct(i + 1, ")")))
                declared.insert(t[i].text);
            // a bare function's parameters: name(a, b) {
            if (isPunct(i + 1, "(")) {
                std::size_t k = i + 2; int depth = 1;
                std::vector<std::string> params;
                for (; k < t.size() && depth > 0; ++k) {
                    if (isPunct(k, "(")) ++depth; else if (isPunct(k, ")")) --depth;
                    else if (t[k].ident && depth == 1) params.push_back(t[k].text);
                }
                if (isPunct(k, "{")) declared.insert(params.begin(), params.end());
            }
        }
    }
    std::set<std::string> reported;
    for (std::size_t i = 0; i < t.size(); ++i) {
        const Tk& k = t[i];
        if (!k.ident || member(i) || IsKeyword(language, k.text) || knownSet.count(k.text)) continue;
        if (lua && isPunct(i - 1, "<") && isPunct(i + 1, ">")) continue;           // a local's attribute: <const>, <close>
        if (isPunct(i + 1, ".") || isPunct(i + 1, ":")) continue;                // a receiver: a module, a type or a table
        if (!lua && std::isupper((unsigned char)k.text[0])) continue;            // C#-style types, enums and engine classes
        if (!lua && i > 0 && t[i - 1].ident && t[i - 1].line == k.line && typeWord(t[i - 1].text)) continue;   // a declaration
        if (!lua && (isPunct(i - 1, "[") || isPunct(i - 1, "<") || isPunct(i + 1, ">"))) continue;   // attributes, generics
        const bool call = isPunct(i + 1, "(");
        if (call) {
            if (!lua || declared.count(k.text) || (i > 0 && t[i - 1].text == "function")) continue;
            // Lua: a call to a name that is defined nowhere and that the engine does not have.
            const std::string nearest = NearestName(k.text, known);
            if (!reported.insert("c:" + k.text).second) continue;
            Diagnostic d;
            d.line = k.line; d.col = k.col + 1; d.severity = 1; d.source = "lint";
            d.message = "'" + k.text + "' is not defined" + (nearest.empty() ? std::string(".") : ". Did you mean " + nearest + "?");
            if (!nearest.empty()) d.fixes.push_back({"Change to '" + nearest + "'", {{k.line, k.col, (int)k.text.size(), nearest}}});
            out.push_back(std::move(d));
            continue;
        }
        if (declared.count(k.text) || assigned(i)) continue;
        if (!reported.insert("u:" + k.text).second) continue;
        Diagnostic d;
        d.line = k.line; d.col = k.col + 1; d.severity = 2; d.source = "lint";
        d.message = "'" + k.text + "' is never declared.";
        const std::string lineText = LineText(text, k.line);
        const std::string indent = lineText.substr(0, lineText.find_first_not_of(" \t") == std::string::npos ? 0 : lineText.find_first_not_of(" \t"));
        d.fixes.push_back({"Declare '" + k.text + "'",
                           {{k.line, 0, 0, indent + (lua ? "local " + k.text + " = nil\n" : "var " + k.text + " = 0;\n")}}});
        const std::string nearest = NearestName(k.text, std::vector<std::string>(declared.begin(), declared.end()));
        if (!nearest.empty()) d.fixes.push_back({"Change to '" + nearest + "'", {{k.line, k.col, (int)k.text.size(), nearest}}});
        out.push_back(std::move(d));
    }
    // Unused locals: `local x = ...` (Lua) or `var x = ...` inside a function (OkayScript), the name used nowhere else.
    for (std::size_t i = 0; i + 2 < t.size(); ++i) {
        const bool decl = lua ? t[i].text == "local" : (t[i].text == "var" && t[i].col > 0);
        if (!decl || !t[i + 1].ident || t[i + 1].text == "function" || !isPunct(i + 2, "=")) continue;
        if (useCount[t[i + 1].text] != 1) continue;
        const std::string lineText = LineText(text, t[i].line);
        if (lineText.find_first_not_of(" \t") != (std::size_t)t[i].col) continue;   // only a line that is just this statement
        Diagnostic d;
        d.line = t[i + 1].line; d.col = t[i + 1].col + 1; d.severity = 2; d.source = "lint";
        d.message = "'" + t[i + 1].text + "' is never used.";
        const bool lastLine = text.find('\n', OffsetOf(text, d.line, 0)) == std::string::npos;
        d.fixes.push_back({"Remove '" + t[i + 1].text + "'", {{d.line, 0, (int)lineText.size() + (lastLine ? 0 : 1), ""}}});
        out.push_back(std::move(d));
    }
    std::stable_sort(out.begin(), out.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.line < b.line; });
    return out;
}

// ---- small editing helpers ------------------------------------------------------------------------------------------------
std::string ToggleComment(const std::string& text, int first, int last, const std::string& prefix) {
    std::vector<std::string> lines;
    { std::size_t a = 0; for (;;) { std::size_t b = text.find('\n', a); if (b == std::string::npos) { lines.push_back(text.substr(a)); break; } lines.push_back(text.substr(a, b - a)); a = b + 1; } }
    first = std::max(first, 1); last = std::min(last, (int)lines.size());
    bool all = true, any = false;
    for (int l = first; l <= last; ++l) {
        const std::string& s = lines[(std::size_t)l - 1];
        const std::size_t nb = s.find_first_not_of(" \t");
        if (nb == std::string::npos) continue;
        any = true;
        if (s.compare(nb, prefix.size(), prefix) != 0) all = false;
    }
    if (!any) return text;
    for (int l = first; l <= last; ++l) {
        std::string& s = lines[(std::size_t)l - 1];
        const std::size_t nb = s.find_first_not_of(" \t");
        if (nb == std::string::npos) continue;
        if (all) {
            std::size_t len = prefix.size();
            if (nb + len < s.size() && s[nb + len] == ' ') ++len;
            s.erase(nb, len);
        } else s.insert(nb, prefix + " ");
    }
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) { out += lines[i]; if (i + 1 < lines.size()) out += '\n'; }
    return out;
}

CaretCall CallAtCaret(const std::string& text, std::size_t caret) {
    CaretCall ci;
    caret = std::min(caret, text.size());
    int depth = 0, commas = 0;
    for (std::size_t i = caret; i > 0; --i) {
        const char c = text[i - 1];
        if (c == '\n' && depth == 0 && caret - i > 400) break;
        if (c == ')' || c == ']' || c == '}') { ++depth; continue; }
        if (c == '[' || c == '{') { if (depth == 0) return ci; --depth; continue; }
        if (c == '(') {
            if (depth > 0) { --depth; continue; }
            std::size_t e = i - 1;
            while (e > 0 && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
            std::size_t a = e;
            while (a > 0 && (IsIdent(text[a - 1]) || text[a - 1] == '.' || text[a - 1] == ':')) --a;
            if (a == e) return ci;
            ci.name = text.substr(a, e - a);
            ci.argIndex = commas;
            return ci;
        }
        if (c == ',' && depth == 0) ++commas;
        if (c == ';' && depth == 0) return ci;
    }
    return ci;
}

// ---- templates ------------------------------------------------------------------------------------------------------------
std::vector<ScriptTemplate> TemplatesFor(const std::string& language) {
    std::vector<ScriptTemplate> out;
    out.push_back({"behaviour", "Behaviour (on_start and on_update)", okay::StarterScriptSource(language)});
    if (language == "lua") {   // our own Lua (LuaScriptVM) on the OkayEngine API: every template loads and runs there
        out.push_back({"empty", "Empty", "local Script = {}\n\nreturn Script\n"});
        out.push_back({"trigger", "Trigger zone",
                       "local Script = {}\n\n-- Runs when another object comes into this object's trigger zone.\nfunction Script:on_overlap_begin(other)\n"
                       "    Okay.log(Okay.Objects.name(other) .. \" entered {Name}\")\nend\n\n-- Runs when it leaves.\nfunction Script:on_overlap_end(other)\nend\n\nreturn Script\n"});
        out.push_back({"mover", "Mover (moves every frame)",
                       "local Script = {\n    speed = 2,   -- settings show in the Inspector\n}\n\nfunction Script:on_update(dt)\n"
                       "    Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0))\nend\n\nreturn Script\n"});
        out.push_back({"timer", "Timer (waits and repeats)",
                       "local Script = {\n    interval = 1,\n    ticks = 0,\n}\n\nfunction Script:on_start()\n"
                       "    Okay.Timer.every(self.interval, function()\n        self.ticks = self.ticks + 1\n        Okay.log(\"tick \" .. self.ticks)\n    end)\nend\n\nreturn Script\n"});
        return out;
    }
    if (language == "javascript") {   // our own JavaScript (JavaScriptVM) on the OkayEngine API
        out.push_back({"empty", "Empty", "export default class {Name} {\n}\n"});
        out.push_back({"trigger", "Trigger zone",
                       "export default class {Name} {\n    // Runs when another object comes into this object's trigger zone.\n"
                       "    onOverlapBegin(other) {\n        Okay.log(Okay.Objects.name(other) + \" entered {Name}\");\n    }\n\n"
                       "    // Runs when it leaves.\n    onOverlapEnd(other) {\n    }\n}\n"});
        out.push_back({"mover", "Mover (moves every frame)",
                       "export default class {Name} {\n    speed = 2;   // settings show in the Inspector\n\n"
                       "    onUpdate(dt) {\n        Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0));\n    }\n}\n"});
        out.push_back({"timer", "Timer (waits and repeats)",
                       "export default class {Name} {\n    interval = 1;\n    ticks = 0;\n\n    onStart() {\n"
                       "        Okay.Timer.every(this.interval, () => {\n            this.ticks++;\n            Okay.log(\"tick \" + this.ticks);\n        });\n    }\n}\n"});
        return out;
    }
    if (language == "csharp") {   // our own C# interpreter (CSharpScriptVM) on the OkayEngine API: every template compiles and runs
        out.push_back({"empty", "Empty", "using Okay;\n\npublic class {Name} : Script\n{\n}\n"});
        out.push_back({"trigger", "Trigger zone",
                       "using Okay;\n\npublic class {Name} : Script\n{\n"
                       "    // Runs when another object comes into this object's trigger zone.\n"
                       "    void OnOverlapBegin(GameObject other)\n    {\n        Okay.Log($\"{Okay.Objects.Name(other)} came into {Okay.Objects.Name()}\");\n    }\n\n"
                       "    // Runs when it leaves.\n    void OnOverlapEnd(GameObject other)\n    {\n    }\n}\n"});
        out.push_back({"mover", "Mover (moves every frame)",
                       "using Okay;\n\npublic class {Name} : Script\n{\n"
                       "    // setting range=0..20 unit=\"m/s\" tip=\"How fast it moves\"\n"
                       "    public float speed = 2f;   // settings show in the Inspector\n\n"
                       "    void OnUpdate(float dt)\n    {\n        Okay.Transform.MoveBy(new Vector3(speed * dt, 0, 0));\n    }\n}\n"});
        out.push_back({"timer", "Timer (waits and repeats)",
                       "using Okay;\n\npublic class {Name} : Script\n{\n"
                       "    public float interval = 1f;\n\n"
                       "    void OnStart()\n    {\n        // Tick runs every `interval` seconds until the object is removed\n"
                       "        Okay.Timer.Every(interval, Tick);\n    }\n\n"
                       "    void Tick()\n    {\n        Okay.Log(\"tick\");\n    }\n}\n"});
        return out;
    }
    out.push_back({"empty", "Empty", "// {Name}\n"});
    out.push_back({"trigger", "Trigger zone",
                   "// Runs when another object enters this object's trigger.\nfunction on_overlap_begin(other)\n{\n"
                   "    Okay.log(\"{Name}: entered\")\n}\n\n// Runs when it leaves.\nfunction on_overlap_end(other)\n{\n}\n"});
    out.push_back({"mover", "Mover (moves every frame)",
                   "var speed = 2   // settings show in the Inspector\n\n"
                   "function on_update(dt)\n{\n    Okay.Transform.move_by(vec3(speed * dt, 0, 0))\n}\n"});
    return out;
}
std::string FillTemplate(const std::string& body, const std::string& name) {
    std::string out = body;
    for (std::size_t p = out.find("{Name}"); p != std::string::npos; p = out.find("{Name}", p + name.size())) out.replace(p, 6, name);
    return out;
}

// ---- formatting and joining ---------------------------------------------------------------------------------------------------
std::string ReindentByBraces(const std::string& src) {
    const std::vector<char> code = scripttext::CodeMask(src);
    std::string out;
    out.reserve(src.size() + 64);
    int depth = 0;
    for (std::size_t ls = 0; ls <= src.size();) {
        std::size_t le = src.find('\n', ls);
        if (le == std::string::npos) le = src.size();
        std::size_t a = ls, b = le;
        while (a < b && (src[a] == ' ' || src[a] == '\t')) ++a;
        while (b > a && (src[b - 1] == ' ' || src[b - 1] == '\t' || src[b - 1] == '\r')) --b;
        int net = 0, leadClose = 0;
        bool sawOther = false;
        for (std::size_t i = a; i < b; ++i) {
            if (!code[i]) { sawOther = true; continue; }
            if (src[i] == '{') { ++net; sawOther = true; }
            else if (src[i] == '}') { --net; if (!sawOther) ++leadClose; }
            else if (src[i] != ' ' && src[i] != '\t') sawOther = true;
        }
        const int indent = std::max(0, depth - leadClose);
        if (b > a) out.append((std::size_t)indent * 4, ' ');
        out.append(src, a, b - a);
        depth = std::max(0, depth + net);
        if (le == src.size()) break;
        out += '\n';
        ls = le + 1;
    }
    return out;
}

std::string JoinLines(const std::string& text, int first, int count) {
    if (first < 1 || count < 1) return text;
    std::size_t at = OffsetOf(text, first, 0);
    std::string out = text;
    for (int k = 0; k < count; ++k) {
        const std::size_t nl = out.find('\n', at);
        if (nl == std::string::npos) break;
        std::size_t end = nl + 1;
        while (end < out.size() && (out[end] == ' ' || out[end] == '\t')) ++end;
        std::size_t start = nl;
        while (start > at && (out[start - 1] == ' ' || out[start - 1] == '\t')) --start;
        const bool tight = end >= out.size() || out[end] == '\n' || std::strchr(")]},;", out[end]) != nullptr || start == at ||
                           std::strchr("([{", out[start - 1]) != nullptr;
        out.replace(start, end - start, tight ? "" : " ");
    }
    return out;
}

// ---- snippets and reference ---------------------------------------------------------------------------------------------------
// The editor's own behaviour templates and C# snippets (moved here from the Script Editor window in editor/main.cpp, unchanged).
const std::vector<Snippet>& BuiltinSnippets() {
    struct Snip { const char* group; const char* name; const char* desc; const char* text; };
    static const Snip snips[] = {
            // ---- Basics ----
            {"Basics", "One-line script (bare)", "No functions needed - a bare script runs every frame.",
                "spin(90)\n"},
            {"Basics", "New script (on_start + on_update)", "The two lifecycle functions with comments.",
                "// Runs once when this object wakes up.\nfunction on_start() {\n    \n}\n\n// Runs every frame. dt = seconds since the last frame.\nfunction on_update(dt) {\n    \n}\n"},
            {"Basics", "on_start() - runs once", "Setup code that runs a single time.",
                "function on_start() {\n    \n}\n"},
            {"Basics", "on_update(dt) - every frame", "Code that runs each frame.",
                "function on_update(dt) {\n    \n}\n"},
            {"Basics", "on_hit_begin(other) - when hit", "Runs when this object collides.",
                "function on_hit_begin(other) {\n    \n}\n"},
            // ---- Movement ----
            {"Movement", "Move with WASD / arrows", "The WHOLE script is one line (runs every frame).",
                "on_key_move(5)   // WASD / arrows, speed 5\n"},
            {"Movement", "Jump on Space", "Upward push when Space is pressed (needs a Rigidbody).",
                "if (key_down(\"space\")) jump(8)   // no braces needed for one line\n"},
            {"Movement", "Shoot on a cooldown", "Fire at most a few times a second — cooldown() gates the rate.",
                "function on_update(dt) {\n    if (mouse(0) && cooldown(\"shoot\", 0.25)) {\n        spawn(\"examples/node_playground/shot.okayprefab\", pos_x(), pos_y())\n    }\n}\n"},
            {"Movement", "Follow the player", "One line: walk toward the object named Player.",
                "follow(\"Player\", 3)\n"},
            {"Movement", "Smooth follow", "Glides toward Player with easing (softer than follow).",
                "smooth_follow(\"Player\", 4)\n"},
            {"Movement", "Platformer controller", "A whole side-scroller in one line: A/D move, W/Up jump (needs a Rigidbody2D).",
                "platformer(6, 10)\n"},
            {"Movement", "Spin forever", "One line: smooth rotation, degrees per second.",
                "spin(90)\n"},
            {"Movement", "Key event -> function", "Call your own function the frame a key is pressed.",
                "on_key(\"space\", \"shoot\")\n\nfunction shoot() {\n    spawn(\"examples/node_playground/shot.okayprefab\", pos_x(), pos_y())\n}\n"},
            {"Movement", "Shoot on click", "Spawn a bullet where we are when clicked.",
                "function on_update(dt) {\n    if (mouse_down(0)) {\n        spawn(\"examples/node_playground/shot.okayprefab\", pos_x(), pos_y())\n    }\n}\n"},
            // ---- Gameplay ----
            {"Gameplay", "Health + take damage", "A hp value that drops on collision and dies at 0.",
                "function on_start() {\n    hp = 100\n}\n\nfunction on_hit_begin(other) {\n    hp = hp - 10\n    if (hp <= 0) {\n        destroy()\n    }\n}\n"},
            {"Gameplay", "Collect coin (+score)", "One line + remove: add_score does the shared score.",
                "function on_hit_begin(other) {\n    add_score(1)\n    destroy()\n}\n"},
            {"Gameplay", "Spawn on a timer", "One line with timer() - no accumulator needed.",
                "if (timer(\"spawn\", 2)) {\n    spawn(\"examples/node_playground/marker.okayprefab\", pos_x(), pos_y())\n}\n"},
            {"Gameplay", "Countdown to a scene", "Tick a timer down, then load a scene.",
                "function on_start() {\n    timeLeft = 10\n}\n\nfunction on_update(dt) {\n    timeLeft = timeLeft - dt\n    if (timeLeft <= 0) {\n        print(\"Game over\")\n    }\n}\n"},
            {"Gameplay", "When the player is close", "Prints a line while this object is within 3 units of Player.",
                "function on_update(dt) {\n    if (dist_to(\"Player\") < 3) {\n        print(\"Player is close\")\n    }\n}\n"},
            {"Gameplay", "Spawn a wave (loop)", "Create a row of enemies at start.",
                "function on_start() {\n    // Spawn 5 enemies in a row.\n    for (i = 0; i < 5; i = i + 1) {\n        spawn(\"examples/node_playground/marker.okayprefab\", i * 2, 0)\n    }\n}\n"},
            // ---- HUD (on-screen UI from script) ----
            {"HUD", "Health bar + buttons", "A draggable window with a bar and two buttons.",
                "function on_start() {\n    hp = 100\n}\n\nfunction on_update(dt) {\n    ui_begin(\"HUD\", 24, 24, 240, 130)\n    ui_text(\"Health\")\n    ui_progress(hp / 100)\n    if (ui_button(\"Heal\")) { hp = 100 }\n    ui_sameline()\n    if (ui_button(\"Hurt\")) { hp = hp - 10 }\n    ui_end()\n}\n"},
            // ---- Logic (building blocks) ----
            {"Logic", "if / else", "A branch.",
                "if (/* condition */) {\n    \n} else {\n    \n}\n"},
            {"Logic", "for loop", "Repeat a fixed number of times.",
                "for (i = 0; i < 10; i = i + 1) {\n    \n}\n"},
            {"Logic", "while loop", "Repeat while a condition holds.",
                "while (/* condition */) {\n    \n}\n"},
            // ---- Data (save / share) ----
            {"Data", "Shared variable (set / get)", "Read/write a value any script can see.",
                "set(\"score\", get(\"score\") + 1)\n"},
            {"Data", "Save & load to disk", "Persist a value between play sessions.",
                "save(\"coins\", get(\"coins\"))\ncoins = load(\"coins\", 0)\n"},
            // ---- Enemy AI ----
            {"Enemy AI", "Chase, stop in range", "One line: chase with a stop distance.",
                "follow(\"Player\", 2, 1)   // chase, stop 1 unit away\n"},
            {"Enemy AI", "Patrol between two points", "One line: walk back and forth.",
                "patrol(-4, 0, 4, 0, 2)   // (-4,0) to (4,0) at speed 2\n"},
            {"Enemy AI", "Orbit the player", "One line: circle a named object.",
                "orbit(\"Player\", 3, 90)   // radius 3, 90 deg/sec\n"},
            {"Enemy AI", "Flee from the player", "One line: run away from a named object.",
                "flee(\"Player\", 3)\n"},
            // ---- Abilities ----
            {"Abilities", "Ability with cooldown", "Fire on Space, but only every 1.5s.",
                "function on_start() {\n    cd = 0\n}\n\nfunction on_update(dt) {\n    if (cd > 0) { cd = cd - dt }\n    if (key_down(\"space\") && cd <= 0) {\n        cd = 1.5   // seconds until it can fire again\n        spawn(\"examples/node_playground/shot.okayprefab\", pos_x(), pos_y())\n    }\n}\n"},
            {"Abilities", "Delay then act (once)", "Wait 3 seconds after start, then do something.",
                "function on_start() {\n    t = 0\n    done = 0\n}\n\nfunction on_update(dt) {\n    if (done == 0) {\n        t = t + dt\n        if (t >= 3) {\n            done = 1\n            // ... runs once, 3 seconds in ...\n        }\n    }\n}\n"},
            // ---- Effects ----
            {"Effects", "Flash red when hit", "One call: turn red then fade back.",
                "function on_hit_begin(other) {\n    flash(1, 0, 0)\n}\n"},
            {"Effects", "Shake when hit", "One call: a quick decaying shake.",
                "function on_hit_begin(other) {\n    shake(0.4, 0.3)\n}\n"},
            {"Effects", "Explode when hit", "One call: burst particles + remove this object.",
                "function on_hit_begin(other) {\n    explode(30)\n}\n"},
            {"Effects", "Pulse forever (scale)", "One-line juice (bare script).",
                "pulse(0.2, 3)\n"},
            // ---- Camera ----
            {"Camera", "Camera follows me", "One line: keep the camera centered on this object.",
                "set_cam(pos_x(), pos_y())\n"},
            // ---- Input ----
            {"Input", "Restart level on R", "Reload the current scene.",
                "function on_update(dt) {\n    if (key_down(\"r\")) {\n        reload_scene()\n    }\n}\n"},
            {"Input", "Next scene on N", "Advance to the next scene in the build list.",
                "function on_update(dt) {\n    if (key_down(\"n\")) {\n        load_next_scene()\n    }\n}\n"},
            {"Input", "Toggle a menu with M", "Show / hide an object named Menu.",
                "function on_start() {\n    shown = 0\n}\n\nfunction on_update(dt) {\n    if (key_down(\"m\")) {\n        shown = 1 - shown\n        if (shown == 1) { activate(\"Menu\") } else { deactivate(\"Menu\") }\n    }\n}\n"},
            {"Input", "Pause toggle on P", "Flip a shared 'paused' flag other scripts read.",
                "function on_update(dt) {\n    if (key_down(\"p\")) {\n        set(\"paused\", 1 - get(\"paused\"))\n    }\n}\n"},
            // ---- Platformer ----
            {"Platformer", "Run + jump", "Move left/right and jump with Space (needs a Rigidbody).",
                "function on_update(dt) {\n    move(axis_x() * 5 * dt, 0)\n    if (key_down(\"space\")) {\n        jump(9)\n    }\n}\n"},
            // ---- Mini-games ----
            {"Mini-games", "Pong paddle (W/S)", "Move a paddle up/down and clamp it on screen.",
                "function on_update(dt) {\n    if (key(\"w\")) { move(0, 5 * dt, 0) }\n    if (key(\"s\")) { move(0, -5 * dt, 0) }\n    keep_in_box(-8, -4, -8, 4)   // fixed x, clamp y\n}\n"},
            {"Mini-games", "Bouncing ball", "Launch once, then bounce off the walls forever.",
                "function on_start() {\n    set_velocity(4, 3)\n}\n\nfunction on_update(dt) {\n    bounce_in_box(-8, -5, 8, 5)\n}\n"},
            {"Mini-games", "Stay on screen", "One line: clamp this object to the play area.",
                "keep_in_box(-8, -5, 8, 5)\n"},
            {"Mini-games", "Wrap around edges", "One line: leave one side, appear on the other (asteroids).",
                "wrap_in_box(-8, -5, 8, 5)\n"},
            // ---- Juice (tweens) ----
            {"Juice", "Pop in on start", "Scale up from nothing with an overshoot.",
                "function on_start() {\n    set_scale(0)\n    tween_scale(1, 0.4, \"out_back\")\n}\n"},
            {"Juice", "Fade in on start", "Start invisible, fade to full over half a second.",
                "function on_start() {\n    set_color(1, 1, 1, 0)\n    tween_fade(1, 0.5)\n}\n"},
            {"Juice", "Punch on click", "A quick squash-and-settle when clicked.",
                "function on_update(dt) {\n    if (mouse_down(0)) {\n        tween_punch_scale(0.3, 0.3)\n    }\n}\n"},
            // ---- Multiplayer ----
            {"Multiplayer", "Host (H) or Join (J)", "Start a server or connect to localhost.",
                "function on_update(dt) {\n    if (key_down(\"h\")) { net_host(7777) }\n    if (key_down(\"j\")) { net_join(\"127.0.0.1\", 7777) }\n}\n"},
            {"Multiplayer", "Connection status HUD", "Show online / offline on screen.",
                "function on_update(dt) {\n    ui_begin(\"Net\", 20, 20, 200, 70)\n    if (net_connected()) {\n        ui_text(\"Connected\")\n    } else {\n        ui_text(\"Offline\")\n    }\n    ui_end()\n}\n"},
            // ---- Motion (math) ----
            {"Motion", "Move in a circle", "Orbit the origin using sin/cos.",
                "function on_start() {\n    ang = 0\n}\n\nfunction on_update(dt) {\n    ang = ang + dt\n    set_pos(cos(ang) * 3, sin(ang) * 3)\n}\n"},
            {"Motion", "Bob up and down", "One line: hover around the start height.",
                "bob(0.5, 2)\n"},
            {"Motion", "Pulse size (juice)", "One line: gently grow and shrink forever.",
                "pulse(0.2, 3)\n"},
            {"Effects", "Blink (invincible look)", "One line: flash the graphics on/off.",
                "blink(8)\n"},
            {"Motion", "Wander randomly", "One line: roam in random directions.",
                "wander(2)\n"},
            {"Movement", "Face the player", "One line: always look at the object named Player.",
                "face(\"Player\")\n"},
            {"Movement", "Move to a spot", "One line: walk to a point and stop there.",
                "move_to(0, 5, 3)   // go to (0,5) at speed 3\n"},
            {"Spawning", "Spawn a ring (wave)", "Spawn N enemies in a ring around you, once.",
                "function on_start() {\n    spawn_wave(\"examples/node_playground/marker.okayprefab\", 8, 3)\n}\n"},
            {"Abilities", "Auto-fire at the player", "Fire a bullet at the player twice a second.",
                "function on_start() {\n    every(0.5, \"fire\")\n}\n\nfunction fire() {\n    shoot_at(\"Player\", \"examples/node_playground/shot.okayprefab\", 6)\n}\n"},
            {"Motion", "Grow while Up held", "Scale up as long as the Up key is down.",
                "function on_start() {\n    s = 1\n}\n\nfunction on_update(dt) {\n    if (key(\"up\")) {\n        s = s + dt\n        set_scale(s)\n    }\n}\n"},
            // ---- Enemy AI (more) ----
            {"Enemy AI", "Patrol or chase (state)", "Chase when close, otherwise walk right.",
                "function on_update(dt) {\n    if (dist_to(\"Player\") < 5) {\n        follow(\"Player\", 3)\n    } else {\n        walk(1, 0, 2)\n    }\n}\n"},
            {"Enemy AI", "Random chance spawner", "Every second, 50% chance to spawn from above.",
                "function on_start() {\n    t = 0\n}\n\nfunction on_update(dt) {\n    t = t + dt\n    if (t >= 1) {\n        t = 0\n        if (chance(0.5)) {\n            spawn(\"examples/node_playground/marker.okayprefab\", rand(-4, 4), 3)\n        }\n    }\n}\n"},
            // ---- Gameplay (more) ----
            {"Gameplay", "Regenerate health (capped)", "Heal over time up to 100.",
                "function on_start() {\n    hp = 100\n}\n\nfunction on_update(dt) {\n    if (hp < 100) {\n        hp = clamp(hp + 10 * dt, 0, 100)\n    }\n}\n"},
            {"Gameplay", "Win at 10 points", "Load the Win scene once score reaches 10.",
                "function on_update(dt) {\n    if (get(\"score\") >= 10) {\n        load_scene(\"Win\")\n    }\n}\n"},
            {"Gameplay", "Remember spawn, respawn on R", "Snap back to the start position.",
                "function on_start() {\n    sx = pos_x()\n    sy = pos_y()\n}\n\nfunction on_update(dt) {\n    if (key_down(\"r\")) {\n        set_pos(sx, sy)\n    }\n}\n"},
            {"Gameplay", "Count a shared timer", "Add up elapsed time in a shared variable.",
                "function on_update(dt) {\n    set(\"time\", get(\"time\") + dt)\n}\n"},
    };
    static const std::pair<const char*, const char*> kCs[] = {
            {"Setting",           "// setting range=0..10 tip=\"How fast\"\npublic float speed = 5f;\n"},
            {"Start + Update",    "void OnStart()\n{\n}\n\nvoid OnUpdate(float dt)\n{\n}\n"},
            {"After a Wait",      "Okay.Timer.After(1f, () => Okay.Log(\"a second later\"));\n"},
            {"Overlap Handler",   "void OnOverlapBegin(GameObject other)\n{\n    if (Okay.Objects.HasTag(\"Player\", other))\n    {\n    }\n}\n"},
            {"Hit Handler",       "void OnHitBegin(GameObject other)\n{\n    Okay.Log(Okay.Objects.Name(other));\n}\n"},
            {"Move With Keys",    "Okay.Transform.MoveBy(Okay.Input.ActionDirection(\"Move\") * 5f * Okay.Time.Delta());\n"},
            {"List",              "List<int> items = new List<int>();\n"},
            {"Dictionary",        "Dictionary<string, int> scores = new Dictionary<string, int>();\n"},
            {"foreach Loop",      "foreach (var item in items)\n{\n}\n"},
            {"Enum",              "public enum State { Idle, Run, Jump }\n"},
            {"Auto Property",     "public int Lives { get; set; } = 3;\n"},
            {"Repeating Timer",   "Okay.Timer.Every(1f, () => Okay.Log(\"tick\"));\n"},
            {"Send a Message",    "Okay.Events.Send(\"hurt\", 10, Okay.Objects.Find(\"Enemy\"));\n"},
            {"try / catch",       "try\n{\n}\ncatch (Exception e)\n{\n    Okay.Error(e.Message);\n}\n"},
    };
    static const std::vector<Snippet> all = [] {
        std::vector<Snippet> v;
        for (const Snip& s : snips) v.push_back(Snippet{s.group, s.name, s.desc, s.text, "okayscript"});
        for (const auto& c : kCs) v.push_back(Snippet{"C#", c.first, "", c.second, "csharp"});
        return v;
    }();
    return all;
}

const std::vector<std::pair<std::string, std::string>>& CSharpQuickReference() {
    static const char* kRows[][2] = {
            {"public class Player : Script { ... }", "a script (using Okay;), its public fields are settings"},
            {"// setting group=\"Move\" range=0..10 tip=\"..\"", "the line above a setting describes it in the Inspector"},
            {"void OnStart() / OnUpdate(float dt) / OnStep(float dt) / OnRemove()", "hooks the engine calls"},
            {"Okay.Transform.MoveBy(new Vector3(0, 1, 0))", "the engine: Okay.<Area>.<Function>(..., target)"},
            {"Okay.Input.KeyHeld(\"w\"), Okay.Input.ActionPressed(\"Jump\")", "input"},
            {"List<int>, Dictionary<string,int>, int[]", "collections + Add/Remove/Count/..."},
            {"xs.Where(x => x > 2).Select(x => x * 10)", "lambdas + LINQ-style helpers"},
            {"(int)f, $\"hp {hp:F1}\", s.ToUpper(), n.ToString(\"D3\")", "casts, text and number formats"},
            {"class Enemy : Unit { public override void Hit() { base.Hit(); } }", "inheritance, interfaces, structs, generics"},
            {"try { ... } catch (Exception e) { ... } finally { ... }", "exceptions"},
            {"Okay.Timer.After(2f, Explode), Okay.Timer.Every(1f, () => ...)", "waiting and repeating"},
            {"void OnOverlapBegin(GameObject other) { ... }", "trigger zones (OnHitBegin for bodies)"},
            {"Okay.Objects.FromPrefab(\"Bullet.okayprefab\", pos), Okay.Objects.Remove(other)", "objects"},
            {"Okay.Events.Send(\"hurt\", 10, enemy), Okay.Store.Set(\"coins\", 3)", "talking to other scripts, any language"},
            {"Okay.Log(..), Okay.Warn(..), Okay.Error(..)", "the Console"},
    };
    static const std::vector<std::pair<std::string, std::string>> rows = [] {
        std::vector<std::pair<std::string, std::string>> v;
        for (const auto& r : kRows) v.emplace_back(r[0], r[1]);
        return v;
    }();
    return rows;
}

std::string CallTemplate(const std::string& name, const std::string& sig) {
    if (sig.rfind(name + "(", 0) == 0 && !sig.empty() && sig.back() == ')' && sig.find('|') == std::string::npos &&
        sig.find("->") == std::string::npos && sig.find("...") == std::string::npos)
        return sig;
    return name + "(";
}

// ---- new script files -----------------------------------------------------------------------------------------------------
std::string ExtensionFor(const std::string& language) {
    return language == "lua" ? "lua" : language == "javascript" ? "js" : language == "csharp" ? "cs" : "okay";
}

std::string ClassIdentifier(const std::string& stem) {
    std::string id;
    for (char c : stem) id += (std::isalnum((unsigned char)c) || c == '_') ? c : '_';
    if (id.empty()) return "NewScript";
    if (std::isdigit((unsigned char)id[0])) id = "_" + id;
    return id;
}

std::string RenameScriptClass(const std::string& src, const std::string& newName) {
    const std::size_t p = src.find("class ");
    if (p == std::string::npos) return src;
    std::size_t s = p + 6;
    while (s < src.size() && std::isspace((unsigned char)src[s])) ++s;
    std::size_t e = s;
    while (e < src.size() && (std::isalnum((unsigned char)src[e]) || src[e] == '_')) ++e;
    if (e == s) return src;
    return src.substr(0, s) + newName + src.substr(e);
}

std::string StarterScriptNamed(const std::string& language, const std::string& stem) {
    return RenameScriptClass(okay::StarterScriptSource(language), ClassIdentifier(stem));
}

std::string ScriptStem(const std::string& typed) {
    std::string stem;
    for (char c : typed) if (std::isalnum((unsigned char)c) || c == '_') stem += c;
    if (stem.size() > 5 && stem.compare(stem.size() - 4, 4, "okay") == 0) stem.erase(stem.size() - 4);
    if (stem.empty() || std::isdigit((unsigned char)stem[0])) stem = "Script" + stem;
    return stem;
}

std::string DefaultScriptPath(const std::string& projectDir, const std::string& stem, const std::string& language) {
    std::string dir = projectDir;
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    return (dir.empty() ? std::string() : dir + "/") + "Assets/Scripts/" + stem + "." + ExtensionFor(language);
}

// ---- local history --------------------------------------------------------------------------------------------------------
LocalHistory::LocalHistory(std::string projectDir, std::size_t maxPerFile, std::size_t maxBytes)
    : dir_(std::move(projectDir)), maxPerFile_(maxPerFile), maxBytes_(maxBytes) {}

std::string LocalHistory::FolderFor(const std::string& scriptPath) const {
    if (dir_.empty()) return "";
    std::string key = Relative(scriptPath, dir_);
    for (char& c : key) if (!IsIdent(c) && c != '.' && c != '-') c = '_';
    return (fs::path(dir_) / ".okay" / "history" / key).generic_string();
}

static std::string ReadAllText(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

std::vector<HistoryVersion> LocalHistory::Versions(const std::string& scriptPath) const {
    std::vector<HistoryVersion> out;
    const std::string folder = FolderFor(scriptPath);
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) return out;
    for (const auto& de : fs::directory_iterator(folder, ec)) {
        const std::string name = de.path().filename().string();   // <time>_<label>.txt
        const std::size_t us = name.find('_');
        if (us == std::string::npos || de.path().extension() != ".txt") continue;
        HistoryVersion e;
        e.file = de.path().generic_string();
        e.time = std::atoll(name.substr(0, us).c_str());
        e.label = de.path().stem().string().substr(us + 1);
        e.bytes = (std::size_t)de.file_size(ec);
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const HistoryVersion& a, const HistoryVersion& b) { return a.time > b.time; });
    return out;
}
std::string LocalHistory::Load(const HistoryVersion& e) const { return ReadAllText(e.file); }

bool LocalHistory::Record(const std::string& scriptPath, const std::string& text, std::int64_t timeMs, const std::string& label) {
    const std::string folder = FolderFor(scriptPath);
    if (folder.empty()) return false;
    const auto vs = Versions(scriptPath);
    if (!vs.empty() && Load(vs.front()) == text) { last_[scriptPath] = timeMs; return false; }
    std::error_code ec;
    fs::create_directories(folder, ec);
    std::string lab;
    for (char c : label) lab += IsIdent(c) ? c : '-';
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%013lld", (long long)timeMs);
    // Two copies in the same millisecond, whatever their labels: the next free time, so Versions() never has two copies with
    // one time and its newest-first order does not depend on how the folder lists its files.
    std::int64_t t = timeMs;
    for (const auto& v : vs) if (v.time >= t) t = v.time + 1;
    std::snprintf(stamp, sizeof(stamp), "%013lld", (long long)t);
    const std::string path = (fs::path(folder) / (std::string(stamp) + "_" + lab + ".txt")).generic_string();
    {
        std::ofstream f(path, std::ios::binary);
        if (!f) return false;
        f << text;
        if (!f) return false;
    }
    last_[scriptPath] = timeMs;
    Prune(folder);
    return true;
}

bool LocalHistory::MaybeRecord(const std::string& scriptPath, const std::string& text, std::int64_t timeMs, std::int64_t intervalMs) {
    auto it = last_.find(scriptPath);
    if (it == last_.end()) {   // first sight this session: from the newest copy on disk
        const auto vs = Versions(scriptPath);
        last_[scriptPath] = vs.empty() ? 0 : vs.front().time;
        it = last_.find(scriptPath);
    }
    if (timeMs - it->second < intervalMs) return false;
    return Record(scriptPath, text, timeMs, "Auto");
}

void LocalHistory::Prune(const std::string& folder) {
    std::error_code ec;
    // Per script: the newest maxPerFile_.
    std::vector<fs::path> mine;
    for (const auto& de : fs::directory_iterator(folder, ec)) if (de.path().extension() == ".txt") mine.push_back(de.path());
    std::sort(mine.begin(), mine.end());
    while (mine.size() > maxPerFile_) { fs::remove(mine.front(), ec); mine.erase(mine.begin()); }
    // In all: the oldest copies of any script go until the folder fits in maxBytes_.
    const fs::path root = fs::path(dir_) / ".okay" / "history";
    std::vector<std::pair<std::string, fs::path>> all;   // (file name = time first, path)
    std::size_t total = 0;
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        total += (std::size_t)it->file_size(ec);
        all.push_back({it->path().filename().string(), it->path()});
    }
    std::sort(all.begin(), all.end());
    for (const auto& a : all) {
        if (total <= maxBytes_) break;
        const std::size_t sz = (std::size_t)fs::file_size(a.second, ec);
        if (fs::remove(a.second, ec)) total -= std::min(total, sz);
    }
}

std::vector<DiffLine> LineDiff(const std::string& a, const std::string& b) {
    auto linesOf = [](const std::string& s) {
        std::vector<std::string> v;
        std::size_t p = 0;
        while (p <= s.size()) {
            std::size_t e = s.find('\n', p);
            if (e == std::string::npos) { if (p < s.size()) v.push_back(s.substr(p)); break; }
            v.push_back(s.substr(p, e - p)); p = e + 1;
        }
        return v;
    };
    const std::vector<std::string> x = linesOf(a), y = linesOf(b);
    // Same lines at both ends are kept out of the table, so a small change in a big file stays cheap.
    std::size_t pre = 0;
    while (pre < x.size() && pre < y.size() && x[pre] == y[pre]) ++pre;
    std::size_t suf = 0;
    while (suf < x.size() - pre && suf < y.size() - pre && x[x.size() - 1 - suf] == y[y.size() - 1 - suf]) ++suf;
    const std::size_t n = x.size() - pre - suf, m = y.size() - pre - suf;
    std::vector<DiffLine> out;
    for (std::size_t i = 0; i < pre; ++i) out.push_back({' ', x[i]});
    if (n * m > 4000000) {   // too big for the table: everything in the middle as removed then added
        for (std::size_t i = 0; i < n; ++i) out.push_back({'-', x[pre + i]});
        for (std::size_t j = 0; j < m; ++j) out.push_back({'+', y[pre + j]});
    } else {
        std::vector<std::vector<int>> L(n + 1, std::vector<int>(m + 1, 0));
        for (std::size_t i = n; i-- > 0;)
            for (std::size_t j = m; j-- > 0;)
                L[i][j] = x[pre + i] == y[pre + j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
        std::size_t i = 0, j = 0;
        while (i < n || j < m) {
            if (i < n && j < m && x[pre + i] == y[pre + j]) { out.push_back({' ', x[pre + i]}); ++i; ++j; }
            else if (j < m && (i == n || L[i][j + 1] >= L[i + 1][j])) { out.push_back({'+', y[pre + j]}); ++j; }
            else { out.push_back({'-', x[pre + i]}); ++i; }
        }
    }
    for (std::size_t k = x.size() - suf; k < x.size(); ++k) out.push_back({' ', x[k]});
    return out;
}

} // namespace scriptide
