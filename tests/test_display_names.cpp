// The display names table (okay/Scene/DisplayNames.hpp, engine/src/Scene/DisplayNamesTable.cpp) and the Inspector's
// Basic / Advanced split (editor/InspectorModel.hpp):
//  - the table itself is sound (CheckTable: names, groups, short descriptions, no name used by two parts);
//  - every part a person can add has a row: every registered component type, and every Add Part row in the editor's
//    sources (read from the source files, so a new row without a table entry fails here);
//  - every Basic setting is registered, is Simple and has a tooltip; every field word names a real property;
//  - search finds parts by their new names and by their old ones;
//  - scenes and prefabs in examples/ and tests/ save byte for byte the same with and without the words;
//  - the Advanced section starts closed, remembers its state per type and survives the settings file.
// Run with --table to print the audit (docs/editor/component_names.md is checked against it).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scene/DisplayNames.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "InspectorModel.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
namespace dn = okay::displaynames;
namespace fs = std::filesystem;

namespace okay { namespace displaynames { namespace detail { const char* const* TableChunks(std::size_t& count); } } }

static std::string ReadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o; o << f.rdbuf();
    return o.str();
}

static std::size_t WordCount(const std::string& s) {
    std::istringstream in(s); std::string w; std::size_t n = 0;
    while (in >> w) ++n;
    return n;
}

// Every `item(<condition>, "label")` row of the Add Part browser and the type it adds.
struct MenuRow { std::string file, label, type; int line = 0; };
static std::vector<MenuRow> ReadMenuRows() {
    std::vector<MenuRow> rows;
    const fs::path ed = fs::path(OKAY_SOURCE_DIR) / "editor";
    const std::regex itemRe(R"re(\bitem\((.*?),\s*"([^"]+)"\))re");
    const std::regex getRe(R"re(GetComponent<(?:okay::)?(\w+)>\(\))re");
    const std::regex addRe(R"re(AddComponent<(?:okay::)?(\w+)>)re");
    for (const char* name : {"main.cpp", "SplineTools.cpp", "LevelTools.cpp", "WindTools.cpp", "VolumeTools.cpp",
                             "NavigationWindow.cpp", "BehaviorTreeWindow.cpp"}) {
        std::vector<std::string> lines;
        { std::istringstream in(ReadFile(ed / name)); std::string l; while (std::getline(in, l)) lines.push_back(l); }
        for (std::size_t i = 0; i < lines.size(); ++i) {
            std::smatch m;
            if (!std::regex_search(lines[i], m, itemRe)) continue;
            MenuRow r; r.file = name; r.line = (int)i + 1; r.label = m[2];
            const std::string cond = m[1];
            std::smatch t;
            if (cond.rfind("!go->GetComponent<", 0) == 0 && std::regex_search(cond, t, getRe)) r.type = t[1];
            else for (std::size_t k = i; k < lines.size() && k < i + 4 && r.type.empty(); ++k)
                if (std::regex_search(lines[k], t, addRe)) r.type = t[1];
            rows.push_back(r);
        }
    }
    return rows;
}

static void TableIsSound() {
    RUN_SUITE("the table is sound");
    const std::vector<std::string> bad = dn::CheckTable();
    for (const std::string& b : bad) std::printf("  table: %s\n", b.c_str());
    CHECK(bad.empty());
    CHECK(dn::Categories().size() >= 8 && dn::Categories().size() <= 14);
    CHECK(dn::Components().size() >= 250);
    std::size_t n = 0;
    const char* const* chunks = dn::detail::TableChunks(n);
    for (std::size_t i = 0; i < n; ++i) CHECK(std::strlen(chunks[i]) < 16000);   // every compiler takes a string this long
    for (const dn::ComponentWords& w : dn::Components()) {
        CHECK(WordCount(w.description) <= dn::kMaxDescriptionWords);
        CHECK(w.example.rfind("Use it ", 0) == 0 || w.example.rfind("The engine ", 0) == 0);
        // Plain words: the shown name is not the old technical name squashed together ("Rigidbody3D").
        CHECK(w.name.find_first_of("_") == std::string::npos);
    }
    // the owner's examples
    CHECK(dn::ForType("Rigidbody3D") && dn::ForType("Rigidbody3D")->name == "Physics Body");
    CHECK(dn::ForType("AudioSource") && dn::ForType("AudioSource")->name == "Sound Player");
    CHECK(dn::ForType("TriggerZone") && dn::ForType("TriggerZone")->name == "Detection Zone");
    // the owner's editor words (2026-11-29)
    CHECK(dn::Word("Component") == "Part" && dn::Word("Add Component") == "Add Part" && dn::Word("Inspector") == "Object Settings");
    CHECK(dn::Word("Prefab") == "Object Template" && dn::Word("GameObject") == "Object" && dn::Word("Static") == "Fixed Object");
    CHECK(dn::ForType("Transform")->name == "Position, Rotation & Size");
    CHECK(dn::Word("no such word") == "no such word");
}

static void EveryPartHasARow() {
    RUN_SUITE("every part a person can add has a row");
    RegisterBuiltinProperties();
    int types = 0, fields = 0, basics = 0, missingTip = 0;
    for (const auto& info : PropertyRegistry::All()) {
        if (!info->add && !info->objectLevel && info->name != "Transform") continue;   // cannot be added and not shown
        ++types;
        const dn::ComponentWords* w = dn::ForType(info->name);
        if (!w) { std::printf("  no table row for %s\n", info->name.c_str()); CHECK(w != nullptr); continue; }
        CHECK(!w->name.empty() && !w->category.empty() && !w->description.empty() && !w->example.empty());
        for (const dn::FieldWords& f : w->fields) {
            if (!info->Find(f.name)) std::printf("  %s: field words for '%s', which is not registered\n", info->name.c_str(), f.name.c_str());
            CHECK(info->Find(f.name) != nullptr);
        }
        CHECK(w->basic.size() <= 6);
        for (const std::string& b : w->basic) {
            const PropertyDesc* d = info->Find(b);
            if (!d) std::printf("  %s: Basic '%s' is not registered\n", info->name.c_str(), b.c_str());
            CHECK(d != nullptr);
            if (!d) continue;
            ++basics;
            CHECK(d->level == PropertyLevel::Simple || d->IsHidden());
            if (oked::TooltipFor(info->name, *d).empty()) { std::printf("  %s.%s: a Basic setting with no tooltip\n", info->name.c_str(), b.c_str()); CHECK(false); }
        }
        for (const PropertyDesc& d : info->properties) {
            if (d.name == "enabled") continue;
            ++fields;
            CHECK(!oked::PlainFieldLabel(d, false).empty());                 // every field has a label
            CHECK(d.level == PropertyLevel::Simple || d.level == PropertyLevel::Advanced || d.level == PropertyLevel::Hidden);
            if (!d.IsHidden() && oked::TooltipFor(info->name, d).empty()) ++missingTip;
        }
    }
    std::printf("  %d addable types, %d fields (%d Basic); %d Advanced fields still have no tooltip of their own\n",
                types, fields, basics, missingTip);
    CHECK(types >= 150);
    // Every registered type, also the ones that cannot be added by hand (they still show a header when a template or a
    // script adds them): each has a plain name, a group and a description.
    int all = 0, withRow = 0;
    for (const auto& info : PropertyRegistry::All()) {
        ++all;
        const dn::ComponentWords* w = dn::ForType(info->name);
        if (w && !w->name.empty() && !w->category.empty() && !w->description.empty()) ++withRow;
        else std::printf("  registered type %s has no plain name, group or description\n", info->name.c_str());
    }
    std::printf("  %d registered types, %d with a plain name, group and description\n", all, withRow);
    CHECK(withRow == all);

    const std::vector<MenuRow> rows = ReadMenuRows();
    int resolved = 0;
    static const std::set<std::string> kNotParts = {"New Script...", "New C# Script...", "New Visual Script (nodes)"};
    for (const MenuRow& r : rows) {
        if (kNotParts.count(r.label)) continue;
        const dn::ComponentWords* w = dn::ForAnyName(r.label);
        if (!w) { std::printf("  %s:%d Add Part row \"%s\" has no table row\n", r.file.c_str(), r.line, r.label.c_str()); CHECK(false); continue; }
        if (!r.type.empty() && w->type != r.type) {
            std::printf("  %s:%d \"%s\" adds %s but the table says %s\n", r.file.c_str(), r.line, r.label.c_str(), r.type.c_str(), w->type.c_str());
            CHECK(false);
        }
        CHECK(dn::MenuRowCategory(r.label, "Gameplay") == w->category);
        ++resolved;
    }
    std::printf("  %zu Add Part rows read from the editor sources, %d resolved\n", rows.size(), resolved);
    CHECK(resolved >= 230);
    // the Volume rows come from a list, not item("...") lines
    for (const char* v : {"Volume: Checkpoint (respawn point)", "Volume: Kill (respawn / destroy)", "Volume: Reverb (room echo)"}) {
        CHECK(dn::ForAnyName(v) && dn::ForAnyName(v)->type == "Volume");
        CHECK(dn::MenuRowText(v, false) != v && dn::MenuRowText(v, true) == v);
    }
    // a row the table does not know (a script file) keeps its text and goes where its old group went
    CHECK(dn::MenuRowText("Scripts/Door.okay", false) == "Scripts/Door.okay");
    CHECK(dn::MenuRowCategory("Scripts/Door.okay", "Scripts") == "Scripts");
}

// Every literal header the editor draws (CompHeader("Label", comp, ...)) names a part of the table, so a part the
// property registry does not know (Inventory UI, Root Motion, ...) still shows its plain name and description.
static void EveryHeaderHasARow() {
    RUN_SUITE("every part header the editor draws has a row");
    const std::regex hdrRe(R"re(CompHeader\("([^"]+)")re");
    std::istringstream in(ReadFile(fs::path(OKAY_SOURCE_DIR) / "editor" / "main.cpp"));
    std::string l;
    std::set<std::string> labels;
    while (std::getline(in, l))
        for (auto it = std::sregex_iterator(l.begin(), l.end(), hdrRe); it != std::sregex_iterator(); ++it) labels.insert((*it)[1]);
    // Headers that say something particular about this object on purpose; they are shown as written (HeaderTitle) and
    // their part's type has a row of its own (AnimStateMachine, FirstPersonController, ThirdPersonController).
    static const std::set<std::string> kSituation = {"Hit reaction (upper body)", "First-person settings", "Third-person settings"};
    int resolved = 0;
    for (const std::string& lab : labels) {
        if (dn::ForAnyName(lab)) { ++resolved; continue; }
        if (kSituation.count(lab)) { CHECK(dn::HeaderTitle("AnimStateMachine", lab, false) == lab); ++resolved; continue; }
        std::printf("  header \"%s\" has no table row\n", lab.c_str());
        CHECK(false);
    }
    std::printf("  %zu header labels in editor/main.cpp, %d resolved\n", labels.size(), resolved);
    CHECK(labels.size() >= 150);

    // What a header shows (InspectorPanel's PartHeaderTitle).
    CHECK(dn::HeaderTitle("Rigidbody3D", "Rigidbody3D", false) == "Physics Body");
    CHECK(dn::HeaderTitle("Rigidbody3D", "Rigidbody3D", true) == "Rigidbody3D");
    CHECK(dn::HeaderTitle("", "Inventory UI (hotbar + backpack)", false) == "Hotbar and Backpack Screen");   // not registered: by its label
    CHECK(dn::HeaderTitle("ScriptComponent", "Script (Door)", false) == "Script (Door)");          // the script's name stays
    CHECK(dn::HeaderTitle("ScriptComponent", "Script (Door)", true) == "ScriptComponent (Door)");
    CHECK(dn::HeaderTitle("", "Actions: Open gate", false) == "Actions: Open gate");               // a named action list
    CHECK(dn::HeaderTitle("", "Actions (older visual script)", false) == "Action List (older visual script)");
    CHECK(dn::HeaderTitle("AnimStateMachine", "Hit reaction (upper body)", false) == "Hit reaction (upper body)");
    CHECK(dn::HeaderTitle("CylinderCollider3D", "Cylinder Collider 3D", false) == "Collision Cylinder");
    CHECK(dn::HeaderTitle("Light", "", false) == dn::ForType("Light")->name);
}

static void SearchFindsOldAndNewNames() {
    RUN_SUITE("search finds parts by new and old names");
    CHECK(dn::ForAnyName("Rigidbody") && dn::ForAnyName("Rigidbody")->type == "Rigidbody3D");
    CHECK(dn::ForAnyName("physics body") && dn::ForAnyName("physics body")->type == "Rigidbody3D");
    CHECK(dn::ForAnyName("Audio Source")->type == "AudioSource");
    CHECK(dn::ForAnyName("Aim IK (point a bone at a target)")->type == "AimIK");   // the old row text with its note
    CHECK(dn::ForAnyName("Animator (states + transitions)")->type == "AnimStateMachine");
    CHECK(dn::ForAnyName("Clip Player (keyframes)")->type == "Animator");
    CHECK(dn::MenuRowMatches("Rigidbody3D", "rigidbody"));
    CHECK(dn::MenuRowMatches("Rigidbody3D", "physics body"));
    CHECK(dn::MenuRowMatches("Audio Source", "sound player"));
    CHECK(dn::MenuRowMatches("Audio Source", "audio"));
    CHECK(dn::MenuRowMatches("Trigger Zone (event)", "trigger"));
    CHECK(dn::MenuRowMatches("Trigger Zone (event)", "detection zone"));
    CHECK(!dn::MenuRowMatches("Audio Source", "physics"));
    CHECK(dn::MenuRowText("Rigidbody3D", false) == "Physics Body");
    CHECK(dn::MenuRowText("Rigidbody3D", true) == "Rigidbody3D");                 // Show technical names
    CHECK(dn::ShownName("Rigidbody3D", false) == "Physics Body" && dn::ShownName("Rigidbody3D", true) == "Rigidbody3D");
    const std::string tip = dn::HeaderTooltip("Rigidbody3D");
    CHECK(tip.find("Technical name: Rigidbody3D") != std::string::npos && tip.find("Rigidbody") != std::string::npos);
    const dn::ComponentWords* w = dn::ForType("Rigidbody3D");
    CHECK(w && dn::Matches(*w, "rigid") && dn::Matches(*w, "Physics") && !dn::Matches(*w, "camera"));
}

// An object saved without a guid gets a fresh random one each time it is loaded, so two loads of the same file differ
// only there. Every 32-hex-digit id is replaced by its order of first appearance ("guid#3"), references included, so
// the comparison sees everything else byte for byte.
static std::string CanonicalGuids(const std::string& text) {
    static const std::regex hex32("[0-9a-f]{32}");
    std::map<std::string, int> seen;
    std::string out;
    std::size_t last = 0;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), hex32); it != std::sregex_iterator(); ++it) {
        const std::size_t at = (std::size_t)it->position();
        out.append(text, last, at - last);
        auto ins = seen.emplace(it->str(), (int)seen.size());
        out += "guid#" + std::to_string(ins.first->second);
        last = at + 32;
    }
    out.append(text, last, std::string::npos);
    return out;
}

// Load each scene and prefab, save it once with the words and once without; the files must be the same (fresh random
// ids for objects the file had saved without one are compared by position: CanonicalGuids).
static void SavesAreUnchanged() {
    RUN_SUITE("scenes and prefabs save byte for byte the same");
    std::vector<fs::path> files;
    for (const char* dir : {"examples", "tests"}) {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(fs::path(OKAY_SOURCE_DIR) / dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            const std::string ext = it->path().extension().string();
            if (ext == ".okayscene" || ext == ".okayprefab") files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    auto saveAll = [&](bool words) {
        dn::SetApplyEnabled(words);
        PropertyRegistry::Clear();
        RegisterBuiltinProperties();
        std::vector<std::string> out;
        for (const fs::path& p : files) {
            Scene sc("check");
            std::string err;
            if (!SceneSerializer::LoadFromFile(sc, p.string(), &err)) { out.push_back("(did not load: " + err + ")"); continue; }
            out.push_back(SceneSerializer::Serialize(sc));
        }
        return out;
    };
    const std::vector<std::string> without = saveAll(false);
    const std::vector<std::string> with = saveAll(true);
    dn::SetApplyEnabled(true);
    int same = 0, asOriginal = 0, loaded = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (with[i] == without[i] || CanonicalGuids(with[i]) == CanonicalGuids(without[i])) ++same;
        else {   // name the first line that differs, so the cause is in the log
            std::istringstream a(CanonicalGuids(with[i])), b(CanonicalGuids(without[i])); std::string la, lb; int ln = 0;
            while (true) { ++ln; const bool ga = (bool)std::getline(a, la), gb = (bool)std::getline(b, lb); if (!ga && !gb) break; if (!ga || !gb || la != lb) break; }
            std::printf("  differs: %s (line %d: \"%s\" / \"%s\")\n", files[i].string().c_str(), ln, la.substr(0, 80).c_str(), lb.substr(0, 80).c_str());
        }
        if (with[i].rfind("(did not load", 0) != 0) ++loaded;
        if (with[i] == ReadFile(files[i])) ++asOriginal;
    }
    std::printf("  %zu files, %d loaded, %d save the same with and without the words, %d save exactly as the file on disk\n",
                files.size(), loaded, same, asOriginal);
    CHECK(files.size() >= 50);
    CHECK(same == (int)files.size());
}

static void AdvancedSection() {
    RUN_SUITE("Basic settings and the Advanced section");
    RegisterBuiltinProperties();
    auto rb = PropertyRegistry::FindByName("Rigidbody3D");
    CHECK(rb != nullptr);
    if (!rb) return;
    const oked::FieldSplit split = oked::SplitFields(*rb, false);
    std::set<std::string> basic;
    for (const PropertyDesc* d : split.basic) basic.insert(d->name);
    CHECK(basic == std::set<std::string>({"bodyType", "mass", "gravityScale", "bounciness", "friction"}));
    CHECK(split.HasAdvanced());
    for (const PropertyDesc* d : split.advanced) CHECK(!d->IsRuntimeOnly() && d->name != "enabled");   // live values only while playing
    CHECK(oked::SplitsHandWrittenPanel(*rb));
    CHECK(rb->Find("gravityScale")->label == "Gravity Strength");
    CHECK(oked::PlainFieldLabel(*rb->Find("gravityScale"), false) == "Gravity Strength");
    CHECK(oked::PlainFieldLabel(*rb->Find("gravityScale"), true) == "gravityScale");
    CHECK(oked::PlainFieldTooltip("Rigidbody3D", *rb->Find("gravityScale")).find("Technical name: gravityScale") != std::string::npos);
    // a part designed without a split (the player controllers) keeps its own Inspector
    if (auto fp = PropertyRegistry::FindByName("FirstPersonController")) CHECK(!oked::SplitsHandWrittenPanel(*fp));
    // a part with no Basic setting shows everything, with no Advanced section
    if (auto sp = PropertyRegistry::FindByName("SurvivalStats")) { const oked::FieldSplit s2 = oked::SplitFields(*sp, false); CHECK(!s2.HasAdvanced()); }

    // closed until opened, per type, and kept in the settings file
    oked::AdvancedOpenState st;
    CHECK(!st.IsOpen("Rigidbody3D") && !st.IsOpen("Light"));
    st.Set("Rigidbody3D", true);
    CHECK(st.IsOpen("Rigidbody3D") && !st.IsOpen("Light"));
    oked::AdvancedOpenState back;
    std::istringstream in(st.Write()); std::string k; int v;
    while (in >> k >> v) CHECK(back.Apply(k, v));
    CHECK(back.IsOpen("Rigidbody3D") && !back.IsOpen("Light"));
    back.Set("Rigidbody3D", false);
    CHECK(!back.IsOpen("Rigidbody3D") && back.Write().empty());
    CHECK(!back.Apply("showgrid", 1) && !back.Apply("advopen.", 1));
}

// The audit table: every part, its group, its old shown names and how many settings are Basic.
static void PrintTable() {
    RegisterBuiltinProperties();
    std::printf("| Group | Shown name | Technical name | Also called | Settings (Basic) |\n|---|---|---|---|---|\n");
    for (const std::string& c : dn::Categories())
        for (const dn::ComponentWords& w : dn::Components()) {
            if (w.category != c) continue;
            std::string also;
            for (const std::string& a : w.alsoCalled) if (a != w.type) also += (also.empty() ? "" : ", ") + a;
            int n = 0;
            if (auto info = PropertyRegistry::FindByName(w.type))
                for (const PropertyDesc& d : info->properties) if (d.name != "enabled" && !d.IsHidden()) ++n;
            std::printf("| %s | %s | `%s` | %s | %d (%zu) |\n", c.c_str(), w.name.c_str(), w.type.c_str(), also.c_str(), n, w.basic.size());
        }
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--table") == 0) { PrintTable(); return 0; }
    TableIsSound();
    EveryPartHasARow();
    EveryHeaderHasARow();
    SearchFindsOldAndNewNames();
    AdvancedSection();
    SavesAreUnchanged();
    TEST_MAIN_RESULT();
}
