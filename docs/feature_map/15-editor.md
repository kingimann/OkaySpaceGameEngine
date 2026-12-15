# 15. Editor (OkayEditor, OkayPlugins)

The OkayEngine editor (Dear ImGui on SDL): docked panels, Scene and Game views, Inspector, Project panel, many tool windows, Play mode and Build Game. About 65k lines in `editor/`, of which `editor/main.cpp` is still about 45k; the split-out panel files hold the rest.
Only the headless logic (`EditorState`, tabs, game fiber, script text, graph model) has unit tests; the drawing code is checked by the CI `--selftest` run and by hand.
Line ranges for `editor/main.cpp` are approximate (as of 2026-11-08) and move whenever the file is edited. (The animation windows used to be reserved for Grok's sessions; Grok no longer writes code since 2026-11-24, rule 24d.) PR #577 (a Cursor session, merged for 2.851.0) redesigned the Visual Script and Script Editor layouts and gave the whole editor a roomier layout; it edited `editor/main.cpp`, `editor/VisualScriptEditor.hpp`, `editor/ConsolePanel.cpp` and `editor/vendor/TextEditor.*` and added `editor/VsCanvasTools.hpp` (14.1.9, 13.5, 15.9.7). Draft PR #584 (updater restart after install, from the same kind of session) touches `editor/main.cpp`, `launcher/main.cpp` and adds `shared/AppRestart.hpp`; it is not on main.
Redesign plan (2026-11-29, owner: simpler, plain words, our own look, nothing taken away): `docs/design/editor_redesign.md` (inventory, word list, layout, contexts, menus, click counts, build order in six PRs). Not built yet.

## 15. Editor (OkayEditor, OkayPlugins)

### 15.1 Hierarchy
- **System:** Editor
- **What:** The tree of every object in the scene with search, drag and drop re-parenting, rename, and a large right-click menu.
- **Parts:**
  - 15.1.1 Tree, search and selection - `editor/main.cpp` (`DrawHierarchy` ~17259-18391) - rows with icons, expand and collapse, multi-select, flat search list that matches name or type ("camera", "light", "ui"); the eye, padlock, component letters and problems dot are drawn by the shared `shared/HierarchyPanelModel.hpp` code and sized for the UI scale (`HierMetrics`, tested in `editor_layout`; audit `docs/editor/editor_ui_audit.md`)
  - 15.1.2 Object context menu - `editor/HierarchyContextModel.hpp` (what is in it and when it is greyed out, tested), `editor/main.cpp` (`HierRowAction`) - Copy, Cut, Paste, Paste as Child, Rename, Duplicate and Delete (with counts: "Delete 3 Objects"), Delete Children, Create Empty Child, Create Child (every Create category), Create Parent or Group, Parent To, Unparent, Order, Select (children, below, parent, siblings, same name, same type), Expand and Collapse All Below, Activate, Lock, Focus, Isolate, Transform resets, Add Component (opens the Inspector's browser), Prefab, Save As Prefab, Copy Name or Path; greyed items say why (`docs/editor/editor_menus.md`)
  - 15.1.3 Empty-space context menu and [+] popup - `editor/HierarchyContextModel.hpp`, `editor/main.cpp` (`HierEmptyAction`) - Create Empty and the same Create categories as GameObject (2D, 3D, Player, Light, Camera, Audio, Effects, UI), Paste, Select All, Deselect, Expand/Collapse All, Sort A-Z
  - 15.1.4 Rig and character entries - `editor/main.cpp` (`HierModelToolsSlot`) - Rig & IK submenu: Use Built-in Animations, Map Humanoid Bones, Rig Model (Humanoid), Add IK Target, on objects that can be a model or a character
  - 15.1.5 Scene merge drops - `editor/main.cpp` - drop a `.okayscene` on the Hierarchy to merge it into the open scene
  - 15.1.6 Filtered search - `editor/main.cpp`, `editor/InspectorModel.*` (`HierFilter`) - words must all match (name, tag or kind word); `t:tag`, `c:component`, `l:layer`, `is:off|locked|static|prefab`, `-word` to exclude, and `Parent/Child` path search (`Scene::FindAllByPath`)
  - 15.1.7 Drag and drop - `editor/main.cpp`, `editor/InspectorModel.*` - reparent and reorder by dropping on the middle (child) or top or bottom edge (before or after) of a row, with a drop indicator; multi-selection moves together; prefabs, models and pictures from the Project panel can be dropped on a row or on empty space (one undo step each)
  - 15.1.8 Eye and lock toggles - `editor/main.cpp` (`HierEye`, `HierLock`) - per-row active (eye) and lock buttons at the row's right edge
- **Code:** `editor/main.cpp` (`DrawHierarchy`), `editor/EditorState.*`
- **API:** menu View > Panels > Hierarchy; shortcuts for rename, duplicate, delete, focus
- **Editor:** Hierarchy panel
- **Docs:** `docs/editor/editor.md` (Editor quality-of-life, Hierarchy right-click), `docs/editor/editor_menus.md` (the menus, what was there before and where it went)
- **Tests:** `editor` (selftest), `hierarchy_context_model` (the menu lists, enable rules, reasons, plural labels; no ImGui)
- **Status:** Works - used by every session; the GUI is not unit-tested; the undo menu entries, shortcuts and History panel are compiled but not run (`docs/editor/editor_undo.md`: "The GUI was not run for this change"); the filter and drop rules are tested headless (`inspector_model`)
- **Open:** polish (carried from the earlier map); #575 (scene hierarchy, search and validation) is engine-side (hierarchy-aware active state, FindByPath, Validate); the Hierarchy search calls `FindAllByPath` for `Parent/Child` paths, and the panel still does not call `Validate`; a pinned-object feature named in the old A-Z index is not found by name in the Hierarchy code
- **Related:** 15.2, 1.3, 1.6, 21
- **Words:** Hierarchy, hierarchy panel, pin (Hierarchy), scene tree, parenting, drag to parent, group, prefab save, order, sort, search, filter
- **Seen as:** an object is missing from the tree; dragging does not re-parent; the context menu lacks an entry; the search shows nothing; selection jumps
- **Ask me like:** "work on 15.1.1, hide and lock toggles in the Hierarchy"; "Paste as Child puts the object at the wrong place"

### 15.2 Inspector, Add Component menu, Character Model panel
- **System:** Editor
- **What:** The panel that edits the selected object: name, tag, static flag, and one collapsible card per component, an Add Component menu with search, and the character model setup panel.
- **Parts:**
  - 15.2.1 Inspector shell - `editor/main.cpp` (`DrawInspector` ~27452-37264) - object header, per-component cards, enable checkbox, Remove, multi-edit
  - 15.2.2 Component headers and tints - `editor/ActionsEditor.cpp` (`CompHeader`), `editor/EditorWidgets.*` - category tint and icon per component, accent colour, icon and search buttons
  - 15.2.3 Add Part menu (was Add Component) - `editor/main.cpp` (~35300) - 14 groups from the display names table (Shapes & Looks, Lights & Camera, Physics, Characters & Movement, Animation, Sound, Effects & Weather, World & Terrain, Screen & Menus (UI), Game Rules (No-Code), Items, Stats & Quests, Online Play, Scripts, Tools & Advanced) plus Recent; rows show the plain name with the description as tooltip; search matches every word against the new and the old names ("rigidbody" finds Physics Body); Scripts lists project `.okay` files and New Script
  - 15.2.4 Component inspectors in main - `editor/main.cpp` - about 175 component headers by name (Sprite Renderer ~28032, Mesh Renderer ~28259, Character ~29603, Camera ~30006, controllers ~33446-34050, UI widgets ~34698-36498, Script ~31140, Visual Script ~28850)
  - 15.2.5 Inspectors in their own files - `editor/NavigationWindow.*`, `editor/BehaviorTreeWindow.*`, `editor/DialogueWindow.*`, `editor/SplineTools.*`, `editor/UIInspectorLayout.*`, `editor/UIInspectorOverlay.*` - split-out inspector bodies called from the main loop
  - 15.2.6 Character Model panel - `editor/main.cpp` (`CharacterModelPanel` ~7269-7390, auto-rig ~7391-7642) - swap model by drag and drop, Rig Model onto the humanoid skeleton
  - 15.2.7 Shared pickers and fields - `editor/main.cpp` (~24195-25415) - object, asset, variable and tag pickers, key bind combo, tween preview, particle gradient and curve editors
  - 15.2.8 Reference fields - `editor/InspectorPanel.*` (`AssetField`, `ObjectField`, ObjectRef properties) - drag and drop, picker and clear for asset and object references
  - 15.2.9 Component menu: Copy Values, Paste Values, Reset - `editor/InspectorPanel.*` - per-component rows in the header menu
  - 15.2.10 Prefab override UI - `editor/InspectorPanel.*`, `editor/PrefabEdit.*` (logic in `PrefabTools`) - read the differences of an instance, Revert and Apply per property or whole, with undo and updating the other instances (21.4)
  - 15.2.12 Plain names, Basic and Advanced - `editor/InspectorPanel.*` (`PartHeaderTitle`, `PartBodyGate`, `AdvancedToggle`), `editor/InspectorModel.*` (`SplitFields`, `SplitsHandWrittenPanel`, `AdvancedOpenState`), words from `Scene/DisplayNames` (1.19.7) - every component header shows the plain name with the description, an example and the technical name as its tooltip (`displaynames::HeaderTitle`: a header that names this object keeps it, "Script (Door)", "Actions: Open gate", "Hit reaction (upper body)"; the transform section reads "Position, Rotation & Size"); every literal header in `main.cpp` has a table row (test `display_names`); registry-drawn fields use the plain labels and tooltips; Basic settings stay visible and the rest sit in an "Advanced" section that starts closed and is remembered per part type in the settings file (`advopen.<Type>`); guide `docs/editor/component_names.md`; a part with a hand-written panel and Basic settings in the table shows its Basic settings and keeps the whole hand-written panel under Advanced; "Show technical names" next to Lock Inspector (`technicalnames`, off by default)
  - 15.2.11 Play-mode note - `editor/InspectorPanel.cpp` (`DrawPlayModeNote`) - while playing, the Inspector says changes made there are not saved
- **Code:** `editor/main.cpp`, `editor/EditorWidgets.*`, `editor/UIInspectorLayout.*`, `editor/UIInspectorOverlay.*`
- **API:** View > Panels > Inspector; Add Component button under the component list
- **Editor:** Inspector panel
- **Docs:** `docs/editor/editor.md` (Add Component, Component headers), `docs/editor/editor_ui_audit.md` (the Inspector toggles and the Add Part browser at 125% and 150%)
- **Tests:** `editor` (selftest), `char_editor_parts` (editor-built part rig of a Character)
- **Status:** Works - one header per component type exists; the 9.8k-line function is the biggest part of `main.cpp`; the editor-wide undo hooks that watch Inspector fields (`WatchEditUndo`) are compiled but not run in the GUI (`docs/editor/editor_undo.md`); the model behind them is tested headless
- **Open:** polish (carried from the earlier map); `DrawInspector` is one 9.8k-line function (a splitting candidate, 15.10); values edited during Play are discarded when Play stops, on purpose (the Inspector shows a note, `DrawPlayModeNote`); keeping them is a planned feature (area 34); prefab overrides are shown and edited in the Inspector header, per property and in the Hierarchy (area 21)
- **Related:** 15.10, 12.10, 13.4, 14.1, 21, 34
- **Words:** Inspector, Object Settings, Add Component, Add Part, Part, component header, enable checkbox, Remove Component, tag, static, Fixed Object, Character Model panel, Rig Model, script fields, component search, plain names, Advanced section, Show technical names, Physics Body (Rigidbody), Sound Player (Audio Source), Detection Zone (Trigger Zone)
- **Seen as:** a component has no card or a field is missing; Add Component search cannot find a component; values reset after editing; the Inspector is slow with many components
- **Ask me like:** "work on 15.2.4, add Foot IK weights to the Inspector"; "Add Component should show recently used components"

### 15.3 Scene and Game views, gizmos, spline tools
- **System:** Editor
- **What:** The two views of the world: the Scene view (2D and 3D editing, selection, gizmos, overlays) and the Game view (what the player sees, with resolution and phone presets), plus the spline editing overlay.
- **Parts:**
  - 15.3.1 Scene view shell and toolbar - `editor/main.cpp` (`DrawViewport` ~41508-42171) - 2D/3D switch, UI-only toggle, tool icons, global/local, snap, frame selected, isolate, "..." menu, Overlays menu
  - 15.3.2 2D scene drawing - `editor/SceneViews.cpp` (`DrawScene2D`) - sprites, tilemaps, colliders, selection in 2D
  - 15.3.3 3D scene drawing - `editor/SceneViews.cpp` (`DrawScene3D`) - mesh rendering through the editor camera, selection, picking
  - 15.3.4 Transform gizmo - `editor/SceneViews.cpp` (`DrawScene3D`) - Move, Rotate, Scale axis handles, vertex snapping with V
  - 15.3.5 Collider and terrain tools in the view - `editor/main.cpp` (~40947 collider face handles, ~40105 terrain sculpt brush, ~40157 mesh edit mode)
  - 15.3.6 View axis gizmo and camera bookmarks - `editor/SceneViews.cpp`, `editor/main.cpp` - top-right axis tips snap the view; View > Appearance > Camera Bookmarks
  - 15.3.7 Scene overlays - `editor/main.cpp`, `editor/NavigationWindow.*` - colliders, physics debug, skeletons, navmesh polygons and agent paths
  - 15.3.8 Spline tools - `editor/SplineTools.*` - draw every spline, edit points and handles, insert, delete, snap to ground; inspectors for spline, follower, spline mesh, instancer, line and trail; GameObject > Effects > Spline
  - 15.3.9 Game view - `editor/main.cpp` (`DrawGameView` ~42926-43174) - runs the game image, Resolution presets, Safe area, Stats overlay, Capture mouse, Physics toggle; the toolbar uses the shared dropdown (chevron inside the box, `shared/ImGuiDropdown.hpp`, same as the launcher) and on / off switches with a visible tick (`ToggleChip` in `editor/EditorWidgets.*`), and moves switches that do not fit into a "..." menu (`PlanToolbar`)
  - 15.3.10 Mobile emulator and shared game resolution - `editor/main.cpp` (~41398-41507, ~42845-42925) - phone and tablet frames shared by Game view and UI editing
  - 15.3.11 Play mode - `editor/EditorState.*`, `editor/main.cpp` - Play snapshots the scene and Stop restores it; mouse capture rules; Error Pause
  - 15.3.12 Orthographic views - `editor/LevelTools.*` - View options > Perspective / Orthographic and Top, Bottom, Front, Back, Right, Left (numpad 7, 1, 3 with Ctrl for the opposite, numpad 5 switches projection); a true orthographic projection of the Scene view, zoomed with the wheel; a label names the view
  - 15.3.13 Scene view right-click "add here" menu - `editor/SceneAddMenu.hpp` (click versus drag, where the object goes, menu groups, search; tested), `editor/SceneViews.cpp` (`SceneAddMenuTick`, `SceneAddRun`, `SceneAddPlace`, and the shared `Add*Object` creators that `DrawCreateSlot` also uses) - a right-click (not a drag) opens a menu at the cursor with the Hierarchy create groups, Prefabs, a search box, and Focus, Rename, Duplicate, Copy, Paste Here, Delete for the object under the cursor; the new object lands on the surface under the cursor, else the ground, else 10 m in front of the camera (the clicked point in 2D), snapped when Snap is on, and is selected; one undo step (`docs/editor/scene_right_click_add.md`)
  - 15.3.14 Light and camera gizmos - `editor/SceneGizmos.hpp` (shapes, handles, icon size and picking; tested), `editor/SceneViews.cpp` (`DrawScene3D`: the camera and light blocks, "Light and camera handles", the icon pick in click-select) - every camera shows its real view frustum (perspective or orthographic box, far plane drawn at most 25 m out, an up triangle); every light shows its shape in its own colour (point range sphere with the outline facing you, spot outer and inner cone, directional arrow and rays, area panel with its facing arrow), lines and icons drawn over the rendered meshes; selected lights and cameras get dots to drag range, spot angle and inner edge, area width and height, camera FOV or orthographic size, near and far, each one undo step with the value shown while dragging; icons scale with distance and a click on one selects it; the Camera Preview inset also shows orthographic cameras
- **Code:** `editor/main.cpp`, `editor/SplineTools.*`, `editor/NavigationWindow.*`, `editor/EditorState.*`, `editor/UIPreviewPainter.*`, `editor/SceneGizmos.hpp`
- **API:** View > Panels > Game; Scene toolbar; GameObject > Effects > Spline
- **Editor:** Scene panel, Game panel, UI panel (12.10)
- **Docs:** `docs/editor/editor.md` (Scene & Game view extras), `docs/engine/splines.md`, `docs/platform/web_mobile.md`, `docs/editor/scene_right_click_add.md`
- **Tests:** `editor` (selftest, play and stop in `EditorState`), `splines` (engine side), `scene_add_menu` (15.3.13: no ImGui), `scene_gizmos` (15.3.14: no ImGui)
- **Status:** Works - used daily; only the non-GUI play and snapshot logic is tested
- **Open:** world-space canvases show only in the Game view (12.6); Scene view 3D render does a GPU-to-CPU readback each frame (the code comments call it the biggest per-frame cost); live editing during Play is planned (area 34)
- **Related:** 15.9, 12.10, 2.1, 2.7, 6.5
- **Words:** Scene view, Game view, gizmo, move rotate scale, snap, frame selected, 2D 3D toggle, view cube, axis gizmo, Play, Stop, Capture mouse, resolution, Stats overlay, spline editing, collider handles, orthographic, top view, front view, side view, numpad view, measure tool, light gizmo, camera frustum, spot cone handle, light range handle, camera icon, light icon
- **Seen as:** gizmo handles are hard to hit or move the wrong axis; the Game view differs from the built game; Play does not restore the scene; the mouse is stuck in Play; low FPS in the editor
- **Ask me like:** "work on 15.3.4, a pivot-to-centre toggle for the gizmo"; "the Game view stats overlay is wrong"

### 15.4 Project panel and asset manager
- **System:** Project Panel - The editor's file browser for the project's assets.
  Home: `editor/ProjectPanelUI.cpp`, `editor/ProjectBrowser.cpp`. Entry: `editor/ProjectPanelUI.hpp`. Also called: Project window, asset browser, ProjectBrowser.
- **What:** The file browser of the project's Assets folder (folders, thumbnails, smart filters, search, color labels, drag and drop into the scene) and a window that imports marketplace downloads into the project.
- **Parts:**
  - 15.4.1 Project panel - `editor/ProjectPanel.*` (`DrawProject`), `editor/ProjectBrowser.*` - folder tree, list and grid, search (`t:model`, `ext:png`, `l:tag`, `is:unused`, `is:broken`, `uses:`, `deps:`), smart filters (All Models, Recently Changed, Unused Assets), multi-select; the listing, counts, folders and dependency lookups come from `AssetDatabase`; a project's first index runs on a worker (`Browser::Update`, `AssetDatabase::TakeIndexFrom`), so opening a big project never holds up the editor; thumbnails (`Browser::Thumb`, `ThumbFrame`): 10 ms of work a frame including disk reads, at most one scene / prefab / model picture a frame and none while a mouse button is held, one disk look per picture (not per waiting tile per frame), a picture that cannot be made is remembered on disk (`ThumbnailCache::FailedMarkerFor`) and not tried again for the same content, and the picture is drawn without shadow maps or post passes (`okay::ReducedRenderScope`, which also keeps the Scene view's occlusion depth); Back / Forward / Up arrow buttons, a path that drops its oldest folders behind "..." when it does not fit, a toolbar that moves to its own row in a narrow dock, a details strip that shares the height with the file list (`editor/ProjectLayout.hpp`), and UTF-8 paths to the database on Windows (`editor/ProjectPaths.hpp` `ToNative` / `FromNative`); Undo and Redo of file operations (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z, the empty-space menu: `okaypb::Browser::Undo` / `Redo`; create, copy, import, rename, move and delete, a deleted or undone-create item comes back out of `<project>/.okay/trash`); typing a letter while the panel (not a text box) has the keyboard starts a search (`ProjectLayout.hpp` `TypeStartsSearch`); Show in Project opens the asset's folder unfiltered, selects it, scrolls to it and lights it up for a moment (`PingGlow`)
  - 15.4.8 Project panel tab strip - `editor/ProjectTabs.hpp`, `editor/ProjectPanel.cpp` (`DrawProject`) - Assets / Favourites / Recent tabs (Search shows while the box has text) above the panes; Favourites is a flat list view of the starred items (smart view 102), Recent is the existing Recently Changed view; the last tab and folder are remembered per project in `.okay/projectview.txt`
  - 15.4.9 Project panel One column / Two columns - `editor/ProjectLayout.hpp`, `editor/EditorLayoutMath.hpp` (`ViewPrefs::projectColumns`), `editor/ProjectPanel.cpp` (`DrawProject`) - a switch on the tab row: Two columns (folder tree on the left, contents on the right, draggable divider that keeps minimum widths) or One column (a single list; the arrow of a folder opens it in place and shows its contents beneath); Left / Right open, close and step in and out, Up / Down / Home / End move, Enter opens; the choice is saved in `okay_settings.txt` (`projectcolumns`, old files mean two columns); the Assets / Favourites / Recent tabs work in both
  - 15.4.10 Import settings - `editor/ProjectPanelUI.cpp` (`DrawImportSettings`: the rules), `okayui/screens/OkayUIEditorPanels.cpp` (`DrawImportSettings`: drawn by OkayUI only, in the Project panel and the Inspector) - a texture's largest side, kind, filter and anisotropy, wrap, mipmaps and mip filter, GPU compression, what is loaded and the .dds mipmap and compression tool; a model's scale, normals and animations; a sound's loading and mono mix; Apply and Revert
  - 15.4.2 Asset icons and thumbnails - `editor/main.cpp`, `editor/ProjectBrowser.*` - drawn icons per asset kind while a picture is not made yet; pictures from `ThumbnailCache` (textures, audio waveforms, models, meshes, materials, prefabs, scenes), tile size Small / Medium / Large and a slider, grid or list
  - 15.4.3 Asset color labels - `editor/main.cpp` (~8542-8589) - per-project labels stored in `.okaylabels`
  - 15.4.4 Import Model - `editor/main.cpp` (~2407-2512) - OS file picker first, then a settings dialog
  - 15.4.5 Asset Manager window - `editor/AssetManagerWindow.*` (`DrawAssetManager`) - lists marketplace downloads by type (sidecar `.okayasset`) and imports them into Assets
  - 15.4.6 Opening assets - `editor/main.cpp` - double-click routes to Script Editor, Material, Data Asset, Behavior Tree, Dialogue, Timeline, Localization windows
  - 15.4.7 Project panel right-click menus - `editor/ProjectContextModel.hpp`, `editor/ProjectPaths.hpp`, `editor/ProjectMenuDraw.cpp`, `editor/ProjectPanelUI.*`, `editor/ProjectNewAssets.hpp`, `editor/LaunchFile.*`, `editor/main.cpp` (`DrawProject`, `runAction`) - one tested item list per place (asset or selection, folder, tree folder and the Assets root, Favourites, empty space, Create); counts for a selection, greyed items with a reason, Move to... folder picker, Properties window, Copy Text (names, `Assets/` paths, full paths, one per line), Set as Start Scene, Open in External Editor and Default App (never a program or script type, and no shell: `LaunchFile`), Reimport All in Folder, Expand / Collapse tree folders, Import, Refresh (F5), Create Dialogue, Quest File, Behavior Tree and Cutscene
- **Code:** `editor/main.cpp`, `editor/ProjectContextModel.hpp`, `editor/ProjectPaths.hpp`, `editor/ProjectPanelUI.cpp`, `editor/ProjectMenuDraw.cpp`, `editor/ProjectNewAssets.hpp`, `editor/LaunchFile.cpp`, `tools/project_menu_shots.cpp` (headless pictures in a picture folder (pictures are no longer stored in the repository))
- **API:** View > Panels > Project, View > Panels > Asset Manager, File > Import Model
- **Editor:** Project panel, Asset Manager window
- **Docs:** `docs/editor/editor.md` (Drag & drop from Project), `docs/editor/project_panel.md` (Right-click menus), `docs/try_it.md`
- **Tests:** `assetmanager`, `asset_database`, `project_panel`, `project_panel_db`, `thumbnail_render_cost`, `project_context_model`, `project_menu_ops`, `launch_file`, `project_tabs`, `project_layout`
- **Status:** Works - the panel reads from the asset database and thumbnail cache; the window itself is only checked by running the editor (screenshots), the model has tests
- **Open:** colour labels are still the editor's own list (`.okaylabels`), separate from the tags in `.okaymeta`; changes made outside the editor show up on the next poll (2 s or more), not at once; thumbnails are made on the main thread within a frame budget; the right-click menus have no Export Package (no package exporter exists), no Select Dependencies (a selection cannot reach into other folders), no Localization table or Animation in Create, and their drawing, the Move to... and Properties windows and the Explorer and default-app launches were never seen in a running editor
- **Related:** 20, 3.6, 1.6, 17.6, 15.2
- **Words:** Project panel, assets, Assets folder, import, asset browser, asset manager, marketplace downloads, thumbnails, labels, unused assets, drag from project
- **Seen as:** an asset does not show or has the wrong icon; import fails; dragging into the scene does nothing; the panel is slow on a big project; marketplace download is not listed
- **Ask me like:** "work on 15.4.1, show GUIDs and dependencies in the Project panel"; "unused assets list is wrong"

### 15.5 Animator, Animation tab, Timeline
- **System:** Animation
- **What:** The animation tools: the Animator state-machine graph, the Animation tab (clips, dope sheet, curves, record), the cutscene Timeline, and the first-person hands preview.
- **Parts:**
  - 15.5.1 Animator window - `editor/AnimatorWindow.*` - state graph canvas, transitions, parameters, layers with bone masks, problems list, live state in Play
  - 15.5.2 Animator preview - `editor/AnimatorPreview.hpp` - one live preview at a time in the Scene view, restores the pose on stop
  - 15.5.3 Animation tab - `editor/AnimationTab.cpp` (`DrawAnimationEditor`, imported-model clips, object timeline), `editor/AnimationTabCharacter.cpp` (Character clips, live preview, shared widgets) - clip list, dope sheet, curve editor, record mode, onion skin; Character clips (~19869), imported-model clips (~21360), object timeline (~21978)
  - 15.5.4 Timeline window - `editor/TimelineWindow.*` - `.okayseq` cutscene editor: tracks, shots, keys, cues, live preview in Scene and Game views, record keys, play through a Sequence Player
  - 15.5.5 Shared timeline widgets - `editor/MainShared.hpp` - transport, ruler, playhead and key widgets used by the Animation tab and the Timeline
  - 15.5.6 First Person Hands window - `editor/FpHandsWindow.*` - preview window for the first-person hands (4.7)
  - 15.5.7 Humanoid bone map window - `editor/main.cpp` (`DrawBoneMap` ~8414-8478) - map a model's bones to the humanoid skeleton
- **Code:** `editor/AnimatorWindow.*`, `editor/AnimatorPreview.hpp`, `editor/TimelineWindow.*`, `editor/FpHandsWindow.*`, `editor/MainShared.hpp`, `editor/main.cpp`
- **API:** View > Editors & Tools > Animation, Animator (state graph), Timeline (cutscenes)
- **Editor:** Animation tab, Animator window, Timeline window
- **Docs:** `docs/gameplay/animation.md`, `docs/gameplay/cutscenes.md`, `docs/editor/editor.md`
- **Tests:** `animator_edit`, `anim_edit` (clip editing tools on AnimClip, engine side), `sequence` (engine side); the windows themselves are untested
- **Status:** Works - windows exist and run; the animation integration PR #554 merged on 2026-11-10
- **Open:** possible overlap: the Animation tab (~3.5k lines in `main.cpp`) and `AnimatorWindow` both edit state machines or clips; splitting the Animation tab out is part of 15.10; Grok's pending PRs may touch these files
- **Related:** 5.1, 5.2, 10.1, 15.10, 4.7
- **Words:** Animator window, state machine graph, Animation tab, dope sheet, curves, record, onion skin, Timeline, cutscene editor, sequence, keyframes, bone mask, FP hands preview
- **Seen as:** a state or transition cannot be created; the preview does not restore the pose; Timeline playback differs from Play; the Animation tab loses a key
- **Ask me like:** "work on 15.5.4, add an audio waveform to the Timeline"; "which file has the Animator window"

### 15.6 Navigation, Behavior Tree, Dialogue, Localization, Modeling windows
- **System:** Editor
- **What:** The editor windows for world-building and content systems: navigation bake, behavior trees, dialogue and quests, the string table, and the 3D modeling and UV tools.
- **Parts:**
  - 15.6.1 Navigation window - `editor/NavigationWindow.*` - bake settings, Bake and Clear with progress, Scene overlays (polygons, agent paths), send-agent mode, inspectors and Add Component rows for NavMesh components, bake before Play
  - 15.6.2 Behavior Tree window - `editor/BehaviorTreeWindow.*` - `.okaybt` canvas, node palette, node inspector, blackboard, validation, live view in Play, Runner inspector
  - 15.6.3 Dialogue and Quests window - `editor/DialogueWindow.*` - `.okaydialog` graph editor with Test panel, Quests tab for `.okayquest`, inspectors for Dialogue Runner, Quest Log, Quest Trigger, Story State
  - 15.6.4 Localization window - `editor/LocalizationWindow.*` - string table as keys by languages, completeness, CSV import and export, pseudo-localized preview, Find in Scene, toolbar language preview, Localized inspector options, CJK font merge, Build Game copy
  - 15.6.5 Modeling window - `editor/ModelingWindow.cpp` (`DrawModeling`), `editor/main.cpp` (the edit mode helpers) - mesh edit tools (area 3)
  - 15.6.6 UV Editor - `editor/ModelingWindow.cpp` (`DrawUVEditor`) - UV layout tools (3.4)
- **Code:** `editor/NavigationWindow.*`, `editor/BehaviorTreeWindow.*`, `editor/DialogueWindow.*`, `editor/LocalizationWindow.*`, `editor/main.cpp`
- **API:** View > Editors & Tools > Navigation, Dialogue & Quests, Behavior Tree, Modeling, UV Editor, Localization
- **Editor:** each window listed above
- **Docs:** `docs/gameplay/navigation.md`, `docs/gameplay/behavior_trees.md`, `docs/gameplay/dialogue_quests.md`, `docs/engine/localization.md`, `docs/editor/modeling.md`, `docs/editor/editor.md`
- **Tests:** `editor` (selftest only); engine side: `navmesh`, `behavior_tree`, `dialogue`, `quests`, `localization`, `meshedit`
- **Status:** Works - each window has its own file or function; none has a unit test
- **Open:** The mesh edit mode the Modeling window drives still lives in `main.cpp` (with the Scene view). The Localization window calls the translation grid, the missing-key and placeholder report, the project scan and the pseudo-locale preview (31.1, 31.3).
- **Related:** 9.1, 9.4, 10.2, 10.3, 1.8, 3.1, 31
- **Words:** Navigation window, bake navmesh, Behavior Tree window, Dialogue window, Quests tab, Localization window, string table, Modeling window, UV Editor
- **Seen as:** the navmesh does not bake or shows wrong polygons; a tree node cannot be wired; the dialogue Test panel does not match Play; a language preview shows keys; CJK text shows boxes
- **Ask me like:** "work on 15.6.4, missing-key report in the Localization window"; "the behavior tree window does not show the live node"

### 15.7 Build Settings
- **System:** Build Settings - The editor's Build Settings and Scene Manager: which scenes go into a game and where it is exported to.
  Home: `editor/SceneManagerPanel.cpp`, `editor/BuildSettingsWindow.cpp`. Entry: `editor/SceneManagerPanel.hpp`. Also called: Scene Manager, Build Settings window, scene list.
- **What:** File > Build Settings (Ctrl+B): export the current scenes as a standalone game for Windows, Web, Android or a dedicated server, with named build profiles.
- **Parts:**
  - 15.7.1 Build Settings dialog - `editor/main.cpp` (~15948-16650) - name, output folder, platform buttons, scenes list, Build and Build and Run, checks every visual script first and stops on errors
  - 15.7.2 Build Game export - `editor/main.cpp` (~3434-3970) - serializes scenes, copies the player runtime and the assets the scenes reference, writes the data folder
  - 15.7.3 Build profiles - `editor/main.cpp` (`BuildSettings` ~2513-2700) - save and switch named configurations
  - 15.7.4 Dedicated server export - `editor/main.cpp` (~3971-4272) - game with no window plus `server.cfg` and deploy scripts
  - 15.7.5 Web and Android export - `editor/main.cpp` - writes a ready-to-build project rather than a binary
  - 15.7.6 Anti-cheat opt-in - `editor/main.cpp` - Build Game writes the integrity manifest when enabled
  - 15.7.7 Scene build list - `editor/SceneManagerPanel.*` - the "Scenes In Build" list the dialog edits (15.12)
- **Code:** `editor/main.cpp`, `editor/SceneManagerPanel.*`
- **API:** File > Build Settings... (Ctrl+B); toolbar Build button
- **Editor:** Build Settings modal
- **Docs:** `docs/release/packaging.md`, `docs/editor/editor.md` (Building a standalone game), `docs/platform/web_mobile.md`, `docs/online/dedicated-server.md`
- **Tests:** none for the dialog
- **Status:** Works - platforms 0 Desktop, 1 Web, 2 Android, 3 Dedicated server per the code
- **Open:** the Android and Web targets export a project that still needs outside tools (Emscripten, NDK) per `docs/editor/editor.md`; about 1.5k lines of build code sit in `main.cpp`
- **Related:** 18.1, 18.2, 16.5, 14.2, 25
- **Words:** Build Settings, Build Game, export, standalone game, player runtime, dedicated server export, build profile, Ctrl+B, Web build, Android build
- **Seen as:** a build is missing an asset; the exe does not start; the build stops with a visual script error; the server export misses a file
- **Ask me like:** "work on 15.7.2, only copy used assets"; "the web export is missing my fonts"

### 15.8 Plugin system and Plugins menu
- **System:** Editor Plugins - Lets people add their own panels, menu commands and nodes to the editor.
  Home: `editor/main.cpp`, `examples/editor-plugins/`. Entry: `editor/main.cpp`. Also called: OkayPlugins, plugins, editor extensions, custom panels.
- **What:** Editor plugins written in OkayScript: a file in `<project>/EditorPlugins/` or the editor's `plugins/` folder can add a panel, a menu command, and react to selection, through an `editor_*` API.
- **Parts:**
  - 15.8.1 Plugin host - `editor/PluginsWindow.*` - plugin list, loading, hot reload on save, `// @name` headers, enable and disable, plugin panel bridge
  - 15.8.2 Editor API - `editor/PluginsWindow.cpp` (`RegisterPluginBuiltins`) - about 25 `editor_*` builtins (selection, create, rename, parent, transforms, undo point, log, input, heading, hint)
  - 15.8.3 Plugins menu - `editor/PluginsWindow.cpp` (`DrawPluginsMenu`) - project plugins first, then global ones, error marks, Turned off list, New Plugin
  - 15.8.4 Plugin Manager - `editor/PluginsWindow.cpp` (`DrawPluginManager`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - errors, turn off, open folder
  - 15.8.5 Examples - `examples/editor-plugins` - `AlignTools.okay`, `CleanupNames.okay` and `TodoTools.okay` (a Script Editor command and a lint rule with a quick fix)
  - 15.8.6 Script Editor extensions - `editor/PluginRegistry.*` (commands with shortcuts, completion, lint with quick fixes, formatter, hover, snippets, side panels; every entry owned by its plugin, so turning it off or reloading removes it), `editor/PluginScriptApi.*` (the `script_*` builtins), wired in `PluginsWindow.cpp` `LoadPlugin` - the same plugin files, Plugins menu and Plugin Manager (2026-11-26, `claude/script-ide-1`). The registry has no GUI and no VM, so the Browser can make its own instance for browser plugins
- **Code:** `editor/PluginsWindow.*`, `editor/PluginRegistry.*`, `editor/PluginScriptApi.*`, `examples/editor-plugins/*.okay`, `Scripting/OkayScriptVM`
- **API:** hooks `start`, `on_gui`, `on_menu`, `on_selection`, `on_tick`; `editor_*` functions; `script_command`, `script_lint` / `script_problem` / `script_fix`, `script_completion` / `script_suggest`, `script_formatter`, `script_hover`, `script_snippet`, `script_panel`, `script_text`, `script_path`, `script_language`, `script_caret_line`, `script_insert`, `script_set_text`, `script_open`; `OkayScriptVM::AddBuiltin`
- **Editor:** Plugins menu, Plugins > Plugin Manager..., Plugins > New Plugin...
- **Docs:** `docs/editor/editor-plugins.md`
- **Tests:** `editor_plugins` (also `TodoTools.okay` through the real `script_*` calls), `script_ide` (the registry)
- **Status:** Works - plugins load, show panels and commands; the Plugins menu usability item from the earlier map was merged in #479; the Script Editor extensions are tested headless, unverified in the running editor
- **Open:** `editor_plugins` runs the examples against its own fake editor, so the real `RegisterPluginBuiltins` is not under test (possible drift; the `script_*` calls are the real ones); the Script Editor asks plugins for completion (labels join the autocomplete list), hover (after the built-in docs), Format Document (a plugin formatter first) and snippets (palette commands "Insert Snippet: ..."), not yet run in the real editor; the planned C++ plugin ABI, editor extension points and custom nodes are area 24
- **Related:** 24, 13.1, 40.4, 14.4
- **Words:** plugins, Plugins menu, editor plugin, EditorPlugins, Plugin Manager, editor_ API, on_gui, on_menu, AlignTools
- **Seen as:** a plugin does not load or shows "(error)"; a plugin panel does not draw; two plugins with the same name clash; reload on save does nothing
- **Ask me like:** "work on 15.8.2, add editor_find_by_tag"; "my plugin shows an error in the menu"

### 15.9 Layout, undo, autosave
- **System:** Undo and Recovery - Undo and redo, autosave, crash recovery, backups and saved window layouts in the editor.
  Home: `editor/EditorState.cpp`, `engine/include/okay/Core/Undo.hpp`. Entry: `engine/include/okay/Core/Undo.hpp`. Also called: undo, redo, editor autosave, crash recovery, Recovery, Backup.
- **What:** The editor's state and shell behaviours: panel tabs and layouts, undo and redo, autosave with a recovery prompt, and the non-GUI editor model.
- **Parts:**
  - 15.9.1 Editor model - `editor/EditorState.*`, library `okay_editor_core` (root `CMakeLists.txt`) - scene, selection, create helpers, Play and Stop with snapshot restore, editor camera; free of ImGui so tests can use it. `okay_editor_core` holds it with the other window-free editor files (`AutomationEditor.cpp`, `AutomationVs.cpp`, `AutomationOps.cpp`, `MenuActions.cpp`, `InspectorModel.cpp`, `PrefabEdit.*`, `ProjectBrowser.cpp`, `ProjectUpgrade.*` and the header-only models); the editor, the okay program, the tests and the mobile app link it instead of each listing the files. It starts no programs (the Claude Code backend registers itself from `AutomationClaudeCode.cpp` in the programs that link it) and knows no file dialogs (`EditorState::onObjectsRebuilt`, which the editor points at `okay::filedialog::CancelBuiltin`)
  - 15.9.2 Undo and redo - `editor/EditorState.*`, `editor/SceneUndo.hpp`, `editor/EditUndo.hpp` - scene edits are `SceneDeltaCommand`s on an `UndoStack` (text delta, selection by GUID, up to 100 steps, drags and repeated edits of one widget merged, named steps); Edit menu shows "Undo <name>" and greys out; History panel lists and jumps to steps (`DrawHistory`, drawn by OkayUI only: `okayui/screens/OkayUIEditorPanels.cpp`); no recording and no undo during Play; New / Open start an empty history; saved state follows undo
  - 15.9.3 Autosave and recovery - `editor/AutosaveModel.hpp` (moved out of `editor/main.cpp`), `editor/DocRecovery.hpp` - recovery-folder copies of dirty graphs, scripts and the scene after the chosen interval and on focus loss, the File > Autosave settings lines, the crashed session's copies offered at the next start, Restore / Discard / Keep for later, copies dropped once the work is saved; the editor adds its graphs and scripts through hooks and draws the menu and the question; a newer leftover `<scene>.autosave` is still offered and is not written again
  - 15.9.4 Panel tabs and layouts - `editor/EditorTabs.hpp`, `editor/main.cpp` (~4337-5388) - saved named layouts, presets (Default, Tall, Wide, 2 by 3, Scripting, Animation), Ctrl+Tab switcher, tab overflow, side tabs, a tab whose title does not fit shows its icon only with the name on hover (`OkayUI::SetDockTabIcons`, `okayui/include/okay/UI/OkayUITabFit.hpp`, audit item 9, test `editor_layout`); the dock layout (`imgui.ini`, written by the editor itself every 2 s when it changed and on exit, whole or not at all) and which panels are open (`panel_<name>` lines in `okay_settings.txt`) are kept between runs in the per-user folder (`EditorFile`: `%APPDATA%/OkaySpace/config/editor` on Windows, `~/.config/OkaySpace/editor` on Linux, `OKAY_EDITOR_CONFIG_DIR` for tests) with the other editor files (settings, recent scenes, saved layouts, custom actions, Project view); files an older editor left in the working folder are copied there once
  - 15.9.5 Edit-mode undo for meshes - `editor/main.cpp` (~3021) - undo inside mesh edit mode
  - 15.9.6 Focus-aware undo - `editor/LocalizationWindow.*`, `editor/BehaviorTreeWindow.*`, `editor/DialogueWindow.*`, `editor/TimelineWindow.*` - while one of these windows has focus, Ctrl+Z and Ctrl+Y act on its own file (string table, tree, dialogue, sequence), not on the scene
  - 15.9.7 Roomier shared layout - `editor/main.cpp`, `editor/ConsolePanel.cpp` - (#577) larger shared spacing, type size and hit targets for the menu, docks, Hierarchy, Inspector, Project browser, scene toolbar and Console; the default dock keeps a wider Inspector and Hierarchy without giving up the Scene view, also at 1280x800; the camera projection combo is no longer clipped (per the PR description; the drawing code was not read)
  - 15.9.8 Scene view overlays, toolbar, density and maximize - `editor/EditorLayoutMath.hpp`, `editor/EditorWidgets.*`, `editor/SceneViews.cpp`, `editor/main.cpp` - optional collapsible camera overlay and stats line that step clear of each other and the view-axis gizmo, collision-free object names that fade when crowded, icon tooltips and a Toolbar labels mode that collapses into the ... menu when narrow, Compact / Comfortable density, Shift+Space maximize viewport, Collapse / Expand Group on docked panels, the last panel arrangement restored at start; all saved in `okay_settings.txt`
- **Code:** `editor/EditorState.*`, `editor/EditorTabs.hpp`, `editor/main.cpp`
- **API:** Edit > Undo / Redo, View > Layout, File > Autosave, View > Panels > History
- **Editor:** Edit menu, History panel, Layout dropdown
- **Docs:** `docs/editor/editor.md` (Panel tabs & layouts, Editor quality-of-life), `docs/editor/editor_undo.md`
- **Tests:** `editor_undo` (every edit kind do / undo / redo by scene text, merge, GUID restore, limit, Play, saved tracking), `autosave_model` (a copy after N seconds of unsaved edits, none for a clean scene or with autosave off, a simulated crash offering it, Restore and Discard, saved work dropping it, the settings lines), `editor_tabs`, `editor_layout` (overlay anchoring, label placement and crowd fade, density metrics, toolbar plan, maximize state, view preferences round trip), `ui_frame`, `editor_hooks`, `inspector_model`, `project_save`, `editor` (selftest)
- **Status:** Works - scene undo on `UndoStack`, tabs and the autosave model are tested headlessly; the Edit menu, shortcuts, History panel, `WatchEditUndo` and the File > Autosave menu are GUI code that was compiled but not run
- **Open:** audit in `docs/editor/editor_undo.md`; each Undo rebuilds the whole scene (no per-object or per-property commands); moving an asset the scene uses clears the scene history; mesh edit, Project panel, Timeline, Localization and script editors keep their own undo; rolling backups and a restore UI are planned (area 22)
- **Related:** 22, 15.3, 15.11, 15.12
- **Words:** undo, redo, history, autosave, crash recovery, console (editor), editor, layout, tabs, Ctrl+Tab, save layout, side tabs, panel switcher, snapshot undo, delta undo, undo stack, Undo menu
- **Seen as:** undo skips or restores too much; the layout resets; the editor crashes or shows a black screen; a crash loses work; the recovery prompt does not appear; Ctrl+Tab picks the wrong panel
- **Ask me like:** "work on 15.9.2, per-object undo commands so Undo does not rebuild the scene"; "layouts reset after restart"

### 15.10 Splitting `editor/main.cpp` into panel files (~45k lines)
- **System:** Editor
- **What:** The ongoing move of panels out of the huge `main.cpp` into their own files with small headers, so each can be edited and reviewed alone.
- **Parts:**
  - 15.10.1 Split out so far (windows and panels) - `editor/AnimatorWindow.*`, `editor/BehaviorTreeWindow.*`, `editor/ConsolePanel.*`, `editor/DialogueWindow.*`, `editor/FpHandsWindow.*`, `editor/LocalizationWindow.*`, `editor/NavigationWindow.*`, `editor/NetSimPanel.*`, `editor/SceneManagerPanel.*`, `editor/TimelineWindow.*`
  - 15.10.2 Split out so far (helpers) - `editor/EditorWidgets.*`, `editor/SplineTools.*`, `editor/UIInspectorLayout.*`, `editor/UIInspectorOverlay.*`, `editor/UIPreviewPainter.*`
  - 15.10.3 Shared headers - `editor/EditorCommon.hpp` (what every file includes), `editor/MainShared.hpp` (functions still in `main.cpp` the split files call; the list shrinks as the split goes on), `editor/ScriptText.hpp`, `editor/EditorTabs.hpp`, `editor/GameFiber.hpp`
  - 15.10.4 Big pieces still in `main.cpp` - the full map with line ranges, sizes, dependencies and the order of moves is Part B of `docs/engine/modularization_plan.md`. Largest: `DrawInspector` 12.8k lines (one function), the Inspector's OkayUI parts 5.5k, `main()` 2.4k, `DrawFileDialogs` 1.3k, the menus and the Hierarchy (the Animation tab and the Actions editors moved out on `claude/editor-main-split`; the Project panel, the Modeling window and the Scene views on `claude/editor-main-split-2`)
  - 15.10.6 The move rules and the pure-move check - `docs/engine/modularization_plan.md`, `scripts/check_pure_move.py` (lines removed from `main.cpp` must come back unchanged and in order; allowed edits are listed in `docs/editor/main_split/NN_*.rules`), test `tests/scripts/test_check_pure_move.py`
  - 15.10.7 Moved by the split plan - move 1: Build Game (`namespace builder`) to `editor/BuildGame.hpp/.cpp`; move 2: the self-updater to `editor/Updater.*`; move 3: the Scripting Reference and script assist (completion, signatures, docs, C# members, palette) to `editor/ScriptAssist.*`; move 5: Find in Files, the Asset Manager and editor plugins to `editor/FindInFiles.*`, `editor/AssetManagerWindow.*`, `editor/PluginsWindow.*` (branch `claude2/editor-split-2`); move 4: the Animation tab to `editor/AnimationTab.hpp` with `editor/AnimationTab.cpp` (the window, model clips, Object Animator timeline) and `editor/AnimationTabCharacter.cpp` (live preview, shared timeline widgets, Character clip editor, 3D preview); move 6: the Actions op table, UI anchor fields and the Inspector's add queue to `editor/ActionsTable.*`; move 7: Services, the data asset editor, the Save Manager, the Material editor and Stats to `editor/ProjectWindows.*`; move 8: the UI overlay and UI widget editing in the Scene view to `editor/SceneUIEdit.*`; move 9: the Actions editors and the Inspector widgets around them to `editor/ActionsEditor.*`; move 10: panel tabs, layouts and the Audio Mixer, Crash Log and History panels to `editor/PanelLayout.*`; move 12: the headless self-test to `editor/EditorSelfTest.*` (branch `claude/editor-main-split`); move 15a: the Project panel to `editor/ProjectPanel.*`; move 15b: the Modeling window and the UV Editor to `editor/ModelingWindow.*`; move 16: the 2D and 3D Scene views, the "add here" menu, the overlays and the light and camera gizmos to `editor/SceneViews.*` (branch `claude/editor-main-split-2`)
  - 15.10.5 Build wiring - `editor/CMakeLists.txt` - the editor target, selftest ctest `editor`, OkayUI link, Windows resources `editor/okayspace.rc`, `editor/okayspace.ico`
- **Code:** `editor/main.cpp`, `editor/EditorCommon.hpp`, `editor/MainShared.hpp`, `editor/CMakeLists.txt`, `editor/AnimatorWindow.*`, `editor/ConsolePanel.*`, `editor/NetSimPanel.*`, `editor/SceneManagerPanel.*`, `editor/BuildGame.*`, `editor/Updater.*`, `editor/ScriptAssist.*`, `editor/FindInFiles.*`, `editor/AssetManagerWindow.*`, `editor/PluginsWindow.*`, `editor/AnimationTab.*`, `editor/AnimationTabCharacter.cpp`, `editor/ActionsTable.*`, `editor/ProjectWindows.*`, `editor/SceneUIEdit.*`, `editor/ActionsEditor.*`, `editor/PanelLayout.*`, `editor/EditorSelfTest.*`, `scripts/check_pure_move.py`
- **API:** none (internal structure)
- **Editor:** none
- **Docs:** `docs/engine/modularization_plan.md`
- **Tests:** `editor` (selftest), `editor_tabs`, `game_fiber`, `tests/scripts/test_check_pure_move.py`
- **Status:** Partial - several windows already live in their own files (listed above) but `main.cpp` is still about 58.8k lines and holds the largest panels; the owner approved a slow split by feature (plan: `docs/engine/modularization_plan.md`, Part B); moves 1, 2, 3 and 5 are done (2, 3 and 5 on `claude2/editor-split-2`)
- **Open:** the order of the next moves is in `docs/engine/modularization_plan.md` Part B.2; moves that touch code inside an open PR (the Script Editor, `DrawProfiler`, `DrawInspector`, `main()` on 2026-11-22) wait for those PRs; `DrawInspector` is one 12.8k-line function and needs a real refactor before it can be moved in pieces; `editor/main.cpp` also holds the headless selftest; move 4 (the Animation tab) waits for open PR #1140, which edits it; duplicates found on the way are listed in the plan's Part B.4; the engine-wide plan (19.4) also covers the launcher, the OkayScript VM and the serializer
- **Related:** 19.4, 15.2, 15.3, 13.5
- **Words:** main.cpp, split, refactor, panel files, MainShared, EditorCommon, giant file
- **Seen as:** merge conflicts in `main.cpp`; slow rebuilds after a one-line editor change; two agents editing the same function
- **Ask me like:** "work on 15.10.4, split the Project panel out of main.cpp"; "which parts of main.cpp are still unsplit"

### 15.11 Console and diagnostics panels
- **System:** Logging
- **What:** The panels that show what the editor and game are doing: the Console log, Crash Log, Stats, Profiler, History, the Net panel and the live variable watch.
- **Parts:**
  - 15.11.1 Console - `editor/ConsolePanel.*` - draws `ConsoleModel::Rows()`; severity filters with counts, a category dropdown, search, a visible Collapse toggle (remembered in `okay_settings.txt`) that merges identical level + category + message into one row with an `x37` count and the newest time, details, Error Pause, Open Script, tab badge
  - 15.11.2 Crash Log and crash diagnostics - `editor/PanelLayout.cpp` (`DrawCrashLog`), `editor/main.cpp` (crash handler), `okayui/screens/OkayUIPanels.cpp` (the window, drawn by OkayUI only) - reads crash reports from earlier runs
  - 15.11.3 Stats - `editor/ProjectWindows.cpp` (`DrawStats`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - object, mesh and triangle counts, FPS
  - 15.11.4 Profiler - `editor/main.cpp` (`DrawProfiler`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only, with the Textures section) - frame, CPU and GPU timeline you can pause and scrub, per-section self and total times, CSV copy; times only while open
  - 15.11.5 Net panel - `editor/NetSimPanel.*`, `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - network simulator toggles and bytes and messages per object
  - 15.11.6 Variables watch - `editor/main.cpp` (`DrawVarWatch` ~2252) - live visual-script variables
  - 15.11.7 Status bar - `editor/main.cpp` (`DrawStatusBar` ~6412) - selection, object count, tool, mode, FPS, and a Problems count that opens the Problems panel
  - 15.11.8 Problems panel - `editor/ProblemsPanel.*` (drawn by OkayUI only: `okayui/screens/OkayUIEditorPanels.cpp`), `Debug/Diagnostics`, `Debug/ProjectDiagnostics` - one live list of what is wrong, grouped by object, asset or script, with error / warning / info filters; a click selects the object, opens the script or frames the graph node; Fix adds a missing component, clears a broken reference, re-imports a file that is on disk, or adds a Main Camera; the scene's checks run when it changes, the project-wide one (every text asset of the project, `CollectProjectAssetDiagnostics`) on a worker every 20 s and after file changes (`editor/ProjectDiagRunner.*`, the worker a `WorkerCall`)
  - 15.11.10 Frame-time overlay and editor speed settings - `editor/EditorPerf.hpp`, `editor/main.cpp` (`DrawPerfOverlay`, drawn by OkayUI only: `okayui/screens/OkayUIEditorPanels.cpp`; `DrawRenderingMenuItems`, the frame limiter before the profiler's `EndFrame`) - View > Rendering: a small window with FPS, ms, 95th percentile, worst, a graph of the last 120 frames and where the frame goes (3D view render, upload, viewport gizmos, panels, ImGui, present, play mode, limiter sleep, not timed) with a Copy report button; frame rate limit, slow down when idle, viewport resolution, performance mode (cheaper Scene view only); all off by default and remembered in `okay_settings.txt`; `okay_editor_perf.log` gets a line for every frame over 250 ms (`OKAY_SLOW_FRAME_MS`) and once a minute an `fps summary` line (average and 1%-low FPS, the three scopes with the most self time per frame; `OKAY_FPS_SUMMARY_S`, 0 = off); a minimized editor (nothing playing) holds 10 FPS (`perf::kMinimizedFps`)
  - 15.11.11 Hang watchdog - `editor/HangWatchdog.*` (a thread through `okay::thr`), the heartbeat `okaycrash::ctx::NextFrame`, `okay::Profiler::LiveScopes` - when the main loop has not drawn a frame for 5 s (`OKAY_HANG_REPORT_S`, 0 = off) it writes a `HANG` line to `okay_editor_perf.log` and `okay_hang.txt` next to the crash reports (the open profiler scopes, the last breadcrumbs with the project-open steps, the scene and, on Windows, the main thread's stack as module+offset); after 15 s (`OKAY_HANG_ASK_S`) Windows asks "not responding: Wait / Close" and Close ends the editor with exit code 3; time in a native file dialog does not count; on by default
  - 15.11.9 Inline markers - `editor/main.cpp` (Hierarchy rows, Inspector component headers), `shared/VisualScriptAppCanvas.cpp` - a warning or error badge with a tooltip on the object and on the component; a long name is cut with an ellipsis before the badge; graph nodes keep an error or warning badge and a bad wire's pins are drawn red
- **Code:** `editor/ConsolePanel.*`, `editor/ProblemsPanel.*`, `editor/NetSimPanel.*`, `editor/main.cpp`, `Debug/Diagnostics`, `Debug/ProjectDiagnostics`
- **API:** `ConsoleLog(text, level)`; `EditorDiagnostics`, `CollectProjectDiagnostics`, `ApplyDiagnosticFix`, `AddNodeRequirement`; View > Panels > Console, Problems, Crash Log, Stats, Profiler, Net, Variables (watch)
- **Editor:** each panel; Problems is docked with the Console
- **Docs:** `docs/editor/editor.md` (Scene & Game view extras), `docs/engine/core_logging_profiling.md`, `docs/editor/editor_performance.md`
- **Tests:** `profiler`, `profiler_export`, `log` (engine side), `crash_reports`, `diagnostics`, `debug_console`, `hang_watchdog`, `editor_perf`, `project_diag_runner`, `worker_call`
- **Status:** Works - the Console, Problems and the inline badges read one diagnostic list; the list updates in edit mode when the scene changes
- **Open:** planned area 23 still wants a CPU and GPU timeline window, memory tracking and a frame debugger
- **Related:** 23, 1.10, 19.2, 33.2, 14.2, 13.5
- **Words:** Console, log, errors, warnings, Error Pause, Crash Log, Stats, Profiler, FPS, Net panel, watch, status bar, Problems, diagnostics, Fix, badge
- **Seen as:** the Console is flooded by one repeated line; errors are not shown; the profiler shows nothing; stats differ from the build; a problem does not select its object
- **Ask me like:** "work on 15.11.8, add a project rule to Problems"; "clicking a warning should open the script"

### 15.12 Scene Manager panel
- **System:** Build Settings
- **What:** The project's scene list, file actions and the build order that Build Settings uses.
- **Parts:**
  - 15.12.1 Scene list and actions - `editor/SceneManagerPanel.*` - scenes of the project with thumbnails and file actions
  - 15.12.2 Scenes In Build - `editor/SceneManagerPanel.*` - the ordered list with on/off, persisted per project and published to the engine SceneManager once a frame
- **Code:** `editor/SceneManagerPanel.*`
- **API:** `SceneBuildSync`, `SceneBuildSnapshot`, `SceneBuildApply`, `GetSceneThumb`; View > Panels > Scene Manager
- **Editor:** Scene Manager panel; Build Settings scene list
- **Docs:** `docs/engine/scene_management.md`
- **Tests:** `scenemanager` (engine side)
- **Status:** Works - separate file; no test of the panel
- **Open:** none found
- **Related:** 15.7, 1.4
- **Words:** Scene Manager, scenes in build, build order, scene list, scene thumbnails
- **Seen as:** a scene is missing from a build; the build order resets; thumbnails are stale
- **Ask me like:** "work on 15.12.2, drag to reorder the build list"

### 15.13 Content editors and tool windows
- **System:** Editor
- **What:** Smaller editors for assets and data: sprites, materials, data assets, items, save files, audio mixer and the UI theme window.
- **Parts:**
  - 15.13.1 Sprite Editor - `editor/main.cpp` (`DrawSpriteEditor` ~42208-42417) - pixel paint, shapes, flood fill
  - 15.13.2 Material editor - `editor/ProjectWindows.cpp` (`DrawMaterialEditor`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - `.okaymat` albedo, emissive, specular, texture, tiling, Apply to Selection
  - 15.13.3 Data Asset editor - `editor/ProjectWindows.cpp` (`DrawDataAssetEditor`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - data assets for scripts
  - 15.13.4 Items, Loot & Recipes - `editor/ContentEditors.cpp` - items, loot tables and crafting recipes (11.2, 11.3); Window menu and View > Editors & Tools
  - 15.13.5 Save Manager - `editor/ProjectWindows.cpp` (`DrawSaveManager`), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - browse and edit `.okaysave` files
  - 15.13.6 Audio Mixer - `editor/PanelLayout.cpp` (`DrawAudioMixer`), `okayui/screens/OkayUIPanels.cpp` (drawn by OkayUI only) - mixer buses and volumes (7.1)
  - 15.13.7 UI Theme window - `editor/main.cpp` (`DrawUIThemer` ~42586) - see 12.7
  - 15.13.8 Custom Actions window - `editor/main.cpp` (`DrawCustomActions` ~2219) - see 14.6
- **Code:** `editor/main.cpp`, `editor/ContentEditors.cpp`
- **API:** View > Editors & Tools and View > Panels
- **Editor:** each window
- **Docs:** `docs/editor/editor.md`, `docs/engine/save_games.md`, `docs/audio/audio.md`
- **Tests:** `dataasset`, `savedata`, `item_database`, `item_loot_recipes`, `audio_mixer` (engine side)
- **Status:** Works - most of these windows are functions in `main.cpp`; items, loot and recipes are `ContentEditors.cpp`
- **Open:** none found; candidates for the split (15.10); planned area 26 adds a real material editor with live preview and shader graphs
- **Related:** 2.2, 7.1, 11.2, 1.7, 26, 12.7
- **Words:** Sprite Editor, Material editor, Data Asset, Item Database, Save Manager, Audio Mixer, UI Theme window
- **Seen as:** a material does not apply to the selection; a save file edit is not kept; the item list does not refresh; the mixer window does not match the game
- **Ask me like:** "work on 15.13.2, material preview sphere"; "the Save Manager cannot edit nested values"

### 15.14 Scene settings, project settings and help windows
- **System:** Editor
- **What:** Windows that configure the scene and project, show services status, and explain the editor: Lighting (scene settings), Project Settings, Services, Keyboard Shortcuts, About, update and quit prompts.
- **Parts:**
  - 15.14.1 Lighting window - `editor/main.cpp` (`DrawSceneSettings` and the `Lighting...` section functions before it), `editor/LightingPanelModel.hpp` - two groups: "This scene" (saved with it: Ready-made lighting, Sky, Ambient and baked light with light probes, Fog, Weather, Wind, Post-processing) and "This editor only" (Quality and speed, Graphics features, Scene view helpers); rows are the Inspector's form (labels in a column on the left), sections its quiet headers; a renderer's caveat shows only while that renderer draws the views; Post-processing is drawn by OkayUI only (`okayui/screens/OkayUIEditorPanels.cpp`, `DrawPostProcess`); the scene's UI font and UI quality are in the UI Theme window (12.7.5)
  - 15.14.2 Project Settings - `editor/main.cpp` (`DrawProjectSettings`), `okayui/screens/OkayUIEditorPanels.cpp` (the Player, Physics, Rendering, Tags and Layers and Loading screen sections, drawn by OkayUI only; Modules still Dear ImGui) - project-wide defaults saved to `project.okayproj` (company, version, default size)
  - 15.14.3 Services window - `editor/ProjectWindows.cpp` (`DrawServices`) - status of the online services that ship in the engine: Steam and Multiplayer
  - 15.14.4 Keyboard Shortcuts - `editor/main.cpp` (`DrawShortcutsWindow`), `shared/EditorPanelModels.hpp` (the list), `okayui/screens/OkayUIEditorPanels.cpp` (drawn by OkayUI only) - list of editor shortcuts
  - 15.14.5 About, update and quit prompts - `editor/main.cpp` (`DrawAboutPopup` ~16869, `DrawUpdatePopup` ~17000, `DrawQuitPrompt` ~10801)
- **Code:** `editor/main.cpp`
- **API:** Edit > Project Settings; View > Panels > Lighting, Services; Help menu
- **Editor:** each window
- **Docs:** `docs/editor/editor.md`, `docs/rendering/lighting.md`, `docs/rendering/rendering.md`
- **Tests:** none
- **Status:** Works - implemented; no tests
- **Open:** a full project settings window with migration and package management is planned (area 25); the Lighting window's Graphics features list keeps its own row layout (check boxes with their names after them)
- **Related:** 2.3, 2.4, 2.5, 17.10, 25
- **Words:** Lighting window, scene settings, Project Settings, Services, Keyboard Shortcuts, About, quit prompt
- **Seen as:** a lighting setting does not save; defaults in Project Settings are ignored by a new build; the shortcuts list is out of date
- **Ask me like:** "work on 15.14.2, add a physics defaults section to Project Settings"

### 15.15 Editor shell, startup and lifecycle
- **System:** Editor - The program where you make games (`OkayEngine.exe`): Hierarchy, Inspector, Scene and Game views, menus, content windows, settings and help.
  Home: `editor/`. Entry: `editor/EditorCommon.hpp`. Also called: OkayEditor, OkayEngine.exe, editor program, Inspector, Hierarchy, Scene view.
- **What:** What runs around the panels: the main loop, menu and toolbar, dock space, the launcher handshake, single-instance guard, multi-window support, the self-updater and the headless selftest.
- **Parts:**
  - 15.15.1 Menu and toolbar - `editor/MenuBarModel.hpp` (the menus as data), `editor/MenuEntriesUI.hpp` (the ImGui drawer), `editor/main.cpp` (`DrawMainMenus`, `RunMenuAction`, `DrawCreateSlot`; `DrawMenuAndToolbar`, `DrawDockSpace`) - File, Edit, GameObject, View, Plugins, Help menus (`docs/editor/editor_menus.md`); Play, Stop, Step (advance one frame) and Build buttons
  - 15.15.2 Main loop - `editor/main.cpp` (`main` ~43674-45136) - frame loop, panel draw order with profiler scopes, camera safety, dev screenshot hooks (`OKAY_UI_*` variables)
  - 15.15.3 Launcher gate and handshake - `editor/main.cpp` (~43267, ~43572, `DrawProjectGate` ~16655, `DrawNewProjectPopup` ~16748) - open a project from the launcher, "save and close" requests; the launcher that started the editor (`--launcher <pid>`) is checked once a second (`editor/LauncherWatch.hpp`, a zero-wait check on a handle kept from start-up) and when it has gone the editor closes like File > Exit, through the Unsaved Changes prompt with a "launcher was closed" line (Cancel keeps it open). Tests: `editor_launcher_watch`. Unverified on Windows
  - 15.15.4 Single instance and multi-window - `editor/main.cpp` (~43329-43571) - hand-off to a running editor, dual-monitor viewport windows
  - 15.15.5 Self-updater - `editor/Updater.*` (`namespace updater`) - download and relaunch updates, runtime fetcher; the check (Engine > Check for Updates, the start-up check, the version question's "Update OkaySpace") and the download run on their own threads (`editor/WorkerCall.*`, collected by the main loop), never inside a frame; the editor update and the player fetch now require a SHA-256 from `versions.json` (`updater::FetchVerified`) and the restart helper self-checks the new editor and rolls back (`docs/release/updater.md`)
  - 15.15.6 Theme and fonts - `editor/main.cpp` (`ApplyTheme`), `shared/OkayTheme.hpp`, `shared/AppearanceUI.hpp` - the design in force (40.2: eleven designs, Graphite the default) and the person's options from Edit > Appearance, shared with the launcher; UI scale (the display's scale times Edit > Appearance > UI scale, `g_uiScaleAll`; sizes drawn by hand such as the tab icons, the side tab strip and the Inspector's spacing use it, audit item 11; fixed widths written for 100% go through `oked::UiPx` (Build Settings, Timeline, Animator, Modeling Easy, audit items 6 and 12); empty panels and lists share `oked::EmptyState` in `editor/EditorWidgets.cpp`, audit item 10); one roomy, seamless look with no Density choice (`okay::edlayout::ComputeEditorSpacing` and `ComputeInspectorMetrics`, a 4 px spacing scale times the UI scale, applied every frame by `ApplyEditorSpacing`; seamless dock strips through OkayUI's `SetDockLook`; flat toolbar buttons `oked::FlatToggleButton` / `ToolbarSegment`; audit batch 5)
  - 15.15.7 Headless selftest - `editor/EditorSelfTest.cpp` (`RunSelfTest`) - ctest `editor` runs `OkayEngine --selftest` with no display
- **Code:** `editor/main.cpp`, `editor/EditorCommon.hpp`, `editor/EditorWidgets.*`, `editor/okayspace.rc`, `editor/okayspace.ico`
- **API:** command line `--selftest`; env `OKAY_UI_*` dev hooks
- **Editor:** whole window
- **Docs:** `docs/editor/editor.md` (Building and running, Self-updating), `docs/editor/editor_menus.md` (the menu bar: map and audit)
- **Tests:** `editor` (selftest), `menu_bar_model` (menu order, no duplicates, reasons for greyed items, working shortcuts, nothing lost from the old menus; no ImGui)
- **Status:** Works - used on every launch; CI runs the selftest
- **Open:** the launcher update flow (17.1) and the editor's updater are separate code paths; no test for the single-instance or multi-window logic found
- **Related:** 17.1, 18.5, 15.9, 15.10
- **Words:** editor startup, launcher handshake, single instance, multi-window, dual monitor, self-updater, selftest, menu bar, toolbar, dock space
- **Seen as:** the editor opens twice or the second launch does nothing; a black window on start; the update prompt loops; the toolbar button does nothing
- **Ask me like:** "work on 15.15.4, multi-window crash"; "what does --selftest cover"
