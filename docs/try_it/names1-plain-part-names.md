---
id: names1
row: | names1 | Plain part names: Physics Body instead of Rigidbody3D, Add Part in 14 groups, Basic settings first, Show technical names | Editor > select an object > the Inspector panel | Built and tested headless; not yet seen in a window or on Windows |
---
## names1. Plain part names, Basic settings and the Advanced section

Branch `claude/component-names-1`. Not in a release yet. Guide: [component_names.md](../editor/component_names.md).

Only the words people read change. Class names, the names written in scene, prefab and project files, and script
names do not change, so old games and saved scenes open and save exactly as before.

1. Open the editor (`Tools\OkayEngine.exe`), make a new 3D scene (File > New 3D Scene) and select the cube.
2. Look at the part headers in the Inspector panel (the panel's own title is not renamed yet). The parts show plain
   names: the transform section reads **Position, Rotation & Size**. A script keeps its file name in the header
   ("Script (Door)"). Hover a header: the tooltip says what the part does, gives an example, and ends
   with "Technical name: ..." and the old names.
3. Click **+ Add Part** (was Add Component). The groups on the left are Shapes & Looks, Lights & Camera, Physics,
   Characters & Movement, Animation, Sound, Effects & Weather, World & Terrain, Screen & Menus (UI), Game Rules
   (No-Code), Items, Stats & Quests, Online Play, Scripts, Tools & Advanced (plus Recent).
4. Type `rigidbody` in the search box: **Physics Body** is listed. Type `physics body`: the same row. Type
   `audio source`: **Sound Player**. Add the Physics Body.
5. The Physics Body shows five settings (Moves By, Weight, Gravity Strength, Bounciness, Grip) and a closed row
   **Advanced (all settings)**. Click it: the part's full panel appears. Select another object with a Physics Body: its Advanced row
   is open too (it is remembered per part type). Close and reopen the editor: still open.
6. Tick **Show technical names** next to Lock Inspector at the top of the panel: headers, field labels and Add Part show the engine's
   own names again (Rigidbody3D, gravityScale). Untick it to go back. The choice is saved.
7. Save the scene, close it and open it again: everything is where it was. Open the `.okayscene` file in a text editor:
   it still says `Rigidbody3D`, not "Physics Body".

**Checks run for this change** (Linux, headless): see the "Checks" section of
[component_names.md](../editor/component_names.md) for the tests, their exact counts and the scene byte check.

**Not seen:** the editor was not run in a window for this change and not on Windows; steps 2 to 7 above are what the
code does, not something a person has clicked through yet.
