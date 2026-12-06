---
id: osprotected
row: | osprotected | OkayScript `protected` members (native compiler): seen by the type and every `extend` of it, in any module; everything else is OS2190 | `okayscript run okayscript\native\tests\run\visibility_protected\main.okay` with a native `okayscript.exe` built by `okayscript/native/build.sh --windows` | New on `claude2/okayscript-visibility`, not merged or released; tested on Linux (the native test suite); not in a release yet; the release's Tools\\okayscript.exe has the native compiler (#1581), so it can be tried once released |
---
## osprotected. OkayScript `protected` members (native compiler)

**What it is.** In a native OkayScript module file a struct or class member can be written `protected`: the type's own
code and every `extend` of the type, in any module, may use it; any other code gets error OS2190 while compiling.

**Can it be tried from a release today?** Not yet: this branch is not merged or released. Releases now ship the
native compiler in `Tools\okayscript.exe` (#1581), so once this branch is in a release the steps below work there. Before
that, with MinGW: `bash okayscript/native/build.sh --windows` makes `okayscript/native/build-win/okayscript.exe`. The
test files are in the source tree (`okayscript\native\tests\...`), not in the zip.

1. `okayscript.exe run okayscript\native\tests\run\visibility_protected\main.okay`. You should see `8`, `9`, `40`,
   `7`, `3`, `raw`, `unit`, `2`, `unit`, `1`, `11`, one per line: another module's `extend` used the protected members.
2. `okayscript.exe check okayscript\native\tests\bad\vis_protected_field\main.okay`. You should see one line ending
   `error OS2190: the field raw is protected in Meter: only Meter's own code and its extend blocks may use it ...`.
3. `okayscript.exe check okayscript\native\tests\bad\vis_protected_toplevel.okay`: OS2192 (`protected` is for members).

**Status.** Tested on Linux only (the native test suite on linux-x64, linux-arm64 in the simulator and windows-x64 by
cross-compiling); not run on Windows. The script VM (scripts on objects in the editor) still refuses `protected`
(OS2191).
