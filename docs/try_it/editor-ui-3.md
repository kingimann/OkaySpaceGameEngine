---
id: editor-ui-3
row: | editor-ui-3 | Editor at 125% and 150%: icon-only tabs, one empty-panel look, Build Settings, Timeline, Dialogue and Layer sized for the UI scale | Editor: Edit > Appearance > UI scale (or a 125% / 150% Windows display) | editor_layout tested on the branch; the editor compiled, not opened on Windows |
---
## Editor UI, batch 3: tabs, empty panels and bigger UI scales

From the editor UI audit (`docs/editor/editor_ui_audit.md`, items 9, 10, 7, 12 and part of 6). Most of it shows at a bigger UI
scale: a Windows display set to 125% or 150%, or **Edit > Appearance > UI scale**. At 1.00x on a 100% display the sizes are the
same as before, except the empty panels' new look.

**Try it** (editor, `Tools\OkayEngine.exe`, any project):

1. **Tabs that show their icon only.** Set **Edit > Appearance > UI scale** to **1.50x**. Make the bottom row narrow: drag the
   splitter between the Console / Problems / Project group and its neighbour until the tabs no longer fit.
   - Before: every title was cut ("Consol...", "Pr...").
   - Now: the tab with the longest title shows only its icon first; the others keep their whole titles. Narrower still, more tabs
     go to icons. No tab shows "..." any more. Hover an icon-only tab: its full name shows in a tooltip. Click it: it opens as before.
   - The tabs do not move when you click one (the chosen tab follows the same rule as the others).
2. **One look for empty panels.** With an empty scene, the Hierarchy shows "Empty scene" in the middle with a hint under it, as
   before. Now the same look is used in:
   - **Hierarchy** search with no match ("No objects match ..."),
   - **Scene Manager** with no scenes, or a filter with no match,
   - **Asset Manager** with nothing downloaded, or a search with no match,
   - **Behavior Tree > Problems** with none,
   - **Timeline** with no tracks (left list),
   - **Dialogue > Quests** with no quests, and a **Story State**'s variables when there are none.
   Each is a soft title, a centred hint wrapped to the panel's width, and in the Inspector's "Locked object is gone" the
   **Unlock Inspector** button under it.
3. **Collider Layer.** Add a **Box Collider 2D**. Its **Layer** dropdown is as wide as the longest layer name (never narrower than
   before), and grows at 1.50x instead of cutting the name.
4. **Build Settings at 1.50x.** **File > Build Settings**. The window, the page list on the left, the fields and the summary box
   grow with the text: "Automatic (best for the computer)" (Graphics), "22050 Hz (smaller, duller)" (Audio & Input) and "At the
   next scene load" (Game > Apply updates) are no longer cut. On a small screen the window stays inside the editor's window.
5. **Timeline at 1.50x.** **View > Timeline**: the rows are taller than the text (they were 26 pixels at every scale), and the
   track list and the right column are wider.
6. **Dialogue, Behavior Tree, Scene Manager, Navigation, Localization at 1.50x.** Their fields (condition and value boxes, the
   filter boxes, the name and value boxes of a Story State) grow with the text, and the Dialogue's value columns move right so a
   longer name no longer runs into its box.
7. Set **UI scale** back to **1.00x**: the sizes are as they were before this change.

**Checked:** `editor_layout` (the tab fitting, the empty-state line breaks and placement, and the scaled sizes; run on the branch).
The changed files compile with the editor's flags (`-fsyntax-only`). **Not checked:** the running editor (not built on this machine:
it was too loaded), screenshots, and Windows.
