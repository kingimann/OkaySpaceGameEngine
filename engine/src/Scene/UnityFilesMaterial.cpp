// Unity project import, materials: reads a material file (.mat) for its colour, pictures, shine and how often the
// picture repeats, and converts the MeshRenderer part, which takes its look from its first material.
//
// Written from: the observable layout of Unity's text files (a Material document's `m_SavedProperties` with its
// `m_Colors`, `m_Floats` and `m_TexEnvs` lists and the property names seen in them, `m_ShaderKeywords` and
// `m_ValidKeywords`; a MeshRenderer's `m_Materials`, `m_CastShadows`, `m_ReceiveShadows`). No Unity code or tool
// was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/MeshRenderer.hpp"

#include <algorithm>
#include <initializer_list>

namespace okay::unityfiles::detail {

namespace {

// A report line about a material: said now, and kept with it for the later scenes that use it (see Material::notes).
void NoteMaterial(Ctx& c, Material& m, const std::string& what) {
    m.notes.push_back(what);
    c.report.Note(what);
}

}  // namespace

const Material& LoadMaterial(Ctx& c, const Node& ref) {
    const std::string guid = ref["guid"].Str();
    auto it = c.materials.find(guid);
    if (it != c.materials.end()) {
        Material& read = it->second;
        if (read.saidInScene != c.sceneNumber) {   // read for an earlier scene: this scene's report gets its lines too
            read.saidInScene = c.sceneNumber;
            for (const std::string& line : read.notes) c.report.Note(line);
        }
        return read;
    }
    Material& m = c.materials[guid];
    m.saidInScene = c.sceneNumber;
    if (guid.empty() || guid == kBuiltinExtraGuid || !c.index) return m;
    const std::string path = c.index->PathOf(guid);
    std::string text;
    std::vector<Document> docs;
    if (path.empty() || !c.index->ReadText(path, text) || !ReadDocuments(text, docs)) {
        NoteMaterial(c, m, "a material that was not found or not readable" + (path.empty() ? "" : ": " + path));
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
                NoteMaterial(c, m, "a material's texture offset (the texture starts at the corner)");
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

bool ConvertMeshRenderer(Ctx& c, GameObject& go, const Document& d) {
    const Node& b = d.body;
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
            mr->texture = OutPath(c, m.texture);
            mr->normalMap = OutPath(c, m.normalMap);
            mr->emissive = m.emissive;
            mr->metallic = m.metallic;
            mr->roughness = m.roughness;
            mr->tiling = m.tiling;
        }
        if (mats.seq.size() > 1) c.report.Note("more than one material on a mesh (the first is used)");
    }
    return true;
}

}  // namespace okay::unityfiles::detail
