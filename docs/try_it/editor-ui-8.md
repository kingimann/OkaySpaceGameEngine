---
id: editor-ui-8
row: | editor-ui-8 | Editor at 150%: a clear gap between a part's family icon and its name, room inside the Timeline's settings column, windows and Build Settings' buttons that never open off screen, menus that stay under the menu bar, X / Y / Z boxes that show whole numbers | Editor: Edit > Appearance > UI scale 1.50x in a small editor window, then the Inspector (select the Cube), the Timeline, Build Settings, the Animator and the File menu | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb, 1280 x 800 and 1920 x 1080); not opened on Windows |
---
## Editor UI, round 8: the part header's gap, the Timeline's column, windows held on screen

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped. Round 8 fixes the small items round 7 left
open (`docs/editor/editor_ui_audit.md`, batch 8) and two more found while looking over the editor at 150%. At **1.00x** only the
Timeline's settings column moves (its text starts 4 px further in); the rest is where it was.

**Try it** (editor, `Tools\OkayEngine.exe`, any project). Make the editor window small (about 1280 x 800, not maximised) and set
**Edit > Appearance > UI scale** to **1.50x**.

1. **Part headers.** Select an object with a **3D Look** (a Cube). In the Inspector, the small coloured square before **3D Look** (and
   the circle before **Collision Box**) now has a clear gap before the name. Before, at 1.50x the square touched the "3". At 1.00x
   the name is where it was.
2. **Timeline.** Open **View > Timeline** (or any sequence). In the settings column on the right, "Name" and "Length" end about 10 px
   from the column's edge instead of touching it. At 1.00x the column's text starts 4 px further in than before.
3. **Windows that open.** Open the **Animator**, the **Behavior Tree**, the **Dialogue** window and **Items, Loot & Recipes**. Each opens
   wholly inside the editor window, with its title and its close box (x) visible. Make the editor window smaller still (say 1024 x 700)
   and open one you have not opened yet: it is made smaller to fit. A window you drag partly off the editor window stays where you put it.
4. **Build Settings** (**File > Build Settings...**, Ctrl+B). At 1.50x in the small window the **Reset to Defaults**, **Cancel**,
   **Dry Run**, **Build & Run** and **Build** buttons are inside the dialog at its bottom. (The page list above them is short there: two
   or three rows; scroll it.) At 1.00x nothing changed.
5. **Menus.** Click **File** (or **GameObject**). The list opens under the menu bar and the **File** button stays visible. It is taller
   than the room, so turn the mouse wheel over it to reach **Game Installer...** and **Exit**; a thin bar at its right shows where you
   are. Before, the list covered the menu bar and its last rows were off the bottom with no way to reach them.
6. **X / Y / Z boxes.** Scroll the Inspector down to **Collision Box**. **Size** and **Shift** show "1.000" in each box with a red, green
   and blue bar on the left, instead of a cut "X 1.00(". Hover a box to see its axis letter. At 1.00x (or with a wide Inspector) the
   boxes show "X 1.000" as before.
7. Back to **1.00x**: everything is where it was, apart from the Timeline column's 4 px.

**For screenshots:** `OKAY_UI_WINDOW_SIZE=1920x1080` (any `WxH`) makes the editor's window that size when it starts.

**Checked:** `editor_layout` (new: a window held inside the editor window, Build Settings' columns and summary, the axis letter test,
the window size setting), `okayui_compat` (new: OkayUI's `Begin` keeps a window that opens on the display; off by default), every other
`okayui_*` test (the golden pictures unchanged, none regenerated); before / after screenshots of the editor on Linux (Xvfb, OpenGL on
Mesa) at 100% and 150% in a 1280 x 800 window, and full-window shots at 1920 x 1080. **Not checked:** Windows, a real GPU, a real 150%
display, dragging a window off screen by hand, the menu's wheel scrolling by hand (the code path is the one sub-menus already used).
**Still open:** the right-click menus' rows are tight at every scale (audit item 29); Build Settings' page list is short at 150% in a
small window (item 30).
