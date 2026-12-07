---
id: fix-add-part
row: | fix-add-part | + Add Part adds the part you click (bug fix) | Editor: select an object, Inspector > + Add Part | Tested on the branch (okayui_port_addpart); not opened on Windows |
---
## + Add Part adds the part you click (bug fix)

**What was wrong** (owner, 2026-12-06: "add part doesnt work"): the **+ Add Part** list opened, but clicking a part did nothing.
The editor asked for a 680-pixel-wide list window. Our UI toolkit (OkayUI) ignored that size for this kind of pop-up, so the window
was only as wide as its title and search box. The list of parts sits to the right of the groups, so it got no width at all. The rows
were drawn, but no click could land on them. Two more problems were in the same place. The search box did not get the keys when the
list opened, so typing did nothing until you clicked in it. Rows scrolled out of view inside a pop-up list could still catch a click
meant for something drawn over them.

**Try it** (editor, `Tools\OkayEngine.exe`):

1. Open any scene, or **File > New Scene**, and select an object in the **Hierarchy** (for example a cube).
2. In the **Inspector**, click **+ Add Part** at the bottom. The Part browser opens **in the middle of the window, about 680 pixels
   wide**. Groups are on the left and that group's parts on the right.
3. Click **Physics** on the left, then click **Physics Body** on the right. The browser closes, and a **Physics Body** section is now
   in the Inspector.
4. Select another object and click **+ Add Part** again. Without clicking anywhere, type `rigid` and press **Enter**. The first
   match is added (Physics Body, or the 2D one if the object is 2D), and the browser closes.
5. The same browser opens from the Hierarchy: right-click an object > **Add Component...**. Clicking a row adds the part there too.
6. Optional, a list inside a pop-up: in a project with many folders, right-click a file in the **Project** panel > **Move to...**.
   Scroll the folder list down, then click the grey line "Pick a folder..." just above the list. **No folder is picked** (the line
   under the list still says "No folder picked yet."). Before the fix, a folder scrolled out of view under that line could be picked.

**Checked:** the test `okayui_port_addpart` (a headless copy of the browser drawn through the same UI code as the editor, with the
editor's settings) clicks a row, a group, types a search with Enter, and clicks above a scrolled list in a pop-up and in a modal.
Before the fix 9 of its checks failed; now all 28 pass. **Not checked:** the real editor on Windows (not opened there).
