#pragma once
// Display names: THE single home for the words the editor shows about parts (components) and their settings -
// the plain name, the group (category) in Add Part, a one-line description, an example, the label and tooltip of each
// setting and whether a setting is Basic (always shown) or Advanced (in the closed "Advanced" section). The editor's own
// words (menus, panels, toolbar: the design note docs/design/editor_redesign.md section 2) are a second group of rows in
// the same table. Nothing else in the repository keeps a second list of shown names (rule 19c-19e).
//
// Only the words people READ live here. C++ class names, the type names written in scene / prefab / project files, the
// script API names (OkayScript, Lua, JavaScript, C#, Visual Script) and what a component does never change: every old
// name stays in "also called", so search finds a part by its old name and the tooltip names it for people who know it.
//
// The rows are in engine/src/Scene/DisplayNamesTable.cpp (plain text, one block per part). PropertyRegistry::Register
// copies the field words into each registration (PropertyDesc::label, PropertyDesc::level = Simple for Basic settings,
// the row's tooltip, an empty description filled in), so everything that reads the registry sees them.
// docs/editor/component_names.md is the audit; tests/test_display_names.cpp checks the table.
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace okay {

struct ComponentTypeInfo;

namespace displaynames {

/// The words for one setting (a registered property) of a part.
struct FieldWords {
    std::string name;      ///< the property name, as registered ("gravityScale")
    std::string label;     ///< what the Inspector shows ("Gravity Strength"); empty = the registry's own label
    std::string tooltip;   ///< one or two plain lines; empty = the registry's own tooltip
};

/// The words for one part a person can add to an object.
struct ComponentWords {
    std::string type;                      ///< the registry / C++ type name ("Rigidbody3D"): the key
    std::string name;                      ///< the plain name shown everywhere ("Physics Body")
    std::string category;                  ///< one of Categories()
    std::string description;               ///< one plain sentence, at most kMaxDescriptionWords words
    std::string example;                   ///< "Use it to ..."
    std::vector<std::string> alsoCalled;   ///< old shown names and technical names; search finds the part by these
    std::vector<std::string> basic;        ///< property names that are Basic (shown without opening Advanced)
    std::vector<FieldWords> fields;        ///< label / tooltip of single settings
    /// Extra Add Part rows that add this part ready-made ("Volume: Kill (respawn / destroy)" -> "Danger Area"):
    /// the old menu text and the text shown now.
    std::vector<std::pair<std::string, std::string>> rows;

    const FieldWords* Field(const std::string& property) const;
    bool IsBasic(const std::string& property) const;
};

/// One editor word (menus, panels, toolbar): `key` is the word the code uses today ("Component", "Add Component").
struct EditorWord {
    std::string key;
    std::string shown;                     ///< what people read ("Part", "Add Part")
    std::string tooltip;
    std::vector<std::string> alsoCalled;
};

/// Limits the table keeps (checked by tests/test_display_names.cpp).
constexpr std::size_t kMaxDescriptionWords = 20;
constexpr std::size_t kMaxExampleWords = 20;

/// The groups of Add Part, in the order they are listed.
const std::vector<std::string>& Categories();
/// Every row, in table order.
const std::vector<ComponentWords>& Components();
const std::vector<EditorWord>& EditorWords();

/// By registry type name (exact, then any case). Null when the table has no row.
const ComponentWords* ForType(const std::string& typeName);
/// By any name a person might know it by: the plain name, the type name or an "also called" name, any case. A trailing
/// " (...)" note is ignored when the whole text matches nothing ("Aim IK (point a bone at a target)" -> Aim IK).
const ComponentWords* ForAnyName(const std::string& anyName);
/// Search: true when every word of `query` (any case) is in the plain name, an also-called name, the type name or
/// the category. An empty query matches everything.
bool Matches(const ComponentWords& w, const std::string& query);
/// The same test for a row the table does not know: just the text.
bool TextMatches(const std::string& text, const std::string& query);

/// The name to show for a part: the plain name, or `technicalName` (normally the type name) when `technical` is set
/// or the table has no row. `technicalName` empty = the type name.
std::string ShownName(const std::string& typeName, bool technical, const std::string& technicalName = {});
/// The text of a part's header in the Inspector. `typeName` is the registry type (empty when the registry does not know
/// the part), `label` the text the drawer passed. The label wins when it says something particular about this object:
///  - it names a part exactly (plain name, type, also-called or old row text): that part's plain name (the type's row first);
///  - it is "<a part name> (<detail>)" and the whole text names nothing ("Script (Door)"): the plain name plus " (<detail>)";
///  - it names no part ("Hit reaction (upper body)", "Actions: Door"): the label itself.
/// With `technical`, the type name stands where the plain name would.
std::string HeaderTitle(const std::string& typeName, const std::string& label, bool technical);
/// The tooltip of a part's header: description, example, and "Technical name: X (also called ...)".
std::string HeaderTooltip(const std::string& typeName);

/// The text of one Add Part row. `oldLabel` is the row's own (old) text, which stays its id. Shows the row's new text,
/// else the part's plain name, else `oldLabel` (also when `technical` is set).
std::string MenuRowText(const std::string& oldLabel, bool technical);
/// The Add Part group of a row: its part's category, else the group its old group moved to (`oldCategory`), else the
/// last group (Tools & Advanced).
std::string MenuRowCategory(const std::string& oldLabel, const std::string& oldCategory);
/// Search for one Add Part row: the part's names (see Matches) plus the row's old and new text.
bool MenuRowMatches(const std::string& oldLabel, const std::string& query);

/// The editor word for `key`, or `key` itself when there is none.
std::string Word(const std::string& key);
const EditorWord* FindWord(const std::string& key);

/// Copy the words of `info.name` into the registration: each field's label (when the row has one and the
/// registration has none), the row's tooltip (it replaces the registered one), level Simple for a Basic field (Hidden
/// stays hidden) and, when the registration has none, the description. Called by PropertyRegistry::Register; harmless to call again.
void ApplyTo(ComponentTypeInfo& info);

/// Tests only: with false, ApplyTo does nothing, so a test can save the same scenes with and without the words and
/// compare the files byte for byte. On by default.
void SetApplyEnabled(bool on);

/// Mistakes in the table itself (a row without a name, a category not in the list, a description that is too long, an
/// also-called name used by two rows, ...). Empty when the table is fine.
std::vector<std::string> CheckTable();

} // namespace displaynames
} // namespace okay
