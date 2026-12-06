---
id: 7pp
row: | 7pp | Project panel fixes: files stay visible in a short dock, toolbar and path never overlap, Up button, long paths shortened, accented and non-Latin names on Windows | Editor: **View > Panels > Project** (the default layout puts it at the bottom) | New in this change; layout rules and path text tested headless, the panel itself only compiled, not seen in a window and not run on Windows |
---
## 7pp. Project panel fixes (owner report: "doesn't display files properly, the UI is hard to navigate")

**What was wrong.**
* **Files disappeared when you clicked one.** The strip under the files (name, type, size, GUID, buttons) was always 168 pixels tall.
  The default layout makes the Project dock about 220 pixels tall, so selecting a file left the file area two rows high (or none) and
  cut the strip off at the bottom.
* **The toolbar covered the path.** The buttons on the right (+, Import, type filter, view, ..., search) were always placed after the
  folder path on the same row. In a narrow dock, or with a deep folder, they ran past the right edge and over the path.
* **Back and Forward were "<" and ">" text and there was no Up button** (only Backspace or a menu).
* **A slow double-click on a folder did nothing.** The editor counted two clicks as a double-click only within 0.3 seconds; Windows
  allows 0.5 seconds by default (and you can set it longer in Windows' mouse settings).
* **Windows: folders and files with accented or non-Latin names** (for example `Café`, `日本`) showed as garbled text or an empty
  folder, and a project inside such a folder showed no files at all. The panel handed Windows' ANSI text to the asset database,
  which reads UTF-8. A name the ANSI code page cannot hold could even stop the editor while the panel was drawn.

**What changed.**
* The strip shares the space: the file list keeps at least 110 pixels (or 60% of a very short dock) and the strip gets the rest and
  scrolls when its lines do not fit.
* The toolbar stays at the right end of the path's row when both fit, else it moves to a row of its own under the path. In a very
  narrow dock the search box gets narrower first.
* Arrow buttons for **Back**, **Forward** and **Up** (Up is greyed in Assets, the top folder; in All Models and the other smart views
  it goes back to the folder view). A deep path keeps the folder you are in and puts the oldest folders behind a **...** button
  (click it to go to the folder it hides; hover it for the whole path).
* Paths go to the asset database as UTF-8, and folder names in the tree, the path and the strip are drawn as UTF-8.
* In the folder tree, a click on a folder's arrow only opens or closes it; a click on its name shows it (an arrow click used to jump
  into the folder as well).
* A double-click now follows Windows' own double-click speed (Settings > Bluetooth & devices > Mouse > Additional mouse settings),
  0.5 seconds by default, so a slow double-click on a folder tile opens it.
* In the list view, hover a name that is cut off to see the whole name (the grid already did this).
* An empty folder says so and how to fill it ("Right-click here (or press +) ... or drag files here"); a search or type filter that
  finds nothing says how to clear it; while the project is first being read it says "Reading the project's files...".

**Steps.**
1. Start the editor from the launcher and open a project (any template). Keep the default layout (View > Layout > Default if you
   changed it): the Project panel is at the bottom.
2. Click a picture or a script in the Project panel. **You should see** the files still listed above the strip, and the strip under
   them (scroll it with the mouse wheel if the dock is short). Before: the files shrank to a sliver.
3. Make the Project panel narrow (drag the dock's edge, or View > Layout > Scripting, which puts it in the left column).
   **You should see** the path on the top row and the + / Import / filter / view / ... / search buttons on the row under it, nothing
   drawn over anything else.
4. Open a folder a few levels deep (make folders A > B > C > D with right-click > Create > Folder). In a narrow panel the path shows
   `Assets / ... / C / D`; click **...** to go up to the hidden folder. Use the **up arrow** button to go up one folder, and the left
   and right arrows for Back and Forward.
5. Click the small arrow in front of a folder in the tree on the left: it opens and closes, and the right side does not change. Click
   the folder's name: the right side shows it. Make an empty folder and open it: the hint text explains how to add files. Switch to the
   list view (toolbar button) and make the panel narrow: hovering a cut-off name shows it whole.
5a. Double-click a folder tile slowly (about half a second between the clicks): the folder opens. Before, only a fast double-click
   did.
6. Windows: in File Explorer, make a folder `Café` inside the project's `Assets` folder and put a picture in it, and a folder `日本`
   with a file in it. Wait two seconds (the panel looks at the disk every few seconds). **You should see** both folders with their
   names written correctly in the tree and the grid, and their files inside. Click them: the path at the top shows the names correctly.
7. Windows: right-click in the Project panel > Create > Scene and type the name `日本` (or `Café`), then Create. **You should see** a
   new scene `日本.okayscene` in the folder, and the editor keeps running. Before, a name the Windows code page cannot hold stopped the
   editor, and an accented name became a garbled scene name or script class. The same goes for Create > Script and Create > Prefab.

**Verified and not.** The layout rules (`DetailsStripHeight`, `ToolbarFitsOnRow`, `BreadcrumbFirstShown` in `editor/ProjectLayout.hpp`)
are tested headless (`ctest -R project_layout`), and the UTF-8 / ANSI path text (`ToNative`, `FromNative` in `editor/ProjectPaths.hpp`)
in `ctest -R project_context_model`, and the names typed for a new scene or script (`Utf8Stem`, `Utf8FileName`), which CI now also runs on a real Windows machine (the `windows-export` job). The double-click time is tested in `ctest -R okayui_values`; reading Windows' own setting (`GetDoubleClickTime`) is only compiled, not run. `editor/main.cpp` was
compiled (syntax check) on Linux only. The editor could not be run on the machine that made this change (it was too loaded to build
the editor), so **nothing above was seen in a real window**, and nothing was run on Windows except that CI test. Favourites (the star list) also use UTF-8 now. Not changed yet:
other editor windows that open a file by a non-Latin path on Windows (they still use the ANSI code page).
