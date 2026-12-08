---
id: editor-ui-20
row: | editor-ui-20 | Long form labels show whole (a wider label column where there is room, else the whole label on hover); long file paths in Items, Loot & Recipes are shortened in the middle; the top bar's Play buttons, Build and Layout no longer cover the menus or each other in a small window; a scrolling menu keeps room for its scroll bar | Editor: View > Simulator (Your devices); Items, Loot & Recipes; the top bar; File menu; Edit > Appearance > UI scale 1.50x | editor_layout and okayui tests built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 20: long labels you can read, a top bar that fits a small window

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style, and good at UI scale 1.50x. Round 20
(`docs/editor/editor_ui_audit.md`, batch 20, items 74, 75, 77 and 78) fixes labels cut with "..." and a top bar that piled up in a
small window.

**Try it.** Use the editor (`Tools\OkayEngine.exe`). Set **Edit > Appearance > UI scale 1.50x** (the steps say when to try 1.00x).

1. **Long labels in a form.** Open **View > Simulator**, pick a phone, open the side panel (the right-most toolbar button) and open
   **Your devices**. Scroll down. "Pixels per point / dp", "Top inset (portrait)" and "Bottom inset (portrait)" are written in full:
   the label column is a little wider in this panel (never more than half of it). Before: "Pixels per point /..." and "Bottom inset
   (po...". At 1.00x they are whole too.
2. **A label still too long.** Make the Simulator window (or the Inspector) narrow by dragging its edge, until a label ends in "...".
   Hold the mouse on that label: a tooltip shows the whole label (and the field's own help under it, when it has one). A label that
   fits shows no tooltip. Every form drawn in the Inspector's look does this (Inspector, Build Settings, Items, Simulator, ...).
3. **Long file paths.** Open **View > Editors & Tools > Items, Loot & Recipes** in a small editor window (about 960 x 720):
   the path line under the tabs is shortened in the middle ("C:/Users/.../Content/items.okayitems") and fits; hold the mouse on it to
   see the whole path. Before, it ran past the window's edge.
4. **Top bar in a small window.** Make the editor window about 960 x 720 (un-maximise it and drag a corner). The top bar shows File,
   Edit, GameObject, View, Plugins, Help, then the Play / Pause / Step buttons, Build, the Layout dropdown and "EDIT". Nothing is drawn
   over anything else. Before, the Play buttons covered "Plugins" and "Help", and the Layout dropdown covered Build. In a smaller window
   the readout keeps only the mode (the version and FPS are in the status bar at the bottom), the Play buttons get narrower, and Build
   shows only its icon (its tooltip still says Build Game). Maximised at 1.00x the bar looks exactly as before.
5. **File menu at 1.50x in an 800 px tall window.** Open **File**: the list scrolls, and its scroll bar now has its own room, so
   "Ctrl+Shift+S" no longer touches it.

**Checked:** see the audit's batch 20 for the exact test counts. Before / after screenshots on Linux (Xvfb, OpenGL on Mesa).
**Not checked:** Windows, a real GPU, a real 150% display. The tooltip on a cut label is checked by an OkayUI test, not photographed in
the editor (at 150% in the Simulator the wider column already shows the labels whole).
