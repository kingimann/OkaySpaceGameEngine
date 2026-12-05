OkayScript in the old syntax (2026-11), on purpose: try the upgrade tool on it.

  Assets/Scripts/player.okay           a script (old type names i32/f32/str, `void on_start()`, `update(dt)`)
  Assets/Scenes/old_scripts.okayscene  a scene whose object holds a script in the old syntax
  Tools/stats.okay, Tools/report.okay  module files for the native compiler (std.* modules, Init/Cleanup, WrappingMul,
                                       SinF32/PI_F32, runs of appends, index loops, members used outside
                                       their type, which need `public` now)

Copy this folder somewhere you can write first, then either
  - in a terminal:  Tools\okayscript.exe migrate <the copy>          (a report; nothing is written)
                    Tools\okayscript.exe migrate <the copy> --apply  (a backup in <the copy>\.okayscript-backup\, then the upgrade)
  - in the editor:  open the copy's scene, then File > Project Upgrade... > "Upgrade scripts"
Running it again finds nothing more to upgrade. Steps and what to expect: docs/try_it/okayscript-migrate.md.
Do not run scripts/okayscript_migrate_types.py on this folder: it must stay old.
