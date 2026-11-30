---
id: vm1
row: | vm1 | OkayScript bytecode files: compile a script to `.okbc`, run it without its source, a damaged file is refused, limits stop an endless script | `Tools\okayscript.exe` with `examples\okayscript_bytecode` | New on `claude2/infra-vm`, not merged or released; tested on Linux, the Windows steps are unverified |
---
## vm1. OkayScript bytecode files (VM1 and VM2 of the infrastructure plan, branch `claude2/infra-vm`, not merged or released yet)

OkayScript can now be compiled to a bytecode file (`.okbc`) and run from it, without the source and without the editor.
The file has a version and a checksum, and every file is checked before it runs, so a damaged file gives a plain
error instead of a crash. Endless scripts can be stopped with limits. Guide:
[okayscript_bytecode.md](../scripting/okayscript_bytecode.md). Games do not use bytecode files yet (that is round VM4).

Open a Command Prompt in the folder where you unpacked the release (the one with `OkaySpace.exe`).

1. Run the demo from its source:
   `Tools\okayscript.exe examples\okayscript_bytecode\bytecode_demo.okay`
   You should see four lines, the same as in `examples\okayscript_bytecode\bytecode_demo.out`, starting with
   `Okay One (fuel 80) | Okay Two (fuel 50) | ships built: 2`.
2. Compile it: `Tools\okayscript.exe --compile examples\okayscript_bytecode\bytecode_demo.okay -o demo.okbc`
   You should see `okayscript: compiled ... to demo.okbc (about 6500 bytes, bytecode format 1.0)`.
3. Run the bytecode: `Tools\okayscript.exe demo.okbc`. The same four lines.
4. See what the file holds: `Tools\okayscript.exe --verify demo.okbc` says `ok, bytecode format 1.0, language 1`, and
   how many chunks, instructions, functions, classes and lambdas. `Tools\okayscript.exe --disasm demo.okbc` lists
   every instruction.
5. Damage it. In PowerShell:
   `$b = [IO.File]::ReadAllBytes("demo.okbc"); $b[200] = $b[200] -bxor 1; [IO.File]::WriteAllBytes("broken.okbc", $b)`
   then `Tools\okayscript.exe broken.okbc`. You should see
   `broken.okbc: bytecode: the checksum does not match: the file is damaged` and nothing runs (exit code 2).
   A cut file: `[IO.File]::WriteAllBytes("cut.okbc", $b[0..99])` then `Tools\okayscript.exe cut.okbc`:
   `... (cut short or extra bytes)`.
6. Limits. `Tools\okayscript.exe --max-instructions 100000 examples\okayscript_bytecode\endless.okay` stops with
   `endless.okay:6: the script ran out of its instruction budget and was stopped (an endless loop?)`.
   `Tools\okayscript.exe --max-memory 20M examples\okayscript_bytecode\endless.okay` stops with
   `the script used more than 20971520 bytes of memory and was stopped`. Without a limit that script runs until you
   press Ctrl+C.

Verified: all of the above on Linux with the same program built there (tests `okayscript_example_bytecode_demo_*`,
`okayscript_cli_bc_*`, `okayscript_cli_limit_*`, `okayscript_lang_bytecode`, `okayscript_lang_fuzz`). Unverified:
the Windows build of `okayscript.exe` and the PowerShell steps; that `scripts/build-windows-dist.sh` now copies
`okayscript.exe` into `Tools\` was not run (no Windows build here).
