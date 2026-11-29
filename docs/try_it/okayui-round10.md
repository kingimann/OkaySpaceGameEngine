---
id: okayui-round10
row: | okayui-round10 | OkayUI round 10: smooth edges, sharp text at every size, a status bar inside the window, a Console row that fits | Launcher sidebar and pages; editor status bar, menu bar and Console at 100%, 125% and 150% | Tested headless and by screenshots on Linux; Windows unverified |
---
## OkayUI round 10: smoother and sharper drawing, and editor fixes at 125% and 150%

**What changed.** Round shapes (circles, rounded corners, ticks, slanted lines, icons) have soft one-pixel edges instead of
stair steps. Launcher icons grow with the UI scale. Cover art, avatars and chat pictures are smoothed when drawn smaller or
bigger. Text is baked at the exact size it is drawn, at every size, with slightly darker strokes, and hint text is easier to
read. Text no longer turns into garbled letters, or disappears, on very busy screens or after many text sizes have been
shown. In the editor, the status bar at the bottom is fully inside the window, the version, mode and FPS at the top right
sit on the same line as the menus, and the Console's search box moves to its own row when the panel is narrow.

**Try it (Windows release, after this change ships):**

1. Start the launcher. Look at the sidebar icons (Create, Play, Community ...) and the round avatar at the bottom left.
   **You should see** smooth round edges, no jagged steps. Open **Settings > Appearance** and drag **UI scale** to 1.50x:
   the icons get bigger with the text (they used to stay small) and stay smooth.
2. Start the editor and open `examples\lighting\sunny_day.okayscene` (or any project).
3. Look at the **bottom status bar** ("proj / sunny_day.okayscene | No selection ... Problems 4 ... Move EDIT 60 FPS
   v2...."). **You should see** every word whole, all on one line, and none cut at the bottom of the window. Before, the
   text was cut off at the bottom and the right half sat lower than the left half.
4. Look at the **top right** of the menu bar: the grey dot, the version, EDIT and the FPS are on the same line as "File
   Edit GameObject ..." and the "Default" layout button (they used to sit higher).
5. In the editor open **Edit > Appearance** and set **UI scale** to **1.25x**, then **1.50x**, with the window at about
   1280 x 800. In the **Console** panel, **you should see** the search box ("Search log") on its own row, and under
   it the clear button, the category list, the three counters, **Collapse** and the **...** button, all inside the panel.
   Before, Collapse and **...** ran past the panel's right edge. At 100% everything stays on one row.
   Now drag the Console narrower (about 400 px wide) at 1.50x: **you should see** the last counters and **Collapse**
   disappear from the row and show up as check items at the top of the **...** menu; nothing runs past the edge.
6. In the Scene's toolbar and in check boxes, look at ticks and round buttons: soft edges.
7. In the launcher, look at a game's wishlist star and the rating stars on store pages: **you should see** a solid star with
   a soft rim and no lighter lines from its centre to its points. Thin separator lines stay sharp, one pixel wide.

**Verified here (Linux, Xvfb, the own platform backend, OpenGL on Mesa's software rasteriser):** screenshots of the editor
with `examples/lighting` open at 100%, 125% and 150% before and after, and of the launcher at 100% and 150%. All 60
`okayui_*` tests pass; `editor_layout` passes.

**Unverified:** everything on Windows (nothing here was built with MinGW or run there), a real GPU, a real display at
125% or 150% (the scale was set through the appearance file).

Tests: `ctest -R "okayui_|editor_layout"`.
