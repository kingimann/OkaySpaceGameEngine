---
id: editor-ui-10
row: | editor-ui-10 | Editor at every UI scale: the start page's templates fit their rows and never run into their notes, Edit > Appearance grows with the UI scale and scrolls with a bar when taller than the window, the Game view's "..." button stays on screen, and the Script Editor's menu row is no longer cut | Editor: Edit > Appearance > UI scale 1.50x in a small window (about 1280 x 800); open Edit > Appearance, the Game tab, the Script Editor tab and File > New Project... | editor_layout, okayui_values, okayui_hierarchy and every okayui_* test on the branch; screenshots on Linux (Xvfb, 1280 x 800); not opened on Windows |
---
## Editor UI, round 10: the start page's templates, Edit > Appearance, the Game toolbar, the Script Editor

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped, in one style. Round 10 looked over the parts
round 9 did not reach (the start page, Edit > Appearance, the Scene and Game toolbars, Project Settings, the Asset Manager and the
Script Editor) and fixed five cramped spots (`docs/editor/editor_ui_audit.md`, batch 10, items 36 to 40). The editor has no separate
"Preferences" window: its settings are **Edit > Appearance** and **Edit > Project Settings...**, both looked at. **What moves at 1.00x:**
long template names push their note right, the template list is three rows tall in a short window, and a list taller than the window
(Edit > Appearance in an 800 px window) gets margins and a scroll bar. Everything else at 1.00x is where it was.

**Try it** (editor, `Tools\OkayEngine.exe`, any project). Set **Edit > Appearance > UI scale** to **1.50x** and make the editor window
small (about 1280 x 800, not maximised).

1. **New Project templates.** Open **File > New Project...** (the same form is on the "Open a project" page the editor shows when it
   starts with no project). Under **TEMPLATE** each row is taller than its text, with room above and below, and the dim note after the
   name starts in a straight column. Scroll the list to **Game kits**: "Third Person Shooter" and "Driving World (open-world cars)" no
   longer run into their notes; a long note ends in "..." and hovering the row shows all of it. The list shows at least three rows
   (it showed one or two). At 1.00x the short names' rows look as before.
2. **Edit > Appearance.** Open **Edit**, point at **Appearance**. The design cards are bigger with the UI scale, and each design's name
   sits inside its card (it ran over the bottom edge). The list is taller than the window, so it starts 8 px under the window's top,
   ends 8 px above its bottom and shows a thin scroll bar at its right; the wheel over it scrolls down to the options. There,
   "Corner roundness" has a clear gap before its slider, the accent dots are bigger, and **Light** is clear of the list's edge.
3. **Game toolbar.** Click the **Game** tab (the Game view is about 550 px wide here). The row shows **Device: off**, the screen
   (**Free Aspect**, without "Screen: " when it is narrow) and a **...** button. Click **...**: Capture mouse, Stats and Physics are
   there. Before, the two dropdowns filled the row and **...** was past the view's edge, so those switches could not be reached. A wide
   Game view (or 1.00x) looks as before.
4. **Script Editor.** Click the **Script Editor** tab in the bottom panel. Its menu row (**File Edit Go View Run Insert Help**) shows
   the words whole; before they were cut in half. At 1.00x, and in the separate Script Editor program, nothing moved.

**Checked:** `editor_layout` (new: the template row, the Appearance cards and option columns, the Game toolbar's dropdowns, the Script
Editor's rows), `okayui_values` (new: a sub-menu taller than the display: 12 px from the top and the bottom, its rows as wide as before,
its bar drawn in its own room, scrolled to its last row and picked, a widget scrolled out of the list not drawn above it; a short
sub-menu unchanged), `okayui_hierarchy` (updated to the new rule), every other `okayui_*` test (70 in all, 0 failures); no golden
picture changed. Before / after screenshots of the editor on Linux (Xvfb, OpenGL on Mesa) at 100% and 150% in a 1280 x 800 window.
**Not checked:** Windows, a real GPU, a real 150% display, the wheel by hand (the screenshots drive it with xdotool), the launcher's
Settings > Appearance page (it shares the code and passes no scale, so its sizes should not move; not photographed). **Still open:**
the OkayUI-screen Hierarchy (audit item 8), plain popups' fixed 6 px text inset (41), the Script Editor's other fixed sizes (42), the
long Appearance list at 150% (43).
