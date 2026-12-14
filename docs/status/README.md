# status/: What is going on and what is left

> **What this is:** the list of pages in `docs/status/`, one line each. What is going on and what is left: the work board, unfinished lists, the own-code roadmap, audits of where code came from.
>
> **Status:** index, made 2026-11-20 when the docs were sorted into folders. Back to the [start page](../README.md).
>
> **Last checked:** 2026-11-29 (every page in the folder is listed; one-line descriptions of the history pages corrected).

- [What is custom and what we build on](THIRD_PARTY.md): OkaySpace is mostly our own code. This page lists what we wrote, and the outside libraries and services we build on, with their licences.
- [Duplicate work in OkayScript and rendering](duplicates_script_render.md): every place two copies do one job in OkayScript and the renderers, who uses each, what was deleted or merged on 2026-12-05, what stays and why, and the plan for one OkayScript front end.
- [Unfinished features](UNFINISHED.md): everything that is not finished (hand-written).
- [Roadmap: replacing the third-party libraries with our own code](own_code_roadmap.md): **Goal: removal.** Every third-party library in the build is to be replaced by our own code and then deleted from the repository, slowly.
- [Camera upgrade](camera_upgrade.md): what the camera system had, what was added on branch `claude/camera-2` and what was checked (headless on Linux only).
- [Unity parity roadmap](unity_parity.md): **the permanent roadmap of owner rule 19j.** 1,231 features, options and workflows compared with Unity's public docs, each with our status, the gap and the work order (2026-12-14).
- [Asset pipeline tracker](asset_pipeline.md): the asset database, importers, cache, every file format, build and export, compared with Unity's asset workflows; statuses and the foundation plan (2026-12-14).
- [Engine lifecycle tracker](lifecycle.md): start-up, project loading, scenes, play mode, reloading, resources, loading, shut-down and their profiler, compared with Unity; statuses and the plan (2026-12-14).
- [Foundations: what we have, what runs, what is missing](foundations_gap.md): audit of the 20 engine foundations against Unity, Unreal and Godot, with the build order (2026-11-21).
- [Own replacements: what can become the default, in what order, and what blocks deleting each library](own_flip_proposal.md): the flip plan of 2026-11-15. History: every flip in it is done except crypto.
- [Own stack rollout: connecting our own code to the real programs, step by step](own_stack_rollout.md): the stages from "our code exists" to "the library is deleted", the `OKAY_OWN_STACK` dogfood switch and the startup line. Mostly history: every component but crypto is at the last stage.
- [Modeling tab audit: what a modeller expects, what we have (branch `claude2/modeling-tab-2`)](modeling_tab_audit.md): the Edit Mesh checklist (have / missing / broken), the bugs fixed and the tools added on 2026-11-22.
- [Player audit: bugs, frame cost and what was done (branch `claude/player-deep`)](player_audit.md): The owner asked: "look into it deeper: the physics, the player, how the terrain works, and fix bugs, fps problem and improve".
- [Provenance audit: code that may have been copied or ported](provenance_audit.md): Date: 2026-11-14. Branch `claude/provenance-audit`, cut from main at `ff89d98a`.
- [Engine-wide unfinished audit (new findings)](unfinished_engine.md): Base: origin/main 13a892ec. Scope: engine/, editor/, player/, shared/ (launcher excluded).
- [Launcher: what is unfinished (plain-English to-do list)](unfinished_launcher.md): Read from origin/main 13a892ec (clean read-only tree).
- [C++ to OkayScript migration tracker](okayscript_migration.md): every system's state in the move from C++ to OkayScript, the line-count baseline, the language capabilities it needs, and temporary interop (checked by `scripts/okayscript_migration.py`).
- [Work board](work_board.md): a hand-written snapshot (2026-11-29) of who works on what, the open PRs, the releases and what waits on the owner.
