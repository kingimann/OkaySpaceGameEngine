---
id: osprotected
row: | osprotected | OkayScript `protected` members (native compiler): seen by the type and every `extend` of it, in any module; everything else is OS2190 | `okayscript run okayscript\native\tests\run\visibility_protected\main.okay` with a native `okayscript.exe` built by `okayscript/native/build.sh --windows` | New on `claude2/okayscript-visibility`, not merged or released; tested on Linux (the native test suite); the native compiler is not in the Windows release yet, so it cannot be tried from a release today |
---
## osprotected. OkayScript `protected` members (native compiler)

**What it is.** In a native OkayScript module file a struct or class member can be written `protected`: the type's own
code and every `extend` of the type, in any module, may use it; any other code gets error OS2190 while compiling.

**Can it be tried from a release today?** No. The native compiler (`okayscript run/build/check`) is built outside the
release (CLAUDE.md rule 24a), so the Windows zip and installer do not have it. What is missing: the native compiler in
`Tools\`. Until then, on Windows with MinGW: `bash okayscript/native/build.sh --windows` makes
`okayscript/native/build-win/okayscript.exe`.

1. `okayscript.exe run okayscript\native\tests\run\visibility_protected\main.okay`. You should see `8`, `9`, `40`,
   `7`, `3`, `raw`, `unit`, `2`, `unit`, `1`, `11`, one per line: another module's `extend` used the protected members.
2. `okayscript.exe check okayscript\native\tests\bad\vis_protected_field\main.okay`. You should see one line ending
   `error OS2190: the field raw is protected in Meter: only Meter's own code and its extend blocks may use it ...`.
3. `okayscript.exe check okayscript\native\tests\bad\vis_protected_toplevel.okay`: OS2192 (`protected` is for members).

**Status.** Tested on Linux only (the native test suite on linux-x64, linux-arm64 in the simulator and windows-x64 by
cross-compiling); not run on Windows. The script VM (scripts on objects in the editor) still refuses `protected`
(OS2191).
