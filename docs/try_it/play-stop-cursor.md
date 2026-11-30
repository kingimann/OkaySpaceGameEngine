---
id: play-stop-cursor
row: | play-stop-cursor | The mouse pointer comes back after Play > Stop in the editor | Editor Play mode with a first- or third-person controller | Built and tested on Linux (platform test under Xvfb); the Windows part compiled only, not run |
---
## The mouse pointer comes back after Play > Stop

**What changed.** In the editor, a game that captures the mouse (a first-person or third-person controller locks and hides
it for mouse-look) left the pointer hidden after you pressed **Stop**. The editor hid the system pointer during Play but
never showed it again, and on Windows locking the mouse also changed Windows' hide/show counter on every call, so one
"show" was not enough to bring it back. Now Stop always shows the pointer, and the Windows mouse lock only changes that
counter when the lock really turns on or off.

**Try it (Windows release, after this change ships):**

1. Start the editor and open a scene with a player that has a **FirstPersonController** or **ThirdPersonController**
   (for example a new project from the first-person template).
2. Press **Play** and click in the Game view. **You should see** the pointer disappear and the mouse turn the camera.
3. Press **Esc** to free the pointer if needed, then press **Stop** (or Ctrl+P).
   **You should see** the mouse pointer right away, over the whole editor. Before, it stayed hidden until you restarted
   the editor.
4. Repeat Play and Stop a few times. The pointer must come back every time.
5. Also try: during Play, click into a text field of the game's UI (if the scene has one). The pointer shows while the
   field has the keyboard.
