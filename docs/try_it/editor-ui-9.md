---
id: editor-ui-9
row: | editor-ui-9 | Editor at every UI scale: roomier right-click menus that scroll when taller than the window, a taller page list in Build Settings at 150%, a clear gap after the Hierarchy's icons, the Console's level dots and the Build button's box | Editor: right-click an object in the Hierarchy (any UI scale), then Edit > Appearance > UI scale 1.50x in a small editor window and open Build Settings (Ctrl+B) | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb, 1280 x 800); not opened on Windows |
---
## Editor UI, round 9: roomy right-click menus, Build Settings' page list, gaps after icons

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped, in one style. Round 9 fixes the two items
round 8 left open (`docs/editor/editor_ui_audit.md`, batch 9, items 29 and 30) and three small cramped spots found while looking over
the editor at 150% and 100% (items 33 to 35). **This round moves things at 1.00x too:** right-click menus have taller rows, and the
Hierarchy's names, the Console's times and the Build button's word sit a little further from the mark in front of them.

**Try it** (editor, `Tools\OkayEngine.exe`, any project with a few objects).

1. **Right-click menus.** Right-click an object in the **Hierarchy**. Each row of the menu is now 24 px tall at 1.00x (it was 18; 36 px at 1.50x, it was 27),
   so the rows are easier to hit; the same goes for every right-click menu (the Project panel's, the Console's) and their sub-menus
   (**Create Child >**). Now set **Edit > Appearance > UI scale** to **1.50x** and make the editor window small (about 1280 x 800,
   not maximised). Right-click an object again: the menu is taller than the window, so it opens 8 px under the window's top, ends
   8 px above its bottom, and the wheel over it scrolls to the last rows (**Copy Name or Path**); a thin bar in its own room at
   the right shows where you are. Hover **Select >** while it is scrolled: its list opens beside it with its box. Before, a menu taller than the window ran off its bottom and the last rows could not be reached.
2. **Build Settings** (**File > Build Settings...**, Ctrl+B), still at 1.50x in the small window. The page list (Scenes, Player, ...)
   and the page beside it are taller than before (about 245 px instead of 150: three rows of the list): the "What will happen" box shrinks to its heading
   row (scroll it, or make the window bigger, to read it), and the grey description line at the top ("Export a standalone game: ...")
   is left out; hover the **Platform** label to read it. The **Build** buttons stay inside the dialog. At 1.00x, or in a big window,
   nothing changed.
3. **Hierarchy icons.** At 1.50x the small type icons (the cube, the sun, the camera) no longer touch the object's name: there is a
   clear gap. The search results list (type in the Hierarchy's search box) has the same gap.
4. **Console.** At 1.50x the coloured dot in front of each log line no longer touches the time, and it sits level with the text
   (it was a little high).
5. **Build button** (the menu bar, beside play / pause / step). At 1.50x the small box drawn before **Build** no longer touches the "B".
6. Back to **1.00x**: right-click menus keep their roomier rows (they fit an 800 px window); the gaps in items 3 to 5 are a few pixels
   wider than before; everything else is where it was.

**Checked:** `editor_layout` (new: the menu row height and a popup taller than the display, Build Settings' description line giving
its room, the icon-then-word layout, the spaces before a row's text), `okayui_compat` (new: OkayUI's `SetPopupRowHeight` through
`BeginPopup`, `MenuItem` and `BeginMenu`, a click in a row's added room, a 30-row popup in a 480 px display that scrolls to its last
row, a sub-menu's box drawn beside the scrolled popup, off by default), every other `okayui_*` test; two golden pictures regenerated for these changes (`port_project_contextmenu_sub`: a test menu taller than its 200 px display now scrolls inside it instead of running off; `port_console_first`: the level dots sit level with the text); before / after screenshots of the editor on
Linux (Xvfb, OpenGL on Mesa) at 100% and 150% in a 1280 x 800 window. **Not checked:** Windows, a real GPU, a real 150% display, the
menu's wheel scrolling by hand (the screenshots drive it with xdotool). **Still open:** the OkayUI-screen Hierarchy (audit item 8).
