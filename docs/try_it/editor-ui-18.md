---
id: editor-ui-18
row: | editor-ui-18 | More editor forms in the Inspector's one look (Device Simulator Your devices, Dialogue node fields, Guided panel, Project Settings > Mobile, Build Settings, Lighting); the Dialogue side panel shows every field; New Plugin template loads; UV Editor, Modeling, Simulator and Project Upgrade open bigger at 150% | Editor: View > Simulator; Dialogue; Project Settings > Mobile; File > Build Settings; Lighting; Plugins > New Plugin; Edit > Appearance > UI scale 1.50x | editor_layout built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 18: the rest of the one form look, bigger first windows at 150%

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style. Round 18 (`docs/editor/editor_ui_audit.md`, batch
18, items 69 and 70) gives more forms the Inspector's layout: each label in a column on the left, every box starting at the same place.

**Try it.** Use the editor (`Tools\OkayEngine.exe`). Try each step at **Edit > Appearance > UI scale 1.00x** and again at **1.50x**.
Close a window first if you opened it before: a window you have sized keeps its saved size.

1. **Device Simulator.** Open the Simulator (View menu), open **Your devices** in its side panel and add a device: Name, size, safe
   area and the other fields have their labels on the left. At 1.50x the side panel is wider than before.
2. **Dialogue.** Open the Dialogue window and a dialogue (for example `examples/visual_script/playground/gl_dialogue.okaydialog`), click
   a node. The Node tab shows Speaker, the text, **Portrait**, **Sound**, **Auto-advance** and **Next** with labels on the left. Before,
   the panel stopped after the text box at every scale. The **Test** tab now shows the whole transcript.
3. **Project Settings > Mobile.** Its fields have their labels on the left.
4. **Build Settings.** Open **File > Build Settings**, pick Player, Display, Quality, Content and Output. Labels are on the left. At
   1.50x Display's Width and Height boxes show "1280" whole (before: "12" and the label twice) and Quality preset shows "Custom" whole.
   Output folder, Icon and Splash keep their "..." button inside the window.
5. **Lighting.** Open the Lighting window: Default UI Font, UI Quality, Thunder Sound and the other settings have labels on the left.
6. **Guided panel.** Open a guided model's Customise page: its settings have labels on the left (not photographed).
7. **New Plugin.** **Plugins > New Plugin** makes a plugin that now loads and opens its window (before it failed with
   "'random_range' is not part of the OkayEngine API").
8. **Bigger at 1.50x.** **UV Editor**, **Modeling** and the **Simulator** open half again as big as at 1.00x, inside the editor window.
   A project that needs an upgrade shows the **Project Upgrade** box wider too. At 1.00x they open as before.

For screenshots (developer settings): `OKAY_UI_SIM=yours=1` (Your devices open), `OKAY_UI_MENU=<menu id,...>` (opens a View or Help
item, e.g. `help.scripting`), `OKAY_UI_UPGRADE=1` (opens the upgrade window), `OKAY_UI_BUILD=1` with `OKAY_UI_BUILDSEC=<page>`,
`OKAY_UI_LIGHTING=1`, `OKAY_UI_PROJECT=mobile`, `OKAY_UI_PLUGIN=1`.

**Checked:** `editor_layout` (9709 checks), `okayui_windows` (336), `okayui_values` (435), `okayui_editor_panels` (550), `okayui_fuzz`,
`okayui_port_*` (goldens unchanged). Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) at 150% in 1280 x 800, and UV Editor,
Modeling and Simulator at 100% in 1920 x 1080 (unchanged).
**Not checked:** Windows, a real GPU, a real 150% display. The Guided Customise form and the Game view's "..." device menu were not
photographed. The menu paths were read from the code, not clicked on a release.
