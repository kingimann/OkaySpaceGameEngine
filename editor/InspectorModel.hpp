#pragma once
// The logic behind the Hierarchy and Inspector windows, without any drawing, so it
// can be tested: the Hierarchy search filter, drag-and-drop reparenting, editing the
// same property on several objects ("mixed" values), copy / paste / reset of one
// component's values, and which prefab records an instance has changed.
#include <Okay.hpp>
#include "okay/Scene/PrefabTools.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include <functional>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace oked {

// ---- Hierarchy search --------------------------------------------------------------
//
// Words are split at spaces and ALL must match. A plain word matches the name, the
// tag, or a kind word (camera, light, mesh, sprite, script, ui ...). Prefixes narrow it:
//   t:enemy        tag contains "enemy"            (tag: works too)
//   c:rigidbody    has a component whose name contains it
//   l:water        layer name contains it
//   is:off | locked | static | prefab | ui          the object's state
// A leading "-" turns a word around ("-t:enemy" = everything not tagged enemy).
// Text with a "/" in it is a path ("Parent/Child") and is kept whole.
struct HierFilter {
    enum class Kind { Word, Tag, Component, Layer, State, Path };
    struct Term { Kind kind = Kind::Word; std::string text; bool negate = false; };
    std::vector<Term> terms;

    static HierFilter Parse(const std::string& text);
    bool Empty() const { return terms.empty(); }
    /// `pathHits`: the objects Scene::FindAllByPath found for a Path term.
    bool Matches(const okay::GameObject& go, const std::unordered_set<const okay::GameObject*>* pathHits = nullptr) const;
    /// The raw text of the Path term, or "" (the caller asks the scene for its hits).
    std::string PathText() const;
};
/// Lower-case words describing what the object is ("camera", "mesh 3d", "script" ...).
std::string HierKindWords(const okay::GameObject& go);
/// Lower-case names of the object's components (registry names, record names, kind words).
std::string HierComponentWords(const okay::GameObject& go);

// ---- Drag and drop in the Hierarchy ---------------------------------------------------
enum class DropWhere { Before, Inside, After };
struct DropHooks {
    /// Called just before / after an object is moved (the editor keeps UI widgets where they were).
    std::function<void(okay::GameObject*)> before, after;
};
/// What dragging `dragged` onto `target` would move, in the order they should end up:
/// drops the target itself, anything that would become its own ancestor, and anything whose
/// parent is also dragged (it travels with its parent); sorted in hierarchy order. `target`
/// null means "the top level" (only meaningful for Inside).
std::vector<okay::GameObject*> PlanDrop(okay::Scene& scene, const std::vector<okay::GameObject*>& dragged,
                                        const okay::GameObject* target, DropWhere where);
/// Do it. Returns how many objects moved. Keeps the world pose. Inside appends as the last child.
int ApplyDrop(okay::Scene& scene, const std::vector<okay::GameObject*>& dragged,
              okay::GameObject* target, DropWhere where, const DropHooks& hooks = {});
/// Position of `go` in the hierarchy as drawn (depth first, roots in scene order).
std::vector<okay::GameObject*> HierarchyOrder(okay::Scene& scene);
/// The Hierarchy eye, the Inspector's Active box and H / Alt+H all switch an object on or off through this.
/// It sets only that object's own flag: children follow it through ActiveInHierarchy() and keep their own flags.
void SetObjectActive(okay::GameObject* go, bool on);

// ---- Editing a property on several objects -------------------------------------------
/// One property read across `objs` (each addressed by component type name and the n-th component of it).
struct FieldState {
    int have = 0;          ///< objects that have the component
    bool mixed = false;    ///< they do not all hold the same value
    okay::PropertyValue value;   ///< the first object's value
    std::vector<bool> axisMixed; ///< per float component of a Vec / Color / Quat: that part differs
};
FieldState ReadField(const std::vector<okay::GameObject*>& objs, const std::string& typeName, int index,
                     const okay::PropertyDesc& desc);
/// Write `value` to every object that has the property. Each write is announced as usual.
/// Returns how many objects changed.
int WriteField(const std::vector<okay::GameObject*>& objs, const std::string& typeName, int index,
               const okay::PropertyDesc& desc, const okay::PropertyValue& value);
/// Like WriteField for a vector-like value, but only the float parts in `axisMask` (bit 0 = x ...) are
/// replaced; the other parts of each object keep their own value.
int WriteFieldAxes(const std::vector<okay::GameObject*>& objs, const std::string& typeName, int index,
                   const okay::PropertyDesc& desc, const okay::PropertyValue& value, unsigned axisMask);
/// "Light" or "Light#1" style path of the index-th component of a type.
std::string ComponentPath(const std::string& typeName, int index);
/// Which of several same-type components `c` is (0 for the first).
int ComponentIndexOf(const okay::GameObject& go, const okay::Component& c);

/// Editing a component with its own hand-written Inspector while several objects are selected: take the values
/// before the drawer runs, and after it ran hand every value it changed to the same component (same type, same
/// position among components of that type) of the other selected objects.
struct ComponentEdit {
    bool active = false;
    okay::PropertySnapshot before;
};
ComponentEdit BeginComponentEdit(const std::vector<okay::GameObject*>& selection, const okay::GameObject* primary,
                                 const okay::Component& comp);
/// Returns how many values were written to other objects.
int PropagateComponentEdit(const std::vector<okay::GameObject*>& selection, okay::GameObject* primary,
                           okay::Component& comp, const ComponentEdit& edit);

// ---- Copy, paste, reset a component's values ---------------------------------------------
struct ComponentClip {
    std::string type;   ///< registry type name; empty = nothing copied
    okay::PropertySnapshot values;
    bool Valid() const { return !type.empty(); }
};
ComponentClip CopyComponentValues(const okay::Component& c);
/// Paste into a component of the same type. Returns how many values were written (0 if the types differ).
int PasteComponentValues(const ComponentClip& clip, okay::Component& target);
/// Put every property back to what a freshly added component of that type has. Returns how many values changed.
int ResetComponentValues(okay::Component& c);
/// True when the component's type has registered properties (so Copy / Paste / Reset work on it).
bool HasRegisteredProperties(const okay::Component& c);

// ---- Field labels and asset kinds ---------------------------------------------------------
/// "spotAngle" -> "Spot Angle", "castShadows" -> "Cast Shadows", "uvScale" -> "UV Scale"
std::string PrettyName(const std::string& propertyName);
/// File extensions (lower case, with the dot) of an asset kind a property asks for: "image", "audio", "model",
/// "font", "prefab", "script", "material", "scene". Empty list for "" / "file" / unknown (anything goes).
std::vector<std::string> AssetKindExtensions(const std::string& kind);
/// True when `path` is something a field of that kind accepts. Unknown kinds accept anything.
bool AssetKindAccepts(const std::string& kind, const std::string& path);
/// Project files a field of that kind can use, for the picker: every match under `root`, shortest path first
/// (at most `limit`). Paths are the same strings a drag from the Project panel carries.
std::vector<std::string> ListAssetsOfKind(const std::string& root, const std::string& kind, std::size_t limit = 4000);

// ---- Tooltips for hand-written fields ----------------------------------------------------------
/// The tooltip of a property: the registry's own, else a plain-English default for the commonly used components
/// (Transform, Rigidbody, colliders, Light, Camera, Audio Source, Sprite / Mesh Renderer). "" when there is none.
std::string TooltipFor(const std::string& typeName, const okay::PropertyDesc& desc);
/// The tooltip for a field a hand-written Inspector drew with this label ("Use Temperature##light", "Sort Order"):
/// found by matching the label to a property of the component type. "" when nothing matches.
std::string FieldTooltip(const std::string& typeName, const std::string& label);
/// Names (as shown in the Inspector) of the properties whose value differs between the selected objects, for the
/// component of this type and position. Hidden and runtime-only properties are left out.
std::vector<std::string> MixedPropertyNames(const std::vector<okay::GameObject*>& objs, const std::string& typeName, int index);

// ---- Plain names and the Basic / Advanced split (words: okay/Scene/DisplayNames.hpp) -------------------------------------
/// The label a registry-drawn field shows: the table's plain label (PropertyDesc::label), else PrettyName(name). With
/// `technical` set: the property's own name ("gravityScale").
std::string PlainFieldLabel(const okay::PropertyDesc& d, bool technical);
/// The tooltip of a registry-drawn field: TooltipFor, then a line with its technical name.
std::string PlainFieldTooltip(const std::string& typeName, const okay::PropertyDesc& d);
/// The settings of one part, split for the Inspector. `basic` are the Simple ones (always shown), `advanced` the rest
/// (in the closed "Advanced" section). Hidden ones, "enabled" (the header's box) and, while editing, live-only values are
/// left out. With no Simple setting at all, everything is in `basic` and there is no Advanced section.
struct FieldSplit {
    std::vector<const okay::PropertyDesc*> basic, advanced;
    bool HasAdvanced() const { return !advanced.empty(); }
};
FieldSplit SplitFields(const okay::ComponentTypeInfo& info, bool playing);
/// True when a part with a hand-written Inspector shows its Basic settings first and its whole panel in the Advanced
/// section: the table lists Basic settings for it and at least one of them is registered. Parts whose own Inspector was
/// designed without a split (the player controllers) have no Basic list, so they are drawn as before.
bool SplitsHandWrittenPanel(const okay::ComponentTypeInfo& info);

/// Which parts' Advanced sections are open, by type name. Closed until opened; kept in the editor settings file as
/// "advopen.<Type> 1" lines.
struct AdvancedOpenState {
    std::map<std::string, bool> open;
    /// "Show all settings" (the view preference `showallsettings`): every fold-out is open. Not written here; the person's
    /// own open / closed choices (`open`) are kept as they were.
    bool showAll = false;
    bool IsOpen(const std::string& type) const { if (showAll) return true; auto it = open.find(type); return it != open.end() && it->second; }
    void Set(const std::string& type, bool on) { if (on) open[type] = true; else open.erase(type); }
    /// One settings line; false when the key is not one of these.
    bool Apply(const std::string& key, int value);
    std::string Write() const;
};
AdvancedOpenState& AdvancedOpen();

// ---- "More settings" (the closed fold-out at the end of a part) and the changed-value dot ------------------------------
/// The fold-out's row text: "More settings (3 more)###adv_<Type>" (the id stays per part type). `count` 0 = "(all settings)".
std::string MoreSettingsLabel(const std::string& typeName, int count);
/// True when `d`'s value on `c` differs from a freshly made part of that type (the property's own default when it has one).
/// False for the Transform block, live-only and derived values, and when no default can be found.
bool SettingChanged(const okay::ComponentTypeInfo& info, const okay::PropertyDesc& d, const okay::Component& c);
/// The same for a value already read (the Inspector has it from ReadField).
bool ValueChangedFromDefault(const okay::ComponentTypeInfo& info, const okay::PropertyDesc& d, const okay::PropertyValue& now);
/// Every shown setting of `c` (the ones SplitFields lists) whose value differs from its default.
std::vector<const okay::PropertyDesc*> ChangedSettings(const okay::ComponentTypeInfo& info, const okay::Component& c, bool playing);
/// True when at least one setting inside the fold-out (not the Basic ones) differs from its default: the dot on its title.
bool ChangedInMoreSettings(const okay::ComponentTypeInfo& info, const okay::Component& c, bool playing);

// ---- Keeping a prefab root's place --------------------------------------------------------------------
/// Where a top-level object sits among the scene's top-level objects: the one before it (or, for the first, the
/// one after it), by guid. Taken before a revert rebuilds the instance.
struct RootSlot {
    bool valid = false;
    std::string neighbourGuid;
    bool neighbourIsBefore = true;
};
RootSlot CaptureRootSlot(okay::Scene& scene, const okay::GameObject& go);
/// Put `go` (the rebuilt instance) back at that place. No-op for a child (the engine keeps its slot) or when the
/// neighbour is gone.
void RestoreRootSlot(okay::Scene& scene, okay::GameObject* go, const RootSlot& slot);

// ---- Prefab overrides ----------------------------------------------------------------------
/// One changed record of an instance, tied to the live object and component it belongs to.
struct PrefabChange {
    okay::GameObject* object = nullptr;   ///< the live object (null if it cannot be found)
    std::string record;                   ///< "transform", "light" ... (scene-file record name)
    int occurrence = 0;
    int prefabObject = 0;                 ///< PrefabTools index to revert / apply with
    std::string description;              ///< "position.x: 0 -> 4"
    bool added = false, removed = false;
    std::string objectName;               ///< the prefab's name for the object (for lists)
    std::vector<okay::PrefabFieldDiff> fields;   ///< per-field differences (changed records only)
    bool wholeRecordOnly = false;         ///< the two lines differ in shape: only the whole record can be applied / reverted
};
/// All records the instance whose root is `root` has changed. Empty if it is not an instance or the file is missing.
std::vector<PrefabChange> PrefabChangesOf(okay::GameObject& root, std::string* error = nullptr);
/// The change that covers component `c` of `go`, or null.
const PrefabChange* FindChange(const std::vector<PrefabChange>& changes, const okay::GameObject& go, const okay::Component& c);
/// True when `c` (a component of `go`) is changed in the instance compared with its prefab.
bool IsChanged(const std::vector<PrefabChange>& changes, const okay::GameObject& go, const okay::Component& c);
/// The scene-file record name for a component ("light"), or "" when unknown.
std::string RecordNameOf(const okay::Component& c);

} // namespace oked
