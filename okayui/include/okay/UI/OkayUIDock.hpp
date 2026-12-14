#pragma once
// OkayUI docking: a dock space inside the display, windows docked into the left / right / top / bottom / centre of a node,
// splitters, tabs when several windows share a node, drag a tab or a title bar to float it or to dock it somewhere else (with
// a drop-target preview), close a tab, and the layout saved to a text blob and back. Own code, off by default, not wired
// into any program. See docs/ui/own_ui_toolkit.md section 4.30.
//
// Two layers:
//  * DockLayout is the data model: a binary tree of nodes (a split of two children, or a leaf holding tabs) plus the floating
//    windows. It knows nothing about drawing or input, so it is tested alone, including a fuzz that throws random operations and
//    random blobs at it. Its invariants (checked by Validate): the tree is a valid binary tree with unique ids, no empty leaf
//    except an empty root, every window name appears exactly once (in one leaf or in the floating list), ratios are finite in
//    (0, 1), the active tab is in range, the counts are within the limits.
//  * The immediate-mode calls (DockSpace, DockBegin, DockEnd) draw and drive a layout that lives in the OkayUI context:
//        OkayUI::DockSpace({0, 0, displayW, displayH});            // once per frame, before the windows
//        if (OkayUI::DockBegin("Inspector", &open)) { ...widgets... }  OkayUI::DockEnd();   // like Begin / End
//    A window the layout has not seen starts floating; drag it onto the dock space to dock it. A docked window whose tab is
//    not the chosen one makes DockBegin return false (still call DockEnd). Windows are keyed by title.
#include "okay/UI/OkayUI.hpp"

#include <string>
#include <vector>

namespace OkayUI {

enum DockSide : int { DockSide_Center = 0, DockSide_Left, DockSide_Right, DockSide_Top, DockSide_Bottom };

class DockLayout {
public:
    static constexpr int   kMaxNodes = 256;        // nodes (splits and leaves together)
    static constexpr int   kMaxWindows = 128;      // windows in the whole layout
    static constexpr int   kMaxNameLen = 96;       // bytes of a window name (longer names are cut)
    static constexpr int   kMaxDepth = 64;         // tree depth accepted from a blob
    static constexpr float kSplitter = 4.0f;       // thickness of the gap between two children
    static constexpr float kMinLeafW = 64.0f;      // smallest a leaf is made, unless a window asks for more
    static constexpr float kMinLeafH = 40.0f;      // smallest content height (the tab strip is extra)

    struct Node {
        int id = 0;
        int parent = 0;                   // 0: the root
        int child[2] = {0, 0};            // both non-zero for a split, both zero for a leaf
        bool horizontal = true;           // split only: true puts child 0 left of child 1, false puts it above
        float ratio = 0.5f;               // split only: the first child's share of the space (without the gap)
        std::vector<std::string> tabs;    // leaf only
        int active = 0;                   // leaf only: index of the chosen tab
        bool noTabBar = false;            // leaf only: no tab strip (SetNoTabBar); never saved, the host sets it again each frame
        std::string held;                 // leaf only: the tab the person chose while another is shown in its place (ShowInstead); Save writes it
        bool hidden = false;              // leaf only: none of its windows is drawn now (SetHidden): it takes no room; never saved, set each frame
        Rect rect;                        // from the last Compute
        bool IsSplit() const { return child[0] != 0; }
    };
    struct Floating { std::string name; Rect rect; bool dirty = true; };   // dirty: the host should (re)place the window at `rect`

    DockLayout();
    void Clear();                                    // one empty root leaf, nothing floating

    // ---- queries ----
    int Root() const { return root_; }
    const Node* Find(int id) const;
    const std::vector<Node>& Nodes() const { return nodes_; }
    const std::vector<Floating>& FloatingWindows() const { return floating_; }
    int NodeOf(const std::string& window) const;     // the leaf holding the window, 0 when it floats or is unknown
    bool Contains(const std::string& window) const;
    /// The name the layout holds for `window`: the name itself, or one with the same "###" id (Dear ImGui's rule: "Console  [x 3]###Console" and
    /// "Console###Console" are one window whose title text changes). Empty when the layout does not hold it. Every edit that adds a window
    /// renames such an entry instead of adding a second one, and Load drops a second entry of one id.
    std::string SameWindowName(const std::string& window) const;
    bool IsFloating(const std::string& window) const;
    const Floating* FindFloating(const std::string& window) const;
    std::vector<std::string> Windows() const;        // every window, docked first (tree order) then floating
    int WindowCount() const;
    int LeafAt(float x, float y) const;              // the leaf whose rect (from Compute) holds the point, 0 for none

    // ---- edits (each returns false and changes nothing when it cannot be done) ----
    /// Put the window in the layout as a floating window (no-op when it is already somewhere).
    bool AddFloating(const std::string& window, Rect rect);
    /// Move the window (new or already present) next to / into leaf `node`. Center adds a tab; a side splits the leaf and gives
    /// the new half to the window. A source leaf left empty disappears and its sibling takes the place of their parent.
    bool Dock(const std::string& window, int node, DockSide side);
    /// Like Dock with a side, but against the whole tree: the window gets a strip along that side of the dock space.
    bool DockRoot(const std::string& window, DockSide side);
    /// Take the window out of its leaf and let it float at `rect` (an already floating window just moves).
    bool Float(const std::string& window, Rect rect);
    /// Remove the window from the layout altogether (a closed tab).
    bool Close(const std::string& window);
    bool SetActive(const std::string& window);       // choose its tab
    /// Show `window`'s tab in place of the chosen one for now (the chosen window is not drawn this frame, e.g. while a program starts):
    /// the chosen one is held, Save writes it as the leaf's choice, and ChosenHeld gives it back. A later SetActive (the person's choice)
    /// drops it. Round 7: the side tabs came back on the Inspector after a restart because this replaced the saved choice.
    bool ShowInstead(const std::string& window);
    /// The tab held by ShowInstead in `leaf` (empty for none or when it left the leaf).
    std::string ChosenHeld(int leaf) const;
    /// Give a window a new name in place (its tab, floating entry and minimum size keep their places). False when `from` is unknown, `to` is
    /// not a good name or is already in the layout.
    bool Rename(const std::string& from, const std::string& to);
    bool MoveTab(const std::string& window, int index);   // reorder inside its leaf
    bool SetFloatingRect(const std::string& window, Rect rect, bool markDirty = false);
    bool TakeDirty(const std::string& window, Rect* rect);   // true once after the host should place a floating window
    /// Hide (or show again) the tab strip of a leaf: the content fills the whole node and the chosen tab is the only one drawn. Not saved in
    /// the layout text and dropped when the layout is rebuilt (Load, Repair), so a host that wants it sets it every frame. False for an unknown node.
    bool SetNoTabBar(int leaf, bool on);
    /// Hide (or show again) a leaf none of whose windows is drawn now (closed panels kept in the layout so they come back to their group, as
    /// Dear ImGui's dock nodes do): it takes no room, its sibling has the whole split and no splitter is drawn between them; its share comes
    /// back when it is shown again. The empty root is never hidden. Not saved, dropped when the layout is rebuilt (Load, Repair): DockSpace
    /// sets it every frame. Owner, 2026-11-29: an empty area with a bare tab strip stayed behind after a tab was moved. False for an unknown node.
    bool SetHidden(int leaf, bool on);
    /// Does the node take room: a leaf not hidden (the empty root always), or a split with a child that does.
    bool Shown(int node) const;
    void SetMinSize(const std::string& window, float w, float h);   // a docked window's smallest content size
    bool SetRatio(int splitNode, float ratio);       // clamped to the minimum sizes when the layout has been computed

    // ---- geometry ----
    /// Assign every node a rectangle inside `area`. `tabH` is the height of a leaf's tab strip. Children never get less than
    /// their minimum size unless the area is too small for both, then the space is shared in proportion to the minimums. A node that is not
    /// Shown gets an empty rectangle (no room) and its sibling the whole split.
    void Compute(Rect area, float tabH);
    /// Leaf content (below the tab strip) of a node's rectangle.
    Rect ContentRect(int leaf) const;
    Rect SplitterRect(int splitNode) const;          // the gap between the children (empty when one of them is not Shown)
    /// Move the divider of a split so the first child ends at `edge` (screen pixels along the split axis), within the minimums.
    bool SetSplitterPos(int splitNode, float edge);
    Vec2 MinSizeOf(int node) const;

    // ---- checking, repair, text ----
    bool Validate(std::string* why = nullptr) const;
    /// Rebuild the layout from what it holds, dropping what is broken (bad links, cycles, empty leaves, repeated names,
    /// non-finite numbers) and putting windows that were in broken parts into the floating list. Returns the number of fixes.
    int Repair();
    std::string Save() const;
    /// Replace the layout with the one in `blob`. The blob may be damaged: it is repaired as it is read (see Repair), `*repairs`
    /// gets the number of fixes. Returns false and leaves the layout alone when the blob is not a layout at all (no header).
    bool Load(const std::string& blob, int* repairs = nullptr);

    unsigned Version() const { return version_; }

private:
    struct Raw;
    int FindIndex(int id) const;
    Node* Mut(int id);
    int NewId();
    bool RemoveWindowFromTree(const std::string& window, int* sourceLeaf);
    void CollapseIfEmpty(int leaf);
    void AdoptSameId(const std::string& window);   // an added window whose "###" id the layout holds under another title: that entry takes the title
    bool Rebuild(Raw& raw, int* repairs);
    float MinWOf(const std::string& w) const;
    float MinHOf(const std::string& w) const;
    void ComputeNode(int id, Rect r, float tabH, int depth);
    Vec2 MinSizeRec(int id, float tabH, int depth) const;
    bool ShownRec(int id, int depth) const;

    std::vector<Node> nodes_;
    std::vector<Floating> floating_;
    struct MinSize { std::string name; float w, h; };
    std::vector<MinSize> mins_;
    int root_ = 1;
    int nextId_ = 2;
    float tabH_ = 24.0f;
    unsigned version_ = 0;
};

// ---- the dock space in the OkayUI context ---------------------------------------------------------------------------
/// The layout the calls below drive (and that tests inspect or edit).
DockLayout& GetDockLayout();
/// Dear ImGui's "###" rule for dock windows: a title "Text###id" names the same window whatever its text, so a layout entry with the same
/// "###id" part ("Console###Console" docked by the host, then begun as "Console  [x 3]###Console") is renamed to the title. True when the title
/// is in the layout afterwards. A title without "###" is only looked up.
bool DockAdoptTitle(const char* title);
/// Forget the layout and any drag in progress (OkayUI::ResetState calls this).
void DockReset();
/// Lay the dock out in `area` (clipped to the display when the host gave Input::displayW/H), draw the node backgrounds, tab strips
/// and splitters and handle the mouse: select / reorder / close / tear off tabs, drag splitters, and while a window is being dragged show
/// the drop targets and a preview of where it would land, docking it on release. Call it once per frame before the DockBegin calls.
void DockSpace(Rect area);
/// Like Begin(title, p_open, flags). A docked window has no title bar of its own and fills its node's content area; only the
/// chosen tab of a node returns true. A floating window is an ordinary window whose title bar can be dragged onto the dock space.
/// `*p_open` is set false when its close button or tab is clicked, and the window leaves the layout. Always call DockEnd.
bool DockBegin(const char* title, bool* p_open = nullptr, int flags = 0);
void DockEnd();
/// Dock-aware Begin / End for code written for Dear ImGui (SetDockAwareBegin(true), off by default): a `Begin(title, &open, flags)` whose title is a window of the
/// dock layout (docked or floating there) is run as DockBegin, and the End that closes it as DockEnd, so a panel that opens itself with Begin and
/// closes with End sits in the dock like one written for DockBegin. `*p_open` is set false when its tab is closed, as for DockBegin. A title the
/// layout does not hold is an ordinary window. DockBegin's own call to Begin is never routed back.
void SetDockAwareBegin(bool on);
bool DockAwareBegin();
bool DockClosedPending(const char* title);   // not for hosts: a closed tab whose window has not been told (its next Begin gets *p_open = false)
bool DockInsideBegin();   // not for hosts: Begin asks this to tell DockBegin's own call from a panel's
/// Layout text for saving and loading (see DockLayout::Save / Load).
std::string DockSaveLayout();
bool DockLoadLayout(const std::string& blob, int* repairs = nullptr);
/// One tab of the last DockSpace, for hosts that draw over the strips or ask where a tab is (the node, its place in the node, its rectangle in
/// screen pixels, the width it would like when the strip is not squeezed, and whether it is the chosen tab). Empty before the first DockSpace.
/// `shown` is where the tab is drawn: while a tab is dragged along its strip it follows the pointer and the others slide to their new places
/// over a few frames (`rect` is where each one belongs at once, and what clicks and hosts use).
// held: the tab is being dragged along its strip (it is drawn over the others, under the pointer; a host drawing on tabs draws on it last).
/// cut: the tab is narrower than its label, which ends in "..." (the dock shows the whole name in a tooltip over it).
/// iconOnly: with SetDockTabIcons on, the tab shows no label at all (its whole label did not fit): the host's icon stands for it, and the
/// dock shows the whole name in a tooltip over it. `cut` is true too.
struct DockTabInfo { std::string window; int node = 0; int index = 0; Rect rect; float idealWidth = 0.0f; bool selected = false; Rect shown; bool held = false; bool cut = false;
                     bool iconOnly = false; };
std::vector<DockTabInfo> GetDockTabs();
/// For a host that draws an icon on every tab in the room a pushed StyleVar_FramePadding (x) leaves before the label (the editor does).
/// On: a tab whose whole label does not fit in its strip shows no label, only the host's icon, and is made as narrow as the icon allows;
/// the room it gives back lets the strip's other tabs keep their whole labels (okay/UI/OkayUITabFit.hpp). Off (the default): every label
/// ends in "..." when its strip is squeezed, as before. Kept until changed.
void SetDockTabIcons(bool on);
bool DockTabIcons();
/// How the dock draws its strips and the room between panels. The default (every field 0 / false) is the plain look: a strip in the track
/// colour, an outline round each panel, the gap between panels in the border colour, tabs side by side from the strip's left end.
/// `seamless` (the editor, UI round 5): no outline round a panel, the strip a step darker than the panel, the gap between panels in the
/// empty-dock colour (a soft groove instead of a line, the accent while dragged), and the chosen tab drawn in the panel's own colour with
/// round top corners, so it runs into the panel under it; `tabGap` px between two tabs, `stripInset` px before the first tab, and
/// `tabTopGap` px of strip above the tabs; `tabRightPad` (above 0) the room after a tab's text before its close box, when the host's
/// left padding (StyleVar_FramePadding x, which also holds its icon) is more than the right side needs; `tabCloseWidth` (above 0) the
/// close box's width (otherwise 0.7 x the strip's height, wide in a tall strip). Kept until changed.
struct DockLook { bool seamless = false; float tabGap = 0.0f; float stripInset = 0.0f; float tabTopGap = 0.0f; float tabRightPad = 0.0f;
                  float tabCloseWidth = 0.0f; };
void SetDockLook(const DockLook& look);
DockLook GetDockLook();
/// The area given to the last DockSpace (zero size before the first one) and the height of a tab strip.
Rect GetDockArea();
float GetDockTabHeight();
/// Leave `width` pixels free at the right end of the leaf's strip from the next DockSpace on (for a button the host puts there with
/// TabItemButton); 0 removes it. Kept until changed; ids of nodes that no longer exist are dropped.
void SetDockTrailingReserve(int leaf, float width);
/// The rectangle of a leaf's tab strip (the last DockSpace); empty for an unknown leaf or one without a strip.
Rect GetDockStripRect(int leaf);
/// What a drag in progress would do now (for hosts and tests): the node, the side and the preview rectangle.
// The drop a drag would make now: `active` with the node and side it docks to (`preview`: the area the window would fill), or, while a
// docked tab is dragged away from every target, `floats` with `preview` the rectangle it would float in. `cancelled`: the drag was
// cancelled (Escape or the right button) and waits for the left button to come up.
struct DockDropInfo { bool active = false; bool rootEdge = false; int node = 0; DockSide side = DockSide_Center; Rect preview; std::string window;
                      bool floats = false; bool fromTab = false; };
/// Is a tab or a floating window being dragged with the dock (a drop target or a float is shown)?
bool DockDragging();
DockDropInfo GetDockDrop();

} // namespace OkayUI
