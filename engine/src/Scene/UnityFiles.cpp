// Unity project import (see okay/Scene/UnityFiles.hpp for what it reads and what it was written from).
//
// This file is the core: the reader of Unity's text files, the project index, the report, and the loop that makes
// the objects of a scene or template and hands each of their parts to its converter. The converters are in one
// source file per area (UnityFiles<Area>.cpp: the tables below name them); what they share is declared in
// UnityFilesInternal.hpp, and so is the second reader here, for big files, which builds no tree of values.
//
// Written from: the YAML 1.1 specification (block mappings and sequences by indentation, flow `{}` / `[]`
// collections, plain and quoted scalars) and the observable layout of Unity's text asset files (one document
// per object, `--- !u!<class id> &<file id>`, references `{fileID, guid, type}`, guids in `.meta` files, the
// `m_Component` list of an object, the `m_EditorClassIdentifier` of a script part). No Unity code or tool was used.

#include "okay/Scene/UnityFiles.hpp"

#include "UnityFilesInternal.hpp"

#include "../Render/TextReaderUtil.hpp"   // the text readers' shared line splitter and number reader
#include "okay/Core/FileCopy.hpp"
#include "okay/Core/NumberParse.hpp"
#include "okay/Core/PathSafety.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace okay {
namespace unityfiles {

// ---------------------------------------------------------------------------------------------------------------
// YAML subset reader
// ---------------------------------------------------------------------------------------------------------------

namespace {

const Node& NullNode() {
    static const Node n;
    return n;
}

struct Line {
    int indent = 0;
    std::string text;   // without the indent and without a trailing comment-free carriage return
};

// A scalar as written: quotes removed ('' inside single quotes is one quote; simple escapes inside double).
std::string Unquote(const std::string& raw) {
    std::string s = str::Trim(raw);
    if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
        std::string out;
        for (std::size_t i = 1; i + 1 < s.size(); ++i) {
            out += s[i];
            if (s[i] == '\'' && i + 2 < s.size() && s[i + 1] == '\'') ++i;
        }
        return out;
    }
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        // YAML 1.1 double-quoted escapes (5.7): the common one-letter ones; any other escaped character stands for itself.
        static const char kFrom[] = "0abtnvfre", kTo[] = {'\0', '\a', '\b', '\t', '\n', '\v', '\f', '\r', 27};
        std::string out;
        const std::size_t last = s.size() - 1;
        std::size_t i = 1;
        while (i < last) {
            char ch = s[i++];
            if (ch == '\\' && i < last) {
                ch = s[i++];
                if (const char* at = ch ? std::strchr(kFrom, ch) : nullptr) ch = kTo[at - kFrom];
            }
            out.push_back(ch);
        }
        return out;
    }
    return s;
}

Node Scalar(const std::string& raw) {
    Node n;
    n.kind = Node::Kind::Scalar;
    n.text = Unquote(raw);
    return n;
}

// Flow collections: {a: b, c: [d, e]}.
struct Flow {
    const std::string& s;
    std::size_t i = 0;
    void Skip() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i; }
    std::string Plain(const char* stops) {
        std::size_t b = i;
        bool q1 = false, q2 = false;
        while (i < s.size()) {
            const char c = s[i];
            if (c == '\'' && !q2) q1 = !q1;
            else if (c == '"' && !q1) q2 = !q2;
            else if (!q1 && !q2 && std::strchr(stops, c)) break;
            ++i;
        }
        return s.substr(b, i - b);
    }
    Node Value() {
        Skip();
        if (i < s.size() && s[i] == '{') return Map();
        if (i < s.size() && s[i] == '[') return Seq();
        std::string t = str::Trim(Plain(",}]"));
        if (t.empty()) return Node{};
        return Scalar(t);
    }
    Node Map() {
        Node n;
        n.kind = Node::Kind::Map;
        ++i;   // {
        for (;;) {
            Skip();
            if (i >= s.size()) break;
            if (s[i] == '}') { ++i; break; }
            if (s[i] == ',') { ++i; continue; }
            std::string key = Unquote(Plain(":,}"));
            Node v;
            if (i < s.size() && s[i] == ':') { ++i; v = Value(); }
            n.map.emplace_back(str::Trim(key), std::move(v));
        }
        return n;
    }
    Node Seq() {
        Node n;
        n.kind = Node::Kind::Seq;
        ++i;   // [
        for (;;) {
            Skip();
            if (i >= s.size()) break;
            if (s[i] == ']') { ++i; break; }
            if (s[i] == ',') { ++i; continue; }
            n.seq.push_back(Value());
        }
        return n;
    }
};

Node InlineValue(const std::string& raw) {
    const std::string t = str::Trim(raw);
    if (t.empty()) return Node{};
    if (t[0] == '{' || t[0] == '[') {
        Flow f{t};
        return f.Value();
    }
    return Scalar(t);
}

// Where "key: value" splits: the first ':' outside quotes and brackets that ends the text or has a space after.
std::size_t KeyColon(const std::string& t) {
    bool q1 = false, q2 = false;
    int depth = 0;
    for (std::size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '\'' && !q2) q1 = !q1;
        else if (c == '"' && !q1) q2 = !q2;
        else if (q1 || q2) continue;
        else if (c == '{' || c == '[') ++depth;
        else if (c == '}' || c == ']') --depth;
        else if (c == ':' && depth == 0 && (i + 1 == t.size() || t[i + 1] == ' ')) return i;
    }
    return std::string::npos;
}

bool IsSeqItem(const std::string& t) { return t == "-" || (t.size() >= 2 && t[0] == '-' && t[1] == ' '); }

struct Block {
    std::vector<Line>& lines;
    std::size_t i = 0;

    // A value that is a flow collection may span several lines: join until the brackets close.
    std::string JoinFlow(std::string v) {
        auto open = [](const std::string& s) {
            int d = 0;
            for (char c : s) d += (c == '{' || c == '[') ? 1 : (c == '}' || c == ']') ? -1 : 0;
            return d;
        };
        while (open(v) > 0 && i < lines.size()) v += " " + lines[i++].text;
        return v;
    }
    // A plain scalar may go on over deeper lines (folded with a space).
    std::string JoinPlain(std::string v, int indent) {
        while (i < lines.size() && lines[i].indent > indent && KeyColon(lines[i].text) == std::string::npos &&
               !IsSeqItem(lines[i].text))
            v += " " + lines[i++].text;
        return v;
    }

    Node Parse(int indent) {
        if (i >= lines.size() || lines[i].indent < indent) return Node{};
        return IsSeqItem(lines[i].text) ? ParseSeq(lines[i].indent) : ParseMap(lines[i].indent);
    }

    Node ParseSeq(int indent) {
        Node n;
        n.kind = Node::Kind::Seq;
        while (i < lines.size() && lines[i].indent == indent && IsSeqItem(lines[i].text)) {
            Line& l = lines[i];
            std::string rest = l.text.size() > 1 ? l.text.substr(2) : std::string();
            const std::size_t lead = rest.find_first_not_of(' ');
            rest = lead == std::string::npos ? std::string() : rest.substr(lead);
            if (rest.empty()) {
                ++i;
                n.seq.push_back(Parse(indent + 1));
            } else if (rest[0] != '{' && rest[0] != '[' && KeyColon(rest) != std::string::npos) {
                // "- key: v": a mapping whose first line starts after the dash. Re-read the line as that mapping.
                l.indent = indent + 2 + static_cast<int>(lead == std::string::npos ? 0 : lead);
                l.text = rest;
                n.seq.push_back(ParseMap(l.indent));
            } else {
                ++i;
                n.seq.push_back(InlineValue(JoinPlain(JoinFlow(rest), indent)));
            }
        }
        return n;
    }

    Node ParseMap(int indent) {
        Node n;
        n.kind = Node::Kind::Map;
        while (i < lines.size() && lines[i].indent == indent && !IsSeqItem(lines[i].text)) {
            const std::string t = lines[i].text;
            const std::size_t c = KeyColon(t);
            ++i;
            if (c == std::string::npos) continue;   // not a key line: skip it
            std::string key = Unquote(t.substr(0, c));
            std::string rest = str::Trim(t.substr(c + 1));
            Node v;
            if (!rest.empty()) {
                v = InlineValue(JoinPlain(JoinFlow(rest), indent));
            } else if (i < lines.size() &&
                       (lines[i].indent > indent || (lines[i].indent == indent && IsSeqItem(lines[i].text)))) {
                v = Parse(lines[i].indent);   // a block below (a sequence may sit at the key's own indent)
            }
            n.map.emplace_back(std::move(key), std::move(v));
        }
        return n;
    }
};

std::vector<Line> SplitLines(const std::string& text) {
    std::vector<Line> out;
    std::istringstream in(text);
    std::string raw;
    while (std::getline(in, raw)) {
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        std::size_t b = 0;
        while (b < raw.size() && raw[b] == ' ') ++b;
        if (b >= raw.size() || raw[b] == '#') continue;
        Line l;
        l.indent = static_cast<int>(b);
        l.text = raw.substr(b);
        while (!l.text.empty() && (l.text.back() == ' ' || l.text.back() == '\t')) l.text.pop_back();
        out.push_back(std::move(l));
    }
    return out;
}

}  // namespace

const Node& Node::operator[](const std::string& key) const {
    if (kind == Kind::Map)
        for (const auto& kv : map)
            if (kv.first == key) return kv.second;
    return NullNode();
}

bool Node::Has(const std::string& key) const {
    if (kind != Kind::Map) return false;
    for (const auto& kv : map)
        if (kv.first == key) return true;
    return false;
}

double Node::Num(double fallback) const {
    if (kind != Kind::Scalar || text.empty()) return fallback;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    return (end && *end == '\0') ? v : fallback;
}

Node ParseYaml(const std::string& text) {
    std::vector<Line> lines = SplitLines(text);
    Block b{lines};
    if (lines.empty()) return Node{};
    return b.Parse(lines[0].indent);
}

bool ReadDocuments(const std::string& text, std::vector<Document>& out, std::string* error) {
    out.clear();
    std::istringstream in(text);
    std::string line, body;
    Document cur;
    bool inDoc = false, sawHeader = false;
    auto flush = [&]() {
        if (!inDoc) return;
        Node n = ParseYaml(body);
        if (n.kind == Node::Kind::Map && !n.map.empty()) {
            cur.className = n.map[0].first;
            cur.body = std::move(n.map[0].second);
        }
        out.push_back(std::move(cur));
        cur = Document{};
        body.clear();
    };
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("%YAML", 0) == 0 || line.rfind("%TAG", 0) == 0) { sawHeader = true; continue; }
        if (line.rfind("--- ", 0) == 0 || line == "---") {
            flush();
            inDoc = true;
            sawHeader = true;
            // --- !u!<classId> &<fileId> [stripped]
            std::istringstream h(line.substr(3));
            std::string w;
            while (h >> w) {
                if (w.rfind("!u!", 0) == 0) cur.classId = std::atoi(w.c_str() + 3);
                else if (!w.empty() && w[0] == '&') cur.fileId = w.substr(1);
                else if (w == "stripped") cur.stripped = true;
            }
            continue;
        }
        if (inDoc) body += line + "\n";
    }
    flush();
    if (!sawHeader || out.empty()) {
        if (error) *error = "not a Unity text file (no %YAML header or --- !u! documents; binary files are not read)";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Project index
// ---------------------------------------------------------------------------------------------------------------

namespace {

bool ReadWhole(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

}  // namespace

int ProjectIndex::Scan(const std::string& root) {
    m_root = root;
    int n = 0;
    std::error_code ec;
    const fs::path assets = fs::path(root) / "Assets";
    if (!fs::is_directory(assets, ec)) return 0;
    for (fs::recursive_directory_iterator it(assets, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) break;
        const fs::path& p = it->path();
        if (p.extension() != ".meta" || !it->is_regular_file(ec)) continue;
        std::string text;
        if (!ReadWhole(p, text)) continue;
        // The guid line of a .meta file: "guid: <32 hex>".
        const std::size_t g = text.find("\nguid:");
        if (g == std::string::npos) continue;
        std::size_t b = g + 6;
        while (b < text.size() && text[b] == ' ') ++b;
        std::size_t e = b;
        while (e < text.size() && std::isxdigit(static_cast<unsigned char>(text[e]))) ++e;
        if (e == b) continue;
        fs::path asset = p;
        asset.replace_extension();   // "Foo.png.meta" -> "Foo.png"
        m_paths[text.substr(b, e - b)] = fs::relative(asset, root, ec).generic_string();
        ++n;
    }
    return n;
}

std::string ProjectIndex::PathOf(const std::string& guid) const {
    auto it = m_paths.find(guid);
    return it == m_paths.end() ? std::string() : it->second;
}

bool ProjectIndex::ReadText(const std::string& relPath, std::string& out) const {
    auto it = m_texts.find(relPath);
    if (it != m_texts.end()) { out = it->second; return true; }
    if (m_root.empty() || relPath.empty()) return false;
    return ReadWhole(fs::path(m_root) / relPath, out);
}

// ---------------------------------------------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------------------------------------------

void Report::Note(const std::string& what) {
    for (std::string& n : notes) {
        // "what (xN)": count repeats instead of listing the same line again.
        if (n == what) { n = what + " (x2)"; return; }
        if (n.rfind(what + " (x", 0) == 0) {
            const int c = std::atoi(n.c_str() + what.size() + 3);
            n = what + " (x" + std::to_string(c + 1) + ")";
            return;
        }
    }
    notes.push_back(what);
}

std::string Report::Summary() const {
    std::string s = std::to_string(objects) + " objects, " + std::to_string(components) + " components, " +
                    std::to_string(templates) + " template instances";
    if (notes.empty()) return s + "; everything converted";
    s += "; not converted:";
    for (const std::string& n : notes) s += "\n  - " + n;
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Converter: what the area files share (declared in UnityFilesInternal.hpp)
// ---------------------------------------------------------------------------------------------------------------

namespace detail {

std::string Id(const Node& ref) { return ref["fileID"].Str(); }
bool IsZero(const std::string& id) { return id.empty() || id == "0"; }

// Unity is left-handed (its camera looks down +Z); ours is right-handed (camera down -Z). Mirroring Z keeps
// what is on screen the same: position z negates, and a rotation (x, y, z, w) becomes (-x, -y, z, w).
Vec3 Pos(const Node& v) { return Vec3{(float)v["x"].Num(), (float)v["y"].Num(), -(float)v["z"].Num()}; }
Vec3 Size(const Node& v, float d) {
    return Vec3{(float)v["x"].Num(d), (float)v["y"].Num(d), (float)v["z"].Num(d)};
}
Quat Rot(const Node& v) {
    return Quat((float)-v["x"].Num(), (float)-v["y"].Num(), (float)v["z"].Num(), (float)v["w"].Num(1.0)).Normalized();
}
Color Col(const Node& v) {
    return Color((float)v["r"].Num(1), (float)v["g"].Num(1), (float)v["b"].Num(1), (float)v["a"].Num(1));
}
bool On(const Node& v, bool d) { return v.IsNull() ? d : v.Num(d ? 1 : 0) != 0.0; }

// A material property list (m_Colors, m_Floats, m_TexEnvs) is a sequence of one-key mappings.
const Node& Prop(const Node& list, const char* name) {
    for (const Node& item : list.seq)
        if (item.kind == Node::Kind::Map && !item.map.empty() && item.map[0].first == name) return item.map[0].second;
    return list[name];   // older files wrote these lists as plain mappings
}

void UseAsset(Ctx& c, const std::string& rel) {
    if (!rel.empty() && c.assets.insert(rel).second) c.report.assets.push_back(rel);
}

// The editor keeps full paths in its scenes (a short one only opens when the program starts in the project's folder).
std::string OutPath(const Ctx& c, const std::string& relPath) {
    if (c.outDir.empty() || relPath.empty() || !fs::path(relPath).is_relative()) return relPath;
    std::error_code ec;
    return (fs::absolute(c.outDir, ec) / relPath).lexically_normal().generic_string();
}

// The name of a file the import makes can come from text inside the Unity project's files, so the shared rule for
// names from outside (okay/Core/PathSafety.hpp) decides whether it stays in the folder.
bool WriteUnder(const std::string& outDir, const std::string& relPath, const std::string& bytes) {
    fs::path to;
    if (!pathsafety::StaysInside(fs::path(outDir), relPath, &to)) return false;
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    std::ofstream f(to, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    f.close();
    return !f.fail();
}

const std::vector<Document>* Docs(Ctx& c, const std::string& guid) {
    if (guid.empty() || !c.index) return nullptr;
    auto it = c.files.find(guid);
    if (it == c.files.end()) {
        // Read once. A file that is unknown or not readable is kept as "none", so it is not read again at every use.
        std::shared_ptr<const std::vector<Document>> kept;
        const std::string path = c.index->PathOf(guid);
        std::string text;
        auto docs = std::make_shared<std::vector<Document>>();
        if (!path.empty() && c.index->ReadText(path, text) && ReadDocuments(text, *docs)) kept = std::move(docs);
        it = c.files.emplace(guid, std::move(kept)).first;
    }
    return it->second.get();
}

const Document* FindDoc(Ctx& c, const std::string& guid, const std::string& fileId) {
    if (const std::vector<Document>* docs = Docs(c, guid))
        for (const Document& d : *docs)
            if (d.fileId == fileId) return &d;
    return nullptr;
}

std::string ScriptClass(const Ctx& c, const Node& monoBehaviourBody) {
    // Unity 6: `m_EditorClassIdentifier: <assembly>::<full class name>`.
    const std::string named = monoBehaviourBody["m_EditorClassIdentifier"].Str();
    const std::size_t sep = named.find("::");
    const std::string fromPart = sep == std::string::npos ? named : named.substr(sep + 2);
    if (!fromPart.empty()) return fromPart;
    // Before that: a C# file holds the class it is named after. Any other kind of file (a library) does not say.
    const std::string guid = monoBehaviourBody["m_Script"]["guid"].Str();
    const fs::path file = (c.index && !guid.empty()) ? fs::path(c.index->PathOf(guid)) : fs::path();
    return str::LowerAscii(file.extension().string()) == ".cs" ? file.stem().string() : std::string();
}

namespace {

// The parts on the same object as `part`, in the object's own order: the first one `match` takes (never `part`
// itself, and never a stand-in for a part inside a template, which holds no values).
template <class Match>
const Document* FindSibling(const Ctx& c, const Document& part, Match match) {
    if (!c.file) return nullptr;
    const std::string ownerId = Id(part.body["m_GameObject"]);
    if (IsZero(ownerId)) return nullptr;
    auto takes = [&](const Document& d) { return !d.stripped && d.fileId != part.fileId && match(d); };
    const auto& byId = c.file->byId;
    const auto owner = byId.find(ownerId);
    const Node* list = owner == byId.end() ? nullptr : &owner->second->body["m_Component"];
    if (list && !list->seq.empty()) {
        // The object lists its parts, `- component: {fileID: N}` (older files wrote the part's class id as the key).
        for (const Node& entry : list->seq) {
            if (entry.kind != Node::Kind::Map || entry.map.empty()) continue;
            const auto it = byId.find(Id(entry.map[0].second));
            if (it != byId.end() && takes(*it->second)) return it->second;
        }
        return nullptr;
    }
    // No list: the object is a stand-in for one inside a template, or the file was written by hand. Every part names
    // its object, so the file's documents are searched instead, in file order.
    if (!c.file->docs) return nullptr;
    for (const Document& d : *c.file->docs)
        if (Id(d.body["m_GameObject"]) == ownerId && takes(d)) return &d;
    return nullptr;
}

}  // namespace

const Document* Sibling(const Ctx& c, const Document& part, const char* className) {
    if (!className) return nullptr;
    return FindSibling(c, part, [&](const Document& d) { return d.className == className; });
}

const Document* SiblingScript(const Ctx& c, const Document& part, const std::string& scriptClass) {
    if (scriptClass.empty()) return nullptr;
    return FindSibling(c, part, [&](const Document& d) {
        return d.className == "MonoBehaviour" && ScriptClass(c, d.body) == scriptClass;
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Big files: documents and lines as views into the text (declared in UnityFilesInternal.hpp)
// ---------------------------------------------------------------------------------------------------------------

std::vector<RawDocument> SplitRaw(const std::string& text) {
    std::vector<RawDocument> out;
    okay::detail::txt::Lines lines(text);
    bool wantClass = false;   // the next line with text names the class of the last document
    std::string_view line;
    for (std::size_t at = 0; lines.Next(line); at = lines.pos) {
        if (line.substr(0, 3) == "---" && (line.size() == 3 || line[3] == ' ')) {
            if (!out.empty()) {
                out.back().end = at;
                if (wantClass) out.back().begin = at;
            }
            RawDocument d;
            for (std::size_t i = 3; i < line.size();) {
                while (i < line.size() && line[i] == ' ') ++i;
                std::size_t j = i;
                while (j < line.size() && line[j] != ' ') ++j;
                const std::string_view word = line.substr(i, j - i);
                if (word.substr(0, 3) == "!u!") d.classId = static_cast<int>(RawInt(word.substr(3)));
                else if (!word.empty() && word[0] == '&') d.fileId = word.substr(1);
                else if (word == "stripped") d.stripped = true;
                i = j;
            }
            out.push_back(d);
            wantClass = true;
        } else if (wantClass && !line.empty()) {
            out.back().className = line.substr(0, line.find(':'));
            out.back().begin = lines.pos;
            wantClass = false;
        }
    }
    if (!out.empty()) {
        out.back().end = text.size();
        if (wantClass) out.back().begin = text.size();
    }
    return out;
}

bool RawLines::Next(RawLine& line) {
    while (m_pos < m_end) {
        okay::detail::txt::Lines lines(*m_text);
        lines.pos = m_pos;
        std::string_view t;
        if (!lines.Next(t)) break;
        m_pos = lines.pos;
        std::size_t i = 0;
        while (i < t.size() && t[i] == ' ') ++i;
        if (i == t.size()) continue;   // a blank line
        line.item = t[i] == '-' && (i + 1 == t.size() || t[i + 1] == ' ');
        if (line.item) {
            ++i;
            while (i < t.size() && t[i] == ' ') ++i;
        }
        line.indent = static_cast<int>(i);
        t.remove_prefix(i);
        while (!t.empty() && t.back() == ' ') t.remove_suffix(1);
        line.key = std::string_view();
        line.value = t;
        // A key ends at the first ": ", or at a ':' that ends the line. A value that opens a one-line mapping or list,
        // or a quoted text, has no key however many colons it holds.
        if (!t.empty() && t[0] != '{' && t[0] != '[' && t[0] != '"' && t[0] != '\'') {
            for (std::size_t k = t.find(':'); k != std::string_view::npos; k = t.find(':', k + 1)) {
                if (k + 1 != t.size() && t[k + 1] != ' ') continue;
                line.key = t.substr(0, k);
                t.remove_prefix(k + 1);
                while (!t.empty() && t[0] == ' ') t.remove_prefix(1);
                line.value = t;
                break;
            }
        }
        return true;
    }
    return false;
}

bool RawNumber(std::string_view v, double& out) {
    double d = 0.0;
    if (!okay::detail::txt::ToDouble(v, d)) return false;
    out = d;
    return true;
}

std::int64_t RawInt(std::string_view v, std::int64_t d) {
    std::int64_t n = 0;
    if (v.empty() || v[0] == ' ' || v[0] == '+') return d;   // as written by Unity: no space, no plus sign
    return numparse::ReadLong(v, n) == v.size() ? n : d;
}

std::string_view RawField(std::string_view flow, std::string_view name) {
    if (flow.size() < 2 || flow.front() != '{' || flow.back() != '}' || name.empty()) return std::string_view();
    flow = flow.substr(1, flow.size() - 2);
    // The entries are split at the commas that are not inside a nested {...} or [...].
    std::size_t start = 0;
    int depth = 0;
    for (std::size_t i = 0; i <= flow.size(); ++i) {
        const char ch = i < flow.size() ? flow[i] : ',';
        if (ch == '{' || ch == '[') ++depth;
        else if (ch == '}' || ch == ']') --depth;
        if (ch != ',' || depth > 0) continue;
        std::string_view entry = flow.substr(start, i - start);
        start = i + 1;
        while (!entry.empty() && entry[0] == ' ') entry.remove_prefix(1);
        if (entry.size() <= name.size() || entry.substr(0, name.size()) != name || entry[name.size()] != ':') continue;
        entry.remove_prefix(name.size() + 1);
        while (!entry.empty() && entry[0] == ' ') entry.remove_prefix(1);
        while (!entry.empty() && entry.back() == ' ') entry.remove_suffix(1);
        return entry;
    }
    return std::string_view();
}

std::size_t RawHex(std::string_view hex, std::uint8_t* out, std::size_t room) {
    // The value of every character as a hex digit, 255 for one that is not: read once, then two lookups per byte.
    static const struct Table {
        std::uint8_t value[256];
        Table() {
            for (int ch = 0; ch < 256; ++ch) {
                const int v = str::HexDigitValue(static_cast<char>(ch));
                value[ch] = v < 0 ? std::uint8_t{255} : static_cast<std::uint8_t>(v);
            }
        }
    } table;
    std::size_t made = 0;
    for (std::size_t i = 0; i + 1 < hex.size() && made < room; i += 2) {
        const std::uint8_t hi = table.value[static_cast<unsigned char>(hex[i])];
        const std::uint8_t lo = table.value[static_cast<unsigned char>(hex[i + 1])];
        if (hi == 255 || lo == 255) break;
        out[made++] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return made;
}

// ---------------------------------------------------------------------------------------------------------------
// Converter: the tables, and the loop that makes a file's objects
// ---------------------------------------------------------------------------------------------------------------

namespace {

struct ConverterEntry {
    const char* className;   // the Unity class of the document ("MeshFilter")
    Converter convert;
};
struct ScriptConverterEntry {
    const char* scriptClass;   // what ScriptClass gives for the part
    ScriptConverter convert;
};

// The parts the importer converts, by Unity class name. One group per source file, in the order of the sections of
// UnityFilesInternal.hpp; a group with no line yet waits for its file. Add your line under your own file's comment
// line and keep the blank line that ends the group, so that two areas never change the same lines.
const ConverterEntry kConverters[] = {
    // UnityFilesMesh.cpp
    {"MeshFilter", ConvertMeshFilter},

    // UnityFilesMaterial.cpp
    {"MeshRenderer", ConvertMeshRenderer},

    // UnityFilesTexture.cpp

    // UnityFilesLight.cpp
    {"Light", ConvertLight},

    // UnityFilesEnvironment.cpp
    {"Camera", ConvertCamera},

    // UnityFilesPhysics.cpp
    {"Rigidbody", ConvertRigidbody},
    {"BoxCollider", ConvertBoxCollider},
    {"SphereCollider", ConvertSphereCollider},
    {"CapsuleCollider", ConvertCapsuleCollider},
    {"CharacterController", ConvertCharacterController},
    {"MeshCollider", ConvertMeshCollider},

    // UnityFilesAudio.cpp
    {"AudioSource", ConvertAudioSource},

    // UnityFilesText.cpp

    // UnityFilesSkin.cpp

    // UnityFilesAnim.cpp

    // UnityFilesScripts.cpp

    // UnityFilesTemplates.cpp

    // UnityFilesWorld.cpp

    // UnityFilesProject.cpp

    // UnityFilesReport.cpp

};

// Script parts (MonoBehaviour documents) by script class (see ScriptClass). Empty today. Grouped like kConverters.
const ScriptConverterEntry kScriptConverters[] = {
    // UnityFilesMesh.cpp

    // UnityFilesMaterial.cpp

    // UnityFilesTexture.cpp

    // UnityFilesLight.cpp

    // UnityFilesEnvironment.cpp

    // UnityFilesPhysics.cpp

    // UnityFilesAudio.cpp

    // UnityFilesText.cpp

    // UnityFilesSkin.cpp

    // UnityFilesAnim.cpp

    // UnityFilesScripts.cpp

    // UnityFilesTemplates.cpp

    // UnityFilesWorld.cpp

    // UnityFilesProject.cpp

    // UnityFilesReport.cpp

    {nullptr, nullptr},   // not a line of the table (the lookup skips it): an array must hold something. Leave it last.
};

// The steps of a whole-project import that run before its first scene is converted (see ProjectStep): what the
// scenes need known first. Empty today. Grouped like kConverters; the steps run in the order of the lines.
const ProjectStep kBeforeScenes[] = {
    // UnityFilesMesh.cpp

    // UnityFilesMaterial.cpp

    // UnityFilesTexture.cpp

    // UnityFilesLight.cpp

    // UnityFilesEnvironment.cpp

    // UnityFilesPhysics.cpp

    // UnityFilesAudio.cpp

    // UnityFilesText.cpp

    // UnityFilesSkin.cpp

    // UnityFilesAnim.cpp

    // UnityFilesScripts.cpp

    // UnityFilesTemplates.cpp

    // UnityFilesWorld.cpp

    // UnityFilesProject.cpp

    // UnityFilesReport.cpp

    nullptr,   // not a step (it is skipped): an array must hold something. Leave it last.
};

// The steps that run when every scene is converted and saved, before the files the import listed are copied: what no
// scene places but the game still needs (templates and files that scripts load by name, the project's own settings).
// Empty today. Grouped like kConverters; the steps run in the order of the lines.
const ProjectStep kAfterScenes[] = {
    // UnityFilesMesh.cpp

    // UnityFilesMaterial.cpp

    // UnityFilesTexture.cpp

    // UnityFilesLight.cpp

    // UnityFilesEnvironment.cpp

    // UnityFilesPhysics.cpp

    // UnityFilesAudio.cpp

    // UnityFilesText.cpp

    // UnityFilesSkin.cpp

    // UnityFilesAnim.cpp

    // UnityFilesScripts.cpp

    // UnityFilesTemplates.cpp

    // UnityFilesWorld.cpp

    // UnityFilesProject.cpp

    // UnityFilesReport.cpp

    nullptr,   // not a step (it is skipped): an array must hold something. Leave it last.
};

// Runs one of the two tables above. What a step read from the project is let go after it, as after every scene.
template <std::size_t N>
void RunProjectSteps(Ctx& c, const ProjectStep (&steps)[N]) {
    for (const ProjectStep step : steps) {
        if (!step) continue;
        step(c);
        c.files.clear();
    }
}

// Hands one part to its converter. One that has none leaves a line in the report.
void ConvertComponent(Ctx& c, GameObject& go, const Document& d) {
    const std::string& k = d.className;
    if (k == "MonoBehaviour") {
        const std::string scriptClass = ScriptClass(c, d.body);
        for (const ScriptConverterEntry& e : kScriptConverters)
            if (e.scriptClass && scriptClass == e.scriptClass) {
                if (e.convert(c, go, d, scriptClass)) ++c.report.components;
                return;
            }
        if (ConvertOtherScript(c, go, d, scriptClass)) ++c.report.components;
        return;
    }
    for (const ConverterEntry& e : kConverters)
        if (k == e.className) {
            if (e.convert(c, go, d)) ++c.report.components;
            return;
        }
    if (ConvertOtherPart(c, go, d)) ++c.report.components;
}

// Run the jobs from `first` on, in the order they were added, then take them off the list.
void RunWaitingJobs(std::vector<std::function<void()>>& jobs, std::size_t first) {
    for (std::size_t i = first; i < jobs.size(); ++i) {
        const std::function<void()> job = std::move(jobs[i]);   // taken out first: a job may add jobs (the list may move)
        if (job) job();
    }
    jobs.resize(first);
}

}  // namespace

// Make the objects of one file (a scene or a template) with their parts, and parent them. `made` gets its objects by
// file id and its top-level objects.
bool ImportDocs(Ctx& c, const std::vector<Document>& docs, int depth, Made& made) {
    // This file is the one being converted (c.file) until the function returns, on every path: then the file that
    // placed it is again, and any job of this file that did not run is dropped with it.
    FileScope scope;
    scope.docs = &docs;
    scope.made = &made;
    scope.depth = depth;
    for (const Document& d : docs) scope.byId[d.fileId] = &d;
    struct Current {
        Ctx& c;
        FileScope* outer;
        std::size_t firstJob;   // c.afterFile from here on belongs to this file
        ~Current() {
            c.afterFile.resize(firstJob);
            c.file = outer;
        }
    } current{c, c.file, c.afterFile.size()};
    c.file = &scope;

    // 1. Objects.
    std::vector<GameObject*> created;
    for (const Document& d : docs) {
        if (d.className != "GameObject" || d.stripped) continue;
        GameObject* go = c.scene->CreateGameObject(d.body["m_Name"].Str());
        go->active = On(d.body["m_IsActive"]);
        const std::string tag = d.body["m_TagString"].Str();
        if (!tag.empty() && tag != "Untagged") go->SetTag(tag);
        const int layer = (int)d.body["m_Layer"].Num(0);
        if (layer > 0 && layer < 32) go->SetLayer(layer);
        made.byId[d.fileId] = go;
        created.push_back(go);
        ++c.report.objects;
    }

    // 2. Template instances, and the stand-ins (stripped documents) that point into them.
    std::unordered_map<std::string, Made> instances;
    std::vector<const Document*> instanceDocs;
    for (const Document& d : docs)
        if (d.className == "PrefabInstance") {
            instanceDocs.push_back(&d);
            Made sub;
            ExpandInstance(c, d, depth, sub, instances);
        } else if (d.className == "Prefab" && !d.stripped) {
            c.report.Note("templates saved by Unity before version 2018.3 (open and save the project in a newer Unity first)");
        }
    for (const Document& d : docs) {
        if (!d.stripped) continue;
        auto inst = instances.find(Id(d.body["m_PrefabInstance"]));
        if (inst == instances.end()) continue;
        auto src = inst->second.byId.find(Id(d.body["m_CorrespondingSourceObject"]));
        if (src != inst->second.byId.end()) made.byId[d.fileId] = src->second;
    }

    // 3. Components, on their objects (also on objects inside template instances).
    std::vector<const Document*> transforms;
    for (const Document& d : docs) {
        if (d.stripped || d.className == "GameObject" || d.className == "PrefabInstance") continue;
        if (d.className == "RenderSettings" && depth == 0) { ConvertSceneSettings(c, d.body); continue; }
        const std::string owner = Id(d.body["m_GameObject"]);
        if (IsZero(owner)) continue;   // scene settings (RenderSettings, LightmapSettings, ...) have no object
        auto it = made.byId.find(owner);
        if (it == made.byId.end()) continue;
        GameObject& go = *it->second;
        if (d.className == "Transform" || d.className == "RectTransform") {
            go.transform->localPosition = Pos(d.body["m_LocalPosition"]);
            go.transform->localRotation = Rot(d.body["m_LocalRotation"]);
            go.transform->localScale = Size(d.body["m_LocalScale"]);
            made.byId[d.fileId] = &go;
            transforms.push_back(&d);
            if (d.className == "RectTransform") c.report.Note("UI layout (RectTransform: placed as a plain position)");
        } else {
            ConvertComponent(c, go, d);
        }
    }

    // 4. Parents, children in their saved order.
    std::set<GameObject*> parented;
    auto attach = [&](GameObject* child, GameObject* parent) {
        if (!child || !parent || child == parent || parented.count(child)) return;
        if (child->transform->SetParent(parent->transform, false)) parented.insert(child);
    };
    for (const Document* t : transforms)
        for (const Node& ch : t->body["m_Children"].seq) {
            auto it = made.byId.find(Id(ch));
            if (it != made.byId.end()) attach(it->second, made.byId[t->fileId]);
        }
    for (const Document* t : transforms) {
        const std::string father = Id(t->body["m_Father"]);
        if (IsZero(father)) continue;
        auto f = made.byId.find(father);
        auto self = made.byId.find(t->fileId);
        if (f != made.byId.end() && self != made.byId.end()) attach(self->second, f->second);
    }
    std::vector<GameObject*> instanceRoots;
    for (const Document* d : instanceDocs) {
        auto inst = instances.find(d->fileId);
        if (inst == instances.end()) continue;
        auto parent = made.byId.find(Id(d->body["m_Modification"]["m_TransformParent"]));
        for (GameObject* r : inst->second.roots) {
            if (parent != made.byId.end()) attach(r, parent->second);
            if (!parented.count(r)) instanceRoots.push_back(r);
        }
    }

    // 5. Top-level objects, in file order.
    for (GameObject* g : created)
        if (!parented.count(g)) made.roots.push_back(g);
    for (GameObject* g : instanceRoots) made.roots.push_back(g);

    // 6. What waited for this file's finished objects (c.afterFile, only the jobs added during this call).
    RunWaitingJobs(c.afterFile, current.firstJob);
    return true;
}

namespace {

void RunBeforeScenes(Ctx& c) { RunProjectSteps(c, kBeforeScenes); }
void RunAfterScenes(Ctx& c) { RunProjectSteps(c, kAfterScenes); }

}  // namespace

std::vector<GameObject*> ImportInto(Ctx& c, Scene& scene, const std::string& text, std::string* error) {
    std::vector<Document> docs;
    if (!ReadDocuments(text, docs, error)) return {};
    Scene* const before = c.scene;
    c.scene = &scene;
    ++c.sceneNumber;
    Made made;
    ImportDocs(c, docs, 0, made);
    RunWaitingJobs(c.atEnd, 0);   // lights: template instances have their changes by now
    c.scene = before;             // null again: the caller's scene may be gone before the next one is converted
    return made.roots;
}

}  // namespace detail

std::vector<GameObject*> ImportText(const std::string& text, Scene& scene, const ProjectIndex* index, Report* report,
                                    std::string* error) {
    Report local;
    detail::Ctx c(index, report ? *report : local);   // it writes nowhere: no outDir, no writeFile
    return detail::ImportInto(c, scene, text, error);
}

namespace {

// The project root: the nearest folder upward from `file` that holds an `Assets` folder.
std::string FindRoot(const fs::path& file) {
    std::error_code ec;
    for (fs::path p = fs::absolute(file, ec).parent_path(); !p.empty(); p = p.parent_path()) {
        if (fs::is_directory(p / "Assets", ec) && fs::path(p).filename() != "Assets") return p.string();
        if (p == p.root_path()) break;
    }
    return std::string();
}

}  // namespace

std::vector<GameObject*> ImportFile(const std::string& path, Scene& scene, Report* report, std::string* error) {
    std::string text;
    if (!ReadWhole(path, text)) {
        if (error) *error = "cannot read " + path;
        return {};
    }
    ProjectIndex index;
    const std::string root = FindRoot(path);
    if (!root.empty()) index.Scan(root);
    return ImportText(text, scene, root.empty() ? nullptr : &index, report, error);
}

namespace {

// Every `.unity` file under the project's Assets folder, sorted.
std::vector<fs::path> SceneFiles(const std::string& unityRoot) {
    std::error_code ec;
    std::vector<fs::path> scenes;
    for (fs::recursive_directory_iterator it(fs::path(unityRoot) / "Assets", fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) break;
        if (it->path().extension() == ".unity" && it->is_regular_file(ec)) scenes.push_back(it->path());
    }
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

// Where a scene of the Unity project goes, relative to the project it is imported into.
std::string SceneTarget(const fs::path& scene, const std::string& unityRoot) {
    std::error_code ec;
    return fs::relative(scene, unityRoot, ec).replace_extension(".okayscene").generic_string();
}

}  // namespace

std::vector<std::string> ScenesReplacedBy(const std::string& unityRoot, const std::string& outDir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const fs::path& s : SceneFiles(unityRoot)) {
        const std::string to = SceneTarget(s, unityRoot);
        if (fs::exists(fs::path(outDir) / to, ec)) out.push_back(to);
    }
    return out;
}

int ImportProject(const std::string& unityRoot, const std::string& outDir, Report* report, std::string* error) {
    Report local;
    Report& rep = report ? *report : local;
    ProjectIndex index;
    if (index.Scan(unityRoot) == 0) {
        if (error) *error = unityRoot + " is not a Unity project (no Assets folder with .meta files)";
        return 0;
    }
    // One import for all the scenes: what is read or made for one scene (a material, a file the import makes itself,
    // the list of files to copy) is there for the next. The paths it stores are full paths under outDir (OutPath).
    detail::Ctx c(&index, rep);
    c.outDir = outDir;
    c.writeFile = [&outDir](const std::string& relPath, const std::string& bytes) {
        return detail::WriteUnder(outDir, relPath, bytes);
    };
    std::error_code ec;
    int written = 0;
    detail::RunBeforeScenes(c);
    for (const fs::path& s : SceneFiles(unityRoot)) {
        std::string text, why;
        const std::string rel = fs::relative(s, unityRoot, ec).generic_string();
        if (!ReadWhole(s, text)) { rep.Note("a scene that could not be read: " + rel); continue; }
        Scene scene(s.stem().string());
        const bool nothing = detail::ImportInto(c, scene, text, &why).empty();
        c.files.clear();   // the project files read for this scene: let go, so memory stays bounded
        if (nothing && !why.empty()) {
            rep.Note("a scene that is not a text file (set Asset Serialization to Force Text): " + rel);
            continue;
        }
        const fs::path out = fs::path(outDir) / SceneTarget(s, unityRoot);
        fs::create_directories(out.parent_path(), ec);
        if (!SceneSerializer::SaveToFile(scene, out.string(), &why)) {
            rep.Note("a scene that could not be saved: " + rel + " (" + why + ")");
            continue;
        }
        ++written;
        c.scenesDone.push_back({rel, SceneTarget(s, unityRoot)});
    }
    detail::RunAfterScenes(c);
    for (const std::string& a : rep.assets) {
        const fs::path to = fs::path(outDir) / a;
        fs::create_directories(to.parent_path(), ec);
        CopyFileOver(fs::path(unityRoot) / a, to, ec);   // also replaces an earlier import's copy on Windows
        if (ec) { rep.Note("a file that could not be copied: " + a); ec.clear(); }
    }
    if (written == 0 && error && error->empty()) *error = "no scene was converted";
    return written;
}

}  // namespace unityfiles
}  // namespace okay
