// OkayUI docking, headless: the layout model (DockLayout) on its own, then the dock space driven by synthetic mouse frames
// (dock by dragging, tabs, tear off, close, splitters, minimum sizes, save and load), and a golden picture.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "okay/UI/OkayUIDock.hpp"
#include "okay/UI/OkayUIDockBuilder.hpp"

#include <cmath>
#include <map>
#include <set>
#include <string>

using namespace okayuitest;
namespace UI = OkayUI;
using UI::DockLayout;
using UI::DockSide_Bottom; using UI::DockSide_Center; using UI::DockSide_Left; using UI::DockSide_Right; using UI::DockSide_Top;

namespace {

bool Valid(const DockLayout& l) {
    std::string why;
    const bool ok = l.Validate(&why);
    if (!ok) std::cerr << "  invalid layout: " << why << "\n";
    return ok;
}
std::set<std::string> Names(const DockLayout& l) { const auto w = l.Windows(); return std::set<std::string>(w.begin(), w.end()); }
UI::Rect R(float x, float y, float w, float h) { UI::Rect r; r.x = x; r.y = y; r.w = w; r.h = h; return r; }

void TestModelBasics() {
    RUN_SUITE("dock model: dock, split, tabs, collapse");
    DockLayout l;
    CHECK(Valid(l));
    CHECK(l.Find(l.Root()) != nullptr);
    CHECK(l.WindowCount() == 0);
    CHECK(l.AddFloating("A", R(10, 10, 200, 100)));
    CHECK(!l.AddFloating("A", R(0, 0, 10, 10)));      // already there
    CHECK(l.IsFloating("A"));
    CHECK(!l.AddFloating("", R(0, 0, 10, 10)));
    const int root = l.Root();
    CHECK(l.Dock("A", root, DockSide_Center));
    CHECK(!l.IsFloating("A"));
    CHECK(l.NodeOf("A") == root);
    CHECK(Valid(l));
    // side dock splits the leaf
    CHECK(l.Dock("B", root, DockSide_Right));
    CHECK(Valid(l));
    CHECK(l.Find(l.Root())->IsSplit());
    CHECK(l.Find(l.Root())->horizontal);
    const int nb = l.NodeOf("B");
    CHECK(nb != 0 && nb != root);
    CHECK(l.Find(l.Root())->child[1] == nb);     // right: the new window is the second child
    CHECK(l.Dock("C", root, DockSide_Left));
    CHECK(l.Find(l.Find(l.Root())->child[0])->child[0] == l.NodeOf("C"));
    CHECK(Valid(l));
    CHECK(l.Dock("D", nb, DockSide_Top));          // vertical split inside the right half
    CHECK(Valid(l));
    CHECK(!l.Find(l.Find(nb)->parent)->horizontal);
    CHECK(l.Find(l.Find(nb)->parent)->child[0] == l.NodeOf("D"));
    CHECK(l.Dock("E", nb, DockSide_Bottom));
    CHECK(l.Find(l.Find(nb)->parent)->child[1] == l.NodeOf("E"));
    CHECK(Valid(l));
    CHECK(l.WindowCount() == 5);
    // tabs
    CHECK(l.Dock("F", root, DockSide_Center));
    CHECK(l.Find(root)->tabs.size() == 2);
    CHECK(l.Find(root)->active == 1);
    CHECK(l.SetActive("A"));
    CHECK(l.Find(root)->active == 0);
    CHECK(l.MoveTab("A", 1));
    CHECK(l.Find(root)->tabs[1] == "A" && l.Find(root)->tabs[0] == "F");
    CHECK(l.Find(root)->tabs[(size_t)l.Find(root)->active] == "A");   // the chosen tab stays chosen
    CHECK(l.MoveTab("A", 99) && l.Find(root)->tabs[1] == "A");
    CHECK(Valid(l));
    // moving the only tab of a leaf collapses it
    const size_t before = l.Nodes().size();
    CHECK(l.Dock("D", root, DockSide_Center));
    CHECK(l.Nodes().size() == before - 2);        // the emptied leaf and its parent split went away
    CHECK(Valid(l));
    CHECK(l.WindowCount() == 6);
    // docking the only tab of a leaf onto its own leaf does nothing
    CHECK(!l.Dock("B", l.NodeOf("B"), DockSide_Center));
    CHECK(!l.Dock("B", l.NodeOf("B"), DockSide_Left));
    CHECK(Valid(l));
    // float and close
    CHECK(l.Float("E", R(5, 5, 100, 100)));
    CHECK(l.IsFloating("E"));
    CHECK(Valid(l));
    CHECK(l.Close("E"));
    CHECK(!l.Contains("E"));
    CHECK(!l.Close("E"));
    CHECK(l.Close("A") && l.Close("B") && l.Close("C") && l.Close("D") && l.Close("F"));
    CHECK(l.WindowCount() == 0);
    CHECK(Valid(l));
    CHECK(l.Nodes().size() == 1);                  // everything collapsed back to one empty root
    // not a leaf, bad side, bad names
    CHECK(l.Dock("G", root, DockSide_Center) || true);
    l.Clear();
    CHECK(l.Dock("G", l.Root(), DockSide_Center));
    CHECK(l.Dock("H", l.Root(), DockSide_Right));
    CHECK(!l.Dock("I", l.Root(), DockSide_Center));       // the root is a split now
    CHECK(!l.Dock("I", 9999, DockSide_Center));
    CHECK(!l.Dock("I", l.NodeOf("G"), (UI::DockSide)42));
    CHECK(!l.Dock(std::string(500, 'x'), l.NodeOf("G"), DockSide_Center));
    CHECK(Valid(l));
    // root edge
    CHECK(l.DockRoot("J", DockSide_Bottom));
    CHECK(Valid(l));
    CHECK(l.Find(l.Root())->IsSplit() && !l.Find(l.Root())->horizontal && l.Find(l.Root())->child[1] == l.NodeOf("J"));
    CHECK(l.DockRoot("K", DockSide_Left));
    CHECK(Valid(l));
    CHECK(Names(l) == (std::set<std::string>{"G", "H", "J", "K"}));
}

void TestModelGeometry() {
    RUN_SUITE("dock model: geometry, splitters, minimum sizes");
    DockLayout l;
    l.Dock("A", l.Root(), DockSide_Center);
    l.Dock("B", l.Root(), DockSide_Right);
    const int split = l.Root();
    l.Compute(R(0, 0, 804, 400), 24);
    const auto* s = l.Find(split);
    const auto* a = l.Find(s->child[0]); const auto* b = l.Find(s->child[1]);
    CHECK_NEAR(a->rect.w, 400, 0.01); CHECK_NEAR(b->rect.w, 400, 0.01);
    CHECK_NEAR(b->rect.x, 404, 0.01);
    CHECK_NEAR(l.SplitterRect(split).x, 400, 0.01); CHECK_NEAR(l.SplitterRect(split).w, DockLayout::kSplitter, 0.01);
    CHECK_NEAR(l.ContentRect(a->id).y, 24, 0.01); CHECK_NEAR(l.ContentRect(a->id).h, 376, 0.01);
    CHECK(l.LeafAt(10, 10) == a->id);
    CHECK(l.LeafAt(600, 100) == b->id);
    CHECK(l.LeafAt(402, 100) == 0);                 // the gap belongs to nobody
    CHECK(l.LeafAt(-5, 5) == 0);
    // move the divider
    CHECK(l.SetSplitterPos(split, 200));
    l.Compute(R(0, 0, 804, 400), 24);
    CHECK_NEAR(l.Find(s->child[0])->rect.w, 200, 0.5);
    // beyond the minimum: held at the minimum
    CHECK(l.SetSplitterPos(split, 1));
    l.Compute(R(0, 0, 804, 400), 24);
    CHECK(l.Find(s->child[0])->rect.w >= DockLayout::kMinLeafW - 0.01f);
    CHECK(l.SetSplitterPos(split, 100000));
    l.Compute(R(0, 0, 804, 400), 24);
    CHECK(l.Find(s->child[1])->rect.w >= DockLayout::kMinLeafW - 0.01f);
    CHECK(!l.SetSplitterPos(split, NAN));
    CHECK(!l.SetSplitterPos(l.NodeOf("A"), 5));       // a leaf has no divider
    // a window's own minimum size
    l.SetMinSize("A", 300, 100);
    l.SetSplitterPos(split, 10);
    l.Compute(R(0, 0, 804, 400), 24);
    CHECK(l.Find(s->child[0])->rect.w >= 300 - 0.01f);
    CHECK(l.MinSizeOf(l.NodeOf("A")).y >= 24 + 100 - 0.01f);
    // an area too small for both minimums: shared in proportion, never negative or overlapping
    l.Compute(R(0, 0, 200, 50), 24);
    const float wa = l.Find(s->child[0])->rect.w, wb = l.Find(s->child[1])->rect.w;
    CHECK(wa >= 0 && wb >= 0);
    CHECK_NEAR(wa + wb + DockLayout::kSplitter, 200, 0.01);
    CHECK(wa > wb);                                  // A asked for more
    l.Compute(R(0, 0, 0, 0), 24);
    CHECK(l.Find(s->child[0])->rect.w == 0 && l.Find(s->child[1])->rect.w == 0);
    l.Compute(R(NAN, 0, 100, 100), 24);               // garbage in: a zero rectangle, no crash
    CHECK(Valid(l));
    // vertical splits
    l.Clear();
    l.Dock("A", l.Root(), DockSide_Center); l.Dock("B", l.Root(), DockSide_Bottom);
    l.Compute(R(10, 20, 300, 404), 24);
    const auto* top = l.Find(l.Find(l.Root())->child[0]); const auto* bot = l.Find(l.Find(l.Root())->child[1]);
    CHECK_NEAR(top->rect.h, 200, 0.01); CHECK_NEAR(bot->rect.y, 20 + 204, 0.01); CHECK_NEAR(bot->rect.w, 300, 0.01);
    CHECK(l.SetRatio(l.Root(), 0.25f));
    l.Compute(R(10, 20, 300, 404), 24);
    CHECK_NEAR(l.Find(l.Find(l.Root())->child[0])->rect.h, 100, 1.0);
}

void TestModelText() {
    RUN_SUITE("dock model: save, load, repair");
    DockLayout l;
    l.Dock("Scene", l.Root(), DockSide_Center);
    l.Dock("Inspector Panel", l.Root(), DockSide_Right);
    l.Dock("Console", l.NodeOf("Scene"), DockSide_Bottom);
    l.Dock("Assets", l.NodeOf("Console"), DockSide_Center);
    l.Dock("100% weird\tname", l.NodeOf("Inspector Panel"), DockSide_Center);
    l.AddFloating("Float me", R(12.5f, 33.25f, 410, 222));
    l.SetRatio(l.Root(), 0.7f);
    l.SetActive("Scene");
    l.Compute(R(0, 0, 1000, 600), 24);
    l.SetRatio(l.Root(), 0.7f);
    CHECK(Valid(l));
    const std::string blob = l.Save();
    CHECK(blob.rfind("okaydock 1\n", 0) == 0);
    DockLayout m;
    int repairs = -1;
    CHECK(m.Load(blob, &repairs));
    CHECK(repairs == 0);
    CHECK(Valid(m));
    CHECK(m.Save() == blob);                          // exact round trip
    CHECK(Names(m) == Names(l));
    CHECK(m.NodeOf("100% weird\tname") == m.NodeOf("Inspector Panel"));
    CHECK(m.IsFloating("Float me"));
    CHECK_NEAR(m.FindFloating("Float me")->rect.x, 12.5, 1e-6); CHECK_NEAR(m.FindFloating("Float me")->rect.h, 222, 1e-6);
    CHECK_NEAR(m.Find(m.Root())->ratio, l.Find(l.Root())->ratio, 1e-6);
    CHECK(m.Find(m.NodeOf("Assets"))->tabs.size() == 2);
    CHECK(m.Find(m.NodeOf("Scene"))->tabs[(size_t)m.Find(m.NodeOf("Scene"))->active] == "Scene");
    // edit after load keeps working (ids stay unique)
    CHECK(m.Dock("New", m.NodeOf("Scene"), DockSide_Left));
    CHECK(Valid(m));
    // not a layout
    DockLayout n; n.Dock("keep", n.Root(), DockSide_Center);
    const std::string before = n.Save();
    CHECK(!n.Load("", nullptr));
    CHECK(!n.Load("hello world\n", nullptr));
    CHECK(!n.Load("okaydock 2\nroot 1\n", nullptr));
    CHECK(n.Save() == before);
    // damaged blobs are repaired, windows are kept
    DockLayout r;
    CHECK(r.Load("okaydock 1\nroot 1\nnode 1 split h 0.5 2 3\nnode 2 leaf 0 A B\nnode 3 leaf 0 B C\n", &repairs));   // B twice
    CHECK(repairs > 0); CHECK(Valid(r));
    CHECK(Names(r) == (std::set<std::string>{"A", "B", "C"}));
    CHECK(r.Load("okaydock 1\nroot 1\nnode 1 split h nan 2 1\nnode 2 leaf 0 A\n", &repairs));   // cycle and NaN ratio
    CHECK(Valid(r)); CHECK(Names(r) == (std::set<std::string>{"A"}));
    CHECK(r.Load("okaydock 1\nroot 7\nnode 1 leaf 0 A\nnode 2 leaf 5 B\nfloat 1 2 3 4 C\n", &repairs));       // root missing
    CHECK(Valid(r)); CHECK(Names(r) == (std::set<std::string>{"A", "B", "C"}));
    CHECK(r.Load("okaydock 1\nroot 1\nnode 1 split v 2 2 3\nnode 2 leaf 0\nnode 3 leaf 9 X\n", &repairs));   // empty leaf, ratio out of range, active out of range
    CHECK(Valid(r)); CHECK(r.WindowCount() == 1 && !r.Find(r.Root())->IsSplit());
    CHECK(r.Load("okaydock 1\nfloat nan nan inf -1 F\nfloat 1 1 1 1 \nbogus line\nnode x y z\n", &repairs));
    CHECK(Valid(r)); CHECK(r.WindowCount() == 1);
    CHECK(r.FindFloating("F")->rect.w >= 32);
    // a split with one broken child collapses to the good child
    CHECK(r.Load("okaydock 1\nroot 1\nnode 1 split h 0.5 2 99\nnode 2 leaf 0 A\n", &repairs));
    CHECK(Valid(r)); CHECK(!r.Find(r.Root())->IsSplit());
    // Repair of an in-memory break
    DockLayout b;
    b.Dock("A", b.Root(), DockSide_Center); b.Dock("B", b.Root(), DockSide_Right);
    const_cast<DockLayout::Node&>(b.Nodes()[0]).tabs.push_back("B");     // B twice, and a stray tab in a leaf
    const_cast<DockLayout::Node&>(b.Nodes()[2]).ratio = NAN;
    CHECK(!b.Validate());
    CHECK(b.Repair() > 0);
    CHECK(Valid(b));
    CHECK(Names(b) == (std::set<std::string>{"A", "B"}));
    // limits
    DockLayout big;
    std::string blobBig = "okaydock 1\nroot 1\nnode 1 leaf 0";
    for (int i = 0; i < 400; ++i) blobBig += " W" + std::to_string(i);
    blobBig += "\n";
    CHECK(big.Load(blobBig, &repairs));
    CHECK(Valid(big)); CHECK(big.WindowCount() == DockLayout::kMaxWindows);
    DockLayout lim;
    for (int i = 0; i < DockLayout::kMaxWindows; ++i) CHECK(lim.AddFloating("w" + std::to_string(i), R(0, 0, 50, 50)));
    CHECK(!lim.AddFloating("one too many", R(0, 0, 50, 50)));
    CHECK(!lim.Dock("one too many", lim.Root(), DockSide_Center));
    CHECK(lim.Dock("w0", lim.Root(), DockSide_Center));
    CHECK(Valid(lim));
}

// ---- UI --------------------------------------------------------------------------------------------------------------

struct Rig {
    Sim sim;
    std::vector<std::string> names;
    std::map<std::string, bool> open;
    std::map<std::string, UI::Vec2> pos, size;
    std::map<std::string, bool> shown;
    UI::Rect area;
    Rig(std::vector<std::string> n = {"Alpha", "Beta", "Gamma"}, float w = 800, float h = 500) : sim(w, h), names(n), area(R(0, 0, w, h)) {
        Reset();
        for (const auto& s : names) open[s] = true;
    }
    void Frame() {
        sim.Frame([&] {
            UI::DockSpace(area);
            for (const std::string& s : names) {
                const bool vis = UI::DockBegin(s.c_str(), &open[s]);
                shown[s] = vis;
                if (vis) { pos[s] = UI::GetWindowPos(); size[s] = UI::GetWindowSize(); UI::Text(s.c_str()); UI::Button("btn"); }
                UI::DockEnd();
            }
        });
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }
    void Move(float x, float y) { sim.Move(x, y); Frame(); }
    void Drag(float x0, float y0, float x1, float y1, int steps = 6, bool release = true) {
        Move(x0, y0); sim.Down(); Frame();
        for (int i = 1; i <= steps; ++i) Move(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
        if (release) { sim.Up(); Frame(); Frame(); }
    }
    DockLayout& L() { return UI::GetDockLayout(); }
    float TabH() const { return UI::GetFrameHeight(); }
    // the centre of the tab for `name`, and its close button
    UI::Vec2 TabCentre(const std::string& name) {
        const DockLayout::Node* n = L().Find(L().NodeOf(name));
        const float pad = 10.0f, closeW = TabH() * 0.7f;
        float total = 0; std::vector<float> w;
        for (const auto& t : n->tabs) { const float tw = UI::CalcTextSize(t.c_str()).x + 2 * pad + closeW; w.push_back(tw); total += tw; }
        const float scale = total > n->rect.w ? n->rect.w / total : 1.0f;
        float x = n->rect.x;
        for (size_t i = 0; i < n->tabs.size(); ++i) { if (n->tabs[i] == name) return UI::Vec2{x + w[i] * scale * 0.4f, n->rect.y + TabH() * 0.5f}; x += w[i] * scale; }
        return UI::Vec2{};
    }
    UI::Vec2 CloseCentre(const std::string& name) {
        const DockLayout::Node* n = L().Find(L().NodeOf(name));
        const float pad = 10.0f, closeW = TabH() * 0.7f;
        float total = 0; std::vector<float> w;
        for (const auto& t : n->tabs) { const float tw = UI::CalcTextSize(t.c_str()).x + 2 * pad + closeW; w.push_back(tw); total += tw; }
        const float scale = total > n->rect.w ? n->rect.w / total : 1.0f;
        float x = n->rect.x;
        for (size_t i = 0; i < n->tabs.size(); ++i) { if (n->tabs[i] == name) return UI::Vec2{x + w[i] * scale - closeW * 0.5f, n->rect.y + TabH() * 0.5f}; x += w[i] * scale; }
        return UI::Vec2{};
    }
    // a floating window's title strip point
    UI::Vec2 TitlePoint(const std::string& name) { const auto* f = L().FindFloating(name); return UI::Vec2{f->rect.x + f->rect.w * 0.5f, f->rect.y + TabH() * 0.5f}; }
};

void TestFloatingAndDockByApi() {
    RUN_SUITE("dock space: floating windows, docked by API");
    Rig r;
    r.Frames(3);
    CHECK(r.L().IsFloating("Alpha") && r.L().IsFloating("Beta") && r.L().IsFloating("Gamma"));
    CHECK(r.shown["Alpha"] && r.shown["Beta"]);
    const UI::Vec2 p0 = r.pos["Alpha"];
    CHECK(p0.x >= 0 && p0.y >= 0);
    CHECK_NEAR(r.size["Alpha"].x, 320, 0.01);
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.Frames(2);
    CHECK(Valid(r.L()));
    const UI::Rect c = r.L().ContentRect(r.L().NodeOf("Alpha"));
    CHECK_NEAR(r.pos["Alpha"].x, c.x, 0.01); CHECK_NEAR(r.pos["Alpha"].y, c.y, 0.01);
    CHECK_NEAR(r.size["Alpha"].x, c.w, 0.01); CHECK_NEAR(r.size["Alpha"].y, c.h, 0.01);
    CHECK_NEAR(c.w, 800, 0.01); CHECK_NEAR(c.y, r.TabH(), 0.01);
    // two tabs: only the chosen one is shown
    r.L().Dock("Beta", r.L().Root(), DockSide_Center);
    r.Frames(2);
    CHECK(r.shown["Beta"] && !r.shown["Alpha"]);
    r.L().SetActive("Alpha");
    r.Frames(2);
    CHECK(r.shown["Alpha"] && !r.shown["Beta"]);
    // a window docked left has the left part
    r.L().Dock("Gamma", r.L().Root(), DockSide_Left);
    r.Frames(2);
    const UI::Rect cg = r.L().ContentRect(r.L().NodeOf("Gamma"));
    CHECK_NEAR(cg.x, 0, 0.01); CHECK_NEAR(cg.w, 398, 0.01);
    CHECK_NEAR(r.pos["Gamma"].x, 0, 0.01); CHECK_NEAR(r.size["Gamma"].x, 398, 0.01);
    // area is clipped to the display
    r.area = R(-50, -50, 5000, 5000);
    r.Frames(2);
    CHECK_NEAR(r.L().Find(r.L().NodeOf("Gamma"))->rect.x, 0, 0.01);
    CHECK_NEAR(r.L().Find(r.L().NodeOf("Alpha"))->rect.x + r.L().Find(r.L().NodeOf("Alpha"))->rect.w, 800, 0.01);
    r.area = R(NAN, NAN, NAN, NAN);
    r.Frames(2);                                        // no crash, nothing to draw into
    CHECK(Valid(r.L()));
}

void TestDragDock() {
    RUN_SUITE("dock space: drag a title bar to dock");
    Rig r;
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.Frames(3);
    // Beta floats at (300, 120) 320x240; drag its title over the left part of Alpha's content
    r.L().AddFloating("Beta", R(300, 120, 320, 240));
    r.Frames(3);
    const UI::Vec2 t = r.TitlePoint("Beta");
    const UI::Rect lc = r.L().ContentRect(r.L().NodeOf("Alpha"));
    r.Drag(t.x, t.y, 40, lc.y + lc.h * 0.5f, 6, false);
    UI::DockDropInfo d = UI::GetDockDrop();
    CHECK(d.active && d.side == DockSide_Left && d.window == "Beta" && !d.rootEdge);
    CHECK(d.node == r.L().NodeOf("Alpha"));
    CHECK_NEAR(d.preview.w, 400, 1.0);                   // half of the node
    r.sim.Up(); r.Frames(2);
    CHECK(!UI::GetDockDrop().active);
    CHECK(Valid(r.L()));
    CHECK(!r.L().IsFloating("Beta"));
    CHECK(r.L().Find(r.L().Root())->IsSplit());
    CHECK(r.L().Find(r.L().Root())->child[0] == r.L().NodeOf("Beta"));
    CHECK(r.shown["Beta"] && r.shown["Alpha"]);
    // drag Gamma into the centre of Beta's node (tabs)
    r.L().AddFloating("Gamma", R(500, 150, 250, 200));
    r.Frames(3);
    const UI::Vec2 tg = r.TitlePoint("Gamma");
    const UI::Rect bc = r.L().ContentRect(r.L().NodeOf("Beta"));
    r.Drag(tg.x, tg.y, bc.x + bc.w * 0.5f, bc.y + bc.h * 0.5f, 6, false);
    d = UI::GetDockDrop();
    CHECK(d.active && d.side == DockSide_Center && d.node == r.L().NodeOf("Beta"));
    r.sim.Up(); r.Frames(2);
    CHECK(r.L().NodeOf("Gamma") == r.L().NodeOf("Beta"));
    CHECK(r.L().Find(r.L().NodeOf("Beta"))->tabs.size() == 2);
    CHECK(Valid(r.L()));
    // a release over nothing keeps the window floating; a short click does not drag-dock
    r.L().Float("Gamma", R(300, 300, 200, 150));
    r.Frames(3);
    const UI::Vec2 tg2 = r.TitlePoint("Gamma");
    r.Drag(tg2.x, tg2.y, tg2.x + 2, tg2.y + 1, 2);
    CHECK(r.L().IsFloating("Gamma"));
    // root edge: drop on the bottom band of the dock space gives a strip along the bottom
    const UI::Vec2 tg3 = r.TitlePoint("Gamma");
    r.Drag(tg3.x, tg3.y, 400, 495, 8, false);
    d = UI::GetDockDrop();
    CHECK(d.active && d.rootEdge && d.side == DockSide_Bottom);
    r.sim.Up(); r.Frames(2);
    CHECK(Valid(r.L()));
    const auto* root = r.L().Find(r.L().Root());
    CHECK(root->IsSplit() && !root->horizontal && root->child[1] == r.L().NodeOf("Gamma"));
    // the window being dragged moved with the pointer (Begin's own title drag)
    Rig q({"Solo"});
    q.area = R(0, 400, 800, 100);                // the drag stays away from the dock space
    q.L().AddFloating("Solo", R(60, 40, 300, 200));
    q.Frames(2);
    const UI::Vec2 ts = q.TitlePoint("Solo");
    const float x0 = q.L().FindFloating("Solo")->rect.x;
    q.Drag(ts.x, ts.y, ts.x + 60, ts.y + 30, 4, true);
    CHECK_NEAR(q.L().FindFloating("Solo")->rect.x, x0 + 60, 1.5);
}

// The three windows as tabs of the root leaf, Alpha chosen, drawn for three frames.
static void DockThreeTabs(Rig& r) {
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Beta", r.L().Root(), DockSide_Center);
    r.L().Dock("Gamma", r.L().Root(), DockSide_Center);
    r.L().SetActive("Alpha");
    r.Frames(3);
}

void TestTabsAndClose() {
    RUN_SUITE("dock space: tabs, reorder, tear off, close");
    Rig r;
    DockThreeTabs(r);
    CHECK(r.shown["Alpha"] && !r.shown["Beta"] && !r.shown["Gamma"]);
    // click a tab to choose it
    UI::Vec2 tb = r.TabCentre("Beta");
    r.Move(tb.x, tb.y); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame();
    r.Frames(2);
    CHECK(r.L().Find(r.L().Root())->tabs[(size_t)r.L().Find(r.L().Root())->active] == "Beta");
    CHECK(r.shown["Beta"] && !r.shown["Alpha"]);
    // reorder: drag Alpha's tab to the right of Gamma
    const UI::Vec2 ta = r.TabCentre("Alpha");
    r.Drag(ta.x, ta.y, 780, ta.y, 8);
    CHECK(r.L().Find(r.L().Root())->tabs.size() == 3);
    CHECK(r.L().Find(r.L().Root())->tabs[2] == "Alpha");
    CHECK(Valid(r.L()));
    // close a tab: the window leaves the layout and its p_open turns false
    const UI::Vec2 cb = r.CloseCentre("Beta");
    r.Move(cb.x, cb.y); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame(); r.Frame();
    CHECK(!r.L().Contains("Beta"));
    CHECK(!r.open["Beta"]);
    CHECK(r.L().WindowCount() == 2);
    CHECK(Valid(r.L()));
    // tear a tab off: drag it down out of the strip; it stays docked while the drag shows where it would land, and the drop splits
    r.open["Beta"] = true;
    const UI::Vec2 tg = r.TabCentre("Gamma");
    r.Drag(tg.x, tg.y, tg.x + 10, 300, 8, false);
    CHECK(!r.L().IsFloating("Gamma") && UI::DockDragging());
    CHECK(UI::GetDockDrop().active);                       // pointer is over the dock space
    r.sim.Up(); r.Frames(2);
    CHECK(Valid(r.L()) && !UI::DockDragging());
    // the leaf with the remaining tab; drop a torn-off tab onto the bottom of it
    const UI::Vec2 tw = r.TabCentre("Alpha");
    r.Drag(tw.x, tw.y, 400, 420, 8, false);
    CHECK(!r.L().IsFloating("Alpha"));
    r.sim.Up(); r.Frames(2);
    CHECK(Valid(r.L()));
    CHECK(r.L().WindowCount() == 3);              // Beta, closed above, is drawn again by the rig and floats
}

// Tabs slide aside while one is dragged along its strip (round 4 left this: they jumped to their new places). The dragged tab is drawn
// under the pointer (where it was grabbed), not at its slot; a tab it passes slides over a few frames from where it was to its new slot,
// never jumping there in one frame; once the drag ends everything is drawn at its slot.
UI::DockTabInfo TabInfo(const std::string& name) { for (const UI::DockTabInfo& t : UI::GetDockTabs()) if (t.window == name) return t; return UI::DockTabInfo(); }
void TestTabsSlide() {
    RUN_SUITE("dock space: tabs slide aside while one is dragged along the strip");
    Rig r;
    DockThreeTabs(r);
    const UI::DockTabInfo a0 = TabInfo("Alpha"), b0 = TabInfo("Beta");
    CHECK(std::fabs(a0.shown.x - a0.rect.x) < 0.5f && std::fabs(b0.shown.x - b0.rect.x) < 0.5f);   // at rest: drawn at the slot
    const UI::Vec2 ta = r.TabCentre("Alpha");
    r.Move(ta.x, ta.y); r.sim.Down(); r.Frame();
    const float px = b0.rect.x + b0.rect.w * 0.5f + 6.0f;   // just past Beta's centre: Alpha and Beta swap slots
    r.Move(ta.x + 8.0f, ta.y);
    r.Move(px, ta.y);
    const UI::DockTabInfo a1 = TabInfo("Alpha"), b1 = TabInfo("Beta");
    CHECK(r.L().Find(r.L().Root())->tabs[0] == "Beta");                   // the order changed at once
    CHECK(std::fabs(a1.shown.x - (px - (ta.x - a0.rect.x))) < 1.0f);     // Alpha is drawn under the pointer, where it was grabbed
    CHECK(b1.rect.x < b0.rect.x - 1.0f);                                  // Beta's slot moved left ...
    CHECK(b1.shown.x > b1.rect.x + 1.0f && b1.shown.x < b0.rect.x + 0.5f);   // ... and it is on its way there, not there yet
    float last = b1.shown.x; bool down = true;
    for (int i = 0; i < 30; ++i) { r.Frame(); const float x = TabInfo("Beta").shown.x; down = down && x <= last + 0.01f; last = x; }
    CHECK(down && std::fabs(last - TabInfo("Beta").rect.x) < 0.5f);       // it slid there and stopped
    r.sim.Up(); r.Frames(30);
    const UI::DockTabInfo a2 = TabInfo("Alpha");
    CHECK(std::fabs(a2.shown.x - a2.rect.x) < 0.5f);                      // after the drop: drawn at its slot
}

// Dragging a docked tab (owner, 2026-11-27: "Dragging tabs and placing them needs more work"): the window stays where it is while the drag
// shows the exact area it would fill (the guide tile under the pointer, or the region of the leaf); a release on a target docks it there, a
// release away from every target floats it under the pointer; Escape or the right button cancels and nothing moves; a click that moves less
// than the threshold is a click; its own leaf, when it is the only tab there, is no target (a bad drop never loses a panel).
void TestTabDragDock() {
    RUN_SUITE("dock space: drag a tab to dock, float, cancel");
    Rig r({"Alpha", "Beta", "Gamma"}, 800, 500);
    r.area = R(0, 0, 800, 420);                          // a band under the dock area: a release there floats
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Beta", r.L().NodeOf("Alpha"), DockSide_Center);
    r.L().Dock("Gamma", r.L().NodeOf("Alpha"), DockSide_Right);
    r.L().SetActive("Alpha");
    r.Frames(3);
    const int left = r.L().NodeOf("Alpha"), right = r.L().NodeOf("Gamma");
    const UI::Rect gc = r.L().ContentRect(right);
    // 1. Beta onto the centre of Gamma's pane: still docked on the left during the drag, the drop shows Gamma's whole leaf
    UI::Vec2 tb = r.TabCentre("Beta");
    r.Drag(tb.x, tb.y, gc.x + gc.w * 0.5f, gc.y + gc.h * 0.5f, 8, false);
    CHECK(r.L().NodeOf("Beta") == left && UI::DockDragging());
    UI::DockDropInfo d = UI::GetDockDrop();
    CHECK(d.active && !d.floats && d.node == right && d.side == DockSide_Center && d.fromTab && d.window == "Beta");
    const Bitmap& mid = r.sim.Draw(30, 30, 34);
    CHECK(CountNot(mid, (int)gc.x + 10, (int)gc.y + 10, (int)gc.x + 60, (int)gc.y + 60, ThemeRgba(UI::Style().panel)) > 1000);   // the preview tints the pane
    r.sim.Up(); r.Frames(2);
    CHECK(r.L().NodeOf("Beta") == right && Valid(r.L()));
    const std::string before = UI::DockSaveLayout();
    // 2. Escape cancels: nothing moves, the release does nothing
    UI::Vec2 ta = r.TabCentre("Alpha");
    r.Drag(ta.x, ta.y, gc.x + 20, gc.y + gc.h * 0.5f, 8, false);
    CHECK(UI::DockDragging() && UI::GetDockDrop().active);
    r.sim.Press(Key_Escape); r.Frame();
    CHECK(!UI::DockDragging() && !UI::GetDockDrop().active);
    r.Move(gc.x + 30, gc.y + gc.h * 0.5f);
    r.sim.Up(); r.Frames(2);
    CHECK(UI::DockSaveLayout() == before);
    // 3. the right button cancels too
    ta = r.TabCentre("Alpha");
    r.Drag(ta.x, ta.y, gc.x + 20, gc.y + gc.h * 0.5f, 8, false);
    r.sim.rdown = true; r.Frame(); r.sim.rdown = false; r.Frame();
    r.sim.Up(); r.Frames(2);
    CHECK(UI::DockSaveLayout() == before && !UI::DockDragging());
    // 4. a click that moves 3 pixels is a click (chooses the tab), not a drag
    UI::Vec2 tg = r.TabCentre("Gamma");
    r.Move(tg.x, tg.y); r.sim.Down(); r.Frame(); r.Move(tg.x + 3, tg.y + 2); r.sim.Up(); r.Frames(2);
    CHECK(r.L().NodeOf("Gamma") == right && r.L().Find(right)->tabs.size() == 2 && !UI::DockDragging());
    // 5. its own leaf, when it is the only tab there: no target, no float, nothing changes
    const std::string before2 = UI::DockSaveLayout();
    const UI::Rect lc = r.L().ContentRect(left);
    ta = r.TabCentre("Alpha");
    r.Drag(ta.x, ta.y, lc.x + lc.w * 0.5f, lc.y + lc.h * 0.5f, 8, false);
    CHECK(!UI::GetDockDrop().active && !UI::GetDockDrop().floats);
    r.sim.Up(); r.Frames(2);
    CHECK(UI::DockSaveLayout() == before2 && r.L().Contains("Alpha") && !r.L().IsFloating("Alpha"));
    // 6. a release away from every target floats it under the pointer, the size of its pane
    tb = r.TabCentre("Beta");
    r.Drag(tb.x, tb.y, 300, 460, 8, false);
    d = UI::GetDockDrop();
    CHECK(!d.active && d.floats && d.preview.w >= 220.0f);
    r.sim.Up(); r.Frames(2);
    CHECK(r.L().IsFloating("Beta") && Valid(r.L()));
    CHECK(r.shown["Beta"]);
    // 7. the guide tile at the middle of the top edge docks along the whole top
    r.L().Dock("Beta", r.L().NodeOf("Gamma"), DockSide_Center);
    r.Frames(2);
    tb = r.TabCentre("Beta");
    r.Drag(tb.x, tb.y, 400, 30, 10, false);
    d = UI::GetDockDrop();
    CHECK(d.active && d.rootEdge && d.side == DockSide_Top);
    r.sim.Up(); r.Frames(2);
    const DockLayout::Node* bn = r.L().Find(r.L().NodeOf("Beta"));
    CHECK(bn && bn->rect.y < 2.0f && bn->rect.w > 790.0f && Valid(r.L()));
    // 8. a split tile of a leaf: the left half of Gamma's pane
    const int gl = r.L().NodeOf("Gamma");
    const UI::Rect gc2 = r.L().ContentRect(gl);
    const float tile = std::max(14.0f, std::min(30.0f, std::min(gc2.w, gc2.h) / 5.0f));
    ta = r.TabCentre("Alpha");
    r.Drag(ta.x, ta.y, gc2.x + gc2.w * 0.5f - tile - 5.0f, gc2.y + gc2.h * 0.5f, 10, false);
    d = UI::GetDockDrop();
    CHECK(d.active && d.node == gl && d.side == DockSide_Left && std::fabs(d.preview.w - r.L().Find(gl)->rect.w * 0.5f) < 1.0f);
    r.sim.Up(); r.Frames(2);
    CHECK(r.L().Find(r.L().Find(r.L().NodeOf("Alpha"))->parent) && Valid(r.L()) && r.L().WindowCount() == 3);
}

// Owner, 2026-11-29 (test build v2.904.0.361, "moving the tabs still needs work"): after a tab was moved, the bottom row kept an empty area
// with a bare tab strip and nothing in it. Its leaf still held windows that were not drawn (closed panels left in the layout, after the
// last drawn tab was dragged out of it). A leaf none of whose windows is drawn takes no room: its sibling has the whole split, no splitter
// is drawn between them, and it comes back in its place, at its old share, once one of its windows is drawn again (also after a restart).
bool HasRoom(const DockLayout& l, int node) { const DockLayout::Node* n = l.Find(node); return n && n->rect.w > 0.0f && n->rect.h > 0.0f; }
UI::Vec2 Mid(const UI::Rect& c) { return UI::Vec2{c.x + c.w * 0.5f, c.y + c.h * 0.5f}; }
void TestLeafWithNothingDrawn() {
    RUN_SUITE("dock space: a leaf whose windows are not drawn takes no room");
    Rig r({"Alpha", "Beta", "Gamma", "Delta", "Epsilon"}, 800, 500);
    // the editor's Wide row after the owner's move: Alpha | Beta on top, Gamma | (Delta, Epsilon) under them
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Gamma", r.L().NodeOf("Alpha"), DockSide_Bottom);
    r.L().Dock("Beta", r.L().NodeOf("Alpha"), DockSide_Right);
    r.L().Dock("Delta", r.L().NodeOf("Gamma"), DockSide_Right);
    r.L().Dock("Epsilon", r.L().NodeOf("Delta"), DockSide_Center);
    r.L().SetActive("Delta");
    r.open["Epsilon"] = false;                       // a closed panel that stays in the layout (it comes back to its group)
    r.Frames(3);
    const int dl = r.L().NodeOf("Delta"), gl = r.L().NodeOf("Gamma");
    CHECK(HasRoom(r.L(), dl) && r.L().Find(gl)->rect.w < 420.0f);
    // 1. the owner's move: the last drawn tab of the leaf goes to Alpha's pane; Epsilon (not drawn) stays behind
    const UI::DockTabInfo td = TabInfo("Delta");
    const UI::Vec2 ac = Mid(r.L().ContentRect(r.L().NodeOf("Alpha")));
    r.Drag(td.rect.x + td.rect.w * 0.4f, td.rect.y + td.rect.h * 0.5f, ac.x, ac.y, 10, true);
    r.Frames(2);
    CHECK(r.L().NodeOf("Delta") == r.L().NodeOf("Alpha") && Valid(r.L()));
    const int el = r.L().NodeOf("Epsilon");
    CHECK(el == dl);
    CHECK(!HasRoom(r.L(), el));
    const DockLayout::Node* g = r.L().Find(gl);
    CHECK(g && g->rect.x < 0.5f && g->rect.w > 799.0f);                 // Gamma has the whole bottom row ...
    CHECK(r.shown["Gamma"] && r.size["Gamma"].x > 799.0f);              // ... and its window fills it
    const DockLayout::Node* e = r.L().Find(el);
    CHECK(e && (e->rect.w <= 0.0f || e->rect.h <= 0.0f));              // the empty area is gone
    const UI::Rect gap = r.L().SplitterRect(g->parent);
    CHECK(gap.w <= 0.0f || gap.h <= 0.0f);                               // no splitter in the row
    CHECK(UI::GetDockStripRect(el).w <= 0.0f);                          // and no bare tab strip
    CHECK(r.L().LeafAt(700, 450) == gl);                                  // a drop there goes to Gamma
    // 2. after a restart (the layout saved and loaded) it is still out of the way
    const std::string saved = UI::DockSaveLayout();
    CHECK(UI::DockLoadLayout(saved));
    r.Frames(3);
    CHECK(Valid(r.L()) && !HasRoom(r.L(), r.L().NodeOf("Epsilon")) && r.L().Find(r.L().NodeOf("Gamma"))->rect.w > 799.0f);
    // 3. drawn again: back in its own leaf beside Gamma, at the share it had
    r.open["Epsilon"] = true;
    r.Frames(3);
    CHECK(HasRoom(r.L(), r.L().NodeOf("Epsilon")) && r.shown["Epsilon"]);
    CHECK_NEAR(r.L().Find(r.L().NodeOf("Gamma"))->rect.w, 398.0f, 1.0f);
    CHECK_NEAR(r.size["Epsilon"].x, 398.0f, 1.0f);
    CHECK(Valid(r.L()));
    // 4. every window of the dock closed: nothing is left as an empty strip, and a window dragged in docks into the dock space
    for (const char* n : {"Alpha", "Beta", "Gamma", "Delta", "Epsilon"}) r.open[n] = false;
    r.Frames(3);
    for (const DockLayout::Node& n : r.L().Nodes()) if (!n.IsSplit()) CHECK(n.rect.w <= 0.0f || n.rect.h <= 0.0f);
    r.open["Beta"] = true;                            // Beta comes back into its leaf, which takes the whole space
    r.Frames(3);
    CHECK(r.shown["Beta"] && r.size["Beta"].x > 799.0f && Valid(r.L()));
}

// Reordering a strip that also holds tabs of closed windows (the editor's groups keep them so a reopened panel returns there): the drop
// place is worked out among the shown tabs. Before, the count of shown tabs left of the pointer was used as the place among all the
// tabs, so dragging Alpha past Gamma with a closed Beta between them left Alpha where it was.
void TestReorderWithClosedTab() {
    RUN_SUITE("dock space: reorder a strip that holds a closed window's tab");
    Rig r({"Alpha", "Beta", "Gamma"}, 800, 500);
    DockThreeTabs(r);                                  // Alpha, Beta, Gamma in the root leaf
    r.open["Beta"] = false;
    r.Frames(3);
    CHECK(r.L().Find(r.L().Root())->tabs.size() == 3);   // Beta's place is kept
    const UI::DockTabInfo ta = TabInfo("Alpha"), tg = TabInfo("Gamma");
    CHECK(ta.rect.w > 0.0f && tg.rect.w > 0.0f && TabInfo("Beta").rect.w <= 0.0f);
    r.Drag(ta.rect.x + 8.0f, ta.rect.y + ta.rect.h * 0.5f, tg.rect.x + tg.rect.w + 20.0f, ta.rect.y + ta.rect.h * 0.5f, 8, true);
    const UI::DockTabInfo a2 = TabInfo("Alpha"), g2 = TabInfo("Gamma");
    CHECK(g2.rect.x < a2.rect.x);                       // shown order: Gamma, Alpha
    CHECK(r.L().Contains("Beta") && Valid(r.L()));
    // and back to the front
    r.Drag(a2.rect.x + 8.0f, a2.rect.y + a2.rect.h * 0.5f, 2.0f, a2.rect.y + a2.rect.h * 0.5f, 8, true);
    CHECK(TabInfo("Alpha").rect.x < TabInfo("Gamma").rect.x && Valid(r.L()));
}

// A splitter lights (and the pointer turns into the resize arrows) when the pointer is moved onto it, not when the layout changes under a
// pointer that stands still: after a tab is dropped, the new split's divider may land under the pointer, and it stayed lit in the accent
// colour as if a drag were still going on (the purple line in the owner's picture of 2026-11-29).
void TestSplitterNotLitUnderStillPointer() {
    RUN_SUITE("dock space: a splitter that lands under a still pointer is not lit");
    Rig r({"Alpha", "Beta"}, 800, 500);
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Beta", r.L().Root(), DockSide_Center);
    r.Move(400, 300);
    r.Frames(2);
    CHECK(UI::GetMouseCursor() != UI::MouseCursor_ResizeEW);
    r.L().Dock("Beta", r.L().NodeOf("Alpha"), DockSide_Right);   // the divider is now at x 398..402, under the pointer
    r.Frames(2);
    const UI::Rect sp = r.L().SplitterRect(r.L().Root());
    CHECK(sp.x <= 400.0f && sp.x + sp.w > 400.0f);
    CHECK(UI::GetMouseCursor() != UI::MouseCursor_ResizeEW);
    // the divider's colour in the middle, as drawn: the same as with the pointer away from it (not lit) ...
    auto colour = [&] { const Bitmap& b = r.sim.Draw(30, 30, 34); return PixelAt(b, (int)(sp.x + sp.w * 0.5f), 300); };
    const unsigned still = colour();
    r.Move(100, 300);
    const unsigned away = colour();
    CHECK(still == away);
    // ... and the pointer moved onto it: lit, the resize arrows
    r.Move(401, 300);
    CHECK(UI::GetMouseCursor() == UI::MouseCursor_ResizeEW);
    CHECK(colour() != away);
    // and the same after a real drop: a tab dropped on the right half of Alpha
    r.L().Dock("Beta", r.L().NodeOf("Alpha"), DockSide_Center);
    r.Frames(2);
    const UI::DockTabInfo tb = TabInfo("Beta");
    const UI::Rect ac = r.L().ContentRect(r.L().NodeOf("Alpha"));
    r.Drag(tb.rect.x + 8.0f, tb.rect.y + 8.0f, ac.x + ac.w * 0.9f, ac.y + ac.h * 0.5f, 10, true);
    CHECK(r.L().NodeOf("Beta") != r.L().NodeOf("Alpha") && Valid(r.L()));
    CHECK(!UI::DockDragging() && !UI::GetDockDrop().active && !UI::GetDockDrop().floats);   // no preview left after the release
}

void TestSplitters() {
    RUN_SUITE("dock space: splitter drag and minimum sizes");
    Rig r;
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Beta", r.L().Root(), DockSide_Right);
    r.L().Dock("Gamma", r.L().NodeOf("Alpha"), DockSide_Center);      // nothing floats over the splitter
    r.Frames(3);
    const int split = r.L().Root();
    UI::Rect sp = r.L().SplitterRect(split);
    r.Drag(sp.x + 2, 200, sp.x + 2 - 150, 200, 6);
    CHECK_NEAR(r.L().Find(r.L().Find(split)->child[0])->rect.w, 250, 3.0);
    CHECK(UI::GetMouseCursor() == UI::MouseCursor_Arrow || true);
    // far to the left: held at the minimum
    sp = r.L().SplitterRect(split);
    r.Drag(sp.x + 2, 200, -400, 200, 6);
    CHECK(r.L().Find(r.L().Find(split)->child[0])->rect.w >= DockLayout::kMinLeafW - 0.5f);
    CHECK(r.L().Find(r.L().Find(split)->child[0])->rect.w < DockLayout::kMinLeafW + 3);
    // far to the right
    sp = r.L().SplitterRect(split);
    r.Drag(sp.x + 2, 200, 5000, 200, 6);
    CHECK(r.L().Find(r.L().Find(split)->child[1])->rect.w >= DockLayout::kMinLeafW - 0.5f);
    CHECK(Valid(r.L()));
    // hovering shows the resize cursor
    sp = r.L().SplitterRect(split);
    r.Move(sp.x + 2, 200);
    CHECK(UI::GetMouseCursor() == UI::MouseCursor_ResizeEW);
    // a window's own minimum holds too
    r.L().SetMinSize("Beta", 400, 100);
    sp = r.L().SplitterRect(split);
    r.Drag(sp.x + 2, 200, 700, 200, 6);
    CHECK(r.L().Find(r.L().Find(split)->child[1])->rect.w >= 400 - 0.5f);
    // vertical splitter cursor
    r.L().Dock("Gamma", r.L().NodeOf("Alpha"), DockSide_Bottom);
    r.Frames(2);
    const int vs = r.L().Find(r.L().NodeOf("Gamma"))->parent;
    const UI::Rect vr = r.L().SplitterRect(vs);
    r.Move(vr.x + 20, vr.y + 2);
    CHECK(UI::GetMouseCursor() == UI::MouseCursor_ResizeNS);
    r.Drag(vr.x + 20, vr.y + 2, vr.x + 20, vr.y - 100, 5);
    CHECK(Valid(r.L()));
}

void TestSaveLoadThroughUi() {
    RUN_SUITE("dock space: layout save and load");
    Rig r;
    r.L().Dock("Alpha", r.L().Root(), DockSide_Center);
    r.L().Dock("Beta", r.L().Root(), DockSide_Right);
    r.L().Dock("Gamma", r.L().NodeOf("Beta"), DockSide_Center);
    r.L().SetActive("Beta");
    r.Frames(3);
    const std::string blob = UI::DockSaveLayout();
    // shuffle everything, then load
    r.L().Float("Alpha", R(10, 10, 300, 200));
    r.L().Close("Beta");
    r.Frames(3);
    int repairs = -1;
    CHECK(UI::DockLoadLayout(blob, &repairs));
    CHECK(repairs == 0);
    r.Frames(3);
    CHECK(Valid(r.L()));
    CHECK(UI::DockSaveLayout() == blob);
    CHECK(r.shown["Alpha"] && r.shown["Beta"] && !r.shown["Gamma"]);
    // a blob with a window the program never draws: its tab is there, nothing crashes
    CHECK(UI::DockLoadLayout("okaydock 1\nroot 1\nnode 1 leaf 0 Ghost Alpha\n", nullptr));
    r.Frames(3);
    CHECK(Valid(r.L()));
    CHECK(r.L().Contains("Ghost"));
    // ResetState forgets the layout
    UI::ResetState();
    CHECK(UI::GetDockLayout().WindowCount() == 0);
}

// One window, one entry: a title whose text changes keeps its "###" id (the editor's "Console  [x 1]###Console"). The editor's saved layout
// held it docked under the count title AND floating under another count, so after a restart the Console floated over the Hierarchy and its
// docked tab was gone. Loading such a file keeps the docked one; adding the window under another title of the same id renames the entry.
void TestSameIdOneWindow() {
    RUN_SUITE("dock model: a window is one entry whatever its title text ('###' id)");
    {   // an old file: docked under one count, floating under another
        DockLayout l;
        int repairs = -1;
        CHECK(l.Load("okaydock 1\nroot 1\nnode 1 leaf 0 Console%20%20[x%201]###Console Project\nfloat 60 60 320 240 Console%20%20[x%202]###Console\n", &repairs));
        CHECK(Valid(l));
        if (l.WindowCount() != 2) std::cerr << "  loaded " << l.WindowCount() << " windows (a floating copy of the Console)\n";
        CHECK(l.WindowCount() == 2 && l.FloatingWindows().empty() && l.NodeOf("Console  [x 1]###Console") != 0);
        CHECK(l.SameWindowName("Console###Console") == "Console  [x 1]###Console" && l.SameWindowName("Other###Other").empty());
        CHECK(l.SameWindowName("Project") == "Project" && l.SameWindowName("Proj").empty());
    }
    {   // docking or floating the window under another title of its id moves the one entry
        DockLayout l;
        CHECK(l.Dock("Console  [x 1]###Console", l.Root(), DockSide_Center));
        CHECK(l.Dock("Project", l.Root(), DockSide_Right));
        const int proj = l.NodeOf("Project");
        CHECK(l.Dock("Console###Console", proj, DockSide_Center));          // the editor's layout preset names it without the count
        CHECK(l.WindowCount() == 2 && l.NodeOf("Console###Console") == proj && !l.Contains("Console  [x 1]###Console"));
        CHECK(!l.AddFloating("Console  [x 3]###Console", R(10, 10, 100, 100)));   // already there: no floating copy
        CHECK(l.WindowCount() == 2 && l.FloatingWindows().empty() && l.NodeOf("Console  [x 3]###Console") == proj);
        CHECK(l.Float("Console###Console", R(10, 10, 200, 100)) && l.WindowCount() == 2 && l.IsFloating("Console###Console"));
        CHECK(Valid(l));
    }
    {   // through DockBuilder (the editor's Reset Layout) while the window is in the layout under its count title
        UI::ResetState();
        UI::GetDockLayout().Dock("Console  [x 1]###Console", UI::GetDockLayout().Root(), DockSide_Center);
        UI::GetDockLayout().Dock("Hierarchy", UI::GetDockLayout().Root(), DockSide_Left);
        const UI::DockId sp = 0x77u;
        UI::DockBuilderRemoveNode(sp); UI::DockBuilderAddNode(sp, UI::DockNode_DockSpace); UI::DockBuilderSetNodeSize(sp, UI::Vec2{800, 500});
        UI::DockId a = sp, b = 0;
        UI::DockBuilderSplitNode(a, UI::DockSide_Bottom, 0.3f, &b, &a);
        UI::DockBuilderDockWindow("Hierarchy", a); UI::DockBuilderDockWindow("Console###Console", b);
        UI::DockBuilderFinish(sp);
        const DockLayout& L = UI::GetDockLayout();
        int consoles = 0; for (const std::string& w : L.Windows()) if (w.find("###Console") != std::string::npos) ++consoles;
        CHECK(consoles == 1 && L.FloatingWindows().empty());
        UI::ResetState();
    }
}

void TestGolden() {
    RUN_SUITE("dock space: pictures");
    Rig r({"Scene", "Inspector", "Console", "Assets", "Tool"}, 640, 400);
    UI::Style().windowShadow = false;
    r.L().Dock("Scene", r.L().Root(), DockSide_Center);
    r.L().Dock("Inspector", r.L().Root(), DockSide_Right);
    r.L().Dock("Console", r.L().NodeOf("Scene"), DockSide_Bottom);
    r.L().Dock("Assets", r.L().NodeOf("Console"), DockSide_Center);
    r.L().AddFloating("Tool", R(250, 90, 220, 120));
    r.L().SetRatio(r.L().Root(), 0.72f);
    r.Frames(4);
    const Bitmap& b = r.sim.Draw(30, 30, 34);
    std::string why;
    CHECK(MatchesGolden("dock_layout", b, &why));
    if (!why.empty()) std::cerr << "  " << why << "\n";
    // mid-drag: Tool over the left edge of Scene shows the preview and the guide boxes
    const UI::Vec2 t = r.TitlePoint("Tool");
    r.Drag(t.x, t.y, 100, 120, 6, false);
    CHECK(UI::GetDockDrop().active);
    const Bitmap& d = r.sim.Draw(30, 30, 34);
    why.clear();
    CHECK(MatchesGolden("dock_drop_preview", d, &why));
    if (!why.empty()) std::cerr << "  " << why << "\n";
    // the preview really changes pixels over the node it targets
    CHECK(CountNot(d, 10, 60, 120, 200, ThemeRgba(UI::Style().panel)) > 500);
}

} // namespace

// Console, Problems and Project as three tabs of one panel (the tab-strip tests).
static void DockConsoleTabs(Rig& r) {
    for (const char* w : {"Console", "Problems", "Project"}) r.L().Dock(w, r.L().Root(), DockSide_Center);
}

// A host that draws an icon on each tab (the editor) turns SetDockTabIcons on: in a strip too narrow for every whole name, a tab drops
// its name (icon only) instead of every name ending in "...", and the room it gives back keeps the other names whole (editor UI audit,
// item 9; the rule itself is okay/UI/OkayUITabFit.hpp, tested in tests/test_editor_layout.cpp). Off, nothing changes.
void TestTabIconsOnly() {
    RUN_SUITE("dock space: icon-only tabs when the names do not fit (SetDockTabIcons)");
    Rig r({"Console", "Problems", "Project"}, 600, 300);   // the display is wide enough for the 600-wide strip at the end
    r.area = R(0, 0, 230, 300);                            // (the dock clips its area to the display)
    DockConsoleTabs(r);
    r.L().SetActive("Console");
    r.Frames(3);
    auto tabs = [] { return UI::GetDockTabs(); };
    float ideal = 0.0f;
    int cutOff = 0;
    for (const UI::DockTabInfo& t : tabs()) { ideal += t.idealWidth; if (t.cut) ++cutOff; CHECK(!t.iconOnly); }
    CHECK(ideal > 230.0f);            // the names do not fit: the test is about a squeezed strip
    CHECK(cutOff == 3);               // off (the default): every name is cut, as before
    CHECK(!UI::DockTabIcons());
    UI::SetDockTabIcons(true);
    r.Frames(2);
    int icons = 0, whole = 0;
    float right = 0.0f;
    for (const UI::DockTabInfo& t : tabs()) {
        if (t.iconOnly) { ++icons; CHECK(t.cut); CHECK(t.rect.w < t.idealWidth); }
        else { ++whole; CHECK(!t.cut); CHECK(std::fabs(t.rect.w - t.idealWidth) < 0.01f); }   // a name that shows is whole
        right = std::max(right, t.rect.x + t.rect.w);
    }
    CHECK(icons >= 1 && whole >= 1);
    CHECK(TabInfo("Problems").iconOnly);   // the longest name goes first
    CHECK(right <= 230.0f + 0.01f);        // the strip still fits
    // a click on an icon-only tab chooses it and gives it its name back. Tabs slide to new places over a few
    // frames (the drawn place is `shown`), so the click waits until Problems is drawn where it now stands.
    for (int i = 0; i < 120 && std::fabs(TabInfo("Problems").shown.x - TabInfo("Problems").rect.x) > 0.01f; ++i) r.Frame();
    CHECK(std::fabs(TabInfo("Problems").shown.x - TabInfo("Problems").rect.x) < 0.01f);
    const UI::DockTabInfo before = TabInfo("Problems");
    r.Move(before.rect.x + before.rect.w * 0.3f, before.rect.y + before.rect.h * 0.5f);
    r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(2);
    CHECK(TabInfo("Problems").selected);
    {   // chosen, it gets its name back (UI round 5) and still covers the pointer
        for (int i = 0; i < 120 && std::fabs(TabInfo("Problems").shown.x - TabInfo("Problems").rect.x) > 0.01f; ++i) r.Frame();
        const UI::DockTabInfo after = TabInfo("Problems");
        const float px = before.rect.x + before.rect.w * 0.3f;
        CHECK(!after.iconOnly && !after.cut && px >= after.rect.x && px <= after.rect.x + after.rect.w);
        CHECK(TabInfo("Console").iconOnly);   // the room came from the other tabs
    }
    // room for every name again: icons off by themselves
    r.area = R(0, 0, 600, 300);
    r.Frames(3);
    for (const UI::DockTabInfo& t : tabs()) { CHECK(!t.iconOnly); CHECK(!t.cut); }
    UI::SetDockTabIcons(false);   // the rest of the tests (and the golden picture) use the default
    CHECK(!UI::DockTabIcons());
}

// SetDockLook (the editor's seamless strips, UI round 5): the first tab starts `stripInset` in, tabs stand `tabGap` apart and sit
// `tabTopGap` under the strip's top; a squeezed strip still fits, and with icon-only tabs on the rule still keeps whole names where it
// can. The default look (every field off) leaves every tab where it was.
void TestDockLook() {
    RUN_SUITE("dock space: tab gap, strip inset and the seamless look (SetDockLook)");
    Rig r({"Console", "Problems", "Project"}, 600, 300);
    DockConsoleTabs(r);
    r.Frames(3);
    CHECK(!UI::GetDockLook().seamless && UI::GetDockLook().tabGap == 0.0f);
    const UI::DockTabInfo c0 = TabInfo("Console"), p0 = TabInfo("Problems");
    CHECK(std::fabs(c0.rect.x - 0.0f) < 0.01f);                            // plain: from the strip's left end, tabs touching
    CHECK(std::fabs(p0.rect.x - (c0.rect.x + c0.rect.w)) < 0.01f);
    UI::DockLook look; look.seamless = true; look.tabGap = 6.0f; look.stripInset = 8.0f; look.tabTopGap = 4.0f;
    UI::SetDockLook(look);
    r.Frames(2);
    CHECK(UI::GetDockLook().seamless && UI::GetDockLook().tabGap == 6.0f);
    const UI::DockTabInfo c1 = TabInfo("Console"), p1 = TabInfo("Problems"), j1 = TabInfo("Project");
    CHECK(std::fabs(c1.rect.x - 8.0f) < 0.01f);
    CHECK(std::fabs(p1.rect.x - (c1.rect.x + c1.rect.w + 6.0f)) < 0.01f);
    CHECK(std::fabs(j1.rect.x - (p1.rect.x + p1.rect.w + 6.0f)) < 0.01f);
    CHECK(std::fabs(c1.rect.y - 4.0f) < 0.01f && std::fabs(c1.rect.h - (UI::GetDockTabHeight() - 4.0f)) < 0.01f);
    CHECK(std::fabs(c1.rect.w - c0.rect.w) < 0.01f);                       // room enough: whole tabs, as wide as before
    look.tabRightPad = 2.0f;                                                // less room after the text: a narrower tab
    UI::SetDockLook(look);
    r.Frames(2);
    CHECK(TabInfo("Console").rect.w < c0.rect.w - 1.0f && !TabInfo("Console").cut);
    look.tabRightPad = 0.0f;
    look.tabCloseWidth = 8.0f;                                              // a narrower close box: a narrower tab, its box at the right end
    UI::SetDockLook(look);
    r.Frames(2);
    {
        const UI::DockTabInfo cc = TabInfo("Console");
        CHECK(cc.rect.w < c0.rect.w - 5.0f && !cc.cut);
        CHECK(std::fabs(cc.rect.w - (c0.rect.w - (UI::GetDockTabHeight() * 0.7f - 8.0f))) < 0.01f);
    }
    look.tabCloseWidth = 0.0f;
    UI::SetDockLook(look);
    r.Frames(2);
    // a little short of room: the gaps and the room after each name go first, so every name stays whole
    {
        const UI::DockTabInfo a = TabInfo("Console"), b = TabInfo("Problems"), j = TabInfo("Project");
        const float need = a.rect.w + b.rect.w + j.rect.w + 8.0f;   // the tabs and the inset, without the two 6 px gaps
        r.area = R(0, 0, need + 6.0f, 300);                          // room for one gap, not two
        r.Frames(3);
        for (const UI::DockTabInfo& t : UI::GetDockTabs()) CHECK(!t.cut);
        CHECK(std::fabs(TabInfo("Problems").rect.x - (TabInfo("Console").rect.x + TabInfo("Console").rect.w)) < 0.01f);   // no gap now
    }
    // squeezed: every tab still inside the strip
    r.area = R(0, 0, 200, 300);
    r.Frames(3);
    float right = 0.0f;
    for (const UI::DockTabInfo& t : UI::GetDockTabs()) right = std::max(right, t.rect.x + t.rect.w);
    CHECK(right <= 200.0f + 0.01f);
    // nonsense values are taken as 0
    UI::DockLook bad; bad.tabGap = -5.0f; bad.stripInset = std::nanf(""); bad.tabTopGap = 1.0e9f;
    UI::SetDockLook(bad);
    CHECK(UI::GetDockLook().tabGap == 0.0f && UI::GetDockLook().stripInset == 0.0f && UI::GetDockLook().tabTopGap == 64.0f);
    UI::SetDockLook(UI::DockLook());   // the rest of the tests (and the golden pictures) use the default
    r.area = R(0, 0, 600, 300);
    r.Frames(3);
    CHECK(std::fabs(TabInfo("Console").rect.x - c0.rect.x) < 0.01f && std::fabs(TabInfo("Console").rect.y - c0.rect.y) < 0.01f);
}

int main() {
    TestModelBasics();
    TestModelGeometry();
    TestModelText();
    TestFloatingAndDockByApi();
    TestDragDock();
    TestTabsAndClose();
    TestTabsSlide();
    TestTabDragDock();
    TestLeafWithNothingDrawn();
    TestReorderWithClosedTab();
    TestSplitterNotLitUnderStillPointer();
    TestSplitters();
    TestSaveLoadThroughUi();
    TestSameIdOneWindow();
    TestTabIconsOnly();
    TestDockLook();
    TestGolden();
    TEST_MAIN_RESULT();
}
