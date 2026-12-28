# Unity parity roadmap

The one permanent roadmap for owner rule 19j (2026-12-14): Unity is our functional baseline, not our ceiling. A developer
who knows Unity should be able to do the same work in OkayEngine, and over time find it easier and more powerful.
Unity is studied only through its public manual, scripting reference, tutorials and how its editor behaves; every row is
built in our own code, with our own names, words and look (rules 19a, 19e, 19f, 19g), extending what exists (rule 19d).

**How to use this page.**
- Every row has an id (`ED-12`, `PH-32` ...). A claim, a PR and a commit name the rows they move, and the PR changes their
  status here in the same change. Rows are never deleted: a finished row says Done with the PR number.
- A row is **Done** only when it works, is in the editor where it applies, runs in the player, saves and loads, is
  reachable from OkayScript and visual scripts where it applies, keeps old projects loading, and has a test. Anything not
  run is written **unverified** (rule 4).
- Status words: **Done**, **Partial** (exists, but named options or workflow steps are missing), **Missing**, **Broken**
  (exists and does the wrong thing), **Unverified** (code exists, not proven wired or tested).
- New gaps found later are added to their area with the next free number.

**Where the first comparison came from.** Six research passes on 2026-12-14 read our code and feature map against
Unity's public manual and scripting reference as remembered by the agents (no live pages were fetched; the Unity column
is therefore "from the public docs, unchecked against the live pages"). Each row cites the file that proves our side.

## Work order

Work goes top to bottom. Speed and security first (rule 2b). Inside a step, the "Do first" lists of each area say what
to build and which test proves it.

| Step | What | Rows | Why first |
|---|---|---|---|
| 1 | Bugs the comparison found (Broken rows) | SP-61, SP-62, SP-6, SP-38, CC-12 and every other Broken row | Things that look like they work but do not |
| 2 | The everyday editor loop | ED, OB, TP Do-first rows | Every task passes through it |
| 3 | Scripting depth | SP, VS Do-first rows | OkayScript is central (owner, 2026-12-05) |
| 4 | Physics, characters, animation | PH, CC, AN Do-first rows | The core of most games |
| 5 | UI, audio, input | UI, AU, IN Do-first rows | |
| 6 | Rendering, lighting, materials | RN, LT, MT, PP, PX, TR Do-first rows | OkayRenderer finishing work goes with it (rule 19h) |
| 7 | Assets, build, networking, data, tests | AS, BL, NT, SV, TS Do-first rows | |
| 8 | Every remaining Partial and Missing row, area by area | all | Depth: the 50 options, not 5 |

## Done so far

| Row | What | PR |
|---|---|---|
| AS-unity-import | Unity project import: scenes, templates, materials, models through our own readers (`okay scene import-unity`) | merged; tested on handwritten Unity files only, not yet compared with real Unity |
| ED-density | The editor's sizes brought to Unity's proportions (text, rows, tabs, padding) on the owner's request (2026-12-14: "less compact like unity") | branch `claude/tender-tesla-e2zje2`, not merged |
| SP-61, SP-62 | Script settings: one engine reader (`OkayScriptSettings`, `SettingLineFor`) for OkayScript, Lua and JavaScript; every top-level variable shows; the `// setting` line gives group, label, tip, unit and range; test `okay_api` "Script settings" | branch `claude/tender-tesla-e2zje2`, not merged |

## Summary (2026-12-14)

| Code | Area | Rows | Done | Partial | Missing | Broken | Unverified |
|---|---|---|---|---|---|---|---|
| ED | Editor and workspace | 78 | 28 | 32 | 15 | 0 | 3 |
| SC | Scene management | 25 | 11 | 7 | 7 | 0 | 0 |
| OB | Objects and parts | 37 | 18 | 11 | 6 | 0 | 2 |
| TP | Object Templates | 31 | 14 | 7 | 10 | 0 | 0 |
| EX | Editor extensions | 29 | 5 | 8 | 15 | 0 | 1 |
| SP | OkayScript scripting | 104 | 32 | 47 | 20 | 4 | 1 |
| VS | Visual scripting | 36 | 20 | 12 | 2 | 0 | 2 |
| DB | Debugging and profiling | 34 | 12 | 14 | 8 | 0 | 0 |
| PH | Physics and collision | 80 | 28 | 35 | 15 | 0 | 2 |
| AN | Animation and IK | 56 | 19 | 23 | 12 | 0 | 2 |
| CC | Character controllers | 25 | 14 | 8 | 2 | 1 | 0 |
| NV | Navigation and NPCs | 34 | 14 | 15 | 5 | 0 | 0 |
| UI | In-game UI | 86 | 20 | 48 | 14 | 0 | 4 |
| AU | Audio | 47 | 5 | 24 | 16 | 0 | 2 |
| IN | Input | 48 | 14 | 25 | 7 | 0 | 2 |
| RN | Rendering | 54 | 19 | 19 | 13 | 0 | 3 |
| LT | Lighting | 50 | 21 | 18 | 10 | 0 | 1 |
| MT | Materials and shaders | 40 | 15 | 15 | 8 | 0 | 2 |
| PP | Post-processing | 32 | 7 | 14 | 9 | 0 | 2 |
| PX | Particles and effects | 45 | 4 | 29 | 11 | 0 | 1 |
| TR | Terrain and vegetation | 37 | 11 | 15 | 11 | 0 | 0 |
| AS | Assets and importing | 75 | 18 | 33 | 24 | 0 | 0 |
| BL | Build and export | 50 | 19 | 21 | 6 | 0 | 4 |
| NT | Networking | 45 | 15 | 19 | 11 | 0 | 0 |
| SV | Localization, saves, data | 30 | 14 | 8 | 7 | 0 | 1 |
| TS | Testing | 23 | 6 | 10 | 7 | 0 | 0 |
| | **All** | **1231** | **403** | **517** | **271** | **5** | **35** |

# Group: Editor, scenes, objects, templates, extensions

_Unity-parity gap analysis: Editor, Scenes, Objects, Templates, Editor extensions (research pass, 2026-12-14)_

Checked 2026-12-14 against main `3156599a` by reading code and running `grep`. Nothing was built or run for this page.
Unity's features come from memory of its public Manual and Scripting Reference (no live web fetch); Unity is named only
to say which feature a row compares. Our words: Object, Part (component), Object Settings (Inspector), Object
Template (prefab), Files (Project panel), Fixed Object (static).

**Read this first (applies to every editor row):** the editor moved to OkayUI on 2026-11-27 and has been run headless
on Linux only; it was never built with MinGW or run on Windows since (`docs/status/UNFINISHED.md` row "Editor on
OkayUI only"). "Done" below means "the code is wired and its model is tested"; the drawn panel itself is unverified
on Windows. `editor/main.cpp` is now about 29k lines (the feature map still says 45k).

Status words: **Done** (same depth or better, wired, tested), **Partial** (exists, named parts missing), **Missing**,
**Unverified** (code exists but untested or not wired). Size: S (days), M (1-2 weeks), L (more).

## Editor and workspace  (feature map 15.1, 15.2, 15.3, 15.4, 15.9, 15.11, 15.14, 22)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| ED-1 | Docked panels, tabs, splits | Drag a tab to dock or split | `editor/EditorTabs.hpp`, OkayUI dock (`okayui/include/okay/UI/OkayUIDock.hpp`) | Done | - | - | Ctrl+Tab switcher, side tabs, fold a group, icon-only tabs when narrow |
| ED-2 | Saved layouts and presets | Window > Layouts > Save / load | `EditorTabs.hpp` presets (Default, Tall, Wide, 2 by 3, Scripting, Animation), saved named layouts | Done | Per-project layout option (today per user only, `EditorFile` config dir) | S | Preset for scripting and animation work |
| ED-3 | Panel in its own OS window (second monitor) | Drag a tab out of the main window | OkayUI draws into one OS window; dragged-out panels float inside it (UNFINISHED row 60) | Missing | OkayUI multi-window: one OS window per floated dock node, shared GL/bgfx context, input routing, saved in layout | L | - |
| ED-4 | Maximize a panel | Shift+Space | `editor/EditorLayoutMath.hpp` `MaximizeState` | Done | - | - | - |
| ED-5 | Several Scene views and Game views at once | Add Tab > Scene / Game; Game view per display | One Scene view, one Game view (no second view found by grep) | Missing | Make the view state (`ed.cam*`, overlays, draw mode) a per-view struct; allow N Scene views and N Game views (each with a target display / camera) | M | - |
| ED-6 | Scene camera navigation | Alt+drag orbit, middle pan, wheel zoom, right-drag + WASD fly, Shift fast | `editor/SceneViews.cpp:1215-1240`: left-drag on empty space orbits, right-drag orbits and flies with WASD/QE, Shift faster | Partial | Middle-drag pan check, fly acceleration, speed scroll while flying, pan with Alt+middle; keep left-drag free for box select (ED-24) | S | - |
| ED-7 | Scene camera settings | Camera menu: FOV, near/far, dynamic clipping, speed, easing | `g_editorFov`, `g_editorNear` exist (`SceneViews.cpp:1248`); no settings popup; fly speed tied to orbit distance | Partial | A camera popup on the Scene toolbar: FOV, near, far, auto clip, speed min/max, easing, acceleration; saved per user | S | - |
| ED-8 | View gizmo, orthographic, numpad views | Click axis cone; toggle perspective | `editor/LevelTools.*`, `SceneViews.cpp` (15.3.6, 15.3.12) | Done | - | - | Camera bookmarks |
| ED-9 | Draw modes | Shaded, Wireframe, Shaded Wireframe, Unlit, Overdraw, Mipmaps, lighting debug | Only "Wireframe on every model" (`editor/main.cpp:1659, 6928`) | Partial | Draw-mode menu: Shaded, Wireframe, Shaded+Wire, Unlit, Normals, UV checker, Overdraw, Mip level, Light complexity; as OkayRenderer debug views | M | - |
| ED-10 | Scene view toggles | Lighting, skybox, fog, effects, audio, 2D on/off | 2D/3D switch, UI-only, overlays menu (15.3.1); per-effect toggles not found | Partial | Toggles for lights, sky, fog, post, particles animate, audio, flares; editor-only, saved in settings | S | - |
| ED-11 | Gizmos menu | Per-type icon and gizmo on/off, icon size, 3D icons | Overlays menu (colliders, physics, skeletons, navmesh); light/camera icons scale with distance (`editor/SceneGizmos.hpp`) | Partial | A list of every Part type with an icon/shape: show icon, show shape, icon size slider, fade with distance | M | - |
| ED-12 | Scene view overlays (floating toolbars) | Move, hide and dock overlay panels | Fixed camera overlay and stats line (`EditorLayoutMath.hpp`, 15.9.8) | Partial | Overlay framework: movable, collapsible, saved per layout; open to plugins (EX-18) | M | - |
| ED-13 | Move / Rotate / Scale tools | W, E, R | `editor/ToolbarState.hpp` `Tool {Move, Rotate, Scale}` | Done | - | - | - |
| ED-14 | Rect tool | T: resize sprites, UI, 3D bounds with corner handles | Resize handles for UI widgets only (`editor/SceneUIEdit.cpp`) | Partial | Rect tool for sprites, tilemaps, 2D colliders and 3D bounds (face-aligned), with pivot drag and Shift keep-aspect | M | - |
| ED-15 | Combined transform tool | Y: move, rotate, scale in one gizmo | Not present | Missing | Fourth `Tool::All` in `ToolbarState.hpp`, gizmo drawing in `SceneViews.cpp` | S | - |
| ED-16 | Handle position: pivot or centre | Pivot / Center toggle | Not present (only in mesh edit, `g_mePivot`) | Missing | `pivotMode` in `ToolbarState::State`; gizmo at bounds centre of selection; rotate/scale around it | S | - |
| ED-17 | Global / local handle axes | Toggle | `ToolbarState::gizmoLocal` | Done | - | - | - |
| ED-18 | Increment snapping | Separate move (per axis), rotate and scale steps; Ctrl snaps | One `snapSize` for all three (`ToolbarState.hpp:19`) | Partial | `moveStep` (x, y, z), `rotateStep` (degrees), `scaleStep`; Snap popup with presets; saved per project | S | Ctrl snaps while held already |
| ED-19 | Snap selection to grid | Align button | GameObject > Snap Position to Grid (`MenuBarModel.hpp`) | Done | Per-axis choice | S | - |
| ED-20 | Vertex snapping | Hold V and drag | `SceneViews.cpp:4366` | Done | - | - | - |
| ED-21 | Surface snapping | Ctrl+Shift drag: land on collider surface, optional align to normal | Only mesh shrinkwrap in modeling (`main.cpp:3482`); new objects land on surface (`SceneViews.cpp:426`) | Partial | While moving: raycast under cursor, put pivot or bottom on the hit, optional rotate to normal; one undo step | S | Placement on create already lands on the surface |
| ED-22 | Scene grid | Grid plane XY/XZ/YZ, size, opacity, colour | `g_showGrid` on/off (`MainShared.hpp:448`) | Partial | Grid popup: plane, size (follows snap step), opacity, colour, move grid to selection | S | - |
| ED-23 | Click picking | Click picks; clicking again cycles through objects behind | Click picks; cycling not found | Partial | Keep the hit list of the last click at the same pixel; next click takes the next one | S | - |
| ED-24 | Box selection of objects | Drag a rectangle in Scene view | 3D object mode: left-drag on empty orbits (`SceneViews.cpp:1218`); box/circle/lasso only in mesh edit (`main.cpp:3374`) and UI edit | Missing | Rectangle select of objects (screen-space bounds or pivots), Shift add, Ctrl remove; lasso too, reusing the mesh-edit code | M | Lasso and circle exist to reuse |
| ED-25 | Pickability per object | Hand icon in Hierarchy | Padlock per row (`main.cpp` `HierLock`) | Done | - | - | - |
| ED-26 | Scene visibility per object | Eye icon hides only in the Scene view | The eye switches the object's `active` flag, which changes the game (`main.cpp:9652`) | Partial | Editor-only hidden set (by GUID, saved per user per scene), separate from On/Off; Alt-click for children | S | Show both switches |
| ED-27 | Isolate selection | Shift+H | View > Isolate Selection | Done | - | - | - |
| ED-28 | Selection history and saved selections | Back/forward; Ctrl+Alt+1..9 save, Ctrl+Shift+1..9 load | Not found | Missing | Selection history ring in `EditorState` (GUIDs), Alt+Left/Right; 9 saved sets per scene | S | - |
| ED-29 | Frame selected, follow selected | F, Shift+F (lock view to moving object) | Frame Selected (F) | Partial | Shift+F follow mode in play and edit | S | - |
| ED-30 | Align with view, move to view | GameObject menu | Move to View Centre (`HierarchyContextModel.hpp:178`), camera Align With View (`main.cpp:24113`) | Partial | Align any selection with view, Align view to selected | S | - |
| ED-31 | Scene view search filter | Typing in Hierarchy search greys out the rest in Scene view | Hierarchy filter does not reach the Scene view | Missing | Pass the Hierarchy filter result to the scene draw; draw others desaturated | S | Our filter language is richer (`t:` `c:` `l:` `is:`) |
| ED-32 | Hierarchy tree basics | Expand, rename (F2), drag to reparent and reorder | `main.cpp` `DrawHierarchy`, `editor/InspectorModel.*` drop rules (tested) | Done | - | - | Drop indicator, counts in menu labels |
| ED-33 | Hierarchy search | Search by name or type | `HierFilter`: name, `t:`, `c:`, `l:`, `is:off/locked/static/prefab`, `-word`, `Parent/Child` paths | Done | - | - | More filters than Unity |
| ED-34 | Hierarchy context menu | Create, copy, paste, rename, duplicate, delete, prefab actions | `editor/HierarchyContextModel.hpp` (tested), greyed items say why | Done | - | - | Reasons for greyed items, Select siblings / same type |
| ED-35 | Several scenes in the Hierarchy | One header per open scene with its menu | One scene only | Missing | See SC-1 | L | - |
| ED-36 | Default parent | Set as Default Parent: new objects go under it | Not found | Missing | `EditorState::defaultParent` (GUID) used by every `Create*` | S | - |
| ED-37 | Object icons and labels | Pick a label/icon shown in Scene view | Kind icons in Hierarchy only | Missing | Per-object editor icon (saved in scene as editor data), drawn in Scene view | S | - |
| ED-38 | Inspector cards per Part | One foldout per component, enable box, help, menu | `main.cpp` `DrawInspector` (hand-written per type) + `editor/InspectorPanel.*` generic cards | Done | Move hand-written panels onto the registry (OB-33) | L | Plain names, Basic/Advanced split, examples in tooltips |
| ED-39 | Multi-object editing | Select many, edit shared fields, "—" for mixed | Registry fields show Mixed per axis (`InspectorPanel.cpp:322-380`); hand-written panels copy the changed values from the first object (`InspectorModel.hpp:95`) | Partial | Show only Parts all objects share; mixed marks on hand-written panels; works for the ~100 unregistered types only after OB-33 | M | Per-axis mixed values |
| ED-40 | Lock Inspector, second Inspector, Properties popup | Lock icon; Add Tab > Inspector; right-click > Properties | Lock exists; one Inspector only | Partial | Inspector as a class with its own target; N instances; floating Properties popup for one object or Part | M | - |
| ED-41 | Debug Inspector | Show raw values, hidden fields, ids | Not found ("Show technical names" shows names only) | Missing | Debug mode: every registry property incl. hidden/runtime-only, GUID, instance id, script private vars (read only) | S | - |
| ED-42 | Add Part search | Add Component with search, categories, New Script | 14 groups, Recent, old-name search ("rigidbody" finds Physics Body), project scripts (`main.cpp`, 15.2.3) | Done | - | - | Finds old/other-engine words |
| ED-43 | Part menu | Reset, Copy, Paste Values, Paste as New, Move Up/Down, Remove, Edit Script | Copy/Paste/Reset (`InspectorPanel.cpp:643-675`, registry types only); Move Up/Down (`ActionsEditor.cpp:1505`) | Partial | Paste as New Part; Copy/Paste for unregistered types; Edit Script; Copy whole object's Parts | S | Paste and Reset reach every selected object |
| ED-44 | Presets | Save a Part's settings as a preset file; default preset per type; Preset Manager | Not found (only feature-specific presets, e.g. controller feel) | Missing | `.okaypreset` = `PropertySnapshot` text; Save/Apply in Part menu; default presets per type in Project Settings, used by Add Part; works from Files panel drag | M | - |
| ED-45 | Field right-click | Copy, Paste, Revert to prefab, Apply to prefab | Revert/Apply Property (`PrefabFieldMark`) | Partial | Copy / Paste one field (any type), Reset to default | S | - |
| ED-46 | Number fields | Drag label to scrub; type math ("*2", "+=1"); linear spread L(a,b) and R(a,b) across a selection | Scrub per axis (`InspectorPanel.cpp:322`); no expression evaluator found | Partial | Small expression parser in numeric fields; L()/R() spread across multi-selection | S | - |
| ED-47 | Curves and gradients | Curve editor, gradient editor for any field | Particle curve and gradient editors only (15.2.7); registry has no Curve/Gradient type (`Properties.hpp:22`) | Partial | `PropertyType::Curve`, `Gradient` with shared editors; saved as text | M | - |
| ED-48 | Lists and arrays | Reorderable list with size, add, remove, drag | Registry has no list type (`Properties.hpp:22`); script fields have no lists (`main.cpp:15827`) | Missing | `PropertyType::List` of any element type; reorderable list widget; script `public` arrays | M | - |
| ED-49 | Object reference fields | Drag object or asset in, picker with search, ping, type filter | `ObjectField` by GUID, `AssetField` (`InspectorPanel.cpp:181-230`); script object fields store the object's name (`main.cpp` ~15870) | Partial | Script fields store GUIDs; picker window with search and type filter; click pings in Hierarchy/Files | M | - |
| ED-50 | Files panel | Folders, one/two columns, search, filters, favourites, labels | `editor/ProjectPanel.*`, `ProjectBrowser.*` (tested) | Done | Unify colour labels with `.okaymeta` tags (15.4 Open) | S | `is:unused`, `is:broken`, `uses:`, `deps:` |
| ED-51 | Move or rename assets keeps references | Moves keep GUID links | `ProjectBrowser.hpp:112` `RewriteReferences` rewrites paths in files | Done | Moves made outside the editor still break paths (TP-22) | M | Undo of the rewrite in the Files panel |
| ED-52 | Import settings | Per-asset settings with Apply/Revert | `ProjectPanelUI.cpp` `DrawImportSettings` | Done | - | - | - |
| ED-53 | Select dependencies, find references in scene | Right-click actions | `deps:`, `uses:` search; no Select Dependencies (15.4 Open) | Partial | "Select what this uses", "Find in scene" (highlight objects using an asset) | S | - |
| ED-54 | Export / import package | Export selected assets with dependencies as one file | Not built (15.4 Open) | Missing | `.okaypackage` (zip + manifest + GUIDs), import preview with conflicts | M | - |
| ED-55 | Search everything | Ctrl+K: assets, objects, menus, settings, help | Command palette only in Script Editor (`ScriptIde.hpp:6`) and modeling (Ctrl+K); "Find anything" planned (`docs/design/editor_redesign.md:39`) | Partial | One search window with providers: Objects, Files, Menus, Project Settings, Parts, Help; plugins add providers | M | - |
| ED-56 | Shortcut manager | Rebind every command, profiles, conflicts, per-context keys | Shortcut list window only (`DrawShortcutsWindow`, `shared/EditorPanelModels.hpp`); no rebinding found | Missing | Command table (ids already exist in `MenuBarModel.hpp`), key map file per user, conflict check, contexts (Scene, Hierarchy, global) | M | Menu ids already shared with automation |
| ED-57 | Play / Pause / Step | Toolbar buttons | `editor/ToolbarModel.hpp:31-53` | Done | - | - | - |
| ED-58 | Play mode tint | Tinted editor while playing | `main.cpp:28918` coloured border | Done | - | - | - |
| ED-59 | Fast enter Play | Options to skip reloads | Play runs snapshot, audio loads, script checks and nav bakes on the click frame (UNFINISHED "Play start hitch") | Partial | Move work off the click frame; measure enter-play time in a test | M | - |
| ED-60 | Changes made in Play | Lost on Stop (Unity pain point) | Lost on Stop, with a note (`InspectorPanel.cpp` `DrawPlayModeNote`) | Partial | "Keep" button per Part/field during Play: record registry diffs, re-apply after restore as one undo step (planned area 34) | M | Yes, if built |
| ED-61 | Play isolation | Static state reset by domain reload | Snapshot restore of the scene; script services (Store, Events listeners, timers) reset on Play and Stop through `PlaySession` and checked 100 times by `lifecycle_soak` (docs/status/lifecycle.md LC-49); other subsystems' globals not checked (`docs/status/foundations_gap.md` row 16) | Partial | Same check for the other subsystems' globals | M | - |
| ED-62 | Game view options | Aspect/resolution, scale, maximize on play, mute, stats, gizmos, display | Resolution presets, safe area, stats, capture mouse, physics toggle (15.3.9); maximize-on-play, mute, scale slider not found | Partial | Maximize on Play, Mute, scale slider, gizmos in Game view, target display | S | Phone frames and safe area |
| ED-63 | Device simulator | Phone frames, safe areas | `editor/DeviceEmulator.*`; bigger simulator on an unmerged branch (STATUS) | Partial | Merge the simulator branch | M | Sensors, network, interruptions |
| ED-64 | Console | Filters, collapse, clear on play, click to source | `editor/ConsolePanel.cpp`, one diagnostic list with Problems | Done | Verify click-to-line for each script language | S | Problems panel and inline badges |
| ED-65 | Error pause | Pause on error | Error Pause (15.3.11) | Done | - | - | - |
| ED-66 | Undo and redo with names | Ctrl+Z / Y, history | `editor/SceneUndo.hpp` `SceneDeltaCommand`, History panel (test `editor_undo`) | Done | GUI not run on Windows | - | Text deltas are small |
| ED-67 | Undo detail | Per-object records; selection changes are steps; one stack for all windows | Text delta of the whole scene, rebuilt on undo (`SceneUndo.hpp:111`); separate stacks in Timeline, Localization, script editors, mesh edit; no undo during Play | Partial | Property-level commands from the registry that keep object pointers; selection as an undoable step; one stack with per-window grouping | L | - |
| ED-68 | Undo across asset moves | Kept | Moving an asset the scene uses clears scene history (15.9 Open) | Partial | Record the path rewrite as an undo step | S | - |
| ED-69 | Autosave and crash recovery | None built in (Unity pain point) | `editor/AutosaveModel.hpp`, `DocRecovery.hpp` (test `autosave_model`) | Done | Rolling backups and a restore list (area 22) | M | Yes |
| ED-70 | Preferences window | Edit > Preferences: colours, external tools, scene view colours, auto refresh, languages | Settings spread over menus (Dark/Light Mode, Appearance, Autosave, Density, Rendering) and `okay_settings.txt`; no single window found | Partial | One Preferences window with sections and search, reading the existing keys | M | - |
| ED-71 | Project Settings | Sections: Player, Physics, Time, Input, Quality, Audio, Graphics, Tags and Layers, Script order, Editor; search | `DrawProjectSettings` + OkayUI sections Player, Physics, Rendering, Tags and Layers, Loading screen, Modules (15.14.2); no search | Partial | Add Time (fixed step), Audio, Quality levels, Script order (OB-11), Editor (serialization, line endings); search box; plugin pages (EX-17) | M | - |
| ED-72 | Tags and Layers | Manage lists | OkayUI Tags & Layers, `ProjectLists` wired (`editor/ProjectState.hpp:588`) | Done | Feature map 1.3 Open is stale (says not wired) | S (doc) | Usage counts per tag |
| ED-73 | Context "add here" menu | (Unity has none in Scene view) | `editor/SceneAddMenu.hpp` (tested) | Done | - | - | Yes |
| ED-74 | Drag from Files into Scene, Hierarchy, fields | Drag and drop | 15.1.7, 15.2.8 | Done | - | - | - |
| ED-75 | Light and camera handles | Drag range, angle, FOV | `editor/SceneGizmos.hpp` (tested) | Done | - | - | - |
| ED-76 | Collider edit handles | Edit Collider: box, sphere, capsule, mesh | Box collider faces only (`SceneViews.cpp:3881`) | Partial | Sphere radius, capsule radius/height, 2D polygon points, character controller | S | - |
| ED-77 | Measure in Scene view | (none built in) | Listed in 15.3 words, not checked | Unverified | Check the measure tool; ruler with snap | S | - |
| ED-78 | Editor shell on Windows | Runs | Never run on Windows since OkayUI (UNFINISHED row 60) | Unverified | A Windows run of every panel; screenshot test outside repo | M | - |

**Unity pain points we can beat:**
- Play-mode changes are lost: add "Keep this change" (ED-60) on top of the registry diff we already have.
- No autosave or crash recovery in Unity: we have it (ED-69); add rolling backups.
- Unity's undo misses many editor windows: give every window one shared stack with named steps (ED-67).
- Unity's Scene view eye/hand and the Hierarchy search are separate ideas; our filter language is richer: carry it into the Scene view (ED-31).
- Unity hides "why is this greyed out": we already say why; keep that rule for every new menu and shortcut.
- Unity's shortcut manager does not cover many windows: build ours on the one menu id table so every command is rebindable (ED-56).

**Do first:**
1. **ED-67 Property-level undo** - `editor/SceneUndo.hpp`, `editor/EditUndo.hpp`, `engine/include/okay/Core/Undo.hpp`, `editor/InspectorPanel.cpp`. Inspector edits go through `PropertyRegistry` setters recorded as `PropertyCommand` (type, Part index, object GUID, old/new value); structural edits keep the text delta. Save/load unchanged. Plugins get `editor_undo_point` named steps. Test: `editor_undo` grows "undo keeps object pointers" and "1000 edits on a 10k-object scene take under X ms".
2. **ED-24 + ED-16 + ED-18 Scene view selection and handles** - `editor/SceneViews.cpp`, `editor/ToolbarState.hpp`, `editor/SceneViewCore.hpp`. Box/lasso select of objects (reuse mesh-edit code), pivot/centre mode, separate move/rotate/scale steps. Settings saved in `okay_settings.txt`. Test: a headless `scene_select` model test (rect vs projected bounds, Shift/Ctrl rules) like `scene_add_menu`.
3. **ED-39/ED-43 Multi-edit and Part menu for every Part** - depends on OB-33 (registry coverage). `editor/InspectorModel.*`, `editor/InspectorPanel.cpp`. Show only shared Parts, mixed marks everywhere, Paste as New. Test: `inspector_model` multi-select of two Characters edits both; Paste as New adds a Part with equal values.
4. **ED-56 Shortcut manager** - `editor/MenuBarModel.hpp` (ids), new `editor/ShortcutMap.hpp` (model, no UI), OkayUI window. Key map file per user, conflicts, contexts. Plugins register commands (EX-3). Test: `shortcut_map` (load/save, conflict, context resolution).
5. **ED-48/ED-47 Lists, curves, gradients in the registry** - `engine/include/okay/Scene/Properties.hpp`, `PropertyBuilder.hpp`, `ComponentSerializer` text form, Inspector widgets, script `public` arrays (`ScriptFieldsFor`). Test: `registry_serializer` round-trips a list, curve and gradient; script field array edit survives save/load.

## Scene management  (feature map 1.4, 1.5, 15.12, 15.14.1)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SC-1 | Several scenes open in the editor | Drag a second scene into the Hierarchy; each has its header, save, unload | One `Scene` in `EditorState`; File > Merge Scene copies objects in for good, tagged `sourceScene` (`editor/main.cpp:3620`) | Missing | Keep `sourceScene` per object as the owning scene; Hierarchy groups by it; Save writes each group to its own file; Unload/Load/Remove per scene; undo per scene | L | - |
| SC-2 | Active scene | New objects and lighting come from the active scene | No such idea | Missing | `EditorState::activeScene`; create helpers set `sourceScene`; lighting from the active one | M | - |
| SC-3 | Move object to another scene | Drag between scene headers | Not possible | Missing | Change `sourceScene` (and its children); refuse cross-scene parents as `Transform::SetParent` does | S | - |
| SC-4 | Open scene additively from Files | Right-click > Open Scene Additive | Merge only | Missing | With SC-1 | S | - |
| SC-5 | Additive load at run time | `LoadSceneAsync(…, Additive)` | `Scene::AsyncLoadOptions::additive`, `RequestMerge` with offset, `UnloadAdditive` (`engine/include/okay/Scene/Scene.hpp:197`); script `add`, `unload` | Done | - | - | Offset placement, streamed loads under a frame budget |
| SC-6 | Async load with progress | AsyncOperation.progress | `BeginAsyncLoad`, `LoadProgress`, script `load_over_time`, `progress`, `is_loaded` (`scripts/okay_api.json`) | Done | - | - | - |
| SC-7 | Hold a loaded scene until ready, priority | allowSceneActivation, priority | `priority` for streamed loads; no "load now, switch later" | Partial | `AsyncLoadOptions::activate=false` + `Activate(handle)`; script `activate(load)` | S | - |
| SC-8 | Scene events | sceneLoaded, sceneUnloaded, activeSceneChanged | Per-load `onDone` callback only; no script hook (`okay_api.json` hooks list) | Partial | Engine events on `EventBus` (`scene.loaded`, `scene.unloaded`); script hooks `on_scene_loaded(name)` etc. | S | - |
| SC-9 | Build list | Scenes In Build, order, on/off | `SceneManager` + `editor/SceneManagerPanel.*` | Done | Drag to reorder (check) | S | Thumbnails |
| SC-10 | Load by index, name, next, reload | SceneManager.LoadScene | `SceneManager::LoadScene*`, `ReloadScene`, `LoadNextScene` | Done | - | - | - |
| SC-11 | Keep objects across loads | DontDestroyOnLoad | `Scene::DontDestroyOnLoad`, `CancelDontDestroyOnLoad`; script `keep_across_loads` | Done | Show kept objects in the Hierarchy during Play under their own header | S | Can be cancelled |
| SC-12 | Per-scene settings | Lighting settings asset, skybox, fog, ambient | `Scene::renderSettings`, `fixedTimeStep`, gravity; Lighting window "This scene" group (15.14.1) | Done | - | - | Weather and wind per scene |
| SC-13 | Which scene's settings win with several open | Active scene's | n/a (one scene) | Missing | With SC-1/SC-2 | S | - |
| SC-14 | Scene templates | New Scene dialog with user templates | Built-in templates (`editor/TemplateTable.hpp`, tested by `templates_work`) | Partial | "Save as Scene Template" and a New Scene picker that lists project templates | S | Every template is Play-tested in CI |
| SC-15 | Save, Save As, unsaved mark | Ctrl+S | File menu, status bar unsaved dot | Done | Per scene once SC-1 lands | - | - |
| SC-16 | Merge-friendly scene files | Text YAML, Smart Merge tool | Canonical text, diff, three-way merge (`Scene/SceneText`, `SceneDiff`, `SceneMerge`) with tests; no editor or CLI use (1.5 Open) | Partial | `okay scene diff/merge` commands and a git merge driver; an editor "Compare with saved" view | M | Yes: our merge always gives a loadable file |
| SC-17 | Unload frees assets | Unused assets unloaded | Textures through `AssetManager`; other loads are global maps never unloaded (`foundations_gap.md` row 6) | Partial | Reference-counted handles for meshes, sounds, prefabs; free on scene unload; memory test | L | - |
| SC-18 | Separate physics per loaded scene | LocalPhysicsMode | Physics worlds are per Scene, but additive loads join the one Scene | Missing | Option on additive load: own physics world | M | - |
| SC-19 | Scene switching from every script language | C# SceneManager | OkayScript legacy builtins (`engine/src/Scripting/OkayScriptVM_World.cpp:657`) and the shared API Scenes area (`name, load, load_over_time, add, unload, progress, is_loaded, object_count`) | Partial | Lua, JS, C#-style and Visual Script coverage of the same calls unverified; add `activate`, events | S | One API for every language |
| SC-20 | Missing references on load | Missing (Object) shown | `SceneValidation`, `ValidateFile`, unknown records kept (`GameObject::unknownRecords`) | Partial | Show load problems in Problems with "select object" | S | Bad file leaves live scene untouched |
| SC-21 | Scene file actions | Create, duplicate, rename, delete in Files | Scene Manager panel (1.4.7) | Done | - | - | - |
| SC-22 | Streaming big worlds | (not built in; Addressables / custom) | `WorldStreamer` cells, streamed loads under a budget | Done | - | - | Yes |
| SC-23 | Cross-scene references | Not allowed (pain point) | n/a | Missing | With SC-1: GUID references resolve across loaded scenes, shown as "in Scene B" or "not loaded" | M | Yes, if built |
| SC-24 | Loading screen | Hand-made | `Components/LoadingScreen.hpp` uses async load | Done | - | - | Ready-made |
| SC-25 | Import Unity scenes | n/a | `Scene/UnityFiles`, `okay scene import-unity` | Done | Scripts and non-.obj models not converted | - | Yes for migrating users |

**Unity pain points we can beat:**
- No references between scenes: GUIDs already exist on every object, so allow them (SC-23).
- Scene merge conflicts: our canonical text plus three-way merge always loads; ship it as a git merge driver (SC-16).
- Additive loading needs hand-written offsets and managers: ours has offset and streaming built in (SC-5, SC-22).

**Do first:**
1. **SC-1/SC-2/SC-3 Multi-scene editing** - `editor/EditorState.*`, `DrawHierarchy` in `editor/main.cpp`, `engine/src/Scene/SceneSerializer.cpp` (save a subset by `sourceScene`). Runtime unchanged (already merges). Test: `multi_scene_edit` (open two, edit both, save each, reload equals original; undo per scene).
2. **SC-8 Scene events** - `engine/src/Scene/Scene.cpp` publishes on `EventBus`; hooks in `scripts/okay_api.json` and generated bindings. Test: `scene_lifecycle` listens for loaded/unloaded in order.
3. **SC-7 Hold activation** - `Scene.hpp` `AsyncLoadOptions`, `SceneManager`, script `activate`. Test: `scene_load` checks nothing Awakes before Activate.
4. **SC-16 Diff/merge in tools** - `tools/okay-cli/`, `.gitattributes` driver. Test: CLI test merges two branches of a scene.
5. **SC-17 Free assets on unload** - `Core/AssetManager`, mesh and audio caches. Test: load, unload, memory counters back to zero (`MemoryTracker`).

## Object and component system  (feature map 1.3, 1.4, 1.17, 1.19)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| OB-1 | Object basics | Name, active, tag, layer, static | `Scene/GameObject.hpp` | Done | - | - | Stable GUID per object |
| OB-2 | Own vs effective on/off | activeSelf / activeInHierarchy | `ActiveInHierarchy()` (1.3.2), deep chains fixed | Done | - | - | Safe at 100000 deep |
| OB-3 | Part on/off with events | enabled, OnEnable/OnDisable | `Component::enabled`, `OnEnable/OnDisable` (`Scene/Component.hpp:29, 67`) | Done | - | - | - |
| OB-4 | Life steps | Awake, OnEnable, Start, FixedUpdate, Update, LateUpdate, OnDisable, OnDestroy | `Component.hpp:33-68`; script hooks `on_create ... on_remove` | Done | - | - | Plain hook names |
| OB-5 | App events | OnApplicationQuit / Pause / Focus | Listed as "never called" for scripts (`okayscript/src/Parser.cpp:1731`) | Missing | Hooks `on_quit`, `on_pause(bool)`, `on_focus(bool)` from the platform layer to every Part and script | S | - |
| OB-6 | Seen / not seen | OnBecameVisible / Invisible | Never called (same list) | Missing | Visibility result from `Render/Visibility.cpp` raises enter/leave per renderer | S | - |
| OB-7 | Hierarchy changed | OnTransformParentChanged / ChildrenChanged | Never called (same list) | Missing | `Transform::SetParent` raises both on the object and old/new parent | S | - |
| OB-8 | Editor-time checks | OnValidate (field changed), Reset (Part added) | Never called (same list) | Missing | Inspector and Add Part call `on_check` / `on_added` in edit mode; registry `rejectOutOfRange` covers simple cases | S | - |
| OB-9 | Pointer events | OnMouseDown etc. | `Component.hpp:97-102`, script `on_pointer_*`, `on_click` | Done | - | - | Click = press+release on same object |
| OB-10 | Collision and trigger messages | OnCollision*/OnTrigger* | `Component.hpp:83-96`, script `on_hit_*`, `on_overlap_*` | Done | - | - | 2D and 3D share names |
| OB-11 | Run order | Script Execution Order settings, [DefaultExecutionOrder] | `virtual int ExecutionOrder()` per C++ class (`Component.hpp:104`, sorted in `Scene.cpp:309`); none for scripts; no UI | Partial | `order` value per script file (header `// @order -100`) and a Project Settings list to edit it; visible in Inspector | S | - |
| OB-12 | Run in edit mode | [ExecuteAlways] | Not found for scripts | Missing | Script header `// @in_editor`: Update runs in edit mode with a safe subset (no physics step) | M | - |
| OB-13 | Tags | One tag, project list | `Scene/Tags` (strict tags, rename replaces in scene), OkayUI Tags & Layers | Done | - | - | Strict mode, rename everywhere |
| OB-14 | Several labels per object | Not in Unity (pain point) | One tag only | Missing | `labels` set per object, `find_labelled`, Hierarchy `t:` matches any | S | Yes, if built |
| OB-15 | Layers and collision matrix | 32 layers, matrix | `Scene/Layers`, matrix presets | Done | - | - | Presets and group helpers |
| OB-16 | Fixed Object flags | Static per system: GI, occluder, occludee, batching, navigation, reflection probe | One `isStatic` bool (`GameObject.hpp:148`) read by `Render/Visibility.cpp`, `Optimize/BatchPlanner.cpp` | Partial | Flags bitmask with the same per-system meanings; dropdown in Object Settings; old bool = all | S | - |
| OB-17 | Editor-only objects | EditorOnly tag stripped from builds; hide flags | `transient` objects never saved (`GameObject.hpp:103`); build skips editor-only files, not objects | Partial | `editorOnly` flag: kept in scene, removed by Build Game; Hierarchy mark | S | - |
| OB-18 | Create and spawn | Instantiate with parent, position, worldPositionStays | `Scene::Instantiate` overloads, script `create`, `copy`, `from_prefab` | Done | - | - | - |
| OB-19 | Remove | Destroy, Destroy(t), DestroyImmediate | `Scene::Destroy`, delayed, `DestroyImmediate`; script `remove`, `remove_after` | Done | - | - | Safe inside Update |
| OB-20 | Duplicate | Ctrl+D keeps parent, names "Cube (1)" | `EditorState::DuplicateSelected` uses `Scene::Duplicate` (`editor/EditorState.cpp:524`) | Done | Feature map 1.3 Open is stale | S (doc) | - |
| OB-21 | Copy and paste objects | Across scenes and editor sessions | In-process text clipboard (`main.cpp:2044` `g_clipboard`), Paste as Child | Partial | Also put the text on the OS clipboard so it moves between editors and into chat/automation | S | Pasted text is readable scene text |
| OB-22 | Part values copy/paste/reset | Any component | Registry types only (`editor/InspectorModel.hpp:102-110`) | Partial | Works for all Parts after OB-33; "Paste as New" | S | Reaches every selected object |
| OB-23 | Part order | Move Up/Down, drag | Move Up/Down (`ActionsEditor.cpp:1505`), saved in order (1.5) | Done | Drag to reorder | S | - |
| OB-24 | Part rules | RequireComponent, DisallowMultipleComponent | `GameObject::RequireComponent/DisallowMultipleComponent`; no callers outside tests (1.4 Open) | Unverified | Declare rules for the built-in Parts that need them (Character needs controller, etc.); Add Part shows "also adds X"; script header `// @needs` | S | - |
| OB-25 | Missing Part (unknown type) | "Missing script" card keeps data | Unknown records kept and re-saved (`SceneSerializer.cpp:415`); not shown in Object Settings (only counted in `ProjectUpgrade.cpp:102`) | Partial | A "Missing part: <record>" card with Remove and "pick a type"; Problems entry | S | Data kept from newer builds too |
| OB-26 | Missing script file | Card says file missing, fields kept | Not checked | Unverified | Test: delete a script file, load, save, restore file: fields survive | S | - |
| OB-27 | References between objects | Drag-assign; survive rename; duplicates remap internal links | Registry `ObjectRef` by GUID (`InspectorPanel.cpp:215`); script object fields by name (`main.cpp` ~15870, "scripts resolve it by name"); remap on duplicate not checked | Partial | Script refs by GUID; duplicate/paste/prefab instance remap refs inside the copied tree; "missing object" shown | M | - |
| OB-28 | Find objects | Find, FindWithTag, FindObjectsOfType, path | `Scene::Find*`, `Transform::Find("A/B")`, script `find`, `find_tagged`, `nearest_tagged` | Done | Per-type index (OB-34) | - | `nearest_tagged` |
| OB-29 | Get Parts | GetComponent(InChildren/InParent), TryGet | `GameObject.hpp:229-235` | Done | - | - | - |
| OB-30 | Messages | SendMessage, Broadcast, UnityEvents | script `send`, `send_all`, `send_message`, `listen`, `announce`; `EventBus` | Done | Inspector-wired events (a list of "call X on Y" per Part event) | M | Event bus with priorities |
| OB-31 | Ids | InstanceID, GlobalObjectId | `InstanceId()`, persistent `Guid()` saved in files | Done | - | - | GUIDs readable in scene text |
| OB-32 | Script fields in Object Settings | Any serializable type, attributes | numbers, bool, text, Vector2/3, object (by name), header, tooltip, range (`main.cpp:15813-15905`); values stored as text (`ScriptComponent::fields`) | Partial | enums, colour, asset fields, lists, nested structs, layer mask, curves; typed storage | M | Live: new fields show while typing |
| OB-33 | One description of every Part | Serialization drives Inspector, undo, prefabs | `PropertyRegistry`; about 100 Part types not registered (`tests/registry_known_gaps.inc`, incl. ScriptComponent, Character, Animator, SkinnedMesh) | Partial | Register the remaining types; then multi-edit, presets, prefab per-field, undo work everywhere; the gate list only shrinks | L | Coverage gate in CI |
| OB-34 | Fast find by type | Engine-internal | 118 `FindObjectsOfType` scans (`foundations_gap.md` row 3) | Partial | Per-type Part index kept on add/remove | M | - |
| OB-35 | Script access to Parts and children | GetComponent, enabled, Destroy(component), children | Shared API has `component`, `add_component`, `has_component`, `parent`, `set_parent`; no remove Part, no children list, no Part on/off | Partial | `remove_component`, `children`, `child_count`, `set_component_on` in `scripts/okay_api.json` | S | - |
| OB-36 | Object pooling | ObjectPool<T> API | `Scene/ObjectPool`, `OnPoolReuse`, script `pool_*` | Done | - | - | Pools Parts and scripts restart cleanly |
| OB-37 | Robustness | - | Deep chains, cycles, NaN scenes fixed (#586) | Done | Quadratic destroy of huge child lists (1.3 Open) | M | - |

**Unity pain points we can beat:**
- One tag per object: allow several labels (OB-14).
- OnValidate and Reset are easy to misuse; give plain hooks that only run in the editor (OB-8).
- "Missing script" loses meaning; we keep the raw data and can show it (OB-25).
- Execution order lives in a hidden settings page; show it on the script itself and in Object Settings (OB-11).

**Do first:**
1. **OB-33 Registry coverage** - `engine/src/Scene/BuiltinProperties*.cpp`, `tests/registry_known_gaps.inc`. Unlocks ED-39, ED-43, ED-44, TP-16 and property undo. Test: the gate list shrinks to 0; every type round-trips.
2. **OB-27 References by GUID everywhere** - `ScriptComponent::fields` object values as GUIDs, `Scene::Duplicate`/paste/prefab remap. Test: duplicate a group whose children point at each other; the copies point at copies.
3. **OB-5/6/7/8 Missing hooks** - `Scene/Component.hpp`, platform layer, `Transform.cpp`, Inspector; hooks in `okay_api.json`; drop them from `kNeverCalled` (`okayscript/src/Parser.cpp:1731`). Test: `scene_lifecycle` checks order and counts.
4. **OB-32 Script field types** - `ScriptFieldsFor` and the Script card in `main.cpp`, typed `fields`. Test: a script with enum, colour, asset, list fields edits, saves, reloads.
5. **OB-25 Missing Part card** - Object Settings shows `unknownRecords`. Test: load a scene with an unknown record; card shown; save keeps it.

## Saved objects and templates (Object Templates)  (feature map 1.6, 21.1-21.4)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| TP-1 | Make a template | Drag object into Project | Save As Prefab, drag into Files (`editor/PrefabEdit.*`, `SaveAsPrefabFile`) | Done | - | - | - |
| TP-2 | Template from several selected roots | Each becomes its own prefab | One tree per file; no multi-root create (21.1 Open) | Missing | Offer "one file each" or "one file with a new parent" | S | - |
| TP-3 | Place and spawn | Drag in; Instantiate at run time | Drop from Files; script `from_prefab`, `spawn`; prefab text cache (1.6.9) | Done | - | - | Cache of 32 decoded files |
| TP-4 | Template edit mode (isolated) | Open prefab, breadcrumbs, Back | `EditorState::OpenPrefab/SavePrefab/RevertPrefab/ClosePrefab` with stack (`editor/EditorState.hpp:305-355`), test `prefab_mode` | Done | - | - | Each level has its own undo |
| TP-5 | Edit in context | Scene shown around, greyed | Opens alone | Missing | Draw the host scene read-only and dimmed behind the template at the instance's pose | M | - |
| TP-6 | Auto save in edit mode | Toggle | Save button only | Missing | Auto save option, debounced | S | - |
| TP-7 | Editing backdrop | Environment scene per project | None | Missing | Project setting: backdrop scene for template mode (UI templates get a canvas) | S | - |
| TP-8 | Open a variant in edit mode | Supported | Refused (`EditorState.cpp:1480`) | Missing | Edit a variant: changes saved as its overrides; base shown | M | - |
| TP-9 | Nested templates | Prefab inside prefab | `Scene/PrefabTools` (`nestedprefab`, cycle and depth checks), tests `prefab_nested` | Done | - | - | Cycle check, damaged inner file skipped |
| TP-10 | Variants, chains | Variant of variant | `PrefabTools::SaveVariant`, Create Variant (Inspector, Hierarchy, Files) | Done | Variant badge in Files (TP-30) | S | - |
| TP-11 | Override marks | Bold label, blue bar; added/removed Parts and objects marked | `PrefabFieldMark`, changes list (`InspectorPanel.cpp` `DrawPrefabChanges`), Hierarchy marks | Done | - | - | - |
| TP-12 | Overrides window | Dropdown with side-by-side compare per Part | Old -> new list per field | Partial | Side-by-side view of a Part (template vs instance) with per-row Apply/Revert | S | - |
| TP-13 | Apply / Revert | Per field, Part, object, all | `PrefabEdit.*` with undo, other instances updated | Done | "Are you sure" for Apply All (21.4 Status) | S | Undo includes written files |
| TP-14 | Apply target choice | Apply to inner prefab or outer | Apply through the inner instance; a second instance of the same inner file inside one outer is not updated (21.2 Open) | Partial | Menu "Apply to <each level>"; update every instance of the written file anywhere | M | - |
| TP-15 | Apply added / removed objects | Into any level | Plain templates only; variants and nested refuse with reason (21.4 Open) | Partial | Write `under` / `remove` records into variants and nested overrides | M | - |
| TP-16 | Per-field overrides for all Parts | All serialized fields | Fixed field list in `PrefabTools::Diff`, whole-record fallback (21.4.5) | Partial | Diff through `PropertyRegistry` (needs OB-33) | M | - |
| TP-17 | Stable matching of objects | Hidden file ids | Matched by depth-first position and name (21.2 Open) | Partial | Match by a per-template object id saved in the file and in instances | M | - |
| TP-18 | Unpack | Unpack, Unpack Completely | `PrefabTools::Unpack(go, completely)` | Done | - | - | Ids kept |
| TP-19 | Replace template of an instance | Replace keeping overrides by name | Not found | Missing | "Replace with..." keeps matching overrides, reports dropped ones | S | - |
| TP-20 | Select asset / root | Buttons | Select Asset, Select Base, Open (Inspector header) | Done | - | - | - |
| TP-21 | Missing template file | Instance shown red, kept | Base-not-found tooltip only (`InspectorPanel.cpp:858`) | Partial | Hierarchy and Problems mark; instance kept as plain objects until fixed; "pick a file" | S | - |
| TP-22 | References survive moves | GUID based | Path in `prefabSource`; editor moves rewrite paths (`ProjectBrowser.hpp:112`); outside moves break | Partial | Store the template's GUID (from `.okaymeta`) next to the path; resolve by GUID first | M | Text stays readable |
| TP-23 | Thumbnails | Preview in Project and Inspector | `ThumbnailCache` prefab pictures | Done | - | - | - |
| TP-24 | Base change updates instances | Immediate | Rebuild on leaving edit mode; Update All | Done | - | - | Overrides kept on rebuild |
| TP-25 | Undo for template work | Yes | `AttachUndoFiles` | Done | - | - | - |
| TP-26 | Crash copy while editing a template | n/a | None (21.1 Open) | Missing | Add the open template to `DocRecovery` | S | Yes, if built |
| TP-27 | Template API for tools | PrefabUtility | Plugins have no template calls (`editor/PluginsWindow.cpp`) | Missing | `editor_prefab_*` (make, apply, revert, open, source_of) | S | - |
| TP-28 | "Used in" info | Find references | No "used in N scenes" (21.2 Status) | Missing | From `AssetDatabase` dependencies; shown in the template header | S | - |
| TP-29 | Validator | - | `PrefabTools::ValidateAsset/ValidateInstance`, Validate Prefab | Done | Console list of nesting errors with file chain | S | Yes |
| TP-30 | Variant mark in Files | Icon | Not built (21.3 Status) | Missing | Badge on thumbnails | S | - |
| TP-31 | Spawning with pools | Manual | `ObjectPool`, `net_spawn` | Done | - | - | Built in |

**Unity pain points we can beat:**
- Applying the wrong nesting level is easy and hard to undo: show each level by name and keep one undo step (TP-14, TP-25).
- Prefab files are noisy YAML: ours store only differences, as readable text, with a validator.
- No backup of a prefab being edited: add it to crash recovery (TP-26).

**Do first:**
1. **TP-17 Stable object ids in templates** - `Scene/PrefabTools`, file format (new `oid` line, old files still load). Safety: wrong pairing can lose overrides. Test: `prefab_nested` reorders 50 children and keeps every override.
2. **TP-16 Registry-based diff** - after OB-33; `PrefabTools::Diff` reads `PropertyRegistry`. Test: `prefab_apply_revert` over every registered type.
3. **TP-8 Edit variants** - `EditorState::OpenPrefab` path for variants writes overrides on save. Test: `prefab_mode` opens a variant, edits, saves, base untouched.
4. **TP-14/TP-15 Apply to any level, structure changes** - `PrefabEdit.*`, `PrefabTools::ApplyToSource`. Test: added child applied into a variant and a nested level.
5. **TP-5 Edit in context** - `EditorState`, `SceneViews.cpp` draws host scene dimmed. Test: model test that the host scene is unchanged after Save/Back.

## Editor extensions  (feature map 15.8, 24.1-24.4)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| EX-1 | Editor scripts | C# in Editor folders, recompiled with domain reload | OkayScript files in `<project>/EditorPlugins/*.okay`, reload on save (`editor/PluginsWindow.cpp`) | Partial | Same API from Lua, JS and the C#-style language | M | No domain reload; instant reload |
| EX-2 | Custom windows | EditorWindow with layout widgets | `@window` + `on_gui()` with `ui_*` widgets, `editor_input`, `editor_heading`, `editor_hint` (`PluginsWindow.cpp:159-175`) | Partial | Full widget set (tree, list, table, object/asset field, curve, toolbar), dockable with saved place | M | - |
| EX-3 | Menu items | [MenuItem("A/B")] with shortcut and validate | One "Run" entry per plugin under Plugins (`PluginsWindow.cpp:423`); Script Editor commands (`PluginRegistry.*`) | Partial | `menu_item("Tools/Align", fn, shortcut, enabled_fn)` into `MenuBarModel` ids | S | Reason text for greyed items |
| EX-4 | Context menu items | On Parts, objects, assets | Not possible | Missing | `context_item(place, label, fn)` for Hierarchy, Part menu, Files | S | - |
| EX-5 | Custom Object Settings card | [CustomEditor(typeof(T))] | Not possible | Missing | `inspector_for("Part type", fn)` drawn instead of / after the generic card | M | - |
| EX-6 | Field drawers | PropertyDrawer per type or attribute | Not possible | Missing | `drawer_for(type_or_tag, fn)` used by the generic card | M | - |
| EX-7 | Field decorations | Header, Tooltip, Range, Space, Multiline, Min, HideInInspector, ColorUsage, Delayed | Script fields: header, tooltip, range (`main.cpp:15830-15895`); registry: group, tooltip, label, unit, range, step, enum, multiline, hidden (`Properties.hpp:128-154`) | Partial | Script: space, multiline, min, hide, read-only, show-if (`@show_if other`) | S | Units and plain labels |
| EX-8 | Gizmos from game scripts | OnDrawGizmos / Selected | Never called (`Parser.cpp:1733`) | Missing | `on_draw_helpers(selected)` hook with `helper_line/box/sphere/label` drawn in Scene view only | M | - |
| EX-9 | Handles and custom tools | Handles.PositionHandle, EditorTool | Not possible | Missing | `handle_move(id, pos)` etc. returning new values, with undo; custom tools on the toolbar | M | - |
| EX-10 | Debug drawing at run time | Debug.DrawLine / DrawRay | No line drawing in `Debug/Debug.hpp` or the script API (only `debug_log`) | Missing | `debug_line`, `debug_ray`, `debug_box` with duration, in Game and Scene view | S | - |
| EX-11 | Editor API reach | Selection, objects, components, assets, scenes | select, create (7 kinds), delete, rename, set_active, set_parent, get/set pos/rot/scale, undo point, frame, scene name, project dir, is playing (`PluginsWindow.cpp:70-175`); objects found by name (`PluginFind`, ambiguous) | Partial | Objects by GUID; Part get/set via registry; open/save scene; asset calls (EX-13); prefab calls (TP-27) | M | - |
| EX-12 | Undo from tools | Undo.RecordObject | `editor_undo_point` pushes whole-scene step; rename/set_* do not record by themselves | Partial | Every `editor_*` change records itself; named steps | S | - |
| EX-13 | Asset scripting | AssetDatabase find, create, move, import | None | Missing | `asset_find(query)`, `asset_create`, `asset_move` (with reference rewrite), `asset_reimport` | M | Our query language (`t:`, `uses:`) |
| EX-14 | Import hooks | AssetPostprocessor, ScriptedImporter | None | Missing | `on_imported(path)` hook; custom importers by extension | M | - |
| EX-15 | Build hooks | IPreprocessBuild / Postprocess | None found in `Core/BuildPipeline` or `editor/BuildGame.*` | Missing | `on_build_start/end(target)` hooks | S | - |
| EX-16 | Tool settings storage | EditorPrefs, settings assets | None for plugins | Missing | `plugin_get/set(key)` stored per user or per project | S | - |
| EX-17 | Settings pages | SettingsProvider pages | None | Missing | `settings_page("Project" or "Preferences", title, fn)` | S | - |
| EX-18 | Scene view overlays from tools | Overlay classes | None | Missing | After ED-12: `overlay(name, fn)` | M | - |
| EX-19 | Custom data files | ScriptableObject + CreateAssetMenu | Data Asset editor (`editor/ProjectWindows.cpp` `DrawDataAssetEditor`) | Partial | Typed data files from a script schema; Create menu entry; Object Settings for them | M | - |
| EX-20 | Editor callbacks | selection changed, hierarchy changed, play mode changed, scene saved/opened, update | `start`, `on_selection`, `on_tick`, `on_gui`, `on_menu` | Partial | `on_play(bool)`, `on_scene_saved/opened`, `on_hierarchy_changed` | S | - |
| EX-21 | Startup code | InitializeOnLoad | `start()` after load | Done | - | - | - |
| EX-22 | Manage tools | Package Manager list | Plugin Manager: enable/disable, errors, open folder, New Plugin (`PluginsWindow.*`) | Done | - | - | - |
| EX-23 | Share tools | Packages with versions and dependencies | None (24.4: no SDK, no package format) | Missing | Plugin package (zip + manifest + version) installable from a folder or our server | L | - |
| EX-24 | Native editor plugins | C++ via native plugins | No run-time library loading (24.1) | Missing | Owner decision needed on ABI; registry-based C plugin API | L | - |
| EX-25 | Script Editor extensions | (none; external IDE) | Completion, hover, lint, formatter, snippets, commands (`PluginScriptApi.cpp`, `PluginRegistry.*`) | Done | Verify in a real editor session (15.8 Open) | S | Yes |
| EX-26 | Custom visual script nodes | (third party) | `VisualScript/VsNodeRegistry`, `@node` headers, hot reload (24.3) | Done | Waiting nodes, multi-output once-only (24.3 Open) | M | Yes |
| EX-27 | Tool safety | Full access | Plugins run in the editor with full file access (24.2 Open) | Missing | Permission list in the plugin header (files, network) enforced by the VM builtins | M | Yes, if built |
| EX-28 | Drive the editor from outside | (none built in) | Automation and MCP (feature map 41.15) | Done | - | - | Yes |
| EX-29 | Plugin API tested in the real editor | n/a | `editor_plugins` test runs a fake editor; real `RegisterPluginBuiltins` not under test (15.8 Open) | Unverified | Test against `okay_editor_core` `EditorState` | S | - |

**Unity pain points we can beat:**
- Domain reload after every editor-script change: our plugins reload in place (EX-1).
- Editor scripts can freeze or wipe a project: add a permission list (EX-27).
- IMGUI vs UI Toolkit split: one OkayUI widget set for tools and the editor.

**Do first:**
1. **EX-3/EX-4 Menu and context items** - `editor/PluginsWindow.cpp`, `editor/MenuBarModel.hpp`, `HierarchyContextModel.hpp`, `ProjectContextModel.hpp`. Test: `editor_plugins` registers an item with a shortcut and a greyed reason.
2. **EX-5/EX-6 Custom cards and field drawers** - `editor/InspectorPanel.cpp` generic card calls plugin drawers. Test: plugin card is used for its type; removing the plugin falls back.
3. **EX-8/EX-10 Helper drawing** - shared draw list in `editor/SceneViews.cpp` and the player; hooks and builtins in `okay_api.json`. Test: headless count of submitted lines per frame; nothing drawn in a built game for editor helpers.
4. **EX-11/EX-12 Editor API by GUID with undo** - `PluginsWindow.cpp` builtins. Test: two objects with the same name; changes undo one step each.
5. **EX-29 Real API under test** - move builtins into `okay_editor_core`. Test: `editor_plugins` against the real `EditorState`.

# Group: Scripting, visual scripting, debugging

_Unity-parity gap analysis: Scripting with OkayScript [SP], Visual scripting [VS], Debugging and profiling [DB] (research pass, 2026-12-14)_

Written 2026-12-14 by a research agent. Research only; nothing in the repository was changed.
Unity side: from memory of the public Unity Manual and Scripting Reference (Unity 2022/6 era); no live web pages were read.
Our side: read from the code on the checked-out branch (file and line given where it proves a status), the feature map
pages 01, 13, 14, 15, 20-35, `okayscript/LANGUAGE_COMPLETENESS.md`, `docs/scripting/okay_api.md`, `scripts/okay_api.json`,
`docs/status/foundations_gap.md`. Nothing was built or run for this report: every "Done" below means "the code is there and
the feature map names a passing test", not "seen working in a window", and nothing was run on Windows.

Status words: **Done** (same depth or better, tested), **Partial** (exists, named options or steps missing), **Missing**,
**Broken** (code exists but contradicts its docs or is not wired). Size: S (days), M (1-2 weeks), L (more).

Key numbers found while reading:
- `scripts/okay_api.json`: 361 functions in 25 areas + 3 root calls, 21 hooks, 208 removed names.
- OkayScript in the engine also has about 1,260 older flat builtins (`get_x`, `set_pos`, `ray3_hit`, `tween_*`, `net_*` ...)
  registered in `engine/src/Scripting/OkayScriptVM_*.cpp` beside the `Okay.*` API: two surfaces for one job.
- The engine's game-script VM runs "the engine's rules": 32-bit float numbers, unknown names read as 0, missing arguments
  read 0, no static checker (`okayscript/LANGUAGE_COMPLETENESS.md` rows U-1, U-4, U-5). The strict typed model and the
  checker exist only for the `okayscript` command line and native programs.

---

## Scripting with OkayScript  (our feature map areas: 13.1, 13.2, 13.3, 13.4, 13.5, 13.6, 13.7, 13.8, 13.10, 13.11, 13.12, 1.14)

### A. The script as a component, and its lifecycle

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-1 | Script asset = component class (MonoBehaviour) | Create > C# Script, drag onto object | A `.okay` file is the component; Add Component > Scripts lists every `.okay`; New Script uses `StarterScriptSource` (`engine/include/okay/Scripting/StarterScripts.hpp`) | Done | - | - | No class boilerplate; same file runs in any language |
| SP-2 | Awake: runs once when the object loads, even if the component is off, before any Start in the scene | Put setup in Awake, cross-references in Start | `on_create` runs inside `CallStart`, in the same call as `on_switch_on` and `on_start` (`engine/src/Scripting/OkayScriptVM.cpp:785-793`), so object A's `on_start` can run before object B's `on_create` | Partial | Two passes at scene start: every script's `on_create` first, then every `on_switch_on`, then every `on_start`. Change `Scene::Start` ordering and `ScriptComponent::Start`; test with two objects that read each other in `on_start` | M | Doc can promise the order in one sentence |
| SP-3 | OnEnable / OnDisable | React to SetActive and component enable | `on_switch_on` / `on_switch_off` (`ScriptComponent::OnEnable/OnDisable`, `engine/src/Components/ScriptComponent.cpp:236-260`) | Done | - | - | - |
| SP-4 | Start: once before first Update, also for objects spawned mid-frame | Initialise | `on_start`; deferred start for objects that were off (`m_startDeferred`) | Done | - | - | - |
| SP-5 | Update every frame with Time.deltaTime | Per-frame logic | `on_update(dt)`, `Okay.Time.delta` | Done | - | - | `dt` passed as argument |
| SP-6 | FixedUpdate in lockstep with physics, Time.fixedDeltaTime | Forces and physics logic | `on_step` runs from the script's OWN 50 Hz counter inside `Update` (`ScriptComponent.cpp:211-216`, `kFixedStep = 1/50`); the scene's physics loop has its own `fixedTimeStep` and calls `RunFixedUpdate` per step (`engine/src/Scene/Scene.cpp:744-770`) but `ScriptComponent` has no `FixedUpdate` override | Broken | Override `ScriptComponent::FixedUpdate(step)` and call `on_step` there; delete the private counter; `Okay.Time.step_delta` = the scene's step. Test: physics at 60 Hz, `on_step` count equals physics steps over 2 s | S | - |
| SP-7 | LateUpdate | Camera follow after movement | `on_after_update` | Done | - | - | Plain name |
| SP-8 | OnDestroy | Cleanup | `on_remove` (also after `on_switch_off`) | Done | - | - | - |
| SP-9 | OnApplicationQuit / OnApplicationPause / OnApplicationFocus | Save on quit, pause on alt-tab | `on_application_pause`, `on_low_memory` exist for mobile (feature map 12.x); no quit or focus hook in `okay_api.json` hooks | Partial | Add `on_quit`, `on_focus(has)` hooks to `okay_api.json`, fire from player and editor Play stop | S | - |
| SP-10 | OnBecameVisible / OnBecameInvisible | Stop work when off screen | none | Missing | `on_seen` / `on_unseen` from the renderer's culling result per object | M | - |
| SP-11 | OnValidate / Reset (edit-time hooks) | Clamp values when edited in Inspector | none; scripts never run in edit mode | Missing | `on_settings_changed` run in edit mode in a sandbox VM (no scene writes except own settings) | M | - |
| SP-12 | ExecuteAlways / ExecuteInEditMode | Tools that run in the Scene view | none for game scripts; editor plugins are a separate path (24.2) | Missing | A per-script `// runs in editor` line; editor ticks it with `on_update` while not playing | M | - |
| SP-13 | OnDrawGizmos / OnDrawGizmosSelected | Draw helper lines in Scene view | none (`grep` finds no `draw_line`/`gizmo` builtin) | Missing | `on_draw_helpers()` hook + `Okay.Debug.line/box/sphere/text` that the Scene view draws (see SP-80) | M | - |
| SP-14 | OnGUI immediate UI | Quick debug UI | `ui_*` builtins via `ScriptUIBridge` (OkayUI only, `shared/OkayScriptUIBridge.hpp`) | Done | - | - | - |
| SP-15 | Script execution order (project setting + attribute) | Make the input script run first | Built-in components have `ExecutionOrder()`; `ScriptComponent` has none and no setting | Missing | `// order -50` line or Project Settings > Script Order list; `ScriptComponent::ExecutionOrder()` reads it | S | Order written in the script, visible in review |
| SP-16 | Script on a disabled object waits; component `enabled` checkbox | Toggle a script | `ScriptsRun(gameObject)`; component enabled flag | Done | - | - | - |
| SP-17 | Object pool reuse | Manual reset | `OnPoolReuse` recompiles and re-runs start (`ScriptComponent.hpp`) | Done | - | - | Automatic reset, Unity has none |
| SP-18 | Several scripts on one object, each with own state | Add many components | `Scripts.call` runs on every script of the target | Done | - | - | - |
| SP-19 | Domain reload on every code change (Unity pain) | Wait seconds after each save | Hot reload keeps values by name and kind during Play (`Scripting/ScriptHotReload`, `ScriptComponent::HotSwap`) | Done | - | - | Yes: no reload wait, values kept |

### B. Time and waiting

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-20 | Time.deltaTime, unscaledDeltaTime, time, realtimeSinceStartup, frameCount | Read clocks | `Okay.Time.delta/real_delta/since_start/frame`; `session_unscaled_time` builtin | Done | - | - | - |
| SP-21 | Time.timeScale | Slow motion, pause | `Okay.Time.scale/set_scale`, `hit_stop`, `ramp_time_scale` | Done | - | - | `hit_stop` built in |
| SP-22 | Time.fixedDeltaTime settable, maximumDeltaTime | Change physics rate from code | `set_physics_steps` flat builtin only; nothing in `Okay.Time` | Partial | `Okay.Time.set_step_rate(hz)`, `max_catch_up(seconds)` mapped to `Scene::fixedTimeStep/maxPhysicsCatchUp` | S | - |
| SP-23 | timeSinceLevelLoad | Level timers | none | Missing | `Okay.Time.since_scene_load` | S | - |
| SP-24 | Application.targetFrameRate, QualitySettings.vSyncCount | Cap FPS on mobile | display builtins only (`set_refresh_rate`); `FrameLimiter` not called by player (1.18.7) | Partial | `Okay.Time.set_frame_cap(fps)` wired to `FrameLimiter` in player | S | - |
| SP-25 | Coroutines: yield WaitForSeconds / WaitForSecondsRealtime / null / WaitUntil / WaitWhile / nested yield | Timed sequences | `start_routine`, `wait_seconds`, `wait_real_seconds`, `wait_frame`, `wait_until`, `wait_while`, wait for another routine (`OkayScriptVM_Coroutine.cpp`) | Partial | Each routine is its own OS thread with a mutex and condition variable (`OkayScriptVM_Coroutine.cpp:14-15`; foundations_gap row 2). Move routines onto the bytecode VM's saved frames (it already has `gen_yield` for generators, 13.8.8) so 10,000 routines cost no threads | M | - |
| SP-26 | WaitForFixedUpdate / WaitForEndOfFrame | Sync with physics / after render | none | Missing | `wait_step()`, `wait_frame_end()` | S | - |
| SP-27 | StopCoroutine / StopAllCoroutines; stop when object off | Cancel | `stop_routine`, `stop_all_routines`; routines stop on remove | Done | - | - | - |
| SP-28 | async/await (Awaitable in Unity 6) | Async gameplay code | `async function`, `await delay(ms)` in game time (wiki Multithreading-and-Async) | Partial | `await` on scene loads, `Okay.Net` replies and asset loads; cancel when the object is removed (test) | M | One model for routines and tasks once SP-25 is done |
| SP-29 | Invoke / InvokeRepeating / CancelInvoke | Call later | `Okay.Timer.after/every/cancel/remaining` on the scene `Scheduler` | Done | - | - | Returns an id, follows time scale |
| SP-30 | Job System + Burst for heavy work | Parallel jobs | Game scripts: none (threads, `thread.Each`, channels exist only for compiled programs); engine `JobSystem` exists in C++ | Missing | `Okay.Jobs.each(list, fn)` for pure functions compiled by the native compiler; refuse scene access inside | L | Compiled OkayScript within 2x of g++ is the Burst answer |

### C. Finding and referencing objects and components

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-31 | GameObject.Find / Find by path | Find by name | `Okay.Objects.find`, `find_any` (also switched-off), "Parent/Child" path | Done | - | - | Finds switched-off objects (Unity cannot) |
| SP-32 | FindWithTag / FindGameObjectsWithTag | Tag lookups | `find_tagged`, `all_tagged`, `nearest_tagged` | Done | - | - | Nearest built in |
| SP-33 | FindObjectsByType<T> / FindAnyObjectByType | All objects with a component | none | Missing | `Okay.Objects.all_with(component)`, `first_with(component)` from the scene's component cache (`CachedComponents<T>`) | S | - |
| SP-34 | transform children: childCount, GetChild, foreach child, Find under | Walk hierarchy | flat `child_count`, `get_child`; `Okay.Objects.parent/set_parent` only | Partial | `Okay.Objects.children(target)` list, `child(name)`, `root()`, `sibling_index` / `set_sibling_index` | S | - |
| SP-35 | GetComponent<T>, TryGetComponent | Typed component access | `Okay.Objects.component("Light")` gives a handle whose settings and methods are reached by name (`__get_component`, `__call_component`) | Partial | Typed handles with Script Editor completion from the `PropertyRegistry` (only 112 of about 240 component types are described, foundations_gap row 4) | M | One handle for every language |
| SP-36 | GetComponentInChildren / InParent / GetComponents (plural) | Find in hierarchy | none | Missing | `component_below`, `component_above`, `components` (list) | S | - |
| SP-37 | AddComponent / Destroy(component) | Runtime composition | `add_component`; no remove-component call | Partial | `Okay.Objects.remove_component(type)` | S | - |
| SP-38 | Serialized object reference field (drag in Inspector) | Wire objects without Find | Inspector stores the dragged object's NAME as text (`editor/main.cpp` ~15880: `cur = "\"" + g->name + "\""`) | Broken | Store the object's GUID (`ObjectRef.hpp` already pins by GUID); resolve at load; survive rename, duplicate, prefab instance. Test: rename target, reload scene, reference still points at it | M | - |
| SP-39 | Asset reference fields (prefab, AudioClip, Material, Texture, ScriptableObject) | Drag assets into fields | none in the Inspector; scripts pass path text (`"prefabs/Enemy.okayprefab"`) | Missing | Asset field kinds (`// setting kind=prefab`), drop target from the Files panel, rename-safe via asset ids, export packs what is referenced | M | - |
| SP-40 | Null checks on destroyed objects (Unity's fake null, a known pain) | `if (obj)` | `Okay.Objects.exists(obj)`; references carry instance id, not pointer (`VsObject`) | Done | - | - | Yes: no fake-null trap |
| SP-41 | Tags and layers by name | CompareTag, LayerMask.NameToLayer | `has_tag`, `layer` (number), `layer_mask` flat builtin | Partial | `Okay.Objects.layer_named("Enemies")`, masks by names in `Okay.Physics` queries | S | - |

### D. Creating and removing

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-42 | Instantiate(prefab, pos, rot, parent) | Spawn | `Okay.Objects.from_prefab(prefab, position)`, `copy(source, position)`, `create(name, position)` | Partial | Rotation and parent arguments; returning the root; spawn into an additive scene | S | - |
| SP-43 | Destroy(obj, delay) / DestroyImmediate | Remove | `remove`, `remove_after(seconds)` (end of frame) | Done | - | - | - |
| SP-44 | DontDestroyOnLoad | Persistent managers | `keep_across_loads` | Done | - | - | - |
| SP-45 | Object pooling (ObjectPool<T>) | Reuse bullets | `pool_get/pool_release/pool_prewarm/pool_idle` flat builtins; not in `Okay.*` | Partial | Move to `Okay.Objects.pool_*` in `okay_api.json` so every language has it | S | Script state reset automatic (SP-17) |
| SP-46 | Scenes: LoadScene, LoadSceneAsync with progress, additive, unload, active scene | Level flow | `Okay.Scenes.load/load_over_time/add/unload/progress/is_loaded` | Done | - | - | Handler callback instead of polling |
| SP-47 | sceneLoaded / activeSceneChanged events | React to loads | only the handler of the load call | Partial | `on_scene_loaded(name)` hook for every script kept across loads | S | - |

### E. Messages and events between scripts

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-48 | SendMessage / BroadcastMessage (children) / SendMessageUpwards | Loose calls | `Okay.Events.send` (one object), `send_all` (scene); no children / parents form | Partial | `send_down` (object and its children), `send_up` (parents) | S | Works across languages and visual scripts |
| SP-49 | C# events, delegates, UnityEvent in Inspector | Wire a button to a method in the Inspector | announcements `listen/ignore/announce`; script `event Name`; no Inspector-wired event list | Partial | An "event" setting kind: the Inspector shows a list of (object, function) rows, saved by GUID, run by `Okay.Events.fire_setting("on_open")` | M | Cross-language |
| SP-50 | Calling another component's method directly | `other.GetComponent<Door>().Open()` | `Okay.Scripts.call("open", arg, door)`, `get`, `set` | Done | - | - | Works whatever language the target is in |
| SP-51 | Interfaces for messages (IDamageable) | Type-safe calls | `Scripts.has(fn)` check; OkayScript has no interfaces in game scripts (U-12) | Partial | Interfaces in the engine VM (LANGUAGE_COMPLETENESS work order 8) | L | - |
| SP-52 | Static shared state, singletons | Global managers | `Okay.Store` (scene) and `set_global` (program); class statics kept by hot reload | Done | - | - | Store survives hot reload |

### F. Physics callbacks and queries from scripts

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-53 | OnCollisionEnter/Stay/Exit (2D and 3D) | Hit reactions | `on_hit_begin/continue/end(other)`, same names for 2D and 3D | Done | - | - | One set of names for 2D and 3D |
| SP-54 | OnTriggerEnter/Stay/Exit | Zones | `on_overlap_begin/continue/end(other)` | Done | - | - | - |
| SP-55 | Collision data: all contact points, impulse, relativeVelocity, collider hit, GetContacts | Damage by impact | only `contact_point`, `contact_normal`, `contact_speed` (first contact, read from globals) | Partial | Pass a hit record to the hook: points list, normals, impulse, relative velocity, the other's part; keep the globals as shortcuts | M | - |
| SP-56 | OnControllerColliderHit, OnJointBreak, OnParticleCollision | Specific reactions | none in `okay_api.json` hooks | Missing | `on_mover_hit`, `on_link_break`, `on_particle_hit` from the matching components | M | - |
| SP-57 | Raycast with layer mask, trigger option, RaycastHit struct | Line of sight | `Okay.Physics.ray(origin, dir, dist)` returns the object; hit point/normal/distance read from `last_hit_*` globals; no mask | Partial | Optional `mask` and `hit_zones` arguments; a returned hit record; `ray_all` in `Okay.*` (flat `raycast_all` exists) | S | - |
| SP-58 | SphereCast / BoxCast / CapsuleCast / OverlapBox / OverlapCapsule / CheckSphere | Shape queries | flat `box_cast3`, `capsule_cast3`, `overlap_box3`, `overlap_capsule3`; `Okay.*` has only `overlap_sphere/circle` | Partial | Add the shape casts and overlaps to `okay_api.json` so C#, Lua, JS and visual scripts get them | S | - |
| SP-59 | Rigidbody API: AddForce modes, MovePosition/MoveRotation, constraints, isKinematic, sleep | Physics movement | `push`, `kick`, `twist`, `set_velocity`, `set_spin`, `mass`, gravity scale | Partial | `move_body_to`, `turn_body_to` (kinematic), `freeze` axes, `set_kinematic`, `sleep/wake`, force at point | S | - |
| SP-60 | Physics.IgnoreCollision, layer matrix at run time | Pass-through | none | Missing | `Okay.Physics.ignore(a, b, on)`, `set_layers_collide(l1, l2, on)` | S | - |

### G. Inspector settings (serialized fields)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-61 | Public fields appear in the Inspector | Tune values per object | OkayScript: `ParseScriptFields` (`editor/ActionsEditor.cpp:1590`) shows only `public` or `[Serialize...]` lines. The guide says `var speed = 2 // a setting: the Inspector shows it` (`docs/scripting/okayscript.md:41`) and okay_api.md says top-level variables are settings: those are HIDDEN | Done (editor window unverified) | One reader: the VM lists the script's top-level variables after load (like `CSharpScriptVM::Settings`), `editor/main.cpp ScriptFieldsFor` uses it for OkayScript. Test: `var speed = 2` appears with default 2 | S | - |
| SP-62 | Header / Tooltip / Range attributes | Group and explain fields | Our `// setting group= label= tip= unit= range=a..b` line (`OkayApi.cpp:545 ParseSettingLine`) is read for C# only. OkayScript's Inspector reader reads only `[Header]`, `[Tooltip]`, `[Range]`, which the OkayScript loader REFUSES as removed names (`okay_api.json` 521-524, `OkayScriptVM.cpp:523`). Lua and JS settings carry name, type, default only (`LuaScriptVM::Setting`) | Done (editor window unverified) | Read `ParseSettingLine` in the shared settings reader for all four languages; draw group headers, label, tip, unit suffix, slider; delete the `[Header]` path | S | One comment line works in every language |
| SP-63 | Field types: int, float, bool, string, enum (dropdown), Vector2/3/4, Color, Gradient, AnimationCurve, LayerMask, arrays/lists, nested serializable classes | Rich editing | Inspector draws bool, number (slider with range), Vector2/3 (as 3 numbers), object (by name), text (`editor/main.cpp` ~15840-15900). No int vs float, enum, colour, list, struct, curve, mask, key | Partial | Kinds for: whole number, enum (from the script's `enum`), colour picker, list with add/remove/reorder, struct fold-out, curve and gradient (reuse the particle `ParticleCurve`/`ParticleGradient` editors), layer mask, input key, asset (SP-39) | L | - |
| SP-64 | Min, Multiline/TextArea, Space, HideInInspector, Delayed, InspectorName, ColorUsage | Small display options | only range | Missing | `// setting min= lines= gap= hidden step= options="a,b"` keys in `ParseSettingLine` | S | One syntax for all |
| SP-65 | Per-instance overrides, prefab overrides shown bold, revert | Override and revert | `ScriptComponent::fields` map, overridden name drawn yellow | Partial | Right-click "Reset to script default", prefab-instance override marks, multi-object editing of the same script | M | - |
| SP-66 | Renaming a field keeps data (FormerlySerializedAs) | Refactor safely | Overrides keyed by name: a rename drops the value silently | Missing | `// setting was=oldName`; hot reload carrier and scene load honour it | S | - |
| SP-67 | Undo of field edits, copy/paste component values | Ctrl+Z | not checked here (editor undo is area 15) | Unverified | Test: edit a script setting, undo, value restored | S | - |
| SP-68 | ContextMenu / ContextMenuItem (run a method from Inspector) | Test functions | `ScriptPublicFunctions` exists for Actions pickers (`ActionsEditor.hpp:79`) | Partial | Inspector "..." menu lists public functions; run during Play or in edit sandbox | S | - |
| SP-69 | RequireComponent / DisallowMultipleComponent | Guard setup | Problems panel "RequireComponent" check exists for built-ins (23.4) | Partial | `// needs Rigidbody3D` line in a script; Add Component adds it; Problems warns | S | - |
| SP-70 | Custom Editor / PropertyDrawer / Odin-style attributes (pain: lots of boilerplate) | Custom Inspector code | editor plugins can draw panels (24.2); no per-script Inspector | Missing | `on_inspector()` hook using `ui_*` builtins in an edit sandbox | M | No separate editor class needed |

### H. Data assets, saving, preferences

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-71 | ScriptableObject: typed data asset class, created from menu, edited in Inspector, referenced by fields | Item and enemy tables | `Core/DataAsset` `.okaydata` ordered key/value text; read by `data_num`, `data_str` (1.14) | Partial | Typed data assets: a script declares `data Weapon { damage = 5 ... }`, Files > New > Weapon makes a file edited with the same setting kinds (SP-63), fields reference them (SP-39), `Okay.Data.load(path)` gives a typed record; in `okay_api.json` | L | Hot-reload while playing |
| SP-72 | PlayerPrefs (int, float, string, HasKey, DeleteKey, Save) | Settings, best score | `Okay.Save.set_setting/setting/write_settings`; flat `prefs_*` | Partial | `has_setting`, `erase_setting` in `Okay.Save` | S | - |
| SP-73 | JsonUtility / save files | Save games | `Okay.Save.save/load` slots with labels and play time; JSON in core builtins | Done | - | - | Whole-game save slots built in |

### I. Math, random, logging, debug drawing

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-74 | Mathf: Clamp, Lerp, InverseLerp, MoveTowards, SmoothStep, SmoothDamp, PingPong, Repeat, DeltaAngle, Approximately, Sign, PerlinNoise | Everyday math | Flat builtins have most (`inverse_lerp`, `move_toward`, `smoothstep`, `ping_pong`, `repeat`, `delta_angle`, `approximately`, `noise`); `Okay.Math` has only 5 (`random`, `random_whole`, `lerp`, `pi`, `clamp`); no smooth damp | Partial | Fill `Okay.Math` from the existing bodies (no new copies) + `smooth_damp` (needs per-call velocity state); so C#, Lua, JS, visual scripts get them | S | - |
| SP-75 | Vector2/3/4 ops (Dot, Cross, Normalize, Angle, Project, Reflect, ClampMagnitude, Slerp) | Vector math | `Vector3`, `vec_dot/cross/normalize/angle/reflect/clamp_len/lerp/move_towards`; no project, slerp, Vector4 | Partial | Add project, project on plane, slerp, signed angle; Vector2 as its own kind in the API (today 2D uses X,Y of a vector) | S | - |
| SP-76 | Quaternion (Euler, LookRotation, Slerp, AngleAxis, FromToRotation, * vector) | Rotations without gimbal lock | No rotation kind; rotations are Euler vectors (`rotation_euler`, `set_rot3`); `Quaternion.Euler` flat builtin is a removed name | Missing | A `rotation` value kind in `okay_api.json` with turn_toward, blend, from_axis, look_toward, rotate a vector; Transform calls accept it | M | - |
| SP-77 | Matrix4x4, Bounds, Plane, Ray, Rect | Geometry | none for scripts (C++ has `okay::` math, area 36) | Missing | `Okay.Math` box/plane/ray helpers over area 36 code | M | - |
| SP-78 | Random: Range, value, insideUnitSphere/Circle, onUnitSphere, rotation, ColorHSV, InitState, own Random instances | Gameplay randomness | `random`, `random_range`, `random_int`, `random_chance`, `pick`, `seed`/`rand_seed`, `roll_chance`, loot rolls | Partial | `in_sphere`, `on_sphere`, `in_circle`, `random_rotation`, `random_colour`; separate seeded streams (`Okay.Math.stream(seed)`) for replays | S | Loot rolls built in |
| SP-79 | Color, Color32, HSV conversion, Gradient.Evaluate | Colours | `Color` builtin, `lerp_color`, `tween_color`; no colour kind in `okay_api.json` value kinds | Partial | `colour` kind; hsv to/from; gradient sample | S | - |
| SP-80 | Debug.Log / LogWarning / LogError with context object; LogFormat; Assert | Logging | `Okay.log/warn/error`; `assert` flat builtin; Console rows carry the source object (`ConsoleSource`) | Partial | Click-to-select works only through the script's object scope; add `Okay.log(msg, object)` context, format strings, `Okay.assert(cond, msg)` | S | - |
| SP-81 | Debug.DrawLine / DrawRay (Scene and Game view, duration, depth test) | Visual debugging | none for scripts | Missing | `Okay.Debug.line(a, b, colour, seconds)`, `ray`, `box`, `sphere`, `text_at`; drawn by the editor viewport and the development player; stripped in release | M | Text labels in world (Unity needs Handles) |
| SP-82 | Debug.Break, Debug.isDebugBuild, conditional compile (#if UNITY_EDITOR, DEVELOPMENT_BUILD) | Dev-only code | `when os == ...` exists for programs; nothing for game scripts | Missing | `Okay.Debug.pause()`, `Okay.Debug.is_dev_build()`, and `when dev { }` blocks removed from release export | S | - |

### J. Engine API surface per system (what a Unity programmer reaches every day)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-83 | Transform: position, local, rotation, scale, Translate, Rotate, LookAt, TransformPoint/Direction, InverseTransform*, forward/right/up, RotateAround | Movement | `Okay.Transform` 19 calls (move_by, turn_by, face, move_toward, forward/right/up, local_*) | Partial | `to_world(point)`, `to_local(point)`, direction forms, `orbit_around(point, axis, degrees)`, `lossy_scale` | S | - |
| SP-84 | Input (new Input System): actions, maps, rebinding, per player, touch | Controls | `Okay.Input` 19 calls (actions with player index, keys, mouse, pads); flat `ia_*` has maps, rebind, phases, players | Partial | Move maps, rebind, touches, gestures into `okay_api.json` (bodies exist in `OkayScriptVM_Input.cpp`) | S | - |
| SP-85 | Audio: AudioSource play/stop/volume/pitch/3D, mixer groups, snapshots | Sound | `Okay.Audio` 24 calls incl. groups, ducking, music playlist | Done | - | - | Music playlist and ducking built in |
| SP-86 | Animator: SetFloat/Bool/Trigger, Play, CrossFade, layers weight, GetCurrentAnimatorStateInfo, IK, events | Animation | `Okay.Animation` 8 calls; flat `anim_*` has layers, normalized time, IK (`ik_*`) | Partial | Bring layer weight, cross-fade time, state time, IK targets into `okay_api.json` | S | - |
| SP-87 | UI (uGUI/UI Toolkit) from code: text, image, buttons, events, query by name | Menus | `Okay.UI` 76 calls | Done | - | - | - |
| SP-88 | Camera: main, ScreenToWorldPoint, WorldToScreenPoint, ViewportPoint, ScreenPointToRay, fov, ortho size, culling mask | Aim and picking | `Okay.Camera` 9 calls; no `screen_ray`, viewport forms, culling mask | Partial | `screen_ray(pixel)` returning origin+direction, `pick(pixel)` = ray from camera, viewport conversions | S | - |
| SP-89 | Materials and renderers from code: color, SetFloat/SetTexture, MaterialPropertyBlock, enabled, shadows | Visual changes | flat `set_color`, `set_tint`, `set_texture`, `set_emissive`, `set_visible`; none in `okay_api.json` | Partial | `Okay.Look` area (plain name) for material values per object without copying the material | M | - |
| SP-90 | Lights, particles, nav agents, timeline, video from code | Gameplay | `Okay.Particles` 3, `Okay.Navigation` 12, flat `set_light_*`; no video, no cinematic sequences in `Okay.*` | Partial | Add Lights and Sequences areas from existing flat bodies | S | - |
| SP-91 | Networking (Netcode): RPCs with replies, NetworkVariables, ownership | Multiplayer | `Okay.Net` 15 calls; replies, per-message reliability and asking for ownership not in engine (okay_api.md "Networking") | Partial | Owned by networking area; list here only | L | - |
| SP-92 | Two parallel API surfaces (Unity has one) | - | about 1,260 flat OkayScript builtins beside 361 `Okay.*` entries; only `Okay.*` reaches C#, Lua, JS and visual scripts | Partial | Plan: every flat builtin either becomes an `okay_api.json` entry (same C++ body) or is listed as a removed alias with its replacement; the Script Editor marks old ones. Rule 19d | L | - |

### K. The language and the tools around it

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-93 | Compile-time errors before Play (C# compiler) | Red squiggles, no Play on errors | Engine game scripts: `Validate`/`ValidateAll` with line and column for syntax and removed names; no type checking; unknown names read 0 (U-5) | Partial | Run the `okayscript script` checker (U-4) on game scripts in the Script Editor and before Play, with engine API types from `okay_api.json`; owner decision on float32 (U-1) | L | Errors in plain words with fixes |
| SP-94 | Static typing, generics, interfaces, properties | Large codebases | Classes, inheritance, properties, enums, lambdas, events in the engine VM; generics and interfaces only natively (U-12) | Partial | LANGUAGE_COMPLETENESS work order 8 in the engine VM | L | - |
| SP-95 | Speed: IL2CPP / Mono JIT | Fast scripts | Bytecode VM in the engine; native compiler for programs only; `.okbc` not shipped in exported games (13.8 Open) | Partial | Ship `.okbc` in exports (skip parse at start); later run game scripts compiled natively (19i plan) | M | - |
| SP-96 | Assembly definitions, namespaces, packages | Organise code | `import "file.okay"` modules; packages planned on `claude/okayscript-workflow` | Partial | Projects-and-packages work (wiki roadmap) reaching game scripts | M | - |
| SP-97 | IDE: Visual Studio/Rider with completion, go to definition, rename, refactor | Edit code | Script Editor with completion, errors, rename, format (13.5); VS Code extension with our LSP (13.8.13); `CompleteAt` not yet in the editor popup | Partial | Wire `CompleteAt` and the LSP's hover/definition into the Script Editor; LSP rename | M | One language server for editor and VS Code |
| SP-98 | Debugger attach from IDE (breakpoints, step, watch, conditional, hit count) | Debug Play mode | Script Editor debugger for all languages: breakpoints with conditions, step, call stack, locals, watches (13.12); no breakpoint list, no hit counts, no log points; no VS Code debug adapter | Partial | Breakpoint list panel; hit count and "log instead of stop"; a Debug Adapter in `tools/okayscript-vscode` talking to `ScriptDebugger` | M | Same debugger for 5 languages and graphs |
| SP-99 | Script templates, menu to create | New script | `StarterScriptSource` per language | Done | - | - | - |
| SP-100 | API docs in IDE hover | Look up calls | `docs/scripting/okay_api.md` + generated reference; Script Editor `OkayApiAreaSummary` | Done | - | - | Removed names say what to use |
| SP-101 | Migrating from Unity names (pain: Unity users type Unity names) | - | 208 removed names give "use X instead" at line and column | Done | - | - | Yes: guided move for Unity users |

### L. The alternatives: C# and Lua (brief)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SP-102 | C# language completeness | Everyday C# | Our interpreter (13.10): no async, operator overloading, indexers, `new T()`, `object`, nullable values, method overloading; `double` is 32-bit | Partial | Method overloading and 64-bit double first (most pasted code needs them) | L | No .NET install needed |
| SP-103 | C# Inspector settings | Public fields | `CSharpScriptVM::Settings` with `// setting` lines (header, tip, range) | Done | - | - | - |
| SP-104 | Lua scripting (not in Unity without plugins) | - | Lua 5.4 by our own interpreter (13.3) on the same API; settings with the same `// setting` line (group, label, tip, unit, range) | Done (editor window unverified) | SP-62 fix covers Lua | S | Extra language Unity lacks |

**Unity pain points we can beat:**
- Domain reload after every save: we already hot-swap scripts during Play and keep values (SP-19). Keep it, and make
  it the default for data assets too.
- Fake null on destroyed objects: our references are ids with `exists()` (SP-40).
- Unity users type Unity names: our removed-name errors teach the new name at the exact column (SP-101).
- Inspector attributes are many and scattered: one `// setting` line with keys, the same in every language (SP-62, SP-64).
- Custom Inspectors need a second editor class: an `on_inspector()` hook in the same script (SP-70).
- Execution order hidden in Project Settings: write it in the script (SP-15).
- Scripts, nodes and three other languages call one API and can call each other (SP-50, SP-92).

**Do first:**
1. **SP-61 + SP-62: make OkayScript settings show and use the `// setting` line.** Change `editor/main.cpp ScriptFieldsFor`
   so every language goes through one reader that returns name, kind, default, group, label, tip, unit, range; OkayScript
   gets it from the loaded VM's top-level variables (add `OkayScriptVM::Settings(source)` like `CSharpScriptVM::Settings`),
   Lua and JS keep their readers and add `ParseSettingLine` on the line above. Delete the `[Header]/[Tooltip]/[Range]`
   parsing in `editor/ActionsEditor.cpp`. Save/load unchanged (`ScriptComponent::fields`). Test: a new
   `script_settings_all_languages` test loads the same setting in 4 languages and checks the 8 fields.
2. **SP-6: run `on_step` in the physics loop.** Add `ScriptComponent::FixedUpdate(float step)` calling `on_step`, remove
   the private 50 Hz counter (`ScriptComponent.cpp:211-216`). Test: scene `fixedTimeStep = 1/60`, 2 s of frames at
   varying dt, count of `on_step` calls equals `Scene::PhysicsStepsLastFrame` summed.
3. **SP-38 + SP-39: references by id, and asset fields.** Store the object GUID (not the name) for object settings,
   add asset kinds (prefab, sound, material, data asset) with drops from Files; export packs referenced files; scripts
   receive an object or an asset handle. Test: rename and duplicate the target, save, reload, reference holds.
4. **SP-2 + SP-25: correct start order and thread-free routines.** Two-pass create/start in `Scene::Start`; routines on
   saved bytecode frames instead of one OS thread each. Tests: cross-object order test; 10,000 routines run with no
   new threads (count `/proc/self/task`).
5. **SP-71 + SP-63: typed data assets and the missing setting kinds** (enum, colour, list, struct, curve, whole number),
   shared by script settings and data assets, all in `okay_api.json` value kinds so every language and visual scripts
   see them. Test: a Weapon data file edited, saved, loaded in Play, changed while playing and seen by the script.

---

## Visual scripting  (our feature map areas: 14.1-14.10, 24.3)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| VS-1 | Script Graph (flow graph) asset or embedded | Make logic with nodes | `.okayvs` graphs run by `NodeGraph` on a Visual Script component (14.1.6, 14.1.7) | Done | - | - | - |
| VS-2 | State Graph (state machine of graphs) | AI and game states | none in visual scripting; separate Animation state machine and Behaviour Trees (`BehaviorTreeRunner`) | Missing | A "states" graph kind: state boxes each holding a flow graph, transitions with conditions, on-enter/on-exit entries, live current-state highlight; saved in `.okayvs` | L | - |
| VS-3 | Subgraphs and reusable macros across files | Reuse logic | Functions inside one graph (14.3.1, Collapse to Function 14.1.16); "calling one from another graph file is not done" | Partial | Shared function graphs: a graph file's public functions callable from any graph (Call Function picks file + function), find references across project | M | - |
| VS-4 | Node library covers the scripting API (fuzzy finder lists every type member) | Find any API node | about 770 documented nodes (`docs/visual_scripting_nodes.md`); Engine API nodes generated from the shared table (14.7) = the 361 `Okay.*` entries; the 1,260 flat OkayScript builtins are not all nodes | Partial | Grows automatically with SP-92; add nodes for component handles (get/set any registered property) | M | Generated from one table |
| VS-5 | Fuzzy search, filter by dragged port type | Add nodes fast | Add Block list, pin-aware search ranking (14.1.12, 14.1.14) | Done | - | - | Exact-type first ranking |
| VS-6 | Node help | Read docs | help card, sentence under each node, pin tips (14.1.13) | Done | - | - | Better: plain sentences and examples |
| VS-7 | Variables: Flow, Graph, Object, Scene, Application, Saved | Keep state | Object, Scene, Global scopes (`VsDecl.hpp:26 VarScope`); per-call function locals | Partial | "Saved" scope (written with `Okay.Save` settings, survives restarts) and "this graph only" scope | S | - |
| VS-8 | Variable types incl. lists, dictionaries, custom types | Data | Number, Bool, Text, Vector3, Color, Object, List<T>, Map<T>, structs (`VsDecl`) | Done | - | - | Typed with checks |
| VS-9 | Object references in variables | Point at scene objects | `@Name` by name in declared defaults (`VsDecl.hpp:10`), `VsObject` holds instance id at run time | Partial | Defaults stored by GUID (same fix as SP-38) | S | - |
| VS-10 | Events: Start, Update, Fixed, Late, collisions, triggers, mouse, custom events, input | Entry points | On Start, On Update, On Key, timers, custom events, collision, overlap and mouse entries (14.3.5) | Done | - | - | - |
| VS-11 | Custom events between graphs and objects | Messages | custom events; `Okay.Events.send` reaches graphs as custom events (okay_api.md) | Done | - | - | Text scripts and graphs talk both ways |
| VS-12 | Coroutine flow (Wait nodes) | Delays | Wait, Timer, Delay nodes; suspended waits in `NodeGraph` | Done | - | - | - |
| VS-13 | Control flow: branch, switch, sequence, loops, select, once, toggle | Logic | Branch, Sequence, Once, Repeat, Toggle, Flip Flop, While, For Each, Break, Continue, Select, Chance (14.3) | Done | - | - | - |
| VS-14 | Switch on enum/string/int node | Many cases | Select exists; a Switch-on-text/number with many exits not confirmed | Unverified | Check the block table for a multi-exit switch; add one if missing | S | - |
| VS-15 | Typed ports with conversions | Safe wiring | `PinType`, `PinCompatible`, conversion hints, red pins on bad wires (14.2) | Done | - | - | - |
| VS-16 | Graph checker / warnings | Spot mistakes | `ValidateGraphText` with codes, Problems list, quick fixes (14.1.18, 14.2.2) | Done | - | - | Quick fixes Unity lacks |
| VS-17 | Debugging: live flow highlight, values on ports | See it run | lit wires, exec counts, wire value on hover (14.5.3, 14.5.6) | Done | - | - | - |
| VS-18 | Breakpoints, step, call stack, watch | Pause on a node | `VsDebug` breakpoints, step over/into/out, call stack, watches on a game fiber (14.5) | Done | - | - | Unity has no node breakpoints |
| VS-19 | Live editing during Play | Change while running | Save while paused/playing; the next event uses the saved graph (14.5.5); Save publishes to the running graph (14.9.4) | Done | - | - | - |
| VS-20 | Graph values kept across a live edit | Keep state | not stated for graph variables | Unverified | Test: object-scope variable keeps its value after Save during Play | S | - |
| VS-21 | Groups / comment frames, sticky notes | Organise | comment frames with colour, rename, resize (14.9.2) | Done | - | - | - |
| VS-22 | Reroute knots, align, distribute, auto-arrange | Tidy | knots, align, distribute, straighten, auto-arrange (14.1.15) | Done | - | - | Auto-arrange built in |
| VS-23 | Copy/paste between graphs, undo/redo | Edit | `VsMergeFragment` with fresh ids, `VsUndo/VsRedo` named steps (14.1.5, 14.9.1) | Done | - | - | - |
| VS-24 | Find references, bookmarks | Navigate | project-wide references, bookmarks, Graph Navigator (14.1.17) | Done | - | - | Unity has no project search for graphs |
| VS-25 | Compare with earlier version | Review changes | Compare panel against backups (14.1.19) | Done (window unverified) | - | - | Unity has none |
| VS-26 | Node codegen / performance (Unity VS is slow, a known pain) | - | interpreted `NodeGraph`; Graph to OkayScript export (14.8.1) misses object refs, functions, lists, scene/global variables, springs; Cooldown is a comment | Partial | Finish the export for every node kind; optionally run graphs from the generated bytecode in exports. Test: every node kind exported and run gives the same result as the graph | L | Graph to readable code |
| VS-27 | Custom nodes from code (Unit classes) | Extend | custom nodes in OkayScript, Lua or C# (24.3 packages 1-3); plugin nodes open | Partial | Packages 4 and 5 of 24.3 | M | Write a node in any language |
| VS-28 | Inspector-exposed graph variables per object | Tune per object | Variables panel and Inspector edit defaults (14.2.6) | Done | - | - | - |
| VS-29 | Graph inputs/outputs for subgraphs (ports) | Parameterise | Function signatures (`FunctionSig`) | Done | - | - | - |
| VS-30 | Node names copied from another engine | - | six renamed with aliases (14.10.9); "SendMessage, OnCollisionStay ..." family still to rename (13.11 Open) | Partial | Finish renames with `CanonicalNodeType` aliases (rule 19g) | S | - |
| VS-31 | UI event nodes (On Value Changed, On Hover, Set Progress, Focus) | UI logic | "not present (12.13)" per 14.4 Open | Missing | Add from `Okay.UI` entries + UI events as entries | S | - |
| VS-32 | Guided generation of graphs | - | OkayBuilder rules and "Build it for me" (14.10, Experimental) | Partial | Stage 5 mass tests | M | Unity has nothing like it |
| VS-33 | Mobile editing | - | touch editor for graphs in the OkaySpace app (14.9.5) | Partial | - | - | Unity has none |
| VS-34 | Two node tables (editor registry vs engine pin table) | - | a new node must be added in both (14.1 Open) | Partial | One table: editor registry reads `VsTypes` rows only | M | - |
| VS-35 | Standalone graph program | - | `OkaySpaceVisualScript.exe` (14.9.3), unverified on Windows | Partial | Build and run on Windows | S | - |
| VS-36 | Actions (no-code rule lists) | - | `ActionList` with conversion to graph (14.6); dead `DrawSimpleRules`, `VsCodeToHandlers` to delete | Partial | Delete the dead code (okaybuilder_audit) | S | Simpler than graphs for beginners |

**Unity pain points we can beat:**
- Unity Visual Scripting is slow (reflection per node): finish Graph to OkayScript export (VS-26) and run the bytecode.
- No breakpoints in Unity graphs: we have them (VS-18); add them to state graphs when VS-2 lands.
- Graph merge conflicts in teams: our text `.okayvs` format plus the Compare panel (VS-25); add a three-way merge tool from OkayBuilder's merge (14.10.4).
- Hard to find where a variable or event is used: project-wide references already exist (VS-24).

**Do first:**
1. **VS-2 State graphs.** New `states` section in `.okayvs`, runtime in `VisualScript/NodeGraph` (one active state per
   object, enter/exit entries, transition checks after `on_update`), canvas mode in `shared/VisualScriptAppCanvas.cpp`,
   current state lit in debug; save/load round trip in `vs_editor_model`; Okay API `Okay.Logic.state_of(object)`.
   Test: a three-state door graph reaches the right state under scripted input.
2. **VS-3 Shared function graphs** across files: Call Function picks a file; the runtime loads and caches it; find
   references includes callers. Test: two graphs call one function file; editing it changes both.
3. **VS-26 Complete graph-to-code export** for every node kind, and a test that runs each node both ways.
4. **VS-7 + VS-9 Saved scope and GUID object defaults** (shares SP-38 code).
5. **VS-34 One node table**, so new engine API entries become nodes with no second edit.

---

## Debugging and profiling  (our feature map areas: 1.10, 1.18, 13.12, 14.5, 15.11, 23.1-23.4)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| DB-1 | Console: info/warning/error filters with counts | Read logs | `editor/ConsolePanel.*` over `ConsoleModel` with level filters and counts (15.11.1) | Done | - | - | - |
| DB-2 | Collapse identical messages | Reduce spam | Collapse toggle with `x37` count and newest time | Done | - | - | Remembers the newest time |
| DB-3 | Search and filter by text | Find a message | search box, category dropdown | Done | - | - | Categories (Unity has none) |
| DB-4 | Stack trace per message, clickable frames | Find the cause | `ConsoleEntry` has message, source object/script/line/column, no stack (`engine/include/okay/Debug/ConsoleModel.hpp:31-73`) | Partial | Add `stack` (list of file:line:function) filled by every script VM on runtime errors and by `Okay.log`; details pane lists frames, click opens the Script Editor at the line | M | One stack format for 5 languages and graphs (graph frames name the node) |
| DB-5 | Double-click opens the script at the line | Jump to code | Open Script button; click selects the source object | Done | - | - | - |
| DB-6 | Error Pause; Clear on Play / on Build / on recompile | Stop on first error | Error Pause exists; clear options not confirmed | Partial | "Clear on Play" and "Clear on reload" toggles in the Console menu | S | - |
| DB-7 | Log to file, player log location | Read a player's log | `Log::OpenFile` with rotation (1.10.2); player writes a log | Done | - | - | Rotation built in |
| DB-8 | Editor/player log categories with per-category levels | Quiet one system | `Log::Configure("info,net=trace")`, `$OKAY_LOG` | Done | - | - | Unity lacks per-category levels |
| DB-9 | Problems / compile errors list | See all errors | Problems panel with Fix actions (15.11.8) | Done | - | - | Fix buttons |
| DB-10 | Profiler window: CPU usage with hierarchy view (self/total/calls) | Find slow code | `DrawProfiler` (`editor/main.cpp:24995`) on `Core/Profiler`: pause and scrub 240 frames, per-section self/total/calls/min/avg/max | Done | - | - | Plain-language diagnosis line |
| DB-11 | Timeline view (per thread bars over time) | See threads and waits | sections are a table; no per-thread timeline in the window; Chrome trace export exists in code but has no button (23.1 Status) | Partial | A timeline view from `FrameHistory` with one row per thread (job workers, audio, loader), zoom and drag; an "Export trace" button calling `Profiler::ExportChromeTraceToFile` | M | - |
| DB-12 | Profiler history length, save/load captures (.data) | Compare runs | 240-frame ring (4 s at 60 fps); CSV copy of one frame | Partial | Window reads `FrameHistory` (600+ frames), Save/Open capture files, compare two captures | M | - |
| DB-13 | GPU module (real GPU timings) | Find GPU cost | "GPU" line is CPU time around the render call (23.1.4); `GpuScope` is called only in the old GL/D3D11 renderers (`engine/src/Render/GLRenderer.cpp:310`), which are being deleted (rule 19h); nothing in `engine/src/Render/OkayRenderer/` | Partial | GPU timer queries per OkayRenderer view (bgfx gives per-view GPU times) shown per pass | M | - |
| DB-14 | Rendering module: draw calls, batches, set-pass, triangles, vertices, textures memory | Rendering cost | objects, triangles, particles counts; texture list with sizes and budget in the Profiler | Partial | Draw calls, state changes, shader switches, mesh and buffer memory from OkayRenderer stats | M | Texture budget built in |
| DB-15 | Memory module and Memory Profiler snapshots (by type, by object, diff, leaks) | Find leaks | `MemoryTracker` with categories, peaks, snapshot diff exists; textures report into it; no memory window (23.2) | Partial | Memory window: categories, totals, process memory, snapshot and compare; producers for meshes, audio, scripts (VM heap), physics | L | - |
| DB-16 | Physics module (bodies, contacts, step time) | Physics cost | `Physics.2D` / `Physics.3D` sections only | Partial | Counters: active bodies, sleeping, contacts, queries per frame | S | - |
| DB-17 | Audio module (voices, DSP load, clips memory) | Audio cost | none | Missing | Counters from the mixer: playing voices, virtual voices, mix time, clip memory | S | - |
| DB-18 | UI module, Network module, File access, Asset loading | Other costs | Net panel shows bytes and messages per object (15.11.5) | Partial | Profiler rows for UI layout/draw, asset loads with file names and time | M | - |
| DB-19 | Script cost per script / per object; ProfilerMarker in user code | Find the slow script | one `Scripts.Update` section for all scripts (`engine/src/Scene/Scene.cpp:461`); no marker call for scripts | Missing | A section per script file (and per object when expanded) from `ScriptComponent::Update`; `Okay.Debug.measure("name") ... end` scopes in every language | S | - |
| DB-20 | Deep profiling (every function call) | Find hot functions | none | Missing | Opt-in VM call counting: the bytecode VM times each function call (enter/exit) into profiler sections; also for graph nodes | M | Works without rebuilding the game |
| DB-21 | Profile a built player (connect over network, autoconnect) | Profile on device | profiler runs inside the editor process only | Missing | Development player streams frames over a socket; the editor's Profiler lists "Local editor / players on network"; Windows player first | L | - |
| DB-22 | Frame Debugger (step through draw calls, see state and targets) | Find a rendering bug | `DrawCallRecorder` fed by old renderers, no window (23.3) | Partial | Recorder fed by OkayRenderer; a window to step draws, show the target at that draw, shader and uniforms | L | - |
| DB-23 | Script debugger: breakpoints, step, call stack, locals, watches, conditional | Debug code | `ScriptDebugger` for OkayScript, C#, Lua, JS; Script Editor F9/F10/F11 (13.12) | Done | - | - | One debugger for 5 languages and graphs |
| DB-24 | Breakpoint list, hit counts, log points, break on exception | Manage breakpoints | stop on errors yes; no breakpoint list (13.12 Open), no hit counts or log points | Partial | Breakpoints panel; `hits >= n`; "print instead of stop" | S | - |
| DB-25 | Attach external IDE debugger (VS / Rider / VS Code) | Debug in favourite IDE | VS Code extension has LSP, no debug adapter (`tools/okayscript-vscode/package.json`) | Missing | Debug Adapter Protocol server over `ScriptDebugger` in editor and dev player | M | - |
| DB-26 | Debug a built (development) player | Breakpoints on device | none | Missing | Same socket as DB-21 carries debugger commands | M | - |
| DB-27 | Development build: in-game console with errors, `Debug.developerConsoleVisible` | See errors in a build | player has a backquote console, typed commands, cvars, on-screen error list (`player/PlayerRun.cpp:120-170`, `ConsoleHost`) | Done | - | - | Typed commands and cvars built in |
| DB-28 | Register console commands from scripts | Cheats, test commands | `Console::Register` in C++ only | Missing | `Okay.Debug.command("give_gold", "handler")` and `Okay.Debug.setting` cvars from scripts | S | - |
| DB-29 | Stats overlay in game (FPS, ms, batches) | Quick check | Editor Stats panel and frame-time overlay (15.11.10); `DebugStatsOverlay` library, not shown in player (23.1 package 5) | Partial | F3 overlay in the development player from `DebugStatsOverlay` | S | - |
| DB-30 | Debug drawing (Debug.DrawLine, Gizmos) | See vectors and zones | physics debug draw (6.5); nothing for scripts | Missing | Same as SP-81 | M | - |
| DB-31 | Crash reports | Find crashes | Crash Log panel, crash handler, hang watchdog (15.11.2, 15.11.11) | Done | - | - | Hang watchdog with stacks (Unity has none) |
| DB-32 | Physics debugger window (contacts, queries visualised) | Physics bugs | physics queries debug draw (6.5) | Partial | (physics area) | M | - |
| DB-33 | Live variable watch | Inspect values | visual-script variable watch (15.11.6); script locals only when stopped | Partial | Live watch list for script settings and globals during Play without stopping | S | - |
| DB-34 | Editor speed profiling (editor loop) | Slow editor | frame-time overlay with where the editor frame goes, slow-frame log (15.11.10) | Done | - | - | - |

**Unity pain points we can beat:**
- Deep profiling in Unity needs a rebuild and slows everything 10x: our VM can count calls when asked, per script (DB-20).
- Stack traces in Unity are long and noisy: one short stack per error, the script line first, engine frames hidden (DB-4).
- Profiling a phone needs a cable and setup: one "players on the network" list, same window (DB-21).
- One debugger for all script languages and graphs already exists (DB-23).
- Hang watchdog writes what the main loop was doing (DB-31).

**Do first:**
1. **DB-19 Per-script cost and script markers.** In `ScriptComponent::Update/LateUpdate/Fire` open a profiler scope named
   after the script file (and object when "per object" is on); add `Okay.Debug.measure` to `okay_api.json`. Shows in the
   existing Profiler window. Test: `profiler` test with two scripts of different cost, sections named and ordered.
2. **DB-4 Stack traces in the Console.** `ConsoleEntry` gets a frames list; OkayScript (`DebugStack` exists in
   `okayscript/include/okayscript/Debug.hpp`), C#, Lua, JS and graphs fill it on errors; details pane with clickable
   frames. Test: error two calls deep in each language shows three frames with lines.
3. **DB-11 + DB-12 Timeline and longer history.** Window reads `FrameHistory`, adds a thread timeline, an Export trace
   button and save/open captures. Test: capture saved and reopened shows the same sections.
4. **DB-13 + DB-14 OkayRenderer GPU and rendering counters.** bgfx per-view GPU times and draw counts into the Profiler
   (only in OkayRenderer's backend folder, rule 19h). Test: a scene with 3 views reports 3 GPU rows above zero.
5. **DB-21 + DB-26 Development player connection.** One socket in the development player for profiler frames and
   debugger commands; the editor lists players; Windows first. Test: headless player on localhost streams 100 frames
   and stops at a breakpoint.

# Group: Physics, animation, characters, navigation

_Gap analysis: Physics [PH], Animation and IK [AN], Character controllers [CC], Navigation and NPCs [NV] (research pass, 2026-12-14)_

Research only, 2026-12-14. Unity side: from memory of the public Unity Manual and Scripting Reference (no live web docs
were fetched). OkayEngine side: read from the code on main (headers in `engine/include/okay/**`, `editor/main.cpp`,
`editor/AnimatorWindow.cpp`, `editor/NavigationWindow.cpp`, `scripts/okay_api.json`) and the feature map pages
`docs/feature_map/04-*`, `05-*`, `06-*`, `09-*`. Paths below are short: `Physics/X` = `engine/include/okay/Physics/X.hpp`,
`Components/X` = `engine/include/okay/Components/X.hpp`, `AI/X` = `engine/include/okay/AI/X.hpp`.

Status words: **Done** (same depth or better, tested), **Partial** (exists, named options or steps missing),
**Missing**, **Unverified** (code exists, not wired to the editor, runtime, saving or scripting, or not tested).

Three things hold for every row unless the row says otherwise:
- Everything is tested headless on Linux only; nothing in these areas has been run in the editor window on Windows.
- The one script API (`scripts/okay_api.json`, used by OkayScript, C#, Lua, JavaScript) is thin here: Physics has 22
  entries (no layer mask on `ray`, no shape casts, no joints), Animation 8 (parameters and states only: no clip play, no
  layer weight, no IK), Navigation 12 (no path query, no sample, no area mask). The older OkayScript builtins
  (`raycast_hit`, `box_cast`, `capsule_cast`, `ik_*`, `anim_*`) cover more but are not in the shared API.
- Multi-object editing exists in the Inspector (`editor/InspectorPanel.cpp` shows "Mixed"), but the physics, joint and
  animation inspectors are hand-written blocks in `editor/main.cpp`; whether they edit several objects at once is
  unverified.

---

## Physics and collision 3D and 2D  (our feature map areas: 6.1, 6.2, 6.3, 6.4, 6.5, 6.7, 6.8, 5.8)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| PH-1 | Rigidbody body types (dynamic, kinematic, static) | Ticks Is Kinematic or removes the body | `Physics/Rigidbody3D` `BodyType` Dynamic/Kinematic/Static; inspector radio | Done | - | - | One explicit type instead of a bool plus "no body" |
| PH-2 | Mass, linear and angular drag | Types numbers | `mass`, `drag`, `angularDrag` | Done | - | - | - |
| PH-3 | Automatic centre of mass, overridable | Sets centerOfMass from script | Centre of mass worked out from the shape (`MassShape` in `Physics/Collider3D`); no override field | Partial | Add `centreOfMass` (auto or a local point) to Rigidbody3D, saved, shown as a gizmo dot you can drag | S | Gizmo to drag it, which Unity lacks |
| PH-4 | Automatic inertia tensor, overridable | Sets inertiaTensor / rotation | Real inertia from shapes; no override | Partial | Add "Spin resistance" override (3 numbers) and a "Lock to shape" default | S | - |
| PH-5 | Use gravity on or off | Ticks Use Gravity | `gravityScale` (0 = off, any number) | Done | - | - | Per-body scale in 3D, not only 2D |
| PH-6 | Interpolate / extrapolate per body | Picks None, Interpolate, Extrapolate | Scene-wide `interpolatePhysics` + `Physics/PoseHistory`; no per-body choice, no extrapolate | Partial | Per-body "Smoothing: Project / Off / Interpolate / Predict" field; predict = extrapolate | S | Project-wide default with per-body override; jitter test `controller_interpolation` already exists |
| PH-7 | Collision detection modes (Discrete, Continuous, Continuous Dynamic, Continuous Speculative) | Picks a mode per body | `continuousCollision` bool; the core always uses speculative contacts (`Physics/Physics3D` comment) | Partial | Keep one bool but explain it; add "Sweep against moving bodies too" for bullet-vs-moving-target; test a fast ball vs a spinning paddle | M | Tunnelling is caught by default, no mode to pick |
| PH-8 | Constraints: freeze position X/Y/Z | Ticks boxes | `freezeX/Y/Z` | Done | - | - | - |
| PH-9 | Constraints: freeze rotation X/Y/Z separately | Ticks three boxes | One `freezeRotation` bool (default on) | Partial | Three rotation locks in Rigidbody3D and the core (`Physics/Core/World` already has per-axis joint locks); inspector row | M | - |
| PH-10 | Max angular velocity, max depenetration velocity | Script properties | Missing (`maxFallSpeed` exists for falls only) | Missing | Add `maxSpin` and `maxPushOutSpeed`; clamp in the core step | S | - |
| PH-11 | Sleep threshold per body, sleeping state, WakeUp/Sleep | Script calls | `allowSleep`, `sleeping`, `WakeUp()`; scene-wide `SetSleep(linear, angular, seconds)` | Partial | Add `Sleep()` and a per-body threshold; script `sleep`/`wake` | S | Island sleeping is tested and deterministic |
| PH-12 | Solver iterations per body | Sets solverIterations | Scene-wide `solverIterations` 4-30 only | Partial | Per-body override for chains and ragdolls | S | - |
| PH-13 | MovePosition / MoveRotation for kinematic bodies (pushes others correctly) | Calls in FixedUpdate | Missing: kinematic bodies are moved by setting the Transform; `docs/status/UNFINISHED.md` row 99: a kinematic wall pushes the player through a static wall | Missing | `MoveTo(pos, rot)` on Rigidbody3D/2D that sets a target the core reaches with a velocity, so contacts see the speed; test the wall case | M | Fixes a bug class Unity users also hit when they move Transforms |
| PH-14 | AddForce with 4 force modes; AddTorque; AddForceAtPosition; AddRelativeForce/Torque | Script calls | `ForceMode` 4 modes, `AddForce`, `AddTorque`, `AddForceAtPosition`; no relative versions; `AddTorque` has no mode | Partial | Add local-space force and torque, torque modes | S | - |
| PH-15 | AddExplosionForce (force, centre, radius, upwards modifier, mode) | Script call | `AddExplosionForce` with linear falloff; up bias added to direction; no mode; `Physics/Rigidbody3D` | Partial | Add mode and "lift point below centre" semantics; offer an Explosion toy (exists: `Components/PhysicsToys`) | S | No-code Explosion toy |
| PH-16 | Velocity, angularVelocity read/write; GetPointVelocity | Script | Fields public; no point velocity | Partial | `PointVelocity(worldPoint)` | S | - |
| PH-17 | Rigidbody2D: body types, mass, drag, gravity scale | Inspector | `Physics/Rigidbody2D` | Done | - | - | - |
| PH-18 | Rigidbody2D: freeze X / Y position, simulated flag, use auto mass, collision detection, sleep mode, interpolate | Inspector | Only `freezeRotation`, `continuousCollision`, `allowSleep` | Partial | Add freeze X / Y, "Simulated" on/off, auto mass from density, interpolate per body | M | - |
| PH-19 | Box, sphere, capsule colliders with centre, size, direction | Add Component | `BoxCollider3D`, `SphereCollider3D`, `CapsuleCollider3D` (axis 0/1/2), `offset` | Done | - | - | - |
| PH-20 | Mesh collider, concave static | Add Component, drop a mesh | `Physics/MeshCollider3D`: exact triangles through a BVH | Done | - | - | Dynamic body on a mesh automatically becomes its hull |
| PH-21 | Mesh collider "Convex" option and cooking options | Ticks Convex | Automatic hull when the body is dynamic; `ConvexHullCollider3D` capped at 4096 points | Done | - | - | Also cylinder, cone, plane, heightfield, compound (Unity has none of the first three) |
| PH-22 | Wheel collider (suspension, friction curves, motor and brake torque) | Adds four Wheel Colliders | Missing as a collider; `Components/VehicleController` has ray suspension and arcade grip | Missing | "Wheel" component: spring, damper, travel, radius, side and forward grip curves, motor, brake, steer; uses the core's ray; test a car parked on a 20 degree slope holds | L | Could ship with a ready Car template (we have the arcade one) |
| PH-23 | Terrain collider | Automatic on terrain | `HeightfieldCollider3D` up to 2049 samples, copy from Terrain; terrain ground-follow | Done | - | - | - |
| PH-24 | Collider is trigger | Ticks Is Trigger | `isTrigger` | Done | - | - | - |
| PH-25 | Collider contact offset | Number | `contactOffset` | Done | - | - | - |
| PH-26 | Layer overrides per collider (include/exclude layers) and per body | Two layer masks | `layer` plus `triggerLayers` (triggers only), `triggerTag` | Partial | Add `collideWith` and `ignoreLayers` masks for solid contacts too | S | Trigger tag filter (Unity has none) |
| PH-27 | Collider provides contacts / enabled toggle | Ticks | `enabled` via Component | Done | - | - | - |
| PH-28 | Edit Collider handles in the Scene view | Clicks Edit Collider, drags dots | `ColliderHandlesFor` in `editor/main.cpp:1830`, `editor/SceneViews.cpp:3882` | Done | - | - | Fit to Object button (`Physics/ColliderFit`) and `autoFit` |
| PH-29 | Compound colliders from children | Child colliders under one body | `compoundChildren` ("Use Child Colliders") and `CompoundCollider3D` (up to 1024 parts) | Done | - | - | Mass and balance for the whole shape |
| PH-30 | Physics Material asset (dynamic and static friction, bounciness, combine modes) | Creates asset, drags onto collider | `Physics/PhysicsMaterialAsset` `.okayphysmat`, 14 presets, `Components/PhysicsSurface`; per-collider override with 5 combine rules | Done | - | - | Density, sounds, effects and surface names in the same asset; presets |
| PH-31 | Drag a material onto a collider in the Scene view | Drag and drop | Not checked: material set through the Inspector section | Unverified | Accept `.okayphysmat` drops on an object in Scene and Hierarchy | S | - |
| PH-32 | Layer collision matrix in Project Settings | Ticks a triangle of boxes | Engine has it (`Scene::SetLayerCollision`, presets, `layermatrix` scene record); **no editor UI draws it** (grep finds no caller in `editor/` or `okayui/`) | Missing (editor) | A matrix grid in Project Settings > Physics with row/column names from Tags and Layers, presets buttons, undo, saved with the project | M | Presets (Everything, Nothing, Same layer only) and named groups |
| PH-33 | Separate 2D and 3D matrices | Two settings pages | One matrix drives both (`Scene.cpp:1385`) | Partial | Keep one by default, allow "2D differs" | S | One matrix is simpler |
| PH-34 | Ignore collision between two colliders / two layers at run time | Physics.IgnoreCollision | Layers only; no collider pair | Missing | `IgnorePair(a, b, on)` in Physics3D and Physics2D, kept by the core broad phase; script call | S | - |
| PH-35 | Gravity setting (2D and 3D) | Project Settings | Project Settings > Physics gravity 2D and 3D, applied to the scene | Done | - | - | - |
| PH-36 | Default solver iterations, velocity iterations | Project Settings | Solver iterations 4-30 | Partial | Expose velocity iterations if the core has them | S | - |
| PH-37 | Bounce threshold, sleep threshold, default contact offset, max angular speed defaults | Project Settings | Not exposed (sleep set from code) | Missing | Add these four to Project Settings > Physics | S | - |
| PH-38 | Fixed timestep, maximum allowed timestep | Time settings | Steps per second (project), `maxPhysicsCatchUp`, `Scene::StepPhysics` | Done | - | - | Plain "steps per second" |
| PH-39 | Simulation mode (FixedUpdate, Update, Script) and Physics.Simulate | Project setting, manual stepping | Always fixed step; no manual step for scripts | Missing | "When physics runs: Fixed steps / Every frame / By script" + `physics_step(dt)`; needed for replays and prediction | M | Determinism test exists (`physics3d_determinism`), so manual stepping is replay-safe |
| PH-40 | Multiple physics scenes (local physics scene, prediction) | CreateScene with LocalPhysicsMode | Each Scene owns its own Physics3D | Partial | Allow a scene to run a separate physics world for trajectory preview | M | - |
| PH-41 | Auto sync transforms | Setting | Not needed: queries sync the tree at every call (`SyncQueryIndex`) | Done | - | - | No stale-query trap |
| PH-42 | Raycast, RaycastAll, Linecast with layer mask, max distance, trigger interaction | Script | `Physics3D::Raycast/RaycastAll/Linecast` with mask, triggers, ignore object, `IgnoreHierarchy` | Done | - | - | Ignore own hierarchy built in |
| PH-43 | SphereCast, BoxCast, CapsuleCast (+All) | Script | All six in `Physics/Physics3D` | Done | - | - | - |
| PH-44 | OverlapSphere, OverlapBox, OverlapCapsule, CheckSphere/Box/Capsule | Script | Overlap three; no Check (bool) variants | Partial | Cheap `Any*` bool variants that stop at the first hit | S | - |
| PH-45 | Non-allocating query variants | Script | Return `std::vector` each call | Partial | Overloads that fill a caller buffer; matters for C# and OkayScript loops | S | - |
| PH-46 | Hit data: triangle index, texture coordinate, barycentric, collider, rigidbody, articulation | Read RaycastHit | `RaycastHit3D`: collider, object, point, normal, distance | Partial | Add `triangle`, `uv`, `body` to hits on mesh colliders and terrain | S | - |
| PH-47 | ClosestPoint, ComputePenetration | Script | `ClosestPoint` scene-wide, `ResolveSphere`, `ResolveCapsule` | Partial | Per-collider `ClosestPointOn(collider, p)` and pairwise `Penetration(a, b)` | S | - |
| PH-48 | Batched queries on worker threads (RaycastCommand) | Jobs | Missing (no job system in use, foundations_gap row 2) | Missing | After the job system: a batch ray call | L | - |
| PH-49 | 2D queries: Raycast, Linecast, OverlapPoint/Circle/Box/Capsule, Circle/Box/CapsuleCast, contact filter | Script | All in `Physics/Physics2D`; no contact filter object (depth, normal angle) | Partial | A filter struct (layer, depth range, normal angle range, triggers) for 2D queries | S | - |
| PH-50 | Collision callbacks Enter / Stay / Exit 3D and 2D | Script methods | `OnCollisionEnter3D` etc. (`Scene/Component.hpp:91`); shared hooks `on_hit_begin/continue/end` | Done | - | - | Plain hook names for every language |
| PH-51 | Trigger callbacks Enter / Stay / Exit | Script methods | Yes, plus `CurrentTrigger()` point and normal | Done | - | - | Unity gives no trigger point |
| PH-52 | Contact data: all contact points, impulse, separation, both colliders | Collision.contacts, impulse | `Collision3D`: one point, normal, depth, impact speed, relative velocity, surface pair; no list, no impulse | Partial | `contacts[]` (up to 4) and `impulse` from the solver | M | Surface pair on every contact (play the right sound) |
| PH-53 | Callbacks when a body is kinematic vs static, trigger vs kinematic rules | Matrix in docs | Not documented | Unverified | Write the table into `docs/physics/physics.md` and a test per pair | S | - |
| PH-54 | Contact modification events | Script hook before solving | Missing | Missing | `on_contact_modify` hook (change friction, ignore one contact): one-way platforms in 3D, conveyor | M | - |
| PH-55 | Fixed joint | Add Fixed Joint | Joint3D Pin (weld) | Done | - | - | - |
| PH-56 | Hinge joint (motor, limits, spring, bounciness) | Add Hinge Joint | Joint3D Hinge: motor, limits; no hinge spring, no limit bounce | Partial | Hinge spring (target angle) and limit bounciness | S | - |
| PH-57 | Spring joint (spring, damper, min/max distance, tolerance) | Add Spring Joint | Joint3D Spring: spring, damper, rest length; no min/max | Partial | Min and max distance | S | - |
| PH-58 | Character joint (twist and swing limits) | Add Character Joint | Joint3D ConeTwist and Ball with drives (`Components/Joint3D`); **the hand-made inspector lists only 5 modes** (`editor/main.cpp:14771`), Ball and ConeTwist and drives cannot be picked there | Partial | Add Ball and Cone Twist to the inspector with swing 1/2, twist limits and drive fields | S | Drive by frequency and damping ratio (scales with limb size) |
| PH-59 | Configurable joint (6 axes locked/limited/free, drives, target position/rotation, projection) | Add Configurable Joint | Core has `JointType::SixDof` (`Physics/Core/World.hpp:102`); no component mode | Missing (component) | Joint3D mode "Custom": per axis Locked/Limited/Free, linear and angular limits, drives, target pose | M | - |
| PH-60 | Joint anchor, connected anchor, auto configure, axis, secondary axis | Inspector and gizmo | `anchor`, `autoConfigure`, `axis`; no connected anchor, no secondary axis; anchor is a world point | Partial | Local anchors on both sides with Scene handles | M | - |
| PH-61 | Break force and break torque; OnJointBreak | Numbers, callback | `breakable`, `breakForce` is a stretch length, not a force; no torque; no event | Partial | Break by real force and torque from the solver; `on_joint_break` hook | S | - |
| PH-62 | Enable collision between connected bodies, enable preprocessing, mass scale | Ticks | Missing | Missing | Three fields on Joint3D | S | - |
| PH-63 | Several joints on one object | Add Component twice | Add Component hides Joint 3D once one exists (`editor/main.cpp:23305`) | Missing | Allow many; each listed in the inspector | S | - |
| PH-64 | Connect joints by reference (drag object) | Drag into Connected Body | `ConnectTo` by guid, `connectedBody` name field in the inspector | Partial | Object picker and drag target in the inspector | S | Copies of templates keep linking their own copy (`jointat`) |
| PH-65 | Joint gizmos (anchor, axis, limits arc) | Scene view | Orange lines in the physics debug view (`SceneViews.cpp:2567`); no editable limit arcs | Partial | Draw hinge arc and cone, drag limits | M | - |
| PH-66 | 2D joints (distance, fixed, friction, hinge, relative, slider, spring, target, wheel) | Add Component | `Components/Joint2D` Distance, Spring, Pin, Hinge | Partial | Add Slider, Wheel, Friction, Relative, Target modes to Joint2D | M | - |
| PH-67 | 2D effectors (area, buoyancy, point, platform, surface) | Add Effector | One-way edges (`EdgeCollider2D.oneWay`); 3D toys (Force Field, Gravity Zone, Conveyor) are 3D only | Partial | Make the Physics Toys work on 2D bodies; one-way for box and polygon colliders | M | Toys as ready objects |
| PH-68 | 2D colliders: box, circle, capsule, polygon, edge, composite, tilemap, custom | Add Component | All except custom (`Physics/Collider2D`, `Components/TilemapCollider2D`) | Done | - | - | - |
| PH-69 | Physics Debugger window (shapes, contacts, queries, filters) | Window > Analysis | View > Scene Overlays > Physics Debug: colliders, triggers, contacts, script rays | Partial | Filters by layer and body state (sleeping in another colour), 2D bodies (feature map 6.1 Open: draws no 2D bodies) | S | Script rays drawn (Unity needs Debug.DrawRay) |
| PH-70 | Physics profiler (bodies, contacts, islands, ms) | Profiler module | `PhysicsStepStats`, Profiler category "Physics" | Partial | Show stats in the Profiler window rows | S | - |
| PH-71 | Cloth component (skinned mesh, constraints, colliders, wind) | Add Cloth | Missing (`docs/status/UNFINISHED.md` says cloth and soft bodies not started) | Missing | Cloth part: particle grid from a skinned mesh, painted pin weights, sphere/capsule colliders, wind from `Components/WindZone` | L | Use the existing WindZone |
| PH-72 | Articulation bodies (reduced-coordinate chains, drives) | Add Articulation Body | Missing | Missing | After PH-59: a stiff chain solver for robot arms | L | - |
| PH-73 | Ragdoll wizard (make ragdoll from a humanoid) | GameObject > 3D > Ragdoll... | Ragdoll component builds bodies on the physics core (`Animation/RagdollPhysics`); imported rigs untested | Partial | Test on imported humanoid rigs; show and edit each limb's body and joint | M | Active ragdoll, balance and get-up built in |
| PH-74 | Save and load of all physics components | Scene/prefab | Scene records for bodies, colliders, joints, materials; `physics_deep_save` test | Done | - | - | - |
| PH-75 | Duplicate a jointed pair keeps links | Duplicate | `jointat` records (feature map 6.3.5) | Done | - | - | Unity keeps the link to the original |
| PH-76 | Undo for physics edits | Ctrl+Z | Inspector pushes undo | Done | - | - | - |
| PH-77 | Visual script nodes for physics | (Unity Visual Scripting) | Raycast, casts, overlap nodes (`physics2d_casts`) | Done | - | - | - |
| PH-78 | Unified script API for physics: masks, casts, joints, contacts list | C# | 22 entries; `ray` has no mask | Partial | Add mask and trigger args, sphere/box/capsule cast, joint break, contacts | M | One API for all languages |
| PH-79 | Soft bodies | (none built in) | Missing | Missing | After cloth | L | Unity has none |
| PH-80 | Destructible / fracture | (none built in) | Voxel blocks only (`Components/Destructible`) | Partial | Pre-fractured mesh pieces from a cut tool | L | Unity has none built in |

**Unity pain points we can beat:**
- Moving a kinematic body by its Transform silently breaks contacts; make "move by target" the only way (PH-13).
- The layer matrix is a 32x32 triangle with tiny boxes; offer presets and named groups ("Player vs Enemies") (PH-32).
- Joint anchors are hard to see; draw limits as arcs you drag (PH-65).
- Contact sounds need scripting; our surface pair on every contact already gives the sound (PH-52).
- Unity gives no trigger contact point; we already do (PH-51).
- Deterministic stepping is already tested here; use it for replays and manual stepping (PH-39).

**Do first:**
1. **PH-32 Layer matrix editor.** `okayui` Project Settings > Physics page (next to `DrawPhysicsSettingsOkayUI`), reads layer
   names from Tags and Layers, calls `Scene::SetLayerCollision` / presets, saves to the project settings and the scene's
   `layermatrix` record; undo. Script: `set_layers_collide(a, b, on)` in `scripts/okay_api.json`. Test: an OkayUI model
   test that ticks a box and checks `LayersCollide` and the saved file.
2. **PH-13 Move kinematic bodies by target.** `Physics/Rigidbody3D` and `Rigidbody2D` `MoveTo`, core sets velocity from
   the target; `PhysicsToys` moving platform and doors use it; script `move_body(pos, rot)`. Test: the
   `player_audit` case (kinematic wall vs player vs static wall) no longer pushes through.
3. **PH-58 / PH-59 / PH-63 Joints finished.** Inspector rows for Ball, Cone Twist, drives, a "Custom" 6-axis mode over
   the core's SixDof, several joints per object, object picker for the partner. Saved as today; script `joint_*`.
   Test: a cone-twist limb stays inside its cone under a push; two joints on one door.
4. **PH-61 / PH-52 Real break force and contact lists.** Break by solver impulse / dt, `on_joint_break` hook in all
   languages; `Collision3D.contacts` and `impulse`. Test: a 10 kg weight breaks a 50 N joint, a 1 kg does not.
5. **PH-22 Wheel.** A Wheel component on the core's rays with grip curves, motor, brake; a car template using it.
   Test: a car parked on a slope does not creep; braking distance at 20 m/s within 5 percent of the hand-worked value.

---

## Animation and IK  (our feature map areas: 5.1-5.13, 10.1)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| AN-1 | Animation clip asset with curves on any property | Records in the Animation window | Object clips drive the Transform of their own object only (`Components/Animator` comment: position, rotation, scale tracks); imported clips drive bones and blend shapes | Partial | Property tracks by path: child object + component + field (light intensity, material colour, any registry property); uses the property registry | L | - |
| AN-2 | Animate child objects from one clip (hierarchy paths) | Clip on the parent | Missing for object clips | Missing | Track path "Child/Grandchild" in the clip format | M | - |
| AN-3 | Curves: tangent modes (auto, clamped, free, linear, constant, broken, weighted) | Right-click a key | `Animation/AnimationCurve`: smooth (monotone cubic) or linear per curve; cubic tangents on import | Partial | Per-key tangent mode including Constant (step) and broken tangents, weights; editor menu | M | - |
| AN-4 | Wrap modes (once, loop, ping-pong, clamp forever) | Clip settings | `Wrap` Clamp, Loop, PingPong; clip `loop` | Done | - | - | - |
| AN-5 | Animation window: dope sheet, curve editor, record, add property, preview | Window > Animation | `editor/AnimationTab.cpp`: dope sheet, curves, Record, onion skin, presets | Partial | "Add property" picker (needs AN-1); box select and scale keys; no UI test exists | M | Onion skin and one-click presets (Bob, Spin, Pop In...) |
| AN-6 | Keyframe shortcuts (K key, next/prev key, frame step) | Shortcuts | Not checked | Unverified | List and test the timeline shortcuts | S | - |
| AN-7 | Animation events with function name and parameter (float, int, string, object) | Event marker | `AnimationClip::Event` time + name only; reaches `on_animation_mark` | Partial | Add one value per event (number, text, object) | S | One hook name in every language |
| AN-8 | Clip import settings: split takes, loop time, loop pose, cycle offset, root bake (rotation, Y, XZ), mirror, additive reference pose, masks, curves, events | Model import inspector | Model Animator clip tools: Rename, Duplicate, Split, Reverse, Scale Time, Bake In-Place, events | Partial | Loop pose fix, cycle offset, per-axis root bake (rotation / height / ground), additive reference frame, saved per clip | M | - |
| AN-9 | Clip compression and error tolerances | Import settings | Keyframe reduction (`AnimationClip` reduce by angle); no runtime compression; three clip formats (foundations_gap row 13) | Partial | One clip format first, then quantised keys | L | - |
| AN-10 | Animator Controller as a shared asset | Create > Animator Controller, drag to many characters | Graph lives inside each AnimStateMachine component; no `.okayanimator` reader (only listed in `Core/BuildPipeline.cpp:316`) | Missing | Save/load the graph as a file; component references it; edits reach every user; "Make unique" button | M | - |
| AN-11 | Override controller (swap clips, keep graph) | Create Animator Override Controller | Missing (slot fallback clips per state exist) | Missing | A clip-swap table on the component over a shared graph (needs AN-10) | M | Locomotion slots already auto-map by name |
| AN-12 | States: motion, speed, speed parameter, mirror, cycle offset, foot IK, write defaults, tag | State inspector | speed, speedParam, loop, mirror, rootMotion, ikWeight/curve, lookWeight, enter/exit events, fallback clip, interruptible; no cycle offset parameter, no tag | Partial | `cycleOffsetParam`, `mirrorParam`, `tag` | S | Per-state IK weight curves (Unity has a single tick box) |
| AN-13 | Transitions: conditions (float >/<, int >/</==/!=, bool, trigger), exit time, fixed duration, offset, interruption source, ordered interruption, solo/mute | Transition inspector | Conditions: Float >/<, Bool, Trigger, Int ==/!=, Always, OnClipEnd; exit time, blend seconds, offset, five interruption modes, mute, sync phase, priority order | Partial | Int > and <; blend as normalized time option; solo | S | Sync phase (keep feet in step) and OnClipEnd built in |
| AN-14 | Any State, Entry, Exit nodes | Graph | Any State, entry state; no Exit node | Partial | Exit node (needs AN-15) | S | - |
| AN-15 | Sub-state machines (nested graphs) | Create Sub-State Machine | Missing | Missing | Group node holding its own states, entry, exit; window breadcrumbs | L | - |
| AN-16 | Blend trees 1D | Create Blend Tree | 1D thresholds, thresholds from clip speed, match speed | Done | - | - | Speed matching |
| AN-17 | Blend trees 2D (simple directional, freeform directional, freeform cartesian) | Pick type | One 2D algorithm (freeform cartesian / gradient band, `AnimStateMachine::Weights2D`) | Partial | Add directional (polar) blending, the right one for strafing; pick type in the window | M | - |
| AN-18 | Direct blend tree (one parameter per motion: faces, additive mixes) | Pick Direct | Missing | Missing | Direct mode: each motion weight from its own parameter | S | - |
| AN-19 | Nested blend trees; per-motion time scale and mirror | Child trees | Motions are clips only | Missing | Motion may be a tree; per-motion speed and mirror | M | - |
| AN-20 | Parameters: float, int, bool, trigger, defaults | Parameters tab | `Param` four types and defaults; Parameters tab | Done | - | - | - |
| AN-21 | Layers: weight, mask, blending override/additive, sync, timing, IK pass | Layers tab | `layer`, `layerWeight`, `maskBone(s)`, `additive`, `layerName`; each layer is a separate component sharing parameters | Partial | Synced layers (same states, other clips) and "timing from this layer" | M | - |
| AN-22 | Avatar mask asset (humanoid body parts, transform list) | Create Avatar Mask | Mask is bone roots on the layer, not an asset | Partial | Reusable mask file with a body-part picker | S | - |
| AN-23 | State machine behaviours (script on a state: enter, update, exit) | Add Behaviour on state | `onStateEnter/Exit` callbacks, enter/exit events; no per-state script with update | Partial | Script hook `on_state_update(state, t)` and a per-state script slot | M | - |
| AN-24 | Animator window: graph, minimap, live highlight, copy/paste, undo | Window > Animator | `editor/AnimatorWindow.cpp` (2,972 lines): canvas, minimap, Issues tab, preview, copy/paste, auto layout, undo | Done | - | - | Issues tab finds dead states and unused parameters |
| AN-25 | Preview a state or transition in a preview pane | Inspector preview | `editor/AnimatorPreview.hpp` one preview at a time, blend preview | Done | - | - | - |
| AN-26 | Animator update mode (normal, physics, unscaled time) and culling mode | Inspector | Missing (grep finds no update or culling mode in ModelAnimator / AnimStateMachine) | Missing | Update: Normal / With physics steps / Real time; Culling: Always / Pose only / Off when unseen | S | - |
| AN-27 | Apply root motion, OnAnimatorMove override | Tick, script | `Components/RootMotion`, Model Animator Root Motion, per-state override, `onRootMotion` | Done | - | - | Per-state root motion |
| AN-28 | Humanoid avatar: bone mapping, T-pose enforce, muscle limits | Configure Avatar | `Animation/HumanoidBones` auto map (Mixamo, UE, Rigify, VRoid), Map Humanoid Bones window; no muscle limits | Partial | Per-bone rotation range page and "Enforce T-pose" | M | Rejects non-human rigs, 11 rigs tested |
| AN-29 | Retargeting between different proportions | Automatic via Humanoid | `Components/HumanoidRetarget`: rotations plus height-scaled hips | Partial | Scale limb lengths and feet planting fix (IK pass) after retarget | M | - |
| AN-30 | Generic rigs and root node choice | Import settings | Clips bind by node name | Partial | Root node picker per clip | S | - |
| AN-31 | IK: Animator SetIKPosition/Rotation/Weight, look-at weights | OnAnimatorIK | Full Body IK, Limb IK, Look-At IK, IK Target object, per-state weights, script `ik_*` | Done | - | - | Ready components, no script needed |
| AN-32 | Foot IK on uneven ground | Foot IK tick (crude) | `Components/FootIK` rays, pelvis, slope align, toe/heel, foot lock | Done | - | - | Much deeper than Unity's |
| AN-33 | Two-bone IK constraint | Animation Rigging | `Components/LimbIK` pole modes, limits, stretch, softness | Done | - | - | - |
| AN-34 | Chain IK constraint | Animation Rigging | `Components/ChainIK` FABRIK and CCD | Done | - | - | - |
| AN-35 | Multi-aim constraint | Animation Rigging | `Components/AimIK`, `Components/AimOffset` | Done | - | - | Recoil built in |
| AN-36 | Damped transform (follow with lag: tails, antennae) | Animation Rigging | Missing | Missing | "Follow with lag" bone constraint | S | - |
| AN-37 | Twist correction (spread twist over helper bones) | Animation Rigging | Missing (twist bones are skipped by the mapper) | Missing | Twist spread constraint for forearm and thigh helpers | S | - |
| AN-38 | Multi-parent, multi-position, multi-rotation, override transform, blend constraint | Animation Rigging | `Components/Sockets` (attach point) only | Missing | One "Bone Constraint" component with these modes and weights | M | - |
| AN-39 | Rig layers and rig weights blended over time | Rig Builder | Script per-kind weights (`Script/AnimIkTools`), `Math/IKFade` | Partial | Named rig groups with one weight each in the inspector | S | - |
| AN-40 | Bone renderer / skeleton overlay | Bone Renderer | View > Scene Overlays > Skeletons, click a bone | Done | - | - | - |
| AN-41 | Transform constraints for any object (Position, Rotation, Scale, Parent, Aim, Look At) | Add Constraint components | Missing (Modeling/Constraints is a layout solver) | Missing | "Follow" component: position/rotation/scale/parent/aim with weights, offsets, sources list, activate/zero buttons | M | - |
| AN-42 | Spring bones / jiggle / secondary motion | (packages) | Missing (feature map 5.8 Open) | Missing | Spring chain on bones (hair, tails, cloth strips) with gravity and colliders | M | Built in, not a package |
| AN-43 | Blend shapes in clips and from script | SetBlendShapeWeight | Imported clip blend-shape tracks (`ModelAnimator.hpp:970`), `Components/BlendShapes` | Partial | Keyable in the Animation window and in the shared script API | S | - |
| AN-44 | Skinning quality (bones per vertex), GPU skinning | Quality setting | 4 joints, Linear GPU or Dual quaternion CPU; over 256 bones falls back to CPU | Done | - | - | Dual quaternion option |
| AN-45 | Timeline: tracks (animation, activation, audio, control, signal, playable) | Window > Timeline | `.okayseq` Sequence: transform keys, animation cues, audio cues, events (SetActive, Teleport, fades, subtitles, time scale, wait for input), letterbox, shake, fade, nested, camera shots | Partial | Animation track as clip blocks with ease in/out and blending between blocks, scrubbing the pose (today cues Play/Stop/SetFloat) | L | Letterbox, shake, subtitles, wait-for-input built in |
| AN-46 | Timeline: record into a track, override tracks, track groups, markers, bindings | Timeline window | Not checked in depth | Unverified | Check the Timeline window against this list | S | - |
| AN-47 | Timeline playback: wrap mode, time update mode, play on awake, save state | Playable Director | Playback state is not saved (feature map 10.1 Open) | Partial | Save time and state; hold / loop / none at the end | S | - |
| AN-48 | Animation from script: Play, CrossFade, CrossFadeInFixedTime, normalized time, GetCurrentStateInfo, IsInTransition | Script | Builtins `play_clip`, `anim_goto`, `anim_state`; shared API `go_to`, `state`, `set_speed` | Partial | Shared API: crossfade with time, state time, in-transition, layer weight, clip play | S | - |
| AN-49 | Legacy Animation component (simple clip list) | Add Animation | Clip Player (`Components/Animator`) | Done | - | - | - |
| AN-50 | Sprite animation | Animator + sprite clips | `Components/SpriteAnimator` named clips, atlas cells | Done | - | - | - |
| AN-51 | Animation presets (Unity has none) | - | `Animation/ClipPresets` 10 presets | Done | - | - | Yes |
| AN-52 | Pose capture to clip in Play | (none) | `Components/PoseCapture` | Done | - | - | Yes |
| AN-53 | Built-in humanoid motion and action clips (Unity ships none) | - | `Animation/HumanoidMotion`, `HumanoidLibrary`, `HumanoidActions` | Done | Head and walk jitter still reported (feature map 5.13 Open) | - | Yes |
| AN-54 | Ragdoll blend back to animation | (manual) | Ragdoll revive and get-up | Partial | Blend from limp pose into a get-up clip chosen by facing | M | Active balance already there |
| AN-55 | Animation in multiplayer | NetworkAnimator | Actions 1-4 ride the animation sync; dive, hit, vault, emotes not sent | Partial | Send parameters and triggers generically | M | - |
| AN-56 | Undo for animation edits | Ctrl+Z | Animator window and Animation tab undo | Done | - | - | - |

**Unity pain points we can beat:**
- Unity's controllers sprawl into wires; our Issues tab and auto layout help; add sub-graphs without hiding transitions (AN-15).
- Override controllers are confusing; a clip table on the component is plainer (AN-11).
- Unity's foot IK is a single tick box; ours already plants, locks and aligns feet (AN-32).
- Animation events take one parameter and fail silently on a typo; check names at edit time against existing hooks (AN-7).
- Unity ships no motion; we ship gaits and actions out of the box (AN-53).

**Do first:**
1. **AN-1 / AN-2 Property tracks by path.** Extend `Animation/AnimationClip` track keys to `path:Component.field`, evaluate
   through the property registry, add "Add property" in `editor/AnimationTab.cpp`, save in the clip text format. Script:
   unchanged (clips play as today). Test: a clip fading a child light's intensity, saved, reopened, played.
2. **AN-10 / AN-11 Shared graph file and clip overrides.** Write/read the AnimStateMachine graph as a file, the component
   points at it, "Make unique"; a per-component clip table. Test: two characters share one graph, an edit reaches both,
   one overrides Walk.
3. **AN-15 Sub-graphs.** State kind "Group" in `Components/AnimStateMachine`, window breadcrumbs in
   `editor/AnimatorWindow.cpp`, Exit node. Test: enter a group, leave through Exit, save round trip.
4. **AN-45 Timeline animation blocks.** Clip blocks on the `.okayseq` animation track with blend in/out and scrub preview.
   Test: two overlapping blocks give the 50/50 pose at the middle of the overlap.
5. **AN-41 / AN-38 / AN-42 Follow and bone constraints, spring bones.** One "Follow" component for objects, one bone
   constraint component (damped, twist, multi-parent), one spring chain. Order slots next to IK (`Components/IKRestore`
   order numbers). Test: a tail chain settles, a weapon switches hands by weight.

---

## Character controllers  (our feature map areas: 4.1, 4.2, 4.3, 4.4.6, 6.8.3)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| CC-1 | Kinematic capsule mover: Move(motion) with collide-and-slide, returns collision flags (sides, above, below) | Calls Move each frame | Missing: our controllers are Rigidbody3D bodies with input inside (`Components/CharacterController3D`, First/Third Person); `ResolvePlayerBody` pushes one sphere out | Missing | "Body Mover" part: capsule sweep, slide along walls, up to 4 passes, flags, works without a Rigidbody; scripts and NPCs call `move(delta)` | L | - |
| CC-2 | isGrounded, velocity, collision flags | Script | Ground state inside each controller (`ResolveGrounded`), not one shared read-out | Partial | One `grounded`, `ground_normal`, `touching_wall`, `touching_ceiling` read-out for every controller and scripts | S | - |
| CC-3 | Slope limit | Number | `slopeLimit` 50 degrees, slope hold, wall slide | Done | - | - | Slope hold so you do not slide when standing |
| CC-4 | Step offset | Number | `stepOffset` 0.35, three-probe stair test (`Components/StepUp`) | Done | - | - | Stair snap down too |
| CC-5 | Skin width | Number | Collider `contactOffset` | Partial | Name it on the controller with a hint | S | - |
| CC-6 | Min move distance | Number | Not needed (body moves by velocity) | Done | - | - | - |
| CC-7 | Centre, radius, height | Numbers | Capsule collider on the player; crouch/prone resize (`StanceBody`) | Done | - | - | Auto resize for stances |
| CC-8 | Detect collisions on/off, enable overlap recovery | Tick boxes | Spawn-inside push-out (`StepUp.hpp:322`); no detect toggle | Partial | "Others can pass through me" switch | S | - |
| CC-9 | OnControllerColliderHit (what I bumped while moving) | Script callback | Collision hooks from the body only | Partial | `on_bump(other, point, normal, move_dir)` from the mover | S | - |
| CC-10 | Push rigidbodies | Script in hit callback | Player is a dynamic body, pushes crates through contacts | Done | Push strength setting | S | No script needed |
| CC-11 | Moving platforms (ride, turn with them, keep speed on jump) | Script parenting | `PlatformRide` in `Components/StepUp`, platform speed on jump | Done | - | - | Built in |
| CC-12 | Kinematic walls and crushers | (user code) | A kinematic wall pushes the player through a static wall; a 50 kg crate presses it 0.3 m into the floor (`docs/status/UNFINISHED.md` row 99) | Broken | Fix through PH-13 and mass ratio limits for the player body | M | - |
| CC-13 | Coyote time, jump buffer, variable jump, multi-jump | (user code) | First Person: coyote 0.12, buffer 0.12; 2D: variable and multi-jump, wall jump | Done | Missing on Character Controller 3D | S | Built in |
| CC-14 | Crouch with headroom check, prone | (user code) | `Components/Stance`, headroom check, stand-up waits for room | Done | - | - | Built in |
| CC-15 | Air control, acceleration, deceleration | (user code) | `airControl`, `acceleration`, `deceleration`; surface grip (ice) | Done | - | - | Material grip underfoot |
| CC-16 | First-person starter (look, move, jump, sprint, head bob) | Starter Assets package | Player Controller First mode, lean, slide, vault, swim, bob, zoom | Done | - | - | Much more built in |
| CC-17 | Third-person starter (orbit camera, spring arm) | Starter Assets + camera package | Third mode, spring arm, aim, shoulder offset, auto recenter | Done | - | - | One controller, V switches view |
| CC-18 | Network prediction friendly movement | Netcode packages | `Simulate(PlayerInput, dt)` with no input reads inside | Done | - | - | - |
| CC-19 | Custom gravity direction (planets, wall walking) | User code | Missing (controllers assume world up) | Missing | "Up direction" on the mover (CC-1) and the controllers | M | - |
| CC-20 | Ladders and climbing | User code | Ledge grab, mantle, vault (default off); ladder only as a nav link | Partial | Ladder volume the controllers climb | S | - |
| CC-21 | Fall safety reset | User code | `fallResetY` with missing-collider hint | Done | - | - | - |
| CC-22 | Controller gizmos (capsule, ground probe, step height) | Capsule gizmo | Foot IK probes; player numbers F3 | Partial | Draw capsule, step height line, slope limit cone when selected | S | - |
| CC-23 | 2D character controller | User code | `Components/CharacterController2D` TopDown and Platformer, wall slide | Done | - | - | Built in |
| CC-24 | Three collision paths for characters | - | Body contacts, `ResolvePlayerBody` sphere, StepUp probes (foundations_gap: "three character-collision paths") | Partial | Fold into CC-1 so there is one | M | - |
| CC-25 | Script control of controllers | C# | Shared API: only movement through Transform/Physics; builtins exist per controller | Partial | `move(delta)`, `jump()`, `grounded()`, `set_stance()` in `scripts/okay_api.json` | S | - |

**Unity pain points we can beat:**
- Unity's CharacterController cannot be pushed by physics and gets stuck in moving geometry; our mover should take a carry velocity from what it stands on (already true for platforms).
- Unity's isGrounded flickers on slopes and steps; ours reads the contact normal and snaps stairs.
- Unity ships no ready player; we ship several, with stances and traversal.

**Do first:**
1. **CC-1 Body Mover** (one kinematic capsule mover in `Physics/` with `Move(delta)` over the core's shape casts,
   collision flags, ground and wall read-outs, carry velocity). Controllers keep their API but move through it; script
   `move(delta)`. Test: walk into a corner, up 0.3 m steps, slide on a 60 degree slope, ride a turning platform.
2. **CC-12 Crusher and heavy-crate fix** through PH-13. Test: the two `player_audit` cases.
3. **CC-24 One collision path** (delete `ResolvePlayerBody` sphere once CC-1 covers transform-only players).
4. **CC-19 Up direction** on the mover and both player controllers. Test: walk around a sphere planet.
5. **CC-2 / CC-25 one read-out and script API** for grounded, wall, ceiling, jump, stance.

---

## Navigation and NPCs  (our feature map areas: 9.1, 9.2, 9.3, 9.5, 9.6)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| NV-1 | Nav mesh surface component, bake button | Add NavMeshSurface, Bake | `Components/NavMeshSurface`, Navigation window Bake and Clear with progress | Done | - | - | Bake on a worker thread with progress |
| NV-2 | Agent settings in the bake: radius, height, max slope, step height | Agent type settings | `NavBakeSettings` agentRadius, agentHeight, maxSlope, maxStep | Done | - | - | - |
| NV-3 | Voxel size and tile size overrides | Advanced settings | `cellSize`, `cellHeight`; no tiles | Partial | Tiles so a change rebakes only nearby tiles | M | - |
| NV-4 | Minimum region area (drop tiny islands) | Advanced setting | Missing | Missing | Drop regions under N square metres | S | - |
| NV-5 | Polygon shape quality | (Recast polygons) | Axis-aligned rectangles; angled walls give a staircase (feature map 9.1 Open) | Partial | Contour tracing and convex polygons along real edges | L | - |
| NV-6 | Height mesh (exact ground height on stairs) | Build Height Mesh tick | `HeightAt`, `SampleHeight` per polygon | Partial | Detail height samples per polygon | M | - |
| NV-7 | What geometry is collected: render meshes or colliders; all, volume, children | Collect Objects, Use Geometry | Colliders and heightmap terrain only; auto bounds or a box; layer mask; include dynamic | Partial | "Use: Colliders / Visible meshes" and "Collect: All / Box / Children" | S | - |
| NV-8 | Multiple agent types (small, large, vehicle) | Agents tab | One agent radius per bake; Navigation uses only the first enabled surface | Missing | Several surfaces, each tagged with an agent type; agents pick their surface by type | M | - |
| NV-9 | Areas: up to 32, names, costs | Areas tab | 32 areas, names and costs on the surface; Areas table in the window | Done | - | - | Costs changed without a rebake |
| NV-10 | Modifier: override area, ignore from build, per child | NavMeshModifier | `Components/NavMeshModifier` area, applyToChildren; not-walkable area cuts holes | Partial | "Leave out of bake" switch and "only for agent types" | S | - |
| NV-11 | Modifier volume (box that marks an area) | NavMeshModifierVolume | Missing | Missing | Box volume that sets an area over whatever is inside | S | - |
| NV-12 | Agent: speed, angular speed, acceleration, stopping distance, auto braking | Inspector | All in `Components/NavMeshAgent` | Done | - | - | - |
| NV-13 | Agent: base offset, radius, height | Inspector | Present; height informational | Done | - | - | - |
| NV-14 | Agent: obstacle avoidance quality and priority | Inspector | Priority 0-99, range; one quality | Partial | Quality levels (none, low, high) for cost control | S | - |
| NV-15 | Agent: auto traverse off-mesh links, auto repath | Ticks | Auto repath and interval; links always crossed automatically | Partial | "Cross links myself" switch plus `complete_link()` for custom climb animations | S | Built-in jump arc, drop and ladder crossing |
| NV-16 | Agent: update position / update rotation off (drive with root motion) | Script flags | `faceMovement`; position always driven | Partial | "Move the object" switch so root motion or a controller moves it from the agent's wish velocity | S | - |
| NV-17 | Agent area mask | Inspector | `areaMask` | Done | - | - | - |
| NV-18 | SetDestination, Stop, Resume, Warp, ResetPath, Move | Script | `SetDestination`, `Stop`, `Resume`, `Warp`; no ResetPath, no Move | Partial | `ClearPath`, `MoveBy(delta)` on the mesh | S | - |
| NV-19 | Path status (complete, partial, invalid), pathPending, remainingDistance, corners | Script | `HasPath`, `RemainingDistance`, `Arrived`, corners; no partial or invalid status; grid fallback always returns a path | Partial | `PathStatus` Complete/Partial/None on agent and query, partial path to the nearest reachable point | S | - |
| NV-20 | NavMesh.CalculatePath without an agent | Script | `Navigation::FindPath`, `FindPathForAgent` (C++); not in the shared script API | Partial | `find_path(a, b, mask)` returning points and status | S | - |
| NV-21 | SamplePosition, Raycast, FindClosestEdge, random point | Script | `SamplePosition`, `Raycast`, `RandomPoint`; no closest edge; hit gives no area or normal | Partial | `ClosestEdge` (for cover), area in hits; all in the shared API | S | - |
| NV-22 | Obstacle: box or capsule, carve, move threshold, time to stationary, carve only stationary | Inspector | `Components/NavMeshObstacle` all of these | Done | Carving rebuilds the whole carved copy | M | Editor previews the footprint |
| NV-23 | Off-mesh links: start, end, width, bidirectional, cost, area, activated | NavMeshLink | `Components/NavMeshLink` start, end, bidirectional, cost, area, speed, Jump/Drop/Ladder type, arc height; no width | Partial | Width (a link along an edge, not a point) | S | Crossing styles built in |
| NV-24 | Auto-generated drop and jump links (drop height, jump distance) | Bake settings | Missing | Missing | Bake finds ledges and gaps and adds links | M | - |
| NV-25 | Runtime baking (build at run time, async, update a region) | NavMeshBuilder | `StartBake`/`PollBake` worker bake; whole surface only; not in the script API | Partial | Bake a region; `nav_bake()` in the shared API | M | - |
| NV-26 | Bake before Play / ship baked data | Saved asset | `.okaynav` next to the scene, Bake Before Play | Done | Play start hitch when baking (UNFINISHED) | S | - |
| NV-27 | Multiple surfaces joined (streamed levels) | Several surfaces | First enabled surface only | Missing | Merge all surfaces' meshes with seams joined | M | - |
| NV-28 | Crowd-wide planning | (none: local avoidance only) | Local avoidance only | Partial | Flow-field or group path for many agents | L | Unity has none |
| NV-29 | Navigation debug: show mesh, agent path, avoidance, obstacles | Scene view overlay | Overlay, area colours, link arrows, send agent to click | Done | Show agent path and avoidance when selected | S | Send-agent-to-click |
| NV-30 | Nav for 2D games | (none built in) | `AI/Pathfinding` grid A*, tilemap, cost layer, obstacles | Done | - | - | Unity has none |
| NV-31 | NPC behaviours (patrol, chase, flee, follow) | User code or packages | `Components/NPCController` seven behaviours, perception, combat | Done | Area costs ignored by NPCs and click-to-move (9.6 Open) | S | Built in |
| NV-32 | Behavior trees | Packages | `AI/BehaviorTree`, window, breakpoints, sub-trees | Done | Step-over debugging | S | Built in |
| NV-33 | Animation from agent speed | User code | `driveAnimation` | Done | - | - | - |
| NV-34 | Save and load of agents, obstacles, links, modifiers | Scene | Scene records, `navmesh_areas` round trip | Done | - | - | - |

**Unity pain points we can beat:**
- Unity's agent fights root motion; one switch (NV-16) plus a wish velocity solves it.
- Unity's off-mesh links need custom code to animate; ours already jump, drop and climb.
- Unity has no 2D nav and no built-in NPC brain; we have both.
- Unity hides partial paths; report them plainly (NV-19).

**Do first:**
1. **NV-8 / NV-27 Several surfaces and agent types.** `AI/Navigation` picks a surface by agent type, joins neighbours;
   agent field `agentType`; window lists surfaces. Test: a big and a small agent take different doors.
2. **NV-5 Real polygon outlines.** Replace rectangle merging in `AI/NavMeshBake` with traced convex polygons. Test: a 30
   degree corridor gives a straight path, not a staircase; `.okaynav` version bump read by the loader.
3. **NV-19 / NV-20 / NV-21 Path status and queries in the shared API.** `find_path`, `sample`, `closest_edge`, status.
   Test: an unreachable goal reports Partial with the nearest point.
4. **NV-24 Auto links.** Bake finds drops up to N metres and gaps up to M metres. Test: an agent jumps a 1.5 m gap.
5. **NV-16 / NV-15 Root-motion and custom link crossing.** Test: a root-motion character follows an agent path within
   0.2 m.

# Group: In-game UI, audio, input

_Unity-parity gap analysis: In-game UI [UI], Audio [AU], Input [IN] (research pass, 2026-12-14)_

Written 2026-12-14 by a research agent. Nothing was built or run; every status comes from reading headers, sources,
the feature map pages (`docs/feature_map/07-audio.md`, `08-input.md`, `12-ingame-ui.md`), `docs/status/foundations_gap.md`
and the editor code. Unity's features are named from memory of its public Manual and Scripting Reference (no live web
pages were fetched), only to identify the comparison; our suggested names are plain words of our own.

Status words: **Done** (same depth or better, tested), **Partial** (exists, missing named options or steps),
**Missing**, **Unverified** (code exists, but not run in a real window / on Windows / wired end to end).
Paths: `C/` = `engine/include/okay/Components/`, `U/` = `engine/include/okay/UI/`, `A/` = `engine/include/okay/Audio/`,
`I/` = `okayinput/include/okay/Input/`, `E/` = `editor/`.

---

## In-game UI  (our feature map areas: 12.1 - 12.13)

Shape of today's system: each widget is its own component with its own `position`, `size` and `anchor` (nine points
plus stretch); an optional `UIFrame` adds Unity-style min/max anchors, pivot, rotation and scale. Canvas, layout groups,
mask, scroll view, ~60 widget types, an Event System, focus navigation, bindings, UI Animation, a text-markup document
(`UIDocument`) and themes. Strong on ready-made widgets (more than Unity ships); weak on the generic layout contract
(min / preferred / flexible sizes, fitters), per-group control (fade, click-through) and the style-sheet system.

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| UI-1 | Canvas: screen overlay mode | Add a Canvas; UI draws on top of everything | `C/Canvas.hpp` (screen mode is the default) | Done | - | - | Opacity and visible flags on the canvas itself |
| UI-2 | Canvas: camera-space mode (UI at a plane distance in front of a chosen camera, gets post effects and perspective) | Pick Render Mode "Screen Space - Camera", set camera and plane distance | `C/Canvas.hpp` has only screen or `worldSpace` | Missing | Add a "Follow camera" mode: camera reference, plane distance, draws through that camera's pipeline (so bloom / tone mapping apply) | M | Could allow per-camera UI for split screen in one canvas |
| UI-3 | Canvas: world-space mode | Render Mode World Space; size the rect; place in scene | `C/Canvas.hpp` `worldSpace`, `designResolution`, `worldPixelsPerUnit`, `billboard`; test `worldcanvas` | Partial | Steep tilt draws as axis-aligned rects (feature map 12.6); depth test against the 3D scene and per-canvas event camera missing; Scene view does not show full world canvases | M | Built-in `billboard` toggle (Unity needs a script) |
| UI-4 | Canvas sort order and sorting layers; nested canvas "override sorting" | Set Sort Order / Sorting Layer; nested canvas splits batches | `sortOrder` only (`C/Canvas.hpp:43`) | Partial | Nested canvases with their own order; sorting-layer pick shared with 2D sprites | S | - |
| UI-5 | Pixel Perfect canvas option | Tick Pixel Perfect | none in Canvas (only `Camera.hpp`) | Missing | `snapToPixels` flag rounding widget rects at draw time | S | - |
| UI-6 | Canvas Scaler: constant pixel size | Scale mode + scale factor | `ScaleMode::ConstantPixelSize`, `scaleFactor` | Done | - | - | - |
| UI-7 | Canvas Scaler: scale with screen size (match width/height, expand, shrink) | Reference resolution, match slider | `referenceResolution`, `ScreenMatch`, `matchWidthOrHeight` | Done | - | - | - |
| UI-8 | Canvas Scaler: constant physical size (dpi, fallback dpi, reference sprite dpi) | Physical unit, fallback DPI | `ConstantPhysicalSize`, `referenceDpi` | Partial | Fallback DPI when the OS reports none; unit choice (mm, points, inch) | S | - |
| UI-9 | Canvas Scaler: dynamic pixels per unit / reference pixels per unit (sprite resolution) | Set on scaler for sharp 9-slices | not present | Missing | Per-canvas "image pixels per unit" used by nine-slice border scaling | S | - |
| UI-10 | Rect Transform: anchors min/max, pivot, offsets, size delta | Edit in Inspector; anchor widget | `C/UIFrame.hpp` (`anchorMin/Max`, `pivot`, `position`, `size`) | Partial | UIFrame is optional; most widgets keep their own `position/size/anchor` (two layout models). Make UIFrame the one rect every widget reads, migrate old scenes | L | Rotation and scale inherited by children already |
| UI-11 | Anchor presets popup (with Shift = set pivot, Alt = set position) | Click the anchor square, pick a preset | `C/UIAnchor.hpp` (nine + three stretch); preset picker not in editor (feature map 12.10 Open) | Partial | Editor picker: 4x4 grid, modifier keys set pivot and snap position | S | - |
| UI-12 | Rect tool: drag edges, corners, pivot handle; blueprint mode; raw edit | Rect tool (T) in Scene view | `E/SceneUIEdit.cpp` `DrawUIOverlay` handles; no pivot handle (12.10 Open) | Partial | Pivot handle, anchor handles in the view, "raw edit" (move rect without children) | M | - |
| UI-13 | Rect Transform rotation, scale, local Z | Rotate / scale tools | `UIFrame` `rotation`, `scale`; turned widgets keep hard outer edge (12.11 Open) | Partial | Anti-aliased edges for turned widgets; hit test of rotated rects check | S | - |
| UI-14 | Snapping, align and distribute | Snap settings, align via third-party | `E/main.cpp` align and distribute (12.10.3) | Done | - | - | Built-in align/distribute (Unity has none) |
| UI-15 | Horizontal / Vertical Layout Group: padding (4 sides), spacing, child alignment, reverse, control child size, use child scale, child force expand | Add component, tick options | `C/UILayoutGroup.hpp` (one `padding` number, `spacing`, `anchor` origin, Justify/Align in flex mode) | Partial | Four-side padding, reverse order, "fit children to size" (width / height), "use child scale", child alignment in non-flex modes | M | Flex justify (space-between / around / evenly) and wrap that Unity lacks |
| UI-16 | Grid Layout Group: cell size, spacing, start corner, start axis, constraint (fixed columns / rows / flexible) | Add Grid Layout Group | `Direction::Grid`, `columns`, `spacingY` | Partial | Cell size, start corner, row-first vs column-first, fixed-rows constraint | S | - |
| UI-17 | Layout Element: min / preferred / flexible width and height, ignore layout, layout priority | Add Layout Element to a child | `C/UIFlexItem.hpp` (`grow`, `shrink`, `baseSize`, `alignSelf`), flex modes only | Partial | Min and max size, "skip layout" flag, and make the values work in every layout mode, not only flex | M | CSS-like grow/shrink is clearer than Unity's flexible weights |
| UI-18 | Content Size Fitter (unconstrained / min / preferred size per axis) | Add fitter to text or a group | none (`grep` finds no fitter) | Missing | "Fit to content" component: width and height modes (keep, smallest, natural); text and layout groups report natural size | M | Can be one component instead of the fitter + layout-group dance that confuses Unity users |
| UI-19 | Aspect Ratio Fitter (width controls height, height controls width, fit / envelope parent) | Add fitter | `C/UIAspectRatio.hpp` (12.1.11) | Partial | Does not follow a world-space Canvas (12.1 Open); check all four modes have tests | S | - |
| UI-20 | Layout rebuild order and dirty marking | Automatic; `LayoutRebuilder.ForceRebuildLayoutImmediate` | `U/UILayoutUpdate.hpp` per-frame pass; `UILayoutGroup::Arrange()` | Partial | A dirty flag so only changed groups re-run; a script call "layout now" | S | - |
| UI-21 | Canvas Group: alpha, interactable, blocks raycasts, ignore parent groups | Add Canvas Group to a panel; fade / disable a whole menu | none; subtree fade only through `UIAnimation` (`C/UIElement.hpp:673`) | Missing | "UI Group" component: opacity, can-use, takes clicks, ignore parent; honoured by renderer, Event System, navigation | M | - |
| UI-22 | Raycast Target per graphic; raycast padding | Untick Raycast Target on decorative images | none (`grep raycastTarget` empty); hit test in `C/EventSystem.hpp` | Missing | `takesClicks` flag on every widget and a hit padding (4 sides); Event System skips widgets with it off | S | - |
| UI-23 | Graphic raycaster: blocking objects (2D / 3D), ignore reversed graphics | Settings on the Graphic Raycaster | `EventSystem.blockWorldClicks` (UI blocks world) | Partial | The reverse: let 3D colliders in front of a world canvas block its clicks | S | - |
| UI-24 | Physics raycasters for world objects (pointer events on 3D / 2D objects) | Add Physics Raycaster to camera | `Draggable.hpp` hover events; world mouse messages exist | Partial | Same pointer event set (enter / exit / down / up / click / drag) for world objects through the Event System | M | - |
| UI-25 | Event System: current selected, first selected, drag threshold, send navigation events | One Event System per scene | `C/EventSystem.hpp` (`dragThreshold`, `navigation`, first selected, `minTouchTarget`) | Done | - | - | Minimum finger target size built in |
| UI-26 | Pointer events: enter, exit, down, up, click, begin drag, drag, end drag | Implement handler interfaces in scripts | `EventSystem::Kind` + script hooks `on_mouse_enter` ... `on_drag_end` | Done | - | - | - |
| UI-27 | Scroll, drop, initialize-potential-drag, deselect, update-selected, move events | More handler interfaces | `Kind` has no Scroll, Drop, Deselect, Move; drop is in `C/UIDraggable.hpp` only | Partial | Add `on_scroll`, `on_drop`, `on_deselect`, `on_move`, `on_selected_update` hooks | S | - |
| UI-28 | Event Trigger component (wire any event to a call without code) | Add Event Trigger, add entry, pick target method | `NativeUIActions` covers button click only (12.2.2) | Missing | "UI Events" component: list of (event, target object, function, argument) editable in the Inspector; same call path as `clickTarget` | M | Can call OkayScript, visual script or C++ from one list |
| UI-29 | UnityEvent persistent listeners on every control (On Click, On Value Changed, On End Edit, On Submit) | Drag object into the slot, pick a method | Button `clickTarget/clickFunction/clickArg`; slider `onchange` only in `UIDocument` markup | Partial | Value-changed and end-edit targets in the Inspector for slider, toggle, dropdown, input field, scroll view | M | - |
| UI-30 | Multiple input modules (standalone, touch, new input system UI module with action references) | Swap the input module | Event System reads `submit`, `cancel`, `navigate` action names | Partial | Navigation keys are hard-coded (`C/UINavigation.hpp:257-261`: W/A/S/D, pad 8-11) on top of actions; make actions the only path, configurable repeat delay and rate | S | - |
| UI-31 | Navigation modes per control: automatic, horizontal, vertical, explicit, none; visualize button | Set Navigation dropdown; press Visualize | geometry nearest + `UIFocusHint` explicit links (`C/UIDataGlue.hpp:135`), `U/FocusGraph.hpp` | Partial | Per-widget mode (horizontal only, vertical only, none, wrap); editor arrows that show the focus links (visualize) | M | Tab order and focus traps exist (Unity has neither) |
| UI-32 | Selectable transitions: colour tint (normal, highlighted, pressed, selected, disabled, multiplier, fade duration) | Set Transition = Color Tint | Button hover / pressed / disabled colours, `transitionDuration`, `transitionEase`, `separateFocus` | Done | - | - | Ease curve choice |
| UI-33 | Selectable transitions: sprite swap | Transition = Sprite Swap | none | Missing | Per-state image path on button, toggle, slider knob | S | - |
| UI-34 | Selectable transitions: animation trigger | Transition = Animation, auto-generate controller | none; `hoverScale`, `pressOffset` only | Missing | Per-state UI Animation clip or tween preset (hover pop, press squash) | M | - |
| UI-35 | Interactable flag on every control | Untick Interactable | `interactable` on button, slider, toggle, dropdown, several others | Partial | Not on every widget (input field, scroll view, tabs ...) and no group-level switch (see UI-21) | S | - |
| UI-36 | Button | Add Button | `C/UIButton.hpp` (shapes, icons, hold-repeat, toggle mode, shadow, border) | Done | - | - | Hold-to-repeat, toggle mode, icon built in |
| UI-37 | Toggle and Toggle Group (allow switch off) | Toggle + Toggle Group | `C/UIToggle.hpp` checkbox / switch / radio + `radioGroup` | Partial | "Allow none selected" option for a group; group as its own object for scripts | S | Switch style built in |
| UI-38 | Slider: direction (4), min, max, whole numbers, fill / handle rects | Add Slider | `C/UISlider.hpp` (`vertical`, `step`, `valueFormat`, `wholeNumbers`) | Partial | Right-to-left and top-to-bottom directions; custom knob / fill images | S | Step snapping and value label built in |
| UI-39 | Scrollbar (standalone: size, steps, direction) | Add Scrollbar | inside `UIScrollView` only (`barWidth`, `barStyle`) | Partial | Standalone scrollbar widget that can drive any value | S | - |
| UI-40 | Scroll Rect: movement type (unrestricted / elastic / clamped), elasticity, inertia, deceleration, sensitivity, scrollbar visibility (permanent / auto hide / auto hide and expand) | Add Scroll View | `C/UIScrollView.hpp` (`axis`, `elastic`, `inertia`, `wheelSpeed`, `barStyle`, `autoContent`) | Partial | Elasticity amount, "unrestricted", auto-hide bars, snap to item / page, scroll-to-child call | S | Auto content size; touch fling tested |
| UI-41 | Dropdown (caption image, item template, option images, multi-select in TMP) | Add Dropdown | `C/UIDropdown.hpp` (`searchable`, `maxVisible`, placeholder) | Partial | Option icons, custom item template, multi-select | M | Search box built in |
| UI-42 | Input Field: content types (standard, autocorrect, integer, decimal, alphanumeric, name, email, password, PIN, custom), line types, character limit, caret blink / width / colour, selection colour, read-only, on-screen keyboard options | Add Input Field | `C/UIInputField.hpp` (`ContentType` 4 kinds, `multiline`, `maxLength`), `C/UIInputValidator.hpp`, on-screen keyboard (12.9.8) | Partial | No text selection (header line 44: "There is no selection"), so no select-all, shift-arrows, drag select; add selection, read-only, caret colour / width, alphanumeric / email / name types, submit-vs-newline line type, IME composition text | M | Validator rules component |
| UI-43 | Image: simple, sliced (fill center), tiled, filled (horizontal / vertical / radial 90 / 180 / 360, origin, clockwise), preserve aspect, set native size | Image component | `C/UIImage.hpp` (nine-slice, `FillMode` 4 linear, `preserveAspect`, flip, shapes, shadow); `UIRadialProgress` for rings | Partial | Tiled mode, radial fill on Image, fill-center off for sliced, "set native size" button | S | Shapes, rounded corners, shadow on any image |
| UI-44 | Raw Image with UV rect | Raw Image | `C/UIRawImage.hpp` | Done | - | - | - |
| UI-45 | Sprite atlas use in UI | Sprite Atlas asset | `U/UIBatcher.hpp` (one atlas) | Partial | Author-side atlas asset and packing preview for UI images | M | - |
| UI-46 | Text: font asset, size, style, alignment (9 + justified), wrapping, overflow (overflow / ellipsis / masking / truncate / scroll rect / page / linked) | Text (TextMeshPro) component | `C/TextRenderer.hpp` (`align`, `vcenter`, `alignBottom`, `wrap`, `bold`, `italic`, `uppercase`) | Partial | Overflow modes (cut with "...", truncate, page), justified alignment, max lines | M | - |
| UI-47 | Text auto-size (min, max, char width / line spacing adjust) | Tick Auto Size | `autoSize`, `autoSizeMin`, `autoSizeMax` | Done | - | - | - |
| UI-48 | Text spacing: character, word, line, paragraph; margins | Extra Settings | `letterSpacing`, `lineSpacing` | Partial | Word and paragraph spacing, inner margins | S | - |
| UI-49 | Signed-distance-field text (sharp at any scale), outline, underlay (shadow), glow, face dilate, material presets | TMP font asset + material | `U/UIFontPolicy.hpp`: TTF baked at screen size; `outline`, `shadow`, `gradient` flags | Partial | SDF font atlas so world-space and scaled text stays sharp; outline width / colour, soft shadow, glow; saved "text look" presets | L | Baked-at-size gives crisp UI text with no setup |
| UI-50 | Rich text tags (b, i, u, s, color, size, font, material, sprite, link, align, cspace, mark, sub/sup, voffset, nobr, page, style ...) | Type tags in text | `U/RichText.hpp`: color, b, i, size, url, icon | Partial | Underline, strike, highlight, sub / superscript, no-break, font switch, line-width measure with `[size]` (header says width ignores size) | M | Hostile-text limits (byte and depth caps) |
| UI-51 | Text fallback fonts, font weights, dynamic font atlas | Font asset fallback list | one font path per widget + `Scene::uiFont` | Missing | Fallback list per font (for missing glyphs, other scripts), weight families | M | - |
| UI-52 | Typewriter / per-character reveal (maxVisibleCharacters) | Script on TMP | `visibleChars`, `typeSpeed` | Done | - | - | Built in, no script |
| UI-53 | Text input from code, link click events | TMP_TextUtilities.FindIntersectingLink | `UIRichLinks` (`U/RichText.hpp`) on screen text | Partial | Links on world text; hover event per link | S | - |
| UI-54 | Mask (stencil, any shape, show mask graphic) | Add Mask | `C/UIMask.hpp` (`showGraphic`), rect clipping | Partial | Shape masks (rounded, image alpha) not only rectangles | M | - |
| UI-55 | Rect Mask 2D with padding and soft edges | Add Rect Mask 2D | `UIMask` rectangles | Partial | Padding (4 sides) and soft-edge width | S | - |
| UI-56 | Outline / Shadow / Position-as-UV1 effects | Add effect components | per-widget shadow and border fields on most widgets | Done | - | - | Soft shadow and corner radius on most widgets |
| UI-57 | UI shaders / materials on a graphic | Assign material | none (painter only) | Missing | Per-widget effect slot (grey-out, dissolve, glow) in the UI renderer | L | - |
| UI-58 | Render texture on UI and UI into a render texture | Raw Image with RT; camera-space canvas to RT | `UIRawImage` can show textures | Unverified | Prove a camera render target shows in a Raw Image; allow a canvas to draw into a texture (in-game monitors) | M | - |
| UI-59 | Particle effects in UI | Third-party usually | none | Missing | Simple 2D particle burst widget (confetti, sparkle) | M | Would beat Unity (needs add-ons) |
| UI-60 | Safe area | Screen.safeArea + script | `C/UISafeArea.hpp` | Done | - | - | Built in |
| UI-61 | Device simulator (notches, DPI, orientation) | Device Simulator window | `E/DeviceEmulator.cpp` (12.9.5) | Unverified | Never run on Windows or a real window (12.9 Open) | S | Network delay / loss simulation |
| UI-62 | Touch: tap, drag, multi-finger on controls | Event system | `C/UITouchScroll.hpp`, tests `ui_nav_touch` | Done | - | - | - |
| UI-63 | Drag and drop between widgets | Implement drag + drop handlers | `C/UIDraggable.hpp` (UIDraggable, UIDropTarget) | Done | - | - | Built-in drop targets |
| UI-64 | Tooltips | Third-party / custom | `C/UITooltip.hpp`, `U/TooltipPlace.hpp` | Done | - | - | Built in |
| UI-65 | Extra widget kinds (tabs, modal, toast, context menu, list view, tree, data table, date picker, colour picker, range slider, stepper, rating, keybind) | Write by hand or buy | ~40 more components (12.3, 12.4) | Done | Toast and slot grid and colour picker lack own tests (12.3 / 12.4 Status) | S | Much larger built-in set than Unity uGUI |
| UI-66 | Game HUD pieces (crosshair, compass, kill feed, ammo, objective, radial menu) | Write by hand | `C/UIGameHud.hpp` (12.2.11-19) | Done | - | - | Not in Unity |
| UI-67 | World labels / nameplates | World canvas per object | `C/WorldUI.hpp`, `C/WorldSpaceUI.hpp` | Partial | Other widget kinds than panel / bar / text not checked in world space (12.6 Open) | S | One-component nameplate |
| UI-68 | UI Animation via Animator (animate any RectTransform / Graphic property) | Animation window on UI object | `C/UIAnimation.hpp` (intro / loop / outro presets, delay, ease); tweens | Partial | Keyframe clips on any UI property in the general Animation window (needs `PropertyRegistry` for every UI type, foundations_gap #4) | L | Presets with stagger need no clip |
| UI-69 | Layout-driven animation (animate size, layout re-flows) | Animator + layout | not checked | Unverified | Test that animated size triggers layout pass | S | - |
| UI-70 | Prefabs of UI, nested, variants | Prefab workflow | general Object Templates; UI-specific template variants not found (12.10 Open) | Partial | Self-test: build a UI Object Template with a variant, save, reload | M | - |
| UI-71 | UI Toolkit: UXML documents (tree of elements) | Create UI Document, assign UXML | `C/UIDocument.hpp` (indent markup + HTML mode, `define` custom widgets) | Partial | Builds scene widgets, not a separate element tree; no template parameters / slots; no external files (12.5 Open) | M | Line markup is shorter than UXML |
| UI-72 | UI Toolkit: USS style sheets (selectors, classes, pseudo-states hover / active / focus / disabled / checked, variables, transitions) | Create USS, add to document | `style <name>` classes in markup; `C/UITheme.hpp` one-shot skin; `C/UIStyleVariant.hpp` roles | Partial | Style-sheet file with selectors (type, class, name), state rules, variables, transitions, applied live to both markup and hand-placed widgets (12.7 Open: "UI plan P2") | L | Themes switchable at run time already |
| UI-73 | UI Toolkit: flexbox layout for every element (direction, wrap, justify, align, grow / shrink / basis, absolute position) | USS properties | `UILayoutGroup` flex modes + `UIFlexItem`; markup has no flex / grid (12.5 Open) | Partial | Flex and absolute keys in markup and style sheets; nested flex as the default container | M | - |
| UI-74 | UI Builder (visual editor for UXML / USS, live preview, hierarchy, style inspector) | Window > UI Builder | UI view + inspectors; document diagnostics; no round trip document <-> hierarchy (12.5, 12.10 Open) | Missing | Two-way: edit the widgets in the UI view and write back the markup; style inspector showing which rule set each value | L | One tool for both models instead of Unity's two UI systems |
| UI-75 | UI Toolkit runtime data binding (binding paths, converters, data source) | Set binding in UI Builder | `C/UIDataGlue.hpp` (two-way UI Bind, Visible If, List Bind, hot reload), `UITextBind`, `UIBarBind` | Partial | Bind to object fields (not only variables / Prefs), value converters / format per binding, networked values (12.13 Open) | M | Works on both hand-placed and markup UI |
| UI-76 | ListView / TreeView / MultiColumnListView with virtualization and reorder | UI Toolkit controls | `C/UIListView.hpp` (virtualized), `UIAppParts` tree and table | Partial | Drag-to-reorder rows, multi-select rows, column sort and resize | M | - |
| UI-77 | Script API: find, create, destroy, get / set any property, events | `GetComponent`, `Instantiate`, `Q<>` | ~120 `ui_*` calls (`engine/src/Scripting`), name based | Partial | `ui_create`, `ui_destroy`, `ui_find`, generic `ui_get/ui_set`, `on_value_changed`, `on_hover_*` (12.13 Open) | M | - |
| UI-78 | Visual scripting UI nodes (On Click, On Value Changed, Set Text, Set Interactable) | Unit graph UI events | some engine-API nodes; On Value Changed, Set Progress, Focus, Create Widget missing (12.13 Open) | Partial | The four node kinds above, each with a test graph | S | - |
| UI-79 | Localization of UI text (string tables, smart strings, font per locale) | Localization package | not in this group (no `grep` hit in UI components) | Missing | Text field holds a table key; locale switch re-lays out | M | - |
| UI-80 | Accessibility (screen reader, text scale) | Partial in recent Unity | text size, colour filter, high contrast in UI renderer (32.3) | Partial | Screen-reader names and roles per widget | M | Colour filter and high contrast built in |
| UI-81 | Batching and draw-call debugging (Frame Debugger) | Frame Debugger | `U/UIBatcher.hpp`, benchmark tests | Partial | Editor readout of UI batches and what broke a batch | S | - |
| UI-82 | Multi-object editing of UI properties | Select many, edit | general editor feature; not checked for UI inspectors (hand-written, `E/main.cpp` ~34698-36498) | Unverified | Check and fix multi-edit in the hand-written UI inspectors | M | - |
| UI-83 | Undo for UI edits | Ctrl+Z | whole-scene text undo (foundations_gap #16) | Partial | Property-level undo (shared with editor work) | L | - |
| UI-84 | Copy / paste component values, presets | Copy Component, Presets | `Scene/UIStyles` copy / paste style and presets (12.7.3) | Done | - | - | Style copy across widget types |
| UI-85 | Create menu for UI with sensible defaults (auto-adds Canvas and Event System) | GameObject > UI > ... | `E/main.cpp` `DrawUIWidgetItems`; Event System not auto-added (by design, logs a warning, `C/EventSystem.hpp`) | Partial | Offer a one-click "add Event System" fix from the warning | S | Starter screens and gallery (12.4.21-22) |
| UI-86 | Prebuilt menus (main, pause, settings, loading) | Write by hand | `C/PauseMenu`, `C/SettingsScreen`, `C/LoadingScreen`, `Scene/UITemplates` | Done | - | - | Not in Unity |

**Unity pain points we can beat:**
- Unity has two UI systems (uGUI and UI Toolkit) that do not mix. We can keep ONE widget set and make the markup and the
  style sheet write into the same widgets (UI-71 to UI-74).
- Content Size Fitter + Layout Group nesting is a known source of "my layout jumps" bugs and warnings; one "fit to
  content" option on the layout group itself avoids it (UI-18).
- Raycast Target is on by default on every graphic and wastes time; we can default decorative widgets (text, image,
  panel) to "takes no clicks" (UI-22).
- Navigation in Unity is fragile (automatic picks odd neighbours); we already have tab order and focus traps; add a
  visual link view in the editor (UI-31).
- TextMeshPro needs font asset baking per font and per language; a fallback chain that builds glyphs on demand avoids it (UI-49, UI-51).

**Do first:**
1. **UI-21 + UI-22 UI Group and "takes clicks".** New `C/UIGroup.hpp` (opacity, `canUse`, `takesClicks`, `ignoreParent`);
   `UIOpacity` and `UIIsPointerTarget` (`C/UIElement.hpp`, `C/EventSystem.hpp`) and `NavigateUI` honour it; add a
   per-widget `takesClicks` flag to the shared widget base. Inspector section in `E/main.cpp`; save/load in the scene
   serializer; scripts `ui_set_group_alpha`, `ui_set_group_usable`. Test: a faded group at 0 alpha with `takesClicks` off
   lets a click through to the button under it; navigation skips a group that cannot be used; round-trip save.
2. **UI-17 + UI-18 + UI-15 one layout contract.** Give every widget a natural size (text measures itself), extend
   `UIFlexItem` with min / max and "skip layout", and add four-side padding, reverse and "fit children" plus "fit to
   content" to `C/UILayoutGroup.hpp`. Markup keys in `UIDocument`; Inspector in `E/UIInspectorLayout.*`. Test: a column
   of three texts of different length grows to the widest; the parent panel fits it; saved scenes keep old layouts.
3. **UI-42 Input field selection.** Selection range, shift-arrows, double-click word, select-all, drag-select, copy of
   the selection, IME composition text, read-only flag in `C/UIInputField.hpp`. Test: headless key feed selects, copies
   and replaces a word; password fields still refuse copy.
4. **UI-72 + UI-74 style sheets that drive both UI models.** A `.okaystyle` file: selectors by widget kind, class and
   name; state rules (hover, pressed, focused, disabled, on); variables; transitions. Applied by a new pass beside
   `UITheme`; markup `class=` uses it; Inspector shows which rule set a value. Test: changing one variable recolours
   both a markup button and a hand-placed one; state rule applies on hover in a headless Event System pump.
5. **UI-28 + UI-29 + UI-77 events without code and a full script API.** "UI Events" component (event -> object,
   function, argument), value-changed targets on every input widget, and `ui_create / ui_destroy / ui_find / ui_get /
   ui_set`, `on_value_changed`, `on_hover_enter/exit`. Same names reach visual script nodes (UI-78). Test: a slider wired
   in the Inspector calls a script function with its value after a save / reload.

---

## Audio  (our feature map areas: 7.1 - 7.4)

Shape of today's system: one software stereo mixer at 44.1 kHz (`A/AudioMixer.hpp`), four fixed groups (SFX, Music,
UI, Voice) under a master, music ducking under Voice, Audio Source with 3D falloff, doppler, occlusion and distance
muffling, one reverb bus fed by Reverb volumes (`C/Volume.hpp`), own WAV / OGG / MP3 / FLAC decoders, streaming, a
Music Player with crossfade. The mix runs on the game thread (`A/AudioFeed.hpp`). Decoders are deep and tested; the
mixer graph, effects and editor workflow are far below Unity.

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| AU-1 | Audio Source: clip, play on awake, loop, volume, pitch, mute | Add Audio Source, drop a clip | `C/AudioSource.hpp:48-62` | Partial | `mute` flag on the source (not only group mute) | S | - |
| AU-2 | Audio Source: output to a mixer group | Pick Output group | `group` (4 fixed groups) | Partial | Any user-made bus (see AU-20) | M | - |
| AU-3 | Priority (0-256) and voice limit; virtual voices; real / virtual voice counts | Set Priority; Project Settings > Audio | not found (no `priority` or voice cap in `engine/src/Audio`) | Missing | Voice cap per project and per bus, priority, quietest-first stealing, virtual voices that keep time while silent | M | - |
| AU-4 | Stereo pan | Stereo Pan slider | `pan` | Done | - | - | Stereo balance for 2D stereo clips |
| AU-5 | Spatial blend (0 2D .. 1 3D, curve over distance) | Spatial Blend slider | `spatial` is on / off only | Partial | A 0..1 blend and its curve over distance | S | - |
| AU-6 | Reverb zone mix | Slider | one shared reverb bus; per-source amount not found | Missing | Per-source reverb send amount (and curve over distance) | S | - |
| AU-7 | Bypass effects / listener effects / reverb zones | Tick boxes | none | Missing | Three bypass flags on the source | S | - |
| AU-8 | Doppler level | Slider | `doppler`, `dopplerScale` | Done | - | - | - |
| AU-9 | Spread (stereo width in 3D, angle) | Slider | none (`grep spread` empty) | Missing | Spread angle so a near sound fills both ears | S | - |
| AU-10 | Volume rolloff: logarithmic, linear, custom curve; min / max distance | Pick mode, edit curve | `AudioRolloff` Linear / Inverse / Logarithmic, `minDistance`, `maxDistance` | Partial | Custom curve edited in the Inspector (reuse the engine's curve field) | S | - |
| AU-11 | Custom curves for spatial blend, spread, reverb mix, low-pass over distance | 3D Sound Settings graph | `distanceLowPass` + `distanceLowPassHz` | Partial | Curves for the four properties in one 3D graph in the Inspector | M | - |
| AU-12 | Gizmo spheres for min / max distance in Scene view | Select source | not checked in `E/` | Unverified | Draw and drag the two range spheres | S | - |
| AU-13 | Play, Pause, UnPause, Stop, PlayOneShot, PlayDelayed, PlayScheduled, SetScheduledStart/EndTime, time / timeSamples, isPlaying | Script API | Play / Pause / Stop / PlayOneShot / `Seek` / fade in-out (`C/AudioSource.hpp:132-215`); Seek is C++ only (7.3 Open) | Partial | Delayed and scheduled start on the audio clock (sample-accurate for music), read / set time from scripts | M | Fades built in |
| AU-14 | PlayClipAtPoint (fire-and-forget 3D sound) | Static call | visual node "Play Sound At" (`engine/src/VisualScript/VsTypes.cpp:290`), `play_sound` | Partial | Check it is 3D with falloff and group choice; script call with position | S | - |
| AU-15 | Audio Listener: one active, volume, pause, velocity update mode | Add to camera | listener is the main camera (7.3 Open) | Partial | A Listener part to move it (player head vs camera), master pause, warn on none / many | S | - |
| AU-16 | Multiple listeners for split screen | Not supported in Unity | one listener | Missing | Mix per player, nearest listener wins per source | M | Would beat Unity |
| AU-17 | Audio Reverb Zone: min / max distance, presets (~27), user values (room, decay time, reflections, density, diffusion, HF / LF reference) | Add Reverb Zone | `C/Volume.hpp` Reverb kind, `reverbPreset` 4 kinds, `reverbAmount`; FDN reverb in `A/SpatialFx.hpp` | Partial | Full room settings (decay, damp, pre-delay, size, wet / dry), more presets, zone blending, tail keeps going when the listener leaves (7.1 Open) | M | Our own reverb design; volume shapes shared with other volumes |
| AU-18 | Audio filter components on a source: low-pass, high-pass, echo, distortion, chorus, reverb filter | Add filter components | `lowPass` only, occlusion low-pass | Partial | High-pass, echo, distortion, chorus per source as an effect list | M | - |
| AU-19 | Custom DSP from script (OnAudioFilterRead, procedural audio, AudioClip.Create with PCM reader) | Write callback | `A/AudioByteSource.hpp`, `AudioFeed` internals; no script-level procedural audio | Missing | A "made by code" clip (generator function) and a per-source buffer callback in C++ first | M | - |
| AU-20 | Audio Mixer asset: groups tree (user-made), each with volume, pitch, send / receive | Window > Audio Mixer, add groups | four fixed groups (`A/AudioMixer.hpp:35`), editor panel `E/OkayPanels.cpp:103` | Partial | A mixer asset: tree of named buses, each with volume, pitch, mute, solo, effect list; sources pick a bus; saved with the project | L | - |
| AU-21 | Mixer effects: low / high-pass, param EQ, compressor, limiter, echo, flange, chorus, distortion, pitch shifter, normalize, SFX reverb, send, receive, duck volume | Add effect to group | ducking of Music under Voice (`duckMusicUnderVoice`), one reverb bus | Missing | Effects per bus: EQ (3 band), compressor, limiter, high / low pass, delay, reverb, send / receive | L | - |
| AU-22 | Ducking (side-chain from any group to any group; threshold, ratio, attack, release) | Add Duck Volume + Send | fixed Voice -> Music duck with level, attack, release (`A/AudioMixer.hpp:60-67`) | Partial | Any bus ducks any bus, threshold on the input level | M | Zero-setup dialogue ducking |
| AU-23 | Snapshots (saved mixer states) and transition to snapshot over time; weighted blend | Create snapshot, TransitionTo | none (7.1 Open) | Missing | Named snapshots of all bus values, blend over seconds; script call `audio_snapshot("Underwater", 0.5)` | M | - |
| AU-24 | Exposed parameters (set from script by name) | Right-click > Expose | group volume calls `set_group_volume` | Partial | Any bus or effect value by name from scripts and visual script | S | - |
| AU-25 | Mixer view: meters, solo, mute, bypass, edit in play mode | Audio Mixer window | `E/AudioMixerModel.hpp` (levels, output meters, ducking); values are for the editor session only (7.1 Open) | Partial | Save mixer edits into the project asset; per-bus meters, solo | M | - |
| AU-26 | Saved player volume settings | Write by hand with PlayerPrefs | `AudioMixer` LoadSettings / SaveSettings (7.4), settings screen sliders | Done | - | - | Built in |
| AU-27 | Import: force to mono, normalize, ambisonic | Import settings | `forceMono` (`engine/include/okay/Core/ImportSidecar.hpp:130`), shown in `E/ProjectPanelUI.cpp:514` | Partial | Normalize option; ambisonic not needed | S | - |
| AU-28 | Import: load in background, preload audio data | Import settings | `stream` (load as it plays) | Partial | Load in background (no hitch at scene load) and "load when first played" | M | - |
| AU-29 | Import: load type (decompress on load, compressed in memory, streaming) | Import settings | whole decode or stream | Partial | "Keep compressed in memory" (decode as it plays from RAM) | M | - |
| AU-30 | Import: compression format (PCM, ADPCM, Vorbis), quality, sample-rate setting (preserve / optimize / override) | Import settings | `quality` stored and not applied (7.2 Open); no re-encode | Missing | Our own ADPCM encoder for exported games; sample-rate convert at import; per-platform overrides | L | - |
| AU-31 | Formats: WAV, OGG, MP3, AIFF, tracker modules (MOD, IT, S3M, XM) | Drop files | WAV, OGG Vorbis, MP3, FLAC (`A/*Decoder.hpp`), tested against references | Partial | AIFF; tracker modules optional | M | FLAC support; fuzzed decoders |
| AU-32 | Multichannel (5.1 / 7.1) output and clips | Speaker mode setting | stereo mix only; >2 channels averaged to mono (7.2 Open) | Missing | 5.1 / 7.1 output with 3D panning, multichannel clips kept | L | - |
| AU-33 | Project audio settings: global volume, rolloff scale, doppler factor, default speaker mode, DSP buffer size, sample rate, max virtual / real voices, disable audio | Project Settings > Audio | `sampleRate` static (`A/AudioMixer.hpp:22`), master volume | Partial | One "Audio settings" page with all of these, saved per project | M | - |
| AU-34 | Audio on its own thread (callback-driven) | Automatic | mixed on the game thread, queue lead 71-500 ms (`A/AudioFeed.hpp`) | Partial | Mix on a sound thread (allowed thread wrapper for Windows rule 21a) for low latency independent of frame rate | L | Adaptive lead already avoids stutter at low fps |
| AU-35 | Audio Clip asset info and preview: waveform, play in Inspector, length, channels, rate | Select clip | waveform thumbnails in `E/ProjectPanel.cpp:828` | Partial | Inspector preview with play / stop, loop, info line | S | - |
| AU-36 | Random containers (pick from list, avoid repeat, random pitch / volume) | Audio Random Container (Unity 2023+) | `MusicPlayer` shuffle for music only | Missing | "Sound Set" asset: list, random / sequence / no-repeat, pitch and volume range, cooldown; used by footsteps and hits | M | - |
| AU-37 | Music: playlist, crossfade | Write by hand | `C/MusicPlayer.hpp` (tracks, shuffle, crossfade), `music_*` script calls, visual nodes | Done | - | - | Built in |
| AU-38 | Beat-synced music (scheduling on dspTime) | PlayScheduled + AudioSettings.dspTime | none | Missing | Audio clock read from scripts; start on next bar | M | - |
| AU-39 | Spatializer plugin, HRTF, occlusion | SDK plugins | built-in occlusion (raycast based) and distance muffling | Partial | Our own simple HRTF-like ear delay / head shadow option | M | Occlusion with no plug-in |
| AU-40 | Audio from scripts: play, stop, volume, pitch, group volume | API | OkayScript `play_sound`, `set_volume`, `set_pitch`, `set_group_volume`, `master_volume`, `save_audio_settings` | Partial | Per-source handle calls (pause, seek, fade, is playing), spectrum / output levels (`GetSpectrumData`) | M | - |
| AU-41 | Spectrum and output data for visualizers | GetSpectrumData / GetOutputData | output meters only in editor | Missing | FFT of the master or a bus, readable from scripts | M | - |
| AU-42 | Microphone input | Microphone class | not found | Missing | Capture device through the own platform layer; clip from mic | M | - |
| AU-43 | Video audio routing | Video Player audio output | not in this group | Missing | - | - | - |
| AU-44 | Captions for sounds | none in Unity | `caption` on Audio Source (32.2) | Done | - | - | Beats Unity |
| AU-45 | Pause all audio on game pause / focus loss | AudioListener.pause, ignoreListenerPause | focus mute in `player/PlayerRun.cpp` (7.4) | Partial | Pause-menu pause with "keeps playing during pause" flag for UI sounds | S | - |
| AU-46 | Timeline audio tracks | Timeline | area 10, not checked here | Unverified | - | - | - |
| AU-47 | Audio profiler (voices, CPU, memory per clip) | Profiler audio module | none | Missing | Voice count, mix time, clip memory in F3 and the Profiler | S | - |

**Unity pain points we can beat:**
- Unity's mixer cannot be changed per game object at run time and snapshots cannot be blended freely in script without
  weights juggling: make snapshots plain data with a one-line blend call (AU-23).
- Unity supports only one Audio Listener; split-screen games need hacks (AU-16).
- Unity's audio import settings are confusing (three load types x three formats x preload / background); one "how it
  is used" choice (short effect / long music / voice line) that sets the rest would be easier (AU-28 to AU-30).
- Random containers arrived late and are limited; a Sound Set with no-repeat and cooldown is a common need (AU-36).
- Captions are built in here; Unity has none (AU-44).

**Do first:**
1. **AU-20 + AU-24 + AU-25 Mixer asset with user buses.** Replace the four fixed groups by a saved tree of buses
   (keeping SFX, Music, UI, Voice as the default tree so old scenes load), in `A/AudioMixer.hpp` / `engine/src/Audio/AudioMixer.cpp`;
   Audio Source picks a bus by name; editor mixer window (`E/OkayPanels.cpp`, `E/AudioMixerModel.hpp`) edits and saves
   the asset; scripts `set_bus_volume(name, v)`. Test: a source on a nested bus is scaled by both levels; save / reload keeps the tree.
2. **AU-21 + AU-22 Effects per bus and general ducking.** EQ, compressor / limiter, high / low pass, delay, reverb send;
   duck any bus from any bus. Test: measured gain reduction of a compressor on a known sine; a ducked bus falls by the set level within the attack time.
3. **AU-23 Snapshots.** Named states of all bus values and effect values; blend over time. Test: halfway through a 1 s
   transition the bus volume is the mid value; script and visual node both reach it.
4. **AU-3 Voice limit and priority.** Project cap, per-source priority, steal quietest, virtual voices keep their play
   position. Test: 100 one-shots with cap 32 keep the 32 loudest; a virtualised loop resumes at the right time.
5. **AU-34 Mix on a sound thread.** Move `RenderStereo` behind a lock-free command queue fed from the game thread; keep
   the queue mode as fallback for the web build. Test: a game loop that stalls 200 ms produces no gap in the headless
   device model; existing `audio_mixer` and `spatial_audio` tests still pass.

---

## Input  (our feature map areas: 8.1 - 8.8)

Shape of today's system: the old polling API (`I/Input.hpp`) feeds a typed action system (`I/ActionSet.hpp`) with
value types, composites, processors, interactions with phases, control schemes, action maps with priority and consume,
a text asset (`.okayinput`), runtime rebinding with conflicts and saved overrides, local players with device pairing
(`I/PlayerInput.hpp`), gestures, on-screen controls (`C/TouchControls.hpp`), haptics patterns, recording and a
debugger. This is the deepest of the three areas; most gaps are editor workflow and device breadth, not core logic.

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| IN-1 | Old polling API: GetKey / Down / Up, GetMouseButton, mousePosition, GetAxis, anyKey, inputString | Input class | `I/Input.hpp`; keys incl. F1-F12, navigation block, left / right modifiers (8.1) | Done | Windows key path never run on Windows (8.1 Open) | S | - |
| IN-2 | Input Manager virtual axes (gravity, sensitivity, dead, snap, invert) | Project Settings > Input Manager | `InputActions::Response` (deadzone, curve, sensitivity, invert) | Partial | "Gravity" (return speed) and "snap" for keyboard axes | S | - |
| IN-3 | Action asset (.inputactions) with maps, actions, bindings | Create asset, edit in window | `.okayinput` text asset (`I/InputAsset.hpp`), shipped default, exported with the game | Done | - | - | Plain text, diff-friendly |
| IN-4 | Action types: value, button, pass-through; control types (Button, Axis, Vector2, Vector3, Quaternion, Touch, Any) | Set type per action | `ValueType` Button / Axis1D / Vector2 / Vector3 (`I/ActionSet.hpp:26`) | Partial | Pass-through (every device change, no strongest-wins) and "Any" type; quaternion only with gyro | S | `sum` option to add bindings |
| IN-5 | Initial state check | Option on action | not found | Missing | Option: a held key when the map turns on counts as pressed | S | - |
| IN-6 | Composites: 1D axis, 2D vector (mode: digital / digital normalized / analog), 3D vector, button with one / two modifiers | Add composite binding | `AddAxis`, `AddVector2`, `AddVector3`, `AddChord` | Partial | Vector mode choice (keep analog vs normalize), "which side wins" for 1D axis | S | - |
| IN-7 | Binding paths with wildcards and usages (`<Gamepad>/buttonSouth`, `*/{Submit}`) | Pick in binding dropdown | text paths (`key:w`, pad names, `gesture:swipeup`) | Partial | Usage paths ("primary action", "back") and any-device wildcards | M | - |
| IN-8 | Interactions: press (press only / release only / both, threshold), hold (duration), tap, slow tap, multi-tap, plus custom | Add interaction | `Interaction::Kind` Press, Release, PressRelease, Hold, Tap, MultiTap, Repeat, Chorded | Done | "slow tap" can be built from Hold + release; custom interactions from script missing | S | Repeat and chorded built in |
| IN-9 | Processors: normalize, clamp, invert, scale, axis / stick deadzone, compensate rotation / direction, custom | Add processor | `Processor::Kind` Deadzone, Invert, Scale, Normalize, Swizzle, Smooth, Curve, Clamp, Axial | Done | Custom processors from script | S | Smoothing, curve and axial deadzone built in |
| IN-10 | Phases and callbacks: started, performed, canceled; WasPressedThisFrame / WasReleased / IsPressed; ReadValue | Subscribe or poll | `Phase`, `PhaseEvent`, `Pressed`, `Held`, `Value`, `ia_started/performed/canceled` | Done | - | - | - |
| IN-11 | Hold progress (GetTimeoutCompletionPercentage) | Script | `ActionDef::Progress()`, `ia_progress` | Done | - | - | - |
| IN-12 | Action maps: enable / disable, switch current map | Script | `SetMapEnabled`, `PushMap / PopMap` with priority, consume, block | Done | - | - | Priority stack with consume (Unity has none) |
| IN-13 | Control schemes with device requirements (required / optional); auto switch | Define schemes | `ControlScheme`, `SetScheme`, `SetAutoSwitch` | Partial | Device requirement lists per scheme (required / optional), so a scheme is picked by the devices present | S | - |
| IN-14 | Binding groups per scheme | Tick scheme per binding | `BindingSpec` group | Done | - | - | - |
| IN-15 | Action editor window: tree of maps / actions / bindings, properties pane, "listen" for a binding, search, copy / paste, undo | Double-click asset | Input Actions window drawn by OkayUI (`E/InputActionsWindow.hpp`, `okayui/screens/OkayUIEditorPanels.cpp`) | Unverified | Never clicked through in a real window (8.3.7); check listen-to-bind, search, copy / paste and undo in it | M | Live view of values while playing |
| IN-16 | Code-defined actions shown and editable | n/a | code actions show only in live view (8.3 Open) | Partial | Show code actions as read-only rows with "move to asset" | S | - |
| IN-17 | Generate C# class from the asset (typed access) | Tick "Generate C# Class" | none; name-based `ia_value("Jump")` | Missing | Generate an OkayScript (and C#) module with one constant / property per action so typos fail at compile time | M | - |
| IN-18 | Interactive rebinding: listen, exclude controls (mouse moves), with cancel key, expected control type, OnMatchWaitForAnother, composite part by part | RebindingOperation | `C/UIKeybindField.hpp` `Listen()` keys / pad buttons / four-key sets; `ActionSet::Rebind`, `Conflicts` | Partial | Rebind of any part of any composite (1D axis, 3D vector, pad button inside Move show "None", 8.3 Open), a cancel key, excluded controls, wait-a-moment option | M | Conflict list built in |
| IN-19 | Save / load rebinds (SaveBindingOverridesAsJson), reset one / all | Script | `ExportOverrides`, `ImportOverrides`, `SaveOverrides`, `ResetOverride(s)`, per player | Done | - | - | Saved per player with response settings |
| IN-20 | Binding display strings and device icons (GetBindingDisplayString) | Script + icon sets | own drawn badges (8.2.5), `ia_label` | Partial | Icon artwork sets per device family; text form option (short / long) | M | - |
| IN-21 | Rebinding UI sample (rebind screen) | Copy the sample | Controls screen (`UIGallery::AddControlsScreen`, test `controls_screen`) | Done | - | - | Prebuilt, not a sample to copy |
| IN-22 | Player Input component: actions asset, default scheme, default map, behaviour (send messages / broadcast / events / C# events), camera, UI input module | Add Player Input | `C/LocalPlayerInput.hpp` (`device`, `controller`, `autoSwitch`) | Partial | Default map, "how actions reach scripts" choice (messages to script functions `on_<action>`), camera link for split screen | M | - |
| IN-23 | Player Input Manager: join behaviour (press button / when action triggered / manually), player prefab, max players, joining enabled, split screen (fixed number, set rect), on joined / left events | Add Player Input Manager | `I/PlayerInput.hpp` (`Join`, `PollJoin`, `Leave`, `onJoin`); camera `rectX..rectH` (`C/Camera.hpp:57`) | Partial | A scene component: player Object Template spawned on join, max players, join-by-action, split screen that sets each player's camera rect, joined / left messages to scripts | M | - |
| IN-24 | Device pairing per user, lost / regained device | InputUser | pairing per player; hot-plug events via each app's own loop (8.2 Open) | Partial | Device-lost / regained events to scripts; pause and "reconnect controller" prompt | S | - |
| IN-25 | Gamepad: buttons, sticks, triggers, d-pad; up to many pads | Gamepad class | 8 pads, per-player dead zone / curve (8.2) | Partial | Share / misc, paddles, touchpad click not read (8.2 Open) | S | - |
| IN-26 | DualShock / DualSense specifics: light bar, touchpad, adaptive triggers, gyro | Device subclasses | gyro read for remapping profiles only (`I/PlatformGamepad.hpp:54`); no light bar / triggers (8.2 Open) | Partial | Gyro and accelerometer as action controls; light bar colour; adaptive triggers through own HID report writer | L | - |
| IN-27 | Joystick / HOTAS / wheel (generic HID) | Joystick class, HID support | controller families and generic pads (8.2.4) | Partial | Generic HID axes beyond pad layout (wheels, flight sticks, pedals) as bindable controls | M | - |
| IN-28 | Mouse: position, delta, scroll, buttons incl. side | Mouse class | `MouseDelta`, `Wheel` bindings, side buttons (unverified on Windows) | Partial | Horizontal scroll; raw (unaccelerated) delta on Windows checked | S | - |
| IN-29 | Keyboard by physical position vs layout; text input with IME | Keyboard class, onTextInput, IME | `SetKeysByPosition` (off, no Settings toggle), typed text (8.1.3) | Partial | Settings toggle; IME composition events (also UI-42) | M | - |
| IN-30 | Pen / stylus (pressure, tilt, eraser) | Pen class | none | Missing | Pen device through the own Windows pointer messages | M | - |
| IN-31 | Sensors (accelerometer, gyro, attitude, gravity) on phones | Sensor classes | none on mobile (`grep` gyro only in pad profiles) | Missing | Phone sensors through the Mobile system; bindable as Vector3 | M | - |
| IN-32 | Touch: touches list, phases, tap count, enhanced touch, touch simulation from mouse | Touchscreen / EnhancedTouch | touch list, mouse acts as a finger on touch controls (`mouseHeld`), gestures (8.4) | Done | - | - | Gestures (pinch, rotate, swipe) built in |
| IN-33 | Gestures bound to actions | Not built in | `Gestures::Bind`, `gesture:` bindings | Done | - | - | Beats Unity |
| IN-34 | On-screen stick and button (on-screen controls bound to control paths) | Add On-Screen Stick / Button | `C/TouchControls.hpp` VirtualJoystick (floating, dead zone, fade), TouchDPad, TouchButton | Done | - | - | D-pad and floating stick built in |
| IN-35 | Haptics: rumble low / high motor, pause / resume / reset, phone vibration | SetMotorSpeeds | `I/Haptics.hpp` patterns, `Input::Rumble(player)`, strength setting; real pads unverified; no phone rumble (8.6 Open) | Partial | Phone vibration; vibration slider on the Settings screen | S | Patterns built in |
| IN-36 | Input debugger: devices, layouts, live values, remote devices | Window > Analysis > Input Debugger | `I/InputDebug.hpp`, `E/InputDebugger.hpp` (8.7.8) | Unverified | Run in a real window | S | - |
| IN-37 | Input recording and replay (InputEventTrace) | Script | `I/InputRecorder.hpp` | Partial | Tie recording to scene and random seed (8.7 Open) | M | - |
| IN-38 | Input test fixtures (fake devices in tests) | InputTestFixture | headless feeds used by many tests (`input_deep`, `input_wiring`) | Done | - | - | - |
| IN-39 | Update mode (dynamic update, fixed update, manual) | Input settings | `InputActions::Tick`, `ActionSet::Update(dt)` per frame | Partial | Option to read in the fixed physics step without losing taps | S | `InputBuffer` (buffer, coyote time) built in |
| IN-40 | Input settings: default press point, tap / slow tap / multi-tap times, dead zone min / max, background behaviour, editor play-mode behaviour | Project Settings > Input System | values set per interaction / processor | Partial | One project page for defaults, background behaviour (reset on focus loss) | S | - |
| IN-41 | Blocking gameplay input under UI | Check EventSystem.IsPointerOverGameObject | `Input/GameInput` masks (8.5), `EventSystem.blockWorldClicks`, `IsPointerOverUI` | Partial | The mask is a fixed list of known components (8.5 Open): let any widget or map declare "captures input" | S | Automatic for built-in menus |
| IN-42 | UI input module wired to actions (point, click, scroll, navigate, submit, cancel, tracked device) | Input System UI Input Module | Event System uses action names for submit / cancel / navigate, but navigation also hard-codes keys (`C/UINavigation.hpp:257`) | Partial | UI reads only the "UI" map; per-player UI (multiplayer event system) | M | - |
| IN-43 | Multiplayer UI (each player navigates their own panel) | MultiplayerEventSystem | not found | Missing | One focus per player, each bound to its own pad | M | - |
| IN-44 | Script access (C#, visual scripting nodes) | API + On Input System Event nodes | ~30 `ia_*` calls, `Input.Player*` engine-API nodes | Partial | Visual "On Action Performed / Started / Canceled" event nodes; C# and Lua through `scripts/okay_api.json` checked | S | - |
| IN-45 | Cursor: lock, confine, visible, custom cursor image and hotspot | Cursor class | `I/Cursor.hpp` lock and visibility (8.4.1) | Partial | Confine to window, custom cursor image with hotspot | S | - |
| IN-46 | Virtual mouse driven by a pad (for UI) | Virtual Mouse sample | not found | Missing | Pad-driven cursor widget for mouse-only UIs | S | - |
| IN-47 | XR controllers / tracked devices | XR input | out of scope (no XR in engine) | Missing | Not planned | - | - |
| IN-48 | Virtual controller output to other programs | Not in Unity | OkayInput app, VirtualPad seam (8.8), blocked on signing | Partial | Driver blocked on the owner's signing account | L | Beats Unity |

**Unity pain points we can beat:**
- Unity's action editor and its Player Input component are hard to learn (four "behaviour" modes, generated classes,
  callback context objects). One plain choice ("call `on_<action>` in my script") plus polling is simpler (IN-22).
- Interactive rebinding of composites is notoriously fiddly in Unity; our Controls screen is prebuilt, finish it for
  every composite part (IN-18).
- Unity has no built-in gestures, no input buffer / coyote time and no action-map priority stack; we do (IN-12, IN-33, IN-39).
- Multiplayer UI in Unity needs a second event system per player; one Event System with per-player focus is easier (IN-43).

**Do first:**
1. **IN-23 + IN-22 Player join component with split screen.** A scene component over `I/PlayerInput.hpp`: player Object
   Template, max players, join by any button or by an action, spawns a player per join, sets each camera's rect
   (`C/Camera.hpp:57`) for 2 / 3 / 4 players, sends `on_player_joined / on_player_left`. Inspector + save / load. Test:
   two fake pads press A, two players spawn with their own pad and their cameras split the screen; leave removes one.
2. **IN-18 Rebind every composite part.** `C/UIKeybindField.hpp` and `I/RemapModel.hpp` list each part of 1D / 2D / 3D
   composites and pad buttons inside them; cancel key, excluded controls. Test: rebind the "left" part of Move to a
   pad button, save, reload, value reads -1 on that button.
3. **IN-15 + IN-17 Action editor proven in a real window, plus typed access.** Click through the OkayUI Input Actions
   window (listen, search, copy / paste, undo), then generate an OkayScript module with one name per action. Test: a
   script using a removed action fails to compile with line and column.
4. **IN-42 + IN-43 UI only through the UI map, with per-player focus.** Remove hard-coded keys from `NavigateUI`
   (`C/UINavigation.hpp:257-261`), read the "UI" map; one focus per player. Test: rebinding Navigate to arrows only
   stops W from moving focus; two pads move two separate focus rings.
5. **IN-26 + IN-31 Motion controls.** Gyro / accelerometer from pads (already read in `I/PlatformGamepad.hpp`) and phones
   as Vector3 controls bindable in the asset. Test: a fake pad sensor value reaches an action through a scale processor.

# Group: Rendering, lighting, materials, post, particles, terrain

_Unity-parity gap analysis: Rendering, Lighting, Materials, Post, Particles, Terrain (research pass, 2026-12-14)_

Written 2026-12-14 by a research agent. Nothing in the repository was changed, built or run for this page.
**Unity facts are from memory** of the public Unity Manual and Scripting Reference (no live web pages were read).
**OkayEngine facts** come from reading the code on the current checkout (paths below are relative to the repo root;
`C/` = `engine/include/okay/Components/`, `R/` = `engine/include/okay/Render/`, `okr/` = `engine/src/Render/OkayRenderer/`,
`ed/` = `editor/`). The feature map pages 2.x, 26.x, 29.x and 38.13 were checked against the code; where they disagree,
the code wins and the row says so.

Status words: **Done** (same depth or better, tested, in editor + runtime + save + script), **Partial**, **Missing**,
**Unverified** (code exists but is not wired, not run, or only on Linux / OpenGL / Mesa).
"OKR" in the Gap column = the work belongs inside OkayRenderer (bgfx; `docs/rendering/okay_renderer.md`); the old GL / D3D11 /
D3D12 renderers are to be deleted (finish line, okay_renderer.md line 3508), so no gap below should be built in them.

General facts that apply to every area:
- The Inspector is hand-written in `ed/main.cpp`; anything not drawn there falls to the property-registry fallback
  (`ed/main.cpp:23037`, `DrawFallbackInspector`). Only Camera, Light, ReflectionProbe, MeshRenderer and ParticleSystem
  register properties among this group's components (`engine/src/Scene/BuiltinProperties.cpp:116-627`).
- The one script API (`scripts/okay_api.json`) has areas Camera (9 calls) and Particles (3 calls) and **no** Lighting,
  Material, Rendering, Post or Terrain area. Older OkayScript built-ins `set_light`, `post_set`, `fog_set`
  (`engine/src/Scripting/OkayScriptVM_World.cpp:383`, `OkayScriptVM_Camera.cpp:186`) and generated component bindings
  (`engine/src/Scripting/ScriptBindingsGenerated.cpp`) cover some fields.
- Nearly all OkayRenderer features are tested only on Linux / OpenGL (Mesa llvmpipe); Direct3D 11/12, Vulkan and Metal never ran
  (feature map 38.13 Status). Every "Done" below that depends on OKR therefore means "Done on OpenGL; Windows unverified".

---

## Rendering [RN]  (our feature map areas: 2.1, 2.8, 2.10, 38.1, 38.13, 38.14)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| RN-1 | Render pipeline choice (Built-in / URP / HDRP) | Picks a pipeline asset in Graphics settings; features differ per pipeline | One renderer, OkayRenderer, every feature in one path (`okr/`, 38.13); old renderers only via `OKAY_RENDERER=legacy` | Done | Finish line items 1-4 (okay_renderer.md:3508): run D3D11 on Windows, then delete legacy. OKR | L | Yes: no pipeline split, no asset conversion between pipelines |
| RN-2 | Graphics API list per platform | Player Settings > Other > Graphics APIs, ordered list | `OKAY_RENDERER` = auto, d3d11, d3d12, vulkan, gl, metal, software, fixed order per OS (38.13.1) | Partial | Per-project API order in Build Settings, saved in the project, read by the player before `--renderer`. OKR | S | Fallback to our own software backend never shows a black screen |
| RN-3 | Pipeline asset (per-quality render settings object) | Creates a URP Asset, assigns per quality level; edits HDR, MSAA, shadows, render scale in it | No asset. Settings are spread over `RendererSwitch` (`Core/DisplaySettings.hpp:10-70`), the scene's `RenderSettings` (`Scene/Scene.hpp:458-602`) and env vars | Partial | A project "Render Settings" file (plain text, our own format) holding the defaults for every `RendererSwitch` plus shadow distance, cascades, render scale; editor page in Build Settings; player loads it before `ApplyQuality` | M | Could be one readable text file diffable in git |
| RN-4 | Quality levels: list | Project Settings > Quality: add, rename, delete levels; per-platform default | Fixed 4 levels Low/Medium/High/Ultra (`DisplaySettings.hpp`, `kQualityLevels = 4`), auto pick on first run | Partial | Project-defined levels (add / rename / remove / reorder), per-platform default level, saved in the project settings file of RN-3 | M | Auto pick for this PC already exists (`SetQualityAuto`); Unity has none |
| RN-5 | Quality level: per-level options | Each level sets shadows, shadow distance, cascades, texture quality, anisotropic, LOD bias, max LOD, particle raycast budget, soft particles, realtime reflection probes, vSync, async upload | `QualityPreset` (shadows, per-pixel, bloom, SSAO, FXAA, shadow res/distance/cascades, softness) plus ~50 `RendererSwitch` values per level (`DisplaySettings.hpp:105-117`) | Partial | Editable per-level values in the editor (today hard-coded table); add vSync, anisotropy cap, max LOD level, particle budget, texture mip cap per level | M | Many more switches than Unity, each with plain tooltip, shared with the game's Settings screen (`RendererSwitchRow`) |
| RN-6 | Graphics features window / runtime settings menu | Writes own settings UI with QualitySettings API | `ed/RendererSettingsPanel.cpp` and the game's Settings screen draw from one table (`RendererSwitchRow`) | Done | - | - | Yes: the in-game Settings screen comes for free |
| RN-7 | Camera: projection, FOV, FOV axis, near / far | Inspector fields | `C/Camera.hpp:27-40`; Inspector `ed/main.cpp` Camera section | Done | - | - | - |
| RN-8 | Camera: physical camera (focal length, sensor, gate fit, lens shift, ISO, shutter, aperture) | Ticks Physical Camera, picks sensor preset | Focal length, sensor height, sensor presets (Full frame, APS-C, Super 35, Micro 4/3), lens shift (`Camera.hpp:45-89`). Aperture / shutter live in scene post (`dofFStop`, `motionBlurShutter`, `Scene.hpp:578-582`) not on the camera | Partial | Move f-stop, shutter, ISO onto the camera (per camera exposure and depth of field), gate fit modes (fill / overscan), sensor width | M | Dutch angle, zoom easing, FOV kick are built in |
| RN-9 | Camera: clear flags / background type | Skybox, Solid Color, Depth Only, Nothing | All four (`Camera.hpp:60`, `ClearPlan`) | Done | - | - | - |
| RN-10 | Camera: culling mask | Layer mask dropdown | `cullingMask` (`Camera.hpp:52`), Inspector section `ed/main.cpp:14460` | Done | - | - | - |
| RN-11 | Camera: viewport rect | x, y, w, h | `rectX..rectH` (`Camera.hpp:57`), Inspector `ed/main.cpp:14452` | Done | - | - | - |
| RN-12 | Camera: depth / priority | Cameras draw by depth | `depth` (`Camera.hpp:65`), `Scene::CameraStack` | Done | - | - | - |
| RN-13 | Camera stacking (base + overlay, URP) | Adds overlay cameras to a base camera's stack | Depth Only / Don't Clear overlay; "Add overlay camera" button. Overlay cameras do not depth-test against the ones below; 2D ortho scene draws sprites from the main camera only (2.10 Open) | Partial | Shared depth between stacked cameras in OKR (keep depth target across views); sprites drawn per camera. OKR | M | - |
| RN-14 | Render textures as camera targets | Create Render Texture asset, set Camera.targetTexture, use it on a material or RawImage | `Camera::renderTarget` names a CPU picture (`Camera.hpp:77`, `R/CameraStack.hpp:111`); **nothing reads it** except a C++ call: no material, UI image or script uses it (grep of `CameraTarget(`) | Unverified | "Camera Picture" asset: name usable as a texture path (`camera:<name>`) in MeshRenderer, UI image and particle textures; kept on the GPU (no read-back) in OKR; size, format (8-bit / HDR), depth, MSAA, mip options; script call `Camera.picture` | M | Could need no asset file at all: a name is enough |
| RN-15 | Render texture options | Size, anti-aliasing, color format, depth bits, mipmaps, dimension (2D / cube / 3D), dynamic scaling, random write | None (follows RN-14) | Missing | With RN-14: size, format, depth, MSAA, mips, cube; OKR `Device::CreateRenderTarget` already has most (`okr/Device`) | M | - |
| RN-16 | Per-camera HDR / MSAA / dynamic resolution toggles | Camera Inspector: Allow HDR, Allow MSAA, Allow Dynamic Resolution | Global only (`RendererSwitch::AntiAliasing`, `RenderScale`, `DynamicResolution`) | Missing | Per-camera overrides (Use quality default / On / Off) for anti-aliasing, render scale, post on/off; a minimap camera can skip TAA and post. OKR | S | - |
| RN-17 | Per-camera post-processing on/off, volume mask | Camera > Rendering > Post Processing, Volume Mask, Volume Trigger | Post is one scene-wide setting; not per camera | Missing | Per-camera "Screen effects" switch and a layer mask choosing which Look volumes affect it (needs PP-1). OKR | S | - |
| RN-18 | Camera: occlusion culling toggle, per-layer cull distances | Camera.useOcclusionCulling, layerCullDistances | Occlusion is global (`visibility::OcclusionCullingEnabled`) | Missing | Per-camera occlusion switch and per-layer far distances (32 floats on the camera) | S | - |
| RN-19 | Camera: target display / multi-display | Target Display 1-8 | None found | Missing | Output index per camera for second monitors (Windows first). Platform + OKR | M | - |
| RN-20 | Camera preview in Scene view | Selected camera shows a small preview | Camera Preview window (2.10 Editor) | Done | - | - | - |
| RN-21 | Camera gizmo (frustum) | Frustum lines in Scene view | Not checked in code | Unverified | Confirm frustum drawing for perspective and ortho, viewport-rect-aware | S | - |
| RN-22 | Screen point to ray / world to screen | Camera.ScreenPointToRay etc. | `Camera::ScreenPointToRay`, `WorldToScreen`, script `screen_to_world`, `world_to_screen` | Done | - | - | - |
| RN-23 | Cinemachine-like virtual cameras | Virtual cameras, blends, brains | `C/VirtualCamera.hpp`, `CinemachineBrain.hpp`, camera rigs (4.6-4.8) | Partial | Out of this group (area 4); listed only for routing | - | - |
| RN-24 | Frustum culling | Automatic | `R/Culling.hpp`, counters in Stats | Done | - | - | Debug switch to turn it off in Stats panel |
| RN-25 | LOD Group: levels and switch rules | LOD Group with % screen height bars; drag meshes in; fade mode (none / cross-fade / speed tree), animate cross-fade | `C/LODGroup.hpp`: up to 6 levels, distance or screen size, hysteresis, cull distance / screen, force level, debug tint; cross-fade 8 frames (OKR); auto LOD at import (`ModelImportOptions::generateLods`) | Done | - | - | Auto-generated LOD meshes at import (Unity needs a separate tool); per-camera remembered levels |
| RN-26 | LOD Group editor workflow | Draggable coloured bar for levels, camera slider preview, drag renderers into levels | Inspector fields + Scene-view distance rings (2.8 Editor); no draggable bar or preview slider found | Partial | Coloured level bar with drag handles and a "preview distance" slider that forces the level in the Scene view; drag a mesh file onto a level | M | - |
| RN-27 | LOD Bias / Maximum LOD level | Quality setting | `RendererSwitch::ObjectDetail` (0.5..2x) | Partial | Max LOD level (never draw LOD 0 on Low) | S | - |
| RN-28 | Occlusion culling (baked, Umbra) | Window > Rendering > Occlusion Culling: bake, visualise; occluder / occludee static flags; occlusion areas; portals | Runtime: Occluder components rasterised on CPU (`C/Occluder.hpp`, `Optimize/OcclusionBuffer`) plus OKR GPU depth read-back (38.13.16). No bake, no portals | Partial | Occlusion portals (door open/closed), "occludee" flag, an overlay that shows what was hidden (OKR already counts it). No bake needed if GPU path is fast; measure first | M | No bake step to forget; works with moving occluders |
| RN-29 | Static flags (Contribute GI, Occluder, Batching, Navigation, Reflection Probe, Off-mesh link) | Static dropdown on every object | One `GameObject::isStatic` bool (`Scene/GameObject.hpp:148`) | Partial | Split into flags (batching, light bake, occluder, reflection probe, navigation), Inspector dropdown, multi-select edit | S | - |
| RN-30 | GPU instancing | "Enable GPU Instancing" on material | Automatic: runs of one mesh + one material drawn instanced (38.13.12) | Done | - | - | Automatic, no checkbox |
| RN-31 | Static batching | Static flag + build-time merge | `Optimize/BatchPlanner`, Stats counters (2.8) | Done | - | - | - |
| RN-32 | Dynamic batching / SRP batcher | Toggles | Small dynamic batches (2.8.4); OKR per-draw uniform state | Done | - | - | - |
| RN-33 | Per-object draw call breakdown (Frame Debugger) | Window > Analysis > Frame Debugger: step draws, see state, targets | Per-pass GPU/CPU timing (38.13.13), Stats panel; no draw-by-draw stepper | Missing | Frame stepper window: list of OKR views and draws, click shows target picture and bound textures; uses `Device` read-back. OKR | L | Could show plain names per pass ("sun shadows", "glass") |
| RN-34 | Render order: render queue on material | Material > Render Queue (Geometry 2000, AlphaTest 2450, Transparent 3000, +/- offsets) | None on `MeshRenderer`/`Material` (no queue field; grep) | Missing | "Draw order" integer on the material (and MeshRenderer override) used by OKR's opaque / cut-out / see-through sort keys; tests for a decal-like quad drawn after its floor | S | - |
| RN-35 | Sorting layers + order in layer (2D and 3D transparents) | Sorting Layer, Order in Layer on renderers; Sorting Group | Sprites only: `sortingLayer`, `sortOrder` (`C/SpriteRenderer.hpp:32`). Meshes, particles, lines: none | Partial | Same two fields on MeshRenderer, ParticleSystem, LineRenderer, TextRenderer; a "Sort Group" component that keeps children together; project list of named sorting layers | M | Weighted blended transparency (38.13.39) already removes many sort problems |
| RN-36 | Transparency sort mode (perspective / ortho / custom axis) | Graphics settings | Not found | Missing | Project setting: sort by distance, by depth, or along an axis (for 2.5D) | S | - |
| RN-37 | Order-independent transparency | Not built in (HDRP has none either) | Weighted blended OIT (38.13.39) | Done | - | - | Yes |
| RN-38 | Rendering layers / light layers mask on renderers | Renderer > Rendering Layer Mask | None | Missing | See LT-12 (one mask on MeshRenderer, read by lights, decals, probes). OKR | M | - |
| RN-39 | Motion vectors per renderer | Camera Motion Only / Per Object / Force no motion | Motion vectors from all geometry (38.13.19) | Partial | Per-renderer choice (e.g. turn off for a skybox prop). OKR | S | - |
| RN-40 | Render scale / upscaling | URP Render Scale, FSR/DLSS options | Render scale 50-100 %, TAA upscale, sharpening, dynamic resolution (38.13.30) | Done | - | - | Built into quality switches |
| RN-41 | HDR rendering + HDR display output | HDR on pipeline asset; HDR output for HDR monitors | HDR target internally (2.5.1). HDR monitor output: not found | Partial | HDR10 output (scRGB / PQ swap chain) with paper-white and max-nits sliders. OKR + bgfx swap chain | L | - |
| RN-42 | MSAA | 2x / 4x / 8x | Anti-aliasing switch: off / edge smoothing / MSAA x4 / TAA (`DisplaySettings.hpp:11`) | Partial | 2x and 8x sample counts | S | - |
| RN-43 | Custom render passes / renderer features (URP ScriptableRendererFeature) | Adds a pass at an injection point in C# | No user pass hook; engine passes are fixed in `SceneRenderer` | Missing | "Render step" hook: a project `.okayshader` program plus where it runs (before transparent, after post...), its inputs (colour, depth, normals), set per camera. OKR | L | Could be one file, no C# boilerplate |
| RN-44 | Command buffers / scriptable draws | CommandBuffer.DrawMesh etc. | C interface `okr_*` for OkayScript and other languages (38.13.6) | Partial | Expose scene-level draw calls (draw this mesh with this material this frame) to the script API | M | - |
| RN-45 | Graphics.DrawMeshInstanced / indirect from scripts | Scripting | Device has instancing and indirect (38.13.15) but no script call | Missing | Script API "draw many" call. OKR | M | - |
| RN-46 | Compute shaders for users | ComputeShader assets | `.okayshader` compute programs exist (38.14.1) for engine only | Partial | Project compute programs + script dispatch call | M | Same language for every stage |
| RN-47 | Shader warm-up / precompile | Shader variant collections | Export precompiles every scene program into `data/ShaderCache` (38.14.6) | Done | - | - | Automatic |
| RN-48 | Scene view draw modes (Shaded, Wireframe, Shadow cascades, Overdraw, Mipmaps, Albedo, Normals, Lighting only, ...) | Scene view dropdown | Only a per-object `wireframe` box (`ed/main.cpp:11897`); no draw-mode menu found | Missing | Scene-view "Show" menu: lit, unlit, wireframe over lit, base colour, normals, roughness, AO, light only, overdraw, shadow cascades colours, LOD level colours, mip level. Each a debug MODE in lit.okayshader. OKR | M | Plain names and a legend |
| RN-49 | Rendering statistics | Game view Stats overlay | Stats panel with draws, culled, occluded, LOD, batches (`ed/ProjectWindows.cpp` `DrawStats`) | Done | - | - | Toggles for culling and batching right in the panel |
| RN-50 | GPU profiler module | Profiler > GPU | Per-pass timing (38.13.13), Profiler window textures | Partial | Profiler GPU track with the OKR pass list per frame | M | - |
| RN-51 | Shader / render pipeline on mobile and web | Same pipelines with tiers | OKR on Android / iOS / web written, not compiled (okay_renderer.md platform audit) | Unverified | Compile and run OKR on GLES 3 (Android) and WebGL 2 | L | - |
| RN-52 | 2D renderer (2D lights, sprite masks) | URP 2D Renderer | Sprites drawn by host painters; no 2D lights; masks UI-only (2.12 Open) | Missing | 2D lights (point / freeform / global) and sprite masks in OKR | L | - |
| RN-53 | Render pipeline converter / upgrade tools | Converts materials between pipelines | Not needed (one renderer) | Done | - | - | Yes |
| RN-54 | Unity project import of render data | - | `okay scene import-unity` converts scenes and materials (STATUS.md) | Partial | Map camera stack, quality levels and URP asset values on import | M | - |

**Unity pain points we can beat:**
- Three pipelines with different features and a material converter; we have one (keep it that way).
- Render textures need an asset, a material and a RawImage for a mirror or minimap; a camera picture name should be enough (RN-14).
- Quality levels are a wall of unexplained fields; ours already have plain labels and tooltips and feed the game's Settings screen.
- The Frame Debugger shows API-level noise; ours could show named passes in plain words (RN-33).
- Sorting transparents is a constant fight; OIT already reduces it.

**Do first:**
1. **RN-14/15 Camera pictures usable as textures.** Files: `C/Camera.hpp` (format, size), `R/CameraStack.hpp`, `okr/SceneRenderer.cpp` (keep the view's colour target, bind it by name), texture path lookup (`R/TexturePath.hpp`, `R/TextureAsset.hpp`), UI image (`C/UIRawImage.hpp`). Editor: Camera Inspector "Picture name / size / format", texture pickers list camera pictures. Save: existing `renderTarget` field plus size and format. Script: `Camera.picture_of`. Test: `okay_renderer_gl` case: camera B renders a red cube into "mirror"; a quad using `camera:mirror` shows red pixels in camera A's frame.
2. **RN-34/35 Draw order and sorting layers for meshes, particles and lines.** Files: `C/MeshRenderer.hpp`, `R/Material.hpp` (`.okaymat` key), `C/ParticleSystem.hpp`, `C/LineRenderer.hpp`, `okr/SceneRenderer.cpp` sort keys. Editor: two fields in each Inspector; project sorting-layer list in Project Settings. Save: new scene keys. Script: generated bindings. Test: two overlapping see-through quads swap order when their numbers swap.
3. **RN-48 Scene view "Show" menu (debug draw modes).** Files: `assets/shaders/okr/lit.okayshader` (a debug MODE define), `okr/SceneRenderer` (`ScreenSettings::debugView`), `ed/SceneViews.cpp` menu. Not saved in scenes (editor pref). Test: each mode renders a known flat-colour sphere to its expected value (normals mode: up-facing pixel = (0.5,1,0.5)).
4. **RN-3/4/5 Project render settings and editable quality levels.** Files: `Core/DisplaySettings.hpp/.cpp` (load table from project file), Build Settings page in `ed/`. Save: `ProjectSettings/render.txt` (our format). Player: read before `ApplyQuality`. Test: a project file with a 5th level "Handheld" is listed in Settings and its switches apply.
5. **RN-13/16/17 Per-camera options** (overlay depth test, per-camera AA / post / occlusion). Files: `C/Camera.hpp`, `okr/SceneRenderer.cpp` (camera stack views share depth), Camera Inspector. Test: overlay camera's cube is hidden behind base camera's wall when "share depth" is on.

---

## Lighting [LT]  (our feature map areas: 2.3, 2.4, 38.13.9, 38.13.20-26, 38.13.28, 38.13.31)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| LT-1 | Light types: Directional, Point, Spot | Light component Type | `C/Light.hpp:26` Directional, Point, Spot, Area | Done | - | - | - |
| LT-2 | Area light (rectangle, disc), realtime in HDRP, baked-only in built-in/URP | Type Area, width/height | Rectangle panel realtime (`areaWidth/areaHeight`, `Light.hpp:50`; OKR 38.13.9) | Partial | Disc shape; tube already via `sourceLength` | S | Realtime rectangle lights in the default pipeline (Unity URP: baked only) |
| LT-3 | Spot inner / outer angle | Inner and outer spot angle | `spotAngle` + `spotSoftness` (0..1) | Done | - | - | - |
| LT-4 | Colour and colour temperature | Filter colour + Kelvin | `color`, `useTemperature`, `temperature` | Done | - | - | Presets (Candle, Street lamp, Noon...) in the Inspector |
| LT-5 | Intensity units (lux, lumen, candela, EV100, nits) | HDRP units | `Unit::Simple` / `RealWorld` lux + lumens, Auto brightness (`Light.hpp:64`) | Partial | Candela and EV100 for spot/point; nits for area | S | Auto brightness makes real units usable without exposure fiddling |
| LT-6 | Range and falloff | Range; inverse-square in URP/HDRP | `range`, `Falloff::Linear / InverseSquare` | Done | - | - | - |
| LT-7 | Physical light size (shape radius) | HDRP Radius / Shape | `sourceRadius`, `sourceLength` (OKR only) | Done | - | - | Tube lights from a length |
| LT-8 | Light cookies | Cookie texture, size (directional) | `cookie`, `cookieScale`, built-in masks; soft in software; OKR draws them (38.13.9) | Done | - | - | Built-in masks (window etc.) |
| LT-9 | Point light cookie (cubemap) | Cubemap cookie | Spot and directional only (comment `Light.hpp:56`) | Missing | Cube cookie for point lights. OKR | S | - |
| LT-10 | Flicker / animated light | Script or Animator | Built-in `flicker`, `flickerSpeed` | Done | - | - | Yes, no script needed |
| LT-11 | Light Mode: Realtime / Mixed / Baked | Per-light Mode; Mixed Lighting mode (Baked Indirect, Shadowmask, Subtractive) | None: every light is realtime; bake writes face colours of everything (`R/SceneLightBake.hpp`) | Missing | Per-light "Bake: none / indirect only / everything" and the bake reading it; shadowmask equivalent so baked static shadows + realtime dynamic shadows mix | L | - |
| LT-12 | Culling mask / light layers / rendering layers | Light Culling Mask; URP Light Layers | None (no mask field in `Light.hpp`; grep) | Missing | `affects` layer mask on Light and `lightLayers` on MeshRenderer; OKR light loop and clusters skip by mask; Inspector layer picker. OKR | M | - |
| LT-13 | Render Mode Important / Not Important (per-pixel vs vertex) | Light Render Mode | Clustered: up to 1,024 lights, 32 per cluster; 16 without compute (38.13.23) | Done | - | - | No per-pixel light limit to manage |
| LT-14 | Indirect multiplier (per-light bounce) | Light > Indirect Multiplier | None | Missing | Per-light bounce strength read by ray-traced GI and probe bake | S | - |
| LT-15 | Shadow type: none / hard / soft | Per light | `castShadows`, `shadowSoftness`; PCSS soft shadows (38.13.31) | Done | - | - | Soft shadows widen by caster gap |
| LT-16 | Shadow strength, bias, normal bias, near plane | Per light | `shadowStrength`, `shadowBias` multiplier; slope bias automatic | Partial | Separate normal bias and near plane per light | S | Fewer fields to tune (world-space bias) |
| LT-17 | Per-light shadow resolution | Low/Med/High/Very High or custom | Atlas tiles chosen by engine (4x4 / 8x8, 38.13.9) | Missing | Per-light resolution tier (priority in the atlas). OKR | S | - |
| LT-18 | Multiple directional lights casting shadows | HDRP allows several | Only one sun casts cascades (2.3 Open, Inspector warns) | Partial | Second directional (moon) shadow map. OKR | M | - |
| LT-19 | Shadow cascades: count, split ratios, distance, cascade border fade | Quality / pipeline asset; draggable split bar | Count and distance per quality (Low 1 / Med 2 / High 3), stable cascades, cache (38.13.31) | Partial | Editable split ratios with a coloured drag bar; 4 cascades; border fade amount; cascade debug colours (RN-48) | S | Shadow cache redraws only on change |
| LT-20 | Contact shadows | HDRP Contact Shadows | Screen-space contact shadows for sun and six lamps (38.13.31) | Done | - | - | In the default path |
| LT-21 | Shadows from transparent / tinted objects | Not in URP | Tinted see-through shadows (38.13.34) | Done | - | - | Yes |
| LT-22 | Baked lighting: lightmaps on UV2 | Generate Lightmap UVs on import; Progressive GPU/CPU lightmapper | Per-face colours only (`R/Lightmap.hpp`, "stores per-face colours, not UV lightmap textures"); `Modeling/UVUnwrap.hpp` exists but is not used for lightmaps | Partial | Lightmap UVs at import (reuse `UVUnwrap`), a texture lightmapper using the ray-tracing BVH (`okr/RayTracing`) on GPU or CPU, atlas packing, lightmap textures saved next to the scene, OKR sampling them | L | - |
| LT-23 | Lightmapping settings | Lightmap resolution, padding, max size, compression, directional mode, bounces, samples, denoiser, filtering, AO | Bake has AO samples and radius only (`BakeFaceLighting`) | Missing | With LT-22: texels per metre, padding, max atlas size, bounces, samples, denoise on/off, directional maps | M | - |
| LT-24 | Bake workflow: auto generate, progress bar, cancel, clear baked data, per-scene lighting data asset | Lighting window | Bake Lighting runs a few objects per frame, one undo step, Clear Bake (`R/SceneLightBake.hpp`, `ed/main.cpp:6667`) | Partial | Progress bar with time left, cancel, auto re-bake when static objects move, baked data in its own file | S | Undo of a bake |
| LT-25 | Per-object lightmap scale, receive GI (lightmaps / probes), stitch seams | MeshRenderer Lightmapping section | None | Missing | With LT-22 | S | - |
| LT-26 | Enlighten realtime GI | Deprecated in Unity | Ray-traced GI with DDGI probes every frame (38.13.26), screen-space GI (38.13.38) | Done | - | - | Realtime GI on by default with no bake (OpenGL only verified) |
| LT-27 | Light probes: placement | Light Probe Group with hand-placed points, edit mode, duplicate, select all | One regular grid per scene (`R/LightProbes.hpp`, origin, spacing, nx/ny/nz), baked from Lighting panel (`ed/main.cpp:6632`) | Partial | Several probe volumes (box component with its own spacing), hand-added extra probes, Scene-view probe gizmos with their light shown as small balls | M | GPU keeps probes up to date in realtime (`realtime = true`) |
| LT-28 | Light probe usage per renderer (Off / Blend / Proxy volume) | MeshRenderer Light Probes, Anchor Override | Every renderer reads the grid | Partial | Per-renderer "use probes" and anchor point | S | - |
| LT-29 | Light probe proxy volume (large objects) | LPPV component | None | Missing | Low priority; per-pixel grid lookup in OKR already covers big objects (verify) | S | Likely already better (per-pixel lookup) |
| LT-30 | Reflection probes: baked / realtime / custom | Type, refresh mode (on awake / every frame / via script), time slicing | `C/ReflectionProbe.hpp`: rebaked when moved or `Rebake()`; never every frame | Partial | Refresh mode (once / on change / every frame / by script), time slicing over frames, custom cube picture. OKR | M | Auto rebake when the probe moves |
| LT-31 | Reflection probe options | Box size, offset, blend distance, box projection, importance, intensity, resolution, HDR, shadow distance, clear flags, culling mask, near/far | size, blendDistance, resolution 64-256, intensity, boxProjection (`ReflectionProbe.hpp:20-25`) | Partial | Box offset, importance (priority), culling mask, near/far, 512 / 1024 resolution, more than two blended per surface | S | - |
| LT-32 | Reflection probe editor workflow | Bake button, box handles, preview sphere | Fallback property Inspector only (no custom section, no Bake button found in `ed/`; registered in `BuiltinProperties.cpp:269`) | Partial | Inspector section with Rebake button, box handles in Scene view, a preview ball | S | - |
| LT-33 | Environment lighting: source Skybox / Gradient / Color, intensity | Lighting > Environment | `ambientMode` Flat / Hemisphere / Sky / Environment, `ambient`, sky tint (`Scene.hpp:506-508`); image-based light from the sky (38.13.21). Environment (2026-12-15) takes the diffuse ambient from the sky cube's irradiance in linear units, like Unity's Skybox source, with `ambientSkyTint` as its intensity (editor: "From the sky's light", "Sky light strength"); New Scene uses it at 0.3, which keeps the sun's shadow at about 60% of open ground (at 1 it was 88%, nearly gone). Before, a procedural sky lit shaded sides with gamma-unit ambient that its HDR reflections outweighed, so skin read blue and chrome-like (test `DefaultLook`, pictures checked by eye) | Done | Separate intensity field instead of reusing `ambientSkyTint`; software renderer treats Environment like Sky | - | - |
| LT-34 | Environment reflections: source, resolution, compression, intensity, bounces | Lighting > Environment | Sky cube baked on GPU when the sky changes (38.13.21) | Partial | Intensity multiplier and a custom cube source | S | - |
| LT-35 | Skybox: 6-sided, cubemap, panoramic (HDRI), procedural | Skybox material | Colour gradient or procedural / physical atmosphere (`Scene.hpp:534-548`, 38.13.28); **no picture sky** (no HDRI / cubemap; grep) | Partial | HDRI sky: read .hdr (Radiance RGBE, write our own reader from the format text) and equirectangular/cube pictures, rotation, exposure, tint; feeds environment light. OKR + `Core/ImageDecode` | M | Physical atmosphere + volumetric clouds built in |
| LT-36 | Sun source / sun disc linked to directional light | Lighting > Sun Source | Procedural sky follows the sun; `skySunX/Y` for gradient sky | Done | - | - | - |
| LT-37 | Fog: linear, exponential, exp squared | Lighting > Other > Fog | Linear, Exponential, Height (`Scene.hpp:521-526`), match-sky colour | Done | - | - | Height fog in default |
| LT-38 | Volumetric fog and light shafts | HDRP only | Froxel volumetric fog with sun and lamp shadows (38.13.20) | Done | - | - | In the default path |
| LT-39 | Local fog volumes | HDRP Local Volumetric Fog | Atmosphere Volume blends scene fog colour/distance while camera inside (`C/Volume.hpp:66,144`); no local density volume in the froxels | Partial | Density volumes (box/sphere, density, colour, noise picture) written into the froxel grid. OKR | M | - |
| LT-40 | Day / night | Script it yourself | `C/DayNightCycle.hpp`: clock, sun, sky, ambient | Done | - | - | Yes |
| LT-41 | Lighting presets | Lighting settings assets | Five presets (`R/LightingPresets.hpp`), Look presets | Done | - | - | - |
| LT-42 | Lighting Settings asset shared between scenes | Lighting Settings asset | Settings live inside each scene | Missing | Save / load lighting + sky + fog as a file and link a scene to it | S | - |
| LT-43 | Light Explorer window | Table of every light, probe and emissive with editable columns | None found | Missing | "Lights" table window (name, type, colour, intensity, range, shadows; click to select, edit in place, multi-edit) | M | - |
| LT-44 | Emissive materials as light (baked GI) | Global Illumination: Realtime / Baked | Glow lights from emissive meshes (`glowLightRange`, 38.13.43), emission in ray-traced GI | Done | - | - | Glow lamps light dynamic objects without a bake |
| LT-45 | Light gizmos and handles | Range sphere, spot cone handles, area rectangle | Not checked in `ed/SceneViews.cpp` | Unverified | Confirm draggable range / cone / panel handles | S | - |
| LT-46 | Lens flare per light (SRP Lens Flare Data) | Lens Flare component / asset | Scene-wide lens flare from bright pixels and sun (38.13.29) | Partial | Per-light flare on/off and size | S | No asset needed |
| LT-47 | Halo / light shafts per light | Draw Halo | Volumetric fog gives shafts | Partial | Per-light volumetric strength multiplier | S | - |
| LT-48 | Ray-traced shadows / reflections / AO | HDRP + DXR hardware only | Compute ray tracing on any compute GPU (38.13.25) | Done | - | - | No RTX card needed (OpenGL only verified) |
| LT-49 | Scripting lights | `Light` API, `RenderSettings` API | Generated bindings + `set_light`, `fog_set` built-ins; no Lighting area in `okay_api.json` | Partial | "Lighting" area: set colour / intensity / range / shadows, sky, fog, ambient, time of day; one description, every language | S | - |
| LT-50 | Light probes for moving objects in baked scenes (mixed) | Probes give baked indirect to dynamic objects | Realtime GPU probes (LT-27) | Done | - | - | - |

**Unity pain points we can beat:**
- Baking is slow and blocks iteration; our realtime GI and GPU-refreshed probes already avoid it (keep a bake only for low-end, LT-22).
- Mixed lighting modes (Shadowmask, Subtractive, Distance Shadowmask) confuse everyone; offer one plain choice per light.
- URP area lights are baked only; ours are realtime.
- Light layers need pipeline-asset setup in URP; ours should be one mask on the light.

**Do first:**
1. **LT-12 Light layers.** Files: `C/Light.hpp` (`affects` mask), `C/MeshRenderer.hpp` (`lightLayers`), `okr/SceneRenderer.cpp` + `assets/shaders/okr/cluster.okayshader` and `lit.okayshader` (skip lights by mask), Inspector layer pickers. Save: two new keys. Script: generated bindings + Lighting area. Test: `okay_renderer_gl`: red point light with mask 2 does not tint a cube on layer 1 but tints one on layer 2.
2. **LT-35 HDRI / picture sky.** Files: new RGBE reader in `Core/ImageDecode` (from the Radiance format description), `Scene.hpp` (`skyMode = SkyPicture`, path, rotation, exposure), `okr/Sky` + `envlight.okayshader` (environment from the picture). Editor: Lighting panel Sky section. Test: a 2x1 equirect picture half red half blue gives red reflection on one side of a mirror ball.
3. **LT-11/22/23 Baked lightmaps on UVs with per-light bake mode.** Files: `R/Lightmap.hpp` (texel bake), `Modeling/UVUnwrap.hpp` at import (`ModelImport`), `okr/RayTracing` BVH for rays, lit.okayshader lightmap sample. Save: lightmap pictures in a folder next to the scene. Test: plane with a box on it: the baked texel under the box is darker than one in the open, within tolerance of the software reference.
4. **LT-43 Lights table window.** Files: new `ed/LightsWindow.cpp` using the property registry rows of Light / ReflectionProbe. Test: headless model test lists all lights and an edit marks scene dirty with one undo step.
5. **LT-30/31/32 Reflection probe refresh modes, options and Inspector.** Files: `C/ReflectionProbe.hpp`, `okr/ReflectionProbes`, Inspector section with Rebake and box handles. Test: "every frame" mode shows a moved red sphere in the probe's cube the next frame.

---

## Materials and shaders [MT]  (our feature map areas: 2.2, 26.1-26.4, 38.13.21, 38.13.27, 38.14)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| MT-1 | Material as a shared asset referenced by renderers | Drag a .mat onto many objects; edit once, all update | `.okaymat` is **copied** into the MeshRenderer (`Material::ApplyTo`); no reference kept (`C/MeshRenderer.hpp` has no material path; 26.2 Open) | Missing | `MeshRenderer::material` path; renderer reads the shared material, per-object values only where overridden; file change updates every user; Project panel "Used by" | L | - |
| MT-2 | Material fields stored in the asset | Every shader property | `.okaymat` stores ~20 old fields (`R/Material.hpp:20-44`); not metallic, roughness, maps, clear coat, sheen, transmission, height, cut-out (those exist only on MeshRenderer, lines 133-235) | Partial | `.okaymat` version 2 with every MeshRenderer surface field (they number ~60) | M | - |
| MT-3 | Material Inspector | Full shader GUI with foldouts, texture slots with tiling/offset | Material window edits 8 fields (`ed/ProjectWindows.cpp:282-321`); MeshRenderer Inspector shows the rest | Partial | One material editor drawn from one field table for both the window and the MeshRenderer section (no duplicate UI) | M | - |
| MT-4 | Material preview (sphere / cube / plane / custom mesh, lit) | Preview pane at Inspector bottom; rotate | Preview ball drawn with 2D shapes (26.2 "flat drawn ball") | Partial | Render the material with OKR into a small target (sphere / cube / plane, turnable); same picture in Project thumbnails | M | - |
| MT-5 | Material variants (parent + overrides, lock) | Create Material Variant; overridden fields bold; lock fields | None | Missing | `.okaymat` `base <path>` line; only changed fields saved; Inspector shows which fields differ with a reset arrow | M | - |
| MT-6 | MaterialPropertyBlock (per-object override without new material) | Script API | Every renderer holds its own copy, so per-object values work by default | Partial | After MT-1, per-object overrides on top of the shared material (keep instancing) | S | - |
| MT-7 | Standard / Lit shader: base map + colour | Albedo | `color`, `texture`, `tiling`, `texOffset` | Done | - | - | - |
| MT-8 | Metallic / smoothness workflow and maps | Metallic map with smoothness in alpha; source choice | `metallic`, `roughness`, packed `metallicRoughnessMap` (green rough, blue metal). FBX import (2026-12-15): separate roughness/glossiness and metalness pictures (PBR slots, or a Phong material's ShininessExponent / ReflectionFactor maps as Meshy and similar tools write them) are packed into one `<name>_metalrough.png` next to the cached textures and used (`ModelImport.cpp` `PackRoughMetal`, test `phong_material_keeps_its_roughness_and_reflection_pictures`) | Partial | Choice of channel packing (smoothness in alpha of base or metal map) for Unity-made textures; the same packing for glTF/OBJ separate maps; software renderer ignores the packed map | S | GGX + multi-scatter energy compensation (38.13.21) |
| MT-9 | Specular workflow | Specular colour map | `specular`, `specularMap` (gloss) | Partial | Specular colour (tinted) for the specular workflow | S | - |
| MT-10 | Normal map + strength | Normal Map | `normalMap`, `normalStrength`. Green channel fixed 2026-12-15: green now leans toward the picture's top (OpenGL / glTF / Unity convention) on usual and mirrored UVs; before, it was turned round on every usual face, so bumps lit from the wrong side (test `NormalMapGreen`: lit side 224 vs 30 on both) | Done | - | - | - |
| MT-11 | Height / parallax map | Height Map | `heightMap`, `heightScale`, self-shadowing, edge clipping (POM, 38.13.34) | Done | - | - | Self-shadowing relief |
| MT-12 | Occlusion map | Occlusion | `aoMap`, `aoStrength` | Done | - | - | - |
| MT-13 | Emission colour, map, HDR intensity, GI flag | Emission | `emissive`, `emissiveMap`, `emissiveStrength`, `emissiveNits`, `glowLightRange` | Done | - | - | Emission can be a real lamp |
| MT-14 | Detail maps (detail albedo, normal, mask, second UV) | Secondary maps | None found | Missing | Detail colour + normal with own tiling and a mask, UV0 or UV1. OKR lit | S | - |
| MT-15 | Tiling and offset per texture slot | Per map | One tiling/offset for all maps | Partial | Per-slot tiling/offset (at least base vs detail) | S | - |
| MT-16 | Surface type Opaque / Transparent; blend modes (Alpha, Premultiply, Additive, Multiply) | Surface Options | Opaque, cut-out (`alphaCutoff`), blended when `color.a < 1` (`MeshRenderer.hpp:235-239`); no blend-mode choice | Partial | Explicit "Surface: Solid / Cut-out / See-through", and Blend: normal / premultiplied / add / multiply | S | OIT + tinted shadows for see-through |
| MT-17 | Render face (front / back / both) | Render Face | `doubleSided` | Partial | Back-only option | S | - |
| MT-18 | Alpha clipping + threshold | Alpha Clipping | `alphaCutoff`, also in shadows (38.13.35) | Done | - | - | Stochastic hair ends (38.13.40) |
| MT-19 | Receive shadows, cast shadows per material/renderer | Checkboxes | `castShadows`, `receiveShadows` on MeshRenderer | Done | - | - | - |
| MT-20 | Shadow casting "Shadows only" / two-sided | Renderer option | Not found | Missing | Cast mode: off / on / two-sided / shadow only | S | - |
| MT-21 | Clear coat, sheen, anisotropy, subsurface, transmission, iridescence (HDRP) | HDRP Lit types | Clear coat, sheen, anisotropy, subsurface + blur, transmission, IOR, absorption, hair; iridescent is a separate style | Done | - | - | All in the default renderer (OpenGL only verified) |
| MT-22 | Built-in stylised shaders (toon etc.) | Not built in | Toon, Gradient, Fresnel, Iridescent, Hologram, Posterize, Velvet, Hair (`MeshRenderer.hpp:51`) | Done | - | - | Yes |
| MT-23 | Ported old shading styles in OKR | - | Feature map 38.14 Open: "port the shading modes into lit.okayshader" | Unverified | Check each style on OKR against the software reference and port the missing ones. OKR | M | - |
| MT-24 | Material slots / sub-meshes (multi-material meshes) | One material per sub-mesh | `slotTextures` per slot, **software renderer only**; GPU shows slot colours (`MeshRenderer.hpp:33-36`) | Partial | Full material per slot (not just a texture) in OKR, imported from models' material lists | M | - |
| MT-25 | Custom shader files | .shader (ShaderLab + HLSL) | `.okayshader` surface language, live reload, magenta on error, property controls in Inspector (26.3) | Partial | User vertex stage (wobble, wind), user blend/cull/depth state, custom surfaces in shadow pass (26.3 pkg 7) | M | One small language, errors at line:col in the Console |
| MT-26 | Shader properties types | Float, Range, Color, Vector, Texture2D/3D/Cube, Int, keywords enum | Bool, Float, Vec2-4, Texture, Mat4 (`R/OkayShader.hpp:50`) | Partial | Range (slider min/max), Color tag, enum, cube and 3D textures, property groups and tooltips | S | - |
| MT-27 | Shader keywords and variants | multi_compile, shader_feature, material keywords | Engine-side `defines` with dead-branch removal (38.14.1); no user keyword toggles | Missing | `option NAME` in `.okayshader` → checkbox on the material → compiled variant, cached and precompiled for export | M | - |
| MT-28 | Shader Graph (node editor) | Node graph asset | None (26.1 "Planned - no data model") | Missing | Graph file, node canvas reuse from visual scripting (`shared/VisualScriptAppCanvas.cpp`), compile to `.okayshader` surface; preview per node | L | Graph compiles to readable text you can keep editing |
| MT-29 | Sub-graphs, custom function nodes | Shader Graph | None | Missing | With MT-28 | M | - |
| MT-30 | Triplanar / world-space mapping | Shader Graph node | `triplanar` checkbox | Done | - | - | One checkbox |
| MT-31 | UV scrolling / animated materials | Script or graph | `uvScroll` | Done | - | - | - |
| MT-32 | Matcap | Custom shader | `matcap` field | Done | - | - | - |
| MT-33 | Outline | Custom shader / renderer feature | `outline`, colour, width | Done | - | - | - |
| MT-34 | Decal projector + decal materials | URP Decal Projector | `C/Decal.hpp` + OKR projected decals (base, normal, roughness, fades; up to 256) | Done | - | - | - |
| MT-35 | Texture import: sRGB/linear, normal map type, compression, mipmaps, filter, aniso, wrap, max size | Texture importer | Import Settings: Kind, Largest side, Filter, Anisotropic, Wrap, Mipmaps, GPU compression (2.13) | Partial | sRGB GPU formats (2.13 Open), per-platform overrides | S | - |
| MT-36 | Material search / Select objects using material | Right click > Select dependencies | None | Missing | "Used by" list and "Select all using it" (after MT-1) | S | - |
| MT-37 | Material conversion on model import (extract materials) | Model importer > Materials > Extract | glTF / FBX fields land on MeshRenderer; no material files extracted | Partial | "Make material files" button on a model; after MT-1 the model points at them | S | - |
| MT-38 | Undo / multi-object material editing | Standard | Inspector-level; not checked for MeshRenderer multi-edit | Unverified | Confirm multi-select edits every selected renderer with one undo step | S | - |
| MT-39 | Scripting materials | renderer.material.SetColor etc. | Generated MeshRenderer bindings; no Material area in `okay_api.json` | Partial | "Materials" area: get/set any field, load a material file, set shader option (MT-27) | S | - |
| MT-40 | Shader hot reload | Yes | Yes, 250 ms watch, last good kept (38.14.4, 38.14.7) | Done | - | - | Broken edit keeps the last good program |

**Unity pain points we can beat:**
- Editing `renderer.material` silently makes a copy and leaks; design MT-1/MT-6 so per-object overrides are explicit and cheap.
- Shader variants explode build time; precompile only used options (MT-27) and show the count.
- ShaderLab + HLSL is two languages and a pipeline-specific include set; ours is one short language.
- Shader Graph cannot be read as text; ours should compile to a readable `.okayshader`.

**Do first:**
1. **MT-1/MT-2/MT-6 Shared material files.** Files: `R/Material.hpp` (v2 with every MeshRenderer surface field), `C/MeshRenderer.hpp` (`material` path + override set), `engine/src/Scene/SceneSerializer*` (save path + overrides), `ed/` Inspector and Project panel. Script: Materials area. Test: two objects use `a.okaymat`; changing its colour on disk updates both after reload; an object's override survives.
2. **MT-3/MT-4 One material editor with a real preview.** Files: `ed/ProjectWindows.cpp` (`DrawMaterialEditor`), MeshRenderer section in `ed/main.cpp` (share one field table), OKR draw into a small target. Test: preview picture of a red material has red centre pixels; field table lists every v2 field once.
3. **MT-16/MT-20 Clear surface and blend choices.** Files: `C/MeshRenderer.hpp` (`surface`, `blend`, `shadowMode`), `okr/SceneRenderer` pipelines. Test: additive quad over black gives its colour; over white stays white.
4. **MT-27 Shader options (keywords).** Files: `R/OkayShader.hpp` parser (`option`), `okr/ShaderCache` (variant key), Inspector checkbox, export precompile of used options. Test: `okr_shaders` compiles both variants; material with option on draws the option's colour.
5. **MT-28 Shader graph, first cut.** Files: new graph file format, node canvas reuse, compiler to surface text. Test: a graph "texture × colour → base" compiles to text identical to a hand-written surface and renders the same pixels.

---

## Post-processing [PP]  (our feature map areas: 2.5, 38.13.8, 38.13.19, 38.13.24, 38.13.29, 38.13.30)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| PP-1 | Volume framework: global + local volumes, blend distance, priority, weight | Volume component with profile; box/sphere collider; overrides per effect | Post is one scene-wide `PostSettings` (`Scene.hpp:552-590`); Atmosphere Volume fades only fog + vignette (`C/Volume.hpp:66,144`) | Partial | "Look" volumes: Volume kind Look holding any post field with a per-field override tick; priority, weight, blend distance; several blended by depth (reuse `VolumeGeometry::Depth`); per-camera layer mask (RN-17) | L | Shapes and handles already exist (`ed/VolumeTools.cpp`) |
| PP-2 | Volume profiles (shared assets) | Profile asset reused by volumes | Look presets built in (`ApplyLookPreset`: Default, Cinematic, Vivid, Noir...) | Partial | Look files (`.okaylook`) saved, loaded, shared by volumes and scenes | S | 8 named presets ready |
| PP-3 | Override tick per parameter | Each field has an "override" checkbox | None | Missing | With PP-1 | S | - |
| PP-4 | Scripting volumes / weights at runtime | volume.weight, profile.TryGet | `post_set` built-in (`OkayScriptVM_World.cpp:383`); no Post area in the one API | Partial | "Look" script area: set any post field, fade weight of a Look volume over time | S | - |
| PP-5 | Tonemapping (None, Neutral, ACES) | Tonemapping override | None, ACES, Filmic (`Scene.hpp:554`) | Partial | Neutral curve; custom curve (toe, shoulder) | S | - |
| PP-6 | Exposure (fixed / automatic / curve, histogram %, adaptation speed up/down, metering mask) | HDRP Exposure | Fixed exposure; auto from histogram with compensation and adaptation speed (dark at half) (`Scene.hpp:573-575`) | Partial | Min/max EV limits, histogram percent range, centre-weighted / spot metering, separate up/down speeds | S | - |
| PP-7 | Bloom (threshold, intensity, scatter, tint, clamp, high quality filtering, dirt texture) | Bloom override | Threshold, intensity, radius, softness; physically based bloom with firefly weighting (38.13.29) | Partial | Tint colour, clamp, lens dirt picture with strength | S | - |
| PP-8 | White balance (temperature, tint) | Override | `temperature`, `tint` | Done | - | - | - |
| PP-9 | Color adjustments (post exposure, contrast, colour filter, hue shift, saturation) | Override | Contrast, saturation, exposure; no colour filter or hue shift (grep) | Partial | Colour filter (multiply colour), hue shift | S | - |
| PP-10 | Lift / gamma / gain | Override with trackballs | `lift`, `gamma`, `gain` Vec3 | Partial | Colour wheels UI (trackballs) in the editor | S | - |
| PP-11 | Shadows / midtones / highlights | Override with ranges | None (grep) | Missing | Three colour wheels + range limits. OKR post.okayshader | S | - |
| PP-12 | Split toning | Override | None | Missing | Shadow tint, highlight tint, balance | S | - |
| PP-13 | Channel mixer | Override | None | Missing | 3x3 matrix with per-output sliders | S | - |
| PP-14 | Color curves (master, R, G, B, hue vs hue, hue vs sat, sat vs sat, lum vs sat) | Override with curve editor | None | Missing | Curves baked into a small table picture; reuse the particle curve editor (`ParticleCurveEditor`) | M | - |
| PP-15 | Color lookup (LUT) + contribution | Override | `gradingLut` (.cube or strip picture), `lutStrength` | Done | - | - | Reads .cube directly |
| PP-16 | Vignette (colour, centre, intensity, smoothness, rounded) | Override | Intensity, smoothness, hit-pulse from camera (`vignetteSmooth`, `HitPulse`) | Partial | Colour, centre, rounded | S | Hit-pulse built in |
| PP-17 | Depth of field: Gaussian (start/end) and Bokeh (focus distance, focal length, aperture, blade count, curvature, rotation) | Override | Focus range blur, lens-based bokeh from f-stop, focal length, sensor (38.13.29) | Partial | Blade count, curvature, rotation; near / far blur separately; focus on a target object | S | Physical camera shares its lens with DoF |
| PP-18 | Motion blur (camera / object, intensity, quality, clamp) | Override | Per-object motion blur, shutter angle (`motionBlur`, `motionBlurShutter`) | Partial | Camera-only mode, max blur length | S | - |
| PP-19 | Film grain (type, intensity, response) | Override | `filmGrain`, `grainSize` | Partial | Grain types (thin, medium, large), response to brightness | S | - |
| PP-20 | Chromatic aberration | Override | None (grep) | Missing | Intensity + spectral picture. OKR | S | - |
| PP-21 | Lens distortion | Override | None | Missing | Barrel / pincushion intensity, x/y multipliers, centre, scale | S | - |
| PP-22 | Panini projection | Override | None | Missing | Distance, crop to fit (wide FOV) | S | - |
| PP-23 | Lens flare (screen space) | URP Screen Space Lens Flare | Ghosts, halo, sun star (`lensFlare`, `lensFlareStrength`) | Done | - | - | On by default |
| PP-24 | Ambient occlusion (SSAO / GTAO / RTAO) | Renderer feature / HDRP | SSAO, GTAO, ray-traced AO (38.13.24-25); radius, intensity, power | Done | - | - | - |
| PP-25 | Screen-space reflections | HDRP SSR | SSR with roughness blur (38.13.19) | Done | - | - | In default path |
| PP-26 | Anti-aliasing: FXAA / SMAA / TAA (sharpness, quality, history) | Camera AA | Edge smoothing, MSAA, TAA with sharpen (`RendererSwitch::AntiAliasing`) | Partial | SMAA; TAA sharpness and history strength exposed | S | - |
| PP-27 | Upscaling (FSR / DLSS / STP) | Pipeline asset | Our own TAA upscale + adaptive sharpening (38.13.30) | Done | - | - | Our own code, any GPU |
| PP-28 | Custom post-process effects | Custom Pass / Renderer Feature in C# | None for users | Missing | User post step: a `.okayshader` program with colour + depth input, order position, Look-volume parameters (shares RN-43). OKR | M | - |
| PP-29 | Post on the Scene view | Scene view toggle "Post Processing" | Not found as a Scene-view toggle | Unverified | Scene-view "Effects" toggle (on/off/same as game camera) | S | - |
| PP-30 | Per-effect runtime cost display | Profiler | Per-pass timing (38.13.13) | Partial | Show cost next to each effect in the Lighting panel | S | Nobody else shows cost beside the switch |
| PP-31 | Volume gizmos and editing | Collider handles | Volume handles exist (`ed/VolumeTools.cpp`) | Done | - | - | - |
| PP-32 | Post on old renderers | - | D3D11 SSAO/DoF never run; D3D12 none (2.5 Open) | Unverified | Do not fix: delete with the old renderers | - | - |

**Unity pain points we can beat:**
- Volume profiles + override ticks + layer masks + "is global" confuse beginners; a Look volume that starts from a preset and shows only changed fields is simpler.
- Unity's three pipelines have different effect lists; ours is one list.
- No cost per effect in Unity; show milliseconds beside each switch (PP-30).

**Do first:**
1. **PP-1/PP-3 Look volumes.** Files: `C/Volume.hpp/.cpp` (new kind Look, `PostSettings` + override bitmask), blend into `Scene::RenderSettings` each frame like Atmosphere does, `ed/VolumeTools.cpp` Inspector. Save: Volume record + post fields. Script: weight. Test: camera moving into a Look volume with saturation 0 reaches saturation 0 at full depth and 0.5 halfway.
2. **PP-2 Look files.** Files: `R/Atmosphere.hpp` (save/load presets as text), Project panel. Test: save, load, values equal.
3. **PP-11/12/13/9 Missing grading tools** (shadows-midtones-highlights, split toning, channel mixer, colour filter, hue shift) in `post.okayshader` and `PostSettings`. Test: per-tool known input colour → expected output on a flat-colour frame.
4. **PP-20/21/22 Lens effects** (chromatic aberration, lens distortion, panini). Test: a centre pixel is unchanged; an edge pixel shifts by the expected amount.
5. **PP-28 User post steps** (shared with RN-43). Test: user program inverting colours turns a white frame black.

---

## Particles and VFX [PX]  (our feature map areas: 2.7, 38.13.33, 38.13.35, 38.13.42-43)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| PX-1 | Main: duration, looping, prewarm, start delay | Main module | `duration`, `loop` (`C/ParticleSystem.hpp:175-176`); no prewarm, no start delay | Partial | Prewarm (simulate one cycle on start), start delay (constant or random) | S | - |
| PX-2 | Start lifetime / speed / size / rotation / colour with "random between two constants / curves / gradient" | Min-max values | Constant +/- random for lifetime, size, rotation; velocity vector + random; one start colour (`:189-208`) | Partial | One shared "value" type: constant, random range, curve, random between two curves; used by every start value and every module | M | - |
| PX-3 | 3D start size and 3D start rotation | Per axis | Uniform size, one billboard spin | Missing | Size per axis, 3D rotation for mesh particles | S | - |
| PX-4 | Flip rotation, gravity source (3D / 2D), simulation speed, delta time (scaled / unscaled) | Main module | Gravity vector + modifier; no simulation speed or unscaled time | Partial | Simulation speed, unscaled time (for pause menus) | S | - |
| PX-5 | Simulation space: local / world / custom | Main module | World, Local (`:276`) | Partial | Custom (relative to another object) | S | - |
| PX-6 | Scaling mode (hierarchy / local / shape) | Main module | Not found | Missing | Scale mode so a scaled parent scales effects | S | - |
| PX-7 | Play on awake, stop action (none / disable / destroy / callback), culling mode, ring buffer | Main module | `playing`; pool re-use; no stop action | Partial | Stop action (nothing / turn off / remove / send a message), off-screen behaviour (keep simulating / pause / pause and catch up), ring buffer | S | - |
| PX-8 | Max particles, auto random seed / seed | Main | `maxParticles` (<=100000), `seed` (`:313`) | Done | - | - | Deterministic by seed |
| PX-9 | Emission: rate over time, rate over distance | Emission | `emissionRate`; no rate over distance | Partial | Rate over distance (trail of dust behind a car) | S | - |
| PX-10 | Bursts: list of (time, count, cycles, interval, probability) | Emission bursts list | One burst (`burstCount`, `burstTime`) | Partial | Burst list with cycles, interval, probability, count range | S | - |
| PX-11 | Shape: sphere, hemisphere, cone, donut, box, circle, edge, rectangle, mesh, mesh renderer, skinned mesh, sprite, terrain | Shape module | Point, Circle, Sphere, Box, Cone, Edge (`:153`) | Partial | Hemisphere, donut, rectangle, mesh surface / vertices / edges (incl. skinned), emit from shell / volume / edge, arc mode, randomise direction, spherise, shape transform offset / rotation / scale, Scene-view shape gizmo | M | - |
| PX-12 | Velocity over lifetime (linear, orbital, offset, radial, speed modifier) | Module | Speed-over-life curve, orbit, vortex (`:261-293`) | Partial | Linear velocity over life (vector curves), radial | S | - |
| PX-13 | Limit velocity over lifetime (drag, multiply by size / velocity) | Module | `damping` | Partial | Speed limit curve, drag scaled by size | S | - |
| PX-14 | Inherit velocity (initial / current) | Module | `inheritVelocity` | Partial | Current mode (follow the emitter) | S | - |
| PX-15 | Lifetime by emitter speed | Module | None | Missing | Lifetime multiplier from emitter speed | S | - |
| PX-16 | Force over lifetime (vector curves, local / world) | Module | Constant gravity + wind | Partial | Force vector curves | S | - |
| PX-17 | Color over lifetime (gradient) | Module | 8-stop gradient + editor (`ParticleGradientEditor`) | Done | - | - | - |
| PX-18 | Color by speed, size by speed, rotation by speed | Modules | None | Missing | Three "by speed" modules with speed range | S | - |
| PX-19 | Size over lifetime (curve, separate axes) | Module | Curve, uniform (`sizeCurve`) | Partial | Separate axes | S | - |
| PX-20 | Rotation over lifetime | Module | Constant rotation speed + random | Partial | Curve | S | - |
| PX-21 | External forces (wind zones, force fields with shapes, influence filter) | Module + Particle System Force Field | Wind field read by particles (`windInfluence`), vortex/orbit | Partial | Force field component (sphere / cylinder / box, direction, gravity, rotation, drag, vector field picture) shared with physics Force volume | M | Wind field is global and shared with plants and cloth |
| PX-22 | Noise (strength, frequency, scroll, octaves, quality, remap, position/rotation/size amount) | Module | `noiseStrength`, `noiseFrequency`, `noiseScroll` (value noise) | Partial | Octaves, separate axes, affects size / rotation | S | - |
| PX-23 | Collision: planes | Module (Planes mode) | One ground plane (`collisionY`), bounce, friction, life loss | Partial | Several planes from objects | S | - |
| PX-24 | Collision: world (3D colliders), collides with layers, quality, radius scale, send collision messages | Module | Terrain (`collideTerrain`) and "what the camera sees" depth (`collideSeen`, OKR only); **no collider collision** (2.7 Open) | Partial | Collision against physics colliders through the physics broad phase (`okay_physcore` queries), layer mask, particle radius, collision events to scripts | M | Screen-depth collision is on by default (cheap) |
| PX-25 | Triggers (inside / outside / enter / exit callbacks with colliders) | Module | None | Missing | Trigger volumes list, events to scripts and visual script | M | - |
| PX-26 | Sub emitters (birth, collision, death, trigger, manual) with inherit options | Module | None (grep "subemit") | Missing | Sub-effect list: child Particle System per event, inherit colour/size/rotation/lifetime, emit probability; save, Inspector, script `emit_sub` | M | - |
| PX-27 | Texture sheet animation (grid, sprites list, frame over time, start frame, cycles, row mode, fps mode) | Module | Grid, cycles, blend (`sheetColumns/Rows/Cycles/Blend`; 38.13.42) | Partial | Random row, start frame, frame-over-time curve, sprite list mode | S | Frame blending |
| PX-28 | Lights module (attach lights to a share of particles) | Module | Particles are lit, but do not emit light | Missing | "Lamps" share: every Nth particle adds a point light (colour from particle) into the cluster list. OKR clustered lights already scale to 1,024 | S | - |
| PX-29 | Trails module (per-particle trails, ribbons connecting particles) | Module | None per particle; one TrailRenderer per object | Missing | Per-particle trail ribbons (lifetime, min distance, width curve, colour over trail) and ribbon mode. OKR particles pass + `BuildRibbon` | M | - |
| PX-30 | Custom data / custom vertex streams | Modules | None | Missing | Two custom vectors per particle sent to a custom particle shader | S | - |
| PX-31 | Renderer: billboard, stretched (camera scale, speed scale, length scale), horizontal, vertical, mesh | Renderer module | Billboard, Stretch (`:214`) | Partial | Horizontal, vertical, mesh particles (instanced meshes, lit), render alignment (view / world / local / velocity), pivot | M | - |
| PX-32 | Renderer: material, sort mode (by distance, oldest / youngest first), sorting fudge, min/max particle size, shadows, receive shadows, motion vectors | Renderer module | Texture, lighting, receive / cast shadows, softness (`:202-230`); sorted by depth | Partial | Sort mode choice, sort priority (RN-35), min/max screen size, use a material file (MT-1) | S | Lit, shadowed, soft, shadow-casting by default |
| PX-33 | Blend mode: alpha / additive / premultiplied / multiply | Particle shader blend | Additive pipeline exists in `engine/src/Render/RHI/ParticlePass.cpp:287` but **no field chooses it**: `AddBatch` has no caller, scene batches are always Alpha (`:395`) | Unverified | `blend` field on ParticleSystem (Alpha / Add / Premultiplied / Multiply) passed to the batch; presets Fire/Sparks/Magic use Add | S | - |
| PX-34 | Several particle systems on one object / effect hierarchy playing together | Child systems play with parent | Two on one object save and simulate but only the first is drawn (2.7 Open) | Partial | Draw every system on an object; Play / Stop / Restart act on the whole child tree | S | - |
| PX-35 | Scene-view preview controls (Play, Pause, Restart, Stop, Playback speed, Playback time, Show Bounds, Simulate Layers) | Particle Effect overlay | Restart button (`ed/main.cpp:11876`) | Partial | Overlay with play / pause / step / speed / time scrub while selected, simulating in edit mode | S | - |
| PX-36 | Curve editor for min-max curves | Particle System Curves pane | Per-field curve editor (`ParticleCurveEditor`) with up to `kMaxKeys` keys | Partial | One shared curve pane with all module curves overlaid, presets, random-between-two-curves band | M | - |
| PX-37 | Presets | Preset system | Fire, Smoke, Sparks, Explosion, Rain, Snow, Magic, Dust (`:342`) | Done | - | - | Built in |
| PX-38 | GPU simulation (VFX Graph: millions of particles, compute) | VFX Graph | CPU simulation; GPU only draws (2.7 Open) | Missing | GPU particle path in OKR compute (spawn, update, sort, indirect draw) for the simple modules; same component, a "Run on: CPU / graphics card" switch | L | Same component for both paths (Unity needs a separate graph tool) |
| PX-39 | Particle events to scripts (OnParticleCollision, OnParticleTrigger, system stopped callback) | MonoBehaviour messages | None found | Missing | Events in the one API: `particles.on_hit`, `on_finished` | S | - |
| PX-40 | Scripting particles (Emit with params, GetParticles / SetParticles, module access) | ParticleSystem API | `emit`, `set_playing`, `alive` (3 calls) | Partial | Emit at position with overrides, read/write particle list, set any field, clear | S | - |
| PX-41 | Line renderer: positions, width curve, colour gradient, corner / cap vertices, alignment (view / transform Z), texture mode (stretch / tile / distribute / repeat per segment), loop, world space, shadows, generate lighting data | LineRenderer | Positions, world/local, loop, width curve, gradient, corner / cap vertices, stretch / tile, texture, spline source (`C/LineRenderer.hpp:66-80`) | Partial | Distribute-per-segment and repeat-per-segment texture modes, lit / shadowed lines (2.7 Open: unlit, no shadows), simplify tool | S | Draw a Spline directly |
| PX-42 | Line renderer editing in Scene view | Edit points mode, create points by clicking, simplify | Spline tools edit spline-driven lines (2.11) | Partial | Point handles for plain lines (add / move / delete) | S | - |
| PX-43 | Trail renderer: time, min vertex distance, width curve, colour gradient, autodestruct, emitting, corner / cap, alignment, texture mode, shadows | TrailRenderer | time, minVertexDistance, width, colour, emitting, tileLength, texture, teleportDistance (`LineRenderer.hpp:97-110`) | Partial | Width curve and colour gradient on trails (lines have them), autodestruct, lit | S | Teleport break built in |
| PX-44 | More than one Line / Trail per object | Allowed | One Line and one Trail per object (2.7 Open) | Partial | Allow several | S | - |
| PX-45 | Weather effects | Asset store | Rain, Snow, Storm built on particles following the camera (2.4.4) | Done | - | - | Built in |

**Unity pain points we can beat:**
- The Shuriken Inspector is 20+ collapsed modules; group by what the artist wants ("how many", "where from", "how they move", "how they look") with presets on top.
- VFX Graph and Shuriken are two separate tools; one component with a CPU / GPU switch is simpler (PX-38).
- Particles in URP are unlit by default and soft particles need setup; ours are lit, shadowed and soft by default.

**Do first:**
1. **PX-33 Blend mode field.** Files: `C/ParticleSystem.hpp` (`blend`), `engine/src/Render/RHI/ParticlePass.cpp` (`AddScene` uses it instead of always Alpha), `okr/FramePasses.cpp`, Inspector Appearance, serializer, presets. Test: additive particle over black frame = its colour; two overlapping add up.
2. **PX-26 Sub emitters.** Files: `C/ParticleSystem.hpp/.cpp` (event list: birth / hit / death + child object name), Inspector section, serializer record, script. Test: a burst of 10 with death sub-emitter of 3 each yields 30 child particles after the lifetime.
3. **PX-2/PX-10 One min-max value type and a burst list.** Files: `C/ParticleSystem.hpp` (replace +/- pairs with a value struct; keep old keys readable), curve editor. Test: random-between-curves stays inside both curves for 10,000 samples.
4. **PX-24/PX-25/PX-39 Collider collision, triggers and events.** Files: `C/ParticleSystem.cpp` (physics query per particle batch), the one API events. Test: particles fired at a box collider bounce back; `on_hit` fires once per hit.
5. **PX-11/PX-31 Mesh shapes and mesh particles.** Files: `C/ParticleSystem.hpp` (Shape::Mesh, Hemisphere, Donut, Rectangle; RenderMode::Mesh), OKR instanced mesh draw in `okr/FramePasses`. Test: emission points lie on the mesh surface (distance < 1e-4); mesh particles draw as instanced meshes.

---

## Terrain and vegetation [TR]  (our feature map areas: 2.6, 29.1-29.4, 38.13.36, 2.4.8-2.4.9)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| TR-1 | Create terrain, size (width, length, height), heightmap resolution | GameObject > 3D > Terrain; Terrain Settings | Size (square), resolution (cells per side) (`C/Terrain.hpp:29-30`) | Partial | Separate width and length, a max height field, power-of-two+1 resolutions with resample on change | S | - |
| TR-2 | Raise / lower brush | Paint Terrain tool | Raise / Lower with radius, strength, hardness (`ed/main.cpp:12212`) | Done | - | - | - |
| TR-3 | Set height brush (with flatten tile) | Tool | Set Height, Flatten, target height | Done | - | - | - |
| TR-4 | Smooth brush (blur direction) | Tool | Smooth | Done | - | - | - |
| TR-5 | Stamp brush | Stamp a brush shape at a height | None | Missing | Stamp: press once to place the brush picture's height (max / add) | S | - |
| TR-6 | Brush shapes (alpha pictures), brush library, size, opacity, rotation, spacing, scatter | Brush list + custom brushes | Round falloff by hardness only (`Terrain::BrushWeight`) | Missing | Brush pictures (PNG greyscale) from a project folder, rotation, spacing, scatter; used by sculpt, layer paint and foliage brushes | M | - |
| TR-7 | Terrain Tools package: erosion (hydraulic, thermal, wind), terrace, slope flatten, bridge, clone, noise, twist, contrast, sharpen peaks | Package brushes | Hydraulic + thermal erosion brush and whole-map, noise, terrace, invert, normalize, generators (mountains, hills, plains, plateau, islands, ridged, canyons) | Partial | Bridge (ramp between two points), clone, twist, contrast, sharpen peaks, slope-flatten, wind erosion | M | Built in, not a separate package; procedural generators |
| TR-8 | Heightmap import / export (RAW 8/16-bit, byte order, flip) | Import Raw | PNG greyscale import / export with low/high (`ImportHeightmap`) | Partial | 16-bit RAW / 16-bit PNG in and out (precision: 8-bit PNG gives 256 steps) | S | - |
| TR-9 | Paint texture layers: Terrain Layer assets (diffuse, normal, mask map, tiling, offset, metallic, smoothness, specular) | Terrain Layer asset | 4 layers (`kMaxLayers = 4`), picture, tint, tiling, normal (round 14), height blend (`Terrain.hpp:15-19,69,76`) | Partial | More than 4 layers (two weight pictures = 8), per-layer offset, metallic, roughness, mask map (AO, height, smoothness), layer files shared between terrains | M | Height blending and triplanar cliffs on by default |
| TR-10 | Layer painting brush, opacity, target strength | Paint Texture tool | Layer brush with radius / amount, shift erases (`ed/LevelTools.cpp:234`) | Done | - | - | - |
| TR-11 | Per-pixel layer blending (not baked) | Shader | Per-pixel in OKR (38.13.36); old renderers use one baked picture <= 2048 (29.1 Open) | Partial | Done in OKR; delete the bake when old renderers go. OKR | S | - |
| TR-12 | Auto texturing by height / slope | Terrain Tools / custom | `autoColor` by water / sand / grass / rock / snow and slope (`Terrain.hpp:37-59`) | Done | - | - | Built in |
| TR-13 | Terrain holes (paint holes for caves) | Paint Holes tool | None (29.1 Open: "there are no holes") | Missing | Hole mask per cell: mesh skips triangles, collider skips cells, OKR cut-out, a Holes brush | M | Voxel terrain (`C/VoxelTerrain.hpp`) already gives real caves |
| TR-14 | Neighbour terrains, auto-connect, create neighbour tool, seam stitching | Create Neighbor Terrains tool; grouping ID | None (29.1 pkg 2) | Missing | Terrain tiles with grid coordinates, "Add tile" arrows in Scene view, edge heights kept equal when sculpting across, brushes that span tiles, with `WorldStreamer` cells | L | - |
| TR-15 | Terrain LOD (pixel error, base map distance) | Terrain Settings | Full grid mesh rebuilt (`Terrain::BuildMesh`); no terrain LOD found; general LOD Group not applied to terrain | Missing | Chunked terrain with distance LOD (quadtree, stitched skirts), pixel-error setting; GPU tessellation not needed. OKR | L | - |
| TR-16 | Draw instanced terrain, basemap shader | Terrain Settings | Not applicable yet | Missing | With TR-15 | - | - |
| TR-17 | Terrain collider | Terrain Collider component | `HeightfieldCollider3D::SetFromTerrain` (`Physics/ColliderShapes3D.hpp:122-141`), up to 2049 samples | Done | - | - | - |
| TR-18 | Terrain material override | Material on Terrain | `texture`, `normalMap`, triplanar, layers | Partial | Use a material file (MT-1) | S | - |
| TR-19 | Trees: paint trees (prefab list, density, height / width / colour variation, rotation, lock width-height) | Paint Trees tool | Foliage layer: one plant kind per layer, brush with density, spacing, scale range, slope / height limits, align to surface, random yaw (`C/Foliage.hpp:36-58`) | Partial | Several prototypes per layer with weights (29.2 pkg 4), colour variation, width vs height variation | S | Works on any surface, not just terrain |
| TR-20 | Mass place trees | Button | Scatter props button (count up to 5000, scale, slope, height band) (`ed/LevelTools.cpp:561`) | Done | - | - | - |
| TR-21 | Tree LOD / billboards (SpeedTree style) | Tree prefab LOD Group, billboard distance | Foliage merged per 16 m chunk, out-of-view chunks skipped; no distance fade, no billboard | Missing | Distance LOD per chunk (lower LOD mesh, then camera-facing card), fade distance. OKR | M | - |
| TR-22 | Tree colliders | Tree prefab collider | None (29.2 pkg 3) | Missing | Trunk capsule per copy, created on demand near bodies | S | - |
| TR-23 | Hardware instancing of trees | Terrain Settings "Draw instanced" | Merged geometry per chunk (29.2 Open); OKR instances meshes automatically but foliage is pre-merged | Partial | Draw foliage copies as OKR instances (no merge) with GPU culling (38.13.17 base) | M | - |
| TR-24 | Details: grass textures and detail meshes (density, min/max width & height, noise spread, healthy / dry colour, billboard) | Paint Details tool | No grass / detail layer (29.2 Status: "no grass or detail layer") | Missing | Detail layer: per-cell density picture painted with a brush, grass cards or small meshes generated per chunk near the camera, colour noise (healthy / dry), wind sway in the vertex stage, detail distance and density in quality settings | L | - |
| TR-25 | Detail distance, density, tree distance, billboard start, fade length | Terrain Settings | Foliage budget in triangles (`maxTriangles`) | Missing | Distance and density settings per terrain + per quality level | S | - |
| TR-26 | Wind zones (directional / spherical, main, turbulence, pulse magnitude / frequency) | Wind Zone component | Wind Zone (everywhere, directional, outward; box, sphere, cylinder), gusts, swirl, strength curve, priority (`C/WindZone.hpp`, `Environment/WindField`) | Done | - | - | Shared by particles, cloth, bodies and plants; gusts travel |
| TR-27 | Wind on trees and grass | Tree shaders | `windSway` on Foliage, CPU sway (2.4 Open: not in a vertex shader) | Partial | Sway in the vertex stage of lit for foliage instances (needs MT-25 vertex stage or an engine variant). OKR | M | - |
| TR-28 | Terrain lighting: cast shadows, reflection probes, lightmap | Terrain Settings | Uses the normal mesh path; shadows as any mesh | Partial | Per-terrain shadow cast option and probe use | S | - |
| TR-29 | Terrain undo per stroke | Undo per stroke | Whole-scene snapshot per stroke (29.1 pkg 1) | Partial | Per-stroke height diff undo (memory-cheap) | M | - |
| TR-30 | Scene-view brush preview (projected brush on surface) | Blue projected brush | Ring on surface for layer and foliage brushes; sculpt height gizmo missing (29.1 pkg 3) | Partial | Projected brush picture preview for all brushes, with height preview for Set Height | S | - |
| TR-31 | Terrain Toolbox: create from heightmaps, split, export, apply settings to many | Terrain Tools package | Generators and import only | Missing | Split one terrain into tiles (with TR-14), export splat / heights, batch apply settings | M | - |
| TR-32 | Runtime terrain editing (deform in play) | Terrain API SetHeights | Terrain Digger in Play (dig, raise, smooth, flatten), voxel digging (`C/TerrainDigger.hpp`, `VoxelDigger.hpp`) | Done | - | - | Built-in digging components |
| TR-33 | Terrain scripting (SetHeights, GetHeights, SampleHeight, alphamaps, tree instances) | TerrainData API | `World.make_terrain`, `ground_height`, `ground_slope` in the one API; C++ `RaiseAt`, `PaintLayerAt`, `Foliage::Paint` | Partial | Terrain area: get/set height region, paint layer, add/remove plant copies, holes | S | - |
| TR-34 | Procedural placement rules (biome / spawn rules) | Asset store tools | Scatter with slope and height bands; `World.scatter` (2.14) | Partial | Rule list per layer: slope, height, distance from roads (2.14 knows roads), noise mask, avoid other layer; re-run deterministically by seed (29.3 pkg 2) | M | Claude world-building commands already use it |
| TR-35 | Water | HDRP water system | FFT ocean, refraction, caustics, foam, buoyancy (2.6, 38.13.32) | Done | - | - | In the default renderer |
| TR-36 | Voxel terrain (caves, overhangs) | Not built in | `C/VoxelTerrain.hpp` marching cubes, dig/add | Done | - | - | Yes |
| TR-37 | Terrain noise uses one noise library | - | Terrain has its own noise next to `Math/Noise` (29.3 Open: possible duplicate) | Partial | Use `NoiseField` (rule 19c) | S | - |

**Unity pain points we can beat:**
- Terrain Tools is a separate package and the built-in brushes are thin; ours are built in (erosion, generators).
- Grass in built-in Unity terrain is slow and ugly; build TR-24 GPU-instanced from the start.
- Neighbouring terrains often show seams; stitch heights in the brush itself (TR-14).
- Holes need a special shader path; with OKR cut-out support they come almost free (TR-13).

**Do first:**
1. **TR-24/TR-25 Grass and detail layer.** Files: new data on `C/Foliage.hpp` or a `Details` part of Terrain (density picture), generation per chunk near the camera, OKR instanced draw with wind in the vertex stage, brush in `ed/LevelTools.cpp`, quality distance/density. Save: density picture text-encoded like `EncodeSplat`. Test: painted density 1 in a 10x10 m square gives expected count within 5 %; none outside; count drops beyond the detail distance.
2. **TR-15 Terrain LOD.** Files: `C/Terrain.cpp` (chunks with levels and skirts), `okr/SceneRenderer` visibility per chunk. Test: a 2048 terrain draws under N triangles from a camera at the edge; no cracks (edge heights equal between neighbouring chunks at different levels).
3. **TR-13 Holes.** Files: `C/Terrain.hpp` (hole bits, encode/decode), `BuildMesh`, `HeightfieldCollider3D` (skip cells), brush. Test: ray through a hole cell hits nothing; mesh triangle count drops by 2 per hole cell.
4. **TR-14 Terrain tiles with neighbours.** Files: `C/Terrain.hpp` (grid coordinates, neighbour links), sculpt brush spanning tiles, `C/WorldStreamer`. Test: after a stroke across a seam, both edge rows hold equal heights.
5. **TR-6/TR-5 Brush pictures and stamp.** Files: `Terrain::BrushWeight` takes an optional picture, Inspector brush picker shared by sculpt / layer / foliage brushes. Test: a square brush picture raises a square footprint (corner cell raised, cell outside not).

---

## Group summary

| Area | Rows | Done | Partial | Missing | Unverified |
|---|---|---|---|---|---|
| Rendering [RN] | 54 | 19 | 19 | 13 | 3 |
| Lighting [LT] | 50 | 21 | 18 | 10 | 1 |
| Materials and shaders [MT] | 40 | 15 | 15 | 8 | 2 |
| Post-processing [PP] | 32 | 7 | 14 | 9 | 2 |
| Particles and VFX [PX] | 45 | 4 | 29 | 11 | 1 |
| Terrain and vegetation [TR] | 37 | 11 | 15 | 11 | 0 |
| **Total** | **258** | **77** | **110** | **62** | **9** |

What belongs to OkayRenderer (bgfx): every row marked "OKR", plus all of RN-13..19, RN-33, RN-34..36, RN-43..48, LT-9, LT-12,
LT-17..19, LT-22 (sampling), LT-30, LT-35, LT-39, MT-14..17, MT-24..27, PP-5..22, PP-26, PP-28, PX-28, PX-29, PX-31..33, PX-38,
TR-11, TR-13 (draw), TR-15, TR-21, TR-23, TR-24, TR-27. Nothing should be added to the old GL / D3D11 / D3D12 renderers, which
are deleted at the finish line.

# Group: Assets, build, networking, data, testing

_Unity-parity gap analysis: assets, build, networking, localization and saves, testing (research pass, 2026-12-14)_

Written 2026-12-14 on branch `claude/tender-tesla-e2zje2` (has the Unity project importer, `cfdbbd12`). Research only.
Unity side: from memory of the public Unity Manual and Scripting Reference (no live web fetch was made in this run).
OkayEngine side: read from the code (paths below); a feature-map claim was checked in the code before it was used.
Status words: **Done** (same depth or better, tested, wired into editor, runtime, saves and scripts), **Partial**
(exists, named options or steps missing), **Missing**, **Unverified** (code exists, not wired, or never run where it matters).
Size: S (a day or two), M (about a week), L (several weeks). Unity names appear only to identify the feature.

## Asset management and importing  (feature map areas: 1.5.11, 1.11, 1.12, 1.14, 1.20, 3.6, 15.4, 18.11)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| AS-1 | Asset database with stable IDs | Every asset gets a GUID in a `.meta` file next to it | `Core/AssetDatabase.hpp` `Guid`, `.okaymeta`, `Scan`, `EnsureMeta` | Partial | A file gets a `.okaymeta` only after it gets a tag or import settings (1.12 Open); until then its ID lives for the session only. Write a meta for every asset on first scan (opt-out per folder) | S | Keep metas small and text-merge friendly |
| AS-2 | Meta files kept with moves and renames | Move or rename in the Project window; references hold | `AssetDatabase::MoveAsset`, `FixStaleReferences`; Project panel Rename / Move to... | Done | - | - | Project-panel trash with Ctrl+Z (`editor/ProjectPanelUI.cpp:287`) |
| AS-3 | Moving outside the editor | Move files in Explorer with the `.meta` | `StartWatch`/`PollWatch` (inotify / ReadDirectoryChangesW) used by `editor/ProjectBrowser.cpp:624`; orphan report | Partial | A file moved without its meta gets a new ID; add "match orphan meta by content hash and name" on rescan so references survive | M | Unity loses the link silently; we can say what was re-linked |
| AS-4 | Scenes reference assets by GUID | Scene YAML stores `{fileID, guid}` | Scenes store paths; only sprite textures add `guid=` (`engine/src/Scene/SceneSerializerWrite.cpp:264`); `ResolveSceneAssetPath` finds a moved file | Partial | Write `guid=` for every asset field (mesh, material, audio, prefab, script, animation, font) through one helper in the serializer; read it on load; test: move a file, reload the scene | M | Keep the readable path next to the ID so text diffs still make sense |
| AS-5 | Missing-reference reporting | "Missing (Mesh)" in the Inspector | `FindMissing`, `FindStaleReferences`, Broken References list with Fix (15.4) | Done | - | - | One Fix button for all broken links; Unity has none |
| AS-6 | Dependency view | Select Dependencies, Find References In Scene | `Core/AssetDatabaseDeps` `DependenciesOf`, `UsedBy`; panel Show Dependencies, Find References | Done | - | - | "Used by" (reverse) is built in; Unity needs a third-party tool |
| AS-7 | Dependencies of binary model files | Unity tracks a model's textures and materials | No edges for `.fbx` and other binary formats (1.12 Open) | Missing | Extractor that runs the model reader's texture-name pass (`Render/TexturePath`) and records edges | M | - |
| AS-8 | Find unused assets | Third-party tools only | `FindUnused`, `FindUnreferenced`, panel `is:unused` and smart filter "Unused Assets" | Done | - | - | Built in |
| AS-9 | Labels | Asset labels in the Inspector, `l:` search | `SetLabels/AddLabel`, panel Add Tag..., `l:tag` | Partial | Colour labels (`.okaylabels`) are a second list beside tags (15.4 Open); fold colours into the `.okaymeta` tags and delete `.okaylabels` (rule 19d) | S | - |
| AS-10 | Search and filters | Search box with `t:`, `l:`, saved searches | `Core/AssetDatabaseSearch` and panel: `t:`, `ext:`, `l:`, `is:unused`, `is:broken`, `uses:`, `deps:`; smart filters; Favourites | Done | Saved searches as favourites (only folders and items are starred) | S | `uses:`/`deps:`/`is:broken` go beyond Unity |
| AS-11 | Search by content | Unity Search (scene objects, properties) | `editor/FindInFiles.*` for text | Partial | One search that also lists scene objects and component values by name | M | - |
| AS-12 | Thumbnails and previews | Project grid previews, preview pane | `Core/ThumbnailCache` with generators for textures, audio waveforms, models, meshes, materials, prefabs, scenes | Partial | No pictures for fonts or `.okaydata` (1.20 Open); main-thread only; one size (128 px); add a font sample tile and a larger preview pane with orbit for models | S | Scene thumbnails; Unity has none |
| AS-13 | Inspector preview with play | Audio play button, model orbit, animation scrub in preview | Waveform tile only | Missing | Preview strip in the Inspector: play/stop audio, orbit model, scrub a clip | M | - |
| AS-14 | Import settings saved per asset | Inspector import options, Apply/Revert | `Core/ImportSettings` (versioned, migrated), `okayui/screens/OkayUIEditorPanels.cpp` `DrawImportSettings` with Apply and Revert | Done | - | - | Versioned settings with migrations; Unity silently resets |
| AS-15 | Multi-asset import editing | Select 20 textures, change max size once | Not found in `DrawImportSettings` (single asset) | Missing | Multi-select edit with "mixed" values, one Apply | S | - |
| AS-16 | Reimport and Reimport All | Right-click Reimport, Reimport All | Panel Reimport, Reimport All in Folder; `TakeReimports`; pictures reload in place | Partial | A changed model is not reloaded into the open scene (1.12 Open); audio reload unchecked; reload meshes and clips in place keeping handles | M | Reimport per folder (Unity: whole project) |
| AS-17 | Import cache / library folder | `Library/` caches imported data | GPU-compressed texture cache (`gputex::CompressedCachePath`), thumbnail cache `.okay/thumbs` | Partial | No cooked cache for models and audio: every load parses the source file. Add a hashed import cache for meshes and decoded audio | L | Cache key includes the meta hash, so stale results cannot appear |
| AS-18 | Texture type (default, normal map, sprite, cursor, lightmap, single channel) | Texture Type drop-down | `Render/TextureAsset.hpp` `TextureSettings::normalMap`, `sRGB` | Partial | No Sprite, Cursor, Single channel, Lightmap types; add `kind` with sprite and single-channel paths | M | - |
| AS-19 | sRGB on/off | sRGB (Color Texture) box | `sRGB` read by GPU upload and mips | Done | - | - | - |
| AS-20 | Alpha source and alpha is transparency | Alpha Source, Alpha Is Transparency (edge bleed) | Not found | Missing | `alphaSource` (input, from grey, none) and colour bleed into transparent pixels before mips | S | - |
| AS-21 | Non-power-of-two handling | Non-Power of 2: None, ToNearest, ToLarger, ToSmaller | Not found | Missing | Option to round size; needed for old mobile GPUs | S | - |
| AS-22 | Read/Write enabled | Keep a CPU copy for scripts | `TextureAsset` keeps the picture for every renderer | Done | A "free CPU copy after upload" option for memory | S | Always readable by default |
| AS-23 | Generate mipmaps, mip filter, preserve coverage | Mip options, Box/Kaiser, Mip Maps Preserve Coverage, fade-out | `mipmaps`, `mipFilter` Box/Kaiser; `Texture/Mip` has coverage keeping (2.13.1) | Partial | Expose "keep alpha-test coverage" and mip bias / fade-out in the panel | S | Lanczos also in `Texture/Mip` |
| AS-24 | Streaming mip maps | Mipmap streaming per texture, priority | `AssetManager::Stream`, `TextureAsset` budgets (1.11.7) | Partial | Per-mip streaming (load low mips first) not found; add `streamMips` and priority to texture settings | L | - |
| AS-25 | Wrap mode per axis | Wrap U / V separately, Mirror Once | One `wrap` for both axes | Partial | `wrapU`, `wrapV`, Mirror Once | S | - |
| AS-26 | Filter and anisotropy | Point/Bilinear/Trilinear, Aniso 0-16 | `filter`, `anisotropy` 1-16 read by renderers | Done | - | - | - |
| AS-27 | Max size | 32 to 16384 | `maxSize` read by `TextureImportMaxSize` | Done | - | - | - |
| AS-28 | Resize algorithm | Mitchell / Bilinear | `BoxDownscale` only | Partial | Add a sharper resize choice | S | - |
| AS-29 | Compression formats and quality | Format, Compression quality, crunch | `compress`, `compression` Auto/BC1/BC3/BC4/BC5; `.dds` tool | Partial | No BC6H (HDR), BC7 (high quality colour), no quality slider; add BC7 and BC6H encoders (own code) | L | Our own encoders, no third-party tool |
| AS-30 | Per-platform overrides | Override max size/format for Android, iOS, WebGL | Not found; Android/iOS/web use BC or plain RGBA | Missing | Per-platform blocks in `.okaymeta` and ASTC/ETC2 encoders written from the Khronos specs for mobile | L | One table of all platforms side by side |
| AS-31 | Sprite import: mode, pixels per unit, pivot, mesh type | Sprite Mode Single/Multiple, PPU, pivot | Sprite size and pivot live on `SpriteRenderer`; no texture-level sprite settings | Missing | Sprite settings in the texture meta (PPU, pivot, border) so every renderer of that picture agrees | M | - |
| AS-32 | Sprite slicing editor | Sprite Editor: grid, automatic, 9-slice borders, custom outline | "2D Character (Sprite Sheet)" dialog cuts a grid (`editor/main.cpp:7348`); pixel-art painter is a different tool | Partial | Slice window: grid by size or count, auto by alpha islands, named sub-pictures saved in the meta, 9-slice borders | M | - |
| AS-33 | Sprite atlas | Sprite Atlas asset, packing, variants | `Texture/Atlas.hpp` (packer, 2.13) | Partial | No atlas asset the build uses; add `.okayatlas` listing folders, packed at build | M | - |
| AS-34 | Cubemap / texture array / 3D texture import | Texture Shape 2D, Cube, 2D Array, 3D | HDR sky loads; no shape option found | Missing | `shape` with cube layouts (cross, strip), array and volume slicing | M | - |
| AS-35 | Texture preview channels | View R, G, B, A, mip level | Not found | Missing | Channel and mip buttons on the preview | S | - |
| AS-36 | Model scale factor and file units | Scale Factor, Convert Units | `ModelImportSettings::scale`; auto unit guess in `ModelImport.cpp:370-404` | Done | Show the file's own unit next to the field | S | Automatic guess when the file lies about units |
| AS-37 | Bake axis conversion | Bake Axis Conversion | Readers turn Z-up into Y-up per format (3.6) | Done | - | - | - |
| AS-38 | Import visibility, cameras, lights | Import Cameras, Import Lights, Import Visibility | Cameras and lights in files become empty nodes (`ModelImport.cpp:1130`) | Missing | Turn file cameras and lights into Camera and Light parts, with boxes to switch them off | M | - |
| AS-39 | Preserve hierarchy, sort by name | Preserve Hierarchy | `ImportModelScene` one object per node | Done | - | - | - |
| AS-40 | Mesh compression and optimisation | Mesh Compression, Optimize Mesh, Weld Vertices | Not in settings | Missing | `weld`, `optimizeOrder` (vertex cache order, own code), `quantize` options | M | - |
| AS-41 | Read/Write mesh | Keep CPU copy | Meshes keep CPU data | Done | - | - | - |
| AS-42 | Index format 16/32 bit | Index Format | Not exposed | Missing | Pick 16-bit when it fits (memory) | S | - |
| AS-43 | Normals: import, calculate, none; smoothing angle | Normals, Smoothing Angle | `normals` Import/Calculate/Flat, `smoothingAngle` read in `ModelImport.cpp:2134` | Done | - | - | - |
| AS-44 | Tangents | Tangents: Import, Calculate (MikkTSpace), None | Not in settings | Missing | `tangents` option; our own tangent-space method written from the published paper | M | - |
| AS-45 | Blend shapes import and normals | Import BlendShapes, BlendShape Normals | Always imported (`Components/BlendShapes`) | Partial | Option to skip them and to compute their normals | S | - |
| AS-46 | Lightmap UVs | Generate Lightmap UVs, hard angle, pack margin | Not found | Missing | Second UV channel unwrap at import (own chart packer), options angle and margin; needed by baked lighting | L | - |
| AS-47 | LOD import | Files with `_LOD0`/`_LOD1` names become an LOD Group | `generateLods` and `lodMinTriangles` keys read (`Core/ImportSidecar.hpp:106`) and applied (`ModelImport.cpp:2166`) | Partial | Not in the Import Settings panel; file-named `_LODn` meshes are not grouped; add both | S | LODs made for you by our simplifier |
| AS-48 | Material import: use embedded, extract, remap | Materials tab: Location, Extract Materials, On Demand Remap | Materials made per part; embedded images extracted to a sidecar file (3.6.6) | Partial | No "extract to `.okaymat`" or "use this project material for slot X" remap table in the meta | M | - |
| AS-49 | Packed PBR textures | Unity reads metallic-roughness channels | Packed metallic-roughness and emissive textures not imported (3.6 Open) | Missing | Split or read packed maps in glTF and FBX | M | - |
| AS-50 | Rig: none, generic, humanoid | Animation Type, Avatar definition | Humanoid detection (`Animation/HumanoidBones.hpp`), "Make Playable Character", "Apply to Humanoid Retarget" (`OkayUIEditorPanels.cpp:2222`) | Partial | Rig type is not stored in the model's meta; a bone map editor with checks is missing; store `rig` and `boneMap` in `.okaymeta` | M | Plain words instead of "Avatar" |
| AS-51 | Root bone, optimize game objects | Root node, Optimize Game Objects, expose transforms | Not found | Missing | Option to hide bone objects and list the few that stay | M | - |
| AS-52 | Import animations on/off | Import Animation | `importAnimations` | Done | - | - | - |
| AS-53 | Clip list from takes and split ranges | Clips table: start, end, name per clip | Takes become clips; a Split window in the Animation tab (`editor/AnimationTab.cpp:314`) | Partial | Ranges are not stored in the model's meta, so a reimport loses them; store a clip table in `.okaymeta` | M | - |
| AS-54 | Per-clip loop, loop pose, root motion bake | Loop Time, Loop Pose, Root Transform Rotation/Y/XZ bake | `AnimationClip::loop`; root motion handled per character | Partial | Per-clip import options: loop, match loop pose, root motion bake per axis, mirror | M | - |
| AS-55 | Clip events in import | Events timeline per clip | `AnimationClip::events` and editor events | Partial | Store events in the clip table of the meta so they survive reimport | S | - |
| AS-56 | Animation compression | Keyframe reduction, error tolerances | Not found | Missing | Keyframe reduction with error limits at import | M | - |
| AS-57 | Additive reference pose, masks | Mask, Additive Reference Pose | Not found at import | Missing | Per-clip bone mask and additive base frame | M | - |
| AS-58 | Audio load type | Decompress on Load, Compressed in Memory, Streaming | `loadMode` Decode/Stream, read by the loader | Partial | No "keep compressed in memory, decode while playing" mode; add it (our decoders already stream) | S | - |
| AS-59 | Force to mono | Force To Mono, normalize | `forceMono` read | Partial | Add Normalize | S | - |
| AS-60 | Load in background, preload | Load In Background, Preload Audio Data | Async load in `AssetManager` | Partial | Per-clip options not in the meta | S | - |
| AS-61 | Compression format, quality, sample rate setting | Vorbis quality, sample rate override | `quality` stored, not applied (7.2 Open) | Missing | Our own encoder (ADPCM first, then Vorbis) and sample-rate override at build time; or delete the field | L | - |
| AS-62 | Ambisonic flag | Ambisonic | Not found | Missing | Low priority | M | - |
| AS-63 | Font import: size, characters, rendering mode, fallback | Font size, Character set, Rendering Mode, fallbacks | Fonts have no import settings (`ImportSettings::CurrentVersion` 0 for Font); fallback per language in `Graphics/TtfFont` | Missing | Font settings: sizes, character set, signed-distance atlas, fallback list per font | M | Fallback to installed fonts already automatic |
| AS-64 | Presets | Save a component or importer's settings as a Preset; default presets per type and folder | Only fixed built-in presets (hands, vehicles); no saved settings presets | Missing | `.okaypreset` files for any part or import settings, "Save as default for this folder" rule list | M | Folder rules can be shown as a table, not hidden in Preset Manager |
| AS-65 | Asset postprocess hooks | Scripts that run on import (AssetPostprocessor) | `SetReimportCallback` in C++ only | Partial | OkayScript editor plugins get `on_asset_imported(path, kind)` (Plugin system exists, `editor/PluginsWindow.*`) | M | - |
| AS-66 | Scripted importers for new file types | ScriptedImporter for a custom extension | `RegisterLoader<T>` (C++), `RegisterExtractor` | Partial | Let a plugin register an importer for an extension | M | - |
| AS-67 | Load by name at run time | `Resources.Load`, `StreamingAssets` | `Paths::StreamingAssetsDir`; scripts load scenes and prefabs by path | Partial | No general script call to load a texture, sound or data file by path or ID with a handle; add an `Assets` area to `scripts/okay_api.json` | M | - |
| AS-68 | Addressable content: groups, labels, async load, refcounted release | Addressables groups, `LoadAssetAsync`, `Release` | `AssetHandle<T>`, `LoadAsync`, `Stream` with priority (C++) | Partial | Script-level handles and release; groups that become separate packs at build | L | - |
| AS-69 | Asset bundles / content packs | Build bundles, load at run time | Web `game.okaypack`; `DataPack` obfuscation; build ships loose files | Missing | Pack writer at build per group, a mounted-pack file reader (`Paths`) the player reads through | L | - |
| AS-70 | Remote content and updates | Remote catalog, content update builds | Live Updates (18.11): signed manifests, background download, apply policy | Partial | No editor window to publish, schedule, roll back (18.11 Open); content still loose files | L | Signed content, rollback |
| AS-71 | Package manager: install, versions, dependencies | Package Manager window, registries, `manifest.json` | OkayScript packages (`okayscript add/fetch`, lock with SHA-256; `docs/wiki/okayscript/Projects-and-Packages.md`); Modules page; Marketplace Asset Manager window | Partial | No editor window that lists, installs and updates project packages with assets; hosted registry Planned | L | Lock file with checksums by default |
| AS-72 | Export and import a package file | Export Package / Import Package with a tick list | No package exporter (15.4 Open) | Missing | `.okaypackage` (zip of files and metas with dependency closure from `BuildClosure`), import window with tick list and conflicts | M | Shows what each file overwrites before import |
| AS-73 | Model formats | FBX, OBJ, DAE, 3DS, DXF, Blender via installed Blender | Our own readers for about 45 formats (3.6) | Done | `.blend` is not read (Unity runs Blender); write a `.blend` reader from the file's own DNA description | L | No outside program needed |
| AS-74 | Import report | Import warnings in the Console | `ModelReport`, `DescribeModelImportProblem` | Done | - | - | Says why an import failed |
| AS-75 | Import a Unity project | (not a Unity feature; migration path) | `engine/include/okay/Scene/UnityFiles.hpp`: `.unity`, `.prefab`, `.mat`; command `okay scene import-unity` (`tools/okay-cli/Content.cpp:373`); test `test_unity_files.cpp` | Partial | Not in the editor (no menu); scripts, UI layout, animators, terrains, binary scenes and many parts are left out with a note; `.meta` import settings are not converted to `.okaymeta`; add File > Import Unity Project... with the report window, and convert texture/model import settings | M | A plain report of what did not convert |

**Unity pain points we can beat:**
- Reimport of a large project blocks the editor for minutes; ours indexes on a worker and reimports per folder. Keep import work off the main thread (thumbnails still run there).
- `.meta` files get lost or duplicated in version control and the link breaks silently; we can re-link by content hash and list every re-link (AS-3).
- Import settings silently reset when Unity changes formats; ours are versioned with migrations (AS-14). Keep that.
- Presets are hidden in a separate Preset Manager; show folder rules in the folder's own Properties window (AS-64).
- Addressables needs a long setup; make "load by name with a handle" work with no setup, and groups optional (AS-67, AS-68).

**Do first:**
1. **GUID references for every asset field (AS-4).** Change `engine/src/Scene/SceneSerializerWrite.cpp` and `SceneSerializerParse.cpp` to write and read `guid=` through `SceneAssetGuid`/`ResolveSceneAssetPath` for mesh, material, audio, prefab, animation and script fields; the player already holds an index (`player/PlayerRun.cpp:1855`). Every asset gets a meta on first scan (AS-1). Test: save a scene, move three assets with `MoveAsset`, delete the old paths, load: all parts find their files.
2. **Clip table and rig in the model meta (AS-50, AS-53, AS-54, AS-55).** Add `clips` (name, start, end, loop, root motion axes, events) and `rig` to `ModelImportSettings` (version 2 with a migration), draw them in `DrawImportSettings`, apply in `Render/ModelImport.cpp`. Scripts already play clips by name. Test: split a clip, reimport, the clip and its events are still there.
3. **Per-platform texture overrides with ASTC/ETC2 (AS-29, AS-30).** Per-platform blocks in the texture meta, own ASTC and ETC2 encoders in `engine/include/okay/Texture/` from the Khronos data-format spec, chosen by the Android/iOS export. Test: encode and decode round trip within a set error; the Android build ships ASTC.
4. **Presets and folder rules (AS-64).** `.okaypreset` holding a part's registry properties (`Scene/PropertyRegistry`) or import settings; Inspector "Save as preset / Apply preset"; folder rule list in the folder Properties window, applied on first import. Test: drop a texture in a folder with a "normal map" rule, its meta says normal map.
5. **Packages and content packs (AS-69, AS-72).** `.okaypackage` export/import with tick list built on `BuildClosurePaths`; build writes one pack per content group and the player mounts packs through `Paths`. Test: export a prefab with its textures into a new project; a built game loads a scene from a mounted pack.

## Build and export  (feature map areas: 15.7, 18.1, 18.2, 18.6, 18.7, 18.10, 18.11, 18.16, 18.19, 18.20)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| BL-1 | Build Settings window | File > Build Settings | `editor/BuildSettingsWindow.cpp`, `editor/BuildSettingsModel.hpp` (Ctrl+B): search, changed-from-default dots, Reset page, "What will happen" summary, checks with Fix buttons | Done | No test of the drawn dialog (15.7 "Tests: none for the dialog") | S | Search over every setting and a summary of what the build will do |
| BL-2 | Scenes in build: add open scenes, reorder, untick, index | Scenes In Build list | `BuildSettings::scenes` with on/off; `editor/SceneManagerPanel.*` | Done | - | - | - |
| BL-3 | Platform list and switching | Pick platform, Switch Platform (reimports) | Platforms Desktop, Web, Android, Dedicated server; Xbox page; iOS through CI only | Partial | No iOS export page in the editor (18.20 Open); Linux and macOS parked by the owner (rule 14) | M | No reimport on switch |
| BL-4 | Build profiles | Build Profiles (Unity 6): named sets per platform | `BuildProfile`, `.okaybuild` files, duplicate profile | Done | - | - | Profiles as plain text files |
| BL-5 | Company and product name, version | Player Settings | `company`, product name, `version`, `bundleId` | Done | - | - | - |
| BL-6 | Build number / bundle version code | Build number per platform | `buildNumber`, `autoBuildNumber` | Done | - | - | Counts up by itself |
| BL-7 | Icon: default and per size | Default Icon, per-platform icon sizes | One PNG `icon`, used as the window icon (`editor/BuildGame.cpp:565`) | Partial | The `.exe` file has no embedded icon or version resource (needs our own PE resource writer, 18.16 Open); no per-size icons; Android adaptive icon unclear | M | - |
| BL-8 | Splash screen: logos, background, time, animation | Splash Screen settings, "Made with" logo | `splash`, `splashTime`, `splashBg`, boot logo | Partial | Several logos in order, fade style, "draw over background picture" | S | No forced engine logo |
| BL-9 | Resolution and window: fullscreen mode, default size, resizable, aspect ratios | Resolution and Presentation | `width/height`, `fullscreen`, `borderless`, `resizable`, `minWidth/minHeight`, `startMaximized`, `fullscreenToggle` | Done | Allowed aspect ratios list | S | - |
| BL-10 | Run in background, mute when unfocused | Run In Background | `runInBackground`, `muteOnFocusLoss` | Done | - | - | - |
| BL-11 | VSync, target frame rate | Quality settings | `vsync`, `fpsCap`, `smoothDt` | Done | - | - | - |
| BL-12 | Graphics API choice | Graphics APIs list, auto | `renderer` 0 auto / D3D11 / OpenGL / software, `preferD3D12` | Partial | OkayRenderer is the one renderer (rule 19h); this list must follow its backends | S | - |
| BL-13 | Quality levels per platform | Quality Settings matrix | `autoQuality`, shadow and effect fields in build settings | Partial | Quality levels are fixed fields in the build, not a named level table per platform | M | Picks a level for the player's PC on first run |
| BL-14 | Development build | Development Build box | `developmentBuild`: log file, F1 test panel, console, on-screen build line (`player/PlayerRun.cpp:1471`, `3457`) | Partial | No attachable profiler or script debugger (BL-15, BL-16) | - | - |
| BL-15 | Autoconnect profiler / deep profiling | Profiler connects to the running build | Not found | Missing | Development player opens a local socket; the editor Profiler attaches and shows frame times and markers | L | - |
| BL-16 | Script debugging in a build | Script Debugging, Wait For Managed Debugger | `okayscript debug` exists for native programs; not for a built game's scripts | Missing | Development player accepts the editor's script debugger (breakpoints in VM scripts) | L | - |
| BL-17 | Scripting define symbols | Defines list per platform | OkayScript `-D NAME=VALUE` (`docs/wiki/okayscript/Compiler-Commands-and-Options.md:872`); not in Build Settings | Partial | A "Script flags" list per profile passed to every script compile; visual scripts get a "Flag is on" node | S | Flags are typed constants, not text macros |
| BL-18 | Scripting backend (Mono / IL2CPP), stripping level | Backend and Managed Stripping | Scripts run in the OkayScript VM; native compile exists for programs | Partial | "Compile game scripts to native code" option at build (OkayScript native path) | L | - |
| BL-19 | Asset stripping (only used assets) | Unity ships only referenced assets plus Resources | `stripAssets` with the dependency walk; `excludeList`; StreamingAssets copied | Done | - | - | Report says why each file is in or out |
| BL-20 | Build report: size per asset, what was included | Editor log build report, Build Report window (third party) | `.okay/build_report.txt` and Build Result window: by kind, by type, why each file, left out with reason, warnings, time, size | Done | Sort by size and a size treemap | S | Built in with reasons |
| BL-21 | Build history | Build Profiles history (limited) | Build history on the Advanced page | Done | - | - | - |
| BL-22 | Incremental builds | Unity skips unchanged steps (Scriptable Build Pipeline) | `cleanOutput` wipes stale files; shaders precompiled into a cache (`editor/BuildGame.cpp:617`) | Partial | Skip copy and pack steps whose inputs did not change (hash list in `.okay/`) | M | - |
| BL-23 | Content cooking (compressed, platform formats) | Imported assets serialized per platform | Source files are copied as they are; textures get compressed copies | Partial | Cook meshes, audio and pictures into platform-ready forms at build | L | - |
| BL-24 | Data compression of the build | LZ4 / LZ4HC compression | Zip layout with deflate; `compress` option | Partial | Packs with fast decompression (our own Brotli/LZ style code exists in `Core/`) | M | - |
| BL-25 | Encrypt or hide data | Not built in | `encryptData` with `Core/DataPack` (obfuscation, not protection) | Done | - | - | Built in, honestly labelled |
| BL-26 | Pre and post build steps | IPreprocessBuild / IPostprocessBuild callbacks | `preBuildCommand`, `postBuildCommand` behind `allowBuildCommands` | Partial | Script hooks (`on_build_start`, `on_build_done(report)`) for editor plugins | S | Commands are opt-in for safety |
| BL-27 | Command-line builds | `-batchmode -executeMethod` | `OkayEngine --build-game SCENE OUT_DIR [...]` (`editor/main.cpp RunBuildGameCli`) | Partial | Takes one start scene; add `--profile NAME` to build a saved profile and every scene in it, and exit codes per failure kind | S | No script needed for a CI build |
| BL-28 | Build and Run | Build And Run | Build and Run in the dialog; Android Build and Run with adb | Done | - | - | - |
| BL-29 | Debug and Release starts | Not separate | Debug and Release starts in the window | Done | - | - | - |
| BL-30 | Output layout: folder, zip, archive name | Folder only | Folder, Compact, Zip, `archiveName` pattern | Done | - | - | Ready-to-share zip with a name pattern |
| BL-31 | Export check / smoke test of the build | Not built in | `tests/export/verify.sh`, `verify_layout.sh` export and run a game in CI | Partial | Covers visual scripts and one mesh; not UI, audio or networking (18.6 Open) | M | CI runs a real exported game |
| BL-32 | Windows installer for the game | Not built in (third party) | OkayInstaller for games (18.16), never run on Windows | Unverified | Run on Windows; call it from the Build window after export | M | Built in |
| BL-33 | Web export | WebGL build, compression format, template | Web export to a ready-to-build project; `build-web.sh` by hand (18.2) | Partial | The editor cannot run the web compiler itself; no networking; 3D is software | L | - |
| BL-34 | Android: min/target API, architectures, permissions, keystore, App Bundle | Player Settings > Android | `androidArm64`, `androidX86_64`, `androidPermissions`, SDK path, device; debug APK (18.19) | Partial | No release signing with keystore from the OS store, no `.aab`, no min/target API fields, never run on a device | L | - |
| BL-35 | iOS: Xcode project, signing team, capabilities | Player Settings > iOS | Unsigned `.ipa` built on macOS runners (18.20) | Unverified | Editor page; signing needs the owner's Apple account | L | No Mac needed to build (CI) |
| BL-36 | Console export | Platform modules | Xbox One UWP export, experimental (18.10) | Unverified | Never built on Windows | L | - |
| BL-37 | Dedicated server build | Dedicated Server platform, strip graphics | Server export with `server.cfg`, port, players, tick, password, auth, advertise, region, anti-cheat limits (18.7) | Partial | No test of `BuildServer` (18.7 Open); no Windows server runtime job | S | Server settings in the build window |
| BL-38 | Store upload | Not built in | Publishing Manager (Steam first, 18.23), never run against real Steam | Unverified | Real account run | M | Built in |
| BL-39 | Content updates after release | Addressables content update | Live Updates settings in the build: `liveUrl`, `liveGame`, `liveKeys`, apply policy, check interval | Partial | Editor publish window missing (AS-70) | L | Signed updates |
| BL-40 | Game settings in the build (start volume, language, time scale) | Spread over Player, Audio, Time settings | Game page: `timeScale`, `maxFixedSteps`, volumes, `defaultLanguage`, log level, env vars | Done | - | - | One page |
| BL-41 | Cursor at start | Default cursor, hotspot | `hideCursor`, `lockCursor`, `cursorLockMode` | Partial | Custom cursor picture and hotspot | S | - |
| BL-42 | Player log location | Fixed per OS | `logToFile`, `saveToUserDir` | Done | - | - | - |
| BL-43 | Crash handling in builds | Crash reporter, `CrashReport` | `Core/Recovery`, launcher crash reports | Partial | Built game writes a minidump-like report and stack text on crash (development builds first) | M | - |
| BL-44 | Symbols for crash stacks | Symbol files per build | No separate symbol files (18.6 Open) | Missing | Keep debug info out of the exe in a side file | M | - |
| BL-45 | Visual script check before build | Not applicable | Build checks every visual script and stops on errors; Problems list gates the build (33.2) | Done | - | - | Build is blocked by real errors, warnings listed |
| BL-46 | Build size limits / warnings | None | Not found | Missing | Optional size budget per profile with a warning | S | - |
| BL-47 | Multiple builds at once (batch) | Build Profiles one at a time | One build at a time | Missing | "Build all ticked profiles" | S | - |
| BL-48 | Build secrets kept out of the project | Not handled | Server password per user in a protected file (`editor/BuildSecrets.hpp`) | Done | - | - | Never in the project folder |
| BL-49 | Code signing on Windows | Not built in | Owner's later step (rule 14), SignTool allowed | Missing | Sign step after build using a certificate from the OS store | M | - |
| BL-50 | Build in the background while editing | Unity blocks the editor | Build runs inside the editor process | Partial | Run the build in a worker process so the editor stays usable | M | Unity cannot |

**Unity pain points we can beat:**
- Switching platform reimports the project; we have no reimport on switch, keep it that way with per-platform cooked caches (BL-3, BL-23).
- Unity blocks the editor while building; build in a separate process (BL-50).
- The build report is buried in the editor log; ours is a window with reasons (BL-20). Add sizes sorted.
- Unity's command-line builds need a C# method; ours is one command; make profiles work from it (BL-27).
- Development builds need many boxes ticked; one "Development" switch should turn on log, console, profiler and debugger together (BL-14 to BL-16).

**Do first:**
1. **Attachable profiler for development builds (BL-15).** A small local socket server in `player/PlayerRun.cpp` behind `developmentBuild`, streaming `Core/Profiler` markers and `FrameStats`; the editor Profiler panel gets "Connect to game". Test: a headless player with `--dev` and a test client reading 10 frames of markers.
2. **Exe icon and version resource (BL-7).** Our own PE resource writer (spec: Microsoft PE/COFF document) used by `editor/BuildGame.cpp` and the game installer (18.16). Test: write the resource, read it back with our PE reader in `tools/okaywinrun`, check icon sizes and version strings.
3. **Script flags per profile (BL-17).** Field in `BuildSettings` (`editor/ProjectState.hpp`), saved in profiles, passed to the OkayScript VM compile and as a "Flag is on" visual-script node; wiki page update (rule 5b). Test: a script with `if DEBUG_MENU` builds two ways and the export check sees both outputs.
4. **Command-line profile builds and exit codes (BL-27).** `--profile NAME` in `RunBuildGameCli`, all scenes of the profile, exit codes 0/1/2/3 (ok, settings, build, check). Test: `tests/export/verify_layout.sh` builds a profile by name.
5. **Incremental build (BL-22).** A hash list in `.okay/build_cache.txt` of each output file's inputs (file hash + import settings hash); unchanged files are not copied or packed again. Test: second build of an unchanged project copies 0 files and gives byte-identical output.

## Networking  (feature map areas: 16.1 to 16.16, 17.15)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| NT-1 | Network manager part | NetworkManager component: transport, player prefab, start host/server/client | `Net/NetworkManager` part; Inspector: Auto Start, Room, Max Players, Server Name, Password, Fixed Net Tick | Done | - | - | Auto "Host or Join on Play" with no code |
| NT-2 | Start host, server, client from code | `StartHost()`, `StartServer()`, `StartClient()` | `Net::Host`, `Join`, `HostOrJoin`, `Leave`; scripts `net.host` etc.; nodes | Done | - | - | One-call front door (`Net/Net.hpp`) |
| NT-3 | Transport choice | Unity Transport, relay transport | Own UDP with sealed channels, relay, Photon seam (unbuilt) | Partial | No WebSocket transport, so no web multiplayer (18.2 Open) | L | Encryption built in |
| NT-4 | Connection approval | Approval callback with payload | Password, signed session tickets, auth option, bans | Partial | A script hook `on_join_request(player, data) -> allow, reason` | S | Bans by account, address and device |
| NT-5 | Network object identity | NetworkObject with global ID | `NetworkSync`/`NetworkObject` `netId` (blank = name) | Partial | IDs from object names collide when two objects share a name; give scene objects a stable net ID from their GUID automatically | S | - |
| NT-6 | Spawn and despawn | `Spawn()`, `Despawn()`, registered prefab list | `Spawn`, `SpawnOwned`, `Despawn`, `Net::Spawn` (16.8.4) | Done | No list of allowed prefabs: add one to the Network Manager (also safer) | S | - |
| NT-7 | Spawn with ownership | `SpawnWithOwnership` | `SpawnOwned` | Done | - | - | - |
| NT-8 | Player prefab per connection | Player Prefab field | `NetworkPlayerSpawner` (local player and proxies) | Done | - | - | Proxies get no camera or input by design |
| NT-9 | Ownership change | `ChangeOwnership`, `RemoveOwnership`, events | `GiveOwnership`, `RequestOwnership`, `OwnerOf`, `IsMine`, `OnOwnershipChanged`, back to host on leave (16.15.11) | Done | - | - | Client request with "Players can claim it" |
| NT-10 | Network object pooling | Prefab handler for pooling | `Scene/ObjectPool` exists; not used by network spawn | Missing | Pool network spawns through `ObjectPool::ForPrefab` | S | - |
| NT-11 | Visibility / observers per object | CheckObjectVisibility, NetworkShow/Hide | `interestRadius` per manager (no inspector field) | Partial | Per-object "who sees it" (always, by distance, by team, by script) and Inspector field | M | - |
| NT-12 | Synced variables with types | NetworkVariable<T> with read/write permissions | `SetVar/GetVar` strings, versioned and acked; `SyncVar` part is one string | Partial | Typed synced fields on any part from the property registry (number, vector, colour, bool, text) with "who may write" | M | Resent until acknowledged, late-old values ignored |
| NT-13 | Change callbacks on synced values | OnValueChanged | Not found for vars | Missing | `net.on_var(key, fn)`, node On Net Var Changed | S | - |
| NT-14 | Synced lists and dictionaries | NetworkList | Not found | Missing | Synced list with item-level changes | M | - |
| NT-15 | Script fields marked as synced | Attribute on a field | Not found for OkayScript (no attribute), visual-script variables not synced | Missing | `@synced` on an OkayScript field and a "Synced" tick on a visual-script variable, built on NT-12; wiki update | M | - |
| NT-16 | RPCs to server, to clients, to owner, to everyone | `[Rpc(SendTo.Server)]` etc. | `Rpc`, `RpcTo`, `RpcReliable`, `OnRpc` per object; named events `SendEvent`, `SendEventTo` | Partial | No "to server only", "to owner", "to everyone but me" targets by name; add a target argument | S | Events also work in one node with no setup |
| NT-17 | RPC parameter types | Typed parameters, serialization | One string payload | Partial | Typed payloads (numbers, vectors, objects by net ID) so scripts need no parsing | M | - |
| NT-18 | Reliable vs unreliable delivery | Delivery option | `Send`, `SendReliable`, reliable ordered event channel | Done | - | - | Per-piece resend of big messages |
| NT-19 | Network transform: which axes, thresholds, interpolation, half precision | NetworkTransform options | `NetworkSync` position and rotation; binary deltas in mm and 15-bit quaternions; interpolation buffer | Partial | No scale sync, no per-axis choice, no send threshold or rate per object, no Inspector for them | M | Delta against acknowledged baseline |
| NT-20 | Client-authoritative transform | Owner authority option | Authority Host / Mine / Manual | Done | - | - | - |
| NT-21 | Network animator | NetworkAnimator syncs parameters and triggers | Built-in character gait, look, death and one-shots only (`Components/NetworkSync.hpp:229`) | Partial | Sync any Animator/clip-graph parameter and trigger, owner-driven | M | - |
| NT-22 | Network rigidbody | NetworkRigidbody | Not found (`Rigidbody3D` include unused in `NetworkManagerSync.cpp:28`) | Missing | Sync velocity, make non-owner bodies kinematic | M | - |
| NT-23 | Scene management over network | NetworkSceneManager: server loads, clients follow, sync events | Not found; `mapName` is only server info | Missing | Host-led scene change: clients load the same scene, spawned objects re-made, "all loaded" event; additive scenes | L | - |
| NT-24 | Objects that stay between scenes | DontDestroyOnLoad for network objects | Not found | Missing | Part of NT-23 | M | - |
| NT-25 | Late join | Late-joining clients get current state | Roster, ownership and vars replayed; spawns replicated | Partial | A test that joins late after spawns, var changes and an ownership change | S | - |
| NT-26 | Server tick and time | NetworkTickSystem, ServerTime | `netTickRate`, `NetworkTime()` eased clock | Done | - | - | - |
| NT-27 | Client prediction and reconciliation | Not built into NGO (third-party or custom) | Prediction for the player pawn, reconciliation, interpolation, lag compensation (16.2) | Partial | Only the player pawn is predicted; predict other owned objects (projectiles) | M | Built in; Unity has none |
| NT-28 | Rollback | Not in Unity | `Net/Rollback` with input delay, max prediction, resimulation | Done | - | - | Unity has nothing comparable |
| NT-29 | Lag compensation for hits | Custom | `RewindRaycast` with clamp | Done | - | - | Built in |
| NT-30 | Server authority and cheat checks | Custom | Move checks, rate limits, validator rules, anti-cheat (16.6) | Done | - | - | Built in |
| NT-31 | Relay | Unity Relay service with join codes | Own relay server (16.14), room codes `HostOnline`/`JoinCode` | Partial | No public relay configured by default; never run across real home routers | M | Own server, no per-user fee |
| NT-32 | Lobby: create, list, join by code, lobby data, ready | Unity Lobby service | Rooms, ready-up, `StartMatch`, server browser, LAN scan, join links, presence (16.4, 16.12) | Partial | No lobby key-value data visible before joining (game mode, map), no "quick join" with filters | M | LAN scan and join links |
| NT-33 | Matchmaking | Matchmaker service with rules | `Matchmaker` queue on Supabase SQL | Partial | Live queue only checked by hand; rules (skill, region) | M | - |
| NT-34 | Server allocation | Multiplay hosting | `allocate_match` not written (16.5 Open) | Missing | Start a server per match on our own host | L | - |
| NT-35 | Host migration | Not in NGO | `hostMigration` Off / LAN / Always (16.15.15) | Partial | Only over loopback and LAN tested | M | Unity has none |
| NT-36 | Voice chat | Vivox service | Launcher voice through relay (16.7), no echo cancellation, no tests | Partial | In-game voice part for games, echo cancellation, tests | L | - |
| NT-37 | Text chat and kick | Custom | `Chat`, `ChatLog`, `Kick`, moderation | Done | - | - | - |
| NT-38 | Network stats and profiler | Network Profiler, Runtime Network Stats Monitor | `Stats()`, stats overlay, Net panel bytes per object (16.13) | Partial | Net panel has no test; no per-message-type history graph | M | - |
| NT-39 | Bad network simulation | Network Simulator presets | `simulateLatencyMs`, jitter, loss; node and script | Done | Presets ("home wifi", "mobile 3G") | S | - |
| NT-40 | Several players in one editor | Multiplayer Play Mode: up to 4 virtual players | Two copies on one PC by hand (16.15.10) | Missing | Editor "Play with N players": extra player processes on the open scene, windows tiled, logs tagged | L | - |
| NT-41 | Dedicated server mode | Server build, headless | Dedicated server export and Linux server build | Done | - | - | - |
| NT-42 | Scripting API depth | C# NGO API | `net.*` in OkayScript (16.15.8), nodes; but no `Net` area in `scripts/okay_api.json` (C#/Lua get the old calls) | Partial | Move `net.*` into `scripts/okay_api.json` so every language has the same API (rule 19g) | M | - |
| NT-43 | Inspector for net settings | Fields on every network part | `interestRadius` and `maxMoveSpeed` have no field | Partial | Add the missing fields | S | - |
| NT-44 | Web clients | WebGL with WebSockets | No browser networking (18.2) | Missing | WebSocket transport through the relay | L | - |
| NT-45 | Steam / platform sockets | Steam transport (third party) | Steam seam off by default | Missing | Rule 19a: only through plain web APIs or the owner's say | - | - |

**Unity pain points we can beat:**
- Unity's NGO has no built-in prediction, rollback or lag compensation; we have all three. Document and test them on real networks.
- Testing two players needs a separate package and still shares one machine's quirks; our "Play with N players" can tag logs and tile windows (NT-40).
- Relay, Lobby and Vivox are paid services with accounts; ours is our own relay with room codes. Ship a default relay address (NT-31).
- NetworkVariable changes are hard to debug; show every synced value and its last change in the Net panel (NT-12, NT-38).

**Do first:**
1. **Host-led scene changes (NT-23, NT-24).** `NetworkManager::ChangeScene(path)` sends an ordered `__scene` message; clients load it, re-bind net IDs, re-run spawns, and the host gets "all players loaded"; objects marked "keep across scenes" survive. Script `net.change_scene`, node Change Scene For Everyone. Test: two managers in one process (as `script_net`), host changes scene, both see the same objects and an event.
2. **Typed synced fields from the property registry (NT-12, NT-13, NT-15).** A "Synced" list on `NetworkObject` naming registry properties (`Scene/PropertyRegistry`), sent with the existing versioned var path; `@synced` for OkayScript fields and a tick on visual-script variables; change events. Test: a float, vector and bool on a part replicate both ways, and late joiners get them.
3. **Network transform options and rigidbody (NT-19, NT-22).** Scale, per-axis, threshold and rate in `Components/NetworkSync` with Inspector fields; velocity sync and kinematic remote bodies. Test: `net_sync` extended with scale and a falling body that lands in the same place on both sides within 1 cm.
4. **Play with N players (NT-40).** Toolbar option that starts N-1 extra player processes on the saved scene with `HostOrJoin`, tiles windows, and merges their logs into Messages tagged by player. Test: editor self-test starts 2 headless players and sees a join event.
5. **One API for every language (NT-42).** Add a `Net` area to `scripts/okay_api.json` for `net.*`, bind through `gen_script_bindings.py`. Test: the generated binding test calls `net.host_or_join` from OkayScript and Lua.

## Localization, saving and data  (feature map areas: 1.7, 1.8, 1.14, 1.16, 7.4, 12.8, 32.2)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| SV-1 | Locales: add, remove, code, fallback | Localization Settings, Locale Generator | `Core/Localization` languages, fallback region -> base -> default (`pt-BR` -> `pt`) | Done | - | - | - |
| SV-2 | Pick language at start from the system | Startup selectors | `PickLanguage`, `defaultLanguage` in the build | Done | - | - | - |
| SV-3 | String tables and keys | String Table Collection window | `StringTable`, `.okayloc`, Localization window grid with inline edit and undo (1.16) | Done | - | - | - |
| SV-4 | Several tables per project | Many collections (UI, dialogue) | One table per project (`strings.okayloc`) | Partial | Named tables, each loaded on demand | M | - |
| SV-5 | Smart strings: arguments, plurals, select, numbers, currency | Smart String format | `Localization::Format`: `{0}`, `{name}`, plural, select, number, currency, dates (`Core/Localization.hpp:183`) | Done | Nested formats and list formatting ("a, b and c") | S | Plural rules for about 30 languages built in |
| SV-6 | Localized assets (textures, audio, fonts per language) | Asset Table Collection | Fonts per language only (1.8.5) | Missing | Asset table: key -> file per language; `LocalizedAsset` field on sprite, audio and texture parts | M | - |
| SV-7 | Localized text on UI parts | LocalizeStringEvent component | `LocalizedText` on button, toggle, tooltip, world UI; `LocalizeScene` | Done | - | - | No extra part needed |
| SV-8 | Change language at run time | `SelectedLocale` | `SetLanguage`, scene follows, scripts told; script `set_language`, `loc` in the VM | Partial | Not in `scripts/okay_api.json` (no "Language" area), so C#, Lua and Engine API nodes lack it | S | - |
| SV-9 | Language picker UI | Sample dropdown | Settings screen part (`Components/SettingsScreen`); not checked for a language row | Unverified | A language row in the Settings screen and a node | S | - |
| SV-10 | Pseudo-localization | Pseudo-Locale | `Pseudo`, preview switch | Done | - | - | Mirrored preview for right-to-left |
| SV-11 | Import and export | CSV, Google Sheets, XLIFF | CSV and JSON import with a preview of changes (`PlanLocImport`) | Partial | XLIFF 1.2/2.0 for translators' tools | M | Shows what an import changes before applying |
| SV-12 | Find missing and unused keys | Not built in | `LocCheck`, `LocScan`: missing, unused, undefined; placeholder and plural checks | Done | - | - | Built in |
| SV-13 | Translator notes and metadata | Metadata per entry | Translator notes in `StringTable` | Done | - | - | - |
| SV-14 | Right-to-left text and shaping | TextMeshPro with RTL (limited) | Drawn left to right, unshaped (1.8 Open) | Missing | Bidi order and Arabic shaping written from the Unicode text (rule 19a: no data tables without permission) | L | - |
| SV-15 | Font coverage report | Not built in | Out (1.16 Open) | Missing | List characters each language uses that its font lacks | S | - |
| SV-16 | Preload tables, async loading | Preload behaviour | Whole table loaded at start | Partial | Load named tables on demand (SV-4) | S | - |
| SV-17 | Player prefs | PlayerPrefs Int/Float/String, HasKey, DeleteKey, Save | `Core/Prefs` with bool, Vec3, Color, listeners, backup | Done | - | - | Typed values and change listeners |
| SV-18 | Where prefs live | Registry on Windows | File in the per-user folder | Done | - | - | Plain file, not the registry |
| SV-19 | Prefs viewer in the editor | Not built in (third party) | Not found | Missing | Window: list, edit, delete prefs and save slots of the game in Play | S | - |
| SV-20 | Save slots: save, load, list, delete, info | Custom (no built-in save system) | `Core/SaveFramework`: slots with headers, checksums, `.bak`, quick save, autosave ring, checkpoints, migrations, slot menu model | Done | - | - | Built in; Unity has none |
| SV-21 | Saveable objects | Custom | `Saveable` part with picked registry properties (`editor/main.cpp:13563`), `ISaveable` | Done | - | - | - |
| SV-22 | Two save systems | - | Whole-scene `Core/SaveGame` and `AutoSave` being merged into Save Games (1.7) | Partial | Finish the merge and delete `Core/SaveGame.hpp` and `AutoSave` (rule 19d) | M | - |
| SV-23 | Save slot screen | Custom | No save-slot UI part yet (1.7 Editor) | Missing | Save/Load screen part on the slot menu model, with thumbnails and play time | M | - |
| SV-24 | Save thumbnails | Custom | Header field `thumbnail`; capture not checked | Partial | Capture a small picture on save | S | - |
| SV-25 | Cloud saves | Cloud Save service | Sync hooks, no backend (1.7 Open) | Missing | Supabase storage backend over its web API (rule 19b) | M | - |
| SV-26 | Save encryption | Custom | Checksums only | Missing | Optional obfuscation with `DataPack` and a clear note it is not protection | S | - |
| SV-27 | Script API for saves | Custom | `save`, `load`, `exists`, `erase`, `label`, `play_time`, settings (`scripts/okay_api.json:294-302`) | Partial | No list of slots, checkpoints or per-key save from the unified API (`Save::SetInt` is C++ only) | S | - |
| SV-28 | Data assets (ScriptableObject) | Create asset from a script type, edit in Inspector | `Core/DataAsset` `.okaydata` key/value, read by scripts `data_num`, `data_str` | Partial | No typed schema per data kind, no list fields or references to other assets | M | - |
| SV-29 | Saving scenes and prefabs | Ctrl+S, prefab overrides | Scene text format, autosave, prefab variants | Done | - | - | Readable text |
| SV-30 | JSON utility | JsonUtility | `Core/Json` | Done | - | - | - |

**Unity pain points we can beat:**
- Unity has no save system at all; ours has slots, checkpoints, migrations and checksums. Finish the UI (SV-23) and cloud (SV-25).
- PlayerPrefs on Windows goes to the registry and cannot be inspected; ours is a file; add a viewer (SV-19).
- The Unity Localization package is heavy to set up; ours works with one table and plain keys. Keep it simple while adding asset tables (SV-6).
- Smart string mistakes show only at run time; our checker finds placeholder and plural errors at edit time (SV-12).

**Do first:**
1. **Localized assets (SV-6).** Asset table in `Core/LocTable` (key -> path per language), a `LocalizedAsset` field type used by `SpriteRenderer`, `AudioSource` and material textures; column view in the Localization window; build copies only used files. Test: switch language, the sprite and sound change; build ships both.
2. **Save slot screen part (SV-23, SV-24).** OkayUI part over the slot menu model in `Core/SaveFramework` with thumbnail, label, time, delete; captured thumbnail on save. Test: `save_framework` extended with thumbnail capture; part model test lists, saves and deletes.
3. **Finish one save system (SV-22).** Move remaining `SaveGame` callers to `SaveFramework`, delete the old header and `AutoSave` (its options become an autosave setting). Test: old `.okaygame` slots still load (`save_merge`).
4. **Language and save calls in the unified API (SV-8, SV-27).** "Language" area and extra "Save" entries in `scripts/okay_api.json`; regenerate bindings; wiki update. Test: OkayScript and Lua switch language and list slots.
5. **Prefs and saves viewer (SV-19).** Editor window that reads the game's prefs file and slot headers during and after Play. Test: model test reads a prefs file and a slot list.

## Testing  (feature map areas: 19.2, 33.1, 33.2, 33.3)

| # | Unity feature / option / workflow | What the developer does in Unity | OkayEngine today (file) | Status | Gap: what to build, concretely | Size | Better than Unity |
|---|---|---|---|---|---|---|---|
| TS-1 | Test Runner window | Window > General > Test Runner: tree, run all/one, results | None (33.1 "no test runner window") | Missing | Test Runner window: list project tests, run one/all/failed, results with time and log, click to source or object | M | - |
| TS-2 | Edit-mode tests | Tests that run without Play | `okayscript test` with `@test` (`okayscript/native/src/Test.hpp`); engine C++ tests in `tests/` | Partial | Game projects have no edit-mode test folder the editor runs; `@test` is for native modules, not VM game scripts | M | Same test syntax as the language |
| TS-3 | Play-mode tests | `[UnityTest]` coroutines that step frames | `Testing/PlayTest`: fixed-step frames, fake input, find by path, run until, log capture, event recorders; `okay-playtest` runner | Partial | Only C++; no game, sample or editor uses it (33.1); expose to OkayScript and visual scripts | M | Deterministic fixed-step frames and fake input built in |
| TS-4 | Test discovery and assemblies | Test assemblies, asmdef references | `OKAY_PLAYTEST_IN(suite, name)` registry, filters | Partial | A project `Tests/` folder found by the editor and CI (33.1 package 2) | M | No assembly setup |
| TS-5 | Assertions | NUnit `Assert`, `LogAssert.Expect` | `OKAY_EXPECT`, `CHECK`, `CHECK_NEAR`; undeclared error logs fail a play-test | Partial | Script-side asserts (`expect_eq`, `expect_near`, `expect_log`) for game tests | S | A stray error fails the test by default |
| TS-6 | Setup and teardown, fixtures | `[SetUp]`, `[TearDown]`, `[OneTimeSetUp]` | Not found in `TestRegistry` | Missing | Per-suite setup and teardown | S | - |
| TS-7 | Parameterised tests | `[TestCase]`, `[Values]` | Not found | Missing | Run one test over a list of values | S | - |
| TS-8 | Categories and filters | `[Category]`, filter by name | Name filters and excludes; ctest has no labels (19.2 Open) | Partial | Tags on tests and ctest labels by area | S | - |
| TS-9 | Timeouts | `[Timeout]` | ctest `TIMEOUT` on a few tests | Partial | Per-play-test frame and time limits | S | - |
| TS-10 | Run tests from the command line with results file | `-runTests -testResults results.xml` | `okay-playtest` writes JUnit XML; `ctest` | Done | - | - | - |
| TS-11 | Run in CI | Unity CI images | Full suite on main and nightly, ASan/UBSan job, precheck before push | Done | No TSan job for `net_races`; few tests on real Windows (19.2 Open) | M | - |
| TS-12 | Tests on a device / built player | Run on player (Android, iOS) | Export check runs a built game headless (`tests/export/verify.sh`) | Partial | Run project play-tests inside an exported player, report back | M | - |
| TS-13 | Scene validation | Not built in | `Testing/SceneValidator`, `Scene::Validate`, Problems panel, Build gate (33.2) | Done | CI step over every sample scene (33.2 Open) | S | Built in |
| TS-14 | Golden images and file comparison | Graphics Test Framework (package) | `Testing/Regression`, `GoldenImage` (33.3) | Partial | Only a cube, a mover world and UI covered; no GPU goldens | M | - |
| TS-15 | Performance tests | Performance Testing package | `okayscript bench`; OkayScript benchmark gate (rule 2b) | Partial | Engine frame-time budgets per scene in CI (33.3 package 4) | M | Benchmark gate on every compiler change |
| TS-16 | Code coverage | Code Coverage package with HTML report | Not found for engine, VM scripts or visual scripts | Missing | Line coverage for OkayScript VM scripts (count per line in the VM) and node coverage for visual scripts, shown in the editor and as a report; gcov build option for C++ | M | Visual-script node coverage is new |
| TS-17 | Input simulation in tests | Input System test fixture | Fake keyboard, mouse, touch in `PlayTest` | Done | Gamepad simulation | S | - |
| TS-18 | UI tests (click a button) | Custom | Not found as helpers | Missing | Find UI element by name, click, check text (33.1 package 4) | S | - |
| TS-19 | Networked tests | Multiplayer test helpers | C++ tests run two managers in one process (`script_net`) | Partial | Play-test helper for host plus client in one test (33.1 package 5) | M | - |
| TS-20 | Mock time | `Time` cannot be faked easily | Fixed-step frames in `PlayTest` | Done | - | - | Deterministic by default |
| TS-21 | Editor self-test | Not built in | `OkayEngine --selftest` | Done | - | - | - |
| TS-22 | Test result history | Not built in | Not found | Missing | Keep last runs in `.okay/tests/` and show new failures | S | - |
| TS-23 | Visual-script tests | Not in Unity | Not found | Missing | A "Test" graph kind with Expect nodes, run by the Test Runner | M | Unity has nothing for graphs |

**Unity pain points we can beat:**
- Unity play-mode tests are slow because they start Play mode each time; our `PlayTest` steps fixed frames headless. Keep tests fast and deterministic.
- Unity's test setup needs assembly definition files; ours should find a `Tests/` folder with no setup (TS-4).
- Visual scripting in Unity cannot be tested; give graphs a test kind (TS-23) and node coverage (TS-16).
- Coverage is a separate package and C# only; ours can cover OkayScript and graphs from the VM itself.

**Do first:**
1. **Test Runner window (TS-1, TS-4).** Editor window over `Testing/TestRegistry` and project `Tests/` folder; run in a child process, show pass/fail, time, log, click-through. Test: model test lists two sample tests, runs them, one fails with its message.
2. **Play-tests from OkayScript (TS-3, TS-5).** Script API `test.frames(n)`, `test.press(action)`, `test.expect(...)`, `test.wait_until(...)` over `PlayTest`; `@test` functions in game scripts found in `Tests/`; wiki page update (rule 5b). Test: a sample project test that walks a player into a trigger passes in CI.
3. **Coverage for scripts and graphs (TS-16).** Per-line hit counts in the OkayScript VM and per-node counts in the visual-script runner, behind a switch; report in the Test Runner and as a text file. Test: a script with one branch never run shows that line at 0 and the summary percent is exact.
4. **Sample scenes in CI (TS-13, TS-14).** CI step validates every scene in `examples/` and keeps a scene digest; three small 3D software-render goldens. Test: the new ctest fails when a sample scene has a missing asset.
5. **UI and network test helpers (TS-18, TS-19).** `PlayTest::Click("Start")`, `PlayTest::TextOf(...)`, and a two-peer helper. Test: a menu click loads a scene; host and client see each other's event.

## Totals

| Area | Rows | Done | Partial | Missing | Unverified |
|---|---|---|---|---|---|
| AS | 75 | 18 | 33 | 24 | 0 |
| BL | 50 | 19 | 21 | 6 | 4 |
| NT | 45 | 15 | 19 | 11 | 0 |
| SV | 30 | 14 | 8 | 7 | 1 |
| TS | 23 | 6 | 10 | 7 | 0 |
| All | 223 | 72 | 91 | 55 | 5 |

Note: a row counted Done still says what is missing when small (for example a test of the drawn window).
