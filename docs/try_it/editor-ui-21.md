---
id: editor-ui-21
row: | editor-ui-21 | A narrow Inspector or form puts each label above its box (one look, no labels after boxes); the top bar's language box never meets the Layout dropdown; Project panel at 150%: bigger tiles with names in line, side rows that fit, a toolbar that wraps in a narrow dock, an empty-folder message in the editor's one look | Editor: the Inspector in a small window; a project with languages (top bar); the Project panel; Edit > Appearance > UI scale 1.50x | editor_layout, project_layout and okayui tests on a first build; the last changes only syntax-checked (low disk); screenshots on Linux (Xvfb) in part; not opened on Windows |
---
## Editor UI, round 21: labels above boxes in a narrow form, the language box in the top bar, the Project panel at 150%

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style, and good at UI scale 1.50x; and the Project panel
should be fixed. Round 21 (`docs/editor/editor_ui_audit.md`, batch 21, items 79 to 84) does three things.

**Try it.** Use the editor (`Tools\OkayEngine.exe`). Set **Edit > Appearance > UI scale 1.50x** (the steps say when to try 1.00x).

1. **A narrow Inspector.** Make the editor window about 960 x 720 (un-maximise it and drag a corner) and select an object (the Cube of
   a new scene). The Inspector is about 300 px wide. Each label now sits on its own line above its box, and the box takes the whole
   width: "Tag" above "Untagged", "Layer" above "Default", "Position" above its three X / Y / Z boxes (which now show "0.50" instead of
   "0.5"). Check boxes keep their words after the box ("Static", "Lock"). Before, the labels came after the boxes ("Untagged  Tag",
   "0  0.5  0  Position"), unlike every wider form. Make the window wider (or set 1.00x): once there is room for the label column the
   Inspector looks exactly as before (labels on the left, boxes lined up). The same happens in any form drawn in the Inspector's look
   when it is narrow (Build Settings, Items, the Simulator's Your devices ...).
2. **The language box in the top bar.** Open a project that has languages (Window > Localization, add a language), so the top bar shows
   the preview-language box after Build ("EN"). Pick **Pseudo-localized** in it (the box then says "PSEUDO"). In a 1280 x 800 window the
   box sits after Build and the Layout dropdown starts after it; before, the Layout dropdown was drawn over it ("PSEU Default"). In a
   960 x 720 window the Layout dropdown shows only its arrow (hold the mouse on it: "Layout: Default"); the readout keeps "EDIT", the
   Play buttons are narrower and Build shows its icon, as round 20 did. Without languages nothing changes.
3. **The Project panel.** Open the Project tab (the bottom dock). At 1.50x:
   - Make the bottom dock taller (drag its top edge up), or pick **Layout > Tall** and widen its middle column. The tiles are 1.5 times
     their 100% size (Medium is 144 px), so a name under a tile shows as much as at 100%. A picture's tile (a .png) is now the same size
     as a folder's tile, and all the names under a row of tiles are on one line (before, a picture's name sat lower).
   - In the default dock the panel is short: the tiles shrink so one row of tiles with their names fits (as at 100%).
   - The folder tree keeps at least 210 px at 1.50x (140 px at 1.00x). In a narrow tree "All Textures 8" is cut to "All Tex... 8"
     instead of the words running under the count; hold the mouse on it to read it whole.
   - **Layout > Tall** in a 1280 x 800 window gives the Project panel a narrow column. Its toolbar no longer runs off the panel with the
     type filter cut to "A": it keeps [+], the view button, "..." and the search box (on a second row). Import and the type filter
     ("Show") are in "...". Import is also on the right-click menu (Import New Asset...).
   - Open the folder **Empty Folder** (make one: right-click > Create > Folder). The panel shows "This folder is empty" and a hint,
     wrapped to the panel and placed as the Hierarchy's "Empty scene" message is. Before, the hint was one long line that ran off the
     panel's edge.
   - Select a file in a deep folder: the path line in the strip at the bottom is shortened in the middle when it is too long, and shows
     whole when you hold the mouse on it.
   - List view (the list button) at 1.50x: the Type, Size and Date columns are 1.5 times wider, so "Date" and the dates are not cut.
   At 1.00x the panel looks as before, except the picture tiles (same size as the others now) and the empty-folder message (the one
   look).

**Checked:** see the audit's batch 21 for the exact test counts. Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) of steps 1
and 2 (1280 x 800). **Not yet built or photographed** (the build machine ran short of disk): step 2 at 960 x 720 (the Layout arrow and
the dot-only readout), and step 3's final form (the compact toolbar, the 40 px least tile, the panel's spacing kept at its 100% size).
**Not checked:** Windows, a real GPU, a real 150% display. Dragging files onto a folder tile and the right-click menus were looked at in
the code only (they share the editor's menu and drop look and did not change).
