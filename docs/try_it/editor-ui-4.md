---
id: editor-ui-4
row: | editor-ui-4 | Editor at 125% and 150%: fields, buttons and dialogs grow with the UI scale; the Animator's state names no longer touch their second line | Editor: Edit > Appearance > UI scale (or a 125% / 150% Windows display) | editor_layout tested on the branch; the editor compiled (syntax only), not opened on Windows |
---
## Editor UI, batch 4: fixed widths follow the UI scale

From the editor UI audit (`docs/editor/editor_ui_audit.md`, item 6 and item 12a). Many boxes, dropdowns and buttons in the editor
had a fixed width in pixels. The text grows with **Edit > Appearance > UI scale**, but those widths did not, so at 125% and 150%
the text inside them was cut. Now they grow by the same amount. At **1.00x** on a 100% display every size is the same as before.

**Try it** (editor, `Tools\OkayEngine.exe`, any project). First set **Edit > Appearance > UI scale** to **1.50x**.

1. **Dialogs.** Each of these opens wider, and its buttons and boxes are wider, so no label or button text is cut:
   - **File > New Project...** (the form, **Create project**, **Cancel**),
   - **Help > About OkaySpace** (**Close**, **Copy version info**),
   - **Edit > Project Settings...** (**Save**, **Use in Build**),
   - change something in a scene, then open another scene: the **Save / Don't Save / Cancel** question,
   - **File > Project Upgrade...**: in the backups list, each row's **Open folder**, **Restore...** and **Delete...** buttons
     and the name beside them (the name is shortened to leave room for the wider buttons).
2. **Panels and tools.** Their dropdowns, number boxes and buttons grow with the text:
   - **View > Simulator** (the device, orientation and setting fields; the orientation choices and setting labels sit further
     right, so they no longer run into each other),
   - **View > Editors & Tools > UI Gallery** (the filter and size fields, and the kind name on each card),
   - **View > Editors & Tools > Items, Loot & Recipes** (the fields, and **Delete** / **Cancel** in "Delete this?"),
   - **View > Editors & Tools > Localization** (**Add**, **Rename**, **Import** and the text column of a key's row),
   - **View > Editors & Tools > Navigation** (**Add Nav Mesh Surface**, **Bake**, **Clear**),
   - **View > Panels > Scene Manager**: the **Rename**, **Delete** and **Create** questions (right-click a scene),
   - **View > Editors & Tools > Modeling**, the **Guided** page (its fields and **Create**), and the Easy page's pick buttons.
   - **Inspector**: add a **Character Controller** (or a player from **GameObject > Player**) and look at its fields
     (Max Jumps, Stance Pad Button, Toggle Pad Button, Hold For Prone), a **Rigidbody**'s mass and density boxes, and a UI
     **Image** or a sprite part: their number boxes and dropdowns grow with the text, and the labels "Texture", "Prefab",
     "Icon", "Image", "Background image" and "Logo" keep a wider column so the picker beside them does not cover the label.
   - **View > Editors & Tools > Modeling**, the **Guided** page (its fields and **Create**), and the Easy page's pick buttons.
   - **Inspector**: select objects with different parts (a Sprite Renderer, an Image, a Light, a Rigidbody, a Camera ...). The
     dropdowns and number boxes that had a fixed width (blend mode, layer, sort order, the small X / Y boxes) grow with the text,
     and the labels "Texture", "Prefab", "Icon", "Image", "Background image" and "Logo" keep a wider column, so the picker beside
     them no longer covers a long label.
   - **View > Editors & Tools > Modeling**: every page's fields (tool settings, sizes, counts) grow with the text.
   - **View > Editors & Tools > Animation** and a character's animation part in the Inspector: the clip, speed and blend fields.
   - an object's **actions** in the Inspector (the action dropdown, the X / Y / Z boxes, tag, clip and key pickers).
   - **Scene view** with **View > UI Editing Mode** on: the screen dropdown and the custom W / H boxes grow, and the toolbar still
     wraps onto a second line instead of running off a narrow view.
   - **View > Editors & Tools > Sprite Editor** and the **Game** view's toolbar fields.
3. **Animator.** **View > Editors & Tools > Animator (state graph)**, open any controller with states. At 1.50x each state box shows its name, and the clip line
   under it no longer touches or overlaps the name. The boxes are the same size and in the same places as before, so a saved
   graph looks laid out the same.
4. Set **UI scale** back to **1.00x**: every size is as it was before.

**Checked:** `editor_layout` (629 checks, 0 failures, including the new Animator rule); every changed file compiles with the
editor's flags (`g++ -fsyntax-only`). **Not checked:** the running editor (not built on this machine: it was too loaded),
screenshots, and Windows.
