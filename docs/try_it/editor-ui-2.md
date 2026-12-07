---
id: editor-ui-2
row: | editor-ui-2 | Edit > Appearance > UI scale grows tab icons, side tabs and Inspector spacing too | Editor: Edit > Appearance > UI scale | Compile-checked on the branch; not opened on Windows |
---
## Editor UI, batch 2: the UI scale slider grows everything

From the editor UI audit (`docs/editor/editor_ui_audit.md`, item 11). The editor has two scales: the Windows display's (125%, 150%)
and the **UI scale** slider in **Edit > Appearance**. The slider grew the text but some parts drawn by hand only followed the
display's scale, so they stayed small. Now they follow both.

**Try it** (editor, `Tools\OkayEngine.exe`, on a display at 100%):

1. Open any scene. Look at the small icons in the panel tabs (Hierarchy, Inspector, Console ...) and the gaps between the
   Inspector's fields.
2. **Edit > Appearance**, drag **UI scale** to **1.50x** and let go.
3. The tab icons grow with the tab titles and keep their space before the title (before, they stayed 12 pixels and the title
   crowded them). The Inspector's rows and gaps grow with the text.
4. **View > Layout > Side Tabs > Left Edge**: the strip of tabs down the left edge is wider at 1.50x, so its icons and names fit.
   Set it back to **Off** after.
5. Press **Ctrl+Tab**: the panel switcher has more room around its list. **View > Layout > Save Layout...**: the name box is wider.
6. Set **UI scale** back to **1.00x**: everything is as it was before this change.

**Checked:** the changed files compile (`editor/main.cpp`, `editor/OkayPanels.cpp`). With the slider at 1.00x the sizes are the same
numbers as before. **Not checked:** the running editor (not built on this machine) and Windows.
