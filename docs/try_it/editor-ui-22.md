---
id: editor-ui-22
row: | editor-ui-22 | Project panel in a narrow or short dock at 150%: the folder buttons row fits (Back / Forward move into the list, "Assets" is shortened), a panel too narrow for two columns shows the one-column list, a tile always shows its name (two lines when there is room), the list drops columns it has no room for, and a dock strip too narrow for its tabs keeps the chosen tab's name | Editor: Layout > Tall; the Project panel; Edit > Appearance > UI scale 1.50x | editor_layout, project_layout and okayui tests pass; before / after screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 22: the Project panel in a narrow or short dock

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style, and good at UI scale 1.50x. Round 22
(`docs/editor/editor_ui_audit.md`, batch 22, items 86 to 91) fixes the Project panel where it has little room.

**Try it.** Use the editor (`Tools\OkayEngine.exe`) with a project open. Set **Edit > Appearance > UI scale 1.50x**.

1. **The Tall layout.** Make the editor window about 1280 x 800 and pick **Layout > Tall** (the dropdown in the top bar). The Project
   panel is the bottom of the middle column, about 230 px wide.
   - **The panel's tab** says "Proje..." (hold the mouse on it for "Project"). Before, the strip had no room for its tabs' icons and
     showed only a close cross. Console and Problems are in the list under the arrow at the strip's right end.
   - **The folder buttons row** shows [^] [Assets] [v] and fits. Back and Forward are now in the [v] list (with Favourites and
     Recent). Before, the row [<] [>] [^] [Assets] [v] ran past the panel's edge and "Assets" was cut. Open a folder (double-click
     **Audio** in the list): the row shows [^] [A...] [v] / Audio; hold the mouse on "A..." to read "Assets".
   - **One list, no narrow tree.** The panel is too narrow for the folder tree beside the files, so it shows the one-column list
     (folders open in place with their arrows) instead of a 90 px tree whose rows showed only "... 8". The list shows only the names
     (no Type, Size or Date columns squeezed into 30 px each); a long name ends in "..." and shows whole on hover. The view button is
     greyed; hold the mouse on it to read why. **View options (...) > Layout** still says Two columns, with the note "Too narrow for
     two: one list until wider". Drag the column wider (or set 1.00x in a wider window): the tree and the tiles come back by
     themselves.
2. **The default layout in a 1280 x 800 window.** Pick **Layout > Default**. The Project panel is short (about 70 px for the files).
   Every tile now shows its name under it ("Audio", "Empty F..."); the tiles are a little smaller to make room. Before, the tiles had
   no name at all (it was below the panel's edge).
3. **Two-line names.** Make the bottom dock taller (drag its top edge up) until a whole row of tiles fits with room to spare. Long
   names now use two lines before "..." ("Levels and Worlds / With A Long..."); every tile keeps the same height, so the rows stay
   even. Make the dock shorter again: the names go back to one line.
4. **At 1.00x** the panel in a wide, short dock looks as before. What changes on purpose: two-line names when the dock is tall enough,
   a list too narrow for its columns drops them, and a panel narrower than about 350 px shows the one-column list.

**Checked:** see the audit's batch 22 for the exact test counts and the screenshots (Linux, Xvfb, OpenGL on Mesa).
**Not checked:** Windows, a real GPU, a real 150% display.
