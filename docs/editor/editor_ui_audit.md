# Editor UI audit (2026-12-06)

> **What this is:** a list of concrete problems in how the editor looks and feels, each with its file and line, what was fixed and what is
> left. Owner request (2026-12-06): "focus an agent on improving the UI of the editor." Small, testable fixes, not a redesign.
>
> **Status:** batches 1, 2 and 3 fixed (below); item 6 is partly done, item 8 and part of 12 are open.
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

## Batch 3: fixed on `claude2/editor-ui-3`

| # | Where | Problem | Fix | Test |
|---|---|---|---|---|
| 9 | Dock tab strips: `okayui/src/OkayUIDock.cpp` `BuildTabs` and the tab drawing, `okayui/include/okay/UI/OkayUIDock.hpp` (`SetDockTabIcons`, `DockTabInfo::iconOnly`), `editor/main.cpp` (the `DockSpace` call) | At 125% and 150% in a narrow strip every tab title was cut ("Consol...", "Pr..."): the strip shrank every tab by the same factor. | New pure rule `OkayUI::tabfit::FitTabs` (`okayui/include/okay/UI/OkayUITabFit.hpp`): when the whole titles do not fit, tabs drop their title one at a time, the one that gives back the most room first, until the strip fits; the rest keep whole titles. A tab without a title is as narrow as its icon and close box allow and shows its full name in a tooltip. The editor turns this on (`SetDockTabIcons(true)`, it draws the icons); other OkayUI hosts keep the old "..." rule. The chosen tab is not preferred, so clicking a tab never moves the strip. If even icons do not fit, all tabs shrink by one factor as before. | `editor_layout`: nothing changes when the titles fit; the longest title goes first; the others stay whole; icons only then shrink to the room exactly; ties go to the right; hidden tabs and short titles are left alone; empty input |
| 10 | Empty panels: `editor/EditorWidgets.cpp` `oked::EmptyState` (new, shared), used in `editor/main.cpp` (Hierarchy empty scene and no search match, Modeling "No mesh selected", Inspector "Nothing selected" and "Locked object is gone"), `editor/SceneManagerPanel.cpp` (no scenes, no match), `editor/AssetManagerWindow.cpp` (nothing downloaded, no match), `editor/BehaviorTreeWindow.cpp` (Problems tab), `editor/TimelineWindow.cpp` (no tracks), `editor/DialogueWindow.cpp` (no quests, no story variables) | Three looks for "nothing here": the centred `EmptyState` (main.cpp only, with hard-coded greys that ignore the theme), grey text in the top-left corner, and grey text with hand-made line breaks (Timeline). | One helper for every file: a title in the theme's text colour (softened), a hint in the theme's dim colour wrapped to the width and centred line by line, an optional button (the Inspector's Unlock Inspector uses it), an optional drawn mark. `EmptyState_Fill` puts the block a third of the way down a panel (never off its bottom); without it the block starts where the list is (Timeline, Dialogue, Story State have more under the list). The line breaks and the place are `okay::edlayout::WrapWords` and `EmptyStateTop` (`editor/EditorLayoutMath.hpp`). Not changed: the **Plugins** menu's "No plugins yet" (it is a menu, not a panel; a centred block does not belong in a menu), dropdown lists ("No .okaydialog files ...") and short notes inside a section ("No warnings.", "No UVs yet ..."), which stay one grey line. | `editor_layout`: wrapping keeps every word, keeps lines within the width, gives a long word its own line, honours a line break, ignores extra spaces; the block sits a third down, pulled up to fit, at the top when it does not fit or is not filling; centring |
| 7 | `editor/main.cpp` `ColliderLayerField` | The collider Layer dropdown was a fixed 160 px; long layer names were cut at 150%. | As wide as the longest of the 32 layer names needs (`FitComboWidth`, the editor's combo rule), never under 160 px times the UI scale, never past the panel. | none of its own (drawing code); `ScalePx` in `editor_layout` |
| 12 | Build Settings, Animator, Timeline, Modeling, Visual Script at 150% (read from the code; see the list below) | Fixed sizes that do not grow with the text; details below. | Build Settings: the window (980 x 760, kept inside the editor's window), the page list (200), every field width (`SetNextItemWidth`), the text boxes (`bsw::Text`), the summary box and its footer room, the Android log and the report's tables grow with the UI scale (`oked::UiPx`). Timeline: row height, ruler, padding, track list and right column (`ScaleSizes`), and its field widths. Animator and Modeling (Easy): their field widths. | `editor_layout`: `ScalePx` (100% unchanged, whole pixels, automatic and negative sizes untouched) |
| 6 (part) | The places in item 12, then `editor/DialogueWindow.cpp` (fields, `TextEdit` widths, `SameLine` columns), `BehaviorTreeWindow.cpp`, `SceneManagerPanel.cpp`, `NavigationWindow.cpp`, `LocalizationWindow.cpp` (46 fields) | About 80 of the fixed widths and sizes in those windows (45 in the Build Settings window in `main.cpp`, 12 in `BuildSettingsWindow.cpp` and `AndroidBuildPage.cpp`, 8 Animator, 2 Modeling, 10 Timeline, plus the Build Settings window size and footer). | `oked::UiPx(px)` (`editor/EditorWidgets.hpp`, maths `okay::edlayout::ScalePx`): the 100% size times the UI scale, whole pixels. At 100% the numbers are the same. | `editor_layout` |

### Item 12: what the code shows at 150%

- **Build Settings** (`editor/main.cpp` ~11948-12940, `editor/BuildSettingsWindow.cpp`, `editor/AndroidBuildPage.cpp`): 45 fixed
  field widths, a 200 px page list, a 140 px summary box and a 980 x 760 window. The text is 1.5 times wider, so at 150% these
  dropdowns were cut: "Automatic (best for the computer)" (300 px), "22050 Hz (smaller, duller)" (260 px), "At the next scene load"
  (220 px), and the long hints in the 420 px text boxes ("64 hex characters ..."). **Fixed** (above).
- **Timeline** (`editor/TimelineWindow.cpp`): rows 26 px and a 22 px ruler at every scale, so at 150% a row (24 px for the name) was
  shorter than a line of text (about 29 px with padding); the 268 px track list cut "Animation: <object>" names. **Fixed** (above).
  Left: the track list's row height and the grid's row height are drawn separately (`Selectable` with spacing on the left,
  `kRowH` on the right); worth checking in a picture that they line up at every scale.
- **Animator** (`editor/AnimatorWindow.cpp`): side-panel fields 110-170 px (**fixed**, above). Open: the graph's state boxes are
  190 x 52 graph units with the title at y 7 and the second line at y 27; their text follows the UI's font size, so at 150% the
  two lines touch (title about 20 px from y 7). A fix moves the second line by the font size, or sizes the boxes with the scale;
  it changes where saved graphs' boxes sit next to each other, so it needs a picture check first.
- **Modeling** (`editor/main.cpp` `DrawModeling` ~21556, `editor/ModelingEasyUi.cpp`): the page list and search box already follow
  the UI scale (batch 2); the Easy page's two fixed fields (220, 260) now do too. Open: the remaining fixed widths in the
  Modeling pages in `main.cpp` (part of item 6).
- **Visual Script** (`shared/VisualScriptApp*.cpp`, drawn inside the editor by `editor/VisualScriptAppHost.cpp`): its bars and rows
  are sized from the text's line height (`GetTextLineHeight() + 8`, `+ 16`), so they grow with the text. Nothing clear to fix from
  the code; its first window size (1180 x 760) is only the first size.

## Batch 4: on `claude2/editor-ui-4`

| # | Where | Problem | Fix | Test |
|---|---|---|---|---|
| 13 | `okayui/tests/test_okayui_port_console.cpp`, `test_okayui_port_scenemanager.cpp`, `test_okayui_port_android.cpp`, `okayui/CMakeLists.txt` | Batch 3's `oked::UiPx` (in `editor/EditorWidgets.cpp`) reads `g_uiScaleAll`, which only `main.cpp` defines. The three port tests link `EditorWidgets.cpp` (or, for Android, use `UiPx` without linking it) and do not have `main.cpp`, so they would stop linking (`nm` on `EditorWidgets.o` shows `U oked::g_uiScaleAll`). | Each test defines `g_uiScaleAll = 1.0f` beside its other stand-ins for `main.cpp`; the Android test also links `EditorWidgets.cpp`. At 1.0 the sizes are the old ones, so the pictures (goldens) do not change. | the three tests themselves (compiled here, not linked: the UI library was not built on this machine; CI links and runs them) |

## Open: found, not fixed yet

| # | Where | Problem | Size |
|---|---|---|---|
| 6 | `editor/*.cpp`, 476 places (`SetNextItemWidth(<number>)`), 115 buttons with a fixed `ImVec2(<number>, ...)` size. Batch 3 did about 130 of them with `oked::UiPx`: Build Settings, Timeline, Animator, Modeling Easy (about 80), then Dialogue (31 fields, its text boxes and 5 column offsets), Behavior Tree (7), Scene Manager (4), Navigation (2) and Localization (2). Left: about 300 in `main.cpp` and about 70 in other files (ContentEditors, GuidedPanel, DeviceEmulator, UIGalleryWindow, AutomationPanel, LevelTools ...). | Fixed pixel widths that do not follow the UI scale. Only a handful multiply by `g_uiScale`. At 150% many fields and buttons are narrower than their text. One fix for all is possible in OkayUI (scale fixed widths by the editor's scale), but that changes every panel at once and needs picture checks first. | Large |
| 12a | `editor/AnimatorWindow.cpp` state boxes (`kNodeW` 190, `kNodeH` 52, text at y 7 and y 27, ~858-868) | At 150% the state's name and its second line touch: the text grows with the UI, the box and the line positions do not. Needs a picture check (moving lines or growing boxes changes saved graphs' spacing). | Small |
| 12b | `editor/TimelineWindow.cpp` `DrawTracks` | The track list's rows (a `Selectable` plus item spacing) and the grid's rows (`kRowH`) are sized separately; check in a picture that they line up at 100%, 125% and 150%. | Small |
| 8 | `okayui/screens/OkayUIEditorPanels.cpp` `DrawHierarchy` (~1402) | The OkayUI screen version of the Hierarchy indents children a fixed 22 px and draws its marks at 100% (`HierRowMetrics{}`). The editor does not draw this version today (it draws `editor/main.cpp` `DrawHierarchy`), so nothing is visible. | Small |

## How to try

Batch 1: `docs/try_it/editor-ui-1.md`. Batch 2: `docs/try_it/editor-ui-2.md`. Batch 3: `docs/try_it/editor-ui-3.md`.
