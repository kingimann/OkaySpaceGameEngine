# Editor redesign: design note (step 1, the plan)

Internal record (rule 5), written 2026-11-29. Not a guide. Feature map: 15 (Editor), 40.2 (OkayUI designs).

Owner request, 2026-11-29: make the OkaySpace editor much simpler, cleaner and easier to understand, so that someone who
has never used a game engine (even a 10-year-old) can use it, and give it its own look. Plain words, less clutter, only
the tools that fit the task, advanced settings behind fold-outs, plain tooltips, our own layout and icons, panels that
fold away, fewer clicks. Nothing is taken away: every system, feature and old project keeps working.

This note is the plan the build steps follow. It changes no code. Line numbers are for `main` at `0662713cf` and move
whenever `editor/main.cpp` changes.

Scope split (coordinator, 2026-11-29): a separate agent, branch `claude/component-names-1`, owns the ONE shared table of
display names, descriptions and Basic / Advanced flags for **components and their fields** (owner's examples: Rigidbody ->
Physics Body, Audio Source -> Sound Player, Trigger Collider -> Detection Zone). That table is built on the existing
`PropertyRegistry` (`ComponentTypeInfo::description`, `::category`, `PropertyDesc::label`, `::tooltip`, `::level`) and the
Add Component code. This note covers the editor's own words (panels, menus, toolbar, dialogs, general terms) and they go
into **that same table**, not a new one.

## 0. What already exists and is built on

Every step below extends one of these. None is copied or replaced by a second version (rules 19c, 19d).

| Existing | Where | What the redesign does with it |
|---|---|---|
| Menus as data, with tips and "why greyed" reasons | `editor/MenuBarModel.hpp`, `editor/MenuEntriesUI.hpp`, test `menu_bar_model` | New labels and the new top menus are a data change here. Item ids stay. |
| Menu audit and map | `docs/editor/editor_menus.md` | Updated with the new map in the menus PR. |
| Automation ops keyed by menu id | `editor/AutomationOps.*`, `InstallAutomationOpHooks` (`editor/main.cpp:44072`) | Ids do not change, so agents and scripts keep working. |
| Plain-words rule and banned-word check | `editor/VisualScriptGlossary.hpp`, `editor/VisualScriptPlain.hpp`, `editor/VisualScriptPlainWords.hpp`, `docs/visual_scripting_naming.md` | The same check runs over editor labels and tooltips. Words are reused ("object", "object template", "block"). |
| Beginner layer pattern with a click-count table | `editor/ModelingEasy.hpp` (tool catalogue, one-sentence tips, "What do I click next?", click counts for eight jobs) | Section 6 uses the same click-count-table-plus-test pattern for the whole editor. |
| Field tooltips from the registry | `oked::FieldTip`, `SetTipComponent` (`editor/InspectorPanel.cpp:519`), `FieldTooltip` (`editor/InspectorModel.cpp:573`) | Stays the one way a field gets its tooltip; its text comes from the shared table. |
| Simple / Advanced / Hidden level per property | `PropertyLevel` in `engine/include/okay/Scene/Properties.hpp:122` (not read by the editor yet) | The "More settings" fold-out reads it (filled in by the component-names table). |
| Density and toolbar labels | `editor/EditorLayoutMath.hpp` (`Density`, `PlanToolbar`, `ViewPrefs`), `editor/ScriptingDensity.hpp` | Kept. The new preference keys are added to `ViewPrefs`. |
| Layout presets and saved layouts | `editor/EditorTabs.hpp` (`Preset`: Default, Tall, Wide, 2 by 3, Scripting, Animation), `BuildLayoutPreset` (`editor/main.cpp:4727`), `DrawLayoutMenuItems` (`:4845`) | The Default preset is improved in place; the old one stays as a preset named "Original". |
| Fold a docked group, side tabs, maximize | `editor/EditorLayoutMath.hpp` (`MaximizeState`), side tabs (`editor/main.cpp` ~5208), 15.9.8 | The fold-to-strip panels are built on these. |
| Dock renames that keep a window's place | `OkayUI::DockLayout::Rename`, `OkayUI::DockAdoptTitle` (`okayui/include/okay/UI/OkayUIDock.hpp:93, 156`) | New panel titles keep old saved layouts working (section 9). |
| Designs and theme tokens | `okayui/include/okay/UI/OkayUIDesign.hpp`, `okayui/src/OkayUI_Design.cpp` (eleven designs, Graphite default), `shared/OkayTheme.hpp`, `shared/AppearanceUI.hpp` | The look is a change to the tokens and to Graphite, not a new theme system. |
| Drawn icons (two sets) | `TbIcon` + `DrawTbIcon` (`editor/EditorWidgets.hpp:21`, 25 icons), `HierIcon` + `HierDrawIcon` (`shared/HierarchyPanelModel.hpp:39, 307`, 19 icons, drawn through a `Pen` for either toolkit), `CategoryGlyph` (component headers) | Merged into one icon set (section 3.3). |
| Modeling command palette (Ctrl+K) | `ModelCmd`, `g_cmdPaletteRequest` (`editor/main.cpp:3519-3530`, ~40291) | Grown into the editor-wide "Find anything" search; the modeling list becomes one source in it. |
| Scene right-click "add here" menu | `editor/SceneAddMenu.hpp`, test `scene_add_menu` | Reused by the Add button and the quick Add row. |
| Hierarchy menus as data | `editor/HierarchyContextModel.hpp`, test `hierarchy_context_model` | New labels only. |
| Inspector lock, mixed values, prefab marks, play-mode note | `editor/InspectorPanel.*` | Kept as they are. |
| Editor-only selection kind words | `HierKindIcon` (`editor/main.cpp:13529`), `HierKindWords` (`editor/InspectorModel.hpp:40`) | The "what is selected" context (section 4) is decided from these, not a new classifier. |

Not found (looked for, so they are new work): an editor-wide beginner mode or simple mode (only Modeling and Visual Script
have one), an editor-wide command search, one shared icon set, a display-name table for panels and general terms.

## 1. What exists today

Counted from the code on `main` at `0662713cf`. "Fields" means editable widgets (checkbox, slider, drag, combo, colour,
text, picker). Counts are by grep, so they are close, not exact.

### 1.1 Menu bar (`editor/MenuBarModel.hpp`, drawn by `DrawMainMenus`, `editor/main.cpp:6778`)

| Menu | Entries at the first level | Notes |
|---|---|---|
| File | 17 (5 separators) | New 2D, New 3D, Open, Recent, Examples, Save, Save As, Save Project, New Project, Open Project Folder, Project Upgrade, Import Model, Merge Scene, Autosave, Build Settings, Exit |
| Edit | 15 | Undo, Redo, Cut, Copy, Paste, Duplicate, Delete, Select All, Deselect, Dark Mode, Light Mode, Appearance, Project Settings |
| GameObject | 15 | Create Empty, Empty Child, Empty Parent, 9 create categories (2D, 3D, Player, Vehicles, Light, Camera, Audio, Effects, UI), Instantiate Prefab, Array Duplicate, Snap to Grid |
| View | 11, plus Panels (19) and Editors & Tools (22) | Layout, Frame, Isolate, UI Editing Mode, Automation Link, Overlays, Bookmarks, Rendering & Performance |
| Plugins | drawn by the host | one entry per plugin |
| Help | 5 | Scripting Reference, Keyboard Shortcuts, Check for Updates, Report a Bug, About |

About 100 entries one level down. View is the worst: 11 entries, two of them hold 41 panels and tools.

### 1.2 Top toolbar (inside the menu bar, `DrawMenuAndToolbar`, `editor/main.cpp:6797-6978`)

Play/Stop, Pause, Step (centred pill), speed controls while playing, Build (outlined), language preview, Layout dropdown
("Wide" in the owner's picture), state dot, and the text "v2.xxx  EDIT  60 FPS". The play tint darkens the window while
playing (`:6802`).

### 1.3 Panels and their own bars

| Panel | Code | Its bar |
|---|---|---|
| Hierarchy | `DrawHierarchy`, `editor/main.cpp:13967` | [+] create, search, "..." options; eye and lock per row |
| Scene | `DrawViewport`, `:41375` | 3D/2D, UI, Move, Rotate, Scale, IK, Global/Local, Snap (with arrow), Frame, "..." menu with about 12 entries (UI only view, Show UI, Isolate, Stats line, Camera overlay and its corner and collapse, Object names, Toolbar labels, Maximize, Align camera) |
| Game | `DrawGameView`, `:42581` | resolution, safe area, stats, capture mouse, physics, "..." |
| Inspector | `DrawInspector`, `:23207` | see 1.4 |
| Project | `DrawProject`, `:8566`, `editor/ProjectPanelUI.cpp` | tabs Assets / Favourites / Recent, one or two columns, search, size, grid/list |
| Console, Problems | `editor/ConsolePanel.cpp` | filters |
| Status bar | `DrawStatusBar`, `:6982` | project / scene name, selection, unsaved dot, save failed, Problems count, warnings, errors, tool name, FPS, version |

Default layout (`BuildLayoutPreset`, default case, `:4801`): Hierarchy left 20 %, Inspector right 33.6 % of the width
(0.42 of what is left), a bottom group of 22 % (Console, Problems, Project and five more as tabs), Scene and Game as tabs
in the middle. **The Scene view gets about 36 % of the dock area.** This is the same arrangement as Unity's default.

### 1.4 Inspector, by default

Object header (`:23236-23430`): Lock Inspector, Active, name, Tag, Layer, Static, Lock, Save as Prefab: 8 controls, always.
Then one card per component (`CompHeader`, `:20492`; 193 headers in `main.cpp`).

| Section | Line | Fields shown | Always shown |
|---|---|---|---|
| Transform | `:23684` | 3 rows of 3 numbers | all |
| Mesh Renderer | `:24101-24378` | about 22 fields + 12 buttons; more when a sub-option is on | all of: Color, Wireframe, Shader, Rim, Outline, Cast Shadows, Receive Shadows, Ground Shadow, Shadow Ground Y, Shadow Strength, Emissive, Specular, Shininess, Primitive, Mesh File, Texture (Procedural, Clear, Tiling, Offset, Filter, UV Scroll, Triplanar), Normal Map, Reflectivity, Metallic, Specular Map, Occlusion Map, Metal / Rough, Emissive Map, 7 shape buttons, Material preset path / Save / Load, Add Physics |
| Particle System | `:23867` | about 55 | nearly all |
| Character | `:25958` | about 36 | nearly all |
| Camera | `:26494` | about 28 | nearly all |
| Light | `:26331` | about 24 | nearly all |
| Audio Source | `:31863` | about 20 | nearly all |
| Rigidbody3D | `:26908` | about 16 | nearly all |
| Sprite Renderer | `:23825` | about 8 | all |

`DrawInspector` is one function of about 9,800 lines. Nothing in it reads `PropertyLevel`; a Simple / Advanced split
exists in the data and is not used.

### 1.5 Dialogs and tool windows

Build Game and Build Settings (`editor/BuildGame.cpp`, `editor/BuildSettingsWindow.cpp`, 10 pages), Project Settings
(`:13378`), Lighting / scene settings (`DrawSceneSettings`, `:10836`), New Project (`:13139`), Import Model, Appearance,
Keyboard Shortcuts, About (`:13274`), update and quit prompts, and 22 tool windows (View > Editors & Tools).

### 1.6 The worst clutter

1. The Inspector shows everything at once: Mesh Renderer alone is about 34 controls (`:24101-24378`), and the eight
   header controls sit above every object, even an empty one.
2. The default layout leaves the scene about a third of the screen and opens eight bottom tabs (`:4801-4822`).
3. View > Editors & Tools is a list of 22 windows named by engine jargon (UV Editor, Animator, Behavior Tree, Localization).
4. The Scene toolbar shows tools that do nothing for the selection (IK with no character, Rotate on a UI element, Snap
   with nothing selected) (`:41416-41425`).
5. The top bar repeats the FPS (also in the status bar) and the version (also in the status bar) (`:6950`, `:7078`).
6. Two icon sets and a third glyph rule for component headers (`EditorWidgets`, `HierarchyPanelModel`, `CategoryGlyph`).
7. A search for a setting does not exist outside the Modeling window (Ctrl+K there only).

## 2. The word list (editor words)

Rule (rule 19e, frozen names): **only the words people read change.** Saved file keys, component type names in scene
files (`Rigidbody3D`, `MeshRenderer`), dock window ids (`###Hierarchy`), menu item ids (`go.empty`), automation op ids,
script API names, settings keys and C++ names stay. So every old project, layout, plugin and script opens unchanged.

Where the words live: **the one shared table of display names and tooltips that the component-names agent is building on
`PropertyRegistry` (branch `claude/component-names-1`)**. Component and field names are its rows. The editor words below go
into the same file as a second group of rows (term, shown word, tooltip, "also called"), not into a new table. The menus
in `MenuBarModel.hpp` use those shown words in their labels; menu-specific tip sentences stay on each menu entry, and a
test runs the same plain-words check over both. Every row keeps the old word in "also called", so the command search
finds a setting by either name and the tooltip ends with "(also called Inspector)" for people who know other engines.

Words picked from the Visual Script word list where it already has one (object), so the editor and the Visual Script
window never use two words for one thing. The owner chose the final words on 2026-11-29 (marked in the table below);
they are the `word` rows of `engine/src/Scene/DisplayNamesTable.cpp`.

| Shown today | Shown instead | Tooltip (plain, under 20 words) |
|---|---|---|
| GameObject (menu, labels) | Object (decided by the owner, 2026-11-29) | A thing in your scene: a box, a player, a light, a sound. |
| Hierarchy | Objects (decided by the owner, 2026-11-29) | Every object in this scene. Drag one onto another to put it inside. |
| Inspector | Object Settings (decided by the owner, 2026-11-29) | Change the selected object here. With nothing selected, it shows the scene's sky and light. |
| Transform (section) | Position, Rotation & Size (decided by the owner, 2026-11-29) | Where the object is, which way it faces and how big it is. |
| Component | Part (decided by the owner, 2026-11-29) | One piece of what an object does: how it looks, moves, sounds or reacts. |
| Add Component | Add Part (decided by the owner, 2026-11-29) | Give this object something new to do: physics, sound, a script, a light. |
| Prefab | Object Template (decided by the owner, 2026-11-29) | An object you saved to reuse. Change it once and every copy changes. |
| Save as Prefab | Save as Object Template | Keep this object in your files so you can place copies of it anywhere. |
| Instantiate Prefab | Place Object Template | Put a copy of an object template into the scene. |
| Prefab mode / Open Prefab | Edit Object Template | Change the template itself; every copy follows. |
| Tag | Tag | A word you give objects so scripts can find them, for example "Enemy". |
| Layer | Layer (under More settings) | Which group the object is in, for cameras and collisions. Most games never change it. |
| Static | Fixed Object (decided by the owner, 2026-11-29) | Tick when this object never moves. The game can then draw its light and shadows faster. |
| Lock (object) | Lock | Stops clicks in the scene from picking this object. |
| Lock Inspector | Pin | Keep showing this object here even when you select another. |
| Active (checkbox, eye) | Show | Untick to hide and switch off this object while the game runs. |
| Scene (view tab) | World | Where you build: move, place and change things. |
| Game (view tab) | Game | What the player will see when the game runs. |
| Scene (file) | Scene | One level or screen of your game, saved as a file. |
| Play / Stop | Play / Stop | Try your game right here. Stop puts everything back. |
| Pause | Pause | Freeze the game while it runs, to look around. |
| Step | One Step | Run the game for one moment, then pause again. |
| Build, Build Game | Export Game (decided by the owner, 2026-11-29) | Make a game file other people can play without the editor. |
| Build Settings | Export Settings | Name, icon, window size and where the exported game goes. |
| Assets, Project (panel) | Files (decided by the owner, 2026-11-29) | Your pictures, sounds, models and scripts. Drag one into the scene to use it. |
| Assets folder (on disk) | Assets folder (unchanged) | The folder inside your project that holds your files. |
| Console | Messages (decided by the owner, 2026-11-29) | What the game and the editor have to tell you, including mistakes. |
| Problems | Problems | Things that will stop your game from working, with what to do. |
| Project Settings | Game Settings | Settings for the whole game: name, screen, physics, controls. |
| Lighting (window) | Sky and Light | The sky, sunlight, fog and the look of the whole scene. |
| Viewport | View | The picture of your scene you work in. |
| Gizmo | Handles | The coloured arrows and rings you drag to move, turn or size an object. |
| Move / Rotate / Scale | Move / Turn / Size | Drag the handles to move it, turn it, or make it bigger or smaller. |
| IK (pose tool) | Pose | Drag a hand or foot and the arm or leg bends to follow. |
| Global / Local | World axes / Object axes | Handles line up with the world, or with the way the object faces. |
| Snap | Snap to Grid | Moves in even steps, so things line up. Hold Ctrl to do it once. |
| Frame Selected | Zoom To | Bring the view to the selected object. |
| Isolate Selection | Show Only This | Hide everything else for now, to work on one thing. |
| UI, UI Editing Mode | Screen, Edit Screen | Buttons, text and bars drawn on top of the game. |
| Canvas | Screen | The flat layer your buttons and text sit on. |
| HUD | On-screen display | Health, score and other things shown over the game. |
| Create Empty | Empty Object | An invisible holder, useful for grouping other objects. |
| Create Empty Parent / Group | Group | Put the selected objects inside one new holder. |
| Create Empty Child | Empty Object Inside | An invisible holder inside the selected object. |
| Array Duplicate | Make Many Copies | A row, grid or ring of copies of the selected object. |
| Merge Scene into Current | Add Scene Into This One | Copy everything from another scene into this one. |
| Import Model | Bring In a Model | Add a 3D model file (FBX, glTF, OBJ) to your files. |
| Project Upgrade | Update Project | Move this project to this version of OkaySpace, with a backup. |
| Plugins | Add-ons | Small tools you or others wrote that add to the editor. |
| Script Editor | Code Editor | Write scripts as text. |
| Visual Script | Visual Script | Build behaviour by joining blocks, no typing needed. |
| Animator | Animation States | Which animation plays when: idle, walk, jump, and how they change. |
| Timeline | Cutscenes | Plan a scene like a film: camera shots, moves, sounds and words. |
| Navigation | Walkable Areas | Mark where characters can walk, so they find their own way. |
| Behavior Tree | Character Brain | Decide what a computer character does: patrol, chase, attack. |
| Localization | Languages | Your game's text in every language it supports. |
| UV Editor | Picture Wrap | How a picture is wrapped around a model. |
| Sprite Editor | Sprite Painter | Paint 2D pictures pixel by pixel. |
| Profiler | Speed Check | What makes your game slow, frame by frame. |
| Overlays | Show in View | Extra drawings in the view: names, collision shapes, paths. |
| Camera Bookmarks | Saved Views | Save a view of the scene and jump back to it. |
| Rendering & Performance | Quality and Speed | Picture quality and how fast the editor draws. |
| Automation Link | Connect Claude | Let an AI helper work in this editor with you. |
| Dark Mode / Light Mode / Appearance | Editor Look | Colours, text size and spacing of the editor. |
| Density | Spacing | Tight or roomy rows. |
| Layout (dropdown) | Layout | How the panels are arranged. Save your own. |
| Mesh edit mode | Shape editing | Change the shape itself: points, edges and faces. |
| Material | Material | The surface look of an object: colour, shine, picture. Save it to reuse. |
| Cinemachine (menu and tips) | Camera Director | Cameras that follow, frame and cut between shots for you. |

Component and field words (Mesh Renderer, Collider, Rigidbody, Shader, Normal Map, Emissive, Specular, Metallic and the
rest) are rows of the component-names table, with the owner's examples (Physics Body, Sound Player, Detection Zone). What
this plan needs from it, as proposals that agent may change: Mesh Renderer -> Look, Collider -> Collision Shape,
Shader -> Style, Texture -> Picture, Normal Map -> Bump Picture, Emissive -> Glow, Specular -> Shine, Metallic -> Metal,
Primitive -> Shape, Mesh File -> Model File.

## 3. Our own identity

### 3.1 The layout ("workbench")

```
+------------------------------------------------------------------------------------------------+
| [logo] MyGame / Level1 v | File Edit View Tools Help |  [ Find anything  Ctrl+K ]  | <- -> | Saved | Layout v | Export | > Play |
+--+--------------------------------------------------------------------+------------------------+
|+ |                                                                    | Settings: Cube    [pin]|
|O |                                                                    | Show [x]  Tag [   ]    |
|F |                        World  |  Game                               | Position, Turn, Size   |
|M |                                                       [2D/3D] [..] | Look  (colour, picture)|
|? |                                                                    |   > More settings      |
|  |                [ Move  Turn  Size | Snap | Zoom To ]               | Physics Body           |
|  |                                                                    | [ + Add Part ]         |
+--+--------------------------------------------------------------------+------------------------+
| Level1 . 12 objects . Problems 0                                                     v2.xxx    |
+------------------------------------------------------------------------------------------------+
```

- **Top bar, one row.** Left: the project and scene name (click for Recent and Open). Then the five menus. Centre: the
  "Find anything" box. Right: Undo / Redo arrows, a "Saved" mark that turns into "Save" when there are changes, Layout,
  Export, and a large labelled **Play** button at the far right. Play is a word plus an icon, not a centred trio of icons.
- **Shelf (left edge, about 40 px).** A strip of big icons: Add (+), Objects, Files, Messages, Help. Clicking one opens it
  as a drawer beside the shelf; clicking again folds it back to the strip. A drawer can be pinned open. Objects is open by
  default for a new user; Files and Messages start folded.
- **World view in the middle** with its tool pill floating at the bottom centre: only the tools that fit the selection
  (section 4). View toggles (2D/3D, Show in View, Saved Views) sit as small buttons at the top right inside the view.
- **Settings on the right**, titled with the selection's name. It folds to a strip at the right edge.
- **No permanent bottom panel.** Files, Messages and Problems open as drawers from the shelf, or as a bottom drawer when
  the person drags them there. The status bar is one quiet line.

Room for the scene: today about 36 % of the dock area (section 1.3). With Objects and Settings open: shelf about 2 %,
Objects 18 %, Settings 24 %, full height, so about **56 %**. With Objects folded, about **74 %**. Shift+Space (maximize,
exists) still gives 100 %.

The old Default stays as a built-in preset called **Original**, and Tall, Wide, 2 by 3, Scripting and Animation stay, so
nobody loses an arrangement.

### 3.2 Colour and shape

Built on the OkayUI design tokens (40.2). No new theme system; Graphite, the default design, is improved in place.

- **Panels as cards.** Each panel is a rounded card with a small gap between cards over a darker base, so the parts of
  the screen read as separate pieces. Uses the existing radii, outline and shadow tokens.
- **One accent colour** (the design's or the person's) for "this is selected / this is on". Everything else is grey.
- **Part colours.** Each Part card keeps its category tint (`CategoryColor`) as a thin bar on its left edge: Look,
  Physics, Sound, Script, Screen, Camera and Light each have one. The same colour appears on the Add Part menu's group.
- **Play state.** While playing, a green frame around the World and Game views and the Play button turns into a red Stop
  with the word "Stop". This replaces the darkened window (`editor/main.cpp:6802`). Paused shows an amber frame.
- **Bigger hit targets** in the shelf, the tool pill and the top bar (at least the "Comfortable" density height).
- **Text first.** The top bar and the tool pill show words next to icons when there is room (the existing
  `PlanToolbar` drops words first when narrow, so nothing is cut off).

### 3.3 Icons, drawn in code

One icon set for the whole editor: `TbIcon` (`editor/EditorWidgets.*`) and `HierIcon` (`shared/HierarchyPanelModel.hpp`)
are merged into one enum drawn through the existing `Pen` template, so both toolkits draw the same shapes. The two old
drawers are deleted in the same PR (rule 19c). `CategoryGlyph` is replaced by the icon of the Part's group. No icon
font, no image files, no third-party icons (rule 19a). Kept as they are now: More, Plus, Move, Rotate (Turn), Scale (Size),
Global, Local, Snap, Frame, Search, Clear, Expand, Collapse, Sort, Folder, Grid, List, Star, Shapes, Steps, Spin, Bend,
Brush, Sparkle, Import, PanelLeft, and the 19 Hierarchy kinds. New ones:

| Icon | Drawing |
|---|---|
| Play | a filled triangle pointing right, rounded corners |
| Stop | a filled rounded square |
| Pause | two rounded bars |
| One Step | a small triangle and a bar to its right |
| Undo / Redo | a curved arrow turning left / right |
| Save | a tray with a down arrow into it |
| Saved | a tick inside a circle |
| Export | a box with an arrow leaving it upwards |
| Add | a plus inside a rounded square |
| Objects | three short rows, the lower two indented |
| Files | the existing Folder with a small page sticking out |
| Messages | a speech bubble with two lines |
| Problems | a triangle with an exclamation mark |
| Settings (panel) | three horizontal lines, each with a knob at a different place |
| Help | a question mark inside a circle |
| Pose | two line segments joined by a dot, the end one bent |
| Show / Hide | an open eye / an eye with a line through it |
| Lock | a padlock |
| Pin | a pushpin seen from the side |
| Show Only This | a dot inside a dashed circle |
| Layout | four tiles, one wider |
| Fold right | the PanelLeft drawing mirrored |
| 2D / 3D | a flat square / an outlined cube |
| Edit Screen | a phone outline with two short lines inside |
| Player | a circle head over a rounded body |
| Vehicle | a car side: a body with two circles |
| Look | a paint drop |
| Physics Body | a ball with a short down arrow under it |
| Collision Shape | a dashed square |
| Detection Zone | a dashed circle with a dot in the middle |
| Script | a page with three lines and a corner fold |
| Visual Script | two small blocks joined by a curve |
| Animation | three dots in a row, getting bigger (motion) |
| Terrain | two mountain peaks |
| Object Template | a small cube with a tick on one corner |
| Keyboard | a rounded rectangle with a row of small squares |

Each icon is a function of a centre, a size and a colour, so it is sharp at 100 % and 150 % (it draws lines and fills,
no bitmaps). The mark at the top left of the top bar is the existing app logo (`shared/AppIcon.hpp`: a ringed planet with
stars on a dark tile), drawn at bar height with the same shapes, not a cube.

### 3.4 What we stay away from (trade dress and names)

- Not Unity's arrangement as the default: Hierarchy left, Inspector right, Project at the bottom, Scene and Game tabs in
  the middle is exactly Unity's default. That becomes the "Original" preset; the default is the shelf and drawers.
- Not Unity's centred Play / Pause / Step trio, its tool strip at the top left of the scene view, its "Add Component"
  button at the bottom of the Inspector, or its play-mode tint of the whole editor.
- Not Unity's names in the UI: GameObject, Prefab, Inspector, Hierarchy, Rigidbody, Mesh Renderer, Cinemachine.
- Not Unreal's names: Blueprint (do not use it for Object Template), Details (panel), Chaos (physics), Content Browser.
- Not Godot's top-centre workspace switcher (2D / 3D / Script tabs in the title bar).
- Not a cube as the program mark (Unity's logo is a cube).
- A left icon strip exists in many programs (code editors, design tools); it is a common pattern, not one product's look.
  Our strip opens drawers for our own panels and uses our own icons.

## 4. Show only what fits the task

### 4.1 Contexts

The editor decides the context from the selection and the mode each frame. The rule is a small pure function in one new
header next to the existing models (`editor/EditorContext.hpp`, no ImGui, tested headless), and it reads the selection's
kind through the existing `HierKindWords` / `HierKindIcon` rules, so there is one classifier.

| Context | Tool pill in the World view | Settings panel shows |
|---|---|---|
| Nothing selected | Add, Zoom To (scene), 2D/3D | the scene: Sky and Light (the Lighting window's first sections), the scene's name; a short "Click an object, or press + to add one" line |
| A 3D object | Move, Turn, Size, Snap, Zoom To; World / Object axes in "..." | Show, Name, Tag; Position, Rotation & Size; each Part's basic fields; Add Part |
| A 2D sprite or tile map | Move, Turn, Size, Snap, Zoom To | as above with the Sprite Part first; Paint Tiles when a tile map |
| A light | Move, Turn, Zoom To | Light Part first (colour, brightness, kind), its shadows under More settings |
| A camera | Move, Turn, Zoom To, "Look through" (Align camera to view, exists) | Camera Part first, the Camera Director Parts under it |
| A character or player | Move, Turn, Pose, Zoom To | Character / controller Part first; Rig and IK actions in the Part's "..." |
| Screen editing (UI) | Move, Size, Snap, guides | the widget's Part first (text, image, button); anchors under More settings |
| Several selected | Move, Turn, Size, Snap, Zoom To, Group | the Parts they share; "Different on the selected objects" line (exists) |
| Shape editing (mesh edit mode) | the Modeling window's own bar (exists) | the shape tools of `ModelingEasy` |
| Playing | Pause, One Step, speed (exists); the tool pill dims | the Play-mode note (exists) above the same settings |
| A file selected in Files | none | Import settings (exists, `DrawImportSettings`) |

What disappears is only drawn less, never removed: every tool stays in the pill's "..." menu, in View, and in the
command search. Keys (W, E, R, X, F, Shift+I) work in every context as now.

### 4.2 The "More settings" rule

General rule only; the per-Part split is the component-names agent's job (their table sets `PropertyLevel` per field).

1. A Part shows its **Simple** fields; **Advanced** fields sit in one fold-out at the end of the card called
   **More settings**. **Hidden** fields are not drawn (old scenes still load them).
2. Aim for **at most 6 fields** shown before the fold-out. A field that most first games change (colour, picture, speed,
   volume, brightness) is Simple; a field you change only to fix or tune something (shadow bias, filter mode, tiling,
   damping curves) is Advanced.
3. A sub-option shows its own fields only when it is on (this is how Rim, Outline and Ground Shadow work today).
4. The fold-out remembers its state per Part type for this person (an `okay_settings.txt` line), so an expert opens it
   once.
5. One preference, **Edit > Editor Look > Show all settings**, opens every fold-out at once for advanced users.
6. A field whose value differs from its default shows a dot on the fold-out's title, so nothing changed is hidden away
   unseen.
7. The object header shows Show, Name and Tag. Layer, Fixed Object, Lock and Save as Object Template move to the header's "..."
   menu (Save for Reuse is also in the right-click menu, where it is today).
8. Buttons that act (shape operations, Material Save / Load, Add Physics) leave the field list: they go into the Part's
   "..." menu and, where it is a common task, into the quick actions row (section 6).

## 5. Menus

Item ids do not change; only labels and the place in the tree. Counts are first-level entries.

| New top menu | Entries | What is in it |
|---|---|---|
| File | 9 | New Scene > (2D, 3D), Open Scene..., Open Recent >, Save, Save As..., Examples >, Export Game... (Ctrl+B), More > (Save Project, New Project..., Open Project..., Update Project..., Bring In a Model..., Add Scene Into This One..., Autosave >), Quit |
| Edit | 10 | Undo, Redo, Cut, Copy, Paste, Duplicate, Delete, Select > (All, None), Find anything... (Ctrl+K), Editor Look > (Dark, Light, Look and spacing..., Show all settings) |
| Add (was GameObject) | 12 | Empty Object, Group, 3D Shape >, 2D >, Player >, Vehicle >, Light >, Camera >, Sound >, Effects >, Screen >, Object Template..., More > (Empty Object Inside, Make Many Copies..., Snap to Grid) |
| View | 8 | Panels > (Objects, Settings, Files, Messages, Problems, Game, More panels > the other 13), Layout >, Zoom To (F), Show Only This (Shift+I), Edit Screen, Show in View >, Saved Views >, Quality and Speed > |
| Tools (was View > Editors & Tools, Plugins) | 9 | Code Editor, Visual Script, Animation > (Animation, Animation States, Cutscenes), Characters > (Walkable Areas, Character Brain, Dialogue and Quests), Make > (Modeling, Picture Wrap, Sprite Painter), Screens > (Screen Editor, Screen Gallery, Screen Theme), Game Data > (Items Loot and Recipes, Weapons, Input Actions, Languages), Add-ons >, Connect Claude, Game Settings... |
| Help | 6 | Keyboard Shortcuts, Scripting Reference, Find anything..., Check for Updates..., Report a Problem..., About OkaySpace |

Six top menus stay six; the longest first level goes from 17 to 12, and the 41-entry View sub-tree becomes two short
menus.

Where each moved item went:

| Was | Now |
|---|---|
| GameObject (top menu) | Add (same items, new names); also the shelf's + button and the World view right-click (exists) |
| Plugins (top menu) | Tools > Add-ons (same host-drawn slot `plugins`) |
| View > Editors & Tools | Tools (grouped) |
| View > Automation Link | Tools > Connect Claude |
| Edit > Project Settings | Tools > Game Settings (and the Settings panel's "..." when nothing is selected) |
| Edit > Dark Mode, Light Mode, Appearance | Edit > Editor Look > |
| Edit > Select All, Deselect | Edit > Select > |
| File > Save Project, New Project, Open Project Folder, Project Upgrade, Import Model, Merge Scene, Autosave | File > More > (Bring In a Model is also a button in the Files drawer) |
| File > Build Settings | File > Export Game... (the Export button opens the same window) |
| File > New 2D Scene, New 3D Scene | File > New Scene > |
| GameObject > Create Empty Child, Array Duplicate, Snap to Grid | Add > More > (and the object right-click menu, where they are today) |
| View > Panels (19) | View > Panels: 6 common ones, More panels > the rest |

Every command is also in **Find anything** (Ctrl+K): it lists every menu entry from `MenuBarModel.hpp` with its path,
every Part from Add Part, every tool window, every built-in layout, and the modeling commands (the existing `ModelCmd`
list), and finds them by the shown word or the old word ("Inspector", "Rigidbody", "prefab"). Greyed entries show their
reason, as in the menus. Inside the Modeling window, Ctrl+K still opens the modeling list first (as now).

## 6. Common tasks and clicks

"Today" is counted from the code (menus, buttons, the default layout), not timed with a person. "After" is the plan.
Typing and dragging are named, not counted as clicks. The table goes into the editor as data with a test, the way
`ModelingEasy.hpp` keeps its click-count table, so a later change that adds a click fails the test.

| # | Task | Today | Clicks | After | Clicks |
|---|---|---|---|---|---|
| 1 | Add a cube | GameObject > 3D Object > Cube | 3 | + (shelf) > Cube in the quick row | 2 |
| 2 | Move it | pick Move (or W), drag | 1 + drag | Move is already on for a 3D object; drag | drag |
| 3 | Colour it | scroll the Inspector to Mesh Renderer, click Color, pick | 2 + scroll | click the colour at the top of Look, pick | 2 |
| 4 | Put a picture on it | Texture "..." > OS dialog > pick > Open | 4 | drag the picture from Files onto the object, or Look > Picture > pick from the list | drag, or 2 |
| 5 | Add a character | GameObject > Player > pick one | 3 | + > Player in the quick row | 2 |
| 6 | Make it fall | Add Component > Physics > Rigidbody3D, Add Component > Physics > Box Collider (or scroll to "Add Physics") | 6 (or 1 + scroll) | quick action "Make it fall" under the header | 1 |
| 7 | Make it controllable | Add Component > (controllers) > Player Controller | 3 | quick action "Control with keys" | 1 |
| 8 | Add a light | GameObject > Light > Point | 3 | + > Light in the quick row | 2 |
| 9 | Press Play | Play | 1 | Play | 1 |
| 10 | Save | File > Save Scene (or Ctrl+S) | 2 | Save in the top bar (or Ctrl+S) | 1 |
| 11 | Undo | Edit > Undo (or Ctrl+Z) | 2 | Undo arrow in the top bar (or Ctrl+Z) | 1 |
| 12 | Find a setting ("shadows") | open the right Inspector card, scroll, maybe open the Lighting window | 3+ | Ctrl+K or the Find box, type "shadows", pick | 1 + typing |
| 13 | Export the game | Build > Build | 2 | Export > Export | 2 |
| 14 | Add a sound to an object | Add Component > Audio > Audio Source, then pick the clip | 4+ | drag the sound from Files onto the object (makes a Sound Player) | drag |
| 15 | Add a script | Add Component > Scripts > New Script > name > OK | 5 | quick action "Add Script" > name > OK | 3 |
| 16 | Change the sky | View > Panels > Lighting, open Environment | 3+ | click empty space in the World view; the Settings panel shows Sky and Light | 1 |
| 17 | Rename an object | double-click (or F2) | 2 | double-click (or F2) | 2 |
| 18 | Copy an object | Ctrl+D (or Edit > Duplicate) | 2 | Ctrl+D (or right-click > Duplicate) | 2 |
| 19 | See the whole scene panel when it is folded | n/a (bottom panels are always open) | - | click Objects or Files on the shelf | 1 |
| 20 | Look at the object | F, or Frame on the toolbar | 1 | F, or Zoom To in the pill | 1 |

The quick row in the Add drawer is the six most used creators (Cube, Sprite, Player, Light, Camera, Text) followed by the
full category list; it reuses the creators the menus already call (`DrawCreateSlot`, `SceneAddMenu.hpp`). Quick actions
under the object header are the existing actions shown as buttons when they fit the selection: "Add Physics (Rigidbody +
Box)" (exists at `editor/main.cpp:24373`) becomes "Make it fall"; controllers already get a body when added
(`:7943`). Task 4 and 14: whether dropping a picture or a sound on an object in the World view works today was not checked
in a running editor; the build step checks first and adds it only if it is missing.

## 7. Tooltips

The rule (checked by a test over the shared table and every menu entry):

1. Plain English. Say **what it does**, then **when you would use it**, if that is not obvious.
2. Under about **20 words**. One or two short sentences. No line breaks except before a shortcut.
3. No words from the banned list (`kVsProgrammingWords` in `editor/VisualScriptGlossary.hpp`), unless the row is on its
   allow-list with a reason; the check function is shared, not copied.
4. Start with a verb or "A ..." / "The ...". No "This button ...", no "Click here".
5. The shortcut goes at the end in brackets: "Bring the view to the selected object (F)".
6. A greyed item says **why** and **what to do** ("Select an object first."), as `MenuBarModel` already does.
7. The old name at the end for people who know it: "(also called Inspector)". Not counted in the 20 words.
8. No product names (Unity, Unreal, Mixamo ...) in tooltips of our own features; a compatibility note that names an
   outside tool ("export FBX from your modelling program") says what the file is, not whose program.

Where they come from: the shared display-name table (component-names branch) for every term, Part and field; each menu
entry's `tip` in `MenuBarModel.hpp` for command sentences; `FieldTip` shows a field's tip as now. The 1,401 hand-written
`SetTooltip` calls in `editor/main.cpp` are moved to table rows as each area is touched; a dup check stops a tooltip
sentence from being written twice.

## 8. Build order

Each PR merges alone and leaves the editor working. Planned around two pieces of open work:

- the dock-fix branches (`claude/dock-tabs-fix-*`, `claude/dock-tabs-2`) change `okayui/src/OkayUIDock*.cpp` and
  `okayui/src/OkayUI_Tabs.cpp`. PRs 1 to 3 do not touch those files. PR 4 (fold-to-strip drawers) waits for them to merge
  and then builds on what they leave;
- another session is fixing the editor's text drawing at 150 %. No PR here changes font sizes, text measuring or
  `okayui/src/OkayUIText.cpp` / `OkayUI_FontAtlas.cpp`; widths are taken from `CalcTextSize`. Picture tests are taken at
  100 % and 150 % once that fix is on `main`.

| PR | What | Files | Tests | Waits for |
|---|---|---|---|---|
| 1. Words and tooltips | Editor words added to the shared table; new labels in the menus, Hierarchy menus, panel titles (`Objects###Hierarchy`, `Settings###Inspector`, `Files###Project`, `Messages###Console`, `World###Scene`), toolbar tips; the plain-words check made shared and run over menus and the table; trademark labels renamed (section 10) | the component-names table file, `editor/MenuBarModel.hpp`, `editor/HierarchyContextModel.hpp`, `editor/VisualScriptGlossary.hpp` (check moved to a shared header if both need it), the panel `Begin` calls and `BuildLayoutPreset` in `editor/main.cpp`, `docs/editor/editor_menus.md` | `menu_bar_model` (every entry has a tip under 20 words with no banned word; ids unchanged), a new `editor_words` test (every row: shown word, tip, also-called), a layout test that loads an old `imgui.ini` with "Hierarchy" and finds the window in the same place under its new title | the component-names table being on `main` (or both land in one PR by agreement) |
| 2. Menus and Find anything | The new top menus (File, Edit, Add, View, Tools, Help) and the More submenus; the editor-wide command search grown from the modeling palette | `editor/MenuBarModel.hpp`, `editor/MenuEntriesUI.hpp`, `editor/main.cpp` (`DrawMainMenus`, `RunMenuAction`, the `ModelCmd` palette drawer), a pure model for the search beside `MenuBarModel.hpp` | `menu_bar_model` "nothing lost" check extended to the new tree (every old id still reachable), a search model test (finds by shown word and old word, greyed reasons, ranking), automation op list unchanged | PR 1 |
| 3. Icons and top bar | One icon set (merge of `TbIcon` and `HierIcon`, the old drawers deleted), the new icons, the one-row top bar (Undo / Redo, Saved, Export, Play at the right), status bar trimmed, the play frame instead of the tint | `editor/EditorWidgets.*`, `shared/HierarchyPanelModel.hpp` (icons moved out), `editor/main.cpp` (`DrawMenuAndToolbar`, `DrawStatusBar`, `HierKindIcon`), `okayui/screens/OkayUIEditorPanels.cpp` if it draws icons | picture tests in `tests/` (one golden per icon on OkayUI's software backend, small), `hierarchy_row_model`, `editor` selftest | PR 1 |
| 4. Layout: shelf and drawers | The new Default preset, "Original" preset (the old Default), the shelf strip, drawers that fold to the strip and can be pinned, Settings folding to the right edge, panel cards and gaps in Graphite | `editor/EditorTabs.hpp`, `editor/EditorLayoutMath.hpp` (drawer state in `ViewPrefs`), `editor/main.cpp` (`BuildLayoutPreset`, `DrawDockSpace`), `okayui/src/OkayUI_Design.cpp` (Graphite tokens); the dock files only if the dock-fix branches left no way to do it from the editor side | `editor_layout` (drawer state round trip, old settings files), `editor_tabs` (preset names, "Original"), `okayui_design` (Graphite still readable, contrast), a picture test of the default layout in `tests/` | the dock-fix branches merged; PR 3 for the shelf icons |
| 5. Context and More settings (BUILT 2026-11-29 on `claude/editor-context-1`; see "Step 5 status" below) | `EditorContext.hpp` (what the pill and the Settings panel show), the context tool pill in the World view, Settings with nothing selected showing Sky and Light, object header slimmed, the More settings fold-out reading `PropertyLevel`, Show all settings, the changed-value dot | new `editor/EditorContext.hpp`, `editor/main.cpp` (`DrawViewport` tool list, `DrawInspector` header, `CompHeader`), `editor/InspectorPanel.*` (the fold-out, shared by every card), `editor/EditorLayoutMath.hpp` (`ViewPrefs` keys) | a new `editor_context` test (each context in section 4.1: which tools and sections), `inspector_model` (fold-out state, show-all, changed dot), `editor` selftest | PR 1; the component-names table's `PropertyLevel` values (the fold-out works with whatever is set; Advanced is the default so nothing vanishes) |
| 6. Common tasks | Quick Add row, quick actions ("Make it fall", "Control with keys", "Add Script"), drop a picture or sound on an object, the click-count table as data with its test | `editor/SceneAddMenu.hpp`, `editor/InspectorModel.*` (drop rules), `editor/main.cpp` (header quick actions), a data header for the click table (beside `ModelingEasy.hpp`'s pattern, or shared with it) | a click-count test (section 6 table: no task gets more clicks), drop rule tests in `inspector_model`, `scene_add_menu` | PRs 2, 4 and 5 |

Step 5 status (2026-11-29). Done: `editor/EditorContext.hpp` with test `editor_context` (every row of 4.1); the tool row shows the
tools that fit and lists the rest under "More tools" in the "..." button (Look through added as a tool; the row dims while
playing); Object Settings with nothing selected shows the scene name, the hint and Sky and Light (`DrawSkyAndLightSection`, shared
with the Lighting window); the object header shows Show, Name, Tag and a "..." button for Layer, Fixed Object, Lock and Save as
Object Template; the fold-out reads `PropertyLevel` (built on 15.2.12), is named "More settings", has a "Show all settings" switch
(`ViewPrefs::showAllSettings`, key `showallsettings`, new key only) and the changed-value dot (field and closed title). Left: the Add
and Group tools and the guides button are decided by the model but not drawn yet; Part-first ordering of cards for a light, camera,
sprite, character and widget (the model lists it; the cards are still in component order); the Edit > Editor Look > Show all
settings menu item (menus are step 2; the switch is a checkbox in Object Settings meanwhile); moving the Part's action buttons
(shape operations, Material Save / Load, Add Physics) into the Part's "..." menu; the Files selection path and the shape-editing
context are not routed through the model (the Scene view's mesh edit mode uses the same Move, Turn and Size gizmos, so its row is kept).

The `editor/main.cpp` split (15.10) is not part of this; each PR moves only what it changes, into the files named.

Status of PR 3 (2026-11-29, written; the editor main.cpp was not compiled yet, see the PR text): done: the one icon set (`shared/EditorIcons.hpp`, 85 icons, one drawer through a pen for both toolkits; `TbIcon`, `DrawTbIcon`, `HierIcon` and `HierDrawIcon` deleted, every caller moved; test `editor_icons`); the one-row top bar (Layout, Undo / Redo, Saved / Not saved, Export Game, Pause, Step and a large Play / Stop at the right; the version, mode and FPS readout left to the status bar); the status bar trimmed to the project and scene, a failed save, Problems, warnings and errors, objects, FPS and version; the green (paused: amber) frame round the World and Game views instead of the old whole-window frame. Not done: the logo at the top left and the project / scene name menu, the "Find anything" box (PR 2), the golden-picture test per icon, `CategoryGlyph` replaced by the Part group icon (needs the inspector files, step 5), the Fold-to-strip drawers (PR 4).

## 9. Compatibility checklist

| Must still work | How it is kept | How it is tested |
|---|---|---|
| Old projects and scenes | Component type names, record names, property names and file keys are not touched | Load every scene under `examples/` before and after each PR, write them back, compare the text (no change); existing `project_save`, `inspector_model` |
| Layouts saved by the old editor (`imgui.ini`) | Windows keep their ids (`###Hierarchy` ...); a title without `###` in an old file is renamed in place with `DockLayout::Rename` on load | A test with a saved old `imgui.ini` fixture: every panel comes back in the same leaf and size; `okayui_dockaware` |
| Saved named layouts and `layoutpreset` | Preset numbers keep their meaning; "Original" is added at the end; the person's last layout is restored as now | `editor_tabs`, `editor_layout` (old `okay_settings.txt` lines) |
| `okay_settings.txt` keys | Only new keys are added (drawer state, show-all, fold-outs); old ones read as before | `editor_layout` `ViewPrefs` round trip with an old file |
| Keyboard shortcuts | `menubar::key` and `KnownShortcuts` unchanged; Ctrl+K added once, inside the Modeling window it keeps its meaning | `menu_bar_model` (shown keys are real keys, once per menu) |
| Plugins | The Plugins slot keeps its id and drawing, now under Tools > Add-ons; `on_menu()`, panels and the plugin API unchanged | Load the sample plugins (`CleanupNames.okay` ...) in the selftest and run their menu entry by id |
| Scripts and agents that name menu items | Automation ops are keyed by id (`op.<id>`), which do not change; the op summary shows the new label and path | Dump the op list before and after: same ids, nothing missing |
| Docs that name menu paths ("View > Editors & Tools > Navigation") | Internal docs updated in PR 2 (about 25 lines) | `grep` for the old paths in `docs/` in PR 2 |
| Every command reachable | Menus, More submenus, right-click menus and Find anything | `menu_bar_model` "nothing lost" over the new tree |
| Advanced users | Show all settings, every tool in the pill's "..." and in View, every old word found by search | `editor_context`, `inspector_model` |
| Windows build (rule 21a) | No `<mutex>` / `<thread>` in any header; pure models only | Windows cross-compile on the PR |

## 10. Possible IP conflicts

Found in the current editor, all display text (the C++ type names and scene keys are frozen and are not shown after the
rename):

| What | Where | Risk | Plan |
|---|---|---|---|
| "Cinemachine", "Cinemachine Brain" (a Unity product name) | `editor/MenuBarModel.hpp:220`, `editor/main.cpp:6622, 6628, 6649, 6659`, the Camera Brain card `:32508` | trademark | Shown as "Camera Director"; the C++ type `CinemachineBrain` (`engine/include/okay/Components/CinemachineBrain.hpp`) and its scene key stay (frozen). Renaming the type is a separate decision |
| "Destructible (Chaos)" (Chaos is Unreal's physics name) | `editor/main.cpp:25917` | trademark | Shown as "Breakable" (component-names table) |
| "Grid Inventory (DayZ/Unturned)", "Unturned layout", "Unturned Inventory", "the Unturned screen" (game names) | `editor/main.cpp:5755, 29060, 29075, 29136` | trademark | Shown as "Grid Inventory", "Backpack layout" |
| "Structure Builder (Rust-style)" (a game name) | `editor/main.cpp:28321` | trademark | Shown as "Structure Builder" |
| "Mixamo", "Blender's ...", "World Machine / Gaea / Photoshop" in tips | `editor/main.cpp:7686, 7938, 17360, 17539, 17937, 21682, 21791, 22285, 22766, 24494, 27360` | low: names used to say which files work (nominative use) | Kept where they say which files can be imported; removed where they name another program's feature as ours ("Blender's Blocks remesh") |
| Unity's default layout, "GameObject", "Prefab", "Inspector", "Hierarchy", "Rigidbody" as UI words | section 1.3, 2 | trade dress / look-alike, not a registered right we know of | Replaced by our layout and words (sections 2 and 3) |
| "Blueprint" | not used | Unreal's term | Do not use it for Object Template |

New design in this note: written from the owner's request and from the editor's own code; no layout, icon, text or name
copied from another product. The icons are simple shapes drawn in code. Left icon strips and bottom-centre tool bars are
common patterns, not one product's dress; no conflict found in them.

## 11. Decisions for the owner (each with the default the build steps use)

| Question | Default used |
|---|---|
| Word for Prefab | **Object Template** (decided by the owner, 2026-11-29). |
| Word for Component | **Part**, Add Component becomes **Add Part** (decided by the owner, 2026-11-29). |
| Word for the Inspector | **Object Settings** (decided by the owner, 2026-11-29). Project Settings: **Game Settings** (default, not decided). |
| Word for the Hierarchy, GameObject, Transform, Assets, Console, Static | **Objects**, **Object**, **Position, Rotation & Size**, **Files**, **Messages**, **Fixed Object** (decided by the owner, 2026-11-29). |
| Word for the Scene view | **World**; the file stays "Scene". Other choice: keep "Scene". |
| Word for Build | **Export Game** (decided by the owner, 2026-11-29). |
| New default layout for people who already use the editor | Their saved arrangement is kept; the new layout is what Reset Layout and new installs get. The old one is the "Original" preset. |
| One look for everyone, or a beginner / expert switch | One look with fold-outs that remember, plus **Show all settings** for experts. No second UI (rule 19d). |
| Product names in tips (Mixamo, Blender) | Kept only where they say which files can be imported. |
