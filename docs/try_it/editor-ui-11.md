---
id: editor-ui-11
row: | editor-ui-11 | Editor at every UI scale: right-click menus and small popups pad their text with the UI scale, the Script Editor's rail, sidebar, run toolbar, find bar, bottom panel and code text grow with it, and Edit > Appearance fits a short window as two sections | Editor: Edit > Appearance > UI scale 1.50x in a small window (about 1280 x 800); right-click in the Hierarchy, open the Script Editor tab (Edit > Replace..., Edit > Find in Files), open Edit > Appearance | editor_layout, okayui_compat and every okayui_* test on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 11: popup padding, the Script Editor's sizes, a shorter Edit > Appearance

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped, in one style. Round 11 fixed the three
items round 10 left open (`docs/editor/editor_ui_audit.md`, batch 11, items 41 to 43) and looked at the launcher's Settings page at
100%. **What moves at 1.00x:** only the Script Editor's find bar (Edit > Find / Replace: its Replace row ran into the Find row
and the code, see 2; it also moves in the separate Script Editor program, where it was cut too) and Edit > Appearance in a window too
short for the whole list (see 3). Everything else at 1.00x, and the rest of the separate Script Editor program, is where it was.

**Try it** (editor, `Tools\OkayEngine.exe`, any project with a script). Set **Edit > Appearance > UI scale** to **1.50x** and make the
editor window small (about 1280 x 800, not maximised).

1. **Right-click menus and small popups.** Right-click an object in the Hierarchy. The words start about 9 px in from the menu's left
   edge (they were 6 px at every scale), the same room the menu bar's lists give. The Game view's **...** list, the panel switcher
   (the arrow at the right of a tab strip) and dropdown lists have the same room. At 1.00x they are exactly as before (6 px).
2. **Script Editor.** Click the **Script Editor** tab in the bottom panel, then drag the line above the tabs up to give it room, and
   open a script from its file tree. The page buttons on the left, the tree's **+** and **...**, the sidebar, the **Run as / Run / Stop**
   buttons at the top right and the code text are half again as big as at 1.00x, so they match the rest of the editor. Open
   **Edit > Replace...**: the Find row and the Replace row each hold their field with room to spare; before, at 150% the two rows ran
   into each other and the code covered the Replace field (at 1.00x in the editor the Replace field touched the code too; the bar is
   now 6 px taller per row there). Open **Edit > Find in Files**: the panel at the bottom is at least 180 px and at most 360 px tall
   (120 and 240 before). If the code area is narrow, the **Run as** list at the top right is a little shorter instead of the whole
   toolbar disappearing. In the separate Script Editor program only the find bar moved (a few pixels taller, its rows apart).
3. **Edit > Appearance.** Open **Edit**, point at **Appearance**. In an 800 px window at 1.50x the list no longer runs past the window
   and scrolls: it shows two headers, **Design** and **Options**, one open at a time. **Design** shows all eleven designs, four to a
   row, each name inside its card. Click **Options**: the design cards fold away and the options (light or dark, accent, corners,
   UI scale, text size, shadows, reduce motion, Reset) show instead. In a tall window (or at 1.00x in a 1080 px window) the list is as
   before: the cards, a line, the options, no headers.
4. **Launcher Settings.** In the launcher (`OkaySpace.exe`), open **Settings > Appearance** at 100%: the design cards and the options
   look as in round 10 (it shares the code and passes no scale or room, so none of the above changes it).

**Checked:** `editor_layout` (new: the popup padding at five scales, the Script Editor's sizes at 1 and 1.5 and every quarter step,
the find bar's rows for the standalone program's fields and the editor's at four scales, the cards fitted to a height, when the
Appearance list needs sections), `okayui_compat` (new: `SetPopupPadding` moves a popup's rows in, a pushed `StyleVar_PopupPadding`
still wins, bad values turn it off), `okayui_script_ide_app` (its golden `script_ide_app_find_bar` regenerated: the find bar's
rows moved apart, see 2), every other `okayui_*` test (70 tests with `editor_layout`, 0 failures). Before / after screenshots of the editor on Linux (Xvfb, OpenGL on
Mesa) at 100% and 150%, and of the launcher's Settings > Appearance at 100%.
**Not checked:** Windows, a real GPU, a real 150% display, the Script Editor dialogs (New Script, Rename, Go to File) at 150% (sized with the scale, not photographed). **Still open:** the OkayUI-screen Hierarchy (audit item 8), the launcher Settings page's second scroll bar at 100% (44).
