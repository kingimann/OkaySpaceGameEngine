---
id: pausemenu-save
row: | pausemenu-save | Pause Menu keeps its Restart button, Volume sliders, hint and restart scene after save and reopen (data-loss fix) | Add > Pause Menu, set Restart, save, reopen | Tested here (headless) |
---
## pausemenu-save. The Pause Menu keeps its settings after save and reopen

Before this fix the editor had no rows for four Pause Menu settings, and saving a scene threw them away: the **hint** line, **Show Restart**, **Show Volume** and the
**Restart Scene**. A game with a Restart button lost it the next time the scene was opened.

What to do (editor, `Tools\OkayEngine.exe`):

1. Open or make a scene, add a **Pause Menu** to an object (Add Part, search "Pause Menu").
2. In its settings (new rows: they were missing from the editor before) tick **Restart button**, type a scene in **Restart Scene**
   (for example `main.okayscene`), untick **Volume sliders** and type a **Hint**. On a menu that already has its `PauseMenu UI`, delete
   `PauseMenu UI` and press **Create Editable Menu UI** so the buttons are made again.
3. **File > Save**, then close the scene and open it again (**File > Open Scene...**).
4. You should see the same four settings, and when you press Play and then Escape, the menu shows its Restart button and no volume sliders.

Scenes saved by older versions still open; their Pause Menus get the default values for these four settings.
Test: `pausemenu_save` (it failed on main before the fix). The editor steps are unverified on Windows.
