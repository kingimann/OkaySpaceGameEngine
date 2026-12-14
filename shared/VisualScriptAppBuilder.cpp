// Visual Script app (VisualScriptApp.hpp): "Build it for me", OkayBuilder's page (docs/design/okaybuilder.md 7). Four steps in one box
// over the canvas: "What should this object do?" (the rules under the app's headings, saved setups), the questions (one card per pick,
// a question shown only when its condition holds, the widget its kind calls for, problems beside the card that causes them, "also
// adds"), "Look before you build" (the result drawn read-only from a scratch copy, and the change list in plain words), and "In this
// script" (a row per built part with Change answers, Rebuild, Remove, Make it mine and Make the selected blocks mine; Check; Play).
// Every Apply is one undo step, and the parts it adds to the selected object are paired with that step: Undo takes both back and Redo
// gives both again. The logic is the engine's (okay::vs::builder: Session, Analyze, Regenerate, RemoveSection, MakeSectionMine,
// ReleaseBlocks); this file draws it and calls it.
//
// Written for this project from the design note and the OkayUI interface (no outside code, names or look; rule 19a).
#include "VisualScriptAppImpl.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace vsapp {

namespace B = okay::vs::builder;

namespace {
const char* const kStepNames[] = {"What it should do", "Questions", "Look before you build", "In this script"};
/// The page's order of topics: the app's "What do you want to do?" headings, then any other topic.
int TopicRank(const std::string& topic) {
    for (int i = 0; i < vsed::kVsIntentCount; ++i) if (topic == vsed::kVsIntents[i]) return i;
    return vsed::kVsIntentCount;
}
std::vector<const B::Rule*> RulesInPageOrder() {
    std::vector<const B::Rule*> rules = B::PageRules();
    std::stable_sort(rules.begin(), rules.end(), [](const B::Rule* a, const B::Rule* b) { return TopicRank(a->topic) < TopicRank(b->topic); });
    return rules;
}
/// A one-pick session for the section whose answers are being changed (its card: the questions it shows with these answers).
B::Session ChangeSession(const std::string& rule, const std::map<std::string, std::string>& answers) {
    B::Session s;
    const std::string label = s.Add(rule);
    for (const auto& kv : answers) s.Set(label, kv.first, kv.second);
    return s;
}
/// Add `parts` to `go` (OkayBuilder's part table): the components that were added.
std::vector<okay::Component*> AddPartsTo(okay::GameObject& go, const std::vector<std::string>& parts) {
    std::vector<okay::Component*> before, after, added;
    go.CopyComponentPointers(before);
    for (const std::string& part : parts) B::AddPart(go, part);
    go.CopyComponentPointers(after);
    for (okay::Component* c : after) if (std::find(before.begin(), before.end(), c) == before.end()) added.push_back(c);
    return added;
}
std::string SectionRule(const vsed::VsEditGraph& g, const std::string& sid) {
    const B::Records r = B::ReadRecords(g);
    const B::SectionRecord* s = r.Section(sid);
    return s ? s->rule : std::string();
}
}  // namespace

// ---- the object, undo with its parts ---------------------------------------------------------------------------------------------

std::set<std::string> VisualScriptApp::Impl::objectParts() const {
    if (okay::editor::EditorState* e = ed()) if (okay::GameObject* go = e->selected()) return B::PartsOn(*go);
    return {};
}

void VisualScriptApp::Impl::undo() {
    vsed::VsEditState& s = st();
    const std::size_t depth = s.undo.size();
    if (!vsed::VsUndo(s)) return;
    for (PartStep& p : partSteps) {
        if (p.tab != s.tabId || p.depth != depth || p.undone) continue;
        if (okay::GameObject* go = okay::GameObject::FromInstanceId(p.object)) {
            std::vector<okay::Component*> now;
            go->CopyComponentPointers(now);
            for (auto it = p.added.rbegin(); it != p.added.rend(); ++it)
                if (std::find(now.begin(), now.end(), *it) != now.end()) go->RemoveComponent(*it);
            if (okay::editor::EditorState* e = ed()) e->dirty = true;
        }
        p.added.clear();
        p.undone = true;
    }
}

void VisualScriptApp::Impl::redo() {
    vsed::VsEditState& s = st();
    if (!vsed::VsRedo(s)) return;
    const std::size_t depth = s.undo.size();
    for (PartStep& p : partSteps) {
        if (p.tab != s.tabId || p.depth != depth || !p.undone) continue;
        if (okay::GameObject* go = okay::GameObject::FromInstanceId(p.object)) {
            p.added = AddPartsTo(*go, p.parts);
            if (okay::editor::EditorState* e = ed()) e->dirty = true;
        }
        p.undone = false;
    }
}

// One change from the page: one named undo step. True when `change` succeeded (a change that changed nothing makes no step).
bool VisualScriptApp::Impl::builderChange(const std::string& name, const std::function<bool(vsed::VsEditGraph&)>& change) {
    vsed::VsEditState& s = st();
    vsed::VsUndoBegin(s, name);
    bool ok = change(s.g);
    // the editor turns names into references when it shows a graph; done inside the step, so it is not an undo step of its own
    if (ok) if (okay::editor::EditorState* e = ed()) vsed::VsUpgradeGraph(s.g, e->scene());
    const bool stepped = vsed::VsUndoCommit(s);
    if (ok && stepped) {
        s.g.dirty = true;
        // a new step drops the redo list: part steps that were undone cannot come back
        partSteps.erase(std::remove_if(partSteps.begin(), partSteps.end(), [&](const PartStep& p) { return p.tab == s.tabId && p.undone; }),
                        partSteps.end());
    }
    return ok;
}

// The parts the step just made needs (7.4): with the editor and a selected object, the ones it lacks are added and recorded on that
// step, so its Undo removes exactly those components and its Redo adds them again.
void VisualScriptApp::Impl::pairParts(const std::vector<std::string>& parts) {
    okay::editor::EditorState* e = ed();
    okay::GameObject* go = e ? e->selected() : nullptr;
    vsed::VsEditState& s = st();
    if (!go || parts.empty() || s.undo.empty()) return;
    PartStep p;
    p.tab = s.tabId;
    p.depth = s.undo.size();
    p.object = go->InstanceId();
    const std::set<std::string> has = B::PartsOn(*go);
    for (const std::string& part : parts) if (!has.count(part)) p.parts.push_back(part);
    p.added = AddPartsTo(*go, p.parts);
    if (!p.parts.empty()) { partSteps.push_back(p); e->dirty = true; }
}

// ---- the page's actions ------------------------------------------------------------------------------------------------------------

void VisualScriptApp::Impl::openBuilder(int step) {
    builderBox = true;
    builderStep = std::clamp(step, 0, 3);
    builderMsg.clear();
    builderMsgLevel = 0;
    previewFor.clear();
}

void VisualScriptApp::Impl::refreshPreview() {
    vsed::VsEditState& s = st();
    const std::set<std::string> parts = objectParts();
    std::string key = builderSection.empty() ? builder.Text() : builderSection;
    for (const auto& kv : changeAnswers) key += "\n" + kv.first + "=" + kv.second;
    key += "\n#parts";
    for (const std::string& p : parts) key += " " + p;
    key += "\n" + s.g.toText();
    if (key == previewFor) return;
    previewFor = key;
    if (builderSection.empty()) {
        preview = builder.Preview(s.g, parts);
        regenPreview = B::RegenResult{};
    } else {
        vsed::VsEditGraph scratch;
        scratch.fromText(s.g.toText());
        scratch.path = s.g.path;
        regenPreview = B::Regenerate(scratch, builderSection, changeAnswers, {}, false, parts);
        preview = B::SessionPreview{};
    }
}

bool VisualScriptApp::Impl::builderApply() {
    vsed::VsEditState& s = st();
    const std::set<std::string> parts = objectParts();
    builderRows.clear();
    if (!builderSection.empty()) {
        B::RegenResult r;
        const std::string sid = builderSection;
        const bool ok = builderChange("Change answers", [&](vsed::VsEditGraph& g) { r = B::Regenerate(g, sid, changeAnswers, {}, true, parts); return r.ok; });
        if (!ok) { builderMsg = r.problems.empty() ? "Nothing was changed." : r.problems.front().message; builderMsgLevel = 2; return false; }
        pairParts(r.parts);
        for (const B::Change& c : r.rows) if (!c.words.empty()) builderRows.push_back(c.words);
        builderMsg = "Changed: " + std::to_string(r.made.size()) + " made, " + std::to_string(r.removed.size()) + " removed" +
                     (r.editedUnits ? ", " + std::to_string(r.editedUnits) + " of your changes kept" : std::string()) + ". Undo takes it back.";
        builderMsgLevel = 0;
        builderSection.clear();
        changeAnswers.clear();
        builderStep = 3;
        note(builderMsg);
        return true;
    }
    B::BuildResult r;
    const bool ok = builderChange("Build it for me", [&](vsed::VsEditGraph& g) { r = builder.Apply(g, parts); return r.ok; });
    if (!ok) { builderMsg = r.problems.empty() ? "Nothing was made." : r.problems.front().message; builderMsgLevel = 2; return false; }
    pairParts(r.parts);
    std::set<int> made;
    for (const B::BuiltSection& b : r.sections) for (int id : b.blocks) made.insert(id);
    s.sel = made;
    s.selected = made.empty() ? -1 : *made.begin();
    s.frameSel = !made.empty();
    int blocks = 0;
    for (const B::BuiltSection& b : r.sections) blocks += (int)b.blocks.size();
    builderMsg = "Made " + std::to_string(r.sections.size()) + (r.sections.size() == 1 ? " part" : " parts") + " with " + std::to_string(blocks) +
                 " blocks. You can change any of them. Undo takes it back.";
    builderMsgLevel = 0;
    builder.uses.clear();
    builderStep = 3;
    note(builderMsg);
    return true;
}

bool VisualScriptApp::Impl::builderSectionAction(const std::string& sid, const std::string& action) {
    vsed::VsEditState& s = st();
    builderRows.clear();
    const std::set<std::string> parts = objectParts();
    auto fail = [&](const std::string& why) { builderMsg = why; builderMsgLevel = 2; return false; };
    if (action == "change") {
        const B::Analysis a = B::Analyze(s.g);
        for (const B::SectionState& ss : a.sections)
            if (ss.id == sid) {
                builderSection = sid;
                changeAnswers = ss.answers;
                builderStep = 1;
                builderMsg.clear();
                return true;
            }
        return fail("There is no part " + sid + " in this script.");
    }
    if (action == "rebuild") {
        B::RegenResult r;
        if (!builderChange("Rebuild", [&](vsed::VsEditGraph& g) { r = B::Regenerate(g, sid, {}, {}, true, parts); return r.ok; }))
            return fail(r.problems.empty() ? "Nothing was changed." : r.problems.front().message);
        pairParts(r.parts);
        for (const B::Change& c : r.rows) if (!c.words.empty()) builderRows.push_back(c.words);
        builderMsg = "Rebuilt " + sid + (r.editedUnits ? ": " + std::to_string(r.editedUnits) + " of your changes kept." : std::string(": nothing of yours to keep."));
    } else if (action == "remove") {
        B::RegenResult r;
        if (!builderChange("Remove", [&](vsed::VsEditGraph& g) { r = B::RemoveSection(g, sid, true); return r.ok; }))
            return fail(r.problems.empty() ? "Nothing was removed." : r.problems.front().message);
        for (const B::Change& c : r.rows) if (!c.words.empty()) builderRows.push_back(c.words);
        builderMsg = "Removed " + sid + ": " + std::to_string(r.removed.size()) + " blocks" +
                     (r.released.empty() ? std::string() : "; " + std::to_string(r.released.size()) + " you changed stay, as yours") + ".";
    } else if (action == "mine") {
        if (!builderChange("Make it mine", [&](vsed::VsEditGraph& g) { return B::MakeSectionMine(g, sid); }))
            return fail("This part cannot be made yours while other parts use it (it gives them something they share).");
        builderMsg = "The blocks of " + sid + " are yours now: they stay as they are, and this page will not change them.";
    } else if (action == "release") {
        const B::Records rec = B::ReadRecords(s.g);
        std::set<int> ids;
        for (const B::NodeRecord& n : rec.nodes) if (n.section == sid && n.state == "live" && s.sel.count(n.id)) ids.insert(n.id);
        if (ids.empty()) return fail("Select blocks of this part on the canvas first.");
        int released = 0;
        builderChange("Make blocks mine", [&](vsed::VsEditGraph& g) { released = B::ReleaseBlocks(g, ids); return released > 0; });
        builderMsg = std::to_string(released) + (released == 1 ? " block is" : " blocks are") + " yours now; a rebuild leaves them as they are.";
    } else {
        return fail("Unknown action '" + action + "'.");
    }
    builderMsgLevel = 0;
    note(builderMsg);
    return true;
}

bool VisualScriptApp::Impl::builderPlay() {
    if (!cfg.startPlay || !ed()) {
        builderMsg = "Playing needs the editor: open this script there, put it on an object and press Play.";
        builderMsgLevel = 1;
        return false;
    }
    if (!attachSelected()) { builderMsg = "Select the object that should run this script, then press Play."; builderMsgLevel = 1; return false; }
    cfg.startPlay();
    builderMsg = "Playing.";
    builderMsgLevel = 0;
    return true;
}

// ---- drawing --------------------------------------------------------------------------------------------------------------------

// The graph `text` drawn small and read-only in (x, y, w, h): frames, blocks (the `lit` ones, the new ones, outlined) and wires. The
// preview's picture: nothing here can be clicked.
void VisualScriptApp::Impl::drawGraphSketch(const std::string& text, const std::set<int>& lit, float x, float y, float w, float h) {
    const auto& dl = UI::GetWindowDrawList();
    dl->AddRectFilled(UI::Vec2(x, y), UI::Vec2(x + w, y + h), kCanvas, px(6.0f));
    dl->AddRect(UI::Vec2(x, y), UI::Vec2(x + w, y + h), kLine, px(6.0f), 1.0f);
    vsed::VsEditGraph g;
    g.fromText(text);
    if (g.nodes.empty()) {
        dl->AddText(UI::Vec2(x + px(12.0f), y + px(10.0f)), kDim, "No blocks: only a saved value.");
        return;
    }
    struct Box { float x0, y0, x1, y1; };
    std::map<int, Box> boxes;
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (const auto& n : g.nodes) {
        const std::pair<float, float> sz = B::EstimatedBlockSize(g, n.id);
        boxes[n.id] = {n.x, n.y, n.x + sz.first, n.y + sz.second};
        minX = std::min(minX, n.x); minY = std::min(minY, n.y);
        maxX = std::max(maxX, n.x + sz.first); maxY = std::max(maxY, n.y + sz.second);
    }
    for (const auto& c : g.comments) {
        minX = std::min(minX, c.x); minY = std::min(minY, c.y);
        maxX = std::max(maxX, c.x + c.w); maxY = std::max(maxY, c.y + c.h);
    }
    const float pad = px(10.0f);
    const float sc = std::min({(w - 2.0f * pad) / std::max(1.0f, maxX - minX), (h - 2.0f * pad) / std::max(1.0f, maxY - minY), 0.9f * uiScale});
    const float ox = x + pad + ((w - 2.0f * pad) - (maxX - minX) * sc) * 0.5f, oy = y + pad;
    auto at = [&](float wx, float wy) { return UI::Vec2(ox + (wx - minX) * sc, oy + (wy - minY) * sc); };
    dl->PushClipRect(UI::Vec2(x, y), UI::Vec2(x + w, y + h));
    // the words at least 8 px (cut to their box), so even a large result says what its blocks are
    const float fs = std::max(px(8.0f), UI::GetFontSize() * std::clamp(sc * 1.1f, 0.0f, 1.0f));
    for (const auto& c : g.comments) {
        const UI::Vec2 a = at(c.x, c.y), b = at(c.x + c.w, c.y + c.h);
        dl->AddRectFilled(a, b, FrameTint(c.color, false), px(4.0f));
        dl->AddRect(a, b, FrameTint(c.color, true), px(4.0f), 1.0f);
        dl->AddText(UI::GetFont(), fs, UI::Vec2(a.x + px(4.0f), a.y + px(2.0f)), kText, FitAt(c.text, b.x - a.x - px(8.0f), fs).c_str());
    }
    for (const auto& l : g.execLinks) {
        auto f = boxes.find(l.from), t = boxes.find(l.to);
        if (f == boxes.end() || t == boxes.end()) continue;
        const UI::Vec2 a = at(f->second.x1, f->second.y0 + 12.0f), b = at(t->second.x0, t->second.y0 + 12.0f);
        const float bend = std::max(px(12.0f), std::abs(b.x - a.x) * 0.4f);
        dl->AddBezierCubic(a, UI::Vec2(a.x + bend, a.y), UI::Vec2(b.x - bend, b.y), b, Rgb(220, 224, 232, 200), std::max(1.0f, 2.0f * sc));
    }
    for (const auto& l : g.dataLinks) {
        auto f = boxes.find(l.producer), t = boxes.find(l.consumer);
        if (f == boxes.end() || t == boxes.end()) continue;
        const UI::Vec2 a = at(f->second.x1, (f->second.y0 + f->second.y1) * 0.5f), b = at(t->second.x0, t->second.y1 - 10.0f);
        const float bend = std::max(px(10.0f), std::abs(b.x - a.x) * 0.4f);
        dl->AddBezierCubic(a, UI::Vec2(a.x + bend, a.y), UI::Vec2(b.x - bend, b.y), b, Rgb(120, 200, 140, 170), 1.0f);
    }
    for (const auto& n : g.nodes) {
        const Box& bx = boxes[n.id];
        const UI::Vec2 a = at(bx.x0, bx.y0), b = at(bx.x1, bx.y1);
        const bool isNew = lit.count(n.id) > 0;
        dl->AddRectFilled(a, b, isNew ? kBody : UI::ColorMulAlpha(kBody, 0.55f), px(3.0f));
        dl->AddRectFilled(a, UI::Vec2(b.x, a.y + std::max(2.0f, (b.y - a.y) * 0.22f)), isNew ? kAccent : kLine, px(3.0f));
        if (isNew) dl->AddRect(a, b, kSelect, px(3.0f), 1.0f);
        {
            const vsed::VsDef* d = vsed::VsDefFor(g, n);
            const std::string title = d && d->title ? d->title : n.type;
            dl->PushClipRect(a, b);
            dl->AddText(UI::GetFont(), fs, UI::Vec2(a.x + px(3.0f), a.y + std::max(2.0f, (b.y - a.y) * 0.22f) + 1.0f), kText, FitAt(title, b.x - a.x - px(6.0f), fs).c_str());
            dl->PopClipRect();
        }
    }
    dl->PopClipRect();
}

// The widget a question's kind calls for: the app's own key field, a choice list, a tick box, a text field (numbers, tags, names,
// lists of points). True when the value changed.
bool VisualScriptApp::Impl::questionField(const std::string& id, const B::Question& q, std::string& value, float width) {
    bool changed = false;
    if (q.kind == "Key") {
        changed = keyField(id, value, width);
    } else if (q.kind == "Choice" || q.kind == "Preset") {
        const std::vector<std::pair<std::string, std::string>> opts = B::ChoiceOptions(q);
        std::string shown = value;
        for (const auto& o : opts) if (o.second == value) shown = o.first;
        UI::SetNextItemWidth(width);
        if (UI::BeginCombo(("##" + id).c_str(), shown.c_str())) {
            for (const auto& o : opts)
                if (UI::Selectable((o.first + "##" + id + o.second).c_str(), o.second == value)) { value = o.second; changed = true; UI::CloseCurrentPopup(); }
            UI::EndCombo();
        }
        markField(id);
    } else if (q.kind == "Bool") {
        bool on = value == "yes";
        if (UI::Checkbox(("Yes##" + id).c_str(), &on)) { value = on ? "yes" : "no"; changed = true; }
        markField(id);
    } else {
        char buf[256];
        std::snprintf(buf, sizeof buf, "%s", value.c_str());
        UI::SetNextItemWidth(width);
        const char* hint = q.kind == "Number" ? "a number" : q.kind == "List" ? "x,y,z; x,y,z" : q.kind == "Tag" ? "a tag, like Player" : "";
        if (UI::InputTextWithHint(("##" + id).c_str(), hint, buf, (int)sizeof buf)) { value = buf; changed = true; }
        markField(id);
        if (UI::IsItemHovered() && q.kind == "List") UI::SetTooltip("One point after another: x,y,z then a ; then the next point.");
    }
    return changed;
}

void VisualScriptApp::Impl::drawBuilderPick(float w, float h) {
    (void)h;
    vsed::VsEditState& s = st();
    const B::Analysis a = B::Analyze(s.g);
    if (!a.sections.empty()) {
        UI::TextColored(158, 217, 166, (std::string("This script already has ") + std::to_string(a.sections.size()) +
                                        (a.sections.size() == 1 ? " part" : " parts") + " made here. New ones go below them.").c_str());
        UI::SameLine();
        if (UI::SmallButton("See them##okb_see")) builderStep = 3;
        markField("okb.see");
        UI::Spacing(px(4.0f));
    }
    UI::TextUnformatted("What should this object do? Tick one or more.");
    UI::Spacing(px(2.0f));
    std::string topic = "\x01";
    for (const B::Rule* r : RulesInPageOrder()) {
        const std::string t = TopicRank(r->topic) < vsed::kVsIntentCount ? r->topic : std::string("Other things");
        if (t != topic) { topic = t; UI::Spacing(px(4.0f)); UI::TextDisabled(t.c_str()); }
        bool on = !builder.LabelOf(r->id).empty();
        if (UI::Checkbox((r->title + "##okb_pick_" + r->id).c_str(), &on)) {
            if (on) builder.Add(r->id);
            else while (builder.Remove(builder.LabelOf(r->id))) {}
            previewFor.clear();
        }
        markField("okb.pick." + r->id);
        // its sentence beside the tick box when it fits, else under it
        const float right = UI::GetItemRectMax().x;
        const float sayW = UI::CalcTextWidth(r->says.c_str());
        if (okaypanels::FitsOnLine(right, px(10.0f), sayW, UI::GetWindowPos().x + w - px(16.0f))) { UI::SameLine(0.0f, px(10.0f)); UI::TextDisabled(r->says.c_str()); }
        else { UI::Indent(px(26.0f)); UI::PushTextWrapPos(w - px(20.0f)); UI::TextDisabled(r->says.c_str()); UI::PopTextWrapPos(); UI::Unindent(px(26.0f)); }
    }
    UI::Spacing(px(8.0f));
    UI::SeparatorText("Saved setups");
    const std::string folder = B::SetupFolder(project());
    const std::vector<std::string> saved = B::SavedSetups(folder);
    if (folder.empty()) UI::TextDisabled("Open a project folder to keep setups.");
    else if (saved.empty()) UI::TextDisabled("None yet. Pick and answer, then save them here to use again.");
    for (std::size_t i = 0; i < saved.size(); ++i) {
        if (UI::Selectable((saved[i] + "##okb_setup" + std::to_string(i)).c_str(), false)) {
            std::string text, why;
            std::vector<B::Problem> problems;
            if (B::ReadSetup(folder, saved[i], text, why) && builder.Load(text, problems)) {
                builderMsg = "Loaded the setup " + saved[i] + ". Check the answers, then look before you build.";
                builderMsgLevel = 0;
                previewFor.clear();
            } else {
                builderMsg = "Could not load " + saved[i] + ": " + (why.empty() && !problems.empty() ? problems.front().message : why);
                builderMsgLevel = 2;
            }
        }
        if (UI::IsItemHovered()) UI::SetTooltip("Use these choices and answers in place of the ones ticked now.");
    }
    if (!folder.empty()) {
        const bool fromScript = builder.uses.empty() && !a.sections.empty();
        const char* label = fromScript ? "Save this script's setup" : "Save these choices";
        UI::SetNextItemWidth(RestOfRow(std::min(w - px(20.0f), px(460.0f)), {SmallButtonWidth(label)}, px(6.0f)));
        UI::InputTextWithHint("##okb_setupname", "Name of the setup", setupName, (int)sizeof setupName);
        markField("okb.setupname");
        UI::SameLine(0.0f, px(6.0f));
        UI::BeginDisabled(builder.uses.empty() && !fromScript);
        if (UI::SmallButton((std::string(label) + "##okb_save").c_str())) {
            std::string why;
            const std::string text = fromScript ? B::GraphSetupText(s.g) : builder.Text();
            if (B::SaveSetup(folder, setupName, text, why)) { builderMsg = std::string("Saved the setup ") + setupName + "."; builderMsgLevel = 0; }
            else { builderMsg = "Not saved: " + why + "."; builderMsgLevel = 2; }
        }
        UI::EndDisabled();
    }
}

void VisualScriptApp::Impl::drawBuilderQuestions(float w, float h) {
    (void)h;
    vsed::VsEditState& s = st();
    const float fieldW = std::min(w - px(40.0f), px(340.0f));
    auto card = [&](const B::SessionCard& c, bool removable, const std::function<void(const std::string&, const std::string&)>& set) {
        if (!c.rule) return;
        UI::Spacing(px(4.0f));
        UI::TextColored(140, 190, 255, c.rule->title.c_str());
        if (removable) {
            UI::SameLine(0.0f, px(10.0f));
            if (UI::SmallButton(("Take out##okb_rm_" + c.label).c_str())) { builder.Remove(c.label); previewFor.clear(); return; }
            if (UI::IsItemHovered()) UI::SetTooltip("This object will not do this.");
        }
        UI::PushTextWrapPos(w - px(20.0f));
        UI::TextDisabled(c.rule->says.c_str());
        if (!c.alsoAdds.empty()) {
            std::string also;
            for (const std::string& t : c.alsoAdds) also += (also.empty() ? "" : ", ") + t;
            UI::TextColored(158, 217, 166, ("Also adds: " + also).c_str());
        }
        UI::Indent(px(14.0f));
        for (const B::Question* q : c.shown) {
            UI::TextUnformatted(q->text.c_str());
            std::string v = c.answers.count(q->name) ? c.answers.at(q->name) : q->def;
            if (questionField("okb.q." + c.label + "." + q->name, *q, v, fieldW)) { set(q->name, v); previewFor.clear(); }
        }
        if (c.shown.empty()) UI::TextDisabled("Nothing to ask: it is ready.");
        UI::Unindent(px(14.0f));
        for (const B::Problem& p : c.problems) UI::TextColored(255, 140, 122, ("! " + p.message).c_str());
        UI::PopTextWrapPos();
        UI::Separator();
    };
    if (!builderSection.empty()) {
        const std::string rule = SectionRule(s.g, builderSection);
        const B::Session one = ChangeSession(rule, changeAnswers);
        UI::TextUnformatted(("Change the answers of " + builderSection + ". Your own changes to its blocks are kept.").c_str());
        for (const B::SessionCard& c : one.Cards(nullptr, objectParts()))
            card(c, false, [&](const std::string& q, const std::string& v) { changeAnswers[q] = v; });
        return;
    }
    if (builder.uses.empty()) { UI::TextDisabled("Nothing is ticked yet. Go back and tick what this object should do."); return; }
    const std::vector<B::SessionCard> cards = builder.Cards(&s.g, objectParts());
    for (const B::SessionCard& c : cards) {
        const std::string label = c.label;
        card(c, true, [&](const std::string& q, const std::string& v) { builder.Set(label, q, v); });
    }
}

void VisualScriptApp::Impl::drawBuilderPreview(float w, float h) {
    refreshPreview();
    const bool change = !builderSection.empty();
    const bool ok = change ? regenPreview.ok : preview.ok;
    const std::string& text = change ? regenPreview.text : preview.text;
    std::set<int> lit;
    if (change) for (int id : regenPreview.made) lit.insert(id);
    else for (const B::BuiltSection& b : preview.sections) for (int id : b.blocks) lit.insert(id);
    std::vector<std::string> rows;
    if (change) { for (const B::Change& c : regenPreview.rows) if (!c.words.empty()) rows.push_back(c.words); }
    else rows = preview.rows;
    const std::vector<B::Problem>& problems = change ? regenPreview.problems : preview.problems;
    // the picture beside the rows, or above them when the box is narrow
    const bool side = w >= px(620.0f);
    const float sketchW = side ? std::floor(w * 0.56f) : w - px(16.0f);
    const float sketchH = side ? std::max(px(120.0f), h - px(16.0f)) : std::max(px(110.0f), std::floor(h * 0.45f));
    const UI::Vec2 at = UI::GetCursorScreenPos();
    if (ok && !text.empty()) drawGraphSketch(text, lit, at.x, at.y, sketchW, sketchH);
    else {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(at, UI::Vec2(at.x + sketchW, at.y + sketchH), kCanvas, px(6.0f));
        dl->AddText(UI::Vec2(at.x + px(12.0f), at.y + px(10.0f)), kDim, ok ? "Nothing changes." : "Nothing can be made yet:");
    }
    fieldRects["okb.sketch"] = Rect{at.x, at.y, at.x + sketchW, at.y + sketchH};
    if (side) {
        UI::SetCursorScreenPos(UI::Vec2(at.x + sketchW + px(12.0f), at.y));
        UI::BeginGroup();
    } else {
        UI::SetCursorScreenPos(UI::Vec2(at.x, at.y + sketchH + px(8.0f)));
    }
    const float rowsW = side ? w - sketchW - px(24.0f) : w - px(16.0f);
    UI::PushTextWrapPos(UI::GetCursorScreenPos().x - UI::GetWindowPos().x + rowsW);
    UI::TextUnformatted(ok ? (change ? "What changes" : "What will be made") : "Why nothing can be made");
    for (const B::Problem& p : problems) UI::TextColored(255, 140, 122, ("! " + p.message).c_str());
    for (const std::string& r : rows) UI::TextWrapped(r.c_str());
    if (ok && !change && !preview.needs.empty()) {
        const std::set<std::string> has = objectParts();
        if (!ed()) UI::TextColored(240, 200, 115, "Put the script on an object in the editor: that object needs these parts.");
        else if (std::find(preview.needs.begin(), preview.needs.end(), "Trigger") != preview.needs.end() && has.count("Solid"))
            UI::TextColored(240, 200, 115, "This object is solid. A touch zone needs things to pass through it: change its box to a trigger first.");
        else if (ed()->selected()) UI::TextColored(158, 217, 166, ("Apply also adds them to " + ed()->selected()->name + ".").c_str());
        else UI::TextColored(240, 200, 115, "Select the object that runs this script, so Apply can add these parts to it.");
    }
    if (ok) UI::TextDisabled("Apply is one step: Undo takes it all back.");
    UI::PopTextWrapPos();
    if (side) UI::EndGroup();
}

void VisualScriptApp::Impl::drawBuilderScript(float w, float h) {
    (void)h;
    vsed::VsEditState& s = st();
    const B::Analysis a = B::Analyze(s.g);
    UI::PushTextWrapPos(w - px(20.0f));
    // Check and Play first, so they are in view however many parts there are
    if (UI::Button("Check##okb_check")) {
        builderChecks = problemLines();
        builderMsg = builderChecks.empty() ? std::string("No problems found.") : okayscriptide::CountOf((int)builderChecks.size(), "problem", "problems") + " found.";
        builderMsgLevel = builderChecks.empty() ? 0 : 1;
    }
    markField("okb.check");
    if (UI::IsItemHovered()) UI::SetTooltip("Look for blocks that cannot work, as the Problems panel does.");
    UI::SameLine(0.0f, px(8.0f));
    if (UI::Button("Play##okb_play")) builderPlay();
    markField("okb.play");
    if (UI::IsItemHovered()) UI::SetTooltip(ed() ? "Put this script on the selected object and start the game." : "Playing needs the editor.");
    for (const std::string& c : builderChecks) UI::TextWrapped(c.c_str());
    UI::Spacing(px(4.0f));
    if (a.sections.empty()) UI::TextDisabled("Nothing in this script was made with Build it for me yet.");
    for (const B::SectionState& ss : a.sections) {
        const B::Rule* r = B::FindRule(ss.rule);
        UI::Spacing(px(4.0f));
        UI::TextColored(140, 190, 255, ss.title.c_str());
        const std::string words = r ? B::AnswerWords(*r, ss.answers) : std::string();
        std::string line = ss.live == 0 ? std::string("no blocks: a saved value the other parts share")
                                        : std::to_string(ss.live) + (ss.live == 1 ? " block" : " blocks");
        if (!words.empty()) line = words + "  -  " + line;
        if (!ss.edits.empty()) line += ", " + std::to_string(ss.edits.size()) + " changed by you";
        if (ss.ruleVersion > ss.version) line += "  (a newer version can be built)";
        UI::TextDisabled(line.c_str());
        struct Btn { const char* label; const char* action; const char* tip; };
        static const Btn btns[] = {
            {"Change answers", "change", "Answer its questions again; your own changes to its blocks are kept."},
            {"Rebuild", "rebuild", "Make it again with the same answers; your own changes are kept."},
            {"Remove", "remove", "Take it out of the script; blocks you changed stay, as yours."},
            {"Make it mine", "mine", "Keep its blocks as ordinary blocks; this page will not change them again."},
            {"Make selected blocks mine", "release", "The blocks of it you selected on the canvas become yours."},
        };
        bool first = true;
        for (const Btn& b : btns) {
            if (ss.live == 0 && std::strcmp(b.action, "release") == 0) continue;   // nothing to select
            const std::string lbl = std::string(b.label) + "##okb_" + b.action + ss.id;
            if (!first && okaypanels::FitsOnLine(UI::GetItemRectMax().x, px(6.0f), SmallButtonWidth(b.label), UI::GetWindowPos().x + w - px(16.0f)))
                UI::SameLine(0.0f, px(6.0f));
            first = false;
            if (UI::SmallButton(lbl.c_str())) { builderSectionAction(ss.id, b.action); markField(std::string("okb.section.") + ss.id + "." + b.action); UI::PopTextWrapPos(); return; }
            markField(std::string("okb.section.") + ss.id + "." + b.action);
            if (UI::IsItemHovered()) UI::SetTooltip("%s", b.tip);
        }
        UI::Separator();
    }
    for (const std::string& dropped : a.dropped) UI::TextDisabled(dropped.c_str());
    if (!builderRows.empty()) {
        UI::Spacing(px(4.0f));
        UI::TextUnformatted("What the last change did");
        for (const std::string& r : builderRows) UI::TextWrapped(r.c_str());
    }
    UI::PopTextWrapPos();
}

void VisualScriptApp::Impl::drawBuilderBox(float X, float Y, float W, float H) {
    float bx = 0, by = 0;
    const float bw = px(900.0f), bh = std::max(px(260.0f), std::min(H - px(40.0f), px(640.0f)));
    if (beginDialog(cfg.idPrefix + "_builder", X, Y, W, H, bw, bh, bx, by)) {
        const float iw = std::min(bw, W - px(20.0f)) - px(28.0f);
        const auto& dl = UI::GetWindowDrawList();
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        dl->AddText(UI::GetFont(), UI::GetFontSize() * 1.3f, UI::Vec2(bx, by), kText, "Build it for me");
        UI::Dummy(1.0f, UI::GetFontSize() * 1.35f);
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y));
        UI::TextDisabled(Fit("Answer a few questions and get a visual script you can edit.", iw).c_str());
        // the steps: each a button; the one shown is underlined
        UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(4.0f)));
        const bool picks = !builder.uses.empty() || !builderSection.empty();
        for (int i = 0; i < 4; ++i) {
            const std::string label = std::to_string(i + 1) + "  " + kStepNames[i];
            if (i && okaypanels::FitsOnLine(UI::GetItemRectMax().x, px(6.0f), SmallButtonWidth(label.c_str()), bx + iw)) UI::SameLine(0.0f, px(6.0f));
            UI::BeginDisabled((i == 1 || i == 2) && !picks);
            if (UI::SmallButton((label + "##okb_step").c_str())) { builderStep = i; if (i == 0) { builderSection.clear(); changeAnswers.clear(); } }
            UI::EndDisabled();
            markField("okb.step." + std::to_string(i));
            if (i == builderStep) {
                const UI::Vec2 a = UI::GetItemRectMin(), b = UI::GetItemRectMax();
                dl->AddRectFilled(UI::Vec2(a.x, b.y), UI::Vec2(b.x, b.y + px(2.0f)), kAccent);
            }
        }
        // the body, then the message and the buttons at the bottom
        const float footer = UI::GetFrameHeight() + UI::GetTextLineHeight() + px(16.0f);
        const float bodyTop = UI::GetCursorScreenPos().y + px(6.0f);
        const float bodyH = std::max(px(80.0f), by + bh - px(24.0f) - footer - bodyTop);
        UI::SetCursorScreenPos(UI::Vec2(bx, bodyTop));
        if (UI::BeginChild((cfg.idPrefix + "_builderbody").c_str(), iw, bodyH, true)) {
            const float cw = iw - px(12.0f);
            switch (builderStep) {
                case 0: drawBuilderPick(cw, bodyH); break;
                case 1: drawBuilderQuestions(cw, bodyH); break;
                case 2: drawBuilderPreview(cw, bodyH - px(12.0f)); break;
                default: drawBuilderScript(cw, bodyH); break;
            }
        }
        UI::EndChild();
        const float fy = bodyTop + bodyH + px(6.0f);
        UI::SetCursorScreenPos(UI::Vec2(bx, fy));
        if (!builderMsg.empty()) {
            const UI::Color32 col = builderMsgLevel >= 2 ? kError : builderMsgLevel == 1 ? kWarn : kAdd;
            dl->AddText(UI::Vec2(bx, fy), col, Fit(builderMsg, iw).c_str());
            if (UI::IsMouseHoveringRect(UI::Vec2(bx, fy), UI::Vec2(bx + iw, fy + UI::GetTextLineHeight())) && Fit(builderMsg, iw) != builderMsg)
                UI::SetTooltip("%s", builderMsg.c_str());
        }
        UI::SetCursorScreenPos(UI::Vec2(bx, fy + UI::GetTextLineHeight() + px(6.0f)));
        if (builderStep == 1 || builderStep == 2) {
            if (UI::Button("Back##okb_back")) builderStep = std::max(0, builderStep - 1);
            markField("okb.back");
            UI::SameLine(0.0f, px(8.0f));
        }
        if (builderStep == 0) {
            UI::BeginDisabled(builder.uses.empty());
            if (UI::Button("Next: the questions##okb_next")) builderStep = 1;
            UI::EndDisabled();
            markField("okb.next");
        } else if (builderStep == 1) {
            UI::BeginDisabled(!picks);
            if (UI::Button("Next: look before you build##okb_next")) builderStep = 2;
            UI::EndDisabled();
            markField("okb.next");
        } else if (builderStep == 2) {
            refreshPreview();
            const bool ok = builderSection.empty() ? preview.ok : regenPreview.ok;
            UI::BeginDisabled(!ok);
            if (UI::Button("Apply##okb_apply")) builderApply();
            UI::EndDisabled();
            markField("okb.apply");
            if (UI::IsItemHovered()) UI::SetTooltip("Make it in this script. One step: Undo takes it all back.");
        } else {
            if (UI::Button("Build more##okb_more")) { builderStep = 0; builderSection.clear(); changeAnswers.clear(); }
            markField("okb.more");
        }
        UI::SameLine(0.0f, px(8.0f));
        if (UI::Button("Close##okb_close") || (UI::IsKeyPressed(UI::KeyId_Escape, false) && keyWait.empty())) builderBox = false;
        markField("okb.close");
    }
    UI::End();
}

// ---- VisualScriptApp ----------------------------------------------------------------------------------------------------------------

void VisualScriptApp::OpenBuilder(int step) { m->openBuilder(step); }
bool VisualScriptApp::BuilderOpen() const { return m->builderBox; }
int VisualScriptApp::BuilderStep() const { return m->builderStep; }
void VisualScriptApp::CloseBuilder() { m->builderBox = false; }
std::vector<std::string> VisualScriptApp::BuilderRules() const {
    std::vector<std::string> out;
    for (const B::Rule* r : RulesInPageOrder()) out.push_back(r->id);
    return out;
}
bool VisualScriptApp::BuilderPick(const std::string& ruleId, bool on) {
    m->previewFor.clear();
    if (!on) { bool any = false; while (m->builder.Remove(m->builder.LabelOf(ruleId))) any = true; return any; }
    if (!m->builder.LabelOf(ruleId).empty()) return true;
    return !m->builder.Add(ruleId).empty();
}
std::vector<std::string> VisualScriptApp::BuilderPicked() const {
    std::vector<std::string> out;
    for (const B::SetupUse& u : m->builder.uses) out.push_back(u.label);
    return out;
}
std::vector<std::string> VisualScriptApp::BuilderQuestions(const std::string& label) const {
    std::vector<std::string> out;
    if (!m->builderSection.empty()) {
        const B::Session one = ChangeSession(SectionRule(m->st().g, m->builderSection), m->changeAnswers);
        for (const B::SessionCard& c : one.Cards(nullptr, m->objectParts())) for (const B::Question* q : c.shown) out.push_back(q->name);
        return out;
    }
    for (const B::SessionCard& c : m->builder.Cards(&m->st().g, m->objectParts()))
        if (c.label == label) for (const B::Question* q : c.shown) out.push_back(q->name);
    return out;
}
bool VisualScriptApp::BuilderAnswer(const std::string& label, const std::string& question, const std::string& value) {
    m->previewFor.clear();
    if (!m->builderSection.empty()) { m->changeAnswers[question] = value; return true; }
    return m->builder.Set(label, question, value);
}
std::string VisualScriptApp::BuilderAnswerOf(const std::string& label, const std::string& question) const {
    if (!m->builderSection.empty()) { auto it = m->changeAnswers.find(question); return it == m->changeAnswers.end() ? std::string() : it->second; }
    for (const B::SessionCard& c : m->builder.Cards(&m->st().g, m->objectParts()))
        if (c.label == label) { auto it = c.answers.find(question); return it == c.answers.end() ? std::string() : it->second; }
    return {};
}
std::vector<std::string> VisualScriptApp::BuilderAlsoAdds(const std::string& label) const {
    for (const B::SessionCard& c : m->builder.Cards(&m->st().g, m->objectParts())) if (c.label == label) return c.alsoAdds;
    return {};
}
std::vector<std::string> VisualScriptApp::BuilderProblems() {
    std::vector<std::string> out;
    if (m->builderSection.empty())
        for (const B::SessionCard& c : m->builder.Cards(&m->st().g, m->objectParts())) for (const B::Problem& p : c.problems) out.push_back(p.message);
    m->refreshPreview();
    for (const B::Problem& p : m->builderSection.empty() ? m->preview.problems : m->regenPreview.problems)
        if (std::find(out.begin(), out.end(), p.message) == out.end()) out.push_back(p.message);
    return out;
}
std::vector<std::string> VisualScriptApp::BuilderPreviewRows() {
    m->refreshPreview();
    if (m->builderSection.empty()) return m->preview.rows;
    std::vector<std::string> out;
    for (const B::Change& c : m->regenPreview.rows) if (!c.words.empty()) out.push_back(c.words);
    return out;
}
bool VisualScriptApp::BuilderApply() { return m->builderApply(); }
std::vector<std::string> VisualScriptApp::BuilderSectionRows() const {
    std::vector<std::string> out;
    for (const B::SectionState& ss : B::Analyze(m->st().g).sections) {
        const B::Rule* r = B::FindRule(ss.rule);
        std::string row = ss.id + " " + ss.title;
        const std::string words = r ? B::AnswerWords(*r, ss.answers) : std::string();
        if (!words.empty()) row += ": " + words;
        row += " - " + std::to_string(ss.live) + (ss.live == 1 ? " block" : " blocks");
        if (!ss.edits.empty()) row += ", " + std::to_string(ss.edits.size()) + " changed by you";
        out.push_back(row);
    }
    return out;
}
bool VisualScriptApp::BuilderSection(const std::string& section, const std::string& action) { return m->builderSectionAction(section, action); }
const std::string& VisualScriptApp::BuilderMessage() const { return m->builderMsg; }
std::vector<std::string> VisualScriptApp::BuilderLastRows() const { return m->builderRows; }
std::vector<std::string> VisualScriptApp::BuilderSetups() const { return B::SavedSetups(B::SetupFolder(m->project())); }
bool VisualScriptApp::BuilderSaveSetup(const std::string& name) {
    std::string why;
    const bool fromScript = m->builder.uses.empty();
    const std::string text = fromScript ? B::GraphSetupText(m->st().g) : m->builder.Text();
    if (!B::SaveSetup(B::SetupFolder(m->project()), name, text, why)) { m->builderMsg = "Not saved: " + why + "."; m->builderMsgLevel = 2; return false; }
    m->builderMsg = "Saved the setup " + name + ".";
    m->builderMsgLevel = 0;
    return true;
}
bool VisualScriptApp::BuilderLoadSetup(const std::string& name) {
    std::string text, why;
    std::vector<B::Problem> problems;
    if (!B::ReadSetup(B::SetupFolder(m->project()), name, text, why) || !m->builder.Load(text, problems)) {
        m->builderMsg = "Could not load " + name + ": " + (why.empty() && !problems.empty() ? problems.front().message : why);
        m->builderMsgLevel = 2;
        return false;
    }
    m->previewFor.clear();
    m->builderSection.clear();
    m->builderMsg = "Loaded the setup " + name + ".";
    m->builderMsgLevel = 0;
    return true;
}
std::vector<std::string> VisualScriptApp::BuilderCheck() { m->builderChecks = m->problemLines(); return m->builderChecks; }
bool VisualScriptApp::BuilderPlay() { return m->builderPlay(); }

}  // namespace vsapp
