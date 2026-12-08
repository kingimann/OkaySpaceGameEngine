---
id: editor-ui-19
row: | editor-ui-19 | The last editor forms in the Inspector's one look (Build Settings Game, Advanced, Server and the settings at the end of the older pages; Modeling tool pages; Animation clip settings; Sprite Editor); long check box words no longer cut in a form; the Animation toolbar wraps instead of hiding buttons under Apply to Character; the Loot table scrolls sideways in a small window; the Simulator toolbar wraps | Editor: File > Build Settings; Modeling; Animation; Sprite Editor; Items, Loot & Recipes; View > Simulator; Game view "..." menu; Edit > Appearance > UI scale 1.50x | editor_layout built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 19: the last forms in the one look, a Loot table that fits a small window

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style. Round 19 (`docs/editor/editor_ui_audit.md`, batch
19, items 71 to 73) finishes the form sweep: the forms that still had each label after its box now put it in a column on the left,
as the Inspector does.

**Try it.** Use the editor (`Tools\OkayEngine.exe`). Try each step at **Edit > Appearance > UI scale 1.00x** and again at **1.50x**.
Close a window first if you opened it before: a window you have sized keeps its saved size.

1. **Build Settings.** Open **File > Build Settings** and pick **Game**, **Advanced**, **Graphics**, **Audio & Input** and **Output**.
   Every label is in the left column, every box starts at the same place. Check boxes whose words are a sentence ("Also create a .zip
   next to the folder", "Pick quality for this PC on first run") show their box in the box column and their words after it, whole
   (before, in round 18's form, they were cut with "..."). At 1.50x "Reset page to defaults" is whole at the page's top right
   (before: "Reset page to defa"). Pick the **Server** platform: the Server page has the same look ("Runs on" in the column).
2. **Modeling.** Select a cube, open **Modeling** and pick **Change the shape**, **Bend and cut**, **Effects**, **Make shapes**, **Fix
   the surface**, **Bring in a model**: labelled fields have their label on the left. On **Add shapes** the pictures on the tiles are
   bigger at 1.50x. The **Easy** and **Step by step** pages are unchanged.
3. **Animation.** Select a Character (GameObject menu, or any example with a player) and open the **Animation** window. In the right
   column, **Keys** (Time, Ease) and **Clip** (Loop, Easing, Length, Speed, Play on start) have their labels on the left. For an
   imported model with clips: Clip, Loop, Auto-play on start, Speed, Preview in Scene view and Rename are in the same look, and the
   buttons after Rename wrap at the window's edge instead of running past it.
   The toolbar at the top (record, play, time, fps, Snap, key, curves, onion skin, Built-in...) goes on to a second row when the
   window is too narrow, and **Apply to Character** sits at the right on its own row. Before, at 100% and at 1.50x in the default
   layout, Apply to Character was drawn over the fps box and the buttons after Snap could not be reached.
4. **Sprite Editor.** "Zoom" and "Name" are written before their boxes; the Zoom and Save rows wrap in a narrow window.
5. **Items, Loot & Recipes, small window.** Make the editor window small (about 960 x 720) at 1.50x and open the **Loot Tables** tab:
   the table list on the left is narrower (at most 30% of the window), and the entry table keeps the **Item** column readable and
   scrolls sideways (Shift + mouse wheel, or the bar under it) instead of squeezing Item to a sliver. "how many times the table is
   picked" and "The game rolls this same table." go to the next line when they do not fit.
6. **Simulator.** **View > Simulator** at 1.50x, then drag the Simulator window narrower: the toolbar's buttons wrap to a second
   row instead of running past the window's edge. The Zoom box ("Fit") is wider at 1.50x.
7. **Game view device menu.** In the Game view pick a device, then the **"..."** button, and open **Your devices**: the form fits the
   menu. The Zoom box ("Fit", "Physical") is wider at 1.50x.

For screenshots (developer settings): `OKAY_UI_BUILD=1 OKAY_UI_BUILDSEC=<page>` with `OKAY_UI_BUILDSCROLL=0..1` (now on every page),
`OKAY_UI_SIM=yours=1;menu=1` with `OKAY_UI_PANEL=Game` (now opens the Game view's menu, not the Simulator window),
`OKAY_UI_PANEL=Modeling` with `OKAY_UI_MODELPAGE=<page>`.

**Checked:** see the audit's batch 19 for the exact test counts. Before / after screenshots on Linux (Xvfb, OpenGL on Mesa).
**Not checked:** Windows, a real GPU, a real 150% display.
