// Unity project import (see okay/Scene/UnityFiles.hpp for what it reads and what it was written from).
//
// Written from: the YAML 1.1 specification (block mappings and sequences by indentation, flow `{}` / `[]`
// collections, plain and quoted scalars) and the observable layout of Unity's text asset files (one document
// per object, `--- !u!<class id> &<file id>`, references `{fileID, guid, type}`, guids in `.meta` files).
// The built-in mesh ids (10202 Cube ...) and the sizes of those shapes are facts about the files, checked by
// the tests. No Unity code or tool was used.

#include "okay/Scene/UnityFiles.hpp"

#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/FileCopy.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Render/LightingPresets.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Render/Mesh.hpp"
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
// Converter
// ---------------------------------------------------------------------------------------------------------------

namespace {

constexpr const char* kBuiltinMeshGuid = "0000000000000000e000000000000000";
constexpr const char* kBuiltinExtraGuid = "0000000000000000f000000000000000";   // default material, etc.
constexpr int kMaxTemplateDepth = 16;

std::string Id(const Node& ref) { return ref["fileID"].Str(); }
bool IsZero(const std::string& id) { return id.empty() || id == "0"; }

// Unity is left-handed (its camera looks down +Z); ours is right-handed (camera down -Z). Mirroring Z keeps
// what is on screen the same: position z negates, and a rotation (x, y, z, w) becomes (-x, -y, z, w).
Vec3 Pos(const Node& v) { return Vec3{(float)v["x"].Num(), (float)v["y"].Num(), -(float)v["z"].Num()}; }
Vec3 Size(const Node& v, float d = 1.0f) {
    return Vec3{(float)v["x"].Num(d), (float)v["y"].Num(d), (float)v["z"].Num(d)};
}
Quat Rot(const Node& v) {
    return Quat((float)-v["x"].Num(), (float)-v["y"].Num(), (float)v["z"].Num(), (float)v["w"].Num(1.0)).Normalized();
}
Color Col(const Node& v) {
    return Color((float)v["r"].Num(1), (float)v["g"].Num(1), (float)v["b"].Num(1), (float)v["a"].Num(1));
}
bool On(const Node& v, bool d = true) { return v.IsNull() ? d : v.Num(d ? 1 : 0) != 0.0; }

// A material property list (m_Colors, m_Floats, m_TexEnvs) is a sequence of one-key mappings.
const Node& Prop(const Node& list, const char* name) {
    for (const Node& item : list.seq)
        if (item.kind == Node::Kind::Map && !item.map.empty() && item.map[0].first == name) return item.map[0].second;
    return list[name];   // older files wrote these lists as plain mappings
}

struct Material {
    bool known = false;
    Color color = Color::White;
    std::string texture, normalMap;
    Color emissive = Color::Black;
    float metallic = 0.0f;
    float roughness = -1.0f;   // -1 = the file does not say
    Vec2 tiling{1.0f, 1.0f};
};

struct Ctx {
    Scene& scene;
    const ProjectIndex* index;
    Report& report;
    std::unordered_map<std::string, Material> materials;
    std::set<std::string> assets;
    std::vector<std::pair<GameObject*, Node>> lights;   // made last, by AddLights
};

void UseAsset(Ctx& c, const std::string& rel) {
    if (!rel.empty() && c.assets.insert(rel).second) c.report.assets.push_back(rel);
}

const Material& LoadMaterial(Ctx& c, const Node& ref) {
    const std::string guid = ref["guid"].Str();
    auto it = c.materials.find(guid);
    if (it != c.materials.end()) return it->second;
    Material& m = c.materials[guid];
    if (guid.empty() || guid == kBuiltinExtraGuid || !c.index) return m;
    const std::string path = c.index->PathOf(guid);
    std::string text;
    std::vector<Document> docs;
    if (path.empty() || !c.index->ReadText(path, text) || !ReadDocuments(text, docs)) {
        c.report.Note("a material that was not found or not readable" + (path.empty() ? "" : ": " + path));
        return m;
    }
    for (const Document& d : docs) {
        if (d.className != "Material") continue;
        const Node& saved = d.body["m_SavedProperties"];
        const Node& colors = saved["m_Colors"];
        const Node& floats = saved["m_Floats"];
        const Node& texs = saved["m_TexEnvs"];
        m.known = true;
        const Node& base = Prop(colors, "_BaseColor");
        m.color = Col(base.IsNull() ? Prop(colors, "_Color") : base);
        auto tex = [&](std::initializer_list<const char*> names) {
            for (const char* n : names) {
                const std::string g = Prop(texs, n)["m_Texture"]["guid"].Str();
                const std::string p = g.empty() ? std::string() : c.index->PathOf(g);
                if (!p.empty()) { UseAsset(c, p); return p; }
            }
            return std::string();
        };
        m.texture = tex({"_BaseMap", "_MainTex", "_BaseColorMap"});
        m.normalMap = tex({"_BumpMap", "_NormalMap"});
        m.metallic = (float)Prop(floats, "_Metallic").Num(0);
        // A material moved to a newer shader keeps the old property too, so the newer name goes first.
        const Node& smooth = Prop(floats, "_Smoothness");
        const Node& gloss = smooth.IsNull() ? Prop(floats, "_Glossiness") : smooth;
        if (!gloss.IsNull()) m.roughness = std::clamp(1.0f - (float)gloss.Num(0.5), 0.0f, 1.0f);
        for (const char* n : {"_BaseMap", "_MainTex", "_BaseColorMap"}) {
            const Node& t = Prop(texs, n);
            if (t["m_Texture"]["guid"].Str().empty()) continue;
            m.tiling = {(float)t["m_Scale"]["x"].Num(1), (float)t["m_Scale"]["y"].Num(1)};
            if (t["m_Offset"]["x"].Num(0) != 0 || t["m_Offset"]["y"].Num(0) != 0)
                c.report.Note("a material's texture offset (the texture starts at the corner)");
            break;
        }
        // Emission counts only when the material turned it on (the _EMISSION keyword).
        const std::string kw = d.body["m_ShaderKeywords"].Str() + " " + [&] {
            std::string s;
            for (const Node& k : d.body["m_ValidKeywords"].seq) s += k.Str() + " ";
            return s;
        }();
        if (kw.find("_EMISSION") != std::string::npos) m.emissive = Col(Prop(colors, "_EmissionColor"));
        break;
    }
    return m;
}

// The built-in shapes by their file id, sized as Unity's are (a 1 unit cube, a 10 x 10 plane, ...).
bool BuiltinMesh(const std::string& fileId, Mesh& out) {
    if (fileId == "10202") out = Mesh::Cube(1.0f);
    else if (fileId == "10206") out = Mesh::Cylinder(0.5f, 2.0f, 24);
    else if (fileId == "10207") out = Mesh::Sphere(0.5f, 12, 24);
    else if (fileId == "10208") out = Mesh::Capsule(0.5f, 2.0f, 16, 8);
    else if (fileId == "10209") out = Mesh::Plane(10.0f);
    else if (fileId == "10210") out = Mesh::Quad(1.0f);
    else return false;
    return true;
}

bool IsModelFile(const std::string& ext) {
    if (ext.empty()) return false;
    const std::string list = " " + ImportableExtensions() + " ";
    return list.find(" " + ext + " ") != std::string::npos;
}

// Unity turns a model file into its own (left-handed) space by mirroring X when it imports it; our model readers keep
// the file's right-handed space. Followed by our Z mirror of Unity's space, the two add up to a half turn about Y:
// (x, y, z) -> (-x, y, -z). A turn keeps the winding, so only positions and normals change.
void MirrorModelMesh(Mesh& m) {
    for (Vec3& v : m.vertices) { v.x = -v.x; v.z = -v.z; }
    for (Vec3& n : m.normals) { n.x = -n.x; n.z = -n.z; }
}

void SetMesh(Ctx& c, GameObject& go, const Node& ref) {
    auto* mr = go.GetOrAddComponent<MeshRenderer>();
    const std::string guid = ref["guid"].Str();
    if (guid == kBuiltinMeshGuid) {
        if (!BuiltinMesh(Id(ref), mr->mesh)) { mr->mesh = Mesh::Cube(1.0f); c.report.Note("a built-in mesh we do not have (shown as a cube)"); }
        return;
    }
    const std::string path = (c.index && !guid.empty()) ? c.index->PathOf(guid) : std::string();
    const std::string ext = str::LowerAscii(fs::path(path).extension().string());
    const std::string full = c.index ? (fs::path(c.index->Root()) / path).string() : path;
    if (!path.empty() && IsModelFile(ext)) {
        // Any other model format our own readers take (FBX, glTF, ...): the file's mesh, merged. The scene keeps the
        // geometry itself (meshgeo), so it loads without the model file. Unity names one part of the file by an id we
        // cannot map to a part, so a file with several meshes comes in whole: that is reported.
        bool ok = false;
        Mesh m = ImportModel(full, &ok);
        if (ok && !m.vertices.empty()) {
            m.name.clear();
            mr->mesh = std::move(m);
            MirrorModelMesh(mr->mesh);
            c.report.Note("meshes taken from a model file (the whole file's mesh is used; check models with several parts)");
            return;
        }
    }
    // Nothing we can read: no mesh is drawn (never a stand-in shape), and the report says which file.
    mr->mesh = Mesh{};
    c.report.Note(path.empty() ? std::string("a mesh whose file was not found (nothing is drawn)")
                               : "a mesh in a file we cannot read: " + path + " (nothing is drawn)");
}

// A component made from `b`, switched off when it was off in Unity (a kind with no switch, such as a body, is on).
template <class T>
T* AddFrom(GameObject& go, const Node& b) {
    T* made = go.AddComponent<T>();
    made->enabled = On(b["m_Enabled"]);
    return made;
}

// Lights go in last. Ours shine along their object's Forward (+Z) but our cameras look along -Z, and Pos and Rot mirror for
// the camera, so a light needs a half turn about Y. An object that is only a light is turned itself; one with a shape,
// children or other parts keeps its rotation and gets the light on a child.
void AddLights(Ctx& c) {
    const Quat half(0.0f, 1.0f, 0.0f, 0.0f);   // 180 degrees about Y
    for (const auto& [owner, b] : c.lights) {
        GameObject* go = owner;
        const auto& parts = go->Components();
        const bool onlyLight = go->transform->ChildCount() == 0 &&
                               std::all_of(parts.begin(), parts.end(), [&](const auto& p) { return p.get() == go->transform; });
        if (!onlyLight) {
            go = c.scene.CreateGameObject(owner->name + " light");
            go->transform->SetParent(owner->transform, false);
            go->transform->localRotation = half;
        } else {
            go->transform->localRotation = (go->transform->localRotation * half).Normalized();
        }
        auto* l = AddFrom<Light>(*go, b);
        switch ((int)b["m_Type"].Num(1)) {   // 0 spot, 1 directional, 2 point, 3 rectangle, 4 disc
            case 0: l->type = Light::Type::Spot; break;
            case 2: l->type = Light::Type::Point; break;
            case 3: case 4: l->type = Light::Type::Area; break;
            default: l->type = Light::Type::Directional; break;
        }
        l->color = Col(b["m_Color"]);
        l->intensity = (float)b["m_Intensity"].Num(1);
        l->range = (float)b["m_Range"].Num(10);
        l->spotAngle = (float)b["m_SpotAngle"].Num(30);
    }
}

void ConvertComponent(Ctx& c, GameObject& go, const Document& d) {
    const Node& b = d.body;
    const std::string& k = d.className;
    if (k == "MeshFilter") {
        SetMesh(c, go, b["m_Mesh"]);
    } else if (k == "MeshRenderer") {
        auto* mr = go.GetOrAddComponent<MeshRenderer>();
        mr->enabled = On(b["m_Enabled"]);
        const int cast = (int)b["m_CastShadows"].Num(1);
        mr->castShadows = cast != 0;
        mr->receiveShadows = On(b["m_ReceiveShadows"]);
        const Node& mats = b["m_Materials"];
        if (!mats.seq.empty()) {
            const Material& m = LoadMaterial(c, mats.seq[0]);
            if (m.known) {
                mr->color = m.color;
                mr->texture = m.texture;
                mr->normalMap = m.normalMap;
                mr->emissive = m.emissive;
                mr->metallic = m.metallic;
                mr->roughness = m.roughness;
                mr->tiling = m.tiling;
            }
            if (mats.seq.size() > 1) c.report.Note("more than one material on a mesh (the first is used)");
        }
    } else if (k == "Camera") {
        auto* cam = AddFrom<Camera>(go, b);
        cam->projection = On(b["orthographic"], false) ? Camera::Projection::Orthographic : Camera::Projection::Perspective;
        cam->orthographicSize = (float)b["orthographic size"].Num(5);
        cam->fieldOfView = (float)b["field of view"].Num(60);
        cam->nearClip = (float)b["near clip plane"].Num(0.3);
        cam->farClip = (float)b["far clip plane"].Num(1000);
        const Node& r = b["m_NormalizedViewPortRect"];
        cam->rectX = (float)r["x"].Num(0);
        cam->rectY = (float)r["y"].Num(0);
        cam->rectW = (float)r["width"].Num(1);
        cam->rectH = (float)r["height"].Num(1);
    } else if (k == "Light") {
        c.lights.emplace_back(&go, b);   // after the scene's own changes to the object's rotation (AddLights)
    } else if (k == "Rigidbody") {
        auto* rb = AddFrom<Rigidbody3D>(go, b);
        rb->mass = (float)b["m_Mass"].Num(1);
        // Unity 6 renamed these two (m_Drag -> m_LinearDamping, m_AngularDrag -> m_AngularDamping).
        rb->drag = (float)b["m_LinearDamping"].Num(b["m_Drag"].Num(0));
        rb->angularDrag = (float)b["m_AngularDamping"].Num(b["m_AngularDrag"].Num(0.05));
        if (!On(b["m_UseGravity"])) rb->gravityScale = 0.0f;
        if (On(b["m_IsKinematic"], false)) rb->bodyType = Rigidbody3D::BodyType::Kinematic;
        rb->continuousCollision = b["m_CollisionDetection"].Num(0) != 0;
        const int f = (int)b["m_Constraints"].Num(0);   // bits: 2 4 8 position x y z, 16 32 64 rotation x y z
        rb->freezeX = (f & 2) != 0;
        rb->freezeY = (f & 4) != 0;
        rb->freezeZ = (f & 8) != 0;
        rb->freezeRotation = (f & 112) == 112;
        if ((f & 112) != 0 && (f & 112) != 112) c.report.Note("a body with only some turning axes locked (all left free)");
    } else if (k == "BoxCollider") {
        auto* bc = AddFrom<BoxCollider3D>(go, b);
        bc->size = Size(b["m_Size"]);
        bc->offset = Pos(b["m_Center"]);
        bc->isTrigger = On(b["m_IsTrigger"], false);
    } else if (k == "SphereCollider") {
        auto* sc = AddFrom<SphereCollider3D>(go, b);
        sc->radius = (float)b["m_Radius"].Num(0.5);
        sc->offset = Pos(b["m_Center"]);
        sc->isTrigger = On(b["m_IsTrigger"], false);
    } else if (k == "CapsuleCollider") {
        auto* cc = AddFrom<CapsuleCollider3D>(go, b);
        cc->radius = (float)b["m_Radius"].Num(0.5);
        cc->height = (float)b["m_Height"].Num(2);
        cc->axis = std::clamp((int)b["m_Direction"].Num(1), 0, 2);
        cc->offset = Pos(b["m_Center"]);
        cc->isTrigger = On(b["m_IsTrigger"], false);
    } else if (k == "CharacterController") {
        // Unity's only moves when a script says so; ours also reads the keyboard, which would make every walker answer the
        // player. So the body it collides with is kept and the report says what to add.
        auto* cc = AddFrom<CapsuleCollider3D>(go, b);
        cc->radius = (float)b["m_Radius"].Num(0.5);
        cc->height = (float)b["m_Height"].Num(2);
        cc->offset = Pos(b["m_Center"]);
        c.report.Note("character controllers (their capsule collider is kept; add a Character Controller to the one the player moves)");
    } else if (k == "MeshCollider") {
        auto* mc = AddFrom<MeshCollider3D>(go, b);
        mc->isTrigger = On(b["m_IsTrigger"], false);
    } else if (k == "AudioSource") {
        auto* a = AddFrom<AudioSource>(go, b);
        const std::string g = b["m_audioClip"]["guid"].Str();
        if (c.index && !g.empty()) { a->clipPath = c.index->PathOf(g); UseAsset(c, a->clipPath); }
        a->volume = (float)b["m_Volume"].Num(1);
        a->pitch = (float)b["m_Pitch"].Num(1);
        a->loop = On(b["Loop"], false);
        a->playOnAwake = On(b["m_PlayOnAwake"]);
        a->minDistance = (float)b["MinDistance"].Num(1);
    } else if (k == "MonoBehaviour") {
        const std::string g = b["m_Script"]["guid"].Str();
        const std::string p = (c.index && !g.empty()) ? c.index->PathOf(g) : std::string();
        c.report.Note("C# script components, which use Unity's script API" +
                      (p.empty() ? std::string() : ": " + fs::path(p).filename().string()));
        return;
    } else {
        c.report.Note(k + " components");
        return;
    }
    ++c.report.components;
}

// What one file made: its objects by file id (GameObjects and their Transforms both point at the object).
struct Made {
    std::unordered_map<std::string, GameObject*> byId;
    std::vector<GameObject*> roots;
};

bool ImportDocs(Ctx& c, const std::vector<Document>& docs, int depth, Made& made);

// A template instance whose source is a model file (Unity places a model in a scene this way): the model comes in
// through our own model readers as a tree of objects. Unity's ids for the parts inside a model are its own, so only the
// changes to the model's top object are applied: Unity writes the instance's position, rotation and size (and its name)
// first, against the top object, so the first target named by those is taken as the top.
void ExpandModelInstance(Ctx& c, const Document& d, const std::string& path, Made& made,
                         std::unordered_map<std::string, Made>& instances) {
    bool ok = false;
    GameObject* root = ImportModelScene(c.scene, (fs::path(c.index->Root()) / path).string(), &ok);
    if (!ok || !root) {
        c.report.Note("a model placed in the scene that our readers could not read: " + path);
        return;
    }
    UseAsset(c, path);
    ++c.report.templates;
    ++c.report.objects;
    // The model's own top transform is turned a half turn about Y to match Unity's import (see MirrorModelMesh), then
    // the instance's own values are written over its position, rotation and size by the changes below.
    Transform& t = *root->transform;
    const Quat half(0.0f, 1.0f, 0.0f, 0.0f);   // 180 degrees about Y
    Vec3 pos{0, 0, 0}, scale{1, 1, 1};
    float rx = 0, ry = 0, rz = 0, rw = 1;   // in Unity's space, as written
    std::string rootTransform, rootObject;
    bool anyOther = false;
    const Node& mod = d.body["m_Modification"];
    for (const Node& m : mod["m_Modifications"].seq) {
        const std::string target = Id(m["target"]);
        const std::string p = m["propertyPath"].Str();
        const float f = (float)m["value"].Num(0);
        const bool trs = p.rfind("m_LocalPosition.", 0) == 0 || p.rfind("m_LocalRotation.", 0) == 0 ||
                         p.rfind("m_LocalScale.", 0) == 0;
        if (trs && rootTransform.empty()) rootTransform = target;
        if (p == "m_Name" && rootObject.empty()) rootObject = target;
        if (trs && target == rootTransform) {
            if (p == "m_LocalPosition.x") pos.x = f;
            else if (p == "m_LocalPosition.y") pos.y = f;
            else if (p == "m_LocalPosition.z") pos.z = -f;
            else if (p == "m_LocalRotation.x") rx = f;
            else if (p == "m_LocalRotation.y") ry = f;
            else if (p == "m_LocalRotation.z") rz = f;
            else if (p == "m_LocalRotation.w") rw = f;
            else if (p == "m_LocalScale.x") scale.x = f;
            else if (p == "m_LocalScale.y") scale.y = f;
            else if (p == "m_LocalScale.z") scale.z = f;
        } else if (p == "m_Name" && target == rootObject) {
            root->name = m["value"].Str();
        } else if (p == "m_IsActive" && target == rootObject) {
            root->active = f != 0.0f;
        } else if (p.rfind("m_LocalEulerAnglesHint", 0) != 0 && p != "m_RootOrder") {
            anyOther = true;
        }
    }
    t.localPosition = pos;
    t.localRotation = (Quat(-rx, -ry, rz, rw).Normalized() * half).Normalized();
    t.localScale = scale;
    if (anyOther) c.report.Note("changes to parts inside a placed model (only its top object's changes are applied)");
    Made inner;
    inner.roots.push_back(root);
    if (!rootTransform.empty()) inner.byId[rootTransform] = root;
    if (!rootObject.empty()) inner.byId[rootObject] = root;
    for (GameObject* g : inner.roots) made.roots.push_back(g);
    instances[d.fileId] = std::move(inner);
}

// Expand one template instance (PrefabInstance): import the template's file, then apply the scene's changes.
void ExpandInstance(Ctx& c, const Document& d, int depth, Made& made,
                    std::unordered_map<std::string, Made>& instances) {
    const Node& mod = d.body["m_Modification"];
    const std::string guid = d.body["m_SourcePrefab"]["guid"].Str();
    const std::string path = c.index ? c.index->PathOf(guid) : std::string();
    std::string text;
    std::vector<Document> docs;
    if (depth >= kMaxTemplateDepth) { c.report.Note("templates nested too deep"); return; }
    const std::string ext = str::LowerAscii(fs::path(path).extension().string());
    if (!path.empty() && ext != ".prefab" && IsModelFile(ext)) {
        ExpandModelInstance(c, d, path, made, instances);
        return;
    }
    if (path.empty() || !c.index->ReadText(path, text) || !ReadDocuments(text, docs)) {
        c.report.Note("a template instance whose template file was not found" + (path.empty() ? "" : ": " + path));
        return;
    }
    Made inner;
    if (!ImportDocs(c, docs, depth + 1, inner)) return;
    ++c.report.templates;
    // The changes the scene made to the template's objects, by property path.
    for (const Node& m : mod["m_Modifications"].seq) {
        auto it = inner.byId.find(Id(m["target"]));
        if (it == inner.byId.end()) continue;
        GameObject& go = *it->second;
        Transform& t = *go.transform;
        const std::string p = m["propertyPath"].Str();
        const Node& v = m["value"];
        const float f = (float)v.Num(0);
        if (p == "m_Name") go.name = v.Str();
        else if (p == "m_IsActive") go.active = f != 0.0f;
        else if (p == "m_LocalPosition.x") t.localPosition.x = f;
        else if (p == "m_LocalPosition.y") t.localPosition.y = f;
        else if (p == "m_LocalPosition.z") t.localPosition.z = -f;
        else if (p == "m_LocalRotation.x") t.localRotation.x = -f;
        else if (p == "m_LocalRotation.y") t.localRotation.y = -f;
        else if (p == "m_LocalRotation.z") t.localRotation.z = f;
        else if (p == "m_LocalRotation.w") t.localRotation.w = f;
        else if (p == "m_LocalScale.x") t.localScale.x = f;
        else if (p == "m_LocalScale.y") t.localScale.y = f;
        else if (p == "m_LocalScale.z") t.localScale.z = f;
        else if (p.rfind("m_LocalEulerAnglesHint", 0) == 0 || p == "m_RootOrder") continue;   // editor-only hints
        else c.report.Note("changes to template properties other than name, on/off and position, rotation, size");
    }
    for (GameObject* g : inner.roots) g->transform->localRotation = g->transform->localRotation.Normalized();
    if (!mod["m_RemovedComponents"].seq.empty() || !mod["m_RemovedGameObjects"].seq.empty())
        c.report.Note("parts removed from a template instance (they are kept)");
    // Parent: the instance hangs under m_TransformParent (resolved by the caller once every object exists).
    for (GameObject* g : inner.roots) made.roots.push_back(g);
    instances[d.fileId] = std::move(inner);
}

// The scene's own fog and light from the sky (the RenderSettings document, which belongs to no object).
void ConvertSceneSettings(Ctx& c, const Node& b) {
    Scene::RenderSettings& rs = c.scene.renderSettings;
    if (On(b["m_Fog"], false)) {
        rs.fog = true;
        rs.fogMatchSky = false;
        rs.fogColor = Col(b["m_FogColor"]);
        const int mode = (int)b["m_FogMode"].Num(3);   // 1 linear, 2 exponential, 3 exponential squared
        rs.fogMode = mode == 1 ? Scene::RenderSettings::FogLinear : Scene::RenderSettings::FogExponential;
        rs.fogStart = (float)b["m_LinearFogStart"].Num(0);
        rs.fogEnd = (float)b["m_LinearFogEnd"].Num(300);
        rs.fogDensity = (float)b["m_FogDensity"].Num(0.01);
        if (mode == 3) c.report.Note("exponential squared fog (plain exponential fog is used: check how thick it looks)");
    }
    if (b.Has("m_AmbientMode")) {   // 0 the sky, 1 three colours, 3 one colour
        if ((int)b["m_AmbientMode"].Num(0) == 0) ApplyDefaultSky(rs);   // drawn from the sun, as Unity's default sky is
        else c.report.Note("ambient light set by colour (our default ambient light is used)");
    }
    if (!IsZero(Id(b["m_SkyboxMaterial"])) && b["m_SkyboxMaterial"]["guid"].Str() != kBuiltinExtraGuid)
        c.report.Note("the sky's material (our default sky is used)");
}

bool ImportDocs(Ctx& c, const std::vector<Document>& docs, int depth, Made& made) {
    std::unordered_map<std::string, const Document*> byId;
    for (const Document& d : docs) byId[d.fileId] = &d;

    // 1. Objects.
    std::vector<GameObject*> created;
    for (const Document& d : docs) {
        if (d.className != "GameObject" || d.stripped) continue;
        GameObject* go = c.scene.CreateGameObject(d.body["m_Name"].Str());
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
    return true;
}

}  // namespace

std::vector<GameObject*> ImportText(const std::string& text, Scene& scene, const ProjectIndex* index, Report* report,
                                    std::string* error) {
    std::vector<Document> docs;
    if (!ReadDocuments(text, docs, error)) return {};
    Report local;
    Ctx c{scene, index, report ? *report : local, {}, {}, {}};
    Made made;
    ImportDocs(c, docs, 0, made);
    AddLights(c);
    return made.roots;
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

void FullPath(const std::string& outDir, std::string& rel) {
    std::error_code ec;
    if (!rel.empty() && fs::path(rel).is_relative()) rel = (fs::absolute(outDir, ec) / rel).lexically_normal().generic_string();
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
    std::error_code ec;
    int written = 0;
    for (const fs::path& s : SceneFiles(unityRoot)) {
        std::string text, why;
        const std::string rel = fs::relative(s, unityRoot, ec).generic_string();
        if (!ReadWhole(s, text)) { rep.Note("a scene that could not be read: " + rel); continue; }
        Scene scene(s.stem().string());
        if (ImportText(text, scene, &index, &rep, &why).empty() && !why.empty()) {
            rep.Note("a scene that is not a text file (set Asset Serialization to Force Text): " + rel);
            continue;
        }
        // The editor keeps full paths in its scenes (a short one only opens when the program starts in the project's folder).
        for (const auto& go : scene.Objects()) {
            if (auto* mr = go->GetComponent<MeshRenderer>()) { FullPath(outDir, mr->texture); FullPath(outDir, mr->normalMap); }
            if (auto* a = go->GetComponent<AudioSource>()) FullPath(outDir, a->clipPath);
        }
        const fs::path out = fs::path(outDir) / SceneTarget(s, unityRoot);
        fs::create_directories(out.parent_path(), ec);
        if (!SceneSerializer::SaveToFile(scene, out.string(), &why)) {
            rep.Note("a scene that could not be saved: " + rel + " (" + why + ")");
            continue;
        }
        ++written;
    }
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
