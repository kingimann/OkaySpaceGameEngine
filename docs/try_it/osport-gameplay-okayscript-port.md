---
id: osport-gameplay
row: | osport-gameplay | The inventory rules and combat maths in OkayScript, beside the C++ (the engine still uses the C++); a comparison program runs both on the same inputs | Not in a release: GitHub's `okaycodegen-run` Windows job builds and runs `inventory_compare.exe` and `combat_compare.exe`; by hand from the source with MinGW (steps below); in the game, inventory and combat behave as before | New on `claude2/okayscript-port-gameplay`, not merged or released; compared on Linux and through the Windows stand-ins, real Windows unverified |
---
## osport-gameplay. Inventory and combat in OkayScript, compared with the C++ (branch `claude2/okayscript-port-gameplay`)

What it is: the engine's inventory rules (stacking, splitting, slot and weight limits, moves, shift-click, chest
transfers, sorting, crafting, wear and repair) and combat maths (damage after armor and resistance, healing, weapon
clean-up, melee combo, timing and reach, gun magazine and reload) written a second time in OkayScript
(`okayscript/engine/gameplay/`). The engine still runs the C++; nothing in a game changes. Design note 91 of
`docs/scripting/okayscript_systems_design.md` has the details.

How to try it on Windows (needs the source and MinGW's g++, for example from MSYS2; it is not part of a release):
1. In the source folder, use the Windows `okayscript.exe` (`Tools\okayscript.exe` of a test build, or
   `okayscript/native/build.sh --windows`).
2. `okayscript.exe build okayscript\engine\gameplay\inventory.okay --target windows-x64 --emit obj -o inv.o`
3. `x86_64-w64-mingw32-g++ -std=c++17 -O2 -ffp-contract=off -I engine\include -I okayscript\native\tests\interop
   -I tests\okayscript_compare\interop tests\okayscript_compare\interop\inventory_compare.cpp inv.o -static -o inv.exe`
4. `inv.exe`. You should see one line per operation ending in `0 differ` and the last line `identical` (the same text as
   `tests\okayscript_compare\interop\inventory_compare.out`). Run `set OKAY_INTEROP_TIMING=1` first to also see the
   times of both sides.
5. The same with `combat.okay` and `combat_compare.cpp` (expected text: `combat_compare.out`).

In the game nothing should look different: pick up, drag, split, shift-click, sort and craft in a bag, hit and get hit,
swing a melee weapon, reload a gun. Those paths now go through the moved C++ (`Inventory/InventoryLogic.hpp`,
`Combat/CombatLogic.hpp`), which the engine's own tests check.

What was run: on Linux, both comparisons (64,256 inventory and 254,000 combat cases, 0 differences) as linux-x64 code,
as a shared library and as windows-x64 code through our stand-ins of the Windows calls; steps 2 and 3 were run with
MinGW on Linux and made both `.exe` files (not run there). Unverified: a real Windows PC (GitHub's `okaycodegen-run`
Windows job runs these programs once the branch is in a PR), and the game itself on Windows.
