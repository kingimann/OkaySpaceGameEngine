---
id: editor-ui-7
row: | editor-ui-7 | Editor at 150%: the Inspector's colour row never cuts its numbers; section headings are bigger than the text again; spacers, list boxes, the Console's rows, the start page's recent projects and the built-in file browser grow with the UI scale | Editor: Edit > Appearance > UI scale 1.50x, then the Inspector (select the Cube), the Build window, the Console | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 7: the colour row, and the last fixed spacers

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped. Round 7 fixes what round 6 left open
(`docs/editor/editor_ui_audit.md`, batch 7): the Inspector's colour row cut its numbers at 1.50x, and about a hundred fixed gaps
and list-box sizes stayed at their 100% size. At **1.00x nothing moves** (checked with before / after pictures and the OkayUI
golden pictures).

**Try it** (editor, `Tools\OkayEngine.exe`, any project). Set **Edit > Appearance > UI scale** to **1.50x**.

1. **Colour row.** Select an object with a **3D Look** (a Cube). Its **Colour** row shows whole numbers in every box ("204", not
   "20"). If the Inspector is too narrow for four boxes, the fourth (alpha, how see-through) box goes away; alpha is still in the
   colour swatch and in the picker a click on the swatch opens. Make the Inspector narrower still: the boxes give way to one box with
   the colour as hex (`#CC734D`); type a new hex colour and press Enter to change it. Widen the Inspector: the boxes come back.
2. **Headings.** Open the **Build** window: the heading **Scenes In Build** is bigger than the text under it, as at 1.00x (before, it
   stayed at its 100% size and was smaller than the text at 1.50x). The same for the other Build pages and the Project panel's file
   heading.
3. **Gaps.** The gaps between groups in the Timeline's settings, Project Upgrade, New Project, the start page and the Build window are
   half as big again, like the text.
4. **Console.** Each log line has the same air above and below it as at 1.00x, half as big again; the coloured dot and the coloured
   bar on the left grow too.
5. **Start page.** On the start page (no project open) each **Recent projects** row shows its name and its folder on two lines that no
   longer run into each other.
6. **Lists in boxes.** The Animator's bone mask list, the Build window's log and history, the Localization key list, the Navigation
   window's area list, the Items, Loot, Books, Recipes and Weapons lists, Project Upgrade's change lists, the command palette and
   the 3D Look's Material library are half as big again as at 1.00x, so they show the same number of rows.
7. **Problem lists.** In the Animator, Behavior Tree and Dialogue windows' Problems lists the warning marks are as big as the text and
   the text starts after them.
8. **File browser** (only shown when Windows has no file dialog, which is rare; on Linux it shows when there is no `zenity` or
   `kdialog`): the window, the places column, the file name box, the filter box and the buttons are half as big again. The launcher
   and the installer draw it at 1.00x, as before.
9. Back to **1.00x**: everything is where it was.

**Checked:** `okayui_widgets` (new: at 150% text in a 300 px row every colour box is at least as wide as "255" and some air, the alpha
box goes; in a 170 px row a hex box; a wide row at 100% keeps four boxes of the old width), `editor_layout`, every other `okayui_*`
test (the golden pictures at 100% unchanged, none regenerated); before / after screenshots of the editor on Linux (Xvfb, OpenGL on
Mesa) at 100% and 150%. **Not checked:** Windows, a real GPU, a real 150% display, and the built-in file browser on screen (only
built and its 100% sizes read from the code), the start page's recent projects and the Animator / Behavior Tree /
Dialogue problem lists (built, not photographed). **Still open:** the part headers' glyph touches the part's name at 1.50x (audit item 28).
