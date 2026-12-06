---
id: okayscript-fix-copies
row: | okayscript-fix-copies | OkayScript compiler fixes: a Mutex given to a function is no longer copied; a File field set in a constructor no longer closes standard input | `Tools\okayscript.exe run examples\okayscript_native\locks_and_fields.okay` | New on `claude2/okayscript-fix-copies`, not merged or released; tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 through stand-ins); a real Windows PC unverified |
---
## okayscript-fix-copies. OkayScript: locks are lent, not copied; constructor fields start with no value (branch `claude2/okayscript-fix-copies`, not merged or released yet)

Two bugs of the OkayScript compiler (compiled programs, `okayscript run` and `okayscript build`). Scripts the editor
runs are not affected.

1. A `sync.Mutex` (or Atomic, Channel) given to a function as a plain parameter was copied, so the function locked its
   own copy: the lock protected nothing and the change was lost. Now the function gets the caller's own Mutex.
2. A struct field whose type is made by a constructor (an `fs.File`) started as zero bytes, and the constructor's first
   `file = ..` "cleaned up" those zeros first. For a File that closed handle 0, which is standard input on Linux.
   Now the first `=` cleans up nothing.

Steps (Windows release that has this branch merged; the program ships in the `examples` folder):

1. Open a Command Prompt in the release folder.
2. Run `Tools\okayscript.exe run examples\okayscript_native\locks_and_fields.okay`.
3. You should see exactly the lines of `examples\okayscript_native\locks_and_fields.expected.txt`:
   `total 11`, `total 20011`, `made a Holder`, `cleanup 1`, `replaced its Res`, `cleanup 2`, `done`.
   Before the fix it printed `total 0` twice and a `cleanup 0` first.
4. To see the new checks, write a file `bad.okay` with `import okay.sync`, `sync.Mutex<long> a =
   sync.Mutex<long>(0)`, `var b = a`, `var g = a.Lock()` (one per line) and run `Tools\okayscript.exe check bad.okay`:
   error OS2059, "`a` was moved on line 3". A constructor that leaves an `fs.File` field unset on some path gives
   OS2250 (see the guide below).

Guides: [Common Errors and Solutions](../wiki/okayscript/Common-Errors-and-Solutions.md) (OS2250, "A Mutex, an Atomic
or a Channel is never copied") and design note 22.1 (`docs/scripting/okayscript_systems_design.md`).

**Status.** Run on Linux: the compiler's whole test set on linux-x64, linux-arm64 (our simulator) and windows-x64
(through our stand-ins of the Windows calls), and the shipped example through `tests/shipped_examples.sh`. Not run on
a real Windows PC (unverified).
