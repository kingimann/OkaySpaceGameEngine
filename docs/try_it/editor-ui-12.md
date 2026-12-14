---
id: editor-ui-12
row: | editor-ui-12 | Editor at every UI scale: the launcher's Settings pages have one scroll bar, the Script Editor's dialogs (New Script, Rename, Go to File, Quick Reference) fit at 150% and View > Window > Float Window gives it a usable size, the Sprite Editor opens big enough with rows that wrap, and the Visual Script editor grows with the UI scale | Launcher: Settings at 100%. Editor: Edit > Appearance > UI scale 1.50x in a small window (about 1280 x 800); Script Editor tab, its View > Window > Float Window, File > New Script, Rename, Go to File; Sprite Editor; a Visual Script | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 12: one scroll bar in the launcher's Settings, the Script Editor's dialogs, Sprite Editor, Visual Script

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped, in one style. Round 12 fixed the item
round 11 left open (44) and three new ones found by looking at windows earlier rounds had not photographed
(`docs/editor/editor_ui_audit.md`, batch 12, items 44 to 47). **What moves at 1.00x:** the launcher Settings footer's line is about
10 px longer (no outer scroll bar takes the room any more); the Script Editor's Rename buttons sit 12 px above the box's bottom (they
were about 3 px); a Go to File list can show one row fewer so it stays inside its box; the Sprite Editor first opens bigger, its rows
wrap and its colour box is one field wide. The Visual Script editor, New Script, the close prompt and Quick Reference are as before at
1.00x.

**Try it.**

1. **Launcher Settings** (`OkaySpace.exe`, UI at 100%, the window at its first size). Open **Settings**, then **Appearance**, **Play**
   and **Behavior**. Each page has one scroll bar, the settings list's own. Before, a second one showed at the window's right edge and
   the "Settings" title moved up a little with the mouse wheel. The line and the version text at the bottom are where they were.
2. **Script Editor dialogs** (editor, `Tools\OkayEngine.exe`, any project with a script). Set **Edit > Appearance > UI scale** to
   **1.50x**, make the editor window small (about 1280 x 800). Click the **Script Editor** tab, then in its own menu **View > Window > Float Window**: the
   Script Editor now floats in the middle of the editor at about 790 x 620 (before it was a tiny 320 x 240 window). Open **File >
   New Script**: every row, the name box, the language list and the **Create** / **Cancel** buttons are inside the box with room
   round them (before, the last row and the buttons were cut). Open a script, put the cursor on a name and press **F2** (Rename Symbol): the
   buttons keep room under them. Open **Go to File** (Ctrl+Shift+N): the list stays inside its box and each name is centred in its row.
   **Help > C# Quick Reference** fits its box too.
3. **Sprite Editor** (any UI scale). Open the **Sprite Editor** (**View > Editors & Tools > Sprite Editor**). It first opens at about 720 x 620
   (1080 x 930 at 1.50x) instead of 320 x 240, so the tools, the palette, Mirror X / Mirror Y, the canvas and the Save row are all in
   view. Make the window narrow: the buttons that do not fit go on the next line instead of running off the edge. (If you have opened
   it before, it keeps the size you left it at; drag it bigger to see the same.)
4. **Visual Script** (UI scale 1.50x). Open a Visual Script. The menu row, the tabs and the status line are tall enough for their
   text (before they were cut in half), and the side lists, the bars and the nodes on the canvas are half again as big, so node titles
   fit. At 1.00x it looks exactly as before.

For screenshots (a developer setting): `OKAY_UI_PANEL="Sprite Editor,UI Theme"` opens those panels by name at start;
`OKAY_UI_IDE_POPUP=quickref` opens the Script Editor's Quick Reference.

**Checked:** `editor_layout` (new: the dialog box at 100% is the old one, its margins and padding at 150%, a small window, bad numbers;
New Script's height at 100% is the old 300 / 340 and at 150% and 200% holds every row; rows that wrap), `okayui_script_ide_app` (golden
`script_ide_app_rename` regenerated: Rename's buttons moved up, see 2), every other `okayui_*` test (70 tests with `editor_layout`,
0 failures). Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%.
**Not checked:** Windows, a real GPU, a real 150% display, the Visual Script editor's dialogs at 150% (left at their 100% sizes), the
Animator at 150%. **Still open:** the OkayUI-screen Hierarchy (audit item 8).
