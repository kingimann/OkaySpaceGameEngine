// Display names: reads the plain-text rows of DisplayNamesTable.cpp once and answers lookups (DisplayNames.hpp).
// Written from scratch for this engine; the row format is described at the top of DisplayNamesTable.cpp.
#include "okay/Scene/DisplayNames.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Core/StringUtil.hpp"
#include <atomic>
#include <cctype>
#include <set>
#include <sstream>
#include <unordered_map>

namespace okay {
namespace displaynames {
namespace detail {
// DisplayNamesTable.cpp
const char* const* TableChunks(std::size_t& count);
}

namespace {

using str::Trim;

// Every piece, empty ones included: the word rows are positional ("shown | tooltip | also"), which
// str::SplitTrimmed (it drops empty pieces) would shift.
std::vector<std::string> Split(const std::string& s, char sep) {   // dup-allow: keeps empty pieces; SplitTrimmed drops them
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) { out.push_back(Trim(cur)); cur.clear(); }
        else cur += c;
    }
    out.push_back(Trim(cur));
    return out;
}

std::vector<std::string> Words(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string w;
    while (in >> w) out.push_back(w);
    return out;
}

struct Data {
    std::vector<std::string> categories;
    std::vector<ComponentWords> rows;
    std::vector<EditorWord> words;
    std::vector<std::string> parseErrors;
    std::vector<std::pair<std::string, std::string>> oldCategories;   // old group -> new group
    std::unordered_map<std::string, std::pair<std::size_t, std::size_t>> rowByLowerOld;   // old row text -> (row, index in rows)
    std::unordered_map<std::string, std::size_t> byType;       // exact type name
    std::unordered_map<std::string, std::size_t> byLowerName;  // any name, lower case
    std::unordered_map<std::string, std::size_t> wordByLowerKey;
};

// "key: value" -> true and the two parts.
bool KeyValue(const std::string& line, std::string& key, std::string& value) {
    const std::size_t c = line.find(':');
    if (c == std::string::npos) return false;
    key = Trim(line.substr(0, c));
    value = Trim(line.substr(c + 1));
    return !key.empty();
}

void ParseChunk(Data& d, const char* text) {
    std::istringstream in(text);
    std::string raw;
    ComponentWords* row = nullptr;
    int lineNo = 0;
    while (std::getline(in, raw)) {
        ++lineNo;
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#') { if (line.empty()) row = nullptr; continue; }
        if (line.compare(0, 12, "oldcategory ") == 0) {
            const std::string rest = line.substr(12);
            const std::size_t eq = rest.find('=');
            if (eq == std::string::npos) d.parseErrors.push_back("oldcategory without '=': " + line);
            else d.oldCategories.emplace_back(Trim(rest.substr(0, eq)), Trim(rest.substr(eq + 1)));
            row = nullptr;
            continue;
        }
        if (row && line.compare(0, 4, "row ") == 0) {   // row <old menu text> => <new menu text>
            const std::string rest = line.substr(4);
            const std::size_t arrow = rest.find("=>");
            if (arrow == std::string::npos) d.parseErrors.push_back(row->type + ": row without '=>': " + line);
            else row->rows.emplace_back(Trim(rest.substr(0, arrow)), Trim(rest.substr(arrow + 2)));
            continue;
        }
        if (line.compare(0, 9, "category ") == 0) { d.categories.push_back(Trim(line.substr(9))); row = nullptr; continue; }
        if (line.compare(0, 5, "word ") == 0) {   // word <key> = <shown> | <tooltip> | also: a, b
            const std::string rest = line.substr(5);
            const std::size_t eq = rest.find('=');
            if (eq == std::string::npos) { d.parseErrors.push_back("word without '=': " + line); continue; }
            EditorWord w;
            w.key = Trim(rest.substr(0, eq));
            const std::vector<std::string> parts = Split(rest.substr(eq + 1), '|');
            w.shown = parts.size() > 0 ? parts[0] : std::string();
            w.tooltip = parts.size() > 1 ? parts[1] : std::string();
            if (parts.size() > 2) {
                std::string k, v;
                if (KeyValue(parts[2], k, v) && k == "also") w.alsoCalled = Split(v, ',');
            }
            d.words.push_back(std::move(w));
            row = nullptr;
            continue;
        }
        if (line.compare(0, 5, "part ") == 0) {   // part <Type> = <Name>
            const std::string rest = line.substr(5);
            const std::size_t eq = rest.find('=');
            if (eq == std::string::npos) { d.parseErrors.push_back("part without '=': " + line); row = nullptr; continue; }
            d.rows.emplace_back();
            row = &d.rows.back();
            row->type = Trim(rest.substr(0, eq));
            row->name = Trim(rest.substr(eq + 1));
            continue;
        }
        if (!row) { d.parseErrors.push_back("line outside a part: " + line); continue; }
        std::string key, value;
        if (!KeyValue(line, key, value)) { d.parseErrors.push_back(row->type + ": no 'key:' in: " + line); continue; }
        if (key == "in") row->category = value;
        else if (key == "about") row->description = value;
        else if (key == "example") row->example = value;
        else if (key == "also") { for (std::string& a : Split(value, '|')) if (!a.empty()) row->alsoCalled.push_back(a); }
        else if (key == "basic") row->basic = Words(value);
        else if (key.compare(0, 6, "field ") == 0) {   // field <name>: <label> | <tooltip>
            FieldWords f;
            f.name = Trim(key.substr(6));
            const std::size_t bar = value.find('|');
            f.label = Trim(value.substr(0, bar));
            if (bar != std::string::npos) f.tooltip = Trim(value.substr(bar + 1));
            row->fields.push_back(std::move(f));
        }
        else d.parseErrors.push_back(row->type + ": unknown key '" + key + "'");
    }
    (void)lineNo;
}

const Data& Get() {
    static const Data data = [] {
        Data d;
        std::size_t n = 0;
        const char* const* chunks = detail::TableChunks(n);
        for (std::size_t i = 0; i < n; ++i) ParseChunk(d, chunks[i]);
        for (std::size_t i = 0; i < d.rows.size(); ++i) {
            const ComponentWords& r = d.rows[i];
            d.byType.emplace(r.type, i);
            d.byLowerName.emplace(str::LowerAscii(r.type), i);
            d.byLowerName.emplace(str::LowerAscii(r.name), i);
            for (const std::string& a : r.alsoCalled) d.byLowerName.emplace(str::LowerAscii(a), i);
            for (std::size_t k = 0; k < r.rows.size(); ++k) d.rowByLowerOld.emplace(str::LowerAscii(r.rows[k].first), std::make_pair(i, k));
        }
        for (std::size_t i = 0; i < d.words.size(); ++i) d.wordByLowerKey.emplace(str::LowerAscii(d.words[i].key), i);
        return d;
    }();
    return data;
}

bool Contains(const std::string& hayLower, const std::string& needleLower) {
    return hayLower.find(needleLower) != std::string::npos;
}

} // namespace

const FieldWords* ComponentWords::Field(const std::string& property) const {
    for (const FieldWords& f : fields) if (f.name == property) return &f;
    return nullptr;
}

bool ComponentWords::IsBasic(const std::string& property) const {
    for (const std::string& b : basic) if (b == property) return true;
    return false;
}

const std::vector<std::string>& Categories() { return Get().categories; }
const std::vector<ComponentWords>& Components() { return Get().rows; }
const std::vector<EditorWord>& EditorWords() { return Get().words; }

const ComponentWords* ForType(const std::string& typeName) {
    const Data& d = Get();
    auto it = d.byType.find(typeName);
    if (it != d.byType.end()) return &d.rows[it->second];
    const std::string lo = str::LowerAscii(typeName);
    for (const ComponentWords& r : d.rows) if (str::LowerAscii(r.type) == lo) return &r;
    return nullptr;
}

const ComponentWords* ForAnyName(const std::string& anyName) {
    const Data& d = Get();
    std::string t = Trim(anyName);
    const std::size_t hash = t.find("##");   // an ImGui id after the label
    if (hash != std::string::npos) t = Trim(t.substr(0, hash));
    auto rit = d.rowByLowerOld.find(str::LowerAscii(t));
    if (rit != d.rowByLowerOld.end()) return &d.rows[rit->second.first];
    auto it = d.byLowerName.find(str::LowerAscii(t));
    if (it != d.byLowerName.end()) return &d.rows[it->second];
    if (!t.empty() && t.back() == ')') {
        const std::size_t open = t.rfind(" (");
        if (open != std::string::npos) {
            it = d.byLowerName.find(str::LowerAscii(Trim(t.substr(0, open))));
            if (it != d.byLowerName.end()) return &d.rows[it->second];
        }
    }
    return nullptr;
}

bool TextMatches(const std::string& text, const std::string& query) {
    const std::string hay = str::LowerAscii(text);
    for (const std::string& w : Words(str::LowerAscii(query))) if (!Contains(hay, w)) return false;
    return true;
}

bool Matches(const ComponentWords& w, const std::string& query) {
    std::string hay = w.name + "\n" + w.type + "\n" + w.category;
    for (const std::string& a : w.alsoCalled) hay += "\n" + a;
    return TextMatches(hay, query);
}

std::string ShownName(const std::string& typeName, bool technical, const std::string& technicalName) {
    const std::string tech = technicalName.empty() ? typeName : technicalName;
    if (technical) return tech;
    const ComponentWords* w = ForType(typeName);
    return w ? w->name : tech;
}

namespace {
// A name exactly as written (any case, an ImGui "##id" left off): no trailing-note fallback.
const ComponentWords* ExactName(const std::string& text) {
    const Data& d = Get();
    std::string t = Trim(text);
    const std::size_t hash = t.find("##");
    if (hash != std::string::npos) t = Trim(t.substr(0, hash));
    auto rit = d.rowByLowerOld.find(str::LowerAscii(t));
    if (rit != d.rowByLowerOld.end()) return &d.rows[rit->second.first];
    auto it = d.byLowerName.find(str::LowerAscii(t));
    return it == d.byLowerName.end() ? nullptr : &d.rows[it->second];
}
}

std::string HeaderTitle(const std::string& typeName, const std::string& label, bool technical) {
    const ComponentWords* w = typeName.empty() ? nullptr : ForType(typeName);
    auto show = [&](const ComponentWords* r) { return technical ? r->type : r->name; };
    if (Trim(label).empty()) return w ? show(w) : typeName;
    if (const ComponentWords* exact = ExactName(label)) return show(w ? w : exact);
    const std::string t = Trim(label);
    if (t.back() == ')') {
        const std::size_t open = t.rfind(" (");
        if (open != std::string::npos)
            if (const ComponentWords* base = ExactName(t.substr(0, open))) return show(w ? w : base) + t.substr(open);
    }
    return label;
}

std::string HeaderTooltip(const std::string& typeName) {
    const ComponentWords* w = ForType(typeName);
    if (!w) return typeName.empty() ? std::string() : "Technical name: " + typeName;
    std::string s = w->description;
    if (!w->example.empty()) s += (s.empty() ? "" : "\n") + w->example;
    s += (s.empty() ? "" : "\n\n") + std::string("Technical name: ") + w->type;
    std::string also;
    for (const std::string& a : w->alsoCalled) {
        if (a == w->type || a == w->name) continue;
        also += (also.empty() ? "" : ", ") + a;
    }
    if (!also.empty()) s += " (also called " + also + ")";
    return s;
}

std::string MenuRowText(const std::string& oldLabel, bool technical) {
    if (technical) return oldLabel;
    const Data& d = Get();
    auto rit = d.rowByLowerOld.find(str::LowerAscii(Trim(oldLabel)));
    if (rit != d.rowByLowerOld.end()) return d.rows[rit->second.first].rows[rit->second.second].second;
    const ComponentWords* w = ForAnyName(oldLabel);
    return w ? w->name : oldLabel;
}

std::string MenuRowCategory(const std::string& oldLabel, const std::string& oldCategory) {
    if (const ComponentWords* w = ForAnyName(oldLabel)) return w->category;
    const Data& d = Get();
    for (const auto& oc : d.oldCategories) if (oc.first == oldCategory) return oc.second;
    return d.categories.empty() ? oldCategory : d.categories.back();
}

bool MenuRowMatches(const std::string& oldLabel, const std::string& query) {
    std::string hay = oldLabel + "\n" + MenuRowText(oldLabel, false);
    if (const ComponentWords* w = ForAnyName(oldLabel)) {
        hay += "\n" + w->name + "\n" + w->type + "\n" + w->category;
        for (const std::string& a : w->alsoCalled) hay += "\n" + a;
    }
    return TextMatches(hay, query);
}

const EditorWord* FindWord(const std::string& key) {
    const Data& d = Get();
    auto it = d.wordByLowerKey.find(str::LowerAscii(key));
    return it == d.wordByLowerKey.end() ? nullptr : &d.words[it->second];
}

std::string Word(const std::string& key) {
    const EditorWord* w = FindWord(key);
    return w && !w->shown.empty() ? w->shown : key;
}

namespace { std::atomic<bool> g_apply{true}; }
void SetApplyEnabled(bool on) { g_apply.store(on); }

void ApplyTo(ComponentTypeInfo& info) {
    if (!g_apply.load()) return;
    const ComponentWords* w = ForType(info.name);
    if (!w) return;
    if (info.description.empty()) info.description = w->description;
    for (PropertyDesc& p : info.properties) {
        if (const FieldWords* f = w->Field(p.name)) {
            if (p.label.empty() && !f->label.empty()) p.label = f->label;
            if (!f->tooltip.empty()) p.tooltip = f->tooltip;   // the table's plain tooltip is the one shown
        }
        if (w->IsBasic(p.name) && p.level != PropertyLevel::Hidden) p.level = PropertyLevel::Simple;
    }
}

std::vector<std::string> CheckTable() {
    const Data& d = Get();
    std::vector<std::string> bad = d.parseErrors;
    std::set<std::string> cats(d.categories.begin(), d.categories.end());
    if (cats.size() != d.categories.size()) bad.push_back("a category is listed twice");
    std::unordered_map<std::string, std::string> owner;   // lower-case name -> type
    std::set<std::string> types;
    std::unordered_map<std::string, std::string> labelInCat;   // category + lower name -> type
    for (const ComponentWords& r : d.rows) {
        const std::string who = r.type.empty() ? std::string("(row with no type)") : r.type;
        if (!types.insert(r.type).second) bad.push_back(who + ": two rows for this type");
        if (r.name.empty()) bad.push_back(who + ": no name");
        if (r.description.empty()) bad.push_back(who + ": no description ('about:')");
        if (r.example.empty()) bad.push_back(who + ": no example");
        if (!cats.count(r.category)) bad.push_back(who + ": category '" + r.category + "' is not in the list");
        if (Words(r.description).size() > kMaxDescriptionWords) bad.push_back(who + ": description longer than " + std::to_string(kMaxDescriptionWords) + " words");
        if (Words(r.example).size() > kMaxExampleWords) bad.push_back(who + ": example longer than " + std::to_string(kMaxExampleWords) + " words");
        const std::string key = r.category + "\n" + str::LowerAscii(r.name);
        auto li = labelInCat.emplace(key, r.type);
        if (!li.second) bad.push_back(who + ": name '" + r.name + "' is also used by " + li.first->second + " in " + r.category);
        std::vector<std::string> names = r.alsoCalled;
        names.push_back(r.name);
        names.push_back(r.type);
        for (const std::string& n : names) {
            auto o = owner.emplace(str::LowerAscii(n), r.type);
            if (!o.second && o.first->second != r.type) bad.push_back("'" + n + "' names both " + o.first->second + " and " + r.type);
        }
        std::set<std::string> fieldNames;
        for (const FieldWords& f : r.fields) {
            if (!fieldNames.insert(f.name).second) bad.push_back(who + "." + f.name + ": listed twice");
            if (f.label.empty() && f.tooltip.empty()) bad.push_back(who + "." + f.name + ": no label and no tooltip");
        }
        for (const auto& rw : r.rows) {
            auto o = owner.emplace(str::LowerAscii(rw.first), r.type);
            if (!o.second && o.first->second != r.type) bad.push_back("row '" + rw.first + "' names both " + o.first->second + " and " + r.type);
            auto li2 = labelInCat.emplace(r.category + "\n" + str::LowerAscii(rw.second), r.type);
            if (!li2.second) bad.push_back(who + ": row text '" + rw.second + "' is also used by " + li2.first->second + " in " + r.category);
        }
        std::set<std::string> basics;
        for (const std::string& b : r.basic) if (!basics.insert(b).second) bad.push_back(who + ": basic '" + b + "' listed twice");
    }
    for (const auto& oc : d.oldCategories)
        if (!cats.count(oc.second)) bad.push_back("oldcategory " + oc.first + " goes to '" + oc.second + "', which is not in the list");
    std::set<std::string> wordKeys;
    for (const EditorWord& w : d.words) {
        if (!wordKeys.insert(str::LowerAscii(w.key)).second) bad.push_back("editor word '" + w.key + "' listed twice");
        if (w.shown.empty()) bad.push_back("editor word '" + w.key + "' shows nothing");
    }
    return bad;
}

} // namespace displaynames
} // namespace okay
