# Editor UI audit (2026-12-06)

> **What this is:** a list of concrete problems in how the editor looks and feels, each with its file and line, what was fixed and what is
> left. Owner request (2026-12-06): "focus an agent on improving the UI of the editor." Small, testable fixes, not a redesign.
>
> **Status:** batches 1 and 2 fixed (below); the rest is open.
>
> **How it was done:** by reading the code (`editor/`, `okayui/`, `shared/`) and the earlier screenshot audits (`docs/ui/own_ui_toolkit.md`
> sections 39 and 42, round 10, which looked at the running editor at 100%, 125% and 150%). **No new screenshots were taken this time.**
> The editor build did not finish on the shared machine (about 800 build steps at two jobs with a load of 10). So each line below is from
> the code, or from round 10's pictures where it says so. Line numbers are on `main` at 647b75503 plus this branch.

## Batch 1: fixed on `claude2/editor-ui-1`

| # | Where | Problem | Fix | Test |
|---|---|---|---|---|
| 1 | Hierarchy rows, `editor/main.cpp` `HierComponentBadges`, `HierEye`, `HierLock` (~13930-13970), `editor/ProblemsPanel.cpp` `DrawObjectDiagMarker` | At 125% and 150% the eye, the padlock, the component letters (S, L, R, C, A, P) and the red/amber problems dot stayed at 100% size, and their click zones stayed 20 px, beside names drawn 1.5 times bigger (round 10 picture). The problems dot sat at a fixed 48 px from the edge. | One copy of the drawing code, shared with the OkayUI screen version (`shared/HierarchyPanelModel.hpp` `HierMetrics`, `HierDrawEye`, `HierDrawLock`, `HierDrawBadges`, `HierDrawDiag`). Every size and zone follows the UI scale (the display's times Edit > Appearance > UI scale, `g_uiScaleAll`) and is a whole number of pixels. At 100% it is exactly what it was. | `editor_layout`: sizes at 100% are the old ones; at 1.0, 1.25, 1.5 and 2.0 each mark stays inside its own click zone and they do not overlap |
| 2 | Hierarchy, "C" letter, `editor/main.cpp` `HierComponentBadges` | The "C" (collider) letter only counted 2D colliders. A 3D object with a collider showed no "C". | Any collider counts: `BoxCollider2D`, `CircleCollider2D` or `Collider3D`. | none of its own (drawing code). Visible in the editor. |
| 3 | Inspector top row, `editor/main.cpp` `DrawInspector` (~23530) | "Lock Inspector" and "Technical names" were drawn as fields of the Inspector's label column. So their labels were cut to the column ("Show technic...") with half the panel empty beside them, and the second was pushed onto a line of its own (round 10 picture at 150%). | The two toggles are drawn without the label column. "Technical names" sits beside "Lock Inspector" when both fit, else on the next line (`oked::SameLineIfFits`). | none of its own (drawing code). The label column rules are covered by the `okayui_*` tests. |
| 4 | Default layout, `editor/main.cpp` `BuildLayoutPreset` (Default) | The bottom row (Console, Problems, Project) was always 22% of the height. At 1280 x 800 and 125% or 150%, once the Console's search box took a row of its own, no log line was left (round 10). | `okay::edlayout::DefaultBottomRatio` (`editor/EditorLayoutMath.hpp`): 22%, or enough for about 7 rows at the current size, up to 42% of the height. At 100% the layout is unchanged. | `editor_layout`: 100% unchanged, 125% and 150% get 7 rows, capped on a short window, unchanged on a tall one, safe before the size is known |
| 5 | Add Part browser, `editor/main.cpp` (~35606, ~35691, ~36140) | 680 x 400 px, rows 24 px tall and a 210 px group list at every UI scale. At 150% the group names ("Items, Stats & Quests") ran into the counts. The counts sat at a fixed spot, so a 3-digit count was cut. | Width, height and row height follow the UI scale. The group list is as wide as its longest name plus a count needs. The counts are right-aligned by their own width. | none of its own (drawing code). Clicking in the browser is covered by `okayui_port_addpart` (PR #1622). |

## Batch 2: fixed on `claude2/editor-ui-2`

| # | Where | Problem | Fix | Test |
|---|---|---|---|---|
| 11 | `editor/main.cpp`: tab icons and tab padding (`TabIconPx`, `TabIconInset`, `TabPadX` ~4741), the Layout save box (~5111), the panel list rows (`PanelListRow` ~5138), a collapsed panel's restore width (~5264), the side tab strip (`SideStripWidth`, `DrawSideTabStrip` ~5459), the panel switcher (~5567), the Modeling window's page list and search box (~21631), the Inspector's spacing (`ComputeInspectorMetrics` ~23513), a Scene view box (~42114); `editor/OkayPanels.cpp` `PanelWindow` first size (~45) | These used `g_uiScale`, the display's scale only. Edit > Appearance > UI scale grows the fonts and the style (`ApplyTheme`) but not these, so with that slider the tab icons, the side strip, the Inspector's spacing and these widths stayed at 100%. | They use `g_uiScaleAll` (the display's scale times the slider), set in `ApplyTheme`. With the slider at 1.00x nothing changes. `g_uiScale` is now only read where `ApplyTheme` works out the scale. | none of its own (drawing code). Compile-checked. |

## Open: found, not fixed yet

| # | Where | Problem | Size |
|---|---|---|---|
| 6 | `editor/*.cpp`, 476 places (`SetNextItemWidth(<number>)`), 115 buttons with a fixed `ImVec2(<number>, ...)` size | Fixed pixel widths that do not follow the UI scale. Only a handful multiply by `g_uiScale`. At 150% many fields and buttons are narrower than their text. One fix for all is possible in OkayUI (scale fixed widths by the editor's scale), but that changes every panel at once and needs picture checks first. | Large |
| 7 | `editor/main.cpp` `ColliderLayerField` (~23497) | The collider's Layer dropdown is a fixed 160 px. Long layer names are cut at 150%. | Small (part of 6) |
| 8 | `okayui/screens/OkayUIEditorPanels.cpp` `DrawHierarchy` (~1402) | The OkayUI screen version of the Hierarchy indents children a fixed 22 px and draws its marks at 100% (`HierRowMetrics{}`). The editor does not draw this version today (it draws `editor/main.cpp` `DrawHierarchy`), so nothing is visible. | Small |
| 9 | Dock tabs at 125% and 150% in the default 1280 x 800 window (round 10) | Tab titles are cut ("Consol...", "Pr..."). This is the intended cut for narrow panels. A tab could show its icon only when its title would be cut below 3 letters. | Medium |
| 10 | Empty panels: `editor/*.cpp`, 53 places with a bare `TextDisabled("No ...")` at the top left (for example `AssetManagerWindow.cpp:302`, `BehaviorTreeWindow.cpp:1526`, `PluginsWindow.cpp:464`) | Most say what to do next, but they are styled three ways: the centred `EmptyState` (only 4 users in `main.cpp`), grey text at the top left, or grey text with a manual line break. One empty-state style used in a panel's main list (Plugins, Scene Manager, Timeline, Dialogue) would read better. | Medium |
| 12 | The editor at 150% with a project open (round 10 only checked `examples/lighting`) | Not looked at: the Build Settings window, the Animator, the Timeline, the Modeling window and the Visual Script window at 150%. They have many fixed widths (item 6). | Audit |

## How to try

Batch 1: `docs/try_it/editor-ui-1.md`. Batch 2: `docs/try_it/editor-ui-2.md`.
