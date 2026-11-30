# Loading bars in the Script Editor and the Visual Script editor

> **Status (2026-11-30):** written and syntax-checked (Linux and MinGW); the tests `okayui_script_ide_work` and
> `okayui_visual_script_work` were NOT built or run yet, so the goldens of the app tests are also unverified.

> **What this is:** the bars at the bottom of both editors while long work runs. Each counts real items done, can be
> cancelled, and does its work a few milliseconds per frame (or on a worker thread), so the window keeps drawing.
> **Last checked:** 2026-11-30 (branch `claude2/script-tools-1`).

| Bar | Counts | Where the work runs | Cancel |
|---|---|---|---|
| Opening a large script (256 KB or more) | KB read, then lines whose colouring is worked out | UI thread, 6 ms a frame | while reading: nothing opens; while colouring: the file stays open |
| Indexing scripts (completion, Go to Definition, references, rename, Search Everywhere) | files read and parsed | a worker thread | the old index stays; Run > Index Scripts Again |
| Run > Check All Scripts (Ctrl+F7) | files checked | UI thread, one file per step | nothing is listed |
| Loading a large graph (48 KB or more) | nodes built, then wires and values | UI thread | nothing opens |
| Checking a large graph (250 blocks or more) | nodes checked, then the whole-graph rules, then the export | UI thread | the last results stay |
| Building the block library (the Add Block list, engine API blocks included) | blocks | UI thread | the list shows what was built |

The index bar and the library bar only show once their work has run a quarter of a second, so a small project never flashes
one. Thresholds and the per-frame budget are in each app's `Config` (`largeFileBytes`, `largeGraphBytes`,
`largeCheckNodes`, `workBudgetMs`).

Code: `shared/WorkProgress.hpp` (the counts and the time-sliced job), `shared/ScriptIdeAppWork.cpp`,
`editor/ScriptIde.cpp` (`SymbolIndexBuilder` counts and cancel), `editor/VisualScriptLoad.hpp` (`VsGraphLoadJob`,
`VsValidateJob`, `VsLibraryJob`), `shared/VisualScriptAppWork.cpp`. A graph loaded over frames goes through the same per-line
steps as `VsEditGraph::fromText` (`beginText`, `textLine`, `endText`), so it is the same graph.

Tests: `okayui_script_ide_work` (a 25 000-line script, 400 script files, Check All Scripts: counts from 0 to N, end at N,
cancel stops, no frame blocked) and `okayui_visual_script_work` (a 3000-block graph, its checks, the block library).
